#!/usr/bin/env python3
"""Reject renamed QEMU PPM (Netpbm P6) files in captures/*.png."""
import glob
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
bad = []
files = sorted(glob.glob(os.path.join(ROOT, "captures", "*.png")))
for path in files:
    with open(path, "rb") as fh:
        head = fh.read(8)
    if head != PNG_MAGIC:
        bad.append((os.path.relpath(path, ROOT), head[:4]))
if bad:
    print("captures: %d file(s) are not real PNG:" % len(bad))
    for path, magic in bad[:40]:
        print("  %s magic=%r" % (path, magic))
    sys.exit(1)
print("captures: %d/%d PNG files have a real PNG signature" % (len(files), len(files)))
