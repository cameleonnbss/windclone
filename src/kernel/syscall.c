/* WindClone — system call dispatch (Phase 4).
 *
 * A syscall is not a function call: `int 0x80` from ring 3 makes the CPU
 * switch stacks (TSS.RSP0), push the user frame, and enter kernel_cs.
 * stubs.asm saves the GPRs and calls syscall_handler() with that frame; the
 * value we leave in frame->rax is what the program sees in rax when iretq
 * puts it back in ring 3.
 *
 * Everything below runs with user-controlled arguments, so it obeys one rule
 * per argument class:
 *
 *   - a *number* is clamped, never trusted (a 4 GiB length is not a 4 GiB
 *     copy);
 *   - an *address* is checked against the live page tables before it is
 *     touched. That is not paranoia about a wild pointer in a good program:
 *     the ELF loader now maps .text read-only, so "the page exists" and "the
 *     page may be written" are different questions, and a read() aimed at the
 *     caller's own code would fault *inside the kernel* — a page fault with no
 *     fixup table is a panic. Answer -WC_EFAULT instead;
 *   - a *string* is copied into a kernel buffer byte by byte, stopping at the
 *     first unmapped page or the first cap, so no vfs call ever walks a
 *     pointer the program can change underneath it.
 *
 * The file layer itself is not here: open/read/write/close forward to the VFS
 * in vfs.c, which is the same one the shell and the ELF loader use. Syscall.c
 * is only the border crossing.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "syscall.h"
#include "vfs.h"
#include "usermode.h"
#include "disk.h"
#include "proc.h"
#include "paging.h"
#include "idt.h"
#include "serial.h"
#include "audio.h"
#include "i18n.h"
#include "string.h"
#include "net.h"
#include "http.h"
#include "rtc.h"
#include "shell.h"    /* read(0) asks whether a pipeline owns stdin */
#include "log.h"      /* unknown syscalls land in the error journal */
#include "desktop.h"  /* spawn_win opens a window for the child */
#include "timer.h"    /* ticks() for the video player's clock */
#include "perf.h"

extern void syscall_stub(void);

/* One page is as much as a single call may move, and one screen-width path is
 * as long as a name may be. Both caps exist so the address check below can
 * stay a short loop instead of a scan of the whole requested range. */
#define USER_BUF_MAX  4096ULL
#define USER_PATH_MAX 2048

/* Shared clipboard (kernel-owned, survives process exit). */

/* Kernel-side accessors so the console prompt (shell.c) can read the
 * clipboard without going through the user ABI. */
int clipboard_get_kernel(char *dst, int cap)
{
    int n = wc_clip_len < cap ? wc_clip_len : cap;
    if (n > 2047) n = 2047;
    for (int i = 0; i < n; i++) dst[i] = wc_clip[i];
    return n;
}

void syscall_init(void)
{
    /* type_attr 0xEE = present, DPL 3, 64-bit interrupt gate. DPL 3 is the
     * whole point: a ring-0 gate would give the program a #GP instead. */
    idt_set_gate_dpl(0x80, (const void *)syscall_stub, 3);
    serial_write("syscall: int 0x80 gate installed (DPL 3)\n");
}

/* Can the kernel reach [addr, addr+len) the way a program can — mapped, user
 * accessible, and (when asked) writable? Callers must clamp `len` first. */
static int user_ptr_ok(uint64_t addr, uint64_t len, int writable)
{
    if (!user_range_ok(addr, len))
        return 0;

    uint64_t page = addr & ~0xFFFULL;
    uint64_t end = addr + len;
    for (; page < end; page += 0x1000) {
        uint64_t flags = paging_flags(page);
        if (!(flags & PTE_PRESENT))
            return 0;
        /* A mapping the program could not reach at CPL 3 is not its buffer,
         * whatever window it sits in. */
        if (!(flags & PTE_USER))
            return 0;
        if (writable && !(flags & PTE_WRITE))
            return 0;
    }
    return 1;
}

/* Controlled copies across the ring-3 boundary. Every buffer that crosses the
 * syscall border passes through one of these: the pages are checked with
 * user_ptr_ok() chunk by chunk, and the kernel itself only ever reads or
 * writes its own bounce buffer. Zero-copy is not worth a fault in ring 0. */
static uint8_t sys_bounce[USER_BUF_MAX];
static uint8_t sys_audio_bounce[AUDIO_PCM_MAX * 2] __attribute__((aligned(8)));
static uint8_t sys_wav_bounce[AUDIO_WAV_MAX];

static int copy_from_user_buf(void *dst, uint64_t uaddr, uint64_t len)
{
    uint8_t *d = (uint8_t *)dst;
    uint64_t done = 0;
    if (len == 0)
        return 1;
    if (!user_range_ok(uaddr, len))
        return 0;
    while (done < len) {
        uint64_t chunk = 0x1000ULL - ((uaddr + done) & 0xFFFULL);
        if (chunk > len - done)
            chunk = len - done;
        if (!user_ptr_ok(uaddr + done, chunk, 0))
            return 0;
        memcpy(d + done, (const void *)(uintptr_t)(uaddr + done), (size_t)chunk);
        done += chunk;
    }
    return 1;
}

static int copy_to_user_buf(uint64_t uaddr, const void *src, uint64_t len)
{
    const uint8_t *s = (const uint8_t *)src;
    uint64_t done = 0;
    if (len == 0)
        return 1;
    if (!user_range_ok(uaddr, len))
        return 0;
    while (done < len) {
        uint64_t chunk = 0x1000ULL - ((uaddr + done) & 0xFFFULL);
        if (chunk > len - done)
            chunk = len - done;
        if (!user_ptr_ok(uaddr + done, chunk, 1))
            return 0;
        memcpy((void *)(uintptr_t)(uaddr + done), s + done, (size_t)chunk);
        done += chunk;
    }
    return 1;
}

/* write(fd, buf, len) */
static int64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    if (len == 0)
        return vfs_write((int)fd, "", 0);
    if (!copy_from_user_buf(sys_bounce, buf, len))
        return WC_EFAULT;
    return vfs_write((int)fd, sys_bounce, len);
}

/* read(fd, buf, len) — buf must be writable, which is the whole reason
 * user_ptr_ok() bothers with the WRITE bit at all. */
static int64_t sys_read(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    if (len == 0)
        return 0;
    if (!user_ptr_ok(buf, len, 1))
        return WC_EFAULT;
    int64_t n = vfs_read((int)fd, sys_bounce, len);
    if (n > 0 && !copy_to_user_buf(buf, sys_bounce, (uint64_t)n))
        return WC_EFAULT;
    return n;
}

/* open(path) — copy the name out first, then resolve it.
 *
 * The copy is the security-relevant part and it is shared with open2 below, so
 * it lives in one function: a program must not be able to make the kernel read a
 * path that changes underneath it, and it must not be able to trip a fault by
 * pointing at a page that ends before its string does. */
static int64_t copy_user_path(uint64_t upath, char *path, size_t cap)
{
    if (!user_ptr_ok(upath, 1, 0))
        return WC_EFAULT;

    size_t i = 0;
    int terminated = 0;
    for (; i + 1 < cap; i++) {
        /* Re-check per byte rather than once for the whole cap: a 3-byte name
         * at the end of a page must not be rejected because the 125 bytes
         * after its NUL happen to be unmapped. */
        if (!user_ptr_ok(upath + i, 1, 0))
            break;
        path[i] = *(const char *)(uintptr_t)(upath + i);
        if (path[i] == '\0') {
            terminated = 1;
            break;
        }
    }
    if (!terminated) {
        if (i + 1 >= cap)
            return WC_ENAMETOOLONG;
        return WC_EFAULT;          /* the mapping ended before the NUL did */
    }
    if (i == 0)
        return WC_EINVAL;
    return (int64_t)i;
}

static int64_t sys_open(uint64_t upath)
{
    char path[USER_PATH_MAX];

    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_open(path);
}

/* open2(path, flags) — the same border crossing with the intent attached. The
 * flags argument is a *number*, so the rule is the other one: clamp and mask,
 * never trust. Anything outside the WC_O_* set is dropped here rather than
 * passed on, so a program cannot turn an unimplemented bit into behaviour the
 * VFS did not choose. */
static int64_t sys_open2(uint64_t upath, uint64_t flags)
{
    char path[USER_PATH_MAX];

    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_open_flags(path, flags & (WC_O_ACCMODE | WC_O_CREAT |
                                         WC_O_TRUNC | WC_O_EXCL));
}

static int64_t sys_close(uint64_t fd)
{
    return vfs_close((int)fd);
}

/* unlink(path) — remove one file from the writable store. Used by the browser
 * to delete the partial file of a cancelled download. */
static int64_t sys_unlink(uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_remove(path);
}

/* net_addr(buf, len) — the browser's address bar, answered from tcp.c's own
 * record of the request that went on the wire. The string is copied byte by
 * byte into a buffer the caller owns, after the pages behind it have been
 * checked for write access; the kernel pointer itself never leaves ring 0. */
static int64_t sys_net_addr(uint64_t buf, uint64_t len)
{
    const char *a = net_last_addr();

    if (a == 0)
        return WC_ENOENT;
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;

    uint64_t n = 0;
    while (a[n] != '\0')
        n++;
    n++;                              /* the bar reads the NUL too */
    if (len < n)
        return WC_ERANGE;
    if (!user_ptr_ok(buf, n, 1))
        return WC_EFAULT;

    char *dst = (char *)(uintptr_t)buf;
    for (uint64_t i = 0; i < n; i++)
        dst[i] = a[i];
    return 0;
}

/* net_tls(buf, len) — the TLS summary, copied the same way. Kept separate from
 * net_addr for the reason the call number exists separately: an older program
 * that only asks for an address must keep working when a second string appears,
 * and a caller that asks for the security line must be able to see the refusal
 * (-WC_ENOENT) rather than an empty address bar. */
static int64_t sys_net_status(uint64_t uout)
{
    struct wc_net_status st;
    if (!user_ptr_ok(uout, sizeof st, 1))
        return WC_EFAULT;
    net_status_info(&st);
    if (!copy_to_user_buf(uout, &st, sizeof st))
        return WC_EFAULT;
    return 0;
}

static int64_t sys_net_tls(uint64_t buf, uint64_t len)
{
    const char *s = net_tls_info();

    if (s == 0)
        return WC_ENOENT;
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;

    uint64_t n = 0;
    while (s[n] != '\0')
        n++;
    n++;
    if (len < n)
        return WC_ERANGE;
    if (!user_ptr_ok(buf, n, 1))
        return WC_EFAULT;

    char *dst = (char *)(uintptr_t)buf;
    for (uint64_t i = 0; i < n; i++)
        dst[i] = s[i];
    return 0;
}

/* rtc(struct wc_rtc *out) — the driver's answer, not the caller's guess. The
 * kernel reads its own cached chip state (rtc.c already re-reads and stability-
 * checks per poll for the tray), fills a kernel-side struct, and only then
 * copies it across the border — so a program can never see a half-decoded time
 * the way a torn register read would show one on the chip itself. */
/* fetch(url, secure) — queue one navigation for the browser. The old page is
 * removed first, so a failed request cannot leave the previous page looking
 * like its result; the VFS refuses to remove a file another descriptor still
 * holds, which is the honest answer to a second browser. The request itself is
 * pumped by net_visit() from the idle loop while the caller yields. */
static int64_t sys_fetch_post(uint64_t upath, uint64_t secure,
                              uint64_t ubody, uint64_t blen)
{
    char path[USER_PATH_MAX], body[2049];
    if (secure > 1 || blen > 2048)
        return WC_EINVAL;
    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (blen == 0 || !user_ptr_ok(ubody, blen, 0))
        return WC_EFAULT;
    for (uint64_t i = 0; i < blen; i++)
        body[i] = ((const char *)(uintptr_t)ubody)[i];
    body[blen] = '\0';
    if (net_fetch_busy())
        return WC_EBUSY;
    int64_t gone = vfs_remove("net/fetched");
    if (gone < 0 && gone != WC_ENOENT)
        return gone;
    int queued = secure ? net_start_https_post(path, "net/fetched", body, (int)blen)
                        : net_start_post(path, "net/fetched", body, (int)blen);
    return queued ? 0 : WC_EAGAIN;
}

static int64_t sys_cookie_session(uint64_t uurl, uint64_t uname, uint64_t ulen)
{
    char url[256];
    int64_t n = copy_user_path(uurl, url, sizeof url);
    if (n < 0)
        return n;
    if (ulen == 0)
        return 0;
    if (ulen > 64)
        ulen = 64;
    char name[64];
    name[0] = '\0';
    int r = http_cookie_session(url, name, (int)sizeof name);
    if (r <= 0)
        return 0;
    uint64_t l = 0;
    while (name[l] && l + 1 < ulen) { l++; }
    if (name[l] != '\0') return WC_ERANGE;
    if (!user_ptr_ok(uname, l + 1, 1))
        return WC_EFAULT;
    if (!copy_to_user_buf(uname, name, l + 1))
        return WC_EFAULT;
    return 1;
}

static int64_t sys_fetch_range(uint64_t upath, uint64_t secure,
                               uint64_t start, uint64_t end)
{
    char path[USER_PATH_MAX];
    if (secure > 1 || end < start)
        return WC_EINVAL;
    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (net_fetch_busy())
        return WC_EBUSY;
    int64_t gone = vfs_remove("net/fetched");
    if (gone < 0 && gone != WC_ENOENT)
        return gone;
    int queued = net_start_range(path, "net/fetched", (int)secure,
                                 (uint64_t)start, (uint64_t)end);
    return queued ? 0 : WC_EAGAIN;
}

static int64_t sys_fetch(uint64_t upath, uint64_t secure)
{
    char path[USER_PATH_MAX];

    if (secure > 1)
        return WC_EINVAL;
    int64_t n = copy_user_path(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (net_fetch_busy())
        return WC_EBUSY;

    int64_t gone = vfs_remove("net/fetched");
    if (gone < 0 && gone != WC_ENOENT)
        return gone;               /* still open somewhere: no silent replace */

    int queued = secure ? net_start_https(path, "net/fetched")
                        : net_start_fetch(path, "net/fetched");
    return queued ? 0 : WC_EAGAIN;
}

static int64_t sys_rtc(uint64_t up)
{
    struct wc_rtc r;

    rtc_now(&r.hour, &r.minute, &r.second);
    rtc_date(&r.day, &r.month, &r.year2);
    if (r.hour < 0)
        return WC_ENOENT;          /* no chip ever answered: no date to give */

    if (!user_ptr_ok(up, sizeof r, 1))
        return WC_EFAULT;

    memcpy((void *)(uintptr_t)up, &r, sizeof r);
    return 0;
}

/* getdirent(index, struct wc_dirent *out) — the one call that hands a program
 * a structure instead of bytes. The kernel fills its own copy, checks the
 * caller's address, then moves it in one piece: the VFS is never given a
 * ring-3 pointer, so a half-written entry cannot exist even if the program
 * passes a buffer one byte from the end of its stack. */
static int64_t sys_getdirent(uint64_t index, uint64_t up)
{
    struct wc_dirent d;

    if (!user_ptr_ok(up, sizeof d, 1))
        return WC_EFAULT;

    int64_t r = vfs_dirent(index, &d);
    if (r != 0)
        return r;

    memcpy((void *)(uintptr_t)up, &d, sizeof d);
    return 0;
}

/* spawn(path, argc, argv) — start another program from the archive and return
 * its pid. The name is copied out per byte exactly as open() does, so a
 * program cannot move the string under the kernel mid-call.
 *
 * argv arrives as a pointer array in the *caller's* address space, and the
 * child gets a *private* one — so every string is copied twice: out of ring 3
 * into these kernel bounce buffers (validated per byte against the caller's
 * live tables), then from the buffers onto the child's stack by proc_create.
 * A static arena rather than the stack because USER_ARG_MAX × USER_PATH_MAX
 * is a KiB-scale request and a syscall handler should not grow that per call.
 * argc <= 0 keeps the old path-only contract: the child runs as its own name,
 * exactly like the boot demos' NULL argv.
 *
 * Outside the scheduler there is still nothing that would ever run the child,
 * so the answer stays -WC_EPERM rather than a pid for a process nobody will
 * schedule. What changed is how wide that "outside" is: the desktop shell now
 * owns a slot in the table (proc.h) and starts its programs with the scheduler
 * running, so a program typed at the prompt or clicked in the start menu has a
 * parent, a pid, and working process verbs. The only caller left in the refusal
 * is the boot self-check, which runs one program through usermode_run() and
 * never asks to spawn anything. */
static char spawn_argbuf[USER_ARG_MAX][USER_PATH_MAX];
static const char *spawn_argv[USER_ARG_MAX];

static int64_t sys_spawn_common(uint64_t upath, uint64_t argc, uint64_t uargv,
                                int want_window)
{
    char path[USER_PATH_MAX];

    if (!proc_scheduler_active())
        return WC_EPERM;

    int64_t name_len = copy_user_path(upath, path, sizeof path);
    if (name_len < 0)
        return name_len;

    /* Check the raw 64-bit count before narrowing it to int: a value like
     * 0x100000000 would cast to 0 and silently spawn the child with no argv,
     * turning a bad argument into a different valid request. Zero alone means
     * the legacy path-only contract. */
    if (argc > USER_ARG_MAX)
        return WC_EINVAL;
    int n = (int)argc;
    int pid;
    if (n <= 0) {
        pid = proc_spawn_path(path);
    } else {
        if (!user_ptr_ok(uargv, (uint64_t)n * 8, 0))
            return WC_EFAULT;

        for (int a = 0; a < n; a++) {
            uint64_t ua = *(const uint64_t *)(uintptr_t)(uargv + (uint64_t)a * 8);
            if (!user_ptr_ok(ua, 1, 0))
                return WC_EFAULT;
            size_t j = 0;
            int done = 0;
            for (; j + 1 < USER_PATH_MAX; j++) {
                if (!user_ptr_ok(ua + j, 1, 0))
                    break;
                spawn_argbuf[a][j] = *(const char *)(uintptr_t)(ua + j);
                if (spawn_argbuf[a][j] == '\0') {
                    done = 1;
                    break;
                }
            }
            if (!done)
                return WC_EINVAL;      /* unterminated or over-long argument */
            spawn_argv[a] = spawn_argbuf[a];
        }
        pid = proc_create(path, n, spawn_argv, 0);
    }
    if (pid < 0)
        return WC_ENOENT;

    if (want_window) {
        const char *base = path;
        for (const char *q = path; *q; q++)
            if (*q == '/')
                base = q + 1;
        int slot = shell_program_open(base, pid);
        if (slot >= 0) {
            wm_open_program(slot, pid);
            serial_write("wm: program window opened '");
            serial_write(base);
            serial_write("' pid ");
            serial_write_dec((uint64_t)pid);
            serial_write("\n");
        }
    }
    return (int64_t)pid;
}

static int64_t sys_spawn(uint64_t upath, uint64_t argc, uint64_t uargv)
{
    return sys_spawn_common(upath, argc, uargv, 0);
}

void syscall_handler(struct syscall_frame *f)
{
    perf_count_syscall();
    /* Every ring-3 syscall is a chance to notice a smashed kernel stack before
     * returning to the task that smashed it. One task is killed; the others
     * and the machine continue. */
    if (proc_kstack_check_current(f)) {
        proc_fault_exit(f, SIGSEGV, 0, 0);
        return;
    }
    /* Keep the SB16 DMA fed while a ring-3 program runs: pump audio on every
     * syscall so chunks advance even when the idle loop never gets the CPU. */
    audio_pump();
    switch (f->rax) {
    case SYS_WRITE:
        f->rax = (uint64_t)sys_write(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_READ:
        /* fd 0 is the keyboard, and it is the one descriptor a program can *wait*
         * for. That is why the call is made here instead of inside sys_read(): a
         * function that must return a number cannot also save the caller's frame
         * and switch away, and proc_input_read() does exactly that when the keys
         * have not arrived yet. The buffer is validated against *this* process's
         * page tables before anything can block — a bad pointer is the caller's
         * -WC_EFAULT, never a kernel fault — and the bytes themselves are written
         * later, under the reader's own CR3, by wakeup_deliver(). Every other fd
         * keeps the ordinary non-blocking path, including fd 0 outside the
         * scheduler, where there is no table to sleep in and read() still answers
         * -WC_ENOSYS. */
        if (f->rdi == 0) {
            uint64_t rn = f->rdx > USER_BUF_MAX ? USER_BUF_MAX : f->rdx;
            if (!user_ptr_ok(f->rsi, rn, 1)) {
                f->rax = (uint64_t)WC_EFAULT;
                break;
            }
            /* A pipeline stage's stdin is the previous stage's bytes, and they
             * are already in the kernel: serving them here is what makes
             * `a | b` possible without a second blocking source. The copy is
             * bounded by what the shell still holds and reports 0 at its end,
             * which is the same end-of-file a file descriptor gives, so a
             * program's read loop terminates without knowing about pipes at
             * all. Outside a pipeline `shell_pipe_bound()` is 0 and this is
             * exactly the keyboard path it always was. */
            if (shell_pipe_bound()) {
                int64_t n = shell_pipe_read(sys_bounce, rn);
                if (n > 0 && !copy_to_user_buf(f->rsi, sys_bounce, (uint64_t)n))
                    f->rax = (uint64_t)WC_EFAULT;
                else
                    f->rax = (uint64_t)n;
                break;
            }
            /* And a `<` line's file, from v0.1.63: the same bytes-on-fd-0
             * shape, one step lower than a pipe because a stage that already
             * receives a pipe must keep receiving it (`sort < a | find x`).
             * Outside both the keyboard path below is untouched. */
            if (shell_input_bound()) {
                int64_t n = shell_input_read(sys_bounce, rn);
                if (n > 0 && !copy_to_user_buf(f->rsi, sys_bounce, (uint64_t)n))
                    f->rax = (uint64_t)WC_EFAULT;
                else
                    f->rax = (uint64_t)n;
                break;
            }
            proc_input_read(f, f->rsi, rn);
            break;
        }
        f->rax = (uint64_t)sys_read(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_OPEN:
        f->rax = (uint64_t)sys_open(f->rdi);
        break;

    case SYS_OPEN2:
        /* rsi is the caller's flags word. It is only ever read here, never by
         * SYS_OPEN, which is the whole reason this call needed a new number: a
         * binary built before v0.1.18 leaves garbage in rsi, and garbage that
         * means "O_CREAT" would be a file appearing in someone else's
         * filesystem. */
        f->rax = (uint64_t)sys_open2(f->rdi, f->rsi);
        break;

    case SYS_CLOSE:
        f->rax = (uint64_t)sys_close(f->rdi);
        break;

    case SYS_GETDIRENT:
        f->rax = (uint64_t)sys_getdirent(f->rdi, f->rsi);
        break;

    case SYS_GETPID:
        /* The scheduler's answer. It used to be 0 for everything the shell
         * started, because the shell's single-program path had no table entry
         * to name; programs launched from the prompt or the start menu are in
         * the table now, so they get a real pid. 0 remains honest for the boot
         * self-check's usermode_run(), which is still not a process. */
        f->rax = (uint64_t)proc_current_pid();
        break;

    case SYS_GETPPID:
        /* The parent as the table owns it at this instant, which is the point:
         * a process whose parent died has been re-parented to the adopter by
         * then (proc.c), so this answers with pid 1 instead of with the pid of
         * something that no longer exists. It is the only call here whose result
         * can change while a program runs, and no argument to validate — the
         * answer is a number the caller cannot influence. */
        f->rax = (uint64_t)proc_current_ppid();
        break;

    case SYS_NET_ADDR:
        f->rax = (uint64_t)sys_net_addr(f->rdi, f->rsi);
        break;

    case SYS_RTC:
        f->rax = (uint64_t)sys_rtc(f->rdi);
        break;

    case SYS_NET_TLS:
        f->rax = (uint64_t)sys_net_tls(f->rdi, f->rsi);
        break;

    case SYS_NET_STATUS:
        f->rax = (uint64_t)sys_net_status(f->rdi);
        break;

    case SYS_WM_WHEEL:
        f->rax = (uint64_t)(long)desktop_wheel_take((int)proc_current_pid());
        break;

    case SYS_DISK_SYNC:
        disk_save();
        f->rax = 0;
        break;

    case SYS_NET_CANCEL:
        net_cancel_fetch();
        f->rax = 0;
        break;

    case SYS_UNLINK:
        f->rax = (uint64_t)sys_unlink(f->rdi);
        break;

    case SYS_COOKIE_SESSION:
        f->rax = (uint64_t)sys_cookie_session(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_FETCH:
        f->rax = (uint64_t)sys_fetch(f->rdi, f->rsi);
        break;

    case SYS_FETCH_RANGE:
        f->rax = (uint64_t)sys_fetch_range(f->rdi, f->rsi, f->rdx, f->r10);
        break;

    case SYS_FETCH_POST:
        f->rax = (uint64_t)sys_fetch_post(f->rdi, f->rsi, f->rdx, f->r10);
        break;

    case SYS_WM_FULLSCREEN:
        f->rax = (uint64_t)desktop_toggle_fullscreen((int)proc_current_pid());
        break;

    case SYS_WM_POINTER: {
        struct wc_pointer_info pi;
        if (!user_ptr_ok(f->rdi, sizeof pi, 1)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        int r = desktop_pointer_info((int)proc_current_pid(), &pi);
        if (r == 0 && !copy_to_user_buf(f->rdi, &pi, sizeof pi))
            r = WC_EFAULT;
        f->rax = (uint64_t)(long)r;
        break;
    }

    case SYS_LANG:
        f->rax = (uint64_t)i18n_get_lang();
        break;

    case SYS_AUDIO_PCM: {
        uint64_t len = f->rsi, rate = f->rdx;
        if (len == 0 || len > AUDIO_PCM_MAX ||
            rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX ||
            !copy_from_user_buf(sys_audio_bounce, f->rdi, len)) {
            f->rax = (uint64_t)(long)WC_EFAULT;
            break;
        }
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        int r = audio_play_pcm(sys_audio_bounce, (unsigned)len, (unsigned)rate);
        f->rax = (uint64_t)(long)(r < 0 ? -1 : r);
        break;
    }

    case SYS_AUDIO_PCM16: {
        uint64_t len = f->rsi, rate = f->rdx;
        if (len == 0 || len > AUDIO_PCM_MAX ||
            rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX ||
            !copy_from_user_buf(sys_audio_bounce, f->rdi, len * 2)) {
            f->rax = (uint64_t)(long)WC_EFAULT;
            break;
        }
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        int r = audio_play_pcm16((const int16_t *)(const void *)sys_audio_bounce,
                                 (unsigned)len, (unsigned)rate);
        f->rax = (uint64_t)(long)(r < 0 ? -1 : r);
        break;
    }

    case SYS_AUDIO_PCM16_ASYNC: {
        uint64_t len = f->rsi, rate = f->rdx;
        if (len == 0 || rate < AUDIO_RATE_MIN || rate > 44100) {
            f->rax = (uint64_t)(long)-1;
            break;
        }
        if (len > AUDIO_PCM_MAX)
            len = AUDIO_PCM_MAX;
        if (!copy_from_user_buf(sys_audio_bounce, f->rdi, len * 2)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        int r = audio_play_pcm16_async(
            (const int16_t *)(const void *)sys_audio_bounce,
            (unsigned)len, (unsigned)rate);
        f->rax = (uint64_t)(long)(r < 0 ? -1 : r);
        break;
    }

    case SYS_AUDIO_PCM16_APPEND: {
        uint64_t len = f->rsi, rate = f->rdx;
        if (len == 0 || rate < AUDIO_RATE_MIN || rate > 44100) {
            f->rax = (uint64_t)(long)-1;
            break;
        }
        if (len > AUDIO_PCM_MAX)
            len = AUDIO_PCM_MAX;
        if (!copy_from_user_buf(sys_audio_bounce, f->rdi, len * 2)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        int r = audio_play_pcm16_append(
            (const int16_t *)(const void *)sys_audio_bounce,
            (unsigned)len, (unsigned)rate);
        f->rax = (uint64_t)(long)r;
        break;
    }

    case SYS_AUDIO_PCM16_POLL: {
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        f->rax = (uint64_t)(long)audio_pcm16_poll();
        break;
    }

    case SYS_AUDIO_PCM16_POS: {
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        f->rax = (uint64_t)(long)audio_pcm16_pos();
        break;
    }

    case SYS_AUDIO_TONE: {
        unsigned hz = (unsigned)f->rdi, ms = (unsigned)f->rsi;
        if (!audio_present()) { f->rax = (uint64_t)(long)-1; break; }
        if (hz < 40) hz = 40;
        if (hz > 8000) hz = 8000;
        if (ms < 20) ms = 20;
        if (ms > 1000) ms = 1000;
        f->rax = (uint64_t)(long)audio_tone(hz, ms);
        break;
    }

    case SYS_AUDIO_INFO: {
        if (!user_ptr_ok(f->rdi, sizeof(struct wc_audio_info), 1)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        struct wc_audio_info ai;
        int p = 0, pl = 0, rate = 0, vol = 0;
        uint64_t total = 0, pos = 0;
        audio_get_info(&p, &pl, &rate, &vol, &total, &pos);
        memset(&ai, 0, sizeof ai);
        ai.present = p;
        ai.playing = pl;
        ai.rate = rate;
        ai.volume = vol;
        ai.total = total;
        ai.position = pos;
        f->rax = copy_to_user_buf(f->rdi, &ai, sizeof ai) ? 0 : (uint64_t)WC_EFAULT;
        break;
    }

    case SYS_AUDIO_STOP:
        audio_stop();
        f->rax = 0;
        break;

    case SYS_AUDIO_PLAY_WAV: {
        uint64_t len = f->rsi;
        if (len < 12 || len > AUDIO_WAV_MAX) {
            f->rax = (uint64_t)WC_EINVAL;
            break;
        }
        if (!copy_from_user_buf(sys_wav_bounce, f->rdi, len)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        if (!audio_present()) { f->rax = (uint64_t)WC_ENOSYS; break; }
        f->rax = audio_queue_wav(sys_wav_bounce, (uint32_t)len) == 0
                 ? 0 : (uint64_t)WC_EINVAL;
        break;
    }

    case SYS_AUDIO_BEEP: {
        if (!audio_present()) { f->rax = (uint64_t)WC_ENOSYS; break; }
        f->rax = audio_queue_beep((unsigned)f->rdi, (unsigned)f->rsi) == 0
                 ? 0 : (uint64_t)WC_EAGAIN;
        break;
    }

    case SYS_UDP_OPEN: {
        if (f->rdi > 65535) { f->rax = (uint64_t)WC_EINVAL; break; }
        f->rax = (uint64_t)net_udp_open((uint16_t)f->rdi, proc_current_pid());
        break;
    }

    case SYS_UDP_SEND: {
        struct wc_udp_msg msg;
        if (!copy_from_user_buf(&msg, f->rsi, sizeof msg)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        if (msg.len == 0 || msg.len > 512 || msg.dst_port == 0) {
            f->rax = (uint64_t)WC_EINVAL;
            break;
        }
        if (!copy_from_user_buf(sys_bounce, msg.buf, msg.len)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        f->rax = (uint64_t)net_udp_send((int)f->rdi, proc_current_pid(),
                                        msg.dst_ip, msg.dst_port,
                                        sys_bounce, (uint32_t)msg.len);
        break;
    }

    case SYS_UDP_RECV: {
        uint64_t cap = f->rdx > 512 ? 512 : f->rdx;
        if (cap == 0 || !user_ptr_ok(f->rsi, cap, 1)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        uint32_t sip = 0;
        uint16_t sport = 0;
        int r = net_udp_recv((int)f->rdi, proc_current_pid(), sys_bounce,
                             (uint32_t)cap, &sip, &sport);
        if (r > 0 && !copy_to_user_buf(f->rsi, sys_bounce, (uint64_t)r))
            r = WC_EFAULT;
        if (r >= 0 && f->r10 != 0) {
            struct wc_udp_addr from;
            from.ip = sip;
            from.port = sport;
            from.reserved = 0;
            if (!copy_to_user_buf(f->r10, &from, sizeof from))
                r = WC_EFAULT;
        }
        f->rax = (uint64_t)(long)r;
        break;
    }

    case SYS_UDP_CLOSE:
        f->rax = (uint64_t)net_udp_close((int)f->rdi, proc_current_pid());
        break;

    case SYS_PROC_INFO: {
        struct wc_proc_info pi;
        if (!user_ptr_ok(f->rsi, sizeof pi, 1)) {
            f->rax = (uint64_t)WC_EFAULT;
            break;
        }
        int r = proc_get_info((int)f->rdi, &pi);
        if (r == 0 && !copy_to_user_buf(f->rsi, &pi, sizeof pi))
            r = WC_EFAULT;
        f->rax = (uint64_t)(long)r;
        break;
    }

    case SYS_NET_BUSY:
        f->rax = (uint64_t)(net_fetch_busy() ? 1 : 0);
        break;

    case SYS_CLIPBOARD_SET: {
        uint64_t n = f->rdx > 2047 ? 2047 : f->rdx;
        if (n == 0) { wc_clip_len = 0; wc_clip[0] = '\0'; f->rax = 0; break; }
        if (!copy_from_user_buf(wc_clip, f->rsi, n)) { f->rax = 0; break; }
        wc_clip_len = (int)n;
        wc_clip[wc_clip_len] = '\0';
        desktop_clipboard_history_push(wc_clip, wc_clip_len);
        serial_write("clipboard: set ");
        serial_write_dec((uint64_t)wc_clip_len);
        serial_write(" bytes\n");
        f->rax = (uint64_t)wc_clip_len;
        break;
    }

    case SYS_CLIPBOARD_GET: {
        uint64_t cap = f->rdx > 2047 ? 2047 : f->rdx;
        if (cap == 0 || !user_ptr_ok(f->rsi, cap, 1)) { f->rax = 0; break; }
        int tocopy = wc_clip_len < (int)cap ? wc_clip_len : (int)cap;
        if (!copy_to_user_buf(f->rsi, wc_clip, (uint64_t)tocopy)) { f->rax = 0; break; }
        serial_write("clipboard: pasted ");
        serial_write_dec((uint64_t)tocopy);
        serial_write(" bytes\n");
        f->rax = (uint64_t)tocopy;
        break;
    }

    case SYS_READ_NB:
        if (f->rdi == 0) {
            uint64_t rn = f->rdx > USER_BUF_MAX ? USER_BUF_MAX : f->rdx;
            if (!user_ptr_ok(f->rsi, rn, 1)) {
                f->rax = (uint64_t)WC_EFAULT;
                break;
            }
            proc_input_nonblock(f, f->rsi, rn);
        } else {
            f->rax = (uint64_t)sys_read(f->rdi, f->rsi, f->rdx);
        }
        break;

    case SYS_TICKS:
        f->rax = (uint64_t)timer_ticks();
        break;

    case SYS_SPAWN_WIN:
        f->rax = (uint64_t)sys_spawn_common(f->rdi, f->rsi, f->rdx, 1);
        break;

    case SYS_STDIN:
        /* "Is my stdin a stream that ends?" — asked before a program decides
         * whether to read fd 0 at all. Two answers count since v0.1.63: the pipe
         * a previous stage filled, and the file a `<` line opened. See wcabi.h:
         * at a prompt the honest answer is 0 and a program that read anyway
         * would sleep until a key it cannot end. */
        f->rax = (uint64_t)((shell_pipe_bound() || shell_input_bound()) ? 1 : 0);
        break;

    case SYS_SCHED_YIELD:
        /* Cooperative switch: proc_yield() replaces *f with the next process's
         * context (and loads its CR3), so the stub's iretq resumes *that*
         * program. Do not touch f after this — it no longer describes the
         * caller. The yielding process sees 0 when it is later resumed. */
        proc_yield(f);
        break;

    case SYS_SPAWN:
        f->rax = (uint64_t)sys_spawn(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_WAIT:
        /* The one call that may not return into the caller: proc_wait() either
         * reaps a zombie right here (result in rax, ordinary return) or saves
         * this frame and switches, so the iretq below resumes *another*
         * process and this call "returns" only when a child's exit wakes it. */
        f->rax = (uint64_t)proc_wait(f, f->rdi);
        break;

    case SYS_KILL:
        /* Ending somebody else is a table edit, not a switch — the victim is by
         * definition not on the CPU, so the call returns into the killer with
         * 0 or -WC_ESRCH/-WC_EINVAL like any other. The exception is self-kill:
         * proc_kill() routes that through the exit arm and never returns, so
         * the assignment below simply does not happen for the caller. */
        f->rax = (uint64_t)proc_kill((int)f->rdi, (int)f->rsi, f);
        break;

    case SYS_EXIT:
        /* Under the scheduler, exit retires the process and moves on; it only
         * "returns" into the next context. Outside it (a shell command) there
         * is no table, so unwind to the single-program caller as before. */
        if (proc_scheduler_active())
            proc_exit(f, (int)f->rdi);
        else
            usermode_exit((int)f->rdi);
        break;

    default:
        serial_write("syscall: unknown call ");
        serial_write_dec(f->rax);
        serial_write(" from ring 3\n");
        kerror("SYSCALL unknown %u from pid %d", (unsigned)f->rax,
               proc_current_pid());
        f->rax = (uint64_t)WC_ENOSYS;
        break;
    }
}
