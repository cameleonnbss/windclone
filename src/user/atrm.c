/* WindClone — /bin/atrm: remove queued at jobs.
 *
 * Usage: atrm ID [ID...]
 *   Only root or the job owner may remove a job.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

#define AT_DIR "/var/spool/cron/atjobs"

void _start(int argc, char **argv)
{
    if (argc < 2) {
        ut_err("usage: atrm ID [ID...]\n");
        wc_exit(1);
    }
    char caller[64];
    account_caller_name(caller, (int)sizeof caller);
    uint32_t cuid = account_caller_uid();
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '-') {
            ut_err3("atrm: invalid option '", a, "'");
            wc_exit(2);
        }
        long id = 0;
        int ok = a[0] != '\0';
        for (int k = 0; a[k]; k++) {
            if (a[k] < '0' || a[k] > '9') { ok = 0; break; }
            id = id * 10 + (a[k] - '0');
        }
        if (!ok) {
            ut_err2("atrm: invalid job id '", a);
            bad = 1;
            continue;
        }
        char path[96];
        int po = 0;
        for (const char *s = AT_DIR "/"; *s; s++) path[po++] = *s;
        for (const char *s = a; *s && po < (int)sizeof path - 1; s++)
            path[po++] = *s;
        path[po] = '\0';
        static char buf[512];
        long n = ut_read_file(path, buf, (int)sizeof buf - 1);
        if (n <= 0) {
            ut_err2("atrm: no such job ", a);
            bad = 1;
            continue;
        }
        buf[n] = '\0';
        char user[64];
        user[0] = '\0';
        if (buf[0] == '#' && buf[1] == ' ') {
            char *p = buf + 2;
            if (p[0] == 'a' && p[1] == 't' && p[2] == ' ') {
                p += 3;
                while (*p == ' ') p++;
                while (*p && *p != ' ') p++;
                while (*p == ' ') p++;
                int un = 0;
                while (*p && *p != ' ' && *p != '\n' && un < (int)sizeof user - 1)
                    user[un++] = *p++;
                user[un] = '\0';
            }
        }
        if (cuid != 0 && !wc_streq(user, caller)) {
            ut_err2("atrm: permission denied for job ", a);
            bad = 1;
            continue;
        }
        if (wc_unlink(path) != 0) {
            ut_err2("atrm: cannot remove job ", a);
            bad = 1;
            continue;
        }
        wc_write(STDOUT_FILENO, "atrm: removed job ", 18);
        wc_write(STDOUT_FILENO, a, wc_strlen(a));
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_disk_sync();
    wc_exit(bad ? 1 : 0);
}
