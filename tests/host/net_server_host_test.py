#!/usr/bin/env python3
"""Host test for WindClone network servers (0.1.909): httpd, inetd, telnetd,
ss and netstat, using the real user binaries against tests/host/wc_host.c and
real POSIX loopback sockets."""
import hashlib
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = tempfile.mkdtemp(prefix="wc_netsrv_host.")
BUILD = os.path.abspath("build")
PROCS = []
FAILS = 0
CHECKS = 0


def env():
    e = os.environ.copy()
    e["WC_HOST_ROOT"] = ROOT
    e["WC_HOST_BIN_DIR"] = BUILD
    e["WC_HOST_FAKE_ROOT"] = "1"
    return e


def check(cond, what):
    global FAILS, CHECKS
    CHECKS += 1
    if not cond:
        FAILS += 1
        print("net_server_host_test: FAIL", what)


def cleanup():
    for p in PROCS:
        try:
            p.terminate()
            p.wait(timeout=2)
        except Exception:
            try:
                p.kill()
            except Exception:
                pass
    shutil.rmtree(ROOT, ignore_errors=True)


def wait_port(port, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=0.3)
            s.close()
            return True
        except OSError:
            time.sleep(0.05)
    return False


def http_request(port, req):
    s = socket.create_connection(("127.0.0.1", port), timeout=3)
    s.sendall(req.encode("ascii"))
    chunks = []
    while True:
        b = s.recv(4096)
        if not b:
            break
        chunks.append(b)
    s.close()
    return b"".join(chunks)


def split_http(raw):
    head, sep, body = raw.partition(b"\r\n\r\n")
    lines = head.split(b"\r\n")
    status = int(lines[0].split(b" ")[1])
    hdrs = {}
    for line in lines[1:]:
        if b":" in line:
            k, v = line.split(b":", 1)
            hdrs[k.strip().lower().decode()] = v.strip().decode()
    return status, hdrs, body


def get(port, path, method="GET"):
    raw = http_request(port, f"{method} {path} HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
    return split_http(raw)


def main():
    os.makedirs(os.path.join(ROOT, "www"))
    os.makedirs(os.path.join(ROOT, "www2"))
    os.makedirs(os.path.join(ROOT, "etc"))
    with open(os.path.join(ROOT, "www", "index.html"), "wb") as f:
        f.write(b"<html><body>WindClone httpd</body></html>\n")
    with open(os.path.join(ROOT, "www", "hello.txt"), "wb") as f:
        f.write(b"bonjour windclone\nligne deux\n")
    with open(os.path.join(ROOT, "www", "data.json"), "wb") as f:
        f.write(b'{"ok":true}\n')
    with open(os.path.join(ROOT, "www2", "other.txt"), "wb") as f:
        f.write(b"second port\n")
    with open(os.path.join(ROOT, "etc", "passwd"), "w") as f:
        f.write("root:x:0:0:root:/root:/bin/sh\n"
                "alice:x:1001:1001:Alice:/home/alice:/bin/sh\n")
    salt = "0123456789abcdef"
    digest = hashlib.sha256((salt + ":secret").encode()).hexdigest()
    with open(os.path.join(ROOT, "etc", "shadow"), "w") as f:
        f.write(f"alice:$ws1${salt}${digest}:0:0:99999:7:::\n")

    try:
        # ---- httpd standalone -------------------------------------------
        hp = subprocess.Popen([os.path.join(BUILD, "httpd_host_bin"),
                               "-p", "39080", "-r", "/www"],
                              env=env(), stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE)
        PROCS.append(hp)
        check(wait_port(39080), "httpd listens")

        st, h, body = get(39080, "/index.html")
        check(st == 200, "http 200 code")
        check(h.get("content-type") == "text/html", "http html content-type")
        check(h.get("content-length") == str(len(body)), "http content-length exact")
        expected = b"<html><body>WindClone httpd</body></html>\n"
        check(body == expected, "http body byte for byte")

        st, h, body = get(39080, "/hello.txt")
        check(st == 200 and h.get("content-type") == "text/plain", "http txt type")
        check(body == b"bonjour windclone\nligne deux\n", "http txt body")
        check(int(h.get("content-length", "-1")) == len(body), "http txt size")

        st, h, body = get(39080, "/data.json")
        check(st == 200 and h.get("content-type") == "application/json", "http json type")

        st, h, body = get(39080, "/hello.txt", "HEAD")
        check(st == 200, "head 200")
        check(body == b"", "head has no body")
        check(h.get("content-length") == str(len(b"bonjour windclone\nligne deux\n")), "head exact length")

        st, h, body = get(39080, "/absent.txt")
        check(st == 404, "http 404 missing")

        st, h, body = get(39080, "/../etc/passwd")
        check(st == 403, "http 403 traversal")
        check(b"root:x:0:0" not in body, "traversal secret not leaked")
        st, h, body = get(39080, "/%2e%2e/etc/passwd")
        check(st == 403, "http 403 encoded traversal")

        # ---- inetd: two ports, httpd --inetd on the socket ---------------
        with open(os.path.join(ROOT, "etc", "inetd.conf"), "w") as f:
            f.write("# test services\n"
                    "39081 tcp nowait root /bin/httpd --inetd --root /www\n"
                    "39082 stream nowait root /bin/httpd --inetd --root /www2\n")
        ip = subprocess.Popen([os.path.join(BUILD, "inetd_host_bin"),
                               "-c", "/etc/inetd.conf"],
                              env=env(), stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE)
        PROCS.append(ip)
        check(wait_port(39081) and wait_port(39082), "inetd listens on both ports")
        st, h, body = get(39081, "/hello.txt")
        check(st == 200 and body == b"bonjour windclone\nligne deux\n",
              "inetd service 1 serves httpd via stdin/stdout")
        st, h, body = get(39082, "/other.txt")
        check(st == 200 and body == b"second port\n",
              "inetd service 2 serves second root")

        # ---- telnetd: login on /etc/shadow then shell, ss before/during/after
        tp_port = 39023
        ss_before = subprocess.run([os.path.join(BUILD, "ss_host_bin")],
                                   env=env(), capture_output=True, text=True, timeout=5)
        check(ss_before.returncode == 0, "ss before rc")
        before_listen = [ln for ln in ss_before.stdout.splitlines()
                         if f":{tp_port}" in ln and "LISTEN" in ln]
        check(len(before_listen) == 0, "ss before has no telnetd LISTEN")

        tp = subprocess.Popen([os.path.join(BUILD, "telnetd_host_bin"),
                               "-p", str(tp_port)],
                              env=env(), stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE)
        PROCS.append(tp)
        check(wait_port(tp_port), "telnetd listens")

        ss_listen = subprocess.run([os.path.join(BUILD, "ss_host_bin")],
                                   env=env(), capture_output=True, text=True, timeout=5)
        check(f":{tp_port}" in ss_listen.stdout and "LISTEN" in ss_listen.stdout,
              "ss shows telnetd LISTEN")
        ns_listen = subprocess.run([os.path.join(BUILD, "netstat_host_bin"), "-lnt"],
                                   env=env(), capture_output=True, text=True, timeout=5)
        check(f":{tp_port}" in ns_listen.stdout and "LISTEN" in ns_listen.stdout,
              "netstat -lnt shows LISTEN")

        ts = socket.create_connection(("127.0.0.1", tp_port), timeout=5)
        ts.settimeout(5)
        time.sleep(0.5)
        ss_conn = subprocess.run([os.path.join(BUILD, "ss_host_bin")],
                                 env=env(), capture_output=True, text=True, timeout=5)
        check(f":{tp_port}" in ss_conn.stdout and "ESTABLISHED" in ss_conn.stdout,
              "ss shows ESTABLISHED during connection")
        ns_conn = subprocess.run([os.path.join(BUILD, "netstat_host_bin")],
                                 env=env(), capture_output=True, text=True, timeout=5)
        check(f":{tp_port}" in ns_conn.stdout and "ESTABLISHED" in ns_conn.stdout,
              "netstat shows ESTABLISHED during connection")

        # wrong password first
        def read_until(sock, needle, timeout=5):
            end = time.time() + timeout
            data = b""
            while time.time() < end and needle not in data:
                try:
                    b = sock.recv(1024)
                except socket.timeout:
                    break
                if not b:
                    break
                data += b
            return data

        ts.sendall(b"alice\n")
        p = read_until(ts, b"Password:")
        ts.sendall(b"wrong\n")
        out = read_until(ts, b"Login incorrect")
        check(b"login: " in p and b"Password: " in p, "telnetd prompts login/password")
        check(b"Login incorrect" in out, "telnetd rejects wrong password")
        ts.close()
        time.sleep(0.3)

        # good password and shell command
        ts = socket.create_connection(("127.0.0.1", tp_port), timeout=5)
        ts.settimeout(5)
        prompt = read_until(ts, b"login: ")
        check(b"login: " in prompt, "telnetd login prompt good session")
        ts.sendall(b"alice\n")
        pw = read_until(ts, b"Password: ")
        ts.sendall(b"secret\n")
        sh = read_until(ts, b"$ ", timeout=5)
        check(b"Password: " in pw, "telnetd password prompt")
        check(b"$" in sh, "login starts shell on socket")
        ts.sendall(b"echo windclone-telnet-ok\nexit\n")
        txt = read_until(ts, b"windclone-telnet-ok", timeout=5)
        check(b"windclone-telnet-ok" in txt, "telnet shell command output")
        time.sleep(0.3)
        try:
            ts.settimeout(2)
            while ts.recv(1024):
                pass
        except Exception:
            pass
        ts.close()
        time.sleep(0.4)

        ss_after = subprocess.run([os.path.join(BUILD, "ss_host_bin")],
                                  env=env(), capture_output=True, text=True, timeout=5)
        check(f":{tp_port}" in ss_after.stdout, "ss after still shows listener")
        # The telnetd established connection to the test client should be gone.
        est_lines = [ln for ln in ss_after.stdout.splitlines()
                     if "ESTABLISHED" in ln and f":{tp_port}" in ln]
        check(len(est_lines) == 0, "ss after connection shows no ESTABLISHED on telnetd port")

        # nettest client from the same userland against telnetd/httpd too.
        nt = subprocess.run([os.path.join(BUILD, "nettest_host_bin"),
                             "http", "127.0.0.1", "39080", "/hello.txt",
                             "/out.txt"],
                            env=env(), capture_output=True, text=True, timeout=10)
        check(nt.returncode == 0 and "code=200" in nt.stdout, "nettest http real")
        with open(os.path.join(ROOT, "out.txt"), "rb") as f:
            check(f.read() == b"bonjour windclone\nligne deux\n", "nettest body exact")

        nt = subprocess.run([os.path.join(BUILD, "nettest_host_bin"),
                             "telnet", "127.0.0.1", str(tp_port), "alice",
                             "secret", "echo windclone-nettest-ok; exit"],
                            env=env(), capture_output=True, text=True, timeout=15)
        check(nt.returncode == 0 and "windclone-nettest-ok" in nt.stdout,
              "nettest telnet login + shell")
    finally:
        cleanup()

    if FAILS:
        print(f"net_server_host_test: {FAILS} FAILURES ({CHECKS - FAILS} ok)")
        return 1
    print(f"net_server_host_test: ALL OK ({CHECKS} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
