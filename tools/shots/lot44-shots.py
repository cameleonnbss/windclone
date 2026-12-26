#!/usr/bin/env python3
"""Captures reelles QEMU du lot 44 (avant/apres, 1024x768 et 1920x1080).

Usage: lot44-shots.py <1024|1920> <before|after> <outdir> <iso>
"""
import atexit, importlib.util, os, sys, time, socket

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qd = load("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
at = load("at", os.path.join(ROOT, "tools/tests/apps-test.py"))

res = sys.argv[1] if len(sys.argv) > 1 else "1024"
prefix = sys.argv[2] if len(sys.argv) > 2 else "after"
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot44", prefix)
iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
os.makedirs(outdir, exist_ok=True)

LOG = "/tmp/lot44-%s-%s.log" % (res, prefix)
MON = "/tmp/lot44-%s-%s-mon" % (res, prefix)
QMP = "/tmp/lot44-%s-%s-qmp" % (res, prefix)
disk = "/tmp/lot44-%s-%s-disk.img" % (res, prefix)
for f in (LOG, MON, QMP, disk):
    try:
        os.remove(f)
    except FileNotFoundError:
        pass
with open(disk, "wb") as fh:
    fh.truncate(64 * 1024 * 1024)

proc = at.spawn(iso, disk, LOG, MON, QMP)
m = None
_cleaned = [False]


def cleanup():
    if _cleaned[0]:
        return
    _cleaned[0] = True
    try:
        if m is not None:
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
    except Exception:
        try:
            proc.kill()
        except Exception:
            pass


atexit.register(cleanup)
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


def shot(name):
    png = os.path.join(outdir, "%s-%s-%s.png" % (prefix, res, name))
    qd._shot_png(m, png)
    print("shot", png)


def run_open(name, marker):
    mark = len(at.read_log(LOG))
    m.qmp.chord("meta_l-r")
    at.wait_serial(LOG, r"wm: run dialog opened", 20, after=mark)
    m.type_text(name)
    m.key("ret")
    at.wait_serial(LOG, marker, 40, after=mark)
    time.sleep(0.5)


def start_pin(index, marker):
    sx, sy = qd._wc_start_button(LOG, H)
    mark = len(at.read_log(LOG))
    m.click(sx, sy)
    at.wait_serial(LOG, r"wm: start menu opened", 20, after=mark)
    left = qd.menu_x()
    top = qd.menu_pinned_top(H)
    grid_x = left + (qd.MENU_W - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    x = grid_x + col * 126 + 60
    y = top + qd.MENU_HEADER_H + 26 + row * (qd.MENU_TILE_H + qd.MENU_GRID_GAP) + qd.MENU_TILE_H // 2
    m.click(x, y)
    at.wait_serial(LOG, marker, 30, after=mark)
    time.sleep(0.5)


qd._wc_clean_desktop(m, W, H)
time.sleep(0.5)

# 1. Notepad Save As dialog: tree, filter chips and address bar.
run_open("notepad", r"wm: note opened via shell")
m.type_text("capture lot 44")
time.sleep(0.3)
mark = len(at.read_log(LOG))
m.key("ctrl-s")
at.wait_serial(LOG, r"wm: notewin dialog /tmp \d+ entries", 20, after=mark)
time.sleep(0.6)
shot("dialogue-bloc-notes")
m.key("esc")
time.sleep(0.3)

# 2. Paint Save As dialog: PNG filter chip and folder tree.
run_open("paint", r"wm: paint opened via shell")
m.click(320, 243)
time.sleep(0.3)
mark = len(at.read_log(LOG))
m.key("s")
at.wait_serial(LOG, r"paint: save as \(type name, Enter\)", 20, after=mark)
time.sleep(0.6)
shot("dialogue-paint")
m.key("esc")
time.sleep(0.3)

# 3. WordPad Save As dialog.
start_pin(9, r"wordpad: opened new")
m.type_text("capture lot 44")
time.sleep(0.3)
mark = len(at.read_log(LOG))
m.key("ctrl-s")
at.wait_serial(LOG, r"wordpad: save dialog", 20, after=mark)
time.sleep(0.6)
shot("dialogue-wordpad")
m.key("esc")
time.sleep(0.3)

# 4. Notepad text context menu (select all, copy, paste).
run_open("notepad", r"wm: note opened via shell")
m.type_text("Texte du lot 44")
time.sleep(0.3)
m.right_click(300, 200)
time.sleep(0.6)
shot("menu-contextuel-bloc-notes")
m.key("esc")
time.sleep(0.3)

# 5. Explorer address bar context menu.
mark = len(at.read_log(LOG))
m.double_click(qd.ICON_X + qd.ICON_W // 2, 108 + 30)
at.wait_serial(LOG, r"wm: explorer opened", 30, after=mark)
time.sleep(0.5)
m.right_click(500, 185)
time.sleep(0.6)
shot("menu-contextuel-explorateur")
m.key("esc")
time.sleep(0.3)

# 6. Browser address menu then tab menu.
run_open("browser", r"wm: program window opened 'browser'")
time.sleep(1.0)
m.click(300, 133)
time.sleep(0.3)
m.type_text("/docs")
time.sleep(0.4)
m.right_click(300, 133)
time.sleep(0.6)
shot("menu-contextuel-navigateur-adresse")
m.key("esc")
time.sleep(0.3)
m.right_click(210, 111)
time.sleep(0.6)
shot("menu-contextuel-navigateur-onglet")
m.key("esc")
time.sleep(0.3)

# 7. Snap layouts chooser (Win+Z) on the Notepad window in front.
# Close the browser window with its title button to keep Notepad visible.
m.click(*qd.title_button((150, 56, 640, 420), 2))
time.sleep(0.6)
# Focus Notepad via its taskbar button or click its body area.
m.click(200, 300)
time.sleep(0.3)
mark = len(at.read_log(LOG))
m.qmp.chord("meta_l-z")
at.wait_serial(LOG, r"wm: snap layout open", 20, after=mark)
time.sleep(0.6)
shot("dispositions")
m.key("esc")
time.sleep(0.3)

# 8. Alt+Tab real preview with two windows open.
start_pin(0, r"shell: launched 'calc' from the start menu")
time.sleep(0.6)
m.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "alt"}}}])
m.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "tab"}}}])
m.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "tab"}}}])
time.sleep(0.9)
shot("apercu-alttab")
m.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "alt"}}}])
time.sleep(0.3)

cleanup()
print("done", res, prefix, outdir, W, H)
