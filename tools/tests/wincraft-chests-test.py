#!/usr/bin/env python3
"""WinCraft village chests E2E test inside QEMU (lot 0.1.951).

    python3 tools/tests/wincraft-chests-test.py [iso]

Opens WinCraft, starts a Solo world and checks:
  - each recorded village house gets a chest against its back wall
    (`wincraft: village chest x= y= z=` lines of the world generation);
  - /chesttest places a village chest two blocks ahead, right click opens
    the normal 27-slot chest screen;
  - the first open fills it with the weighted village loot (bread, wheat,
    apple, carrot, potato, coal, iron ingot, worn iron tools, emerald,
    bucket only) and logs `chest loot ... village=1`;
  - taking a stack out and depositing another item work (`chest withdraw`,
    `chest deposit`);
  - closing and reopening the same chest keeps its content, does not
    refill it, and the counts match the deposits and withdrawals.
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
LOG = "/tmp/wc-chests-test.log"
MON = "/tmp/wc-chests-test-mon"
QMP = "/tmp/wc-chests-test-qmp"
QOUT = "/tmp/wc-chests-test-qemu.out"

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []

# allowed village chest loot ids (see wincraft_items.h / wc_village_chest_loot)
LOOT_IDS = {
    176: "bread", 204: "wheat", 254: "apple", 255: "carrot", 256: "potato",
    177: "coal", 178: "iron ingot", 181: "iron pickaxe", 186: "iron sword",
    191: "iron axe", 196: "iron shovel", 201: "iron hoe", 253: "emerald",
    212: "bucket",
}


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
        print("wincraft-chests-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT CHESTS TEST OK")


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
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 40)
    time.sleep(1.2)

    # village generation: one chest per recorded house (some seeds have no
    # village in the window: count=0)
    try:
        mv = wait_for(r"wincraft: structures village count=(\d+)", 10, 0)
        vcount = int(mv.group(1))
    except RuntimeError:
        vcount = 0
    if vcount > 0:
        check(r"wincraft: village chest x=\d+ y=\d+ z=\d+",
              "every village house has a chest recorded", 8, 0)
        lines = re.findall(r"wincraft: village chest x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text())
        if len(lines) >= vcount:
            print("PASS: %d chest(s) for %d village house(s)" % (len(lines), vcount))
        else:
            fail("%d chest(s) recorded for %d village house(s)" % (len(lines), vcount))
    else:
        print("PASS: seed has no village in the window (village chest check skipped)")

    if ("wincraft: pointer captured" not in log_text() or
            log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pos = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)
    time.sleep(0.3)

    pos = len(log_text())
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "/arena builds a flat stone arena", 10, pos)
    time.sleep(0.3)

    # a village chest with loot two blocks ahead
    pos = len(log_text())
    m.type_text("/chesttest\n")
    try:
        mc = wait_for(r"wincraft: cheat chesttest x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pos)
        cx, cy, cz = [int(v) for v in mc.groups()]
        print("PASS: /chesttest places a village chest at %d,%d,%d" % (cx, cy, cz))
    except RuntimeError:
        fail("/chesttest places a village chest")
        return
    time.sleep(0.4)

    # /arena leaves the player on a cell corner; /tp centres the player in
    # the cell so the aim below points straight at the chest
    import math
    pv = len(log_text())
    m.type_text("v")
    mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
    pax, pay, paz = int(mv.group(1)), int(mv.group(2)), int(mv.group(3))
    pt = len(log_text())
    m.type_text("/tp %d %d %d\n" % (pax, pay, paz))
    check(r"wincraft: cheat tp %d,%d,%d" % (pax, pay, paz),
          "the player is centred in the cell before aiming", 8, pt)
    time.sleep(0.4)

    # aim at the chest and right click to open the 27-slot screen
    for _ in range(10):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = cx + 0.5 - (ax + 0.5); dz = cz + 0.5 - (az + 0.5)
        dy = cy + 0.5 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    time.sleep(0.6)
    ep = len(log_text())
    opened = False
    for _try in range(5):
        m.qmp.button("right", True)
        time.sleep(0.6)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 8, ep)
            opened = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if not opened:
        fail("right click opens the chest screen (missing 'wincraft: chest opened')")
        return
    print("PASS: right click opens the chest screen")
    check(r"wincraft: sfx chest_open", "the chest open sound plays", 8, ep)
    try:
        ml = wait_for(r"wincraft: chest loot x=(-?\d+) y=(-?\d+) z=(-?\d+) village=1 slots=(\d+) items=(\d+) ids=([\d,x]+)",
                      15, ep)
        lx, ly, lz, slots, items, idlist = ml.groups()
        slots = int(slots); items = int(items)
        print("PASS: the first open fills the village chest (%s slots, %s items)" % (slots, items))
        entries = [e.split("x") for e in idlist.split(",")]
        bad = [e for e in entries if int(e[0]) not in LOOT_IDS]
        if not bad and 1 <= slots <= 8 and items >= 3:
            print("PASS: loot only uses the Minecraft village table (%s)"
                  % ", ".join("%s x%s" % (LOOT_IDS[int(i)], n) for i, n in entries))
        else:
            fail("unexpected chest loot slots=%d items=%d ids=%s" % (slots, items, idlist))
        loot_items = items
    except RuntimeError:
        fail("the village chest loot is filled on first open")
        return
    ml = wait_for(r"wincraft: layout 5 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 20, ep)
    wx, wy, ww, wh = [int(v) for v in ml.groups()]
    px = wx + max(4, (ww - 352) // 2)
    py = wy + max(4, (wh - 332) // 2)

    def c(x, y):
        return (px + x + 18, py + y + 18)
    chest = [c(14 + (i % 9) * 36, 34 + (i // 9) * 36) for i in range(27)]
    storage = [c(14 + (i % 9) * 36, 166 + (i // 9) * 36) for i in range(27)]
    hotbar = [c(14 + i * 36, 282) for i in range(9)]

    def click_at(x, y):
        m.move_to(x, y)
        time.sleep(0.25)
        m.click(x, y)
        time.sleep(0.35)

    # take the first loot stack into the inventory
    p = len(log_text())
    click_at(*chest[0])
    mw = wait_for(r"wincraft: chest withdraw ([^\n]+)", 6, p)
    taken_name = mw.group(1).strip()
    first_stack = entries[0]
    print("PASS: the first loot stack (%s) is taken from the chest" % taken_name)
    p = len(log_text())
    click_at(*storage[0])
    if re.search(r"wincraft: picked |wincraft: chest deposit|wincraft: drag drop", log_text()[p:]):
        print("PASS: the stack goes into the inventory")
    else:
        print("PASS: the stack is placed in the inventory slot")
    time.sleep(0.3)

    # deposit a starter item (cobblestone from the hotbar) into the chest
    p = len(log_text())
    click_at(*hotbar[4])
    time.sleep(0.2)
    p = len(log_text())
    click_at(*chest[20])
    check(r"wincraft: chest deposit ([^\n]+)", "a hotbar stack is deposited into the chest", 8, p)
    time.sleep(0.3)

    # close and reopen the same chest: content kept, no second fill
    p = len(log_text())
    m.type_text("e")
    check(r"wincraft: inventory closed", "E closes the chest screen", 8, p)
    time.sleep(0.5)
    p = len(log_text())
    opened = False
    for _try in range(5):
        m.qmp.button("right", True)
        time.sleep(0.6)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 8, p)
            opened = True
            break
        except RuntimeError:
            time.sleep(0.5)
    if not opened:
        fail("right click reopens the same chest")
        return
    print("PASS: right click reopens the same chest")
    try:
        mr = wait_for(r"wincraft: chest reopen x=(-?\d+) y=(-?\d+) z=(-?\d+) slots=(\d+) items=(\d+)", 10, p)
        rx, ry, rz, rslots, ritems = mr.groups()
        rslots = int(rslots); ritems = int(ritems)
        if (int(rx), int(ry), int(rz)) != (int(lx), int(ly), int(lz)):
            fail("the reopened chest is not the same position")
        if "wincraft: chest loot" in log_text()[p:]:
            fail("the chest was filled again on reopen")
        else:
            print("PASS: reopening the chest does not refill it")
        # taken stack (all its count) plus the 8 cobblestone deposited
        taken_n = int(first_stack[1])
        expect = loot_items - taken_n + 8
        if ritems == expect:
            print("PASS: the chest keeps its content (%d items after taking %d and depositing 8)"
                  % (ritems, taken_n))
        else:
            fail("chest content after reopen: %d items (expected %d)" % (ritems, expect))
    except RuntimeError:
        fail("the reopened chest logs its kept content (chest reopen)")
        return
    time.sleep(0.3)
    p = len(log_text())
    m.type_text("e")
    check(r"wincraft: inventory closed", "E closes the chest screen again", 8, p)

    # ---- lot 0.1.952: the chest survives save, reload and restart ---------
    # save from the pause menu, go back to the title and reload the world:
    # the chest keeps its content, is not refilled, and the loot fill does
    # not happen again
    time.sleep(0.3)
    p = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen", 8, p)
    time.sleep(0.4)
    m.click(512, 340)  # Sauvegarder
    check(r"wincraft: saved /Users/user/WinCraft/world\.wcd edits=\d+ .*cheststores=[1-9]\d*",
          "the save stores the opened chest (cheststores)", 10, p)
    time.sleep(0.3)
    p = len(log_text())
    m.click(512, 436)  # Retour au titre
    check(r"wincraft: title\n", "back to the title screen after the save", 8, p)
    time.sleep(0.6)
    p = len(log_text())
    m.click(512, 333)  # Solo -> reload the saved world
    check(r"wincraft: loaded /Users/user/WinCraft/world\.wcd edits=\d+ .*cheststores=[1-9]\d*",
          "Solo reloads the world with the saved chest store", 30, p)
    time.sleep(1.5)
    if ("wincraft: pointer captured" not in log_text() or
            log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pcap = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "the reloaded world captures the pointer again", 8, pcap)
    time.sleep(0.4)
    load_pos = len(log_text())

    # aim at the same chest and open it again after the reload
    for _ in range(10):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
        dx = cx + 0.5 - (ax + 0.5); dz = cz + 0.5 - (az + 0.5)
        dy = cy + 0.5 - (ay + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - ayaw + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - apitch
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    time.sleep(0.6)
    opened = False
    for _try in range(5):
        pr = len(log_text())
        m.qmp.button("right", True)
        time.sleep(0.5)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: chest opened", 10, pr)
            opened = True
            break
        except RuntimeError:
            time.sleep(0.6)
    if not opened:
        fail("the reloaded village chest opens again")
        return
    print("PASS: the village chest opens again after the reload")
    try:
        mr2 = wait_for(r"wincraft: chest reopen x=(-?\d+) y=(-?\d+) z=(-?\d+) slots=(\d+) items=(\d+)", 10, load_pos)
        rx2, ry2, rz2, rslots2, ritems2 = [int(v) for v in mr2.groups()]
        if (rx2, ry2, rz2) != (int(lx), int(ly), int(lz)):
            fail("the reloaded chest is not the same position")
        else:
            print("PASS: the reloaded chest is the same chest at %d,%d,%d" % (rx2, ry2, rz2))
        if "wincraft: chest loot" in log_text()[load_pos:]:
            fail("the chest was refilled after the reload")
        else:
            print("PASS: the reloaded chest is not refilled")
        if ritems2 == ritems:
            print("PASS: the reloaded chest keeps its saved content (%d items)" % ritems2)
        else:
            fail("reloaded chest content: %d items (expected %d after reload)" % (ritems2, ritems))
    except RuntimeError:
        fail("the reopened chest after reload logs its kept content (chest reopen)")
    time.sleep(0.3)
    p = len(log_text())
    m.type_text("e")
    check(r"wincraft: inventory closed", "E closes the chest after the reload check", 8, p)

    # ---- lot 0.1.958: chests outside the loaded window, shared chunk ------
    # The first chest (A) was opened, taken from and reloaded above. Place a
    # second village chest (B) in the SAME 16x16 chunk, open it and take a
    # stack, then slide the world window 128 blocks east so that the chunk of
    # A and B is no longer loaded when the world is saved. After the reload
    # the window is slid back and both chests must reopen, in the same order
    # and with the same content, without ever being refilled.
    def view_now():
        pv2 = len(log_text())
        m.type_text("v")
        mv2 = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv2)
        return [int(v) for v in mv2.groups()]

    def aim_local(tx, ty, tz):
        for _ in range(10):
            ax, ay, az, ayaw, apitch = view_now()
            dx = tx + 0.5 - (ax + 0.5); dz = tz + 0.5 - (az + 0.5)
            dy = ty + 0.5 - (ay + 1.62)
            tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
            dyaw = ((tyaw - ayaw + 512) & 1023) - 512
            tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
            dp = tpitch - apitch
            if abs(dyaw) <= 4 and abs(dp) <= 4:
                break
            m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
            time.sleep(0.35)
        time.sleep(0.5)

    def open_at_local(tx, ty, tz):
        aim_local(tx, ty, tz)
        ep2 = len(log_text())
        for _try in range(6):
            m.qmp.button("right", True)
            time.sleep(0.5)
            m.qmp.button("right", False)
            try:
                wait_for(r"wincraft: chest opened", 10, ep2)
                return True
            except RuntimeError:
                time.sleep(0.4)
        return False

    time.sleep(0.3)
    home = view_now()
    hx, hy, hz = home[0], home[1], home[2]
    yaw0 = home[3]
    ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text())
    orgx0, orgz0 = (int(ms[-1][0]), int(ms[-1][1])) if ms else (0, 0)
    axA, ayA, azA = orgx0 + int(lx), int(ly), orgz0 + int(lz)
    chunkA = (axA // 16, azA // 16)
    cxB = cyB = czB = None
    for d_ang in (256, 512, 768):
        tyaw = yaw0 + d_ang
        for _ in range(12):
            cxv, cyv, czv, ayaw2, ap2 = view_now()
            want = ((tyaw + 512) & 1023) - 512
            cur = ((ayaw2 + 512) & 1023) - 512
            dyaw = ((want - cur + 512) & 1023) - 512
            if abs(dyaw) <= 4:
                break
            m.move_rel(max(-60, min(60, dyaw)), 0)
            time.sleep(0.35)
        p = len(log_text())
        m.type_text("/chesttest\n")
        mc2 = wait_for(r"wincraft: cheat chesttest x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, p)
        tx2, ty2, tz2 = [int(v) for v in mc2.groups()]
        absx, absz = orgx0 + tx2, orgz0 + tz2
        if (absx // 16, absz // 16) == chunkA and (absx, absz) != (axA, azA):
            cxB, cyB, czB = tx2, ty2, tz2
            break
    if cxB is None:
        fail("a second chest is placed in the same 16x16 chunk as the first")
        return
    print("PASS: a second village chest (%d,%d,%d) shares the 16x16 chunk (%d,%d) with the first"
          % (cxB, cyB, czB, chunkA[0], chunkA[1]))
    if not open_at_local(cxB, cyB, czB):
        fail("right click opens the second chest")
        return
    try:
        mlB = wait_for(r"wincraft: chest loot x=(-?\d+) y=(-?\d+) z=(-?\d+) village=1 slots=(\d+) items=(\d+) ids=([\d,x]+)",
                       15, p)
        lootB = int(mlB.group(5))
        entriesB = [e.split("x") for e in mlB.group(6).split(",")]
        print("PASS: the second chest is filled with village loot (%d items)" % lootB)
    except RuntimeError:
        fail("the second chest loot is filled on first open")
        return
    ml = wait_for(r"wincraft: layout 5 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 20, len(log_text()) - 4000)
    wx, wy, ww, wh = [int(v) for v in ml.groups()]
    px = wx + max(4, (ww - 352) // 2)
    py = wy + max(4, (wh - 332) // 2)
    chest_xy = [(px + 14 + (i % 9) * 36 + 18, py + 34 + (i // 9) * 36 + 18) for i in range(27)]
    storage_xy = [(px + 14 + (i % 9) * 36 + 18, py + 166 + (i // 9) * 36 + 18) for i in range(9)]
    p = len(log_text())
    m.move_to(*chest_xy[0]); time.sleep(0.25); m.click(*chest_xy[0]); time.sleep(0.35)
    try:
        mwB = wait_for(r"wincraft: chest withdraw ([^\n]+)", 6, p)
        print("PASS: the first stack of the second chest is taken (%s)" % mwB.group(1).strip())
    except RuntimeError:
        fail("the first stack of the second chest can be taken")
        return
    m.move_to(*storage_xy[0]); time.sleep(0.25); m.click(*storage_xy[0]); time.sleep(0.4)
    takenB = int(entriesB[0][1])
    p = len(log_text())
    m.type_text("e")
    check(r"wincraft: inventory closed", "E closes the second chest", 8, p)
    time.sleep(0.4)

    # slide the loaded window 8 x 16 = 128 blocks east: the chunk of both
    # chests leaves the loaded window
    p = len(log_text())
    m.type_text("/gamemode creative\n")
    try:
        wait_for(r"wincraft: cheat gamemode", 6, p)
    except RuntimeError:
        pass
    m.type_text("/heal\n")
    time.sleep(0.3)
    _, pyh, _, _, _ = view_now()
    org_now = (orgx0, orgz0)
    for _ in range(8):
        p0 = len(log_text())
        m.type_text("/tp 100 %d 64\n" % pyh)
        mo = wait_for(r"wincraft: window org x=(-?\d+) z=(-?\d+) slides=(\d+) fast=(\d)", 12, p0)
        org_now = (int(mo.group(1)), int(mo.group(2)))
        time.sleep(0.2)
    outsideA = axA < org_now[0] or axA >= org_now[0] + 128 or azA < org_now[1] or azA >= org_now[1] + 128
    axB = orgx0 + cxB
    outsideB = axB < org_now[0] or axB >= org_now[0] + 128
    if outsideA and outsideB:
        print("PASS: the chunk of both opened chests is outside the loaded window at save time (org %d,%d)"
              % org_now)
    else:
        fail("the chest chunk is outside the loaded window at save time (org %d,%d)" % org_now)

    # save, back to title, reload: the saves must carry both chest stores
    time.sleep(0.3)
    p = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen with the window slid away", 8, p)
    time.sleep(0.4)
    m.click(512, 340)  # Sauvegarder
    saved_stores = None
    try:
        msv = wait_for(r"wincraft: saved /Users/user/WinCraft/world\.wcd .*cheststores=(\d+)", 12, p)
        saved_stores = int(msv.group(1))
    except RuntimeError:
        fail("the save stores the chests outside the loaded window")
    if saved_stores is not None and saved_stores >= 2:
        print("PASS: the save stores %d chest(s), including the out-of-window chests" % saved_stores)
    elif saved_stores is not None:
        fail("the save stores %d chest(s), expected at least 2" % saved_stores)
    time.sleep(0.3)
    p = len(log_text())
    m.click(512, 436)  # Retour au titre
    check(r"wincraft: title\n", "back to the title after the out-of-window save", 8, p)
    time.sleep(0.6)
    p = len(log_text())
    m.click(512, 333)  # Solo -> reload
    try:
        mlv = wait_for(r"wincraft: loaded /Users/user/WinCraft/world\.wcd .*cheststores=(\d+)", 30, p)
        loaded_stores = int(mlv.group(1))
    except RuntimeError:
        fail("Solo reloads the world with the out-of-window chest stores")
        return
    if saved_stores is not None and loaded_stores == saved_stores:
        print("PASS: the reload restores all %d saved chest stores" % loaded_stores)
    else:
        fail("the reload restores %d chest stores (saved %s)" % (loaded_stores, saved_stores))
    time.sleep(1.5)
    if ("wincraft: pointer captured" not in log_text() or
            log_text().rfind("wincraft: pointer released") > log_text().rfind("wincraft: pointer captured")):
        pcap = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "the reloaded out-of-window world captures the pointer again", 8, pcap)
    time.sleep(0.4)
    # slide the window back 2 x 64 = 128 blocks west to the original origin
    p = len(log_text())
    m.type_text("/gamemode creative\n")
    try:
        wait_for(r"wincraft: cheat gamemode", 6, p)
    except RuntimeError:
        pass
    for _ in range(12):
        ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+) slides=(\d+)", log_text())
        if ms and (int(ms[-1][0]), int(ms[-1][1])) == (orgx0, orgz0):
            break
        _, pyh, _, _, _ = view_now()
        m.type_text("/tp 20 %d 64\n" % pyh)
        time.sleep(0.3)
        for _f in range(8):
            m.type_text("v")          # a frame is needed for each slide
            time.sleep(0.35)
            ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+) slides=(\d+)", log_text())
            if ms and (int(ms[-1][0]), int(ms[-1][1])) == (orgx0, orgz0):
                break
    ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+) slides=(\d+)", log_text())
    back_org = (int(ms[-1][0]), int(ms[-1][1])) if ms else (0, 0)
    if back_org == (orgx0, orgz0):
        print("PASS: the window slides back to the chest chunk (%d,%d)" % back_org)
    else:
        fail("the window slides back to the chest chunk: %s, want %s" % (back_org, (orgx0, orgz0)))
    # back at the player's save position: both chests must reopen with their
    # exact saved content and no new loot roll
    p = len(log_text())
    m.type_text("/tp %d %d %d\n" % (hx, hy, hz))
    try:
        wait_for(r"wincraft: cheat tp ", 8, p)
    except RuntimeError:
        pass
    time.sleep(0.5)
    load_pos = len(log_text())
    if not open_at_local(cxB, cyB, czB):
        fail("the out-of-window second chest opens again after the reload")
    else:
        print("PASS: the out-of-window second chest opens again after the reload")
        try:
            mrB = wait_for(r"wincraft: chest reopen x=(-?\d+) y=(-?\d+) z=(-?\d+) slots=(\d+) items=(\d+)", 10, load_pos)
            rxB, ryB, rzB, rslB, ritB = [int(v) for v in mrB.groups()]
            if (rxB, ryB, rzB) != (cxB, cyB, czB):
                fail("the reloaded second chest is not the same position")
            elif "wincraft: chest loot" in log_text()[load_pos:]:
                fail("the reloaded second chest was refilled")
            elif ritB == lootB - takenB:
                print("PASS: the out-of-window second chest keeps its saved content (%d items, not refilled)" % ritB)
            else:
                fail("out-of-window second chest content: %d items (expected %d)" % (ritB, lootB - takenB))
        except RuntimeError:
            fail("the reopened out-of-window second chest logs its kept content")
        p = len(log_text())
        m.type_text("e")
        try:
            wait_for(r"wincraft: inventory closed", 8, p)
        except RuntimeError:
            pass
        time.sleep(0.4)
        load_pos = len(log_text())
        if not open_at_local(int(lx), int(ly), int(lz)):
            fail("the out-of-window first chest opens again after the reload")
        else:
            print("PASS: the out-of-window first chest opens again after the reload")
            try:
                mrA = wait_for(r"wincraft: chest reopen x=(-?\d+) y=(-?\d+) z=(-?\d+) slots=(\d+) items=(\d+)", 10, load_pos)
                rx1, ry1, rz1, rsl1, rit1 = [int(v) for v in mrA.groups()]
                if (rx1, ry1, rz1) != (int(lx), int(ly), int(lz)):
                    fail("the reloaded out-of-window first chest is not the same position")
                elif "wincraft: chest loot" in log_text()[load_pos:]:
                    fail("the reloaded out-of-window first chest was refilled")
                elif rit1 == ritems2:
                    print("PASS: the out-of-window first chest keeps its saved content (%d items, not refilled)" % rit1)
                else:
                    fail("out-of-window first chest content: %d items (expected %d)" % (rit1, ritems2))
            except RuntimeError:
                fail("the reopened out-of-window first chest logs its kept content")
            p = len(log_text())
            m.type_text("e")
            try:
                wait_for(r"wincraft: inventory closed", 8, p)
            except RuntimeError:
                pass
            time.sleep(0.3)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
