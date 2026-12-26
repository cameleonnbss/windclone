/* WindClone — cron engine shared by crond, crontab and tests/cxx/cron_test.c.
 *
 * Parses the classic 5-field crontab format:
 *   minute hour day-of-month month day-of-week command
 * with `*`, comma lists, ranges a-b, steps /n, numeric bounds
 * (minute 0-59, hour 0-23, day 1-31, month 1-12, weekday 0-7 where 7=Sunday),
 * `#` comments, blank lines, NAME=VALUE environment lines (ignored by this
 * minimal engine) and the macros @reboot, @hourly, @daily, @midnight,
 * @weekly, @monthly, @yearly/@annually.
 *
 * Day-of-month and day-of-week follow the usual cron rule: when both are
 * restricted a job matches if EITHER matches; when one is `*` only the other
 * decides.  Pure C, no libc, fixed pools (no malloc); timestamps are passed to
 * cron_job_match() by the caller.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CRON_CORE_H
#define WINDCLONE_CRON_CORE_H

#define CRON_MAX_JOBS       24
#define CRON_FIELD_MAX      48
#define CRON_CMD_MAX        192
#define CRON_LINE_MAX       256
#define CRON_ERR_MAX        128

struct cron_job {
    char minute[CRON_FIELD_MAX];
    char hour[CRON_FIELD_MAX];
    char dom[CRON_FIELD_MAX];
    char mon[CRON_FIELD_MAX];
    char dow[CRON_FIELD_MAX];
    char command[CRON_CMD_MAX];
    int line;
    int reboot;
};

struct cron_table {
    struct cron_job jobs[CRON_MAX_JOBS];
    int count;
    int err_line;
    char err[CRON_ERR_MAX];
};

static inline int cron_isspace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static inline int cron_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static inline void cron_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return;
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static inline void cron_seterr(struct cron_table *t, int line, const char *msg)
{
    t->err_line = line;
    cron_copy(t->err, (int)sizeof t->err, msg);
}

static inline void cron_init(struct cron_table *t)
{
    t->count = 0;
    t->err_line = 0;
    t->err[0] = '\0';
}

/* Parse a decimal number from *pp (at least one digit).  Returns 0 or -1. */
static inline int cron_num(const char **pp, int *out)
{
    const char *p = *pp;
    int v = 0, any = 0;
    while (*p >= '0' && *p <= '9') {
        any = 1;
        if (v > 100000)
            return -1;
        v = v * 10 + (*p - '0');
        p++;
    }
    if (!any)
        return -1;
    *pp = p;
    *out = v;
    return 0;
}

/* Evaluate one field against val in [min,max].
 * Returns 1 if it matches, 0 if not; sets *ok to 0 on a syntax/bound error. */
static inline int cron_field_match(const char *field, int val, int min, int max,
                                   int *ok)
{
    *ok = 1;
    if (field == 0 || field[0] == '\0') {
        *ok = 0;
        return 0;
    }
    const char *p = field;
    int matched = 0;
    for (;;) {
        int a, b, step = 1;
        if (*p == '*') {
            a = min;
            b = max;
            p++;
        } else {
            if (cron_num(&p, &a) != 0) {
                *ok = 0;
                return 0;
            }
            if (*p == '-') {
                p++;
                if (cron_num(&p, &b) != 0) {
                    *ok = 0;
                    return 0;
                }
            } else {
                b = a;
            }
        }
        if (*p == '/') {
            p++;
            if (cron_num(&p, &step) != 0 || step <= 0 || step > 100000) {
                *ok = 0;
                return 0;
            }
        }
        if (a < min || a > max || b < min || b > max || a > b) {
            *ok = 0;
            return 0;
        }
        if (val >= a && val <= b && ((val - a) % step) == 0)
            matched = 1;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == '\0')
            break;
        *ok = 0;
        return 0;
    }
    return matched;
}

static inline int cron_field_valid(const char *field, int min, int max)
{
    int ok = 1;
    (void)cron_field_match(field, min, min, max, &ok);
    return ok;
}

static inline int cron_is_star(const char *field)
{
    return field[0] == '*' && field[1] == '\0';
}

/* Full match for minute/hour/day/month/dow (dow 0=Sunday..6=Saturday). */
static inline int cron_job_match(const struct cron_job *j, int minute, int hour,
                                 int day, int mon, int dow)
{
    int ok = 1;
    if (j->reboot)
        return 0;
    if (!cron_field_match(j->minute, minute, 0, 59, &ok) || !ok)
        return 0;
    if (!cron_field_match(j->hour, hour, 0, 23, &ok) || !ok)
        return 0;
    if (!cron_field_match(j->mon, mon, 1, 12, &ok) || !ok)
        return 0;

    int dom_m = cron_field_match(j->dom, day, 1, 31, &ok);
    if (!ok)
        return 0;
    int dow_m = cron_field_match(j->dow, dow, 0, 7, &ok);
    if (!ok)
        return 0;
    if (!dow_m && dow == 0) {
        /* Sunday can be written 0 or 7. */
        dow_m = cron_field_match(j->dow, 7, 0, 7, &ok);
        if (!ok)
            return 0;
    }
    int dom_star = cron_is_star(j->dom);
    int dow_star = cron_is_star(j->dow);
    if (dom_star && dow_star)
        return 1;
    if (dom_star)
        return dow_m;
    if (dow_star)
        return dom_m;
    return dom_m || dow_m;
}

static inline int cron_job_reboot(const struct cron_job *j)
{
    return j->reboot;
}

/* Parse a whole crontab buffer.  Returns 0 on success, -1 on error (with
 * t->err_line and t->err set). */
static inline int cron_parse(const char *text, unsigned long len,
                             struct cron_table *t)
{
    cron_init(t);
    unsigned long pos = 0;
    int line_no = 0;

    while (pos < len) {
        line_no++;
        unsigned long start = pos;
        while (pos < len && text[pos] != '\n')
            pos++;
        unsigned long end = pos;
        if (pos < len && text[pos] == '\n')
            pos++;
        while (end > start && text[end - 1] == '\r')
            end--;
        unsigned long ll = end - start;
        if (ll > CRON_LINE_MAX - 1) {
            cron_seterr(t, line_no, "line too long");
            return -1;
        }
        char line[CRON_LINE_MAX];
        for (unsigned long i = 0; i < ll; i++)
            line[i] = text[start + i];
        line[ll] = '\0';

        char *p = line;
        while (cron_isspace(*p))
            p++;
        if (*p == '\0' || *p == '#')
            continue;

        /* Truncate comment after command? A '#' inside a command is part of
         * the shell command; only a full-line comment is ignored. */

        /* NAME=VALUE environment assignment: no whitespace before '=' and
         * the name starts with a letter or '_'. */
        int is_env = 0;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == '_') {
            int i = 0;
            while ((p[i] >= 'A' && p[i] <= 'Z') ||
                   (p[i] >= 'a' && p[i] <= 'z') ||
                   (p[i] >= '0' && p[i] <= '9') || p[i] == '_')
                i++;
            if (p[i] == '=')
                is_env = 1;
        }
        if (is_env)
            continue;

        if (t->count >= CRON_MAX_JOBS) {
            cron_seterr(t, line_no, "too many jobs");
            return -1;
        }
        struct cron_job *j = &t->jobs[t->count];
        j->line = line_no;
        j->reboot = 0;
        j->command[0] = '\0';
        j->minute[0] = j->hour[0] = j->dom[0] = j->mon[0] = j->dow[0] = '\0';

        char *cmd_start = 0;
        if (*p == '@') {
            char macro[32];
            int ml = 0;
            while (*p && !cron_isspace(*p)) {
                if (ml >= (int)sizeof macro - 1) {
                    cron_seterr(t, line_no, "invalid macro");
                    return -1;
                }
                macro[ml++] = *p++;
            }
            macro[ml] = '\0';
            if (cron_streq(macro, "@reboot")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "*");
                cron_copy(j->hour, CRON_FIELD_MAX, "*");
                cron_copy(j->dom, CRON_FIELD_MAX, "*");
                cron_copy(j->mon, CRON_FIELD_MAX, "*");
                cron_copy(j->dow, CRON_FIELD_MAX, "*");
                j->reboot = 1;
            } else if (cron_streq(macro, "@hourly")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "0");
                cron_copy(j->hour, CRON_FIELD_MAX, "*");
                cron_copy(j->dom, CRON_FIELD_MAX, "*");
                cron_copy(j->mon, CRON_FIELD_MAX, "*");
                cron_copy(j->dow, CRON_FIELD_MAX, "*");
            } else if (cron_streq(macro, "@daily") || cron_streq(macro, "@midnight")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "0");
                cron_copy(j->hour, CRON_FIELD_MAX, "0");
                cron_copy(j->dom, CRON_FIELD_MAX, "*");
                cron_copy(j->mon, CRON_FIELD_MAX, "*");
                cron_copy(j->dow, CRON_FIELD_MAX, "*");
            } else if (cron_streq(macro, "@weekly")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "0");
                cron_copy(j->hour, CRON_FIELD_MAX, "0");
                cron_copy(j->dom, CRON_FIELD_MAX, "*");
                cron_copy(j->mon, CRON_FIELD_MAX, "*");
                cron_copy(j->dow, CRON_FIELD_MAX, "0");
            } else if (cron_streq(macro, "@monthly")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "0");
                cron_copy(j->hour, CRON_FIELD_MAX, "0");
                cron_copy(j->dom, CRON_FIELD_MAX, "1");
                cron_copy(j->mon, CRON_FIELD_MAX, "*");
                cron_copy(j->dow, CRON_FIELD_MAX, "*");
            } else if (cron_streq(macro, "@yearly") || cron_streq(macro, "@annually")) {
                cron_copy(j->minute, CRON_FIELD_MAX, "0");
                cron_copy(j->hour, CRON_FIELD_MAX, "0");
                cron_copy(j->dom, CRON_FIELD_MAX, "1");
                cron_copy(j->mon, CRON_FIELD_MAX, "1");
                cron_copy(j->dow, CRON_FIELD_MAX, "*");
            } else {
                cron_seterr(t, line_no, "unknown macro");
                return -1;
            }
            cmd_start = p;
        } else {
            char *fields[5];
            for (int f = 0; f < 5; f++) {
                while (cron_isspace(*p))
                    p++;
                if (*p == '\0') {
                    cron_seterr(t, line_no, "expected 5 time fields");
                    return -1;
                }
                fields[f] = p;
                while (*p && !cron_isspace(*p))
                    p++;
                if ((int)(p - fields[f]) >= CRON_FIELD_MAX) {
                    cron_seterr(t, line_no, "time field too long");
                    return -1;
                }
                if (*p)
                    *p++ = '\0';
            }
            if (!cron_field_valid(fields[0], 0, 59)) {
                cron_seterr(t, line_no, "invalid minute field");
                return -1;
            }
            if (!cron_field_valid(fields[1], 0, 23)) {
                cron_seterr(t, line_no, "invalid hour field");
                return -1;
            }
            if (!cron_field_valid(fields[2], 1, 31)) {
                cron_seterr(t, line_no, "invalid day-of-month field");
                return -1;
            }
            if (!cron_field_valid(fields[3], 1, 12)) {
                cron_seterr(t, line_no, "invalid month field");
                return -1;
            }
            if (!cron_field_valid(fields[4], 0, 7)) {
                cron_seterr(t, line_no, "invalid day-of-week field");
                return -1;
            }
            cron_copy(j->minute, CRON_FIELD_MAX, fields[0]);
            cron_copy(j->hour, CRON_FIELD_MAX, fields[1]);
            cron_copy(j->dom, CRON_FIELD_MAX, fields[2]);
            cron_copy(j->mon, CRON_FIELD_MAX, fields[3]);
            cron_copy(j->dow, CRON_FIELD_MAX, fields[4]);
            cmd_start = p;
        }

        while (*cmd_start && cron_isspace(*cmd_start))
            cmd_start++;
        int cl = 0;
        while (cmd_start[cl])
            cl++;
        while (cl > 0 && cron_isspace(cmd_start[cl - 1]))
            cmd_start[--cl] = '\0';
        if (cl == 0) {
            cron_seterr(t, line_no, "missing command");
            return -1;
        }
        if (cl >= CRON_CMD_MAX) {
            cron_seterr(t, line_no, "command too long");
            return -1;
        }
        cron_copy(j->command, CRON_CMD_MAX, cmd_start);
        t->count++;
    }
    return 0;
}

/* Sakamoto's weekday: 0 = Sunday .. 6 = Saturday.  Month 1..12, year full. */
static inline int cron_weekday(int day, int month, int year)
{
    static const int offsets[12] = {
        0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4
    };
    if (month < 1 || month > 12 || day < 1 || day > 31)
        return -1;
    if (month < 3)
        year -= 1;
    int y = year;
    int w = (y + y / 4 - y / 100 + y / 400 + offsets[month - 1] + day) % 7;
    if (w < 0)
        w += 7;
    return w;
}

#endif
