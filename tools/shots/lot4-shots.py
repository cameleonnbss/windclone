#!/usr/bin/env python3
"""Capture reelle QEMU des applis du lot 4 (avant/apres, 1024 et 1920).

Usage: lot4-shots.py <1024|1920> <before|after> [outdir] [iso]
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
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot4", prefix)
iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
os.makedirs(outdir, exist_ok=True)
LOG, MON, QMP = "/tmp/lot4-%s.log" % res, "/tmp/lot4-%s-mon" % res, "/tmp/lot4-%s-qmp" % res
disk = "/tmp/lot4-%s-disk.img" % res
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
    ppm = "/tmp/lot4-%s-%s.ppm" % (res, name)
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
    time.sleep(0.8)


def close_app(marker):
    mark = len(at.read_log(LOG))
    m.key("alt-f4")
    wait_quiet(marker, 10, after=mark)
    time.sleep(0.7)


# --- Etat du bureau et du menu Demarrer (avant et apres) ---
shot("bureau")
mark = len(at.read_log(LOG))
m.click(*qd.start_button())
at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
time.sleep(0.5)
if prefix == "after":
    qd.menu_open_all(m, W, H)
    time.sleep(0.6)
shot("demarrer-apps")
m.key("esc")
time.sleep(0.4)
m.key("esc")
time.sleep(0.5)

if prefix == "after":
    # --- Camera : deux photos puis une video, galerie visible ---
    open_search("camera", r"camera: opened")
    cx, cy, cw, ch = 121, 108, 778, 521
    sx = cx + 18 + (cw - 252 - 190) // 2
    sy = cy + ch - 54
    m.click(sx + 95, sy + 18)
    wait_quiet(r"camera: photo saved #1", 8)
    m.click(sx + 95, sy + 18)
    wait_quiet(r"camera: photo saved #2", 8)
    m.click(cx + cw - 252 + 172, cy + 23)
    wait_quiet(r"camera: mode video", 8)
    m.click(sx + 95, sy + 18)
    wait_quiet(r"camera: video started", 8)
    time.sleep(1.3)
    m.click(sx + 95, sy + 18)
    wait_quiet(r"camera: video saved #1", 8)
    time.sleep(0.6)
    shot("camera")
    close_app(r"camera: closed")

    # --- Contacts : fiche de Camille Martin ---
    open_search("contacts", r"contacts: opened")
    m.click(131 + 100, 128 + 64 + 56 + 26)
    wait_quiet(r"contacts: select Camille Martin", 8)
    time.sleep(0.6)
    shot("contacts")
    close_app(r"contacts: closed")

    # --- Telephone : appel en cours vers Camille Martin ---
    open_search("phone", r"phone: opened")
    m.click(141 + 100, 118 + 56 + 56 + 26)
    wait_quiet(r"phone: select Camille Martin", 8)
    bx, by = 141 + 258, 118 + 188
    m.click(bx + 93, by + 20)
    wait_quiet(r"phone: calling Camille Martin", 8)
    time.sleep(1.4)
    shot("telephone")
    mark = len(at.read_log(LOG))
    m.click(bx + 93, by + 20)
    wait_quiet(r"phone: call ended Camille Martin", 8, after=mark)
    time.sleep(0.5)
    shot("telephone-journal")
    close_app(r"phone: closed")

    # --- To Do : liste Travail avec une tache ajoutee ---
    open_search("todo", r"todo: opened")
    wait_quiet(r"todo: (seeded 4 tasks|loaded \d+ tasks)", 8)
    m.click(131 + 100, 123 + 72 + 46 + 20)
    wait_quiet(r"todo: list travail", 8)
    m.click(131 + 758 - 136 + 56, 123 + 18 + 16)
    wait_quiet(r"todo: add focus", 8)
    m.type_text("Appeler le garage")
    mark = len(at.read_log(LOG))
    m.key("ret")
    wait_quiet(r"todo: added Appeler le garage", 12, after=mark)
    time.sleep(0.8)
    shot("todo")
    close_app(r"todo: closed")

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
