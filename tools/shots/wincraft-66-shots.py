#!/usr/bin/env python3
"""Capture the 0.1.764 WinCraft proof screenshots inside QEMU.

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
    time.sleep(5.0)            # let the auto anti-aliasing decide
    m.type_text("/time set 6000\n")
    wait_for(r"wincraft: cheat time 6000", 10)
    # 1. rain at noon
    pos = len(log_text())
    m.type_text("/weather rain\n")
    wait_for(r"wincraft: particles rain on", 15, pos)
    time.sleep(2.0)
    m.shot("/tmp/wc66-pluie.ppm")
    m.type_text("/weather clear\n")
    wait_for(r"wincraft: weather clear", 10, pos)
    time.sleep(1.0)
    # 2. village house from above, then inside near its torch (smoke)
    vs = re.findall(r"wincraft: structure village x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
    if vs:
        vx, vy, vz = (int(v) for v in vs[-1])
        m.type_text("/fly\n")
        time.sleep(0.6)
        m.type_text("/tp %d %d %d\n" % (vx + 2, vy + 8, vz + 2))
        time.sleep(1.2)
        m.move_rel(0, 170)     # look down at the roof and the glass windows
        time.sleep(1.8)
        m.shot("/tmp/wc66-village.ppm")
        pos = len(log_text())
        m.type_text("/tp %d %d %d\n" % (vx + 2, vy + 1, vz + 3))
        try:
            wait_for(r"wincraft: particles smoke on", 20, pos)
        except RuntimeError:
            print("no torch smoke line near the village house")
        time.sleep(1.5)
        m.shot("/tmp/wc66-fumee.ppm")
    else:
        print("no village logged")
    # 3. water column: foam edges on the surface
    wts = re.findall(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", log_text())
    if wts:
        wx, wy, wz = (int(v) for v in wts[-1])
        m.type_text("/tp %d %d %d\n" % (wx, wy + 3, wz))
        time.sleep(1.5)
        m.shot("/tmp/wc66-eau.ppm")
    # 4. lava cell: fire embers
    lfs = re.findall(r"wincraft: test lava x=(\d+) y=(\d+) z=(\d+)", log_text())
    if lfs:
        lx, ly, lz = (int(v) for v in lfs[-1])
        pos = len(log_text())
        m.type_text("/tp %d %d %d\n" % (lx, ly + 3, lz))
        try:
            wait_for(r"wincraft: particles fire on", 20, pos)
        except RuntimeError:
            print("no fire particles near the lava cell")
        time.sleep(1.5)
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
