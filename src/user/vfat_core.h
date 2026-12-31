/* WindClone — shared FAT16/FAT32 formatter and checker (0.1.840).
 *
 * Pure block I/O callbacks: the same code runs in the freestanding
 * mkfs.vfat / fsck.vfat tools over /dev/sd* and in tests/cxx/devices_test.c
 * over a RAM image.  SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_VFAT_CORE_H
#define WINDCLONE_VFAT_CORE_H

#include <stdint.h>

#define VFAT_OK 0
#define VFAT_EIO (-1)
#define VFAT_EGEOM (-2)
#define VFAT_ENOSPC (-3)
#define VFAT_EINVAL (-4)

struct vfat_io {
    void *ctx;
    uint64_t sectors;
    int (*read)(void *ctx, uint32_t lba, uint32_t count, void *buf);
    int (*write)(void *ctx, uint32_t lba, uint32_t count, const void *buf);
};

struct vfat_geom {
    int bits;
    uint32_t bytes_per_sector;
    uint32_t spc;
    uint32_t reserved;
    uint32_t nfats;
    uint32_t root_entries;
    uint32_t fatsz;
    uint32_t total;
    uint32_t root_secs;
    uint32_t fat_lba;
    uint32_t root_lba;
    uint32_t data_lba;
    uint32_t total_clusters;
    uint32_t root_cluster;
    uint32_t fsinfo_lba;
    uint32_t serial;
    uint32_t media;
    char label[12];
    char type[9];
};

static inline uint16_t vf_rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static inline uint32_t vf_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void vf_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8);
}
static inline void vf_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}
static inline void vf_copy(char *d, const char *s, int n)
{
    for (int i = 0; i < n; i++)
        d[i] = s[i];
}
static inline int vf_strlen(const char *s)
{
    int n = 0;
    while (s != 0 && s[n] != '\0')
        n++;
    return n;
}
static inline void vf_trim(char *dst, int cap, const uint8_t *src, int len)
{
    int n = 0;
    for (int i = 0; i < len && n < cap - 1; i++) {
        if (src[i] == '\0') break;
        dst[n++] = (char)src[i];
    }
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\0'))
        n--;
    dst[n] = '\0';
}

static inline int vfat_read_geom(struct vfat_io *io, struct vfat_geom *g)
{
    if (io == 0 || g == 0 || io->read == 0 || io->sectors == 0)
        return VFAT_EINVAL;
    uint8_t sec[512];
    if (io->read(io->ctx, 0, 1, sec) != 0)
        return VFAT_EIO;
    if (sec[510] != 0x55 || sec[511] != 0xAA)
        return VFAT_EGEOM;
    uint16_t bps = vf_rd16(sec + 0x0B);
    if (bps != 512)
        return VFAT_EGEOM;
    uint8_t spc = sec[0x0D];
    if (spc == 0 || (spc & (spc - 1)) != 0 || spc > 64)
        return VFAT_EGEOM;
    uint16_t reserved = vf_rd16(sec + 0x0E);
    uint8_t nfats = sec[0x10];
    uint16_t root_entries = vf_rd16(sec + 0x11);
    uint16_t tot16 = vf_rd16(sec + 0x13);
    uint16_t fatsz16 = vf_rd16(sec + 0x16);
    uint32_t tot32 = vf_rd32(sec + 0x20);
    uint32_t fatsz32 = vf_rd32(sec + 0x24);
    uint64_t total = tot16 ? tot16 : tot32;
    if (reserved == 0 || nfats == 0 || nfats > 4 || total == 0)
        return VFAT_EGEOM;
    uint32_t fatsz = fatsz16 ? fatsz16 : fatsz32;
    if (fatsz == 0)
        return VFAT_EGEOM;
    if (total > io->sectors)
        return VFAT_EGEOM;
    if (total < 32)
        return VFAT_EGEOM;
    int bits;
    if (fatsz16 == 0 || root_entries == 0) {
        bits = 32;
    } else {
        uint32_t root_secs = (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
        if (total <= (uint64_t)reserved + (uint64_t)nfats * fatsz + root_secs)
            return VFAT_EGEOM;
        uint64_t data_secs = total - (reserved + (uint64_t)nfats * fatsz + root_secs);
        uint64_t clusters = data_secs / spc;
        bits = clusters < 4085 ? 12 : (clusters < 65525 ? 16 : 32);
    }
    uint32_t root_secs = bits == 32 ? 0 :
        (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
    uint64_t overhead = (uint64_t)reserved + (uint64_t)nfats * fatsz + root_secs;
    if (total <= overhead)
        return VFAT_EGEOM;
    uint64_t clusters = (total - overhead) / spc;
    if (clusters < 1 || clusters > 0x0FFFFFF0ULL)
        return VFAT_EGEOM;
    for (int i = 0; i < (int)sizeof *g; i++)
        ((uint8_t *)g)[i] = 0;
    g->bits = bits;
    g->bytes_per_sector = 512;
    g->spc = spc;
    g->reserved = reserved;
    g->nfats = nfats;
    g->root_entries = root_entries;
    g->fatsz = fatsz;
    g->total = (uint32_t)total;
    g->root_secs = root_secs;
    g->fat_lba = reserved;
    g->root_lba = reserved + (uint32_t)nfats * fatsz;
    g->data_lba = g->root_lba + root_secs;
    g->total_clusters = (uint32_t)clusters;
    g->root_cluster = bits == 32 ? (vf_rd32(sec + 0x2C) & 0x0FFFFFFF) : 0;
    g->fsinfo_lba = (bits == 32) ? vf_rd16(sec + 0x30) : 0;
    g->serial = vf_rd32(sec + (bits == 32 ? 0x43 : 0x27));
    g->media = sec[0x15];
    if (bits == 32) {
        vf_trim(g->label, 12, sec + 0x47, 11);
        vf_copy(g->type, "FAT32", 6);
    } else if (bits == 16) {
        vf_trim(g->label, 12, sec + 0x2B, 11);
        vf_copy(g->type, "FAT16", 6);
    } else {
        vf_trim(g->label, 12, sec + 0x2B, 11);
        vf_copy(g->type, "FAT12", 6);
    }
    return VFAT_OK;
}

static inline int vfat_choose_geom(uint64_t total, int want, int *bits_out,
                                   uint32_t *spc_out, uint32_t *fatsz_out,
                                   uint32_t *clusters_out,
                                   uint32_t *reserved_out,
                                   uint32_t *root_entries_out)
{
    int bits = want;
    if (bits != 16 && bits != 32)
        bits = (total >= 131072ULL) ? 32 : 16;
    if (total < 64 || total > 0xFFFFFFFFULL)
        return VFAT_EGEOM;
    int nfats = 2;
    for (int spc = 1; spc <= 64; spc <<= 1) {
        uint32_t reserved = bits == 32 ? 32u : 1u;
        uint32_t root_entries = bits == 32 ? 0u : 512u;
        uint32_t root_secs = bits == 32 ? 0u :
            (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
        uint64_t fatsz = 1;
        uint64_t clusters = 0;
        int ok = 0;
        for (int pass = 0; pass < 12; pass++) {
            if (total <= (uint64_t)reserved + (uint64_t)nfats * fatsz + root_secs)
                break;
            uint64_t data = total - reserved - (uint64_t)nfats * fatsz - root_secs;
            clusters = data / (uint64_t)spc;
            uint64_t need = ((clusters + 2) * (bits == 32 ? 4ULL : 2ULL) + 511ULL) / 512ULL;
            if (need < 1) need = 1;
            if (need == fatsz) { ok = 1; break; }
            if (need > 0xFFFFFFFFULL) break;
            fatsz = need;
        }
        if (!ok || clusters < 1 || clusters > 0x0FFFFFF0ULL)
            continue;
        if (bits == 16 && (clusters < 4085ULL || clusters > 65524ULL))
            continue;
        if (bits == 32) {
            uint64_t maxc = (total <= 262144ULL) ? 70000ULL :
                            (total <= 1048576ULL) ? 262144ULL : 0x0FFFFFF0ULL;
            if (spc == 1 && total > 262144ULL && clusters > 262144ULL)
                continue;
            if (clusters > maxc)
                continue;
        }
        *bits_out = bits;
        *spc_out = (uint32_t)spc;
        *fatsz_out = (uint32_t)fatsz;
        *clusters_out = (uint32_t)clusters;
        *reserved_out = reserved;
        *root_entries_out = root_entries;
        return VFAT_OK;
    }
    return VFAT_EGEOM;
}

static inline int vfat_zero_sectors(struct vfat_io *io, uint32_t lba, uint32_t count)
{
    static const uint8_t z[8192] = {0};
    uint32_t done = 0;
    while (done < count) {
        uint32_t n = count - done;
        if (n > 16)
            n = 16;
        if (io->write(io->ctx, lba + done, n, z) != 0)
            return VFAT_EIO;
        done += n;
    }
    return VFAT_OK;
}

static inline void vfat_label11(uint8_t out[11], const char *label)
{
    for (int i = 0; i < 11; i++) out[i] = ' ';
    if (label != 0) {
        int n = 0;
        while (label[n] != '\0' && n < 11) {
            char c = label[n];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            out[n++] = (uint8_t)c;
        }
    }
}

/* Format a whole device/partition as FAT16 or FAT32.  want=0 picks by size. */
static inline int vfat_mkfs(struct vfat_io *io, int want, uint32_t serial,
                            const char *label, struct vfat_geom *out)
{
    if (io == 0 || io->read == 0 || io->write == 0)
        return VFAT_EINVAL;
    int bits = 0;
    uint32_t spc = 0, fatsz = 0, clusters = 0, reserved = 0, root_entries = 0;
    int cr = vfat_choose_geom(io->sectors, want, &bits, &spc, &fatsz,
                              &clusters, &reserved, &root_entries);
    if (cr != VFAT_OK)
        return cr;
    uint32_t nfats = 2;
    uint32_t root_secs = bits == 32 ? 0 :
        (uint32_t)(((uint32_t)root_entries * 32 + 511) / 512);
    uint32_t total = (uint32_t)io->sectors;
    uint32_t data_lba = reserved + nfats * fatsz + root_secs;
    uint32_t used_clusters = bits == 32 ? 1u : 0u;
    if (clusters <= used_clusters)
        return VFAT_ENOSPC;

    uint8_t sec[512];
    for (int i = 0; i < 512; i++) sec[i] = 0;

    /* BPB */
    sec[0] = 0xEB; sec[1] = bits == 32 ? 0x58 : 0x3C; sec[2] = 0x90;
    vf_copy((char *)sec + 3, "WINDCLON", 8);
    vf_wr16(sec + 0x0B, 512);
    sec[0x0D] = (uint8_t)spc;
    vf_wr16(sec + 0x0E, (uint16_t)reserved);
    sec[0x10] = (uint8_t)nfats;
    vf_wr16(sec + 0x11, (uint16_t)root_entries);
    if (bits == 16 && total <= 65535)
        vf_wr16(sec + 0x13, (uint16_t)total);
    else
        vf_wr16(sec + 0x13, 0);
    sec[0x15] = 0xF8;
    if (bits == 16)
        vf_wr16(sec + 0x16, (uint16_t)fatsz);
    else
        vf_wr16(sec + 0x16, 0);
    vf_wr16(sec + 0x18, 63);
    vf_wr16(sec + 0x1A, 255);
    vf_wr32(sec + 0x1C, 0);
    vf_wr32(sec + 0x20, total);
    if (bits == 32) {
        vf_wr32(sec + 0x24, fatsz);
        vf_wr16(sec + 0x28, 0);
        vf_wr16(sec + 0x2A, 0);
        vf_wr32(sec + 0x2C, 2);
        vf_wr16(sec + 0x30, 1);
        vf_wr16(sec + 0x32, 6);
        sec[0x40] = 0x80;
        sec[0x42] = 0x29;
        vf_wr32(sec + 0x43, serial);
        vfat_label11(sec + 0x47, label);
        vf_copy((char *)sec + 0x52, "FAT32   ", 8);
    } else {
        sec[0x24] = 0x80;
        sec[0x26] = 0x29;
        vf_wr32(sec + 0x27, serial);
        vfat_label11(sec + 0x2B, label);
        vf_copy((char *)sec + 0x36, "FAT16   ", 8);
    }
    sec[510] = 0x55; sec[511] = 0xAA;

    uint32_t overhead = reserved + nfats * fatsz + root_secs;
    int r = vfat_zero_sectors(io, 0, overhead);
    if (r != VFAT_OK) return r;
    if (bits == 32) {
        r = vfat_zero_sectors(io, data_lba, spc);
        if (r != VFAT_OK) return r;
    }
    if (io->write(io->ctx, 0, 1, sec) != 0)
        return VFAT_EIO;

    /* FAT table first sector: reserved entries (and the FAT32 root chain). */
    uint8_t fs[512];
    for (int i = 0; i < 512; i++) fs[i] = 0;
    if (bits == 32) {
        vf_wr32(fs + 0, 0x0FFFFFF8u);
        vf_wr32(fs + 4, 0x0FFFFFFFu);
        vf_wr32(fs + 8, 0x0FFFFFFFu);       /* cluster 2 = root directory */
    } else {
        vf_wr16(fs + 0, 0xFFF8u);
        vf_wr16(fs + 2, 0xFFFFu);
    }
    for (uint32_t f = 0; f < nfats; f++) {
        if (io->write(io->ctx, reserved + f * fatsz, 1, fs) != 0)
            return VFAT_EIO;
    }

    if (bits == 32) {
        uint8_t fsi[512];
        for (int i = 0; i < 512; i++) fsi[i] = 0;
        vf_wr32(fsi + 0, 0x41615252u);
        vf_wr32(fsi + 484, 0x61417272u);
        vf_wr32(fsi + 488, clusters - used_clusters);
        vf_wr32(fsi + 492, 3);
        vf_wr32(fsi + 508, 0xAA550000u);
        if (io->write(io->ctx, 1, 1, fsi) != 0)
            return VFAT_EIO;
        if (io->write(io->ctx, 6, 1, sec) != 0)
            return VFAT_EIO;
        if (io->write(io->ctx, 7, 1, fsi) != 0)
            return VFAT_EIO;
    }

    if (out != 0) {
        for (int i = 0; i < (int)sizeof *out; i++) ((uint8_t *)out)[i] = 0;
        out->bits = bits;
        out->bytes_per_sector = 512;
        out->spc = spc;
        out->reserved = reserved;
        out->nfats = nfats;
        out->root_entries = root_entries;
        out->fatsz = fatsz;
        out->total = total;
        out->root_secs = root_secs;
        out->fat_lba = reserved;
        out->root_lba = reserved + nfats * fatsz;
        out->data_lba = data_lba;
        out->total_clusters = clusters;
        out->root_cluster = bits == 32 ? 2 : 0;
        out->fsinfo_lba = bits == 32 ? 1 : 0;
        out->serial = serial;
        out->media = 0xF8;
        vf_trim(out->label, 12, (const uint8_t *)label, label ? vf_strlen(label) : 0);
        vf_copy(out->type, bits == 32 ? "FAT32" : "FAT16", 6);
    }
    return VFAT_OK;
}

struct vfat_fsck_report {
    uint32_t errors;
    uint32_t repaired;
    uint32_t free_clusters;
    uint32_t total_clusters;
    int clean;
};

static inline int vfat_fsck(struct vfat_io *io, struct vfat_fsck_report *rep)
{
    if (io == 0 || io->read == 0 || io->write == 0 || rep == 0)
        return VFAT_EINVAL;
    struct vfat_geom g;
    int gr = vfat_read_geom(io, &g);
    if (gr != VFAT_OK)
        return gr;
    if (g.bits != 16 && g.bits != 32)
        return VFAT_EGEOM;
    rep->errors = 0;
    rep->repaired = 0;
    rep->free_clusters = 0;
    rep->total_clusters = g.total_clusters;
    rep->clean = 1;
    uint32_t limit = g.total_clusters + 1;
    uint32_t mask = g.bits == 32 ? 0x0FFFFFFFu : 0xFFFFu;
    uint32_t end = g.bits == 32 ? 0x0FFFFFFFu : 0xFFFFu;
    uint32_t end_min = g.bits == 32 ? 0x0FFFFFF8u : 0xFFF8u;
    uint32_t bad = g.bits == 32 ? 0x0FFFFFF7u : 0xFFF7u;
    uint32_t per_sec = g.bits == 32 ? 128u : 256u;
    uint8_t sec[512], other[512];

    for (uint32_t s = 0; s < g.fatsz; s++) {
        if (io->read(io->ctx, g.fat_lba + s, 1, sec) != 0)
            return VFAT_EIO;
        /* First repair copies 2..N from reference FAT #1. */
        for (uint32_t c = 1; c < g.nfats; c++) {
            uint32_t lba = g.fat_lba + c * g.fatsz + s;
            if (io->read(io->ctx, lba, 1, other) != 0)
                return VFAT_EIO;
            int diff = 0;
            for (int i = 0; i < 512; i++)
                if (sec[i] != other[i]) { diff = 1; break; }
            if (diff) {
                rep->errors++;
                rep->clean = 0;
                if (io->write(io->ctx, lba, 1, sec) != 0)
                    return VFAT_EIO;
                rep->repaired++;
            }
        }
        int modified = 0;
        for (uint32_t slot = 0; slot < per_sec; slot++) {
            uint32_t cluster = s * per_sec + slot;
            uint32_t val;
            if (g.bits == 32) {
                val = vf_rd32(sec + slot * 4);
            } else {
                val = vf_rd16(sec + slot * 2);
            }
            uint32_t m = val & mask;
            uint32_t fixed = m;
            int need = 0;
            if (cluster == 0) {
                uint32_t expect = (g.bits == 32 ? 0x0FFFFF00u : 0xFF00u) | g.media;
                if (m != expect) { fixed = expect; need = 1; }
            } else if (cluster == 1) {
                if (m < end_min) { fixed = end; need = 1; }
            } else if (cluster >= 2 && cluster <= limit) {
                if (m != 0 && m < end_min && m != bad) {
                    if (m < 2 || m > limit || m == cluster) {
                        fixed = end;
                        need = 1;
                    }
                }
                if (m == 0)
                    rep->free_clusters++;
            }
            if (need) {
                rep->errors++;
                rep->clean = 0;
                if (g.bits == 32) {
                    uint32_t raw = val & 0xF0000000u;
                    vf_wr32(sec + slot * 4, raw | (fixed & mask));
                } else {
                    vf_wr16(sec + slot * 2, (uint16_t)(fixed & 0xFFFFu));
                }
                modified = 1;
            }
        }
        if (modified) {
            if (io->write(io->ctx, g.fat_lba + s, 1, sec) != 0)
                return VFAT_EIO;
            for (uint32_t c = 1; c < g.nfats; c++) {
                if (io->write(io->ctx, g.fat_lba + c * g.fatsz + s, 1, sec) != 0)
                    return VFAT_EIO;
            }
            rep->repaired++;
        }
    }

    if (g.bits == 32 && g.fsinfo_lba > 0 && g.fsinfo_lba < g.reserved) {
        uint8_t fsi[512];
        if (io->read(io->ctx, g.fsinfo_lba, 1, fsi) == 0 &&
            vf_rd32(fsi) == 0x41615252u && vf_rd32(fsi + 484) == 0x61417272u) {
            uint32_t oldfree = vf_rd32(fsi + 488);
            if (oldfree != rep->free_clusters) {
                vf_wr32(fsi + 488, rep->free_clusters);
                vf_wr32(fsi + 492, 3);
                if (io->write(io->ctx, g.fsinfo_lba, 1, fsi) != 0)
                    return VFAT_EIO;
            }
        }
    }
    return VFAT_OK;
}

static inline void vfat_uuid(uint32_t serial, char out[10])
{
    static const char hx[] = "0123456789ABCDEF";
    out[0] = hx[(serial >> 12) & 15];
    out[1] = hx[(serial >> 8) & 15];
    out[2] = hx[(serial >> 4) & 15];
    out[3] = hx[serial & 15];
    out[4] = '-';
    out[5] = hx[(serial >> 28) & 15];
    out[6] = hx[(serial >> 24) & 15];
    out[7] = hx[(serial >> 20) & 15];
    out[8] = hx[(serial >> 16) & 15];
    out[9] = '\0';
}

#endif
