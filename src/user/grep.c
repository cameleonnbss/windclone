/* WindClone — /bin/grep: print lines matching a basic pattern.
 * Supports -i (ignore case), -n (line numbers), -v (invert), -c (count),
 * and the basic operators ^ $ . * in the pattern.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int chr_eq(char a, char b, int icase)
{
    if (icase) {
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    }
    return a == b;
}

static int match_here(const char *s, const char *p, int icase)
{
    if (p[0] == '\0')
        return 1;
    if (p[0] == '$' && p[1] == '\0')
        return *s == '\0';
    if (p[1] == '*') {
        char c = p[0];
        const char *q = p + 2;
        for (;;) {
            if (match_here(s, q, icase))
                return 1;
            if (*s == '\0')
                return 0;
            if (c != '.' && !chr_eq(*s, c, icase))
                return 0;
            s++;
        }
    }
    if (*s == '\0')
        return 0;
    if (p[0] == '.' || chr_eq(*s, p[0], icase))
        return match_here(s + 1, p + 1, icase);
    return 0;
}

static int bre_match(const char *s, const char *p, int icase)
{
    if (p[0] == '^')
        return match_here(s, p + 1, icase);
    for (;;) {
        if (match_here(s, p, icase))
            return 1;
        if (*s == '\0')
            return 0;
        s++;
    }
}

static int grep_stream(long fd, const char *label, int many, const char *pat,
                       int icase, int number, int invert, int count)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    char num[24];
    int lineno = 0, hits = 0;
    ut_reader_init(&r, fd);
    while (ut_getline(&r, line, sizeof line)) {
        lineno++;
        int m = bre_match(line, pat, icase);
        if (invert)
            m = !m;
        if (!m)
            continue;
        hits++;
        if (count)
            continue;
        if (many) {
            wc_write(STDOUT_FILENO, label, wc_strlen(label));
            wc_write(STDOUT_FILENO, ":", 1);
        }
        if (number) {
            int n = 0, v = lineno;
            while (v > 0 && n < (int)sizeof num - 1) {
                num[n++] = (char)('0' + v % 10);
                v /= 10;
            }
            while (n > 0) {
                char c = num[--n];
                wc_write(STDOUT_FILENO, &c, 1);
            }
            wc_write(STDOUT_FILENO, ":", 1);
        }
        wc_write(STDOUT_FILENO, line, wc_strlen(line));
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    if (count) {
        if (many) {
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
    int icase = 0, number = 0, invert = 0, count = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'i') icase = 1;
            else if (c == 'n') number = 1;
            else if (c == 'v') invert = 1;
            else if (c == 'c') count = 1;
            else if (c == 'E' || c == 'F') {
                /* accepted: patterns are basic either way here */
            } else {
                ut_err2("grep: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (i >= argc) {
        wc_puts("usage: grep [-invcn] PATTERN [FILE...]\n");
        wc_exit(2);
    }
    const char *pat = argv[i++];
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("grep: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        int hits = grep_stream(STDIN_FILENO, "-", 0, pat, icase, number,
                               invert, count);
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
        int hits = grep_stream(fd, argv[k], many, pat, icase, number,
                               invert, count);
        if (fd != STDIN_FILENO)
            wc_close(fd);
        if (hits > 0)
            rc = 0;
    }
    wc_exit(rc);
}
