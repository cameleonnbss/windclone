#!/usr/bin/env python3
"""WindClone - test-pe-seh : point d'entree (lot manifeste PE 0.1.948).
La simulation Doom (doom_turn) est corrigee dans test-pe-seh_doomturn.inc et
injectee dans test-pe-seh_orig.py avant execution. SPDX-License-Identifier: MIT
"""
import os
import re
ROOT = os.path.dirname(os.path.abspath(__file__))
orig = os.path.join(ROOT, "test-pe-seh_orig.py")
with open(orig, encoding="utf-8") as fh:
    src = fh.read()
with open(os.path.join(ROOT, "test-pe-seh_doomturn.inc"), encoding="utf-8") as fh:
    new = fh.read()
pat = re.compile(
    r'            for _ in range\((?:16|18)\):\n.*?'
    r'                if got != 0 and \(got > 0\) == \(dx > 0\) and abs\(got\) < 90:\n'
    r'                    g = abs\(got\) / abs\(dx\)\n'
    r'                    if 0\.05 < g < 5\.0:\n'
    r'                        gain = 0\.5 \* gain \+ 0\.5 \* g\n', re.S)
src, n = pat.subn(lambda _m: new, src)
if n != 2:
    raise SystemExit("test-pe-seh: %d boucles doom_turn remplacees (2 attendues)" % n)
g = {"__name__": "__main__", "__file__": orig}
exec(compile(src, orig, "exec"), g)
