#!/usr/bin/env python3
"""Preuve QEMU NTFS (0.1.962) : ecriture d'un fichier de 4 Mio non resident,
relecture octet par octet dans l'invite, suppression de fichier-25.txt au
milieu du repertoire plein /Beaucoup (deux blocs INDX), puis controle de
l'index invite et wc-fsck cote hote.

Usage : python3 tools/qemu/ntfs_big.py [windclone-0.1.962.iso]
"""
import importlib.util
import os
import re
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
IMG = "/tmp/wc-ntfsbig.img"
LOG = "/tmp/wc-ntfsbig.log"
MON = "/tmp/wc-ntfsbig-mon"
QMP = "/tmp/wc-ntfsbig-qmp"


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
    ntfs_image.make(IMG)
    print("image NTFS : %s (%d octets, 4096 clusters de 4096)" %
          (IMG, os.path.getsize(IMG)))
    if run([sys.executable, FSCK, "check-fs", IMG]) != 0:
        raise SystemExit("image NTFS initiale non propre")

    print("\n== QEMU : ecriture 4 Mio, relecture, suppression au milieu de l'index ==")
    disk = qd._fresh_disk("ntfsbig")
    proc, mon, W, H = qd._wc_boot(iso, disk, LOG, MON, QMP, boot_cd=True,
                                  extra_disks=[IMG], mem=1024)
    mark = 0
    try:
        qd._settings_wait(LOG, r"boot: desktop ready", 90)
        time.sleep(0.8)
        mon.click(493, 104)                     # fermer A propos, garder terminal
        time.sleep(0.3)
        tw = min(800, W - 40)
        tx, ty = W - tw - 48, H - 40 - 400 - 60
        mon.click(tx + tw // 2, ty + 19)
        time.sleep(0.3)
        mark = len(open(LOG, errors="replace").read())
        mon.type_text("sh /tmp/ntfs_big.sh\n")
        deadline = time.time() + 30
        while time.time() < deadline:
            if "ntfs_big: mount rc=0" in open(LOG, errors="replace").read()[mark:]:
                break
            time.sleep(0.5)
        time.sleep(0.5)
        mon.type_text("ntfsbig /mnt/ntfs\n")
        deadline = time.time() + 120
        guest = ""
        while time.time() < deadline:
            guest = open(LOG, errors="replace").read()[mark:]
            if "shell: ntfsbig" in guest:
                break
            time.sleep(0.5)
    finally:
        qd._wc_close(proc, mon)
    guest = open(LOG, errors="replace").read()[mark:]
    lines = [l.rstrip("\r") for l in guest.splitlines()
             if re.search(r"ntfsbig:|ntfs_big:|shell: ntfsbig|mount: |cannot|FAIL", l)]
    print("\n".join(lines))
    for pat in ("ntfsbig: ecriture fichier /gros-4mio.bin taille 4194304 non resident",
                "ntfsbig: relecture 4194304 octets identiques ok",
                "ntfsbig: suppression /Beaucoup/fichier-25.txt avant=40 apres=39 absent=1 voisins=ok",
                "ntfsbig: index /Beaucoup coherent (39 entrees, voisins lisibles)",
                "ntfsbig: OK",
                "shell: ntfsbig done"):
        if pat not in guest:
            raise SystemExit("guest: marqueur absent: " + pat)
    if re.search(r"panic|page fault|fatal exception", guest, re.I):
        raise SystemExit("panne detectee dans le journal")

    print("\n== wc-fsck check-fs apres QEMU (index et MFT coherents) ==")
    if run([sys.executable, FSCK, "check-fs", IMG]) != 0:
        raise SystemExit("image NTFS incoherente apres ecriture/suppression")
    # Verifie sur disque que l'entree supprimee n'est plus dans les blocs INDX.
    data = open(IMG, "rb").read()
    if "fichier-25.txt".encode("utf-16-le") in data:
        raise SystemExit("fichier-25.txt encore present dans l'index NTFS")
    print("NTFS_BIG-TEST OK")


if __name__ == "__main__":
    main()
