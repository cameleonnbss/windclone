#!/usr/bin/env python3
"""Mise en page, suite (lot 0.1.721) : grille en colonnes, areas imbriquees,
gap en pourcentage, unites de fenetre et pistes auto-fill/auto-fit en lignes.

    python3 tools/tests/edge-layout2.py [iso] [tag]

Boote l'ISO, ouvre le navigateur sur une page servie par
tools/net/wcweb.py (port 8083) :
  - `grid-auto-flow: column` (5 cases, 2 lignes de modele : 3 colonnes,
    hauteur de ligne implicite = contenu) et `grid-auto-flow: column dense`
    (une case explique la hauteur, une case auto remplit le trou) ;
  - grille imbriquee dans une grille : `.outer` definit `grid-template-areas`
    ("nav main" "foot foot"), `.inner` (grid-area: main) a ses propres
    `grid-template-areas` ("a b" "c c") et ses enfants `grid-area: a|b|c` ;
  - `gap` en `%` (ligne et colonne separees) dans une grille, et
    `column-gap`/`row-gap` en `%` dans des boites flex (ligne et colonne) ;
  - `calc()`/`min()`/`max()`/`clamp()` avec `vw`, `vh`, `vmin`, `vmax`, `ch`,
    `ex` combines a px et % ;
  - `grid-template-rows: repeat(auto-fill, 64px)` (hauteur 300 px : 4 lignes)
    et `repeat(auto-fit, 64px)` (les lignes vides se replient) ;
  - `fit-content(180px)` qui epouse le contenu court au lieu de prendre
    toujours son plafond.
Le journal doit montrer
`browser: gfx modern ... grid=G/I ... h=H ... tracks=T autofit=A text=X aspect=R
bbox=B gcol=C rowfit=F gappct=P vunits=V` avec C >= 2, F >= 2, P >= 2,
V >= 4, B >= 1 et H >= 700.
Captures : captures/edge-layout2-<tag>-top.png et -mid.png (tag "after" par
defaut ; "before" prend seulement les captures).
"""
import importlib.util
import os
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

PAGE = """<html><head><title>Layout2 WindClone</title><style>
body{margin:0;padding:12px;background:#f8fafc;color:#1f2937;font-size:13px}
h2{font-size:15px;margin:12px 0 4px 0}
.colflow{display:grid;grid-template-rows:80px 60px;grid-auto-flow:column;gap:8px;margin:8px 0}
.colflow div{background-color:#dbeafe;padding:6px;border:1px solid #93c5fd}
.coldense{display:grid;grid-template-rows:60px 60px;grid-auto-flow:column dense;gap:8px;margin:8px 0}
.coldense div{background-color:#fef3c7;padding:6px;border:1px solid #fcd34d}
.cd1{grid-row:2;grid-column:1}
.cd2{grid-row:1 / span 2}
.cd3{background-color:#bbf7d0}
.outer{display:grid;grid-template-columns:180px 1fr;
  grid-template-areas:"nav main" "foot foot";gap:10px 2%;margin:8px 0}
.outer .nav{grid-area:nav;background-color:#e0e7ff;padding:6px}
.outer .foot{grid-area:foot;background-color:#f1f5f9;padding:6px}
.inner{grid-area:main;display:grid;grid-template-columns:1fr 1fr;
  grid-template-areas:"a b" "c c";gap:6px;background-color:#e0f2fe;padding:6px}
.inner .a{grid-area:a;background-color:#bae6fd;padding:4px}
.inner .b{grid-area:b;background-color:#bae6fd;padding:4px}
.inner .c{grid-area:c;background-color:#7dd3fc;padding:4px}
.flexrow{display:flex;column-gap:4%;row-gap:12px;flex-wrap:wrap;margin:8px 0}
.flexrow div{width:42%;background-color:#ede9fe;padding:6px;border:1px solid #c4b5fd}
.flexcol{display:flex;flex-direction:column;row-gap:10px;margin:8px 0}
.flexcol div{background-color:#fce7f3;padding:4px}
.u1{width:calc(100% - 10vw);background-color:#dcfce7;padding:4px}
.u2{width:min(50vw, 300px);background-color:#fef9c3;padding:4px}
.u3{width:clamp(100px, 20vw, 200px);background-color:#ffe4e6;padding:4px}
.u4{width:calc(30ch + 4ex);background-color:#e0f2fe;padding:4px}
.rowsfill{display:grid;grid-template-columns:1fr 1fr;
  grid-template-rows:repeat(auto-fill, 64px);gap:8px;height:300px;margin:8px 0}
.rowsfill div{background-color:#dbeafe;padding:4px;border:1px solid #93c5fd}
.rowsfit{display:grid;grid-template-columns:1fr 1fr;
  grid-template-rows:repeat(auto-fit, 64px);gap:8px;height:300px;margin:8px 0}
.rowsfit div{background-color:#fde68a;padding:4px}
.fit{display:grid;grid-template-columns:fit-content(180px) 1fr;gap:8px;margin:8px 0}
.fit .lbl{background-color:#c7d2fe;padding:4px}
.fit .val{background-color:#f1f5f9;padding:4px}
.gappct{display:grid;grid-template-columns:1fr 1fr;gap:2% 4%;margin:8px 0}
.gappct div{background-color:#bbf7d0;padding:6px}
</style></head><body>
<h2>Grille en colonnes</h2>
<div class="colflow"><div>Col 1 a</div><div>Col 1 b</div><div>Col 2 a</div>
<div>Col 2 b</div><div>Col 3 a</div></div>
<h2>Grille en colonnes dense</h2>
<div class="coldense"><div class="cd1">ligne 2</div><div class="cd2">hauteur 2</div>
<div class="cd3">case auto</div></div>
<h2>Areas imbriquees</h2>
<div class="outer"><div class="nav">nav</div>
<div class="inner"><div class="a">zone a</div><div class="b">zone b</div>
<div class="c">zone c sur deux colonnes</div></div>
<div class="foot">pied sur deux colonnes</div></div>
<h2>Gap en pourcentage</h2>
<div class="gappct"><div>un</div><div>deux</div><div>trois</div><div>quatre</div></div>
<h2>Flex gap</h2>
<div class="flexrow"><div>flex un</div><div>flex deux</div><div>flex trois</div></div>
<div class="flexcol"><div>colonne un</div><div>colonne deux</div></div>
<h2>Unites de fenetre</h2>
<div class="u1">calc(100% - 10vw)</div>
<div class="u2">min(50vw, 300px)</div>
<div class="u3">clamp(100px, 20vw, 200px)</div>
<div class="u4">calc(30ch + 4ex)</div>
<h2>Lignes auto-fill</h2>
<div class="rowsfill"><div>ligne 1</div><div>ligne 2</div><div>ligne 3</div></div>
<h2>Lignes auto-fit</h2>
<div class="rowsfit"><div>seule ligne utile</div><div>case 2</div></div>
<h2>fit-content</h2>
<div class="fit"><div class="lbl">Lien</div><div class="val">colonne 1fr</div></div>
</body></html>"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    tag = sys.argv[2] if len(sys.argv) > 2 else "after"
    webdir = tempfile.mkdtemp(prefix="wcweb-edgelayout2-")
    with open(os.path.join(webdir, "layout2.html"), "w") as fh:
        fh.write(PAGE)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8083", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgelayout2")
    log, monp, qmpp = ("/tmp/wc-edgelayout2.log", "/tmp/wc-edgelayout2-mon",
                       "/tmp/wc-edgelayout2-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8083/layout2.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Layout2 WindClone", 90)
        qd._settings_wait_after(log, mark, r"browser: gfx modern [^\n]* grid=\d+/\d+", 60)
        pat = (r"browser: gfx modern [^\n]* grid=(\d+)/(\d+) [^\n]* items=\d+ "
               r"h=(\d+) [^\n]*tracks=(\d+) autofit=(\d+) text=(\d+) aspect=(\d+) "
               r"bbox=(\d+) gcol=(\d+) rowfit=(\d+) gappct=(\d+) vunits=(\d+)")
        if tag != "before":
            _, m = qd._settings_wait_after(log, mark, pat, 60)
            (gm, gi, ph, trk, af, txt, asp, bbx, gcol, rowfit, gappct,
             vunits) = (int(m.group(i)) for i in range(1, 13))
            deadline = time.time() + 30
            while (ph < 700 or bbx < 1) and time.time() < deadline:
                time.sleep(1.0)
                _, m = qd._settings_wait_after(log, mark, pat, 5)
                (gm, gi, ph, trk, af, txt, asp, bbx, gcol, rowfit, gappct,
                 vunits) = (int(m.group(i)) for i in range(1, 13))
            if ph < 700:
                raise SystemExit("edge-layout2: expected page height >= 700, got %d" % ph)
            if gcol < 2:
                raise SystemExit("edge-layout2: expected gcol>=2, got %d" % gcol)
            if rowfit < 2:
                raise SystemExit("edge-layout2: expected rowfit>=2, got %d" % rowfit)
            if gappct < 2:
                raise SystemExit("edge-layout2: expected gappct>=2, got %d" % gappct)
            if vunits < 4:
                raise SystemExit("edge-layout2: expected vunits>=4, got %d" % vunits)
            if bbx < 1:
                raise SystemExit("edge-layout2: expected bbox>=1, got %d" % bbx)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures",
                                       "edge-layout2-%s-top.png" % tag))
        mon.move_to(300, 200)
        time.sleep(0.3)
        for _ in range(14):
            mon.wheel(1)
            time.sleep(0.15)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures",
                                       "edge-layout2-%s-mid.png" % tag))
        if tag == "before":
            print("    ok: edge-layout2 -> captures avant le lot (%s)" % tag)
        else:
            print("    ok: edge-layout2 -> grid=%d/%d h=%d tracks=%d autofit=%d "
                  "text=%d aspect=%d bbox=%d gcol=%d rowfit=%d gappct=%d "
                  "vunits=%d" % (gm, gi, ph, trk, af, txt, asp, bbx, gcol,
                                 rowfit, gappct, vunits))
    finally:
        qd._wc_close(proc, mon)
        try:
            web.terminate()
            web.wait(timeout=10)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("EDGE LAYOUT2 TEST OK")


if __name__ == "__main__":
    main()
