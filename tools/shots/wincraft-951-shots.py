#!/usr/bin/env python3
"""Capture WinCraft 0.1.951 proof screenshots (village chest, hostile mobs).

    python3 tools/shots/wincraft-951-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft, starts a Solo world, forces 2x SSAA, builds
the flat arena, places a village chest with /chesttest, opens it and takes:

  /tmp/<prefix>-chest.png : the 27-slot chest screen with the weighted
                            village loot in the first slots
  /tmp/<prefix>-mobs.png  : a zombie, a skeleton and a creeper summoned
                            around the player at night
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc949"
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


def aim(m, vx, vy, vz):
    for _ in range(10):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
        dy = vy + 1.0 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    time.sleep(0.5)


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

    # ---- village chest screen ---------------------------------------------
    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.3)
    m.type_text("/arena\n")
    wait_for(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", 10, p)
    time.sleep(0.3)
    p = len(log_text())
    m.type_text("/chesttest\n")
    mc = wait_for(r"wincraft: cheat chesttest x=(-?\d+) y=(-?\d+) z=(-?\d+)", 10, p)
    cx, cy, cz = [int(v) for v in mc.groups()]
    time.sleep(0.4)
    opened = False
    for _try in range(5):
        aim(m, cx, cy - 0.5, cz)
        time.sleep(0.8)
        p = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.6)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 8, p)
            opened = True
            break
        except RuntimeError:
            time.sleep(0.6)
    if not opened:
        raise RuntimeError("the village chest did not open")
    wait_for(r"wincraft: layout 5 x=\d+ y=-?\d+ w=\d+ h=\d+", 20, p)
    time.sleep(1.4)
    m.shot("/tmp/%s-chest.png" % PREFIX)
    time.sleep(0.5)
    m.type_text("e")
    time.sleep(0.8)

    # ---- hostile mobs at night, lit by a torch ----------------------------
    p = len(log_text())
    m.type_text("/time set night\n")
    wait_for(r"wincraft: cheat time 13000 night=1", 10, p)
    time.sleep(0.4)
    p = len(log_text())
    m.type_text("/hold torch 4\n")
    wait_for(r"wincraft: cheat hold \d+ 4\b", 10, p)
    time.sleep(0.3)
    pv = len(log_text())
    m.type_text("v")
    mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
    ax, ay, az, ayaw, _ap = [int(v) for v in mv.groups()]
    import math as _m
    def cell_in_front(yaw_u, dist):
        a = yaw_u * 2 * _m.pi / 1024.0
        return ax + int(round(dist * _m.sin(a))), az - int(round(dist * _m.cos(a)))
    tx, tz = cell_in_front(ayaw, 2)
    ty = ay - 1
    aim(m, tx, ty - 0.5, tz)          # look down at the ground cell ahead
    time.sleep(0.4)
    p = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.4)
    m.qmp.button("right", False)
    try:
        wait_for(r"wincraft: torch light 14 at", 10, p)
        print("torch placed at %d,%d,%d" % (tx, ty, tz))
    except RuntimeError:
        print("WARNING: no torch placed, the mobs will be dark")

    for nm, dist, delta in (("zombie", 3, -70), ("creeper", 2, 0), ("skeleton", 4, 70)):
        sx, sz = cell_in_front(ayaw + delta, 3)
        aim(m, sx, ty - 0.5, sz)
        time.sleep(0.4)
        p = len(log_text())
        m.type_text("/summon %s %d\n" % (nm, dist))
        wait_for(r"wincraft: mob spawn %s dist=%d" % (nm, dist), 10, p)
        time.sleep(0.3)

    fx, fz = cell_in_front(ayaw, 3)
    aim(m, fx, ty - 0.5, fz)
    time.sleep(0.4)
    m.shot("/tmp/%s-mobs.png" % PREFIX)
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
    print("WINCRAFT 951 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
