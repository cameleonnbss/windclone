/* WindClone — C side of the Rust wc_text module.
 *
 * Compiled by the normal kernel rule; rust/wc_text.rs produces build/wc_text.o
 * (rustc --emit=obj) and both objects go into build/kernel.elf. The panic
 * handler Rust requires lives here so a bug in the module reports through
 * the kernel's own serial/panic path instead of spinning silently.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "rust_text.h"
#include "serial.h"
#include "kassert.h"

/* Exported by rust/wc_text.rs with #[no_mangle] pub extern "C". */
extern int wc_utf8_is_valid(const uint8_t *ptr, size_t len);
extern size_t wc_utf8_codepoints(const uint8_t *ptr, size_t len);

/* Rust's #[panic_handler] calls this. It must not return. */
__attribute__((noreturn)) void wc_rust_panic(void)
{
    serial_write("rust: panic in wc_text module\n");
    panic("rust: wc_text module panicked");
    for (;;) { }
}

int rust_utf8_is_valid(const unsigned char *buf, int len)
{
    if (len <= 0)
        return 1;
    if (buf == NULL)
        return 0;
    return wc_utf8_is_valid(buf, (size_t)len) ? 1 : 0;
}

int rust_utf8_codepoints(const unsigned char *buf, int len)
{
    if (len <= 0)
        return 0;
    if (buf == NULL)
        return -1;
    size_t n = wc_utf8_codepoints(buf, (size_t)len);
    if (n == (size_t)-1 || n > 0x7FFFFFFFu)
        return -1;
    return (int)n;
}

static void rcheck(const char *name, const unsigned char *s, int n,
                   int want_valid, int want_cps)
{
    int valid = rust_utf8_is_valid(s, n);
    int cps = valid ? rust_utf8_codepoints(s, n) : -1;
    if (valid != want_valid || (want_valid && cps != want_cps)) {
        serial_write("rust: selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_text selftest failed");
    }
}

void rust_text_selftest(void)
{
    static const unsigned char cafe[] = { 'c', 'a', 'f', 0xC3, 0xA9 };
    static const unsigned char emoji[] = { 0xF0, 0x9F, 0x98, 0x80 };
    static const unsigned char trunc[] = { 0xE2, 0x82 };
    static const unsigned char overlong[] = { 0xC0, 0xAF };
    static const unsigned char surrogate[] = { 0xED, 0xA0, 0x80 };
    static const unsigned char toobig[] = { 0xF4, 0x90, 0x80, 0x80 };
    static const unsigned char badcont[] = { 'A', 0xC3, 0x28 };

    serial_write("rust: wc_text selftest (safe UTF-8 validation + codepoints)\n");
    rcheck("empty", (const unsigned char *)"", 0, 1, 0);
    rcheck("ascii", (const unsigned char *)"WindClone", 9, 1, 9);
    rcheck("cafe", cafe, 5, 1, 4);
    rcheck("emoji", emoji, 4, 1, 1);
    rcheck("truncated", trunc, 2, 0, 0);
    rcheck("overlong", overlong, 2, 0, 0);
    rcheck("surrogate", surrogate, 3, 0, 0);
    rcheck("above U+10FFFF", toobig, 4, 0, 0);
    rcheck("bad continuation", badcont, 3, 0, 0);
    serial_write("rust: valid cafe=4 emoji=1; rejected truncated, overlong, surrogate, >U+10FFFF, bad continuation\n");
    serial_write("step: rust ok (wc_text no_std module, UTF-8 validation shared with Notepad)\n");
}
