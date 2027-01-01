"""Recovery restore point scenario (point de restauration du magasin).

1. Installs WindClone on a blank disk with the wizard.
2. Boots the recovery console (real menu entry, temporary ISO variant with
   that entry first) and creates a restore point of the healthy store (C).
3. Boots the installed disk alone: from the desktop terminal, corrupts a
   settings file and adds a junk file, then reboots to persist the damage.
4. Boots the recovery console again, asks for the restore point details (L)
   and applies it (P): original files are written back, files added after the
   point are removed.
5. Boots the installed disk alone again: the desktop starts normally on the
   restored store.

Captures written to captures/:
  recovery-console.png, point-restauration-cree.png, restauration-point.png,
  bureau-apres-restauration.png
SPDX-License-Identifier: MIT
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

OLD = H.iso_version()


def send_key_until(qd, mon, log, mark, key, pattern, timeout=45.0):
    """Send a recovery-console key until the serial log shows its effect."""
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
    raise SystemExit("restore: recovery key %r had no effect: serial never said %s after byte %d (%s)"
                     % (key, pattern, mark, log))


def main():
    qd = H.load_qd()
    iso = H.iso_path()

    # 1. Install on a blank disk.
    disk = H.fresh_disk("/tmp/wc-restore-e2e.img", 128)
    log, monp, qmpp = ("/tmp/wc-restore-e2e-install.log",
                       "/tmp/wc-restore-e2e-install-mon",
                       "/tmp/wc-restore-e2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log, None)
        qd._settings_wait(log, r"power: reboot requested", 30)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> version %s installed on a blank disk" % OLD)
    time.sleep(0.5)

    rec_iso = H.mkiso_variant("/tmp/wc-recovery-restore.iso", "console de recuperation")

    def boot_recovery(logname):
        l, mp, qp = ("/tmp/wc-restore-e2e-%s.log" % logname,
                     "/tmp/wc-restore-e2e-%s-mon" % logname,
                     "/tmp/wc-restore-e2e-%s-qmp" % logname)
        p, m = H.launch_vm(qd, rec_iso, disk, l, mp, qp,
                           use_cd=True, net=False, boot_cd=True)
        qd._settings_wait(l, r"recovery: console opened", 60)
        time.sleep(0.4)
        return p, m, l

    # 2. Recovery console: C creates a restore point of the healthy store.
    proc, mon, log = boot_recovery("create")
    try:
        mark = qd._log_size(log)
        send_key_until(qd, mon, log, mark, "c", r"recovery: restore point created files=\d+")
        txt = open(log, errors="replace").read()
        if ("restore: point created files=" not in txt) or ("version=%s" % OLD) not in txt:
            raise SystemExit("restore: the restore point was not created with version %s" % OLD)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "point-restauration-cree.png"))
        print("    capture: captures/point-restauration-cree.png (point de restauration cree depuis la console)")
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    if "restore/point.dat" not in files:
        raise SystemExit("restore: restore/point.dat missing after C in the recovery console")
    print("    ok: recovery C -> restore point written in /restore/point.dat (version %s, files=%d)"
          % (OLD, sum(1 for k in files if not k.startswith("restore/"))))
    time.sleep(0.5)

    # 3. Boot the installed disk: damage settings.ini, add a junk file, reboot.
    log, monp, qmpp = ("/tmp/wc-restore-e2e-damage.log",
                       "/tmp/wc-restore-e2e-damage-mon",
                       "/tmp/wc-restore-e2e-damage-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        qd._wc_clean_desktop(mon, W, H_)
        for cmd in ("echo HACKED > /settings.ini\n", "echo junk > /junk.txt\n"):
            mark = qd._log_size(log)
            qd._ui_term_type(mon, W, H_, cmd)
            qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.2)
        mark = qd._log_size(log)
        qd._ui_term_type(mon, W, H_, "reboot\n")
        qd._settings_wait_after(log, mark, r"power: reboot requested", 30)
        proc.wait(timeout=20)
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    if not files.get("settings.ini", b"").startswith(b"HACKED"):
        raise SystemExit("restore: settings.ini damage did not persist: %r" % files.get("settings.ini"))
    if "junk.txt" not in files:
        raise SystemExit("restore: junk file did not persist")
    print("    ok: damaged store -> settings.ini overwritten and /junk.txt added, reboot persisted them")
    time.sleep(0.5)

    # 4. Recovery console: L shows the point, P applies it.
    proc, mon, log = boot_recovery("recovery")
    try:
        H.screenshot(mon, os.path.join(H.CAPTURES, "recovery-console.png"))
        print("    capture: captures/recovery-console.png (console de recuperation)")
        mark = qd._log_size(log)
        send_key_until(qd, mon, log, mark, "l",
                       r"recovery: restore point info version=%s files=\d+ bytes=\d+" % OLD.replace(".", r"\."))
        H.screenshot(mon, os.path.join(H.CAPTURES, "restauration-point.png"))
        print("    capture: captures/restauration-point.png (details du point de restauration)")
        mark = qd._log_size(log)
        send_key_until(qd, mon, log, mark, "p",
                       r"recovery: restore point restored files=\d+")
        txt = open(log, errors="replace").read()
        m = re.search(r"restore: point restored files=(\d+) removed=(\d+) version=(\S+)", txt)
        if not m or int(m.group(1)) < 1 or int(m.group(2)) < 1 or m.group(3) != OLD:
            raise SystemExit("restore: unexpected restore result: %r" % (m.group(0) if m else None))
        if "restore: restored /settings.ini" not in txt:
            raise SystemExit("restore: settings.ini was not restored from the point")
        if "restore: removed /" not in txt:
            raise SystemExit("restore: no file added after the point was removed")
    finally:
        qd._wc_close(proc, mon)
    files = H.read_store_files(disk)
    if files.get("settings.ini", b"").startswith(b"HACKED") or not files.get("settings.ini"):
        raise SystemExit("restore: settings.ini was not restored: %r" % files.get("settings.ini"))
    if "junk.txt" in files:
        raise SystemExit("restore: /junk.txt is still in the store after the restore")
    if "restore/point.dat" not in files:
        raise SystemExit("restore: restore/point.dat disappeared")
    print("    ok: recovery L then P -> point details shown, files restored, files added after the point removed")
    time.sleep(0.5)

    # 5. Boot the installed disk alone: the desktop starts on the restored store.
    log, monp, qmpp = ("/tmp/wc-restore-e2e-final.log",
                       "/tmp/wc-restore-e2e-final-mon",
                       "/tmp/wc-restore-e2e-final-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        txt = open(log, errors="replace").read()
        if "version: runtime %s" % OLD not in txt:
            raise SystemExit("restore: runtime version is not %s after restore" % OLD)
        time.sleep(0.5)
        H.screenshot(mon, os.path.join(H.CAPTURES, "bureau-apres-restauration.png"))
        print("    capture: captures/bureau-apres-restauration.png (bureau apres restauration du point)")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: installed disk -> boots to the desktop with the restored store, version %s" % OLD)
    print("RECOVERY RESTORE OK")


if __name__ == "__main__":
    main()
