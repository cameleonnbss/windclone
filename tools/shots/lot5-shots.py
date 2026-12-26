#!/usr/bin/env python3
"""Capture reelle QEMU des applis du lot 5 (avant/apres, 1024 et 1920).

Usage: lot5-shots.py <1024|1920> <before|after> [outdir] [iso]
"""
import importlib.util, os, sys, time, re, subprocess, socket
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qd = load("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
at = load("at", os.path.join(ROOT, "tools/tests/apps-test.py"))

res = sys.argv[1] if len(sys.argv) > 1 else "1024"
prefix = sys.argv[2] if len(sys.argv) > 2 else "before"
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot5", prefix)
iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
os.makedirs(outdir, exist_ok=True)
LOG, MON, QMP = "/tmp/lot5-%s.log" % res, "/tmp/lot5-%s-mon" % res, "/tmp/lot5-%s-qmp" % res
disk = "/tmp/lot5-%s-disk.img" % res
for f in (LOG, MON, QMP, disk):
    try:
        os.remove(f)
    except FileNotFoundError:
        pass
with open(disk, "wb") as fh:
    fh.truncate(64 * 1024 * 1024)

proc = at.spawn(iso, disk, LOG, MON, QMP)
m = None
if res == "1920":
    time.sleep(2.2)
    m = qd.Monitor(MON)
    m.qmp = qd.Qmp(QMP)
    m.key("down")
    time.sleep(0.15)
    m.key("down")
    time.sleep(0.15)
    m.key("ret")
mm = at.wait_serial(LOG, r"gfx: desktop composited (\d+)x(\d+)", 120)
W, H = int(mm[1].group(1)), int(mm[1].group(2))
if m is None:
    m = qd.Monitor(MON)
    m.qmp = qd.Qmp(QMP)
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
time.sleep(1.0)


def shot(name):
    ppm = "/tmp/lot5-%s-%s.ppm" % (res, name)
    png = os.path.join(outdir, "%s-%s-%s.png" % (prefix, res, name))
    m.shot(ppm)
    time.sleep(0.2)
    Image.open(ppm).save(png)
    os.remove(ppm)
    print("shot", png)


def wait_quiet(pattern, timeout=20, after=0):
    try:
        at.wait_serial(LOG, pattern, timeout, after=after)
    except SystemExit:
        pass


def open_search(query, marker):
    mark = len(at.read_log(LOG))
    m.click(*qd.start_button())
    at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
    mark = len(at.read_log(LOG))
    m.type_text(query)
    wait_quiet(r"wm: start search " + query + r" apps=(\d+)", 15, after=mark)
    m.key("ret")
    wait_quiet(marker, 20, after=mark)
    time.sleep(0.9)


def tile_xy(index):
    left = max(8, (W - 600) // 2)
    top = max(4, H - 48 - 8 - qd.MENU_PIN_H)
    gx = left + (600 - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    return gx + col * 126 + 60, top + 52 + 26 + row * 94 + 44


def open_pin(index, marker):
    mark = len(at.read_log(LOG))
    m.click(*qd.start_button())
    at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
    x, y = tile_xy(index)
    m.click(x, y)
    wait_quiet(marker, 25, after=mark)
    time.sleep(0.9)


def close_app(marker):
    mark = len(at.read_log(LOG))
    m.key("alt-f4")
    wait_quiet(marker, 10, after=mark)
    time.sleep(0.8)


# --- Etat du bureau et du menu Demarrer (avant et apres) ---
shot("bureau")
mark = len(at.read_log(LOG))
m.click(*qd.start_button())
at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
time.sleep(0.5)
try:
    qd.menu_open_all(m, W, H)
except Exception:
    pass
time.sleep(0.7)
shot("demarrer-apps")
m.key("esc")
time.sleep(0.4)
m.key("esc")
time.sleep(0.5)

# --- Calculatrice : calcul 7 * 8 = 56 et historique ---
open_search("calc", r"calc: ready")
time.sleep(0.5)
mark = len(at.read_log(LOG))
m.type_text("7*8\n")
wait_quiet(r"calc: 7 \* 8 = 56", 10, after=mark)
m.key("h")
wait_quiet(r"calc: historique ouvert", 10, after=mark)
time.sleep(0.8)
shot("calculatrice")
close_app(r"calc: closed")

# --- Paint : deux traits, changement de couleur ---
open_pin(11, r"paint: opened")
time.sleep(0.6)
m.drag(340, 263, 90, 35)
wait_quiet(r"paint: stroke \d+ pixels", 15)
m.key("c")
time.sleep(0.3)
m.drag(360, 280, 70, 10)
wait_quiet(r"paint: stroke \d+ pixels", 15)
time.sleep(0.8)
shot("paint")
close_app(r"paint: closed")

# --- Outil Capture : fenetre Fluent et apercu apres capture ---
open_search("snip", r"snipwin: opened")
time.sleep(0.9)
if prefix == "after":
    mark = len(at.read_log(LOG))
    m.click(326, 397)                    # Capturer
    wait_quiet(r"snipping: started", 10, after=mark)
    time.sleep(0.4)
    mark = len(at.read_log(LOG))
    m.drag(60, 120, 360, 240)
    wait_quiet(r"snipping: saved /Users/user/Pictures/Capture_", 25, after=mark)
    wait_quiet(r"snipwin: preview 320x213", 15, after=mark)
    time.sleep(1.0)
shot("capture")
close_app(r"snipwin: closed")

try:
    m.close()
    if m.qmp is not None:
        m.qmp.close()
except Exception:
    pass
try:
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(2)
    s.connect(MON)
    s.recv(4096)
    s.sendall(b"quit\n")
    s.close()
except OSError:
    pass
try:
    proc.wait(timeout=8)
except subprocess.TimeoutExpired:
    proc.kill()
print("done", res, prefix, outdir, W, H)
