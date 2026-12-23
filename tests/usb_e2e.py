"""USB install + recovery console scenario.

1. Builds the bootable USB disk image with `make usb` and checks its manifest
   and bootable MBR, then boots that image in QEMU as a hard disk (no CD).
2. Installs WindClone from the live ISO onto a blank disk (wizard), checks the
   MBR backup the installer leaves at LBA start-1.
3. Boots the recovery console (real menu entry, temporary ISO variant with
   that entry first) against three damaged copies of the installed disk:
     - corrupted store index -> F (fsck) repairs it,
     - erased 0x99 MBR entry -> M restores the entry,
     - wiped boot sector/MBR -> B restores the MBR from the backup.
   Host-side checks confirm each disk is bootable/valid again afterwards
   (wc-fsck.py check).

Captures written to captures/:
  usb-demarrage.png, recovery-console.png, recovery-fsck.png,
  recovery-mbr.png, recovery-demarrage.png
SPDX-License-Identifier: MIT
"""
import os
import re
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H


def mbr_entry(disk):
    """Return (entry_index, offset, start, count) of the 0x99 MBR entry."""
    with open(disk, "rb") as fh:
        sec = fh.read(512)
    if sec[510:512] != b"\x55\xaa":
        raise SystemExit("usb: disk %s has no MBR signature" % disk)
    for i in range(4):
        off = 446 + i * 16
        if sec[off + 4] == 0x99:
            start = int.from_bytes(sec[off + 8:off + 12], "little")
            count = int.from_bytes(sec[off + 12:off + 16], "little")
            return i, off, start, count
    raise SystemExit("usb: no 0x99 MBR entry in %s" % disk)


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    base = H.load_base(qd)

    # 1. USB image built by `make usb`.
    subprocess.run(["make", "usb"], cwd=H.ROOT, check=True,
                   stdout=subprocess.DEVNULL)
    usb_img = os.path.join(H.ROOT, "windclone-usb.img")
    if not os.path.isfile(usb_img):
        raise SystemExit("usb: make usb did not produce windclone-usb.img")
    manifest = open(os.path.join(H.ROOT, "build", "usb-manifest.txt")).read()
    for need in ("USB disk image manifest", "sha256:", "boot: hybrid BIOS", "entries:"):
        if need not in manifest:
            raise SystemExit("usb: usb-manifest.txt missing %r" % need)
    with open(usb_img, "rb") as fh:
        mbr = fh.read(512)
    if mbr[510:512] != b"\x55\xaa" or mbr[446] != 0x80:
        raise SystemExit("usb: USB image MBR is not bootable (sig/active flag)")
    if "boot=0x80" not in manifest and not (mbr[446] == 0x80):
        raise SystemExit("usb: first MBR entry is not active")
    print("    ok: make usb -> %s (%d bytes), manifest, active MBR entry 0x80, 0x55AA" % (
        os.path.basename(os.path.realpath(usb_img)), os.path.getsize(usb_img)))

    # 1b. Boot the USB image in QEMU as a disk (no CD).
    usb_copy = "/tmp/wc-usb-boot.img"
    shutil.copyfile(os.path.realpath(usb_img), usb_copy)
    log, monp, qmpp = ("/tmp/wc-usbe2e-usb.log", "/tmp/wc-usbe2e-usb-mon", "/tmp/wc-usbe2e-usb-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, usb_copy, log, monp, qmpp, use_cd=False)
    try:
        qd._settings_wait(log, r"boot: startup demo complete", 30)
        txt = open(log, errors="replace").read()
        if "gfx: desktop composited 1024x768" not in txt or "boot: windclone" not in txt:
            raise SystemExit("usb: USB image did not reach the desktop")
        if "installer mode" in txt:
            raise SystemExit("usb: USB boot unexpectedly started the installer")
        qd._wc_clean_desktop(mon, W, H_)
        time.sleep(0.5)
        H.screenshot(mon, os.path.join(H.CAPTURES, "usb-demarrage.png"))
        print("    capture: captures/usb-demarrage.png (WindClone demarre depuis l'image USB en disque de demarrage)")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: USB image -> boots in QEMU as the boot disk (no CD), live desktop reached")
    time.sleep(0.5)

    # 2. Install once on a blank disk: base for the recovery console tests.
    disk = H.fresh_disk("/tmp/wc-usbe2e-installed.img", 64)
    logi, monp, qmpp = ("/tmp/wc-usbe2e-install.log", "/tmp/wc-usbe2e-install-mon", "/tmp/wc-usbe2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, logi, monp, qmpp)
    try:
        H.run_wizard(qd, mon, logi, None)
        qd._settings_wait(logi, r"power: reboot requested", 30)
    finally:
        qd._wc_close(proc, mon)
    H.check_installed_image(qd, disk, base)
    idx, off, start, count = mbr_entry(disk)
    with open(disk, "rb") as fh:
        fh.seek(0)
        sec0 = fh.read(512)
        fh.seek((start - 1) * 512)
        backup = fh.read(512)
    if backup != sec0:
        raise SystemExit("usb: installer MBR backup at LBA %d does not match sector 0" % (start - 1))
    with open("/tmp/wc-usbe2e-installed.img.clean", "wb") as fh:
        fh.write(open(disk, "rb").read())
    print("    ok: install -> base disk ready, MBR backup at LBA %d matches sector 0" % (start - 1))
    time.sleep(0.5)

    rec_iso = H.mkiso_variant("/tmp/wc-recovery.iso", "console de recuperation")

    def boot_recovery(disk_copy, logname):
        log, monp, qmpp = ("/tmp/wc-usbe2e-%s.log" % logname,
                           "/tmp/wc-usbe2e-%s-mon" % logname,
                           "/tmp/wc-usbe2e-%s-qmp" % logname)
        proc, mon = H.launch_vm(qd, rec_iso, disk_copy, log, monp, qmpp,
                                use_cd=True, net=False, boot_cd=True)
        qd._settings_wait(log, r"recovery: console opened", 60)
        time.sleep(0.4)
        return proc, mon, log

    def fsck_check(disk_copy):
        r = subprocess.run([sys.executable, os.path.join(H.ROOT, "tools", "wc-fsck.py"),
                            "check", disk_copy], capture_output=True, text=True)
        if r.returncode != 0 or "fsck: store ok" not in r.stdout:
            raise SystemExit("usb: wc-fsck.py check failed after repair:\\n" + r.stdout + r.stderr)

    # 3a. fsck: corrupt the first index entry, then F must repair it.
    d_fsck = "/tmp/wc-usbe2e-fsck.img"
    shutil.copyfile("/tmp/wc-usbe2e-installed.img.clean", d_fsck)
    with open(d_fsck, "r+b") as fh:
        fh.seek((start + 1) * 512)
        fh.write(b"\xff" * 64)                 # invalid file name in entry 0
    proc, mon, log = boot_recovery(d_fsck, "fsck")
    try:
        H.screenshot(mon, os.path.join(H.CAPTURES, "recovery-console.png"))
        print("    capture: captures/recovery-console.png (console de recuperation)")
        mark = qd._log_size(log)
        mon.key("f")
        qd._settings_wait_after(log, mark, r"recovery: fsck repaired 1 entries, files=\d+", 30)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "recovery-fsck.png"))
        print("    capture: captures/recovery-fsck.png (fsck: 1 entree corrompue retiree)")
    finally:
        qd._wc_close(proc, mon)
    fsck_check(d_fsck)
    files = H.read_store_files(d_fsck)
    if len(files) < 2:
        raise SystemExit("usb: fsck recovery dropped too many files: %r" % sorted(files))
    print("    ok: recovery F (fsck) -> corrupt entry dropped, store valid again (wc-fsck ok, files=%d)" % len(files))
    time.sleep(0.4)

    # 3b. MBR entry restore: erase the 0x99 entry, then M must rebuild it.
    d_mbr = "/tmp/wc-usbe2e-mbr.img"
    shutil.copyfile("/tmp/wc-usbe2e-installed.img.clean", d_mbr)
    with open(d_mbr, "r+b") as fh:
        fh.seek(446 + 16)
        fh.write(b"\x00" * 16)
    proc, mon, log = boot_recovery(d_mbr, "mbr")
    try:
        mark = qd._log_size(log)
        mon.key("m")
        qd._settings_wait_after(log, mark, r"recovery: mbr entry restored start=%d sectors=\d+ type=0x99" % start, 30)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "recovery-mbr.png"))
        print("    capture: captures/recovery-mbr.png (entree MBR 0x99 restauree)")
    finally:
        qd._wc_close(proc, mon)
    idx2, off2, start2, count2 = mbr_entry(d_mbr)
    if start2 != start:
        raise SystemExit("usb: restored MBR entry points at %d, expected %d" % (start2, start))
    fsck_check(d_mbr)
    print("    ok: recovery M (MBR) -> entry 0x99 restored at LBA %d, wc-fsck ok" % start)
    time.sleep(0.4)

    # 3c. Boot repair: wipe sector 0, then B must restore it from the backup.
    d_boot = "/tmp/wc-usbe2e-boot.img"
    shutil.copyfile("/tmp/wc-usbe2e-installed.img.clean", d_boot)
    with open(d_boot, "r+b") as fh:
        fh.seek(0)
        fh.write(b"\x00" * 512)
    proc, mon, log = boot_recovery(d_boot, "boot")
    try:
        mark = qd._log_size(log)
        mon.key("b")
        qd._settings_wait_after(log, mark, r"recovery: boot repaired source=mbr-backup lba=%d" % (start - 1), 30)
        time.sleep(0.4)
        H.screenshot(mon, os.path.join(H.CAPTURES, "recovery-demarrage.png"))
        print("    capture: captures/recovery-demarrage.png (MBR restaure depuis la sauvegarde)")
    finally:
        qd._wc_close(proc, mon)
    with open(d_boot, "rb") as fh:
        restored = fh.read(512)
    if restored[510:512] != b"\x55\xaa" or restored[0:3] == b"\x00\x00\x00":
        raise SystemExit("usb: boot repair did not restore a bootable MBR")
    if restored != sec0:
        raise SystemExit("usb: restored sector 0 differs from the installer MBR backup")
    if restored[446 + 16 + 4] != 0x99:
        raise SystemExit("usb: restored MBR has no 0x99 entry")
    fsck_check(d_boot)
    print("    ok: recovery B (boot) -> MBR restored from backup at LBA %d (boot code + 0x99), wc-fsck ok" % (start - 1))
    print("USB OK")


if __name__ == "__main__":
    main()
