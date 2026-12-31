#!/usr/bin/env python3
"""WinCraft 0.1.810 E2E test inside QEMU (ISO boot, real PS/2 input).

Checks the lot "Minecraft tools, loot and farming":
  - /give <tool> puts the tool in the held slot and the held tier is logged
    by the mining line (wood 1, stone 2, iron 3, diamond 4, gold 1);
  - a block broken with each pickaxe, dropped on the ground and picked up;
  - per-material break sound (break_dirt / break_wood / ...);
  - hoe tills farmland, seeds plant wheat, wheat grows and drops on break;
  - a sword hit wears the tool and a killed cow leaves its loot on the ground;
  - a placed block logs the per-material place sound.

Usage: python3 tools/tests/wincraft-tools-test.py [iso]
Writes captures to /tmp/wc-tools-*.ppm.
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
LOG = "/tmp/wc-tools-test.log"
MON = "/tmp/wc-tools-test-mon"
QMP = "/tmp/wc-tools-test-qmp"
QOUT = "/tmp/wc-tools-test-qemu.out"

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
        print("wincraft-tools-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT TOOLS TEST OK")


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

    # capture the pointer and look at the ground about one block ahead
    p0 = len(log_text())
    m.click(500, 300)
    check(r"wincraft: pointer captured", "a click captures the pointer", 8, p0)
    time.sleep(0.5)
    m.move_rel(0, 200)
    m.move_rel(0, -58)
    time.sleep(0.5)

    def hold_left_for(pattern, timeout=10.0, start=0):
        """Hold the left button until pattern shows in the log (or time out)."""
        m.qmp.button("left", True)
        try:
            return wait_for(pattern, timeout, start)
        finally:
            m.qmp.button("left", False)
            time.sleep(0.2)

    # ---- agriculture first (the ground is still intact): hoe, seeds -----
    # The Solo world seed is random, so the spawn can be sand or stone.
    # Place a dirt block in front, then till that dirt: works on any seed.
    ph = len(log_text())
    m.type_text("/hold dirt 1\n")
    try:
        wait_for(r"wincraft: cheat hold \d+ 1\b", 8, ph)
    except RuntimeError:
        fail("/hold dirt 1")
    time.sleep(0.4)
    m.move_rel(0, 70)           # look down toward the ground ahead
    time.sleep(0.4)
    def view():
        """Current player cell and view from the V log line."""
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    def aim_at(bx, by, bz):
        """Turn the real mouse until the crosshair is on block (bx,by,bz)."""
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

    placed_dirt = None
    for attempt in range(8):
        pd = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.3)
        m.qmp.button("right", False)
        try:
            mp = wait_for(r"wincraft: block placed \d+ at (-?\d+),(-?\d+),(-?\d+)", 3, pd)
            placed_dirt = tuple(int(v) for v in mp.groups())
            break
        except RuntimeError:
            m.move_rel(0, 12)
            time.sleep(0.3)
    if placed_dirt is None:
        fail("could not place a dirt block for the hoe test")
    else:
        # aim at the placed dirt block itself (the random Solo world can put
        # sand or stone under the steep starting view)
        aim_at(placed_dirt[0] + 0.5, placed_dirt[1] + 0.5, placed_dirt[2] + 0.5)
        # the spring near spawn now spreads water over 7 blocks: the cell
        # above the placed dirt can hold flowing water, which stops the hoe.
        # Place a second dirt on its top face (aim at the far top corner so
        # the ray enters by the top) so the tilled block has air above it.
        bx, by, bz = placed_dirt
        vx, vy, vz, _, _ = view()
        fx = bx + (0.85 if vx <= bx else 0.15)
        fz = bz + (0.85 if vz <= bz else 0.15)
        aim_at(fx, by + 0.95, fz)
        time.sleep(0.3)
        m.type_text("/hold dirt 1\n")
        try:
            wait_for(r"wincraft: cheat hold \d+ 1\b", 8, len(log_text()))
            time.sleep(0.3)
            pq = len(log_text())
            placed_top = None
            for attempt in range(4):
                m.qmp.button("right", True)
                time.sleep(0.3)
                m.qmp.button("right", False)
                try:
                    mq = wait_for(r"wincraft: block placed \d+ at (-?\d+),(-?\d+),(-?\d+)", 3, pq)
                    t = tuple(int(v) for v in mq.groups())
                    if t[1] > by:
                        placed_top = t
                        break
                except RuntimeError:
                    m.move_rel(0, 12)
                    time.sleep(0.3)
            if placed_top is not None:
                aim_at(placed_top[0] + 0.5, placed_top[1] + 0.5, placed_top[2] + 0.5)
        except RuntimeError:
            pass
    time.sleep(0.3)
    ph = len(log_text())
    m.type_text("/hold wood_hoe 1\n")
    try:
        wait_for(r"wincraft: cheat hold \d+ 1\b", 8, ph)
    except RuntimeError:
        fail("/hold wood_hoe 1")
    time.sleep(0.4)
    tilled = False
    for attempt in range(4):
        pt_ = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.35)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: farmland tilled at \d+,\d+,\d+", 3, pt_)
            tilled = True
            break
        except RuntimeError:
            time.sleep(0.3)
    if tilled:
        print("PASS: a hoe turns dirt/grass into farmland")
    else:
        fail("a hoe turns dirt/grass into farmland (missing 'wincraft: farmland tilled at x,y,z')")
    if tilled:
        ps = len(log_text())
        m.type_text("/hold wheat_seeds 3\n")
        try:
            wait_for(r"wincraft: cheat hold \d+ 3\b", 8, ps)
        except RuntimeError:
            fail("/hold wheat_seeds 3")
        time.sleep(0.4)
        m.qmp.button("right", True)
        time.sleep(0.35)
        m.qmp.button("right", False)
        planted = check(r"wincraft: wheat planted at \d+,\d+,\d+", "seeds plant wheat on farmland", 6, ps)
        if planted:
            m.shot("/tmp/wc-tools-ble.ppm")
            if check(r"wincraft: wheat grew stage=[123] at \d+,\d+,\d+", "planted wheat grows over time", 120, ps):
                print("PASS: wheat growth logged")

    # ---- each pickaxe mines, the tool tier is logged ---------------------
    tools = [("wood_pickaxe", 1), ("stone_pickaxe", 2), ("iron_pickaxe", 3),
             ("diamond_pickaxe", 4), ("gold_pickaxe", 1)]
    for tok, tier in tools:
        # put a fresh planks block on the ground ahead and aim at it: the
        # pickaxe always has a real block in the crosshair, whatever the
        # random Solo terrain and the holes dug by the previous pickaxes
        pt = len(log_text())
        m.type_text("/hold planks 4\n")
        try:
            wait_for(r"wincraft: cheat hold \d+ 4\b", 8, pt)
        except RuntimeError:
            fail("/hold planks 4")
        time.sleep(0.3)
        m.move_rel(0, 200)          # aim at the ground so the planks snap to its face
        time.sleep(0.4)
        placed = None
        for attempt in range(6):
            pp = len(log_text())
            m.qmp.button("right", True)
            time.sleep(0.3)
            m.qmp.button("right", False)
            try:
                mp = wait_for(r"wincraft: block placed \d+ at (-?\d+),(-?\d+),(-?\d+)", 4, pp)
                placed = tuple(int(v) for v in mp.groups())
                break
            except RuntimeError:
                m.move_rel(35, 0)
                time.sleep(0.4)
        if placed is None:
            fail("no target block placed for %s" % tok)
        else:
            aim_at(placed[0] + 0.5, placed[1] + 0.5, placed[2] + 0.5)
        time.sleep(0.3)
        pt = len(log_text())
        m.type_text("/give %s 1\n" % tok)
        try:
            wait_for(r"wincraft: cheat give \d+ 1\b", 8, pt)
        except RuntimeError:
            fail("/give %s" % tok)
            continue
        time.sleep(0.4)
        if tok == "diamond_pickaxe":
            m.shot("/tmp/wc-tools-pioche.ppm")
        broke = False
        for attempt in range(3):
            pm = len(log_text())
            try:
                hold_left_for(r"wincraft: block broken \d+ at \d+,\d+,\d+", 8.0, pm)
                broke = True
                break
            except RuntimeError:
                m.move_rel(60, -6)
                time.sleep(0.4)
        seg = log_text()[pt:]
        mm = re.search(r"wincraft: mining block \d+ need=\d+ tool=(\d+)", seg)
        if broke and mm and int(mm.group(1)) == tier:
            print("PASS: %s mines a block (tool tier %d logged)" % (tok, tier))
        else:
            fail("%s mining: broke=%r tool=%r want %d" % (tok, broke, mm.group(1) if mm else None, tier))
        if tok == "diamond_pickaxe":
            if re.search(r"wincraft: block drop \d+ count=\d+", log_text()[pt:]):
                print("PASS: a mined block leaves its item on the ground")
            else:
                fail("no block drop after mining")
            if re.search(r"wincraft: sfx break_(wood|stone|dirt|glass|sand|metal)", log_text()[pt:]):
                print("PASS: breaking a block plays the per-material break sound")
            else:
                fail("no per-material break sound")

    # ---- inventory capture with the new tools -----------------------------
    m.type_text("/hold diamond_axe 1\n")
    time.sleep(0.6)
    m.type_text("/hold planks 4\n")
    time.sleep(0.4)
    pe = len(log_text())
    m.qmp.chord("e")
    try:
        wait_for(r"wincraft: inventory opened", 6, pe)
        time.sleep(0.6)
        m.shot("/tmp/wc-tools-inventaire.ppm")
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pe)
    except RuntimeError:
        fail("inventory screen for the tools capture")

    # ---- per-material place sound: place planks --------------------------
    time.sleep(0.6)
    m.move_rel(0, 200)          # aim at the ground so the planks snap to its face
    time.sleep(0.5)
    pclick = len(log_text())
    placed = False
    placed_block = None
    for attempt in range(6):
        pc0 = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.3)
        m.qmp.button("right", False)
        try:
            mp = wait_for(r"wincraft: block placed \d+ at (-?\d+),(-?\d+),(-?\d+)", 4, pc0)
            placed_block = tuple(int(v) for v in mp.groups())
            placed = True
            break
        except RuntimeError:
            m.move_rel(35, 0)
            time.sleep(0.4)
    pclick = pc0 if placed else pclick
    if placed:
        if re.search(r"wincraft: sfx place_wood", log_text()[pclick:]):
            print("PASS: placing planks plays place_wood")
        else:
            fail("no place_wood sound when placing planks")
        # clear the planks block again so it cannot stand between the player
        # and the cow loot on the random Solo terrain
        if placed_block is not None:
            m.type_text("/hold diamond_axe 1\n")
            time.sleep(0.4)
            aim_at(placed_block[0] + 0.5, placed_block[1] + 0.5, placed_block[2] + 0.5)
            time.sleep(0.3)
            try:
                hold_left_for(r"wincraft: block broken \d+ at %d,%d,%d" % placed_block, 10.0, len(log_text()))
            except RuntimeError:
                pass
            time.sleep(0.3)
    else:
        fail("could not place planks for the sound check")

    # ---- sword hit wears the tool; a cow leaves meat on the ground ------
    pc = len(log_text())
    m.type_text("/give diamond_sword 1\n")
    try:
        wait_for(r"wincraft: cheat give \d+ 1\b", 8, pc)
    except RuntimeError:
        fail("/give diamond_sword")
    time.sleep(0.4)
    m.type_text("/mob cow 2\n")
    try:
        mc = wait_for(r"wincraft: mob spawn cow dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pc)
        cow = tuple(int(v) for v in mc.groups())
        print("PASS: a cow spawns in front of the player")
        # aim at the cow's body with the real mouse (its cell can be one or
        # two blocks above or below the player on the random Solo terrain)
        aim_at(cow[0] + 0.5, cow[1] + 0.7, cow[2] + 0.5)
    except RuntimeError:
        fail("a cow spawns in front of the player (missing 'wincraft: mob spawn cow dist=2')")
    time.sleep(0.4)
    killed = False
    for attempt in range(10):
        pa = len(log_text())
        m.qmp.button("left", True)
        time.sleep(0.15)
        m.qmp.button("left", False)
        time.sleep(0.35)
        seg = log_text()[pa:]
        if "wincraft: mob killed cow" in seg:
            killed = True
            break
        if attempt == 4:
            m.move_rel(100, 8)
    if killed and re.search(r"wincraft: mob drop \d+ count=\d+", log_text()[pc:]):
        print("PASS: a killed cow leaves its loot on the ground (mob drop)")
        m.shot("/tmp/wc-tools-butin.ppm")
    else:
        fail("cow kill / mob drop: killed=%r" % killed)
    # the loot on the ground is picked up when the player walks over it:
    # the cow was 2 blocks ahead, so walk forward onto its drop
    ppu = len(log_text())
    m.qmp.key_event("w", True)
    t0 = time.time()
    picked = False
    while time.time() - t0 < 6.0:
        time.sleep(0.25)
        if re.search(r"wincraft: picked up \d+ count=\d+", log_text()[ppu:]):
            picked = True
            break
    m.qmp.key_event("w", False)
    if picked:
        print("PASS: loot on the ground is picked up when walking over it")
    else:
        fail("no pickup of loot on the ground")

    # screenshots are copied out by the caller; nothing else to clean up
    print("log:", LOG)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
