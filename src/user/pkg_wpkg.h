/* WindClone — .wpkg package manager core for /bin/pkg (0.1.901).
 *
 * A .wpkg file is a real ZIP archive (made with /bin/zip, read with the same
 * central-directory reader and miniz DEFLATE engine as /bin/unzip):
 *   control       name, version, description and depends lines
 *   data/PATH...  files installed to /PATH
 *
 * The installed database is a directory, one text record per package:
 *   /var/lib/pkg/installed/<name>
 * The local repository is /var/lib/pkg/repo (a folder of .wpkg files and an
 * index named index or wpkg.index, header "wpkg-index-v1"), cached by
 * `pkg update` in /var/lib/pkg/lists/wpkg.index.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PKG_WPKG_H
#define WINDCLONE_PKG_WPKG_H

#include "gzip_core.h"

#define WPKG_DB_DIR           "/var/lib/pkg/installed"
#define WPKG_LISTS_DIR        "/var/lib/pkg/lists"
#define WPKG_LIST_FILE        WPKG_LISTS_DIR "/wpkg.index"
#define WPKG_REPO_ROOT        "/var/lib/pkg/repo"
#define WPKG_REPO_INDEX       "/var/lib/pkg/repo/index"
#define WPKG_REPO_INDEX2      "/var/lib/pkg/repo/wpkg.index"
#define WPKG_NAME_MAX         32
#define WPKG_VER_MAX          24
#define WPKG_DESC_MAX         96
#define WPKG_PATH_MAX         96
#define WPKG_FILENAME_MAX     80
#define WPKG_DEP_MAX          12
#define WPKG_FILE_MAX         32
#define WPKG_REC_MAX          16
#define WPKG_CAND_MAX         24
#define WPKG_ENT_MAX          64
#define WPKG_ENTRY_NAME_MAX   112
#define WPKG_ARCHIVE_MAX      (512UL * 1024UL)
#define WPKG_OUT_MAX          (128UL * 1024UL)
#define WPKG_INDEX_MAX        16384

struct wpkg_dep {
    char name[WPKG_NAME_MAX];
    char op[3];
    char ver[WPKG_VER_MAX];
};

struct wpkg_meta {
    char name[WPKG_NAME_MAX];
    char version[WPKG_VER_MAX];
    char description[WPKG_DESC_MAX];
    int ndeps;
    struct wpkg_dep deps[WPKG_DEP_MAX];
};

struct wpkg_rec {
    char name[WPKG_NAME_MAX];
    char version[WPKG_VER_MAX];
    char description[WPKG_DESC_MAX];
    int ndeps;
    struct wpkg_dep deps[WPKG_DEP_MAX];
    int nfiles;
    char files[WPKG_FILE_MAX][WPKG_PATH_MAX];
};

struct wpkg_db {
    int count;
    struct wpkg_rec rec[WPKG_REC_MAX];
};

struct wpkg_cand {
    char name[WPKG_NAME_MAX];
    char version[WPKG_VER_MAX];
    char filename[WPKG_FILENAME_MAX];
    char description[WPKG_DESC_MAX];
};

struct wpkg_zent {
    char name[WPKG_ENTRY_NAME_MAX];
    unsigned method;
    unsigned flags;
    unsigned long crc;
    unsigned long csize;
    unsigned long usize;
    unsigned long lho;
    unsigned mode;
};

static unsigned char wpkg_zbuf[WPKG_ARCHIVE_MAX];
static unsigned char wpkg_obuf[WPKG_OUT_MAX];
static char wpkg_cbuf[8192];
static char wpkg_tbuf[WPKG_INDEX_MAX];
static char wpkg_written[WPKG_FILE_MAX][WPKG_PATH_MAX];
static int wpkg_nwritten;
static struct wpkg_zent wpkg_ents[WPKG_ENT_MAX];
static int wpkg_nents;
static unsigned long wpkg_zlen;
static struct wpkg_cand wpkg_cands[WPKG_CAND_MAX];
static int wpkg_ncands;
static struct wpkg_db wpkg_db;
static struct wcpkg_db wpkg_olddb;

/* --- small string helpers ---------------------------------------------- */
static int wpkg_ends(const char *s, const char *suf)
{
    unsigned long l = wc_strlen(s), sl = wc_strlen(suf);
    if (sl > l) return 0;
    return wc_streq(s + l - sl, suf);
}

static void wpkg_copyz(char *dst, unsigned long cap, const char *src)
{
    unsigned long i = 0;
    if (cap == 0) return;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int wpkg_lower_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int wpkg_name_ok(const char *s)
{
    unsigned long i;
    if (!s || !s[0] || wc_strlen(s) >= WPKG_NAME_MAX) return 0;
    if (s[0] == '-' || s[0] == '.') return 0;
    for (i = 0; s[i]; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
              c == '+'))
            return 0;
    }
    return 1;
}

static int wpkg_ver_ok(const char *s)
{
    unsigned long i;
    if (!s || !s[0] || wc_strlen(s) >= WPKG_VER_MAX) return 0;
    for (i = 0; s[i]; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ||
              c == '+' || c == '~'))
            return 0;
    }
    return 1;
}

static int wpkg_path_ok(const char *s)
{
    unsigned long i = 0;
    if (!s || !s[0] || wc_strlen(s) >= WPKG_PATH_MAX) return 0;
    if (s[0] == '/') return 0;
    while (s[i]) {
        unsigned long j = i;
        while (s[j] && s[j] != '/') j++;
        unsigned long clen = j - i;
        if (clen == 0) return 0;
        if (clen == 1 && s[i] == '.') return 0;
        if (clen == 2 && s[i] == '.' && s[i + 1] == '.') return 0;
        for (unsigned long k = i; k < j; k++) {
            char c = s[k];
            if (c < 0x21 || c > 0x7e || c == '\\') return 0;
        }
        i = j;
        if (s[i] == '/') i++;
    }
    return 1;
}

static int wpkg_filename_ok(const char *s)
{
    unsigned long i;
    if (!s || !s[0] || wc_strlen(s) >= WPKG_FILENAME_MAX) return 0;
    if (s[0] == '/') return 0;
    for (i = 0; s[i]; i++) {
        char c = s[i];
        if (c < 0x21 || c > 0x7e || c == '\\') return 0;
        if (c == '.' && s[i + 1] == '.') return 0;
    }
    return 1;
}

static void wpkg_append(char *buf, unsigned long cap, unsigned long *p, const char *s)
{
    while (*s && *p + 1 < cap) buf[(*p)++] = *s++;
}

static void wpkg_append_ch(char *buf, unsigned long cap, unsigned long *p, char c)
{
    if (*p + 1 < cap) buf[(*p)++] = c;
}

/* --- version constraints ------------------------------------------------ */
static int wpkg_ver_satisfies(const char *installed, const struct wpkg_dep *d)
{
    int c;
    if (!d->op[0]) return 1;
    c = up_vercmp(installed, d->ver);
    if (wc_streq(d->op, ">=")) return c >= 0;
    if (wc_streq(d->op, ">")) return c > 0;
    if (wc_streq(d->op, "<=")) return c <= 0;
    if (wc_streq(d->op, "<")) return c < 0;
    if (wc_streq(d->op, "=") || wc_streq(d->op, "==")) return c == 0;
    return 0;
}

/* Add one dependency term (name, name>=1.2.3 or name (>= 1.2.3)). Returns 0
 * when the term is valid and takes a whole token sequence; *used is updated. */
static int wpkg_add_dep(struct wpkg_meta *m, const char *s, unsigned long len,
                        unsigned long *used)
{
    unsigned long i = 0;
    struct wpkg_dep d;
    d.name[0] = d.op[0] = d.ver[0] = '\0';
    while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == ',')) i++;
    unsigned long ns = i;
    while (i < len) {
        char c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
            c == '+')
            i++;
        else
            break;
    }
    if (i == ns || i - ns >= WPKG_NAME_MAX) return -1;
    {
        char tmp[WPKG_NAME_MAX];
        for (unsigned long k = 0; k < i - ns; k++) tmp[k] = s[ns + k];
        tmp[i - ns] = '\0';
        if (!wpkg_name_ok(tmp)) return -1;
        wpkg_copyz(d.name, sizeof d.name, tmp);
    }
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    int paren = 0;
    if (i < len && s[i] == '(') { paren = 1; i++; while (i < len && (s[i] == ' ' || s[i] == '\t')) i++; }
    if (i < len && (s[i] == '>' || s[i] == '<' || s[i] == '=' || s[i] == '!')) {
        char a = s[i++];
        if (a == '!') {
            if (i >= len || s[i] != '=') return -1;
            i++;
            wpkg_copyz(d.op, sizeof d.op, "!=");
        } else if (i < len && s[i] == '=') {
            d.op[0] = a; d.op[1] = '='; d.op[2] = '\0'; i++;
        } else if (a == '=') {
            wpkg_copyz(d.op, sizeof d.op, "=");
        } else {
            d.op[0] = a; d.op[1] = '\0';
        }
        while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
        unsigned long vs = i;
        while (i < len && s[i] != ' ' && s[i] != '\t' && s[i] != ',' &&
               s[i] != ')')
            i++;
        if (i == vs || i - vs >= WPKG_VER_MAX) return -1;
        for (unsigned long k = 0; k < i - vs; k++) d.ver[k] = s[vs + k];
        d.ver[i - vs] = '\0';
        if (!wpkg_ver_ok(d.ver)) return -1;
    } else if (paren) {
        return -1;
    }
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    if (paren) {
        if (i >= len || s[i] != ')') return -1;
        i++;
    }
    if (m->ndeps >= WPKG_DEP_MAX) return -1;
    m->deps[m->ndeps++] = d;
    *used = i;
    return 0;
}

static int wpkg_parse_dep_list(struct wpkg_meta *m, const char *s, unsigned long len)
{
    unsigned long p = 0;
    while (p < len) {
        while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == ',' ||
                           s[p] == '\r' || s[p] == '\n'))
            p++;
        if (p >= len) break;
        unsigned long used = 0;
        if (wpkg_add_dep(m, s + p, len - p, &used) != 0) return -1;
        if (used == 0) return -1;
        p += used;
    }
    return 0;
}

/* --- control file ------------------------------------------------------- */
static void wpkg_meta_init(struct wpkg_meta *m)
{
    unsigned long n = sizeof *m;
    unsigned char *p = (unsigned char *)m;
    for (unsigned long i = 0; i < n; i++) p[i] = 0;
}

static int wpkg_parse_control(const char *buf, unsigned long len,
                              struct wpkg_meta *m, char *why, int whycap)
{
    unsigned long p = 0;
    wpkg_meta_init(m);
    while (p < len) {
        unsigned long e = p;
        while (e < len && buf[e] != '\n') e++;
        unsigned long llen = e - p;
        if (llen > 0 && buf[p + llen - 1] == '\r') llen--;
        if (llen > 0 && buf[p] != '#' && buf[p] != ' ' && buf[p] != '\t') {
            unsigned long c = 0;
            while (c < llen && buf[p + c] != ':') c++;
            if (c >= llen) {
                wpkg_copyz(why, (unsigned long)whycap, "control: missing ':'");
                return -1;
            }
            char key[24];
            unsigned long kl = c;
            while (kl > 0 && (buf[p + kl - 1] == ' ' || buf[p + kl - 1] == '\t')) kl--;
            if (kl >= sizeof key) {
                wpkg_copyz(why, (unsigned long)whycap, "control: key too long");
                return -1;
            }
            for (unsigned long k = 0; k < kl; k++) key[k] = buf[p + k];
            key[kl] = '\0';
            unsigned long v = c + 1;
            while (v < llen && (buf[p + v] == ' ' || buf[p + v] == '\t')) v++;
            const char *val = buf + p + v;
            unsigned long vlen = llen - v;
            if (wpkg_lower_eq(key, "name")) {
                if (vlen >= WPKG_NAME_MAX) { wpkg_copyz(why, (unsigned long)whycap, "name too long"); return -1; }
                for (unsigned long k = 0; k < vlen; k++) m->name[k] = val[k];
                m->name[vlen] = '\0';
            } else if (wpkg_lower_eq(key, "version")) {
                if (vlen >= WPKG_VER_MAX) { wpkg_copyz(why, (unsigned long)whycap, "version too long"); return -1; }
                for (unsigned long k = 0; k < vlen; k++) m->version[k] = val[k];
                m->version[vlen] = '\0';
            } else if (wpkg_lower_eq(key, "description")) {
                if (vlen >= WPKG_DESC_MAX) vlen = WPKG_DESC_MAX - 1;
                for (unsigned long k = 0; k < vlen; k++) m->description[k] = val[k];
                m->description[vlen] = '\0';
            } else if (wpkg_lower_eq(key, "depends") ||
                       wpkg_lower_eq(key, "dependencies")) {
                if (wpkg_parse_dep_list(m, val, vlen) != 0) {
                    wpkg_copyz(why, (unsigned long)whycap, "bad dependency list");
                    return -1;
                }
            }
        }
        p = (e < len) ? e + 1 : len;
    }
    if (!wpkg_name_ok(m->name)) { wpkg_copyz(why, (unsigned long)whycap, "missing or bad name"); return -1; }
    if (!wpkg_ver_ok(m->version)) { wpkg_copyz(why, (unsigned long)whycap, "missing or bad version"); return -1; }
    return 0;
}

/* --- ZIP reader (same central directory + DEFLATE engine as unzip) ------ */
static unsigned wpkg_le16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned long wpkg_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static int wpkg_read_file(const char *path, char *buf, unsigned long cap,
                          unsigned long *outlen)
{
    long fd = wc_open(path);
    unsigned long n = 0;
    if (fd < 0) return -1;
    for (;;) {
        if (n >= cap) {
            char probe;
            long r = wc_read(fd, &probe, 1);
            wc_close(fd);
            return r > 0 ? -2 : -1;
        }
        long r = wc_read(fd, buf + n, cap - n);
        if (r < 0) { wc_close(fd); return -1; }
        if (r == 0) break;
        n += (unsigned long)r;
    }
    wc_close(fd);
    *outlen = n;
    return 0;
}

static int wpkg_zip_load(const char *path, char *why, int whycap)
{
    unsigned long got = 0;
    int r = wpkg_read_file(path, (char *)wpkg_zbuf, WPKG_ARCHIVE_MAX, &got);
    if (r == -2) {
        wpkg_copyz(why, (unsigned long)whycap, "archive larger than 512 KiB");
        return -1;
    }
    if (r != 0) {
        wpkg_copyz(why, (unsigned long)whycap, "cannot read archive");
        return -1;
    }
    wpkg_zlen = got;
    wpkg_nents = 0;
    if (got < 22) {
        wpkg_copyz(why, (unsigned long)whycap, "not a zip archive");
        return -1;
    }
    unsigned long lowest = got > 65557UL ? got - 65557UL : 0;
    unsigned long eocd = 0;
    int found = 0;
    for (unsigned long pos = got - 22UL + 1UL; pos > lowest; pos--) {
        unsigned long p = pos - 1UL;
        if (wpkg_zbuf[p] == 'P' && wpkg_zbuf[p + 1] == 'K' &&
            wpkg_zbuf[p + 2] == 5 && wpkg_zbuf[p + 3] == 6) {
            eocd = p; found = 1; break;
        }
    }
    if (!found) {
        wpkg_copyz(why, (unsigned long)whycap, "no zip end of central directory");
        return -1;
    }
    unsigned count = wpkg_le16(wpkg_zbuf + eocd + 10);
    unsigned long cd_size = wpkg_le32(wpkg_zbuf + eocd + 12);
    unsigned long cd_off = wpkg_le32(wpkg_zbuf + eocd + 16);
    if (cd_off > got || cd_size > got - cd_off || count > WPKG_ENT_MAX) {
        wpkg_copyz(why, (unsigned long)whycap, "bad central directory");
        return -1;
    }
    unsigned long off = cd_off;
    for (unsigned idx = 0; idx < count; idx++) {
        if (off + 46 > got || wpkg_zbuf[off] != 'P' || wpkg_zbuf[off + 1] != 'K' ||
            wpkg_zbuf[off + 2] != 1 || wpkg_zbuf[off + 3] != 2) {
            wpkg_copyz(why, (unsigned long)whycap, "bad central directory entry");
            return -1;
        }
        struct wpkg_zent *e = &wpkg_ents[idx];
        e->flags = wpkg_le16(wpkg_zbuf + off + 8);
        e->method = wpkg_le16(wpkg_zbuf + off + 10);
        e->crc = wpkg_le32(wpkg_zbuf + off + 16);
        e->csize = wpkg_le32(wpkg_zbuf + off + 20);
        e->usize = wpkg_le32(wpkg_zbuf + off + 24);
        unsigned nlen = wpkg_le16(wpkg_zbuf + off + 28);
        unsigned elen = wpkg_le16(wpkg_zbuf + off + 30);
        unsigned clen = wpkg_le16(wpkg_zbuf + off + 32);
        unsigned long eattr = wpkg_le32(wpkg_zbuf + off + 38);
        e->lho = wpkg_le32(wpkg_zbuf + off + 42);
        e->mode = (unsigned)((eattr >> 16) & 0777UL);
        if (off + 46UL + nlen + elen + clen > got || nlen == 0 ||
            nlen >= WPKG_ENTRY_NAME_MAX) {
            wpkg_copyz(why, (unsigned long)whycap, "bad entry name length");
            return -1;
        }
        const unsigned char *namep = wpkg_zbuf + off + 46;
        for (unsigned k = 0; k < nlen; k++) {
            unsigned char c = namep[k];
            if (c < 0x20 || c > 0x7e || c == '\\') {
                wpkg_copyz(why, (unsigned long)whycap, "unsafe entry name");
                return -1;
            }
            e->name[k] = (char)c;
        }
        e->name[nlen] = '\0';
        if (e->name[0] == '/') {
            wpkg_copyz(why, (unsigned long)whycap, "absolute entry name refused");
            return -1;
        }
        if (e->method != 0 && e->method != 8) {
            wpkg_copyz(why, (unsigned long)whycap, "unsupported compression method");
            return -1;
        }
        off += 46UL + nlen + elen + clen;
    }
    wpkg_nents = (int)count;
    return 0;
}

static int wpkg_zip_find(const char *name)
{
    for (int i = 0; i < wpkg_nents; i++)
        if (wc_streq(wpkg_ents[i].name, name)) return i;
    return -1;
}

static int wpkg_zip_extract(int idx, unsigned char *out, unsigned long cap,
                            unsigned long *outlen, char *why, int whycap)
{
    if (idx < 0 || idx >= wpkg_nents) return -1;
    struct wpkg_zent *e = &wpkg_ents[idx];
    unsigned long p = e->lho;
    if (p + 30 > wpkg_zlen || wpkg_zbuf[p] != 'P' || wpkg_zbuf[p + 1] != 'K' ||
        wpkg_zbuf[p + 2] != 3 || wpkg_zbuf[p + 3] != 4) {
        wpkg_copyz(why, (unsigned long)whycap, "bad local header");
        return -1;
    }
    unsigned nlen = wpkg_le16(wpkg_zbuf + p + 26);
    unsigned elen = wpkg_le16(wpkg_zbuf + p + 28);
    unsigned long data = p + 30UL + nlen + elen;
    if (data > wpkg_zlen || e->csize > wpkg_zlen - data) {
        wpkg_copyz(why, (unsigned long)whycap, "truncated entry data");
        return -1;
    }
    unsigned long got = 0;
    if (e->method == 0) {
        if (e->usize > cap || e->csize != e->usize) {
            wpkg_copyz(why, (unsigned long)whycap, "stored entry too large");
            return -1;
        }
        for (unsigned long i = 0; i < e->usize; i++) out[i] = wpkg_zbuf[data + i];
        got = e->usize;
    } else {
        if (e->usize > cap) {
            wpkg_copyz(why, (unsigned long)whycap, "entry too large for buffer");
            return -1;
        }
        unsigned long consumed = 0;
        if (wc_miniz_inflate(wpkg_zbuf + data, e->csize, out, cap, &got,
                             &consumed) != 0 || got != e->usize) {
            wpkg_copyz(why, (unsigned long)whycap, "corrupt deflate stream");
            return -1;
        }
    }
    if (gz_crc32(out, got) != e->crc) {
        wpkg_copyz(why, (unsigned long)whycap, "CRC mismatch");
        return -1;
    }
    *outlen = got;
    return 0;
}

static int wpkg_zip_meta(struct wpkg_meta *m, char *why, int whycap)
{
    int ci = wpkg_zip_find("control");
    if (ci < 0) {
        wpkg_copyz(why, (unsigned long)whycap, "missing control file");
        return -1;
    }
    unsigned long clen = 0;
    if (wpkg_zip_extract(ci, (unsigned char *)wpkg_cbuf, sizeof wpkg_cbuf - 1,
                         &clen, why, whycap) != 0)
        return -1;
    wpkg_cbuf[clen] = '\0';
    return wpkg_parse_control(wpkg_cbuf, clen, m, why, whycap);
}

static int wpkg_read_meta_path(const char *path, struct wpkg_meta *m,
                               char *why, int whycap)
{
    if (wpkg_zip_load(path, why, whycap) != 0) return -1;
    return wpkg_zip_meta(m, why, whycap);
}

/* --- installed database (/var/lib/pkg/installed/<name>) ----------------- */
static void wpkg_rec_clear(struct wpkg_rec *r)
{
    unsigned long n = sizeof *r;
    unsigned char *p = (unsigned char *)r;
    for (unsigned long i = 0; i < n; i++) p[i] = 0;
}

static int wpkg_rec_parse(const char *buf, unsigned long len, struct wpkg_rec *r)
{
    unsigned long p = 0;
    wpkg_rec_clear(r);
    while (p < len) {
        unsigned long e = p;
        while (e < len && buf[e] != '\n') e++;
        unsigned long llen = e - p;
        if (llen > 0 && buf[p + llen - 1] == '\r') llen--;
        if (llen > 0) {
            unsigned long c = 0;
            while (c < llen && buf[p + c] != ':') c++;
            if (c < llen) {
                char key[24];
                if (c >= sizeof key) c = sizeof key - 1;
                for (unsigned long k = 0; k < c; k++) key[k] = buf[p + k];
                key[c] = '\0';
                unsigned long v = c + 1;
                while (v < llen && (buf[p + v] == ' ' || buf[p + v] == '\t')) v++;
                const char *val = buf + p + v;
                unsigned long vlen = llen - v;
                if (wpkg_lower_eq(key, "name")) {
                    if (vlen < WPKG_NAME_MAX) {
                        for (unsigned long k = 0; k < vlen; k++) r->name[k] = val[k];
                        r->name[vlen] = '\0';
                    }
                } else if (wpkg_lower_eq(key, "version")) {
                    if (vlen < WPKG_VER_MAX) {
                        for (unsigned long k = 0; k < vlen; k++) r->version[k] = val[k];
                        r->version[vlen] = '\0';
                    }
                } else if (wpkg_lower_eq(key, "description")) {
                    if (vlen >= WPKG_DESC_MAX) vlen = WPKG_DESC_MAX - 1;
                    for (unsigned long k = 0; k < vlen; k++) r->description[k] = val[k];
                    r->description[vlen] = '\0';
                } else if (wpkg_lower_eq(key, "dep")) {
                    struct wpkg_meta tmp;
                    wpkg_meta_init(&tmp);
                    if (wpkg_parse_dep_list(&tmp, val, vlen) == 0) {
                        for (int d = 0; d < tmp.ndeps && r->ndeps < WPKG_DEP_MAX; d++)
                            r->deps[r->ndeps++] = tmp.deps[d];
                    }
                } else if (wpkg_lower_eq(key, "file")) {
                    if (vlen > 0 && vlen < WPKG_PATH_MAX && r->nfiles < WPKG_FILE_MAX) {
                        char path[WPKG_PATH_MAX];
                        for (unsigned long k = 0; k < vlen; k++) path[k] = val[k];
                        path[vlen] = '\0';
                        if (wpkg_path_ok(path))
                            wpkg_copyz(r->files[r->nfiles++], WPKG_PATH_MAX, path);
                    }
                }
            }
        }
        p = (e < len) ? e + 1 : len;
    }
    return (wpkg_name_ok(r->name) && wpkg_ver_ok(r->version)) ? 0 : -1;
}

static int wpkg_db_find(const char *name)
{
    for (int i = 0; i < wpkg_db.count; i++)
        if (wc_streq(wpkg_db.rec[i].name, name)) return i;
    return -1;
}

static void wpkg_db_load(void)
{
    wpkg_db.count = 0;
    for (unsigned long i = 0; ; i++) {
        struct wc_dirent de;
        if (wc_readdir(WPKG_DB_DIR, i, &de) != 0) break;
        if (de.flags & WC_ENTRY_DIR) continue;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || de.name[0] == '.') continue;
        if (wpkg_db.count >= WPKG_REC_MAX) break;
        char path[WPKG_PATH_MAX];
        ut_join(path, sizeof path, WPKG_DB_DIR, de.name);
        unsigned long n = 0;
        if (wpkg_read_file(path, wpkg_tbuf, WPKG_INDEX_MAX, &n) != 0) continue;
        struct wpkg_rec rec;
        if (wpkg_rec_parse(wpkg_tbuf, n, &rec) == 0) {
            if (!wc_streq(rec.name, de.name)) continue;
            wpkg_db.rec[wpkg_db.count++] = rec;
        }
    }
}

static int wpkg_db_write_all(const char *path, const char *buf, unsigned long len)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    if (ut_write_all(fd, buf, (int)len) != 0) { wc_close(fd); return -1; }
    wc_close(fd);
    (void)wc_chmod(path, 0644);
    return 0;
}

static int wpkg_db_save_rec(const struct wpkg_rec *r)
{
    unsigned long p = 0;
    if (ut_mkdir_p(WPKG_DB_DIR) != 0) return -1;
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "name: ");
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->name);
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "\nversion: ");
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->version);
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "\ndescription: ");
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->description);
    wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, '\n');
    for (int d = 0; d < r->ndeps; d++) {
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "dep: ");
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->deps[d].name);
        if (r->deps[d].op[0]) {
            wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, ' ');
            wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->deps[d].op);
            wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, ' ');
            wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->deps[d].ver);
        }
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, '\n');
    }
    for (int f = 0; f < r->nfiles; f++) {
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "file: ");
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, r->files[f]);
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, '\n');
    }
    char path[WPKG_PATH_MAX];
    ut_join(path, sizeof path, WPKG_DB_DIR, r->name);
    return wpkg_db_write_all(path, wpkg_tbuf, p);
}

static int wpkg_db_delete_entry(const char *name)
{
    char path[WPKG_PATH_MAX];
    ut_join(path, sizeof path, WPKG_DB_DIR, name);
    return wc_unlink(path) == 0 ? 0 : -1;
}

/* --- repository index and candidates ------------------------------------ */
static void wpkg_cands_clear(void)
{
    wpkg_ncands = 0;
}

static int wpkg_cand_add(const char *name, const char *version,
                         const char *filename, const char *description)
{
    if (!wpkg_name_ok(name) || !wpkg_ver_ok(version) ||
        !wpkg_filename_ok(filename))
        return -1;
    int idx = -1;
    for (int i = 0; i < wpkg_ncands; i++)
        if (wc_streq(wpkg_cands[i].name, name)) { idx = i; break; }
    if (idx >= 0) {
        if (up_vercmp(version, wpkg_cands[idx].version) <= 0) return 0;
    } else {
        if (wpkg_ncands >= WPKG_CAND_MAX) return -1;
        idx = wpkg_ncands++;
    }
    wpkg_copyz(wpkg_cands[idx].name, WPKG_NAME_MAX, name);
    wpkg_copyz(wpkg_cands[idx].version, WPKG_VER_MAX, version);
    wpkg_copyz(wpkg_cands[idx].filename, WPKG_FILENAME_MAX, filename);
    wpkg_copyz(wpkg_cands[idx].description, WPKG_DESC_MAX, description);
    return 0;
}

static int wpkg_cand_find(const char *name)
{
    for (int i = 0; i < wpkg_ncands; i++)
        if (wc_streq(wpkg_cands[i].name, name)) return i;
    return -1;
}

static int wpkg_parse_index(const char *buf, unsigned long len)
{
    unsigned long p = 0;
    int saw_header = 0;
    wpkg_cands_clear();
    while (p < len) {
        unsigned long e = p;
        while (e < len && buf[e] != '\n') e++;
        unsigned long l = e - p;
        if (l > 0 && buf[p + l - 1] == '\r') l--;
        if (l > 0 && buf[p] != '#') {
            if (!saw_header) {
                if (l != 13 || l > 13) {
                    wpkg_cands_clear();
                    return -1;
                }
                char h[16];
                for (unsigned long k = 0; k < l; k++) h[k] = buf[p + k];
                h[l] = '\0';
                if (!wc_streq(h, "wpkg-index-v1")) { wpkg_cands_clear(); return -1; }
                saw_header = 1;
            } else {
                /* header-like repo line is ignored */
                if (l > 5 && buf[p] == 'r' && buf[p + 1] == 'e' &&
                    buf[p + 2] == 'p' && buf[p + 3] == 'o' && buf[p + 4] == ':') {
                    /* skip */
                } else {
                    unsigned long i = p, end = p + l;
                    char name[WPKG_NAME_MAX], ver[WPKG_VER_MAX], fn[WPKG_FILENAME_MAX];
                    unsigned long s = i;
                    while (i < end && buf[i] != ' ' && buf[i] != '\t') i++;
                    if (i <= s || i - s >= sizeof name) { wpkg_cands_clear(); return -1; }
                    for (unsigned long k = 0; k < i - s; k++) name[k] = buf[s + k];
                    name[i - s] = '\0';
                    while (i < end && (buf[i] == ' ' || buf[i] == '\t')) i++;
                    s = i;
                    while (i < end && buf[i] != ' ' && buf[i] != '\t') i++;
                    if (i <= s || i - s >= sizeof ver) { wpkg_cands_clear(); return -1; }
                    for (unsigned long k = 0; k < i - s; k++) ver[k] = buf[s + k];
                    ver[i - s] = '\0';
                    while (i < end && (buf[i] == ' ' || buf[i] == '\t')) i++;
                    s = i;
                    while (i < end && buf[i] != ' ' && buf[i] != '\t') i++;
                    if (i <= s || i - s >= sizeof fn) { wpkg_cands_clear(); return -1; }
                    for (unsigned long k = 0; k < i - s; k++) fn[k] = buf[s + k];
                    fn[i - s] = '\0';
                    while (i < end && (buf[i] == ' ' || buf[i] == '\t')) i++;
                    char desc[WPKG_DESC_MAX];
                    unsigned long dl = end > i ? end - i : 0;
                    if (dl >= sizeof desc) dl = sizeof desc - 1;
                    for (unsigned long k = 0; k < dl; k++) desc[k] = buf[i + k];
                    desc[dl] = '\0';
                    if (wpkg_cand_add(name, ver, fn, desc) != 0) {
                        wpkg_cands_clear();
                        return -1;
                    }
                }
            }
        }
        p = (e < len) ? e + 1 : len;
    }
    if (!saw_header) { wpkg_cands_clear(); return -1; }
    return 0;
}

static int wpkg_scan_repo_cands(void)
{
    wpkg_cands_clear();
    for (unsigned long i = 0; ; i++) {
        struct wc_dirent de;
        if (wc_readdir(WPKG_REPO_ROOT, i, &de) != 0) break;
        if (de.flags & WC_ENTRY_DIR) continue;
        char fn[WPKG_FILENAME_MAX];
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || l >= sizeof fn) continue;
        for (unsigned long k = 0; k < l; k++) fn[k] = de.name[k];
        fn[l] = '\0';
        if (!wpkg_ends(fn, ".wpkg")) continue;
        char path[WPKG_PATH_MAX];
        ut_join(path, sizeof path, WPKG_REPO_ROOT, fn);
        struct wpkg_meta m;
        char why[96];
        if (wpkg_read_meta_path(path, &m, why, sizeof why) != 0) continue;
        (void)wpkg_cand_add(m.name, m.version, fn, m.description);
    }
    return 0;
}

/* Load the local repository index (or scan the folder if no index).
 * Returns 0 when a new index or at least one .wpkg was found, -1 otherwise. */
static int wpkg_repo_load(void)
{
    unsigned long n = 0;
    if (wpkg_read_file(WPKG_REPO_INDEX, wpkg_tbuf, WPKG_INDEX_MAX, &n) == 0 &&
        n > 13 && wpkg_tbuf[0] == 'w' && wpkg_tbuf[1] == 'p' &&
        wpkg_tbuf[2] == 'k' && wpkg_tbuf[3] == 'g') {
        if (wpkg_parse_index(wpkg_tbuf, n) != 0) return -1;
        return 0;
    }
    n = 0;
    if (wpkg_read_file(WPKG_REPO_INDEX2, wpkg_tbuf, WPKG_INDEX_MAX, &n) == 0 &&
        n > 13 && wpkg_tbuf[0] == 'w' && wpkg_tbuf[1] == 'p' &&
        wpkg_tbuf[2] == 'k' && wpkg_tbuf[3] == 'g') {
        if (wpkg_parse_index(wpkg_tbuf, n) != 0) return -1;
        return 0;
    }
    wpkg_scan_repo_cands();
    return wpkg_ncands > 0 ? 0 : -1;
}

/* Load candidates, preferring the cache written by `pkg update`; fall back to
 * the repository folder when no cache exists. */
static int wpkg_candidates_load(int use_cache)
{
    unsigned long n = 0;
    if (use_cache &&
        wpkg_read_file(WPKG_LIST_FILE, wpkg_tbuf, WPKG_INDEX_MAX, &n) == 0 &&
        n > 13 && wpkg_tbuf[0] == 'w' && wpkg_tbuf[1] == 'p' &&
        wpkg_tbuf[2] == 'k' && wpkg_tbuf[3] == 'g') {
        if (wpkg_parse_index(wpkg_tbuf, n) == 0) return 0;
    }
    return wpkg_repo_load();
}

static int wpkg_save_cache(void)
{
    unsigned long p = 0;
    if (ut_mkdir_p(WPKG_LISTS_DIR) != 0) return -1;
    wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, "wpkg-index-v1\nrepo: windclone-local\n");
    for (int i = 0; i < wpkg_ncands; i++) {
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, wpkg_cands[i].name);
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, ' ');
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, wpkg_cands[i].version);
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, ' ');
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, wpkg_cands[i].filename);
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, ' ');
        wpkg_append(wpkg_tbuf, WPKG_INDEX_MAX, &p, wpkg_cands[i].description);
        wpkg_append_ch(wpkg_tbuf, WPKG_INDEX_MAX, &p, '\n');
    }
    return wpkg_db_write_all(WPKG_LIST_FILE, wpkg_tbuf, p);
}

/* --- file helpers ------------------------------------------------------- */
static int wpkg_mkdir_parents(const char *abs)
{
    char dir[WPKG_PATH_MAX + 4];
    unsigned long n = wc_strlen(abs);
    if (n >= sizeof dir) return -1;
    wpkg_copyz(dir, sizeof dir, abs);
    while (n > 1 && dir[n - 1] != '/') n--;
    if (n <= 1) return 0;
    dir[n - 1] = '\0';
    return ut_mkdir_p(dir);
}

static int wpkg_write_target(const char *rel, const unsigned char *data,
                             unsigned long len, unsigned mode)
{
    char abs[WPKG_PATH_MAX + 4];
    abs[0] = '/';
    wpkg_copyz(abs + 1, sizeof abs - 1, rel);
    if (wpkg_mkdir_parents(abs) != 0) return -1;
    if (wpkg_db_write_all(abs, (const char *)data, len) != 0) return -1;
    (void)wc_chmod(abs, (long)(mode ? mode : 0644));
    return 0;
}

static int wpkg_rel_from_entry(const char *entry, char *rel, unsigned long cap)
{
    if (!wpkg_ends(entry, "/")) {
        if (wc_strlen(entry) <= 5 || entry[0] != 'd' || entry[1] != 'a' ||
            entry[2] != 't' || entry[3] != 'a' || entry[4] != '/')
            return -1;
        wpkg_copyz(rel, cap, entry + 5);
        return wpkg_path_ok(rel) ? 0 : -1;
    }
    return -1;
}

static void wpkg_rollback_written(void)
{
    for (int i = 0; i < wpkg_nwritten; i++) {
        char abs[WPKG_PATH_MAX + 4];
        abs[0] = '/';
        wpkg_copyz(abs + 1, sizeof abs - 1, wpkg_written[i]);
        (void)wc_unlink(abs);
    }
    wpkg_nwritten = 0;
}

/* --- install ------------------------------------------------------------ */
static void wpkg_meta_to_rec(const struct wpkg_meta *m, struct wpkg_rec *r)
{
    wpkg_rec_clear(r);
    wpkg_copyz(r->name, WPKG_NAME_MAX, m->name);
    wpkg_copyz(r->version, WPKG_VER_MAX, m->version);
    wpkg_copyz(r->description, WPKG_DESC_MAX, m->description);
    r->ndeps = m->ndeps;
    for (int d = 0; d < m->ndeps && d < WPKG_DEP_MAX; d++)
        r->deps[d] = m->deps[d];
}

static int wpkg_install_path(const char *path, int depth,
                             char stack[][WPKG_NAME_MAX], int nstack)
{
    struct wpkg_meta meta;
    char why[160];
    if (depth > 8) {
        ut_err("pkg: dependency too deep\n");
        return 1;
    }
    if (wpkg_read_meta_path(path, &meta, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    for (int k = 0; k < nstack; k++) {
        if (wc_streq(stack[k], meta.name)) {
            ut_err2("pkg: dependency cycle at ", meta.name);
            return 1;
        }
    }
    int early = wpkg_db_find(meta.name);
    if (early >= 0 && wc_streq(wpkg_db.rec[early].version, meta.version)) {
        pkg_say("pkg: ");
        pkg_say(meta.name);
        pkg_say(" is already installed\n");
        return 0;
    }
    for (int d = 0; d < meta.ndeps; d++) {
        struct wpkg_dep *dep = &meta.deps[d];
        int di = wpkg_db_find(dep->name);
        if (di >= 0 && wpkg_ver_satisfies(wpkg_db.rec[di].version, dep))
            continue;
        if (wpkg_candidates_load(1) == 0) {
            int ci = wpkg_cand_find(dep->name);
            if (ci >= 0) {
                char cpath[WPKG_PATH_MAX];
                ut_join(cpath, sizeof cpath, WPKG_REPO_ROOT,
                        wpkg_cands[ci].filename);
                struct wpkg_meta cmeta;
                char cwhy[128];
                if (wpkg_read_meta_path(cpath, &cmeta, cwhy, sizeof cwhy) != 0) {
                    if (di >= 0) {
                        ut_err("pkg: dependency ");
                        ut_err(dep->name);
                        ut_err(" ");
                        ut_err(dep->op);
                        ut_err(dep->ver);
                        ut_err(" not satisfied (installed ");
                        ut_err(wpkg_db.rec[di].version);
                        ut_err(")\n");
                    } else {
                        ut_err2("pkg: missing dependency: ", dep->name);
                    }
                    return 1;
                }
                if (wpkg_ver_satisfies(cmeta.version, dep)) {
                    if (nstack >= 8) {
                        ut_err("pkg: dependency too deep\n");
                        return 1;
                    }
                    for (int c = 0; c < WPKG_NAME_MAX; c++)
                        stack[nstack][c] = meta.name[c];
                    if (wpkg_install_path(cpath, depth + 1, stack,
                                          nstack + 1) != 0)
                        return 1;
                    continue;
                }
            }
        }
        if (di >= 0) {
            ut_err("pkg: dependency ");
            ut_err(dep->name);
            ut_err(dep->op);
            ut_err(dep->ver);
            ut_err(" not satisfied (installed ");
            ut_err(wpkg_db.rec[di].version);
            ut_err(")\n");
        } else {
            ut_err("pkg: missing dependency: ");
            ut_err(dep->name);
            ut_err(dep->op);
            ut_err(dep->ver);
            ut_err(" (required by ");
            ut_err(meta.name);
            ut_err(")\n");
        }
        return 1;
    }

    /* Dependencies may have replaced our buffers and database: reload. */
    if (wpkg_zip_load(path, why, sizeof why) != 0) {
        ut_err("pkg: invalid package: ");
        ut_err(why);
        ut_err("\n");
        return 1;
    }
    int oldidx = wpkg_db_find(meta.name);
    int data_idx[WPKG_FILE_MAX];
    char rels[WPKG_FILE_MAX][WPKG_PATH_MAX];
    int ndata = 0;
    for (int i = 0; i < wpkg_nents; i++) {
        const char *en = wpkg_ents[i].name;
        if (wc_streq(en, "control")) continue;
        if (wc_strlen(en) < 5 || en[0] != 'd' || en[1] != 'a' ||
            en[2] != 't' || en[3] != 'a' || en[4] != '/') {
            ut_err2("pkg: unexpected archive entry: ", en);
            return 1;
        }
        if (wpkg_ends(en, "/")) {
            if (!wc_streq(en, "data/")) {
                char drel[WPKG_PATH_MAX];
                unsigned long dl = wc_strlen(en) - 5;
                if (dl >= sizeof drel) dl = sizeof drel - 1;
                for (unsigned long k = 0; k < dl; k++) drel[k] = en[5 + k];
                drel[dl - 1] = '\0';
                if (!wpkg_path_ok(drel)) {
                    ut_err2("pkg: unsafe data path: ", en);
                    return 1;
                }
            }
            continue;   /* directory entry */
        }
        char rel[WPKG_PATH_MAX];
        if (wpkg_rel_from_entry(en, rel, sizeof rel) != 0) {
            ut_err2("pkg: unsafe data path: ", en);
            return 1;
        }
        if (ndata >= WPKG_FILE_MAX) {
            ut_err("pkg: too many files in package\n");
            return 1;
        }
        for (int k = 0; k < ndata; k++) {
            if (wc_streq(rels[k], rel)) {
                ut_err2("pkg: duplicate data entry: ", rel);
                return 1;
            }
        }
        wpkg_copyz(rels[ndata], WPKG_PATH_MAX, rel);
        data_idx[ndata++] = i;
    }
    for (int r = 0; r < wpkg_db.count; r++) {
        if (r == oldidx) continue;
        for (int f = 0; f < wpkg_db.rec[r].nfiles; f++)
            for (int k = 0; k < ndata; k++)
                if (wc_streq(wpkg_db.rec[r].files[f], rels[k])) {
                    ut_err("pkg: file conflict with ");
                    ut_err(wpkg_db.rec[r].name);
                    ut_err(": /");
                    ut_err(rels[k]);
                    ut_err("\n");
                    return 1;
                }
    }

    wpkg_nwritten = 0;
    for (int k = 0; k < ndata; k++) {
        unsigned long outlen = 0;
        if (wpkg_zip_extract(data_idx[k], wpkg_obuf, WPKG_OUT_MAX, &outlen,
                             why, sizeof why) != 0) {
            ut_err("pkg: cannot extract /");
            ut_err(rels[k]);
            ut_err(": ");
            ut_err(why);
            ut_err("\n");
            wpkg_rollback_written();
            return 1;
        }
        if (wpkg_write_target(rels[k], wpkg_obuf, outlen,
                              wpkg_ents[data_idx[k]].mode) != 0) {
            ut_err2("pkg: cannot write /", rels[k]);
            wpkg_rollback_written();
            return 1;
        }
        wpkg_copyz(wpkg_written[wpkg_nwritten++], WPKG_PATH_MAX, rels[k]);
    }

    struct wpkg_rec newrec;
    wpkg_meta_to_rec(&meta, &newrec);
    newrec.nfiles = ndata;
    for (int k = 0; k < ndata; k++)
        wpkg_copyz(newrec.files[k], WPKG_PATH_MAX, rels[k]);
    if (wpkg_db_save_rec(&newrec) != 0) {
        wpkg_rollback_written();
        ut_err("pkg: cannot save installed database\n");
        return 1;
    }
    char oldver[WPKG_VER_MAX];
    oldver[0] = '\0';
    if (oldidx >= 0) {
        wpkg_copyz(oldver, sizeof oldver, wpkg_db.rec[oldidx].version);
        for (int f = 0; f < wpkg_db.rec[oldidx].nfiles; f++) {
            int keep = 0;
            for (int k = 0; k < ndata; k++)
                if (wc_streq(wpkg_db.rec[oldidx].files[f], rels[k])) keep = 1;
            if (!keep) {
                char abs[WPKG_PATH_MAX + 4];
                abs[0] = '/';
                wpkg_copyz(abs + 1, sizeof abs - 1, wpkg_db.rec[oldidx].files[f]);
                (void)wc_unlink(abs);
            }
        }
        wpkg_db.rec[oldidx] = newrec;
    } else {
        if (wpkg_db.count < WPKG_REC_MAX)
            wpkg_db.rec[wpkg_db.count++] = newrec;
    }
    wc_disk_sync();
    if (oldidx >= 0) {
        pkg_say("pkg: upgraded ");
        pkg_say(meta.name);
        pkg_say(" ");
        pkg_say(oldver);
        pkg_say(" -> ");
        pkg_say(meta.version);
        pkg_say("\n");
    } else {
        pkg_say("pkg: installed ");
        pkg_say(meta.name);
        pkg_say(" ");
        pkg_say(meta.version);
        pkg_say(" (");
        pkg_say_num((unsigned long)ndata);
        pkg_say(" file(s))\n");
    }
    return 0;
}

static int wpkg_cmd_install_file(const char *path)
{
    char stack[8][WPKG_NAME_MAX];
    wpkg_db_load();
    return wpkg_install_path(path, 0, stack, 0);
}

/* Returns -1 when NAME is not in the .wpkg repository (old formats handle it). */
static int wpkg_cmd_install_named(const char *name)
{
    wpkg_db_load();
    if (wpkg_candidates_load(1) != 0) return -1;
    int ci = wpkg_cand_find(name);
    if (ci < 0) return -1;
    char path[WPKG_PATH_MAX];
    ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[ci].filename);
    if (!ut_exists(path)) {
        ut_err2("pkg: repository archive missing: ", path);
        return 1;
    }
    char stack[8][WPKG_NAME_MAX];
    return wpkg_install_path(path, 0, stack, 0);
}

/* --- remove ------------------------------------------------------------- */
static int wpkg_cmd_remove(const char *name)
{
    wpkg_db_load();
    int idx = wpkg_db_find(name);
    if (idx < 0) return -1;
    for (int i = 0; i < wpkg_db.count; i++) {
        if (i == idx) continue;
        for (int d = 0; d < wpkg_db.rec[i].ndeps; d++)
            if (wc_streq(wpkg_db.rec[i].deps[d].name, name)) {
                ut_err("pkg: cannot remove ");
                ut_err(name);
                ut_err(": required by ");
                ut_err(wpkg_db.rec[i].name);
                ut_err("\n");
                return 1;
            }
    }
    wcpkg_db_load(PKG_DB, &wpkg_olddb);
    for (int i = 0; i < wpkg_olddb.count; i++)
        for (int d = 0; d < wpkg_olddb.rec[i].ndeps; d++)
            if (wc_streq(wpkg_olddb.rec[i].deps[d], name)) {
                ut_err("pkg: cannot remove ");
                ut_err(name);
                ut_err(": required by ");
                ut_err(wpkg_olddb.rec[i].name);
                ut_err("\n");
                return 1;
            }
    char ver[WPKG_VER_MAX];
    wpkg_copyz(ver, sizeof ver, wpkg_db.rec[idx].version);
    int bad = 0;
    for (int f = 0; f < wpkg_db.rec[idx].nfiles; f++) {
        char abs[WPKG_PATH_MAX + 4];
        abs[0] = '/';
        wpkg_copyz(abs + 1, sizeof abs - 1, wpkg_db.rec[idx].files[f]);
        if (ut_exists(abs) && wc_unlink(abs) != 0) bad = 1;
    }
    if (wpkg_db_delete_entry(name) != 0) {
        ut_err("pkg: cannot remove installed database entry\n");
        return 1;
    }
    for (int i = idx; i + 1 < wpkg_db.count; i++)
        wpkg_db.rec[i] = wpkg_db.rec[i + 1];
    wpkg_db.count--;
    wc_disk_sync();
    pkg_say("pkg: removed ");
    pkg_say(name);
    pkg_say(" ");
    pkg_say(ver);
    pkg_say("\n");
    return bad ? 1 : 0;
}

/* --- list / search / info / files -------------------------------------- */
static void wpkg_print_available(void)
{
    if (wpkg_candidates_load(1) != 0 && wpkg_ncands == 0) return;
    for (int i = 0; i < wpkg_ncands; i++) {
        pkg_say(wpkg_cands[i].name);
        pkg_say(" ");
        pkg_say(wpkg_cands[i].version);
        if (wpkg_cands[i].description[0]) {
            pkg_say(" ");
            pkg_say(wpkg_cands[i].description);
        }
        pkg_say("\n");
    }
}

static void wpkg_print_installed(void)
{
    wpkg_db_load();
    for (int i = 0; i < wpkg_db.count; i++) {
        pkg_say(wpkg_db.rec[i].name);
        pkg_say(" ");
        pkg_say(wpkg_db.rec[i].version);
        pkg_say(" [installed]\n");
    }
}

static void wpkg_search(const char *word)
{
    if (wpkg_candidates_load(1) != 0 && wpkg_ncands == 0) return;
    for (int i = 0; i < wpkg_ncands; i++) {
        if (pkg_text_contains(wpkg_cands[i].name,
                              (long)wc_strlen(wpkg_cands[i].name), word) ||
            pkg_text_contains(wpkg_cands[i].description,
                              (long)wc_strlen(wpkg_cands[i].description), word)) {
            pkg_say(wpkg_cands[i].name);
            pkg_say(" ");
            pkg_say(wpkg_cands[i].version);
            if (wpkg_cands[i].description[0]) {
                pkg_say(" ");
                pkg_say(wpkg_cands[i].description);
            }
            pkg_say("\n");
        }
    }
}

static void wpkg_print_deps(const struct wpkg_dep *deps, int n)
{
    if (n == 0) { pkg_say("none\n"); return; }
    for (int d = 0; d < n; d++) {
        if (d > 0) pkg_say(", ");
        pkg_say(deps[d].name);
        if (deps[d].op[0]) {
            pkg_say(" ");
            pkg_say(deps[d].op);
            pkg_say(" ");
            pkg_say(deps[d].ver);
        }
    }
    pkg_say("\n");
}

static int wpkg_info_try(const char *name)
{
    wpkg_db_load();
    int di = wpkg_db_find(name);
    wpkg_candidates_load(1);
    int ci = wpkg_cand_find(name);
    if (di < 0 && ci < 0) return -1;
    const char *ver = di >= 0 ? wpkg_db.rec[di].version : wpkg_cands[ci].version;
    const char *desc = di >= 0 ? wpkg_db.rec[di].description
                               : (ci >= 0 ? wpkg_cands[ci].description : "");
    if (di < 0 && (!desc[0])) desc = "";
    pkg_say("Package: "); pkg_say(name); pkg_say("\n");
    pkg_say("Version: "); pkg_say(ver); pkg_say("\n");
    pkg_say("Description: "); pkg_say(desc); pkg_say("\n");
    pkg_say("Dependencies: ");
    if (di >= 0) {
        wpkg_print_deps(wpkg_db.rec[di].deps, wpkg_db.rec[di].ndeps);
    } else {
        /* read the repo archive control so dependency constraints are shown */
        char path[WPKG_PATH_MAX];
        ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[ci].filename);
        struct wpkg_meta m;
        char why[96];
        if (ut_exists(path) &&
            wpkg_read_meta_path(path, &m, why, sizeof why) == 0)
            wpkg_print_deps(m.deps, m.ndeps);
        else
            pkg_say("none\n");
    }
    pkg_say(di >= 0 ? "Installed: yes\n" : "Installed: no\n");
    return 0;
}

static int wpkg_cmd_files(const char *name)
{
    wpkg_db_load();
    int di = wpkg_db_find(name);
    if (di >= 0) {
        for (int f = 0; f < wpkg_db.rec[di].nfiles; f++) {
            pkg_say("/");
            pkg_say(wpkg_db.rec[di].files[f]);
            pkg_say("\n");
        }
        return 0;
    }
    if (wpkg_candidates_load(1) == 0) {
        int ci = wpkg_cand_find(name);
        if (ci >= 0) {
            char path[WPKG_PATH_MAX];
            ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[ci].filename);
            char why[96];
            if (wpkg_zip_load(path, why, sizeof why) == 0) {
                int any = 0;
                for (int i = 0; i < wpkg_nents; i++) {
                    char rel[WPKG_PATH_MAX];
                    if (wpkg_rel_from_entry(wpkg_ents[i].name, rel, sizeof rel) == 0) {
                        pkg_say("/");
                        pkg_say(rel);
                        pkg_say("\n");
                        any = 1;
                    }
                }
                if (any) return 0;
            }
        }
    }
    wcpkg_db_load(PKG_DB, &wpkg_olddb);
    int oi = wcpkg_db_find(&wpkg_olddb, name);
    if (oi >= 0) {
        for (int f = 0; f < wpkg_olddb.rec[oi].nfiles; f++) {
            pkg_say("/");
            pkg_say(wpkg_olddb.rec[oi].files[f]);
            pkg_say("\n");
        }
        return 0;
    }
    return -1;
}

/* --- update / upgrade --------------------------------------------------- */
static int wpkg_cmd_update(void)
{
    wpkg_cands_clear();
    if (wpkg_repo_load() != 0) {
        ut_err("pkg: no .wpkg repository index found in " WPKG_REPO_ROOT "\n");
        return 1;
    }
    for (int i = 0; i < wpkg_ncands; i++) {
        char path[WPKG_PATH_MAX];
        ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[i].filename);
        if (!ut_exists(path)) {
            ut_err2("pkg: repository archive missing: ", path);
            return 1;
        }
    }
    if (wpkg_save_cache() != 0) {
        ut_err("pkg: cannot write package list\n");
        return 1;
    }
    wc_disk_sync();
    pkg_say("pkg: updated ");
    pkg_say_num((unsigned long)wpkg_ncands);
    pkg_say(" package(s)\n");
    return 0;
}

static int wpkg_upgrade_all(int argc, char **argv, int *did)
{
    int rc = 0;
    if (wpkg_candidates_load(1) != 0 && wpkg_ncands == 0) {
        ut_err("pkg: no .wpkg repository index found\n");
        return 1;
    }
    if (argc >= 3) {
        for (int a = 2; a < argc; a++) {
            const char *name = argv[a];
            int idx = wpkg_db_find(name);
            if (idx < 0) {
                ut_err2("pkg: package not installed: ", name);
                rc = 1;
                continue;
            }
            int ci = wpkg_cand_find(name);
            if (ci < 0) {
                ut_err2("pkg: package not found: ", name);
                rc = 1;
                continue;
            }
            if (up_vercmp(wpkg_cands[ci].version,
                          wpkg_db.rec[idx].version) <= 0) {
                pkg_say("pkg: ");
                pkg_say(name);
                pkg_say(" is up to date\n");
                continue;
            }
            char path[WPKG_PATH_MAX];
            ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[ci].filename);
            char stack[8][WPKG_NAME_MAX];
            if (wpkg_install_path(path, 0, stack, 0) != 0) rc = 1;
            else *did = 1;
        }
        return rc;
    }
    for (int i = 0; i < wpkg_db.count; i++) {
        char name[WPKG_NAME_MAX];
        wpkg_copyz(name, sizeof name, wpkg_db.rec[i].name);
        int ci = wpkg_cand_find(name);
        if (ci < 0) continue;
        if (up_vercmp(wpkg_cands[ci].version,
                      wpkg_db.rec[i].version) <= 0) continue;
        char path[WPKG_PATH_MAX];
        ut_join(path, sizeof path, WPKG_REPO_ROOT, wpkg_cands[ci].filename);
        char stack[8][WPKG_NAME_MAX];
        if (wpkg_install_path(path, 0, stack, 0) != 0) rc = 1;
        else *did = 1;
    }
    return rc;
}

/* Returns -1 when the old .wcpkg upgrade code must run instead. */
static int wpkg_upgrade_dispatch(int argc, char **argv)
{
    wpkg_db_load();
    wcpkg_db_load(PKG_DB, &wpkg_olddb);
    if (argc >= 3) {
        int any_new = 0;
        for (int a = 2; a < argc; a++)
            if (wpkg_db_find(argv[a]) >= 0) any_new = 1;
        if (!any_new) return -1;
        int did = 0;
        return wpkg_upgrade_all(argc, argv, &did);
    }
    if (wpkg_db.count == 0 && wpkg_olddb.count == 0) return -1;
    int did = 0, rc = 0;
    if (wpkg_db.count > 0)
        rc = wpkg_upgrade_all(argc, argv, &did);
    if (wpkg_olddb.count > 0) {
        int orc = pkg_cmd_upgrade(argc, argv);
        if (orc != 0) rc = 1;
    } else if (rc == 0 && !did) {
        pkg_say("pkg: no packages to upgrade\n");
    }
    return rc;
}

#endif /* WINDCLONE_PKG_WPKG_H */
