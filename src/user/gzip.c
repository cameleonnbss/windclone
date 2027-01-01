/* WindClone — /bin/gzip and /bin/gunzip (same binary, argv[0] selects the
 * default mode).  Real gzip format with DEFLATE compression/decompression
 * from src/user/gzip_core.h.
 *
 *   gzip [-cdfkt123456789] [FILE...]
 *   gunzip [-cfkt] [FILE...]
 *
 *   -c  write to stdout, keep inputs
 *   -d  decompress (default for gunzip)
 *   -k  keep the input file after writing the output
 *   -f  overwrite an existing output file
 *   -t  test integrity only (decompress, write nothing, keep inputs)
 *   -1..-9 accepted (compression is fixed-Huffman; level is currently a no-op)
 *
 * No FILE reads stdin and writes stdout.  Exit status: 0 success, 1 error.
 * Locked buffers: input up to 1 MiB, output up to 1.25 MiB (WindClone tmpfs
 * files are capped at 512 KiB, so this covers normal use and leaves room for
 * fixed-Huffman expansion).
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "gzip_core.h"

#define GZ_IN_MAX  (1024UL * 1024UL)
#define GZ_OUT_MAX (1024UL * 1024UL + 256UL * 1024UL)

static unsigned char gz_in[GZ_IN_MAX];
static unsigned char gz_out[GZ_OUT_MAX];

static void gz_err(const char *a, const char *b)
{
    ut_err("gzip: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static int gz_str_ends(const char *s, const char *suffix)
{
    unsigned long ls = wc_strlen(s), lf = wc_strlen(suffix);
    if (lf > ls)
        return 0;
    return wc_streq(s + (ls - lf), suffix);
}

/* Read a whole descriptor into buf.  Returns byte count, or -1 on error. */
static long gz_read_all(long fd, unsigned char *buf, unsigned long cap,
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

static int gz_write_all(long fd, const unsigned char *buf, unsigned long len)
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

static void gz_report_core(int code, int decompress)
{
    if (code == GZ_ERR_CRC) {
        gz_err("CRC check failed", NULL);
    } else if (code == GZ_ERR_TRUNC) {
        gz_err("unexpected end of file", NULL);
    } else if (code == GZ_ERR_OUTPUT) {
        gz_err("output too large for the 1.25 MiB buffer", NULL);
    } else if (code == GZ_ERR_FORMAT) {
        gz_err(decompress ? "not in gzip format or corrupt data"
                          : "compression error", NULL);
    } else {
        gz_err("operation failed", NULL);
    }
}

struct gz_opts {
    int decompress;
    int to_stdout;
    int keep;
    int force;
    int test;
};

/* Process one file path ("-" means stdin).  Returns 0 or -1. */
static int gz_process(const char *path, const struct gz_opts *o)
{
    int from_stdin = wc_streq(path, "-");
    long in_fd;
    if (from_stdin) {
        if (!wc_stdin_piped()) {
            gz_err("stdin here is the keyboard", NULL);
            return -1;
        }
        in_fd = STDIN_FILENO;
    } else {
        in_fd = wc_open(path);
        if (in_fd < 0) {
            gz_err("cannot open '", path);
            return -1;
        }
    }
    int too_big = 0;
    long n = gz_read_all(in_fd, gz_in, GZ_IN_MAX, &too_big);
    if (!from_stdin && in_fd >= 0 && in_fd != STDIN_FILENO)
        wc_close(in_fd);
    if (n < 0) {
        if (too_big)
            gz_err("input larger than the 1 MiB buffer", NULL);
        else
            gz_err("read error on '", path);
        return -1;
    }

    unsigned long outn = 0;
    int rc;
    if (o->decompress) {
        rc = gz_decompress_multi(gz_in, (unsigned long)n, gz_out, GZ_OUT_MAX,
                                 &outn);
    } else {
        if ((unsigned long)n > GZ_IN_MAX / 2) {
            gz_err("input too large to compress in one block", NULL);
            return -1;
        }
        rc = gz_compress(gz_in, (unsigned long)n, gz_out, GZ_OUT_MAX, &outn);
    }
    if (rc != GZ_OK) {
        gz_report_core(rc, o->decompress);
        return -1;
    }
    if (o->test)
        return 0;

    if (from_stdin || o->to_stdout) {
        if (gz_write_all(STDOUT_FILENO, gz_out, outn) != 0) {
            gz_err("write error on stdout", NULL);
            return -1;
        }
        return 0;
    }

    char outpath[UT_PATH_MAX];
    if (o->decompress) {
        if (!gz_str_ends(path, ".gz")) {
            gz_err("unknown suffix -- ignored: '", path);
            return -1;
        }
        unsigned long l = wc_strlen(path) - 3;
        if (l == 0 || l >= sizeof outpath) {
            gz_err("bad output name for '", path);
            return -1;
        }
        for (unsigned long k = 0; k < l; k++)
            outpath[k] = path[k];
        outpath[l] = '\0';
    } else {
        unsigned long pl = wc_strlen(path);
        if (pl + 3 >= sizeof outpath) {
            gz_err("output name too long for '", path);
            return -1;
        }
        for (unsigned long k = 0; k < pl; k++)
            outpath[k] = path[k];
        outpath[pl] = '.';
        outpath[pl + 1] = 'g';
        outpath[pl + 2] = 'z';
        outpath[pl + 3] = '\0';
    }

    if (!o->force && ut_exists(outpath)) {
        gz_err("' already exists (use -f to overwrite): ", outpath);
        return -1;
    }
    long out_fd = wc_open_flags(outpath, WC_O_WRONLY | WC_O_CREAT |
                                          WC_O_TRUNC);
    if (out_fd < 0) {
        gz_err("cannot create '", outpath);
        return -1;
    }
    int wr = gz_write_all(out_fd, gz_out, outn);
    wc_close(out_fd);
    if (wr != 0) {
        gz_err("write error on '", outpath);
        return -1;
    }
    (void)wc_chmod(outpath, 0644);
    if (!o->keep)
        (void)wc_unlink(path);
    return 0;
}

static void gz_usage(void)
{
    wc_puts("usage: gzip [-cdfkt123456789] [FILE...]\n"
            "       gunzip [-cfkt] [FILE...]\n"
            "       zcat [-fkt] [FILE...]\n");
    wc_puts("  -c stdout  -d decompress  -k keep input  -f overwrite  -t test\n");
}

void _start(int argc, char **argv)
{
    struct gz_opts o;
    const char *base = argv[0] != NULL ? ut_base(argv[0]) : "gzip";
    o.decompress = wc_streq(base, "gunzip") || wc_streq(base, "zcat");
    o.to_stdout = wc_streq(base, "zcat");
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
            gz_usage();
            wc_exit(0);
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'c') o.to_stdout = 1;
            else if (c == 'd') o.decompress = 1;
            else if (c == 'k') o.keep = 1;
            else if (c == 'f') o.force = 1;
            else if (c == 't') { o.test = 1; o.decompress = 1; }
            else if (c >= '1' && c <= '9') {
                /* accepted; fixed-Huffman compressor has one level */
            } else {
                char bad[3];
                bad[0] = '-';
                bad[1] = c;
                bad[2] = '\0';
                gz_err("invalid option '", bad);
                gz_usage();
                wc_exit(1);
            }
        }
        i++;
    }

    int rc = 0;
    if (i >= argc) {
        if (gz_process("-", &o) != 0)
            rc = 1;
    } else {
        for (; i < argc; i++) {
            if (gz_process(argv[i], &o) != 0)
                rc = 1;
        }
    }
    wc_exit(rc);
}
