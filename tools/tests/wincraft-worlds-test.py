#!/usr/bin/env python3
"""WinCraft world selection E2E test inside QEMU (real PS/2 input only).

    python3 tools/tests/wincraft-worlds-test.py [iso]

Opens WinCraft, goes to the "Mondes" screen from the title, types a world
name (alpha), creates the world, returns to the title, lists it, loads it
and deletes it. The kernel logs are the evidence:
  wincraft: worlds opened / worlds list count=N
  wincraft: world create name=alpha path=/Users/user/WinCraft/worlds/alpha.wcd
  wincraft: saved /Users/user/WinCraft/worlds/alpha.wcd ... name=alpha
  wincraft: loaded /Users/user/WinCraft/worlds/alpha.wcd ... name=alpha
  wincraft: world delete name=alpha path=/Users/user/WinCraft/worlds/alpha.wcd
Screenshots: /tmp/wc-worlds-*.ppm.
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
LOG = "/tmp/wc-worlds-test.log"
MON = "/tmp/wc-worlds-test-mon"
QMP = "/tmp/wc-worlds-test-qmp"
QOUT = "/tmp/wc-worlds-test-qemu.out"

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
        print("wincraft-worlds-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT WORLDS TEST OK")


# Window geometry: WinCraft client at (101, 72), 818 x 581 (see desktop.c).
CLICK_WORLDS = (512, 381)       # title, 2nd button "Multijoueur"
CLICK_SEED = (528, 526)         # seed field on the Mondes screen
CLICK_NAME = (528, 476)         # name field on the Mondes screen
CLICK_CREATE = (740, 526)       # Creer button on the Mondes screen
CLICK_BACK = (510, 577)         # Retour on the Mondes screen
CLICK_ROW0 = (436, 202)         # first world name button
CLICK_DEL0 = (714, 202)         # its Supprimer button
CLICK_PAUSE_TITLE = (512, 436)  # pause, 4th button "Retour au titre"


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
        for _ in range(40):
            if "wm: oobe complete user=" in log_text():
                break
            m.qmp.chord("ret")
            time.sleep(1.5)
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    opened_icon = False
    for _try in range(8):
        p0 = len(log_text())
        m.double_click(374, 534)          # WinCraft desktop icon
        try:
            wait_for(r"wincraft: opened", 20, p0)
            opened_icon = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if opened_icon:
        print("PASS: WinCraft opens from the desktop icon")
    else:
        fail("WinCraft opens from the desktop icon (missing 'wincraft: opened')")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    m.shot("/tmp/wc-worlds-title.ppm")

    # ---- open the Mondes screen from the title ---------------------------
    pos = len(log_text())
    click(m, *CLICK_WORLDS)
    check(r"wincraft: worlds opened", "the Mondes button opens the world selection screen", 6, pos)
    check(r"wincraft: worlds list count=0\b", "a fresh ISO lists no saved world", 3, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-worlds-empty.ppm")

    # ---- type the world name and create it --------------------------------
    pos = len(log_text())
    # clear the prefilled name (default "Monde 1": 7 characters) with
    # Backspace, then type the new name with real keys
    for _ in range(8):
        m.key("backspace")
        time.sleep(0.15)
    m.type_text("alpha")
    time.sleep(0.4)
    # lot 0.1.807: click the seed field and type the seed 4242
    click(m, *CLICK_SEED)
    m.type_text("4242")
    time.sleep(0.4)
    m.shot("/tmp/wc-worlds-name.ppm")
    click(m, *CLICK_CREATE)
    check(r"wincraft: world create name=alpha path=/Users/user/WinCraft/worlds/alpha\.wcd seed=4242 seedtext=4242",
          "the Creer button creates the world named alpha with the typed seed 4242", 8, pos)
    check(r"wincraft: world created seed=4242\b", "the named world is generated from seed 4242", 25, pos)
    check(r"wincraft: saved /Users/user/WinCraft/worlds/alpha\.wcd edits=\d+.* name=alpha",
          "the named world is saved with its name (version 11)", 8, pos)

    # ---- back to the title, list the world, load it -----------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause\b", "Escape pauses the named world", 6, pos)
    time.sleep(0.4)
    click(m, *CLICK_PAUSE_TITLE)
    check(r"wincraft: title\b", "Retour au titre returns to the title screen", 6, pos)
    time.sleep(0.6)

    pos = len(log_text())
    click(m, *CLICK_WORLDS)
    check(r"wincraft: worlds opened", "Mondes opens again", 6, pos)
    check(r"wincraft: worlds list count=1\b", "the named world alpha is listed", 4, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-worlds-list.ppm")

    pos = len(log_text())
    click(m, *CLICK_ROW0)
    check(r"wincraft: world load name=alpha path=/Users/user/WinCraft/worlds/alpha\.wcd",
          "clicking the world row loads alpha", 6, pos)
    check(r"wincraft: loaded /Users/user/WinCraft/worlds/alpha\.wcd edits=\d+.* name=alpha",
          "the named world is reloaded from disk with its name", 25, pos)
    check(r"seed=4242\b", "the reloaded world keeps its seed 4242", 2, pos)
    check(r"wincraft: loaded /Users/user/WinCraft/worlds/alpha\.wcd edits=\d+.* name=alpha",
          "the save is read back with its saved name (nom sauvegardé)", 8, pos)
    check(r"wincraft: world loaded", "the world loaded event is logged", 4, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-worlds-loaded.ppm")

    # ---- back to the title, delete the world ------------------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause\b", "Escape pauses the loaded world", 6, pos)
    time.sleep(0.4)
    click(m, *CLICK_PAUSE_TITLE)
    check(r"wincraft: title\b", "Retour au titre returns to the title screen", 6, pos)
    time.sleep(0.6)

    pos = len(log_text())
    click(m, *CLICK_WORLDS)
    check(r"wincraft: worlds list count=1\b", "the world is still listed before deletion", 5, pos)
    time.sleep(0.3)
    click(m, *CLICK_DEL0)
    check(r"wincraft: world delete name=alpha path=/Users/user/WinCraft/worlds/alpha\.wcd",
          "Supprimer deletes the named world", 6, pos)
    check(r"wincraft: worlds list count=0\b", "the list is empty after deletion", 4, pos)
    time.sleep(0.4)

    # ---- Retour on the Mondes screen goes back to the title ---------------
    pos = len(log_text())
    click(m, *CLICK_BACK)
    check(r"wincraft: title\b", "Retour on the Mondes screen returns to the title", 6, pos)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
