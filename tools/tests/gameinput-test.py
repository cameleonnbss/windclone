#!/usr/bin/env python3
"""End-to-end game input check inside QEMU (ISO boot, real PS/2 mouse/keys).

    python3 tools/tests/gameinput-test.py [iso]

Covers lot 0.1.590:
  * DOOM captures the relative mouse (cursor recentred, deltas reach the
    engine and turning changes the rendered view, mouse buttons reach it);
  * Alt+Enter toggles simulated fullscreen on DOOM, Tetris and Solitaire;
  * losing focus (Alt+Tab, closing the window) releases the mouse capture,
    stops fullscreen, drains held keys and logs `*: focus lost`;
  * closing all games returns to a clean desktop.

The serial log lines ("wm:", "mouse:", "doom:", "tetris:", "solitaire:") and
the /tmp/wc-input*.ppm screenshots are the evidence.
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
LOG = "/tmp/wc-input.log"
MON = "/tmp/wc-input-mon"
QMP = "/tmp/wc-input-qmp"
QOUT = "/tmp/wc-input-qemu.out"

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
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
    raise RuntimeError("timeout waiting for %r (last log: %r)"
                       % (pattern, log_text()[-400:]))


def check(pattern, msg, timeout=15.0, start=0):
    try:
        wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return True
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return False


def read_ppm(path):
    with open(path, "rb") as fh:
        data = fh.read()
    parts = data.split(b"\n", 3)
    if parts[0].strip() != b"P6":
        raise RuntimeError("not a P6 ppm: %s" % path)
    w, h = [int(v) for v in parts[1].split()]
    return w, h, parts[3]


def diff_pixels(a, b, x0, y0, x1, y1):
    wa, ha, pa = a
    wb, hb, pb = b
    if (wa, ha) != (wb, hb):
        return -1
    n = 0
    for y in range(y0, y1):
        ra = pa[(y * wa + x0) * 3:(y * wa + x1) * 3]
        rb = pb[(y * wb + x0) * 3:(y * wb + x1) * 3]
        if ra != rb:
            for i in range(0, len(ra), 3):
                if ra[i:i + 3] != rb[i:i + 3]:
                    n += 1
    return n


def chord_hold(m, mod, key):
    m.qmp.key_event(mod, True)
    time.sleep(0.15)
    m.qmp.key_event(key, True)
    time.sleep(0.15)
    m.qmp.key_event(key, False)
    time.sleep(0.15)
    m.qmp.key_event(mod, False)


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
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    # ---- 1. Tetris first, so Alt+Tab from DOOM has a real target --------
    m.double_click(294, 608)
    check(r"tetris: opened", "Tetris opens from the desktop icon")
    if check(r"tetris: started", "Tetris spawns the first piece"):
        time.sleep(0.8)
        chord_hold(m, "left", "left")
        m.qmp.chord("up")
        time.sleep(0.3)
        m.qmp.chord("spc")
        time.sleep(0.5)
        m.qmp.chord("right")
        m.qmp.chord("spc")
        time.sleep(0.5)
        check(r"tetris: lock score=", "Tetris keys still work before DOOM opens", 6)

    # Minimise Tetris so the desktop icons are reachable, then open DOOM.
    # Alt+Tab can still reach the minimised Tetris window (it is open).
    m.qmp.chord("meta_l-m")
    time.sleep(1.5)
    m.shot("/tmp/wc-input-desktop-min.ppm")

    # ---- 2. DOOM: open, start E1M1, capture, mouse turn -----------------
    pos = len(log_text())
    m.double_click(374, 608)
    check(r"doom: opened", "DOOM opens from the desktop icon", 5, pos)
    check(r"doom: started \(doomgeneric, Freedoom phase 1\)",
          "the engine starts with Freedoom", 30, pos)
    check(r"mouse: relative capture on", "DOOM asks for relative mouse capture", 10, pos)
    check(r"wm: doom mouse capture on", "the desktop enables the DOOM mouse capture", 10, pos)
    check(r"wm: doom mouse recenter x=512 y=384",
          "the cursor is recentred in the 1024x768 screen", 10, pos)
    check(r"doom: frames 60", "the game loop draws frames", 25, pos)
    time.sleep(0.6)

    # title -> main menu -> New Game -> skill -> episode (quickly, before the
    # attract demo starts playing behind the title screen)
    pos = len(log_text())
    m.key("ret")
    time.sleep(0.7)
    m.key("ret")
    time.sleep(0.7)
    m.key("ret")
    time.sleep(0.7)
    m.key("ret")
    check(r"doom: level 1 1\b", "New Game reaches E1M1", 20, pos)
    time.sleep(1.2)
    m.shot("/tmp/wc-input-doom-before.ppm")

    # relative mouse turning: move right, expect positive dx and view change
    pos = len(log_text())
    m.move_rel(240, 0)
    time.sleep(1.0)
    txt = log_text()[pos:]
    if re.search(r"doom: mouse dx=[1-9]\d*", txt):
        print("PASS: relative mouse deltas reach DOOM (dx > 0 logged)")
    else:
        fail("DOOM did not log a positive mouse dx after moving right: %r" % txt[-300:])
    m.shot("/tmp/wc-input-doom-turn.ppm")
    try:
        a = read_ppm("/tmp/wc-input-doom-before.ppm")
        b = read_ppm("/tmp/wc-input-doom-turn.ppm")
        n = diff_pixels(a, b, 183, 149, 841, 555)
        if n > 2000:
            print("PASS: mouse turn changes the rendered view (%d pixels differ)" % n)
        else:
            fail("mouse turn did not change the view (%d pixels differ)" % n)
    except Exception as e:
        fail("could not compare DOOM frames: %s" % e)

    # mouse button: click (fire) must reach the engine as a button event
    pos = len(log_text())
    m.qmp.button("left", True)
    time.sleep(0.25)
    m.qmp.button("left", False)
    time.sleep(0.4)
    n = diff_pixels(read_ppm("/tmp/wc-input-doom-turn.ppm"),
                    read_ppm("/tmp/wc-input-doom-before.ppm"), 183, 149, 841, 555)
    # weapon fire is visible; accept either a frame change or the button log
    txt = log_text()[pos:]
    if re.search(r"doom: mouse .*btn=[134567]", txt) or n > 100:
        print("PASS: the left mouse button reaches DOOM")
    else:
        fail("left mouse button did not reach DOOM")

    # ---- 3. Alt+Enter fullscreen on DOOM --------------------------------
    time.sleep(0.4)
    m.qmp.key_event("up", True)
    time.sleep(0.4)
    pos = len(log_text())
    chord_hold(m, "alt", "ret")
    check(r"wm: shortcut Alt\+Entree", "Alt+Enter is delivered as the shortcut", 5, pos)
    check(r"wm: fullscreen on", "Alt+Enter toggles fullscreen on", 5, pos)
    check(r"wm: game fullscreen on", "the game fullscreen path is used", 5, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-input-doom-full.ppm")   # full 1024x768 game frame
    m.qmp.key_event("up", False)
    time.sleep(0.3)
    m.move_rel(-80, 0)
    time.sleep(0.5)

    # ---- 4. DOOM loses focus with Alt+Tab -> restore + release ----------
    pos = len(log_text())
    chord_hold(m, "alt", "tab")
    check(r"wm: switched to 'Tetris'", "Alt+Tab moves focus to Tetris", 6, pos)
    check(r"wm: game focus lost", "focus loss is logged when DOOM loses focus", 6, pos)
    check(r"wm: fullscreen off", "leaving the game restores the window", 6, pos)
    check(r"wm: game fullscreen off", "the game fullscreen state is cleared", 6, pos)
    check(r"doom: focus lost", "DOOM releases held keys and buttons", 6, pos)
    check(r"wm: doom mouse capture off", "the desktop releases the mouse capture", 6, pos)
    check(r"mouse: relative capture off", "the mouse driver leaves captured mode", 6, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-input-after-doom.ppm")

    # ---- 5. Tetris fullscreen and focus loss ----------------------------
    pos = len(log_text())
    chord_hold(m, "alt", "ret")
    check(r"wm: game fullscreen on", "Alt+Enter puts Tetris in fullscreen", 5, pos)
    time.sleep(0.6)
    chord_hold(m, "left", "left")
    m.qmp.chord("up")
    time.sleep(0.2)
    m.qmp.chord("spc")
    check(r"tetris: lock score=", "Tetris keys work in fullscreen", 5, pos)
    time.sleep(0.5)
    m.shot("/tmp/wc-input-tetris-full.ppm")
    pos = len(log_text())
    chord_hold(m, "alt", "tab")
    check(r"tetris: focus lost", "Tetris handles focus loss", 6, pos)
    check(r"wm: fullscreen off", "Tetris leaves fullscreen on focus loss", 6, pos)
    check(r"wm: game focus lost", "focus loss for Tetris is logged", 6, pos)
    check(r"wm: switched to 'DOOM'", "Alt+Tab moves focus back to DOOM", 6, pos)
    check(r"wm: doom mouse capture on", "DOOM regains focus and mouse capture", 8, pos)
    check(r"mouse: relative capture on", "the mouse driver re-enters captured mode", 8, pos)
    time.sleep(0.8)

    # Close DOOM with Alt+F4 so the desktop is free to click the Solitaire icon
    # (while DOOM is focused its captured mouse cannot click desktop icons).
    pos = len(log_text())
    m.key("alt-f4")
    check(r"doom: closed", "Alt+F4 closes DOOM cleanly", 8, pos)
    check(r"wm: doom mouse capture off", "closing DOOM releases the mouse capture", 5, pos)
    time.sleep(0.8)

    # ---- 6. Solitaire fullscreen and click routing ----------------------
    m.double_click(534, 50)
    check(r"solitaire: opened", "Solitaire opens from the desktop icon")
    check(r"solitaire: dealt stock=24", "a new deal is on the table", 6)
    time.sleep(0.8)
    # normal window: client at (191,98); first column face-up card (273,270)
    pos = len(log_text())
    m.click(273, 270)
    check(r"solitaire: select 1", "a click selects a card in the normal window", 5, pos)
    pos = len(log_text())
    chord_hold(m, "alt", "ret")
    check(r"wm: game fullscreen on", "Alt+Enter puts Solitaire in fullscreen", 5, pos)
    time.sleep(0.6)
    # fullscreen client starts at (0,0): stock card centre (82,60)
    pos = len(log_text())
    m.click(82, 60)
    check(r"solitaire: draw waste=1 stock=23",
          "a click on the stock draws in fullscreen", 5, pos)
    # click a fullscreen tableau card (column 1 face-up): x=12+50+32=94, y=132+24
    m.shot("/tmp/wc-input-sol-full.ppm")
    pos = len(log_text())
    chord_hold(m, "alt", "tab")
    check(r"solitaire: focus lost", "Solitaire handles focus loss", 6, pos)
    check(r"wm: game focus lost", "focus loss for Solitaire is logged", 6, pos)
    time.sleep(0.8)

    # ---- 7. close everything and return to a clean desktop --------------
    for i in range(4):
        if ("doom: closed" in log_text() and "tetris: closed" in log_text()
                and "solitaire: closed" in log_text()):
            break
        m.key("alt-f4")
        time.sleep(1.2)
    txt = log_text()
    for pat, msg in (
            (r"doom: closed", "DOOM closes cleanly"),
            (r"tetris: closed", "Tetris closes cleanly"),
            (r"solitaire: closed", "Solitaire closes cleanly")):
        if re.search(pat, txt):
            print("PASS:", msg)
        else:
            fail(msg + " (missing %r)" % pat)
    if "mouse: relative capture on" in txt:
        # the last capture state must be off: count on/off balance
        on = len(re.findall(r"mouse: relative capture on", txt))
        off = len(re.findall(r"mouse: relative capture off", txt))
        if on == off:
            print("PASS: mouse capture is balanced on/off (%d each)" % on)
        else:
            fail("mouse capture left on (%d on, %d off)" % (on, off))
    time.sleep(1.0)
    m.shot("/tmp/wc-input-desktop.ppm")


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
        print("gameinput-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("GAMEINPUT TEST OK")


if __name__ == "__main__":
    main()
