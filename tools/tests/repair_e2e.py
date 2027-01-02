"""Disk repair scenario: Settings (SYSTEME page) and recovery console.

1. Installs WindClone on a blank disk with the wizard.
2. Boots the installed disk, opens the Control Panel (Win+R, control), clicks
   "Reparer le disque": the store filesystem is checked and repaired, the
   result is shown and logged (repair: start, repair: result status=ok files=N).
3. Boots the recovery console and presses F: same check/repair from the
   recovery environment (recovery: fsck repaired ...).
4. Boots the installed disk again: desktop starts normally.

Captures written to captures/:
  reparation-disque.png, reparation-resultat.png, reparation-recuperation.png
SPDX-License-Identifier: MIT
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

REPAIR_BTN = (555, 558)
CLOSE_BTN = (450, 286)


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


def send_key_until(qd, mon, log, mark, key, pattern, timeout=45.0):
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        mon.key(key)
        step = time.time() + 3.0
        while time.time() < min(step, deadline):
            try:
                data = open(log, "rb").read()[mark:].decode(errors="replace")
            except OSError:
                data = ""
            if rx.search(data):
                return
            time.sleep(0.25)
    raise SystemExit("repair: recovery key had no effect: serial never said %s (%s)" % (pattern, log))


def main():
    qd = H.load_qd()
    iso = H.iso_path()

    disk = H.fresh_disk("/tmp/wc-repair-e2e.img", 128)
    log, monp, qmpp = ("/tmp/wc-repair-e2e-install.log",
                       "/tmp/wc-repair-e2e-install-mon",
                       "/tmp/wc-repair-e2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log, None)
        qd._settings_wait(log, r"power: reboot requested", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> version %s installed on a blank disk" % H.iso_version())
    time.sleep(0.5)

    # 2. Settings: repair button on the SYSTEME page.
    log, monp, qmpp = ("/tmp/wc-repair-e2e-settings.log",
                       "/tmp/wc-repair-e2e-settings-mon",
                       "/tmp/wc-repair-e2e-settings-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        mon.click(493, 104)
        time.sleep(0.35)
        open_control(qd, mon, log)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reparation-disque.png"))
        print("    capture: captures/reparation-disque.png (bouton Reparer le disque dans Systeme)")
        mark = qd._log_size(log)
        mon.click(*REPAIR_BTN)
        qd._settings_wait_after(log, mark, r"repair: start device=store", 20)
        qd._settings_wait_after(log, mark, r"repair: result status=ok files=\d+", 30)
        qd._settings_wait_after(log, mark, r"recovery: fsck repaired \d+ entries, files=\d+", 30)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reparation-resultat.png"))
        print("    capture: captures/reparation-resultat.png (resultat de la verification)")
        mark = qd._log_size(log)
        mon.click(*CLOSE_BTN)
        qd._settings_wait_after(log, mark, r"repair: dialog closed", 20)
        txt = open(log, errors="replace").read()
        m = re.search(r"repair: result status=ok files=(\d+)", txt)
        if not m or int(m.group(1)) < 1:
            raise SystemExit("repair: unexpected result: %r" % (m.group(0) if m else None))
    finally:
        qd._wc_close(proc, mon)
    print("    ok: settings -> verification et reparation du systeme de fichiers, resultat affiche et journalise")
    time.sleep(0.5)

    # 3. Recovery console: F runs the same check/repair.
    rec_iso = H.mkiso_variant("/tmp/wc-repair-recovery.iso", "console de recuperation")
    log, monp, qmpp = ("/tmp/wc-repair-e2e-recovery.log",
                       "/tmp/wc-repair-e2e-recovery-mon",
                       "/tmp/wc-repair-e2e-recovery-qmp")
    proc, mon = H.launch_vm(qd, rec_iso, disk, log, monp, qmpp,
                            use_cd=True, net=False, boot_cd=True)
    try:
        qd._settings_wait(log, r"recovery: console opened", 60)
        time.sleep(0.4)
        mark = qd._log_size(log)
        send_key_until(qd, mon, log, mark, "f",
                       r"recovery: fsck repaired \d+ entries, files=\d+")
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "reparation-recuperation.png"))
        print("    capture: captures/reparation-recuperation.png (fsck depuis la console de recuperation)")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: recovery -> F (Verifier et reparer le disque) reprend l'operation dans l'environnement de recuperation")
    time.sleep(0.5)

    # 4. Installed disk boots normally after both repairs.
    log, monp, qmpp = ("/tmp/wc-repair-e2e-final.log",
                       "/tmp/wc-repair-e2e-final-mon",
                       "/tmp/wc-repair-e2e-final-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: installed disk -> boots to the desktop after the repairs")
    print("REPAIR OK")


if __name__ == "__main__":
    main()
