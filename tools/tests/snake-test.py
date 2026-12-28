#!/usr/bin/env python3
"""Quatrieme vrai executable Windows libre : Snake (assembleur x86-64, MIT).

    python3 tools/tests/snake-test.py [iso]

Compile avec nasm + mingw-w64 depuis resources/freeware/snake.asm (source et
licence MIT du depot Anames-dex/Snake-Made-in-Assembly), snake.exe est un vrai
programme graphique Win32 GDI : fenetre, double buffer GDI, RoundRect,
DrawTextA, clavier. Ce scenario le lance dans QEMU via `perun /apps/snake.exe`,
verifie la fenetre creee par le chargeur PE/Win32 et capture l'ecran.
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
LOG = "/tmp/wc-snake.log"
MON = "/tmp/wc-snake-mon"
QMP = "/tmp/wc-snake-qmp"
QOUT = "/tmp/wc-snake-qemu.out"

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
    mon.type_text("perun /apps/snake.exe\n")
    if check(r"win32: RegisterClassExA ", "snake.exe enregistre sa classe de fenetre", 25, mark):
        check(r"win32: CreateWindowExA hwnd 0x1 \d+x\d+ title", "snake.exe cree sa fenetre Win32", 10, mark)
    # WM_KEYDOWN livre depuis le clavier PS/2 reel : Espace demarre la partie
    # (SetTimer 1 actif, le message loop de snake reste bloque et peint).
    mon.key("spc")
    check(r"win32: SetTimer id 1 every \d+ ms", "snake.exe demarre la partie (WM_KEYDOWN VK_SPACE -> SetTimer)", 8, mark)
    mon.key("up")
    check(r"wm: anim open 0 done", "fenetre Snake affichee par le compositeur", 6, mark)
    time.sleep(0.1)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-snake-01.png"))
    check(r"pe: exit=0", "snake.exe sort proprement (exit 0) apres la partie", 8, mark)
    time.sleep(0.3)
    qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-snake-02.png"))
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
        print("snake-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("SNAKE TEST OK")


if __name__ == "__main__":
    main()
