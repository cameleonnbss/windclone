//! wc_slice — slice helpers, a small matching trait and a word iterator.
//!
//! The kernel already has no_std Rust modules for UTF-8, CSS, JSON, keys,
//! scheduling and updates. This module adds the slice/iterator layer they
//! share: zero-copy `trim`, `starts_with`/`ends_with`, a `ByteMatch` trait
//! (a single byte or a set of bytes) and a `Words` iterator that walks a
//! byte slice without allocating. It is compiled into the `wc_text` kernel
//! crate and tested by `make test-rust` (hosted test harness).
//!
//! SPDX-License-Identifier: MIT

/// Anything that can recognise a byte: one byte, a set of bytes, or the
/// separator class used by the word iterator.
pub trait ByteMatch {
    fn matches(&self, b: u8) -> bool;
}

impl ByteMatch for u8 {
    #[inline]
    fn matches(&self, b: u8) -> bool {
        b == *self
    }
}

impl ByteMatch for [u8] {
    #[inline]
    fn matches(&self, b: u8) -> bool {
        self.contains(&b)
    }
}

impl ByteMatch for &[u8] {
    #[inline]
    fn matches(&self, b: u8) -> bool {
        self.contains(&b)
    }
}

#[inline(always)]
fn at(s: &[u8], i: usize) -> u8 {
    // SAFETY: callers keep i < s.len().
    unsafe { *s.get_unchecked(i) }
}

#[inline]
pub fn is_space(b: u8) -> bool {
    matches!(b, b' ' | b'\t' | b'\n' | b'\r' | 0x0b | 0x0c)
}

/// Bounded subslice without the checked-index panic path: callers keep
/// start <= end <= s.len(). The kernel links without core's slice-fail
/// stubs, so every slice is built through from_raw_parts like wc_css.rs.
#[inline(always)]
fn part<'a>(s: &'a [u8], start: usize, end: usize) -> &'a [u8] {
    // SAFETY: callers check start <= end <= s.len() before the call.
    unsafe { core::slice::from_raw_parts(s.as_ptr().add(start), end - start) }
}

/// Remove leading and trailing ASCII spaces (zero copy, returns a subslice).
pub fn trim(s: &[u8]) -> &[u8] {
    let start = s.iter().position(|&b| !is_space(b)).unwrap_or(s.len());
    let end = s
        .iter()
        .rposition(|&b| !is_space(b))
        .map(|i| i + 1)
        .unwrap_or(start);
    part(s, start, end)
}

pub fn starts_with(s: &[u8], prefix: &[u8]) -> bool {
    s.len() >= prefix.len() && part(s, 0, prefix.len()) == prefix
}

pub fn ends_with(s: &[u8], suffix: &[u8]) -> bool {
    s.len() >= suffix.len() && part(s, s.len() - suffix.len(), s.len()) == suffix
}

/// First index of a byte accepted by `m` (iterator-based, no early index math).
pub fn find_byte<M: ByteMatch>(s: &[u8], m: M) -> Option<usize> {
    s.iter().position(|&b| m.matches(b))
}

/// Number of bytes accepted by `m`.
pub fn count_byte<M: ByteMatch>(s: &[u8], m: M) -> usize {
    s.iter().filter(|&&b| m.matches(b)).count()
}

/// Iterator over the whitespace-separated words of a byte slice.
pub struct Words<'a> {
    s: &'a [u8],
    pos: usize,
}

impl<'a> Words<'a> {
    pub fn new(s: &'a [u8]) -> Self {
        Words { s, pos: 0 }
    }
}

impl<'a> Iterator for Words<'a> {
    type Item = &'a [u8];

    fn next(&mut self) -> Option<&'a [u8]> {
        while self.pos < self.s.len() && is_space(at(self.s, self.pos)) {
            self.pos += 1;
        }
        if self.pos >= self.s.len() {
            return None;
        }
        let start = self.pos;
        while self.pos < self.s.len() && !is_space(at(self.s, self.pos)) {
            self.pos += 1;
        }
        Some(part(self.s, start, self.pos))
    }
}

pub fn words(s: &[u8]) -> Words<'_> {
    Words::new(s)
}

pub fn count_words(s: &[u8]) -> usize {
    words(s).count()
}

fn slice_from_raw<'a>(ptr: *const u8, len: usize) -> &'a [u8] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        // SAFETY: the C caller passes (pointer, length) valid for this call,
        // the same contract as wc_utf8_* in wc_text.rs.
        unsafe { core::slice::from_raw_parts(ptr, len) }
    }
}

/// C ABI: number of whitespace-separated words in a byte buffer.
#[no_mangle]
pub extern "C" fn wc_slice_words(ptr: *const u8, len: usize) -> usize {
    count_words(slice_from_raw(ptr, len))
}

/// C ABI: length of the buffer after trimming leading/trailing spaces.
#[no_mangle]
pub extern "C" fn wc_slice_trim_len(ptr: *const u8, len: usize) -> usize {
    trim(slice_from_raw(ptr, len)).len()
}

/// C ABI: 1 when the buffer contains the given byte, else 0.
#[no_mangle]
pub extern "C" fn wc_slice_has(ptr: *const u8, len: usize, needle: u8) -> i32 {
    if find_byte(slice_from_raw(ptr, len), needle).is_some() {
        1
    } else {
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn trait_matches_one_byte_and_sets() {
        assert!(b'x'.matches(b'x'));
        assert!(!b'x'.matches(b'y'));
        let vowels: &[u8] = b"aeiou";
        assert!(vowels.matches(b'e'));
        assert!(!vowels.matches(b'z'));
        assert_eq!(find_byte(b"windclone", b'd'), Some(3));
        assert_eq!(find_byte(b"windclone", b'z'), None);
        assert_eq!(find_byte(b"windclone", vowels), Some(1));
        assert_eq!(count_byte(b"windclone", vowels), 3);
    }

    #[test]
    fn trim_is_zero_copy() {
        let s = b"  \t windclone \r\n";
        let t = trim(s);
        assert_eq!(t, b"windclone");
        assert!(std::ptr::eq(t.as_ptr(), s.as_ptr().wrapping_add(4)));
        assert_eq!(trim(b"   "), b"");
        assert_eq!(trim(b""), b"");
        assert_eq!(trim(b"x"), b"x");
    }

    #[test]
    fn prefix_and_suffix_slices() {
        assert!(starts_with(b"wc_css.rs", b"wc_"));
        assert!(!starts_with(b"wc", b"wc_"));
        assert!(ends_with(b"wc_css.rs", b".rs"));
        assert!(!ends_with(b"rs", b"x.rs"));
        assert!(starts_with(b"abc", b""));
        assert!(ends_with(b"abc", b""));
    }

    #[test]
    fn word_iterator_is_lazy_and_zero_copy() {
        let s = b"  alpha\tbeta\n\ngamma  ";
        let mut it = words(s);
        assert_eq!(it.next(), Some(&b"alpha"[..]));
        assert_eq!(it.next(), Some(&b"beta"[..]));
        assert_eq!(it.next(), Some(&b"gamma"[..]));
        assert_eq!(it.next(), None);
        assert_eq!(it.next(), None);
        assert_eq!(count_words(s), 3);
        assert_eq!(count_words(b" \t\r\n"), 0);
        // Collected through the standard Iterator adapter (hosted tests).
        let v: Vec<&[u8]> = words(s).collect();
        assert_eq!(v.len(), 3);
        assert_eq!(v[2], b"gamma");
        // Slices and reverse/chunks/windows iterators work on the same data.
        let rev: Vec<u8> = s.iter().rev().take(4).cloned().collect();
        assert_eq!(rev, b"  am");
        let pairs = b"abcdef".windows(2).filter(|w| w[0] < w[1]).count();
        assert_eq!(pairs, 5);
        let chunks: Vec<&[u8]> = b"a,b,c".split(|&b| b == b',').collect();
        assert_eq!(chunks, [&b"a"[..], &b"b"[..], &b"c"[..]]);
        let total: usize = b"windclone".iter().map(|&b| (b - b'a') as usize).sum();
        assert_eq!(total, b"windclone".iter().fold(0usize, |a, &b| a + (b - b'a') as usize));
    }

    #[test]
    fn ffi_entry_points() {
        let s = b"  one two three  ";
        assert_eq!(wc_slice_words(s.as_ptr(), s.len()), 3);
        assert_eq!(wc_slice_trim_len(s.as_ptr(), s.len()), 13);
        assert_eq!(wc_slice_has(s.as_ptr(), s.len(), b't'), 1);
        assert_eq!(wc_slice_has(s.as_ptr(), s.len(), b'z'), 0);
        assert_eq!(wc_slice_words(std::ptr::null(), 0), 0);
        assert_eq!(wc_slice_words(std::ptr::null(), 5), 0);
        assert_eq!(wc_slice_trim_len(std::ptr::null(), 9), 0);
    }
}
