/* WindClone — /bin/ps: list the processes with live CPU share and RSS.
 * Values come from SYS_PROC_LIST, SYS_PROC_INFO (cpu_ticks, pages) and the
 * kernel tick counter; nothing is hard-coded.  SPDX-License-Identifier: MIT */
#include "utools.h"
#include "top_core.h"

static void put_text(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }

static void put_u(unsigned long long v, int width)
{
    char d[24]; int n = 0;
    if (v == 0) d[n++] = '0';
    while (v > 0 && n < (int)sizeof d) { d[n++] = (char)('0' + v % 10); v /= 10; }
    for (int k = n; k < width; k++) wc_write(STDOUT_FILENO, " ", 1);
    while (n > 0) { char c = d[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}

/* Tenths of a percent, right aligned in `w` columns: 1000 -> "100.0". */
static void put_pct(unsigned t, int w)
{
    char b[16]; int n = 0;
    unsigned whole = t / 10, frac = t % 10;
    b[n++] = (char)('0' + frac);
    b[n++] = '.';
    if (whole == 0) b[n++] = '0';
    while (whole > 0) { b[n++] = (char)('0' + whole % 10); whole /= 10; }
    for (int k = n; k < w; k++) wc_write(STDOUT_FILENO, " ", 1);
    while (n > 0) { char c = b[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct wc_proc_entry list[64];
    long n = wc_proc_list(list, 64);
    if (n < 0) { ut_err("ps: cannot read the process table\n"); wc_exit(1); }
    uint64_t total = (uint64_t)wc_ticks();
    put_text("  PID  PPID STAT PRI  %CPU    RSS NAME       TIME\n");
    for (long i = 0; i < n; i++) {
        struct wc_proc_info pi;
        { char *z = (char *)&pi; for (unsigned k = 0; k < sizeof pi; k++) z[k] = 0; }
        if (wc_proc_info(list[i].pid, &pi) != 0)
            pi.pid = list[i].pid;
        put_u((unsigned long long)(list[i].pid < 0 ? 0 : list[i].pid), 5);
        put_text(" ");
        put_u((unsigned long long)(list[i].ppid < 0 ? 0 : list[i].ppid), 5);
        put_text(" ");
        char st = '?';
        if (list[i].state == 1 || list[i].state == 2) st = 'R';
        else if (list[i].state == 3) st = 'Z';
        else if (list[i].state == 4) st = 'S';
        else if (list[i].state == 5) st = 'K';
        wc_write(STDOUT_FILENO, &st, 1);
        put_text("    ");
        put_u((unsigned long long)(pi.priority < 0 ? 0 : pi.priority), 3);
        put_text(" ");
        unsigned pct = top_pct_tenths(pi.cpu_ticks, total);
        put_pct(pct, 5);
        put_text(" ");
        put_u(pi.pages * 4ULL, 6);
        put_text(" ");
        char name[24]; int k = 0;
        while (k < 23 && list[i].name[k] != '\0') { name[k] = list[i].name[k]; k++; }
        name[k] = '\0';
        put_text(name);
        int nl = 0;
        while (name[nl] != '\0') nl++;
        for (int z = nl; z < 10; z++) put_text(" ");
        char tb[24];
        top_fmt_time(pi.cpu_ticks, tb, (int)sizeof tb);
        put_text(tb);
        put_text("\n");
    }
    wc_exit(0);
}
