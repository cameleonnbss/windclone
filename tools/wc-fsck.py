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
    if cmd == "resize":
        if len(sys.argv) < 4:
            print("usage: wc-fsck.py resize <image> <size_mb|grow>", file=sys.stderr)
            return 2
        return cmd_resize(path, sys.argv[3])
    print("unknown command: %s" % cmd, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
