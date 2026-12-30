/* WindClone — kernel-side pax extended header reader (0.1.791).
 *
 * Shared by the initrd tar parser and its host test.  Pure C, no libc: the
 * pax payload of a type 'x' (local) or 'g' (global) header is a sequence of
 * "LEN key=value\n" records.  This header keeps the keys the kernel cares
 * about (path, linkpath, size, mtime) and understands GNU base-256 size
 * fields (tar sizes above 8 GiB).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WC_PAX_H
#define WINDCLONE_WC_PAX_H

#include <stddef.h>

#define WC_PAX_PATH_MAX 512
#define WC_PAX_LINK_MAX 512

struct wc_pax_fields {
    char path[WC_PAX_PATH_MAX];
    char linkpath[WC_PAX_LINK_MAX];
    int has_path;
    int has_linkpath;
    int has_size;
    int has_mtime;
    unsigned long long size;
    unsigned long long mtime;
};

static inline int wc_pax_str_eq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static inline void wc_pax_copy(char *dst, int cap, const char *v, int n)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) {
        if (v[i] == '\0')
            break;
        dst[o++] = v[i];
    }
    dst[o] = '\0';
}

/* Parse one pax payload into *f.  Malformed or truncated records stop the
 * scan; earlier records stay valid.  Returns the number of usable records. */
static inline int wc_pax_parse(const char *data, int len,
                               struct wc_pax_fields *f)
{
    for (int i = 0; i < (int)sizeof *f; i++)
        ((char *)f)[i] = 0;
    int found = 0;
    int pos = 0;
    while (pos < len) {
        int rec_len = 0, digits = 0;
        while (pos + digits < len && data[pos + digits] >= '0' &&
               data[pos + digits] <= '9') {
            rec_len = rec_len * 10 + (data[pos + digits] - '0');
            if (rec_len > 1048576)
                return found;
            digits++;
        }
        if (digits == 0 || pos + digits >= len ||
            data[pos + digits] != ' ' || rec_len <= digits + 1 ||
            pos + rec_len > len)
            break;
        int k = pos + digits + 1;
        int end = pos + rec_len - 1;
        pos += rec_len;
        if (end <= k || data[end] != '\n')
            continue;
        int eq = k;
        while (eq < end && data[eq] != '=')
            eq++;
        if (eq >= end)
            continue;
        int klen = eq - k;
        const char *val = data + eq + 1;
        int vlen = end - eq - 1;
        const char *key = data + k;
        if (klen == 4 && wc_pax_str_eq(key, "path", 4)) {
            wc_pax_copy(f->path, (int)sizeof f->path, val, vlen);
            f->has_path = f->path[0] != '\0';
            if (f->has_path)
                found++;
        } else if (klen == 8 && wc_pax_str_eq(key, "linkpath", 8)) {
            wc_pax_copy(f->linkpath, (int)sizeof f->linkpath, val, vlen);
            f->has_linkpath = 1;
            found++;
        } else if ((klen == 4 && wc_pax_str_eq(key, "size", 4)) ||
                   (klen == 5 && wc_pax_str_eq(key, "mtime", 5))) {
            int p = 0;
            unsigned long long v = 0;
            int any = 0, overflow = 0;
            while (p < vlen && val[p] >= '0' && val[p] <= '9') {
                any = 1;
                unsigned d = (unsigned)(val[p] - '0');
                if (v > (0xFFFFFFFFFFFFFFFFULL - d) / 10ULL)
                    overflow = 1;
                else
                    v = v * 10ULL + d;
                p++;
            }
            if (klen == 5 && p < vlen && val[p] == '.') {
                p++;
                while (p < vlen && val[p] >= '0' && val[p] <= '9')
                    p++;
            }
            if (any && p == vlen) {
                if (!overflow) {
                    if (klen == 4) {
                        f->size = v;
                        f->has_size = 1;
                    } else {
                        f->mtime = v;
                        f->has_mtime = 1;
                    }
                    found++;
                }
            }
        }
    }
    return found;
}

/* Parse a 12-byte ustar size field.  Accepts the usual octal ASCII and GNU
 * base-256 (first byte 0x80, following bytes big-endian), which is how tar
 * stores sizes above 8 GiB.  Returns 0 on success, -1 on an invalid field. */
static inline int wc_tar_size_parse(const char *field, int width,
                                    unsigned long long *out)
{
    if (width <= 0)
        return -1;
    if ((unsigned char)field[0] & 0x80) {
        if ((unsigned char)field[0] != 0x80)
            return -1;                     /* negative or invalid binary */
        unsigned long long v = 0;
        for (int i = 1; i < width; i++)
            v = (v << 8) | (unsigned char)field[i];
        *out = v;
        return 0;
    }
    int i = 0;
    unsigned long long v = 0;
    int any = 0;
    while (i < width && (field[i] == ' ' || field[i] == '\0'))
        i++;
    while (i < width && field[i] >= '0' && field[i] <= '7') {
        any = 1;
        if (v > (0xFFFFFFFFFFFFFFFFULL >> 3))
            return -1;
        v = (v << 3) | (unsigned)(field[i] - '0');
        i++;
    }
    if (i < width && field[i] != ' ' && field[i] != '\0')
        return -1;
    if (!any)
        v = 0;
    *out = v;
    return 0;
}

/* Effective value for one real entry: local 'x' wins over global 'g', which
 * wins over the ustar header.  Path, linkpath and size follow that order.
 * Returns the effective size.  Output buffers may be NULL to ignore a value. */
static inline unsigned long long wc_pax_resolve(
    const struct wc_pax_fields *local, const struct wc_pax_fields *global,
    const char *header_name, const char *header_link,
    char *out_name, size_t name_cap, char *out_link, size_t link_cap,
    unsigned long long header_size)
{
    const char *name = header_name;
    const char *link = header_link;
    unsigned long long size = header_size;
    if (global != NULL) {
        if (global->has_path)
            name = global->path;
        if (global->has_linkpath)
            link = global->linkpath;
        if (global->has_size)
            size = global->size;
    }
    if (local != NULL) {
        if (local->has_path)
            name = local->path;
        if (local->has_linkpath)
            link = local->linkpath;
        if (local->has_size)
            size = local->size;
    }
    if (out_name != NULL && name_cap > 0) {
        size_t n = 0;
        while (name != NULL && name[n] != '\0' && n + 1 < name_cap) {
            out_name[n] = name[n];
            n++;
        }
        out_name[n] = '\0';
    }
    if (out_link != NULL && link_cap > 0) {
        size_t n = 0;
        while (link != NULL && link[n] != '\0' && n + 1 < link_cap) {
            out_link[n] = link[n];
            n++;
        }
        out_link[n] = '\0';
    }
    return size;
}

#endif
