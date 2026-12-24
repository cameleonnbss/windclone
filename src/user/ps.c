/* WindClone — /bin/ps: list the processes in the kernel table.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void put_num_pad(long v, int width)
{
    char d[24];
    int n = 0;
    if (v < 0) {
        wc_write(STDOUT_FILENO, "-", 1);
        v = -v;
    }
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

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct wc_proc_entry list[16];
    long n = wc_proc_list(list, 16);
    if (n < 0) {
        ut_err("ps: cannot read the process table\n");
        wc_exit(1);
    }
    put_text("  PID  PPID STAT NAME\n");
    for (long i = 0; i < n; i++) {
        put_num_pad(list[i].pid, 5);
        wc_write(STDOUT_FILENO, " ", 1);
        put_num_pad(list[i].ppid, 5);
        wc_write(STDOUT_FILENO, " ", 1);
        char st = '?';
        if (list[i].state == 1 || list[i].state == 2)
            st = 'R';
        else if (list[i].state == 3)
            st = 'Z';
        else if (list[i].state == 4)
            st = 'S';
        else if (list[i].state == 5)
            st = 'K';
        wc_write(STDOUT_FILENO, &st, 1);
        wc_write(STDOUT_FILENO, "    ", 1);
        char name[24];
        int k = 0;
        while (k < 23 && list[i].name[k] != '\0') {
            name[k] = list[i].name[k];
            k++;
        }
        name[k] = '\0';
        put_text(name);
        wc_write(STDOUT_FILENO, "\n", 1);
    }
    wc_exit(0);
}
