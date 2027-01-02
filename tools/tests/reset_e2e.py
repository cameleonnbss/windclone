"""Windows reset scenario ("Conserver mes fichiers" / "Tout supprimer").

1. Installs WindClone on a blank disk with the wizard.
2. Boots the installed disk, creates a user file from the terminal, opens the
   Control Panel (Win+R, control) and starts "Reinitialiser ce PC" from the
   SYSTEME page: choice, confirmation, real progress, clean reboot.
3. Checks the store on disk: "Conserver mes fichiers" keeps Documents.txt and
   clears the settings, then boots the installed disk to the desktop.
4. Starts the reset again, chooses "Tout supprimer": the store no longer has
   Documents.txt, and the installed disk boots to the desktop again.

Captures written to captures/:
  reset-choix.png, reset-confirmation.png, reset-progression.png
SPDX-License-Identifier: MIT
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

IDLE_BTN = (765, 558)
KEEP_ROW = (500, 245)
ERASE_ROW = (500, 332)
CONFIRM_BTN = (345, 286)


def open_control(qd, mon, log):
    mark = qd._log_size(log)
    mon.qmp.chord("meta_l-r")
    qd._settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text("control")
    time.sleep(0.3)
    mark = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, mark, r"control: opened", 30)
    qd._settings_wait_after(log, mark, r"control: page systeme", 20)


def main():
    qd = H.load_qd()
    iso = H.iso_path()

    disk = H.fresh_disk("/tmp/wc-reset-e2e.img", 128)
    log, monp, qmpp = ("/tmp/wc-reset-e2e-install.log",
                       "/tmp/wc-reset-e2e-install-mon",
                       "/tmp/wc-reset-e2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log, None)
        qd._settings_wait(log, r"power: reboot requested", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> version %s installed on a blank disk" % H.iso_version())
    time.sleep(0.5)

    # 2. User file + "Conserver mes fichiers".
    log, monp, qmpp = ("/tmp/wc-reset-e2e-keep.log",
                       "/tmp/wc-reset-e2e-keep-mon",
                       "/tmp/wc-reset-e2e-keep-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        mon.click(493, 104)
        time.sleep(0.35)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H_, "echo donnees > /Documents.txt\n")
        qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        open_control(qd, mon, log)
        mark = qd._log_size(log)
        mon.click(*IDLE_BTN)
        qd._settings_wait_after(log, mark, r"reset: dialog opened", 20)
        time.sleep(0.5)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reset-choix.png"))
        print("    capture: captures/reset-choix.png (choix Conserver mes fichiers / Tout supprimer)")
        mark = qd._log_size(log)
        mon.click(*KEEP_ROW)
        qd._settings_wait_after(log, mark, r"reset: choose keep", 20)
        time.sleep(0.5)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reset-confirmation.png"))
        print("    capture: captures/reset-confirmation.png (confirmation avant reinitialisation)")
        mark = qd._log_size(log)
        mon.click(*CONFIRM_BTN)
        qd._settings_wait_after(log, mark, r"reset: confirm mode=keep", 20)
        qd._settings_wait_after(log, mark, r"reset: progress start mode=keep items=\d+", 20)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reset-progression.png"))
        print("    capture: captures/reset-progression.png (progression reelle de la reinitialisation)")
        qd._settings_wait_after(log, mark, r"reset: done mode=keep removed=\d+ kept=\d+ reboot=now", 30)
        qd._settings_wait_after(log, mark, r"power: reboot requested", 20)
        proc.wait(timeout=20)
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    if "Documents.txt" not in files:
        raise SystemExit("reset: keep mode removed Documents.txt from the store")
    if files.get("settings.ini", b"").strip():
        raise SystemExit("reset: keep mode left settings values in /settings.ini: %r" % files.get("settings.ini"))
    print("    ok: keep mode -> settings cleared, Documents.txt kept, clean reboot logged")
    time.sleep(0.5)

    # 3. Boot the installed disk: desktop starts on the reset store.
    log, monp, qmpp = ("/tmp/wc-reset-e2e-keepboot.log",
                       "/tmp/wc-reset-e2e-keepboot-mon",
                       "/tmp/wc-reset-e2e-keepboot-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        # Open the Control Panel again and choose "Tout supprimer".
        mon.click(493, 104)
        time.sleep(0.35)
        open_control(qd, mon, log)
        mark = qd._log_size(log)
        mon.click(*IDLE_BTN)
        qd._settings_wait_after(log, mark, r"reset: dialog opened", 20)
        mark = qd._log_size(log)
        mon.click(*ERASE_ROW)
        qd._settings_wait_after(log, mark, r"reset: choose erase", 20)
        mark = qd._log_size(log)
        mon.click(*CONFIRM_BTN)
        qd._settings_wait_after(log, mark, r"reset: confirm mode=erase", 20)
        qd._settings_wait_after(log, mark, r"reset: progress start mode=erase items=\d+", 20)
        qd._settings_wait_after(log, mark, r"reset: done mode=erase removed=\d+ kept=\d+ reboot=now", 30)
        qd._settings_wait_after(log, mark, r"power: reboot requested", 20)
        proc.wait(timeout=20)
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    if "Documents.txt" in files:
        raise SystemExit("reset: erase mode left Documents.txt in the store")
    print("    ok: erase mode -> whole store removed (Documents.txt gone), clean reboot logged")
    time.sleep(0.5)

    # 4. Boot the installed disk after the full erase.
    log, monp, qmpp = ("/tmp/wc-reset-e2e-final.log",
                       "/tmp/wc-reset-e2e-final-mon",
                       "/tmp/wc-reset-e2e-final-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: installed disk boots to the desktop after both reset modes")
    print("RESET OK")


if __name__ == "__main__":
    main()
