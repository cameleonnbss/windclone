#!/usr/bin/env python3
"""Preuve QEMU wc-fsck (0.1.951) : images corrompues NTFS (repertoire a
index deborde en $INDEX_ALLOCATION) et ext4 avec metadata_csum, verification,
reparation avec recalcul des sommes, puis relecture invite des fichiers NTFS
et ext4.

Usage : python3 tools/qemu/wcfsck.py [windclone-0.1.951.iso]
"""
import importlib.util
import os
import re
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import ntfs_image  # noqa: E402

spec = importlib.util.spec_from_file_location("qemu_desktop",
                                              os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

FSCK = os.path.join(ROOT, "tools", "tests", "wc-fsck.py")
NTFS_IMG = "/tmp/wc-wcfsck-ntfs.img"
EXT4_IMG = "/tmp/wc-wcfsck-ext4.img"
LOG = "/tmp/wc-wcfsck.log"
MON = "/tmp/wc-wcfsck-mon"
QMP = "/tmp/wc-wcfsck-qmp"
MKE2FS = "/usr/sbin/mkfs.ext4"
DEBUGFS = "/usr/sbin/debugfs"
E2FSCK = "/usr/sbin/e2fsck"

NTFS_DATA = ntfs_image.nonresident_content()
EXT4_DATA = b"EXT4-DEBUT-LONG\n" + b"0123456789" * 550 + b"\nEXT4-FIN-LONG\n"


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    print("$ " + " ".join(cmd))
    if r.stdout:
        print(r.stdout.rstrip())
    if r.stderr:
        print(r.stderr.rstrip())
    return r.returncode


def make_corrupted_ext4():
    for f in ("/tmp/wc-ext4-payload.txt", "/tmp/wc-ext4-orphelin.txt", "/tmp/wc-ext4-casse.txt"):
        pass
    open("/tmp/wc-ext4-payload.txt", "wb").write(EXT4_DATA)
    open("/tmp/wc-ext4-orphelin.txt", "wb").write(b"orphelin\n")
    open("/tmp/wc-ext4-casse.txt", "wb").write(b"entree cassee\n")
    if os.path.exists(EXT4_IMG):
        os.remove(EXT4_IMG)
    with open(EXT4_IMG, "wb") as fh:
        fh.truncate(8 * 1024 * 1024)
    subprocess.run([MKE2FS, "-q", "-F", "-O", "metadata_csum", "-L", "WCEXT4", EXT4_IMG],
                   check=True)
    for fname, content in (("nom-trop-long.txt", b"nom trop long\n"),
                           ("bloc-inexistant.txt", b"bloc perdu\n"),
                           ("taille-folle.txt", b"taille folle\n"),
                           ("double-a.txt", b"double-a\n"),
                           ("double-b.txt", b"double-b\n")):
        p = "/tmp/wc-ext4-" + fname
        open(p, "wb").write(content)
    for cmd in ("write /tmp/wc-ext4-payload.txt /rapport-ext4.txt",
                "write /tmp/wc-ext4-orphelin.txt /orphelin.txt",
                "write /tmp/wc-ext4-casse.txt /casse.txt",
                "write /tmp/wc-ext4-nom-trop-long.txt /nom-trop-long.txt",
                "write /tmp/wc-ext4-bloc-inexistant.txt /bloc-inexistant.txt",
                "write /tmp/wc-ext4-taille-folle.txt /taille-folle.txt",
                "write /tmp/wc-ext4-double-a.txt /double-a.txt",
                "write /tmp/wc-ext4-double-b.txt /double-b.txt"):
        subprocess.run([DEBUGFS, "-w", "-R", cmd, EXT4_IMG],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    # L'inode 13 (orphelin.txt) reste alloue apres suppression de son entree.
    subprocess.run([DEBUGFS, "-w", "-R", "unlink /orphelin.txt", EXT4_IMG],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    bmap = subprocess.run([DEBUGFS, "-R", "bmap /rapport-ext4.txt 0", EXT4_IMG],
                          capture_output=True, text=True)
    m = re.search(r"(\d+)", bmap.stdout)
    fileblk = int(m.group(1)) if m else 0
    img = bytearray(open(EXT4_IMG, "rb").read())
    bs = 1024 << struct.unpack_from("<I", img, 1024 + 24)[0]
    gd = (1 if struct.unpack_from("<I", img, 1024 + 20)[0] == 0 else 2) * bs
    bb = struct.unpack_from("<I", img, gd)[0]
    it = struct.unpack_from("<I", img, gd + 8)[0]
    inode_size = struct.unpack_from("<I", img, 1024 + 88)[0]
    # 1) superbloc : compteur de blocs libres faux.
    free_b = struct.unpack_from("<I", img, 1024 + 12)[0]
    struct.pack_into("<I", img, 1024 + 12, free_b - 7)
    # 2) bitmap : premier bloc du fichier marque libre.
    if fileblk:
        idx = fileblk - struct.unpack_from("<I", img, 1024 + 20)[0]
        img[bb * bs + (idx >> 3)] &= ~(1 << (idx & 7))
    # 3) date : mtime de l'inode 12 mise a zero.
    struct.pack_into("<I", img, it * bs + 11 * inode_size + 16, 0)
    # 4) entree de repertoire /casse.txt pointe vers un inode hors bornes.
    pos = img.find(b"casse.txt")
    if pos > 8:
        struct.pack_into("<I", img, pos - 8, 99999)
    # 5) bloc de l'orphelin laisse alloue (inode 13) : detecte par le fsck.
    # 6) entree de nom trop long : name_len=255 pour un nom de 16 octets.
    p = img.find(b"nom-trop-long.txt")
    if p > 8:
        img[p - 2] = 255
    # 7) entree pointant vers un bloc inexistant : extent du fichier
    #    /bloc-inexistant.txt pointe vers le bloc 999999.
    def inode_of(path):
        out = subprocess.run([DEBUGFS, "-R", "stat " + path, EXT4_IMG],
                             capture_output=True, text=True).stdout
        m = re.search(r"Inode: (\d+)", out)
        return int(m.group(1)) if m else 0

    def inode_off(ino):
        g = (ino - 1) // (struct.unpack_from("<I", img, 1024 + 40)[0])
        i = (ino - 1) % (struct.unpack_from("<I", img, 1024 + 40)[0])
        gd2 = gd + g * (64 if struct.unpack_from("<I", img, 1024 + 96)[0] & 0x80 else 32)
        it2 = struct.unpack_from("<I", img, gd2 + 8)[0]
        return it2 * bs + i * inode_size

    def extent_start(io2):
        base = io2 + 40
        if struct.unpack_from("<H", img, base)[0] != 0xF30A:
            return None
        ln = struct.unpack_from("<H", img, base + 12 + 4)[0] & 0x7FFF
        start = (struct.unpack_from("<H", img, base + 12 + 6)[0] << 32) | \
            struct.unpack_from("<I", img, base + 12 + 8)[0]
        return ln, base + 12 + 8

    ino_bad = inode_of("/bloc-inexistant.txt")
    if ino_bad:
        io2 = inode_off(ino_bad)
        ext = extent_start(io2)
        if ext:
            struct.pack_into("<I", img, ext[1], 999999)
            struct.pack_into("<H", img, ext[1] - 2, 0)
    # 8) taille superieure aux blocs alloues : /taille-folle.txt (1 bloc).
    ino_taille = inode_of("/taille-folle.txt")
    if ino_taille:
        io2 = inode_off(ino_taille)
        struct.pack_into("<I", img, io2 + 4, 3 * bs)
    # 9) double allocation : /double-b.txt pointe sur le bloc de /double-a.txt.
    ino_da = inode_of("/double-a.txt")
    ino_db = inode_of("/double-b.txt")
    if ino_da and ino_db:
        ea = extent_start(inode_off(ino_da))
        eb = extent_start(inode_off(ino_db))
        if ea and eb:
            struct.pack_into("<I", img, eb[1], struct.unpack_from("<I", img, ea[1])[0])
            struct.pack_into("<H", img, eb[1] - 2, 0)
    open(EXT4_IMG, "wb").write(img)
    print("image ext4 corrompue (metadata_csum) : %s (%d octets, premier bloc=%d)" %
          (EXT4_IMG, len(img), fileblk))


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone-0.1.951.iso")
    if not os.path.exists(iso):
        raise SystemExit("ISO introuvable: " + iso)
    print("== fabrication des images corrompues ==")
    ntfs_image.make(NTFS_IMG, corrupt=True)
    make_corrupted_ext4()

    print("\n== wc-fsck check-fs (erreurs attendues) ==")
    r1 = run([sys.executable, FSCK, "check-fs", NTFS_IMG])
    r2 = run([sys.executable, FSCK, "check-fs", EXT4_IMG])
    if r1 != 1 or r2 != 1:
        raise SystemExit("check-fs doit detecter la corruption (rc=%d/%d)" % (r1, r2))
    out2 = subprocess.run([sys.executable, FSCK, "check-fs", EXT4_IMG],
                          capture_output=True, text=True).stdout
    for pat in ("chemin /nom-trop-long.txt: nom trop long",
                "chemin /bloc-inexistant.txt: inode ",
                "entree vers un bloc inexistant 999999",
                "chemin /taille-folle.txt: inode ",
                "taille ",
                "bloc ",
                "alloue a plusieurs fichiers: /double-a.txt, /double-b.txt"):
        if pat not in out2:
            raise SystemExit("check-fs ext4: signalement absent: " + pat)

    print("\n== e2fsck -fn avant reparation (doit signaler la corruption) ==")
    if run([E2FSCK, "-fn", EXT4_IMG]) == 0:
        raise SystemExit("e2fsck -fn ne signale aucune erreur avant reparation")

    print("\n== wc-fsck repair-fs (journal des corrections) ==")
    r3 = run([sys.executable, FSCK, "repair-fs", NTFS_IMG])
    cmd4 = [sys.executable, FSCK, "repair-fs", EXT4_IMG]
    p4 = subprocess.run(cmd4, capture_output=True, text=True)
    print("$ " + " ".join(cmd4))
    print(p4.stdout.rstrip())
    out4 = p4.stdout
    r4 = p4.returncode
    if r3 != 0 or r4 != 0:
        raise SystemExit("repair-fs a echoue (rc=%d/%d)" % (r3, r4))
    if "deplacee dans /lost+found" not in out4:
        raise SystemExit("repair-fs ext4: nom trop long non deplace dans /lost+found")

    print("\n== wc-fsck check-fs (relecture apres reparation) ==")
    if run([sys.executable, FSCK, "check-fs", NTFS_IMG]) != 0:
        raise SystemExit("NTFS pas propre apres reparation")
    if run([sys.executable, FSCK, "check-fs", EXT4_IMG]) != 0:
        raise SystemExit("ext4 pas propre apres reparation")
    if run([E2FSCK, "-fn", EXT4_IMG]) != 0:
        raise SystemExit("e2fsck refuse l'image ext4 reparee")

    print("\n== QEMU : montage NTFS lecture seule + ext4, relecture des fichiers ==")
    disk = qd._fresh_disk("wcfsck")
    proc, mon, W, H = qd._wc_boot(iso, disk, LOG, MON, QMP, boot_cd=True,
                                  extra_disks=[NTFS_IMG, EXT4_IMG], mem=1024)
    mark = 0
    try:
        time.sleep(0.8)
        mon.click(493, 104)                     # fermer A propos, garder terminal
        time.sleep(0.3)
        tw = min(800, W - 40)
        tx, ty = W - tw - 48, H - 40 - 400 - 60
        mon.click(tx + tw // 2, ty + 19)
        time.sleep(0.3)
        mark = len(open(LOG, errors="replace").read())
        mon.type_text("sh /tmp/wcfsck.sh\n")
        deadline = time.time() + 90
        guest = ""
        while time.time() < deadline:
            guest = open(LOG, errors="replace").read()[mark:]
            if "wcfsck: GUEST" in guest:
                break
            time.sleep(0.5)
    finally:
        qd._wc_close(proc, mon)
    guest = open(LOG, errors="replace").read()[mark:]
    lines = [l.rstrip("\r") for l in guest.splitlines()
             if re.search(r"wcfsck:|ext2: fstab|mount: |cannot|FAIL", l)]
    print("\n".join(lines))
    if "wcfsck: GUEST OK" not in guest or "bad=0" not in guest:
        raise SystemExit("guest: relecture NTFS/ext4 en echec")
    if "wcfsck: ntfs_resident ok" not in guest or "wcfsck: ntfs_long_size ok" not in guest:
        raise SystemExit("guest: fichiers NTFS non relus")
    if "wcfsck: ntfs_many_ls ok" not in guest or "wcfsck: ntfs_many_last ok" not in guest:
        raise SystemExit("guest: repertoire NTFS $INDEX_ALLOCATION non lu")
    if "wcfsck: ext4_size ok" not in guest or "wcfsck: ext4_first ok" not in guest:
        raise SystemExit("guest: fichier ext4 non relu")
    if "wcfsck: ext4_recup_ok" not in guest or "wcfsck: ext4_double_ok" not in guest:
        raise SystemExit("guest: fichiers repares non relus")
    if re.search(r"panic|page fault|fatal exception", guest, re.I):
        raise SystemExit("panne detectee dans le journal")
    print("\nWCFSCK-TEST OK")


if __name__ == "__main__":
    main()
