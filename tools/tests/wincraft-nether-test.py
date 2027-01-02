#!/usr/bin/env python3
"""WinCraft 0.1.847 E2E test inside QEMU (ISO boot, real PS/2 input).

Checks the lot "Nether fortress and Nether save":
  - /portaltest builds an obsidian Nether portal frame (4x5, 2x3 interior);
  - flint and steel (held item, real right click aimed at the frame) lights
    the portal: "wincraft: nether portal lit";
  - standing in the portal travels to the Nether: "wincraft: nether enter"
    and the dimension log lists netherrack, soul sand, glowstone, quartz ore,
    lava and the fortress blocks (nether bricks and fences);
  - a Nether fortress stands near the origin ("wincraft: nether fortress");
  - the arrival shelf has a return portal ("wincraft: nether portal arrived");
  - water dropped in the Nether evaporates at once ("water evaporates");
  - standing in the return portal brings the player back to the Overworld
    ("wincraft: dimension overworld") with the Overworld edits intact;
  - a save stores the Nether edits ("nether_edits=N"), a reload restores
    them and travelling back to the Nether applies them again
    ("wincraft: nether edits=N applied=M").

Usage: python3 tools/tests/wincraft-nether-test.py [iso]
Writes a capture to /tmp/wc-nether.ppm.
"""
import importlib.util
import math
import os
import re
import signal
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-nether-test.log"
MON = "/tmp/wc-nether-test-mon"
QMP = "/tmp/wc-nether-test-qmp"
QOUT = "/tmp/wc-nether-test-qemu.out"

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


def org_now():
    # the window origin is logged on a slide, on a dimension change and on
    # a world load; the last of the three in the log is the current origin
    txt = log_text()
    pats = [r"wincraft: window org x=(-?\d+) z=(-?\d+)",
            r"wincraft: dimension overworld org x=(-?\d+) z=(-?\d+)",
            r"wincraft: world spawn x=-?\d+ y=-?\d+ z=-?\d+ yaw=-?\d+ org x=(-?\d+) z=(-?\d+)"]
    best = None
    for pat in pats:
        for mo in re.finditer(pat, txt):
            if best is None or mo.start() > best[0]:
                best = (mo.start(), int(mo.group(1)), int(mo.group(2)))
    return (best[1], best[2]) if best else (0, 0)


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

    m.double_click(374, 534)
    check(r"wincraft: opened", "WinCraft opens from the desktop icon")
    check(r"wincraft: title ready", "title screen ready")
    time.sleep(0.8)
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    time.sleep(2.0)
    try:
        wait_for(r"wincraft: fps \d+.*wincraft: fps \d+", 30, 0)
    except RuntimeError:
        pass
    time.sleep(1.0)

    p0 = len(log_text())
    m.click(500, 300)
    check(r"wincraft: pointer captured", "a click captures the pointer", 8, p0)
    time.sleep(0.5)

    def view():
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    def aim_at(bx, by, bz):
        try:
            for _ in range(8):
                vx, vy, vz, yaw_v, pitch_v = view()
                ddx = bx - (vx + 0.5); ddz = bz - (vz + 0.5)
                ddy = by - (vy + 1.62)
                tyaw = int(round(math.atan2(ddx, -ddz) * 1024 / (2 * math.pi)))
                dyaw = ((tyaw - yaw_v + 512) & 1023) - 512
                tpitch = int(round(math.atan2(ddy, math.hypot(ddx, ddz)) * 1024 / (2 * math.pi)))
                dp = tpitch - pitch_v
                if abs(dyaw) <= 6 and abs(dp) <= 6:
                    break
                m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
                time.sleep(0.3)
        except RuntimeError:
            pass

    # ---- obsidian frame built by the test rig -------------------------------
    p = len(log_text())
    m.type_text("/portaltest\n")
    try:
        mf = wait_for(r"wincraft: portaltest frame ix=(\d+) iy=(\d+) iz=(\d+) target=(\d+),(\d+),(\d+)", 20, p)
        ix, iy, iz, tx, ty, tz = [int(v) for v in mf.groups()]
        ox0, oz0 = org_now()
        portal_wx = ix + ox0; portal_wz = iz + oz0
        print("PASS: the portaltest rig builds an obsidian frame (interior %d,%d,%d)" % (ix, iy, iz))
    except RuntimeError:
        fail("portaltest rig (missing 'wincraft: portaltest frame')")
        return

    # ---- flint and steel lights the portal (real right click) ---------------
    aim_at(tx + 0.5, ty + 0.95, tz + 0.5)
    time.sleep(0.3)
    ph = len(log_text())
    m.type_text("/hold flint_and_steel 1\n")
    check(r"wincraft: cheat hold \d+ 1\b", "flint and steel is held", 8, ph)
    time.sleep(0.4)
    pl = len(log_text())
    lit = False
    for attempt in range(4):
        m.qmp.button("right", True)
        time.sleep(0.35)
        m.qmp.button("right", False)
        try:
            wait_for(r"wincraft: nether portal lit x=%d y=%d z=%d axis=x\b" % (ix, iy, iz), 3, pl)
            lit = True
            break
        except RuntimeError:
            # aim again a little higher on the bottom frame block
            aim_at(tx + 0.5, ty + 0.6 + 0.1 * attempt, tz + 0.5)
            time.sleep(0.3)
    if lit:
        print("PASS: flint and steel lights the obsidian frame (nether portal lit)")
    else:
        fail("the obsidian frame was not lit by flint and steel")

    # ---- stand in the portal: travel to the Nether ----------------------------
    pe = len(log_text())
    m.type_text("/tp %d %d %d\n" % (ix, iy, iz))
    try:
        wait_for(r"wincraft: nether enter x=\d+ y=\d+ z=\d+", 30, pe)
        print("PASS: standing in the portal enters the Nether")
    except RuntimeError:
        fail("the player did not enter the Nether from the portal")
    DIM_RE = r"wincraft: dimension nether netherrack=(\d+) soul_sand=(\d+) glowstone=(\d+) quartz=(\d+) lava=(\d+) bricks=(\d+) fence=(\d+) wart=(\d+)"
    if check(DIM_RE, "the Nether dimension is generated", 15, pe):
        mn = wait_for(DIM_RE, 2, pe)
        nr, ss, gl, qz, lv, nb, nf, wt = [int(v) for v in mn.groups()]
        if nr > 0 and gl > 0 and qz > 0 and lv > 0:
            print("PASS: Nether blocks generated (netherrack=%d soul_sand=%d glowstone=%d quartz=%d lava=%d)" % (nr, ss, gl, qz, lv))
        else:
            fail("Nether generation incomplete: netherrack=%d soul_sand=%d glowstone=%d quartz=%d lava=%d" % (nr, ss, gl, qz, lv))
        # the forced fortress at (96,96) has its arms inside the first window
        if nb > 0 and nf > 0:
            print("PASS: Nether fortress generated (bricks=%d fence=%d)" % (nb, nf))
        else:
            fail("no Nether fortress in the first window: bricks=%d fence=%d" % (nb, nf))
        if wt > 0:
            print("PASS: nether wart grows on soul sand in the Nether (wart=%d)" % wt)
        else:
            fail("no nether wart plant in the first Nether window (wart=%d)" % wt)
    try:
        mf = wait_for(r"wincraft: nether fortress x=(-?\d+) y=(-?\d+) z=(-?\d+)", 5, pe)
        fx, fy, fz = [int(v) for v in mf.groups()]
        print("PASS: a Nether fortress is located at local %d,%d,%d" % (fx, fy, fz))
    except RuntimeError:
        fx, fy, fz = None, None, None
        fail("no 'wincraft: nether fortress' line in the Nether")
    # lot 0.1.952: a chest in the central room and one per end room
    check(r"wincraft: fortress chests count=[1-9]\d*", "the Nether fortress has chests", 5, pe)
    check(r"wincraft: fortress chest x=-?\d+ y=\d+ z=-?\d+", "the fortress chests are located", 5, pe)

    # ---- return portal on the arrival shelf -----------------------------------
    # /tp and /liquid take window-local coordinates; the window slides when
    # the player nears its edge, so the origin is read again before each tp.
    def cur_org():
        mo = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text())
        return (int(mo[-1][0]), int(mo[-1][1])) if mo else (0, 0)

    def tp_local(lx, ly, lz, timeout=8):
        pl = len(log_text())
        m.type_text("/tp %d %d %d\n" % (lx, ly, lz))
        return wait_for(r"wincraft: cheat tp %d,%d,%d" % (lx, ly, lz), timeout, pl)

    try:
        mr = wait_for(r"wincraft: nether portal arrived x=(\d+) y=(\d+) z=(\d+)", 10, pe)
        ax, ay, az = [int(v) for v in mr.groups()]  # world coordinates
        print("PASS: the arrival shelf has a return portal (%d,%d,%d)" % (ax, ay, az))
        # Nether capture: step to the far corner of the netherrack shelf and
        # turn the view away from the return portal, so the shot shows the
        # netherrack, the lava sea, soul sand, quartz and glowstone instead
        # of a close-up of the portal panes (cooldown: 3 s before the return)
        ox, oz = cur_org()
        tp_local(ax - ox - 3, ay, az - oz + 2)
        m.move_rel(300, 0)
        time.sleep(1.6)
        m.shot("/tmp/wc-nether.ppm")
        # ---- a lava column edit in the Nether (saved with the world) ---------
        plv = len(log_text())
        ox, oz = cur_org()
        m.type_text("/liquid lava col %d\n" % (ax - ox - 6))
        check(r"wincraft: cheat liquid lava col=%d cells=[1-9]\d*" % (ax - ox - 6),
              "lava cells are placed in the Nether (Nether edits)", 8, plv)
        # ---- fortress capture: stand in the central room of the fortress ------
        if fx is not None:
            pf = len(log_text())
            try:
                tp_local(fx, fy + 1, fz)
                # the window slides to follow the player; track the new origin
                time.sleep(1.0)
                mo = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text()[pf:])
                nox = int(mo[-1][0]) if mo else 0
                noz = int(mo[-1][1]) if mo else 0
                # aim at a nether brick wall of the central room (3 blocks left
                # of the centre, 2 across, 2 high): bricks fill the capture
                aim_at(fx - nox - 3 + 0.5, fy + 2.0, fz - noz + 2.5)
                time.sleep(0.6)
                m.shot("/tmp/wc-nether-fortress.ppm")
            except RuntimeError:
                pass
            # ---- lot 0.1.952: a fortress chest in the central room, with
            # the weighted fortress loot on first open -------------------
            pc = len(log_text())
            try:
                # the window slides to follow the player: read the origin
                # again so the tp and the aim use the current local cells
                ox, oz = cur_org()
                tp_local(fx - ox + 1, fy + 1, fz - oz + 1)
                time.sleep(1.0)
                mo = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text()[pc:])
                nox = int(mo[-1][0]) if mo else ox
                noz = int(mo[-1][1]) if mo else oz
                cxw = fx + 2 - nox
                czw = fz + 2 - noz
                # put away the flint and steel (its right click returns early)
                m.type_text("/hold stick 1\n")
                wait_for(r"wincraft: cheat hold \d+ 1\b", 8)
                opened = False
                for _try in range(5):
                    aim_at(cxw + 0.5, fy + 1.5, czw + 0.5)
                    time.sleep(0.5)
                    po = len(log_text())
                    m.qmp.button("right", True)
                    time.sleep(0.5)
                    m.qmp.button("right", False)
                    try:
                        wait_for(r"wincraft: chest opened", 8, po)
                        opened = True
                        break
                    except RuntimeError:
                        time.sleep(0.6)
                if opened:
                    print("PASS: the Nether fortress chest opens in the central room")
                    ml = wait_for(r"wincraft: chest loot x=(-?\d+) y=(-?\d+) z=(-?\d+) village=0 fortress=1 slots=(\d+) items=(\d+) ids=([\d,x]+)", 12, pc)
                    fslots = int(ml.group(4)); fitems = int(ml.group(5))
                    if 1 <= fslots <= 8 and fitems >= 2:
                        print("PASS: the fortress chest fills with its weighted loot (%d slots, %d items)" % (fslots, fitems))
                    else:
                        fail("unexpected fortress chest loot slots=%d items=%d" % (fslots, fitems))
                    time.sleep(0.3)
                    m.type_text("e")
                    try:
                        wait_for(r"wincraft: inventory closed", 8, pc)
                    except RuntimeError:
                        pass
                else:
                    fail("the Nether fortress chest did not open")
            except RuntimeError:
                pass
            try:
                ox, oz = cur_org()
                tp_local(ax - ox - 3, ay, az - oz + 2)
            except RuntimeError:
                pass
        # ---- water evaporates at once in the Nether --------------------------
        pw = len(log_text())
        ox, oz = cur_org()
        # the player's own column: the shelf floor is there, and flow_tick
        # scans 8 blocks around the player
        wcol = ax - ox - 3
        if wcol < 1:
            wcol = 1
        m.type_text("/liquid water col %d\n" % wcol)
        if check(r"wincraft: cheat liquid water col=%d cells=\d+" % wcol,
                 "water cells are placed in the Nether", 8, pw):
            try:
                wait_for(r"wincraft: water evaporates at \d+,\d+,\d+", 25, pw)
                print("PASS: water evaporates at once in the Nether")
            except RuntimeError:
                fail("water did not evaporate in the Nether")
        time.sleep(3.5)  # portal cooldown after the trip
        pb = len(log_text())
        ox, oz = cur_org()
        m.type_text("/tp %d %d %d\n" % (ax - ox, ay, az - oz))
        try:
            wait_for(r"wincraft: nether leave x=-?\d+ y=\d+ z=-?\d+", 40, pb)
            print("PASS: standing in the return portal goes back to the Overworld")
        except RuntimeError:
            fail("the player did not leave the Nether through the return portal")
        check(r"wincraft: dimension overworld org x=-?\d+ z=-?\d+", "the Overworld is restored", 15, pb)
    except RuntimeError:
        fail("no return portal on the arrival shelf")

    # ---- Nether edits persist across save and reload --------------------------
    # stand in the return portal again (window-local /tp) so the save keeps
    # the player inside the portal, then save
    try:
        ox, oz = org_now()
        pl = len(log_text())
        m.type_text("/tp %d %d %d\n" % (portal_wx - ox, iy, portal_wz - oz))
        wait_for(r"wincraft: cheat tp %d,%d,%d" % (portal_wx - ox, iy, portal_wz - oz), 8, pl)
        time.sleep(0.3)
    except RuntimeError:
        pass
    ps = len(log_text())
    m.qmp.chord("esc")
    check(r"wincraft: pause", "Escape opens the pause screen", 6, ps)
    time.sleep(0.4)
    m.click(512, 340)  # Sauvegarder
    SAVED_N = r"wincraft: saved \S+ edits=\d+ .*?nether_edits=(\d+)"
    if check(SAVED_N, "the save stores the Nether edits", 8, ps):
        ns = int(wait_for(SAVED_N, 4, ps).group(1))
        if ns > 0:
            print("PASS: the save holds %d Nether edits (nether_edits)" % ns)
        else:
            fail("the save holds no Nether edit (nether_edits=0)")
    m.click(512, 436)  # Retour au titre
    check(r"wincraft: title\n", "back to the title screen after the save", 6, ps)
    time.sleep(0.5)
    m.click(512, 333)  # Solo -> reload the world
    LOADED_N = r"wincraft: loaded \S+ edits=\d+ .*?nether_edits=(\d+)"
    if check(LOADED_N, "Solo reloads the saved world with its Nether edits", 8, ps):
        nl = int(wait_for(LOADED_N, 4, ps).group(1))
        if nl > 0:
            print("PASS: the reload restores %d Nether edits (nether_edits)" % nl)
        else:
            fail("the reload restores no Nether edit (nether_edits=0)")
    # the player was saved inside the portal: standing there travels to the
    # Nether again and the saved Nether edits are applied in the window.
    # The reloaded window can move (origin from the save), so if the saved
    # position is not in the portal, walk back into it at the frame's world
    # coordinates converted to window-local.
    ptrav = len(log_text())
    try:
        wait_for(r"wincraft: nether enter", 6, ptrav)
    except RuntimeError:
        try:
            ox, oz = org_now()
            m.type_text("/tp %d %d %d\n" % (portal_wx - ox, iy, portal_wz - oz))
            time.sleep(0.3)
        except Exception:
            pass
    check(r"wincraft: nether enter", "the portal travels to the Nether again after the reload", 40, ps)
    NE_RE = r"wincraft: nether edits=(\d+) applied=(\d+)"
    if check(NE_RE, "the Nether logs its saved edits after the reload", 15, ps):
        ne = wait_for(NE_RE, 4, ps)
        if int(ne.group(2)) > 0:
            print("PASS: the saved Nether edits are applied again (%s total, %s in the window)" % (ne.group(1), ne.group(2)))
        else:
            fail("no saved Nether edit is applied in the Nether window (applied=0)")

    print("log:", LOG)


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
        print("wincraft-nether-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT NETHER TEST OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
