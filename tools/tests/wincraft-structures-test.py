#!/usr/bin/env python3
"""WinCraft generated structures E2E test inside QEMU (lot 0.1.958).

    python3 tools/tests/wincraft-structures-test.py [iso]

Starts fixed seeds (/seed 2024 then /seed 7) and checks:
  - each village has four houses around gravel crossroads: `structures
    village count=` >= 4 (a multiple of 4), `structure village` and `village
    chest` lines for every house, `structures paths count=` > 0;
  - one passive villager spawns per village house (`village villager spawn
    ... village=N`, distinct houses);
  - buried dungeons with chests: `structures dungeon count=` >= 1,
    `structure dungeon` and `dungeon chest` lines (two chests per room);
  - a dungeon chest opened by right click gives the dungeon loot table
    (`chest loot ... village=0 dungeon=1 slots= items= ids=...`).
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
LOG = "/tmp/wc-structures-test.log"
MON = "/tmp/wc-structures-test-mon"
QMP = "/tmp/wc-structures-test-qmp"
QOUT = "/tmp/wc-structures-test-qemu.out"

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
        print("wincraft-structures-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT STRUCTURES TEST OK")


def run(proc):
    wait_for(r"boot: desktop ready", 150)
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
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 40)
    time.sleep(1.2)
    if ("wincraft: pointer captured" not in log_text() or
            log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pos = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)
    time.sleep(0.3)

    def load_seed(seed):
        p = len(log_text())
        m.type_text("/seed %d\n" % seed)
        wait_for(r"wincraft: cheat seed set %d\b" % seed, 25, p)
        wait_for(r"wincraft: world created seed=%d\b" % seed, 40, p)
        time.sleep(1.0)
        return p

    seed_segments = {}
    for seed in (2024, 7):
        seg_start = load_seed(seed)
        time.sleep(1.0)
        seg = log_text()[seg_start:]
        seed_segments[seed] = seg_start
        mv = re.search(r"wincraft: structures village count=(\d+)", seg)
        vcount = int(mv.group(1)) if mv else 0
        if vcount >= 4 and vcount % 4 == 0:
            print("PASS: seed %d generates a village with %d houses (%d village(s))"
                  % (seed, vcount, vcount // 4))
        else:
            fail("seed %d village house count is %d (expected a positive multiple of 4)" % (seed, vcount))
        vhouses = re.findall(r"wincraft: structure village x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
        vchests = re.findall(r"wincraft: village chest x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
        if len(vhouses) >= 4 and len(vchests) >= len(vhouses):
            print("PASS: seed %d logs %d village house(s) and %d house chest(s)"
                  % (seed, len(vhouses), len(vchests)))
        else:
            fail("seed %d: %d village house(s) and %d chest(s)" % (seed, len(vhouses), len(vchests)))
        mp = re.search(r"wincraft: structures paths count=(\d+)", seg)
        pcount = int(mp.group(1)) if mp else 0
        if pcount > 0:
            print("PASS: seed %d generates village paths (%d gravel path cells)" % (seed, pcount))
        else:
            fail("seed %d village paths count=%d (expected > 0)" % (seed, pcount))
        md = re.search(r"wincraft: structures dungeon count=(\d+)", seg)
        dcount = int(md.group(1)) if md else 0
        drooms = re.findall(r"wincraft: structure dungeon x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
        dchests = re.findall(r"wincraft: dungeon chest x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
        if dcount >= 1 and len(drooms) >= 1 and len(dchests) >= 2 * len(drooms):
            print("PASS: seed %d generates %d buried dungeon(s) with %d chest(s)"
                  % (seed, dcount, len(dchests)))
        else:
            fail("seed %d: dungeon count=%d rooms=%d chests=%d"
                 % (seed, dcount, len(drooms), len(dchests)))

    # one villager per village house (seed 7 is the loaded world now)
    last_seed = 7
    deadline = time.time() + 45
    seen_vill = {}
    while time.time() < deadline:
        txt = log_text()[seed_segments[last_seed]:]
        for mv in re.finditer(r"wincraft: village villager spawn x=(-?\d+) y=(-?\d+) z=(-?\d+) village=(\d+)", txt):
            seen_vill[int(mv.group(4))] = (int(mv.group(1)), int(mv.group(2)), int(mv.group(3)))
        vc = re.search(r"wincraft: structures village count=(\d+)", txt)
        need = min(4, int(vc.group(1))) if vc else 4
        if len(seen_vill) >= need:
            break
        time.sleep(0.5)
    if len(seen_vill) >= 4:
        print("PASS: one villager spawns per village house (%d distinct houses: %s)"
              % (len(seen_vill), ", ".join(str(k) for k in sorted(seen_vill))))
    else:
        fail("expected at least 4 village houses with a villager each, got %d" % len(seen_vill))

    # open a dungeon chest: teleport into the room, aim and right click
    seg = log_text()[seed_segments[last_seed]:]
    drooms = re.findall(r"wincraft: structure dungeon x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
    dchests = re.findall(r"wincraft: dungeon chest x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
    if not drooms or not dchests:
        fail("a dungeon chest is available to open")
        return
    rx, ry, rz = [int(v) for v in drooms[0]]
    # lot 0.1.962: a dungeon holds five chests in three rooms; open the chest
    # of the entry room the player teleports into (the nearest one)
    cbest = min(dchests, key=lambda c: abs(int(c[0]) - rx) + abs(int(c[1]) - ry) + abs(int(c[2]) - rz))
    cx, cy, cz = [int(v) for v in cbest]
    p = len(log_text())
    m.type_text("/tp %d %d %d\n" % (rx, ry + 1, rz))
    check(r"wincraft: cheat tp %d,%d,%d\b" % (rx, ry + 1, rz),
          "the player teleports inside the buried dungeon room", 8, p)
    time.sleep(0.5)

    def aim_at(vx, vy, vz):
        for _ in range(10):
            pv = len(log_text())
            m.type_text("v")
            mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
            ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
            dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
            dy = vy + 0.5 - (ay + 1.62)
            tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
            dyaw = ((tyaw - ayaw + 512) & 1023) - 512
            tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
            dp = tpitch - apitch
            if abs(dyaw) <= 4 and abs(dp) <= 4:
                break
            m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
            time.sleep(0.35)
        time.sleep(0.5)

    aim_at(cx, cy, cz)
    opened = False
    ep = len(log_text())
    for _try in range(6):
        m.qmp.button("right", True)
        time.sleep(0.6)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 10, ep)
            opened = True
            break
        except RuntimeError:
            time.sleep(0.4)
    if not opened:
        fail("right click opens the dungeon chest")
        return
    print("PASS: right click opens a buried dungeon chest")
    try:
        ml = wait_for(r"wincraft: chest loot x=(-?\d+) y=(-?\d+) z=(-?\d+) village=0 dungeon=1 slots=(\d+) items=(\d+) ids=([\d,x]+)",
                      15, ep)
        slots, items, idlist = int(ml.group(4)), int(ml.group(5)), ml.group(6)
        entries = [e.split("x") for e in idlist.split(",")]
        if 1 <= slots <= 3 and items >= 1 and all(int(e[1]) >= 1 for e in entries):
            print("PASS: the dungeon chest holds dungeon loot (%d stack(s), %d item(s): %s)"
                  % (slots, items, idlist))
        else:
            fail("unexpected dungeon chest loot slots=%d items=%d ids=%s" % (slots, items, idlist))
    except RuntimeError:
        fail("the dungeon chest logs its loot with dungeon=1")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
