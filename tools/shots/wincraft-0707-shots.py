#!/usr/bin/env python3
"""Capture the 0.1.721 WinCraft proof screenshots inside QEMU.

    python3 tools/shots/wincraft-0707-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon and starts a Solo world,
then writes full-screen PPM dumps to /tmp/wc65-*.ppm (convert with
tools/shots/wc-ppm2png.py):

  ombres  morning sun (/time set 3000), a cow at 3 blocks and a pig at
          5 blocks: directional sun, block shadows and mob shadows
  midi    noon (/time set 6000): full daylight colour and gradient sky
  nuit    dusk (/time set 15000): night sky, stars and moon
  eau     hovering above the logged deep water column: translucent water
          with sky reflection
  ssaa3   /aa ssaa3: 3x supersampling when the window fits
  auto    back to /aa auto after the automatic fallbacks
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
LOG = "/tmp/wc65-cap.log"
MON = "/tmp/wc65-cap-mon"
QMP = "/tmp/wc65-cap-qmp"
QOUT = "/tmp/wc65-cap-qemu.out"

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


def run(proc):
    wait_for(r"boot: desktop ready", 120)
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
    wait_for(r"wincraft: opened", 20)
    wait_for(r"wincraft: title ready", 20)
    time.sleep(0.6)
    m.click(512, 333)          # Solo
    wait_for(r"wincraft: world created seed=\d+", 40)
    m.type_text("/seed 2024\n")
    wait_for(r"wincraft: cheat seed set 2024", 20)
    time.sleep(1.5)
    wait_for(r"wincraft: test water x=\d+ y=\d+ z=\d+", 15)
    print("render lines:")
    for line in re.findall(r"wincraft: render [^\r\n]*", log_text()):
        print("  ", line)
    for line in re.findall(r"wincraft: ravines [^\r\n]*", log_text()):
        print("  ", line)
    time.sleep(5.0)            # let the auto anti-aliasing decide
    m.type_text("/time set 3000\n")
    wait_for(r"wincraft: cheat time 3000", 10)
    m.type_text("/mob cow 3\n")
    wait_for(r"wincraft: mob spawn cow", 8)
    m.type_text("/mob pig 5\n")
    time.sleep(2.5)
    m.shot("/tmp/wc65-ombres.ppm")
    m.type_text("/time set 6000\n")
    wait_for(r"wincraft: cheat time 6000", 10)
    time.sleep(2.0)
    m.shot("/tmp/wc65-midi.ppm")
    m.type_text("/time set 15000\n")
    wait_for(r"wincraft: cheat time 15000", 10)
    time.sleep(2.0)
    m.shot("/tmp/wc65-nuit.ppm")
    m.type_text("/time set 6000\n")
    time.sleep(1.5)
    wts = re.findall(r"wincraft: test water x=(\d+) y=(\d+) z=(\d+)", log_text())
    if wts:
        wx, wy, wz = (int(v) for v in wts[-1])
        m.type_text("/fly\n")
        time.sleep(0.8)
        m.type_text("/tp %d %d %d\n" % (wx, wy + 3, wz))
        time.sleep(2.0)
        m.shot("/tmp/wc65-eau.ppm")
    else:
        print("no test water column logged")
    m.type_text("/aa ssaa3\n")
    wait_for(r"wincraft: cheat aa ssaa3", 10)
    time.sleep(8.0)
    m.shot("/tmp/wc65-ssaa3.ppm")
    m.type_text("/aa auto\n")
    wait_for(r"wincraft: cheat aa auto", 10)
    time.sleep(8.0)
    m.shot("/tmp/wc65-auto.ppm")
    print("aa lines:")
    for line in re.findall(r"wincraft: (?:render aa|cheat aa)[^\r\n]*", log_text()):
        print("  ", line)
    print("fps tail:", re.findall(r"wincraft: fps (\d+)", log_text())[-8:])


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    for f in os.listdir("/tmp"):
        if f.startswith("wc65-") and f.endswith(".ppm"):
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


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
