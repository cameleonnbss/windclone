#!/usr/bin/env python3
"""Lot navigateur 0.1.859 : :checked reel, @supports correct, SVG inline,
double-clic sur la zone vide de la bande d'onglets.

    WC_RENDER2_BEFORE=1 python3 tools/tests/edge-render2.py <iso-0.1.858>
    python3 tools/tests/edge-render2.py <iso-0.1.859>

Captures : captures/render2-{before,after}-{checked,supports,svg,edge}.png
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
BEFORE = bool(os.environ.get("WC_RENDER2_BEFORE"))

P_CHECKED = """<html><head><title>Render2 checked</title><style>
body{margin:0;padding:14px;background:#ffffff;color:#111827;font-size:15px}
p{margin:0 0 10px 0}
label{display:block;margin:14px 0}
input[type=checkbox]{width:20px;height:20px}
.box{display:inline-block;padding:5px 10px;background:#e5e7eb;color:#111827;margin-left:8px}
#c1:checked + .box{background:#16a34a;color:#ffffff}
#r1:checked + .box{background:#7c3aed;color:#ffffff}
</style></head><body>
<p>:checked reel</p>
<label><input type="checkbox" id="c1" name="c1"><span class="box">case A</span></label>
<label><input type="radio" id="r1" name="r" checked><span class="box">radio coche</span></label>
</body></html>"""

P_SUPPORTS = """<html><head><title>Render2 supports</title><style>
body{margin:0;padding:14px;background:#ffffff;color:#111827;font-size:15px}
p{margin:0 0 10px 0}
.ok,.bad,.neg,.combo,.combo2{padding:8px;margin:6px 0;color:#ffffff}
.ok{display:none;background:#16a34a}
.bad{display:none;background:#dc2626}
.combo{display:none;background:#f59e0b}
.combo2{display:none;background:#2563eb}
@supports (display:grid) { .ok{display:block} }
@supports (display:nonsense) { .bad{display:block} }
@supports (not (display:nonsense)) { .combo2{display:block} }
@supports ((display:flex) and (position:sticky)) or (display:nonsense) { .combo{display:block} }
</style></head><body>
<p>@supports</p>
<div class="ok">display grid supporte</div>
<div class="bad">display nonsense refuse</div>
<div class="combo2">not nonsense vrai</div>
<div class="combo">flex et sticky</div>
</body></html>"""

P_SVG = """<html><head><title>Render2 svg</title><style>
body{margin:0;padding:14px;background:#ffffff;color:#111827;font-size:15px}
p{margin:0 0 10px 0}
</style></head><body>
<p>SVG inline</p>
<svg width="170" height="100" viewBox="0 0 170 100">
<rect x="0" y="0" width="170" height="100" fill="#dbeafe"/>
<circle cx="45" cy="50" r="32" fill="#16a34a"/>
<rect x="90" y="20" width="60" height="60" fill="#f97316"/>
</svg>
<p>texte apres svg</p>
</body></html>"""

PAGES = {
    "/checked.html": P_CHECKED,
    "/supports.html": P_SUPPORTS,
    "/svg.html": P_SVG,
}


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        body = PAGES.get(self.path.split("?")[0])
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
    raise SystemExit("edge-render2: missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    iso = args[0] if args else os.path.join(ROOT, "windclone.iso")
    tag = "before" if BEFORE else "after"
    srv = Server(("0.0.0.0", PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edger2")
    log, monp, qmpp = ("/tmp/wc-edger2.log", "/tmp/wc-edger2-mon", "/tmp/wc-edger2-qmp")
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
        path = os.path.join(ROOT, "captures", "render2-%s-%s.png" % (tag, name))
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
        # ---- 1. :checked ----
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/checked.html\n" % base)
        wait_log(log, mark, r"browser: title Render2 checked", 90)
        wait_log(log, mark, r"browser: gfx modern", 60)
        time.sleep(0.8)
        shot("checked-avant-clic")
        line0 = re.search(r"browser: gfx modern ([^\n]+)", from_mark(log, mark)).group(1)
        if BEFORE:
            print("before checked: %s" % line0)
        else:
            if not re.search(r"\bchecked=[1-9]\d*", line0):
                raise SystemExit("edge-render2: :checked initial absent: %r" % line0)
        # find and click the checkbox field near the top-left of the page
        markc = qd._log_size(log)
        hit = False
        for yy in range(138, 172, 6):
            for xx in range(44, 96, 6):
                click(xx, yy)
                time.sleep(0.15)
                if re.search(r"browser: checked field=c1 value=1", from_mark(log, markc)):
                    hit = True
                    break
            if hit:
                break
        if hit:
            time.sleep(0.5)
            line1 = ""
            end = time.time() + 8
            while time.time() < end:
                mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
                line1 = mm[-1] if mm else ""
                if mm and re.search(r"\bchecked=[2-9]", line1):
                    break
                time.sleep(0.15)
            print("after click checked: %s" % line1)
            if not BEFORE and not re.search(r"\bchecked=[2-9]", line1):
                raise SystemExit("edge-render2: :checked style not rebuilt: %r" % line1)
        elif not BEFORE:
            raise SystemExit("edge-render2: checkbox c1 not clickable")
        else:
            print("before checked: click field not journaled (attendu avant correctif)")
        shot("checked")

        # ---- 2. @supports ----
        mark = goto("/supports.html", "Render2 supports")
        shot("supports")
        line = re.search(r"browser: gfx modern ([^\n]+)", from_mark(log, mark)).group(1)
        print("supports: %s" % line)
        if not BEFORE:
            wait_log(log, mark, r"supports=3/4", 10)

        # ---- 3. SVG inline ----
        mark = goto("/svg.html", "Render2 svg")
        if not BEFORE:
            wait_log(log, mark, r"gfx: svg inline 170x100", 15)
            wait_log(log, mark, r"\bsvg=1\b", 15)
        time.sleep(0.4)
        shot("svg")
        mm = re.findall(r"browser: gfx modern ([^\n]+)", from_mark(log, mark))
        print("svg: %s" % (mm[-1] if mm else "aucune ligne"))

        # ---- 4. ecart Edge : double-clic zone vide de la bande d'onglets ----
        mark = goto("/checked.html", "Render2 checked")
        shot("edge-avant")
        marke = qd._log_size(log)
        mon.double_click(OX + 300, OY + 12)
        time.sleep(1.5)
        shot("edge")
        got = from_mark(log, marke)
        if BEFORE:
            print("before dblclick: log=%r" % got.strip()[-120:])
        else:
            wait_log(log, marke, r"browser: tab strip dblclick", 10)
            wait_log(log, marke, r"browser: tab new 2/2", 10)
            print("after dblclick: nouvel onglet 2/2")
        print("edge-render2 %s ok" % tag)
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        srv.shutdown()


if __name__ == "__main__":
    main()
