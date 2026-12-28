/* WindClone — atd: user-space at(1) daemon.
 *
 *   atd [-n] [-f]
 *
 * Polls /var/spool/cron/atjobs twice a second.  A job whose "# at KEY" time
 * has come is written to /tmp/.at-job-ID and run by /bin/su USER -c "sh ..."
 * (so it gets the submitting account's identity); its exit status and a
 * timestamp go to /var/log/at and stdout, then the job file is removed and
 * the store is synced.  Jobs written before a reboot stay on the data disk
 * and run once due after atd starts again.  -n logs without executing.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"
#include "at_core.h"

#define AT_DIR "/var/spool/cron/atjobs"
#define AT_LOG "/var/log/at"

static void atd_say(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void atd_log(const struct at_tm *t, long id, const char *user, int code,
                    const char *dry)
{
    char line[256];
    int o = 0;
    const char *ts[] = { "atd: " };
    (void)ts;
    atd_say("atd: ");
    (void)line;
    (void)o;
    wc_write(STDOUT_FILENO, user, wc_strlen(user));
    atd_say(" job ");
    ut_put_num(STDOUT_FILENO, (unsigned long)id);
    if (dry != NULL) {
        atd_say(" -> dry-run\n");
    } else {
        atd_say(" -> exit ");
        ut_put_num(STDOUT_FILENO, (unsigned long)code);
        atd_say("\n");
    }
    (void)t;
    /* append to /var/log/at */
    (void)ut_mkdir_p("/var/log");
    static char rec[256];
    int ro = 0;
    char num[24];
    int nn = 0;
    long v = id;
    if (v == 0) num[nn++] = '0';
    while (v > 0) { num[nn++] = (char)('0' + (v % 10)); v /= 10; }
    const char *pfx = "job ";
    for (int k = 0; pfx[k]; k++) rec[ro++] = pfx[k];
    for (int k = nn - 1; k >= 0; k--) rec[ro++] = num[k];
    rec[ro++] = ' ';
    for (int k = 0; user[k] && ro < 200; k++) rec[ro++] = user[k];
    if (dry != NULL) {
        const char *d = " dry-run\n";
        for (int k = 0; d[k]; k++) rec[ro++] = d[k];
    } else {
        rec[ro++] = ' ';
        rec[ro++] = 'e';
        rec[ro++] = 'x';
        rec[ro++] = 'i';
        rec[ro++] = 't';
        rec[ro++] = ' ';
        char n2[16];
        int k2 = 0;
        long c = (long)code;
        if (c < 0) c = 128;
        if (c == 0) n2[k2++] = '0';
        while (c > 0) { n2[k2++] = (char)('0' + (c % 10)); c /= 10; }
        for (int k = k2 - 1; k >= 0; k--) rec[ro++] = n2[k];
        rec[ro++] = '\n';
    }
    long fd = wc_open_flags(AT_LOG, WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
    if (fd >= 0) {
        ut_write_all(fd, rec, ro);
        wc_close(fd);
    }
}

static int atd_num(const char *name, long *out)
{
    if (name[0] == '\0')
        return 0;
    long v = 0;
    for (int i = 0; name[i]; i++) {
        if (name[i] < '0' || name[i] > '9')
            return 0;
        v = v * 10 + (name[i] - '0');
        if (v > 999999)
            return 0;
    }
    *out = v;
    return 1;
}

static int atd_due(const struct at_tm *now, int dry)
{
    struct wc_dirent de;
    for (unsigned long i = 0;; i++) {
        if (wc_readdir(AT_DIR, i, &de) != 0)
            return 0;
        long id;
        if (!atd_num(de.name, &id))
            continue;
        char path[96];
        int po = 0;
        for (const char *s = AT_DIR "/"; *s; s++) path[po++] = *s;
        for (const char *s = de.name; *s && po < (int)sizeof path - 1; s++)
            path[po++] = *s;
        path[po] = '\0';
        static char buf[4600];
        long n = ut_read_file(path, buf, (int)sizeof buf - 1);
        if (n <= 0)
            continue;
        buf[n] = '\0';
        char *p = buf;
        if (p[0] != '#' || p[1] != ' ')
            continue;
        p += 2;
        if (p[0] != 'a' || p[1] != 't' || p[2] != ' ')
            continue;
        p += 3;
        while (*p == ' ') p++;
        long key = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            key = key * 10 + (*p - '0');
            digits++;
            p++;
        }
        if (digits == 0 || key > at_key(now))
            continue;
        while (*p == ' ') p++;
        char user[64];
        int un = 0;
        while (*p && *p != ' ' && *p != '\n' && un < (int)sizeof user - 1)
            user[un++] = *p++;
        user[un] = '\0';
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
        const char *body = p;
        if (dry) {
            atd_log(now, id, user, 0, "dry");
            wc_unlink(path);
            return 1;
        }
        /* write the script body and run it as the submitting user */
        char script[64];
        int so = 0;
        for (const char *s = "/tmp/.at-job-"; *s; s++) script[so++] = *s;
        char num[16];
        int nn = 0;
        long v = id;
        if (v == 0) num[nn++] = '0';
        while (v > 0) { num[nn++] = (char)('0' + (v % 10)); v /= 10; }
        for (int k = nn - 1; k >= 0; k--) script[so++] = num[k];
        script[so] = '\0';
        long sf = wc_open_flags(script, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (sf < 0)
            continue;
        int bl = (int)wc_strlen(body);
        ut_write_all(sf, body, bl);
        wc_close(sf);
        char cmd[96];
        int co = 0;
        const char *pre = "sh ";
        for (int k = 0; pre[k]; k++) cmd[co++] = pre[k];
        for (int k = 0; script[k] && co < (int)sizeof cmd - 1; k++) cmd[co++] = script[k];
        cmd[co] = '\0';
        char *av[5];
        av[0] = (char *)"su";
        av[1] = user;
        av[2] = (char *)"-c";
        av[3] = cmd;
        av[4] = 0;
        long pid = wc_spawn_args("/bin/su", 4, av);
        int code = 127;
        if (pid > 0) {
            int c = 0;
            wc_waitpid(pid, &c, 0);
            code = c < 0 ? -c : (c & 0xFF);
        }
        wc_unlink(script);
        if (wc_unlink(path) != 0) {
            /* still due next loop if removal failed */
        }
        wc_disk_sync();
        atd_log(now, id, user, code, NULL);
        return 1;
    }
}

void _start(int argc, char **argv)
{
    int dry = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-n")) dry = 1;
        else if (wc_streq(a, "-f")) { /* foreground is the only mode */ }
        else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: atd [-n] [-f]\n");
            wc_exit(0);
        } else {
            ut_err3("atd: invalid option '", a, "'");
            wc_exit(2);
        }
    }
    (void)ut_mkdir_p(AT_DIR);
    for (;;) {
        struct wc_rtc r;
        if (wc_rtc(&r) != 0) {
            ut_err("atd: no clock (RTC unavailable)\n");
            wc_exit(1);
        }
        struct at_tm now;
        now.year = (r.year2 <= 69 ? 2000 : 1900) + r.year2;
        now.month = r.month;
        now.day = r.day;
        now.hour = r.hour;
        now.minute = r.minute;
        now.second = r.second;
        while (atd_due(&now, dry))
            ;
        wc_sleep(500);
    }
}
