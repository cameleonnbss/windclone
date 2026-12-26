#!/usr/bin/env python3
"""WindClone — E2E QEMU check for users and file permissions (0.1.576).

Runs the existing `abi2` scenario of tools/qemu/qemu-desktop.py: it boots the ISO
and types `systest` in the desktop, then waits for `systest: users ok` and
`systest: ALL OK`.  The users test checks the real uid/gid from the kernel,
owner-only chmod, root-only chown, and that chmod changes open()/access()
answers.  This wrapper confirms the marker in the serial log.

For a manual check of the tools, type at the desktop terminal:
    id
    whoami
    su user -c id
    login user -c id        (only when the shell runs as root)

Needs QEMU and a built windclone.iso; it did not run in the build sandbox
(no QEMU there), only in an environment that provides qemu-system-x86_64.

Usage: python3 tools/tests/users-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-abi2.log"
WANT = [
    "systest: users ok",
    "systest: ALL OK",
]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("users-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"), ISO, "abi2"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    if proc.returncode != 0 or missing:
        print("users-e2e: FAILED (rc=%d, missing=%s)" % (proc.returncode, missing))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        print("\n".join(text.splitlines()[-20:]))
        raise SystemExit(1)
    print("users-e2e: OK (systest users ok + ALL OK)")


if __name__ == "__main__":
    main()
