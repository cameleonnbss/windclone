#!/usr/bin/env python3
"""Preuve QEMU dediee : Lecteur multimedia (0.1.943) — playlist persistante,
precedent/suivant reels, volume, repetition non/tout/un, plein ecran,
persistance de la repetition apres redemarrage.

Usage : python3 tools/qemu/w11_media.py windclone.iso [capture.png]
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


def _open_media(mon, log):
    mark = _log_size(log)
    mon.qmp.chord("meta_l-r")
    _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text("media")
    mon.key("ret")
    _settings_wait_after(log, mark, r"wm: media opened via shell", 20)
    _settings_wait_after(log, mark, r"media: opened \d+ files", 20)
    return mark


def _add_track(mon, log, target):
    for _ in range(10):
        m = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, m, r"media: meta ", 10)
        txt = open(log, errors="replace").read()[m:]
        mm = re.search(r"media: meta (\S+) \d+ bytes", txt)
        if mm and mm.group(1) == target:
            m2 = _log_size(log)
            mon.key("a")
            _settings_wait_after(log, m2, r"media: playlist add " + re.escape(target), 10)
            _settings_wait_after(log, m2, r"media: playlist saved \d+", 10)
            return
    raise SystemExit("media: piste introuvable %s" % target)


def run_media(iso, shot=None):
    disk = _fresh_disk("mediaproof")
    wav = "/tmp/wc-mediaproof.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log = "/tmp/wc-mediaproof.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-mediaproof-mon",
                               "/tmp/wc-mediaproof-qmp", audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        # Deuxieme piste audio : copie de bonjour.wav dans /Musique.
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /Musique/bonjour.wav /Musique/zik2.wav\n")
        _settings_wait_after(log, mark, r"shell: copied /Musique/bonjour\.wav -> /Musique/zik2\.wav", 30)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)

        mark = _open_media(mon, log)
        _settings_wait_after(log, mark, r"media: repeat restored off", 20)
        _add_track(mon, log, "Musique/bonjour.wav")
        _add_track(mon, log, "Musique/zik2.wav")

        # Cycle complet de repetition : non -> tout -> un -> non -> tout -> un.
        m = _log_size(log)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat all", 10)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat one", 10)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat off", 10)
        _settings_wait_after(log, m, r"media: playlist loop off", 10)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat all", 10)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat one", 10)

        # Lecture playlist en repetition un : la piste se rejoue toute seule.
        m = _log_size(log)
        mon.key("p")
        _settings_wait_after(log, m, r"media: playlist play 2 tracks", 10)
        _settings_wait_after(log, m, r"media: play Musique/bonjour\.wav", 10)
        _settings_wait_after(log, m, r"media: repeat one Musique/bonjour\.wav 0", 15)
        _settings_wait_after(log, m, r"media: play Musique/bonjour\.wav", 10)

        # Suivant (n) puis precedent (b) : changements de piste reels.
        m = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, m, r"media: playlist next Musique/zik2\.wav 1", 10)
        _settings_wait_after(log, m, r"media: play Musique/zik2\.wav", 10)
        _settings_wait_after(log, m, r"media: repeat one Musique/zik2\.wav 1", 15)
        m = _log_size(log)
        mon.key("b")
        _settings_wait_after(log, m, r"media: playlist prev Musique/bonjour\.wav 0", 10)
        _settings_wait_after(log, m, r"media: play Musique/bonjour\.wav", 10)

        # Passer en repetition tout, aller sur la derniere piste : retour a la premiere.
        m = _log_size(log)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat off", 10)
        mon.key("l")
        _settings_wait_after(log, m, r"media: repeat all", 10)
        m = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, m, r"media: playlist next Musique/zik2\.wav 1", 10)
        _settings_wait_after(log, m, r"media: play Musique/zik2\.wav", 10)
        _settings_wait_after(log, m, r"media: auto next Musique/bonjour\.wav 0", 15)
        _settings_wait_after(log, m, r"media: play Musique/bonjour\.wav", 10)

        # Volume + / -.
        m = _log_size(log)
        mon.type_text("+")
        _settings_wait_after(log, m, r"media: volume \d+%", 10)
        mon.type_text("-")
        _settings_wait_after(log, m, r"media: volume \d+%", 10)

        # Plein ecran puis retour.
        m = _log_size(log)
        mon.key("f")
        _settings_wait_after(log, m, r"media: fullscreen on", 10)
        time.sleep(0.3)
        mon.key("esc")
        _settings_wait_after(log, m, r"media: fullscreen off", 10)
        if r"media: closed" in open(log, errors="replace").read()[m:]:
            raise SystemExit("media: Echap a ferme le lecteur au lieu de quitter le plein ecran")
        if shot:
            _shot_png(mon, shot)
        m = _log_size(log)
        mon.key("esc")
        _settings_wait_after(log, m, r"media: closed", 10)
    finally:
        _wc_close(proc, mon)

    # Redemarrage : playlist et mode de repetition restaures depuis le disque.
    log2 = "/tmp/wc-mediaproof-boot2.log"
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, "/tmp/wc-mediaproof-boot2-mon",
                                   "/tmp/wc-mediaproof-boot2-qmp", audio_wav=wav)
    try:
        _settings_wait(log2, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon2, W2, H2)
        mark = _open_media(mon2, log2)
        _settings_wait_after(log2, mark, r"media: playlist restored 2 tracks", 20)
        _settings_wait_after(log2, mark, r"media: repeat restored all", 20)
        time.sleep(0.4)
        _shot_png(mon2, "/tmp/wc-mediaproof-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: media -> playlist 2 pistes persistante, precedent/suivant, volume, repetition non/tout/un (un rejoue, tout boucle), plein ecran, repetition 'tout' restauree apres redemarrage")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_media.py <iso> [capture.png]")
    run_media(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
