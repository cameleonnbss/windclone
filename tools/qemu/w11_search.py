#!/usr/bin/env python3
"""Preuve QEMU dediee : Recherche Windows unifiee (0.1.944) — un seul champ
trouve applis, fichiers et pages Parametres, classe les resultats et ouvre
directement.

Usage : python3 tools/qemu/w11_search.py windclone.iso [capture.png]
"""
import importlib.util
import os
import re
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def _open_search(mon, log, W, H):
    mark = _log_size(log)
    mon.click(tb_search_pill_x(), H - TASKBAR_H + 24)
    _settings_wait_after(log, mark, r"wm: search opened", 20)
    return mark


def _type_query(mon, log, q):
    mark = _log_size(log)
    mon.type_text(q)
    _settings_wait_after(log, mark, r"search: q=" + re.escape(q) + r" results=\d+", 20)
    time.sleep(0.25)
    return mark


def _hits(log, mark):
    txt = open(log, errors="replace").read()[mark:]
    return re.findall(r"search: hit (\d+) (app|settings|file) ([^|]*)\| ([^\n]*)", txt), txt


def run_search(iso, shot=None):
    disk = _fresh_disk("searchproof")
    log = "/tmp/wc-searchproof.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-searchproof-mon", "/tmp/wc-searchproof-qmp")
    try:
        _wc_clean_desktop(mon, W, H)

        # 1. Classement : "note" -> app Bloc-notes (prefixe) avant fichier notes.txt.
        m = _open_search(mon, log, W, H)
        m = _type_query(mon, log, "note")
        hits, txt = _hits(log, m)
        mres = re.search(r"search: q=note results=(\d+) top=(.+) kind=(\w+)", txt)
        if not mres:
            raise SystemExit("search: pas de ligne de resultats pour note")
        if mres.group(3) != "app":
            raise SystemExit("search: le classement pour 'note' ne place pas une appli en tete: " + mres.group(0))
        if not any(h[1].strip() == "app" and "prog=note" in h[3] for h in hits):
            raise SystemExit("search: application Bloc-notes absente des resultats de 'note'")
        if not any(h[1].strip() == "file" and "Bureau/notes.txt" in h[3] for h in hits):
            raise SystemExit("search: fichier Bureau/notes.txt absent des resultats de 'note'")
        _shot_png(mon, "/tmp/wc-search-note.png")
        mon.key("esc")
        _settings_wait_after(log, m, r"wm: search closed", 20)
        time.sleep(0.25)

        # 2. Ouverture directe d'une appli : "calc" -> Calculatrice.
        m = _open_search(mon, log, W, H)
        m = _type_query(mon, log, "calc")
        hits, txt = _hits(log, m)
        if not any(h[1].strip() == "app" and "prog=calc" in h[3] for h in hits):
            raise SystemExit("search: application calc absente des resultats")
        mon.key("ret")
        _settings_wait_after(log, m, r"search: open app calc ", 20)
        _settings_wait_after(log, m, r"shell: launched 'calc' from the start menu", 20)
        _settings_wait_after(log, m, r"calc: ready", 20)
        time.sleep(0.35)
        _shot_png(mon, "/tmp/wc-search-calc.png")
        mon.key("alt-f4")
        _settings_wait_after(log, m, r"wm: hotkey alt-f4", 20)
        time.sleep(0.4)

        # 3. Page Parametres : "affichage" -> Affichage (page display).
        m = _open_search(mon, log, W, H)
        m = _type_query(mon, log, "affichage")
        hits, txt = _hits(log, m)
        if not any(h[1].strip() == "settings" and "page=6" in h[3] for h in hits):
            raise SystemExit("search: page Parametres Affichage absente des resultats")
        mon.key("ret")
        _settings_wait_after(log, m, r"search: open settings \S+ page=6", 20)
        _settings_wait_after(log, m, r"settings: page display", 20)
        time.sleep(0.35)
        _shot_png(mon, "/tmp/wc-search-settings.png")
        mon.key("alt-f4")
        _settings_wait_after(log, m, r"wm: hotkey alt-f4", 20)
        time.sleep(0.4)

        # 4. Fichier : "aube" -> Images/aube.png, ouverture directe.
        m = _open_search(mon, log, W, H)
        m = _type_query(mon, log, "aube")
        hits, txt = _hits(log, m)
        if not any(h[1].strip() == "file" and "path=Images/aube.png" in h[3] for h in hits):
            raise SystemExit("search: fichier Images/aube.png absent des resultats")
        mon.key("ret")
        _settings_wait_after(log, m, r"search: open file Images/aube\.png aube\.png", 20)
        _settings_wait_after(log, m, r"wm: window raised|wm: window opened|photo: opened|wm: paint opened|paint: opened", 20)
        time.sleep(0.5)
        if shot:
            _shot_png(mon, shot)
        mon.key("esc")
        time.sleep(0.2)
        mon.key("esc")
        time.sleep(0.3)
    finally:
        _wc_close(proc, mon)
    print("    ok: search -> 'note' classe appli avant fichier, 'calc' ouvre Calculatrice, 'affichage' ouvre Parametres>Affichage, 'aube' ouvre Images/aube.png")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_search.py <iso> [capture.png]")
    run_search(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
