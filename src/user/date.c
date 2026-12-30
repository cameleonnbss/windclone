/* WindClone — /bin/date: cmd's clock question, answered by the CMOS chip.
 *
 * The taskbar tray has shown the time since the RTC driver landed, but the
 * tray shows; a program asks. cmd answers `date /t` from the hardware clock,
 * and this is that answer: the kernel's own decoded read, delivered through
 * the fifteenth syscall into a struct this program formats. No software clock
 * is kept here and nothing is invented: if no chip answered at boot, the
 * syscall says -WC_ENOENT and this program says there is no clock rather than
 * printing a plausible 01/01/1970 — a calendar prop is not a clock.
 *
 * Why the interactive form behaves like cmd's and then stops: `date` with no
 * arguments prints the current date, prompts for a new one, and an empty
 * Enter changes nothing and exits 0 — that whole loop is real cmd. Typing a
 * date is where the parity stops honest: setting the clock means writing
 * CMOS registers, and ring 3 has no port privileges (by design — the border
 * is the point), so a written date is refused with a stated reason and exit 1
 * rather than accepted and silently dropped. cmd would set it; this says no
 * out loud. Which is worse than Windows, and says so in the message.
 *
 * The century: the chip stores two digits and rtc.h refuses to guess the rest
 * of it. This program's declared rule is the one POSIX declared decades ago —
 * 00..69 is 20xx, 70..99 is 19xx — and the test pins that rule by arithmetic:
 * the weekday printed for the full four-digit year must be the weekday that
 * date actually had, so a wrong century is a wrong weekday and cannot hide.
 *
 * The format is cmd's own en-US answer, "The current date is: Thu 10/29/2026",
 * printed raw because CI greps these lines and Windows users read them.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "locale_user.h"

#define DT_LINE_MAX   64
#define DT_IN_MAX     32

#define DT_EXIT_OK        0
#define DT_EXIT_REFUSED   1   /* a date to set, or no clock behind the question */

static char line[DT_LINE_MAX];

static void emit_line(void)
{
    unsigned n = wc_strlen(line);

    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

/* One whole line from a compile-time literal, one syscall, no 56-byte
 * appender cap in the way: the refusal below is 57 bytes and a message that
 * exists to be read cannot arrive missing its parenthesis. `line` is 64, so
 * a literal through this path must stay under 63 chars — a fact of this
 * file's own making, checked by the writer, not something argv can grow. */
static void emit_str(const char *s)
{
    unsigned n = 0;

    while (s[n] && n < DT_LINE_MAX - 2) {
        line[n] = s[n];
        n++;
    }
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static char lc(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int ci_eq(const char *tok, const char *lit)
{
    for (;;) {
        if (lc(*tok) != *lit)
            return 0;
        if (*lit == '\0')
            return 1;
        tok++;
        lit++;
    }
}

static void app_pad2(char *out, unsigned *n, int v)
{
    out[(*n)++] = (char)('0' + v / 10);
    out[(*n)++] = (char)('0' + v % 10);
}

/* Sakamoto's day-of-week: returns 0 for Sunday .. 6 for Saturday. Integer
 * arithmetic only, which is the whole reason it is here and not something
 * with a strftime behind it. */
static int weekday(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };

    if (m < 3)
        y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

/* Localized date when LANG/LC_ALL selects en_US or fr_FR and the catalog is
 * installed under /usr/share/locale; returns 0 for the legacy C locale or a
 * missing catalog so the cmd-compatible output below is untouched by default. */
static int print_date_localized(const struct wc_rtc *r)
{
    char canon[LOC_NAME_MAX];
    loc_env_effective(canon, (int)sizeof canon);
    if (loc_streq(canon, "C"))
        return 0;
    static struct loc_catalog cat;
    static int loaded, ok;
    if (!loaded) {
        loaded = 1;
        ok = loc_catalog_load_file(canon, &cat) == 0;
    }
    if (!ok)
        return 0;
    int year = r->year2 <= 69 ? 2000 + r->year2 : 1900 + r->year2;
    char out[160];
    if (loc_format_date(&cat, year, r->month, r->day, out,
                        (int)sizeof out) != 0)
        return 0;
    ut_write_all(STDOUT_FILENO, out, (int)wc_strlen(out));
    ut_write_all(STDOUT_FILENO, "\n", 1);
    return 1;
}

static void print_date(const struct wc_rtc *r)
{
    static const char *days[7] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    int year = r->year2 <= 69 ? 2000 + r->year2 : 1900 + r->year2;
    unsigned n = 0;

    n = wc_app_str(line, n, "The current date is: ");
    n = wc_app_str(line, n, days[weekday(year, r->month, r->day)]);
    line[n++] = ' ';
    app_pad2(line, &n, r->month);
    line[n++] = '/';
    app_pad2(line, &n, r->day);
    line[n++] = '/';
    n = wc_app_dec(line, n, (unsigned long)year);
    line[n] = '\0';
    emit_line();
}


/* POSIX date +FORMAT over the RTC fields. */
static int wd_of(int y, int m, int d)
{
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[(m >= 1 && m <= 12) ? m - 1 : 0] + d) % 7;
    return w < 0 ? w + 7 : w;   /* 0 = Sunday */
}

static void df_append(char *out, int *n, const char *s)
{
    while (*s && *n < 140) out[(*n)++] = *s++;
}

static void df_num(char *out, int *n, int v, int width)
{
    char b[12];
    int k = 0;
    if (v < 0) v = 0;
    do { b[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 11);
    while (k < width && k < 11) b[k++] = '0';
    while (k > 0 && *n < 140) out[(*n)++] = b[--k];
}

/* Seconds since 1970-01-01 00:00:00 for the RTC fields, interpreted as UTC.
 * Civil-from-days arithmetic (Howard Hinnant's public-domain algorithm). */
static long date_epoch(int year, int month, int day, int hh, int mm, int ss)
{
    int y = year - (month <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    long days = (long)era * 146097L + (long)doe - 719468L;
    return days * 86400L + (long)hh * 3600L + (long)mm * 60L + (long)ss;
}

static void print_format(const struct wc_rtc *r, const char *fmt)
{
    static const char *dn[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
    static const char *ds[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char *mn[] = {"January","February","March","April","May","June","July",
                               "August","September","October","November","December"};
    static const char *ms[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    static const int cum[] = {0,31,59,90,120,151,181,212,243,273,304,334};
    int year = r->year2 <= 69 ? 2000 + r->year2 : 1900 + r->year2;
    int mo = r->month >= 1 && r->month <= 12 ? r->month : 1;
    int day = r->day >= 1 ? r->day : 1;
    int wd = wd_of(year, mo, day);
    int yday = cum[mo - 1] + day;
    if ((year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) && mo > 2) yday++;
    char out[160];
    int n = 0;
    for (const char *p = fmt; *p && n < 140; p++) {
        if (*p != '%') { out[n++] = *p; continue; }
        p++;
        if (!*p) break;
        switch (*p) {
        case 'Y': df_num(out, &n, year, 4); break;
        case 'y': df_num(out, &n, year % 100, 2); break;
        case 'm': df_num(out, &n, mo, 2); break;
        case 'd': df_num(out, &n, day, 2); break;
        case 'e': df_num(out, &n, day, 2); break;
        case 'H': df_num(out, &n, r->hour, 2); break;
        case 'M': df_num(out, &n, r->minute, 2); break;
        case 'S': df_num(out, &n, r->second, 2); break;
        case 'j': df_num(out, &n, yday, 3); break;
        case 'A': df_append(out, &n, dn[wd]); break;
        case 'a': df_append(out, &n, ds[wd]); break;
        case 'B': df_append(out, &n, mn[mo - 1]); break;
        case 'b': case 'h': df_append(out, &n, ms[mo - 1]); break;
        case 'u': df_num(out, &n, wd == 0 ? 7 : wd, 1); break;
        case 'w': df_num(out, &n, wd, 1); break;
        case 'F': df_num(out, &n, year, 4); out[n++] = '-'; df_num(out, &n, mo, 2); out[n++] = '-'; df_num(out, &n, day, 2); break;
        case 'T': df_num(out, &n, r->hour, 2); out[n++] = ':'; df_num(out, &n, r->minute, 2); out[n++] = ':'; df_num(out, &n, r->second, 2); break;
        case 'I': { int h12 = r->hour % 12; if (h12 == 0) h12 = 12; df_num(out, &n, h12, 2); break; }
        case 'p': df_append(out, &n, r->hour < 12 ? "AM" : "PM"); break;
        case 'C': df_num(out, &n, year / 100, 2); break;
        case 's': { long ep = date_epoch(year, mo, day, r->hour, r->minute, r->second); char eb[24]; int el = 0; if (ep < 0) { out[n++] = '-'; ep = -ep; } df_num(eb, &el, (int)(ep % 1000000000L), 1); for (int q = 0; q < el && n < 140; q++) out[n++] = eb[q]; break; }
        case 'Z': df_append(out, &n, "UTC"); break;
        case 'z': df_append(out, &n, "+0000"); break;
        case 'D': df_num(out, &n, mo, 2); out[n++] = '/'; df_num(out, &n, day, 2); out[n++] = '/'; df_num(out, &n, year % 100, 2); break;
        case '%': out[n++] = '%'; break;
        case 'n': out[n++] = '\n'; break;
        case 't': out[n++] = '\t'; break;
        default: out[n++] = '%'; out[n++] = *p; break;
        }
    }
    out[n++] = '\n';
    wc_write(STDOUT_FILENO, out, (unsigned long)n);
}

void _start(int argc, char **argv)
{
    struct wc_rtc r;
    long rc;

    /* cmd's own shapes: `date /t` prints and stops; `date <mm-dd-yy>` sets;
     * a switch that is not /t is an invalid parameter. */
    if (argc > 1 && argv[1][0] == '/') {
        if (!ci_eq(argv[1], "/t")) {
            unsigned n = wc_app_str(line, 0, "Invalid parameter - ");
            n = wc_app_str(line, n, argv[1] + 1);
            line[n] = '\0';
            emit_line();
            wc_exit(DT_EXIT_REFUSED);
        }
    }

    rc = wc_rtc(&r);
    if (rc != 0) {
        unsigned n = wc_app_str(line, 0, "date: no hardware clock answering");
        line[n] = '\0';
        emit_line();
        wc_exit(DT_EXIT_REFUSED);
    }

    if (argc > 1 && argv[1][0] == '+') {
        print_format(&r, argv[1] + 1);
        wc_exit(DT_EXIT_OK);
    }
    if (!print_date_localized(&r))
        print_date(&r);
    if (argc > 1 && !ci_eq(argv[1], "/t")) {
        /* A date was handed over: cmd would set the clock. Writing CMOS is
         * ring-0 work, so this is where the copy stops and says so. */
        emit_str("date: setting the date is not supported (read-only clock)");
        wc_exit(DT_EXIT_REFUSED);
    }
    if (argc > 1)
        wc_exit(DT_EXIT_OK);        /* /t printed; nothing was asked of it */

    /* The interactive prompt, like cmd's: an empty Enter changes nothing and
     * that is success; anything else names the refusal. */
    {
        unsigned n = wc_app_str(line, 0, "Enter the new date (mm-dd-yy): ");
        line[n] = '\0';
        emit_line();
    }

    {
        char inbuf[DT_IN_MAX];
        unsigned len = 0;
        int saw_nl = 0;

        while (!saw_nl && len < DT_IN_MAX - 1) {
            char chunk[4];
            long got = wc_read(STDIN_FILENO, chunk, sizeof chunk);

            if (got < 0)
                break;                    /* read error: fall through refused */
            if (got == 0)
                break;                    /* the keyboard was handed back    */
            for (long i = 0; i < got; i++) {
                if (chunk[i] == '\n' || chunk[i] == '\r') {
                    saw_nl = 1;
                    break;
                }
                inbuf[len++] = chunk[i];
            }
        }
        if (!saw_nl) {
            emit_str("date: setting the date is not supported (read-only clock)");
            wc_exit(DT_EXIT_REFUSED);
        }
        if (len == 0)
            wc_exit(DT_EXIT_OK);          /* empty Enter: unchanged, cmd's 0 */
        {
            /* cmd echoes what it could not parse; this echoes what it will not
             * set, because a refusal that drops the input silently is the same
             * lie as accepting it. The appenders clip at 56 bytes, so a long
             * line of keyboard cannot overrun `line` — the message just ends
             * short, which is a clipped report, not a crash. */
            unsigned m = wc_app_str(line, 0, "date: refusing to set '");
            m = wc_app_bytes(line, m, inbuf, len);
            m = wc_app_str(line, m, "' (read-only clock)");
            line[m] = '\0';
            emit_line();
            wc_exit(DT_EXIT_REFUSED);
        }
    }
}
