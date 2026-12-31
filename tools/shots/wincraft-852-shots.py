#!/usr/bin/env python3
"""Capture the 0.1.852 WinCraft proof screenshots inside QEMU at FULL resolution.

    python3 tools/shots/wincraft-852-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon, forces the 2x SSAA
renderer with /aa ssaa and writes full-screen PPM dumps to /tmp/wc851-*.ppm
(convert with tools/shots/wc-ppm2png.py). The serial log is /tmp/wc851-cap.log.

  titre        title screen
  jeu          Solo world seed 2024 from the spawn: crisp 16x16 textures
  ciel         same world, flown high, camera looking up: smooth sky and clouds
  brume        same world, flown high, camera tilted down: smoothstep fog
  vache        cow close up (/mob cow 3): 16x16 mob skin on the 3D model
  redstone     redstone rig lever ON: torch unlit, iron door open
  redstone-off same rig lever OFF: torch lit, iron door closed
  inventaire   inventory screen: 16x16 item icons, crafting grid, hotbar
  nuit         night: day/night cycle, darkened sky and mobs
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
LOG = "/tmp/wc851-cap.log"
MON = "/tmp/wc851-cap-mon"
QMP = "/tmp/wc851-cap-qmp"
QOUT = "/tmp/wc851-cap-qemu.out"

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


def rclick(m):
    m.qmp.button("right", True)
    time.sleep(0.5)
    m.qmp.button("right", False)
    time.sleep(0.3)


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
    m.shot("/tmp/wc851-titre.ppm")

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

    # redstone rig: lever on (torch off, door open) then off again
    p = len(log_text())
    m.type_text("/redstone\n")
    wait_for(r"wincraft: redstone rig", 15, p)
    time.sleep(1.0)
    m.shot("/tmp/wc851-redstone-off.ppm")
    on = False
    for attempt in range(3):
        for dpitch in range(40, 221, 10):
            m.move_rel(0, 300)
            m.move_rel(0, -dpitch)
            time.sleep(0.35)
            for dyaw in (0, -40, 40, -80, 80, -120, 120, -160, 160, -200, 200, -240, 240):
                m.move_rel(dyaw, 0)
                p = len(log_text())
                rclick(m)
                time.sleep(0.15)
                if re.search(r"wincraft: redstone lever on at", log_text()[p:]):
                    on = True
                    break
                m.move_rel(-dyaw, 0)
            if on:
                break
        if on:
            break
    if not on:
        raise SystemExit("lever never toggled on")
    wait_for(r"wincraft: redstone door open at", 4)
    time.sleep(1.2)
    m.shot("/tmp/wc851-redstone.ppm")
    rclick(m)
    wait_for(r"wincraft: redstone door close at", 6)
    time.sleep(1.0)
    m.shot("/tmp/wc851-redstone-off.ppm")

    # inventory: 16x16 item icons, crafting grid, hotbar
    p = len(log_text())
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 8, p)
    time.sleep(1.5)
    m.shot("/tmp/wc851-inventaire.ppm")
    m.qmp.chord("e")
    time.sleep(0.8)

    # night: day/night cycle and hostile spawns
    p = len(log_text())
    m.type_text("/time set night\n")
    wait_for(r"wincraft: night\b", 8, p)
    time.sleep(1.8)
    m.shot("/tmp/wc851-nuit.ppm")

    # fixed seed 2024 world: open grass, forest and water at the spawn
    p = len(log_text())
    m.type_text("/time set day\n")
    time.sleep(0.5)
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 40, p)
    wait_for(r"wincraft: world created seed=2024\b", 60, p)
    time.sleep(6.0)
    m.shot("/tmp/wc851-jeu.ppm")
    vm = re.search(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text()[p:])
    if not vm:
        vm = re.search(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
    if not vm:
        raise RuntimeError("no view coordinates in log")
    vx, vz = vm.group(1), vm.group(3)

    # cow close up: 16x16 mob skin on the 3D box model
    m.move_rel(-60, 0)
    time.sleep(0.8)
    p = len(log_text())
    m.type_text("/mob cow 3\n")
    wait_for(r"wincraft: mob spawn cow dist=3", 10, p)
    time.sleep(2.5)
    m.shot("/tmp/wc851-vache.ppm")

    # sky and clouds: high above the same spot, camera looking up
    m.type_text("/fly\n")
    wait_for(r"wincraft: cheat fly on", 10)
    m.type_text("/tp %s 56 %s\n" % (vx, vz))
    wait_for(r"wincraft: cheat tp %s,56,%s" % (vx, vz), 10)
    time.sleep(2.0)
    move_chunks(m, 0, -300)
    time.sleep(2.5)
    m.shot("/tmp/wc851-ciel.ppm")

    # distance fog: back to ground level at the spawn, turned half a turn
    # away from the big tree, tilted slightly down so the far terrain fades
    m.type_text("/tp %s %s %s\n" % (vx, vm.group(2), vz))
    wait_for(r"wincraft: cheat tp %s,%s,%s" % (vx, vm.group(2), vz), 10)
    time.sleep(2.0)
    move_chunks(m, 512, 0, pause=0.1)
    move_chunks(m, 0, -300)
    move_chunks(m, 0, 190)
    time.sleep(2.5)
    m.shot("/tmp/wc851-brume.ppm")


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
    print("WINCRAFT 852 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
