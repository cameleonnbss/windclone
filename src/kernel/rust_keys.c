/* WindClone — C ABI to the Rust wc_keys keyboard layout/CSI service.
 *
 * wc_keys (rust/wc_keys.rs) is a no_std Rust module linked into the kernel
 * through the wc_text crate. The IRQ1 decoder in keyboard.c calls it for
 * US/AZERTY character translation (Shift/Caps/Ctrl) and for the xterm CSI
 * sequences of arrows/Home/End/Delete/PageUp/PageDown.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "rust_keys.h"
#include "serial.h"
#include "kassert.h"

/* Exported by rust/wc_keys.rs with #[no_mangle] pub extern "C". */
extern int wc_kbd_char(uint32_t sc, int layout, int shift, int caps, int ctrl);
extern unsigned long wc_kbd_csi(uint32_t base, uint32_t mods, uint8_t *out,
                                unsigned long cap);

int rust_kbd_char(unsigned sc, int layout, int shift, int caps, int ctrl)
{
    return wc_kbd_char(sc, layout, shift, caps, ctrl);
}

int rust_kbd_csi(unsigned base, unsigned mods, char *out, int cap)
{
    if (out == 0 || cap <= 0)
        return 0;
    return (int)wc_kbd_csi(base, mods, (uint8_t *)out, (unsigned long)cap);
}

static void ccheck(const char *name, long long got, long long want)
{
    if (got != want) {
        serial_write("rust: wc_keys selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_keys selftest failed");
    }
}

static void ccheck_seq(const char *name, unsigned base, unsigned mods,
                       const char *want, int want_len)
{
    char buf[16];
    int n = rust_kbd_csi(base, mods, buf, (int)sizeof buf);
    ccheck(name, n, want_len);
    for (int i = 0; i < want_len; i++)
        ccheck(name, (unsigned char)buf[i], (unsigned char)want[i]);
}

void rust_keys_selftest(void)
{
    serial_write("rust: wc_keys selftest (keyboard layout + CSI encoder)\n");
    ccheck("qwerty a", rust_kbd_char(0x1E, 0, 0, 0, 0), 'a');
    ccheck("qwerty shift a", rust_kbd_char(0x1E, 0, 1, 0, 0), 'A');
    ccheck("qwerty shift 1", rust_kbd_char(0x02, 0, 1, 0, 0), '!');
    ccheck("qwerty caps a", rust_kbd_char(0x1E, 0, 0, 1, 0), 'A');
    ccheck("qwerty ctrl a", rust_kbd_char(0x1E, 0, 0, 0, 1), 1);
    ccheck("qwerty ctrl z", rust_kbd_char(0x2C, 0, 0, 0, 1), RUST_KBD_UNDO);
    ccheck("qwerty ctrl y", rust_kbd_char(0x15, 0, 0, 0, 1), RUST_KBD_REDO);
    ccheck("azerty a", rust_kbd_char(0x10, 1, 0, 0, 0), 'a');
    ccheck("azerty z", rust_kbd_char(0x11, 1, 0, 0, 0), 'z');
    ccheck("azerty shift 1", rust_kbd_char(0x02, 1, 1, 0, 0), '1');
    ccheck("azerty shift a", rust_kbd_char(0x10, 1, 1, 0, 0), 'A');
    ccheck("azerty ctrl z", rust_kbd_char(0x11, 1, 0, 0, 1), RUST_KBD_UNDO);
    ccheck("unknown scancode", rust_kbd_char(0x44, 0, 0, 0, 0), 0);
    ccheck_seq("csi up", 0x48, 0, "\x1b[A", 3);
    ccheck_seq("csi up shift", 0x48, 1, "\x1b[1;2A", 6);
    ccheck_seq("csi delete", 0x53, 0, "\x1b[3~", 4);
    ccheck_seq("csi delete ctrl", 0x53, 4, "\x1b[3;5~", 6);
    ccheck_seq("csi home alt", 0x47, 2, "\x1b[1;3H", 6);
    ccheck_seq("csi pgup", 0x49, 0, "\x1b[5~", 4);
    ccheck_seq("csi unknown", 0x99, 0, "", 0);
    serial_write("rust: valid QWERTY/AZERTY/shift/caps/ctrl+Z/Y and CSI arrows/Delete/PgUp; rejected unknown scancode\n");
    serial_write("step: rust keys ok (wc_keys no_std keyboard layout + CSI encoder)\n");
}
