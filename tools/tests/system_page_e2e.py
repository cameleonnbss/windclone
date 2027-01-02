"""System page scenario (page Systeme facon Windows 11 dans le Panneau de
configuration, code dans src/kernel/ui/desktop/systempage.c).

1. Installs WindClone on a blank disk with the wizard.
2. Boots the installed disk alone, opens the Control Panel from the Win+R
   Run box (`control`), checks the System page journal (device name, version,
   MIT licence) and takes a screenshot.
3. Clicks Renommer, types a new device name, validates with Enter, checks the
   journal and that /settings.ini on the disk keeps the new name.
4. Reboots the installed disk: the Run box opens the Control Panel again and
   the System page reports the renamed device.

Captures written to captures/:
  page-systeme.png, page-systeme-renomme.png
SPDX-License-Identifier: MIT
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

OLD = H.iso_version()
NEW_NAME = "PC-BUREAU-11"


def main():
    qd = H.load_qd()
    iso = H.iso_path()

    disk = H.fresh_disk("/tmp/wc-system-e2e.img", 128)
    log, monp, qmpp = ("/tmp/wc-system-e2e-install.log",
                       "/tmp/wc-system-e2e-install-mon",
                       "/tmp/wc-system-e2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log, None)
        qd._settings_wait(log, r"power: reboot requested", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> version %s installed on a blank disk" % OLD)
    time.sleep(0.5)

    log, monp, qmpp = ("/tmp/wc-system-e2e-page.log",
                       "/tmp/wc-system-e2e-page-mon",
                       "/tmp/wc-system-e2e-page-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        mon.click(493, 104)
        time.sleep(0.35)
        mark = qd._log_size(log)
        mon.qmp.chord("meta_l-r")
        qd._settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("control")
        time.sleep(0.3)
        mark = qd._log_size(log)
        mon.key("ret")
        qd._settings_wait_after(log, mark, r"control: opened", 30)
        qd._settings_wait_after(log, mark,
                                r"system: page shown device=WINDCLONE-PC version=%s licence=MIT" % OLD.replace(".", r"\."), 20)
        time.sleep(0.8)
        H.screenshot(mon, os.path.join(H.CAPTURES, "page-systeme.png"))
        print("    capture: captures/page-systeme.png (page Systeme : nom de l'appareil, specifications, licence)")
        # Renommer button of the System page (window 110,70 780x520, TITLE_H 38).
        mark = qd._log_size(log)
        mon.click(800, 233)
        qd._settings_wait_after(log, mark, r"system: rename begin device=WINDCLONE-PC", 20)
        time.sleep(0.3)
        mark = qd._log_size(log)
        mon.type_text(NEW_NAME)
        time.sleep(0.3)
        mon.key("ret")
        qd._settings_wait_after(log, mark, r"system: renamed device=%s" % NEW_NAME.replace("-", r"\-"), 20)
        qd._settings_wait_after(log, mark, r"settings: device name %s" % NEW_NAME.replace("-", r"\-"), 20)
        time.sleep(0.6)
        H.screenshot(mon, os.path.join(H.CAPTURES, "page-systeme-renomme.png"))
        print("    capture: captures/page-systeme-renomme.png (appareil renomme en %s)" % NEW_NAME)
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    ini = files.get("settings.ini", b"").decode(errors="replace")
    if ("device=%s" % NEW_NAME) not in ini:
        raise SystemExit("system: settings.ini on disk does not keep device=%s: %r" % (NEW_NAME, ini[:200]))
    print("    ok: system page -> shown with device name, specifications and MIT licence; rename persisted in /settings.ini")
    time.sleep(0.5)

    log, monp, qmpp = ("/tmp/wc-system-e2e-boot.log",
                       "/tmp/wc-system-e2e-boot-mon",
                       "/tmp/wc-system-e2e-boot-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        mark = qd._log_size(log)
        mon.qmp.chord("meta_l-r")
        qd._settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("control")
        time.sleep(0.3)
        mark = qd._log_size(log)
        mon.key("ret")
        qd._settings_wait_after(log, mark,
                                r"system: page shown device=%s version=%s licence=MIT" % (NEW_NAME.replace("-", r"\-"), OLD.replace(".", r"\.")), 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: next boot -> the renamed device %s is loaded from the persistent store" % NEW_NAME)
    print("SYSTEM PAGE OK")


if __name__ == "__main__":
    main()
