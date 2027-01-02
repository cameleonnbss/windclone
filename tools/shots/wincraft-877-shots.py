#!/usr/bin/env python3
"""Capture WinCraft 0.1.882 proof screenshot: bow drawn at a villager.

    python3 tools/shots/wincraft-877-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft from its desktop icon, forces the real 2x SSAA
renderer with /aa ssaa, gives arrows and a bow, spawns a villager 3 blocks
ahead, holds the right button so the bow is drawn, then fires. Writes
/tmp/<prefix>-arc.ppm (bow drawn, villager in view) and the serial log in
/tmp/<prefix>-cap.log (bow draw, bow shot charge=..., player arrow hit ...).
"""
import os
import re
import signal
import socket
import subprocess
import sys
import time
import importlib.util

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc877"
LOG = "/tmp/%s-cap.log" % PREFIX
MON = "/tmp/%s-cap-mon" % PREFIX
QMP = "/tmp/%s-cap-qmp" % PREFIX
QOUT = "/tmp/%s-cap-qemu.out" % PREFIX

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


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
    raise RuntimeError("timeout waiting for %r (last log: %r)" % (pattern, log_text()[-400:]))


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


def click(m, x, y):
    m.move_to(x, y)
    time.sleep(0.35)
    m.click(x, y)
    time.sleep(0.35)


def run(proc):
    wait_for(r"boot: desktop ready", 150)
    m = qd.Monitor(MON, LOG)
    m.qmp = qd.Qmp(QMP)
    if "wm: login ready" in log_text():
        m.qmp.chord("ret")
        wait_for(r"wm: unlocked|wm: login session", 15)
    time.sleep(1.5)
    if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)
    m.double_click(374, 534)
    wait_for(r"wincraft: opened", 20)
    wait_for(r"wincraft: title ready", 20)
    time.sleep(0.8)

    click(m, 512, 333)                       # Solo
    wait_for(r"wincraft: world created seed=\d+", 60)
    time.sleep(1.0)
    click(m, 500, 300)                       # capture the pointer
    wait_for(r"wincraft: pointer captured", 15)
    p = len(log_text())
    m.type_text("/aa ssaa\n")
    wait_for(r"wincraft: cheat aa ssaa", 15, p)
    wait_for(r"wincraft: render aa ssaa2x aniso on", 15, p)
    wait_for(r"wincraft: frame 818x581 render 1636x1162 aa ssaa2x full-res", 25, p)
    time.sleep(1.0)

    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.4)
    m.type_text("/give arrow 8\n")
    wait_for(r"wincraft: cheat give 217 8\b", 10, p)
    m.type_text("/mob villager 3\n")
    wait_for(r"wincraft: mob spawn villager dist=3", 10, p)
    m.type_text("/hold bow 1\n")
    wait_for(r"wincraft: cheat hold 215 1\b", 10, p)
    time.sleep(0.6)

    # hold right: the bow is drawn (charge grows to 100 over 1 s of game time)
    pd = len(log_text())
    m.qmp.button("right", True)
    wait_for(r"wincraft: bow draw", 6, pd)
    t0 = time.time()
    while time.time() - t0 < 2.5 and "wincraft: bow shot" not in log_text()[pd:]:
        time.sleep(0.05)
    # keep the bow drawn for the screenshot only when it has not fired yet
    if "wincraft: bow shot" not in log_text()[pd:]:
        m.shot("/tmp/%s-arc.ppm" % PREFIX)
    m.qmp.button("right", False)
    ps = len(log_text())
    try:
        wait_for(r"wincraft: bow shot charge=\d+ dmg=\d+", 15, ps)
        m.shot("/tmp/%s-arc.ppm" % PREFIX)
    except RuntimeError:
        pass
    try:
        wait_for(r"wincraft: player arrow hit villager|wincraft: arrow stuck|wincraft: arrow drop", 10, ps)
    except RuntimeError:
        pass
    time.sleep(0.5)
    if not os.path.exists("/tmp/%s-arc.ppm" % PREFIX):
        m.shot("/tmp/%s-arc.ppm" % PREFIX)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith(PREFIX + "-") and f.endswith(".ppm"):
            try:
                os.remove("/tmp/" + f)
            except OSError:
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
        run(proc)
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    print("WINCRAFT 877 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
