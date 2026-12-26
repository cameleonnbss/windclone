#!/bin/sh
# WindClone — verify a built ISO: name, labels/menu manifest, contents, and
# that it boots in QEMU (BIOS, plus UEFI when OVMF is available).
#
# Usage: tools/ci/verify-iso.sh [windclone-<version>.iso]
# SPDX-License-Identifier: MIT
set -eu

ISO="${1:-}"
if [ -z "$ISO" ]; then
    ISO=$(ls -1 windclone-*.iso 2>/dev/null | sort | tail -n1 || true)
fi
[ -n "$ISO" ] || { echo "[verify-iso] no windclone-*.iso found" >&2; exit 1; }
[ -f "$ISO" ] || { echo "[verify-iso] missing $ISO" >&2; exit 1; }

VERSION=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/include/version.h)
case "$ISO" in
    windclone-*.iso) ;;
    *) echo "[verify-iso] FAIL: ISO name '$ISO' is not windclone-<version>.iso" >&2; exit 1 ;;
esac
case "$ISO" in
    *"$VERSION"*.iso) ;;
    *) echo "[verify-iso] FAIL: ISO name '$ISO' does not carry version $VERSION" >&2; exit 1 ;;
esac

MANIFEST="build/iso-manifest.txt"
[ -f "$MANIFEST" ] || { echo "[verify-iso] FAIL: $MANIFEST missing (run make iso)" >&2; exit 1; }
grep -q "^iso: $ISO$" "$MANIFEST" || { echo "[verify-iso] FAIL: manifest does not match $ISO" >&2; exit 1; }
grep -q "^volume_id: WINDCLONE_" "$MANIFEST" || { echo "[verify-iso] FAIL: no volume label in manifest" >&2; exit 1; }
for entry in "/WindClone" "mode sans echec" "/Installer WindClone" "installation automatique" "console de recuperation"; do
    grep -qF "$entry" "$MANIFEST" || { echo "[verify-iso] FAIL: boot menu entry '$entry' missing from manifest" >&2; exit 1; }
done
echo "[verify-iso] manifest ok: $ISO, $(grep '^volume_id:' "$MANIFEST")"

if command -v xorriso >/dev/null 2>&1; then
    xorriso -indev "$ISO" -report_el_torito plain -report_system_area plain 2>/dev/null \
        | grep -qiE "El Torito|MBR|GPT" \
        || { echo "[verify-iso] FAIL: ISO has no El Torito / hybrid boot record" >&2; exit 1; }
    echo "[verify-iso] boot records present (El Torito + hybrid MBR)"
fi

echo "[verify-iso] QEMU BIOS boot check..."
python3 tools/ci/boot-check.py "$ISO" 240
echo "[verify-iso] QEMU UEFI boot check..."
if python3 tools/ci/boot-check.py "$ISO" 240 uefi; then
    echo "[verify-iso] UEFI boot ok"
else
    echo "[verify-iso] FAIL: UEFI boot check failed" >&2
    exit 1
fi
echo "[verify-iso] OK: $ISO boots on BIOS and UEFI"
