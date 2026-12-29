#!/bin/sh
# WindClone CI scenario: bootable USB image (make usb) booted as a disk in
# QEMU, and the recovery console (fsck, MBR entry restore, boot repair).
# Usage: tools/tests/usb-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/usb_e2e.py "$@"
