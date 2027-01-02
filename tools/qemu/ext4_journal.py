#!/usr/bin/env python3
"""Preuve QEMU ext4 (0.1.962) : journal JBD2 non vide rejoue au montage.

L'image est un ext4 8 Mio sans metadata_csum. Une transaction du journal
contient le bloc de la table des inodes de la racine ; sur disque ce bloc est
zero. Le montage de /dev/sdb par le noyau rejoue le journal et restaure le
bloc. L'invite relit /mnt/ext2/journal-preuve.txt, puis l'hote verifie
wc-fsck, e2fsck -fn et que s_start est retombe a 0.

Usage : python3 tools/qemu/ext4_journal.py [windclone-0.1.962.iso]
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
spec = importlib.util.spec_from_file_location("qemu_desktop",
                                              os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

FSCK = os.path.join(ROOT, "tools", "tests", "wc-fsck.py")
IMG = "/tmp/wc-ext4jrnl.img"
LOG = "/tmp/wc-ext4jrnl.log"
MON = "/tmp/wc-ext4jrnl-mon"
QMP = "/tmp/wc-ext4jrnl-qmp"
MKE2FS = "/usr/sbin/mkfs.ext4"
DEBUGFS = "/usr/sbin/debugfs"
E2FSCK = "/usr/sbin/e2fsck"
CONTENT = b"JOURNAL-WINCLONE-OK\n"


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def put_be32(b, o, v):
    struct.pack_into(">I", b, o, v)


def jmap(img, inode, bs, lbn):
    flags = struct.unpack_from("<I", inode, 32)[0]
    if flags & 0x80000:
        ex = inode[40:100]
        entries = struct.unpack_from("<H", ex, 2)[0]
        depth = struct.unpack_from("<H", ex, 6)[0]
        assert depth == 0 and struct.unpack_from("<H", ex, 0)[0] == 0xF30A
        for i in range(entries):
            e = 12 + i * 12
            eb, ln, hi, lo = struct.unpack_from("<IHHI", ex, e)
            ln &= 0x7FFF
            if eb <= lbn < eb + ln:
                return ((hi << 32) | lo) + (lbn - eb)
    raise SystemExit("journal: bloc logique %d non mappe" % lbn)


def make_image():
    open("/tmp/wc-jf.txt", "wb").write(CONTENT)
    if os.path.exists(IMG):
        os.remove(IMG)
    with open(IMG, "wb") as fh:
        fh.truncate(8 * 1024 * 1024)
    subprocess.run([MKE2FS, "-q", "-F", "-O", "^metadata_csum", "-L", "WCJRNL", IMG],
                   check=True)
    subprocess.run([DEBUGFS, "-w", "-R", "write /tmp/wc-jf.txt /journal-preuve.txt", IMG],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    out = subprocess.run([DEBUGFS, "-R", "stat /journal-preuve.txt", IMG],
                         capture_output=True, text=True).stdout
    ino = int(re.search(r"Inode: (\d+)", out).group(1))
    img = bytearray(open(IMG, "rb").read())
    bs = 1024 << struct.unpack_from("<I", img, 1024 + 24)[0]
    ipg = struct.unpack_from("<I", img, 1024 + 40)[0]
    isz = struct.unpack_from("<I", img, 1024 + 88)[0]
    desc_size = 64 if struct.unpack_from("<I", img, 1024 + 96)[0] & 0x80 else 32
    gd = (struct.unpack_from("<I", img, 1024 + 20)[0] + 1) * bs
    it = struct.unpack_from("<I", img, gd + 8)[0]
    inode_off = it * bs + ((ino - 1) % ipg) * isz
    it_block = (it + ((ino - 1) % ipg) * isz // bs)
    good_block = bytes(img[it_block * bs:(it_block + 1) * bs])
    if good_block == b"\x00" * bs:
        raise SystemExit("bloc de table d'inodes inattendu")
    jino = bytearray(img[it * bs + 7 * isz:it * bs + 8 * isz])
    # Journal : superbloc existant, puis descripteur, bloc de donnees, commit.
    jsb_b = jmap(img, jino, bs, 0)
    jsb = bytearray(img[jsb_b * bs:jsb_b * bs + 1024])
    put_be32(jsb, 24, 1)                  # s_sequence
    put_be32(jsb, 28, 1)                  # s_start
    img[jsb_b * bs:jsb_b * bs + 1024] = jsb
    desc = bytearray(bs)
    put_be32(desc, 0, 0xC03B3998)
    put_be32(desc, 4, 1)                  # JBD2_DESCRIPTOR_BLOCK
    put_be32(desc, 8, 1)                  # sequence
    put_be32(desc, 12, it_block)          # bloc cible
    put_be32(desc, 16, 0)                 # checksum
    struct.pack_into(">H", desc, 20, 8)   # LAST_TAG
    commit = bytearray(bs)
    put_be32(commit, 0, 0xC03B3998)
    put_be32(commit, 4, 2)                # JBD2_COMMIT_BLOCK
    put_be32(commit, 8, 1)
    for lbn, data in ((1, desc), (2, good_block), (3, commit)):
        p = jmap(img, jino, bs, lbn)
        img[p * bs:(p + 1) * bs] = data
    # Corruption sur disque : l'inode du fichier perd ses pointeurs de blocs
    # (taille 20 pour 0 bloc alloue) ; la journal restaure la table entiere.
    img[inode_off:inode_off + 128] = img[inode_off:inode_off + 128][:40] + \
        b"\x00" * 68 + img[inode_off:inode_off + 128][108:128]
    struct.pack_into("<I", img, inode_off + 28, 0)
    # Le noyau doit voir le drapeau RECOVER et rejouer le journal.
    incompat = struct.unpack_from("<I", img, 1024 + 96)[0] | 0x4
    struct.pack_into("<I", img, 1024 + 96, incompat)
    open(IMG, "wb").write(img)
    print("image ext4 + journal : %s (bloc table inodes=%d, inode %d, "
          "journal s_start=1 sequence=1)" % (IMG, it_block, ino))
    return it_block, good_block


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    print("$ " + " ".join(cmd))
    if r.stdout:
        print(r.stdout.rstrip())
    if r.stderr:
        print(r.stderr.rstrip())
    return r.returncode


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone-0.1.962.iso")
    if not os.path.exists(iso):
        raise SystemExit("ISO introuvable: " + iso)
    it_block, good_block = make_image()
    print("\n== etat avant QEMU (journal non vide, inode 12 sans blocs) ==")
    if run([sys.executable, FSCK, "check-fs", IMG]) == 0:
        raise SystemExit("wc-fsck: la corruption avant rejeu n'est pas vue")
    r = subprocess.run([E2FSCK, "-fn", IMG], capture_output=True, text=True)
    print("$ e2fsck -fn " + IMG)
    print(r.stdout[-400:].rstrip())
    if r.returncode == 0:
        raise SystemExit("e2fsck -fn: image deja propre avant rejeu")

    print("\n== QEMU : montage /dev/sdb (fstab /mnt/ext2) et rejeu du journal ==")
    disk = qd._fresh_disk("ext4j")
    proc, mon, W, H = qd._wc_boot(iso, disk, LOG, MON, QMP, boot_cd=True,
                                  extra_disks=[IMG], mem=1024)
    mark = 0
    try:
        qd._settings_wait(LOG, r"boot: desktop ready", 90)
        time.sleep(0.8)
        mon.click(493, 104)
        time.sleep(0.3)
        tw = min(800, W - 40)
        tx, ty = W - tw - 48, H - 40 - 400 - 60
        mon.click(tx + tw // 2, ty + 19)
        time.sleep(0.3)
        mark = len(open(LOG, errors="replace").read())
        mon.type_text("sh /tmp/ext4_journal.sh\n")
        deadline = time.time() + 90
        guest = ""
        while time.time() < deadline:
            guest = open(LOG, errors="replace").read()[mark:]
            if "ext4jrnl: GUEST" in guest:
                break
            time.sleep(0.5)
    finally:
        qd._wc_close(proc, mon)
    guest = open(LOG, errors="replace").read()[mark:]
    lines = [l.rstrip("\r") for l in guest.splitlines()
             if re.search(r"ext4jrnl:|mount: |cannot|FAIL", l)]
    print("\n".join(lines))
    for pat in ("ext4jrnl: ext4jrnl_mount_rc ok", "ext4jrnl: ext4jrnl_content ok",
                "ext4jrnl: ok=4 bad=0", "ext4jrnl: GUEST OK"):
        if pat not in guest:
            raise SystemExit("guest: marqueur absent: " + pat)
    if re.search(r"panic|page fault|fatal exception", guest, re.I):
        raise SystemExit("panne detectee dans le journal")

    print("\n== etat apres QEMU (journal rejoue, metadonnees coherentes) ==")
    img = open(IMG, "rb").read()
    bs = 1024 << struct.unpack_from("<I", img, 1024 + 24)[0]
    if img[it_block * bs:(it_block + 1) * bs] != good_block:
        raise SystemExit("rejeu: bloc de table d'inodes non restaure")
    jsb_off = None
    ino8 = img[34 * bs + 7 * 256:34 * bs + 8 * 256]
    jsb_b = jmap(img, ino8, bs, 0)
    jsb = img[jsb_b * bs:jsb_b * bs + 1024]
    if be32(jsb, 28) != 0:
        raise SystemExit("rejeu: s_start du journal non remis a 0")
    incompat = struct.unpack_from("<I", img, 1024 + 96)[0]
    if incompat & 0x4:
        raise SystemExit("rejeu: drapeau RECOVER non efface")
    print("bloc table inodes restaure, journal s_start=0, RECOVER efface")
    if run([sys.executable, FSCK, "check-fs", IMG]) != 0:
        raise SystemExit("wc-fsck: image incoherente apres rejeu")
    if run([E2FSCK, "-fn", IMG]) != 0:
        raise SystemExit("e2fsck -fn: image incoherente apres rejeu")
    print("EXT4_JOURNAL-TEST OK")


if __name__ == "__main__":
    main()
