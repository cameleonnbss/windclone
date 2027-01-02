#!/usr/bin/env python3
"""Manifeste stable de distribution a cote de l'ISO WindClone.

Produit trois fichiers a cote de windclone.iso :
  windclone-version.txt   version publiee
  windclone.iso.sha256    somme SHA-256 au format sha256sum
  windclone-dist.txt      version, nom de l'ISO et somme SHA-256
SPDX-License-Identifier: MIT
"""
import hashlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def iso_version():
    with open(os.path.join(ROOT, "src", "kernel", "include", "version.h"), encoding="utf-8") as fh:
        text = fh.read()
    m = re.search(r'#define\s+WC_VERSION\s+"([0-9.]+)"', text)
    if not m:
        raise SystemExit("mkdist: WC_VERSION introuvable dans version.h")
    return m.group(1)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
    if not os.path.exists(iso):
        raise SystemExit("mkdist: ISO introuvable: %s" % iso)
    ver = iso_version()
    h = hashlib.sha256()
    size = 0
    with open(iso, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
            size += len(chunk)
    sha = h.hexdigest()
    outdir = os.path.dirname(iso) or "."
    with open(os.path.join(outdir, "windclone-version.txt"), "w", encoding="utf-8") as fh:
        fh.write(ver + "\n")
    with open(os.path.join(outdir, "windclone.iso.sha256"), "w", encoding="utf-8") as fh:
        fh.write("%s  %s\n" % (sha, os.path.basename(iso)))
    with open(os.path.join(outdir, "windclone-dist.txt"), "w", encoding="utf-8") as fh:
        fh.write("version=%s\niso=%s\nbytes=%d\nsha256=%s\n" %
                 (ver, os.path.basename(iso), size, sha))
    print("mkdist: version=%s iso=%s bytes=%d sha256=%s fichiers=windclone-version.txt,windclone.iso.sha256,windclone-dist.txt"
          % (ver, os.path.basename(iso), size, sha))


if __name__ == "__main__":
    main()
