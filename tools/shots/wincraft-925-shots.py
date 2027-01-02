#!/usr/bin/env python3
"""Capture WinCraft 0.1.925 proof screenshots (enchanting table + armor on the arm): the enchanting table screen with
its three offers (cost in levels and lapis), the bow in the table slot, the
lapis-lazuli in the hotbar and 20 experience levels.

    python3 tools/shots/wincraft-893-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft from its desktop icon, forces the real 2x SSAA
renderer with /aa ssaa, asks /arena, /xp 20 and /enchanttest (8 lapis and a
real enchanting table 2 blocks ahead), readies the bow, aims at the table,
right-clicks to open the 3-offer screen, puts the bow in the table slot, hovers
the first offer and writes /tmp/<prefix>-enchant.png plus the serial log
/tmp/<prefix>-cap.log.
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc925"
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
    wait_for(r"wincraft: frame 818x581 render 1636x1162 aa ssaa2x full-res", 25, p)
    time.sleep(1.0)

    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.3)
    m.type_text("/arena\n")
    wait_for(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", 10, p)
    time.sleep(0.3)
    m.type_text("/xp 20\n")
    wait_for(r"wincraft: cheat xp level=20\b", 10, p)
    m.type_text("/enchanttest\n")
    mt = wait_for(r"wincraft: cheat enchanttest table=(-?\d+),(-?\d+),(-?\d+)", 10, p)
    tx, ty, tz = [int(v) for v in mt.groups()]
    m.type_text("/hold bow 1\n")
    wait_for(r"wincraft: cheat hold 217 1\b", 10, p)
    time.sleep(0.5)

    # aim at the table centre (tx+0.5, ty+0.5, tz+0.5) through the view command
    import math
    for _ in range(8):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = tx + 0.5 - (ax + 0.5); dz = tz + 0.5 - (az + 0.5)
        dy = ty + 0.5 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)

    pe = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.08)
    m.qmp.button("right", False)
    wait_for(r"wincraft: enchanting table opened", 8, pe)
    ml = wait_for(r"wincraft: layout 10 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 8, pe)
    wx, wy, ww, wh = [int(v) for v in ml.groups()]
    px = wx + max(4, (ww - 352) // 2)
    py = wy + max(4, (wh - 332) // 2)
    # pick up the bow (hotbar slot 0) and drop it in the enchanting slot
    time.sleep(0.5)
    m.move_to(px + 32, py + 300)
    time.sleep(0.3)
    m.click(px + 32, py + 300)
    time.sleep(0.5)
    m.move_to(px + 44, py + 88)
    time.sleep(0.3)
    m.click(px + 44, py + 88)
    wait_for(r"wincraft: enchant table put Arc", 8, pe)
    time.sleep(0.4)
    # hover the first offer: it lights up with its name, level and cost
    m.move_to(px + 214, py + 46)
    time.sleep(0.6)
    m.shot("/tmp/%s-enchant.png" % PREFIX)
    time.sleep(0.5)
    # close the table (E returns the enchanted bow), wear the diamond set and
    # capture the first-person arm with the armor bands
    m.type_text("e")
    wait_for(r"wincraft: enchant table return Arc", 8, pe)
    time.sleep(0.5)
    pa = len(log_text())
    m.type_text("/armor diamond\n")
    wait_for(r"wincraft: cheat armor tier=3 points=20", 10, pa)
    time.sleep(0.3)
    m.move_rel(180, 0)
    time.sleep(0.6)
    m.shot("/tmp/%s-armor.png" % PREFIX)
    time.sleep(0.5)

def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith(PREFIX + "-") and f.endswith((".ppm", ".png")):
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
    print("WINCRAFT 925 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
