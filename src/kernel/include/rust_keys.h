/* WindClone — C ABI to the Rust wc_keys keyboard service. */
#ifndef WINDCLONE_RUST_KEYS_H
#define WINDCLONE_RUST_KEYS_H

#define RUST_KBD_NONE 0
#define RUST_KBD_UNDO (-2)
#define RUST_KBD_REDO (-3)

/* Translate a set-1 make scancode: byte, RUST_KBD_UNDO/REDO or NONE. */
int rust_kbd_char(unsigned sc, int layout, int shift, int caps, int ctrl);

/* Encode an extended key as an xterm CSI sequence; returns length or 0. */
int rust_kbd_csi(unsigned base, unsigned mods, char *out, int cap);

/* Boot self-test: prints markers and panics on a mismatch. */
void rust_keys_selftest(void);

#endif
