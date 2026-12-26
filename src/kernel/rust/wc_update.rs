//! wc_update — Rust no_std verifier for WindClone staged update packages.
//!
//! A package is `WCUPD1\n` + `version=<ver>\n` + `sha256=<64 hex>\n` +
//! `length=<bytes>\n\n` + payload. This module parses that header, validates
//! the version and payload bounds, computes SHA-256 over the payload and
//! compares it with the declared digest. `src/kernel/update.c` calls
//! `wc_upd_verify()` from `update_verify_package()`; both the Update page and
//! the boot-time staged-package apply path use it.
//!
//! Compiled into the kernel as a module of the wc_text crate (one panic
//! handler per kernel image); `make test-rust` also runs this file with the
//! hosted test harness. Indexing uses checked helper bounds in tests and
//! get_unchecked only after explicit length checks in kernel code, so the
//! no_std object links without libcore panic/bcmp symbols.
//!
//! SPDX-License-Identifier: MIT

pub const VERIFY_OK: i32 = 0;
pub const VERIFY_FORMAT: i32 = -1;
pub const VERIFY_LENGTH: i32 = -2;
pub const VERIFY_HASH: i32 = -3;

const K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

#[inline(always)]
fn at(b: &[u8], i: usize) -> u8 {
    // SAFETY: every caller keeps i inside b.len() by construction/checks.
    unsafe { *b.get_unchecked(i) }
}

#[inline(always)]
fn at_mut(b: &mut [u8], i: usize) -> &mut u8 {
    // SAFETY: same contract as at().
    unsafe { b.get_unchecked_mut(i) }
}

#[inline(always)]
fn range(b: &[u8], start: usize, end: usize) -> &[u8] {
    // SAFETY: every caller checked start <= end <= b.len().
    unsafe { b.get_unchecked(start..end) }
}

/* SHA-256 round function over one 64-byte block; block must hold 64 bytes. */
fn compress(h: &mut [u32; 8], block: &[u8]) {
    let mut w = [0u32; 64];
    let mut i = 0usize;
    while i < 16 {
        let v = ((at(block, i * 4) as u32) << 24)
            | ((at(block, i * 4 + 1) as u32) << 16)
            | ((at(block, i * 4 + 2) as u32) << 8)
            | (at(block, i * 4 + 3) as u32);
        // SAFETY: i < 16 < 64.
        unsafe { *w.get_unchecked_mut(i) = v };
        i += 1;
    }
    while i < 64 {
        // SAFETY: i in 16..64, so i-16, i-15, i-7, i-2 are in range.
        let (w15, w2, w16, w7) = unsafe {
            (
                *w.get_unchecked(i - 15),
                *w.get_unchecked(i - 2),
                *w.get_unchecked(i - 16),
                *w.get_unchecked(i - 7),
            )
        };
        let s0 = w15.rotate_right(7) ^ w15.rotate_right(18) ^ (w15 >> 3);
        let s1 = w2.rotate_right(17) ^ w2.rotate_right(19) ^ (w2 >> 10);
        let v = w16.wrapping_add(s0).wrapping_add(w7).wrapping_add(s1);
        // SAFETY: i < 64.
        unsafe { *w.get_unchecked_mut(i) = v };
        i += 1;
    }
    let mut a = h[0];
    let mut b = h[1];
    let mut c = h[2];
    let mut d = h[3];
    let mut e = h[4];
    let mut f = h[5];
    let mut g = h[6];
    let mut hh = h[7];
    let mut i = 0usize;
    while i < 64 {
        // SAFETY: i < 64.
        let (wi, ki) = unsafe { (*w.get_unchecked(i), *K.get_unchecked(i)) };
        let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
        let ch = (e & f) ^ ((!e) & g);
        let temp1 = hh
            .wrapping_add(s1)
            .wrapping_add(ch)
            .wrapping_add(ki)
            .wrapping_add(wi);
        let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
        let maj = (a & b) ^ (a & c) ^ (b & c);
        let temp2 = s0.wrapping_add(maj);
        hh = g;
        g = f;
        f = e;
        e = d.wrapping_add(temp1);
        d = c;
        c = b;
        b = a;
        a = temp1.wrapping_add(temp2);
        i += 1;
    }
    h[0] = h[0].wrapping_add(a);
    h[1] = h[1].wrapping_add(b);
    h[2] = h[2].wrapping_add(c);
    h[3] = h[3].wrapping_add(d);
    h[4] = h[4].wrapping_add(e);
    h[5] = h[5].wrapping_add(f);
    h[6] = h[6].wrapping_add(g);
    h[7] = h[7].wrapping_add(hh);
}

/// SHA-256 of a byte slice (FIPS 180-4, no allocation).
pub fn sha256(data: &[u8]) -> [u8; 32] {
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];
    let bitlen = (data.len() as u64).wrapping_mul(8);
    let mut pos = 0usize;
    while pos + 64 <= data.len() {
        compress(&mut h, range(data, pos, pos + 64));
        pos += 64;
    }
    let rem = data.len() - pos;
    let mut tail = [0u8; 128];
    let mut i = 0usize;
    while i < rem {
        *at_mut(&mut tail, i) = at(data, pos + i);
        i += 1;
    }
    *at_mut(&mut tail, rem) = 0x80;
    let mut tlen = rem + 1;
    if tlen > 56 {
        while tlen < 120 {
            *at_mut(&mut tail, tlen) = 0;
            tlen += 1;
        }
        let bits = bitlen.to_be_bytes();
        let mut k = 0usize;
        while k < 8 {
            *at_mut(&mut tail, 120 + k) = bits[k];
            k += 1;
        }
        compress(&mut h, range(&tail, 0, 64));
        compress(&mut h, range(&tail, 64, 128));
    } else {
        while tlen < 56 {
            *at_mut(&mut tail, tlen) = 0;
            tlen += 1;
        }
        let bits = bitlen.to_be_bytes();
        let mut k = 0usize;
        while k < 8 {
            *at_mut(&mut tail, 56 + k) = bits[k];
            k += 1;
        }
        compress(&mut h, range(&tail, 0, 64));
    }
    let mut out = [0u8; 32];
    let mut k = 0usize;
    while k < 8 {
        let b = h[k].to_be_bytes();
        *at_mut(&mut out, k * 4) = b[0];
        *at_mut(&mut out, k * 4 + 1) = b[1];
        *at_mut(&mut out, k * 4 + 2) = b[2];
        *at_mut(&mut out, k * 4 + 3) = b[3];
        k += 1;
    }
    out
}

/// Version rule shared with sysinfo.c: non-empty, only digits and '.', at
/// least one digit, at most 20 bytes.
pub fn version_valid(v: &[u8]) -> bool {
    if v.is_empty() || v.len() > 20 {
        return false;
    }
    let mut digits = 0usize;
    let mut i = 0usize;
    while i < v.len() {
        let c = at(v, i);
        if c >= b'0' && c <= b'9' {
            digits += 1;
        } else if c != b'.' {
            return false;
        }
        i += 1;
    }
    digits > 0
}

fn next_line(buf: &[u8], pos: &mut usize, line: &mut [u8; 160]) -> Option<usize> {
    if *pos >= buf.len() {
        return None;
    }
    let mut n = 0usize;
    while *pos < buf.len() && at(buf, *pos) != b'\n' && n < 159 {
        *at_mut(line, n) = at(buf, *pos);
        n += 1;
        *pos += 1;
    }
    if *pos < buf.len() && at(buf, *pos) == b'\n' {
        *pos += 1;
    }
    if n > 0 && at(line, n - 1) == b'\r' {
        n -= 1;
    }
    Some(n)
}

fn eq_bytes(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut i = 0usize;
    while i < a.len() {
        if at(a, i) != at(b, i) {
            return false;
        }
        i += 1;
    }
    true
}

fn starts_with(line: &[u8], prefix: &[u8]) -> bool {
    line.len() >= prefix.len() && eq_bytes(range(line, 0, prefix.len()), prefix)
}

/// Parse and verify a package buffer. On success returns VERIFY_OK and fills
/// version (NUL-terminated, truncated to cap-1), payload offset and length.
pub fn verify_package(
    buf: &[u8],
    ver_out: &mut [u8],
    payload_off: &mut i32,
    payload_len: &mut i32,
) -> i32 {
    if buf.len() < 16 || ver_out.len() < 2 {
        return VERIFY_FORMAT;
    }
    let mut pos = 0usize;
    let mut line = [0u8; 160];
    let n = match next_line(buf, &mut pos, &mut line) {
        Some(n) => n,
        None => return VERIFY_FORMAT,
    };
    if !eq_bytes(range(&line, 0, n), b"WCUPD1") {
        return VERIFY_FORMAT;
    }

    let mut ver = [0u8; 24];
    let mut ver_len = 0usize;
    let mut sha = [0u8; 72];
    let mut sha_len = 0usize;
    let mut plen: i32 = -1;
    loop {
        let n = match next_line(buf, &mut pos, &mut line) {
            Some(n) => n,
            None => break,
        };
        if n == 0 {
            break;
        }
        let l = range(&line, 0, n);
        if starts_with(l, b"version=") {
            let src = range(l, 8, l.len());
            let mut i = 0usize;
            while i < src.len() && i < 23 {
                *at_mut(&mut ver, i) = at(src, i);
                i += 1;
            }
            ver_len = i;
        } else if starts_with(l, b"sha256=") {
            let src = range(l, 7, l.len());
            let mut i = 0usize;
            while i < src.len() && i < 71 {
                *at_mut(&mut sha, i) = at(src, i);
                i += 1;
            }
            sha_len = i;
        } else if starts_with(l, b"length=") {
            let src = range(l, 7, l.len());
            let mut v: i32 = 0;
            let mut ok = !src.is_empty();
            let mut i = 0usize;
            while ok && i < src.len() {
                let c = at(src, i);
                if c >= b'0' && c <= b'9' {
                    v = match v
                        .checked_mul(10)
                        .and_then(|x| x.checked_add((c - b'0') as i32))
                    {
                        Some(x) => x,
                        None => {
                            ok = false;
                            0
                        }
                    };
                } else {
                    ok = false;
                }
                i += 1;
            }
            plen = if ok { v } else { -1 };
        }
    }
    if !version_valid(range(&ver, 0, ver_len)) || plen < 0 {
        return VERIFY_FORMAT;
    }
    let plen_usize = plen as usize;
    if plen == 0 || pos + plen_usize > buf.len() {
        return VERIFY_LENGTH;
    }
    let digest = sha256(range(buf, pos, pos + plen_usize));
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut got = [0u8; 64];
    let mut i = 0usize;
    while i < 32 {
        let d = at(&digest, i);
        *at_mut(&mut got, i * 2) = at(HEX, (d >> 4) as usize);
        *at_mut(&mut got, i * 2 + 1) = at(HEX, (d & 15) as usize);
        i += 1;
    }
    if sha_len != 64 || !eq_bytes(range(&sha, 0, 64), &got) {
        return VERIFY_HASH;
    }

    let mut i = 0usize;
    while i < ver_len && i + 1 < ver_out.len() {
        *at_mut(ver_out, i) = at(&ver, i);
        i += 1;
    }
    *at_mut(ver_out, i) = 0;
    *payload_off = pos as i32;
    *payload_len = plen;
    VERIFY_OK
}

/// C ABI used by src/kernel/update.c. `payload_off` and `payload_len` may be
/// null; `ver_out` must hold `ver_cap` writable bytes.
#[no_mangle]
pub extern "C" fn wc_upd_verify(
    buf: *const u8,
    len: i32,
    ver_out: *mut u8,
    ver_cap: i32,
    payload_off: *mut i32,
    payload_len: *mut i32,
) -> i32 {
    if buf.is_null() || len <= 0 || ver_out.is_null() || ver_cap < 2 {
        return VERIFY_FORMAT;
    }
    // SAFETY: the caller (update.c or the FFI test) promises `buf` holds
    // `len` readable bytes and `ver_out` holds `ver_cap` writable bytes.
    let data = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let vout = unsafe { core::slice::from_raw_parts_mut(ver_out, ver_cap as usize) };
    let mut off: i32 = 0;
    let mut plen: i32 = 0;
    let rc = verify_package(data, vout, &mut off, &mut plen);
    if rc == VERIFY_OK {
        if !payload_off.is_null() {
            unsafe { *payload_off = off };
        }
        if !payload_len.is_null() {
            unsafe { *payload_len = plen };
        }
    }
    rc
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hex(bytes: &[u8]) -> [u8; 64] {
        const H: &[u8; 16] = b"0123456789abcdef";
        let mut out = [0u8; 64];
        let mut i = 0usize;
        while i < 32 && i < bytes.len() {
            out[i * 2] = H[(bytes[i] >> 4) as usize];
            out[i * 2 + 1] = H[(bytes[i] & 15) as usize];
            i += 1;
        }
        out
    }

    fn make_pkg(ver: &str, payload: &[u8]) -> Vec<u8> {
        let d = sha256(payload);
        let h = hex(&d);
        let mut s = Vec::new();
        s.extend_from_slice(b"WCUPD1\n");
        s.extend_from_slice(b"version=");
        s.extend_from_slice(ver.as_bytes());
        s.extend_from_slice(b"\nsha256=");
        s.extend_from_slice(&h);
        s.extend_from_slice(b"\nlength=");
        s.extend_from_slice(payload.len().to_string().as_bytes());
        s.extend_from_slice(b"\n\n");
        s.extend_from_slice(payload);
        s
    }

    fn run(pkg: &[u8]) -> (i32, String, i32, i32) {
        let mut ver = [0u8; 32];
        let mut off = -1;
        let mut len = -1;
        let rc = verify_package(pkg, &mut ver, &mut off, &mut len);
        let end = ver.iter().position(|&c| c == 0).unwrap_or(ver.len());
        (
            rc,
            String::from_utf8_lossy(&ver[..end]).into_owned(),
            off,
            len,
        )
    }

    #[test]
    fn sha256_vectors() {
        assert_eq!(
            hex(&sha256(b"abc")),
            *b"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
        assert_eq!(
            hex(&sha256(b"")),
            *b"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );
        assert_eq!(
            hex(&sha256(b"x")),
            *b"2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881"
        );
        // 56 bytes: padding takes the two-block branch.
        assert_eq!(
            hex(&sha256(b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
            *b"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
        );
        let long = vec![b'a'; 1000];
        assert_eq!(
            hex(&sha256(&long)),
            *b"41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"
        );
    }

    #[test]
    fn accepts_valid_package() {
        let payload = b"ustar payload bytes";
        let pkg = make_pkg("0.1.999", payload);
        let (rc, ver, off, len) = run(&pkg);
        assert_eq!(rc, VERIFY_OK);
        assert_eq!(ver, "0.1.999");
        assert_eq!(len, payload.len() as i32);
        assert_eq!(&pkg[off as usize..off as usize + len as usize], payload);
    }

    #[test]
    fn rejects_bad_header_and_version() {
        let payload = b"x";
        let mut pkg = make_pkg("0.1.999", payload);
        pkg[0] = b'X';
        assert_eq!(run(&pkg).0, VERIFY_FORMAT);
        let badver = make_pkg("0.1.x", payload);
        assert_eq!(run(&badver).0, VERIFY_FORMAT);
        let longver = make_pkg("1.2.3.4.5.6.7.8.9.10.11", payload);
        assert_eq!(run(&longver).0, VERIFY_FORMAT);
        let nolength = b"WCUPD1\nversion=0.1.1\nsha256=0000000000000000000000000000000000000000000000000000000000000000\n\nx";
        assert_eq!(run(nolength).0, VERIFY_FORMAT);
    }

    #[test]
    fn rejects_length_and_hash_mismatch() {
        let payload = b"hello";
        let pkg = make_pkg("0.2.0", payload);
        let long = b"WCUPD1\nversion=0.2.0\nsha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824\nlength=100\n\nhello";
        assert_eq!(run(long).0, VERIFY_LENGTH);
        let zero = b"WCUPD1\nversion=0.2.0\nsha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824\nlength=0\n\nhello";
        assert_eq!(run(zero).0, VERIFY_LENGTH);
        let mut bad = pkg.clone();
        let last = bad.len() - 1;
        bad[last] ^= 1;
        assert_eq!(run(&bad).0, VERIFY_HASH);
        let badsha = b"WCUPD1\nversion=0.2.0\nsha256=0000000000000000000000000000000000000000000000000000000000000000\nlength=5\n\nhello";
        assert_eq!(run(badsha).0, VERIFY_HASH);
    }

    #[test]
    fn handles_crlf_and_c_abi() {
        let pkg = b"WCUPD1\r\nversion=1.0\r\nsha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\r\nlength=3\r\n\r\nabc";
        let mut ver = [0u8; 8];
        let mut off = 0i32;
        let mut len = 0i32;
        let rc = wc_upd_verify(
            pkg.as_ptr(),
            pkg.len() as i32,
            ver.as_mut_ptr(),
            ver.len() as i32,
            &mut off,
            &mut len,
        );
        assert_eq!(rc, VERIFY_OK);
        assert_eq!(&ver[..4], b"1.0\0");
        assert_eq!((off, len), (106, 3));
        let rc2 = wc_upd_verify(
            pkg.as_ptr(),
            pkg.len() as i32,
            ver.as_mut_ptr(),
            8,
            core::ptr::null_mut(),
            core::ptr::null_mut(),
        );
        assert_eq!(rc2, VERIFY_OK);
        let rc3 = wc_upd_verify(core::ptr::null(), 0, ver.as_mut_ptr(), 8, &mut off, &mut len);
        assert_eq!(rc3, VERIFY_FORMAT);
    }
}
