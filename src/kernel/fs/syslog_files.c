/* WindClone — seed the writable sysobj files and kernel messages log (0.1.906).
 *
 * /etc/syslog.conf and /etc/logrotate.conf live in tmpfs so the administrator
 * can edit them; /var/log/messages is filled from the kernel ring at boot and
 * stays writable for syslogd.  The initrd archive carries none of these files.
 *
 * SPDX-License-Identifier: MIT
 */
#include "syslog_files.h"
#include "vfs.h"
#include "log.h"
#include "rtc.h"
#include "wcabi.h"
#include <stddef.h>
#include <stdint.h>

static const char base_syslog_conf[] =
    "# WindClone /etc/syslog.conf\n"
    "# selector <TAB> file\n"
    "daemon.* /var/log/daemon.log\n"
    "auth.* /var/log/auth.log\n"
    "kern.* /var/log/kern.log\n"
    "*.* /var/log/syslog\n";

static const char base_logrotate_conf[] =
    "# WindClone /etc/logrotate.conf\n"
    "/var/log/syslog {\n"
    "    size 512\n"
    "    rotate 2\n"
    "    compress\n"
    "    missingok\n"
    "    notifempty\n"
    "    create 0666\n"
    "}\n";

static int seed_cfg(const char *path, const char *data, uint32_t mode)
{
    if (vfs_exists(path))
        return 0;
    int fd = (int)vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return -1;
    size_t len = 0;
    while (data[len] != '\0')
        len++;
    (void)vfs_write(fd, data, (uint64_t)len);
    vfs_close(fd);
    (void)vfs_chmod(path, mode);
    return 0;
}

static int kap(char *b, int n, int cap, const char *s)
{
    while (s != NULL && *s && n < cap - 1)
        b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int kapc(char *b, int n, int cap, char c)
{
    if (n < cap - 1)
        b[n++] = c;
    b[n] = '\0';
    return n;
}

static int kapu(char *b, int n, int cap, unsigned long v)
{
    char tmp[24];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < (int)sizeof tmp) {
        tmp[t++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (t > 0 && n < cap - 1)
        b[n++] = tmp[--t];
    b[n] = '\0';
    return n;
}

static int kap2(char *b, int n, int cap, int v)
{
    n = kapc(b, n, cap, (char)('0' + (v / 10) % 10));
    n = kapc(b, n, cap, (char)('0' + v % 10));
    return n;
}

static int format_boot_ts(char *out, int cap)
{
    int hh = 0, mm = 0, ss = 0, dd = 0, mo = 0, yy = 0;
    rtc_now(&hh, &mm, &ss);
    rtc_date(&dd, &mo, &yy);
    int year = yy <= 69 ? 2000 + yy : 1900 + yy;
    if (dd < 1 || dd > 31 || mo < 1 || mo > 12 || yy < 0) {
        year = 1970; mo = 1; dd = 1;
    }
    if (hh < 0 || hh > 23) hh = 0;
    if (mm < 0 || mm > 59) mm = 0;
    if (ss < 0 || ss > 59) ss = 0;
    int n = 0;
    n = kapu(out, n, cap, (unsigned long)year);
    n = kapc(out, n, cap, '-');
    n = kap2(out, n, cap, mo);
    n = kapc(out, n, cap, '-');
    n = kap2(out, n, cap, dd);
    n = kapc(out, n, cap, ' ');
    n = kap2(out, n, cap, hh);
    n = kapc(out, n, cap, ':');
    n = kap2(out, n, cap, mm);
    n = kapc(out, n, cap, ':');
    n = kap2(out, n, cap, ss);
    return n;
}

static void append_kernel_messages(void)
{
    int fd = (int)vfs_open_flags("/var/log/messages",
                                 WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
    if (fd < 0)
        return;
    char ts[24];
    format_boot_ts(ts, (int)sizeof ts);
    int total = log_entries();
    for (int i = 0; i < total; i++) {
        char kline[160];
        if (log_copy_line(i, kline, (int)sizeof kline) != 0)
            continue;
        char out[256];
        int n = 0;
        n = kap(out, n, (int)sizeof out, ts);
        n = kapc(out, n, (int)sizeof out, ' ');
        n = kap(out, n, (int)sizeof out, "windclone kernel: ");
        n = kap(out, n, (int)sizeof out, kline);
        n = kapc(out, n, (int)sizeof out, '\n');
        (void)vfs_write(fd, out, (uint64_t)n);
    }
    vfs_close(fd);
    (void)vfs_chmod("/var/log/messages", 0666);
}

void syslog_files_seed(void)
{
    (void)seed_cfg("/etc/syslog.conf", base_syslog_conf, 0666);
    (void)seed_cfg("/etc/logrotate.conf", base_logrotate_conf, 0666);
}

void syslog_messages_seed(void)
{
    append_kernel_messages();
}
