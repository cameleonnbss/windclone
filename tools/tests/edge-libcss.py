#!/usr/bin/env python3
"""Passerelle libcss : styles calcules + images de fond (lot 0.1.670).

    python3 tools/tests/edge-libcss.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py
(port 8081) avec une feuille externe /app.css et un bloc <style> :
  - .spacer : min-height:420px (feuille externe) ;
  - ul.plain : list-style-type:none (feuille externe, herite par les <li>) ;
  - .mono : font-family:"Consolas","Courier New",monospace ;
  - .stack : position:relative + z-index:5 / z-index:1 sur deux enfants absolus ;
  - .card : border-bottom:3px solid (aucune bordure sur les autres cotes) ;
  - .pct : image de fond repete, background-position:50% 100% (feuille externe) ;
  - .round : border-radius:20px + background-size:cover (image rognee aux coins) ;
  - td.tcell : image de fond sur une cellule de tableau (feuille externe) ;
  - .imp : styles et image de fond venus de /extra.css charge par
    `@import url("extra.css");` en tete de /app.css (bgimg=4) ;
  - .mq et .land : regles @media dans les deux feuilles externes ;
    `(min-width: 600px)` et `(orientation: landscape)` correspondent a la
    fenetre 612x290, `(max-width: 500px)` et `(orientation: portrait)` non ;
  - .grid : grille depuis la feuille externe (`display:grid`,
    `grid-template-columns:repeat(3,1fr)`, `gap:8px`, trois enfants .g1/.g2/.g3
    de 30 px de haut) : attend `grid=1/3` dans le journal ;
  - .bbox : `box-sizing:border-box` avec largeur 200 px, padding et bordures
    par cote (gauche 6 px, droite 2 px, haut 2 px, bas 4 px, feuille externe) ;
  - .mitre : coins carres en onglet (haut 10 px bleu, gauche 10 px rouge,
    droite 4 px vert, bas 4 px noir) depuis /extra.css ;
  - .garea : grille nommee (`grid-template-areas: "head head head"
    "side main main"`, trois enfants `grid-area: head|side|main`) ;
  - .gplace : placement explicite (`grid-column: 2 / 4` sur .gp1,
    `grid-row: 1 / span 2` sur .gp2, .gp3 auto) : les cases ne se
    chevauchent pas ;
  - .calcbox : `width: calc(50% - 20px)`, `height: calc(20px * 2)`,
    `margin: calc(8px + 1%) 0 0 0`, `padding: calc(4px + 0.5%)` ;
  - .badcalc : expressions non supportees (`calc(50% / 0)`,
    `calc(10px * 2px)`, `calc(var(--m))`, `calc(2 + 3)`) qui retombent
    sur auto sans casser la page ;
  - .gshort : raccourci `grid-template: 40px 1fr / 1fr 2fr` (rangees et
    colonnes depuis le raccourci, trois enfants) ;
  - .gdense : raccourci `grid: auto-flow dense / 1fr 1fr` (display:grid,
    deux colonnes, flux dense), trois enfants auto ;
  - .emcalc : `width: calc(100% - 2em)` et `height: calc(2rem + 4px)` avec
    `font-size: 15px` (em sur la police du noeud, rem sur le document) ;
  - .fncalc : `width: min(50%, 300px)` et `height: min(60px, 25%)`
    (min()/max()/clamp() sur width et height).
Attend le journal
`browser: gfx modern flex=F/G grid=5/15 media=2/4 ... items=I h=<hauteur> ...
css=libcss sheets=S ... bgimg=4 ... gplace=5 calc=3 dense=1` avec h >= 400
(sans le min-height venu de libcss la page ferait environ 180 px) et
`gfx: image ok 32x32 http://10.0.2.2:8081/bg.png`.
Capture reelle : captures/edge-libcss.png ; journal /tmp/wc-edgelibcss.log.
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


PAGE = """<html><head><title>Page libcss</title>
<link rel="stylesheet" href="/app.css">
<style>
body{background:#f3f6fb;color:#111827;padding:10px}
h1{font-size:18px;color:#0f172a}
</style></head><body><h1>Passerelle libcss</h1>
<div class="spacer"></div>
<ul class="plain"><li>un</li><li>deux</li><li>trois</li></ul>
<p class="mono">code 01 02 03</p>
<div class="stack">
  <div class="badge">z-index 5</div>
  <div class="below">z-index 1</div>
</div>
<div class="card">bordure basse 3 px</div>
<div class="pct">fond 50% 100%</div>
<div class="round">fond coins arrondis</div>
<table><tr><td class="tcell">cellule fond</td></tr></table>
<div class="imp">importe</div>
<div class="mq">media min-width</div>
<div class="land">media landscape</div>
<div class="grid"><div class="g1">un</div><div class="g2">deux</div><div class="g3">trois</div></div>
<div class="garea"><div class="ga-head">tete</div><div class="ga-side">cote</div><div class="ga-main">principal</div></div>
<div class="gplace"><div class="gp1">col 2-3</div><div class="gp2">lignes 1-2</div><div class="gp3">auto</div></div>
<div class="calcbox">calc mixte</div>
<div class="badcalc">calc invalide</div>
<div class="gshort"><div class="gs1">un</div><div class="gs2">deux</div><div class="gs3">trois</div></div>
<div class="gdense"><div class="gd1">un</div><div class="gd2">deux</div><div class="gd3">trois</div></div>
<div class="emcalc">em rem</div>
<div class="fncalc">min max</div>
<div class="bbox">border-box</div>
<div class="mitre">onglets</div>
</body></html>"""

SHEET = """@import url("extra.css");
.spacer { min-height: 420px; }
ul.plain { list-style-type: none; margin: 0; padding-left: 0; }
.mono { font-family: "Consolas", "Courier New", monospace; font-size: 13px; }
.stack { position: relative; height: 34px; margin-top: 8px; }
.stack .badge { position: absolute; left: 8px; top: 0; z-index: 5;
  background-color: #0f6cbd; color: #ffffff; width: 120px; height: 20px; }
.stack .below { position: absolute; left: 0; top: 6px; z-index: 1;
  background-color: #d97706; width: 150px; height: 20px; }
.card { border-bottom: 3px solid #065f46; background-color: #ffffff;
  padding: 4px; margin-top: 8px; }
.pct { width: 160px; height: 32px; margin-top: 8px; background-color: #ffffff;
  color: #111827; background-image: url("/bg.png"); background-repeat: repeat;
  background-position: 50% 100%; }
.round { width: 72px; height: 72px; margin-top: 8px; border-radius: 20px;
  overflow: hidden; background-color: #0f6cbd; color: #ffffff;
  background-image: url("/bg.png"); background-size: cover; }
table { border-collapse: collapse; margin-top: 8px; }
.tcell { width: 120px; height: 32px; background-color: #dbeafe; color: #111827;
  background-image: url("/bg.png"); background-size: cover; }
@media (min-width: 600px) { .mq { width: 150px; height: 26px; border-left: 5px solid #b91c1c;
  background-color: #fef2f2; color: #111827; } }
@media (max-width: 500px) { .mq { min-height: 400px; } }
.grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; margin-top: 8px; }
.g1, .g2, .g3 { height: 30px; background-color: #e0f2fe; color: #111827;
  border-top: 2px solid #0369a1; }
.bbox { box-sizing: border-box; width: 200px; margin-top: 8px; padding: 10px 14px;
  border-left: 6px solid #b91c1c; border-right: 2px solid #1d4ed8;
  border-top: 2px solid #111827; border-bottom: 4px solid #16a34a;
  background-color: #fef3c7; color: #111827; }
.garea { display: grid; grid-template-columns: 60px 1fr 1fr;
  grid-template-areas: "head head head" "side main main"; gap: 6px; margin-top: 8px; }
.ga-head { grid-area: head; height: 20px; background-color: #dbeafe; color: #111827; }
.ga-side { grid-area: side; height: 32px; background-color: #e0f2fe; color: #111827; }
.ga-main { grid-area: main; height: 32px; background-color: #ede9fe; color: #111827; }
.gplace { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; margin-top: 8px; }
.gp1 { grid-column: 2 / 4; height: 24px; background-color: #dcfce7; color: #111827; }
.gp2 { grid-row: 1 / span 2; height: 40px; background-color: #fef9c3; color: #111827; }
.gp3 { height: 20px; background-color: #fce7f3; color: #111827; }
.calcbox { width: calc(50% - 20px); height: calc(20px * 2); margin: calc(8px + 1%) 0 0 0;
  padding: calc(4px + 0.5%); background-color: #dcfce7; color: #111827;
  border-left: 3px solid #15803d; }
.badcalc { width: calc(50% / 0); height: calc(10px * 2px); margin-left: calc(var(--m));
  padding: 1px calc(2 + 3); background-color: #fee2e2; color: #111827; }
.gshort { display: grid; grid-template: 40px 1fr / 1fr 2fr; gap: 4px; margin-top: 8px; }
.gs1, .gs2, .gs3 { height: 18px; background-color: #e0f2fe; color: #111827; }
.gdense { display: grid; grid: auto-flow dense / 1fr 1fr; gap: 4px; margin-top: 8px; }
.gd1, .gd2, .gd3 { height: 18px; background-color: #dcfce7; color: #111827; }
.emcalc { font-size: 15px; width: calc(100% - 2em); height: calc(2rem + 4px);
  margin-top: 8px; background-color: #fef9c3; color: #111827; }
.fncalc { width: min(50%, 300px); height: min(60px, 25%); margin-top: 8px;
  background-color: #ede9fe; color: #111827; }
"""

# Feuille importee par /app.css : styles propres et requetes media.
EXTRA = """.imp { width: 180px; height: 28px; margin-top: 8px; background-color: #fef3c7;
  color: #111827; border-left: 4px solid #b45309; border-right: 2px dashed #92400e;
  background-image: url("/bg.png"); background-size: cover; }
@media (orientation: landscape) { .land { width: 120px; height: 24px; margin-top: 8px;
  border-right: 3px solid #0f766e; background-color: #ccfbf1; color: #111827; } }
@media (orientation: portrait) { .land { min-height: 400px; } }
.mitre { width: 140px; height: 40px; margin-top: 8px; background-color: #ffffff;
  color: #111827; border-top: 10px solid #2563eb; border-left: 10px solid #dc2626;
  border-right: 4px solid #16a34a; border-bottom: 4px solid #111827; }
"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgelibcss-")
    with open(os.path.join(webdir, "css.html"), "w") as fh:
        fh.write(PAGE)
    with open(os.path.join(webdir, "app.css"), "w") as fh:
        fh.write(SHEET)
    with open(os.path.join(webdir, "extra.css"), "w") as fh:
        fh.write(EXTRA)
    with open(os.path.join(webdir, "bg.png"), "wb") as fh:
        fh.write(solid_png(32, 32, (37, 99, 235)))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8081", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = qd._fresh_disk("edgelibcss")
    log, monp, qmpp = ("/tmp/wc-edgelibcss.log", "/tmp/wc-edgelibcss-mon",
                       "/tmp/wc-edgelibcss-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8081/css.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Page libcss", 90)
        qd._settings_wait_after(
            log, mark,
            r"gfx: image ok 32x32 http://10\.0\.2\.2:8081/bg\.png", 40)
        pat = (r"browser: gfx modern .* grid=(\d+)/(\d+) media=(\d+)/(\d+) .* items=\d+ "
               r"h=(\d+) [^\n]*css=libcss sheets=([3-9]\d*) [^\n]*bgimg=([1-9]\d*)"
               r"[^\n]*gplace=(\d+) [^\n]*calc=(\d+) [^\n]*dense=(\d+)")
        mark, m = qd._settings_wait_after(log, mark, pat, 60)
        gm, gi, mm, mt, h, sheets, nbg, gpl, gcl, gdn = (
            int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)),
            int(m.group(5)), int(m.group(6)), int(m.group(7)),
            int(m.group(8)), int(m.group(9)), int(m.group(10)))
        deadline = time.time() + 30
        while (h < 400 or nbg != 4 or mm != 2 or mt != 4 or gm != 5 or gi != 15 or
               gpl != 5 or gcl != 3 or gdn != 1) and time.time() < deadline:
            time.sleep(1.0)
            mark, m = qd._settings_wait_after(log, mark, pat, 5)
            gm, gi, mm, mt, h, sheets, nbg, gpl, gcl, gdn = (
                int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)),
                int(m.group(5)), int(m.group(6)), int(m.group(7)),
                int(m.group(8)), int(m.group(9)), int(m.group(10)))
        if h < 400:
            raise SystemExit("edge-libcss: expected page height >= 400, got %d" % h)
        if nbg != 4:
            raise SystemExit("edge-libcss: expected 4 background images, got %d" % nbg)
        if mm != 2 or mt != 4:
            raise SystemExit("edge-libcss: expected media=2/4, got %d/%d" % (mm, mt))
        if gm != 5 or gi != 15:
            raise SystemExit("edge-libcss: expected grid=5/15, got %d/%d" % (gm, gi))
        if gpl != 5:
            raise SystemExit("edge-libcss: expected gplace=5, got %d" % gpl)
        if gcl != 3:
            raise SystemExit("edge-libcss: expected calc=3, got %d" % gcl)
        if gdn != 1:
            raise SystemExit("edge-libcss: expected dense=1, got %d" % gdn)
        time.sleep(0.8)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-libcss.png"))
        print("    ok: edge-libcss -> css=libcss sheets=%d h=%d grid=%d/%d media=%d/%d "
              "bgimg=%d gplace=%d calc=%d dense=%d"
              % (sheets, h, gm, gi, mm, mt, nbg, gpl, gcl, gdn))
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
    print("EDGE LIBCSS TEST OK")


if __name__ == "__main__":
    main()
