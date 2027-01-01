/* WindClone — helpers shared by syslogd, logger, logrotate and journalctl.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SYSLOG_COMMON_H
#define WINDCLONE_SYSLOG_COMMON_H

#include "wcstr.h"

#define SL_HOSTNAME "windclone"
#define SL_TS_LEN   19

static const char *const sl_fac_names[] = {
    "kern", "user", "mail", "daemon", "auth", "syslog", "lpr", "news",
    "uucp", "cron", "authpriv", "ftp", "local0", "local1", "local2",
    "local3", "local4", "local5", "local6", "local7"
};
#define SL_FAC_COUNT ((int)(sizeof sl_fac_names / sizeof sl_fac_names[0]))

#define SL_FAC_KERN     0
#define SL_FAC_USER     1
#define SL_FAC_DAEMON   3
#define SL_FAC_AUTH     4
#define SL_FAC_SYSLOG   5
#define SL_FAC_CRON     9

#define SL_SEV_EMERG    0
#define SL_SEV_ALERT    1
#define SL_SEV_CRIT     2
#define SL_SEV_ERR      3
#define SL_SEV_WARNING  4
#define SL_SEV_NOTICE   5
#define SL_SEV_INFO     6
#define SL_SEV_DEBUG    7

static inline int sl_starts(const char *s, const char *pre)
{
    if (s == NULL || pre == NULL)
        return 0;
    while (*pre) {
        if (*s++ != *pre++)
            return 0;
    }
    return 1;
}

static inline int sl_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static inline int sl_fac_from_name(const char *s)
{
    if (s == NULL)
        return -1;
    if (sl_ci_eq(s, "kernel"))
        return SL_FAC_KERN;
    if (sl_ci_eq(s, "security"))
        return 10;
    for (int i = 0; i < SL_FAC_COUNT; i++)
        if (sl_ci_eq(s, sl_fac_names[i]))
            return i;
    return -1;
}

static inline int sl_sev_from_name(const char *s)
{
    if (s == NULL)
        return -1;
    if (sl_ci_eq(s, "emerg") || sl_ci_eq(s, "panic")) return 0;
    if (sl_ci_eq(s, "alert")) return 1;
    if (sl_ci_eq(s, "crit")) return 2;
    if (sl_ci_eq(s, "err") || sl_ci_eq(s, "error")) return 3;
    if (sl_ci_eq(s, "warn") || sl_ci_eq(s, "warning")) return 4;
    if (sl_ci_eq(s, "notice")) return 5;
    if (sl_ci_eq(s, "info")) return 6;
    if (sl_ci_eq(s, "debug")) return 7;
    return -1;
}

/* Facility inferred from a program tag when logger gets no -p. */
static inline int sl_tag_facility(const char *tag)
{
    if (tag == NULL)
        return SL_FAC_USER;
    if (sl_starts(tag, "daemon"))
        return SL_FAC_DAEMON;
    if (sl_starts(tag, "auth"))
        return SL_FAC_AUTH;
    if (sl_starts(tag, "kern"))
        return SL_FAC_KERN;
    if (sl_starts(tag, "mail"))
        return 2;
    if (sl_starts(tag, "cron"))
        return SL_FAC_CRON;
    return SL_FAC_USER;
}

static inline void sl_app(char *out, int *n, int cap, const char *s)
{
    while (s != NULL && *s && *n < cap - 1)
        out[(*n)++] = *s++;
    out[*n] = '\0';
}

static inline void sl_appc(char *out, int *n, int cap, char c)
{
    if (*n < cap - 1)
        out[(*n)++] = c;
    out[*n] = '\0';
}

static inline void sl_appu(char *out, int *n, int cap, unsigned long v)
{
    char tmp[24];
    int t = 0;
    if (v == 0)
        tmp[t++] = '0';
    while (v > 0 && t < (int)sizeof tmp) {
        tmp[t++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (t > 0 && *n < cap - 1)
        out[(*n)++] = tmp[--t];
    out[*n] = '\0';
}

static inline void sl_app2(char *out, int *n, int cap, unsigned v)
{
    sl_appc(out, n, cap, (char)('0' + (v / 10) % 10));
    sl_appc(out, n, cap, (char)('0' + v % 10));
}

static inline unsigned long sl_days_from_civil(long y, long m, long d)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (unsigned long)(era * 146097 + doe - 719468);
}

static inline void sl_format_ts(char *out, int cap, const struct wc_rtc *r)
{
    int n = 0;
    unsigned year = 1970, mon = 1, day = 1, hh = 0, mm = 0, ss = 0;
    if (r != NULL && r->hour >= 0 && r->month >= 1 && r->month <= 12 &&
        r->day >= 1 && r->day <= 31) {
        year = (unsigned)(r->year2 <= 69 ? 2000 + r->year2
                                         : 1900 + r->year2);
        mon = (unsigned)r->month;
        day = (unsigned)r->day;
        hh = (unsigned)(r->hour >= 0 && r->hour <= 23 ? r->hour : 0);
        mm = (unsigned)(r->minute >= 0 && r->minute <= 59 ? r->minute : 0);
        ss = (unsigned)(r->second >= 0 && r->second <= 59 ? r->second : 0);
    }
    sl_appu(out, &n, cap, year);
    sl_appc(out, &n, cap, '-');
    sl_app2(out, &n, cap, mon);
    sl_appc(out, &n, cap, '-');
    sl_app2(out, &n, cap, day);
    sl_appc(out, &n, cap, ' ');
    sl_app2(out, &n, cap, hh);
    sl_appc(out, &n, cap, ':');
    sl_app2(out, &n, cap, mm);
    sl_appc(out, &n, cap, ':');
    sl_app2(out, &n, cap, ss);
}

static inline void sl_now_ts(char *out, int cap)
{
    struct wc_rtc r;
    for (unsigned i = 0; i < sizeof r; i++)
        ((char *)&r)[i] = 0;
    r.hour = -1;
    if (wc_rtc(&r) != 0)
        r.hour = -1;
    sl_format_ts(out, cap, &r);
}

static inline int sl_digit(char c)
{
    return c >= '0' && c <= '9';
}

static inline int sl_num2(const char *s, int *out)
{
    if (!sl_digit(s[0]) || !sl_digit(s[1]))
        return -1;
    *out = (s[0] - '0') * 10 + (s[1] - '0');
    return 0;
}

/* Parse "YYYY-MM-DD[ T]HH:MM[:SS]" into Unix seconds. Returns 0 on success. */
static inline int sl_parse_ts(const char *s, unsigned long *out)
{
    if (s == NULL || out == NULL)
        return -1;
    while (*s == ' ' || *s == '\t')
        s++;
    int y = 0;
    for (int i = 0; i < 4; i++) {
        if (!sl_digit(s[i]))
            return -1;
        y = y * 10 + (s[i] - '0');
    }
    s += 4;
    if (*s != '-' && *s != '/')
        return -1;
    s++;
    int mo, d;
    if (sl_num2(s, &mo) != 0)
        return -1;
    s += 2;
    if (*s != '-' && *s != '/')
        return -1;
    s++;
    if (sl_num2(s, &d) != 0)
        return -1;
    s += 2;
    int h = 0, mi = 0, se = 0;
    if (*s == ' ' || *s == 'T' || *s == 't') {
        s++;
        while (*s == ' ')
            s++;
        if (sl_num2(s, &h) != 0 || s[2] != ':')
            return -1;
        s += 3;
        if (sl_num2(s, &mi) != 0)
            return -1;
        s += 2;
        if (*s == ':') {
            s++;
            if (sl_num2(s, &se) != 0)
                return -1;
            s += 2;
        }
    }
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
        h < 0 || h > 23 || mi < 0 || mi > 59 || se < 0 || se > 59)
        return -1;
    static const int md[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int max = md[mo - 1];
    if (mo == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        max = 29;
    if (d > max)
        return -1;
    unsigned long days = sl_days_from_civil(y, mo, d);
    *out = days * 86400UL + (unsigned long)h * 3600UL +
           (unsigned long)mi * 60UL + (unsigned long)se;
    return 0;
}

/* Extract the program tag from a log line (after date host, up to [ or :). */
static inline void sl_line_tag(const char *line, char *tag, int cap)
{
    if (cap <= 0)
        return;
    tag[0] = '\0';
    const char *p = line;
    /* Skip timestamp and host when they are present (date starts with digit). */
    if (sl_digit(p[0]) && sl_digit(p[1]) && sl_digit(p[2]) &&
        sl_digit(p[3]) && p[4] == '-') {
        for (int fields = 0; fields < 3 && *p; fields++) {
            while (*p && *p != ' ' && *p != '\t')
                p++;
            while (*p == ' ' || *p == '\t')
                p++;
        }
    }
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '[' && *p != ':' &&
           n < cap - 1)
        tag[n++] = *p++;
    tag[n] = '\0';
}

#endif
