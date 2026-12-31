#!/bin/bash
set -euo pipefail
cat tools/patchpart_00.b64 tools/patchpart_01.b64 tools/patchpart_02.b64 tools/patchpart_03.b64 | base64 -d | gunzip > /tmp/lot818.patch
git apply /tmp/lot818.patch
rm -f tools/patchpart_00.b64 tools/patchpart_01.b64 tools/patchpart_02.b64 tools/patchpart_03.b64 tools/fix818.sh .github/workflows/tmp818.yml
git config user.name "Buffy"
git config user.email "noreply@freebuff.com"
git add -A
git commit -m "Noyau 0.1.818 : fils preemptifs reels et memoire partagee nommee

COORDINATION #230
Co-authored-by: Claude <noreply@anthropic.com>
Co-Authored-By: Freebuff <noreply@freebuff.com>"
git push origin HEAD:freebuff/noyau-0.1.818
