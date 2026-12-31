/* WindClone — /bin/renice: change scheduler priority via SYS_SETPRIORITY.
 * Usage: renice [-n] PRIORITY [-p] PID...
 * Priority is a nice value in [-20,19]; the kernel stores -5..7
 * (lower number runs first), mapped here.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void rn_put_long(long v)
{
    if (v < 0) {
        wc_puts("-");
        v = -v;
    }
    wc_put_dec(STDOUT_FILENO, (unsigned long)v);
}

static int rn_to_prio(long n)
{
    if (n < -20) n = -20;
    if (n > 19) n = 19;
    if (n < 0)
        return (int)(n / 4);
    return (int)(n * 7 / 19);
}

void _start(int argc, char **argv)
{
    int i = 1;
    int prio_given = 0;
    long nice = 0;
    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "-n")) { i++; break; }
        if (wc_streq(a, "-p")) { i++; continue; }
        if (wc_streq(a, "--")) { i++; break; }
        if (a[0] == '-' && a[1] != '\0') {
            ut_err3("renice: invalid option '", a, "'");
            wc_exit(2);
        }
        break;
    }
    if (i >= argc) {
        ut_err("usage: renice [-n] PRIORITY [-p] PID...\n");
        wc_exit(2);
    }
    const char *num = argv[i++];
    int neg = 0;
    if (*num == '-') { neg = 1; num++; }
    else if (*num == '+') num++;
    int v = 0;
    if (ut_parse_uint(num, &v) != 0 || v > 20) {
        ut_err("renice: invalid priority\n");
        wc_exit(2);
    }
    nice = neg ? -v : v;
    prio_given = 1;
    (void)prio_given;
    if (i >= argc) {
        ut_err("usage: renice [-n] PRIORITY [-p] PID...\n");
        wc_exit(2);
    }
    int rc = 0;
    int target = rn_to_prio(nice);
    for (; i < argc; i++) {
        if (wc_streq(argv[i], "-p")) continue;
        int pid = 0;
        if (ut_parse_uint(argv[i], &pid) != 0 || pid <= 0) {
            ut_err3("renice: invalid pid '", argv[i], "'");
            rc = 1;
            continue;
        }
        struct wc_proc_info pi;
        int old = 0;
        if (wc_proc_info(pid, &pi) == 0)
            old = pi.priority;
        long r = wc_setpriority(pid, target);
        if (r < 0) {
            ut_err2("renice: cannot change pid ", argv[i]);
            rc = 1;
            continue;
        }
        wc_put_dec(STDOUT_FILENO, (unsigned long)pid);
        wc_puts(": old priority ");
        rn_put_long((long)old);
        wc_puts(", new priority ");
        rn_put_long((long)target);
        wc_puts("\n");
    }
    wc_exit(rc);
}
