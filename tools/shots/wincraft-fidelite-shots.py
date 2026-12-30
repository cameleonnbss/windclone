#!/usr/bin/env python3
"""Capture the 0.1.664 WinCraft proof screenshots inside QEMU.

    python3 tools/shots/wincraft-fidelite-shots.py [iso]

Boots the ISO, opens WinCraft from its desktop icon and starts a Solo world,
then writes full-screen PPM dumps to /tmp/wc664-*.ppm (convert with
tools/shots/wc-ppm2png.py):

  tex    cow at 2 blocks with the edge filter forced (/aa fxaa, full
         resolution, fast filter tier): 64x64 textures close up, for the
         16x16 vs 64x64 comparison
  depth  same view with a pig added at 5 blocks, behind the cow (/aa fxaa):
         depth ordering proof and "before AA" image
  ssaa   same scene with real 2x supersampling and the full filter tier
         (trilinear + 4x anisotropic): /aa ssaa, "after AA" image
  auto   the same view back in /aa auto after the automatic fallbacks
         (on a slow host: edge filter, then half resolution upscaled 2x)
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
LOG = "/tmp/wc664-cap.log"
MON = "/tmp/wc664-cap-mon"
QMP = "/tmp/wc664-cap-qmp"
QOUT = "/tmp/wc664-cap-qemu.out"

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


def run(proc):
    wait_for(r"boot: desktop ready", 120)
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
    wait_for(r"wincraft: opened", 20)
    wait_for(r"wincraft: title ready", 20)
    time.sleep(0.6)
    m.click(512, 333)          # Solo
    wait_for(r"wincraft: world created seed=\d+", 40)
    print("render lines:")
    for line in re.findall(r"wincraft: render [^\r\n]*", log_text()):
        print("  ", line)
    time.sleep(6.0)            # let the auto anti-aliasing decide
    for line in re.findall(r"wincraft: render aa[^\r\n]*", log_text()):
        print("  ", line)
    print("fps:", re.findall(r"wincraft: fps (\d+)", log_text()))
    m.type_text("/aa fxaa\n")
    time.sleep(2.0)
    m.type_text("/mob cow 2\n")
    time.sleep(1.5)
    m.shot("/tmp/wc664-tex.ppm")
    m.type_text("/mob pig 5\n")
    time.sleep(1.5)
    m.shot("/tmp/wc664-depth.ppm")
    m.type_text("/aa ssaa\n")
    time.sleep(4.5)
    m.shot("/tmp/wc664-ssaa.ppm")
    m.type_text("/aa auto\n")
    time.sleep(9.0)
    m.shot("/tmp/wc664-auto.ppm")
    print("aa lines:")
    for line in re.findall(r"wincraft: (?:render aa|cheat aa)[^\r\n]*", log_text()):
        print("  ", line)
    print("fps tail:", re.findall(r"wincraft: fps (\d+)", log_text())[-8:])


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *a: sys.exit(1))
    main()
