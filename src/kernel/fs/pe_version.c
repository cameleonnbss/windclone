/* WindClone - ressources de version PE (lot 0.1.964).
 * Lecture du bloc RT_VERSION brut d'un fichier PE (en-tetes, sections,
 * repertoire de ressources), interrogation VS_VERSIONINFO (VS_FIXEDFILEINFO,
 * VarFileInfo/Translation, StringFileInfo) et extraction du nom, de la
 * version et de l'editeur de l'application. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>

#include "vfs.h"
#include "kmalloc.h"
#include "string.h"
#include "pe.h"

#define PE_MAX_FILE (16 * 1024 * 1024)

static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t g32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int pv_ci_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
        if (ca == '\0')
            return 1;
    }
}

static int pv_rsrc_match_name(const uint8_t *root, uint32_t rsize,
                           uint32_t entry_off, const uint16_t *str)
{
    uint32_t noff = g32(root + entry_off) & 0x7FFFFFFFu;
    if (noff + 2 > rsize)
        return 0;
    uint16_t len = g16(root + noff);
    if (noff + 2u + (uint32_t)len * 2u > rsize)
        return 0;
    unsigned i = 0;
    for (; i < len; i++) {
        uint16_t rc = g16(root + noff + 2 + i * 2);
        uint16_t sc = str[i];
        if (sc == 0)
            return 0;
        if (rc >= 'a' && rc <= 'z') rc = (uint16_t)(rc - 32);
        if (sc >= 'a' && sc <= 'z') sc = (uint16_t)(sc - 32);
        if (rc != sc)
            return 0;
    }
    return str[i] == 0;
}

/* Find an entry in the resource directory at `dir_off` (relative to root).
 * `want_dir` selects a subdirectory (1) or a data entry (0). */
static int pv_rsrc_find(const uint8_t *root, uint32_t rsize, uint32_t dir_off,
                     uint32_t id, const uint16_t *str, int want_dir,
                     uint32_t *out_off)
{
    if (dir_off + 16 > rsize)
        return 0;
    uint16_t named = g16(root + dir_off + 12);
    uint16_t ids = g16(root + dir_off + 14);
    uint32_t total = (uint32_t)named + (uint32_t)ids;
    if (total > 4096 || dir_off + 16 + total * 8 > rsize)
        return 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t e = dir_off + 16 + i * 8;
        uint32_t nf = g32(root + e);
        int by_str = (nf >> 31) & 1;
        int match = 0;
        if (str != NULL) {
            if (by_str)
                match = pv_rsrc_match_name(root, rsize, e, str);
        } else if (!by_str) {
            match = ((nf & 0xFFFF) == (id & 0xFFFF));
        }
        if (!match)
            continue;
        uint32_t df = g32(root + e + 4);
        int is_dir = (df >> 31) & 1;
        if (is_dir != want_dir)
            continue;
        uint32_t off = df & 0x7FFFFFFFu;
        if (off >= rsize)
            return 0;
        *out_off = off;
        return 1;
    }
    return 0;
}

/* --- version resource PE et metadonnees d'application (0.1.964) ------- */
#define PE_RT_VERSION 16

struct pe_vs_node {
    uint32_t off, end;
    uint16_t val_len, type;
    uint32_t key_off, key_chars;
    uint32_t val_off, val_bytes;
    uint32_t child_off;
};

static int pe_vs_node(const uint8_t *b, uint32_t size, uint32_t off,
                      struct pe_vs_node *n)
{
    if (off > size || size - off < 6)
        return 0;
    uint32_t len = g16(b + off);
    uint32_t vlen = g16(b + off + 2);
    uint32_t type = g16(b + off + 4);
    if (len < 6 || len > size - off)
        return 0;
    uint32_t end = off + len;
    uint32_t q = off + 6, kc = 0;
    while (q + 2 <= end && g16(b + q) != 0) {
        q += 2;
        kc++;
    }
    if (q + 2 > end)
        return 0;
    uint32_t vo = (q + 2 + 3u) & ~3u;
    if (vo > end)
        return 0;
    uint64_t vb64 = (type == 1) ? (uint64_t)vlen * 2 : (uint64_t)vlen;
    if (vb64 > end - vo)
        return 0;
    uint32_t ch = (uint32_t)((vo + (uint32_t)vb64 + 3u) & ~3u);
    if (ch > end)
        ch = end;
    n->off = off;
    n->end = end;
    n->val_len = (uint16_t)vlen;
    n->type = (uint16_t)type;
    n->key_off = off + 6;
    n->key_chars = kc;
    n->val_off = vo;
    n->val_bytes = (uint32_t)vb64;
    n->child_off = ch;
    return 1;
}

static int pe_vs_key_is(const uint8_t *b, const struct pe_vs_node *n,
                        const char *key)
{
    unsigned i = 0;
    for (; key[i]; i++) {
        if (i >= n->key_chars)
            return 0;
        uint16_t c = g16(b + n->key_off + i * 2);
        if (c >= 'a' && c <= 'z')
            c = (uint16_t)(c - 32);
        char k = key[i];
        if (k >= 'a' && k <= 'z')
            k = (char)(k - 32);
        if (c != (uint8_t)k)
            return 0;
    }
    return i == n->key_chars;
}

static int pe_vs_next(const uint8_t *b, uint32_t size,
                      const struct pe_vs_node *parent, uint32_t *pos,
                      struct pe_vs_node *out)
{
    uint32_t p = *pos;
    while (p + 6 <= parent->end) {
        struct pe_vs_node c;
        if (!pe_vs_node(b, size, p, &c))
            return 0;
        uint32_t np = (c.off + (uint32_t)g16(b + c.off) + 3u) & ~3u;
        if (np <= p)
            return 0;
        *pos = np;
        if (out != NULL)
            *out = c;
        return 1;
    }
    return 0;
}

static int pe_vs_find_child(const uint8_t *b, uint32_t size,
                            const struct pe_vs_node *parent, const char *key,
                            struct pe_vs_node *out)
{
    uint32_t p = parent->child_off;
    struct pe_vs_node c;
    while (pe_vs_next(b, size, parent, &p, &c)) {
        if (pe_vs_key_is(b, &c, key)) {
            *out = c;
            return 1;
        }
    }
    return 0;
}

static int pe_vs_first_child(const uint8_t *b, uint32_t size,
                             const struct pe_vs_node *parent,
                             struct pe_vs_node *out)
{
    uint32_t p = parent->child_off;
    return pe_vs_next(b, size, parent, &p, out);
}

static int pe_vs_split(char *dst, unsigned cap, const char **rest)
{
    const char *s = *rest;
    unsigned i = 0;
    while (*s == '\\' || *s == '/')
        s++;
    if (*s == '\0')
        return 0;
    while (*s && *s != '\\' && *s != '/') {
        if (i + 1 < cap)
            dst[i++] = *s;
        s++;
    }
    dst[i] = '\0';
    *rest = s;
    return 1;
}

int pe_version_block_query(const uint8_t *block, uint32_t size,
                           const char *subblock, uint32_t *off_out,
                           uint32_t *len_out, int *is_string)
{
    if (block == NULL || size < 6)
        return 0;
    struct pe_vs_node root;
    if (!pe_vs_node(block, size, 0, &root))
        return 0;
    if (!pe_vs_key_is(block, &root, "VS_VERSION_INFO"))
        return 0;
    const char *s = subblock ? subblock : "";
    char comp[64];
    while (*s == '\\' || *s == '/')
        s++;
    if (*s == '\0') {
        if (root.val_bytes < 52)
            return 0;
        *off_out = root.val_off;
        *len_out = 52;
        *is_string = 0;
        return 1;
    }
    if (!pe_vs_split(comp, sizeof comp, &s))
        return 0;
    if (pv_ci_eq(comp, "VarFileInfo")) {
        struct pe_vs_node vfi, tr;
        if (!pe_vs_find_child(block, size, &root, "VarFileInfo", &vfi))
            return 0;
        if (!pe_vs_find_child(block, size, &vfi, "Translation", &tr))
            return 0;
        *off_out = tr.val_off;
        *len_out = tr.val_bytes;
        *is_string = 0;
        return 1;
    }
    if (!pv_ci_eq(comp, "StringFileInfo"))
        return 0;
    struct pe_vs_node sfi, table, str;
    if (!pe_vs_find_child(block, size, &root, "StringFileInfo", &sfi))
        return 0;
    if (!pe_vs_split(comp, sizeof comp, &s))
        return 0;
    if (!pe_vs_find_child(block, size, &sfi, comp, &table))
        return 0;
    if (!pe_vs_split(comp, sizeof comp, &s))
        return 0;
    if (!pe_vs_find_child(block, size, &table, comp, &str))
        return 0;
    *off_out = str.val_off;
    *is_string = (str.type == 1) ? 1 : 0;
    if (str.type == 1) {
        uint32_t chars = str.val_len;
        if (chars == 0) {
            uint32_t max = str.val_bytes / 2;
            while (chars < max && g16(block + str.val_off + chars * 2) != 0)
                chars++;
            if (chars < max)
                chars++;
        }
        *len_out = chars;
    } else {
        *len_out = str.val_bytes;
    }
    return 1;
}

static int pe_raw_rva_to_off(const uint8_t *b, uint32_t size,
                             uint32_t sec_off, uint32_t nsec, uint32_t rva,
                             uint32_t *off_out)
{
    for (uint32_t i = 0; i < nsec; i++) {
        uint32_t h = sec_off + i * 40;
        if (h + 40 > size)
            return 0;
        uint32_t va = g32(b + h + 12);
        uint32_t vsz = g32(b + h + 8);
        uint32_t rawsz = g32(b + h + 16);
        uint32_t rawptr = g32(b + h + 20);
        uint32_t span = vsz > rawsz ? vsz : rawsz;
        if (rva >= va && rva < va + span) {
            uint32_t delta = rva - va;
            if (delta >= rawsz || rawptr > size || delta > size - rawptr)
                return 0;
            *off_out = rawptr + delta;
            return 1;
        }
    }
    return 0;
}

static int rsrc_first_dir(const uint8_t *root, uint32_t rsize,
                          uint32_t dir_off, uint32_t *out)
{
    if (dir_off + 16 > rsize)
        return 0;
    uint32_t total = (uint32_t)g16(root + dir_off + 12) +
                     (uint32_t)g16(root + dir_off + 14);
    if (total > 4096 || dir_off + 16 + total * 8 > rsize)
        return 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t df = g32(root + dir_off + 16 + i * 8 + 4);
        if (!(df >> 31))
            continue;
        uint32_t off = df & 0x7FFFFFFFu;
        if (off >= rsize)
            return 0;
        *out = off;
        return 1;
    }
    return 0;
}

static int rsrc_first_data(const uint8_t *root, uint32_t rsize,
                           uint32_t dir_off, uint32_t *out)
{
    if (dir_off + 16 > rsize)
        return 0;
    uint32_t total = (uint32_t)g16(root + dir_off + 12) +
                     (uint32_t)g16(root + dir_off + 14);
    if (total > 4096 || dir_off + 16 + total * 8 > rsize)
        return 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t df = g32(root + dir_off + 16 + i * 8 + 4);
        if ((df >> 31) != 0)
            continue;
        uint32_t off = df & 0x7FFFFFFFu;
        if (off >= rsize)
            return 0;
        *out = off;
        return 1;
    }
    return 0;
}

int pe_file_version_resource(const char *path, uint8_t **data_out,
                             uint32_t *size_out)
{
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return 0;
    int64_t sz = vfs_size((int)fd);
    if (sz <= 0 || sz > PE_MAX_FILE) {
        vfs_close((int)fd);
        return 0;
    }
    uint8_t *f = (uint8_t *)kmalloc((size_t)sz);
    if (f == NULL) {
        vfs_close((int)fd);
        return 0;
    }
    int64_t got = 0;
    while (got < sz) {
        int64_t r = vfs_read((int)fd, f + got, (uint64_t)(sz - got));
        if (r <= 0)
            break;
        got += r;
    }
    vfs_close((int)fd);
    uint32_t fsz = (uint32_t)sz;
    if (got != sz || fsz < 0x40 || g16(f) != 0x5A4D) {
        kfree(f);
        return 0;
    }
    uint32_t pe = g32(f + 0x3c);
    if (pe > fsz || fsz - pe < 24 || g32(f + pe) != 0x00004550) {
        kfree(f);
        return 0;
    }
    uint32_t coff = pe + 4;
    uint32_t nsec = g16(f + coff + 2);
    uint32_t optsz = g16(f + coff + 16);
    uint32_t opt = coff + 20;
    if (nsec > 96 || opt > fsz || fsz - opt < 112 || optsz > fsz - opt ||
        g16(f + opt) != 0x20b) {
        kfree(f);
        return 0;
    }
    uint32_t dd = opt + 112 + 2 * 8;
    if (dd + 8 > opt + optsz) {
        kfree(f);
        return 0;
    }
    uint32_t rrva = g32(f + dd), rsz = g32(f + dd + 4);
    uint32_t roff = 0, sec_off = opt + optsz;
    if (rrva == 0 || rsz < 16 ||
        !pe_raw_rva_to_off(f, fsz, sec_off, nsec, rrva, &roff) ||
        roff > fsz || rsz > fsz - roff) {
        kfree(f);
        return 0;
    }
    const uint8_t *root = f + roff;
    uint32_t type_off = 0, name_off = 0, lang_off = 0;
    if (!pv_rsrc_find(root, rsz, 0, PE_RT_VERSION, NULL, 1, &type_off) ||
        !rsrc_first_dir(root, rsz, type_off, &name_off) ||
        !rsrc_first_data(root, rsz, name_off, &lang_off)) {
        kfree(f);
        return 0;
    }
    uint32_t drva = g32(root + lang_off), dsz = g32(root + lang_off + 4);
    uint32_t doff = 0;
    if (dsz < 6 || dsz > PE_MAX_FILE ||
        !pe_raw_rva_to_off(f, fsz, sec_off, nsec, drva, &doff) ||
        doff > fsz || dsz > fsz - doff) {
        kfree(f);
        return 0;
    }
    uint8_t *out = (uint8_t *)kmalloc(dsz);
    if (out == NULL) {
        kfree(f);
        return 0;
    }
    memcpy(out, f + doff, dsz);
    kfree(f);
    *data_out = out;
    *size_out = dsz;
    return 1;
}

static void pe_vs_copy_str(const uint8_t *b, const struct pe_vs_node *n,
                           char *dst, unsigned cap)
{
    unsigned k = 0;
    if (cap == 0)
        return;
    if (n != NULL && n->type == 1) {
        uint32_t max = n->val_bytes / 2;
        for (uint32_t i = 0; i < max && k + 1 < cap; i++) {
            uint16_t c = g16(b + n->val_off + i * 2);
            if (c == 0)
                break;
            dst[k++] = (c < 0x80) ? (char)c : '?';
        }
    }
    dst[k] = '\0';
}

int pe_read_app_version(const char *path, struct pe_app_version *out)
{
    if (out == NULL)
        return 0;
    memset(out, 0, sizeof *out);
    uint8_t *block = NULL;
    uint32_t size = 0;
    if (!pe_file_version_resource(path, &block, &size))
        return 0;
    struct pe_vs_node root;
    if (!pe_vs_node(block, size, 0, &root) ||
        !pe_vs_key_is(block, &root, "VS_VERSION_INFO")) {
        kfree(block);
        return 0;
    }
    out->found = 1;
    struct pe_vs_node sfi, table;
    if (pe_vs_find_child(block, size, &root, "StringFileInfo", &sfi) &&
        pe_vs_first_child(block, size, &sfi, &table)) {
        struct pe_vs_node n;
        pe_vs_copy_str(block, pe_vs_find_child(block, size, &table, "ProductName", &n) ? &n : NULL, out->product, sizeof out->product);
        pe_vs_copy_str(block, pe_vs_find_child(block, size, &table, "FileVersion", &n) ? &n : NULL, out->version, sizeof out->version);
        pe_vs_copy_str(block, pe_vs_find_child(block, size, &table, "CompanyName", &n) ? &n : NULL, out->publisher, sizeof out->publisher);
        pe_vs_copy_str(block, pe_vs_find_child(block, size, &table, "FileDescription", &n) ? &n : NULL, out->description, sizeof out->description);
    }
    if (out->version[0] == '\0' && root.val_bytes >= 52 &&
        g32(block + root.val_off) == 0xFEEF04BDu) {
        uint32_t ms = g32(block + root.val_off + 8);
        uint32_t ls = g32(block + root.val_off + 12);
        char *v = out->version;
        unsigned cap = sizeof out->version;
        unsigned p = 0;
        uint32_t parts[4] = { ms >> 16, ms & 0xFFFF, ls >> 16, ls & 0xFFFF };
        for (int i = 0; i < 4 && p + 1 < cap; i++) {
            char t[8];
            unsigned tn = 0;
            uint32_t x = parts[i];
            if (x == 0) t[tn++] = '0';
            while (x > 0 && tn < sizeof t) {
                t[tn++] = (char)('0' + x % 10);
                x /= 10;
            }
            if (i > 0 && p + 1 < cap)
                v[p++] = '.';
            while (tn > 0 && p + 1 < cap)
                v[p++] = t[--tn];
        }
        v[p] = '\0';
    }
    kfree(block);
    return 1;
}

