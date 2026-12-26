/* WindClone — userland entry (Phase 4).
 *
 * usermode_run() opens a path through the VFS, hands the descriptor to the
 * ELF64 loader, sets up a user stack, and iretq's into ring 3. When the
 * program calls exit(), the kernel unwinds back to the caller of
 * usermode_run() as if it had simply returned — no thread, no scheduler,
 * just a controlled privilege round trip. That "return" is what a real
 * kernel will later turn into "resume the next runnable process".
 *
 * One address space is shared by kernel and program, so the constants below
 * are the fence between them: everything from USER_BASE up to
 * USER_ADDR_LIMIT is memory a program may own, and the loader rejects any
 * PT_LOAD that reaches outside it. That single rule is what keeps a
 * hand-edited binary from mapping its code over the kernel's own text.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_USERMODE_H
#define WINDCLONE_USERMODE_H

#include <stdint.h>

#define USER_BASE        0x400000ULL                    /* 4 MiB  */
#define USER_STACK_TOP   0x8000000ULL                   /* 128 MiB */
#define USER_STACK_SIZE  0x80000ULL                     /* 512 KiB (JS engine needs room) */
#define USER_STACK_BOTTOM (USER_STACK_TOP - USER_STACK_SIZE)

/* One zeroed page just below the stack is the user TLS anchor: IA32_FS_BASE
 * points at it, so %fs:0x28 is a valid stack-protector canary for ring-3 code
 * built by the host compiler (libgcc_eh/libsupc++ used by the C++ runtime read
 * it at function entry). Every address space maps the same virtual page. */
#define USER_TLS_ADDR    (USER_STACK_BOTTOM - 0x1000ULL)

/* Static TLS blocks live in a small pool just below the anchor page, ending at
 * USER_TLS_ADDR. The loader allocates blocks top-down (variant II); the anchor
 * page keeps the per-module block base table at FS:16, FS:24, ... and the
 * kernel-provided __tls_get_addr stub lives on its own executable page. */
#define USER_TLS_POOL_PAGES 4
#define USER_TLS_POOL_BASE  (USER_TLS_ADDR - USER_TLS_POOL_PAGES * 0x1000ULL)
#define USER_TLS_STUB_ADDR  0x30000000ULL
/* Lazy PLT resolver stub: reads reloc index and token, calls SYS_RTPLT. */
#define USER_PLT_STUB_ADDR  0x30002000ULL

/* Shared libraries loaded by the kernel at startup get fixed 32 MiB slots. */
#define USER_LIB_BASE    0x40000000ULL
#define USER_LIB_STRIDE  0x02000000ULL
#define ELF_MAX_LIBS     4
/* Runtime dlopen slots live in their own high window. */
#define USER_RT_LIB_BASE   0x68000000ULL
#define USER_RT_LIB_STRIDE 0x00400000ULL
#define ELF_RT_MAX_LIBS    4
/* Program interpreter mapped by the kernel for images with PT_INTERP. */
#define USER_INTERP_BASE 0x50000000ULL

/* Ceiling for a program's whole address space. The kernel and the HHDM live
 * at bit 47 and above, so the entire lower half is technically free; we stop
 * at 2 GiB to leave a wide, obvious gap and to keep every user address
 * representable in a signed 32-bit int for later debugging. */
#define USER_ADDR_LIMIT  0x80000000ULL

/* A command line, as far as the stack builder is concerned: at most this many
 * words, and at most this many bytes of text between them. Both are bounded so
 * the copy below can say "this will not fit" instead of running off the bottom
 * of a 16 KiB stack.
 *
 * USER_ARG_MAX was 8. Eight is enough for a human command but not for the way
 * /bin/save builds a script: `save script NAME w1 nl w2 nl w3` spends three of
 * the slots on `save script NAME` before a single content word appears, so a
 * copied four-line .bat (`@echo off`, `set X=...`, `rem`, `echo %X%`) blew past
 * eight and the shell folded the whole tail into the last argument instead of
 * erroring. Sixteen clears a realistic script line — the prompt itself only
 * buffers SHELL_COLS-1 characters anyway, so this is the practical ceiling, not
 * an unbounded one. */
#define USER_ARG_MAX     16
#define USER_ARGV_BYTES  2048

/* Returns 0 when the program ran to exit(), negative on a load failure.
 * `exit_code` receives what the program passed to exit().
 *
 * argv is the command line, argv[0] being the program's own name — the
 * convention a program relies on to know how it was called. Passing NULL (or
 * argc <= 0) means "run it with just its own name", which is what the boot
 * self-check wants. The strings are copied into the program's stack, so the
 * caller's own buffer may be a kernel static that dies right after. */
int usermode_run(const char *path, int *exit_code, int argc,
                 const char *const *argv);

/* Run a PE32+ Windows program in ring 3: sections, relocations, imports bound
 * to WIN32.DLL and basic TLS (pe_run.c, v0.1.502). Returns 0 on a completed
 * run, negative on a load failure. `exit_code` receives the code the program
 * passed to ExitProcess / SYS_EXIT. */
int usermode_run_pe(const char *path, int *exit_code);

/* The exit code of the last completed single-program run (the loader and the
 * Win32 runtime communicate through it). */
int  usermode_last_exit(void);
void usermode_set_last_exit(int code);

/* Called from the SYS_EXIT handler; does not return. */
void usermode_exit(int code) __attribute__((noreturn));

/* Called when a CPU exception ended a single-program run (the boot self-check's
 * usermode_run(), which owns no process-table slot). Sets the run's exit code to
 * `code` and unwinds to the caller of usermode_run() exactly as exit() does, so
 * a fault in that path returns to the boot loop instead of halting the machine.
 * Does not return. */
void usermode_fault(int code) __attribute__((noreturn));

/* Is [addr, addr+len) safely inside the user window? The syscall layer uses
 * this before touching a pointer that came from ring 3: a bad address should
 * answer -WC_EFAULT, not take a page fault and panic the machine. */
int user_range_ok(uint64_t addr, uint64_t len);

#endif
