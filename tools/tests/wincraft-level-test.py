#!/usr/bin/env python3
"""WinCraft end-of-level screen E2E test inside QEMU (real PS/2 input).

    python3 tools/tests/wincraft-level-test.py [iso]

Opens WinCraft, starts a Solo world and checks the level objective (level 1:
one diamond ore in the inventory). The real objective is completed through
the inventory: /give diamond 1 adds the ore, the next game frame opens the
end-of-level screen (wincraft: level complete 1, wincraft: screen win).
Then the "Niveau suivant" button starts level 2 in a new world (goal 2),
/give diamond 2 completes level 2 and "Retour au titre" saves and returns
to the title screen. Screenshots: /tmp/wc-b8-win*.ppm.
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
LOG = "/tmp/wc-level-test.log"
MON = "/tmp/wc-level-test-mon"
QMP = "/tmp/wc-level-test-qmp"
QOUT = "/tmp/wc-level-test-qemu.out"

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
        print("wincraft-level-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT LEVEL TEST OK")


def click(m, x, y):
    m.move_to(x, y)
    time.sleep(0.35)
    m.click(x, y)
    time.sleep(0.35)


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

    m.double_click(374, 534)          # WinCraft desktop icon
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    click(m, 512, 333)                # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a level 1 world", 30)
    check(r"wincraft: level 1 start goal diamond=1",
          "level 1 starts with the diamond objective (goal diamond=1)", 6)

    # The objective is not met at start: no end-of-level line in this segment.
    pos = len(log_text())
    time.sleep(0.6)
    if "wincraft: level complete" in log_text()[pos:]:
        fail("level 1 completed before any diamond ore was in the inventory")
    else:
        print("PASS: level 1 is not complete at start (no 'level complete' yet)")

    # Complete level 1 through the real inventory: /give diamond 1 adds the ore.
    pos = len(log_text())
    m.type_text("/give diamond 1\n")
    check(r"wincraft: cheat give 17 1\b", "/give diamond 1 puts a diamond ore in the inventory", 8, pos)
    check(r"wincraft: level complete 1 diamond=1 need=1\b",
          "the end of level 1 triggers when the inventory holds one diamond ore", 8, pos)
    check(r"wincraft: screen win\b", "the end-of-level screen is shown (screen win)", 5, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-win.ppm")

    # "Niveau suivant": level 2 starts in a fresh world with the goal at 2.
    pos = len(log_text())
    click(m, 512, 353)
    check(r"wincraft: level next\b", "the 'Niveau suivant' button leaves the win screen", 8, pos)
    check(r"wincraft: level 2 start goal diamond=2\b",
          "level 2 starts with the next objective (goal diamond=2)", 8, pos)
    check(r"wincraft: world created seed=\d+", "level 2 generates a fresh world", 20, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-level2.ppm")

    pos = len(log_text())
    m.type_text("/give diamond 2\n")
    check(r"wincraft: level complete 2 diamond=2 need=2\b",
          "level 2 completes with two diamond ores in the inventory", 8, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-win2.ppm")

    # "Retour au titre": saves the level and goes back to the title screen.
    pos = len(log_text())
    click(m, 512, 401)
    check(r"wincraft: title\n", "the 'Retour au titre' button returns to the title screen", 8, pos)

    # Reload: the level is saved (save version 10) and the world loads back
    # at level 2 with the objective already met by the saved inventory.
    pos = len(log_text())
    time.sleep(0.6)
    click(m, 512, 333)
    check(r"wincraft: loaded /Users/user/WinCraft/world.wcd", "Solo reloads the saved world", 25, pos)
    check(r"wincraft: level 2 start goal diamond=2\b",
          "the saved level is restored (level 2, goal diamond=2)", 6, pos)
    check(r"wincraft: level complete 2 diamond=2 need=2\b",
          "the saved diamonds complete level 2 again after the reload", 8, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-win-reload.ppm")

    # Several levels in a row: level 2 -> level 3 from the win screen. The
    # progression (level 3, fresh world) is saved as the button is clicked.
    pos = len(log_text())
    click(m, 512, 353)
    check(r"wincraft: level next\b", "'Niveau suivant' moves from level 2 to level 3", 8, pos)
    check(r"wincraft: saved /Users/user/WinCraft/world.wcd",
          "advancing to the next level saves the progression", 6, pos)
    check(r"wincraft: level 3 start goal diamond=3\b",
          "level 3 starts with the third objective (goal diamond=3)", 8, pos)
    check(r"wincraft: world created seed=\d+", "level 3 generates a fresh world", 20, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-level3.ppm")

    pos = len(log_text())
    m.type_text("/give diamond 3\n")
    check(r"wincraft: level complete 3 diamond=3 need=3\b",
          "level 3 completes with three diamond ores in the inventory", 8, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-win3.ppm")

    # Return to title, then reload: the saved level 3 comes back complete.
    pos = len(log_text())
    click(m, 512, 401)
    check(r"wincraft: title\n", "'Retour au titre' leaves level 3", 8, pos)
    pos = len(log_text())
    time.sleep(0.6)
    click(m, 512, 333)
    check(r"wincraft: loaded /Users/user/WinCraft/world.wcd",
          "Solo reloads the saved level 3 world", 25, pos)
    check(r"wincraft: level 3 start goal diamond=3\b",
          "the saved level is restored (level 3, goal diamond=3)", 6, pos)
    check(r"wincraft: level complete 3 diamond=3 need=3\b",
          "the saved diamonds complete level 3 again after the reload", 8, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-win3-reload.ppm")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
