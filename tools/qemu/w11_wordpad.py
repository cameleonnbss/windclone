#!/usr/bin/env python3
"""Preuve QEMU dediee : WordPad riche (0.1.962).

Selection au clavier (Maj+fleches), gras/italique/souligne rendus sur le texte
selectionne (pixels verifies sur captures), taille de police, alignement
gauche/centre/droite par paragraphe, barre d'outils qui reflete l'etat reel de
la selection, enregistrement RTF puis relecture de la mise en forme au
demarrage suivant sur le meme disque.

Usage : python3 tools/qemu/w11_wordpad.py windclone.iso [capture.png]
"""
import importlib.util
import os
import re
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def _ink_box(path, x0, y0, x1, y1):
    """Count dark ink pixels and bounding box inside a screen rectangle."""
    w, h, bpp, rows = _png_rgb(path)
    count = 0
    minx, maxx, miny, maxy = 9999, -1, 9999, -1
    for y in range(max(0, y0), min(h, y1)):
        row = rows[y]
        for x in range(max(0, x0), min(w, x1)):
            r, g, b = row[x * bpp], row[x * bpp + 1], row[x * bpp + 2]
            if r + g + b < 300:
                count += 1
                if x < minx:
                    minx = x
                if x > maxx:
                    maxx = x
                if y < miny:
                    miny = y
                if y > maxy:
                    maxy = y
    return count, minx, maxx, miny, maxy


def run_wordpad_rich(iso, shot=None):
    disk = _fresh_disk("wordpad962")
    log = "/tmp/wc-wordpad962.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-wordpad962-mon",
                               "/tmp/wc-wordpad962-qmp")
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "wordpad", r"wm: wordpad opened via shell", 30)
        _settings_wait(log, r"wordpad: opened new", 20)
        time.sleep(0.4)

        # ---- Texte puis capture avant mise en forme -----------------------
        mark = _log_size(log)
        mon.type_text("Bonjour le monde")
        _settings_wait_after(log, mark, r"wordpad: caret 16\b", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-wordpad962-avant.png")
        before_ink, b_minx, _, _, _ = _ink_box("/tmp/wc-wordpad962-avant.png",
                                              110, 138, 420, 168)
        if before_ink < 50:
            raise SystemExit("wordpad: texte non peint avant mise en forme (%d px)" % before_ink)

        # ---- Selection Maj+fleches : "monde" = indices 11..16 ------------
        mark0 = _log_size(log)
        for _ in range(5):
            mon.qmp.chord("shift-left")
            time.sleep(0.14)
        _settings_wait_after(log, mark0,
                             r"wordpad: state bold=0 italic=0 underline=0 size=1 align=0\b", 20)
        mark, _ = _settings_wait_after(log, mark0, r"wordpad: selection 11-16\b", 20)
        print("    wordpad: Maj+fleches -> selection 11-16, barre d'outils gras=0 italique=0 "
              "souligne=0 taille=1 alignement=0")

        # ---- Gras, italique, souligne sur la selection -------------------
        mark = _log_size(log)
        mon.click(605, 116)                     # Gras
        mark, _ = _settings_wait_after(log, mark, r"wordpad: fmt toggle\b", 20)
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: state bold=1 italic=0 underline=0 size=1 align=0\b", 20)
        mon.click(635, 116)                     # Italique
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: state bold=1 italic=1 underline=0 size=1 align=0\b", 20)
        mon.click(665, 116)                     # Souligne
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: state bold=1 italic=1 underline=1 size=1 align=0\b", 20)
        mon.click(748, 116)                     # Taille grande (G)
        mark, _ = _settings_wait_after(log, mark, r"wordpad: size change\b", 20)
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: state bold=1 italic=1 underline=1 size=2 align=0\b", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-wordpad962-format.png")
        after_ink, _, _, _, _ = _ink_box("/tmp/wc-wordpad962-format.png",
                                         110, 138, 420, 168)
        if after_ink <= before_ink * 6 // 5:
            raise SystemExit("wordpad: le texte formate n'a pas change d'apparence "
                             "(%d px avant, %d px apres)" % (before_ink, after_ink))
        print("    wordpad: gras+italique+souligne+grande taille -> encre %d px -> %d px, "
              "etat bold=1 italic=1 underline=1 size=2" % (before_ink, after_ink))

        # ---- Alignement centre, droite, gauche ---------------------------
        mark = _log_size(log)
        mon.click(797, 116)                     # Centre
        mark, _ = _settings_wait_after(log, mark, r"wordpad: align change\b", 20)
        mark, _ = _settings_wait_after(log, mark, r"wordpad: align value 1\b", 20)
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: state bold=1 italic=1 underline=1 size=2 align=1\b", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-wordpad962-centre.png")
        _, c_minx, _, _, _ = _ink_box("/tmp/wc-wordpad962-centre.png",
                                      110, 138, 860, 168)
        if c_minx <= b_minx + 100:
            raise SystemExit("wordpad: alignement centre non applique (x %d -> %d)"
                             % (b_minx, c_minx))
        print("    wordpad: alignement centre -> ligne deplacee x=%d -> x=%d" % (b_minx, c_minx))

        # Deselection (clic en fin de ligne), nouvelle ligne sans gras.
        mark = _log_size(log)
        mon.click(700, 145)
        _settings_wait_after(log, mark, r"wordpad: caret 16\b", 20)
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: caret 17\b", 20)
        mon.click(605, 116)                     # gras off
        _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=1 underline=1 size=2 align=1\b", 20)
        mon.click(635, 116)                     # italique off
        _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=0 underline=1 size=2 align=1\b", 20)
        mon.click(665, 116)                     # souligne off
        _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=0 underline=0 size=2 align=1\b", 20)
        mon.click(722, 116)                     # taille moyenne (M)
        _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=0 underline=0 size=1 align=1\b", 20)
        mark = _log_size(log)
        mon.type_text("Deuxieme ligne")
        _settings_wait_after(log, mark, r"wordpad: caret 31\b", 20)
        mark = _log_size(log)
        mon.click(816, 116)                     # alignement droite
        mark, _ = _settings_wait_after(log, mark, r"wordpad: align value 2\b", 20)
        mark, _ = _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=0 underline=0 size=1 align=2\b", 20)
        mon.key("ret")
        mark = _log_size(log)
        mon.type_text("Troisieme ligne")
        _settings_wait_after(log, mark, r"wordpad: caret 47\b", 20)
        mark = _log_size(log)
        mon.click(778, 116)                     # alignement gauche
        mark, _ = _settings_wait_after(log, mark, r"wordpad: align value 0\b", 20)
        mark, _ = _settings_wait_after(log, mark, r"wordpad: state bold=0 italic=0 underline=0 size=1 align=0\b", 20)
        print("    wordpad: alignements -> centre=1, droite=2, gauche=0, barre d'outils synchrone")

        # ---- Enregistrement RTF -------------------------------------------
        mark = _log_size(log)
        mon.key("ctrl-s")
        _settings_wait_after(log, mark, r"wordpad: save dialog\b", 20)
        time.sleep(0.3)
        mon.click(370, 266)
        mon.type_text("/docs/wordpad-riche.rtf")
        mon.key("ret")
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: saved /docs/wordpad-riche\.rtf \(\d+ bytes\)", 20)
        mark, _ = _settings_wait_after(log, mark, r"wordpad: format rtf\b", 20)
        mark, _ = _settings_wait_after(log, mark,
                                       r"wordpad: rich saved bold=5 italic=5 underline=5 "
                                       r"size_small=0 size_medium=40 size_large=5 "
                                       r"align_left=1 align_center=1 align_right=1 align_justify=0", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-wordpad962-save.png")
        print("    wordpad: RTF enregistre -> gras=5 italique=5 souligne=5 grande=5, "
              "alignements gauche/centre/droite=1")
        if shot:
            _shot_png(mon, shot)
    finally:
        _wc_close(proc, mon)

    # ---- Redemarrage sur le meme disque : la mise en forme revient --------
    time.sleep(0.5)
    log2 = "/tmp/wc-wordpad962-boot2.log"
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, "/tmp/wc-wordpad962-mon2",
                                   "/tmp/wc-wordpad962-qmp2")
    try:
        _wc_clean_desktop(mon2, W2, H2)
        mark = _ui_run_open(mon2, log2, "/docs/wordpad-riche.rtf",
                            r"shell: running wordpad on file", 30)
        mark, _ = _settings_wait_after(log2, mark,
                                       r"wordpad: rich loaded bold=5 italic=5 underline=5 "
                                       r"size_small=0 size_medium=40 size_large=5 "
                                       r"align_left=1 align_center=1 align_right=1 align_justify=0", 20)
        mark, _ = _settings_wait_after(log2, mark,
                                       r"wordpad: opened /docs/wordpad-riche\.rtf 47 chars", 20)
        time.sleep(0.4)
        # Lire la barre d'outils sur la selection restauree : fin de ligne 1
        # puis 5 fois Maj+fleche gauche -> "monde" en gras/italique/souligne.
        mark = _log_size(log2)
        mon2.click(700, 145)
        mark, _ = _settings_wait_after(log2, mark, r"wordpad: caret 16\b", 20)
        mark0 = _log_size(log2)
        for _ in range(5):
            mon2.qmp.chord("shift-left")
            time.sleep(0.14)
        _settings_wait_after(log2, mark0,
                             r"wordpad: state bold=1 italic=1 underline=1 size=2 align=1\b", 20)
        mark, _ = _settings_wait_after(log2, mark0, r"wordpad: selection 11-16\b", 20)
        time.sleep(0.5)
        _shot_png(mon2, "/tmp/wc-wordpad962-reboot.png")
        ink, _, _, _, _ = _ink_box("/tmp/wc-wordpad962-reboot.png",
                                   110, 138, 860, 168)
        if ink <= before_ink:
            raise SystemExit("wordpad: mise en forme absente apres redemarrage "
                             "(%d px contre %d avant)" % (ink, before_ink))
        print("    wordpad: au redemarrage -> RTF relu, selection 11-16 en gras/italique/"
              "souligne, grande taille, centre (barre d'outils bold=1 italic=1 underline=1 size=2)")
        if shot:
            _shot_png(mon2, shot + ".reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: wordpad riche -> Maj+fleches, gras/italique/souligne rendus "
          "(encre %d px -> %d px), taille P/M/G, alignements gauche/centre/droite, "
          "barre d'outils refletant la selection, RTF conserve et relu au redemarrage OK"
          % (before_ink, after_ink))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_wordpad.py <iso> [capture.png]")
    run_wordpad_rich(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
