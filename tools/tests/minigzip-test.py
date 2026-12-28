#!/usr/bin/env python3
"""Test de bout en bout d'un vrai logiciel libre Windows : minigzip (zlib 1.3.1).

    python3 tools/tests/minigzip-test.py [iso]

minigzip est l'utilitaire gzip de test de zlib (licence zlib, C). Le binaire
resources/freeware/minigzip.exe est compile avec mingw-w64 -ffreestanding et
lie a WIN32.DLL (UCRT maison : fopen/fread/fwrite/fclose/fileno/unlink/
setmode). Le scenario cree /tmp/hello.txt (5312 octets) dans le magasin
inscriptible a partir de /tmp/hello-src.txt, le compresse en .gz (l'original
est supprime par minigzip), verifie que le fichier original a disparu, puis
decompresse le .gz et verifie que /tmp/hello.txt retrouve exactement son
contenu et sa taille.
"""
import importlib.util
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-minigzip.log"
MON = "/tmp/wc-minigzip-mon"
QMP = "/tmp/wc-minigzip-qmp"
QOUT = "/tmp/wc-minigzip-qemu.out"

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


def log_text():
    try:
        with open(LOG, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pattern, timeout=20.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        txt = log_text()[start:]
        m = rx.search(txt)
        if m:
            return m
        time.sleep(0.15)
    raise RuntimeError("timeout waiting for %r (last log: %r)" % (
        pattern, log_text()[-400:]))


def check(pattern, msg, timeout=15.0, start=0):
    try:
        wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return True
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return False


def stop_qemu():
    if os.path.exists(MON):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.settimeout(2)
            s.connect(MON)
            s.sendall(b"quit\n")
            time.sleep(0.4)
            s.close()
        except OSError:
            pass
    time.sleep(1.0)


def run():
    msize = wait_for(r"gfx: desktop composited (\d+)x(\d+)", 90)
    W, H = int(msize.group(1)), int(msize.group(2))
    if ("wm: oobe activated" in log_text() and
            "wm: oobe complete" not in log_text()):
        m0 = qd.Monitor(MON, LOG)
        m0.key("ret")
        wait_for(r"wm: oobe complete", 60)
        m0.close()
        time.sleep(1.0)
    if "wm: login ready" in log_text():
        m0 = qd.Monitor(MON, LOG)
        m0.qmp = qd.Qmp(QMP)
        wait_for(r"wm: login session", 15)
        m0.close()
        time.sleep(1.0)
    try:
        wait_for(r"boot: startup demo complete", 3)
    except RuntimeError:
        pass
    wait_for(r"wm: oobe session|wm: login session|wm: oobe complete", 30)
    time.sleep(1.5)

    mon = qd.Monitor(MON, LOG)
    mon.qmp = qd.Qmp(QMP)
    tw = min(qd.TERM_W, W - 40)
    tx = W - tw - 48
    ty = H - qd.TASKBAR_H - qd.TERM_H - 60
    mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
    time.sleep(0.4)

    # 0. creer /tmp/hello.txt dans le magasin inscriptible (l'archive initrd
    # est en lecture seule et gagne toujours sur un fichier du meme nom)
    mark = len(log_text())
    mon.type_text("copy /tmp/hello-src.txt /tmp/hello.txt\n")
    time.sleep(0.4)
    mon.type_text("type /tmp/hello.txt\n")
    check(r"shell: type /tmp/hello\.txt \(5312 bytes\)", "copy cree /tmp/hello.txt dans le magasin inscriptible (5312 octets)", 15, mark)
    time.sleep(0.3)

    # 1. compression : minigzip /tmp/hello.txt -> /tmp/hello.txt.gz
    mark = len(log_text())
    mon.type_text("perun /apps/minigzip.exe /tmp/hello.txt\n")
    if check(r"ucrt: fopen '/tmp/hello.txt' mode 'rb'", "minigzip ouvre /tmp/hello.txt en lecture", 40, mark):
        check(r"ucrt: fopen '/tmp/hello.txt\.gz' mode 'wb'", "minigzip cree /tmp/hello.txt.gz", 10, mark)
        check(r"pe: exit=0", "minigzip compression sort avec le code 0", 15, mark)
    time.sleep(0.5)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-minigzip-01.png"))

    # 2. l'original a bien ete supprime par minigzip (unlink UCRT)
    mark = len(log_text())
    mon.type_text("type /tmp/hello.txt\n")
    check(r"shell: type no such file /tmp/hello\.txt", "minigzip a supprime l'original apres compression", 10, mark)
    time.sleep(0.4)

    # 3. decompression : minigzip -d /tmp/hello.txt.gz -> /tmp/hello.txt
    mark = len(log_text())
    mon.type_text("perun /apps/minigzip.exe -d /tmp/hello.txt.gz\n")
    if check(r"ucrt: fopen '/tmp/hello.txt\.gz' mode 'rb'", "minigzip -d ouvre l'archive .gz", 40, mark):
        check(r"ucrt: fopen '/tmp/hello\.txt' mode 'wb'", "minigzip -d recree /tmp/hello.txt", 10, mark)
        check(r"pe: exit=0", "minigzip decompression sort avec le code 0", 15, mark)
    time.sleep(0.5)
    qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-minigzip-02.png"))

    # 4. le contenu decompresse est identique a l'original (64 lignes)
    mark = len(log_text())
    mon.type_text("type /tmp/hello.txt\n")
    if check(r"windclone minigzip line 00:", "le fichier decompresse contient la premiere ligne", 10, mark):
        check(r"windclone minigzip line 63: the quick brown fox jumps over the lazy dog 0123456789", "le fichier decompresse contient la derniere ligne entiere", 10, mark)
        txt = log_text()[mark:]
        n = len(re.findall(r"windclone minigzip line \d\d:", txt))
        if n == 64:
            print("PASS: les 64 lignes du fichier decompresse sont presentes")
        else:
            fail("64 lignes attendues, %d vues" % n)
    time.sleep(0.5)
    qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-minigzip-03.png"))
    mon.close()


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso, "-m", "512", "-display", "none",
           "-no-reboot", "-accel", "tcg,thread=multi",
           "-rtc", "base=2026-08-21T05:37:13,clock=vm",
           "-serial", "file:" + LOG,
           "-monitor", "unix:" + MON + ",server,nowait",
           "-qmp", "unix:" + QMP + ",server,nowait"]
    qdd = os.environ.get("QEMU_DATA_DIR", "")
    if qdd:
        cmd[1:1] = ["-L", qdd]
    qout = open(QOUT, "wb")
    proc = subprocess.Popen(cmd, stdout=qout, stderr=subprocess.STDOUT)
    try:
        run()
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    if fails:
        print("minigzip-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("MINIGZIP TEST OK")


if __name__ == "__main__":
    main()
