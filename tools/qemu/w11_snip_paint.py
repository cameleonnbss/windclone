#!/usr/bin/env python3
"""Preuve QEMU dediee : Capture d'ecran et Paint (0.1.958).

Capture d'une region a la souris, d'une fenetre active et de l'ecran entier :
PNG a la taille exacte dans /Images, ouvert dans Paint. Puis dessin dans Paint
(crayon, ligne, rectangle, ellipse, remplissage, gomme, couleur, epaisseur,
annuler/retablir), enregistrement PNG, relecture et zoom. Le PNG est relu
depuis le disque de persistance et ses pixels sont verifies.

Usage : python3 tools/qemu/w11_snip_paint.py windclone.iso [capture.png]
"""
import importlib.util
import os
import re
import struct
import sys
import time
import zlib

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


# --- lecture du magasin persistant WINDCLONE-DISK (format de disk_save) -----
def store_extract(disk, wanted):
    data = open(disk, "rb").read()
    if data[:14] != b"WINDCLONE-DISK":
        raise SystemExit("store: en-tete WINDCLONE-DISK absent sur %s" % disk)
    count = struct.unpack_from("<I", data, 20)[0]
    haddr = 512 + ((count + 3) // 4) * 512
    name = wanted.lstrip("/")
    for i in range(count):
        e = data[512 + i * 128:512 + (i + 1) * 128]
        nm = e[:64].split(b"\0")[0].decode(errors="replace")
        if nm != name:
            continue
        size = struct.unpack_from("<Q", e, 64)[0]
        off = struct.unpack_from("<Q", e, 76)[0]
        return data[haddr + off:haddr + off + size]
    raise SystemExit("store: fichier /%s absent du disque persiste" % name)


def store_list(disk, prefix):
    data = open(disk, "rb").read()
    count = struct.unpack_from("<I", data, 20)[0]
    out = []
    for i in range(count):
        e = data[512 + i * 128:512 + (i + 1) * 128]
        nm = e[:64].split(b"\0")[0].decode(errors="replace")
        if nm.startswith(prefix):
            out.append(nm)
    return out


def decode_png(blob):
    if blob[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("png: signature invalide")
    pos = 8
    idat = b""
    w = h = bd = ct = 0
    pal = b""
    while pos < len(blob):
        ln = struct.unpack(">I", blob[pos:pos + 4])[0]
        typ = blob[pos + 4:pos + 8]
        dat = blob[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _, _, il = struct.unpack(">IIBBBBB", dat)
            if bd != 8 or ct not in (0, 2, 3, 4, 6) or il != 0:
                raise SystemExit("png: format non gere bd=%d ct=%d" % (bd, ct))
        elif typ == b"PLTE":
            pal = dat
        elif typ == b"IDAT":
            idat += dat
        elif typ == b"IEND":
            break
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ct]
    stride = w * ch
    prev = bytearray(stride)
    rows = []
    p = 0
    for y in range(h):
        ft = raw[p]; p += 1
        cur = bytearray(raw[p:p + stride]); p += stride
        for i in range(stride):
            a = cur[i - ch] if i >= ch else 0
            b = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if ft == 1:
                cur[i] = (cur[i] + a) & 255
            elif ft == 2:
                cur[i] = (cur[i] + b) & 255
            elif ft == 3:
                cur[i] = (cur[i] + ((a + b) >> 1)) & 255
            elif ft == 4:
                pa = abs(b - c); pb = abs(a - c); pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                cur[i] = (cur[i] + pr) & 255
        rows.append(bytes(cur))
        prev = cur
    return w, h, ct, ch, pal, rows


def png_pixel(img, x, y):
    w, h, ct, ch, pal, rows = img
    if x < 0 or y < 0 or x >= w or y >= h:
        return None
    p = rows[y][x * ch:(x + 1) * ch]
    if ct in (0, 4):
        return (p[0], p[0], p[0])
    if ct in (2, 6):
        return (p[0], p[1], p[2])
    i = p[0] * 3
    return (pal[i], pal[i + 1], pal[i + 2])


def unique_colors(img):
    w, h, ct, ch, pal, rows = img
    seen = set()
    for y in range(0, h, 3):
        for x in range(0, w, 3):
            seen.add(png_pixel(img, x, y))
    return len(seen)


def near_color(img, cx, cy, color, radius=4):
    for y in range(cy - radius, cy + radius + 1):
        for x in range(cx - radius, cx + radius + 1):
            if png_pixel(img, x, y) == color:
                return True
    return False


def run_snip_paint(iso, shot=None):
    disk = _fresh_disk("snip-paint")
    log = "/tmp/wc-snip-paint.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-snip-paint-mon",
                               "/tmp/wc-snip-paint-qmp")
    captures = {}
    try:
        _wc_clean_desktop(mon, W, H)

        # ---- 1. Region choisie a la souris (Win+Shift+S) ------------------
        mark = _log_size(log)
        mon.qmp.chord("meta_l-shift-s")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Shift\+S", 20)
        _settings_wait_after(log, mark, r"snipping: started", 20)
        time.sleep(0.3)
        mon.drag(300, 200, 240, 160)
        _, m = _settings_wait_after(log, mark,
            r"snipping: saved (/Images/Capture_\d{8}-\d{6}\.png) 240x160", 90)
        region_path = m.group(1)
        captures["region"] = region_path
        _settings_wait_after(log, mark, r"snipping: opened in paint " +
                             re.escape(region_path), 30)
        _settings_wait_after(log, mark, r"paint: loaded Images/Capture_", 20)
        _settings_wait_after(log, mark, r"paint: png decoded 240x160 type=2", 20)
        blob = store_extract(disk, region_path)
        img = decode_png(blob)
        if img[0] != 240 or img[1] != 160:
            raise SystemExit("region: PNG %dx%d au lieu de 240x160" % (img[0], img[1]))
        ncol = unique_colors(img)
        if ncol < 8:
            raise SystemExit("region: capture uniforme (%d couleurs)" % ncol)
        print("    region: %s -> PNG 240x160, %d octets, %d couleurs" %
              (region_path, len(blob), ncol))

        # ---- 2. Plein ecran depuis l'outil Capture ------------------------
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("snip")
        mon.key("ret")
        _settings_wait_after(log, mark, r"snipwin: opened via shell", 20)
        _settings_wait_after(log, mark, r"snipwin: opened", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(300, 307)
        _settings_wait_after(log, mark, r"snipwin: mode fullscreen", 20)
        mark = _log_size(log)
        mon.click(300, 395)
        _settings_wait_after(log, mark, r"snipping: fullscreen armed", 20)
        _, m = _settings_wait_after(log, mark,
            r"snipping: saved (/Images/Capture_\d{8}-\d{6}\.png) 1024x768", 120)
        full_path = m.group(1)
        captures["full"] = full_path
        _settings_wait_after(log, mark, r"snipping: opened in paint " +
                             re.escape(full_path), 30)
        _settings_wait_after(log, mark, r"paint: png decoded 1024x768 type=2", 30)
        blob = store_extract(disk, full_path)
        img = decode_png(blob)
        if img[0] != 1024 or img[1] != 768:
            raise SystemExit("plein ecran: PNG %dx%d au lieu de 1024x768" % (img[0], img[1]))
        ncol = unique_colors(img)
        if ncol < 50:
            raise SystemExit("plein ecran: capture uniforme (%d couleurs)" % ncol)
        print("    plein ecran: %s -> PNG 1024x768, %d octets, %d couleurs" %
              (full_path, len(blob), ncol))

        # ---- 3. Fenetre active (Paint, 640x500) ---------------------------
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("snip")
        mon.key("ret")
        _settings_wait_after(log, mark, r"snipwin: opened via shell", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(300, 259)
        _settings_wait_after(log, mark, r"snipwin: mode active", 20)
        mark = _log_size(log)
        mon.click(300, 395)
        _settings_wait_after(log, mark, r"snipping: active window mode", 20)
        time.sleep(0.4)
        mon.click(400, 300)
        _, m = _settings_wait_after(log, mark,
            r"snipping: saved (/Images/Capture_\d{8}-\d{6}\.png) 640x500", 120)
        active_path = m.group(1)
        captures["active"] = active_path
        _settings_wait_after(log, mark, r"snipping: opened in paint " +
                             re.escape(active_path), 30)
        _settings_wait_after(log, mark, r"paint: png decoded 640x500 type=2", 30)
        blob = store_extract(disk, active_path)
        img = decode_png(blob)
        if img[0] != 640 or img[1] != 500:
            raise SystemExit("fenetre active: PNG %dx%d au lieu de 640x500" % (img[0], img[1]))
        if unique_colors(img) < 8:
            raise SystemExit("fenetre active: capture uniforme")
        print("    fenetre active: %s -> PNG 640x500, %d octets" %
              (active_path, len(blob)))

        # ---- 4. Paint : dessin, annuler/retablir, PNG, relecture, zoom ----
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, mark, r"paint: new", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.double_click(450, 88)
        _settings_wait_after(log, mark,
            r"wm: maximize screen 0 x=0 y=0 w=1024 h=720", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-snip-paint-max.png")

        ox, oy = 117, 102       # origine du canevas 1024x768, fenetre agrandie

        def hold_click(x, y, dwell=0.45):
            # Le compositeur peint a son rythme : un clic court peut tomber
            # entre deux images. Maintenir le bouton garantit la prise.
            mon.move_to(x, y)
            time.sleep(0.25)
            mon.qmp.button("left", True)
            time.sleep(dwell)
            mon.qmp.button("left", False)
            time.sleep(0.15)

        def click_wait(x, y, pat, timeout=20):
            m = _log_size(log)
            hold_click(x, y)
            _settings_wait_after(log, m, pat, timeout)

        def key_wait(key, pat, timeout=20):
            m = _log_size(log)
            if key in ("+", "-"):
                mon.type_text(key)
            else:
                mon.key(key)
            _settings_wait_after(log, m, pat, timeout)

        # Palette : indice 1 rouge, 2 vert, 3 bleu, 4 jaune.
        click_wait(303, 56, r"paint: color 1")
        key_wait("1", r"paint: tool pencil")
        key_wait("+", r"paint: brush 3")
        m = _log_size(log)
        mon.drag(300, 200, 60, 0)
        _settings_wait_after(log, m, r"paint: stroke [1-9]\d* pixels", 20)

        click_wait(351, 56, r"paint: color 3")
        key_wait("2", r"paint: tool line")
        m = _log_size(log)
        mon.drag(300, 240, 100, 0)
        _settings_wait_after(log, m, r"paint: shape line [1-9]\d* pixels", 20)

        click_wait(327, 56, r"paint: color 2")
        key_wait("3", r"paint: tool rect")
        m = _log_size(log)
        mon.drag(420, 160, 100, 60)
        _settings_wait_after(log, m, r"paint: shape rect [1-9]\d* pixels", 20)

        click_wait(375, 56, r"paint: color 4")
        key_wait("5", r"paint: tool fill")
        m = _log_size(log)
        hold_click(470, 190)
        _settings_wait_after(log, m, r"paint: fill [1-9]\d* pixels", 20)

        click_wait(351, 56, r"paint: color 3")
        key_wait("4", r"paint: tool circle")
        m = _log_size(log)
        mon.drag(420, 250, 100, 60)
        _settings_wait_after(log, m, r"paint: shape circle [1-9]\d* pixels", 20)

        key_wait("1", r"paint: tool pencil")
        key_wait("e", r"paint: eraser on")
        m = _log_size(log)
        mon.drag(310, 200, 20, 0)
        _settings_wait_after(log, m, r"paint: stroke [1-9]\d* pixels", 20)
        key_wait("e", r"paint: eraser off")

        # Annuler la gomme : le crayon rouge revient.
        key_wait("z", r"paint: undo remaining \d+")
        time.sleep(0.3)

        # 1er enregistrement PNG (apres annulation de la gomme).
        m = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, m, r"paint: save as \(type name, Enter\)", 20)
        time.sleep(0.3)
        mon.type_text("/Images/paint-proof.png")
        mon.key("ret")
        _settings_wait_after(log, m, r"paint: saved Images/paint-proof\.png \(png\)", 30)
        _, sm = _settings_wait_after(log, m, r"paint: saved checksum ([0-9a-f]{8})", 20)
        undo_sum = sm.group(1)
        _settings_wait_after(log, m, r"disk_save: done", 60)
        time.sleep(0.2)
        img = decode_png(store_extract(disk, "/Images/paint-proof.png"))
        if img[0] != 1024 or img[1] != 768:
            raise SystemExit("paint: PNG %dx%d au lieu de 1024x768" % (img[0], img[1]))
        checks = [
            ("crayon rouge", 203, 98, (255, 0, 0)),
            ("ligne bleue", 230, 138, (0, 0, 255)),
            ("bord rectangle vert", 303, 80, (0, 170, 0)),
            ("remplissage jaune", 353, 88, (255, 255, 0)),
            ("fond blanc", 800, 300, (255, 255, 255)),
        ]
        for label, x, y, col in checks:
            got = png_pixel(img, x, y)
            if got != col:
                raise SystemExit("paint: %s en (%d,%d) = %s, attendu %s" %
                                 (label, x, y, got, col))
        if not near_color(img, 403, 178, (0, 0, 255), 4):
            raise SystemExit("paint: contour d'ellipse bleu absent pres de (403,178)")
        print("    paint PNG apres annulation: 1024x768, pixels crayon/ligne/rectangle/"
              "remplissage/ellipse verifies, checksum=%s" % undo_sum)

        # Retablir la gomme : la zone gommee redevient blanche.
        key_wait("j", r"paint: redo remaining \d+")
        time.sleep(0.3)
        m = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, m, r"paint: saved Images/paint-proof\.png \(png\)", 30)
        _, sm = _settings_wait_after(log, m, r"paint: saved checksum ([0-9a-f]{8})", 20)
        redo_sum = sm.group(1)
        _settings_wait_after(log, m, r"disk_save: done", 60)
        time.sleep(0.2)
        img = decode_png(store_extract(disk, "/Images/paint-proof.png"))
        if png_pixel(img, 205, 98) != (255, 255, 255):
            raise SystemExit("paint: gomme non retablie en (205,98) = %s" %
                             (png_pixel(img, 205, 98),))
        if png_pixel(img, 186, 98) != (255, 0, 0):
            raise SystemExit("paint: crayon rouge efface hors gomme en (186,98) = %s" %
                             (png_pixel(img, 186, 98),))
        if undo_sum == redo_sum:
            raise SystemExit("paint: checksum identique apres retablissement")
        print("    paint PNG apres retablissement: gomme blanche en (205,98), crayon "
              "rouge en (186,98), checksum=%s" % redo_sum)

        # Annuler de nouveau, puis rouvrir le PNG existant : etat recharge identique.
        key_wait("z", r"paint: undo remaining \d+")
        time.sleep(0.3)
        m = _log_size(log)
        mon.key("o")
        _settings_wait_after(log, m, r"paint: open dialog", 20)
        time.sleep(0.3)
        mon.type_text("/Images/paint-proof.png")
        mon.key("ret")
        _settings_wait_after(log, m, r"paint: loaded Images/paint-proof\.png \(\d+ painted pixels\)", 30)
        _settings_wait_after(log, m, r"paint: png decoded 1024x768 type=3", 20)
        _, lm = _settings_wait_after(log, m, r"paint: loaded checksum ([0-9a-f]{8})", 20)
        if lm.group(1) != redo_sum:
            raise SystemExit("paint: PNG rouvert checksum %s != %s" %
                             (lm.group(1), redo_sum))

        # Zoom 200 %, 400 %, retour a 100 %.
        click_wait(58, 490, r"paint: zoom 200 display=2048x1536")
        click_wait(90, 490, r"paint: zoom 400 display=4096x3072")
        click_wait(25, 490, r"paint: zoom 100 display=1024x768")
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-snip-paint-done.png")
        if shot:
            _shot_png(mon, shot)
        m = _log_size(log)
        hold_click(303, 56)         # outil actif : le crayon rouge reste choisi
        _settings_wait_after(log, m, r"paint: color 1", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: snip_paint -> captures region 240x160, plein ecran 1024x768 et "
          "fenetre active 640x500 en PNG exactes dans /Images puis ouvertes dans "
          "Paint ; Paint dessine (crayon/ligne/rectangle/ellipse/remplissage/gomme/"
          "couleur/epaisseur), annule/retablit, enregistre le PNG 1024x768, le "
          "rouvre avec le meme checksum et zoome 200/400/100 OK")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_snip_paint.py <iso> [capture.png]")
    run_snip_paint(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
