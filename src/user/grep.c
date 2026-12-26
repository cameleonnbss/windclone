/* WindClone — /bin/grep: print lines matching a basic regular expression.
 * Supports -i -n -v -c -w -x -o -q -l -h -e PATTERN -F (fixed), -E accepted,
 * and BRE operators: ^ $ . * [...] [^...] a-z \+ \? \| plus escapes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"

struct grep_opts {
    const char *pat;
    int icase, number, invert, count, only, quiet, list, nofile;
    int word, whole, fixed, ere, perl;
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
            if (ms > 0 && ur_is_word(line[ms - 1]))
                ok = 0;
            if (me < len && ur_is_word(line[me]))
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
                if (o->word && ((ms > 0 && ur_is_word(line[ms - 1])) ||
                                (me < len && ur_is_word(line[me])))) {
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

void _start(int argc, char **argv)
{
    struct grep_opts o;
    o.pat = NULL;
    o.icase = o.number = o.invert = o.count = o.only = o.quiet = 0;
    o.list = o.nofile = o.word = o.whole = o.fixed = 0;
    o.ere = o.perl = 0;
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
            } else {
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
            wc_puts("usage: grep [-invcnwoqxElhF] [-e] PATTERN [FILE...]\n");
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
    int many = files > 1;
    for (int k = i; k < argc; k++) {
        long fd;
        if (wc_streq(argv[k], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("grep: - is stdin, and stdin here is the keyboard\n");
                continue;
            }
            fd = STDIN_FILENO;
        } else {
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
