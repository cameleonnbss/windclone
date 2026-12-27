#!/bin/sh
# WindClone — build one freestanding Rust user component for the Unix base.
#
# Usage: tools/build/build-rust.sh <source.rs> <output-elf>
#
# The component is a normal ring-3 ELF64 for x86_64-unknown-none, linked at
# 0x400000 by linkers/user.ld so the WindClone ELF loader runs it like the C
# and asm programs.  rustc is optional for the main C/asm build: when no
# toolchain is found this script prints a note and exits 0, leaving the rest
# of the ISO untouched.
#
# Recipe for a new Rust component:
#   1. create src/rust/<name>.rs with #![no_std] #![no_main], a panic
#      handler, and #[no_mangle] pub extern "C" fn _start(argc, argv) -> !;
#   2. add a build/<name> rule to the Makefile that calls this script;
#   3. add the binary to tools/build/mkinitrd.sh (if it is Unix-only, add its name
#      to unix_only_bin() in src/kernel/ui/desktop/startmenu.c so the Windows app menu
#      stays unchanged).
#
# SPDX-License-Identifier: MIT
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <source.rs> <output-elf>" >&2
    exit 2
fi

src="$1"
out="$2"

RUSTC_BIN="${RUSTC:-}"
if [ -z "$RUSTC_BIN" ]; then
    if command -v rustc >/dev/null 2>&1; then
        RUSTC_BIN="rustc"
    elif [ -x /tmp/rust/cargo/bin/rustc ]; then
        export RUSTUP_HOME="${RUSTUP_HOME:-/tmp/rust/rustup}"
        export CARGO_HOME="${CARGO_HOME:-/tmp/rust/cargo}"
        RUSTC_BIN="/tmp/rust/cargo/bin/rustc"
    elif [ -x /tmp/rust/bin/rustc ]; then
        export RUSTUP_HOME="${RUSTUP_HOME:-/tmp/rust/rustup}"
        export CARGO_HOME="${CARGO_HOME:-/tmp/rust/cargo}"
        RUSTC_BIN="/tmp/rust/bin/rustc"
    else
        echo "[rust] rustc not found: skipping $out (see docs/UNIX.md)" >&2
        exit 0
    fi
fi

mkdir -p "$(dirname "$out")"

# The target's prebuilt core library comes from:
#   rustup target add x86_64-unknown-none
# A plain distro rustc (apt install rustc) has no bare-metal target. Keep the
# component optional there too: skip it cleanly instead of failing `make`.
TARGET_LIBDIR=$("$RUSTC_BIN" --print target-libdir --target x86_64-unknown-none 2>/dev/null || true)
if [ -z "$TARGET_LIBDIR" ] || ! ls "$TARGET_LIBDIR"/libcore-*.rlib >/dev/null 2>&1; then
    echo "[rust] target x86_64-unknown-none not installed: skipping $out" >&2
    exit 0
fi

"$RUSTC_BIN" \
    --edition 2021 \
    --target x86_64-unknown-none \
    -O \
    -C panic=abort \
    -C debuginfo=0 \
    -C relocation-model=static \
    -C code-model=small \
    -C link-arg=-nostdlib \
    -C link-arg=-static \
    -C link-arg=-Tlinkers/user.ld \
    -C link-arg=--build-id=none \
    -C link-arg=-zmax-page-size=4096 \
    -o "$out" "$src"

echo "[rust] built $out"
