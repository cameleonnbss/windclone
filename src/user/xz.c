/* WindClone — /bin/xz, /bin/unxz, /bin/xzcat.
 *
 * Real .xz container format through src/user/xz_core.h: decompression is
 * xz-embedded (0BSD, CRC32/CRC64/SHA-256 and BCJ filters), creation writes a
 * valid .xz stream with LZMA2 uncompressed chunks (no size gain, but GNU xz,
 * xz-embedded and Python lzma read it and our decoder reads their output).
 *
 *   xz [-cdfkt123456789] [FILE...]
 *   unxz [-cfkt] [FILE...]
 *   xzcat [-fkt] [FILE...]
 *
 *   -c  write to stdout, keep inputs
 *   -d  decompress (default for unxz/xzcat)
 *   -k  keep the input file after writing the output
 *   -f  overwrite an existing output file
 *   -t  test integrity only (decompress, write nothing, keep inputs)
 *   -1..-9 accepted (the encoder has one setting)
 *
 * No FILE reads stdin and writes stdout.  Exit status: 0 success, 1 error.
 * Buffers: input up to 1 MiB, output up to 1.25 MiB.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "xz_core.h"

#define XZ_IN_MAX  (1024UL * 1024UL)
#define XZ_OUT_MAX (1024UL * 1024UL + 256UL * 1024UL)

static unsigned char xz_in[XZ_IN_MAX];
static unsigned char xz_out[XZ_OUT_MAX];

static void xz_err(const char *a, const char *b)
{
    ut_err("xz: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static int xz_str_ends(const char *s, const char *suffix)
{
    unsigned long ls = wc_strlen(s), lf = wc_strlen(suffix);
    if (lf > ls)
        return 0;
    return wc_streq(s + (ls - lf), suffix);
}

static long xz_read_all(long fd, unsigned char *buf, unsigned long cap,
                        int *too_big)
{
    unsigned long n = 0;
    *too_big = 0;
    for (;;) {
        if (n >= cap) {
            unsigned char probe;
            long r = wc_read(fd, &probe, 1);
            if (r > 0)
                *too_big = 1;
            return -1;
        }
        long r = wc_read(fd, buf + n, cap - n);
        if (r < 0)
            return -1;
        if (r == 0)
            break;
        n += (unsigned long)r;
    }
    return (long)n;
}

static int xz_write_all(long fd, const unsigned char *buf, unsigned long len)
{
    unsigned long off = 0;
    while (off < len) {
        long r = wc_write(fd, buf + off, len - off);
        if (r <= 0)
            return -1;
        off += (unsigned long)r;
    }
    return 0;
}

struct xz_opts {
    int decompress;
    int to_stdout;
    int keep;
    int force;
    int test;
};

static int xz_process(const char *path, const struct xz_opts *o)
{
    int from_stdin = wc_streq(path, "-");
    long in_fd;
    if (from_stdin) {
        if (!wc_stdin_piped()) {
            xz_err("stdin here is the keyboard", NULL);
            return -1;
        }
        in_fd = STDIN_FILENO;
    } else {
        in_fd = wc_open(path);
        if (in_fd < 0) {
            xz_err("cannot open '", path);
            return -1;
        }
    }
    int too_big = 0;
    long n = xz_read_all(in_fd, xz_in, XZ_IN_MAX, &too_big);
    if (!from_stdin && in_fd != STDIN_FILENO)
        wc_close(in_fd);
    if (n < 0) {
        if (too_big)
            xz_err("input larger than the 1 MiB buffer", NULL);
        else
            xz_err("read error on '", path);
        return -1;
    }

    unsigned long outn = 0;
    int rc;
    if (o->decompress) {
        rc = wc_xz_decompress(xz_in, (unsigned long)n, xz_out, XZ_OUT_MAX,
                              &outn);
    } else {
        rc = wc_xz_compress(xz_in, (unsigned long)n, xz_out, XZ_OUT_MAX,
                            &outn);
    }
    if (rc != 0) {
        xz_err(o->decompress ? "not in xz format or corrupt data"
                             : "compression error", NULL);
        return -1;
    }
    if (o->test)
        return 0;

    if (from_stdin || o->to_stdout) {
        if (xz_write_all(STDOUT_FILENO, xz_out, outn) != 0) {
            xz_err("write error on stdout", NULL);
            return -1;
        }
        return 0;
    }

    char outpath[UT_PATH_MAX];
    if (o->decompress) {
        if (!xz_str_ends(path, ".xz")) {
            xz_err("unknown suffix -- ignored: '", path);
            return -1;
        }
        unsigned long l = wc_strlen(path) - 3;
        if (l == 0 || l >= sizeof outpath) {
            xz_err("bad output name for '", path);
            return -1;
        }
        for (unsigned long k = 0; k < l; k++)
            outpath[k] = path[k];
        outpath[l] = '\0';
    } else {
        unsigned long pl = wc_strlen(path);
        if (pl + 3 >= sizeof outpath) {
            xz_err("output name too long for '", path);
            return -1;
        }
        for (unsigned long k = 0; k < pl; k++)
            outpath[k] = path[k];
        outpath[pl] = '.';
        outpath[pl + 1] = 'x';
        outpath[pl + 2] = 'z';
        outpath[pl + 3] = '\0';
    }

    if (!o->force && ut_exists(outpath)) {
        xz_err("' already exists (use -f to overwrite): ", outpath);
        return -1;
    }
    long out_fd = wc_open_flags(outpath, WC_O_WRONLY | WC_O_CREAT |
                                          WC_O_TRUNC);
    if (out_fd < 0) {
        xz_err("cannot create '", outpath);
        return -1;
    }
    int wr = xz_write_all(out_fd, xz_out, outn);
    wc_close(out_fd);
    if (wr != 0) {
        xz_err("write error on '", outpath);
        return -1;
    }
    (void)wc_chmod(outpath, 0644);
    if (!o->keep)
        (void)wc_unlink(path);
    return 0;
}

static void xz_usage(void)
{
    wc_puts("usage: xz [-cdfkt123456789] [FILE...]\n"
            "       unxz [-cfkt] [FILE...]\n"
            "       xzcat [-fkt] [FILE...]\n");
    wc_puts("  -c stdout  -d decompress  -k keep input  -f overwrite  -t test\n");
}

void _start(int argc, char **argv)
{
    struct xz_opts o;
    const char *base = argv[0] != NULL ? ut_base(argv[0]) : "xz";
    o.decompress = wc_streq(base, "unxz") || wc_streq(base, "xzcat");
    o.to_stdout = wc_streq(base, "xzcat");
    o.keep = 0;
    o.force = 0;
    o.test = 0;

    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "--help")) {
            xz_usage();
            wc_exit(0);
        }
        if (wc_streq(argv[i], "--decompress")) {
            o.decompress = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--stdout") || wc_streq(argv[i], "--to-stdout")) {
            o.to_stdout = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--keep")) {
            o.keep = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--force")) {
            o.force = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--test")) {
            o.test = 1;
            o.decompress = 1;
            i++;
            continue;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'c')
                o.to_stdout = 1;
            else if (c == 'd')
                o.decompress = 1;
            else if (c == 'k')
                o.keep = 1;
            else if (c == 'f')
                o.force = 1;
            else if (c == 't') {
                o.test = 1;
                o.decompress = 1;
            } else if (c >= '1' && c <= '9') {
                /* accepted; encoder has one setting */
            } else {
                char bad[3];
                bad[0] = '-';
                bad[1] = c;
                bad[2] = '\0';
                xz_err("invalid option '", bad);
                xz_usage();
                wc_exit(1);
            }
        }
        i++;
    }

    int rc = 0;
    if (i >= argc) {
        if (xz_process("-", &o) != 0)
            rc = 1;
    } else {
        for (; i < argc; i++) {
            if (xz_process(argv[i], &o) != 0)
                rc = 1;
        }
    }
    wc_exit(rc);
}
