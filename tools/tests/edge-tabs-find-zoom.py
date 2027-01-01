#!/usr/bin/env python3
"""Lot navigateur : onglets, recherche dans la page, zoom reel (0.1.903).

    python3 tools/tests/edge-tabs-find-zoom.py [iso]

Page de demonstration locale servie par un petit serveur HTTP du test
(port 8088, journal /tmp/wc-edge-tabs-find-zoom-http.log) :
  - zoom Ctrl+plus/moins/0 : un bloc rouge de 200x40 px devient 250x50 px a
    125 % (surface mesuree en pixels sur la capture) puis revient a 100 % ;
  - Ctrl+F : la requete est surlignee (jaune pour les autres resultats, orange
    pour le resultat courant) et Entree passe au suivant en faisant defiler la
    page jusqu'au resultat courant (browser: find current i/N y=.. scroll=..) ;
  - onglets : Ctrl+T nouvel onglet, Ctrl+Tab change d'onglet, Ctrl+W ferme ;
    chaque onglet garde sa page et son propre historique (retour possible dans
    l'onglet 1, aucun retour dans l'onglet 2 qui n'a qu'une page).
Captures : captures/edge-tabs-find-zoom-{100,125,find,find-next,retour}.png.
Journaux : /tmp/wc-edge-tabs-find-zoom.log.
"""
import http.server
import importlib.util
import os
import re
import socketserver
import struct
import sys
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PORT = 8088
HTTPLOG = "/tmp/wc-edge-tabs-find-zoom-http.log"

LONG = (
    '<html><head><title>Longue page</title><style>'
    'body{margin:0;padding:10px;background:#ffffff;color:#0f172a;'
    'font-family:sans-serif;font-size:14px}'
    'h1{color:#0f6cbd;font-size:20px}'
    '#bloc{width:200px;height:40px;background:#e11d48}'
    '.sp{height:210px}p{margin:14px 0}</style></head><body>'
    '<h1>Longue page de test</h1>'
    '<div id="bloc"></div>'
    '<p>Premiere aiguille et deuxieme aiguille en haut de la page.</p>'
    '<div class="sp"></div><p>Deuxieme aiguille au milieu.</p>'
    '<div class="sp"></div><p>Troisieme aiguille encore plus bas.</p>'
    '<div class="sp"></div><p>Quatrieme aiguille vers le bas.</p>'
    '<div class="sp"></div><p>Cinquieme aiguille presque au bout.</p>'
    '<div class="sp"></div><p>Sixieme aiguille tout en bas de la page.</p>'
    '<div class="sp"></div><p>Fin de la longue page.</p>'
    '</body></html>')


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
        if self.path.startswith("/page2.html"):
            self._send("<html><head><title>Page Deux</title></head><body>"
                       "<h1>Page Deux</h1><p>Onglet deux.</p></body></html>")
        elif self.path.startswith("/page3.html"):
            self._send("<html><head><title>Page Trois</title></head><body>"
                       "<h1>Page Trois</h1><p>Onglet un, page trois.</p></body></html>")
        else:
            self._send(LONG)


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


def wait_log(log, mark, pat, timeout=40.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(from_mark(log, mark))
        if m:
            return m
        time.sleep(0.05)
    raise SystemExit("edge-tabs-find-zoom: missing %r (tail: %s)" %
                     (pat, lread(log)[-700:]))


def parse_ppm(data):
    toks = []
    i = 0
    while len(toks) < 4:
        while data[i:i + 1] in b" \t\r\n":
            i += 1
        if data[i:i + 1] == b"#":
            while data[i:i + 1] != b"\n":
                i += 1
            continue
        j = i
        while data[j:j + 1] not in b" \t\r\n":
            j += 1
        toks.append(data[i:j])
        i = j
    w, h = int(toks[1]), int(toks[2])
    i += 1
    return w, h, data[i:i + w * h * 3]


def grab(mon, name):
    path = os.path.join(ROOT, "captures", name)
    tmp = path + ".ppm"
    for _ in range(15):
        mon.shot(tmp)
        data = open(tmp, "rb").read()
        w, h, raw = parse_ppm(data)
        if len(raw) < w * h * 3:
            time.sleep(0.15)
            continue
        rows = b"".join(b"\x00" + raw[y * w * 3:(y + 1) * w * 3] for y in range(h))

        def chunk(tag, payload):
            return (struct.pack(">I", len(payload)) + tag + payload +
                    struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))

        with open(path, "wb") as fh:
            fh.write(b"\x89PNG\r\n\x1a\n")
            fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
            fh.write(chunk(b"IDAT", zlib.compress(rows, 6)))
            fh.write(chunk(b"IEND", b""))
        try:
            os.remove(tmp)
        except OSError:
            pass
        return w, h, raw
    raise SystemExit("edge-tabs-find-zoom: capture instable")


def count_color(w, h, raw, rgb, tol=3, box=None):
    n = 0
    r0, g0, b0 = rgb
    x0, y0, x1, y1 = box if box else (0, 0, w, h)
    for y in range(max(0, y0), min(h, y1)):
        base = y * w * 3
        for x in range(max(0, x0), min(w, x1)):
            i = base + x * 3
            r, g, b = raw[i], raw[i + 1], raw[i + 2]
            if abs(r - r0) <= tol and abs(g - g0) <= tol and abs(b - b0) <= tol:
                n += 1
    return n


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    open(HTTPLOG, "w").close()
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgetfz")
    log, monp, qmpp = ("/tmp/wc-edge-tabs-find-zoom.log",
                       "/tmp/wc-edge-tabs-find-zoom-mon",
                       "/tmp/wc-edge-tabs-find-zoom-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 164, 106
    base = "http://10.0.2.2:%d" % PORT
    RED = (225, 29, 72)
    YELLOW = (253, 224, 71)
    ORANGE = (245, 158, 11)
    BODY = (200, 110, W - 20, H - 20)

    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/long.html\n" % base)
        wait_log(log, mark, r"browser: title Longue page", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(0.8)

        # ---- 1. zoom : la surface du bloc rouge croit vraiment a 125 % ----
        w, h, raw = grab(mon, "edge-tabs-find-zoom-100.png")
        a100 = count_color(w, h, raw, RED, 4, BODY)
        if a100 < 6000:
            raise SystemExit("edge-tabs-find-zoom: bloc rouge 100%% = %d px" % a100)
        mark = qd._log_size(log)
        mon.key("ctrl-shift-equal")
        wait_log(log, mark, r"browser: zoom 110%", 15)
        mon.key("ctrl-shift-equal")
        wait_log(log, mark, r"browser: zoom 125%", 15)
        wait_log(log, mark, r"browser: zoom site 10\.0\.2\.2:%d 125%%" % PORT, 15)
        time.sleep(0.5)
        w, h, raw = grab(mon, "edge-tabs-find-zoom-125.png")
        a125 = count_color(w, h, raw, RED, 4, BODY)
        if a125 < int(a100 * 1.4):
            raise SystemExit("edge-tabs-find-zoom: zoom non applique 100=%d 125=%d" %
                             (a100, a125))
        mark = qd._log_size(log)
        mon.key("ctrl-minus")
        wait_log(log, mark, r"browser: zoom 110%", 15)
        mon.key("ctrl-0")
        wait_log(log, mark, r"browser: zoom 100%", 15)
        time.sleep(0.4)
        w, h, raw = grab(mon, "edge-tabs-find-zoom-100.png")
        a100b = count_color(w, h, raw, RED, 4, BODY)
        if abs(a100b - a100) > a100 // 5:
            raise SystemExit("edge-tabs-find-zoom: retour 100%% = %d (avant %d)" %
                             (a100b, a100))
        print("    ok: zoom reel bloc rouge %d px -> %d px a 125%% -> %d px a 100%%"
              % (a100, a125, a100b))

        # ---- 2. Ctrl+F : surlignage, Entree fait defiler au resultat ----
        mark = qd._log_size(log)
        mon.key("ctrl-f")
        wait_log(log, mark, r"browser: find open", 15)
        mon.type_text("aiguille")
        m = wait_log(log, mark, r"browser: find query aiguille matches (\d+)", 20)
        total = int(m.group(1))
        if total < 6:
            raise SystemExit("edge-tabs-find-zoom: matches=%d" % total)
        wait_log(log, mark, r"browser: find current 1/%d y=\d+ scroll=0" % total, 15)
        time.sleep(0.5)
        w, h, raw = grab(mon, "edge-tabs-find-zoom-find.png")
        ny = count_color(w, h, raw, YELLOW, 4, BODY)
        no = count_color(w, h, raw, ORANGE, 4, BODY)
        if ny < 40 or no < 20:
            raise SystemExit("edge-tabs-find-zoom: surlignage jaune=%d orange=%d" %
                             (ny, no))
        for i in range(2, 6):
            mark = qd._log_size(log)
            mon.key("ret")
            wait_log(log, mark, r"browser: find next %d/%d line \d+" % (i, total), 15)
        m = wait_log(log, mark, r"browser: find current 5/%d y=(\d+) scroll=(\d+)" % total, 15)
        if int(m.group(1)) < 200 or int(m.group(2)) <= 0:
            raise SystemExit("edge-tabs-find-zoom: resultat courant y=%s scroll=%s" %
                             (m.group(1), m.group(2)))
        time.sleep(0.5)
        w, h, raw = grab(mon, "edge-tabs-find-zoom-find-next.png")
        no2 = count_color(w, h, raw, ORANGE, 4, BODY)
        if no2 < 20:
            raise SystemExit("edge-tabs-find-zoom: resultat courant hors ecran orange=%d" % no2)
        mark = qd._log_size(log)
        mon.key("esc")
        wait_log(log, mark, r"browser: find close", 15)
        print("    ok: Ctrl+F %d resultats, surlignage jaune=%d orange=%d, Entree defile y=%s scroll=%s"
              % (total, ny, no2, m.group(1), m.group(2)))

        # ---- 3. onglets : Ctrl+T, Ctrl+Tab, pages et historiques separes ----
        mark = qd._log_size(log)
        mon.key("ctrl-t")
        wait_log(log, mark, r"browser: tab new 2/2", 15)
        wait_log(log, mark, r"browser: home about:home", 15)
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.25)
        mon.type_text(base + "/page2.html\n")
        wait_log(log, mark, r"browser: title Page Deux", 40)
        mark = qd._log_size(log)
        mon.key("ctrl-tab")
        wait_log(log, mark, r"browser: tab switch 1/2", 15)
        wait_log(log, mark, r"browser: tab restore " + re.escape(base + "/long.html"), 15)
        wait_log(log, mark, r"browser: title Longue page", 20)
        # Naviguer dans l'onglet 1 puis revenir en arriere : son historique
        # contient long.html -> page3.html.
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.25)
        mon.type_text(base + "/page3.html\n")
        wait_log(log, mark, r"browser: title Page Trois", 40)
        mark = qd._log_size(log)
        mon.click(OX + 14, OY + 43)
        wait_log(log, mark, r"browser: back " + re.escape(base + "/long.html"), 30)
        wait_log(log, mark, r"browser: title Longue page", 30)
        time.sleep(0.4)
        w, h, raw = grab(mon, "edge-tabs-find-zoom-retour.png")
        # L'onglet 2 n'a qu'une page : le retour n'y fait rien.
        mark = qd._log_size(log)
        mon.key("ctrl-tab")
        wait_log(log, mark, r"browser: tab switch 2/2", 15)
        wait_log(log, mark, r"browser: tab restore " + re.escape(base + "/page2.html"), 15)
        wait_log(log, mark, r"browser: title Page Deux", 20)
        mark = qd._log_size(log)
        mon.click(OX + 14, OY + 43)
        time.sleep(0.7)
        if re.search(r"browser: back ", from_mark(log, mark)):
            raise SystemExit("edge-tabs-find-zoom: retour inattendu dans l'onglet 2")
        # Ctrl+W ferme l'onglet actif (2/2) et revient sur l'onglet 1.
        mark = qd._log_size(log)
        mon.key("ctrl-w")
        wait_log(log, mark, r"browser: tab close onglets 1", 15)
        wait_log(log, mark, r"browser: title (Longue page|Page Trois)", 20)
        print("    ok: Ctrl+T/Ctrl+Tab/Ctrl+W, 2 onglets, historique propre a chacun")
        print("EDGE TABS FIND ZOOM TEST OK")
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
