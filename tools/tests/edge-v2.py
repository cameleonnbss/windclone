#!/usr/bin/env python3
"""Lot navigateur v2 (0.1.668) : test de bout en bout local dans QEMU.

    python3 tools/tests/edge-v2.py [iso]

Page locale servie par tools/net/wcweb.py dans la VM :
  - v2a : fixed/sticky, float/clear, tableau colspan/rowspan, min/max-width,
    @import local, @media, unites %/em/rem/vw/vh ;
  - v2b : overflow:auto avec ascenseur (molette), :hover, :focus ;
  - formget : formulaire GET complet (hidden, texte, case, radio, liste,
    zone de texte) verifie cote serveur apres decodage ;
  - formpost : formulaire POST complet avec mot de passe, verifie cote serveur ;
  - navigation : liens, retour, avant, recharger, favori, telechargement ;
  - deux onglets avec titres et historiques separes.
Captures : captures/edge-v2-*.png ; journal /tmp/wc-edgev2.log.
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

CSS = """<html><head><title>Page complete CSS</title><style>
@import url("import.css");
body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}
.fixedtop{position:fixed;top:0;left:0;width:100%;height:22px;background:#0f6cbd;color:#ffffff;z-index:5}
.stickyhead{position:sticky;top:24px;background:#e0f2fe;padding:3px}
h1{font-size:18px;margin:28px 0 6px}
.fl{float:left;width:80px;height:36px;background:#f59e0b;margin:0 8px 4px 0}
.clr{clear:both;background:#dcfce7;height:18px}
table{border-collapse:collapse;width:90%}
td,th{border:1px solid #64748b;padding:2px}
table .wide{background:#cffafe}
.mm{min-width:180px;max-width:220px;background:#ede9fe;margin-top:4px;padding:2px}
.units div{margin-top:2px;padding:1px}
.u1{width:20vw;background:#fecaca}
.u2{width:10rem;background:#bbf7d0}
.u3{width:12em;background:#fde68a}
.u4{width:25%;background:#bfdbfe}
@media (min-width:500px){.mq{color:#15803d;font-weight:bold}}
@media (max-width:400px){.mq{color:#b91c1c}}
.imported{background:#fce7f3;color:#9d174d}
.imp-from{font-style:italic}
</style></head><body>
<div class="fixedtop">barre fixe</div>
<div class="stickyhead">entete sticky</div>
<h1>Page complete CSS</h1>
<div class="fl">flottant</div>
<p>Texte a cote du flottant avec float et clear.</p>
<div class="clr">sous le flottant (clear)</div>
<table><tr><th rowspan="2">Titre</th><th colspan="2">Colonnes fusionnees</th></tr>
<tr><td>cellule 1</td><td>cellule 2</td></tr>
<tr><td class="wide" colspan="2">large</td><td>droite</td></tr></table>
<div class="mm">min-width et max-width</div>
<div class="units"><div class="u1">20vw</div><div class="u2">10rem</div>
<div class="u3">12em</div><div class="u4">25%</div></div>
<p class="mq">media query active (fenetre 612 px)</p>
<div class="imported imp-from">feuille importee</div>
<a class="hoverlink" href="/navA.html">Lien vers page A</a>
</body></html>"""

IMPORT_CSS = (".imported{background:#fce7f3;color:#9d174d}\n"
              ".imp-from{font-style:italic}\n")

CSS_B = """<html><head><title>Page defilement et focus</title><style>
body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}
h1{font-size:16px;margin:0 0 4px}
.scrollbox{width:220px;height:64px;overflow:auto;border:1px solid #334155;background:#ffffff}
.scrollbox p{margin:2px 0}
.scrollbox .end{background:#fef08a}
input:focus{background:#fef3c7;border:2px solid #d97706}
.hoverbox{width:140px;height:26px;background:#e2e8f0;margin-top:6px;padding:3px}
.hoverbox:hover{background:#fca5a5}
a:hover{color:#b91c1c}
</style></head><body><h1>Defilement, focus, survol</h1>
<div class="scrollbox" id="sb">
<p>ligne 1 du cadre</p><p>ligne 2 du cadre</p><p>ligne 3 du cadre</p>
<p>ligne 4 du cadre</p><p>ligne 5 du cadre</p><p>ligne 6 du cadre</p>
<p>ligne 7 du cadre</p><p>ligne 8 du cadre</p><p class="end">fin du cadre</p>
</div>
<div style="margin-top:6px"><input type="text" name="focusdemo" placeholder="essai focus"></div>
<div class="hoverbox" id="hb">survol</div>
<p><a class="link" href="/navA.html">Lien page A</a></p>
</body></html>"""

FORMGET = """<html><head><title>Formulaire GET</title><style>
body{margin:0;padding:8px;font-size:12px;background:#f8fafc;color:#0f172a}
h1{font-size:16px;margin:0 0 4px}
p{margin:3px 0}
input[type=text],input[type=password]{width:150px;border:1px solid #64748b;padding:1px}
textarea{width:200px;height:34px;border:1px solid #64748b}
select{border:1px solid #64748b;background:#ffffff}
input[type=submit]{background:#0f6cbd;color:#ffffff;border:0;padding:3px 8px}
</style></head><body><h1>Formulaire GET</h1>
<form method="get" action="/formget">
<input type="hidden" name="src" value="menu">
<p>Texte: <input type="text" name="q"></p>
<p>Case: <input type="checkbox" name="agree" value="on"></p>
<p>Rouge: <input type="radio" name="color" value="red"> Bleu: <input type="radio" name="color" value="blue"></p>
<p>Langue: <select name="lang"><option value="fr" selected>Francais</option><option value="en">Anglais</option></select></p>
<p>Note: <textarea name="note" rows="2" cols="24"></textarea></p>
<p><input type="submit" value="Envoyer GET"></p>
</form></body></html>"""

FORMPOST = """<html><head><title>Formulaire POST</title><style>
body{margin:0;padding:8px;font-size:12px;background:#f8fafc;color:#0f172a}
h1{font-size:16px;margin:0 0 4px}
p{margin:3px 0}
input[type=text],input[type=password]{width:150px;border:1px solid #64748b;padding:1px}
textarea{width:200px;height:34px;border:1px solid #64748b}
select{border:1px solid #64748b;background:#ffffff}
input[type=submit]{background:#0f6cbd;color:#ffffff;border:0;padding:3px 8px}
</style></head><body><h1>Formulaire POST</h1>
<form method="post" action="/formpost">
<input type="hidden" name="form" value="v2">
<p>Nom: <input type="text" name="nom"></p>
<p>Mot de passe: <input type="password" name="pwd"></p>
<p>Case: <input type="checkbox" name="agree" value="on"></p>
<p>Langue: <select name="lang"><option value="fr" selected>Francais</option><option value="en">Anglais</option></select></p>
<p>Commentaire: <textarea name="comment" rows="2" cols="24"></textarea></p>
<p><input type="submit" value="Envoyer POST"></p>
</form></body></html>"""

PAGE = ("<html><head><title>%s</title><style>body{margin:0;padding:10px;"
        "font-size:13px;background:#f8fafc;color:#0f172a}"
        "h1{font-size:18px;margin:0 0 6px}"
        "a{color:#0f6cbd}</style></head><body><h1>%s</h1>%s</body></html>")
NAVA = PAGE % ("Page A", "Page A",
               '<p><a href="/navB.html">Aller a B</a></p>'
               '<p><a href="/fichier.txt">Fichier texte</a></p>')
NAVB = PAGE % ("Page B", "Page B", '<p><a href="/navA.html">Retour a A</a></p>')
NAVC = PAGE % ("Page C", "Page C", '<p><a href="/navD.html">Aller a D</a></p>')
NAVD = PAGE % ("Page D", "Page D", '<p><a href="/navC.html">Retour a C</a></p>')
FICHIER = "windclone telechargement\n"

def lread(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""

def wait_log(log, mark, pat, timeout=60.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        data = lread(log)[mark:]
        m = rx.search(data)
        if m:
            return data, m
        time.sleep(0.25)
    raise SystemExit("edge-v2: serial missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))

def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgev2-")
    files = {"v2a.html": CSS, "import.css": IMPORT_CSS, "v2b.html": CSS_B,
             "formget.html": FORMGET, "formpost.html": FORMPOST,
             "navA.html": NAVA, "navB.html": NAVB, "navC.html": NAVC,
             "navD.html": NAVD, "fichier.txt": FICHIER}
    for name, data in files.items():
        with open(os.path.join(webdir, name), "w") as fh:
            fh.write(data)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgev2")
    log, monp, qmpp = ("/tmp/wc-edgev2.log", "/tmp/wc-edgev2-mon", "/tmp/wc-edgev2-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    base = "http://10.0.2.2:8080"
    OX, OY = 164, 106   # fenetre navigateur sans cadre (desktop.c: 150+14, 56+50)
    def click(cx, cy):
        mon.click(OX + cx, OY + cy)
    def move(cx, cy):
        mon.move_to(OX + cx, OY + cy)
    def click_when(mark, pat, xs=(45, 75, 105, 135), ys=range(100, 221, 15)):
        rx = re.compile(pat)
        for yy in ys:
            for xx in xs:
                click(xx, yy)
                time.sleep(0.3)
                if rx.search(lread(log)[mark:]):
                    return
        raise SystemExit("edge-v2: click target %r never hit (tail: %s)" %
                         (pat, lread(log)[-400:]))
    try:
        qd._wc_clean_desktop(mon, W, H)
        def goto(url, title, mark=None):
            if mark is None:
                mark = qd._log_size(log)
            mon.key("ctrl-l")
            time.sleep(0.3)
            mon.type_text(url + "\n")
            wait_log(log, mark, r"browser: title " + re.escape(title), 90)
            return mark
        # ---- 1. page CSS complete ----
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/v2a.html\n" % base)
        wait_log(log, mark, r"browser: title Page complete CSS", 90)
        data, m = wait_log(log, mark, r"browser: gfx modern ([^\n]+)", 40)
        line = m.group(1)
        def num(k):
            mm = re.search(r"\b%s=(\d+)" % k, line)
            return int(mm.group(1)) if mm else 0
        for k, lo in (("fixed", 1), ("sticky", 1), ("float", 1), ("clear", 1),
                      ("span", 1), ("minmax", 1), ("import", 1), ("media", 1)):
            if num(k) < lo:
                raise SystemExit("edge-v2: %s=%d expected >=%d in %r" %
                                 (k, num(k), lo, line))
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-css.png"))
        print("    ok: css fixed/sticky/float/clear/span/minmax/import/media -> %s" % line)

        # ---- 2. scrollbox, hover, focus ----
        mark = goto(base + "/v2b.html", "Page defilement et focus")
        time.sleep(0.8)
        # hoverbox (approx y ~ 205) : survol
        hm = None
        for yy in range(150, 275, 10):
            move(130, yy)
            time.sleep(0.35)
            mm = re.search(r"browser: gfx modern [^\n]*hover=([1-9]\d*)",
                           lread(log)[mark:])
            if mm:
                hm = mm
                break
        if not hm:
            raise SystemExit("edge-v2: :hover never matched (tail: %s)" %
                             lread(log)[-500:])
        print("    ok: :hover matched at content y=%d (hover=%s)" % (yy, hm.group(1)))
        # scrollbox : molette vers le bas
        move(140, 150)
        time.sleep(0.3)
        for _ in range(3):
            mon.wheel(1)
            time.sleep(0.25)
        data, m = wait_log(log, mark, r"browser: scrollbox (\d+) scroll=(\d+) max=(\d+)", 25)
        if int(m.group(2)) <= 0:
            for _ in range(3):
                mon.wheel(1)
                time.sleep(0.3)
            data, m = wait_log(log, mark, r"browser: scrollbox \d+ scroll=([1-9]\d*) max=\d+", 25)
        print("    ok: scrollbox %s scroll=%s max=%s" %
              (m.group(1), m.group(2), m.group(3)))
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-scroll.png"))
        # input : focus
        fm = None
        for yy in range(180, 226, 5):
            click(140, yy)
            time.sleep(0.35)
            fm = re.search(r"browser: gfx modern [^\n]*focus=([1-9]\d*)",
                           lread(log)[mark:])
            if fm:
                break
        if not fm:
            raise SystemExit("edge-v2: :focus never matched (tail: %s)" %
                             lread(log)[-500:])
        mon.type_text("abc")
        time.sleep(0.3)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-focus.png"))
        print("    ok: :focus matched at content y=%d (focus=%s)" % (yy, fm.group(1)))

        # ---- 3. formulaire GET ----
        mark = goto(base + "/formget.html", "Formulaire GET")
        time.sleep(0.6)
        mon.key("tab"); time.sleep(0.3)
        mon.type_text("user test")
        mon.key("tab"); time.sleep(0.2)   # checkbox
        mon.key("spc"); time.sleep(0.3)
        mon.key("tab"); time.sleep(0.2)   # radio rouge
        mon.key("spc"); time.sleep(0.3)
        mon.key("tab"); time.sleep(0.2)   # radio bleu
        mon.key("tab"); time.sleep(0.2)   # select (fr)
        mon.key("tab"); time.sleep(0.2)   # textarea
        mon.type_text("a b&c=d")
        mon.key("tab"); time.sleep(0.2)   # submit
        mon.key("ret")
        wait_log(log, mark, r"browser: title Formulaire GET OK", 60)
        want = "/formget?src=menu&q=user+test&agree=on&color=red&lang=fr&note=a+b%26c%3Dd"
        wait_log(log, mark, re.escape("browser: form " + base + want), 15)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-formget.png"))
        print("    ok: GET soumis et encode -> %s" % want)

        # ---- 4. formulaire POST ----
        mark = goto(base + "/formpost.html", "Formulaire POST")
        time.sleep(0.6)
        mon.key("tab"); time.sleep(0.3)
        mon.type_text("jean dupont")
        mon.key("tab"); time.sleep(0.2)   # password
        mon.type_text("secret 1")
        mon.key("tab"); time.sleep(0.2)   # checkbox
        mon.key("spc"); time.sleep(0.3)
        mon.key("tab"); time.sleep(0.2)   # select fr -> en
        mon.key("spc"); time.sleep(0.3)   # ouvre la liste (0.1.858+)
        mon.key("down"); time.sleep(0.2)
        mon.key("ret"); time.sleep(0.3)   # choisit en
        mon.key("tab"); time.sleep(0.2)   # textarea
        mon.type_text("a b&c=d")
        mon.key("tab"); time.sleep(0.2)   # submit
        mon.key("ret")
        wait_log(log, mark, r"browser: title Formulaire POST OK", 60)
        wait_log(log, mark, re.escape("browser: form " + base + "/formpost"), 15)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-formpost.png"))
        print("    ok: POST soumis, corps accepte par le serveur")

        # ---- 5. navigation, favori, telechargement ----
        mark = goto(base + "/navA.html", "Page A")
        time.sleep(0.6)
        click_when(mark, r"browser: link click http://10\.0\.2\.2:8080/navB\.html")
        wait_log(log, mark, r"browser: title Page B", 60)
        time.sleep(0.4)
        click(14, 43)                    # retour
        wait_log(log, mark, r"browser: back ", 30)
        wait_log(log, mark, r"browser: title Page A", 30)
        time.sleep(0.4)
        click(40, 43)                    # avant
        wait_log(log, mark, r"browser: forward ", 30)
        wait_log(log, mark, r"browser: title Page B", 30)
        time.sleep(0.4)
        click(65, 43)                    # recharger
        wait_log(log, mark, r"browser: reload ", 30)
        time.sleep(0.5)
        mon.key("ctrl-d")                 # favori
        wait_log(log, mark, re.escape("browser: favorite " + base + "/navB.html"), 20)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-nav.png"))
        print("    ok: lien, retour, avant, recharger, favori")
        mark = qd._log_size(log)
        mon.key("ctrl-l"); time.sleep(0.3)
        mon.type_text(base + "/fichier.txt\n")
        wait_log(log, mark, r"browser: downloaded \d+ bytes to /Telechargements/fichier\.txt", 30)
        print("    ok: telechargement vers /Telechargements/fichier.txt")

        # ---- 6. deux onglets, historiques separes ----
        mark = goto(base + "/navC.html", "Page C")
        time.sleep(0.5)
        click_when(mark, r"browser: link click http://10\.0\.2\.2:8080/navD\.html")
        wait_log(log, mark, r"browser: title Page D", 60)
        time.sleep(0.5)
        mark = qd._log_size(log)
        mon.key("ctrl-t")
        wait_log(log, mark, r"browser: tab new ", 20)
        time.sleep(0.5)
        mark = qd._log_size(log)
        mon.key("ctrl-l"); time.sleep(0.3)
        mon.type_text(base + "/navC.html\n")
        wait_log(log, mark, r"browser: title Page C", 60)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-v2-tabs.png"))
        # onglet 1 : clic sur le premier onglet, son historique C -> D
        mark = qd._log_size(log)
        click(64, 14)
        wait_log(log, mark, r"browser: tab switch 1", 20)
        wait_log(log, mark, r"browser: title Page D", 20)
        time.sleep(0.4)
        click(14, 43)                    # retour onglet 1 -> Page C
        wait_log(log, mark, r"browser: back ", 20)
        wait_log(log, mark, r"browser: title Page C", 20)
        # onglet 2 : toujours Page C, pas Page D dans son historique
        mark = qd._log_size(log)
        click(180, 14)
        wait_log(log, mark, r"browser: tab switch 2", 20)
        wait_log(log, mark, r"browser: title Page C", 20)
        print("    ok: deux onglets, titres et historiques separes")
        print("EDGE V2 TEST OK")
    finally:
        qd._wc_close(proc, mon)
        try:
            web.terminate(); web.wait(timeout=5)
        except Exception:
            try: web.kill()
            except Exception: pass
        shutil.rmtree(webdir, ignore_errors=True)

if __name__ == "__main__":
    main()
