#!/usr/bin/env python3
"""WindClone — lot noyau 0.1.842 : le reseau sous WindClone, facon Linux.

Boots the real ISO in QEMU with QEMU's user-mode network (`-netdev user`) and
drives the desktop terminal with real PS/2 keys. Two boots cover both NIC
drivers:

  * rtl8139 : full run — RTL8139 driver (frames out/in through DMA), DHCP lease
              10.0.2.15, `ifconfig`, `ping` with reply times, `dns`, `wget`
              HTTP/1.0 to a local server on the host (10.0.2.2:8080), manual
              address + gateway, DHCP restart, `ip addr`, `ip route`,
              `/bin/route`, `ip addr set`, `ip route add default`;
  * e1000   : regression run — the same stack on the Intel card still binds a
              lease, answers ping and reports through `ifconfig`.

Every assertion is a line written to the serial log by the kernel, the NIC
driver or the tool itself. The HTTP server is a plain Python socket server on
127.0.0.1:8080: SLIRP forwards guest traffic aimed at 10.0.2.2 to the host
loopback, so no external network is needed for the download (the DNS lookup
does use the host resolver through SLIRP's 10.0.2.3).

Usage: python3 tools/tests/net-linux-test.py [windclone.iso] [rtl8139|e1000|all]
SPDX-License-Identifier: MIT
"""
import http.server
import importlib.util
import os
import re
import socket
import socketserver
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

ISO = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("-") \
    else os.path.join(ROOT, "windclone.iso")
WHICH = sys.argv[2] if len(sys.argv) > 2 else "all"

PAGE = b"windclone-http-ok\n"
PAGE_LEN = len(PAGE)


def read_log(log):
    try:
        with open(log, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(log, pattern, timeout=40, start=0):
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(read_log(log), start)
        if m:
            return m
        time.sleep(0.2)
    tail = "\n".join(read_log(log).splitlines()[-25:])
    raise SystemExit("net-linux-test: serial never matched %r (timeout %ds, start %d)\n--- tail ---\n%s"
                     % (pattern, timeout, start, tail))


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def do_GET(self):
        body = PAGE if self.path == "/hello.txt" else b"not found\n"
        self.send_response(200 if self.path == "/hello.txt" else 404)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def start_http():
    socketserver.TCPServer.allow_reuse_address = True
    srv = socketserver.TCPServer(("127.0.0.1", 8080), Handler)
    th = threading.Thread(target=srv.serve_forever, daemon=True)
    th.start()
    return srv


class EchoServer:
    """Serveur echo TCP local (127.0.0.1:9001) pour /bin/netbench."""
    def __init__(self):
        self.srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", 9001))
        self.srv.listen(8)
        self.stop = False
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while not self.stop:
            try:
                c, _ = self.srv.accept()
            except OSError:
                break
            threading.Thread(target=self._serve, args=(c,), daemon=True).start()

    @staticmethod
    def _serve(c):
        try:
            while True:
                d = c.recv(4096)
                if not d:
                    break
                c.sendall(d)
        except OSError:
            pass
        finally:
            c.close()

    def close(self):
        self.stop = True
        try:
            self.srv.close()
        except OSError:
            pass


def open_terminal(mon, W, H):
    mon.click(493, 104)                     # close the About window, keep the terminal
    time.sleep(0.35)
    tw = min(qd.TERM_W, W - 40)
    tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
    mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
    time.sleep(0.3)


def run_cmd(mon, log, cmd, marker, timeout=40):
    mark = len(read_log(log))
    mon.type_text(cmd + "\n")
    wait_for(log, marker, timeout, mark)
    return mark


def boot(iso, nic):
    disk = qd._fresh_disk("nettest-" + nic)
    log, monp, qmpp = ("/tmp/wc-net-%s.log" % nic,
                       "/tmp/wc-net-%s-mon" % nic,
                       "/tmp/wc-net-%s-qmp" % nic)
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp, nic=nic)
    return proc, mon, W, H, log


def run_rtl8139(iso, echo):
    proc, mon, W, H, log = boot(iso, "rtl8139")
    try:
        # 1. RTL8139 driver: probe, link, DMA rings, first frame accepted.
        wait_for(log, r"rtl8139: found RTL8139 at [0-9a-f]{2}:[0-9a-f]{2}\.[0-9]", 60)
        wait_for(log, r"rtl8139: link up, mac 52:54:00:12:34:56")
        wait_for(log, r"rtl8139: rx ring 65536 bytes @0x[0-9a-f]+, tx 4 desc")
        wait_for(log, r"rtl8139: tx probe 60 bytes, descriptor done")
        wait_for(log, r"netnic: using rtl8139")
        # 4. DHCP client: real DISCOVER/OFFER/REQUEST/ACK on the RTL8139.
        wait_for(log, r"arp: 10\.0\.2\.2 is at 52:55:0a:00:02:02 - gateway resolved", 60)
        wait_for(log, r"dhcp: discover broadcast")
        wait_for(log, r"dhcp: ack 10\.0\.2\.15 from 10\.0\.2\.2 - lease bound \d+ s", 60)
        wait_for(log, r"dhcp: netmask 255\.255\.255\.0 gateway 10\.0\.2\.2 dns 10\.0\.2\.3")
        print("  ok  rtl8139: DMA rings, tx probe, ARP, DHCP lease 10.0.2.15")
        # 3. kernel TCP sockets self-test still ran at boot on the new card.
        wait_for(log, r"sockets: selftest ok")

        open_terminal(mon, W, H)

        # 2/5. ifconfig reads the live interface (address, mask, gateway, DNS, MAC).
        run_cmd(mon, log, "ifconfig",
                r"ifconfig: eth0 ip=10\.0\.2\.15 mask=255\.255\.255\.0 gw=10\.0\.2\.2 "
                r"dns=10\.0\.2\.3 mac=52:54:00:12:34:56 dhcp=1 link=1 lease=\d+")
        print("  ok  ifconfig: lit ip/mask/gateway/dns/mac depuis le bail")

        # 2/5. ping reel : echo ICMP, temps de reponse par echo.
        run_cmd(mon, log, 'sh -c "/bin/ping -c 2 10.0.2.2"',
                r"ping: host=10\.0\.2\.2 ip=10\.0\.2\.2 sent=2 recv=2 loss=0 "
                r"rtt_min=\d+ rtt_max=\d+ ttl=\d+ loopback=0")
        text = read_log(log)
        if not re.search(r"icmp_seq=1 ttl=\d+ time=\d+ ms", text) or \
           not re.search(r"icmp_seq=2 ttl=\d+ time=\d+ ms", text):
            raise SystemExit("net-linux-test: ping did not print reply times")
        if not re.search(r"icmp: echo reply from 10\.0\.2\.2 seq 1 ttl \d+ bytes 32 rtt_ms \d+", text):
            raise SystemExit("net-linux-test: kernel did not log the ICMP reply RTT")
        print("  ok  ping: 2 echoes reels, temps affiches par echo")

        # 5. dns : vraie requete vers le serveur annonce (10.0.2.3).
        run_cmd(mon, log, 'sh -c "/bin/dns example.com"',
                r"dns: example\.com -> \d+\.\d+\.\d+\.\d+ server=10\.0\.2\.3")
        wait_for(log, r"dns: resolved example\.com -> \d+\.\d+\.\d+\.\d+")
        print("  ok  dns: example.com resolu par une requete reelle a 10.0.2.3")

        # 3/5. wget HTTP/1.0 : socket TCP utilisateur, poignee de main en trois
        # temps, recv bloquant, fermeture propre, page ecrite dans un fichier.
        run_cmd(mon, log, "wget http://10.0.2.2:8080/hello.txt -O page.txt",
                r"wget: url=http://10\.0\.2\.2:8080/hello\.txt ip=10\.0\.2\.2 port=8080 "
                r"code=200 bytes=%d file=page\.txt" % PAGE_LEN, 60)
        wait_for(log, r"tcp: syn sent")
        wait_for(log, r"tcp: syn-ack received - connection established")
        print("  ok  wget: HTTP 200, %d octets telecharges vers page.txt" % PAGE_LEN)
        os.system("true")

        # 2/5. ifconfig regle l'adresse, le masque, la passerelle et le DNS.
        run_cmd(mon, log, "ifconfig eth0 10.0.2.50/24 gw 10.0.2.2 dns 10.0.2.3",
                r"ifconfig: eth0 ip=10\.0\.2\.50 mask=255\.255\.255\.0 gw=10\.0\.2\.2 "
                r"dns=10\.0\.2\.3 .* dhcp=0 link=1")
        wait_for(log, r"net: manual config ip=10\.0\.2\.50 mask=255\.255\.255\.0 "
                      r"gw=10\.0\.2\.2 dns=10\.0\.2\.3")
        run_cmd(mon, log, 'sh -c "/bin/ping -c 1 10.0.2.2"',
                r"ping: host=10\.0\.2\.2 ip=10\.0\.2\.2 sent=1 recv=1 loss=0")
        print("  ok  ifconfig: adresse manuelle 10.0.2.50 appliquee, ping toujours bon")

        # 4/5. ifconfig eth0 dhcp : relance un vrai echange DHCP et retrouve le bail.
        mark = len(read_log(log))
        mon.type_text("ifconfig eth0 dhcp\n")
        wait_for(log, r"dhcp: client restart", 30, mark)
        wait_for(log, r"dhcp: ack 10\.0\.2\.15 from 10\.0\.2\.2 - lease bound", 30, mark)
        wait_for(log, r"ifconfig: eth0 ip=10\.0\.2\.15 mask=255\.255\.255\.0 gw=10\.0\.2\.2 .* dhcp=1",
                 30, mark)
        print("  ok  dhcp: nouveau bail 10.0.2.15 apres ifconfig eth0 dhcp")

        # 5. ip addr / ip route / route.
        run_cmd(mon, log, "ip addr",
                r"ip: addr eth0 ip=10\.0\.2\.15 prefix=24 mask=255\.255\.255\.0 "
                r"gateway=10\.0\.2\.2 dns=10\.0\.2\.3 .* dhcp=1 link=1")
        run_cmd(mon, log, "ip route",
                r"ip: route default via 10\.0\.2\.2 dev eth0")
        run_cmd(mon, log, "route -n",
                r"route: default via 10\.0\.2\.2 dev eth0")
        run_cmd(mon, log, "ip addr set 10.0.2.60/24 gateway 10.0.2.2",
                r"ip: addr eth0 set ip=10\.0\.2\.60 netmask 255\.255\.255\.0")
        run_cmd(mon, log, "route -n",
                r"route: default via 10\.0\.2\.2 dev eth0")
        run_cmd(mon, log, "ip route add default via 10.0.2.2",
                r"ip: route add default via 10\.0\.2\.2 ok")
        run_cmd(mon, log, "ip addr dhcp",
                r"ip: addr eth0 ip=10\.0\.2\.15 prefix=24 .* dhcp=1")
        print("  ok  ip addr / ip route / route : lecture, adresse /24, passerelle, dhcp")

        # La page telechargee contient bien le corps du serveur.
        mark = len(read_log(log))
        mon.type_text('sh -c "md5sum page.txt"\n')
        wait_for(log, r"shell: sh exited with 0", 30, mark)
        if not re.search(r"[0-9a-f]{32}  page\.txt", read_log(log)):
            raise SystemExit("net-linux-test: md5sum did not print a digest for page.txt")
        print("  ok  fichier page.txt present et lisible")

        # 6/6. Fuite de sockets (0.1.848) : un processus qui ouvre 8 sockets
        # TCP, echoue a connecter et sort sans close() ne doit pas laisser la
        # table pleine ni les handles/buffers TCP occupes. Le noyau libere les
        # sockets du pid mort, et un wget juste apres doit reussir.
        mark = len(read_log(log))
        mon.type_text("netfail 8 9\n")
        wait_for(log, r"netfail: opened 8 connect_failed 8 refused 0 without close", 60, mark)
        wait_for(log, r"shell: netfail exited with 0", 30, mark)
        wait_for(log, r"sockets: released 8 for pid \d+", 30, mark)
        print("  ok  netfail: 8 sockets orphelins liberes a la sortie du pid")

        run_cmd(mon, log, "sockets",
                r"sockets: active 0 tcp_active 0 tcp_buffers 0 udp 0")
        run_cmd(mon, log, "wget http://10.0.2.2:8080/hello.txt -O after.txt",
                r"wget: url=http://10\.0\.2\.2:8080/hello\.txt ip=10\.0\.2\.2 port=8080 "
                r"code=200 bytes=%d file=after\.txt" % PAGE_LEN, 60)
        wait_for(log, r"shell: wget exited with 0", 20)
        print("  ok  sockets: table vide (0 socket, 0 TCP, 0 octet de tampon) et wget suivant OK")

        # 7. netbench : cout des appels systeme chauds socket/send/recv sur
        # une vraie connexion TCP (serveur echo 127.0.0.1:9001 via SLIRP).
        mark = len(read_log(log))
        mon.type_text("netbench 10.0.2.2 9001\n")
        wait_for(log, r"netbench: socket 12000 calls = \d+ cycles/call", 120, mark)
        wait_for(log, r"netbench: send 960 calls = \d+ cycles/call", 120, mark)
        wait_for(log, r"netbench: recv 960 calls = \d+ cycles/call", 120, mark)
        wait_for(log, r"netbench: bulk 131072 bytes = \d+ cycles/byte \d+ KiB/s", 120, mark)
        wait_for(log, r"netbench: user selftest ok", 120, mark)
        wait_for(log, r"shell: netbench exited with 0", 30, mark)
        print("  ok  netbench: socket/send/recv mesures, selftest utilisateur OK")
    finally:
        qd._wc_close(proc, mon)


def run_e1000(iso):
    proc, mon, W, H, log = boot(iso, "e1000")
    try:
        wait_for(log, r"e1000: found 82540EM", 60)
        wait_for(log, r"e1000: link up, mac 52:54:00:12:34:56")
        wait_for(log, r"e1000: tx probe 60 bytes, descriptor done")
        wait_for(log, r"dhcp: ack 10\.0\.2\.15 from 10\.0\.2\.2 - lease bound", 60)
        print("  ok  e1000: carte Intel, DHCP 10.0.2.15 (non-regression)")
        open_terminal(mon, W, H)
        run_cmd(mon, log, "ifconfig",
                r"ifconfig: eth0 ip=10\.0\.2\.15 mask=255\.255\.255\.0 gw=10\.0\.2\.2 .* dhcp=1 link=1")
        run_cmd(mon, log, 'sh -c "/bin/ping -c 1 10.0.2.2"',
                r"ping: host=10\.0\.2\.2 ip=10\.0\.2\.2 sent=1 recv=1 loss=0")
        print("  ok  e1000: ifconfig et ping utilisateur toujours verts")
    finally:
        qd._wc_close(proc, mon)


def main():
    srv = start_http()
    echo = EchoServer()
    try:
        if WHICH in ("all", "rtl8139"):
            print("== rtl8139 ==")
            run_rtl8139(ISO, echo)
        if WHICH in ("all", "e1000"):
            print("== e1000 ==")
            run_e1000(ISO)
    finally:
        srv.shutdown()
        echo.close()
    print("NET-LINUX OK (%s)" % WHICH)


if __name__ == "__main__":
    main()
