#!/usr/bin/env python3
"""Images de fond CSS background-image: url(...) dans WindClone (lot 0.1.667).

    python3 tools/tests/edge-bgimage.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py :
  - .hero : background-image:url("/bg.png") + background-size:cover ;
  - .banner : raccourci background:#ffffff url('/bg.png') no-repeat center ;
  - un style en ligne background:url(/bg.png) no-repeat ;
  - .fallback : couleur seule (le repli couleur doit rester correct) ;
  - .tile : background-repeat:repeat + background-position:center (mosaique).
Le meme fichier bg.png (32x32) est demande une seule fois et peint sur les
quatre elements : attend le journal
`gfx: image ok 32x32 http://10.0.2.2:8080/bg.png` puis
`browser: gfx modern ... bgimg=4`.
Capture reelle : captures/edge-bgimage.png ; journal /tmp/wc-edgebg.log.
"""
import importlib.util
import os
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


def solid_png(w, h, rgb):
    """Build a valid 8-bit RGB PNG (solid colour) without external modules."""
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff))

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


PAGE = """<html><head><title>Page fonds CSS</title><style>
body{background:#f3f6fb;color:#111827;padding:10px}
h1{font-size:18px;color:#0f172a}
.hero{width:220px;height:56px;margin-top:8px;border-radius:8px;
  background-image:url("/bg.png");background-size:cover;
  background-color:#0f6cbd;color:#ffffff;padding:6px}
.banner{width:180px;height:32px;margin-top:8px;color:#111827;
  background:#ffffff url('/bg.png') no-repeat center}
.fallback{width:180px;height:32px;margin-top:8px;background-color:#065f46;color:#ffffff}
.tile{width:180px;height:40px;margin-top:8px;background-color:#ffffff;color:#111827;
  background-image:url("/bg.png");background-repeat:repeat;background-position:center}
</style></head><body><h1>Images de fond CSS</h1>
<div class="hero">cover</div>
<div class="banner">raccourci</div>
<div class="fallback">couleur seule</div>
<div style="width:120px;height:28px;margin-top:8px;background:url(/bg.png) no-repeat">inline</div>
<div class="tile">mosaique</div>
</body></html>"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgebg-")
    with open(os.path.join(webdir, "bg.html"), "w") as fh:
        fh.write(PAGE)
    with open(os.path.join(webdir, "bg.png"), "wb") as fh:
        fh.write(solid_png(32, 32, (20, 184, 166)))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = qd._fresh_disk("edgebg")
    log, monp, qmpp = ("/tmp/wc-edgebg.log", "/tmp/wc-edgebg-mon", "/tmp/wc-edgebg-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/bg.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Page fonds CSS", 90)
        qd._settings_wait_after(
            log, mark,
            r"gfx: image ok 32x32 http://10\.0\.2\.2:8080/bg\.png", 40)
        _, m = qd._settings_wait_after(
            log, mark, r"browser: gfx modern .*bgimg=([1-9]\d*)", 30)
        n = int(m.group(1))
        if n != 4:
            raise SystemExit("edge-bgimage: expected 4 background images, got %d" % n)
        time.sleep(0.8)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-bgimage.png"))
        print("    ok: edge-bgimage -> bg.png 32x32 charge, bgimg=%d" % n)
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
    print("EDGE BGIMAGE TEST OK")


if __name__ == "__main__":
    main()
