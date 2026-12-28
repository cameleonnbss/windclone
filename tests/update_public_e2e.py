"""Public update channel scenario.

A. Real network: boots the live ISO with network, opens Parametres > Mise a
   jour and clicks "Verifier les mises a jour" without any /update.url file.
   The kernel must fetch the real public GitHub Releases API over HTTPS
   (https://api.github.com/repos/cameleonnbss/windclone/releases?per_page=10) and
   parse the releases list and keep the highest `tag_name`; the serial log proves channel=github and
   source=github.
B. Network cut: boots the same ISO with no network device at all, clicks the
   same button, and the check must fail cleanly (no crash, no hang): the
   result says the network is unavailable and the desktop stays alive.

Captures written to captures/:
  mise-a-jour-canal-public.png, mise-a-jour-reseau-coupe.png
SPDX-License-Identifier: MIT
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

API = "https://api.github.com/repos/cameleonnbss/windclone/releases?per_page=10"


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    ver = re.search(r'WC_VERSION\s+"([^"]+)"',
                    open(os.path.join(H.ROOT, "src", "kernel", "include", "version.h")).read()).group(1)
    disk = H.fresh_disk("/tmp/wc-updatepublic-e2e.img", 128)

    # A. Real HTTPS fetch of the GitHub Releases API.
    log, monp, qmpp = ("/tmp/wc-updatepublic-real.log",
                       "/tmp/wc-updatepublic-real-mon",
                       "/tmp/wc-updatepublic-real-qmp")
    # Real clock for the real HTTPS test: the guest RTC must be inside the
    # public certificate validity window (the other tests pin 2026-08-21).
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, real_rtc=True)
    try:
        qd._wc_clean_desktop(mon, W, H_)
        qd._ui_open_settings_page(mon, log, 13, "mise_a_jour")
        txt = open(log, errors="replace").read()
        if "/update.url" in txt:
            raise SystemExit("update-public: unexpected /update.url use")
        mark = qd._log_size(log)
        mon.click(480, 374)                      # Verifier les mises a jour
        qd._settings_wait_after(log, mark, r"settings: update online start %s" % re.escape(API), 30)
        qd._settings_wait_after(log, mark, r"settings: update channel=github remote=\d+\.\d+\.\d+", 90)
        qd._settings_wait_after(
            log, mark,
            r"settings: update online ok installed=%s remote=\d+\.\d+\.\d+ (?:available=1|up_to_date=1|newer_installed=1) source=github"
            % re.escape(ver), 30)
        time.sleep(0.6)
        H.screenshot(mon, os.path.join(H.CAPTURES, "mise-a-jour-canal-public.png"))
        print("    capture: captures/mise-a-jour-canal-public.png (verification sur l'API publique GitHub en HTTPS)")
        txt2 = open(log, errors="replace").read()
        if "panic" in txt2 or "PAGE FAULT" in txt2:
            raise SystemExit("update-public: kernel fault during real HTTPS check")
    finally:
        qd._wc_close(proc, mon)
    m = re.search(r"settings: update channel=github remote=(\d+\.\d+\.\d+)", open(log, errors="replace").read())
    print("    ok: public channel -> real HTTPS GET %s -> tag_name=%s parsed (source=github)" % (API, m.group(1)))
    time.sleep(0.5)

    # B. Network cut: no e1000 device -> clean failure on the update page.
    log2, mon2p, qmp2p = ("/tmp/wc-updatepublic-nonet.log",
                          "/tmp/wc-updatepublic-nonet-mon",
                          "/tmp/wc-updatepublic-nonet-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log2, mon2p, qmp2p, net=False)
    try:
        if "net: link up" in open(log2, errors="replace").read():
            raise SystemExit("update-public: network device present in the cut-network boot")
        qd._wc_clean_desktop(mon, W, H_)
        qd._ui_open_settings_page(mon, log2, 13, "mise_a_jour")
        mark = qd._log_size(log2)
        mon.click(480, 374)                      # Verifier les mises a jour
        qd._settings_wait_after(log2, mark, r"settings: update online failed network=unreachable", 30)
        qd._settings_wait_after(log2, mark, r"settings: update last=.* result=Réseau indisponible : vérification impossible", 20)
        time.sleep(0.6)
        H.screenshot(mon, os.path.join(H.CAPTURES, "mise-a-jour-reseau-coupe.png"))
        print("    capture: captures/mise-a-jour-reseau-coupe.png (echec propre sans reseau)")
        txt = open(log2, errors="replace").read()
        if "settings: update online ok" in txt:
            raise SystemExit("update-public: update check claimed success without network")
        if "PAGE FAULT" in txt or "panic" in txt.lower():
            raise SystemExit("update-public: kernel fault on network failure")
        # The desktop is still alive: open and close the Run dialog.
        mon.qmp.chord("meta_l-r")
        qd._settings_wait_after(log2, mark, r"wm: run dialog opened", 20)
        mon.key("esc")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: network cut -> clean failure (update online failed network=unreachable), desktop still responsive")
    print("UPDATE PUBLIC OK")


def _print_serial_tail(path, limit=18):
    print("--- serial tail %s ---" % path, file=sys.stderr)
    try:
        data = open(path, errors="replace").read().replace("\r", "\n")
    except OSError as exc:
        print("    (unreadable: %s)" % exc, file=sys.stderr)
        return
    lines = [ln.strip() for ln in data.splitlines() if ln.strip()]
    for ln in lines[-limit:]:
        print("    " + ln[:240], file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except SystemExit as exc:
        if exc.code not in (0, None):
            for _p in ("/tmp/wc-updatepublic-real.log",
                       "/tmp/wc-updatepublic-nonet.log"):
                _print_serial_tail(_p)
        raise
