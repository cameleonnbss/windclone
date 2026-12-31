#!/usr/bin/env python3
"""Capture WinCraft rendering proof screenshots inside QEMU at FULL resolution.

    python3 tools/shots/wincraft-rendu-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft from its desktop icon, forces the 2x SSAA
renderer with /aa ssaa (no half-res fallback can trigger anymore) and writes
full-screen PPM dumps to /tmp/<prefix>-<name>.ppm. The serial log is kept in
/tmp/<prefix>-cap.log: it holds the proof lines "wincraft: cheat aa ssaa",
"wincraft: render aa ssaa2x aniso on" and the renderer's own frame proof.

Views:
  titre     title screen
  jeu       Solo world seed 2024 from the spawn (textures, near terrain)
  ciel      same world, flown high, camera looking up at sky and clouds
  brume     same world, flown high, camera looking at the horizon (fog)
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc-shots"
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


def settle(seconds):
    time.sleep(seconds)


def move_chunks(m, dx, dy, step=20, pause=0.15):
    """Mouse move in small steps with a pause: on the emulated host the PS/2
    delta packets of one large move can be dropped between slow frames."""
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
    m.shot("/tmp/%s-titre.ppm" % PREFIX)

    click(m, 512, 333)                # Solo: fresh world with a timer seed
    wait_for(r"wincraft: world created seed=\d+", 60)
    time.sleep(1.0)
    click(m, 500, 300)                # click in the 3D view: capture pointer
    wait_for(r"wincraft: pointer captured", 15)
    # force the real 2x supersampling renderer: no auto fallback from here on
    p = len(log_text())
    m.type_text("/aa ssaa\n")
    wait_for(r"wincraft: cheat aa ssaa", 15, p)
    wait_for(r"wincraft: render aa ssaa2x aniso on", 15, p)
    settle(1.5)

    # fixed seed 2024 world: open grass, forest and water at the spawn
    p = len(log_text())
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 40, p)
    wait_for(r"wincraft: world created seed=2024\b", 60, p)
    settle(5.0)
    m.shot("/tmp/%s-jeu.ppm" % PREFIX)
    vm = re.search(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text()[p:])
    if not vm:
        vm = re.search(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
    if not vm:
        raise RuntimeError("no view coordinates in log")
    vx, vy, vz = vm.group(1), int(vm.group(2)), vm.group(3)

    # fly high above the same spot for the sky and horizon shots
    m.type_text("/fly\n")
    wait_for(r"wincraft: cheat fly on", 10)
    m.type_text("/tp %s 56 %s\n" % (vx, vz))
    wait_for(r"wincraft: cheat tp %s,56,%s" % (vx, vz), 10)
    settle(2.0)

    # sky and clouds: camera looking up
    move_chunks(m, 0, -300)           # pitch clamp: looking straight up
    settle(2.5)
    m.shot("/tmp/%s-ciel.ppm" % PREFIX)

    # distance fog: back to ground level at the spawn, tilted slightly down
    # so the foreground ground and the far terrain fading into the horizon
    # are both in frame
    m.type_text("/tp %s %d %s\n" % (vx, vy, vz))
    wait_for(r"wincraft: cheat tp %s,%d,%s" % (vx, vy, vz), 10)
    settle(2.0)
    move_chunks(m, 512, 0, pause=0.1)  # half a turn: face open terrain
    move_chunks(m, 0, -300)            # clamp: looking straight up
    move_chunks(m, 0, 190)             # tilt down about 15 degrees
    settle(2.5)
    m.shot("/tmp/%s-brume.ppm" % PREFIX)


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
    print("WINCRAFT RENDU SHOTS OK (%s)" % PREFIX)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
