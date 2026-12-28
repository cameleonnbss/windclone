#!/usr/bin/env python3
"""Images de fond CSS background-image: url(...) dans WindClone (lot 0.1.670).

    python3 tools/tests/edge-bgimage.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py :
  - .hero : background-image:url("/bg.png") + background-size:cover ;
  - .banner : raccourci background:#ffffff url('/bg.png') no-repeat center ;
  - un style en ligne background:url(/bg.png) no-repeat ;
  - .fallback : couleur seule (le repli couleur doit rester correct) ;
  - .tile : background-repeat:repeat + background-position:center (mosaique) ;
  - .pct : background-repeat:repeat + background-position:50% 100% (mosaique
    en pourcentage) ;
  - .edge : background-repeat:repeat + background-position:right 10px bottom 5px
    (ancrages avec decalage) ;
  - .round : border-radius:24px + background-size:cover (l'image est rognee
    aux coins arrondis) ;
  - span.ibg : image de fond sur un fragment en ligne ;
  - td.cell : image de fond sur une cellule de tableau ;
  - .sides : bordures par cote (haut 3 px rouge, droite 6 px bleue en
    pointilles, bas 2 px verte, gauche 0, coins arrondis) ;
  - .ml : fragment en ligne colore qui passe sur plusieurs lignes (un
    rectangle de fond par ligne, couleur seule pour garder bgimg=9) ;
  - .sidebox : padding et bordures par cote (gauche 0, droite 8 px, haut
    2 px, bas 4 px) avec `box-sizing:border-box` (largeur 180 px gardee) ;
  - .cbox / .bbox2 : meme largeur 200 px + padding 10 px + bordure 3 px,
    l'une en `content-box` (220 px de large au total), l'autre en
    `border-box` (200 px au total) ;
  - .miter : coins carres en onglet (haut 10 px bleu, gauche 10 px rouge,
    droite 4 px vert, bas 4 px noir).
Le meme fichier bg.png (32x32) est demande une seule fois et peint sur les
neuf elements : attend le journal
`gfx: image ok 32x32 http://10.0.2.2:8080/bg.png` puis
`browser: gfx modern ... bgimg=9`.
Capture reelle : captures/edge-bgimage.png ; journal /tmp/wc-edgebg.log.
"""
import importlib.util
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


def solid_png(w, h, rgb):
    """Build a valid 8-bit RGB PNG (solid colour) without external modules."""
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


PAGE = """<html><head><title>Page fonds CSS</title><style>
body{background:#f3f6fb;color:#111827;padding:10px}
h1{font-size:18px;color:#0f172a}
.hero{width:220px;height:56px;margin-top:8px;border-radius:8px;
  background-image:url("/bg.png");background-size:cover;
  background-color:#0f6cbd;color:#ffffff;padding:6px}
.banner{width:180px;height:32px;margin-top:8px;color:#111827;
  background:#ffffff url('/bg.png') no-repeat center}
.fallback{width:180px;height:32px;margin-top:8px;background-color:#065f46;color:#ffffff}
.tile{width:180px;height:40px;margin-top:8px;background-color:#ffffff;color:#111827;
  background-image:url("/bg.png");background-repeat:repeat;background-position:center}
.pct{width:180px;height:40px;margin-top:8px;background-color:#ffffff;color:#111827;
  background-image:url("/bg.png");background-repeat:repeat;background-position:50% 100%}
.edge{width:180px;height:40px;margin-top:8px;background-color:#ffffff;color:#111827;
  background-image:url("/bg.png");background-repeat:repeat;
  background-position:right 10px bottom 5px}
.round{width:96px;height:96px;margin-top:8px;border-radius:24px;overflow:hidden;
  background-color:#0f6cbd;color:#ffffff;background-image:url("/bg.png");
  background-size:cover}
.ibg{background-color:#fde68a;color:#111827;background-image:url("/bg.png");
  background-size:cover;border-radius:6px}
table{border-collapse:collapse;margin-top:8px}
td{width:120px;height:36px;padding:4px}
td.cell{background-color:#dbeafe;color:#111827;background-image:url("/bg.png");
  background-size:cover}
.sides{width:200px;height:36px;margin-top:8px;background-color:#ffffff;color:#111827;
  border-top:3px solid #dc2626;border-right:6px dashed #2563eb;
  border-bottom:2px solid #16a34a;border-left:0;border-radius:8px}
.ml{background-color:#fde68a;color:#111827;border-radius:4px}
.sidebox{box-sizing:border-box;width:180px;height:36px;margin-top:8px;
  padding:4px 10px 6px 16px;background-color:#fef9c3;color:#111827;
  border-top:2px solid #111827;border-right:8px solid #dc2626;
  border-bottom:4px solid #16a34a;border-left:0}
.cbox{box-sizing:content-box;width:200px;margin-top:8px;padding:10px;
  border:3px solid #7c3aed;background-color:#ede9fe;color:#111827}
.bbox2{box-sizing:border-box;width:200px;margin-top:8px;padding:10px;
  border:3px solid #0f766e;background-color:#ccfbf1;color:#111827}
.miter{width:140px;height:40px;margin-top:8px;background-color:#ffffff;
  color:#111827;border-top:10px solid #2563eb;border-left:10px solid #dc2626;
  border-right:4px solid #16a34a;border-bottom:4px solid #111827}
</style></head><body><h1>Images de fond CSS</h1>
<div class="hero">cover</div>
<div class="banner">raccourci</div>
<div class="fallback">couleur seule</div>
<div style="width:120px;height:28px;margin-top:8px;background:url(/bg.png) no-repeat">inline</div>
<div class="tile">mosaique</div>
<div class="pct">50% 100%</div>
<div class="edge">right 10px bottom 5px</div>
<div class="round">coins</div>
<div class="sides">bordures par cote</div>
<p>texte <span class="ibg">fragment en ligne</span> texte</p>
<p style="width:170px">avant <span class="ml">fragment colore long qui doit passer sur plusieurs lignes de texte pour montrer un fond par ligne</span> apres</p>
<table><tr><td class="cell">cellule</td><td>normale</td></tr></table>
<div class="sidebox">boite par cote</div>
<div class="cbox">content-box</div>
<div class="bbox2">border-box</div>
<div class="miter">onglets</div>
</body></html>"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgebg-")
    with open(os.path.join(webdir, "bg.html"), "w") as fh:
        fh.write(PAGE)
    with open(os.path.join(webdir, "bg.png"), "wb") as fh:
        fh.write(solid_png(32, 32, (20, 184, 166)))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = qd._fresh_disk("edgebg")
    log, monp, qmpp = ("/tmp/wc-edgebg.log", "/tmp/wc-edgebg-mon", "/tmp/wc-edgebg-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/bg.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Page fonds CSS", 90)
        qd._settings_wait_after(
            log, mark,
            r"gfx: image ok 32x32 http://10\.0\.2\.2:8080/bg\.png", 40)
        _, m = qd._settings_wait_after(
            log, mark, r"browser: gfx modern .*bgimg=([1-9]\d*)", 30)
        n = int(m.group(1))
        if n != 9:
            raise SystemExit("edge-bgimage: expected 9 background images, got %d" % n)
        time.sleep(0.8)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-bgimage.png"))
        print("    ok: edge-bgimage -> bg.png 32x32 charge, bgimg=%d" % n)
    finally:
        qd._wc_close(proc, mon)
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("EDGE BGIMAGE TEST OK")


if __name__ == "__main__":
    main()
