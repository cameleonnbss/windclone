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
import codecs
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

# Incremental log cache: the serial log grows to several MB on a slow TCG
# boot and the test loop reads it several times per second. Re-reading the
# whole file each time made steering lag behind the game; now each call only
# reads the bytes added since the last one.
_log_cache = ""
_log_pos = 0
_log_dec = codecs.getincrementaldecoder("utf-8")("replace")
_pos_count = 0


def reset_log_cache():
    global _log_cache, _log_pos, _log_dec, _pos_count
    _log_cache = ""
    _log_pos = 0
    _log_dec = codecs.getincrementaldecoder("utf-8")("replace")
    _pos_count = 0


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


def log_text():
    global _log_cache, _log_pos, _pos_count
    try:
        size = os.path.getsize(LOG)
    except OSError:
        return _log_cache
    if size < _log_pos:
        reset_log_cache()
    if size > _log_pos:
        try:
            with open(LOG, "rb") as fh:
                fh.seek(_log_pos)
                data = fh.read()
            if data:
                old_len = len(_log_cache)
                _log_cache += _log_dec.decode(data)
                _log_pos += len(data)
                s = max(0, old_len - 10)
                _pos_count += (_log_cache.count("doom: pos ", s, len(_log_cache)) -
                               _log_cache.count("doom: pos ", s, old_len))
        except OSError:
            pass
    return _log_cache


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


def wait_pos_lines(n=1, timeout=2.0):
    """Wait until at least n new `doom: pos` frame lines arrived."""
    target = _pos_count + n
    deadline = time.time() + timeout
    while time.time() < deadline and _pos_count < target:
        time.sleep(0.03)
        log_text()
    return _pos_count >= target


def wait_stopped_frames(need=2, max_wait=6.0):
    """Wait until two consecutive NEW position frames show the same point.
    Wall-clock sleeps were fooled by a 1-2 fps guest (two lines 0.7 s apart);
    counting frames proves the engine really rendered a still player."""
    deadline = time.time() + max_wait
    last = latest_pos()
    c = _pos_count
    same = 0
    while time.time() < deadline:
        log_text()
        if _pos_count > c:
            c = _pos_count
            p = latest_pos()
            if p and last and math.hypot(p[0] - last[0], p[1] - last[1]) <= 1.0:
                same += 1
            else:
                same = 0
            last = p
            if same >= need:
                return p
        time.sleep(0.03)
    return latest_pos()


def steer(m, target, timeout=90, stop_at=14):
    """Walk in a straight line to target with real arrow keys (Left/Right
    turn toward it, Up walks, Up + Right Shift runs the long legs). The
    port logs the player position every rendered frame; on a slow TCG host
    one frame can last more than 0.7 s, so near the switch the player stops
    in short taps and the loop waits for real frame telemetry before each
    distance check, instead of guessing with wall-clock sleeps."""
    tx, ty = target
    t0 = time.time()
    stalls = 0
    pulse = 0.03
    while time.time() - t0 < timeout:
        pos = latest_pos()
        if pos is None:
            time.sleep(0.05)
            continue
        x, y, ang = pos
        d = math.hypot(tx - x, ty - y)
        if d <= stop_at:
            # Confirm on the frame log that the player is really still
            # before the caller leaves noclip (a slow frame hides a slide).
            p = wait_stopped_frames(2, 4.0)
            if p and math.hypot(tx - p[0], ty - p[1]) <= max(stop_at * 1.75, 14.0):
                return True
            continue
        want = math.degrees(math.atan2(ty - y, tx - x)) % 360.0
        err = (want - ang + 180.0) % 360.0 - 180.0
        if abs(err) > 9.0:
            if d > 250.0:
                m.qmp.key_event("shift", False)
                m.qmp.key_event("up", False)
                wait_stopped_frames(1, 3.0)
            if abs(err) > 60.0:
                turn = 0.22
            elif abs(err) > 25.0:
                turn = 0.13
            else:
                turn = 0.06
            c = _pos_count
            tap(m, "left" if err > 0 else "right", turn)
            wait_pos_lines(1, 0.8)   # let the new angle reach the frame log
            if _pos_count == c:
                time.sleep(0.05)
            continue
        if d > 250.0:
            # Run the long legs, then release and let the momentum die once
            # before the final walk so a slow frame cannot slide through the
            # switch wall.
            m.qmp.key_event("shift", True)
            m.qmp.key_event("up", True)
            time.sleep(min(0.16, max(0.05, (d - 100.0) / 2000.0)))
            m.qmp.key_event("up", False)
            m.qmp.key_event("shift", False)
            time.sleep(0.04)
            pos2 = latest_pos()
            if pos2 and math.hypot(pos2[0] - x, pos2[1] - y) < 2:
                stalls += 1
                if stalls >= 20:
                    print("  walk stuck at (%d, %d) angle %d, target %s" % (x, y, ang, target))
                    return False
            else:
                stalls = 0
            continue
        # Near the switch: one very short walk tap from a stopped player,
        # then wait for two real still frames and measure again. The tap
        # length grows only if a slow frame missed the key entirely.
        p0 = wait_stopped_frames(2, 5.0)
        if p0 is None:
            continue
        d = math.hypot(tx - p0[0], ty - p0[1])
        if d <= stop_at:
            return True
        x, y, ang = p0
        want = math.degrees(math.atan2(ty - y, tx - x)) % 360.0
        err = (want - ang + 180.0) % 360.0 - 180.0
        if abs(err) > 9.0:
            continue
        tap(m, "up", pulse)
        p1 = wait_stopped_frames(2, 5.0)
        if p1 and math.hypot(p1[0] - x, p1[1] - y) < 1.0:
            stalls += 1
            pulse = min(0.2, pulse * 1.7)
            if stalls >= 15:
                print("  walk stuck at (%d, %d) angle %d, target %s" % (x, y, ang, target))
                return False
        else:
            stalls = 0
            pulse = 0.03
    print("  walk timeout at %s, target %s" % (latest_pos(), target))
    return False


def release_all(m):
    """Send key-ups for the movement keys: a key-up lost in a busy input
    ring would leave the player walking or turning on its own."""
    for k in ("up", "down", "left", "right", "shift"):
        m.qmp.key_event(k, False)


def face_to(m, target, timeout=12):
    """Turn in place until the player faces target degrees (0 east, 90 north)."""
    release_all(m)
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


def cheat_flags():
    ms = re.findall(r"doom: cheats 0x[0-9a-f]+ -> (0x[0-9a-f]+)", log_text())
    return int(ms[-1], 16) if ms else 0


def set_cheats(m, noclip):
    """IDDQD for god mode, then IDSPISPOPD only when noclip is not in the
    wanted state (the cheat toggles the flag). Returns the flags read back."""
    want = 2 | (1 if noclip else 0)
    time.sleep(2.0)               # let the level wipe finish
    for _ in range(5):
        if not (cheat_flags() & 2):
            for ch in "iddqd":
                m.qmp.chord(ch)
                time.sleep(0.12)
            time.sleep(0.6)
        if bool(cheat_flags() & 1) != noclip:
            for ch in "idspispopd":
                m.qmp.chord(ch)
                time.sleep(0.12)
            time.sleep(0.6)
        if (cheat_flags() & 3) == want:
            break
        time.sleep(1.0)
    return cheat_flags()


def switch_point(sx_, sy_, sface):
    """Point on the switch wall in front of the stand point (40 units in
    front of it along the facing)."""
    return (sx_ + 40.0 * math.cos(math.radians(sface)),
            sy_ + 40.0 * math.sin(math.radians(sface)))


def at_switch(p, sx_, sy_, sface):
    """True when p is close enough to the switch wall point to use it: the
    Doom use trace reaches 64 units, 58 leaves a margin."""
    wx, wy = switch_point(sx_, sy_, sface)
    return math.hypot(p[0] - wx, p[1] - wy) <= 62.0


def aim_at_wall(m, wx, wy):
    """Face the wall point from where the player stands: the use trace then
    hits the switch linedef even with a sideways offset."""
    p = latest_pos()
    if not p:
        return False
    ang = math.degrees(math.atan2(wy - p[1], wx - p[0])) % 360.0
    return face_to(m, ang)


def exit_map(m, cur, nxt):
    """Leave E1M<cur> through its real exit switch: the switch linedef is
    read from the WAD (_doom_map.py), the player walks to it in noclip with
    the arrow keys, leaves noclip, faces the wall and presses Space. The
    intermission of the engine then loads E1M<nxt>."""
    name = "E1M%d" % cur
    dm = DoomMap(name)
    line_no, sx_, sy_, sface = dm.exit_switch(name)
    print("%s exit switch: linedef %d, stand at (%d, %d), face %d degrees"
          % (name, line_no, sx_, sy_, sface))
    flags = set_cheats(m, True)
    if not (flags & 1):
        fail("IDSPISPOPD did not set noclip for the %s walk (%r)" % (name, hex(flags)))
    tx = sx_ + 14.0 * math.cos(math.radians(sface))
    ty = sy_ + 14.0 * math.sin(math.radians(sface))
    pos = len(log_text())
    in_alcove = False
    for _ in range(5):
        if not steer(m, (tx, ty), timeout=90, stop_at=8):
            break
        p = latest_pos()
        if p and at_switch(p, sx_, sy_, sface):
            in_alcove = True
            break
    if in_alcove:
        print("PASS: the player walked to the %s exit switch alcove (at %s)"
              % (name, latest_pos()[:2]))
    else:
        fail("the player did not reach the %s exit switch alcove" % name)
    # Stay in noclip for the aimed use: vanilla Doom adds damage thrust
    # before its god-mode check, so a nearby monster can knock the player
    # out of the alcove after leaving noclip. P_UseLines has no noclip
    # check, so Space on the real exit linedef still starts the intermission.
    release_all(m)
    wait_stopped_frames(2, 5.0)
    p = latest_pos()
    if not p or not at_switch(p, sx_, sy_, sface):
        fail("the player slid out of the %s exit alcove (%s)" % (name, p))
    WY = switch_point(sx_, sy_, sface)
    if aim_at_wall(m, WY[0], WY[1]):
        time.sleep(0.2)
        for _ in range(12):
            if re.search(r"doom: intermission episode=1 map=%d\b" % cur, log_text()[pos:]):
                break
            tap(m, "spc", 0.3)
            time.sleep(0.35)
    else:
        fail("the player did not face the %s exit switch" % name)
    check(r"doom: intermission episode=1 map=%d next=%d\b" % (cur, nxt),
          "Space on the %s exit switch starts the intermission" % name, 8, pos)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-doom-intermission-e1m%d.ppm" % cur)
    for _ in range(3):
        m.qmp.key_event("spc", True)
        time.sleep(0.3)
        m.qmp.key_event("spc", False)
        time.sleep(0.8)
    check(r"doom: level start episode=1 map=%d\b" % nxt,
          "the intermission loads E1M%d (doom: level start episode=1 map=%d)" % (nxt, nxt), 25, pos)
    check(r"doom: level 1 %d\b" % nxt,
          "E1M%d is the active level (doom: level 1 %d)" % (nxt, nxt), 12, pos)
    check(r"doom: music e1m%d" % nxt,
          "E1M%d starts its own music (doom: music e1m%d)" % (nxt, nxt), 12, pos)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-doom-e1m%d.ppm" % nxt)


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
    reset_log_cache()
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
    tx = sx_ + 14.0 * math.cos(math.radians(sface))
    ty = sy_ + 14.0 * math.sin(math.radians(sface))
    pos = len(log_text())
    in_alcove = False
    for _ in range(5):
        if not steer(m, (tx, ty), timeout=90, stop_at=8):
            break
        p = latest_pos()
        if p and at_switch(p, sx_, sy_, sface):
            in_alcove = True
            break
    if in_alcove:
        print("PASS: the player walked to the E1M2 exit switch alcove (at %s)"
              % (latest_pos()[:2],))
    else:
        fail("the player did not reach the E1M2 exit switch alcove")
    # Stay in noclip for the aimed use: vanilla Doom adds damage thrust
    # before its god-mode check, so a nearby monster can knock the player
    # out of the alcove after leaving noclip. P_UseLines has no noclip
    # check, so Space on the real exit linedef still starts the intermission.
    release_all(m)
    wait_stopped_frames(2, 5.0)
    p = latest_pos()
    if not p or not at_switch(p, sx_, sy_, sface):
        fail("the player slid out of the exit alcove (%s)" % (p,))
    WY = switch_point(sx_, sy_, sface)
    if aim_at_wall(m, WY[0], WY[1]):
        time.sleep(0.2)
        for _ in range(12):
            if re.search(r"doom: intermission episode=1 map=2", log_text()[pos:]):
                break
            tap(m, "spc", 0.3)       # use the real exit switch line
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
          "the intermission loads E1M3 (doom: level start episode=1 map=3)", 25, pos)
    check(r"doom: level 1 3\b", "E1M3 is the active level (doom: level 1 3)", 12, pos)
    check(r"doom: music e1m3", "E1M3 starts its own music (doom: music e1m3)", 12, pos)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-doom-e1m3.ppm")

    # ---- savegame: F6 (Quicksave), slot 1, a name, Enter; then F9 ------
    # The save is written to the persistent disk (/Doom/.savegame/doomsav0.dsg:
    # temp.dsg then rename) and read back by the engine's Quickload: the port
    # logs the rename and the VFS read. F2 and F3 are global desktop hotkeys
    # (rename, search), so the game's F6/F9 quick save/load keys are used.
    pos = len(log_text())
    tap(m, "f6", 0.15)           # first quicksave: pick a slot
    time.sleep(1.5)
    m.shot("/tmp/wc-b8-doom-save.ppm")
    tap(m, "ret", 0.15)          # slot 1: asks for the save name
    time.sleep(0.8)
    m.qmp.chord("s")             # one character in the name field
    time.sleep(0.4)
    tap(m, "ret", 0.15)          # confirm the name: M_DoSave(0)
    check(r"doom: renamed /Doom/\.savegame/temp\.dsg -> /Doom/\.savegame/doomsav0\.dsg",
          "F6 quicksave writes /Doom/.savegame/doomsav0.dsg on the persistent disk", 14, pos)
    time.sleep(1.5)
    pos = len(log_text())
    tap(m, "f9", 0.15)           # Quickload: confirmation prompt
    time.sleep(1.2)
    m.shot("/tmp/wc-b8-doom-load.ppm")
    m.qmp.chord("y")             # confirm: M_QuickLoadResponse loads the slot
    check(r"doom: vfs read /Doom/\.savegame/doomsav0\.dsg bytes=\d+",
          "F9 quickload reads the saved game back (doom: vfs read /Doom/.savegame/doomsav0.dsg)", 14, pos)
    check(r"doom: pos -788 -216 90", "the loaded save resumes E1M3 at the saved position", 12, pos)
    time.sleep(2.5)

    # ---- mouse in the menu: Esc, pointer down moves the selection, left --
    # button opens Options, pointer right changes an option, right button --
    # goes back (doom_wc.c turns the relative mouse into menu key events). -
    pos = len(log_text())
    m.qmp.chord("esc")
    time.sleep(1.0)
    m.move_rel(0, 20)            # one line down: Options
    check(r"doom: menu mouse down", "mouse motion moves the menu selection (doom: menu mouse down)", 6, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-doom-menu-mouse.ppm")
    m.qmp.button("left", True)
    time.sleep(0.15)
    m.qmp.button("left", False)
    check(r"doom: menu mouse select", "left click confirms the menu line (doom: menu mouse select)", 6, pos)
    time.sleep(0.8)
    m.move_rel(20, 0)            # change the value of the selected option
    check(r"doom: menu mouse (right|down|select)", "mouse motion acts in the Options screen", 6, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-doom-options-mouse.ppm")
    m.qmp.button("right", True)
    time.sleep(0.15)
    m.qmp.button("right", False)
    check(r"doom: menu mouse back", "right click goes back out of the Options screen (doom: menu mouse back)", 6, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-doom-menu-mouse2.ppm")
    m.qmp.chord("esc")            # close the pause menu, back in the game
    time.sleep(1.0)

    # ---- campaign after E1M3: real exit switches of E1M3 then E1M4 ------
    exit_map(m, 3, 4)
    exit_map(m, 4, 5)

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
    # Vanilla Doom plays the title and then its attract demo: when the demo
    # starts right away the screen is GS_LEVEL (doom: level 1 3) and the
    # GS_DEMOSCREEN state is only brief, so any of the three lines proves
    # that End Game left the level for the title.
    check(r"doom: (back to menu|state 3\b|level 1 3\b)",
          "End Game returns to the DOOM title (title screen or attract demo)", 10, pos)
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
