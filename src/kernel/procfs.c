/* WindClone — procfs/sysfs implementation. See procfs.h.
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
    "proc/cpuinfo", "proc/meminfo", "proc/uptime", "proc/self",
    "proc/version", "proc/filesystems",
};
static const char *sys_files[] = {
    "sys/kernel/version", "sys/kernel/osrelease", "sys/kernel/ostype",
    "sys/kernel/hostname",
};
static const char *proc_dirs[] = { "proc", "sys", "sys/kernel", "sys/class",
                                   "sys/devices" };

static int in_list(const char *path, const char *const *list, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (eq(path, list[i]))
            return 1;
    return 0;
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
    return 0;
}

int procfs_isdir(const char *path)
{
    if (path == NULL)
        return 0;
    return in_list(path, proc_dirs, sizeof proc_dirs / sizeof proc_dirs[0]);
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

static unsigned generate(char *out, unsigned cap, const char *path)
{
    struct sbuf b = { out, 0, cap };
    out[0] = '\0';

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
        sj(&b, "MemTotal:       "); sd(&b, total); sj(&b, " kB\n");
        sj(&b, "MemFree:        "); sd(&b, freek); sj(&b, " kB\n");
        sj(&b, "MemAvailable:   "); sd(&b, freek); sj(&b, " kB\n");
        sj(&b, "Buffers:        0 kB\nCached:         0 kB\n");
        sj(&b, "SwapTotal:      0 kB\nSwapFree:       0 kB\n");
        return b.n;
    }
    if (eq(path, "proc/uptime")) {
        uint64_t t = timer_ticks();
        sj(&b, ""); sd(&b, t / 100);
        sj(&b, "."); if (t % 100 < 10) sj(&b, "0"); sd(&b, t % 100);
        sj(&b, " "); sd(&b, t / 100);
        sj(&b, "."); if (t % 100 < 10) sj(&b, "0"); sd(&b, t % 100);
        sj(&b, "\n");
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
        sj(&b, "WindClone\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/hostname")) {
        sj(&b, "windclone\n");
        return b.n;
    }
    return 0;
}

uint64_t procfs_size(const char *path)
{
    char tmp[1024];
    return generate(tmp, sizeof tmp, path);
}

int64_t procfs_read(const char *path, uint64_t off, void *buf, uint64_t len)
{
    char tmp[1024];
    unsigned n = generate(tmp, sizeof tmp, path);
    if (off >= n)
        return 0;
    uint64_t avail = n - off;
    uint64_t take = len < avail ? len : avail;
    memcpy(buf, tmp + off, (size_t)take);
    return (int64_t)take;
}

int64_t procfs_readdir(const char *dir, uint64_t index, struct wc_dirent *out)
{
    if (dir == NULL || out == NULL)
        return WC_EINVAL;
    const char *list[8];
    int n = 0;

    if (eq(dir, "/")) {
        /* root listing is assembled by unixfs, not here */
        return WC_ENOENT;
    }
    if (eq(dir, "proc")) {
        list[n++] = "cpuinfo"; list[n++] = "filesystems";
        list[n++] = "meminfo"; list[n++] = "self";
        list[n++] = "uptime";  list[n++] = "version";
    } else if (eq(dir, "sys")) {
        list[n++] = "class"; list[n++] = "devices"; list[n++] = "kernel";
    } else if (eq(dir, "sys/kernel")) {
        list[n++] = "hostname"; list[n++] = "osrelease";
        list[n++] = "ostype";   list[n++] = "version";
    } else {
        return WC_ENOENT;
    }
    if (index >= (uint64_t)n)
        return WC_ENOENT;
    memset(out, 0, sizeof *out);
    const char *nm = list[index];
    unsigned l = (unsigned)strlen(nm);
    for (unsigned i = 0; i < l; i++)
        out->name[i] = nm[i];
    out->name[l] = '\0';
    out->namelen = l;
    if (eq(dir, "sys/kernel")) {
        char child[64];
        unsigned k = 0;
        const char *pre = "sys/kernel/";
        while (*pre && k + 1 < sizeof child) child[k++] = *pre++;
        for (unsigned i = 0; i < l && k + 1 < sizeof child; i++) child[k++] = nm[i];
        child[k] = '\0';
        out->size = procfs_size(child);
    } else {
        out->flags = WC_ENTRY_DIR;
    }
    return 0;
}
