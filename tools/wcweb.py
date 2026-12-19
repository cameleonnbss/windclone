#!/usr/bin/env python3
"""Small test HTTP server: static files plus cookie, POST echo and rich routes."""
import functools, html, os, sys, urllib.parse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

class Handler(SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass
    def _send(self, code, body, ctype="text/html; charset=utf-8", extra=None):
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        if extra:
            for k, v in extra:
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)
    def do_GET(self):
        path = urllib.parse.urlparse(self.path).path
        if path == "/setcookie":
            body = ('<html><head><title>Cookie defini</title></head><body>'
                    '<h1>Cookie defini</h1><p>Set-Cookie: wc_session=abc123; Path=/</p>'
                    '<p><a href="/cookie-check">Verifier le cookie</a></p></body></html>')
            self._send(200, body, extra=[("Set-Cookie", "wc_session=abc123; Path=/")])
            return
        if path == "/cookie-check":
            ck = self.headers.get("Cookie", "")
            ok = "wc_session=abc123" in ck
            title = "Cookie OK" if ok else "Cookie absent"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Cookie recu: %s</p></body></html>'
                    % (title, title, html.escape(ck or "(vide)")))
            self._send(200, body)
            return
        if path == "/session-set":
            body = ('<html><head><title>Session definie</title></head><body>'
                    '<h1>Session definie</h1><p>Deux cookies: wc_session et wc_theme.</p>'
                    '</body></html>')
            self._send(200, body, extra=[
                ("Set-Cookie", "wc_session=abc123; Path=/"),
                ("Set-Cookie", "wc_theme=dark; Path=/"),
            ])
            return
        if path == "/session-update":
            body = ('<html><head><title>Session mise a jour</title></head><body>'
                    '<h1>Session mise a jour</h1><p>wc_theme remplace sans perdre wc_session.</p>'
                    '</body></html>')
            self._send(200, body, extra=[
                ("Set-Cookie", "wc_theme=light; Path=/"),
            ])
            return
        if path == "/session-check":
            ck = self.headers.get("Cookie", "")
            ok = ("wc_session=abc123" in ck and "wc_theme=light" in ck
                  and "wc_theme=dark" not in ck)
            title = "Session multi OK" if ok else "Session incomplete"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Cookie recu: %s</p></body></html>'
                    % (title, title, html.escape(ck or "(vide)")))
            self._send(200, body)
            return
        if path == "/session-check-redir":
            ck = self.headers.get("Cookie", "")
            ok = ("wc_session=abc123" in ck and "wc_theme=light" in ck
                  and "wc_redir=1" in ck)
            title = "Session redirection OK" if ok else "Session redirection incomplete"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Cookie recu: %s</p></body></html>'
                    % (title, title, html.escape(ck or "(vide)")))
            self._send(200, body)
            return
        if path == "/go-real":
            self.send_response(302)
            self.send_header("Location", "/real.html")
            self.send_header("Set-Cookie", "wc_redir=1; Path=/")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/post":
            q = urllib.parse.urlparse(self.path).query
            body = self._form_body(q)
            self._send(200, body)
            return
        return super().do_GET()
    def _form_body(self, data):
        ck = self.headers.get("Cookie", "")
        return ('<html><head><title>POST OK</title><style>'
                'h1{color:#38bdf8}p{color:#f8fafc}.accent{color:#f472b6;font-weight:bold}'
                '.note{color:#fde68a;font-style:italic}</style></head><body>'
                '<h1>POST OK</h1><p class="accent">Formulaire POST recu</p>'
                '<p>Corps: %s</p><p class="note">Cookie: %s</p>'
                '<p><b>Gras</b> et <i>italique</i> et <span style="color:#f472b6">couleur</span></p>'
                '</body></html>' % (html.escape(data or "(vide)"), html.escape(ck or "(aucun)")))
    def do_POST(self):
        path = urllib.parse.urlparse(self.path).path
        n = int(self.headers.get("Content-Length", "0") or "0")
        raw = self.rfile.read(n).decode("utf-8", "replace")
        if path in ("/post", "/echo", "/search"):
            self._send(200, self._form_body(raw))
            return
        self._send(404, "<html><body><h1>404</h1></body></html>")

def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    directory = sys.argv[2] if len(sys.argv) > 2 else os.getcwd()
    H = functools.partial(Handler, directory=directory)
    srv = ThreadingHTTPServer(("127.0.0.1", port), H)
    srv.serve_forever()

if __name__ == "__main__":
    main()
