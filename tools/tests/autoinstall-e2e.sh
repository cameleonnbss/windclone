#!/bin/sh
# WindClone CI scenario: unattended install from answer file + command line,
# no key press; the installed disk boots and checks the seeded login.
# Usage: tools/tests/autoinstall-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/autoinstall_e2e.py "$@"
