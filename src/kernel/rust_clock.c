/* WindClone — C side of the Rust wc_clock calendar service.
 *
 * Compiled by the normal kernel rule; rust/wc_clock.rs produces build/wc_clock.o
 * and both objects go into build/kernel.elf. The panic handler Rust requires
 * is shared with wc_text (wc_rust_panic in rust_text.c).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "rust_clock.h"
#include "serial.h"
#include "kassert.h"

/* Exported by rust/wc_clock.rs with #[no_mangle] pub extern "C". */
extern int wc_cal_is_leap(int year);
extern int wc_cal_month_days(int year, int month);
extern int wc_cal_weekday(int year, int month, int day);
extern long long wc_cal_civil_days(int year, int month, int day);

int rust_cal_is_leap(int year)
{
    return wc_cal_is_leap(year);
}

int rust_cal_month_days(int year, int month)
{
    return wc_cal_month_days(year, month);
}

int rust_cal_weekday(int year, int month, int day)
{
    return wc_cal_weekday(year, month, day);
}

long long rust_cal_civil_days(int year, int month, int day)
{
    return wc_cal_civil_days(year, month, day);
}

static void ccheck(const char *name, long long got, long long want)
{
    if (got != want) {
        serial_write("rust: wc_clock selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_clock selftest failed");
    }
}

void rust_clock_selftest(void)
{
    serial_write("rust: wc_clock selftest (Gregorian calendar service)\n");
    ccheck("leap 2000", rust_cal_is_leap(2000), 1);
    ccheck("leap 1900", rust_cal_is_leap(1900), 0);
    ccheck("leap 2026", rust_cal_is_leap(2026), 0);
    ccheck("feb 2024", rust_cal_month_days(2024, 2), 29);
    ccheck("feb 2026", rust_cal_month_days(2026, 2), 28);
    ccheck("feb 1900", rust_cal_month_days(1900, 2), 28);
    ccheck("month 13", rust_cal_month_days(2026, 13), 0);
    ccheck("weekday 1970-01-01", rust_cal_weekday(1970, 1, 1), 4);
    ccheck("weekday 2000-01-01", rust_cal_weekday(2000, 1, 1), 6);
    ccheck("weekday 2026-12-25", rust_cal_weekday(2026, 12, 25), 5);
    ccheck("weekday invalid", rust_cal_weekday(2026, 2, 29), -1);
    ccheck("civil 1970-01-01", rust_cal_civil_days(1970, 1, 1), 0);
    ccheck("civil 2000-01-01", rust_cal_civil_days(2000, 1, 1), 10957);
    ccheck("civil 2026-12-25", rust_cal_civil_days(2026, 12, 25), 20812);
    serial_write("rust: valid leap/feb/weekday/civil; rejected month 13 and 29 Feb 2026\n");
    serial_write("step: rust clock ok (wc_clock no_std calendar service for RTC)\n");
}
