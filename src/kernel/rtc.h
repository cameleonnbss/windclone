/* WindClone — MC146818 real-time clock (the CMOS chip behind ports 0x70/0x71).
 *
 * Seconds, minutes, hours, day, month and year live in registers 0x00..0x09 and
 * the chip answers through an index port and a data port: one read is two port
 * operations and a decode. No interrupt line is needed and none is used — the
 * desktop asks for the time when it paints the tray, and the taskbar clock has
 * never needed better than a minute.
 *
 * The chip counts in BCD or in binary and keeps 12- or 24-hour time, and which
 * of those it is doing is written in its own flag register rather than assumed
 * by the driver, because a firmware that says 14:53 and a driver that prints
 * 20:53 are both confident and one of them is wrong.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RTC_H
#define WINDCLONE_RTC_H

#include <stdint.h>

/* Read the chip once, work out how it counts, and put the answer on the serial
 * line. Safe before the framebuffer: ports only, no allocation, no interrupt. */
void rtc_init(void);

/* The clock, 24-hour, decoded. Each value is -1 when there was no chip
 * answering (or one whose update never finished), which the tray reads as
 * "draw nothing" rather than as midnight. */
void rtc_now(int *hh, int *mm, int *ss);

/* Day, month and a two-digit year. No century: not every firmware stores one,
 * and inventing a "20" in front of a bare "26" is a guess wearing the face of a
 * fact. */
void rtc_date(int *dd, int *mo, int *yy);

/* Today's date with a full four-digit year, applying the same century rule
 * rtc_fmt_date() uses (00..69 is 20xx, 70..99 is 19xx). Returns 0 when no chip
 * has ever answered, which a caller must draw as "no date", not as 1970. */
int rtc_today(int *dd, int *mo, int *year);

/* Seconds since the Unix epoch (1970-01-01 00:00:00 UTC), or 0 when no
 * clock answered. Used to stamp tmpfs files so a copy keeps the source date. */
uint64_t rtc_unix_now(void);

/* Synchronise le decalage de l'horloge sur un instant reseau (Date HTTP ou
 * NTP). Ne change rien quand l'ecart est inferieur a une minute. */
void rtc_sync_epoch(uint64_t epoch);

/* How many days a month has, and which weekday a date falls on (0 = Sunday ..
 * 6 = Saturday, -1 for a date that is not one). The taskbar's calendar draws a
 * month grid, so it needs both; they live next to the clock for the same reason
 * rtc_fmt_date() does - one copy of the leap-year rule and one of the weekday
 * arithmetic, and the kernel's %DATE% and the panel cannot disagree. */
int rtc_month_days(int year, int month);
int rtc_weekday(int year, int month, int day);

/* cmd's two dynamic variables, formatted by the clock itself. Each writes its
 * answer ("Fri 08/21/2026", "05:37:16") into out and returns the length, or 0
 * when no chip has ever answered or cap is shorter than the answer needs (15
 * for the date, 9 for the time) — a caller that prints nothing is honest, one
 * that prints 01/01/1970 for a silent chip is not. Read fresh each call, which
 * is what makes them dynamic rather than a copy of a variable. */
int rtc_fmt_time(char *out, int cap);
int rtc_fmt_date(char *out, int cap);

/* User-visible clock adjustment, in seconds relative to the chip. Settings
 * stores the offset so the hour a person sets survives a reboot while the
 * chip keeps ticking. rtc_now() applies it, so the tray, the calendar, %TIME%
 * and /bin/date all agree on one clock. */
void rtc_set_offset(long seconds);
long rtc_get_offset(void);
void rtc_adjust_time(int delta_seconds);

/* Timezone offset in seconds, kept apart from the user adjustment so
 * choosing a timezone in Parametres does not overwrite the clock adjustment. */
void rtc_set_tz_offset(long seconds);
long rtc_get_tz_offset(void);

/* Automatic daylight saving offset, kept apart from the timezone so turning
 * the option off restores the exact manual clock. */
void rtc_set_dst_offset(long seconds);
long rtc_get_dst_offset(void);
int  rtc_apply_dst(int enabled);
int  rtc_dst_active_now(void);

/* Set the displayed local date and time by adjusting the user offset.
 * Returns 0 on success and -1 for an invalid date/time or silent chip. */
int  rtc_set_local_datetime(int year, int mon, int day, int hh, int mm);

#endif
