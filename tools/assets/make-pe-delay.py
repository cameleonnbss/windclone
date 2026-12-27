#!/usr/bin/env python3
"""WindClone — patch an example PE32+ with a real delay-import directory.

    python3 tools/assets/make-pe-delay.py build/apps/HelloDelay.exe

GNU ld for PE does not emit data directory 13, so the example carries two
reserved sections (.diat and .delay) and this script fills them in place:
  * .delay +0    IMAGE_DELAYLOAD_DESCRIPTOR (Attributes=1, all fields RVAs)
                 importing KERNEL32.dll: GetTickCount by name, Sleep by ordinal
  * .delay +32   zero terminator descriptor
  * .delay +64   DLL name "KERNEL32.dll"
  * .delay +80   module handle slot (the loader writes WIN32.DLL's base here)
  * .delay +96   INT: name RVA, ordinal 11 | high bit, zero terminator
  * .delay +128  hint/name entry: hint 0, "GetTickCount"
  * .diat        delay IAT: two 8-byte slots patched by the loader
The PE optional header data directory entry 13 is set to .delay RVA / 64.

SPDX-License-Identifier: MIT
"""
import struct
import sys

DIR_DELAY = 13


def fail(msg):
    raise SystemExit("make-pe-delay: " + msg)


def main():
    if len(sys.argv) != 2:
        fail("usage: make-pe-delay.py <exe>")
    path = sys.argv[1]
    data = bytearray(open(path, "rb").read())
    if data[:2] != b"MZ":
        fail("not an MZ file")
    lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if data[lfanew:lfanew + 4] != b"PE\0\0":
        fail("missing PE signature")
    nsec = struct.unpack_from("<H", data, lfanew + 6)[0]
    optsize = struct.unpack_from("<H", data, lfanew + 20)[0]
    opt = lfanew + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x20B:
        fail("not PE32+")
    sec_tab = opt + optsize
    secs = {}
    for i in range(nsec):
        off = sec_tab + i * 40
        name = bytes(data[off:off + 8]).rstrip(b"\0").decode("latin1")
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        secs[name] = (va, max(vsize, rawsize), rawptr, rawsize)
    if ".diat" not in secs or ".delay" not in secs:
        fail("missing .diat or .delay section in %s" % path)
    diat_rva, diat_span, diat_ptr, _ = secs[".diat"]
    delay_rva, delay_span, delay_ptr, delay_raw = secs[".delay"]
    if diat_span < 16 or delay_span < 256 or delay_raw < 256:
        fail("reserved sections too small (.diat=%d .delay=%d raw=%d)"
             % (diat_span, delay_span, delay_raw))

    # Clear the blob and lay out the delay structures.
    data[delay_ptr:delay_ptr + 256] = b"\0" * 256
    data[diat_ptr:diat_ptr + 16] = b"\0" * 16
    dllname = b"KERNEL32.dll\0"
    hintname = b"GetTickCount\0"
    if len(dllname) > 16 or len(hintname) > 16:
        fail("fixed strings too long")
    data[delay_ptr + 64:delay_ptr + 64 + len(dllname)] = dllname
    data[delay_ptr + 96:delay_ptr + 104] = struct.pack("<Q", delay_rva + 128)
    data[delay_ptr + 104:delay_ptr + 112] = struct.pack("<Q", 0x8000000000000000 | 11)
    data[delay_ptr + 112:delay_ptr + 120] = struct.pack("<Q", 0)
    data[delay_ptr + 128:delay_ptr + 130] = struct.pack("<H", 0)
    data[delay_ptr + 130:delay_ptr + 130 + len(hintname)] = hintname
    desc = struct.pack("<IIIIIIII",
                       1,                    # Attributes: RVA-based
                       delay_rva + 64,       # DllNameRVA
                       delay_rva + 80,       # ModuleHandleRVA
                       diat_rva,             # ImportAddressTableRVA
                       delay_rva + 96,       # ImportNameTableRVA
                       0, 0, 0)              # bound IAT, unload IAT, timestamp
    data[delay_ptr:delay_ptr + 32] = desc
    data[delay_ptr + 32:delay_ptr + 64] = b"\0" * 32

    # Data directory 13 lives at opt + 112 + 13*8.
    dd = opt + 112 + DIR_DELAY * 8
    struct.pack_into("<II", data, dd, delay_rva, 64)
    open(path, "wb").write(data)
    print("make-pe-delay: %s delay dir rva=0x%x .diat=0x%x .delay=0x%x"
          % (path, delay_rva, diat_rva, delay_rva))


if __name__ == "__main__":
    main()
