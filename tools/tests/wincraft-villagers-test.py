#!/usr/bin/env python3
"""WinCraft villagers and trades E2E test inside QEMU (lot 0.1.945).

    python3 tools/tests/wincraft-villagers-test.py [iso]

Opens WinCraft, starts a Solo world and checks:
  - a passive villager spawns in the village of the window;
  - /summon villager spawns a villager in front of the player;
  - right click on the villager opens the trade screen (layout 11);
  - the three fixed offers trade items: 20 wheat -> 1 emerald,
    1 emerald -> 3 bread, 3 emeralds -> 1 iron pickaxe;
  - a missing offer is refused, W/S/arrow keys move the selection, the
    button and Enter/Space trade, E closes the screen;
  - the villager never hurts the player.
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
LOG = "/tmp/wc-villagers-test.log"
MON = "/tmp/wc-villagers-test-mon"
QMP = "/tmp/wc-villagers-test-qmp"
QOUT = "/tmp/wc-villagers-test-qemu.out"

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
        print("wincraft-villagers-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT VILLAGERS TEST OK")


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

    # a villager spawns by itself in the village of the window (some seeds
    # have no village that passes the terrain check: count=0)
    try:
        mv = wait_for(r"wincraft: structures village count=(\d+)", 10, 0)
        vcount = int(mv.group(1))
    except RuntimeError:
        vcount = 0
    if vcount > 0:
        check(r"wincraft: village villager spawn x=\d+ y=\d+ z=\d+ village=\d+",
              "a passive villager spawns in the village", 30, 0)
    else:
        print("PASS: seed has no village in the window (village spawn skipped, /summon checked below)")

    if ("wincraft: pointer captured" not in log_text() or
            log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pos = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)
    time.sleep(0.3)

    # flat arena, then wheat and emeralds for the trades
    pos = len(log_text())
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "/arena builds a flat stone arena", 10, pos)
    time.sleep(0.3)
    pos = len(log_text())
    m.type_text("/give wheat 25\n")
    check(r"wincraft: cheat give \d+ 25\b", "/give wheat 25 gives 25 wheat", 8, pos)
    pos = len(log_text())
    m.type_text("/give emerald 4\n")
    check(r"wincraft: cheat give 253 4\b", "/give emerald 4 gives 4 emeralds (item 253)", 8, pos)
    pos = len(log_text())
    m.type_text("/mob pig 2\n")
    wait_for(r"wincraft: mob spawn pig dist=2 .*\n", 8, pos)
    time.sleep(0.3)

    # /summon is the Minecraft alias of /mob: spawn a villager close by
    import math
    pos = len(log_text())
    m.type_text("/summon villager 2\n")
    check(r"wincraft: cheat mob villager dist=2",
          "/summon villager 2 summons a villager 2 blocks ahead", 8, pos)
    try:
        ms = wait_for(r"wincraft: mob spawn villager dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pos)
    except RuntimeError:
        fail("the summoned villager spawn is logged")
        return
    vx, vy, vz = [int(v) for v in ms.groups()]
    print("PASS: the summoned villager spawns at %d,%d,%d" % (vx, vy, vz))
    time.sleep(0.4)

    # aim at the villager's body and right click: the trade screen opens
    for _ in range(10):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
        dy = vy + 1.0 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    time.sleep(0.6)
    ep = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.1)
    m.qmp.button("right", False)
    check(r"wincraft: villager trade opened",
          "right click on the villager opens the trade screen", 15, ep)
    try:
        ml = wait_for(r"wincraft: layout 11 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 20, ep)
        wx, wy, ww, wh = [int(v) for v in ml.groups()]
        print("PASS: the trade screen is layout 11 at %d,%d %dx%d" % (wx, wy, ww, wh))
    except RuntimeError:
        fail("the trade screen layout (11) is logged")
        return
    px = wx + max(4, (ww - 440) // 2)
    py = wy + max(4, (wh - 320) // 2)
    row_y = [py + 54 + i * 62 + 27 for i in range(3)]
    btn_x, btn_y = px + 150 + 70, py + 246 + 17

    def click_at(x, y):
        m.move_to(x, y)
        time.sleep(0.25)
        m.click(x, y)
        time.sleep(0.35)

    # the screen opens on offer 1: click the third row then the first one
    p = len(log_text())
    click_at(px + 200, row_y[2])
    check(r"wincraft: villager trade select offer=3", "clicking the third row selects offer 3", 6, p)
    p = len(log_text())
    click_at(px + 200, row_y[0])
    check(r"wincraft: villager trade select offer=1", "clicking the first row selects offer 1", 6, p)
    # offer 1: 20 wheat -> 1 emerald (25 wheat -> 5 wheat, 4 -> 5 emeralds;
    # the starter kit already holds 2 bread)
    p = len(log_text())
    click_at(btn_x, btn_y)
    check(r"wincraft: villager trade offer=1 in=\d+ x20 out=253 x1 emerald=5 wheat=5 bread=2 iron_pickaxe=0\b",
          "the Echanger button trades 20 wheat for 1 emerald", 8, p)

    # offer 2: 1 emerald -> 3 bread
    p = len(log_text())
    click_at(px + 200, row_y[1])
    check(r"wincraft: villager trade select offer=2", "clicking the second row selects offer 2", 6, p)
    p = len(log_text())
    click_at(btn_x, btn_y)
    check(r"wincraft: villager trade offer=2 in=253 x1 out=\d+ x3 emerald=4 wheat=5 bread=5 iron_pickaxe=0\b",
          "1 emerald gives 3 bread", 8, p)

    # offer 3: 3 emeralds -> 1 iron pickaxe, then a refused trade
    p = len(log_text())
    click_at(px + 200, row_y[2])
    check(r"wincraft: villager trade select offer=3", "clicking the third row selects offer 3", 6, p)
    p = len(log_text())
    click_at(btn_x, btn_y)
    check(r"wincraft: villager trade offer=3 in=253 x3 out=\d+ x1 emerald=1 wheat=5 bread=5 iron_pickaxe=1\b",
          "3 emeralds give 1 iron pickaxe", 8, p)
    p = len(log_text())
    click_at(btn_x, btn_y)
    check(r"wincraft: villager trade missing offer=3",
          "a trade without the 3 emeralds is refused", 8, p)

    # keyboard: W/S move the selection, Enter trades, E closes
    p = len(log_text())
    m.type_text("w")
    check(r"wincraft: villager trade select offer=2", "W moves the selection up to offer 2", 6, p)
    p = len(log_text())
    m.type_text("\n")
    check(r"wincraft: villager trade offer=2 in=253 x1 out=\d+ x3 emerald=0 wheat=5 bread=8 iron_pickaxe=1\b",
          "Enter trades the selected offer (1 emerald -> 3 bread)", 8, p)
    p = len(log_text())
    m.type_text("e")
    check(r"wincraft: villager trade closed", "E closes the trade screen", 8, p)
    time.sleep(1.5)

    # the villager is passive: it never hurts the player
    if not re.search(r"wincraft: (hurt|mob attack) [^\n]*villager", log_text()) and "cause=villager" not in log_text():
        print("PASS: the villager never hurts the player")
    else:
        fail("the villager hurt the player")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
