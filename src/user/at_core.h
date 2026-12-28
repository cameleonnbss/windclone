/* WindClone — tiny pure calendar helpers shared by at, atq, atrm, atd and
 * the host test.  Times are minute keys: year*100000000 + month*1000000 +
 * day*10000 + hour*100 + minute, which compare chronologically.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AT_CORE_H
#define WINDCLONE_AT_CORE_H

#include <stdint.h>

struct at_tm {
    int year, month, day, hour, minute, second;
};

static inline int at_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static inline int at_dim(int y, int m)
{
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12)
        return 30;
    if (m == 2 && at_leap(y))
        return 29;
    return d[m - 1];
}

static inline long at_key(const struct at_tm *t)
{
    return (long)t->year * 100000000L + (long)t->month * 1000000L +
           (long)t->day * 10000L + (long)t->hour * 100L + (long)t->minute;
}

static inline void at_add_seconds(struct at_tm *t, long secs)
{
    t->second += (int)(secs % 60);
    long mins = secs / 60;
    if (t->second >= 60) {
        t->second -= 60;
        mins++;
    }
    t->minute += (int)(mins % 60);
    long hours = mins / 60;
    if (t->minute >= 60) {
        t->minute -= 60;
        hours++;
    }
    t->hour += (int)(hours % 24);
    long days = hours / 24;
    if (t->hour >= 24) {
        t->hour -= 24;
        days++;
    }
    while (days > 0) {
        t->day++;
        if (t->day > at_dim(t->year, t->month)) {
            t->day = 1;
            t->month++;
            if (t->month > 12) {
                t->month = 1;
                t->year++;
            }
        }
        days--;
    }
}

/* Parse "N unit" where unit is s/sec/second/min/m/minute/h/hour/d/day.
 * Returns seconds, or -1 on a bad number or unknown unit. */
static inline long at_parse_duration(const char *num, const char *unit)
{
    if (num == NULL || num[0] == '\0')
        return -1;
    long v = 0;
    for (int i = 0; num[i]; i++) {
        if (num[i] < '0' || num[i] > '9')
            return -1;
        v = v * 10 + (num[i] - '0');
        if (v > 100000)
            return -1;
    }
    if (unit == NULL || unit[0] == '\0')
        return -1;
    char u = unit[0];
    int multi = 0;
    for (int i = 0; unit[i]; i++)
        multi++;
    if (multi == 1) {
        if (u == 's') return v;
        if (u == 'm') return v * 60;
        if (u == 'h') return v * 3600;
        if (u == 'd') return v * 86400;
        return -1;
    }
    if (u == 's') return v;
    if (u == 'm' && unit[1] == 'i' && unit[2] == 'n') return v * 60;
    if (u == 'h' && unit[1] == 'o') return v * 3600;
    if (u == 'd' && unit[1] == 'a') return v * 86400;
    return -1;
}

/* Parse an at time specification relative to `now`.
 * Accepted: "now", "now + N UNIT...", "HH:MM", "midnight", "noon".
 * Returns 0 on success with *out set; -1 on error. */
static inline int at_parse_time(const char *spec, const struct at_tm *now,
                                struct at_tm *out)
{
    if (spec == NULL)
        return -1;
    while (*spec == ' ' || *spec == '\t')
        spec++;
    if (spec[0] == '\0')
        return -1;
    /* tokenise on spaces: up to 8 tokens */
    char tok[8][24];
    int nt = 0;
    const char *p = spec;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (nt >= 8)
            return -1;
        int k = 0;
        while (*p && *p != ' ' && *p != '\t') {
            if (k >= 23)
                return -1;
            tok[nt][k++] = *p++;
        }
        tok[nt][k] = '\0';
        nt++;
    }
    if (nt == 0)
        return -1;
    /* lowercase copy of first token for keywords */
    char w0[24];
    int wi = 0;
    for (; wi < 23 && tok[0][wi]; wi++)
        w0[wi] = (tok[0][wi] >= 'A' && tok[0][wi] <= 'Z') ? (char)(tok[0][wi] + 32) : tok[0][wi];
    w0[wi] = '\0';
    if (w0[0] == 'n' && w0[1] == 'o' && w0[2] == 'w' && w0[3] == '\0') {
        *out = *now;
        if (nt == 1)
            return 0;
        if (nt != 4 || tok[1][0] != '+' || tok[1][1] != '\0')
            return -1;
        long secs = at_parse_duration(tok[2], tok[3]);
        if (secs < 0)
            return -1;
        at_add_seconds(out, secs);
        out->second = 0;
        if (secs > 0 && at_key(out) < at_key(now))
            at_add_seconds(out, 60);
        return 0;
    }
    if (w0[0] == 'm' && w0[1] == 'i' && w0[2] == 'd' && w0[3] == 'n' &&
        w0[4] == 'i' && w0[5] == 'g' && w0[6] == 'h' && w0[7] == 't' &&
        w0[8] == '\0') {
        *out = *now;
        out->hour = 0;
        out->minute = 0;
        out->second = 0;
        if (at_key(out) <= at_key(now))
            at_add_seconds(out, 86400);
        return 0;
    }
    if (w0[0] == 'n' && w0[1] == 'o' && w0[2] == 'o' && w0[3] == 'n' &&
        w0[4] == '\0') {
        *out = *now;
        out->hour = 12;
        out->minute = 0;
        out->second = 0;
        if (at_key(out) <= at_key(now))
            at_add_seconds(out, 86400);
        return 0;
    }
    /* HH:MM */
    const char *colon = NULL;
    for (int i = 0; tok[0][i]; i++)
        if (tok[0][i] == ':')
            colon = tok[0] + i;
    if (colon != NULL) {
        int hh = 0, mm = 0;
        const char *q = tok[0];
        int digits = 0;
        while (q < colon) {
            if (*q < '0' || *q > '9')
                return -1;
            hh = hh * 10 + (*q - '0');
            digits++;
            q++;
        }
        if (digits == 0 || digits > 2 || hh > 23)
            return -1;
        q = colon + 1;
        digits = 0;
        while (*q) {
            if (*q < '0' || *q > '9')
                return -1;
            mm = mm * 10 + (*q - '0');
            digits++;
            q++;
        }
        if (digits == 0 || digits > 2 || mm > 59)
            return -1;
        *out = *now;
        out->hour = hh;
        out->minute = mm;
        out->second = 0;
        if (at_key(out) <= at_key(now))
            at_add_seconds(out, 86400);
        return 0;
    }
    return -1;
}

#endif /* WINDCLONE_AT_CORE_H */
