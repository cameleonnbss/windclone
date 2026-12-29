#!/usr/bin/env python3
"""WindClone - E2E QEMU check for file ownership of the signed-in user (0.1.743).

Runs the `fileown` scenario of tools/qemu/qemu-desktop.py: boots the ISO,
logs in as `user`, then checks three creations with the emulated keyboard:
a shell redirection (`echo > /tmp/own.txt`), a new file written by vi
(`vi /tmp/ownvi`, `:wq`), and a file saved by the Notepad desktop app
(`Ctrl+Shift+S` -> /tmp/sans_titre.txt). Each owner must read 1000:1000.

Needs QEMU and a built ISO; not part of the host CI.

Usage: python3 tools/tests/fileown-e2e.py [windclone.iso] [screenshot.png]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
SHOT = sys.argv[2] if len(sys.argv) > 2 else None
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-fileown.log"
WANT = ["shell: redirect '>' -> /tmp/own.txt", "hello from vi",
        "wm: notewin saved /tmp/sans_titre.txt", "deskfile"]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("fileown-e2e: missing ISO %s" % ISO)
    cmd = [sys.executable, os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"), ISO, "fileown"]
    if SHOT:
        cmd.append(SHOT)
    proc = subprocess.run(cmd, capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    if text.count("1000:1000") < 3:
        missing.append("three 1000:1000 stat results")
    if SHOT and (not os.path.exists(SHOT) or os.path.getsize(SHOT) == 0):
        missing.append(SHOT)
    if proc.returncode != 0 or missing or "ok: fileown ->" not in (proc.stdout or ""):
        print("fileown-e2e: FAILED (rc=%d, missing=%s)" % (proc.returncode, missing))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        raise SystemExit(1)
    print("fileown-e2e: OK (shell, vi and desktop files belong to uid 1000)")


if __name__ == "__main__":
    main()
