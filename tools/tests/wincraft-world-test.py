#!/usr/bin/env python3
"""WinCraft 0.1.828 E2E test inside QEMU (ISO boot, real PS/2 input).

Checks the lot "graine unique et reproductible, eau et lave facon Minecraft":
  - the same seed gives the same far chunk (two generations, same hash);
  - another seed gives another far chunk (different hash);
  - a chunk very far from the origin is still generated (endless world);
  - water spreads 7 blocks from a source, lava 3 blocks;
  - two water sources with a gap between them turn the gap into a source;
  - water next to a lava source makes obsidian;
  - flowing lava touching water makes cobblestone;
  - falling into water cancels the fall damage.

Usage: python3 tools/tests/wincraft-world-test.py [iso]
Writes captures to /tmp/wc-world-*.ppm.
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
LOG = "/tmp/wc-world-test.log"
MON = "/tmp/wc-world-test-mon"
QMP = "/tmp/wc-world-test-qmp"
QOUT = "/tmp/wc-world-test-qemu.out"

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


def game_time(pos=0):
    """Game time in seconds elapsed since pos, from the 'wincraft: fps N'
    lines (one per real second): the game clock is capped at 10 ticks per
    frame, so a frame advances the world by at most 0.1 s whatever the real
    frame rate of the host is."""
    t = 0.0
    for v in re.findall(r"wincraft: fps (\d+)", log_text()[pos:]):
        n = int(v)
        t += (10 if n > 10 else n) * 0.1
    return t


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

    def load_seed(seed):
        p = len(log_text())
        m.type_text("/seed %d\n" % seed)
        wait_for(r"wincraft: cheat seed set %d\b" % seed, 25, p)
        wait_for(r"wincraft: world created seed=%d\b" % seed, 30, p)
        time.sleep(0.4)
        return p

    def digest(ax, az):
        p = len(log_text())
        m.type_text("/digest %d %d\n" % (ax, az))
        mm = wait_for(r"wincraft: seed digest seed=(\d+) x=(-?\d+) z=(-?\d+) hash=(\d+) blocks=(\d+)",
                      40, p)
        return int(mm.group(4)), int(mm.group(5))

    # ---- seed: same seed twice -> same far chunk; another seed differs ----
    load_seed(2024)
    h1, b1 = digest(32000, -24000)
    print("digest seed 2024 chunk (32000,-24000): hash=%d blocks=%d" % (h1, b1))
    if b1 > 0:
        print("PASS: the far chunk is generated (blocks=%d)" % b1)
    else:
        fail("the far chunk has no block (blocks=%d)" % b1)

    load_seed(2024)
    h2, b2 = digest(32000, -24000)
    if h2 == h1 and b2 == b1:
        print("PASS: the same seed generated twice gives the same far chunk (hash=%d)" % h2)
    else:
        fail("same seed twice gave different far chunks: %d/%d vs %d/%d" % (h1, b1, h2, b2))

    load_seed(2025)
    h3, b3 = digest(32000, -24000)
    if h3 != h1:
        print("PASS: another seed gives another far chunk (seed 2025 hash=%d)" % h3)
    else:
        fail("another seed gave the same far chunk (hash=%d)" % h3)

    load_seed(2024)
    h4, _ = digest(32000, -24000)
    if h4 == h1:
        print("PASS: going back to seed 2024 restores the same far chunk")
    else:
        fail("seed 2024 after seed 2025 gave hash=%d, want %d" % (h4, h1))

    # a chunk very far from the origin still generates (endless world)
    hv, bv = digest(1000000, -1000000)
    if bv > 0 and hv != h1:
        print("PASS: a chunk one million blocks from the origin is generated (blocks=%d)" % bv)
    else:
        fail("chunk far from the origin: hash=%d blocks=%d" % (hv, bv))

    # ---- water spreads 7 blocks from a source ------------------------------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/flowtest water\n")
    try:
        mw = wait_for(r"wincraft: flowtest water at (-?\d+),(-?\d+),(-?\d+)", 15, p)
    except RuntimeError:
        fail("flowtest water rig")
        mw = None
    if mw:
        sx, sy, sz = [int(v) for v in mw.groups()]
        cells = {}
        deadline = time.time() + 90
        last_new = time.time()
        seen = 0
        while time.time() < deadline:
            seg = log_text()[p:]
            for f in re.finditer(r"wincraft: water flow (-?\d+),(-?\d+),(-?\d+) lv=(\d+)", seg):
                x, y, z, lv = [int(v) for v in f.groups()]
                if y != sy:
                    continue
                d = abs(x - sx) + abs(z - sz)
                cells[(x, z)] = (lv, d)
            if len(cells) > seen:
                seen = len(cells)
                last_new = time.time()
            if any(d == 7 for _, d in cells.values()) and time.time() - last_new > 6.0:
                break
            time.sleep(0.5)
        maxd = max((d for _, d in cells.values()), default=-1)
        far = [c for c in cells if cells[c][1] > 7]
        if maxd == 7:
            print("PASS: water flows 7 blocks from its source (%d cells)" % len(cells))
        else:
            fail("water spread: max distance %d, want 7 (%d cells)" % (maxd, len(cells)))
        if cells and not far:
            print("PASS: water never flows beyond 7 blocks")
        else:
            fail("water flowed beyond 7 blocks: %r" % far[:5])
        m.shot("/tmp/wc-world-eau.ppm")

        # falling into water from 8 blocks above: splash, no fall damage
        pf = len(log_text())
        m.type_text("/tp %d %d %d\n" % (sx, sy + 8, sz))
        try:
            wait_for(r"wincraft: (fall into liquid|entered water)", 40, pf)
            time.sleep(1.5)
            seg = log_text()[pf:]
            if re.search(r"wincraft: hurt fall", seg):
                fail("falling into water dealt fall damage")
            else:
                print("PASS: falling into water from 8 blocks deals no fall damage")
        except RuntimeError:
            fail("the player did not land in the water (no splash / fall into liquid)")

    # ---- lava spreads 3 blocks from a source -------------------------------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/flowtest lava\n")
    try:
        mw = wait_for(r"wincraft: flowtest lava at (-?\d+),(-?\d+),(-?\d+)", 15, p)
    except RuntimeError:
        fail("flowtest lava rig")
        mw = None
    if mw:
        sx, sy, sz = [int(v) for v in mw.groups()]
        cells = {}
        deadline = time.time() + 120
        last_new = time.time()
        seen = 0
        while time.time() < deadline:
            seg = log_text()[p:]
            for f in re.finditer(r"wincraft: lava flow (-?\d+),(-?\d+),(-?\d+) lv=(\d+)", seg):
                x, y, z, lv = [int(v) for v in f.groups()]
                if y != sy:
                    continue
                cells[(x, z)] = (lv, abs(x - sx) + abs(z - sz))
            if len(cells) > seen:
                seen = len(cells)
                last_new = time.time()
            if any(d == 3 for _, d in cells.values()) and time.time() - last_new > 6.0:
                break
            time.sleep(0.5)
        maxd = max((d for _, d in cells.values()), default=-1)
        far = [c for c in cells if cells[c][1] > 3]
        if maxd == 3:
            print("PASS: lava flows 3 blocks from its source (%d cells)" % len(cells))
        else:
            fail("lava spread: max distance %d, want 3 (%d cells)" % (maxd, len(cells)))
        if cells and not far:
            print("PASS: lava never flows beyond 3 blocks")
        else:
            fail("lava flowed beyond 3 blocks: %r" % far[:5])

    # ---- two water sources refill the gap as a new source -------------------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/flowtest source\n")
    try:
        ms = wait_for(r"wincraft: flowtest source at (-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)", 15, p)
        x1, fy, z1, x2, fy2, z2 = [int(v) for v in ms.groups()]
        gx = (x1 + x2) // 2
        wait_for(r"wincraft: water source %d,%d,%d\b" % (gx, fy, z1), 60, p)
        print("PASS: two water sources turn the gap between them into a source")
    except RuntimeError:
        fail("infinite water source: no 'wincraft: water source' at the gap")

    # ---- water + lava contact: obsidian and cobblestone ---------------------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/flowtest contact\n")
    try:
        mc = wait_for(r"wincraft: flowtest contact obsidian=(-?\d+),(-?\d+),(-?\d+) cobble=(-?\d+),(-?\d+),(-?\d+)", 15, p)
        ox, oy, oz, cx, cy, cz = [int(v) for v in mc.groups()]
        if check(r"wincraft: water lava contact obsidian %d,%d,%d\b" % (ox, oy, oz),
                 "water touching a lava source turns it into obsidian", 60, p):
            pass
        check(r"wincraft: water lava contact cobblestone %d,%d,%d\b" % (cx, cy, cz),
              "flowing lava touching water turns into cobblestone", 60, p)
        m.shot("/tmp/wc-world-contact.ppm")
    except RuntimeError:
        fail("flowtest contact rig")

    # ---- flowing water and lava recede when their source is removed -------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/flowtest ebb\n")
    try:
        me = wait_for(r"wincraft: flowtest ebb water=(-?\d+),(-?\d+),(-?\d+) lava=(-?\d+),(-?\d+),(-?\d+)", 15, p)
        wx, wy, wz, lx, ly, lz = [int(v) for v in me.groups()]
        try:
            wait_for(r"wincraft: water flow %d,%d,%d lv=" % (wx, wy + 1, wz) + r"|wincraft: water flow %d,%d,%d lv=" % (wx + 1, wy, wz), 30, p)
        except RuntimeError:
            pass
        check(r"wincraft: water flow \d+,\d+,\d+ lv=7\b", "ebb rig: water spreads to level 7", 60, p)
        check(r"wincraft: lava flow \d+,\d+,\d+ lv=3\b", "ebb rig: lava spreads to level 3", 60, p)
        pd = len(log_text())
        m.type_text("/flowtest ebbdrain\n")
        check(r"wincraft: flowtest ebbdrain %d,%d,%d %d,%d,%d" % (wx, wy, wz, lx, ly, lz),
              "the ebb rig removes both sources", 15, pd)
        try:
            wait_for(r"wincraft: water ebb \d+,\d+,\d+", 30, pd)
            print("PASS: flowing water ebbs away after its source is gone")
        except RuntimeError:
            fail("no 'wincraft: water ebb' line after removing the source")
        try:
            wait_for(r"wincraft: lava ebb \d+,\d+,\d+", 30, pd)
            print("PASS: flowing lava ebbs away after its source is gone")
        except RuntimeError:
            fail("no 'wincraft: lava ebb' line after removing the source")
        left = None
        # the lava tick is 1.5 s of GAME time: on a slow host (1 to 3 fps,
        # the game clock capped at 10 ticks per frame) a fixed real deadline
        # gives only two or three lava ticks; wait at least 20 s of game
        # time (13 lava ticks), with a real cap only as a safety net
        pt = len(log_text())
        deadline = time.time() + 300
        while time.time() < deadline and (game_time(pt) < 20.0 or left is None):
            pe = len(log_text())
            m.type_text("/flowtest ebbcheck\n")
            try:
                mc = wait_for(r"wincraft: flowtest ebbcheck water=(\d+) lava=(\d+)", 10, pe)
                left = (int(mc.group(1)), int(mc.group(2)))
                if left == (0, 0) and game_time(pt) >= 20.0:
                    break
            except RuntimeError:
                pass
            time.sleep(1.5)
        if left != (0, 0):
            # one last look once the 20 s of game time have passed
            pe = len(log_text())
            m.type_text("/flowtest ebbcheck\n")
            try:
                mc = wait_for(r"wincraft: flowtest ebbcheck water=(\d+) lava=(\d+)", 10, pe)
                left = (int(mc.group(1)), int(mc.group(2)))
            except RuntimeError:
                pass
        if left == (0, 0):
            print("PASS: no flowing water or lava cell is left after the sources are gone")
        else:
            fail("flowing cells left after the ebb: water/lava=%r" % (left,))
    except RuntimeError:
        fail("flowtest ebb rig")

    # ---- lot 0.1.877: bow, arrow, string and feather ------------------------
    load_seed(2024)
    p = len(log_text())
    m.type_text("/give arrow 8\n")
    check(r"wincraft: cheat give 216 8\b", "/give arrow 8 adds 8 arrows", 10, p)
    m.type_text("/give string 4\n")
    check(r"wincraft: cheat give 217 4\b", "/give string 4 adds 4 string", 10, p)
    m.type_text("/give feather 4\n")
    check(r"wincraft: cheat give 218 4\b", "/give feather 4 adds 4 feathers", 10, p)
    m.type_text("/mob villager 3\n")
    check(r"wincraft: mob spawn villager dist=3", "/mob villager 3 spawns a villager 3 blocks ahead", 10, p)
    m.type_text("/hold bow 1\n")
    check(r"wincraft: cheat hold 215 1\b", "/hold bow 1 readies the bow in hand", 10, p)
    txt = log_text()
    if ("wincraft: pointer captured" not in txt or
            txt.rfind("wincraft: pointer released") > txt.rfind("wincraft: pointer captured")):
        p = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, p)
    p = len(log_text())
    m.type_text("/mob villager 2\n")  # close villager straight ahead: aim at its body
    try:
        ms = wait_for(r"wincraft: mob spawn villager dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 10, p)
        vx, vy, vz = [int(v) for v in ms.groups()]
        print("PASS: a villager stands 2 blocks ahead in the line of fire")
    except RuntimeError:
        fail("the villager spawn for the bow test")
        vx, vy, vz = 0, 0, 0
    import math
    for _ in range(8):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        px_v, py_v, pz_v, yaw_v, pitch_v = [int(v) for v in mv.groups()]
        dx = vx + 0.5 - (px_v + 0.5); dz = vz + 0.5 - (pz_v + 0.5)
        dy = vy + 1.0 - (py_v + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - yaw_v + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - pitch_v
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    bp = len(log_text())
    m.qmp.button("right", True)
    t0 = time.time()
    while time.time() - t0 < 6.0 and "wincraft: bow draw" not in log_text()[bp:]:
        time.sleep(0.1)
    time.sleep(1.2)
    m.qmp.button("right", False)
    check(r"wincraft: bow draw", "holding the right button draws the bow", 10, bp)
    check(r"wincraft: bow shot charge=\d+ dmg=\d+", "releasing the right button fires an arrow", 15, bp)
    check(r"wincraft: player arrow hit (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) dmg=\d+",
          "the arrow hits a mob in its path", 15, bp)
    check(r"wincraft: mob hurt (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) hp=\d+",
          "the mob loses health from the arrow", 8, bp)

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
        print("wincraft-world-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT WORLD TEST OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
