#!/bin/bash
set -euo pipefail
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git fetch origin main
cp docs/dev/COORDINATION.md /tmp/our_coord.md
git merge --no-commit -X ours origin/main
git checkout origin/main -- docs/dev/COORDINATION.md
python3 <<'PY'
row = [l for l in open('/tmp/our_coord.md').read().splitlines() if 'Buffy (noyau/Win32)' in l][0]
p = 'docs/dev/COORDINATION.md'
s = open(p).read()
if not s.endswith('\n'):
    s += '\n'
open(p, 'w').write(s + row + '\n')
PY
rm -f .github/workflows/fix-base.yml tools/fixbase.sh
git add -A
git commit -m "Merge main 0.1.814 into lot noyau 0.1.815 [skip ci]"
git push
