/* WindClone — C ABI to the Rust wc_clock calendar service.
 *
 * wc_clock (src/kernel/rust/wc_clock.rs) is a no_std Rust module linked into the kernel.
 * The RTC driver delegates month lengths, weekdays and civil-day numbers to
 * it; the boot self-test checks leap years, month ends and epoch arithmetic.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RUST_CLOCK_H
#define WINDCLONE_RUST_CLOCK_H

/* 1 when year follows the Gregorian leap rule, 0 otherwise. */
int rust_cal_is_leap(int year);

/* Days in month (0 for an invalid year/month). */
int rust_cal_month_days(int year, int month);

/* 0 = Sunday .. 6 = Saturday, or -1 for an invalid date. */
int rust_cal_weekday(int year, int month, int day);

/* Days since 1970-01-01 for a civil date. */
long long rust_cal_civil_days(int year, int month, int day);

/* Boot self-test: prints markers and panics on a mismatch. */
void rust_clock_selftest(void);

#endif
