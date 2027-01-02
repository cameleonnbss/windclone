#!/usr/bin/env python3
"""Host test for WindClone FTP (0.1.911): real ftpd + client ftp binaries on
POSIX loopback sockets, checked with Python ftplib and sha256 comparisons."""
import ftplib
import hashlib
import io
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = tempfile.mkdtemp(prefix="wc_ftp_host.")
BUILD = os.path.abspath("build")
PROCS = []
FAILS = 0
CHECKS = 0
PORT = 39021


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
        print("ftp_host_test: FAIL", what)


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


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    ftpdir = os.path.join(ROOT, "srv", "ftp")
    for d in (os.path.join(ROOT, "etc"), ftpdir,
              os.path.join(ftpdir, "sub"), os.path.join(ftpdir, "upload"),
              os.path.join(ftpdir, "readonly")):
        os.makedirs(d, exist_ok=True)
    hello = b"bonjour ftp windclone\n"
    with open(os.path.join(ftpdir, "hello.txt"), "wb") as f:
        f.write(hello)
    os.utime(os.path.join(ftpdir, "hello.txt"), (1704067200, 1704067200))
    with open(os.path.join(ftpdir, "readonly", "secret.txt"), "wb") as f:
        f.write(b"read only ftp file\n")
    os.chmod(os.path.join(ftpdir, "readonly"), 0o555)
    os.chmod(os.path.join(ftpdir, "upload"), 0o777)
    os.chmod(os.path.join(ftpdir, "sub"), 0o777)
    os.chmod(ftpdir, 0o777)
    with open(os.path.join(ROOT, "etc", "passwd"), "w") as f:
        f.write("root:x:0:0:root:/root:/bin/sh\n"
                "alice:x:1001:1001:Alice:/home/alice:/bin/sh\n")
    salt = "0123456789abcdef"
    digest = hashlib.sha256((salt + ":secret").encode()).hexdigest()
    with open(os.path.join(ROOT, "etc", "shadow"), "w") as f:
        f.write(f"alice:$ws1${salt}${digest}:0:0:99999:7:::\n")
    with open(os.path.join(ROOT, "etc", "ftpusers"), "w") as f:
        f.write("# no anonymous by default\n")

    try:
        hp = subprocess.Popen([os.path.join(BUILD, "ftpd_host_bin"),
                               "-p", str(PORT), "-r", "/srv/ftp"],
                              env=env(), stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE)
        PROCS.append(hp)
        check(wait_port(PORT), "ftpd listens")

        # ---- authentication -------------------------------------------------
        f = ftplib.FTP()
        f.connect("127.0.0.1", PORT, timeout=5)
        try:
            f.login("alice", "wrong")
            check(False, "wrong password must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("530"), "wrong password returns 530")
        try:
            f.login("anonymous", "x@y")
            check(False, "anonymous must be denied when ftpusers does not allow")
        except ftplib.error_perm as e:
            check(str(e).startswith("530"), "anonymous denied without ftpusers entry")
        try:
            f.login("alice", "secret")
            check(True, "alice login")
        except Exception as e:
            check(False, f"alice login failed: {e}")
            raise

        # ---- PWD / CWD / traversal -----------------------------------------
        check(f.pwd() == "/", "initial PWD is /")
        f.cwd("sub")
        check(f.pwd() == "/sub", "CWD sub updates PWD")
        f.cwd("/")
        check(f.pwd() == "/", "CWD / returns root")
        try:
            f.cwd("missing_dir")
            check(False, "CWD missing must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "CWD missing returns 550")
        try:
            f.cwd("../../etc")
            check(False, "CWD ../../etc must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "CWD ../../etc returns 550")
        check(f.pwd() == "/", "CWD traversal leaves PWD unchanged")

        # ---- RETR, missing, traversal --------------------------------------
        check(f.size("hello.txt") == len(hello), "SIZE reports real size")
        out = bytearray()
        f.retrbinary("RETR hello.txt", out.extend)
        check(bytes(out) == hello, "RETR hello.txt bytes exact")
        try:
            f.retrbinary("RETR missing.txt", lambda b: None)
            check(False, "RETR missing must return 550")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "RETR missing returns 550")
        try:
            f.retrbinary("RETR ../etc/passwd", lambda b: None)
            check(False, "RETR ../etc/passwd must return 550")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "RETR ../etc/passwd returns 550")
            check("root:x:0:0" not in str(e), "traversal response leaks nothing")
        try:
            f.cwd("sub")
            f.retrbinary("RETR ../../etc/passwd", lambda b: None)
            check(False, "RETR ../../etc/passwd from sub must return 550")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "RETR nested traversal returns 550")
        finally:
            try:
                f.cwd("/")
            except Exception:
                pass

        # ---- LIST real size and date ---------------------------------------
        names = f.nlst()
        check("hello.txt" in names and "sub" in names,
              "LIST names include files and directories")
        lines = []
        f.retrlines("LIST", lines.append)
        hline = [ln for ln in lines if ln.endswith(" hello.txt")]
        check(len(hline) == 1, "LIST has hello.txt line")
        if hline:
            check(str(len(hello)) in hline[0], "LIST shows real size")
            check(re.search(r"Jan\s+01\s+00:00\s+2024", hline[0]) is not None,
                  "LIST shows real mtime date")

        # ---- MKD / STOR / RETR / DELE / RMD --------------------------------
        f.mkd("newdir")
        check(os.path.isdir(os.path.join(ftpdir, "newdir")), "MKD creates dir")
        f.cwd("newdir")
        check(f.pwd() == "/newdir", "CWD into new dir")
        src = b"upload from second session\n" * 20
        f.storbinary("STOR up.bin", io.BytesIO(src))
        disk = os.path.join(ftpdir, "newdir", "up.bin")
        with open(disk, "rb") as fh:
            disk_data = fh.read()
        check(disk_data == src, "STOR writes exact bytes")
        check(sha(disk_data) == sha(src), "STOR sha256 matches")
        back = bytearray()
        f.retrbinary("RETR up.bin", back.extend)
        check(bytes(back) == src and sha(bytes(back)) == sha(src),
              "RETR after STOR sha256 matches")
        f.delete("up.bin")
        check(not os.path.exists(disk), "DELE removes file")
        try:
            f.delete("missing.bin")
            check(False, "DELE missing must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "DELE missing returns 550")
        f.cwd("/")
        f.rmd("newdir")
        check(not os.path.exists(os.path.join(ftpdir, "newdir")),
              "RMD removes dir")

        # ---- refusals: droits insuffisants et traversee ---------------------
        try:
            f.storbinary("STOR readonly/x.bin", io.BytesIO(b"nope"))
            check(False, "STOR in read-only dir must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "STOR read-only dir returns 550")
        check(not os.path.exists(os.path.join(ftpdir, "readonly", "x.bin")),
              "refused STOR creates no file")
        try:
            f.delete("readonly/secret.txt")
            check(False, "DELE in read-only dir must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "DELE read-only returns 550")
        try:
            f.mkd("readonly/nope")
            check(False, "MKD in read-only dir must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "MKD read-only returns 550")
        try:
            f.storbinary("STOR ../escape.bin", io.BytesIO(b"nope"))
            check(False, "STOR traversal must fail")
        except ftplib.error_perm as e:
            check(str(e).startswith("550"), "STOR traversal returns 550")
        check(not os.path.exists(os.path.join(ROOT, "srv", "escape.bin")),
              "traversal STOR wrote nothing outside root")

        # ---- 200 KiB transfer + sha256 -------------------------------------
        big = bytes((i * 37 + 11) & 255 for i in range(200 * 1024))
        f.storbinary("STOR big.bin", io.BytesIO(big))
        bigpath = os.path.join(ftpdir, "big.bin")
        with open(bigpath, "rb") as fh:
            on_disk = fh.read()
        check(len(on_disk) == 200 * 1024, "200 KiB file size on server")
        check(sha(on_disk) == sha(big), "200 KiB upload sha256")
        got = bytearray()
        f.retrbinary("RETR big.bin", got.extend)
        check(len(got) == 200 * 1024, "200 KiB download size")
        check(sha(bytes(got)) == sha(big), "200 KiB download sha256")

        # ---- ss / netstat see ESTABLISHED during a transfer ----------------
        f.voidcmd("TYPE I")
        pasv = f.sendcmd("PASV")
        m = re.search(r"\((\d+),(\d+),(\d+),(\d+),(\d+),(\d+)\)", pasv)
        check(m is not None, "PASV reply parse")
        dport = int(m.group(5)) * 256 + int(m.group(6))
        ds = socket.create_connection(("127.0.0.1", dport), timeout=5)
        f.putcmd("RETR hello.txt")
        line = f.getline()
        check(line.startswith("150"), "RETR data connection opened")
        time.sleep(0.2)
        ss_out = subprocess.run([os.path.join(BUILD, "ss_host_bin")],
                                env=env(), capture_output=True, text=True,
                                timeout=5).stdout
        ns_out = subprocess.run([os.path.join(BUILD, "netstat_host_bin")],
                                env=env(), capture_output=True, text=True,
                                timeout=5).stdout
        check(f":{PORT}" in ss_out and "ESTABLISHED" in ss_out,
              "ss sees ftp control connection ESTABLISHED during transfer")
        check(f":{dport}" in ss_out and "ESTABLISHED" in ss_out,
              "ss sees ftp data connection ESTABLISHED during transfer")
        check(f":{PORT}" in ns_out and "ESTABLISHED" in ns_out,
              "netstat sees ftp control connection ESTABLISHED during transfer")
        check(f":{dport}" in ns_out and "ESTABLISHED" in ns_out,
              "netstat sees ftp data connection ESTABLISHED during transfer")
        data = b""
        while True:
            b = ds.recv(4096)
            if not b:
                break
            data += b
        ds.close()
        resp = f.getresp()
        check(resp.startswith("226") and data == hello,
              "manual PASV transfer completes with 226")
        f.delete("big.bin")
        f.quit()

        # ---- anonymous allowed by /etc/ftpusers ----------------------------
        with open(os.path.join(ROOT, "etc", "ftpusers"), "w") as fh:
            fh.write("anonymous\n")
        fa = ftplib.FTP()
        fa.connect("127.0.0.1", PORT, timeout=5)
        fa.login("anonymous", "guest@example.com")
        anon = bytearray()
        fa.retrbinary("RETR hello.txt", anon.extend)
        check(bytes(anon) == hello, "anonymous allowed by ftpusers reads file")
        fa.quit()

        # ---- WindClone client ftp: automatic command mode ------------------
        local_src = bytes((i * 13 + 7) & 255 for i in range(4096))
        with open(os.path.join(ROOT, "client_src.bin"), "wb") as fh:
            fh.write(local_src)
        ftp_bin = os.path.join(BUILD, "ftp_host_bin")
        base = [ftp_bin, "-u", "alice", "-w", "secret", "-P", str(PORT),
                "127.0.0.1"]

        r = subprocess.run(base + ["put", "/client_src.bin", "client_up.bin"],
                           env=env(), capture_output=True, text=True, timeout=15)
        srv_up = os.path.join(ftpdir, "client_up.bin")
        check(r.returncode == 0 and os.path.exists(srv_up),
              "ftp client put returns 0 and writes server file")
        if os.path.exists(srv_up):
            with open(srv_up, "rb") as fh:
                upd = fh.read()
            check(sha(upd) == sha(local_src), "ftp client put sha256 matches")

        r = subprocess.run(base + ["get", "/client_up.bin", "/client_dl.bin"],
                           env=env(), capture_output=True, text=True, timeout=15)
        with open(os.path.join(ROOT, "client_dl.bin"), "rb") as fh:
            dld = fh.read()
        check(r.returncode == 0 and sha(dld) == sha(local_src),
              "ftp client get sha256 matches")

        r = subprocess.run(base + ["ls", "/"], env=env(),
                           capture_output=True, text=True, timeout=15)
        check(r.returncode == 0 and "hello.txt" in r.stdout,
              "ftp client ls lists server directory")

        # missing and traversal via client
        r = subprocess.run(base + ["get", "/missing.bin", "/missing_dl.bin"],
                           env=env(), capture_output=True, text=True, timeout=15)
        check(r.returncode != 0 and "550" in r.stdout,
              "ftp client get missing reports 550 and fails")
        check(not os.path.exists(os.path.join(ROOT, "missing_dl.bin")),
              "ftp client creates no file for missing RETR")
        r = subprocess.run(base + ["get", "../etc/passwd", "/leak.txt"],
                           env=env(), capture_output=True, text=True, timeout=15)
        check(r.returncode != 0 and "550" in r.stdout,
              "ftp client traversal get reports 550 and fails")
        leak_path = os.path.join(ROOT, "leak.txt")
        if os.path.exists(leak_path):
            with open(leak_path, "rb") as fh:
                check(b"root:x:0:0" not in fh.read(),
                      "ftp client traversal leaks nothing")
        else:
            check(True, "ftp client traversal leaks nothing")

        # wrong password fails
        bad = [ftp_bin, "-u", "alice", "-w", "bad", "-P", str(PORT),
               "127.0.0.1", "ls"]
        r = subprocess.run(bad, env=env(), capture_output=True, text=True,
                           timeout=15)
        check(r.returncode != 0, "ftp client wrong password fails")

        # -c command script
        r = subprocess.run([ftp_bin, "-u", "alice", "-w", "secret",
                            "-P", str(PORT), "127.0.0.1", "-c",
                            "get hello.txt /script_dl.txt; bye"],
                           env=env(), capture_output=True, text=True, timeout=15)
        with open(os.path.join(ROOT, "script_dl.txt"), "rb") as fh:
            check(r.returncode == 0 and fh.read() == hello,
                  "ftp client -c script get works")

        # interactive stdin script with open/get/put/ls/bye
        script = ("open 127.0.0.1 %d\n"
                  "pwd\n"
                  "get hello.txt /stdin_dl.txt\n"
                  "put /client_src.bin stdin_up.bin\n"
                  "ls /\n"
                  "bye\n" % PORT)
        r = subprocess.run([ftp_bin, "-u", "alice", "-w", "secret"],
                           env=env(), input=script, capture_output=True,
                           text=True, timeout=20)
        with open(os.path.join(ROOT, "stdin_dl.txt"), "rb") as fh:
            dl = fh.read()
        up_path = os.path.join(ftpdir, "stdin_up.bin")
        up = b""
        if os.path.exists(up_path):
            with open(up_path, "rb") as fh:
                up = fh.read()
        check(r.returncode == 0, "ftp client interactive script returns 0")
        check(dl == hello, "ftp interactive get exact bytes")
        check(sha(up) == sha(local_src), "ftp interactive put sha256 matches")
        check("hello.txt" in r.stdout and "257" in r.stdout,
              "ftp interactive pwd and ls output")
    finally:
        cleanup()

    if FAILS:
        print(f"ftp_host_test: {FAILS} FAILURES ({CHECKS - FAILS} ok)")
        return 1
    print(f"ftp_host_test: ALL OK ({CHECKS} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
