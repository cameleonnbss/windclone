/* WindClone — /bin/make: make (targets, prerequisites, variables, automatic
 * variables, .PHONY, pattern rules, functions, conditionals, include,
 * grouped targets, timestamp rebuilds).
 *
 *   make [-f FILE] [-n] [-j N] [-k] [TARGET...]
 *
 * The parser and dependency graph live in src/user/make_core.h (shared with
 * tests/cxx/make_test.c).  This file supplies the VFS side: reading the
 * Makefile and included files, stat() timestamps (wc_stat), wildcard globs
 * through readdir, and running each recipe line through /bin/sh -c with
 * wc_spawn_args/wc_waitpid.  Exit status: 0 success, 1 build or syntax
 * error, 2 usage / Makefile not found.
 *
 * -j N (1..8, default 1) runs independent targets in parallel through the
 * async scheduler of make_core.h: each job redirects stdout and stderr to
 * /tmp/.make-jobSLOT, a finished job is reaped with wc_wait, and the core
 * flushes the target output block when the target completes.  On the first
 * error without -k the running children are killed with SIGKILL and reaped.
 * -k keeps going with independent targets while dependants fail.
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

/* Async job slots and shared job tokens (-j N, -k, recursive make). */
struct make_jobs {
    long pids[MK_MAX_JOBS];
    char pool[64];          /* jobserver directory, empty when serial */
    int tokens;             /* tokens in the shared pool (parent budget) */
    int held[MK_MAX_JOBS];  /* token indices acquired by this make */
    int nheld;
    int owner;              /* 1 when this make created the pool */
};

static void make_token_path(struct make_jobs *js, int idx, char *out, int cap)
{
    out[0] = '\0';
    mk_append(out, cap, js->pool);
    mk_append(out, cap, "/t");
    mk_append_num(out, cap, idx);
}

/* A token carries the pid of the make process that holds it (0.1.676).  If
 * that process no longer has a /proc entry (killed by SIGKILL and not yet
 * cleaned), the token is stale and can be removed and taken. */
static long long make_epoch_now(void)
{
    struct wc_rtc r;
    if (wc_rtc(&r) != 0)
        return 0;
    int y = r.year2 < 70 ? 2000 + r.year2 : 1900 + r.year2;
    int m = r.month, d = r.day;
    if (m <= 2) {
        y--;
        m += 12;
    }
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (m - 3) + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400LL + r.hour * 3600LL + r.minute * 60LL + r.second;
}

static int make_token_stale(const char *path)
{
    int pid = 0;
    int any = 0;
    char buf[32];
    long n = ut_read_file(path, buf, (int)sizeof buf - 1);
    if (n > 0) {
        buf[n] = '\0';
        for (int i = 0; i < n; i++) {
            if (buf[i] < '0' || buf[i] > '9')
                break;
            pid = pid * 10 + (buf[i] - '0');
            any = 1;
        }
    }
    if (any && pid > 0) {
        char ppath[32];
        ppath[0] = '\0';
        mk_append(ppath, (int)sizeof ppath, "/proc/");
        mk_append_num(ppath, (int)sizeof ppath, pid);
        struct wc_stat pst;
        if (wc_stat(ppath, &pst) != 0)
            return 1;
    }
    struct wc_stat st;
    if (wc_stat(path, &st) == 0 && mk_token_expired((long long)st.mtime,
                                                     make_epoch_now()))
        return 1;
    return 0;
}

static int make_token_acquire(void *ctx)
{
    struct make_jobs *js = (struct make_jobs *)ctx;
    if (!js->pool[0])
        return 0;
    for (int i = 0; i < js->tokens; i++) {
        char path[80];
        make_token_path(js, i, path, (int)sizeof path);
        for (int attempt = 0; attempt < 2; attempt++) {
            long fd = wc_open_flags(path,
                                    WC_O_WRONLY | WC_O_CREAT | WC_O_EXCL);
            if (fd >= 0) {
                char pb[24];
                pb[0] = '\0';
                mk_append_num(pb, (int)sizeof pb,
                              (int)(wc_getpid() & 0x7fffffff));
                long len = 0;
                while (pb[len])
                    len++;
                (void)wc_write(fd, pb, (unsigned long)len);
                wc_close(fd);
                if (js->nheld < MK_MAX_JOBS)
                    js->held[js->nheld++] = i;
                return 0;
            }
            if (attempt == 0 && make_token_stale(path))
                (void)wc_unlink(path);
            else
                break;
        }
    }
    return 1; /* all tokens held by other make processes */
}

static void make_token_release(void *ctx)
{
    struct make_jobs *js = (struct make_jobs *)ctx;
    if (!js->pool[0] || js->nheld <= 0)
        return;
    int idx = js->held[--js->nheld];
    char path[80];
    make_token_path(js, idx, path, (int)sizeof path);
    (void)wc_unlink(path);
}

static void make_idle(void *ctx)
{
    (void)ctx;
    (void)wc_sleep(10);
}

static void make_pool_cleanup(struct make_jobs *js)
{
    if (!js->pool[0])
        return;
    for (int i = 0; i < js->tokens; i++) {
        char path[80];
        make_token_path(js, i, path, (int)sizeof path);
        (void)wc_unlink(path);
    }
    if (js->owner)
        (void)wc_rmdir(js->pool);
    js->pool[0] = '\0';
}

static int make_pool_create(struct make_jobs *js, int jobs)
{
    long pid = wc_getpid();
    for (int try = 0; try < 4; try++) {
        js->pool[0] = '\0';
        mk_append(js->pool, (int)sizeof js->pool, "/tmp/.make-js-");
        mk_append_num(js->pool, (int)sizeof js->pool, (int)(pid & 0x7fffffff));
        if (try > 0) {
            mk_append(js->pool, (int)sizeof js->pool, "-");
            mk_append_num(js->pool, (int)sizeof js->pool, try);
        }
        if (wc_mkdir(js->pool, 0700) == 0) {
            js->tokens = jobs;
            js->owner = 1;
            js->nheld = 0;
            return 0;
        }
        if (try == 0) {
            /* Same pid path: a leftover pool from an earlier make whose pid
             * was reused after SIGKILL.  It cannot belong to this process,
             * which has not created any pool yet. */
            for (int i = 0; i < MK_MAX_JOBS; i++) {
                char path[80];
                make_token_path(js, i, path, (int)sizeof path);
                (void)wc_unlink(path);
            }
            (void)wc_rmdir(js->pool);
            if (wc_mkdir(js->pool, 0700) == 0) {
                js->tokens = jobs;
                js->owner = 1;
                js->nheld = 0;
                return 0;
            }
        }
    }
    js->pool[0] = '\0';
    return -1;
}

static void job_path(int slot, char *out, int cap)
{
    out[0] = '\0';
    mk_append(out, cap, "/tmp/.make-job");
    char d[3];
    d[0] = (char)('0' + slot % 10);
    d[1] = '\0';
    mk_append(out, cap, d);
}

static int make_job_start(void *ctx, int slot, const char *cmd,
                          const char *target)
{
    (void)target;
    struct make_jobs *js = (struct make_jobs *)ctx;
    if (slot < 0 || slot >= MK_MAX_JOBS)
        return -1;
    char path[32];
    job_path(slot, path, (int)sizeof path);
    char wrapped[MK_CMD_MAX + 80];
    wrapped[0] = '\0';
    mk_append(wrapped, (int)sizeof wrapped, "{ ");
    mk_append(wrapped, (int)sizeof wrapped, cmd);
    mk_append(wrapped, (int)sizeof wrapped, "\n} > ");
    mk_append(wrapped, (int)sizeof wrapped, path);
    mk_append(wrapped, (int)sizeof wrapped, " 2>&1");
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = (char *)"-c";
    av[2] = wrapped;
    av[3] = NULL;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid < 0)
        return -1;
    js->pids[slot] = pid;
    return 0;
}

static int make_job_wait(void *ctx, int *slot_out, int *status_out,
                         char *out, int cap)
{
    struct make_jobs *js = (struct make_jobs *)ctx;
    int code = 0;
    long pid = wc_wait(&code);
    if (pid < 0)
        return -1;
    int slot = -1;
    for (int s = 0; s < MK_MAX_JOBS; s++)
        if (js->pids[s] == pid) {
            slot = s;
            break;
        }
    if (slot < 0)
        return -1;
    js->pids[slot] = 0;
    if (code < 0)
        *status_out = 128 + (-code);
    else
        *status_out = code & 0xFF;
    char path[32];
    job_path(slot, path, (int)sizeof path);
    long n = ut_read_file(path, out, cap - 1);
    if (n > 0)
        out[n] = '\0';
    else
        out[0] = '\0';
    (void)wc_unlink(path);
    *slot_out = slot;
    return 0;
}

static void make_job_abort(void *ctx)
{
    struct make_jobs *js = (struct make_jobs *)ctx;
    for (int s = 0; s < MK_MAX_JOBS; s++) {
        if (js->pids[s] <= 0)
            continue;
        (void)wc_kill(js->pids[s], 9);
        int code = 0;
        (void)wc_waitpid(js->pids[s], &code, 0);
        js->pids[s] = 0;
        char path[32];
        job_path(s, path, (int)sizeof path);
        (void)wc_unlink(path);
    }
}

static int make_num(const char *s)
{
    int n = 0;
    if (!s || *s == '\0')
        return -1;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        if (n < 1000)
            n = n * 10 + (s[i] - '0');
    }
    return n;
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
    int silent = 0;
    int jobs = 1;
    int jobs_set = 0;
    int keep_going = 0;
    const char *goals[MK_MAX_TARGETS];
    int ngoals = 0;
    static char cmdvars[MK_MAX_VARS][2][MK_VAL_MAX];
    int ncmdvars = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) {
            for (int k = i + 1; k < argc && ngoals < MK_MAX_TARGETS; k++)
                goals[ngoals++] = argv[k];
            break;
        }
        if (wc_streq(a, "--help") || wc_streq(a, "-h")) {
            wc_puts(                    "usage: make [-f FILE] [-n] [-s] [-j N] [-k] [TARGET...]\n"
                    "  -f FILE  read FILE instead of Makefile\n"
                    "  -n       print commands without running them\n"
                    "  -s       do not echo recipe commands\n"
                    "  -j N     run up to N independent targets in parallel (1-8)\n"
                    "  -k       keep going with independent targets after an error\n");
            wc_exit(0);
        }
        if (a[0] == '-' && a[1] != '\0') {
            for (int k = 1; a[k] != '\0'; k++) {
                char c = a[k];
                if (c == 'n') {
                    dry_run = 1;
                } else if (c == 's') {
                    silent = 1;
                } else if (c == 'k') {
                    keep_going = 1;
                } else if (c == 'j') {
                    const char *val = a[k + 1] != '\0' ? &a[k + 1] : NULL;
                    if (val == NULL && i + 1 < argc && argv[i + 1][0] >= '0' &&
                            argv[i + 1][0] <= '9')
                        val = argv[++i];
                    if (val == NULL) {
                        jobs = 4;
                    } else {
                        int jn = make_num(val);
                        if (jn < 1) {
                            ut_err("make: invalid job count '\n");
                            ut_err(val);
                            ut_err("'\n");
                            wc_exit(2);
                        }
                        jobs = jn > MK_MAX_JOBS ? MK_MAX_JOBS : jn;
                    }
                    jobs_set = 1;
                    break;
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
        {
            const char *eq = NULL;
            for (const char *q = a; *q != '\0'; q++)
                if (*q == '=') { eq = q; break; }
            if (eq != NULL && eq != a) {
                int namelen = (int)(eq - a);
                if (ncmdvars < MK_MAX_VARS && namelen < MK_VAL_MAX &&
                    namelen < 32) {
                    for (int k = 0; k < namelen; k++)
                        cmdvars[ncmdvars][0][k] = a[k];
                    cmdvars[ncmdvars][0][namelen] = '\0';
                    int vn = 0;
                    const char *vp = eq + 1;
                    while (vp[vn] != '\0' && vn < MK_VAL_MAX - 1) {
                        cmdvars[ncmdvars][1][vn] = vp[vn];
                        vn++;
                    }
                    cmdvars[ncmdvars][1][vn] = '\0';
                    ncmdvars++;
                    continue;
                }
            }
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
    if (pr == MAKE_OK) {
        /* Environment variables not set by the makefile keep origin
         * "environment"; command-line NAME=VALUE wins over the makefile. */
        char eline[256];
        for (int ei = 0; ei < 128; ei++) {
            if (wc_getenv_at(ei, eline, (unsigned long)sizeof eline) != 0)
                break;
            const char *eq = NULL;
            for (const char *q = eline; *q != '\0'; q++)
                if (*q == '=') { eq = q; break; }
            if (eq == NULL || eq == eline || (int)(eq - eline) >= 31)
                continue;
            char ename[32];
            int en = (int)(eq - eline);
            for (int k = 0; k < en; k++)
                ename[k] = eline[k];
            ename[en] = '\0';
            if (wc_streq(ename, "MAKEFLAGS"))
                continue;
            if (mk_find_var(&db, ename) == NULL)
                mk_set_var_origin(&db, ename, eq + 1, 1, MK_ORIGIN_ENV);
        }
        for (int ci = 0; ci < ncmdvars; ci++)
            mk_set_var_origin(&db, cmdvars[ci][0], cmdvars[ci][1], 0,
                              MK_ORIGIN_CMDLINE);
    }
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

    static struct make_jobs jobs_ctx;
    for (int s = 0; s < MK_MAX_JOBS; s++)
        jobs_ctx.pids[s] = 0;
    jobs_ctx.pool[0] = '\0';
    jobs_ctx.tokens = 0;
    jobs_ctx.nheld = 0;
    jobs_ctx.owner = 0;
    int eff_jobs = jobs;

    /* Recursive make budget: inherit the parent jobserver from MAKEFLAGS when
     * it points to an existing pool; otherwise create a pool for -j > 1. */
    char flags[256];
    int env_jobs = 0;
    int env_flags = 0;
    char env_pool[64];
    env_pool[0] = '\0';
    if (wc_getenv("MAKEFLAGS", flags, (unsigned long)sizeof flags) == 0) {
        (void)mk_makeflags_parse(flags, &env_jobs, env_pool,
                                 (int)sizeof env_pool, &env_flags);
        if (env_flags & MK_FLAG_KEEP)
            keep_going = 1;
        if (env_flags & MK_FLAG_DRY)
            dry_run = 1;
        if (env_flags & MK_FLAG_SILENT)
            silent = 1;
    }
    struct wc_stat jst;
    int env_ok = env_jobs >= 2 && env_pool[0] &&
                 wc_stat(env_pool, &jst) == 0;
    if (env_ok) {
        int plen = 0;
        while (env_pool[plen] && plen < (int)sizeof jobs_ctx.pool - 1) {
            jobs_ctx.pool[plen] = env_pool[plen];
            plen++;
        }
        jobs_ctx.pool[plen] = '\0';
        jobs_ctx.tokens = env_jobs > MK_MAX_JOBS ? MK_MAX_JOBS : env_jobs;
        jobs_ctx.owner = 0;
        eff_jobs = mk_inherit_jobs(env_jobs, jobs, jobs_set);
        if (eff_jobs > MK_MAX_JOBS)
            eff_jobs = MK_MAX_JOBS;
    } else if (jobs > 1 && !dry_run) {
        if (make_pool_create(&jobs_ctx, jobs) != 0)
            eff_jobs = jobs; /* no pool: still local worker limit */
        else
            eff_jobs = jobs;
    }
    int all_flags = (keep_going ? MK_FLAG_KEEP : 0) |
                    (dry_run ? MK_FLAG_DRY : 0) |
                    (silent ? MK_FLAG_SILENT : 0);
    char export_flags[256];
    export_flags[0] = '\0';
    if (jobs_ctx.pool[0] || all_flags) {
        mk_makeflags_put(export_flags, (int)sizeof export_flags,
                         jobs_ctx.tokens, jobs_ctx.pool, all_flags);
        (void)wc_setenv("MAKEFLAGS", export_flags);
    }

    struct make_io io;
    io.ctx = &jobs_ctx;
    io.stat_fn = make_stat;
    io.run_fn = make_run_cmd;
    io.out_fn = make_out;
    io.err_fn = make_errout;
    io.dry_run = dry_run;
    io.silent = silent;
    io.job_limit = eff_jobs;
    io.keep_going = keep_going;
    io.job_start_fn = make_job_start;
    io.job_wait_fn = make_job_wait;
    io.job_abort_fn = make_job_abort;
    if (jobs_ctx.pool[0]) {
        io.token_acquire_fn = make_token_acquire;
        io.token_release_fn = make_token_release;
        io.idle_fn = make_idle;
    }

    int r = mk_run(&db, &io, goals, ngoals);
    make_pool_cleanup(&jobs_ctx);
    wc_exit(r == MAKE_OK ? 0 : 1);
}
