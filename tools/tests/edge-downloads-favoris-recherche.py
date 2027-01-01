#!/usr/bin/env python3
"""Lot navigateur 0.1.907 : telechargements, favoris, recherche locale (QEMU).

    python3 tools/tests/edge-downloads-favoris-recherche.py [iso]

Scenario unique en deux demarrages sur le meme disque :
  1. le terminal ecrit /browser.ini ([search] url=http://10.0.2.2:PORT/search?q=) ;
  2. clic sur <a download href="/fichier.bin"> : le serveur local sert 400000
     octets, le panneau Telechargements s'ouvre avec la barre de progression,
     puis la liste affiche nom, taille, etat Termine et bouton Ouvrir ;
  3. Ctrl+D sur page.html puis sur f2.html : deux favoris dans la barre ;
     clic sur le premier -> page.html ; clic sur le second -> f2.html ;
  4. barre d'adresse : mot sans point ni barre oblique -> moteur local
     /search?q=ordinateur ; une vraie URL garde la navigation normale ;
  5. redemarrage : favoris recharges (2), puis edge://downloads relit
     /Telechargements sur le disque (fichier.bin 400000 o TERMINE) ;
  6. clic droit sur le second favori -> suppression.
Captures : captures/edge-downloads-favoris-*.png ; journaux
/tmp/wc-edge-downloads-favoris-boot{1,2}.log.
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

PORT = 8091
HTTPLOG = "/tmp/wc-edge-downloads-favoris-http.log"
BIN_SIZE = 400000
BIN_CHUNK = 40000

PAGE = (
    '<html><head><title>Page Telechargement</title><style>'
    'body{margin:0;padding:0;background:#ffffff;color:#0f172a;'
    'font-family:sans-serif;font-size:14px}'
    'a{display:inline-block;width:240px;height:40px;background:#0969da;'
    'color:#ffffff;font-size:16px;line-height:40px;text-align:center}'
    '</style></head><body>'
    '<a download href="/fichier.bin">Telecharger le fichier</a>'
    '</body></html>')

PAGE2 = (
    '<html><head><title>Favori Deux</title></head><body>'
    '<h1>Favori Deux</h1><p>Deuxieme page de test.</p>'
    '<p><a href="/page.html">Retour page telechargement</a></p>'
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
        if self.path.startswith("/fichier.bin"):
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(BIN_SIZE))
            self.end_headers()
            sent = 0
            try:
                while sent < BIN_SIZE:
                    n = min(BIN_CHUNK, BIN_SIZE - sent)
                    self.wfile.write(bytes((sent + i) & 0xff for i in range(n)))
                    self.wfile.flush()
                    sent += n
                    time.sleep(0.12)
            except (BrokenPipeError, ConnectionResetError):
                pass
        elif self.path.startswith("/search"):
            m = re.search(r"[?&]q=([^&]*)", self.path)
            q = m.group(1) if m else ""
            try:
                from urllib.parse import unquote_plus
                q = unquote_plus(q)
            except Exception:
                pass
            self._html("<html><head><title>Recherche locale: %s</title></head>"
                       "<body><h1>Resultats pour %s</h1>"
                       "<p>Moteur local de test WindClone.</p>"
                       "<p><a href=\"/page.html\">Page de test</a></p>"
                       "</body></html>" % (q, q))
        elif self.path.startswith("/f2.html"):
            self._html(PAGE2)
        else:
            self._html(PAGE)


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
    raise SystemExit("edge-downloads-favoris: missing %r (tail: %s)" %
                     (pat, lread(log)[-900:]))


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    open(HTTPLOG, "w").close()
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    shots = os.path.join(ROOT, "captures")
    os.makedirs(shots, exist_ok=True)
    disk = qd._fresh_disk("edgedl")
    base = "http://10.0.2.2:%d" % PORT
    log1 = "/tmp/wc-edge-downloads-favoris-boot1.log"
    log2 = "/tmp/wc-edge-downloads-favoris-boot2.log"
    proc = None
    OX, OY = 164, 106
    fav_x = lambda i: OX + 30 + i * 112 + 50
    fav_y = OY + 68
    try:
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log1, "/tmp/wc-edge-downloads-favoris-mon1",
            "/tmp/wc-edge-downloads-favoris-qmp1")
        qd._wc_clean_desktop(mon, W, H)

        # 1. Configurer le moteur de recherche local dans /browser.ini.
        mark = qd._log_size(log1)
        qd._ui_term_type(mon, W, H, "echo [search] > /browser.ini\n")
        wait_log(log1, mark, r"shell: redirect '>' -> /browser\.ini", 20)
        mark = qd._log_size(log1)
        qd._ui_term_type(mon, W, H,
                         "echo url=%s/search?q= >> /browser.ini\n" % base)
        wait_log(log1, mark, r"shell: redirect '>>' -> /browser\.ini", 20)
        time.sleep(0.4)

        # 2. Page avec <a download>.
        mark = qd._log_size(log1)
        qd._ui_term_type(mon, W, H, "browser %s/page.html\n" % base)
        wait_log(log1, mark, r"browser: title Page Telechargement", 90)
        wait_log(log1, mark, r"browser: status url=" +
                 re.escape(base + "/page.html") + r" code=200", 30)
        wait_log(log1, mark, r"browser: gfx modern", 60)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots, "edge-downloads-favoris-1-page.png"))

        # Clic sur le lien <a download> : panneau + barre de progression.
        mark = qd._log_size(log1)
        mon.click(OX + 34 + 120, OY + 78 + 20)
        wait_log(log1, mark, r"browser: link download " +
                 re.escape(base + "/fichier.bin"), 20)
        wait_log(log1, mark, r"browser: download progress (2[0-9]|3[0-9])%", 20)
        time.sleep(0.15)
        qd._shot_png(mon, os.path.join(
            shots, "edge-downloads-favoris-2-progression.png"))
        wait_log(log1, mark, r"browser: downloaded (\d+) bytes to " +
                 re.escape("/Telechargements/fichier.bin"), 40)
        m = wait_log(log1, mark, r"browser: downloaded (\d+) bytes to", 10)
        if int(m.group(1)) != BIN_SIZE:
            raise SystemExit("edge-downloads-favoris: taille telechargee %s != %d" %
                             (m.group(1), BIN_SIZE))
        wait_log(log1, mark, r"browser: download list fichier\.bin %d TERMINE" %
                 BIN_SIZE, 20)
        time.sleep(0.7)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-3-liste-termine.png"))
        if "GET /fichier.bin" not in lread(HTTPLOG):
            raise SystemExit("edge-downloads-favoris: serveur n'a pas vu /fichier.bin")
        print("    ok: <a download> -> /Telechargements/fichier.bin %d octets, "
              "liste Termine" % BIN_SIZE)

        # 3. Barre d'adresse : mot seul -> moteur local.
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("ordinateur\n")
        wait_log(log1, mark, r"browser: address search " +
                 re.escape(base + "/search?q=ordinateur"), 20)
        wait_log(log1, mark, r"browser: title Recherche locale: ordinateur", 40)
        if "GET /search?q=ordinateur" not in lread(HTTPLOG):
            raise SystemExit("edge-downloads-favoris: moteur local non interroge")
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-4-recherche-locale.png"))
        print("    ok: mot seul -> moteur local /search?q=ordinateur")

        # 4. Vraie URL -> navigation normale, puis deux favoris Ctrl+D.
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/page.html\n")
        wait_log(log1, mark, r"browser: title Page Telechargement", 40)
        mark = qd._log_size(log1)
        mon.key("ctrl-d")
        wait_log(log1, mark, r"browser: favorite " +
                 re.escape(base + "/page.html"), 20)
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/f2.html\n")
        wait_log(log1, mark, r"browser: title Favori Deux", 40)
        mark = qd._log_size(log1)
        mon.key("ctrl-d")
        wait_log(log1, mark, r"browser: favorite " + re.escape(base + "/f2.html"), 20)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-5-deux-favoris.png"))

        # Clic sur le premier favori -> page.html.
        mark = qd._log_size(log1)
        mon.click(fav_x(0), fav_y)
        wait_log(log1, mark, r"browser: favorites bar click " +
                 re.escape(base + "/page.html"), 20)
        wait_log(log1, mark, r"browser: title Page Telechargement", 40)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-6-clic-favori-1.png"))

        # Clic sur le second favori -> retour f2.html.
        mark = qd._log_size(log1)
        mon.click(fav_x(1), fav_y)
        wait_log(log1, mark, r"browser: favorites bar click " +
                 re.escape(base + "/f2.html"), 20)
        wait_log(log1, mark, r"browser: title Favori Deux", 40)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-7-retour-favori-2.png"))
        print("    ok: deux favoris, clic favori 1 -> page.html, favori 2 -> f2.html")
        qd._settings_quit(proc, mon)
        proc = None
        time.sleep(0.8)

        # 5. Redemarrage sur le meme disque : favoris recharges, fichier sur disque.
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log2, "/tmp/wc-edge-downloads-favoris-mon2",
            "/tmp/wc-edge-downloads-favoris-qmp2")
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log2)
        qd._ui_run_open(mon, log2, "browser",
                        r"wm: program window opened 'browser'", 40)
        wait_log(log2, mark, r"browser: favorites loaded 2", 40)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-8-favoris-recharges.png"))
        mark = qd._log_size(log2)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("edge://downloads\n")
        wait_log(log2, mark, r"browser: downloads panel open 1", 30)
        wait_log(log2, mark, r"browser: download list fichier\.bin %d TERMINE" %
                 BIN_SIZE, 20)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-9-fichier-sur-disque.png"))
        print("    ok: redemarrage -> 2 favoris recharges, fichier.bin %d o sur disque"
              % BIN_SIZE)

        # 6. Clic droit sur le second favori -> suppression.
        mark = qd._log_size(log2)
        mon.right_click(fav_x(1), fav_y)
        wait_log(log2, mark, r"browser: favorite remove " +
                 re.escape(base + "/f2.html"), 20)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots,
                                       "edge-downloads-favoris-10-suppression-clic-droit.png"))
        print("    ok: clic droit sur favori 2 -> supprime")
        qd._settings_quit(proc, mon)
        proc = None
        shutil.copyfile(HTTPLOG, "/tmp/wc-edge-downloads-favoris-http-final.log") \
            if os.path.exists(HTTPLOG) else None
        print("EDGE DOWNLOADS FAVORIS RECHERCHE TEST OK")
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
