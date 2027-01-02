#!/bin/sh
# WindClone CI scenario: System page of the Control Panel (device name and
# rename, specifications, licence) with persistence of the new name.
# Usage: tools/tests/system-page-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/system_page_e2e.py "$@"
