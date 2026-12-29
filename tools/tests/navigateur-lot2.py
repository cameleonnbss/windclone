#!/usr/bin/env python3
"""Lot navigateur 0.1.764 : scenarios reels en QEMU.

    python3 tools/tests/navigateur-lot2.py [iso]

Verifie sur l'ISO finale :
  - image AVIF decodee (pic.avif 64x48, pixels verts visibles) ;
  - page HTML > 1 Mio lue en entier (limite 4 Mio) ;
  - script JS inline > 1,5 Mio execute (limite 4 Mio) ;
  - sticky section + en-tete de tableau visibles ensemble dans la meme boite ;
  - Ctrl+F avec surlignage jaune des occurrences ;
  - mute par site persistant (onglet muet + restauration sur meme hote) ;
  - zoom Ctrl+molette par site (110 %, restaure sur navigation, Ctrl+0).
Captures : captures/navigateur-lot2-*.png ; journal /tmp/wc-navigateur-lot2.log.
"""
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ASSETS = os.path.join(HERE, "assets")
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

OX, OY = 164, 106
WIN_W, WIN_H = 612, 368
BODY_Y = 78

AVIF_HTML = """<html><head><title>Image AVIF</title><style>
body{margin:0;padding:0;background:#ffffff}
img{display:block}
p{margin:4px;font-family:sans-serif;font-size:12px}
</style></head><body><img src="/pic.avif" width="64" height="48">
<p>Image AVIF decodee</p></body></html>"""

STICKY_HTML = """<html><head><title>Sticky cumule</title><style>
body{margin:0;padding:8px;background:#ffffff;font-family:sans-serif;font-size:11px}
.box{height:84px;width:300px;overflow-y:auto;border:1px solid #94a3b8;
  margin-top:16px;background:#ffffff}
.shead{position:sticky;top:0;height:16px;background:#dbeafe;font-weight:bold;padding:2px}
table{border-collapse:collapse;width:280px}
th{position:sticky;top:20px;height:16px;background:#fef3c7;text-align:left}
td,th{border:1px solid #94a3b8;padding:1px 4px}
td{height:24px}
</style></head><body>
<div class="box"><div class="shead">SECTION STICKY</div>
<table><tr><th>TH STICKY</th><th>Colonne B</th></tr>
<tr><td>ligne 1</td><td>valeur 1</td></tr>
<tr><td>ligne 2</td><td>valeur 2</td></tr>
<tr><td>ligne 3</td><td>valeur 3</td></tr>
<tr><td>ligne 4</td><td>valeur 4</td></tr>
<tr><td>ligne 5</td><td>valeur 5</td></tr>
<tr><td>ligne 6</td><td>valeur 6</td></tr>
<tr><td>ligne 7</td><td>valeur 7</td></tr>
<tr><td>ligne 8</td><td>valeur 8</td></tr>
</table></div></body></html>"""

FIND_HTML = """<html><head><title>Recherche surlignee</title><style>
body{margin:0;padding:8px;background:#ffffff;font-family:sans-serif;font-size:14px}
</style></head><body>
<h1>Recherche dans la page</h1>
<p>demo un demo deux DEMO trois</p><p>autre demo quatre</p>
<p>rien ici sans le motif</p></body></html>"""

SECOND_HTML = """<html><head><title>Page Deux Lot2</title><style>
body{margin:0;padding:8px;background:#ffffff;font-family:sans-serif;font-size:13px}
</style></head><body><h1>Page Deux Lot2</h1><p>Navigation meme hote.</p>
</body></html>"""


def parse_ppm(data):
    pos = 0
    toks = []
    while len(toks) < 4:
        while data[pos:pos + 1] in b" \t\r\n":
            pos += 1
        if data[pos:pos + 1] == b"#":
            while data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        st = pos
        while data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        toks.append(data[st:pos])
    w, h = int(toks[1]), int(toks[2])
    pos += 1
    return w, h, data[pos:pos + w * h * 3]


def grab(mon, path):
    tmp = path + ".ppm"
    for _ in range(15):
        mon.shot(tmp)
        data = open(tmp, "rb").read()
        w, h, raw = parse_ppm(data)
        o = (250 * w + 400) * 3
        if raw[o:o + 3] == bytes((35, 39, 47)):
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
    raise SystemExit("navigateur-lot2: capture instable")


def count_color(w, h, raw, rgb, tol=2, box=None):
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


def lread(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""


def wait_log(log, mark, pat, timeout=90.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(lread(log)[mark:])
        if m:
            return m
        time.sleep(0.3)
    raise SystemExit("navigateur-lot2: missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))


def nav(mon, log, url, title_pat, timeout=90):
    mark = qd._log_size(log)
    mon.key("ctrl-l")
    time.sleep(0.3)
    mon.type_text(url + "\n")
    wait_log(log, mark, r"browser: title " + title_pat, timeout)
    wait_log(log, mark, r"browser: status url=" +
             re.escape(url) + r" code=200", 20)
    time.sleep(0.6)
    return mark


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-lot2-")
    with open(os.path.join(webdir, "avif.html"), "w") as fh:
        fh.write(AVIF_HTML)
    with open(os.path.join(webdir, "sticky.html"), "w") as fh:
        fh.write(STICKY_HTML)
    with open(os.path.join(webdir, "find.html"), "w") as fh:
        fh.write(FIND_HTML)
    with open(os.path.join(webdir, "second.html"), "w") as fh:
        fh.write(SECOND_HTML)
    # > 1 Mio HTML : contenu visible + commentaire long pour depasser l'ancienne
    # limite de 1 Mio sans ralentir la mise en page.
    big = ["<html><head><title>Gros HTML</title></head><body>"
           "<h1>Gros HTML 1,2 Mo</h1>"]
    for i in range(300):
        big.append("<p>Paragraphe %d de la grosse page HTML WindClone.</p>" % i)
    big.append("<p>Debut commentaire long</p><!--" + ("x" * 1150000) + "-->")
    big.append("<p>Fin gros HTML</p></body></html>")
    with open(os.path.join(webdir, "big.html"), "w") as fh:
        fh.write("".join(big))
    # > 1,5 Mio de script inline : commentaire long puis code executé.
    script = "/*" + ("x" * 1700000) + "*/console.log('gros script execute');"
    with open(os.path.join(webdir, "bigscript.html"), "w") as fh:
        fh.write("<html><head><title>Gros script</title></head><body>"
                 "<h1>Gros script JS</h1><script>" + script +
                 "</script><p>Fin gros script</p></body></html>")
    shutil.copyfile(os.path.join(ASSETS, "pic.avif"),
                    os.path.join(webdir, "pic.avif"))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    shots = os.path.join(ROOT, "captures")
    disk = qd._fresh_disk("lot2")
    log, monp, qmpp = ("/tmp/wc-navigateur-lot2.log",
                       "/tmp/wc-lot2-mon", "/tmp/wc-lot2-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp, real_rtc=True)
    box = (OX, OY + BODY_Y, OX + WIN_W, OY + WIN_H)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H,
                         "browser http://10.0.2.2:8080/avif.html\n")
        wait_log(log, mark, r"browser: title Image AVIF")
        wait_log(log, mark, r"gfx: image ok 64x48 http://10\.0\.2\.2:8080/pic\.avif", 30)
        time.sleep(0.5)
        w, h, raw = grab(mon, os.path.join(shots, "navigateur-lot2-1-avif.png"))
        n = count_color(w, h, raw, (12, 143, 76), 8, box)
        if n < 800:
            raise SystemExit("navigateur-lot2: AVIF vert visible seulement %d px" % n)
        print("    ok: AVIF decode 64x48, %d pixels verts visibles" % n)

        # Page HTML > 1 Mio (ancienne limite 1 048 576)
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("http://10.0.2.2:8080/big.html\n")
        wait_log(log, mark, r"browser: title Gros HTML", 60)
        m = wait_log(log, mark,
                     r"browser: status url=http://10\.0\.2\.2:8080/big\.html code=200 bytes=(\d+)", 20)
        nbytes = int(m.group(1))
        if nbytes <= 1048576:
            raise SystemExit("navigateur-lot2: big.html trop petit %d" % nbytes)
        wait_log(log, mark, r"browser: gfx modern .*nodes=", 20)
        time.sleep(0.4)
        grab(mon, os.path.join(shots, "navigateur-lot2-2-big-html.png"))
        print("    ok: grosse page HTML lue %d octets (> 1 Mio)" % nbytes)

        # Script inline > 1,5 Mio (ancienne limite 1 572 864)
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("http://10.0.2.2:8080/bigscript.html\n")
        wait_log(log, mark, r"browser: title Gros script", 60)
        m = wait_log(log, mark,
                     r"browser: status url=http://10\.0\.2\.2:8080/bigscript\.html code=200 bytes=(\d+)", 20)
        b = int(m.group(1))
        if b <= 1572864:
            raise SystemExit("navigateur-lot2: bigscript.html trop petit %d" % b)
        wait_log(log, mark, r"js: console gros script execute", 30)
        wait_log(log, mark, r"js: scripts=1 ok=1 erreurs=0", 20)
        time.sleep(0.4)
        grab(mon, os.path.join(shots, "navigateur-lot2-3-big-script.png"))
        print("    ok: script inline de %d octets execute" % b)

        # Ctrl+F surlignage dans le rendu moderne
        mark = nav(mon, log, "http://10.0.2.2:8080/find.html", "Recherche surlignee")
        mon.key("ctrl-f")
        wait_log(log, mark, r"browser: find open", 20)
        mon.type_text("demo")
        m = wait_log(log, mark, r"browser: find query demo matches (\d+)", 30)
        if int(m.group(1)) < 4:
            raise SystemExit("navigateur-lot2: find matches %s" % m.group(1))
        time.sleep(0.5)
        w, h, raw = grab(mon, os.path.join(shots, "navigateur-lot2-4-find-highlight.png"))
        ny = count_color(w, h, raw, (253, 224, 71), 2, box)
        if ny < 80:
            raise SystemExit("navigateur-lot2: surlignage jaune seulement %d px" % ny)
        mon.key("esc")
        wait_log(log, mark, r"browser: find close", 20)
        print("    ok: Ctrl+F %s matches, surlignage jaune %d px" % (m.group(1), ny))

        # Sticky section + en-tete de tableau dans la meme boite
        mark = nav(mon, log, "http://10.0.2.2:8080/sticky.html", "Sticky cumule")
        mon.move_to(280, 240)
        time.sleep(0.25)
        for _ in range(10):
            mon.wheel(1)
            time.sleep(0.12)
        wait_log(log, mark, r"browser: scrollbox \d+ scroll=[1-9]\d* max=", 20)
        time.sleep(0.5)
        w, h, raw = grab(mon, os.path.join(shots, "navigateur-lot2-5-sticky.png"))
        nb = count_color(w, h, raw, (219, 234, 254), 2, box)
        ny = count_color(w, h, raw, (254, 243, 199), 2, box)
        if nb < 1200 or ny < 1200:
            raise SystemExit("navigateur-lot2: sticky bleu=%d jaune=%d" % (nb, ny))
        print("    ok: sticky section+table visibles bleu=%d px jaune=%d px" % (nb, ny))

        # Mute par site persistant
        mark = qd._log_size(log)
        mon.right_click(210, 111)
        wait_log(log, mark, r"browser: tab context 1", 20)
        wait_log(log, mark, r"browser: tab menu open ", 20)
        time.sleep(0.3)
        grab(mon, os.path.join(shots, "navigateur-lot2-6-menu-onglet.png"))
        mon.click(230, 141)
        wait_log(log, mark, r"browser: tab mute 1 on", 20)
        m = wait_log(log, mark,
                     r"browser: mute site 10\.0\.2\.2:8080 on", 20)
        mark2 = nav(mon, log, "http://10.0.2.2:8080/second.html", "Page Deux Lot2")
        wait_log(log, mark2, r"browser: mute restored 10\.0\.2\.2:8080", 20)
        time.sleep(0.4)
        grab(mon, os.path.join(shots, "navigateur-lot2-7-mute-restaure.png"))
        # retablir le son pour que l'etat ne reste pas coupe
        mark = qd._log_size(log)
        mon.right_click(210, 111)
        wait_log(log, mark, r"browser: tab context 1", 20)
        wait_log(log, mark, r"browser: tab menu open ", 20)
        time.sleep(0.25)
        mon.click(230, 141)
        wait_log(log, mark, r"browser: tab mute 1 off", 20)
        wait_log(log, mark, r"browser: mute site 10\.0\.2\.2:8080 off", 20)
        print("    ok: mute par site actif puis restaure sur navigation, retabli")

        # Zoom Ctrl+molette par site
        mark = qd._log_size(log)
        mon.move_to(300, 300)
        time.sleep(0.2)
        mon.qmp.key_event("ctrl", True)
        time.sleep(0.2)
        mon.wheel(-1)   # molette vers le haut = zoom avant
        wait_log(log, mark, r"browser: zoom 110%", 20)
        wait_log(log, mark, r"browser: zoom site 10\.0\.2\.2:8080 110%", 20)
        mon.qmp.key_event("ctrl", False)
        time.sleep(0.4)
        grab(mon, os.path.join(shots, "navigateur-lot2-8-zoom-110.png"))
        mark2 = nav(mon, log, "http://10.0.2.2:8080/sticky.html", "Sticky cumule")
        wait_log(log, mark2,
                 r"browser: zoom restored 10\.0\.2\.2:8080 110%", 20)
        mon.key("ctrl-0")
        wait_log(log, mark2, r"browser: zoom 100%", 20)
        wait_log(log, mark2,
                 r"browser: zoom site 10\.0\.2\.2:8080 100%", 20)
        mark3 = nav(mon, log, "http://10.0.2.2:8080/second.html", "Page Deux Lot2")
        wait_log(log, mark3,
                 r"browser: zoom restored 10\.0\.2\.2:8080 100%", 20)
        print("    ok: Ctrl+molette 110% persiste par site, Ctrl+0 retablit 100%")
        shutil.copyfile(log, os.path.join(shots, "navigateur-lot2.log"))
        print("NAVIGATEUR LOT2 TEST OK")
    finally:
        qd._wc_close(proc, mon)
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)


if __name__ == "__main__":
    main()
