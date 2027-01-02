#!/usr/bin/env python3
"""Capture WinCraft 0.1.958 proof screenshots: an iron-armored zombie lit by a
torch at night and the fixed-seed 2024 village seen from above.

    python3 tools/shots/wincraft-958-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft, starts Solo, forces 2x SSAA, builds the flat
arena and places a torch, forces a full iron armor set on a zombie with
/armortest (the armor plates show on the model), then reloads the fixed seed
2024 in creative flight and writes:

  /tmp/<prefix>-armored-mob.png : the iron-armored zombie in the arena
  /tmp/<prefix>-village.png     : the fixed-seed 2024 village from above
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc958"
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


def view_now(m):
    pv = len(log_text())
    m.type_text("v")
    mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
    return [int(v) for v in mv.groups()]


def aim(m, vx, vy, vz):
    for _ in range(10):
        ax, ay, az, ayaw, apitch = view_now(m)
        dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
        dy = vy + 1.0 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.35)
    time.sleep(0.4)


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
    m.type_text("/time set night\n")
    wait_for(r"wincraft: cheat time 13000 night=1", 10, p)
    p = len(log_text())
    m.type_text("/arena\n")
    wait_for(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", 10, p)
    time.sleep(0.3)
    # centre the player in the arena cell (as in the 0.1.952 shots)
    ax, ay, az, ayaw, _ = view_now(m)
    p = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ax, ay, az))
    wait_for(r"wincraft: cheat tp ", 8, p)
    time.sleep(0.4)
    # place a torch two cells ahead so the armored zombie is well lit
    p = len(log_text())
    m.type_text("/hold torch 4\n")
    wait_for(r"wincraft: cheat hold \d+ 4\b", 10, p)
    time.sleep(0.3)
    ax, ay, az, ayaw, _ = view_now(m)

    def cell_in_front(yaw_u, dist):
        a = yaw_u * 2 * math.pi / 1024.0
        return ax + int(round(dist * math.sin(a))), az - int(round(dist * math.cos(a)))

    ty = ay - 1
    tx, tz = cell_in_front(ayaw, 2)
    aim(m, tx, ty - 0.5, tz)
    time.sleep(0.4)
    p = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.4)
    m.qmp.button("right", False)
    try:
        wait_for(r"wincraft: torch light 14 at", 10, p)
        print("torch placed at %d,%d,%d" % (tx, ty, tz))
    except RuntimeError:
        print("WARNING: no torch placed")
    # force a full iron armor set on a zombie two blocks ahead, then look at
    # its chest from the torch-lit ground cell
    p = len(log_text())
    m.type_text("/armortest zombie iron\n")
    ms = wait_for(r"wincraft: mob spawn zombie dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 10, p)
    zx, zy, zz = [int(v) for v in ms.groups()]
    print("armored zombie at %d,%d,%d" % (zx, zy, zz))
    time.sleep(0.3)
    fx, fz = cell_in_front(ayaw, 2)
    aim(m, fx, ty + 0.6, fz)
    time.sleep(0.5)
    m.shot("/tmp/%s-armored-mob.png" % PREFIX)
    print("wrote /tmp/%s-armored-mob.png" % PREFIX)

    # ---- village: fixed seed 2024, seen from above in creative flight --
    p = len(log_text())
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 25, p)
    wait_for(r"wincraft: world created seed=2024", 40, p)
    time.sleep(1.0)
    if "wincraft: pointer released" in log_text()[p:] or "wincraft: pointer captured" not in log_text():
        pc = len(log_text())
        m.click(512, 400)
        try:
            wait_for(r"wincraft: pointer captured", 8, pc)
        except RuntimeError:
            pass
    time.sleep(0.4)
    ms = re.findall(r"wincraft: structure village x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text()[p:])
    if not ms:
        print("no village in seed 2024 window; village capture skipped")
        return
    hx, hy, hz = [int(v) for v in ms[0]]
    vx, vz = hx + 11, hz + 11          # crossroads anchor of the village
    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.2)
    m.type_text("/gamemode creative\n")
    time.sleep(0.2)
    m.type_text("/fly\n")
    time.sleep(0.2)
    px = max(4, min(123, vx)); pz = max(4, min(123, vz + 5))
    cam_y = min(62, hy + 22)
    m.type_text("/tp %d %d %d\n" % (px, cam_y, pz))
    wait_for(r"wincraft: cheat tp ", 8, p)
    for _ in range(5):
        m.type_text("v")
        time.sleep(0.2)
    aim(m, vx, hy - 2, vz)
    time.sleep(0.6)
    m.shot("/tmp/%s-village.png" % PREFIX)
    print("wrote /tmp/%s-village.png" % PREFIX)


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
        run(proc)
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    print("WINCRAFT 958 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
