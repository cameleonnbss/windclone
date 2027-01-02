#!/usr/bin/env python3
"""Preuve QEMU dediee : Outil Capture video v2 (0.1.939).

- zone choisie a la souris par deux clics dans le plan d'ecran ;
- plus de 60 images (enregistrement de 6,8 s, 10 images/s) ;
- fichier ecrit sur le disque (/Videos/capture.wcap), puis relu apres
  redemarrage sur le meme disque.

Usage : python3 tools/qemu/vrec_persist.py windclone.iso [capture.png]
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

# Fenetre vrec : (380,100) 480x470, client (381,138), plan d'ecran (403,338) 220x165.
MAP_X, MAP_Y, MAP_W, MAP_H = 403, 338, 220, 165


def _map_click(mon, sx, sy, sw, sh):
    mx = MAP_X + int(round(sx * MAP_W / sw))
    my = MAP_Y + int(round(sy * MAP_H / sh))
    mon.click(mx, my)


def run_vrec_persist(iso, shot=None):
    disk = _fresh_disk("vrecp")
    log = "/tmp/wc-vrecp.log"
    log2 = "/tmp/wc-vrecp-boot2.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-vrecp-mon", "/tmp/wc-vrecp-qmp")
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("vrec")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: vrec opened via shell", 20)
        _settings_wait_after(log, mark, r"vrec: opened zone=100,100 size=160x120", 20)

        # Deux clics dans le plan d'ecran : (200,150) puis (320,240) -> 120x90.
        m = _log_size(log)
        _map_click(mon, 200, 150, W, H)
        _settings_wait_after(log, m, r"vrec: zone anchor x=", 10)
        _map_click(mon, 320, 240, W, H)
        _, mz = _settings_wait_after(log, m, r"vrec: zone x=(\d+) y=(\d+) w=(\d+) h=(\d+)", 10)
        zx, zy, zw, zh = int(mz.group(1)), int(mz.group(2)), int(mz.group(3)), int(mz.group(4))
        if zw <= 0 or zh <= 0 or zw > 640 or zh > 480:
            raise SystemExit("vrec: bad zone %dx%d" % (zw, zh))

        m = _log_size(log)
        mon.key("r")
        _settings_wait_after(log, m, r"vrec: start zone=%d,%d size=%dx%d format=WCV1 interval_ms=100 file=/Videos/capture\.wcap disk=1" % (zx, zy, zw, zh), 20)
        time.sleep(11.0)
        m = _log_size(log)
        mon.key("s")
        _, ms = _settings_wait_after(log, m, r"vrec: stop frames=(\d+) bytes=(\d+) duration_ms=(\d+) reason=key", 20)
        frames, nbytes, dur = int(ms.group(1)), int(ms.group(2)), int(ms.group(3))
        if frames <= 60:
            raise SystemExit("vrec: expected >60 frames, got %d" % frames)
        fsz = 8 + zw * zh * 3
        expect_bytes = 16 + frames * fsz
        if nbytes != expect_bytes or dur <= 9000:
            raise SystemExit("vrec: bad stop values frames=%d bytes=%d expected=%d duration_ms=%d" % (frames, nbytes, expect_bytes, dur))
        _settings_wait_after(log, m, r"vrec: verify magic=WCV1 width=%d height=%d bpp=3 frames=%d bytes=%d" % (zw, zh, frames, expect_bytes), 20)
        _settings_wait_after(log, m, r"vrec: verify frame0=FRM1 index=0 last=FRM1 index=%d" % (frames - 1), 20)
        _settings_wait_after(log, m, r"vrec: disk file bytes=%d magic=WCV1 width=%d height=%d bpp=3 frames=%d" % (expect_bytes, zw, zh, frames), 20)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-vrecp.png")
        if shot:
            _shot_png(mon, shot)
        _wc_close(proc, mon)
    except BaseException:
        try:
            _wc_close(proc, mon)
        except Exception:
            pass
        raise

    # Redemarrage sur le meme disque : rouvrir vrec et relire le fichier.
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, "/tmp/wc-vrecp-mon2", "/tmp/wc-vrecp-qmp2")
    try:
        _wc_clean_desktop(mon2, W2, H2)
        mark2 = _log_size(log2)
        mon2.qmp.chord("meta_l-r")
        _settings_wait_after(log2, mark2, r"wm: run dialog opened", 20)
        mon2.type_text("vrec")
        mon2.key("ret")
        _settings_wait_after(log2, mark2, r"vrec: opened zone=", 20)
        _settings_wait_after(log2, mark2, r"vrec: disk file bytes=%d magic=WCV1 width=%d height=%d bpp=3 frames=%d" % (expect_bytes, zw, zh, frames), 20)
        time.sleep(0.3)
        _shot_png(mon2, "/tmp/wc-vrecp-boot2.png")
        _wc_close(proc2, mon2)
    except BaseException:
        try:
            _wc_close(proc2, mon2)
        except Exception:
            pass
        raise
    print("    ok: vrec_persist -> zone souris %d,%d %dx%d, frames=%d (>60) duree=%d ms octets=%d, relu apres redemarrage WCV1 frames=%d" % (zx, zy, zw, zh, frames, dur, nbytes, frames))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: vrec_persist.py <iso> [capture.png]")
    run_vrec_persist(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
