#!/usr/bin/env python3
"""Fabrique une petite image NTFS valide (boot NTFS, MFT, $DATA resident et
non resident, $FILE_NAME longs UTF-16, $INDEX_ROOT) pour les tests WindClone.
SPDX-License-Identifier: MIT
"""
import struct
import sys


def attr_res(t, val, aid, flags=0):
    vo = 24
    ln = (vo + len(val) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<IIBBHHH', b, 0, t, ln, 0, 0, 0, flags, aid)
    struct.pack_into('<IHH', b, 16, len(val), vo, 0)
    b[vo:vo + len(val)] = val
    return bytes(b)


def attr_nonres(t, aid, runs, alloc, real, init=0):
    ro = 64
    ln = (ro + len(runs) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<IIBBHHH', b, 0, t, ln, 1, 0, 0, 0, aid)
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


def index_entry(recno, name, alloc, real, flags, ts, last=False):
    if last:
        return struct.pack('<QHHH', 0, 16, 0, 2)
    key = filename_val(recno, name, alloc, real, flags, ts)
    ln = (16 + len(key) + 7) & ~7
    b = bytearray(ln)
    struct.pack_into('<QHHH', b, 0, recno | (1 << 48), ln, len(key), 0)
    b[16:16 + len(key)] = key
    return bytes(b)


def nonresident_content():
    return b'NTFS-DEBUT-LONG\n' + b'ABCDEFGHIJ' * 440 + b'\nNTFS-FIN-LONG\n'


def make(path, corrupt=False):
    bps, spc = 512, 8
    cluster = bps * spc
    clusters = 512
    img = bytearray(clusters * cluster)
    mft_lcn = 4
    ts = (int((2027 - 1970) * 365.25 * 86400) + 11644473600) * 10000000
    files = [
        (16, 'bonjour.txt', b'Bonjour NTFS depuis WindClone\n', True),
        (17, 'Rapport long NTFS.txt', nonresident_content(), False),
    ]
    rec0 = mft_record([attr_nonres(0x80, 0, bytes([0x11, 8, mft_lcn]),
                                   8 * cluster, 8 * cluster, 8 * cluster)])
    file_lcn = 20
    for recno, name, data, resident in files:
        if not resident:
            ncl = (len(data) + cluster - 1) // cluster
            img[file_lcn * cluster:file_lcn * cluster + len(data)] = data
            run = bytes([0x11, ncl, file_lcn])
            data_attr = attr_nonres(0x80, 3, run, ncl * cluster, len(data), len(data))
            file_lcn += ncl
        else:
            data_attr = attr_res(0x80, data, 3)
        si = bytearray(48)
        struct.pack_into('<QQQQ', si, 0, ts, ts, ts, ts)
        struct.pack_into('<I', si, 32, 0x20)
        alloc = cluster if resident else ((len(data) + cluster - 1) // cluster) * cluster
        attrs = [
            attr_res(0x10, bytes(si), 1),
            attr_res(0x30, filename_val(5, name, alloc, len(data), 0x20, ts), 2),
            data_attr,
        ]
        off = mft_lcn * cluster + recno * 1024
        img[off:off + 1024] = mft_record(attrs)
    entries = b''
    for recno, name, data, resident in files:
        alloc = cluster if resident else ((len(data) + cluster - 1) // cluster) * cluster
        entries += index_entry(recno, name, alloc, len(data), 0x20, ts)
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
    off = mft_lcn * cluster + 5 * 1024
    img[off:off + 1024] = mft_record(attrs, is_dir=True)
    off = mft_lcn * cluster
    img[off:off + 1024] = rec0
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
    if corrupt:
        # Taille dans l'entree de repertoire du gros fichier : 4096 au lieu
        # de 4431 octets ; wc-fsck la repare depuis l'attribut $DATA.
        needle = struct.pack('<Q', len(nonresident_content()))
        idx = img.find(needle, mft_lcn * cluster + 5 * 1024)
        if idx > 0:
            struct.pack_into('<Q', img, idx, 4096)
            # Date mtime de l'entree mise a zero (invalide) : reparable.
            struct.pack_into('<Q', img, idx - 48 + 16, 0)
    img[0:512] = boot
    img[-512:] = boot
    open(path, 'wb').write(img)
    return files


if __name__ == '__main__':
    fs = make(sys.argv[1], corrupt=(len(sys.argv) > 2 and sys.argv[2] == 'corrupt'))
    print('ntfs image', sys.argv[1], 'files',
          [(r, n, len(d), res) for r, n, d, res in fs])
