/* WindClone — /bin/atq: list queued at jobs.
 *
 * Prints one line per job: ID, date/time, user.  A non-root caller sees only
 * its own jobs; root sees every job.  Exit 0.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

#define AT_DIR "/var/spool/cron/atjobs"

static int atq_num(const char *name, long *out)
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

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char caller[64];
    account_caller_name(caller, (int)sizeof caller);
    uint32_t cuid = account_caller_uid();

    long ids[32];
    char names[32][32];
    int count = 0;
    struct wc_dirent de;
    for (unsigned long i = 0;; i++) {
        if (wc_readdir(AT_DIR, i, &de) != 0)
            break;
        long id;
        if (!atq_num(de.name, &id))
            continue;
        if (count >= 32)
            break;
        ids[count] = id;
        int k = 0;
        for (; de.name[k] && k < 31; k++)
            names[count][k] = de.name[k];
        names[count][k] = '\0';
        count++;
    }
    /* sort by id */
    for (int a = 0; a < count; a++)
        for (int b = a + 1; b < count; b++)
            if (ids[b] < ids[a]) {
                long t = ids[a]; ids[a] = ids[b]; ids[b] = t;
                char tn[32];
                for (int k = 0; k < 32; k++) tn[k] = names[a][k];
                for (int k = 0; k < 32; k++) names[a][k] = names[b][k];
                for (int k = 0; k < 32; k++) names[b][k] = tn[k];
            }
    for (int i = 0; i < count; i++) {
        char path[96];
        int po = 0;
        for (const char *s = AT_DIR "/"; *s; s++) path[po++] = *s;
        for (int k = 0; names[i][k] && po < (int)sizeof path - 1; k++)
            path[po++] = names[i][k];
        path[po] = '\0';
        static char buf[512];
        long n = ut_read_file(path, buf, (int)sizeof buf - 1);
        if (n <= 0)
            continue;
        buf[n] = '\0';
        /* header: "# at KEY USER YYYY-MM-DD HH:MM" */
        char *p = buf;
        if (p[0] != '#' || p[1] != ' ')
            continue;
        p += 2;
        if (p[0] != 'a' || p[1] != 't' || p[2] != ' ')
            continue;
        p += 3;
        while (*p == ' ')
            p++;
        while (*p && *p != ' ')
            p++;
        while (*p == ' ')
            p++;
        char user[64];
        int un = 0;
        while (*p && *p != ' ' && *p != '\n' && un < (int)sizeof user - 1)
            user[un++] = *p++;
        user[un] = '\0';
        while (*p == ' ')
            p++;
        char *date = p;
        while (*p && *p != '\n')
            p++;
        *p = '\0';
        if (cuid != 0 && !wc_streq(user, caller))
            continue;
        ut_put_num(STDOUT_FILENO, (unsigned long)ids[i]);
        wc_write(STDOUT_FILENO, "\t", 1);
        wc_write(STDOUT_FILENO, date, wc_strlen(date));
        wc_write(STDOUT_FILENO, " ", 1);
        wc_write(STDOUT_FILENO, user, wc_strlen(user));
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_exit(0);
}
