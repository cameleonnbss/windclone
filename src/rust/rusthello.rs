// WindClone — /bin/rusthello: freestanding Rust (no_std) user program.
//
// This is the Rust component of the Unix base: a normal ring-3 ELF64 built
// with rustc for x86_64-unknown-none, linked at 0x400000 by linkers/user.ld
// and using the same wcabi int 0x80 syscalls as the C and asm programs.
//
// Build: tools/build/build-rust.sh src/rust/rusthello.rs build/rusthello
// (or `make`, which does it automatically when rustc is installed).
//
// SPDX-License-Identifier: MIT
#![no_std]
#![no_main]

use core::arch::asm;
use core::panic::PanicInfo;

const SYS_WRITE: usize = 1;
const SYS_EXIT: usize = 2;

#[inline(always)]
unsafe fn sys_write(fd: usize, buf: *const u8, len: usize) -> isize {
    let ret: isize;
    asm!(
        "int 0x80",
        inlateout("rax") SYS_WRITE => ret,
        in("rdi") fd,
        in("rsi") buf,
        in("rdx") len,
        options(nostack)
    );
    ret
}

#[inline(always)]
unsafe fn sys_exit(code: usize) -> ! {
    asm!(
        "int 0x80",
        in("rax") SYS_EXIT,
        in("rdi") code,
        options(noreturn)
    );
}

fn write_str(fd: usize, s: &[u8]) {
    unsafe {
        let _ = sys_write(fd, s.as_ptr(), s.len());
    }
}

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    write_str(2, b"rusthello: panic\n");
    unsafe { sys_exit(101) }
}

#[no_mangle]
pub extern "C" fn _start(argc: usize, argv: *const *const u8) -> ! {
    write_str(1, b"hello from Rust (no_std, ring 3, int 0x80)\n");
    if !argv.is_null() {
        unsafe {
            let mut i = 1usize;
            while i < argc {
                let p = *argv.add(i);
                if p.is_null() {
                    break;
                }
                let mut n = 0usize;
                while *p.add(n) != 0 {
                    n += 1;
                }
                write_str(1, b"arg: ");
                write_str(1, core::slice::from_raw_parts(p, n));
                write_str(1, b"\n");
                i += 1;
            }
        }
    }
    write_str(1, b"rusthello: exit 0\n");
    unsafe { sys_exit(0) }
}
