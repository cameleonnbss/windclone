#!/usr/bin/env python3
"""WinCraft fidelity E2E test inside QEMU (ISO boot, real PS/2 input only).

    python3 tools/tests/wincraft-fidelite-test.py [iso]

One short scenario for the 0.1.640 lot:
  - renderer: edge anti-aliasing (FXAA-like post pass) + anisotropic filtering
    announced, frames keep coming
  - mobs and hand: 3D box models from the CC0 skins, /mob cow and /mob pig in
    front of the player, close-up captures
  - survival: fall damage (/tp high), drowning (teleport into deep water,
    bubbles then hurt drown), lava burning (hurt fire), death screen,
    inventory lost on death, respawn at the world spawn
  - sounds: splash on entering water, hurt sound
Screenshots go to /tmp/wc-fid-*.ppm.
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
LOG = "/tmp/wc-fid-test.log"
MON = "/tmp/wc-fid-test-mon"
QMP = "/tmp/wc-fid-test-qmp"
QOUT = "/tmp/wc-fid-test-qemu.out"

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
        m = wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return m
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return None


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
        print("wincraft-fidelite-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("WINCRAFT FIDELITE TEST OK")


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
    time.sleep(0.6)
    m.shot("/tmp/wc-fid-title.ppm")
    m.click(512, 333)  # Solo
    check(r"wincraft: world created seed=\d+", "Solo generates a world", 30)
    # Fixed seed: the drowning and burning checks need a logged deep water
    # column and lava cell. The first world takes its seed from the timer and
    # can spawn on high dry ground with no water in the window ("test water
    # none"); /seed 2024 regenerates the same world as the main harness.
    seed_pos = len(log_text())
    time.sleep(0.5)
    m.type_text("/seed 2024\n")
    if not check(r"wincraft: cheat seed set 2024", "seed 2024 set for the fidelity run", 25, seed_pos):
        seed_pos = 0
    else:
        # the regenerated world's lines (spawn, water, lava) are written just
        # before the "seed set" acknowledgement, but some lines of the first
        # world can reach the serial file after the mark: search again from
        # the last "world created seed=2024" line
        mc = list(re.finditer(r"wincraft: world created seed=2024\b", log_text()))
        seed_pos = mc[-1].start() if mc else seed_pos
    check(r"wincraft: render tex 16x16 bilinear mips 5 trilinear aniso 4x", "renderer: 16x16 textures, 5 mips, trilinear, 4x anisotropic")
    check(r"wincraft: render aa (?:ssaa[23]x|fxaa) aniso on", "renderer: anti-aliasing active (2x/3x SSAA, or edge filter on a slow host)", 5)
    for line, label in [
        (r"wincraft: render lighting sun directional shadow blocks\+mobs", "renderer: directional sun, block shadows and mob shadows"),
        (r"wincraft: render sky gradient fog distance", "renderer: gradient sky and distance fog"),
        (r"wincraft: render water translucide reflect", "renderer: translucent water with sky reflection"),
        (r"wincraft: render glass translucide cutout", "renderer: translucent glass and cut-out leaves"),
        (r"wincraft: render tonemap filmic saturate", "renderer: filmic tonemap and saturation"),
        (r"wincraft: render soft shadows 4tap", "renderer: soft block shadows (4 taps)"),
        (r"wincraft: render fog distance height", "renderer: height-aware distance fog"),
        (r"wincraft: render water glass edges foam frame", "renderer: water foam edges and glass frame"),
        (r"wincraft: render particles smoke fire rain", "renderer: smoke, fire and rain particles"),
    ]:
        check(line, label, 5, 0)
    for line, label in [
        (r"wincraft: mobdef cow hp=10 hostile=0 model=3d tex=16x16", "cow: 3D model, 16x16 face textures"),
        (r"wincraft: mobdef pig hp=10 hostile=0 model=3d tex=16x16", "pig: 3D model"),
        (r"wincraft: mobdef zombie hp=20 hostile=1 model=3d tex=16x16", "zombie: 3D model, hostile"),
    ]:
        check(line, label)
    # The logged coordinates are local to the 128 wide sliding window; the
    # log lines also carry the window origin at that moment. Each tool below
    # maps the absolute cell back to the current window, so a slide triggered
    # by a teleport (near an edge) never makes the coordinates stale.
    ORG_RE = re.compile(r" org x=(-?\d+) z=(-?\d+)")
    def org_now():
        ms = re.findall(r"wincraft: window org x=(-?\d+) z=(-?\d+)", log_text())
        return (int(ms[-1][0]), int(ms[-1][1])) if ms else None
    def cur_xy(ax, az, base_org):
        o = org_now() or base_org
        return ax - o[0], az - o[1]
    sp = check(r"wincraft: world spawn x=(\d+) y=(\d+) z=(\d+)", "world spawn point is logged", 10, seed_pos)
    wx = wy = wz = None
    if sp:
        om = ORG_RE.search(log_text()[sp.start():sp.start() + 160])
        s_org = (int(om.group(1)), int(om.group(2))) if om else (0, 0)
        sx, sy, sz = int(sp.group(1)), int(sp.group(2)), int(sp.group(3))
        sax, saz = sx + s_org[0], sz + s_org[1]
        print("world spawn:", sx, sy, sz)
    wt = check(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", "a deep water column is logged for the drowning test", 10, seed_pos)
    if wt:
        om = ORG_RE.search(log_text()[wt.start():wt.start() + 160])
        w_org = (int(om.group(1)), int(om.group(2))) if om else (0, 0)
        wx, wy, wz = int(wt.group(1)), int(wt.group(2)), int(wt.group(3))
        wax, waz = wx + w_org[0], wz + w_org[1]
        print("test water:", wx, wy, wz)
    lf = check(r"wincraft: test lava x=(\d+) y=(\d+) z=(\d+)", "a lava cell is logged for the burning test", 10, seed_pos)
    if lf:
        om = ORG_RE.search(log_text()[lf.start():lf.start() + 160])
        l_org = (int(om.group(1)), int(om.group(2))) if om else (0, 0)
        lx, ly, lz = int(lf.group(1)), int(lf.group(2)), int(lf.group(3))
        lax, laz = lx + l_org[0], lz + l_org[1]
        print("test lava:", lx, ly, lz)
    time.sleep(5.0)
    m.shot("/tmp/wc-fid-play.ppm")
    # wait for a few more 1-second samples; the first seconds after world
    # generation on the shared VM are slower (world build, first frames)
    deadline = time.time() + 25
    while time.time() < deadline and len(re.findall(r"wincraft: fps (\d+)", log_text())) < 9:
        time.sleep(0.3)
    fps = [int(x) for x in re.findall(r"wincraft: fps (\d+)", log_text())][2:]
    print("fps samples:", fps)
    med = sorted(fps)[len(fps) // 2] if fps else 0
    if len(fps) >= 5 and med >= 3:
        print("PASS: frames rendered continuously with AA (%d samples, median %d fps on the shared VM)" % (len(fps), med))
    else:
        fail("rendering stalled or too slow with AA: median %r fps, samples %r" % (med, fps))

    # ---- higher supersampling: /aa ssaa3 (3x SSAA) then back to auto ---
    pos = len(log_text())
    m.type_text("/aa ssaa3\n")
    check(r"wincraft: cheat aa ssaa3", "/aa ssaa3 selects 3x supersampling", 8, pos)
    check(r"wincraft: render aa ssaa3x aniso on", "3x supersampling is announced", 5, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-fid-ssaa3.ppm")
    pos = len(log_text())
    m.type_text("/aa auto\n")
    check(r"wincraft: cheat aa auto", "/aa auto returns to automatic anti-aliasing", 8, pos)

    # ---- 3D mobs close up (cheat /mob) ----------------------------------
    pos = len(log_text())
    # the world spawn sits on a flat 3x3 patch, so 2 blocks ahead is always
    # the same ground level: a close, clear view of the model
    m.type_text("/mob cow 2\n")
    check(r"wincraft: cheat mob cow dist=2", "/mob cow spawns a cow 2 blocks ahead", 8, pos)
    check(r"wincraft: mob spawn cow dist=2", "cow spawn logged", 5, pos)
    time.sleep(1.2)
    m.shot("/tmp/wc-fid-mob-cow.ppm")
    pos = len(log_text())
    m.type_text("/mob pig 3\n")
    check(r"wincraft: cheat mob pig dist=3", "/mob pig spawns a pig 3 blocks ahead", 8, pos)
    time.sleep(1.0)
    m.shot("/tmp/wc-fid-mob-pig.ppm")
    pos = len(log_text())
    m.type_text("/mob creeper 4\n")
    check(r"wincraft: cheat mob creeper dist=4", "/mob creeper spawns a creeper 4 blocks ahead", 8, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-fid-mob-creeper.ppm")

    # ---- fall damage -----------------------------------------------------
    if sp:
        pos = len(log_text())
        cx, cz = cur_xy(sax, saz, s_org)
        m.type_text("/tp %d %d %d\n" % (cx, min(60, sy + 16), cz))
        check(r"wincraft: cheat tp %d,%d,%d" % (cx, min(60, sy + 16), cz), "/tp high above spawn", 8, pos)
        check(r"wincraft: hurt fall health=\d+", "fall damage after a 16 block drop", 20, pos)
        m.shot("/tmp/wc-fid-fall.ppm")
        pos = len(log_text())
        m.type_text("/heal\n")
        check(r"wincraft: cheat heal health=20", "/heal after the fall", 8, pos)

    # ---- drowning --------------------------------------------------------
    if wt:
        # stand on dry land first so the water entry is a real 0 -> 1 change
        # (the game logs 'entered water' once per entry)
        if sp:
            cx, cz = cur_xy(sax, saz, s_org)
            m.type_text("/tp %d %d %d\n" % (cx, sy, cz))
            try:
                wait_for(r"wincraft: cheat tp %d,%d,%d" % (cx, sy, cz), 8)
            except RuntimeError:
                pass
            time.sleep(1.2)
        pos = len(log_text())
        # two blocks under the logged water surface so the eyes start well
        # under water (feet at wy-2, eyes at wy-0.38 -> cell wy-1)
        ty = max(1, wy - 2)
        cx, cz = cur_xy(wax, waz, w_org)
        m.type_text("/tp %d %d %d\n" % (cx, ty, cz))
        check(r"wincraft: cheat tp %d,%d,%d" % (cx, ty, cz), "/tp into the deep water column", 8, pos)
        check(r"wincraft: entered water", "entering water is detected", 12, pos)
        check(r"wincraft: sfx splash", "splash sound fires on entering water", 5, pos)
        time.sleep(3.0)
        m.shot("/tmp/wc-fid-drown.ppm")
        check(r"wincraft: drowning", "air runs out: drowning starts", 45, pos)
        check(r"wincraft: hurt drown health=\d+", "drowning damage is applied", 8, pos)
        m.shot("/tmp/wc-fid-drown-hurt.ppm")
        # climb out to the world spawn and heal
        if sp:
            pos = len(log_text())
            cx, cz = cur_xy(sax, saz, s_org)
            m.type_text("/tp %d %d %d\n" % (cx, sy, cz))
            check(r"wincraft: cheat tp %d,%d,%d" % (cx, sy, cz), "/tp back to spawn after drowning", 8, pos)
        pos = len(log_text())
        m.type_text("/heal\n")
        check(r"wincraft: cheat heal health=20", "/heal after drowning", 8, pos)

    # ---- lava / fire -----------------------------------------------------
    if lf:
        pos = len(log_text())
        cx, cz = cur_xy(lax, laz, l_org)
        m.type_text("/tp %d %d %d\n" % (cx, ly, cz))
        check(r"wincraft: cheat tp %d,%d,%d" % (cx, ly, cz), "/tp into the lava flow", 8, pos)
        check(r"wincraft: in lava", "standing in lava is detected", 8, pos)
        check(r"wincraft: particles fire on", "lava emits fire embers (particles)", 12, pos)
        check(r"wincraft: hurt fire health=\d+", "burning damage from lava", 10, pos)
        time.sleep(0.5)
        m.shot("/tmp/wc-fid-lava.ppm")
        if sp:
            pos = len(log_text())
            cx, cz = cur_xy(sax, saz, s_org)
            m.type_text("/tp %d %d %d\n" % (cx, sy, cz))
            check(r"wincraft: cheat tp %d,%d,%d" % (cx, sy, cz), "/tp back to spawn after lava", 8, pos)
        pos = len(log_text())
        m.type_text("/heal\n")
        check(r"wincraft: cheat heal health=20", "/heal after lava", 8, pos)

    # ---- death: inventory lost, respawn at the world spawn --------------
    pos = len(log_text())
    m.type_text("/give planks 5\n")
    check(r"wincraft: cheat give 10 5", "5 planks given before dying", 8, pos)
    pos = len(log_text())
    m.type_text("/kill\n")
    check(r"wincraft: cheat kill", "/kill kills the player", 8, pos)
    check(r"wincraft: player died", "death screen opens", 6, pos)
    time.sleep(0.8)
    m.shot("/tmp/wc-fid-dead.ppm")
    m.click(512, 353)  # Réapparaître
    lost = check(r"wincraft: inventory lost count=(\d+)", "inventory is lost on death", 10, pos)
    if lost:
        n = int(lost.group(1))
        print("inventory lost count:", n)
        if n >= 5:
            print("PASS: the given stack was in the inventory when the player died (%d items lost)" % n)
        else:
            fail("inventory lost count too small: %d" % n)
    check(r"wincraft: respawn\b", "respawn after death", 10, pos)
    rv = check(r"wincraft: respawn view x=(-?\d+)", "respawn position is logged", 5, pos)
    if sp and rv:
        rx, ry = int(rv.group(1)), None
        m2 = re.search(r"wincraft: respawn view x=(-?\d+) y=(-?\d+) z=(-?\d+)", log_text()[pos:])
        if m2:
            rx, ry, rz = int(m2.group(1)), int(m2.group(2)), int(m2.group(3))
            o = org_now() or s_org
            if (rx + o[0], rz + o[1]) == (sax, saz):
                print("PASS: respawned at the world spawn (%d,%d,%d)" % (rx, ry, rz))
            else:
                fail("respawned at (%d,%d,%d), world spawn is (%d,%d,%d)" % (rx + o[0], ry, rz + o[1], sax, sy, saz))
    time.sleep(0.8)
    m.shot("/tmp/wc-fid-respawn.ppm")
    pos = len(log_text())
    m.type_text("e\n")
    check(r"wincraft: inventory opened", "inventory opens after respawn", 6, pos)
    time.sleep(0.5)
    m.shot("/tmp/wc-fid-inventory-empty.ppm")
    m.type_text("e\n")
    time.sleep(0.5)

    # ---- weather: rain particles and darker sky, then back to clear ----
    pos = len(log_text())
    m.type_text("/weather rain\n")
    check(r"wincraft: cheat weather rain", "/weather rain sets the rainy weather", 8, pos)
    check(r"wincraft: weather rain", "rain weather is logged", 5, pos)
    check(r"wincraft: particles rain on", "rain streaks are emitted (particles)", 15, pos)
    time.sleep(1.5)
    m.shot("/tmp/wc-fid-rain.ppm")
    pos = len(log_text())
    m.type_text("/weather clear\n")
    check(r"wincraft: cheat weather clear", "/weather clear returns to clear weather", 8, pos)
    check(r"wincraft: weather clear", "clear weather is logged", 5, pos)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
