#!/usr/bin/env python3
"""Real WinCraft captures for docs/screenshots/: title menu, 3D world,
inventory and the crafting table screen, taken inside QEMU.

    python3 tools/shots/wincraft-docs-shots.py [iso]

PPM captures go to /tmp/wc-docs-*.ppm (convert with _wc_harness._ppm_to_png).
The steps copy the ones of tools/tests/wincraft-test.py (clicks on the real
slot layout, 2x2 crafting of planks/sticks/table, placement and right click on
the placed table), without any assertion: this is a capture tool only.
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
LOG = "/tmp/wc-docs.log"
MON = "/tmp/wc-docs-mon"
QMP = "/tmp/wc-docs-qmp"
QOUT = "/tmp/wc-docs-qemu.out"

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


def log_text():
    try:
        with open(LOG, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pattern, timeout=30.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        mm = rx.search(log_text()[start:])
        if mm:
            return mm
        time.sleep(0.15)
    raise RuntimeError("timeout waiting for %r (log tail: %r)"
                       % (pattern, log_text()[-300:]))


def game_time(pos=0):
    t = 0.0
    for v in re.findall(r"wincraft: fps (\d+)", log_text()[pos:]):
        n = int(v)
        t += (10 if n > 10 else n) * 0.1
    return t


def press_hold(m, button, gt=0.2, max_real=0.4):
    start = len(log_text())
    m.qmp.button(button, True)
    t0 = time.time()
    while time.time() - t0 < 2.5:
        if game_time(start) >= gt - 1e-6 or time.time() - t0 >= max_real:
            break
        time.sleep(0.03)
    m.qmp.button(button, False)


def wait_frames(n=1, cap=0.8):
    start = len(log_text())
    t0 = time.time()
    while time.time() - t0 < cap:
        if log_text().count("gfx: flip", start) >= n:
            return True
        time.sleep(0.03)
    return False


def lc(m, x, y):
    m.move_to(x, y)
    wait_frames(1)
    press_hold(m, "left", 0.2)
    wait_frames(1)


def rc(m, x, y):
    m.move_to(x, y)
    wait_frames(1)
    press_hold(m, "right", 0.2)
    wait_frames(1)


def overlay_open():
    txt = log_text()
    return (len(re.findall(
        r"wincraft: (?:inventory|chest|crafting table|furnace) opened", txt))
        > len(re.findall(r"wincraft: inventory closed", txt)))


def close_overlay(m):
    for _ in range(4):
        if not overlay_open():
            return
        m.qmp.chord("e")
        time.sleep(0.55)


def get_layout(start, state=3):
    mm = wait_for(
        r"wincraft: layout \d+ x=(\d+) y=(\d+) w=(\d+) h=(\d+)", 8.0, start)
    wx, wy, ww, wh = [int(x) for x in mm.groups()]
    px = wx + max(4, (ww - 352) // 2)
    py = wy + max(4, (wh - 332) // 2)

    def c(x, y):
        return (px + x + 18, py + y + 18)
    g = {}
    if state == 4:
        # crafting table 3x3 grid at gui (30,17), result at (246,68)
        g["cell"] = {(col, row): c(58 + col * 36, 32 + row * 36)
                     for col in range(3) for row in range(3)}
        g["result"] = c(246, 68)
    else:
        g["cell"] = {(col, row): c(194 + col * 36, 34 + row * 36)
                     for col in range(3) for row in range(3)}
        g["result"] = c(306, 54)
    g["storage"] = [c(14 + (i % 9) * 36, 166 + (i // 9) * 36)
                    for i in range(27)]
    g["hotbar"] = [c(14 + i * 36, 282) for i in range(9)]
    return g


def tp_home(m):
    bad = r"hurt fall|entered water|drowning|hurt drown|hurt fire|inventory lost"
    cands = []
    ms = re.findall(
        r"wincraft: (?:world spawn|spawn) x=(-?\d+) y=(-?\d+) z=(-?\d+)",
        log_text())
    if ms:
        hx, hy, hz = [int(v) for v in ms[-1]]
        for dx, dz in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1)):
            cands.append("%d %d %d" % (hx + dx, hy, hz + dz))
    for c in ("45 31 71", "45 24 73", "44 24 73", "45 25 74", "42 33 73"):
        if c not in cands:
            cands.append(c)
    for cand in cands:
        p0 = len(log_text())
        m.type_text("/tp %s\n" % cand)
        try:
            wait_for(r"wincraft: cheat tp %s\b" % cand.replace(" ", ","),
                     10, p0)
        except RuntimeError:
            continue
        t0 = time.time()
        while time.time() - t0 < 3.5:
            time.sleep(0.1)
            if re.search(bad, log_text()[p0:]):
                break
        if not re.search(bad, log_text()[p0:]):
            return True
    raise RuntimeError("no /tp candidate put the player on dry ground")


def place_solid(m, label, rounds=4, attempts=16):
    tp_home(m)
    sweep_start = len(log_text())
    for rnd in range(rounds):
        m.move_rel(60 + rnd * 90, 200)
        wait_frames(2)
        for _ in range(attempts):
            prev = len(log_text())
            press_hold(m, "right", 0.2)
            wait_frames(1)
            time.sleep(0.12)
            if "block placed" in log_text()[sweep_start:]:
                return True
            if "opened" in log_text()[prev:]:
                close_overlay(m)
                m.move_rel(3, 0)
                wait_frames(1)
            m.move_rel(45, -9)
            wait_frames(1)
    raise RuntimeError("right click places the %s" % label)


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


def run():
    wait_for(r"boot: desktop ready", 90)
    if "wm: login ready" in log_text():
        m = qd.Monitor(MON, LOG)
        m.qmp = qd.Qmp(QMP)
        m.qmp.chord("ret")
        wait_for(r"wm: unlocked|wm: login session", 15)
    m = qd.Monitor(MON, LOG)
    m.qmp = qd.Qmp(QMP)
    time.sleep(1.5)
    if ("wm: oobe activated" in log_text()
            and "wm: oobe complete" not in log_text()):
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    m.double_click(374, 534)          # WinCraft desktop icon
    wait_for(r"wincraft: title ready", 20)
    time.sleep(2.5)
    m.shot("/tmp/wc-docs-menu.ppm")

    m.click(512, 333)                 # Solo
    wait_for(r"wincraft: world created seed=\d+", 25)
    time.sleep(6.0)
    m.shot("/tmp/wc-docs-monde.ppm")

    pos = len(log_text())
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 6, pos)
    time.sleep(0.4)
    g = get_layout(pos)

    # oak logs -> planks -> sticks -> crafting table, then the table goes to
    # hotbar slot 1 (selected) so a right click can place it.
    lc(m, *g["hotbar"][1])
    lc(m, *g["storage"][10])
    for _ in range(7):
        lc(m, *g["storage"][10])
        rc(m, *g["cell"][(0, 0)])
        lc(m, *g["storage"][10])
        lc(m, *g["result"])
        lc(m, *g["storage"][11])
    lc(m, *g["storage"][11])
    rc(m, *g["cell"][(0, 0)])
    rc(m, *g["cell"][(0, 1)])
    lc(m, *g["storage"][11])
    lc(m, *g["result"])
    lc(m, *g["storage"][12])
    lc(m, *g["storage"][11])
    for cr in ((0, 0), (1, 0), (0, 1), (1, 1)):
        rc(m, *g["cell"][cr])
    lc(m, *g["storage"][11])
    lc(m, *g["result"])
    lc(m, *g["storage"][13])
    lc(m, *g["storage"][13])
    m.qmp.chord("1")
    wait_for(r"wincraft: hotbar slot Table de craft", 2, pos)
    lc(m, *g["storage"][13])
    time.sleep(0.3)
    m.shot("/tmp/wc-docs-inventaire.ppm")
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    time.sleep(0.3)

    place_solid(m, "crafting table")
    pos = len(log_text())
    opened = False
    for attempt in range(8):
        if attempt:
            m.move_rel(3, 0)
            time.sleep(0.4)
        press_hold(m, "right", 0.2)
        try:
            wait_for(r"wincraft: crafting table opened", 25, pos)
            opened = True
            break
        except RuntimeError:
            pass
    if not opened:
        raise RuntimeError("right click opens the placed crafting table")
    time.sleep(0.4)
    g = get_layout(pos, 4)
    # put planks in the top row and sticks in the middle column: the result
    # slot shows a wooden pickaxe, the 3x3 grid is not empty on the capture.
    lc(m, *g["storage"][11])
    for cr in ((0, 0), (1, 0), (2, 0)):
        rc(m, *g["cell"][cr])
    lc(m, *g["storage"][11])
    lc(m, *g["storage"][12])
    rc(m, *g["cell"][(1, 1)])
    rc(m, *g["cell"][(1, 2)])
    lc(m, *g["storage"][12])
    # Leave the recipe in the grid with the pickaxe showing in the result
    # slot (crafting it would empty the grid): do not click the result.
    time.sleep(0.3)
    m.shot("/tmp/wc-docs-crafting.ppm")
    print("captures: /tmp/wc-docs-menu.ppm /tmp/wc-docs-monde.ppm "
          "/tmp/wc-docs-inventaire.ppm /tmp/wc-docs-crafting.ppm")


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
        run()
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()


if __name__ == "__main__":
    main()
