#!/usr/bin/env python3
"""Mise en page CSS des pages reelles (0.1.789) : flex-wrap + align-content,
sticky top/left + z-index, media queries px/em + cascade, srcset/sizes +
object-fit, tableaux (table-layout fixed, width, colspan/rowspan).

    python3 tools/tests/edge-css4.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py
(port 8085). Le journal doit montrer
`browser: gfx modern ... flexline=F aligncont=A ... media=M/T ...` avec
F >= 1, A >= 1, puis les compteurs `flexline= aligncont= stickyleft= srcset=
tablefix=` avec stickyleft >= 1, srcset >= 2, tablefix >= 1.
Captures : captures/edge-css4-top.png, -css.png, -fit.png, -mid.png, -bottom.png.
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

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


def make_png(path, w, h, fn):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            raw.extend(fn(x, y))
    def chunk(t, d):
        return (struct.pack(">I", len(d)) + t + d +
                struct.pack(">I", zlib.crc32(t + d) & 0xffffffff))
    data = (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw))) +
            chunk(b"IEND", b""))
    with open(path, "wb") as fh:
        fh.write(data)


FILLER = "".join("<p>Paragraphe %d : texte de remplissage pour defiler la "
                 "page et voir les en-tetes collants rester en place.</p>" % i
                 for i in range(1, 9))

PAGE = """<html><head><title>CSS4 WindClone</title><style>
body{margin:0;padding:8px;background:#f8fafc;color:#1f2937;font-size:13px}
h2{font-size:14px;margin:10px 0 4px 0}
.stick{position:sticky;top:0;background-color:#0f6cbd;color:#ffffff;
  padding:4px;margin:0 0 6px 0;z-index:5}
.stickl{position:sticky;left:6px;background-color:#fde68a;padding:3px;
  width:110px}
.wrapbox{display:flex;flex-wrap:wrap;align-content:space-between;
  height:150px;column-gap:8px;row-gap:4px;background-color:#e0f2fe;padding:6px}
.wrapbox div{width:118px;background-color:#38bdf8;color:#ffffff;padding:4px}
.wrapbox .tall{height:44px}
.wcol{display:flex;flex-direction:column;flex-wrap:wrap;height:70px;
  column-gap:6px;row-gap:4px;background-color:#f1f5f9;padding:4px;margin:6px 0}
.wcol div{width:96px;height:24px;background-color:#a78bfa;color:#ffffff}
.casc{background-color:#ef4444;color:#ffffff;padding:4px}
.casc{background-color:#22c55e}
.mq,.mq2{background-color:#ef4444;color:#ffffff;padding:4px}
@media (min-width: 40em){.mq{background-color:#22c55e}}
@media (max-width: 300px){.mq2{background-color:#000000}}
.fitbox{width:150px;height:110px;background-color:#fde68a;margin:4px 0}
.fitbox img{width:150px;height:110px;display:block;background-color:#fde68a}
.cover img{object-fit:cover}
.contain img{object-fit:contain}
.fill img{object-fit:fill}
table{border-collapse:collapse;margin:4px 0;background-color:#ffffff}
th,td{border:1px solid #475569;padding:3px}
.tf{table-layout:fixed;width:470px}
.tf th{background-color:#bfdbfe}
.ta{width:470px}
.ta th{background-color:#bbf7d0}
.zbox{position:relative;height:46px;margin:4px 0}
.zbox div{position:absolute;width:150px;height:30px;padding:3px}
.zback{left:6px;top:4px;background-color:#fca5a5;z-index:1}
.zfront{left:50px;top:12px;background-color:#86efac;z-index:3}
.zunder{left:30px;top:0;background-color:#c4b5fd;z-index:-1}
</style></head><body>
<div class="stick">En-tete sticky (top: 0, z-index: 5)</div>
<h2>flex-wrap + align-content: space-between (2 lignes)</h2>
<div class="wrapbox">
<div>un</div><div class="tall">deux haut</div><div>trois</div>
<div>quatre</div><div class="tall">cinq haut</div><div>six</div>
<div>sept</div><div>huit</div></div>
<h2>flex-wrap en colonne (2 colonnes)</h2>
<div class="wcol"><div>c1</div><div>c2</div><div>c3</div><div>c4</div>
<div>c5</div></div>
<h2>Cascade, media query px/em, sticky left, z-index</h2>
<p class="casc">Cascade : la derniere regle gagne (vert)</p>
<p class="mq">Media min-width 40em (520px) : doit etre vert</p>
<p class="mq2">Media max-width 300px : doit rester rouge</p>
<div class="stickl">sticky left</div>
<div class="zbox"><div class="zback">z 1</div><div class="zfront">z 3 dessus</div>
<div class="zunder">z -1 dessous</div></div>
<h2>srcset + sizes et object-fit</h2>
<img src="/small.png" srcset="/small.png 40w, /big.png 400w" sizes="150px"
  width="150" height="70">
<div class="fitbox cover"><img src="/big.png" alt="cover"></div>
<div class="fitbox contain"><img src="/big.png" alt="contain"></div>
<div class="fitbox fill"><img src="/big.png" alt="fill"></div>
<h2>Tableaux : table-layout fixed, largeurs, colspan/rowspan</h2>
<table class="tf">
<tr><th width="120">Col 120px</th><th width="25%%">Col 25%%</th><th>Reste</th></tr>
<tr><td>a1</td><td>b1</td><td>c1</td></tr>
<tr><td>a2</td><td colspan="2">b2 + c2 fusionnes</td></tr>
<tr><td rowspan="2">a3</td><td>b3</td><td>c3</td></tr>
<tr><td>b4</td><td>c4</td></tr>
</table>
<table class="ta">
<tr><th>Petit</th><th>Colonne tres large avec du texte</th><th>Moyen</th></tr>
<tr><td>1</td><td>contenu long qui pese plus lourd</td><td>3</td></tr>
</table>
<h2>Defilement (sticky reste en haut)</h2>
%s
<p>Bas de page CSS4.</p>
</body></html>""" % FILLER


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgecss4-")
    with open(os.path.join(webdir, "css4.html"), "w") as fh:
        fh.write(PAGE)
    make_png(os.path.join(webdir, "small.png"), 40, 20,
             lambda x, y: (220, 40, 40))
    make_png(os.path.join(webdir, "big.png"), 400, 200,
             lambda x, y: (30, 160, 80) if x < 200 else (240, 140, 30))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8085", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgcss4")
    log, monp, qmpp = ("/tmp/wc-edgecss4.log", "/tmp/wc-edgecss4-mon",
                       "/tmp/wc-edgecss4-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 173, 112
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8085/css4.html\n")
        qd._settings_wait_after(log, mark, r"browser: title CSS4 WindClone", 90)
        qd._settings_wait_after(log, mark, r"browser: gfx modern flex=\d+/\d+", 60)
        pat = (r"browser: gfx modern [^\n]*media=(\d+)/(\d+)[^\n]*"
               r"items=\d+ h=(\d+)[^\n]*flexline=(\d+) aligncont=(\d+) "
               r"stickyleft=(\d+) srcset=(\d+) tablefix=(\d+)")
        def parse(mm_):
            return (int(mm_.group(3)), int(mm_.group(1)), int(mm_.group(2)),
                    int(mm_.group(4)), int(mm_.group(5)), int(mm_.group(6)),
                    int(mm_.group(7)), int(mm_.group(8)))
        _, m = qd._settings_wait_after(log, mark, pat, 60)
        ph, mm, mt, fl, ac, sl, ss, tf = parse(m)
        deadline = time.time() + 25
        while (fl < 1 or ac < 1 or sl < 1 or ss < 2 or tf < 1) and time.time() < deadline:
            time.sleep(1.0)
            _, m = qd._settings_wait_after(log, mark, pat, 5)
            ph, mm, mt, fl, ac, sl, ss, tf = parse(m)
        if ph < 500:
            raise SystemExit("edge-css4: expected page height >= 500, got %d" % ph)
        if fl < 1:
            raise SystemExit("edge-css4: expected flexline>=1, got %d" % fl)
        if ac < 1:
            raise SystemExit("edge-css4: expected aligncont>=1, got %d" % ac)
        if sl < 1:
            raise SystemExit("edge-css4: expected stickyleft>=1, got %d" % sl)
        if ss < 2:
            raise SystemExit("edge-css4: expected srcset>=2, got %d" % ss)
        if tf < 1:
            raise SystemExit("edge-css4: expected tablefix>=1, got %d" % tf)
        if mt < 2 or mm < 1:
            raise SystemExit("edge-css4: expected media matched>=1, got %d/%d" % (mm, mt))
        # object-fit n'est compte qu'une fois les images chargees (cover,
        # contain, fill) : attendre le rebuild qui les applique.
        qd._settings_wait_after(log, mark,
                                r"browser: gfx modern [^\n]* objfit=[1-9]\d*", 30)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css4-top.png"))

        bx, by = OX + 34, OY + 78
        mon.move_to(bx + 520, by + 120)
        time.sleep(0.3)
        for _ in range(5):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css4-css.png"))
        for _ in range(5):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css4-fit.png"))
        for _ in range(5):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css4-mid.png"))
        for _ in range(16):
            mon.wheel(1)
            time.sleep(0.12)
        time.sleep(0.8)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-css4-bottom.png"))

        txt = open(log, errors="replace").read()[mark:]
        lm = re.findall(r"browser: gfx modern [^\n]* flexline=(\d+) aligncont=(\d+) "
                        r"stickyleft=(\d+) srcset=(\d+) tablefix=(\d+)", txt)
        if not lm:
            raise SystemExit("edge-css4: new counters missing from the log")
        print("    ok: edge-css4 -> h=%d media=%d/%d flexline=%d aligncont=%d "
              "stickyleft=%d srcset=%d tablefix=%d"
              % (ph, mm, mt, fl, ac, sl, ss, tf))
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
    print("EDGE CSS4 TEST OK")


if __name__ == "__main__":
    main()
