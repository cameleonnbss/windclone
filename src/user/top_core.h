/* WindClone — pure helpers for /bin/top (0.1.604).
 *
 * The CPU percentage and the sort order are integer arithmetic so they can be
 * proven on the host without SSE or floating point: CPU% is carried in tenths
 * of a percent (0..1000), computed from the delta of one process's cpu_ticks
 * against the delta of the kernel timer ticks.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TOP_CORE_H
#define WINDCLONE_TOP_CORE_H

#include <stdint.h>

#define TOP_PCT_MAX 1000u   /* 100.0 % in tenths */

/* Return the CPU share in tenths of a percent. A zero or negative total gives
 * 0; a process cannot exceed 100 % of one interval, so the result is clamped. */
static inline unsigned top_pct_tenths(uint64_t cpu_delta, uint64_t total_delta)
{
    if (total_delta == 0)
        return 0;
    uint64_t v = (cpu_delta * 1000ULL) / total_delta;
    if (v > TOP_PCT_MAX)
        v = TOP_PCT_MAX;
    return (unsigned)v;
}

/* Format a CPU time from 100 Hz ticks as M:SS.cc (no fixed-width fields). */
static inline int top_fmt_time(uint64_t ticks, char *out, int cap)
{
    char tmp[32];
    int n = 0;
    uint64_t cs = ticks % 100ULL;
    uint64_t sec = ticks / 100ULL;
    uint64_t mins = sec / 60ULL;
    unsigned s = (unsigned)(sec % 60ULL);
    tmp[n++] = (char)('0' + (cs % 10ULL));
    tmp[n++] = (char)('0' + (cs / 10ULL));
    tmp[n++] = '.';
    tmp[n++] = (char)('0' + (s % 10u));
    tmp[n++] = (char)('0' + (s / 10u));
    tmp[n++] = ':';
    if (mins == 0) {
        tmp[n++] = '0';
    } else {
        while (mins > 0) {
            tmp[n++] = (char)('0' + (mins % 10ULL));
            mins /= 10ULL;
        }
    }
    if (n + 1 > cap) {
        if (cap > 0) out[0] = '\0';
        return 0;
    }
    for (int i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    out[n] = '\0';
    return n;
}

/* Sort keys accepted by `top -o`. */
enum top_key { TOP_KEY_CPU = 0, TOP_KEY_MEM, TOP_KEY_PID, TOP_KEY_NAME };

struct top_row {
    int32_t  pid;
    int32_t  ppid;
    int32_t  prio;
    char     state;
    char     name[24];
    char     user[16];
    char     cmd[64];
    uint64_t vsz_kb;
    uint64_t rss_kb;
    uint64_t ticks;
    unsigned pct;              /* tenths of a percent, 0..1000 */
};

/* Interactive key handling for top (0.1.823): q/Q quits, p/P sorts by CPU,
 * m/M sorts by memory, r/R reverses the order.  Returns 0 when the key is
 * not an action. */
enum top_action { TOP_ACT_NONE = 0, TOP_ACT_QUIT, TOP_ACT_CPU, TOP_ACT_MEM,
                  TOP_ACT_REVERSE };

static inline int top_handle_key(int ch, int *key, int *reverse)
{
    if (ch == 'q' || ch == 'Q')
        return TOP_ACT_QUIT;
    if (ch == 'p' || ch == 'P') {
        if (key != 0) *key = TOP_KEY_CPU;
        return TOP_ACT_CPU;
    }
    if (ch == 'm' || ch == 'M') {
        if (key != 0) *key = TOP_KEY_MEM;
        return TOP_ACT_MEM;
    }
    if (ch == 'r' || ch == 'R') {
        if (reverse != 0) *reverse = !*reverse;
        return TOP_ACT_REVERSE;
    }
    return TOP_ACT_NONE;
}

static inline int top_strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* True when `a` must come before `b`. Primary key descending for CPU and
 * memory, ascending for pid and name; ties break on pid ascending. `reverse`
 * flips the whole order (the caller keeps the table stable by pid when equal). */
static inline int top_row_before(int key, int reverse,
                                 const struct top_row *a, const struct top_row *b)
{
    int c = 0;
    if (key == TOP_KEY_CPU) {
        if (a->pct != b->pct)
            c = a->pct > b->pct ? -1 : 1;
    } else if (key == TOP_KEY_MEM) {
        if (a->rss_kb != b->rss_kb)
            c = a->rss_kb > b->rss_kb ? -1 : 1;
    } else if (key == TOP_KEY_PID) {
        if (a->pid != b->pid)
            c = a->pid < b->pid ? -1 : 1;
    } else {
        c = top_strcmp(a->name, b->name);
    }
    if (c == 0 && a->pid != b->pid)
        c = a->pid < b->pid ? -1 : 1;
    return reverse ? (c > 0) : (c < 0);
}

#endif
