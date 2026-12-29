#!/usr/bin/env python3
"""Moteur CSS, troisieme lot (0.1.742) : auto-fill, alignement, gap em/rem,
aspect-ratio sur images et blocs, overflow:auto pilote au clavier et a la
souris.

    python3 tools/tests/edge-css3.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py
(port 8084) :
  - `grid-template-columns: 80px repeat(auto-fill, minmax(110px, 1fr))` :
    la piste explicite et son gap sont retires avant de compter les
    repetitions ; les pistes auto-fill vides restent live ;
  - `align-items` / `justify-items` / `place-items`, `align-self` /
    `justify-self` / `place-self` sur une grille et sur des boites flex ;
  - `column-gap: 1em`, `row-gap: 0.5rem` separes dans une grille et dans un
    flex en ligne, `row-gap` dans un flex en colonne ;
  - `aspect-ratio` sur un bloc (`2 / 1`), un bloc large (`4 / 1`), une image
    en bloc (`16 / 9`) et une image en ligne (`4 / 3`) ;
  - `overflow: auto` : molette dans la boite, PgDn au clavier (boite
    focalisee par le clic/molette), glisser du pouce de l'ascenseur a la
    souris, puis un second bloc.
Le journal doit montrer
`browser: gfx modern ... grid=... scroll=2 ... aspect=A bbox=B ... fill=F
align=L ...` avec F >= 1, L >= 2, A >= 3, scroll = 2 et h >= 500, puis
`browser: scrollbox 1 scroll=S max=M` (molette), `... key` (PgDn) et
`... drag` (glisser).
Captures : captures/edge-css3-top.png, -scroll.png, -align.png,
-bottom.png.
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

LINES = "".join("<p>Ligne %d de la boite a defilement, texte assez long "
                "pour depasser la hauteur fixe.</p>" % i for i in range(1, 13))
LINES2 = "".join("<p>Bloc deux, ligne %d.</p>" % i for i in range(1, 13))

PAGE = """<html><head><title>CSS3 WindClone</title><style>
body{margin:0;padding:10px;background:#f8fafc;color:#1f2937;font-size:13px}
h2{font-size:15px;margin:10px 0 4px 0}
.scroller{width:240px;height:110px;overflow:auto;border:1px solid #334155;
  background-color:#ffffff;margin:0 0 8px 0}
.scroller p{margin:2px 0}
.scroller .end{background-color:#fef08a}
.gfill{display:grid;grid-template-columns:80px repeat(auto-fill, minmax(110px, 1fr));
  column-gap:1em;row-gap:0.5rem;align-items:center;justify-items:center;margin:8px 0}
.gfill div{background-color:#bbf7d0;padding:6px;width:90px}
.gfill .tall{height:40px}
.gfill .enditem{align-self:end;justify-self:end}
.gplace{display:grid;grid-template-columns:1fr 1fr;place-items:center;
  gap:0.5rem 1em;margin:8px 0}
.gplace div{background-color:#bfdbfe;padding:4px}
.gplace .ps{place-self:end start}
.frow{display:flex;flex-wrap:wrap;align-items:center;column-gap:1.5em;
  row-gap:0.5rem;margin:8px 0;background-color:#f1f5f9;padding:6px}
.frow .f1{background-color:#fde68a;padding:4px}
.frow .ftall{background-color:#fca5a5;height:40px;padding:4px}
.frow .fend{align-self:flex-end;justify-self:end;background-color:#c4b5fd;padding:4px}
.fcol{display:flex;flex-direction:column;height:110px;align-items:center;
  justify-content:center;row-gap:0.5rem;margin:8px 0;background-color:#ecfeff}
.fcol div{background-color:#a5f3fc;padding:4px}
.fcol .fstart{align-self:flex-start}
.arbox{width:180px;aspect-ratio:2 / 1;background-color:#0f6cbd;color:#ffffff;
  padding:6px;margin:6px 0}
.arbig{width:160px;aspect-ratio:4 / 1;background-color:#10b981;color:#ffffff;
  padding:4px;margin:6px 0}
.arimg{display:block;width:200px;aspect-ratio:16 / 9;background-color:#f59e0b;
  margin:6px 0}
.ov2{width:220px;height:80px;overflow:auto;border:1px solid #64748b;
  background-color:#ffffff;margin:8px 0}
.ov2 p{margin:2px 0}
</style></head><body>
<div class="scroller">%s<p class="end">FIN du defilement</p></div>
<h2>Grille auto-fill, gap em/rem, align/justify</h2>
<div class="gfill"><div>1</div><div class="tall">2 haut</div>
<div class="enditem">3 fin</div><div>4</div></div>
<h2>place-items / place-self</h2>
<div class="gplace"><div>centre</div><div class="ps">fin debut</div>
<div>trois</div><div>quatre</div></div>
<h2>Flex align-self / justify-self, gap em/rem</h2>
<div class="frow"><div class="f1">flex un</div><div class="ftall">flex haut</div>
<div class="fend">flex fin</div></div>
<div class="fcol"><div class="fstart">debut</div><div>centre</div></div>
<h2>aspect-ratio sur blocs et images</h2>
<div class="arbox">bloc 2 / 1</div>
<div class="arbig">bloc 4 / 1</div>
<img class="arimg" src="/absent-css3.png" alt="image 16/9">
<img style="width:120px;aspect-ratio:4 / 3" src="/absent-css3.png" alt="image 4/3">
<h2>Second overflow auto</h2>
<div class="ov2">%s</div>
<p>Bas de page CSS3.</p>
</body></html>""" % (LINES, LINES2)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgecss3-")
    with open(os.path.join(webdir, "css3.html"), "w") as fh:
        fh.write(PAGE)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8084", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgcss3")
    log, monp, qmpp = ("/tmp/wc-edgecss3.log", "/tmp/wc-edgecss3-mon",
                       "/tmp/wc-edgecss3-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 173, 112     # origine du canevas 612x368 dans la fenetre
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8084/css3.html\n")
        qd._settings_wait_after(log, mark, r"browser: title CSS3 WindClone", 90)
        qd._settings_wait_after(log, mark, r"browser: gfx modern [^\n]* grid=\d+/\d+", 60)
        pat = (r"browser: gfx modern [^\n]* items=\d+ h=(\d+) [^\n]*"
               r"scroll=(\d+) [^\n]*aspect=(\d+) [^\n]*fill=(\d+) [^\n]*align=(\d+)")
        _, m = qd._settings_wait_after(log, mark, pat, 60)
        ph, scr, asp, fil, aln = (int(m.group(i)) for i in range(1, 6))
        deadline = time.time() + 25
        while (ph < 500 or aln < 2 or asp < 3 or fil < 1) and time.time() < deadline:
            time.sleep(1.0)
            _, m = qd._settings_wait_after(log, mark, pat, 5)
            ph, scr, asp, aln, fil = (int(m.group(i)) for i in range(1, 6))
        if ph < 500:
            raise SystemExit("edge-css3: expected page height >= 500, got %d" % ph)
        if scr != 2:
            raise SystemExit("edge-css3: expected scroll=2 (two overflow boxes), got %d" % scr)
        if fil < 1:
            raise SystemExit("edge-css3: expected fill>=1 (auto-fill grid), got %d" % fil)
        if aln < 2:
            raise SystemExit("edge-css3: expected align>=2, got %d" % aln)
        if asp < 3:
            raise SystemExit("edge-css3: expected aspect>=3, got %d" % asp)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css3-top.png"))

        # Boite 1 : molette, puis PgDn sur la boite focalisee, puis glisser le
        # pouce de l'ascenseur. La boite est la premiere de la page.
        bx, by = OX + 34, OY + 78
        mon.move_to(bx + 90, by + 20)
        time.sleep(0.3)
        mon.wheel(1)
        time.sleep(0.6)
        _, m1 = qd._settings_wait_after(
            log, mark, r"browser: scrollbox 1 scroll=(\d+) max=(\d+)", 20)
        if int(m1.group(1)) <= 0:
            for _ in range(3):
                mon.wheel(1)
                time.sleep(0.3)
            _, m1 = qd._settings_wait_after(
                log, mark, r"browser: scrollbox 1 scroll=([1-9]\d*) max=(\d+)", 20)
        s1 = int(m1.group(1))
        mon.key("pgdn")
        time.sleep(0.5)
        _, mk = qd._settings_wait_after(
            log, mark, r"browser: scrollbox 1 scroll=(\d+) max=(\d+) key", 15)
        s2 = int(mk.group(1))
        if s2 <= s1:
            raise SystemExit("edge-css3: PgDn did not scroll box 1 (%d -> %d)" % (s1, s2))
        # Boite 1 : x=10, y=10, w=240, h=110 ; piste a x=242..250. Apres PgDn
        # (scroll=89, max=610) le pouce occupe y=24..42 : on l'attrape a y=31.
        mon.drag(bx + 246, by + 31, 0, 40)
        time.sleep(0.6)
        qd._settings_wait_after(
            log, mark, r"browser: scrollbox 1 scroll=(\d+) max=(\d+) drag", 20)
        # Le glisser produit un premier echantillon au point de depart puis
        # un par pas de mouvement : on garde la derniere position atteinte.
        time.sleep(0.4)
        ds = re.findall(r"browser: scrollbox 1 scroll=(\d+) max=(\d+) drag",
                        open(log, errors="replace").read()[mark:])
        s3 = int(ds[-1][0])
        if s3 <= s2:
            raise SystemExit("edge-css3: thumb drag did not scroll box 1 (%d -> %d)" % (s2, s3))
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css3-scroll.png"))

        # Defilement de la page (hors des boites) : grille, flex, images.
        mon.move_to(bx + 540, by + 100)
        time.sleep(0.3)
        for _ in range(7):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css3-align.png"))
        for _ in range(18):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css3-bottom.png"))

        # Le journal garde une ligne par mouvement de boite : au moins un
        # defilement clavier (suffixe " key") et un glisser de pouce (" drag").
        txt = open(log, errors="replace").read()[mark:]
        keyc = len(re.findall(r"browser: scrollbox \d+ scroll=\d+ max=\d+ key", txt))
        dragc = len(re.findall(r"browser: scrollbox \d+ scroll=\d+ max=\d+ drag", txt))
        if keyc < 1:
            raise SystemExit("edge-css3: expected a keyboard scrollbox line, got %d" % keyc)
        if dragc < 1:
            raise SystemExit("edge-css3: expected a drag scrollbox line, got %d" % dragc)
        lm = re.findall(r"browser: gfx modern [^\n]* scrollkey=(\d+) scrolldrag=(\d+)", txt)
        if not lm:
            raise SystemExit("edge-css3: scrollkey/scrolldrag missing from the log")
        print("    ok: edge-css3 -> h=%d scroll=%d fill=%d align=%d aspect=%d "
              "wheel=%d key=%d drag=%d" % (ph, scr, fil, aln, asp, s1, s2, s3))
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
    print("EDGE CSS3 TEST OK")


if __name__ == "__main__":
    main()
