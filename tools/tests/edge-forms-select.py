#!/usr/bin/env python3
"""Suite du lot navigateur : listes deroulantes reelles (0.1.857).

    python3 tools/tests/edge-forms-select.py [iso]

Page de demonstration locale servie par un petit serveur HTTP du test
(port 8087, journal /tmp/wc-edgeforms-select-http.log) :
  - <label for> ouvre la liste deroulante du <select> designe ;
  - <select> de 16 options (au-dela de l'ancienne limite de 8) : la liste
    affiche 10 lignes et defile a la molette (browser: select scroll) ;
  - clic dans la liste defilee : choix de l'option 12 (browser: select pick) ;
  - Tab jusqu'au bouton, Entree soumet le formulaire GET avec long=v12 ;
  - fleches haut/bas dans la liste ouverte, Entree choisit, Echap ferme ;
  - option marquee selected par defaut.
Captures : captures/edge-forms-select-{top,open}.png.
"""
import http.server
import importlib.util
import os
import re
import socketserver
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PORT = 8087
HTTPLOG = "/tmp/wc-edgeforms-select-http.log"

OPTS = "".join('<option value="v%d">Option %d</option>' % (i, i)
               for i in range(1, 17))
PAGE = (
    '<html><head><title>Listes deroulantes WindClone</title><style>'
    'body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}'
    'h2{font-size:13px;margin:7px 0 3px;color:#0f6cbd}'
    'select{width:150px;height:24px;border:1px solid #94a3b8;background:#fff;'
    'font-size:12px}.row{margin:5px 0}</style></head><body>'
    '<h2>Liste longue</h2>'
    '<form method="get" action="/result"><div class="row">'
    '<label for="long">Choix long :</label>'
    '<select name="long" id="long">' + OPTS + '</select></div>'
    '<div class="row"><input type="submit" value="Valider"></div></form>'
    '<form method="get" action="/result"><div class="row">'
    '<label for="petit">Petit :</label>'
    '<select name="petit" id="petit"><option value="a">A</option>'
    '<option value="b">B</option><option value="c" selected>C</option></select>'
    '</div></form></body></html>')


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
        if self.path.startswith("/result"):
            q = self.path.split("?", 1)[1] if "?" in self.path else ""
            self._send("<html><head><title>Resultat</title></head><body>"
                       "<h1>Resultat GET</h1><p id='q'>" + q + "</p></body></html>")
        else:
            self._send(PAGE)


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
    raise SystemExit("edge-forms-select: missing %r (tail: %s)" %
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
    disk = qd._fresh_disk("edgsel")
    log, monp, qmpp = ("/tmp/wc-edgeforms-select.log", "/tmp/wc-edgeforms-select-mon",
                       "/tmp/wc-edgeforms-select-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 164, 106
    base = "http://10.0.2.2:%d" % PORT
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

    # Window coordinates measured on captures/edge-forms-select-top.png.
    LBL_LONG = (70, 135)     # label "Choix long :"
    LBL_PETIT = (60, 215)    # label "Petit :"

    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/select.html\n" % base)
        wait_log(log, mark, r"browser: title Listes deroulantes WindClone", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(1.0)
        shot(mon, "edge-forms-select-top.png")
        if os.environ.get("WC_FORMS_SHOT_ONLY"):
            print("SHOT ONLY")
            return

        # ---- 1. label -> ouvre la liste, molette -> liste defilee ----
        mark = qd._log_size(log)
        click(*LBL_LONG)
        wait_log(log, mark, r"browser: label click field=long", 10)
        m = wait_log(log, mark,
                     r"browser: select open name=long x=(\d+) y=(\d+) w=(\d+) "
                     r"rows=(\d+) top=(\d+) cur=(\d+)", 10)
        px, py, pw, rows, top, cur = (int(v) for v in m.groups())
        if rows != 10 or top != 0 or cur != 0:
            raise SystemExit("edge-forms-select: ouvert inattendu rows=%d top=%d cur=%d" %
                             (rows, top, cur))
        mon.move_to(OX + px + pw // 2, OY + py + 40)
        pos[0], pos[1] = OX + px + pw // 2, OY + py + 40
        time.sleep(0.15)
        for _ in range(2):
            mon.wheel(1)
            time.sleep(0.12)
        wait_log(log, mark, r"browser: select scroll name=long top=2 vis=10", 10)
        time.sleep(0.3)
        shot(mon, "edge-forms-select-open.png")
        print("    ok: label ouvre la liste, molette defile top=2")

        # ---- 2. clic sur la 10e ligne visible = option 12 (v12) ----
        mark = qd._log_size(log)
        ry = py + 2 + 9 * 18 + 9
        click(px + 20, ry)
        wait_log(log, mark, r"browser: select pick name=long value=v12", 10)
        time.sleep(0.25)
        print("    ok: option 12 choisie a la souris (au-dela de 8 options)")

        # ---- 3. Tab jusqu'au bouton, Entree soumet GET long=v12 ----
        mark = qd._log_size(log)
        mon.key("tab")
        time.sleep(0.25)
        wait_log(log, mark, r"browser: tab field=", 10)
        mon.key("ret")
        time.sleep(0.2)
        wait_log(log, mark, r"browser: form " + re.escape(base + "/result?long=v12"), 15)
        wait_log(log, mark, r"browser: title Resultat", 20)
        if "GET /result?long=v12" not in lread(HTTPLOG):
            raise SystemExit("edge-forms-select: GET inattendu: %r" % lread(HTTPLOG)[-300:])
        print("    ok: GET soumis avec long=v12 recu par le serveur")

        # ---- 4. retour, souris sur le select, fleches et Entree ----
        mark = qd._log_size(log)
        click(14, 43)
        wait_log(log, mark, r"browser: back ", 15)
        wait_log(log, mark, r"browser: title Listes deroulantes WindClone", 20)
        time.sleep(0.2)
        mark = qd._log_size(log)
        click(px + 20, py - 26 + 12)
        m = wait_log(log, mark,
                     r"browser: select open name=long x=(\d+) y=(\d+) w=(\d+) "
                     r"rows=(\d+) top=(\d+) cur=(\d+)", 10)
        px, py, pw, rows, top, cur = (int(v) for v in m.groups())
        time.sleep(0.15)
        want1 = (cur + 1) % 16 + 1
        want2 = (cur + 2) % 16 + 1
        mark = qd._log_size(log)
        mon.key("down")
        time.sleep(0.2)
        wait_log(log, mark, r"browser: select move name=long value=v%d\b" % want1, 10)
        mon.key("down")
        time.sleep(0.2)
        wait_log(log, mark, r"browser: select move name=long value=v%d\b" % want2, 10)
        mon.key("ret")
        time.sleep(0.2)
        wait_log(log, mark, r"browser: select pick name=long value=v%d\b" % want2, 10)
        print("    ok: fleches dans la liste ouverte, Entree choisit")

        # ---- 5. Echap ferme la liste sans choisir ----
        mark = qd._log_size(log)
        pick_n = len(re.findall(r"browser: select pick ", from_mark(log, mark)))
        mon.key("ret")
        time.sleep(0.25)
        wait_log(log, mark, r"browser: select open name=long ", 10)
        time.sleep(0.15)
        mon.key("esc")
        time.sleep(0.4)
        wait_log(log, mark, r"browser: select close name=long", 10)
        if len(re.findall(r"browser: select pick ", from_mark(log, mark))) != pick_n:
            raise SystemExit("edge-forms-select: Echap a quand meme choisi")
        print("    ok: Echap ferme la liste sans choisir")

        # ---- 6. label du petit select, option selected, clic option A ----
        mark = qd._log_size(log)
        click(*LBL_PETIT)
        wait_log(log, mark, r"browser: label click field=petit", 10)
        m = wait_log(log, mark,
                     r"browser: select open name=petit x=(\d+) y=(\d+) w=(\d+) "
                     r"rows=(\d+) top=(\d+) cur=(\d+)", 10)
        qx, qy, qw, qrows, qtop, qcur = (int(v) for v in m.groups())
        if qrows != 3 or qcur != 2:
            raise SystemExit("edge-forms-select: petit rows=%d cur=%d" % (qrows, qcur))
        time.sleep(0.2)
        click(qx + 20, qy + 2 + 9)
        wait_log(log, mark, r"browser: select pick name=petit value=a", 10)
        time.sleep(0.2)
        print("    ok: option selected=C au depart, clic sur A")
        print("EDGE FORMS SELECT TEST OK")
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
