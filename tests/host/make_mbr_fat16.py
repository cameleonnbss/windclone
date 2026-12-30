#!/usr/bin/env python3
"""Build a 15 MiB disk with a real MBR table and a FAT16 partition.

Geometry is written in the MBR at LBA 0 and in the FAT16 boot sector at the
start LBA (default 2048); nothing is placed at LBA 0's filesystem area.
Host helper for the unixfs2 QEMU scenario (0.1.797).
"""
import struct
import sys

def build(path, start=2048, part_sectors=28672, total_sectors=30720):
    bps = 512
    spc, reserved, nfats, root_entries, fatsz = 4, 1, 2, 512, 32
    total = part_sectors
    img = bytearray(total_sectors * bps)
    # MBR entry 0: FAT16 LBA type 0x06, active flag 0x80, CHS dummy.
    mbr = 446
    p = img
    p[mbr + 0] = 0x80
    p[mbr + 4] = 0x06
    p[mbr + 5:mbr + 8] = bytes([0xFE, 0xFF, 0xFF])   # CHS start (ignored)
    p[mbr + 8:mbr + 12] = struct.pack('<I', start)
    p[mbr + 12:mbr + 16] = struct.pack('<I', part_sectors)
    p[510:512] = b'\x55\xAA'

    off = start * bps
    sec = memoryview(img)[off:off + bps]
    sec[0:3] = b'\xEB\x3C\x90'
    sec[3:11] = b'WINDCL  '
    sec[0x0B:0x0D] = struct.pack('<H', bps)
    sec[0x0D] = spc
    sec[0x0E:0x10] = struct.pack('<H', reserved)
    sec[0x10] = nfats
    sec[0x11:0x13] = struct.pack('<H', root_entries)
    sec[0x13:0x15] = struct.pack('<H', total)
    sec[0x15] = 0xF8
    sec[0x16:0x18] = struct.pack('<H', fatsz)
    sec[0x18:0x1A] = struct.pack('<H', 63)
    sec[0x1A:0x1C] = struct.pack('<H', 16)
    sec[0x24] = 0x80
    sec[0x26] = 0x29
    sec[0x27:0x2B] = struct.pack('<I', 0x12345678)
    sec[0x2B:0x36] = b'MBRFS2     '
    sec[0x36:0x3E] = b'FAT16   '
    sec[510:512] = b'\x55\xAA'
    for f in range(nfats):
        fo = off + (reserved + f * fatsz) * bps
        img[fo:fo + 2] = struct.pack('<H', 0xFFF8)
        img[fo + 2:fo + 4] = struct.pack('<H', 0xFFFF)
    with open(path, 'wb') as fh:
        fh.write(img)

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '/tmp/wc-unixfs2.img'
    start = int(sys.argv[2]) if len(sys.argv) > 2 else 2048
    build(out, start)
    print('wrote %s: MBR entry0 type=0x06 start=%d sectors=28672' % (out, start))
