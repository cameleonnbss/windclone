#!/usr/bin/env python3
"""End-to-end DOOM check inside QEMU (ISO boot, real PS/2 input only).

    python3 tools/tests/doom-test.py [iso]

Boots the ISO, opens DOOM from its desktop icon, waits for the engine to
load the Freedoom IWAD from the initrd, goes through the title screen, the
main menu and the episode menu into the first level, walks with the arrow
keys, fires with Ctrl, uses Space, checks that the frame actually changes
while walking, closes the window with its X button and launches DOOM again
from the Start-menu search. The serial log lines ("doom: ...") and the
screenshots (/tmp/wc-b8-doom*.ppm) are the evidence.
"""
import importlib.util
import math
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-b8-doom.log"
MON = "/tmp/wc-b8-doom-mon"
QMP = "/tmp/wc-b8-doom-qmp"
QOUT = "/tmp/wc-b8-doom-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

spec = importlib.util.spec_from_file_location("doom_map", os.path.join(HERE, "_doom_map.py"))
doom_map = importlib.util.module_from_spec(spec)
spec.loader.exec_module(doom_map)
DoomMap = doom_map.DoomMap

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


def read_ppm(path):
    with open(path, "rb") as fh:
        data = fh.read()
    # P6\n<w> <h>\n255\n
    parts = data.split(b"\n", 3)
    if parts[0].strip() != b"P6":
        raise RuntimeError("not a P6 ppm: %s" % path)
    w, h = [int(v) for v in parts[1].split()]
    return w, h, parts[3]


def diff_pixels(a, b, x0, y0, x1, y1):
    """Number of pixels that differ inside the crop (window content)."""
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


def latest_pos():
    """Last player position line of the port: (x, y, angle in degrees)."""
    ms = re.findall(r"doom: pos (-?\d+) (-?\d+) (\d+)", log_text()[-4000:])
    if not ms:
        return None
    return tuple(int(v) for v in ms[-1])


def tap(m, key, t):
    m.qmp.key_event(key, True)
    time.sleep(t)
    m.qmp.key_event(key, False)


def steer(m, target, timeout=90, stop_at=14):
    """Walk in a straight line to target with real arrow keys (Left/Right
    turn toward it, Up + Right Shift walks). The port logs the player
    position every frame; the loop turns, walks a short burst and repeats
    until the player stands at stop_at map units from the target."""
    tx, ty = target
    t0 = time.time()
    stalls = 0
    while time.time() - t0 < timeout:
        pos = latest_pos()
        if pos is None:
            time.sleep(0.05)
            continue
        x, y, ang = pos
        d = math.hypot(tx - x, ty - y)
        if d <= stop_at:
            # brake: the player has momentum; let the engine friction stop
            # it before the caller releases noclip
            time.sleep(0.45)
            return True
        want = math.degrees(math.atan2(ty - y, tx - x)) % 360.0
        err = (want - ang + 180.0) % 360.0 - 180.0
        if abs(err) > 9.0:
            tap(m, "left" if err > 0 else "right", 0.12 if abs(err) > 25.0 else 0.05)
            time.sleep(0.06)
            continue
        # run for long legs, walk the last stretch so the burst cannot
        # overshoot the target (run 400 u/s, walk 200 u/s)
        run = d > 90.0
        if run:
            m.qmp.key_event("shift", True)
        m.qmp.key_event("up", True)
        time.sleep(min(0.3, max(0.09, d / (1400.0 if run else 260.0))))
        m.qmp.key_event("up", False)
        if run:
            m.qmp.key_event("shift", False)
        time.sleep(0.06)
        pos2 = latest_pos()
        if pos2 and math.hypot(pos2[0] - x, pos2[1] - y) < 2:
            stalls += 1
            if stalls >= 15:
                print("  walk stuck at (%d, %d) angle %d, target %s" % (x, y, ang, target))
                return False
        else:
            stalls = 0
    print("  walk timeout at %s, target %s" % (latest_pos(), target))
    return False


def face_to(m, target, timeout=12):
    """Turn in place until the player faces target degrees (0 east, 90 north)."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        pos = latest_pos()
        if pos is None:
            time.sleep(0.1)
            continue
        err = (target - pos[2] + 180.0) % 360.0 - 180.0
        if abs(err) <= 7.0:
            return True
        tap(m, "left" if err > 0 else "right", 0.05)
        time.sleep(0.05)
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
           "-device", "sb16",     # real SB16 so the DMX mixer streams PCM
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
        print("doom-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("DOOM TEST OK")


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
    # A fresh ISO shows the first-run wizard: Enter accepts the default user.
    if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    # ---- open from the desktop icon (348,586) --------------------------
    m.double_click(374, 608)
    check(r"doom: opened", "DOOM opens from the desktop icon")
    if check(r"doom: started \(doomgeneric, Freedoom phase 1\)", "the engine starts and loads the Freedoom IWAD", 30):
        check(r"doom: frames 60", "the game loop draws frames", 25)
    check(r"doom: sound init 8 voices 11025 hz dmx", "the sound mixer starts (8 voices, DMX 11025 Hz)", 10)
    check(r"doom: music init midi synth 11025 hz", "the MIDI music synth starts", 10)
    check(r"doom: music \w+", "the title screen starts a music track (Freedoom MIDI)", 15)
    check(r"doom: music start midi synth", "the MIDI synth plays the song", 5)
    time.sleep(3.0)
    m.shot("/tmp/wc-b8-doom1.ppm")          # title screen

    # ---- title screen -> demo d'attraction -> menu -> New Game -> E1M1 ---
    # Freedoom joue une demo d'attraction (state 3 -> level 1 6) derriere le
    # titre : le premier Entree sort de la demo, les suivants traversent le
    # menu principal, New Game, l'episode et la difficulte jusqu'a E1M1.
    # On avance donc cran par cran jusqu'a voir level 1 1, avec une capture
    # du menu et une de E1M1.
    pos = len(log_text())
    ok = False
    for i in range(8):
        m.key("ret")
        time.sleep(1.3)
        if i == 1:
            m.shot("/tmp/wc-b8-doom2.ppm")      # main menu / episode menu
        if i == 2:
            m.shot("/tmp/wc-b8-doom3.ppm")      # skill menu
        if re.search(r"doom: level 1 1\b", log_text()[pos:]):
            ok = True
            break
    if ok:
        print("PASS: New Game / E1M1 starts a real game (GS_LEVEL)")
        check(r"doom: music e1m1", "E1M1 starts its own music track (doom: music e1m1)", 8)
    else:
        fail("New Game / E1M1 starts a real game (GS_LEVEL) (missing 'doom: level 1 1')")
    time.sleep(2.0)
    m.shot("/tmp/wc-b8-doom5.ppm")          # first level

    # ---- keyboard: walk (up arrow), turn (right arrow), fire (Ctrl), use --
    a = None
    try:
        a = read_ppm("/tmp/wc-b8-doom5.ppm")
    except Exception:
        pass
    m.qmp.key_event("up", True)
    time.sleep(2.0)
    m.shot("/tmp/wc-b8-doom6.ppm")          # while walking forward
    m.qmp.key_event("up", False)
    if a is not None:
        try:
            b = read_ppm("/tmp/wc-b8-doom6.ppm")
            n = diff_pixels(a, b, 183, 149, 841, 555)
            if n > 2000:
                print("PASS: walking forward changes the view (%d pixels differ)" % n)
            else:
                fail("walking forward did not change the view (%d pixels differ)" % n)
        except Exception as e:
            fail("could not compare frames: %s" % e)
    m.qmp.key_event("right", True)
    time.sleep(1.0)
    m.qmp.key_event("right", False)
    m.qmp.chord("ctrl")
    time.sleep(0.5)
    m.qmp.chord("ctrl")
    time.sleep(0.5)
    m.key("spc")
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-doom7.ppm")          # after turning, firing, using
    # ---- sound: the pistol shot streams to the SB16 mixer --------------
    check(r"audio: pcm stream start", "sound samples stream to the SB16 (audio: pcm stream start)", 8)
    check(r"doom: sfx pistol \(shot\)", "firing plays the pistol sound (doom: sfx pistol)", 8)
    txt = log_text()
    if re.search(r"doom: key 173\b", txt):
        print("PASS: the up arrow reaches the engine (KEY_UPARROW)")
    else:
        fail("the up arrow never reached the engine")
    if re.search(r"doom: key 174\b", txt):
        print("PASS: the right arrow reaches the engine (KEY_RIGHTARROW)")
    else:
        fail("the right arrow never reached the engine")
    if re.search(r"doom: key 163\b", txt):
        print("PASS: Ctrl fire reaches the engine (KEY_FIRE)")
    else:
        fail("Ctrl fire never reached the engine")
    if re.search(r"doom: key 162\b", txt):
        print("PASS: Space use reaches the engine (KEY_USE)")
    else:
        fail("Space use never reached the engine")

    # ---- weapons and ammo: the classic IDKFA cheat typed on the keyboard --
    # gives every weapon and full ammo; the port logs the player stats.
    pos = len(log_text())
    for ch in "idkfa":
        m.qmp.chord(ch)
        time.sleep(0.12)
    time.sleep(1.5)
    wtxt = log_text()[pos:]
    am = re.search(r"doom: ammo bullets=(\d+) shells=(\d+) rockets=(\d+) cells=(\d+)", wtxt)
    if am and [int(v) for v in am.groups()] == [200, 50, 50, 300]:
        print("PASS: IDKFA gives real ammo (bullets=%s shells=%s rockets=%s cells=%s)"
              % am.groups())
    else:
        fail("IDKFA did not fill the ammo counters (%r)" % (str(am.groups()) if am else "no line"))
    if re.search(r"doom: weapons 0x[0-9a-f]+ -> 0x1ff\b", wtxt):
        print("PASS: IDKFA gives every weapon (doom: weapons 0x... -> 0x1ff)")
    else:
        fail("IDKFA did not give every weapon (missing 'doom: weapons ... -> 0x1ff')")
    if re.search(r"doom: armor \d+ -> \d+", wtxt):
        print("PASS: IDKFA gives armor (doom: armor ...)")
    else:
        fail("IDKFA gave no armor")

    # ---- weapon switch with the number keys and a second weapon sound -----
    # The weapon keys and fire are read on the game tic (gamekeydown): hold
    # them for a few tics (0.3 s) instead of an instant chord, which can fall
    # between two tics and be lost.
    def hold(qcode, t=0.3):
        m.qmp.key_event(qcode, True)
        time.sleep(t)
        m.qmp.key_event(qcode, False)
        time.sleep(0.1)
    pos = len(log_text())
    hold("3")                              # shotgun (wp_shotgun = 2)
    check(r"doom: weapon ready \d+ -> 2\b", "key 3 raises the shotgun (ready weapon 2)", 8, pos)
    # Firing the shotgun spends real shells (the "doom: sfx <name>" line is
    # only logged the first time a sound plays per boot, so another monster
    # may already have logged shotgn; the ammo counter cannot be faked).
    pos = len(log_text())
    hold("ctrl")
    check(r"doom: ammo bullets=200 shells=49\b",
          "the shotgun fires a real shell (ammo shells 50 -> 49)", 6, pos)
    pos = len(log_text())
    hold("2")                              # back to the pistol (ready weapon 1)
    check(r"doom: weapon ready \d+ -> 1\b", "key 2 switches back to the pistol (ready weapon 1)", 8, pos)

    # ---- warp to E1M2 with IDCLEV12: next level loads and plays its music -
    pos = len(log_text())
    for ch in "idclev12":
        m.qmp.chord(ch)
        time.sleep(0.12)
    check(r"doom: level 1 2\b", "IDCLEV12 loads E1M2 (doom: level 1 2)", 10, pos)
    check(r"doom: music e1m2", "E1M2 starts its own music (doom: music e1m2)", 8, pos)
    time.sleep(1.5)
    m.shot("/tmp/wc-b8-doom-e1m2.ppm")

    # ---- damage: walk into the level and let the monsters attack ---------
    pos = len(log_text())
    m.qmp.key_event("up", True)
    time.sleep(2.5)
    m.qmp.key_event("up", False)
    try:
        wait_for(r"doom: hurt \d+ -> \d+", 18, pos)
        hm = re.search(r"doom: hurt (\d+) -> (\d+)", log_text()[pos:])
        print("PASS: monsters hurt the player (doom: hurt %s -> %s)" % hm.groups())
    except RuntimeError:
        fail("monsters did not damage the player in E1M2 (missing 'doom: hurt')")
    m.shot("/tmp/wc-b8-doom-hurt.ppm")

    # ---- end of level: walk physically to the E1M2 exit switch -----------
    # The exit switch is read from the map itself (tools/tests/_doom_map.py:
    # the S1 Exit level linedef 737, special 11, wall at y=1248). E1M2 keeps
    # its real route behind key doors, lifts and a teleport, so the harness
    # walks the player to the switch in noclip (idspispopd, a standard Doom
    # cheat) with real arrow keys, leaves noclip, faces the wall and presses
    # Space on the real switch line. No F9 / G_ExitLevel hook is used: the
    # engine enters the intermission from the linedef special itself, and
    # the test fails if the switch is gone or does not trigger the exit.
    # The port logs the player position every frame (doom: pos x y angle).
    pos = len(log_text())
    for ch in "iddqd":
        m.qmp.chord(ch)
        time.sleep(0.12)
    time.sleep(0.5)
    for ch in "idspispopd":
        m.qmp.chord(ch)
        time.sleep(0.1)
    time.sleep(0.6)
    cm = re.findall(r"doom: cheats 0x[0-9a-f]+ -> (0x[0-9a-f]+)", log_text()[pos:])
    have_cheats = int(cm[-1], 16) if cm else 0
    if have_cheats & 2:
        print("PASS: IDDQD gives god mode (doom: cheats -> 0x%x)" % have_cheats)
    else:
        fail("IDDQD did not set god mode (%r)" % cm[-1:])
    if have_cheats & 1:
        print("PASS: IDSPISPOPD gives noclip for the walk to the exit room (doom: cheats -> 0x%x)" % have_cheats)
    else:
        fail("IDSPISPOPD did not set noclip (%r)" % cm[-1:])
    check(r"doom: pos -?\d+ -?\d+ \d+", "the port logs the player position (doom: pos x y angle)", 5)

    dm = DoomMap("E1M2")
    line_no, sx_, sy_, sface = dm.exit_switch("E1M2")
    print("E1M2 exit switch: linedef %d, stand at (%d, %d), face %d degrees"
          % (line_no, sx_, sy_, sface))
    pos = len(log_text())
    in_alcove = False
    for _ in range(5):
        if not steer(m, (sx_, sy_), timeout=70, stop_at=9):
            break
        p = latest_pos()
        if p and math.hypot(p[0] - sx_, p[1] - sy_) <= 12:
            in_alcove = True
            break
    if in_alcove:
        print("PASS: the player walked to the E1M2 exit switch alcove (at %s)"
              % (latest_pos()[:2],))
    else:
        fail("the player did not reach the E1M2 exit switch alcove")
    # leave noclip, face the switch wall and use it with Space
    for ch in "idspispopd":
        m.qmp.chord(ch)
        time.sleep(0.1)
    time.sleep(0.5)
    p = latest_pos()
    if not p or math.hypot(p[0] - sx_, p[1] - sy_) > 16:
        fail("the player slid out of the exit alcove (%s)" % (p,))
    if face_to(m, sface):
        time.sleep(0.2)
        for _ in range(8):
            if re.search(r"doom: intermission episode=1 map=2", log_text()[pos:]):
                break
            tap(m, "spc", 0.15)      # use the real exit switch line
            time.sleep(0.35)
    else:
        fail("the player did not face the E1M2 exit switch")
    check(r"doom: intermission episode=1 map=2 next=3\b",
          "Space on the E1M2 exit switch starts the intermission", 8, pos)
    # the wipe takes a moment: let the real intermission screen settle
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-doom-intermission.ppm")
    # Space (BT_USE) accelerates the intermission: one press skips the
    # stat count-up, a second one skips the "next location" screen. A short
    # hold guarantees at least one game tic sees the button.
    for _ in range(3):
        m.qmp.key_event("spc", True)
        time.sleep(0.3)
        m.qmp.key_event("spc", False)
        time.sleep(0.8)
    check(r"doom: level start episode=1 map=3\b",
          "the intermission loads E1M3 (doom: level start episode=1 map=3)", 15, pos)
    check(r"doom: level 1 3\b", "E1M3 is the active level (doom: level 1 3)", 6, pos)
    check(r"doom: music e1m3", "E1M3 starts its own music (doom: music e1m3)", 8, pos)
    time.sleep(1.5)
    m.shot("/tmp/wc-b8-doom-e1m3.ppm")

    # ---- keyboard menu: Escape opens the menu, arrows move in it --------
    pos = len(log_text())
    m.qmp.chord("esc")
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-doom8.ppm")          # in-game menu (Pause)
    m.key("down")
    time.sleep(0.5)
    m.shot("/tmp/wc-b8-doom9.ppm")          # selection moved in the menu
    m.key("up")
    time.sleep(0.5)
    m.qmp.chord("esc")
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-doom10.ppm")         # back in the game

    # ---- return to the menu: Escape, down to Options, Enter, Enter on End
    # Game, then y: M_EndGameResponse calls D_StartTitle (title/demo screen).
    pos = len(log_text())
    m.qmp.chord("esc")
    time.sleep(0.7)
    m.qmp.key_event("down", True)
    time.sleep(0.15)
    m.qmp.key_event("down", False)
    time.sleep(0.4)
    m.qmp.chord("ret")                      # Options
    time.sleep(0.6)
    m.qmp.chord("ret")                      # End Game -> confirmation message
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-doom-endgame.ppm")   # "End Game" confirmation
    m.qmp.chord("y")
    check(r"doom: back to menu", "End Game returns to the DOOM title/menu (doom: back to menu)", 10, pos)
    check(r"doom: state 3\b", "the title/demo screen is active again (doom: state 3)", 6, pos)
    check(r"doom: music \w+", "the title screen restarts its music", 6, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-doom-title-again.ppm")

    # ---- close with Alt+F4: the game holds the mouse capture, so the title
    # bar X is unreachable while DOOM has focus (real Windows behaviour).
    pos = len(log_text())
    m.key("alt-f4")
    check(r"doom: closed", "Alt+F4 closes DOOM while the mouse is captured", 8, pos)
    check(r"wm: doom mouse capture off", "closing releases the mouse capture", 8, pos)
    check(r"wm: window closed", "the window manager sees the window closed", 8, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-b8-doom11.ppm")         # back to the desktop

    # ---- launch from the Start menu search ------------------------------
    pos = len(log_text())
    m.click(14, 744)                        # Start button
    time.sleep(0.8)
    m.type_text("doom")
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-doom12.ppm")         # Start-menu search
    m.qmp.chord("ret")
    check(r"doom: opened", "DOOM launches from the Start-menu search", 10, pos)
    check(r"doom: started", "the second session starts", 30, pos)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-doom13.ppm")         # title screen again
    pos = len(log_text())
    m.key("alt-f4")
    check(r"doom: closed", "Alt+F4 closes the second window", 8, pos)

    # ---- the mixer decoded more than shots (doors, monsters, pickups) ---
    names = sorted(set(re.findall(r"doom: sfx (\w+)", log_text())))
    print("sound effects played:", ", ".join(names))
    if len(names) >= 3:
        print("PASS: several distinct effects are mixed (%d: %s)" % (len(names), ", ".join(names)))
    else:
        fail("fewer than 3 distinct sound effects were played (%r)" % names)


if __name__ == "__main__":
    main()
