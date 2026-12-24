/* WindClone — /bin/head: print the first lines of files.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static int head_stream(long fd, int want)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    int shown = 0;
    ut_reader_init(&r, fd);
    while (shown < want && ut_getline(&r, line, sizeof line)) {
        put_text(line);
        wc_write(STDOUT_FILENO, "\n", 1);
        shown++;
    }
    return shown;
}

void _start(int argc, char **argv)
{
    int want = 10;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-n") && i + 1 < argc) {
            if (ut_parse_uint(argv[i + 1], &want) != 0) {
                ut_err2("head: invalid number '", argv[i + 1]);
                wc_exit(2);
            }
            i += 2;
            continue;
        }
        if (argv[i][1] >= '0' && argv[i][1] <= '9') {
            if (ut_parse_uint(argv[i] + 1, &want) != 0) {
                ut_err2("head: invalid number '", argv[i]);
                wc_exit(2);
            }
            i++;
            continue;
        }
        ut_err2("head: invalid option '", argv[i]);
        wc_exit(2);
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("head: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        head_stream(STDIN_FILENO, want);
        wc_exit(0);
    }
    int rc = 0, first = 1;
    for (int k = i; k < argc; k++) {
        long fd;
        if (wc_streq(argv[k], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("head: - is stdin, and stdin here is the keyboard\n");
                rc = 1;
                continue;
            }
            fd = STDIN_FILENO;
        } else {
            fd = wc_open(argv[k]);
            if (fd < 0) {
                ut_err2("head: cannot open '", argv[k]);
                rc = 1;
                continue;
            }
        }
        if (files > 1) {
            if (!first)
                wc_write(STDOUT_FILENO, "\n", 1);
            put_text("==> ");
            put_text(argv[k]);
            put_text(" <==\n");
        }
        first = 0;
        head_stream(fd, want);
        if (fd != STDIN_FILENO)
            wc_close(fd);
    }
    wc_exit(rc);
}
