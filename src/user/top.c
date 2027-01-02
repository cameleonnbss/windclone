/* WindClone — /bin/top: process and memory view from live kernel state (0.1.823).
 *
 * Every number comes from the kernel: /proc/uptime and /proc/meminfo for the
 * header, SYS_PROC_LIST for the process table (pid, ppid, state, name, uid),
 * SYS_PROC_INFO for cpu_ticks (100 Hz ticks) and mapped pages (RSS = pages *
 * 4 KiB), and SYS_TICKS for the system tick counter that turns two samples
 * into a real CPU percentage.
 *
 * Interactive mode (default on a terminal, no -b/-n): refresh every 2 seconds,
 * q quits, m sorts by memory, p by CPU, r reverses.  Batch mode -b keeps the
 * historical options: -n N snapshots (1..50), -d SEC delay (1..60),
 * -o cpu|mem|pid|name, -r.  Columns match ps plus PRI and %CPU.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "top_core.h"
#include "proc_view.h"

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
static void pad_left(const char *s, int w)
{
    int n = 0;
    while (s[n] != '\0') { wc_write(STDOUT_FILENO, &s[n], 1); n++; }
    for (int k = n; k < w; k++) out(" ");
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
static char users[4096];
static uint64_t core_prev_busy[8], core_prev_total[8];
static int core_prev_ok;

static int read_file_buf(const char *path, char *buf, int cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return 0;
    long n = 0, got;
    while (n < cap - 1 &&
           (got = wc_read(fd, buf + n, (unsigned long)(cap - 1 - n))) > 0)
        n += got;
    wc_close(fd);
    buf[n] = '\0';
    return (int)n;
}

static void show_core_lines(const int *core_procs, int ncores)
{
    char buf[512];
    int n = read_file_buf("/proc/stat", buf, (int)sizeof buf);
    if (n <= 0)
        return;
    int ci = 0;
    int seen[8] = {0};
    char *p = buf;
    while (*p != '\0' && ci < ncores) {
        if (p[0] == 'c' && p[1] == 'p' && p[2] == 'u' &&
            p[3] >= '0' && p[3] <= '7') {
            int idx = p[3] - '0';
            char *q = p + 4;
            while (*q == ' ') q++;
            uint64_t busy = 0, total = 0;
            while (*q >= '0' && *q <= '9') { busy = busy * 10 + (uint64_t)(*q - '0'); q++; }
            while (*q == ' ') q++;
            while (*q >= '0' && *q <= '9') { total = total * 10 + (uint64_t)(*q - '0'); q++; }
            uint64_t db = busy, dt = total;
            if (core_prev_ok && total >= core_prev_total[idx] && busy >= core_prev_busy[idx]) {
                db = busy - core_prev_busy[idx];
                dt = total - core_prev_total[idx];
            }
            unsigned pct = top_pct_tenths(db, dt);
            out("cpu"); out_num(idx); out(": ");
            pad_pct(pct, 5); out("%  procs ");
            out_num(core_procs[idx]);
            out("\n");
            core_prev_busy[idx] = busy;
            core_prev_total[idx] = total;
            seen[idx] = 1;
            ci++;
        }
        while (*p != '\0' && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    core_prev_ok = 1;
    for (int i = 0; i < ncores; i++) {
        if (seen[i])
            continue;
        out("cpu"); out_num(i); out(": ");
        pad_pct(0, 5); out("%  procs ");
        out_num(core_procs[i]);
        out("\n");
    }
}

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

    int core_procs[8];
    for (int c = 0; c < 8; c++) core_procs[c] = 0;
    int ncores = 1;
    int rn = 0;
    for (long i = 0; i < n; i++) {
        struct wc_proc_info pi;
        if (wc_proc_info(list[i].pid, &pi) != 0) continue;
        int pc = (pi.cpu >= 0 && pi.cpu < 8) ? pi.cpu : 0;
        core_procs[pc]++;
        if (pi.cpu >= 0 && pi.cpu < 8 && pi.cpu + 1 > ncores)
            ncores = pi.cpu + 1;
        struct top_row *r = &tmp[rn];
        { char *z = (char *)r; for (unsigned k = 0; k < sizeof *r; k++) z[k] = 0; }
        r->pid = list[i].pid;
        r->ppid = list[i].ppid;
        r->prio = pi.priority;
        r->state = state_letter(pi.state);
        int k = 0;
        while (k < 23 && list[i].name[k] != '\0') { r->name[k] = list[i].name[k]; k++; }
        r->name[k] = '\0';
        pv_user_name(users, (uint32_t)(list[i].uid < 0 ? 0 : list[i].uid),
                     r->user, (int)sizeof r->user);
        pv_cmdline(list[i].pid, list[i].name, r->cmd, (int)sizeof r->cmd);
        r->ticks = pi.cpu_ticks;
        r->vsz_kb = pi.pages * 4ULL;
        r->rss_kb = pi.pages * 4ULL;      /* 4 KiB frames -> KiB */
        (void)first;
        int found = 0;
        uint64_t before = find_prev_ticks(r->pid, &found);
        uint64_t delta = (found && r->ticks >= before) ? r->ticks - before : r->ticks;
        r->pct = top_pct_tenths(delta, total_delta);
        rn++;
    }
    show_core_lines(core_procs, ncores);
    out("  PID  PPID USER     STAT PRI    VSZ    RSS  %CPU TIME     COMMAND\n");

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
        pad_left(r->user, 8); out(" ");
        char st[2] = { r->state, '\0' };
        out(st);
        out(" ");
        pad_s(r->prio, 3); out(" ");
        pad_u((unsigned long)r->vsz_kb, 6); out(" ");
        pad_u((unsigned long)r->rss_kb, 6); out(" ");
        pad_pct(r->pct, 5); out(" ");
        char tb[24];
        top_fmt_time(r->ticks, tb, (int)sizeof tb);
        pad_left(tb, 8); out(" ");
        out(r->cmd);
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

/* Wait up to delay seconds for a key; apply q/m/p/r actions. Returns 1 to
 * quit. */
static int wait_key(int delay, int *key, int *reverse)
{
    unsigned long remaining = (unsigned long)delay * 1000UL;
    while (remaining > 0) {
        unsigned long slice = remaining > 250UL ? 250UL : remaining;
        struct wc_pollfd pfd;
        pfd.fd = 0;
        pfd.events = WC_POLLIN;
        pfd.revents = 0;
        long r = wc_poll(&pfd, 1, (long)slice);
        if (r > 0 && (pfd.revents & (WC_POLLIN | WC_POLLHUP))) {
            char c = 0;
            long got = wc_read_nb(0, &c, 1);
            if (got == 1) {
                int act = top_handle_key((unsigned char)c, key, reverse);
                if (act == TOP_ACT_QUIT)
                    return 1;
            } else if (got == 0) {
                /* EOF (stdin closed): stop instead of spinning. */
                return 1;
            }
        }
        if (r == 0)
            remaining = remaining > slice ? remaining - slice : 0;
        else if (r < 0)
            return 1;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int batch = 0;
    int have_n = 0;
    int count = 1;
    int delay = 0;
    int key = TOP_KEY_CPU;
    int reverse = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-b")) {
            batch = 1;
        } else if (wc_streq(a, "-r")) {
            reverse = 1;
        } else if (wc_streq(a, "-n") && i + 1 < argc) {
            int v = 0;
            if (ut_parse_uint(argv[++i], &v) != 0 || v <= 0) {
                ut_err("top: invalid -n value\n");
                wc_exit(2);
            }
            count = v > 50 ? 50 : v;
            have_n = 1;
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
    int interactive = !batch && !have_n && wc_isatty(STDIN_FILENO) == 1;
    if (delay == 0)
        delay = interactive ? 2 : 1;

    pv_read_users(users, (int)sizeof users);
    prev_total = 0;
    prev_n = 0;
    if (interactive) {
        for (;;) {
            snapshot(prev_n == 0, key, reverse);
            if (wait_key(delay, &key, &reverse))
                break;
            out("\033[H\033[2J");
        }
    } else {
        for (int k = 0; k < count; k++) {
            snapshot(k == 0, key, reverse);
            if (k + 1 < count) wc_sleep((unsigned long)delay * 1000UL);
        }
    }
    wc_exit(0);
}
