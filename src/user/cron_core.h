/* WindClone — cron engine shared by crond, crontab and tests/cxx/cron_test.c.
 *
 * Parses the classic 5-field crontab format:
 *   minute hour day-of-month month day-of-week command
 * with `*`, comma lists, ranges a-b, steps /n, numeric bounds
 * (minute 0-59, hour 0-23, day 1-31, month 1-12, weekday 0-7 where 7=Sunday),
 * month names jan..dec and weekday names sun..sat (case-insensitive) in the
 * month and day-of-week fields (0.1.665), `#` comments, blank lines,
 * NAME=VALUE environment lines stored in the table and passed to the job
 * commands, and the macros @reboot, @hourly, @daily, @midnight, @weekly,
 * @monthly, @yearly/@annually.
 *
 * Command translation (POSIX cron, 0.1.665): an unescaped `%` ends the shell
 * command and starts the standard input text (additional `%` in that text
 * become newlines); `\%` is a literal percent sign.  The shell command is in
 * job->command, the stdin text in job->cron_stdin.
 *
 * Day-of-month and day-of-week follow the usual cron rule: when both are
 * restricted a job matches if EITHER matches; when one is `*` only the other
 * decides.  Pure C, no libc, fixed pools (no malloc); timestamps are passed to
 * cron_job_match() by the caller.
 *
 * CRON_TZ (0.1.669): the crontab variable CRON_TZ selects a fixed offset from
 * the CMOS clock (which is the reference, treated as UTC): "UTC", "GMT",
 * "UTC+N", "UTC-N", "GMT+N", "GMT-N" with optional ":MM" minutes, N in
 * 0..14 (UTC+2 means 2 hours ahead of the CMOS time, UTC-5 means 5 hours
 * behind).  cron_shift_minutes() applies the offset to the date and rolls
 * day/month/year over; the caller then matches and computes the weekday on
 * the shifted date.  An invalid CRON_TZ is a parse error.
 *
 * Named zones (0.1.673): CRON_TZ also accepts IANA names from a small table
 * (UTC/GMT/Etc/UTC, Europe/Paris and other CET cities, Europe/London/Dublin/
 * Lisbon WET, Europe/Helsinki/Athens/Bucharest/Kyiv/Riga/Tallinn/Vilnius/
 * Sofia EET, Europe/Moscow fixed UTC+3).  European zones follow the EU rule:
 * summer time (+60 min) from the last Sunday of March 01:00 UTC to the last
 * Sunday of October 01:00 UTC, evaluated on the CMOS instant treated as UTC
 * (cron_tz_offset_at / cron_tz_offset_at_table); job->tz_offset keeps the
 * standard (winter) offset.  Boot markers for crond's @reboot persistence are
 * plain strings: cron_boot_mark_has/add use one source label per line, with
 * "crontab" for /etc/crontab (0.1.673).
 *
 * Named crontabs (0.1.672): /etc/cron.d/NAME files are parsed into separate
 * tables with cron_parse_src(); each job carries its source label (e.g.
 * "cron.d/backup", empty for /etc/crontab) for the log and its own CRON_TZ
 * offset, so each file has an independent timezone.  cron_file_name_ok()
 * accepts only [A-Za-z0-9_-] names (no leading dot, no '~', no '.', max 31
 * chars), like Vixie cron.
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
#define CRON_MAX_ENV        16
#define CRON_ENV_NAME       32
#define CRON_ENV_VAL        128
#define CRON_SOURCE_MAX     40
#define CRON_MAX_FILES      8

struct cron_job {
    char minute[CRON_FIELD_MAX];
    char hour[CRON_FIELD_MAX];
    char dom[CRON_FIELD_MAX];
    char mon[CRON_FIELD_MAX];
    char dow[CRON_FIELD_MAX];
    char command[CRON_CMD_MAX];
    char cron_stdin[CRON_CMD_MAX];
    int line;
    int reboot;
    char source[CRON_SOURCE_MAX];
    int tz_offset;
};

struct cron_env {
    char name[CRON_ENV_NAME];
    char value[CRON_ENV_VAL];
};

struct cron_table {
    struct cron_job jobs[CRON_MAX_JOBS];
    int count;
    struct cron_env env[CRON_MAX_ENV];
    int env_count;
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
    t->env_count = 0;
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

static inline int cron_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline int cron_lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

/* Month name (jan..dec -> 1..12) or weekday name (sun..sat -> 0..6), three
 * letters, case-insensitive, not followed by another letter.  Returns -1 if
 * the text is not a name valid for this field. */
static inline int cron_name_to_num(const char **pp, int min, int max)
{
    static const char months[] =
        "janfebmaraprmayjunjulaugsepoctnovdec";
    static const char days[] = "sunmontuewedthufrisat";
    const char *p = *pp;
    if (!cron_alpha(p[0]) || !cron_alpha(p[1]) || !cron_alpha(p[2]))
        return -1;
    if (cron_alpha(p[3]))
        return -1;
    int found = -1;
    if (min == 1 && max == 12) {
        for (int i = 0; i < 12; i++) {
            if (cron_lower(p[0]) == months[i * 3] &&
                cron_lower(p[1]) == months[i * 3 + 1] &&
                cron_lower(p[2]) == months[i * 3 + 2]) {
                found = i + 1;
                break;
            }
        }
    } else if (min == 0 && max == 7) {
        for (int i = 0; i < 7; i++) {
            if (cron_lower(p[0]) == days[i * 3] &&
                cron_lower(p[1]) == days[i * 3 + 1] &&
                cron_lower(p[2]) == days[i * 3 + 2]) {
                found = i;
                break;
            }
        }
    }
    if (found >= 0)
        *pp = p + 3;
    return found;
}

/* One value: decimal number or (for month / day-of-week fields) a name. */
static inline int cron_value(const char **pp, int min, int max, int *out)
{
    if (cron_alpha(**pp)) {
        int v = cron_name_to_num(pp, min, max);
        if (v < 0)
            return -1;
        *out = v;
        return 0;
    }
    return cron_num(pp, out);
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
        int open_range = 0;
        if (*p == '*') {
            a = min;
            b = max;
            p++;
        } else {
            if (cron_value(&p, min, max, &a) != 0) {
                *ok = 0;
                return 0;
            }
            if (*p == '-') {
                p++;
                if (cron_value(&p, min, max, &b) != 0) {
                    *ok = 0;
                    return 0;
                }
            } else {
                b = a;
                open_range = 1;
            }
        }
        if (*p == '/') {
            p++;
            if (cron_num(&p, &step) != 0 || step <= 0 || step > 100000) {
                *ok = 0;
                return 0;
            }
            /* Vixie cron: "N/step" without a range runs from N to max. */
            if (open_range)
                b = max;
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

static inline int cron_tz_parse(const char *s, int *out_min);
static inline int cron_tz_offset(const struct cron_table *t);
static inline int cron_weekday(int day, int month, int year);
static inline int cron_tz_is_dst(const char *s);
static inline long long cron_days_from_civil(int y, int m, int d);
static inline int cron_tz_offset_at(const char *s, int year, int mon,
                                    int day, int hour, int minute,
                                    int *out_min);
static inline int cron_tz_offset_at_table(const struct cron_table *t,
                                          int year, int mon, int day,
                                          int hour, int minute);
static inline const char *cron_table_tz_name(const struct cron_table *t);

/* Valid /etc/cron.d file name: non-empty, letters/digits/_/-, no dot. */
static inline int cron_file_name_ok(const char *name)
{
    if (name == 0 || name[0] == '\0')
        return 0;
    int n = 0;
    for (; name[n]; n++) {
        char c = name[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        if (n >= CRON_SOURCE_MAX - 8)
            return 0;
    }
    return 1;
}

/* Parse a crontab buffer and label its jobs with source ("" for the main
 * /etc/crontab, "cron.d/NAME" for a named file).  Returns 0 on success, -1
 * on error (with t->err_line and t->err set). */
static inline int cron_parse_src(const char *text, unsigned long len,
                                 struct cron_table *t, const char *source)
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
        int env_name_len = 0;
        int env_eq = 0;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == '_') {
            int i = 0;
            while ((p[i] >= 'A' && p[i] <= 'Z') ||
                   (p[i] >= 'a' && p[i] <= 'z') ||
                   (p[i] >= '0' && p[i] <= '9') || p[i] == '_')
                i++;
            int j = i;
            while (p[j] == ' ' || p[j] == '\t')
                j++;
            if (p[j] == '=') {
                is_env = 1;
                env_name_len = i;
                env_eq = j;
            }
        }
        if (is_env) {
            char *eqp = p + env_eq;
            if (env_name_len >= CRON_ENV_NAME) {
                cron_seterr(t, line_no, "environment name too long");
                return -1;
            }
            p[env_name_len] = '\0';
            if (t->env_count >= CRON_MAX_ENV) {
                cron_seterr(t, line_no, "too many environment variables");
                return -1;
            }
            *eqp = '\0';
            char *vp = eqp + 1;
            while (*vp == ' ' || *vp == '\t')
                vp++;
            int vl = 0;
            while (vp[vl])
                vl++;
            while (vl > 0 && cron_isspace(vp[vl - 1]))
                vl--;
            if (vl >= 2 && ((vp[0] == '"' && vp[vl - 1] == '"') ||
                            (vp[0] == '\'' && vp[vl - 1] == '\''))) {
                vp++;
                vl -= 2;
            }
            if (vl >= CRON_ENV_VAL) {
                cron_seterr(t, line_no, "environment value too long");
                return -1;
            }
            struct cron_env *ev = &t->env[t->env_count++];
            cron_copy(ev->name, (int)sizeof ev->name, p);
            for (int k = 0; k < vl; k++)
                ev->value[k] = vp[k];
            ev->value[vl] = '\0';
            if (cron_streq(ev->name, "CRON_TZ")) {
                int off = 0;
                if (cron_tz_parse(ev->value, &off) != 0) {
                                            cron_seterr(t, line_no,
                                "invalid CRON_TZ (UTC+N, UTC-N or Europe/Paris)");
                    return -1;
                }
            }
            continue;
        }

        if (t->count >= CRON_MAX_JOBS) {
            cron_seterr(t, line_no, "too many jobs");
            return -1;
        }
        struct cron_job *j = &t->jobs[t->count];
        j->line = line_no;
        j->reboot = 0;
        j->tz_offset = 0;
        cron_copy(j->source, (int)sizeof j->source, source ? source : "");
        j->command[0] = '\0';
        j->cron_stdin[0] = '\0';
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
        /* POSIX cron: unescaped % ends the command and starts stdin (further
         * % in the stdin text become newlines); \% is a literal percent. */
        int out = 0, si = 0, in_stdin = 0;
        for (int k = 0; k < cl; k++) {
            char c = cmd_start[k];
            if (c == '\\' && cmd_start[k + 1] == '%') {
                if (in_stdin) {
                    if (si < CRON_CMD_MAX - 1)
                        j->cron_stdin[si++] = '%';
                } else {
                    if (out < CRON_CMD_MAX - 1)
                        j->command[out++] = '%';
                }
                k++;
                continue;
            }
            if (c == '%') {
                if (!in_stdin) {
                    in_stdin = 1;
                    /* skip blanks between the command and its stdin text */
                    while (cmd_start[k + 1] == ' ' ||
                           cmd_start[k + 1] == '\t')
                        k++;
                } else if (si < CRON_CMD_MAX - 1) {
                    j->cron_stdin[si++] = '\n';
                }
                continue;
            }
            if (in_stdin) {
                if (si < CRON_CMD_MAX - 1)
                    j->cron_stdin[si++] = c;
            } else if (out < CRON_CMD_MAX - 1) {
                j->command[out++] = c;
            }
        }
        while (out > 0 && cron_isspace(j->command[out - 1]))
            out--;
        j->command[out] = '\0';
        j->cron_stdin[si] = '\0';
        t->count++;
    }
    int off = cron_tz_offset(t);
    for (int i = 0; i < t->count; i++)
        t->jobs[i].tz_offset = off;
    return 0;
}

static inline int cron_parse(const char *text, unsigned long len,
                             struct cron_table *t)
{
    return cron_parse_src(text, len, t, "");
}

/* Named timezones: standard (winter) offset in minutes east of the CMOS
 * reference clock and the DST rule: 0 none, 1 European Union (last Sunday
 * of March/October 01:00 UTC), 2 United States (second Sunday of March 02:00
 * standard time to first Sunday of November 02:00 daylight time), 3 Australia
 * (first Sunday of October 02:00 standard time to first Sunday of April 03:00
 * daylight time), 4 Chile (first Sunday of September 00:00 standard time to
 * first Sunday of April 00:00 daylight time), 5 Israel (Friday before the last
 * Sunday of March 02:00 standard time to last Sunday of October 02:00 daylight
 * time), 6 Lord Howe (first Sunday of October 02:00 standard time to first
 * Sunday of April 02:00 daylight time, 30-minute shift), 7 Morocco (UTC+0
 * during Ramadan 2019-2026, permanent UTC+0 from 20 September 2026), 8 Egypt
 * (last Friday of April 00:00 standard time to end of last Thursday of
 * October 24:00 daylight time). */
struct cron_named_zone {
    const char *name;
    int std_min;
    int dst_rule;
};

static const struct cron_named_zone cron_named_zones[] = {
    { "UTC", 0, 0 },
    { "GMT", 0, 0 },
    { "Etc/UTC", 0, 0 },
    { "Etc/GMT", 0, 0 },
    { "Europe/Paris", 60, 1 },
    { "Europe/Berlin", 60, 1 },
    { "Europe/Madrid", 60, 1 },
    { "Europe/Rome", 60, 1 },
    { "Europe/Brussels", 60, 1 },
    { "Europe/Amsterdam", 60, 1 },
    { "Europe/Vienna", 60, 1 },
    { "Europe/Prague", 60, 1 },
    { "Europe/Warsaw", 60, 1 },
    { "Europe/Stockholm", 60, 1 },
    { "Europe/Oslo", 60, 1 },
    { "Europe/Copenhagen", 60, 1 },
    { "Europe/Zurich", 60, 1 },
    { "Europe/London", 0, 1 },
    { "Europe/Dublin", 0, 1 },
    { "Europe/Lisbon", 0, 1 },
    { "Europe/Helsinki", 120, 1 },
    { "Europe/Athens", 120, 1 },
    { "Europe/Bucharest", 120, 1 },
    { "Europe/Kyiv", 120, 1 },
    { "Europe/Riga", 120, 1 },
    { "Europe/Tallinn", 120, 1 },
    { "Europe/Vilnius", 120, 1 },
    { "Europe/Sofia", 120, 1 },
    { "Europe/Moscow", 180, 0 },
    /* Americas (US DST rule: second Sunday March .. first Sunday November) */
    { "America/New_York", -300, 2 },
    { "America/Chicago", -360, 2 },
    { "America/Denver", -420, 2 },
    { "America/Los_Angeles", -480, 2 },
    { "America/Toronto", -300, 2 },
    { "America/Vancouver", -480, 2 },
    { "America/Anchorage", -540, 2 },
    { "America/Phoenix", -420, 0 },
    { "America/Mexico_City", -360, 0 },
    { "America/Sao_Paulo", -180, 0 },
    { "America/Argentina/Buenos_Aires", -180, 0 },
    { "America/Bogota", -300, 0 },
    { "America/Lima", -300, 0 },
    /* Asia (no DST in the table) */
    { "Asia/Tokyo", 540, 0 },
    { "Asia/Seoul", 540, 0 },
    { "Asia/Shanghai", 480, 0 },
    { "Asia/Hong_Kong", 480, 0 },
    { "Asia/Singapore", 480, 0 },
    { "Asia/Manila", 480, 0 },
    { "Asia/Jakarta", 420, 0 },
    { "Asia/Bangkok", 420, 0 },
    { "Asia/Kolkata", 330, 0 },
    { "Asia/Kathmandu", 345, 0 },
    { "Asia/Karachi", 300, 0 },
    { "Asia/Dubai", 240, 0 },
    { "Asia/Tehran", 210, 0 },
    { "Asia/Riyadh", 180, 0 },
    { "Asia/Dhaka", 360, 0 },
    /* Australia (rule 3: first Sunday Oct .. first Sunday Apr) */
    { "Australia/Sydney", 600, 3 },
    { "Australia/Melbourne", 600, 3 },
    { "Australia/Canberra", 600, 3 },
    { "Australia/Hobart", 600, 3 },
    { "Australia/Adelaide", 570, 3 },
    { "Australia/Brisbane", 600, 0 },
    { "Australia/Perth", 480, 0 },
    /* Chile (rule 4: first Sunday Sep .. first Sunday Apr) */
    { "America/Santiago", -240, 4 },
    /* Israel (rule 5: Friday before last Sunday Mar .. last Sunday Oct) */
    { "Asia/Jerusalem", 120, 5 },
    { "Asia/Tel_Aviv", 120, 5 },
    /* Africa */
    { "Africa/Cairo", 120, 8 },
    { "Africa/Johannesburg", 120, 0 },
    { "Africa/Lagos", 60, 0 },
    { "Africa/Casablanca", 0, 7 },
    { "Africa/Nairobi", 180, 0 },
    /* Australia, 30-minute DST */
    { "Australia/Lord_Howe", 630, 6 },
};

static inline const struct cron_named_zone *cron_zone_find(const char *s)
{
    if (s == 0)
        return 0;
    for (unsigned i = 0; i < sizeof cron_named_zones / sizeof cron_named_zones[0];
         i++)
        if (cron_streq(s, cron_named_zones[i].name))
            return &cron_named_zones[i];
    return 0;
}

/* Parse a fixed CRON_TZ value (UTC, GMT, UTC+N, UTC-N, GMT+N, GMT-N, optional
 * :MM, hours 0..14).  Returns 0 and sets *out_min, or -1 if invalid. */
static inline int cron_tz_parse_fixed(const char *s, int *out_min)
{
    if (s == 0 || s[0] == '\0')
        return -1;
    char a = (char)cron_lower((unsigned char)s[0]);
    char b = (char)cron_lower((unsigned char)s[1]);
    char c = (char)cron_lower((unsigned char)s[2]);
    if (!((a == 'u' && b == 't' && c == 'c') ||
          (a == 'g' && b == 'm' && c == 't')))
        return -1;
    const char *p = s + 3;
    if (*p == '\0') {
        *out_min = 0;
        return 0;
    }
    int sign;
    if (*p == '+')
        sign = 1;
    else if (*p == '-')
        sign = -1;
    else
        return -1;
    p++;
    int hh = 0, hd = 0;
    while (*p >= '0' && *p <= '9' && hd < 3) {
        hh = hh * 10 + (*p - '0');
        p++;
        hd++;
    }
    if (hd == 0 || hh > 14)
        return -1;
    int mm = 0;
    if (*p == ':') {
        p++;
        int md = 0;
        while (*p >= '0' && *p <= '9' && md < 3) {
            mm = mm * 10 + (*p - '0');
            p++;
            md++;
        }
        if (md == 0 || *p != '\0' || mm > 59)
            return -1;
    } else if (*p != '\0') {
        return -1;
    }
    int total = hh * 60 + mm;
    if (total > 14 * 60)
        return -1;
    *out_min = sign * total;
    return 0;
}

/* Parse CRON_TZ: a fixed UTC/GMT offset or a named zone.  For a named zone
 * *out_min receives the standard (winter) offset.  Returns 0 or -1. */
static inline int cron_tz_parse(const char *s, int *out_min)
{
    if (cron_tz_parse_fixed(s, out_min) == 0)
        return 0;
    const struct cron_named_zone *z = cron_zone_find(s);
    if (!z)
        return -1;
    *out_min = z->std_min;
    return 0;
}

static inline int cron_tz_is_dst(const char *s)
{
    const struct cron_named_zone *z = cron_zone_find(s);
    return z ? z->dst_rule != 0 : 0;
}

static inline int cron_is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static inline int cron_last_sunday(int year, int month)
{
    static const int dim[12] = { 31, 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31 };
    int d = dim[month - 1];
    if (month == 2 && cron_is_leap(year))
        d = 29;
    int wd = cron_weekday(d, month, year);
    if (wd < 0)
        wd = 0;
    return d - wd;
}

/* 1 when the UTC instant is inside the EU summer-time period: from the last
 * Sunday of March 01:00 UTC to the last Sunday of October 01:00 UTC. */
static inline int cron_eu_summer_utc(int year, int mon, int day, int hour,
                                     int minute)
{
    if (mon < 3 || mon > 10)
        return 0;
    if (mon > 3 && mon < 10)
        return 1;
    long long t = (long long)day * 1440LL + hour * 60LL + minute;
    if (mon == 3) {
        int sd = cron_last_sunday(year, 3);
        return t >= (long long)sd * 1440LL + 60LL;
    }
    int sd = cron_last_sunday(year, 10);
    return t < (long long)sd * 1440LL + 60LL;
}

/* n-th Sunday (1..5) of a month. */
static inline int cron_nth_sunday(int year, int month, int n)
{
    int wd = cron_weekday(1, month, year);
    if (wd < 0)
        wd = 0;
    int first = 1 + ((7 - wd) % 7);
    return first + 7 * (n - 1);
}

/* 1 when the UTC instant is inside the US summer-time period: from the
 * second Sunday of March 02:00 standard time to the first Sunday of November
 * 02:00 daylight time (01:00 standard time), converted to UTC using the
 * zone's standard offset. */
static inline int cron_us_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon < 3 || mon > 11)
        return 0;
    if (mon > 3 && mon < 11)
        return 1;
    long long t = (long long)day * 1440LL + hour * 60LL + minute;
    if (mon == 3) {
        int sd = cron_nth_sunday(year, 3, 2);
        long long start = (long long)sd * 1440LL + (120 - std_min);
        return t >= start;
    }
    int sd = cron_nth_sunday(year, 11, 1);
    long long end = (long long)sd * 1440LL + (60 - std_min);
    return t < end;
}

/* Australia: DST from first Sunday of October 02:00 standard time to first
 * Sunday of April 03:00 daylight time (equivalent to 02:00 standard).  Both
 * instants are in UTC on the previous day for eastern states. */
static inline int cron_au_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon > 10 || mon < 4)
        return 1;
    if (mon > 4 && mon < 10)
        return 0;
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    long long edge = 120 - std_min;
    if (mon == 4) {
        int sd = cron_nth_sunday(year, 4, 1);
        long long end = cron_days_from_civil(year, 4, sd) * 1440LL + edge;
        return t < end;
    }
    if (mon == 10) {
        int sd = cron_nth_sunday(year, 10, 1);
        long long start = cron_days_from_civil(year, 10, sd) * 1440LL + edge;
        return t >= start;
    }
    return 0;
}

/* Chile: DST from first Sunday of September 00:00 standard time to first
 * Sunday of April 00:00 daylight time (03:00 UTC for mainland Chile). */
static inline int cron_cl_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon > 4 && mon < 9)
        return 0;
    if (mon > 9 || mon < 4)
        return 1;
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    if (mon == 4) {
        int sd = cron_nth_sunday(year, 4, 1);
        long long end = cron_days_from_civil(year, 4, sd) * 1440LL +
                        (0 - (std_min + 60));
        return t < end;
    }
    int sd = cron_nth_sunday(year, 9, 1);
    long long start = cron_days_from_civil(year, 9, sd) * 1440LL +
                      (0 - std_min);
    return t >= start;
}

/* Israel: DST from Friday before the last Sunday of March 02:00 standard time
 * (00:00 UTC) to last Sunday of October 02:00 daylight time (23:00 UTC on
 * Saturday). */
static inline int cron_il_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon > 3 && mon < 10)
        return 1;
    if (mon < 3 || mon > 10)
        return 0;
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    if (mon == 3) {
        int ls = cron_last_sunday(year, 3);
        int fri = ls - 2;
        long long start = cron_days_from_civil(year, 3, fri) * 1440LL +
                          (120 - std_min);
        return t >= start;
    }
    int ls = cron_last_sunday(year, 10);
    long long end = cron_days_from_civil(year, 10, ls) * 1440LL +
                    (120 - (std_min + 60));
    return t < end;
}

/* Last given weekday in a month, weekday 0=Sunday..6=Saturday. */
static inline int cron_last_weekday(int year, int month, int wd_target)
{
    static const int dim[12] = { 31, 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31 };
    int d = dim[month - 1];
    if (month == 2 && cron_is_leap(year))
        d = 29;
    int wd = cron_weekday(d, month, year);
    if (wd < 0)
        wd = 0;
    int back = (wd - wd_target + 7) % 7;
    return d - back;
}

/* Lord Howe: first Sunday of October 02:00 standard (02:30 DST) to first
 * Sunday of April 02:00 daylight (01:30 standard). */
static inline int cron_lh_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon > 10 || mon < 4)
        return 1;
    if (mon > 4 && mon < 10)
        return 0;
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    if (mon == 4) {
        int sd = cron_nth_sunday(year, 4, 1);
        long long end = cron_days_from_civil(year, 4, sd) * 1440LL +
                        (120 - (std_min + 30));
        return t < end;
    }
    int sd = cron_nth_sunday(year, 10, 1);
    long long start = cron_days_from_civil(year, 10, sd) * 1440LL +
                      (120 - std_min);
    return t >= start;
}

/* Morocco (Africa/Casablanca), tzdb 2026f: UTC+1 from 28 October 2018 with
 * UTC+0 pauses during Ramadan (dates fixed per year by decree), then UTC+0
 * permanently from 20 September 2026 02:00 local (01:00 UTC). */
static inline int cron_ma_offset_at(int year, int mon, int day, int hour,
                                    int minute)
{
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    if (year < 2018)
        return 0;
    if (year == 2018)
        return t >= cron_days_from_civil(2018, 10, 28) * 1440LL + 120
                   ? 60 : 0;
    if (year > 2026)
        return 0;
    if (year == 2026 &&
        t >= cron_days_from_civil(2026, 9, 20) * 1440LL + 60)
        return 0;
    static const struct {
        short y;
        unsigned char m1, d1, m2, d2;
    } ram[] = {
        { 2019, 5, 5, 6, 9 },
        { 2020, 4, 19, 5, 31 },
        { 2021, 4, 11, 5, 16 },
        { 2022, 3, 27, 5, 8 },
        { 2023, 3, 19, 4, 23 },
        { 2024, 3, 10, 4, 14 },
        { 2025, 2, 23, 4, 6 },
        { 2026, 2, 15, 3, 22 },
    };
    for (unsigned i = 0; i < sizeof ram / sizeof ram[0]; i++) {
        if (ram[i].y != year)
            continue;
        long long a = cron_days_from_civil(year, ram[i].m1, ram[i].d1) *
                          1440LL + 120;
        long long b = cron_days_from_civil(year, ram[i].m2, ram[i].d2) *
                          1440LL + 120;
        if (t >= a && t < b)
            return 0;
        break;
    }
    return 60;
}

/* Egypt: DST from last Friday of April 00:00 standard time (22:00 UTC on
 * Thursday) to end of last Thursday of October 24:00 daylight time (21:00 UTC
 * on Thursday). */
static inline int cron_eg_summer_utc(int year, int mon, int day, int hour,
                                     int minute, int std_min)
{
    if (mon > 4 && mon < 10)
        return 1;
    if (mon < 4 || mon > 10)
        return 0;
    long long t = cron_days_from_civil(year, mon, day) * 1440LL +
                  hour * 60LL + minute;
    if (mon == 4) {
        int fri = cron_last_weekday(year, 4, 5);
        long long start = cron_days_from_civil(year, 4, fri) * 1440LL +
                          (0 - std_min);
        return t >= start;
    }
    int thu = cron_last_weekday(year, 10, 4);
    long long end = cron_days_from_civil(year, 10, thu) * 1440LL +
                    (1440 - (std_min + 60));
    return t < end;
}

/* Offset in minutes of CRON_TZ s at a UTC reference instant. */
static inline int cron_tz_offset_at(const char *s, int year, int mon,
                                    int day, int hour, int minute,
                                    int *out_min)
{
    int base = 0;
    if (cron_tz_parse_fixed(s, &base) == 0) {
        *out_min = base;
        return 0;
    }
    const struct cron_named_zone *z = cron_zone_find(s);
    if (!z)
        return -1;
    int off = z->std_min;
    if (z->dst_rule == 1 && cron_eu_summer_utc(year, mon, day, hour, minute))
        off += 60;
    else if (z->dst_rule == 2 &&
             cron_us_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 60;
    else if (z->dst_rule == 3 &&
             cron_au_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 60;
    else if (z->dst_rule == 4 &&
             cron_cl_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 60;
    else if (z->dst_rule == 5 &&
             cron_il_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 60;
    else if (z->dst_rule == 6 &&
             cron_lh_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 30;
    else if (z->dst_rule == 7)
        off = cron_ma_offset_at(year, mon, day, hour, minute);
    else if (z->dst_rule == 8 &&
             cron_eg_summer_utc(year, mon, day, hour, minute, z->std_min))
        off += 60;
    *out_min = off;
    return 0;
}

/* Days since 1970-01-01 for a civil date (month 1..12). */
static inline long long cron_days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 +
                              d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

static inline void cron_civil_from_days(long long z, int *oy, int *om, int *od)
{
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    int d = (int)(doy - (153 * mp + 2) / 5 + 1);
    int m = (int)(mp + (mp < 10 ? 3 : -9));
    y += (m <= 2);
    *oy = (int)y;
    *om = m;
    *od = d;
}

/* Shift a date/time by offset_min minutes (positive = ahead). */
static inline void cron_shift_minutes(int year, int mon, int day, int hour,
                                      int minute, int offset_min,
                                      int *oy, int *omon, int *oday,
                                      int *ohour, int *ominute)
{
    long long days = cron_days_from_civil(year, mon, day);
    long long total = days * 1440LL + hour * 60LL + minute + offset_min;
    long long dd = total / 1440;
    long long rem = total % 1440;
    if (rem < 0) {
        rem += 1440;
        dd--;
    }
    cron_civil_from_days(dd, oy, omon, oday);
    *ohour = (int)(rem / 60);
    *ominute = (int)(rem % 60);
}

static inline const char *cron_table_tz_name(const struct cron_table *t)
{
    for (int e = 0; e < t->env_count; e++)
        if (cron_streq(t->env[e].name, "CRON_TZ"))
            return t->env[e].value;
    return "";
}

/* Effective CRON_TZ standard offset of a parsed table (0 when unset). */
static inline int cron_tz_offset(const struct cron_table *t)
{
    const char *tz = cron_table_tz_name(t);
    int off = 0;
    if (tz[0] && cron_tz_parse(tz, &off) == 0)
        return off;
    return 0;
}

/* CRON_TZ offset of a parsed table at a UTC reference instant (applies the
 * European summer-time rule for named zones). */
static inline int cron_tz_offset_at_table(const struct cron_table *t,
                                          int year, int mon, int day,
                                          int hour, int minute)
{
    const char *tz = cron_table_tz_name(t);
    int off = 0;
    if (tz[0] && cron_tz_offset_at(tz, year, mon, day, hour, minute, &off) == 0)
        return off;
    return 0;
}

/* @reboot persistence markers: one source label per line ("crontab" for the
 * main file, "cron.d/NAME" for named files). */
static inline int cron_len(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static inline const char *cron_boot_key(const char *src)
{
    return (src && src[0]) ? src : "crontab";
}

static inline int cron_boot_mark_has(const char *text, const char *src)
{
    if (!text || !src)
        return 0;
    const char *key = cron_boot_key(src);
    int kl = cron_len(key);
    const char *p = text;
    while (*p) {
        const char *e = p;
        while (*e && *e != '\n' && *e != '\r')
            e++;
        if (e - p == kl) {
            int same = 1;
            for (int i = 0; i < kl; i++)
                if (p[i] != key[i]) {
                    same = 0;
                    break;
                }
            if (same)
                return 1;
        }
        while (*e && *e != '\n')
            e++;
        if (*e == '\n')
            e++;
        if (e == p)
            break;
        p = e;
    }
    return 0;
}

static inline void cron_boot_mark_add(char *buf, int cap, const char *src)
{
    if (!buf || cap <= 0 || cron_boot_mark_has(buf, src))
        return;
    const char *key = cron_boot_key(src);
    int kl = cron_len(key);
    int n = cron_len(buf);
    if (n + kl + 1 >= cap)
        return; /* no partial label */
    for (int i = 0; i < kl; i++)
        buf[n++] = key[i];
    buf[n++] = '\n';
    buf[n] = '\0';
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
