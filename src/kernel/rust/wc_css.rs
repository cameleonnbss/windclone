//! wc_css — no_std CSS reader and HTML text helpers for WindClone (lot 7).
//!
//! This kernel module gives the interface code one small, panic-free place to
//! read the style files that drive the HTML/CSS screens (login, Settings,
//! widgets, help pages): colour values, declarations, rule matching by tag,
//! class and id, and the HTML entity decoder used by the renderer.
//!
//! It uses the same bounded-access style as wc_json: every byte read is
//! guarded and there is no allocation and no core panic path.
//!
//! SPDX-License-Identifier: MIT

#[inline(always)]
fn at(b: &[u8], i: usize) -> u8 {
    unsafe { *b.get_unchecked(i) }
}

#[inline(always)]
fn part<'a>(b: &'a [u8], start: usize, end: usize) -> &'a [u8] {
    unsafe { core::slice::from_raw_parts(b.as_ptr().add(start), end - start) }
}

fn c_len(s: *const u8) -> usize {
    if s.is_null() {
        return 0;
    }
    let mut n = 0usize;
    while n < 4096 {
        if unsafe { *s.add(n) } == 0 {
            break;
        }
        n += 1;
    }
    n
}

fn c_slice<'a>(s: *const u8) -> &'a [u8] {
    if s.is_null() {
        return part(&[], 0, 0);
    }
    let n = c_len(s);
    unsafe { core::slice::from_raw_parts(s, n) }
}

fn copy_out(v: &[u8], out: *mut u8, cap: usize) -> i32 {
    if out.is_null() || cap == 0 || v.len() >= cap {
        return -1;
    }
    let mut i = 0usize;
    while i < v.len() {
        unsafe { *out.add(i) = at(v, i) };
        i += 1;
    }
    unsafe { *out.add(i) = 0 };
    v.len() as i32
}

fn trim(b: &[u8]) -> &[u8] {
    let mut s = 0usize;
    let mut e = b.len();
    while s < e && (at(b, s) == b' ' || at(b, s) == b'\t' || at(b, s) == b'\r' || at(b, s) == b'\n') {
        s += 1;
    }
    while e > s && (at(b, e - 1) == b' ' || at(b, e - 1) == b'\t' || at(b, e - 1) == b'\r' || at(b, e - 1) == b'\n') {
        e -= 1;
    }
    part(b, s, e)
}

fn eq_ci(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut i = 0usize;
    while i < a.len() {
        let mut x = at(a, i);
        let mut y = at(b, i);
        if x >= b'A' && x <= b'Z' {
            x += 32;
        }
        if y >= b'A' && y <= b'Z' {
            y += 32;
        }
        if x != y {
            return false;
        }
        i += 1;
    }
    true
}

fn hex_val(c: u8) -> i32 {
    if c >= b'0' && c <= b'9' {
        (c - b'0') as i32
    } else if c >= b'a' && c <= b'f' {
        (c - b'a' + 10) as i32
    } else if c >= b'A' && c <= b'F' {
        (c - b'A' + 10) as i32
    } else {
        -1
    }
}

/// Parse a CSS colour token (`#rgb`, `#rrggbb`, `rgb(r,g,b)` or a common
/// name). Returns 0xRRGGBB, or -1 when the token is not a colour.
#[no_mangle]
pub extern "C" fn wc_css_color(ptr: *const u8, len: usize) -> i32 {
    if ptr.is_null() || len == 0 {
        return -1;
    }
    let raw = unsafe { core::slice::from_raw_parts(ptr, len) };
    let b = trim(raw);
    if b.is_empty() {
        return -1;
    }
    if at(b, 0) == b'#' {
        let n = b.len() - 1;
        if n == 3 {
            let r = hex_val(at(b, 1));
            let g = hex_val(at(b, 2));
            let bl = hex_val(at(b, 3));
            if r < 0 || g < 0 || bl < 0 {
                return -1;
            }
            return (r * 17) * 65536 + (g * 17) * 256 + (bl * 17);
        }
        if n == 6 {
            let mut v = 0i32;
            let mut i = 0usize;
            while i < 6 {
                let h = hex_val(at(b, i + 1));
                if h < 0 {
                    return -1;
                }
                v = v * 16 + h;
                i += 1;
            }
            return v;
        }
        return -1;
    }
    if b.len() > 4 && eq_ci(part(b, 0, 3), b"rgb") {
        let mut i = 3usize;
        if i >= b.len() || (at(b, i) != b'(' && at(b, i) != b' ') {
            return -1;
        }
        while i < b.len() && at(b, i) != b'(' {
            i += 1;
        }
        if i >= b.len() {
            return -1;
        }
        i += 1;
        let mut vals = [0i32; 3];
        let mut vi = 0usize;
        while vi < 3 {
            while i < b.len() && (at(b, i) == b' ' || at(b, i) == b',') {
                i += 1;
            }
            let mut v = 0i32;
            let mut digits = 0;
            while i < b.len() && at(b, i) >= b'0' && at(b, i) <= b'9' {
                v = v * 10 + (at(b, i) - b'0') as i32;
                digits += 1;
                i += 1;
            }
            if digits == 0 {
                return -1;
            }
            if v > 255 {
                v = 255;
            }
            vals[vi] = v;
            vi += 1;
        }
        return vals[0] * 65536 + vals[1] * 256 + vals[2];
    }
    if eq_ci(b, b"black") {
        return 0x000000;
    }
    if eq_ci(b, b"white") {
        return 0xFFFFFF;
    }
    if eq_ci(b, b"red") {
        return 0xD13438;
    }
    if eq_ci(b, b"green") {
        return 0x107C10;
    }
    if eq_ci(b, b"blue") {
        return 0x0078D4;
    }
    if eq_ci(b, b"gray") || eq_ci(b, b"grey") {
        return 0x808080;
    }
    if eq_ci(b, b"silver") {
        return 0xC0C0C0;
    }
    if eq_ci(b, b"yellow") {
        return 0xFFD700;
    }
    if eq_ci(b, b"orange") {
        return 0xF7630C;
    }
    if eq_ci(b, b"purple") {
        return 0x714CB0;
    }
    if eq_ci(b, b"teal") {
        return 0x008080;
    }
    if eq_ci(b, b"navy") {
        return 0x000080;
    }
    -1
}

fn decl_find(b: &[u8], prop: &[u8], out: &mut [u8; 96]) -> Option<usize> {
    // Walk `name: value;` declarations; the last matching one wins.
    let mut found: Option<(usize, usize)> = None;
    let mut i = 0usize;
    while i < b.len() {
        let start = i;
        while i < b.len() && at(b, i) != b';' {
            i += 1;
        }
        let decl = part(b, start, i);
        if i < b.len() {
            i += 1;
        }
        let mut c = 0usize;
        while c < decl.len() && at(decl, c) != b':' {
            c += 1;
        }
        if c >= decl.len() {
            continue;
        }
        if !eq_ci(trim(part(decl, 0, c)), prop) {
            continue;
        }
        let v = trim(part(decl, c + 1, decl.len()));
        if v.len() < out.len() {
            found = Some((v.as_ptr() as usize, v.len()));
        }
    }
    if let Some((p, n)) = found {
        let v = unsafe { core::slice::from_raw_parts(p as *const u8, n) };
        let mut k = 0usize;
        while k < n {
            unsafe { *out.get_unchecked_mut(k) = at(v, k) };
            k += 1;
        }
        unsafe { *out.get_unchecked_mut(n) = 0 };
        Some(n)
    } else {
        None
    }
}

/// Look up one property in a CSS declaration block (`color: #fff; ...`).
/// Returns 1 and NUL-terminated value in out, or 0 when absent.
#[no_mangle]
pub extern "C" fn wc_css_decl(
    ptr: *const u8,
    len: usize,
    prop: *const u8,
    out: *mut u8,
    cap: usize,
) -> i32 {
    if ptr.is_null() || prop.is_null() || out.is_null() || cap == 0 {
        return 0;
    }
    let b = unsafe { core::slice::from_raw_parts(ptr, len) };
    let p = c_slice(prop);
    let mut tmp = [0u8; 96];
    match decl_find(b, p, &mut tmp) {
        Some(n) => {
            let mut k = 0usize;
            while k <= n && k + 1 < cap {
                unsafe { *out.add(k) = *tmp.get_unchecked(k) };
                k += 1;
            }
            if k <= n {
                unsafe { *out.add(cap - 1) = 0 };
            }
            1
        }
        None => 0,
    }
}

fn class_has(cls: &[u8], name: &[u8]) -> bool {
    let mut i = 0usize;
    while i < cls.len() {
        while i < cls.len() && (at(cls, i) == b' ' || at(cls, i) == b'\t') {
            i += 1;
        }
        let s = i;
        while i < cls.len() && at(cls, i) != b' ' && at(cls, i) != b'\t' {
            i += 1;
        }
        if i > s && eq_ci(part(cls, s, i), name) {
            return true;
        }
    }
    false
}

fn selector_match(sel_raw: &[u8], tag: &[u8], cls: &[u8], id: &[u8]) -> bool {
    if sel_raw.is_empty() {
        return false;
    }
    if eq_ci(sel_raw, b"*") {
        return true;
    }
    // Ignore descendant combinators: the last compound selector decides.
    let mut start = 0usize;
    let mut last_ws = 0usize;
    let mut had_ws = false;
    let mut i = 0usize;
    while i < sel_raw.len() {
        if at(sel_raw, i) == b' ' || at(sel_raw, i) == b'\t' {
            if !had_ws {
                last_ws = i;
                had_ws = true;
            }
        } else {
            if had_ws {
                start = last_ws + 1;
                had_ws = false;
            }
        }
        i += 1;
    }
    if had_ws {
        start = last_ws + 1;
    }
    let sel = trim(part(sel_raw, start, sel_raw.len()));
    if sel.is_empty() {
        return false;
    }
    let mut j = 0usize;
    let mut want_tag: &[u8] = part(sel, 0, 0);
    let mut any = false;
    while j < sel.len() {
        let c = at(sel, j);
        if c == b':' || c == b'[' {
            break; // ignore pseudo-classes and attributes
        }
        if c == b'.' || c == b'#' {
            let s = j + 1;
            let mut e = s;
            while e < sel.len() && at(sel, e) != b'.' && at(sel, e) != b'#' && at(sel, e) != b':' && at(sel, e) != b'[' {
                e += 1;
            }
            let name = part(sel, s, e);
            if name.is_empty() {
                return false;
            }
            if c == b'.' {
                if !class_has(cls, name) {
                    return false;
                }
            } else if !eq_ci(id, name) {
                return false;
            }
            any = true;
            j = e;
        } else {
            let s = j;
            let mut e = s;
            while e < sel.len() && at(sel, e) != b'.' && at(sel, e) != b'#' && at(sel, e) != b':' && at(sel, e) != b'[' {
                e += 1;
            }
            want_tag = part(sel, s, e);
            j = e;
        }
    }
    if !want_tag.is_empty() && !eq_ci(want_tag, b"*") {
        if !eq_ci(tag, want_tag) {
            return false;
        }
        any = true;
    }
    any || sel.len() > 0
}

/// Walk a stylesheet and return the value of `prop` from the last rule whose
/// selector matches tag/class/id. Returns 1 and NUL-terminated value, or 0.
#[no_mangle]
pub extern "C" fn wc_css_match(
    css: *const u8,
    css_len: usize,
    tag: *const u8,
    cls: *const u8,
    id: *const u8,
    prop: *const u8,
    out: *mut u8,
    cap: usize,
) -> i32 {
    if css.is_null() || prop.is_null() || out.is_null() || cap == 0 {
        return 0;
    }
    let b = unsafe { core::slice::from_raw_parts(css, css_len) };
    let t = c_slice(tag);
    let c = c_slice(cls);
    let d = c_slice(id);
    let p = c_slice(prop);
    let mut i = 0usize;
    let mut got = false;
    let mut tmp = [0u8; 96];
    while i < b.len() {
        // Skip whitespace and comments.
        while i < b.len() && (at(b, i) == b' ' || at(b, i) == b'\t' || at(b, i) == b'\r' || at(b, i) == b'\n') {
            i += 1;
        }
        if i + 1 < b.len() && at(b, i) == b'/' && at(b, i + 1) == b'*' {
            i += 2;
            while i + 1 < b.len() && !(at(b, i) == b'*' && at(b, i + 1) == b'/') {
                i += 1;
            }
            i = if i + 1 < b.len() { i + 2 } else { b.len() };
            continue;
        }
        if i >= b.len() {
            break;
        }
        let sstart = i;
        while i < b.len() && at(b, i) != b'{' && at(b, i) != b'}' {
            i += 1;
        }
        if i >= b.len() {
            break;
        }
        if at(b, i) == b'}' {
            i += 1;
            continue;
        }
        let sel_all = trim(part(b, sstart, i));
        i += 1; // skip {
        let bstart = i;
        while i < b.len() && at(b, i) != b'}' {
            i += 1;
        }
        let body = part(b, bstart, i);
        if i < b.len() {
            i += 1;
        }
        // Split the selector list on commas.
        let mut matched = false;
        let mut ss = 0usize;
        let mut si = 0usize;
        while si <= sel_all.len() {
            if si == sel_all.len() || at(sel_all, si) == b',' {
                if selector_match(trim(part(sel_all, ss, si)), t, c, d) {
                    matched = true;
                }
                ss = si + 1;
            }
            si += 1;
        }
        if matched {
            if decl_find(body, p, &mut tmp).is_some() {
                got = true;
            }
        }
    }
    if !got {
        return 0;
    }
    let mut k = 0usize;
    while k < tmp.len() && unsafe { *tmp.get_unchecked(k) } != 0 {
        if k + 1 >= cap {
            break;
        }
        unsafe { *out.add(k) = *tmp.get_unchecked(k) };
        k += 1;
    }
    unsafe { *out.add(k) = 0 };
    1
}

fn utf8_put(cp: u32, out: &mut [u8], n: &mut usize, cap: usize) {
    let need = if cp < 0x80 { 1 } else if cp < 0x800 { 2 } else { 3 };
    if *n + need >= cap {
        return;
    }
    if need == 1 {
        unsafe { *out.get_unchecked_mut(*n) = cp as u8 };
        *n += 1;
    } else if need == 2 {
        unsafe {
            *out.get_unchecked_mut(*n) = (0xC0 | (cp >> 6)) as u8;
            *out.get_unchecked_mut(*n + 1) = (0x80 | (cp & 0x3F)) as u8;
        }
        *n += 2;
    } else {
        unsafe {
            *out.get_unchecked_mut(*n) = (0xE0 | (cp >> 12)) as u8;
            *out.get_unchecked_mut(*n + 1) = (0x80 | ((cp >> 6) & 0x3F)) as u8;
            *out.get_unchecked_mut(*n + 2) = (0x80 | (cp & 0x3F)) as u8;
        }
        *n += 3;
    }
}

/// Decode HTML character references in a text slice. Writes a NUL-terminated
/// UTF-8 result and returns its length, or -1 if it does not fit.
#[no_mangle]
pub extern "C" fn wc_html_decode(ptr: *const u8, len: usize, out: *mut u8, cap: usize) -> i32 {
    if ptr.is_null() || out.is_null() || cap == 0 {
        return -1;
    }
    let b = unsafe { core::slice::from_raw_parts(ptr, len) };
    let mut tmp = [0u8; 1024];
    let lim = if cap < tmp.len() { cap } else { tmp.len() };
    let mut n = 0usize;
    let mut i = 0usize;
    while i < b.len() {
        let c = at(b, i);
        if c == b'&' {
            let mut e = i + 1;
            while e < b.len() && e < i + 12 && at(b, e) != b';' {
                e += 1;
            }
            if e < b.len() && at(b, e) == b';' {
                let ent = part(b, i + 1, e);
                if ent == b"amp" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b'&' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent == b"lt" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b'<' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent == b"gt" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b'>' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent == b"quot" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b'"' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent == b"apos" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b'\'' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent == b"nbsp" {
                    if n + 1 < lim { unsafe { *tmp.get_unchecked_mut(n) = b' ' }; n += 1; }
                    i = e + 1;
                    continue;
                }
                if ent.len() >= 2 && at(ent, 0) == b'#' {
                    let mut cp = 0u32;
                    let mut k = 1usize;
                    let mut ok = true;
                    if at(ent, 1) == b'x' || at(ent, 1) == b'X' {
                        k = 2;
                        while k < ent.len() {
                            let h = hex_val(at(ent, k));
                            if h < 0 { ok = false; break; }
                            cp = cp * 16 + h as u32;
                            k += 1;
                        }
                    } else {
                        while k < ent.len() {
                            let ch = at(ent, k);
                            if ch < b'0' || ch > b'9' { ok = false; break; }
                            cp = cp * 10 + (ch - b'0') as u32;
                            k += 1;
                        }
                    }
                    if ok && cp > 0 && cp <= 0xFFFF {
                        utf8_put(cp, &mut tmp, &mut n, lim);
                        i = e + 1;
                        continue;
                    }
                }
            }
        }
        if n + 1 >= lim {
            return -1;
        }
        unsafe { *tmp.get_unchecked_mut(n) = c };
        n += 1;
        i += 1;
    }
    if n >= cap {
        return -1;
    }
    let mut k = 0usize;
    while k < n {
        unsafe { *out.add(k) = *tmp.get_unchecked(k) };
        k += 1;
    }
    unsafe { *out.add(n) = 0 };
    n as i32
}

#[cfg(test)]
mod tests {
    use super::*;

    fn color(s: &str) -> i32 {
        wc_css_color(s.as_ptr(), s.len())
    }

    #[test]
    fn colours() {
        assert_eq!(color("#0078d4"), 0x0078D4);
        assert_eq!(color("#abc"), 0xAABBCC);
        assert_eq!(color(" rgb(255, 128, 0) "), 0xFF8000);
        assert_eq!(color("white"), 0xFFFFFF);
        assert_eq!(color("nope"), -1);
        assert_eq!(color("#12"), -1);
    }

    #[test]
    fn declarations() {
        let d = b"color: #fff; background-color: #0078d4 ; font-size: 14px";
        let mut out = [0u8; 64];
        assert_eq!(wc_css_decl(d.as_ptr(), d.len(), b"background-color\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..7], b"#0078d4");
        assert_eq!(wc_css_decl(d.as_ptr(), d.len(), b"font-size\0".as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..4], b"14px");
        assert_eq!(wc_css_decl(d.as_ptr(), d.len(), b"margin\0".as_ptr(), out.as_mut_ptr(), out.len()), 0);
    }

    #[test]
    fn rules_match() {
        let css = b"/* x */ body { color: #111; } .card { background: #fff; color: #222; } h1, .title { color: #0078d4; } #main .card { color: #333; }";
        let mut out = [0u8; 48];
        let prop = b"color\0";
        let none = b"\0";
        assert_eq!(wc_css_match(css.as_ptr(), css.len(), b"body\0".as_ptr(), none.as_ptr(), none.as_ptr(), prop.as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..4], b"#111");
        assert_eq!(wc_css_match(css.as_ptr(), css.len(), b"div\0".as_ptr(), b"card\0".as_ptr(), none.as_ptr(), prop.as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..4], b"#333");
        assert_eq!(wc_css_match(css.as_ptr(), css.len(), b"h1\0".as_ptr(), none.as_ptr(), none.as_ptr(), prop.as_ptr(), out.as_mut_ptr(), out.len()), 1);
        assert_eq!(&out[..7], b"#0078d4");
        assert_eq!(wc_css_match(css.as_ptr(), css.len(), b"p\0".as_ptr(), none.as_ptr(), none.as_ptr(), prop.as_ptr(), out.as_mut_ptr(), out.len()), 0);
    }

    #[test]
    fn html_entities() {
        let mut out = [0u8; 64];
        let s = b"a &amp; b &lt;c&gt; &#65;";
        let n = wc_html_decode(s.as_ptr(), s.len(), out.as_mut_ptr(), out.len());
        assert_eq!(n, 11);
        assert_eq!(&out[..11], b"a & b <c> A");
    }
}
