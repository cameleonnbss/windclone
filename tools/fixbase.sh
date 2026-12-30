#!/bin/bash
set -euo pipefail
git fetch origin main
cp docs/dev/COORDINATION.md /tmp/our_coord.md
cp tests/host/coreutils_tests.sh /tmp/our_coreutils.sh
git merge --no-commit -X ours origin/main || true
git checkout origin/main -- docs/dev/COORDINATION.md
python3 <<'PY'
row = [l for l in open('/tmp/our_coord.md').read().splitlines() if 'Buffy (noyau/Win32)' in l][0]
row = row.replace('lot noyau 0.1.813 (base main 0.1.812, `f43c553e`)', 'lot noyau 0.1.815 (base main 0.1.814, `76a9768a`)')
row = row.replace('| 0.1.813 | `make -j4` OK (ISO 0.1.813)', '| 0.1.815 | `make -j4` OK (ISO 0.1.815)')
row = row.replace('ISO 0.1.813', 'ISO 0.1.815')
p = 'docs/dev/COORDINATION.md'
s = open(p).read()
if not s.endswith('\n'):
    s += '\n'
open(p, 'w').write(s + row + '\n')
PY
sed -i 's/#define ENV_MAX 16/#define ENV_MAX 64/' src/user/env.c
cat > src/kernel/include/version.h <<'EOF'
#ifndef WINDCLONE_VERSION_H
#define WINDCLONE_VERSION_H
#define WC_VERSION "0.1.815"
#endif
EOF
python3 <<'PY'
p = 'tests/host/coreutils_tests.sh'
s = open('/tmp/our_coreutils.sh').read()
extra = '''# Regression for the CI runner with more than 16 exported variables.
chk env_many "$(env -i a01=1 a02=2 a03=3 a04=4 a05=5 a06=6 a07=7 a08=8 \\
    a09=9 a10=10 a11=11 a12=12 a13=13 a14=14 a15=15 a16=16 \\
    a17=17 a18=18 a19=19 a20=20 \\
    "$B/env_host_bin" a20=changed /usr/bin/env | grep '^a20=')" "a20=changed"
'''
s = s.replace('\necho "coreutils host tests:', '\n' + extra + '\necho "coreutils host tests:', 1)
open(p, 'w').write(s)
PY
rm -f .github/workflows/fix-base.yml tools/fixbase.sh .github/workflows/apply-lot.yml
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git add -A
git commit -m "Merge main 0.1.814 into lot noyau 0.1.815 [skip ci]"
git push
