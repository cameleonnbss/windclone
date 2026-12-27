#!/usr/bin/env python3
"""End-to-end WinCraft check inside QEMU (ISO boot, real PS/2 input only).

    python3 tools/tests/wincraft-test.py [iso]

Boots the ISO, opens WinCraft from its desktop icon, plays through the title
screen, options, a new world (blocks broken/placed, inventory and 2x2 recipes,
crafting table 3x3 recipes, chest deposit), save + reload, day/night with mob
spawns, F11 fullscreen, quit, and the Start-menu launch. The log lines the
kernel writes are the evidence; screenshots are kept as /tmp/wc-b8-*.ppm.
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
LOG = "/tmp/wc-b8-test.log"
MON = "/tmp/wc-b8-test-mon"
QMP = "/tmp/wc-b8-test-qmp"
QOUT = "/tmp/wc-b8-test-qemu.out"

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


def fps_values(txt):
    return [int(x) for x in re.findall(r"wincraft: fps (\d+)", txt)]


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
        m.qmp.chord("ret")
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)

    # ---- open from the desktop icon ------------------------------------
    m.double_click(374, 534)
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.5)
    m.shot("/tmp/wc-b8-title.ppm")

    # ---- options -------------------------------------------------------
    m.click(512, 381)  # Options
    check(r"wincraft: options opened", "Options screen opens")
    m.click(825, 192)  # distance +
    check(r"wincraft: option distance=32", "render distance option changes")
    m.click(825, 246)  # sensitivity +
    check(r"wincraft: option sensitivity=6", "sensitivity option changes")
    m.click(731, 300)  # sound toggle off
    check(r"wincraft: option sound=off", "sound option turns off")
    m.click(731, 300)  # sound toggle on
    check(r"wincraft: option sound=on", "sound option turns on")
    m.click(681, 192)  # distance back to 24 for frame rate
    check(r"wincraft: option distance=24", "render distance goes back down")
    m.shot("/tmp/wc-b8-options.ppm")
    m.click(512, 501)  # Retour
    check(r"wincraft: options saved", "options saved, back to title")

    # ---- new world -----------------------------------------------------
    pos = len(log_text())
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 20)
    if check(r"wincraft: biomes(?: \w+=\d+)+", "world logs its biome map", 5, pos):
        line = wait_for(r"wincraft: biomes(?: \w+=\d+)+", 5, pos).group(0)
        counts = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
        active = sorted(k for k, v in counts.items() if v > 0)
        print("biomes:", counts)
        if len(active) >= 4:
            print("PASS: at least 4 biomes in the seeded world (%s)" % ", ".join(active))
        else:
            fail("fewer than 4 biomes in the seeded world: %r" % active)
    if check(r"wincraft: caves air=\d+ lava=\d+", "world logs its caves", 5, pos):
        m1 = wait_for(r"wincraft: caves air=\d+ lava=\d+", 5, pos)
        cv = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m1.group(0))}
        print("caves:", cv)
        if cv.get("air", 0) > 500 and cv.get("lava", 0) > 0:
            print("PASS: underground caves and lava lakes generated")
        else:
            fail("caves or lava missing: %r" % cv)
    if check(r"wincraft: ores(?: \w+=\d+)+", "world logs its ores", 5, pos):
        m2 = wait_for(r"wincraft: ores(?: \w+=\d+)+", 5, pos)
        oc = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m2.group(0))}
        print("ores:", oc)
        need = ("coal", "iron", "gold", "diamond", "redstone")
        if all(oc.get(k, 0) > 0 for k in need):
            print("PASS: all five ores generated by depth")
        else:
            fail("ores missing: %r" % oc)
    if check(r"wincraft: trees(?: \w+=\d+)+", "world logs its tree kinds", 5, pos):
        m3 = wait_for(r"wincraft: trees(?: \w+=\d+)+", 5, pos)
        tc = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m3.group(0))}
        print("trees:", tc)
        kinds = [k for k in ("oak", "birch", "spruce", "acacia") if tc.get(k, 0) > 0]
        if len(kinds) >= 3 and sum(tc.values()) >= 20:
            print("PASS: wood variants grow trees (%s)" % ", ".join(kinds))
        else:
            fail("tree kinds missing: %r" % tc)
    check(r"wincraft: hud biome (ocean|beach|plains|forest|desert|snow)", "HUD logs the biome under the player")
    check(r"wincraft: render native filter bilinear mips 3", "renderer: native resolution, bilinear filter, mipmaps 3 levels", 5, pos)
    check(r"wincraft: music enabled", "soft music is requested")
    time.sleep(7.0)
    m.shot("/tmp/wc-b8-play.ppm")
    fps = fps_values(log_text())
    good = [v for v in fps if v >= 20]
    print("fps samples:", fps)
    if len(good) >= 3:
        print("PASS: frame rate >= 20 fps (%d samples, min %d)" % (len(good), min(good)))
    else:
        fail("frame rate below 20 fps: %r" % fps)

    # ---- movement, look, break, place ----------------------------------
    pos = len(log_text())
    m.qmp.key_event("w", True)
    time.sleep(1.3)
    m.qmp.key_event("w", False)
    if not re.search(r"wincraft: sfx step_\w+", log_text()[pos:]):
        # blocked or airborne ahead: step backwards on the ground behind
        time.sleep(0.3)
        m.qmp.key_event("s", True)
        time.sleep(1.3)
        m.qmp.key_event("s", False)
    m.move_rel(60, 0)
    m.move_rel(0, 200)  # look steeply down at the ground ahead of the feet
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-look.ppm")
    # The pointer is captured and re-centred every frame: click where it is.
    # Try a few headings, because the terrain around a random spawn can be a
    # slope, a tree top or a shoreline where a click finds water or the
    # player's own cell.
    ok_break = ok_place = timed = False
    for attempt in range(5):
        if attempt:
            m.move_rel(120, 0)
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
        m.qmp.button("right", True)
        time.sleep(0.12)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: block placed \d+ at \d+,\d+,\d+", 1.6, prev)
            ok_place = True
            break
        except RuntimeError:
            pass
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

    # ---- inventory + 2x2 crafting --------------------------------------
    pos = len(log_text())
    m.qmp.chord("e")
    check(r"wincraft: inventory opened", "E opens the inventory", 6, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-inventory.ppm")
    for i in range(5):
        m.click(328, 258)  # Planches (oak log -> 4 planks)
    check(r"wincraft: crafted Planches", "crafts planks")
    m.click(328, 294)      # Bâtons
    check(r"wincraft: crafted Bâtons", "crafts sticks")
    m.click(328, 366)      # Torche
    check(r"wincraft: crafted Torche", "crafts torches")
    m.click(328, 330)      # Table de craft
    check(r"wincraft: crafted Table de craft", "crafts a crafting table")
    m.qmp.chord("e")
    check(r"wincraft: inventory closed", "E closes the inventory", 6, pos)

    # ---- open the placed table, 3x3 recipes ---------------------------
    # The right click above placed the selected block (slot 0, crafting table)
    # into the hole.  Right-clicking it again opens the 3x3 grid.
    pos = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.12)
    m.qmp.button("right", False)
    ok_table = check(r"wincraft: crafting table opened", "right click opens the placed crafting table", 6, pos)
    if ok_table:
        m.click(510, 320)  # Pioche en bois (row 4)
        check(r"wincraft: crafted Pioche en bois", "3x3 recipe: wood pickaxe")
        m.click(510, 392)  # Four (row 6)
        check(r"wincraft: crafted Four", "3x3 recipe: furnace")
        m.click(510, 428)  # Coffre (row 7)
        check(r"wincraft: crafted Coffre", "3x3 recipe: chest")
        m.click(510, 176)  # Planches (row 0, from an oak log)
        check(r"wincraft: crafted Planches", "3x3 recipe: planks from a log")
        m.click(510, 176)  # Planches again: 6 planks for the door
        m.click(510, 572)  # Porte (row 11, 6 planks -> 3 doors)
        check(r"wincraft: crafted Porte", "3x3 recipe: door")
        time.sleep(0.4)
        m.shot("/tmp/wc-b8-table.ppm")
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6)

        # ---- put the chest in hotbar slot 9, place it, deposit ----------
        # Back in play, pick slot 9 (key "9"), open the inventory (E), click
        # the chest icon in the item grid to move it into that slot, close.
        pos = len(log_text())
        m.qmp.chord("9")
        time.sleep(0.3)
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory opened", 6, pos)
        time.sleep(0.3)
        # Click the item grid cells until the chest is the one picked: the
        # icon position depends on how many item stacks are owned before it.
        picked = False
        for cy in (384, 420, 456):
            for cx in tuple(521 + 36 * c for c in range(9)):
                prev = len(log_text())
                m.click(cx, cy)
                time.sleep(0.3)
                if "hotbar selected Coffre" in log_text()[prev:]:
                    picked = True
                    break
            if picked:
                break
        if picked:
            print("PASS: chest moved to hotbar slot 9")
        else:
            fail("chest moved to hotbar slot 9")
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pos)
        time.sleep(0.3)

        # Look down and aside so the crosshair leaves the table, place the
        # chest on the ground, then right-click it open. A click that lands
        # on the table or another block opens its screen: close it and turn.
        m.move_rel(90, -30)
        m.move_rel(0, 80)
        time.sleep(0.3)
        pos = len(log_text())
        prev = pos
        placed = False
        for attempt in range(8):
            if attempt:
                m.move_rel(90, 0)
                time.sleep(0.35)
                prev = len(log_text())
            m.qmp.button("right", True)
            time.sleep(0.12)
            m.qmp.button("right", False)
            time.sleep(0.35)
            new = log_text()[prev:]
            if "block placed" in new:
                placed = True
                break
            if "opened" in new:
                m.qmp.chord("e")
                time.sleep(0.4)
        if placed:
            print("PASS: right click places the chest")
        else:
            fail("right click places the chest")
        time.sleep(0.5)
        pos = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.12)
        m.qmp.button("right", False)
        if check(r"wincraft: chest opened", "right click opens the placed chest", 6, pos):
            check(r"wincraft: sfx chest_open", "opening the chest plays the chest sound", 2, pos)
            time.sleep(0.4)
            m.shot("/tmp/wc-b8-chest.ppm")
            m.click(536, 297)  # deposit first inventory item
            check(r"wincraft: chest deposit", "chest stores an item")
            pos = len(log_text())
            m.qmp.chord("e")
            wait_for(r"wincraft: inventory closed", 6, pos)
            check(r"wincraft: sfx chest_close", "closing the chest plays the chest sound", 2, pos)

        # ---- furnace: put it in slot 8, place it, cook iron ore ---------
        pos = len(log_text())
        m.qmp.chord("8")
        time.sleep(0.3)
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory opened", 6, pos)
        time.sleep(0.3)
        picked = False
        for cy in (384, 420, 456):
            for cx in tuple(521 + 36 * c for c in range(9)):
                prev = len(log_text())
                m.click(cx, cy)
                time.sleep(0.3)
                if "hotbar selected Four" in log_text()[prev:]:
                    picked = True
                    break
            if picked:
                break
        if picked:
            print("PASS: furnace moved to hotbar slot 8")
        else:
            fail("furnace moved to hotbar slot 8")
        m.qmp.chord("e")
        wait_for(r"wincraft: inventory closed", 6, pos)
        time.sleep(0.3)
        # Look away from the chest we just used, then place the furnace.
        # A right click that lands on an existing block opens its screen
        # instead: close it and turn further before trying again.
        m.move_rel(120, -40)
        time.sleep(0.35)
        placed = False
        for attempt in range(7):
            prev = len(log_text())
            m.qmp.button("right", True)
            time.sleep(0.12)
            m.qmp.button("right", False)
            time.sleep(0.45)
            new = log_text()[prev:]
            if "block placed" in new:
                placed = True
                break
            if "opened" in new:
                m.qmp.chord("e")
                time.sleep(0.45)
            m.move_rel(120, 0)
            time.sleep(0.35)
        if placed:
            print("PASS: right click places the furnace")
        else:
            fail("right click places the furnace")
        time.sleep(0.5)
        opened = False
        pos = len(log_text())
        for attempt in range(4):
            prev = len(log_text())
            m.qmp.button("right", True)
            time.sleep(0.12)
            m.qmp.button("right", False)
            try:
                wait_for(r"wincraft: furnace opened", 1.8, prev)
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
            pos = len(log_text())
            time.sleep(0.4)
            prev = len(log_text())
            got_ore = got_fuel = False
            for sweep in range(3):
                if got_ore and got_fuel:
                    break
                for cy in (287, 327, 367):
                    for cx in (536, 576, 616, 656, 696):
                        if got_ore and got_fuel:
                            break
                        m.click(cx, cy)
                        time.sleep(0.3)
                        new = log_text()[prev:]
                        if "furnace deposit" in new:
                            got_ore = True      # any smeltable input fills the furnace
                        if "furnace fuel Charbon" in new:
                            got_fuel = True
            if got_ore:
                print("PASS: furnace takes smeltable input")
            else:
                fail("furnace takes smeltable input")
            if got_fuel:
                print("PASS: furnace takes coal as fuel")
            else:
                fail("furnace takes coal as fuel")
            m.shot("/tmp/wc-b8-furnace.ppm")
            m.qmp.chord("e")
            wait_for(r"wincraft: inventory closed", 6, pos)
            check(r"wincraft: furnace smelted (Lingot de fer|Verre|Pierre)",
                  "furnace cooks the loaded ore, sand or cobblestone", 8, pos)


    # ---- torch: place one and check its block light --------------------
    pos = len(log_text())
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 6, pos)
    time.sleep(0.3)
    picked = False
    for cy in (384, 420, 456):
        for cx in tuple(521 + 36 * c for c in range(9)):
            prev = len(log_text())
            m.click(cx, cy)
            time.sleep(0.3)
            if "hotbar selected Torche" in log_text()[prev:]:
                picked = True
                break
        if picked:
            break
    if picked:
        print("PASS: torch selected in the hotbar")
    else:
        fail("torch selected in the hotbar")
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    m.move_rel(60, 140)   # look down at the ground
    time.sleep(0.35)
    torched = False
    tpos = len(log_text())
    for attempt in range(8):
        prev = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.12)
        m.qmp.button("right", False)
        time.sleep(0.45)
        new = log_text()[prev:]
        if "block placed 22" in new:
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

    # ---- door: select it in slot 7, place it, open and close it --------
    pos = len(log_text())
    m.qmp.chord("7")
    time.sleep(0.3)
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory opened", 6, pos)
    time.sleep(0.3)
    picked = False
    for cy in (384, 420, 456):
        for cx in tuple(521 + 36 * c for c in range(9)):
            prev = len(log_text())
            m.click(cx, cy)
            time.sleep(0.3)
            if "hotbar selected Porte" in log_text()[prev:]:
                picked = True
                break
        if picked:
            break
    if picked:
        print("PASS: door selected in the hotbar")
    else:
        fail("door selected in the hotbar")
    m.qmp.chord("e")
    wait_for(r"wincraft: inventory closed", 6, pos)
    m.move_rel(80, 30)
    time.sleep(0.35)
    doored = False
    dpos = len(log_text())
    for attempt in range(10):
        prev = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.12)
        m.qmp.button("right", False)
        time.sleep(0.45)
        new = log_text()[prev:]
        if "block placed 41" in new:
            doored = True
            dpos = prev
            break
        if "opened" in new:
            close_overlay(m)
            m.move_rel(3, 0)     # consume the pointer recenter after closing a screen
            time.sleep(0.25)
        m.move_rel(130, 50 if attempt % 2 else -30)
        time.sleep(0.4)
    close_overlay(m)
    if doored:
        print("PASS: right click places a door")
    else:
        fail("right click places a door")
    time.sleep(0.4)
    pos = len(log_text())
    m.qmp.button("right", True)
    time.sleep(0.12)
    m.qmp.button("right", False)
    if check(r"wincraft: door opened", "right click opens the door", 5, pos):
        check(r"wincraft: sfx door_open", "opening the door plays the door sound", 2, pos)
        time.sleep(0.5)
        m.shot("/tmp/wc-b8-door.ppm")
        pos = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.12)
        m.qmp.button("right", False)
        if check(r"wincraft: door closed", "right click closes the door again", 5, pos):
            check(r"wincraft: sfx door_close", "closing the door plays the door sound", 2, pos)
            m.move_rel(0, -95)    # raise the view: see the closed door from the side
            time.sleep(0.5)
            m.shot("/tmp/wc-b8-doorview.ppm")

    # ---- pause, save, back to title, reload ----------------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen", 6, pos)
    time.sleep(0.4)
    m.shot("/tmp/wc-b8-pause.ppm")
    m.click(512, 340)  # Sauvegarder
    ok_save = check(r"wincraft: saved /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+",
                    "pause saves the full world state in /Users/user/WinCraft", 8, pos)
    saved = {}
    if ok_save:
        ms = wait_for(r"wincraft: saved /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+", 4, pos)
        saved = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", ms.group(0))}
        print("saved:", saved)
        if saved.get("edits", 0) > 0 and saved.get("inv", 0) > 0 and saved.get("chest", 0) > 0 and saved.get("smelted", 0) > 0:
            print("PASS: save holds blocks, inventory, chest and furnace")
        else:
            fail("incomplete save state: %r" % saved)
    m.click(512, 436)  # Retour au titre
    check(r"wincraft: title\n", "back to the title screen", 6, pos)
    time.sleep(0.5)
    m.click(512, 333)  # Solo again -> loads the save
    ok_load = check(r"wincraft: loaded /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+",
                    "Solo reloads the saved world", 8, pos)
    if ok_load and saved:
        ml = wait_for(r"wincraft: loaded /Users/user/WinCraft/world.wcd edits=\d+ inv=\d+ chest=\d+ smelted=\d+", 4, pos)
        loaded = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", ml.group(0))}
        print("loaded:", loaded)
        same = all(loaded.get(k) == saved.get(k) for k in ("edits", "inv", "chest", "smelted"))
        if same:
            print("PASS: reload restores the exact blocks, inventory, chest and furnace")
        else:
            fail("reload differs from save: %r vs %r" % (saved, loaded))
    check(r"wincraft: world loaded", "saved world restored")

    # ---- options from the pause menu, F11 fullscreen -------------------
    pos = len(log_text())
    m.qmp.chord("esc")
    wait_for(r"wincraft: pause", 6, pos)
    m.click(512, 388)  # Options
    check(r"wincraft: options opened", "options reachable from pause", 6, pos)
    m.click(512, 501)  # Retour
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

    # ---- night, hostile/passive mobs -----------------------------------
    pos = len(log_text())
    if check(r"wincraft: night", "day/night cycle reaches night", 70, pos):
        time.sleep(4.5)
        m.shot("/tmp/wc-b8-night.ppm")
        txt = log_text()[pos:]
        spawns = re.findall(r"wincraft: mob spawn (\w+)", txt)
        hostile = [n for n in spawns if n in ("creeper", "zombie", "skeleton", "spider")]
        if hostile or spawns:
            print("PASS: mobs spawned (%s)" % ", ".join(sorted(set(spawns))))
        else:
            fail("no mob spawned around nightfall")
        fps_n = fps_values(txt)
        if fps_n and max(fps_n) >= 20:
            print("PASS: night frame rate >= 20 fps (max %d)" % max(fps_n))
        elif fps_n:
            fail("night frame rate below 20 fps: %r" % fps_n)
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

    # ---- quit from pause, then launch from the Start menu --------------
    pos = len(log_text())
    m.qmp.chord("esc")
    wait_for(r"wincraft: pause", 6, pos)
    m.click(512, 436)  # Retour au titre
    wait_for(r"wincraft: title\n", 8, pos)
    time.sleep(0.6)
    m.click(512, 429)  # Quitter
    check(r"wm: window closed", "Quitter closes the WinCraft window", 8, pos)
    check(r"wincraft: closed", "WinCraft closes cleanly")
    check(r"wincraft: saved", "closing saves the world")
    time.sleep(0.6)

    # Start menu: open, search "wincraft", Enter
    pos = len(log_text())
    m.click(14, 744)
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
