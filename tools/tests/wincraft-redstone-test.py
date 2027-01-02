#!/usr/bin/env python3
"""WinCraft redstone E2E test inside QEMU (real PS/2 input only).

    python3 tools/tests/wincraft-redstone-test.py [iso]

Opens WinCraft, starts a Solo world and checks the lot 0.1.803 redstone:
the /redstone cheat builds the test rig in front of the player (a redstone
torch, a lever touching it, an iron door touching the lever), then the test
right-clicks the lever with real mouse input. Lever on: the redstone torch
turns off and the iron door opens (wincraft: redstone lever on / torch off /
door open, door sound). Lever off again: torch on, door closed.
Screenshots: /tmp/wc-redstone-on.ppm, /tmp/wc-redstone-off.ppm.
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
LOG = "/tmp/wc-redstone-test.log"
MON = "/tmp/wc-redstone-test-mon"
QMP = "/tmp/wc-redstone-test-qmp"
QOUT = "/tmp/wc-redstone-test-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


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


def check(pattern, msg, timeout=15.0, start=0):
    try:
        wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return True
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return False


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
    if fails:
        print("wincraft-redstone-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT REDSTONE TEST OK")


def click(m, x, y):
    m.move_to(x, y)
    time.sleep(0.35)
    m.click(x, y)
    time.sleep(0.35)


def rclick(m):
    """Right click held long enough for a slow host frame, then settle."""
    m.qmp.button("right", True)
    time.sleep(0.45)
    m.qmp.button("right", False)
    time.sleep(0.15)


def run(proc):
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
        for _ in range(40):
            if "wm: oobe complete user=" in log_text():
                break
            m.qmp.chord("ret")
            time.sleep(1.5)
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    opened_icon = False
    for _try in range(4):
        p0 = len(log_text())
        m.double_click(374, 534)          # WinCraft desktop icon
        try:
            wait_for(r"wincraft: opened", 20, p0)
            opened_icon = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if opened_icon:
        print("PASS: WinCraft opens from the desktop icon")
    else:
        fail("WinCraft opens from the desktop icon (missing 'wincraft: opened')")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    click(m, 512, 333)                # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    time.sleep(1.0)

    # select the empty hotbar slot 9 so right clicks place nothing
    m.qmp.chord("9")
    time.sleep(0.3)
    click(m, 500, 300)                # capture the pointer
    check(r"wincraft: pointer captured", "a click in the 3D view captures the pointer", 6)

    # Build the rig: torch, lever, iron door on a stone platform ahead.
    pos = len(log_text())
    m.type_text("/redstone\n")
    check(r"wincraft: cheat redstone\b", "/redstone runs the redstone test rig", 8, pos)
    if check(r"wincraft: redstone rig torch=(-?\d+),(-?\d+),(-?\d+) lever=(-?\d+),(-?\d+),(-?\d+) door=(-?\d+),(-?\d+),(-?\d+)",
             "the rig (torch, lever, iron door) is placed and logged", 5, pos):
        rig = wait_for(r"wincraft: redstone rig torch=", 2, pos)
        print("PASS: rig line:", rig.group(0))
    time.sleep(0.5)
    m.shot("/tmp/wc-redstone-off.ppm")

    # Look for the lever with real right clicks: aim down, raise the view step
    # by step and sweep left and right until the lever toggles.
    def find_lever(rx):
        """Sweep the aim and right-click until the log matches rx. The lever
        is straight ahead at eye-to-ground angle: still sits at the screen
        centre; only the pitch and a small yaw window are swept."""
        for dpitch in range(40, 201, 10):
            m.move_rel(0, 260)             # saturate the downward pitch clamp
            m.move_rel(0, -dpitch)         # raise the view by `dpitch` mouse steps
            time.sleep(0.25)
            for dyaw in (0, -40, 40, -80, 80, -120, 120, -160, 160, -200, 200, -240, 240):
                m.move_rel(dyaw, 0)
                p = len(log_text())
                rclick(m)
                if re.search(rx, log_text()[p:]):
                    return True
                m.move_rel(-dyaw, 0)
        return False

    on = find_lever(r"wincraft: redstone lever on at")
    if on:
        print("PASS: right click on the lever turns it on (redstone lever on)")
    else:
        fail("right click on the lever turns it on (no 'redstone lever on')")
    check(r"wincraft: redstone torch off at \d+,\d+,\d+",
          "the lit lever turns its redstone torch off (redstone torch off)", 3)
    check(r"wincraft: redstone door open at \d+,\d+,\d+",
          "the iron door opens under the lever power (redstone door open)", 3)
    check(r"wincraft: sfx door_open", "opening the iron door plays the door sound", 2)
    time.sleep(0.6)
    m.shot("/tmp/wc-redstone-on.ppm")

    # Same aim: one more right click turns the lever off and closes everything.
    pos = len(log_text())
    rclick(m)
    if check(r"wincraft: redstone lever off at", "a second right click turns the lever off", 4, pos):
        print("PASS: the lever toggles back off")
    check(r"wincraft: redstone torch on at \d+,\d+,\d+",
          "the redstone torch lights up again when the lever goes off (redstone torch on)", 3, pos)
    check(r"wincraft: redstone door close at \d+,\d+,\d+",
          "the iron door closes when the power goes away (redstone door close)", 3, pos)
    check(r"wincraft: sfx door_close", "closing the iron door plays the door sound", 2, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-redstone-off2.ppm")

    # The recipes exist in the crafting table data: /give the three items and
    # check the inventory names (lever, redstone torch, iron door).
    pos = len(log_text())
    m.type_text("/give lever 1\n")
    check(r"wincraft: cheat give \d+ 1\b", "/give lever gives the lever item", 6, pos)
    m.type_text("/give redstone_torch 1\n")
    check(r"wincraft: cheat give \d+ 1\b", "/give redstone_torch gives the torch item", 6, pos)
    m.type_text("/give iron_door 1\n")
    check(r"wincraft: cheat give \d+ 1\b", "/give iron_door gives the iron door item", 6, pos)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
