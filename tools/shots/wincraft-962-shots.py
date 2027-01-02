#!/usr/bin/env python3
"""Capture the WinCraft 0.1.962 proof screenshot: the fixed-seed 2024 village in
a clean overview (hover flight with /fly, no camera fall).

    python3 tools/shots/wincraft-962-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft, starts Solo, forces 2x SSAA, reloads the fixed
seed 2024, hovers with /fly (cheat fly keeps the altitude, so the camera
stays up), teleports above the crossroads of the village and looks down at
it. Writes /tmp/<prefix>-village.png.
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc962"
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
    for _ in range(12):
        ax, ay, az, ayaw, apitch = view_now(m)
        dx = vx + 0.5 - (ax + 0.5)
        dz = vz + 0.5 - (az + 0.5)
        dy = vy + 0.5 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, dp)))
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

    # ---- village overview: fixed seed 2024, hover with /fly ---------------
    p = len(log_text())
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 25, p)
    wait_for(r"wincraft: world created seed=2024", 40, p)
    time.sleep(1.0)
    if "wincraft: pointer captured" not in log_text()[p:] or "wincraft: pointer released" in log_text()[p:]:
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
    else:
        hx, hy, hz = [int(v) for v in ms[0]]
        vx, vz = hx + 11, hz + 11          # crossroads anchor of the village
        p = len(log_text())
        m.type_text("/time set 6000\n")
        time.sleep(0.5)
        # /fly alone keeps the altitude: /gamemode creative already sets the
        # fly flag, so a second /fly used to toggle it off and the camera fell
        m.type_text("/god\n")
        time.sleep(0.3)
        m.type_text("/fly\n")
        wait_for(r"wincraft: cheat fly on", 10, p)
        px = max(6, min(121, vx))
        pz = max(6, min(121, vz + 12))
        cam_y = min(57, hy + 16)
        pt = len(log_text())
        m.type_text("/tp %d %d %d\n" % (px, cam_y, pz))
        wait_for(r"wincraft: cheat tp ", 8, pt)
        for _ in range(3):
            m.type_text("v")
            time.sleep(0.25)
        # the window can slide right after a world load: the view log gives
        # the current local coordinates of the same physical player cell, so
        # the village anchor shifts by the same delta (view - teleport)
        vstart = view_now(m)
        sx = vstart[0] - px
        sz = vstart[2] - pz
        tx, tz = vx + sx, vz + sz
        print("village anchor local %d,%d (shift %d,%d)" % (tx, tz, sx, sz))
        aim(m, tx, hy, tz)
        v0 = view_now(m)
        time.sleep(0.8)
        for _ in range(3):
            m.type_text("v")
            time.sleep(0.2)
        v1 = view_now(m)
        print("village camera y before/after: %d -> %d (hover)" % (v0[1], v1[1]))
        if v1[1] != cam_y:
            print("WARNING: camera did not hold the teleport altitude")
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
    print("WINCRAFT 962 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
