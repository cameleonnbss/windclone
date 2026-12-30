#!/usr/bin/env python3
"""Build malformed .wcm fixtures from a real module for the loader self-test.

Usage: mkwcm-bad.py <good.wcm> <out-dir-or-files...>

Writes:
  bad_header.wcm    wrong ELF magic
  bad_sections.wcm  valid ELF header, section table beyond the file
  bad_reloc.wcm     real module with a RELA r_offset outside its section
  bad_sym.wcm       real module with a RELA symbol index past symtab
  bad_meta.wcm      real module with .wcm_meta init addend outside the image
"""
import struct
import sys

EHDR = struct.Struct("<16sHHIQQQIHHHHHH")
SHDR = struct.Struct("<IIQQQQIIQQ")
RELA = struct.Struct("<QQq")


def parse_elf(data):
    (ident, etype, machine, version, entry, phoff, shoff, flags, ehsize,
     phentsize, phnum, shentsize, shnum, shstrndx) = EHDR.unpack_from(data, 0)
    shdrs = []
    for i in range(shnum):
        shdrs.append(list(SHDR.unpack_from(data, shoff + i * shentsize)))
    shstr_off = shdrs[shstrndx][4]
    shstr_size = shdrs[shstrndx][5]
    names = {}
    for i, sh in enumerate(shdrs):
        off = shstr_off + sh[0]
        end = data.find(b"\0", off, shstr_off + shstr_size)
        if 0 <= off < shstr_off + shstr_size and end >= 0:
            names[i] = data[off:end].decode("latin1", "replace")
    return dict(ident=ident, etype=etype, machine=machine, version=version,
                entry=entry, phoff=phoff, shoff=shoff, flags=flags,
                ehsize=ehsize, phentsize=phentsize, phnum=phnum,
                shentsize=shentsize, shnum=shnum, shstrndx=shstrndx,
                shdrs=shdrs, names=names)


def rela_entries(data, info):
    off, size = info["shdrs"][info["rela_idx"]][4], info["shdrs"][info["rela_idx"]][5]
    return off, size // RELA.size


def main():
    if len(sys.argv) < 3:
        raise SystemExit("usage: mkwcm-bad.py <good.wcm> <bad_header.wcm> ...")
    good_path = sys.argv[1]
    outs = sys.argv[2:]
    data = bytearray(open(good_path, "rb").read())
    info = parse_elf(data)

    # bad_header.wcm
    bad_header = b"NOT-AN-ELF-FILE".ljust(96, b"\0")

    # bad_sections.wcm: valid header but e_shoff points past the file.
    hdr = bytearray(data[:64])
    struct.pack_into("<Q", hdr, 40, len(data) + 0x1000)
    bad_sections = bytes(hdr) + b"\0" * 64

    # Find first RELA section targeting an allocated section (or any RELA).
    rela_idx = None
    for i, sh in enumerate(info["shdrs"]):
        if sh[1] == 4 and sh[5] >= RELA.size:
            tgt = sh[7]
            if tgt < info["shnum"] and (info["shdrs"][tgt][2] & 0x2):
                rela_idx = i
                break
    if rela_idx is None:
        for i, sh in enumerate(info["shdrs"]):
            if sh[1] == 4 and sh[5] >= RELA.size:
                rela_idx = i
                break
    if rela_idx is None:
        raise SystemExit("no RELA section in %s" % good_path)
    info["rela_idx"] = rela_idx
    roff, count = rela_entries(data, info)
    if count < 1:
        raise SystemExit("empty RELA section")
    r_offset, r_info, r_addend = RELA.unpack_from(data, roff)

    # bad_reloc.wcm: relocation offset far outside target section.
    bad_reloc = bytearray(data)
    struct.pack_into("<Q", bad_reloc, roff, 0x1000000)

    # bad_sym.wcm: symbol index past the end of the symbol table.
    bad_sym = bytearray(data)
    sym_idx = 0xFFFF
    struct.pack_into("<Q", bad_sym, roff + 8, (sym_idx << 32) | (r_info & 0xFFFFFFFF))

    # bad_meta.wcm: change the addend of the .wcm_meta init relocation (offset
    # 56 = magic4 + abi2 + version2 + name24 + license24) to an address far
    # outside the module image. The loader must reject it after relocating.
    meta_idx = None
    for i, name in info["names"].items():
        if name == ".wcm_meta":
            meta_idx = i
            break
    if meta_idx is None:
        raise SystemExit("no .wcm_meta in %s" % good_path)
    meta_rela = None
    for i, sh in enumerate(info["shdrs"]):
        if sh[1] == 4 and sh[7] == meta_idx and sh[5] >= RELA.size:
            meta_rela = i
            break
    if meta_rela is None:
        raise SystemExit("no .rela.wcm_meta in %s" % good_path)
    moff = info["shdrs"][meta_rela][4]
    mcount = info["shdrs"][meta_rela][5] // RELA.size
    bad_meta = bytearray(data)
    changed = False
    for k in range(mcount):
        eo = moff + k * RELA.size
        r_off, r_inf, r_add = RELA.unpack_from(data, eo)
        if r_off == 56:
            struct.pack_into("<q", bad_meta, eo + 16, 0x200000000)
            changed = True
            break
    if not changed:
        raise SystemExit("no init relocation at .wcm_meta+56")
    blobs = {
        "bad_header.wcm": bad_header,
        "bad_sections.wcm": bad_sections,
        "bad_reloc.wcm": bytes(bad_reloc),
        "bad_sym.wcm": bytes(bad_sym),
        "bad_meta.wcm": bytes(bad_meta),
    }
    for out in outs:
        name = out.rsplit("/", 1)[-1]
        if name not in blobs:
            raise SystemExit("unknown fixture name: " + name)
        with open(out, "wb") as f:
            f.write(blobs[name])
    print("mkwcm-bad: wrote %d fixtures" % len(outs))


if __name__ == "__main__":
    main()
