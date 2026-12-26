#!/usr/bin/env python3
"""Quick WinCraft visual check in QEMU: boot the ISO, open WinCraft from its
desktop icon, capture the title screen, start Solo, capture the game view
(and one after turning the camera with the mouse), print the fps samples.

    python3 tools/shots/wincraft-shot.py [iso]

Screenshots go to /tmp/wc-b8-shot-*.ppm (1024x768, whole screen).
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
LOG = "/tmp/wc-b8-shot.log"
MON = "/tmp/wc-b8-shot-mon"
QMP = "/tmp/wc-b8-shot-qmp"
QOUT = "/tmp/wc-b8-shot-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


def log_text():
    try:
        with open(LOG, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pattern, timeout=30.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        m = rx.search(log_text()[start:])
        if m:
            return m
        time.sleep(0.15)
    raise RuntimeError("timeout waiting for %r (log tail: %r)" % (pattern, log_text()[-300:]))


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
           "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
           "-serial", "file:" + LOG, "-monitor", "unix:" + MON + ",server,nowait",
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


def run():
    wait_for(r"boot: desktop ready", 60)
    if "wm: login ready" in log_text():
        m = qd.Monitor(MON, LOG)
        m.qmp = qd.Qmp(QMP)
        m.qmp.chord("ret")
        wait_for(r"wm: unlocked|wm: login session", 15)
    m = qd.Monitor(MON, LOG)
    m.qmp = qd.Qmp(QMP)
    time.sleep(1.5)
    if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    m.double_click(374, 534)          # WinCraft desktop icon
    wait_for(r"wincraft: title ready", 20)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-shot-title.ppm")
    m.shot("/tmp/wc-b8-shot-title2.ppm")   # a moment later: panorama has turned
    t0 = time.time()
    m.click(512, 333)                 # Solo
    wait_for(r"wincraft: world created seed=\d+", 25)
    print("world created in %.1f s" % (time.time() - t0))
    time.sleep(6.0)
    m.shot("/tmp/wc-b8-shot-play.ppm")
    # turn right with small relative mouse moves, then look slightly down
    for _ in range(8):
        m.move_rel(18, 0)
        time.sleep(0.12)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-shot-turn.ppm")
    for _ in range(4):
        m.move_rel(0, 8)
        time.sleep(0.12)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-shot-down.ppm")
    fps = [int(x) for x in re.findall(r"wincraft: fps (\d+)", log_text())]
    print("fps samples:", fps)


if __name__ == "__main__":
    main()
