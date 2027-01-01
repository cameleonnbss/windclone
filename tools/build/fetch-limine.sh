#!/bin/sh
# WindClone — download the prebuilt Limine boot files needed for the ISO.
# Source of truth: the limine "binary" branch of the upstream project.
#
# The download is retried (0.1.884): CI jobs used to go red when GitHub
# returned a transient error or a truncated archive. Each attempt tries the
# archive URL, then the codeload mirror, then the legacy limine-binary branch;
# the archive is validated (gzip + tar listing + every expected file present
# and non-empty) before anything in ./limine is replaced. The copy into
# ./limine is staged and moved into place only once all files are verified, so
# a failed fetch leaves a previous good copy untouched.
#
# SPDX-License-Identifier: MIT
set -eu

BRANCH="${LIMINE_BRANCH:-v9.x-binary}"
LEGACY_BRANCH="${LIMINE_LEGACY_BRANCH:-limine-binary}"
OUT_DIR="${LIMINE_OUT_DIR:-limine}"
ATTEMPTS="${LIMINE_ATTEMPTS:-5}"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

FILES="limine-bios-cd.bin limine-uefi-cd.bin limine-bios.sys BOOTX64.EFI BOOTIA32.EFI limine.h limine.c limine.exe limine-bios-hdd.h"

if [ -n "${LIMINE_URL:-}" ]; then
    URLS="$LIMINE_URL"
else
    URLS="https://github.com/limine-bootloader/limine/archive/refs/heads/${BRANCH}.tar.gz
https://codeload.github.com/limine-bootloader/limine/tar.gz/refs/heads/${BRANCH}
https://github.com/limine-bootloader/limine/archive/refs/heads/${LEGACY_BRANCH}.tar.gz"
fi

echo "[fetch-limine] branch: $BRANCH (attempts: $ATTEMPTS)"
mkdir -p "$OUT_DIR"

try_one() {
    url="$1"
    dest="$2"
    echo "[fetch-limine] GET $url"
    if command -v curl >/dev/null 2>&1; then
        curl -fSL --silent --show-error --connect-timeout 20 --max-time 180 \
             --retry 2 --retry-delay 2 --retry-all-errors "$url" -o "$dest" || return 1
    elif command -v wget >/dev/null 2>&1; then
        wget -q -T 20 -t 2 -O "$dest" "$url" || return 1
    else
        echo "[fetch-limine] ERROR: neither curl nor wget is available" >&2
        return 1
    fi
    [ -s "$dest" ] || return 1
    gzip -t "$dest" 2>/dev/null || return 1
    tar -tzf "$dest" >/dev/null 2>&1 || return 1
    return 0
}

stage_from_archive() {
    archive="$1"
    stage="$2"
    rm -rf "$stage"
    mkdir -p "$stage/src"
    tar -xzf "$archive" -C "$stage/src" || return 1
    src="$(find "$stage/src" -maxdepth 1 -mindepth 1 -type d -iname 'limine*' | head -n1)"
    if [ -z "$src" ]; then
        echo "[fetch-limine] ERROR: could not locate extracted archive directory" >&2
        return 1
    fi
    mkdir -p "$stage/out"
    for f in $FILES; do
        if [ ! -s "$src/$f" ]; then
            echo "[fetch-limine] ERROR: archive is missing $f (truncated or wrong branch)" >&2
            return 1
        fi
        cp "$src/$f" "$stage/out/$f" || return 1
    done
    return 0
}

attempt=1
while [ "$attempt" -le "$ATTEMPTS" ]; do
    n=0
    old_ifs="$IFS"
    IFS='
'
    for url in $URLS; do
        IFS="$old_ifs"
        n=$((n + 1))
        archive="$TMP_DIR/limine-$attempt-$n.tar.gz"
        stage="$TMP_DIR/stage-$attempt-$n"
        rm -f "$archive"
        if try_one "$url" "$archive" && stage_from_archive "$archive" "$stage"; then
            # Commit the verified stage into OUT_DIR: stage every file first,
            # then move them into place, so a copy error never leaves a mix.
            okc=1
            for f in $FILES; do
                cp "$stage/out/$f" "$OUT_DIR/$f.tmp" || { okc=0; break; }
            done
            if [ "$okc" = 1 ]; then
                for f in $FILES; do
                    mv -f "$OUT_DIR/$f.tmp" "$OUT_DIR/$f"
                    echo "[fetch-limine]   -> $OUT_DIR/$f"
                done
                chmod +x "$OUT_DIR/limine.exe" 2>/dev/null || true
                echo "[fetch-limine] done (attempt $attempt, source $n)."
                exit 0
            fi
            for f in $FILES; do rm -f "$OUT_DIR/$f.tmp"; done
            echo "[fetch-limine] could not stage files into $OUT_DIR" >&2
        fi
        echo "[fetch-limine] attempt $attempt source $n failed, trying next" >&2
    done
    IFS="$old_ifs"
    if [ "$attempt" -lt "$ATTEMPTS" ]; then
        sleep_for=$((attempt * 2))
        echo "[fetch-limine] attempt $attempt/$ATTEMPTS failed; retrying in ${sleep_for}s" >&2
        sleep "$sleep_for"
    fi
    attempt=$((attempt + 1))
done

echo "[fetch-limine] ERROR: could not download a valid Limine archive after $ATTEMPTS attempts" >&2
exit 1
