/* WindClone — dynamic procfs/sysfs. See procfs.h.
 * Everything is generated on read from live kernel state: the process table
 * (per-pid directories), PMM counters, PIT ticks, CPUID and WC_VERSION.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "procfs.h"
#include "wcabi.h"
#include "proc.h"
#include "pmm.h"
#include "timer.h"
#include "version.h"
#include "string.h"

#define PF_BUF 4096
#define PROC_CHILD_MAX 4

static const char *strip(const char *p)
{
    if (p == NULL)
        return "";
    while (p[0] == '/' && p[1] != '\0')
        p++;
    return p;
}

static int eq(const char *a, const char *b)
{
    return strcmp(strip(a), b) == 0;
}

static const char *proc_files[] = {
    "proc/cpuinfo", "proc/meminfo", "proc/processes", "proc/self",
    "proc/uptime", "proc/version", "proc/filesystems",
};
static const char *sys_files[] = {
    "sys/kernel/version", "sys/kernel/osrelease", "sys/kernel/ostype",
    "sys/kernel/hostname", "sys/kernel/uptime",
};
static const char *proc_dirs[] = { "proc" };
static const char *sys_dirs[] = { "sys", "sys/kernel", "sys/class",
                                   "sys/devices" };
static const char *pid_files[] = { "status", "stat", "comm", "cmdline" };

static int in_list(const char *path, const char *const *list, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (eq(path, list[i]))
            return 1;
    return 0;
}

static int proc_entry_find(int pid, struct wc_proc_entry *out)
{
    struct wc_proc_entry list[PROC_MAX];
    int n = proc_list_entries(list, PROC_MAX);
    for (int i = 0; i < n; i++) {
        if (list[i].pid == pid) {
            if (out != NULL)
                *out = list[i];
            return 1;
        }
    }
    return 0;
}

/* Parse "proc/<digits>[/<file>]". Returns 1 with pid and optional rest pointer
 * (empty string for the directory, child name otherwise). */
static int parse_proc_pid(const char *path, int *pid, const char **rest)
{
    const char *p = strip(path);
    if (strncmp(p, "proc/", 5) != 0)
        return 0;
    p += 5;
    int v = 0, digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (digits >= 6)
            return 0;
        v = v * 10 + (*p - '0');
        p++;
        digits++;
    }
    if (digits == 0 || v <= 0)
        return 0;
    if (*p != '\0' && *p != '/')
        return 0;
    *pid = v;
    if (rest != NULL)
        *rest = (*p == '/') ? p + 1 : p;
    return 1;
}

static int pid_file_ok(const char *file)
{
    return in_list(file, pid_files, sizeof pid_files / sizeof pid_files[0]);
}

static int proc_pid_dir(const char *path)
{
    int pid;
    const char *rest = NULL;
    if (!parse_proc_pid(path, &pid, &rest))
        return 0;
    if (rest == NULL || rest[0] != '\0')
        return 0;
    return proc_entry_find(pid, NULL);
}

static int proc_pid_file(const char *path, int *pid_out)
{
    int pid;
    const char *rest = NULL;
    if (!parse_proc_pid(path, &pid, &rest))
        return 0;
    if (rest == NULL || rest[0] == '\0' || !pid_file_ok(rest))
        return 0;
    if (!proc_entry_find(pid, NULL))
        return 0;
    if (pid_out != NULL)
        *pid_out = pid;
    return 1;
}

int procfs_exists(const char *path)
{
    if (path == NULL)
        return 0;
    if (in_list(path, proc_files, sizeof proc_files / sizeof proc_files[0]))
        return 1;
    if (in_list(path, sys_files, sizeof sys_files / sizeof sys_files[0]))
        return 1;
    if (in_list(path, proc_dirs, sizeof proc_dirs / sizeof proc_dirs[0]))
        return 1;
    if (in_list(path, sys_dirs, sizeof sys_dirs / sizeof sys_dirs[0]))
        return 1;
    if (proc_pid_dir(path))
        return 1;
    if (proc_pid_file(path, NULL))
        return 1;
    return 0;
}

int procfs_isdir(const char *path)
{
    if (path == NULL)
        return 0;
    if (in_list(path, proc_dirs, sizeof proc_dirs / sizeof proc_dirs[0]))
        return 1;
    if (in_list(path, sys_dirs, sizeof sys_dirs / sizeof sys_dirs[0]))
        return 1;
    return proc_pid_dir(path);
}

/* --- tiny append-only formatter --------------------------------------- */

struct sbuf { char *p; unsigned n, cap; };
static void sj(struct sbuf *b, const char *s)
{
    while (*s != '\0' && b->n + 1 < b->cap)
        b->p[b->n++] = *s++;
    b->p[b->n] = '\0';
}
static void sd(struct sbuf *b, uint64_t v)
{
    char d[24];
    int k = 0;
    if (v == 0)
        d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && b->n + 1 < b->cap)
        b->p[b->n++] = d[--k];
    b->p[b->n] = '\0';
}
static void sdec(struct sbuf *b, int64_t v)
{
    if (v < 0) {
        sj(b, "-");
        sd(b, (uint64_t)(-v));
    } else {
        sd(b, (uint64_t)v);
    }
}
static char state_letter(int st)
{
    switch (st) {
    case PROC_READY:
    case PROC_RUNNING: return 'R';
    case PROC_EXITED:  return 'Z';
    case PROC_BLOCKED:
    case PROC_KERNEL:  return 'S';
    default:           return '?';
    }
}
static void cpu_vendor(char out[13])
{
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    (void)a;
    out[0] = (char)(b & 0xFF); out[1] = (char)((b >> 8) & 0xFF);
    out[2] = (char)((b >> 16) & 0xFF); out[3] = (char)((b >> 24) & 0xFF);
    out[4] = (char)(d & 0xFF); out[5] = (char)((d >> 8) & 0xFF);
    out[6] = (char)((d >> 16) & 0xFF); out[7] = (char)((d >> 24) & 0xFF);
    out[8] = (char)(c & 0xFF); out[9] = (char)((c >> 8) & 0xFF);
    out[10] = (char)((c >> 16) & 0xFF); out[11] = (char)((c >> 24) & 0xFF);
    out[12] = '\0';
    for (int i = 0; i < 12; i++)
        if (out[i] < 32 || out[i] > 126)
            out[i] = '?';
}

static void cpu_brand(char out[49])
{
    uint32_t regs[4];
    __asm__ volatile("cpuid" : "=a"(regs[0]), "=b"(regs[1]),
                     "=c"(regs[2]), "=d"(regs[3]) : "a"(0x80000000u));
    out[0] = '\0';
    if (regs[0] < 0x80000004u)
        return;
    uint32_t words[12];
    for (unsigned i = 0; i < 3; i++) {
        uint32_t eax = 0x80000002u + i;
        uint32_t a, b, c, d;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(eax));
        words[i * 4 + 0] = a; words[i * 4 + 1] = b;
        words[i * 4 + 2] = c; words[i * 4 + 3] = d;
    }
    unsigned k = 0;
    int started = 0;
    for (unsigned i = 0; i < 12; i++) {
        for (int j = 0; j < 4 && k < 48; j++) {
            char ch = (char)((words[i] >> (j * 8)) & 0xFF);
            if (!started && ch == ' ')
                continue;
            started = 1;
            if (ch < 32 || ch > 126)
                ch = ' ';
            out[k++] = ch;
        }
    }
    while (k > 0 && out[k - 1] == ' ')
        k--;
    out[k] = '\0';
    if (k == 0)
        sj(&(struct sbuf){ out, 0, 49 }, "WindClone virtual x86_64");
}

static void fmt_uptime(struct sbuf *b)
{
    uint64_t t = timer_ticks();
    sd(b, t / 100);
    sj(b, ".");
    if (t % 100 < 10) sj(b, "0");
    sd(b, t % 100);
}

static void generate_pid_file(struct sbuf *b, int pid, const char *file)
{
    struct wc_proc_entry e;
    if (!proc_entry_find(pid, &e))
        return;
    if (strcmp(file, "status") == 0) {
        struct wc_proc_info pi;
        memset(&pi, 0, sizeof pi);
        proc_get_info(pid, &pi);
        uint64_t kb = pi.pages * 4ULL;
        sj(b, "Name:\t"); sj(b, e.name); sj(b, "\n");
        sj(b, "State:\t");
        { char sc[2] = { state_letter(e.state), '\0' }; sj(b, sc); }
        sj(b, " ("); sj(b, proc_state_name(e.state)); sj(b, ")\n");
        sj(b, "Pid:\t"); sdec(b, e.pid); sj(b, "\n");
        sj(b, "PPid:\t"); sdec(b, e.ppid); sj(b, "\n");
        sj(b, "Pgrp:\t"); sdec(b, proc_pgid_of_pid(pid)); sj(b, "\n");
        sj(b, "Uid:\t0\t0\t0\t0\n");
        sj(b, "Gid:\t0\t0\t0\t0\n");
        sj(b, "VmSize:\t"); sd(b, kb); sj(b, " kB\n");
        sj(b, "VmRSS:\t"); sd(b, kb); sj(b, " kB\n");
        sj(b, "Threads:\t1\n");
        return;
    }
    if (strcmp(file, "stat") == 0) {
        struct wc_proc_info pi;
        memset(&pi, 0, sizeof pi);
        proc_get_info(pid, &pi);
        sdec(b, e.pid);
        sj(b, " ("); sj(b, e.name); sj(b, ") ");
        { char sc[2] = { state_letter(e.state), '\0' }; sj(b, sc); }
        sj(b, " "); sdec(b, e.ppid);
        sj(b, " "); sdec(b, proc_pgid_of_pid(pid));
        sj(b, " 0 0 0 0 0 0 0 0 0 0 ");
        sd(b, pi.cpu_ticks);
        sj(b, " 0 0 "); sdec(b, pi.priority);
        sj(b, " 0 1 0 0 ");
        sd(b, pi.pages * 4096ULL);
        sj(b, " "); sd(b, pi.pages);
        sj(b, "\n");
        return;
    }
    if (strcmp(file, "comm") == 0 || strcmp(file, "cmdline") == 0) {
        sj(b, e.name);
        sj(b, "\n");
        return;
    }
}

static unsigned generate(char *out, unsigned cap, const char *path)
{
    struct sbuf b = { out, 0, cap };
    out[0] = '\0';

    int pid = 0;
    if (proc_pid_file(path, &pid)) {
        const char *rest = "";
        parse_proc_pid(path, &pid, &rest);
        generate_pid_file(&b, pid, rest);
        return b.n;
    }

    if (eq(path, "proc/cpuinfo")) {
        char vendor[13], brand[49];
        cpu_vendor(vendor);
        cpu_brand(brand);
        sj(&b, "processor\t: 0\nvendor_id\t: "); sj(&b, vendor);
        sj(&b, "\nmodel name\t: "); sj(&b, brand[0] ? brand : "WindClone virtual x86_64");
        sj(&b, "\ncpu MHz\t\t: 1000.000\ncache size\t: 0 KB\n");
        sj(&b, "flags\t\t: fpu fxsr sse sse2 nx lm longmode pse pge pae tsc msr\n");
        sj(&b, "address sizes\t: 48 bits physical, 48 bits virtual\n\n");
        return b.n;
    }
    if (eq(path, "proc/meminfo")) {
        uint64_t total = pmm_total_frames() * 4;
        uint64_t freek = pmm_free_frames() * 4;
        uint64_t used = total > freek ? total - freek : 0;
        sj(&b, "MemTotal:       "); sd(&b, total); sj(&b, " kB\n");
        sj(&b, "MemFree:        "); sd(&b, freek); sj(&b, " kB\n");
        sj(&b, "MemAvailable:   "); sd(&b, freek); sj(&b, " kB\n");
        sj(&b, "MemUsed:        "); sd(&b, used); sj(&b, " kB\n");
        sj(&b, "Buffers:        0 kB\nCached:         0 kB\n");
        sj(&b, "SwapTotal:      0 kB\nSwapFree:       0 kB\n");
        return b.n;
    }
    if (eq(path, "proc/processes")) {
        struct wc_proc_entry list[PROC_MAX];
        int n = proc_list_entries(list, PROC_MAX);
        sj(&b, "PID\tPPID\tSTATE\tNAME\n");
        for (int i = 0; i < n; i++) {
            sdec(&b, list[i].pid); sj(&b, "\t");
            sdec(&b, list[i].ppid); sj(&b, "\t");
            sj(&b, proc_state_name(list[i].state)); sj(&b, "\t");
            sj(&b, list[i].name); sj(&b, "\n");
        }
        return b.n;
    }
    if (eq(path, "proc/uptime")) {
        fmt_uptime(&b); sj(&b, " "); fmt_uptime(&b); sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "proc/version")) {
        sj(&b, "Linux version "); sj(&b, WC_VERSION);
        sj(&b, " (WindClone Unix) #1 SMP x86_64\n");
        return b.n;
    }
    if (eq(path, "proc/filesystems")) {
        sj(&b, "nodev\tproc\nnodev\tsysfs\nnodev\ttmpfs\nnodev\tdevtmpfs\n");
        sj(&b, "\tinitrd\n\tvfs\n\tfat\n");
        return b.n;
    }
    if (eq(path, "proc/self")) {
        struct wc_proc_info pi;
        memset(&pi, 0, sizeof pi);
        if (proc_get_info(0, &pi) != 0) {
            pi.pid = proc_current_pid();
            pi.ppid = proc_current_ppid();
            pi.state = 2;
        }
        sj(&b, "pid: "); sd(&b, (uint64_t)pi.pid);
        sj(&b, "\nppid: "); sd(&b, (uint64_t)pi.ppid);
        sj(&b, "\nname: "); sj(&b, proc_current_name());
        sj(&b, "\nstate: "); sj(&b, proc_state_name(pi.state));
        sj(&b, "\ncwd: "); sj(&b, proc_getcwd());
        sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/version") || eq(path, "sys/kernel/osrelease")) {
        sj(&b, WC_VERSION); sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/ostype")) {
        sj(&b, "Linux\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/hostname")) {
        sj(&b, "windclone\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/uptime")) {
        fmt_uptime(&b); sj(&b, "\n");
        return b.n;
    }
    return 0;
}

uint64_t procfs_size(const char *path)
{
    char tmp[PF_BUF];
    return generate(tmp, sizeof tmp, path);
}

int64_t procfs_read(const char *path, uint64_t off, void *buf, uint64_t len)
{
    char tmp[PF_BUF];
    unsigned n = generate(tmp, sizeof tmp, path);
    if (off >= n)
        return 0;
    uint64_t avail = n - off;
    uint64_t take = len < avail ? len : avail;
    memcpy(buf, tmp + off, (size_t)take);
    return (int64_t)take;
}

static int fill_de(struct wc_dirent *out, const char *name, uint64_t size,
                   int is_dir)
{
    memset(out, 0, sizeof *out);
    unsigned l = (unsigned)strlen(name);
    if (l >= WC_NAME_MAX)
        l = WC_NAME_MAX - 1;
    for (unsigned i = 0; i < l; i++)
        out->name[i] = name[i];
    out->name[l] = '\0';
    out->namelen = l;
    out->size = size;
    out->flags = is_dir ? WC_ENTRY_DIR : 0;
    return 0;
}

static void mk_child(char *out, unsigned cap, const char *dir, const char *name)
{
    unsigned k = 0;
    const char *d = strip(dir);
    while (*d && k + 1 < cap) out[k++] = *d++;
    if (k + 1 < cap && k > 0 && out[k - 1] != '/') out[k++] = '/';
    while (*name && k + 1 < cap) out[k++] = *name++;
    out[k] = '\0';
}

static void fmt_pid(char *out, int n, int pid)
{
    char rev[12];
    int k = 0;
    unsigned v = (unsigned)pid;
    if (v == 0) rev[k++] = '0';
    while (v > 0) { rev[k++] = (char)('0' + v % 10); v /= 10; }
    int o = 0;
    while (k > 0 && o + 1 < n) out[o++] = rev[--k];
    out[o] = '\0';
}

int64_t procfs_readdir(const char *dir, uint64_t index, struct wc_dirent *out)
{
    if (dir == NULL || out == NULL)
        return WC_EINVAL;
    if (eq(dir, "/"))
        return WC_ENOENT;

    if (eq(dir, "proc")) {
        static const char *names[] = { "cpuinfo", "filesystems", "meminfo",
                                       "processes", "self", "uptime",
                                       "version" };
        unsigned nf = sizeof names / sizeof names[0];
        if (index < nf) {
            char child[64];
            mk_child(child, sizeof child, dir, names[index]);
            return fill_de(out, names[index], procfs_size(child),
                           procfs_isdir(child));
        }
        struct wc_proc_entry list[PROC_MAX];
        int n = proc_list_entries(list, PROC_MAX);
        uint64_t want = index - nf;
        for (int i = 0; i < n; i++) {
            if (want-- == 0) {
                char nm[16];
                fmt_pid(nm, sizeof nm, list[i].pid);
                return fill_de(out, nm, 0, 1);
            }
        }
        return WC_ENOENT;
    }

    int pid;
    const char *rest = NULL;
    if (parse_proc_pid(dir, &pid, &rest) && rest != NULL &&
        rest[0] == '\0' && proc_entry_find(pid, NULL)) {
        if (index >= PROC_CHILD_MAX)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, pid_files[index]);
        return fill_de(out, pid_files[index], procfs_size(child), 0);
    }

    if (eq(dir, "sys")) {
        static const char *names[] = { "class", "devices", "kernel" };
        if (index >= 3)
            return WC_ENOENT;
        char child[64];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], 0, 1);
    }
    if (eq(dir, "sys/kernel")) {
        static const char *names[] = { "hostname", "osrelease", "ostype",
                                       "uptime", "version" };
        if (index >= 5)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], procfs_size(child), 0);
    }
    return WC_ENOENT;
}
