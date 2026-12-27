#!/bin/sh
# WindClone — end-to-end test of the graphical installer.
# The installer is now a multi-step wizard; the detailed install scenario
# (wizard screens, disk image, boot without CD, persistence) lives in
# tests/_install_flow.py and writes its captures to captures/.
set -eu
cd "$(dirname "$0")/.."
ISO="${1:-windclone.iso}"
exec python3 tests/_install_flow.py "$ISO"
