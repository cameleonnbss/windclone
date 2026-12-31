/* WindClone — /bin/ps: list processes like Linux (0.1.823).
 *
 * Reads the live process table with SYS_PROC_LIST (pid, ppid, state, name, uid)
 * and SYS_PROC_INFO (cpu ticks, mapped pages), resolves USER from /etc/passwd
 * and COMMAND from /proc/<pid>/cmdline.  `ps`, `ps aux` and `ps -ef` all show
 * the same columns: PID PPID USER STAT VSZ RSS TIME COMMAND.  State letters:
 * R running/ready, S sleeping, Z zombie.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "top_core.h"
#include "proc_view.h"

static void put_text(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }

static void put_u(unsigned long long v, int width)
{
    char d[24];
    int n = 0;
    if (v == 0)
        d[n++] = '0';
    while (v > 0 && n < (int)sizeof d) {
        d[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (int k = n; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
    while (n > 0) {
        char c = d[--n];
        wc_write(STDOUT_FILENO, &c, 1);
    }
}

static void put_left(const char *s, int width)
{
    int n = 0;
    while (s[n] != '\0') {
        wc_write(STDOUT_FILENO, &s[n], 1);
        n++;
    }
    for (int k = n; k < width; k++)
        wc_write(STDOUT_FILENO, " ", 1);
}

static char state_letter(int s)
{
    if (s == 1 || s == 2)
        return 'R';
    if (s == 3)
        return 'Z';
    if (s == 4)
        return 'S';
    if (s == 5)
        return 'K';
    if (s == 6)
        return 'T';
    return '?';
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    /* Option parsing is deliberately tolerant: ps, ps aux, ps -ef, ps -e,
     * ps -A and combinations all select the full table with these columns. */
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0) {
        ut_err("ps: cannot read the process table\n");
        wc_exit(1);
    }
    static char users[4096];
    pv_read_users(users, (int)sizeof users);

    put_text("  PID  PPID USER     STAT    VSZ    RSS TIME     COMMAND\n");
    for (long i = 0; i < n; i++) {
        struct wc_proc_info pi;
        { char *z = (char *)&pi; for (unsigned k = 0; k < sizeof pi; k++) z[k] = 0; }
        if (wc_proc_info(list[i].pid, &pi) != 0)
            pi.pid = list[i].pid;

        char user[16];
        pv_user_name(users, (uint32_t)(list[i].uid < 0 ? 0 : list[i].uid),
                     user, (int)sizeof user);
        char cmd[64];
        pv_cmdline(list[i].pid, list[i].name, cmd, (int)sizeof cmd);

        put_u((unsigned long long)(list[i].pid < 0 ? 0 : list[i].pid), 5);
        put_text(" ");
        put_u((unsigned long long)(list[i].ppid < 0 ? 0 : list[i].ppid), 5);
        put_text(" ");
        put_left(user, 8);
        put_text(" ");
        char st = state_letter(list[i].state);
        wc_write(STDOUT_FILENO, &st, 1);
        put_text(" ");
        put_u(pi.pages * 4ULL, 6);       /* VSZ: mapped pages in KiB */
        put_text(" ");
        put_u(pi.pages * 4ULL, 6);       /* RSS: resident pages in KiB */
        put_text(" ");
        char tb[24];
        top_fmt_time(pi.cpu_ticks, tb, (int)sizeof tb);
        put_left(tb, 8);
        put_text(" ");
        put_text(cmd);
        put_text("\n");
    }
    wc_exit(0);
}
