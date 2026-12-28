#!/usr/bin/env python3
"""Small test HTTP server: static files plus cookie, POST echo and rich routes."""
import functools, gzip, html, os, socket, sys, time, urllib.parse, zlib
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

class Handler(SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass
    def _send(self, code, body, ctype="text/html; charset=utf-8", extra=None, encoding=None):
        data = body.encode("utf-8") if isinstance(body, str) else body
        if encoding == "gzip":
            data = gzip.compress(data)
        elif encoding == "deflate":
            data = zlib.compress(data)
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        if encoding:
            self.send_header("Content-Encoding", encoding)
        if extra:
            for k, v in extra:
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)
    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        if path == "/recherche":
            if not parsed.query:
                body = ('<html><head><title>Formulaire GET</title></head><body>'
                        '<h1>Recherche</h1>'
                        '<form method="get" action="/recherche">'
                        '<input type="hidden" name="src" value="menu">'
                        '<input type="text" name="q" placeholder="terme">'
                        '<input type="submit" value="Chercher">'
                        '</form></body></html>')
                self._send(200, body)
                return
            q = urllib.parse.parse_qs(parsed.query, keep_blank_values=True)
            ok = ((q.get("q") or [""])[0] == "user"
                  and (q.get("src") or [""])[0] == "menu")
            title = "Recherche OK" if ok else "Recherche KO"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Requete: %s</p></body></html>'
                    % (title, title, html.escape(parsed.query)))
            self._send(200, body)
            return
        if path == "/formget":
            q = urllib.parse.parse_qs(parsed.query, keep_blank_values=True)
            def g(k):
                return (q.get(k) or [""])[0]
            ok = (g("src") == "menu" and g("q") == "user test"
                  and g("agree") == "on" and g("color") == "red"
                  and g("lang") == "fr" and g("note") == "a b&c=d")
            title = "Formulaire GET OK" if ok else "Formulaire GET KO"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Requete: %s</p></body></html>'
                    % (title, title, html.escape(parsed.query)))
            self._send(200, body)
            return
        if path == "/login":
            body = ('<html><head><title>Connexion</title></head><body>'
                    '<h1>Connexion</h1>'
                    '<form method="post" action="/login">'
                    '<input type="hidden" name="form" value="login">'
                    '<p>Nom: <input type="text" name="username" placeholder="user"></p>'
                    '<p>Mot de passe: <input type="password" name="password" placeholder="mot de passe"></p>'
                    '<p><input type="submit" value="Se connecter"></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/google-signin/identifier" or path == "/google-signin/":
            err = ""
            if parsed.query:
                err = ("<p>Compte introuvable ou identifiant invalide. La connexion est refusee. Reessayez.</p>")
            body = ('<html><head><title>Connexion Google</title></head><body>'
                    '<h1>Connexion Google</h1>' + err +
                    '<form method="POST" action="/google-signin/identifier" novalidate>'
                    '<input type="hidden" name="usi" value="mock-token-1">'
                    '<input type="hidden" name="domain" value="">'
                    '<p>Adresse e-mail ou telephone:<br>'
                    '<input type="text" name="identifier" placeholder="Adresse e-mail"></p>'
                    '<p><button type="submit" name="action" value="1">Suivant</button></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/google-signin/rejected":
            body = ('<html><head><title>Connexion Google</title></head><body>'
                    '<h1>Connexion Google</h1>'
                    '<p>Connexion refusee : identifiant introuvable. Reessayez.</p>'
                    '<form method="POST" action="/google-signin/identifier">'
                    '<input type="hidden" name="usi" value="mock-token-1">'
                    '<p>Adresse e-mail ou telephone:<br>'
                    '<input type="text" name="identifier" placeholder="Adresse e-mail"></p>'
                    '<p><button type="submit" name="action" value="1">Reessayer</button></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/google-signin/password":
            ck = self.headers.get("Cookie", "")
            if "g_flow=user" not in ck:
                body = ('<html><head><title>Connexion Google</title></head><body>'
                        '<h1>Connexion Google</h1><p>Session expiree, recommencez.</p>'
                        '<p><a href="/google-signin/identifier">Reessayer</a></p></body></html>')
                self._send(200, body)
                return
            body = ('<html><head><title>Connexion Google</title></head><body>'
                    '<h1>Connexion Google</h1>'
                    '<p>Saisissez votre mot de passe Google pour continuer.</p>'
                    '<form method="POST" action="/google-signin/password">'
                    '<input type="hidden" name="usi" value="mock-token-2">'
                    '<p>Mot de passe:<br>'
                    '<input type="password" name="Passwd" placeholder="Mot de passe"></p>'
                    '<p><button type="submit" name="action" value="1">Se connecter</button></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/google-signin/2fa":
            ck = self.headers.get("Cookie", "")
            if "g_pass=ok" not in ck:
                self._send(200, '<html><head><title>Connexion Google</title></head><body>'
                                '<h1>Connexion Google</h1><p>Etape mot de passe requise.</p></body></html>')
                return
            err = "<p>Code incorrect. Verifiez le code a deux etapes et reessayez.</p>" if parsed.query else ""
            body = ('<html><head><title>Connexion Google</title></head><body>'
                    '<h1>Connexion Google</h1>' + err +
                    '<p>Code a deux etapes demande. Ouvrez Google Authenticator ou utilisez le code recu par SMS, puis saisissez-le ci-dessous.</p>'
                    '<form method="POST" action="/google-signin/2fa">'
                    '<input type="hidden" name="usi" value="mock-token-3">'
                    '<p>Code de verification:<br>'
                    '<input type="text" name="code" placeholder="Code a 6 chiffres"></p>'
                    '<p><button type="submit" name="action" value="1">Valider le code</button></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/google-signin/consent":
            ck = self.headers.get("Cookie", "")
            if "g_2fa=ok" not in ck:
                self._send(200, '<html><head><title>Connexion Google</title></head><body>'
                                '<h1>Connexion Google</h1><p>Etape deux etapes requise.</p></body></html>')
                return
            note = "Vous avez autorise l'acces." if parsed.query else ""
            body = ('<html><head><title>Connexion Google</title></head><body>'
                    '<h1>Connexion Google</h1><p>Consentement Google : WindClone demande l\'autorisation '
                    'd\'acceder a votre compte pour YouTube.</p><p>' + note + '</p>'
                    '<form method="POST" action="/google-signin/consent">'
                    '<input type="hidden" name="usi" value="mock-token-4">'
                    '<p><button type="submit" name="confirm" value="allow">Autoriser</button></p>'
                    '</form></body></html>')
            self._send(200, body)
            return
        if path == "/bienvenue":
            ck = self.headers.get("Cookie", "")
            if "wc_session=session-user" not in ck:
                body = ('<html><head><title>Acces refuse</title></head><body>'
                        '<h1>Acces refuse</h1><p>Page protegee: aucun cookie de session.</p>'
                        '<p><a href="/login">Se connecter</a></p></body></html>')
                self._send(401, body)
                return
            secure_seen = "oui" if "wc_secure=1" in ck else "non"
            scope_seen = "oui" if "wc_scope=ok" in ck else "non"
            body = ('<html><head><title>Bienvenue user</title></head><body>'
                    '<h1>Bienvenue user</h1>'
                    '<p>Utilisateur connecte: user</p>'
                    '<p>Cookie recu: %s</p>'
                    '<p>Secure transmis: %s</p><p>Portee recue: %s</p>'
                    '</body></html>'
                    % (html.escape(ck), secure_seen, scope_seen))
            self._send(200, body)
            return
        if path == "/scope-check":
            ck = self.headers.get("Cookie", "")
            ok = ("wc_session=session-user" in ck and "wc_scope=" not in ck
                  and "wc_secure=" not in ck)
            title = "Portee OK" if ok else "Portee KO"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>Cookie recu: %s</p></body></html>'
                    % (title, title, html.escape(ck or "(vide)")))
            self._send(200, body)
            return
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
        if path == "/js-echo":
            self._send(200, "reponse-js-ok", ctype="text/plain; charset=utf-8")
            return
        if path == "/cachetest":
            global _cachetest_hits
            _cachetest_hits = globals().get("_cachetest_hits", 0) + 1
            body = ('<html><head><title>Cache Test %d</title></head><body>'
                    '<h1>Cache Test %d</h1>'
                    '<p>Chaque requete serveur incremente ce numero.</p></body></html>'
                    % (_cachetest_hits, _cachetest_hits))
            self._send(200, body)
            return
        if path == "/huge.html":
            fp = os.path.join(self.directory, "huge.html")
            try:
                with open(fp, "r", encoding="utf-8") as fh:
                    body = fh.read()
            except OSError:
                body = "<html><body>huge.html absent</body></html>"
            ae = (self.headers.get("Accept-Encoding") or "").lower()
            enc = "gzip" if "gzip" in ae else ("deflate" if "deflate" in ae else None)
            self._send(200, body, encoding=enc)
            return
        if path == "/deflate.html":
            body = ('<html><head><title>Deflate OK</title></head><body>'
                    '<h1>Deflate OK</h1><p>Page compressee en deflate et decodee.</p>'
                    '</body></html>')
            self._send(200, body, encoding="deflate")
            return
        if path == "/post":
            q = urllib.parse.urlparse(self.path).query
            body = self._form_body(q)
            self._send(200, body)
            return
        if path == "/flaky.html":
            # First request: the peer closes the connection before any HTTP
            # response; the second succeeds. Proves the browser's "Reessayer"
            # button really sends the request again.
            Handler.flaky_hits = getattr(Handler, "flaky_hits", 0) + 1
            if Handler.flaky_hits == 1:
                self._send(503, '<html><head><title>Service indisponible</title>'
                                '</head><body><h1>Service indisponible</h1></body></html>')
                return
            self._send(200, '<html><head><title>Page Flaky</title></head><body>'
                            '<h1>Page Flaky</h1><p>Deuxieme essai reussi.</p>'
                            '</body></html>')
            return
        if path == "/slow.bin":
            total = 512 * 1024
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(total))
            self.end_headers()
            chunk = b"S" * 4096
            try:
                for i in range(0, total, len(chunk)):
                    self.wfile.write(chunk)
                    self.wfile.flush()
                    time.sleep(0.06)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if path == "/fast.bin":
            self._send(200, b"F" * 32768, "application/octet-stream")
            return
        if path == "/slower.bin":
            # 128 chunks of 4 KB every 0.16 s: about 20 s, long enough for a
            # click through the slow QEMU monitor to land mid-transfer.
            total = 512 * 1024
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(total))
            self.end_headers()
            chunk = b"T" * 4096
            try:
                for i in range(0, total, len(chunk)):
                    self.wfile.write(chunk)
                    self.wfile.flush()
                    time.sleep(0.16)
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if path == "/slowpage":
            # Headers arrive at once, the body only after 6 s: lets the browser
            # arm its stop button and abort the wait in the middle of a load.
            body = ('<html><head><title>Page lente</title></head><body>'
                    '<h1>Page lente</h1><p>Contenu arrive tard.</p>'
                    '</body></html>').encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                time.sleep(6.0)
                self.wfile.write(body)
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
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
        if path == "/google-signin/identifier":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            ident = (q.get("identifier") or [""])[0]
            if ident == "user@example.test" and (q.get("usi") or [""])[0] == "mock-token-1":
                self.send_response(302)
                self.send_header("Location", "/google-signin/password")
                self.send_header("Set-Cookie", "g_flow=user; Path=/; HttpOnly")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(302)
            self.send_header("Location", "/google-signin/rejected")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/google-signin/password":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            ck = self.headers.get("Cookie", "")
            if "g_flow=user" in ck and (q.get("Passwd") or [""])[0] == "motdepasse":
                self.send_response(302)
                self.send_header("Location", "/google-signin/2fa")
                self.send_header("Set-Cookie", "g_pass=ok; Path=/; HttpOnly")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(302)
            self.send_header("Location", "/google-signin/rejected?err=pw")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/google-signin/2fa":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            ck = self.headers.get("Cookie", "")
            if "g_pass=ok" in ck and (q.get("code") or [""])[0] == "123456":
                self.send_response(302)
                self.send_header("Location", "/google-signin/consent")
                self.send_header("Set-Cookie", "g_2fa=ok; Path=/; HttpOnly")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(302)
            self.send_header("Location", "/google-signin/2fa?err=code")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/google-signin/consent":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            ck = self.headers.get("Cookie", "")
            if "g_2fa=ok" in ck and (q.get("confirm") or [""])[0] == "allow":
                self.send_response(302)
                self.send_header("Location", "/bienvenue")
                self.send_header("Set-Cookie", "wc_session=session-user; Domain=10.0.2.2; Path=/; Expires=Tue, 31 Dec 2030 23:59:59 GMT; HttpOnly")
                self.send_header("Set-Cookie", "g_session=windclone-google; Domain=10.0.2.2; Path=/; Expires=Tue, 31 Dec 2030 23:59:59 GMT; HttpOnly")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(302)
            self.send_header("Location", "/google-signin/consent")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/formpost":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            def p(k):
                return (q.get(k) or [""])[0]
            ok = (p("nom") == "jean dupont" and p("pwd") == "secret 1"
                  and p("comment") == "a b&c=d" and p("agree") == "on"
                  and p("lang") == "en")
            title = "Formulaire POST OK" if ok else "Formulaire POST KO"
            body = ('<html><head><title>%s</title></head><body><h1>%s</h1>'
                    '<p>nom=%s pwd=(masque) comment=%s agree=%s lang=%s</p>'
                    '<p>%d octets recus</p></body></html>'
                    % (title, title, html.escape(p("nom")),
                       html.escape(p("comment")), html.escape(p("agree")),
                       html.escape(p("lang")), len(raw)))
            self._send(200, body)
            return
        if path == "/login":
            q = urllib.parse.parse_qs(raw, keep_blank_values=True)
            user = (q.get("username") or [""])[0]
            pwd = (q.get("password") or [""])[0]
            form = (q.get("form") or [""])[0]
            if user == "user" and pwd == "motdepasse" and form == "login":
                self.send_response(302)
                self.send_header("Location", "/bienvenue")
                self.send_header("Set-Cookie",
                    "wc_session=session-user; Domain=10.0.2.2; Path=/; "
                    "Expires=Tue, 31 Dec 2030 23:59:59 GMT; HttpOnly")
                self.send_header("Set-Cookie",
                    "wc_secure=1; Domain=10.0.2.2; Path=/; Secure; HttpOnly")
                self.send_header("Set-Cookie",
                    "wc_scope=ok; Domain=10.0.2.2; Path=/bienvenue; HttpOnly")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            body = ('<html><head><title>Connexion refusee</title></head><body>'
                    '<h1>Connexion refusee</h1><p>Identifiants invalides.</p>'
                    '<p><a href="/login">Reessayer</a></p></body></html>')
            self._send(200, body)
            return
        if path in ("/post", "/echo", "/search"):
            self._send(200, self._form_body(raw))
            return
        self._send(404, "<html><body><h1>404</h1></body></html>")

def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    directory = sys.argv[2] if len(sys.argv) > 2 else os.getcwd()
    H = functools.partial(Handler, directory=directory)
    srv = ThreadingHTTPServer(("127.0.0.1", port), H)
    print("PORT %d" % srv.server_address[1], flush=True)
    srv.serve_forever()

if __name__ == "__main__":
    main()
