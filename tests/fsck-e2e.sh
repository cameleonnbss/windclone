#!/bin/sh
# WindClone CI scenario: fsck, repair, resize and boot recovery.
# Usage: tests/fsck-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/.."
exec python3 tests/fsck_e2e.py "$@"
