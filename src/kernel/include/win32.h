/* WindClone — the minimal Win32 runtime behind WIN32.DLL (v0.1.508).
 *
 * WIN32.DLL is a real PE32+ DLL the loader maps next to the program. Each
 * exported function is a four-instruction ring-3 stub that raises SYS_WIN32
 * with the function's number in r10; this file answers those numbers in the
 * kernel. The Win32 arguments arrive in the Windows x64 registers rcx, rdx,
 * r8, r9 (and on the user stack for the rare fifth argument), which the
 * syscall stub has already saved in struct syscall_frame.
 *
 * The runtime is deliberately a small, honest subset: the functions in
 * win32_api.h and no others. Every user pointer is checked page by page
 * against the user window before the kernel reads or writes it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WIN32_H
#define WINDCLONE_WIN32_H

#include <stdint.h>

struct syscall_frame;

/* Fixed places in the program's own address space (all inside the 2 GiB user
 * window in usermode.h, so user_range_ok() accepts every one of them). */
/* These sit inside the ring-3 user window (USER_BASE..USER_ADDR_LIMIT at
 * 0x80000000) and above the kernel's own low mappings: FB_VIRT at 0x10000000
 * (framebuffer) and PROC_MMAP_BASE 0x10000000..0x20000000. */
#define PE_LOAD_BASE    0x40000000ULL   /* exe image, relocated here if needed */
#define PE_DLL_BASE     0x50000000ULL   /* WIN32.DLL                            */
#define PE_HEAP_BASE    0x60000000ULL   /* HeapAlloc bump region                */
#define PE_HEAP_SIZE    0x00400000ULL   /* 4 MiB, mapped as user RW pages       */
#define PE_PARAM_BASE   0x62000000ULL   /* one page: command line string        */
#define PE_TLS_BLOCK    0x63000000ULL   /* copied TLS template                  */
#define PE_TLS_ARRAY    0x63001000ULL   /* ThreadLocalStoragePointer array      */
#define PE_TEB_BASE     0x63002000ULL   /* minimal TEB (IA32_GS_BASE)           */
#define PE_EXC_BASE     0x63100000ULL   /* SEH page: EXCEPTION_RECORD, CONTEXT  */
#define PE_PEB_BASE     0x63004000ULL   /* minimal PEB (ImageBaseAddress)       */
#define PE_STUB_BASE    0x64000000ULL   /* entry thunk + syscall return stub    */
#define PE_KUSER_BASE   0x7FFE0000ULL   /* KUSER_SHARED_DATA (read-only page)   */

/* Dynamic DLLs loaded by LoadLibraryA (v0.1.547): slot i lands at
 * PE_DLL_DYN_BASE + i * PE_DLL_DYN_STRIDE, 8 slots between WIN32.DLL and
 * the heap window. */
#define PE_DLL_DYN_BASE   0x51000000ULL
#define PE_DLL_DYN_STRIDE 0x00800000ULL   /* 8 MiB per module                  */
#define PE_MAX_DYNDLLS    8

/* Win32 threads (v0.1.554): each thread gets its own 16 KiB user stack
 * (slot i at PE_WTHREAD_STACK_START + i * PE_WTHREAD_STACK_STRIDE), a private
 * TEB/TLS block pair (PE_WTHREAD_META_BASE + i * 0x3000) and a 64-byte entry
 * thunk in a shared page (PE_WTHREAD_THUNK_BASE). Small stacks keep enough
 * frames for a parent + cooperative child under 32 MiB of usable RAM. */
#define PE_MAX_WTHREADS         8
#define PE_WTHREAD_STACK_START  0x70000000ULL
#define PE_WTHREAD_STACK_STRIDE 0x00040000ULL
#define PE_WTHREAD_STACK_PAGES  16
#define PE_WTHREAD_META_BASE    0x66000000ULL
#define PE_WTHREAD_META_STRIDE  0x00003000ULL
#define PE_WTHREAD_THUNK_BASE   0x65000000ULL

/* Timer-tick hook (v0.1.554): preempts between Win32 threads when more than
 * one is alive. Called from the IRQ0 handler with the interrupted frame;
 * returns 1 when the frame was rewritten to resume another thread. */
int win32_timer_preempt(struct syscall_frame *f);

/* What the loader tells the runtime before entering ring 3. */
struct win32_run_info {
    uint64_t exe_base;
    uint64_t dll_base;
    uint64_t cmdline;      /* user VA of the NUL-terminated command line */
    uint64_t ret_stub;     /* user VA of the `int 0x80` return stub       */
};

void win32_begin(const struct win32_run_info *info);
void win32_end(void);

/* Basic SEH (v0.1.692): called by the CPU exception handler when a ring-3
 * PE program faults. Builds EXCEPTION_RECORD + CONTEXT, runs vectored
 * handlers, __try/__except scope filters and the unhandled filter as ring-3
 * upcalls. Returns 1 when `f` was rewritten to enter a handler (or the fault
 * was resolved), 0 when no handler exists and the caller should report the
 * fault as before. */
int win32_exception(struct syscall_frame *f, uint32_t vector, uint64_t cr2,
                    uint64_t error_code);

/* Answer one SYS_WIN32 call. Returns the value for rax. May rewrite `f`
 * (rip/rsp/registers) for a WM_PAINT callback upcall; when it does, the
 * stub's iretq enters the window procedure and SYS_WIN32_RET resumes `f`. */
int64_t win32_syscall(struct syscall_frame *f);

/* Answer the return from a window procedure the kernel called. Returns the
 * window procedure's result, and copies the saved outer frame back into `f`. */
int64_t win32_syscall_ret(struct syscall_frame *f);

/* The message the loader calls: load, relocate, resolve imports, set up TLS
 * and run `path` in ring 3. Returns 0 after a completed run, -1 on refusal. */
int pe_win32_run(const char *path, int *exit_code, int argc,
                 const char *const *argv);

/* Lot 10 (0.1.798): CreateProcess and real child programs. pe_exe_path()
 * returns the VFS path of the exe currently running (empty when none), so a
 * bare DLL name can be looked up next to the program first. */
const char *pe_exe_path(void);

/* Run a PE program while its parent is inside a Win32 call: the parent's
 * Win32 runtime state and its loader bookkeeping are saved, the child gets
 * its own private address space (cloned page table), and everything is put
 * back after the child exits. Cooperative, one level per waiting parent. */
int pe_win32_run_child(const char *path, int *exit_code, int argc,
                       const char *const *argv);
int win32_child_begin(void);
void win32_child_end(void);

/* Queue a Win32 program (CreateProcess / shell start / Explorer). The job runs
 * from the kernel idle loop, or immediately when its parent waits on it. */
int win32_spawn(const char *path, int argc, const char *const *argv);
int win32_pending_run_one(void);
/* Lot 11: wheel notch routed by the desktop to a Win32 program window
 * (its surface has pid 0, so it is queued here for the next mouse poll). */
void win32_wheel_push(int dz);

/* Dynamic DLL loading (v0.1.547). A module handle is the image base where the
 * DLL was mapped. pe_load_dll maps, relocates, binds imports against
 * WIN32.DLL, keeps the export table and returns the handle (0 on refusal);
 * `entry_out` gets the user VA of DllMain, or 0 when the DLL has none. */
uint64_t pe_load_dll(const char *path, uint64_t *entry_out,
                     uint32_t *exports_out);
uint64_t pe_get_proc(uint64_t module, const char *name, unsigned ordinal);
int pe_find_dll(uint64_t module, uint64_t *entry_out);
int pe_forget_dll(uint64_t module);
/* Lot 0.1.873 : references, modules et imports entre DLL maison. */
int pe_release_dll(uint64_t module, uint64_t *entry_out, int *remaining);
int pe_module_for_addr(uint64_t addr, uint64_t *base_out, uint32_t *size_out);
uint64_t pe_lookup_module(const char *name, uint64_t exe_base);
const char *pe_module_path(uint64_t module);
int pe_find_resource(uint64_t module, uint32_t type_id, const uint16_t *type_str,
                     uint32_t name_id, const uint16_t *name_str, uint32_t lang,
                     uint64_t *hrsrc_out, uint64_t *data_out, uint32_t *size_out);
int pe_resource_info(uint64_t module, uint64_t hrsrc, uint64_t *data_out,
                     uint32_t *size_out);

/* --- lot jeux/exe 0.1.764 : tubes Win32 et _popen ----------------------- */
/* A Win32 pipe end is exposed as a fake VFS fd in this range so a UCRT FILE*
 * opened with _popen can read/write through the same stream functions. */
#define WIN32_PIPE_FD_BASE     0x4D000000
#define WIN32_PIPE_HANDLE_BASE 0x6A000000
int64_t win32_pipe_fd_read(int fd, void *dst, uint64_t len);
int64_t win32_pipe_fd_write(int fd, const void *src, uint64_t len);
int     win32_pipe_fd_close(int fd);
/* Console output of a child process spawned by _popen goes to the pipe `id`
 * through this hook (win32.c); shell.c calls it from console_router. */
void    win32_pipe_feed(int id, const char *data, uint64_t len);

#endif
