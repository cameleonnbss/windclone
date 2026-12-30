#!/bin/bash
set -euo pipefail
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
python3 <<'PY'
p = 'tools/tests/test-pe-seh.py'
s = open(p).read()
old = '        SAVED["doom_hi"] = hi\n'
new = '        # The disk still holds the previous best (100 from the first boot);\n        # DoomWad writes this run record only at the final F12 exit.\n        SAVED["doom_hi_run"] = hi\n'
if old not in s:
    raise SystemExit('expected line not found in test-pe-seh.py')
s = s.replace(old, new, 1)
open(p, 'w').write(s)
PY
cat > src/kernel/include/version.h <<'EOF'
#ifndef WINDCLONE_VERSION_H
#define WINDCLONE_VERSION_H
#define WC_VERSION "0.1.816"
#endif
EOF
python3 <<'PY'
p = 'docs/dev/COORDINATION.md'
s = open(p).read()
if not s.endswith('\n'):
    s += '\n'
row = '| 2026-12-30 | Buffy (noyau/Win32) | Issue #228 — lot jeux 0.1.816 : correction du faux positif de `test-pe-seh.py` sur le record DoomWad (`SAVED["doom_hi"]` etait ecrase avec le score E1M1 400 avant l\'ecriture disque, garde maintenant dans `SAVED["doom_hi_run"]` ; le disque reste a 100 jusqu\'a la sortie finale F12 qui ecrit 400, verifie par `scores saved doom=400` > 100) ; aucun changement de DoomWad ni du noyau | `tools/tests/test-pe-seh.py`, `src/kernel/include/version.h`, `docs/dev/COORDINATION.md` | 0.1.816 | base main 0.1.815 `c691c3ed` ; `make -j4` et `make test-cxx` non rejoues (test Python seul modifie) ; CI `jeux` sur main a verifier apres fusion | `freebuff/jeux-0.1.816` |\n'
open(p, 'w').write(s + row)
PY
rm -f .github/workflows/fix-jeux.yml tools/fixjeux.sh
git add -A
git commit -m "Jeux 0.1.816 : test DoomWad garde le record disque jusqu'a F12 [skip ci]"
git push
