/* WindClone — /bin/grep: print lines matching a basic regular expression.
 * Supports -i -n -v -c -w -x -o -q -l -h -e PATTERN -F (fixed), -E accepted,
 * -m N, -A/-B/-C N, --color=auto (ignored cleanly), and BRE operators:
 * ^ $ . * [...] [^...] a-z \+ \? \| plus escapes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"
#include "locale_user.h"

#define GREP_MAX_PAT 16
#define GREP_MAX_INCLUDE 8

struct grep_opts {
    const char *pats[GREP_MAX_PAT];  /* -e/-f patterns, or one operand */
    int npats;
    int icase, number, invert, count, only, quiet, list, nofile, nomatch;
    int word, whole, fixed, ere, perl, recursive;
    int max_count;          /* -m N: 0 = no limit */
    int before, after;      /* -A/-B/-C context lines */
    const char *includes[GREP_MAX_INCLUDE]; /* --include globs for -r/-R */
    const char *excludes[GREP_MAX_INCLUDE]; /* --exclude globs for -r/-R */
    int ninclude;
    int nexclude;
};

#define GREP_CTX_MAX 32

static int grep_parse_num(const char *s, int *out)
{
    if (s == NULL || *s == '\0')
        return -1;
    long v = 0;
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10 + (*s - '0');
        if (v > 1000000)
            v = 1000000;
    }
    *out = (int)v;
    return 0;
}

/* --color[=auto|always|never] and --colour are accepted and ignored: the
 * output never carries escape sequences (auto means plain when not a tty). */
static int grep_is_color_opt(const char *a)
{
    const char *p = NULL;
    if (a[0] == '-' && a[1] == '-' && a[2] == 'c' && a[3] == 'o' &&
        a[4] == 'l' && a[5] == 'o' && a[6] == 'r') {
        p = a + 7;
        if (*p == 'u' && p[1] == 'r')
            p += 2;
        if (*p == '\0')
            return 1;
        if (*p == '=')
            return 1;
    }
    return 0;
}

static void put_num(int v)
{
    char num[24];
    int n = 0;
    if (v == 0)
        num[n++] = '0';
    while (v > 0 && n < (int)sizeof num) {
        num[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n > 0) {
        char c = num[--n];
        wc_write(STDOUT_FILENO, &c, 1);
    }
}

/* Leftmost match across every -e/-f pattern (longest when they start at
 * the same byte).  Fixed patterns are searched literally, so -F with
 * several -e patterns no longer needs a regex alternation. */
static int search_from(const struct grep_opts *o, const char *line, int from,
                       int *ms, int *me)
{
    int best_s = -1, best_e = -1;
    for (int k = 0; k < o->npats; k++) {
        int s = 0, e = 0;
        int hit = o->fixed
            ? ur_fixed_search(line, o->pats[k], o->icase, from, &s, &e)
            : ur_bre_search(line, o->pats[k], o->icase, from, &s, &e);
        if (!hit)
            continue;
        if (best_s < 0 || s < best_s || (s == best_s && e > best_e)) {
            best_s = s;
            best_e = e;
        }
    }
    if (best_s < 0)
        return 0;
    *ms = best_s;
    *me = best_e;
    return 1;
}

/* Word characters for -w: alphanumeric plus underscore; in UTF-8 mode the
 * code point before/after the match is decoded (accented letters are word
 * characters). */
static int grep_is_word_cp(int cp)
{
    return lu_cp_alpha(cp) || lu_cp_digit(cp) || cp == '_';
}

static int grep_word_before(const char *line, int pos)
{
    if (pos <= 0)
        return 0;
    if (!ur_get_utf8())
        return ur_is_word(line[pos - 1]);
    int j = pos - 1;
    while (j > 0 && ((unsigned char)line[j] & 0xC0) == 0x80)
        j--;
    int cp;
    lu_decode(line + j, &cp);
    return grep_is_word_cp(cp);
}

static int grep_word_after(const char *line, int pos)
{
    if (line[pos] == '\0')
        return 0;
    if (!ur_get_utf8())
        return ur_is_word(line[pos]);
    int cp;
    lu_decode(line + pos, &cp);
    return grep_is_word_cp(cp);
}

static int line_matches(const struct grep_opts *o, const char *line)
{
    int ms = 0, me = 0;
    int from = 0;
    int len = (int)wc_strlen(line);
    while (search_from(o, line, from, &ms, &me)) {
        int ok = 1;
        if (o->whole)
            ok = (ms == 0 && me == len);
        else if (o->word) {
            if (grep_word_before(line, ms))
                ok = 0;
            if (grep_word_after(line, me))
                ok = 0;
        }
        if (ok)
            return 1;
        from = (me > ms) ? me : ms + 1;
        if (from > len)
            break;
    }
    return 0;
}

static void put_prefix(const char *label, int many, const struct grep_opts *o,
                       int lineno, int is_match)
{
    char sep = is_match ? ':' : '-';
    if (many && !o->nofile) {
        wc_write(STDOUT_FILENO, label, wc_strlen(label));
        wc_write(STDOUT_FILENO, &sep, 1);
    }
    if (o->number) {
        put_num(lineno);
        wc_write(STDOUT_FILENO, &sep, 1);
    }
}

static int grep_stream(long fd, const char *label, int many,
                       const struct grep_opts *o)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    int lineno = 0, hits = 0;
    int printed = 0, last_printed = 0;
    int after_left = 0, stop = 0;
    int ctx_b = o->before > GREP_CTX_MAX ? GREP_CTX_MAX : o->before;
    static char hist[GREP_CTX_MAX][UT_LINE_MAX];
    static int hist_ln[GREP_CTX_MAX];
    int hn = 0;
    int only_mode = o->only && !o->invert;
    ut_reader_init(&r, fd);
    while (ut_getline(&r, line, sizeof line)) {
        lineno++;
        int found = stop ? 0 : line_matches(o, line);
        int m = o->invert ? !found : found;
        if (m) {
            hits++;
            if (o->nomatch)
                return hits;      /* file has a match: -L prints nothing */
            if (o->quiet)
                return hits;
            if (o->list) {
                wc_write(STDOUT_FILENO, label, wc_strlen(label));
                wc_write(STDOUT_FILENO, "\n", 1);
                return hits;
            }
            if (o->count) {
                if (o->max_count > 0 && hits >= o->max_count)
                    break;
                continue;
            }
            if (only_mode) {
                int ms = 0, me = 0, from = 0;
                int len = (int)wc_strlen(line);
                while (search_from(o, line, from, &ms, &me)) {
                    int ok = 1;
                    if (o->whole)
                        ok = (ms == 0 && me == len);
                    else if (o->word && (grep_word_before(line, ms) ||
                                         grep_word_after(line, me)))
                        ok = 0;
                    if (ok) {
                        put_prefix(label, many, o, lineno, 1);
                        wc_write(STDOUT_FILENO, line + ms,
                                 (unsigned long)(me - ms));
                        wc_write(STDOUT_FILENO, "\n", 1);
                    }
                    from = (me > ms) ? me : ms + 1;
                    if (from > len) break;
                }
                if (o->max_count > 0 && hits >= o->max_count)
                    break;
                continue;
            }
            /* Normal matching line: print unprinted before-context, then the
             * match; groups separated by "--" like GNU grep. */
            int start = 0;
            while (start < hn && hist_ln[start] <= last_printed)
                start++;
            int ctx_on = o->before > 0 || o->after > 0;
            int first_ctx = (start < hn) ? hist_ln[start] : lineno;
            if (ctx_on && printed && first_ctx > last_printed + 1) {
                wc_write(STDOUT_FILENO, "--\n", 3);
                if (start == hn)
                    last_printed = lineno - 1;
            }
            for (int idx = start; idx < hn; idx++) {
                put_prefix(label, many, o, hist_ln[idx], 0);
                wc_write(STDOUT_FILENO, hist[idx], wc_strlen(hist[idx]));
                wc_write(STDOUT_FILENO, "\n", 1);
                last_printed = hist_ln[idx];
                printed = 1;
            }
            if (ctx_on && printed && lineno > last_printed + 1)
                wc_write(STDOUT_FILENO, "--\n", 3);
            put_prefix(label, many, o, lineno, 1);
            wc_write(STDOUT_FILENO, line, wc_strlen(line));
            wc_write(STDOUT_FILENO, "\n", 1);
            last_printed = lineno;
            printed = 1;
            after_left = o->after;
            if (o->max_count > 0 && hits >= o->max_count)
                stop = 1;
        } else {
            if (after_left > 0 && !o->count && !only_mode) {
                put_prefix(label, many, o, lineno, 0);
                wc_write(STDOUT_FILENO, line, wc_strlen(line));
                wc_write(STDOUT_FILENO, "\n", 1);
                last_printed = lineno;
                printed = 1;
                after_left--;
                if (stop && after_left == 0)
                    break;
            } else if (stop) {
                break;
            }
        }
        if (ctx_b > 0 && !stop) {
            if (hn < ctx_b) {
                int k = 0;
                while (line[k] != '\0' && k < UT_LINE_MAX - 1) {
                    hist[hn][k] = line[k];
                    k++;
                }
                hist[hn][k] = '\0';
                hist_ln[hn] = lineno;
                hn++;
            } else {
                for (int i = 1; i < ctx_b; i++) {
                    hist_ln[i - 1] = hist_ln[i];
                    for (int k = 0; k < UT_LINE_MAX; k++)
                        hist[i - 1][k] = hist[i][k];
                }
                int k = 0;
                while (line[k] != '\0' && k < UT_LINE_MAX - 1) {
                    hist[ctx_b - 1][k] = line[k];
                    k++;
                }
                hist[ctx_b - 1][k] = '\0';
                hist_ln[ctx_b - 1] = lineno;
            }
        }
    }
    if (o->nomatch) {
        if (hits == 0) {
            wc_write(STDOUT_FILENO, label, wc_strlen(label));
            wc_write(STDOUT_FILENO, "\n", 1);
        }
        return hits;
    }
    if (o->count && !o->list) {
        if (many && !o->nofile) {
            wc_write(STDOUT_FILENO, label, wc_strlen(label));
            wc_write(STDOUT_FILENO, ":", 1);
        }
        wc_put_dec(STDOUT_FILENO, (unsigned long)hits);
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    return hits;
}

/* Simple shell glob matcher for --include (basename): *, ?, [abc]/[a-z]
 * and negated classes [!...]. */
static int grep_glob_match(const char *p, const char *s)
{
    while (*p != '\0') {
        if (*p == '*') {
            while (*p == '*')
                p++;
            if (*p == '\0')
                return 1;
            for (; *s != '\0'; s++)
                if (grep_glob_match(p, s))
                    return 1;
            return 0;
        }
        if (*p == '?') {
            if (*s == '\0')
                return 0;
            p++;
            s++;
            continue;
        }
        if (*p == '[') {
            if (*s == '\0')
                return 0;
            const char *q = p + 1;
            int neg = 0;
            if (*q == '!' || *q == '^') {
                neg = 1;
                q++;
            }
            int hit = 0;
            int first = 1;
            while (*q != '\0' && (*q != ']' || first)) {
                first = 0;
                if (q[1] == '-' && q[2] != '\0' && q[2] != ']') {
                    if ((unsigned char)*s >= (unsigned char)q[0] &&
                        (unsigned char)*s <= (unsigned char)q[2])
                        hit = 1;
                    q += 3;
                } else {
                    if (*s == *q)
                        hit = 1;
                    q++;
                }
            }
            if (*q != ']')
                return 0;                /* unterminated class: literal */
            if (hit == neg)
                return 0;
            p = q + 1;
            s++;
            continue;
        }
        if (*p != *s)
            return 0;
        p++;
        s++;
    }
    return *s == '\0';
}

static int grep_name_included(const char *full, const struct grep_opts *o)
{
    const char *base = full;
    for (const char *q = full; *q != '\0'; q++)
        if (*q == '/')
            base = q + 1;
    for (int k = 0; k < o->nexclude; k++)
        if (grep_glob_match(o->excludes[k], base))
            return 0;
    if (o->ninclude == 0)
        return 1;
    for (int k = 0; k < o->ninclude; k++)
        if (grep_glob_match(o->includes[k], base))
            return 1;
    return 0;
}

/* Recursive directory walk for grep -r/-R (0.1.595).  Follows symbolic
 * links only in -R mode once, bounded to 16 levels; paths are built in a
 * 512-byte buffer and longer paths are skipped with an error. */
static int grep_walk(const char *dir, const struct grep_opts *o, int *rc, int depth)
{
    if (depth > 16)
        return 0;
    static char names[160][WC_NAME_MAX];
    static int nnames;
    static int sort_depth;
    int top = sort_depth == 0;
    int n = 0;
    if (top) {
        for (unsigned long idx = 0; idx < 160; idx++) {
            struct wc_dirent de;
            if (wc_readdir(dir, idx, &de) < 0)
                break;
            unsigned long nl = wc_strnlen(de.name, sizeof de.name);
            if (nl == 0)
                continue;
            if (de.name[0] == '.' && (nl == 1 || (nl == 2 && de.name[1] == '.')))
                continue;
            int k = 0;
            for (; k < (int)nl && k < WC_NAME_MAX - 1; k++)
                names[n][k] = de.name[k];
            names[n][k] = '\0';
            n++;
        }
        /* Sort names so recursive output is deterministic. */
        for (int i = 1; i < n; i++) {
            char key[WC_NAME_MAX];
            for (int k = 0; k < WC_NAME_MAX; k++)
                key[k] = names[i][k];
            int j = i - 1;
            while (j >= 0) {
                int c = 0;
                for (int k = 0; k < WC_NAME_MAX; k++) {
                    c = (unsigned char)names[j][k] - (unsigned char)key[k];
                    if (c != 0 || names[j][k] == '\0')
                        break;
                }
                if (c <= 0)
                    break;
                for (int k = 0; k < WC_NAME_MAX; k++)
                    names[j + 1][k] = names[j][k];
                j--;
            }
            for (int k = 0; k < WC_NAME_MAX; k++)
                names[j + 1][k] = key[k];
        }
        nnames = n;
    }
    int total = top ? nnames : n;
    sort_depth++;
    for (int idx = 0; idx < total; idx++) {
        char full[512];
        int fn = 0;
        for (int k = 0; dir[k] != '\0' && fn < (int)sizeof full - 2; k++)
            full[fn++] = dir[k];
        if (fn == 0 || full[fn - 1] != '/') {
            if (fn < (int)sizeof full - 2)
                full[fn++] = '/';
        }
        for (int k = 0; names[idx][k] != '\0' && fn < (int)sizeof full - 2; k++)
            full[fn++] = names[idx][k];
        full[fn] = '\0';
        struct wc_stat st;
        if (wc_lstat(full, &st) < 0)
            continue;
        if (st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0) {
            sort_depth = 0;
            int hit = grep_walk(full, o, rc, depth + 1);
            sort_depth = 1;
            if (hit && o->quiet)
                return 1;
            continue;
        }
        if (!grep_name_included(full, o))
            continue;
        long fd = wc_open(full);
        if (fd < 0) {
            ut_err2("grep: cannot open '", full);
            *rc = 2;
            continue;
        }
        int hits = grep_stream(fd, full, 1, o);
        wc_close(fd);
        if (o->nomatch ? hits == 0 : hits > 0) {
            if (*rc != 2)
                *rc = 0;
            if (o->quiet && !o->nomatch)
                return 1;
        }
    }
    if (top)
        sort_depth = 0;
    return 0;
}

void _start(int argc, char **argv)
{
    /* Character type from LC_ALL > LC_CTYPE > LANG: UTF-8 classes and
     * ranges for the shipped UTF-8 locales, byte mode for C/POSIX. */
    char loc[LOC_NAME_MAX];
    loc_env_ctype(loc, (int)sizeof loc);
    ur_set_utf8(loc_utf8_mode(loc));
    struct grep_opts o;
    o.npats = 0;
    o.icase = o.number = o.invert = o.count = o.only = o.quiet = 0;
    o.list = o.nofile = o.word = o.whole = o.fixed = 0;
    o.ere = o.perl = o.recursive = 0;
    o.nomatch = 0;
    o.max_count = 0;
    o.before = o.after = 0;
    o.ninclude = 0;
    o.nexclude = 0;
    static char raw[GREP_MAX_PAT][UR_PAT_MAX];
    static char conv[GREP_MAX_PAT][UR_PAT_MAX * 2];
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (grep_is_color_opt(argv[i])) {
            i++;
            continue;
        }
        if (argv[i][0] == '-' && argv[i][1] == '-' &&
            argv[i][2] == 'i' && argv[i][3] == 'n' && argv[i][4] == 'c' &&
            argv[i][5] == 'l' && argv[i][6] == 'u' && argv[i][7] == 'd' &&
            argv[i][8] == 'e' &&
            (argv[i][9] == '\0' || argv[i][9] == '=')) {
            const char *glob = argv[i][9] == '=' ? argv[i] + 10 : NULL;
            if (glob == NULL) {
                if (i + 1 >= argc) {
                    ut_err("grep: option --include needs a pattern\n");
                    wc_exit(2);
                }
                glob = argv[++i];
            }
            if (o.ninclude >= GREP_MAX_INCLUDE) {
                ut_err("grep: too many --include patterns\n");
                wc_exit(2);
            }
            o.includes[o.ninclude++] = glob;
            i++;
            continue;
        }
        if (argv[i][0] == '-' && argv[i][1] == '-' &&
            argv[i][2] == 'e' && argv[i][3] == 'x' && argv[i][4] == 'c' &&
            argv[i][5] == 'l' && argv[i][6] == 'u' && argv[i][7] == 'd' &&
            argv[i][8] == 'e' &&
            (argv[i][9] == '\0' || argv[i][9] == '=')) {
            const char *glob = argv[i][9] == '=' ? argv[i] + 10 : NULL;
            if (glob == NULL) {
                if (i + 1 >= argc) {
                    ut_err("grep: option --exclude needs a pattern\n");
                    wc_exit(2);
                }
                glob = argv[++i];
            }
            if (o.nexclude >= GREP_MAX_INCLUDE) {
                ut_err("grep: too many --exclude patterns\n");
                wc_exit(2);
            }
            o.excludes[o.nexclude++] = glob;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "-e") || wc_streq(argv[i], "-f")) {
            int from_file = argv[i][1] == 'f';
            if (i + 1 >= argc) {
                ut_err(from_file ? "grep: option -f needs a file\n"
                                 : "grep: option -e needs a pattern\n");
                wc_exit(2);
            }
            if (!from_file) {
                if (o.npats >= GREP_MAX_PAT) {
                    ut_err("grep: too many patterns\n");
                    wc_exit(2);
                }
                int need = (int)wc_strlen(argv[i + 1]);
                if (need >= UR_PAT_MAX)
                    need = UR_PAT_MAX - 1;
                for (int k = 0; k < need; k++)
                    raw[o.npats][k] = argv[i + 1][k];
                raw[o.npats][need] = '\0';
                o.pats[o.npats] = raw[o.npats];
                o.npats++;
            } else {
                long fd;
                const char *path = argv[i + 1];
                if (wc_streq(path, "-")) {
                    fd = STDIN_FILENO;
                } else {
                    fd = wc_open(path);
                    if (fd < 0) {
                        ut_err2("grep: cannot open '", path);
                        wc_exit(2);
                    }
                }
                struct ut_reader pr;
                char pline[UT_LINE_MAX];
                ut_reader_init(&pr, fd);
                while (ut_getline(&pr, pline, (int)sizeof pline)) {
                    if (o.npats >= GREP_MAX_PAT) {
                        ut_err("grep: too many patterns\n");
                        wc_exit(2);
                    }
                    int need = (int)wc_strlen(pline);
                    if (need >= UR_PAT_MAX)
                        need = UR_PAT_MAX - 1;
                    for (int k = 0; k < need; k++)
                        raw[o.npats][k] = pline[k];
                    raw[o.npats][need] = '\0';
                    o.pats[o.npats] = raw[o.npats];
                    o.npats++;
                }
                if (fd != STDIN_FILENO)
                    wc_close(fd);
            }
            i += 2;
            continue;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'i') o.icase = 1;
            else if (c == 'n') o.number = 1;
            else if (c == 'v') o.invert = 1;
            else if (c == 'c') o.count = 1;
            else if (c == 'o') o.only = 1;
            else if (c == 'q') o.quiet = 1;
            else if (c == 'l') o.list = 1;
            else if (c == 'L') o.nomatch = 1;
            else if (c == 'h') o.nofile = 1;
            else if (c == 'w') o.word = 1;
            else if (c == 'x') o.whole = 1;
            else if (c == 'F') o.fixed = 1;
            else if (c == 'E') o.ere = 1;
            else if (c == 'P') o.perl = 1;
            else if (c == 'a' || c == 's') {
                /* accepted: text mode is the only mode, -s is default */
            } else if (c == 'r' || c == 'R') o.recursive = 1;
            else if (c == 'm' || c == 'A' || c == 'B' || c == 'C') {
                const char *val;
                if (argv[i][k + 1] != '\0') {
                    val = &argv[i][k + 1];
                } else {
                    if (i + 1 >= argc) {
                        ut_err("grep: option needs a number\n");
                        wc_exit(2);
                    }
                    val = argv[++i];
                }
                int n = 0;
                if (grep_parse_num(val, &n) != 0) {
                    ut_err("grep: invalid number\n");
                    wc_exit(2);
                }
                if (c == 'm') o.max_count = n;
                else if (c == 'A') o.after = n;
                else if (c == 'B') o.before = n;
                else { o.before = n; o.after = n; }
                break;
            } else {
                ut_err2("grep: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (o.npats == 0) {
        if (i >= argc) {
            wc_puts("usage: grep [-invcnwoqxElhFLarR] [-e PATTERN] [-f FILE] [--include GLOB] [--exclude GLOB] PATTERN [FILE...]\n");
            wc_exit(2);
        }
        int need = (int)wc_strlen(argv[i++]);
        if (need >= UR_PAT_MAX)
            need = UR_PAT_MAX - 1;
        for (int k = 0; k < need; k++)
            raw[0][k] = argv[i - 1][k];
        raw[0][need] = '\0';
        o.pats[0] = raw[0];
        o.npats = 1;
    }
    if (!o.fixed && (o.ere || o.perl)) {
        for (int k = 0; k < o.npats; k++) {
            if (o.perl) {
                char tmp[UR_PAT_MAX * 2];
                ur_perl_to_ere(raw[k], tmp, sizeof tmp);
                ur_ere_to_bre(tmp, conv[k], sizeof conv[k]);
            } else {
                ur_ere_to_bre(raw[k], conv[k], sizeof conv[k]);
            }
            o.pats[k] = conv[k];
        }
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("grep: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        int hits = grep_stream(STDIN_FILENO, "-", 0, &o);
        wc_exit((o.nomatch ? hits == 0 : hits > 0) ? 0 : 1);
    }
    int rc = 1;
    int many = files > 1 || o.recursive;
    for (int k = i; k < argc; k++) {
        long fd;
        if (wc_streq(argv[k], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("grep: - is stdin, and stdin here is the keyboard\n");
                continue;
            }
            fd = STDIN_FILENO;
        } else {
            struct wc_stat st;
            if (o.recursive && wc_stat(argv[k], &st) == 0 &&
                (st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0)) {
                if (grep_walk(argv[k], &o, &rc, 0) && (o.quiet || o.list))
                    break;
                continue;
            }
            fd = wc_open(argv[k]);
            if (fd < 0) {
                ut_err2("grep: cannot open '", argv[k]);
                continue;
            }
        }
        int hits = grep_stream(fd, argv[k], many, &o);
        if (fd != STDIN_FILENO)
            wc_close(fd);
        if (o.nomatch ? hits == 0 : hits > 0) {
            rc = 0;
            if (o.quiet)
                break;
            if (o.list && !o.nomatch)
                break;
        }
    }
    wc_exit(rc);
}
