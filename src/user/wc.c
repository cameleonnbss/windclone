/* WindClone — /bin/wc: count lines, words and bytes.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

struct counts {
    unsigned long lines;
    unsigned long words;
    unsigned long chars;
    unsigned long bytes;
};

static void count_fd(long fd, struct counts *c)
{
    static char buf[2048];
    int in_word = 0;
    c->lines = c->words = c->chars = c->bytes = 0;
    for (;;) {
        long n = wc_read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        c->bytes += (unsigned long)n;
        for (long i = 0; i < n; i++) {
            unsigned char ch = (unsigned char)buf[i];
            if (ch == '\n')
                c->lines++;
            if ((ch & 0xC0) != 0x80)
                c->chars++;
            int space = (ch == ' ' || ch == '\t' || ch == '\n' ||
                         ch == '\r' || ch == '\v' || ch == '\f');
            if (space) {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                c->words++;
            }
        }
    }
}

static void print_counts(const struct counts *c, int l, int w, int m, int b,
                         const char *name)
{
    int first = 1;
    if (l) {
        wc_put_dec(STDOUT_FILENO, c->lines);
        first = 0;
    }
    if (w) {
        if (!first) wc_write(STDOUT_FILENO, " ", 1);
        wc_put_dec(STDOUT_FILENO, c->words);
        first = 0;
    }
    if (m) {
        if (!first) wc_write(STDOUT_FILENO, " ", 1);
        wc_put_dec(STDOUT_FILENO, c->chars);
        first = 0;
    }
    if (b) {
        if (!first) wc_write(STDOUT_FILENO, " ", 1);
        wc_put_dec(STDOUT_FILENO, c->bytes);
        first = 0;
    }
    if (name != NULL) {
        if (!first)
            wc_write(STDOUT_FILENO, " ", 1);
        wc_write(STDOUT_FILENO, name, wc_strlen(name));
    }
    wc_write(STDOUT_FILENO, "\n", 1);
}

void _start(int argc, char **argv)
{
    int l = 0, w = 0, m = 0, b = 0, any = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'l') l = 1;
            else if (c == 'w') w = 1;
            else if (c == 'c') b = 1;
            else if (c == 'm') m = 1;
            else {
                ut_err2("wc: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        any = 1;
        i++;
    }
    if (!any) {
        l = w = b = 1;
        any = 1;
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("wc: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        struct counts c;
        count_fd(STDIN_FILENO, &c);
        print_counts(&c, l, w, m, b, NULL);
        wc_exit(0);
    }
    int rc = 0;
    struct counts total;
    total.lines = total.words = total.chars = total.bytes = 0;
    for (int k = i; k < argc; k++) {
        long fd;
        if (wc_streq(argv[k], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("wc: - is stdin, and stdin here is the keyboard\n");
                rc = 1;
                continue;
            }
            fd = STDIN_FILENO;
        } else {
            fd = wc_open(argv[k]);
            if (fd < 0) {
                ut_err2("wc: cannot open '", argv[k]);
                rc = 1;
                continue;
            }
        }
        struct counts c;
        count_fd(fd, &c);
        if (fd != STDIN_FILENO)
            wc_close(fd);
        print_counts(&c, l, w, m, b, argv[k]);
        total.lines += c.lines;
        total.words += c.words;
        total.chars += c.chars;
        total.bytes += c.bytes;
    }
    if (files > 1)
        print_counts(&total, l, w, m, b, "total");
    wc_exit(rc);
}
