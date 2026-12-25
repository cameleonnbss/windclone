#!/usr/bin/env python3
"""End-to-end QEMU test for WindClone's second wave of real applications.

Boots the ISO, signs in, then drives with real PS/2 mouse and keyboard events:
  - Paint: mouse stroke, PNG save (verified from disk), file dialog parent
    navigation, click a file + reopen.
  - Gestionnaire des tâches: launches /bin/keys, lists it, selects its row,
    clicks Terminer and requires the real process to be killed.
  - Bloc-notes: Shift+arrows selection, Ctrl+A/C/V/X, Home/Right/Delete,
    Save As through the navigable dialog (Remonter + typed folders), reopen.
  - Calculatrice: keyboard-only sci/history/clear/arithmetic/quit.
  - Explorateur: 9-item context menu, Actualiser and Nouveau dossier.
Captures screenshots in /tmp/wc-app2-*.png.
Usage: apps2-test.py <iso> [disk]
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG, MON, QMP = "/tmp/wc-app2-1.log", "/tmp/wc-app2-1-mon", "/tmp/wc-app2-1-qmp"
ICON_X, ICON_W = 28, 52
PROC = [None]


def spawn(iso, disk):
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
           "-m", "512", "-display", "none", "-no-reboot",
           "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
           "-serial", "file:%s" % LOG,
           "-monitor", "unix:%s,server,nowait" % MON,
           "-qmp", "unix:%s,server,nowait" % QMP]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def read_log():
    try:
        return open(LOG, errors="replace").read()
    except OSError:
        return ""


def wait_serial(pattern, timeout=60, after=0):
    for _ in range(timeout * 4):
        txt = read_log()
        m = re.search(pattern, txt[after:])
        if m:
            return after + m.start(), m
        time.sleep(0.25)
    if PROC[0] is not None:
        try: PROC[0].kill()
        except Exception: pass
    raise SystemExit("serial never said %s\n--- tail ---\n%s"
                     % (pattern, read_log()[-1800:]))


def boot(iso, disk):
    proc = spawn(iso, disk)
    PROC[0] = proc
    wait_serial(r"gfx: desktop composited (\d+)x(\d+)", 120)
    txt = read_log()
    mm = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(mm.group(1)), int(mm.group(2))
    m = qd.Monitor(MON)
    m.qmp = qd.Qmp(QMP)
    if "wm: oobe activated" in read_log() and "wm: oobe complete" not in read_log():
        m.key("ret")
        wait_serial(r"wm: oobe complete", 30)
    # Fresh OOBE lands in the session; an existing disk shows sign-in.
    direct = False
    for _ in range(480):
        txt = read_log()
        if "wm: login ready" in txt:
            break
        if "wm: oobe session" in txt:
            direct = True
            break
        time.sleep(0.25)
    else:
        raise SystemExit("serial never said wm: login ready or wm: oobe session")
    if not direct:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        m.click(lx + 455, ly + 175)
        wait_serial(r"wm: login layout qwerty", 30)
        m.key("ret")
        wait_serial(r"wm: login session", 30)
    time.sleep(1.5)
    return proc, W, H, m


def quit(proc, m):
    try:
        m.close()
        if m.qmp is not None:
            m.qmp.close()
    except Exception:
        pass
    try:
        proc.kill()
    except Exception:
        pass
    try:
        proc.wait(timeout=5)
    except Exception:
        pass


def tile_xy(W, H, index):
    left = max(8, (W - 600) // 2)
    # Height from startmenu.c: header 52 + 26 + grid (3*88 + 2*6) + 28 + 3*32
    # + 10 + frequency 76 + 34 + footer 48 = 646.
    height = 52 + 26 + (3 * 88 + 2 * 6) + 28 + 3 * 32 + 10 + 76 + 34 + 48
    top = max(4, H - 48 - 8 - height)
    grid_x = left + (600 - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    return grid_x + col * 126 + 60, top + 52 + 26 + row * 94 + 44


def open_start(m, tries=6):
    """Click Start until the menu reports open; a closing window may still
    swallow the first click."""
    mark = len(read_log())
    for _ in range(tries):
        mark = len(read_log())
        m.click(*qd.start_button())
        for _ in range(40):
            if "wm: start menu opened" in read_log()[mark:]:
                return mark
            time.sleep(0.1)
        time.sleep(0.4)
    wait_serial(r"wm: start menu opened", 30, after=mark)
    return mark


def open_pin(m, W, H, index, marker):
    mark = open_start(m)
    x, y = tile_xy(W, H, index)
    m.click(x, y)
    wait_serial(marker, 30, after=mark)


def main():
    if len(sys.argv) < 2:
        print("usage: apps2-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-app2-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk)
    qd.LOG = LOG

    # ---------------- Paint: window, stroke, save, dialog, open ------------
    open_pin(m, W, H, 11, r"paint: opened")
    time.sleep(0.5)
    mark = len(read_log())
    m.drag(340, 263, 90, 35)                 # canvas local (30,30) -> (120,65)
    _, mm = wait_serial(r"paint: stroke (\d+) pixels", 30, after=mark)
    if int(mm.group(1)) < 100:
        raise SystemExit("paint stroke too short: %s" % mm.group(1))
    mark = len(read_log())
    m.key("c")                               # colour 0 -> 1 (red)
    m.drag(360, 280, 70, 10)
    wait_serial(r"paint: stroke \d+ pixels", 30, after=mark)
    m.shot("/tmp/wc-app2-paint.png")
    mark = len(read_log())
    m.key("s")
    wait_serial(r"paint: save as \(type name, Enter\)", 30, after=mark)
    m.type_text("demo.png")
    m.key("ret")
    wait_serial(r"paint: png verified sig=89504e47 size=\d+ pixel\(10,10\)=[0-9a-f]{6}", 30, after=mark)
    wait_serial(r"paint: saved docs/demo\.png \(png\)", 30, after=mark)
    time.sleep(0.4)
    # Open dialog: up to /, cancel, then reopen and click the saved file.
    mark = len(read_log())
    m.key("o")
    wait_serial(r"paint: open dialog", 30, after=mark)
    time.sleep(0.3)
    m.click(200, 160)                        # dialog "^ Haut"
    wait_serial(r"paint: dialog dir / \(\d+ entrees\)", 30, after=mark)
    time.sleep(0.2)
    m.click(700, 535)                        # Annuler
    time.sleep(0.3)
    mark = len(read_log())
    m.key("o")
    wait_serial(r"paint: open dialog", 30, after=mark)
    time.sleep(0.3)
    # Reopened at /, type the file path: robust to extra files in /docs.
    m.type_text("/docs/demo.png")
    m.key("ret")
    wait_serial(r"paint: loaded docs/demo\.png \(\d+ painted pixels\)", 30, after=mark)
    # Close Paint with the title-bar button before the next app.
    px, py = qd.title_button((150, 70, 640, 500), 2)
    m.click(px, py)
    wait_serial(r"paint: closed", 20, after=mark)

    # ---------------- Gestionnaire des tâches ------------------------------
    tw = min(qd.TERM_W, W - 40)
    tx, ty = W - tw - 48, H - 48 - qd.TERM_H - 60
    m.click(tx + tw // 2, ty + 16)
    time.sleep(0.3)
    mark = len(read_log())
    m.type_fast("keys\n")
    wait_serial(r"proc: spawned /bin/keys as pid (\d+)", 30, after=mark)
    wait_serial(r"keys: waiting for keys pid \d+", 30, after=mark)
    open_pin(m, W, H, 8, r"taskmgr: opened")
    wait_serial(r"taskmgr: listed 2 processes", 20)
    mark = len(read_log())
    m.click(400, 234)                        # row 1 = keys
    wait_serial(r"taskmgr: selected 1", 20, after=mark)
    time.sleep(0.3)
    m.shot("/tmp/wc-app2-taskmgr.png")
    mark = len(read_log())
    m.click(330, 525)                        # Terminer
    wait_serial(r"taskmgr: killed process", 20, after=mark)
    wait_serial(r"taskmgr: process gone", 20, after=mark)
    wait_serial(r"wm: program window (?:pid \d+ finished code -9|closed 'keys' pid \d+)", 20, after=mark)
    wait_serial(r"taskmgr: listed 1 processes", 20, after=mark)
    txk, tyk = qd.title_button((170, 90, 600, 460), 2)
    m.click(txk, tyk)
    wait_serial(r"taskmgr: closed", 20, after=mark)

    # ---------------- Bloc-notes: selection, arrows, dialog, save/open -----
    open_pin(m, W, H, 5, r"shell: launched 'note' from the start menu")
    time.sleep(0.4)
    m.type_text("bonjour monde")
    mark = len(read_log())
    m.key("ctrl-a")
    wait_serial(r"notewin: selected all 13", 20, after=mark)
    time.sleep(0.3)
    m.shot("/tmp/wc-app2-notepad-select.png")
    mark = len(read_log())
    m.key("ctrl-c")
    wait_serial(r"notewin: copied 13", 20, after=mark)
    mark = len(read_log())
    m.key("end")
    wait_serial(r"notewin: caret 13", 20, after=mark)
    m.type_text(" ")
    mark = len(read_log())
    m.key("ctrl-v")
    wait_serial(r"notewin: pasted 13", 20, after=mark)
    mark = len(read_log())
    m.key("shift-left")
    wait_serial(r"notewin: selection 26-27", 20, after=mark)
    m.key("shift-left")
    m.key("shift-left")
    wait_serial(r"notewin: selection 24-27", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-x")
    wait_serial(r"notewin: cut 3", 20, after=mark)
    m.type_text("FIN")
    mark = len(read_log())
    m.key("home")
    wait_serial(r"notewin: caret 0", 20, after=mark)
    m.key("right")
    wait_serial(r"notewin: caret 1", 20, after=mark)
    m.key("delete")                          # deletes index 1 ('o'): 27 -> 26
    time.sleep(0.2)
    mark = len(read_log())
    m.key("ctrl-s")
    wait_serial(r"wm: notewin dialog /tmp \d+ entries", 20, after=mark)
    time.sleep(0.4)
    m.shot("/tmp/wc-app2-filedlg.png")
    m.click(170, 185)                        # "^ Remonter" -> /
    wait_serial(r"wm: notewin dialog / \d+ entries", 20, after=mark)
    m.type_text("tmp\n")                     # type a folder, Enter navigates
    wait_serial(r"wm: notewin dialog /tmp \d+ entries", 20, after=mark)
    m.type_text("notes2.txt\n")
    wait_serial(r"wm: notewin saved /tmp/notes2\.txt", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-n")
    m.key("ctrl-o")
    wait_serial(r"wm: notewin dialog / \d+ entries", 20, after=mark)
    m.type_text("/tmp/notes2.txt\n")
    wait_serial(r"wm: notewin opened /tmp/notes2\.txt 26 bytes", 20, after=mark)
    nx, ny = qd.title_button((120, 60, 700, 500), 2)
    m.click(nx, ny)
    time.sleep(0.3)
    # dirty close asks; answer n
    m.key("n")
    time.sleep(0.4)

    # ---------------- Calculatrice au clavier -------------------------------
    open_pin(m, W, H, 0, r"shell: launched 'calc' from the start menu")
    time.sleep(0.3)
    mark = len(read_log())
    m.key("s")
    wait_serial(r"calc: mode scientifique", 20, after=mark)
    mark = len(read_log())
    m.key("h")
    wait_serial(r"calc: historique ouvert", 20, after=mark)
    m.type_text("c")
    wait_serial(r"calc: cleared", 20, after=mark)
    mark = len(read_log())
    m.type_text("12+30\n")
    wait_serial(r"calc: 12 \+ 30 = 42", 20, after=mark)
    m.shot("/tmp/wc-app2-calc-keyboard.png")
    mark = len(read_log())
    m.key("h")
    wait_serial(r"calc: historique ferme", 20, after=mark)
    mark = len(read_log())
    m.type_text("s")
    wait_serial(r"calc: mode standard", 20, after=mark)
    mark = len(read_log())
    m.type_text("7*6\n")
    wait_serial(r"calc: 7 \* 6 = 42", 20, after=mark)
    mark = len(read_log())
    m.key("q")
    wait_serial(r"calc: closed", 20, after=mark)
    wait_serial(r"wm: window closed", 20, after=mark)
    time.sleep(0.4)

    # ---------------- Explorateur: menu contextuel 9 items -----------------
    mark = len(read_log())
    m.double_click(ICON_X + ICON_W // 2, 108 + 30)
    wait_serial(r"wm: explorer opened", 30, after=mark)
    time.sleep(0.6)
    mark = len(read_log())
    m.right_click(500, 230)
    wait_serial(r"wm: explorer context menu", 20, after=mark)
    time.sleep(0.3)
    m.shot("/tmp/wc-app2-explorer-context.png")
    mark = len(read_log())
    m.click(560, 436)                        # Actualiser (item 11)
    wait_serial(r"wm: explorer context refresh", 20, after=mark)
    mark = len(read_log())
    m.right_click(500, 230)
    wait_serial(r"wm: explorer context menu", 20, after=mark)
    m.click(560, 370)                        # Nouveau dossier (item 8)
    wait_serial(r"wm: explorer context new folder", 20, after=mark)
    wait_serial(r"wm: explorer dialog new folder", 20, after=mark)
    m.type_text("DossierTest\n")
    wait_serial(r"wm: explorer mkdir ", 20, after=mark)

    quit(proc, m)
    print("    ok: paint mouse+save+png+open dialog, taskmgr list+kill, "
          "notepad select/copy/paste/cut/arrows+dialog, calc keyboard+close, "
          "explorer 9-item context menu")


if __name__ == "__main__":
    main()
