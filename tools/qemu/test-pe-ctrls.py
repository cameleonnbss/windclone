#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot controles Win32 communs 0.1.960.

Boote l'ISO, signe en, ouvre le terminal du bureau et lance HelloCtrls.exe :
la fenetre parente cree par CreateWindowExW affiche des STATIC SS_LEFT et
SS_CENTER, un EDIT simple ligne, un BUTTON, une case a cocher, deux boutons
radio, un bouton grise par EnableWindow(FALSE) et une COMBOBOX. Le scenario
pilote les vrais evenements clavier et souris :

  1. au clavier : Tab deplace le focus entre les controles, Espace active le
     bouton (WM_COMMAND id 101 code 0), la case a cocher (etat relu par
     BM_GETCHECK) et les boutons radio (exclusifs) ;
  2. a la souris : clic sur le bouton, la case, les radios, le bouton grise
     (aucun WM_COMMAND), le champ EDIT (saisie reelle "7" relue par le
     programme) et la COMBOBOX (liste ouverte, clic sur Beta ->
     WM_COMMAND id 106 code CBN_SELCHANGE 1, selection relue) ;
  3. capture ecran QEMU : les widgets sont bien dessines dans la fenetre
     (bouton, case cochee, libelles, champ, liste deroulante, bouton grise).

Les captures PPM/PNG restent locales dans /tmp, jamais dans le depot.

Usage : python3 tools/qemu/test-pe-ctrls.py [windclone.iso]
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
LOG = os.environ.get("WC_CTRLS_LOG", "/tmp/wc-pe-ctrls.log")
MON = os.environ.get("WC_CTRLS_MON", "/tmp/wc-pe-ctrls-mon")
QMP = os.environ.get("WC_CTRLS_QMP", "/tmp/wc-pe-ctrls-qmp")
SHOT = os.environ.get("WC_CTRLS_PPM", "/tmp/wc-pe-ctrls.ppm")
SHOT2 = os.environ.get("WC_CTRLS_OPEN_PPM", "/tmp/wc-pe-ctrls-open.ppm")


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
    raise SystemExit("test-pe-ctrls: timed out waiting for %r\n--- serial tail ---\n%s"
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
        raise SystemExit("test-pe-ctrls: unsupported PPM magic %r" % tokens[0])
    w, hh, maxv = int(tokens[1]), int(tokens[2]), int(tokens[3])
    pos += 1
    if maxv != 255:
        raise SystemExit("test-pe-ctrls: unsupported PPM max %d" % maxv)
    raw = data[pos:pos + w * hh * 3]
    if len(raw) != w * hh * 3:
        raise SystemExit("test-pe-ctrls: short PPM (%d bytes)" % len(raw))
    return w, hh, raw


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
    w, hh, raw = img
    r, g, b = color
    n = 0
    for y in range(max(0, y0), min(hh, y1)):
        for x in range(max(0, x0), min(w, x1)):
            o = (y * w + x) * 3
            if raw[o] == r and raw[o + 1] == g and raw[o + 2] == b:
                n += 1
    return n


def take_photo(mon, path):
    try:
        os.remove(path)
    except FileNotFoundError:
        pass
    mon.shot(path)
    deadline = time.time() + 6.0
    while time.time() < deadline and not os.path.isfile(path):
        time.sleep(0.1)
    img = read_ppm(path)
    png = path[:-4] + ".png"
    h._ppm_to_png(path, png)
    try:
        os.remove(path)
    except OSError:
        pass
    return img, png


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-ctrls: missing ISO %s (run make first)" % ISO)
    for f in (LOG, MON, QMP, SHOT, SHOT2):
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

        print("[1] perun /apps/HelloCtrls.exe (controles Win32 reels)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCtrls.exe\n")
        require(r"pe-ctrls: start", start=mark, timeout=60.0,
                what="HelloCtrls.exe demarre")
        require(r"pe-ctrls: edit text 'bonjour' ok", start=mark, timeout=30.0,
                what="WM_SETTEXT/WM_GETTEXT sur le champ EDIT")
        require(r"pe-ctrls: BM_SETCHECK/BM_GETCHECK chk=1 ra=1 rb=0 ok",
                start=mark, what="BM_SETCHECK/BM_GETCHECK case et radios")
        require(r"pe-ctrls: CB_ADDSTRING count=3 CB_SETCURSEL/GETCURSEL=0 ok",
                start=mark, what="CB_ADDSTRING/CB_SETCURSEL/CB_GETCURSEL")
        require(r"pe-ctrls: BM_CLICK btn=\d+ disabled_ret=0 ok", start=mark,
                what="BM_CLICK bouton actif et bouton grise")
        require(r"pe-ctrls: ready", start=mark, timeout=20.0,
                what="controles crees et affiches")
        time.sleep(0.4)

        print("[2] capture ecran : widgets dessines dans la fenetre")
        img, png = take_photo(mon, SHOT)
        DARK = (10, 20, 30)
        n, bx0, by0, bx1, by1 = bounds_color(img, DARK)
        bw, bh = bx1 - bx0 + 1, by1 - by0 + 1
        okb = n > 50000 and 480 <= bw <= 520 and 300 <= bh <= 340
        print("  %s  fond sombre de la fenetre : %d pixels, boite %dx%d a (%d,%d)"
              % ("ok " if okb else "FAIL", n, bw, bh, bx0, by0))
        if not okb:
            raise SystemExit("test-pe-ctrls: boite du client introuvable")
        cx, cy = bx0, by0
        print("  ok  capture PNG locale : %s" % png)

        FACE = (212, 208, 200)
        WHITE = (255, 255, 255)
        BLACK = (0, 0, 0)
        GRAY = (128, 128, 128)

        checks = [
            ("bouton Valider dessine (face)",
             count_rect(img, cx + 16, cy + 72, cx + 126, cy + 100, FACE) > 500),
            ("case a cocher et radios dessinees",
             count_rect(img, cx + 146, cy + 79, cx + 159, cy + 92, WHITE) > 40 and
             count_rect(img, cx + 146, cy + 79, cx + 159, cy + 92, BLACK) > 5 and
             count_rect(img, cx + 286, cy + 79, cx + 299, cy + 92, WHITE) > 40 and
             count_rect(img, cx + 386, cy + 79, cx + 399, cy + 92, WHITE) > 40),
            ("libelles STATIC SS_LEFT et SS_CENTER dessines",
             count_rect(img, cx + 16, cy + 12, cx + 136, cy + 32, WHITE) > 400 and
             count_rect(img, cx + 200, cy + 12, cx + 360, cy + 32, WHITE) > 400),
            ("champ EDIT blanc dessine",
             count_rect(img, cx + 18, cy + 38, cx + 234, cy + 58, WHITE) > 1500),
            ("bouton grise : texte gris",
             count_rect(img, cx + 20, cy + 114, cx + 132, cy + 134, GRAY) > 5),
            ("COMBOBOX dessinee (fond blanc et fleche)",
             count_rect(img, cx + 152, cy + 112, cx + 228, cy + 132, WHITE) > 300 and
             count_rect(img, cx + 300, cy + 112, cx + 328, cy + 132, FACE) > 150),
        ]
        for what, ok in checks:
            print("  %s  %s" % ("ok " if ok else "FAIL", what))
            if not ok:
                raise SystemExit("test-pe-ctrls: widget absent a l'ecran : %s" % what)

        print("[3] clavier : Tab deplace le focus, Espace active les boutons")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 3 id 203", start=mark,
                timeout=10.0, what="Tab 1 : focus sur le champ EDIT 203")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 1 id 101", start=mark,
                timeout=10.0, what="Tab 2 : focus sur le bouton 101")
        mark = len(log_text())
        mon.key("spc")
        require(r"win32: button click id 101", start=mark, timeout=10.0,
                what="Espace active le bouton 101")
        require(r"pe-ctrls: cmd id=101 code=0 lp=ok", start=mark, timeout=10.0,
                what="WM_COMMAND id 101 BN_CLICKED au parent")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 1 id 102", start=mark,
                timeout=10.0, what="Tab 3 : focus sur la case a cocher 102")
        mark = len(log_text())
        mon.key("spc")
        require(r"pe-ctrls: check id=102 code=0 state=0 lp=ok", start=mark,
                timeout=10.0, what="Espace decoche la case : etat relu 0")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 1 id 103", start=mark,
                timeout=10.0, what="Tab 4 : focus sur le radio A 103")
        mark = len(log_text())
        mon.key("spc")
        require(r"pe-ctrls: radio id=103 code=0 a=1 b=0 lp=ok", start=mark,
                timeout=10.0, what="Espace coche le radio A")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 1 id 104", start=mark,
                timeout=10.0, what="Tab 5 : focus sur le radio B 104")
        mark = len(log_text())
        mon.key("spc")
        require(r"pe-ctrls: radio id=104 code=0 a=0 b=1 lp=ok", start=mark,
                timeout=10.0, what="Espace coche le radio B et decoche A")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 9 id 106", start=mark,
                timeout=10.0, what="Tab 6 : focus sur la COMBOBOX 106")
        mark = len(log_text())
        mon.key("tab")
        require(r"win32: focus hwnd 0x[0-9a-f]+ ctrl 3 id 203", start=mark,
                timeout=10.0, what="Tab 7 : retour au champ EDIT (cycle)")

        print("[4] souris : clics reels sur les controles")
        def click_at(x, y, label):
            print("  ..  clic %s (%d,%d)" % (label, cx + x, cy + y))
            mon.click(cx + x, cy + y)

        mark = len(log_text())
        click_at(71, 86, "bouton Valider")
        require(r"win32: button click id 101", start=mark, timeout=10.0,
                what="clic bouton 101")
        require(r"pe-ctrls: cmd id=101 code=0 lp=ok", start=mark, timeout=10.0,
                what="WM_COMMAND id 101 BN_CLICKED (souris)")

        mark = len(log_text())
        click_at(205, 86, "case a cocher")
        require(r"pe-ctrls: check id=102 code=0 state=1 lp=ok", start=mark,
                timeout=10.0, what="clic case : etat relu 1")

        mark = len(log_text())
        click_at(325, 86, "radio A")
        require(r"pe-ctrls: radio id=103 code=0 a=1 b=0 lp=ok", start=mark,
                timeout=10.0, what="clic radio A")

        mark = len(log_text())
        click_at(430, 86, "radio B")
        require(r"pe-ctrls: radio id=104 code=0 a=0 b=1 lp=ok", start=mark,
                timeout=10.0, what="clic radio B")

        mark = len(log_text())
        click_at(76, 124, "bouton grise")
        require(r"win32: WM_LBUTTONUP hwnd 0x[0-9a-f]+", start=mark,
                timeout=10.0, what="clic livre au bouton grise")
        time.sleep(0.4)
        if "button click id 105" in log_text()[mark:] or \
           "disabled clicked" in log_text()[mark:]:
            raise SystemExit("test-pe-ctrls: le bouton grise a reactionne")
        print("  ok  bouton grise : aucun WM_COMMAND, aucune reaction")

        mark = len(log_text())
        click_at(126, 48, "champ EDIT")
        require(r"win32: WM_LBUTTONDOWN hwnd 0x[0-9a-f]+", start=mark,
                timeout=10.0, what="clic champ EDIT")
        time.sleep(0.15)
        mark = len(log_text())
        mon.type_text("7")
        require(r"pe-ctrls: edit change 'bonjour7'", start=mark, timeout=10.0,
                what="saisie reelle '7' relue par WM_GETTEXT")

        mark = len(log_text())
        click_at(240, 122, "COMBOBOX")
        require(r"win32: combobox toggle id 106 dropped 1", start=mark,
                timeout=10.0, what="clic COMBOBOX : liste deroulante ouverte")
        time.sleep(0.25)
        img2, png2 = take_photo(mon, SHOT2)
        nwhite = count_rect(img2, cx + 151, cy + 135, cx + 329, cy + 180, WHITE)
        okdrop = nwhite > 1500
        print("  %s  liste deroulante dessinee a l'ecran (%d pixels blancs, PNG %s)"
              % ("ok " if okdrop else "FAIL", nwhite, png2))
        if not okdrop:
            raise SystemExit("test-pe-ctrls: liste deroulante non dessinee")
        time.sleep(0.4)
        mark = len(log_text())
        click_at(210, 158, "entree Beta de la liste")
        require(r"win32: combobox select id 106 row 1", start=mark,
                timeout=10.0, what="selection de Beta dans la liste")
        require(r"pe-ctrls: combo id=106 code=1 sel=1 text='Beta'", start=mark,
                timeout=10.0, what="WM_COMMAND id 106 CBN_SELCHANGE et etat relu")

        print("[5] fin du scenario : Echap sur la fenetre et etat final")
        mark = len(log_text())
        click_at(250, 250, "fond de la fenetre")
        time.sleep(0.15)
        mon.key("esc")
        require(r"pe-ctrls: final edit bonjour7 ok", start=mark, timeout=20.0,
                what="etat final EDIT")
        require(r"pe-ctrls: final checks chk=1 ra=0 rb=1 cmds=\d+/\d+/\d+ ok",
                start=mark, timeout=20.0, what="etat final case et radios")
        require(r"pe-ctrls: final combo Beta CBN_SELCHANGE ok", start=mark,
                timeout=20.0, what="etat final COMBOBOX")
        require(r"pe-ctrls: final button cmds=\d+ badlp=0 badcode=0 ok",
                start=mark, timeout=20.0, what="etat final bouton 101")
        require(r"pe-ctrls: final disabled ok", start=mark, timeout=20.0,
                what="etat final bouton grise")
        require(r"pe-ctrls: all ok", start=mark, timeout=20.0,
                what="toutes les verifications du programme")
        require(r"pe: exit=0", start=mark, timeout=30.0,
                what="pe: exit=0 (HelloCtrls)")

        print("  ok  controles Win32 dessines et evenements reels verifies")
        print("TEST-PE-CTRLS OK")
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
