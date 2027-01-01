/* WindClone — extra coreutils in one multi-call binary (0.1.575).
 *
 * Installed under several names in /bin (true false yes basename dirname
 * realpath mktemp seq printf test uniq cut tr paste comm join split dd od
 * diff timeout file xargs); the program picks its tool from argv[0].  All
 * helpers live in cu_core.h and are exercised by the host test
 * tests/cxx/cu_test.c; the tools themselves are normal ring-3 programs.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "cu_core.h"
#include "uregex.h"

static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
static void outn(const char *s, int n) { if (n > 0) wc_write(STDOUT_FILENO, s, (unsigned long)n); }
static void err(const char *s) { wc_write(STDERR_FILENO, s, wc_strlen(s)); }
static void out_ch(char c) { wc_write(STDOUT_FILENO, &c, 1); }
static void put_long(long v)
{
    if (v < 0) {
        out_ch('-');
        wc_put_dec(STDOUT_FILENO, (unsigned long)(-v));
    } else {
        wc_put_dec(STDOUT_FILENO, (unsigned long)v);
    }
}

static long open_in(const char *path)
{
    if (path == NULL || wc_streq(path, "-"))
        return STDIN_FILENO;
    return wc_open(path);
}
static void close_in(long fd)
{
    if (fd > 2)
        wc_close(fd);
}

static long read_all_path(const char *path, char *buf, int cap)
{
    long fd = open_in(path);
    if (fd < 0)
        return -1;
    int n = 0;
    while (n < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    close_in(fd);
    return n;
}

/* ---- trivial tools ---------------------------------------------------- */

static int t_yes(int argc, char **argv)
{
    char line[512];
    int n = 0;
    if (argc <= 1) {
        line[n++] = 'y';
        line[n++] = '\n';
    } else {
        for (int i = 1; i < argc; i++) {
            if (i > 1 && n < (int)sizeof line - 1) line[n++] = ' ';
            for (int k = 0; argv[i][k] != '\0' && n < (int)sizeof line - 1; k++)
                line[n++] = argv[i][k];
        }
        if (n < (int)sizeof line - 1) line[n++] = '\n';
    }
    /* Stop on a write error (the reader closed the pipe), and after a huge
     * bound so a test that forgets to close the pipe cannot hang forever. */
    for (long i = 0; i < 1000000L; i++) {
        long w = wc_write(STDOUT_FILENO, line, (unsigned long)n);
        if (w <= 0)
            return 1;
    }
    return 0;
}

static int t_basename(int argc, char **argv)
{
    if (argc < 2) {
        err("usage: basename PATH [SUFFIX]\n");
        return 1;
    }
    char b[UT_PATH_MAX];
    cub_basename_copy(argv[1], b, (int)sizeof b);
    int bl = (int)wc_strlen(b);
    if (argc >= 3) {
        int sl = (int)wc_strlen(argv[2]);
        if (sl > 0 && sl < bl && wc_streq(b + bl - sl, argv[2]))
            b[bl - sl] = '\0';
    }
    out(b);
    out("\n");
    return 0;
}

static int t_dirname(int argc, char **argv)
{
    if (argc < 2) {
        err("usage: dirname PATH\n");
        return 1;
    }
    char d[UT_PATH_MAX];
    for (int i = 1; i < argc; i++) {
        cub_dirname_copy(argv[i], d, (int)sizeof d);
        out(d);
        out("\n");
    }
    return 0;
}

/* ---- realpath --------------------------------------------------------- */

static int t_realpath(int argc, char **argv)
{
    int i = 1;
    int missing_ok = 0;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-m") || wc_streq(argv[i], "-e"))
            missing_ok = wc_streq(argv[i], "-m");
        else {
            err("usage: realpath [-m] PATH...\n");
            return 1;
        }
        i++;
    }
    if (i >= argc) {
        err("usage: realpath [-m] PATH...\n");
        return 1;
    }
    int rc = 0;
    for (; i < argc; i++) {
        char cwd[UT_PATH_MAX];
        char work[1024], next[1024], res[UT_PATH_MAX];
        if (argv[i][0] == '/') {
            int k = 0;
            for (; argv[i][k] != '\0' && k < (int)sizeof work - 1; k++)
                work[k] = argv[i][k];
            work[k] = '\0';
        } else {
            if (wc_getcwd(cwd, sizeof cwd) < 0) {
                err("realpath: cannot get cwd\n");
                rc = 1;
                continue;
            }
            int n = 0;
            for (int k = 0; cwd[k] != '\0' && n < (int)sizeof work - 2; k++)
                work[n++] = cwd[k];
            if (n == 0 || work[n - 1] != '/') work[n++] = '/';
            for (int k = 0; argv[i][k] != '\0' && n < (int)sizeof work - 1; k++)
                work[n++] = argv[i][k];
            work[n] = '\0';
        }
        int rn = 0;
        res[rn++] = '/';
        res[rn] = '\0';
        int pos = 0;
        int hops = 0;
        int ok = 1;
        while (work[pos] != '\0') {
            while (work[pos] == '/')
                pos++;
            if (work[pos] == '\0')
                break;
            char comp[UT_PATH_MAX];
            int cn = 0;
            while (work[pos] != '\0' && work[pos] != '/' && cn < (int)sizeof comp - 1)
                comp[cn++] = work[pos++];
            comp[cn] = '\0';
            if (wc_streq(comp, "."))
                continue;
            if (wc_streq(comp, "..")) {
                while (rn > 1 && res[rn - 1] != '/')
                    rn--;
                if (rn > 1)
                    rn--;
                res[rn] = '\0';
                continue;
            }
            char cand[UT_PATH_MAX];
            int k = 0;
            for (int q = 0; q < rn && k < (int)sizeof cand - 2; q++)
                cand[k++] = res[q];
            if (k == 0 || cand[k - 1] != '/') cand[k++] = '/';
            for (int q = 0; comp[q] != '\0' && k < (int)sizeof cand - 1; q++)
                cand[k++] = comp[q];
            cand[k] = '\0';
            struct wc_stat st;
            if (wc_lstat(cand, &st) == 0 &&
                (st.type == WC_ENTRY_LINK || (st.mode & WC_S_IFLNK) == WC_S_IFLNK)) {
                char tgt[UT_PATH_MAX];
                long tl = wc_readlink(cand, tgt, sizeof tgt);
                if (tl < 0 || ++hops > 40) {
                    ok = 0;
                    break;
                }
                tgt[tl < (long)sizeof tgt ? tl : (long)sizeof tgt - 1] = '\0';
                int nn = 0;
                if (tgt[0] == '/')
                    rn = 1, res[0] = '/', res[1] = '\0';
                else if (rn > 1 && res[rn - 1] != '/')
                    res[rn++] = '/', res[rn] = '\0';
                for (int q = 0; tgt[q] != '\0' && nn < (int)sizeof next - 1; q++)
                    next[nn++] = tgt[q];
                if (work[pos] != '\0' && nn < (int)sizeof next - 1)
                    next[nn++] = '/';
                for (int q = pos; work[q] != '\0' && nn < (int)sizeof next - 1; q++)
                    next[nn++] = work[q];
                next[nn] = '\0';
                for (int q = 0; q <= nn; q++)
                    work[q] = next[q];
                pos = 0;
                continue;
            }
            {
                int q = 0;
                for (; cand[q] != '\0' && q < (int)sizeof res - 1; q++)
                    res[q] = cand[q];
                res[q] = '\0';
                rn = q;
            }
        }
        struct wc_stat resst;
        if (!ok || (!missing_ok && wc_stat(res, &resst) != 0)) {
            err("realpath: cannot resolve '");
            err(argv[i]);
            err("'\n");
            rc = 1;
            continue;
        }
        out(res);
        out("\n");
    }
    return rc;
}

/* ---- mktemp ----------------------------------------------------------- */

static unsigned long mix64(unsigned long x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdUL;
    x ^= x >> 33;
    return x;
}

static int t_mktemp(int argc, char **argv)
{
    int i = 1;
    int dir = 0;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-d")) dir = 1;
        else if (wc_streq(argv[i], "-u") || wc_streq(argv[i], "-q")) ;
        else { err("usage: mktemp [-d] [TEMPLATE]\n"); return 1; }
        i++;
    }
    char tpl[UT_PATH_MAX];
    const char *in = i < argc ? argv[i] : "/tmp/tmp.XXXXXX";
    int n = 0;
    for (; in[n] != '\0' && n < (int)sizeof tpl - 1; n++) tpl[n] = in[n];
    tpl[n] = '\0';
    int xs = n;
    while (xs > 0 && tpl[xs - 1] == 'X') xs--;
    int nxs = n - xs;
    if (nxs < 3) {
        err("mktemp: too few X's in template\n");
        return 1;
    }
    const char *alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    unsigned long seed = (unsigned long)wc_getpid() * 2654435761UL ^ wc_ticks() ^ (unsigned long)n;
    char dirbuf[UT_PATH_MAX];
    for (int attempt = 0; attempt < 128; attempt++) {
        unsigned long r = mix64(seed + (unsigned long)attempt * 0x9e3779b97f4a7c15UL);
        for (int k = 0; k < nxs; k++) {
            r = mix64(r + (unsigned long)k);
            tpl[xs + k] = alphabet[r % 62];
        }
        if (dir) {
            if (wc_mkdir(tpl, 0700) == 0) {
                out(tpl);
                out("\n");
                return 0;
            }
        } else {
            long fd = wc_open_flags(tpl, WC_O_WRONLY | WC_O_CREAT | WC_O_EXCL);
            if (fd >= 0) {
                wc_close(fd);
                (void)wc_chmod(tpl, 0600);
                out(tpl);
                out("\n");
                return 0;
            }
        }
        if (dir) {
            struct wc_stat st;
            if (wc_stat(tpl, &st) == 0) continue;
        }
        /* Retry on EEXIST; any other refusal stops here. */
        struct wc_stat st;
        if (!dir && wc_stat(tpl, &st) != 0) {
            err("mktemp: cannot create '");
            err(tpl);
            err("'\n");
            return 1;
        }
        tpl[xs] = '\0';
        int q = 0;
        for (; q < nxs; q++) tpl[xs + q] = 'X';
        tpl[n] = '\0';
    }
    (void)dirbuf;
    err("mktemp: cannot create a unique name\n");
    return 1;
}

/* ---- seq -------------------------------------------------------------- */

static int t_seq(int argc, char **argv)
{
    if (argc < 2 || argc > 4) {
        err("usage: seq [FIRST [INCREMENT]] LAST\n");
        return 1;
    }
    long first = 1, inc = 1, last = 1;
    if (argc == 2) last = cub_atol(argv[1]);
    else if (argc == 3) { first = cub_atol(argv[1]); last = cub_atol(argv[2]); }
    else { first = cub_atol(argv[1]); inc = cub_atol(argv[2]); last = cub_atol(argv[3]); }
    if (inc == 0) {
        err("seq: zero increment\n");
        return 1;
    }
    if ((inc > 0 && first > last) || (inc < 0 && first < last))
        return 0;
    long v = first;
    for (;;) {
        put_long(v);
        out("\n");
        if (inc > 0 ? (v > last - inc) : (v < last - inc)) break;
        v += inc;
    }
    return 0;
}

/* ---- printf ----------------------------------------------------------- */

static int t_printf(int argc, char **argv)
{
    if (argc < 2) {
        err("usage: printf FORMAT [ARG...]\n");
        return 1;
    }
    const char *fmt = argv[1];
    int specs = 0;
    for (int k = 0; fmt[k] != '\0'; k++) {
        if (fmt[k] != '%')
            continue;
        k++;
        while (fmt[k] == '-' || fmt[k] == '0' || fmt[k] == '+' ||
               (fmt[k] >= '0' && fmt[k] <= '9') || fmt[k] == '.')
            k++;
        if (fmt[k] != '\0' && fmt[k] != '%')
            specs++;
    }
    int ai = 2;
    char buf[4096];
    int first = 1;
    for (;;) {
        int n = cub_printf(buf, (int)sizeof buf, fmt, (const char *const *)&argv[ai], argc - ai);
        if (n < 0) {
            err("printf: format too long or invalid\n");
            return 1;
        }
        outn(buf, n);
        first = 0;
        if (specs == 0 || ai >= argc)
            break;
        ai += specs;
        if (ai >= argc)
            break;
    }
    (void)first;
    return 0;
}

/* ---- test ------------------------------------------------------------- */

static int test_unary(const char *op, const char *arg)
{
    struct wc_stat st;
    unsigned ftype;
    if (wc_streq(op, "-n")) return arg[0] != '\0';
    if (wc_streq(op, "-z")) return arg[0] == '\0';
    if (wc_streq(op, "-e")) return wc_stat(arg, &st) == 0;
    if (wc_streq(op, "-f")) {
        if (wc_stat(arg, &st) != 0) return 0;
        ftype = st.mode & 0170000u;
        if (st.type == WC_ENTRY_DIR || ftype == WC_S_IFDIR) return 0;
        if (ftype == 0010000u || ftype == 0020000u || ftype == 0060000u) return 0;
#ifdef WC_ENTRY_FIFO
        if (st.type == WC_ENTRY_FIFO) return 0;
#endif
        return 1;
    }
    if (wc_streq(op, "-d")) return ut_is_dir(arg);
    if (wc_streq(op, "-b")) return wc_stat(arg, &st) == 0 && (st.mode & 0170000u) == 0060000u;
    if (wc_streq(op, "-c")) return wc_stat(arg, &st) == 0 && (st.mode & 0170000u) == 0020000u;
    if (wc_streq(op, "-p")) {
        if (wc_stat(arg, &st) != 0) return 0;
#ifdef WC_ENTRY_FIFO
        if (st.type == WC_ENTRY_FIFO) return 1;
#endif
        return (st.mode & 0170000u) == 0010000u;
    }
    if (wc_streq(op, "-S")) return 0; /* no socket type in this VFS */
    if (wc_streq(op, "-s")) return wc_stat(arg, &st) == 0 && st.size > 0;
    if (wc_streq(op, "-r")) return wc_access(arg, WC_R_OK) == 0;
    if (wc_streq(op, "-w")) return wc_access(arg, WC_W_OK) == 0;
    if (wc_streq(op, "-x")) return wc_access(arg, WC_X_OK) == 0;
    if (wc_streq(op, "-L") || wc_streq(op, "-h")) return ut_is_symlink(arg);
    if (wc_streq(op, "-u")) return wc_stat(arg, &st) == 0 && (st.mode & 04000u) != 0;
    if (wc_streq(op, "-g")) return wc_stat(arg, &st) == 0 && (st.mode & 02000u) != 0;
    if (wc_streq(op, "-k")) return wc_stat(arg, &st) == 0 && (st.mode & 01000u) != 0;
    if (wc_streq(op, "-t")) return wc_isatty(cub_atol(arg)) == 1;
    if (wc_streq(op, "-O")) return wc_getuid() == 0;
    if (wc_streq(op, "-G")) return wc_getgid() == 0;
    return -1;
}

static int test_expr(char **av, int n, int *pos, int *errp);

static int test_primary(char **av, int n, int *pos, int *errp)
{
    if (*pos >= n) return 0;
    if (wc_streq(av[*pos], "!")) {
        (*pos)++;
        return !test_primary(av, n, pos, errp);
    }
    if (wc_streq(av[*pos], "(")) {
        (*pos)++;
        int v = test_expr(av, n, pos, errp);
        if (*pos < n && wc_streq(av[*pos], ")")) (*pos)++;
        else *errp = 1;
        return v;
    }
    const char *tok = av[*pos];
    int u = test_unary(tok, *pos + 1 < n ? av[*pos + 1] : "");
    if (u >= 0 && *pos + 1 < n) {
        (*pos) += 2;
        return u;
    }
    if (*pos + 2 < n) {
        const char *op = av[*pos + 1];
        const char *b = av[*pos + 2];
        if (wc_streq(op, "=") || wc_streq(op, "==") || wc_streq(op, "!=") ||
            wc_streq(op, "<") || wc_streq(op, ">")) {
            int eq;
            if (wc_streq(op, "<") || wc_streq(op, ">")) {
                int cmp = 0;
                for (int k = 0;; k++) {
                    if (tok[k] != b[k]) { cmp = (unsigned char)tok[k] < (unsigned char)b[k] ? -1 : 1; break; }
                    if (tok[k] == '\0') break;
                }
                eq = wc_streq(op, "<") ? cmp < 0 : cmp > 0;
            } else {
                eq = wc_streq(tok, b);
                if (wc_streq(op, "!=")) eq = !eq;
            }
            (*pos) += 3;
            return eq;
        }
        if (wc_streq(op, "-eq") || wc_streq(op, "-ne") || wc_streq(op, "-lt") ||
            wc_streq(op, "-le") || wc_streq(op, "-gt") || wc_streq(op, "-ge")) {
            long a = cub_atol(tok), c = cub_atol(b);
            int r = wc_streq(op, "-eq") ? a == c : wc_streq(op, "-ne") ? a != c :
                    wc_streq(op, "-lt") ? a < c : wc_streq(op, "-le") ? a <= c :
                    wc_streq(op, "-gt") ? a > c : a >= c;
            (*pos) += 3;
            return r;
        }
    }
    (*pos)++;
    return tok[0] != '\0';
}

static int test_and(char **av, int n, int *pos, int *errp)
{
    int v = test_primary(av, n, pos, errp);
    while (*pos < n && wc_streq(av[*pos], "-a")) {
        (*pos)++;
        int r = test_primary(av, n, pos, errp);
        v = v && r;
    }
    return v;
}

static int test_expr(char **av, int n, int *pos, int *errp)
{
    int v = test_and(av, n, pos, errp);
    while (*pos < n && wc_streq(av[*pos], "-o")) {
        (*pos)++;
        int r = test_and(av, n, pos, errp);
        v = v || r;
    }
    return v;
}

static int t_test(int argc, char **argv)
{
    int pos = 1;
    int errp = 0;
    int v;
    if (argc == 2) v = argv[1][0] != '\0';
    else v = test_expr(argv, argc, &pos, &errp);
    if (errp) {
        err("test: syntax error\n");
        return 2;
    }
    return v ? 0 : 1;
}

/* ---- uniq / cut / tr -------------------------------------------------- */

/* Compare two lines for uniq: skip N blank-separated fields, then compare
 * the rest (ASCII case folded with -i). */
static int uniq_same(const char *a, const char *b, int skip_fields, int icase)
{
    const char *p = a, *q = b;
    for (int f = 0; f < skip_fields; f++) {
        while (*p == ' ' || *p == '\t') p++;
        while (*p != '\0' && *p != ' ' && *p != '\t') p++;
        while (*q == ' ' || *q == '\t') q++;
        while (*q != '\0' && *q != ' ' && *q != '\t') q++;
    }
    while (*p != '\0' && *q != '\0') {
        unsigned char ca = (unsigned char)*p++;
        unsigned char cb = (unsigned char)*q++;
        if (icase) {
            if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        }
        if (ca != cb)
            return 0;
    }
    return *p == *q;
}

static int t_uniq(int argc, char **argv)
{
    int opt_c = 0, opt_d = 0, opt_u = 0, opt_i = 0, skip_fields = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        if (argv[i][1] == 'f') {
            const char *v = argv[i][2] != '\0' ? argv[i] + 2 : NULL;
            if (v == NULL) {
                if (i + 1 >= argc) { err("uniq: option -f needs a number\n"); return 1; }
                v = argv[++i];
            }
            skip_fields = (int)cub_atol(v);
            if (skip_fields < 0) skip_fields = 0;
            i++;
            continue;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'c') opt_c = 1;
            else if (c == 'd') opt_d = 1;
            else if (c == 'u') opt_u = 1;
            else if (c == 'i') opt_i = 1;
            else { err("uniq: invalid option\n"); return 1; }
        }
        i++;
    }
    long infd = STDIN_FILENO, outfd = STDOUT_FILENO;
    int argi = i;
    if (argi < argc) {
        infd = open_in(argv[argi]);
        if (infd < 0) { err("uniq: cannot open input\n"); return 1; }
        argi++;
    }
    if (argi < argc) {
        outfd = wc_open_flags(argv[argi], WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (outfd < 0) { err("uniq: cannot open output\n"); close_in(infd); return 1; }
    }
    struct ut_reader r;
    ut_reader_init(&r, infd);
    /* 0.1.868: longer lines than the legacy 512-byte UT_LINE_MAX buffer. */
    char line[4096], prev[4096];
    int have = 0;
    long count = 0;
    for (;;) {
        int got = ut_getline(&r, line, (int)sizeof line);
        if (!got)
            break;
        if (have && uniq_same(line, prev, skip_fields, opt_i)) {
            count++;
            continue;
        }
        if (have) {
            int show = opt_d ? count > 1 : opt_u ? count == 1 : 1;
            if (show) {
                if (opt_c) {
                    char nb[32];
                    unsigned n = 0;
                    n = wc_app_dec(nb, n, (unsigned long)count);
                    nb[n++] = ' ';
                    nb[n] = '\0';
                    wc_write(outfd, nb, n);
                }
                wc_write(outfd, prev, wc_strlen(prev));
                wc_write(outfd, "\n", 1);
            }
        }
        int n = 0;
        for (; line[n] != '\0'; n++) prev[n] = line[n];
        prev[n] = '\0';
        have = 1;
        count = 1;
    }
    if (have) {
        int show = opt_d ? count > 1 : opt_u ? count == 1 : 1;
        if (show) {
            if (opt_c) {
                char nb[32];
                unsigned n = 0;
                n = wc_app_dec(nb, n, (unsigned long)count);
                nb[n++] = ' ';
                nb[n] = '\0';
                wc_write(outfd, nb, n);
            }
            wc_write(outfd, prev, wc_strlen(prev));
            wc_write(outfd, "\n", 1);
        }
    }
    close_in(infd);
    if (outfd > 2) wc_close(outfd);
    return 0;
}

static int t_cut(int argc, char **argv)
{
    int mode = 0; /* 'c' or 'f' */
    const char *list = NULL;
    char delim = '\t';
    int only_delimited = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        const char *a = argv[i];
        if (a[1] == 'c' || a[1] == 'f') {
            mode = a[1];
            if (a[2] != '\0') list = a + 2;
            else if (i + 1 < argc) list = argv[++i];
            else { err("cut: missing list\n"); return 1; }
        } else if (a[1] == 'd') {
            if (a[2] != '\0') delim = a[2];
            else if (i + 1 < argc) delim = argv[++i][0];
            else { err("cut: missing delimiter\n"); return 1; }
        } else if (wc_streq(a, "-s")) {
            only_delimited = 1;
        } else {
            err("cut: invalid option\n");
            return 2;
        }
        i++;
    }
    if (mode == 0 || list == NULL) {
        err("usage: cut -c LIST | -f LIST [-d CHAR] [-s] [FILE...]\n");
        return 2;
    }
    unsigned char sel[4097];
    if (cub_parse_list(list, sel, 4096) != 0) {
        err("cut: invalid field list\n");
        return 2;
    }
    int rc = 0;
    int nfiles = i < argc ? argc - i : 1;
    for (int fi = 0; fi < nfiles; fi++) {
        const char *path = i < argc ? argv[i + fi] : NULL;
        {
            long fd = open_in(path);
            if (fd < 0) {
                err("cut: cannot open '");
                err(path ? path : "-");
                err("'\n");
                rc = 1;
                continue;
            }
            struct ut_reader r;
            ut_reader_init(&r, fd);
            char line[4096];
            while (ut_getline(&r, line, (int)sizeof line)) {
                if (mode == 'c') {
                    int len = (int)wc_strlen(line);
                    for (int p = 1; p <= len && p <= 4096; p++)
                        if (sel[p]) out_ch(line[p - 1]);
                    out("\n");
                } else {
                    int found = 0;
                    int len = (int)wc_strlen(line);
                    for (int p = 0; p < len; p++)
                        if (line[p] == delim) { found = 1; break; }
                    if (!found) {
                        if (!only_delimited && sel[1]) {
                            out(line);
                            out("\n");
                        }
                        continue;
                    }
                    int field = 1, start = 0, first = 1;
                    for (int p = 0; p <= len; p++) {
                        if (p != len && line[p] != delim)
                            continue;
                        if (field <= 4096 && sel[field]) {
                            if (!first) out_ch(delim);
                            outn(line + start, p - start);
                            first = 0;
                        }
                        field++;
                        start = p + 1;
                    }
                    out("\n");
                }
            }
            close_in(fd);
        }
    }
    return rc;
}

static int t_tr(int argc, char **argv)
{
    int del = 0, squeeze = 0, comp = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'd') del = 1;
            else if (c == 's') squeeze = 1;
            else if (c == 'c' || c == 'C') comp = 1;
            else { err("tr: invalid option\n"); return 2; }
        }
        i++;
    }
    if (i >= argc) { err("usage: tr [-d] [-s] [-c] SET1 [SET2]\n"); return 2; }
    unsigned char s1[256], s2[256], tmp[256];
    int n1 = cub_tr_expand(argv[i], tmp, 256);
    if (n1 < 0) { err("tr: bad set\n"); return 1; }
    if (comp) {
        if (n1 > 256) n1 = 256;
        unsigned char seen[256];
        for (int k = 0; k < 256; k++) seen[k] = 0;
        for (int k = 0; k < n1; k++) seen[tmp[k]] = 1;
        n1 = 0;
        for (int k = 0; k < 256; k++)
            if (!seen[k]) s1[n1++] = (unsigned char)k;
    } else {
        for (int k = 0; k < n1; k++) s1[k] = tmp[k];
    }
    int n2 = 0;
    if (i + 1 < argc) {
        n2 = cub_tr_expand(argv[i + 1], s2, 256);
        if (n2 < 0) { err("tr: bad set\n"); return 1; }
    }
    long fd = open_in(i + 2 < argc ? argv[i + 2] : NULL);
    if (fd < 0) { err("tr: cannot open input\n"); return 1; }
    static char inbuf[4096], outbuf[4096];
    int o = 0;
    int last_src = -1;
    for (;;) {
        long n = wc_read(fd, inbuf, sizeof inbuf);
        if (n < 0) { close_in(fd); err("tr: read error\n"); return 1; }
        if (n == 0) break;
        for (long k = 0; k < n; k++) {
            unsigned char c = (unsigned char)inbuf[k];
            int map = -1;
            for (int q = 0; q < n1; q++)
                if (s1[q] == c) { map = q; break; }
            if (del && map >= 0)
                continue;
            unsigned char oc = c;
            if (!del && map >= 0 && n2 > 0)
                oc = s2[map < n2 ? map : n2 - 1];
            if (squeeze) {
                int in_sq = 0;
                for (int q = 0; q < (n2 > 0 ? n2 : n1); q++)
                    if ((n2 > 0 ? s2[q] : s1[q]) == oc) { in_sq = 1; break; }
                if (in_sq && (int)oc == last_src)
                    continue;
            }
            if (o >= (int)sizeof outbuf) {
                wc_write(STDOUT_FILENO, outbuf, (unsigned long)o);
                o = 0;
            }
            outbuf[o++] = (char)oc;
            last_src = oc;
        }
    }
    if (o > 0)
        wc_write(STDOUT_FILENO, outbuf, (unsigned long)o);
    close_in(fd);
    return 0;
}

/* ---- paste / comm / join ---------------------------------------------- */

static int t_paste(int argc, char **argv)
{
    char dels[16] = "\t";
    int dn = 1;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (argv[i][1] == 'd' && (argv[i][2] != '\0' || i + 1 < argc)) {
            const char *d;
            if (argv[i][2] != '\0') d = argv[i] + 2;
            else d = argv[++i];
            dn = 0;
            for (int k = 0; d[k] != '\0' && dn < (int)sizeof dels - 1; k++) {
                if (d[k] == '\\' && d[k + 1] != '\0') {
                    k++;
                    dels[dn++] = d[k] == 't' ? '\t' : d[k] == 'n' ? '\n' : d[k] == '0' ? '\0' : d[k];
                } else {
                    dels[dn++] = d[k];
                }
            }
            if (dn == 0) dels[dn++] = '\t';
            i++;
            continue;
        }
        err("paste: invalid option\n");
        return 2;
    }
    int nf = argc - i;
    const char *files[16];
    long fds[16];
    struct ut_reader rs[16];
    if (nf <= 0) {
        files[0] = "-";
        nf = 1;
    }
    if (nf > 16) nf = 16;
    for (int k = 0; k < nf; k++) {
        files[k] = i < argc ? argv[i + k] : "-";
        fds[k] = open_in(files[k]);
        if (fds[k] < 0) { err("paste: cannot open input\n"); return 1; }
        ut_reader_init(&rs[k], fds[k]);
    }
    int alive[16];
    for (int k = 0; k < nf; k++) alive[k] = 1;
    for (;;) {
        int any = 0;
        char lines[16][UT_LINE_MAX];
        for (int k = 0; k < nf; k++) {
            if (!alive[k]) { lines[k][0] = '\0'; continue; }
            if (ut_getline(&rs[k], lines[k], (int)sizeof lines[k])) {
                any = 1;
            } else {
                alive[k] = 0;
            }
        }
        if (!any) break;
        for (int k = 0; k < nf; k++) {
            if (k > 0) {
                char d = dels[(k - 1) % dn];
                if (d != '\0') out_ch(d);
            }
            if (alive[k] || lines[k][0] != '\0' || k < nf - 1)
                out(lines[k]);
        }
        out("\n");
        if (any == 0) break;
        int still = 0;
        for (int k = 0; k < nf; k++) if (alive[k]) still = 1;
        if (!still) break;
    }
    for (int k = 0; k < nf; k++) close_in(fds[k]);
    return 0;
}

static int t_comm(int argc, char **argv)
{
    int s1 = 0, s2 = 0, s3 = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == '1') s1 = 1;
            else if (argv[i][k] == '2') s2 = 1;
            else if (argv[i][k] == '3') s3 = 1;
            else { err("comm: invalid option\n"); return 2; }
        }
        i++;
    }
    if (argc - i < 2) { err("usage: comm [-123] FILE1 FILE2\n"); return 2; }
    long f1 = open_in(argv[i]), f2 = open_in(argv[i + 1]);
    if (f1 < 0 || f2 < 0) { err("comm: cannot open input\n"); return 1; }
    struct ut_reader r1, r2;
    ut_reader_init(&r1, f1);
    ut_reader_init(&r2, f2);
    char a[UT_LINE_MAX], b[UT_LINE_MAX];
    int ha = ut_getline(&r1, a, (int)sizeof a);
    int hb = ut_getline(&r2, b, (int)sizeof b);
    while (ha || hb) {
        int cmp;
        if (!ha) cmp = 1;
        else if (!hb) cmp = -1;
        else {
            cmp = 0;
            for (int k = 0;; k++) {
                if (a[k] != b[k]) { cmp = (unsigned char)a[k] < (unsigned char)b[k] ? -1 : 1; break; }
                if (a[k] == '\0') break;
            }
        }
        if (cmp < 0) {
            if (!s1) { out(a); out("\n"); }
            ha = ut_getline(&r1, a, (int)sizeof a);
        } else if (cmp > 0) {
            if (!s2) {
                if (!s1) out("\t");
                out(b);
                out("\n");
            }
            hb = ut_getline(&r2, b, (int)sizeof b);
        } else {
            if (!s3) {
                if (!s1) out("\t");
                if (!s2) out("\t");
                out(a);
                out("\n");
            }
            ha = ut_getline(&r1, a, (int)sizeof a);
            hb = ut_getline(&r2, b, (int)sizeof b);
        }
    }
    close_in(f1);
    close_in(f2);
    return 0;
}

#define JOIN_MAX 200
static int jsplit(char *line, char delim)
{
    int n = 1;
    for (int i = 0; line[i] != '\0'; i++)
        if (line[i] == delim) {
            line[i] = '\0';
            n++;
        }
    return n;
}

static int t_join(int argc, char **argv)
{
    char delim = ' ';
    int f1 = 1, f2 = 1;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-t") && i + 1 < argc) { delim = argv[++i][0]; i++; continue; }
        if (wc_streq(argv[i], "-1") && i + 1 < argc) { f1 = (int)cub_atol(argv[++i]); i++; continue; }
        if (wc_streq(argv[i], "-2") && i + 1 < argc) { f2 = (int)cub_atol(argv[++i]); i++; continue; }
        err("join: invalid option\n");
        return 2;
    }
    if (argc - i < 2) { err("usage: join [-t CHAR] [-1 N] [-2 N] FILE1 FILE2\n"); return 2; }
    static char l1[JOIN_MAX][UT_LINE_MAX];
    static char l2[JOIN_MAX][UT_LINE_MAX];
    long fd1 = open_in(argv[i]);
    if (fd1 < 0) { err("join: cannot open input\n"); return 1; }
    struct ut_reader r;
    ut_reader_init(&r, fd1);
    int n1 = 0;
    while (n1 < JOIN_MAX && ut_getline(&r, l1[n1], UT_LINE_MAX))
        n1++;
    close_in(fd1);
    long fd2 = open_in(argv[i + 1]);
    if (fd2 < 0) { err("join: cannot open input\n"); return 1; }
    ut_reader_init(&r, fd2);
    int n2 = 0;
    while (n2 < JOIN_MAX && ut_getline(&r, l2[n2], UT_LINE_MAX))
        n2++;
    close_in(fd2);
    for (int x = 0; x < n1; x++) {
        char key1[UT_LINE_MAX];
        int k1 = 0;
        const char *p = l1[x];
        int field = 1;
        while (*p && field < f1) { if (*p == delim) field++; p++; }
        while (*p && *p != delim && k1 < (int)sizeof key1 - 1) key1[k1++] = *p++;
        key1[k1] = '\0';
        for (int y = 0; y < n2; y++) {
            char key2[UT_LINE_MAX];
            int k2 = 0;
            const char *q = l2[y];
            field = 1;
            while (*q && field < f2) { if (*q == delim) field++; q++; }
            while (*q && *q != delim && k2 < (int)sizeof key2 - 1) key2[k2++] = *q++;
            key2[k2] = '\0';
            if (!wc_streq(key1, key2))
                continue;
            out(key1);
            /* print line1 fields after f1 and line2 fields after f2 */
            {
                char tmp[UT_LINE_MAX];
                int tn = 0;
                for (int z = 0; l1[x][z] != '\0' && tn < (int)sizeof tmp - 1; z++)
                    tmp[tn++] = l1[x][z];
                tmp[tn] = '\0';
                int nf = jsplit(tmp, delim);
                const char *start = tmp;
                field = 1;
                for (int z = 0; z < nf; z++) {
                    if (field > f1) { out_ch(delim); out(start); }
                    start += wc_strlen(start) + 1;
                    field++;
                }
                tn = 0;
                for (int z = 0; l2[y][z] != '\0' && tn < (int)sizeof tmp - 1; z++)
                    tmp[tn++] = l2[y][z];
                tmp[tn] = '\0';
                nf = jsplit(tmp, delim);
                start = tmp;
                field = 1;
                for (int z = 0; z < nf; z++) {
                    if (field > f2) { out_ch(delim); out(start); }
                    start += wc_strlen(start) + 1;
                    field++;
                }
            }
            out("\n");
        }
    }
    return 0;
}

/* ---- split ------------------------------------------------------------ */

static int t_split(int argc, char **argv)
{
    int line_mode = 1;
    long per = 1000;
    long opt_n = 0;
    int opt_num = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-l") && i + 1 < argc) { line_mode = 1; per = cub_atol(argv[++i]); i++; continue; }
        if (wc_streq(argv[i], "-b") && i + 1 < argc) { line_mode = 0; per = cub_atol(argv[++i]); i++; continue; }
        if (wc_streq(argv[i], "-n") && i + 1 < argc) { opt_n = cub_atol(argv[++i]); i++; continue; }
        if (wc_streq(argv[i], "-d")) { opt_num = 1; i++; continue; }
        err("split: invalid option\n");
        return 2;
    }
    if (per <= 0 || (opt_n == 0 && per <= 0)) { err("split: bad size\n"); return 2; }
    if (opt_n < 0 || (opt_n > 0 && per <= 0)) { err("split: bad number of chunks\n"); return 2; }
    const char *in = i < argc ? argv[i++] : NULL;
    const char *prefix = i < argc ? argv[i] : "x";
    long fd = open_in(in);
    if (fd < 0) { err("split: cannot open input\n"); return 1; }
    struct ut_reader r;
    ut_reader_init(&r, fd);
    char line[UT_LINE_MAX];
    int idx = 0;
    int rc = 0;
    if (opt_n > 0) {
        static char whole[1024 * 1024];
        long total = 0;
        while (total < (long)sizeof whole) {
            long got = wc_read(fd, whole + total, (unsigned long)(sizeof whole - (unsigned long)total));
            if (got <= 0) break;
            total += got;
        }
        close_in(fd);
        long base = total / opt_n, rem = total % opt_n, off = 0;
        for (long k = 0; k < opt_n; k++) {
            long sz = base + (k < rem ? 1 : 0);
            char name[UT_PATH_MAX];
            ut_join(name, sizeof name, "", prefix);
            int nl = (int)wc_strlen(name);
            if (opt_num) {
                if (k >= 100) { err("split: too many files\n"); return 1; }
                name[nl++] = (char)('0' + (k / 10) % 10);
                name[nl++] = (char)('0' + k % 10);
            } else {
                if (k >= 26 * 26) { err("split: too many files\n"); return 1; }
                name[nl++] = (char)('a' + k / 26);
                name[nl++] = (char)('a' + k % 26);
            }
            name[nl] = '\0';
            long ofd = wc_open_flags(name, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (ofd < 0) { err("split: cannot create output\n"); return 1; }
            wc_write(ofd, whole + off, (unsigned long)sz);
            wc_close(ofd);
            off += sz;
        }
        return 0;
    }
    if (line_mode) {
        int eof = 0;
        while (!eof) {
            char name[UT_PATH_MAX];
            ut_join(name, sizeof name, "", prefix);
            int nl = (int)wc_strlen(name);
            if (opt_num) {
                if (idx >= 100) { err("split: too many files\n"); rc = 1; break; }
                name[nl++] = (char)('0' + idx / 10);
                name[nl++] = (char)('0' + idx % 10);
            } else {
                if (idx >= 26 * 26) { err("split: too many files\n"); rc = 1; break; }
                name[nl++] = (char)('a' + idx / 26);
                name[nl++] = (char)('a' + idx % 26);
            }
            name[nl] = '\0';
            long ofd = wc_open_flags(name, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (ofd < 0) { err("split: cannot create output\n"); rc = 1; break; }
            long n = 0;
            while (n < per) {
                if (!ut_getline(&r, line, (int)sizeof line)) { eof = 1; break; }
                wc_write(ofd, line, wc_strlen(line));
                wc_write(ofd, "\n", 1);
                n++;
            }
            wc_close(ofd);
            if (eof && n == 0) {
                wc_unlink(name);
                break;
            }
            idx++;
        }
    } else {
        static char buf[4096];
        int eof = 0;
        while (!eof) {
            char name[UT_PATH_MAX];
            ut_join(name, sizeof name, "", prefix);
            int nl = (int)wc_strlen(name);
            if (opt_num) {
                if (idx >= 100) { err("split: too many files\n"); rc = 1; break; }
                name[nl++] = (char)('0' + idx / 10);
                name[nl++] = (char)('0' + idx % 10);
            } else {
                if (idx >= 26 * 26) { err("split: too many files\n"); rc = 1; break; }
                name[nl++] = (char)('a' + idx / 26);
                name[nl++] = (char)('a' + idx % 26);
            }
            name[nl] = '\0';
            long ofd = wc_open_flags(name, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (ofd < 0) { err("split: cannot create output\n"); rc = 1; break; }
            long n = 0;
            while (n < per) {
                long want = per - n < (long)sizeof buf ? per - n : (long)sizeof buf;
                long got = wc_read(fd, buf, (unsigned long)want);
                if (got <= 0) { eof = 1; break; }
                wc_write(ofd, buf, (unsigned long)got);
                n += got;
            }
            wc_close(ofd);
            idx++;
        }
    }
    close_in(fd);
    return rc;
}

/* ---- csplit ----------------------------------------------------------- */

static int cs_match_line(const char *line, const char *pat)
{
    int ms = 0, me = 0;
    return ur_bre_search(line, pat, 0, 0, &ms, &me);
}

static int t_csplit(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "-f") && i + 1 < argc)
        i += 2;
    if (i + 1 >= argc) { err("csplit: usage: csplit FILE PATTERN [{N}]\n"); return 2; }
    const char *in = argv[i++];
    const char *parg = argv[i++];
    if (parg[0] != '/' || parg[wc_strlen(parg) - 1] != '/') {
        err("csplit: pattern must be /re/\n"); return 2;
    }
    char pat[UR_PAT_MAX];
    int pl = 0;
    for (const char *s = parg + 1; s < parg + wc_strlen(parg) - 1 && pl < (int)sizeof pat - 1; s++)
        pat[pl++] = *s;
    pat[pl] = '\0';
    long repeat = 0;
    if (i < argc) {
        const char *r = argv[i];
        if (r[0] != '{') { err("csplit: bad repeat count\n"); return 2; }
        repeat = cub_atol(r + 1);
        if (repeat < 0) { err("csplit: bad repeat count\n"); return 2; }
    }
    long fd = open_in(in);
    if (fd < 0) { err("csplit: cannot open input\n"); return 1; }
    struct ut_reader rd;
    ut_reader_init(&rd, fd);
    static char lines[4096][UT_LINE_MAX];
    int nlines = 0;
    while (nlines < 4096 && ut_getline(&rd, lines[nlines], UT_LINE_MAX))
        nlines++;
    close_in(fd);
    long splits_left = repeat + 1;
    int line = 0, part = 0, last_match = -1;
    while (line < nlines) {
        char name[UT_PATH_MAX];
        int nl = 0;
        const char *pfx = "xx";
        for (int k = 0; pfx[k]; k++) name[nl++] = pfx[k];
        name[nl++] = (char)('0' + (part / 10) % 10);
        name[nl++] = (char)('0' + part % 10);
        name[nl] = '\0';
        long ofd = wc_open_flags(name, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (ofd < 0) { err("csplit: cannot create output\n"); return 1; }
        while (line < nlines) {
            if (splits_left > 0 && line > last_match && cs_match_line(lines[line], pat)) {
                splits_left--;
                last_match = line;
                break;
            }
            wc_write(ofd, lines[line], wc_strlen(lines[line]));
            wc_write(ofd, "\n", 1);
            line++;
        }
        wc_close(ofd);
        part++;
    }
    return 0;
}

/* ---- dd / od ---------------------------------------------------------- */

static int t_dd(int argc, char **argv)
{
    const char *in = NULL, *of = NULL;
    long bs = 512, count = -1, skip = 0;
    int quiet = 0, notrunc = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == 'i' && argv[i][1] == 'f' && argv[i][2] == '=') in = argv[i] + 3;
        else if (argv[i][0] == 'o' && argv[i][1] == 'f' && argv[i][2] == '=') of = argv[i] + 3;
        else if (argv[i][0] == 'b' && argv[i][1] == 's' && argv[i][2] == '=') bs = cub_atol(argv[i] + 3);
        else if (wc_streq(argv[i], "status=none")) quiet = 1;
        else if (argv[i][0] == 's' && argv[i][1] == 'k' && argv[i][2] == 'i' &&
                 argv[i][3] == 'p' && argv[i][4] == '=') skip = cub_atol(argv[i] + 5);
        else if (wc_streq(argv[i], "conv=notrunc")) notrunc = 1;
        else if (argv[i][0] == 'c' && argv[i][1] == 'o' && argv[i][2] == 'u' &&
                 argv[i][3] == 'n' && argv[i][4] == 't' && argv[i][5] == '=') count = cub_atol(argv[i] + 6);
    }
    if (bs <= 0 || bs > 65536) { err("dd: bad block size\n"); return 1; }
    if (skip < 0) { err("dd: bad skip\n"); return 1; }
    long ifd = open_in(in);
    if (ifd < 0) { err("dd: cannot open input\n"); return 1; }
    long ofd;
    if (of == NULL) ofd = STDOUT_FILENO;
    else {
        long flags = WC_O_WRONLY | WC_O_CREAT | (notrunc ? 0 : WC_O_TRUNC);
        ofd = wc_open_flags(of, flags);
        if (ofd < 0) { err("dd: cannot open output\n"); close_in(ifd); return 1; }
    }
    static char buf[65536];
    if (skip > 0)
        skip *= bs;
    while (skip > 0) {
        long want = skip < (long)sizeof buf ? skip : (long)sizeof buf;
        long r = wc_read(ifd, buf, (unsigned long)want);
        if (r <= 0) break;
        skip -= r;
    }
    long total = 0, blocks = 0;
    int bad = 0;
    for (long i = 0; count < 0 || i < count; i++) {
        long got = 0;
        while (got < bs) {
            long r = wc_read(ifd, buf + got, (unsigned long)(bs - got));
            if (r <= 0) break;
            got += r;
        }
        if (got <= 0) break;
        long off = 0;
        while (off < got) {
            long w = wc_write(ofd, buf + off, (unsigned long)(got - off));
            if (w <= 0) { err("dd: write error\n"); bad = 1; break; }
            off += w;
        }
        if (bad) break;
        total += got;
        blocks++;
        if (got < bs) break;
    }
    close_in(ifd);
    if (ofd > 2) wc_close(ofd);
    if (bad) return 1;
    if (!quiet) {
        err("dd: "); wc_put_dec(STDERR_FILENO, (unsigned long)blocks); err("+0 records in\n");
        err("dd: "); wc_put_dec(STDERR_FILENO, (unsigned long)blocks); err("+0 records out\n");
        err("dd: "); wc_put_dec(STDERR_FILENO, (unsigned long)total); err(" bytes copied\n");
    }
    return 0;
}

static void od_addr(unsigned long off)
{
    char ad[8];
    unsigned long v = off;
    for (int k = 6; k >= 0; k--) {
        ad[k] = (char)('0' + (v & 7));
        v >>= 3;
    }
    ad[7] = '\0';
    out(ad);
}

static int od_width(char kind, int size)
{
    if (kind == 'x')
        return size * 2;
    if (kind == 'o') {
        if (size == 1) return 3;
        if (size == 2) return 6;
        if (size == 4) return 11;
        return 22;
    }
    if (kind == 'u') {
        if (size == 1) return 3;
        if (size == 2) return 5;
        if (size == 4) return 10;
        return 20;
    }
    if (kind == 'd') {
        if (size == 1) return 4;
        if (size == 2) return 6;
        if (size == 4) return 11;
        return 20;
    }
    return 0;
}

static void od_put_uint(unsigned long long v, int base, int width, char pad)
{
    char tmp[32];
    int n = 0;
    const char *digits = base == 16 ? "0123456789abcdef" : "0123456789";
    if (base == 8) digits = "01234567";
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < (int)sizeof tmp) {
        tmp[n++] = digits[(int)(v % (unsigned long long)base)];
        v /= (unsigned long long)base;
    }
    while (n < width && n < (int)sizeof tmp)
        tmp[n++] = pad;
    while (n > 0)
        out_ch(tmp[--n]);
}

static void od_cell(int kind, int size, int width, const char *buf, int n)
{
    if (kind == 'c') {
        for (int j = 0; j < n; j++) {
            unsigned char c = (unsigned char)buf[j];
            char pr[5] = "    ";
            if (c == 0) { pr[0] = ' '; pr[1] = ' '; pr[2] = '\\'; pr[3] = '0'; }
            else if (c == '\n') { pr[0] = ' '; pr[1] = ' '; pr[2] = '\\'; pr[3] = 'n'; }
            else if (c == '\t') { pr[0] = ' '; pr[1] = ' '; pr[2] = '\\'; pr[3] = 't'; }
            else if (c == '\r') { pr[0] = ' '; pr[1] = ' '; pr[2] = '\\'; pr[3] = 'r'; }
            else if (c == '\\') { pr[0] = ' '; pr[1] = ' '; pr[2] = ' '; pr[3] = '\\'; }
            else if (c >= 32 && c <= 126) { pr[0] = ' '; pr[1] = ' '; pr[2] = ' '; pr[3] = (char)c; }
            else {
                pr[0] = ' ';
                pr[1] = (char)('0' + ((c >> 6) & 7));
                pr[2] = (char)('0' + ((c >> 3) & 7));
                pr[3] = (char)('0' + (c & 7));
            }
            pr[4] = '\0';
            out(pr);
        }
        return;
    }
    for (int pos = 0; pos < n; pos += size) {
        unsigned long long v = 0;
        for (int j = size - 1; j >= 0; j--) {
            unsigned char b = (pos + j < n) ? (unsigned char)buf[pos + j] : 0;
            v = (v << 8) | b;
        }
        if (kind == 'x' || kind == 'o') {
            out_ch(' ');
            od_put_uint(v, kind == 'x' ? 16 : 8, width, '0');
        } else if (kind == 'u') {
            out_ch(' ');
            od_put_uint(v, 10, width, ' ');
        } else {
            long long sv;
            if (size == 8) {
                sv = (long long)v;
            } else {
                unsigned long long sign = (unsigned long long)1 << (size * 8 - 1);
                if (v & sign)
                    sv = (long long)(v | ~((sign << 1) - 1));
                else
                    sv = (long long)v;
            }
            char tmp[32];
            int tn = 0;
            unsigned long long mag = sv < 0 ? (unsigned long long)(-sv)
                                            : (unsigned long long)sv;
            if (mag == 0)
                tmp[tn++] = '0';
            while (mag > 0 && tn < (int)sizeof tmp) {
                tmp[tn++] = (char)('0' + (int)(mag % 10));
                mag /= 10;
            }
            if (sv < 0)
                tmp[tn++] = '-';
            while (tn < width && tn < (int)sizeof tmp)
                tmp[tn++] = ' ';
            out_ch(' ');
            while (tn > 0)
                out_ch(tmp[--tn]);
        }
    }
}

static int t_od(int argc, char **argv)
{
    int no_addr = 0;
    char fmt = 'x';
    int size = 1;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        const char *a = argv[i];
        if (wc_streq(a, "--")) { i++; break; }
        if (wc_streq(a, "-An")) { no_addr = 1; i++; continue; }
        if (wc_streq(a, "-A")) {
            if (i + 1 >= argc) { err("od: option -A needs an argument\n"); return 1; }
            if (!wc_streq(argv[i + 1], "n")) { err("od: invalid option\n"); return 1; }
            no_addr = 1;
            i += 2;
            continue;
        }
        if (a[1] == 't') {
            const char *ts = a + 2;
            if (*ts == '\0') {
                if (i + 1 >= argc) { err("od: option -t needs an argument\n"); return 1; }
                ts = argv[++i];
            }
            char k = ts[0];
            int sz = 1;
            if (k != 'x' && k != 'o' && k != 'u' && k != 'd' && k != 'c') {
                err("od: invalid type\n");
                return 1;
            }
            ts++;
            if (*ts != '\0') {
                if (*ts == '1') sz = 1;
                else if (*ts == '2') sz = 2;
                else if (*ts == '4') sz = 4;
                else if (*ts == '8') sz = 8;
                else { err("od: invalid type\n"); return 1; }
                ts++;
                if (*ts != '\0') { err("od: invalid type\n"); return 1; }
            }
            fmt = k;
            size = (k == 'c') ? 1 : sz;
            i++;
            continue;
        }
        err("od: invalid option\n");
        return 2;
    }
    const char *path = i < argc ? argv[i] : NULL;
    long fd = open_in(path);
    if (fd < 0) { err("od: cannot open input\n"); return 1; }
    char buf[16];
    unsigned long off = 0;
    int width = od_width(fmt, size);
    for (;;) {
        long n = wc_read(fd, buf, sizeof buf);
        if (n <= 0) break;
        if (!no_addr)
            od_addr(off);
        od_cell(fmt, size, width, buf, (int)n);
        out("\n");
        off += (unsigned long)n;
    }
    if (!no_addr) {
        od_addr(off);
        out("\n");
    }
    close_in(fd);
    return 0;
}

/* ---- diff ------------------------------------------------------------- */

#define DIFF_MAX 200

struct diff_op {
    char kind;                  /* ' ' context, '-' delete, '+' insert */
    const char *text;
    int oldno, newno;           /* 1-based line numbers at this position */
};

static void diff_putn(const char *s)
{
    out(s);
    out("\n");
}

/* Emit a unified hunk (3 context lines) from the edit script ops[0..n). */
static void diff_unified(const char *name1, const char *name2,
                         struct diff_op *ops, int n, int context)
{
    int chg[DIFF_MAX * 2 + 2];
    int nchg = 0;
    for (int i = 0; i < n; i++)
        if (ops[i].kind != ' ')
            chg[nchg++] = i;
    if (nchg == 0)
        return;
    out("--- ");
    diff_putn(name1);
    out("+++ ");
    diff_putn(name2);
    int c = 0;
    while (c < nchg) {
        int first = chg[c];
        int lastchg = first;
        c++;
        while (c < nchg) {
            int gap = chg[c] - lastchg - 1;
            if (gap <= context * 2) {
                lastchg = chg[c];
                c++;
            } else {
                break;
            }
        }
        int hs = first - context;
        if (hs < 0) hs = 0;
        int he = lastchg + context;
        if (he >= n) he = n - 1;
        int old_start = 0, new_start = 0, old_count = 0, new_count = 0;
        for (int i = hs; i <= he; i++) {
            char k = ops[i].kind;
            if (k != '+') {
                if (old_count == 0) old_start = ops[i].oldno;
                old_count++;
            }
            if (k != '-') {
                if (new_count == 0) new_start = ops[i].newno;
                new_count++;
            }
        }
        if (old_count == 0)
            old_start = ops[hs].oldno - 1;
        if (new_count == 0)
            new_start = ops[hs].newno - 1;
        char hdr[96];
        unsigned hn = 0;
        hn = wc_app_str(hdr, hn, "@@ -");
        hn = wc_app_dec(hdr, hn, (unsigned long)old_start);
        if (old_count != 1) {
            hn = wc_app_str(hdr, hn, ",");
            hn = wc_app_dec(hdr, hn, (unsigned long)old_count);
        }
        hn = wc_app_str(hdr, hn, " +");
        hn = wc_app_dec(hdr, hn, (unsigned long)new_start);
        if (new_count != 1) {
            hn = wc_app_str(hdr, hn, ",");
            hn = wc_app_dec(hdr, hn, (unsigned long)new_count);
        }
        hn = wc_app_str(hdr, hn, " @@");
        outn(hdr, (int)hn);
        out("\n");
        for (int i = hs; i <= he; i++) {
            out_ch(ops[i].kind);
            out(ops[i].text);
            out("\n");
        }
    }
}

static int t_diff(int argc, char **argv)
{
    int unified = 0, context = 3;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        if (wc_streq(argv[i], "-q")) { i++; continue; }
        if (wc_streq(argv[i], "-u") || wc_streq(argv[i], "--unified")) {
            unified = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "-U")) {
            if (i + 1 >= argc) { err("diff: -U needs a number\n"); return 2; }
            int v = (int)cub_atol(argv[++i]);
            context = v < 0 ? 0 : v > 20 ? 20 : v;
            unified = 1;
            i++;
            continue;
        }
        if (argv[i][1] == 'U' && argv[i][2] != '\0') {
            int v = (int)cub_atol(argv[i] + 2);
            context = v < 0 ? 0 : v > 20 ? 20 : v;
            unified = 1;
            i++;
            continue;
        }
        err("diff: only plain two-file diff and -u are supported\n");
        return 2;
    }
    if (argc - i < 2) { err("usage: diff [-u] FILE1 FILE2\n"); return 2; }
    const char *name1 = argv[i], *name2 = argv[i + 1];
    long f1 = open_in(name1), f2 = open_in(name2);
    if (f1 < 0 || f2 < 0) {
        err("diff: cannot open input\n");
        if (f1 > 2) wc_close(f1);
        if (f2 > 2) wc_close(f2);
        return 2;
    }
    static char a[DIFF_MAX][UT_LINE_MAX];
    static char b[DIFF_MAX][UT_LINE_MAX];
    struct ut_reader r;
    int na = 0, nb = 0;
    ut_reader_init(&r, f1);
    while (na < DIFF_MAX && ut_getline(&r, a[na], UT_LINE_MAX)) na++;
    ut_reader_init(&r, f2);
    while (nb < DIFF_MAX && ut_getline(&r, b[nb], UT_LINE_MAX)) nb++;
    close_in(f1);
    close_in(f2);
    static unsigned short dp[DIFF_MAX + 1][DIFF_MAX + 1];
    for (int x = na; x >= 0; x--)
        for (int y = nb; y >= 0; y--) {
            if (x == na || y == nb) dp[x][y] = 0;
            else if (wc_streq(a[x], b[y])) dp[x][y] = (unsigned short)(dp[x + 1][y + 1] + 1);
            else dp[x][y] = dp[x + 1][y] >= dp[x][y + 1] ? dp[x + 1][y] : dp[x][y + 1];
        }
    int same = na == nb;
    if (same)
        for (int x = 0; x < na; x++)
            if (!wc_streq(a[x], b[x])) { same = 0; break; }
    if (same)
        return 0;
    int x = 0, y = 0;
    if (unified) {
        static struct diff_op ops[DIFF_MAX * 2 + 2];
        int nops = 0;
        while (x < na || y < nb) {
            if (x < na && y < nb && wc_streq(a[x], b[y])) {
                ops[nops].kind = ' ';
                ops[nops].text = a[x];
                ops[nops].oldno = x + 1;
                ops[nops].newno = y + 1;
                nops++;
                x++; y++;
            } else if (x < na && (y >= nb || dp[x + 1][y] >= dp[x][y + 1])) {
                ops[nops].kind = '-';
                ops[nops].text = a[x];
                ops[nops].oldno = x + 1;
                ops[nops].newno = y + 1;
                nops++;
                x++;
            } else {
                ops[nops].kind = '+';
                ops[nops].text = b[y];
                ops[nops].oldno = x + 1;
                ops[nops].newno = y + 1;
                nops++;
                y++;
            }
        }
        diff_unified(name1, name2, ops, nops, context);
        return 1;
    }
    int oldn = 0, newn = 0;
    while (x < na || y < nb) {
        int op = 0; /* 0=equal 1=del 2=ins */
        if (x < na && y < nb && wc_streq(a[x], b[y])) op = 0;
        else if (x < na && (y >= nb || dp[x + 1][y] >= dp[x][y + 1])) op = 1;
        else op = 2;
        if (op == 0) { x++; y++; oldn = x; newn = y; continue; }
        int xs = x, ys = y;
        int nd = 0, ni = 0;
        /* collect a contiguous run of deletions followed by insertions */
        while (x < na || y < nb) {
            if (x < na && y < nb && wc_streq(a[x], b[y])) break;
            if (x < na && (y >= nb || dp[x + 1][y] >= dp[x][y + 1])) { x++; nd++; }
            else { y++; ni++; }
        }
        char hdr[64];
        unsigned hn = 0;
        if (nd > 0 && ni > 0) {
            hn = wc_app_dec(hdr, hn, (unsigned long)(xs + 1));
            if (nd > 1) { hn = wc_app_str(hdr, hn, ","); hn = wc_app_dec(hdr, hn, (unsigned long)x); }
            hn = wc_app_str(hdr, hn, "c");
            hn = wc_app_dec(hdr, hn, (unsigned long)(ys + 1));
            if (ni > 1) { hn = wc_app_str(hdr, hn, ","); hn = wc_app_dec(hdr, hn, (unsigned long)y); }
        } else if (nd > 0) {
            hn = wc_app_dec(hdr, hn, (unsigned long)(xs + 1));
            if (nd > 1) { hn = wc_app_str(hdr, hn, ","); hn = wc_app_dec(hdr, hn, (unsigned long)x); }
            hn = wc_app_str(hdr, hn, "d");
            hn = wc_app_dec(hdr, hn, (unsigned long)ys);
        } else {
            hn = wc_app_dec(hdr, hn, (unsigned long)xs);
            hn = wc_app_str(hdr, hn, "a");
            hn = wc_app_dec(hdr, hn, (unsigned long)(ys + 1));
            if (ni > 1) { hn = wc_app_str(hdr, hn, ","); hn = wc_app_dec(hdr, hn, (unsigned long)y); }
        }
        outn(hdr, (int)hn);
        out("\n");
        for (int k = 0; k < nd; k++) { out("< "); out(a[xs + k]); out("\n"); }
        if (nd > 0 && ni > 0) out("---\n");
        for (int k = 0; k < ni; k++) { out("> "); out(b[ys + k]); out("\n"); }
        oldn = x;
        newn = y;
    }
    (void)oldn; (void)newn;
    return 1;
}

/* ---- timeout / xargs / file ------------------------------------------- */

static int resolve_cmd(const char *cmd, char *out, int cap)
{
    if (cmd[0] == '/' || cmd[0] == '.') {
        int n = 0;
        for (; cmd[n] != '\0' && n < cap - 1; n++) out[n] = cmd[n];
        out[n] = '\0';
        return 0;
    }
    const char *pre = "/bin/";
    int n = 0;
    for (int i = 0; pre[i] != '\0' && n < cap - 1; i++) out[n++] = pre[i];
    for (int i = 0; cmd[i] != '\0' && n < cap - 1; i++) out[n++] = cmd[i];
    out[n] = '\0';
    if (wc_access(out, WC_X_OK) == 0)
        return 0;
    n = 0;
    for (int i = 0; cmd[i] != '\0' && n < cap - 1; i++) out[n++] = cmd[i];
    out[n] = '\0';
    return 0;
}

static int t_timeout(int argc, char **argv)
{
    if (argc < 3) { err("usage: timeout SECONDS COMMAND [ARG...]\n"); return 125; }
    if (argv[1][0] == '\0') { err("timeout: bad duration\n"); return 125; }
    for (int k = 0; argv[1][k] != '\0'; k++)
        if (argv[1][k] < '0' || argv[1][k] > '9') {
            err("timeout: bad duration\n");
            return 125;
        }
    long secs = cub_atol(argv[1]);
    if (secs < 0) { err("timeout: bad duration\n"); return 125; }
    char path[UT_PATH_MAX];
    resolve_cmd(argv[2], path, (int)sizeof path);
    long pid = wc_fork();
    if (pid < 0) { err("timeout: fork failed\n"); return 125; }
    if (pid == 0) {
        wc_exec(path, argc - 2, &argv[2], 0);
        wc_exit(127);
    }
    unsigned long start = wc_ticks();
    int code = 0;
    for (;;) {
        long r = wc_waitpid(pid, &code, WC_WNOHANG);
        if (r == pid)
            return code;
        if (wc_ticks() - start >= (unsigned long)secs * 100UL) {
            wc_kill(pid, SIGTERM);
            wc_sleep(100);
            long r2 = wc_waitpid(pid, &code, WC_WNOHANG);
            if (r2 != pid) {
                wc_kill(pid, SIGKILL);
                wc_waitpid(pid, &code, 0);
            }
            return 124;
        }
        wc_sleep(20);
    }
}

#define XARGS_TOK 128
#define XARGS_ARG 128

/* Split input for xargs.  In NUL mode every byte except '\0' is literal and
 * each token is an argv word as-is.  Otherwise whitespace separates words,
 * quotes group them and backslash escapes the next byte (POSIX xargs rules).
 * Returns the number of tokens stored in toks (bounded by XARGS_TOK). */
static int xargs_tokenize(const char *input, long n, int nul,
                          char toks[XARGS_TOK][XARGS_ARG], int *overflow)
{
    int nt = 0;
    long p = 0;
    *overflow = 0;
    if (nul) {
        while (p < n) {
            long e = p;
            while (e < n && input[e] != '\0') e++;
            if (e > p) {
                if (nt >= XARGS_TOK) { *overflow = 1; break; }
                int k = 0;
                for (long q = p; q < e && k < XARGS_ARG - 1; q++)
                    toks[nt][k++] = input[q];
                toks[nt][k] = '\0';
                nt++;
            }
            p = e < n ? e + 1 : n;
        }
        return nt;
    }
    while (p < n) {
        while (p < n && (input[p] == ' ' || input[p] == '\t' ||
                         input[p] == '\n' || input[p] == '\r'))
            p++;
        if (p >= n)
            break;
        if (nt >= XARGS_TOK) { *overflow = 1; break; }
        int k = 0;
        char quote = 0;
        while (p < n) {
            char c = input[p];
            if (quote) {
                if (c == quote) { quote = 0; p++; continue; }
                if (c == '\\' && quote == '"' && p + 1 < n) { p++; c = input[p]; }
            } else {
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                    break;
                if (c == '\'' || c == '"') { quote = c; p++; continue; }
                if (c == '\\' && p + 1 < n) { p++; c = input[p]; }
            }
            if (k < XARGS_ARG - 1) toks[nt][k++] = c;
            p++;
        }
        toks[nt][k] = '\0';
        nt++;
    }
    return nt;
}

/* Read whole stdin; NUL bytes are data in -0 mode, so return the byte count
 * through *out_len and always NUL-terminate one byte past the data. */
static long xargs_read_input(char *buf, int cap, long *out_len)
{
    long total = 0;
    for (;;) {
        if (total >= cap - 1) {
            /* Probe for one more byte so a long input is refused, not cut. */
            char extra;
            long r = wc_read(STDIN_FILENO, &extra, 1);
            if (r < 0)
                return -1;
            if (r > 0)
                return -2;
            break;
        }
        long r = wc_read(STDIN_FILENO, buf + total, (unsigned long)(cap - 1 - total));
        if (r < 0)
            return -1;
        if (r == 0)
            break;
        total += r;
    }
    buf[total] = '\0';
    *out_len = total;
    return 0;
}

/* Replace every occurrence of needle in src with repl (or keep src if no
 * occurrence).  The result is bounded to cap-1 bytes. */
static void xargs_subst(const char *src, const char *needle, const char *repl,
                        char *dst, int cap)
{
    int o = 0;
    int nl = 0, rl = 0;
    while (needle[nl] != '\0') nl++;
    while (repl[rl] != '\0') rl++;
    if (nl <= 0) {
        for (int i = 0; src[i] && o < cap - 1; i++) dst[o++] = src[i];
        dst[o] = '\0';
        return;
    }
    int i = 0;
    while (src[i] != '\0') {
        int hit = 0;
        if (src[i] == needle[0]) {
            int k = 0;
            while (k < nl && src[i + k] == needle[k]) k++;
            if (k == nl) hit = 1;
        }
        if (hit) {
            for (int k = 0; k < rl && o < cap - 1; k++) dst[o++] = repl[k];
            i += nl;
        } else {
            if (o < cap - 1) dst[o++] = src[i];
            i++;
        }
    }
    dst[o] = '\0';
}

static int xargs_run(const char *cpath, char *cmd, char **av, int ac)
{
    av[ac] = 0;
    (void)cmd;
    long pid = wc_spawn_args(cpath, ac, av);
    if (pid < 0) {
        err("xargs: cannot run command\n");
        return 127;
    }
    int code = 0;
    wc_waitpid(pid, &code, 0);
    return code;
}

static int t_xargs(int argc, char **argv)
{
    int max_args = 64;
    int nul = 0, no_run_empty = 0;
    const char *repl = NULL;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        if (wc_streq(argv[i], "-0")) { nul = 1; i++; continue; }
        if (wc_streq(argv[i], "-r")) { no_run_empty = 1; i++; continue; }
        if (wc_streq(argv[i], "-n") && i + 1 < argc) {
            max_args = (int)cub_atol(argv[++i]);
            i++;
            continue;
        }
        if (argv[i][1] == 'n' && argv[i][2] != '\0') {
            max_args = (int)cub_atol(argv[i] + 2);
            i++;
            continue;
        }
        if (wc_streq(argv[i], "-I") && i + 1 < argc) {
            repl = argv[++i];
            i++;
            continue;
        }
        if (argv[i][1] == 'I' && argv[i][2] != '\0') {
            repl = argv[i] + 2;
            i++;
            continue;
        }
        err("xargs: invalid option\n");
        return 2;
    }
    if (repl != NULL && repl[0] == '\0') {
        err("xargs: -I needs a non-empty replacement string\n");
        return 2;
    }
    if (max_args < 1) max_args = 1;
    if (max_args > XARGS_TOK) max_args = XARGS_TOK;
    static char input[32768];
    static char toks[XARGS_TOK][XARGS_ARG];
    long n = 0;
    long xr = xargs_read_input(input, (int)sizeof input, &n);
    if (xr == -2) { err("xargs: input too long\n"); return 1; }
    if (xr != 0) { err("xargs: read error\n"); return 1; }
    int overflow = 0;
    int nt = xargs_tokenize(input, n, nul, toks, &overflow);
    if (overflow) { err("xargs: too many arguments\n"); return 1; }
    char cpath[UT_PATH_MAX];
    const char *cmd = i < argc ? argv[i] : "echo";
    resolve_cmd(cmd, cpath, (int)sizeof cpath);
    int base = i < argc ? i + 1 : argc;
    int rc = 0;
    if (nt == 0) {
        if (no_run_empty)
            return 0;
        char *av[XARGS_TOK + 32];
        int ac = 0;
        av[ac++] = (char *)cmd;
        for (int k = base; k < argc && ac < XARGS_TOK + 31; k++) av[ac++] = argv[k];
        return xargs_run(cpath, (char *)cmd, av, ac);
    }
    if (repl != NULL) {
        /* -I: one logical input line per invocation.  In NUL mode the token
         * is already the whole record; otherwise re-split by newline only so
         * spaces inside a line stay part of the replacement value. */
        static char lines[XARGS_TOK][XARGS_ARG];
        int nl = 0;
        if (nul) {
            for (int k = 0; k < nt; k++) {
                int m = 0;
                while (toks[k][m] && m < XARGS_ARG - 1) {
                    lines[nl][m] = toks[k][m];
                    m++;
                }
                lines[nl][m] = '\0';
                nl++;
            }
        } else {
            long p = 0;
            while (p < n && nl < XARGS_TOK) {
                long e = p;
                while (e < n && input[e] != '\n') e++;
                long s0 = p, e0 = e;
                while (s0 < e0 && (input[s0] == ' ' || input[s0] == '\t')) s0++;
                if (e0 > s0 && input[e0 - 1] == '\r') e0--;
                while (e0 > s0 && (input[e0 - 1] == ' ' || input[e0 - 1] == '\t')) e0--;
                if (e0 > s0) {
                    int m = 0;
                    for (long q = s0; q < e0 && m < XARGS_ARG - 1; q++)
                        lines[nl][m++] = input[q];
                    lines[nl][m] = '\0';
                    nl++;
                }
                p = e < n ? e + 1 : n;
            }
        }
        for (int k = 0; k < nl; k++) {
            char *av[XARGS_TOK + 32];
            static char subargs[XARGS_TOK + 32][XARGS_ARG * 2];
            int ac = 0;
            av[ac++] = (char *)cmd;
            for (int k2 = base; k2 < argc && ac < XARGS_TOK + 31; k2++) {
                xargs_subst(argv[k2], repl, lines[k], subargs[ac],
                            (int)sizeof subargs[ac]);
                av[ac] = subargs[ac];
                ac++;
            }
            int code = xargs_run(cpath, (char *)cmd, av, ac);
            if (code != 0) rc = code;
            if (code == 127) break;
        }
        return rc;
    }
    for (int pos = 0; pos < nt; pos += max_args) {
        char *av[XARGS_TOK + 32];
        int ac = 0;
        av[ac++] = (char *)cmd;
        for (int k = base; k < argc && ac < XARGS_TOK + 31; k++) av[ac++] = argv[k];
        int end = pos + max_args < nt ? pos + max_args : nt;
        for (int k = pos; k < end; k++) av[ac++] = toks[k];
        int code = xargs_run(cpath, (char *)cmd, av, ac);
        if (code != 0) rc = code;
        if (code == 127) break;
    }
    return rc;
}

static int starts_with(const char *buf, long n, const char *sig, int sl)
{
    if (n < sl)
        return 0;
    for (int i = 0; i < sl; i++)
        if ((unsigned char)buf[i] != (unsigned char)sig[i])
            return 0;
    return 1;
}

static const char *classify(const char *buf, long n)
{
    if (n == 0)
        return "empty";
    if (starts_with(buf, n, "\x7f" "ELF", 4) && n >= 5) {
        int cls = (unsigned char)buf[4];
        if (cls == 2) return "ELF 64-bit LSB executable";
        if (cls == 1) return "ELF 32-bit LSB executable";
        return "ELF object";
    }
    if (starts_with(buf, n, "\x89PNG\r\n\x1a\n", 8)) return "PNG image data";
    if (starts_with(buf, n, "\xff\xd8\xff", 3)) return "JPEG image data";
    if (starts_with(buf, n, "GIF87a", 6) || starts_with(buf, n, "GIF89a", 6)) return "GIF image data";
    if (starts_with(buf, n, "%PDF-", 5)) return "PDF document";
    if (starts_with(buf, n, "PK\x03\x04", 4)) return "Zip archive data";
    if (starts_with(buf, n, "\x1f\x8b", 2)) return "gzip compressed data";
    if (n >= 263 && buf[257] == 'u' && buf[258] == 's' && buf[259] == 't' &&
        buf[260] == 'a' && buf[261] == 'r')
        return "POSIX tar archive";
    int text = 1;
    for (long i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 0) { text = 0; break; }
        if (c < 32 && c != '\n' && c != '\r' && c != '\t' && c != '\f' && c != 0x1b)
            text = 0;
    }
    return text ? "ASCII text" : "data";
}

static int t_file(int argc, char **argv)
{
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--")) i++;
    if (i >= argc) { err("usage: file FILE...\n"); return 1; }
    int rc = 0;
    static char buf[600];
    for (; i < argc; i++) {
        long fd = wc_open(argv[i]);
        if (fd < 0) {
            out(argv[i]);
            out(": cannot open\n");
            rc = 1;
            continue;
        }
        long n = wc_read(fd, buf, sizeof buf);
        wc_close(fd);
        if (n < 0) n = 0;
        out(argv[i]);
        out(": ");
        out(classify(buf, n));
        out("\n");
    }
    return rc;
}


/* ---- md5sum / sha256sum ----------------------------------------------- */

static const char hexdig[] = "0123456789abcdef";

/* MD5 */
static unsigned md5_a, md5_b, md5_c, md5_d;
static unsigned char md5_blk[64];
static unsigned md5_blen;
static unsigned long long md5_total;

static unsigned rotl(unsigned x, unsigned n) { return (x << n) | (x >> (32 - n)); }

static void md5_transform(const unsigned char *p)
{
    static const unsigned K[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u};
    static const unsigned R[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
    unsigned M[16];
    for (int i = 0; i < 16; i++)
        M[i] = (unsigned)p[i*4] | ((unsigned)p[i*4+1] << 8) |
               ((unsigned)p[i*4+2] << 16) | ((unsigned)p[i*4+3] << 24);
    unsigned A = md5_a, B = md5_b, C = md5_c, D = md5_d;
    for (int i = 0; i < 64; i++) {
        unsigned F, g;
        if (i < 16) { F = (B & C) | (~B & D); g = (unsigned)i; }
        else if (i < 32) { F = (D & B) | (~D & C); g = (unsigned)(5*i + 1) & 15; }
        else if (i < 48) { F = B ^ C ^ D; g = (unsigned)(3*i + 5) & 15; }
        else { F = C ^ (B | ~D); g = (unsigned)(7*i) & 15; }
        unsigned tmp = D; D = C; C = B;
        B = B + rotl(A + F + K[i] + M[g], R[i]);
        A = tmp;
    }
    md5_a += A; md5_b += B; md5_c += C; md5_d += D;
}

static void md5_update(const unsigned char *p, unsigned long n)
{
    md5_total += n;
    while (n--) {
        md5_blk[md5_blen++] = *p++;
        if (md5_blen == 64) { md5_transform(md5_blk); md5_blen = 0; }
    }
}

static void md5_final(unsigned char out[16])
{
    unsigned long long bits = md5_total * 8ULL;
    unsigned char pad[72];
    for (int i = 0; i < 72; i++) pad[i] = 0;
    pad[0] = 0x80;
    unsigned need = md5_blen < 56 ? 56 - md5_blen : 120 - md5_blen;
    md5_update(pad, need);
    unsigned char len[8];
    for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (8 * i));
    md5_update(len, 8);
    unsigned st[4] = {md5_a, md5_b, md5_c, md5_d};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out[i*4+j] = (unsigned char)(st[i] >> (8 * j));
}

/* SHA-256 */
static unsigned sh_h[8];
static unsigned char sh_blk[64];
static unsigned sh_blen;
static unsigned long long sh_total;
static unsigned sh_ror(unsigned x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void sha_transform(const unsigned char *p)
{
    static const unsigned K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
    unsigned w[64];
    for (int t = 0; t < 16; t++)
        w[t] = ((unsigned)p[t*4] << 24) | ((unsigned)p[t*4+1] << 16) |
               ((unsigned)p[t*4+2] << 8) | (unsigned)p[t*4+3];
    for (int t = 16; t < 64; t++) {
        unsigned s0 = sh_ror(w[t-15],7) ^ sh_ror(w[t-15],18) ^ (w[t-15] >> 3);
        unsigned s1 = sh_ror(w[t-2],17) ^ sh_ror(w[t-2],19) ^ (w[t-2] >> 10);
        w[t] = w[t-16] + s0 + w[t-7] + s1;
    }
    unsigned a = sh_h[0], b = sh_h[1], c = sh_h[2], d = sh_h[3];
    unsigned e = sh_h[4], f = sh_h[5], g = sh_h[6], hh = sh_h[7];
    for (int t = 0; t < 64; t++) {
        unsigned S1 = sh_ror(e,6) ^ sh_ror(e,11) ^ sh_ror(e,25);
        unsigned ch = (e & f) ^ (~e & g);
        unsigned t1 = hh + S1 + ch + K[t] + w[t];
        unsigned S0 = sh_ror(a,2) ^ sh_ror(a,13) ^ sh_ror(a,22);
        unsigned maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    sh_h[0] += a; sh_h[1] += b; sh_h[2] += c; sh_h[3] += d;
    sh_h[4] += e; sh_h[5] += f; sh_h[6] += g; sh_h[7] += hh;
}

static void sha_update(const unsigned char *p, unsigned long n)
{
    sh_total += n;
    while (n--) {
        sh_blk[sh_blen++] = *p++;
        if (sh_blen == 64) { sha_transform(sh_blk); sh_blen = 0; }
    }
}

static void sha_final(unsigned char out[32])
{
    unsigned long long bits = sh_total * 8ULL;
    unsigned char pad[72];
    for (int i = 0; i < 72; i++) pad[i] = 0;
    pad[0] = 0x80;
    unsigned need = sh_blen < 56 ? 56 - sh_blen : 120 - sh_blen;
    sha_update(pad, need);
    unsigned char len[8];
    for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha_update(len, 8);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 4; j++)
            out[i*4+j] = (unsigned char)(sh_h[i] >> (24 - 8 * j));
}

static int hash_hex(const char *path, int is_sha, char *hex)
{
    long fd = open_in(path);
    if (fd < 0)
        return -1;
    if (is_sha) {
        sh_h[0]=0x6a09e667u; sh_h[1]=0xbb67ae85u; sh_h[2]=0x3c6ef372u; sh_h[3]=0xa54ff53au;
        sh_h[4]=0x510e527fu; sh_h[5]=0x9b05688cu; sh_h[6]=0x1f83d9abu; sh_h[7]=0x5be0cd19u;
        sh_blen = 0; sh_total = 0;
    } else {
        md5_a=0x67452301u; md5_b=0xefcdab89u; md5_c=0x98badcfeu; md5_d=0x10325476u;
        md5_blen = 0; md5_total = 0;
    }
    unsigned char buf[2048];
    for (;;) {
        long r = wc_read(fd, buf, sizeof buf);
        if (r <= 0) break;
        if (is_sha) sha_update(buf, (unsigned long)r);
        else md5_update(buf, (unsigned long)r);
    }
    close_in(fd);
    unsigned char dig[32];
    int n = is_sha ? 32 : 16;
    if (is_sha) sha_final(dig); else md5_final(dig);
    int k = 0;
    for (int i = 0; i < n; i++) {
        hex[k++] = hexdig[dig[i] >> 4];
        hex[k++] = hexdig[dig[i] & 15];
    }
    hex[k] = '\0';
    return 0;
}

static int hash_file(const char *path, int is_sha)
{
    char hex[129];
    if (hash_hex(path, is_sha, hex) != 0) {
        err((is_sha ? "sha256sum: cannot open " : "md5sum: cannot open "));
        err(path);
        err("\n");
        return 1;
    }
    char line[UT_LINE_MAX];
    int k = 0;
    for (int i = 0; hex[i] && k < 120; i++) line[k++] = hex[i];
    line[k++] = ' ';
    line[k++] = ' ';
    for (int i = 0; path[i] && k < (int)sizeof line - 2; i++) line[k++] = path[i];
    line[k++] = '\n';
    wc_write(STDOUT_FILENO, line, (unsigned long)k);
    return 0;
}

static int hash_verify(const char *list, int is_sha, int quiet)
{
    long fd = open_in(list);
    if (fd < 0) {
        err((is_sha ? "sha256sum: cannot open " : "md5sum: cannot open "));
        err(list); err("\n");
        return 1;
    }
    struct ut_reader r;
    ut_reader_init(&r, fd);
    char line[UT_LINE_MAX];
    int rc = 0;
    int want = is_sha ? 64 : 32;
    while (ut_getline(&r, line, sizeof line)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        int okfmt = 1;
        for (int i = 0; i < want; i++) {
            char c = p[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) { okfmt = 0; break; }
        }
        if (!okfmt || (p[want] != ' ' && p[want] != '\t')) {
            if (!quiet) { err("hashsum: improperly formatted line\n"); }
            rc = 1;
            continue;
        }
        char expect[129];
        for (int i = 0; i < want; i++) {
            char c = p[i];
            if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
            expect[i] = c;
        }
        expect[want] = '\0';
        p += want;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '*') p++;
        char name[UT_LINE_MAX];
        int nl = 0;
        while (*p && nl < (int)sizeof name - 1) name[nl++] = *p++;
        name[nl] = '\0';
        char got[129];
        if (hash_hex(name, is_sha, got) != 0) {
            err(name); err(": FAILED open or read\n");
            rc = 1;
            continue;
        }
        if (wc_streq(got, expect)) {
            if (!quiet) { out(name); out(": OK\n"); }
        } else {
            out(name); out(": FAILED\n");
            rc = 1;
        }
    }
    close_in(fd);
    return rc;
}

static int t_hash(int argc, char **argv, int is_sha)
{
    int check = 0, quiet = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        if (wc_streq(argv[i], "-c") || wc_streq(argv[i], "--check")) { check = 1; i++; continue; }
        if (wc_streq(argv[i], "--quiet")) { quiet = 1; i++; continue; }
        break;
    }
    if (check) {
        if (i >= argc)
            return hash_verify("-", is_sha, quiet);
        int rc = 0;
        for (; i < argc; i++)
            if (hash_verify(argv[i], is_sha, quiet) != 0) rc = 1;
        return rc;
    }
    if (i >= argc)
        return hash_file("-", is_sha);
    int rc = 0;
    for (; i < argc; i++)
        if (hash_file(argv[i], is_sha) != 0)
            rc = 1;
    return rc;
}

/* ---- dispatch --------------------------------------------------------- */

static unsigned sha1_blen;
static unsigned long long sha1_total;
static unsigned sha1_h[5];
static unsigned char sha1_blk[64];
static unsigned sha1_blen;
static unsigned long long sha1_total;

static unsigned rol32(unsigned x, unsigned n) { return (x << n) | (x >> (32 - n)); }

static void sha1_transform(const unsigned char *p)
{
    unsigned w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((unsigned)p[i*4] << 24) | ((unsigned)p[i*4+1] << 16) |
               ((unsigned)p[i*4+2] << 8) | (unsigned)p[i*4+3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
    unsigned a = sha1_h[0], b = sha1_h[1], c = sha1_h[2], d = sha1_h[3], e = sha1_h[4];
    for (int i = 0; i < 80; i++) {
        unsigned f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        unsigned t = rol32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol32(b, 30); b = a; a = t;
    }
    sha1_h[0] += a; sha1_h[1] += b; sha1_h[2] += c; sha1_h[3] += d; sha1_h[4] += e;
}

static void sha1_update(const unsigned char *p, unsigned long n)
{
    sha1_total += n;
    while (n--) {
        sha1_blk[sha1_blen++] = *p++;
        if (sha1_blen == 64) { sha1_transform(sha1_blk); sha1_blen = 0; }
    }
}

static void sha1_final(unsigned char out[20])
{
    unsigned long long bits = sha1_total * 8ULL;
    unsigned char pad[72];
    for (int i = 0; i < 72; i++) pad[i] = 0;
    pad[0] = 0x80;
    unsigned need = sha1_blen < 56 ? 56 - sha1_blen : 120 - sha1_blen;
    sha1_update(pad, need);
    unsigned char len[8];
    for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha1_update(len, 8);
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 4; j++)
            out[i*4+j] = (unsigned char)(sha1_h[i] >> (24 - 8 * j));
}

static int sha1_hex(const char *path, char *hex)
{
    long fd = open_in(path);
    if (fd < 0) return -1;
    sha1_h[0]=0x67452301u; sha1_h[1]=0xEFCDAB89u; sha1_h[2]=0x98BADCFEu;
    sha1_h[3]=0x10325476u; sha1_h[4]=0xC3D2E1F0u;
    sha1_blen = 0; sha1_total = 0;
    unsigned char buf[2048];
    long r;
    while ((r = wc_read(fd, buf, sizeof buf)) > 0)
        sha1_update(buf, (unsigned long)r);
    close_in(fd);
    unsigned char dig[20];
    sha1_final(dig);
    int k = 0;
    for (int i = 0; i < 20; i++) {
        hex[k++] = hexdig[dig[i] >> 4];
        hex[k++] = hexdig[dig[i] & 15];
    }
    hex[k] = '\0';
    return 0;
}

static int sha1_file(const char *path)
{
    char hex[41];
    if (sha1_hex(path, hex) != 0) { err("sha1sum: cannot open input\n"); return 1; }
    char line[UT_LINE_MAX];
    int k = 0;
    for (int i = 0; i < 40; i++) line[k++] = hex[i];
    line[k++] = ' '; line[k++] = ' ';
    for (int i = 0; path[i] && k < (int)sizeof line - 2; i++) line[k++] = path[i];
    line[k++] = '\n';
    wc_write(STDOUT_FILENO, line, (unsigned long)k);
    return 0;
}

static int sha1_verify(const char *list, int quiet)
{
    long fd = open_in(list);
    if (fd < 0) { err("sha1sum: cannot open input\n"); return 1; }
    struct ut_reader r;
    ut_reader_init(&r, fd);
    char line[UT_LINE_MAX];
    int rc = 0;
    while (ut_getline(&r, line, sizeof line)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        int okfmt = 1;
        for (int i = 0; i < 40; i++) {
            char c = p[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) { okfmt = 0; break; }
        }
        if (!okfmt || (p[40] != ' ' && p[40] != '\t')) {
            if (!quiet) err("hashsum: improperly formatted line\n");
            rc = 1;
            continue;
        }
        char expect[41];
        for (int i = 0; i < 40; i++) {
            char c = p[i];
            if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
            expect[i] = c;
        }
        expect[40] = '\0';
        p += 40;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '*') p++;
        char name[UT_LINE_MAX];
        int nl = 0;
        while (*p && nl < (int)sizeof name - 1) name[nl++] = *p++;
        name[nl] = '\0';
        char got[41];
        if (sha1_hex(name, got) != 0) {
            err(name); err(": FAILED open or read\n");
            rc = 1;
            continue;
        }
        if (wc_streq(got, expect)) {
            if (!quiet) { out(name); out(": OK\n"); }
        } else {
            out(name); out(": FAILED\n");
            rc = 1;
        }
    }
    close_in(fd);
    return rc;
}

static int t_sha1(int argc, char **argv)
{
    int check = 0, quiet = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        if (wc_streq(argv[i], "-c") || wc_streq(argv[i], "--check")) { check = 1; i++; continue; }
        if (wc_streq(argv[i], "--quiet")) { quiet = 1; i++; continue; }
        break;
    }
    if (check) {
        if (i >= argc) return sha1_verify("-", quiet);
        int rc = 0;
        for (; i < argc; i++) if (sha1_verify(argv[i], quiet) != 0) rc = 1;
        return rc;
    }
    if (i >= argc) return sha1_file("-");
    int rc = 0;
    for (; i < argc; i++)
        if (sha1_file(argv[i]) != 0) rc = 1;
    return rc;
}

/* ---- cal / nohup / patch (0.1.605) ----------------------------------- */

static void cal_month(int month, int year)
{
    static const char *names[12] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"
    };
    char title[40];
    int tl = 0;
    for (const char *s = names[month - 1]; *s; s++) title[tl++] = *s;
    title[tl++] = ' ';
    char yb[12]; int yn = 0;
    int y = year;
    if (y == 0) yb[yn++] = '0';
    while (y > 0) { yb[yn++] = (char)('0' + y % 10); y /= 10; }
    while (yn > 0) title[tl++] = yb[--yn];
    title[tl] = '\0';
    int pad = tl < 20 ? (20 - tl) / 2 : 0;
    for (int k = 0; k < pad; k++) out_ch(' ');
    for (int k = 0; k < tl; k++) out_ch(title[k]);
    out("\nSu Mo Tu We Th Fr Sa\n");
    int first = cub_weekday(year, month, 1);
    int days = cub_month_days(year, month);
    int col = first;
    for (int k = 0; k < first; k++) { if (k > 0) out_ch(' '); out("  "); }
    for (int d = 1; d <= days; d++) {
        if (col > 0) out_ch(' ');
        if (d < 10) out_ch(' ');
        wc_put_dec(STDOUT_FILENO, (unsigned long)d);
        col++;
        if (col == 7) { out("\n"); col = 0; }
    }
    if (col != 0) out("\n");
}

static int t_cal(int argc, char **argv)
{
    int month = 0, year = 0;
    if (argc == 1) {
        struct wc_rtc r;
        if (wc_rtc(&r) != 0) { err("cal: no clock\n"); return 1; }
        month = r.month;
        year = r.year2 <= 69 ? 2000 + r.year2 : 1900 + r.year2;
    } else if (argc == 2) {
        year = (int)cub_atol(argv[1]);
        if (year < 1 || year > 9999) { err("cal: invalid year\n"); return 2; }
    } else if (argc == 3) {
        month = (int)cub_atol(argv[1]);
        year = (int)cub_atol(argv[2]);
        if (month < 1 || month > 12 || year < 1 || year > 9999) {
            err("cal: usage: cal [MONTH YEAR]\n"); return 2;
        }
    } else {
        err("cal: usage: cal [MONTH YEAR]\n"); return 2;
    }
    if (month == 0) {
        for (int m = 1; m <= 12; m++) {
            cal_month(m, year);
            if (m != 12) out("\n");
        }
    } else {
        cal_month(month, year);
    }
    return 0;
}

/* mkfifo [-m MODE] NAME...: create named pipes in the writable store. */
static int t_mkfifo(int argc, char **argv)
{
    int i = 1;
    long mode = -1;
    if (i < argc && wc_streq(argv[i], "--"))
        i++;
    else if (i < argc && wc_streq(argv[i], "-m") && i + 1 < argc) {
        const char *m = argv[i + 1];
        long v = 0;
        int ok = *m != '\0';
        while (*m) {
            if (*m < '0' || *m > '7') { ok = 0; break; }
            v = v * 8 + (*m - '0');
            m++;
        }
        if (!ok || v > 07777) { err("mkfifo: invalid mode\n"); return 1; }
        mode = v;
        i += 2;
    }
    if (i >= argc) {
        err("usage: mkfifo [-m MODE] NAME...\n");
        return 1;
    }
    int rc = 0;
    for (; i < argc; i++) {
        long r = wc_mkfifo(argv[i]);
        if (r < 0) {
            err("mkfifo: cannot create ");
            err(argv[i]);
            err("\n");
            rc = 1;
        } else if (mode >= 0) {
            (void)wc_chmod(argv[i], mode);
        }
    }
    return rc;
}

/* nice [-n N | -N] [COMMAND [ARG...]]: validate a nice value in [-20,19],
 * map it onto the kernel scheduler priority (-5..7, lower runs first) and
 * set it with SYS_SETPRIORITY in the child before exec.  Without COMMAND the
 * current niceness (derived from SYS_PROC_INFO priority) is printed. */
static int cu_nice_to_prio(long n)
{
    if (n < -20) n = -20;
    if (n > 19) n = 19;
    if (n < 0)
        return (int)(n / 4);
    return (int)(n * 7 / 19);
}
static int cu_prio_to_nice(int p)
{
    if (p <= 0) return p * 4;
    return p * 19 / 7;
}
static int t_nice(int argc, char **argv)
{
    int i = 1;
    long adj = 10;
    if (i < argc && wc_streq(argv[i], "--")) {
        i++;
    } else {
        while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
            const char *v = NULL;
            if (wc_streq(argv[i], "-n") && i + 1 < argc) {
                v = argv[i + 1];
                i += 2;
            } else if (argv[i][1] == 'n' && argv[i][2] != '\0') {
                v = argv[i] + 2;
                i++;
            } else if (argv[i][1] >= '0' && argv[i][1] <= '9') {
                int ok = 1;
                for (int k = 1; argv[i][k] != '\0'; k++)
                    if (argv[i][k] < '0' || argv[i][k] > '9') ok = 0;
                if (!ok) { err("nice: invalid adjustment\n"); return 125; }
                v = argv[i] + 1;
                i++;
            } else {
                err("usage: nice [-n N | -N] [COMMAND [ARG...]]\n");
                return 125;
            }
            int sign = 1;
            const char *p = v;
            if (*p == '+') p++;
            else if (*p == '-') { sign = -1; p++; }
            if (*p < '0' || *p > '9') { err("nice: invalid adjustment\n"); return 125; }
            long n = 0;
            while (*p >= '0' && *p <= '9') {
                n = n * 10 + (*p - '0');
                if (n > 100000) { n = 100000; }
                p++;
            }
            if (*p != '\0') { err("nice: invalid adjustment\n"); return 125; }
            adj = sign < 0 ? -n : n;
            break;
        }
    }
    struct wc_proc_info selfp;
    int cur_prio = 0;
    if (wc_proc_info(0, &selfp) == 0)
        cur_prio = selfp.priority;
    if (i >= argc) {
        long n = cu_prio_to_nice(cur_prio);
        if (n > 0) out("+");
        put_long(n);
        out("\n");
        return 0;
    }
    int target = cu_nice_to_prio((long)cu_prio_to_nice(cur_prio) + adj);
    char path[UT_PATH_MAX];
    resolve_cmd(argv[i], path, (int)sizeof path);
    long pid = wc_fork();
    if (pid < 0) { err("nice: fork failed\n"); return 126; }
    if (pid == 0) {
        (void)wc_setpriority(0, target);
        wc_exec(path, argc - i, &argv[i], 0);
        wc_exit(127);
    }
    int code = 0;
    long r;
    do {
        r = wc_waitpid(pid, &code, 0);
    } while (r == WC_EAGAIN);
    return r == pid ? code : 127;
}

static int t_nohup(int argc, char **argv)
{
    if (argc < 2) { err("usage: nohup COMMAND [ARG...]\n"); return 125; }
    struct wc_sigaction sa;
    sa.handler = WC_SIG_IGN;
    sa.mask = 0;
    sa.flags = 0;
    sa.reserved = 0;
    (void)wc_sigaction(SIGHUP, &sa, 0);
    /* POSIX/GNU nohup semantics: only redirect when the stream is still the
     * terminal. An explicit `nohup cmd > file` keeps its stdout; a terminal
     * stderr is pointed at the redirected stdout. */
    if (wc_isatty(STDOUT_FILENO)) {
        long ofd = wc_open_flags("nohup.out",
                                 WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
        if (ofd >= 0) {
            err("nohup: appending output to 'nohup.out'\n");
            wc_dup2(ofd, STDOUT_FILENO);
            wc_dup2(ofd, STDERR_FILENO);
            if (ofd > 2) wc_close(ofd);
        } else {
            err("nohup: cannot open 'nohup.out'\n");
        }
    } else if (wc_isatty(STDERR_FILENO)) {
        wc_dup2(STDOUT_FILENO, STDERR_FILENO);
    }
    char path[UT_PATH_MAX];
    resolve_cmd(argv[1], path, (int)sizeof path);
    long pid = wc_fork();
    if (pid < 0) { err("nohup: fork failed\n"); return 126; }
    if (pid == 0) {
        wc_exec(path, argc - 1, &argv[1], 0);
        wc_exit(127);
    }
    int code = 0;
    wc_waitpid(pid, &code, 0);
    return code;
}

/* ---- missing coreutils/busybox tools (0.1.646) ------------------------ */

static int t_pwd(int argc, char **argv)
{
    (void)argc; (void)argv;
    char buf[512];
    if (wc_getcwd(buf, sizeof buf) == 0) {
        err("pwd: cannot read current directory\n");
        return 1;
    }
    out(buf); out("\n");
    return 0;
}

static int t_tty(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (wc_isatty(STDIN_FILENO)) {
        out("/dev/console\n");
        return 0;
    }
    out("not a tty\n");
    return 1;
}

static int t_nproc(int argc, char **argv)
{
    (void)argc; (void)argv;
    long fd = wc_open("/proc/cpuinfo");
    if (fd < 0) { out("1\n"); return 0; }
    char buf[512];
    int n = 0;
    for (;;) {
        long r = wc_read(fd, buf, sizeof buf);
        if (r <= 0) break;
        for (long i = 0; i < r; i++) {
            if ((i == 0 || buf[i - 1] == '\n') &&
                i + 9 <= r && buf[i] == 'p' && buf[i+1] == 'r' &&
                buf[i+2] == 'o' && buf[i+3] == 'c' && buf[i+4] == 'e' &&
                buf[i+5] == 's' && buf[i+6] == 's' && buf[i+7] == 'o' &&
                buf[i+8] == 'r')
                n++;
        }
    }
    wc_close(fd);
    if (n < 1) n = 1;
    put_long(n); out("\n");
    return 0;
}

static int t_hostname(int argc, char **argv)
{
    const char *path = "/proc/sys/kernel/hostname";
    if (argc >= 2) {
        long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_TRUNC);
        if (fd < 0) { err("hostname: cannot write hostname\n"); return 1; }
        long r = wc_write(fd, argv[1], wc_strlen(argv[1]));
        wc_close(fd);
        if (r < 0) { err("hostname: write failed\n"); return 1; }
        return 0;
    }
    char buf[128];
    long n = read_all_path(path, buf, (int)sizeof buf - 1);
    if (n < 0) { err("hostname: cannot read hostname\n"); return 1; }
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    out(buf); out("\n");
    return 0;
}

static int lookup_gid(const char *spec, long *gid)
{
    long v = 0; int any = 0;
    const char *p = spec;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
    if (any && *p == '\0') { *gid = v; return 0; }
    char buf[2048];
    long n = read_all_path("/etc/group", buf, (int)sizeof buf - 1);
    if (n < 0) return -1;
    buf[n] = '\0';
    long pos = 0;
    while (pos < n) {
        long end = pos;
        while (end < n && buf[end] != '\n') end++;
        /* name:x:gid:members */
        const char *line = buf + pos;
        long l = end - pos;
        long c1 = 0; while (c1 < l && line[c1] != ':') c1++;
        long c2 = c1 + 1; while (c2 < l && line[c2] != ':') c2++;
        if (c1 == (long)wc_strlen(spec)) {
            int eq = 1;
            for (long k = 0; k < c1; k++) if (line[k] != spec[k]) eq = 0;
            if (eq && c2 < l) {
                long p2 = c2 + 1; long g = 0; int a = 0;
                while (p2 < l && line[p2] >= '0' && line[p2] <= '9') {
                    g = g * 10 + (line[p2] - '0'); p2++; a = 1;
                }
                if (a) { *gid = g; return 0; }
            }
        }
        pos = end < n ? end + 1 : n;
    }
    return -1;
}

static int t_chgrp(int argc, char **argv)
{
    if (argc < 3) { err("usage: chgrp GROUP FILE...\n"); return 2; }
    long gid = 0;
    if (lookup_gid(argv[1], &gid) != 0) {
        err("chgrp: unknown group\n"); return 1;
    }
    int rc = 0;
    for (int i = 2; i < argc; i++) {
        if (wc_chown(argv[i], -1, gid) != 0) {
            err("chgrp: cannot change group of ");
            err(argv[i]); err("\n");
            rc = 1;
        }
    }
    return rc;
}

static int parse_trunc_size(const char *s, unsigned long *out)
{
    int neg = 0;
    if (*s == '+') s++;
    else if (*s == '-') { neg = 1; s++; }
    unsigned long v = 0; int any = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned long)(*s - '0'); s++; any = 1; }
    if (!any) return -1;
    if (*s == 'k' || *s == 'K') { v *= 1024UL; s++; }
    else if (*s == 'm' || *s == 'M') { v *= 1024UL * 1024UL; s++; }
    else if (*s == 'g' || *s == 'G') { v *= 1024UL * 1024UL * 1024UL; s++; }
    if (*s != '\0') return -1;
    (void)neg;
    *out = v;
    return 0;
}

static int t_truncate(int argc, char **argv)
{
    if (argc < 4 || !wc_streq(argv[1], "-s")) {
        err("usage: truncate -s SIZE FILE...\n");
        return 2;
    }
    unsigned long len = 0;
    if (parse_trunc_size(argv[2], &len) != 0) {
        err("truncate: invalid size\n");
        return 2;
    }
    int rc = 0;
    for (int i = 3; i < argc; i++) {
        long r = wc_truncate(argv[i], len);
        if (r < 0) {
            long fd = wc_open_flags(argv[i], WC_O_WRONLY | WC_O_CREAT);
            if (fd >= 0) {
                wc_close(fd);
                r = wc_truncate(argv[i], len);
            }
        }
        if (r < 0) { err("truncate: cannot resize "); err(argv[i]); err("\n"); rc = 1; }
    }
    return rc;
}

static int t_sync(int argc, char **argv)
{
    (void)argc; (void)argv;
    (void)wc_disk_sync();
    return 0;
}

static int t_pidof(int argc, char **argv)
{
    if (argc < 2) { err("usage: pidof NAME...\n"); return 2; }
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    int found = 0;
    for (long i = 0; i < n; i++) {
        for (int a = 1; a < argc; a++) {
            if (wc_streq(list[i].name, argv[a])) {
                if (found) out_ch(' ');
                put_long(list[i].pid);
                found = 1;
                break;
            }
        }
    }
    if (found) out_ch('\n');
    return found ? 0 : 1;
}

static int t_killall(int argc, char **argv)
{
    int sig = SIGTERM;
    int ai = 1;
    if (ai < argc && argv[ai][0] == '-') {
        const char *sp = argv[ai] + 1;
        if (wc_streq(sp, "9") || wc_streq(sp, "KILL")) sig = SIGKILL;
        else if (wc_streq(sp, "15") || wc_streq(sp, "TERM")) sig = SIGTERM;
        else if (wc_streq(sp, "1") || wc_streq(sp, "HUP")) sig = SIGHUP;
        else if (wc_streq(sp, "2") || wc_streq(sp, "INT")) sig = SIGINT;
        else { err("killall: unknown signal\n"); return 2; }
        ai++;
    }
    if (ai >= argc) { err("usage: killall [-SIG] NAME...\n"); return 2; }
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    long self = wc_getpid();
    int killed = 0;
    for (long i = 0; i < n; i++) {
        if (list[i].pid <= 1 || list[i].pid == self) continue;
        for (int a = ai; a < argc; a++) {
            if (wc_streq(list[i].name, argv[a])) {
                if (wc_kill(list[i].pid, sig) == 0) killed++;
                break;
            }
        }
    }
    return killed ? 0 : 1;
}

/* SHA-512 for /bin/sha512sum (FIPS 180-4, public domain algorithm). */
static const uint64_t sha512_k[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};
static uint64_t sha512_h[8];
static unsigned char sha512_blk[128];
static unsigned sha512_blen;
static uint64_t sha512_total;
static uint64_t ror64(uint64_t x, unsigned n) { return (x >> n) | (x << (64 - n)); }
static void sha512_transform(const unsigned char *p)
{
    uint64_t w[80];
    for (int i = 0; i < 16; i++) {
        uint64_t v = 0;
        for (int j = 0; j < 8; j++) v = (v << 8) | p[i * 8 + j];
        w[i] = v;
    }
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ror64(w[i-15], 1) ^ ror64(w[i-15], 8) ^ (w[i-15] >> 7);
        uint64_t s1 = ror64(w[i-2], 19) ^ ror64(w[i-2], 61) ^ (w[i-2] >> 6);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint64_t a = sha512_h[0], b = sha512_h[1], c = sha512_h[2], d = sha512_h[3];
    uint64_t e = sha512_h[4], f = sha512_h[5], g = sha512_h[6], h = sha512_h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = ror64(e, 14) ^ ror64(e, 18) ^ ror64(e, 41);
        uint64_t ch = (e & f) ^ (~e & g);
        uint64_t t1 = h + S1 + ch + sha512_k[i] + w[i];
        uint64_t S0 = ror64(a, 28) ^ ror64(a, 34) ^ ror64(a, 39);
        uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint64_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    sha512_h[0] += a; sha512_h[1] += b; sha512_h[2] += c; sha512_h[3] += d;
    sha512_h[4] += e; sha512_h[5] += f; sha512_h[6] += g; sha512_h[7] += h;
}
static void sha512_update(const unsigned char *p, unsigned long n)
{
    sha512_total += n;
    while (n--) {
        sha512_blk[sha512_blen++] = *p++;
        if (sha512_blen == 128) { sha512_transform(sha512_blk); sha512_blen = 0; }
    }
}
static void sha512_final(unsigned char out[64])
{
    uint64_t bits_lo = sha512_total * 8ULL;
    uint64_t bits_hi = sha512_total >> 61;
    unsigned char pad[256];
    for (int i = 0; i < 256; i++) pad[i] = 0;
    pad[0] = 0x80;
    unsigned need = sha512_blen < 112 ? 112 - sha512_blen : 240 - sha512_blen;
    sha512_update(pad, need);
    unsigned char len[16];
    for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits_hi >> (56 - 8 * i));
    for (int i = 0; i < 8; i++) len[8 + i] = (unsigned char)(bits_lo >> (56 - 8 * i));
    sha512_update(len, 16);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++)
            out[i * 8 + j] = (unsigned char)(sha512_h[i] >> (56 - 8 * j));
}
static int sha512_file(const char *path)
{
    long fd = open_in(path);
    if (fd < 0) { err("sha512sum: cannot open input\n"); return 1; }
    static const uint64_t init[8] = {
        0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,
        0xa54ff53a5f1d36f1ULL,0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,
        0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL
    };
    for (int i = 0; i < 8; i++) sha512_h[i] = init[i];
    sha512_blen = 0; sha512_total = 0;
    unsigned char buf[256];
    long r;
    while ((r = wc_read(fd, buf, sizeof buf)) > 0)
        sha512_update(buf, (unsigned long)r);
    close_in(fd);
    unsigned char dig[64];
    sha512_final(dig);
    char line[200]; int k = 0;
    for (int i = 0; i < 64; i++) {
        line[k++] = hexdig[dig[i] >> 4];
        line[k++] = hexdig[dig[i] & 15];
    }
    line[k++] = ' '; line[k++] = ' ';
    for (int i = 0; path[i] && k < 196; i++) line[k++] = path[i];
    line[k++] = '\n';
    wc_write(STDOUT_FILENO, line, (unsigned long)k);
    return 0;
}
static int t_sha512(int argc, char **argv)
{
    if (argc < 2) return sha512_file("-");
    int rc = 0;
    for (int i = 1; i < argc; i++)
        if (sha512_file(argv[i]) != 0) rc = 1;
    return rc;
}

void _start(int argc, char **argv)
{
    const char *name = (argc > 0 && argv[0] != NULL) ? ut_base(argv[0]) : "";
    int rc = 127;
    if (wc_streq(name, "true")) rc = 0;
    else if (wc_streq(name, "false")) rc = 1;
    else if (wc_streq(name, "yes")) rc = t_yes(argc, argv);
    else if (wc_streq(name, "basename")) rc = t_basename(argc, argv);
    else if (wc_streq(name, "dirname")) rc = t_dirname(argc, argv);
    else if (wc_streq(name, "realpath")) rc = t_realpath(argc, argv);
    else if (wc_streq(name, "mktemp")) rc = t_mktemp(argc, argv);
    else if (wc_streq(name, "seq")) rc = t_seq(argc, argv);
    else if (wc_streq(name, "printf")) rc = t_printf(argc, argv);
    else if (wc_streq(name, "test") || wc_streq(name, "[")) {
        if (wc_streq(name, "[")) {
            if (argc < 2 || !wc_streq(argv[argc - 1], "]")) {
                err("[: missing ]\n");
                wc_exit(2);
            }
            argc--;
        }
        rc = t_test(argc, argv);
    }
    else if (wc_streq(name, "uniq")) rc = t_uniq(argc, argv);
    else if (wc_streq(name, "cut")) rc = t_cut(argc, argv);
    else if (wc_streq(name, "tr")) rc = t_tr(argc, argv);
    else if (wc_streq(name, "paste")) rc = t_paste(argc, argv);
    else if (wc_streq(name, "comm")) rc = t_comm(argc, argv);
    else if (wc_streq(name, "join")) rc = t_join(argc, argv);
    else if (wc_streq(name, "split")) rc = t_split(argc, argv);
    else if (wc_streq(name, "csplit")) rc = t_csplit(argc, argv);
    else if (wc_streq(name, "dd")) rc = t_dd(argc, argv);
    else if (wc_streq(name, "od")) rc = t_od(argc, argv);
    else if (wc_streq(name, "diff")) rc = t_diff(argc, argv);
    else if (wc_streq(name, "timeout")) rc = t_timeout(argc, argv);
    else if (wc_streq(name, "xargs")) rc = t_xargs(argc, argv);
    else if (wc_streq(name, "file")) rc = t_file(argc, argv);
    else if (wc_streq(name, "md5sum")) rc = t_hash(argc, argv, 0);
    else if (wc_streq(name, "sha256sum")) rc = t_hash(argc, argv, 1);
    else if (wc_streq(name, "sha1sum")) rc = t_sha1(argc, argv);
    else if (wc_streq(name, "cal")) rc = t_cal(argc, argv);
    else if (wc_streq(name, "nohup")) rc = t_nohup(argc, argv);
    else if (wc_streq(name, "nice")) rc = t_nice(argc, argv);
    else if (wc_streq(name, "mkfifo")) rc = t_mkfifo(argc, argv);
    else if (wc_streq(name, "pwd")) rc = t_pwd(argc, argv);
    else if (wc_streq(name, "tty")) rc = t_tty(argc, argv);
    else if (wc_streq(name, "nproc")) rc = t_nproc(argc, argv);
    else if (wc_streq(name, "hostname")) rc = t_hostname(argc, argv);
    else if (wc_streq(name, "chgrp")) rc = t_chgrp(argc, argv);
    else if (wc_streq(name, "truncate")) rc = t_truncate(argc, argv);
    else if (wc_streq(name, "sync")) rc = t_sync(argc, argv);
    else if (wc_streq(name, "pidof")) rc = t_pidof(argc, argv);
    else if (wc_streq(name, "killall")) rc = t_killall(argc, argv);
    else if (wc_streq(name, "sha512sum")) rc = t_sha512(argc, argv);
    else err("cu: unknown tool\n");
    wc_exit(rc);
}
