#!/usr/bin/env python3
"""Capture the 0.1.837 WinCraft proof screenshots inside QEMU.

    python3 tools/shots/wincraft-803-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon and writes full-screen PPM
dumps to /tmp/wc837-*.ppm (convert with tools/shots/wc-ppm2png.py):

  titre        title screen (pixel font menu, panorama)
  jeu          Solo world: 16x16 block tiles, HUD, first-person hand
  vache        cow close up (/mob cow 3, view turned left): 16x16 mob skin on the 3D model
  redstone     redstone rig lever ON: torch unlit, iron door open (16x16)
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
LOG = "/tmp/wc837-cap.log"
MON = "/tmp/wc837-cap-mon"
QMP = "/tmp/wc837-cap-qmp"
QOUT = "/tmp/wc837-cap-qemu.out"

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
    time.sleep(0.8)
    m.shot("/tmp/wc837-titre.ppm")

    # redstone rig first, in the freshly generated Solo world (same flow as
    # tools/tests/wincraft-redstone-test.py: empty hotbar slot 9, click in the
    # 3D view to capture the pointer, then the rig is built in front of the
    # player and the lever is found by sweeping the aim with real right clicks)
    click(m, 512, 333)                # Solo: fresh world with a timer seed
    wait_for(r"wincraft: world created seed=\d+", 40)
    time.sleep(1.0)
    m.qmp.chord("9")                  # empty hotbar slot 9
    time.sleep(0.3)
    click(m, 500, 300)                # click in the 3D view: capture pointer
    wait_for(r"wincraft: pointer captured", 8)
    # redstone rig: lever on (torch off, door open) then off again
    m.type_text("/redstone\n")
    wait_for(r"wincraft: redstone rig", 8)
    time.sleep(0.6)
    m.shot("/tmp/wc837-redstone-off2.ppm")
    on = False
    for attempt in range(3):
        for dpitch in range(40, 221, 10):
            m.move_rel(0, 300)          # pitch to the bottom clamp first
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
    time.sleep(0.8)
    m.shot("/tmp/wc837-redstone.ppm")
    rclick(m)
    wait_for(r"wincraft: redstone door close at", 6)
    time.sleep(0.6)
    m.shot("/tmp/wc837-redstone-off2.ppm")

    # inventory: 16x16 item icons, crafting grid, hotbar
    p = len(log_text())
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 8, p)
    time.sleep(1.0)
    m.shot("/tmp/wc837-inventaire.ppm")
    m.qmp.chord("e")
    time.sleep(0.6)

    # night: day/night cycle and hostile spawns
    p = len(log_text())
    m.type_text("/time set night\n")
    wait_for(r"wincraft: night\b", 8, p)
    time.sleep(1.2)
    m.shot("/tmp/wc837-nuit.ppm")


    # Solo world with the fixed seed 2024 (same world as the fidelity
    # harness: open grass, forest and water at the spawn) for the world views
    p = len(log_text())
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 25, p)
    wait_for(r"wincraft: world created seed=2024\b", 30, p)
    time.sleep(3.0)
    m.shot("/tmp/wc837-jeu.ppm")

    # cow close up: 16x16 mob skin on the 3D box model; turn 30 degrees left
    # first so the cow does not spawn inside the tree trunk in front of spawn
    m.move_rel(-60, 0)
    time.sleep(0.6)
    p = len(log_text())
    m.type_text("/mob cow 3\n")
    wait_for(r"wincraft: mob spawn cow dist=3", 8, p)
    time.sleep(1.8)
    m.shot("/tmp/wc837-vache.ppm")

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
    print("WINCRAFT 837 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
