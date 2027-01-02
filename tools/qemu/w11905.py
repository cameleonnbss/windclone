#!/usr/bin/env python3
"""Preuve QEMU dediee w11905 : Bloc-notes, enregistrement automatique qui
survit a un arret brutal (lot applis Windows 11, issue #427) : texte tape,
sauvegarde automatique journalisee, QEMU tue sans arret propre, puis
redemarrage sur le meme disque et recuperation du document au lancement.

Usage : python3 tools/qemu/w11905.py windclone.iso [capture.png]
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


def _open_notepad(mon, log):
    mark = _log_size(log)
    mon.qmp.chord("meta_l-r")
    _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text("notepad")
    mon.key("ret")
    _settings_wait_after(log, mark, r"wm: note opened via shell", 20)
    return mark


def run_w11905_scenario(iso, shot=None):
    disk = _fresh_disk("w11905")
    log, monp, qmpp = ("/tmp/wc-w11905.log", "/tmp/wc-w11905-mon", "/tmp/wc-w11905-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    saved_bytes = 0
    try:
        _wc_clean_desktop(mon, W, H)
        _open_notepad(mon, log)
        time.sleep(0.5)
        mark = _log_size(log)
        mon.type_text("bonjour autosave")
        _settings_wait_after(log, mark, r"notewin: autosave saved bytes=16 tabs=1", 25)
        saved_bytes = 16
        if saved_bytes != 16:
            raise SystemExit("w11905: autosave too small: %d" % saved_bytes)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-w11905-autosave.png")
        if shot:
            mon.shot(shot)
        # Arret brutal : QEMU tue sans fermeture ni redemarrage propre.
        proc.kill()
        proc.wait(timeout=10)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.7)
    # Redemarrage sur le meme disque : le document est recupere au lancement.
    log2, monp2, qmpp2 = ("/tmp/wc-w11905-boot2.log",
                          "/tmp/wc-w11905-boot2-mon", "/tmp/wc-w11905-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, monp2, qmpp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        _open_notepad(mon2, log2)
        _, m2 = _settings_wait_after(log2, 0, r"notewin: autosave recovered dirty=1 bytes=(\d+)", 25)
        rec_bytes = int(m2.group(1))
        if rec_bytes != saved_bytes:
            raise SystemExit("w11905: recovered %d bytes, expected %d" % (rec_bytes, saved_bytes))
        time.sleep(0.4)
        _shot_png(mon2, "/tmp/wc-w11905-recupere.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: w11905 -> Bloc-notes : autosave saved bytes=%d apres arret brutal (QEMU tue), redemarrage : autosave recovered dirty=1 bytes=%d" % (saved_bytes, rec_bytes))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11905.py <iso> [capture.png]")
    run_w11905_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
