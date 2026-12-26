#!/usr/bin/env python3
"""End-to-end QEMU smoke test for WindClone's fifth wave of applications.

Boots the ISO without a network card and drives each app with PS/2 mouse and
keyboard, from both the Start menu and the desktop icon:
  - Calculatrice: keypad clicks 7 * 8 = 56, history panel, standard mode.
  - Paint: mouse strokes, colour swatch, brush size, eraser, PNG image saved in
    /Users/<user> and verified by reading the file back.
  - Outil Capture: rectangle selection on screen, PNG saved in
    /Users/<user>/Pictures, PNG reread and shown as a preview in the tool.
Screenshots are written in /tmp/wc-app6-*.ppm.
Usage: apps6-test.py <iso> [disk]
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG, MON, QMP = "/tmp/wc-app6-1.log", "/tmp/wc-app6-1-mon", "/tmp/wc-app6-1-qmp"
PROC = [None]

CALC_RECT = (200, 80, 360, 520)
PAINT_RECT = (150, 70, 640, 500)
SNIP_RECT = (180, 100, 560, 400)
ICON_CALC = (214, 542)
ICON_PAINT = (294, 542)
ICON_SNIP = (214, 616)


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
                     % (pattern, read_log()[-2200:]))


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


def open_start(m, tries=6):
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


def open_from_start(m, query, marker, after=0):
    mark = open_start(m)
    m.type_text(query)
    wait_serial(r"wm: start search " + query + r" apps=(\d+)", 25, after=mark)
    mark2 = len(read_log())
    m.key("ret")
    wait_serial(marker, 30, after=mark2)
    wait_serial(r"wm: start launch " + query, 10, after=mark2)
    return mark2


def tile_xy(W, H, index):
    left = max(8, (W - 600) // 2)
    height = qd.MENU_PIN_H
    top = max(4, H - 48 - 8 - height)
    grid_x = left + (600 - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    return grid_x + col * 126 + 60, top + 52 + 26 + row * 94 + 44


def open_pin(m, W, H, index, marker):
    mark = open_start(m)
    x, y = tile_xy(W, H, index)
    m.click(x, y)
    wait_serial(marker, 30, after=mark)
    return mark


def open_from_desktop(m, pos, marker):
    mark = len(read_log())
    m.double_click(pos[0], pos[1])
    wait_serial(marker, 30, after=mark)
    wait_serial(r"wm: window opened from icon", 10, after=mark)
    return mark


def close_window(m, rect):
    bx, by = qd.title_button(rect, 2)
    m.click(bx, by)
    time.sleep(0.9)


def test_calc(m, W, H):
    open_from_start(m, "calc", r"calc: ready")
    time.sleep(0.8)
    mark = len(read_log())
    for x, y in [(248, 409), (506, 409), (334, 409), (506, 562)]:
        m.click(x, y)
        time.sleep(0.25)
    wait_serial(r"calc: 7 \* 8 = 56", 10, after=mark)
    mark = len(read_log())
    m.click(525, 137)                        # Hist
    wait_serial(r"calc: historique ouvert", 10, after=mark)
    m.click(241, 136)                        # Standard -> Scientifique
    wait_serial(r"calc: mode scientifique", 10, after=mark)
    m.click(241, 136)                        # back to Standard
    wait_serial(r"calc: mode standard", 10, after=mark)
    time.sleep(0.6)
    m.shot("/tmp/wc-app6-calc.ppm")
    time.sleep(0.4)
    close_window(m, CALC_RECT)


def test_paint(m, W, H):
    mark = open_pin(m, W, H, 11, r"paint: opened")
    wait_serial(r"paint: dossier enregistrement /Users/user", 10, after=mark)
    time.sleep(0.8)
    mark = len(read_log())
    m.drag(340, 263, 90, 35)
    _, mm = wait_serial(r"paint: stroke (\d+) pixels", 20, after=mark)
    if int(mm.group(1)) < 100:
        raise SystemExit("paint stroke too short: %s" % mm.group(1))
    mark = len(read_log())
    m.click(453, 126)                        # red swatch
    wait_serial(r"paint: color 1", 10, after=mark)
    mark = len(read_log())
    m.drag(360, 280, 70, 10)
    wait_serial(r"paint: stroke \d+ pixels", 20, after=mark)
    mark = len(read_log())
    m.click(653, 126)                        # brush size +
    wait_serial(r"paint: brush 3", 10, after=mark)
    mark = len(read_log())
    m.click(695, 126)                        # eraser
    wait_serial(r"paint: eraser on", 10, after=mark)
    mark = len(read_log())
    m.drag(360, 280, 40, 0)
    wait_serial(r"paint: stroke \d+ pixels", 20, after=mark)
    mark = len(read_log())
    m.click(283, 126)                        # Enregistrer (dialogue /Users/user)
    wait_serial(r"paint: save as \(type name, Enter\)", 10, after=mark)
    m.type_text("motif.png")
    m.key("ret")
    wait_serial(r"paint: png verified sig=89504e47 size=\d+ pixel\(10,10\)=[0-9a-f]{6}", 20, after=mark)
    wait_serial(r"paint: saved Users/user/motif\.png \(png\)", 10, after=mark)
    time.sleep(0.9)
    m.shot("/tmp/wc-app6-paint.ppm")
    time.sleep(0.4)
    close_window(m, PAINT_RECT)


def test_snip(m, W, H):
    open_from_start(m, "snip", r"snipwin: opened")
    time.sleep(0.9)
    mark = len(read_log())
    m.click(326, 211)                        # Rectangle
    wait_serial(r"snipwin: mode rectangle", 10, after=mark)
    mark = len(read_log())
    m.click(326, 352)                        # Delai
    wait_serial(r"snipwin: delay on", 10, after=mark)
    mark = len(read_log())
    m.click(326, 352)
    wait_serial(r"snipwin: delay off", 10, after=mark)
    mark = len(read_log())
    m.click(326, 397)                        # Capturer
    wait_serial(r"snipwin: capture mode=rectangle", 10, after=mark)
    wait_serial(r"snipping: started", 10, after=mark)
    time.sleep(0.4)
    mark = len(read_log())
    m.drag(60, 120, 360, 240)
    wait_serial(r"snipping: saved /Users/user/Pictures/Capture_\d{8}-\d{6}\.png 360x240", 20, after=mark)
    wait_serial(r"snipping: png verified sig=89504e47 size=\d+ w=360 h=240 ok", 10, after=mark)
    wait_serial(r"snipwin: saved /Users/user/Pictures/Capture_\d{8}-\d{6}\.png", 10, after=mark)
    wait_serial(r"snipwin: preview 320x213 from /Users/user/Pictures/Capture_\d{8}-\d{6}\.png", 10, after=mark)
    time.sleep(0.9)
    m.shot("/tmp/wc-app6-snip.ppm")
    time.sleep(0.4)
    close_window(m, SNIP_RECT)


def test_desktop(m, W, H):
    open_from_desktop(m, ICON_CALC, r"calc: ready")
    time.sleep(0.5)
    close_window(m, CALC_RECT)
    open_from_desktop(m, ICON_PAINT, r"paint: opened")
    time.sleep(0.5)
    close_window(m, PAINT_RECT)
    open_from_desktop(m, ICON_SNIP, r"snipwin: opened")
    time.sleep(0.5)
    close_window(m, SNIP_RECT)


def main():
    if len(sys.argv) < 2:
        print("usage: apps6-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-app6-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk)
    qd.LOG = LOG
    try:
        test_calc(m, W, H)
        print("apps6-test: OK calculatrice", flush=True)
        test_paint(m, W, H)
        print("apps6-test: OK paint", flush=True)
        test_snip(m, W, H)
        print("apps6-test: OK outil capture", flush=True)
        test_desktop(m, W, H)
        print("apps6-test: OK bureau", flush=True)
    finally:
        quit(proc, m)


if __name__ == "__main__":
    main()
