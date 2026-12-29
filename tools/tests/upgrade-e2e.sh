#!/bin/sh
# WindClone CI scenario: in-place upgrade with user files, settings, cookies,
# screenshot preserved and A propos showing the new version.
# Usage: tools/tests/upgrade-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/upgrade_e2e.py "$@"
