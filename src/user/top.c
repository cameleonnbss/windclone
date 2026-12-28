/* WindClone — /bin/top: process and memory view from live kernel state (0.1.604).
 *
 * Every number comes from the kernel: /proc/uptime and /proc/meminfo for the
 * header, SYS_PROC_LIST for the table of live processes, SYS_PROC_INFO for
 * each task's cpu_ticks (100 Hz ticks) and mapped pages (RSS = pages * 4 KiB),
 * and SYS_TICKS for the system tick counter that turns two cpu_ticks samples
 * into a real CPU percentage. The first snapshot compares against boot time;
 * later snapshots compare against the previous sample, so `top -n 2 -d 1`
 * shows the CPU share over that second.
 *
 * Options: -b (batch, accepted), -n N snapshots (1..50), -d SEC delay between
 * snapshots (1..60), -o cpu|mem|pid|name, -r (reverse order).
 * Output keeps the markers of 0.1.597 used by the pkgtop scenario: the title
 * line, "uptime:", the meminfo block and the final "top: N processes" line.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "top_core.h"

#define TOP_MAX_ROWS 64

static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
static void out_num(long v)
{
    char b[24]; int n = 0;
    if (v < 0) { out("-"); v = -v; }
    if (v == 0) b[n++] = '0';
    while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) { char c = b[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}
static void pad_u(unsigned long v, int w)
{
    char b[24]; int n = 0;
    if (v == 0) b[n++] = '0';
    while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
    for (int k = n; k < w; k++) out(" ");
    while (n > 0) { char c = b[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}
static void pad_s(long v, int w)
{
    if (v < 0) { out("-"); pad_u((unsigned long)(-v), w - 1); return; }
    pad_u((unsigned long)v, w);
}
/* Tenths of a percent, right aligned in `w` columns: 1000 -> "100.0". */
static void pad_pct(unsigned t, int w)
{
    char b[16]; int n = 0;
    unsigned whole = t / 10, frac = t % 10;
    b[n++] = (char)('0' + frac);
    b[n++] = '.';
    if (whole == 0) b[n++] = '0';
    while (whole > 0) { b[n++] = (char)('0' + whole % 10); whole /= 10; }
    for (int k = n; k < w; k++) out(" ");
    while (n > 0) { char c = b[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}
static void show_file(const char *path)
{
    char buf[1024];
    long fd = wc_open(path);
    if (fd < 0) return;
    long n = 0, got;
    while (n < (long)sizeof buf - 1 && (got = wc_read(fd, buf + n, (unsigned long)(sizeof buf - 1 - n))) > 0)
        n += got;
    wc_close(fd);
    wc_write(STDOUT_FILENO, buf, (unsigned long)n);
}

static char state_letter(int s)
{
    if (s == 1 || s == 2) return 'R';
    if (s == 3) return 'Z';
    if (s == 4) return 'S';
    if (s == 5) return 'K';
    return '?';
}

static struct top_row prev[TOP_MAX_ROWS];
static int prev_n;
static uint64_t prev_total;

static uint64_t find_prev_ticks(int pid, int *found)
{
    for (int i = 0; i < prev_n; i++)
        if (prev[i].pid == pid) { *found = 1; return prev[i].ticks; }
    *found = 0;
    return 0;
}

static void snapshot(int first, int key, int reverse)
{
    struct top_row tmp[TOP_MAX_ROWS];
    struct wc_proc_entry list[TOP_MAX_ROWS];
    long n = wc_proc_list(list, TOP_MAX_ROWS);
    if (n < 0) n = 0;
    if (n > TOP_MAX_ROWS) n = TOP_MAX_ROWS;

    uint64_t now_ticks = (uint64_t)wc_ticks();
    uint64_t total_delta = now_ticks - prev_total;
    if (total_delta == 0) total_delta = now_ticks;   /* clock not moving yet */

    out("top - WindClone\n");
    out("uptime: ");
    show_file("/proc/uptime");
    show_file("/proc/meminfo");
    out("  PID  PPID STAT PRI  %CPU    RSS NAME       TIME\n");

    int rn = 0;
    for (long i = 0; i < n; i++) {
        struct wc_proc_info pi;
        if (wc_proc_info(list[i].pid, &pi) != 0) continue;
        struct top_row *r = &tmp[rn];
        r->pid = list[i].pid;
        r->ppid = list[i].ppid;
        r->prio = pi.priority;
        r->state = state_letter(pi.state);
        int k = 0;
        while (k < 23 && list[i].name[k] != '\0') { r->name[k] = list[i].name[k]; k++; }
        r->name[k] = '\0';
        r->ticks = pi.cpu_ticks;
        r->rss_kb = pi.pages * 4ULL;      /* 4 KiB frames -> KiB */
        (void)first;
        int found = 0;
        uint64_t before = find_prev_ticks(r->pid, &found);
        uint64_t delta = (found && r->ticks >= before) ? r->ticks - before : r->ticks;
        r->pct = top_pct_tenths(delta, total_delta);
        rn++;
    }

    /* insertion sort using the same comparator the host test proves. */
    for (int i = 1; i < rn; i++) {
        struct top_row keyrow = tmp[i];
        int j = i - 1;
        while (j >= 0 && top_row_before(key, reverse, &keyrow, &tmp[j])) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = keyrow;
    }

    for (int i = 0; i < rn; i++) {
        struct top_row *r = &tmp[i];
        pad_s(r->pid, 5); out(" ");
        pad_s(r->ppid, 5); out(" ");
        char st[2] = { r->state, '\0' };
        out(st);
        out("    ");
        pad_s(r->prio, 3); out(" ");
        pad_pct(r->pct, 5); out(" ");
        pad_u((unsigned long)r->rss_kb, 6); out(" ");
        out(r->name);
        int nlen = 0;
        while (r->name[nlen] != '\0') nlen++;
        while (nlen < 10) { out(" "); nlen++; }
        char tb[24];
        top_fmt_time(r->ticks, tb, (int)sizeof tb);
        out(tb);
        out("\n");
    }
    out("top: ");
    out_num(rn);
    out(" processes\n");

    for (int i = 0; i < rn && i < TOP_MAX_ROWS; i++)
        prev[i] = tmp[i];
    prev_n = rn;
    prev_total = now_ticks;
}

void _start(int argc, char **argv)
{
    int count = 1;
    int delay = 1;
    int key = TOP_KEY_CPU;
    int reverse = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-b")) {
            /* batch mode is the only mode this program has */
        } else if (wc_streq(a, "-r")) {
            reverse = 1;
        } else if (wc_streq(a, "-n") && i + 1 < argc) {
            int v = 0;
            if (ut_parse_uint(argv[++i], &v) != 0 || v <= 0) {
                ut_err("top: invalid -n value\n");
                wc_exit(2);
            }
            count = v > 50 ? 50 : v;
        } else if (wc_streq(a, "-d") && i + 1 < argc) {
            int v = 0;
            if (ut_parse_uint(argv[++i], &v) != 0 || v <= 0) {
                ut_err("top: invalid -d value\n");
                wc_exit(2);
            }
            delay = v > 60 ? 60 : v;
        } else if (wc_streq(a, "-o") && i + 1 < argc) {
            const char *v = argv[++i];
            if (wc_streq(v, "cpu")) key = TOP_KEY_CPU;
            else if (wc_streq(v, "mem")) key = TOP_KEY_MEM;
            else if (wc_streq(v, "pid")) key = TOP_KEY_PID;
            else if (wc_streq(v, "name")) key = TOP_KEY_NAME;
            else {
                ut_err("top: -o expects cpu, mem, pid or name\n");
                wc_exit(2);
            }
        } else {
            ut_err("top: usage: top [-b] [-n N] [-d SEC] [-o cpu|mem|pid|name] [-r]\n");
            wc_exit(2);
        }
    }
    prev_total = 0;
    prev_n = 0;
    for (int k = 0; k < count; k++) {
        snapshot(k == 0, key, reverse);
        if (k + 1 < count) wc_sleep((unsigned long)delay * 1000UL);
    }
    wc_exit(0);
}
