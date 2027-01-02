#!/usr/bin/env python3
"""Preuve QEMU dediee : Outil Capture video (lot applis Windows 11).

Ouvre vrec, demarre l'enregistrement au clavier (R), attend une dizaine
d'images, arrete au clavier (S), verifie le journal (start, frame, stop avec
nombre d'images, duree et octets, puis relecture du fichier WCV1/FRM1).

Usage : python3 tools/qemu/vrec.py windclone.iso [capture.png]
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


def run_vrec_scenario(iso, shot=None):
    disk = _fresh_disk("vrec")
    log, monp, qmpp = ("/tmp/wc-vrec.log", "/tmp/wc-vrec-mon", "/tmp/wc-vrec-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("vrec")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: vrec opened via shell", 20)
        _settings_wait_after(log, mark, r"vrec: opened zone=100,100 160x120 keys=R start S stop Q close", 20)

        m = _log_size(log)
        mon.key("r")
        _settings_wait_after(log, m, r"vrec: start zone=100,100 160x120 format=WCV1 interval_ms=100 file=/Videos/capture\.wcap", 20)
        _settings_wait_after(log, m, r"vrec: frame 1 bytes=57608", 20)
        time.sleep(2.6)
        m = _log_size(log)
        mon.key("s")
        _, ms = _settings_wait_after(log, m, r"vrec: stop frames=(\d+) bytes=(\d+) duration_ms=(\d+) reason=key", 20)
        frames, nbytes, dur = int(ms.group(1)), int(ms.group(2)), int(ms.group(3))
        if frames < 5:
            raise SystemExit("vrec: too few frames: %d" % frames)
        expect_bytes = 16 + frames * 57608
        if nbytes != expect_bytes or dur <= 0:
            raise SystemExit("vrec: bad stop values frames=%d bytes=%d expected=%d duration_ms=%d" % (frames, nbytes, expect_bytes, dur))
        _settings_wait_after(log, m, r"vrec: verify magic=WCV1 width=160 height=120 bpp=3 frames=%d bytes=%d" % (frames, expect_bytes), 20)
        _settings_wait_after(log, m, r"vrec: verify frame0=FRM1 index=0 last=FRM1 index=%d" % (frames - 1), 20)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-vrec.png")
        if shot:
            _shot_png(mon, shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: vrec -> Outil Capture video : R demarre, S arrete, frames=%d duree=%d ms octets=%d, fichier /Videos/capture.wcap relu WCV1/FRM1 frames=%d" % (frames, dur, nbytes, frames))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: vrec.py <iso> [capture.png]")
    run_vrec_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
