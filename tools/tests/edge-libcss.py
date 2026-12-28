#!/usr/bin/env python3
"""Passerelle libcss : min-height, z-index, list-style, monospace, bordures (lot 0.1.669).

    python3 tools/tests/edge-libcss.py [iso]

Boote l'ISO, ouvre le navigateur sur une page servie par tools/net/wcweb.py
(port 8081) avec une feuille externe /app.css et un bloc <style> :
  - .spacer : min-height:420px (feuille externe) ;
  - ul.plain : list-style-type:none (feuille externe, herite par les <li>) ;
  - .mono : font-family:"Consolas","Courier New",monospace ;
  - .stack : position:relative + z-index:5 / z-index:1 sur deux enfants absolus ;
  - .card : border-bottom:3px solid (aucune bordure sur les autres cotes).
Attend le journal
`browser: gfx modern ... css=libcss sheets=3 ... h=<hauteur>` avec h >= 400 :
sans le min-height venu de libcss la page ferait environ 180 px.
Capture reelle : captures/edge-libcss.png ; journal /tmp/wc-edgelibcss.log.
"""
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PAGE = """<html><head><title>Page libcss</title>
<link rel="stylesheet" href="/app.css">
<style>
body{background:#f3f6fb;color:#111827;padding:10px}
h1{font-size:18px;color:#0f172a}
</style></head><body><h1>Passerelle libcss</h1>
<div class="spacer"></div>
<ul class="plain"><li>un</li><li>deux</li><li>trois</li></ul>
<p class="mono">code 01 02 03</p>
<div class="stack">
  <div class="badge">z-index 5</div>
  <div class="below">z-index 1</div>
</div>
<div class="card">bordure basse 3 px</div>
</body></html>"""

SHEET = """.spacer { min-height: 420px; }
ul.plain { list-style-type: none; margin: 0; padding-left: 0; }
.mono { font-family: "Consolas", "Courier New", monospace; font-size: 13px; }
.stack { position: relative; height: 34px; margin-top: 8px; }
.stack .badge { position: absolute; left: 8px; top: 0; z-index: 5;
  background-color: #0f6cbd; color: #ffffff; width: 120px; height: 20px; }
.stack .below { position: absolute; left: 0; top: 6px; z-index: 1;
  background-color: #d97706; width: 150px; height: 20px; }
.card { border-bottom: 3px solid #065f46; background-color: #ffffff;
  padding: 4px; margin-top: 8px; }
"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-edgelibcss-")
    with open(os.path.join(webdir, "css.html"), "w") as fh:
        fh.write(PAGE)
    with open(os.path.join(webdir, "app.css"), "w") as fh:
        fh.write(SHEET)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8081", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = qd._fresh_disk("edgelibcss")
    log, monp, qmpp = ("/tmp/wc-edgelibcss.log", "/tmp/wc-edgelibcss-mon",
                       "/tmp/wc-edgelibcss-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8081/css.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Page libcss", 90)
        pat = r"browser: gfx modern .* items=\d+ h=(\d+) [^\n]*css=libcss sheets=([3-9]\d*)"
        _, m = qd._settings_wait_after(log, mark, pat, 60)
        h, sheets = int(m.group(1)), int(m.group(2))
        deadline = time.time() + 30
        while h < 400 and time.time() < deadline:
            time.sleep(1.0)
            _, m = qd._settings_wait_after(log, mark, pat, 5)
            h, sheets = int(m.group(1)), int(m.group(2))
        if h < 400:
            raise SystemExit("edge-libcss: expected page height >= 400, got %d" % h)
        time.sleep(0.8)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-libcss.png"))
        print("    ok: edge-libcss -> css=libcss sheets=%d h=%d" % (sheets, h))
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
    print("EDGE LIBCSS TEST OK")


if __name__ == "__main__":
    main()
