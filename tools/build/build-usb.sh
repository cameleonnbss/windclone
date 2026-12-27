#!/bin/sh
# WindClone — build a bootable USB disk image from the hybrid ISO.
#
# The ISO produced by tools/build/build-iso.sh already carries the Limine BIOS MBR
# (bios-install) and the UEFI El Torito image, so it boots both as a CD-ROM
# and as a raw disk (USB stick or QEMU -drive). This script copies it to
# windclone-<version>-usb.img, makes sure the first MBR entry is marked
# bootable (0x80) with the 0x55AA signature, checks the result and writes
# build/usb-manifest.txt. `windclone-usb.img` is a symlink for scripts/tests.
#
# Usage: make usb   (or ./tools/build/build-usb.sh)
# Write to a USB stick with: dd if=windclone-<version>-usb.img of=/dev/sdX bs=4M
# SPDX-License-Identifier: MIT
set -eu

VERSION=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/include/version.h)
[ -n "$VERSION" ] || { echo "[build-usb] cannot read WC_VERSION" >&2; exit 1; }
ISO="windclone-${VERSION}.iso"
[ -f "$ISO" ] || { echo "[build-usb] missing $ISO - run make iso first" >&2; exit 1; }
IMG="windclone-${VERSION}-usb.img"

mkdir -p build
cp -f "$ISO" "$IMG"

# Make the first MBR partition entry bootable and keep the MBR signature.
python3 - "$IMG" <<'PY'
import struct, sys
path = sys.argv[1]
with open(path, "r+b") as fh:
    mbr = bytearray(fh.read(512))
    if mbr[510] != 0x55 or mbr[511] != 0xAA:
        sys.exit("[build-usb] image has no MBR signature (0x55AA)")
    changed = False
    first = None
    for i in range(4):
        off = 446 + i * 16
        ptype = mbr[off + 4]
        start, count = struct.unpack_from("<II", mbr, off + 8)
        if ptype != 0 and start != 0 and count != 0:
            first = (i, off, ptype, start, count)
            break
    if first is None:
        sys.exit("[build-usb] MBR has no partition entry pointing at the image")
    i, off, ptype, start, count = first
    if mbr[off] != 0x80:
        mbr[off] = 0x80
        changed = True
    if changed:
        fh.seek(0)
        fh.write(mbr)
    fh.seek(0)
    check = fh.read(512)
    if check[off] != 0x80:
        sys.exit("[build-usb] failed to set the bootable flag")
    print("[build-usb] MBR entry %d type=0x%02x boot=0x%02x start=%d sectors=%d"
          % (i, ptype, check[off], start, count))
PY

rm -f windclone-usb.img
ln -s "$IMG" windclone-usb.img

MANIFEST="build/usb-manifest.txt"
{
    echo "WindClone USB disk image manifest"
    echo "version: $VERSION"
    echo "image: $IMG"
    echo "symlink: windclone-usb.img -> $IMG"
    echo "size_bytes: $(wc -c < "$IMG")"
    echo "sha256: $(sha256sum "$IMG" | awk '{print $1}')"
    echo "boot: hybrid BIOS (Limine MBR) + UEFI (El Torito/ESP)"
    echo "entries: WindClone, WindClone 1280x720, WindClone 1920x1080,"
    echo "         WindClone (mode sans echec), Installer WindClone,"
    echo "         WindClone (installation automatique), WindClone (console de recuperation)"
    echo "usage: dd if=$IMG of=/dev/sdX bs=4M status=progress   then boot the USB stick"
} > "$MANIFEST"

echo "[build-usb] wrote $IMG ($(wc -c < "$IMG") bytes)"
echo "[build-usb] wrote $MANIFEST"
