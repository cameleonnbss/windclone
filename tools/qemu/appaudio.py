#!/usr/bin/env python3
"""Scénario QEMU audio par application (0.1.947).

Joue Musique/bonjour.wav dans le Lecteur multimedia avec le volume media a
100 %, puis 20 % et 0 % (muet). Compare la puissance RMS des segments du WAV
encode par QEMU (-audiodev wav) et verifie les journaux audio: app mix/muted.
"""
import importlib.util
import math
import os
import re
import struct
import sys
import time
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
spec = importlib.util.spec_from_file_location("qemu_desktop",
                                              os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG = "/tmp/wc-appaudio.log"
MON = "/tmp/wc-appaudio-mon"
QMP = "/tmp/wc-appaudio-qmp"
WAV = "/tmp/wc-appaudio.wav"


def play_wav(mon, log, mark):
    mon.click(205, 133)
    qd._settings_wait_after(log, mark, r"media: played Musique/bonjour\.wav", 20)


def window_rms(path):
    """RMS par fenetre de 0,2 s du canal gauche du WAV 16 bits stereo QEMU."""
    w = wave.open(path, "rb")
    ch, width, rate = w.getnchannels(), w.getsampwidth(), w.getframerate()
    data = w.readframes(w.getnframes())
    w.close()
    if width != 2 or ch < 1:
        raise SystemExit("wav: format inattendu %d ch %d octets" % (ch, width))
    frames = len(data) // (width * ch)
    step = max(1, int(rate * 0.2))
    out = []
    for start in range(0, frames, step):
        n = min(step, frames - start)
        raw = data[start * width * ch:(start + n) * width * ch]
        samples = struct.unpack("<%dh" % (len(raw) // 2), raw)[::ch]
        out.append(math.sqrt(sum(x * x for x in samples) / max(1, len(samples))))
    return out


def set_media_volume(mon, log, x):
    qd._ui_open_settings_page(mon, log, 8, "sound")
    time.sleep(0.4)
    mark = qd._log_size(log)
    mon.click(x, 511)                    # piste de l'application media
    qd._settings_wait_after(log, mark, r"settings: app volume media \d+", 20)
    qd._settings_wait_after(log, mark, r"audio: app volume media \d+", 20)
    mon.qmp.chord("alt-f4")
    time.sleep(0.5)


def open_media(mon, log):
    mark = qd._log_size(log)
    mon.qmp.chord("meta_l-r")
    qd._settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text("media")
    mon.key("ret")
    qd._settings_wait_after(log, mark, r"wm: media opened via shell", 20)
    qd._settings_wait_after(log, mark, r"media: opened \d+ files", 20)
    time.sleep(0.5)


def close_media(mon, log):
    mark = qd._log_size(log)
    mon.key("q")
    qd._settings_wait_after(log, mark, r"wm: window closed", 20)
    time.sleep(0.3)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone-0.1.947.iso")
    for f in (WAV, LOG):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    disk = qd._fresh_disk("appaudio")
    proc, mon, W, H = qd._wc_boot(iso, disk, LOG, MON, QMP,
                                  audio_wav=WAV, mem=1024)
    try:
        qd._settings_wait(LOG, r"audio: SB16 DSP ready", 30)
        qd._wc_clean_desktop(mon, W, H)

        # 1) Volume media 100 % (defaut).
        open_media(mon, LOG)
        mark = qd._log_size(LOG)
        play_wav(mon, LOG, mark)
        qd._settings_wait_after(LOG, mark, r"audio: app mix app=media volume=100", 20)
        qd._settings_wait_after(LOG, mark, r"media: playback done Musique/bonjour\.wav", 20)
        close_media(mon, LOG)

        # 2) Volume media 20 % : clic a 20 % de la piste (x=505+44).
        set_media_volume(mon, LOG, 549)
        time.sleep(0.4)
        open_media(mon, LOG)
        mark = qd._log_size(LOG)
        play_wav(mon, LOG, mark)
        qd._settings_wait_after(LOG, mark, r"audio: app mix app=media volume=20", 20)
        qd._settings_wait_after(LOG, mark, r"media: playback done Musique/bonjour\.wav", 20)
        close_media(mon, LOG)

        # 3) Volume media 0 % : muet pour cette application.
        set_media_volume(mon, LOG, 505)
        time.sleep(0.4)
        open_media(mon, LOG)
        mark = qd._log_size(LOG)
        play_wav(mon, LOG, mark)
        qd._settings_wait_after(LOG, mark, r"audio: app muted app=media", 20)
        qd._settings_wait_after(LOG, mark, r"media: playback done Musique/bonjour\.wav", 20)
        close_media(mon, LOG)
        time.sleep(0.3)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)

    rms = window_rms(WAV)
    high = [x for x in rms if x > 10000]
    low = [x for x in rms if 500 < x < 6000]
    if len(high) < 2 or len(low) < 2:
        raise SystemExit("wav: paliers 100%%/20%% absents (rms=%s)" % [round(x) for x in rms])
    r1 = sorted(high)[len(high) // 2]
    r2 = sorted(low)[len(low) // 2]
    r3 = rms[-1]
    if not (r2 < r1 * 0.45 and r2 > r1 * 0.05):
        raise SystemExit("wav: gain 20%% non applique (rms100=%.1f rms20=%.1f)" % (r1, r2))
    if r3 > 1000:
        raise SystemExit("wav: muet non applique (rms fin=%.1f)" % r3)
    txt = open(LOG, errors="replace").read()
    for pat in (r"settings: app volume media 20", r"settings: app volume media 0",
                r"audio: app mix app=media volume=100",
                r"audio: app mix app=media volume=20",
                r"audio: app muted app=media"):
        if not re.search(pat, txt):
            raise SystemExit("journal: motif manquant: " + pat)
    if re.search(r"panic|page fault|fatal exception", txt, re.I):
        raise SystemExit("panne detectee dans le journal")
    print("    RMS WAV: 100%%=%.1f  20%%=%.1f  0%%=%.1f (ratio %.2f)" % (r1, r2, r3, r2 / r1))
    print("    journaux: audio: app mix app=media volume=100/20, audio: app muted app=media")
    print("APP-AUDIO-TEST OK")


if __name__ == "__main__":
    main()
