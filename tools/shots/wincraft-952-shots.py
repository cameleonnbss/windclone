#!/usr/bin/env python3
"""Capture WinCraft 0.1.952 proof screenshot: a village chest reopened after
save, return to title and reload (lot 0.1.952 chest persistence).

    python3 tools/shots/wincraft-952-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft, starts a Solo world, forces 2x SSAA, builds
the flat arena, places a village chest with /chesttest, opens it and takes
the first loot stack, saves from the pause menu, goes back to the title,
reloads the Solo world, opens the same chest again (it is not refilled) and
writes:

  /tmp/<prefix>-chest-reload.png : the 27-slot chest screen reopened after
                                   the reload, with the remaining loot
"""
import os
import re
import signal
import socket
import subprocess
import sys
import time
import importlib.util
import math

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc952"
LOG = "/tmp/%s-cap.log" % PREFIX
MON = "/tmp/%s-cap-mon" % PREFIX
QMP = "/tmp/%s-cap-qmp" % PREFIX
QOUT = "/tmp/%s-cap-qemu.out" % PREFIX

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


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


def click(m, x, y):
    m.move_to(x, y)
    time.sleep(0.35)
    m.click(x, y)
    time.sleep(0.35)


def aim(m, vx, vy, vz):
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
    time.sleep(0.5)


def open_chest_click(m, cx, cy, cz):
    for _try in range(5):
        aim(m, cx, cy - 0.5, cz)
        time.sleep(0.8)
        p = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.6)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 8, p)
            return True
        except RuntimeError:
            time.sleep(0.6)
    return False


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
    wait_for(r"wincraft: opened", 20)
    wait_for(r"wincraft: title ready", 20)
    time.sleep(0.8)

    click(m, 512, 333)                       # Solo
    wait_for(r"wincraft: world created seed=\d+", 60)
    time.sleep(1.0)
    click(m, 500, 300)                       # capture the pointer
    wait_for(r"wincraft: pointer captured", 15)
    p = len(log_text())
    m.type_text("/aa ssaa\n")
    wait_for(r"wincraft: cheat aa ssaa", 15, p)
    wait_for(r"wincraft: frame 818x581 render 1636x1162 aa ssaa2x full-res", 25, p)
    time.sleep(1.0)

    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.3)
    m.type_text("/arena\n")
    wait_for(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", 10, p)
    time.sleep(0.3)
    p = len(log_text())
    m.type_text("/chesttest\n")
    mc = wait_for(r"wincraft: cheat chesttest x=(-?\d+) y=(-?\d+) z=(-?\d+)", 10, p)
    cx, cy, cz = [int(v) for v in mc.groups()]
    time.sleep(0.4)
    # /arena leaves the player on a cell corner: /tp centres it in the cell
    pv = len(log_text())
    m.type_text("v")
    mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
    m.type_text("/tp %d %d %d\n" % (int(mv.group(1)), int(mv.group(2)), int(mv.group(3))))
    wait_for(r"wincraft: cheat tp ", 8)
    time.sleep(0.4)

    # open the chest, take the first loot stack, close it
    p = len(log_text())
    if not open_chest_click(m, cx, cy, cz):
        raise RuntimeError("the village chest did not open")
    wait_for(r"wincraft: chest loot x=(-?\d+) y=(-?\d+) z=(-?\d+) village=1", 15, p)
    ml = wait_for(r"wincraft: layout 5 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 20, p)
    wx, wy, ww, wh = [int(v) for v in ml.groups()]
    px = wx + max(4, (ww - 352) // 2)
    py = wy + max(4, (wh - 332) // 2)
    time.sleep(0.8)
    click(m, px + 14 + 18, py + 34 + 18)          # first chest slot
    time.sleep(0.3)
    click(m, px + 14 + 18, py + 166 + 18)         # first storage slot
    time.sleep(0.4)
    m.type_text("e")
    wait_for(r"wincraft: inventory closed", 10)

    # save from the pause menu, return to the title, reload Solo
    time.sleep(0.4)
    p = len(log_text())
    m.qmp.chord("esc")
    wait_for(r"wincraft: pause", 10, p)
    time.sleep(0.5)
    click(m, 512, 340)                       # Sauvegarder
    wait_for(r"wincraft: saved /Users/user/WinCraft/world\.wcd .*cheststores=[1-9]\d*", 12)
    time.sleep(0.3)
    p = len(log_text())
    click(m, 512, 436)                       # Retour au titre
    wait_for(r"wincraft: title\n", 10, p)
    time.sleep(0.8)
    p = len(log_text())
    click(m, 512, 333)                       # Solo -> reload the saved world
    wait_for(r"wincraft: loaded /Users/user/WinCraft/world\.wcd .*cheststores=[1-9]\d*", 40, p)
    time.sleep(1.5)
    if (log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pcap = len(log_text())
        m.click(512, 400)
        wait_for(r"wincraft: pointer captured", 10, pcap)
    time.sleep(0.5)

    # reopen the same chest after the reload: its saved content is shown
    p = len(log_text())
    m.type_text("v")
    mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, p)
    # the reloaded player may stand off the cell centre: centre it again
    m.type_text("/tp %d %d %d\n" % (int(mv.group(1)), int(mv.group(2)), int(mv.group(3))))
    wait_for(r"wincraft: cheat tp ", 8)
    time.sleep(0.4)
    p = len(log_text())
    if not open_chest_click(m, cx, cy, cz):
        raise RuntimeError("the village chest did not reopen after the reload")
    wait_for(r"wincraft: chest reopen x=(-?\d+) y=(-?\d+) z=(-?\d+) slots=(\d+) items=(\d+)", 12, p)
    wait_for(r"wincraft: layout 5 x=\d+ y=-?\d+ w=\d+ h=\d+", 20, p)
    time.sleep(1.4)
    m.shot("/tmp/%s-chest-reload.png" % PREFIX)
    time.sleep(0.5)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for nm in ("cap.log", "cap-mon", "cap-qmp", "cap-qemu.out"):
        try:
            os.remove("/tmp/%s-%s" % (PREFIX, nm))
        except OSError:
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
    print("WINCRAFT 952 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
