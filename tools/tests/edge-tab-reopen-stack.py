#!/usr/bin/env python3
"""Lot reduit 0.1.921 : Ctrl+Shift+T rouvre jusqu'a 8 onglets fermes (LIFO).

    python3 tools/tests/edge-tab-reopen-stack.py [iso]

Une session QEMU : ouvre 3 pages (onglet 1 avec 2 pages d'historique), ferme
les 3 onglets avec Ctrl+W, les rouvre un par un avec Ctrl+Shift+T et verifie
les adresses, les titres et l'ordre inverse ; l'historique du premier onglet
rouvert est conserve (retour p1b -> p1a). Un Ctrl+Shift+T de plus affiche un
message court et le navigateur reste utilisable.
Captures : captures/edge-tab-reopen-stack-*.png.
Journal : /tmp/wc-edge-tab-reopen-stack.log.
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

PORT = 8094
PAGES = {
    "/p1a.html": ("Page Un A", "Page Un A", "Premiere page de l'historique."),
    "/p1b.html": ("Page Un B", "Page Un B", "Deuxieme page de l'historique."),
    "/p2.html": ("Page Deux", "Page Deux", "Onglet deux."),
    "/p3.html": ("Page Trois", "Page Trois", "Onglet trois."),
}


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path.split("?")[0]
        title, h1, p = PAGES.get(
            path, ("Inconnu", "Inconnu", "Page de test."))
        body = ("<html><head><title>%s</title></head><body>"
                "<h1>%s</h1><p>%s</p></body></html>" % (title, h1, p))
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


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
    raise SystemExit("edge-tab-reopen-stack: missing %r (tail: %s)" %
                     (pat, lread(log)[-900:]))


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    shots = os.path.join(ROOT, "captures")
    os.makedirs(shots, exist_ok=True)
    disk = qd._fresh_disk("edgetrs")
    log = "/tmp/wc-edge-tab-reopen-stack.log"
    proc, mon, W, H = qd._wc_boot(
        iso, disk, log, "/tmp/wc-edge-tab-reopen-stack-mon",
        "/tmp/wc-edge-tab-reopen-stack-qmp")
    OX, OY = 164, 106
    base = "http://10.0.2.2:%d" % PORT
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/p1a.html\n" % base)
        wait_log(log, mark, r"browser: title Page Un A", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(0.6)

        # Onglet 1 : p1a -> p1b (historique 2 pages).
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.25)
        mon.type_text(base + "/p1b.html\n")
        wait_log(log, mark, r"browser: title Page Un B", 40)

        # Onglets 2 et 3.
        for name, title in (("p2", "Page Deux"), ("p3", "Page Trois")):
            mark = qd._log_size(log)
            mon.key("ctrl-t")
            wait_log(log, mark, r"browser: tab new \d+/", 15)
            wait_log(log, mark, r"browser: home about:home", 15)
            mark = qd._log_size(log)
            mon.key("ctrl-l")
            time.sleep(0.25)
            mon.type_text(base + "/%s.html\n" % name)
            wait_log(log, mark, r"browser: title " + title, 40)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots, "edge-tab-reopen-stack-1-trois-onglets.png"))

        # Fermer les 3 onglets : p3, puis p2, puis p1b (dernier onglet -> accueil).
        mark = qd._log_size(log)
        mon.key("ctrl-w")
        wait_log(log, mark, r"browser: tab close onglets 2", 15)
        wait_log(log, mark, r"browser: title Page Deux", 20)
        mark = qd._log_size(log)
        mon.key("ctrl-w")
        wait_log(log, mark, r"browser: tab close onglets 1", 15)
        wait_log(log, mark, r"browser: title Page Un B", 20)
        mark = qd._log_size(log)
        mon.key("ctrl-w")
        wait_log(log, mark, r"browser: tab close onglets 1", 15)
        wait_log(log, mark, r"browser: home about:home", 20)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "edge-tab-reopen-stack-2-tout-ferme.png"))

        # Reouvrir 1 : p1b avec son historique 2/2, retour p1a.
        mark = qd._log_size(log)
        mon.key("ctrl-shift-t")
        wait_log(log, mark, r"browser: tab reopen " + re.escape(base + "/p1b.html"), 20)
        wait_log(log, mark, r"browser: tab reopen history=2/2", 20)
        wait_log(log, mark, r"browser: title Page Un B", 20)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "edge-tab-reopen-stack-3-reopen-p1b.png"))
        mark = qd._log_size(log)
        mon.click(OX + 14, OY + 43)
        wait_log(log, mark, r"browser: back " + re.escape(base + "/p1a.html"), 30)
        wait_log(log, mark, r"browser: title Page Un A", 30)
        print("    ok: 1er Ctrl+Shift+T -> p1b (historique 2/2), retour p1a OK")

        # Reouvrir 2 : p2.
        mark = qd._log_size(log)
        mon.key("ctrl-shift-t")
        wait_log(log, mark, r"browser: tab reopen " + re.escape(base + "/p2.html"), 20)
        wait_log(log, mark, r"browser: title Page Deux", 20)
        time.sleep(0.3)
        print("    ok: 2e Ctrl+Shift+T -> p2 (Page Deux)")

        # Reouvrir 3 : p3.
        mark = qd._log_size(log)
        mon.key("ctrl-shift-t")
        wait_log(log, mark, r"browser: tab reopen " + re.escape(base + "/p3.html"), 20)
        wait_log(log, mark, r"browser: title Page Trois", 20)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "edge-tab-reopen-stack-4-reopen-p3.png"))
        print("    ok: 3e Ctrl+Shift+T -> p3 (Page Trois), ordre p1b/p2/p3 respecte")

        # Plus rien a rouvrir : message court, le navigateur reste utilisable.
        mark = qd._log_size(log)
        mon.key("ctrl-shift-t")
        wait_log(log, mark, r"browser: tab reopen none", 15)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots, "edge-tab-reopen-stack-5-vide.png"))
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.25)
        mon.type_text(base + "/p1a.html\n")
        wait_log(log, mark, r"browser: title Page Un A", 40)
        print("    ok: pile vide -> message court, navigation suivante OK")
        print("EDGE TAB REOPEN STACK TEST OK")
    finally:
        try:
            qd._wc_close(proc, mon)
        except Exception:
            pass
        srv.shutdown()
        srv.server_close()


if __name__ == "__main__":
    main()
