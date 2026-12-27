#!/usr/bin/env python3
"""WindClone - E2E QEMU check for the POSIX shell (0.1.594).

Runs the `shelltest` scenario of tools/qemu/qemu-desktop.py: it boots the ISO,
opens the desktop terminal, runs `sh /tmp/shelltest.sh` and waits for
`shelltest: ALL OK`. The script (rootfs/tmp/shelltest.sh) exercises if/elif,
for, while, until, case, functions with $1/$#/local/return, command
substitution and backticks, arithmetic, parameter expansion, redirections,
pipes, quoting, field splitting, globbing, $?, exit codes, trap EXIT,
`.`/source, set -e, read and the external tools cat/tr/cut/head/wc/printf.

Needs QEMU and a built windclone.iso. The scenario only ran in GitHub Actions
(ubuntu-24.04 with qemu-system-x86_64), not in the build sandbox.

Usage: python3 tools/tests/shell-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-shelltest.log"
WANT = [
    "shelltest: if_elif ok",
    "shelltest: while_loop ok",
    "shelltest: trap_exit ok",
    "shelltest: ALL OK",
]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("shell-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"), ISO, "shelltest"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    failed = [ln for ln in text.splitlines() if "FAIL" in ln and "shelltest" in ln]
    if proc.returncode != 0 or missing or failed:
        print("shell-e2e: FAILED (rc=%d, missing=%s, failed=%s)" % (proc.returncode, missing, failed))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        print("\n".join(text.splitlines()[-25:]))
        raise SystemExit(1)
    print("shell-e2e: OK (shelltest ALL OK)")


if __name__ == "__main__":
    main()
