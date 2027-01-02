#!/usr/bin/env python3
"""Capture WinCraft 0.1.944 proof screenshots (alambic, potions, HUD effects).

    python3 tools/shots/wincraft-944-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft, starts a Solo world, forces 2x SSAA, builds
the flat arena and the /brewtest rig (brewing stand, water block, bottles,
ingredients), gives the six potion items, drinks an extended strength and an
extended speed potion so the two effect icons show in the HUD, then writes:

  /tmp/<prefix>-inventory.png : the inventory with the potion bottles,
                                sugar, ghast tear and redstone dust icons
  /tmp/<prefix>-alambic.png   : the brewing stand in the world, a potion in
                                hand and the strength/speed HUD effect icons
"""
import os
import re
import signal
import socket
import subprocess
import sys
import time
import importlib.util
import math

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc944"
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
    m.type_text("/brewtest\n")
    mb = wait_for(r"wincraft: cheat brewtest stand=(-?\d+),(-?\d+),(-?\d+)", 10, p)
    sx, sy, sz = [int(v) for v in mb.groups()]
    time.sleep(0.4)

    # every potion bottle and ingredient in the inventory for the icons shot
    for nm in ("glass_bottle", "potion_water", "potion_awkward", "potion_healing",
               "sugar", "ghast_tear", "redstone_dust"):
        p = len(log_text())
        m.type_text("/give %s 2\n" % nm)
        wait_for(r"wincraft: cheat give \d+ 2", 8, p)

    # drink an extended strength potion and an extended speed potion
    for nm, eff in (("potion_strength_long", "strength"), ("potion_speed_long", "speed")):
        p = len(log_text())
        m.type_text("/hold %s 1\n" % nm)
        wait_for(r"wincraft: cheat hold \d+ 1", 8, p)
        time.sleep(0.3)
        for _ in range(4):
            m.move_rel(0, -60)
            time.sleep(0.15)
        time.sleep(0.3)
        p = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.1)
        m.qmp.button("right", False)
        wait_for(r"wincraft: potion drank .* effect=%s .*%s=9600" % (eff, eff), 8, p)
        time.sleep(0.3)

    # hold a healing potion and open the inventory: potion bottle icons + HUD
    p = len(log_text())
    m.type_text("/hold potion_healing 1\n")
    wait_for(r"wincraft: cheat hold \d+ 1", 8, p)
    time.sleep(0.4)
    m.type_text("e")
    time.sleep(1.2)
    m.shot("/tmp/%s-inventory.png" % PREFIX)
    time.sleep(0.4)
    m.type_text("e")
    time.sleep(0.8)

    # look at the brewing stand: block in the world, potion in hand, HUD icons
    for _ in range(10):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = sx + 0.5 - (ax + 0.5); dz = sz + 0.5 - (az + 0.5)
        dy = sy + 0.9 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.35)
    time.sleep(1.0)
    m.shot("/tmp/%s-alambic.png" % PREFIX)
    time.sleep(0.5)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for nm in ("cap.log", "cap-mon", "cap-qmp", "cap-qemu.out"):
        try:
            os.remove("/tmp/%s-%s" % (PREFIX, nm))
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
    print("WINCRAFT 944 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
