#!/usr/bin/env python3
"""WindClone - test-pe : point d'entree (lot manifeste PE 0.1.948).
La section 31 (manifeste PE) est dans test-pe-manifest.inc et injectee dans
test-pe_orig.py avant execution. SPDX-License-Identifier: MIT
"""
import os
ROOT = os.path.dirname(os.path.abspath(__file__))
orig = os.path.join(ROOT, "test-pe_orig.py")
with open(orig, encoding="utf-8") as fh:
    src = fh.read()
with open(os.path.join(ROOT, "test-pe-manifest.inc"), encoding="utf-8") as fh:
    sec = fh.read()
anchor = '        print("TEST-PE OK: console at 0x40000000'
idx = src.index(anchor)
src = src[:idx] + sec + src[idx:]
g = {"__name__": "__main__", "__file__": orig}
exec(compile(src, orig, "exec"), g)
