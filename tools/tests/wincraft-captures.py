#!/usr/bin/env python3
"""Take WinCraft proof screenshots inside QEMU (real PS/2 input only).

    python3 tools/tests/wincraft-captures.py [iso]

Boots the ISO, opens WinCraft from its desktop icon, starts a Solo world and
writes full-screen PPM dumps to /tmp/wc-cap-*.ppm:

  title          title screen (logo, splash, buttons)
  play           first seconds of the world (HUD: hearts, hunger, XP bar)
  select         looking down at a block (selection contour, HUD)
  mob-N          camera aimed at the mob of each "wincraft: mob spawn" line
                 (the log gives mob and player cells and the view angles)
  night-a/b      starry night sky, camera tilted up

The serial log lines include the player cell and view direction
(`wincraft: view ...`, `wincraft: mob spawn ... x= y= z= px= py= pz= yaw=
pitch=`), so the camera can be pointed at a mob or at the sky by relative
PS/2 mouse moves (sensitivity 5 -> 1 angle unit per pixel, 1024 units/turn).
The client area of the WinCraft window in the 1024x768 desktop is the
rectangle (101,98)-(919,679), 818x581, used when cropping to PNG.
"""
import importlib.util
import math
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-cap.log"
MON = "/tmp/wc-cap-mon"
QMP = "/tmp/wc-cap-qmp"
QOUT = "/tmp/wc-cap-qemu.out"
PREFIX = "/tmp/wc-cap-"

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
    raise RuntimeError("timeout waiting for %r (last log: %r)" % (pattern, log_text()[-300:]))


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


VIEW_RE = re.compile(
    r"wincraft: (?:view|mob spawn (\w+) dist=(\d+)) x=(-?\d+) y=(-?\d+) z=(-?\d+)"
    r" px=(-?\d+) py=(-?\d+) pz=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)")


def views():
    out = []
    for m in VIEW_RE.finditer(log_text()):
        g = m.groups()
        out.append({
            "mob": g[0], "x": int(g[2]), "y": int(g[3]), "z": int(g[4]),
            "px": int(g[5]), "py": int(g[6]), "pz": int(g[7]),
            "yaw": int(g[8]), "pitch": int(g[9]),
        })
    return out


def norm_yaw(d):
    return ((d + 512) & 1023) - 512


class Cam:
    """Tracked view direction; the kernel uses 1024 units per turn, Y up."""

    def __init__(self, m):
        self.m = m
        self.yaw = 0
        self.pitch = 0
        self.cursor = 0          # number of view/mob lines already seen

    def resync(self):
        """Read the true view from the last view/mob line. Only call it when
        no mouse move has been sent since that line was logged."""
        vs = views()
        if len(vs) > self.cursor:
            self.cursor = len(vs)
            self.yaw = vs[-1]["yaw"]
            self.pitch = vs[-1]["pitch"]
            return vs[-1]
        return None

    def turn(self, dyaw, dpitch):
        dyaw = norm_yaw(dyaw)
        dx = dyaw
        dy = -dpitch
        while dx or dy:
            sx = max(-100, min(100, dx))
            sy = max(-100, min(100, dy))
            self.m.cmd("mouse_move %d %d" % (sx, sy), settle=0.16)
            dx -= sx
            dy -= sy
        self.yaw = (self.yaw + dyaw) & 1023
        self.pitch += dpitch
        if self.pitch > 185:
            self.pitch = 185
        if self.pitch < -185:
            self.pitch = -185
        time.sleep(0.4)

    def aim_at(self, tx, ty, tz, v, eye_y=1.62, keep_pitch=False):
        dx = tx - (v["px"] + 0.5)
        dz = tz - (v["pz"] + 0.5)
        dy = ty - (v["py"] + eye_y)
        tyaw = int(round(math.atan2(dx, -dz) * 1024.0 / (2 * math.pi)))
        h = math.hypot(dx, dz)
        tpitch = self.pitch if keep_pitch else int(round(math.atan2(dy, h) * 1024.0 / (2 * math.pi)))
        self.turn(tyaw - self.yaw, tpitch - self.pitch)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith("wc-cap-") and f.endswith(".ppm"):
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
        run()
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    print("captures done:", sorted(f for f in os.listdir("/tmp") if f.startswith("wc-cap-") and f.endswith(".ppm")))


def run():
    wait_for(r"boot: desktop ready", 90)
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

    m.double_click(374, 534)
    wait_for(r"wincraft: opened", 15)
    wait_for(r"wincraft: title ready", 15)
    time.sleep(2.0)
    m.shot(PREFIX + "title.ppm")
    print("title shot")

    m.click(512, 333)   # Solo
    wait_for(r"wincraft: world created seed=\d+", 25)
    wait_for(r"wincraft: view x=", 10)
    cam = Cam(m)
    v0 = cam.resync()
    time.sleep(1.5)

    def mob_lines():
        return [v for v in views() if v["mob"]]

    def shoot_mob(v, tag, yoff=1.3, twice=False, walk=0.0):
        cam.resync()        # lines logged while no mouse move: true view
        cam.aim_at(v["x"] + 0.5, v["y"] + yoff, v["z"] + 0.5, v)
        if walk > 0:
            m.qmp.key_event("w", True)      # walk toward the mob, still aiming
            time.sleep(walk)
            m.qmp.key_event("w", False)
            time.sleep(0.3)
        cam.cursor = len(views())
        m.shot(PREFIX + tag + ".ppm")
        print(tag, v["mob"], "at", v["x"], v["y"], v["z"], "player", v["px"], v["py"], v["pz"])
        if twice:
            time.sleep(1.5)
            cam.cursor = len(views())
            m.shot(PREFIX + tag + "b.ppm")
        return True

    # day passive mobs: one spawn line every 2 s until 6; aim right after each
    done = 0
    got = 0
    deadline = time.time() + 16
    while got < 5 and time.time() < deadline:
        ml = mob_lines()
        if done >= len(ml):
            time.sleep(0.2)
            continue
        v = ml[done]
        done += 1
        if shoot_mob(v, "mob-%d" % got, twice=True, walk=1.2):
            got += 1

    # HUD: hearts, hunger, XP bar, hotbar
    m.shot(PREFIX + "play.ppm")
    print("play shot")

    # selection contour: look down at the ground ahead
    cam.turn(0, 100 - cam.pitch)
    cam.cursor = len(views())
    time.sleep(0.5)
    m.shot(PREFIX + "select.ppm")
    print("select shot")

    # night sky: wait for nightfall, then tilt the camera up
    wait_for(r"wincraft: night\n", 320, max(0, len(log_text()) - 6000))
    print("night")
    time.sleep(7.0)
    cam.resync()
    cam.turn(0, 90 - cam.pitch)
    cam.cursor = len(views())
    m.shot(PREFIX + "night-a.ppm")
    time.sleep(6.0)
    cam.turn(180, 100 - cam.pitch)
    cam.cursor = len(views())
    m.shot(PREFIX + "night-b.ppm")
    print("night shots")

    # hostiles walk toward the player: aim at each new night spawn line
    done = len(mob_lines())
    got = 0
    deadline = time.time() + 12
    while got < 2 and time.time() < deadline:
        ml = mob_lines()
        if done >= len(ml):
            time.sleep(0.2)
            continue
        v = ml[done]
        done += 1
        if v["mob"] in ("zombie", "spider", "creeper", "skeleton"):
            if shoot_mob(v, "hostile-%d" % got, yoff=1.0):
                got += 1


if __name__ == "__main__":
    main()
