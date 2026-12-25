/* WindClone — /bin/mtblock: a program that sleeps in a blocking syscall.
 *
 * It spawns a CPU-bound child and then calls wait(), which puts this process
 * in PROC_BLOCKED until the child exits. The log makes the three phases
 * explicit: spawned, waiting (blocked), woke with the child's exit code. A
 * test can read its row in tasklist while it waits, and confirm the normal
 * worker and the shell make progress while this process holds no CPU.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    char *kargv[2];
    kargv[0] = "bell";
    /* Long enough for a loaded or fast host to still see this process
     * blocked in tasklist while the bell child runs. */
    kargv[1] = "800";
    long kid = wc_spawn_args("/bin/bell", 2, kargv);

    char line[80];
    unsigned n = 0;
    n = wc_app_str(line, n, "[mblock] spawned pid ");
    n = wc_app_dec(line, n, (unsigned long)(kid < 0 ? 0 : kid));
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    if (kid < 0)
        wc_exit(1);

    n = 0;
    n = wc_app_str(line, n, "[mblock] waiting pid ");
    n = wc_app_dec(line, n, (unsigned long)kid);
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    int code = -1;
    long reaped = wc_wait(&code);

    n = 0;
    n = wc_app_str(line, n, "[mblock] woke pid ");
    n = wc_app_dec(line, n, (unsigned long)(reaped < 0 ? 0 : reaped));
    n = wc_app_str(line, n, " code ");
    n = wc_app_dec(line, n, (unsigned long)(code < 0 ? 0 : code));
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    wc_exit(reaped < 0 ? 1 : 0);
}
