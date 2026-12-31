#!/usr/bin/env python3
"""WinCraft 0.1.814 E2E test inside QEMU (ISO boot, real PS/2 input).

Checks the lot "vraie 3D": perspective camera, the vertical look range
(pitch clamp +-185 in the 1024-unit circle), the third-person camera cycle
(C: first -> third behind -> third facing the player -> first), block
targeting/placing/breaking in third person, and a playable frame rate in
QEMU TCG.

Usage: python3 tools/tests/wincraft-3d-test.py [iso]
Writes captures to /tmp/wc-3d-*.ppm.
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
LOG = "/tmp/wc-3d-test.log"
MON = "/tmp/wc-3d-test-mon"
QMP = "/tmp/wc-3d-test-qmp"
QOUT = "/tmp/wc-3d-test-qemu.out"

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
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    m.double_click(374, 534)
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    time.sleep(2.0)
    try:
        wait_for(r"wincraft: fps \d+.*wincraft: fps \d+", 30, 0)
    except RuntimeError:
        pass
    time.sleep(1.0)

    # capture the pointer (real mouse look)
    p0 = len(log_text())
    m.click(500, 300)
    check(r"wincraft: pointer captured", "a click captures the pointer", 8, p0)
    time.sleep(0.5)

    # ---- vertical look range: mouse up and down reach the pitch clamp ------
    # default sensitivity turns 1 unit per mouse pixel; the camera starts at
    # pitch -78, so 300 px up and 400 px down hit the +-185 clamp
    m.move_rel(0, -300)
    time.sleep(0.5)
    pv = len(log_text())
    m.qmp.chord("v")
    try:
        mm = wait_for(r"wincraft: view x=-?\d+ y=-?\d+ z=-?\d+ yaw=-?\d+ pitch=(-?\d+)", 6, pv)
        pitch = int(mm.group(1))
        if 178 <= pitch <= 185:
            print("PASS: the view reaches its up clamp (pitch=%d)" % pitch)
        else:
            fail("look up: pitch=%d, want 178..185" % pitch)
    except RuntimeError:
        fail("no 'wincraft: view' line after V")
    m.move_rel(0, 400)          # down past the down clamp: stops at -185
    time.sleep(0.5)
    pv = len(log_text())
    m.qmp.chord("v")
    try:
        mm = wait_for(r"wincraft: view x=-?\d+ y=-?\d+ z=-?\d+ yaw=-?\d+ pitch=(-?\d+)", 6, pv)
        pitch = int(mm.group(1))
        if -185 <= pitch <= -178:
            print("PASS: the view reaches its down clamp (pitch=%d)" % pitch)
        else:
            fail("look down: pitch=%d, want -185..-178" % pitch)
    except RuntimeError:
        fail("no 'wincraft: view' line after the second V")
    m.move_rel(0, -105)         # mouse up: back to the starting angle (-80)
    time.sleep(0.4)

    # ---- third-person camera cycle (C key) --------------------------------
    m.move_rel(0, 20)           # mouse down: pitch -100, look down at the player
    time.sleep(0.4)
    pc = len(log_text())
    m.qmp.key_event("c", True)
    time.sleep(0.08)
    m.qmp.key_event("c", False)
    check(r"wincraft: camera third", "C switches to the third-person camera behind the player", 6, pc)
    time.sleep(1.2)
    m.shot("/tmp/wc-3d-tiers.ppm")

    m.move_rel(0, -115)         # mouse up: pitch +15, the front camera sits above ground
    time.sleep(0.4)
    pc = len(log_text())
    m.qmp.key_event("c", True)
    time.sleep(0.08)
    m.qmp.key_event("c", False)
    check(r"wincraft: camera front", "C switches to the third-person camera facing the player", 6, pc)
    time.sleep(1.2)
    m.shot("/tmp/wc-3d-face.ppm")

    # frame rate witness in QEMU TCG (auto anti-aliasing keeps it playable)
    # frame rate witness in QEMU TCG: the shared host can drop one sample
    # to 1 fps, so judge on the median of the last nine samples
    vals = [int(mm.group(1)) for mm in re.finditer(r"wincraft: fps (\d+)", log_text())]
    vals = vals[-9:]
    vals.sort()
    fps = vals[len(vals) // 2] if vals else 0
    if fps >= 2:
        print("PASS: playable frame rate in QEMU TCG (fps median=%d of %s)" % (fps, vals))
    else:
        fail("frame rate too low in QEMU TCG (fps median=%d of %s)" % (fps, vals))

    pc = len(log_text())
    m.qmp.key_event("c", True)
    time.sleep(0.08)
    m.qmp.key_event("c", False)
    check(r"wincraft: camera first", "C goes back to the first-person view", 6, pc)

    # ---- place and break a block in third person (3D ray from the eye) ----
    pc = len(log_text())
    m.qmp.key_event("c", True)
    time.sleep(0.08)
    m.qmp.key_event("c", False)
    check(r"wincraft: camera third", "third-person camera for the 3D block test", 6, pc)
    time.sleep(0.5)
    m.move_rel(0, 125)          # from +15 back down to -110: ground ahead
    time.sleep(0.4)
    ph = len(log_text())
    m.type_text("/hold dirt 1\n")
    try:
        wait_for(r"wincraft: cheat hold \d+ 1\b", 8, ph)
    except RuntimeError:
        fail("/hold dirt 1")
    time.sleep(0.5)
    placed = False
    for attempt in range(6):
        pd = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.3)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: block placed \d+ at \d+,\d+,\d+", 3, pd)
            placed = True
            break
        except RuntimeError:
            m.move_rel(40, 0)       # turn to another ground cell
            time.sleep(0.4)
    if placed:
        print("PASS: a block is placed while in third person")
        time.sleep(0.5)
        m.shot("/tmp/wc-3d-cible.ppm")
    else:
        fail("could not place a block in third person")
    broke = False
    for attempt in range(4):
        pm = len(log_text())
        m.qmp.button("left", True)
        try:
            wait_for(r"wincraft: block broken \d+ at \d+,\d+,\d+", 9, pm)
            broke = True
        except RuntimeError:
            pass
        finally:
            m.qmp.button("left", False)
            time.sleep(0.2)
        if broke:
            break
        m.move_rel(30, 0)
        time.sleep(0.4)
    if broke:
        print("PASS: a block is broken while in third person")
    else:
        fail("could not break a block in third person")

    print("log:", LOG)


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
        print("wincraft-3d-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT 3D TEST OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
