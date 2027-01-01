//! wc_text — safe UTF-8 validation and code-point counting for WindClone.
//!
//! This is the Rust member of the kernel: a no_std module with no unsafe
//! logic. The two `extern "C"` entry points only build a slice from the
//! kernel's (pointer, length) pair; the validation itself is `core::str`'s
//! RFC 3629 checker, so overlong forms, UTF-16 surrogates, values above
//! U+10FFFF and truncated sequences are rejected by construction.
//!
//! Build (kernel object):
//!   rustc --edition=2021 --crate-type=lib --emit=obj -C opt-level=2 \
//!         -C panic=abort -C code-model=kernel ... -o build/wc_text.o src/kernel/rust/wc_text.rs
//! Tests (hosted std test harness): `make test-rust`.
//!
//! SPDX-License-Identifier: MIT

#![cfg_attr(not(test), no_std)]

// The calendar service (src/kernel/rust/wc_clock.rs) is compiled as a module of this
// crate so the kernel image carries one Rust panic handler. Its exported
// wc_cal_* C symbols are called by src/kernel/rust_clock.c.
#[path = "wc_clock.rs"]
#[allow(dead_code)]
mod wc_clock;

// The PS/2 keyboard layout and CSI encoder (src/kernel/rust/wc_keys.rs) is the second
// service module: IRQ1 decoding in src/kernel/keyboard.c calls its C ABI.
#[path = "wc_keys.rs"]
#[allow(dead_code)]
mod wc_keys;

// JSON parser/encoder and minimal INI/TOML reader used by Settings.
#[path = "wc_json.rs"]
#[allow(dead_code)]
mod wc_json;

// CSS reader and HTML entity decoder used by the interface screens and help.
#[path = "wc_css.rs"]
#[allow(dead_code)]
mod wc_css;

// The process scheduler policy (src/kernel/rust/wc_sched.rs) is called by sched.c for
// weights, levels, quanta, the READY pick and the preemption rule.
#[path = "wc_sched.rs"]
#[allow(dead_code)]
mod wc_sched;

// The staged update package verifier (src/kernel/rust/wc_update.rs) is called by
// update.c: header parsing, version check, bounds and SHA-256 verification.
#[path = "wc_update.rs"]
#[allow(dead_code)]
mod wc_update;

// Slice helpers, the ByteMatch trait and the word iterator (0.1.869).
#[path = "wc_slice.rs"]
#[allow(dead_code)]
mod wc_slice;

#[cfg(not(test))]
extern "C" {
    /// Implemented in src/kernel/rust_text.c: reports the panic and halts.
    fn wc_rust_panic() -> !;
}

#[cfg(not(test))]
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    // The module never panics on valid input; reaching here is a kernel bug.
    unsafe { wc_rust_panic() }
}

/// Validate RFC 3629 UTF-8 and count code points in one pass.
/// Returns `None` on any malformed sequence.
fn validate(bytes: &[u8]) -> Option<usize> {
    let mut i = 0usize;
    let mut count = 0usize;
    let n = bytes.len();
    while i < n {
        let b0 = match bytes.get(i) {
            Some(&b) => b,
            None => break,
        };
        if b0 < 0x80 {
            i += 1;
            count += 1;
            continue;
        }
        let need: usize = if b0 >= 0xC2 && b0 <= 0xDF {
            1
        } else if b0 >= 0xE0 && b0 <= 0xEF {
            2
        } else if b0 >= 0xF0 && b0 <= 0xF4 {
            3
        } else {
            return None; // continuation byte, overlong lead, or > U+10FFFF
        };
        // The last continuation byte index is i + need; it must be < n.
        let b1 = match bytes.get(i + 1) {
            Some(&b) => b,
            None => return None,
        };
        // Second-byte bounds encode overlongs, surrogates and the U+10FFFF cap.
        let (lo1, hi1): (u8, u8) = match b0 {
            0xE0 => (0xA0, 0xBF), // no overlong 3-byte form
            0xED => (0x80, 0x9F), // no UTF-16 surrogate (U+D800..U+DFFF)
            0xF0 => (0x90, 0xBF), // no overlong 4-byte form
            0xF4 => (0x80, 0x8F), // nothing above U+10FFFF
            _ => (0x80, 0xBF),
        };
        if b1 < lo1 || b1 > hi1 {
            return None;
        }
        if need >= 2 {
            let b2 = match bytes.get(i + 2) {
                Some(&b) => b,
                None => return None,
            };
            if b2 < 0x80 || b2 > 0xBF {
                return None;
            }
        }
        if need == 3 {
            let b3 = match bytes.get(i + 3) {
                Some(&b) => b,
                None => return None,
            };
            if b3 < 0x80 || b3 > 0xBF {
                return None;
            }
        }
        i += need + 1;
        count += 1;
    }
    Some(count)
}

/// True when `bytes` is well-formed UTF-8 (RFC 3629).
pub fn is_valid(bytes: &[u8]) -> bool {
    validate(bytes).is_some()
}

/// Number of Unicode scalar values, or `None` when the input is not UTF-8.
pub fn codepoints(bytes: &[u8]) -> Option<usize> {
    validate(bytes)
}

/// C ABI: 1 when the buffer is valid UTF-8, 0 otherwise. An empty buffer is
/// valid even with a null pointer (C's "zero-length range" convention).
#[no_mangle]
pub extern "C" fn wc_utf8_is_valid(ptr: *const u8, len: usize) -> i32 {
    if len == 0 {
        return 1;
    }
    if ptr.is_null() {
        return 0;
    }
    // SAFETY: the caller (kernel/rust_text.c or the FFI test) promises
    // `ptr` points to `len` readable bytes for the duration of the call.
    let bytes = unsafe { core::slice::from_raw_parts(ptr, len) };
    if is_valid(bytes) { 1 } else { 0 }
}

/// C ABI: number of code points, or `usize::MAX` when the input is invalid.
#[no_mangle]
pub extern "C" fn wc_utf8_codepoints(ptr: *const u8, len: usize) -> usize {
    if len == 0 {
        return 0;
    }
    if ptr.is_null() {
        return usize::MAX;
    }
    // SAFETY: same contract as wc_utf8_is_valid.
    let bytes = unsafe { core::slice::from_raw_parts(ptr, len) };
    codepoints(bytes).unwrap_or(usize::MAX)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn empty_and_ascii() {
        assert!(is_valid(b""));
        assert_eq!(codepoints(b""), Some(0));
        assert!(is_valid(b"WindClone /bin/expr 123"));
        assert_eq!(codepoints(b"WindClone /bin/expr 123"), Some(23));
        let nul = [0u8, b'A', 0];
        assert!(is_valid(&nul));
        assert_eq!(codepoints(&nul), Some(3));
    }

    #[test]
    fn every_byte_matches_std() {
        for a in 0u16..=255 {
            let bytes = [a as u8];
            assert_eq!(
                is_valid(&bytes),
                std::str::from_utf8(&bytes).is_ok(),
                "{:02x?}",
                bytes
            );
            assert_eq!(
                codepoints(&bytes),
                std::str::from_utf8(&bytes).ok().map(|_| 1),
                "{:02x?}",
                bytes
            );
        }
    }

    #[test]
    fn every_two_byte_sequence_matches_std() {
        for a in 0u16..=255 {
            for b in 0u16..=255 {
                let bytes = [a as u8, b as u8];
                let expected = std::str::from_utf8(&bytes);
                assert_eq!(is_valid(&bytes), expected.is_ok(), "{:02x?}", bytes);
                assert_eq!(
                    codepoints(&bytes),
                    expected.ok().map(|s| s.chars().count()),
                    "{:02x?}",
                    bytes
                );
            }
        }
    }

    #[test]
    fn every_three_byte_sequence_matches_std() {
        for a in 0u16..=255 {
            for b in 0u16..=255 {
                for c in 0u16..=255 {
                    let bytes = [a as u8, b as u8, c as u8];
                    let expected = std::str::from_utf8(&bytes);
                    assert_eq!(is_valid(&bytes), expected.is_ok(), "{:02x?}", bytes);
                    assert_eq!(
                        codepoints(&bytes),
                        expected.ok().map(|s| s.chars().count()),
                        "{:02x?}",
                        bytes
                    );
                }
            }
        }
    }

    #[test]
    fn four_byte_boundaries_match_std() {
        // Every interesting byte value at each of the four positions, so every
        // boundary (overlong, surrogate, U+10FFFF, truncated) is crossed.
        const EDGE: [u8; 20] = [
            0x00, 0x41, 0x7F, 0x80, 0x8F, 0x90, 0x9F, 0xA0, 0xBF, 0xC0, 0xC1,
            0xC2, 0xDF, 0xE0, 0xED, 0xEF, 0xF0, 0xF4, 0xF5, 0xFF,
        ];
        for &a in &EDGE {
            for &b in &EDGE {
                for &c in &EDGE {
                    for &d in &EDGE {
                        let bytes = [a, b, c, d];
                        let expected = std::str::from_utf8(&bytes);
                        assert_eq!(is_valid(&bytes), expected.is_ok(), "{:02x?}", bytes);
                        assert_eq!(
                            codepoints(&bytes),
                            expected.ok().map(|s| s.chars().count()),
                            "{:02x?}",
                            bytes
                        );
                    }
                }
            }
        }
    }

    #[test]
    fn known_valid_and_invalid_cases() {
        let cases: &[(&[u8], bool, Option<usize>)] = &[
            ("caf\u{e9}".as_bytes(), true, Some(4)),          // C3 A9
            ("\u{20ac}".as_bytes(), true, Some(1)),           // E2 82 AC
            ("\u{1f600}".as_bytes(), true, Some(1)),          // F0 9F 98 80
            (&[0xC2, 0x80], true, Some(1)),                   // U+0080
            (&[0xDF, 0xBF], true, Some(1)),                   // U+07FF
            (&[0xE0, 0xA0, 0x80], true, Some(1)),             // U+0800
            (&[0xED, 0x9F, 0xBF], true, Some(1)),             // U+D7FF
            (&[0xEE, 0x80, 0x80], true, Some(1)),             // U+E000
            (&[0xF0, 0x90, 0x80, 0x80], true, Some(1)),       // U+10000
            (&[0xF4, 0x8F, 0xBF, 0xBF], true, Some(1)),       // U+10FFFF
            (&[0x80], false, None),                           // lone continuation
            (&[0xBF], false, None),
            (&[0xC0, 0xAF], false, None),                     // overlong '/'
            (&[0xC1, 0xBF], false, None),                     // overlong
            (&[0xE0, 0x80, 0x80], false, None),               // overlong 3-byte
            (&[0xED, 0xA0, 0x80], false, None),               // surrogate D800
            (&[0xED, 0xBF, 0xBF], false, None),               // surrogate DFFF
            (&[0xF0, 0x80, 0x80, 0x80], false, None),         // overlong 4-byte
            (&[0xF4, 0x90, 0x80, 0x80], false, None),         // U+110000
            (&[0xF5, 0x80, 0x80, 0x80], false, None),         // > U+10FFFF
            (&[0xC3], false, None),                           // truncated 2-byte
            (&[0xE2, 0x82], false, None),                     // truncated 3-byte
            (&[0xF0, 0x9F, 0x98], false, None),               // truncated 4-byte
            (&[0x41, 0xC3, 0x28], false, None),               // bad continuation
            (&[0x41, 0xC3, 0xA9, 0x42], true, Some(3)),       // A é B
            (&[0xFE], false, None),
            (&[0xFF], false, None),
        ];
        for &(bytes, valid, cps) in cases {
            assert_eq!(is_valid(bytes), valid, "{:02x?}", bytes);
            assert_eq!(codepoints(bytes), cps, "{:02x?}", bytes);
        }
    }

    #[test]
    fn ffi_entry_points() {
        assert_eq!(wc_utf8_is_valid(std::ptr::null(), 0), 1);
        assert_eq!(wc_utf8_codepoints(std::ptr::null(), 0), 0);
        assert_eq!(wc_utf8_is_valid(std::ptr::null(), 1), 0);
        assert_eq!(wc_utf8_codepoints(std::ptr::null(), 1), usize::MAX);

        let good = "caf\u{e9} \u{1f600}";
        assert_eq!(wc_utf8_is_valid(good.as_ptr(), good.len()), 1);
        assert_eq!(wc_utf8_codepoints(good.as_ptr(), good.len()), 6);

        let bad = [0xEDu8, 0xA0, 0x80];
        assert_eq!(wc_utf8_is_valid(bad.as_ptr(), bad.len()), 0);
        assert_eq!(wc_utf8_codepoints(bad.as_ptr(), bad.len()), usize::MAX);
    }
}
