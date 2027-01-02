#!/bin/sh
# WindClone CI scenario: disk check and repair from Settings (page SYSTEME)
# and from the recovery console (F).
# Usage: tools/tests/repair-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/repair_e2e.py "$@"
