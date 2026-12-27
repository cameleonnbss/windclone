/* WindClone — extra /bin/tb applets, adapted from toybox 0.8.12 (0BSD)
 * plus one original applet (unexpand).
 *
 * Sources:
 *   hexdump  toys/pending/hexdump.c, Copyright 2021 Moritz Röhrich
 *            <moritz@ildefons.de> (0BSD)
 *   uuencode toys/posix/uuencode.c, Copyright 2013 Erich Plondke
 *            <toybox@erich.wreck.org> (0BSD)
 *   uudecode toys/posix/uudecode.c, Copyright 2013 Erich Plondke (0BSD)
 *   dos2unix toys/other/dos2unix.c, Copyright 2012 Rob Landley (0BSD)
 *   cksum    toys/posix/cksum.c (+ crc32 alias), Copyright 2008 Rob Landley
 *            (0BSD); CRC table init from toybox lib/lib.c (Rob Landley, 0BSD)
 *   unexpand WindClone original (MIT), inspired by toys/posix/expand.c
 *
 * Modifications for WindClone: wcabi I/O instead of stdio/malloc, static
 * buffers, manual option scanning through tb_getopt, in-place dos2unix
 * through a temporary sibling file, no `hd` alias table duplication.
 *
 * SPDX-License-Identifier: 0BSD (toybox-derived parts) / MIT (unexpand)
 */
#include "toy_compat.h"

/* ====================================================================== */
/* hexdump                                                                */
/* ====================================================================== */

static int hd_b, hd_c, hd_C, hd_d, hd_o, hd_x, hd_v;
static long long hd_n, hd_s;

static const char *hd_printable(unsigned char byte)
{
    switch (byte) {
    case '\0': return "\\0";
    case '\a': return "\\a";
    case '\b': return "\\b";
    case '\t': return "\\t";
    case '\n': return "\\n";
    case '\v': return "\\v";
    case '\f': return "\\f";
    default: return "??";
    }
}

static void hd_dump_line(const unsigned char *lb, int len, unsigned long long addr)
{
    if (!hd_C && !hd_c) {
        tb_printf("%07llx", addr);
        int adv = hd_b ? 1 : 2;
        for (int i = 0; i < len; i += adv) {
            unsigned block;
            if (hd_b || i == len - 1)
                block = lb[i];
            else
                block = (unsigned)lb[i] | ((unsigned)lb[i + 1] << 8);
            if (hd_b)
                tb_printf(" %03o", block);
            else if (hd_d)
                tb_printf(" %05u", block);
            else if (hd_o)
                tb_printf(" %06o", block);
            else
                tb_printf(" %04x", block);
        }
    } else if (hd_C) {
        tb_printf("%08llx", addr);
        for (int i = 0; i < 16; i++) {
            if (!(i % 8))
                tb_putc(' ');
            if (i < len)
                tb_printf(" %02x", lb[i]);
            else
                tb_puts("   ");
        }
        tb_puts("  |");
        for (int i = 0; i < len; i++)
            tb_putc((lb[i] >= ' ' && lb[i] <= '~') ? lb[i] : '.');
        tb_putc('|');
    } else {
        tb_printf("%07llx", addr);
        for (int i = 0; i < len; i++) {
            if (lb[i] >= ' ' && lb[i] <= '~')
                tb_printf("%4c", lb[i]);
            else
                tb_printf("%4s", hd_printable(lb[i]));
        }
    }
    tb_putc('\n');
}

int tb_hexdump(int argc, char **argv)
{
    hd_b = hd_c = hd_C = hd_d = hd_o = hd_x = hd_v = 0;
    if (tb_streq(tb_cur_tool, "hd"))
        hd_C = 1;
    hd_n = 0;
    hd_s = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("bcCdvn:s:ox", &arg)) != -1) {
        switch (c) {
        case 'b': hd_b = 1; break;
        case 'c': hd_c = 1; break;
        case 'C': hd_C = 1; break;
        case 'd': hd_d = 1; break;
        case 'n': hd_n = tb_strtoll(arg, NULL, 10); break;
        case 's': hd_s = tb_strtoll(arg, NULL, 10); break;
        case 'o': hd_o = 1; break;
        case 'v': hd_v = 1; break;
        case 'x': hd_x = 1; break;
        default:
            tb_error("unknown option");
            return 1;
        }
    }
    int ntypes = hd_b + hd_c + hd_C + hd_d + hd_o + hd_x;
    if (ntypes > 1) {
        tb_error("choose one display type");
        return 1;
    }
    if (hd_n < 0 || hd_s < 0) {
        tb_error("negative length");
        return 1;
    }
    int nfiles = argc - tb_optc;
    int rc = 0;
    unsigned long long addr = 0, total = 0;
    unsigned char prev[16];
    int prevlen = 0, prev_valid = 0, squeezed = 0;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        const char *name = nfiles ? argv[tb_optc + pass] : "-";
        long fd = tb_open_ro(name);
        if (fd < 0) {
            tb_error("%s: %s", name, tb_errstr(fd));
            rc = 1;
            continue;
        }
        /* -s: skip bytes from the start of the input, across files */
        while (addr < (unsigned long long)hd_s) {
            char skip[512];
            unsigned long long left = (unsigned long long)hd_s - addr;
            long want = left > sizeof skip ? (long)sizeof skip : (long)left;
            long r = wc_read(fd, skip, (unsigned long)want);
            if (r <= 0)
                break;
            addr += (unsigned long long)r;
        }
        unsigned char lb[16];
        int lbn = 0;
        for (;;) {
            if (hd_n && total >= (unsigned long long)hd_n)
                break;
            long want = 16 - lbn;
            if (hd_n && (unsigned long long)hd_n - total < (unsigned long long)want)
                want = (long)((unsigned long long)hd_n - total);
            long r = wc_read(fd, lb + lbn, (unsigned long)want);
            if (r < 0) {
                tb_error("read error on %s", name);
                rc = 1;
                break;
            }
            if (r == 0)
                break;
            lbn += (int)r;
            total += (unsigned long long)r;
            if (lbn < 16)
                continue;
            /* full 16-byte line: squeeze identical repeated lines unless -v */
            if (!hd_v && prev_valid && lbn == 16 && prevlen == 16 &&
                tb_memcmp(lb, prev, 16) == 0) {
                if (!squeezed) {
                    tb_puts("*\n");
                    squeezed = 1;
                }
                addr += 16;
                lbn = 0;
                continue;
            }
            tb_memcpy(prev, lb, 16);
            prevlen = 16;
            prev_valid = 1;
            squeezed = 0;
            hd_dump_line(lb, 16, addr);
            addr += 16;
            lbn = 0;
        }
        if (lbn > 0 && (!hd_n || total <= (unsigned long long)hd_n)) {
            int same = 0;
            if (!hd_v && prev_valid && prevlen == lbn && lbn < 16) {
                /* a final short line that matches the previous start is not
                 * squeezed by hexdump; print it */
                (void)same;
            }
            tb_memcpy(prev, lb, (unsigned long)lbn);
            prevlen = lbn;
            prev_valid = 1;
            hd_dump_line(lb, lbn, addr);
            addr += (unsigned long long)lbn;
        }
        tb_close_ro(fd);
        if (hd_n && total >= (unsigned long long)hd_n)
            break;
    }
    if (hd_C)
        tb_printf("%08llx\n", addr);
    else
        tb_printf("%07llx\n", addr);
    return rc;
}

/* ====================================================================== */
/* unexpand (WindClone original, MIT)                                     */
/* ====================================================================== */

struct up_out {
    char buf[1024];
    int n;
};

static void up_flush(struct up_out *o)
{
    if (o->n > 0) {
        tb_write_all(STDOUT_FILENO, o->buf, (unsigned long)o->n);
        o->n = 0;
    }
}

static void up_put(struct up_out *o, char c)
{
    if (o->n == (int)sizeof o->buf)
        up_flush(o);
    o->buf[o->n++] = c;
}

struct up_state {
    struct up_out o;
    long tabstop;
    int all;
    int leading;
    long col;
    long spaces;
};

static void up_flush_spaces(struct up_state *s)
{
    while (s->spaces > 0) {
        long next = s->col + (s->tabstop - s->col % s->tabstop);
        long need = next - s->col;
        if (s->spaces >= need) {
            up_put(&s->o, '\t');
            s->spaces -= need;
            s->col = next;
        } else {
            up_put(&s->o, ' ');
            s->spaces--;
            s->col++;
        }
    }
}

static int up_stream(long fd, struct up_state *s)
{
    char in[1024];
    for (;;) {
        long r = wc_read(fd, in, sizeof in);
        if (r < 0)
            return -1;
        if (r == 0)
            break;
        for (long i = 0; i < r; i++) {
            char ch = in[i];
            if (ch == '\n') {
                if (s->all || s->leading)
                    up_flush_spaces(s);
                else
                    s->spaces = 0;
                up_put(&s->o, '\n');
                s->col = 0;
                s->leading = 1;
                continue;
            }
            if (!s->all && !s->leading) {
                up_put(&s->o, ch);
                s->col++;
                continue;
            }
            if (ch == ' ') {
                s->spaces++;
                continue;
            }
            if (ch == '\t') {
                if (s->all || s->leading)
                    up_flush_spaces(s);
                else
                    s->spaces = 0;
                up_put(&s->o, '\t');
                s->col += s->tabstop - s->col % s->tabstop;
                if (!s->all)
                    s->leading = 0;
                continue;
            }
            up_flush_spaces(s);
            up_put(&s->o, ch);
            s->col++;
            s->leading = 0;
        }
    }
    if (s->spaces > 0) {
        if (s->all || s->leading)
            up_flush_spaces(s);
        else {
            for (long k = 0; k < s->spaces; k++)
                up_put(&s->o, ' ');
            s->spaces = 0;
        }
    }
    up_flush(&s->o);
    return 0;
}

int tb_unexpand(int argc, char **argv)
{
    int all = 0;
    long tabstop = 8;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("at:", &arg)) != -1) {
        if (c == 'a') all = 1;
        else if (c == 't') {
            tabstop = tb_atol(arg);
            if (tabstop < 1) {
                tb_error("tab size must be positive");
                return 1;
            }
        } else {
            tb_error("unknown option");
            return 1;
        }
    }
    int nfiles = argc - tb_optc;
    int rc = 0;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        long fd = STDIN_FILENO;
        if (nfiles) {
            fd = tb_open_ro(argv[tb_optc + pass]);
            if (fd < 0) {
                tb_error("%s: %s", argv[tb_optc + pass], tb_errstr(fd));
                rc = 1;
                continue;
            }
        }
        struct up_state s;
        s.o.n = 0;
        s.tabstop = tabstop;
        s.all = all;
        s.leading = 1;
        s.col = 0;
        s.spaces = 0;
        if (up_stream(fd, &s) != 0) {
            tb_error("%s: read error", nfiles ? argv[tb_optc + pass] : "-");
            rc = 1;
        }
        tb_close_ro(fd);
    }
    return rc;
}

/* ====================================================================== */
/* uuencode                                                               */
/* ====================================================================== */

int tb_uuencode(int argc, char **argv)
{
    int mime = 0;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("m", &arg)) != -1) {
        if (c == 'm') mime = 1;
        else {
            tb_error("unknown option");
            return 1;
        }
    }
    int nargs = argc - tb_optc;
    if (nargs < 1 || nargs > 2) {
        tb_error("usage: uuencode [-m] [INFILE] ENCODE_FILENAME");
        return 1;
    }
    const char *infile = nargs > 1 ? argv[tb_optc] : NULL;
    const char *outname = argv[tb_optc + (nargs > 1 ? 1 : 0)];
    long fd = infile != NULL ? tb_open_ro(infile) : STDIN_FILENO;
    if (fd < 0) {
        tb_error("%s: %s", infile, tb_errstr(fd));
        return 1;
    }
    static const char b64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    tb_printf("begin%s 744 %s\n", mime ? "-base64" : "", outname);
    unsigned char buf[60];
    long want = mime ? 57 : 45;
    for (;;) {
        long n = 0;
        while (n < want) {
            long r = wc_read(fd, buf + n, (unsigned long)(want - n));
            if (r < 0) {
                tb_close_ro(fd);
                tb_error("read error");
                return 1;
            }
            if (r == 0)
                break;
            n += r;
        }
        if (n == 0)
            break;
        if (!mime)
            tb_putc((int)n + 32);
        for (long off = 0; off < n; off += 3) {
            int bytes = (int)(n - off);
            if (bytes > 3)
                bytes = 3;
            unsigned x = 0;
            for (int j = 0; j < bytes; j++)
                x |= ((unsigned)buf[off + j]) << (8 * (2 - j));
            for (int j = 0; j < 4; j++) {
                unsigned out = (x >> ((3 - j) * 6)) & 0x3f;
                if (mime)
                    tb_putc(j > bytes ? '=' : b64[out]);
                else
                    tb_putc(out ? (int)out + 0x20 : '`');
            }
        }
        tb_putc('\n');
        if (n < want)
            break;
    }
    tb_puts(mime ? "====\n" : "end\n");
    tb_close_ro(fd);
    return 0;
}

/* ====================================================================== */
/* uudecode                                                               */
/* ====================================================================== */

int tb_uudecode(int argc, char **argv)
{
    const char *outarg = NULL;
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    while ((c = tb_getopt("o:", &arg)) != -1) {
        if (c == 'o') outarg = arg;
        else {
            tb_error("unknown option");
            return 1;
        }
    }
    if (argc - tb_optc > 1) {
        tb_error("too many arguments");
        return 1;
    }
    const char *inname = argc - tb_optc == 1 ? argv[tb_optc] : NULL;
    long ifd = inname != NULL ? tb_open_ro(inname) : STDIN_FILENO;
    if (ifd < 0) {
        tb_error("%s: %s", inname, tb_errstr(ifd));
        return 1;
    }
    struct tb_lines rd;
    tb_lines_init(&rd, ifd);
    char line[1024];
    int m = -1;
    char outname[256] = "";
    unsigned mode = 0;
    int got = 0;
    while (tb_getline(&rd, line, (int)sizeof line)) {
        int n = 0;
        if (tb_strncmp(line, "begin ", 6) == 0) {
            m = 0;
            n = 6;
        } else if (tb_strncmp(line, "begin-base64 ", 13) == 0) {
            m = 1;
            n = 13;
        } else
            continue;
        const char *p = line + n;
        while (*p == ' ')
            p++;
        while (*p >= '0' && *p <= '7') {
            mode = mode * 8 + (unsigned)(*p - '0');
            p++;
        }
        while (*p == ' ')
            p++;
        int k = 0;
        while (*p != '\0' && k < (int)sizeof outname - 1)
            outname[k++] = *p++;
        outname[k] = '\0';
        got = 1;
        break;
    }
    if (!got) {
        tb_error("no begin line");
        tb_close_ro(ifd);
        return 1;
    }
    long ofd;
    if (outarg != NULL && tb_streq(outarg, "-"))
        ofd = STDOUT_FILENO;
    else {
        const char *target = outarg != NULL ? outarg : outname;
        ofd = wc_open_flags(target, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (ofd < 0) {
            tb_error("%s: %s", target, tb_errstr(ofd));
            tb_close_ro(ifd);
            return 1;
        }
        if (mode != 0)
            (void)wc_chmod(target, mode);
    }
    int rc = 0, done = 0;
    while (!done && tb_getline(&rd, line, (int)sizeof line)) {
        if (tb_streq(line, m ? "====" : "end") ||
            (m && tb_strncmp(line, "====", 4) == 0))
            break;
        unsigned char out[512];
        int olen = 0;
        const char *in = line;
        if (m) {
            int x = 0, bits = 0;
            for (; *in != '\0'; in++) {
                int v;
                char ch = *in;
                if (ch == '=') break;
                if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
                else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
                else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
                else if (ch == '+') v = 62;
                else if (ch == '/') v = 63;
                else if (ch == '\r' || ch == ' ')
                    continue;
                else {
                    rc = 1;
                    goto bad;
                }
                x = (x << 6) | v;
                bits += 6;
                if (bits >= 8) {
                    bits -= 8;
                    out[olen++] = (unsigned char)(x >> bits);
                    x &= (1 << bits) - 1;
                }
            }
        } else {
            if (*in == '\0')
                continue;
            int olen_want = (int)((unsigned char)*in++ - 32) & 0x3f;
            while (olen < olen_want) {
                int grp[4];
                int k;
                for (k = 0; k < 4; k++) {
                    if (*in == '\0')
                        break;
                    grp[k] = ((unsigned char)*in++ - 32) & 0x3f;
                }
                if (k < 4)
                    for (; k < 4; k++)
                        grp[k] = 0;
                unsigned x = ((unsigned)grp[0] << 18) | ((unsigned)grp[1] << 12) |
                             ((unsigned)grp[2] << 6) | (unsigned)grp[3];
                for (int k2 = 0; k2 < 3 && olen < olen_want; k2++)
                    out[olen++] = (unsigned char)(x >> (16 - 8 * k2));
            }
        }
        if (olen > 0) {
            tb_write_all(ofd, out, (unsigned long)olen);
            if (ofd == STDOUT_FILENO) {
                /* flushed above */
            }
        }
        continue;
bad:
        tb_error("bad line");
        done = rc = 1;
    }
    if (ofd != STDOUT_FILENO)
        wc_close(ofd);
    tb_close_ro(ifd);
    return rc;
}

/* ====================================================================== */
/* dos2unix / unix2dos                                                    */
/* ====================================================================== */

static int d2u_convert(long ifd, long ofd, int unix2dos)
{
    char in[2048], out[2050];
    int catch = 0;
    for (;;) {
        long r = wc_read(ifd, in, sizeof in);
        if (r < 0)
            return -1;
        if (r == 0)
            break;
        int on = 0;
        for (long i = 0; i < r; i++) {
            char x = in[i];
            if (catch) {
                if (unix2dos || x != '\n')
                    out[on++] = '\r';
                catch = 0;
            } else if (unix2dos && x == '\n') {
                out[on++] = '\r';
            }
            if (x == '\r')
                catch = 1;
            else
                out[on++] = x;
        }
        if (on > 0)
            tb_write_all(ofd, out, (unsigned long)on);
    }
    if (catch)
        tb_write_all(ofd, "\r", 1);
    return 0;
}

int tb_dos2unix(int argc, char **argv)
{
    int unix2dos = tb_cur_tool[0] == 'u';
    if (argc > 1 && (tb_streq(argv[1], "--help") || tb_streq(argv[1], "-h"))) {
        tb_puts(unix2dos ? "usage: unix2dos [FILE...]\n"
                         : "usage: dos2unix [FILE...]\n");
        return 0;
    }
    int nfiles = argc - 1;
    if (nfiles == 0 || (nfiles == 1 && tb_streq(argv[1], "-")))
        return d2u_convert(STDIN_FILENO, STDOUT_FILENO, unix2dos) == 0 ? 0 : 1;
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        const char *path = argv[i];
        if (tb_streq(path, "-")) {
            if (d2u_convert(STDIN_FILENO, STDOUT_FILENO, unix2dos) != 0)
                rc = 1;
            continue;
        }
        long ifd = wc_open(path);
        if (ifd < 0) {
            tb_error("%s: %s", path, tb_errstr(ifd));
            rc = 1;
            continue;
        }
        char tmp[UT_PATH_MAX];
        unsigned long pl = wc_strlen(path);
        if (pl + 8 >= sizeof tmp) {
            tb_error("%s: name too long", path);
            wc_close(ifd);
            rc = 1;
            continue;
        }
        tb_memcpy(tmp, path, pl);
        tb_memcpy(tmp + pl, ".d2u~", 6);
        long ofd = wc_open_flags(tmp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (ofd < 0) {
            tb_error("%s: %s", tmp, tb_errstr(ofd));
            wc_close(ifd);
            rc = 1;
            continue;
        }
        int r = d2u_convert(ifd, ofd, unix2dos);
        wc_close(ifd);
        wc_close(ofd);
        if (r != 0) {
            tb_error("%s: read/write error", path);
            wc_unlink(tmp);
            rc = 1;
            continue;
        }
        /* WindClone rename() refuses an existing target: unlink first. */
        (void)wc_unlink(path);
        long mv = wc_rename(tmp, path);
        if (mv < 0) {
            tb_error("%s: %s", path, tb_errstr(mv));
            wc_unlink(tmp);
            rc = 1;
        }
    }
    return rc;
}

/* ====================================================================== */
/* cksum / crc32                                                          */
/* ====================================================================== */

static void ck_crc_init(unsigned *table, int little)
{
    for (unsigned i = 0; i < 256; i++) {
        unsigned j, c = little ? i : i << 24;
        for (j = 8; j; j--) {
            if (little)
                c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
            else
                c = (c & 0x80000000u) ? (c << 1) ^ 0x04c11db7u : c << 1;
        }
        table[i] = c;
    }
}

static void ck_one(long fd, const char *name, int show_name, int hex, int pre,
                   int post, int little, int no_len)
{
    unsigned table[256], crc = pre ? ~0u : 0u;
    unsigned long long llen = 0;
    ck_crc_init(table, little);
    unsigned char buf[1024];
    int done = 0;
    while (!done) {
        long len = wc_read(fd, buf, sizeof buf);
        if (len < 0) {
            tb_error("%s: read error", show_name ? name : "-");
            return;
        }
        if (len == 0) {
            if (!no_len) {
                unsigned long long l = llen;
                len = 0;
                while (l) {
                    buf[len++] = (unsigned char)l;
                    l >>= 8;
                }
            } else
                len = 0;
            done = 1;
        } else
            llen += (unsigned long long)len;
        for (long i = 0; i < len; i++) {
            if (little)
                crc = table[(crc ^ buf[i]) & 0xff] ^ (crc >> 8);
            else
                crc = (crc << 8) ^ table[(crc >> 24) ^ buf[i]];
        }
    }
    unsigned val = post ? ~crc : crc;
    if (hex)
        tb_printf("%08x", val);
    else
        tb_printf("%u", val);
    if (!no_len)
        tb_printf(" %llu", llen);
    if (show_name)
        tb_printf(" %s", name);
    tb_putc('\n');
}

int tb_cksum(int argc, char **argv)
{
    int hex = 0, post = 1, pre = 0, little = 0, no_len = 0;
    int is_crc32 = tb_streq(tb_cur_tool, "crc32");
    tb_getopt_init(argc, argv);
    const char *arg = NULL;
    int c;
    if (!is_crc32) {
        while ((c = tb_getopt("HIPLN", &arg)) != -1) {
            if (c == 'H') hex = 1;
            else if (c == 'I') post = 0;
            else if (c == 'P') pre = 1;
            else if (c == 'L') little = 1;
            else if (c == 'N') no_len = 1;
            else {
                tb_error("unknown option");
                return 1;
            }
        }
    } else {
        hex = no_len = pre = little = 1;
    }
    int nfiles = argc - tb_optc;
    int rc = 0;
    for (int pass = 0; pass < (nfiles ? nfiles : 1); pass++) {
        const char *name = nfiles ? argv[tb_optc + pass] : "-";
        long fd = tb_open_ro(name);
        if (fd < 0) {
            tb_error("%s: %s", name, tb_errstr(fd));
            rc = 1;
            continue;
        }
        ck_one(fd, name, nfiles != 0, hex, pre, post, little, no_len);
        tb_close_ro(fd);
    }
    return rc;
}
