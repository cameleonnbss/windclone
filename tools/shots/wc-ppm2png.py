#!/usr/bin/env python3
"""Convert a WinCraft QEMU PPM screenshot (1024x768, whole screen) to a PNG
of the 818x581 client area (window at X0=101, Y0=72). Original script, no
third-party library: zlib and struct only. MIT."""
import struct, sys, zlib

def convert(src, dst, x0=101, y0=72, w=818, h=581):
    data = open(src, "rb").read()
    if not data.startswith(b"P6"):
        raise SystemExit("not a P6 PPM: " + src)
    parts = data.split(b"\n", 3)
    if parts[0].strip() != b"P6":
        raise SystemExit("bad PPM header")
    sw, sh = [int(v) for v in parts[1].split()]
    px = parts[3]
    rows = bytearray()
    for y in range(h):
        off = ((y0 + y) * sw + x0) * 3
        row = px[off:off + w * 3]
        rows.append(0)
        rows += row
    def chunk(tag, body):
        return (struct.pack(">I", len(body)) + tag + body +
                struct.pack(">I", zlib.crc32(tag + body) & 0xffffffff))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 9))
    png += chunk(b"IEND", b"")
    open(dst, "wb").write(png)

if __name__ == "__main__":
    convert(sys.argv[1], sys.argv[2])
