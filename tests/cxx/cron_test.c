/* Host test for the cron engine (src/user/cron_core.h).
 * Checks crontab parsing (fields, comments, env lines, macros, errors),
 * field matching (lists, ranges, steps, bounds, Sunday=0/7), day-of-month /
 * day-of-week semantics, and Sakamoto weekdays for known dates.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "cron_core.h"
#include "at_core.h"

static int failures = 0;
static int checks = 0;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static int parse(const char *text, struct cron_table *t)
{
    return cron_parse(text, (unsigned long)strlen(text), t);
}

static const char *sample =
    "# sample crontab\n"
    "SHELL=/bin/sh\n"
    "PATH=/bin:/usr/bin\n"
    "\n"
    "  # indented comment\n"
    "*/5 * * * * echo tick\n"
    "0 3 * * 1-5 /bin/cleanup --all\n"
    "30 4 1,15 * * echo midmonth\n"
    "@reboot echo boot\n"
    "@daily echo day\n";

static void test_parse_sample(void)
{
    struct cron_table t;
    int r = parse(sample, &t);
    check(r == 0, "sample parses");
    check(t.count == 5, "sample has 5 jobs");
    if (r != 0 || t.count != 5)
        return;
    check(strcmp(t.jobs[0].minute, "*/5") == 0 &&
          strcmp(t.jobs[0].hour, "*") == 0 &&
          strcmp(t.jobs[0].command, "echo tick") == 0,
          "job 0 fields and command");
    check(t.jobs[0].line == 6, "job 0 line number");
    check(strcmp(t.jobs[1].dow, "1-5") == 0 &&
          strcmp(t.jobs[1].command, "/bin/cleanup --all") == 0,
          "job 1 command with spaces");
    check(strcmp(t.jobs[2].dom, "1,15") == 0, "job 2 list");
    check(t.jobs[3].reboot == 1 && cron_job_reboot(&t.jobs[3]) == 1 &&
          strcmp(t.jobs[3].command, "echo boot") == 0,
          "@reboot parsed");
    check(t.jobs[4].reboot == 0 &&
          strcmp(t.jobs[4].minute, "0") == 0 &&
          strcmp(t.jobs[4].hour, "0") == 0 &&
          strcmp(t.jobs[4].dom, "*") == 0,
          "@daily macro expands");
}

static void test_field_matching(void)
{
    struct cron_table t;
    /* one rule per line, distinct commands */
    const char *mk =
        "*/5 * * * * every5\n"
        "1,3,5 * * * * list\n"
        "10-12 * * * * range\n"
        "10-20/5 * * * * stepped\n"
        "0 0 * * 7 sunday7\n"
        "0 0 * * 0 sunday0\n"
        "0 0 * * 1-5 weekdays\n";
    check(parse(mk, &t) == 0 && t.count == 7, "matching table parses");

    check(cron_job_match(&t.jobs[0], 0, 12, 1, 1, 1) == 1, "*/5 at 0");
    check(cron_job_match(&t.jobs[0], 5, 12, 1, 1, 1) == 1, "*/5 at 5");
    check(cron_job_match(&t.jobs[0], 4, 12, 1, 1, 1) == 0, "*/5 rejects 4");
    check(cron_job_match(&t.jobs[0], 55, 12, 1, 1, 1) == 1, "*/5 at 55");
    check(cron_job_match(&t.jobs[0], 59, 12, 1, 1, 1) == 0, "*/5 rejects 59");

    check(cron_job_match(&t.jobs[1], 1, 0, 1, 1, 0) == 1, "list 1");
    check(cron_job_match(&t.jobs[1], 3, 0, 1, 1, 0) == 1, "list 3");
    check(cron_job_match(&t.jobs[1], 5, 0, 1, 1, 0) == 1, "list 5");
    check(cron_job_match(&t.jobs[1], 2, 0, 1, 1, 0) == 0, "list rejects 2");

    for (int m = 10; m <= 12; m++)
        check(cron_job_match(&t.jobs[2], m, 0, 1, 1, 0) == 1, "range in");
    check(cron_job_match(&t.jobs[2], 9, 0, 1, 1, 0) == 0, "range low out");
    check(cron_job_match(&t.jobs[2], 13, 0, 1, 1, 0) == 0, "range high out");

    check(cron_job_match(&t.jobs[3], 10, 0, 1, 1, 0) == 1, "step 10");
    check(cron_job_match(&t.jobs[3], 15, 0, 1, 1, 0) == 1, "step 15");
    check(cron_job_match(&t.jobs[3], 20, 0, 1, 1, 0) == 1, "step 20");
    check(cron_job_match(&t.jobs[3], 12, 0, 1, 1, 0) == 0, "step rejects 12");

    check(cron_job_match(&t.jobs[4], 0, 0, 1, 1, 0) == 1,
          "dow 7 matches Sunday 0");
    check(cron_job_match(&t.jobs[4], 0, 0, 1, 1, 6) == 0,
          "dow 7 rejects Saturday");
    check(cron_job_match(&t.jobs[5], 0, 0, 1, 1, 0) == 1,
          "dow 0 matches Sunday 0");
    check(cron_job_match(&t.jobs[5], 0, 0, 1, 1, 1) == 0,
          "dow 0 rejects Monday");
    check(cron_job_match(&t.jobs[6], 0, 0, 1, 1, 1) == 1,
          "1-5 Monday");
    check(cron_job_match(&t.jobs[6], 0, 0, 1, 1, 5) == 1,
          "1-5 Friday");
    check(cron_job_match(&t.jobs[6], 0, 0, 1, 1, 6) == 0,
          "1-5 rejects Saturday");
    check(cron_job_match(&t.jobs[6], 0, 0, 1, 1, 0) == 0,
          "1-5 rejects Sunday");

    /* hour and month bounds */
    const char *mk2 =
        "0 23 31 12 * edge\n"
        "0 0 * * * midnight\n";
    check(parse(mk2, &t) == 0, "edge table parses");
    check(cron_job_match(&t.jobs[0], 0, 23, 31, 12, 4) == 1, "edge match");
    check(cron_job_match(&t.jobs[0], 0, 22, 31, 12, 4) == 0, "hour reject");
    check(cron_job_match(&t.jobs[0], 0, 23, 31, 11, 4) == 0, "month reject");
    check(cron_job_match(&t.jobs[1], 0, 0, 29, 2, 0) == 1, "star fields match");
}

static void test_dom_dow_semantics(void)
{
    struct cron_table t;
    const char *mk =
        "0 0 13 * 5 both\n"   /* dom and dow restricted -> OR */
        "0 0 * * 5 friday\n"
        "0 0 13 * * thirtheenth\n"
        "0 0 * * * any\n";
    check(parse(mk, &t) == 0 && t.count == 4, "dom/dow table parses");
    /* day 13 on a Tuesday (dow 2): matches because dom==13 */
    check(cron_job_match(&t.jobs[0], 0, 0, 13, 6, 2) == 1,
          "dom/dow OR: dom matches");
    /* Friday the 7th: matches because dow==5 */
    check(cron_job_match(&t.jobs[0], 0, 0, 7, 6, 5) == 1,
          "dom/dow OR: dow matches");
    /* Monday the 8th: neither -> no match */
    check(cron_job_match(&t.jobs[0], 0, 0, 8, 6, 1) == 0,
          "dom/dow OR: neither rejects");
    check(cron_job_match(&t.jobs[1], 0, 0, 13, 6, 2) == 0,
          "dom star, dow restricted rejects");
    check(cron_job_match(&t.jobs[2], 0, 0, 13, 6, 2) == 1,
          "dow star, dom restricted matches");
    check(cron_job_match(&t.jobs[2], 0, 0, 14, 6, 2) == 0,
          "dow star, dom restricted rejects");
    check(cron_job_match(&t.jobs[3], 0, 0, 14, 6, 2) == 1,
          "both star matches any day");
}

static void test_macros_and_reboot(void)
{
    struct cron_table t;
    const char *mk =
        "@reboot boot\n"
        "@hourly hourly\n"
        "@midnight midnight\n"
        "@weekly weekly\n"
        "@monthly monthly\n"
        "@yearly yearly\n"
        "@annually annually\n";
    check(parse(mk, &t) == 0 && t.count == 7, "macros parse");
    check(cron_job_match(&t.jobs[0], 0, 0, 1, 1, 0) == 0,
          "@reboot never matches a clock minute");
    check(cron_job_reboot(&t.jobs[0]) == 1, "@reboot flag");
    check(cron_job_match(&t.jobs[1], 0, 17, 9, 4, 3) == 1, "@hourly");
    check(cron_job_match(&t.jobs[1], 1, 17, 9, 4, 3) == 0, "@hourly minute");
    check(cron_job_match(&t.jobs[2], 0, 0, 9, 4, 3) == 1, "@midnight");
    check(cron_job_match(&t.jobs[2], 0, 1, 9, 4, 3) == 0, "@midnight hour");
    check(cron_job_match(&t.jobs[3], 0, 0, 9, 4, 0) == 1, "@weekly Sunday");
    check(cron_job_match(&t.jobs[3], 0, 0, 9, 4, 1) == 0, "@weekly Monday");
    check(cron_job_match(&t.jobs[4], 0, 0, 1, 4, 3) == 1, "@monthly day 1");
    check(cron_job_match(&t.jobs[4], 0, 0, 2, 4, 3) == 0, "@monthly day 2");
    check(cron_job_match(&t.jobs[5], 0, 0, 1, 1, 3) == 1, "@yearly");
    check(cron_job_match(&t.jobs[5], 0, 0, 1, 2, 3) == 0, "@yearly month");
    check(cron_job_match(&t.jobs[6], 0, 0, 1, 1, 3) == 1, "@annually");
}

static void test_parse_errors(void)
{
    struct cron_table t;
    check(parse("60 * * * * echo x\n", &t) != 0 &&
          strstr(t.err, "minute") != NULL && t.err_line == 1,
          "minute 60 rejected");
    check(parse("0 24 * * * echo x\n", &t) != 0 &&
          strstr(t.err, "hour") != NULL, "hour 24 rejected");
    check(parse("0 0 0 * * echo x\n", &t) != 0 &&
          strstr(t.err, "day-of-month") != NULL, "day 0 rejected");
    check(parse("0 0 32 * * echo x\n", &t) != 0, "day 32 rejected");
    check(parse("0 0 * 0 * echo x\n", &t) != 0 &&
          strstr(t.err, "month") != NULL, "month 0 rejected");
    check(parse("0 0 * 13 * echo x\n", &t) != 0, "month 13 rejected");
    check(parse("0 0 * * 8 echo x\n", &t) != 0 &&
          strstr(t.err, "day-of-week") != NULL, "dow 8 rejected");
    check(parse("* * * * *\n", &t) != 0 &&
          strstr(t.err, "missing command") != NULL,
          "missing command rejected");
    check(parse("*/0 * * * * echo x\n", &t) != 0, "step 0 rejected");
    check(parse("5-2 * * * * echo x\n", &t) != 0, "reversed range rejected");
    check(parse("a * * * * echo x\n", &t) != 0, "letters rejected");
    check(parse("1,,2 * * * * echo x\n", &t) != 0, "empty list item rejected");
    check(parse("1- * * * * echo x\n", &t) != 0, "dangling range rejected");
    check(parse("1/ * * * * echo x\n", &t) != 0, "dangling step rejected");
    check(parse("* * * *\n", &t) != 0 &&
          strstr(t.err, "expected 5") != NULL, "four fields rejected");
    check(parse("@unknown echo x\n", &t) != 0 &&
          strstr(t.err, "unknown macro") != NULL, "unknown macro rejected");
    check(parse("\n\n*/5 * * * * echo x\n0 99 * * * bad\n", &t) != 0 &&
          t.err_line == 4, "error line number reported");
    /* long lines / fields / command / too many jobs */
    char buf[1024];
    strcpy(buf, "* * * * * ");
    for (int i = 0; i < 200; i++)
        strcat(buf, "x");
    strcat(buf, "\n");
    check(parse(buf, &t) != 0 && strstr(t.err, "command too long") != NULL,
          "command too long rejected");
    strcpy(buf, "*/");
    for (int i = 0; i < 60; i++)
        strcat(buf, "1");
    strcat(buf, " * * * * echo x\n");
    check(parse(buf, &t) != 0 && strstr(t.err, "field too long") != NULL,
          "field too long rejected");
    memset(buf, 'x', 300);
    buf[300] = '\n';
    buf[301] = '\0';
    check(parse(buf, &t) != 0 && strstr(t.err, "line too long") != NULL,
          "line too long rejected");
    buf[0] = '\0';
    for (int i = 0; i < 30; i++)
        strcat(buf, "* * * * * echo x\n");
    check(parse(buf, &t) != 0 && strstr(t.err, "too many jobs") != NULL,
          "too many jobs rejected");
    /* empty crontab is valid */
    check(parse("# nothing\n\n", &t) == 0 && t.count == 0,
          "empty crontab parses");
}

static void test_weekday(void)
{
    check(cron_weekday(26, 12, 2026) == 6, "2026-12-26 is Saturday");
    check(cron_weekday(25, 12, 2026) == 5, "2026-12-25 is Friday");
    check(cron_weekday(29, 2, 2024) == 4, "2024-02-29 is Thursday");
    check(cron_weekday(1, 1, 2000) == 6, "2000-01-01 is Saturday");
    check(cron_weekday(31, 12, 1999) == 5, "1999-12-31 is Friday");
    check(cron_weekday(1, 1, 2024) == 1, "2024-01-01 is Monday");
    check(cron_weekday(4, 7, 2026) == 6, "2026-07-04 is Saturday");
    check(cron_weekday(1, 1, 2024) == 1 && cron_weekday(0, 1, 2024) == -1,
          "invalid inputs handled");
}

static void test_names_and_percent(void)
{
    struct cron_table t;
    const char *mk =
        "0 0 1 jan * winter\n"
        "30 8 * * mon-fri work\n"
        "0 0 * dec * yule\n"
        "0 0 * jan-mar * spring\n"
        "0 0 * * TUE/2 odd\n";
    check(parse(mk, &t) == 0 && t.count == 5, "named fields parse");
    check(cron_job_match(&t.jobs[0], 0, 0, 1, 1, 3) == 1, "jan matches month 1");
    check(cron_job_match(&t.jobs[0], 0, 0, 1, 2, 3) == 0,
          "jan rejects month 2");
    check(cron_job_match(&t.jobs[1], 30, 8, 14, 6, 1) == 1,
          "mon-fri matches Monday");
    check(cron_job_match(&t.jobs[1], 30, 8, 18, 6, 5) == 1,
          "mon-fri matches Friday");
    check(cron_job_match(&t.jobs[1], 30, 8, 19, 6, 6) == 0,
          "mon-fri rejects Saturday");
    check(cron_job_match(&t.jobs[1], 30, 8, 20, 6, 0) == 0,
          "mon-fri rejects Sunday");
    check(cron_job_match(&t.jobs[2], 0, 0, 25, 12, 5) == 1,
          "dec (upper) matches month 12");
    check(cron_job_match(&t.jobs[3], 0, 0, 1, 2, 1) == 1,
          "jan-mar matches February");
    check(cron_job_match(&t.jobs[3], 0, 0, 1, 4, 1) == 0,
          "jan-mar rejects April");
    check(cron_job_match(&t.jobs[4], 0, 0, 1, 1, 2) == 1,
          "tue/2 matches Tuesday");
    check(cron_job_match(&t.jobs[4], 0, 0, 1, 1, 4) == 1,
          "tue/2 matches Thursday");
    check(cron_job_match(&t.jobs[4], 0, 0, 1, 1, 3) == 0,
          "tue/2 rejects Wednesday");

    check(parse("0 0 * foo * x\n", &t) != 0 &&
          strstr(t.err, "month") != NULL, "invalid month name rejected");
    check(parse("0 0 * * xyz x\n", &t) != 0 &&
          strstr(t.err, "day-of-week") != NULL,
          "invalid weekday name rejected");
    check(parse("0 0 * janx * x\n", &t) != 0, "four-letter name rejected");
    check(parse("0 0 * * sunday x\n", &t) != 0, "full weekday name rejected");
    check(parse("0 0 mon * * x\n", &t) != 0, "weekday name in dom rejected");
    check(parse("0 0 * * sun x\n", &t) == 0, "sun accepted in dow");

    /* % translation: ends the command, starts stdin, \% is literal */
    const char *pmk =
        "0 0 * * * cat > out % line1%line2\n"
        "0 0 * * * echo 100\\% done\n"
        "0 0 * * * printf hi%first\n"
        "0 0 * * * echo plain\n";
    check(parse(pmk, &t) == 0 && t.count == 4, "percent table parses");
    check(strcmp(t.jobs[0].command, "cat > out") == 0 &&
          strcmp(t.jobs[0].cron_stdin, "line1\nline2") == 0,
          "% splits command and stdin with newlines");
    check(strcmp(t.jobs[1].command, "echo 100% done") == 0 &&
          t.jobs[1].cron_stdin[0] == '\0',
          "backslash-percent is a literal percent");
    check(strcmp(t.jobs[2].command, "printf hi") == 0 &&
          strcmp(t.jobs[2].cron_stdin, "first") == 0,
          "stdin single line");
    check(strcmp(t.jobs[3].command, "echo plain") == 0 &&
          t.jobs[3].cron_stdin[0] == '\0', "no percent leaves stdin empty");
}

static void test_env_variables(void)
{
    struct cron_table t;
    const char *mk =
        "SHELL=/bin/sh\n"
        "PATH=/bin:/usr/bin\n"
        " GREETING = \"hello world\"  \n"
        "EMPTY=\n"
        "SINGLE='a b'\n"
        "0 0 * * * echo job\n";
    check(parse(mk, &t) == 0 && t.count == 1, "env table parses");
    check(t.env_count == 5, "five env variables stored");
    check(strcmp(t.env[0].name, "SHELL") == 0 &&
          strcmp(t.env[0].value, "/bin/sh") == 0, "SHELL stored");
    check(strcmp(t.env[1].name, "PATH") == 0 &&
          strcmp(t.env[1].value, "/bin:/usr/bin") == 0, "PATH stored");
    check(strcmp(t.env[2].name, "GREETING") == 0 &&
          strcmp(t.env[2].value, "hello world") == 0,
          "spaces and double quotes handled");
    check(strcmp(t.env[3].name, "EMPTY") == 0 &&
          strcmp(t.env[3].value, "") == 0, "empty value stored");
    check(strcmp(t.env[4].name, "SINGLE") == 0 &&
          strcmp(t.env[4].value, "a b") == 0, "single quotes handled");

    char buf[2048];
    buf[0] = '\0';
    for (int i = 0; i < 17; i++) {
        char line[32];
        snprintf(line, sizeof line, "V%d=x\n", i);
        strcat(buf, line);
    }
    check(parse(buf, &t) != 0 &&
          strstr(t.err, "too many environment") != NULL,
          "too many env variables rejected");
    check(parse("ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567=x\n", &t) != 0 &&
          strstr(t.err, "environment name too long") != NULL,
          "env name too long rejected");
    strcpy(buf, "BIG=");
    for (int i = 0; i < 130; i++)
        strcat(buf, "x");
    strcat(buf, "\n");
    check(parse(buf, &t) != 0 &&
          strstr(t.err, "environment value too long") != NULL,
          "env value too long rejected");
}

static void test_cron_tz(void)
{
    int off = 99;
    check(cron_tz_parse("UTC", &off) == 0 && off == 0, "UTC offset 0");
    check(cron_tz_parse("GMT", &off) == 0 && off == 0, "GMT offset 0");
    check(cron_tz_parse("UTC+2", &off) == 0 && off == 120, "UTC+2 = +120");
    check(cron_tz_parse("UTC-5", &off) == 0 && off == -300, "UTC-5 = -300");
    check(cron_tz_parse("GMT+5:30", &off) == 0 && off == 330,
          "GMT+5:30 = +330");
    check(cron_tz_parse("utc-0:45", &off) == 0 && off == -45,
          "lowercase utc and minutes");
    check(cron_tz_parse("UTC+14", &off) == 0 && off == 840, "max +14");
    check(cron_tz_parse("UTC+15", &off) != 0, "+15 rejected");
    check(cron_tz_parse("UTC+2:60", &off) != 0, "minute 60 rejected");
    check(cron_tz_parse("UTC2", &off) != 0, "missing sign rejected");
    check(cron_tz_parse("Europe/Paris", &off) == 0 && off == 60,
          "named zone accepted with its standard offset");
    check(cron_tz_parse("Europe/London", &off) == 0 && off == 0,
          "London standard offset 0");
    check(cron_tz_parse("Europe/Helsinki", &off) == 0 && off == 120,
          "Helsinki standard offset +120");
    check(cron_tz_parse("Europe/Moscow", &off) == 0 && off == 180,
          "Moscow fixed offset +180");
    check(cron_tz_parse("Europe/Atlantis", &off) != 0,
          "unknown named zone rejected");
    check(cron_tz_parse("", &off) != 0, "empty rejected");

    struct cron_table t;
    check(parse("CRON_TZ=UTC+2\n0 1 * * * echo job\n", &t) == 0 &&
          cron_tz_offset(&t) == 120, "CRON_TZ stored and read");
    check(parse("0 1 * * * echo job\n", &t) == 0 && cron_tz_offset(&t) == 0,
          "no CRON_TZ means offset 0");
    check(parse("CRON_TZ=Mars/Olympus\n0 1 * * * echo job\n", &t) != 0 &&
          strstr(t.err, "CRON_TZ") != NULL && t.err_line == 1,
          "invalid CRON_TZ rejected with line number");

    /* date/time shift and rollover */
    int y, mo, d, hh, mm;
    cron_shift_minutes(2026, 12, 31, 23, 30, 120, &y, &mo, &d, &hh, &mm);
    check(y == 2027 && mo == 1 && d == 1 && hh == 1 && mm == 30,
          "+120 rolls year over to 2027-01-01 01:30");
    check(cron_weekday(d, mo, y) == 5, "2027-01-01 is a Friday");
    cron_shift_minutes(2026, 3, 1, 1, 0, -300, &y, &mo, &d, &hh, &mm);
    check(y == 2026 && mo == 2 && d == 28 && hh == 20 && mm == 0,
          "-300 rolls back to 2026-02-28 20:00");
    cron_shift_minutes(2026, 6, 15, 12, 0, 330, &y, &mo, &d, &hh, &mm);
    check(y == 2026 && mo == 6 && d == 15 && hh == 17 && mm == 30,
          "+5:30 shifts hours and minutes");
    cron_shift_minutes(2026, 1, 1, 0, 0, 0, &y, &mo, &d, &hh, &mm);
    check(y == 2026 && mo == 1 && d == 1 && hh == 0 && mm == 0,
          "zero offset is identity");

    /* scheduling with CRON_TZ: RTC 2026-12-31 23:30 + UTC+2 = 2027-01-01 01:30 */
    check(parse("CRON_TZ=UTC+2\n30 1 1 1 fri echo newyear\n", &t) == 0,
          "tz fixture parses");
    int o = cron_tz_offset(&t);
    cron_shift_minutes(2026, 12, 31, 23, 30, o, &y, &mo, &d, &hh, &mm);
    check(cron_job_match(&t.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "job matches shifted date, time and weekday");
    check(cron_job_match(&t.jobs[0], 30, 23, 31, 12,
                         cron_weekday(31, 12, 2026)) == 0,
          "job does not match unshifted RTC time");
    /* RTC 01:00 on 2026-03-01 with UTC-5 = 2026-02-28 20:00 Saturday */
    check(parse("CRON_TZ=UTC-5\n0 20 28 2 sat echo back\n", &t) == 0,
          "negative tz fixture parses");
    o = cron_tz_offset(&t);
    cron_shift_minutes(2026, 3, 1, 1, 0, o, &y, &mo, &d, &hh, &mm);
    check(cron_job_match(&t.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "negative offset matches previous day and weekday");
}

static void test_named_crontabs(void)
{
    check(cron_file_name_ok("backup") == 1, "plain name accepted");
    check(cron_file_name_ok("job_1-a") == 1, "letters digits _ - accepted");
    check(cron_file_name_ok("A") == 1, "single letter accepted");
    check(cron_file_name_ok("abcdefghijklmnopqrstuvwxyz012345") == 1,
          "32 char name accepted");
    check(cron_file_name_ok("abcdefghijklmnopqrstuvwxyz0123456") == 0,
          "33 char name rejected");
    check(cron_file_name_ok(".hidden") == 0, "dot name rejected");
    check(cron_file_name_ok("backup~") == 0, "backup suffix rejected");
    check(cron_file_name_ok("foo.bak") == 0, "name with dot rejected");
    check(cron_file_name_ok("a b") == 0, "space rejected");
    check(cron_file_name_ok("") == 0, "empty name rejected");

    /* each named crontab keeps its own source label and CRON_TZ */
    struct cron_table a, b, c;
    const char *ta = "CRON_TZ=UTC+2\n30 1 * * * echo a\n@reboot echo boot\n";
    const char *tb = "CRON_TZ=UTC-5\n0 20 28 2 sat echo b\n";
    check(cron_parse_src(ta, (unsigned long)strlen(ta), &a, "cron.d/alpha") == 0,
          "named crontab a parses");
    check(cron_parse_src(tb, (unsigned long)strlen(tb), &b, "cron.d/beta") == 0,
          "named crontab b parses");
    check(a.count == 2 && strcmp(a.jobs[0].source, "cron.d/alpha") == 0 &&
          strcmp(a.jobs[1].source, "cron.d/alpha") == 0,
          "all jobs carry their file name");
    check(strcmp(b.jobs[0].source, "cron.d/beta") == 0,
          "second file carries its own name");
    check(a.jobs[0].tz_offset == 120 && a.jobs[1].tz_offset == 120,
          "CRON_TZ is stored per job in file a");
    check(b.jobs[0].tz_offset == -300,
          "CRON_TZ is independent in file b");
    check(cron_tz_offset(&a) == 120 && cron_tz_offset(&b) == -300,
          "per-file CRON_TZ offsets differ");

    /* parse() wrapper keeps an empty source and offset 0 */
    const char *tc = "0 0 * * * echo c\n";
    check(cron_parse_src(tc, (unsigned long)strlen(tc), &c, "") == 0 &&
          c.jobs[0].source[0] == '\0' && c.jobs[0].tz_offset == 0,
          "main crontab has no source label and no shift");
    check(parse(tc, &c) == 0 && c.jobs[0].source[0] == '\0',
          "cron_parse wrapper labels jobs with empty source");

    /* the same RTC instant falls on different local times per file */
    int y, mo, d, hh, mm;
    cron_shift_minutes(2026, 12, 31, 23, 30, a.jobs[0].tz_offset,
                       &y, &mo, &d, &hh, &mm);
    check(cron_job_match(&a.jobs[0], mm, hh, d, mo,
                         cron_weekday(d, mo, y)) == 1,
          "file a job matches with its own +2 offset");
    cron_shift_minutes(2026, 3, 1, 1, 0, b.jobs[0].tz_offset,
                       &y, &mo, &d, &hh, &mm);
    check(cron_job_match(&b.jobs[0], mm, hh, d, mo,
                         cron_weekday(d, mo, y)) == 1,
          "file b job matches with its own -5 offset");
    check(cron_job_reboot(&a.jobs[1]) == 1, "@reboot flagged in named file");

    /* bad CRON_TZ is still a parse error with the line number */
    const char *bad = "CRON_TZ=Moon/Base\n0 0 * * * echo x\n";
    check(cron_parse_src(bad, (unsigned long)strlen(bad), &c, "cron.d/bad")
          != 0 && strstr(c.err, "CRON_TZ") != NULL && c.err_line == 1,
          "invalid CRON_TZ in named file reports line 1");
}

static void test_named_zones_and_boot_marker(void)
{
    int off = -999;
    /* Europe/Paris: CET in winter, CEST in summer (EU rule) */
    check(cron_tz_offset_at("Europe/Paris", 2026, 1, 15, 12, 0, &off) == 0 &&
          off == 60, "Paris winter is UTC+1");
    check(cron_tz_offset_at("Europe/Paris", 2026, 7, 15, 12, 0, &off) == 0 &&
          off == 120, "Paris summer is UTC+2");
    check(cron_tz_offset_at("Europe/Paris", 2026, 3, 29, 0, 59, &off) == 0 &&
          off == 60, "Paris still winter at 00:59 UTC on DST start day");
    check(cron_tz_offset_at("Europe/Paris", 2026, 3, 29, 1, 0, &off) == 0 &&
          off == 120, "Paris summer starts at 01:00 UTC last Sunday of March");
    check(cron_tz_offset_at("Europe/Paris", 2026, 10, 25, 0, 59, &off) == 0 &&
          off == 120, "Paris still summer at 00:59 UTC on DST end day");
    check(cron_tz_offset_at("Europe/Paris", 2026, 10, 25, 1, 0, &off) == 0 &&
          off == 60, "Paris winter resumes at 01:00 UTC last Sunday of October");
    check(cron_tz_offset_at("Europe/London", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 60, "London summer is UTC+1");
    check(cron_tz_offset_at("Europe/London", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 0, "London winter is UTC+0");
    check(cron_tz_offset_at("Europe/Helsinki", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 180, "Helsinki summer is UTC+3");
    check(cron_tz_offset_at("Europe/Helsinki", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 120, "Helsinki winter is UTC+2");
    check(cron_tz_offset_at("Europe/Moscow", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 180, "Moscow has no summer time");
    check(cron_tz_offset_at("UTC", 2026, 7, 1, 0, 0, &off) == 0 && off == 0,
          "UTC named zone has offset 0");
    check(cron_tz_offset_at("Europe/Paris", 2026, 1, 1, 0, 0, &off) == 0 &&
          cron_tz_is_dst("Europe/Paris") == 1 &&
          cron_tz_is_dst("Europe/Moscow") == 0,
          "DST flag set only for DST zones");
    check(cron_tz_offset_at("Mars/Olympus", 2026, 1, 1, 0, 0, &off) != 0,
          "unknown zone has no offset");

    /* table with a named zone: base offset stored, crond applies DST */
    struct cron_table t;
    check(parse("CRON_TZ=Europe/Paris\n30 12 15 7 * echo summer\n", &t) == 0,
          "CRON_TZ=Europe/Paris parses");
    check(t.count == 1 && t.jobs[0].tz_offset == 60 &&
          cron_tz_offset(&t) == 60,
          "job keeps the standard offset of the named zone");
    check(cron_tz_offset_at_table(&t, 2026, 7, 15, 10, 30) == 120 &&
          cron_tz_offset_at_table(&t, 2026, 1, 15, 10, 30) == 60,
          "table offset follows summer/winter time");
    /* RTC 15 July 10:30 UTC = 12:30 Paris in summer */
    int o = cron_tz_offset_at_table(&t, 2026, 7, 15, 10, 30);
    int y, mo, d, hh, mm;
    cron_shift_minutes(2026, 7, 15, 10, 30, o, &y, &mo, &d, &hh, &mm);
    check(y == 2026 && mo == 7 && d == 15 && hh == 12 && mm == 30 &&
          cron_job_match(&t.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "summer job matches with UTC+2");
    /* RTC 15 January 10:30 UTC = 11:30 Paris in winter */
    o = cron_tz_offset_at_table(&t, 2026, 1, 15, 10, 30);
    cron_shift_minutes(2026, 1, 15, 10, 30, o, &y, &mo, &d, &hh, &mm);
    check(hh == 11 && mm == 30 &&
          cron_job_match(&t.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 0,
          "winter local time differs from the summer job");

    /* two named crontabs with different named zones */
    struct cron_table a, b;
    const char *ta = "CRON_TZ=Europe/Paris\n0 12 * * * echo a\n";
    const char *tb = "CRON_TZ=Europe/London\n0 12 * * * echo b\n";
    check(cron_parse_src(ta, (unsigned long)strlen(ta), &a, "cron.d/paris") == 0 &&
          cron_parse_src(tb, (unsigned long)strlen(tb), &b, "cron.d/london") == 0,
          "named crontabs with named zones parse");
    check(cron_tz_offset_at_table(&a, 2026, 7, 1, 0, 0) == 120 &&
          cron_tz_offset_at_table(&b, 2026, 7, 1, 0, 0) == 60,
          "each named file applies its own zone and DST");
    check(strcmp(cron_table_tz_name(&a), "Europe/Paris") == 0 &&
          strcmp(cron_table_tz_name(&b), "Europe/London") == 0,
          "zone names are readable from the table");
    check(parse("Other=1\n0 0 * * * echo c\n", &b) == 0 &&
          strcmp(cron_table_tz_name(&b), "") == 0,
          "table without CRON_TZ has an empty zone name");

    /* @reboot boot marker: one label per line, main file = crontab */
    char mark[128];
    mark[0] = '\0';
    check(!cron_boot_mark_has(mark, "") && !cron_boot_mark_has(mark, "cron.d/a"),
          "empty marker has no source");
    cron_boot_mark_add(mark, (int)sizeof mark, "");
    check(strcmp(mark, "crontab\n") == 0 && cron_boot_mark_has(mark, "") &&
          cron_boot_mark_has(mark, "crontab"),
          "main crontab stored as crontab label");
    cron_boot_mark_add(mark, (int)sizeof mark, "cron.d/backup");
    check(strcmp(mark, "crontab\ncron.d/backup\n") == 0 &&
          cron_boot_mark_has(mark, "cron.d/backup") &&
          !cron_boot_mark_has(mark, "cron.d/other"),
          "named source appended and found");
    cron_boot_mark_add(mark, (int)sizeof mark, "cron.d/backup");
    check(strcmp(mark, "crontab\ncron.d/backup\n") == 0,
          "duplicate boot marker is not written twice");
    check(cron_boot_mark_has("cron.d/x\r\n", "cron.d/x") == 1 &&
          cron_boot_mark_has("cron.d/xy\n", "cron.d/x") == 0,
          "boot marker matching is line-exact and tolerates CRLF");
    char small[12];
    small[0] = '\0';
    cron_boot_mark_add(small, (int)sizeof small, "cron.d/longname");
    check(small[0] == '\0' && !cron_boot_mark_has(small, "cron.d/longname"),
          "boot marker truncation writes nothing rather than a partial label");
}

static void test_america_asia_zones(void)
{
    int off = -999;
    /* US rule: 2nd Sunday March 02:00 std -> 1st Sunday November 02:00 DST */
    check(cron_tz_offset_at("America/New_York", 2026, 1, 15, 12, 0, &off) == 0 &&
          off == -300, "New York winter is UTC-5");
    check(cron_tz_offset_at("America/New_York", 2026, 7, 15, 12, 0, &off) == 0 &&
          off == -240, "New York summer is UTC-4");
    check(cron_tz_offset_at("America/New_York", 2026, 3, 8, 6, 59, &off) == 0 &&
          off == -300, "New York still winter at 06:59 UTC on US DST start day");
    check(cron_tz_offset_at("America/New_York", 2026, 3, 8, 7, 0, &off) == 0 &&
          off == -240, "New York summer starts at 07:00 UTC 2nd Sunday of March");
    check(cron_tz_offset_at("America/New_York", 2026, 11, 1, 5, 59, &off) == 0 &&
          off == -240, "New York still summer at 05:59 UTC on US DST end day");
    check(cron_tz_offset_at("America/New_York", 2026, 11, 1, 6, 0, &off) == 0 &&
          off == -300, "New York winter resumes at 06:00 UTC 1st Sunday of November");
    check(cron_tz_offset_at("America/Chicago", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -300 &&
          cron_tz_offset_at("America/Chicago", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -360, "Chicago US DST -6/-5");
    check(cron_tz_offset_at("America/Denver", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -360 &&
          cron_tz_offset_at("America/Denver", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -420, "Denver US DST -7/-6");
    check(cron_tz_offset_at("America/Los_Angeles", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -420 &&
          cron_tz_offset_at("America/Los_Angeles", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -480, "Los Angeles US DST -8/-7");
    check(cron_tz_offset_at("America/Anchorage", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -480 &&
          cron_tz_offset_at("America/Anchorage", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -540, "Anchorage US DST -9/-8");
    check(cron_tz_offset_at("America/Toronto", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -240 &&
          cron_tz_offset_at("America/Vancouver", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -420, "Toronto and Vancouver follow US DST");
    check(cron_tz_offset_at("America/Phoenix", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -420 &&
          cron_tz_offset_at("America/Phoenix", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -420, "Phoenix has no DST");
    check(cron_tz_offset_at("America/Mexico_City", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -360 &&
          cron_tz_offset_at("America/Sao_Paulo", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -180, "Mexico City and Sao Paulo are fixed");
    check(cron_tz_offset_at("America/Bogota", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -300 &&
          cron_tz_offset_at("America/Argentina/Buenos_Aires", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == -180, "Bogota and Buenos Aires fixed offsets");
    check(cron_tz_offset_at("America/Lima", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == -300, "Lima fixed -5");

    /* Asia fixed offsets, including half/quarter-hour zones */
    check(cron_tz_offset_at("Asia/Tokyo", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 540 &&
          cron_tz_offset_at("Asia/Seoul", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 540, "Tokyo and Seoul are UTC+9");
    check(cron_tz_offset_at("Asia/Shanghai", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 480 &&
          cron_tz_offset_at("Asia/Hong_Kong", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 480 &&
          cron_tz_offset_at("Asia/Singapore", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 480 &&
          cron_tz_offset_at("Asia/Manila", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 480, "China, Hong Kong, Singapore, Manila are UTC+8");
    check(cron_tz_offset_at("Asia/Jakarta", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 420 &&
          cron_tz_offset_at("Asia/Bangkok", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 420, "Jakarta and Bangkok are UTC+7");
    check(cron_tz_offset_at("Asia/Kolkata", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 330, "Kolkata is UTC+5:30");
    check(cron_tz_offset_at("Asia/Kathmandu", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 345, "Kathmandu is UTC+5:45");
    check(cron_tz_offset_at("Asia/Karachi", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 300 &&
          cron_tz_offset_at("Asia/Dhaka", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 360, "Karachi UTC+5 and Dhaka UTC+6");
    check(cron_tz_offset_at("Asia/Dubai", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 240 &&
          cron_tz_offset_at("Asia/Riyadh", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 180 &&
          cron_tz_offset_at("Asia/Tehran", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 210, "Dubai, Riyadh, Tehran fixed offsets");
    check(cron_tz_offset_at("Asia/Atlantis", 2026, 1, 1, 0, 0, &off) != 0,
          "unknown Asian zone rejected");
    check(cron_tz_is_dst("America/New_York") == 1 &&
          cron_tz_is_dst("Asia/Tokyo") == 0 &&
          cron_tz_is_dst("America/Phoenix") == 0,
          "DST flag set for US rule zones only");

    /* table with America/New_York: base -300, DST summer -240 */
    struct cron_table t;
    check(parse("CRON_TZ=America/New_York\n30 12 15 7 * echo summer\n", &t) == 0,
          "CRON_TZ=America/New_York parses");
    check(t.count == 1 && t.jobs[0].tz_offset == -300 &&
          cron_tz_offset(&t) == -300,
          "US job keeps standard offset -300");
    check(cron_tz_offset_at_table(&t, 2026, 7, 15, 16, 30) == -240 &&
          cron_tz_offset_at_table(&t, 2026, 1, 15, 16, 30) == -300,
          "US table offset follows summer/winter time");
    int o = cron_tz_offset_at_table(&t, 2026, 7, 15, 16, 30);
    int y, mo, d, hh, mm;
    cron_shift_minutes(2026, 7, 15, 16, 30, o, &y, &mo, &d, &hh, &mm);
    check(y == 2026 && mo == 7 && d == 15 && hh == 12 && mm == 30 &&
          cron_job_match(&t.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "US summer job matches with UTC-4");
    const char *ts = "CRON_TZ=Asia/Tokyo\n0 9 * * * echo hi\n";
    struct cron_table tk;
    check(cron_parse_src(ts, (unsigned long)strlen(ts), &tk, "cron.d/tokyo") == 0 &&
          tk.jobs[0].tz_offset == 540 &&
          cron_tz_offset_at_table(&tk, 2026, 7, 15, 0, 0) == 540,
          "fixed Asia zone works per named crontab");
}

static void test_oz_cl_il_zones(void)
{
    int off = 9999;
    /* Australia: first Sunday April 03:00 DST -> 02:00 std (16:00 UTC prev day
     * for AEST), first Sunday October 02:00 std -> 03:00 DST. */
    check(cron_tz_offset_at("Australia/Sydney", 2026, 1, 15, 0, 0, &off) == 0 &&
          off == 660, "Sydney January is UTC+11 (AEDT)");
    check(cron_tz_offset_at("Australia/Sydney", 2026, 7, 15, 0, 0, &off) == 0 &&
          off == 600, "Sydney July is UTC+10 (AEST)");
    check(cron_tz_offset_at("Australia/Sydney", 2026, 4, 4, 15, 59, &off) == 0 &&
          off == 660, "Sydney still summer at 15:59 UTC before first Sunday April");
    check(cron_tz_offset_at("Australia/Sydney", 2026, 4, 4, 16, 0, &off) == 0 &&
          off == 600, "Sydney winter starts at 16:00 UTC Saturday (02:00 AEST Sunday)");
    check(cron_tz_offset_at("Australia/Sydney", 2026, 10, 3, 15, 59, &off) == 0 &&
          off == 600, "Sydney still winter at 15:59 UTC before first Sunday October");
    check(cron_tz_offset_at("Australia/Sydney", 2026, 10, 3, 16, 0, &off) == 0 &&
          off == 660, "Sydney summer starts at 16:00 UTC Saturday (02:00 AEDT Sunday)");
    check(cron_tz_offset_at("Australia/Melbourne", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 600 &&
          cron_tz_offset_at("Australia/Melbourne", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 660, "Melbourne shares eastern Australia DST");
    check(cron_tz_offset_at("Australia/Hobart", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 600 &&
          cron_tz_offset_at("Australia/Canberra", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 660, "Hobart and Canberra follow the same rule");
    check(cron_tz_offset_at("Australia/Adelaide", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 570, "Adelaide winter is UTC+9:30");
    check(cron_tz_offset_at("Australia/Adelaide", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 630, "Adelaide summer is UTC+10:30");
    check(cron_tz_offset_at("Australia/Adelaide", 2026, 4, 4, 16, 29, &off) == 0 &&
          off == 630 &&
          cron_tz_offset_at("Australia/Adelaide", 2026, 4, 4, 16, 30, &off) == 0 &&
          off == 570, "Adelaide transition at 16:30 UTC (03:00 ACDT Sunday)");
    check(cron_tz_offset_at("Australia/Adelaide", 2026, 10, 3, 16, 29, &off) == 0 &&
          off == 570 &&
          cron_tz_offset_at("Australia/Adelaide", 2026, 10, 3, 16, 30, &off) == 0 &&
          off == 630, "Adelaide summer starts at 16:30 UTC (02:00 ACST Sunday)");
    check(cron_tz_offset_at("Australia/Brisbane", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 600 &&
          cron_tz_offset_at("Australia/Brisbane", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 600, "Brisbane stays UTC+10 all year (no DST)");
    check(cron_tz_offset_at("Australia/Perth", 2026, 1, 1, 0, 0, &off) == 0 &&
          off == 480 &&
          cron_tz_offset_at("Australia/Perth", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 480, "Perth stays UTC+8 all year (no DST)");
    check(cron_tz_is_dst("Australia/Sydney") == 1 &&
          cron_tz_is_dst("Australia/Adelaide") == 1 &&
          cron_tz_is_dst("Australia/Brisbane") == 0 &&
          cron_tz_is_dst("Australia/Perth") == 0,
          "Australian DST flag matches the rule");

    /* Chile: first Sunday April 00:00 DST (03:00 UTC) -> 00:00 winter (04:00 UTC
     * on first Sunday September). */
    check(cron_tz_offset_at("America/Santiago", 2026, 1, 15, 12, 0, &off) == 0 &&
          off == -180, "Santiago January is UTC-3 (CLST)");
    check(cron_tz_offset_at("America/Santiago", 2026, 7, 15, 12, 0, &off) == 0 &&
          off == -240, "Santiago July is UTC-4 (CLT)");
    check(cron_tz_offset_at("America/Santiago", 2026, 4, 5, 2, 59, &off) == 0 &&
          off == -180, "Santiago still summer at 02:59 UTC on 5 April 2026");
    check(cron_tz_offset_at("America/Santiago", 2026, 4, 5, 3, 0, &off) == 0 &&
          off == -240, "Santiago winter starts at 03:00 UTC 5 April 2026 (00:00 local)");
    check(cron_tz_offset_at("America/Santiago", 2026, 9, 6, 3, 59, &off) == 0 &&
          off == -240, "Santiago still winter at 03:59 UTC on 6 September 2026");
    check(cron_tz_offset_at("America/Santiago", 2026, 9, 6, 4, 0, &off) == 0 &&
          off == -180, "Santiago summer starts at 04:00 UTC 6 September 2026");

    /* Israel: Friday before last Sunday March 02:00 IST (00:00 UTC) to last
     * Sunday October 02:00 IDT (23:00 UTC Saturday). */
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 1, 15, 12, 0, &off) == 0 &&
          off == 120, "Jerusalem winter is UTC+2 (IST)");
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 7, 15, 12, 0, &off) == 0 &&
          off == 180, "Jerusalem summer is UTC+3 (IDT)");
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 3, 26, 23, 59, &off) == 0 &&
          off == 120, "Jerusalem still winter at 23:59 UTC 26 March 2026");
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 3, 27, 0, 0, &off) == 0 &&
          off == 180, "Jerusalem summer starts at 00:00 UTC Friday 27 March 2026");
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 10, 24, 22, 59, &off) == 0 &&
          off == 180, "Jerusalem still summer at 22:59 UTC 24 October 2026");
    check(cron_tz_offset_at("Asia/Jerusalem", 2026, 10, 24, 23, 0, &off) == 0 &&
          off == 120, "Jerusalem winter starts at 23:00 UTC Saturday 24 October 2026");
    check(cron_tz_offset_at("Asia/Tel_Aviv", 2026, 7, 1, 0, 0, &off) == 0 &&
          off == 180 &&
          cron_tz_is_dst("America/Santiago") == 1 &&
          cron_tz_is_dst("Asia/Jerusalem") == 1,
          "Tel Aviv alias and southern DST flags");

    /* named crontabs with the new zones (standard offset + dynamic DST) */
    struct cron_table ts, tc, ti;
    const char *ms = "CRON_TZ=Australia/Sydney\n30 12 15 1 * echo oz\n";
    const char *mc = "CRON_TZ=America/Santiago\n30 12 15 1 * echo cl\n";
    const char *mi = "CRON_TZ=Asia/Jerusalem\n30 12 15 7 * echo il\n";
    check(cron_parse_src(ms, (unsigned long)strlen(ms), &ts, "cron.d/syd") == 0 &&
          ts.jobs[0].tz_offset == 600 &&
          cron_tz_offset_at_table(&ts, 2026, 1, 15, 1, 30) == 660,
          "Sydney table keeps +600 standard and +660 in January");
    check(cron_parse_src(mc, (unsigned long)strlen(mc), &tc, "cron.d/cl") == 0 &&
          tc.jobs[0].tz_offset == -240 &&
          cron_tz_offset_at_table(&tc, 2026, 1, 15, 15, 30) == -180,
          "Santiago table keeps -240 standard and -180 in January");
    int o = cron_tz_offset_at_table(&tc, 2026, 1, 15, 15, 30);
    int y, mo, d, hh, mm;
    cron_shift_minutes(2026, 1, 15, 15, 30, o, &y, &mo, &d, &hh, &mm);
    check(hh == 12 && mm == 30 &&
          cron_job_match(&tc.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "Chile summer job matches with UTC-3");
    check(cron_parse_src(mi, (unsigned long)strlen(mi), &ti, "cron.d/il") == 0 &&
          ti.jobs[0].tz_offset == 120 &&
          cron_tz_offset_at_table(&ti, 2026, 7, 15, 9, 30) == 180,
          "Jerusalem table keeps +120 standard and +180 in July");
}

static void test_africa_lordhowe_zones(void)
{
    int off = 9999;
    /* Egypt: last Friday April 00:00 standard -> end of last Thursday
     * October 24:00 daylight. */
    check(cron_tz_offset_at("Africa/Cairo", 2026, 1, 15, 12, 0, &off) == 0 &&
          off == 120, "Cairo winter is UTC+2 (EET)");
    check(cron_tz_offset_at("Africa/Cairo", 2026, 7, 15, 12, 0, &off) == 0 &&
          off == 180, "Cairo summer is UTC+3 (EEST)");
    check(cron_tz_offset_at("Africa/Cairo", 2026, 4, 23, 21, 59, &off) == 0 &&
          off == 120, "Cairo still winter at 21:59 UTC before last Friday April");
    check(cron_tz_offset_at("Africa/Cairo", 2026, 4, 23, 22, 0, &off) == 0 &&
          off == 180, "Cairo summer starts 24 April 2026 00:00 local (22:00 UTC 23rd)");
    check(cron_tz_offset_at("Africa/Cairo", 2026, 10, 29, 20, 59, &off) == 0 &&
          off == 180, "Cairo still summer at 20:59 UTC on last Thursday October");
    check(cron_tz_offset_at("Africa/Cairo", 2026, 10, 29, 21, 0, &off) == 0 &&
          off == 120, "Cairo winter starts end of Thursday 29 October 2026 (21:00 UTC)");
    check(cron_tz_offset_at("Africa/Cairo", 2027, 4, 29, 21, 59, &off) == 0 &&
          off == 120 &&
          cron_tz_offset_at("Africa/Cairo", 2027, 4, 29, 22, 0, &off) == 0 &&
          off == 180, "Cairo 2027 summer starts Friday 30 April 00:00 local (22:00 UTC 29th)");
    check(cron_tz_offset_at("Africa/Cairo", 2027, 10, 28, 21, 0, &off) == 0 &&
          off == 120, "Cairo 2027 winter ends last Thursday 28 October");

    /* fixed African zones */
    check(cron_tz_offset_at("Africa/Johannesburg", 2026, 1, 15, 0, 0, &off) == 0 &&
          off == 120 &&
          cron_tz_offset_at("Africa/Johannesburg", 2026, 7, 15, 0, 0, &off) == 0 &&
          off == 120, "Johannesburg stays UTC+2 (SAST) all year");
    check(cron_tz_offset_at("Africa/Lagos", 2026, 1, 15, 0, 0, &off) == 0 &&
          off == 60 &&
          cron_tz_offset_at("Africa/Lagos", 2026, 7, 15, 0, 0, &off) == 0 &&
          off == 60, "Lagos stays UTC+1 (WAT) all year");
    check(cron_tz_offset_at("Africa/Nairobi", 2026, 1, 15, 0, 0, &off) == 0 &&
          off == 180 &&
          cron_tz_offset_at("Africa/Nairobi", 2026, 7, 15, 0, 0, &off) == 0 &&
          off == 180, "Nairobi stays UTC+3 (EAT) all year");
    check(cron_tz_is_dst("Africa/Cairo") == 1 &&
          cron_tz_is_dst("Africa/Casablanca") == 1 &&
          cron_tz_is_dst("Africa/Johannesburg") == 0 &&
          cron_tz_is_dst("Africa/Lagos") == 0 &&
          cron_tz_is_dst("Africa/Nairobi") == 0,
          "African DST flags match the rules");

    /* Morocco: UTC+0 during Ramadan, UTC+1 otherwise until 20 September 2026,
     * then UTC+0 permanently (tzdb 2026f). */
    check(cron_tz_offset_at("Africa/Casablanca", 2025, 2, 23, 1, 59, &off) == 0 &&
          off == 60, "Casablanca still UTC+1 at 01:59 UTC 23 February 2025");
    check(cron_tz_offset_at("Africa/Casablanca", 2025, 2, 23, 3, 0, &off) == 0 &&
          off == 0, "Casablanca at UTC+0 during Ramadan 2025");
    check(cron_tz_offset_at("Africa/Casablanca", 2025, 4, 6, 1, 59, &off) == 0 &&
          off == 0 &&
          cron_tz_offset_at("Africa/Casablanca", 2025, 4, 6, 2, 0, &off) == 0 &&
          off == 60, "Casablanca returns to UTC+1 at 02:00 UTC 6 April 2025");
    check(cron_tz_offset_at("Africa/Casablanca", 2026, 2, 15, 1, 59, &off) == 0 &&
          off == 60 &&
          cron_tz_offset_at("Africa/Casablanca", 2026, 2, 15, 2, 0, &off) == 0 &&
          off == 0, "Casablanca Ramadan 2026 starts 15 February 02:00 UTC");
    check(cron_tz_offset_at("Africa/Casablanca", 2026, 3, 22, 1, 59, &off) == 0 &&
          off == 0 &&
          cron_tz_offset_at("Africa/Casablanca", 2026, 3, 22, 2, 0, &off) == 0 &&
          off == 60, "Casablanca returns to UTC+1 at 02:00 UTC 22 March 2026");
    check(cron_tz_offset_at("Africa/Casablanca", 2026, 9, 20, 0, 59, &off) == 0 &&
          off == 60, "Casablanca still UTC+1 at 00:59 UTC 20 September 2026");
    check(cron_tz_offset_at("Africa/Casablanca", 2026, 9, 20, 1, 0, &off) == 0 &&
          off == 0, "Casablanca switches to permanent UTC+0 at 01:00 UTC 20 September 2026");
    check(cron_tz_offset_at("Africa/Casablanca", 2026, 12, 31, 23, 0, &off) == 0 &&
          off == 0 &&
          cron_tz_offset_at("Africa/Casablanca", 2027, 2, 10, 12, 0, &off) == 0 &&
          off == 0, "Casablanca stays UTC+0 in 2027 including Ramadan");

    /* Lord Howe: UTC+10:30 standard, +11:00 during DST (30-minute shift). */
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 1, 15, 0, 0, &off) == 0 &&
          off == 660, "Lord Howe January is UTC+11 (DST)");
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 7, 15, 0, 0, &off) == 0 &&
          off == 630, "Lord Howe July is UTC+10:30 (standard)");
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 4, 4, 14, 59, &off) == 0 &&
          off == 660, "Lord Howe still summer at 14:59 UTC Saturday before first Sunday April");
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 4, 4, 15, 0, &off) == 0 &&
          off == 630, "Lord Howe DST ends 02:00 local daylight (15:00 UTC Saturday)");
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 10, 3, 15, 29, &off) == 0 &&
          off == 630, "Lord Howe still standard at 15:29 UTC Saturday before first Sunday October");
    check(cron_tz_offset_at("Australia/Lord_Howe", 2026, 10, 3, 15, 30, &off) == 0 &&
          off == 660, "Lord Howe DST starts 02:00 standard (15:30 UTC Saturday)");
    check(cron_tz_is_dst("Australia/Lord_Howe") == 1,
          "Lord Howe reports a DST rule");

    /* named crontabs with the new zones */
    struct cron_table tg, tc, tl;
    memset(&tg, 0, sizeof tg);
    memset(&tc, 0, sizeof tc);
    memset(&tl, 0, sizeof tl);
    const char *mg = "CRON_TZ=Africa/Cairo\n30 12 15 7 * echo eg\n";
    const char *mc = "CRON_TZ=Africa/Casablanca\n30 12 15 10 * echo ma\n";
    const char *ml = "CRON_TZ=Australia/Lord_Howe\n30 12 15 1 * echo lh\n";
    int ig = cron_parse_src(mg, (unsigned long)strlen(mg), &tg, "cron.d/eg");
    check(ig == 0 && tg.jobs[0].tz_offset == 120 &&
          cron_tz_offset_at_table(&tg, 2026, 7, 15, 9, 30) == 180,
          "Cairo table keeps +120 standard and +180 in July");
    int im = cron_parse_src(mc, (unsigned long)strlen(mc), &tc, "cron.d/ma");
    int il = cron_parse_src(ml, (unsigned long)strlen(ml), &tl, "cron.d/lh");
    int y, mo, d, hh, mm;
    int o = cron_tz_offset_at_table(&tc, 2026, 10, 15, 12, 30);
    cron_shift_minutes(2026, 10, 15, 12, 30, o, &y, &mo, &d, &hh, &mm);
    check(im == 0 && tc.jobs[0].tz_offset == 0 && o == 0 &&
          cron_job_match(&tc.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "Casablanca after September 2026 matches with UTC+0");
    check(cron_tz_offset_at_table(&tc, 2026, 1, 15, 12, 30) == 60,
          "Casablanca table in January 2026 still returns UTC+1");
    int ol = cron_tz_offset_at_table(&tl, 2026, 1, 15, 1, 30);
    cron_shift_minutes(2026, 1, 15, 1, 30, ol, &y, &mo, &d, &hh, &mm);
    check(il == 0 && tl.jobs[0].tz_offset == 630 && ol == 660 &&
          hh == 12 && mm == 30 &&
          cron_job_match(&tl.jobs[0], mm, hh, d, mo, cron_weekday(d, mo, y)) == 1,
          "Lord Howe table keeps +630 standard and matches January with +660");
}

static void test_at_times(void)
{
    struct at_tm now = { 2026, 12, 31, 14, 0, 0 };
    struct at_tm out;
    check(at_parse_time("14:30", &now, &out) == 0 &&
          out.year == 2026 && out.month == 12 && out.day == 31 &&
          out.hour == 14 && out.minute == 30 && out.second == 0,
          "at 14:30 today");
    check(at_parse_time("09:15", &now, &out) == 0 &&
          out.year == 2027 && out.month == 1 && out.day == 1 &&
          out.hour == 9 && out.minute == 15,
          "at 09:15 rolls to tomorrow");
    check(at_parse_time("now + 5 minutes", &now, &out) == 0 &&
          out.hour == 14 && out.minute == 5, "at now + 5 minutes");
    check(at_parse_time("midnight", &now, &out) == 0 &&
          out.day == 1 && out.hour == 0 && out.minute == 0,
          "at midnight rolls to next day");
    check(at_parse_time("25:00", &now, &out) == -1, "at rejects hour 25");
    check(at_parse_time("12:99", &now, &out) == -1, "at rejects minute 99");
    check(at_parse_time("garbage", &now, &out) == -1, "at rejects garbage");
}

int main(void)
{
    test_parse_sample();
    test_field_matching();
    test_dom_dow_semantics();
    test_macros_and_reboot();
    test_parse_errors();
    test_weekday();
    test_names_and_percent();
    test_env_variables();
    test_cron_tz();
    test_named_crontabs();
    test_named_zones_and_boot_marker();
    test_america_asia_zones();
    test_oz_cl_il_zones();
    test_africa_lordhowe_zones();
    test_at_times();
    printf("cron_host_test: %d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
