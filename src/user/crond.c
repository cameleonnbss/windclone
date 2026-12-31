/* WindClone — crond: user-space cron daemon.
 *
 *   crond [-n] [-f]
 *
 * A normal ring-3 program (no kernel or scheduler changes): once a minute it
 * reads the CMOS clock (wc_rtc), reloads /etc/crontab, the named crontabs
 * in /etc/cron.d/NAME files and /var/spool/cron[/crontabs]/USER (parsed by src/user/cron_core.h), runs matching jobs
 * through /bin/sh -c and appends a timestamped line per job to /var/log/cron.
 * @reboot jobs run once when a source is first loaded.  A missing or invalid
 * crontab is logged once and retried every minute, so `crontab FILE` or a new
 * /etc/cron.d file can be installed while crond runs.
 *
 * Named crontabs (0.1.672): every regular file in /etc/cron.d whose name
 * matches cron_file_name_ok() ([A-Za-z0-9_-], no dot) is an independent
 * crontab with its own CRON_TZ; the job and error lines carry its source
 * label (cron.d/NAME), while /etc/crontab keeps the old unlabelled lines.
 * Each reload rescans the directory, so added, changed and removed files are
 * seen at the next minute without restarting crond.  Up to 8 files total
 * (/etc/crontab included).
 *
 *   -n   dry-run: log what would run, do not execute commands
 *   -f   foreground (accepted; crond is always foreground in this system)
 *
 * It sleeps through wc_sleep until the next minute boundary and never blocks
 * the scheduler; each command is waited for before moving on to the next job
 * (jobs run sequentially).  NAME=VALUE lines of each crontab are exported in
 * the environment of its jobs (then unset).  An unescaped `%` in a command
 * starts the stdin text, fed to the shell through /tmp/.cron-stdin.  Limits:
 * see src/user/cron_core.h (24 jobs, 16 environment variables, commands up
 * to 192 bytes, crontab up to 8 KiB per file); CRON_TZ selects a fixed offset
 * from the CMOS clock (UTC, UTC+N, UTC-N, GMT variants; optional :MM) or a
 * named zone with European summer time (0.1.673, see cron_core.h), applied to
 * the date and weekday before matching; the log keeps the CMOS time.  @reboot
 * sources already started are remembered in /var/lib/crond/bootseen (one source
 * label per line), so a restarted crond does not run them again until the
 * marker is removed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "account.h"
#include "cron_core.h"

#define CRON_PATH      "/etc/crontab"
#define CRON_DIR       "/etc/cron.d"
#define CRON_LOGFILE   "/var/log/cron"
#define CRON_FILE_MAX  8192
#define CRON_LINE_BUF  512
#define CRON_SRC_HIST  16
#define CRON_BOOT_MARKER "/var/lib/crond/bootseen"
#define CRON_BOOT_MAX   1024

static char cron_cfg[CRON_FILE_MAX + 1];
static int log_warned = 0;
static char last_err[CRON_ERR_MAX + 64];

/* Currently loaded tables: slot 0 may be /etc/crontab (source ""), the
 * following slots are /etc/cron.d files (source "cron.d/NAME"). */
static struct cron_table cron_tabs[CRON_MAX_FILES];
static char cron_srcs[CRON_MAX_FILES][CRON_SOURCE_MAX];
static char cron_users[CRON_MAX_FILES][WP_NAME_MAX];
static int cron_slot_count = 0;
#define CROND_SPOOL_DIR "/var/spool/cron/crontabs"
static char prev_srcs[CRON_SRC_HIST][CRON_SOURCE_MAX];
static int prev_src_count = 0;
static char boot_srcs[CRON_SRC_HIST][CRON_SOURCE_MAX];
static int boot_src_count = 0;
static char boot_mark[CRON_BOOT_MAX];
static int boot_mark_dirty = 0;

static void csrc_add(char arr[][CRON_SOURCE_MAX], int *n, const char *s);

static void boot_marker_load(void)
{
    boot_mark[0] = '\0';
    long n = ut_read_file(CRON_BOOT_MARKER, boot_mark, CRON_BOOT_MAX - 1);
    if (n <= 0)
        return;
    boot_mark[n] = '\0';
    /* Register each stored label as an already-seen source. */
    const char *p = boot_mark;
    while (*p) {
        const char *e = p;
        while (*e && *e != '\n' && *e != '\r')
            e++;
        int len = (int)(e - p);
        if (len > 0 && len < CRON_SOURCE_MAX) {
            char src[CRON_SOURCE_MAX];
            for (int i = 0; i < len; i++)
                src[i] = p[i];
            src[len] = '\0';
            if (cron_streq(src, "crontab"))
                src[0] = '\0';
            csrc_add(boot_srcs, &boot_src_count, src);
        }
        while (*e && *e != '\n')
            e++;
        if (*e == '\n')
            e++;
        if (e == p)
            break;
        p = e;
    }
}

static void boot_marker_save(void)
{
    if (!boot_mark_dirty)
        return;
    (void)ut_mkdir_p("/var/lib/crond");
    long fd = wc_open_flags(CRON_BOOT_MARKER,
                            WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        (void)ut_write_all(fd, boot_mark, (int)wc_strlen(boot_mark));
        wc_close(fd);
        boot_mark_dirty = 0;
        wc_disk_sync();
    }
}

static void ca(char *dst, int cap, const char *src)
{
    int n = 0;
    while (n < cap - 1 && dst[n])
        n++;
    int i = 0;
    while (src[i] && n < cap - 1)
        dst[n++] = src[i++];
    dst[n] = '\0';
}

static void ca_num(char *dst, int cap, unsigned long v, int width)
{
    char tmp[24];
    int n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < (int)sizeof tmp) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n < width && n < (int)sizeof tmp)
        tmp[n++] = '0';
    while (n > 0) {
        char s[2];
        s[0] = tmp[--n];
        s[1] = '\0';
        ca(dst, cap, s);
    }
}

static int norm_field(int v, int lo, int hi, int fallback)
{
    if (v < lo || v > hi)
        return fallback;
    return v;
}

static void cron_append_ts(char *b, int cap, const struct wc_rtc *t)
{
    int year = (t->year2 <= 69 ? 2000 : 1900) + t->year2;
    ca_num(b, cap, (unsigned long)year, 4);
    ca(b, cap, "-");
    ca_num(b, cap, (unsigned long)norm_field(t->month, 1, 12, 1), 2);
    ca(b, cap, "-");
    ca_num(b, cap, (unsigned long)norm_field(t->day, 1, 31, 1), 2);
    ca(b, cap, " ");
    ca_num(b, cap, (unsigned long)norm_field(t->hour, 0, 23, 0), 2);
    ca(b, cap, ":");
    ca_num(b, cap, (unsigned long)norm_field(t->minute, 0, 59, 0), 2);
    ca(b, cap, ":");
    ca_num(b, cap, (unsigned long)norm_field(t->second, 0, 59, 0), 2);
    ca(b, cap, " crond: ");
}

/* Write one full log line (already ending with '\n') to stdout and
 * /var/log/cron. */
static void cron_log(const char *line)
{
    int len = (int)wc_strlen(line);
    ut_write_all(STDOUT_FILENO, line, len);
    long fd = wc_open_flags(CRON_LOGFILE, WC_O_WRONLY | WC_O_CREAT |
                                         WC_O_APPEND);
    if (fd < 0) {
        (void)ut_mkdir_p("/var/log");
        fd = wc_open_flags(CRON_LOGFILE, WC_O_WRONLY | WC_O_CREAT |
                                         WC_O_APPEND);
    }
    if (fd < 0) {
        if (!log_warned) {
            log_warned = 1;
            ut_err("crond: cannot write /var/log/cron\n");
        }
        return;
    }
    (void)ut_write_all(fd, line, len);
    wc_close(fd);
}

/* Log one error message once (deduplicated until the message changes). */
static void report_err(const struct wc_rtc *t, const char *msg)
{
    if (cron_streq(msg, last_err))
        return;
    cron_copy(last_err, (int)sizeof last_err, msg);
    char line[CRON_LINE_BUF];
    line[0] = '\0';
    cron_append_ts(line, (int)sizeof line, t);
    ca(line, (int)sizeof line, msg);
    ca(line, (int)sizeof line, "\n");
    cron_log(line);
    ut_err("crond: ");
    ut_err(msg);
    ut_err("\n");
}

/* Active background jobs spawned by crond.  Each job runs through
 * /bin/sh -c in its own process; crond never blocks on a job and reaps
 * finished children between minute ticks. */
#define CRON_ACTIVE_MAX 8
struct cron_active {
    int used;
    long pid;
    char prefix[CRON_SOURCE_MAX + CRON_CMD_MAX + 40];
    char stdin_path[48];
};
static struct cron_active cron_active[CRON_ACTIVE_MAX];
static int cron_stdin_seq;

static void cron_prefix(char *out, int cap, const struct cron_job *j, int reboot)
{
    out[0] = '\0';
    if (j->source[0] != '\0') {
        ca(out, cap, j->source);
        ca(out, cap, ": ");
    }
    if (reboot)
        ca(out, cap, "@reboot ");
    ca(out, cap, "CMD ");
    ca(out, cap, j->command);
    if (j->cron_stdin[0] != '\0')
        ca(out, cap, " [stdin]");
}

static void cron_log_result(const struct wc_rtc *t, const char *prefix,
                            const char *verb, int value)
{
    char line[CRON_LINE_BUF];
    line[0] = '\0';
    cron_append_ts(line, (int)sizeof line, t);
    ca(line, (int)sizeof line, prefix);
    ca(line, (int)sizeof line, " -> ");
    ca(line, (int)sizeof line, verb);
    ca(line, (int)sizeof line, " ");
    ca_num(line, (int)sizeof line, (unsigned long)value, 1);
    ca(line, (int)sizeof line, "\n");
    cron_log(line);
}

static long shell_start(const struct cron_job *j, const char *user,
                        char *stdin_path, int stdout_cap)
{
    char copy[CRON_CMD_MAX + 96];
    copy[0] = '\0';
    stdin_path[0] = '\0';
    int has_stdin = j->cron_stdin[0] != '\0';
    if (has_stdin) {
        ca(stdin_path, stdout_cap, "/tmp/.cron-stdin-");
        ca_num(stdin_path, stdout_cap,
               (unsigned long)wc_getpid() * 131UL +
               (unsigned long)(cron_stdin_seq++), 1);
        long sf = wc_open_flags(stdin_path, WC_O_WRONLY | WC_O_CREAT |
                                            WC_O_TRUNC);
        if (sf < 0)
            return -1;
        int sl = (int)wc_strlen(j->cron_stdin);
        int wr = ut_write_all(sf, j->cron_stdin, sl);
        wc_close(sf);
        if (wr != 0) {
            wc_unlink(stdin_path);
            stdin_path[0] = '\0';
            return -1;
        }
        ca(copy, (int)sizeof copy, "{ ");
        ca(copy, (int)sizeof copy, j->command);
        ca(copy, (int)sizeof copy, "\n} < ");
        ca(copy, (int)sizeof copy, stdin_path);
    } else {
        ca(copy, (int)sizeof copy, j->command);
    }
    char *av[5];
    long pid;
    if (user != NULL && user[0] != '\0') {
        av[0] = (char *)"su";
        av[1] = (char *)user;
        av[2] = (char *)"-c";
        av[3] = copy;
        av[4] = NULL;
        pid = wc_spawn_args("/bin/su", 4, av);
    } else {
        av[0] = (char *)"sh";
        av[1] = (char *)"-c";
        av[2] = copy;
        av[3] = NULL;
        pid = wc_spawn_args("/bin/sh", 3, av);
    }
    if (pid < 0 && has_stdin) {
        wc_unlink(stdin_path);
        stdin_path[0] = '\0';
    }
    return pid;
}

static void cron_run_job(const struct wc_rtc *t, const struct cron_table *tab,
                         const struct cron_job *j, int reboot, int dry_run,
                         const char *user)
{
    char prefix[CRON_SOURCE_MAX + CRON_CMD_MAX + 40];
    cron_prefix(prefix, (int)sizeof prefix, j, reboot);
    if (dry_run) {
        char line[CRON_LINE_BUF];
        line[0] = '\0';
        cron_append_ts(line, (int)sizeof line, t);
        ca(line, (int)sizeof line, prefix);
        ca(line, (int)sizeof line, " -> dry-run\n");
        cron_log(line);
        return;
    }
    /* crontab NAME=VALUE lines are exported to the job environment. */
    for (int e = 0; e < tab->env_count; e++)
        (void)wc_setenv(tab->env[e].name, tab->env[e].value);
    char stdin_path[48];
    long pid = shell_start(j, user, stdin_path, (int)sizeof stdin_path);
    for (int e = 0; e < tab->env_count; e++)
        (void)wc_setenv(tab->env[e].name, 0);
    if (pid < 0) {
        cron_log_result(t, prefix, "exit", 127);
        return;
    }
    int slot = -1;
    for (int i = 0; i < CRON_ACTIVE_MAX; i++)
        if (!cron_active[i].used) { slot = i; break; }
    if (slot < 0) {
        int code = 0;
        long r;
        do { r = wc_waitpid(pid, &code, 0); } while (r == WC_EAGAIN);
        if (stdin_path[0] != '\0')
            wc_unlink(stdin_path);
        int rc = (r < 0) ? 127 : (code < 0 ? 128 + (-code) : (code & 0xFF));
        cron_log_result(t, prefix, "exit", rc);
        return;
    }
    struct cron_active *a = &cron_active[slot];
    a->used = 1;
    a->pid = pid;
    cron_copy(a->prefix, (int)sizeof a->prefix, prefix);
    cron_copy(a->stdin_path, (int)sizeof a->stdin_path, stdin_path);
    cron_log_result(t, prefix, "started", (int)pid);
}

/* Reap finished background jobs and log their exit status. */
static void cron_reap(void)
{
    for (;;) {
        int code = 0;
        long r = wc_waitpid(-1, &code, WC_WNOHANG);
        if (r <= 0)
            break;
        int found = -1;
        for (int i = 0; i < CRON_ACTIVE_MAX; i++)
            if (cron_active[i].used && cron_active[i].pid == (long)r) {
                found = i;
                break;
            }
        if (found < 0)
            continue;
        struct cron_active *a = &cron_active[found];
        int rc = code < 0 ? 128 + (-code) : (code & 0xFF);
        struct wc_rtc now;
        if (wc_rtc(&now) != 0) {
            for (unsigned k = 0; k < sizeof now; k++)
                ((char *)&now)[k] = 0;
        }
        cron_log_result(&now, a->prefix, "exit", rc);
        if (a->stdin_path[0] != '\0')
            wc_unlink(a->stdin_path);
        a->used = 0;
        a->pid = 0;
        a->stdin_path[0] = '\0';
    }
}

static int csrc_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int csrc_in(char arr[][CRON_SOURCE_MAX], int n, const char *s)
{
    for (int i = 0; i < n; i++)
        if (cron_streq(arr[i], s))
            return 1;
    return 0;
}

static void csrc_add(char arr[][CRON_SOURCE_MAX], int *n, const char *s)
{
    if (*n >= CRON_SRC_HIST || csrc_in(arr, *n, s))
        return;
    cron_copy(arr[*n], CRON_SOURCE_MAX, s);
    (*n)++;
}

/* Read and parse one crontab file into cron_tabs[slot].  Returns 1 when the
 * table is valid, 0 otherwise (errors logged once with the source label). */
static int load_one(int slot, const char *path, const char *src,
                    const struct wc_rtc *t)
{
    const char *label = src[0] != '\0' ? src : "crontab";
    long n = ut_read_file(path, cron_cfg, CRON_FILE_MAX);
    if (n < 0) {
        if (src[0] == '\0')
            report_err(t, "cannot read /etc/crontab");
        return 0;
    }
    char msg[CRON_ERR_MAX + 64];
    msg[0] = '\0';
    if (n >= CRON_FILE_MAX) {
        cron_copy(msg, (int)sizeof msg, label);
        ca(msg, (int)sizeof msg, " larger than 8192 bytes");
        report_err(t, msg);
        return 0;
    }
    if (cron_parse_src(cron_cfg, (unsigned long)n, &cron_tabs[slot], src)
            != 0) {
        cron_copy(msg, (int)sizeof msg, label);
        ca(msg, (int)sizeof msg, " line ");
        ca_num(msg, (int)sizeof msg,
               (unsigned long)cron_tabs[slot].err_line, 1);
        ca(msg, (int)sizeof msg, ": ");
        ca(msg, (int)sizeof msg, cron_tabs[slot].err);
        report_err(t, msg);
        return 0;
    }
    cron_copy(cron_srcs[slot], CRON_SOURCE_MAX, src);
    return 1;
}

void _start(int argc, char **argv)
{
    int dry_run = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-n")) {
            dry_run = 1;
        } else if (wc_streq(a, "-f")) {
            /* foreground: the only mode this system runs */
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            wc_puts("usage: crond [-n] [-f]\n"
                    "  reads /etc/crontab and /etc/cron.d/* once a minute,\n"
                    "  runs jobs via /bin/sh -c, logs to /var/log/cron;\n"
                    "  -n logs without executing\n");
            wc_exit(0);
        } else {
            ut_err("crond: invalid option '");
            ut_err(a);
            ut_err("'\n");
            wc_exit(2);
        }
    }

    boot_marker_load();
    int last_key = -1;

    for (;;) {
        cron_reap();
        struct wc_rtc t;
        if (wc_rtc(&t) != 0) {
            ut_err("crond: no clock (RTC unavailable)\n");
            wc_exit(1);
        }
        int year = (t.year2 <= 69 ? 2000 : 1900) + t.year2;
        int mon = norm_field(t.month, 1, 12, 1);
        int day = norm_field(t.day, 1, 31, 1);
        int hour = norm_field(t.hour, 0, 23, 0);
        int minute = norm_field(t.minute, 0, 59, 0);
        int second = norm_field(t.second, 0, 59, 0);
        int key = (int)(year * 100000000L + (long)mon * 1000000L +
                        (long)day * 10000L + (long)hour * 100L + minute);

        if (key != last_key) {
            last_key = key;
            int nslots = 0;

            for (int lu = 0; lu < CRON_MAX_FILES; lu++)
                cron_users[lu][0] = '\0';
            /* /etc/crontab (unlabelled source) */
            if (load_one(nslots, CRON_PATH, "", &t))
                nslots++;

            /* /etc/cron.d entries sorted by name, independent CRON_TZ per file */
            char names[CRON_MAX_FILES][CRON_SOURCE_MAX];
            int nn = 0;
            struct wc_dirent de;
            for (unsigned long i = 0; ; i++) {
                if (wc_readdir(CRON_DIR, i, &de) != 0)
                    break;
                if (!cron_file_name_ok(de.name))
                    continue;
                if (nn < CRON_MAX_FILES) {
                    int pos = nn;
                    int dup = 0;
                    for (int k = 0; k < nn; k++) {
                        int c = csrc_cmp(de.name, names[k]);
                        if (c == 0) {
                            dup = 1;
                            break;
                        }
                        if (c < 0) {
                            pos = k;
                            break;
                        }
                    }
                    if (!dup) {
                        for (int k = nn; k > pos; k--)
                            cron_copy(names[k], CRON_SOURCE_MAX, names[k - 1]);
                        cron_copy(names[pos], CRON_SOURCE_MAX, de.name);
                        nn++;
                    }
                }
            }
            for (int k = 0; k < nn; k++) {
                if (nslots >= CRON_MAX_FILES) {
                    report_err(&t, "too many cron.d files (8 files max)");
                    break;
                }
                char path[sizeof CRON_DIR + CRON_SOURCE_MAX + 2];
                char src[CRON_SOURCE_MAX];
                path[0] = '\0';
                ca(path, (int)sizeof path, CRON_DIR);
                ca(path, (int)sizeof path, "/");
                ca(path, (int)sizeof path, names[k]);
                cron_copy(src, (int)sizeof src, "cron.d/");
                ca(src, (int)sizeof src, names[k]);
                if (load_one(nslots, path, src, &t))
                    nslots++;
            }
            /* Per-user crontabs in /var/spool/cron/crontabs/USER. */
            {
                static char pwb[ACCOUNT_BUF_MAX];
                account_read_users(pwb, (int)sizeof pwb);
                char unames[CRON_MAX_FILES][WP_NAME_MAX];
                int un = 0;
                struct wc_dirent ude;
                for (unsigned long i = 0; ; i++) {
                    if (wc_readdir(CROND_SPOOL_DIR, i, &ude) != 0)
                        break;
                    if (!cron_file_name_ok(ude.name))
                        continue;
                    if (un < CRON_MAX_FILES) {
                        int pos = un;
                        int dup = 0;
                        for (int k = 0; k < un; k++) {
                            int c = csrc_cmp(ude.name, unames[k]);
                            if (c == 0) { dup = 1; break; }
                            if (c < 0) { pos = k; break; }
                        }
                        if (!dup) {
                            for (int k = un; k > pos; k--)
                                cron_copy(unames[k], WP_NAME_MAX, unames[k - 1]);
                            cron_copy(unames[pos], WP_NAME_MAX, ude.name);
                            un++;
                        }
                    }
                }
                for (int k = 0; k < un; k++) {
                    if (nslots >= CRON_MAX_FILES) {
                        report_err(&t, "too many crontabs (8 files max)");
                        break;
                    }
                    struct wp_user wu;
                    if (!wp_find_user_name(pwb, unames[k], &wu))
                        continue;
                    char path[sizeof CROND_SPOOL_DIR + WP_NAME_MAX + 2];
                    char src[CRON_SOURCE_MAX];
                    path[0] = '\0';
                    ca(path, (int)sizeof path, CROND_SPOOL_DIR);
                    ca(path, (int)sizeof path, "/");
                    ca(path, (int)sizeof path, unames[k]);
                    cron_copy(src, CRON_SOURCE_MAX, "user/");
                    ca(src, CRON_SOURCE_MAX, unames[k]);
                    if (load_one(nslots, path, src, &t)) {
                        cron_copy(cron_users[nslots], WP_NAME_MAX, unames[k]);
                        nslots++;
                    }
                }
            }
            /* Also accept flat /var/spool/cron/NAME files (in addition to
             * the /var/spool/cron/crontabs subdirectory). */
            {
                static const char *flat = "/var/spool/cron";
                static char pwb2[ACCOUNT_BUF_MAX];
                account_read_users(pwb2, (int)sizeof pwb2);
                struct wc_dirent fde;
                for (unsigned long i = 0; ; i++) {
                    if (wc_readdir(flat, i, &fde) != 0)
                        break;
                    if (wc_streq(fde.name, "crontabs") || !cron_file_name_ok(fde.name))
                        continue;
                    if (nslots >= CRON_MAX_FILES) {
                        report_err(&t, "too many crontabs (8 files max)");
                        break;
                    }
                    struct wp_user wu;
                    if (!wp_find_user_name(pwb2, fde.name, &wu))
                        continue;
                    char path[sizeof CRON_DIR + WP_NAME_MAX + 2];
                    char src[CRON_SOURCE_MAX];
                    path[0] = '\0';
                    ca(path, (int)sizeof path, flat);
                    ca(path, (int)sizeof path, "/");
                    ca(path, (int)sizeof path, fde.name);
                    cron_copy(src, CRON_SOURCE_MAX, "user/");
                    ca(src, CRON_SOURCE_MAX, fde.name);
                    if (load_one(nslots, path, src, &t)) {
                        cron_copy(cron_users[nslots], WP_NAME_MAX, fde.name);
                        nslots++;
                    }
                }
            }
            cron_slot_count = nslots;

            /* Load transitions and @reboot (once per source name). */
            for (int s = 0; s < cron_slot_count; s++) {
                const char *src = cron_srcs[s];
                const char *label = src[0] != '\0' ? src : "crontab";
                if (!csrc_in(prev_srcs, prev_src_count, src)) {
                    char line[CRON_LINE_BUF];
                    line[0] = '\0';
                    cron_append_ts(line, (int)sizeof line, &t);
                    ca(line, (int)sizeof line, label);
                    ca(line, (int)sizeof line, " loaded (");
                    ca_num(line, (int)sizeof line,
                           (unsigned long)cron_tabs[s].count, 1);
                    ca(line, (int)sizeof line, " jobs)\n");
                    cron_log(line);
                    csrc_add(prev_srcs, &prev_src_count, src);
                }
                if (!csrc_in(boot_srcs, boot_src_count, src)) {
                    csrc_add(boot_srcs, &boot_src_count, src);
                    for (int j = 0; j < cron_tabs[s].count; j++) {
                        if (cron_job_reboot(&cron_tabs[s].jobs[j]))
                            cron_run_job(&t, &cron_tabs[s],
                                         &cron_tabs[s].jobs[j], 1, dry_run,
                                         cron_users[s]);
                    }
                    if (!dry_run) {
                        cron_boot_mark_add(boot_mark, CRON_BOOT_MAX, src);
                        boot_mark_dirty = 1;
                        boot_marker_save();
                    }
                }
            }
            /* Sources that vanished are no longer "currently loaded" (a later
             * reappearance logs loaded again, without a second @reboot). */
            int still = 0;
            for (int p = 0; p < prev_src_count; p++) {
                int alive = 0;
                for (int s = 0; s < cron_slot_count; s++)
                    if (cron_streq(cron_srcs[s], prev_srcs[p]))
                        alive = 1;
                if (alive) {
                    if (still != p)
                        cron_copy(prev_srcs[still], CRON_SOURCE_MAX,
                                  prev_srcs[p]);
                    still++;
                }
            }
            prev_src_count = still;

            for (int s = 0; s < cron_slot_count; s++) {
                struct cron_table *tab = &cron_tabs[s];
                if (tab->count == 0)
                    continue;
                int ey = year, emon = mon, eday = day;
                int ehour = hour, emin = minute;
                int off = cron_tz_offset_at_table(tab, year, mon, day,
                                                  hour, minute);
                if (off != 0)
                    cron_shift_minutes(year, mon, day, hour, minute, off,
                                       &ey, &emon, &eday, &ehour, &emin);
                int wd = cron_weekday(eday, emon, ey);
                if (wd < 0)
                    wd = 0;
                for (int j = 0; j < tab->count; j++) {
                    if (tab->jobs[j].reboot)
                        continue;
                    if (cron_job_match(&tab->jobs[j], emin, ehour, eday,
                                       emon, wd))
                        cron_run_job(&t, tab, &tab->jobs[j], 0, dry_run,
                                     cron_users[s]);
                }
            }
        }

        unsigned long ms = (unsigned long)(60 - second) * 1000UL;
        if (ms == 0 || ms > 60000UL)
            ms = 60000UL;
        while (ms > 0) {
            unsigned long step = ms > 1000UL ? 1000UL : ms;
            (void)wc_sleep(step);
            ms -= step;
            cron_reap();
        }
    }
}
