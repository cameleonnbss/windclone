/* WindClone — coeur ext2 portable (lecture + ecriture reelles sur disque).
 *
 * Blocs 1K..4K, groupes de blocs, inodes, pointeurs directs/simple/double
 * indirect, repertoires ext2_dir_entry_2, liens symboliques rapides et lents.
 * Aucune allocation dynamique : tous les tampons sont statiques et les
 * metadonnees sont relues/ecrites sur le disque a chaque operation.
 *
 * SPDX-License-Identifier: MIT
 */
#include "ext2.h"

static void xmemset(void *d, int c, size_t n)
{
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)c;
}
static void xmemcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = (uint8_t *)d;
    const uint8_t *b = (const uint8_t *)s;
    while (n--) *a++ = *b++;
}
static int xstrcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}
static int xmemcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = (const uint8_t *)a;
    const uint8_t *q = (const uint8_t *)b;
    while (n--) { if (*p != *q) return (int)*p - (int)*q; p++; q++; }
    return 0;
}
static size_t xstrlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
static uint16_t ld16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void st16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void st32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Tampons uniques : une operation ext2 n'est jamais reentrante (le VFS
 * serialise l'acces, le test hote est mono-thread). */
static uint8_t g_bm[EXT2_BLOCK_MAX];
static uint8_t g_dir[EXT2_BLOCK_MAX];
static uint8_t g_ind[EXT2_BLOCK_MAX];
static uint8_t g_l1[EXT2_BLOCK_MAX];
static uint8_t g_l2[EXT2_BLOCK_MAX];
static uint8_t g_data[EXT2_BLOCK_MAX];
static uint8_t g_zero[EXT2_BLOCK_MAX];

/* --- acces disque ------------------------------------------------------- */
static int dev_read(struct ext2_fs *fs, uint64_t off, uint32_t len, void *buf)
{
    if (fs->dev.read == NULL) return EXT2_EIO;
    return fs->dev.read(fs->dev.ctx, off, len, buf) == 0 ? 0 : EXT2_EIO;
}
static int dev_write(struct ext2_fs *fs, uint64_t off, uint32_t len, const void *buf)
{
    if (fs->dev.write == NULL) return EXT2_EIO;
    return fs->dev.write(fs->dev.ctx, off, len, buf) == 0 ? 0 : EXT2_EIO;
}
static uint32_t fs_now(struct ext2_fs *fs)
{
    return fs->dev.now != NULL ? fs->dev.now(fs->dev.ctx) : 0;
}

static int blk_read(struct ext2_fs *fs, uint32_t blk, void *buf)
{
    if (blk >= fs->blocks_count) return EXT2_EIO;
    return dev_read(fs, (uint64_t)blk * fs->block_size, fs->block_size, buf);
}
static int blk_write(struct ext2_fs *fs, uint32_t blk, const void *buf)
{
    if (blk >= fs->blocks_count) return EXT2_EIO;
    return dev_write(fs, (uint64_t)blk * fs->block_size, fs->block_size, buf);
}
static int blk_zero(struct ext2_fs *fs, uint32_t blk)
{
    xmemset(g_zero, 0, fs->block_size);
    return blk_write(fs, blk, g_zero);
}

/* --- superbloc ---------------------------------------------------------- */
static void sb_flush_counts(struct ext2_fs *fs)
{
    st32(fs->sb + 12, fs->free_blocks_count);
    st32(fs->sb + 16, fs->free_inodes_count);
}
static int sb_write(struct ext2_fs *fs)
{
    sb_flush_counts(fs);
    return dev_write(fs, 1024, 1024, fs->sb);
}

/* --- descripteurs de groupe -------------------------------------------- */
static uint64_t gd_offset(struct ext2_fs *fs, uint32_t g)
{
    uint64_t desc_table = (uint64_t)(fs->first_data_block + 1) * fs->block_size;
    return desc_table + (uint64_t)g * fs->desc_size;
}
static int gd_get(struct ext2_fs *fs, uint32_t g, uint8_t gd[32])
{
    if (g >= fs->groups) return EXT2_EINVAL;
    return dev_read(fs, gd_offset(fs, g), 32, gd);
}
static int gd_put(struct ext2_fs *fs, uint32_t g, const uint8_t gd[32])
{
    if (g >= fs->groups) return EXT2_EINVAL;
    return dev_write(fs, gd_offset(fs, g), 32, gd);
}
static uint32_t group_of_block(struct ext2_fs *fs, uint32_t blk)
{
    return (blk - fs->first_data_block) / fs->blocks_per_group;
}
static uint32_t group_start(struct ext2_fs *fs, uint32_t g)
{
    return fs->first_data_block + g * fs->blocks_per_group;
}

/* --- blocs libres ------------------------------------------------------- */
static int alloc_block(struct ext2_fs *fs, uint32_t *out)
{
    for (uint32_t g = 0; g < fs->groups; g++) {
        uint8_t gd[32];
        int r = gd_get(fs, g, gd);
        if (r < 0) return r;
        if (ld16(gd + 12) == 0) continue;
        uint32_t bm = ld32(gd + 0);
        uint32_t start = group_start(fs, g);
        r = blk_read(fs, bm, g_bm);
        if (r < 0) return r;
        uint32_t lim = fs->blocks_per_group;
        if (start + lim > fs->blocks_count)
            lim = fs->blocks_count - start;
        for (uint32_t i = 0; i < lim; i++) {
            if (g_bm[i >> 3] & (1u << (i & 7))) continue;
            uint32_t blk = start + i;
            if (blk == 0) continue;
            g_bm[i >> 3] |= (uint8_t)(1u << (i & 7));
            r = blk_write(fs, bm, g_bm);
            if (r < 0) return r;
            uint16_t fb = ld16(gd + 12);
            st16(gd + 12, (uint16_t)(fb - 1));
            r = gd_put(fs, g, gd);
            if (r < 0) return r;
            fs->free_blocks_count--;
            fs->dirty = 1;
            r = sb_write(fs);
            if (r < 0) return r;
            r = blk_zero(fs, blk);
            if (r < 0) return r;
            *out = blk;
            return 0;
        }
    }
    return EXT2_ENOSPC;
}
static int free_block(struct ext2_fs *fs, uint32_t blk)
{
    if (blk < fs->first_data_block || blk >= fs->blocks_count)
        return EXT2_EINVAL;
    uint32_t g = group_of_block(fs, blk);
    uint32_t idx = blk - group_start(fs, g);
    uint8_t gd[32];
    int r = gd_get(fs, g, gd);
    if (r < 0) return r;
    uint32_t bm = ld32(gd + 0);
    r = blk_read(fs, bm, g_bm);
    if (r < 0) return r;
    g_bm[idx >> 3] &= (uint8_t)~(1u << (idx & 7));
    r = blk_write(fs, bm, g_bm);
    if (r < 0) return r;
    st16(gd + 12, (uint16_t)(ld16(gd + 12) + 1));
    r = gd_put(fs, g, gd);
    if (r < 0) return r;
    fs->free_blocks_count++;
    fs->dirty = 1;
    return sb_write(fs);
}

/* --- allocation d'inodes ------------------------------------------------ */
static int alloc_inode(struct ext2_fs *fs, uint32_t mode, uint32_t uid,
                       uint32_t gid, uint32_t *ino_out)
{
    for (uint32_t g = 0; g < fs->groups; g++) {
        uint8_t gd[32];
        int r = gd_get(fs, g, gd);
        if (r < 0) return r;
        if (ld16(gd + 14) == 0) continue;
        uint32_t bm = ld32(gd + 4);
        r = blk_read(fs, bm, g_bm);
        if (r < 0) return r;
        for (uint32_t i = 0; i < fs->inodes_per_group; i++) {
            uint32_t ino = g * fs->inodes_per_group + i + 1;
            if (ino < fs->first_ino || ino > fs->inodes_count) continue;
            if (g_bm[i >> 3] & (1u << (i & 7))) continue;
            g_bm[i >> 3] |= (uint8_t)(1u << (i & 7));
            r = blk_write(fs, bm, g_bm);
            if (r < 0) return r;
            st16(gd + 14, (uint16_t)(ld16(gd + 14) - 1));
            if ((mode & EXT2_S_IFMT) == EXT2_S_IFDIR)
                st16(gd + 16, (uint16_t)(ld16(gd + 16) + 1));
            r = gd_put(fs, g, gd);
            if (r < 0) return r;
            fs->free_inodes_count--;
            fs->dirty = 1;
            r = sb_write(fs);
            if (r < 0) return r;
            uint8_t raw[128];
            xmemset(raw, 0, sizeof raw);
            st16(raw + 0, (uint16_t)mode);
            st32(raw + 4, 0);
            uint32_t now = fs_now(fs);
            st32(raw + 8, now);
            st32(raw + 12, now);
            st32(raw + 16, now);
            st16(raw + 24, (uint16_t)gid);
            st16(raw + 2, (uint16_t)uid);
            st16(raw + 26, (uint16_t)((mode & EXT2_S_IFMT) == EXT2_S_IFDIR ? 2 : 1));
            uint32_t itbl = ld32(gd + 8);
            uint64_t off = (uint64_t)itbl * fs->block_size +
                           (uint64_t)i * fs->inode_size;
            r = dev_write(fs, off, 128, raw);
            if (r < 0) return r;
            *ino_out = ino;
            return 0;
        }
    }
    return EXT2_ENOSPC;
}
static int inode_is_dir(struct ext2_fs *fs, uint32_t ino);
static int free_inode(struct ext2_fs *fs, uint32_t ino)
{
    if (ino < fs->first_ino || ino > fs->inodes_count)
        return EXT2_EINVAL;
    uint32_t g = (ino - 1) / fs->inodes_per_group;
    uint32_t i = (ino - 1) % fs->inodes_per_group;
    uint8_t gd[32];
    int r = gd_get(fs, g, gd);
    if (r < 0) return r;
    uint32_t bm = ld32(gd + 4);
    r = blk_read(fs, bm, g_bm);
    if (r < 0) return r;
    g_bm[i >> 3] &= (uint8_t)~(1u << (i & 7));
    r = blk_write(fs, bm, g_bm);
    if (r < 0) return r;
    st16(gd + 14, (uint16_t)(ld16(gd + 14) + 1));
    int was_dir = inode_is_dir(fs, ino);
    if (was_dir)
        st16(gd + 16, (uint16_t)(ld16(gd + 16) - 1));
    r = gd_put(fs, g, gd);
    if (r < 0) return r;
    fs->free_inodes_count++;
    fs->dirty = 1;
    return sb_write(fs);
}

/* --- inodes ------------------------------------------------------------- */
static int inode_read_raw(struct ext2_fs *fs, uint32_t ino, uint8_t raw[128])
{
    if (ino < 1 || ino > fs->inodes_count) return EXT2_EINVAL;
    uint32_t g = (ino - 1) / fs->inodes_per_group;
    uint32_t idx = (ino - 1) % fs->inodes_per_group;
    uint8_t gd[32];
    int r = gd_get(fs, g, gd);
    if (r < 0) return r;
    uint32_t itbl = ld32(gd + 8);
    uint64_t off = (uint64_t)itbl * fs->block_size +
                   (uint64_t)idx * fs->inode_size;
    r = dev_read(fs, off, 128, raw);
    if (r < 0) return r;
    return 0;
}
static int inode_write_raw(struct ext2_fs *fs, uint32_t ino, const uint8_t raw[128])
{
    if (ino < 1 || ino > fs->inodes_count) return EXT2_EINVAL;
    uint32_t g = (ino - 1) / fs->inodes_per_group;
    uint32_t idx = (ino - 1) % fs->inodes_per_group;
    uint8_t gd[32];
    int r = gd_get(fs, g, gd);
    if (r < 0) return r;
    uint32_t itbl = ld32(gd + 8);
    uint64_t off = (uint64_t)itbl * fs->block_size +
                   (uint64_t)idx * fs->inode_size;
    fs->dirty = 1;
    return dev_write(fs, off, 128, raw);
}
static uint32_t raw_mode(const uint8_t raw[128]) { return ld16(raw + 0); }
static int inode_is_dir(struct ext2_fs *fs, uint32_t ino)
{
    uint8_t raw[128];
    if (inode_read_raw(fs, ino, raw) < 0) return 0;
    return (raw_mode(raw) & EXT2_S_IFMT) == EXT2_S_IFDIR;
}
static uint64_t raw_size(const uint8_t raw[128])
{
    uint64_t sz = ld32(raw + 4);
    if ((raw_mode(raw) & EXT2_S_IFMT) == EXT2_S_IFREG)
        sz |= ((uint64_t)ld32(raw + 108) << 32);
    return sz;
}
static void raw_set_size(uint8_t raw[128], uint64_t sz)
{
    st32(raw + 4, (uint32_t)(sz & 0xFFFFFFFFu));
    if ((raw_mode(raw) & EXT2_S_IFMT) == EXT2_S_IFREG)
        st32(raw + 108, (uint32_t)(sz >> 32));
}
static void raw_touch(uint8_t raw[128], uint32_t now)
{
    st32(raw + 12, now);   /* ctime */
    st32(raw + 16, now);   /* mtime */
}

/* Ext4 : arbre d'extents (i_flags & EXT4_EXTENTS_FL). Les noeuds internes
 * pointent vers des blocs d'index, les feuilles portent une plage continue
 * [ee_block, ee_block + ee_len[. Le bit 0x8000 de ee_len marque un extent
 * non ecrit (lu comme des zeros). */
static int raw_get_extent_block(struct ext2_fs *fs, const uint8_t raw[128],
                                uint32_t idx, uint32_t *out)
{
    uint8_t node[4096];
    const uint8_t *p = raw + 40;
    int r;
    for (int depth_guard = 0; depth_guard < 8; depth_guard++) {
        if (ld16(p + 0) != 0xF30A) return EXT2_EIO;
        uint16_t entries = ld16(p + 2);
        uint16_t depth = ld16(p + 6);
        if (entries > 340) return EXT2_EIO;
        if (depth == 0) {
            for (uint16_t i = 0; i < entries; i++) {
                const uint8_t *e = p + 12 + (uint32_t)i * 12;
                uint32_t ee_block = ld32(e + 0);
                uint16_t ee_len = ld16(e + 4);
                uint32_t start = ((uint32_t)ld16(e + 6) << 16) | ld32(e + 8);
                uint32_t len = ee_len & 0x7FFFu;
                if (len == 0) continue;
                if (idx >= ee_block && idx < ee_block + len) {
                    if (ee_len & 0x8000u) { *out = 0; return 0; }
                    *out = start + (idx - ee_block);
                    return 0;
                }
            }
            *out = 0;
            return 0;
        }
        uint32_t child = 0;
        for (uint16_t i = 0; i < entries; i++) {
            const uint8_t *e = p + 12 + (uint32_t)i * 12;
            if (ld32(e + 0) <= idx)
                child = ((uint32_t)ld16(e + 8) << 16) | ld32(e + 4);
            else
                break;
        }
        if (child == 0) { *out = 0; return 0; }
        r = blk_read(fs, child, node);
        if (r < 0) return r;
        p = node;
    }
    return EXT2_EIO;
}

/* Pointeur de bloc existant (lecture seule). */
static int raw_get_block(struct ext2_fs *fs, const uint8_t raw[128],
                         uint32_t idx, uint32_t *out)
{
    uint32_t ppb = fs->block_size / 4;
    *out = 0;
    if ((ld32(raw + 32) & 0x80000u) && (fs->feature_incompat & 0x40u))
        return raw_get_extent_block(fs, raw, idx, out);
    if (idx < 12) {
        *out = ld32(raw + 40 + idx * 4);
        return 0;
    }
    idx -= 12;
    if (idx < ppb) {
        uint32_t ind = ld32(raw + 40 + 12 * 4);
        if (ind == 0) return 0;
        int r = blk_read(fs, ind, g_ind);
        if (r < 0) return r;
        *out = ld32(g_ind + idx * 4);
        return 0;
    }
    idx -= ppb;
    if (idx < ppb * ppb) {
        uint32_t l1 = ld32(raw + 40 + 13 * 4);
        if (l1 == 0) return 0;
        int r = blk_read(fs, l1, g_l1);
        if (r < 0) return r;
        uint32_t l2 = ld32(g_l1 + (idx / ppb) * 4);
        if (l2 == 0) return 0;
        r = blk_read(fs, l2, g_l2);
        if (r < 0) return r;
        *out = ld32(g_l2 + (idx % ppb) * 4);
        return 0;
    }
    return EXT2_EFBIG;
}

/* Pointeur de bloc, avec allocation des blocs de donnees et d'index si
 * wanted. Met a jour i_blocks (secteurs de 512 octets) et les blocs
 * indirects sur disque ; l'appelant reecrit l'inode brut. */
static int raw_ensure_block(struct ext2_fs *fs, uint8_t raw[128],
                            uint32_t idx, uint32_t *out)
{
    uint32_t ppb = fs->block_size / 4;
    uint32_t meta_secs = fs->block_size / 512;
    int r;
    *out = 0;
    if (idx < 12) {
        uint32_t b = ld32(raw + 40 + idx * 4);
        if (b == 0) {
            r = alloc_block(fs, &b);
            if (r < 0) return r;
            st32(raw + 40 + idx * 4, b);
            st32(raw + 28, ld32(raw + 28) + meta_secs);
        }
        *out = b;
        return 0;
    }
    idx -= 12;
    if (idx < ppb) {
        uint32_t ind = ld32(raw + 40 + 12 * 4);
        if (ind == 0) {
            r = alloc_block(fs, &ind);
            if (r < 0) return r;
            st32(raw + 40 + 12 * 4, ind);
            st32(raw + 28, ld32(raw + 28) + meta_secs);
            r = blk_zero(fs, ind);
            if (r < 0) return r;
        }
        r = blk_read(fs, ind, g_ind);
        if (r < 0) return r;
        uint32_t b = ld32(g_ind + idx * 4);
        if (b == 0) {
            r = alloc_block(fs, &b);
            if (r < 0) return r;
            st32(g_ind + idx * 4, b);
            r = blk_write(fs, ind, g_ind);
            if (r < 0) return r;
            st32(raw + 28, ld32(raw + 28) + meta_secs);
        }
        *out = b;
        return 0;
    }
    idx -= ppb;
    if (idx >= ppb * ppb) return EXT2_EFBIG;
    uint32_t l1 = ld32(raw + 40 + 13 * 4);
    if (l1 == 0) {
        r = alloc_block(fs, &l1);
        if (r < 0) return r;
        st32(raw + 40 + 13 * 4, l1);
        st32(raw + 28, ld32(raw + 28) + meta_secs);
        r = blk_zero(fs, l1);
        if (r < 0) return r;
    }
    r = blk_read(fs, l1, g_l1);
    if (r < 0) return r;
    uint32_t li = idx / ppb;
    uint32_t l2 = ld32(g_l1 + li * 4);
    int l1_dirty = 0;
    if (l2 == 0) {
        r = alloc_block(fs, &l2);
        if (r < 0) return r;
        st32(g_l1 + li * 4, l2);
        r = blk_write(fs, l1, g_l1);
        if (r < 0) return r;
        st32(raw + 28, ld32(raw + 28) + meta_secs);
        r = blk_zero(fs, l2);
        if (r < 0) return r;
    }
    (void)l1_dirty;
    r = blk_read(fs, l2, g_l2);
    if (r < 0) return r;
    uint32_t oi = idx % ppb;
    uint32_t b = ld32(g_l2 + oi * 4);
    if (b == 0) {
        r = alloc_block(fs, &b);
        if (r < 0) return r;
        st32(g_l2 + oi * 4, b);
        r = blk_write(fs, l2, g_l2);
        if (r < 0) return r;
        st32(raw + 28, ld32(raw + 28) + meta_secs);
    }
    *out = b;
    return 0;
}

/* Libere les blocs dont l'indice est >= keep, index indirects compris. */
static int raw_truncate_blocks(struct ext2_fs *fs, uint8_t raw[128],
                               uint32_t keep)
{
    uint32_t ppb = fs->block_size / 4;
    uint32_t meta_secs = fs->block_size / 512;
    int r;
    for (uint32_t i = 0; i < 12; i++) {
        if (i < keep) continue;
        uint32_t b = ld32(raw + 40 + i * 4);
        if (b != 0) {
            st32(raw + 40 + i * 4, 0);
            st32(raw + 28, ld32(raw + 28) - meta_secs);
            r = free_block(fs, b);
            if (r < 0) return r;
        }
    }
    uint32_t ind = ld32(raw + 40 + 12 * 4);
    if (ind != 0) {
        if (keep <= 12) {
            r = blk_read(fs, ind, g_ind);
            if (r < 0) return r;
            for (uint32_t j = 0; j < ppb; j++) {
                uint32_t b = ld32(g_ind + j * 4);
                if (b != 0) {
                    st32(g_ind + j * 4, 0);
                    st32(raw + 28, ld32(raw + 28) - meta_secs);
                    r = free_block(fs, b);
                    if (r < 0) return r;
                }
            }
            st32(raw + 40 + 12 * 4, 0);
            st32(raw + 28, ld32(raw + 28) - meta_secs);
            r = free_block(fs, ind);
            if (r < 0) return r;
        } else if (keep < 12 + ppb) {
            r = blk_read(fs, ind, g_ind);
            if (r < 0) return r;
            int dirty = 0;
            for (uint32_t j = 0; j < ppb; j++) {
                if (12 + j < keep) continue;
                uint32_t b = ld32(g_ind + j * 4);
                if (b != 0) {
                    st32(g_ind + j * 4, 0);
                    st32(raw + 28, ld32(raw + 28) - meta_secs);
                    r = free_block(fs, b);
                    if (r < 0) return r;
                    dirty = 1;
                }
            }
            if (dirty) {
                r = blk_write(fs, ind, g_ind);
                if (r < 0) return r;
            }
        }
    }
    uint32_t l1 = ld32(raw + 40 + 13 * 4);
    if (l1 != 0) {
        uint32_t base = 12 + ppb;
        if (keep <= base) {
            r = blk_read(fs, l1, g_l1);
            if (r < 0) return r;
            for (uint32_t j = 0; j < ppb; j++) {
                uint32_t l2 = ld32(g_l1 + j * 4);
                if (l2 == 0) continue;
                r = blk_read(fs, l2, g_l2);
                if (r < 0) return r;
                for (uint32_t k = 0; k < ppb; k++) {
                    uint32_t b = ld32(g_l2 + k * 4);
                    if (b != 0) {
                        st32(g_l2 + k * 4, 0);
                        st32(raw + 28, ld32(raw + 28) - meta_secs);
                        r = free_block(fs, b);
                        if (r < 0) return r;
                    }
                }
                st32(g_l1 + j * 4, 0);
                st32(raw + 28, ld32(raw + 28) - meta_secs);
                r = free_block(fs, l2);
                if (r < 0) return r;
            }
            st32(raw + 40 + 13 * 4, 0);
            st32(raw + 28, ld32(raw + 28) - meta_secs);
            r = free_block(fs, l1);
            if (r < 0) return r;
        } else {
            r = blk_read(fs, l1, g_l1);
            if (r < 0) return r;
            int l1_dirty = 0;
            for (uint32_t j = 0; j < ppb; j++) {
                uint32_t gstart = base + j * ppb;
                if (gstart + ppb <= keep) continue;
                uint32_t l2 = ld32(g_l1 + j * 4);
                if (l2 == 0) continue;
                r = blk_read(fs, l2, g_l2);
                if (r < 0) return r;
                if (gstart >= keep) {
                    for (uint32_t k = 0; k < ppb; k++) {
                        uint32_t b = ld32(g_l2 + k * 4);
                        if (b != 0) {
                            st32(g_l2 + k * 4, 0);
                            st32(raw + 28, ld32(raw + 28) - meta_secs);
                            r = free_block(fs, b);
                            if (r < 0) return r;
                        }
                    }
                    st32(g_l1 + j * 4, 0);
                    st32(raw + 28, ld32(raw + 28) - meta_secs);
                    r = free_block(fs, l2);
                    if (r < 0) return r;
                    l1_dirty = 1;
                } else {
                    int l2_dirty = 0;
                    for (uint32_t k = 0; k < ppb; k++) {
                        if (gstart + k < keep) continue;
                        uint32_t b = ld32(g_l2 + k * 4);
                        if (b != 0) {
                            st32(g_l2 + k * 4, 0);
                            st32(raw + 28, ld32(raw + 28) - meta_secs);
                            r = free_block(fs, b);
                            if (r < 0) return r;
                            l2_dirty = 1;
                        }
                    }
                    if (l2_dirty) {
                        r = blk_write(fs, l2, g_l2);
                        if (r < 0) return r;
                    }
                }
            }
            if (l1_dirty) {
                r = blk_write(fs, l1, g_l1);
                if (r < 0) return r;
            }
        }
    }
    return 0;
}

/* --- entrees de repertoire --------------------------------------------- */
static uint16_t drec_len(uint32_t nlen)
{
    return (uint16_t)((8 + nlen + 3) & ~3u);
}
static int dir_find(struct ext2_fs *fs, uint32_t dir_ino, const char *name,
                    uint32_t *child, uint8_t *ftype)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFDIR) return EXT2_ENOTDIR;
    uint64_t size = raw_size(raw);
    uint32_t nblocks = (uint32_t)((size + fs->block_size - 1) / fs->block_size);
    size_t nlen = xstrlen(name);
    for (uint32_t bi = 0; bi < nblocks; bi++) {
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) continue;
        r = blk_read(fs, phys, g_dir);
        if (r < 0) return r;
        uint32_t off = 0;
        while (off + 8 <= fs->block_size) {
            uint32_t ino = ld32(g_dir + off);
            uint16_t rec = ld16(g_dir + off + 4);
            uint8_t nl = g_dir[off + 6];
            if (rec < 8 || off + rec > fs->block_size) break;
            if (ino != 0 && nl == nlen &&
                xmemcmp(g_dir + off + 8, name, nlen) == 0) {
                if (child) *child = ino;
                if (ftype) *ftype = g_dir[off + 7];
                return 0;
            }
            off += rec;
        }
    }
    return EXT2_ENOENT;
}

static int dir_add(struct ext2_fs *fs, uint32_t dir_ino, const char *name,
                   uint32_t child, uint8_t ftype)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFDIR) return EXT2_ENOTDIR;
    size_t nlen = xstrlen(name);
    if (nlen == 0 || nlen > 255) return EXT2_ENAMETOOLONG;
    uint16_t need = drec_len((uint32_t)nlen);
    uint64_t size = raw_size(raw);
    uint32_t nblocks = (uint32_t)((size + fs->block_size - 1) / fs->block_size);
    for (uint32_t bi = 0; bi < nblocks; bi++) {
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) continue;
        r = blk_read(fs, phys, g_dir);
        if (r < 0) return r;
        uint32_t off = 0, prev = 0;
        int have_prev = 0;
        while (off + 8 <= fs->block_size) {
            uint32_t ino = ld32(g_dir + off);
            uint16_t rec = ld16(g_dir + off + 4);
            uint8_t nl = g_dir[off + 6];
            if (rec < 8 || off + rec > fs->block_size) break;
            if (ino == 0 && rec >= need) {
                uint16_t used = rec;
                if (rec - need >= 8) {
                    used = need;
                    st32(g_dir + off + used, 0);
                    st16(g_dir + off + used + 4, (uint16_t)(rec - need));
                    g_dir[off + used + 6] = 0;
                    g_dir[off + used + 7] = 0;
                }
                st32(g_dir + off, child);
                st16(g_dir + off + 4, used);
                g_dir[off + 6] = (uint8_t)nlen;
                g_dir[off + 7] = ftype;
                xmemcpy(g_dir + off + 8, name, nlen);
                return blk_write(fs, phys, g_dir);
            }
            if (ino != 0) {
                uint16_t actual = drec_len(nl);
                if (rec > actual && rec - actual >= need) {
                    st16(g_dir + off + 4, actual);
                    uint32_t ne = off + actual;
                    uint16_t rest = (uint16_t)(rec - actual);
                    uint16_t used = rest;
                    if (rest - need >= 8) {
                        used = need;
                        st32(g_dir + ne + used, 0);
                        st16(g_dir + ne + used + 4, (uint16_t)(rest - need));
                        g_dir[ne + used + 6] = 0;
                        g_dir[ne + used + 7] = 0;
                    }
                    st32(g_dir + ne, child);
                    st16(g_dir + ne + 4, used);
                    g_dir[ne + 6] = (uint8_t)nlen;
                    g_dir[ne + 7] = ftype;
                    xmemcpy(g_dir + ne + 8, name, nlen);
                    return blk_write(fs, phys, g_dir);
                }
            }
            prev = off;
            have_prev = 1;
            (void)prev; (void)have_prev;
            off += rec;
        }
    }
    /* Pas de place : ajouter un bloc au repertoire. */
    uint32_t nb = nblocks;
    uint32_t phys;
    r = raw_ensure_block(fs, raw, nb, &phys);
    if (r < 0) {
        inode_write_raw(fs, dir_ino, raw);
        return r;
    }
    raw_set_size(raw, ((uint64_t)nb + 1) * fs->block_size);
    raw_touch(raw, fs_now(fs));
    r = inode_write_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    xmemset(g_dir, 0, fs->block_size);
    st32(g_dir, child);
    st16(g_dir + 4, (uint16_t)fs->block_size);
    g_dir[6] = (uint8_t)nlen;
    g_dir[7] = ftype;
    xmemcpy(g_dir + 8, name, nlen);
    return blk_write(fs, phys, g_dir);
}

static int dir_remove(struct ext2_fs *fs, uint32_t dir_ino, const char *name,
                      uint32_t *child, uint8_t *ftype)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFDIR) return EXT2_ENOTDIR;
    uint64_t size = raw_size(raw);
    uint32_t nblocks = (uint32_t)((size + fs->block_size - 1) / fs->block_size);
    size_t nlen = xstrlen(name);
    for (uint32_t bi = 0; bi < nblocks; bi++) {
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) continue;
        r = blk_read(fs, phys, g_dir);
        if (r < 0) return r;
        uint32_t off = 0, prev = 0;
        int have_prev = 0;
        while (off + 8 <= fs->block_size) {
            uint32_t ino = ld32(g_dir + off);
            uint16_t rec = ld16(g_dir + off + 4);
            uint8_t nl = g_dir[off + 6];
            if (rec < 8 || off + rec > fs->block_size) break;
            if (ino != 0 && nl == nlen &&
                xmemcmp(g_dir + off + 8, name, nlen) == 0) {
                if (child) *child = ino;
                if (ftype) *ftype = g_dir[off + 7];
                if (have_prev) {
                    uint16_t pr = ld16(g_dir + prev + 4);
                    st16(g_dir + prev + 4, (uint16_t)(pr + rec));
                } else {
                    st32(g_dir + off, 0);
                    g_dir[off + 6] = 0;
                    g_dir[off + 7] = 0;
                }
                return blk_write(fs, phys, g_dir);
            }
            if (ino != 0) { prev = off; have_prev = 1; }
            off += rec;
        }
    }
    return EXT2_ENOENT;
}

static int dir_is_empty(struct ext2_fs *fs, uint32_t dir_ino)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    uint64_t size = raw_size(raw);
    uint32_t nblocks = (uint32_t)((size + fs->block_size - 1) / fs->block_size);
    for (uint32_t bi = 0; bi < nblocks; bi++) {
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) continue;
        r = blk_read(fs, phys, g_dir);
        if (r < 0) return r;
        uint32_t off = 0;
        while (off + 8 <= fs->block_size) {
            uint32_t ino = ld32(g_dir + off);
            uint16_t rec = ld16(g_dir + off + 4);
            uint8_t nl = g_dir[off + 6];
            if (rec < 8 || off + rec > fs->block_size) break;
            if (ino != 0) {
                const char *nm = (const char *)(g_dir + off + 8);
                if (!(nl == 1 && nm[0] == '.') &&
                    !(nl == 2 && nm[0] == '.' && nm[1] == '.'))
                    return 0;
            }
            off += rec;
        }
    }
    return 1;
}

/* --- resolution de chemin ---------------------------------------------- */
static int resolve_path(struct ext2_fs *fs, uint32_t start, const char *path,
                        int follow_final, int depth, uint32_t *out);

static int read_symlink_raw(struct ext2_fs *fs, const uint8_t raw[128],
                            char *buf, uint32_t cap)
{
    uint64_t sz = raw_size(raw);
    if (sz > EXT2_PATH_MAX - 1) sz = EXT2_PATH_MAX - 1;
    if (sz == 0) {
        if (cap) buf[0] = '\0';
        return 0;
    }
    if (ld32(raw + 28) == 0 && raw_size(raw) <= 60) {
        uint32_t n = (uint32_t)sz;
        if (n >= cap) n = cap ? cap - 1 : 0;
        xmemcpy(buf, raw + 40, n);
        if (cap) buf[n] = '\0';
        return (int)n;
    }
    uint64_t done = 0;
    while (done < sz) {
        uint32_t bi = (uint32_t)(done / fs->block_size);
        uint32_t io = (uint32_t)(done % fs->block_size);
        uint32_t phys;
        int r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) {
            xmemset(g_data, 0, fs->block_size);
        } else {
            r = blk_read(fs, phys, g_data);
            if (r < 0) return r;
        }
        uint32_t take = fs->block_size - io;
        if (take > sz - done) take = (uint32_t)(sz - done);
        if (done + take > cap - 1) take = cap > 1 ? (uint32_t)(cap - 1 - done) : 0;
        if (take == 0) break;
        xmemcpy(buf + done, g_data + io, take);
        done += take;
    }
    if (cap) buf[done] = '\0';
    return (int)done;
}

static int resolve_path(struct ext2_fs *fs, uint32_t start, const char *path,
                        int follow_final, int depth, uint32_t *out)
{
    if (depth > 8) return EXT2_ELOOP;
    char work[EXT2_PATH_MAX];
    size_t pl = xstrlen(path);
    if (pl >= sizeof work) return EXT2_ENAMETOOLONG;
    xmemcpy(work, path, pl + 1);
    uint32_t cur = start;
    char *p = work;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char comp[EXT2_NAME_MAX];
        size_t cl = 0;
        while (*p && *p != '/') {
            if (cl + 1 >= sizeof comp) return EXT2_ENAMETOOLONG;
            comp[cl++] = *p++;
        }
        comp[cl] = '\0';
        while (*p == '/') p++;
        int last = (*p == '\0');
        if (xstrcmp(comp, ".") == 0) continue;
        if (xstrcmp(comp, "..") == 0) {
            uint32_t up;
            int r = dir_find(fs, cur, "..", &up, NULL);
            if (r < 0) return r;
            cur = up;
            continue;
        }
        if (!inode_is_dir(fs, cur)) return EXT2_ENOTDIR;
        uint32_t child;
        uint8_t ftype = 0;
        int r = dir_find(fs, cur, comp, &child, &ftype);
        if (r < 0) return r;
        uint8_t raw[128];
        r = inode_read_raw(fs, child, raw);
        if (r < 0) return r;
        uint32_t mode = raw_mode(raw);
        if ((mode & EXT2_S_IFMT) == EXT2_S_IFLNK && (follow_final || !last)) {
            char target[EXT2_PATH_MAX];
            int tl = read_symlink_raw(fs, raw, target, sizeof target);
            if (tl < 0) return tl;
            char next[EXT2_PATH_MAX];
            size_t tlen = xstrlen(target);
            size_t rlen = xstrlen(p);
            if (tlen + 1 + rlen >= sizeof next) return EXT2_ENAMETOOLONG;
            xmemcpy(next, target, tlen);
            if (rlen > 0) {
                next[tlen] = '/';
                xmemcpy(next + tlen + 1, p, rlen + 1);
            } else {
                next[tlen] = '\0';
            }
            uint32_t base = (target[0] == '/') ? 2 : cur;
            return resolve_path(fs, base, next, follow_final, depth + 1, out);
        }
        if (last) {
            *out = child;
            return 0;
        }
        if ((mode & EXT2_S_IFMT) != EXT2_S_IFDIR) return EXT2_ENOTDIR;
        cur = child;
    }
    *out = cur;
    return 0;
}

int ext2_lookup(struct ext2_fs *fs, const char *path, int follow_final,
                uint32_t *ino_out)
{
    if (!fs->in_use || path == NULL) return EXT2_EINVAL;
    return resolve_path(fs, 2, path, follow_final, 0, ino_out);
}

/* Decoupe un chemin en parent + dernier composant (sans suivre le dernier). */
static int resolve_parent(struct ext2_fs *fs, const char *path,
                          uint32_t *parent_out, char *base, size_t basecap)
{
    if (path == NULL) return EXT2_EINVAL;
    char tmp[EXT2_PATH_MAX];
    size_t n = xstrlen(path);
    if (n >= sizeof tmp) return EXT2_ENAMETOOLONG;
    xmemcpy(tmp, path, n + 1);
    while (n > 0 && tmp[n - 1] == '/') tmp[--n] = '\0';
    char *slash = NULL;
    for (char *q = tmp; *q; q++)
        if (*q == '/') slash = q;
    const char *basep = tmp;
    uint32_t parent = 2;
    if (slash != NULL) {
        basep = slash + 1;
        if (slash == tmp) {
            parent = 2;
        } else {
            *slash = '\0';
            int r = resolve_path(fs, 2, tmp, 1, 0, &parent);
            if (r < 0) return r;
        }
    }
    size_t bl = xstrlen(basep);
    if (bl == 0) return EXT2_EINVAL;
    if (bl >= basecap) return EXT2_ENAMETOOLONG;
    if (bl > 255) return EXT2_ENAMETOOLONG;
    if (xstrcmp(basep, ".") == 0 || xstrcmp(basep, "..") == 0)
        return EXT2_EINVAL;
    xmemcpy(base, basep, bl + 1);
    if (!inode_is_dir(fs, parent)) return EXT2_ENOTDIR;
    *parent_out = parent;
    return 0;
}

/* --- stat --------------------------------------------------------------- */
int ext2_stat_ino(struct ext2_fs *fs, uint32_t ino, struct ext2_stat *st)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    xmemset(st, 0, sizeof *st);
    st->ino = ino;
    st->mode = ld16(raw + 0);
    st->uid = ld16(raw + 2);
    st->gid = ld16(raw + 24);
    st->size = raw_size(raw);
    st->atime = ld32(raw + 8);
    st->ctime = ld32(raw + 12);
    st->mtime = ld32(raw + 16);
    st->links = ld16(raw + 26);
    st->blocks512 = ld32(raw + 28);
    st->flags = ld32(raw + 32);
    return 0;
}

int ext2_statfs(struct ext2_fs *fs, struct ext2_info *info)
{
    if (!fs->in_use) return EXT2_EINVAL;
    info->block_size = fs->block_size;
    info->blocks_count = fs->blocks_count;
    info->free_blocks = fs->free_blocks_count;
    info->inodes_count = fs->inodes_count;
    info->free_inodes = fs->free_inodes_count;
    info->first_ino = fs->first_ino;
    info->max_name = 255;
    return 0;
}

/* --- lecture / ecriture de donnees ------------------------------------- */
int64_t ext2_read(struct ext2_fs *fs, uint32_t ino, uint64_t off,
                  void *buf, uint64_t len)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    uint64_t size = raw_size(raw);
    if (off >= size) return 0;
    if (len > size - off) len = size - off;
    uint8_t *dst = (uint8_t *)buf;
    uint64_t done = 0;
    while (done < len) {
        uint32_t bi = (uint32_t)((off + done) / fs->block_size);
        uint32_t io = (uint32_t)((off + done) % fs->block_size);
        uint32_t take = fs->block_size - io;
        if (take > len - done) take = (uint32_t)(len - done);
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) {
            xmemset(dst + done, 0, take);
        } else {
            r = blk_read(fs, phys, g_data);
            if (r < 0) return r;
            xmemcpy(dst + done, g_data + io, take);
        }
        done += take;
    }
    return (int64_t)done;
}

int64_t ext2_write(struct ext2_fs *fs, uint32_t ino, uint64_t off,
                   const void *buf, uint64_t len)
{
    if (fs->readonly) return EXT2_EROFS;
    if (len == 0) return 0;
    if (off + len < off) return EXT2_EINVAL;
    uint8_t raw[128], old[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFREG) return EXT2_EINVAL;
    xmemcpy(old, raw, 128);
    uint64_t old_size = raw_size(raw);
    uint32_t old_blocks = (uint32_t)((old_size + fs->block_size - 1) / fs->block_size);
    const uint8_t *src = (const uint8_t *)buf;
    uint64_t done = 0;
    int err = 0;
    while (done < len) {
        uint32_t bi = (uint32_t)((off + done) / fs->block_size);
        uint32_t io = (uint32_t)((off + done) % fs->block_size);
        uint32_t take = fs->block_size - io;
        if (take > len - done) take = (uint32_t)(len - done);
        uint32_t phys;
        r = raw_ensure_block(fs, raw, bi, &phys);
        if (r < 0) { err = r; break; }
        if (io == 0 && take == fs->block_size) {
            r = blk_write(fs, phys, src + done);
            if (r < 0) { err = r; break; }
        } else {
            r = blk_read(fs, phys, g_data);
            if (r < 0) { err = r; break; }
            xmemcpy(g_data + io, src + done, take);
            r = blk_write(fs, phys, g_data);
            if (r < 0) { err = r; break; }
        }
        done += take;
    }
    uint32_t now = fs_now(fs);
    if (done > 0 && off + done > raw_size(raw)) {
        raw_set_size(raw, off + done);
        raw_touch(raw, now);
    }
    if (err != 0) {
        /* Echec d'allocation : annuler les blocs nouveaux et la taille. */
        uint32_t cur_blocks = (uint32_t)((raw_size(raw) + fs->block_size - 1) /
                                         fs->block_size);
        if (cur_blocks > old_blocks) {
            uint8_t restore[128];
            xmemcpy(restore, raw, 128);
            (void)raw_truncate_blocks(fs, restore, old_blocks);
        } else {
            r = inode_write_raw(fs, ino, raw);
            if (r < 0) return r;
        }
        r = inode_write_raw(fs, ino, old);
        if (r < 0) return r;
        if (done == 0) return err;
        return err;
    }
    r = inode_write_raw(fs, ino, raw);
    if (r < 0) return r;
    return (int64_t)done;
}

int ext2_truncate(struct ext2_fs *fs, uint32_t ino, uint64_t len)
{
    if (fs->readonly) return EXT2_EROFS;
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    uint32_t kind = raw_mode(raw) & EXT2_S_IFMT;
    if (kind != EXT2_S_IFREG && kind != EXT2_S_IFLNK) return EXT2_EINVAL;
    uint64_t old = raw_size(raw);
    uint32_t keep = (uint32_t)((len + fs->block_size - 1) / fs->block_size);
    if (len < old) {
        r = raw_truncate_blocks(fs, raw, keep);
        if (r < 0) return r;
    }
    raw_set_size(raw, len);
    raw_touch(raw, fs_now(fs));
    return inode_write_raw(fs, ino, raw);
}

/* --- operations de nom -------------------------------------------------- */
int ext2_create(struct ext2_fs *fs, const char *path, uint32_t mode,
                uint32_t uid, uint32_t gid, uint32_t *ino_out)
{
    if (fs->readonly) return EXT2_EROFS;
    uint32_t parent, existing;
    char base[EXT2_NAME_MAX];
    int r = resolve_parent(fs, path, &parent, base, sizeof base);
    if (r < 0) return r;
    if (dir_find(fs, parent, base, &existing, NULL) == 0) return EXT2_EEXIST;
    uint32_t ino;
    r = alloc_inode(fs, (mode & 07777u) | EXT2_S_IFREG, uid, gid, &ino);
    if (r < 0) return r;
    r = dir_add(fs, parent, base, ino, 1);
    if (r < 0) {
        (void)free_inode(fs, ino);
        return r;
    }
    if (ino_out) *ino_out = ino;
    return 0;
}

int ext2_mkdir(struct ext2_fs *fs, const char *path, uint32_t mode,
               uint32_t uid, uint32_t gid, uint32_t *ino_out)
{
    if (fs->readonly) return EXT2_EROFS;
    uint32_t parent, existing;
    char base[EXT2_NAME_MAX];
    int r = resolve_parent(fs, path, &parent, base, sizeof base);
    if (r < 0) return r;
    if (dir_find(fs, parent, base, &existing, NULL) == 0) return EXT2_EEXIST;
    uint32_t ino;
    r = alloc_inode(fs, (mode & 07777u) | EXT2_S_IFDIR, uid, gid, &ino);
    if (r < 0) return r;
    uint8_t raw[128];
    r = inode_read_raw(fs, ino, raw);
    if (r < 0) { (void)free_inode(fs, ino); return r; }
    uint32_t phys;
    r = raw_ensure_block(fs, raw, 0, &phys);
    if (r < 0) {
        (void)inode_write_raw(fs, ino, raw);
        (void)raw_truncate_blocks(fs, raw, 0);
        (void)inode_write_raw(fs, ino, raw);
        (void)free_inode(fs, ino);
        return r;
    }
    raw_set_size(raw, fs->block_size);
    r = inode_write_raw(fs, ino, raw);
    if (r < 0) return r;
    xmemset(g_dir, 0, fs->block_size);
    st32(g_dir + 0, ino);
    st16(g_dir + 4, 12);
    g_dir[6] = 1;
    g_dir[7] = 2;
    g_dir[8] = '.';
    st32(g_dir + 12, parent);
    st16(g_dir + 16, (uint16_t)(fs->block_size - 12));
    g_dir[18] = 2;
    g_dir[19] = 2;
    g_dir[20] = '.';
    g_dir[21] = '.';
    r = blk_write(fs, phys, g_dir);
    if (r < 0) return r;
    r = dir_add(fs, parent, base, ino, 2);
    if (r < 0) {
        (void)raw_truncate_blocks(fs, raw, 0);
        (void)inode_write_raw(fs, ino, raw);
        (void)free_inode(fs, ino);
        return r;
    }
    uint8_t praw[128];
    r = inode_read_raw(fs, parent, praw);
    if (r < 0) return r;
    st16(praw + 26, (uint16_t)(ld16(praw + 26) + 1));
    raw_touch(praw, fs_now(fs));
    r = inode_write_raw(fs, parent, praw);
    if (r < 0) return r;
    if (ino_out) *ino_out = ino;
    return 0;
}

int ext2_unlink(struct ext2_fs *fs, const char *path, int rmdir)
{
    if (fs->readonly) return EXT2_EROFS;
    uint32_t parent, child;
    char base[EXT2_NAME_MAX];
    int r = resolve_parent(fs, path, &parent, base, sizeof base);
    if (r < 0) return r;
    uint8_t ftype = 0;
    r = dir_find(fs, parent, base, &child, &ftype);
    if (r < 0) return r;
    uint8_t raw[128];
    r = inode_read_raw(fs, child, raw);
    if (r < 0) return r;
    uint32_t kind = raw_mode(raw) & EXT2_S_IFMT;
    if (rmdir) {
        if (kind != EXT2_S_IFDIR) return EXT2_ENOTDIR;
        int empty = dir_is_empty(fs, child);
        if (empty <= 0) return empty < 0 ? empty : EXT2_ENOTEMPTY;
        r = dir_remove(fs, parent, base, NULL, NULL);
        if (r < 0) return r;
        uint8_t praw[128];
        r = inode_read_raw(fs, parent, praw);
        if (r < 0) return r;
        if (ld16(praw + 26) > 2)
            st16(praw + 26, (uint16_t)(ld16(praw + 26) - 1));
        raw_touch(praw, fs_now(fs));
        r = inode_write_raw(fs, parent, praw);
        if (r < 0) return r;
        r = raw_truncate_blocks(fs, raw, 0);
        if (r < 0) return r;
        st32(raw + 20, fs_now(fs));   /* dtime */
        r = inode_write_raw(fs, child, raw);
        if (r < 0) return r;
        return free_inode(fs, child);
    }
    if (kind == EXT2_S_IFDIR) return EXT2_EISDIR;
    r = dir_remove(fs, parent, base, NULL, NULL);
    if (r < 0) return r;
    uint16_t links = ld16(raw + 26);
    if (links > 0) links--;
    st16(raw + 26, links);
    uint32_t now = fs_now(fs);
    raw_touch(raw, now);
    if (links == 0) {
        r = raw_truncate_blocks(fs, raw, 0);
        if (r < 0) return r;
        st32(raw + 20, now);
        r = inode_write_raw(fs, child, raw);
        if (r < 0) return r;
        return free_inode(fs, child);
    }
    return inode_write_raw(fs, child, raw);
}

int ext2_rename(struct ext2_fs *fs, const char *oldpath, const char *newpath)
{
    if (fs->readonly) return EXT2_EROFS;
    uint32_t op, np, src, dst = 0;
    char ob[EXT2_NAME_MAX], nb[EXT2_NAME_MAX];
    int r = resolve_parent(fs, oldpath, &op, ob, sizeof ob);
    if (r < 0) return r;
    r = resolve_parent(fs, newpath, &np, nb, sizeof nb);
    if (r < 0) return r;
    uint8_t sft = 0, dft = 0;
    r = dir_find(fs, op, ob, &src, &sft);
    if (r < 0) return r;
    int have_dst = (dir_find(fs, np, nb, &dst, &dft) == 0);
    if (have_dst && dst == src) return 0;
    uint8_t sraw[128];
    r = inode_read_raw(fs, src, sraw);
    if (r < 0) return r;
    uint32_t skind = raw_mode(sraw) & EXT2_S_IFMT;
    uint8_t draw[128];
    uint32_t dkind = 0;
    if (have_dst) {
        r = inode_read_raw(fs, dst, draw);
        if (r < 0) return r;
        dkind = raw_mode(draw) & EXT2_S_IFMT;
        if (skind == EXT2_S_IFDIR) {
            if (dkind != EXT2_S_IFDIR) return EXT2_ENOTDIR;
            int empty = dir_is_empty(fs, dst);
            if (empty <= 0) return empty < 0 ? empty : EXT2_ENOTEMPTY;
        } else if (dkind == EXT2_S_IFDIR) {
            return EXT2_EISDIR;
        }
    }
    if (have_dst) {
        r = dir_remove(fs, np, nb, NULL, NULL);
        if (r < 0) return r;
        if (dkind == EXT2_S_IFDIR) {
            uint8_t nraw[128];
            r = inode_read_raw(fs, np, nraw);
            if (r < 0) return r;
            if (ld16(nraw + 26) > 2)
                st16(nraw + 26, (uint16_t)(ld16(nraw + 26) - 1));
            raw_touch(nraw, fs_now(fs));
            r = inode_write_raw(fs, np, nraw);
            if (r < 0) return r;
            r = raw_truncate_blocks(fs, draw, 0);
            if (r < 0) return r;
            st32(draw + 20, fs_now(fs));
            r = inode_write_raw(fs, dst, draw);
            if (r < 0) return r;
            r = free_inode(fs, dst);
            if (r < 0) return r;
        } else {
            uint16_t dl = ld16(draw + 26);
            if (dl > 0) dl--;
            st16(draw + 26, dl);
            raw_touch(draw, fs_now(fs));
            if (dl == 0) {
                r = raw_truncate_blocks(fs, draw, 0);
                if (r < 0) return r;
                st32(draw + 20, fs_now(fs));
                r = inode_write_raw(fs, dst, draw);
                if (r < 0) return r;
                r = free_inode(fs, dst);
                if (r < 0) return r;
            } else {
                r = inode_write_raw(fs, dst, draw);
                if (r < 0) return r;
            }
        }
    }
    if (skind == EXT2_S_IFDIR && op != np) {
        /* Mettre a jour ".." dans le repertoire deplace. */
        uint64_t sz = raw_size(sraw);
        if (sz >= fs->block_size) {
            uint32_t phys;
            r = raw_get_block(fs, sraw, 0, &phys);
            if (r < 0) return r;
            if (phys != 0) {
                r = blk_read(fs, phys, g_dir);
                if (r < 0) return r;
                uint32_t off = 0;
                while (off + 8 <= fs->block_size) {
                    uint16_t rec = ld16(g_dir + off + 4);
                    uint8_t nl = g_dir[off + 6];
                    if (rec < 8 || off + rec > fs->block_size) break;
                    if (ld32(g_dir + off) != 0 && nl == 2 &&
                        g_dir[off + 8] == '.' && g_dir[off + 9] == '.') {
                        st32(g_dir + off, np);
                        r = blk_write(fs, phys, g_dir);
                        if (r < 0) return r;
                        break;
                    }
                    off += rec;
                }
            }
        }
        uint8_t oraw[128], nraw[128];
        r = inode_read_raw(fs, op, oraw);
        if (r < 0) return r;
        r = inode_read_raw(fs, np, nraw);
        if (r < 0) return r;
        if (ld16(oraw + 26) > 2)
            st16(oraw + 26, (uint16_t)(ld16(oraw + 26) - 1));
        st16(nraw + 26, (uint16_t)(ld16(nraw + 26) + 1));
        uint32_t now = fs_now(fs);
        raw_touch(oraw, now);
        raw_touch(nraw, now);
        r = inode_write_raw(fs, op, oraw);
        if (r < 0) return r;
        r = inode_write_raw(fs, np, nraw);
        if (r < 0) return r;
    }
    uint8_t ftype = (skind == EXT2_S_IFDIR) ? 2 :
                    (skind == EXT2_S_IFLNK) ? 7 : 1;
    r = dir_add(fs, np, nb, src, ftype);
    if (r < 0) return r;
    r = dir_remove(fs, op, ob, NULL, NULL);
    if (r < 0) return r;
    return 0;
}

int ext2_symlink(struct ext2_fs *fs, const char *target, const char *path,
                 uint32_t uid, uint32_t gid)
{
    if (fs->readonly) return EXT2_EROFS;
    if (target == NULL) return EXT2_EINVAL;
    size_t tl = xstrlen(target);
    if (tl == 0 || tl >= EXT2_PATH_MAX) return EXT2_EINVAL;
    uint32_t parent, existing;
    char base[EXT2_NAME_MAX];
    int r = resolve_parent(fs, path, &parent, base, sizeof base);
    if (r < 0) return r;
    if (dir_find(fs, parent, base, &existing, NULL) == 0) return EXT2_EEXIST;
    uint32_t ino;
    r = alloc_inode(fs, 0120777u, uid, gid, &ino);
    if (r < 0) return r;
    uint8_t raw[128];
    r = inode_read_raw(fs, ino, raw);
    if (r < 0) { (void)free_inode(fs, ino); return r; }
    raw_set_size(raw, tl);
    if (tl <= 60) {
        xmemcpy(raw + 40, target, tl);
        r = inode_write_raw(fs, ino, raw);
    } else {
        r = inode_write_raw(fs, ino, raw);
        if (r == 0) {
            int64_t wr = ext2_write(fs, ino, 0, target, tl);
            r = wr == (int64_t)tl ? 0 : (int)(wr < 0 ? wr : EXT2_ENOSPC);
        }
    }
    if (r < 0) {
        (void)inode_read_raw(fs, ino, raw);
        (void)raw_truncate_blocks(fs, raw, 0);
        (void)inode_write_raw(fs, ino, raw);
        (void)free_inode(fs, ino);
        return r;
    }
    r = dir_add(fs, parent, base, ino, 7);
    if (r < 0) {
        (void)inode_read_raw(fs, ino, raw);
        (void)raw_truncate_blocks(fs, raw, 0);
        (void)inode_write_raw(fs, ino, raw);
        (void)free_inode(fs, ino);
    }
    return r;
}

int ext2_link(struct ext2_fs *fs, const char *oldpath, const char *newpath)
{
    if (fs->readonly) return EXT2_EROFS;
    uint32_t src;
    int r = resolve_path(fs, 2, oldpath, 0, 0, &src);
    if (r < 0) return r;
    uint8_t sraw[128];
    r = inode_read_raw(fs, src, sraw);
    if (r < 0) return r;
    uint32_t kind = raw_mode(sraw) & EXT2_S_IFMT;
    if (kind == EXT2_S_IFDIR) return EXT2_EPERM;
    uint32_t parent, existing;
    char base[EXT2_NAME_MAX];
    r = resolve_parent(fs, newpath, &parent, base, sizeof base);
    if (r < 0) return r;
    if (dir_find(fs, parent, base, &existing, NULL) == 0) return EXT2_EEXIST;
    r = dir_add(fs, parent, base, src, kind == EXT2_S_IFLNK ? 7 : 1);
    if (r < 0) return r;
    st16(sraw + 26, (uint16_t)(ld16(sraw + 26) + 1));
    raw_touch(sraw, fs_now(fs));
    return inode_write_raw(fs, src, sraw);
}

int ext2_readlink(struct ext2_fs *fs, uint32_t ino, char *buf, uint32_t cap)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFLNK) return EXT2_EINVAL;
    return read_symlink_raw(fs, raw, buf, cap);
}

int ext2_readdir(struct ext2_fs *fs, uint32_t dir_ino, uint32_t index,
                 char *name, uint32_t name_cap, uint32_t *child_ino,
                 uint32_t *child_mode, uint64_t *child_size)
{
    uint8_t raw[128];
    int r = inode_read_raw(fs, dir_ino, raw);
    if (r < 0) return r;
    if ((raw_mode(raw) & EXT2_S_IFMT) != EXT2_S_IFDIR) return EXT2_ENOTDIR;
    uint64_t size = raw_size(raw);
    uint32_t nblocks = (uint32_t)((size + fs->block_size - 1) / fs->block_size);
    uint32_t seen = 0;
    for (uint32_t bi = 0; bi < nblocks; bi++) {
        uint32_t phys;
        r = raw_get_block(fs, raw, bi, &phys);
        if (r < 0) return r;
        if (phys == 0) continue;
        r = blk_read(fs, phys, g_dir);
        if (r < 0) return r;
        uint32_t off = 0;
        while (off + 8 <= fs->block_size) {
            uint32_t ino = ld32(g_dir + off);
            uint16_t rec = ld16(g_dir + off + 4);
            uint8_t nl = g_dir[off + 6];
            if (rec < 8 || off + rec > fs->block_size) break;
            if (ino != 0) {
                const char *nm = (const char *)(g_dir + off + 8);
                int dot = (nl == 1 && nm[0] == '.') ||
                          (nl == 2 && nm[0] == '.' && nm[1] == '.');
                if (!dot) {
                    if (seen == index) {
                        uint32_t n = nl;
                        if (n >= name_cap) n = name_cap ? name_cap - 1 : 0;
                        xmemcpy(name, nm, n);
                        if (name_cap) name[n] = '\0';
                        struct ext2_stat st;
                        r = ext2_stat_ino(fs, ino, &st);
                        if (r < 0) return r;
                        if (child_ino) *child_ino = ino;
                        if (child_mode) *child_mode = st.mode;
                        if (child_size) *child_size = st.size;
                        return 0;
                    }
                    seen++;
                }
            }
            off += rec;
        }
    }
    return EXT2_ENOENT;
}

int ext2_chmod(struct ext2_fs *fs, uint32_t ino, uint32_t mode)
{
    if (fs->readonly) return EXT2_EROFS;
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    st16(raw + 0, (uint16_t)((ld16(raw + 0) & EXT2_S_IFMT) | (mode & 07777u)));
    raw_touch(raw, fs_now(fs));
    return inode_write_raw(fs, ino, raw);
}

int ext2_chown(struct ext2_fs *fs, uint32_t ino, uint32_t uid, uint32_t gid)
{
    if (fs->readonly) return EXT2_EROFS;
    uint8_t raw[128];
    int r = inode_read_raw(fs, ino, raw);
    if (r < 0) return r;
    if (uid != 0xFFFFFFFFu) {
        st16(raw + 2, (uint16_t)uid);
        st16(raw + 120, (uint16_t)(uid >> 16));
    }
    if (gid != 0xFFFFFFFFu) {
        st16(raw + 24, (uint16_t)gid);
        st16(raw + 122, (uint16_t)(gid >> 16));
    }
    raw_touch(raw, fs_now(fs));
    return inode_write_raw(fs, ino, raw);
}

/* --- rejeu du journal JBD2 (ext3/ext4) ---------------------------------- */
static uint32_t jbe32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static uint16_t jbe16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static void jst32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

/* Traduit un bloc logique du journal (inode 8) en bloc physique. Le journal
 * occupe des extents ou des pointeurs directs/simples ; c'est tout ce dont
 * le rejeu minimal a besoin. */
static int jblock_map(struct ext2_fs *fs, const uint8_t raw[128],
                      uint32_t lbn, uint32_t *out)
{
    uint32_t flags = ld32(raw + 32);
    if (flags & 0x80000u) {
        const uint8_t *ex = raw + 40;
        if (ld16(ex) != 0xF30Au) return -1;
        uint16_t entries = ld16(ex + 2), depth = ld16(ex + 6);
        if (depth != 0) return -1;
        for (uint16_t i = 0; i < entries && 12 + (i + 1) * 12 <= 60; i++) {
            const uint8_t *e = ex + 12 + i * 12;
            uint32_t eb = ld32(e);
            uint32_t len = ld16(e + 4) & 0x7FFFu;
            uint64_t start = ((uint64_t)ld16(e + 6) << 32) | ld32(e + 8);
            if (lbn >= eb && lbn < eb + len) {
                *out = (uint32_t)(start + (lbn - eb));
                return 0;
            }
        }
        return -1;
    }
    if (lbn < 12) {
        uint32_t b = ld32(raw + 40 + lbn * 4);
        if (!b) return -1;
        *out = b;
        return 0;
    }
    if (lbn < 12 + fs->block_size / 4) {
        uint32_t ib = ld32(raw + 40 + 12 * 4);
        if (!ib || blk_read(fs, ib, g_ind) < 0) return -1;
        uint32_t b = ld32(g_ind + (lbn - 12) * 4);
        if (!b) return -1;
        *out = b;
        return 0;
    }
    return -1;
}

static int ext2_journal_replay(struct ext2_fs *fs)
{
    uint8_t gd[64];
    if (dev_read(fs, gd_offset(fs, 0), 64, gd) < 0) return -1;
    uint32_t it = ld32(gd + 8);
    uint8_t inode[128];
    if (dev_read(fs, (uint64_t)it * fs->block_size + 7ULL * fs->inode_size,
                 128, inode) < 0)
        return -1;
    if (!(ld16(inode) & 0xF000u)) return 0;
    uint32_t jlbn = 0;
    if (jblock_map(fs, inode, 0, &jlbn) != 0) return -1;
    if (blk_read(fs, jlbn, g_data) < 0) return -1;
    if (jbe32(g_data) != 0xC03B3998u) return 0;
    uint32_t btype = jbe32(g_data + 4);
    if (btype != 3 && btype != 4) return 0;
    uint32_t jbs = jbe32(g_data + 12);
    uint32_t jfirst = jbe32(g_data + 20);
    uint32_t jseq = jbe32(g_data + 24);
    uint32_t jstart = jbe32(g_data + 28);
    if (jbs != fs->block_size || jstart == 0 || jstart < jfirst) return 0;
    /* Copie du superbloc du journal : on effacera s_start a la fin. */
    uint8_t jsuper[1024];
    xmemcpy(jsuper, g_data, 1024);
    uint32_t b = jstart;
    int replayed = 0;
    for (int guard = 0; guard < 4096; guard++) {
        uint32_t phys = 0;
        if (jblock_map(fs, inode, b, &phys) != 0) break;
        if (blk_read(fs, phys, g_data) < 0) break;
        if (jbe32(g_data) != 0xC03B3998u) break;
        uint32_t t = jbe32(g_data + 4);
        if (t == 2) {                 /* commit */
            b++;
            break;
        }
        if (t == 1) {                 /* descripteur */
            if (jbe32(g_data + 8) != jseq) break;
            uint32_t tags = (jbs - 12) / 16;
            uint32_t used = 0;
            for (uint32_t i = 0; i < tags; i++) {
                const uint8_t *tg = g_data + 12 + i * 16;
                uint32_t fsblk = jbe32(tg);
                uint16_t tflags = jbe16(tg + 8);
                uint32_t dphys = 0;
                if (jblock_map(fs, inode, b + 1 + i, &dphys) != 0) break;
                if (blk_read(fs, dphys, g_dir) < 0) break;
                if (fsblk < fs->blocks_count && blk_write(fs, fsblk, g_dir) == 0)
                    replayed++;
                used++;
                if (tflags & 8u) break;   /* dernier tag du descripteur */
            }
            b += 1 + used;
            continue;
        }
        break;
    }
    jst32(jsuper + 28, 0);
    if (dev_write(fs, (uint64_t)jlbn * fs->block_size, 1024, jsuper) < 0)
        return -1;
    uint32_t incompat = ld32(fs->sb + 96) & ~0x4u;   /* RECOVER efface */
    st32(fs->sb + 96, incompat);
    fs->feature_incompat = incompat;
    st16(fs->sb + 58, 1);
    if (dev_write(fs, 1024, 1024, fs->sb) < 0) return -1;
    (void)replayed;
    return 0;
}

/* --- montage / demontage ------------------------------------------------ */
int ext2_mount(struct ext2_fs *fs, const struct ext2_dev *dev, int readonly)
{
    if (fs == NULL || dev == NULL) return EXT2_EINVAL;
    xmemset(fs, 0, sizeof *fs);
    fs->dev = *dev;
    int r = dev_read(fs, 1024, 1024, fs->sb);
    if (r < 0) return r;
    if (ld16(fs->sb + 56) != 0xEF53) return EXT2_EINVAL;
    uint32_t log = ld32(fs->sb + 24);
    if (log > 2) return EXT2_EINVAL;      /* 1K, 2K, 4K */
    fs->block_size = 1024u << log;
    fs->blocks_count = ld32(fs->sb + 4);
    fs->free_blocks_count = ld32(fs->sb + 12);
    fs->inodes_count = ld32(fs->sb + 0);
    fs->free_inodes_count = ld32(fs->sb + 16);
    fs->first_data_block = ld32(fs->sb + 20);
    fs->blocks_per_group = ld32(fs->sb + 32);
    fs->inodes_per_group = ld32(fs->sb + 40);
    fs->feature_incompat = ld32(fs->sb + 96);
    fs->feature_ro_compat = ld32(fs->sb + 100);
    uint32_t rev = ld32(fs->sb + 76);
    fs->inode_size = rev >= 1 ? ld32(fs->sb + 88) : 128;
    if (fs->inode_size < 128 || fs->inode_size > fs->block_size)
        return EXT2_EINVAL;
    fs->first_ino = rev >= 1 ? ld32(fs->sb + 84) : 11;
    if (fs->first_ino < 11) fs->first_ino = 11;
    if (fs->blocks_per_group == 0 || fs->inodes_per_group == 0 ||
        fs->blocks_count <= fs->first_data_block ||
        fs->block_size > EXT2_BLOCK_MAX)
        return EXT2_EINVAL;
    /* Ext2/3/4 en lecture : extents (0x40) et 64bit (0x80) sont acceptes.
     * meta_bg (0x10), encryption, casefold et inline_data restent refuses. */
    if (fs->feature_incompat & ~(0x2u | 0x4u | 0x40u | 0x80u | 0x200u))
        return EXT2_EINVAL;
    fs->desc_size = (fs->feature_incompat & 0x80u) ? 64 : 32;
    uint32_t data_blocks = fs->blocks_count - fs->first_data_block;
    fs->groups = (data_blocks + fs->blocks_per_group - 1) / fs->blocks_per_group;
    if (fs->groups == 0 || fs->groups > 1024) return EXT2_EINVAL;
    fs->readonly = readonly ? 1 : 0;
    fs->in_use = 1;
    fs->dirty = 0;
    /* Rejoue le journal non vide avant toute ecriture de superbloc. */
    if (fs->feature_incompat & 0x4u) {
        if (ext2_journal_replay(fs) < 0) {
            fs->in_use = 0;
            return EXT2_EIO;
        }
    }
    if (!readonly) {
        uint16_t mc = ld16(fs->sb + 52);
        st16(fs->sb + 52, (uint16_t)(mc + 1));
        st32(fs->sb + 44, fs_now(fs));   /* s_mtime */
        st16(fs->sb + 58, 1);            /* s_state = clean */
        r = sb_write(fs);
        if (r < 0) { fs->in_use = 0; return r; }
    }
    return 0;
}

int ext2_sync(struct ext2_fs *fs)
{
    if (!fs->in_use) return EXT2_EINVAL;
    int r = 0;
    if (!fs->readonly) {
        st32(fs->sb + 48, fs_now(fs));   /* s_wtime */
        st16(fs->sb + 58, 1);
        r = sb_write(fs);
        if (r < 0) return r;
    }
    if (fs->dev.flush != NULL && fs->dev.flush(fs->dev.ctx) != 0)
        return EXT2_EIO;
    fs->dirty = 0;
    return r;
}

void ext2_umount(struct ext2_fs *fs)
{
    if (!fs->in_use) return;
    (void)ext2_sync(fs);
    fs->in_use = 0;
}
