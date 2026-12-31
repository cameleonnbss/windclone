#!/usr/bin/env python3
"""CSS moderne (variables --x / var()) et JavaScript ES2015 (fleches,
gabarits, let/const, parametres par defaut) dans le navigateur WindClone.

    python3 tools/tests/edge-modern.py [iso]

La page servie localement contient :
  - :root { --brand, --ink, --gap } puis des declarations qui utilisent
    var(--brand), var(--gap, ...) et un var() imbrique avec repli ;
  - margin-inline / padding-block / place-content (proprietes logiques) ;
  - un @media (min-width: 100px) qui redefinit --brand ;
  - un script ES2015 : const/let, fonctions flechees (expression et bloc),
    parametre par defaut, gabarit `...${...}`, this lexical, async/await,
    qui ecrit son resultat dans le titre et dans #out.
Attend le journal :
  browser: title Page moderne
  js: scripts=1 ok=1 erreurs=0
  browser: gfx modern ... vars=N (N >= 4)
Capture : captures/edge-modern.png ; journal /tmp/wc-edgemodern.log.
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

PAGE = """<html><head><title>Chargement</title><style>
:root{--brand:#0f6cbd;--ink:#111827;--gap:12px;--surface:#e0f2fe}
body{background:#f3f6fb;color:var(--ink);padding:10px}
h1{font-size:18px;color:var(--brand)}
.card{background:var(--brand);color:#ffffff;padding:var(--gap);
  padding-block:10px;margin-inline:20px;border-radius:8px}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:var(--gap);
  margin-top:var(--gap);margin-bottom:12px}
.grid > div{background:var(--surface);padding:8px;border-radius:6px}
.fallback{color:var(--absent, #b91c1c);background:var(--missing, var(--surface));
  padding:6px;margin-top:8px}
.place{display:flex;height:40px;background:#fef9c3;place-content:center;
  margin-top:8px;border-radius:6px}
@media (min-width: 100px){ :root{--brand:#15803d} }
</style></head><body>
<h1>Page moderne</h1>
<div class="card">carte variable</div>
<div class="grid"><div id="a">A</div><div id="b">B</div></div>
<div class="fallback">repli de variable</div>
<div class="place">centre</div>
<p id="out">en attente</p>
<script>
const base = 40;
let extra = 2;
const add = (a, b = 12) => a + b;
const label = (name) => `resultat ${name} = ${add(base) + extra}`;
const box = { v: 7, get: function () { return [1, 2].map(n => n + this.v).join(','); } };
async function run() {
  const v = await Promise.resolve(label('web'));
  document.title = 'Page moderne';
  document.getElementById('out').textContent = v + ' / ' + box.get();
}
run();
</script>
</body></html>"""


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-modern-")
    with open(os.path.join(webdir, "modern.html"), "w") as fh:
        fh.write(PAGE)
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = qd._fresh_disk("edgemodern")
    log, monp, qmpp = ("/tmp/wc-edgemodern.log", "/tmp/wc-edgemodern-mon",
                       "/tmp/wc-edgemodern-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        mon.click(493, 104)                     # close the boot About window
        time.sleep(0.35)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/modern.html\n")
        qd._settings_wait_after(log, mark, r"browser: title Page moderne", 90)
        qd._settings_wait_after(log, mark, r"js: scripts=1 ok=1 erreurs=0", 30)
        _, m = qd._settings_wait_after(
            log, mark, r"browser: gfx modern .*vars=(\d+)", 30)
        n = int(m.group(1))
        if n < 4:
            raise SystemExit("edge-modern: expected vars >= 4, got %d" % n)
        time.sleep(0.8)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "edge-modern.png"))
        print("    ok: edge-modern -> vars=%d, JS ES2015 execute" % n)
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
    print("EDGE MODERN TEST OK")


if __name__ == "__main__":
    main()
