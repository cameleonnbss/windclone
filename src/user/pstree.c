/* WindClone — /bin/pstree: print the process tree from SYS_PROC_LIST.
 * Usage: pstree [-p] [PID]
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static struct wc_proc_entry pt[64];
static long ptn;
static unsigned char pt_seen[64];

static int pt_pid_known(int pid, int skip)
{
    for (long i = 0; i < ptn; i++)
        if ((int)i != skip && pt[i].pid == pid)
            return 1;
    return 0;
}

static void pt_children(int ppid, int depth, int show_pid)
{
    for (long i = 0; i < ptn; i++) {
        if (pt_seen[i] || pt[i].ppid != ppid)
            continue;
        pt_seen[i] = 1;
        for (int k = 0; k < depth; k++)
            wc_puts("  ");
        wc_write(STDOUT_FILENO, pt[i].name, wc_strlen(pt[i].name));
        if (show_pid) {
            wc_puts("(");
            wc_put_dec(STDOUT_FILENO, (unsigned long)(pt[i].pid < 0 ? 0 : pt[i].pid));
            wc_puts(")");
        }
        wc_puts("\n");
        pt_children(pt[i].pid, depth + 1, show_pid);
    }
}

void _start(int argc, char **argv)
{
    int show_pid = 0;
    int root = -1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-p")) show_pid = 1;
        else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            wc_puts("usage: pstree [-p] [PID]\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("pstree: invalid option '", a, "'");
            wc_exit(2);
        } else {
            int v = 0;
            if (ut_parse_uint(a, &v) != 0) {
                ut_err3("pstree: invalid pid '", a, "'");
                wc_exit(2);
            }
            root = v;
        }
    }
    ptn = wc_proc_list(pt, 64);
    if (ptn < 0) {
        ut_err("pstree: cannot read the process table\n");
        wc_exit(1);
    }
    if (root > 0) {
        int found = 0;
        for (long i = 0; i < ptn; i++) {
            if (pt[i].pid != root)
                continue;
            found = 1;
            pt_seen[i] = 1;
            wc_write(STDOUT_FILENO, pt[i].name, wc_strlen(pt[i].name));
            if (show_pid) {
                wc_puts("(");
                wc_put_dec(STDOUT_FILENO, (unsigned long)pt[i].pid);
                wc_puts(")");
            }
            wc_puts("\n");
            pt_children(pt[i].pid, 1, show_pid);
        }
        if (!found) {
            ut_err("pstree: no such process\n");
            wc_exit(1);
        }
        wc_exit(0);
    }
    for (long i = 0; i < ptn; i++) {
        int is_root = (pt[i].ppid <= 0 || pt[i].pid == 1 ||
                       !pt_pid_known(pt[i].ppid, (int)i));
        if (!is_root || pt_seen[i])
            continue;
        pt_seen[i] = 1;
        wc_write(STDOUT_FILENO, pt[i].name, wc_strlen(pt[i].name));
        if (show_pid) {
            wc_puts("(");
            wc_put_dec(STDOUT_FILENO, (unsigned long)(pt[i].pid < 0 ? 0 : pt[i].pid));
            wc_puts(")");
        }
        wc_puts("\n");
        pt_children(pt[i].pid, 1, show_pid);
    }
    wc_exit(0);
}
