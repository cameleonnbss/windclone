#!/usr/bin/env python3
"""Captures reelles QEMU lot 45 (gestes et raccourcis Windows 11).

Usage: lot45-shots.py <1024|1920> <before|after> <outdir> <iso> [multi|deskkbd|exkbd]

Chaque etape produit les memes prises avant/apres : le script ne contient
aucune assertion sur les nouveautes, il marche donc sur l'ISO de reference
comme sur l'ISO livree.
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
outdir = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "captures/apps-look/lot45", prefix)
iso = sys.argv[4] if len(sys.argv) > 4 else os.path.join(ROOT, "windclone.iso")
step = sys.argv[5] if len(sys.argv) > 5 else "multi"
os.makedirs(outdir, exist_ok=True)

LOG = "/tmp/lot45-%s-%s-%s.log" % (step, res, prefix)
MON = "/tmp/lot45-%s-%s-%s-mon" % (step, res, prefix)
QMP = "/tmp/lot45-%s-%s-%s-qmp" % (step, res, prefix)
disk = "/tmp/lot45-%s-%s-%s.img" % (step, res, prefix)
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
qd.LOG = LOG


def shot(name):
    png = os.path.join(outdir, "%s-%s-%s.png" % (prefix, res, name))
    qd._shot_png(m, png)
    print("shot", png)


def mod_click(qcode, x, y):
    ev = lambda down: [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": qcode}}}]
    m.qmp.cmd("input-send-event", events=ev(True))
    time.sleep(0.15)
    m.click(x, y)
    time.sleep(0.15)
    m.qmp.cmd("input-send-event", events=ev(False))
    time.sleep(0.15)


def make_desktop_file(name):
    mark = len(at.read_log(LOG))
    qd._ui_term_type(m, W, H, "echo x > /Bureau/%s\n" % name)
    at.wait_serial(LOG, r"wm: bureau file %s at " % name.replace(".", r"\."), 25, after=mark)
    time.sleep(0.35)


qd._wc_clean_desktop(m, W, H)
time.sleep(0.4)

if step == "multi":
    for fn in ("un.txt", "deux.txt", "trois.txt"):
        make_desktop_file(fn)
    qd._wc_clean_desktop(m, W, H)
    time.sleep(0.4)
    m.click(148, 68)
    time.sleep(0.35)
    mod_click("shift", 148, 228)
    time.sleep(0.5)
    shot("desktop-selection-multiple")
    m.right_click(148, 148)
    time.sleep(0.6)
    shot("desktop-menu-contextuel-multiple")
elif step == "exkbd":
    # Two text files in Documents, then Shift+Down in the Explorer list: the
    # after ISO extends the selection to both rows, the before ISO only keeps
    # the first row (arrows used to pilot the sidebar tree only).
    for fn in ("a1.txt", "a2.txt"):
        mark = len(at.read_log(LOG))
        qd._ui_term_type(m, W, H, "echo x > /docs/%s\n" % fn)
        at.wait_serial(LOG, r"shell: echo exited with 0", 25, after=mark)
        time.sleep(0.3)
    qd._wc_clean_desktop(m, W, H)
    time.sleep(0.4)
    m.qmp.chord("meta_l-e")
    at.wait_serial(LOG, r"wm: explorer tab DOCS", 25)
    time.sleep(0.7)
    m.click(400, 245)
    time.sleep(0.35)
    ev = lambda down: [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": "shift"}}}]
    m.qmp.cmd("input-send-event", events=ev(True))
    time.sleep(0.15)
    m.key("down")
    time.sleep(0.35)
    m.qmp.cmd("input-send-event", events=ev(False))
    time.sleep(0.6)
    shot("explorer-selection-plage")
elif step == "deskkbd":
    # Clear any selection, then Ctrl+A: the after ISO selects every desktop
    # item (arrows, F2, Delete, F5 and Enter are exercised by `deskkbd`).
    qd._wc_clean_desktop(m, W, H)
    time.sleep(0.3)
    m.click(600, 400)
    time.sleep(0.35)
    m.key("ctrl-a")
    time.sleep(0.6)
    shot("desktop-raccourcis-clavier")

cleanup()
print("done", step, res, prefix, outdir, W, H)
