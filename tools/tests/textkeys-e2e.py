#!/usr/bin/env python3
"""WindClone - E2E QEMU check for vi and less typed in the desktop window (0.1.739).

Runs the `textkeys` scenario of tools/qemu/qemu-desktop.py: boots the ISO,
focuses the desktop terminal and types with the emulated 8042 keyboard,
without a script or a pipe. It creates /tmp/keyv, runs vi (`:set number`,
`:set ic`, `/gamma`, `A!`, `:wq`), verifies the file with cat, then runs
less (`/gamma`, `q`). The scenario waits for the serial-log frames, so any
lost key fails the run. The captures are decoded here: the less capture must
show the status row drawn at the bottom of the window (0.1.745).

Needs QEMU and a built ISO; not part of the host CI.

Usage: python3 tools/tests/textkeys-e2e.py [windclone.iso] [screenshot.png]
SPDX-License-Identifier: MIT
"""
import os
import re
import struct
import subprocess
import sys
import zlib

ISO = sys.argv[1] if len(sys.argv) > 1 else "windclone.iso"
SHOT = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-textkeys.png"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-textkeys.log"
WANT = ["shell: running 'vi' from the prompt", "GAMMA delta!",
        "shell: vi exited with 0", "shell: running 'less' from the prompt",
        "shell: less exited with 0"]


def read_png(path):
    """Decode an 8-bit RGB PNG into (w, h, rows of RGB bytes)."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos = 8
    w = h = None
    idat = b""
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        tag = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if tag == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", payload)
            if depth != 8 or ctype != 2 or inter != 0:
                raise ValueError("unsupported PNG format")
        elif tag == b"IDAT":
            idat += payload
        elif tag == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = w * 3
    rows = []
    prev = bytearray(stride)
    p = 0
    for _ in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if f == 1:
            for i in range(3, stride):
                line[i] = (line[i] + line[i - 3]) & 0xff
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xff
        elif f == 3:
            for i in range(stride):
                a = line[i - 3] if i >= 3 else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xff
        elif f == 4:
            for i in range(stride):
                a = line[i - 3] if i >= 3 else 0
                b = prev[i]
                c = prev[i - 3] if i >= 3 else 0
                pa = abs(b - c)
                pb = abs(a - c)
                pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xff
        elif f != 0:
            raise ValueError("unsupported PNG filter %d" % f)
        rows.append(bytes(line))
        prev = line
    return w, h, rows


def check_less_status(path):
    """Verify the less window capture has a status row at the bottom.

    The less window is the fourth program window (slot 3): x = 150 + 3*24,
    y = 56 + 3*22, 540x360. Its body starts below the title bar. A status row
    is a run of bright text pixels across the left part of the window near the
    bottom; before 0.1.745 the last row (no trailing newline) stayed pending
    and the only text was at the top of the body.
    """
    w, h, rows = read_png(path)
    wx, wy, ww, wh = 150 + 3 * 24, 56 + 3 * 22, 540, 360
    if wx + ww > w or wy + wh > h:
        return False, "capture %dx%d smaller than less window" % (w, h)
    left, right = wx + 4, wx + ww - 4
    best = None
    for y in range(wy + 34, wy + wh - 2):
        r = rows[y]
        xs = []
        for x in range(left, right):
            rr, gg, bb = r[x * 3], r[x * 3 + 1], r[x * 3 + 2]
            if rr > 110 and gg > 110 and bb > 110:
                xs.append(x)
        if len(xs) >= 12 and (xs[-1] - xs[0]) >= 30:
            best = (y, len(xs), xs[0], xs[-1])
    if best is None:
        return False, "no text row found in the less window"
    y, n, x0, x1 = best
    if y < wy + 220:
        return False, "last text row y=%d is not at the bottom (window y=%d)" % (y, wy)
    if x0 < left or x0 > left + 30:
        return False, "status row does not start at the left padding (x=%d)" % x0
    return True, "status row at y=%d x=%d..%d (%d px)" % (y, x0, x1, n)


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
    shots = []
    if SHOT:
        shots = [SHOT] if not SHOT.endswith(".png") else [SHOT, SHOT[:-4] + "-less.png"]
        missing += [p for p in shots if not os.path.exists(p) or os.path.getsize(p) == 0]
    status_ok = False
    status_msg = "no less capture"
    if SHOT and shots:
        less_shot = shots[-1]
        if os.path.exists(less_shot) and os.path.getsize(less_shot) > 0:
            try:
                status_ok, status_msg = check_less_status(less_shot)
            except Exception as exc:
                status_ok, status_msg = False, "capture decode failed: %s" % exc
            if not status_ok:
                missing.append("status row in %s (%s)" % (less_shot, status_msg))
    if proc.returncode != 0 or missing or "ok: textkeys ->" not in (proc.stdout or ""):
        print("textkeys-e2e: FAILED (rc=%d, missing=%s)" % (proc.returncode, missing))
        print((proc.stdout or "")[-1200:])
        print((proc.stderr or "")[-1200:])
        raise SystemExit(1)
    print("textkeys-e2e: OK (vi and less typed in the desktop window; less %s)" % status_msg)


if __name__ == "__main__":
    main()
