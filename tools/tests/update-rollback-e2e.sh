#!/bin/sh
# WindClone CI scenario: update history and rollback of an update that never
# confirmed its first boot (boot guard).
# Usage: tools/tests/update-rollback-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/update_rollback_e2e.py "$@"
