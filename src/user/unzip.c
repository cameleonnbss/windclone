/* WindClone — /bin/unzip: list and extract real ZIP archives.
 *
 *   unzip [-l] [-d DIR] ARCHIVE
 *   unzip ARCHIVE DEST            (legacy positional destination)
 *
 * Reads the central directory (so archives made by the system zip, including
 * data descriptors and extra fields, work), decodes method 0 (STORED) and
 * method 8 (DEFLATE via miniz 3.0.2), checks every entry's CRC32, restores the
 * DOS date/time as the file mtime with utimensat, and restores Unix permission
 * bits from the external attributes when present.
 *
 * Entry names are checked: no leading '/', no '..' or '.' component, no empty
 * component, no backslash.  Destination directories are created as needed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "gzip_core.h"

#define UNZIP_IN_MAX    (1024UL * 1024UL)
#define UNZIP_OUT_MAX   (1024UL * 1024UL)
#define UNZIP_PATH_MAX  256
#define UNZIP_NAME_MAX  256

static unsigned char zip_in[UNZIP_IN_MAX];
static unsigned char outbuf[UNZIP_OUT_MAX];
static char line[UT_LINE_MAX];
static char dest[UNZIP_PATH_MAX];
static char outpath[UNZIP_PATH_MAX];
static char nm[UNZIP_NAME_MAX];

static void u_err(const char *a, const char *b)
{
    ut_err("unzip: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static unsigned u_le16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned long u_le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void u_say(const char *s)
{
    unsigned n = 0;
    while (s[n] != '\0' && n + 1 < sizeof line) {
        line[n] = s[n];
        n++;
    }
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static unsigned u_add_str(unsigned n, const char *s)
{
    for (unsigned i = 0; s[i] != '\0' && n + 1 < sizeof line; i++)
        line[n++] = s[i];
    return n;
}

static unsigned u_add_dec(unsigned n, unsigned long v)
{
    char tmp[24];
    unsigned k = 0;
    if (v == 0)
        tmp[k++] = '0';
    while (v > 0 && k < sizeof tmp) {
        tmp[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k > 0 && n + 1 < sizeof line)
        line[n++] = tmp[--k];
    return n;
}

static unsigned u_add_pad(unsigned n, unsigned long v, unsigned width)
{
    char tmp[24];
    unsigned k = 0;
    if (v == 0)
        tmp[k++] = '0';
    while (v > 0 && k < sizeof tmp) {
        tmp[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k < width && n + 1 < sizeof line) {
        line[n++] = ' ';
        width--;
    }
    while (k > 0 && n + 1 < sizeof line)
        line[n++] = tmp[--k];
    return n;
}

static void u_print_line(unsigned n)
{
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

/* Convert a DOS date/time pair to Unix seconds (UTC), like zip does with TZ
 * unset.  Returns 0 if the fields are zero/invalid. */
static long long u_dos_to_unix(unsigned ddate, unsigned dtime)
{
    if (ddate == 0)
        return -1;
    unsigned year = 1980U + ((ddate >> 9) & 0x7F);
    unsigned mon = (ddate >> 5) & 0x0F;
    unsigned day = ddate & 0x1F;
    unsigned hh = (dtime >> 11) & 0x1F;
    unsigned mm = (dtime >> 5) & 0x3F;
    unsigned ss = (dtime & 0x1F) * 2U;
    if (mon < 1 || mon > 12 || day < 1 || day > 31 || hh > 23 || mm > 59 ||
        ss > 59)
        return -1;
    /* days_from_civil (Howard Hinnant), proleptic Gregorian. */
    long long y = (long long)year - (mon <= 2 ? 1 : 0);
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400LL + (long long)hh * 3600 + (long long)mm * 60 +
           (long long)ss;
}

/* Check and copy an entry name into nm[].  Returns 1 file, 2 directory,
 * 0 refused. */
static int u_classify(const unsigned char *p, unsigned len)
{
    if (len == 0 || len >= UNZIP_NAME_MAX)
        return 0;
    if (p[0] == '/')
        return 0;
    for (unsigned i = 0; i < len; i++) {
        unsigned char c = p[i];
        if (c < 0x20 || c > 0x7E || c == '\\')
            return 0;
        nm[i] = (char)c;
    }
    nm[len] = '\0';
    int is_dir = nm[len - 1] == '/';
    unsigned i = 0;
    while (i < len) {
        unsigned j = i;
        while (j < len && nm[j] != '/')
            j++;
        unsigned clen = j - i;
        if (clen == 0)
            return 0;
        if (clen == 1 && nm[i] == '.')
            return 0;
        if (clen == 2 && nm[i] == '.' && nm[i + 1] == '.')
            return 0;
        i = j + 1;
    }
    return is_dir ? 2 : 1;
}

static int u_build_outpath(const char *base, const char *name)
{
    unsigned n = 0;
    unsigned bl = (unsigned)wc_strlen(base);
    unsigned nl = (unsigned)wc_strlen(name);
    if (bl + 1 + nl + 1 > sizeof outpath)
        return 0;
    for (unsigned i = 0; i < bl; i++)
        outpath[n++] = base[i];
    if (n == 0 || outpath[n - 1] != '/')
        outpath[n++] = '/';
    for (unsigned i = 0; i < nl; i++)
        outpath[n++] = name[i];
    outpath[n] = '\0';
    return 1;
}

static void u_mkdir_parent(const char *path)
{
    char tmp[UNZIP_PATH_MAX];
    unsigned n = 0;
    while (path[n] != '\0' && n + 1 < sizeof tmp) {
        tmp[n] = path[n];
        n++;
    }
    tmp[n] = '\0';
    while (n > 1 && tmp[n - 1] != '/')
        n--;
    if (n <= 1)
        return;
    tmp[n - 1] = '\0';
    if (tmp[0] != '\0')
        (void)ut_mkdir_p(tmp);
}

static int u_valid_dest(const char *s)
{
    unsigned n = 0;
    if (s == NULL || s[0] == '\0')
        return 0;
    for (; s[n] != '\0'; n++) {
        char c = s[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '.' ||
                 c == '/' || c == '-';
        if (!ok)
            return 0;
        if (c == '.' && s[n + 1] == '.')
            return 0;
        if (n + 1 >= UNZIP_PATH_MAX)
            return 0;
    }
    return 1;
}

static long u_read_all(const char *path, unsigned char *buf,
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

void _start(int argc, char **argv)
{
    int list = 0;
    int quiet = 0;
    const char *destdir = NULL;
    const char *archive = NULL;
    int first_extra = argc;

    for (int i = 1; i < argc; i++) {
        if (archive == NULL && argv[i][0] == '-' && argv[i][1] != '\0') {
            if (wc_streq(argv[i], "--")) {
                i++;
                if (i < argc) {
                    archive = argv[i];
                    first_extra = i + 1;
                }
                break;
            }
            if (wc_streq(argv[i], "--help")) {
                wc_puts("usage: unzip [-l] [-d DIR] ARCHIVE\n");
                wc_exit(0);
            }
            for (int k = 1; argv[i][k] != '\0'; k++) {
                char c = argv[i][k];
                if (c == 'l')
                    list = 1;
                else if (c == 'q')
                    quiet = 1;
                else if (c == 'o' || c == 'n')
                    ; /* always overwrite */
                else if (c == 'd') {
                    if (argv[i][k + 1] != '\0') {
                        destdir = argv[i] + k + 1;
                        break;
                    }
                    if (i + 1 >= argc) {
                        u_err("-d needs a directory", NULL);
                        wc_exit(1);
                    }
                    destdir = argv[++i];
                    break;
                } else {
                    u_err("invalid option '-", argv[i] + k);
                    wc_exit(1);
                }
            }
            continue;
        }
        if (archive == NULL) {
            archive = argv[i];
            first_extra = i + 1;
            break;
        }
    }
    if (archive == NULL) {
        wc_puts("usage: unzip [-l] [-d DIR] ARCHIVE\n");
        wc_exit(1);
    }
    if (destdir == NULL && first_extra < argc)
        destdir = argv[first_extra];
    if (destdir == NULL)
        destdir = "/tmp";
    if (!u_valid_dest(destdir)) {
        u_err("bad destination directory", NULL);
        wc_exit(1);
    }
    unsigned dl = (unsigned)wc_strlen(destdir);
    if (dl >= sizeof dest) {
        u_err("destination too long", NULL);
        wc_exit(1);
    }
    for (unsigned i = 0; i < dl; i++)
        dest[i] = destdir[i];
    while (dl > 1 && dest[dl - 1] == '/')
        dest[--dl] = '\0';
    dest[dl] = '\0';

    unsigned long len = 0;
    long rr = u_read_all(archive, zip_in, UNZIP_IN_MAX, &len);
    if (rr == -WC_ENOSPC) {
        u_err("archive larger than the 1 MiB buffer", NULL);
        wc_exit(4);
    }
    if (rr != 0) {
        u_err("cannot read archive: ", archive);
        wc_exit(2);
    }
    if (len < 22) {
        u_err("not a zip archive: ", archive);
        wc_exit(3);
    }

    unsigned long lowest = len > 65557UL ? len - 65557UL : 0;
    unsigned long eocd = 0;
    int found = 0;
    for (unsigned long pos = len - 22UL + 1UL; pos > lowest; pos--) {
        unsigned long p = pos - 1UL;
        if (zip_in[p] == 'P' && zip_in[p + 1] == 'K' &&
            zip_in[p + 2] == 5 && zip_in[p + 3] == 6) {
            eocd = p;
            found = 1;
            break;
        }
    }
    if (!found) {
        u_err("not a zip archive (no end of central directory): ", archive);
        wc_exit(3);
    }
    unsigned count = u_le16(zip_in + eocd + 10);
    unsigned long cd_size = u_le32(zip_in + eocd + 12);
    unsigned long cd_off = u_le32(zip_in + eocd + 16);
    if (cd_off > len || cd_size > len - cd_off) {
        u_err("corrupt central directory", NULL);
        wc_exit(3);
    }

    if (list) {
        unsigned n = u_add_str(0, "Archive:  ");
        n = u_add_str(n, archive);
        u_print_line(n);
        u_say("  Length      Date    Time    Name");
        u_say("---------  ---------- -----   ----");
    } else if (!quiet) {
        (void)ut_mkdir_p(dest);
    }

    unsigned long off = cd_off;
    unsigned files = 0, failed = 0;
    unsigned long total = 0;
    for (unsigned idx = 0; idx < count; idx++) {
        if (off + 46 > len || zip_in[off] != 'P' || zip_in[off + 1] != 'K' ||
            zip_in[off + 2] != 1 || zip_in[off + 3] != 2) {
            u_err("corrupt central directory entry", NULL);
            failed++;
            break;
        }
        unsigned flags = u_le16(zip_in + off + 8);
        unsigned method = u_le16(zip_in + off + 10);
        unsigned dtime = u_le16(zip_in + off + 12);
        unsigned ddate = u_le16(zip_in + off + 14);
        unsigned long crc = u_le32(zip_in + off + 16);
        unsigned long csize = u_le32(zip_in + off + 20);
        unsigned long usize = u_le32(zip_in + off + 24);
        unsigned nlen = u_le16(zip_in + off + 28);
        unsigned elen = u_le16(zip_in + off + 30);
        unsigned clen = u_le16(zip_in + off + 32);
        unsigned long eattr = u_le32(zip_in + off + 38);
        unsigned long lho = u_le32(zip_in + off + 42);
        const unsigned char *namep = zip_in + off + 46;
        if (off + 46UL + nlen + elen + clen > len) {
            u_err("bad central directory entry length", NULL);
            failed++;
            break;
        }
        off += 46UL + nlen + elen + clen;
        (void)flags;

        int cls = u_classify(namep, nlen);
        if (cls == 0) {
            u_err("refused unsafe entry name", NULL);
            failed++;
            continue;
        }
        if (list) {
            unsigned n = u_add_pad(0, usize, 9);
            n = u_add_str(n, "  ");
            unsigned year = 1980U + ((ddate >> 9) & 0x7F);
            unsigned mon = (ddate >> 5) & 0x0F;
            unsigned day = ddate & 0x1F;
            unsigned hh = (dtime >> 11) & 0x1F;
            unsigned mm = (dtime >> 5) & 0x3F;
            n = u_add_dec(n, year);
            n = u_add_str(n, "-");
            if (mon < 10)
                n = u_add_str(n, "0");
            n = u_add_dec(n, mon);
            n = u_add_str(n, "-");
            if (day < 10)
                n = u_add_str(n, "0");
            n = u_add_dec(n, day);
            n = u_add_str(n, " ");
            if (hh < 10)
                n = u_add_str(n, "0");
            n = u_add_dec(n, hh);
            n = u_add_str(n, ":");
            if (mm < 10)
                n = u_add_str(n, "0");
            n = u_add_dec(n, mm);
            n = u_add_str(n, "   ");
            n = u_add_str(n, nm);
            u_print_line(n);
            files++;
            total += usize;
            continue;
        }

        if (!u_build_outpath(dest, nm)) {
            u_err("path too long: ", nm);
            failed++;
            continue;
        }
        if (cls == 2) {
            (void)ut_mkdir_p(outpath);
            continue;
        }
        if (lho + 30 > len || zip_in[lho] != 'P' || zip_in[lho + 1] != 'K' ||
            zip_in[lho + 2] != 3 || zip_in[lho + 3] != 4) {
            u_err("bad local header: ", nm);
            failed++;
            continue;
        }
        unsigned lnlen = u_le16(zip_in + lho + 26);
        unsigned lelen = u_le16(zip_in + lho + 28);
        unsigned long dataoff = lho + 30UL + lnlen + lelen;
        if (dataoff > len || csize > len - dataoff) {
            u_err("truncated entry: ", nm);
            failed++;
            continue;
        }
        const unsigned char *raw = zip_in + dataoff;
        const unsigned char *src = raw;
        unsigned long outlen = 0;
        if (method == 0) {
            if (csize != usize || csize > UNZIP_OUT_MAX) {
                u_err("bad stored entry size: ", nm);
                failed++;
                continue;
            }
            outlen = csize;
        } else if (method == 8) {
            if (usize > UNZIP_OUT_MAX) {
                u_err("entry too large for the 1 MiB buffer: ", nm);
                failed++;
                continue;
            }
            unsigned long consumed = 0;
            if (wc_miniz_inflate(raw, csize, outbuf, UNZIP_OUT_MAX,
                                 &outlen, &consumed) != 0) {
                u_err("corrupt deflate stream: ", nm);
                failed++;
                continue;
            }
            if (outlen != usize) {
                u_err("decoded size mismatch: ", nm);
                failed++;
                continue;
            }
            src = outbuf;
        } else {
            u_err("unsupported compression method: ", nm);
            failed++;
            continue;
        }
        unsigned long got_crc = gz_crc32(src, outlen);
        if (got_crc != crc) {
            u_err("CRC mismatch: ", nm);
            failed++;
            continue;
        }

        u_mkdir_parent(outpath);
        long fd = wc_open_flags(outpath, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0) {
            u_err("cannot create: ", outpath);
            failed++;
            continue;
        }
        unsigned long woff = 0;
        int werr = 0;
        while (woff < outlen) {
            long w = wc_write(fd, src + woff, outlen - woff);
            if (w <= 0) {
                werr = 1;
                break;
            }
            woff += (unsigned long)w;
        }
        wc_close(fd);
        if (werr) {
            u_err("write error on: ", outpath);
            failed++;
            continue;
        }
        long long mt = u_dos_to_unix(ddate, dtime);
        if (mt >= 0) {
            struct wc_timespec ts[2];
            ts[0].tv_sec = (int64_t)mt;
            ts[0].tv_nsec = 0;
            ts[1].tv_sec = (int64_t)mt;
            ts[1].tv_nsec = 0;
            (void)wc_utimensat(outpath, ts, 0);
        }
        unsigned long mode = (eattr >> 16) & 0777UL;
        if (mode != 0)
            (void)wc_chmod(outpath, (long)mode);
        files++;
        total += outlen;
        if (!quiet) {
            unsigned n = u_add_str(0, "unzip: extracted ");
            n = u_add_str(n, nm);
            n = u_add_str(n, " (");
            n = u_add_dec(n, outlen);
            n = u_add_str(n, " b)");
            u_print_line(n);
        }
    }

    if (list) {
        u_say("---------                     -------");
        unsigned n = u_add_pad(0, total, 9);
        n = u_add_str(n, "                     ");
        n = u_add_dec(n, files);
        n = u_add_str(n, files == 1 ? " file" : " files");
        u_print_line(n);
    } else if (!quiet) {
        unsigned n = u_add_str(0, "unzip: ");
        n = u_add_dec(n, files);
        n = u_add_str(n, " files, ");
        n = u_add_dec(n, total);
        n = u_add_str(n, " bytes into ");
        n = u_add_str(n, dest);
        if (failed) {
            n = u_add_str(n, ", failed ");
            n = u_add_dec(n, failed);
        }
        u_print_line(n);
    }
    wc_exit(failed ? 1 : 0);
}
