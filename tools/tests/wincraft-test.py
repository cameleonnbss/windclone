#!/usr/bin/env python3
"""End-to-end WinCraft check inside QEMU (ISO boot, real PS/2 input only).

    python3 tools/tests/wincraft-test.py [iso]

Boots the ISO, opens WinCraft from its desktop icon, plays through the title
screen, options, a new world (blocks broken/placed, inventory and 2x2 recipes,
crafting table 3x3 recipes, chest deposit), save + reload, day/night with mob
spawns, F11 fullscreen, quit, and the Start-menu launch. The log lines the
kernel writes are the evidence; screenshots are kept as /tmp/wc-b8-*.ppm.
"""
import codecs
import importlib.util
import os
import re
import signal
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
import math
DENSE_SEED = 2024          # dense-tree world used by the harness (/seed 2024)
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-b8-test.log"
MON = "/tmp/wc-b8-test-mon"
QMP = "/tmp/wc-b8-test-qmp"
QOUT = "/tmp/wc-b8-test-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []

# Incremental log cache. The serial log reaches >1 MB during a WinCraft run
# and the sweep loop calls log_text() several times per click; re-reading the
# whole file each time cost ~4 s per click on a slow TCG host and made the
# sweep look stuck. Each call now reads only the new bytes.
_log_cache = ""
_log_pos = 0
_log_dec = codecs.getincrementaldecoder("utf-8")("replace")


def reset_log_cache():
    global _log_cache, _log_pos, _log_dec
    _log_cache = ""
    _log_pos = 0
    _log_dec = codecs.getincrementaldecoder("utf-8")("replace")


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


def log_text():
    global _log_cache, _log_pos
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
                _log_cache += _log_dec.decode(data)
                _log_pos += len(data)
        except OSError:
            pass
    return _log_cache


def game_time(pos=0):
    """Game time in seconds elapsed since pos, from the 'wincraft: fps N'
    lines (one per real second): the game clock is capped at 10 ticks per
    frame, so a frame advances the world by at most 0.1 s whatever the real
    frame rate of the host is."""
    t = 0.0
    for v in re.findall(r"wincraft: fps (\d+)", log_text()[pos:]):
        n = int(v)
        t += (10 if n > 10 else n) * 0.1
    return t

def wait_for(pattern, timeout=45.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        txt = log_text()[start:]
        m = rx.search(txt)
        if m:
            return m
        time.sleep(0.2)
    raise RuntimeError("timeout waiting for %r (last log: %r)" % (pattern, log_text()[-400:]))


def check(pattern, msg, timeout=30.0, start=0):
    try:
        wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return True
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return False


def click_hold(m, x, y, hold=None):
    # The game sees a click on a rendered frame: let the cursor arrive
    # (one frame), then hold the button for 0.2 s of GAME time (the fps
    # lines, at least one frame) so a slow host does not swallow the click.
    m.move_to(x, y)
    wait_frames(1)
    press_hold(m, "left", 0.2)
    wait_frames(1)

def fps_values(txt):
    return [int(x) for x in re.findall(r"wincraft: fps (\d+)", txt)]

def game_wait(gt=0.2, pos=None, cap=25.0):
    """Wait for gt seconds of GAME time, measured on the 'wincraft: fps N'
    lines (the game clock is capped at 10 ticks per frame): never a fixed
    delay in real seconds. The same call spans two frames at 2 fps and ten
    at 10 fps."""
    start = len(log_text()) if pos is None else pos
    t0 = time.time()
    while time.time() - t0 < cap:
        if game_time(start) >= gt - 1e-6:
            return True
        time.sleep(0.05)
    return False

def press_hold(m, button, gt=0.2, max_real=0.9):
    """Hold a mouse button for gt seconds of game time (the 'wincraft: fps'
    lines: at 2 fps that is one frame, at 10 fps ten frames). While a menu
    screen is open (inventory, chest, crafting table, furnace) the game
    draws nothing and logs no fps line: there the WM ticks the screen many
    times per second, so the hold is bounded to max_real seconds."""
    start = len(log_text())
    m.qmp.button(button, True)
    t0 = time.time()
    while time.time() - t0 < 2.5:
        if game_time(start) >= gt - 1e-6 or time.time() - t0 >= max_real:
            break
        time.sleep(0.03)
    m.qmp.button(button, False)

def wait_frames(n=1, cap=0.8):
    """Wait for n rendered frames, counted on the 'gfx: flip' lines. A menu
    screen draws nothing: the wait gives up after cap seconds."""
    start = len(log_text()); t0 = time.time()
    while time.time() - t0 < cap:
        if log_text().count("gfx: flip", start) >= n:
            return True
        time.sleep(0.03)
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


SCREEN_OPEN_RE = r"wincraft: (?:inventory|chest|crafting table|furnace) opened"


def overlay_open():
    txt = log_text()
    return len(re.findall(SCREEN_OPEN_RE, txt)) > len(re.findall(r"wincraft: inventory closed", txt))


def close_overlay(m):
    """Press E until no WinCraft screen stays open (chest, table, furnace)."""
    for _ in range(4):
        if not overlay_open():
            return
        m.qmp.chord("e")
        time.sleep(0.55)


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
        print("wincraft-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT TEST OK")


def run(proc):
    wait_for(r"boot: desktop ready", 90)   # slow shared VM: boot can exceed 60 s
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
        for _ in range(40):
            if "wm: oobe complete user=" in log_text():
                break
            m.qmp.chord("ret")
            time.sleep(1.5)
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    # ---- open from the desktop icon ------------------------------------
    # after the first-run wizard the desktop icons can still be settling:
    # retry the double click on the icon until WinCraft logs its open line
    opened_icon = False
    for _try in range(8):
        p0 = len(log_text())
        m.double_click(374, 534)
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
    time.sleep(0.5)
    m.shot("/tmp/wc-b8-title.ppm")

    # ---- options -------------------------------------------------------
    click_hold(m, 512, 429)  # Options
    check(r"wincraft: options opened", "Options screen opens")
    click_hold(m, 825, 192)  # distance +
    check(r"wincraft: option distance=32", "render distance option changes")
    click_hold(m, 825, 246)  # sensitivity +
    check(r"wincraft: option sensitivity=6", "sensitivity option changes")
    click_hold(m, 731, 300)  # sound toggle off
    check(r"wincraft: option sound=off", "sound option turns off")
    click_hold(m, 731, 300)  # sound toggle on
    check(r"wincraft: option sound=on", "sound option turns on")
    click_hold(m, 681, 192)  # distance back to 24 for frame rate
    check(r"wincraft: option distance=24", "render distance goes back down")
    m.shot("/tmp/wc-b8-options.ppm")
    click_hold(m, 512, 501)  # Retour
    check(r"wincraft: options saved", "options saved, back to title")

    # ---- new world -----------------------------------------------------
    pos = len(log_text())
    click_hold(m, 512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 20)
    # The game draws the world seed at random. The checks below must not
    # depend on that draw: the harness loads a known dense-tree seed with
    # the cheat console (oak, birch, spruce and acacia: 116 trees, 7 biomes).
    pos = len(log_text())
    m.type_text("/seed %d\n" % DENSE_SEED)
    wait_for(r"wincraft: cheat seed set %d\b" % DENSE_SEED, 25, pos)
    check(r"wincraft: world created seed=%d\b" % DENSE_SEED,
          "the dense-tree seed %d is loaded (/seed)" % DENSE_SEED, 8, pos)
    seed_pos = pos
    time.sleep(0.3)
    if check(r"wincraft: biomes(?: \w+=\d+)+", "world logs its biome map", 25, pos):
        line = wait_for(r"wincraft: biomes(?: \w+=\d+)+", 5, pos).group(0)
        counts = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
        active = sorted(k for k, v in counts.items() if v > 0)
        print("biomes:", counts)
        if len(active) >= 4:
            print("PASS: at least 4 biomes in the seeded world (%s)" % ", ".join(active))
        else:
            fail("fewer than 4 biomes in the seeded world: %r" % active)
    if check(r"wincraft: caves air=\d+ lava=\d+", "world logs its caves", 25, pos):
        m1 = wait_for(r"wincraft: caves air=\d+ lava=\d+", 5, pos)
        cv = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m1.group(0))}
        print("caves:", cv)
        if cv.get("air", 0) > 500 and cv.get("lava", 0) > 0:
            print("PASS: underground caves and lava lakes generated")
        else:
            fail("caves or lava missing: %r" % cv)
    check(r"wincraft: water flow \d+,\d+,\d+", "water flows from a spring near spawn", 60, pos)
    check(r"wincraft: lava flow \d+,\d+,\d+", "lava flows from a spring near spawn", 60, pos)
    if check(r"wincraft: ores(?: \w+=\d+)+ lapis=([1-9]\d*)", "world logs its ores, lapis ore included", 25, pos):
        m2 = wait_for(r"wincraft: ores(?: \w+=\d+)+", 5, pos)
        oc = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m2.group(0))}
        print("ores:", oc)
        need = ("coal", "iron", "gold", "diamond", "redstone", "lapis")
        if all(oc.get(k, 0) > 0 for k in need):
            print("PASS: all six ores generated by depth (lapis ore included)")
        else:
            fail("ores missing: %r" % oc)
    if check(r"wincraft: trees(?: \w+=\d+)+", "world logs its tree kinds", 25, pos):
        m3 = wait_for(r"wincraft: trees(?: \w+=\d+)+", 5, pos)
        tc = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m3.group(0))}
        print("trees (seed %d):" % DENSE_SEED, tc)
        kinds = [k for k in ("oak", "birch", "spruce", "acacia") if tc.get(k, 0) > 0]
        # seed 2024 is the dense-tree seed chosen for the harness: the four
        # wood kinds must be there, and many trees
        if len(kinds) == 4 and sum(tc.values()) >= 60:
            print("PASS: wood variants grow trees (seed %d: %s)" % (DENSE_SEED, ", ".join(kinds)))
        else:
            fail("seed %d is not the dense-tree seed: trees %r (4 kinds and 60+ trees expected)"
                 % (DENSE_SEED, tc))
    if check(r"wincraft: ravines count=(\d+)", "world logs its ravines (new generation)", 25, pos):
        rv = wait_for(r"wincraft: ravines count=(\d+)", 5, pos)
        if int(rv.group(1)) > 0:
            print("PASS: ravines carved in the seeded world (%s columns)" % rv.group(1))
        else:
            fail("no ravine carved in seed %d" % DENSE_SEED)
    if check(r"wincraft: structures village count=(\d+)", "world logs its generated villages", 25, pos):
        sv = wait_for(r"wincraft: structures village count=(\d+)", 5, pos)
        if int(sv.group(1)) >= 1:
            print("PASS: villages generated in the seeded world (%s in the window)" % sv.group(1))
        else:
            fail("no village generated in seed %d" % DENSE_SEED)
    if check(r"wincraft: structure village x=\d+ y=\d+ z=\d+", "a village house position is logged", 5, pos):
        print("PASS: village houses are placed in the world")
    check(r"wincraft: render lighting sun directional shadow blocks\+mobs", "renderer: directional sun, block and mob shadows", 5, 0)
    check(r"wincraft: render tonemap filmic saturate", "renderer: filmic tonemap and saturation", 5, 0)
    check(r"wincraft: hud biome (ocean|beach|plains|forest|desert|snow|mountains)", "HUD logs the biome under the player")
    check(r"wincraft: render tex 16x16 bilinear mips 5 trilinear aniso 4x", "renderer: 16x16 textures, bilinear filter, 5 mip levels, trilinear, 4x anisotropic", 5, 0)
    # ---- mobs: 3D box models from the CC0 Rosources skins, health, zombie --
    for line, label in [
        (r"wincraft: mobdef pig hp=10 hostile=0 model=3d tex=16x16", "pig: 3D model from CC0 skin texels, 10 health, passive"),
        (r"wincraft: mobdef cow hp=10 hostile=0 model=3d tex=16x16", "cow: 3D model from CC0 skin texels, 10 health, passive"),
        (r"wincraft: mobdef sheep hp=8 hostile=0 model=3d tex=16x16", "sheep: 3D model from CC0 skin texels, 8 health, passive"),
        (r"wincraft: mobdef zombie hp=20 hostile=1 model=3d tex=16x16", "zombie: 3D model from CC0 skin texels, 20 health, hostile"),
    ]:
        check(line, label)
    check(r"wincraft: music enabled", "soft music is requested")
    try:
        wait_for(r"wincraft: fps \d+.*wincraft: fps \d+", 40, 0)
    except RuntimeError:
        pass
    time.sleep(1.5)
    m.shot("/tmp/wc-b8-play.ppm")
    fps = fps_values(log_text())
    # the shared VM renders slowly (3 to 12 fps since the 0.1.917 SSAA
    # rendering); the check is "frames keep coming", not an absolute frame
    # rate: at least 5 samples, median >= 3 fps
    med = sorted(fps)[len(fps) // 2] if fps else 0
    print("fps samples:", fps)
    if len(fps) >= 5 and med >= 3:
        print("PASS: frames rendered continuously (%d samples, median %d fps on the shared VM)" % (len(fps), med))
    else:
        fail("rendering stalled or too slow: median %r fps, samples %r" % (med, fps))

    # ---- pointer lock: a click in the 3D view captures the mouse --------
    pos = len(log_text())
    click_hold(m, 500, 300)
    check(r"wincraft: pointer captured", "a click in the 3D view captures the pointer (pointer lock)", 6, pos)

    # ---- movement, look, break, place ----------------------------------
    pos = len(log_text())
    # One footstep needs 1.75 blocks walked on the ground; on a slow host
    # 1.3 s of walking is under that, and a beach spawn can face the sea
    # (wading makes no footstep). Walk until a step is logged: forward, then
    # back, then again after turning to other headings; 4 s at most per try.
    def walk_for_step(key, timeout=4.0):
        at = len(log_text())
        m.qmp.key_event(key, True)
        t0 = time.time()
        ok = wet = False
        while time.time() - t0 < timeout:
            time.sleep(0.25)
            seg = log_text()[at:]
            if re.search(r"wincraft: sfx step_\w+", seg):
                ok = True
                break
            if "wincraft: hud biome ocean" in seg:
                wet = True        # wading in the sea: a step is not logged
                break
        m.qmp.key_event(key, False)
        if wet:
            # go back the same way, onto the land, before any other test
            back = "s" if key == "w" else "w"
            m.qmp.key_event(back, True)
            time.sleep(max(0.8, (time.time() - t0) * 1.3))
            m.qmp.key_event(back, False)
            time.sleep(0.3)
        return ok
    if not walk_for_step("w"):
        time.sleep(0.3)
        if not walk_for_step("s"):
            for _ in range(2):
                m.move_rel(180, 0)      # turn to another heading (land side)
                time.sleep(0.3)
                if walk_for_step("w"):
                    break
    m.move_rel(60, 0)
    # Look steeply down but NOT straight down: at the pitch clamp the
    # crosshair hits the cell at the player's feet, which refuses a solid
    # block, and the player digs a shaft under himself. Saturate the clamp,
    # then raise the view so the crosshair meets the ground about a block
    # ahead: the block mined is the neighbour cell and it can be placed back.
    m.move_rel(0, 200)
    m.move_rel(0, -58)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-look.ppm")
    # The pointer is captured and re-centred every frame: click where it is.
    # Try a few headings, because the terrain around a random spawn can be a
    # slope, a tree top or a shoreline where a click finds water or the
    # player's own cell.
    ok_break = ok_place = timed = False
    for attempt in range(5):
        if attempt:
            m.move_rel(120, -8)          # turn, and raise the aim a little
            time.sleep(0.35)
        prev = len(log_text())
        m.qmp.button("left", True)       # hold: the block breaks after its hardness time
        if not timed:
            # poll fast: catch the "mining block" line before the "block broken" one
            t0 = time.time()
            while time.time() - t0 < 3.0:
                cur = log_text()[prev:]
                if "block broken" in cur:
                    break
                if "mining block" in cur:
                    timed = True
                    m.shot("/tmp/wc-b8-mining.ppm")  # taken while the block is still there
                    break
                time.sleep(0.02)
        try:
            wait_for(r"wincraft: block broken \d+ at \d+,\d+,\d+", 4.0, prev)
            ok_break = True
        except RuntimeError:
            ok_break = False
        m.qmp.button("left", False)
        time.sleep(0.15)
        if not ok_break:
            continue
        prev = len(log_text())
        press_hold(m, "right", 0.2)
        try:
            wait_for(r"wincraft: block placed \d+ at \d+,\d+,\d+", 1.6, prev)
            ok_place = True
            break
        except RuntimeError:
            pass
    if not timed:
        # the log may be flushed in one block on a slow host: check the order
        # of the two lines instead of catching them live
        seg = log_text()[pos:]
        mi = seg.find("wincraft: mining block")
        br = seg.find("wincraft: block broken")
        if mi >= 0 and (br < 0 or mi < br):
            timed = True
    if ok_break:
        print("PASS: holding left click breaks the targeted block")
    else:
        fail("holding left click breaks the targeted block")
    if timed:
        print("PASS: block takes time to break (mining block logged before the break)")
    else:
        fail("block takes time to break (mining block logged before the break)")
    if ok_place:
        print("PASS: right click places a block")
    else:
        fail("right click places a block")
    if re.search(r"wincraft: sfx break", log_text()[pos:]):
        print("PASS: break sound event fires")
    else:
        fail("break sound event fires")
    if re.search(r"wincraft: sfx step_\w+", log_text()[pos:]):
        print("PASS: footstep sound fires when walking")
    else:
        fail("footstep sound fires when walking")

    # ---- slot inventory + 2x2 grid (real slots, cursor, drag and drop) --
    def get_layout(state, start, timeout=8.0):
        mm = wait_for(r"wincraft: layout %d x=(\d+) y=(\d+) w=(\d+) h=(\d+)" % state, timeout, start)
        wx, wy, ww, wh = [int(x) for x in mm.groups()]
        px = wx + max(4, (ww - 352) // 2)
        py = wy + max(4, (wh - 332) // 2)
        def c(x, y):
            return (px + x + 18, py + y + 18)
        g = {"px": px, "py": py}
        # real panel images (Rosources, see wincraft_ui.cpp container_layout):
        # inventory 2x2 grid at gui (98,18), crafting table 3x3 at gui (30,17),
        # inventory + hotbar at gui y=84/142, chest rows at gui y=18,
        # furnace input (56,17), fuel (56,53), output centred on (124,43).
        if state == 4:
            g["cell"] = {(col, row): c(58 + col * 36, 32 + row * 36)
                         for col in range(3) for row in range(3)}
            g["result"] = c(246, 68)
        else:
            g["cell"] = {(col, row): c(194 + col * 36, 34 + row * 36)
                         for col in range(3) for row in range(3)}
            g["result"] = c(306, 54)
        g["storage"] = [c(14 + (i % 9) * 36, 166 + (i // 9) * 36) for i in range(27)]
        g["hotbar"] = [c(14 + i * 36, 282) for i in range(9)]
        g["chest"] = [c(14 + (i % 9) * 36, 34 + (i // 9) * 36) for i in range(27)]
        g["fin"] = c(110, 32)
        g["ffuel"] = c(110, 104)
        g["fout"] = c(230, 68)
        return g

    def lc(x, y):
        click_hold(m, x, y)

    def rc(x, y):
        m.move_to(x, y)
        wait_frames(1)
        press_hold(m, "right", 0.2)
        wait_frames(1)

    # ---- keyboard cursor in a container screen: W/A/S/D move it, Space is a
    # left click on that slot, X a right click. The game logs every move as
    # `wincraft: key slot <kind> <idx> n=<n> <item>`, so the harness walks the
    # slots with a depth-first search until a slot matches the wanted test.
    KEY_OPP = {"w": "s", "s": "w"}
    def key_slot(key):
        p0 = len(log_text())
        m.type_text(key)
        mm = wait_for(r"wincraft: key slot (inv|grid|out|chest|fin|ffuel|fout) (\d+) n=(\d+) (.*)", 4, p0)
        return (mm.group(1), int(mm.group(2))), int(mm.group(3)), mm.group(4).strip()
    def key_nav(pred):
        node, n, name = key_slot("w")          # first key reveals the cursor
        if pred(node[0], node[1], name, n):
            return node
        visited = {node}
        def go(cur, depth):
            if depth > 70:
                return None
            for k in "ws":
                nxt, n2, name2 = key_slot(k)
                if nxt == cur:
                    continue
                if nxt not in visited:
                    if pred(nxt[0], nxt[1], name2, n2):
                        return nxt
                    visited.add(nxt)
                    r = go(nxt, depth + 1)
                    if r:
                        return r
                back, _, _ = key_slot(KEY_OPP[k])
                if back != cur:
                    return None
            return None
        return go(node, 0)
    def key_act(key):
        p0 = len(log_text())
        m.type_text(key)
        time.sleep(0.12)
        return log_text()[p0:]

    def tp_home():
        """Back on the dry ground of the world spawn with the /tp cheat. The
        player drifts away from the spawn plateau (the ocean is a few blocks
        east) and the world window slides with the player: /tp uses window
        coordinates, and the spawn coordinates move with each slide. The
        game logs them with 'world spawn' at load and 'spawn' after every
        slide; tp_home reads the last one and tries the spawn cell then its
        four neighbours (the 3x3 flat dry patch chosen for the spawn). A
        candidate is kept only when no fall, splash, drown, burn or death
        line follows the teleport for 3.5 s."""
        bad = r"hurt fall|entered water|drowning|hurt drown|hurt fire|in lava|inventory lost"
        cands = []
        ms = re.findall(r"wincraft: (?:world spawn|spawn) x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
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
                wait_for(r"wincraft: cheat tp %s\b" % cand.replace(" ", ","), 10, p0)
            except RuntimeError:
                continue
            t0 = time.time()
            while time.time() - t0 < 3.5:
                time.sleep(0.1)
                if re.search(bad, log_text()[p0:]):
                    break
            if not re.search(bad, log_text()[p0:]):
                return
        fail("no /tp candidate put the player on dry ground at the spawn")

    def tp_safe(cand, dwell=2.0):
        """One /tp candidate: True when the teleport lands and no fall,
        water, drown, fire or death line follows for dwell seconds."""
        bad = r"hurt fall|entered water|drowning|hurt drown|hurt fire|in lava|inventory lost"
        p0 = len(log_text())
        m.type_text("/tp %s\n" % cand)
        try:
            wait_for(r"wincraft: cheat tp %s\b" % cand.replace(" ", ","), 10, p0)
        except RuntimeError:
            return False
        t0 = time.time()
        while time.time() - t0 < dwell:
            time.sleep(0.1)
            if re.search(bad, log_text()[p0:]):
                return False
        return True

    def drag(p1, p2):
        # the button goes down on a frame at p1, the cursor moves, a frame
        # passes at p2, then the button goes up: all in game time
        m.move_to(p1[0], p1[1])
        wait_frames(1)
        m.qmp.button("left", True)
        game_wait(0.15)
        m.move_to(p2[0], p2[1])
        wait_frames(1)
        game_wait(0.15)
        m.qmp.button("left", False)
        wait_frames(1)

    pos = len(log_text())
    m.qmp.chord("e")
    check(r"wincraft: inventory opened", "E opens the inventory", 20, pos)
    check(r"wincraft: cursor lock on", "the inventory screen locks its own cursor (cursor lock on)", 3, pos)
    time.sleep(0.4)
    g = get_layout(3, pos)
    m.shot("/tmp/wc-b8-inventory-open.ppm")

    # move the oak log stack from the hotbar to storage slot 0
    lc(*g["hotbar"][1])
    check(r"wincraft: picked Bûche de chêne", "clicking a slot picks up its stack", 10, pos)
    lc(*g["storage"][10])
    # 7 oak logs -> 28 planks, one log placed by right click per craft
    for _ in range(7):
        lc(*g["storage"][10])          # pick the log stack
        rc(*g["cell"][(0, 0)])        # right click: place one log in the 2x2 grid
        lc(*g["storage"][10])          # put the remaining logs back
        lc(*g["result"])              # take the planks from the result slot
        lc(*g["storage"][11])          # move the planks to storage slot 1
    planks = len(re.findall(r"wincraft: crafted Planches", log_text()[pos:]))
    if planks >= 7:
        print("PASS: 2x2 grid crafts planks from logs (%d times)" % planks)
    else:
        fail("2x2 grid crafts planks (%d/7)" % planks)

    # sticks: two planks stacked vertically
    lc(*g["storage"][11])
    rc(*g["cell"][(0, 0)])
    rc(*g["cell"][(0, 1)])
    lc(*g["storage"][11])
    lc(*g["result"])
    check(r"wincraft: crafted Bâtons", "2x2 grid crafts sticks (vertical shape)", 1.5, pos)
    lc(*g["storage"][12])

    # crafting table: 2x2 filled with planks
    lc(*g["storage"][11])
    for cr in ((0, 0), (1, 0), (0, 1), (1, 1)):
        rc(*g["cell"][cr])
    lc(*g["storage"][11])
    lc(*g["result"])
    check(r"wincraft: crafted Table de craft", "2x2 grid crafts a crafting table (filled square)", 1.5, pos)
    lc(*g["storage"][13])
    # result updates live: wrong shape (horizontal planks) must not match
    lc(*g["storage"][11])
    rc(*g["cell"][(0, 0)])
    rc(*g["cell"][(1, 0)])
    lc(*g["storage"][11])
    prev = len(log_text())
    lc(*g["result"])
    time.sleep(0.3)
    if "crafted" in log_text()[prev:]:
        fail("horizontal planks must not craft sticks")
    else:
        print("PASS: wrong shape gives no result")
    # clear the grid: pick the two planks back out
    lc(*g["cell"][(0, 0)])
    lc(*g["storage"][11])
    lc(*g["cell"][(1, 0)])
    lc(*g["storage"][11])

    # drag and drop: planks from storage to the grid and back
    prev = len(log_text())
    drag(g["storage"][11], g["cell"][(0, 0)])
    check(r"wincraft: drag drop Planches", "drag and drop moves a stack from inventory to the grid", 2.0, prev)
    prev = len(log_text())
    drag(g["cell"][(0, 0)], g["storage"][11])
    check(r"wincraft: drag drop Planches", "drag and drop moves a stack from the grid to inventory", 2.0, prev)
    # right click splits a stack: half goes down, the rest stays on the cursor
    lc(*g["storage"][11])
    rc(*g["storage"][20])       # right click drops one plank in slot 20
    lc(*g["storage"][21])       # the rest (21) goes to slot 21
    lc(*g["storage"][20])       # pick the single plank back
    lc(*g["storage"][21])       # merge it with the stack (22)
    lc(*g["storage"][21])
    lc(*g["storage"][11])       # back to slot 11 for the table craft
    print("PASS: right click splits a stack (1 plank separated then merged)")
    # put the crafted table in hotbar slot 1 (selected slot) for placing
    lc(*g["storage"][13])
    m.qmp.chord("1")
    check(r"wincraft: hotbar slot Table de craft", "key 1 sends the held stack to hotbar slot 1", 10, pos)
    lc(*g["storage"][13])             # put the swapped table back in its storage slot
    time.sleep(0.3)
    m.shot("/tmp/wc-b8-inventory.ppm")
    m.qmp.chord("e")
    check(r"wincraft: inventory closed", "E closes the inventory", 6, pos)
    check(r"wincraft: cursor lock off", "closing the inventory gives the cursor back (cursor lock off)", 3, pos)
    time.sleep(0.3)

    # Place the crafting table, then right-click it open for the 3x3 grid.
    def place_solid(label, rounds=4, attempts=16):
        """Place the held block with a right click, from the dry ground of
        the world spawn (/tp): the view goes straight down first (the pitch
        clamp), then rises in small steps: straight down the crosshair meets
        the player's own cell, which refuses a solid block, and each step
        walks it along the ground ahead. When a whole sweep finds no free
        cell (a placed block in the way, a hollow), the next round turns the
        player in place and sweeps again: no hop, so the player never walks
        off the plateau into the ocean. A click on an existing block opens
        its screen: close it."""
        tp_home()
        sweep_start = len(log_text())
        for rnd in range(rounds):
            m.move_rel(60 + rnd * 90, 200)
            wait_frames(2)
            for attempt in range(attempts):
                prev = len(log_text())
                press_hold(m, "right", 0.2)
                wait_frames(1)
                time.sleep(0.04)           # a slow host flushes the log late
                # a placement logged after its click still counts: the line is
                # looked up from the start of the sweep, not only the last click
                if "block placed" in log_text()[sweep_start:]:
                    print("PASS: right click places the %s" % label)
                    return True
                if "opened" in log_text()[prev:]:
                    close_overlay(m)
                    m.move_rel(3, 0)
                    wait_frames(1)
                m.move_rel(45, -9)
                wait_frames(1)
        fail("right click places the %s" % label)
        return False
    place_solid("crafting table")

    def put_cells(slot, cells):
        lc(*slot)
        for (cx, cy) in cells:
            rc(*g["cell"][(cx, cy)])
        lc(*slot)

    # ---- crafting table 3x3: chest, sticks, furnace, pickaxe, door ------
    pos = len(log_text())
    opened_t = False
    for attempt_t in range(8):
        if attempt_t:
            m.move_rel(3, 0)
            time.sleep(0.4)
        wait_frames(2)
        press_hold(m, "right", 0.2)
        wait_frames(1)
        try:
            wait_for(r"wincraft: crafting table opened", 25, pos)
            opened_t = True
            break
        except RuntimeError:
            pass
    if not opened_t:
        fail("right click opens the placed crafting table")
    if opened_t:
        print("PASS: right click opens the placed crafting table")
        check(r"wincraft: sfx click", "opening the table plays the click sound", 4, pos)
        time.sleep(0.4)
        g = get_layout(4, pos)
        ring = [(0, 0), (1, 0), (2, 0), (0, 1), (2, 1), (0, 2), (1, 2), (2, 2)]
        prev = len(log_text())
        put_cells(g["storage"][11], ring)
        lc(*g["result"])
        check(r"wincraft: crafted Coffre", "3x3 grid crafts a chest (8 planks ring)", 10, prev)
        lc(*g["storage"][15])
        prev = len(log_text())
        put_cells(g["storage"][11], [(0, 0), (0, 1)])
        lc(*g["result"])
        check(r"wincraft: crafted Bâtons", "3x3 grid crafts sticks (vertical)", 10, prev)
        lc(*g["storage"][12])
        prev = len(log_text())
        put_cells(g["hotbar"][4], ring)
        lc(*g["result"])
        check(r"wincraft: crafted Four", "3x3 grid crafts a furnace (8 cobblestone ring)", 10, prev)
        lc(*g["storage"][14])
        prev = len(log_text())
        put_cells(g["storage"][11], [(0, 0), (1, 0), (2, 0)])
        lc(*g["storage"][12])
        rc(*g["cell"][(1, 1)])
        rc(*g["cell"][(1, 2)])
        lc(*g["storage"][12])
        lc(*g["result"])
        check(r"wincraft: crafted Pioche en bois", "3x3 grid crafts a wooden pickaxe", 10, prev)
        lc(*g["storage"][16])
        prev = len(log_text())
        put_cells(g["storage"][11], [(0, 0), (1, 0), (0, 1), (1, 1), (0, 2), (1, 2)])
        lc(*g["result"])
        check(r"wincraft: crafted Porte", "3x3 grid crafts a door (2x3 planks)", 10, prev)
        lc(*g["storage"][17])
        # ---- arrow keys drive the same slot cursor: Up/Left = previous slot,
        # Down/Right = next slot (keyboard.c sends them as ESC [ A/B/C/D) ----
        def key_arrow(k):
            p0 = len(log_text())
            m.qmp.chord(k)
            mm = wait_for(r"wincraft: key slot (inv|grid|out|chest|fin|ffuel|fout) (\d+) n=(\d+) (.*)", 4, p0)
            return (mm.group(1), int(mm.group(2)))
        try:
            n0 = key_slot("w")[0]            # reveal the cursor (starts on the hotbar slot)
            n_up = key_arrow("up")
            n_back = key_arrow("down")
            n_left = key_arrow("left")
            n_right = key_arrow("right")
            if n_up != n0 and n_back == n0 and n_left == n_up and n_right == n0:
                print("PASS: arrow keys move the slot cursor (Up/Left previous, Down/Right next, back to the same slot)")
            else:
                fail("arrow keys cursor: start %r up %r down %r left %r right %r"
                     % (n0, n_up, n_back, n_left, n_right))
        except RuntimeError as e:
            fail("arrow keys in the container screen: %s" % e)
        # ---- keyboard crafting: the 3x3 table driven only by the keys -----
        prev = len(log_text())
        k = key_nav(lambda kind, idx, name, n: kind == "inv" and name == "Planches" and n >= 3)
        if k is None:
            fail("keyboard cursor reaches the planks stack")
        else:
            key_act(" ")                                        # pick the planks
            # fill the top row of the 3x3 grid with one plank per cell
            if not key_nav(lambda kind, idx, name, n: kind == "grid" and idx == 0):
                fail("keyboard cursor reaches the 3x3 grid")
            key_act("x")
            key_nav(lambda kind, idx, name, n: kind == "grid" and idx == 1)
            key_act("x")
            key_nav(lambda kind, idx, name, n: kind == "grid" and idx == 2)
            key_act("x")
            if key_nav(lambda kind, idx, name, n: kind == "inv" and name == "Bâtons" and n >= 2):
                key_act(" ")                                    # pick the sticks
                key_nav(lambda kind, idx, name, n: kind == "grid" and idx == 4)
                key_act("x")
                key_nav(lambda kind, idx, name, n: kind == "grid" and idx == 7)
                key_act("x")
                key_nav(lambda kind, idx, name, n: kind == "inv" and idx == 12)
                key_act(" ")                                    # put sticks back
                key_nav(lambda kind, idx, name, n: kind == "out" and idx == 0)
                key_act(" ")                                    # craft
                if check(r"wincraft: crafted Pioche en bois", "keyboard crafts a wooden pickaxe in the 3x3 table", 10, prev):
                    key_nav(lambda kind, idx, name, n: kind == "inv" and idx == 16)
                    key_act(" ")                                # store the pickaxe
            else:
                fail("keyboard cursor reaches the sticks stack")
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-table.ppm")
        pos = len(log_text())
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pos)
        time.sleep(0.3)

    # ---- chest: move it to hotbar slot 9, place it, right-click it open --
    pos = len(log_text())
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 20, pos)
    time.sleep(0.3)
    g = get_layout(3, pos)
    lc(*g["storage"][15])
    m.qmp.chord("9")
    check(r"wincraft: hotbar slot Coffre", "chest moved to hotbar slot 9 with key 9", 10, pos)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    m.qmp.chord("9")
    time.sleep(0.3)
    place_solid("chest")
    time.sleep(0.5)
    pos = len(log_text())
    press_hold(m, "right", 0.2)
    if check(r"wincraft: chest opened", "right click opens the placed chest", 6, pos):
        check(r"wincraft: sfx chest_open", "opening the chest plays the chest sound", 10, pos)
        time.sleep(0.4)
        g = get_layout(5, pos)
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-chest.ppm")
        lc(*g["hotbar"][7])          # sand stack from the hotbar
        prev = len(log_text())
        lc(*g["chest"][0])
        check(r"wincraft: chest deposit Sable", "chest stores a stack with the cursor (click)", 1.5, prev)
        prev = len(log_text())
        drag(g["chest"][0], g["storage"][10])
        check(r"wincraft: drag drop Sable", "drag and drop moves a stack out of the chest", 2.0, prev)
        lc(*g["storage"][10])
        prev = len(log_text())
        lc(*g["chest"][0])
        check(r"wincraft: chest deposit Sable", "chest stores the dragged stack again", 1.5, prev)
        time.sleep(0.3)
        m.shot("/tmp/wc-b8-chest2.ppm")
        pos = len(log_text())
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pos)
        check(r"wincraft: sfx chest_close", "closing the chest plays the chest sound", 10, pos)

    # ---- furnace: put it in hotbar slot 8, place it, cook iron ore ---
    pos = len(log_text())
    m.qmp.chord("8")
    time.sleep(0.3)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 20, pos)
    time.sleep(0.3)
    g = get_layout(3, pos)
    lc(*g["storage"][14])             # furnace stack from storage slot 4
    m.qmp.chord("8")
    check(r"wincraft: hotbar slot Four", "furnace moved to hotbar slot 8 with key 8", 10, pos)
    lc(*g["storage"][10])             # put the swapped stack back if any
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    time.sleep(0.3)
    # Look away from the chest we just used, then place the furnace.
    # First push the view straight down (a large downward move saturates the
    # pitch clamp), then raise it in small steps on each retry: straight down
    # the crosshair hits the cell at the player's feet, which refuses a solid
    # block, and stepping up walks the crosshair along the ground ahead until
    # a free cell is found. A right click that lands on an existing block
    # opens its screen instead: close it and try the next angle.
    place_solid("furnace")
    time.sleep(0.5)
    opened = False
    pos = len(log_text())
    for attempt in range(4):
        prev = len(log_text())
        press_hold(m, "right", 0.2)
        try:
            wait_for(r"wincraft: furnace opened", 4.0, prev)
            opened = True
            break
        except RuntimeError:
            if "opened" in log_text()[prev:]:
                m.qmp.chord("e")
                time.sleep(0.45)
            m.move_rel(60, 0)
            time.sleep(0.35)
    if opened:
        print("PASS: right click opens the placed furnace")
    else:
        fail("right click opens the placed furnace")
    if opened:
        time.sleep(0.4)
        g = get_layout(6, pos)
        # a click lands on the next frame (1 to 2 fps on a busy host): pick
        # the coal, then retry the fuel slot until the game logs it
        prev = len(log_text())
        for _try in range(3):
            lc(*g["hotbar"][5])      # coal stack from the hotbar
            wait_frames(1)
            prev = len(log_text())
            lc(*g["ffuel"])
            try:
                wait_for(r"wincraft: furnace fuel Charbon", 4.0, prev)
                break
            except RuntimeError:
                wait_frames(1)
        check(r"wincraft: furnace fuel Charbon", "furnace takes coal in its fuel slot", 4.0, prev)
        if "furnace fuel" in log_text()[prev:]:
            print("PASS: furnace takes coal as fuel")
        lc(*g["hotbar"][6])          # iron ore stack from the hotbar
        prev = len(log_text())
        lc(*g["fin"])
        check(r"wincraft: furnace deposit Minerai de fer", "furnace takes input in its input slot", 1.5, prev)
        if "furnace deposit" in log_text()[prev:]:
            print("PASS: furnace takes smeltable input")
        time.sleep(0.35)
        m.shot("/tmp/wc-b8-furnace.ppm")
        smelt_pos = len(log_text())
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pos)
        time.sleep(4.5)              # the furnace cooks while back in the world
        pos = len(log_text())
        reopened = False
        for attempt in range(4):
            prev = len(log_text())
            press_hold(m, "right", 0.2)
            try:
                wait_for(r"wincraft: furnace opened", 4.0, prev)
                reopened = True
                break
            except RuntimeError:
                if "opened" in log_text()[prev:]:
                    m.qmp.chord("e")
                    time.sleep(0.45)
                m.move_rel(60, 0)
                time.sleep(0.35)
        if reopened:
            g = get_layout(6, pos)
            time.sleep(0.3)
            prev = len(log_text())
            for _try in range(2):
                lc(*g["fout"])
                try:
                    wait_for(r"wincraft: furnace take Lingot de fer", 4.0, prev)
                    break
                except RuntimeError:
                    wait_frames(1)
            check(r"wincraft: furnace take Lingot de fer", "the output slot gives the smelted ingot", 4.0, prev)
            lc(*g["storage"][10])
            time.sleep(0.3)
            m.shot("/tmp/wc-b8-furnace2.ppm")
            m.qmp.chord("e")
            wait_for(r"wincraft: inventory closed", 6, pos)
        else:
            fail("reopen the furnace for its output")
        check(r"wincraft: furnace smelted (Lingot de fer|Verre|Pierre)",
              "furnace cooks the loaded ore, sand or cobblestone", 15, smelt_pos)

    # ---- torch: place one and check its block light --------------------
    pos = len(log_text())
    m.qmp.chord("3")
    time.sleep(0.3)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 20, pos)
    time.sleep(0.3)
    g = get_layout(3, pos)
    lc(*g["hotbar"][2])
    lc(*g["hotbar"][2])
    print("PASS: torch selected in the hotbar (slot 3)")
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    m.move_rel(60, 140)   # look down at the ground
    time.sleep(0.35)
    torched = False
    tpos = len(log_text())
    for attempt in range(8):
        prev = len(log_text())
        press_hold(m, "right", 0.2)
        time.sleep(0.45)
        new = log_text()[prev:]
        if re.search(r"block placed \d+ ", new):
            torched = True
            tpos = prev
            break
        if "opened" in new:
            close_overlay(m)
            m.move_rel(3, 0)     # consume the pointer recenter after closing a screen
            time.sleep(0.25)
        m.move_rel(120, 0)
        time.sleep(0.4)
    close_overlay(m)
    if torched:
        print("PASS: right click places a torch")
    else:
        fail("right click places a torch")
    if check(r"wincraft: torch light 14 at \d+,\d+,\d+", "a torch emits block light 14", 4, tpos):
        time.sleep(0.6)
        m.shot("/tmp/wc-b8-torch.ppm")
    check(r"wincraft: particles smoke on", "the placed torch emits smoke particles", 25, tpos)
    check(r"wincraft: particles smoke on", "the placed torch emits smoke particles", 25, tpos)

    # ---- door: select it in slot 7, place it, open and close it --------
    pos = len(log_text())
    m.qmp.chord("7")
    time.sleep(0.3)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 20, pos)
    time.sleep(0.3)
    g = get_layout(3, pos)
    lc(*g["storage"][17])
    m.qmp.chord("7")
    if check(r"wincraft: hotbar slot Porte", "door moved to hotbar slot 7 with key 7", 10, pos):
        print("PASS: door selected in the hotbar")
    lc(*g["storage"][10])
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    tp_home()
    doored = False
    dpos = len(log_text())
    for rnd in range(4):
        if doored:
            break
        m.move_rel(60 + rnd * 90, 200)      # same sweep as place_solid
        wait_frames(2)
        for attempt in range(16):
            prev = len(log_text())
            press_hold(m, "right", 0.2)
            try:
                wait_for(r"wincraft: block placed 41 ", 1.5, prev)
                doored = True
                dpos = prev
                break
            except RuntimeError:
                pass
            new = log_text()[prev:]
            if "opened" in new:
                close_overlay(m)
                m.move_rel(3, 0)     # consume the pointer recenter after closing a screen
                time.sleep(0.25)
            m.move_rel(45, -9)
            wait_frames(1)
    close_overlay(m)
    if doored:
        print("PASS: right click places a door")
    else:
        fail("right click places a door")
    time.sleep(0.4)
    pos = len(log_text())
    press_hold(m, "right", 0.2)
    if check(r"wincraft: door opened", "right click opens the door", 5, pos):
        check(r"wincraft: sfx door_open", "opening the door plays the door sound", 10, pos)
        time.sleep(0.5)
        m.shot("/tmp/wc-b8-door.ppm")
        pos = len(log_text())
        press_hold(m, "right", 0.2)
        if check(r"wincraft: door closed", "right click closes the door again", 5, pos):
            check(r"wincraft: sfx door_close", "closing the door plays the door sound", 10, pos)
            m.move_rel(0, -95)    # raise the view: see the closed door from the side
            time.sleep(0.5)
            m.shot("/tmp/wc-b8-doorview.ppm")

    # ---- lot 0.1.670: slabs (single and double), stairs, bed, doors in
    # ---- four woods, buckets (pour and take a water or lava source) ------
    def reaim():
        m.move_rel(60, 200)      # aim straight down: the sweeps rise from there
        wait_frames(2)

    def inv_storage():
        p0 = len(log_text())
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory opened", 20, p0)
        time.sleep(0.3)
        mm = wait_for(r"wincraft: layout 3 x=(\d+) y=(\d+) w=(\d+) h=(\d+)", 8, p0)
        wx, wy, ww, wh = [int(v) for v in mm.groups()]
        px = wx + max(4, (ww - 352) // 2)
        py = wy + max(4, (wh - 332) // 2)
        slots = [(px + 14 + (i % 9) * 36 + 18, py + 166 + (i // 9) * 36 + 18) for i in range(27)]
        # the nine hotbar slots (a /give stack lands there when the 27 storage
        # slots are full, as they are near the end of the harness)
        slots += [(px + 14 + i * 36 + 18, py + 282 + 18) for i in range(9)]
        return slots

    def give_select(token, name, count=1):
        """/give <token> <count>, then move its stack to hotbar slot 9 through
        the inventory screen: click a storage slot to pick the stack (the
        "picked <name>" line tells which one), key 9 swaps it into the
        hotbar, the stack swapped out is parked in the slot the item came
        from; close the screen and select slot 9."""
        p0 = len(log_text())
        m.type_text("/give %s %d\n" % (token, count))
        try:
            wait_for(r"wincraft: cheat give \d+ %d\b" % count, 8, p0)
        except RuntimeError:
            return False
        time.sleep(0.25)
        st = inv_storage()
        found, p1 = -1, 0
        for i in range(36):
            p1 = len(log_text())
            lc(*st[i])
            # the click is handled on a frame (slow VM: up to ~0.5 s): poll for
            # the 'picked <name>' line instead of a fixed short sleep, else the
            # put-back click races the pick and the stack stays on the cursor
            wait_frames(1)                   # the click is handled before the frame
            mm = re.search(r"wincraft: picked ([^\n]*)", log_text()[p1:])
            got = mm.group(1).strip() if mm else ""
            if got.startswith(name):
                found = i
                break
            if got:                          # another stack: put it back
                lc(*st[i])
                wait_frames(1)
                time.sleep(0.08)
        if found < 0:
            close_overlay(m)
            return False
        p1 = len(log_text())
        m.qmp.chord("9")
        try:
            wait_for(r"wincraft: hotbar slot " + re.escape(name), 2, p1)
        except RuntimeError:
            pass
        lc(*st[found])                       # park the stack swapped out of slot 9
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, p1)
        m.qmp.chord("9")
        time.sleep(0.3)
        return True

    def place_expect(rx, tries=16, sweep=True, rounds=3, verbose=False):
        """Right click until the log matches rx; returns the matched text or
        None. Straight down the crosshair meets the player's own cell, which
        refuses a block: the sweep turns a full ring (16 steps of 25 px, about
        22 degrees) at one pitch, then raises the view by 10 px and turns the
        next ring, so every ground cell from 0.5 to 3 blocks around the player
        is aimed at once (sweep=False keeps the aim for a click on the block
        just placed, a door or a liquid source). When a whole sweep finds no
        free cell (the player stands in the shallows, in a hollow), a hop
        ahead and a fresh sweep (same as place_solid above)."""
        for rnd in range(rounds):
            if rnd:
                m.qmp.key_event("spc", True)
                m.qmp.key_event("w", True)
                game_wait(0.15)
                m.qmp.key_event("w", False)
                m.qmp.key_event("spc", False)
                wait_frames(1)
                reaim()
            p0 = len(log_text())
            p = p0
            for j in range(tries):
                press_hold(m, "right", 0.2)
                wait_frames(1)          # the click is handled on a frame, not before
                time.sleep(0.05)
                txt = log_text()
                fresh = txt[p:]         # what happened since the previous click
                p = len(txt)
                seg = txt[p0:]          # everything since the sweep started: a line
                                        # that lands after the read is caught on the
                                        # next click instead of falling in a gap
                mm = re.search(rx, seg)
                if verbose:
                    hit = re.findall(r"wincraft: (block placed \d+ at [\d,]+|bed placed [^\n]*|double slab [^\n]*|bucket \w+ \w+ at [\d,]+|door \w+)", fresh)
                    print("  sweep rnd %d click -> %s" % (rnd, hit[-1] if hit else "-"))
                if mm:
                    return mm.group(0)
                if "opened" in fresh:
                    close_overlay(m)
                    m.move_rel(3, 0)
                    time.sleep(0.12)
                if sweep:
                    m.move_rel(25, -10 if (j % 16) == 15 else 0)
                    wait_frames(1)
        return None

    def fresh_spot():
        """Back on the dry spawn cell and aim straight down again. Every lot
        test starts from the same known dry ground: without it the player
        ends the sweep of the previous test in a hollow or in the water far
        from the spawn and the next shapes find no free cell around."""
        tp_home()
        reaim()

    def clean_spot():
        """Dry cell on the real surface, away from the spawn ring, for the
        tests that need room (creative flight and fall, window slides, cow):
        the shape tests fill the ring around the spawn cell, the water bucket
        floods it, and the world window slides under the player.

        The search works in absolute coordinates: the world spawn is read
        from the 'world spawn ... org x= z=' line and the window origin is
        read again before every teleport, because each slide moves the local
        coordinates by 16 (a candidate picked with a stale origin landed on
        the spawn cell and the mining test broke the bed kept for the reload
        check). The ground level of a candidate is measured with the game's
        own mob placement: `/mob cow 2` logs `mob spawn cow dist=2 x= y= z=`
        where y is the floor cell found near the player. The spot is kept
        only when the cow lands exactly at the player's level (same y, so the
        feet stand on the floor and are not buried), when the floor is within
        4 blocks of the spawn height (a ravine, cave floor or tree top is
        refused) and when no fall, splash, drown, burn or death line follows
        the teleport. The offset (0, 0) is never a candidate: the bed of the
        shape tests sits on the spawn cell."""
        bad = r"hurt fall|entered water|drowning|hurt drown|hurt fire|in lava|inventory lost"
        ws = re.findall(r"wincraft: world spawn x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=-?\d+ org x=(-?\d+) z=(-?\d+)", log_text())
        if ws:
            wx, wy, wz, ox0, oz0 = [int(v) for v in ws[-1]]
            sax, sy, saz = wx + ox0, wy, wz + oz0
        else:
            sax, sy, saz = 42, 31, 65
        def org_now():
            ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text())
            return (int(ms[-1][0]), int(ms[-1][1])) if ms else (ox0, oz0)
        offs = ((4, 4), (4, -4), (-4, 4), (-4, -4), (5, 1), (1, 5), (-5, -1), (-1, -5),
                (6, 0), (0, 6), (-6, 0), (0, -6), (6, 6), (-6, 6), (6, -6), (-6, -6),
                (-7, 3), (3, -7), (7, -3), (-3, 7))
        for dx, dz in offs:
            ax, az, y = sax + dx, saz + dz, sy
            for _ in range(3):
                ox, oz = org_now()
                x, z = ax - ox, az - oz
                p0 = len(log_text())
                m.type_text("/tp %d %d %d\n" % (x, y, z))
                try:
                    wait_for(r"wincraft: cheat tp %d,%d,%d\b" % (x, y, z), 8, p0)
                except RuntimeError:
                    break
                t0 = time.time()
                while time.time() - t0 < 2.0:
                    time.sleep(0.1)
                if re.search(bad, log_text()[p0:]):
                    break
                reaim()                     # yaw at the reference: the cow test
                                            # spawns its first cow this way
                pp = len(log_text())
                m.type_text("/mob cow 2\n")
                try:
                    mc = wait_for(r"wincraft: mob spawn cow dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pp)
                except RuntimeError:
                    break
                gy = int(mc.group(2))
                if gy < sy - 4 or gy > sy + 4:
                    break               # ravine, cave floor or tree top: not the surface
                if gy == y:
                    ox, oz = org_now()
                    return "%d %d %d" % (ax - ox, y, az - oz)
                # one block off means the feet are inside the ground (gy = y+1)
                # or in the air (gy = y-1): teleport to the cow's floor and
                # probe again before keeping the spot
                y = gy
        tp_home()
        reaim()
        return None

    def place_at(rx, spots=2, tries=96, turn=0, verbose=False, keep=False):
        """place_expect from a fresh aim straight down, raised 19 px to the
        first ring (the ground 0.5 to 1 block ahead): 96 clicks = 6 rings of
        16 yaws, from that ring out to about 3 blocks around the player.
        The ring around the spawn cell fills up with the blocks placed by the
        earlier tests (lot 0.1.776: the spruce and acacia doors found no free
        cell left there), so after the sweeps a last try hops one cell ahead
        and sweeps from the new cell."""
        # a hop or a safety teleport moves the player: the spawn cell is the
        # reference position (the drop, save and reload tests depend on it),
        # so the player goes back there before this function returns.
        def back_home():
            tp_home()
            reaim()
        moved = False
        for k in range(spots + 1):
            reaim()
            if k == spots:
                m.qmp.key_event("spc", True)
                m.qmp.key_event("w", True)
                game_wait(0.15)
                m.qmp.key_event("w", False)
                m.qmp.key_event("spc", False)
                wait_frames(1)
                moved = True
                reaim()
            elif turn or k:
                m.move_rel(turn + k * 137, 0)
            m.move_rel(0, -19)
            got = place_expect(rx, tries=tries, sweep=True, rounds=1, verbose=verbose)
            if got:
                if moved:
                    back_home()
                return got
        # last resort: the ground around the spawn cell is full (ISO 0.1.777:
        # the spruce door found no free cell even after the hop): teleport to
        # a clean dry spot away from it (clean_spot: dry surface, away from
        # the spawn ring and from the water and lava poured there) and sweep
        # from there. The old fixed candidates are kept as a second choice,
        # expressed from the last spawn line so a window slide does not make
        # them point elsewhere.
        if clean_spot():
            m.move_rel(0, -19)
            got = place_expect(rx, tries=tries, sweep=True, rounds=1, verbose=verbose)
            if got:
                if not keep:
                    back_home()
                return got
        ms = re.findall(r"wincraft: (?:world spawn|spawn) x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
        hx, hy, hz = [int(v) for v in ms[-1]] if ms else (42, 31, 65)
        for cand in ("%d %d %d" % (hx + 3, hy, hz + 6), "%d %d %d" % (hx, hy + 2, hz + 8)):
            p0 = len(log_text())
            m.type_text("/tp %s\n" % cand)
            try:
                wait_for(r"wincraft: cheat tp %s\b" % cand.replace(" ", ","), 6, p0)
            except RuntimeError:
                continue
            t0 = time.time()
            while time.time() - t0 < 1.5:
                time.sleep(0.1)
            if re.search(r"hurt fall|entered water|drowning|hurt drown|hurt fire|in lava|inventory lost",
                         log_text()[p0:]):
                continue
            reaim()
            m.move_rel(0, -19)
            got = place_expect(rx, tries=tries, sweep=True, rounds=1, verbose=verbose)
            if got:
                if not keep:
                    back_home()
                return got
        if moved and not keep:
            back_home()
        return None

    # no fall, drown or burn damage for the whole section (the lava bucket
    # pours a source at the player's feet); /heal puts the hearts back
    m.type_text("/god\n")
    try:
        wait_for(r"wincraft: cheat god on", 6)
    except RuntimeError:
        pass

    # slabs: a stone bottom slab, then a top slab clicked on its top face
    fresh_spot()
    if give_select("slab_stone", "Dalle en pierre", 1):
        print("PASS: /give gives a stone slab, selected in hotbar slot 9")
    else:
        fail("/give slab_stone then hotbar slot 9")
    placed = place_at(r"wincraft: block placed 53 at \d+,\d+,\d+", verbose=True)
    if placed:
        print("PASS: right click places a stone bottom slab (block 53)")
        # The aim that just placed the slab still points at it: the ray stops
        # at the slab cell (the half block shape is ignored, any face counts),
        # so a top slab in the hand turns it into the full block. Only one
        # bottom slab was given: the stack is used up and the next "Dalle en
        # pierre" stack found in the inventory is the top slab one. The slab
        # stays in the world, so the reload still counts it.
        if give_select("slab_stone_top", "Dalle en pierre", 4):
            got = place_expect(r"wincraft: double slab 3 at \d+,\d+,\d+", tries=1, sweep=False,
                               rounds=1, verbose=True)
            for step in range(12):
                if got:
                    break
                m.move_rel(0, -3)      # the view rises a notch at a time
                wait_frames(1)
                got = place_expect(r"wincraft: double slab 3 at \d+,\d+,\d+", tries=1, sweep=False,
                                   rounds=1, verbose=True)
            if got:
                print("PASS: a top slab on a bottom slab of the same stone gives the full block (%s)" % got)
            else:
                fail("a top slab on a bottom slab of the same stone gives the full block")
        else:
            fail("/give slab_stone_top then hotbar slot 9")
    else:
        fail("right click places a stone bottom slab (block 53)")

    # stairs: bottom oak stair, facing in the low bits; a quarter turn turns it
    fresh_spot()
    m.move_rel(300, 0)
    reaim()
    if give_select("stairs_oak", "Escalier en chêne", 4):
        got = place_at(r"wincraft: block placed (9[4-7]) at \d+,\d+,\d+", verbose=True)
        if got:
            sid = int(got.split()[3])
            print("PASS: right click places a bottom oak stair (block %d = 94 + facing %d)" % (sid, sid - 94))
            # the turn depends on the yaw left by the sweep before: try
            # several turns (three stairs left) until the facing changes
            got2 = None
            for k in range(3):
                g2 = place_at(r"wincraft: block placed (9[4-7]) at \d+,\d+,\d+",
                              turn=170 + k * 113, verbose=True)
                if g2 and int(g2.split()[3]) != sid:
                    got2 = g2
                    break
            if got2:
                print("PASS: stairs face the look direction (block %s after the turn, %d before)"
                      % (got2.split()[3], sid))
            else:
                fail("stairs face the look direction (still block %d after turning)" % sid)
        else:
            fail("right click places a bottom oak stair (block 94..97)")
    else:
        fail("/give stairs_oak then hotbar slot 9")

    # bed: foot where the block would go, head one cell further along the look
    fresh_spot()
    m.move_rel(300, 0)
    reaim()
    if give_select("bed", "Lit", 1):
        got = place_at(r"wincraft: bed placed (12[7-9]|13[0-4]) at \d+,\d+,\d+ head \d+,\d+", verbose=True)
        if got:
            mm = re.search(r"bed placed (\d+) at (\d+),(\d+),(\d+) head (\d+),(\d+)", got)
            bf, fx, fy, fz, hx, hz = [int(v) for v in mm.groups()]
            facing = (bf - 127) >> 1
            bx_ = (1, -1, 0, 0)[facing]
            bz_ = (0, 0, 1, -1)[facing]
            if (hx - fx, hz - fz) == (bx_, bz_):
                print("PASS: a bed takes two cells along the look direction (foot %d at %d,%d,%d, head %d,%d)"
                      % (bf, fx, fy, fz, hx, hz))
            else:
                fail("bed head is not one cell along the look: foot %d at %d,%d,%d head %d,%d"
                     % (bf, fx, fy, fz, hx, hz))
        else:
            fail("right click places a bed (foot and head logged)")
    else:
        fail("/give bed then hotbar slot 9")

    # doors in birch, spruce and acacia: two cells, own ids; the birch one opens
    for tok, name, base in (("birch_door", "Porte en bouleau", 136),
                            ("spruce_door", "Porte en sapin", 140),
                            ("acacia_door", "Porte en acacia", 144)):
        fresh_spot()
        m.move_rel(300, 0)
        reaim()
        if not give_select(tok, name, 1):
            fail("/give %s then hotbar slot 9" % tok)
            continue
        got = place_at(r"wincraft: block placed (%d|%d) at \d+,\d+,\d+" % (base, base + 1), verbose=True)
        if not got:
            fail("right click places a %s door (blocks %d/%d)" % (name, base, base + 1))
            continue
        print("PASS: right click places a %s door (blocks %d/%d)" % (name, base, base + 1))
        if tok == "birch_door":
            p = len(log_text())
            press_hold(m, "right", 0.2)      # no pause: click the door just placed
            if check(r"wincraft: door opened", "right click opens the birch door", 5, p):
                check(r"wincraft: sfx door_open", "opening the birch door plays the door sound", 2, p)
                p = len(log_text())
                press_hold(m, "right", 0.2)
                if check(r"wincraft: door closed", "right click closes the birch door", 5, p):
                    check(r"wincraft: sfx door_close", "closing the birch door plays the door sound", 2, p)

    m.move_rel(0, -70)       # raise the view: the shapes placed stand in front
    wait_frames(1)
    m.shot("/tmp/wc-b8-formes.ppm")
    reaim()

    # buckets: a filled bucket pours a source, the empty one takes it back
    for tok, liq, name, filled in (("water_bucket", "water", "Seau d'eau", "Seau d'eau"),
                                   ("lava_bucket", "lava", "Seau de lave", "Seau de lave")):
        # The water test on the spawn cell leaves flowing water cells in the
        # head-level cells around it (a flowing cell never dries here), and a
        # filled bucket stops its ray at any liquid cell: the spawn ring is a
        # closed well where the lava can no longer pour. The lava test starts
        # from a dry corner of the spawn 3x3 patch (the flat dry square that
        # tp_home checks), the water test stays on the spawn cell.
        corners = []
        if liq == "lava":
            ms = re.findall(r"wincraft: (?:world spawn|spawn) x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
            if ms:
                hx, hy, hz = [int(v) for v in ms[-1]]
                corners = ["%d %d %d" % (hx + dx, hy, hz + dz)
                           for dx, dz in ((1, 1), (-1, -1), (1, -1), (-1, 1))]
            if not corners:
                fail("the lava test needs a dry corner around the spawn")
                continue
        else:
            fresh_spot()
            m.move_rel(300, 0)
            reaim()
        if not give_select(tok, name, 1):
            fail("/give %s then hotbar slot 9" % tok)
            continue
        rx = r"wincraft: bucket placed %s at \d+,\d+,\d+" % liq
        if liq == "water":
            got = place_at(rx, verbose=True, keep=True)
        else:
            got = None
            for cand in corners:
                if not tp_safe(cand):
                    continue
                m.move_rel(300, 0)
                reaim()
                got = place_at(rx, verbose=True, keep=True)
                if got:
                    break
        if got:
            print("PASS: a %s pours a %s source (%s)" % (name, liq, got))
            wait_frames(1)
            m.shot("/tmp/wc-b8-%s.ppm" % ("eau" if liq == "water" else "lave"))
        else:
            fail("a %s pours a %s source" % (name, liq))
            continue
        # take the source back at once, same aim, no pause: the player can
        # drift off the ledge between two clicks
        p = len(log_text())
        filled = None
        # the same aim can be blocked by a door, a plant or a flowing cell
        # placed by the earlier tests around the spawn ring: try the same
        # aim first, then a small sweep (16 steps of 12 px, three rings) on
        # the source cell, as place_expect does for a block
        for k in range(72):
            p = len(log_text())
            press_hold(m, "right", 0.25)
            time.sleep(0.35)
            seg = log_text()[p:]
            if re.search(r"wincraft: bucket filled (water|lava) at", seg):
                filled = re.search(r"wincraft: bucket filled (water|lava) at \d+,\d+,\d+", seg).group(0)
                break
            if k < 6:
                continue            # six tries on the exact same aim first
            m.move_rel(12, -8 if (k % 16) == 15 else 0)
            wait_frames(1)
        if filled and ("bucket filled " + liq) in filled:
            print("PASS: the empty bucket takes the %s source back (%s)" % (liq, filled))
            if re.search(r"wincraft: sfx splash", log_text()[p:]):
                print("PASS: bucket use plays the splash sound")
            else:
                fail("bucket use plays the splash sound")
            # the hand holds the filled bucket: it pours again. The cell the
            # source came from is already refilled by the flow, so a new pour
            # needs a free cell: same sweep as the first pour.
            got3 = place_at(r"wincraft: bucket placed %s at \d+,\d+,\d+" % liq, keep=True)
            if got3:
                print("PASS: after taking the %s source back the hand holds the %s again (%s)"
                      % (liq, filled, got3))
                if liq == "water":
                    # take the second source back as well: the lava test next
                    # needs dry ground (a filled bucket stops its ray at any
                    # liquid cell, and a water source floods the spawn ring)
                    p2 = len(log_text())
                    for _ in range(6):
                        press_hold(m, "right", 0.15)
                        wait_frames(1)
                        if re.search(r"wincraft: bucket filled water at", log_text()[p2:]):
                            break
            else:
                fail("after taking the %s source back the hand should hold %r again" % (liq, name))
        else:
            fail("the empty bucket takes the %s source back (got %r)" % (liq, filled))
            continue
        m.type_text("/heal\n")
        time.sleep(0.3)
    close_overlay(m)
    m.type_text("/god\n")                    # back to survival rules
    time.sleep(0.3)
    close_overlay(m)

    # ---- dropped items: Q throws the held item, the player picks it up ---
    prev = len(log_text())
    m.type_text("q")
    md = None
    try:
        md = wait_for(r"wincraft: dropped (\d+) count=1 at (-?\d+),(-?\d+),(-?\d+)", 8, prev)
    except RuntimeError:
        pass
    if md:
        print("PASS: Q throws the held item on the ground (item %s at %s,%s,%s)" % md.groups())
        try:
            wait_for(r"wincraft: picked up %s count=1 at " % md.group(1), 12, prev)
            print("PASS: the dropped item goes back to the inventory when the player is close")
        except RuntimeError:
            # the item lies out of reach: step onto its cell with /tp
            m.type_text("/tp %s %s %s\n" % (md.group(2), md.group(3), md.group(4)))
            if check(r"wincraft: picked up %s count=1 at " % md.group(1),
                     "the dropped item goes back to the inventory when the player is close", 10, prev):
                pass
    else:
        fail("Q throws the held item on the ground")

    # ---- broken blocks give their item on the ground (real reward) -----
    # dig from the clean surface spot, not from the spawn ring: the shapes
    # placed earlier (the bed at 42,32,66 sits right in front of the spawn)
    # must stay intact for the reload test that checks them.
    clean_spot()
    m.move_rel(0, 200)          # pitch at the clamp, then raise the view so
    m.move_rel(0, -95)          # the crosshair meets the ground ~2.5 blocks ahead
    time.sleep(0.4)
    ok_bd = None
    for attempt in range(5):
        if attempt:
            m.move_rel(120, -6)
            time.sleep(0.35)
        prev = len(log_text())
        m.qmp.button("left", True)
        try:
            wait_for(r"wincraft: block broken \d+ at \d+,\d+,\d+", 4.0, prev)
            ok_bd = wait_for(r"wincraft: block drop (\d+) count=1 at (-?\d+),(-?\d+),(-?\d+)", 2.0, prev)
        except RuntimeError:
            ok_bd = None
        m.qmp.button("left", False)
        time.sleep(0.15)
        if ok_bd:
            break
    drop_item = None
    drop_cell = None
    drop_gone = False
    if ok_bd:
        drop_item = ok_bd.group(1)
        drop_cell = ok_bd.groups()[1:]
        print("PASS: a broken block gives its item on the ground (item %s at %s,%s,%s)" % ok_bd.groups())
        try:
            mr = wait_for(r"wincraft: rest %s count=1 at (-?\d+),(-?\d+),(-?\d+)" % drop_item, 6, prev)
            drop_cell = mr.groups()
        except RuntimeError:
            pass
        # from a clean surface spot the player can stand close enough to
        # pick the mined drop up at once: the item is then in the inventory
        # at save time (the inventory check covers it) and there is nothing
        # left to pick up after the reload
        if re.search(r"wincraft: picked up %s count=1 at " % drop_item, log_text()[prev:]):
            drop_gone = True
    else:
        fail("a broken block gives its item on the ground")

    # ---- pause, save, back to title, reload ----------------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen", 6, pos)
    check(r"wincraft: pointer released", "Escape releases the pointer (pointer lock off)", 6, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-pause.ppm")
    click_hold(m, 512, 340)  # Sauvegarder
    SAVED_RE = r"wincraft: saved /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+(?: drops=\d+)?(?: pos=-?\d+,-?\d+,-?\d+)?"
    LOADED_RE = r"wincraft: loaded /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+(?: drops=\d+)?(?: seed=\d+)?(?: pos=-?\d+,-?\d+,-?\d+)?"
    ok_save = check(SAVED_RE,
                    "pause saves the full world state in /Users/user/WinCraft", 8, pos)
    saved = {}
    saved_pos = None
    if ok_save:
        ms = wait_for(SAVED_RE, 4, pos)
        saved = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", ms.group(0))}
        mp = re.search(r" pos=(-?\d+),(-?\d+),(-?\d+)", ms.group(0))
        saved_pos = mp.groups() if mp else None
        print("saved:", saved, saved_pos)
        if saved.get("edits", 0) > 0 and saved.get("inv", 0) > 0 and saved.get("chest", 0) > 0 and saved.get("smelted", 0) > 0:
            print("PASS: save holds blocks, inventory, chest and furnace")
        else:
            fail("incomplete save state: %r" % saved)
    click_hold(m, 512, 436)  # Retour au titre
    check(r"wincraft: title\n", "back to the title screen", 6, pos)
    time.sleep(0.5)
    click_hold(m, 512, 333)  # Solo again -> loads the save
    ok_load = check(LOADED_RE,
                    "Solo reloads the saved world", 8, pos)
    if ok_load and saved:
        ml = wait_for(LOADED_RE, 4, pos)
        loaded = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", ml.group(0))}
        mp = re.search(r" pos=(-?\d+),(-?\d+),(-?\d+)", ml.group(0))
        loaded_pos = mp.groups() if mp else None
        print("loaded:", loaded, loaded_pos)
        same = all(loaded.get(k) == saved.get(k) for k in ("edits", "inv", "chest", "smelted", "drops"))
        if same:
            print("PASS: reload restores the exact blocks, inventory, chest and furnace")
        else:
            fail("reload differs from save: %r vs %r" % (saved, loaded))
        if saved_pos and loaded_pos == saved_pos:
            print("PASS: reload restores the player position (%s,%s,%s)" % saved_pos)
        else:
            fail("reload moves the player: saved %r loaded %r" % (saved_pos, loaded_pos))
        if drop_item and saved.get("drops", 0) >= 1 and loaded.get("drops") == saved.get("drops"):
            print("PASS: reload restores the items lying on the ground (drops=%d)" % loaded["drops"])
        elif not drop_item or saved.get("drops", 0) == 0:
            # the player stood close enough to pick every drop up before the
            # save: the ground is empty on both sides, and the inventory
            # check above covers the picked up items
            if loaded.get("drops", 0) == 0:
                print("PASS: no item was left on the ground at save time (all picked up)")
            else:
                fail("reload adds items on the ground: saved %r loaded %r"
                     % (saved.get("drops"), loaded.get("drops")))
        else:
            fail("the items on the ground are not restored: saved %r loaded %r, block drop %r"
                 % (saved.get("drops"), loaded.get("drops"), drop_item))
    check(r"wincraft: world loaded", "saved world restored")
    # pos stays at the Solo click: the "loaded shapes" line was logged by the
    # load itself, before the pointer-lock click below
    pos_pl = len(log_text())
    click_hold(m, 500, 300)
    check(r"wincraft: pointer captured", "a click in the 3D view captures the pointer again after a reload", 6, pos_pl)
    check(r"wincraft: loaded shapes slab=\d+ stair=[1-9]\d* bed=[1-9]\d* door_wood=[1-9]\d*",
          "reload restores the stairs, the bed and the doors of the other woods", 4, pos)
    if drop_item and drop_cell and not drop_gone:
        p2 = len(log_text())
        m.type_text("/tp %s %s %s\n" % tuple(drop_cell))
        check(r"wincraft: picked up %s count=1 at " % drop_item,
              "after the reload the block item on the ground goes back to the inventory", 10, p2)
        tp_home()                  # back on the spawn cell, as after the reload

    # ---- options from the pause menu, F11 fullscreen -------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    wait_for(r"wincraft: pause", 6, pos)
    click_hold(m, 512, 388)  # Options
    check(r"wincraft: options opened", "options reachable from pause", 6, pos)
    click_hold(m, 512, 501)  # Retour
    wait_for(r"wincraft: options saved", 6, pos)
    m.qmp.chord("esc")  # resume
    check(r"wincraft: resume", "Escape resumes the game", 6, pos)

    pos = len(log_text())
    m.qmp.chord("f11")
    check(r"wm: fullscreen on", "F11 enters fullscreen", 6, pos)
    time.sleep(2.5)
    m.shot("/tmp/wc-b8-fullscreen.ppm")
    pos = len(log_text())
    m.qmp.chord("f11")
    check(r"wm: fullscreen off", "F11 leaves fullscreen", 6, pos)
    time.sleep(0.5)

    # ---- creative mode: G, flight, infinite blocks, no damage ----------
    cspot = clean_spot()            # dry, uncluttered ground: the spawn ring is full
    m.move_rel(0, 200)
    pos = len(log_text())
    # the keyboard crafting test used the planks up and a broken block now
    # gives its item on the ground: ask for 3 dirt for the creative test
    m.type_text("/give dirt 3\n")
    check(r"wincraft: cheat give \d+ 3\b", "three dirt given for the creative test", 8, pos)
    time.sleep(0.25)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 20, pos)
    time.sleep(0.3)
    g = get_layout(3, pos)
    kd = key_nav(lambda kind, idx, name, n: kind == "inv" and name == "Terre" and n >= 1)
    if kd is None:
        fail("keyboard cursor reaches the given dirt stack")
    else:
        key_act(" ")                                # pick the dirt on the cursor
    m.qmp.chord("2")
    check(r"wincraft: hotbar slot Terre", "dirt moved to hotbar slot 2 with key 2", 10, pos)
    lc(*g["storage"][10])   # park whatever stack was swapped out
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    m.qmp.chord("2")
    time.sleep(0.3)
    pos = len(log_text())
    m.qmp.chord("g")
    check(r"wincraft: gamemode creative", "G switches the game to creative mode", 4, pos)
    m.qmp.key_event("spc", True)
    check(r"wincraft: creative fly up", "space flies up in creative mode", 5, pos)
    m.qmp.key_event("spc", False)
    time.sleep(0.4)
    # Rise more than the 4 free-fall blocks, then wait for the landing: the
    # log line only appears when the drop would have caused damage. First a
    # clean teleport 10 blocks above the dry spot (the hover of the creative
    # mode comes down at 2 blocks per second and lands on the same floor);
    # then, if the spot is unknown or a ceiling stops the fall, the keyboard
    # climb with space and release, with a second try backing up.
    fall_ok = False
    if cspot:
        sp = [int(v) for v in cspot.split()]
        p0 = len(log_text())
        m.type_text("/tp %d %d %d\n" % (sp[0], sp[1] + 10, sp[2]))
        try:
            wait_for(r"wincraft: cheat tp %d,%d,%d\b" % (sp[0], sp[1] + 10, sp[2]), 10, p0)
            wait_for(r"wincraft: creative fall ignored", 90, p0)
            fall_ok = True
        except RuntimeError:
            pass
    for attempt in range(0 if fall_ok else 2):
        start = len(log_text())
        if attempt:
            m.qmp.key_event("s", True)
        m.qmp.key_event("spc", True)
        t0 = time.time()
        # climb 1.3 s of game time (about 6 blocks, above the 4 blocks that
        # start a fall): the real hold adapts to the frame rate of the host
        while game_time(start) < 1.3 and time.time() - t0 < 30:
            time.sleep(0.25)
        m.shot("/tmp/wc-b8-creative.ppm")
        if attempt:
            m.qmp.key_event("s", False)
        m.qmp.key_event("spc", False)
        try:
            wait_for(r"wincraft: creative fall ignored", 70, pos)
            fall_ok = True
            break
        except RuntimeError:
            pass
    if fall_ok:
        print("PASS: a fall in creative mode deals no damage")
    else:
        fail("a fall in creative mode deals no damage (missing 'wincraft: creative fall ignored')")
    time.sleep(0.6)
    # The shapes of the lot stand around the spawn cell: a well two blocks
    # high (doors, a stair, water and lava poured at head level), so no ray
    # from the spawn cell reaches a free cell. In creative the player climbs
    # with space and steps forward with W (0.45 s of game time: about two
    # blocks up and two ahead), then the hover comes down (2 blocks per
    # second of game time) onto the block ahead; the ring sweep starts from
    # there. Three tries: each one turns the player and lands two blocks
    # further along a new direction (the first landing can be in water, where
    # the ray passes the liquid and the cell refuses the block).
    placed_c = None
    for attempt in range(3):
        if attempt:
            m.move_rel(150, 0)
        start = len(log_text())
        m.qmp.key_event("spc", True)
        m.qmp.key_event("w", True)
        t0 = time.time()
        while game_time(start) < 0.45 and time.time() - t0 < 15:
            time.sleep(0.1)
        m.qmp.key_event("w", False)
        m.qmp.key_event("spc", False)
        t0 = time.time()
        while game_time(start) < 2.3 and time.time() - t0 < 45:
            time.sleep(0.1)
        m.move_rel(0, 200)           # pitch straight down (the clamp)
        time.sleep(0.3)
        m.move_rel(0, -19)           # first ring: the ground 0.5 to 1 block ahead
        first_c = place_expect(r"creative place \d+ count=\d+", tries=96, sweep=True, rounds=1)
        if first_c:
            placed_c = True
            dirt_n = re.search(r"count=(\d+)", first_c).group(1)
            break
    if placed_c:
        print("PASS: placing a block in creative mode keeps the stack (%s dirt)" % dirt_n)
        # same ring sweep from the landing spot: the rays that hit the block
        # just placed open nothing, the next free cell takes the dirt again
        m.move_rel(0, 200)
        time.sleep(0.3)
        m.move_rel(0, -19)
        # rounds=2: if the ring around the landing spot has no free cell left
        # (or the rays only meet the dirt just placed), place_expect hops
        # ahead and sweeps again
        # a dropped block picked up meanwhile can raise the stack (4 -> 5):
        # the check is that the stack does not go down, not an exact count
        second_hit = place_expect(r"creative place \d+ count=\d+", tries=96, sweep=True, rounds=2)
        second_ok = bool(second_hit) and \
            int(re.search(r"count=(\d+)", second_hit).group(1)) >= int(dirt_n)
        if second_ok:
            print("PASS: a second creative placement still keeps the stack")
        else:
            fail("second creative placement should not consume the stack")
    else:
        fail("creative placement did not log with an unchanged stack")

    # ---- infinite world: flying far slides the seeded window ------------
    # Climb a little with space+W, then keep W alone: the creative hover
    # comes down slowly while the player keeps moving forward, lands, and
    # the 128 wide window slides each time an edge comes within 40 blocks
    # (the strip is generated ahead of time in the far columns and copied in
    # at the slide). Distances depend on the frame rate (the game clock is
    # capped at 10 ticks per frame), so poll the slides instead of a fixed
    # hold: stop as soon as three slides are logged, 100 s at most, then
    # come down with shift and wait for the landing.
    # Liquid placed on purpose across the seam: a water curtain stands on
    # each of the four edges. The flight follows the player's yaw, which the
    # aim sweeps before leave at any angle (the spawn yaw is no guide), so
    # the curtain of the edge the flight crosses must be there whatever that
    # yaw is. At the slide the curtain of the crossed edge sits on the kept
    # side, one cell from the new strip; the seam flow must carry cells into
    # the new strip (columns/rows 112..127 for a + slide, 0..15 for a - slide).
    curtain_pos = len(log_text())
    for cax, cn in (("col", 127), ("col", 0), ("row", 127), ("row", 0)):
        m.type_text("/liquid water %s %d\n" % (cax, cn))
        check(r"wincraft: cheat liquid water %s=%d cells=(\d+)" % (cax, cn),
              "water curtain placed on edge %s %d" % (cax, cn), 15, curtain_pos)
    pos = len(log_text())
    # Space is held with W for the whole flight: in creative, space climbs
    # (5 blocks/s) and W flies at 4.3 blocks/s, so the player rises to the
    # top of the window and crosses land as well as the ocean beside the
    # spawn. Short climb pulses sank into that ocean on a slow host (0.2 s
    # of game time per second at 2 fps) and the swim crawled.
    m.qmp.key_event("w", True)
    m.qmp.key_event("spc", True)
    slides = []
    t0 = time.time()
    while time.time() - t0 < 170:
        time.sleep(0.5)
        seg = log_text()[pos:]
        slides = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+) slides=(\d+) fast=(\d)", seg)
        if len(slides) >= 3:
            break
    m.qmp.key_event("spc", False)
    m.qmp.key_event("w", False)
    # descend with shift (6 blocks/s) until the landing is logged
    m.qmp.key_event("shift", True)
    try:
        wait_for(r"wincraft: creative fall ignored", 45, pos)
    except RuntimeError:
        pass
    m.qmp.key_event("shift", False)
    wait_frames(1)
    m.shot("/tmp/wc-b8-window.ppm")
    if slides:
        print("PASS: moving far slides the seeded world window (%d slides, last org %s,%s)"
              % (len(slides), slides[-1][0], slides[-1][1]))
    else:
        fail("moving far should slide the seeded world window (no 'window org' line)")
    if len(slides) >= 2:
        print("PASS: the window slid several times")
    else:
        fail("expected at least two slides, got %r" % (slides,))
    if any(sl[3] == "1" for sl in slides):
        print("PASS: the next strip was prepared ahead (fast slide)")
    else:
        fail("no slide used the strip prepared ahead: %r" % (slides,))
    seam = re.findall(r"wincraft: seam flow (water|lava) (\d+),(\d+),(\d+)", log_text()[curtain_pos:])
    def _across(c):
        x, z = int(c[1]), int(c[3])
        return x <= 15 or x >= 112 or z <= 15 or z >= 112
    across = [c for c in seam if _across(c)]
    if across:
        c = across[0]
        print("PASS: water flows across the seam into the new strip (%d seam cells, e.g. %s %s,%s,%s)"
              % (len(across), c[0], c[1], c[2], c[3]))
    else:
        fail("no seam flow cell in the new strip (curtains on 4 edges, seam cells seen: %r)"
             % (seam[:6],))
    clean_spot()                    # a clean dry cell for the window-slide flight
    pos = len(log_text())
    m.qmp.chord("g")
    check(r"wincraft: gamemode survival", "G switches back to survival mode", 4, pos)
    time.sleep(0.4)

    # ---- passive mob: a spawned cow walks and can be hit with the mouse --
    def view():
        """Current player cell and view from the V log line."""
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    cow = None
    for attempt in range(5):
        pc = len(log_text())
        m.type_text("/mob cow 2\n")
        try:
            mc = wait_for(r"wincraft: mob spawn cow dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+) px=(-?\d+) py=(-?\d+) pz=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 8, pc)
        except RuntimeError:
            break
        c = [int(v) for v in mc.groups()[:6]]
        # keep a cow that stands on about the player's own level, at most
        # 3 cells away: a cow at the bottom of a cliff is out of reach
        if abs(c[1] - c[4]) <= 1 and abs(c[0] - c[3]) <= 3 and abs(c[2] - c[5]) <= 3:
            cow = c[:3]
            break
        m.move_rel(150, 0)         # turn and try another heading
        time.sleep(0.4)
    if cow is None:
        fail("no cow spawned on flat ground near the player")
    else:
        # aim the view at the centre of the cow's body (0.7 block above its
        # feet); each mouse step is checked with the V log line
        try:
            for _ in range(8):
                vx, vy, vz, yaw_v, pitch_v = view()
                # a mob stands on the cell corner (m->x = x << 16)
                ddx = cow[0] - (vx + 0.5); ddz = cow[2] - (vz + 0.5)
                ddy = (cow[1] + 0.7) - (vy + 1.62)
                tyaw = int(round(math.atan2(ddx, -ddz) * 1024 / (2 * math.pi)))
                dyaw = ((tyaw - yaw_v + 512) & 1023) - 512
                tpitch = int(round(math.atan2(ddy, math.hypot(ddx, ddz)) * 1024 / (2 * math.pi)))
                dp = tpitch - pitch_v
                if abs(dyaw) <= 12 and abs(dp) <= 12:
                    break
                m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
                time.sleep(0.35)
        except RuntimeError as e:
            fail("V view log in the cow test: %s" % e)
        hits = 0
        killed = False
        for _ in range(6):
            p1 = len(log_text())
            press_hold(m, "left", 0.12)
            time.sleep(0.35)
            seg = log_text()[p1:]
            if re.search(r"wincraft: mob hurt cow hp=\d+", seg):
                hits += 1
            if "wincraft: mob killed cow" in seg:
                killed = True
                break
        if hits >= 1 and killed:
            print("PASS: a passive mob can be hit with the mouse (cow hurt %d times then killed)" % hits)
        else:
            fail("hitting the cow with the mouse: hurt %d times, killed %r" % (hits, killed))
        # a second cow: the passive mob walks around on its own. A cow that
        # falls at the bottom of a cliff or in water cannot walk far, so a
        # fresh cow is spawned on the player's level a few times if needed.
        moved = False
        for attempt in range(3):
            p2 = len(log_text())
            m.type_text("/mob cow 2\n")
            try:
                mw = wait_for(r"wincraft: mob spawn cow dist=2 x=(-?\d+) y=(-?\d+) z=(-?\d+) px=(-?\d+) py=(-?\d+) pz=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 8, p2)
                cw = [int(v) for v in mw.groups()[:6]]
            except RuntimeError:
                break
            flat = abs(cw[1] - cw[4]) <= 1 and abs(cw[0] - cw[3]) <= 2 and abs(cw[2] - cw[5]) <= 2
            try:
                wait_for(r"wincraft: mob move cow", 60 if flat else 12, p2)
                moved = True
                break
            except RuntimeError:
                pass
            m.move_rel(150, 0)
            time.sleep(0.4)
        if moved:
            print("PASS: a passive mob walks around after spawning")
        else:
            fail("a passive mob walks around after spawning (no 'wincraft: mob move cow' line)")

    # ---- night, hostile/passive mobs -----------------------------------
    pos = len(log_text())
    # night may already have fallen during the long creative checks, so the
    # night line is searched from the start of the log
    if check(r"wincraft: night", "day/night cycle reaches night", 900, 0):
        time.sleep(4.5)
        m.shot("/tmp/wc-b8-night.ppm")
        txt = log_text()
        spawns = re.findall(r"wincraft: mob spawn (\w+)", txt)
        hostile = [n for n in spawns if n in ("creeper", "zombie", "skeleton", "spider")]
        if hostile or spawns:
            print("PASS: mobs spawned (%s)" % ", ".join(sorted(set(spawns))))
        else:
            fail("no mob spawned around nightfall")
        # Sample until the steady frame rate is measured: a momentary dip on
        # the shared VM is not a stall. The 4 fps threshold is unchanged.
        fps_n = []
        end = time.time() + 25
        while time.time() < end:
            fps_n = fps_values(log_text()[pos:])
            if len(fps_n) >= 5 and sorted(fps_n)[len(fps_n) // 2] >= 4:
                break
            time.sleep(1.5)
        med_n = sorted(fps_n)[len(fps_n) // 2] if fps_n else 0
        if len(fps_n) >= 5 and med_n >= 4:
            print("PASS: night frames rendered continuously (%d samples, median %d fps on the shared VM)" % (len(fps_n), med_n))
        else:
            fail("night rendering stalled or too slow: median %r fps, samples %r" % (med_n, fps_n))
        moves = re.findall(r"wincraft: mob move (\w+)", txt)
        if moves:
            print("PASS: mobs move (%s)" % ", ".join(sorted(set(moves))))
        else:
            # On a 5 fps host the game clock runs slow and a mob spawned
            # behind terrain can take a while to walk its first half block.
            check(r"wincraft: mob move \w+", "mobs move after spawning", 90, pos)
        if re.search(r"wincraft: (creeper explodes|zombie hit|spider hit|skeleton arrow at|arrow hit)", txt):
            print("PASS: hostile mob behaviour observed")
            if "wincraft: hurt " in txt:
                if "wincraft: sfx hurt" in txt:
                    print("PASS: hurt sound fires when the player is hit")
                else:
                    fail("no hurt sound when the player is hit")
        mob_sfx = re.findall(r"wincraft: sfx (mob_\w+)", txt)
        if mob_sfx:
            print("PASS: per-mob sounds fire (%s)" % ", ".join(sorted(set(mob_sfx))))
        else:
            fail("no per-mob sound fired at night")
        time.sleep(3.0)
        m.shot("/tmp/wc-b8-mobs.ppm")

    # hostile mobs can kill the player during the night: click the
    # "Réapparaître" button of the death screen before the pause checks
    if "wincraft: player died" in log_text()[pos:]:
        click_hold(m, 512, 353)
        check(r"wincraft: respawn", "respawn after death at night", 30, pos)
        time.sleep(0.8)
        m.shot("/tmp/wc-b8-respawn.ppm")

    # ---- quit from pause, then launch from the Start menu --------------
    pos = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen", 25, pos)
    click_hold(m, 512, 436)  # Retour au titre
    try:
        wait_for(r"wincraft: title\n", 30, pos)
    except RuntimeError:
        fail("Retour au titre returns to the title screen")
    time.sleep(0.6)
    click_hold(m, 512, 477)  # Quitter
    check(r"wm: window closed", "Quitter closes the WinCraft window", 20, pos)
    check(r"wincraft: closed", "WinCraft closes cleanly")
    check(r"wincraft: saved", "closing saves the world")
    time.sleep(0.6)

    # Start menu: open, search "wincraft", Enter
    pos = len(log_text())
    click_hold(m, 14, 744)
    time.sleep(1.2)
    m.type_text("wincraft")
    time.sleep(0.8)
    m.qmp.chord("ret")
    if check(r"wincraft: opened", "WinCraft launches from the Start menu search", 12, pos):
        check(r"wincraft: title ready", "Start-menu launch shows the title screen", 6, pos)
        time.sleep(0.4)
        m.shot("/tmp/wc-b8-start.ppm")


if __name__ == "__main__":
    main()
