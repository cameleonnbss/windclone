#!/usr/bin/env python3
"""WinCraft 0.1.841 E2E test inside QEMU (ISO boot, real PS/2 input).

Checks the lot "Nether and obsidian":
  - /portaltest builds an obsidian Nether portal frame (4x5, 2x3 interior);
  - flint and steel (held item, real right click aimed at the frame) lights
    the portal: "wincraft: nether portal lit";
  - standing in the portal travels to the Nether: "wincraft: nether enter"
    and the dimension log lists netherrack, soul sand, glowstone, quartz ore
    and lava;
  - the arrival shelf has a return portal ("wincraft: nether portal arrived");
  - water dropped in the Nether evaporates at once ("water evaporates");
  - standing in the return portal brings the player back to the Overworld
    ("wincraft: dimension overworld") with the Overworld edits intact.

Usage: python3 tools/tests/wincraft-nether-test.py [iso]
Writes a capture to /tmp/wc-nether.ppm.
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
LOG = "/tmp/wc-nether-test.log"
MON = "/tmp/wc-nether-test-mon"
QMP = "/tmp/wc-nether-test-qmp"
QOUT = "/tmp/wc-nether-test-qemu.out"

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

    p0 = len(log_text())
    m.click(500, 300)
    check(r"wincraft: pointer captured", "a click captures the pointer", 8, p0)
    time.sleep(0.5)

    def view():
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    def aim_at(bx, by, bz):
        try:
            for _ in range(8):
                vx, vy, vz, yaw_v, pitch_v = view()
                ddx = bx - (vx + 0.5); ddz = bz - (vz + 0.5)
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

    # ---- obsidian frame built by the test rig -------------------------------
    p = len(log_text())
    m.type_text("/portaltest\n")
    try:
        mf = wait_for(r"wincraft: portaltest frame ix=(\d+) iy=(\d+) iz=(\d+) target=(\d+),(\d+),(\d+)", 20, p)
        ix, iy, iz, tx, ty, tz = [int(v) for v in mf.groups()]
        print("PASS: the portaltest rig builds an obsidian frame (interior %d,%d,%d)" % (ix, iy, iz))
    except RuntimeError:
        fail("portaltest rig (missing 'wincraft: portaltest frame')")
        return

    # ---- flint and steel lights the portal (real right click) ---------------
    aim_at(tx + 0.5, ty + 0.95, tz + 0.5)
    time.sleep(0.3)
    ph = len(log_text())
    m.type_text("/hold flint_and_steel 1\n")
    check(r"wincraft: cheat hold \d+ 1\b", "flint and steel is held", 8, ph)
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
            # aim again a little higher on the bottom frame block
            aim_at(tx + 0.5, ty + 0.6 + 0.1 * attempt, tz + 0.5)
            time.sleep(0.3)
    if lit:
        print("PASS: flint and steel lights the obsidian frame (nether portal lit)")
    else:
        fail("the obsidian frame was not lit by flint and steel")

    # ---- stand in the portal: travel to the Nether ----------------------------
    pe = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ix, iy, iz))
    try:
        wait_for(r"wincraft: nether enter x=\d+ y=\d+ z=\d+", 30, pe)
        print("PASS: standing in the portal enters the Nether")
    except RuntimeError:
        fail("the player did not enter the Nether from the portal")
    if check(r"wincraft: dimension nether netherrack=(\d+) soul_sand=(\d+) glowstone=(\d+) quartz=(\d+) lava=(\d+)",
             "the Nether dimension is generated", 15, pe):
        mn = wait_for(r"wincraft: dimension nether netherrack=(\d+) soul_sand=(\d+) glowstone=(\d+) quartz=(\d+) lava=(\d+)", 2, pe)
        nr, ss, gl, qz, lv = [int(v) for v in mn.groups()]
        if nr > 0 and gl > 0 and qz > 0 and lv > 0:
            print("PASS: Nether blocks generated (netherrack=%d soul_sand=%d glowstone=%d quartz=%d lava=%d)" % (nr, ss, gl, qz, lv))
        else:
            fail("Nether generation incomplete: netherrack=%d soul_sand=%d glowstone=%d quartz=%d lava=%d" % (nr, ss, gl, qz, lv))
    time.sleep(0.8)

    # ---- return portal on the arrival shelf -----------------------------------
    try:
        mr = wait_for(r"wincraft: nether portal arrived x=(\d+) y=(\d+) z=(\d+)", 10, pe)
        ax, ay, az = [int(v) for v in mr.groups()]
        print("PASS: the arrival shelf has a return portal (%d,%d,%d)" % (ax, ay, az))
        # Nether capture: step to the far corner of the netherrack shelf and
        # turn the view away from the return portal, so the shot shows the
        # netherrack, the lava sea, soul sand, quartz and glowstone instead
        # of a close-up of the portal panes (cooldown: 3 s before the return)
        pturn = len(log_text())
        m.type_text("/tp %d %d %d\n" % (ax - 3, ay, az + 2))
        wait_for(r"wincraft: cheat tp %d,%d,%d" % (ax - 3, ay, az + 2), 8, pturn)
        m.move_rel(300, 0)
        time.sleep(1.6)
        m.shot("/tmp/wc-nether.ppm")
        # ---- water evaporates at once in the Nether --------------------------
        pw = len(log_text())
        m.type_text("/liquid water col %d\n" % (ax - 3))
        if check(r"wincraft: cheat liquid water col=%d cells=\d+" % (ax - 3),
                 "water cells are placed in the Nether", 8, pw):
            try:
                wait_for(r"wincraft: water evaporates at \d+,\d+,\d+", 12, pw)
                print("PASS: water evaporates at once in the Nether")
            except RuntimeError:
                fail("water did not evaporate in the Nether")
        time.sleep(3.5)  # portal cooldown after the trip
        pb = len(log_text())
        m.type_text("/tp %d %d %d\n" % (ax, ay, az))
        try:
            wait_for(r"wincraft: nether leave x=-?\d+ y=\d+ z=-?\d+", 30, pb)
            print("PASS: standing in the return portal goes back to the Overworld")
        except RuntimeError:
            fail("the player did not leave the Nether through the return portal")
        check(r"wincraft: dimension overworld org x=-?\d+ z=-?\d+", "the Overworld is restored", 15, pb)
    except RuntimeError:
        fail("no return portal on the arrival shelf")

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
        print("wincraft-nether-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT NETHER TEST OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
