/* WindClone — shared helpers for /bin/df and /bin/du (0.1.560).
 *
 * Pure arithmetic and text parsing: no syscalls, so the same code runs in the
 * freestanding programs and in the host test tests/cxx/dfdu_test.c.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DFDU_CORE_H
#define WINDCLONE_DFDU_CORE_H

#include <stdint.h>

#define DFD_UNIT 1024ULL

/* 1K blocks, rounded up: the unit reported by df and du without -h. */
static inline uint64_t dfd_blocks(uint64_t bytes)
{
    return (bytes + DFD_UNIT - 1) / DFD_UNIT;
}

static inline int dfd_putc(char *out, int cap, int *o, char c)
{
    if (*o >= cap - 1)
        return -1;
    out[(*o)++] = c;
    return 0;
}

/* Human-readable size: bytes below 1024 as a plain number, then K/M/G/T/E/P
 * with one decimal, rounded up (512 -> "512", 1536 -> "1.5K"). */
static inline void dfd_human(uint64_t bytes, char *out, int cap)
{
    static const char units[] = "BKMGTPE";
    int o = 0;
    if (cap <= 0)
        return;
    if (bytes < DFD_UNIT) {
        char tmp[24];
        int n = 0;
        uint64_t v = bytes;
        if (v == 0)
            tmp[n++] = '0';
        while (v > 0) {
            tmp[n++] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
        while (n > 0)
            dfd_putc(out, cap, &o, tmp[--n]);
        out[o] = '\0';
        return;
    }
    uint64_t unit = DFD_UNIT;
    int u = 1;
    while (u < 6 && bytes >= unit * DFD_UNIT) {
        unit *= DFD_UNIT;
        u++;
    }
    uint64_t tenths = (bytes * 10 + unit - 1) / unit;
    uint64_t whole = tenths / 10;
    if (whole >= 1024 && u < 6) {
        unit *= DFD_UNIT;
        u++;
        tenths = (bytes * 10 + unit - 1) / unit;
        whole = tenths / 10;
    }
    char tmp[24];
    int n = 0;
    if (whole == 0)
        tmp[n++] = '0';
    while (whole > 0 && n < 20) {
        tmp[n++] = (char)('0' + (int)(whole % 10));
        whole /= 10;
    }
    while (n > 0)
        dfd_putc(out, cap, &o, tmp[--n]);
    dfd_putc(out, cap, &o, '.');
    dfd_putc(out, cap, &o, (char)('0' + (int)(tenths % 10)));
    dfd_putc(out, cap, &o, units[u]);
    out[o] = '\0';
}

/* Percentage of total used, rounded to nearest; 100 when used >= total. */
static inline unsigned dfd_pct(uint64_t total, uint64_t used)
{
    if (total == 0)
        return 0;
    if (used >= total)
        return 100;
    return (unsigned)((used * 100ULL + total / 2) / total);
}

/* Convert the kernel statfs counters (blocks of bsize bytes) to bytes and a
 * used percentage.  used = (blocks - bfree) * bsize, avail = bavail * bsize.
 * A file system with zero blocks (proc, sysfs) reports used = avail = 0 and
 * dash = 1 so df prints dashes instead of a fake 0% usage. */
struct dfd_fs {
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t avail_bytes;
    unsigned pct;
    int      dash;
};

static inline void dfd_fs_calc(uint64_t bsize, uint64_t blocks, uint64_t bfree,
                               uint64_t bavail, struct dfd_fs *out)
{
    out->total_bytes = 0;
    out->used_bytes = 0;
    out->avail_bytes = 0;
    out->pct = 0;
    out->dash = 0;
    if (bsize == 0)
        bsize = 1;
    if (blocks == 0) {
        out->dash = 1;
        return;
    }
    if (bfree > blocks)
        bfree = blocks;
    if (bavail > blocks)
        bavail = blocks;
    out->total_bytes = blocks * bsize;
    out->used_bytes = (blocks - bfree) * bsize;
    out->avail_bytes = bavail * bsize;
    out->pct = dfd_pct(out->total_bytes, out->used_bytes);
}

/* Read the next FAT/vfat mount point from /proc/mounts text.  `*cursor` starts
 * at the beginning of the text (NULL means start from `text`).  Each line is
 * "device mountpoint fstype options 0 0".  Returns 1 and copies the mount
 * point (for example "D:/") when the type contains "fat", 0 at end of text. */
static inline int dfd_next_fat_mount(const char *text, const char **cursor,
                                     char *mp, int cap)
{
    const char *p = cursor && *cursor ? *cursor : text;
    while (p && *p) {
        const char *e = p;
        while (*e && *e != '\n')
            e++;
        const char *f1 = p;
        while (f1 < e && *f1 != ' ' && *f1 != '\t')
            f1++;
        const char *f2 = f1;
        while (f2 < e && (*f2 == ' ' || *f2 == '\t'))
            f2++;
        const char *f3 = f2;
        while (f3 < e && *f3 != ' ' && *f3 != '\t')
            f3++;
        const char *f4 = f3;
        while (f4 < e && (*f4 == ' ' || *f4 == '\t'))
            f4++;
        const char *f5 = f4;
        while (f5 < e && *f5 != ' ' && *f5 != '\t')
            f5++;
        const char *ft = f4;
        while (ft + 3 <= f5 && !(ft[0] == 'f' && ft[1] == 'a' && ft[2] == 't'))
            ft++;
        if (ft + 3 <= f5 && f1 > p && f4 > f3) {
            int n = 0;
            for (const char *q = f2; q < f3 && n < cap - 1; q++)
                mp[n++] = *q;
            mp[n] = '\0';
            p = e;
            if (*p == '\n')
                p++;
            if (cursor)
                *cursor = p;
            return n > 0 ? 1 : 0;
        }
        p = e;
        if (*p == '\n')
            p++;
    }
    if (cursor)
        *cursor = p;
    return 0;
}

/* Generic /proc/mounts parser (0.1.823): every line is
 * device mountpoint fstype options dump pass.  Copies mountpoint and fstype
 * into the caller buffers.  Returns 1 on a mount entry, 0 at end of text. */
static inline int dfd_next_mount(const char *text, const char **cursor,
                                 char *mp, int mp_cap, char *fstype, int ft_cap)
{
    const char *p = cursor && *cursor ? *cursor : text;
    while (p && *p) {
        const char *e = p;
        while (*e && *e != '\n')
            e++;
        const char *fields[3];
        int flens[3];
        int nf = 0;
        const char *q = p;
        while (q < e && nf < 3) {
            while (q < e && (*q == ' ' || *q == '\t'))
                q++;
            if (q >= e)
                break;
            const char *b = q;
            while (q < e && *q != ' ' && *q != '\t')
                q++;
            fields[nf] = b;
            flens[nf] = (int)(q - b);
            nf++;
        }
        p = e;
        if (*p == '\n')
            p++;
        if (cursor)
            *cursor = p;
        if (nf >= 3 && flens[1] > 0) {
            int n = flens[1] < mp_cap - 1 ? flens[1] : mp_cap - 1;
            for (int k = 0; k < n; k++) mp[k] = fields[1][k];
            mp[n] = '\0';
            n = flens[2] < ft_cap - 1 ? flens[2] : ft_cap - 1;
            for (int k = 0; k < n; k++) fstype[k] = fields[2][k];
            fstype[n] = '\0';
            return 1;
        }
    }
    if (cursor)
        *cursor = p;
    return 0;
}

static inline int dfd_key(const char *p, const char *colon, const char *key)
{
    const char *k = key;
    while (p < colon && *k && *p == *k) {
        p++;
        k++;
    }
    return p == colon && *k == '\0';
}

/* Parse the MemTotal, MemFree and MemAvailable lines of /proc/meminfo (values
 * in kB).  Returns 1 when MemTotal was found, 0 otherwise.  When
 * MemAvailable is absent it falls back to MemFree. */
static inline int dfd_meminfo(const char *text, uint64_t *total_kb,
                              uint64_t *free_kb, uint64_t *avail_kb)
{
    *total_kb = 0;
    *free_kb = 0;
    *avail_kb = 0;
    int have_total = 0;
    int have_avail = 0;
    const char *p = text;
    while (p && *p) {
        const char *e = p;
        while (*e && *e != '\n')
            e++;
        const char *c = p;
        while (c < e && *c != ':')
            c++;
        if (c < e) {
            const char *q = c + 1;
            while (q < e && (*q == ' ' || *q == '\t'))
                q++;
            uint64_t v = 0;
            int digits = 0;
            while (q < e && *q >= '0' && *q <= '9') {
                digits = 1;
                if (v < (UINT64_MAX - 9) / 10)
                    v = v * 10 + (uint64_t)(*q - '0');
                q++;
            }
            if (digits) {
                if (dfd_key(p, c, "MemTotal")) {
                    *total_kb = v;
                    have_total = 1;
                } else if (dfd_key(p, c, "MemFree")) {
                    *free_kb = v;
                } else if (dfd_key(p, c, "MemAvailable")) {
                    *avail_kb = v;
                    have_avail = 1;
                }
            }
        }
        p = e;
        if (*p == '\n')
            p++;
    }
    if (!have_avail)
        *avail_kb = *free_kb;
    return have_total;
}


/* Bytes reported by du: FAT reports allocated clusters in st.blocks; other
 * filesystems leave blocks at 0 and du falls back to st.size. */
static inline uint64_t dfd_du_bytes(uint64_t size, uint64_t blocks)
{
    return blocks > 0 ? blocks * 512ULL : size;
}
#endif
