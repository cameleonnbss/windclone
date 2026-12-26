/* WindClone — /bin/make: minimal make (targets, prerequisites, simple
 * variables, automatic variables, .PHONY, timestamp rebuilds).
 *
 *   make [-f FILE] [-n] [TARGET...]
 *
 * The parser and dependency graph live in src/user/make_core.h (shared with
 * tests/cxx/make_test.c).  This file supplies the VFS side: reading the
 * Makefile, stat() timestamps (wc_stat) and running each recipe line through
 * /bin/sh -c with wc_spawn_args/wc_waitpid.  Exit status: 0 success, 1 build
 * or syntax error, 2 usage / Makefile not found.
 *
 * Limits: Makefile up to 32 KiB, see src/user/make_core.h for the supported
 * subset (no pattern rules, functions, conditionals or includes).
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "make_core.h"

#define MAKE_FILE_MAX 32768

static char make_file_buf[MAKE_FILE_MAX + 1];

static void make_out(void *ctx, const char *s)
{
    (void)ctx;
    ut_write_all(STDOUT_FILENO, s, (int)wc_strlen(s));
}

static void make_errout(void *ctx, const char *s)
{
    (void)ctx;
    ut_write_all(STDERR_FILENO, s, (int)wc_strlen(s));
}

static int make_stat(void *ctx, const char *path, long long *mtime, int *exists)
{
    (void)ctx;
    struct wc_stat st;
    if (wc_stat(path, &st) != 0) {
        *exists = 0;
        *mtime = 0;
        return 0;
    }
    *exists = 1;
    *mtime = (long long)st.mtime;
    return 0;
}

static int make_run_cmd(void *ctx, const char *cmd)
{
    (void)ctx;
    char copy[MK_CMD_MAX];
    int n = 0;
    while (cmd[n] && n < (int)sizeof copy - 1) {
        copy[n] = cmd[n];
        n++;
    }
    copy[n] = '\0';
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = (char *)"-c";
    av[2] = copy;
    av[3] = NULL;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid < 0)
        return 127;
    int code = 0;
    long r = wc_waitpid(pid, &code, 0);
    if (r < 0)
        return 128;
    if (code < 0)
        return 128 + (-code);
    return code & 0xFF;
}

void _start(int argc, char **argv)
{
    const char *makefile = "Makefile";
    int dry_run = 0;
    const char *goals[MK_MAX_TARGETS];
    int ngoals = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) {
            for (int k = i + 1; k < argc && ngoals < MK_MAX_TARGETS; k++)
                goals[ngoals++] = argv[k];
            break;
        }
        if (wc_streq(a, "--help") || wc_streq(a, "-h")) {
            wc_puts("usage: make [-f FILE] [-n] [TARGET...]\n"
                    "  -f FILE  read FILE instead of Makefile\n"
                    "  -n       print commands without running them\n");
            wc_exit(0);
        }
        if (a[0] == '-' && a[1] != '\0') {
            for (int k = 1; a[k] != '\0'; k++) {
                char c = a[k];
                if (c == 'n') {
                    dry_run = 1;
                } else if (c == 'f') {
                    const char *val = a[k + 1] != '\0' ? &a[k + 1] : NULL;
                    if (val == NULL) {
                        if (i + 1 >= argc) {
                            ut_err("make: option -f needs a file\n");
                            wc_exit(2);
                        }
                        val = argv[++i];
                    }
                    makefile = val;
                    break;
                } else {
                    char bad[3];
                    bad[0] = '-';
                    bad[1] = c;
                    bad[2] = '\0';
                    ut_err("make: invalid option '");
                    ut_err(bad);
                    ut_err("'\n");
                    wc_exit(2);
                }
            }
            continue;
        }
        if (ngoals < MK_MAX_TARGETS)
            goals[ngoals++] = a;
    }

    long n = ut_read_file(makefile, make_file_buf, MAKE_FILE_MAX);
    if (n < 0) {
        ut_err("make: ");
        ut_err(makefile);
        ut_err(": cannot open makefile\n");
        wc_exit(2);
    }
    make_file_buf[n] = '\0';

    static struct make_db db;
    int pr = mk_parse(&db, make_file_buf, (unsigned long)n);
    if (pr != MAKE_OK) {
        ut_err("make: ");
        ut_err(makefile);
        ut_err(":");
        ut_put_num(STDERR_FILENO, (unsigned long)db.err_line);
        ut_err(": *** ");
        ut_err(db.err);
        ut_err(".  Stop.\n");
        wc_exit(1);
    }

    struct make_io io;
    io.ctx = NULL;
    io.stat_fn = make_stat;
    io.run_fn = make_run_cmd;
    io.out_fn = make_out;
    io.err_fn = make_errout;
    io.dry_run = dry_run;

    int r = mk_run(&db, &io, goals, ngoals);
    wc_exit(r == MAKE_OK ? 0 : 1);
}
