#!/usr/bin/env python3
"""Preuve QEMU dediee : Photos (0.1.942) — metadonnees EXIF reelles, zoom,
rotation, recadrage a la souris, panneau d'informations, diaporama.

Usage : python3 tools/qemu/w11_photos.py windclone.iso [capture.png]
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


def run_photos(iso, shot=None):
    disk = _fresh_disk("photos")
    log = "/tmp/wc-photos.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-photos-mon", "/tmp/wc-photos-qmp")
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("imgview")
        mon.key("ret")
        _settings_wait_after(log, mark, r"shell: running 'imgview' from the prompt", 20)
        _settings_wait_after(log, mark, r"photo: opened src \d+ images", 30)
        _settings_wait_after(log, mark, r"photo: exif ", 20)
        # Avancer jusqu'a l'image EXIF si besoin.
        for _ in range(4):
            txt = open(log, errors="replace").read()[mark:]
            if re.search(r"photo: exif \S*exif-demo\.jpg make=WindCloneCam model=WC-11 Photo date=2027:01:02 10:30:00", txt):
                break
            m = _log_size(log)
            mon.key("right")
            _settings_wait_after(log, m, r"photo: (next|show) ", 10)
        _settings_wait_after(log, mark, r"photo: exif \S*exif-demo\.jpg make=WindCloneCam model=WC-11 Photo date=2027:01:02 10:30:00", 20)
        txt = open(log, errors="replace").read()[mark:]
        mshow = re.search(r"photo: show \S*exif-demo\.jpg (\d+)x(\d+) JPEG", txt)
        if not mshow:
            mshow = re.search(r"photo: show \S+ (\d+)x(\d+) JPEG", txt)
        if not mshow:
            raise SystemExit("photos: image EXIF non affichee en JPEG")
        ow, oh = int(mshow.group(1)), int(mshow.group(2))

        # Agrandir : 100 -> 150 -> 200 %.
        m = _log_size(log)
        mon.type_text("+")
        _settings_wait_after(log, m, r"photo: zoom 150", 10)
        mon.type_text("+")
        _settings_wait_after(log, m, r"photo: zoom 200", 10)
        # Tourner : 90 puis 180.
        mon.key("r")
        _settings_wait_after(log, m, r"photo: rotate 90", 10)
        mon.key("r")
        _settings_wait_after(log, m, r"photo: rotate 180", 10)
        # Revenir a 100 %, rotation 0.
        mon.key("minus"); mon.key("minus")
        _settings_wait_after(log, m, r"photo: zoom 100", 10)
        mon.key("r"); mon.key("r")
        _settings_wait_after(log, m, r"photo: rotate 0", 10)

        # Informations : panneau avec EXIF.
        mon.key("i")
        _settings_wait_after(log, m, r"photo: info \S*exif-demo\.jpg", 10)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-photos-info.png")

        # Recadrer a la souris puis appliquer.
        m = _log_size(log)
        mon.click(669, 114)
        _settings_wait_after(log, m, r"photo: crop mode on", 10)
        time.sleep(0.2)
        mon.drag(440, 396, 50, 25)
        _settings_wait_after(log, m, r"photo: crop rect x0=\d+ y0=\d+ x1=\d+ y1=\d+ size=(\d+)x(\d+)", 10)
        txt = open(log, errors="replace").read()[m:]
        cm = re.search(r"photo: crop rect x0=\d+ y0=\d+ x1=\d+ y1=\d+ size=(\d+)x(\d+)", txt)
        cw, ch = int(cm.group(1)), int(cm.group(2))
        if cw <= 0 or ch <= 0 or cw >= ow or ch >= oh:
            raise SystemExit("photos: crop invalide %dx%d dans %dx%d" % (cw, ch, ow, oh))
        mon.click(669, 114)
        _settings_wait_after(log, m, r"photo: crop applied x0=\d+ y0=\d+ x1=\d+ y1=\d+ size=%dx%d" % (cw, ch), 10)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-photos-crop.png")

        # Diaporama : demarrer puis arreter.
        m = _log_size(log)
        mon.key("spc")
        _settings_wait_after(log, m, r"photo: slideshow on", 10)
        time.sleep(0.3)
        mon.key("spc")
        _settings_wait_after(log, m, r"photo: slideshow off", 10)
        if shot:
            _shot_png(mon, shot)
        m = _log_size(log)
        mon.key("alt-f4")
        _settings_wait_after(log, m, r"photo: closed", 10)
    finally:
        _wc_close(proc, mon)
    print("    ok: photos -> EXIF reelles (WindCloneCam WC-11 Photo, 2027:01:02 10:30:00), zoom 150/200/100, rotation 90/180/0, recadrage %dx%d, panneau info, diaporama" % (cw, ch))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_photos.py <iso> [capture.png]")
    run_photos(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
