#!/usr/bin/env python3
"""Lot navigateur fidelite (0.1.724) : rendu et comportement en QEMU.

    python3 tools/tests/edge-fidelite.py [iso]

Pages servies par tools/net/wcweb.py :
  - fid.html : defilement horizontal (overflow-x:auto + barre), overflow
    hidden imbrique, @media reevalue apres redimensionnement de la fenetre,
    sticky (section + en-tete de tableau), @font-face TTF Silkscreen,
    images SVG / GIF anime / BMP, animation CSS @keyframes, grid areas +
    gap + flex-wrap ;
  - form.html : <select multiple> avec Ctrl+clic, validation HTML5
    (required, email, number min/max, pattern, :invalid, message au submit),
    <input type=file> avec choix reel dans le FS WindClone ;
  - https lourd : https://fr.wikipedia.org/wiki/Windows_11 (texte, images,
    tableaux) charge de bout en bout, capture et journal.
Captures : captures/edge-fidelite-*.png ; journal /tmp/wc-edgefidelite.log.
"""
import importlib.util
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ASSETS = os.path.join(HERE, "assets")
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

OX, OY = 164, 106          # fenetre navigateur frameless sur le bureau
WIN_W, WIN_H = 612, 368


def solid_bmp(w, h, rgb):
    """24-bit BMP bottom-up, the classic uncompressed Windows bitmap."""
    row = w * 3
    pad = (-row) % 4
    data = b""
    for _ in range(h):
        data += bytes((rgb[2], rgb[1], rgb[0])) * w + b"\x00" * pad
    size = 54 + len(data)
    hdr = struct.pack("<2sIHHI", b"BM", size, 0, 0, 54)
    dib = struct.pack("<IIIHHIIIIII", 40, w, h, 1, 24, 0, len(data), 2835, 2835, 0, 0)
    return hdr + dib + data


def lzw_clear_literals(indices):
    """GIF LZW stream that clears before every literal: valid and simple."""
    bits = 0
    nbits = 0
    out = bytearray()

    def emit(code):
        nonlocal bits, nbits
        bits |= code << nbits
        nbits += 3
        while nbits >= 8:
            out.append(bits & 0xFF)
            bits >>= 8
            nbits -= 8

    for idx in indices:
        emit(4)   # clear
        emit(idx)
    emit(5)       # end of information
    if nbits:
        out.append(bits & 0xFF)
    return bytes(out)


def anim_gif(frames, w, h, delay=25):
    """GIF89a with a 4-colour global table; each frame is a list of indices."""
    pal = bytes((255, 255, 255, 220, 38, 38, 22, 163, 74, 37, 99, 235))
    out = bytearray(b"GIF89a")
    out += struct.pack("<HHBBB", w, h, 0x80 | 0x01, 0, 0)  # GCT 4 colours
    out += pal
    for fr in frames:
        out += b"\x21\xF9\x04" + struct.pack("<BHB", 0, delay, 0) + b"\x00"
        out += b"," + struct.pack("<HHHHB", 0, 0, w, h, 0)
        out += bytes((2,))  # LZW minimum code size: 4 colours -> 2
        data = lzw_clear_literals(fr)
        for off in range(0, len(data), 255):
            chunk = data[off:off + 255]
            out += bytes((len(chunk),)) + chunk
        out += b"\x00"
    out += b";"
    return bytes(out)


SVG = (b'<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">'
       b'<rect width="32" height="32" fill="#7c3aed"/>'
       b'<circle cx="16" cy="16" r="10" fill="#fde047"/>'
       b'<rect x="12" y="12" width="8" height="8" fill="#0f172a"/></svg>')

FID = """<html><head><title>Fidelite rendu</title><style>
@font-face{font-family:"Silkscreen";src:url("/silkscreen.ttf")}
@keyframes pulse{from{opacity:0.25;transform:translateX(0px)}
  to{opacity:1;transform:translateX(60px)}}
body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}
.fixedtop{position:fixed;top:0;left:0;width:100%;height:20px;background:#0f6cbd;
  color:#ffffff;z-index:5;padding:2px}
.sec{height:90px;overflow-y:auto;border:1px solid #94a3b8;margin-top:24px;background:#ffffff}
.shead{position:sticky;top:0;background:#dbeafe;padding:2px;font-weight:bold}
table{border-collapse:collapse;width:95%}
th{position:sticky;top:20px;background:#fef3c7;text-align:left}
td,th{border:1px solid #94a3b8;padding:1px 4px}
h1{font-size:18px;margin:6px 0}
h1.tech{font-family:"Silkscreen";font-size:18px;color:#7c3aed}
.hbox{overflow-x:auto;width:190px;height:42px;border:1px solid #334155;
  margin-top:6px;background:#ffffff}
.hbox .inner{width:520px;height:26px;background:#16a34a;color:#ffffff;padding:2px}
.mid{display:inline-block;vertical-align:top;margin-left:10px}
.vhidden{overflow:hidden;width:160px;height:24px;border:1px solid #334155;
  margin-top:6px;background:#ffffff}
.vhidden .big{width:400px;height:70px;background:#dc2626;color:#ffffff}
.vscroll{overflow-y:scroll;width:150px;height:46px;border:1px solid #334155;
  margin-top:6px;background:#ffffff}
.vscroll .big{height:160px;background:#fde68a}
.anim{width:120px;height:22px;background:#f59e0b;margin-top:6px;
  animation:pulse 1s infinite}
.grid{display:grid;grid-template-columns:70px 70px 70px;
  grid-template-areas:"a b c" "d d e";gap:5px;width:230px;margin-top:6px}
.grid div{background:#e0f2fe;padding:2px}
.ga{grid-area:a}.gb{grid-area:b}.gc{grid-area:c}.gd{grid-area:d}.ge{grid-area:e}
.flex{display:flex;flex-wrap:wrap;gap:5px;width:200px;margin-top:6px}
.flex div{width:60px;height:18px;background:#fce7f3}
.mq{background:#ede9fe;margin-top:6px;padding:2px;color:#b91c1c}
@media (max-width:480px){.mq{background:#dcfce7;color:#15803d}
  .wideonly{display:none}}
.before-media{display:block}
@media (max-width:480px){.before-media{display:none}}
.tall{height:900px;background:#eef2ff;margin-top:8px;padding:4px}
</style></head><body>
<div class="fixedtop">barre fixe</div>
<div class="sec"><div class="shead">SECTION STICKY</div>
<table>
<tr><th>TH STICKY</th><th>Colonne B</th></tr>
<tr><td>ligne 1</td><td>valeur 1</td></tr>
<tr><td>ligne 2</td><td>valeur 2</td></tr>
<tr><td>ligne 3</td><td>valeur 3</td></tr>
<tr><td>ligne 4</td><td>valeur 4</td></tr>
<tr><td>ligne 5</td><td>valeur 5</td></tr>
<tr><td>ligne 6</td><td>valeur 6</td></tr>
<tr><td>ligne 7</td><td>valeur 7</td></tr>
<tr><td>ligne 8</td><td>valeur 8</td></tr>
<tr><td>ligne 9</td><td>valeur 9</td></tr>
</table></div>
<h1 class="tech">TTF REEL</h1>
<div><div class="hbox"><div class="inner">contenu large defilement horizontal</div></div>
<div class="mid"><div class="vhidden"><div class="big">cache</div></div>
<div class="vscroll"><div class="big">defil vertical</div></div></div></div>
<div class="anim"></div>
<div><div class="grid"><div class="ga">A</div><div class="gb">B</div>
<div class="gc">C</div><div class="gd">D large</div><div class="ge">E</div></div>
<div class="mid flex"><div>1</div><div>2</div><div>3</div><div>4</div>
<div>5</div><div>6</div></div></div>
<div class="mq">media reevalue <span class="wideonly">large</span></div>
<img src="/img.svg" width="28" height="28">
<img src="/anim.gif" width="32" height="32">
<img src="/pic.bmp" width="24" height="24">
<div class="tall">page longue pour le defilement et les sticky<br>
texte long de test pour le defilement vertical</div>
</body></html>"""

FORM = """<html><head><title>Formulaires HTML5</title><style>
body{margin:0;padding:8px;background:#f8fafc;color:#0f172a;font-size:12px}
div.row{margin-top:5px}
input:invalid{border:2px solid #dc2626;background:#fee2e2}
input:valid{border:2px solid #16a34a}
select[multiple]{width:150px}
</style></head><body>
<h1>Formulaire fidelite</h1>
<form method="get" action="/echo.html">
<div class="row">Email <input type="email" name="email" required placeholder="email"></div>
<div class="row">Age <input type="number" name="age" min="1" max="10" value="20"></div>
<div class="row">Code <input name="code" pattern="[A-Z]{2}-[0-9]{3}" value="xx"></div>
<div class="row">Tags <select name="tags" multiple size="3">
<option value="alpha" selected>Alpha</option>
<option value="beta">Beta</option>
<option value="gamma">Gamma</option>
</select></div>
<div class="row">Fichier <input type="file" name="fichier" required></div>
<div class="row"><input type="submit" value="Envoyer"></div>
</form>
</body></html>"""


def shot(mon, path):
    """Screendump stable : reessaie si la capture tombe pendant qu'une frame
    d'animation est en cours d'ecriture (fenetre encorevide, fond du chrome)."""
    import struct
    import zlib
    tmp = path + ".ppm"
    for _ in range(12):
        mon.shot(tmp)
        data = open(tmp, "rb").read()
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
        raw = data[pos:pos + w * h * 3]
        o = (280 * w + 300) * 3
        if raw[o:o + 3] != bytes((35, 39, 47)):
            rows = b"".join(b"\x00" + raw[y * w * 3:(y + 1) * w * 3] for y in range(h))
            def chunk(tag, payload):
                return (struct.pack(">I", len(payload)) + tag + payload +
                        struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))
            with open(path, "wb") as fh:
                fh.write(b"\x89PNG\r\n\x1a\n")
                fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
                fh.write(chunk(b"IDAT", zlib.compress(rows, 6)))
                fh.write(chunk(b"IEND", b""))
            os.remove(tmp)
            return
        time.sleep(0.15)
    qd._shot_png(mon, path)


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
    raise SystemExit("edge-fidelite: missing %r after %.0fs (mark=%d, tail: %s)"
                     % (pat, timeout, mark, lread(log)[-1200:]))


def free_port():
    """Un port libre sur l'hote, pour ne pas buter sur un 8080 deja pris."""
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def wait_port(port, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                return
        except OSError:
            time.sleep(0.1)
    raise SystemExit("edge-fidelite: wcweb n'ecoute pas sur le port %d" % port)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-fid-")
    with open(os.path.join(webdir, "fid.html"), "w") as fh:
        fh.write(FID)
    with open(os.path.join(webdir, "form.html"), "w") as fh:
        fh.write(FORM)
    with open(os.path.join(webdir, "echo.html"), "w") as fh:
        fh.write("<html><head><title>Echo recu</title></head><body><h1>Echo recu</h1></body></html>")
    shutil.copyfile(os.path.join(ASSETS, "silkscreen.ttf"),
                    os.path.join(webdir, "silkscreen.ttf"))
    with open(os.path.join(webdir, "img.svg"), "wb") as fh:
        fh.write(SVG)
    with open(os.path.join(webdir, "pic.bmp"), "wb") as fh:
        fh.write(solid_bmp(24, 24, (20, 120, 220)))
    dark = [2] * (32 * 32)
    red = [1] * (32 * 32)
    with open(os.path.join(webdir, "anim.gif"), "wb") as fh:
        fh.write(anim_gif([dark, red], 32, 32, 20))
    port = free_port()
    base = "http://10.0.2.2:%d" % port
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         str(port), webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    wait_port(port)
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("fidelite")
    log, monp, qmpp = ("/tmp/wc-edgefidelite.log", "/tmp/wc-fid-mon", "/tmp/wc-fid-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp, real_rtc=True)
    shots = os.path.join(ROOT, "captures")
    try:
        qd._wc_clean_desktop(mon, W, H)
        # Ouvrir le terminal par Win+R et attendre qu'il soit pret : sur un
        # hote charge, cliquer tout de suite la barre de titre tapait dans le
        # bureau et aucune commande navigateur ne partait.
        time.sleep(0.35)
        mark = qd._log_size(log)
        mon.qmp.chord("meta_l-r")
        wait_log(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("terminal")
        mon.key("ret")
        wait_log(log, mark, r"wm: terminal opened at", 40)
        time.sleep(0.4)
        # create a real file in the WindClone filesystem for the file picker
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "echo bonjour > /note.txt\n")
        wait_log(log, mark, r"shell: echo exited with 0", 20)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser %s/fid.html\n" % base)
        wait_log(log, mark, r"browser: title Fidelite rendu")
        wait_log(log, mark, r"gfx: font ok ttf 32220", 40)
        end = time.time() + 30
        anim_n = 0
        while time.time() < end:
            mm = re.findall(r"browser: gfx modern .*?anim=(\d+)", lread(log)[mark:])
            anim_n = max([int(x) for x in mm] or [0])
            if anim_n >= 1:
                break
            time.sleep(0.3)
        if anim_n < 1:
            raise SystemExit("edge-fidelite: animation CSS non active")
        wait_log(log, mark, r"gfx: gif anim frames=2", 40)
        time.sleep(1.0)
        shot(mon, os.path.join(shots, "edge-fidelite-1-rendu.png"))
        # media before resize (no viewport line yet = 612x368)
        before = lread(log)[mark:]
        mm = re.findall(r"browser: gfx modern .*?media=(\d+)/(\d+).*?scroll=(\d+)", before)
        print("    ok: fid.html rendu, media avant=%s" % ((mm[-1] if mm else "?"),))
        # sticky : molette dans la section scrollable (overflow-y:auto)
        mark = qd._log_size(log)
        mon.move_to(300, 300)
        time.sleep(0.25)
        for _ in range(8):
            mon.wheel(1)
            time.sleep(0.12)
        wait_log(log, mark, r"browser: scrollbox \d+ scroll=[1-9]\d* max=", 20)
        time.sleep(0.4)
        shot(mon, os.path.join(shots, "edge-fidelite-1b-sticky-section.png"))
        print("    ok: sticky section defilee")
        # overflow-x:auto : Shift+molette sur la boite large
        mark = qd._log_size(log)
        mon.move_to(300, 380)
        time.sleep(0.25)
        mon.qmp.key_event("shift", True)
        time.sleep(0.2)
        for _ in range(14):
            mon.wheel(1)
            time.sleep(0.1)
        mon.qmp.key_event("shift", False)
        wait_log(log, mark, r"browser: scrollbox \d+ hscroll=[1-9]\d* max=", 20)
        time.sleep(0.4)
        shot(mon, os.path.join(shots, "edge-fidelite-1c-hscroll.png"))
        print("    ok: defilement horizontal Shift+molette")
        # resoudre le media max-width:480 en reduisant la fenetre (poignee bas-droite)
        mark = qd._log_size(log)
        mon.drag(OX + WIN_W - 2, OY + WIN_H - 2, -170, -50)
        wait_log(log, mark, r"browser: viewport (\d+)x(\d+)", 20)
        wait_log(log, mark, r"browser: gfx modern .*media=2/2", 20)
        time.sleep(1.0)
        shot(mon, os.path.join(shots, "edge-fidelite-2-media-apres.png"))
        print("    ok: redimensionnement -> @media reevalue")
        # select multiple, validation et fichier
        mark = qd._log_size(log)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/form.html\n")
        wait_log(log, mark, r"browser: title Formulaires HTML5", 40)
        time.sleep(0.8)
        shot(mon, os.path.join(shots, "edge-fidelite-3-formulaire.png"))
        # input:invalid visuel: Email, Age (20 > max 10), Code (xx), Fichier
        # sont rouges a l'arrivee (capture ci-dessus).
        # 1) soumission invalide : email = bad -> message d'erreur + focus
        mark = qd._log_size(log)
        mon.click(300, 272)
        time.sleep(0.3)
        mon.type_text("bad")
        mon.key("ret")
        wait_log(log, mark, r"browser: form invalid field=email", 20)
        wait_log(log, mark, r"browser: form error adresse e-mail invalide", 20)
        time.sleep(0.5)
        shot(mon, os.path.join(shots, "edge-fidelite-4-form-invalide.png"))
        # 2) corriger les champs
        mon.click(300, 272)          # email
        time.sleep(0.2)
        for _ in range(3):
            mon.key("backspace")
        mon.type_text("a@b.fr")
        mon.click(300, 308)          # age
        time.sleep(0.2)
        for _ in range(2):
            mon.key("backspace")
        mon.type_text("5")
        mon.click(300, 344)          # code
        time.sleep(0.2)
        for _ in range(2):
            mon.key("backspace")
        mon.type_text("AB-123")
        time.sleep(0.3)
        # 3) select multiple : clic simple Beta, puis Ctrl+clic Gamma
        mark = qd._log_size(log)
        mon.click(320, 392)
        wait_log(log, mark, r"browser: select multi tags 1", 15)
        time.sleep(0.2)
        mon.qmp.key_event("ctrl", True)
        time.sleep(0.15)
        mon.click(320, 406)
        time.sleep(0.15)
        mon.qmp.key_event("ctrl", False)
        wait_log(log, mark, r"browser: select multi tags 2", 15)
        time.sleep(0.4)
        shot(mon, os.path.join(shots, "edge-fidelite-5-form-rempli.png"))
        # 4) input file : Tab jusqu'au champ Fichier puis Entree -> picker
        mon.key("tab")
        time.sleep(0.3)
        mon.key("ret")
        time.sleep(0.7)
        shot(mon, os.path.join(shots, "edge-fidelite-6-filepicker.png"))
        mark = qd._log_size(log)
        mon.click(320, 274)          # ligne note.txt du picker (files avant dirs)
        wait_log(log, mark, r"browser: file pick /note\.txt", 20)
        time.sleep(0.5)
        shot(mon, os.path.join(shots, "edge-fidelite-7-file-choisi.png"))
        # 5) Tab jusqu'a Envoyer puis Entree -> formulaire valide
        mark = qd._log_size(log)
        mon.key("tab")
        time.sleep(0.3)
        mon.key("ret")
        wait_log(log, mark, r"browser: form valid", 20)
        wait_log(log, mark, r"browser: form " + re.escape(base) +
                 r"/echo\.html\?.*tags=beta&tags=gamma&fichier=note\.txt", 20)
        wait_log(log, mark, r"browser: title Echo recu", 40)
        time.sleep(0.5)
        shot(mon, os.path.join(shots, "edge-fidelite-8-form-valide.png"))
        print("    ok: formulaire HTML5 valide, select multi beta+gamma, fichier note.txt")
        # 6) page https lourde : wikipedia Windows 11, texte/images/tableaux
        # Fenetre agrandie (poignee bas-droite) pour une largeur de lecture normale.
        mark = qd._log_size(log)
        mon.drag(OX + 440 - 2, OY + 316 - 2, 168, 50)
        wait_log(log, mark, r"browser: viewport 60\d+x36\d+", 20)
        time.sleep(0.5)
        url = "https://fr.wikipedia.org/wiki/Windows_11"
        m = None
        for attempt in range(3):
            mark = qd._log_size(log)
            mon.key("ctrl-l")
            time.sleep(0.4)
            mon.type_text(url + "\n")
            try:
                m = wait_log(log, mark, r"browser: title .*Windows", 90)
                break
            except SystemExit:
                time.sleep(2.0)
        if not m:
            raise SystemExit("edge-fidelite: wikipedia failed")
        wait_log(log, mark, r"browser: status url=https://fr\.wikipedia\.org/wiki/Windows_11 code=200", 20)
        time.sleep(4.0)
        shot(mon, os.path.join(shots, "edge-fidelite-9-https-wikipedia.png"))
        mark = qd._log_size(log)
        mon.move_to(250, 350)
        time.sleep(0.2)
        for _ in range(10):
            mon.wheel(1)
            time.sleep(0.25)
        # Le rebuild apres les deux feuilles CSS externes de Wikipedia prend
        # ~10 s de CPU invite (layout=8350) : 20 s de wall manquaient sous TCG.
        wait_log(log, mark, r"browser: wheel delta=\d+ down scroll=[1-9]", 60)
        time.sleep(0.6)
        shot(mon, os.path.join(shots, "edge-fidelite-10-https-wikipedia-scroll.png"))
        print("    ok: wikipedia https lourde chargee et defilee")
        print("EDGE FIDELITE TEST OK")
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
