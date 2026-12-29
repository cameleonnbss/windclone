#!/usr/bin/env python3
"""Mise en page des pages reelles (lot 0.1.711) : blog long + galerie auto-fit.

    python3 tools/tests/edge-blog.py [iso] [tag]

Boote l'ISO, ouvre le navigateur sur une page de blog servie par
tools/net/wcweb.py (port 8082) : une colonne de texte longue et une galerie
`repeat(auto-fit, minmax(240px, 1fr))`. La page exerce :
  - `grid-template-columns: repeat(auto-fit, minmax(240px, 1fr))` (.gallery,
    cinq cartes ; .solo, une seule carte : l'autre piste se replie) ;
  - `repeat(auto-fill, minmax(150px, 1fr))` (.galleryfill, deux cartes : la
    troisieme piste reste vide mais garde sa place) ;
  - `grid-template-columns: fit-content(180px) minmax(120px, 1fr)` et
    `grid-template-rows: minmax(60px, auto)` (.sidegrid) ;
  - texte long : `line-height: 1.6` (sans unite) et `150%`, `text-indent`,
    `word-spacing`, `letter-spacing`, `white-space: pre-wrap|nowrap|pre-line`,
    `overflow-wrap: break-word` sur un mot de plus de 100 caracteres ;
  - `aspect-ratio: 16 / 9` sur .hero, `max-width` et `min-width` qui ne
    debordent plus (`.wide` demande 900 px dans une fenetre de 612 px) ;
  - `box-sizing: border-box` par defaut (.card fait 240 px padding compris).
Le journal doit montrer
`browser: gfx modern ... grid=4/10 ... h=H ... tracks=4 autofit=3 text=T
aspect=1 bbox=B` avec H >= 1000, T >= 4 et B >= 2.
Captures : captures/edge-blog-<tag>-top.png et
captures/edge-blog-<tag>-gallery.png (tag vaut "after" par defaut).
Avec le tag "before" (ISO 0.1.710), le script prend seulement les captures
avant le lot et ne verifie pas les nouveaux compteurs.
"""
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LONGWORD = "anticonstitutionnellement" * 4

PARAS = "".join(
    "<p>Paragraphe %d : la colonne de texte du blog sert a verifier le rythme "
    "des lignes, la césure des phrases longues et la largeur utile de "
    "l'article. Le texte reste lisible sur toute la hauteur de la page.</p>" % i
    for i in range(1, 15))

PAGE = """<html><head><title>Blog WindClone</title><style>
body{margin:0;padding:12px;background:#f8fafc;color:#1f2937;font-size:13px}
header{background:#0f172a;color:#ffffff;padding:10px 12px}
header h1{font-size:20px;margin:0 0 4px 0}
header p{margin:0;color:#cbd5e1}
.post{max-width:560px;margin:0 auto;padding:10px 0}
.post h2{font-size:17px;margin:12px 0 6px 0}
.post p{line-height:1.6;margin:0 0 8px 0}
.lead{line-height:150%%;font-size:14px}
.indent{text-indent:24px}
.spaced{word-spacing:4px;letter-spacing:1px}
.wrap{white-space:pre-wrap;background:#ffffff;border:1px solid #cbd5e1;padding:6px}
.nowrap{white-space:nowrap;background:#fef9c3;padding:4px}
.preline{white-space:pre-line;background:#e0f2fe;padding:6px}
.long{overflow-wrap:break-word;word-wrap:break-word;background:#fee2e2;padding:6px}
.hero{width:100%%;max-width:520px;aspect-ratio:16 / 9;margin:10px 0;
  background-color:#0f6cbd;color:#ffffff;padding:8px}
.gallery{display:grid;grid-template-columns:repeat(auto-fit, minmax(240px, 1fr));
  gap:10px;margin:12px 0}
.galleryfill{display:grid;grid-template-columns:repeat(auto-fill, minmax(150px, 1fr));
  gap:8px;margin:12px 0}
.solo{display:grid;grid-template-columns:repeat(auto-fit, minmax(240px, 1fr));
  gap:10px;margin:12px 0}
.card{width:240px;max-width:100%%;padding:10px;border:1px solid #94a3b8;
  background-color:#ffffff;height:64px}
.solo .card{width:100%%}
.galleryfill .tile{height:48px;padding:6px;border:1px solid #94a3b8;
  background-color:#e0f2fe}
.sidegrid{display:grid;grid-template-columns:fit-content(180px) minmax(120px, 1fr);
  grid-template-rows:minmax(60px, auto);gap:8px;margin:12px 0}
.sideA{background-color:#dbeafe;padding:6px}
.sideB{background-color:#ede9fe;padding:6px}
.wide{min-width:900px;background-color:#fef3c7;padding:6px}
footer{background:#e2e8f0;padding:8px;margin-top:12px}
</style></head><body>
<header><h1>Le blog de WindClone</h1><p>Texte long, galerie auto-fit et mise en page reelle</p></header>
<article class="post">
<h2>Un article de fond</h2>
<p class="lead">Bienvenue sur le blog de demonstration. Cette page sert a verifier
la mise en page d'une vraie page longue dans le navigateur de l'OS.</p>
<p class="indent">Ce paragraphe commence par un retrait de premiere ligne de 24 pixels.</p>
<p class="spaced">Ces mots sont espaces et ces lettres sont ecartees pour verifier word-spacing et letter-spacing.</p>
<div class="wrap">ligne pre-wrap une
ligne pre-wrap deux avec des   espaces conserves
ligne pre-wrap trois</div>
<p class="nowrap">Une phrase nowrap qui reste sur une seule ligne.</p>
<div class="preline">premiere ligne pre-line
seconde ligne pre-line
troisieme ligne pre-line</div>
<p class="long">Un mot tres long suit : %s et le texte continue apres lui.</p>
<div class="hero">aspect-ratio 16 / 9</div>
%s
<h2>Galerie auto-fit</h2>
<div class="gallery">
  <div class="card">Carte 1</div><div class="card">Carte 2</div>
  <div class="card">Carte 3</div><div class="card">Carte 4</div>
  <div class="card">Carte 5</div>
</div>
<h2>Galerie auto-fill</h2>
<div class="galleryfill">
  <div class="tile">Vignette 1</div><div class="tile">Vignette 2</div>
</div>
<h2>Auto-fit avec une seule carte</h2>
<div class="solo"><div class="card">Carte seule repliee</div></div>
<h2>Colonnes fit-content et minmax</h2>
<div class="sidegrid"><div class="sideA">fit-content(180px)</div>
<div class="sideB">minmax(120px, 1fr)</div></div>
<div class="wide">min-width 900 px dans une fenetre de 612 px</div>
</article>
<footer>Fin de la page de blog</footer>
</body></html>""" % (LONGWORD, PARAS)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    tag = sys.argv[2] if len(sys.argv) > 2 else "after"
    webdir = tempfile.mkdtemp(prefix="wcweb-edgeblog-")
    with open(os.path.join(webdir, "blog.html"), "w") as fh:
        fh.write(PAGE)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8082", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgeblog")
    log, monp, qmpp = ("/tmp/wc-edgeblog.log", "/tmp/wc-edgeblog-mon",
                       "/tmp/wc-edgeblog-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8082/blog.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Blog WindClone", 90)
        qd._settings_wait_after(log, mark, r"browser: gfx modern [^\n]* grid=\d+/\d+", 60)
        pat = (r"browser: gfx modern [^\n]* grid=(\d+)/(\d+) [^\n]* items=\d+ "
               r"h=(\d+) [^\n]*tracks=(\d+) autofit=(\d+) text=(\d+) aspect=(\d+) "
               r"bbox=(\d+)")
        if tag != "before":
            _, m = qd._settings_wait_after(log, mark, pat, 60)
            gm, gi, ph, trk, af, txt, asp, bbx = (int(m.group(i)) for i in range(1, 9))
            deadline = time.time() + 30
            while (ph < 1000 or txt < 4 or bbx < 2) and time.time() < deadline:
                time.sleep(1.0)
                _, m = qd._settings_wait_after(log, mark, pat, 5)
                gm, gi, ph, trk, af, txt, asp, bbx = (int(m.group(i)) for i in range(1, 9))
            if ph < 1000:
                raise SystemExit("edge-blog: expected page height >= 1000, got %d" % ph)
            if gm != 4 or gi != 10:
                raise SystemExit("edge-blog: expected grid=4/10, got %d/%d" % (gm, gi))
            if trk < 4:
                raise SystemExit("edge-blog: expected tracks>=4, got %d" % trk)
            if af < 2:
                raise SystemExit("edge-blog: expected autofit>=2, got %d" % af)
            if txt < 4:
                raise SystemExit("edge-blog: expected text>=4, got %d" % txt)
            if asp < 1:
                raise SystemExit("edge-blog: expected aspect>=1, got %d" % asp)
            if bbx < 2:
                raise SystemExit("edge-blog: expected bbox>=2, got %d" % bbx)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures",
                                       "edge-blog-%s-top.png" % tag))
        # Defilement jusqu'a la galerie auto-fit puis capture.
        mon.move_to(300, 200)
        time.sleep(0.3)
        for _ in range(28):
            mon.wheel(1)
            time.sleep(0.15)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures",
                                       "edge-blog-%s-gallery.png" % tag))
        if tag == "before":
            print("    ok: edge-blog -> captures avant le lot (%s)" % tag)
        else:
            print("    ok: edge-blog -> grid=%d/%d h=%d tracks=%d autofit=%d "
                  "text=%d aspect=%d bbox=%d" % (gm, gi, ph, trk, af, txt, asp, bbx))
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
    print("EDGE BLOG TEST OK")


if __name__ == "__main__":
    main()
