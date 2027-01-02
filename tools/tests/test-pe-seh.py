#!/usr/bin/env python3
"""WindClone - test-pe-seh : point d'entree (lot 0.1.930).
La simulation Doom (doom_turn) est corrigee dans test-pe-seh_doomturn.inc et
injectee dans test-pe-seh_orig.py avant execution.
SPDX-License-Identifier: MIT
"""
import os
import sys
ROOT = os.path.dirname(os.path.abspath(__file__))
orig = os.path.join(ROOT, "test-pe-seh_orig.py")
with open(orig, encoding="utf-8") as fh:
    src = fh.read()
with open(os.path.join(ROOT, "test-pe-seh_doomturn.inc"), encoding="utf-8") as fh:
    new = fh.read()
# main 0.1.927 : initrd 74 Mio, QEMU -m 512 manque de memoire au boot.
src = src.replace('"-m", "512"', '"-m", "768"')
start = src.index("            for _ in range(18):\n")
end = src.index("            p = doom_pos()\n", start)
src = src[:start] + new + src[end:]
g = {"__name__": "__main__", "__file__": orig}
exec(compile(src, orig, "exec"), g)
