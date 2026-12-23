#!/bin/sh
# WindClone CI scenario: install from the live ISO and persist on disk.
# Usage: tests/install-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/.."
exec python3 tests/_install_flow.py "$@"
