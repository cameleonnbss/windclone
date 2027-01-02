#!/usr/bin/env python3
"""WindClone - test-pe : point d'entree (lot 0.1.913).
Les sections 27 a 29 sont dans test-pe-898.inc et injectees avant le bilan.
SPDX-License-Identifier: MIT
"""
import os
ROOT = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(ROOT, "test-pe_orig.py"), encoding="utf-8") as fh:
    src = fh.read()
with open(os.path.join(ROOT, "test-pe-898.inc"), encoding="utf-8") as fh:
    extra = fh.read()
with open(os.path.join(ROOT, "test-pe-899.inc"), encoding="utf-8") as fh:
    extra += fh.read()
# main 0.1.927 : initrd 74 Mio, QEMU -m 512 manque de memoire au boot.
src = src.replace('"-m", "512"', '"-m", "768"')
marker = '        print("TEST-PE OK: console'
pos = src.find(marker)
if pos < 0:
    raise SystemExit("test-pe: marqueur du bilan introuvable")
src = src[:pos] + extra + src[pos:]
exec(compile(src, os.path.join(ROOT, "test-pe_orig.py"), "exec"))
