#!/usr/bin/env python3
"""WindClone - E2E QEMU check for apt, winget and .wcpkg (0.1.634).

Runs the `pkgmgr` scenario of tools/qemu/qemu-desktop.py: starts a local HTTP
server with the generated repository and a bad-checksum mirror, boots the
ISO, runs rootfs/tmp/pkgmgr.sh for apt + winget checks, then checks the Start
menu sees the installed editor, cmd and PowerShell start winget, and attempts
the real HTTPS default source (raw.githubusercontent.com).

Needs QEMU and a built windclone.iso.

Usage: python3 tools/tests/pkgmgr-e2e.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = "/tmp/wc-pkgmgr.log"
LOG2 = "/tmp/wc-pkgmgr2.log"


def main():
    if not os.path.exists(ISO):
        raise SystemExit("pkgmgr-e2e: missing ISO %s" % ISO)
    proc = subprocess.run(
        [sys.executable, os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"),
         ISO, "pkgmgr"],
        capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    text2 = ""
    if os.path.exists(LOG2):
        with open(LOG2, errors="replace") as fh:
            text2 = fh.read()
    alltext = text + "\n" + text2
    failed = [ln for ln in alltext.splitlines() if "FAIL" in ln and "pkgmgr" in ln]
    ok = "pkgmgr: ALL OK" in text and "pkgmgr: PERSIST OK" in text2
    if proc.returncode != 0 or failed or not ok:
        print("pkgmgr-e2e: FAILED (rc=%d, failed=%s)" % (proc.returncode, failed[:8]))
        print((proc.stdout or "")[-1600:])
        print((proc.stderr or "")[-1600:])
        raise SystemExit(1)
    https = "ok" if "pkgmgr: https github ok" in text else "not reached"
    apt_https = "ok" if "pkgmgr: apt https ok" in text else "not reached"
    print("pkgmgr-e2e: OK (apt + winget HTTP local checks, reboot persist, https apt: %s, https github: %s)" % (apt_https, https))


if __name__ == "__main__":
    main()
