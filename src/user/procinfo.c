/* WindClone — /bin/procinfo: read back the scheduler's view of this process.
 *
 * SYS_PROC_INFO exposes pid, ppid, state, priority, page accounting, CPU ticks
 * charged by the timer and the two per-process limits. The test checks that the
 * ppid is the shell's pid from the boot log, that pages/limits are real and that
 * hostile pointers and unknown pids are refused without touching kernel state.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static void emit_line(char *line, unsigned n)
{
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct wc_proc_info pi;
    long r = wc_proc_info(0, &pi);
    {
        char line[120];
        unsigned n = wc_app_str(line, 0, "procinfo: self ret ");
        n = wc_app_signed(line, n, r);
        n = wc_app_str(line, n, " pid ");
        n = wc_app_signed(line, n, pi.pid);
        n = wc_app_str(line, n, " ppid ");
        n = wc_app_signed(line, n, pi.ppid);
        n = wc_app_str(line, n, " pages ");
        n = wc_app_dec(line, n, (unsigned long)pi.pages);
        n = wc_app_str(line, n, " limit ");
        n = wc_app_dec(line, n, (unsigned long)pi.pages_limit);
        emit_line(line, n);
    }
    {
        char line[120];
        unsigned n = wc_app_str(line, 0, "procinfo: cpu ticks ");
        n = wc_app_dec(line, n, (unsigned long)pi.cpu_ticks);
        n = wc_app_str(line, n, " limit ");
        n = wc_app_dec(line, n, (unsigned long)pi.cpu_limit);
        n = wc_app_str(line, n, " prio ");
        n = wc_app_signed(line, n, pi.priority);
        emit_line(line, n);
    }
    {
        /* Keep each serial line under the 56-byte appender cap: the old
         * combined line cut the last digit of kstack_size (16384 -> 1638). */
        char line[96];
        unsigned n = wc_app_str(line, 0, "procinfo: kstack ");
        n = wc_app_dec(line, n, (unsigned long)pi.kstack_peak);
        n = wc_app_str(line, n, "/");
        n = wc_app_dec(line, n, (unsigned long)pi.kstack_size);
        emit_line(line, n);
    }

    struct wc_proc_info bad;
    long rb = wc_proc_info(0, (struct wc_proc_info *)0xffffffff80000000ULL);
    (void)bad;
    {
        char line[96];
        unsigned n = wc_app_str(line, 0, "procinfo: bad out -> ");
        n = wc_app_signed(line, n, rb);
        emit_line(line, n);
    }
    long rm = wc_proc_info(99999, &pi);
    {
        char line[96];
        unsigned n = wc_app_str(line, 0, "procinfo: missing pid -> ");
        n = wc_app_signed(line, n, rm);
        emit_line(line, n);
    }
    wc_puts("procinfo: done\n");
    wc_exit(0);
}
