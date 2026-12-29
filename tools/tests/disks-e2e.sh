#!/bin/bash
# WindClone multi-disk end-to-end test.
#
# Creates three ATA images of different sizes and filesystems:
#   D: 64 MiB FAT16 superfloppy (WIN16)
#   E: 96 MiB FAT32 superfloppy (WIN32, long file names)
#   F: 3 MiB disk with an MBR partition holding a 2 MiB FAT12 volume (WIN12)
# Boots them together in QEMU, drives the shell and the Explorer/Bloc-notes,
# reboots on the same images, and finally verifies every image from the host
# with mtools.  Screenshot: /tmp/wc-disks-explorer.png
#
# Usage: tools/tests/disks-e2e.sh [windclone.iso]
set -e
cd "$(dirname "$0")/../.."

ISO=${1:-windclone.iso}
WORK=${WC_DISKS_WORK:-/tmp/wc-disks-e2e}
D16="$WORK/d16.img"
D32="$WORK/d32.img"
PART="$WORK/mbr-part.img"
DMBR="$WORK/mbr.img"

for tool in mkfs.fat mcopy mdir python3 qemu-system-x86_64; do
    command -v "$tool" >/dev/null 2>&1 || { echo "disks-e2e: missing $tool" >&2; exit 1; }
done

rm -rf "$WORK"
mkdir -p "$WORK"

truncate -s 64M "$D16"
mkfs.fat -F 16 -n WIN16 "$D16" >/dev/null
printf 'hello from fat16\n' > "$WORK/f16.txt"
mcopy -i "$D16" "$WORK/f16.txt" ::/FROM16.TXT

truncate -s 96M "$D32"
mkfs.fat -F 32 -n WIN32 "$D32" >/dev/null
printf 'hello from fat32\n' > "$WORK/f32.txt"
printf 'long name on fat32\n' > "$WORK/long.txt"
mcopy -i "$D32" "$WORK/f32.txt" ::/FROM32.TXT
mcopy -i "$D32" "$WORK/long.txt" ::/LongFileName32.txt

# MBR disk: primary partition 1 starts at LBA 2048 and is 4096 sectors (2 MiB).
truncate -s $((4096 * 512)) "$PART"
mkfs.fat -F 12 -n WIN12 "$PART" >/dev/null
printf 'hello from mbr partition\n' > "$WORK/mbr.txt"
mcopy -i "$PART" "$WORK/mbr.txt" ::/TWELVE.TXT
python3 - "$PART" "$DMBR" <<'PY'
import struct, sys
part = open(sys.argv[1], "rb").read()
mbr = bytearray(512)
mbr[446] = 0x80
mbr[447:450] = b"\xfe\xff\xff"
mbr[450] = 0x06
mbr[451:454] = b"\xfe\xff\xff"
mbr[454:458] = struct.pack("<I", 2048)
mbr[458:462] = struct.pack("<I", len(part) // 512)
mbr[510:512] = b"\x55\xaa"
with open(sys.argv[2], "wb") as f:
    f.write(bytes(mbr))
    f.write(b"\0" * (2048 * 512 - 512))
    f.write(part)
PY

python3 tools/tests/disks-qemu.py "$ISO" "$WORK" all \
    || { echo "FAIL: disks-e2e QEMU run" >&2; exit 1; }

# Host-side proof: inspect the real images with mtools after both boots.
echo "    checking disk images with mtools"
expect_file() {
    local img=$1 path=$2 want=$3 what=$4
    local got
    got=$(mcopy -i "$img" "::$path" - 2>/dev/null | tr -d '\r') || {
        echo "FAIL: $what: $path missing from $img" >&2; exit 1; }
    [ "$got" = "$want" ] || {
        echo "FAIL: $what: $path contains '$got', want '$want'" >&2; exit 1; }
}
expect_dir() {
    local img=$1 path=$2 want=$3 what=$4
    mdir -i "$img" "::$path" >/dev/null 2>&1 || {
        echo "FAIL: $what: directory $path missing from $img" >&2; exit 1; }
}
expect_file "$D16" "FROM16.TXT" "hello from fat16" "FAT16"
expect_file "$D16" "BACK.TXT" "hello from fat16" "FAT16 cross-disk copy"
expect_file "$D16" "NOTE.TXT" "hello from fat16" "FAT16 notewin save dialog"
expect_dir  "$D16" "UIFOLDER" "" "FAT16 explorer folder"
expect_file "$D32" "FROM32.TXT" "hello from fat32" "FAT32"
expect_file "$D32" "COPY.TXT" "hello from fat16" "FAT32 cross-disk copy"
expect_file "$D32" "FROM16.TXT" "hello from fat16" "FAT32 explorer paste"
expect_file "$D32" "LongFileName32.txt" "long name on fat32" "FAT32 LFN"

# FAT12 sits inside the MBR primary partition at byte offset 2048*512.
mcopy -i "$DMBR@@$((2048 * 512))" ::/TWELVE.TXT - 2>/dev/null | grep -q "hello from mbr partition" \
    || { echo "FAIL: MBR/FAT12 TWELVE.TXT missing" >&2; exit 1; }
mcopy -i "$DMBR@@$((2048 * 512))" ::/SMALL.TXT - 2>/dev/null | grep -q "fat12" \
    || { echo "FAIL: MBR/FAT12 SMALL.TXT missing" >&2; exit 1; }
mdir -i "$DMBR@@$((2048 * 512))" ::/ 2>/dev/null | grep -q "WIN12" \
    || { echo "FAIL: MBR/FAT12 label WIN12 missing" >&2; exit 1; }

[ -s /tmp/wc-disks-explorer.png ] \
    || { echo "FAIL: Explorer capture /tmp/wc-disks-explorer.png missing" >&2; exit 1; }
echo "    ok: disks-e2e (3 ATA disks: FAT16 64 MiB, FAT32 96 MiB, MBR+FAT12 2 MiB; persistence + capture)"
