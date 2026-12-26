/* WindClone — C ABI to the Rust wc_text module.
 *
 * wc_text (src/kernel/rust/wc_text.rs) is a no_std, safe-code UTF-8 validator and
 * code-point counter linked straight into the kernel image. Notepad uses it
 * to decide UTF-8 vs Windows-1252 input; the boot self-test exercises both
 * entry points before userland starts.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RUST_TEXT_H
#define WINDCLONE_RUST_TEXT_H

/* 1 when buf[0..len) is well-formed UTF-8, 0 otherwise. len <= 0 is empty. */
int rust_utf8_is_valid(const unsigned char *buf, int len);

/* Number of code points, or -1 when the buffer is not valid UTF-8. */
int rust_utf8_codepoints(const unsigned char *buf, int len);

/* Boot self-test: prints markers and panics on a mismatch. */
void rust_text_selftest(void);

#endif
