#!/usr/bin/env python3
"""Cinquieme jeu .exe graphique libre : Snake QR (C99 Win32/GDI, MIT, Sacode/MattKC).

    python3 tools/tests/snakeqr-test.py [iso]

Lance `perun /apps/snakeqr.exe` dans QEMU, verifie RegisterClassA SNAKE,
CreateWindowExA 640x480, SetTimer 150 ms et WM_PAINT, envoie VK_RIGHT pour
faire avancer le serpent, capture l'ecran avant/apres et ferme la fenetre
par alt-f4 jusqu'a pe: exit=0.
"""
import hashlib
import importlib.util
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-snakeqr.log"
MON = "/tmp/wc-snakeqr-mon"
QMP = "/tmp/wc-snakeqr-qmp"
QOUT = "/tmp/wc-snakeqr-qemu.out"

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

    mark = len(log_text())
    mon.type_text("perun /apps/snakeqr.exe\n")
    if check(r"win32: RegisterClassA SNAKE", "snakeqr.exe enregistre la classe SNAKE (Win32 GDI)", 35, mark):
        check(r"win32: CreateWindowExA hwnd 0x1 640x480 title 'SNAKE'", "snakeqr.exe cree sa fenetre 640x480 'SNAKE'", 15, mark)
        check(r"win32: SetTimer id 1 every 150 ms", "snakeqr.exe arme le timer 150 ms", 10, mark)
        check(r"win32: WM_PAINT hwnd 0x1", "snakeqr.exe peint par WM_PAINT ring 3", 15, mark)
    time.sleep(0.4)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    p1 = os.path.join(ROOT, "captures", "freeware-snakeqr-01.png")
    p2 = os.path.join(ROOT, "captures", "freeware-snakeqr-02.png")
    qd._shot_png(mon, p1)

    # VK_RIGHT (39) : le serpent avance au tic suivant du timer et repeint.
    mon.key("right")
    check(r"win32: WM_KEYDOWN 39", "fleche droite livree a Snake QR", 8, mark)
    time.sleep(0.8)
    qd._shot_png(mon, p2)

    mon.key("alt-f4")
    check(r"pe: exit=0", "snakeqr.exe ferme proprement (exit 0) apres alt-f4", 20, mark)

    if os.path.exists(p1) and os.path.exists(p2):
        h1 = hashlib.sha256(open(p1, "rb").read()).hexdigest()
        h2 = hashlib.sha256(open(p2, "rb").read()).hexdigest()
        if h1 != h2:
            print("PASS: les captures avant/apres la touche droite different")
        else:
            fail("captures identiques malgre le deplacement du serpent")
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
        print("snakeqr-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("SNAKEQR TEST OK")


if __name__ == "__main__":
    main()
