#!/usr/bin/env python3
"""Preuve QEMU dediee : Editeur de caracteres (lot applis Windows 11, issue #433).

Ouvre l'appli charmap, selectionne le caractere U+0041 a la souris, verifie la
navigation au clavier (fleches), cherche le code 0041, copie dans le
presse-papiers du bureau, relit le presse-papiers, colle le resultat dans le
Bloc-notes, puis verifie la recherche par nom (eacute -> U+00E9).

Usage : python3 tools/qemu/charmap.py windclone.iso [capture.png]
"""
import importlib.util
import os
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def _run(mon, log, cmd, expect):
    mark = _log_size(log)
    mon.qmp.chord("meta_l-r")
    _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text(cmd)
    mon.key("ret")
    _settings_wait_after(log, mark, expect, 20)


def run_charmap_scenario(iso, shot=None):
    disk = _fresh_disk("charmap")
    log, monp, qmpp = ("/tmp/wc-charmap.log", "/tmp/wc-charmap-mon", "/tmp/wc-charmap-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _run(mon, log, "charmap", r"wm: charmap opened via shell")
        _settings_wait_after(log, 0, r"charmap: opened glyphs=256 range=U\+0020-U\+011F", 20)
        _settings_wait_after(log, 0, r"charmap: selected U\+0041", 20)

        # Selection a la souris : cellule U+0041 (colonne 1, ligne 2).
        # Fenetre WIN_CHARMAP : x=120, y=70, titre 38 px, grille en (x+10, y+42).
        m = _log_size(log)
        mon.click(121 + 10 + 1 * 28 + 14, 70 + 38 + 42 + 2 * 28 + 14)
        _settings_wait_after(log, m, r"charmap: selected U\+0041", 20)

        # Navigation au clavier : Droite -> U+0042, Gauche -> U+0041.
        m = _log_size(log)
        mon.key("right")
        _settings_wait_after(log, m, r"charmap: selected U\+0042", 20)
        m = _log_size(log)
        mon.key("left")
        _settings_wait_after(log, m, r"charmap: selected U\+0041", 20)

        # Recherche par code hexadecimal.
        m = _log_size(log)
        mon.type_text("0041")
        _settings_wait_after(log, m, r"charmap: search '0041' matches=1 sel=U\+0041", 20)

        # Copie reelle dans le presse-papiers du bureau et relecture.
        m = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, m, r"charmap: copy char U\+0041 bytes=1", 20)
        _settings_wait_after(log, m, r"charmap: clipboard readback bytes=1 hex=41", 20)
        _shot_png(mon, "/tmp/wc-charmap.png")
        if shot:
            mon.shot(shot)

        # Preuve du presse-papiers partage : Ctrl+V dans le Bloc-notes.
        _run(mon, log, "notepad", r"wm: note opened via shell")
        time.sleep(0.5)
        m = _log_size(log)
        mon.qmp.chord("ctrl-v")
        _settings_wait_after(log, m, r"notewin: pasted 1", 20)

        # Recherche par nom : eacute -> U+00E9, copie UTF-8 de 2 octets.
        _run(mon, log, "charmap", r"wm: charmap opened via shell")
        time.sleep(0.4)
        m = _log_size(log)
        mon.type_text("eacute")
        _settings_wait_after(log, m, r"charmap: search 'eacute' matches=1 sel=U\+00E9", 20)
        m = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, m, r"charmap: copy char U\+00E9 bytes=2", 20)
        _settings_wait_after(log, m, r"charmap: clipboard readback bytes=2 hex=C3A9", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: charmap -> Editeur de caracteres : 256 glyphes, clic et fleches selectionnent U+0041 puis U+0042, "
          "recherche code '0041' -> copie char U+0041 bytes=1, presse-papiers relu hex=41, collage Bloc-notes 1 octet ; "
          "recherche nom 'eacute' -> U+00E9 copie bytes=2, presse-papiers relu hex=C3A9")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: charmap.py <iso> [capture.png]")
    run_charmap_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
