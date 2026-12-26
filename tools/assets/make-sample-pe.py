#!/usr/bin/env python3
"""Build the PE specimen `file` inspects, byte for byte.

WindClone cannot run a Windows program, and this script does not pretend
otherwise. It builds the smallest *valid* PE32+ image that still has the parts
an inspector must read: two sections whose file offsets differ from their RVAs,
and an import table with two DLLs and three named functions.

The test does not trust this script's layout either: it parses the file with
Python's own `struct` calls and compares every number the guest prints against
the bytes. So the specimen and the parser cannot share a mistake unless the
mistake is in the format itself.

Run from the repository root:

    python3 tools/assets/make-sample-pe.py

SPDX-License-Identifier: MIT
"""
import struct
import sys

OUT = "rootfs/src/hello.exe"

DOS_STUB = b"This program cannot be run in DOS mode.\r\r\n$"


def put(buf, off, data):
    buf[off:off + len(data)] = data


def main():
    buf = bytearray(0x800)

    # --- MS-DOS header + stub -------------------------------------------
    buf[0:2] = b"MZ"
    struct.pack_into("<H", buf, 2, 0x90)      # bytes on the last page
    struct.pack_into("<H", buf, 4, 3)         # pages
    struct.pack_into("<H", buf, 6, 0)         # relocations
    struct.pack_into("<H", buf, 8, 4)         # header paragraphs
    struct.pack_into("<H", buf, 0x0A, 0)      # minimum extra paragraphs
    struct.pack_into("<H", buf, 0x0C, 0xFFFF) # maximum extra paragraphs
    struct.pack_into("<H", buf, 0x10, 0)      # initial SP
    struct.pack_into("<H", buf, 0x14, 0)      # initial IP
    struct.pack_into("<H", buf, 0x18, 0x40)   # relocation table offset
    struct.pack_into("<I", buf, 0x3C, 0x80)   # e_lfanew -> PE header
    put(buf, 0x40, DOS_STUB)

    pe = 0x80
    buf[pe:pe + 4] = b"PE\0\0"

    # --- COFF header -----------------------------------------------------
    coff = pe + 4
    struct.pack_into("<H", buf, coff + 0, 0x8664)   # IMAGE_FILE_MACHINE_AMD64
    struct.pack_into("<H", buf, coff + 2, 2)        # two sections
    struct.pack_into("<I", buf, coff + 4, 0)        # deterministic timestamp
    struct.pack_into("<I", buf, coff + 8, 0)        # no symbol table
    struct.pack_into("<I", buf, coff + 12, 0)
    struct.pack_into("<H", buf, coff + 16, 0xF0)    # PE32+ optional header
    struct.pack_into("<H", buf, coff + 18, 0x0022)  # executable, no relocs stripped

    # --- optional header (PE32+, 240 bytes) ------------------------------
    opt = pe + 24
    struct.pack_into("<H", buf, opt + 0, 0x20B)     # magic: PE32+
    buf[opt + 2] = 1                                # linker major
    struct.pack_into("<I", buf, opt + 4, 0x200)     # SizeOfCode
    struct.pack_into("<I", buf, opt + 8, 0x200)     # SizeOfInitializedData
    struct.pack_into("<I", buf, opt + 16, 0x1000)   # AddressOfEntryPoint
    struct.pack_into("<I", buf, opt + 20, 0x1000)   # BaseOfCode
    struct.pack_into("<Q", buf, opt + 24, 0x140000000)  # ImageBase
    struct.pack_into("<I", buf, opt + 32, 0x1000)   # SectionAlignment
    struct.pack_into("<I", buf, opt + 36, 0x200)    # FileAlignment
    struct.pack_into("<H", buf, opt + 40, 6)        # OS version 6.0
    struct.pack_into("<H", buf, opt + 48, 6)        # subsystem version 6.0
    struct.pack_into("<I", buf, opt + 56, 0x3000)   # SizeOfImage
    struct.pack_into("<I", buf, opt + 60, 0x400)    # SizeOfHeaders
    struct.pack_into("<H", buf, opt + 68, 3)        # console subsystem
    struct.pack_into("<Q", buf, opt + 72, 0x100000) # stack reserve
    struct.pack_into("<Q", buf, opt + 80, 0x1000)   # stack commit
    struct.pack_into("<Q", buf, opt + 88, 0x100000) # heap reserve
    struct.pack_into("<Q", buf, opt + 96, 0x1000)   # heap commit
    struct.pack_into("<I", buf, opt + 108, 16)      # 16 data directories

    # Data directory 1 (imports) is the only one with a value. Its RVA points
    # into .rdata, whose file offset is 0x600 and whose RVA is 0x2000: the two
    # differ by design, so a parser that confuses them reads the wrong bytes.
    struct.pack_into("<II", buf, opt + 112 + 8, 0x2000, 0x3C)

    # --- section headers -------------------------------------------------
    sec = opt + 0xF0
    put(buf, sec, b".text\0\0\0")
    struct.pack_into("<I", buf, sec + 8, 0x10)      # VirtualSize
    struct.pack_into("<I", buf, sec + 12, 0x1000)   # VirtualAddress
    struct.pack_into("<I", buf, sec + 16, 0x200)    # SizeOfRawData
    struct.pack_into("<I", buf, sec + 20, 0x400)    # PointerToRawData
    struct.pack_into("<I", buf, sec + 36, 0x60000020)  # code, execute, read

    sec2 = sec + 40
    put(buf, sec2, b".rdata\0\0")
    struct.pack_into("<I", buf, sec2 + 8, 0x180)
    struct.pack_into("<I", buf, sec2 + 12, 0x2000)
    struct.pack_into("<I", buf, sec2 + 16, 0x200)
    struct.pack_into("<I", buf, sec2 + 20, 0x600)
    struct.pack_into("<I", buf, sec2 + 36, 0x40000040)  # initialized, read

    # --- .text: one harmless function ------------------------------------
    put(buf, 0x400, b"\xB8\x01\x00\x00\x00\xC3")    # mov eax, 1; ret

    # --- .rdata: descriptors, thunks, names ------------------------------
    rd = 0x600
    # descriptor 0 -> KERNEL32.dll, two functions
    struct.pack_into("<IIIII", buf, rd + 0x00, 0x2040, 0, 0, 0x2060, 0x2040)
    # descriptor 1 -> USER32.dll, one function
    struct.pack_into("<IIIII", buf, rd + 0x14, 0x2070, 0, 0, 0x2090, 0x2070)
    # the 20 zero bytes that end the array are already there

    struct.pack_into("<QQQ", buf, rd + 0x40, 0x20A0, 0x20B0, 0)  # ILT 1
    put(buf, rd + 0x60, b"KERNEL32.dll\0")

    struct.pack_into("<QQ", buf, rd + 0x70, 0x20C0, 0)           # ILT 2
    put(buf, rd + 0x90, b"USER32.dll\0")

    struct.pack_into("<H", buf, rd + 0xA0, 0)
    put(buf, rd + 0xA2, b"ExitProcess\0")
    struct.pack_into("<H", buf, rd + 0xB0, 1)
    put(buf, rd + 0xB2, b"GetStdHandle\0")
    struct.pack_into("<H", buf, rd + 0xC0, 2)
    put(buf, rd + 0xC2, b"MessageBoxA\0")

    # The IAT mirrors the ILT so the file is conventional, even though nothing
    # on this OS will ever bind it.
    struct.pack_into("<QQQ", buf, rd + 0xE0, 0x20A0, 0x20B0, 0)
    struct.pack_into("<QQ", buf, rd + 0x100, 0x20C0, 0)

    with open(OUT, "wb") as f:
        f.write(buf)

    # Self-check with the same independent reads the test uses.
    lfanew = struct.unpack_from("<I", buf, 0x3C)[0]
    assert buf[lfanew:lfanew + 4] == b"PE\0\0"
    machine, nsec, _, _, _, optsize, _ = struct.unpack_from(
        "<HHIIIHH", buf, lfanew + 4)
    assert machine == 0x8664 and nsec == 2 and optsize == 0xF0

    print("[make-sample-pe] %s (%d bytes, PE32+ AMD64, %d sections, 2 DLLs, "
          "3 functions)" % (OUT, len(buf), nsec))


if __name__ == "__main__":
    sys.exit(main())
