#!/usr/bin/env python3
"""WindClone — preuve reseau reelle : DHCP, DNS, HTTPS verifie, ISO complet.

Le scenario demarre l'ISO WindClone avec une carte RTL8139 sur le reseau
utilisateur de QEMU (SLIRP) et un disque FAT32 monte en D:.  Un serveur HTTP
local expose l'ISO sur 10.0.2.2:18080.  Dans le systeme :

  * le bail DHCP et la configuration IP reelle sont relus par `ipconfig` ;
  * `dns example.com` resout un nom par une vraie requete DNS ;
  * `curl` telecharge un fichier HTTPS public (README.md epingle au commit
    747f15c5) et `sha256sum` verifie son empreinte ;
  * `wget --sha256` telecharge l'ISO complet en HTTP vers D:, calcule
    l'empreinte au fil de l'ecriture et compare ;
  * `sha256sum D:/windclone.iso` confirme l'empreinte du fichier ecrit ;
  * cote hote, l'image FAT32 est relue par mtools et son empreinte comparree
    a celle de l'ISO de depart.

Usage : python3 tools/qemu/netreal.py windclone.iso [workdir]
"""
import functools
import hashlib
import http.server
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PORT = 18080
WORK = "/tmp/wc-netreal"
DISK = os.path.join(WORK, "netiso.img")
PINNED = "747f15c5e9f3104a44acea483c629e206b0269ea"
REMOTE = ("https://raw.githubusercontent.com/cameleonnbss/windclone/"
          + PINNED + "/README.md")
REMOTE_SHA = "79374dd0b931ca0427cc8165bc0dc55d59c216ed4471e55114408d56b9371c03"
REMOTE_LEN = 11830


def fail(msg):
    raise SystemExit("netreal: " + msg)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        while True:
            b = fh.read(1024 * 1024)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass


def serve_iso(iso):
    directory = os.path.dirname(os.path.abspath(iso))
    handler = functools.partial(Handler, directory=directory)
    httpd = http.server.ThreadingHTTPServer(("0.0.0.0", PORT), handler)
    t = threading.Thread(target=httpd.serve_forever, daemon=True)
    t.start()
    return httpd


def make_disk():
    os.makedirs(WORK, exist_ok=True)
    if os.path.exists(DISK):
        os.remove(DISK)
    with open(DISK, "wb") as fh:
        fh.truncate(600 * 1024 * 1024)
    # Clusters de 8 Kio : moins de metadonnees FAT a ecrire pour l'ISO.
    p = subprocess.run(["mkfs.vfat", "-F", "32", "-s", "16", "-n", "NETISO", DISK],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        fail("mkfs.vfat failed: " + p.stdout)


def MTools_hash(path):
    """Hash the ISO as stored in the FAT32 image, through mtools."""
    p = subprocess.Popen(["mtype", "-i", DISK, "::/" + path],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    h = hashlib.sha256()
    while True:
        b = p.stdout.read(1024 * 1024)
        if not b:
            break
        h.update(b)
    rc = p.wait()
    if rc != 0:
        fail("mtype could not read %s from the FAT32 image" % path)
    return h.hexdigest()


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: netreal.py <iso> [workdir]")
    iso = os.path.abspath(sys.argv[1])
    global WORK, DISK
    if len(sys.argv) > 2:
        WORK = os.path.abspath(sys.argv[2])
        DISK = os.path.join(WORK, "netiso.img")
    if not os.path.exists(iso):
        fail("ISO not found: " + iso)
    iso_name = os.path.basename(iso)
    iso_sha = sha256_file(iso)
    iso_len = os.path.getsize(iso)

    make_disk()
    httpd = serve_iso(iso)
    log = os.path.join(WORK, "run.log")
    monp = os.path.join(WORK, "run.mon")
    qmpp = os.path.join(WORK, "run.qmp")
    qd.LOG = log
    proc, mon, W, H = qd._wc_boot(iso, DISK, log, monp, qmpp, boot_cd=True,
                                  real_rtc=True, nic="rtl8139")
    try:
        qd.wait_serial(r"dhcp: ack \d+\.\d+\.\d+\.\d+ from 10\.0\.2\.2 "
                       r"- lease bound (\d+) s", timeout=30)
        qd.wait_serial(r"dhcp: netmask 255\.255\.255\.0 gateway 10\.0\.2\.2 "
                       r"dns 10\.0\.2\.3", timeout=10)
        qd._wc_clean_desktop(mon, W, H)
        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        mark = len(qd.read_log())
        mon.type_fast("ipconfig\n")
        end, m = qd.wait_serial_after(
            mark, r"shell: ipconfig ip (\d+\.\d+\.\d+\.\d+) mask "
                  r"(\d+\.\d+\.\d+\.\d+) gw (\d+\.\d+\.\d+\.\d+) "
                  r"server (\d+\.\d+\.\d+\.\d+) dns (\d+\.\d+\.\d+\.\d+) "
                  r"lease (\d+)s", timeout=20)
        if m.group(2) != "255.255.255.0" or m.group(3) != "10.0.2.2" or \
                m.group(5) != "10.0.2.3" or int(m.group(6)) <= 0:
            fail("ipconfig disagrees with the DHCP lease: " + m.group(0))
        print("    ok: dhcp (lease %s, mask 255.255.255.0, gw 10.0.2.2, dns 10.0.2.3)"
              % m.group(1))

        mark = len(qd.read_log())
        mon.type_text("dns example.com\n")
        end, dm = qd.wait_serial_after(
            mark, r"dns: resolved example\.com -> (\d+\.\d+\.\d+\.\d+)",
            timeout=30)
        if dm.group(1) == "0.0.0.0":
            fail("DNS returned 0.0.0.0")
        print("    ok: dns example.com -> %s" % dm.group(1))

        mark = len(qd.read_log())
        mon.type_text("curl -s -o /tmp/readme.md " + REMOTE + "\n")
        # La ligne depasse 61 caracteres : le shell doit la retourner proprement
        # au lieu de la couper (test de non-regression de la limite levée).
        qd.wait_serial_after(mark, r"shell: line wrapped", timeout=10)
        end, cm = qd.wait_serial_after(
            mark, r"shell: curl url=" + re.escape(REMOTE) +
                  r" http=200 bytes=(\d+) ok=1 secure=1 .* exit=0", timeout=60)
        if int(cm.group(1)) != REMOTE_LEN:
            fail("HTTPS curl fetched %s bytes, expected %d"
                 % (cm.group(1), REMOTE_LEN))
        mark = len(qd.read_log())
        mon.type_fast("sha256sum /tmp/readme.md\n")
        end, sm = qd.wait_serial_after(
            mark, re.escape(REMOTE_SHA) + r"\s+/tmp/readme\.md", timeout=20)
        print("    ok: https telechargement README.md (%d octets) + sha256 verifie"
              % REMOTE_LEN)

        mark = len(qd.read_log())
        cmd = ("wget --sha256 %s -O D:/windclone.iso "
               "http://10.0.2.2:%d/%s\n" % (iso_sha, PORT, iso_name))
        mon.type_fast(cmd)
        end, wm = qd.wait_serial_after(
            mark, r"wget: (HTTP 200 bytes (\d+) saved D:/windclone\.iso|"
                  r"write failed|sha256 mismatch[^\r\n]*|cannot [^\r\n]*|"
                  r"invalid HTTP response)", timeout=260)
        if not wm.group(1).startswith("HTTP 200"):
            fail("wget a echoue : " + wm.group(1))
        if int(wm.group(2)) != iso_len:
            fail("wget a ecrit %s octets, attendu %d"
                 % (wm.group(2), iso_len))
        _, hm = qd.wait_serial_after(
            mark, r"wget: sha256 OK " + re.escape(iso_sha), timeout=20)
        qd.wait_serial_after(end, r"shell: wget exited with 0", timeout=20)
        print("    ok: wget ISO %d octets vers D:/windclone.iso + sha256 OK"
              % iso_len)

        mark = len(qd.read_log())
        mon.type_fast("sha256sum D:/windclone.iso\n")
        qd.wait_serial_after(
            mark, re.escape(iso_sha) + r"\s+D:/windclone\.iso", timeout=150)
        print("    ok: sha256sum D:/windclone.iso = " + iso_sha)
    finally:
        qd._wc_close(proc, mon)
        httpd.shutdown()
        httpd.server_close()

    disk_sha = MTools_hash("windclone.iso")
    if disk_sha != iso_sha:
        fail("FAT32 image ISO hash %s != host ISO hash %s" % (disk_sha, iso_sha))
    print("    ok: image FAT32 relue par mtools, sha256 identique")
    print("NETREAL-TEST OK")


if __name__ == "__main__":
    main()
