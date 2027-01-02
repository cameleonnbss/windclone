#!/usr/bin/env python3
"""WinCraft 0.1.963 E2E test inside QEMU (lot 0.1.963).

    python3 tools/tests/wincraft-963-test.py [iso]

Checks the three weak points of lot 0.1.958 fixed in 0.1.963:
  - buried dungeons are real: `structure dungeon ... rooms=3 corridors=2
    doors=1 depth=9..16`, a monster spawner line, at least five dungeon
    chests per dungeon and the spawner itself spawns a hostile mob when the
    player stands inside the dungeon;
  - armor materials include gold: `/armor gold` gives 11 armor points,
    `/armortest zombie gold` spawns a zombie with armor=4,4,4,4 points=11
    and the armor reduces an 8 damage hit to 4;
  - village villagers are bound to their house (house=, prof=, bed=, job=),
    sleep in their bed at night (`villager sleep ... house=N`), wake up in
    the morning (`villager wake house=N`) and go to work (`villager work
    prof=... house=N`).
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
LOG = "/tmp/wc-963-test.log"
MON = "/tmp/wc-962-test-mon"
QMP = "/tmp/wc-962-test-qmp"
QOUT = "/tmp/wc-962-test-qemu.out"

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


def pump(m, n=1):
    for _ in range(n):
        m.type_text("v")
        time.sleep(0.25)


def wait_pump(m, pattern, msg, timeout=60.0, start=0):
    """Wait for a game event that needs frames to advance, pumping them."""
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        txt = log_text()[start:]
        m0 = rx.search(txt)
        if m0:
            print("PASS:", msg)
            return m0
        m.type_text("v")
        time.sleep(0.45)
    fail(msg + " (missing %r)" % pattern)
    return None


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
        print("wincraft-963-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT 963 TEST OK")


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

    # ---- point 2: armor materials leather / iron / gold / diamond ----------
    p = len(log_text())
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "/arena builds the test arena", 10, p)
    p = len(log_text())
    m.type_text("/clearmobs\n")
    check(r"wincraft: cheat clearmobs", "/clearmobs empties the arena", 6, p)
    # night: the undead test zombie must not burn in the sun while measured
    p = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night stops the sun burn of the test zombie", 8, p)
    for name, tier, pts in (("leather", 1, 7), ("iron", 2, 15), ("gold", 4, 11), ("diamond", 3, 20)):
        p = len(log_text())
        m.type_text("/armor %s\n" % name)
        check(r"wincraft: cheat armor tier=%d points=%d\b" % (tier, pts),
              "/armor %s wears a full set with %d armor points" % (name, pts), 8, p)
    p = len(log_text())
    m.type_text("/heal\n")
    time.sleep(0.2)
    m.type_text("/hold iron_sword 1\n")
    check(r"wincraft: cheat hold \d+ 1\b", "/hold iron_sword 1 readies the sword", 8, p)
    p = len(log_text())
    m.type_text("/armortest zombie gold\n")
    check(r"wincraft: cheat armortest zombie tier=4", "/armortest zombie gold forces a gold set", 8, p)
    check(r"wincraft: mob spawn zombie dist=2 x=-?\d+ y=-?\d+ z=-?\d+ .*armor=4,4,4,4 points=11",
          "the gold zombie spawns with 4,4,4,4 armor and 11 points", 8, p)
    p = len(log_text())
    m.type_text("/hurtmob 8\n")
    check(r"wincraft: mob armor reduced dmg=8 to 4 points=11\b",
          "the gold armor reduces an 8 damage hit to 4", 8, p)
    check(r"wincraft: mob hurt zombie hp=16\b", "the gold zombie keeps 16 hp", 5, p)
    p = len(log_text())
    m.type_text("/clearmobs\n")
    time.sleep(0.3)

    # ---- seeded world 2024: dungeons and bound villagers -------------------
    p = len(log_text())
    m.type_text("/seed 2024\n")
    check(r"wincraft: cheat seed set 2024\b", "/seed 2024 reloads the fixed seed", 25, p)
    check(r"wincraft: world created seed=2024\b", "seed 2024 world created", 40, p)
    time.sleep(1.0)
    seg = log_text()[p:]
    md = re.search(r"wincraft: structures dungeon count=(\d+)", seg)
    dcount = int(md.group(1)) if md else 0
    if dcount < 1:
        fail("seed 2024 has no buried dungeon")
    else:
        print("PASS: seed 2024 generates %d buried dungeon(s)" % dcount)
    rooms = re.findall(r"wincraft: structure dungeon x=(-?\d+) y=(-?\d+) z=(-?\d+) rooms=(\d+) corridors=(\d+) doors=(\d+) depth=(\d+)", seg)
    if rooms and all(int(r[3]) == 3 and int(r[4]) == 2 and int(r[5]) == 1 and 9 <= int(r[6]) <= 16 for r in rooms):
        print("PASS: the dungeon has 3 rooms, 2 corridors, 1 entrance door and is buried 9 to 16 blocks")
    else:
        fail("dungeon layout log is missing or wrong: %r" % (rooms[:2],))
    spawners = re.findall(r"wincraft: dungeon spawner x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
    if spawners:
        print("PASS: the dungeon logs its monster spawner at %s,%s,%s" % spawners[0])
    else:
        fail("no monster spawner logged in the dungeon")
    dchests = re.findall(r"wincraft: dungeon chest x=(-?\d+) y=(-?\d+) z=(-?\d+)", seg)
    if dcount >= 1 and len(dchests) >= 5 * dcount:
        print("PASS: the dungeon holds %d loot chest(s) for %d dungeon(s)" % (len(dchests), dcount))
    else:
        fail("expected at least 5 dungeon chests per dungeon, got %d" % len(dchests))

    # ---- point 3: villagers bound to a house, bed and job; day/night routine
    hull = wait_pump(m, r"wincraft: village villager spawn x=-?\d+ y=-?\d+ z=-?\d+ village=\d+ house=\d+ prof=(farmer|armorer|librarian|cleric) bed=-?\d+,-?\d+,-?\d+ job=-?\d+,-?\d+,-?\d+",
                     "a village villager spawns bound to its house with a profession, a bed and a job site", 45, p)
    deadline = time.time() + 30
    bound = set()
    while time.time() < deadline:
        for mv in re.finditer(r"wincraft: village villager spawn x=-?\d+ y=-?\d+ z=-?\d+ village=(\d+) house=(\d+) prof=(farmer|armorer|librarian|cleric) bed=(-?\d+),(-?\d+),(-?\d+) job=(-?\d+),(-?\d+),(-?\d+)", log_text()[p:]):
            bound.add(int(mv.group(2)))
        if len(bound) >= 4:
            break
        pump(m, 1)
        time.sleep(0.3)
    if len(bound) >= 4:
        print("PASS: %d village houses each hold a villager bound to their house, bed and job" % len(bound))
    else:
        fail("expected 4 bound villagers with distinct houses, got %d" % len(bound))

    # night: the bound villagers walk to their own bed and sleep
    pn = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night brings the night", 10, pn)
    wait_pump(m, r"wincraft: villager sleep x=-?\d+ y=-?\d+ z=-?\d+ house=\d+",
              "a bound villager goes to its bed and sleeps at night", 90, pn)
    # day: it wakes up and goes to its profession block
    pd = len(log_text())
    m.type_text("/time set 6000\n")
    check(r"wincraft: cheat time 6000 night=0\b", "/time set 6000 brings the day", 10, pd)
    wait_pump(m, r"wincraft: villager wake house=\d+", "the villager wakes up at dawn", 90, pd)
    wait_pump(m, r"wincraft: villager work prof=(farmer|armorer|librarian|cleric) x=-?\d+ z=-?\d+ house=\d+",
              "the villager goes to work at its profession block during the day", 90, pd)

    # ---- point 1: the monster spawner spawns a hostile mob -----------------
    if not spawners or not rooms:
        fail("no dungeon available for the spawner check")
        return
    sx, sy, sz = [int(v) for v in spawners[0]]
    rx, ry, rz = [int(v) for v in rooms[0][:3]]
    pg = len(log_text())
    m.type_text("/god\n")
    check(r"wincraft: cheat god on\b", "/god protects the player in the dungeon", 8, pg)
    pt = len(log_text())
    m.type_text("/tp %d %d %d\n" % (rx, ry + 1, rz))
    check(r"wincraft: cheat tp %d,%d,%d\b" % (rx, ry + 1, rz),
          "the player teleports inside the dungeon entry room", 8, pt)
    wait_pump(m, r"wincraft: dungeon spawner spawn (zombie|skeleton) x=-?\d+ y=-?\d+ z=-?\d+ spawner=%d,%d,%d\b" % (sx, sy, sz),
              "the dungeon monster spawner spawns a zombie or a skeleton in its room", 180, pt)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
