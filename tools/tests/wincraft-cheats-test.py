#!/usr/bin/env python3
"""WinCraft cheat commands E2E test inside QEMU (ISO boot, real PS/2 input).

    python3 tools/tests/wincraft-cheats-test.py [iso]

Opens WinCraft, starts a Solo world and types commands with T or '/'.
Checks the serial log written by the C engine (wincraft_cheats.h parser).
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
LOG = "/tmp/wc-cheat-test.log"
MON = "/tmp/wc-cheat-test-mon"
QMP = "/tmp/wc-cheat-test-qmp"
QOUT = "/tmp/wc-cheat-test-qemu.out"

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
        print("wincraft-cheats-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT CHEATS TEST OK")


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
    time.sleep(1.5)

    # /mob spawns a mob right in front of the player (0.1.640)
    pos = len(log_text())
    m.type_text("/mob cow 2\n")
    check(r"wincraft: cheat mob cow dist=2", "/mob cow 2 spawns a cow 2 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn cow dist=2", "the cow spawn is logged", 5, pos)

    # T opens the cheat prompt (no leading slash needed).
    pos = len(log_text())
    m.type_text("t")
    check(r"wincraft: cheat open", "T opens the cheat prompt", 8, pos)
    m.type_text("give redstone 5\n")
    check(r"wincraft: cheat give 18 5\b", "/give redstone 5 adds 5 redstone ore", 8, pos)

    # lot 0.1.877: bow, arrow, string, feather; the bow fires an arrow
    pos = len(log_text())
    m.type_text("/give arrow 8\n")
    check(r"wincraft: cheat give 215 8\b", "/give arrow 8 adds 8 arrows", 8, pos)
    m.type_text("/give string 4\n")
    check(r"wincraft: cheat give 216 4\b", "/give string 4 adds 4 string", 8, pos)
    m.type_text("/give feather 4\n")
    check(r"wincraft: cheat give 217 4\b", "/give feather 4 adds 4 feathers", 8, pos)
    m.type_text("/mob villager 3\n")
    check(r"wincraft: mob spawn villager dist=3", "/mob villager 3 spawns a villager 3 blocks ahead", 8, pos)
    m.type_text("/hold bow 1\n")
    check(r"wincraft: cheat hold 214 1\b", "/hold bow 1 readies the bow in hand", 8, pos)
    txt = log_text()
    if ("wincraft: pointer captured" not in txt or
            txt.rfind("wincraft: pointer released") > txt.rfind("wincraft: pointer captured")):
        pos = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)
    pos = len(log_text())
    m.type_text("/mob villager 2\n")  # close villager straight ahead: aim at its body
    try:
        ms = wait_for(r"wincraft: mob spawn villager dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pos)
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
    print("aim view: pos=%s yaw=%d pitch=%d target yaw=%d pitch=%d" %
          ((px_v, py_v, pz_v), yaw_v, pitch_v, tyaw, tpitch))
    bow_pos = len(log_text())
    m.qmp.button("right", True)
    t0 = time.time()
    while time.time() - t0 < 6.0 and "wincraft: bow draw" not in log_text()[bow_pos:]:
        time.sleep(0.1)
    time.sleep(1.2)
    m.qmp.button("right", False)
    check(r"wincraft: bow draw", "holding the right button draws the bow", 10, bow_pos)
    check(r"wincraft: bow shot charge=\d+ dmg=\d+", "releasing the right button fires an arrow", 15, bow_pos)
    check(r"wincraft: player arrow hit (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) dmg=\d+",
          "the arrow hits a mob in its path", 15, bow_pos)
    check(r"wincraft: mob hurt (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) hp=\d+",
          "the mob loses health from the arrow", 8, bow_pos)

    # '/' starts the prompt with a slash.
    pos = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night sets 13000 and night", 8, pos)
    m.type_text("/heal\n")
    check(r"wincraft: cheat heal health=20 hunger=20", "/heal restores health and hunger", 8, pos)
    m.type_text("/seed\n")
    check(r"wincraft: cheat seed \d+", "/seed reports the world seed", 8, pos)
    m.type_text("/god\n")
    check(r"wincraft: cheat god on", "/god enables god mode", 8, pos)
    m.type_text("/god\n")
    check(r"wincraft: cheat god off", "/god toggles god mode off", 8, pos)
    m.type_text("/fly\n")
    check(r"wincraft: cheat fly on", "/fly enables flying", 8, pos)
    m.type_text("/gamemode c\n")
    check(r"wincraft: cheat gamemode creative", "/gamemode c sets creative", 8, pos)
    m.type_text("/gamemode survival\n")
    check(r"wincraft: cheat gamemode survival", "/gamemode survival sets survival", 8, pos)
    m.type_text("/tp 64 42 64\n")
    check(r"wincraft: cheat tp 64,42,64", "/tp teleports the player", 8, pos)
    m.type_text("/aa fxaa\n")
    check(r"wincraft: cheat aa fxaa", "/aa fxaa switches to the edge anti-aliasing filter", 8, pos)
    check(r"wincraft: render aa fxaa aniso on", "the edge filter is announced", 5, pos)
    m.type_text("/aa ssaa\n")
    check(r"wincraft: cheat aa ssaa", "/aa ssaa switches to 2x supersampling", 8, pos)
    check(r"wincraft: render aa ssaa2x aniso on", "2x supersampling is announced", 5, pos)
    m.type_text("/aa ssaa3\n")
    check(r"wincraft: cheat aa ssaa3", "/aa ssaa3 switches to 3x supersampling", 8, pos)
    check(r"wincraft: render aa ssaa3x aniso on", "3x supersampling is announced", 5, pos)
    m.type_text("/aa auto\n")
    check(r"wincraft: cheat aa auto", "/aa auto returns to automatic anti-aliasing", 8, pos)
    m.type_text("/weather rain\n")
    check(r"wincraft: cheat weather rain", "/weather rain starts rain", 8, pos)
    check(r"wincraft: weather rain", "rain weather is logged", 5, pos)
    check(r"wincraft: particles rain on", "rain particles are emitted", 15, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-cheat-rain.ppm")
    m.type_text("/weather clear\n")
    check(r"wincraft: cheat weather clear", "/weather clear stops rain", 8, pos)
    check(r"wincraft: weather clear", "clear weather is logged", 5, pos)
    m.type_text("/weather storm\n")
    check(r"wincraft: cheat bad args", "/weather refuses an unknown weather", 8, pos)
    m.type_text("/help\n")
    check(r"wincraft: cheat help give\|time\|heal", "/help lists the commands", 8, pos)
    check(r"wincraft: cheat help .*\|weather", "/help lists the weather command", 5, pos)
    check(r"wincraft: render water translucide reflect", "water reflection and glass transparency announced", 5, pos)
    m.type_text("/give not_an_item 1\n")
    check(r"wincraft: cheat unknown item", "unknown item is refused", 8, pos)
    m.type_text("/nope\n")
    check(r"wincraft: cheat unknown command", "unknown command is refused", 8, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-cheat.ppm")
    m.type_text("/time set day\n")
    check(r"wincraft: cheat time 1000 night=0\b", "/time set day returns to daylight", 8, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-cheat-day.ppm")
    m.type_text("/kill\n")
    check(r"wincraft: cheat kill", "/kill kills the player", 8, pos)
    time.sleep(0.5)
    m.shot("/tmp/wc-b8-cheat-kill.ppm")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
