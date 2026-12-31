#!/usr/bin/env python3
"""Lot navigateur formulaires et CSS restant (0.1.817).

    python3 tools/tests/edge-forms.py [iso]

Page de demonstration locale servie par un petit serveur HTTP du test
(port 8086, journal /tmp/wc-edgeforms-http.log) :
  - formulaires : input text/password/email/number/search/checkbox/radio/
    submit/button, textarea, select avec liste deroulante, labels cliquables,
    curseur et selection (Ctrl+A, fleches, Maj+fleches, Retour arriere),
    Tab entre champs, GET et POST reels ;
  - onsubmit + preventDefault et document.title ;
  - CSS : position relative/absolute, overflow:scroll avec barre glissee a
    la souris, float/clear, text-align center/right, line-height, gras,
    souligne, letter-spacing, white-space nowrap/pre, listes ul/ol ;
  - lien <a href>, historique retour/avant/recharger, titre d'onglet.
Captures : captures/edge-forms-{top,caret,fields,js,css,bottom,hist}.png.
"""
import http.server
import importlib.util
import os
import re
import shutil
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PORT = 8086
HTTPLOG = "/tmp/wc-edgeforms-http.log"

PAGE = """<html><head><title>Formulaires et CSS WindClone</title><style>body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}h2{font-size:13px;margin:7px 0 3px;color:#0f6cbd}input[type=text],input[type=password],input[type=email],input[type=number],input[type=search],textarea,select{border:1px solid #94a3b8;background:#fff;padding:2px;font-size:12px}input[type=text],input[type=password],input[type=email],input[type=number],input[type=search]{width:96px;height:20px}textarea{width:230px;height:48px}select{width:110px;height:24px}.row{margin:3px 0}.rel{position:relative;width:260px;height:58px;background:#e0f2fe;margin:4px 0}.rel .abs{position:absolute;right:6px;bottom:4px;background:#f97316;color:#fff;padding:3px}.scrollbox{overflow:scroll;width:260px;height:62px;border:1px solid #475569;background:#fff;margin:4px 0}.scrollbox .in{height:200px;background:#fef3c7}.fbox{background:#e2e8f0;margin:4px 0;padding:2px;width:300px;height:30px}.fl{float:left;width:80px;height:24px;background:#22c55e;color:#fff;margin-right:4px}.fr{float:right;width:80px;height:24px;background:#3b82f6;color:#fff}.cl{clear:both}.after{background:#fde68a;margin-top:3px;width:300px}.center{text-align:center;background:#f1f5f9;width:300px}.right{text-align:right;background:#f1f5f9;width:300px}.lh{line-height:24px;background:#fef9c3;width:300px}.b{font-weight:bold}.u{text-decoration:underline}.ls{letter-spacing:3px}.nw{white-space:nowrap;width:90px;background:#fee2e2;overflow:hidden}.pre{white-space:pre;background:#dcfce7;width:240px;margin:4px 0}ul,ol{margin:3px 0;padding-left:22px}</style></head><body><h2>Formulaire (GET)</h2><form method="get" action="/result"><div class="row"><label for="nom">Nom :</label><input type="text" name="nom" id="nom"><label>Mot de passe <input type="password" name="pw" id="pw"></label></div><div class="row">Email <input type="email" name="email"><input type="number" name="age" min="1" max="99"><input type="search" name="q"></div><div class="row"><input type="checkbox" name="c" id="c1" value="oui"><label for="c1">Case a cocher</label><input type="radio" name="r" id="r1" checked><label for="r1">Radio A</label><input type="radio" name="r" id="r2" value="b"><label for="r2">Radio B</label></div><div class="row"><textarea name="note"></textarea><select name="choix"><option>Premier</option><option value="deux">Deuxieme</option><option>Troisieme</option></select><input type="submit" value="Envoyer"><input type="button" value="Bouton"></div></form><h2>POST et JavaScript</h2><form method="post" action="/post"><input type="text" name="msg" id="msg" value="ok"><input type="submit" value="Envoyer POST"></form><form method="get" action="/result" id="f3"><input type="text" name="js" value="valeur js"><input type="submit" value="Envoyer JS"></form><script>var f3=document.getElementById('f3');f3.onsubmit=function(e){e.preventDefault();document.title='Titre change par JS';return false;};</script><p id="jsmsg" class="msg">JS : rien</p><h2>CSS : position, overflow, float, texte, listes</h2><div class="rel">parent relative<div class="abs">absolute ancre</div></div><div class="scrollbox"><div class="in">contenu long<br>ligne 2<br>ligne 3<br>ligne 4<br>ligne 5<br>ligne 6<br>ligne 7<br>ligne 8</div></div><div class="fbox"><div class="fl">float gauche</div><div class="fr">float droite</div>texte flottant<div class="cl"></div></div><div class="after">apres clear</div><div class="center">texte centre</div><div class="right">texte a droite</div><div class="lh">ligne haute 1<br>ligne haute 2</div><p><span class="b">gras</span> <span class="u">souligne</span> <span class="ls">espace</span></p><p class="nw">texte long sans retour a la ligne</p><pre class="pre">pre   garde   espaces</pre><ul><li>puce un</li><li>puce deux</li></ul><ol><li>numero un</li><li>numero deux</li></ol><p><a href="/page2.html">Lien vers page 2</a></p></body></html>"""

PAGE2 = ("<html><head><title>Page 2 WindClone</title></head><body>"
         "<h1>Page 2</h1><p>Deuxieme page atteinte par le lien.</p>"
         "<p><a href='/demo.html'>Retour demo</a></p></body></html>")


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, body):
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        with open(HTTPLOG, "a") as fh:
            fh.write("GET " + self.path + "\n")
        if self.path.startswith("/page2"):
            self._send(PAGE2)
        elif self.path.startswith("/result"):
            q = self.path.split("?", 1)[1] if "?" in self.path else ""
            self._send("<html><head><title>Resultat</title></head><body>"
                       "<h1>Resultat GET</h1><p id='q'>" + q + "</p></body></html>")
        elif self.path.startswith("/post"):
            self._send("<html><head><title>Post recu</title></head><body>"
                       "<h1>POST recu</h1></body></html>")
        else:
            self._send(PAGE)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n).decode("latin1")
        with open(HTTPLOG, "a") as fh:
            fh.write("POST " + self.path + " " + body + "\n")
        self._send("<html><head><title>Post recu</title></head><body>"
                   "<h1>POST recu</h1><p id='b'>" + body + "</p></body></html>")


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def lread(path):
    try:
        return open(path, errors="replace").read()
    except OSError:
        return ""


def from_mark(path, mark):
    try:
        with open(path, "rb") as fh:
            fh.seek(mark)
            return fh.read().decode("utf-8", "replace")
    except OSError:
        return ""


def wait_log(log, mark, pat, timeout=30.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(from_mark(log, mark))
        if m:
            return m
        time.sleep(0.05)
    raise SystemExit("edge-forms: missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))


def shot(mon, name):
    path = os.path.join(ROOT, "captures", name)
    qd._shot_png(mon, path)
    return path


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    open(HTTPLOG, "w").close()
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgforms")
    log, monp, qmpp = ("/tmp/wc-edgeforms.log", "/tmp/wc-edgeforms-mon",
                       "/tmp/wc-edgeforms-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 164, 106
    base = "http://10.0.2.2:%d" % PORT
    # Fast clicks: one full anchored move, then relative moves from the last
    # known pointer position (each mon.click re-anchors from 0,0: ~2 s each).
    pos = [None, None]

    def click(cx, cy):
        x, y = OX + cx, OY + cy
        if pos[0] is None:
            mon.click(x, y)
        else:
            mon.move_rel(x - pos[0], y - pos[1])
            time.sleep(0.12)
            mon.qmp.button("left", True)
            time.sleep(0.1)
            mon.qmp.button("left", False)
        pos[0], pos[1] = x, y
        time.sleep(0.12)

    def click_until(mark, pat, xs, ys):
        rx = re.compile(pat)
        for yy in ys:
            for xx in xs:
                click(xx, yy)
                time.sleep(0.2)
                if rx.search(from_mark(log, mark)):
                    return xx, yy
        raise SystemExit("edge-forms: click target %r never hit (tail: %s)" %
                         (pat, lread(log)[-400:]))

    def goto(url, title, mark=None):
        if mark is None:
            mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(url + "\n")
        wait_log(log, mark, r"browser: title " + re.escape(title), 60)
        return mark

    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/demo.html\n" % base)
        wait_log(log, mark, r"browser: title Formulaires et CSS WindClone", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(1.0)
        shot(mon, "edge-forms-top.png")
        if os.environ.get("WC_FORMS_SHOT_ONLY"):
            print("SHOT ONLY")
            return
        line = re.search(r"browser: gfx modern ([^\n]+)", from_mark(log, mark)).group(1)
        for k, lo in (("abs", 1), ("rel", 1), ("float", 2), ("clear", 1),
                      ("scroll", 1), ("text", 2)):
            mm = re.search(r"\b%s=(\d+)" % k, line)
            v = int(mm.group(1)) if mm else 0
            if v < lo:
                raise SystemExit("edge-forms: %s=%d expected >=%d in %r" % (k, v, lo, line))

        # ---- 1. label click, caret, selection, backspace ----
        mark = qd._log_size(log)
        click(60, 133)                       # label "Nom :"
        wait_log(log, mark, r"browser: label click field=nom", 10)
        mon.type_text("abcd")
        time.sleep(0.25)
        mon.key("left"); time.sleep(0.12)
        mon.key("left"); time.sleep(0.12)
        mon.qmp.key_event("shift", True)
        time.sleep(0.12)
        mon.key("left"); time.sleep(0.12)
        mon.key("left"); time.sleep(0.12)
        mon.qmp.key_event("shift", False)
        time.sleep(0.12)
        mon.type_text("X"); time.sleep(0.2)
        mon.key("end"); time.sleep(0.12)
        mon.type_text("!"); time.sleep(0.15)
        mon.key("backspace"); time.sleep(0.2)
        shot(mon, "edge-forms-caret.png")
        print("    ok: label nom, saisie, fleches, Maj+fleches, Fin, Retour arriere")

        # ---- 2. label enveloppant, Ctrl+A, Tab entre champs ----
        mark = qd._log_size(log)
        click(230, 133)                      # label "Mot de passe"
        wait_log(log, mark, r"browser: label click field=pw", 10)
        mon.type_text("xy"); time.sleep(0.2)
        mon.key("ctrl-a"); time.sleep(0.2)
        mon.type_text("z"); time.sleep(0.2)
        mark = qd._log_size(log)
        mon.key("tab"); time.sleep(0.25)
        wait_log(log, mark, r"browser: tab field=email", 10)
        mon.type_text("a@b.fr"); time.sleep(0.15)
        mon.key("tab"); time.sleep(0.25)
        wait_log(log, mark, r"browser: tab field=age", 10)
        mon.type_text("42"); time.sleep(0.15)
        mon.key("tab"); time.sleep(0.25)
        wait_log(log, mark, r"browser: tab field=q", 10)
        mon.type_text("q"); time.sleep(0.2)
        print("    ok: Tab email -> age -> q, saisie email/nombre/recherche")

        # ---- 3. case a cocher et radio par leur label ----
        mark = qd._log_size(log)
        click(80, 200)                       # label "Case a cocher"
        wait_log(log, mark, r"browser: label click field=c", 10)
        mark = qd._log_size(log)
        click(238, 200)                      # label "Radio B"
        wait_log(log, mark, r"browser: label click field=r", 10)
        time.sleep(0.2)

        # ---- 4. textarea ----
        click(100, 226)
        time.sleep(0.25)
        mon.type_text("un"); time.sleep(0.15)
        mon.key("ret"); time.sleep(0.15)
        mon.type_text("deux"); time.sleep(0.15)
        mon.key("backspace"); time.sleep(0.15)
        mon.type_text("x"); time.sleep(0.2)

        # ---- 5. select : liste deroulante reelle ----
        mark = qd._log_size(log)
        click(330, 232)
        wait_log(log, mark, r"browser: select open name=choix", 10)
        time.sleep(0.25)
        mark = qd._log_size(log)
        click(330, 276)                      # deuxieme option "Deuxieme"
        wait_log(log, mark, r"browser: select pick name=choix value=deux", 10)
        time.sleep(0.25)
        shot(mon, "edge-forms-fields.png")
        print("    ok: case, radio, textarea, liste deroulante choix=deux")

        # ---- 6. envoi GET ----
        mark = qd._log_size(log)
        click(430, 232)                      # bouton Envoyer
        wait_log(log, mark, r"browser: form valid", 15)
        wait_log(log, mark, re.escape(
            "browser: form " + base +
            "/result?nom=Xcd&pw=z&email=a%40b.fr&age=42&q=q&c=oui&r=b"
            "&note=un%0Adeux&choix=deux"), 15)
        wait_log(log, mark, r"browser: title Resultat", 20)
        time.sleep(0.5)
        h = lread(HTTPLOG)
        want_get = ("GET /result?nom=Xcd&pw=z&email=a%40b.fr&age=42"
                    "&q=q&c=oui&r=b&note=un%0Adeux&choix=deux")
        if want_get not in h:
            raise SystemExit("edge-forms: GET serveur inattendu: %r" % h[-400:])
        print("    ok: GET soumis, chaine de requete complete recue par le serveur")

        # ---- 7. envoi POST ----
        mark = qd._log_size(log)
        click(14, 43)                        # precedent: retour au formulaire
        wait_log(log, mark, r"browser: back ", 15)
        wait_log(log, mark, r"browser: title Formulaires et CSS WindClone", 20)
        time.sleep(0.2)
        click(90, 308)                       # champ msg
        time.sleep(0.25)
        mon.key("ctrl-a"); time.sleep(0.15)
        mon.type_text("p"); time.sleep(0.2)
        mark = qd._log_size(log)
        click(195, 305)                      # bouton Envoyer POST
        wait_log(log, mark, r"browser: form .*/post", 15)
        wait_log(log, mark, r"browser: title Post recu", 20)
        time.sleep(0.25)
        if "POST /post msg=p" not in lread(HTTPLOG):
            raise SystemExit("edge-forms: POST serveur inattendu: %r" % lread(HTTPLOG)[-300:])
        print("    ok: POST envoye, corps msg=p recu")

        # ---- 8. onsubmit + preventDefault + document.title ----
        mark = qd._log_size(log)
        click(14, 43)                        # precedent: retour au formulaire
        wait_log(log, mark, r"browser: back ", 15)
        wait_log(log, mark, r"browser: title Formulaires et CSS WindClone", 20)
        time.sleep(0.2)
        mark = qd._log_size(log)
        click(190, 335)                      # bouton Envoyer JS
        wait_log(log, mark, r"browser: form submit prevented", 15)
        wait_log(log, mark, r"browser: title Titre change par JS", 20)
        time.sleep(0.6)
        if "/result?js=" in lread(HTTPLOG):
            raise SystemExit("edge-forms: le formulaire JS a ete envoye malgre preventDefault")
        shot(mon, "edge-forms-js.png")
        print("    ok: onsubmit + preventDefault bloque l'envoi, document.title change l'onglet")

        # ---- 9. CSS : relative/absolute, float/clear, texte, listes, scroll ----
        mon.key("home")
        time.sleep(0.25)
        mon.move_to(OX + 300, OY + 200)
        pos[0], pos[1] = OX + 300, OY + 200
        time.sleep(0.2)
        for _ in range(5):
            mon.wheel(1)
            time.sleep(0.08)
        time.sleep(0.4)
        shot(mon, "edge-forms-css.png")
        # glisser le pouce de la barre du cadre overflow:scroll
        mark = qd._log_size(log)
        mon.drag(OX + 305, OY + 160, 0, 24)
        pos[0], pos[1] = OX + 305, OY + 184
        wait_log(log, mark, r"browser: scrollbox 1 scroll=[1-9]\d* max=\d+ drag", 15)
        time.sleep(0.3)
        print("    ok: barre overflow:scroll glissee")

        # ---- 10. lien, historique retour/avant/recharger ----
        mon.move_to(OX + 450, OY + 200)
        pos[0], pos[1] = OX + 450, OY + 200
        time.sleep(0.15)
        for _ in range(10):
            mon.wheel(1)
            time.sleep(0.05)
        time.sleep(0.3)
        shot(mon, "edge-forms-bottom.png")
        mark = qd._log_size(log)
        click_until(mark, r"browser: link click .*/page2\.html",
                    [95], range(326, 362, 6))
        wait_log(log, mark, r"browser: title Page 2 WindClone", 20)
        time.sleep(0.5)
        shot(mon, "edge-forms-hist.png")
        mark = qd._log_size(log)
        click(14, 43)                        # precedent
        wait_log(log, mark, r"browser: back ", 15)
        wait_log(log, mark, r"browser: title Formulaires et CSS WindClone", 20)
        click(40, 43)                        # suivant
        wait_log(log, mark, r"browser: forward ", 15)
        wait_log(log, mark, r"browser: title Page 2 WindClone", 20)
        click(65, 43)                        # recharger
        wait_log(log, mark, r"browser: reload ", 15)
        wait_log(log, mark, r"browser: title Page 2 WindClone", 20)
        print("    ok: lien <a href>, precedent, suivant, recharger")
        print("EDGE FORMS TEST OK")
    finally:
        qd._wc_close(proc, mon)
        srv.shutdown()
        srv.server_close()
        try:
            os.remove(HTTPLOG)
        except OSError:
            pass


if __name__ == "__main__":
    main()
