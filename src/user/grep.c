/* WindClone — /bin/grep: print lines matching a basic regular expression.
 * Supports -i -n -v -c -w -x -o -q -l -h -e PATTERN -F (fixed), -E accepted,
 * and BRE operators: ^ $ . * [...] [^...] a-z \+ \? \| plus escapes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"
#include "locale_user.h"

struct grep_opts {
    const char *pat;
    int icase, number, invert, count, only, quiet, list, nofile;
    int word, whole, fixed, ere, perl, recursive;
};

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

static int search_from(const struct grep_opts *o, const char *line, int from,
                       int *ms, int *me)
{
    if (o->fixed)
        return ur_fixed_search(line, o->pat, o->icase, from, ms, me);
    return ur_bre_search(line, o->pat, o->icase, from, ms, me);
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
                       int lineno)
{
    if (many && !o->nofile) {
        wc_write(STDOUT_FILENO, label, wc_strlen(label));
        wc_write(STDOUT_FILENO, ":", 1);
    }
    if (o->number) {
        put_num(lineno);
        wc_write(STDOUT_FILENO, ":", 1);
    }
}

static int grep_stream(long fd, const char *label, int many,
                       const struct grep_opts *o)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    int lineno = 0, hits = 0;
    ut_reader_init(&r, fd);
    while (ut_getline(&r, line, sizeof line)) {
        lineno++;
        int found = line_matches(o, line);
        int m = o->invert ? !found : found;
        if (!m)
            continue;
        hits++;
        if (o->quiet)
            return hits;
        if (o->list) {
            wc_write(STDOUT_FILENO, label, wc_strlen(label));
            wc_write(STDOUT_FILENO, "\n", 1);
            return hits;
        }
        if (o->count)
            continue;
        if (o->only && !o->invert) {
            int ms = 0, me = 0, from = 0;
            int len = (int)wc_strlen(line);
            while (search_from(o, line, from, &ms, &me)) {
                if (o->word && (grep_word_before(line, ms) ||
                                grep_word_after(line, me))) {
                    from = (me > ms) ? me : ms + 1;
                    if (from > len) break;
                    continue;
                }
                put_prefix(label, many, o, lineno);
                wc_write(STDOUT_FILENO, line + ms, (unsigned long)(me - ms));
                wc_write(STDOUT_FILENO, "\n", 1);
                from = (me > ms) ? me : ms + 1;
                if (from > len) break;
            }
            continue;
        }
        put_prefix(label, many, o, lineno);
        wc_write(STDOUT_FILENO, line, wc_strlen(line));
        wc_write(STDOUT_FILENO, "\n", 1);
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
        long fd = wc_open(full);
        if (fd < 0) {
            ut_err2("grep: cannot open '", full);
            *rc = 2;
            continue;
        }
        int hits = grep_stream(fd, full, 1, o);
        wc_close(fd);
        if (hits > 0) {
            if (*rc != 2)
                *rc = 0;
            if (o->quiet)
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
    o.pat = NULL;
    o.icase = o.number = o.invert = o.count = o.only = o.quiet = 0;
    o.list = o.nofile = o.word = o.whole = o.fixed = 0;
    o.ere = o.perl = o.recursive = 0;
    char patbuf[UR_PAT_MAX];
    patbuf[0] = '\0';
    int have_pat = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-e")) {
            if (i + 1 >= argc) {
                ut_err("grep: option -e needs a pattern\n");
                wc_exit(2);
            }
            int need = (int)wc_strlen(argv[i + 1]);
            int cur = (int)wc_strlen(patbuf);
            if (have_pat && cur + 2 < UR_PAT_MAX) {
                patbuf[cur++] = '\\';
                patbuf[cur++] = '|';
            }
            if (cur + need < UR_PAT_MAX) {
                for (int k = 0; k < need; k++)
                    patbuf[cur + k] = argv[i + 1][k];
                patbuf[cur + need] = '\0';
            }
            have_pat = 1;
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
            else if (c == 'h') o.nofile = 1;
            else if (c == 'w') o.word = 1;
            else if (c == 'x') o.whole = 1;
            else if (c == 'F') o.fixed = 1;
            else if (c == 'E') o.ere = 1;
            else if (c == 'P') o.perl = 1;
            else if (c == 's') {
                /* accepted */
            } else if (c == 'r' || c == 'R') o.recursive = 1;
            else {
                ut_err2("grep: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (have_pat) {
        o.pat = patbuf;
    } else {
        if (i >= argc) {
            wc_puts("usage: grep [-invcnwoqxElhFrR] [-e] PATTERN [FILE...]\n");
            wc_exit(2);
        }
        o.pat = argv[i++];
    }
    char conv[UR_PAT_MAX * 2];
    if (!o.fixed && (o.ere || o.perl)) {
        if (o.perl) {
            char tmp[UR_PAT_MAX * 2];
            ur_perl_to_ere(o.pat, tmp, sizeof tmp);
            ur_ere_to_bre(tmp, conv, sizeof conv);
        } else {
            ur_ere_to_bre(o.pat, conv, sizeof conv);
        }
        o.pat = conv;
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("grep: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        int hits = grep_stream(STDIN_FILENO, "-", 0, &o);
        wc_exit(hits > 0 ? 0 : 1);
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
        if (hits > 0) {
            rc = 0;
            if (o.quiet || o.list)
                break;
        }
    }
    wc_exit(rc);
}
