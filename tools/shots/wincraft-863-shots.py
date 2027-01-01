#!/usr/bin/env python3
"""Capture WinCraft 0.1.863 rendering proof screenshots (full-res 2x SSAA).

    python3 tools/shots/wincraft-859-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft from its desktop icon, forces the real 2x SSAA
renderer with /aa ssaa and writes full-screen PPM dumps to
/tmp/<prefix>-<name>.ppm. The serial log is kept in
/tmp/<prefix>-cap.log (render path proof, cheat lines, "wincraft: prof" lines).

Views:
  eau-a / eau-b      seed 2024, hovering above the logged water column, two
                     shots about one second apart: scrolling water texture
  ombres             seed 2024 at the spawn, morning sun, a cow at 3 blocks
                     and a pig at 5: soft block shadows and soft mob shadows
  nether-a/nether-b  through the /portaltest portal: Nether sky and haze on
                     the arrival shelf, two shots about one second apart
"""
import importlib.util
import math
import os
import re
import signal
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc863"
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


def rclick(m):
    m.qmp.button("right", True)
    time.sleep(0.5)
    m.qmp.button("right", False)
    time.sleep(0.3)


def move_chunks(m, dx, dy, step=20, pause=0.15):
    """Mouse move in small steps: on the emulated host the PS/2 delta
    packets of one large move can be dropped between slow frames."""
    while dx or dy:
        sx = max(-step, min(step, dx))
        sy = max(-step, min(step, dy))
        m.move_rel(sx, sy)
        time.sleep(pause)
        dx -= sx
        dy -= sy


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

    # Solo world, pointer captured, then force the real 2x SSAA renderer
    click(m, 512, 333)
    wait_for(r"wincraft: world created seed=\d+", 60)
    time.sleep(1.0)
    m.qmp.chord("9")                  # empty hotbar slot 9
    time.sleep(0.3)
    click(m, 500, 300)
    wait_for(r"wincraft: pointer captured", 15)
    p = len(log_text())
    m.type_text("/aa ssaa\n")
    wait_for(r"wincraft: cheat aa ssaa", 15, p)
    wait_for(r"wincraft: render aa ssaa2x aniso on", 15, p)
    wait_for(r"wincraft: frame 818x581 render 1636x1162 aa ssaa2x full-res", 20, p)
    time.sleep(1.0)

    def view():
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    def set_pitch(target):
        """Aim the pitch (positive = up) with real mouse moves until it is
        within 4 units of the target."""
        for _ in range(8):
            pitch_v = view()[4]
            dp = target - pitch_v
            if abs(dp) <= 4:
                break
            m.move_rel(0, max(-60, min(60, -dp)))
            time.sleep(0.3)

    # ---- water: seed 2024, hover above the logged water column -------------
    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.4)
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 40, p)
    wait_for(r"wincraft: world created seed=2024\b", 60, p)
    time.sleep(4.0)
    vx, vy, vz, _, _ = view()
    wts = re.findall(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", log_text())
    if not wts:
        raise RuntimeError("no test water column in the log")
    wx, wy, wz = (int(v) for v in wts[-1])
    m.type_text("/fly\n")
    wait_for(r"wincraft: cheat fly on", 10)
    m.type_text("/tp %d %d %d\n" % (wx, wy + 4, wz))
    wait_for(r"wincraft: cheat tp %d,%d,%d" % (wx, wy + 4, wz), 10)
    time.sleep(1.5)
    set_pitch(-110)                   # tilt the view down on the water
    time.sleep(2.5)
    m.shot("/tmp/%s-eau-a.ppm" % PREFIX)
    time.sleep(0.6)
    m.shot("/tmp/%s-eau-b.ppm" % PREFIX)

    # ---- soft shadows: low morning sun at the dry spawn, cow and pig close by
    # four headings (90 degrees apart) so the tree and mob shadows are seen
    # from a side where they fall into view; the clearest one is kept in docs
    p = len(log_text())
    m.type_text("/time set 2200\n")
    time.sleep(0.5)
    m.type_text("/tp %d %d %d\n" % (vx, vy, vz))
    wait_for(r"wincraft: cheat tp %d,%d,%d" % (vx, vy, vz), 10)
    m.type_text("/fly\n")
    wait_for(r"wincraft: cheat fly off", 10)
    time.sleep(2.5)
    set_pitch(-40)                    # slightly down on the ground
    m.type_text("/mob cow 3\n")
    wait_for(r"wincraft: mob spawn cow", 10)
    m.type_text("/mob pig 5\n")
    time.sleep(2.0)
    for i in range(4):
        if i:
            move_chunks(m, 256, 0, step=24, pause=0.12)   # quarter turn
            time.sleep(1.5)
        else:
            time.sleep(1.0)
        m.shot("/tmp/%s-ombres-%d.ppm" % (PREFIX, i + 1))

    # ---- Nether: obsidian frame, flint and steel, walk in ------------------
    def aim_at(bx, by, bz):
        try:
            for _ in range(8):
                vx, vy, vz, yaw_v, pitch_v = view()
                ddx = bx - (vx + 0.5)
                ddz = bz - (vz + 0.5)
                ddy = by - (vy + 1.62)
                tyaw = int(round(math.atan2(ddx, -ddz) * 1024 / (2 * math.pi)))
                dyaw = ((tyaw - yaw_v + 512) & 1023) - 512
                tpitch = int(round(math.atan2(ddy, math.hypot(ddx, ddz)) * 1024 / (2 * math.pi)))
                dp = tpitch - pitch_v
                if abs(dyaw) <= 6 and abs(dp) <= 6:
                    break
                m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
                time.sleep(0.3)
        except RuntimeError:
            pass

    p = len(log_text())
    m.type_text("/portaltest\n")
    try:
        mf = wait_for(r"wincraft: portaltest frame ix=(\d+) iy=(\d+) iz=(\d+) target=(\d+),(\d+),(\d+)", 20, p)
        ix, iy, iz, tx, ty, tz = [int(v) for v in mf.groups()]
    except RuntimeError:
        raise SystemExit("portaltest rig missing")
    # step onto the stone platform right in front of the frame so the bottom
    # frame block is inside the reach of the flint and steel
    pp = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ix, iy, iz + 1))
    wait_for(r"wincraft: cheat tp %d,%d,%d" % (ix, iy, iz + 1), 8, pp)
    time.sleep(1.2)
    aim_at(tx + 0.5, ty + 0.95, tz + 0.5)
    time.sleep(0.3)
    ph = len(log_text())
    m.type_text("/hold flint_and_steel 1\n")
    wait_for(r"wincraft: cheat hold \d+ 1\b", 8, ph)
    time.sleep(0.4)
    pl = len(log_text())
    lit = False
    for attempt in range(4):
        m.qmp.button("right", True)
        time.sleep(0.35)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: nether portal lit x=%d y=%d z=%d axis=x\b" % (ix, iy, iz), 3, pl)
            lit = True
            break
        except RuntimeError:
            aim_at(tx + 0.5, ty + 0.6 + 0.1 * attempt, tz + 0.5)
            time.sleep(0.3)
    if not lit:
        raise SystemExit("portal never lit")
    pe = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ix, iy, iz))
    wait_for(r"wincraft: nether enter x=\d+ y=\d+ z=\d+", 30, pe)
    wait_for(r"wincraft: dimension nether ", 15, pe)
    mr = wait_for(r"wincraft: nether portal arrived x=(\d+) y=(\d+) z=(\d+)", 10, pe)
    ax, ay, az = [int(v) for v in mr.groups()]
    pturn = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ax - 3, ay, az + 2))
    wait_for(r"wincraft: cheat tp %d,%d,%d" % (ax - 3, ay, az + 2), 8, pturn)
    move_chunks(m, 300, 0, step=30, pause=0.15)
    set_pitch(35)                     # tilt up: Nether sky above the lava sea
    time.sleep(2.0)
    m.shot("/tmp/%s-nether-a.ppm" % PREFIX)
    time.sleep(0.9)
    m.shot("/tmp/%s-nether-b.ppm" % PREFIX)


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
    print("WINCRAFT 863 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
