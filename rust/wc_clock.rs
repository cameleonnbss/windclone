//! wc_clock — Gregorian calendar service for WindClone's RTC/date code.
//!
//! The RTC driver stores days, months and two-digit years, while the tray,
//! calendar window, explorer and HTTP client need weekdays, month lengths and
//! Unix timestamps. That arithmetic lives here as a no_std Rust module with
//! checked inputs; src/kernel/rust_clock.c exposes it to C and rtc.c uses it
//! for rtc_month_days(), rtc_weekday(), rtc_set_local_datetime() and
//! rtc_unix_now().
//!
//! Compiled into the kernel as a module of the wc_text crate (one Rust panic
//! handler per kernel image); `make test-rust` also builds and runs these
//! functions standalone with the hosted test harness.
//!
//! SPDX-License-Identifier: MIT

/// Gregorian leap-year rule: divisible by 4, except centuries, except 400s.
pub fn is_leap(year: i32) -> bool {
    (year % 4 == 0 && year % 100 != 0) || year % 400 == 0
}

/// Length of a month; 0 when the year or month is not a real calendar month.
pub fn month_days(year: i32, month: i32) -> i32 {
    if year < 1 || !(1..=12).contains(&month) {
        return 0;
    }
    const DAYS: [i32; 12] = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
    let base = match DAYS.get((month - 1) as usize) {
        Some(&d) => d,
        None => return 0,
    };
    if month == 2 && is_leap(year) {
        base + 1
    } else {
        base
    }
}

/// Day of week (0 = Sunday .. 6 = Saturday), or -1 for an invalid date.
pub fn weekday(year: i32, month: i32, day: i32) -> i32 {
    let dim = month_days(year, month);
    if dim == 0 || day < 1 || day > dim {
        return -1;
    }
    const T: [i32; 12] = [0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4];
    let mut y = year;
    if month < 3 {
        y -= 1;
    }
    let t = match T.get((month - 1) as usize) {
        Some(&v) => v,
        None => return -1,
    };
    (y + y / 4 - y / 100 + y / 400 + t + day) % 7
}

/// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
/// Inputs are expected to be a valid date (month_days() is the validator in
/// rtc.c); the arithmetic itself is defined for all years >= 1.
pub fn civil_days(year: i32, month: i32, day: i32) -> i64 {
    let yy = year - if month <= 2 { 1 } else { 0 };
    let era = if yy >= 0 { yy } else { yy - 399 } / 400;
    let yoe = yy - era * 400;
    let doy = (153 * (month + if month > 2 { -3 } else { 9 }) + 2) / 5 + day - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era as i64 * 146097 + doe as i64 - 719468
}

#[no_mangle]
pub extern "C" fn wc_cal_is_leap(year: i32) -> i32 {
    if is_leap(year) { 1 } else { 0 }
}

#[no_mangle]
pub extern "C" fn wc_cal_month_days(year: i32, month: i32) -> i32 {
    month_days(year, month)
}

#[no_mangle]
pub extern "C" fn wc_cal_weekday(year: i32, month: i32, day: i32) -> i32 {
    weekday(year, month, day)
}

#[no_mangle]
pub extern "C" fn wc_cal_civil_days(year: i32, month: i32, day: i32) -> i64 {
    civil_days(year, month, day)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn leap_years() {
        assert!(is_leap(2000));
        assert!(is_leap(2024));
        assert!(is_leap(2400));
        assert!(!is_leap(1900));
        assert!(!is_leap(2026));
        assert!(!is_leap(2100));
        assert_eq!(wc_cal_is_leap(2000), 1);
        assert_eq!(wc_cal_is_leap(1900), 0);
    }

    #[test]
    fn month_lengths() {
        assert_eq!(month_days(2024, 2), 29);
        assert_eq!(month_days(2026, 2), 28);
        assert_eq!(month_days(1900, 2), 28);
        assert_eq!(month_days(2000, 2), 29);
        assert_eq!(month_days(2026, 12), 31);
        assert_eq!(month_days(2026, 4), 30);
        assert_eq!(month_days(2026, 0), 0);
        assert_eq!(month_days(2026, 13), 0);
        assert_eq!(month_days(0, 1), 0);
    }

    #[test]
    fn weekdays_and_validation() {
        assert_eq!(weekday(1970, 1, 1), 4);  // Thursday
        assert_eq!(weekday(2000, 1, 1), 6);  // Saturday
        assert_eq!(weekday(2026, 12, 25), 5); // Friday
        assert_eq!(weekday(2024, 2, 29), 4);
        assert_eq!(weekday(2100, 3, 1), 1);
        assert_eq!(weekday(2026, 2, 29), -1);
        assert_eq!(weekday(2026, 13, 1), -1);
        assert_eq!(weekday(2026, 4, 31), -1);
        assert_eq!(wc_cal_weekday(2000, 1, 1), 6);
    }

    #[test]
    fn civil_day_numbers() {
        assert_eq!(civil_days(1970, 1, 1), 0);
        assert_eq!(civil_days(1970, 1, 2), 1);
        assert_eq!(civil_days(1969, 12, 31), -1);
        assert_eq!(civil_days(2000, 1, 1), 10957);
        assert_eq!(civil_days(2026, 8, 21), 20686);
        assert_eq!(civil_days(2026, 12, 25), 20812);
        assert_eq!(civil_days(2100, 3, 1), 47541);
        assert_eq!(wc_cal_civil_days(2026, 12, 25), 20812);
    }
}
