#!/usr/bin/env python3
"""Lot navigateur 0.1.911 : historique, plein ecran, impression, onglets fond.

    python3 tools/tests/edge-history-fullscreen-print.py [iso]

Scenario QEMU sur un seul disque (deux demarrages) :
  1. serveur local : p1 -> p2 -> p3 (p3 longue pour plusieurs pages A4) ;
  2. Ctrl+clic sur le lien de p1 : onglet 2 en arriere-plan, p1 reste actif ;
     clic milieu sur le lien de p2 : onglet 3 en arriere-plan, p2 reste actif ;
  3. Ctrl+P sur p3 : apercu A4 avec nombre de pages, bouton qui ecrit
     /Documents/impression-pagetrois.pdf (en-tete %PDF, pages et octets) ;
  4. F11 : captures avant / actif / apres, puis Echap verifie la sortie ;
  5. Ctrl+H : historique des 3 pages avec dates, filtre "Deux", suppression
     d'une entree, puis redemarrage : historique recharge avec 2 entrees.
Captures : captures/edge-history-fullscreen-*.png ; journaux
/tmp/wc-edge-history-fullscreen-boot{1,2}.log.
"""
import http.server
import importlib.util
import os
import re
import shutil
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

PORT = 8092
HTTPLOG = "/tmp/wc-edge-history-fullscreen-http.log"


def link_page(title, target, label):
    return (
        '<html><head><title>%s</title><style>'
        'body{margin:0;padding:0}p{margin:0;padding:0;font-size:24px}'
        'a{color:#0645ad}</style></head><body>'
        '<p><a href="%s">%s</a></p>'
        '<p>Contenu de %s.</p></body></html>'
        % (title, target, label, title))


def long_page():
    body = []
    for i in range(1, 61):
        body.append(
            "<p>Paragraphe %d de la page longue du test WindClone. "
            "Cette phrase assez longue sert a remplir plusieurs feuilles A4 "
            "lisibles dans l'apercu d'impression et dans le fichier PDF.</p>"
            % i)
    return (
        '<html><head><title>Page Trois</title><style>'
        'body{margin:0;padding:8px;background:#ffffff;color:#111827}'
        'h1{font-size:22px;color:#0f172a}p{font-size:14px;margin:6px 0}'
        '</style></head><body><h1>Page Trois longue</h1>'
        + "".join(body) +
        '</body></html>')


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _html(self, body):
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        with open(HTTPLOG, "a") as fh:
            fh.write("GET " + self.path + "\n")
        base = "http://10.0.2.2:%d" % PORT
        if self.path.startswith("/p2.html"):
            self._html(link_page("Page Deux", base + "/p3.html", "Lien vers page trois"))
        elif self.path.startswith("/p3.html"):
            self._html(long_page())
        else:
            self._html(link_page("Page Un", base + "/p2.html", "Lien vers page deux"))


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


def wait_log(log, mark, pat, timeout=60.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(from_mark(log, mark))
        if m:
            return m
        time.sleep(0.05)
    raise SystemExit("edge-history-fullscreen: missing %r (tail: %s)" %
                     (pat, lread(log)[-1000:]))


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    open(HTTPLOG, "w").close()
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    shots = os.path.join(ROOT, "captures")
    os.makedirs(shots, exist_ok=True)
    disk = qd._fresh_disk("edgehfp")
    base = "http://10.0.2.2:%d" % PORT
    log1 = "/tmp/wc-edge-history-fullscreen-boot1.log"
    log2 = "/tmp/wc-edge-history-fullscreen-boot2.log"
    proc = None
    OX, OY = 164, 106
    try:
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log1, "/tmp/wc-edge-history-fullscreen-mon1",
            "/tmp/wc-edge-history-fullscreen-qmp1")
        qd._wc_clean_desktop(mon, W, H)

        # 1. p1.html avec un lien vers p2.html.
        mark = qd._log_size(log1)
        qd._ui_term_type(mon, W, H, "browser %s/p1.html\n" % base)
        wait_log(log1, mark, r"browser: title Page Un", 90)
        wait_log(log1, mark, r"browser: status url=" +
                 re.escape(base + "/p1.html") + r" code=200", 30)
        wait_log(log1, mark, r"browser: gfx modern", 60)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-1-page-un.png"))

        # 2. Ctrl+clic sur le lien de p1 -> onglet en arriere-plan.
        mark = qd._log_size(log1)
        mon.qmp.key_event("ctrl", True)
        time.sleep(0.15)
        mon.click(OX + 50, OY + 90)
        time.sleep(0.15)
        mon.qmp.key_event("ctrl", False)
        wait_log(log1, mark, r"browser: link ctrl " + re.escape(base + "/p2.html"), 20)
        wait_log(log1, mark, r"browser: tab background 2/2", 20)
        wait_log(log1, mark, r"browser: tab loaded 2/2 Page Deux", 30)
        wait_log(log1, mark, r"browser: tab restore " + re.escape(base + "/p1.html"), 20)
        time.sleep(0.4)
        txt = from_mark(log1, mark)
        if "browser: tab switch" in txt:
            raise SystemExit("edge-history-fullscreen: Ctrl+clic a change d'onglet")
        titles = [ln for ln in txt.splitlines() if ln.startswith("browser: title ")]
        if not titles or not titles[-1].strip().endswith("Page Un"):
            raise SystemExit("edge-history-fullscreen: page active perdue apres Ctrl+clic")
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-2-ctrl-clic-fond.png"))
        print("    ok: Ctrl+clic -> onglet 2 en arriere-plan, Page Un reste actif")

        # Onglet 2 puis clic milieu sur son lien -> onglet 3 en arriere-plan.
        mark = qd._log_size(log1)
        mon.key("ctrl-tab")
        wait_log(log1, mark, r"browser: tab switch 2/2", 20)
        wait_log(log1, mark, r"browser: title Page Deux", 40)
        time.sleep(0.4)
        mark = qd._log_size(log1)
        mon.move_to(OX + 50, OY + 90)
        time.sleep(0.25)
        mon.qmp.button("middle", True)
        time.sleep(0.12)
        mon.qmp.button("middle", False)
        wait_log(log1, mark, r"browser: link middle " + re.escape(base + "/p3.html"), 20)
        wait_log(log1, mark, r"browser: tab background 3/3", 20)
        wait_log(log1, mark, r"browser: tab loaded 3/3 Page Trois", 30)
        wait_log(log1, mark, r"browser: tab restore " + re.escape(base + "/p2.html"), 20)
        time.sleep(0.4)
        txt = from_mark(log1, mark)
        if "browser: tab switch" in txt:
            raise SystemExit("edge-history-fullscreen: clic milieu a change d'onglet")
        titles = [ln for ln in txt.splitlines() if ln.startswith("browser: title ")]
        if not titles or not titles[-1].strip().endswith("Page Deux"):
            raise SystemExit("edge-history-fullscreen: page active perdue apres clic milieu")
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-3-clic-milieu-fond.png"))
        print("    ok: clic milieu -> onglet 3 en arriere-plan, Page Deux reste actif")

        # Onglet 3 (page longue) pour l'impression et le plein ecran.
        mark = qd._log_size(log1)
        mon.key("ctrl-tab")
        wait_log(log1, mark, r"browser: tab switch 3/3", 20)
        wait_log(log1, mark, r"browser: title Page Trois", 40)
        time.sleep(0.7)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-4-page-trois.png"))

        # 3. Ctrl+P : apercu A4, nombre de pages, bouton Enregistrer.
        mark = qd._log_size(log1)
        mon.key("ctrl-p")
        m = wait_log(log1, mark, r"browser: print preview open pages=(\d+)", 30)
        pages = int(m.group(1))
        if pages < 2:
            raise SystemExit("edge-history-fullscreen: apercu pages=%d < 2" % pages)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-5-impression-apercu.png"))
        # Page suivante du apercu.
        mon.click(OX + 472, OY + 348)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-6-impression-page2.png"))
        # Bouton Enregistrer dans /Documents.
        mark = qd._log_size(log1)
        mon.click(OX + 306, OY + 348)
        m = wait_log(log1, mark,
                     r"browser: print saved /Documents/impression-pagetrois\.pdf "
                     r"pages=(\d+) bytes=(\d+)", 30)
        spages, sbytes = int(m.group(1)), int(m.group(2))
        if spages != pages or sbytes < 800:
            raise SystemExit("edge-history-fullscreen: PDF pages=%d/%d bytes=%d" %
                             (spages, pages, sbytes))
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-7-impression-enregistre.png"))
        mark = qd._log_size(log1)
        mon.key("esc")
        wait_log(log1, mark, r"browser: print close", 20)
        print("    ok: Ctrl+P -> apercu %d pages A4, /Documents/impression-pagetrois.pdf "
              "(%d octets)" % (pages, sbytes))

        # 4. F11 plein ecran : avant / actif / apres, puis Echap.
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-8-plein-ecran-avant.png"))
        mark = qd._log_size(log1)
        mon.key("f11")
        wait_log(log1, mark, r"browser: fullscreen on", 20)
        wait_log(log1, mark, r"wm: window fullscreen on", 20)
        time.sleep(0.9)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-9-plein-ecran-actif.png"))
        mark = qd._log_size(log1)
        mon.key("f11")
        wait_log(log1, mark, r"browser: fullscreen off", 20)
        wait_log(log1, mark, r"wm: window fullscreen off", 20)
        time.sleep(0.9)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-10-plein-ecran-apres.png"))
        # Echap sort aussi du plein ecran.
        mark = qd._log_size(log1)
        mon.key("f11")
        wait_log(log1, mark, r"browser: fullscreen on", 20)
        wait_log(log1, mark, r"wm: window fullscreen on", 20)
        time.sleep(0.5)
        mark = qd._log_size(log1)
        mon.key("esc")
        wait_log(log1, mark, r"browser: fullscreen off", 20)
        wait_log(log1, mark, r"wm: window fullscreen off", 20)
        time.sleep(0.5)
        print("    ok: F11 x2 + Echap -> plein ecran active puis chrome restaure")

        # 5. Ctrl+H : historique des 3 pages avec titre, URL, date.
        mark = qd._log_size(log1)
        mon.key("ctrl-h")
        wait_log(log1, mark, r"browser: shortcut ctrl\+h", 20)
        wait_log(log1, mark, r"browser: history page 3", 30)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-11-historique-3-pages.png"))

        # Filtre "Deux" dans le champ de recherche.
        mark = qd._log_size(log1)
        mon.click(OX + 100, OY + 145)
        time.sleep(0.3)
        mon.type_text("Deux\n")
        wait_log(log1, mark, r"browser: history search Deux shown=1", 30)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-12-historique-filtre.png"))
        print("    ok: Ctrl+H -> 3 entrees datees, filtre 'Deux' -> 1 resultat")

        # Retour liste complete puis suppression de l'entree Page Deux.
        mark = qd._log_size(log1)
        mon.key("ctrl-h")
        wait_log(log1, mark, r"browser: history page 3", 20)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-13-historique-liste.png"))
        # Lien Supprimer de la deuxieme entree (Page Deux), capture 13.
        mark = qd._log_size(log1)
        mon.click(OX + 430, OY + 255)
        wait_log(log1, mark, r"browser: history delete 2 entries=2", 30)
        wait_log(log1, mark, r"browser: history page 2", 20)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-14-historique-2-entrees.png"))
        qd._settings_quit(proc, mon)
        proc = None
        time.sleep(0.8)

        # 6. Redemarrage : historique recharge avec 2 entrees (Page Deux supprimee).
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log2, "/tmp/wc-edge-history-fullscreen-mon2",
            "/tmp/wc-edge-history-fullscreen-qmp2")
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log2)
        qd._ui_run_open(mon, log2, "browser",
                        r"wm: program window opened 'browser'", 40)
        time.sleep(0.8)
        mark = qd._log_size(log2)
        mon.key("ctrl-h")
        wait_log(log2, mark, r"browser: history page 2", 40)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-history-fullscreen-15-historique-recharge.png"))
        print("    ok: redemarrage -> historique 2 entrees, Page Deux supprimee")
        qd._settings_quit(proc, mon)
        proc = None
        shutil.copyfile(HTTPLOG, "/tmp/wc-edge-history-fullscreen-http-final.log") \
            if os.path.exists(HTTPLOG) else None
        print("EDGE HISTORY FULLSCREEN PRINT TEST OK")
    finally:
        try:
            qd._wc_close(proc, mon)
        except Exception:
            pass
        srv.shutdown()
        srv.server_close()
        try:
            os.remove(HTTPLOG)
        except OSError:
            pass


if __name__ == "__main__":
    main()
