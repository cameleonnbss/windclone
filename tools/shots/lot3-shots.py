#!/usr/bin/env python3
"""Capture reelle QEMU des applis du lot 3 (avant/apres, 1024 et 1920)."""
import importlib.util, os, sys, time, re, subprocess, socket

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod); return mod
qd = load("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
at = load("at", os.path.join(ROOT, "tools/tests/apps-test.py"))

iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
res = sys.argv[1] if len(sys.argv) > 1 else "1024"
prefix = sys.argv[2] if len(sys.argv) > 2 else "before"
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot3", prefix)
os.makedirs(outdir, exist_ok=True)
LOG, MON, QMP = "/tmp/lot3-%s.log" % res, "/tmp/lot3-%s-mon" % res, "/tmp/lot3-%s-qmp" % res
disk = "/tmp/lot3-%s-disk.img" % res
for f in (LOG, MON, QMP, disk):
    try: os.remove(f)
    except FileNotFoundError: pass
with open(disk, "wb") as fh: fh.truncate(64 * 1024 * 1024)

proc = at.spawn(iso, disk, LOG, MON, QMP)
m = None
if res == "1920":
    time.sleep(2.2)
    m = qd.Monitor(MON); m.qmp = qd.Qmp(QMP)
    m.key("down"); time.sleep(0.15); m.key("down"); time.sleep(0.15); m.key("ret")
mm = at.wait_serial(LOG, r"gfx: desktop composited (\d+)x(\d+)", 120)
W, H = int(mm[1].group(1)), int(mm[1].group(2))
if m is None:
    m = qd.Monitor(MON); m.qmp = qd.Qmp(QMP)
txt = at.read_log(LOG)
if "wm: oobe activated" in txt and "wm: oobe complete" not in txt:
    m.key("ret")
    at.wait_serial(LOG, r"wm: oobe complete", 30)
    time.sleep(2)
else:
    time.sleep(2)
if "wm: login ready" in at.read_log(LOG) and "wm: login session" not in at.read_log(LOG):
    lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
    m.click(lx + 455, ly + 175)
    at.wait_serial(LOG, r"wm: login layout qwerty", 30)
    m.key("ret")
    at.wait_serial(LOG, r"wm: login session", 30)
    time.sleep(1.5)
qd.LOG = LOG

def shot(name):
    ppm = "/tmp/lot3-%s-%s.ppm" % (res, name)
    png = os.path.join(outdir, "%s-%s-%s.png" % (prefix, res, name))
    m.shot(ppm)
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", ppm, png], check=True)
    os.remove(ppm)

def open_pin(idx, marker):
    mark = len(at.read_log(LOG))
    m.click(*qd.start_button())
    at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
    x, y = at.tile_xy(W, H, idx)
    m.click(x, y)
    try:
        at.wait_serial(LOG, marker, 20, after=mark)
    except SystemExit:
        pass
    time.sleep(0.8)

def run_cmd(cmd, wait=2.0):
    m.qmp.chord("meta_l-r")
    wait_serial_orig(LOG, r"wm: run dialog opened", 10)
    m.type_text(cmd + "\n")
    time.sleep(wait)

def close_app():
    m.key("alt-f4")
    time.sleep(0.8)

wait_serial_orig = at.wait_serial

# Parametres
open_pin(2, r"wm: settings page")
shot("parametres")
close_app()

# Explorateur: vue normale puis volet de details
open_pin(1, r"wm: explorer")
shot("explorateur")
mark = len(at.read_log(LOG))
m.click(750, 144)
try: wait_serial_orig(LOG, r"wm: explorer ribbon view open", 5, after=mark)
except SystemExit: pass
m.click(750, 242)
try: wait_serial_orig(LOG, r"wm: explorer details on", 5, after=mark)
except SystemExit: pass
m.click(360, 252)
time.sleep(0.5)
shot("explorateur-details")
mark = len(at.read_log(LOG))
m.click(750, 242)
time.sleep(0.4)
close_app()

# Photos: vue normale puis diaporama
open_pin(7, r"photo:")
shot("photos")
mark = len(at.read_log(LOG))
m.key("spc")
try: wait_serial_orig(LOG, r"photo: slideshow on", 5, after=mark)
except SystemExit: pass
time.sleep(0.5)
shot("photos-diaporama")
m.key("spc")
time.sleep(0.3)
close_app()

# Meteo
run_cmd("weather", 2.5)
shot("meteo")
if prefix == "after":
    mark = len(at.read_log(LOG))
    m.key("n")
    try: wait_serial_orig(LOG, r"weather: tab news", 5, after=mark)
    except SystemExit: pass
    time.sleep(0.5)
    shot("meteo-actualites")
    m.key("n")
    time.sleep(0.3)
close_app()

# Recorder
open_pin(4, r"recorder: opened")
shot("magnetophone")
close_app()

try:
    m.close()
    if m.qmp is not None: m.qmp.close()
except Exception: pass
try:
    s = socket.socket(socket.AF_UNIX); s.settimeout(2); s.connect(MON)
    s.recv(4096); s.sendall(b"quit\n"); s.close()
except OSError: pass
try: proc.wait(timeout=8)
except subprocess.TimeoutExpired: proc.kill()
print("done", res, prefix, outdir, W, H)
