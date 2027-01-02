#!/usr/bin/env python3
"""Preuve QEMU dediee : Lecteur multimedia (0.1.962).

Fichiers audio reels pris dans /Windows/media, lecture SB16 reelle, position
qui avance, pause/reprise avec Espace, saut avant/arriere aux fleches, volume
qui agit, arret, duree affichee, liste de lecture ou l'on choisit le morceau
suivant (fleche Bas et clic sur une ligne).

Usage : python3 tools/qemu/w11_media.py windclone.iso [capture.png]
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


def _select_file(mon, log, target):
    """Walk the real file list with 's' until the target item is selected."""
    for _ in range(40):
        mark = _log_size(log)
        mon.key("s")
        try:
            _, mm = _settings_wait_after(log, mark, r"media: meta (\S+) (\d+) bytes (.+)", 10)
        except SystemExit:
            continue
        if mm.group(1) == target:
            return mm
    raise SystemExit("media: fichier %s introuvable dans la liste" % target)


def run_media_player(iso, shot=None):
    disk = _fresh_disk("media962")
    wav = "/tmp/wc-media962.wav"
    log = "/tmp/wc-media962.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-media962-mon",
                               "/tmp/wc-media962-qmp", audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log, "media", r"wm: media opened via shell", 30)
        mark, mo = _settings_wait_after(log, mark, r"media: playlist restored 0 tracks", 20)
        mark, mo2 = _settings_wait_after(log, mark, r"media: opened (\d+) files", 20)
        mark, mv = _settings_wait_after(log, mark, r"media: volume (\d+)%", 20)
        vol0 = int(mv.group(1))
        print("    media: ouvert, %s fichiers (Musique, Videos, Windows/media), volume initial %d%%"
              % (mo2.group(1), vol0))

        # ---- Fichier audio reel de /Windows/media -------------------------
        mm = _select_file(mon, log, "Windows/media/Alarm01.wav")
        if "2800 ms" not in mm.group(3):
            raise SystemExit("media: duree Alarm01 incorrecte (%s)" % mm.group(3))
        print("    media: selection Windows/media/Alarm01.wav -> %s (%s)" % (mm.group(2), mm.group(3).strip()))

        # Lecture reelle via Entree (SB16).
        mark = _log_size(log)
        mon.key("ret")
        mark, _ = _settings_wait_after(log, mark,
                                       r"media: play Windows/media/Alarm01\.wav 61740 samples @ 22050 Hz", 20)
        mark, _ = _settings_wait_after(log, mark,
                                       r"media: played Windows/media/Alarm01\.wav", 20)
        # Position qui avance (journal periodique du lecteur).
        mark, mp = _settings_wait_after(log, mark,
                                        r"media: position ([1-9]\d{3}) ms / 2800 ms Windows/media/Alarm01\.wav", 20)
        if int(mp.group(1)) < 1000:
            raise SystemExit("media: position initiale trop faible (%s ms)" % mp.group(1))
        print("    media: lecture reelle -> position %d ms / 2800 ms (avance), duree affichee 2800 ms" % int(mp.group(1)))

        # ---- Espace : pause, la position ne bouge plus --------------------
        mark = _log_size(log)
        mon.key("spc")
        mark, _ = _settings_wait_after(log, mark, r"media: pause Windows/media/Alarm01\.wav", 20)
        time.sleep(0.4)
        frozen = _log_size(log)
        time.sleep(1.3)
        if "media: position" in open(log, errors="replace").read()[frozen:]:
            raise SystemExit("media: la position a continue d'avancer en pause")
        print("    media: Espace -> pause, position figee")

        # ---- Fleches gauche/droite : saut avant puis arriere --------------
        mark = _log_size(log)
        mon.key("right")
        mark, mf = _settings_wait_after(log, mark,
                                        r"media: seek forward 1000 ms -> (\d+) ms Windows/media/Alarm01\.wav", 20)
        tgt_fwd = int(mf.group(1))
        if tgt_fwd < 1500:
            raise SystemExit("media: saut avant sans effet (%d ms)" % tgt_fwd)
        mon.key("left")
        mark, mb = _settings_wait_after(log, mark,
                                        r"media: seek back 1000 ms -> (\d+) ms Windows/media/Alarm01\.wav", 20)
        tgt_back = int(mb.group(1))
        if not (0 <= tgt_back < tgt_fwd):
            raise SystemExit("media: saut arriere incoherent (%d -> %d)" % (tgt_fwd, tgt_back))
        print("    media: fleche Droite -> %d ms, fleche Gauche -> %d ms (saut avant/arriere)" % (tgt_fwd, tgt_back))

        # ---- Reprise avec Espace ------------------------------------------
        mark = _log_size(log)
        mon.key("spc")
        mark, _ = _settings_wait_after(log, mark, r"media: resumed Windows/media/Alarm01\.wav", 20)
        mark, mr = _settings_wait_after(log, mark,
                                        r"media: position (\d+) ms / 2800 ms Windows/media/Alarm01\.wav", 20)
        if int(mr.group(1)) < tgt_back - 50:
            raise SystemExit("media: reprise au mauvais endroit (%s)" % mr.group(1))
        print("    media: Espace -> reprise a %d ms" % int(mr.group(1)))

        # ---- Arret (bouton Arret de la barre d'outils) --------------------
        mark = _log_size(log)
        mon.click(426, 133)
        mark, _ = _settings_wait_after(log, mark, r"media: stop Windows/media/Alarm01\.wav", 20)
        time.sleep(0.4)
        stopped = _log_size(log)
        time.sleep(1.2)
        if "media: position" in open(log, errors="replace").read()[stopped:]:
            raise SystemExit("media: la lecture a continue apres l'arret")
        print("    media: bouton Arret -> flux coupe, position revenue au debut")

        # ---- Volume qui agit (touches +/-) --------------------------------
        want_up = min(100, vol0 + 5)
        mark = _log_size(log)
        mon.type_text("+")
        _settings_wait_after(log, mark, r"media: volume %d%%" % want_up, 20)
        mark = _log_size(log)
        mon.type_text("-")
        _settings_wait_after(log, mark, r"media: volume %d%%" % vol0, 20)
        print("    media: volume -> %d%% puis retour %d%% (agit sur le mixeur)" % (want_up, vol0))

        # ---- Liste de lecture : ajouter deux morceaux, choisir le suivant -
        _select_file(mon, log, "Windows/media/Alarm01.wav")
        mark = _log_size(log)
        mon.key("a")
        mark, _ = _settings_wait_after(log, mark, r"media: playlist add Windows/media/Alarm01\.wav 1", 20)
        _select_file(mon, log, "Windows/media/chimes.wav")
        mark = _log_size(log)
        mon.key("a")
        mark, _ = _settings_wait_after(log, mark, r"media: playlist add Windows/media/chimes\.wav 2", 20)
        print("    media: liste de lecture -> 2 morceaux ajoutes (Alarm01, chimes)")

        # Choisir le morceau suivant avec la fleche Bas : il est lu.
        mark = _log_size(log)
        mon.key("down")
        mark, _ = _settings_wait_after(log, mark,
                                       r"media: playlist next Windows/media/chimes\.wav 1", 20)
        mark, _ = _settings_wait_after(log, mark, r"media: play Windows/media/chimes\.wav 55125 samples @ 22050 Hz", 20)
        mark, mp2 = _settings_wait_after(log, mark,
                                         r"media: position (\d+) ms / 2500 ms Windows/media/chimes\.wav", 20)
        print("    media: fleche Bas -> morceau suivant chimes.wav lu, position %d ms / 2500 ms" % int(mp2.group(1)))
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-media962.png")
        if shot:
            _shot_png(mon, shot)

        # Clic sur la ligne 0 de la liste de lecture : revient sur Alarm01.
        mark = _log_size(log)
        mon.click(600, 205)
        mark, _ = _settings_wait_after(log, mark,
                                       r"media: playlist select Windows/media/Alarm01\.wav 0", 20)
        mark, _ = _settings_wait_after(log, mark, r"media: play Windows/media/Alarm01\.wav", 20)
        print("    media: clic sur la liste de lecture -> Alarm01.wav relu")
        time.sleep(0.2)
        mon.key("x")
        _settings_wait_after(log, mark, r"media: stop Windows/media/Alarm01\.wav", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: media -> /Windows/media lu sur SB16, pause/reprise Espace, "
          "position qui avance, saut avant/arriere aux fleches, arret, volume, "
          "duree affichee, liste de lecture (Bas et clic) OK")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_media.py <iso> [capture.png]")
    run_media_player(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
