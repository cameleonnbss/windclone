/* WindClone — helpers shared by /bin/ps and /bin/top (0.1.823).
 *
 * Resolve a numeric uid through /etc/passwd plus the writable overlay
 * /var/lib/users/passwd, and read a process command line from
 * /proc/<pid>/cmdline (NUL-separated arguments are shown space-separated).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PROC_VIEW_H
#define WINDCLONE_PROC_VIEW_H

#include "utools.h"

static inline int pv_parse_uid_field(const char *s, const char **end,
                                     unsigned long *out)
{
    unsigned long v = 0;
    int any = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (unsigned long)(*s - '0');
        s++;
        any = 1;
    }
    if (end != NULL)
        *end = s;
    if (!any)
        return 0;
    *out = v;
    return 1;
}

/* Read /etc/passwd then /var/lib/users/passwd into buf. */
static inline long pv_read_users(char *buf, int cap)
{
    long n = ut_read_file("/etc/passwd", buf, cap - 1);
    if (n < 0)
        n = 0;
    long o = ut_read_file("/var/lib/users/passwd", buf + n, cap - 1 - (int)n);
    if (o > 0)
        n += o;
    if (n >= cap)
        n = cap - 1;
    buf[n] = '\0';
    return n;
}

static inline void pv_user_name(const char *users, uint32_t uid,
                                char *out, int cap)
{
    if (cap <= 0)
        return;
    const char *p = users;
    while (p != NULL && *p != '\0') {
        const char *e = p;
        while (*e != '\0' && *e != '\n')
            e++;
        const char *c1 = p;
        while (c1 < e && *c1 != ':')
            c1++;
        const char *c2 = (c1 < e) ? c1 + 1 : e;
        while (c2 < e && *c2 != ':')
            c2++;
        const char *f3 = (c2 < e) ? c2 + 1 : e;
        unsigned long id = 0;
        if (c1 < e && c2 < e && pv_parse_uid_field(f3, NULL, &id) &&
            id == (unsigned long)uid) {
            int k = 0;
            for (const char *q = p; q < c1 && k < cap - 1; q++)
                out[k++] = *q;
            out[k] = '\0';
            if (k > 0)
                return;
        }
        p = (*e == '\n') ? e + 1 : e;
    }
    char tmp[24];
    int n = 0;
    unsigned long v = uid;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < (int)sizeof tmp) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    int k = 0;
    while (n > 0 && k < cap - 1)
        out[k++] = tmp[--n];
    out[k] = '\0';
}

/* Read /proc/<pid>/cmdline into out; every NUL becomes a space.  Falls back
 * to the short process name when the kernel has no command line (zombie). */
static inline void pv_cmdline(int pid, const char *fallback, char *out, int cap)
{
    if (cap <= 0)
        return;
    char path[48];
    int n = 0;
    const char *pre = "/proc/";
    while (pre[n] != '\0' && n < (int)sizeof path - 16) {
        path[n] = pre[n];
        n++;
    }
    unsigned long v = (unsigned long)(pid < 0 ? 0 : pid);
    char digits[16];
    int d = 0;
    if (v == 0)
        digits[d++] = '0';
    while (v > 0 && d < (int)sizeof digits) {
        digits[d++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (d > 0 && n < (int)sizeof path - 10)
        path[n++] = digits[--d];
    const char *suf = "/cmdline";
    int s = 0;
    while (suf[s] != '\0' && n < (int)sizeof path - 1)
        path[n++] = suf[s++];
    path[n] = '\0';

    char raw[96];
    long r = ut_read_file(path, raw, (int)sizeof raw);
    int len = (int)((r > 0) ? r : 0);
    while (len > 0 && (raw[len - 1] == '\0' || raw[len - 1] == ' ' ||
                       raw[len - 1] == '\n' || raw[len - 1] == '\r'))
        len--;
    if (len <= 0) {
        int k = 0;
        if (fallback != NULL)
            while (fallback[k] != '\0' && k < cap - 1) {
                out[k] = fallback[k];
                k++;
            }
        out[k] = '\0';
        return;
    }
    int k = 0;
    for (int i = 0; i < len && k < cap - 1; i++) {
        char c = raw[i];
        if (c == '\0')
            c = ' ';
        out[k++] = c;
    }
    out[k] = '\0';
}

#endif
