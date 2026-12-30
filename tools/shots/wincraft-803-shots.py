#!/usr/bin/env python3
"""Capture the 0.1.803 WinCraft proof screenshots inside QEMU.

    python3 tools/shots/wincraft-803-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon and writes full-screen PPM
dumps to /tmp/wc803-*.ppm (convert with tools/shots/wc-ppm2png.py):

  titre       title screen with the new Mondes button
  mondes      Mondes screen after creating the world "demo" (listed by name)
  redstone    redstone rig with the lever ON: torch unlit, iron door open
  redstone-off same rig with the lever OFF: torch lit, iron door closed
  squelette   skeleton spawned 3 blocks ahead (/mob skeleton 3)
  araignee    spider spawned 2 blocks ahead (/mob spider 2)
  nuit        night with hostile mobs (day/night cycle)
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
LOG = "/tmp/wc803-cap.log"
MON = "/tmp/wc803-cap-mon"
QMP = "/tmp/wc803-cap-qmp"
QOUT = "/tmp/wc803-cap-qemu.out"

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
    m.shot("/tmp/wc803-titre.ppm")

    # Mondes: clear the prefilled name and create "demo", capture the list
    click(m, 512, 477)
    wait_for(r"wincraft: worlds opened", 10)
    time.sleep(0.5)
    for _ in range(8):
        m.key("backspace")
        time.sleep(0.15)
    m.type_text("demo")
    time.sleep(0.4)
    click(m, 740, 476)
    wait_for(r"wincraft: world create name=demo", 10)
    wait_for(r"wincraft: world created seed=\d+", 30)
    time.sleep(0.8)
    m.qmp.chord("esc")
    wait_for(r"wincraft: pause\b", 8)
    time.sleep(0.4)
    click(m, 512, 436)
    wait_for(r"wincraft: title\b", 8)
    time.sleep(0.6)
    click(m, 512, 477)
    wait_for(r"wincraft: worlds list count=1", 6)
    time.sleep(0.6)
    m.shot("/tmp/wc803-mondes.ppm")

    # load "demo" from its row
    click(m, 436, 202)
    wait_for(r"wincraft: world loaded", 10)
    time.sleep(0.8)

    # redstone rig: lever on (torch off, door open) then off again
    m.qmp.chord("9")
    time.sleep(0.3)
    click(m, 500, 300)
    wait_for(r"wincraft: pointer captured", 8)
    m.type_text("/redstone\n")
    wait_for(r"wincraft: redstone rig", 8)
    time.sleep(0.6)
    m.shot("/tmp/wc803-redstone-off.ppm")
    on = False
    for dpitch in range(40, 201, 10):
        m.move_rel(0, 260)
        m.move_rel(0, -dpitch)
        time.sleep(0.25)
        for dyaw in (0, -40, 40, -80, 80, -120, 120, -160, 160, -200, 200, -240, 240):
            m.move_rel(dyaw, 0)
            p = len(log_text())
            rclick(m)
            if re.search(r"wincraft: redstone lever on at", log_text()[p:]):
                on = True
                break
            m.move_rel(-dyaw, 0)
        if on:
            break
    if not on:
        raise SystemExit("lever never toggled on")
    wait_for(r"wincraft: redstone door open at", 4)
    time.sleep(0.8)
    m.shot("/tmp/wc803-redstone.ppm")
    rclick(m)
    wait_for(r"wincraft: redstone door close at", 6)
    time.sleep(0.6)
    m.shot("/tmp/wc803-redstone-off2.ppm")

    # skeleton and spider close up with their own sounds
    p = len(log_text())
    m.type_text("/mob skeleton 3\n")
    wait_for(r"wincraft: mob spawn skeleton dist=3", 8, p)
    time.sleep(0.8)
    m.shot("/tmp/wc803-squelette.ppm")
    p = len(log_text())
    m.type_text("/mob spider 2\n")
    wait_for(r"wincraft: mob spawn spider dist=2", 8, p)
    time.sleep(0.8)
    m.shot("/tmp/wc803-araignee.ppm")

    # night: day/night cycle and hostile spawns
    p = len(log_text())
    m.type_text("/time set night\n")
    wait_for(r"wincraft: night\b", 8, p)
    time.sleep(1.2)
    m.shot("/tmp/wc803-nuit.ppm")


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
    print("WINCRAFT 801 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
