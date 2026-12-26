#!/usr/bin/env python3
"""Captures reelles QEMU du lot 43 (avant/apres, 1024x768 et 1920x1080).

Usage: lot43-shots.py <1024|1920> <before|after> <outdir> <iso>
"""
import atexit, importlib.util, os, sys, time, socket, subprocess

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
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot43", prefix)
iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
os.makedirs(outdir, exist_ok=True)

LOG, MON, QMP = "/tmp/lot43-%s-%s.log" % (res, prefix), "/tmp/lot43-%s-%s-mon" % (res, prefix), "/tmp/lot43-%s-%s-qmp" % (res, prefix)
disk = "/tmp/lot43-%s-%s-disk.img" % (res, prefix)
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


def term_cmd(cmd, pat):
    mark = len(at.read_log(LOG))
    tw = min(qd.TERM_W, W - 40)
    tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
    m.click(tx + 80, ty + qd.TITLE_H + 40)
    time.sleep(0.3)
    m.type_text(cmd)
    at.wait_serial(LOG, pat, 25, after=mark)


# Fixtures in Documents/Lot43: a subfolder and four files.
term_cmd("md /docs/Lot43\n", r"shell: md docs/Lot43")
term_cmd("md /docs/Lot43/cible\n", r"shell: md docs/Lot43/cible")
for name in ("alpha.txt", "beta.txt", "copier.txt", "glisser.txt"):
    term_cmd("copy /docs/commandes.txt /docs/Lot43/%s\n" % name,
             r"shell: copied /docs/commandes\.txt -> /docs/Lot43/%s \(486 bytes\)" % name.replace(".", r"\."))
qd._wc_clean_desktop(m, W, H)
time.sleep(0.5)

# 1. Complete desktop context menu.
m.right_click(W // 2, 24)
at.wait_serial(LOG, r"wm: context menu desktop", 20)
time.sleep(0.5)
shot("menu-bureau")
m.key("esc")
time.sleep(0.4)

# Open Explorer on Documents/Lot43.
m.double_click(qd.ICON_X + qd.ICON_W // 2, 108 + 30)
at.wait_serial(LOG, r"wm: explorer opened", 30)
time.sleep(0.5)
mark = len(at.read_log(LOG))
m.key("ctrl-l")
at.wait_serial(LOG, r"wm: explorer address edit ctrl-l", 20, after=mark)
m.type_text("C:/Users/user/Documents/Lot43")
m.key("ret")
at.wait_serial(LOG, r"wm: explorer address docs/Lot43", 20, after=mark)
at.wait_serial(LOG, r"wm: explorer rows 5", 20, after=mark)
time.sleep(0.5)

# 2. Explorer file context menu.
m.right_click(400, 271)
at.wait_serial(LOG, r"wm: explorer context menu alpha\.txt", 20)
time.sleep(0.5)
shot("menu-fichier")

# 3. File Properties: General then Details, from the open context menu.
mark = len(at.read_log(LOG))
m.click(450, 348)
at.wait_serial(LOG, r"wm: explorer context properties", 20, after=mark)
at.wait_serial(LOG, r"wm: explorer properties alpha\.txt", 20, after=mark)
at.wait_serial(LOG, r"props: general name=alpha\.txt", 20, after=mark)
time.sleep(0.5)
shot("proprietes-general")
mark = len(at.read_log(LOG))
m.click(444, 214)
at.wait_serial(LOG, r"wm: explorer properties tab details", 20, after=mark)
at.wait_serial(LOG, r"props: details name=alpha\.txt", 20, after=mark)
time.sleep(0.5)
shot("proprietes-details")
mark = len(at.read_log(LOG))
m.click(500, 400)
at.wait_serial(LOG, r"wm: explorer properties closed", 20, after=mark)
time.sleep(0.4)

# 4. Drag/drop between folders: move glisser.txt, Ctrl-copy copier.txt, then
# show the target folder with both files.
mark = len(at.read_log(LOG))
m.drag(400, 245 + 4 * 26, 0, -4 * 26)
at.wait_serial(LOG, r"wm: explorer drop docs/Lot43/glisser\.txt -> docs/Lot43/cible/glisser\.txt", 20, after=mark)
at.wait_serial(LOG, r"explorer: drop move glisser\.txt", 20, after=mark)
time.sleep(0.5)
mark = len(at.read_log(LOG))
m.move_to(400, 245 + 3 * 26)
time.sleep(0.2)
m.qmp.key_event("ctrl", True)
time.sleep(0.25)
m.qmp.button("left", True)
time.sleep(0.3)
m.move_rel(0, -3 * 26)
time.sleep(0.4)
at.wait_serial(LOG, r"wm: drag cursor copy", 15, after=mark)
m.qmp.button("left", False)
time.sleep(0.4)
at.wait_serial(LOG, r"wm: explorer drop docs/Lot43/copier\.txt -> docs/Lot43/cible/copier\.txt", 20, after=mark)
at.wait_serial(LOG, r"explorer: drop copy copier\.txt", 20, after=mark)
m.qmp.key_event("ctrl", False)
time.sleep(0.5)
mark = len(at.read_log(LOG))
m.double_click(400, 245)
at.wait_serial(LOG, r"wm: explorer enter docs/Lot43/cible", 20, after=mark)
at.wait_serial(LOG, r"wm: explorer rows 2", 20, after=mark)
time.sleep(0.5)
shot("glisser-deposer")

cleanup()
print("done", res, prefix, outdir, W, H)
