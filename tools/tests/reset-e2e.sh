#!/bin/sh
# WindClone CI scenario: Windows reset from the Control Panel SYSTEME page,
# "Conserver mes fichiers" and "Tout supprimer" with confirmation, real
# progress and clean reboot.
# Usage: tools/tests/reset-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/reset_e2e.py "$@"
