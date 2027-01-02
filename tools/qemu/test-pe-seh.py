#!/usr/bin/env python3
"""Alias de tools/tests/test-pe-seh.py (chemin tools/qemu). SPDX-License-Identifier: MIT"""
import os, runpy, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
os.chdir(ROOT)
target = os.path.join(ROOT, "tools", "tests", "test-pe-seh.py")
sys.argv = [target] + sys.argv[1:]
runpy.run_path(target, run_name="__main__")
