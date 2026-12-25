#!/usr/bin/env python3
"""End-to-end QEMU smoke test for WindClone's fourth wave of real applications.

Boots the ISO without a network card and drives each app with PS/2 mouse and
keyboard:
  - Magnétophone: SB16 ADC capture, WAV save, playback.
  - Visionneuse PDF: text extraction from uncompressed and FlateDecode streams,
    page navigation.
  - Lecteur multimédia: playlist add/remove/loop/play.
  - Bloc-notes: tabs (Ctrl+T / Ctrl+W) and search (Ctrl+F).
  - Gestionnaire des tâches: CPU percentage and refresh.
  - Calculatrice: scientific mode and memory (M+/MR/MC).
Captures screenshots in /tmp/wc-app4-*.png.
Usage: apps4-test.py <iso> [disk]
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

LOG, MON, QMP = "/tmp/wc-app4-1.log", "/tmp/wc-app4-1-mon", "/tmp/wc-app4-1-qmp"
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
           "-net", "none",
           "-audiodev", "wav,id=snd0,path=/tmp/wc-app4-audio.wav",
           "-device", "sb16,audiodev=snd0",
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
        try:
            PROC[0].kill()
        except Exception:
            pass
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
    return mark


def close_window(m, rect):
    bx, by = qd.title_button(rect, 2)
    m.click(bx, by)
    time.sleep(0.4)


def main():
    if len(sys.argv) < 2:
        print("usage: apps4-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-app4-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk)
    qd.LOG = LOG
    try:
        # ---------------- Magnétophone: capture, save, play ----------------
        open_pin(m, W, H, 4, r"recorder: opened")
        mark = len(read_log())
        # Click the red "Enregistrer" button in the client area.
        m.click(150 + 1 + 60, 90 + qd.TITLE_H + 20)
        wait_serial(r"recorder: recorded \d+ samples @ 8000 Hz", 30, after=mark)
        mark = len(read_log())
        m.key("s")
        wait_serial(r"recorder: saved /tmp/enregistrement\.wav \d+ bytes", 20, after=mark)
        mark = len(read_log())
        m.key("p")
        wait_serial(r"recorder: played", 30, after=mark)
        time.sleep(0.3)
        m.shot("/tmp/wc-app4-recorder.png")
        mark = len(read_log())
        m.key("q")
        wait_serial(r"recorder: closed", 20, after=mark)
        time.sleep(0.3)

        # ---------------- Visionneuse PDF: 2 pages, FlateDecode -----------
        mark = len(read_log())
        m.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened", 20, after=mark)
        m.type_text("pdf")
        m.key("ret")
        wait_serial(r"wm: run 'pdf'", 20, after=mark)
        wait_serial(r"pdf: opened /docs/demo\.pdf pages=2 lines=\d+", 20, after=mark)
        mark = len(read_log())
        m.key("n")
        wait_serial(r"pdf: page 2/2", 20, after=mark)
        time.sleep(0.3)
        m.shot("/tmp/wc-app4-pdf.png")
        mark = len(read_log())
        m.key("q")
        wait_serial(r"pdf: closed", 20, after=mark)
        time.sleep(0.3)

        # ---------------- Media player: playlist ---------------------------
        open_pin(m, W, H, 3, r"media: opened 2 files")
        mark = len(read_log())
        m.key("a")
        wait_serial(r"media: playlist add Musique/bonjour\.wav 1", 20, after=mark)
        mark = len(read_log())
        m.key("l")
        wait_serial(r"media: playlist loop on", 20, after=mark)
        mark = len(read_log())
        m.key("p")
        wait_serial(r"media: playlist play 1 tracks", 20, after=mark)
        wait_serial(r"media: played Musique/bonjour\.wav", 30, after=mark)
        time.sleep(0.3)
        m.shot("/tmp/wc-app4-playlist.png")
        mark = len(read_log())
        m.key("d")
        wait_serial(r"media: playlist remove Musique/bonjour\.wav 0", 20, after=mark)
        mark = len(read_log())
        m.key("q")
        wait_serial(r"media: closed", 20, after=mark)
        time.sleep(0.3)

        # ---------------- Notepad: tabs + search ---------------------------
        open_pin(m, W, H, 5, r"shell: launched 'note' from the start menu")
        time.sleep(0.4)
        m.type_text("alpha beta alpha")
        mark = len(read_log())
        m.key("ctrl-t")
        wait_serial(r"notewin: tab new 2", 20, after=mark)
        m.type_text("second document")
        mark = len(read_log())
        m.key("ctrl-f")
        time.sleep(0.2)
        m.type_text("second\n")
        wait_serial(r"notewin: find second at 0", 20, after=mark)
        time.sleep(0.3)
        m.shot("/tmp/wc-app4-notepad-tabs.png")
        m.key("esc")                          # close find dialog
        time.sleep(0.2)
        mark = len(read_log())
        m.key("ctrl-w")
        wait_serial(r"notewin: tab close confirm", 20, after=mark)
        m.key("n")                            # discard the tab's edits
        wait_serial(r"notewin: tab closed 1", 20, after=mark)
        close_window(m, (120, 60, 700, 500))
        m.key("n")
        time.sleep(0.4)

        # ---------------- Task manager: CPU refresh ------------------------
        open_pin(m, W, H, 8, r"taskmgr: opened")
        mark = len(read_log())
        m.key("r")
        wait_serial(r"taskmgr: refresh", 20, after=mark)
        wait_serial(r"taskmgr: cpu total \d+%", 20, after=mark)
        time.sleep(0.4)
        m.shot("/tmp/wc-app4-taskmgr.png")
        mark = len(read_log())
        m.key("q")
        wait_serial(r"taskmgr: closed", 20, after=mark)
        time.sleep(0.3)

        # ---------------- Calculator: scientific memory --------------------
        open_pin(m, W, H, 0, r"calc: ready")
        time.sleep(0.3)
        m.type_text("7*6")
        mark = len(read_log())
        m.key("m")
        wait_serial(r"calc: memoire stockee", 20, after=mark)
        mark = len(read_log())
        m.key("c")
        wait_serial(r"calc: cleared", 20, after=mark)
        mark = len(read_log())
        m.key("r")
        wait_serial(r"calc: memoire rappelee", 20, after=mark)
        mark = len(read_log())
        m.type_text("\n")
        wait_serial(r"calc: 7 \* 6 = 42", 20, after=mark)
        time.sleep(0.3)
        m.shot("/tmp/wc-app4-calc.png")
        mark = len(read_log())
        m.key("q")
        wait_serial(r"calc: closed", 20, after=mark)
        time.sleep(0.3)

        print("    ok: Magnétophone, Visionneuse PDF, playlist, onglets/recherche, CPU, mémoire calculatrice")
    finally:
        quit(proc, m)


if __name__ == "__main__":
    main()
