#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot GDI texte et dessin 0.1.957.

Boote l'ISO, signe en, ouvre le terminal du bureau et lance HelloDraw.exe :
la fenetre peint dans WM_PAINT un rectangle, une ligne, un pixel isole, un
bloc BitBlt depuis un DC memoire et du texte TextOutA/W + DrawTextA/W avec
SetTextColor/SetBkColor/SetBkMode. Le programme verifie les pixels par
GetPixel, puis reste affiche le temps d'une capture ecran QEMU. Le script
relit le PPM de l'ecran et compare les pixels reels : rectangle vert et bord
rouge, ligne bleue, pixel magenta, bloc orange BitBlt avec pixel cyan, textes
et fond jaune opaque, aux coordonnees attendues.

Usage : python3 tools/qemu/test-pe-draw.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import _wc_harness as h  # noqa: E402

ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = os.environ.get("WC_DRAW_LOG", "/tmp/wc-pe-draw.log")
MON = os.environ.get("WC_DRAW_MON", "/tmp/wc-pe-draw-mon")
QMP = os.environ.get("WC_DRAW_QMP", "/tmp/wc-pe-draw-qmp")
SHOT = os.environ.get("WC_DRAW_PPM", "/tmp/wc-pe-draw.ppm")


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pat, start=0, timeout=30.0):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            return m
        time.sleep(0.1)
    raise SystemExit("test-pe-draw: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1800:]))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def read_ppm(path):
    data = open(path, "rb").read()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while pos < len(data) and data[pos:pos + 1] in b" \t\r\n":
            pos += 1
        if data[pos:pos + 1] == b"#":
            while pos < len(data) and data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        tokens.append(data[start:pos])
    if tokens[0] != b"P6":
        raise SystemExit("test-pe-draw: unsupported PPM magic %r" % tokens[0])
    w, hh, maxv = int(tokens[1]), int(tokens[2]), int(tokens[3])
    pos += 1
    if maxv != 255:
        raise SystemExit("test-pe-draw: unsupported PPM max %d" % maxv)
    raw = data[pos:pos + w * hh * 3]
    if len(raw) != w * hh * 3:
        raise SystemExit("test-pe-draw: short PPM (%d bytes)" % len(raw))
    return w, hh, raw


def pixel(img, x, y):
    w, hh, raw = img
    if x < 0 or y < 0 or x >= w or y >= hh:
        return None
    o = (y * w + x) * 3
    return (raw[o], raw[o + 1], raw[o + 2])


def bounds_color(img, color):
    w, hh, raw = img
    r, g, b = color
    x0 = y0 = 1 << 30
    x1 = y1 = -1
    n = 0
    for y in range(hh):
        row = raw[y * w * 3:(y + 1) * w * 3]
        for x in range(w):
            if row[x * 3] == r and row[x * 3 + 1] == g and row[x * 3 + 2] == b:
                n += 1
                if x < x0: x0 = x
                if x > x1: x1 = x
                if y < y0: y0 = y
                if y > y1: y1 = y
    return n, x0, y0, x1, y1


def count_rect(img, x0, y0, x1, y1, color):
    n = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            if pixel(img, x, y) == color:
                n += 1
    return n


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-draw: missing ISO %s (run make first)" % ISO)
    for f in (LOG, MON, QMP, SHOT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    args = ["qemu-system-x86_64", "-m", "768", "-display", "none",
            "-no-reboot", "-accel", "tcg,thread=multi",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", ISO,
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    qd_data = os.environ.get("QEMU_DATA_DIR", "")
    if qd_data:
        args[1:1] = ["-L", qd_data]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline and not os.path.exists(MON):
            time.sleep(0.05)
        qd = h.load_qd()
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=240.0,
                    what="desktop up")
        W, H = int(m.group(1)), int(m.group(2))
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=90.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=90.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=120.0, what="boot complete")
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        print("[1] perun /apps/HelloDraw.exe (WM_PAINT : Rectangle, LineTo, SetPixel, BitBlt, TextOutA/W, DrawTextA/W)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloDraw.exe\n")
        require(r"pe-draw: start", start=mark, timeout=60.0,
                what="HelloDraw.exe demarre")
        require(r"pe-draw: GetPixel fond blanc ok", start=mark,
                what="fond de fenetre blanc")
        require(r"pe-draw: Rectangle pinceau vert ok", start=mark,
                what="Rectangle : pinceau vert")
        require(r"pe-draw: Rectangle stylo rouge ok", start=mark,
                what="Rectangle : stylo rouge")
        require(r"pe-draw: LineTo bleu ok", start=mark,
                what="MoveToEx/LineTo : ligne bleue")
        require(r"pe-draw: SetPixel magenta ok", start=mark,
                what="SetPixel/GetPixel : pixel magenta")
        require(r"pe-draw: BitBlt depuis le DC memoire ok", start=mark,
                what="CreateCompatibleDC/Bitmap + BitBlt")
        require(r"pe-draw: TextOutA fond transparent ok", start=mark,
                what="TextOutA avec SetTextColor/SetBkMode")
        require(r"pe-draw: TextOutW fond transparent ok", start=mark,
                what="TextOutW avec SetTextColor/SetBkMode")
        require(r"pe-draw: DrawTextA opaque fond jaune ok", start=mark,
                what="DrawTextA opaque avec SetBkColor")
        require(r"pe-draw: DrawTextW transparent texte vert ok", start=mark,
                what="DrawTextW transparent")
        require(r"pe-draw: painted", start=mark, timeout=20.0,
                what="fenetre peinte et affichee")
        time.sleep(0.25)

        print("[2] capture ecran QEMU : comparaison des pixels visibles")
        mon.shot(SHOT)
        deadline = time.time() + 5.0
        while time.time() < deadline and not os.path.isfile(SHOT):
            time.sleep(0.1)
        img = read_ppm(SHOT)
        print("  ok  capture ecran %dx%d relue" % (img[0], img[1]))

        GREEN = (0, 171, 85)
        RED = (200, 0, 0)
        BLUE = (23, 45, 200)
        MAGENTA = (211, 0, 177)
        ORANGE = (240, 120, 10)
        CYAN = (0, 255, 255)
        WHITE = (255, 255, 255)
        PURPLE = (40, 20, 140)
        YELLOW = (255, 220, 0)
        DARKRED = (180, 30, 30)
        DARKGREEN = (0, 120, 0)

        n, gx0, gy0, gx1, gy1 = bounds_color(img, GREEN)
        w, hgt = gx1 - gx0 + 1, gy1 - gy0 + 1
        print("  %s  rectangle vert visible : %d pixels, boite %dx%d a (%d,%d)"
              % ("ok " if (n == 79 * 59 and w == 79 and hgt == 59) else "FAIL",
                 n, w, hgt, gx0, gy0))
        if not (n == 79 * 59 and w == 79 and hgt == 59):
            raise SystemExit("test-pe-draw: rectangle vert inattendu")
        print("  ok  rectangle vert 79x59 = 4661 pixels")
        # Coordonnees client -> ecran : client (11,11) est le coin du vert.
        cx, cy = gx0 - 11, gy0 - 11

        def scr(x, y):
            return pixel(img, cx + x, cy + y)

        checks = [
            ("bord rouge du Rectangle", scr(10, 10) == RED and scr(50, 70) == RED
             and scr(90, 10) == RED and scr(10, 70) == RED),
            ("ligne bleue MoveToEx/LineTo", scr(10, 90) == BLUE
             and scr(80, 90) == BLUE and scr(150, 90) == BLUE
             and scr(80, 89) == WHITE),
            ("pixel magenta SetPixel", scr(170, 40) == MAGENTA),
            ("bloc BitBlt orange 50x40", scr(200, 10) == ORANGE
             and scr(249, 49) == ORANGE and scr(220, 20) == ORANGE
             and scr(200, 49) == ORANGE),
            ("pixel cyan BitBlt", scr(205, 15) == CYAN),
            ("fond blanc hors dessin", scr(5, 5) == WHITE and scr(300, 200) == WHITE),
            ("fond jaune DrawTextA opaque", scr(171, 101) == YELLOW
             and scr(305, 128) == YELLOW),
        ]
        for what, ok in checks:
            print("  %s  %s" % ("ok " if ok else "FAIL", what))
            if not ok:
                raise SystemExit("test-pe-draw: pixel incorrect : %s" % what)

        def in_rect(x0, y0, x1, y1, color):
            return count_rect(img, cx + x0, cy + y0, cx + x1, cy + y1, color)

        text_checks = [
            ("TextOutA : pixels violets", in_rect(12, 108, 108, 124, PURPLE) > 20),
            ("TextOutW : pixels violets", in_rect(12, 132, 108, 148, PURPLE) > 20),
            ("DrawTextA : pixels rouge sombre", in_rect(170, 100, 310, 130, DARKRED) > 20),
            ("DrawTextW : pixels vert sombre", in_rect(170, 135, 310, 165, DARKGREEN) > 20),
        ]
        for what, ok in text_checks:
            print("  %s  %s" % ("ok " if ok else "FAIL", what))
            if not ok:
                raise SystemExit("test-pe-draw: texte absent a l'ecran : %s" % what)

        require(r"pe-draw: all ok", start=mark, timeout=20.0,
                what="toutes les verifications GetPixel du programme")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="pe: exit=0 (HelloDraw)")

        print("  ok  pixels de l'ecran conformes au dessin GDI de la fenetre")
        print("TEST-PE-DRAW OK")
        print("TEST_EXIT=0")
        return 0
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    sys.exit(main())
