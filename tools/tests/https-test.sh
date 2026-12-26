#!/bin/bash
# tools/tests/https-test.sh — real HTTPS check for CI.
# Delegates to tools/qemu/qemu-desktop.py (scenario https_real), which performs the
# real sign-in click sequence, raises the terminal, types the two https commands,
# and checks the serial log for a 2xx status.
set -e
cd "$(git rev-parse --show-toplevel 2>/dev/null || (cd "$(dirname "$0")/../.." && pwd))"
ISO="${1:-windclone.iso}"
TIMEOUT="${TIMEOUT:-120}" timeout 300 python3 tools/qemu/qemu-desktop.py "$ISO" https_real
