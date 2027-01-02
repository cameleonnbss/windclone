"""Install scenario: install WindClone from the live ISO to a blank disk
with the multi-step wizard, then boot the installed disk alone (no CD),
log in as the seeded account 'user' without a password, save a desktop
layout change, reboot again and check that it comes back from the disk.

Captures written to captures/:
  installation-langue.png, installation-clavier.png, installation-disque-cible.png,
  installation-partition.png, installation-utilisateur.png,
  installation-mot-de-passe.png, installation-personnalisation.png,
  installation-resume.png,
  installation-progression.png, installation-termine.png,
  bureau-persistant.png, bureau-persistant-redemarrage.png
SPDX-License-Identifier: MIT
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    base = H.load_base(qd)
    disk = H.fresh_disk("/tmp/wc-install-e2e.img", 128)

    def shot(name):
        path = os.path.join(H.CAPTURES, "installation-%s.png" % name)
        H.screenshot(mon, path)
        print("    capture: captures/installation-%s.png" % name)

    # 1. Live ISO + blank disk: run the whole wizard from the desktop icon.
    log, monp, qmpp = ("/tmp/wc-installe2e-boot1.log",
                       "/tmp/wc-installe2e-boot1-mon",
                       "/tmp/wc-installe2e-boot1-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log, shot, perso=("s", "3"))
        txt = open(log, errors="replace").read()
        for need in ("installer: partition start=", "type=0x99",
                     "installer: store seeded files=3",
                     "installer: account user=user password=0",
                     "installer: personalization theme=dark accent=2",
                     "installer: summary lang=fr keyboard=azerty disk=primary master partition=data0x99 user=user password=0 theme=dark accent=2",
                     "installer: complete disk=primary master",
                     "installer: verify ok", "power: reboot requested"):
            if need not in txt:
                raise SystemExit("install: missing serial marker %r" % need)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> 8 wizard screens (theme sombre, accent 2), write with progress, verify ok, reboot requested")

    start, count = H.check_installed_image(qd, disk, base)
    print("    ok: install -> disk matches windclone-base.iso + 0x99 partition start=%d sectors=%d" % (start, count))

    import subprocess
    r = subprocess.run([sys.executable, os.path.join(H.ROOT, "tools", "tests", "wc-fsck.py"), "check", disk],
                       capture_output=True, text=True)
    if r.returncode != 0 or "fsck: store ok" not in r.stdout:
        raise SystemExit("install: wc-fsck check failed on installed disk:\n" + r.stdout + r.stderr)
    print("    ok: install -> wc-fsck.py check: store ok (etc/accounts, etc/keyboard)")
    files = H.read_store_files(disk)
    settings = files.get("settings.ini", b"").decode(errors="replace")
    if "theme=1" not in settings or "accent=2" not in settings:
        raise SystemExit("install: seeded settings.ini has no personalization: %r" % settings)
    print("    ok: install -> settings.ini seeded by the wizard: theme=1 accent=2")

    # 2. Boot the installed disk alone: no CD, login as 'user' (no password).
    log2, mon2p, qmp2p = ("/tmp/wc-installe2e-boot2.log",
                          "/tmp/wc-installe2e-boot2-mon",
                          "/tmp/wc-installe2e-boot2-qmp")
    proc2, mon2, W2, H2 = qd._wc_boot(iso, disk, log2, mon2p, qmp2p, use_cd=False)
    try:
        txt2 = open(log2, errors="replace").read()
        for need in ("persist: loaded", "wm: account loaded from disk",
                     "wm: login session user=user", "boot: startup demo complete"):
            if need not in txt2:
                raise SystemExit("install: installed disk boot missing %r" % need)
        if "wm: oobe activated" in txt2:
            raise SystemExit("install: installed disk fell back to OOBE")
        if not re.search(r"settings: values .*accent=2 lang=\d+ privacy_cookies=\d+ theme=dark", txt2):
            raise SystemExit("install: seeded personalization (dark, accent 2) was not applied on first boot")
        time.sleep(0.5)
        H.screenshot(mon2, os.path.join(H.CAPTURES, "bureau-persistant.png"))
        print("    capture: captures/bureau-persistant.png")
        # Save a persistent change: move the Parametres desktop icon.
        mon2.drag(54, 218, 200, 150)
        qd._settings_wait(log2, r"desktop: layout saved", 30)
        time.sleep(0.5)
        print("    ok: install -> installed disk boots without CD, login 'user' done, layout saved to disk")
    finally:
        qd._wc_close(proc2, mon2)
    time.sleep(0.5)

    # 3. Reboot the disk again: the saved layout comes back from the store.
    log3, mon3p, qmp3p = ("/tmp/wc-installe2e-boot3.log",
                          "/tmp/wc-installe2e-boot3-mon",
                          "/tmp/wc-installe2e-boot3-qmp")
    proc3, mon3, W3, H3 = qd._wc_boot(iso, disk, log3, mon3p, qmp3p, use_cd=False)
    try:
        qd._settings_wait(log3, r"desktop: layout restored", 60)
        txt3 = open(log3, errors="replace").read()
        if "desktop: layout loaded" not in txt3:
            raise SystemExit("install: saved desktop layout was not loaded from disk")
        if "wm: account loaded from disk" not in txt3:
            raise SystemExit("install: account not loaded from disk on second boot")
        time.sleep(0.5)
        H.screenshot(mon3, os.path.join(H.CAPTURES, "bureau-persistant-redemarrage.png"))
        print("    capture: captures/bureau-persistant-redemarrage.png")
    finally:
        qd._wc_close(proc3, mon3)
    print("    ok: install -> desktop change persists across an installed-disk reboot")
    print("INSTALL OK")


if __name__ == "__main__":
    main()
