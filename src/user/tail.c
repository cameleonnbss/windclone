/* WindClone — /bin/tail: print the last lines of files.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

#define TAIL_MAX 64
#define TAIL_WIDTH 256
static char ring[TAIL_MAX][TAIL_WIDTH];

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void tail_bytes(long fd, long want)
{
    static char buf[65536];
    long n = 0;
    while (n < (long)sizeof buf) {
        long got = wc_read(fd, buf + n, (unsigned long)(sizeof buf - (unsigned long)n));
        if (got <= 0)
            break;
        n += got;
    }
    long start;
    if (want < 0) {
        long skip = -want;
        if (skip > 0)
            skip--;
        start = skip < n ? skip : n;
    } else {
        start = n > want ? n - want : 0;
    }
    if (n > start)
        wc_write(STDOUT_FILENO, buf + start, (unsigned long)(n - start));
}

static int tail_stream(long fd, int want)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    int count = 0;
    if (want <= 0)
        return 0;
    if (want > TAIL_MAX)
        want = TAIL_MAX;
    ut_reader_init(&r, fd);
    while (ut_getline(&r, line, sizeof line)) {
        int slot = count % want;
        int n = 0;
        while (line[n] != '\0' && n < TAIL_WIDTH - 1) {
            ring[slot][n] = line[n];
            n++;
        }
        ring[slot][n] = '\0';
        count++;
    }
    int start = count > want ? count - want : 0;
    for (int k = start; k < count; k++) {
        put_text(ring[k % want]);
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int want = 10;
    int bytes_mode = 0;
    long want_bytes = 0;
    int quiet = 0, verbose = 0, follow = 0;
    int follow_fds[16];
    int follow_n = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-q")) { quiet = 1; i++; continue; }
        if (wc_streq(argv[i], "-v")) { verbose = 1; i++; continue; }
        if (wc_streq(argv[i], "-f")) { follow = 1; i++; continue; }
        if (wc_streq(argv[i], "-n") && i + 1 < argc) {
            if (ut_parse_uint(argv[i + 1], &want) != 0) {
                ut_err2("tail: invalid number '", argv[i + 1]);
                wc_exit(2);
            }
            bytes_mode = 0;
            i += 2;
            continue;
        }
        if (wc_streq(argv[i], "-c") && i + 1 < argc) {
            int v = 0;
            const char *arg = argv[i + 1];
            int plus = arg[0] == '+';
            if (ut_parse_uint(plus ? arg + 1 : arg, &v) != 0) {
                ut_err2("tail: invalid number '", argv[i + 1]);
                wc_exit(2);
            }
            want_bytes = plus ? -(long)v : (long)v;
            bytes_mode = 1;
            i += 2;
            continue;
        }
        if (argv[i][1] >= '0' && argv[i][1] <= '9') {
            if (ut_parse_uint(argv[i] + 1, &want) != 0) {
                ut_err2("tail: invalid number '", argv[i]);
                wc_exit(2);
            }
            i++;
            continue;
        }
        ut_err2("tail: invalid option '", argv[i]);
        wc_exit(2);
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("tail: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        if (bytes_mode)
            tail_bytes(STDIN_FILENO, want_bytes);
        else
            tail_stream(STDIN_FILENO, want);
        wc_exit(0);
    }
    int rc = 0, first = 1;
    for (int k = i; k < argc; k++) {
        long fd;
        if (wc_streq(argv[k], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("tail: - is stdin, and stdin here is the keyboard\n");
                rc = 1;
                continue;
            }
            fd = STDIN_FILENO;
        } else {
            fd = wc_open(argv[k]);
            if (fd < 0) {
                ut_err2("tail: cannot open '", argv[k]);
                rc = 1;
                continue;
            }
        }
        if ((files > 1 && !quiet) || verbose) {
            if (!first)
                wc_write(STDOUT_FILENO, "\n", 1);
            put_text("==> ");
            put_text(argv[k]);
            put_text(" <==\n");
        }
        first = 0;
        if (bytes_mode)
            tail_bytes(fd, want_bytes);
        else
            tail_stream(fd, want);
        if (follow && fd != STDIN_FILENO && follow_n < 16)
            follow_fds[follow_n++] = fd;
        else if (fd != STDIN_FILENO)
            wc_close(fd);
    }
    if (follow) {
        static char fbuf[4096];
        for (;;) {
            for (int k = 0; k < follow_n; k++) {
                long r = wc_read(follow_fds[k], fbuf, sizeof fbuf);
                if (r > 0)
                    wc_write(STDOUT_FILENO, fbuf, (unsigned long)r);
            }
            wc_sleep(100);
        }
    }
    wc_exit(rc);
}
