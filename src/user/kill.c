/* WindClone — /bin/kill: send a simple signal to a process.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int signal_number(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    int v = 0;
    if (ut_parse_uint(s, &v) == 0)
        return v;
    if (wc_streq(s, "HUP")) return SIGHUP;
    if (wc_streq(s, "INT")) return SIGINT;
    if (wc_streq(s, "QUIT")) return SIGQUIT;
    if (wc_streq(s, "KILL")) return SIGKILL;
    if (wc_streq(s, "TERM")) return SIGTERM;
    if (wc_streq(s, "USR1")) return SIGUSR1;
    return -1;
}

void _start(int argc, char **argv)
{
    int sig = SIGTERM;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-s")) {
            if (i + 1 >= argc) {
                ut_err("kill: option -s needs a signal\n");
                wc_exit(2);
            }
            sig = signal_number(argv[i + 1]);
            i += 2;
            if (sig < 0) {
                ut_err("kill: invalid signal\n");
                wc_exit(2);
            }
            continue;
        }
        sig = signal_number(argv[i] + 1);
        if (sig < 0) {
            ut_err2("kill: invalid signal '", argv[i]);
            wc_exit(2);
        }
        i++;
    }
    if (i >= argc) {
        wc_puts("usage: kill [-SIGNAL] PID...\n");
        wc_exit(2);
    }
    int rc = 0;
    for (; i < argc; i++) {
        int pid = 0;
        if (ut_parse_uint(argv[i], &pid) != 0) {
            ut_err2("kill: invalid pid '", argv[i]);
            rc = 1;
            continue;
        }
        long r = wc_kill(pid, sig);
        if (r < 0) {
            ut_err("kill: cannot signal pid ");
            wc_put_dec(STDERR_FILENO, (unsigned long)pid);
            ut_err("\n");
            rc = 1;
        }
    }
    wc_exit(rc);
}
