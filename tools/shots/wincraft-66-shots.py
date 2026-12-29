#!/usr/bin/env python3
"""Capture the 0.1.780 WinCraft proof screenshots inside QEMU.

    python3 tools/shots/wincraft-66-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon and starts a Solo world,
then writes full-screen PPM dumps to /tmp/wc66-*.ppm (convert with
tools/shots/wc-ppm2png.py):

  pluie   /weather rain at noon: darker sky, rain streaks
  village a generated village house seen from above (roof, glass windows)
  fumee   inside the house near its torch: torch smoke particles
  eau     hovering above the logged deep water column: water edges/foam
  feu     near the logged lava cell: fire embers and lava glow
"""
import importlib.util
import os
import re
import signal
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc66-cap.log"
MON = "/tmp/wc66-cap-mon"
QMP = "/tmp/wc66-cap-qmp"
QOUT = "/tmp/wc66-cap-qemu.out"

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


def run(proc):
    wait_for(r"boot: desktop ready", 120)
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
    time.sleep(0.6)
    m.click(512, 333)          # Solo
    wait_for(r"wincraft: world created seed=\d+", 40)
    pos = len(log_text())
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 20)
    time.sleep(1.5)
    wait_for(r"wincraft: test water x=\d+ y=\d+ z=\d+", 15)
    wait_for(r"wincraft: structures village count=\d+", 15)
    for line in re.findall(r"wincraft: render (?:soft|fog|water glass|particles)[^\r\n]*", log_text()):
        print("  ", line)
    for line in re.findall(r"wincraft: structures? [^\r\n]*", log_text()):
        print("  ", line)
    def cur_org():
        """Window origin right now: last slide, else the world spawn line."""
        ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text())
        if ms:
            return int(ms[-1][0]), int(ms[-1][1])
        ms = re.findall(r"wincraft: world spawn x=-?\d+ y=-?\d+ z=-?\d+ yaw=-?\d+ org x=(-?\d+) z=(-?\d+)", log_text())
        return (int(ms[-1][0]), int(ms[-1][1])) if ms else (0, 0)

    def tp_abs(ax, ay, az):
        """/tp takes window coordinates: subtract the current origin."""
        o = cur_org()
        m.type_text("/tp %d %d %d\n" % (ax - o[0], ay, az - o[1]))
        time.sleep(0.6)

    def line_org(txt, m):
        OM = re.search(r" org x=(-?\d+) z=(-?\d+)", txt[m.start():m.start() + 160])
        return (int(OM.group(1)), int(OM.group(2))) if OM else (0, 0)

    time.sleep(5.0)            # let the auto anti-aliasing decide
    m.type_text("/time set 6000\n")
    wait_for(r"wincraft: cheat time 6000", 10)
    # pointer lock (lot 0.1.775): the mouse turns the view only once the
    # pointer is captured; the first click in the 3D view captures it and
    # does nothing else in the world
    m.click(512, 250)
    try:
        wait_for(r"wincraft: pointer captured", 8)
    except RuntimeError:
        print("pointer not captured before the shots")
    time.sleep(0.4)
    # 1. rain at noon over open water: fly above the logged deep water
    # column (clear sky all around) and raise the eyes toward the clouds
    wtr = list(re.finditer(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", log_text()))
    if wtr:
        wro = line_org(log_text(), wtr[-1])
        m.type_text("/fly\n")
        time.sleep(0.6)
        tp_abs(int(wtr[-1].group(1)) + wro[0], int(wtr[-1].group(2)) + 5,
               int(wtr[-1].group(3)) + wro[1])
        time.sleep(1.5)
    pos = len(log_text())
    m.type_text("/weather rain\n")
    wait_for(r"wincraft: particles rain on", 15, pos)
    m.move_rel(0, -138)        # pitch -78 -> +60: up toward the rainy sky
    time.sleep(2.0)
    m.shot("/tmp/wc66-pluie.ppm")
    m.type_text("/weather clear\n")
    wait_for(r"wincraft: weather clear", 10, pos)
    time.sleep(1.0)
    # 2. village house from above, then inside at the torch (smoke)
    vs = re.findall(r"wincraft: structure village x=(-?\d+) y=(-?\d+) z=(-?\d+) org x=(-?\d+) z=(-?\d+)", log_text())
    if vs:
        vo = (int(vs[-1][3]), int(vs[-1][4]))
        vx, vy, vz = int(vs[-1][0]) + vo[0], int(vs[-1][1]), int(vs[-1][2]) + vo[1]
        print("  village at", vx, vy, vz)
        m.type_text("/fly\n")
        time.sleep(0.6)
        tp_abs(vx + 2, vy + 7, vz + 2)
        m.move_rel(0, 400)     # pitch clamp down: roof, windows
        time.sleep(1.8)
        m.shot("/tmp/wc66-village.ppm")
        # inside, in the corner opposite the torch at (ax+1, h0+1, az+1)
        tp_abs(vx + 3, vy + 1, vz + 3)
        views = re.findall(r"wincraft: view x=-?\d+ y=-?\d+ z=-?\d+ yaw=(-?\d+) pitch=(-?\d+)", log_text())
        y0 = int(views[-1][0]) if views else 0
        target_yaw = ((-45 * 1024 // 360) + 1024) & 1023   # toward (-1,-1)
        delta = ((target_yaw - y0 + 512) & 1023) - 512
        m.move_rel(delta, 0)   # sensitivity 5 -> 1 unit per pixel
        m.move_rel(0, -124)    # from the clamp (-185) to pitch -61: at the torch
        time.sleep(2.5)
        m.shot("/tmp/wc66-fumee.ppm")
    else:
        print("no village logged")
    # 3. water column: foam edges on the surface, seen from above
    wts = list(re.finditer(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", log_text()))
    if wts:
        wo = line_org(log_text(), wts[-1])
        wx, wy, wz = int(wts[-1].group(1)) + wo[0], int(wts[-1].group(2)), int(wts[-1].group(3)) + wo[1]
        print("  water at", wx, wy, wz)
        tp_abs(wx, wy + 4, wz)
        m.move_rel(0, 400)
        time.sleep(1.8)
        m.shot("/tmp/wc66-eau.ppm")
    # 4. lava cell: fire embers, seen from above
    lfs = list(re.finditer(r"wincraft: test lava x=(\d+) y=(\d+) z=(\d+)", log_text()))
    if lfs:
        lo = line_org(log_text(), lfs[-1])
        lx, ly, lz = int(lfs[-1].group(1)) + lo[0], int(lfs[-1].group(2)), int(lfs[-1].group(3)) + lo[1]
        print("  lava at", lx, ly, lz)
        pos = len(log_text())
        tp_abs(lx, ly + 3, lz)
        try:
            wait_for(r"wincraft: particles fire on", 15, pos)
        except RuntimeError:
            print("no new fire particles line near the lava cell")
        time.sleep(1.8)
        m.shot("/tmp/wc66-feu.ppm")
    print("fps tail:", re.findall(r"wincraft: fps (\d+)", log_text())[-8:])


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith("wc66-") and f.endswith(".ppm"):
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


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
