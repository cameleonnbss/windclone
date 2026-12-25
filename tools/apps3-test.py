#!/usr/bin/env python3
"""End-to-end QEMU smoke test for WindClone's third wave of real applications.

Boots the ISO with a real e1000 card on QEMU user-mode networking (the same
network VM as the other suites) and drives every new productivity app with
PS/2 mouse and keyboard:
  - Media player: lists Musique/Videos, real WAV/AVI metadata.
  - Photos: BMP/PNG/JPEG navigation, zoom, rotation, info panel, slideshow.
  - WordPad: typing, selection, copy/paste, word wrap, .txt and .rtf save/open.
  - Clock: notification-area analog clock, calendar/clock panel, stopwatch.
  - Weather: honest result over the network VM (real fetch or clean offline).
  - Paint: rectangle/line/circle shapes, flood fill, undo, PNG save.
  - Explorer: case-insensitive search filter with a result counter.
Captures screenshots in /tmp/wc-app3-*.png.
Usage: apps3-test.py <iso> [disk]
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

LOG, MON, QMP = "/tmp/wc-app3-1.log", "/tmp/wc-app3-1-mon", "/tmp/wc-app3-1-qmp"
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
        print("usage: apps3-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-app3-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk)
    qd.LOG = LOG

    # ---------------- Media player: listing + real metadata -----------------
    open_pin(m, W, H, 3, r"media: opened 2 files")
    wait_serial(r"media: meta Musique/bonjour\.wav 22094 bytes wav pcm 22050 Hz 1 ch 8 bit 1000 ms", 20)
    mark = len(read_log())
    m.key("s")
    wait_serial(r"media: meta Vidéos/demo\.avi", 20, after=mark)
    time.sleep(0.4)
    m.shot("/tmp/wc-app3-media.png")
    mark = len(read_log())
    m.key("q")
    wait_serial(r"media: closed", 20, after=mark)
    wait_serial(r"wm: window closed", 20, after=mark)
    time.sleep(0.3)

    # ---------------- Photos: BMP/PNG/JPEG, zoom, rotate, slideshow ---------
    open_pin(m, W, H, 7, r"photo: opened src 3 images")
    wait_serial(r"photo: show src/logo\.bmp 48x32 BMP 4662 bytes zoom 100% rot 0", 20)
    mark = len(read_log())
    m.key("s")
    wait_serial(r"photo: show src/logo\.png 64x48 PNG 328 bytes zoom 100% rot 0", 20, after=mark)
    mark = len(read_log())
    m.key("s")
    wait_serial(r"photo: show src/photo\.jpg \d+x\d+ JPEG 1400 bytes zoom 100% rot 0", 20, after=mark)
    mark = len(read_log())
    m.key("shift-equal")
    wait_serial(r"photo: zoom 150", 20, after=mark)
    mark = len(read_log())
    m.key("r")
    wait_serial(r"photo: rotate 90", 20, after=mark)
    mark = len(read_log())
    m.key("i")
    wait_serial(r"photo: info src/photo\.jpg", 20, after=mark)
    time.sleep(0.3)
    m.shot("/tmp/wc-app3-photos.png")
    mark = len(read_log())
    m.key("spc")
    wait_serial(r"photo: slideshow on", 20, after=mark)
    mark = len(read_log())
    m.key("spc")
    wait_serial(r"photo: slideshow off", 20, after=mark)
    close_window(m, (110, 60, 760, 560))
    wait_serial(r"photo: closed", 20)
    time.sleep(0.3)

    # ---------------- WordPad: typing, selection, clipboard, txt/rtf -------
    open_pin(m, W, H, 9, r"wordpad: opened new")
    time.sleep(0.3)
    m.type_text("Bonjour")
    wait_serial(r"wordpad: caret 7", 20)
    mark = len(read_log())
    m.key("ctrl-a")
    wait_serial(r"wordpad: selection 0-7", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-c")
    wait_serial(r"wordpad: copied 7", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-v")
    wait_serial(r"wordpad: pasted 7", 20, after=mark)
    m.key("ret")
    m.type_text("Ligne2")
    wait_serial(r"wordpad: caret 14", 20)
    time.sleep(0.3)
    m.shot("/tmp/wc-app3-wordpad.png")
    mark = len(read_log())
    m.key("ctrl-s")
    wait_serial(r"wordpad: save dialog", 20, after=mark)
    m.type_text("docs/smoke3.txt\n")
    wait_serial(r"wordpad: saved docs/smoke3\.txt \(14 bytes\)", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-o")
    wait_serial(r"wordpad: open dialog", 20, after=mark)
    m.type_text("docs/smoke3.txt\n")
    wait_serial(r"wordpad: opened docs/smoke3\.txt 14 chars", 20, after=mark)
    mark = len(read_log())
    m.click(101 + 300, 55 + 32 + 20)          # toolbar ".RTF"
    wait_serial(r"wordpad: saved docs/smoke3\.rtf \(\d+ bytes\)", 20, after=mark)
    wait_serial(r"wordpad: format rtf", 20, after=mark)
    mark = len(read_log())
    m.key("ctrl-o")
    wait_serial(r"wordpad: open dialog", 20, after=mark)
    m.type_text("docs/smoke3.rtf\n")
    wait_serial(r"wordpad: opened docs/smoke3\.rtf 14 chars", 20, after=mark)
    mark = len(read_log())
    m.key("alt-f4")
    wait_serial(r"wm: window closed|wordpad: closed", 20, after=mark)
    time.sleep(0.3)

    # ---------------- Clock: analog clock, panel, stopwatch ----------------
    mark = len(read_log())
    m.click(W - 86, H - 24)
    wait_serial(r"wm: calendar opened", 30, after=mark)
    wait_serial(r"clock: panel \d+:\d+:\d+", 20, after=mark)
    px, py = W - 300 - 12, H - 48 - 520 - 2
    mark = len(read_log())
    m.click(px + 60, py + 270)
    wait_serial(r"clock: chrono start", 20, after=mark)
    time.sleep(1.0)
    m.shot("/tmp/wc-app3-clock.png")
    mark = len(read_log())
    m.click(px + 60, py + 270)
    _, mm = wait_serial(r"clock: chrono stop (\d+) cs", 20, after=mark)
    if int(mm.group(1)) < 40:
        raise SystemExit("clock stopwatch too short: %s cs" % mm.group(1))
    mark = len(read_log())
    m.click(px + 160, py + 270)
    wait_serial(r"clock: chrono reset", 20, after=mark)
    mark = len(read_log())
    m.click(400, 100)                         # outside panel dismisses it
    wait_serial(r"wm: calendar closed", 20, after=mark)
    time.sleep(0.3)

    # ---------------- Weather over the network VM --------------------------
    open_pin(m, W, H, 10, r"weather: opened")
    wm = wait_serial(r"weather: (offline weather_offline_[a-z]+|data temp=)", 20)
    time.sleep(0.5)
    m.shot("/tmp/wc-app3-weather-offline.png")
    close_window(m, (130, 70, 720, 520))
    wait_serial(r"weather: closed", 20)
    time.sleep(0.3)

    # ---------------- Paint: shapes, fill, undo, PNG save -------------------
    open_pin(m, W, H, 11, r"paint: opened")
    time.sleep(0.4)
    OX, OY = 310, 233
    mark = len(read_log())
    m.key("3")
    wait_serial(r"paint: tool rect", 20, after=mark)
    mark = len(read_log())
    m.drag(OX + 30, OY + 30, 90, 60)
    wait_serial(r"paint: shape rect \d+ pixels", 20, after=mark)
    mark = len(read_log())
    m.key("2")
    wait_serial(r"paint: tool line", 20, after=mark)
    mark = len(read_log())
    m.drag(OX + 150, OY + 40, 110, 60)
    wait_serial(r"paint: shape line \d+ pixels", 20, after=mark)
    mark = len(read_log())
    m.key("4")
    wait_serial(r"paint: tool circle", 20, after=mark)
    mark = len(read_log())
    m.drag(OX + 180, OY + 120, 80, 80)
    wait_serial(r"paint: shape circle \d+ pixels", 20, after=mark)
    mark = len(read_log())
    m.key("5")
    wait_serial(r"paint: tool fill", 20, after=mark)
    mark = len(read_log())
    m.click(OX + 75, OY + 60)
    wait_serial(r"paint: fill \d+ pixels", 20, after=mark)
    time.sleep(0.3)
    m.shot("/tmp/wc-app3-paint.png")
    mark = len(read_log())
    m.key("u")
    wait_serial(r"paint: undo \d+ left", 20, after=mark)
    mark = len(read_log())
    m.key("s")
    wait_serial(r"paint: save as \(type name, Enter\)", 20, after=mark)
    m.type_text("smoke3.png\n")
    wait_serial(r"paint: png verified sig=89504e47 size=\d+ pixel\(10,10\)=[0-9a-f]{6}", 20, after=mark)
    wait_serial(r"paint: saved docs/smoke3\.png \(png\)", 20, after=mark)
    mark = len(read_log())
    m.key("q")
    wait_serial(r"paint: closed", 20, after=mark)
    wait_serial(r"wm: window closed", 20, after=mark)
    time.sleep(0.3)

    # ---------------- Explorer: case-insensitive search + result count -----
    open_pin(m, W, H, 1, r"wm: start opened Explorateur")
    time.sleep(0.5)
    mark = len(read_log())
    m.click(500, 185)                         # address field
    wait_serial(r"wm: explorer address edit", 20, after=mark)
    m.type_text("src\n")
    wait_serial(r"wm: explorer address ok", 20, after=mark)
    time.sleep(0.5)
    mark = len(read_log())
    m.click(740, 180)                         # search box
    wait_serial(r"wm: explorer search edit", 20, after=mark)
    m.type_text("LOGO")
    wait_serial(r'wm: explorer search "LOGO" (\d+) results', 20)
    time.sleep(0.3)
    m.shot("/tmp/wc-app3-search.png")
    m.type_text("ZZ")
    wait_serial(r'wm: explorer search "LOGOZZ" 0 results', 20)
    close_window(m, (100, 64, 760, 480))
    time.sleep(0.2)

    quit(proc, m)
    print("    ok: media metadata, photos viewer, WordPad txt/rtf, clock+chrono, "
          "weather network, paint shapes/fill/undo/png, explorer search count")


if __name__ == "__main__":
    main()
