#!/usr/bin/env python3
"""WinCraft alambic and potions E2E test inside QEMU (ISO boot, real input).

    python3 tools/tests/wincraft-potions-test.py [iso]

Boots the ISO, opens WinCraft, starts a Solo world, uses /brewtest to build
a brewing stand (alambic) with a water block in front of the player, then:

  - fills an empty glass bottle on the water block (water bottle);
  - brews a water bottle + nether wart into an awkward potion at the stand;
  - brews awkward + ghast tear into a healing potion and drinks it;
  - brews awkward + blaze powder into a strength potion, extends it with
    redstone dust (8:00) and drinks it;
  - brews awkward + sugar into a speed potion, extends it with redstone
    dust (8:00) and drinks it;
  - drinks a water bottle (no effect).

Checks the serial log lines of the C engine (brewing, drinking, effect
timers ticking down) and exits non-zero on failure.
"""
import importlib.util
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-potions-test.log"
MON = "/tmp/wc-potions-test-mon"
QMP = "/tmp/wc-potions-test-qmp"
QOUT = "/tmp/wc-potions-test-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

# item ids of lot 0.1.944 (WC_BLOCK_COUNT 173)
GLASS_BOTTLE, POTION_WATER, POTION_AWKWARD = 242, 243, 244
POTION_HEALING, POTION_STRENGTH, POTION_STRENGTH_LONG = 245, 246, 247
POTION_SPEED, POTION_SPEED_LONG = 248, 249
SUGAR, GHAST_TEAR, REDSTONE_DUST = 250, 251, 252
NETHER_WART, BLAZE_POWDER = 241, 225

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


def wait_for(pattern, timeout=15.0, start=0):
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
    check(r"wincraft: opened", "WinCraft opens from the desktop icon", 20)
    check(r"wincraft: title ready", "title screen ready", 20)
    time.sleep(0.8)
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 60)
    time.sleep(1.2)
    pos = len(log_text())
    m.click(512, 400)
    check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)

    pos = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.3)
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "/arena builds a flat stone arena", 8, pos)
    time.sleep(0.3)
    m.type_text("/brewtest\n")
    try:
        mb = wait_for(r"wincraft: cheat brewtest stand=(-?\d+),(-?\d+),(-?\d+) water=(-?\d+),(-?\d+),(-?\d+)", 8, pos)
        sx, sy, sz, wx_, wy_, wz_ = [int(v) for v in mb.groups()]
        print("PASS: /brewtest places the alambic and a water block ahead")
    except RuntimeError:
        fail("/brewtest places the alambic and a water block ahead")
        return
    time.sleep(0.4)

    def aim_xz(vx, vy, vz, dy_center=0.5):
        import math
        for _ in range(10):
            pv = len(log_text())
            m.type_text("v")
            mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
            ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
            dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
            dy = vy + dy_center - (ay + 1.62)
            tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
            dyaw = ((tyaw - ayaw + 512) & 1023) - 512
            tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
            dp = tpitch - apitch
            if abs(dyaw) <= 4 and abs(dp) <= 4:
                return
            m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
            time.sleep(0.35)

    def right_click():
        m.qmp.button("right", True)
        time.sleep(0.1)
        m.qmp.button("right", False)

    def look_sky():
        for _ in range(4):
            m.move_rel(0, -60)
            time.sleep(0.15)
        time.sleep(0.3)

    def hold(item, name):
        p = len(log_text())
        m.type_text("/hold %s 1\n" % name)
        wait_for(r"wincraft: cheat hold %d 1\b" % item, 8, p)
        time.sleep(0.3)

    def give(item, name, n=1):
        p = len(log_text())
        m.type_text("/give %s %d\n" % (name, n))
        wait_for(r"wincraft: cheat give %d %d\b" % (item, n), 8, p)
        time.sleep(0.2)

    # 1) empty glass bottle on the water block -> water bottle
    hold(GLASS_BOTTLE, "glass_bottle")
    aim_xz(wx_, wy_, wz_, 0.5)
    p = len(log_text())
    right_click()
    check(r"wincraft: filled water bottle at %d,%d,%d\b" % (wx_, wy_, wz_),
          "an empty glass bottle fills on water into a water bottle", 10, p)

    # 2) water bottle + nether wart at the stand -> awkward potion
    hold(POTION_WATER, "potion_water")
    aim_xz(sx, sy, sz, 0.9)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_AWKWARD, POTION_WATER, NETHER_WART),
          "water bottle + nether wart brews an awkward potion", 10, p)

    # 3) awkward + ghast tear -> healing, then drink it
    hold(POTION_AWKWARD, "potion_awkward")
    give(GHAST_TEAR, "ghast_tear", 1)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_HEALING, POTION_AWKWARD, GHAST_TEAR),
          "awkward potion + ghast tear brews a healing potion", 10, p)
    hold(POTION_HEALING, "potion_healing")
    look_sky()
    p = len(log_text())
    right_click()
    check(r"wincraft: potion drank item=%d effect=heal health=\d+" % POTION_HEALING,
          "drinking the healing potion applies instant health", 10, p)

    # 4) awkward + blaze powder -> strength, + redstone -> extended strength
    hold(POTION_WATER, "potion_water")
    aim_xz(sx, sy, sz, 0.9)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d" % (POTION_AWKWARD, POTION_WATER, NETHER_WART),
          "second water bottle + nether wart brews an awkward potion", 10, p)
    hold(POTION_AWKWARD, "potion_awkward")
    give(BLAZE_POWDER, "blaze_powder", 4)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_STRENGTH, POTION_AWKWARD, BLAZE_POWDER),
          "awkward potion + blaze powder brews a strength potion", 10, p)
    hold(POTION_STRENGTH, "potion_strength")
    give(REDSTONE_DUST, "redstone_dust", 1)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_STRENGTH_LONG, POTION_STRENGTH, REDSTONE_DUST),
          "strength potion + redstone dust brews an extended strength potion", 10, p)
    hold(POTION_STRENGTH_LONG, "potion_strength_long")
    look_sky()
    p = len(log_text())
    right_click()
    check(r"wincraft: potion drank item=%d effect=strength health=\d+ strength=9600" % POTION_STRENGTH_LONG,
          "drinking extended strength sets a 8:00 strength effect (9600 ticks)", 10, p)
    check(r"wincraft: potion strength remaining=\d+", "the strength effect timer ticks down", 12, p)

    # 5) awkward + sugar -> speed, + redstone -> extended speed, drink it
    hold(POTION_WATER, "potion_water")
    aim_xz(sx, sy, sz, 0.9)
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d" % (POTION_AWKWARD, POTION_WATER, NETHER_WART),
          "third water bottle + nether wart brews an awkward potion", 10)
    hold(POTION_AWKWARD, "potion_awkward")
    give(SUGAR, "sugar", 1)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_SPEED, POTION_AWKWARD, SUGAR),
          "awkward potion + sugar brews a speed potion", 10, p)
    hold(POTION_SPEED, "potion_speed")
    give(REDSTONE_DUST, "redstone_dust", 1)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewed potion %d from base=%d ingredient=%d fuel=blaze_powder\b"
          % (POTION_SPEED_LONG, POTION_SPEED, REDSTONE_DUST),
          "speed potion + redstone dust brews an extended speed potion", 10, p)
    hold(POTION_SPEED_LONG, "potion_speed_long")
    look_sky()
    p = len(log_text())
    right_click()
    check(r"wincraft: potion drank item=%d effect=speed health=\d+ strength=\d+ speed=9600" % POTION_SPEED_LONG,
          "drinking extended speed sets a 8:00 speed effect (9600 ticks)", 10, p)
    check(r"wincraft: potion speed remaining=\d+", "the speed effect timer ticks down", 12, p)

    # 6) water bottle is drinkable and has no effect
    hold(POTION_WATER, "potion_water")
    look_sky()
    p = len(log_text())
    right_click()
    check(r"wincraft: potion drank item=%d effect=none" % POTION_WATER,
          "drinking a water bottle has no effect", 10, p)

    # 7) the stand refuses an item with no bottle
    hold(SUGAR, "sugar")
    aim_xz(sx, sy, sz, 0.9)
    p = len(log_text())
    right_click()
    check(r"wincraft: brewing stand no recipe item=%d\b" % SUGAR,
          "the alambic refuses sugar without a potion bottle", 10, p)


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
        print("wincraft-potions-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT POTIONS TEST OK")


if __name__ == "__main__":
    main()
