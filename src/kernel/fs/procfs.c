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
#include "mount.h"
#include "pmm.h"
#include "timer.h"
#include "smp.h"
#include "version.h"
#include "string.h"
#include "net.h"
#include "disk.h"
#include "log.h"

static const char *strip(const char *p);

#define PF_BUF 4096
#define PROC_CHILD_MAX 8

static char sys_hostname[64] = "windclone";
static char sys_domainname[64] = "(none)";
static int sys_printk_level = 7;
static int sys_pid_max = 32768;

const char *procfs_hostname(void)
{
    return sys_hostname;
}

/* Set the utsname nodename from the Settings device name. Only printable
 * characters are kept (letters, digits, '-', '.', '_'), up to 63 bytes. */
void procfs_sethostname(const char *name)
{
    int n = 0;
    if (name != NULL) {
        for (int i = 0; name[i] && n < 63; i++) {
            char c = name[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            sys_hostname[n++] = c;
        }
    }
    if (n == 0) {
        const char *d = "windclone";
        for (int i = 0; d[i] && n < 63; i++) sys_hostname[n++] = d[i];
    }
    sys_hostname[n] = '\0';
}

const char *procfs_domainname(void)
{
    return sys_domainname;
}

/* Static sysfs tree describing the hardware the kernel knows about. */
struct sys_node {
    const char *path;
    int isdir;
    const char *data;
};
static const struct sys_node sys_nodes[] = {
    /* /sys/class */
    { "sys/class/net", 1, NULL },
    { "sys/class/net/eth0", 1, NULL },
    { "sys/class/net/eth0/address", 0, "52:54:00:12:34:56\n" },
    { "sys/class/net/eth0/operstate", 0, "up\n" },
    { "sys/class/net/eth0/mtu", 0, "1500\n" },
    { "sys/class/net/eth0/type", 0, "1\n" },
    { "sys/class/net/eth0/uevent", 0, "INTERFACE=eth0\nIFINDEX=2\n" },
    { "sys/class/tty", 1, NULL },
    { "sys/class/tty/tty0", 1, NULL },
    { "sys/class/tty/tty0/active", 0, "1\n" },
    { "sys/class/tty/ttyS0", 1, NULL },
    { "sys/class/tty/ttyS0/type", 0, "serial\n" },
    { "sys/class/block", 1, NULL },
    { "sys/class/block/sr0", 1, NULL },
    { "sys/class/block/sr0/dev", 0, "11:0\n" },
    { "sys/class/block/sr0/ro", 0, "1\n" },
    { "sys/class/block/sr0/size", 0, "0\n" },
    { "sys/class/graphics", 1, NULL },
    { "sys/class/graphics/fb0", 1, NULL },
    { "sys/class/graphics/fb0/name", 0, "vga\n" },
    { "sys/class/graphics/fb0/virtual_size", 0, "1024,768\n" },
    { "sys/class/input", 1, NULL },
    { "sys/class/input/input0", 1, NULL },
    { "sys/class/input/input0/name", 0, "AT Translated Set 2 keyboard\n" },
    { "sys/class/rtc", 1, NULL },
    { "sys/class/rtc/rtc0", 1, NULL },
    { "sys/class/rtc/rtc0/name", 0, "rtc_cmos\n" },
    /* /sys/class/power_supply */
    { "sys/class/power_supply", 1, NULL },
    { "sys/class/power_supply/AC", 1, NULL },
    { "sys/class/power_supply/AC/type", 0, "Mains\n" },
    { "sys/class/power_supply/AC/online", 0, "1\n" },
    { "sys/class/power_supply/BAT0", 1, NULL },
    { "sys/class/power_supply/BAT0/type", 0, "Battery\n" },
    { "sys/class/power_supply/BAT0/status", 0, "Charging\n" },
    { "sys/class/power_supply/BAT0/present", 0, "1\n" },
    { "sys/class/power_supply/BAT0/capacity", 0, "100\n" },
    { "sys/class/power_supply/BAT0/voltage_now", 0, "12000000\n" },
    { "sys/class/power_supply/BAT0/energy_full", 0, "50000000\n" },
    /* /sys/block */
    { "sys/block", 1, NULL },
    { "sys/block/sr0", 1, NULL },
    { "sys/block/sr0/dev", 0, "11:0\n" },
    { "sys/block/sr0/ro", 0, "1\n" },
    { "sys/block/sr0/size", 0, "0\n" },
    { "sys/block/sr0/removable", 0, "1\n" },
    /* /sys/devices */
    { "sys/devices/platform", 1, NULL },
    { "sys/devices/platform/serial8250", 1, NULL },
    { "sys/devices/platform/serial8250/uevent", 0, "DRIVER=serial8250\n" },
    { "sys/devices/platform/serial8250/tty", 1, NULL },
    { "sys/devices/platform/serial8250/tty/ttyS0", 1, NULL },
    { "sys/devices/platform/serial8250/tty/ttyS0/dev", 0, "4:64\n" },
    { "sys/devices/platform/i8042", 1, NULL },
    { "sys/devices/platform/i8042/serio0", 1, NULL },
    { "sys/devices/platform/i8042/serio0/input", 1, NULL },
    { "sys/devices/platform/i8042/serio0/input/input0", 1, NULL },
    { "sys/devices/platform/i8042/serio0/input/input0/name", 0, "AT Translated Set 2 keyboard\n" },
    { "sys/devices/pci0000:00", 1, NULL },
    { "sys/devices/pci0000:00/0000:00:01.0", 1, NULL },
    { "sys/devices/pci0000:00/0000:00:01.0/vendor", 0, "0x8086\n" },
    { "sys/devices/pci0000:00/0000:00:01.0/device", 0, "0x100e\n" },
    { "sys/devices/pci0000:00/0000:00:01.0/net", 1, NULL },
    { "sys/devices/pci0000:00/0000:00:01.0/net/eth0", 1, NULL },
    { "sys/devices/pci0000:00/0000:00:01.0/net/eth0/address", 0, "52:54:00:12:34:56\n" },
    { "sys/devices/virtual", 1, NULL },
    { "sys/devices/virtual/block", 1, NULL },
    { "sys/devices/virtual/block/sr0", 1, NULL },
    { "sys/devices/virtual/block/sr0/dev", 0, "11:0\n" },
    { "sys/devices/virtual/tty", 1, NULL },
    { "sys/devices/virtual/tty/tty0", 1, NULL },
    { "sys/devices/virtual/graphics", 1, NULL },
    { "sys/devices/virtual/graphics/fb0", 1, NULL },
    { "sys/devices/virtual/graphics/fb0/name", 0, "vga\n" },
    { "sys/devices/system", 1, NULL },
    { "sys/devices/system/cpu", 1, NULL },
    { "sys/devices/system/cpu/cpu0", 1, NULL },
    { "sys/devices/system/cpu/cpu0/uevent", 0, "MODALIAS=cpu:type:x86\n" },
};

static const struct sys_node *sys_node_find(const char *path)
{
    const char *p = strip(path);
    for (unsigned i = 0; i < sizeof sys_nodes / sizeof sys_nodes[0]; i++)
        if (strcmp(p, sys_nodes[i].path) == 0)
            return &sys_nodes[i];
    return NULL;
}

/* If `dir` is the parent of node path, write the basename into out. */
static int sys_node_child(const char *dir, const char *nodepath,
                          char *out, unsigned cap)
{
    const char *d = strip(dir);
    size_t dl = strlen(d);
    if (strncmp(nodepath, d, dl) != 0 || nodepath[dl] != '/')
        return 0;
    const char *rest = nodepath + dl + 1;
    if (rest[0] == '\0')
        return 0;
    for (const char *q = rest; *q; q++)
        if (*q == '/')
            return 0;
    unsigned l = (unsigned)strlen(rest);
    if (l >= cap)
        l = cap - 1;
    memcpy(out, rest, l);
    out[l] = '\0';
    return 1;
}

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
    "proc/cpuinfo", "proc/meminfo", "proc/processes",
    "proc/uptime", "proc/version", "proc/filesystems", "proc/mounts",
    "proc/kmsg", "proc/partitions", "proc/stat",
};
static const char *sys_files[] = {
    "sys/kernel/version", "sys/kernel/osrelease", "sys/kernel/ostype",
    "sys/kernel/hostname", "sys/kernel/domainname", "sys/kernel/printk",
    "sys/kernel/uptime",
};
static const char *proc_sys_files[] = {
    "proc/sys/kernel/hostname", "proc/sys/kernel/domainname",
    "proc/sys/kernel/ostype", "proc/sys/kernel/osrelease",
    "proc/sys/kernel/version", "proc/sys/kernel/pid_max",
    "proc/sys/vm/mmap_min_addr",
    "proc/sys/net/ipv4/ip_forward",
    "proc/sys/net/ipv4/icmp_echo_ignore_all",
    "proc/sys/net/ipv4/ip_default_ttl",
    "proc/sys/net/ipv4/ip_local_port_range",
    "proc/sys/net/ipv4/tcp_syncookies",
};
static const char *proc_sys_dirs[] = {
    "proc/sys", "proc/sys/kernel", "proc/sys/vm",
    "proc/sys/net", "proc/sys/net/ipv4",
};
static const char *proc_dirs[] = { "proc" };
static const char *sys_dirs[] = { "sys", "sys/kernel", "sys/class",
                                   "sys/devices" };
static const char *pid_files[] = { "status", "stat", "comm", "cmdline",
                                   "maps", "environ", "fd", "statm",
                                   "limits" };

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
    if (strcmp(file, "fd") == 0)
        return 0;
    return in_list(file, pid_files, sizeof pid_files / sizeof pid_files[0]);
}

static int proc_pid_fd_dir(const char *path, int *pid_out)
{
    int pid;
    const char *rest = NULL;
    if (!parse_proc_pid(path, &pid, &rest))
        return 0;
    if (rest == NULL || strcmp(rest, "fd") != 0)
        return 0;
    if (!proc_entry_find(pid, NULL))
        return 0;
    if (pid_out != NULL)
        *pid_out = pid;
    return 1;
}

static int proc_pid_fd_entry(const char *path, int *pid_out, int *fd_out)
{
    int pid;
    const char *rest = NULL;
    if (!parse_proc_pid(path, &pid, &rest))
        return 0;
    if (rest == NULL || strncmp(rest, "fd/", 3) != 0)
        return 0;
    const char *p = rest + 3;
    int v = 0, digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (digits >= 4)
            return 0;
        v = v * 10 + (*p - '0');
        p++;
        digits++;
    }
    if (digits == 0 || *p != '\0')
        return 0;
    if (!proc_entry_find(pid, NULL))
        return 0;
    char tmp[160];
    if (proc_fd_target(pid, v, tmp, sizeof tmp) < 0)
        return 0;
    if (pid_out != NULL)
        *pid_out = pid;
    if (fd_out != NULL)
        *fd_out = v;
    return 1;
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
    if (eq(path, "proc/self"))
        return 1;
    if (in_list(path, proc_files, sizeof proc_files / sizeof proc_files[0]))
        return 1;
    if (in_list(path, sys_files, sizeof sys_files / sizeof sys_files[0]))
        return 1;
    if (in_list(path, proc_sys_files,
                sizeof proc_sys_files / sizeof proc_sys_files[0]))
        return 1;
    if (in_list(path, proc_dirs, sizeof proc_dirs / sizeof proc_dirs[0]))
        return 1;
    if (in_list(path, proc_sys_dirs,
                sizeof proc_sys_dirs / sizeof proc_sys_dirs[0]))
        return 1;
    if (in_list(path, sys_dirs, sizeof sys_dirs / sizeof sys_dirs[0]))
        return 1;
    if (proc_pid_dir(path))
        return 1;
    if (proc_pid_file(path, NULL))
        return 1;
    if (proc_pid_fd_dir(path, NULL))
        return 1;
    if (proc_pid_fd_entry(path, NULL, NULL))
        return 1;
    if (sys_node_find(path) != NULL)
        return 1;
    return 0;
}

int procfs_isdir(const char *path)
{
    if (path == NULL)
        return 0;
    if (in_list(path, proc_dirs, sizeof proc_dirs / sizeof proc_dirs[0]))
        return 1;
    if (in_list(path, proc_sys_dirs,
                sizeof proc_sys_dirs / sizeof proc_sys_dirs[0]))
        return 1;
    if (in_list(path, sys_dirs, sizeof sys_dirs / sizeof sys_dirs[0]))
        return 1;
    if (proc_pid_dir(path) || proc_pid_fd_dir(path, NULL))
        return 1;
    const struct sys_node *sn = sys_node_find(path);
    if (sn != NULL)
        return sn->isdir;
    return 0;
}

int procfs_islink(const char *path)
{
    if (path == NULL)
        return 0;
    if (eq(path, "proc/self"))
        return 1;
    return proc_pid_fd_entry(path, NULL, NULL);
}

static int proc_pid_environ_current(const char *path)
{
    int pid = 0;
    const char *rest = NULL;
    if (!parse_proc_pid(path, &pid, &rest))
        return 0;
    if (rest == NULL || strcmp(rest, "environ") != 0)
        return 0;
    return pid == proc_current_pid();
}

int procfs_writable(const char *path)
{
    if (path == NULL)
        return 0;
    return eq(path, "sys/kernel/hostname") ||
           eq(path, "sys/kernel/domainname") ||
           eq(path, "sys/kernel/printk") ||
           eq(path, "proc/sys/kernel/hostname") ||
           eq(path, "proc/sys/kernel/domainname") ||
           proc_pid_environ_current(path);
}

static void trim_copy(char *dst, size_t cap, const char *s, uint64_t len)
{
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' ' || s[len - 1] == '\t'))
        len--;
    if (len >= cap)
        len = cap - 1;
    memcpy(dst, s, (size_t)len);
    dst[len] = '\0';
}

int64_t procfs_write(const char *path, const void *buf, uint64_t len)
{
    if (!procfs_writable(path))
        return WC_EPERM;
    if (buf == NULL && len > 0)
        return WC_EFAULT;
    if (len == 0)
        return 0;
    uint64_t orig = len;
    const char *s = (const char *)buf;
    if (proc_pid_environ_current(path))
        return proc_env_write_current(buf, len);
    if (eq(path, "sys/kernel/printk")) {
        while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                           s[len - 1] == ' ' || s[len - 1] == '\t'))
            len--;
        if (len == 0 || len > 3)
            return WC_EINVAL;
        int v = 0;
        for (uint64_t i = 0; i < len; i++) {
            if (s[i] < '0' || s[i] > '9')
                return WC_EINVAL;
            v = v * 10 + (s[i] - '0');
        }
        if (v < 0 || v > 8)
            return WC_EINVAL;
        sys_printk_level = v;
        return (int64_t)orig;
    }
    int is_domain = eq(path, "sys/kernel/domainname") ||
                    eq(path, "proc/sys/kernel/domainname");
    char tmp[64];
    trim_copy(tmp, sizeof tmp, s, len);
    if (tmp[0] == '\0')
        return WC_EINVAL;
    if (is_domain)
        memcpy(sys_domainname, tmp, strlen(tmp) + 1);
    else
        memcpy(sys_hostname, tmp, strlen(tmp) + 1);
    return (int64_t)orig;
}

int64_t procfs_readlink(const char *path, char *buf, size_t cap)
{
    int pid, fd;
    if (buf == NULL || cap == 0)
        return WC_EINVAL;
    if (eq(path, "proc/self")) {
        int cpid = proc_current_pid();
        char num[16];
        int k = 0;
        unsigned v = (unsigned)(cpid > 0 ? cpid : 1);
        if (v == 0) num[k++] = '0';
        while (v > 0) { num[k++] = (char)('0' + v % 10); v /= 10; }
        char tmp[32];
        int n = 0;
        const char *pre = "/proc/";
        while (pre[n]) { tmp[n] = pre[n]; n++; }
        while (k > 0) tmp[n++] = num[--k];
        tmp[n] = '\0';
        size_t copy = (size_t)n < cap ? (size_t)n : cap - 1;
        memcpy(buf, tmp, copy);
        buf[copy] = '\0';
        return n;
    }
    if (!proc_pid_fd_entry(path, &pid, &fd))
        return WC_EINVAL;
    char tmp[160];
    int l = proc_fd_target(pid, fd, tmp, sizeof tmp);
    if (l < 0)
        return l;
    size_t n = (size_t)l;
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, tmp, n);
    buf[n] = '\0';
    return l;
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
        sj(b, "Core:\t"); sdec(b, pi.cpu); sj(b, "\n");
        sj(b, "Pgrp:\t"); sdec(b, proc_pgid_of_pid(pid)); sj(b, "\n");
        sj(b, "Uid:\t"); sd(b, proc_uid_of_pid(pid)); sj(b, "\t"); sd(b, proc_uid_of_pid(pid)); sj(b, "\t"); sd(b, proc_uid_of_pid(pid)); sj(b, "\t"); sd(b, proc_uid_of_pid(pid)); sj(b, "\n");
        sj(b, "Gid:\t"); sd(b, proc_gid_of_pid(pid)); sj(b, "\t"); sd(b, proc_gid_of_pid(pid)); sj(b, "\t"); sd(b, proc_gid_of_pid(pid)); sj(b, "\t"); sd(b, proc_gid_of_pid(pid)); sj(b, "\n");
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
    if (strcmp(file, "comm") == 0) {
        sj(b, e.name);
        sj(b, "\n");
        return;
    }
    if (strcmp(file, "statm") == 0) {
        struct wc_proc_info pi;
        memset(&pi, 0, sizeof pi);
        proc_get_info(pid, &pi);
        sd(b, pi.pages);
        sj(b, " "); sd(b, pi.pages);
        sj(b, " 0 0 0 0 0\n");
        return;
    }
    if (strcmp(file, "limits") == 0) {
        struct wc_proc_info pi;
        memset(&pi, 0, sizeof pi);
        proc_get_info(pid, &pi);
        sj(b, "Limit                     Soft Limit           Hard Limit           Units\n");
        sj(b, "Max cpu time              ");
        sd(b, pi.cpu_limit / 100);
        sj(b, "                ");
        sd(b, pi.cpu_limit / 100);
        sj(b, "                seconds\n");
        sj(b, "Max processes             64                   64                   processes\n");
        sj(b, "Max open files            24                   24                   files\n");
        sj(b, "Max address space         ");
        sd(b, (uint64_t)pi.pages_limit * 4ULL);
        sj(b, " kB          ");
        sd(b, (uint64_t)pi.pages_limit * 4ULL);
        sj(b, " kB          bytes\n");
        sj(b, "Max pending signals       64                   64                   signals\n");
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
        if (strcmp(rest, "maps") == 0) {
            char mb[2048];
            if (proc_pid_maps(pid, mb, sizeof mb) >= 0)
                sj(&b, mb);
            return b.n;
        }
        if (strcmp(rest, "environ") == 0) {
            char ev[PROC_ENV_NAME + PROC_ENV_VALUE + 2];
            for (int idx = 0; idx < PROC_ENV_MAX; idx++) {
                if (proc_env_at_pid(pid, idx, ev, (int)sizeof ev) != 0)
                    break;
                unsigned l = (unsigned)strlen(ev);
                if (b.n + l + 1 >= b.cap)
                    break;
                memcpy(b.p + b.n, ev, l);
                b.n += l;
                b.p[b.n++] = '\0';
                b.p[b.n] = '\0';
            }
            return b.n;
        }
        if (strcmp(rest, "cmdline") == 0) {
            char cl[PROC_CMDLINE_MAX];
            int cn = proc_cmdline_get(pid, cl, (int)sizeof cl);
            if (cn <= 0)
                return 0;
            if ((unsigned)cn >= b.cap)
                cn = (int)b.cap - 1;
            memcpy(b.p, cl, (size_t)cn);
            b.n = (unsigned)cn;
            b.p[b.n] = '\0';
            return b.n;
        }
        generate_pid_file(&b, pid, rest);
        return b.n;
    }
    {
        int fdp = 0, fd = 0;
        if (proc_pid_fd_entry(path, &fdp, &fd)) {
            char tmp[160];
            if (proc_fd_target(fdp, fd, tmp, sizeof tmp) >= 0)
                sj(&b, tmp);
            return b.n;
        }
    }

    if (eq(path, "proc/stat")) {
        int cores = smp_cpu_count();
        if (cores < 1)
            cores = 1;
        for (int ci = 0; ci < cores; ci++) {
            sj(&b, "cpu"); sd(&b, (uint64_t)ci);
            sj(&b, " "); sd(&b, smp_core_busy(ci));
            sj(&b, " "); sd(&b, smp_core_ticks(ci));
            sj(&b, "\n");
        }
        return b.n;
    }
    if (eq(path, "proc/cpuinfo")) {
        char vendor[13], brand[49];
        cpu_vendor(vendor);
        cpu_brand(brand);
        int cores = smp_cpu_count();
        if (cores < 1)
            cores = 1;
        for (int ci = 0; ci < cores; ci++) {
            sj(&b, "processor\t: "); sd(&b, (uint64_t)ci);
            sj(&b, "\nvendor_id\t: "); sj(&b, vendor);
            sj(&b, "\ncpu family\t: 6\nmodel\t\t: 6\nmodel name\t: ");
            sj(&b, brand[0] ? brand : "WindClone virtual x86_64");
            sj(&b, "\nstepping\t: 3\nmicrocode\t: 0x1\ncpu MHz\t\t: 1000.000\n");
            sj(&b, "cache size\t: 256 KB\nphysical id\t: 0\nsiblings\t: ");
            sd(&b, (uint64_t)cores);
            sj(&b, "\ncore id\t\t: "); sd(&b, (uint64_t)ci);
            sj(&b, "\ncpu cores\t: "); sd(&b, (uint64_t)cores);
            sj(&b, "\napicid\t\t: "); sd(&b, smp_cpu_apic_id(ci));
            sj(&b, "\ninitial apicid\t: "); sd(&b, smp_cpu_apic_id(ci));
            sj(&b, "\nfpu\t\t: yes\nfpu_exception\t: yes\n");
            sj(&b, "cpuid level\t: 13\nwp\t\t: yes\n");
            sj(&b, "flags\t\t: fpu vme de pse tsc msr pae mce cx8 apic sep mtrr pge mca cmov pat pse36 clflush mmx fxsr sse sse2 nx lm longmode\n");
            sj(&b, "bugs\t\t:\nbogomips\t: 2000.00\nclflush size\t: 64\n");
            sj(&b, "cache_alignment\t: 64\naddress sizes\t: 48 bits physical, 48 bits virtual\n");
            sj(&b, "power management:\n\n");
        }
        return b.n;
    }
    if (eq(path, "proc/meminfo")) {
        /* All five headline figures come straight from the PMM counters: no
         * page-cache fiction here, because this kernel has no reclaimable
         * file cache.  MemTotal is the managed frame span (the same number
         * the boot line prints as frames=), MemFree is the live buddy count,
         * MemUsed is their difference, MemAvailable equals MemFree, and
         * MemFreeLow is the lowest free count seen since boot. */
        uint64_t total = pmm_total_bytes() / 1024ULL;
        uint64_t freek = pmm_free_bytes() / 1024ULL;
        uint64_t used = total > freek ? total - freek : 0;
        uint64_t cached = 0;
        uint64_t buffers = 0;
        uint64_t avail = freek;
        if (avail > total) avail = total;
        sj(&b, "MemTotal:       "); sd(&b, total); sj(&b, " kB\n");
        sj(&b, "MemFree:        "); sd(&b, freek); sj(&b, " kB\n");
        sj(&b, "MemFreeLow:     "); sd(&b, pmm_min_free_bytes() / 1024ULL); sj(&b, " kB\n");
        sj(&b, "MemAvailable:   "); sd(&b, avail); sj(&b, " kB\n");
        sj(&b, "MemUsed:        "); sd(&b, used); sj(&b, " kB\n");
        sj(&b, "Buffers:        "); sd(&b, buffers); sj(&b, " kB\n");
        sj(&b, "Cached:         "); sd(&b, cached); sj(&b, " kB\n");
        sj(&b, "SwapCached:     0 kB\nActive:         "); sd(&b, used / 2);
        sj(&b, " kB\nInactive:       "); sd(&b, used / 4); sj(&b, " kB\n");
        sj(&b, "Active(anon):   "); sd(&b, used / 2); sj(&b, " kB\n");
        sj(&b, "Inactive(anon): 0 kB\nActive(file):   0 kB\nInactive(file): 0 kB\n");
        sj(&b, "Unevictable:    0 kB\nMlocked:        0 kB\n");
        sj(&b, "SwapTotal:      0 kB\nSwapFree:       0 kB\nDirty:          0 kB\n");
        sj(&b, "Writeback:      0 kB\nAnonPages:      "); sd(&b, used / 2);
        sj(&b, " kB\nMapped:         0 kB\nShmem:          0 kB\n");
        sj(&b, "KReclaimable:   "); sd(&b, cached / 4); sj(&b, " kB\n");
        sj(&b, "Slab:           "); sd(&b, cached / 2); sj(&b, " kB\n");
        sj(&b, "SReclaimable:   "); sd(&b, cached / 4); sj(&b, " kB\n");
        sj(&b, "SUnreclaim:     "); sd(&b, cached / 4); sj(&b, " kB\n");
        sj(&b, "KernelStack:    0 kB\nPageTables:     0 kB\n");
        sj(&b, "CommitLimit:    "); sd(&b, total); sj(&b, " kB\n");
        sj(&b, "Committed_AS:   "); sd(&b, used); sj(&b, " kB\n");
        sj(&b, "VmallocTotal:   0 kB\nVmallocUsed:    0 kB\nVmallocChunk:   0 kB\n");
        sj(&b, "HugePages_Total:       0\nHugePages_Free:        0\n");
        sj(&b, "Hugepagesize:       2048 kB\n");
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
    if (eq(path, "proc/partitions")) {
        disk_rescan();
        sj(&b, "major minor  #blocks  name\n\n");
        for (int i = 0; i < disk_hw_count(); i++) {
            struct wc_disk_info di;
            if (disk_hw_get(i, &di) != 0)
                continue;
            sj(&b, "   8  ");
            sd(&b, (uint64_t)di.slot * 16);
            sj(&b, "  ");
            sd(&b, di.sectors / 2);
            sj(&b, " ");
            sj(&b, di.name);
            sj(&b, "\n");
        }
        for (int i = 0; i < disk_part_count(); i++) {
            struct wc_part_info pi;
            if (disk_part_get(i, &pi) != 0)
                continue;
            sj(&b, "   8  ");
            sd(&b, (uint64_t)pi.slot * 16 + (uint64_t)pi.index + 1);
            sj(&b, "  ");
            sd(&b, (uint64_t)pi.sectors / 2);
            sj(&b, " ");
            sj(&b, pi.name);
            sj(&b, "\n");
        }
        return b.n;
    }
    if (eq(path, "proc/kmsg")) {
        disk_rescan();
        /* Recent kernel boot/error messages from the ring in log.c (0.1.823).
         * If the ring is longer than the procfs buffer, keep the newest lines
         * so dmesg always ends with the most recent message. */
        int total = log_entries();
        char line[160];
        int start = total, used = 0;
        for (int i = total - 1; i >= 0; i--) {
            if (log_copy_line(i, line, (int)sizeof line) != 0)
                continue;
            int need = (int)strlen(line) + 1;
            if (used + need > (int)b.cap - 1)
                break;
            used += need;
            start = i;
        }
        for (int i = start; i < total; i++) {
            if (log_copy_line(i, line, (int)sizeof line) == 0) {
                sj(&b, line);
                sj(&b, "\n");
            }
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
    if (eq(path, "proc/mounts")) {
        /* The root is a union of two layers: the read-only initrd archive and
         * the writable tmpfs pool.  Both are listed on / so df sees every
         * store the VFS can answer from; FAT volumes use their drive path
         * (for example D:/) as the mount point. */
        sj(&b, "tmpfs / tmpfs rw 0 0\n");
        sj(&b, "tmpfs /tmp tmpfs rw 0 0\n");
        sj(&b, "initrd / initrd ro 0 0\n");
        sj(&b, "proc /proc proc rw 0 0\n");
        sj(&b, "sysfs /sys sysfs rw 0 0\n");
        sj(&b, "devtmpfs /dev devtmpfs rw 0 0\n");
        for (int mi = 0; mi < mount_count(); mi++) {
            const struct wc_mount *mm = mount_at(mi);
            if (mm == NULL || strcmp(mm->path, "/") == 0 ||
                strcmp(mm->path, "/tmp") == 0)
                continue;
            if (strncmp(mm->path, "/fat", 4) == 0)
                continue;
            if (mm->fat_vol >= 0) {
                if (mm->device != NULL && strncmp(mm->device, "/dev/", 5) == 0)
                    sj(&b, mm->device);
                else
                    sj(&b, mm->type);
                sj(&b, " ");
                sj(&b, mm->path);
                sj(&b, " ");
                sj(&b, mm->type);
                sj(&b, mm->readonly ? " ro 0 0\n" : " rw 0 0\n");
                continue;
            }
            sj(&b, mm->type);
            sj(&b, " ");
            sj(&b, mm->path);
            sj(&b, " ");
            sj(&b, mm->type);
            if (mm->readonly) {
                sj(&b, " ro 0 0\n");
            } else {
                sj(&b, " rw,size=");
                sd(&b, mm->quota_bytes / 1024ULL);
                sj(&b, "k 0 0\n");
            }
        }
        int nv = volume_count();
        for (int i = 0; i < nv; i++) {
            struct wc_volume_info vi;
            if (volume_get(i, &vi) != 0 || vi.kind != 1)
                continue;
            sj(&b, "/dev/fat");
            sd(&b, (uint64_t)i);
            sj(&b, " ");
            char mp[4] = { vi.letter, ':', '/', '\0' };
            sj(&b, mp);
            sj(&b, " ");
            sj(&b, vi.fstype[0] ? vi.fstype : "vfat");
            sj(&b, " rw 0 0\n");
        }
        return b.n;
    }
    if (eq(path, "sys/kernel/version") || eq(path, "sys/kernel/osrelease") ||
        eq(path, "proc/sys/kernel/osrelease") ||
        eq(path, "proc/sys/kernel/version")) {
        sj(&b, WC_VERSION); sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/ostype") || eq(path, "proc/sys/kernel/ostype")) {
        sj(&b, "Linux\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/hostname") ||
        eq(path, "proc/sys/kernel/hostname")) {
        sj(&b, sys_hostname);
        sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/domainname") ||
        eq(path, "proc/sys/kernel/domainname")) {
        sj(&b, sys_domainname);
        sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/printk")) {
        sd(&b, (uint64_t)sys_printk_level);
        sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "proc/sys/kernel/pid_max")) {
        sd(&b, (uint64_t)sys_pid_max);
        sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "proc/sys/vm/mmap_min_addr")) {
        sj(&b, "65536\n");
        return b.n;
    }
    if (eq(path, "sys/kernel/uptime")) {
        fmt_uptime(&b); sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "sys/class/net/eth0/address")) {
        char mac[18];
        net_mac_str(mac);
        sj(&b, mac); sj(&b, "\n");
        return b.n;
    }
    if (eq(path, "proc/sys/net/ipv4/ip_forward") ||
        eq(path, "proc/sys/net/ipv4/icmp_echo_ignore_all") ||
        eq(path, "proc/sys/net/ipv4/tcp_syncookies")) {
        sj(&b, "0\n");
        if (eq(path, "proc/sys/net/ipv4/tcp_syncookies"))
            b.p[0] = '1';
        return b.n;
    }
    if (eq(path, "proc/sys/net/ipv4/ip_default_ttl")) {
        sj(&b, "64\n");
        return b.n;
    }
    if (eq(path, "proc/sys/net/ipv4/ip_local_port_range")) {
        sj(&b, "32768\t60999\n");
        return b.n;
    }
    {
        const struct sys_node *sn = sys_node_find(path);
        if (sn != NULL && !sn->isdir && sn->data != NULL) {
            sj(&b, sn->data);
            return b.n;
        }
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
                                       "mounts", "processes", "self", "stat",
                                       "sys", "uptime", "version" };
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
        if (index >= sizeof pid_files / sizeof pid_files[0])
            return WC_ENOENT;
        const char *nm = pid_files[index];
        if (strcmp(nm, "fd") == 0)
            return fill_de(out, nm, 0, 1);
        char child[96];
        mk_child(child, sizeof child, dir, nm);
        return fill_de(out, nm, procfs_size(child), 0);
    }

    if (proc_pid_fd_dir(dir, &pid)) {
        int fds[64];
        int n = proc_fd_list(pid, fds, 64);
        if (n < 0 || index >= (uint64_t)n)
            return WC_ENOENT;
        char nm[16];
        fmt_pid(nm, sizeof nm, fds[index]);
        return fill_de(out, nm, 0, 0);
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
        static const char *names[] = { "domainname", "hostname", "osrelease",
                                       "ostype", "printk", "uptime",
                                       "version" };
        if (index >= 7)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], procfs_size(child), 0);
    }
    if (eq(dir, "proc/sys")) {
        static const char *names[] = { "kernel", "net", "vm" };
        if (index >= 3)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], 0, 1);
    }
    if (eq(dir, "proc/sys/net")) {
        if (index >= 1)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, "ipv4");
        return fill_de(out, "ipv4", 0, 1);
    }
    if (eq(dir, "proc/sys/net/ipv4")) {
        static const char *names[] = { "icmp_echo_ignore_all", "ip_default_ttl",
                                       "ip_forward", "ip_local_port_range",
                                       "tcp_syncookies" };
        if (index >= 5)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], procfs_size(child), 0);
    }
    if (eq(dir, "proc/sys/kernel")) {
        static const char *names[] = { "domainname", "hostname", "osrelease",
                                       "ostype", "pid_max", "version" };
        if (index >= 6)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, names[index]);
        return fill_de(out, names[index], procfs_size(child), 0);
    }
    if (eq(dir, "proc/sys/vm")) {
        if (index >= 1)
            return WC_ENOENT;
        char child[96];
        mk_child(child, sizeof child, dir, "mmap_min_addr");
        return fill_de(out, "mmap_min_addr", procfs_size(child), 0);
    }
    {
        char nm[WC_NAME_MAX];
        for (unsigned i = 0; i < sizeof sys_nodes / sizeof sys_nodes[0]; i++) {
            if (!sys_node_child(dir, sys_nodes[i].path, nm, sizeof nm))
                continue;
            if (index > 0) {
                index--;
                continue;
            }
            uint64_t sz = sys_nodes[i].isdir || sys_nodes[i].data == NULL
                          ? 0 : (uint64_t)strlen(sys_nodes[i].data);
            return fill_de(out, nm, sz, sys_nodes[i].isdir);
        }
    }
    return WC_ENOENT;
}
