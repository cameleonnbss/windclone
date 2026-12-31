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
