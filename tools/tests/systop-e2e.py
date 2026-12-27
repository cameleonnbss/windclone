#!/usr/bin/env python3
"""WindClone - E2E QEMU check for top CPU/RSS and find -mtime (0.1.604).

Runs the `systop` scenario of tools/qemu/qemu-desktop.py: it boots the ISO,
opens the desktop terminal, runs `sh /tmp/systop.sh` and waits for
`systop: ALL OK`. The script checks the top header and values, a real spinning
cpuhog process with CPU% > 0 and RSS > 0, sorting by pid and memory, and the
find -mtime 0 / 1 / -1 / +0 predicates on a file created in /tmp.

Needs QEMU and a built windclone.iso. The scenario ran in GitHub Actions
(ubuntu-24.04 with qemu-system-x86_64), not in the build sandbox.

Usage: python3 tools/tests/systop-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-systop.log"
WANT = [
    "systop: top_title ok",
    "systop: hog_cpu_nonzero ok",
    "systop: sort_mem ok",
    "systop: find_mtime0 ok",
    "systop: ALL OK",
]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("systop-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"), ISO, "systop"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    failed = [ln for ln in text.splitlines() if "FAIL" in ln and "systop" in ln]
    if proc.returncode != 0 or missing or failed:
        print("systop-e2e: FAILED (rc=%d, missing=%s, failed=%s)" % (proc.returncode, missing, failed))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        print("\n".join(text.splitlines()[-25:]))
        raise SystemExit(1)
    print("systop-e2e: ok (top CPU/RSS + find -mtime)")


if __name__ == "__main__":
    main()
