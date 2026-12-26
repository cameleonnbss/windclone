"""fsck / repair / resize scenario on the installed disk image.

1. Install WindClone on a blank 96 MiB disk with the wizard.
2. Host tool wc-fsck.py: check clean store, corrupt an index entry and
   repair it, grow then shrink the 0x99 partition, check after each step.
3. Corrupt one store index entry on the image: boot the disk, the kernel
   ignores the bad entry, logs fsck: repaired / clean store saved and shows
   the repair banner. Reboot: store is clean, no banner.
4. Corrupt the store header: boot the disk, the kernel logs fsck: corruption
   detected, disk: recovery mode, empty store, existing data untouched and
   shows the recovery banner. wc-fsck.py repair then resets the store.

Captures written to captures/:
  fsck-reparation.png, fsck-recuperation.png
SPDX-License-Identifier: MIT
"""
import os
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

FSCK = os.path.join(H.ROOT, "tools", "tests", "wc-fsck.py")
MAGIC = b"WINDCLONE-DISK"


def fsck(*args, expect=0):
    r = subprocess.run([sys.executable, FSCK] + list(args), capture_output=True, text=True)
    sys.stdout.write("".join("      " + l + "\n" for l in r.stdout.splitlines()))
    if expect is not None and r.returncode != expect:
        raise SystemExit("wc-fsck.py %s exited %d (expected %d)\n%s%s" % (
            " ".join(args), r.returncode, expect, r.stdout, r.stderr))
    return r.stdout


def find_store(img):
    fh = open(img, "r+b")
    fh.seek(0)
    sec = fh.read(512)
    for i in range(4):
        off = 446 + i * 16
        if sec[off + 4] == 0x99:
            start, count = struct.unpack_from("<II", sec, off + 8)
            return fh, start, count
    fh.close()
    raise SystemExit("fsck: no 0x99 partition in image")


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    disk = H.fresh_disk("/tmp/wc-fsck-e2e.img", 96)

    # 1. Install.
    log, monp, qmpp = ("/tmp/wc-fscke2e-install.log",
                       "/tmp/wc-fscke2e-install-mon",
                       "/tmp/wc-fscke2e-install-qmp")
    proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
    try:
        H.run_wizard(qd, mon, log)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: install -> disk installed for fsck tests")

    # 2. Host-side check / repair / resize.
    out = fsck("check", disk)
    if "fsck: store ok" not in out or "etc/accounts" not in out:
        raise SystemExit("fsck: clean installed store not reported ok")
    print("    ok: fsck check -> clean store with /etc/accounts")

    # Corrupt entry 1's name (no NUL terminator): check fails, repair fixes it.
    fh, start, count = find_store(disk)
    fh.seek((start + 1) * 512 + 128)
    fh.write(b"\xff" * 64)
    fh.close()
    out = fsck("check", disk, expect=1)
    if "CORRUPT" not in out:
        raise SystemExit("fsck: corrupted entry was not detected by check")
    out = fsck("repair", disk)
    if "repaired 1 entries" not in out:
        raise SystemExit("fsck: repair did not report the dropped entry")
    out = fsck("check", disk)
    if "fsck: store ok" not in out:
        raise SystemExit("fsck: store not clean after host repair")
    print("    ok: fsck check + repair -> bad index entry detected, dropped, store clean")

    # Installed disk is 96 MiB: the data partition takes the rest after the
    # installed base image. Its start moves when the base grows, so derive the
    # expected grow size from the disk and partition start instead of pinning
    # a fixed MiB count. Shrink it to 76 MiB, then grow it back to the end.
    total_sectors = os.path.getsize(disk) // 512
    grow_sectors = total_sectors - start
    grow_mib = grow_sectors / 2048.0
    # Shrink target: 76 MiB when the installed base leaves room, otherwise
    # 4 MiB below the current partition (the base image can grow past 20 MiB,
    # which leaves less than 76 MiB on a 96 MiB disk).
    shrink_mib = min(76, int(grow_mib) - 4)
    if shrink_mib < 1:
        raise SystemExit("fsck: disk too small for resize scenario")
    out = fsck("resize", disk, str(shrink_mib))
    if "new_sectors=%d" % (shrink_mib * 2048) not in out:
        raise SystemExit("fsck: resize shrink did not set %d MiB partition" % shrink_mib)
    info = fsck("info", disk)
    if ("size_mib=%.1f" % shrink_mib) not in info:
        raise SystemExit("fsck: partition size after shrink is wrong")
    out = fsck("resize", disk, "grow")
    if "new_sectors=%d" % grow_sectors not in out:
        raise SystemExit("fsck: resize grow did not extend the partition to the disk end")
    info = fsck("info", disk)
    if "size_mib=%.1f" % grow_mib not in info:
        raise SystemExit("fsck: partition size after grow is wrong")
    out = fsck("check", disk)
    if "fsck: store ok" not in out:
        raise SystemExit("fsck: store broken after resize")
    print("    ok: fsck resize -> %.0f -> %d MiB -> grow to %.0f MiB, store still clean"
          % (grow_mib, shrink_mib, grow_mib))

    # 3. Kernel repair at boot: corrupt an index entry on the image.
    fh, start, count = find_store(disk)
    fh.seek((start + 1) * 512)
    fh.write(b"\xff" * 64)          # entry 0 name without NUL
    fh.close()
    log2, mon2p, qmp2p = ("/tmp/wc-fscke2e-repair.log",
                          "/tmp/wc-fscke2e-repair-mon",
                          "/tmp/wc-fscke2e-repair-qmp")
    proc2, mon2, W2, H2 = qd._wc_boot(iso, disk, log2, mon2p, qmp2p, use_cd=False)
    try:
        qd._settings_wait(log2, r"fsck: entry 0 invalid, ignored", 60)
        qd._settings_wait(log2, r"fsck: repaired 1 entries", 30)
        qd._settings_wait(log2, r"fsck: clean store saved", 30)
        time.sleep(0.6)
        H.screenshot(mon2, os.path.join(H.CAPTURES, "fsck-reparation.png"))
        print("    capture: captures/fsck-reparation.png (bandeau de reparation)")
        qd._settings_wait(log2, r"boot: startup demo complete", 30)
    finally:
        qd._wc_close(proc2, mon2)
    out = fsck("check", disk)
    if "fsck: store ok" not in out or "CORRUPT" in out:
        raise SystemExit("fsck: kernel did not save a clean store after repair")
    print("    ok: fsck boot -> bad entry ignored, store repaired and saved, banner shown")

    # Reboot: store clean, no repair banner.
    log3, mon3p, qmp3p = ("/tmp/wc-fscke2e-clean.log",
                          "/tmp/wc-fscke2e-clean-mon",
                          "/tmp/wc-fscke2e-clean-qmp")
    proc3, mon3, W3, H3 = qd._wc_boot(iso, disk, log3, mon3p, qmp3p, use_cd=False)
    try:
        qd._settings_wait(log3, r"fsck: store ok", 60)
        txt3 = open(log3, errors="replace").read()
        if "fsck: repaired" in txt3 or "corruption detected" in txt3:
            raise SystemExit("fsck: repair repeated on the clean store")
        time.sleep(0.4)
    finally:
        qd._wc_close(proc3, mon3)
    print("    ok: fsck boot -> second boot sees a clean store (fsck: store ok)")

    # 4. Header corruption -> recovery mode with a clean message.
    fh, start, count = find_store(disk)
    fh.seek(start * 512)
    fh.write(b"XXXXXXXXXXXXXX")
    fh.close()
    log4, mon4p, qmp4p = ("/tmp/wc-fscke2e-recovery.log",
                          "/tmp/wc-fscke2e-recovery-mon",
                          "/tmp/wc-fscke2e-recovery-qmp")
    proc4, mon4, W4, H4 = qd._wc_boot(iso, disk, log4, mon4p, qmp4p, use_cd=False)
    try:
        qd._settings_wait(log4, r"fsck: corruption detected: invalid store header", 60)
        qd._settings_wait(log4, r"disk: recovery mode, empty store, existing data untouched", 30)
        qd._settings_wait(log4, r"boot: startup demo complete", 30)
        time.sleep(0.6)
        H.screenshot(mon4, os.path.join(H.CAPTURES, "fsck-recuperation.png"))
        print("    capture: captures/fsck-recuperation.png (bandeau recuperation)")
    finally:
        qd._wc_close(proc4, mon4)
    out = fsck("repair", disk)
    if "store ok" not in out:
        raise SystemExit("fsck: host repair did not fix the corrupted header")
    out = fsck("check", disk)
    if "fsck: store ok" not in out:
        raise SystemExit("fsck: store not clean after header repair")
    print("    ok: fsck recovery -> corrupted header boots in recovery mode, wc-fsck.py repair resets it")
    print("FSCK OK")


if __name__ == "__main__":
    main()
