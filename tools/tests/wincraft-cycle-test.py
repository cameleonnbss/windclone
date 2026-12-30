#!/usr/bin/env python3
"""WinCraft mobs and day/night cycle E2E test inside QEMU (real PS/2 input).

    python3 tools/tests/wincraft-cycle-test.py [iso]

Opens WinCraft, starts a Solo world and checks the cycle and the mobs with
the in-game commands: /time set night switches to night (wincraft: night)
and hostile mobs spawn on their own; /mob zombie 2 puts a zombie close to
the player and it hits and hurts the player (wincraft: zombie hit, hurt);
a passive cow spawns, walks (mob move, sfx mob_cow) and /time set day turns
the night flag off again (wincraft: day). Screenshots: /tmp/wc-b8-cycle-*.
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
LOG = "/tmp/wc-cycle-test.log"
MON = "/tmp/wc-cycle-test-mon"
QMP = "/tmp/wc-cycle-test-qmp"
QOUT = "/tmp/wc-cycle-test-qemu.out"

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
        print("wincraft-cycle-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT CYCLE TEST OK")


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

    m.double_click(374, 534)          # WinCraft desktop icon
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    # mob definitions written when the textures are built: stats per mob type
    check(r"wincraft: mobdef zombie hp=20 hostile=1", "mobdef: zombie is hostile with 20 hp", 5, 0)
    check(r"wincraft: mobdef cow hp=10 hostile=0", "mobdef: cow is passive with 10 hp", 5, 0)
    check(r"wincraft: mobdef creeper hp=20 hostile=1", "mobdef: creeper is hostile with 20 hp", 5, 0)
    check(r"wincraft: mobdef skeleton hp=20 hostile=1", "mobdef: skeleton is hostile with 20 hp", 5, 0)
    check(r"wincraft: mobdef spider hp=16 hostile=1", "mobdef: spider is hostile with 16 hp", 5, 0)
    time.sleep(0.8)
    m.click(512, 333)                 # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    check(r"wincraft: day\b|wincraft: world spawn", "the world starts in daylight", 5)
    time.sleep(1.5)

    # ---- passive mob: spawns in front of the player, then walks ----------
    pos = len(log_text())
    m.type_text("/mob cow 2\n")
    check(r"wincraft: cheat mob cow dist=2", "/mob cow 2 spawns a cow 2 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn cow dist=2", "the cow spawn is logged", 5, pos)
    ok_move = check(r"wincraft: mob move cow", "the passive cow walks around (mob move cow)", 45, pos)
    if ok_move:
        if re.search(r"wincraft: sfx mob_cow", log_text()[pos:]):
            print("PASS: the cow plays its own sound (sfx mob_cow)")
        else:
            fail("no sfx mob_cow when the cow spawned")

    # ---- lot 0.1.803: skeleton and spider, their models and own sounds ----
    pos = len(log_text())
    m.type_text("/mob skeleton 3\n")
    check(r"wincraft: cheat mob skeleton dist=3", "/mob skeleton 3 puts a skeleton 3 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn skeleton dist=3", "the skeleton spawn is logged", 5, pos)
    check(r"wincraft: sfx mob_skeleton", "the skeleton plays its own sound (sfx mob_skeleton)", 3, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-cycle-skeleton.ppm")
    pos = len(log_text())
    m.type_text("/mob spider 2\n")
    check(r"wincraft: cheat mob spider dist=2", "/mob spider 2 puts a spider 2 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn spider dist=2", "the spider spawn is logged", 5, pos)
    check(r"wincraft: sfx mob_spider", "the spider plays its own sound (sfx mob_spider)", 3, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-cycle-spider.ppm")

    # ---- night: /time set night logs night and hostile mobs spawn --------
    pos = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night sets the night flag", 8, pos)
    check(r"wincraft: night\b", "the day/night cycle switches to night (wincraft: night)", 5, pos)
    check(r"wincraft: mob spawn (zombie|creeper|spider|skeleton)",
          "hostile mobs spawn on their own at night", 30, pos)
    time.sleep(2.0)
    m.shot("/tmp/wc-b8-cycle-night.ppm")

    # ---- hostile mob: the zombie hits the player and hurts them ----------
    pos = len(log_text())
    m.type_text("/mob zombie 2\n")
    check(r"wincraft: cheat mob zombie dist=2", "/mob zombie 2 puts a zombie close to the player", 8, pos)
    check(r"wincraft: mob spawn zombie dist=2", "the zombie spawn is logged", 5, pos)
    # The world is random: the cell two blocks ahead can be a hole or a
    # cliff (the zombie then stands 3 blocks lower and never reaches the
    # player). If it does not hit in 8 s, teleport the player onto the
    # zombie's own ground cell and try again.
    hit = False
    for attempt in range(3):
        try:
            wait_for(r"wincraft: zombie hit\b", 8, pos)
            hit = True
            break
        except RuntimeError:
            ms = re.search(r"wincraft: mob spawn zombie dist=\d+ x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text()[pos:])
            if ms and attempt < 2:
                m.type_text("/tp %s %s %s\n" % ms.groups())
                time.sleep(0.4)
                m.type_text("/mob zombie 2\n")
                time.sleep(0.3)
    if hit:
        print("PASS: the zombie attacks the player at night (wincraft: zombie hit)")
    else:
        fail("the zombie did not attack the player (missing 'wincraft: zombie hit')")
    check(r"wincraft: hurt\b", "the zombie hit hurts the player (wincraft: hurt)", 5, pos)
    if re.search(r"wincraft: sfx mob_zombie", log_text()[pos:]):
        print("PASS: the zombie plays its own sound (sfx mob_zombie)")
    else:
        fail("no sfx mob_zombie when the zombie spawned")

    # ---- back to day: /time set day clears the night flag ----------------
    pos = len(log_text())
    m.type_text("/time set day\n")
    check(r"wincraft: cheat time 1000 night=0\b", "/time set day clears the night flag", 8, pos)
    check(r"wincraft: day\b", "the day/night cycle switches back to day (wincraft: day)", 5, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-cycle-day.ppm")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
