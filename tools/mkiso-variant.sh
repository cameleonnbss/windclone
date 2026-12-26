#!/bin/sh
# WindClone — build a temporary ISO variant from the current isodir/ tree.
#
#   tools/mkiso-variant.sh OUT ENTRY_SUBSTRING [ANSWER_CFG] [EXTRA_CMDLINE]
#
# Moves the menu entry whose title contains ENTRY_SUBSTRING to the first
# position (timeout 1s) so QEMU boots it unattended, optionally replaces
# /boot/autoinstall.cfg with ANSWER_CFG and appends EXTRA_CMDLINE to that
# entry's `cmdline:` line. Used by the safemode / autoinstall / recovery
# tests so no boot-menu keystroke is needed. Run `make iso` first (it leaves
# isodir/ in place).
# SPDX-License-Identifier: MIT
set -eu

OUT="$1"
ENTRY="$2"
CFG="${3:-}"
EXTRA="${4:-}"
[ -d isodir ] || { echo "[mkiso-variant] missing isodir - run make iso first" >&2; exit 1; }

VERSION=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/include/version.h)
VOLID=$(printf 'WINDCLONE_%s' "$VERSION" | tr 'a-z.' 'A-Z_')
TMP=$(mktemp -d /tmp/wc-mkiso.XXXXXX)
trap 'rm -rf "$TMP"' EXIT
cp -a isodir/. "$TMP/"

python3 - "$TMP/boot/limine.conf" "$ENTRY" "$EXTRA" <<'PY'
import sys
path, needle, extra = sys.argv[1], sys.argv[2], sys.argv[3]
lines = open(path).read().splitlines(True)
glob, entries, cur = [], [], None
for ln in lines:
    if ln.startswith('/'):
        if cur:
            entries.append(cur)
        cur = [ln]
    elif cur is not None:
        cur.append(ln)
    else:
        glob.append(ln)
if cur:
    entries.append(cur)
glob = ['timeout: 1\n' if l.startswith('timeout:') else l for l in glob]
hits = [e for e in entries if needle in e[0]]
if not hits:
    sys.exit("[mkiso-variant] entry %r not found in limine.conf" % needle)
target = hits[0]
if extra:
    done = False
    for i, ln in enumerate(target):
        if ln.startswith('cmdline:'):
            target[i] = ln.rstrip('\n') + ' ' + extra + '\n'
            done = True
            break
    if not done:
        target.append('cmdline: ' + extra + '\n')
entries = [target] + [e for e in entries if e is not target]
open(path, 'w').write(''.join(glob) + ''.join(''.join(e) for e in entries))
PY

if [ -n "$CFG" ]; then
    cp "$CFG" "$TMP/boot/autoinstall.cfg"
fi

rm -f "$OUT"
xorriso -as mkisofs -no-pad -R -r -J \
    -V "$VOLID" -A "WindClone $VERSION" -sysid "WINDCLONE" \
    -b limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
    --efi-boot limine-uefi-cd.bin -efi-boot-part --efi-boot-image \
    --protective-msdos-label "$TMP" -o "$OUT" >/dev/null 2>&1
if [ -x limine/limine.exe ] && limine/limine.exe --version >/dev/null 2>&1; then
    limine/limine.exe bios-install "$OUT" >/dev/null 2>&1
elif [ -x build/limine-host ]; then
    ./build/limine-host bios-install "$OUT" >/dev/null 2>&1
elif [ -f limine/limine.c ]; then
    ${CC:-cc} -O2 -std=c11 limine/limine.c -o build/limine-host >/dev/null 2>&1
    ./build/limine-host bios-install "$OUT" >/dev/null 2>&1
fi
echo "[mkiso-variant] wrote $OUT (entry: $ENTRY)"
