#!/usr/bin/env python3
"""Lot navigateur v2 (0.1.668) : trois sites publics reels en HTTPS.

    python3 tools/tests/edge-v2-real.py [iso]

Ouvre successivement https://example.com, https://github.com/cameleonnbss/windclone
et https://fr.wikipedia.org/wiki/Windows_11 dans le navigateur WindClone de
l'ISO, attend le titre de page, capture chaque ecran dans captures/.
Journal : /tmp/wc-edgev2-real.log.
"""
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

SITES = [
    ("example", "https://example.com/", r"browser: title Example Domain"),
    ("github", "https://github.com/cameleonnbss/windclone",
     r"browser: title .*windclone"),
    ("wikipedia", "https://fr.wikipedia.org/wiki/Windows_11",
     r"browser: title .*Windows"),
]
# Every host above serves HTTP/2; the status line must report http2=1.
def wait_http2(log, mark, url, timeout=60.0):
    return wait_log(log, mark,
                    r"browser: status url=" + re.escape(url) +
                    r" code=200 .* http2=1", timeout)

def lread(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""

def wait_log(log, mark, pat, timeout=120.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(lread(log)[mark:])
        if m:
            return m
        time.sleep(0.3)
    raise SystemExit("edge-v2-real: missing %r (tail: %s)" %
                     (pat, lread(log)[-600:]))

def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
    disk = qd._fresh_disk("edgev2real")
    log, monp, qmpp = ("/tmp/wc-edgev2-real.log",
                       "/tmp/wc-edgev2-real-mon", "/tmp/wc-edgev2-real-qmp")
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp, real_rtc=True)
    try:
        qd._wc_clean_desktop(mon, W, H)
        for i, (name, url, pat) in enumerate(SITES):
            ok = False
            for attempt in range(3):
                mark = qd._log_size(log)
                if i == 0 and attempt == 0:
                    qd._ui_term_type(mon, W, H, "browser %s\n" % url)
                else:
                    mon.key("ctrl-l")
                    time.sleep(0.4)
                    mon.type_text(url + "\n")
                try:
                    m = wait_log(log, mark, pat, 120)
                    ok = True
                    break
                except SystemExit:
                    time.sleep(2.0)
            if not ok:
                raise SystemExit("edge-v2-real: %s failed" % url)
            try:
                wait_http2(log, mark, url, 60)
            except SystemExit:
                raise SystemExit("edge-v2-real: %s did not report http2=1 (tail: %s)" %
                                 (url, lread(log)[-600:]))
            time.sleep(2.5)
            path = os.path.join(ROOT, "captures", "edge-v2-real-%s.png" % name)
            qd._shot_png(mon, path)
            print("    ok: %s -> %s (http2=1)" % (url, m.group(0)[14:]))
        print("EDGE V2 REAL HTTPS OK (3 sites, http2=1)")
    finally:
        qd._wc_close(proc, mon)

if __name__ == "__main__":
    main()
