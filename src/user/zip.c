/* WindClone — /bin/zip: create and update real ZIP archives.
 *
 *   zip [-rq] ARCHIVE FILE...
 *
 * Creates ARCHIVE if it does not exist, otherwise adds the named files to it
 * (an entry with the same name is replaced).  Directories are stored
 * recursively with their names ending in '/'.  Entries are stored with method
 * 8 (DEFLATE, miniz 3.0.2) when that makes them smaller and method 0
 * (STORED) otherwise.  Each entry carries its filesystem mtime in the DOS
 * date/time fields, and the central directory uses "version made by Unix" so
 * host unzip restores the permission bits.
 *
 * The archive is rebuilt in memory: existing entries are copied from the
 * central directory (so archives made by the system zip keep their exact
 * compressed bytes) and new entries are appended.  A single archive is
 * bounded by ZIP_IN_MAX (512 KiB input) and ZIP_OUT_MAX (1 MiB output).
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "gzip_core.h"

#define ZIP_IN_MAX      (512UL * 1024UL)
#define ZIP_OUT_MAX     (1024UL * 1024UL)
#define ZIP_FILE_MAX    (512UL * 1024UL)
#define ZIP_COMP_MAX    (512UL * 1024UL)
#define ZIP_MAX_ENTRIES 256
#define ZIP_NAME_MAX    256

static unsigned char zip_in[ZIP_IN_MAX];
static unsigned char zip_out[ZIP_OUT_MAX];
static unsigned char zip_file[ZIP_FILE_MAX];
static unsigned char zip_comp[ZIP_COMP_MAX];

struct zent {
    char name[ZIP_NAME_MAX];
    unsigned long lho;
    unsigned long data_off;
    unsigned long crc;
    unsigned long csize;
    unsigned long usize;
    unsigned long eattr;
    unsigned short method;
    unsigned short dtime;
    unsigned short ddate;
    unsigned short flags;
};

struct zadd {
    char path[UT_PATH_MAX];
    char name[ZIP_NAME_MAX];
    int is_dir;
};

static struct zent zold[ZIP_MAX_ENTRIES];
static struct zent zout[ZIP_MAX_ENTRIES];
static struct zadd zadds[ZIP_MAX_ENTRIES];
static int nold, nout, nadd;

static void z_err(const char *a, const char *b)
{
    ut_err("zip: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static unsigned z_le16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned long z_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void z_put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void z_put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void z_copy_name(char *dst, const char *src, unsigned long max)
{
    unsigned long i = 0;
    while (src[i] != '\0' && i + 1 < max) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* Normalize a path argument into an archive name: strip leading '/' and
 * "./" so a host path never becomes an absolute member. */
static void z_norm_name(char *dst, const char *src, int is_dir)
{
    const char *s = src;
    for (;;) {
        if (s[0] == '/') {
            s++;
            continue;
        }
        if (s[0] == '.' && s[1] == '/') {
            s += 2;
            continue;
        }
        break;
    }
    unsigned long n = 0;
    while (s[n] != '\0' && n + 2 < ZIP_NAME_MAX) {
        dst[n] = s[n];
        n++;
    }
    while (n > 0 && dst[n - 1] == '/')
        n--;
    if (is_dir && n > 0 && n + 1 < ZIP_NAME_MAX) {
        dst[n++] = '/';
    }
    dst[n] = '\0';
}

static void z_unix_to_dos(uint64_t t, unsigned short *d, unsigned short *tm)
{
    if (t < 315532800ULL)             /* 1980-01-01T00:00:00Z */
        t = 315532800ULL;
    unsigned long secs = (unsigned long)(t % 86400ULL);
    unsigned long z = (unsigned long)(t / 86400ULL) + 719468UL;
    unsigned long era = z / 146097UL;
    unsigned long doe = z - era * 146097UL;
    unsigned long yoe = (doe - doe / 1460UL + doe / 36524UL -
                         doe / 146096UL) / 365UL;
    unsigned long y = yoe + era * 400UL;
    unsigned long doy = doe - (365UL * yoe + yoe / 4UL - yoe / 100UL);
    unsigned long mp = (5UL * doy + 2UL) / 153UL;
    unsigned long day = doy - (153UL * mp + 2UL) / 5UL + 1UL;
    unsigned long mon = mp < 10UL ? mp + 3UL : mp - 9UL;
    if (mon <= 2UL)
        y++;
    if (y < 1980UL) {
        y = 1980UL;
        mon = 1;
        day = 1;
        secs = 0;
    }
    if (y > 2107UL) {
        y = 2107UL;
        mon = 12;
        day = 31;
        secs = 86398UL;
    }
    unsigned hh = (unsigned)(secs / 3600UL);
    unsigned mm = (unsigned)((secs % 3600UL) / 60UL);
    unsigned ss = (unsigned)(secs % 60UL);
    *d = (unsigned short)(((y - 1980UL) << 9) | (mon << 5) | day);
    *tm = (unsigned short)((hh << 11) | (mm << 5) | (ss / 2U));
}

static long z_read_file(const char *path, unsigned char *buf,
                        unsigned long cap, unsigned long *outlen)
{
    long fd = wc_open(path);
    if (fd < 0)
        return fd;
    unsigned long n = 0;
    for (;;) {
        if (n >= cap) {
            unsigned char probe;
            long r = wc_read(fd, &probe, 1);
            wc_close(fd);
            if (r > 0)
                return -WC_ENOSPC;
            break;
        }
        long r = wc_read(fd, buf + n, cap - n);
        if (r < 0) {
            wc_close(fd);
            return r;
        }
        if (r == 0)
            break;
        n += (unsigned long)r;
    }
    wc_close(fd);
    *outlen = n;
    return 0;
}

static int z_add_name_exists(const char *name)
{
    for (int i = 0; i < nadd; i++)
        if (wc_streq(zadds[i].name, name))
            return 1;
    return 0;
}

static int z_collect(const char *path, const char *arcname, int depth)
{
    if (depth > 16)
        return -1;
    struct wc_stat st;
    if (wc_stat(path, &st) < 0) {
        z_err("cannot stat '", path);
        return -1;
    }
    int is_dir = st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0;
    if (is_dir) {
        if (nadd >= ZIP_MAX_ENTRIES) {
            z_err("too many entries", NULL);
            return -1;
        }
        char name[ZIP_NAME_MAX];
        z_norm_name(name, arcname, 1);
        if (!z_add_name_exists(name)) {
            z_copy_name(zadds[nadd].path, path, sizeof zadds[nadd].path);
            z_copy_name(zadds[nadd].name, name, sizeof zadds[nadd].name);
            zadds[nadd].is_dir = 1;
            nadd++;
        }
        for (unsigned long k = 0;; k++) {
            struct wc_dirent de;
            if (wc_readdir(path, k, &de) != 0)
                break;
            if (de.name[0] == '.' &&
                (de.name[1] == '\0' ||
                 (de.name[1] == '.' && de.name[2] == '\0')))
                continue;
            char full[UT_PATH_MAX];
            if (ut_join(full, sizeof full, path, de.name) >= UT_PATH_MAX - 1) {
                z_err("path too long", NULL);
                return -1;
            }
            char child[ZIP_NAME_MAX];
            unsigned long an = wc_strlen(arcname);
            unsigned long dn = wc_strlen(de.name);
            if (an + dn + 3 >= sizeof child) {
                z_err("name too long: ", de.name);
                return -1;
            }
            for (unsigned long i = 0; i < an; i++)
                child[i] = arcname[i];
            if (an > 0 && child[an - 1] != '/')
                child[an++] = '/';
            for (unsigned long i = 0; i < dn; i++)
                child[an + i] = de.name[i];
            child[an + dn] = '\0';
            if (z_collect(full, child, depth + 1) != 0)
                return -1;
        }
        return 0;
    }
    if (nadd >= ZIP_MAX_ENTRIES) {
        z_err("too many entries", NULL);
        return -1;
    }
    char name[ZIP_NAME_MAX];
    z_norm_name(name, arcname, 0);
    if (!z_add_name_exists(name)) {
        z_copy_name(zadds[nadd].path, path, sizeof zadds[nadd].path);
        z_copy_name(zadds[nadd].name, name, sizeof zadds[nadd].name);
        zadds[nadd].is_dir = 0;
        nadd++;
    }
    return 0;
}

/* Parse the central directory of an existing archive into zold[]. */
static int z_parse_old(const unsigned char *buf, unsigned long len)
{
    nold = 0;
    if (len == 0)
        return 0;
    if (len < 22) {
        z_err("not a zip archive (too short): ", NULL);
        return -1;
    }
    unsigned long lowest = len > 65557UL ? len - 65557UL : 0;
    unsigned long eocd = 0;
    int found = 0;
    for (unsigned long pos = len - 22UL + 1UL; pos > lowest; pos--) {
        unsigned long p = pos - 1UL;
        if (buf[p] == 'P' && buf[p + 1] == 'K' &&
            buf[p + 2] == 5 && buf[p + 3] == 6) {
            eocd = p;
            found = 1;
            break;
        }
    }
    if (!found) {
        z_err("existing file is not a zip archive", NULL);
        return -1;
    }
    unsigned count = z_le16(buf + eocd + 10);
    unsigned long cd_size = z_le32(buf + eocd + 12);
    unsigned long cd_off = z_le32(buf + eocd + 16);
    if (count > ZIP_MAX_ENTRIES || cd_off > len || cd_size > len - cd_off) {
        z_err("corrupt central directory", NULL);
        return -1;
    }
    unsigned long off = cd_off;
    for (unsigned i = 0; i < count; i++) {
        if (off + 46 > len || buf[off] != 'P' || buf[off + 1] != 'K' ||
            buf[off + 2] != 1 || buf[off + 3] != 2) {
            z_err("corrupt central directory entry", NULL);
            return -1;
        }
        struct zent *e = &zold[nold];
        e->flags = (unsigned short)z_le16(buf + off + 8);
        e->method = (unsigned short)z_le16(buf + off + 10);
        e->dtime = (unsigned short)z_le16(buf + off + 12);
        e->ddate = (unsigned short)z_le16(buf + off + 14);
        e->crc = z_le32(buf + off + 16);
        e->csize = z_le32(buf + off + 20);
        e->usize = z_le32(buf + off + 24);
        unsigned nlen = z_le16(buf + off + 28);
        unsigned elen = z_le16(buf + off + 30);
        unsigned clen = z_le16(buf + off + 32);
        e->eattr = z_le32(buf + off + 38);
        e->lho = z_le32(buf + off + 42);
        if (off + 46UL + nlen + elen + clen > len || nlen == 0 ||
            nlen >= ZIP_NAME_MAX) {
            z_err("bad central directory name", NULL);
            return -1;
        }
        for (unsigned k = 0; k < nlen; k++)
            e->name[k] = (char)buf[off + 46 + k];
        e->name[nlen] = '\0';
        if (e->lho + 30 > len || buf[e->lho] != 'P' ||
            buf[e->lho + 1] != 'K' || buf[e->lho + 2] != 3 ||
            buf[e->lho + 3] != 4) {
            z_err("bad local header for '", e->name);
            return -1;
        }
        unsigned lnlen = z_le16(buf + e->lho + 26);
        unsigned lelen = z_le16(buf + e->lho + 28);
        e->data_off = e->lho + 30UL + lnlen + lelen;
        if (e->data_off > len || e->csize > len - e->data_off) {
            z_err("entry data out of bounds: ", e->name);
            return -1;
        }
        nold++;
        off += 46UL + nlen + elen + clen;
    }
    return 0;
}

static int z_put_bytes(unsigned long *pos, const unsigned char *data,
                       unsigned long len)
{
    if (*pos > ZIP_OUT_MAX || len > ZIP_OUT_MAX - *pos)
        return -1;
    for (unsigned long i = 0; i < len; i++)
        zip_out[*pos + i] = data[i];
    *pos += len;
    return 0;
}

static int z_put_local(unsigned long *pos, const struct zent *e,
                       const unsigned char *data)
{
    if (*pos + 30 + wc_strlen(e->name) + e->csize > ZIP_OUT_MAX)
        return -1;
    unsigned char h[30];
    z_put32(h, 0x04034b50UL);
    z_put16(h + 4, 20);
    z_put16(h + 6, e->flags);
    z_put16(h + 8, e->method);
    z_put16(h + 10, e->dtime);
    z_put16(h + 12, e->ddate);
    z_put32(h + 14, e->crc);
    z_put32(h + 18, e->csize);
    z_put32(h + 22, e->usize);
    z_put16(h + 26, (unsigned)wc_strlen(e->name));
    z_put16(h + 28, 0);
    if (z_put_bytes(pos, h, 30) != 0)
        return -1;
    if (z_put_bytes(pos, (const unsigned char *)e->name,
                    wc_strlen(e->name)) != 0)
        return -1;
    return z_put_bytes(pos, data, e->csize);
}

static void z_log_added(const char *name, unsigned long usize,
                        unsigned long csize, int deflated)
{
    char line[UT_LINE_MAX];
    unsigned n = wc_app_str(line, 0, "zip: added ");
    n = wc_app_str(line, n, name);
    n = wc_app_str(line, n, " (");
    n = wc_app_dec(line, n, usize);
    n = wc_app_str(line, n, " -> ");
    n = wc_app_dec(line, n, csize);
    n = wc_app_str(line, n, deflated ? " b, deflate)" : " b, stored)");
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

void _start(int argc, char **argv)
{
    int recurse = 0;
    int quiet = 0;
    const char *archive = NULL;
    int first_file = argc;

    for (int i = 1; i < argc; i++) {
        if (archive == NULL && argv[i][0] == '-' && argv[i][1] != '\0') {
            if (wc_streq(argv[i], "--")) {
                i++;
                if (i < argc)
                    archive = argv[i];
                first_file = i + 1;
                break;
            }
            if (wc_streq(argv[i], "--help")) {
                wc_puts("usage: zip [-rq] ARCHIVE FILE...\n");
                wc_exit(0);
            }
            for (int k = 1; argv[i][k] != '\0'; k++) {
                char c = argv[i][k];
                if (c == 'r' || c == 'R')
                    recurse = 1;
                else if (c == 'q')
                    quiet = 1;
                else {
                    z_err("invalid option '-", argv[i] + k);
                    wc_exit(1);
                }
            }
            continue;
        }
        if (archive == NULL) {
            archive = argv[i];
            first_file = i + 1;
            break;
        }
    }
    (void)recurse;
    if (archive == NULL || first_file >= argc) {
        wc_puts("usage: zip [-rq] ARCHIVE FILE...\n");
        wc_exit(1);
    }

    /* Load and parse an existing archive so entries can be added. */
    unsigned long inlen = 0;
    struct wc_stat ast;
    if (wc_stat(archive, &ast) == 0) {
        if ((ast.type == WC_ENTRY_DIR) || (ast.mode & WC_S_IFDIR)) {
            z_err("archive is a directory: ", archive);
            wc_exit(1);
        }
        long r = z_read_file(archive, zip_in, ZIP_IN_MAX, &inlen);
        if (r != 0) {
            z_err("cannot read archive: ", archive);
            wc_exit(1);
        }
        if (z_parse_old(zip_in, inlen) != 0)
            wc_exit(1);
    }

    for (int i = first_file; i < argc; i++) {
        if (z_collect(argv[i], argv[i], 0) != 0)
            wc_exit(1);
    }

    unsigned long pos = 0;
    nout = 0;
    /* Keep old entries that are not replaced, in their original order. */
    for (int i = 0; i < nold; i++) {
        if (z_add_name_exists(zold[i].name))
            continue;
        if (nout >= ZIP_MAX_ENTRIES) {
            z_err("too many entries", NULL);
            wc_exit(1);
        }
        struct zent e = zold[i];
        e.lho = pos;
        if (z_put_local(&pos, &e, zip_in + e.data_off) != 0) {
            z_err("archive too large", NULL);
            wc_exit(1);
        }
        zout[nout++] = e;
    }

    /* Append new entries. */
    for (int i = 0; i < nadd; i++) {
        if (nout >= ZIP_MAX_ENTRIES) {
            z_err("too many entries", NULL);
            wc_exit(1);
        }
        struct zent e;
        for (unsigned k = 0; k < ZIP_NAME_MAX; k++)
            e.name[k] = '\0';
        z_copy_name(e.name, zadds[i].name, sizeof e.name);
        e.lho = pos;
        e.flags = 0;
        e.eattr = 0;
        struct wc_stat st;
        if (wc_stat(zadds[i].path, &st) < 0) {
            z_err("cannot stat '", zadds[i].path);
            wc_exit(1);
        }
        z_unix_to_dos(st.mtime, &e.ddate, &e.dtime);
        if (zadds[i].is_dir) {
            e.method = 0;
            e.crc = 0;
            e.csize = 0;
            e.usize = 0;
            e.eattr = (040755UL << 16) | 0x10UL;
            if (z_put_local(&pos, &e, zip_comp) != 0) {
                z_err("archive too large", NULL);
                wc_exit(1);
            }
            zout[nout++] = e;
            if (!quiet)
                z_log_added(e.name, 0, 0, 0);
            continue;
        }
        unsigned long flen = 0;
        long r = z_read_file(zadds[i].path, zip_file, ZIP_FILE_MAX, &flen);
        if (r != 0) {
            z_err("cannot read or file too large: ", zadds[i].path);
            wc_exit(1);
        }
        unsigned long crc = gz_crc32(zip_file, flen);
        const unsigned char *data = zip_file;
        unsigned long dlen = flen;
        int deflated = 0;
        if (flen > 0) {
            unsigned long clen = 0;
            if (wc_miniz_deflate(zip_file, flen, zip_comp, ZIP_COMP_MAX,
                                 &clen, 6) == 0 && clen < flen) {
                data = zip_comp;
                dlen = clen;
                deflated = 1;
            }
        }
        e.method = deflated ? 8 : 0;
        e.crc = crc;
        e.usize = flen;
        e.csize = dlen;
        unsigned long mode = st.mode & 0777UL;
        if (mode == 0)
            mode = 0644;
        e.eattr = ((0100000UL | mode) << 16);
        if (z_put_local(&pos, &e, data) != 0) {
            z_err("archive too large", NULL);
            wc_exit(1);
        }
        zout[nout++] = e;
        if (!quiet)
            z_log_added(e.name, flen, dlen, deflated);
    }

    /* Central directory. */
    unsigned long cd_off = pos;
    for (int i = 0; i < nout; i++) {
        struct zent *e = &zout[i];
        unsigned nlen = (unsigned)wc_strlen(e->name);
        if (pos + 46 + nlen > ZIP_OUT_MAX) {
            z_err("archive too large", NULL);
            wc_exit(1);
        }
        unsigned char h[46];
        z_put32(h, 0x02014b50UL);
        z_put16(h + 4, 0x031E);        /* made by Unix, version 3.0 */
        z_put16(h + 6, 20);
        z_put16(h + 8, e->flags);
        z_put16(h + 10, e->method);
        z_put16(h + 12, e->dtime);
        z_put16(h + 14, e->ddate);
        z_put32(h + 16, e->crc);
        z_put32(h + 20, e->csize);
        z_put32(h + 24, e->usize);
        z_put16(h + 28, (unsigned short)nlen);
        z_put16(h + 30, 0);            /* extra length */
        z_put16(h + 32, 0);            /* comment length */
        z_put16(h + 34, 0);            /* disk number */
        z_put16(h + 36, 0);            /* internal attributes */
        z_put32(h + 38, e->eattr);
        z_put32(h + 42, e->lho);
        if (z_put_bytes(&pos, h, 46) != 0 ||
            z_put_bytes(&pos, (const unsigned char *)e->name, nlen) != 0) {
            z_err("archive too large", NULL);
            wc_exit(1);
        }
    }
    unsigned long cd_size = pos - cd_off;
    if (pos + 22 > ZIP_OUT_MAX) {
        z_err("archive too large", NULL);
        wc_exit(1);
    }
    unsigned char end[22];
    z_put32(end, 0x06054b50UL);
    z_put16(end + 4, 0);
    z_put16(end + 6, 0);
    z_put16(end + 8, (unsigned short)nout);
    z_put16(end + 10, (unsigned short)nout);
    z_put32(end + 12, cd_size);
    z_put32(end + 16, cd_off);
    z_put16(end + 20, 0);
    z_put_bytes(&pos, end, 22);

    long fd = wc_open_flags(archive, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        z_err("cannot create archive: ", archive);
        wc_exit(1);
    }
    unsigned long off = 0;
    while (off < pos) {
        long w = wc_write(fd, zip_out + off, pos - off);
        if (w <= 0) {
            wc_close(fd);
            z_err("write error on: ", archive);
            wc_exit(1);
        }
        off += (unsigned long)w;
    }
    wc_close(fd);
    (void)wc_chmod(archive, 0644);
    wc_exit(0);
}
