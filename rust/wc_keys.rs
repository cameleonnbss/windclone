//! wc_keys — PS/2 set-1 keyboard layout and CSI encoder for WindClone.
//!
//! Second Rust kernel component, on the hot IRQ1 decode path: the C keyboard
//! driver keeps controller plumbing, modifier state and desktop chords, while
//! the US/AZERTY character tables, Shift/Caps/Ctrl letter rules and the xterm
//! CSI sequences for extended keys live here as safe no_std Rust.
//!
//! Compiled into the kernel as a module of the wc_text crate (one panic
//! handler per kernel image); `make test-rust` also runs these functions
//! with the hosted test harness.
//!
//! SPDX-License-Identifier: MIT

/// No character produced (modifier, unknown scancode, or Ctrl+non-letter).
pub const NONE: i32 = 0;
/// Ctrl+Z: the desktop maps it to the Undo system event.
pub const UNDO: i32 = -2;
/// Ctrl+Y: the desktop maps it to the Redo system event.
pub const REDO: i32 = -3;

fn us_plain(sc: u8) -> u8 {
    match sc {
        0x01 => 27,
        0x02 => b'1', 0x03 => b'2', 0x04 => b'3', 0x05 => b'4',
        0x06 => b'5', 0x07 => b'6', 0x08 => b'7', 0x09 => b'8',
        0x0A => b'9', 0x0B => b'0', 0x0C => b'-', 0x0D => b'=',
        0x0E => 8, 0x0F => b'\t',
        0x10 => b'q', 0x11 => b'w', 0x12 => b'e', 0x13 => b'r',
        0x14 => b't', 0x15 => b'y', 0x16 => b'u', 0x17 => b'i',
        0x18 => b'o', 0x19 => b'p', 0x1A => b'[', 0x1B => b']',
        0x1C => b'\n',
        0x1E => b'a', 0x1F => b's', 0x20 => b'd', 0x21 => b'f',
        0x22 => b'g', 0x23 => b'h', 0x24 => b'j', 0x25 => b'k',
        0x26 => b'l', 0x27 => b';', 0x28 => b'\'', 0x29 => b'`',
        0x2B => b'\\',
        0x2C => b'z', 0x2D => b'x', 0x2E => b'c', 0x2F => b'v',
        0x30 => b'b', 0x31 => b'n', 0x32 => b'm', 0x33 => b',',
        0x34 => b'.', 0x35 => b'/', 0x39 => b' ',
        _ => 0,
    }
}

fn us_shift(sc: u8) -> u8 {
    match sc {
        0x01 => 27,
        0x02 => b'!', 0x03 => b'@', 0x04 => b'#', 0x05 => b'$',
        0x06 => b'%', 0x07 => b'^', 0x08 => b'&', 0x09 => b'*',
        0x0A => b'(', 0x0B => b')', 0x0C => b'_', 0x0D => b'+',
        0x10 => b'Q', 0x11 => b'W', 0x12 => b'E', 0x13 => b'R',
        0x14 => b'T', 0x15 => b'Y', 0x16 => b'U', 0x17 => b'I',
        0x18 => b'O', 0x19 => b'P', 0x1A => b'{', 0x1B => b'}',
        0x1E => b'A', 0x1F => b'S', 0x20 => b'D', 0x21 => b'F',
        0x22 => b'G', 0x23 => b'H', 0x24 => b'J', 0x25 => b'K',
        0x26 => b'L', 0x27 => b':', 0x28 => b'"', 0x29 => b'~',
        0x2B => b'|',
        0x2C => b'Z', 0x2D => b'X', 0x2E => b'C', 0x2F => b'V',
        0x30 => b'B', 0x31 => b'N', 0x32 => b'M', 0x33 => b'<',
        0x34 => b'>', 0x35 => b'?',
        _ => 0,
    }
}

fn az_plain(sc: u8) -> u8 {
    match sc {
        0x01 => 27,
        0x02 => b'&', 0x03 => b'e', 0x04 => b'"', 0x05 => b'\'',
        0x06 => b'(', 0x07 => b'-', 0x08 => b'e', 0x09 => b'_',
        0x0A => b'c', 0x0B => b'a', 0x0C => b')', 0x0D => b'=',
        0x0E => 8, 0x0F => b'\t',
        0x10 => b'a', 0x11 => b'z', 0x12 => b'e', 0x13 => b'r',
        0x14 => b't', 0x15 => b'y', 0x16 => b'u', 0x17 => b'i',
        0x18 => b'o', 0x19 => b'p', 0x1A => b'^', 0x1B => b'$',
        0x1C => b'\n',
        0x1E => b'q', 0x1F => b's', 0x20 => b'd', 0x21 => b'f',
        0x22 => b'g', 0x23 => b'h', 0x24 => b'j', 0x25 => b'k',
        0x26 => b'l', 0x27 => b'm', 0x28 => b'u', 0x29 => b'`',
        0x2B => b'*',
        0x2C => b'w', 0x2D => b'x', 0x2E => b'c', 0x2F => b'v',
        0x30 => b'b', 0x31 => b'n', 0x32 => b',', 0x33 => b';',
        0x34 => b':', 0x35 => b'!', 0x39 => b' ',
        _ => 0,
    }
}

fn az_shift(sc: u8) -> u8 {
    match sc {
        0x01 => 27,
        0x02 => b'1', 0x03 => b'2', 0x04 => b'3', 0x05 => b'4',
        0x06 => b'5', 0x07 => b'6', 0x08 => b'7', 0x09 => b'8',
        0x0A => b'9', 0x0B => b'0', 0x0C => b'*', 0x0D => b'+',
        0x10 => b'A', 0x11 => b'Z', 0x12 => b'E', 0x13 => b'R',
        0x14 => b'T', 0x15 => b'Y', 0x16 => b'U', 0x17 => b'I',
        0x18 => b'O', 0x19 => b'P', 0x1A => b'~', 0x1B => b'$',
        0x1E => b'Q', 0x1F => b'S', 0x20 => b'D', 0x21 => b'F',
        0x22 => b'G', 0x23 => b'H', 0x24 => b'J', 0x25 => b'K',
        0x26 => b'L', 0x27 => b'M', 0x28 => b'%', 0x2B => b'*',
        0x2C => b'W', 0x2D => b'X', 0x2E => b'C', 0x2F => b'V',
        0x30 => b'B', 0x31 => b'N', 0x32 => b'?', 0x33 => b'.',
        0x34 => b'/', 0x35 => b'!', 0x39 => b' ',
        _ => 0,
    }
}

/// Translate a set-1 make scancode into a byte (or NONE/UNDO/REDO) for the
/// given layout (0 = QWERTY US, non-zero = AZERTY), Shift, Caps Lock and Ctrl.
pub fn translate(sc: u8, layout: i32, shift: bool, caps: bool, ctrl: bool) -> i32 {
    if sc >= 0x45 {
        return NONE;
    }
    let mut c = if shift { us_shift(sc) } else { us_plain(sc) };
    if layout != 0 {
        let az = if shift { az_shift(sc) } else { az_plain(sc) };
        if az != 0 {
            c = az;
        }
    }
    if c == 0 {
        return NONE;
    }
    if ctrl {
        let lower = c | 0x20;
        if !(b'a'..=b'z').contains(&lower) {
            return NONE;
        }
        if lower == b'z' {
            return UNDO;
        }
        if lower == b'y' {
            return REDO;
        }
        return (lower - b'a' + 1) as i32;
    }
    if caps && (b'a'..=b'z').contains(&c) {
        c = c - b'a' + b'A';
    }
    c as i32
}

/// Encode an E0-prefixed key into the xterm CSI sequence:
/// arrows/Home/End `ESC [ [1;mod] A/H`, Delete/PageUp/PageDown
/// `ESC [ n [;mod] ~`. Modifier bits: Shift=1, Alt=2, Ctrl=4.
pub fn csi(base: u8, mods: u32) -> Option<([u8; 16], usize)> {
    let (final_byte, num): (u8, u32) = match base {
        0x48 => (b'A', 0), // Up
        0x50 => (b'B', 0), // Down
        0x4D => (b'C', 0), // Right
        0x4B => (b'D', 0), // Left
        0x47 => (b'H', 0), // Home
        0x4F => (b'F', 0), // End
        0x53 => (b'~', 3), // Delete
        0x49 => (b'~', 5), // Page Up
        0x51 => (b'~', 6), // Page Down
        _ => return None,
    };
    let mut buf = [0u8; 16];
    let mut n = 0usize;
    buf[n] = 0x1B;
    n += 1;
    buf[n] = b'[';
    n += 1;
    let mods = mods & 7;
    if mods != 0 {
        if num != 0 {
            if num >= 10 {
                buf[n] = b'0' + (num / 10) as u8;
                n += 1;
            }
            buf[n] = b'0' + (num % 10) as u8;
            n += 1;
        } else {
            buf[n] = b'1';
            n += 1;
        }
        buf[n] = b';';
        n += 1;
        let p = mods + 1;
        if p >= 10 {
            buf[n] = b'0' + (p / 10) as u8;
            n += 1;
        }
        buf[n] = b'0' + (p % 10) as u8;
        n += 1;
    } else if num != 0 {
        if num >= 10 {
            buf[n] = b'0' + (num / 10) as u8;
            n += 1;
        }
        buf[n] = b'0' + (num % 10) as u8;
        n += 1;
    }
    buf[n] = final_byte;
    n += 1;
    Some((buf, n))
}

/// C ABI: byte/UNDO/REDO/NONE for a make scancode.
#[no_mangle]
pub extern "C" fn wc_kbd_char(sc: u32, layout: i32, shift: i32, caps: i32, ctrl: i32) -> i32 {
    if sc > 0xFF {
        return NONE;
    }
    translate(sc as u8, layout, shift != 0, caps != 0, ctrl != 0)
}

/// C ABI: write the CSI sequence into `out` (cap bytes); returns its length or
/// 0 when the key has no sequence or the buffer is too small.
#[no_mangle]
pub extern "C" fn wc_kbd_csi(base: u32, mods: u32, out: *mut u8, cap: usize) -> usize {
    if base > 0xFF {
        return 0;
    }
    let (buf, n) = match csi(base as u8, mods) {
        Some(v) => v,
        None => return 0,
    };
    if out.is_null() || cap < n {
        return 0;
    }
    // SAFETY: caller promises `out` points to `cap` writable bytes.
    unsafe {
        core::slice::from_raw_parts_mut(out, n).copy_from_slice(&buf[..n]);
    }
    n
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn qwerty_letters_and_shift() {
        assert_eq!(translate(0x1E, 0, false, false, false), b'a' as i32);
        assert_eq!(translate(0x11, 0, false, false, false), b'w' as i32);
        assert_eq!(translate(0x2C, 0, false, false, false), b'z' as i32);
        assert_eq!(translate(0x1E, 0, true, false, false), b'A' as i32);
        assert_eq!(translate(0x02, 0, true, false, false), b'!' as i32);
        assert_eq!(translate(0x35, 0, true, false, false), b'?' as i32);
        assert_eq!(translate(0x1C, 0, false, false, false), b'\n' as i32);
        assert_eq!(translate(0x0E, 0, false, false, false), 8);
        assert_eq!(translate(0x39, 0, false, false, false), b' ' as i32);
    }

    #[test]
    fn azerty_layout_and_fallback() {
        assert_eq!(translate(0x10, 1, false, false, false), b'a' as i32);
        assert_eq!(translate(0x11, 1, false, false, false), b'z' as i32);
        assert_eq!(translate(0x02, 1, false, false, false), b'&' as i32);
        assert_eq!(translate(0x02, 1, true, false, false), b'1' as i32);
        assert_eq!(translate(0x10, 1, true, false, false), b'A' as i32);
        assert_eq!(translate(0x28, 1, true, false, false), b'%' as i32);
        assert_eq!(translate(0x39, 1, true, false, false), b' ' as i32);
        // Keys absent from AZERTY fall back to the US table.
        assert_eq!(translate(0x1C, 1, false, false, false), b'\n' as i32);
        assert_eq!(translate(0x45, 0, false, false, false), NONE);
    }

    #[test]
    fn caps_and_ctrl_rules() {
        assert_eq!(translate(0x1E, 0, false, true, false), b'A' as i32);
        assert_eq!(translate(0x1E, 0, true, true, false), b'A' as i32);
        assert_eq!(translate(0x1E, 0, false, false, true), 1);
        assert_eq!(translate(0x2C, 0, false, false, true), UNDO);
        assert_eq!(translate(0x15, 0, false, false, true), REDO);
        assert_eq!(translate(0x11, 1, false, false, true), UNDO);
        assert_eq!(translate(0x15, 1, false, false, true), REDO);
        // Ctrl+digit is swallowed, not typed as a control byte.
        assert_eq!(translate(0x02, 0, false, false, true), NONE);
        // Modifiers and unknown scancodes have no character.
        assert_eq!(translate(0x3A, 0, false, true, false), NONE);
        assert_eq!(translate(0x44, 0, false, false, false), NONE);
    }

    #[test]
    fn csi_sequences() {
        let up = csi(0x48, 0).unwrap();
        assert_eq!(&up.0[..up.1], b"\x1b[A");
        let up_shift = csi(0x48, 1).unwrap();
        assert_eq!(&up_shift.0[..up_shift.1], b"\x1b[1;2A");
        let del = csi(0x53, 0).unwrap();
        assert_eq!(&del.0[..del.1], b"\x1b[3~");
        let del_ctrl = csi(0x53, 4).unwrap();
        assert_eq!(&del_ctrl.0[..del_ctrl.1], b"\x1b[3;5~");
        let home_alt = csi(0x47, 2).unwrap();
        assert_eq!(&home_alt.0[..home_alt.1], b"\x1b[1;3H");
        let pgup = csi(0x49, 0).unwrap();
        assert_eq!(&pgup.0[..pgup.1], b"\x1b[5~");
        let end = csi(0x4F, 3).unwrap();
        assert_eq!(&end.0[..end.1], b"\x1b[1;4F");
        assert!(csi(0x99, 0).is_none());
    }

    #[test]
    fn c_abi_buffer_contract() {
        let mut out = [0u8; 16];
        let n = wc_kbd_csi(0x50, 4, out.as_mut_ptr(), out.len());
        assert_eq!(n, 6);
        assert_eq!(&out[..n], b"\x1b[1;5B");
        // Too small or null: refuses instead of overflowing.
        assert_eq!(wc_kbd_csi(0x50, 4, out.as_mut_ptr(), 2), 0);
        assert_eq!(wc_kbd_csi(0x50, 0, core::ptr::null_mut(), 16), 0);
        assert_eq!(wc_kbd_char(0x1E, 0, 0, 0, 0), b'a' as i32);
        assert_eq!(wc_kbd_char(0x1E, 1, 0, 0, 0), b'q' as i32);
        assert_eq!(wc_kbd_char(0x100, 0, 0, 0, 0), NONE);
    }
}
