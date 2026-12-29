#!/bin/sh
# WindClone CI scenario: public update channel on the real GitHub Releases API
# over HTTPS, plus clean failure when the network is cut.
# Usage: tools/tests/update-public-e2e.sh [windclone-<version>.iso]
set -eu
cd "$(dirname "$0")/../.."
exec python3 tools/tests/update_public_e2e.py "$@"
