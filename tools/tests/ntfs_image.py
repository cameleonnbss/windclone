#!/usr/bin/env python3
"""Fabrique une petite image NTFS valide (boot NTFS, MFT, $DATA resident et
non resident, $FILE_NAME longs UTF-16, $INDEX_ROOT et $INDEX_ALLOCATION avec
un repertoire de 40 entrees sur deux blocs INDX) pour les tests WindClone.
SPDX-License-Identifier: MIT
"""
import struct
import sys

CLUSTER = 512 * 8


def attr_res(t, val, aid, flags=0):
    vo = 24
    ln = (vo + len(val) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<IIBBHHH', b, 0, t, ln, 0, 0, 0, flags, aid)
    struct.pack_into('<IHH', b, 16, len(val), vo, 0)
    b[vo:vo + len(val)] = val
    return bytes(b)


def attr_nonres(t, aid, runs, alloc, real, init=0, name=None):
    nm = name.encode('utf-16-le') if name else b''
    no = 64
    ro = (64 + len(nm) + 7) & ~7
    ln = (ro + len(runs) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<IIBBHHH', b, 0, t, ln, 1, len(name) if name else 0, 0, 0, aid)
    if name:
        struct.pack_into('<H', b, 10, no)
        b[no:no + len(nm)] = nm
    struct.pack_into('<QQ', b, 16, 0, 0)
    struct.pack_into('<HHIQQQ', b, 32, ro, 0, 0, alloc, real, init)
    b[ro:ro + len(runs)] = runs
    return bytes(b)


def filename_val(parent, name, alloc, real, flags, ts):
    u = name.encode('utf-16-le')
    v = bytearray(66 + len(u))
    struct.pack_into('<Q', v, 0, parent)
    struct.pack_into('<QQQQ', v, 8, ts, ts, ts, ts)
    struct.pack_into('<QQ', v, 40, alloc, real)
    struct.pack_into('<I', v, 56, flags)
    v[64] = len(name)
    v[65] = 3
    v[66:] = u
    return bytes(v)


def mft_record(attrs, is_dir=False, seq=1):
    rec = bytearray(1024)
    rec[0:4] = b'FILE'
    struct.pack_into('<HH', rec, 4, 48, 3)
    struct.pack_into('<HH', rec, 16, seq, 1)
    attr_off = 56
    struct.pack_into('<HHHH', rec, 20, attr_off, (2 if is_dir else 1), 0, 1024)
    struct.pack_into('<H', rec, 40, 0)
    p = attr_off
    for a in attrs:
        rec[p:p + len(a)] = a
        p += len(a)
    struct.pack_into('<II', rec, p, 0xFFFFFFFF, 0)
    p += 8
    struct.pack_into('<I', rec, 24, p)
    struct.pack_into('<I', rec, 28, 1024)
    seqv = 0x1234
    struct.pack_into('<H', rec, 48, seqv)
    for i in range(2):
        end = (i + 1) * 512
        orig = struct.unpack_from('<H', rec, end - 2)[0]
        struct.pack_into('<H', rec, 50 + i * 2, orig)
        struct.pack_into('<H', rec, end - 2, seqv)
    return bytes(rec)


def index_entry(recno, name, alloc, real, flags, ts, child=None, last=False):
    if last:
        if child is None:
            return struct.pack('<QHHHH', 0, 16, 0, 2, 0)
        return struct.pack('<QHHHH', 0, 24, 0, 3, 0) + struct.pack('<Q', child)
    key = filename_val(recno, name, alloc, real, flags, ts)
    ln = (16 + len(key) + (8 if child is not None else 0) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<QHHH', b, 0, recno | (1 << 48), ln, len(key),
                     1 if child is not None else 0)
    b[16:16 + len(key)] = key
    if child is not None:
        struct.pack_into('<Q', b, ln - 8, child)
    return bytes(b)


def nonresident_content():
    return b'NTFS-DEBUT-LONG\n' + b'ABCDEFGHIJ' * 440 + b'\nNTFS-FIN-LONG\n'


def make_indx_block(vcn, entries, is_dir=True):
    """Bloc INDX de 4096 octets : en-tete, USA et entrees d'index."""
    blk = bytearray(CLUSTER)
    blk[0:4] = b'INDX'
    usa_off = 0x28
    usa_cnt = CLUSTER // 512 + 1
    eoff = (16 + usa_cnt * 2 + 7) & ~7
    struct.pack_into('<HH', blk, 4, usa_off, usa_cnt)
    struct.pack_into('<Q', blk, 8, 0)
    struct.pack_into('<Q', blk, 16, vcn)
    body = entries + index_entry(0, '', 0, 0, 0, 0, last=True)
    struct.pack_into('<IIII', blk, 0x18, eoff, eoff + len(body),
                     CLUSTER - 0x18, 0)
    p = 0x18 + eoff
    blk[p:p + len(body)] = body
    seqv = 0x5678
    struct.pack_into('<H', blk, usa_off, seqv)
    for i in range(CLUSTER // 512):
        end = (i + 1) * 512
        orig = struct.unpack_from('<H', blk, end - 2)[0]
        struct.pack_into('<H', blk, usa_off + 2 + i * 2, orig)
        struct.pack_into('<H', blk, end - 2, seqv)
    return bytes(blk)


def add_file(img, mft_lcn, recno, parent, name, data, ts, resident=True,
             data_lcn=[80], is_dir=False, extra_attrs=None):
    if resident:
        data_attr = attr_res(0x80, data, 3)
        alloc = CLUSTER
    else:
        ncl = (len(data) + CLUSTER - 1) // CLUSTER
        lcn = data_lcn[0]
        img[lcn * CLUSTER:lcn * CLUSTER + len(data)] = data
        data_lcn[0] = lcn + ncl
        run = bytes([0x11, ncl, lcn & 0xFF, (lcn >> 8) & 0xFF])
        data_attr = attr_nonres(0x80, 3, run, ncl * CLUSTER, len(data), len(data))
        alloc = ncl * CLUSTER
    si = bytearray(48)
    struct.pack_into('<QQQQ', si, 0, ts, ts, ts, ts)
    struct.pack_into('<I', si, 32, 0x20)
    attrs = [
        attr_res(0x10, bytes(si), 1),
        attr_res(0x30, filename_val(parent, name, alloc, len(data),
                                     0x10000000 if is_dir else 0x20, ts), 2),
    ]
    if extra_attrs:
        attrs += extra_attrs
    if not is_dir:
        attrs.append(data_attr)
    off = mft_lcn * CLUSTER + recno * 1024
    img[off:off + 1024] = mft_record(attrs, is_dir=is_dir)
    return alloc


def make(path, corrupt=False):
    bps, spc = 512, 8
    cluster = bps * spc
    clusters = 4096
    img = bytearray(clusters * cluster)
    mft_lcn = 4
    mft_clusters = 32
    ts = (int((2027 - 1970) * 365.25 * 86400) + 11644473600) * 10000000
    files = [
        (16, 'bonjour.txt', b'Bonjour NTFS depuis WindClone\n', True),
        (17, 'Rapport long NTFS.txt', nonresident_content(), False),
    ]
    data_lcn = [80]
    for recno, name, data, resident in files:
        add_file(img, mft_lcn, recno, 5, name, data, ts, resident, data_lcn)

    # Repertoire /Beaucoup : 40 fichiers, index deborde en $INDEX_ALLOCATION
    # (deux blocs INDX : entrees 0..19, cle separateur 20, entrees 21..39).
    many = []
    for i in range(40):
        recno = 32 + i
        name = 'fichier-%02d.txt' % i
        data = ('contenu fichier %02d\n' % i).encode()
        add_file(img, mft_lcn, recno, 18, name, data, ts, True, data_lcn)
        many.append((recno, name, data))
    many.sort(key=lambda x: x[1].upper())
    entries = [index_entry(r, n, CLUSTER, len(d), 0x20, ts) for r, n, d in many]
    sep = entries[20]
    leaf0 = b''.join(entries[:20])
    leaf1 = b''.join(entries[21:])
    idx_lcn = 40
    img[idx_lcn * CLUSTER:(idx_lcn + 1) * CLUSTER] = make_indx_block(0, leaf0)
    img[(idx_lcn + 1) * CLUSTER:(idx_lcn + 2) * CLUSTER] = make_indx_block(1, leaf1)
    sep_entry = index_entry(many[20][0], many[20][1], CLUSTER, len(many[20][2]),
                            0x20, ts, child=0)
    root_entries = sep_entry + index_entry(0, '', 0, 0, 0, 0, child=1, last=True)
    troot = bytearray(32)
    struct.pack_into('<III', troot, 0, 0x30, 1, CLUSTER)
    struct.pack_into('<I', troot, 12, 1)
    struct.pack_into('<II', troot, 16, 16, 16 + len(root_entries))
    struct.pack_into('<I', troot, 24, 16 + len(root_entries))
    struct.pack_into('<I', troot, 28, 1)
    iroot = bytes(troot) + root_entries
    ia = attr_nonres(0xA0, 4, bytes([0x11, 2, idx_lcn, 0]),
                     2 * CLUSTER, 2 * CLUSTER, 2 * CLUSTER, name='$I30')
    add_file(img, mft_lcn, 18, 5, 'Beaucoup', b'', ts, is_dir=True,
             extra_attrs=[attr_res(0x90, iroot, 3), ia])

    # Racine : $INDEX_ROOT avec les trois entrees, triees.
    root_items = [('Beaucoup', 18, 0, 0, 0x10000000),
                  ('bonjour.txt', 16, CLUSTER, len(files[0][2]), 0x20),
                  ('Rapport long NTFS.txt', 17,
                   ((len(files[1][2]) + CLUSTER - 1) // CLUSTER) * CLUSTER,
                   len(files[1][2]), 0x20)]
    root_items.sort(key=lambda x: x[0].upper())
    entries = b''
    for name, recno, alloc, real, flags in root_items:
        entries += index_entry(recno, name, alloc, real, flags, ts)
    entries += index_entry(0, '', 0, 0, 0, 0, last=True)
    troot = bytearray(32)
    struct.pack_into('<III', troot, 0, 0x30, 1, 4096)
    struct.pack_into('<I', troot, 12, 1)
    struct.pack_into('<III', troot, 16, 16, 16 + len(entries), 16 + len(entries))
    struct.pack_into('<I', troot, 28, 0)
    iroot = bytes(troot) + entries
    si = bytearray(48)
    struct.pack_into('<QQQQ', si, 0, ts, ts, ts, ts)
    struct.pack_into('<I', si, 32, 0x10)
    attrs = [
        attr_res(0x10, bytes(si), 1),
        attr_res(0x30, filename_val(5, '.', 0, 0, 0x10000000, ts), 2),
        attr_res(0x90, iroot, 3),
    ]
    off = mft_lcn * CLUSTER + 5 * 1024
    img[off:off + 1024] = mft_record(attrs, is_dir=True)
    rec0 = mft_record([attr_nonres(0x80, 0,
                                   bytes([0x11, mft_clusters, mft_lcn, 0]),
                                   mft_clusters * CLUSTER,
                                   mft_clusters * CLUSTER, mft_clusters * CLUSTER)])
    off = mft_lcn * CLUSTER
    img[off:off + 1024] = rec0

    if corrupt:
        # 1) Racine : taille de l'entree du fichier long (4096 au lieu de
        #    4431) et date mtime mise a zero ; wc-fsck repare depuis $DATA.
        needle = struct.pack('<Q', len(nonresident_content()))
        start = mft_lcn * CLUSTER + 5 * 1024
        idx = img.find(needle, start, start + 1024)
        if idx > 0:
            struct.pack_into('<Q', img, idx, 4096)
            struct.pack_into('<Q', img, idx - 48 + 16, 0)
        # 2) $INDEX_ALLOCATION : taille de l'entree du fichier 39 dans le
        #    second bloc INDX (1024 au lieu de 19).
        blk_abs = (idx_lcn + 1) * CLUSTER
        name_u16 = 'fichier-39.txt'.encode('utf-16-le')
        p = img.find(name_u16, blk_abs, blk_abs + CLUSTER)
        if p > 0:
            struct.pack_into('<Q', img, p - 18, 1024)

    boot = bytearray(512)
    boot[0:3] = b'\xEB\x52\x90'
    boot[3:11] = b'NTFS    '
    struct.pack_into('<H', boot, 11, bps)
    boot[13] = spc
    boot[21] = 0xF8
    struct.pack_into('<HH', boot, 24, 63, 255)
    struct.pack_into('<Q', boot, 40, clusters * spc)
    struct.pack_into('<Q', boot, 48, mft_lcn)
    struct.pack_into('<Q', boot, 56, 8)
    struct.pack_into('<b', boot, 64, -10)
    struct.pack_into('<b', boot, 68, 1)
    struct.pack_into('<Q', boot, 72, 0x1122334455667788)
    boot[510:512] = b'\x55\xAA'
    img[0:512] = boot
    img[-512:] = boot
    open(path, 'wb').write(img)
    return files, many


if __name__ == '__main__':
    fs, many = make(sys.argv[1], corrupt=(len(sys.argv) > 2 and sys.argv[2] == 'corrupt'))
    print('ntfs image', sys.argv[1], 'files',
          [(r, n, len(d), res) for r, n, d, res in fs],
          'many', len(many))
