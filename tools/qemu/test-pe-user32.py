#!/usr/bin/env python3
"""WindClone - point d'entree QEMU du lot user32 0.1.950.
Delegue a tools/tests/test-pe-user32.py avec les memes arguments.
SPDX-License-Identifier: MIT
"""
import os
import runpy
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
target = os.path.join(ROOT, "tools", "tests", "test-pe-user32.py")
sys.argv[0] = target
runpy.run_path(target, run_name="__main__")
