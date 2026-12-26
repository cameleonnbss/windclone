#!/usr/bin/env python3
"""WindClone — E2E QEMU check for the statfs syscall (0.1.573).

Runs the existing `abi2` scenario of tools/qemu/qemu-desktop.py: it boots the ISO,
types `systest` in the desktop and waits for `systest: ALL OK`, which includes
the `systest: statfs ok` check (tmpfs real usage moves on write/unlink,
/etc/passwd reports the read-only initrd, /proc and /sys are virtual,
/proc/mounts lists all stores).  This wrapper then confirms the marker in the
serial log.

Needs QEMU and a built windclone.iso; it did not run in the build sandbox
(no QEMU there), only in an environment that provides qemu-system-x86_64.

Usage: python3 tools/tests/statfs-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-abi2.log"
WANT = [
    "systest: statfs ok",
    "systest: ALL OK",
]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("statfs-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"), ISO, "abi2"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    if proc.returncode != 0 or missing:
        print("statfs-e2e: FAILED (rc=%d, missing=%s)" % (proc.returncode, missing))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        print("\n".join(text.splitlines()[-20:]))
        raise SystemExit(1)
    print("statfs-e2e: OK (systest statfs ok + ALL OK)")


if __name__ == "__main__":
    main()
