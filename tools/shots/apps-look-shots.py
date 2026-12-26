#!/usr/bin/env python3
"""Capture real QEMU screendumps of the built-in apps (visual review helper)."""
import importlib.util, os, sys, time, socket, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec); spec.loader.exec_module(qd)
spec2 = importlib.util.spec_from_file_location("at", os.path.join(ROOT, "tools/tests/apps-test.py"))
at = importlib.util.module_from_spec(spec2); spec2.loader.exec_module(at)

iso, outdir, tag = sys.argv[1], sys.argv[2], sys.argv[3]
os.makedirs(outdir, exist_ok=True)
LOG, MON, QMP = "/tmp/wc-shots.log", "/tmp/wc-shots-mon", "/tmp/wc-shots-qmp"
for f in (LOG, MON, QMP):
    try: os.remove(f)
    except FileNotFoundError: pass
disk = "/tmp/wc-shots-disk.img"
with open(disk, "wb") as fh: fh.truncate(64 * 1024 * 1024)
def boot():
    proc = at.spawn(iso, disk, LOG, MON, QMP)
    at.wait_serial(LOG, r"gfx: desktop composited (\d+)x(\d+)", 120)
    txt = at.read_log(LOG)
    mm = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(mm.group(1)), int(mm.group(2))
    m = qd.Monitor(MON)
    m.qmp = qd.Qmp(QMP)
    if "wm: oobe activated" in at.read_log(LOG) and "wm: oobe complete" not in at.read_log(LOG):
        m.key("ret")
        at.wait_serial(LOG, r"wm: oobe complete", 30)
        time.sleep(3)
    else:
        # either login screen or straight to session
        time.sleep(2)
        if "wm: login ready" in at.read_log(LOG) and "wm: login session" not in at.read_log(LOG):
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            m.click(lx + 455, ly + 175)
            at.wait_serial(LOG, r"wm: login layout qwerty", 30)
            m.key("ret")
            at.wait_serial(LOG, r"wm: login session", 30)
    time.sleep(1.5)
    return proc, W, H, m

import re
proc, W, H, m = boot()
qd.LOG = LOG
def shot(name):
    ppm = os.path.join(outdir, name + ".ppm")
    png = os.path.join(outdir, tag + "-" + name + ".png")
    m.shot(ppm)
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", ppm, png], check=True)
    os.remove(ppm)

shot("terminal")
def run_cmd(cmd, pat, timeout=12):
    mark = len(at.read_log(LOG))
    m.qmp.chord("meta_l-r")
    at.wait_serial(LOG, r"wm: run dialog opened", 10, after=mark)
    m.type_text(cmd + "\n")
    try:
        at.wait_serial(LOG, pat, timeout, after=mark)
    except SystemExit:
        print("no marker for", cmd)
    time.sleep(1.0)

def search_cmd(q, pat, timeout=12):
    mark = len(at.read_log(LOG))
    m.click(*qd.start_button())
    at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
    m.type_text(q)
    time.sleep(0.4)
    m.key("ret")
    try:
        at.wait_serial(LOG, pat, timeout, after=mark)
    except SystemExit:
        print("no marker for search", q)
    time.sleep(1.0)
    m.key("esc")

APPS = [
    # slug, pinned Start tile index
    ("calculatrice", 0),
    ("explorateur", 1),
    ("parametres", 2),
    ("lecteur-multimedia", 3),
    ("bloc-notes", 5),
    ("photos", 7),
    ("gestionnaire-taches", 8),
    ("wordpad", 9),
    ("paint", 11),
]
only = sys.argv[4].split(",") if len(sys.argv) > 4 else None
def open_tile(idx):
    mark = len(at.read_log(LOG))
    m.click(*qd.start_button())
    at.wait_serial(LOG, r"wm: start menu opened", 10, after=mark)
    # Pinned tile centres read from a real 1024x768 Start menu capture.
    xs = [325, 455, 584, 714]
    ys = [187, 280, 373]
    x = xs[idx % 4] + (W - 1024) // 2
    y = ys[idx // 4] + (H - 768) // 2
    m.click(x, y)
    time.sleep(1.4)

for slug, idx in APPS:
    if only and slug not in only: continue
    open_tile(idx)
    shot(slug)
    m.key("alt-f4")
    time.sleep(0.7)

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
print("done", outdir)
