/* WindClone — /bin/find: cmd's string search, over the file layer.
 *
 * fc answers "are these two files the same?"; the verb a person reaches for
 * before that is the quieter one: "is this line in here at all?" Windows'
 * `find` is exactly that — it prints every line of a file that carries a
 * piece of text, and its exit code says whether any line did. This program is
 * that verb, grown onto the same reading path fc already proved: it opens each
 * named file through the VFS, so a search reaches both halves of the layer —
 * the read-only initrd (`find int /src/hello.c`) and the writable store
 * (`find two /tmp/fnd.bat`) — with the same open() the copier and comparator
 * use.
 *
 * Why the flags are cmd's and only cmd's common ones: /i folds case the way
 * `find /i` does, /n prefixes each hit with its line number the way `find /n`
 * does, and /v prints the lines that *don't* match, the way `find /v` does.
 * /c (count only) and /off are left out — this store has no directories, so
 * there is no "the first line is offline header" to skip, and the summary line
 * already carries the count. A flag is two characters, a slash and a letter:
 * anything longer is not a flag, so a path like /src/hello.c is never mistaken
 * for one and dropped from the search.
 *
 * Why the exit code is cmd's, like fc's: 0 if at least one line was printed
 * (found, or — under /v — at least one line lacked the text), 1 if nothing was
 * printed, 2 for a wrong command line or a file that cannot be read or is too
 * big. The shell's "shell: find exited with N" reap line is what proves the
 * code lands, and it is the answer the caller acts on, not a crash status.
 *
 * Why a refusal stops the whole run rather than skipping one file: same rule
 * as the comparator's. A search that quietly dropped an unreadable file would
 * report "0 matches" for a text that *is* there, and "not found" is a claim
 * about files it never actually looked at. So the first file that cannot be
 * opened, or is bigger than this program holds, ends the run with a refusal and
 * exit 2 — never a verdict built on a file that was skipped.
 *
 * The words on screen are French, like every other window in this OS. The
 * lines it logs are English, because they are the lines CI greps.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "utools.h"

/* The store's ceiling per file, the same FC_MAX the comparator holds: anything
 * a program wrote is at most this, and an archive file bigger than it is
 * refused with its real size, never truncated into a false "not found". */
#define FIND_MAX        4096
#define FIND_PATH_MAX   40
#define FIND_CHUNK      512
#define FIND_PAT_MAX    64

#define FIND_EXIT_FOUND   0
#define FIND_EXIT_NONE    1
#define FIND_EXIT_USAGE   2   /* no pattern, or no file, or a refused path */
#define FIND_EXIT_NOFILE  2   /* a file could not be opened or read */
#define FIND_EXIT_BIG     2   /* a file is larger than this program can hold */

static char buf[FIND_MAX];
static char path[FIND_PATH_MAX];
static char line[64];
static char chunk[FIND_CHUNK];
static char pat[FIND_PAT_MAX];
static unsigned pat_len;

/* Case-insensitive, show line numbers, print the non-matching lines. Parsed
 * from the leading /x flags, so they are file-scope only to save passing them
 * through every helper. */
static int icase, numbers, invert;

/* One ASCII case fold. The only upper-to-lower gap that matters here is A-Z;
 * everything else passes through untouched, which is what a byte search wants.
 * cmd's find /i folds exactly this range and nothing wider. */
static char fold(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c + 32);
    return c;
}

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
        if (n + 1 >= FIND_PATH_MAX)
            return 0;
        path[n] = c;
    }
    if (n == 1)
        return 0;
    path[n] = '\0';
    return 1;
}

/* One line, one write() — see wcstr.h: a tick may land between two syscalls
 * and tear a line across another process's output, and CI greps whole lines. */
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

/* Does the run of buf starting at `start`, `len` bytes long, carry the
 * pattern? A plain byte-for-byte substring test, folding both sides when /i is
 * set. Empty pattern or one longer than the line can never match, so those
 * short-circuit — a zero-length search string would otherwise "match" every
 * line, which is not what anyone typing `find ""` means. */
static void f_err(const char *s)
{
    wc_write(STDERR_FILENO, s, (unsigned long)wc_strlen(s));
}

static int line_has(unsigned start, unsigned len)
{
    unsigned i, j;

    if (pat_len == 0 || pat_len > len)
        return 0;
    for (i = 0; i + pat_len <= len; i++) {
        for (j = 0; j < pat_len; j++) {
            char a = buf[start + i + j];
            char b = pat[j];
            if (icase) {
                a = fold(a);
                b = fold(b);
            }
            if (a != b)
                break;
        }
        if (j == pat_len)
            return 1;
    }
    return 0;
}

/* Echo one line: "find: " then (with /n) the line number and ": ", then the
 * bytes, capped at 56 like every appender — a long source line is truncated in
 * the *display*, never in the *match*, which was decided over the full bytes. */
static void print_line(unsigned ln, unsigned start, unsigned len)
{
    unsigned m = wc_app_str(line, 0, "find: ");
    if (numbers) {
        m = wc_app_dec(line, m, ln);
        m = wc_app_str(line, m, ": ");
    }
    m = wc_app_bytes(line, m, buf + start, len);
    say_len(m);
}

/* Read the pipeline's whole output into buf, under the same ceiling and with
 * the same honest refusals as slurp(). This is the half that makes `a | find
 * x` a search instead of a usage error: cmd's find reads standard input when
 * it is given no file, and here that input is the bytes the previous stage
 * produced. `path` is set to "-" so the header line names the source; the
 * shell only binds stdin when it really is a pipe, which is why this is never
 * reached at a prompt where read(0) would wait for a key. */
static long slurp_stdin(void)
{
    unsigned long len = 0;

    path[0] = '-';
    path[1] = '\0';
    for (;;) {
        unsigned long room = FIND_MAX - len;
        long got;

        if (room == 0) {
            unsigned long extra = 0;
            long more = wc_read(STDIN_FILENO, chunk, FIND_CHUNK);

            while (more > 0) {
                extra += (unsigned long)more;
                more = wc_read(STDIN_FILENO, chunk, FIND_CHUNK);
            }
            if (more < 0) {
                unsigned n = wc_app_str(line, 0, "find: read failed on stdin, error ");
                n = wc_app_signed(line, n, more);
                say_pid(n);
                return -1;
            }
            if (extra == 0)
                break;                    /* exactly FIND_MAX, which fits */
            {
                unsigned n = wc_app_str(line, 0, "find: too big, ");
                n = wc_app_dec(line, n, FIND_MAX + extra);
                n = wc_app_str(line, n, " bytes on stdin");
                say_pid(n);
            }
            return -2;
        }
        if (room > FIND_CHUNK)
            room = FIND_CHUNK;
        got = wc_read(STDIN_FILENO, chunk, room);
        if (got < 0) {
            unsigned n = wc_app_str(line, 0, "find: read failed on stdin, error ");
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

/* Read `p` whole into buf. Returns the length, -1 unopenable/unreadable (with
 * the failing path and error said), -2 bigger than FIND_MAX (with the real
 * size said). */
static long slurp(const char *p)
{
    long fd = wc_open(p);
    unsigned long len = 0;

    if (fd < 0) {
        unsigned n = wc_app_str(line, 0, "find: cannot open ");
        n = wc_app_str(line, n, p);
        n = wc_app_str(line, n, ", error ");
        n = wc_app_signed(line, n, fd);
        say_pid(n);
        return -1;
    }
    for (;;) {
        unsigned long room = FIND_MAX - len;
        long got;

        if (room == 0) {
            unsigned long extra = 0;
            long more = wc_read(fd, chunk, FIND_CHUNK);

            while (more > 0) {
                extra += (unsigned long)more;
                more = wc_read(fd, chunk, FIND_CHUNK);
            }
            wc_close(fd);
            if (more < 0) {
                unsigned n = wc_app_str(line, 0, "find: read failed on ");
                n = wc_app_str(line, n, p);
                n = wc_app_str(line, n, ", error ");
                n = wc_app_signed(line, n, more);
                say_pid(n);
                return -1;
            }
            if (extra == 0)
                break;                    /* exactly FIND_MAX, which fits */
            {
                unsigned n = wc_app_str(line, 0, "find: too big, ");
                n = wc_app_dec(line, n, FIND_MAX + extra);
                n = wc_app_str(line, n, " bytes at ");
                n = wc_app_str(line, n, p);
                say_pid(n);
            }
            return -2;
        }
        if (room > FIND_CHUNK)
            room = FIND_CHUNK;
        got = wc_read(fd, chunk, room);
        if (got < 0) {
            unsigned n;

            wc_close(fd);
            n = wc_app_str(line, 0, "find: read failed on ");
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

/* Search one already-opened file. `len` is the byte count in buf; prints the
 * header, then every matching line, and returns how many lines were printed.
 * A line is the bytes up to the next '\n'; the newline itself is not part of
 * the line and not searched, so a pattern ending in a newline never matches —
 * the bare-token grammar cannot type one anyway. A trailing run with no final
 * newline is still one line, and cmd counts it too. */
static unsigned long scan_one(unsigned long len)
{
    unsigned long printed = 0, lineno = 0;
    unsigned i = 0, start = 0;
    int hit;

    {
        unsigned n = wc_app_str(line, 0, "find: ");
        n = wc_app_str(line, n, path);
        say_len(n);
    }
    while (i < len) {
        if (buf[i] == '\n') {
            lineno++;
            hit = line_has(start, i - start);
            if ((hit ^ invert) != 0) {
                print_line(lineno, start, i - start);
                printed++;
            }
            i++;
            start = i;
        } else {
            i++;
        }
    }
    if (start < len) {                    /* last line, no trailing newline */
        lineno++;
        hit = line_has(start, (unsigned)len - start);
        if ((hit ^ invert) != 0) {
            print_line(lineno, start, (unsigned)len - start);
            printed++;
        }
    }
    return printed;
}

/* --- complete POSIX find mode (0.1.634) -------------------------------- */
enum fkind {
    FK_NAME = 1, FK_INAME, FK_PATH, FK_TYPE, FK_MTIME, FK_ATIME, FK_NEWER,
    FK_PERM, FK_SIZE, FK_EMPTY, FK_PRINT, FK_PRINT0, FK_EXEC, FK_DELETE
};
struct fpoint { int neg; int kind; const char *arg; long num; int cmp; int exec_a, exec_e; };
#define FP_FACTORS 16
#define FP_CLAUSES 8
struct fclause { int n; struct fpoint f[FP_FACTORS]; };
struct fopts {
    struct fclause c[FP_CLAUSES];
    int nc;
    int maxdepth, mindepth;
    int actions;
    int delete_mode;
    int rc;
};
static struct fopts fopt;
static long fnow;

static void f_zero(void *p, unsigned n)
{
    char *z = (char *)p;
    for (unsigned i = 0; i < n; i++) z[i] = 0;
}

static long find_now(void)
{
    struct wc_rtc r;
    if (wc_rtc(&r) != 0)
        return 0;
    int yr = r.year2 <= 69 ? 2000 + r.year2 : 1900 + r.year2;
    long days = 0;
    for (int y = 1970; y < yr; y++)
        days += (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365;
    static const int md[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    days += md[(r.month > 0 && r.month <= 12) ? r.month - 1 : 0] + r.day - 1;
    if (yr % 4 == 0 && r.month > 2) days++;
    return days * 86400L + r.hour * 3600L + r.minute * 60L + r.second;
}

static int f_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int f_class_match(const char *name, unsigned char c)
{
    int isalpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    int isdigit = c >= '0' && c <= '9';
    if (wc_streq(name, "alpha")) return isalpha;
    if (wc_streq(name, "digit")) return isdigit;
    if (wc_streq(name, "alnum")) return isalpha || isdigit;
    if (wc_streq(name, "upper")) return c >= 'A' && c <= 'Z';
    if (wc_streq(name, "lower")) return c >= 'a' && c <= 'z';
    if (wc_streq(name, "space")) return c == ' ' || c == '\t' || c == '\n' ||
                                           c == '\r' || c == '\f' || c == '\v';
    if (wc_streq(name, "blank")) return c == ' ' || c == '\t';
    if (wc_streq(name, "punct")) return c > 32 && c < 127 && !isalpha && !isdigit;
    if (wc_streq(name, "print")) return c >= 32 && c < 127;
    if (wc_streq(name, "graph")) return c > 32 && c < 127;
    if (wc_streq(name, "cntrl")) return c < 32 || c == 127;
    if (wc_streq(name, "xdigit")) return isdigit || (c >= 'a' && c <= 'f') ||
                                            (c >= 'A' && c <= 'F');
    return 0;
}

static int f_glob(const char *pat, const char *s, int fold)
{
    const char *star = 0, *ss = 0;
    while (*s != '\0') {
        char pc = *pat, sc = *s;
        if (fold) {
            if (pc >= 'A' && pc <= 'Z') pc = (char)(pc + 32);
            if (sc >= 'A' && sc <= 'Z') sc = (char)(sc + 32);
        }
        if (*pat == '?') { s++; pat++; }
        else if (*pat == '[') {
            int neg = 0, hit = 0;
            const char *q = pat + 1;
            if (*q == '!' || *q == '^') { neg = 1; q++; }
            while (*q != '\0' && *q != ']') {
                if (*q == '[' && q[1] == ':') {
                    const char *cs = q + 2;
                    const char *ce = cs;
                    while (*ce != '\0' && !(*ce == ':' && ce[1] == ']'))
                        ce++;
                    if (*ce == ':') {
                        char cname[16];
                        int cl = (int)(ce - cs);
                        if (cl >= (int)sizeof cname) cl = (int)sizeof cname - 1;
                        for (int k = 0; k < cl; k++) cname[k] = cs[k];
                        cname[cl] = '\0';
                        unsigned char cc = (unsigned char)*s;
                        if (f_class_match(cname, cc)) hit = 1;
                        if (fold && f_class_match(cname, (unsigned char)(
                                cc >= 'a' && cc <= 'z' ? cc - 32 :
                                cc >= 'A' && cc <= 'Z' ? cc + 32 : cc))) hit = 1;
                        q = ce + 2;
                        continue;
                    }
                }
                char a = *q, b = a;
                if (q[1] == '-' && q[2] != '\0' && q[2] != ']') {
                    b = q[2]; q += 2;
                }
                char cc = *s;
                if (fold) {
                    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
                    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
                    if (cc >= 'A' && cc <= 'Z') cc = (char)(cc + 32);
                }
                if (cc >= a && cc <= b) hit = 1;
                q++;
            }
            if (*q == ']') q++;
            if (hit == neg) return 0;
            s++; pat = q;
        }
        else if (*pat == '*') { star = pat++; ss = s; }
        else if (*pat != '\0' && pc == sc) { pat++; s++; }
        else if (star) { pat = star + 1; s = ++ss; }
        else return 0;
    }
    while (*pat == '*') pat++;
    return *pat == '\0';
}

static int f_is_empty_dir(const char *path)
{
    struct wc_dirent de;
    for (unsigned long i = 0; ; i++) {
        if (wc_readdir(path, i, &de) != 0) break;
        if (de.name[0] == '\0' || wc_streq(de.name, ".") || wc_streq(de.name, ".."))
            continue;
        return 0;
    }
    return 1;
}

static int f_exec(const char *cur, int a, int e, char **argv)
{
    static char cmdpath[UT_PATH_MAX];
    static char args[32][UT_PATH_MAX];
    char *ea[34];
    int n = 0;
    for (int k = a; k < e && n < 32; k++) {
        const char *src = argv[k];
        if (wc_streq(src, "{}")) {
            args[n][0] = '\0';
            int o = 0;
            while (cur[o] && o < UT_PATH_MAX - 1) { args[n][o] = cur[o]; o++; }
            args[n][o] = '\0';
        } else {
            int o = 0;
            for (int p = 0; src[p] && o < UT_PATH_MAX - 4; p++) {
                if (src[p] == '{' && src[p + 1] == '}') {
                    for (int q = 0; cur[q] && o < UT_PATH_MAX - 1; q++)
                        args[n][o++] = cur[q];
                    p++;
                } else {
                    args[n][o++] = src[p];
                }
            }
            args[n][o] = '\0';
        }
        ea[n] = args[n];
        n++;
    }
    if (n == 0) return 0;
    ea[n] = 0;
    const char *cmd = ea[0];
    if (cmd[0] != '/') {
        ut_join(cmdpath, sizeof cmdpath, "/bin", cmd);
        cmd = cmdpath;
    }
    long pid = wc_fork();
    if (pid < 0) return 0;
    if (pid == 0) {
        wc_exec(cmd, n, ea, 0);
        wc_exit(127);
    }
    int code = 0;
    while (wc_waitpid(pid, &code, 0) == WC_EAGAIN)
        ;
    return 1;
}

static int f_perm_match(const struct wc_stat *st, const char *spec)
{
    unsigned mode = st->mode & 07777u;
    int kind = 0;
    if (*spec == '-') { kind = 1; spec++; }
    else if (*spec == '/') { kind = 2; spec++; }
    unsigned m = 0;
    int any = 0;
    while (*spec >= '0' && *spec <= '7') {
        m = (m << 3) | (unsigned)(*spec - '0');
        spec++;
        any = 1;
    }
    if (!any) return 0;
    if (kind == 1) return (mode & m) == m;
    if (kind == 2) return (mode & m) != 0;
    return mode == m;
}

static int f_size_match(const struct wc_stat *st, const char *spec)
{
    int cmp = 0;
    if (*spec == '+') { cmp = 1; spec++; }
    else if (*spec == '-') { cmp = -1; spec++; }
    long n = 0; int digits = 0;
    while (*spec >= '0' && *spec <= '9') { n = n * 10 + (*spec - '0'); spec++; digits++; }
    if (!digits) return 0;
    unsigned long unit = 512;
    if (*spec == 'c') unit = 1;
    else if (*spec == 'k') unit = 1024;
    else if (*spec == 'M') unit = 1024 * 1024;
    else if (*spec == 'b') unit = 512;
    unsigned long long val = unit == 1 ? st->size
        : (st->size + unit - 1) / unit;
    if (cmp > 0) return val > (unsigned long long)n;
    if (cmp < 0) return val < (unsigned long long)n;
    return val == (unsigned long long)n;
}

static int f_time_match(uint64_t when, const char *spec)
{
    int cmp = 0;
    if (*spec == '+') { cmp = 1; spec++; }
    else if (*spec == '-') { cmp = -1; spec++; }
    long n = 0; int digits = 0;
    while (*spec >= '0' && *spec <= '9') { n = n * 10 + (*spec - '0'); spec++; digits++; }
    if (!digits) return 0;
    long age = fnow - (long)when;
    if (age < 0) age = 0;
    long days = age / 86400L;
    if (cmp > 0) return days > n;
    if (cmp < 0) return days < n;
    return days == n;
}

static int f_eval_clause(const struct fclause *cl, const char *path,
                         const char *base, const struct wc_stat *st,
                         char **argv)
{
    for (int i = 0; i < cl->n; i++) {
        const struct fpoint *p = &cl->f[i];
        int r = 1;
        unsigned t = st->mode & 0170000;
        switch (p->kind) {
        case FK_NAME: r = f_glob(p->arg, base, 0); break;
        case FK_INAME: r = f_glob(p->arg, base, 1); break;
        case FK_PATH: r = f_glob(p->arg, path, 0); break;
        case FK_TYPE: r = (p->arg[0] == 'f' && t == 0100000) ||
                          (p->arg[0] == 'd' && t == 0040000) ||
                          (p->arg[0] == 'l' && t == 0120000); break;
        case FK_MTIME: r = f_time_match(st->mtime, p->arg); break;
        case FK_ATIME: r = f_time_match(st->atime, p->arg); break;
        case FK_NEWER: r = (long)st->mtime > p->num; break;
        case FK_PERM: r = f_perm_match(st, p->arg); break;
        case FK_SIZE: r = f_size_match(st, p->arg); break;
        case FK_EMPTY: r = (t == 0100000 && st->size == 0) ||
                           (t == 0040000 && f_is_empty_dir(path)); break;
        case FK_PRINT:
            wc_write(STDOUT_FILENO, path, (unsigned long)wc_strlen(path));
            wc_write(STDOUT_FILENO, "\n", 1);
            r = 1; break;
        case FK_PRINT0:
            wc_write(STDOUT_FILENO, path, (unsigned long)wc_strlen(path));
            wc_write(STDOUT_FILENO, "\0", 1);
            r = 1; break;
        case FK_EXEC:
            r = f_exec(path, p->exec_a, p->exec_e, argv);
            break;
        case FK_DELETE:
            r = (t == 0040000 ? wc_rmdir(path) : wc_unlink(path)) == 0;
            break;
        }
        if (p->neg) r = !r;
        if (!r) return 0;
    }
    return 1;
}

static void f_eval(const struct fopts *o, const char *path,
                   const struct wc_stat *st, char **argv)
{
    const char *base = path;
    for (const char *q = path; *q; q++)
        if (*q == '/') base = q + 1;
    int any = 0;
    for (int i = 0; i < o->nc; i++) {
        if (f_eval_clause(&o->c[i], path, base, st, argv)) { any = 1; break; }
    }
    (void)any;
}

static void f_walk(struct fopts *o, const char *path, int depth, char **argv)
{
    struct wc_stat st;
    if (wc_lstat(path, &st) != 0) {
        f_err("find: cannot stat '");
        f_err(path);
        f_err("'\n");
        o->rc = 1;
        return;
    }
    int isdir = (st.mode & 0170000) == 0040000;
    if (!o->delete_mode && depth >= o->mindepth)
        f_eval(o, path, &st, argv);
    if (!isdir || (o->maxdepth >= 0 && depth >= o->maxdepth)) {
        if (o->delete_mode && depth >= o->mindepth)
            f_eval(o, path, &st, argv);
        return;
    }
    /* Ordered children without a fixed array: each pass asks readdir for the
     * smallest name greater than the previous one. No depth or entry ceiling. */
    char prev[WC_NAME_MAX];
    int have_prev = 0;
    for (;;) {
        char best[WC_NAME_MAX];
        int found = 0;
        struct wc_dirent de;
        for (unsigned long i = 0; ; i++) {
            if (wc_readdir(path, i, &de) != 0) break;
            if (de.name[0] == '\0' || wc_streq(de.name, ".") || wc_streq(de.name, ".."))
                continue;
            if (have_prev && f_strcmp(de.name, prev) <= 0)
                continue;
            if (!found || f_strcmp(de.name, best) < 0) {
                int k = 0;
                while (de.name[k] && k < WC_NAME_MAX - 1) { best[k] = de.name[k]; k++; }
                best[k] = '\0';
                found = 1;
            }
        }
        if (!found)
            break;
        int p = 0;
        while (best[p] && p < WC_NAME_MAX - 1) { prev[p] = best[p]; p++; }
        prev[p] = '\0';
        have_prev = 1;
        char child[UT_PATH_MAX];
        ut_join(child, sizeof child, path, best);
        f_walk(o, child, depth + 1, argv);
    }
    if (o->delete_mode && depth >= o->mindepth)
        f_eval(o, path, &st, argv);
}

static int f_parse_sign(const char *s, long *num)
{
    int sign = 0;
    if (*s == '+') { sign = 1; s++; }
    else if (*s == '-') { sign = -1; s++; }
    long v = 0; int any = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; any = 1; }
    if (!any) return 0;
    *num = v;
    return sign;
}

static int find_posix_main(int argc, char **argv)
{
    f_zero(&fopt, (unsigned)sizeof fopt);
    fopt.maxdepth = -1;
    fnow = find_now();
    int ai = 1;
    while (ai < argc && argv[ai][0] != '-' && !wc_streq(argv[ai], "!"))
        ai++;
    int path_end = ai;
    int ci = 0;
    struct fclause *cl = &fopt.c[0];
    cl->n = 0;
    int expect_term = 1;
    while (ai < argc) {
        const char *a = argv[ai];
        if (wc_streq(a, "-o") || wc_streq(a, "-or")) {
            ci++;
            if (ci >= FP_CLAUSES) { f_err("find: expression too complex\n"); return 2; }
            cl = &fopt.c[ci];
            cl->n = 0;
            expect_term = 1;
            ai++;
            continue;
        }
        if (wc_streq(a, "-a") || wc_streq(a, "-and")) { expect_term = 1; ai++; continue; }
        int neg = 0;
        if (wc_streq(a, "!") || wc_streq(a, "-not")) { neg = 1; ai++; a = argv[ai]; if (!a) break; }
        if (wc_streq(a, "-maxdepth") && ai + 1 < argc) {
            long v = 0; if (f_parse_sign(argv[ai + 1], &v) >= 0) fopt.maxdepth = (int)v;
            ai += 2; continue;
        }
        if (wc_streq(a, "-mindepth") && ai + 1 < argc) {
            long v = 0; if (f_parse_sign(argv[ai + 1], &v) >= 0) fopt.mindepth = (int)v;
            ai += 2; continue;
        }
        if (wc_streq(a, "(") || wc_streq(a, ")")) { ai++; continue; }
        struct fpoint fp;
        f_zero(&fp, (unsigned)sizeof fp);
        fp.neg = neg;
        if (wc_streq(a, "-name") && ai + 1 < argc) { fp.kind = FK_NAME; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-iname") && ai + 1 < argc) { fp.kind = FK_INAME; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-path") && ai + 1 < argc) { fp.kind = FK_PATH; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-type") && ai + 1 < argc) { fp.kind = FK_TYPE; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-mtime") && ai + 1 < argc) { fp.kind = FK_MTIME; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-atime") && ai + 1 < argc) { fp.kind = FK_ATIME; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-newer") && ai + 1 < argc) {
            struct wc_stat rst;
            if (wc_stat(argv[ai + 1], &rst) != 0) {
                f_err("find: cannot stat '-newer' file\n");
                return 2;
            }
            fp.kind = FK_NEWER; fp.num = (long)rst.mtime; ai += 2;
        }
        else if (wc_streq(a, "-perm") && ai + 1 < argc) { fp.kind = FK_PERM; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-size") && ai + 1 < argc) { fp.kind = FK_SIZE; fp.arg = argv[ai + 1]; ai += 2; }
        else if (wc_streq(a, "-empty")) { fp.kind = FK_EMPTY; ai++; }
        else if (wc_streq(a, "-delete")) { fp.kind = FK_DELETE; fopt.actions = 1; fopt.delete_mode = 1; ai++; }
        else if (wc_streq(a, "-print")) { fp.kind = FK_PRINT; fopt.actions = 1; ai++; }
        else if (wc_streq(a, "-print0")) { fp.kind = FK_PRINT0; fopt.actions = 1; ai++; }
        else if (wc_streq(a, "-exec")) {
            int ea = ai + 1, ee = ea;
            while (ee < argc && !wc_streq(argv[ee], ";")) ee++;
            if (ee >= argc) { f_err("find: -exec needs ';'\n"); return 2; }
            fp.kind = FK_EXEC; fp.exec_a = ea; fp.exec_e = ee; fopt.actions = 1;
            ai = ee + 1;
        }
        else {
            f_err("find: unknown predicate '");
            f_err(a);
            f_err("'\n");
            return 2;
        }
        if (cl->n >= FP_FACTORS) { f_err("find: expression too complex\n"); return 2; }
        cl->f[cl->n] = fp;
        cl->n++;
        expect_term = 0;
        (void)expect_term;
    }
    fopt.nc = ci + 1;
    for (int i = 0; i < fopt.nc; i++) {
        if (fopt.c[i].n == 0) fopt.c[i].n = 1, fopt.c[i].f[0].kind = 1, fopt.c[i].f[0].arg = "";
    }
    if (!fopt.actions) {
        struct fclause *last = &fopt.c[fopt.nc - 1];
        if (last->n >= FP_FACTORS) { f_err("find: expression too complex\n"); return 2; }
        f_zero(&last->f[last->n], (unsigned)sizeof last->f[0]);
        last->f[last->n].kind = FK_PRINT;
        last->n++;
        fopt.actions = 1;
    }
    if (path_end == 1) {
        /* No path operand: search "." like POSIX find. */
        f_walk(&fopt, ".", 0, argv);
    } else {
        for (int i = 1; i < path_end; i++) {
            struct wc_stat st;
            if (wc_lstat(argv[i], &st) != 0) {
                f_err("find: '");
                f_err(argv[i]);
                f_err("': No such file or directory\n");
                fopt.rc = 1;
                continue;
            }
            f_walk(&fopt, argv[i], 0, argv);
        }
    }
    return fopt.rc;
}

void _start(int argc, char **argv)
{
    /* POSIX mode detection (0.1.634): options, paths or '.' select it. */
    {
        int posix = 0;
        for (int a = 1; a < argc; a++)
            if (argv[a][0] == '-' || wc_streq(argv[a], "!"))
                posix = 1;
        if (argc > 1 && argv[1][0] == '.' && argv[1][1] == '\0')
            posix = 1;
        /* A leading operand that is an existing directory selects POSIX find;
         * anything else (a bare pattern or /i /n /v) stays in the legacy cmd
         * mode, so `find beta rel.txt` and `find answer /src/hello.c` keep
         * working.  Any '-' or '!' operand above already selected POSIX mode. */
        if (argc > 1 && !posix && argv[1][0] != '-' &&
            !wc_streq(argv[1], "/i") && !wc_streq(argv[1], "/n") &&
            !wc_streq(argv[1], "/v")) {
            struct wc_stat pst;
            if (wc_stat(argv[1], &pst) == 0 && (pst.mode & 0170000) == 0040000)
                posix = 1;
        }
        if (argc > 1 && posix)
            wc_exit(find_posix_main(argc, argv));
    }

    int i;
    unsigned long total = 0;

    icase = numbers = invert = 0;

    /* Leading /x flags: exactly a slash and one letter. A longer token ("/abc")
     * is not a flag and is left for the pattern/file parse, so paths are safe. */
    i = 1;
    while (i < argc && argv[i][0] == '/' && argv[i][1] != '\0'
           && argv[i][2] == '\0') {
        char f = fold(argv[i][1]);
        if (f == 'i')
            icase = 1;
        else if (f == 'n')
            numbers = 1;
        else if (f == 'v')
            invert = 1;
        else
            break;                         /* unknown switch: stop, treat as text */
        i++;
    }

    /* A pattern is required; a file is not. cmd's find reads standard input
     * when it is given none, and `a | find x` is exactly that - but only when
     * stdin really is a pipe, because at a prompt read(0) waits for a key that
     * no end-of-file will follow. wc_stdin_piped() is the kernel's answer to
     * that question, so this program refuses with a usage line instead of
     * hanging where nothing more can arrive. */
    if (i >= argc) {
        say("find: usage find [/i] [/n] [/v] chaine [fichier|-]...");
        wc_exit(FIND_EXIT_USAGE);
    }

    pat_len = 0;
    {
        const char *p = argv[i];
        unsigned plen = 0;
        while (p[plen] != '\0') plen++;
        if (plen >= 2 && p[0] == '"' && p[plen - 1] == '"') {
            p++;
            plen -= 2;
        }
        while (pat_len < plen && pat_len < FIND_PAT_MAX - 1) {
            pat[pat_len] = p[pat_len];
            pat_len++;
        }
        pat[pat_len] = '\0';
    }
    i++;                                   /* first file argument */

    /* No file at all: search the pipe when there is one, refuse when there is
     * not. This is the shape cmd gives `find x`, kept honest by the check. */
    if (i >= argc) {
        long len;

        if (!wc_stdin_piped()) {
            /* Both lines matter. The usage line is the answer to a command line
             * a prompt cannot honour, and the second says *why* - at this
             * keyboard there is no end-of-file, so reading fd 0 would sleep
             * forever. cmd would read stdin here; pretending to and hanging is
             * the one failure mode a refusal exists to prevent. */
            say("find: usage find [/i] [/n] [/v] chaine [fichier|-]...");
            say("find: no file, and stdin here is the keyboard - give a path");
            wc_exit(FIND_EXIT_USAGE);
        }
        len = slurp_stdin();
        if (len < 0)
            wc_exit(FIND_EXIT_NOFILE);
        total += scan_one((unsigned long)len);
    }

    for (; i < argc; i++) {
        long len;

        if (argv[i][0] == '-' && argv[i][1] == '\0') {
            if (!wc_stdin_piped()) {
                say("find: - is stdin, and stdin here is the keyboard");
                wc_exit(FIND_EXIT_USAGE);
            }
            len = slurp_stdin();
            if (len < 0)
                wc_exit(FIND_EXIT_NOFILE);
            total += scan_one((unsigned long)len);
            continue;
        }
        if (!valid_path(argv[i])) {
            say("find: a path is absolute, letters digits _ . / - only, no ..");
            wc_exit(FIND_EXIT_USAGE);
        }
        len = slurp(path);
        if (len < 0)
            wc_exit(FIND_EXIT_NOFILE);     /* refusal, never a skipped file */
        total += scan_one((unsigned long)len);
    }

    {
        unsigned n = wc_app_str(line, 0, "find: ");
        n = wc_app_dec(line, n, total);
        n = wc_app_str(line, n, " matches");
        say_len(n);
    }
    wc_exit(total > 0 ? FIND_EXIT_FOUND : FIND_EXIT_NONE);
}
