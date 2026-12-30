/* WindClone — /bin/sort: cmd's SORT, an ordering pass over the file layer.
 *
 * fc compares two files, find pulls the lines that carry a text; the verb that
 * arranges them is the one a person reaches for to read a list straight.
 * Windows' `SORT` is exactly that: it reads a file and prints its lines in
 * order. This is that verb, on the same open() path copy, fc and find already
 * proved, so it reaches both the read-only initrd and the writable store.
 *
 * Why the comparison is a plain byte order and not a locale collation: cmd's
 * default dictionary order folds case and consults the /L codepage, which is a
 * promise this libc-less kernel cannot keep honestly for every byte. A
 * byte-for-byte order (compare, and when one line is a prefix of the other the
 * shorter comes first) is total, deterministic, and — most importantly for a
 * test — reproducible: the harness sorts the same lines with Python's own
 * byte order and requires the program to agree, so the claim is arithmetic and
 * not a sentence.
 *
 * Why a line cap and not just a byte cap: SORT_MAX is how much text this run
 * can hold, but the reorder itself is O(n^2) and needs one index slot per line,
 * so SORT_LINES bounds the *count* independently. A file that fits in bytes but
 * has more lines than that (the specimen source is one) is refused with its
 * line count rather than half-sorted — a partial order would look like an answer.
 *
 * Why /r and nothing else: cmd's /R reverses, which is the only switch that is
 * a pure reading of the same sorted result. The column switches ( /+n ) count
 * fixed-width columns this flat, textual store does not promise, so they are
 * left out rather than half-implemented.
 *
 * The exit code is cmd's shape, like fc and find: 0 when the file was sorted
 * and printed, 2 for a wrong command line or a file that cannot be read, is too
 * big, or has too many lines.
 *
 * The words on screen are French, like every other window in this OS. The lines
 * it logs are English, because they are the lines CI greps.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"
#include "cu_core.h"

#define SORT_MAX        32768
#define SORT_PATH_MAX   40
#define SORT_CHUNK      512
#define SORT_LINES      32   /* index slots; also the reorder's own ceiling */

#define SORT_EXIT_OK      0
#define SORT_EXIT_USAGE   2   /* no file, or a refused path */
#define SORT_EXIT_NOFILE  2   /* a file could not be opened or read */
#define SORT_EXIT_BIG     2   /* a file is larger than this program can hold */
#define SORT_EXIT_MANY    2   /* more lines than there are index slots */

static char buf[SORT_MAX];
static char path[SORT_PATH_MAX];
static char line[64];
static char chunk[SORT_CHUNK];
static unsigned starts[SORT_LINES];
static unsigned lens[SORT_LINES];
static unsigned order[SORT_LINES];
static int reverse;

/* Absolute path, letters digits _ . / - only, no "..". */
static int valid_path(const char *s)
{
    unsigned n = 0;

    if (s[0] != '/')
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
        if (n + 1 >= SORT_PATH_MAX)
            return 0;
        path[n] = c;
    }
    if (n == 1)
        return 0;
    path[n] = '\0';
    return 1;
}

static void say_len(unsigned n)
{
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void say(const char *s)
{
    say_len(wc_app_str(line, 0, s));
}

static void say_pid(unsigned n)
{
    n = wc_app_str(line, n, " pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    say_len(n);
}

/* Is line index `ia` strictly before `ib` in byte order? Compare the common
 * length byte by byte; when one is a prefix of the other the shorter sorts
 * first. This is the whole ordering, and Python's sorted() over the same lines
 * uses the same rule, which is what makes the test's cross-check exact. */
static int less(unsigned ia, unsigned ib)
{
    unsigned a = starts[ia], la = lens[ia];
    unsigned b = starts[ib], lb = lens[ib];
    unsigned m = la < lb ? la : lb;
    unsigned k;

    for (k = 0; k < m; k++) {
        unsigned char ca = (unsigned char)buf[a + k];
        unsigned char cb = (unsigned char)buf[b + k];
        if (ca != cb)
            return ca < cb;
    }
    return la < lb;
}

/* Read `p` whole into buf. Returns the length, -1 unopenable/unreadable, -2
 * bigger than SORT_MAX. */
/* Read the pipeline's whole output into buf, under SORT_MAX and the same
 * refusals as slurp(). `sort` with no file is cmd's spelling of "sort standard
 * input", and `a | sort` is the pipeline that makes it useful here. The shell
 * binds stdin only when it really is a pipe; wc_stdin_piped() is how this
 * program knows, so a bare `sort` at a prompt refuses instead of waiting for a
 * keystroke it cannot end. */
static long slurp_stdin(void)
{
    unsigned long len = 0;

    path[0] = '-';
    path[1] = '\0';
    for (;;) {
        unsigned long room = SORT_MAX - len;
        long got;

        if (room == 0) {
            unsigned long extra = 0;
            long more = wc_read(STDIN_FILENO, chunk, SORT_CHUNK);

            while (more > 0) {
                extra += (unsigned long)more;
                more = wc_read(STDIN_FILENO, chunk, SORT_CHUNK);
            }
            if (more < 0) {
                unsigned n = wc_app_str(line, 0, "sort: read failed on stdin, error ");
                n = wc_app_signed(line, n, more);
                say_pid(n);
                return -1;
            }
            if (extra == 0)
                break;
            {
                unsigned n = wc_app_str(line, 0, "sort: too big, ");
                n = wc_app_dec(line, n, SORT_MAX + extra);
                n = wc_app_str(line, n, " bytes on stdin");
                say_pid(n);
            }
            return -2;
        }
        if (room > SORT_CHUNK)
            room = SORT_CHUNK;
        got = wc_read(STDIN_FILENO, chunk, room);
        if (got < 0) {
            unsigned n = wc_app_str(line, 0, "sort: read failed on stdin, error ");
            n = wc_app_signed(line, n, got);
            say_pid(n);
            return -1;
        }
        if (got == 0)
            break;
        for (long i = 0; i < got; i++)
            buf[len + (unsigned long)i] = chunk[i];
        len += (unsigned long)got;
    }
    return (long)len;
}

static long slurp(const char *p)
{
    long fd = wc_open(p);
    unsigned long len = 0;

    if (fd < 0) {
        unsigned n = wc_app_str(line, 0, "sort: cannot open ");
        n = wc_app_str(line, n, p);
        n = wc_app_str(line, n, ", error ");
        n = wc_app_signed(line, n, fd);
        say_pid(n);
        return -1;
    }
    for (;;) {
        unsigned long room = SORT_MAX - len;
        long got;

        if (room == 0) {
            unsigned long extra = 0;
            long more = wc_read(fd, chunk, SORT_CHUNK);

            while (more > 0) {
                extra += (unsigned long)more;
                more = wc_read(fd, chunk, SORT_CHUNK);
            }
            wc_close(fd);
            if (more < 0) {
                unsigned n = wc_app_str(line, 0, "sort: read failed on ");
                n = wc_app_str(line, n, p);
                n = wc_app_str(line, n, ", error ");
                n = wc_app_signed(line, n, more);
                say_pid(n);
                return -1;
            }
            if (extra == 0)
                break;
            {
                unsigned n = wc_app_str(line, 0, "sort: too big, ");
                n = wc_app_dec(line, n, SORT_MAX + extra);
                n = wc_app_str(line, n, " bytes at ");
                n = wc_app_str(line, n, p);
                say_pid(n);
            }
            return -2;
        }
        if (room > SORT_CHUNK)
            room = SORT_CHUNK;
        got = wc_read(fd, chunk, room);
        if (got < 0) {
            unsigned n;

            wc_close(fd);
            n = wc_app_str(line, 0, "sort: read failed on ");
            n = wc_app_str(line, n, p);
            n = wc_app_str(line, n, ", error ");
            n = wc_app_signed(line, n, got);
            say_pid(n);
            return -1;
        }
        if (got == 0)
            break;
        for (long i = 0; i < got; i++)
            buf[len + (unsigned long)i] = chunk[i];
        len += (unsigned long)got;
    }
    wc_close(fd);
    return (long)len;
}

/* Split buf[0..len) into lines on '\n'. The newline is a separator, not part of
 * a line, and a single trailing newline does not make an empty last line — the
 * same reading the harness applies in Python. Returns the line count, or -1 if
 * it would overflow SORT_LINES (with the real count said, never a partial sort). */
static long split_lines(unsigned long len)
{
    unsigned i = 0, start = 0, n = 0;

    for (i = 0; i < len; i++) {
        if (buf[i] == '\n') {
            if (n >= SORT_LINES) {
                unsigned k = wc_app_str(line, 0, "sort: too many lines, ");
                k = wc_app_dec(line, k, n + 1);
                k = wc_app_str(line, k, " at ");
                k = wc_app_str(line, k, path);
                say_pid(k);
                return -1;
            }
            starts[n] = start;
            lens[n] = i - start;
            n++;
            start = i + 1;
        }
    }
    if (start < len) {                    /* final line without newline */
        if (n >= SORT_LINES) {
            unsigned k = wc_app_str(line, 0, "sort: too many lines, ");
            k = wc_app_dec(line, k, n + 1);
            k = wc_app_str(line, k, " at ");
            k = wc_app_str(line, k, path);
            say_pid(k);
            return -1;
        }
        starts[n] = start;
        lens[n] = (unsigned)len - start;
        n++;
    }
    return (long)n;
}

/* ---- POSIX sort keys (0.1.819): -t DELIM and -k F[.C][,F[.C]] ---- */
#define SORT_MAXK 8
#define PSORT_LINES 4096
struct skey { int sf, sc, ef, ec; };

static int sk_digits(const char **sp)
{
    const char *s = *sp;
    if (*s < '0' || *s > '9')
        return -1;
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        if (v < 100000) v = v * 10 + (*s - '0');
        s++;
    }
    *sp = s;
    return v;
}

static int sk_parse(const char **sp, struct skey *k)
{
    const char *s = *sp;
    k->sf = sk_digits(&s);
    if (k->sf < 1) return -1;
    k->sc = 1; k->ef = 0; k->ec = 0;
    if (*s == '.') {
        s++;
        k->sc = sk_digits(&s);
        if (k->sc < 1) return -1;
    }
    if (*s == ',') {
        s++;
        k->ef = sk_digits(&s);
        if (k->ef < 1) return -1;
        if (*s == '.') {
            s++;
            k->ec = sk_digits(&s);
            if (k->ec < 1) return -1;
        }
    }
    *sp = s;
    return 0;
}

/* Find field f (1-based) in line[0..len): [fs,fe).  In -t mode the delimiter
 * character separates fields (empty fields count); otherwise runs of blanks
 * separate fields and leading blanks are skipped.  Returns 0 if absent. */
static int sk_field(const char *line, int len, int f, int delim,
                    int *fs, int *fe)
{
    int p = 0;
    if (delim != 0) {
        int cur = 1;
        while (cur < f) {
            if (p >= len) return 0;
            if (line[p] == (char)delim) { p++; cur++; }
            else p++;
        }
        int s = p;
        while (p < len && line[p] != (char)delim) p++;
        *fs = s;
        *fe = p;
        return 1;
    }
    while (p < len && (line[p] == ' ' || line[p] == '\t')) p++;
    int cur = 1;
    while (cur < f) {
        if (p >= len) return 0;
        while (p < len && line[p] != ' ' && line[p] != '\t') p++;
        while (p < len && (line[p] == ' ' || line[p] == '\t')) p++;
        cur++;
    }
    if (p >= len) return 0;
    int s = p;
    while (p < len && line[p] != ' ' && line[p] != '\t') p++;
    *fs = s;
    *fe = p;
    return 1;
}

static void sk_span(const char *line, int len, const struct skey *k, int delim,
                    const char **sp, int *slen)
{
    int fs, fe, ef = len;
    if (!sk_field(line, len, k->sf, delim, &fs, &fe)) {
        *sp = line + len;
        *slen = 0;
        return;
    }
    int start = fs + (k->sc > 0 ? k->sc - 1 : 0);
    if (start > fe) start = fe;
    if (k->ef > 0) {
        int efs, efe;
        if (!sk_field(line, len, k->ef, delim, &efs, &efe)) {
            *sp = line + len;
            *slen = 0;
            return;
        }
        ef = (k->ec > 0) ? efs + k->ec : efe;
        if (ef > efe) ef = efe;
        if (ef > len) ef = len;
    }
    if (ef < start) ef = start;
    *sp = line + start;
    *slen = ef - start;
}

static int sk_fold_ch(unsigned char c, int fold)
{
    if (fold && c >= 'A' && c <= 'Z')
        c = (unsigned char)(c + ('a' - 'A'));
    return c;
}

static int sk_byte_cmp(const char *a, int alen, const char *b, int blen,
                       int fold)
{
    int m = alen < blen ? alen : blen;
    for (int i = 0; i < m; i++) {
        int ca = sk_fold_ch((unsigned char)a[i], fold);
        int cb = sk_fold_ch((unsigned char)b[i], fold);
        if (ca != cb)
            return ca - cb;
    }
    return alen - blen;
}

/* Numeric key comparison -n: leading blanks, sign, digits, optional fraction.
 * A non-numeric key has value 0 (like GNU sort -n). */
static int sk_num_cmp(const char *a, int alen, const char *b, int blen)
{
    int ai = 0, bi = 0;
    while (ai < alen && (a[ai] == ' ' || a[ai] == '\t')) ai++;
    while (bi < blen && (b[bi] == ' ' || b[bi] == '\t')) bi++;
    int an = 0, bn = 0;
    if (ai < alen && (a[ai] == '-' || a[ai] == '+')) { an = a[ai] == '-'; ai++; }
    if (bi < blen && (b[bi] == '-' || b[bi] == '+')) { bn = b[bi] == '-'; bi++; }
    unsigned long long av = 0, bv = 0;
    while (ai < alen && a[ai] >= '0' && a[ai] <= '9') {
        if (av < 100000000000000000ULL) av = av * 10 + (unsigned)(a[ai] - '0');
        ai++;
    }
    while (bi < blen && b[bi] >= '0' && b[bi] <= '9') {
        if (bv < 100000000000000000ULL) bv = bv * 10 + (unsigned)(b[bi] - '0');
        bi++;
    }
    int afp = -1, afl = 0, bfp = -1, bfl = 0;
    if (ai < alen && a[ai] == '.') {
        ai++;
        afp = ai;
        while (ai < alen && a[ai] >= '0' && a[ai] <= '9') ai++;
        afl = ai - afp;
    }
    if (bi < blen && b[bi] == '.') {
        bi++;
        bfp = bi;
        while (bi < blen && b[bi] >= '0' && b[bi] <= '9') bi++;
        bfl = bi - bfp;
    }
    int az = av == 0, bz = bv == 0;
    for (int k = 0; k < afl; k++)
        if (a[afp + k] != '0') az = 0;
    for (int k = 0; k < bfl; k++)
        if (b[bfp + k] != '0') bz = 0;
    if (!az || !bz) {
        if (an != bn) return an ? -1 : 1;
    }
    if (av != bv) {
        int c = av < bv ? -1 : 1;
        return an ? -c : c;
    }
    int m = afl > bfl ? afl : bfl;
    for (int k = 0; k < m; k++) {
        char ca = k < afl ? a[afp + k] : '0';
        char cb = k < bfl ? b[bfp + k] : '0';
        if (ca != cb) {
            int c = ca < cb ? -1 : 1;
            return an ? -c : c;
        }
    }
    return 0;
}

static int sk_human_cmp(const char *a, int alen, const char *b, int blen)
{
    char ta[200], tb[200];
    int na = alen < 199 ? alen : 199;
    int nb = blen < 199 ? blen : 199;
    for (int i = 0; i < na; i++) ta[i] = a[i];
    ta[na] = '\0';
    for (int i = 0; i < nb; i++) tb[i] = b[i];
    tb[nb] = '\0';
    long xv = cub_human_key(ta), yv = cub_human_key(tb);
    return xv < yv ? -1 : xv > yv ? 1 : 0;
}

/* Compare the sort keys of two lines in ascending order (without -r). */
static int psort_cmp(const char *x, int xlen, const char *y, int ylen,
                     const struct skey *keys, int nk, int pn, int ph,
                     int pfold, int delim)
{
    if (nk == 0) {
        if (ph) return sk_human_cmp(x, xlen, y, ylen);
        if (pn) return sk_num_cmp(x, xlen, y, ylen);
        return sk_byte_cmp(x, xlen, y, ylen, pfold);
    }
    for (int k = 0; k < nk; k++) {
        const char *xa, *ya;
        int xl, yl, c;
        sk_span(x, xlen, &keys[k], delim, &xa, &xl);
        sk_span(y, ylen, &keys[k], delim, &ya, &yl);
        if (ph) c = sk_human_cmp(xa, xl, ya, yl);
        else if (pn) c = sk_num_cmp(xa, xl, ya, yl);
        else c = sk_byte_cmp(xa, xl, ya, yl, pfold);
        if (c)
            return c;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    /* POSIX mode when any option or a non-absolute operand is given:
     * sort [-n] [-r] [-u] [-h] [-f] [-c] [-t DELIM] [-k KEY] [FILE...].
     * Lines are stored as offsets into one byte buffer, so a long line is
     * never truncated; an input larger than the buffer or with more lines
     * than PSORT_LINES is refused with an error instead of a partial sort. */
    {
        int posix = 0, pn = 0, pr = 0, pu = 0, ph = 0, pfold = 0, pcheck = 0;
        int delim = 0, nk = 0;
        struct skey keys[SORT_MAXK];
        for (int q = 0; q < SORT_MAXK; q++) keys[q].sf = 0;
        /* POSIX sort is the default, including plain absolute operands.
         * Only cmd's `/r` switch keeps the old Windows SORT mode below. */
        posix = 1;
        if (argc > 1 && (wc_streq(argv[1], "/r") || wc_streq(argv[1], "/R")))
            posix = 0;
        if (posix) {
            static char sbuf[65536];
            static int starts[PSORT_LINES], lens[PSORT_LINES], idx[PSORT_LINES];
            int nl = 0;
            int a = 1;
            while (a < argc && argv[a][0] == '-' && argv[a][1] != '\0') {
                if (wc_streq(argv[a], "--")) { a++; break; }
                for (int k = 1; argv[a][k]; k++) {
                    char c = argv[a][k];
                    if (c == 'n') pn = 1;
                    else if (c == 'r') pr = 1;
                    else if (c == 'u') pu = 1;
                    else if (c == 'h') ph = 1;
                    else if (c == 'f') pfold = 1;
                    else if (c == 'c') pcheck = 1;
                    else if (c == 't') {
                        const char *val;
                        if (argv[a][k + 1]) {
                            val = &argv[a][k + 1];
                        } else if (a + 1 < argc) {
                            val = argv[++a];
                        } else {
                            ut_err("sort: option -t needs a delimiter\n");
                            wc_exit(2);
                        }
                        if (val[0] == '\0') {
                            ut_err("sort: empty delimiter\n");
                            wc_exit(2);
                        }
                        delim = (unsigned char)val[0];
                        k = (int)wc_strlen(argv[a]) - 1;
                    } else if (c == 'k') {
                        const char *spec;
                        if (argv[a][k + 1]) {
                            spec = &argv[a][k + 1];
                        } else if (a + 1 < argc) {
                            spec = argv[++a];
                        } else {
                            ut_err("sort: option -k needs a key\n");
                            wc_exit(2);
                        }
                        if (nk >= SORT_MAXK) {
                            ut_err("sort: too many keys\n");
                            wc_exit(2);
                        }
                        const char *p = spec;
                        if (sk_parse(&p, &keys[nk]) != 0) {
                            ut_err2("sort: invalid key '", spec);
                            wc_exit(2);
                        }
                        nk++;
                        /* Trailing key flags (e.g. -k2,2n) act as global
                         * ordering options, as in the single-key GNU forms. */
                        while (*p != '\0') {
                            if (*p == 'n') pn = 1;
                            else if (*p == 'r') pr = 1;
                            else if (*p == 'u') pu = 1;
                            else if (*p == 'h') ph = 1;
                            else if (*p == 'f') pfold = 1;
                            else {
                                ut_err2("sort: invalid key '", spec);
                                wc_exit(2);
                            }
                            p++;
                        }
                        k = (int)wc_strlen(argv[a]) - 1;
                    } else {
                        ut_err2("sort: invalid option '", argv[a]);
                        wc_exit(2);
                    }
                }
                a++;
            }
            long total = 0;
            int have_file = a < argc;
            for (; a < argc; a++) {
                long fd = (argv[a][0] == '-' && argv[a][1] == '\0') ? 0 : wc_open(argv[a]);
                if (fd < 0) {
                    ut_err2("sort: cannot open '", argv[a]);
                    wc_exit(2);
                }
                char tmp[512];
                long got;
                while ((got = wc_read(fd, tmp, sizeof tmp)) > 0) {
                    if (got > (long)sizeof sbuf - total) {
                        ut_err("sort: input too large\n");
                        wc_exit(2);
                    }
                    for (long q = 0; q < got; q++)
                        sbuf[total++] = tmp[q];
                }
                if (fd > 0) wc_close(fd);
            }
            if (!have_file) {
                if (!wc_stdin_piped()) {
                    ut_err("sort: usage sort [-n] [-r] [-u] [-h] [-f] [-c] [-t D] [-k KEY] [FILE...]\n");
                    wc_exit(2);
                }
                char tmp[512];
                long got;
                while ((got = wc_read(0, tmp, sizeof tmp)) > 0) {
                    if (got > (long)sizeof sbuf - total) {
                        ut_err("sort: input too large\n");
                        wc_exit(2);
                    }
                    for (long q = 0; q < got; q++)
                        sbuf[total++] = tmp[q];
                }
            }
            long p = 0;
            while (p < total) {
                long e = p;
                while (e < total && sbuf[e] != '\n') e++;
                long len = e - p;
                if (len > 0 && sbuf[e - 1] == '\r') len--;
                if (nl >= PSORT_LINES) {
                    ut_err("sort: too many lines\n");
                    wc_exit(2);
                }
                starts[nl] = (int)p;
                lens[nl] = (int)len;
                nl++;
                p = e < total ? e + 1 : total;
            }
            if (pcheck) {
                for (int q = 1; q < nl; q++) {
                    int c = psort_cmp(sbuf + starts[q - 1], lens[q - 1],
                                      sbuf + starts[q], lens[q], keys, nk,
                                      pn, ph, pfold, delim);
                    if (pr) c = -c;
                    if (c > 0) {
                        ut_err("sort: disorder: input is not sorted\n");
                        wc_exit(1);
                    }
                }
                wc_exit(0);
            }
            for (int q = 0; q < nl; q++) idx[q] = q;
            for (int q = 1; q < nl; q++) {
                int key = idx[q], j = q - 1;
                while (j >= 0) {
                    int c = psort_cmp(sbuf + starts[idx[j]], lens[idx[j]],
                                      sbuf + starts[key], lens[key], keys, nk,
                                      pn, ph, pfold, delim);
                    if (pr) c = -c;
                    if (c > 0) { idx[j + 1] = idx[j]; j--; }
                    else break;
                }
                idx[j + 1] = key;
            }
            for (int q = 0; q < nl; q++) {
                int li = idx[q];
                if (pu && q > 0 &&
                    psort_cmp(sbuf + starts[idx[q - 1]], lens[idx[q - 1]],
                              sbuf + starts[li], lens[li], keys, nk, pn, ph,
                              pfold, delim) == 0)
                    continue;
                wc_write(STDOUT_FILENO, sbuf + starts[li], (unsigned long)lens[li]);
                wc_write(STDOUT_FILENO, "\n", 1);
            }
            wc_exit(0);
        }
    }

    int i;
    int from_stdin = 0;
    long flen, nl;
    unsigned k;
    unsigned printed;

    reverse = 0;
    i = 1;
    /* Leading switches: exactly '/' plus one letter. /r reverses; anything
     * else (or a longer token, which is a path) stops the switch parse. */
    while (i < argc && argv[i][0] == '/' && argv[i][1] != '\0'
           && argv[i][2] == '\0') {
        char f0 = argv[i][1];
        if (f0 == 'r' || f0 == 'R')
            reverse = 1;
        else
            break;
        i++;
    }
    /* No file means standard input - cmd's own reading - but only when stdin
     * is the pipeline. At a prompt the keyboard has no end-of-file, so the
     * honest answer is a usage line rather than a program asleep forever. */
    if (i >= argc) {
        if (!wc_stdin_piped()) {
            say("sort: usage sort [/r] fichier|- (or pipe into it)");
            wc_exit(SORT_EXIT_USAGE);
        }
        path[0] = '-';
        path[1] = '\0';
        from_stdin = 1;
    } else if (argv[i][0] == '-' && argv[i][1] == '\0') {
        if (!wc_stdin_piped()) {
            say("sort: - is stdin, and stdin here is the keyboard");
            wc_exit(SORT_EXIT_USAGE);
        }
        path[0] = '-';
        path[1] = '\0';
        from_stdin = 1;
    } else if (!valid_path(argv[i])) {
        say("sort: a path is absolute, letters digits _ . / - only, no ..");
        wc_exit(SORT_EXIT_USAGE);
    }

    {
        unsigned n = wc_app_str(line, 0, "sort: ");
        n = wc_app_str(line, n, path);
        if (reverse)
            n = wc_app_str(line, n, " (reverse)");
        say_len(n);
    }

    flen = from_stdin ? slurp_stdin() : slurp(path);
    if (flen < 0) {                        /* the slurp already said why */
        wc_exit(flen == -2 ? SORT_EXIT_BIG : SORT_EXIT_NOFILE);
    }
    nl = split_lines((unsigned long)flen);
    if (nl < 0)
        wc_exit(SORT_EXIT_MANY);

    /* Insertion sort into `order`, ascending by less(); stable, and with
     * distinct lines the only possible answer. */
    for (k = 0; k < (unsigned)nl; k++)
        order[k] = k;
    for (k = 1; k < (unsigned)nl; k++) {
        unsigned key = order[k];
        long j = (long)k - 1;
        while (j >= 0 && less(key, order[j])) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }

    printed = 0;
    for (k = 0; k < (unsigned)nl; k++) {
        unsigned idx = reverse ? (unsigned)(nl - 1 - k) : k;
        unsigned li = order[idx];
        unsigned m = wc_app_str(line, 0, "sort: ");
        m = wc_app_bytes(line, m, buf + starts[li], lens[li]);
        say_len(m);
        printed++;
    }
    {
        unsigned n = wc_app_str(line, 0, "sort: ");
        n = wc_app_dec(line, n, printed);
        n = wc_app_str(line, n, " lines sorted");
        say_len(n);
    }
    wc_exit(SORT_EXIT_OK);
}
