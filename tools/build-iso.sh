#!/bin/sh
# WindClone — assemble a BIOS + UEFI hybrid ISO, following the official
# Limine "BIOS/UEFI hybrid ISO creation" recipe (USAGE.md).
#
# The final live ISO is windclone-<version>.iso (version read from
# src/kernel/include/version.h) with the ISO9660 volume label WINDCLONE_<version>
# and application id "WindClone <version>". `windclone.iso` is a symlink to
# it, kept for scripts and tests that use the historical name.
#
# Contents (documented in docs/ISO.md and build/iso-manifest.txt):
#   /boot/kernel.elf            WindClone kernel (C + asm, freestanding)
#   /boot/initrd.tar            rootfs/ + /bin userland programs (ustar)
#   /boot/install.img           bootable base-system image (installer payload)
#   /boot/limine.conf           boot menu: WindClone, resolutions, safe mode,
#                               Installer WindClone
#   /boot/limine-bios.sys       Limine BIOS stage 3
#   /boot/safemode.flag         marker module: safe mode boot
#   /boot/installer.flag        marker module: start installer wizard at boot
#   /boot/autoinstall.cfg       answer file for the unattended install entry
#   /boot/recovery.flag         marker module: recovery console at boot
#   /limine-bios-cd.bin         El Torito BIOS boot image
#   /limine-uefi-cd.bin         El Torito UEFI boot image
#   /EFI/BOOT/BOOTX64.EFI       UEFI x86_64 loader
#   /EFI/BOOT/BOOTIA32.EFI      UEFI x86 loader
#
# The base image (build/windclone-base.iso, written raw to the disk by the
# installer) is built first without the payload so the installer never
# carries a copy of itself; its limine.conf drops the /Installer entry and
# every boot/install.img module line.
#
# Run from the repository root. SPDX-License-Identifier: MIT
set -eu

VERSION=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/include/version.h)
[ -n "$VERSION" ] || { echo "[build-iso] cannot read WC_VERSION from src/kernel/include/version.h" >&2; exit 1; }
VOLID=$(printf 'WINDCLONE_%s' "$VERSION" | tr 'a-z.' 'A-Z_')
ISO="windclone-${VERSION}.iso"
BASE_ISO="build/windclone-base.iso"
KERNEL="build/kernel.elf"
INITRD="build/initrd.tar"
LIMINE_DIR="limine"

for f in "$KERNEL" "$INITRD" limine.conf \
         "$LIMINE_DIR/limine-bios-cd.bin" "$LIMINE_DIR/limine-uefi-cd.bin" \
         "$LIMINE_DIR/limine-bios.sys" "$LIMINE_DIR/BOOTX64.EFI" "$LIMINE_DIR/BOOTIA32.EFI"; do
    [ -e "$f" ] || { echo "[build-iso] missing $f - run ./tools/fetch-limine.sh first"; exit 1; }
done

assemble_isodir() {
    with_install="$1"
    rm -rf isodir
    mkdir -p isodir/boot isodir/EFI/BOOT

    # Kernel + boot config (limine.conf / limine-bios.sys must be in one of
    # root, limine/, boot/, boot/limine/ — we use boot/)
    cp "$KERNEL"                         isodir/boot/kernel.elf
    cp "$INITRD"                         isodir/boot/initrd.tar
    cp limine.conf                       isodir/boot/limine.conf
    cp "$LIMINE_DIR/limine-bios.sys"     isodir/boot/limine-bios.sys

    # Marker modules read by the kernel through initrd_has_module().
    printf 'safemode\n' > isodir/boot/safemode.flag
    printf 'installer\n' > isodir/boot/installer.flag
    printf 'recovery\n' > isodir/boot/recovery.flag
    cp "${WC_AUTOINSTALL_CFG:-config/autoinstall.cfg}" isodir/boot/autoinstall.cfg

    # UEFI fallback loaders (also what the UEFI firmware loads from ESP)
    cp "$LIMINE_DIR/BOOTX64.EFI"         isodir/EFI/BOOT/BOOTX64.EFI
    cp "$LIMINE_DIR/BOOTIA32.EFI"        isodir/EFI/BOOT/BOOTIA32.EFI

    # El Torito boot catalog pieces (can live anywhere in the tree)
    cp "$LIMINE_DIR/limine-bios-cd.bin"  isodir/limine-bios-cd.bin
    cp "$LIMINE_DIR/limine-uefi-cd.bin"  isodir/limine-uefi-cd.bin

    if [ "$with_install" = 1 ]; then
        cp "$BASE_ISO" isodir/boot/install.img
    else
        # Base image (installed system): drop the Installer entry and every
        # boot/install.img module line so no entry points at a missing file.
        awk '
            BEGIN { skip = 0 }
            /^\// {
                if ($0 ~ /^\/Installer[[:space:]]/) { skip = 1; next }
                if ($0 ~ /^\/WindClone \(installation automatique\)/) { skip = 1; next }
                skip = 0
            }
            skip { next }
            /^[[:space:]]*module_path:[[:space:]]*boot\(\):\/boot\/install\.img[[:space:]]*$/ { next }
            /^[[:space:]]*module_path:[[:space:]]*boot\(\):\/boot\/autoinstall\.cfg[[:space:]]*$/ { next }
            /^[[:space:]]*cmdline:[[:space:]]*autoinstall[[:space:]]*$/ { next }
            { print }
        ' limine.conf > isodir/boot/limine.conf
    fi
}

build_iso() {
    out="$1"
    rm -f "$out"
    xorriso -as mkisofs -no-pad -R -r -J \
        -V "$VOLID" \
        -A "WindClone ${VERSION}" \
        -sysid "WINDCLONE" \
        -b limine-bios-cd.bin \
        -no-emul-boot -boot-load-size 4 -boot-info-table \
        --efi-boot limine-uefi-cd.bin \
        -efi-boot-part --efi-boot-image --protective-msdos-label \
        isodir -o "$out"

    # Make the hybrid MBR bootable when the image is dd'd to a USB stick or
    # written raw to a disk by the installer. Use the prebuilt host tool; fall
    # back to compiling limine.c.
    if [ -x "$LIMINE_DIR/limine.exe" ] && "$LIMINE_DIR/limine.exe" --version >/dev/null 2>&1; then
        "$LIMINE_DIR/limine.exe" bios-install "$out"
    elif [ -f "$LIMINE_DIR/limine.c" ]; then
        ${CC:-cc} -O2 -std=c11 "$LIMINE_DIR/limine.c" -o build/limine-host \
            && ./build/limine-host bios-install "$out" \
            || echo "[build-iso] WARNING: could not build limine host tool; ISO still boots from CD/UEFI."
    else
        echo "[build-iso] NOTE: skipped bios-install (no host tool); ISO still boots from CD/UEFI."
    fi
}

mkdir -p build

# 1. Base image: boots live, no install payload. The installer copies this.
assemble_isodir 0
build_iso "$BASE_ISO"
echo "[build-iso] wrote $BASE_ISO ($(wc -c < "$BASE_ISO") bytes)"

# 2. Final live ISO: base + initrd + payload + installer entry.
assemble_isodir 1
build_iso "$ISO"
echo "[build-iso] wrote $ISO ($(wc -c < "$ISO") bytes)"

# 3. Historical name used by scripts and tests: symlink to the versioned ISO.
rm -f windclone.iso
ln -s "$ISO" windclone.iso

# 4. Manifest: what the image contains, its labels, boot entries and hashes.
MANIFEST="build/iso-manifest.txt"
{
    echo "WindClone ISO manifest"
    echo "version: $VERSION"
    echo "iso: $ISO"
    echo "size_bytes: $(wc -c < "$ISO")"
    echo "sha256: $(sha256sum "$ISO" | awk '{print $1}')"
    echo "volume_id: $VOLID"
    echo "application_id: WindClone $VERSION"
    echo "boot: hybrid BIOS (El Torito no-emul) + UEFI (El Torito + ESP), Limine"
    echo "base_image: $BASE_ISO ($(wc -c < "$BASE_ISO") bytes)"
    echo
    echo "boot_entries:"
    grep '^/' isodir/boot/limine.conf | sed 's/^/  /'
    echo
    echo "files:"
    (cd isodir && find . -type f | sort | while read -r f; do
        printf '  %10s  %s  %s\n' "$(wc -c < "$f")" "$(sha256sum "$f" | awk '{print $1}')" "${f#./}"
    done)
    echo
    echo "marker modules:"
    echo "  boot/safemode.flag        -> kernel safe mode"
    echo "  boot/installer.flag       -> installer wizard starts at boot"
    echo "  boot/autoinstall.cfg      -> unattended install answer file"
    echo "  boot/recovery.flag        -> recovery console (fsck, MBR, boot repair)"
} > "$MANIFEST"
echo "[build-iso] wrote $MANIFEST"
echo "[build-iso] boot menu:"
grep '^/' isodir/boot/limine.conf | sed 's/^/    /'
