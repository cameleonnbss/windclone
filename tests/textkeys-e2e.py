#!/usr/bin/env python3
"""WindClone - E2E QEMU check for vi and less typed in the desktop window (0.1.739).

Runs the `textkeys` scenario of tools/qemu/qemu-desktop.py: boots the ISO,
focuses the desktop terminal and types with the emulated 8042 keyboard,
without a script or a pipe. It creates /tmp/keyv, runs vi (`:set number`,
`:set ic`, `/gamma`, `A!`, `:wq`), verifies the file with cat, then runs
less (`/gamma`, `q`). The scenario waits for the serial-log frames, so any
lost key fails the run. An optional screenshot path captures the vi and less
windows.

Needs QEMU and a built ISO; not part of the host CI.

Usage: python3 tests/textkeys-e2e.py [windclone.iso] [screenshot.png]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
SHOT = sys.argv[2] if len(sys.argv) > 2 else None
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
LOG = "/tmp/wc-textkeys.log"
WANT = ["shell: running 'vi' from the prompt", "GAMMA delta!",
        "shell: vi exited with 0", "shell: running 'less' from the prompt",
        "shell: less exited with 0"]


def main():
    if not os.path.exists(ISO):
        raise SystemExit("textkeys-e2e: missing ISO %s" % ISO)
    cmd = [sys.executable, os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"), ISO, "textkeys"]
    if SHOT:
        cmd.append(SHOT)
    proc = subprocess.run(cmd, capture_output=True, text=True)
    text = ""
    if os.path.exists(LOG):
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    missing = [w for w in WANT if w not in text]
    if SHOT:
        shots = [SHOT] if not SHOT.endswith(".png") else [SHOT, SHOT[:-4] + "-less.png"]
        missing += [p for p in shots if not os.path.exists(p) or os.path.getsize(p) == 0]
    if proc.returncode != 0 or missing or "ok: textkeys ->" not in (proc.stdout or ""):
        print("textkeys-e2e: FAILED (rc=%d, missing=%s)" % (proc.returncode, missing))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        raise SystemExit(1)
    print("textkeys-e2e: OK (vi and less typed in the desktop window)")


if __name__ == "__main__":
    main()
