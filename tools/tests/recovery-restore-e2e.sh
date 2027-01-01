#!/bin/sh
# WindClone CI scenario: restore point of the persistent store created (C)
# and applied (L details, P restore) from the recovery console.
# Usage: tools/tests/recovery-restore-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/recovery_restore_e2e.py "$@"
