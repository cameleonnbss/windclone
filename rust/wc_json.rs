//! wc_json — small no_std JSON parser/encoder and minimal INI/TOML reader.
//!
//! The updater calls the parser on GitHub's releases API reply
//! (`src/kernel/settings.c`), and uses the encoder to write the last-check
//! status as JSON. Settings reads theme/accent/icon-size values through the
//! configuration reader, which accepts INI (`key=value`, `[section]`) and a
//! minimal TOML subset (`key = "value"`, `key = 1`, `[section]`).
//!
//! No allocation, no libcore panics: every byte access is bounded with
//! explicit checks before the unchecked read. Compiled into the kernel as a
//! module of the wc_text crate and tested by `make test-rust`.
//!
//! SPDX-License-Identifier: MIT

#[inline(always)]
fn at(b: &[u8], i: usize) -> u8 {
    // SAFETY: callers keep i < b.len().
    unsafe { *b.get_unchecked(i) }
}

#[inline(always)]
fn part<'a>(b: &'a [u8], start: usize, end: usize) -> &'a [u8] {
    // SAFETY: callers checked start <= end <= b.len().
    unsafe { core::slice::from_raw_parts(b.as_ptr().add(start), end - start) }
}

#[inline(always)]
fn arr<'a>(b: &'a [u8; 64], len: usize) -> &'a [u8] {
    // SAFETY: len <= 64 by parse_string's cap.
    unsafe { core::slice::from_raw_parts(b.as_ptr(), len) }
}

fn u_len(s: *const u8, max: usize) -> usize {
    if s.is_null() {
        return 0;
    }
    let mut n = 0usize;
    while n < max {
        let c = unsafe { *s.add(n) };
        if c == 0 {
            break;
        }
        n += 1;
    }
    n
}

fn eq_ci(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut i = 0;
    while i < a.len() {
        let mut x = at(a, i);
        let mut y = at(b, i);
        if x >= b'A' && x <= b'Z' {
            x = x + 32;
        }
        if y >= b'A' && y <= b'Z' {
            y = y + 32;
        }
        if x != y {
            return false;
        }
        i += 1;
    }
    true
}

fn ver_cmp(a: &[u8], b: &[u8]) -> i32 {
    let mut ia = 0usize;
    let mut ib = 0usize;
    loop {
        let mut va: u32 = 0;
        let mut vb: u32 = 0;
        let mut da = 0;
        let mut db = 0;
        while ia < a.len() && at(a, ia) >= b'0' && at(a, ia) <= b'9' {
            va = va.wrapping_mul(10).wrapping_add((at(a, ia) - b'0') as u32);
            ia += 1;
            da += 1;
        }
        while ib < b.len() && at(b, ib) >= b'0' && at(b, ib) <= b'9' {
            vb = vb.wrapping_mul(10).wrapping_add((at(b, ib) - b'0') as u32);
            ib += 1;
            db += 1;
        }
        if va != vb {
            return if va < vb { -1 } else { 1 };
        }
        if da == 0 && db == 0 {
            break;
        }
        if ia < a.len() && at(a, ia) == b'.' {
            ia += 1;
        }
        if ib < b.len() && at(b, ib) == b'.' {
            ib += 1;
        }
        if ia >= a.len() && ib >= b.len() {
            break;
        }
    }
    0
}

struct Parser<'a> {
    b: &'a [u8],
    i: usize,
    have: bool,
    best: [u8; 32],
    best_len: usize,
}

impl<'a> Parser<'a> {
    fn skip_ws(&mut self) {
        while self.i < self.b.len() {
            let c = at(self.b, self.i);
            if c == b' ' || c == b'\t' || c == b'\r' || c == b'\n' {
                self.i += 1;
            } else {
                break;
            }
        }
    }

    fn peek(&self) -> u8 {
        if self.i < self.b.len() {
            at(self.b, self.i)
        } else {
            0
        }
    }

    fn parse_string(&mut self, out: &mut [u8; 64], olen: &mut usize) -> bool {
        if self.peek() != b'"' {
            return false;
        }
        self.i += 1;
        *olen = 0;
        let mut escaped = false;
        while self.i < self.b.len() {
            let c = at(self.b, self.i);
            self.i += 1;
            if c == b'"' {
                return true;
            }
            if c < 0x20 {
                return false;
            }
            if c == b'\\' {
                if self.i >= self.b.len() {
                    return false;
                }
                let e = at(self.b, self.i);
                self.i += 1;
                let decoded = match e {
                    b'"' => b'"',
                    b'\\' => b'\\',
                    b'/' => b'/',
                    b'b' => 0x08,
                    b'f' => 0x0C,
                    b'n' => b'\n',
                    b'r' => b'\r',
                    b't' => b'\t',
                    b'u' => {
                        let mut k = 0;
                        while k < 4 {
                            if self.i >= self.b.len() {
                                return false;
                            }
                            let h = at(self.b, self.i);
                            self.i += 1;
                            let ok = (h >= b'0' && h <= b'9')
                                || (h >= b'a' && h <= b'f')
                                || (h >= b'A' && h <= b'F');
                            if !ok {
                                return false;
                            }
                            k += 1;
                        }
                        escaped = true;
                        b'?'
                    }
                    _ => return false,
                };
                if *olen < 64 {
                    unsafe { *out.get_unchecked_mut(*olen) = decoded };
                    *olen += 1;
                }
            } else {
                if *olen < 64 {
                    unsafe { *out.get_unchecked_mut(*olen) = c };
                    *olen += 1;
                }
            }
        }
        let _ = escaped;
        false
    }

    fn consider(&mut self, raw: &[u8]) {
        let mut i = 0usize;
        if i < raw.len() && (at(raw, i) == b'v' || at(raw, i) == b'V') {
            i += 1;
        }
        let start = i;
        let mut digits = 0;
        while i < raw.len() && ((at(raw, i) >= b'0' && at(raw, i) <= b'9') || at(raw, i) == b'.') {
            if at(raw, i) >= b'0' && at(raw, i) <= b'9' {
                digits += 1;
            }
            i += 1;
        }
        if digits == 0 || start == i {
            return;
        }
        let ver = part(raw, start, i);
        if ver.len() > 32 {
            return;
        }
        if !self.have || ver_cmp(ver, part(&self.best, 0, self.best_len)) > 0 {
            let mut k = 0;
            while k < ver.len() {
                unsafe { *self.best.get_unchecked_mut(k) = at(ver, k) };
                k += 1;
            }
            self.best_len = ver.len();
            self.have = true;
        }
    }

    fn parse_number(&mut self) -> bool {
        let start = self.i;
        if self.peek() == b'-' {
            self.i += 1;
        }
        let mut digits = 0;
        while self.i < self.b.len() {
            let c = at(self.b, self.i);
            if c >= b'0' && c <= b'9' {
                digits += 1;
                self.i += 1;
            } else {
                break;
            }
        }
        if digits == 0 {
            self.i = start;
            return false;
        }
        if self.peek() == b'.' {
            self.i += 1;
            let mut fd = 0;
            while self.i < self.b.len() {
                let c = at(self.b, self.i);
                if c >= b'0' && c <= b'9' {
                    fd += 1;
                    self.i += 1;
                } else {
                    break;
                }
            }
            if fd == 0 {
                return false;
            }
        }
        let c = self.peek();
        if c == b'e' || c == b'E' {
            self.i += 1;
            let s = self.peek();
            if s == b'+' || s == b'-' {
                self.i += 1;
            }
            let mut ed = 0;
            while self.i < self.b.len() {
                let d = at(self.b, self.i);
                if d >= b'0' && d <= b'9' {
                    ed += 1;
                    self.i += 1;
                } else {
                    break;
                }
            }
            if ed == 0 {
                return false;
            }
        }
        true
    }

    fn lit(&mut self, s: &[u8]) -> bool {
        if self.i + s.len() > self.b.len() {
            return false;
        }
        let mut k = 0;
        while k < s.len() {
            if at(self.b, self.i + k) != at(s, k) {
                return false;
            }
            k += 1;
        }
        self.i += s.len();
        true
    }

    fn parse_value(&mut self, depth: u32) -> bool {
        if depth > 24 {
            return false;
        }
        self.skip_ws();
        let c = self.peek();
        if c == b'"' {
            let mut tmp = [0u8; 64];
            let mut n = 0usize;
            return self.parse_string(&mut tmp, &mut n);
        }
        if c == b'{' {
            self.i += 1;
            self.skip_ws();
            if self.peek() == b'}' {
                self.i += 1;
                return true;
            }
            loop {
                self.skip_ws();
                let mut key = [0u8; 64];
                let mut klen = 0usize;
                if !self.parse_string(&mut key, &mut klen) {
                    return false;
                }
                self.skip_ws();
                if self.peek() != b':' {
                    return false;
                }
                self.i += 1;
                self.skip_ws();
                if klen == 8 && eq_ci(arr(&key, klen), b"tag_name") && self.peek() == b'"' {
                    let mut val = [0u8; 64];
                    let mut vlen = 0usize;
                    if !self.parse_string(&mut val, &mut vlen) {
                        return false;
                    }
                    self.consider(arr(&val, vlen));
                } else if !self.parse_value(depth + 1) {
                    return false;
                }
                self.skip_ws();
                let d = self.peek();
                if d == b',' {
                    self.i += 1;
                    continue;
                }
                if d == b'}' {
                    self.i += 1;
                    return true;
                }
                return false;
            }
        }
        if c == b'[' {
            self.i += 1;
            self.skip_ws();
            if self.peek() == b']' {
                self.i += 1;
                return true;
            }
            loop {
                if !self.parse_value(depth + 1) {
                    return false;
                }
                self.skip_ws();
                let d = self.peek();
                if d == b',' {
                    self.i += 1;
                    continue;
                }
                if d == b']' {
                    self.i += 1;
                    return true;
                }
                return false;
            }
        }
        if c == b't' {
            return self.lit(b"true");
        }
        if c == b'f' {
            return self.lit(b"false");
        }
        if c == b'n' {
            return self.lit(b"null");
        }
        if c == b'-' || (c >= b'0' && c <= b'9') {
            return self.parse_number();
        }
        false
    }
}

fn parse_full(b: &[u8], p: &mut Parser) -> bool {
    p.skip_ws();
    if !p.parse_value(0) {
        return false;
    }
    p.skip_ws();
    p.i == b.len()
}

/// Validate a complete JSON document. 1 = valid, 0 = invalid.
#[no_mangle]
pub extern "C" fn wc_json_validate(ptr: *const u8, len: usize) -> i32 {
    if ptr.is_null() {
        return if len == 0 { 1 } else { 0 };
    }
    let b = unsafe { core::slice::from_raw_parts(ptr, len) };
    let mut p = Parser { b, i: 0, have: false, best: [0u8; 32], best_len: 0 };
    if parse_full(b, &mut p) { 1 } else { 0 }
}

/// Parse a GitHub releases JSON array and keep the highest `tag_name`.
/// Returns 1 when written, 0 when valid JSON has no tag_name, -1 on bad JSON.
#[no_mangle]
pub extern "C" fn wc_json_release_tag(ptr: *const u8, len: usize, out: *mut u8, cap: usize) -> i32 {
    if ptr.is_null() || out.is_null() || cap == 0 {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(ptr, len) };
    let mut p = Parser { b, i: 0, have: false, best: [0u8; 32], best_len: 0 };
    if !parse_full(b, &mut p) {
        return -1;
    }
    if !p.have || p.best_len + 1 > cap {
        return 0;
    }
    let mut k = 0;
    while k < p.best_len {
        unsafe { *out.add(k) = *p.best.get_unchecked(k) };
        k += 1;
    }
    unsafe { *out.add(p.best_len) = 0 };
    1
}

/// Encode a byte string as a quoted JSON string. Returns the encoded length
/// (including the two quotes, excluding the optional trailing NUL), or -1.
#[no_mangle]
pub extern "C" fn wc_json_escape(ip: *const u8, ilen: usize, out: *mut u8, cap: usize) -> i32 {
    if out.is_null() || cap < 3 || (ip.is_null() && ilen > 0) {
        return -1;
    }
    let mut o = 0usize;
    let put = |c: u8, o: &mut usize| -> bool {
        if *o + 1 >= cap {
            return false;
        }
        unsafe { *out.add(*o) = c };
        *o += 1;
        true
    };
    if !put(b'"', &mut o) {
        return -1;
    }
    let mut i = 0usize;
    while i < ilen {
        let c = unsafe { *ip.add(i) };
        i += 1;
        let ok = match c {
            b'"' => put(b'\\', &mut o) && put(b'"', &mut o),
            b'\\' => put(b'\\', &mut o) && put(b'\\', &mut o),
            b'\n' => put(b'\\', &mut o) && put(b'n', &mut o),
            b'\r' => put(b'\\', &mut o) && put(b'r', &mut o),
            b'\t' => put(b'\\', &mut o) && put(b't', &mut o),
            0x08 => put(b'\\', &mut o) && put(b'b', &mut o),
            0x0C => put(b'\\', &mut o) && put(b'f', &mut o),
            0..=0x1F => {
                let hex = b"0123456789abcdef";
                put(b'\\', &mut o)
                    && put(b'u', &mut o)
                    && put(b'0', &mut o)
                    && put(b'0', &mut o)
                    && unsafe { put(*hex.get_unchecked((c >> 4) as usize), &mut o)
                        && put(*hex.get_unchecked((c & 15) as usize), &mut o) }
            }
            _ => put(c, &mut o),
        };
        if !ok {
            return -1;
        }
    }
    if !put(b'"', &mut o) {
        return -1;
    }
    unsafe { *out.add(o) = 0 };
    o as i32
}

fn trim(b: &[u8]) -> &[u8] {
    let mut s = 0usize;
    let mut e = b.len();
    while s < e && (at(b, s) == b' ' || at(b, s) == b'\t' || at(b, s) == b'\r') {
        s += 1;
    }
    while e > s && (at(b, e - 1) == b' ' || at(b, e - 1) == b'\t' || at(b, e - 1) == b'\r') {
        e -= 1;
    }
    part(b, s, e)
}

/// Minimal INI/TOML lookup: returns 1 and writes the value to out, or 0.
/// Section is case-insensitive; an empty section means the root section.
#[no_mangle]
pub extern "C" fn wc_cfg_get(
    ptr: *const u8,
    len: usize,
    sec: *const u8,
    key: *const u8,
    out: *mut u8,
    cap: usize,
) -> i32 {
    if ptr.is_null() || key.is_null() || out.is_null() || cap == 0 {
        return 0;
    }
    let b = unsafe { core::slice::from_raw_parts(ptr, len) };
    let sn = u_len(sec, 128);
    let kn = u_len(key, 128);
    let sslice = if sec.is_null() {
        part(b, 0, 0)
    } else {
        unsafe { core::slice::from_raw_parts(sec, sn) }
    };
    let kslice = unsafe { core::slice::from_raw_parts(key, kn) };
    let mut i = 0usize;
    let mut cur_sec: &[u8] = part(b, 0, 0);
    while i < b.len() {
        let start = i;
        while i < b.len() && at(b, i) != b'\n' {
            i += 1;
        }
        let line = trim(part(b, start, i));
        if i < b.len() {
            i += 1;
        }
        if line.is_empty() || at(line, 0) == b'#' || at(line, 0) == b';' {
            continue;
        }
        if at(line, 0) == b'[' {
            let mut e = 1usize;
            while e < line.len() && at(line, e) != b']' {
                e += 1;
            }
            if e < line.len() {
                cur_sec = trim(part(line, 1, e));
            }
            continue;
        }
        if !eq_ci(cur_sec, sslice) {
            continue;
        }
        let mut j = 0usize;
        while j < line.len() && at(line, j) != b'=' && at(line, j) != b':' {
            j += 1;
        }
        if j >= line.len() {
            continue;
        }
        if !eq_ci(trim(part(line, 0, j)), kslice) {
            continue;
        }
        let mut vend = j + 1;
        while vend < line.len() && at(line, vend) != b'#' {
            vend += 1;
        }
        let mut v = trim(part(line, j + 1, vend));
        if v.len() >= 2 && ((at(v, 0) == b'"' && at(v, v.len() - 1) == b'"')
            || (at(v, 0) == b'\'' && at(v, v.len() - 1) == b'\''))
        {
            v = part(v, 1, v.len() - 1);
        }
        let mut k = 0usize;
        while k < v.len() && k + 1 < cap {
            unsafe { *out.add(k) = at(v, k) };
            k += 1;
        }
        unsafe { *out.add(k) = 0 };
        return 1;
    }
    0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn validate_documents() {
        fn v(s: &[u8]) -> i32 {
            wc_json_validate(s.as_ptr(), s.len())
        }
        assert_eq!(v(b"{}"), 1);
        assert_eq!(v(b"[1, true, null, \"a\\n\\u00e9\"]"), 1);
        assert_eq!(v(b"{\"a\": [1, 2.5e-3]}"), 1);
        assert_eq!(v(b"{\"a\": }"), 0);
        assert_eq!(v(b"[1, 2"), 0);
        assert_eq!(v(b"\"bad\\q\""), 0);
    }

    #[test]
    fn release_tag_highest() {
        let doc = br#"[{"tag_name":"v0.1.2"},{"tag_name":"v0.1.10"},{"tag_name":"0.1.9"}]"#;
        let mut out = [0u8; 32];
        assert_eq!(wc_json_release_tag(doc.as_ptr(), doc.len(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..6], b"0.1.10");
        let none = br#"[{"name":"x"}]"#;
        assert_eq!(wc_json_release_tag(none.as_ptr(), none.len(), out.as_mut_ptr(), out.len()), 0);
        assert_eq!(wc_json_release_tag(b"{bad".as_ptr(), 4, out.as_mut_ptr(), out.len()), -1);
        let small = br#"[{"tag_name":"v1.2.3"}]"#;
        let mut tiny = [0u8; 3];
        assert_eq!(wc_json_release_tag(small.as_ptr(), small.len(), tiny.as_mut_ptr(), 3), 0);
    }

    #[test]
    fn escape_strings() {
        let mut out = [0u8; 80];
        let inp = b"a\"b\\c\n\x01";
        let n = wc_json_escape(inp.as_ptr(), inp.len(), out.as_mut_ptr(), out.len());
        assert!(n > 0);
        assert_eq!(&out[..n as usize], b"\"a\\\"b\\\\c\\n\\u0001\"");
        assert_eq!(wc_json_validate(out.as_ptr(), n as usize), 1);
        let mut tiny = [0u8; 4];
        assert_eq!(wc_json_escape(b"abcd".as_ptr(), 4, tiny.as_mut_ptr(), tiny.len()), -1);
    }

    #[test]
    fn cfg_ini_and_toml() {
        let ini = b"[bureau]\niconsize=2\n theme=1 \n# comment\n[reseau]\nville=Lille\n";
        let mut out = [0u8; 32];
        assert_eq!(wc_cfg_get(ini.as_ptr(), ini.len(), b"BUREAU\0".as_ptr(), b"theme\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..1], b"1");
        assert_eq!(wc_cfg_get(ini.as_ptr(), ini.len(), b"bureau\0".as_ptr(), b"iconsize\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..1], b"2");
        assert_eq!(wc_cfg_get(ini.as_ptr(), ini.len(), b"reseau\0".as_ptr(), b"ville\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..5], b"Lille");
        assert_eq!(wc_cfg_get(ini.as_ptr(), ini.len(), b"bureau\0".as_ptr(), b"ville\0".as_ptr(), out.as_mut_ptr(), out.len()), 0);
        let toml = b"theme = \"1\"\n[reseau]\nville = \"Paris\" # inline\n";
        assert_eq!(wc_cfg_get(toml.as_ptr(), toml.len(), b"\0".as_ptr(), b"theme\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..1], b"1");
        assert_eq!(wc_cfg_get(toml.as_ptr(), toml.len(), b"reseau\0".as_ptr(), b"ville\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..5], b"Paris");
    }
}
