/* WindClone — /bin/touch: create files or change their access/modification
 * times (utimensat since 0.1.697, issue #107).
 *   touch [-a] [-m] [-c] [-h] [-t [[CC]YY]MMDDhhmm[.ss]] [-d DATE] FILE...
 *   DATE: "now", "@<unix seconds>", YYYY-MM-DD[ T]HH:MM[:SS]
 *   -h / --no-dereference changes a symbolic link's own dates (lutimes).
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int dig(char c)
{
    return c >= '0' && c <= '9';
}

static int num(const char *s, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (!dig(s[i]))
            return -1;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 0;
}

/* Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant). */
static long days_from_civil(long y, long m, long d)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int valid_date(int y, int mo, int d)
{
    if (y < 1970 || y > 9999 || mo < 1 || mo > 12 || d < 1)
        return 0;
    static const int md[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int max = md[mo - 1];
    if (mo == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        max = 29;
    return d <= max;
}

static int valid_time(int h, int mi, int s)
{
    return h >= 0 && h <= 23 && mi >= 0 && mi <= 59 && s >= 0 && s <= 59;
}

/* -t [[CC]YY]MMDDhhmm[.ss] -> Unix seconds (UTC). */
static int parse_t(const char *s, unsigned long *out)
{
    int len = (int)wc_strlen(s);
    int ss = 0;
    int dot = 0;
    for (int i = 0; i < len; i++)
        if (s[i] == '.') {
            dot = i;
            break;
        }
    int n = dot ? dot : len;
    if (dot) {
        if (len - dot != 3 || num(s + dot + 1, 2, &ss) != 0)
            return -1;
    }
    int yy, mo, d, h, mi;
    if (n == 8) {
        yy = 2000;
        if (num(s + 0, 2, &mo) || num(s + 2, 2, &d) ||
            num(s + 4, 2, &h) || num(s + 6, 2, &mi))
            return -1;
    } else if (n == 10) {
        int y2;
        if (num(s + 0, 2, &y2) || num(s + 2, 2, &mo) || num(s + 4, 2, &d) ||
            num(s + 6, 2, &h) || num(s + 8, 2, &mi))
            return -1;
        yy = y2 >= 69 ? 1900 + y2 : 2000 + y2;
    } else if (n == 12) {
        if (num(s + 0, 4, &yy) || num(s + 4, 2, &mo) || num(s + 6, 2, &d) ||
            num(s + 8, 2, &h) || num(s + 10, 2, &mi))
            return -1;
    } else {
        return -1;
    }
    if (!valid_date(yy, mo, d) || !valid_time(h, mi, ss))
        return -1;
    long days = days_from_civil(yy, mo, d);
    if (days < 0)
        return -1;
    *out = (unsigned long)days * 86400UL + (unsigned long)h * 3600UL +
           (unsigned long)mi * 60UL + (unsigned long)ss;
    return 0;
}

/* -d now | @epoch | YYYY-MM-DD[ T]HH:MM[:SS] -> Unix seconds (UTC). */
static int parse_d(const char *s, unsigned long *out)
{
    if (wc_streq(s, "now")) {
        struct wc_rtc r;
        if (wc_rtc(&r) != 0)
            return -1;
        int yy = r.year2 >= 69 ? 1900 + r.year2 : 2000 + r.year2;
        if (!valid_date(yy, r.month, r.day) ||
            !valid_time(r.hour, r.minute, r.second))
            return -1;
        long days = days_from_civil(yy, r.month, r.day);
        *out = (unsigned long)days * 86400UL +
               (unsigned long)r.hour * 3600UL +
               (unsigned long)r.minute * 60UL + (unsigned long)r.second;
        return 0;
    }
    if (s[0] == '@') {
        const char *p = s + 1;
        if (!dig(*p))
            return -1;
        unsigned long v = 0;
        for (; *p; p++) {
            if (!dig(*p))
                return -1;
            if (v > (4294967295UL - 9UL) / 10UL)
                return -1;
            v = v * 10UL + (unsigned long)(*p - '0');
        }
        *out = v;
        return 0;
    }
    int len = (int)wc_strlen(s);
    if (len != 10 && len != 16 && len != 19)
        return -1;
    if (s[4] != '-' || s[7] != '-')
        return -1;
    if (len > 10 && s[10] != ' ' && s[10] != 'T')
        return -1;
    if (len > 10 && s[13] != ':')
        return -1;
    if (len > 16 && s[16] != ':')
        return -1;
    int yy, mo, d, h = 0, mi = 0, ss = 0;
    if (num(s + 0, 4, &yy) || num(s + 5, 2, &mo) || num(s + 8, 2, &d))
        return -1;
    if (len > 10 && (num(s + 11, 2, &h) || num(s + 14, 2, &mi)))
        return -1;
    if (len > 16 && num(s + 17, 2, &ss))
        return -1;
    if (!valid_date(yy, mo, d) || !valid_time(h, mi, ss))
        return -1;
    long days = days_from_civil(yy, mo, d);
    if (days < 0)
        return -1;
    *out = (unsigned long)days * 86400UL + (unsigned long)h * 3600UL +
           (unsigned long)mi * 60UL + (unsigned long)ss;
    return 0;
}

void _start(int argc, char **argv)
{
    int set_a = 0, set_m = 0, no_create = 0, no_deref = 0;
    int have_stamp = 0, bad = 0;
    unsigned long stamp = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) {
            i++;
            break;
        }
        if (a[0] != '-' || a[1] == '\0') {
            if (wc_streq(a, "-")) {
                i++;
                break;
            }
            break;
        }
        if (wc_streq(a, "-a")) {
            set_a = 1;
        } else if (wc_streq(a, "-m")) {
            set_m = 1;
        } else if (wc_streq(a, "-c")) {
            no_create = 1;
        } else if (wc_streq(a, "-h") || wc_streq(a, "--no-dereference")) {
            no_deref = 1;
        } else if (wc_streq(a, "-t") || wc_streq(a, "-d")) {
            int is_t = a[1] == 't';
            if (i + 1 >= argc) {
                ut_err2("touch: option requires an argument -- '", is_t ? "t" : "d");
                ut_err("'\n");
                wc_exit(2);
            }
            const char *v = argv[++i];
            unsigned long sec = 0;
            if ((is_t ? parse_t(v, &sec) : parse_d(v, &sec)) != 0) {
                ut_err2("touch: invalid date format '", v);
                ut_err("'\n");
                wc_exit(2);
            }
            stamp = sec;
            have_stamp = 1;
        } else {
            ut_err2("touch: invalid option '", a);
            ut_err("'\n");
            wc_exit(2);
        }
    }
    if (i >= argc) {
        wc_puts("usage: touch [-a] [-m] [-c] [-t [[CC]YY]MMDDhhmm[.ss]] "
                "[-d DATE] FILE...\n");
        wc_exit(2);
    }

    struct wc_timespec ts[2];
    const struct wc_timespec *tp = NULL;
    if (have_stamp) {
        ts[0].tv_sec = (int64_t)stamp;
        ts[0].tv_nsec = 0;
        ts[1].tv_sec = (int64_t)stamp;
        ts[1].tv_nsec = 0;
        if (set_a && !set_m)
            ts[1].tv_nsec = WC_UTIME_OMIT;
        else if (set_m && !set_a)
            ts[0].tv_nsec = WC_UTIME_OMIT;
        tp = ts;
    } else if (set_a || set_m) {
        ts[0].tv_sec = 0;
        ts[0].tv_nsec = set_a ? WC_UTIME_NOW : WC_UTIME_OMIT;
        ts[1].tv_sec = 0;
        ts[1].tv_nsec = set_m ? WC_UTIME_NOW : WC_UTIME_OMIT;
        tp = ts;
    }

    int rc = bad;
    for (; i < argc; i++) {
        const char *path = argv[i];
        if (!ut_exists(path) && !ut_is_symlink(path)) {
            if (no_create)
                continue;
            long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT);
            if (fd < 0) {
                ut_err2("touch: cannot touch '", path);
                ut_err("'\n");
                rc = 1;
                continue;
            }
            wc_close(fd);
        }
        long tr = no_deref ? wc_lutimes(path, tp)
                           : wc_utimensat(path, tp, 0);
        if (tr != 0) {
            ut_err2("touch: cannot touch '", path);
            ut_err("'\n");
            rc = 1;
        }
    }
    wc_exit(rc);
}
