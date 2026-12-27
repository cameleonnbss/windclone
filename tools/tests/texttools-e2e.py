#!/usr/bin/env python3
"""WindClone - E2E QEMU check for sed, grep and awk (0.1.595).

Runs the `texttools` scenario of tools/qemu/qemu-desktop.py: boots the ISO,
types `sh /tmp/texttest.sh` in the desktop terminal and waits for
`texttest: ALL OK`. The script (rootfs/tmp/texttest.sh) checks sed
substitution/global/backrefs/-n/p/d/ranges/-i, grep -i -v -n -c -r -l -E -F
with alternation and anchors, and awk fields/-F/BEGIN-END/patterns/ranges/
variables/printf.

Needs QEMU and a built windclone.iso; ran in GitHub Actions only, not in the
build sandbox.

Usage: python3 tools/tests/texttools-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-texttools.log"
WANT = ["texttest: sed_sub ok", "texttest: grep_r ok", "texttest: awk_range ok", "texttest: ALL OK"]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("texttools-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"), ISO, "texttools"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    failed = [ln for ln in text.splitlines() if "FAIL" in ln and "texttest" in ln]
    if proc.returncode != 0 or missing or failed:
        print("texttools-e2e: FAILED (rc=%d, missing=%s, failed=%s)" % (proc.returncode, missing, failed))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        raise SystemExit(1)
    print("texttools-e2e: OK (texttest ALL OK)")


if __name__ == "__main__":
    main()
