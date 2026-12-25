#!/usr/bin/env python3
"""WindClone — verify the Python scripts shipped in the ISO.

Boots windclone.iso headless; the kernel's Python boot self-test runs
/bin/mpy on /tests/python/*.py through /bin/sh, then this script checks the
script output markers and the success line in the serial log.

Usage: python3 tools/test-python.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys
import time

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
LOG = "/tmp/wc-python-test.log"
QEMU = os.environ.get("QEMU", "qemu-system-x86_64")

WANT = [
    "PYTEST hello: WindClone 14 9",
    "PYTEST loop 0 0",
    "PYTEST loop 2 4",
    "PYTEST fib: 0 1 1 2 3 5 8 13 21 34",
    "PYTEST fib sum: 88",
    "PYTEST sort: [1, 2, 3, 5, 7, 9]",
    "PYTEST dict: ['c', 'd', 'e', 'i', 'l', 'n', 'o', 'w'] 1 2 8",
    "PYTEST comp: [1, 9, 25]",
    "PYTEST str: PYTHON yth hon mpython 2",
    "PYTEST split: ['a', 'b', 'c'] a-b-c",
    "PYTEST inline: 42",
    "PYTEST sh: 42",
    "PYTEST fail: before error",
    "ValueError: intentional",
    "step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)",
]

if not os.path.exists(ISO):
    raise SystemExit("test-python: missing ISO %s" % ISO)

try:
    os.unlink(LOG)
except OSError:
    pass

cmd = [QEMU, "-cdrom", ISO, "-m", "512", "-display", "none", "-no-reboot",
       "-monitor", "none", "-serial", "file:" + LOG]
proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL)
ok = False
try:
    deadline = time.time() + 45
    while time.time() < deadline:
        if proc.poll() is not None:
            break
        if os.path.exists(LOG):
            with open(LOG, "rb") as fh:
                data = fh.read()
            if b"step: python ok" in data or b"KERNEL PANIC" in data:
                ok = True
                break
        time.sleep(0.2)
finally:
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()

text = open(LOG, errors="replace").read() if os.path.exists(LOG) else ""
missing = [w for w in WANT if w not in text]
if missing:
    print("PYTHON TEST FAILED; missing markers:", missing)
    print("\n".join(text.splitlines()[-25:]))
    raise SystemExit(1)
if "KERNEL PANIC" in text:
    print("PYTHON TEST FAILED: kernel panic during Python self-test")
    raise SystemExit(1)
print("PYTHON TEST OK (%d script markers, MicroPython via /bin/sh)" % len(WANT))
