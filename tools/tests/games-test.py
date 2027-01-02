#!/usr/bin/env python3
"""End-to-end Tetris + Solitaire check inside QEMU (ISO boot, real PS/2 input).

    python3 tools/tests/games-test.py [iso]

Boots the ISO, opens Tetris from its desktop icon, drops pieces with the
keyboard (Space hard drop, arrows to move and rotate), pauses with P, restarts
with R, closes the window with its X; then opens Solitaire from its desktop
icon, draws from the stock, picks and drops a tableau card, deals a new game
with N, closes; finally relaunches Tetris from the Start-menu search. The
"tetris: ..." and "solitaire: ..." serial lines are the evidence; screenshots
go to /tmp/wc-b8-games*.ppm.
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
LOG = "/tmp/wc-b8-games.log"
MON = "/tmp/wc-b8-games-mon"
QMP = "/tmp/wc-b8-games-qmp"
QOUT = "/tmp/wc-b8-games-qemu.out"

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
        print("games-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("GAMES TEST OK")


def run(proc):
    wait_for(r"boot: desktop ready", 60)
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

    # ---- Tetris from the desktop icon (268,586) -------------------------
    tetris_icon = False
    for _try in range(4):
        p0 = len(log_text())
        m.double_click(294, 608)
        try:
            wait_for(r"tetris: opened", 20, p0)
            tetris_icon = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if tetris_icon:
        print("PASS: Tetris opens from the desktop icon")
    else:
        fail("Tetris opens from the desktop icon (missing 'tetris: opened')")
    if check(r"tetris: started", "a first piece spawns"):
        check(r"tetris: ghost row=\d+", "Tetris affiche la piece fantome (ghost piece)")
        time.sleep(1.0)
        m.shot("/tmp/wc-b8-games1.ppm")          # fresh board
        # move left, rotate, then hard-drop three pieces
        m.qmp.chord("left")
        m.qmp.chord("left")
        m.qmp.chord("up")
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-games2.ppm")          # piece moved and rotated
        pos = len(log_text())
        m.qmp.chord("spc")
        time.sleep(0.5)
        m.qmp.chord("right")
        m.qmp.chord("spc")
        time.sleep(0.5)
        m.qmp.chord("spc")
        time.sleep(0.5)
        check(r"tetris: lock score=", "Space drops a piece and it locks", 6, pos)
        txt = log_text()[pos:]
        locks = re.findall(r"tetris: lock score=(\d+)", txt)
        if len(locks) >= 3:
            print("PASS: three hard drops locked three pieces")
        else:
            fail("expected 3 locks, saw %d" % len(locks))
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-games3.ppm")          # stacked pieces
        # pause / resume with P, then restart with R
        pos = len(log_text())
        m.qmp.chord("p")
        check(r"tetris: paused", "P pauses the game", 5, pos)
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-games4.ppm")          # pause overlay
        pos = len(log_text())
        m.qmp.chord("p")
        check(r"tetris: resumed", "P resumes the game", 5, pos)
        pos = len(log_text())
        m.qmp.chord("r")
        check(r"tetris: restart score=0", "R starts a new game", 5, pos)
        time.sleep(0.4)
        # close with the window's X (window 312,80 400x600)
        pos = len(log_text())
        m.click(312 + 400 - 23, 80 + 19)
        check(r"tetris: closed", "the X button closes Tetris", 8, pos)
        check(r"wm: window closed", "the window manager sees the Tetris window closed", 8, pos)
        time.sleep(0.8)

    # ---- Solitaire from the desktop icon (508,28) ------------------------
    sol_icon = False
    for _try in range(4):
        p0 = len(log_text())
        m.double_click(534, 50)
        try:
            wait_for(r"solitaire: opened", 20, p0)
            sol_icon = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if sol_icon:
        print("PASS: Solitaire opens from the desktop icon")
    else:
        fail("Solitaire opens from the desktop icon (missing 'solitaire: opened')")
    check(r"solitaire: dealt stock=24", "a new deal is on the table (24 in the stock)")
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-games5.ppm")              # the deal
    # client area starts at (191, 98); stock card centre (273, 158)
    pos = len(log_text())
    m.click(273, 158)
    check(r"solitaire: draw waste=1 stock=23", "a click on the stock turns one card to the waste", 5, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-games6.ppm")              # card drawn to the waste
    # undo with U restores the previous board, then draw again for the rest
    pos = len(log_text())
    m.qmp.chord("u")
    check(r"solitaire: undo score=0 stock=24 waste=0", "U undoes the last draw", 5, pos)
    pos = len(log_text())
    m.click(273, 158)
    check(r"solitaire: draw waste=1 stock=23", "the stock can be drawn again after undo", 5, pos)
    time.sleep(0.3)
    # first tableau column's only card (face-up): centre (273, 270)
    pos = len(log_text())
    m.click(273, 270)
    check(r"solitaire: select 1", "a click picks the face-up card of the first column", 5, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-games7.ppm")              # selected card outlined
    pos = len(log_text())
    m.click(273, 270)
    check(r"solitaire: deselect", "a second click drops the selection", 5, pos)
    # pick the waste card (2nd slot: 349,158), then try a foundation (4th slot: 501,158)
    pos = len(log_text())
    m.click(349, 158)
    check(r"solitaire: select waste", "the waste card can be picked", 5, pos)
    m.click(501, 158)
    time.sleep(0.5)
    txt = log_text()[pos:]
    if re.search(r"solitaire: (foundation \d|deselect)", txt):
        print("PASS: a click on a foundation answers (ace up or refused)")
    else:
        fail("clicking a foundation did nothing")
    # new deal with N
    pos = len(log_text())
    m.qmp.chord("n")
    check(r"solitaire: dealt stock=24", "N deals a new game", 5, pos)
    # keyboard controls, same as Windows: arrows move the cursor, Enter/Space
    # clicks the target, D draws, F goes to the foundation, Z cancels.
    def arrow(name):
        m.qmp.key_event(name, True)
        time.sleep(0.12)
        m.qmp.key_event(name, False)
        time.sleep(0.15)
    pos = len(log_text())
    m.qmp.chord("ret")
    check(r"solitaire: draw waste=1 stock=23", "Enter on the stock draws a card", 5, pos)
    pos = len(log_text())
    arrow("right")
    check(r"solitaire: kb cursor 1 31", "Right arrow moves the keyboard cursor to the waste", 5, pos)
    pos = len(log_text())
    arrow("left")
    check(r"solitaire: kb cursor 0 31", "Left arrow moves the keyboard cursor back to the stock", 5, pos)
    pos = len(log_text())
    arrow("down")
    check(r"solitaire: kb cursor 6 \d+", "Down arrow moves the keyboard cursor to the first column", 5, pos)
    pos = len(log_text())
    m.qmp.chord("ret")
    check(r"solitaire: select 1", "Enter selects the face-up card under the cursor", 5, pos)
    pos = len(log_text())
    m.qmp.chord("z")
    check(r"solitaire: deselect", "Z cancels the selection", 5, pos)
    pos = len(log_text())
    m.qmp.chord("d")
    check(r"solitaire: draw waste=2 stock=22", "D draws a card from the stock", 5, pos)
    pos = len(log_text())
    m.qmp.chord("f")
    time.sleep(0.4)
    if re.search(r"solitaire: (foundation \d|deselect)", log_text()[pos:]):
        print("PASS: F sends the card under the cursor to a foundation (or refuses it)")
    else:
        fail("F on the card under the cursor did nothing")
    time.sleep(0.4)
    # close with the window's X (window 190,60 640x640)
    pos = len(log_text())
    m.click(190 + 640 - 23, 60 + 19)
    check(r"solitaire: closed", "the X button closes Solitaire", 8, pos)
    check(r"wm: window closed", "the window manager sees the Solitaire window closed", 8, pos)
    time.sleep(0.8)

    # ---- Tetris again from the Start-menu search ------------------------
    pos = len(log_text())
    m.click(14, 744)
    time.sleep(1.2)
    m.type_text("tetris")
    time.sleep(0.8)
    m.qmp.chord("ret")
    check(r"tetris: opened", "Tetris launches from the Start-menu search", 10, pos)
    check(r"tetris: started", "the Start-menu launch shows a live board", 6, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-games8.ppm")
    pos = len(log_text())
    m.click(312 + 400 - 23, 80 + 19)
    check(r"tetris: closed", "the second Tetris window closes", 8, pos)


if __name__ == "__main__":
    main()
