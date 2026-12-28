/* WindClone — crond: user-space cron daemon.
 *
 *   crond [-n] [-f]
 *
 * A normal ring-3 program (no kernel or scheduler changes): once a minute it
 * reads the CMOS clock (wc_rtc), reloads /etc/crontab (parsed by
 * src/user/cron_core.h), runs matching jobs through /bin/sh -c and appends a
 * timestamped line per job to /var/log/cron.  @reboot jobs run when a valid
 * crontab is first loaded.  A missing or invalid crontab is logged once and
 * retried every minute, so `crontab FILE` can be installed while crond runs.
 *
 *   -n   dry-run: log what would run, do not execute commands
 *   -f   foreground (accepted; crond is always foreground in this system)
 *
 * It sleeps through wc_sleep until the next minute boundary and never blocks
 * the scheduler; each command is waited for before moving on to the next job
 * (jobs run sequentially).  NAME=VALUE lines of the crontab are exported in
 * the environment of each job (then unset).  An unescaped `%` in a command
 * starts the stdin text, fed to the shell through /tmp/.cron-stdin.  Limits:
 * see src/user/cron_core.h (24 jobs, 16 environment variables, commands up
 * to 192 bytes, crontab up to 8 KiB).  CRON_TZ selects a fixed offset from
 * the CMOS clock (UTC, UTC+N, UTC-N, GMT variants; optional :MM) applied to
 * the date and weekday before matching; the log keeps the CMOS time.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "cron_core.h"

#define CRON_PATH      "/etc/crontab"
#define CRON_LOGFILE   "/var/log/cron"
#define CRON_FILE_MAX  8192
#define CRON_LINE_BUF  512

static char cron_cfg[CRON_FILE_MAX + 1];
static int log_warned = 0;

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

/* Run one job command through /bin/sh -c.  When the crontab command had an
 * unescaped %, the stdin text was stored in cron_stdin: it is written to a
 * temporary file and the command runs inside a brace group redirected from
 * that file, so every line of the command sees the same stdin. */
static int shell_run(const struct cron_job *j)
{
    char copy[CRON_CMD_MAX + 64];
    const char *stdin_path = "/tmp/.cron-stdin";
    int has_stdin = j->cron_stdin[0] != '\0';
    if (has_stdin) {
        long sf = wc_open_flags(stdin_path, WC_O_WRONLY | WC_O_CREAT |
                                             WC_O_TRUNC);
        if (sf < 0)
            return 127;
        int sl = (int)wc_strlen(j->cron_stdin);
        int wr = ut_write_all(sf, j->cron_stdin, sl);
        wc_close(sf);
        if (wr != 0) {
            wc_unlink(stdin_path);
            return 127;
        }
        ca(copy, (int)sizeof copy, "{ ");
        ca(copy, (int)sizeof copy, j->command);
        ca(copy, (int)sizeof copy, "\n} < ");
        ca(copy, (int)sizeof copy, stdin_path);
    } else {
        ca(copy, (int)sizeof copy, j->command);
    }
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = (char *)"-c";
    av[2] = copy;
    av[3] = NULL;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid < 0) {
        if (has_stdin)
            wc_unlink(stdin_path);
        return 127;
    }
    int code = 0;
    long r = wc_waitpid(pid, &code, 0);
    if (has_stdin)
        wc_unlink(stdin_path);
    if (r < 0)
        return 128;
    if (code < 0)
        return 128 + (-code);
    return code & 0xFF;
}

static void cron_run_job(const struct wc_rtc *t, const struct cron_table *tab,
                         const struct cron_job *j, int reboot, int dry_run)
{
    int code = 0;
    /* crontab NAME=VALUE lines are exported to the job environment. */
    for (int e = 0; e < tab->env_count; e++)
        (void)wc_setenv(tab->env[e].name, tab->env[e].value);
    if (!dry_run)
        code = shell_run(j);
    for (int e = 0; e < tab->env_count; e++)
        (void)wc_setenv(tab->env[e].name, 0);
    char line[CRON_LINE_BUF];
    line[0] = '\0';
    cron_append_ts(line, (int)sizeof line, t);
    if (reboot)
        ca(line, (int)sizeof line, "@reboot ");
    ca(line, (int)sizeof line, "CMD ");
    ca(line, (int)sizeof line, j->command);
    if (j->cron_stdin[0] != '\0')
        ca(line, (int)sizeof line, " [stdin]");
    if (dry_run) {
        ca(line, (int)sizeof line, " -> dry-run\n");
    } else {
        ca(line, (int)sizeof line, " -> exit ");
        ca_num(line, (int)sizeof line, (unsigned long)code, 1);
        ca(line, (int)sizeof line, "\n");
    }
    cron_log(line);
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
                    "  reads /etc/crontab once a minute, runs jobs via /bin/sh -c\n"
                    "  logs to /var/log/cron; -n logs without executing\n");
            wc_exit(0);
        } else {
            ut_err("crond: invalid option '");
            ut_err(a);
            ut_err("'\n");
            wc_exit(2);
        }
    }

    int last_key = -1;
    int prev_ok = 0;
    int reboot_done = 0;
    char last_err[CRON_ERR_MAX + 48];
    last_err[0] = '\0';

    for (;;) {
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
            char err[CRON_ERR_MAX + 48];
            err[0] = '\0';
            int ok = 0;
            struct cron_table tab;
            cron_init(&tab);
            long n = ut_read_file(CRON_PATH, cron_cfg, CRON_FILE_MAX);
            if (n < 0) {
                ca(err, (int)sizeof err, "cannot read /etc/crontab");
            } else if (n >= CRON_FILE_MAX) {
                ca(err, (int)sizeof err, "crontab larger than 8192 bytes");
            } else if (cron_parse(cron_cfg, (unsigned long)n, &tab) != 0) {
                ca(err, (int)sizeof err, "crontab line ");
                ca_num(err, (int)sizeof err, (unsigned long)tab.err_line, 1);
                ca(err, (int)sizeof err, ": ");
                ca(err, (int)sizeof err, tab.err);
            } else {
                ok = 1;
            }

            if (ok) {
                if (!prev_ok) {
                    char line[CRON_LINE_BUF];
                    line[0] = '\0';
                    cron_append_ts(line, (int)sizeof line, &t);
                    ca(line, (int)sizeof line, "crontab loaded (");
                    ca_num(line, (int)sizeof line, (unsigned long)tab.count, 1);
                    ca(line, (int)sizeof line, " jobs)\n");
                    cron_log(line);
                }
                prev_ok = 1;
                last_err[0] = '\0';
                if (!reboot_done) {
                    reboot_done = 1;
                    for (int j = 0; j < tab.count; j++) {
                        if (cron_job_reboot(&tab.jobs[j]))
                            cron_run_job(&t, &tab, &tab.jobs[j], 1, dry_run);
                    }
                }
                int ey = year, emon = mon, eday = day;
                int ehour = hour, emin = minute;
                int off = cron_tz_offset(&tab);
                if (off != 0)
                    cron_shift_minutes(year, mon, day, hour, minute, off,
                                       &ey, &emon, &eday, &ehour, &emin);
                int wd = cron_weekday(eday, emon, ey);
                if (wd < 0)
                    wd = 0;
                for (int j = 0; j < tab.count; j++) {
                    if (tab.jobs[j].reboot)
                        continue;
                    if (cron_job_match(&tab.jobs[j], emin, ehour, eday, emon,
                                       wd))
                        cron_run_job(&t, &tab, &tab.jobs[j], 0, dry_run);
                }
            } else {
                if (!cron_streq(err, last_err)) {
                    char line[CRON_LINE_BUF];
                    line[0] = '\0';
                    cron_append_ts(line, (int)sizeof line, &t);
                    ca(line, (int)sizeof line, err);
                    ca(line, (int)sizeof line, "\n");
                    cron_log(line);
                    ut_err("crond: ");
                    ut_err(err);
                    ut_err("\n");
                    ca(last_err, (int)sizeof last_err, err);
                }
                prev_ok = 0;
            }
        }

        unsigned long ms = (unsigned long)(60 - second) * 1000UL;
        if (ms == 0 || ms > 60000UL)
            ms = 60000UL;
        (void)wc_sleep(ms);
    }
}
