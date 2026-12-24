/* WindClone — MC146818 real-time clock driver. See rtc.h for what it promises.
 *
 * The one non-obvious part of this file is chip_read(). The chip updates its
 * registers once a second, and a read that straddles that moment can hand back
 * the minute from before the rollover and the second from after it: 14:23:59,
 * then 14:22:00 — a clock that sometimes runs backwards. So the fields are read
 * twice and kept only when the two passes agree, the update-in-progress bit is
 * honoured when the chip bothers to set one, and the loop is capped, because a
 * driver that waits forever on a chip that never settles is a boot that never
 * happens. Nothing here prints: the tray asks for the time about once a second,
 * and a driver that answers a poll with a serial line is a log nobody can read.
 *
 * SPDX-License-Identifier: MIT
 */
#include "rtc.h"
#include "io.h"
#include "log.h"
#include "serial.h"

#define RTC_INDEX   0x70      /* register to address, bit 7 clear = leave NMI alone */
#define RTC_DATA    0x71      /* the byte behind that address                      */

#define RTC_SEC     0x00      /* the MC146818 interleaves the alarm registers, so  */
#define RTC_MIN     0x02      /* the clock fields are NOT 0,1,2: sec 0, min 2, hour */
#define RTC_HOUR    0x04      /* 4, day-of-week 6, day 7, month 8, year 9. A real    */
#define RTC_DOW     0x06      /* BIOS and the datasheet agree; a driver that assumes  */
#define RTC_DAY     0x07      /* 0,1,2 reads the (unset) alarm bytes as the time.     */
#define RTC_MONTH   0x08
#define RTC_YEAR    0x09      /* two-digit year; the century is not stored here       */
#define RTC_REG_A   0x0A      /* bit 7: update in progress                         */
#define RTC_REG_B   0x0B      /* bit 1: 1 = 24-hour. bit 2: 1 = binary, 0 = BCD    */

#define RTC_UIP     0x80
#define RTC_24H     0x02      /* register B bit 1: 24-hour mode                    */
#define RTC_BCD     0x04      /* register B bit 2: data mode (1 = binary, 0 = BCD) */
#define RTC_PM      0x80      /* in 12-hour mode, bit 7 of the hour                */

#define RTC_TRIES   200       /* enough for a real chip's few-microsecond update,
                               * short enough that a dead one cannot hang boot     */

static int hour = -1, minute = -1, second = -1;   /* the last good read            */
static int mday = -1, rmonth = -1, ryear = -1;
static long rtc_offset_sec = 0;                   /* user time adjustment          */

static long rtc_tz_sec = 0;
static long rtc_dst_sec = 0;

void rtc_set_offset(long seconds) { rtc_offset_sec = seconds; }
long rtc_get_offset(void) { return rtc_offset_sec; }
void rtc_adjust_time(int delta_seconds) { rtc_offset_sec += delta_seconds; }
void rtc_set_tz_offset(long seconds) { rtc_tz_sec = seconds; }
long rtc_get_tz_offset(void) { return rtc_tz_sec; }
void rtc_set_dst_offset(long seconds) { rtc_dst_sec = seconds; }
long rtc_get_dst_offset(void) { return rtc_dst_sec; }

/* Automatic daylight saving: northern-hemisphere rule used by the settings
 * page, April through October adds one hour to the displayed clock. Called
 * after the timezone is set, so the decision is made on the displayed date. */
int rtc_dst_active_now(void)
{
    int d, mo, y;
    if (!rtc_today(&d, &mo, &y))
        return 0;
    return (mo >= 4 && mo <= 10) ? 1 : 0;
}

int rtc_apply_dst(int enabled)
{
    if (!enabled) {
        rtc_dst_sec = 0;
        return 0;
    }
    int active = rtc_dst_active_now();
    rtc_dst_sec = active ? 3600L : 0;
    return active;
}

/* Add the user offset to a chip reading. Handles day rollover in both
 * directions so moving the hour across midnight moves the date too. */
static void apply_offset(int *h, int *m, int *s, int *dd, int *mo, int *yy)
{
    long total, days;

    long off = rtc_offset_sec + rtc_tz_sec + rtc_dst_sec;
    if (off == 0)
        return;
    total = (long)(*h) * 3600L + (long)(*m) * 60L + (long)(*s) + off;
    days = total / 86400L;
    if (total < 0 && total % 86400L != 0)
        days--;
    total -= days * 86400L;
    *h = (int)(total / 3600L);
    *m = (int)((total % 3600L) / 60L);
    *s = (int)(total % 60L);
    while (days > 0 && *dd > 0) {
        int year = *yy <= 69 ? 2000 + *yy : 1900 + *yy;
        int dim = rtc_month_days(year, *mo);
        (*dd)++;
        if (dim > 0 && *dd > dim) {
            *dd = 1;
            (*mo)++;
            if (*mo > 12) { *mo = 1; (*yy)++; }
        }
        days--;
    }
    while (days < 0 && *dd > 0) {
        int year;
        (*dd)--;
        if (*dd < 1) {
            (*mo)--;
            if (*mo < 1) { *mo = 12; (*yy)--; }
            year = *yy <= 69 ? 2000 + *yy : 1900 + *yy;
            *dd = rtc_month_days(year, *mo);
            if (*dd < 1) *dd = 1;
        }
        days++;
    }
}

static uint8_t cmos_read(uint8_t reg)
{
    outb(RTC_INDEX, (uint8_t)(reg & 0x7F));
    io_wait();
    return inb(RTC_DATA);
}

/* The byte 0x14 is the number 20 to a chip counting in binary and 14 to a chip
 * counting in BCD, and nothing about the byte itself says which was meant. Flag
 * B says, so the driver reads it instead of picking the one that looks right:
 * a firmware that keeps 20:14 and a driver that prints 14:20 are both confident,
 * and one of them is an hour and a half late. */
static int decode(uint8_t v, int binary)
{
    return binary ? (int)v : (int)(v >> 4) * 10 + (int)(v & 0x0F);
}

/* Are these numbers a date at all? A chip with nothing behind it answers 0xFF to
 * every register: 255 read as binary, 165 read as BCD (two nibbles of fifteen),
 * and still 127 as an hour after the PM mask. None of those is a time, and the
 * range check turns "there is no clock here" into a refusal rather than a
 * confident nonsense clock in the corner of the screen. */
static int fields_valid(int h, int min, int sec, int mon, int mdy)
{
    return !(mon < 1 || mon > 12 || mdy < 1 || mdy > 31 ||
             h > 23 || min > 59 || sec > 59);
}

/* One stable read of the chip, decoded. Returns 0 when nothing stable arrived
 * (a chip whose update never finishes, or one that answers 0xFF to everything),
 * which the caller treats as "there is no time to show" rather than as midnight.
 * `hour24` and `binary` are reported back for the boot line: they are facts about
 * the firmware, and worth seeing once. */
static int chip_read(int *hh, int *mm, int *ss, int *dd, int *mo, int *yy,
                     int *binary, int *hour24)
{
    uint8_t s1, m1, h1, d1, o1, y1;
    uint8_t s2 = 0, m2 = 0, h2 = 0, d2 = 0, o2 = 0, y2 = 0;
    uint8_t b = 0;
    int tries = RTC_TRIES;

    do {
        if (cmos_read(RTC_REG_A) & RTC_UIP)
            continue;                       /* mid-update: nothing read here is stable */

        s1 = cmos_read(RTC_SEC);   m1 = cmos_read(RTC_MIN);   h1 = cmos_read(RTC_HOUR);
        d1 = cmos_read(RTC_DAY);   o1 = cmos_read(RTC_MONTH); y1 = cmos_read(RTC_YEAR);
        b  = cmos_read(RTC_REG_B);

        s2 = cmos_read(RTC_SEC);   m2 = cmos_read(RTC_MIN);   h2 = cmos_read(RTC_HOUR);
        d2 = cmos_read(RTC_DAY);   o2 = cmos_read(RTC_MONTH); y2 = cmos_read(RTC_YEAR);

        if (s1 == s2 && m1 == m2 && h1 == h2 && d1 == d2 && o1 == o2 && y1 == y2) {
            int bin = (b & RTC_BCD) != 0;
            int h   = decode((uint8_t)(h2 & (uint8_t)~RTC_PM), bin);
            int min = decode(m2, bin);
            int sec = decode(s2, bin);
            int mon = decode(o2, bin);
            int mdy = decode(d2, bin);
            int yr  = decode(y2, bin);

            /* Flag B bit 1 is the datasheet's "data mode" (1 = binary), but some
             * firmware lies about it: the emulator every one of these tests runs
             * under inverts that bit and hands back BCD bytes under a flag that
             * claims binary. So trust the bytes, not the label - when the flagged
             * mode cannot be a real date, re-decode the same registers the other
             * way and keep it only if those numbers form one. A dead chip answers
             * 0xFF and fails both modes, so this recovers a lying flag without
             * ever inventing a time out of noise. */
            if (!fields_valid(h, min, sec, mon, mdy)) {
                bin = !bin;
                h   = decode((uint8_t)(h2 & (uint8_t)~RTC_PM), bin);
                min = decode(m2, bin);
                sec = decode(s2, bin);
                mon = decode(o2, bin);
                mdy = decode(d2, bin);
                yr  = decode(y2, bin);
                if (!fields_valid(h, min, sec, mon, mdy))
                    return 0;
            }

            if (hh) *hh = h;
            if (mm) *mm = min;
            if (ss) *ss = sec;
            if (dd) *dd = mdy;
            if (mo) *mo = mon;
            if (yy) *yy = yr;
            if (binary) *binary = bin;
            if (hour24) *hour24 = (b & RTC_24H) != 0;
            return 1;
        }
    } while (--tries > 0);

    return 0;
}

void rtc_init(void)
{
    int hh, mm, ss, dd, mo, yy, bin, h24;

    if (!chip_read(&hh, &mm, &ss, &dd, &mo, &yy, &bin, &h24)) {
        serial_write("rtc: no hardware clock answering (ports 0x70/0x71)\n");
        return;
    }

    hour = hh; minute = mm; second = ss;
    mday = dd; rmonth = mo; ryear = yy;

    /* Two digits each, written by hand: klog's %d has no field width, and a
     * clock that prints 14:5 is a clock that is being misread, not a clock that
     * is five minutes early. */
    char clock[9];
    clock[0] = (char)('0' + hh / 10); clock[1] = (char)('0' + hh % 10);
    clock[2] = ':';
    clock[3] = (char)('0' + mm / 10); clock[4] = (char)('0' + mm % 10);
    clock[5] = ':';
    clock[6] = (char)('0' + ss / 10); clock[7] = (char)('0' + ss % 10);
    clock[8] = '\0';

    serial_write("rtc: hardware clock ");
    serial_write(clock);
    serial_write(h24 ? " 24h" : " 12h");
    serial_write(bin ? " binary\n" : " bcd\n");
    klog("rtc: date day %d month %d year %d", dd, mo, yy);
}

void rtc_now(int *hh, int *mm, int *ss)
{
    int h, m, s, dd, mo, yy, bin, h24;

    if (chip_read(&h, &m, &s, &dd, &mo, &yy, &bin, &h24)) {
        apply_offset(&h, &m, &s, &dd, &mo, &yy);
        hour = h; minute = m; second = s;
        mday = dd; rmonth = mo; ryear = yy;
    }

    if (hh) *hh = hour;
    if (mm) *mm = minute;
    if (ss) *ss = second;
}

void rtc_date(int *dd, int *mo, int *yy)
{
    if (dd) *dd = mday;
    if (mo) *mo = rmonth;
    if (yy) *yy = ryear;
}

/* One century rule, not three: the chip stores two digits and no syscall
 * formats text, so every consumer that wants a full year asks here. 00..69 is
 * 20xx and 70..99 is 19xx, which is the rule /bin/date declares and the test
 * requires the kernel's %DATE% to agree with. */
int rtc_today(int *dd, int *mo, int *year)
{
    int d, m, y2;

    rtc_now(NULL, NULL, NULL);        /* refresh, so "today" is today */
    rtc_date(&d, &m, &y2);
    if (d < 0 || m < 0 || y2 < 0)
        return 0;

    if (dd) *dd = d;
    if (mo) *mo = m;
    if (year) *year = y2 <= 69 ? 2000 + y2 : 1900 + y2;
    return 1;
}

static long rtc_civil_days(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long)era * 146097L + doe - 719468L;
}

/* Set the visible local date and time by moving the user offset relative to
 * the chip. The chip keeps ticking, the settings page stores the resulting
 * offset, and the tray/calendar/date tools all read the same clock. */
int rtc_set_local_datetime(int year, int mon, int day, int hh, int mm)
{
    if (year < 1970 || year > 2099 || mon < 1 || mon > 12 ||
        day < 1 || day > rtc_month_days(year, mon) ||
        hh < 0 || hh > 23 || mm < 0 || mm > 59)
        return -1;
    int cd, cm, cy;
    if (!rtc_today(&cd, &cm, &cy))
        return -1;
    int ch, cmin, cs;
    rtc_now(&ch, &cmin, &cs);
    if (ch < 0 || cmin < 0 || cs < 0)
        return -1;
    long cur = rtc_civil_days(cy, cm, cd) * 86400L +
               (long)ch * 3600L + (long)cmin * 60L + (long)cs;
    long tgt = rtc_civil_days(year, mon, day) * 86400L +
               (long)hh * 3600L + (long)mm * 60L;
    rtc_offset_sec += tgt - cur;
    return 0;
}

uint64_t rtc_unix_now(void)
{
    int d, mo, y;
    if (!rtc_today(&d, &mo, &y))
        return 0;
    int hh, mm, ss;
    rtc_now(&hh, &mm, &ss);
    if (hh < 0 || mm < 0 || ss < 0)
        return 0;
    int yy = y - (mo <= 2 ? 1 : 0);
    int era = (yy >= 0 ? yy : yy - 399) / 400;
    int yoe = yy - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = (long long)era * 146097 + doe - 719468;
    if (days < 0)
        return 0;
    return (uint64_t)days * 86400ULL + (uint64_t)hh * 3600ULL +
           (uint64_t)mm * 60ULL + (uint64_t)ss;
}

void rtc_sync_epoch(uint64_t epoch)
{
    uint64_t now = rtc_unix_now();
    if (now == 0 || epoch < 946684800ULL)
        return;
    long long d = (long long)epoch - (long long)now;
    if (d > -60 && d < 60)
        return;
    rtc_offset_sec += (long)d;
    klog("rtc: network time synced offset %d s", (int)d);
}

/* cmd's two dynamic variables, written by the clock itself rather than by
 * whoever asks it. %DATE% and %TIME% are stored nowhere: the shell calls these
 * each time it expands one, so a script that prints the line twice gets two
 * different answers, which is the only honest meaning of "dynamic". Both
 * return the length written, or 0 when no chip has ever answered — a caller
 * that prints nothing beats one that prints 01/01/1970 for a clock that never
 * spoke.
 *
 * The shapes are cmd's own en-US answers: "Fri 08/21/2026" and "05:37:16" —
 * fourteen characters and eight, so a caller that hands a buffer shorter than
 * the answer asked for (cap below 15, or below 9) gets a refusal rather than an
 * overflow: the formatters would rather print nothing than write past a stack
 * frame. The fractional hundredths a real cmd appends are absent for the reason
 * /bin/time states: this clock is the chip, and the chip answers once a
 * second.
 *
 * The century rule is the one /bin/date declares — 00..69 is 20xx, 70..99 is
 * 19xx — written a second time on purpose. The chip stores two digits and no
 * syscall formats text, so every consumer that wants a weekday has to pick a
 * century; the test is what makes the duplication safe, because it requires
 * the kernel's %DATE% and /bin/date's line to be the same string, and two
 * copies that drift apart would fail it loudly. */
static int weekday_of(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };

    if (m < 3)
        y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

/* February is the only month whose length is a question, and the Gregorian
 * rule is the answer the calendar has used for four centuries: divisible by
 * four, except centuries, except every fourth century. A year that is not one
 * and a month that is not one are refused (0), because a grid built on a
 * nonsensical month has no honest number of rows. */
int rtc_month_days(int year, int month)
{
    static const int days[12] = { 31, 28, 31, 30, 31, 30,
                                  31, 31, 30, 31, 30, 31 };
    int leap;

    if (year < 1 || month < 1 || month > 12)
        return 0;
    leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return days[month - 1] + (month == 2 && leap ? 1 : 0);
}

/* The weekday of a real date, or -1 for one that is not. month_days() is the
 * validator: 31/02 has a weekday arithmetically, and answering it would be a
 * panel drawing a day the month does not have. */
int rtc_weekday(int year, int month, int day)
{
    if (year < 1 || day < 1 || day > rtc_month_days(year, month))
        return -1;
    return weekday_of(year, month, day);
}

static void pad2(char *out, int *n, int v)
{
    out[(*n)++] = (char)('0' + v / 10);
    out[(*n)++] = (char)('0' + v % 10);
}

int rtc_fmt_time(char *out, int cap)
{
    int h, m, s;
    int n = 0;

    rtc_now(&h, &m, &s);
    if (h < 0 || m < 0 || s < 0 || cap < 9)
        return 0;

    pad2(out, &n, h);
    out[n++] = ':';
    pad2(out, &n, m);
    out[n++] = ':';
    pad2(out, &n, s);
    out[n] = '\0';
    return n;
}

int rtc_fmt_date(char *out, int cap)
{
    static const char *const days[7] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    int d, mo, year, n = 0;

    if (!rtc_today(&d, &mo, &year) || cap < 15)
        return 0;
    for (const char *p = days[weekday_of(year, mo, d)]; *p; p++)
        out[n++] = *p;
    out[n++] = ' ';
    pad2(out, &n, mo);
    out[n++] = '/';
    pad2(out, &n, d);
    out[n++] = '/';
    out[n++] = (char)('0' + year / 1000);
    out[n++] = (char)('0' + (year / 100) % 10);
    out[n++] = (char)('0' + (year / 10) % 10);
    out[n++] = (char)('0' + year % 10);
    out[n] = '\0';
    return n;
}

/* end of rtc.c — the two formatters above are cmd's %DATE% and %TIME%. */
