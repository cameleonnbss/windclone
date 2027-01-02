#!/bin/sh
# Test hote ext2 sans QEMU (0.1.928) : prepare deux images ext2 reelles avec
# mke2fs/debugfs, lance build/ext2_host_test (coeur ext2 du noyau), puis
# controle les images demontees avec e2fsck, dumpe2fs et debugfs.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BIN=${EXT2_HOST_BIN:-"$ROOT/build/ext2_host_test"}
A=/tmp/wc-ext2-host-a.img
B=/tmp/wc-ext2-host-b.img
WORK=/tmp/wc-ext2-host-work
MKE2FS=${MKE2FS:-/usr/sbin/mke2fs}
DEBUGFS=${DEBUGFS:-/usr/sbin/debugfs}
E2FSCK=${E2FSCK:-/usr/sbin/e2fsck}
DUMPE2FS=${DUMPE2FS:-/usr/sbin/dumpe2fs}

if [ ! -x "$BIN" ]; then
    echo "ext2_host_test: missing $BIN (run make build/ext2_host_test)" >&2
    exit 2
fi
rm -rf "$WORK" "$A" "$B"
mkdir -p "$WORK"
rm -f "$A" "$B"
truncate -s 8M "$A"
truncate -s 8M "$B"
"$MKE2FS" -q -t ext2 -b 1024 -F -L WCEXT2A "$A"
"$MKE2FS" -q -t ext2 -b 1024 -F -L WCEXT2B "$B"

# Contenu initial reel de A : fichier texte, fichier de 12345 octets varies,
# sous-repertoire, et lien symbolique rapide.
printf 'hello ext2\n' > "$WORK/readme.txt"
python3 - "$WORK/pattern.bin" <<'PY'
import sys
data = bytes(((i * 37 + 11) & 0xff) for i in range(12345))
open(sys.argv[1], 'wb').write(data)
PY
"$DEBUGFS" -w -R "write $WORK/readme.txt readme.txt" "$A" >/dev/null 2>&1
"$DEBUGFS" -w -R "mkdir data" "$A" >/dev/null 2>&1
"$DEBUGFS" -w -R "write $WORK/pattern.bin data/pattern.bin" "$A" >/dev/null 2>&1
"$DEBUGFS" -w -R "symlink link.txt readme.txt" "$A" >/dev/null 2>&1

echo "ext2_host_test: running kernel ext2 core on $A and $B"
"$BIN" "$A" "$B"

echo "ext2_host_test: e2fsck -fn on both images"
"$E2FSCK" -fn "$A" >/dev/null
"$E2FSCK" -fn "$B" >/dev/null

echo "ext2_host_test: debugfs checks on unmounted images"
"$DEBUGFS" -R "cat readme.txt" "$A" 2>/dev/null | grep -q 'hello ext2'
"$DEBUGFS" -R "cat folder/inside.txt" "$A" 2>/dev/null | grep -q 'inside-data'
"$DEBUGFS" -R "cat fsynced.txt" "$A" 2>/dev/null | grep -q 'FSYNC-ON-IMAGE-928'
"$DEBUGFS" -R "cat same.txt" "$A" 2>/dev/null | grep -q 'CONTENU-DISQUE-A'
"$DEBUGFS" -R "cat same.txt" "$B" 2>/dev/null | grep -q 'CONTENU-DISQUE-B-928'
"$DEBUGFS" -R "stat link.txt" "$A" 2>/dev/null | grep -q 'Fast link dest: "readme.txt"'
"$DEBUGFS" -R "stat new.txt" "$A" 2>/dev/null | grep -q "Inode:" && { echo "new.txt still present" >&2; exit 1; } || true
"$DEBUGFS" -R "stat renamed.txt" "$A" 2>/dev/null | grep -q "Inode:" && { echo "renamed.txt still present" >&2; exit 1; } || true
"$DEBUGFS" -R "stat fill.bin" "$A" 2>/dev/null | grep -q "Inode:" && { echo "fill.bin still present" >&2; exit 1; } || true
"$DEBUGFS" -R "dump mega.bin $WORK/mega.out" "$A" >/dev/null 2>&1
python3 - "$WORK/mega.out" <<'PY'
import sys
data = open(sys.argv[1], 'rb').read()
assert len(data) == 1024 * 1024, len(data)
x = 0xC0FFEE
out = bytearray()
for _ in range(len(data)):
    x ^= (x >> 13) & 0xffffffff
    x ^= (x << 17) & 0xffffffff
    x ^= (x >> 5) & 0xffffffff
    out.append(x & 0xff)
assert data == bytes(out)
PY
FREE_A=$("$DUMPE2FS" -h "$A" 2>/dev/null | awk -F: '/Free blocks:/ {gsub(/ /,"",$2); print $2}')
FREE_B=$("$DUMPE2FS" -h "$B" 2>/dev/null | awk -F: '/Free blocks:/ {gsub(/ /,"",$2); print $2}')
echo "ext2_host_test: dumpe2fs free blocks A=$FREE_A B=$FREE_B"
[ -n "$FREE_A" ] && [ "$FREE_B" -gt 7000 ]
echo "ext2_host_test: ALL OK (e2fsck clean, debugfs contents + free counters)"
