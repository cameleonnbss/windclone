#!/usr/bin/env python3
"""Lot navigateur 0.1.882 : iframe (document enfant reel), canvas 2D dessine,
SVG inline, et <details>/<summary> interactif comme Edge.

    WC_RENDER3_BEFORE=1 python3 tools/tests/edge-render3.py <iso-avant>
    python3 tools/tests/edge-render3.py <iso-apres>

Captures : captures/render3-{before,after}-{iframe,canvas,svg,edge-details*}.png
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

PORT = 8088
BEFORE = bool(os.environ.get("WC_RENDER3_BEFORE"))
HTTPLOG = "/tmp/wc-render3-http.log"

P_IFRAME = """<html><head><title>Render3 iframe</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:0 0 8px 0}
</style></head><body>
<h1>iframe enfant</h1>
<p>avant iframe</p>
<iframe src="/child.html" width="300" height="120"></iframe>
<p>apres iframe</p>
</body></html>"""

P_CHILD = """<html><head><title>Enfant</title><style>
.card{background:#dbeafe;border:2px solid #2563eb;padding:8px;margin:4px}
.t{color:#b91c1c;font-size:18px;font-weight:bold}
.u{color:#166534;font-size:14px}
</style></head><body>
<div class="card"><div class="t">document enfant iframe</div><div class="u">texte enfant reel</div></div>
</body></html>"""

P_IFRAME2 = """<html><head><title>Render3 iframe isole</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:6px 0}
.t{color:#1d4ed8;font-size:16px;font-weight:bold}
.box{background:#fee2e2;padding:6px;margin:6px 0}
</style></head><body>
<h1>iframe isole</h1>
<div class="box"><span class="t" id="parentTag">PARENT</span> <span id="parentOut">avant js parent</span></div>
<iframe src="/child2.html" width="300" height="120"></iframe>
<p id="apres">apres iframe</p>
<script>
var tag='PARENT';
document.getElementById('parentOut').textContent='parent js tag='+tag+' child='+(document.getElementById('childOut')?'leak':'null');
console.log('parent tag='+tag+' child='+(document.getElementById('childOut')?'leak':'null')+' vw='+window.innerWidth+'x'+window.innerHeight);
</script>
</body></html>"""

P_CHILD2 = """<html><head><title>Enfant isole</title><style>
body{margin:0;padding:8px;background:#fef9c3;color:#111827;font-size:14px}
.t{color:#b91c1c;font-size:16px;font-weight:bold}
.card{background:#dbeafe;border:2px solid #2563eb;padding:6px;margin:4px}
.tall{height:260px;background:#bbf7d0;margin-top:6px}
</style></head><body>
<div class="card"><span class="t" id="childTag">CHILD</span> <span id="childOut">avant js enfant</span></div>
<div class="tall">ligne 1<br>ligne 2<br>ligne 3<br>ligne 4<br>ligne 5<br>ligne 6<br>ligne 7<br>ligne 8<br>ligne 9<br>ligne 10</div>
<script>
var tag='CHILD';
document.getElementById('childOut').textContent='enfant js tag='+tag+' parent='+(document.getElementById('parentOut')?'leak':'null')+' vw='+window.innerWidth+'x'+window.innerHeight;
console.log('child tag='+tag+' parent='+(document.getElementById('parentOut')?'leak':'null')+' vw='+window.innerWidth+'x'+window.innerHeight);
</script>
</body></html>"""

P_CANVAS = """<html><head><title>Render3 canvas</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:8px 0 0 0}
</style></head><body>
<h1>canvas 2D</h1>
<canvas id="cv" width="300" height="130"></canvas>
<p>apres canvas</p>
<script>
var cv=document.getElementById('cv');
var g=cv.getContext('2d');
g.fillStyle='#dbeafe'; g.fillRect(0,0,300,130);
g.fillStyle='#16a34a'; g.fillRect(14,14,96,76);
g.strokeStyle='#dc2626'; g.lineWidth=4; g.strokeRect(14,14,96,76);
g.beginPath(); g.arc(220,58,40,0,6.283); g.fillStyle='#7c3aed'; g.fill();
g.fillStyle='#111827'; g.font='16px sans-serif'; g.fillText('dessin JS', 110, 118);
</script>
</body></html>"""

P_SVG = """<html><head><title>Render3 svg</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:8px 0 0 0}
</style></head><body>
<h1>SVG inline</h1>
<svg width="180" height="100" viewBox="0 0 180 100">
<rect x="0" y="0" width="180" height="100" fill="#fef3c7"/>
<circle cx="48" cy="50" r="34" fill="#2563eb"/>
<rect x="98" y="18" width="64" height="64" fill="#16a34a"/>
</svg>
<p>apres svg</p>
</body></html>"""

P_DIALOG = """<html><head><title>Render3 dialogue</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:8px 0}
.note{background:#fef3c7;padding:6px;height:220px}
.grand{height:200px;background:#fecaca;padding:6px;margin:0}
</style></head><body>
<h1>dialogue Edge</h1>
<dialog id="dlgFerme"><div class="grand">ferme: ne doit pas apparaitre</div></dialog>
<dialog id="dlgOuvert" open><div class="note">dialogue ouvert</div></dialog>
<p id="apres">apres dialogue</p>
</body></html>"""

P_DIALOG_MODAL = """<html><head><title>Render3 dialogue modal</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:8px 0}
.note{background:#fef3c7;padding:6px;height:80px}
.grand{height:160px;background:#fecaca;padding:6px;margin:0}
dialog::backdrop{background:rgba(0,0,0,0.55)}
</style></head><body>
<h1>dialogue modal</h1>
<p id="etat">avant showModal</p>
<dialog id="dlgMod"><div class="note">dialogue modal ouvert</div></dialog>
<dialog id="dlgReste"><div class="grand">ferme: ne doit pas apparaitre</div></dialog>
<script>
var d=document.getElementById('dlgMod');
d.showModal();
console.log('modal open='+(d.getAttribute('open')!==null)+' modal='+d.getAttribute('data-wc-modal'));
</script>
</body></html>"""

P_IFRAME3 = """<html><head><title>Render3 iframe modal</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
p{margin:6px 0}
</style></head><body>
<h1>iframe modal</h1>
<iframe src="/child3.html" width="300" height="120"></iframe>
<p>apres iframe modal</p>
</body></html>"""

P_CHILD3 = """<html><head><title>Enfant modal</title><style>
body{margin:0;padding:8px;background:#fef9c3;color:#111827;font-size:14px}
.note{background:#dbeafe;padding:6px;height:50px}
</style></head><body>
<dialog id="cdlg"><div class="note">modal enfant</div></dialog>
<script>
var cd=document.getElementById('cdlg');
cd.showModal();
console.log('child modal='+cd.getAttribute('data-wc-modal')+' open='+(cd.getAttribute('open')!==null));
</script>
</body></html>"""

P_EDGE = """<html><head><title>Render3 details</title><style>
body{margin:0;padding:12px;background:#ffffff;color:#111827;font-size:15px}
h1{font-size:18px;margin:0 0 8px 0}
details{background:#f8fafc;border:1px solid #94a3b8;padding:6px;margin:8px 0}
summary{font-weight:bold;color:#0f6cbd}
.secret{background:#dcfce7;color:#166534;padding:8px;margin-top:6px}
</style></head><body>
<h1>details Edge</h1>
<details><summary>Plus d'informations</summary><div class="secret">contenu replie puis ouvert</div></details>
<p>fin de page</p>
</body></html>"""

PAGES = {
    "/iframe.html": P_IFRAME,
    "/child.html": P_CHILD,
    "/iframe2.html": P_IFRAME2,
    "/child2.html": P_CHILD2,
    "/canvas.html": P_CANVAS,
    "/svg.html": P_SVG,
    "/details.html": P_EDGE,
    "/dialog.html": P_DIALOG,
    "/dialog2.html": P_DIALOG_MODAL,
    "/iframe3.html": P_IFRAME3,
    "/child3.html": P_CHILD3,
}
REQS = []


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path.split("?")[0]
        REQS.append(path)
        try:
            with open(HTTPLOG, "a") as fh:
                fh.write(path + "\n")
        except OSError:
            pass
        body = PAGES.get(path)
        if body is None:
            self.send_response(404)
            self.end_headers()
            return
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
    with open(path, "rb") as fh:
        return fh.read().decode("utf-8", "replace")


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
        time.sleep(0.1)
    raise SystemExit("edge-render3: missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    iso = args[0] if args else os.path.join(ROOT, "windclone.iso")
    tag = "before" if BEFORE else "after"
    try:
        os.unlink(HTTPLOG)
    except OSError:
        pass
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edger3")
    log, monp, qmpp = ("/tmp/wc-edger3.log", "/tmp/wc-edger3-mon", "/tmp/wc-edger3-qmp")
    try:
        os.unlink(log)
    except OSError:
        pass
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
            time.sleep(0.1)
            mon.qmp.button("left", True)
            time.sleep(0.08)
            mon.qmp.button("left", False)
        pos[0], pos[1] = x, y
        time.sleep(0.12)

    def shot(name):
        path = os.path.join(ROOT, "captures", "render3-%s-%s.png" % (tag, name))
        qd._shot_png(mon, path)
        return path

    def goto(url, title):
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + url + "\n")
        wait_log(log, mark, r"browser: title " + re.escape(title), 60)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(0.8)
        return mark

    try:
        qd._wc_clean_desktop(mon, W, H)
        # ---- 1. iframe : document enfant reel ----
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/iframe.html\n" % base)
        wait_log(log, mark, r"browser: title Render3 iframe", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(0.8)
        shot("iframe")
        if BEFORE:
            got = from_mark(log, mark)
            print("before iframe: child log=%s" % bool(re.search(r"browser: iframe child", got)))
        else:
            wait_log(log, mark, r"browser: iframe child url=" + re.escape(base + "/child.html") +
                     r" bytes=\d+", 15)
            if "/child.html" not in REQS:
                raise SystemExit("edge-render3: serveur n'a pas recu /child.html")
            print("after iframe: document enfant charge et rendu")
        if os.environ.get("WC_RENDER3_ONLY") == "iframe":
            return

        # ---- 1b. iframe isole : JS separe, viewport separe, CSS scope ----
        mark = goto("/iframe2.html", "Render3 iframe isole")
        time.sleep(0.6)
        shot("iframe-isole")
        if BEFORE:
            got = from_mark(log, mark)
            print("before iframe isole: child console=%s js_fields=%s" %
                  (bool(re.search(r"js: console child", got)),
                   bool(re.search(r"browser: iframe child .* js=", got))))
        else:
            wait_log(log, mark, r"browser: iframe child url=" +
                     re.escape(base + "/child2.html") +
                     r" bytes=\d+ js=1 ok=1 err=0 vw=300 vh=120", 20)
            wait_log(log, mark, r"js: console child tag=CHILD parent=null vw=300x120", 20)
            wait_log(log, mark, r"js: console parent tag=PARENT child=null", 20)
            wait_log(log, mark, r"browser: iframe finish frames=1", 20)
            # Molette dans le cadre : le viewport enfant defile (scrollbox),
            # la page parente ne defile pas.
            markw = qd._log_size(log)
            hit = False
            for (xx, yy) in ((200, 230), (200, 210), (200, 250), (180, 270)):
                mon.move_to(OX + xx, OY + yy)
                time.sleep(0.3)
                for _ in range(3):
                    mon.wheel(1)
                    time.sleep(0.3)
                if re.search(r"browser: scrollbox 1 scroll=[1-9]\d* max=\d+",
                             from_mark(log, markw)):
                    hit = True
                    break
            if not hit:
                raise SystemExit("edge-render3: molette dans iframe non detectee")
            time.sleep(0.4)
            shot("iframe-isole-scroll")
            print("after iframe isole: JS separe, vw=300x120, scroll interne")
        if os.environ.get("WC_RENDER3_ONLY") == "iframe2":
            return

        # ---- 2. canvas 2D ----
        mark = goto("/canvas.html", "Render3 canvas")
        time.sleep(0.6)
        shot("canvas")
        mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
        line = mm[-1] if mm else ""
        print("canvas log: %s" % line[-120:])
        if not BEFORE and not re.search(r"\bcanvas=[1-9]", line):
            raise SystemExit("edge-render3: canvas 2D non rendu: %s" % line[-300:])

        # ---- 3. SVG inline ----
        mark = goto("/svg.html", "Render3 svg")
        if not BEFORE:
            wait_log(log, mark, r"gfx: svg inline 180x100", 15)
            wait_log(log, mark, r"\bsvg=1\b", 15)
        time.sleep(0.4)
        shot("svg")

        # ---- 4. ecart Edge : <details>/<summary> interactif ----
        mark = goto("/details.html", "Render3 details")
        shot("edge-details-avant")
        if BEFORE:
            got = from_mark(log, mark)
            print("before details: toggle log=%s" % bool(re.search(r"browser: details toggle", got)))
        else:
            markc = qd._log_size(log)
            hit = False
            for (xx, yy) in ((200, 156), (140, 156), (280, 156)):
                click(xx, yy)
                time.sleep(0.5)
                if re.search(r"browser: details toggle open=1", from_mark(log, markc)):
                    hit = True
                    break
            if not hit:
                raise SystemExit("edge-render3: clic sur summary non detecte")
            time.sleep(0.5)
            shot("edge-details")
            print("after details: clic summary ouvre le contenu")
        # ---- 5. ecart Edge : <dialog> ferme masque, ouvert en boite ----
        mark = goto("/dialog.html", "Render3 dialogue")
        time.sleep(0.5)
        shot("dialog")
        mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
        line = mm[-1] if mm else ""
        hm = re.search(r"\bh=(\d+)", line)
        hgt = int(hm.group(1)) if hm else -1
        print("dialog log: %s" % line[-160:])
        if BEFORE:
            print("before dialog: h=%d open=%s closed=%s" %
                  (hgt, bool(re.search(r"\bdialog=1\b", line)),
                   bool(re.search(r"\bdialogclosed=1\b", line))))
        else:
            if not re.search(r"\bdialog=1\b", line):
                raise SystemExit("edge-render3: dialogue ouvert non compte: %s" % line[-300:])
            if not re.search(r"\bdialogclosed=1\b", line):
                raise SystemExit("edge-render3: dialogue ferme non compte: %s" % line[-300:])
            # Seule la boite ouverte (note 220 px + padding) est mise en page :
            # la hauteur de page depasse le minimum de 290 px, le dialogue
            # ferme de 200 px n'ajoute rien.
            if hgt < 320:
                raise SystemExit("edge-render3: hauteur page avec dialogue ouvert = %d" % hgt)
            print("after dialog: h=%d, ferme masque, ouvert en boite" % hgt)
        # ---- 5b. showModal() + backdrop (dialogue modal) ----
        mark = goto("/dialog2.html", "Render3 dialogue modal")
        time.sleep(0.6)
        shot("dialog-modal")
        mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
        line = mm[-1] if mm else ""
        print("dialog modal log: %s" % line[-160:])
        if BEFORE:
            print("before dialog modal: modal=%s backdrop=%s" %
                  (bool(re.search(r"\bdialogmodal=1\b", line)),
                   bool(re.search(r"\bbackdrop=1\b", line))))
        else:
            wait_log(log, mark, r"js: console modal open=true modal=1", 15)
            if not re.search(r"\bdialogmodal=1\b", line):
                raise SystemExit("edge-render3: dialogue modal non compte: %s" % line[-300:])
            if not re.search(r"\bbackdrop=1\b", line):
                raise SystemExit("edge-render3: ::backdrop non applique: %s" % line[-300:])
            if not re.search(r"\bdialog=1\b", line) or not re.search(r"\bdialogclosed=1\b", line):
                raise SystemExit("edge-render3: compteurs dialogue modal: %s" % line[-300:])
            print("after dialog modal: showModal + backdrop, un seul dialogue ouvert")
        # ---- 5c. showModal() dans une iframe (document enfant isole) ----
        mark = goto("/iframe3.html", "Render3 iframe modal")
        time.sleep(0.6)
        shot("iframe-modal")
        mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
        line = mm[-1] if mm else ""
        if BEFORE:
            print("before iframe modal: child modal log=%s" %
                  bool(re.search(r"js: console child modal=", from_mark(log, mark))))
        else:
            wait_log(log, mark, r"browser: iframe child url=" +
                     re.escape(base + "/child3.html") +
                     r" bytes=\d+ js=1 ok=1 err=0 vw=300 vh=120", 20)
            wait_log(log, mark, r"js: console child modal=1 open=true", 15)
            wait_log(log, mark, r"browser: iframe finish frames=1", 20)
            if not re.search(r"\bdialogmodal=1\b", line):
                raise SystemExit("edge-render3: dialogue modal iframe non compte: %s" % line[-300:])
            print("after iframe modal: showModal enfant + backdrop")
        print("edge-render3 %s ok" % tag)
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        srv.shutdown()


if __name__ == "__main__":
    main()
