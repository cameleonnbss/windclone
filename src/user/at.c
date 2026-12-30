/* WindClone — /bin/at: queue a shell script to run later.
 *
 * Usage: at [-f FILE] TIME
 *   TIME: now [+ N second|minute|hour|day], HH:MM, midnight, noon.
 *   Reads the job commands from FILE, or from stdin when no -f is given.
 *   A job is a file /var/spool/cron/atjobs/ID with a "# at KEY USER DATE"
 *   header line; atd executes due jobs as USER through /bin/su and /bin/sh.
 *   Jobs persist across reboot with the WindClone store.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"
#include "at_core.h"

#define AT_DIR "/var/spool/cron/atjobs"
#define AT_BODY_MAX 4096

static void at_put2(char *b, int cap, int *n, const char *s)
{
    while (*s && *n < cap - 1)
        b[(*n)++] = *s++;
}

static void at_putn(char *b, int cap, int *n, long v, int width)
{
    char t[24];
    int k = 0;
    if (v < 0) v = 0;
    if (v == 0) t[k++] = '0';
    while (v > 0 && k < (int)sizeof t) {
        t[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k < width && k < (int)sizeof t)
        t[k++] = '0';
    while (k > 0 && *n < cap - 1)
        b[(*n)++] = t[--k];
}

void _start(int argc, char **argv)
{
    const char *file = NULL;
    static char specbuf[192];
    int speclen = 0;
    int havespec = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-f")) {
            if (i + 1 >= argc) {
                ut_err("at: -f needs a file\n");
                wc_exit(2);
            }
            file = argv[++i];
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: at [-f FILE] TIME\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("at: invalid option '", a, "'");
            wc_exit(2);
        } else {
            /* at accepts a multi-word time like: at now + 5 minutes */
            if (havespec) {
                if (speclen >= (int)sizeof specbuf - 2) {
                    ut_err("at: time specification too long\n");
                    wc_exit(2);
                }
                specbuf[speclen++] = ' ';
            }
            for (int k = 0; a[k]; k++) {
                if (speclen >= (int)sizeof specbuf - 1) {
                    ut_err("at: time specification too long\n");
                    wc_exit(2);
                }
                specbuf[speclen++] = a[k];
            }
            specbuf[speclen] = '\0';
            havespec = 1;
        }
    }
    const char *spec = havespec ? specbuf : NULL;
    if (spec == NULL) {
        ut_err("usage: at [-f FILE] TIME\n");
        wc_exit(2);
    }

    struct wc_rtc r;
    if (wc_rtc(&r) != 0) {
        ut_err("at: no clock (RTC unavailable)\n");
        wc_exit(1);
    }
    struct at_tm now, when;
    now.year = (r.year2 <= 69 ? 2000 : 1900) + r.year2;
    now.month = r.month;
    now.day = r.day;
    now.hour = r.hour;
    now.minute = r.minute;
    now.second = r.second;
    if (at_parse_time(spec, &now, &when) != 0) {
        ut_err2("at: cannot parse time '", spec);
        wc_exit(1);
    }

    static char body[AT_BODY_MAX];
    long n;
    if (file != NULL) {
        n = ut_read_file(file, body, AT_BODY_MAX);
        if (n < 0) {
            ut_err2("at: cannot open '", file);
            wc_exit(1);
        }
    } else {
        if (!wc_stdin_piped()) {
            ut_err("at: no commands on stdin (use -f FILE or pipe the script)\n");
            wc_exit(2);
        }
        n = ut_read_fd(STDIN_FILENO, body, AT_BODY_MAX);
        if (n < 0) {
            ut_err("at: cannot read stdin\n");
            wc_exit(1);
        }
    }
    if (n <= 0) {
        ut_err("at: empty job\n");
        wc_exit(1);
    }
    if (n >= AT_BODY_MAX) {
        ut_err("at: job too large (4096 bytes max)\n");
        wc_exit(1);
    }
    body[n] = '\0';

    static char pwb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    char user[64];
    account_caller_name(user, (int)sizeof user);
    struct wp_user u;
    if (!wp_find_user_name(pwb, user, &u)) {
        ut_err2("at: unknown account '", user);
        wc_exit(1);
    }

    if (ut_mkdir_p(AT_DIR) != 0) {
        ut_err("at: cannot create spool directory\n");
        wc_exit(1);
    }
    /* next free numeric job id */
    long maxid = 0;
    struct wc_dirent de;
    for (unsigned long i = 0;; i++) {
        if (wc_readdir(AT_DIR, i, &de) != 0)
            break;
        long v = 0;
        int ok = de.name[0] != '\0';
        for (int k = 0; de.name[k]; k++) {
            if (de.name[k] < '0' || de.name[k] > '9') { ok = 0; break; }
            v = v * 10 + (de.name[k] - '0');
        }
        if (ok && v > maxid)
            maxid = v;
    }
    long id = maxid + 1;

    static char out[AT_BODY_MAX + 256];
    int o = 0;
    at_put2(out, (int)sizeof out, &o, "# at ");
    at_putn(out, (int)sizeof out, &o, at_key(&when), 1);
    at_put2(out, (int)sizeof out, &o, " ");
    at_put2(out, (int)sizeof out, &o, user);
    at_put2(out, (int)sizeof out, &o, " ");
    at_putn(out, (int)sizeof out, &o, when.year, 4);
    at_put2(out, (int)sizeof out, &o, "-");
    at_putn(out, (int)sizeof out, &o, when.month, 2);
    at_put2(out, (int)sizeof out, &o, "-");
    at_putn(out, (int)sizeof out, &o, when.day, 2);
    at_put2(out, (int)sizeof out, &o, " ");
    at_putn(out, (int)sizeof out, &o, when.hour, 2);
    at_put2(out, (int)sizeof out, &o, ":");
    at_putn(out, (int)sizeof out, &o, when.minute, 2);
    at_put2(out, (int)sizeof out, &o, "\n");
    for (long k = 0; k < n && o < (int)sizeof out - 1; k++)
        out[o++] = body[k];
    if (o > 0 && out[o - 1] != '\n' && o < (int)sizeof out - 1)
        out[o++] = '\n';
    out[o] = '\0';

    char path[96];
    int po = 0;
    for (const char *s = AT_DIR "/"; *s; s++) path[po++] = *s;
    char num[16];
    int nn = 0;
    long tmp = id;
    if (tmp == 0) num[nn++] = '0';
    while (tmp > 0) { num[nn++] = (char)('0' + (tmp % 10)); tmp /= 10; }
    for (int k = nn - 1; k >= 0; k--) path[po++] = num[k];
    path[po] = '\0';

    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        ut_err("at: cannot write job file\n");
        wc_exit(1);
    }
    int wr = ut_write_all(fd, out, o);
    wc_close(fd);
    if (wr != 0) {
        ut_err("at: write error on job file\n");
        wc_exit(1);
    }
    (void)wc_chown(path, (long)u.uid, (long)u.gid);
    (void)wc_chmod(path, 0600);
    wc_disk_sync();

    wc_write(STDOUT_FILENO, "at: job ", 8);
    ut_put_num(STDOUT_FILENO, (unsigned long)id);
    wc_write(STDOUT_FILENO, " at ", 4);
    char date[40];
    int dn = 0;
    (void)date;
    (void)dn;
    /* print YYYY-MM-DD HH:MM */
    char dbuf[32];
    int d = 0;
    const char *z = "0000-00-00 00:00";
    (void)z;
    /* simple padding */
    char parts[6][8];
    parts[0][0] = '\0';
    (void)parts;
    {
        long vals[5] = { when.year, when.month, when.day, when.hour, when.minute };
        int widths[5] = { 4, 2, 2, 2, 2 };
        for (int k = 0; k < 5; k++) {
            if (k == 3) dbuf[d++] = ' ';
            if (k == 1 || k == 2) dbuf[d++] = '-';
            if (k == 4) dbuf[d++] = ':';
            char t[16];
            int tn = 0;
            long v = vals[k];
            if (v == 0) t[tn++] = '0';
            while (v > 0 && tn < (int)sizeof t) {
                t[tn++] = (char)('0' + (v % 10));
                v /= 10;
            }
            while (tn < widths[k])
                t[tn++] = '0';
            while (tn > 0)
                dbuf[d++] = t[--tn];
        }
    }
    dbuf[d] = '\0';
    wc_write(STDOUT_FILENO, dbuf, (unsigned long)d);
    wc_write(STDOUT_FILENO, "\n", 1);
    wc_exit(0);
}
