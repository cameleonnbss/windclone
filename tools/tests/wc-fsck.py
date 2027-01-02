#!/usr/bin/env python3
"""WindClone filesystem tool: check, repair and resize the persistent store.

Works on a raw disk image produced by the installer (or a plain blank disk
holding the store at LBA 0). The store lives either at LBA 0 (type-less
superfloppy store) or in an MBR primary partition of type 0x99 created by
the installer:

    MBR sector 0 : partition entry type 0x99, start LBA, sector count
    store header  : "WINDCLONE-DISK" (14 bytes), u32 version @16, u32 count @20
    index         : ceil(count/4) sectors of 128-byte entries, at header+1
    data          : offset 0 at header+1+idx_sectors, 512-byte aligned

Index entry layout: name[64], size u64 @64, isdir u8 @72, data_off u64 @76,
owner[31] @84, ctime u32 @116, mtime u32 @120.

Commands:
  wc-fsck.py check  <image>              validate and report (exit 1 if bad)
  wc-fsck.py repair <image>              fix repairable corruption
  wc-fsck.py resize <image> <size_mb|grow>  grow/shrink the 0x99 partition
  wc-fsck.py info   <image>
SPDX-License-Identifier: MIT
"""
import struct
import sys

MAGIC = b"WINDCLONE-DISK"
DISK_VERSION = 1
PART_TYPE = 0x99
IDX_SIZE = 128
NAME_SIZE = 64
MAX_FILES = 160
FILE_MAX = 524288
SECTOR = 512


def find_partition(img):
    """Return (kind, start, sectors): ('mbr', start, count) for a 0x99
    primary partition, ('lba0', 0, disk_sectors) for a store at sector 0,
    or None."""
    if len(img) < SECTOR:
        return None
    if img[:14] == MAGIC:
        return ("lba0", 0, len(img) // SECTOR)
    if img[510:512] == b"\x55\xaa":
        for i in range(4):
            off = 446 + i * 16
            ptype = img[off + 4]
            start, count = struct.unpack_from("<II", img, off + 8)
            if ptype == PART_TYPE and start > 0 and count > 0:
                return ("mbr", start, count)
    return None


def set_mbr_count(img, start, new_count):
    for i in range(4):
        off = 446 + i * 16
        ptype = img[off + 4]
        st, cnt = struct.unpack_from("<II", img, off + 8)
        if ptype == PART_TYPE and st == start:
            struct.pack_into("<I", img, off + 12, new_count)
            return True
    return False


def parse_store(img, part):
    kind, start, sectors = part
    base = start * SECTOR
    hdr = img[base:base + SECTOR]
    info = {"kind": kind, "start": start, "sectors": sectors, "errors": [],
            "entries": [], "repaired": 0}
    if len(hdr) < SECTOR or hdr[:14] != MAGIC:
        info["errors"].append("invalid store header (magic missing)")
        return info
    version, count = struct.unpack_from("<II", hdr, 16)
    info["version"] = version
    info["count"] = count
    if version != DISK_VERSION:
        info["errors"].append("unsupported store version %d" % version)
        return info
    if count > MAX_FILES:
        info["errors"].append("index count %d out of range" % count)
        info["count"] = count
        return info
    idx_per_sector = SECTOR // IDX_SIZE
    idx_sectors = max(1, (count + idx_per_sector - 1) // idx_per_sector)
    info["idx_sectors"] = idx_sectors
    data_lba = start + 1 + idx_sectors
    data_cap = max(0, (sectors - 1 - idx_sectors)) * SECTOR
    info["data_cap"] = data_cap
    idx = img[(start + 1) * SECTOR:(start + 1 + idx_sectors) * SECTOR]
    for i in range(count):
        e = idx[i * IDX_SIZE:(i + 1) * IDX_SIZE]
        if len(e) < IDX_SIZE:
            info["errors"].append("entry %d truncated" % i)
            continue
        raw_name = e[:NAME_SIZE]
        nul = raw_name.find(b"\x00")
        name = raw_name[:nul].decode("latin-1") if nul > 0 else ""
        size = struct.unpack_from("<Q", e, 64)[0]
        isdir = e[72]
        off = struct.unpack_from("<Q", e, 76)[0]
        err = None
        if nul <= 0:
            err = "invalid name"
        elif size > FILE_MAX:
            err = "size out of range"
        elif isdir > 1:
            err = "invalid type"
        elif off % SECTOR != 0:
            err = "unaligned offset"
        elif off + ((size + SECTOR - 1) // SECTOR) * SECTOR > data_cap:
            err = "data past end of partition"
        elif data_lba + off // SECTOR + (size + SECTOR - 1) // SECTOR > start + sectors:
            err = "data past end of disk"
        info["entries"].append({"i": i, "name": name, "size": size,
                                "isdir": isdir, "off": off, "err": err,
                                "raw": e})
        if err:
            info["errors"].append("entry %d (%s): %s" % (i, name or "?", err))
    return info


def load(path):
    with open(path, "rb") as fh:
        return bytearray(fh.read())


def save(path, img):
    with open(path, "wb") as fh:
        fh.write(img)


def cmd_check(path):
    img = load(path)
    part = find_partition(img)
    if not part:
        print("fsck: no WindClone store found")
        return 1
    info = parse_store(img, part)
    kind, start, sectors = part
    print("fsck: store kind=%s start=%d sectors=%d version=%s count=%s" % (
        kind, start, sectors, info.get("version", "?"), info.get("count", "?")))
    valid = [e for e in info["entries"] if not e["err"]]
    print("fsck: entries valid=%d invalid=%d" % (len(valid), len(info["entries"]) - len(valid)))
    for e in info["entries"]:
        if not e["err"]:
            print("fsck: file /%s size=%d isdir=%d off=%d" % (e["name"], e["size"], e["isdir"], e["off"]))
    for err in info["errors"]:
        print("fsck: error: %s" % err)
    if info["errors"]:
        print("fsck: store CORRUPT (%d issue(s))" % len(info["errors"]))
        return 1
    print("fsck: store ok")
    return 0


def cmd_repair(path):
    img = load(path)
    part = find_partition(img)
    if not part:
        print("fsck: no WindClone store to repair")
        return 1
    kind, start, sectors = part
    base = start * SECTOR
    hdr = bytearray(img[base:base + SECTOR])
    repaired = 0
    if hdr[:14] != MAGIC:
        print("fsck: invalid header -> formatting an empty store")
        hdr = bytearray(SECTOR)
        hdr[:14] = MAGIC
        struct.pack_into("<II", hdr, 16, DISK_VERSION, 0)
        img[base:base + SECTOR] = hdr
        save(path, img)
        print("fsck: repaired 1 entries")
        print("fsck: store ok")
        return 0
    version, count = struct.unpack_from("<II", hdr, 16)
    if version != DISK_VERSION:
        print("fsck: unsupported version %d -> resetting store" % version)
        struct.pack_into("<II", hdr, 16, DISK_VERSION, 0)
        img[base:base + SECTOR] = hdr
        save(path, img)
        print("fsck: repaired 1 entries")
        print("fsck: store ok")
        return 0
    info = parse_store(img, part)
    if count > MAX_FILES:
        count = MAX_FILES
        repaired += 1
        info = parse_store(img, (kind, start, sectors))
    idx_per_sector = SECTOR // IDX_SIZE
    idx_sectors = max(1, (count + idx_per_sector - 1) // idx_per_sector)
    data_cap = max(0, (sectors - 1 - idx_sectors)) * SECTOR
    idx = bytearray(idx_sectors * SECTOR)
    kept = 0
    for e in info["entries"]:
        if e["err"]:
            print("fsck: dropping invalid entry %d (%s: %s)" % (e["i"], e["name"] or "?", e["err"]))
            repaired += 1
            continue
        end = e["off"] + ((e["size"] + SECTOR - 1) // SECTOR) * SECTOR
        if end > data_cap:
            print("fsck: dropping entry %d (%s: data past capacity)" % (e["i"], e["name"]))
            repaired += 1
            continue
        idx[kept * IDX_SIZE:(kept + 1) * IDX_SIZE] = e["raw"]
        kept += 1
    # Zero the old index region then write the compacted index.
    old_idx_sectors = max(1, (info.get("count", 0) + idx_per_sector - 1) // idx_per_sector)
    old_idx_sectors = min(old_idx_sectors, 40)
    n = max(idx_sectors, old_idx_sectors)
    img[(start + 1) * SECTOR:(start + 1 + n) * SECTOR] = b"\x00" * (n * SECTOR)
    img[(start + 1) * SECTOR:(start + 1 + idx_sectors) * SECTOR] = idx
    struct.pack_into("<II", hdr, 16, DISK_VERSION, kept)
    img[base:base + SECTOR] = hdr
    save(path, img)
    print("fsck: repaired %d entries" % repaired)
    print("fsck: store ok (files=%d)" % kept)
    return 0


def cmd_resize(path, target):
    img = load(path)
    part = find_partition(img)
    if not part:
        print("fsck: no WindClone 0x99 partition to resize")
        return 1
    kind, start, sectors = part
    disk_sectors = len(img) // SECTOR
    if kind != "mbr":
        print("fsck: store is at LBA 0 (no partition table); nothing to resize")
        return 1
    info = parse_store(img, part)
    if info["errors"]:
        print("fsck: refusing to resize a corrupt store (run repair first)")
        return 1
    idx_sectors = info["idx_sectors"]
    used_end = 0
    for e in info["entries"]:
        if not e["isdir"]:
            end = e["off"] + ((e["size"] + SECTOR - 1) // SECTOR) * SECTOR
            used_end = max(used_end, end)
    min_data_sectors = (used_end + SECTOR - 1) // SECTOR
    min_sectors = 1 + idx_sectors + min_data_sectors
    if target == "grow":
        new_count = disk_sectors - start
        action = "grow"
    else:
        mb = int(target)
        new_count = min(mb * 2048, disk_sectors - start)
        action = "resize"
    if new_count < min_sectors:
        print("fsck: target too small: need at least %d sectors, requested %d" % (min_sectors, new_count))
        return 1
    if target == "grow" and new_count <= sectors:
        print("fsck: partition already reaches the end of the disk (%d sectors)" % sectors)
        return 1
    if new_count < 2048:
        print("fsck: target partition must be at least 1 MiB")
        return 1
    if not set_mbr_count(img, start, new_count):
        print("fsck: partition entry not found")
        return 1
    save(path, img)
    print("fsck: %s partition 0x99 start=%d old_sectors=%d new_sectors=%d (%d MiB -> %d MiB)" % (
        action, start, sectors, new_count, (sectors * SECTOR) // (1024 * 1024),
        (new_count * SECTOR) // (1024 * 1024)))
    print("fsck: store ok")
    return 0


def cmd_info(path):
    img = load(path)
    print("image: %s (%d bytes, %d sectors)" % (path, len(img), len(img) // SECTOR))
    part = find_partition(img)
    if not part:
        print("partition: none")
        return 1
    kind, start, sectors = part
    print("partition: kind=%s start=%d sectors=%d size_mib=%.1f" % (
        kind, start, sectors, sectors * SECTOR / (1024 * 1024)))
    info = parse_store(img, part)
    print("store: version=%s count=%s errors=%d" % (
        info.get("version", "?"), info.get("count", "?"), len(info["errors"])))
    return 0


# ---------------------------------------------------------------------------
# 0.1.947 : verification et reparation des systemes de fichiers reels.
#   ext2/ext3/ext4 : superbloc, descripteurs de groupes, bitmaps, chaines de
#     blocs (directs/indirects/extents), entrees de repertoire, inodes
#     orphelins, tailles et dates.
#   NTFS : secteur de demarrage, MFT, $DATA, entrees de repertoire, tailles
#     et dates ; reparation des tailles d'entree et du secteur de demarrage.
# ---------------------------------------------------------------------------

def _le16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def _le32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def _le64(b, o):
    return struct.unpack_from("<Q", b, o)[0]


def _put32(b, o, v):
    struct.pack_into("<I", b, o, v & 0xFFFFFFFF)


def _put16(b, o, v):
    struct.pack_into("<H", b, o, v & 0xFFFF)


_CRC32C_POLY = 0x82F63B78
_CRC32C_TABLE = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = (_c >> 1) ^ _CRC32C_POLY if (_c & 1) else (_c >> 1)
    _CRC32C_TABLE.append(_c)


def _crc32c(crc, data):
    for b in data:
        crc = (crc >> 8) ^ _CRC32C_TABLE[(crc ^ b) & 0xFF]
    return crc & 0xFFFFFFFF


def _ext_csum_seed(img):
    """Graine metadata_csum : s_checksum_seed ou crc32c(~0, uuid)."""
    sb = 1024
    if _le32(img, sb + 96) & 0x2000:
        return _le32(img, sb + 0x270)
    return _crc32c(0xFFFFFFFF, bytes(img[sb + 0x68:sb + 0x78]))


def _ext_sb_csum(img):
    return _crc32c(0xFFFFFFFF, bytes(img[1024:1024 + 0x3FC]))


def _ext_gd_csum(seed, group, raw):
    gd = bytearray(raw)
    gd[0x1E] = 0
    gd[0x1F] = 0
    c = _crc32c(seed, struct.pack('<I', group))
    return _crc32c(c, bytes(gd)) & 0xFFFF


def _ext_inode_csum(seed, ino, full, inode_size):
    raw = bytearray(full[:inode_size])
    gen = _le32(raw, 0x64)
    raw[0x7C] = raw[0x7D] = 0
    if inode_size > 128:
        raw[0x82] = raw[0x83] = 0
    c = _crc32c(seed, struct.pack('<II', ino, gen))
    return _crc32c(c, bytes(raw))


def _ext_dir_csum(seed, ino, gen, block):
    c = _crc32c(seed, struct.pack('<II', ino, gen))
    return _crc32c(c, bytes(block[:len(block) - 12]))


class FsReport:
    def __init__(self):
        self.errors = []
        self.repaired = []

    def err(self, msg):
        self.errors.append(msg)
        print("wc-fsck: error: %s" % msg)

    def fix(self, msg):
        self.repaired.append(msg)
        print("wc-fsck: repaired: %s" % msg)


def _ext_read_block(img, bs, blk):
    return img[blk * bs:(blk + 1) * bs]


def _ext_inode_blocks(img, bs, raw, size, rep, ino):
    """Liste les blocs de donnees d'un inode (directs, indirects, extents)."""
    out = []
    flags = _le32(raw, 32)
    nblocks = (size + bs - 1) // bs
    if flags & 0x80000:
        if not nblocks:
            return out

        def walk(node, guard=0):
            if len(node) < 12 or _le16(node, 0) != 0xF30A:
                rep.err("inode %d: extent invalide" % ino)
                return
            entries, depth = _le16(node, 2), _le16(node, 6)
            for i in range(entries):
                e = 12 + i * 12
                if e + 12 > len(node):
                    break
                if depth == 0:
                    ln = _le16(node, e + 4) & 0x7FFF
                    start = (_le16(node, e + 6) << 32) | _le32(node, e + 8)
                    for k in range(ln):
                        out.append(start + k)
                else:
                    child = (_le16(node, e + 8) << 32) | _le32(node, e + 4)
                    if child and guard < 4:
                        out.append(child)
                        walk(_ext_read_block(img, bs, child), guard + 1)
        walk(raw[40:40 + 60])
        return out
    ptrs = [_le32(raw, 40 + 4 * i) for i in range(15)]
    for b in ptrs[:12]:
        if b:
            out.append(b)
    ppb = bs // 4
    if ptrs[12]:
        out.append(ptrs[12])
        ind = _ext_read_block(img, bs, ptrs[12])
        for i in range(min(ppb, max(0, nblocks - len(out)))):
            b = _le32(ind, i * 4)
            if b:
                out.append(b)
    if ptrs[13]:
        out.append(ptrs[13])
        l1 = _ext_read_block(img, bs, ptrs[13])
        for j in range(ppb):
            l2b = _le32(l1, j * 4)
            if not l2b:
                continue
            out.append(l2b)
            l2 = _ext_read_block(img, bs, l2b)
            for i in range(ppb):
                b = _le32(l2, i * 4)
                if b:
                    out.append(b)
    if ptrs[14]:
        out.append(ptrs[14])
        l1 = _ext_read_block(img, bs, ptrs[14])
        for j in range(ppb):
            l2b = _le32(l1, j * 4)
            if not l2b:
                continue
            out.append(l2b)
            l2 = _ext_read_block(img, bs, l2b)
            for k in range(ppb):
                l3b = _le32(l2, k * 4)
                if not l3b:
                    continue
                out.append(l3b)
                l3 = _ext_read_block(img, bs, l3b)
                for i in range(ppb):
                    b = _le32(l3, i * 4)
                    if b:
                        out.append(b)
    return out[:max(nblocks, 0)] if nblocks else out


def _cmd_fs_ext(img, path, repair, rep):
    bs = 1024 << _le32(img, 1024 + 24)
    bcount = _le32(img, 1024 + 4)
    first = _le32(img, 1024 + 20)
    bpg = _le32(img, 1024 + 32)
    ipg = _le32(img, 1024 + 40)
    inodes = _le32(img, 1024 + 0)
    incompat = _le32(img, 1024 + 96)
    ro_compat = _le32(img, 1024 + 100)
    desc_size = 64 if (incompat & 0x80) else 32
    inode_size = _le32(img, 1024 + 88) if _le32(img, 1024 + 76) >= 1 else 128
    csum_on = bool(ro_compat & 0x400)
    seed = _ext_csum_seed(img) if csum_on else 0
    groups = (bcount - first + bpg - 1) // bpg
    print("wc-fsck: ext superblock block_size=%d blocks=%d inodes=%d groups=%d" %
          (bs, bcount, inodes, groups))
    csum_bad = {"sb": False, "gd": set(), "bb": set(), "ib": set(),
                "ino": set(), "dir": set()}
    if csum_on:
        print("wc-fsck: ext metadata_csum actif seed=0x%08x" % seed)
        if _le32(img, 1024 + 0x3FC) != _ext_sb_csum(img):
            csum_bad["sb"] = True
            rep.err("superbloc: checksum invalide (0x%08x != 0x%08x)" %
                    (_le32(img, 1024 + 0x3FC), _ext_sb_csum(img)))
    gd_base = (first + 1) * bs
    gds = []
    for g in range(groups):
        o = gd_base + g * desc_size
        gd = bytearray(img[o:o + desc_size])
        gds.append({"off": o, "raw": gd, "bb": _le32(gd, 0), "ib": _le32(gd, 4),
                    "it": _le32(gd, 8), "freeb": _le16(gd, 12), "freei": _le16(gd, 14),
                    "dirs": _le16(gd, 16), "bb_bad": False, "ib_bad": False})
    if csum_on:
        for g, gd in enumerate(gds):
            stored = _le16(gd["raw"], 0x1E)
            calc = _ext_gd_csum(seed, g, gd["raw"])
            if stored != calc:
                csum_bad["gd"].add(g)
                rep.err("groupe %d: checksum descripteur invalide (0x%04x != 0x%04x)" %
                        (g, stored, calc))
            bb = bytes(img[gd["bb"] * bs:(gd["bb"] + 1) * bs])
            c = _crc32c(seed, bb[:min(bs, bpg // 8)])
            stored = _le16(gd["raw"], 0x18)
            if desc_size >= 0x3C:
                stored |= _le16(gd["raw"], 0x38) << 16
            if stored != c:
                csum_bad["bb"].add(g)
                rep.err("groupe %d: checksum bitmap blocs invalide (0x%08x != 0x%08x)" %
                        (g, stored, c))
            ib = bytes(img[gd["ib"] * bs:(gd["ib"] + 1) * bs])
            c = _crc32c(seed, ib[:min(bs, ipg // 8)])
            stored = _le16(gd["raw"], 0x1A)
            if desc_size >= 0x3C:
                stored |= _le16(gd["raw"], 0x3A) << 16
            if stored != c:
                csum_bad["ib"].add(g)
                rep.err("groupe %d: checksum bitmap inodes invalide (0x%08x != 0x%08x)" %
                        (g, stored, c))
    total_free_b = sum(g["freeb"] for g in gds)
    total_free_i = sum(g["freei"] for g in gds)
    if _le32(img, 1024 + 12) != total_free_b:
        rep.err("superbloc: free_blocks=%d != somme groupes %d" %
                (_le32(img, 1024 + 12), total_free_b))
        if repair:
            _put32(img, 1024 + 12, total_free_b)
            rep.fix("superbloc: free_blocks corrige a %d" % total_free_b)
    if _le32(img, 1024 + 16) != total_free_i:
        rep.err("superbloc: free_inodes=%d != somme groupes %d" %
                (_le32(img, 1024 + 16), total_free_i))
        if repair:
            _put32(img, 1024 + 16, total_free_i)
            rep.fix("superbloc: free_inodes corrige a %d" % total_free_i)

    for g, gd in enumerate(gds):
        for name, val in (("block_bitmap", gd["bb"]), ("inode_bitmap", gd["ib"]),
                          ("inode_table", gd["it"])):
            if val < first or val >= bcount:
                rep.err("groupe %d: %s=%d hors bornes" % (g, name, val))
        gb = min(bpg, bcount - first - g * bpg)
        if gd["freeb"] > gb:
            rep.err("groupe %d: free_blocks=%d > %d" % (g, gd["freeb"], gb))

    # Parcours des inodes alloues.
    reachable = set()
    inode_refs = {}
    inode_missing = set()
    dirs = []
    badblock_issues = []
    size_issues = []
    inode_io = {}
    for ino in range(1, inodes + 1):
        g = (ino - 1) // ipg
        i = (ino - 1) % ipg
        if g >= groups:
            break
        gd = gds[g]
        ibm = _ext_read_block(img, bs, gd["ib"])
        if not (ibm[i >> 3] & (1 << (i & 7))):
            continue
        io = gd["it"] * bs + i * inode_size
        full = bytearray(img[io:io + inode_size])
        raw = bytearray(full[:128])
        mode = _le16(raw, 0)
        if not (mode & 0xF000):
            continue
        if csum_on:
            stored = _le16(full, 0x7C)
            if inode_size > 128:
                stored |= _le16(full, 0x82) << 16
            calc = _ext_inode_csum(seed, ino, full, inode_size)
            if stored != calc:
                csum_bad["ino"].add(ino)
                rep.err("inode %d: checksum invalide (0x%08x != 0x%08x)" %
                        (ino, stored, calc))
        size = _le32(raw, 4)
        if (mode & 0xF000) == 0x8000:
            size |= _le32(raw, 108) << 32
        inode_io[ino] = io
        blocks = _ext_inode_blocks(img, bs, raw, size, rep, ino)
        for b in blocks:
            if b < first or b >= bcount:
                badblock_issues.append((ino, b))
            else:
                inode_refs.setdefault(b, []).append(ino)
        for field, label in ((8, "atime"), (12, "ctime"), (16, "mtime")):
            ts = _le32(raw, field)
            if ts == 0 or ts > 2500000000:
                rep.err("inode %d: date %s invalide (%d)" % (ino, label, ts))
                if repair:
                    _put32(raw, field, 1798761600)
                    img[io:io + 128] = raw
                    rep.fix("inode %d: date %s remise a 2027-01-01" % (ino, label))
        if (mode & 0xF000) == 0x4000:
            dirs.append((ino, size, blocks, _le32(raw, 0x64)))
        if ino > 10 and size > len(blocks) * bs and (mode & 0xF000) in (0x4000, 0x8000):
            size_issues.append((ino, size, len(blocks) * bs))
            if repair:
                newsz = len(blocks) * bs
                _put32(raw, 4, newsz)
                if (mode & 0xF000) == 0x8000:
                    _put32(raw, 108, newsz >> 32)
                img[io:io + 128] = raw

    # Chemins depuis la racine (inode 2) pour signaler chaque erreur.
    edges = []
    for ino, dsize, blocks, gen in dirs:
        for blk in blocks:
            if blk < first or blk >= bcount:
                continue
            data = _ext_read_block(img, bs, blk)
            off = 0
            while off + 8 <= bs:
                cino = _le32(data, off)
                rec = _le16(data, off + 4)
                nl = data[off + 6]
                if rec < 8 or off + rec > bs or (rec & 3):
                    break
                if cino and nl and 8 + nl <= rec:
                    nm = bytes(data[off + 8:off + 8 + nl]).decode("utf-8", "replace")
                    if nm not in (".", ".."):
                        edges.append((ino, nm, cino))
                off += max(rec, 8)
    paths = {2: "/"}
    for _ in range(len(dirs) + 2):
        changed = False
        for par, nm, cino in edges:
            if par in paths and cino not in paths:
                paths[cino] = (paths[par].rstrip("/") + "/" + nm)
                changed = True
        if not changed:
            break

    def pth(ino):
        return paths.get(ino, "/inode-%d" % ino)

    for ino, b in badblock_issues:
        rep.err("chemin %s: inode %d entree vers un bloc inexistant %d" %
                (pth(ino), ino, b))
    for ino, size, maxsz in size_issues:
        rep.err("chemin %s: inode %d taille %d > blocs alloues %d" %
                (pth(ino), ino, size, maxsz))
    if repair:
        for ino, b in badblock_issues:
            io2 = inode_io.get(ino)
            if io2 is None:
                continue
            raw2 = bytearray(img[io2:io2 + 128])
            mode2 = _le16(raw2, 0)
            if mode2 & 0xF000:
                if _le32(raw2, 32) & 0x80000:
                    _put16(raw2, 40, 0xF30A)
                    _put16(raw2, 42, 0)
                    _put16(raw2, 44, 4)
                    _put16(raw2, 46, 0)
                    for k in range(48, 100):
                        raw2[k] = 0
                else:
                    for k in range(40, 100):
                        raw2[k] = 0
                _put32(raw2, 4, 0)
                if (mode2 & 0xF000) == 0x8000:
                    _put32(raw2, 108, 0)
                _put32(raw2, 28, 0)
                img[io2:io2 + 128] = raw2
                for k in list(inode_refs):
                    if ino in inode_refs[k]:
                        inode_refs[k] = [x for x in inode_refs[k] if x != ino]
                        if not inode_refs[k]:
                            del inode_refs[k]
                rep.fix("chemin %s: inode %d bloc(s) inexistant(s) retires, fichier vide" %
                        (pth(ino), ino))
        for ino, size, maxsz in size_issues:
            rep.fix("chemin %s: inode %d taille tronquee a %d octets" %
                    (pth(ino), ino, maxsz))

    # Double allocation : un meme bloc de donnees appartient a deux fichiers.
    def find_free_block(referenced):
        for g in range(groups):
            gd = gds[g]
            bm = _ext_read_block(img, bs, gd["bb"])
            start = first + g * bpg
            gb = min(bpg, bcount - start)
            it_blocks = (ipg * inode_size + bs - 1) // bs
            meta = set(range(0, gd_base // bs + 1))
            meta.add(gd["bb"])
            meta.add(gd["ib"])
            meta.update(range(gd["it"], gd["it"] + it_blocks))
            for idx in range(gb):
                blk = start + idx
                if blk in referenced or blk in meta:
                    continue
                if not (bm[idx >> 3] & (1 << (idx & 7))):
                    return blk
        return None

    def remap_inode_block(ino, oldblk, newblk):
        io2 = inode_io.get(ino)
        if io2 is None:
            return False
        raw2 = bytearray(img[io2:io2 + 128])
        if _le32(raw2, 32) & 0x80000:
            entries = _le16(raw2, 42)
            depth = _le16(raw2, 46)
            if depth == 0:
                for i in range(entries):
                    e = 40 + 12 + i * 12
                    if e + 12 > 100:
                        break
                    ln = _le16(raw2, e + 4) & 0x7FFF
                    start = (_le16(raw2, e + 6) << 32) | _le32(raw2, e + 8)
                    if start <= oldblk < start + ln:
                        nb = newblk - (oldblk - start)
                        _put16(raw2, e + 6, (nb >> 32) & 0xFFFF)
                        _put32(raw2, e + 8, nb & 0xFFFFFFFF)
                        img[io2:io2 + 128] = raw2
                        return True
            return False
        for i in range(12):
            if _le32(raw2, 40 + 4 * i) == oldblk:
                _put32(raw2, 40 + 4 * i, newblk)
                img[io2:io2 + 128] = raw2
                return True
        return False

    for blk in sorted(inode_refs):
        inos = sorted(set(inode_refs[blk]))
        if len(inos) <= 1:
            continue
        rep.err("bloc %d alloue a plusieurs fichiers: %s" %
                (blk, ", ".join(pth(i) for i in inos)))
        if not repair:
            continue
        keeper = inos[0]
        for dup in inos[1:]:
            newblk = find_free_block(set(inode_refs) | {blk})
            if newblk is None:
                rep.err("bloc %d duplique: aucun bloc libre pour %s" % (blk, pth(dup)))
                continue
            data_src = bytes(_ext_read_block(img, bs, blk))
            img[newblk * bs:(newblk + 1) * bs] = data_src
            if remap_inode_block(dup, blk, newblk):
                inode_refs.setdefault(newblk, []).append(dup)
                inode_refs[blk] = [x for x in inode_refs[blk] if x != dup]
                rep.fix("bloc %d duplique: %s copie sur le bloc %d" %
                        (blk, pth(dup), newblk))
            else:
                rep.err("bloc %d duplique: pointeur de %s non reparé" % (blk, pth(dup)))
                # Retire la reference dupliquee de l'inode : taille 0.
                io2 = inode_io.get(dup)
                if io2 is not None:
                    raw2 = bytearray(img[io2:io2 + 128])
                    for k in range(40, 100):
                        raw2[k] = 0
                    _put32(raw2, 4, 0)
                    _put32(raw2, 28, 0)
                    img[io2:io2 + 128] = raw2
                    inode_refs[blk] = [x for x in inode_refs[blk] if x != dup]
                    rep.fix("bloc %d duplique: %s vide" % (blk, pth(dup)))
        if not inode_refs.get(blk):
            inode_refs[blk] = [keeper]

    # Repertoires : entrees, orphelins, tailles.
    def lost_add(cino, srcname):
        """Ajoute une entree dans /lost+found (inode 11) ; renvoie son nom."""
        lino = 11
        if lino > inodes:
            return None
        gg = (lino - 1) // ipg
        ii = (lino - 1) % ipg
        if gg >= groups:
            return None
        io2 = gds[gg]["it"] * bs + ii * inode_size
        raw = bytearray(img[io2:io2 + 128])
        if (_le16(raw, 0) & 0xF000) != 0x4000:
            return None
        lsize = _le32(raw, 4)
        lblocks = _ext_inode_blocks(img, bs, raw, lsize, rep, lino)
        if not lblocks:
            return None
        lb = lblocks[0]
        data = bytearray(_ext_read_block(img, bs, lb))
        tmode = 0
        tg = (cino - 1) // ipg
        ti = (cino - 1) % ipg
        if tg < groups:
            tio = gds[tg]["it"] * bs + ti * inode_size
            traw = img[tio:tio + 128]
            if len(traw) >= 2:
                tmode = _le16(traw, 0)
        clean = srcname.encode("utf-8", "replace")[:180]
        nm = ("#%d-" % cino).encode() + clean
        newrec = (8 + len(nm) + 3) & ~3
        off = 0
        while off + 8 <= bs:
            rec = _le16(data, off + 4)
            if rec < 8 or off + rec > bs or (rec & 3):
                break
            used = (8 + data[off + 6] + 3) & ~3
            if used < 8:
                used = 8
            if rec - used >= newrec:
                _put32(data, off + used, cino)
                _put16(data, off + 4, used)
                _put16(data, off + used + 4, rec - used)
                data[off + used + 6] = len(nm)
                data[off + used + 7] = 2 if (tmode & 0xF000) == 0x4000 else 1
                data[off + used + 8:off + used + 8 + len(nm)] = nm
                img[lb * bs:(lb + 1) * bs] = data
                return nm.decode("utf-8", "replace")
            off += rec
        return None

    def scan_dir(ino, blks, gen):
        for blk in blks:
            if blk < first or blk >= bcount:
                continue
            data = bytearray(_ext_read_block(img, bs, blk))
            if csum_on and len(data) == bs and _le32(data, bs - 12) == 0 and \
                    _le16(data, bs - 8) == 12 and data[bs - 6] == 0 and \
                    data[bs - 5] == 0xDE:
                stored = _le32(data, bs - 4)
                calc = _ext_dir_csum(seed, ino, gen, data)
                if stored != calc:
                    csum_bad["dir"].add((ino, blk))
                    rep.err("chemin %s: checksum bloc repertoire %d invalide (0x%08x != 0x%08x)" %
                            (pth(ino), blk, stored, calc))
            off = 0
            dirty = False
            while off + 8 <= bs:
                cino = _le32(data, off)
                rec = _le16(data, off + 4)
                nl = data[off + 6]
                if rec < 8 or off + rec > bs or (rec & 3):
                    rep.err("chemin %s: entree de longueur invalide a %d" % (pth(ino), off))
                    if repair:
                        _put16(data, off + 4, bs - off)
                        rec = bs - off
                        dirty = True
                    else:
                        break
                if cino:
                    if cino > inodes:
                        rep.err("chemin %s: entree vers inode %d hors bornes" % (pth(ino), cino))
                        if repair:
                            _put32(data, off, 0)
                            dirty = True
                    elif nl == 0 or 8 + nl > rec:
                        raw = bytes(data[off + 8:min(off + 8 + nl, off + rec)]).split(b"\x00")[0]
                        rname = raw.decode("utf-8", "replace")
                        if 8 + nl > rec:
                            rep.err("chemin %s/%s: nom trop long (%d octets pour une entree de %d)" %
                                    (pth(ino).rstrip("/"), rname, nl, rec))
                        else:
                            rep.err("chemin %s/%s: nom de longueur invalide (%d)" %
                                    (pth(ino).rstrip("/"), rname, nl))
                        if repair:
                            moved = None
                            if 8 + nl > rec:
                                gg = (cino - 1) // ipg
                                ii = (cino - 1) % ipg
                                if gg < groups:
                                    ibm2 = _ext_read_block(img, bs, gds[gg]["ib"])
                                    ioff = gds[gg]["it"] * bs + ii * inode_size
                                    iraw = img[ioff:ioff + 128]
                                    if (ibm2[ii >> 3] & (1 << (ii & 7))) and \
                                            (len(iraw) >= 2 and _le16(iraw, 0) & 0xF000):
                                        moved = lost_add(cino, rname[:200])
                            _put32(data, off, 0)
                            data[off + 6] = 0
                            dirty = True
                            if moved:
                                reachable.add(cino)
                                rep.fix("chemin %s/%s: entree deplacee dans /lost+found sous le nom %s" %
                                        (pth(ino).rstrip("/"), rname, moved))
                            else:
                                rep.fix("chemin %s/%s: entree invalide retiree" %
                                        (pth(ino).rstrip("/"), rname))
                    else:
                        name = bytes(data[off + 8:off + 8 + nl]).decode("utf-8", "replace")
                        if name not in (".", ".."):
                            reachable.add(cino)
                            inode_missing.add(cino)
                            gg = (cino - 1) // ipg
                            ii = (cino - 1) % ipg
                            if gg < groups:
                                ibm2 = _ext_read_block(img, bs, gds[gg]["ib"])
                                if not (ibm2[ii >> 3] & (1 << (ii & 7))):
                                    rep.err("chemin %s/%s: entree vers inode %d libre" %
                                            (pth(ino).rstrip("/"), name, cino))
                                    if repair:
                                        ibm2[ii >> 3] |= (1 << (ii & 7))
                                        img[gds[gg]["ib"] * bs:(gds[gg]["ib"] + 1) * bs] = ibm2
                                        gds[gg]["freei"] = max(0, gds[gg]["freei"] - 1)
                                        _put16(gds[gg]["raw"], 14, gds[gg]["freei"])
                                        img[gds[gg]["off"]:gds[gg]["off"] + desc_size] = gds[gg]["raw"]
                                        rep.fix("chemin %s/%s: bitmap inode marque alloue" %
                                                (pth(ino).rstrip("/"), name))
                off += max(rec, 8)
            if dirty:
                img[blk * bs:(blk + 1) * bs] = data
                rep.fix("chemin %s: bloc repertoire %d repare" % (pth(ino), blk))
    for ino, size, blocks, gen in dirs:
        scan_dir(ino, blocks, gen)
    # Le repertoire racine (inode 2) et tout inode reference sont valides.
    reachable.add(2)
    # Bitmap de blocs : blocs references marques libres, bits orphelins.
    referenced = set(inode_refs.keys())
    for g, gd in enumerate(gds):
        bm = bytearray(_ext_read_block(img, bs, gd["bb"]))
        start = first + g * bpg
        gb = min(bpg, bcount - start)
        changed = False
        it_blocks = (ipg * inode_size + bs - 1) // bs
        meta = set(range(0, gd_base // bs + 1))
        meta.add(gd["bb"])
        meta.add(gd["ib"])
        meta.update(range(gd["it"], gd["it"] + it_blocks))
        for idx in range(gb):
            blk = start + idx
            bit = bool(bm[idx >> 3] & (1 << (idx & 7)))
            is_ref = blk in referenced
            is_meta = blk in meta
            if is_ref and not bit:
                rep.err("bitmap blocs: bloc %d reference par inode %s marque libre" %
                        (blk, inode_refs.get(blk, [])))
                if repair:
                    bm[idx >> 3] |= (1 << (idx & 7))
                    changed = True
                    rep.fix("bitmap blocs: bloc %d marque alloue" % blk)
            elif bit and not is_ref and not is_meta:
                rep.err("bitmap blocs: bloc %d alloue mais non reference (orphelin)" % blk)
                if repair:
                    bm[idx >> 3] &= ~(1 << (idx & 7))
                    changed = True
                    rep.fix("bitmap blocs: bloc orphelin %d libere" % blk)
        if changed:
            img[gd["bb"] * bs:(gd["bb"] + 1) * bs] = bm
        if repair:
            free = sum(1 for idx in range(gb)
                       if not (bm[idx >> 3] & (1 << (idx & 7))))
            if free != gd["freeb"]:
                rep.fix("groupe %d: free_blocks %d -> %d" % (g, gd["freeb"], free))
                gd["freeb"] = free
                _put16(gd["raw"], 12, free)
                img[gd["off"]:gd["off"] + desc_size] = gd["raw"]

    # Inodes orphelins (alloues, non atteints depuis la racine).
    for g, gd in enumerate(gds):
        ibm = bytearray(_ext_read_block(img, bs, gd["ib"]))
        changed = False
        for i in range(ipg):
            ino = g * ipg + i + 1
            if ino > inodes:
                break
            if not (ibm[i >> 3] & (1 << (i & 7))):
                continue
            if ino <= 10 or ino in reachable:
                continue
            io = gd["it"] * bs + i * inode_size
            raw = img[io:io + 128]
            if not (_le16(raw, 0) & 0xF000):
                continue
            rep.err("inode %d orphelin (alloue mais absent des repertoires)" % ino)
            if repair:
                raw_orph = bytearray(img[io:io + 128])
                osize = _le32(raw_orph, 4)
                if (_le16(raw_orph, 0) & 0xF000) == 0x8000:
                    osize |= _le32(raw_orph, 108) << 32
                for ob in _ext_inode_blocks(img, bs, raw_orph, osize, rep, ino):
                    if ob < first or ob >= bcount:
                        continue
                    og = (ob - first) // bpg
                    oi = ob - first - og * bpg
                    if og < groups:
                        obm = bytearray(_ext_read_block(img, bs, gds[og]["bb"]))
                        if obm[oi >> 3] & (1 << (oi & 7)):
                            obm[oi >> 3] &= ~(1 << (oi & 7))
                            img[gds[og]["bb"] * bs:(gds[og]["bb"] + 1) * bs] = obm
                            gds[og]["freeb"] = min(min(bpg, bcount - first - og * bpg), gds[og]["freeb"] + 1)
                            _put16(gds[og]["raw"], 12, gds[og]["freeb"])
                            img[gds[og]["off"]:gds[og]["off"] + desc_size] = gds[og]["raw"]
                for zi in range(128):
                    img[io + zi] = 0
                ibm[i >> 3] &= ~(1 << (i & 7))
                changed = True
                rep.fix("inode %d orphelin libere (blocs de donnees rendus au disque)" % ino)
        if changed:
            img[gd["ib"] * bs:(gd["ib"] + 1) * bs] = ibm
            gd["freei"] = sum(1 for i in range(ipg)
                              if not (ibm[i >> 3] & (1 << (i & 7))))
            _put16(gd["raw"], 14, gd["freei"])
            img[gd["off"]:gd["off"] + desc_size] = gd["raw"]
    if repair:
        _put32(img, 1024 + 12, sum(g["freeb"] for g in gds))
        _put32(img, 1024 + 16, sum(g["freei"] for g in gds))
        if csum_on:
            # Recalcule toutes les sommes metadata_csum apres les corrections :
            # bitmaps, descripteurs de groupe, inodes alloues, blocs de
            # repertoire, puis superbloc en dernier.
            for g, gd in enumerate(gds):
                bb = bytes(img[gd["bb"] * bs:(gd["bb"] + 1) * bs])
                c = _crc32c(seed, bb[:min(bs, bpg // 8)])
                _put16(gd["raw"], 0x18, c & 0xFFFF)
                if desc_size >= 0x3C:
                    _put16(gd["raw"], 0x38, (c >> 16) & 0xFFFF)
                ib = bytes(img[gd["ib"] * bs:(gd["ib"] + 1) * bs])
                c = _crc32c(seed, ib[:min(bs, ipg // 8)])
                _put16(gd["raw"], 0x1A, c & 0xFFFF)
                if desc_size >= 0x3C:
                    _put16(gd["raw"], 0x3A, (c >> 16) & 0xFFFF)
                _put16(gd["raw"], 0x1E, _ext_gd_csum(seed, g, gd["raw"]))
                img[gd["off"]:gd["off"] + desc_size] = gd["raw"]
                if g in csum_bad["bb"]:
                    rep.fix("groupe %d: checksum bitmap blocs recalcule" % g)
                if g in csum_bad["ib"]:
                    rep.fix("groupe %d: checksum bitmap inodes recalcule" % g)
                if g in csum_bad["gd"]:
                    rep.fix("groupe %d: checksum descripteur recalcule" % g)
            for ino in range(1, inodes + 1):
                g = (ino - 1) // ipg
                if g >= groups:
                    break
                gd = gds[g]
                i = (ino - 1) % ipg
                ibm = _ext_read_block(img, bs, gd["ib"])
                if not (ibm[i >> 3] & (1 << (i & 7))):
                    continue
                io = gd["it"] * bs + i * inode_size
                full = bytearray(img[io:io + inode_size])
                if len(full) < inode_size or not (_le16(full, 0) & 0xF000):
                    continue
                c = _ext_inode_csum(seed, ino, full, inode_size)
                _put16(full, 0x7C, c & 0xFFFF)
                if inode_size > 128:
                    _put16(full, 0x82, (c >> 16) & 0xFFFF)
                img[io:io + inode_size] = full
                if ino in csum_bad["ino"]:
                    rep.fix("inode %d: checksum recalcule" % ino)
            for ino, size, blocks, gen in dirs:
                for blk in blocks:
                    if blk < first or blk >= bcount:
                        continue
                    data = bytearray(_ext_read_block(img, bs, blk))
                    if len(data) != bs or _le32(data, bs - 12) != 0 or \
                            _le16(data, bs - 8) != 12 or data[bs - 6] != 0 or \
                            data[bs - 5] != 0xDE:
                        continue
                    _put32(data, bs - 4, _ext_dir_csum(seed, ino, gen, data))
                    img[blk * bs:(blk + 1) * bs] = data
                    if (ino, blk) in csum_bad["dir"]:
                        rep.fix("repertoire inode %d: checksum bloc %d recalcule" %
                                (ino, blk))
            _put32(img, 1024 + 0x3FC, _ext_sb_csum(img))
            if csum_bad["sb"]:
                rep.fix("superbloc: checksum recalcule")


def _cmd_fs_ntfs(img, path, repair, rep):
    sec = img[:512]
    if len(sec) < 512 or sec[3:7] != b"NTFS":
        rep.err("NTFS: secteur de demarrage invalide (signature NTFS absente)")
        if repair and len(img) >= 1024 and img[-512 + 3:-512 + 7] == b"NTFS":
            img[:512] = img[-512:]
            rep.fix("NTFS: secteur de demarrage restaure depuis la copie de secours")
            sec = bytes(img[:512])
        else:
            return
    bps = _le16(sec, 11)
    spc = sec[13]
    cluster = bps * spc if bps and spc else 0
    total = _le64(sec, 40)
    mft_lcn = _le64(sec, 48)
    cpr = struct.unpack_from("<b", sec, 64)[0]
    rec_size = (1 << (-cpr)) if cpr < 0 else cpr * cluster
    print("wc-fsck: NTFS boot bps=%d spc=%d clusters=%d mft_lcn=%d record=%d" %
          (bps, spc, total // spc if spc else 0, mft_lcn, rec_size))
    if bps != 512 or spc == 0 or rec_size != 1024:
        rep.err("NTFS: geometrie invalide (bps=%d spc=%d record=%d)" % (bps, spc, rec_size))
        return
    if total * bps > len(img):
        rep.err("NTFS: taille de volume %d > image %d" % (total * bps, len(img)))
    if mft_lcn * cluster + rec_size > len(img):
        rep.err("NTFS: MFT hors image")
        return

    def fixup(rec):
        uoff, ucnt = _le16(rec, 4), _le16(rec, 6)
        if uoff <= 0 or uoff + ucnt * 2 > len(rec):
            return rec
        for i in range(rec_size // 512):
            if i + 1 < ucnt:
                val = _le16(rec, uoff + (i + 1) * 2)
                rec[(i + 1) * 512 - 2] = val & 0xFF
                rec[(i + 1) * 512 - 1] = val >> 8
        return rec

    def mft(recno):
        off = mft_lcn * cluster + recno * rec_size
        rec = bytearray(img[off:off + rec_size])
        if len(rec) < rec_size or rec[:4] != b"FILE":
            return None
        return fixup(rec)

    def attrs(rec):
        off = _le16(rec, 20)
        while off + 8 <= rec_size:
            t = _le32(rec, off)
            ln = _le32(rec, off + 4)
            if t == 0xFFFFFFFF or ln < 16:
                break
            yield off, t, ln
            off += ln

    def data_size(rec):
        for off, t, ln in attrs(rec):
            if t == 0x80 and rec[off + 9] == 0:
                if rec[off + 8]:
                    return _le64(rec, off + 48)
                return _le32(rec, off + 16)
        return 0

    def fname_key(data, o):
        nl = data[o + 64]
        raw = bytes(data[o + 66:o + 66 + nl * 2])
        name = raw.decode("utf-16-le", "replace")
        return name, o + 48

    def decode_runs(data):
        res = []
        pos = 0
        vcn = 0
        lcn = 0
        while pos < len(data) and data[pos] != 0:
            hdr = data[pos]
            pos += 1
            lsz = hdr & 0x0F
            osz = (hdr >> 4) & 0x0F
            if lsz == 0 or lsz > 8 or osz > 8 or pos + lsz + osz > len(data):
                break
            ln = int.from_bytes(data[pos:pos + lsz], "little")
            pos += lsz
            if osz == 0:
                res.append((vcn, ln, None))
                vcn += ln
                continue
            delta = int.from_bytes(data[pos:pos + osz], "little", signed=True)
            pos += osz
            lcn += delta
            res.append((vcn, ln, lcn))
            vcn += ln
        return res

    mft_records = 128
    r0 = mft(0)
    if r0 is not None:
        for off, t, ln in attrs(r0):
            if t == 0x80 and r0[off + 8]:
                mft_records = min(1024, _le64(r0, off + 48) // rec_size)
                break
    # Chaque repertoire (enregistrement MFT avec $INDEX_ROOT) est verifie,
    # y compris ceux dont les entrees debordent en $INDEX_ALLOCATION.
    for dir_rec in range(mft_records):
        root = mft(dir_rec)
        if root is None:
            continue
        rec_abs = mft_lcn * cluster + dir_rec * rec_size
        for off, t, ln in attrs(root):
            if t != 0x90:
                continue
            vo = _le16(root, off + 20)
            vlen = _le32(root, off + 16)
            val = bytes(root[off + vo:off + vo + vlen])
            if len(val) < 32:
                rep.err("NTFS: $INDEX_ROOT racine tronque")
                continue
            idx_size = _le32(val, 8)
            if idx_size < 512:
                idx_size = cluster
            # $INDEX_ALLOCATION (attribut 0xA0, nom $I30) : runlist et taille.
            idx_runs = None
            idx_rsize = 0
            for aoff, at, aln in attrs(root):
                if at != 0xA0:
                    continue
                if root[aoff + 8]:
                    ro = _le16(root, aoff + 32)
                    idx_runs = decode_runs(bytes(root[aoff + ro:aoff + aln]))
                    idx_rsize = _le64(root, aoff + 48)
                break

            def idx_block_abs(vcn):
                if idx_runs is None:
                    return None
                for rv, rl, rlcn in idx_runs:
                    if rv <= vcn < rv + rl:
                        if rlcn is None:
                            return None
                        return (rlcn + (vcn - rv)) * cluster
                return None

            def check_entries(buf, node_off, base_abs, depth, seen):
                eoff = _le32(buf, node_off)
                esize = _le32(buf, node_off + 4)
                p = node_off + eoff
                end = p + esize
                if end > len(buf):
                    end = len(buf)
                if p < node_off:
                    return
                while p + 16 <= end:
                    elen = _le16(buf, p + 8)
                    klen = _le16(buf, p + 10)
                    flags = _le16(buf, p + 12)
                    if elen < 16 or p + elen > end:
                        break
                    if flags & 1 and elen >= 24 and depth < 4:
                        child = _le64(buf, p + elen - 8)
                        if child not in seen:
                            seen.add(child)
                            babs = idx_block_abs(child)
                            if babs is None or babs + idx_size > len(img):
                                rep.err("NTFS: bloc d'index VCN %d hors image" % child)
                            else:
                                blk = bytearray(img[babs:babs + idx_size])
                                if blk[:4] != b"INDX":
                                    rep.err("NTFS: bloc d'index VCN %d sans signature INDX" % child)
                                else:
                                    fixup(blk)
                                    check_entries(blk, 24, babs, depth + 1, seen)
                    if flags & 2:
                        break
                    if klen >= 66 and p + 16 + klen <= len(buf):
                        key = bytes(buf[p + 16:p + 16 + klen])
                        key_abs = base_abs + p + 16
                        name, szoff = fname_key(key, 0)
                        ref = _le64(buf, p) & 0xFFFFFFFFFFFF
                        fsz = _le64(key, szoff)
                        frec = mft(ref)
                        if frec is None:
                            rep.err("NTFS: entree '%s' pointe vers MFT %d invalide" % (name, ref))
                        else:
                            dsz = data_size(frec)
                            if dsz and fsz != dsz:
                                rep.err("NTFS: entree '%s' taille=%d != $DATA real_size=%d" %
                                        (name, fsz, dsz))
                                if repair:
                                    struct.pack_into("<Q", img, key_abs + szoff, dsz)
                                    rep.fix("NTFS: taille de l'entree '%s' corrigee a %d" %
                                            (name, dsz))
                            for fld, lbl in ((8, "ctime"), (16, "mtime"), (24, "atime")):
                                ts = _le64(key, fld) // 10000000
                                if ts < 12000000000 or ts > 20000000000:
                                    rep.err("NTFS: entree '%s' date %s invalide" % (name, lbl))
                                    if repair:
                                        struct.pack_into(
                                            "<Q", img, key_abs + fld,
                                            (int(__import__("time").time()) + 11644473600) * 10000000)
                                        rep.fix("NTFS: date %s de '%s' remise a maintenant" %
                                                (lbl, name))
                    p += elen

            check_entries(val, 16, rec_abs + off + vo, 0, set())




def cmd_check_fs(path, repair=False):
    img = bytearray(load(path))
    rep = FsReport()
    if len(img) >= 2048 and _le16(img, 1024 + 56) == 0xEF53:
        print("wc-fsck: type=ext2/3/4 image=%s" % path)
        _cmd_fs_ext(img, path, repair, rep)
    elif len(img) >= 512 and img[3:7] == b"NTFS":
        print("wc-fsck: type=ntfs image=%s" % path)
        _cmd_fs_ntfs(img, path, repair, rep)
    else:
        print("wc-fsck: systeme de fichiers non reconnu (ni ext2/3/4 ni NTFS)")
        return 1
    print("wc-fsck: resume erreurs=%d repares=%d" % (len(rep.errors), len(rep.repaired)))
    if repair:
        if rep.repaired:
            save(path, img)
        if rep.errors and len(rep.repaired) < len(rep.errors):
            print("wc-fsck: certaines erreurs ne sont pas reparables")
            return 1
        print("wc-fsck: fs ok apres reparation" if rep.errors else "wc-fsck: fs ok")
        return 0
    if rep.errors:
        print("wc-fsck: fs CORRUPT (%d erreur(s))" % len(rep.errors))
        return 1
    print("wc-fsck: fs ok")
    return 0


def main():
    if len(sys.argv) < 3:
        print(__doc__.strip())
        return 2
    cmd, path = sys.argv[1], sys.argv[2]
    if cmd == "check":
        return cmd_check(path)
    if cmd == "repair":
        return cmd_repair(path)
    if cmd == "info":
        return cmd_info(path)
    if cmd == "check-fs":
        return cmd_check_fs(path, False)
    if cmd == "repair-fs":
        return cmd_check_fs(path, True)
    if cmd == "resize":
        if len(sys.argv) < 4:
            print("usage: wc-fsck.py resize <image> <size_mb|grow>", file=sys.stderr)
            return 2
        return cmd_resize(path, sys.argv[3])
    print("unknown command: %s" % cmd, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
