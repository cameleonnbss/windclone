#!/usr/bin/env python3
"""Capture WinCraft 0.1.922 fidelity proof screenshots and render profile.

    python3 tools/shots/wincraft-887-shots.py [iso] [prefix]

Boots the ISO, opens WinCraft from its desktop icon, loads seed 2024 at noon,
forces the real 2x SSAA renderer with /aa ssaa and writes full-screen PPM
dumps to /tmp/<prefix>-<name>.ppm. The serial log is kept in
/tmp/<prefix>-cap.log (render path proof, cheat lines, "wincraft: prof" lines).

Views:
  jour      seed 2024, noon, at the spawn: terrain, trees, block shadows
  brume     high above the spawn, looking at the horizon: distance fog
  nuit      night, torches placed on the ground: sky light + warm block light
The "wincraft: prof" lines of the jour view are summarised on stdout and in
/tmp/<prefix>-prof.txt (same scene, same host, before/after comparison).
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
PREFIX = sys.argv[2] if len(sys.argv) > 2 else "wc917"
LOG = "/tmp/%s-cap.log" % PREFIX
MON = "/tmp/%s-cap-mon" % PREFIX
QMP = "/tmp/%s-cap-qmp" % PREFIX
QOUT = "/tmp/%s-cap-qemu.out" % PREFIX

spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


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


def click(m, x, y):
    m.move_to(x, y)
    time.sleep(0.35)
    m.click(x, y)
    time.sleep(0.35)


def rclick(m):
    m.qmp.button("right", True)
    time.sleep(0.5)
    m.qmp.button("right", False)
    time.sleep(0.3)


def move_chunks(m, dx, dy, step=20, pause=0.15):
    while dx or dy:
        sx = max(-step, min(step, dx))
        sy = max(-step, min(step, dy))
        m.move_rel(sx, sy)
        time.sleep(pause)
        dx -= sx
        dy -= sy


def run(proc):
    wait_for(r"boot: desktop ready", 150)
    m = qd.Monitor(MON, LOG)
    m.qmp = qd.Qmp(QMP)
    if "wm: login ready" in log_text():
        m.qmp.chord("ret")
        wait_for(r"wm: unlocked|wm: login session", 15)
    time.sleep(1.5)
    if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
        for _ in range(40):
            if "wm: oobe complete user=" in log_text():
                break
            m.qmp.chord("ret")
            time.sleep(1.5)
        wait_for(r"wm: oobe complete user=", 15)
        time.sleep(1.0)
    m.double_click(374, 534)
    wait_for(r"wincraft: opened", 20)
    wait_for(r"wincraft: title ready", 20)
    time.sleep(0.8)

    click(m, 512, 333)
    click(m, 512, 333)
    wait_for(r"wincraft: world created seed=\d+", 60)
    time.sleep(1.0)
    m.qmp.chord("9")
    time.sleep(0.3)
    click(m, 500, 300)
    wait_for(r"wincraft: pointer captured", 15)
    p = len(log_text())
    m.type_text("/aa ssaa\n")
    wait_for(r"wincraft: cheat aa ssaa", 15, p)
    wait_for(r"wincraft: render aa ssaa2x aniso on", 15, p)
    wait_for(r"wincraft: prof 1636x1162 ", 30, p)
    time.sleep(1.0)

    def view():
        pv = len(log_text())
        m.type_text("v")
        mv = wait_for(r"wincraft: view x=(-?\d+) y=(-?\d+) z=(-?\d+) yaw=(-?\d+) pitch=(-?\d+)", 4, pv)
        return tuple(int(v) for v in mv.groups())

    def set_pitch(target):
        for _ in range(10):
            pitch_v = view()[4]
            dp = target - pitch_v
            if abs(dp) <= 4:
                break
            m.move_rel(0, max(-60, min(60, -dp)))
            time.sleep(0.3)

    def cmd(line):
        p = len(log_text())
        m.type_text(line + "\n")
        return p

    # seed 2024 at noon: the same world as the 0.1.863 shadows capture
    p = len(log_text())
    m.type_text("/time set 6000\n")
    time.sleep(0.4)
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 40, p)
    wait_for(r"wincraft: world created seed=2024\b", 60, p)
    time.sleep(4.0)
    vx, vy, vz, _, _ = view()
    print("spawn view:", vx, vy, vz)
    # make sure we stand at the dry spawn
    p = cmd("/tp %d %d %d" % (vx, vy, vz))
    wait_for(r"wincraft: cheat tp %d,%d,%d" % (vx, vy, vz), 10, p)
    set_pitch(-38)
    time.sleep(2.5)
    m.shot("/tmp/%s-jour.ppm" % PREFIX)
    print("shot jour")

    # render profile on this exact scene (view, seed, time, SSAA 2x)
    prof_pos = len(log_text())
    need = 8
    t0 = time.time()
    while time.time() - t0 < 150:
        if len(re.findall(r"wincraft: prof ", log_text()[prof_pos:])) >= need:
            break
        time.sleep(0.5)
    txt = log_text()[prof_pos:]
    rows = re.findall(
        r"wincraft: prof (\d+)x(\d+) sky (\d+) clear (\d+) blocks (\d+) liquid (\d+) entities (\d+) resolve (\d+) total (\d+) ticks10ms",
        txt)
    with open("/tmp/%s-prof.txt" % PREFIX, "w") as fh:
        fh.write("scene jour seed=2024 time=6000 view=%d,%d,%d pitch=%d\n" % (vx, vy, vz, view()[4]))
        for r in rows[:need]:
            fh.write("prof %sx%s sky=%s clear=%s blocks=%s liquid=%s entities=%s resolve=%s total=%s\n" % r)
        if rows:
            sel = rows[:need]
            n = len(sel)
            def avg(i):
                return sum(int(r[i]) for r in sel) / float(n)
            tot = avg(8)
            fh.write("frames=%d avg_total_ticks=%.2f avg_ms=%.1f fps=%.2f blocks=%.2f liquid=%.2f resolve=%.2f sky=%.2f entities=%.2f\n"
                     % (n, tot, tot * 10.0, 100.0 / tot if tot else 0, avg(4), avg(5), avg(7), avg(2), avg(6)))
    print(open("/tmp/%s-prof.txt" % PREFIX).read())

    # distance fog: quarter turn toward the open water, low pitch so the
    # far shore and the horizon sit in view
    move_chunks(m, 256, 0, step=24, pause=0.12)
    set_pitch(-12)
    time.sleep(2.5)
    m.shot("/tmp/%s-brume.ppm" % PREFIX)
    print("shot brume")
    move_chunks(m, -256, 0, step=24, pause=0.12)

    # night: torches on the ground in front of the player
    p = cmd("/time set 18000")
    wait_for(r"wincraft: cheat time 18000", 10, p)
    wait_for(r"wincraft: night", 20, p)
    time.sleep(0.8)
    p = cmd("/hold torch 16")
    wait_for(r"wincraft: cheat hold \d+ 16\b", 10, p)
    set_pitch(-62)
    time.sleep(0.6)
    rclick(m)                       # torch 1 ahead
    time.sleep(0.5)
    move_chunks(m, 260, 0, step=22, pause=0.12)   # quarter turn
    time.sleep(0.4)
    rclick(m)                       # torch 2 to the side
    time.sleep(0.4)
    move_chunks(m, -130, 0, step=22, pause=0.12)  # half a quarter back
    time.sleep(0.4)
    rclick(m)                       # torch 3 in between
    time.sleep(0.5)
    move_chunks(m, -130, 0, step=22, pause=0.12)  # face the first torch again
    set_pitch(-55)
    time.sleep(2.2)
    m.shot("/tmp/%s-nuit.ppm" % PREFIX)
    print("shot nuit")


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith(PREFIX + "-") and f.endswith(".ppm"):
            try:
                os.remove("/tmp/" + f)
            except OSError:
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
    print("WINCRAFT 911 SHOTS OK")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
