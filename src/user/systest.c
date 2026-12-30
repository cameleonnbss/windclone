/* WindClone — /bin/systest: /proc/<pid>/fd, /proc/<pid>/maps and /sys.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void dec(char *dst, long v)
{
    char rev[24];
    int k = 0;
    unsigned long u = (unsigned long)(v < 0 ? -v : v);
    if (u == 0)
        rev[k++] = '0';
    while (u > 0) { rev[k++] = (char)('0' + u % 10); u /= 10; }
    int o = 0;
    if (v < 0) dst[o++] = '-';
    while (k > 0) dst[o++] = rev[--k];
    dst[o] = '\0';
}

static void hex(char *dst, unsigned long v)
{
    char rev[20];
    int k = 0;
    if (v == 0) rev[k++] = '0';
    while (v > 0) { rev[k++] = "0123456789abcdef"[v & 15]; v >>= 4; }
    int o = 0;
    while (k > 0) dst[o++] = rev[--k];
    dst[o] = '\0';
}

static int contains(const char *hay, const char *needle)
{
    unsigned nl = wc_strlen(needle);
    if (nl == 0)
        return 1;
    for (unsigned i = 0; hay[i] != '\0'; i++) {
        unsigned j = 0;
        while (j < nl && hay[i + j] == needle[j])
            j++;
        if (j == nl)
            return 1;
    }
    return 0;
}

static int read_all(const char *path, char *buf, unsigned cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return -1;
    long n = wc_read(fd, buf, cap - 1);
    wc_close(fd);
    if (n < 0)
        return -1;
    buf[n] = '\0';
    return (int)n;
}

static int find_entry(const char *dir, const char *want)
{
    struct wc_dirent de;
    for (unsigned long i = 0; wc_readdir(dir, i, &de) == 0; i++) {
        if (wc_streq(de.name, want))
            return 1;
    }
    return 0;
}

static int test_proc_fd(void)
{
    long pid = wc_getpid();
    /* build /proc/<pid>/fd */
    char path[96];
    const char *pre = "/proc/";
    unsigned k = 0;
    while (pre[k]) { path[k] = pre[k]; k++; }
    char num[24];
    dec(num, pid);
    for (unsigned i = 0; num[i]; i++) path[k++] = num[i];
    const char *post = "/fd";
    for (unsigned i = 0; post[i]; i++) path[k++] = post[i];
    path[k] = '\0';
    if (!ut_is_dir(path))
        return 1;

    long f = wc_open_flags("/tmp/systest-fd", WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (f < 0)
        return 2;
    int pp[2];
    if (wc_pipe(pp) != 0) {
        wc_close(f);
        return 3;
    }
    char fdn[24], pfn[24];
    dec(fdn, f);
    dec(pfn, pp[0]);
    if (!find_entry(path, fdn) || !find_entry(path, pfn) ||
        !find_entry(path, "0") || !find_entry(path, "1") ||
        !find_entry(path, "2")) {
        wc_close(f);
        wc_close(pp[0]);
        wc_close(pp[1]);
        return 4;
    }
    /* readlink /proc/<pid>/fd/<file fd> -> opened path */
    char linkp[112], target[128];
    unsigned l = 0;
    while (path[l]) { linkp[l] = path[l]; l++; }
    linkp[l++] = '/';
    for (unsigned i = 0; fdn[i]; i++) linkp[l++] = fdn[i];
    linkp[l] = '\0';
    target[0] = '\0';
    long rl = wc_readlink(linkp, target, sizeof target);
    if (rl <= 0 || !wc_streq(target, "/tmp/systest-fd")) {
        wc_close(f);
        wc_close(pp[0]);
        wc_close(pp[1]);
        return 5;
    }
    /* readlink pipe fd -> pipe:[id] */
    l = 0;
    while (path[l]) { linkp[l] = path[l]; l++; }
    linkp[l++] = '/';
    for (unsigned i = 0; pfn[i]; i++) linkp[l++] = pfn[i];
    linkp[l] = '\0';
    rl = wc_readlink(linkp, target, sizeof target);
    if (rl <= 0 || !contains(target, "pipe:[")) {
        wc_close(f);
        wc_close(pp[0]);
        wc_close(pp[1]);
        return 6;
    }
    struct wc_stat st;
    if (wc_lstat(linkp, &st) != 0 || st.type != WC_ENTRY_LINK) {
        wc_close(f);
        wc_close(pp[0]);
        wc_close(pp[1]);
        return 7;
    }
    wc_close(pp[0]);
    wc_close(pp[1]);
    wc_close(f);
    wc_unlink("/tmp/systest-fd");
    out("systest: proc fd ok\n");
    return 0;
}

static int test_proc_maps(void)
{
    unsigned char *p = (unsigned char *)wc_mmap(0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 1;
    p[0] = 1;
    p[4096] = 2;
    long pid = wc_getpid();
    char path[64];
    unsigned k = 0;
    const char *pre = "/proc/";
    while (pre[k]) { path[k] = pre[k]; k++; }
    char num[24];
    dec(num, pid);
    for (unsigned i = 0; num[i]; i++) path[k++] = num[i];
    const char *post = "/maps";
    for (unsigned i = 0; post[i]; i++) path[k++] = post[i];
    path[k] = '\0';
    char buf[3000];
    if (read_all(path, buf, sizeof buf) <= 0) {
        wc_munmap(p, 8192);
        return 2;
    }
    char h[24];
    hex(h, (unsigned long)p);
    if (!contains(buf, h) || !contains(buf, "rw-p") ||
        !contains(buf, "[anon]") || !contains(buf, "[stack]") ||
        !contains(buf, "[image]")) {
        wc_munmap(p, 8192);
        return 3;
    }
    wc_munmap(p, 8192);
    out("systest: proc maps ok\n");
    return 0;
}

static int test_sys_write(void)
{
    char buf[128];
    if (read_all("/sys/kernel/hostname", buf, sizeof buf) <= 0)
        return 1;
    /* 0.1.719 desktop settings apply the default device name WINDCLONE-PC;
     * the initrd console default is lowercase.  Accept both spellings. */
    if (!contains(buf, "windclone") && !contains(buf, "WINDCLONE"))
        return 2;
    long fd = wc_open_flags("/sys/kernel/hostname", WC_O_WRONLY);
    if (fd < 0)
        return 3;
    const char *name = "windclone-sys\n";
    if (wc_write(fd, name, wc_strlen(name)) != (long)wc_strlen(name)) {
        wc_close(fd);
        return 4;
    }
    wc_close(fd);
    if (read_all("/sys/kernel/hostname", buf, sizeof buf) <= 0)
        return 5;
    if (!wc_streq(buf, "windclone-sys\n"))
        return 6;
    struct wc_utsname u;
    if (wc_uname(&u) != 0 || !wc_streq(u.nodename, "windclone-sys"))
        return 7;
    /* read-only sys files refuse writes */
    if (wc_open_flags("/sys/kernel/ostype", WC_O_WRONLY) >= 0)
        return 8;
    /* restore the default name */
    fd = wc_open_flags("/sys/kernel/hostname", WC_O_WRONLY);
    if (fd < 0)
        return 9;
    const char *back = "windclone\n";
    if (wc_write(fd, back, wc_strlen(back)) != (long)wc_strlen(back)) {
        wc_close(fd);
        return 10;
    }
    wc_close(fd);
    out("systest: sys hostname write ok\n");
    return 0;
}

static int test_sys_tree(void)
{
    if (!ut_is_dir("/sys/class") || !ut_is_dir("/sys/devices"))
        return 1;
    if (!ut_is_dir("/sys/class/net") || !ut_is_dir("/sys/class/net/eth0"))
        return 2;
    if (!ut_is_dir("/sys/class/tty/tty0") ||
        !ut_is_dir("/sys/class/block/sr0"))
        return 3;
    char buf[128];
    if (read_all("/sys/class/net/eth0/address", buf, sizeof buf) <= 0)
        return 4;
    if (!contains(buf, ":"))
        return 5;
    if (read_all("/sys/class/tty/tty0/active", buf, sizeof buf) <= 0)
        return 6;
    if (!ut_is_dir("/sys/devices/platform/serial8250/tty/ttyS0") ||
        !ut_is_dir("/sys/devices/platform/i8042/serio0/input/input0"))
        return 7;
    if (read_all("/sys/devices/pci0000:00/0000:00:01.0/vendor",
                 buf, sizeof buf) <= 0)
        return 8;
    if (!contains(buf, "0x8086"))
        return 9;
    if (!find_entry("/sys/class", "net") || !find_entry("/sys/class", "tty") ||
        !find_entry("/sys/class", "block"))
        return 10;
    if (!find_entry("/sys/class/net", "eth0") ||
        !find_entry("/sys/class/net/eth0", "address"))
        return 11;
    if (!find_entry("/sys/devices", "platform") ||
        !find_entry("/sys/devices", "virtual"))
        return 12;
    if (!find_entry("/sys/devices/platform", "i8042") ||
        !find_entry("/sys/devices/platform", "serial8250"))
        return 13;
    out("systest: sys tree ok\n");
    return 0;
}

static int test_truncate(void)
{
    const char *path = "/tmp/systest-trunc";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    if (wc_write(fd, "abcdef", 6) != 6) {
        wc_close(fd);
        return 2;
    }
    wc_close(fd);
    if (wc_truncate(path, 3) != 0)
        return 3;
    char buf[16];
    if (read_all(path, buf, sizeof buf) != 3 || !wc_streq(buf, "abc"))
        return 4;
    if (wc_truncate(path, 8) != 0)
        return 5;
    struct wc_stat st;
    if (wc_stat(path, &st) != 0 || st.size != 8)
        return 6;
    fd = wc_open(path);
    if (fd < 0)
        return 7;
    long n = wc_read(fd, buf, 8);
    wc_close(fd);
    if (n != 8 || buf[2] != 'c' || buf[3] != 0 || buf[7] != 0)
        return 8;
    if (wc_truncate(path, 0) != 0)
        return 9;
    if (wc_stat(path, &st) != 0 || st.size != 0)
        return 10;
    if (wc_truncate("/tmp/systest-nope", 4) != WC_ENOENT)
        return 11;
    if (wc_truncate("/etc/motd", 4) != WC_EPERM)
        return 12;
    wc_unlink(path);
    out("systest: truncate ok\n");
    return 0;
}

static int contains_len(const char *hay, int n, const char *needle)
{
    int nl = (int)wc_strlen(needle);
    if (nl == 0)
        return 1;
    for (int i = 0; i + nl <= n; i++) {
        int j = 0;
        while (j < nl && hay[i + j] == needle[j])
            j++;
        if (j == nl)
            return 1;
    }
    return 0;
}

static int write_file_str(const char *path, const char *s)
{
    long fd = wc_open_flags(path, WC_O_WRONLY);
    if (fd < 0)
        return (int)fd;
    unsigned l = (unsigned)wc_strlen(s);
    long n = wc_write(fd, s, l);
    wc_close(fd);
    return n == (long)l ? 0 : (int)n;
}

static void mk_pid_path(char *out, const char *suffix)
{
    char num[24];
    dec(num, wc_getpid());
    unsigned k = 0;
    const char *pre = "/proc/";
    while (pre[k]) { out[k] = pre[k]; k++; }
    for (unsigned i = 0; num[i]; i++) out[k++] = num[i];
    for (unsigned i = 0; suffix[i]; i++) out[k++] = suffix[i];
    out[k] = '\0';
}

static int test_proc_sys_env(void)
{
    if (wc_setenv("WCTEST", "hello") != 0)
        return 1;
    char path[128];
    mk_pid_path(path, "/environ");
    char raw[1024];
    long fd = wc_open(path);
    if (fd < 0)
        return 2;
    long n = wc_read(fd, raw, sizeof raw);
    wc_close(fd);
    if (n <= 0 || !contains_len(raw, (int)n, "WCTEST=hello"))
        return 3;

    char buf[256];
    if (read_all("/proc/sys/kernel/ostype", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "Linux\n"))
        return 4;
    if (read_all("/proc/sys/kernel/pid_max", buf, sizeof buf) <= 0 ||
        !contains(buf, "32768"))
        return 5;
    if (wc_open_flags("/proc/sys/kernel/ostype", WC_O_WRONLY) >= 0)
        return 6;
    if (!ut_is_dir("/proc/sys") || !ut_is_dir("/proc/sys/kernel") ||
        !ut_is_dir("/proc/sys/vm"))
        return 7;
    if (!find_entry("/proc/sys/kernel", "hostname") ||
        !find_entry("/proc/sys/kernel", "domainname"))
        return 8;

    if (write_file_str("/proc/sys/kernel/hostname", "windclone-proc\n") != 0)
        return 9;
    if (read_all("/proc/sys/kernel/hostname", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "windclone-proc\n"))
        return 10;
    struct wc_utsname u;
    if (wc_uname(&u) != 0 || !wc_streq(u.nodename, "windclone-proc"))
        return 11;
    if (write_file_str("/proc/sys/kernel/hostname", "windclone\n") != 0)
        return 12;

    if (write_file_str("/sys/kernel/domainname", "example.test\n") != 0)
        return 13;
    if (read_all("/sys/kernel/domainname", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "example.test\n"))
        return 14;
    if (wc_uname(&u) != 0 || !wc_streq(u.domain, "example.test"))
        return 15;
    if (write_file_str("/proc/sys/kernel/domainname", "corp.local\n") != 0)
        return 16;
    if (wc_uname(&u) != 0 || !wc_streq(u.domain, "corp.local"))
        return 17;
    if (write_file_str("/sys/kernel/domainname", "(none)\n") != 0)
        return 18;

    if (write_file_str("/sys/kernel/printk", "4\n") != 0)
        return 19;
    if (read_all("/sys/kernel/printk", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "4\n"))
        return 20;
    if (write_file_str("/sys/kernel/printk", "x\n") != WC_EINVAL)
        return 21;
    if (write_file_str("/sys/kernel/printk", "7\n") != 0)
        return 22;
    out("systest: proc sys env ok\n");
    return 0;
}

static int test_proc_extended(void)
{
    if (!ut_is_dir("/proc/sys/net") || !ut_is_dir("/proc/sys/net/ipv4"))
        return 1;
    if (!find_entry("/proc/sys/net", "ipv4") ||
        !find_entry("/proc/sys/net/ipv4", "ip_forward") ||
        !find_entry("/proc/sys/net/ipv4", "ip_local_port_range"))
        return 2;
    char buf[256];
    if (read_all("/proc/sys/net/ipv4/ip_forward", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "0\n"))
        return 3;
    if (read_all("/proc/sys/net/ipv4/ip_default_ttl", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "64\n"))
        return 4;
    if (read_all("/proc/sys/net/ipv4/ip_local_port_range", buf, sizeof buf) <= 0 ||
        !contains(buf, "32768"))
        return 5;
    if (read_all("/proc/sys/net/ipv4/tcp_syncookies", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "1\n"))
        return 6;
    if (wc_open_flags("/proc/sys/net/ipv4/ip_forward", WC_O_WRONLY) >= 0)
        return 7;

    char path[128];
    char raw[512];
    mk_pid_path(path, "/cmdline");
    long fd = wc_open(path);
    if (fd < 0)
        return 8;
    long n = wc_read(fd, raw, sizeof raw);
    wc_close(fd);
    if (n <= 1 || raw[n - 1] != 0 || !contains_len(raw, (int)n, "systest"))
        return 9;

    mk_pid_path(path, "/statm");
    if (read_all(path, buf, sizeof buf) <= 0 || !contains(buf, " 0 0 0 0 0"))
        return 10;
    char large[1024];
    mk_pid_path(path, "/limits");
    if (read_all(path, large, sizeof large) <= 0 ||
        !contains(large, "Max open files") ||
        !contains(large, "Max processes") ||
        !contains(large, "Max address space"))
        return 11;

    mk_pid_path(path, "/environ");
    static const char payload[] = "WCTEST=written\0WCNEW=42";
    fd = wc_open_flags(path, WC_O_WRONLY);
    if (fd < 0)
        return 12;
    long w = wc_write(fd, payload, sizeof payload);
    wc_close(fd);
    if (w != (long)sizeof payload)
        return 13;
    char ev[128];
    if (wc_getenv("WCTEST", ev, sizeof ev) != 0 || !wc_streq(ev, "written"))
        return 14;
    if (wc_getenv("WCNEW", ev, sizeof ev) != 0 || !wc_streq(ev, "42"))
        return 15;
    fd = wc_open(path);
    if (fd < 0)
        return 16;
    n = wc_read(fd, raw, sizeof raw);
    wc_close(fd);
    if (n <= 0 || !contains_len(raw, (int)n, "WCTEST=written") ||
        !contains_len(raw, (int)n, "WCNEW=42"))
        return 17;
    char other[128];
    unsigned k = 0;
    const char *pre = "/proc/1/environ";
    while (pre[k]) { other[k] = pre[k]; k++; }
    other[k] = 0;
    if (wc_open_flags(other, WC_O_WRONLY) >= 0)
        return 18;
    if (wc_getenv("PATH", ev, sizeof ev) != 0 ||
        !wc_streq(ev, "/bin:/sbin:/usr/bin:/usr/sbin"))
        return 19;

    if (read_all("/sys/class/net/eth0/address", buf, sizeof buf) <= 0 ||
        !contains(buf, ":") || wc_strlen(buf) < 17)
        return 20;

    out("systest: proc extended ok\n");
    return 0;
}

static int test_proc_sys_more(void)
{
    char buf[4096];
    char path[96];
    char want[64];
    long pid = wc_getpid();
    const char *pre = "/proc/";
    unsigned k = 0;
    while (pre[k]) { path[k] = pre[k]; k++; }
    dec(path + k, pid);
    unsigned pl = wc_strlen(path);
    const char *st = "/status";
    for (unsigned i = 0; st[i]; i++) path[pl + i] = st[i];
    path[pl + 5] = '\0';
    want[0] = '\0';
    unsigned w = 0;
    const char *pre2 = "/proc/";
    while (pre2[w]) { want[w] = pre2[w]; w++; }
    dec(want + w, pid);

    long rl = wc_readlink("/proc/self", buf, sizeof buf - 1);
    if (rl <= 0)
        return 1;
    buf[rl] = '\0';
    if (!wc_streq(buf, want))
        return 2;
    if (read_all("/proc/self/status", buf, sizeof buf) <= 0 ||
        !contains(buf, "Name:") || !contains(buf, "Pid:"))
        return 3;
    if (read_all("/proc/self/cmdline", buf, sizeof buf) <= 0 ||
        !contains(buf, "systest"))
        return 4;
    if (!ut_is_dir("/proc/self"))
        return 5;

    if (read_all("/proc/meminfo", buf, sizeof buf) <= 0 ||
        !contains(buf, "MemTotal:") || !contains(buf, "MemAvailable:") ||
        !contains(buf, "Buffers:") || !contains(buf, "Cached:") ||
        !contains(buf, "SwapTotal:") || !contains(buf, "SwapFree:") ||
        !contains(buf, "SReclaimable:") || !contains(buf, "Shmem:") ||
        !contains(buf, "Dirty:") || !contains(buf, "Committed_AS:"))
        return 6;

    if (read_all("/proc/cpuinfo", buf, sizeof buf) <= 0 ||
        !contains(buf, "processor") || !contains(buf, "vendor_id") ||
        !contains(buf, "model name") || !contains(buf, "cache size") ||
        !contains(buf, "flags") || !contains(buf, "address sizes"))
        return 7;

    if (read_all("/proc/uptime", buf, sizeof buf) <= 0 ||
        !contains(buf, ".") || !contains(buf, " "))
        return 8;

    if (!ut_is_dir("/sys/class/power_supply") ||
        !find_entry("/sys/class/power_supply", "AC") ||
        !find_entry("/sys/class/power_supply", "BAT0"))
        return 9;
    if (read_all("/sys/class/power_supply/AC/type", buf, sizeof buf) <= 0 ||
        !contains(buf, "Mains"))
        return 10;
    if (read_all("/sys/class/power_supply/AC/online", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "1\n"))
        return 11;
    if (read_all("/sys/class/power_supply/BAT0/type", buf, sizeof buf) <= 0 ||
        !contains(buf, "Battery"))
        return 12;
    if (read_all("/sys/class/power_supply/BAT0/status", buf, sizeof buf) <= 0 ||
        wc_strlen(buf) < 2)
        return 13;
    if (read_all("/sys/class/power_supply/BAT0/capacity", buf, sizeof buf) <= 0 ||
        !contains(buf, "100"))
        return 14;

    if (!ut_is_dir("/sys/block") || !find_entry("/sys/block", "sr0"))
        return 15;
    if (read_all("/sys/block/sr0/dev", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "11:0\n"))
        return 16;
    if (read_all("/sys/block/sr0/ro", buf, sizeof buf) <= 0 ||
        !wc_streq(buf, "1\n"))
        return 17;
    if (!ut_is_dir("/sys/block/sr0") || ut_is_dir("/sys/block/sr0/dev"))
        return 18;

    out("systest: proc sys more ok\n");
    return 0;
}

/* statfs (0.1.573): real counters from the live stores.  The tmpfs numbers
 * must move when a file is written and come back when it is removed; /etc/passwd
 * lives in the read-only archive; /proc and /sys are virtual. */
static int test_statfs(void)
{
    struct wc_statfs before, st;
    if (wc_statfs("/", &before) != 0)
        return 1;
    if (!wc_streq(before.fstype, "tmpfs"))
        return 2;
    if (before.bsize != 4096 || before.blocks == 0)
        return 3;
    if (before.bfree > before.blocks || before.bavail > before.blocks)
        return 4;
    if (before.files == 0 || before.ffree > before.files)
        return 5;
    /* 0.1.736: / is a 64 MiB block-backed pool (16384 x 4 KiB) with 256 slots. */
    if (before.blocks * before.bsize != 64ULL * 1024 * 1024)
        return 6;

    /* Since the per-mount stores (0.1.660) /tmp has its own pool: compare
     * the probe against /tmp's own counters, not the root store's. */
    struct wc_statfs before_tmp;
    if (wc_statfs("/tmp", &before_tmp) != 0)
        return 22;

    const char *path = "/tmp/statfs-probe";
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 7;
    char data[100];
    for (int i = 0; i < 100; i++)
        data[i] = 'x';
    if (wc_write(fd, data, 100) != 100) {
        wc_close(fd);
        return 8;
    }
    wc_close(fd);
    if (wc_statfs("/tmp", &st) != 0)
        return 9;
    if (st.ffree + 1 != before_tmp.ffree)
        return 10;
    /* Free blocks are whole 4 KiB blocks of the store's total bytes, so 100
     * more bytes can fall inside the block already counted (drop 0 or 1). */
    if (st.bfree > before_tmp.bfree || st.bfree + 1 < before_tmp.bfree)
        return 11;
    if (wc_unlink(path) != 0)
        return 12;
    if (wc_statfs("/tmp", &st) != 0)
        return 13;
    if (st.bfree != before_tmp.bfree || st.ffree != before_tmp.ffree)
        return 14;
    if (wc_statfs("/", &st) != 0 || st.bfree != before.bfree ||
        st.ffree != before.ffree)
        return 23;

    if (wc_statfs("/etc/passwd", &st) != 0 || !wc_streq(st.fstype, "initrd"))
        return 15;
    if (st.blocks == 0 || st.bfree != 0 || st.bavail != 0 || st.files == 0)
        return 16;
    if (wc_statfs("/proc", &st) != 0 || !wc_streq(st.fstype, "proc") ||
        st.blocks != 0)
        return 17;
    if (wc_statfs("/sys", &st) != 0 || !wc_streq(st.fstype, "sysfs") ||
        st.blocks != 0)
        return 18;
    if (wc_statfs("", &st) >= 0)
        return 19;

    char buf[512];
    long n = ut_read_file("/proc/mounts", buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 20;
    buf[n] = '\0';
    if (!contains(buf, "tmpfs / tmpfs rw") ||
        !contains(buf, "initrd / initrd ro") ||
        !contains(buf, "proc /proc proc rw") ||
        !contains(buf, "sysfs /sys sysfs rw"))
        return 21;

    out("systest: statfs ok\n");
    return 0;
}

/* Identity and permissions (0.1.576): real uid/gid from the kernel, owner
 * check on chmod, root-only chown, read/write enforcement by open()/access().
 * Works both from a root shell and from the normal desktop account. */
/* utimensat/futimens, fstat, fchmod, fchown and ftruncate on real tmpfs files
 * (issue #107, 0.1.697). Runs before test_users because that one changes the
 * process identity for its non-root branch. */
static int test_fdmeta(void)
{
    const char *path = "/tmp/systest-fdmeta";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    if (wc_write(fd, "hello", 5) != 5) { wc_close(fd); return 2; }
    struct wc_stat st;
    if (wc_fstat(fd, &st) != 0 || st.size != 5) { wc_close(fd); return 3; }
    if (wc_fchmod(fd, 0600) != 0) { wc_close(fd); return 4; }
    if (wc_stat(path, &st) != 0 || (st.mode & 0777u) != 0600u) { wc_close(fd); return 5; }
    struct wc_timespec ts[2];
    ts[0].tv_sec = 1000000000;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = 1100000000;
    ts[1].tv_nsec = 0;
    if (wc_futimens(fd, ts) != 0) { wc_close(fd); return 6; }
    if (wc_stat(path, &st) != 0 || st.mtime != 1100000000ULL ||
        st.atime != 1000000000ULL) { wc_close(fd); return 7; }
    /* UTIME_NOW stamps atime with the clock, UTIME_OMIT keeps mtime. */
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = WC_UTIME_NOW;
    ts[1].tv_sec = 0;
    ts[1].tv_nsec = WC_UTIME_OMIT;
    if (wc_utimensat(path, ts, 0) != 0) { wc_close(fd); return 8; }
    if (wc_stat(path, &st) != 0 || st.mtime != 1100000000ULL ||
        st.atime < 1000000000ULL) { wc_close(fd); return 9; }
    /* NULL times = both fields to now; bad nanoseconds and flags refused. */
    if (wc_utimensat(path, NULL, 0) != 0) { wc_close(fd); return 10; }
    if (wc_stat(path, &st) != 0 || st.mtime < 1100000000ULL) { wc_close(fd); return 11; }
    ts[0].tv_sec = 5;
    ts[0].tv_nsec = 1000000000;
    if (wc_utimensat(path, ts, 0) != WC_EINVAL) { wc_close(fd); return 12; }
    if (wc_utimensat(path, NULL, 0x400) != WC_EINVAL) { wc_close(fd); return 13; }
    if (wc_utimensat(path, NULL, WC_AT_SYMLINK_NOFOLLOW) != 0) { wc_close(fd); return 26; }
    /* ftruncate only on a descriptor opened for writing. */
    long ro = wc_open(path);
    if (ro < 0) { wc_close(fd); return 14; }
    if (wc_ftruncate(ro, 2) != WC_EBADF) { wc_close(ro); wc_close(fd); return 15; }
    if (wc_fchmod(ro, 0400) != 0) { wc_close(ro); wc_close(fd); return 16; }
    if (wc_futimens(ro, ts) != WC_EINVAL) { wc_close(ro); wc_close(fd); return 17; }
    wc_close(ro);
    if (wc_ftruncate(fd, 2) != 0) { wc_close(fd); return 18; }
    if (wc_fstat(fd, &st) != 0 || st.size != 2) { wc_close(fd); return 19; }
    long uid = wc_getuid(), gid = wc_getgid();
    if (wc_fchown(fd, uid, gid) != 0) { wc_close(fd); return 20; }
    if (uid != 0 && wc_fchown(fd, 0, 0) == 0) { wc_close(fd); return 21; }
    /* Read-only archive entry and a missing name answer by path. */
    ts[0].tv_sec = 42;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = 43;
    ts[1].tv_nsec = 0;
    if (wc_utimensat("/etc/motd", ts, 0) != WC_EPERM) { wc_close(fd); return 22; }
    if (wc_utimensat("/tmp/systest-nope", ts, 0) != WC_ENOENT) { wc_close(fd); return 23; }
    if (wc_fstat(999, &st) != WC_EBADF) { wc_close(fd); return 24; }
    wc_close(fd);
    wc_unlink(path);
    out("systest: fd meta ok\n");
    return 0;
}

/* Symlink dates (lutimes / AT_SYMLINK_NOFOLLOW), metadata across a rename,
 * the *at calls with AT_FDCWD, and statfs/fstatfs consistency (0.1.724). */
static int test_datesfs(void)
{
    const char *tgt = "/tmp/datesfs-target";
    const char *tgt2 = "/tmp/datesfs-target2";
    const char *lnk = "/tmp/datesfs-link";
    const char *lnk2 = "/tmp/datesfs-link2";
    const char *adir = "/tmp/datesfs-adir";
    const char *af = "/tmp/datesfs-adir/f";
    const char *af2 = "/tmp/datesfs-adir/f2";
    const char *al = "/tmp/datesfs-adir/l";
    const char *al2 = "/tmp/datesfs-adir/l2";
    const char *szp = "/tmp/datesfs-size";
    const char *rel = "/tmp/datesfs-rel";
    struct wc_stat st;
    struct wc_statfs pfs, ffs;
    char lb[32];

    wc_unlink(tgt); wc_unlink(tgt2); wc_unlink(lnk); wc_unlink(lnk2);
    wc_unlink(af); wc_unlink(af2); wc_unlink(al); wc_unlink(al2);
    wc_unlinkat(WC_AT_FDCWD, adir, WC_AT_REMOVEDIR);
    wc_unlink(szp); wc_unlinkat(WC_AT_FDCWD, rel, WC_AT_REMOVEDIR);

    long fd = wc_open_flags(tgt, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 1;
    (void)wc_write(fd, "x", 1);
    wc_close(fd);
    struct wc_timespec ts[2];
    ts[0].tv_sec = 1200000000; ts[0].tv_nsec = 0;
    ts[1].tv_sec = 1200000000; ts[1].tv_nsec = 0;
    if (wc_utimensat(tgt, ts, 0) != 0)
        return 2;
    if (wc_symlink("datesfs-target", lnk) != 0)
        return 3;

    /* lutimes changes the link itself, never the target. */
    ts[0].tv_sec = 1250000000;
    ts[1].tv_sec = 1300000000;
    if (wc_lutimes(lnk, ts) != 0)
        return 4;
    if (wc_lstat(lnk, &st) != 0 || st.type != WC_ENTRY_LINK ||
        st.mtime != 1300000000ULL || st.atime != 1250000000ULL)
        return 5;
    if (wc_stat(lnk, &st) != 0 || st.mtime != 1200000000ULL)
        return 6;

    /* utimensat with AT_SYMLINK_NOFOLLOW, UTIME_NOW and UTIME_OMIT. */
    ts[0].tv_sec = 0; ts[0].tv_nsec = WC_UTIME_NOW;
    ts[1].tv_sec = 0; ts[1].tv_nsec = WC_UTIME_OMIT;
    if (wc_utimensat(lnk, ts, WC_AT_SYMLINK_NOFOLLOW) != 0)
        return 7;
    if (wc_lstat(lnk, &st) != 0 || st.mtime != 1300000000ULL ||
        st.atime < 1300000000ULL)
        return 8;
    ts[0].tv_sec = 1250000000; ts[0].tv_nsec = 0;
    ts[1].tv_sec = 1300000000; ts[1].tv_nsec = 0;
    if (wc_utimensat(lnk, ts, WC_AT_SYMLINK_NOFOLLOW) != 0)
        return 9;
    if (wc_utimensat(lnk, ts, 0x400) != WC_EINVAL)
        return 10;
    if (wc_lutimes("/tmp/datesfs-nope", NULL) != WC_ENOENT)
        return 11;

    /* A rename keeps the mtime of the file and of the symbol itself. */
    ts[0].tv_sec = 1500000000; ts[1].tv_sec = 1500000000;
    if (wc_utimensat(tgt, ts, 0) != 0)
        return 12;
    if (wc_renameat(WC_AT_FDCWD, tgt, WC_AT_FDCWD, tgt2) != 0)
        return 13;
    if (wc_stat(tgt2, &st) != 0 || st.mtime != 1500000000ULL)
        return 14;
    if (wc_rename(lnk, lnk2) != 0)
        return 15;
    if (wc_lstat(lnk2, &st) != 0 || st.mtime != 1300000000ULL)
        return 16;
    lb[0] = '\0';
    if (wc_readlinkat(WC_AT_FDCWD, lnk2, lb, 32) <= 0 ||
        !wc_streq(lb, "datesfs-target"))
        return 17;

    /* The *at calls with AT_FDCWD. */
    if (wc_mkdirat(WC_AT_FDCWD, adir, 0755) != 0)
        return 18;
    fd = wc_open_flags(af, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 19;
    wc_close(fd);
    if (wc_linkat(WC_AT_FDCWD, af, WC_AT_FDCWD, af2, 0) != 0)
        return 20;
    if (wc_unlinkat(WC_AT_FDCWD, af, 0) != 0)
        return 21;
    if (wc_stat(af2, &st) != 0)
        return 22;
    fd = wc_open(af2);
    if (fd < 0)
        return 23;
    if (wc_mkdirat(fd, "nope", 0755) != WC_ENOTDIR) { wc_close(fd); return 24; }
    if (wc_mkdirat(999, "nope", 0755) != WC_EBADF) { wc_close(fd); return 25; }
    wc_close(fd);
    if (wc_symlinkat("f2", WC_AT_FDCWD, al) != 0) return 26;
    lb[0] = '\0';
    if (wc_readlinkat(WC_AT_FDCWD, al, lb, 32) <= 0 || !wc_streq(lb, "f2"))
        return 27;
    if (wc_renameat(WC_AT_FDCWD, al, WC_AT_FDCWD, al2) != 0)
        return 28;
    if (wc_unlinkat(WC_AT_FDCWD, al2, 0) != 0) return 29;
    if (wc_unlinkat(WC_AT_FDCWD, af2, 0) != 0) return 30;
    if (wc_unlinkat(WC_AT_FDCWD, adir, WC_AT_REMOVEDIR) != 0)
        return 31;
    if (wc_unlinkat(WC_AT_FDCWD, "/tmp/datesfs-nope", 0x400) != WC_EINVAL)
        return 32;

    /* Relative names through AT_FDCWD use the current directory. */
    if (wc_chdir("/tmp") != 0)
        return 33;
    if (wc_mkdirat(WC_AT_FDCWD, "datesfs-rel", 0755) != 0) {
        (void)wc_chdir("/");
        return 34;
    }
    if (wc_lstat("datesfs-rel", &st) != 0 || st.type != WC_ENTRY_DIR) {
        (void)wc_chdir("/");
        return 35;
    }
    if (wc_unlinkat(WC_AT_FDCWD, "datesfs-rel", WC_AT_REMOVEDIR) != 0) {
        (void)wc_chdir("/");
        return 36;
    }
    (void)wc_chdir("/");

    /* fstatfs agrees with statfs on the mounted tmpfs store, and its free
     * blocks follow a real write. */
    fd = wc_open_flags(szp, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 37;
    if (wc_statfs("/tmp", &pfs) != 0 || wc_fstatfs(fd, &ffs) != 0) {
        wc_close(fd);
        return 38;
    }
    if (!wc_streq(ffs.fstype, "tmpfs") || ffs.blocks != pfs.blocks ||
        ffs.bsize != pfs.bsize || ffs.bfree != pfs.bfree ||
        ffs.files != pfs.files || ffs.ffree != pfs.ffree) {
        wc_close(fd);
        return 39;
    }
    char blk[256];
    for (int i = 0; i < 256; i++)
        blk[i] = 'z';
    for (int i = 0; i < 32; i++) {
        if (wc_write(fd, blk, 256) != 256) {
            wc_close(fd);
            return 40;
        }
    }
    if (wc_fstatfs(fd, &ffs) != 0 || !wc_streq(ffs.fstype, "tmpfs")) {
        wc_close(fd);
        return 41;
    }
    /* 8192 bytes = exactly two 4 KiB blocks of the tmpfs store. */
    if (ffs.blocks != pfs.blocks || pfs.bfree < 2 ||
        ffs.bfree + 2 != pfs.bfree) {
        wc_close(fd);
        return 42;
    }
    wc_close(fd);
    wc_unlink(szp);
    if (wc_fstatfs(999, &ffs) != WC_EBADF)
        return 43;

    /* A mounted FAT volume (D: in the QEMU scenario) reports its own real
     * cluster counters by path and by descriptor, and a new file uses them. */
    if (wc_statfs("D:/", &pfs) == 0) {
        if (!wc_streq(pfs.fstype, "fat12") && !wc_streq(pfs.fstype, "fat16") &&
            !wc_streq(pfs.fstype, "fat32"))
            return 44;
        if (pfs.blocks == 0 || pfs.bfree > pfs.blocks || pfs.bsize == 0)
            return 45;
        wc_unlink("D:/FSTEST.TXT");
        fd = wc_open_flags("D:/FSTEST.TXT", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            return 46;
        if (wc_write(fd, blk, 256) != 256) { wc_close(fd); return 47; }
        wc_close(fd);
        fd = wc_open("D:/FSTEST.TXT");
        if (fd < 0)
            return 48;
        if (wc_fstatfs(fd, &ffs) != 0 || !wc_streq(ffs.fstype, pfs.fstype) ||
            ffs.blocks != pfs.blocks || ffs.bfree >= pfs.bfree) {
            wc_close(fd);
            return 49;
        }
        wc_close(fd);
        if (wc_fstatfs(999, &ffs) != WC_EBADF)
            return 50;
        wc_unlink("D:/FSTEST.TXT");
    }

    wc_unlink(tgt2); wc_unlink(lnk2);
    out("systest: dates fs ok\n");
    return 0;
}

/* Directory descriptors and the missing *at calls (0.1.791): openat with
 * WC_O_DIRECTORY, fstatat, fchmodat/fchownat with AT_SYMLINK_NOFOLLOW and
 * AT_EMPTY_PATH, relative paths through a dirfd for every *at call, invalid
 * dirfd answers, and the same on a mounted FAT volume when D: is present. */
static int test_atcalls(void)
{
    const char *dir = "/tmp/atcalls-dir";
    struct wc_stat st;
    struct wc_statfs pfs, ffs;
    char lb[16];
    long uid = wc_getuid(), gid = wc_getgid();

    wc_unlink("/tmp/atcalls-dir/f");
    wc_unlink("/tmp/atcalls-dir/f2");
    wc_unlink("/tmp/atcalls-dir/l");
    wc_unlink("/tmp/atcalls-dir/h");
    wc_unlinkat(WC_AT_FDCWD, "/tmp/atcalls-dir/sub", WC_AT_REMOVEDIR);
    wc_unlinkat(WC_AT_FDCWD, "/tmp/atcalls-rel", WC_AT_REMOVEDIR);
    wc_unlinkat(WC_AT_FDCWD, dir, WC_AT_REMOVEDIR);

    if (wc_mkdir(dir, 0755) != 0)
        return 1;
    long dfd = wc_openat(WC_AT_FDCWD, dir, WC_O_RDONLY | WC_O_DIRECTORY);
    if (dfd < 0)
        return 2;

    long fd = wc_openat(dfd, "f", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        wc_close(dfd);
        return 3;
    }
    if (wc_write(fd, "abc", 3) != 3) {
        wc_close(fd); wc_close(dfd);
        return 4;
    }
    if (wc_fstatat(dfd, "f", &st, 0) != 0 || st.type != 0 ||
        st.size != 3) {
        wc_close(fd); wc_close(dfd);
        return 5;
    }
    if (wc_fstatat(fd, "", &st, WC_AT_EMPTY_PATH) != 0 || st.size != 3) {
        wc_close(fd); wc_close(dfd);
        return 6;
    }
    if (wc_fstatat(dfd, "f", &st, 0x400) != WC_EINVAL) {
        wc_close(fd); wc_close(dfd);
        return 7;
    }
    if (wc_fchmodat(dfd, "f", 0600, 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 8;
    }
    if (wc_fstatat(dfd, "f", &st, 0) != 0 || (st.mode & 0777) != 0600) {
        wc_close(fd); wc_close(dfd);
        return 9;
    }
    if (wc_fchmodat(fd, "", 0640, WC_AT_EMPTY_PATH) != 0) {
        wc_close(fd); wc_close(dfd);
        return 10;
    }
    if (wc_fstat(fd, &st) != 0 || (st.mode & 0777) != 0640) {
        wc_close(fd); wc_close(dfd);
        return 11;
    }
    if (wc_fchmodat(dfd, "f", 0644, 0x400) != WC_EINVAL) {
        wc_close(fd); wc_close(dfd);
        return 12;
    }
    if (wc_fchownat(dfd, "nope", uid, gid, 0) != WC_ENOENT) {
        wc_close(fd); wc_close(dfd);
        return 13;
    }
    if (wc_symlinkat("f", dfd, "l") != 0) {
        wc_close(fd); wc_close(dfd);
        return 14;
    }
    if (wc_fstatat(dfd, "l", &st, 0) != 0 || st.type == WC_ENTRY_LINK ||
        st.size != 3) {
        wc_close(fd); wc_close(dfd);
        return 15;
    }
    if (wc_fstatat(dfd, "l", &st, WC_AT_SYMLINK_NOFOLLOW) != 0 ||
        st.type != WC_ENTRY_LINK) {
        wc_close(fd); wc_close(dfd);
        return 16;
    }
    if (wc_fchmodat(dfd, "l", 0600, 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 17;
    }
    if (wc_fstatat(dfd, "f", &st, 0) != 0 || (st.mode & 0777) != 0600) {
        wc_close(fd); wc_close(dfd);
        return 18;
    }
    /* NOFOLLOW chmod must not follow the link onto its target. */
    if (wc_fchmodat(dfd, "l", 0444, WC_AT_SYMLINK_NOFOLLOW) !=
        WC_EOPNOTSUPP) {
        wc_close(fd); wc_close(dfd);
        return 19;
    }
    if (wc_fstatat(dfd, "f", &st, 0) != 0 || (st.mode & 0777) != 0600) {
        wc_close(fd); wc_close(dfd);
        return 20;
    }
    if (wc_fchownat(dfd, "f", uid, gid, 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 21;
    }
    if (wc_fchownat(fd, "", uid, gid, WC_AT_EMPTY_PATH) != 0) {
        wc_close(fd); wc_close(dfd);
        return 22;
    }
    /* WindClone refuses to rename an open file (EBUSY); close it first. */
    wc_close(fd);
    fd = -1;
    if (wc_fchownat(dfd, "l", uid, gid, WC_AT_SYMLINK_NOFOLLOW) != 0) {
        wc_close(fd); wc_close(dfd);
        return 23;
    }
    if (wc_fchownat(dfd, "l", uid, gid, 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 24;
    }
    if (wc_renameat(dfd, "f", dfd, "f2") != 0) {
        wc_close(fd); wc_close(dfd);
        return 25;
    }
    if (wc_fstatat(dfd, "f", &st, 0) != WC_ENOENT) {
        wc_close(fd); wc_close(dfd);
        return 26;
    }
    if (wc_fstatat(dfd, "f2", &st, 0) != 0 || st.size != 3) {
        wc_close(fd); wc_close(dfd);
        return 27;
    }
    lb[0] = '\0';
    if (wc_readlinkat(dfd, "l", lb, (int)sizeof lb) <= 0 ||
        !wc_streq(lb, "f")) {
        wc_close(fd); wc_close(dfd);
        return 28;
    }
    if (wc_linkat(dfd, "f2", dfd, "h", 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 29;
    }
    if (wc_unlinkat(dfd, "h", 0) != 0) {
        wc_close(fd); wc_close(dfd);
        return 30;
    }
    if (wc_openat(dfd, "f2", WC_O_RDONLY | WC_O_DIRECTORY) !=
        WC_ENOTDIR) {
        wc_close(fd); wc_close(dfd);
        return 31;
    }
    if (wc_openat(999, "x", 0) != WC_EBADF ||
        wc_fstatat(999, "x", &st, 0) != WC_EBADF ||
        wc_fchmodat(999, "x", 0644, 0) != WC_EBADF ||
        wc_fchownat(999, "x", uid, gid, 0) != WC_EBADF) {
        wc_close(fd); wc_close(dfd);
        return 32;
    }
    long xfd = wc_openat(dfd, "f2", WC_O_RDONLY);
    if (xfd < 0)
        return 33;
    if (wc_mkdirat(xfd, "sub", 0755) != WC_ENOTDIR) {
        wc_close(xfd); wc_close(dfd);
        return 33;
    }
    wc_close(xfd);
    if (wc_fstat(dfd, &st) != 0 || st.type != WC_ENTRY_DIR) {
        wc_close(fd); wc_close(dfd);
        return 34;
    }
    if (wc_statfs(dir, &pfs) != 0 || wc_fstatfs(dfd, &ffs) != 0 ||
        !wc_streq(pfs.fstype, "tmpfs") || ffs.bsize != pfs.bsize ||
        ffs.blocks != pfs.blocks || ffs.bfree != pfs.bfree ||
        ffs.files != pfs.files || ffs.ffree != pfs.ffree) {
        wc_close(fd); wc_close(dfd);
        return 35;
    }
    if (wc_mkdirat(dfd, "sub", 0755) != 0) {
        wc_close(fd); wc_close(dfd);
        return 36;
    }
    if (wc_unlinkat(dfd, "sub", WC_AT_REMOVEDIR) != 0) {
        wc_close(fd); wc_close(dfd);
        return 37;
    }
    if (wc_unlinkat(dfd, "l", 0) != 0 || wc_unlinkat(dfd, "f2", 0) != 0) {
        wc_close(dfd);
        return 38;
    }
    wc_close(dfd);
    if (wc_unlinkat(WC_AT_FDCWD, dir, WC_AT_REMOVEDIR) != 0)
        return 39;

    /* WC_AT_FDCWD plus a directory opened with "." still resolves relative
     * names against the current directory. */
    if (wc_chdir("/tmp") != 0)
        return 40;
    long cfd = wc_openat(WC_AT_FDCWD, ".", WC_O_RDONLY | WC_O_DIRECTORY);
    if (cfd < 0) {
        (void)wc_chdir("/");
        return 41;
    }
    if (wc_fstatat(cfd, "", &st, WC_AT_EMPTY_PATH) != 0 ||
        st.type != WC_ENTRY_DIR || wc_mkdirat(cfd, "atcalls-rel", 0755) != 0 ||
        wc_unlinkat(cfd, "atcalls-rel", WC_AT_REMOVEDIR) != 0) {
        wc_close(cfd);
        (void)wc_chdir("/");
        return 42;
    }
    wc_close(cfd);
    (void)wc_chdir("/");

    /* The same calls on the mounted FAT volume when the scenario has D:. */
    if (wc_statfs("D:/", &pfs) == 0) {
        long ddf = wc_openat(WC_AT_FDCWD, "D:/",
                             WC_O_RDONLY | WC_O_DIRECTORY);
        if (ddf < 0)
            return 43;
        if (wc_fstat(ddf, &st) != 0 || st.type != WC_ENTRY_DIR) {
            wc_close(ddf);
            return 44;
        }
        if (wc_fstatat(ddf, "", &st, WC_AT_EMPTY_PATH) != 0 ||
            st.type != WC_ENTRY_DIR) {
            wc_close(ddf);
            return 45;
        }
        if (wc_fstatfs(ddf, &ffs) != 0 ||
            !wc_streq(ffs.fstype, pfs.fstype) ||
            ffs.blocks != pfs.blocks || ffs.bsize != pfs.bsize) {
            wc_close(ddf);
            return 46;
        }
        wc_unlink("D:/ATCALLS.TXT");
        long ff = wc_openat(ddf, "ATCALLS.TXT",
                            WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (ff < 0) {
            wc_close(ddf);
            return 47;
        }
        if (wc_write(ff, "fat", 3) != 3) {
            wc_close(ff); wc_close(ddf);
            return 48;
        }
        wc_close(ff);
        if (wc_fstatat(ddf, "ATCALLS.TXT", &st, 0) != 0 || st.size != 3 ||
            wc_fstatfs(ddf, &ffs) != 0 || ffs.bfree >= pfs.bfree) {
            wc_close(ddf);
            return 49;
        }
        if (wc_fchmodat(ddf, "ATCALLS.TXT", 0644, 0) == 0) {
            wc_close(ddf);
            return 50;
        }
        if (wc_unlinkat(ddf, "ATCALLS.TXT", 0) != 0) {
            wc_close(ddf);
            return 51;
        }
        if (wc_fstatfs(ddf, &ffs) != 0 || ffs.bfree != pfs.bfree) {
            wc_close(ddf);
            return 52;
        }
        wc_close(ddf);
    }

    out("systest: at calls ok\n");
    return 0;
}

static int test_users(void)
{
    long uid0 = wc_getuid();
    long gid0 = wc_getgid();
    if (uid0 < 0 || gid0 < 0)
        return 1;
    const char *q = "/tmp/users-probe";
    long fd = wc_open_flags(q, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 2;
    if (wc_write(fd, "secret", 6) != 6) {
        wc_close(fd);
        return 3;
    }
    wc_close(fd);
    struct wc_stat st;
    if (wc_stat(q, &st) != 0)
        return 4;
    if (st.uid != (uint32_t)uid0 || st.gid != (uint32_t)gid0)
        return 5;
    if (wc_chmod(q, 0600) != 0)
        return 6;
    if (wc_access(q, WC_R_OK) != 0 || wc_access(q, WC_W_OK) != 0)
        return 7;

    if (uid0 == 0) {
        /* Root bypasses the mode bits: it can still read a 0000 file, then
         * give the file to the normal account and drop identity. */
        if (wc_chmod(q, 0000) != 0)
            return 8;
        fd = wc_open(q);
        if (fd < 0)
            return 9;
        char b[8];
        long got = wc_read(fd, b, 6);
        wc_close(fd);
        if (got != 6 || b[0] != 's')
            return 10;
        if (wc_chown(q, 1000, 1000) != 0)
            return 11;
        if (wc_setgid(1000) != 0)
            return 12;
        if (wc_setuid(1000) != 0)
            return 13;
        if (wc_getuid() != 1000 || wc_getgid() != 1000)
            return 14;
    } else {
        /* A normal account cannot give the file away nor gain root. */
        if (wc_chown(q, 0, 0) == 0)
            return 15;
        if (wc_setuid(0) == 0)
            return 16;
        if (wc_chmod(q, 0000) != 0)
            return 17;
    }

    /* Normal account: chmod by the owner changes real access. */
    if (wc_chmod(q, 0600) != 0)
        return 18;
    fd = wc_open(q);
    if (fd < 0)
        return 19;
    wc_close(fd);
    if (wc_chmod(q, 0400) != 0)
        return 20;
    if (wc_access(q, WC_W_OK) == 0)
        return 21;
    fd = wc_open_flags(q, WC_O_WRONLY | WC_O_TRUNC);
    if (fd >= 0) {
        wc_close(fd);
        return 22;
    }
    fd = wc_open(q);
    if (fd < 0)
        return 23;
    wc_close(fd);
    /* chown to another uid stays root-only; the owner may re-affirm its own
     * uid/gid (the own-group rule has been in vfs_chown since issue #49). */
    if (wc_chown(q, 0, 0) == 0)
        return 24;
    if (wc_chown(q, 1000, 1000) != 0)
        return 26;
    if (wc_unlink(q) != 0)
        return 25;
    out("systest: users ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    int r;
    if ((r = test_proc_fd()) != 0) { out("systest: FAIL proc fd\n"); wc_exit(r); }
    if ((r = test_proc_maps()) != 0) { out("systest: FAIL proc maps\n"); wc_exit(r); }
    if ((r = test_sys_write()) != 0) { out("systest: FAIL sys write\n"); wc_exit(r); }
    if ((r = test_proc_sys_env()) != 0) { out("systest: FAIL proc sys env\n"); wc_exit(r); }
    if ((r = test_sys_tree()) != 0) { out("systest: FAIL sys tree\n"); wc_exit(r); }
    if ((r = test_truncate()) != 0) { out("systest: FAIL truncate\n"); wc_exit(r); }
    if ((r = test_proc_extended()) != 0) { out("systest: FAIL proc extended\n"); wc_exit(r); }
    if ((r = test_proc_sys_more()) != 0) { out("systest: FAIL proc sys more\n"); wc_exit(r); }
    if ((r = test_statfs()) != 0) { out("systest: FAIL statfs\n"); wc_exit(r); }
    if ((r = test_fdmeta()) != 0) { out("systest: FAIL fd meta\n"); wc_exit(r); }
    if ((r = test_datesfs()) != 0) { out("systest: FAIL dates fs\n"); wc_exit(r); }
    if ((r = test_atcalls()) != 0) { out("systest: FAIL at calls\n"); wc_exit(r); }
    if ((r = test_users()) != 0) { out("systest: FAIL users\n"); wc_exit(r); }
    out("systest: ALL OK\n");
    wc_exit(0);
}
