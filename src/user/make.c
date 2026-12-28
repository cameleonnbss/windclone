/* WindClone — /bin/make: make (targets, prerequisites, variables, automatic
 * variables, .PHONY, pattern rules, functions, conditionals, include,
 * grouped targets, timestamp rebuilds).
 *
 *   make [-f FILE] [-n] [TARGET...]
 *
 * The parser and dependency graph live in src/user/make_core.h (shared with
 * tests/cxx/make_test.c).  This file supplies the VFS side: reading the
 * Makefile and included files, stat() timestamps (wc_stat), wildcard globs
 * through readdir, and running each recipe line through /bin/sh -c with
 * wc_spawn_args/wc_waitpid.  Exit status: 0 success, 1 build or syntax
 * error, 2 usage / Makefile not found.
 *
 * $(shell command) runs /bin/sh through make_shell(): the command is wrapped
 * in a brace group redirected to /tmp/.make-shell, the file is read into the
 * engine and removed; the exit status is returned to .SHELLSTATUS.  Limits:
 * Makefile up to 32 KiB, included files 4 KiB each, shell output 512 bytes,
 * one shell capture at a time (/tmp/.make-shell), see src/user/make_core.h
 * for the supported subset.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "make_core.h"

#define MAKE_FILE_MAX 32768
#define MAKE_GLOB_MAX 64

static char make_file_buf[MAKE_FILE_MAX + 1];

static int make_read(void *ctx, const char *path, char *buf, int cap, int *len)
{
    (void)ctx;
    long n = ut_read_file(path, buf, cap - 1);
    if (n < 0)
        return -1;
    buf[n] = '\0';
    *len = (int)n;
    return 0;
}

/* Expand one simple wildcard pattern: DIR/NAME (order sorted by name). */
static int make_glob(void *ctx, const char *pattern, char *out, int cap)
{
    (void)ctx;
    out[0] = '\0';
    const char *slash = NULL;
    for (int i = 0; pattern[i]; i++)
        if (pattern[i] == '/')
            slash = &pattern[i];
    char dir[UT_PATH_MAX];
    const char *base = pattern;
    int has_dir = 0;
    if (slash) {
        has_dir = 1;
        int dl = (int)(slash - pattern);
        if (dl == 0) {
            mk_copy(dir, (int)sizeof dir, "/");
        } else {
            if (dl >= (int)sizeof dir)
                return 0;
            for (int i = 0; i < dl; i++)
                dir[i] = pattern[i];
            dir[dl] = '\0';
        }
        base = slash + 1;
    } else {
        mk_copy(dir, (int)sizeof dir, ".");
    }
    if (*base == '\0')
        return 0;
    char prev[WC_NAME_MAX];
    int have_prev = 0;
    int first = 1;
    for (int count = 0; count < MAKE_GLOB_MAX; count++) {
        char best[WC_NAME_MAX];
        int found = 0;
        struct wc_dirent de;
        for (unsigned long i = 0; ; i++) {
            if (wc_readdir(dir, i, &de) != 0)
                break;
            if (de.name[0] == '\0' || wc_streq(de.name, ".") ||
                    wc_streq(de.name, ".."))
                continue;
            if (!mk_wild_match(base, de.name))
                continue;
            if (have_prev && mk_strcmp(de.name, prev) <= 0)
                continue;
            if (!found || mk_strcmp(de.name, best) < 0) {
                mk_copy(best, (int)sizeof best, de.name);
                found = 1;
            }
        }
        if (!found)
            break;
        mk_copy(prev, (int)sizeof prev, best);
        have_prev = 1;
        char item[UT_PATH_MAX];
        if (has_dir)
            ut_join(item, (int)sizeof item, dir, best);
        else
            mk_copy(item, (int)sizeof item, best);
        if (!first)
            mk_append(out, cap, " ");
        mk_append(out, cap, item);
        first = 0;
    }
    return 0;
}

/* Run one command, capture stdout through /tmp/.make-shell. */
static int make_shell(void *ctx, const char *cmd, char *out, int cap,
                      int *status)
{
    (void)ctx;
    const char *tmp = "/tmp/.make-shell";
    char wrapped[MK_CMD_MAX + 64];
    int n = 0;
    while (cmd[n] && n < MK_CMD_MAX - 1) {
        n++;
    }
    wrapped[0] = '\0';
    mk_append(wrapped, (int)sizeof wrapped, "{ ");
    mk_append_n(wrapped, (int)sizeof wrapped, cmd, n);
    mk_append(wrapped, (int)sizeof wrapped, "\n} > ");
    mk_append(wrapped, (int)sizeof wrapped, tmp);
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = (char *)"-c";
    av[2] = wrapped;
    av[3] = NULL;
    int st = 127;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid >= 0) {
        int code = 0;
        long r = wc_waitpid(pid, &code, 0);
        if (r < 0)
            st = 128;
        else if (code < 0)
            st = 128 + (-code);
        else
            st = code & 0xFF;
    }
    out[0] = '\0';
    long rn = ut_read_file(tmp, out, cap - 1);
    if (rn > 0)
        out[rn] = '\0';
    else
        out[0] = '\0';
    (void)wc_unlink(tmp);
    *status = st;
    return 0;
}

static const struct mk_host make_host = { NULL, make_read, make_glob, make_shell };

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
    int pr = mk_parse_host(&db, make_file_buf, (unsigned long)n, &make_host);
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
