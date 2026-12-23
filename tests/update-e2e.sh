#!/bin/sh
# WindClone CI scenario: update page, package verification and apply on reboot.
# Usage: tests/update-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/.."
exec python3 tests/update_e2e.py "$@"
