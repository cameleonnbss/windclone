/* WindClone — /bin/top: process and memory snapshot from kernel state. */
#include "utools.h"

static void out(const char *s) { wc_write(STDOUT_FILENO, s, wc_strlen(s)); }
static void out_num(long v)
{
    char b[24];
    int n = 0;
    if (v < 0) { wc_write(STDOUT_FILENO, "-", 1); v = -v; }
    if (v == 0) b[n++] = '0';
    while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) { char c = b[--n]; wc_write(STDOUT_FILENO, &c, 1); }
}
static void pad(long v, int w)
{
    char b[24]; int n = 0;
    if (v < 0) v = 0;
    if (v == 0) b[n++] = '0';
    while (v > 0) { b[n++] = (char)('0' + v % 10); v /= 10; }
    for (int k = n; k < w; k++) wc_write(STDOUT_FILENO, " ", 1);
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
    buf[n] = 0;
    wc_write(STDOUT_FILENO, buf, (unsigned long)n);
}
static void snapshot(void)
{
    out("top - WindClone\n");
    out("uptime: ");
    show_file("/proc/uptime");
    show_file("/proc/meminfo");
    struct wc_proc_entry list[32];
    long n = wc_proc_list(list, 32);
    if (n < 0) n = 0;
    if (n > 32) n = 32;
    out("  PID  PPID STAT NAME\n");
    for (long i = 0; i < n; i++) {
        pad(list[i].pid, 5); out(" "); pad(list[i].ppid, 5); out(" ");
        char st = '?';
        if (list[i].state == 1 || list[i].state == 2) st = 'R';
        else if (list[i].state == 3) st = 'Z';
        else if (list[i].state == 4) st = 'S';
        else if (list[i].state == 5) st = 'K';
        wc_write(STDOUT_FILENO, &st, 1);
        out("    "); out(list[i].name); out("\n");
    }
    out("top: ");
    out_num(n);
    out(" processes\n");
}
void _start(int argc, char **argv)
{
    int count = 1;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-n") && i + 1 < argc) {
            int v = 0;
            ut_parse_uint(argv[i + 1], &v);
            if (v > 0) count = v > 10 ? 10 : v;
            i++;
        }
    }
    for (int k = 0; k < count; k++) {
        snapshot();
        if (k + 1 < count) wc_sleep(1000);
    }
    wc_exit(0);
}
