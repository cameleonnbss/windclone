#!/usr/bin/env python3
"""Convert a WinCraft desktop PPM capture to the 818x581 8-bit palette PNG
used in captures/wincraft-*.png. Pure Python (zlib + struct), no dependency.

usage: wc-ppm2png.py /tmp/wc-b8-inventory.ppm captures/wincraft-28-inventaire-cases.png
"""
import struct
import sys
import zlib

X0, Y0, CW, CH = 101, 72, 818, 581


def read_ppm(path):
    with open(path, "rb") as fh:
        data = fh.read()
    parts = []
    i = 0
    while len(parts) < 4:
        while data[i:i + 1].isspace():
            i += 1
        if data[i:i + 1] == b"#":
            while data[i:i + 1] != b"\n":
                i += 1
            continue
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        parts.append(data[i:j])
        i = j
    i += 1
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[i:]


def convert(src, dst):
    w, h, px = read_ppm(src)
    rows = []
    for y in range(Y0, Y0 + CH):
        row = bytearray([0])  # filter type 0
        base = (y * w + X0) * 3
        for x in range(CW):
            r, g, b = px[base + x * 3], px[base + x * 3 + 1], px[base + x * 3 + 2]
            row.append(((r & 0xE0)) | ((g & 0xE0) >> 3) | ((b & 0xC0) >> 6))
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(kind, body):
        c = struct.pack(">I", len(body)) + kind + body
        return c + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    pal = bytearray()
    for i in range(256):
        r = ((i >> 5) & 7) * 255 // 7
        g = ((i >> 2) & 7) * 255 // 7
        b = (i & 3) * 255 // 3
        pal += bytes((r, g, b))
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", CW, CH, 8, 3, 0, 0, 0))
    out += chunk(b"PLTE", bytes(pal))
    out += chunk(b"IDAT", zlib.compress(raw, 9))
    out += chunk(b"IEND", b"")
    with open(dst, "wb") as fh:
        fh.write(out)


if __name__ == "__main__":
    convert(sys.argv[1], sys.argv[2])
