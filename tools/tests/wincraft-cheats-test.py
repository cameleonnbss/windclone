#!/usr/bin/env python3
"""WinCraft cheat commands E2E test inside QEMU (ISO boot, real PS/2 input).

    python3 tools/tests/wincraft-cheats-test.py [iso]

Opens WinCraft, starts a Solo world and types commands with T or '/'.
Checks the serial log written by the C engine (wincraft_cheats.h parser).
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
LOG = "/tmp/wc-cheat-test.log"
MON = "/tmp/wc-cheat-test-mon"
QMP = "/tmp/wc-cheat-test-qmp"
QOUT = "/tmp/wc-cheat-test-qemu.out"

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
        print("wincraft-cheats-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT CHEATS TEST OK")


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
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    time.sleep(1.5)

    # /mob spawns a mob right in front of the player (0.1.640)
    pos = len(log_text())
    m.type_text("/mob cow 2\n")
    check(r"wincraft: cheat mob cow dist=2", "/mob cow 2 spawns a cow 2 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn cow dist=2", "the cow spawn is logged", 5, pos)

    # T opens the cheat prompt (no leading slash needed).
    pos = len(log_text())
    m.type_text("t")
    check(r"wincraft: cheat open", "T opens the cheat prompt", 8, pos)
    m.type_text("give redstone 5\n")
    check(r"wincraft: cheat give 18 5\b", "/give redstone 5 adds 5 redstone ore", 8, pos)

    # lot 0.1.877: bow, arrow, string, feather; the bow fires an arrow
    pos = len(log_text())
    m.type_text("/give arrow 8\n")
    check(r"wincraft: cheat give 220 8\b", "/give arrow 8 adds 8 arrows", 8, pos)
    m.type_text("/give string 4\n")
    check(r"wincraft: cheat give 221 4\b", "/give string 4 adds 4 string", 8, pos)
    m.type_text("/give feather 4\n")
    check(r"wincraft: cheat give 222 4\b", "/give feather 4 adds 4 feathers", 8, pos)
    m.type_text("/mob villager 3\n")
    check(r"wincraft: mob spawn villager dist=3", "/mob villager 3 spawns a villager 3 blocks ahead", 8, pos)
    m.type_text("/hold bow 1\n")
    check(r"wincraft: cheat hold 219 1\b", "/hold bow 1 readies the bow in hand", 8, pos)
    txt = log_text()
    if ("wincraft: pointer captured" not in txt or
            txt.rfind("wincraft: pointer released") > txt.rfind("wincraft: pointer captured")):
        pos = len(log_text())
        m.click(512, 400)
        check(r"wincraft: pointer captured", "a click in the view captures the pointer", 8, pos)
    def aim_at(vx, vy, vz):
        import math
        for _ in range(8):
            pv = len(log_text())
            m.type_text("v")
            mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
            ax, ay, az, ayaw, apitch = [int(v) for v in mv.groups()]
            dx = vx + 0.5 - (ax + 0.5); dz = vz + 0.5 - (az + 0.5)
            dy = vy + 1.0 - (ay + 1.62)
            tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
            dyaw = ((tyaw - ayaw + 512) & 1023) - 512
            tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
            dp = tpitch - apitch
            if abs(dyaw) <= 4 and abs(dp) <= 4:
                break
            m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
            time.sleep(0.4)
        return ax, ay, az

    # rebuild the flat arena so the mobs of every test below spawn away
    # from the crowd built up around the bow target
    pos = len(log_text())
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "the arena is rebuilt for the melee tests", 8, pos)
    time.sleep(0.3)

    def turn_quarter():
        # turn the look 90 degrees (256 of 1024 units) so the next /mob
        # lands on its own cell, away from the previous test's mob
        for _ in range(5):
            m.move_rel(50, 0)
            time.sleep(0.12)
        time.sleep(0.4)

    def aim_horizon():
        # level the pitch toward the current heading (far point at eye height)
        import math
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        ax, ay, az, ayaw, _apitch = [int(v) for v in mv.groups()]
        sun = 1024.0 / (2 * math.pi)
        tx = ax + 8.0 * math.sin(ayaw / sun)
        tz = az - 8.0 * math.cos(ayaw / sun)
        aim_at(int(math.floor(tx)), ay - 0.3, int(math.floor(tz)))

    def spawn_flat(kind, dist):
        # spawn a mob near the player, turning to another heading when the
        # spawn cell is missing
        for attempt in range(8):
            if attempt == 4:
                m.type_text("/arena\n")
                time.sleep(0.4)
            turn_quarter()
            aim_horizon()
            pos = len(log_text())
            m.type_text("/mob %s %d\n" % (kind, dist))
            try:
                ms = wait_for(r"wincraft: mob spawn %s dist=%d x=(-?\d+) y=(-?\d+) z=(-?\d+) px=(-?\d+) py=(-?\d+) pz=(-?\d+)" % (kind, dist), 8, pos)
            except RuntimeError:
                continue
            sx, sy, sz, _px, ppy, _pz = [int(v) for v in ms.groups()]
            if abs(sy - ppy) <= 1:
                return sx, sy, sz
        return None

    pos = len(log_text())
    m.type_text("/arena\n")
    check(r"wincraft: cheat arena x=\d+ y=\d+ z=\d+ r=7", "/arena builds a flat stone arena", 8, pos)
    res = spawn_flat("villager", 2)  # close villager on level ground: aim at its body
    if res is not None:
        vx, vy, vz = res
        print("PASS: a villager stands 2 blocks ahead in the line of fire")
    else:
        fail("the villager spawn for the bow test")
        vx, vy, vz = 0, 0, 0
    import math
    for _ in range(8):
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 6, pv)
        px_v, py_v, pz_v, yaw_v, pitch_v = [int(v) for v in mv.groups()]
        dx = vx + 0.5 - (px_v + 0.5); dz = vz + 0.5 - (pz_v + 0.5)
        dy = vy + 1.0 - (py_v + 1.62)
        tyaw = int(round(math.atan2(dx, -dz) * 1024 / (2 * math.pi)))
        dyaw = ((tyaw - yaw_v + 512) & 1023) - 512
        tpitch = int(round(math.atan2(dy, math.hypot(dx, dz)) * 1024 / (2 * math.pi)))
        dp = tpitch - pitch_v
        if abs(dyaw) <= 4 and abs(dp) <= 4:
            break
        m.move_rel(max(-60, min(60, dyaw)), max(-60, min(60, -dp)))
        time.sleep(0.4)
    print("aim view: pos=%s yaw=%d pitch=%d target yaw=%d pitch=%d" %
          ((px_v, py_v, pz_v), yaw_v, pitch_v, tyaw, tpitch))
    bow_pos = len(log_text())
    m.qmp.button("right", True)
    t0 = time.time()
    while time.time() - t0 < 6.0 and "wincraft: bow draw" not in log_text()[bow_pos:]:
        time.sleep(0.1)
    time.sleep(1.2)
    m.qmp.button("right", False)
    check(r"wincraft: bow draw", "holding the right button draws the bow", 10, bow_pos)
    check(r"wincraft: bow shot charge=\d+ dmg=\d+", "releasing the right button fires an arrow", 15, bow_pos)
    check(r"wincraft: player arrow hit (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) dmg=\d+",
          "the arrow hits a mob in its path", 15, bow_pos)
    check(r"wincraft: mob hurt (?:villager|cow|pig|chicken|sheep|zombie|skeleton|spider|creeper) hp=\d+",
          "the mob loses health from the arrow", 8, bow_pos)

    check(r"wincraft: bow wear dura=383\b", "the shot wears the bow by one point (384 -> 383)", 5, bow_pos)

    # ---- lot 0.1.883: shears, shield, armor, critical hit, enchanting ------
    # shears on a sheep: one wool and one feather drop, the shears wear
    try:
        res = spawn_flat("sheep", 2)
        if res is None:
            raise RuntimeError("no sheep spawn")
        sx, sy, sz = res
        pos = len(log_text())
        m.type_text("/hold shears 1\n")
        check(r"wincraft: cheat hold \d+ 1\b", "/hold shears 1 readies the shears", 8, pos)
        aim_at(sx, sy, sz)
        sp = len(log_text())
        m.qmp.button("right", True); time.sleep(0.1); m.qmp.button("right", False)
        check(r"wincraft: sheared sheep drops wool=1 feather=1", "shears on a sheep drop wool and a feather", 8, sp)
    except RuntimeError:
        fail("the sheep for the shears test")

    # shield in hand blocks a skeleton arrow from the front
    pos = len(log_text())
    m.type_text("/hold shield 1\n")
    check(r"wincraft: cheat hold \d+ 1\b", "/hold shield 1 readies the shield", 8, pos)
    sp = len(log_text())
    try:
        turn_quarter()
        aim_horizon()
        pos = len(log_text())
        m.type_text("/mob skeleton 4\n")
        ms = wait_for(r"wincraft: mob spawn skeleton dist=4 x=(-?\d+) y=(-?\d+) z=(-?\d+)", 8, pos)
        kx, ky, kz = [int(v) for v in ms.groups()]
        aim_at(kx, ky, kz)
    except (RuntimeError, TypeError):
        fail("the skeleton for the shield test")
    check(r"wincraft: shield blocked arrow", "the shield blocks the skeleton arrow from the front", 15, sp)

    # iron armor: 15 points, the zombie hit drops from 3 to 1
    # night first: a test zombie must not burn in the sun before it strikes
    pos = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night keeps the armor test zombie alive", 8, pos)
    pos = len(log_text())
    m.type_text("/armor iron\n")
    check(r"wincraft: cheat armor tier=2 points=15\b", "/armor iron wears the full iron set (15 points)", 8, pos)
    zp = len(log_text())
    if spawn_flat("zombie", 2) is None:
        fail("the zombie for the armor test")
    check(r"wincraft: armor reduced dmg=[23] to 1 points=15", "the iron armor lowers the zombie hit from 3 to 1", 180, zp)
    check(r"wincraft: hurt zombie health=", "the zombie hurts the armored player", 8, zp)

    # critical hit while jumping and knockback: iron sword 8 -> 12 on a crit
    pos = len(log_text())
    m.type_text("/hold iron_sword 1\n")
    check(r"wincraft: cheat hold \d+ 1\b", "/hold iron_sword 1 readies the sword", 8, pos)
    crit_ok = False
    for _attempt in range(3):
        res = spawn_flat("villager", 2)
        if res is None:
            fail("the villager for the critical hit test")
            break
        vx, vy, vz = res
        aim_at(vx, vy, vz)
        cp = len(log_text())
        # hold space (continuous jumping: the player jumps again on landing)
        # and click the sword several times; a click that lands while the
        # player falls is a critical hit (8 -> 12) and knocks the villager back
        m.qmp.key_event("spc", True)
        try:
            for _click in range(6):
                m.qmp.button("left", True)
                time.sleep(0.16)
                m.qmp.button("left", False)
                time.sleep(0.06)
                if "wincraft: crit villager dmg=12" in log_text()[cp:]:
                    break
            if "wincraft: crit villager dmg=12" in log_text()[cp:]:
                print("PASS: a jumping iron sword hit is critical (8 -> 12)")
                check(r"wincraft: mob knockback villager", "the hit villager is knocked back", 2, cp)
                crit_ok = True
        finally:
            m.qmp.key_event("spc", False)
        if crit_ok:
            break
    if not crit_ok:
        fail("no jumping critical hit seen in 3 attempts")

    # enchanting table (lot 0.1.893): the 3-offer screen, one offer bought
    # with levels and lapis, then E returns the enchanted bow
    turn_quarter()
    pos = len(log_text())
    m.type_text("/enchanttest\n")
    try:
        ms = wait_for(r"wincraft: cheat enchanttest table=(-?\d+),(-?\d+),(-?\d+)", 8, pos)
        tx, ty, tz = [int(v) for v in ms.groups()]
        pos = len(log_text())
        m.type_text("/hold bow 1\n")
        wait_for(r"wincraft: cheat hold \d+ 1\b", 20, pos)
        aim_at(tx, ty - 0.5, tz)
        time.sleep(0.8)              # slow software rendering: let the aim frame land
        ep = len(log_text())
        m.qmp.button("right", True); time.sleep(0.1); m.qmp.button("right", False)
        check(r"wincraft: enchanting table opened",
              "right click on the table opens the enchanting screen", 20, ep)
        ml = wait_for(r"wincraft: layout 10 x=(\d+) y=(-?\d+) w=(\d+) h=(\d+)", 20, ep)
        wx, wy, ww, wh = [int(v) for v in ml.groups()]
        px = wx + max(4, (ww - 352) // 2)
        py = wy + max(4, (wh - 332) // 2)
        # the bow is in hotbar slot 0: click it, then the table slot
        m.click(px + 32, py + 300)
        time.sleep(0.35)
        m.click(px + 44, py + 88)
        check(r"wincraft: enchant table put Arc",
              "the bow goes into the enchanting slot", 6, ep)
        m.move_to(px + 214, py + 46)
        time.sleep(0.25)
        ep = len(log_text())
        m.click(px + 214, py + 46)
        mc = wait_for(r"wincraft: enchant (Puissance|Solidite) Arc level=(\d+) cost_levels=(\d+) cost_lapis=(\d+) xp_level=(\d+)", 8, ep)
        lvl, cl, clap, left = [int(v) for v in mc.groups()[1:]]
        print("PASS: the first offer enchants the bow (%s)" % mc.group(0)[14:])
        if left == 20 - cl:
            print("PASS: the offer spends its levels (20 - %d = %d left)" % (cl, left))
        else:
            fail("the offer cost %d levels but %d are left (want %d)" % (cl, left, 20 - cl))
        if clap >= 1:
            print("PASS: the offer costs lapis (%d)" % clap)
        else:
            fail("the offer costs no lapis")
        ep = len(log_text())
        m.type_text("e")
        check(r"wincraft: enchant table return Arc",
              "closing the table returns the enchanted bow", 8, ep)
    except RuntimeError:
        fail("the enchanting table rig")

    # '/' starts the prompt with a slash.
    pos = len(log_text())
    m.type_text("/time set night\n")
    check(r"wincraft: cheat time 13000 night=1\b", "/time set night sets 13000 and night", 8, pos)
    m.type_text("/heal\n")
    check(r"wincraft: cheat heal health=20 hunger=20", "/heal restores health and hunger", 8, pos)
    m.type_text("/seed\n")
    check(r"wincraft: cheat seed \d+", "/seed reports the world seed", 8, pos)
    m.type_text("/god\n")
    check(r"wincraft: cheat god on", "/god enables god mode", 8, pos)
    m.type_text("/god\n")
    check(r"wincraft: cheat god off", "/god toggles god mode off", 8, pos)
    m.type_text("/fly\n")
    check(r"wincraft: cheat fly on", "/fly enables flying", 8, pos)
    m.type_text("/gamemode c\n")
    check(r"wincraft: cheat gamemode creative", "/gamemode c sets creative", 8, pos)
    m.type_text("/gamemode survival\n")
    check(r"wincraft: cheat gamemode survival", "/gamemode survival sets survival", 8, pos)
    m.type_text("/tp 64 42 64\n")
    check(r"wincraft: cheat tp 64,42,64", "/tp teleports the player", 8, pos)
    m.type_text("/aa fxaa\n")
    check(r"wincraft: cheat aa fxaa", "/aa fxaa switches to the edge anti-aliasing filter", 8, pos)
    check(r"wincraft: render aa fxaa aniso on", "the edge filter is announced", 5, pos)
    m.type_text("/aa ssaa\n")
    check(r"wincraft: cheat aa ssaa", "/aa ssaa switches to 2x supersampling", 8, pos)
    check(r"wincraft: render aa ssaa2x aniso on", "2x supersampling is announced", 5, pos)
    m.type_text("/aa ssaa3\n")
    check(r"wincraft: cheat aa ssaa3", "/aa ssaa3 switches to 3x supersampling", 8, pos)
    check(r"wincraft: render aa ssaa3x aniso on", "3x supersampling is announced", 5, pos)
    m.type_text("/aa auto\n")
    check(r"wincraft: cheat aa auto", "/aa auto returns to automatic anti-aliasing", 8, pos)
    m.type_text("/weather rain\n")
    check(r"wincraft: cheat weather rain", "/weather rain starts rain", 8, pos)
    check(r"wincraft: weather rain", "rain weather is logged", 5, pos)
    check(r"wincraft: particles rain on", "rain particles are emitted", 15, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-cheat-rain.ppm")
    m.type_text("/weather clear\n")
    check(r"wincraft: cheat weather clear", "/weather clear stops rain", 8, pos)
    check(r"wincraft: weather clear", "clear weather is logged", 5, pos)
    m.type_text("/weather storm\n")
    check(r"wincraft: cheat bad args", "/weather refuses an unknown weather", 8, pos)
    m.type_text("/help\n")
    check(r"wincraft: cheat help give\|time\|heal", "/help lists the commands", 8, pos)
    check(r"wincraft: cheat help .*\|weather", "/help lists the weather command", 5, pos)
    check(r"wincraft: render water translucide reflect", "water reflection and glass transparency announced", 5, pos)
    m.type_text("/give not_an_item 1\n")
    check(r"wincraft: cheat unknown item", "unknown item is refused", 8, pos)
    m.type_text("/nope\n")
    check(r"wincraft: cheat unknown command", "unknown command is refused", 8, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-b8-cheat.ppm")
    m.type_text("/time set day\n")
    check(r"wincraft: cheat time 1000 night=0\b", "/time set day returns to daylight", 8, pos)
    time.sleep(0.6)
    m.shot("/tmp/wc-b8-cheat-day.ppm")
    m.type_text("/kill\n")
    check(r"wincraft: cheat kill", "/kill kills the player", 8, pos)
    time.sleep(0.5)
    m.shot("/tmp/wc-b8-cheat-kill.ppm")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
