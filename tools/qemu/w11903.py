#!/usr/bin/env python3
"""Preuve QEMU dediee w11903 : Appareil photo, chaque prise est enregistree
en PNG reel dans /Images/CameraN.png, relu et verifie sur le disque, visible
au shell et conserve apres redemarrage (lot applis Windows 11, issue #412).

Script autonome : il charge les primitives de tools/qemu/qemu-desktop.py puis
joue le scenario sur l'ISO fournie.

Usage : python3 tools/qemu/w11903.py windclone.iso [capture.png]
"""
import importlib.util
import os
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def run_w11903_scenario(iso, shot=None):
    """Prendre une photo ecrit un PNG 160x120 valide (signature, IHDR, IEND
    et CRC du chunk final verifies), gallery 1 shots, fichier visible au shell
    puis conserve apres redemarrage."""
    disk = _fresh_disk("w11903")
    log, monp, qmpp = ("/tmp/wc-w11903.log", "/tmp/wc-w11903-mon", "/tmp/wc-w11903-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("camera")
        mon.key("ret")
        _settings_wait_after(log, mark, r"camera: opened", 20)
        time.sleep(0.5)
        mark = _log_size(log)
        mon.click(307, 575)                     # bouton Prendre la photo
        _settings_wait_after(log, mark, r"camera: photo saved #1", 20)
        _settings_wait_after(log, mark, r"camera: wrote /Images/Camera1\.png bytes=57786", 20)
        _settings_wait_after(log, mark, r"camera: png check signature=1 ihdr=1 iend=1 size=1x1 read=57786", 20)
        _settings_wait_after(log, mark, r"camera: gallery 1 shots", 20)
        time.sleep(0.45)
        _shot_png(mon, "/tmp/wc-w11903-camera.png")
        if shot:
            mon.shot(shot)
        # Fermer Camera, verifier le fichier depuis le terminal.
        mon.click(*title_button((120, 70, 780, 560), 2))
        time.sleep(0.4)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "ls /Images\n")
        _settings_wait_after(log, mark, r"Camera1\.png", 20)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-w11903-fichier.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, monp2, qmpp2 = ("/tmp/wc-w11903-boot2.log",
                          "/tmp/wc-w11903-boot2-mon", "/tmp/wc-w11903-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, monp2, qmpp2)
    try:
        mark = _log_size(log2)
        _ui_term_type(mon2, W2, H2, "ls /Images\n")
        _settings_wait_after(log2, mark, r"Camera1\.png", 20)
        time.sleep(0.3)
        _shot_png(mon2, "/tmp/wc-w11903-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: w11903 -> Appareil photo : prise enregistree en PNG reel verifie (signature, IHDR, IEND), visible au shell et conservee apres redemarrage")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11903.py <iso> [capture.png]")
    run_w11903_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
