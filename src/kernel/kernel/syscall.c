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
#include "mount.h"
#include "procfs.h"
#include "usermode.h"
#include "win32.h"
#include "disk.h"
#include "proc.h"
#include "elf.h"
#include "paging.h"
#include "pmm.h"
#include "keyboard.h"
#include "idt.h"
#include "serial.h"
#include "audio.h"
#include "i18n.h"
#include "string.h"
#include "net.h"
#include "socket.h"
#include "tcp.h"
#include "dns.h"
#include "netnic.h"
#include "http.h"
#include "tls.h"
#include "rtc.h"
#include "shell.h"    /* read(0) asks whether a pipeline owns stdin */
#include "log.h"      /* unknown syscalls land in the error journal */
#include "smp.h"
#include "desktop.h"  /* spawn_win opens a window for the child */
#include "perm.h"     /* real uid/gid permission checks for access() */
#include "utime_core.h" /* utimensat/futimens argument and permission rules */
#include "timer.h"    /* ticks() for the video player's clock */
#include "perf.h"
#include "fds.h"
#include "pipes.h"
#include "unixfs.h"
#include "version.h"
#include "mmap.h"
#include "kmalloc.h"

extern void syscall_stub(void);

/* One page is as much as a single call may move, and one screen-width path is
 * as long as a name may be. Both caps exist so the address check below can
 * stay a short loop instead of a scan of the whole requested range. */
#define USER_BUF_MAX  32768ULL
#define USER_PATH_MAX 2048

/* A descriptor is passed in a 64-bit register. Narrowing it to int before the
 * range check lets 0x100000000 alias descriptor 0, so a bad call would read,
 * write, seek or close stdin instead of answering EBADF. Every fd-taking call
 * validates the raw value first. */
static int fd_arg(uint64_t v)
{
    return v < (uint64_t)PROC_FD_MAX ? (int)v : -1;
}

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
        if (writable && (flags & PTE_COW)) {
            if (!proc_cow_break_addr(page))
                return 0;
            flags = paging_flags(page);
        }
        if (writable && !(flags & PTE_WRITE))
            return 0;
    }
    return 1;
}

/* Controlled copies across the ring-3 boundary. Every buffer that crosses the
 * syscall border passes through one of these: the pages are checked with
 * user_ptr_ok() chunk by chunk, and the kernel itself only ever reads or
 * writes its own bounce buffer. Zero-copy is not worth a fault in ring 0. */
/* Advisory record locks for fcntl() (whole-file or byte-range, per PID). */
struct wc_kern_lock {
    int used;
    uint64_t key;
    int pid;
    int type;
    int64_t start;   /* inclusive */
    int64_t end;     /* exclusive, INT64_MAX for open-ended */
};
#define WC_LOCK_MAX 64
static struct wc_kern_lock wc_locks[WC_LOCK_MAX];

static int lock_overlap(int64_t a0, int64_t a1, int64_t b0, int64_t b1)
{
    return a0 < b1 && b0 < a1;
}

/* Processes asleep in F_SETLKW (v0.1.506): one slot per waiter, keyed by
 * pid. A waiter is granted its lock directly when an unlock frees the range,
 * then made runnable; wakeup_deliver() answers its syscall with 0. */
struct wc_lock_waiter {
    int used;
    uint64_t key;
    int pid;
    int type;
    int64_t start;
    int64_t end;
};
#define WC_LOCK_WAIT_MAX 32
static struct wc_lock_waiter wc_waiters[WC_LOCK_WAIT_MAX];

static int lock_conflicts(uint64_t key, int pid, int type, int64_t st, int64_t en)
{
    for (int i = 0; i < WC_LOCK_MAX; i++) {
        struct wc_kern_lock *l = &wc_locks[i];
        if (!l->used || l->key != key || l->pid == pid)
            continue;
        if (!lock_overlap(st, en, l->start, l->end))
            continue;
        if (type == WC_F_WRLCK || l->type == WC_F_WRLCK)
            return 1;
    }
    return 0;
}

static void unix_fcntl_grant_waiters(uint64_t key)
{
    for (int w = 0; w < WC_LOCK_WAIT_MAX; w++) {
        struct wc_lock_waiter *wt = &wc_waiters[w];
        if (!wt->used || wt->key != key)
            continue;
        if (lock_conflicts(key, wt->pid, wt->type, wt->start, wt->end))
            continue;
        /* Drop the waiter's own overlapping locks (lock upgrade/downgrade). */
        for (int i = 0; i < WC_LOCK_MAX; i++)
            if (wc_locks[i].used && wc_locks[i].key == key &&
                wc_locks[i].pid == wt->pid &&
                lock_overlap(wt->start, wt->end, wc_locks[i].start, wc_locks[i].end))
                wc_locks[i].used = 0;
        int slot = -1;
        for (int i = 0; i < WC_LOCK_MAX; i++)
            if (!wc_locks[i].used) { slot = i; break; }
        if (slot < 0)
            continue;
        wc_locks[slot].used = 1;
        wc_locks[slot].key = key;
        wc_locks[slot].pid = wt->pid;
        wc_locks[slot].type = wt->type;
        wc_locks[slot].start = wt->start;
        wc_locks[slot].end = wt->end;
        int pid = wt->pid;
        wt->used = 0;
        proc_fcntl_wake_pid(pid);
    }
}

void unix_fcntl_abort_pid(int pid)
{
    for (int i = 0; i < WC_LOCK_WAIT_MAX; i++)
        if (wc_waiters[i].used && wc_waiters[i].pid == pid)
            wc_waiters[i].used = 0;
}

void unix_fcntl_release_pid(int pid)
{
    for (int i = 0; i < WC_LOCK_WAIT_MAX; i++)
        if (wc_waiters[i].used && wc_waiters[i].pid == pid)
            wc_waiters[i].used = 0;
    for (int i = 0; i < WC_LOCK_MAX; i++)
        if (wc_locks[i].used && wc_locks[i].pid == pid) {
            uint64_t key = wc_locks[i].key;
            wc_locks[i].used = 0;
            unix_fcntl_grant_waiters(key);
        }
    /* A waiter may also have been blocked on a key whose holder is this pid. */
    for (int w = 0; w < WC_LOCK_WAIT_MAX; w++)
        if (wc_waiters[w].used)
            unix_fcntl_grant_waiters(wc_waiters[w].key);
}

static void unix_fcntl_release_key(int pid, uint64_t key)
{
    for (int i = 0; i < WC_LOCK_MAX; i++)
        if (wc_locks[i].used && wc_locks[i].pid == pid && wc_locks[i].key == key)
            wc_locks[i].used = 0;
    unix_fcntl_grant_waiters(key);
}

static uint8_t sys_bounce_cpu[SMP_MAX_CPUS][USER_BUF_MAX];
/* The PCM bounce buffer is 2 MiB per core: allocate it lazily on first use
 * so an 8-core table does not cost 16 MiB of .bss at boot (0.1.929: 512 MiB
 * QEMU left ~8 MiB of low PMM frames). */
static uint8_t *sys_audio_bounce_cpu[SMP_MAX_CPUS];
static uint8_t *sys_audio_bounce_buf(void)
{
    int c = smp_cpu_id();
    if (c < 0 || c >= SMP_MAX_CPUS)
        c = 0;
    if (!sys_audio_bounce_cpu[c])
        sys_audio_bounce_cpu[c] = (uint8_t *)kmalloc(AUDIO_PCM_MAX * 2);
    return sys_audio_bounce_cpu[c];
}
static uint8_t sys_wav_bounce_cpu[SMP_MAX_CPUS][AUDIO_WAV_MAX];
#define sys_bounce (sys_bounce_cpu[smp_cpu_id()])
#define sys_audio_bounce (sys_audio_bounce_buf())
#define sys_wav_bounce (sys_wav_bounce_cpu[smp_cpu_id()])

static int copy_from_user_buf(void *dst, uint64_t uaddr, uint64_t len)
{
    uint8_t *d = (uint8_t *)dst;
    uint64_t done = 0;
    if (dst == NULL)
        return 0;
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

/* Validate a whole user buffer page by page without copying it. The fast
 * file path uses it to hand the user pointer straight to the VFS/tmpfs, which
 * copies directly between the user page and the 4 KiB tmpfs blocks. */
static int user_buf_ok(uint64_t uaddr, uint64_t len, int writable)
{
    uint64_t done = 0;
    if (len == 0)
        return 1;
    if (!user_range_ok(uaddr, len))
        return 0;
    while (done < len) {
        uint64_t chunk = 0x1000ULL - ((uaddr + done) & 0xFFFULL);
        if (chunk > len - done)
            chunk = len - done;
        if (!user_ptr_ok(uaddr + done, chunk, writable))
            return 0;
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

/* Copy a NUL-terminated string out of ring 3. allow_empty is true for values
 * such as an environment variable whose value may legitimately be "". */
static int64_t copy_user_cstr(uint64_t upath, char *path, size_t cap,
                              int allow_empty)
{
    if (cap < 2 || !user_ptr_ok(upath, 1, 0))
        return cap < 2 ? WC_ENAMETOOLONG : WC_EFAULT;

    /* Walk the string a page at a time instead of calling user_ptr_ok() for
     * every byte: each call walks the page tables, so a 20-byte path used to
     * cost 20 walks. The check is the same (the current page is readable and
     * the copy stops at the first unmapped page), only the cost changes. */
    size_t i = 0;
    while (i + 1 < cap) {
        char c = *(const char *)(uintptr_t)(upath + i);
        path[i] = c;
        if (c == '\0') {
            if (!allow_empty && i == 0)
                return WC_EINVAL;
            return (int64_t)i;
        }
        i++;
        if (i + 1 >= cap)
            break;
        if (((upath + i) & 0xFFFULL) == 0 && !user_ptr_ok(upath + i, 1, 0))
            return WC_EFAULT;
    }
    return (int64_t)WC_ENAMETOOLONG;
}

/* open(path) — copy the name out first, then resolve it. Shared by every
 * path-taking Unix call. */
static int64_t copy_user_path(uint64_t upath, char *path, size_t cap)
{
    return copy_user_cstr(upath, path, cap, 0);
}

/* Resolve a user path against the calling process's cwd. Drive-qualified
 * Windows paths (C:/..., D:/...) pass through untouched for the FAT layer. */
static int64_t copy_user_path_resolved(uint64_t upath, char *out, size_t cap)
{
    char raw[USER_PATH_MAX];
    int64_t n = copy_user_path(upath, raw, sizeof raw);
    if (n < 0)
        return n;
    if (raw[0] != '\0' && raw[1] == ':') {
        if ((size_t)n + 1 > cap)
            return WC_ENAMETOOLONG;
        memcpy(out, raw, (size_t)n + 1);
        return n;
    }
    const char *cwd = "/";
    if (proc_current_proc() != NULL)
        cwd = proc_getcwd();
    int r = unixfs_resolve(raw, cwd, out, (unsigned)cap);
    if (r < 0)
        return r;
    return (int64_t)strlen(out);
}

/* Path behind a directory descriptor opened with WC_O_DIRECTORY, used as the
 * base of a relative path in the *at calls (0.1.791). */
static int64_t sys_dirfd_path(uint64_t udirfd, char *out, size_t cap)
{
    int dirfd = (int)(int32_t)udirfd;
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_EBADF;
    struct pfd *pf = (dirfd >= 0 && dirfd < PROC_FD_MAX)
                   ? fds_get(cur->fds, dirfd) : NULL;
    if (pf == NULL || pf->kind != PFD_VFS)
        return WC_EBADF;
    return vfs_fd_path(pf->arg, out, cap);
}

/* Resolve (dirfd, path) for the *at calls.  WC_AT_FDCWD and an absolute or
 * drive-qualified path resolve normally.  A relative name with any other
 * dirfd resolves against the directory behind that descriptor
 * (WC_O_DIRECTORY): unknown fd -> EBADF, non-directory -> ENOTDIR. */
static int64_t copy_user_path_at(uint64_t udirfd, uint64_t upath, char *out,
                                 size_t cap)
{
    char raw[USER_PATH_MAX];
    int64_t n = copy_user_path(upath, raw, sizeof raw);
    if (n < 0)
        return n;
    int dirfd = (int)(int32_t)udirfd;
    if (raw[0] != '\0' && raw[1] == ':') {
        if ((size_t)n + 1 > cap)
            return WC_ENAMETOOLONG;
        memcpy(out, raw, (size_t)n + 1);
        return n;
    }
    if (raw[0] != '/' && dirfd != WC_AT_FDCWD) {
        char base[USER_PATH_MAX];
        int64_t br = sys_dirfd_path(udirfd, base, sizeof base);
        if (br < 0)
            return br;
        if (base[0] != '\0' && base[1] == ':') {
            size_t bl = strlen(base), rl = strlen(raw);
            int slash = (bl > 0 && base[bl - 1] != '/' && base[bl - 1] != ':');
            if (bl + (slash ? 1 : 0) + rl + 1 > cap)
                return WC_ENAMETOOLONG;
            memcpy(out, base, bl);
            size_t o = bl;
            if (slash)
                out[o++] = '/';
            memcpy(out + o, raw, rl + 1);
            return (int64_t)(o + rl);
        }
        int r = unixfs_resolve(raw, base, out, (unsigned)cap);
        if (r < 0)
            return r;
        return (int64_t)strlen(out);
    }
    const char *cwd = "/";
    if (proc_current_proc() != NULL)
        cwd = proc_getcwd();
    int r = unixfs_resolve(raw, cwd, out, (unsigned)cap);
    if (r < 0)
        return r;
    return (int64_t)strlen(out);
}

/* Same, with AT_EMPTY_PATH: an empty path names the referenced object itself.
 * For an fd we leave out empty (callers use the descriptor directly); for
 * WC_AT_FDCWD it names the current directory. */
static int64_t copy_user_path_at_flags(uint64_t udirfd, uint64_t upath,
                                       char *out, size_t cap, int empty_ok)
{
    if (empty_ok) {
        char raw[8];
        int64_t n = copy_user_cstr(upath, raw, sizeof raw, 1);
        if (n < 0)
            return n;
        if (raw[0] == '\0') {
            int dirfd = (int)(int32_t)udirfd;
            if (dirfd != WC_AT_FDCWD) {
                out[0] = '\0';
                return 0;
            }
            const char *cwd = "/";
            if (proc_current_proc() != NULL)
                cwd = proc_getcwd();
            size_t cl = strlen(cwd);
            if (cl + 1 > cap)
                return WC_ENAMETOOLONG;
            memcpy(out, cwd, cl + 1);
            return (int64_t)cl;
        }
    }
    return copy_user_path_at(udirfd, upath, out, cap);
}

/* write(fd, buf, len) */
static int64_t sys_write(struct syscall_frame *f, uint64_t fd, uint64_t buf,
                         uint64_t len)
{
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return len == 0 ? vfs_write((int)fd, "", 0)
                        : (copy_from_user_buf(sys_bounce, buf, len)
                           ? vfs_write((int)fd, sys_bounce, len) : WC_EFAULT);

    struct pfd *pf = fds_get(cur->fds, fd_arg(fd));
    if (pf == NULL)
        return WC_EBADF;
    if (pf->kind == PFD_CONSOLE) {
        if (len == 0)
            return vfs_write(pf->arg, "", 0);
        if (!copy_from_user_buf(sys_bounce, buf, len))
            return WC_EFAULT;
        return vfs_write(pf->arg, sys_bounce, len);
    }
    if (pf->kind == PFD_VFS) {
        if (len == 0)
            return vfs_write(pf->arg, "", 0);
        if (!copy_from_user_buf(sys_bounce, buf, len))
            return WC_EFAULT;
        return vfs_write(pf->arg, sys_bounce, len);
    }
    if (pf->kind == PFD_SOCK) {
        if (len == 0)
            return 0;
        if (!user_buf_ok(buf, len, 0))
            return WC_EFAULT;
        int sfd = pf->arg;
        int done = 0;
        while (done < (int)len) {
            int chunk = (int)len - done;
            if (chunk > 4096)
                chunk = 4096;
            int r = wc_send(sfd, (const void *)(uintptr_t)(buf + (uint64_t)done),
                            chunk);
            tcp_pump_all();
            if (r > 0) {
                done += r;
                continue;
            }
            if (r < 0 && r != WC_EAGAIN)
                return done > 0 ? done : r;
            if (f != NULL && proc_scheduler_active() &&
                proc_current_proc() != NULL) {
                proc_net_block(f, NET_WAIT_SEND, sfd,
                               buf + (uint64_t)done,
                               (uint64_t)((int)len - done), (uint64_t)done, 0);
                continue;
            }
            return done > 0 ? done : WC_EAGAIN;
        }
        return done;
    }
    if (pf->kind == PFD_PIPE_W) {
        if (len == 0)
            return pipe_try_write(pf->arg, "", 0);
        if (len > PIPE_BUF_SIZE)
            len = PIPE_BUF_SIZE;
        for (;;) {
            if (!copy_from_user_buf(sys_bounce, buf, len))
                return WC_EFAULT;
            int64_t n = pipe_try_write(pf->arg, sys_bounce, len);
            if (n > 0) {
                proc_pipe_wake(pf->arg, 0); /* wake a reader blocked on this pipe */
                proc_poll_notify();
            }
            if (n == WC_EAGAIN && f != NULL && proc_scheduler_active() &&
                proc_current_proc() != NULL) {
                if (proc_pipe_block(f, 1, pf->arg, (int)fd, buf, len))
                    return 0;          /* not reached when it blocks */
                continue;
            }
            return n;
        }
    }
    return WC_EBADF;
}

/* Map a process descriptor to the VFS descriptor behind it, for the f*
 * metadata calls (0.1.697): only a PFD_VFS slot has a file behind it. Boot
 * demos without a process pass the raw VFS descriptor. */
static int64_t sys_vfs_fd(uint64_t fd)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return (int64_t)fd;
    if (fd >= PROC_FD_MAX)
        return WC_EBADF;
    struct pfd *pf = fds_get(cur->fds, (int)fd);
    if (pf == NULL || pf->kind != PFD_VFS)
        return WC_EBADF;
    return pf->arg;
}

/* read(fd, buf, len) — buf must be writable, which is the whole reason
 * user_ptr_ok() bothers with the WRITE bit at all. */
static int64_t sys_read(struct syscall_frame *f, uint64_t fd, uint64_t buf,
                        uint64_t len)
{
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    if (len == 0)
        return 0;
    struct proc *cur = proc_current_proc();
    if (cur == NULL) {
        if (!user_ptr_ok(buf, len, 1))
            return WC_EFAULT;
        int64_t n = vfs_read((int)fd, sys_bounce, len);
        if (n > 0 && !copy_to_user_buf(buf, sys_bounce, (uint64_t)n))
            return WC_EFAULT;
        return n;
    }
    struct pfd *pf = fds_get(cur->fds, fd_arg(fd));
    if (pf == NULL)
        return WC_EBADF;
    if (pf->kind == PFD_VFS) {
        if (!user_ptr_ok(buf, len, 1))
            return WC_EFAULT;
        int64_t n = vfs_read(pf->arg, sys_bounce, len);
        if (n > 0 && !copy_to_user_buf(buf, sys_bounce, (uint64_t)n))
            return WC_EFAULT;
        return n;
    }
    if (pf->kind == PFD_SOCK) {
        if (!user_ptr_ok(buf, len, 1))
            return WC_EFAULT;
        int sfd = pf->arg;
        for (;;) {
            int r = wc_recv(sfd, sys_bounce, (int)len);
            if (r > 0) {
                if (!copy_to_user_buf(buf, sys_bounce, (uint64_t)r))
                    return WC_EFAULT;
                return r;
            }
            if (wc_is_stream(sfd)) {
                if (r == -1)
                    return 0;
                if (r == -2)
                    return WC_EPIPE;
            }
            if (r != 0 && r != WC_EAGAIN)
                return r;
            tcp_pump_all();
            if (f != NULL && proc_scheduler_active() &&
                proc_current_proc() != NULL) {
                proc_net_block(f, NET_WAIT_RECV, sfd, buf, len, 0, 0);
                continue;
            }
            return WC_EAGAIN;
        }
    }
    if (pf->kind == PFD_PIPE_R) {
        if (!user_ptr_ok(buf, len, 1))
            return WC_EFAULT;
        for (;;) {
            int64_t n = pipe_try_read(pf->arg, sys_bounce, len);
            if (n == WC_EAGAIN) {
                if (f != NULL && proc_scheduler_active()) {
                    if (proc_pipe_block(f, 0, pf->arg, (int)fd, buf, len))
                        return 0;      /* not reached when it blocks */
                    continue;
                }
                return WC_EAGAIN;
            }
            if (n > 0) {
                proc_pipe_wake(pf->arg, 1); /* wake a writer waiting for room */
                proc_poll_notify();
            }
            if (n > 0 && !copy_to_user_buf(buf, sys_bounce, (uint64_t)n))
                return WC_EFAULT;
            return n;
        }
    }
    if (pf->kind == PFD_CONSOLE && pf->arg == 0) {
        if (f != NULL && proc_scheduler_active()) {
            proc_input_read(f, buf, len);
            return 0;                  /* not reached when it blocks */
        }
        return WC_ENOSYS;
    }
    return WC_EBADF;
}

/* --- chemin rapide des fichiers (v0.1.807, etendu 0.1.815) -------------
 * Appeles directement par stubs.asm pour SYS_WRITE/SYS_READ avec 1..4096
 * octets (un appel utilisateur complet ; USER_BUF_MAX reste la borne des
 * autres appels). Le stub ne sauve que les registres appelant et bascule sur
 * le chemin complet si le helper rend WC_FAST_FALLBACK. On ne traite ici que
 * les descripteurs PFD_VFS d'un vrai processus : console, tube, entree
 * clavier et demos de boot gardent le chemin C complet.
 *
 * Au-dela de 256 octets l'ancien chemin passait par sys_bounce (copie
 * intermediaire) puis par une seconde copie vers les blocs tmpfs. Le buffer
 * utilisateur est ici valide page par page (user_buf_ok) puis transmis
 * directement au VFS : tmpfs_read/tmpfs_write copient entre la page ring 3 et
 * les blocs de 4 KiB sans buffer intermediaire. */
#define WC_FAST_IO_MAX 4096ULL
#define WC_FAST_FALLBACK (-2147483647LL)

int64_t syscall_fast_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (len == 0 || len > WC_FAST_IO_MAX)
        return WC_FAST_FALLBACK;
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_FAST_FALLBACK;
    struct pfd *pf = fds_get(cur->fds, fd_arg(fd));
    if (pf == NULL || pf->kind != PFD_VFS)
        return WC_FAST_FALLBACK;
    if (!user_buf_ok(buf, len, 0))
        return WC_EFAULT;
    return vfs_write(pf->arg, (const void *)(uintptr_t)buf, len);
}

int64_t syscall_fast_read(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (len == 0 || len > WC_FAST_IO_MAX)
        return WC_FAST_FALLBACK;
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_FAST_FALLBACK;
    struct pfd *pf = fds_get(cur->fds, fd_arg(fd));
    if (pf == NULL || pf->kind != PFD_VFS)
        return WC_FAST_FALLBACK;
    if (!user_buf_ok(buf, len, 1))
        return WC_EFAULT;
    return vfs_read(pf->arg, (void *)(uintptr_t)buf, len);
}

/* SYS_SOCKET (145) : chemin court asm, appele sans empiler les 15 GPRs.
 * wc_socket() reste la seule source de verite pour les erreurs (-22 EINVAL,
 * -24 EMFILE) et l'allocation du slot. */
static int sock_slot_for(struct proc *cur, int fd)
{
    if (cur == NULL)
        return fd;
    if (fd < 0 || fd >= PROC_FD_MAX)
        return WC_EBADF;
    struct pfd *pf = fds_get(cur->fds, fd);
    if (pf == NULL || pf->kind != PFD_SOCK)
        return WC_EBADF;
    return pf->arg;
}

static int sock_fd_wrap(struct proc *cur, int slot)
{
    if (slot < 0)
        return slot;
    if (cur == NULL)
        return slot;
    int fd = fds_alloc(cur->fds, PFD_SOCK, slot, 0);
    if (fd < 0) {
        wc_close(slot);
        return fd;
    }
    return fd;
}

int64_t syscall_fast_socket(uint64_t domain, uint64_t type, uint64_t protocol)
{
    int slot = wc_socket((int)domain, (int)type, (int)protocol);
    if (slot < 0)
        return slot;
    return sock_fd_wrap(proc_current_proc(), slot);
}

/* SYS_SEND (150) / SYS_RECV (151) non bloquants (timeout 0) : le stub asm
 * n'empile que les 8 registres appelant et saute syscall_handler() quand le
 * tampon utilisateur est deja pret. Tout cas bloquant, trop grand ou douteux
 * rend WC_FAST_FALLBACK et repart par le chemin C complet. */
int64_t syscall_fast_send(uint64_t fd, uint64_t buf, uint64_t len)
{
    if (len == 0)
        return 0;
    if (len > WC_FAST_IO_MAX)
        return WC_FAST_FALLBACK;
    if (!user_buf_ok(buf, len, 0))
        return WC_EFAULT;
    int sfd = sock_slot_for(proc_current_proc(), (int)fd);
    if (sfd < 0)
        return sfd;
    int r = wc_send(sfd, (const void *)(uintptr_t)buf, (int)len);
    if (r > 0)
        return r;
    if (r == 0)
        return WC_EAGAIN;
    return r;
}

int64_t syscall_fast_recv(uint64_t fd, uint64_t buf, uint64_t cap)
{
    if ((int64_t)cap <= 0)
        return WC_FAST_FALLBACK;
    if (cap > WC_FAST_IO_MAX)
        return WC_FAST_FALLBACK;
    if (!user_ptr_ok(buf, 1, 1))
        return WC_FAST_FALLBACK;
    if (!user_buf_ok(buf, cap, 1))
        return WC_EFAULT;
    int sfd = sock_slot_for(proc_current_proc(), (int)fd);
    if (sfd < 0)
        return sfd;
    int r = wc_recv(sfd, (void *)(uintptr_t)buf, (int)cap);
    if (r > 0)
        return r;
    if (wc_is_stream(sfd)) {
        if (r == -1) return 0;
        if (r == -2) return WC_EPIPE;
    }
    if (r == 0 || r == WC_EAGAIN)
        return WC_EAGAIN;
    return r;
}

/* Install a VFS descriptor in the process's fd table. Legacy boot demos
 * (current < 0) keep the raw global VFS fd so their self-checks are unchanged. */
static int64_t sys_open_resolved(const char *path, uint64_t masked)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return vfs_open_flags(path, masked);
    struct wc_stat pre;
    int existed = (vfs_lstat(path, &pre) == 0);
    if (existed && pre.type == WC_ENTRY_FIFO) {
        int64_t id = vfs_fifo_id(path);
        if (id < 0) {
            int nid = pipe_alloc();
            if (nid < 0)
                return nid;
            pipe_mark_named(nid);
            if (vfs_fifo_set_id(path, nid) < 0) {
                pipe_destroy(nid);
                return WC_ENOENT;
            }
            id = nid;
        }
        int acc = (int)(masked & WC_O_ACCMODE);
        int kind = (acc == (int)WC_O_WRONLY || acc == 2) ? PFD_PIPE_W : PFD_PIPE_R;
        int fd = fds_alloc(cur->fds, kind, (int)id, (int)masked);
        if (fd < 0)
            return fd;
        return fd;
    }
    int64_t vfd = vfs_open_flags(path, masked);
    if (vfd < 0)
        return vfd;
    if ((masked & WC_O_CREAT) && !existed) {
        uint32_t um = cur->umask & 0777u;
        (void)vfs_chmod(path, 0666u & ~um);
    }
    int fd = fds_alloc(cur->fds, PFD_VFS, (int)vfd, (int)masked);
    if (fd < 0) {
        vfs_close((int)vfd);
        return fd;
    }
    return fd;
}

static int64_t sys_open_common(uint64_t upath, uint64_t flags, int has_flags)
{
    char path[USER_PATH_MAX];
    uint64_t masked = has_flags
        ? (flags & (WC_O_ACCMODE | WC_O_CREAT | WC_O_TRUNC | WC_O_EXCL |
                    WC_O_APPEND | WC_O_DIRECTORY))
        : WC_O_RDONLY;
    struct proc *cur = proc_current_proc();
    if (cur == NULL) {
        int64_t n = copy_user_path(upath, path, sizeof path);
        if (n < 0)
            return n;
        return has_flags ? vfs_open_flags(path, masked) : vfs_open(path);
    }
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    return sys_open_resolved(path, masked);
}

/* openat(dirfd, path, flags) (0.1.791): opens a file or, with WC_O_DIRECTORY,
 * a directory whose descriptor becomes the base of later *at calls. */
static int64_t sys_openat_sys(uint64_t udirfd, uint64_t upath, uint64_t flags)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_at(udirfd, upath, path, sizeof path);
    if (n < 0)
        return n;
    uint64_t masked = flags & (WC_O_ACCMODE | WC_O_CREAT | WC_O_TRUNC |
                               WC_O_EXCL | WC_O_APPEND | WC_O_DIRECTORY);
    return sys_open_resolved(path, masked);
}

static int64_t sys_fstatat_sys(uint64_t udirfd, uint64_t upath, uint64_t uout,
                               uint64_t flags)
{
    if ((flags & ~(uint64_t)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
        return WC_EINVAL;
    if (!user_ptr_ok(uout, sizeof(struct wc_stat), 1))
        return WC_EFAULT;
    char path[USER_PATH_MAX];
    int64_t er = copy_user_path_at_flags(udirfd, upath, path, sizeof path,
                                         (flags & WC_AT_EMPTY_PATH) != 0);
    if (er < 0)
        return er;
    struct wc_stat st;
    if (path[0] == '\0') {
        int64_t vfd = sys_vfs_fd((uint64_t)(uint32_t)(int32_t)udirfd);
        if (vfd < 0)
            return vfd;
        er = vfs_fstat((int)vfd, &st);
    } else if (flags & WC_AT_SYMLINK_NOFOLLOW) {
        er = vfs_lstat(path, &st);
    } else {
        er = vfs_stat(path, &st);
    }
    if (er < 0)
        return er;
    return copy_to_user_buf(uout, &st, sizeof st) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_fchmodat_sys(uint64_t udirfd, uint64_t upath,
                                uint64_t mode, uint64_t flags)
{
    if ((flags & ~(uint64_t)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
        return WC_EINVAL;
    char path[USER_PATH_MAX];
    int64_t er = copy_user_path_at_flags(udirfd, upath, path, sizeof path,
                                         (flags & WC_AT_EMPTY_PATH) != 0);
    if (er < 0)
        return er;
    if (path[0] == '\0') {
        int64_t vfd = sys_vfs_fd((uint64_t)(uint32_t)(int32_t)udirfd);
        if (vfd < 0)
            return vfd;
        return vfs_fchmod((int)vfd, (uint32_t)(mode & 07777u));
    }
    if (flags & WC_AT_SYMLINK_NOFOLLOW) {
        struct wc_stat st;
        if (vfs_lstat(path, &st) == 0 && st.type == WC_ENTRY_LINK)
            return WC_EOPNOTSUPP;     /* Linux: a link has no mode of its own */
    }
    return vfs_chmod(path, (uint32_t)(mode & 07777u));
}

static int64_t sys_fchownat_sys(uint64_t udirfd, uint64_t upath, uint64_t uid,
                                uint64_t gid, uint64_t flags)
{
    if ((flags & ~(uint64_t)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
        return WC_EINVAL;
    char path[USER_PATH_MAX];
    int64_t er = copy_user_path_at_flags(udirfd, upath, path, sizeof path,
                                         (flags & WC_AT_EMPTY_PATH) != 0);
    if (er < 0)
        return er;
    if (path[0] == '\0') {
        int64_t vfd = sys_vfs_fd((uint64_t)(uint32_t)(int32_t)udirfd);
        if (vfd < 0)
            return vfd;
        return vfs_fchown((int)vfd, (uint32_t)uid, (uint32_t)gid);
    }
    if (flags & WC_AT_SYMLINK_NOFOLLOW)
        return vfs_lchown(path, (uint32_t)uid, (uint32_t)gid);
    return vfs_chown(path, (uint32_t)uid, (uint32_t)gid);
}

static int64_t sys_open(uint64_t upath)
{
    return sys_open_common(upath, WC_O_RDONLY, 0);
}

/* open2(path, flags) — the same border crossing with the intent attached. */
static int64_t sys_open2(uint64_t upath, uint64_t flags)
{
    return sys_open_common(upath, flags, 1);
}

static int64_t sys_close(uint64_t fd)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return vfs_close((int)fd);
    int ifd = fd_arg(fd);
    struct pfd *pf = fds_get(cur->fds, ifd);
    if (pf != NULL && pf->kind == PFD_VFS) {
        uint64_t key = 0;
        if (vfs_file_key(pf->arg, &key) == 0)
            unix_fcntl_release_key(cur->pid, key);
    }
    return fds_close(cur->fds, ifd);
}

/* unlink(path) — remove one file from the writable store. */
static int64_t sys_unlink(uint64_t upath)
{
    char path[USER_PATH_MAX];
    struct proc *cur = proc_current_proc();
    int64_t n = cur == NULL ? copy_user_path(upath, path, sizeof path)
                            : copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_remove(path);
}

/* --- Unix compatibility syscalls --------------------------------------- */

static int64_t sys_pipe(uint64_t upair)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_EPERM;
    if (!user_ptr_ok(upair, 2 * sizeof(int), 1))
        return WC_EFAULT;
    int id = pipe_alloc();
    if (id < 0)
        return id;
    int rfd = fds_alloc(cur->fds, PFD_PIPE_R, id, 0);
    if (rfd < 0) {
        pipe_destroy(id);
        return rfd;
    }
    int wfd = fds_alloc(cur->fds, PFD_PIPE_W, id, 0);
    if (wfd < 0) {
        fds_close(cur->fds, rfd);
        pipe_destroy(id);
        return wfd;
    }
    int pair[2] = { rfd, wfd };
    if (!copy_to_user_buf(upair, pair, sizeof pair)) {
        fds_close(cur->fds, rfd);
        fds_close(cur->fds, wfd);
        pipe_destroy(id);
        return WC_EFAULT;
    }
    return 0;
}

static int64_t sys_stat(uint64_t upath, uint64_t uout)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (!user_ptr_ok(uout, sizeof(struct wc_stat), 1))
        return WC_EFAULT;
    struct wc_stat st;
    int64_t r = vfs_stat(path, &st);
    if (r < 0)
        return r;
    return copy_to_user_buf(uout, &st, sizeof st) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_mkdir_path(const char *path, uint64_t mode)
{
    int64_t r = vfs_mkdir(path);
    if (r == 0 && (mode & 0777u) != 0) {
        struct proc *cur = proc_current_proc();
        uint32_t um = cur ? (cur->umask & 0777u) : 0022u;
        (void)vfs_chmod(path, (uint32_t)(mode & 0777u) & ~um);
    }
    return r;
}

static int64_t sys_mkdir(uint64_t upath, uint64_t mode)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    return sys_mkdir_path(path, mode);
}

static int64_t sys_rmdir(uint64_t upath)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_rmdir(path);
}

static int64_t sys_readdir(uint64_t upath, uint64_t index, uint64_t uout)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (!user_ptr_ok(uout, sizeof(struct wc_dirent), 1))
        return WC_EFAULT;
    struct wc_dirent de;
    int64_t r = vfs_readdir(path, index, &de);
    if (r < 0)
        return r;
    return copy_to_user_buf(uout, &de, sizeof de) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_chmod(uint64_t upath, uint64_t mode)
{
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    return vfs_chmod(path, (uint32_t)(mode & 07777u));
}

/* --- mmap / munmap / mprotect (v0.1.488) -------------------------------- */
static int64_t sys_mmap_impl(uint64_t addr, uint64_t len, uint64_t prot,
                             uint64_t flags, uint64_t fd, uint64_t off)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    if (len == 0 || (off & 0xFFFULL) != 0)
        return WC_EINVAL;
    if ((flags & WC_MAP_SHARED) && (flags & WC_MAP_PRIVATE))
        return WC_EINVAL;
    int anon = (flags & WC_MAP_ANONYMOUS) != 0;
    int vfd = -1;
    if (!anon) {
        if (fd >= PROC_FD_MAX)
            return WC_EBADF;
        struct pfd *pf = fds_get(cur->fds, (int)fd);
        if (pf == NULL)
            return WC_EBADF;
        if (pf->kind != PFD_VFS)
            return WC_EACCES;
        if ((flags & WC_MAP_SHARED) && (prot & WC_PROT_WRITE) &&
            (pf->flags & WC_O_ACCMODE) == WC_O_RDONLY)
            return WC_EACCES;
        vfd = pf->arg;
    }
    return proc_mmap_region(cur, addr, len, prot, flags, vfd, off);
}

static int64_t sys_munmap_impl(uint64_t addr, uint64_t len)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    return proc_munmap_region(cur, addr, len);
}

static int64_t sys_mprotect_impl(uint64_t addr, uint64_t len, uint64_t prot)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    return proc_mprotect_region(cur, addr, len, prot);
}

static int64_t sys_msync_impl(uint64_t addr, uint64_t len, uint64_t flags)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    return proc_msync_region(cur, addr, len, flags);
}

/* --- fcntl (v0.1.492) -------------------------------------------------- */
static int lock_range_for(struct proc *cur, int vfd, const struct wc_flock *fl,
                          int64_t *start, int64_t *end)
{
    if (fl->l_whence < WC_SEEK_SET || fl->l_whence > WC_SEEK_END)
        return WC_EINVAL;
    int64_t base = 0;
    if (fl->l_whence == WC_SEEK_CUR) {
        int64_t cur_off = vfs_seek(vfd, 0, WC_SEEK_CUR);
        if (cur_off < 0)
            return (int)cur_off;
        base = cur_off;
    } else if (fl->l_whence == WC_SEEK_END) {
        int64_t sz = vfs_size(vfd);
        if (sz < 0)
            return (int)sz;
        base = sz;
    }
    int64_t st = base + fl->l_start;
    int64_t en;
    if (fl->l_len == 0) {
        en = 0x7FFFFFFFFFFFFFFFLL;
    } else {
        int64_t ln = fl->l_len;
        if (ln < 0) {
            st = st + ln;
            en = st - ln;
        } else {
            en = st + ln;
            if (en < st)
                en = 0x7FFFFFFFFFFFFFFFLL;
        }
    }
    if (st < 0)
        return WC_EINVAL;
    *start = st;
    *end = en;
    (void)cur;
    return 0;
}

static int64_t sys_fcntl_impl(struct syscall_frame *f, uint64_t fd, uint64_t cmd,
                              uint64_t arg)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_EPERM;
    if (fd >= PROC_FD_MAX)
        return WC_EBADF;
    struct pfd *pf = fds_get(cur->fds, (int)fd);
    if (pf == NULL)
        return WC_EBADF;

    switch (cmd) {
    case WC_F_DUPFD:
        return fds_dup_from(cur->fds, (int)fd, (int)arg);
    case WC_F_GETFD:
        return pf->fdflags;
    case WC_F_SETFD:
        pf->fdflags = (int)(arg & WC_FD_CLOEXEC);
        return 0;
    case WC_F_GETFL: {
        int fl = 0;
        if (pf->kind == PFD_VFS) {
            fl = pf->flags & (WC_O_ACCMODE | WC_O_NONBLOCK);
            int live = vfs_get_status_flags(pf->arg);
            if (live > 0)
                fl |= live;
        } else if (pf->kind == PFD_PIPE_R) {
            fl = WC_O_RDONLY;
        } else if (pf->kind == PFD_PIPE_W) {
            fl = WC_O_WRONLY;
        } else if (pf->kind == PFD_CONSOLE) {
            fl = pf->arg == 0 ? WC_O_RDONLY : WC_O_WRONLY;
        } else if (pf->kind == PFD_SOCK) {
            fl = WC_O_RDWR;
        }
        fl |= pf->flags & WC_O_NONBLOCK;
        return fl;
    }
    case WC_F_SETFL: {
        uint64_t keep = (uint64_t)pf->flags &
                        ~(uint64_t)(WC_O_APPEND | WC_O_NONBLOCK);
        pf->flags = (int)(keep | (arg & (WC_O_APPEND | WC_O_NONBLOCK)));
        if (pf->kind == PFD_VFS) {
            int r = vfs_set_status_flags(pf->arg, (uint64_t)pf->flags);
            if (r < 0)
                return r;
        }
        return 0;
    }
    case WC_F_GETLK:
    case WC_F_SETLK:
    case WC_F_SETLKW: {
        if (pf->kind != PFD_VFS)
            return WC_EINVAL;
        if (arg == 0 || !user_ptr_ok(arg, sizeof(struct wc_flock),
                                     cmd == WC_F_SETLK || cmd == WC_F_SETLKW))
            return WC_EFAULT;
        struct wc_flock fl;
        if (!copy_from_user_buf(&fl, arg, sizeof fl))
            return WC_EFAULT;
        if (fl.l_type != WC_F_RDLCK && fl.l_type != WC_F_WRLCK &&
            fl.l_type != WC_F_UNLCK)
            return WC_EINVAL;
        uint64_t key = 0;
        int kr = vfs_file_key(pf->arg, &key);
        if (kr < 0)
            return kr;
        int64_t st = 0, en = 0;
        int rr = lock_range_for(cur, pf->arg, &fl, &st, &en);
        if (rr < 0)
            return rr;
        if (cmd == WC_F_GETLK) {
            for (int i = 0; i < WC_LOCK_MAX; i++) {
                struct wc_kern_lock *l = &wc_locks[i];
                if (!l->used || l->key != key || l->pid == cur->pid)
                    continue;
                if (!lock_overlap(st, en, l->start, l->end))
                    continue;
                if (fl.l_type == WC_F_RDLCK && l->type == WC_F_RDLCK)
                    continue;
                fl.l_type = (int16_t)l->type;
                fl.l_pid = l->pid;
                fl.l_start = l->start;
                fl.l_len = l->end == 0x7FFFFFFFFFFFFFFFLL ? 0 : l->end - l->start;
                fl.l_whence = WC_SEEK_SET;
                if (!copy_to_user_buf(arg, &fl, sizeof fl))
                    return WC_EFAULT;
                return 0;
            }
            fl.l_type = WC_F_UNLCK;
            if (!copy_to_user_buf(arg, &fl, sizeof fl))
                return WC_EFAULT;
            return 0;
        }
        if (fl.l_type == WC_F_UNLCK) {
            for (int i = 0; i < WC_LOCK_MAX; i++) {
                struct wc_kern_lock *l = &wc_locks[i];
                if (l->used && l->key == key && l->pid == cur->pid &&
                    lock_overlap(st, en, l->start, l->end))
                    l->used = 0;
            }
            unix_fcntl_grant_waiters(key);
            return 0;
        }
        if (lock_conflicts(key, cur->pid, fl.l_type, st, en)) {
            if (cmd != WC_F_SETLKW)
                return WC_EAGAIN;
            if (f == NULL || !proc_scheduler_active())
                return WC_EAGAIN;
            int slot = -1;
            for (int w = 0; w < WC_LOCK_WAIT_MAX; w++)
                if (!wc_waiters[w].used) { slot = w; break; }
            if (slot < 0)
                return WC_ENOSPC;
            wc_waiters[slot].used = 1;
            wc_waiters[slot].key = key;
            wc_waiters[slot].pid = cur->pid;
            wc_waiters[slot].type = fl.l_type;
            wc_waiters[slot].start = st;
            wc_waiters[slot].end = en;
            cur->fcntl_armed = 1;
            proc_fcntl_block(f);
            return PROC_SWITCHED;
        }
        for (int i = 0; i < WC_LOCK_MAX; i++) {
            struct wc_kern_lock *l = &wc_locks[i];
            if (l->used && l->key == key && l->pid == cur->pid &&
                lock_overlap(st, en, l->start, l->end))
                l->used = 0;
        }
        for (int i = 0; i < WC_LOCK_MAX; i++) {
            if (wc_locks[i].used)
                continue;
            wc_locks[i].used = 1;
            wc_locks[i].key = key;
            wc_locks[i].pid = cur->pid;
            wc_locks[i].type = fl.l_type;
            wc_locks[i].start = st;
            wc_locks[i].end = en;
            return 0;
        }
        return WC_ENOSPC;
    }
    default:
        return WC_EINVAL;
    }
}

/* --- poll / select (v0.1.488) ------------------------------------------ */
static int fd_revents(struct proc *cur, int fd, int want_read, int want_write)
{
    struct pfd *pf = fds_get(cur->fds, fd);
    if (pf == NULL)
        return WC_POLLNVAL;
    int r = 0;
    if (pf->kind == PFD_CONSOLE) {
        if (pf->arg == 0) {
            if (want_read && keyboard_pending(cur->pid))
                r |= WC_POLLIN;
        } else if (want_write) {
            r |= WC_POLLOUT;
        }
        return r;
    }
    if (pf->kind == PFD_VFS) {
        if (want_read)
            r |= WC_POLLIN;
        if (want_write && (pf->flags & WC_O_ACCMODE) != WC_O_RDONLY)
            r |= WC_POLLOUT;
        return r;
    }
    if (pf->kind == PFD_PIPE_R) {
        if (!pipe_valid(pf->arg))
            return WC_POLLNVAL;
        if (want_read) {
            if (pipe_count(pf->arg) > 0)
                r |= WC_POLLIN;
            else if (pipe_writers(pf->arg) == 0)
                r |= WC_POLLHUP;
        }
        return r;
    }
    if (pf->kind == PFD_PIPE_W) {
        if (!pipe_valid(pf->arg))
            return WC_POLLNVAL;
        if (pipe_readers(pf->arg) == 0)
            r |= WC_POLLERR | WC_POLLHUP;
        else if (want_write && pipe_count(pf->arg) < PIPE_BUF_SIZE)
            r |= WC_POLLOUT;
        return r;
    }
    if (pf->kind == PFD_SOCK) {
        if (want_read && wc_recv_ready(pf->arg))
            r |= WC_POLLIN;
        if (want_write && wc_send_ready(pf->arg))
            r |= WC_POLLOUT;
        return r;
    }
    return WC_POLLNVAL;
}

static int64_t poll_timeout(uint64_t ms)
{
    if (ms == 0)
        return 0;
    if ((int64_t)ms < 0 || ms > 60000)
        ms = 60000;
    return (int64_t)ms;
}

static int poll_req_want_read(const struct wc_pollfd *p)
{
    return (p->events & (WC_POLLIN | WC_POLLRDNORM)) != 0;
}
static int poll_req_want_write(const struct wc_pollfd *p)
{
    return (p->events & (WC_POLLOUT | WC_POLLWRNORM)) != 0;
}

static int poll_req_revents(struct proc *p, const struct wc_pollfd *req)
{
    return fd_revents(p, req->fd, poll_req_want_read(req),
                      poll_req_want_write(req));
}

/* Count ready events for a process's saved poll/select request without
 * touching its user memory. Used by the wake-up path from other processes. */
int unix_poll_ready(struct proc *p)
{
    if (p == NULL || !p->poll_armed)
        return 0;
    int ready = 0;
    for (int i = 0; i < p->poll_n; i++) {
        const struct wc_pollfd *req = &p->poll_req[i];
        int rev = poll_req_revents(p, req);
        if (p->poll_is_select) {
            if (poll_req_want_read(req) &&
                (rev & (WC_POLLIN | WC_POLLHUP | WC_POLLERR)))
                ready++;
            if (poll_req_want_write(req) &&
                (rev & (WC_POLLOUT | WC_POLLERR)))
                ready++;
        } else if (rev != 0) {
            ready++;
        }
    }
    return ready;
}

/* Finish a poll()/select() that blocked. The waiter's CR3 is live again, so
 * recompute readiness, copy revents/fdsets back, and put the count in rax. */
void unix_poll_resume(struct proc *q, struct syscall_frame *f)
{
    if (q == NULL || f == NULL)
        return;
    q->poll_armed = 0;
    if (q->poll_is_select) {
        uint64_t rout = 0, wout = 0;
        int64_t count = 0;
        for (int i = 0; i < q->poll_n; i++) {
            const struct wc_pollfd *req = &q->poll_req[i];
            int rev = poll_req_revents(q, req);
            unsigned fd = (unsigned)req->fd;
            if (fd >= 64)
                continue;
            if (poll_req_want_read(req) &&
                (rev & (WC_POLLIN | WC_POLLHUP | WC_POLLERR))) {
                rout |= 1ULL << fd;
                count++;
            }
            if (poll_req_want_write(req) &&
                (rev & (WC_POLLOUT | WC_POLLERR))) {
                wout |= 1ULL << fd;
                count++;
            }
        }
        int bad = 0;
        if (q->poll_ur != 0 && !copy_to_user_buf(q->poll_ur, &rout, sizeof rout))
            bad = 1;
        if (q->poll_uw != 0 && !copy_to_user_buf(q->poll_uw, &wout, sizeof wout))
            bad = 1;
        if (q->poll_ue != 0) {
            uint64_t eout = 0;
            if (!copy_to_user_buf(q->poll_ue, &eout, sizeof eout))
                bad = 1;
        }
        f->rax = bad ? (uint64_t)(int64_t)WC_EFAULT : (uint64_t)count;
    } else {
        int64_t ready = 0;
        int bad = 0;
        for (int i = 0; i < q->poll_n; i++) {
            struct wc_pollfd req = q->poll_req[i];
            int rev = poll_req_revents(q, &req);
            req.revents = (int16_t)rev;
            if (rev != 0)
                ready++;
            uint64_t dst = q->poll_user_fds + (uint64_t)i * sizeof(req) +
                           offsetof(struct wc_pollfd, revents);
            if (!copy_to_user_buf(dst, &req.revents, sizeof req.revents))
                bad = 1;
        }
        f->rax = bad ? (uint64_t)(int64_t)WC_EFAULT : (uint64_t)ready;
    }
    q->poll_n = 0;
    q->poll_is_select = 0;
    q->poll_user_fds = 0;
    q->poll_ur = q->poll_uw = q->poll_ue = 0;
    q->poll_deadline = 0;
    q->blocked_on = BLOCK_NONE;
}

static int64_t sys_poll_impl(struct syscall_frame *f, uint64_t ufds,
                             uint64_t nfds, int64_t timeout_ms)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    if (nfds > PROC_FD_MAX)
        return WC_EINVAL;
    int64_t ready = 0;
    for (uint64_t i = 0; i < nfds; i++) {
        struct wc_pollfd p;
        if (!copy_from_user_buf(&p, ufds + i * sizeof p, sizeof p))
            return WC_EFAULT;
        p.revents = (int16_t)poll_req_revents(cur, &p);
        cur->poll_req[i] = p;
        if (p.revents != 0)
            ready++;
        if (!copy_to_user_buf(ufds + i * sizeof p + offsetof(struct wc_pollfd, revents),
                              &p.revents, sizeof p.revents))
            return WC_EFAULT;
    }
    if (ready == 0 && timeout_ms != 0) {
        int64_t ms = poll_timeout((uint64_t)timeout_ms);
        if (ms > 0 && proc_scheduler_active()) {
            uint64_t ticks = (uint64_t)(ms + 9) / 10;
            if (ticks == 0)
                ticks = 1;
            cur->poll_n = (int)nfds;
            cur->poll_is_select = 0;
            cur->poll_user_fds = ufds;
            cur->poll_deadline = timer_ticks() + ticks;
            cur->poll_armed = 1;
            proc_poll_block(f);
            return PROC_SWITCHED;
        }
    }
    cur->poll_n = 0;
    cur->poll_armed = 0;
    return ready;
}

static int64_t sys_select_impl(struct syscall_frame *f, uint64_t nfds,
                               uint64_t ur, uint64_t uw, uint64_t ue,
                               uint64_t utv)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_ENOSYS;
    (void)f;
    if (nfds > 64)
        nfds = 64;
    uint64_t rin = 0, win = 0;
    if (ur != 0 && !copy_from_user_buf(&rin, ur, sizeof rin))
        return WC_EFAULT;
    if (uw != 0 && !copy_from_user_buf(&win, uw, sizeof win))
        return WC_EFAULT;
    uint64_t rout = 0, wout = 0;
    int64_t count = 0;
    int k = 0;
    for (uint64_t fd = 0; fd < nfds; fd++) {
        int want_read = (rin >> fd) & 1;
        int want_write = (win >> fd) & 1;
        if (!want_read && !want_write)
            continue;
        if (fd >= PROC_FD_MAX)
            continue;
        struct wc_pollfd req;
        req.fd = (int32_t)fd;
        req.events = (int16_t)((want_read ? WC_POLLIN : 0) |
                               (want_write ? WC_POLLOUT : 0));
        req.revents = 0;
        int rev = fd_revents(cur, (int)fd, want_read, want_write);
        req.revents = (int16_t)rev;
        cur->poll_req[k++] = req;
        if (want_read && (rev & (WC_POLLIN | WC_POLLHUP | WC_POLLERR))) {
            rout |= 1ULL << fd;
            count++;
        }
        if (want_write && (rev & (WC_POLLOUT | WC_POLLERR))) {
            wout |= 1ULL << fd;
            count++;
        }
    }
    if (ur != 0 && !copy_to_user_buf(ur, &rout, sizeof rout))
        return WC_EFAULT;
    if (uw != 0 && !copy_to_user_buf(uw, &wout, sizeof wout))
        return WC_EFAULT;
    if (ue != 0) {
        uint64_t eout = 0;
        if (!copy_to_user_buf(ue, &eout, sizeof eout))
            return WC_EFAULT;
    }
    if (count == 0) {
        int64_t ms = 0;
        if (utv == 0) {
            ms = 60000;
        } else {
            struct wc_timeval tv;
            if (!copy_from_user_buf(&tv, utv, sizeof tv))
                return WC_EFAULT;
            if (tv.tv_sec > 60) tv.tv_sec = 60;
            if (tv.tv_sec < 0) tv.tv_sec = 0;
            if (tv.tv_usec < 0) tv.tv_usec = 0;
            if (tv.tv_usec > 999999) tv.tv_usec = 999999;
            ms = tv.tv_sec * 1000 + (tv.tv_usec + 999) / 1000;
        }
        if (ms > 0 && proc_scheduler_active()) {
            uint64_t ticks = (uint64_t)(ms + 9) / 10;
            if (ticks == 0)
                ticks = 1;
            cur->poll_n = k;
            cur->poll_is_select = 1;
            cur->poll_ur = ur;
            cur->poll_uw = uw;
            cur->poll_ue = ue;
            cur->poll_user_fds = 0;
            cur->poll_deadline = timer_ticks() + ticks;
            cur->poll_armed = 1;
            proc_poll_block(f);
            return PROC_SWITCHED;
        }
    }
    cur->poll_n = 0;
    cur->poll_armed = 0;
    return count;
}

static int64_t sys_getenv(uint64_t uname, uint64_t ubuf, uint64_t len)
{
    char name[128];
    int64_t n = copy_user_path(uname, name, sizeof name);
    if (n < 0)
        return n;
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    char val[PROC_ENV_VALUE];
    int r = proc_env_get(name, val, (int)sizeof val);
    if (r < 0)
        return r;
    uint64_t need = strlen(val) + 1;
    if (len < need)
        return WC_ERANGE;
    if (!user_ptr_ok(ubuf, need, 1))
        return WC_EFAULT;
    return copy_to_user_buf(ubuf, val, need) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_setenv(uint64_t uname, uint64_t uvalue)
{
    char name[128];
    int64_t n = copy_user_path(uname, name, sizeof name);
    if (n < 0)
        return n;
    if (uvalue == 0)
        return proc_env_set(name, NULL);
    char value[PROC_ENV_VALUE];
    n = copy_user_cstr(uvalue, value, sizeof value, 1);
    if (n < 0)
        return n;
    return proc_env_set(name, value);
}

static int64_t sys_getenv_at(uint64_t index, uint64_t ubuf, uint64_t len)
{
    /* index is an int in proc_env_at(); a raw 0x100000000 must not truncate
     * to slot 0 and hand back the first variable. */
    if (index > 0x7FFFFFFFULL)
        return WC_EINVAL;
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    char tmp[PROC_ENV_NAME + PROC_ENV_VALUE + 2];
    int r = proc_env_at((int)index, tmp, (int)sizeof tmp);
    if (r < 0)
        return r;
    uint64_t need = strlen(tmp) + 1;
    if (len < need)
        return WC_ERANGE;
    if (!user_ptr_ok(ubuf, need, 1))
        return WC_EFAULT;
    return copy_to_user_buf(ubuf, tmp, need) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_chdir(uint64_t upath)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL)
        return WC_EPERM;
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(upath, path, sizeof path);
    if (n < 0)
        return n;
    if (unixfs_isdir(path) != 1)
        return unixfs_exists(path) ? WC_ENOTDIR : WC_ENOENT;
    return proc_setcwd(path);
}

static int64_t sys_getcwd(uint64_t ubuf, uint64_t len)
{
    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    const char *cwd = proc_getcwd();
    uint64_t need = strlen(cwd) + 1;
    if (len < need)
        return WC_ERANGE;
    if (!user_ptr_ok(ubuf, need, 1))
        return WC_EFAULT;
    return copy_to_user_buf(ubuf, cwd, need) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_lseek(uint64_t fd, uint64_t off, uint64_t whence)
{
    struct proc *cur = proc_current_proc();
    if (cur == NULL) {
        if (whence > WC_SEEK_END)
            return WC_EINVAL;
        return vfs_seek((int)fd, (int64_t)off, (int)whence);
    }
    struct pfd *pf = fds_get(cur->fds, fd_arg(fd));
    if (pf == NULL)
        return WC_EBADF;
    if (pf->kind != PFD_VFS)
        return WC_ESPIPE;
    if (whence > WC_SEEK_END)
        return WC_EINVAL;
    return vfs_seek(pf->arg, (int64_t)off, (int)whence);
}

static int64_t sys_uname(uint64_t uout)
{
    if (!user_ptr_ok(uout, sizeof(struct wc_utsname), 1))
        return WC_EFAULT;
    struct wc_utsname u;
    memset(&u, 0, sizeof u);
    const char *vals[6] = {
        "Linux", procfs_hostname(), WC_VERSION, "WindClone Unix #1",
        "x86_64", procfs_domainname()
    };
    char *fields[6] = { u.sysname, u.nodename, u.release, u.version,
                        u.machine, u.domain };
    for (int i = 0; i < 6; i++) {
        unsigned l = (unsigned)strlen(vals[i]);
        if (l > 64) l = 64;
        memcpy(fields[i], vals[i], l);
        fields[i][l] = '\0';
    }
    return copy_to_user_buf(uout, &u, sizeof u) ? 0 : (int64_t)WC_EFAULT;
}

static int64_t sys_proc_list(uint64_t uout, uint64_t ucap)
{
    if (ucap > PROC_MAX)
        ucap = PROC_MAX;
    if (ucap == 0)
        return 0;
    if (!user_ptr_ok(uout, ucap * sizeof(struct wc_proc_entry), 1))
        return WC_EFAULT;
    static struct wc_proc_entry lists[SMP_MAX_CPUS][PROC_MAX];
    struct wc_proc_entry *list = lists[smp_cpu_id()];
    int n = proc_list_entries(list, (int)ucap);
    if (n > 0 && !copy_to_user_buf(uout, list, (uint64_t)n * sizeof list[0]))
        return WC_EFAULT;
    return n;
}

static char exec_argbuf_cpu[SMP_MAX_CPUS][USER_ARG_MAX][USER_PATH_MAX];
static const char *exec_argv_cpu[SMP_MAX_CPUS][USER_ARG_MAX];
static char exec_envbuf_cpu[SMP_MAX_CPUS][PROC_ENV_MAX][PROC_ENV_NAME + PROC_ENV_VALUE + 2];
static const char *exec_env_cpu[SMP_MAX_CPUS][PROC_ENV_MAX];
#define exec_argbuf (exec_argbuf_cpu[smp_cpu_id()])
#define exec_argv (exec_argv_cpu[smp_cpu_id()])
#define exec_envbuf (exec_envbuf_cpu[smp_cpu_id()])
#define exec_env (exec_env_cpu[smp_cpu_id()])

static int64_t sys_exec(struct syscall_frame *f)
{
    if (!proc_scheduler_active() || proc_current_proc() == NULL)
        return WC_EPERM;
    char path[USER_PATH_MAX];
    int64_t n = copy_user_path_resolved(f->rdi, path, sizeof path);
    if (n < 0)
        return n;

    if (f->rsi > USER_ARG_MAX)
        return WC_EINVAL;
    int argc = (int)f->rsi;
    uint64_t uargv = f->rdx;
    if (argc > 0) {
        if (!user_ptr_ok(uargv, (uint64_t)argc * 8, 0))
            return WC_EFAULT;
        for (int a = 0; a < argc; a++) {
            uint64_t ua = *(const uint64_t *)(uintptr_t)(uargv + (uint64_t)a * 8);
            if (!user_ptr_ok(ua, 1, 0))
                return WC_EFAULT;
            size_t j = 0;
            int done = 0;
            for (; j + 1 < USER_PATH_MAX; j++) {
                if (!user_ptr_ok(ua + j, 1, 0))
                    break;
                exec_argbuf[a][j] = *(const char *)(uintptr_t)(ua + j);
                if (exec_argbuf[a][j] == '\0') { done = 1; break; }
            }
            if (!done)
                return WC_EINVAL;
            exec_argv[a] = exec_argbuf[a];
        }
    }

    int envc = 0;
    uint64_t uenvp = f->r10;
    if (uenvp != 0) {
        for (; envc < PROC_ENV_MAX; envc++) {
            uint64_t slot = uenvp + (uint64_t)envc * 8;
            if (!user_ptr_ok(slot, 8, 0))
                return WC_EFAULT;
            uint64_t us = *(const uint64_t *)(uintptr_t)slot;
            if (us == 0)
                break;
            if (!user_ptr_ok(us, 1, 0))
                return WC_EFAULT;
            size_t j = 0;
            int done = 0;
            for (; j + 1 < sizeof exec_envbuf[0]; j++) {
                if (!user_ptr_ok(us + j, 1, 0))
                    break;
                exec_envbuf[envc][j] = *(const char *)(uintptr_t)(us + j);
                if (exec_envbuf[envc][j] == '\0') { done = 1; break; }
            }
            if (!done)
                return WC_EINVAL;
            exec_env[envc] = exec_envbuf[envc];
        }
    }

    /* #! scripts: run the interpreter with the script path as an extra
     * argument, as the kernel does on Unix. One optional interpreter argument
     * is accepted; the line is limited to 126 bytes. */
    {
        int sfd = (int)vfs_open(path);
        if (sfd >= 0) {
            char line[128];
            int64_t got = vfs_pread(sfd, line, sizeof line - 1, 0);
            vfs_close(sfd);
            if (got >= 2 && line[0] == '#' && line[1] == '!') {
                int e = 2;
                while (e < (int)got && line[e] != '\n' && line[e] != '\r') e++;
                int p0 = 2;
                while (p0 < e && (line[p0] == ' ' || line[p0] == '\t')) p0++;
                int p1 = p0;
                while (p1 < e && line[p1] != ' ' && line[p1] != '\t') p1++;
                if (p1 <= p0 || p1 - p0 >= USER_PATH_MAX)
                    return WC_ENOEXEC;
                static char shebang_cpu[SMP_MAX_CPUS][3][USER_PATH_MAX];
                static const char *shebang_argv_cpu[SMP_MAX_CPUS][USER_ARG_MAX];
                char (*shebang)[USER_PATH_MAX] = shebang_cpu[smp_cpu_id()];
                const char **shebang_argv = shebang_argv_cpu[smp_cpu_id()];
                for (int k = 0; k < p1 - p0; k++) shebang[0][k] = line[p0 + k];
                shebang[0][p1 - p0] = '\0';
                int q0 = p1;
                while (q0 < e && (line[q0] == ' ' || line[q0] == '\t')) q0++;
                int has_opt = 0;
                if (q0 < e) {
                    has_opt = 1;
                    for (int k = 0; k < e - q0; k++) shebang[1][k] = line[q0 + k];
                    shebang[1][e - q0] = '\0';
                }
                int l = 0;
                while (path[l] != '\0' && l < USER_PATH_MAX - 1) { shebang[2][l] = path[l]; l++; }
                shebang[2][l] = '\0';
                int need = argc + 2 + has_opt;
                if (need > USER_ARG_MAX)
                    return WC_EINVAL;
                int na = 0;
                shebang_argv[na++] = shebang[0];
                if (has_opt) shebang_argv[na++] = shebang[1];
                shebang_argv[na++] = shebang[2];
                for (int k = 1; k < argc; k++) shebang_argv[na++] = exec_argv[k];
                for (int k = 0; k < l; k++) path[k] = shebang[0][k];
                path[l] = '\0';
                argc = na;
                for (int k = 0; k < na; k++) exec_argv[k] = shebang_argv[k];
            }
        }
    }

    int rc = proc_exec(f, path, argc, exec_argv,
                       uenvp != 0 ? exec_env : NULL, envc);
    if (rc < 0)
        return rc;
    return 0;              /* proc_exec already rewrote the syscall frame */
}

/* Finish a pipe read/write that blocked. Called by wakeup_deliver() once the
 * reader's/writer's own page tables are live again. */
void unix_pipe_resume(struct proc *q, struct syscall_frame *f)
{
    int is_write = q->pipe_wait == 2;
    int id = q->pipe_id;
    uint64_t ubuf = q->pipe_buf;
    uint64_t len = q->pipe_len;
    q->pipe_armed = 0;
    q->pipe_wait = 0;
    q->pipe_id = -1;
    q->pipe_buf = 0;
    q->pipe_len = 0;

    if (is_write) {
        if (len > PIPE_BUF_SIZE)
            len = PIPE_BUF_SIZE;
        if (len == 0 || !copy_from_user_buf(sys_bounce, ubuf, len)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            return;
        }
        int64_t wn = pipe_try_write(id, sys_bounce, len);
        if (wn > 0) {
            proc_pipe_wake(id, 0);
            proc_poll_notify();
        }
        f->rax = (uint64_t)wn;
        return;
    }

    if (len > USER_BUF_MAX)
        len = USER_BUF_MAX;
    if (len == 0) {
        f->rax = 0;
        return;
    }
    if (!user_ptr_ok(ubuf, len, 1)) {
        f->rax = (uint64_t)(int64_t)WC_EFAULT;
        return;
    }
    int64_t n = pipe_try_read(id, sys_bounce, len);
    if (n > 0 && !copy_to_user_buf(ubuf, sys_bounce, (uint64_t)n))
        n = WC_EFAULT;
    if (n > 0) {
        proc_pipe_wake(id, 1);
        proc_poll_notify();
    }
    f->rax = (uint64_t)n;
}

/* --- attentes reseau (0.1.883) ----------------------------------------- */

static int sys_net_ready(int kind, int fd)
{
    switch (kind) {
    case NET_WAIT_RECV:
        return wc_recv_ready(fd);
    case NET_WAIT_SEND:
        return wc_send_ready(fd);
    case NET_WAIT_ACCEPT:
        return wc_accept_ready(fd);
    case NET_WAIT_CONNECT:
        return wc_tcp_connected(fd) != 0;
    default:
        return 1;
    }
}

int unix_net_ready(struct proc *p)
{
    if (!p->net_armed)
        return 1;
    return sys_net_ready(p->net_wait_kind, p->net_fd);
}

/* Termine dans le contexte du processus reveille (son CR3 est actif) le
 * SYS_RECV/SYS_SEND/SYS_ACCEPT/SYS_CONNECT mis en attente par proc_net_block. */
void unix_net_resume(struct proc *q, struct syscall_frame *f)
{
    int kind = q->net_wait_kind;
    int fd = q->net_fd;
    uint64_t buf = q->net_buf;
    int len = (int)q->net_len;
    uint64_t done = q->net_done;
    uint64_t deadline = q->net_deadline;
    q->net_armed = 0;
    q->net_wait_kind = 0;
    q->net_fd = -1;
    q->net_buf = 0;
    q->net_len = 0;
    q->net_done = 0;
    q->net_deadline = 0;

    int expired = deadline != 0 && timer_ticks() >= deadline;
    int ready = sys_net_ready(kind, fd);
    if (!ready && expired) {
        if (kind == NET_WAIT_SEND && done > 0)
            f->rax = done;
        else
            f->rax = (uint64_t)(int64_t)WC_EAGAIN;
        return;
    }

    switch (kind) {
    case NET_WAIT_RECV: {
        int r = wc_recv(fd, (void *)(uintptr_t)buf, len);
        if (wc_is_stream(fd)) {
            if (r == -1)
                r = 0;
            else if (r == -2)
                r = WC_EPIPE;
            else if (r == 0)
                r = WC_EAGAIN;
        }
        f->rax = (uint64_t)(int64_t)r;
        break;
    }
    case NET_WAIT_SEND: {
        int r = wc_send(fd, (const void *)(uintptr_t)buf, len);
        if (r > 0)
            f->rax = done + (uint64_t)r;
        else if (r < 0)
            f->rax = (uint64_t)(int64_t)r;
        else
            f->rax = done > 0 ? done : (uint64_t)(int64_t)WC_EAGAIN;
        break;
    }
    case NET_WAIT_ACCEPT: {
        struct wc_sockaddr peer;
        int r = wc_accept(fd, &peer);
        if (r >= 0)
            r = sock_fd_wrap(q, r);
        if (r >= 0 && buf != 0) {
            struct wc_udp_addr from;
            from.ip = peer.addr;
            from.port = peer.port;
            from.reserved = 0;
            if (!copy_to_user_buf(buf, &from, sizeof from)) {
                (void)fds_close(q->fds, r);
                r = WC_EFAULT;
            }
        }
        f->rax = (uint64_t)(int64_t)r;
        break;
    }
    case NET_WAIT_CONNECT: {
        int st = wc_tcp_connected(fd);
        f->rax = st == 1 ? 0 : (uint64_t)(int64_t)WC_EAGAIN;
        break;
    }
    default:
        f->rax = (uint64_t)(int64_t)WC_EAGAIN;
        break;
    }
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
    tls_set_http2(secure ? 1 : 0);
    int queued = secure ? net_start_https_post(path, "net/fetched", body, (int)blen)
                        : net_start_post(path, "net/fetched", body, (int)blen);
    return queued ? 0 : WC_EAGAIN;
}

static int64_t sys_cookie_ctl(uint64_t op, uint64_t a, uint64_t b, uint64_t c)
{
    if (op == 0)
        return http_cookie_count();
    if (op == 1) {
        char name[32], domain[64], value[96], out[256];
        if (!http_cookie_get((int)a, name, (int)sizeof name, domain,
                             (int)sizeof domain, value, (int)sizeof value))
            return 0;
        int n = 0;
        const char *parts[3] = { name, value, domain };
        for (int k = 0; k < 3; k++) {
            for (const char *q = parts[k]; *q && n < (int)sizeof out - 2; q++) {
                if (*q == '\t' || *q == '\n') continue;
                out[n++] = *q;
            }
            if (k < 2 && n < (int)sizeof out - 1) out[n++] = (k == 0 || k == 1) ? '\t' : '\n';
        }
        if (n < (int)sizeof out - 1) out[n++] = '\n';
        out[n] = '\0';
        if (c == 0 || (int)c <= n) return WC_ERANGE;
        if (!user_ptr_ok(b, (uint64_t)n + 1, 1)) return WC_EFAULT;
        if (!copy_to_user_buf(b, out, (uint64_t)n + 1)) return WC_EFAULT;
        return n;
    }
    if (op == 2)
        return http_cookie_delete((int)a);
    if (op == 3) {
        char host[96];
        int64_t r = copy_user_path(a, host, sizeof host);
        if (r < 0) return r;
        return http_cookie_clear_site(host);
    }
    if (op == 4)
        return http_cookie_clear_all();
    return WC_EINVAL;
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
    tls_set_http2(secure ? 1 : 0);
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

    tls_set_http2(secure ? 1 : 0);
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
static char spawn_argbuf_cpu[SMP_MAX_CPUS][USER_ARG_MAX][USER_PATH_MAX];
static const char *spawn_argv_cpu[SMP_MAX_CPUS][USER_ARG_MAX];
#define spawn_argbuf (spawn_argbuf_cpu[smp_cpu_id()])
#define spawn_argv (spawn_argv_cpu[smp_cpu_id()])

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

/* --- Lot 0.1.842 : sockets et outils reseau ---------------------------- */
static uint64_t net_ticks_deadline(int timeout_ms)
{
    if (timeout_ms <= 0)
        return timer_ticks();
    return timer_ticks() + (uint64_t)((timeout_ms + 9) / 10);
}

/* Un tour d'attente reseau : on pompe ce qui est arrive, puis on dort jusqu'au
 * prochain tick pour que le reseau utilisateur de QEMU recoive le CPU. */
static void net_wait_slice(void)
{
    net_visit();
    dns_visit();
    if (!net_want_poll()) {
        __asm__ volatile("sti; hlt");
    } else {
        __asm__ volatile("pause");    /* transfert actif : pas de pas de 10 ms */
    }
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
        f->rax = (uint64_t)sys_write(f, f->rdi, f->rsi, f->rdx);
        break;

    case SYS_READ: {
        /* fd 0 is the keyboard when it is still the console slot. If the
         * process redirected or piped fd 0 (PFD_VFS/PFD_PIPE_R), fall through
         * to the ordinary descriptor read below. */
        int fd0_console = 1;
        struct proc *curp = proc_current_proc();
        if (curp != NULL) {
            struct pfd *pf0 = fds_get(curp->fds, 0);
            if (pf0 == NULL) {
                f->rax = (uint64_t)WC_EBADF;
                break;
            }
            if (pf0->kind != PFD_CONSOLE || pf0->arg != 0)
                fd0_console = 0;
        }
        if (f->rdi == 0 && fd0_console) {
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
        f->rax = (uint64_t)sys_read(f, f->rdi, f->rsi, f->rdx);
        break;
    }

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

    case SYS_OPENAT:
        f->rax = (uint64_t)sys_openat_sys(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_FSTATAT:
        f->rax = (uint64_t)sys_fstatat_sys(f->rdi, f->rsi, f->rdx, f->r10);
        break;

    case SYS_FCHMODAT:
        f->rax = (uint64_t)sys_fchmodat_sys(f->rdi, f->rsi, f->rdx, f->r10);
        break;

    case SYS_FCHOWNAT:
        f->rax = (uint64_t)sys_fchownat_sys(f->rdi, f->rsi, f->rdx, f->r10,
                                            f->r8);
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
        disk_sync_all();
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

    case SYS_COOKIE_CTL:
        f->rax = (uint64_t)sys_cookie_ctl(f->rdi, f->rsi, f->rdx, f->r10);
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

    case SYS_WM_CAPTION:
        f->rax = (uint64_t)desktop_window_caption((int)proc_current_pid(), (int)f->rdi);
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
        if (f->rdi > 0x7FFFFFFFULL) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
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

    case SYS_READ_NB: {
        struct proc *curp = proc_current_proc();
        int fd0_console = 1;
        if (curp != NULL) {
            struct pfd *pf0 = fds_get(curp->fds, 0);
            if (pf0 != NULL && (pf0->kind != PFD_CONSOLE || pf0->arg != 0))
                fd0_console = 0;
        }
        if (f->rdi == 0 && fd0_console) {
            uint64_t rn = f->rdx > USER_BUF_MAX ? USER_BUF_MAX : f->rdx;
            if (!user_ptr_ok(f->rsi, rn, 1)) {
                f->rax = (uint64_t)WC_EFAULT;
                break;
            }
            proc_input_nonblock(f, f->rsi, rn);
        } else {
            f->rax = (uint64_t)sys_read(NULL, f->rdi, f->rsi, f->rdx);
        }
        break;
    }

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
        {
            int is_stream = (shell_pipe_bound() || shell_input_bound()) ? 1 : 0;
            struct proc *curp = proc_current_proc();
            if (curp != NULL) {
                struct pfd *pf0 = fds_get(curp->fds, 0);
                if (pf0 != NULL &&
                    (pf0->kind == PFD_PIPE_R || pf0->kind == PFD_VFS))
                    is_stream = 1;
            }
            f->rax = (uint64_t)is_stream;
        }
        break;

    case SYS_SCHED_YIELD:
        /* Cooperative switch: proc_yield() replaces *f with the next process's
         * context (and loads its CR3), so the stub's iretq resumes *that*
         * program. Do not touch f after this — it no longer describes the
         * caller. The yielding process sees 0 when it is later resumed. */
        proc_yield(f);
        break;

    case SYS_SCHED_YIELD_PURE:
        /* Same handoff as SYS_SCHED_YIELD, but skips the idle-visit budget
         * (0.1.818): /bin/schedbench measures pure ring-3 switch latency. */
        proc_yield_pure(f);
        break;

    case SYS_SPAWN:
        f->rax = (uint64_t)sys_spawn(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_WAITPID: {
        int wr = proc_waitpid(f, (int)f->rdi, f->rsi, (int)f->rdx);
        if (wr != PROC_SWITCHED)
            f->rax = (uint64_t)(int64_t)wr;
        break;
    }

    case SYS_SETPGID:
        f->rax = (uint64_t)proc_setpgid((int)f->rdi, (int)f->rsi);
        break;

    case SYS_GETPGID:
        f->rax = (uint64_t)proc_getpgid((int)f->rdi);
        break;

    case SYS_TCSETPGRP:
        proc_tty_set_fg((int)f->rsi);
        f->rax = 0;
        break;

    case SYS_TCGETPGRP:
        f->rax = (uint64_t)proc_tty_get_fg();
        break;

    case SYS_WAIT: {
        /* The one call that may not return into the caller: proc_wait() either
         * reaps a zombie right here (result in rax, ordinary return) or saves
         * this frame and switches, so the iretq below resumes *another*
         * process and this call "returns" only when a child's exit wakes it.
         * After a switch, f holds the next process's context: leave rax alone. */
        int wr = proc_wait(f, f->rdi);
        if (wr != PROC_SWITCHED)
            f->rax = (uint64_t)(int64_t)wr;
        break;
    }

    case SYS_KILL: {
        /* Ending somebody else is a table edit, not a switch — the victim is by
         * definition not on the CPU, so the call returns into the killer with
         * 0 or -WC_ESRCH/-WC_EINVAL like any other. The exception is self-kill:
         * proc_kill() routes that through the exit arm and never returns, so
         * the assignment below simply does not happen for the caller. Negative
         * pid names a process group, zero the caller's own group. */
        int kpid = (int)f->rdi;
        int ksig = (int)f->rsi;
        struct proc *kcur = proc_current_proc();
        if (kpid < -1)
            f->rax = (uint64_t)proc_signal_group(-kpid, ksig);
        else if (kpid == 0 && kcur != NULL)
            f->rax = (uint64_t)proc_signal_group(kcur->pgid, ksig);
        else
            f->rax = (uint64_t)proc_kill(kpid, ksig, f);
        break;
    }

    case SYS_EXIT:
        /* Under the scheduler, exit retires the process and moves on; it only
         * "returns" into the next context. Outside it (a shell command) there
         * is no table, so unwind to the single-program caller as before. */
        if (proc_scheduler_active())
            proc_exit(f, (int)f->rdi);
        else
            usermode_exit((int)f->rdi);
        break;

    case SYS_FORK:
        f->rax = (uint64_t)(int64_t)proc_fork(f);
        break;

    case SYS_EXEC:
        {
            int64_t er = sys_exec(f);
            if (er < 0)
                f->rax = (uint64_t)er;
        }
        break;

    case SYS_PIPE:
        f->rax = (uint64_t)sys_pipe(f->rdi);
        break;

    case SYS_DUP: {
        struct proc *curp = proc_current_proc();
        f->rax = (uint64_t)(curp ? fds_dup(curp->fds, fd_arg(f->rdi), -1)
                                 : WC_EBADF);
        break;
    }

    case SYS_DUP2: {
        struct proc *curp = proc_current_proc();
        if (f->rsi >= (uint64_t)PROC_FD_MAX) {
            f->rax = (uint64_t)(int64_t)WC_EBADF;
            break;
        }
        f->rax = (uint64_t)(curp ? fds_dup(curp->fds, fd_arg(f->rdi), (int)f->rsi)
                                 : WC_EBADF);
        break;
    }

    case SYS_STAT:
        f->rax = (uint64_t)sys_stat(f->rdi, f->rsi);
        break;

    case SYS_MKDIR:
        f->rax = (uint64_t)sys_mkdir(f->rdi, f->rsi);
        break;

    case SYS_RMDIR:
        f->rax = (uint64_t)sys_rmdir(f->rdi);
        break;

    case SYS_READDIR:
        f->rax = (uint64_t)sys_readdir(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_CHMOD:
        f->rax = (uint64_t)sys_chmod(f->rdi, f->rsi);
        break;

    case SYS_GETENV:
        f->rax = (uint64_t)sys_getenv(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_SETENV:
        f->rax = (uint64_t)sys_setenv(f->rdi, f->rsi);
        break;

    case SYS_GETENV_AT:
        f->rax = (uint64_t)sys_getenv_at(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_SLEEP:
        f->rax = (uint64_t)(int64_t)proc_sleep(f, f->rdi);
        break;

    case SYS_CHDIR:
        f->rax = (uint64_t)sys_chdir(f->rdi);
        break;

    case SYS_GETCWD:
        f->rax = (uint64_t)sys_getcwd(f->rdi, f->rsi);
        break;

    case SYS_LSEEK:
        f->rax = (uint64_t)sys_lseek(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_UNAME:
        f->rax = (uint64_t)sys_uname(f->rdi);
        break;

    case SYS_PROC_LIST:
        f->rax = (uint64_t)sys_proc_list(f->rdi, f->rsi);
        break;

    case SYS_RENAME: {
        char from[USER_PATH_MAX], to[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, from, sizeof from);
        if (er >= 0)
            er = copy_user_path_resolved(f->rsi, to, sizeof to);
        f->rax = er < 0 ? (uint64_t)er : (uint64_t)vfs_rename(from, to);
        break;
    }

    case SYS_ACCESS: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) {
            f->rax = (uint64_t)er;
            break;
        }
        uint64_t mode = f->rsi;
        if ((mode & ~(uint64_t)(WC_R_OK | WC_W_OK | WC_X_OK)) != 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        struct wc_stat st;
        int64_t sr = vfs_stat(path, &st);
        if (sr < 0) {
            f->rax = (uint64_t)sr;
            break;
        }
        struct proc *ap = proc_current_proc();
        uint32_t au = ap ? ap->uid : 0u;
        uint32_t ag = ap ? ap->gid : 0u;
        int want = 0;
        if (mode & WC_R_OK) want |= PERM_R;
        if (mode & WC_W_OK) want |= PERM_W;
        if (mode & WC_X_OK) want |= PERM_X;
        int ok = perm_check(st.mode, st.uid, st.gid, au, ag, want);
        f->rax = ok ? 0 : (uint64_t)(int64_t)WC_EACCES;
        break;
    }

    case SYS_TRUNCATE: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) {
            f->rax = (uint64_t)er;
            break;
        }
        f->rax = (uint64_t)vfs_truncate(path, f->rsi);
        break;
    }

    case SYS_FSYNC: {
        struct proc *curp = proc_current_proc();
        int fd = fd_arg(f->rdi);
        struct pfd *pf = curp != NULL ? fds_get(curp->fds, fd) : NULL;
        if (curp == NULL || fd < 0 || fd >= PROC_FD_MAX ||
            curp->fds[fd].kind == PFD_FREE)
            f->rax = (uint64_t)(int64_t)WC_EBADF;
        else if (pf != NULL && pf->kind == PFD_VFS)
            f->rax = (uint64_t)vfs_fsync(pf->arg);
        else
            f->rax = 0;
        break;
    }

    case SYS_LSTAT: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        if (!user_ptr_ok(f->rsi, sizeof(struct wc_stat), 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        struct wc_stat st;
        int64_t r = vfs_lstat(path, &st);
        if (r < 0) { f->rax = (uint64_t)r; break; }
        f->rax = copy_to_user_buf(f->rsi, &st, sizeof st) ? 0
                                                           : (uint64_t)(int64_t)WC_EFAULT;
        break;
    }

    case SYS_SYMLINK: {
        char target[192], linkpath[USER_PATH_MAX];
        int64_t er = copy_user_path(f->rdi, target, sizeof target);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_resolved(f->rsi, linkpath, sizeof linkpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_symlink(target, linkpath);
        break;
    }

    case SYS_READLINK: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        uint64_t len = f->rdx;
        if (len == 0 || f->rsi == 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        char tbuf[192];
        int64_t r = vfs_readlink(path, tbuf, sizeof tbuf);
        if (r < 0) { f->rax = (uint64_t)r; break; }
        uint64_t n = (uint64_t)r;
        if (n > len) n = len;
        if (!copy_to_user_buf(f->rsi, tbuf, (size_t)n)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        char zero = '\0';
        if (n < len)
            (void)copy_to_user_buf(f->rsi + n, &zero, 1);
        f->rax = n;
        break;
    }

    case SYS_CHOWN: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_chown(path, (uint32_t)f->rsi, (uint32_t)f->rdx);
        break;
    }

    case SYS_LCHOWN: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_lchown(path, (uint32_t)f->rsi, (uint32_t)f->rdx);
        break;
    }

    case SYS_UMASK: {
        struct proc *cur = proc_current_proc();
        uint32_t old = cur ? cur->umask : 0022u;
        if (cur != NULL && f->rdi != (uint64_t)-1)
            cur->umask = (uint32_t)f->rdi & 0777u;
        f->rax = old;
        break;
    }

    case SYS_SETPRIORITY: {
        int spid = (int)f->rdi;
        int sprio = (int)f->rsi;
        if (spid == 0)
            spid = proc_current_pid();
        struct proc *scur = proc_current_proc();
        if (scur != NULL && scur->uid != 0) {
            if (spid != scur->pid && proc_uid_of_pid(spid) != scur->uid) {
                f->rax = (uint64_t)(int64_t)WC_EPERM;
                break;
            }
            if (sprio < scur->priority) {
                f->rax = (uint64_t)(int64_t)WC_EPERM;
                break;
            }
        }
        f->rax = (uint64_t)(int64_t)proc_set_priority(spid, sprio);
        break;
    }

    case SYS_MEM_LIMIT: {
        /* Per-process address-space limit in bytes: 0 queries, -1 restores
         * the default (no explicit limit), a positive value rounds up to a
         * page.  Returns the previous/current limit in bytes. */
        struct proc *mp = proc_current_proc();
        if (mp == NULL) {
            f->rax = (uint64_t)(int64_t)WC_EPERM;
            break;
        }
        uint64_t old = mp->mem_limit;
        uint64_t arg = f->rdi;
        if (arg == 0) {
            f->rax = old;
            break;
        }
        if (arg == (uint64_t)-1) {
            mp->mem_limit = 0;
            f->rax = old;
            break;
        }
        if (arg < 4096ULL || arg > (1ULL << 30)) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        mp->mem_limit = (arg + 4095ULL) & ~4095ULL;
        serial_write("mem_limit: pid ");
        serial_write_dec((uint64_t)mp->pid);
        serial_write(" bytes ");
        serial_write_dec(mp->mem_limit);
        serial_write("\n");
        f->rax = old;
        break;
    }

    case SYS_CPU_LIMIT: {
        /* Per-process CPU budget in 100 Hz ticks: 0 queries, -1 restores the
         * default (PROC_CPU_LIMIT_TICKS), a positive value sets a new cap.
         * Returns the previous/current effective limit. */
        struct proc *cp = proc_current_proc();
        if (cp == NULL) {
            f->rax = (uint64_t)(int64_t)WC_EPERM;
            break;
        }
        uint64_t old = cp->cpu_limit ? cp->cpu_limit
                                     : (uint64_t)PROC_CPU_LIMIT_TICKS;
        uint64_t arg = f->rdi;
        if (arg == 0) {
            f->rax = old;
            break;
        }
        if (arg == (uint64_t)-1) {
            cp->cpu_limit = 0;
            f->rax = old;
            break;
        }
        if (arg < 100ULL || arg > 600000ULL) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        cp->cpu_limit = arg;
        f->rax = old;
        break;
    }

    case SYS_WIN32:
        f->rax = (uint64_t)win32_syscall(f);
        break;

    case SYS_WIN32_RET:
        f->rax = (uint64_t)win32_syscall_ret(f);
        break;

    case SYS_MMAP:
        f->rax = (uint64_t)sys_mmap_impl(f->rdi, f->rsi, f->rdx, f->r10,
                                         f->r8, f->r9);
        break;

    case SYS_MUNMAP:
        f->rax = (uint64_t)sys_munmap_impl(f->rdi, f->rsi);
        break;

    case SYS_MPROTECT:
        f->rax = (uint64_t)sys_mprotect_impl(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_MSYNC:
        f->rax = (uint64_t)sys_msync_impl(f->rdi, f->rsi, f->rdx);
        break;

    case SYS_GETUID: {
        struct proc *up = proc_current_proc();
        f->rax = up ? up->uid : 0u;
        break;
    }

    case SYS_GETGID: {
        struct proc *gp = proc_current_proc();
        f->rax = gp ? gp->gid : 0u;
        break;
    }

    case SYS_RUID: {
        struct proc *rp = proc_current_proc();
        f->rax = rp ? rp->ruid : 0u;
        break;
    }

    case SYS_SETUID: {
        struct proc *sp = proc_current_proc();
        uint32_t want = (uint32_t)f->rdi;
        if (sp == NULL)
            f->rax = (uint64_t)(int64_t)WC_EPERM;
        else if (sp->uid == 0 || want == sp->uid) {
            sp->uid = want;
            sp->ruid = want;
            proc_publish_ids();
            f->rax = 0;
        } else {
            f->rax = (uint64_t)(int64_t)WC_EPERM;
        }
        break;
    }

    case SYS_SETGID: {
        struct proc *sg = proc_current_proc();
        uint32_t want = (uint32_t)f->rdi;
        if (sg == NULL)
            f->rax = (uint64_t)(int64_t)WC_EPERM;
        else if (sg->uid == 0 || want == sg->gid) {
            sg->gid = want;
            proc_publish_ids();
            f->rax = 0;
        } else {
            f->rax = (uint64_t)(int64_t)WC_EPERM;
        }
        break;
    }

    case SYS_STATFS: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) {
            f->rax = (uint64_t)er;
            break;
        }
        if (!user_ptr_ok(f->rsi, sizeof(struct wc_statfs), 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        struct wc_statfs st;
        int64_t r = vfs_statfs(path, &st);
        if (r < 0) {
            f->rax = (uint64_t)r;
            break;
        }
        f->rax = copy_to_user_buf(f->rsi, &st, sizeof st) ? 0
                                                          : (uint64_t)(int64_t)WC_EFAULT;
        break;
    }

    case SYS_DLOPEN: {
        char path[128];
        if (copy_user_cstr(f->rdi, path, sizeof path, 0) < 0) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        f->rax = (uint64_t)elf_dl_open(path);
        break;
    }
    case SYS_DLSYM: {
        char name[128];
        if (copy_user_cstr(f->rsi, name, sizeof name, 0) < 0) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        f->rax = (uint64_t)elf_dl_sym((long)f->rdi, name);
        break;
    }
    case SYS_DLCLOSE:
        f->rax = (uint64_t)elf_dl_close((long)f->rdi);
        break;
    case SYS_RTPLT:
        f->rax = (uint64_t)elf_rt_plt((long)f->rsi, (long)f->rdi);
        break;

    case SYS_POLL:
        f->rax = (uint64_t)sys_poll_impl(f, f->rdi, f->rsi, (int64_t)f->rdx);
        break;

    case SYS_SELECT:
        f->rax = (uint64_t)sys_select_impl(f, f->rdi, f->rsi, f->rdx,
                                           f->r10, f->r8);
        break;

    case SYS_FCNTL: {
        int64_t fr = sys_fcntl_impl(f, f->rdi, f->rsi, f->rdx);
        if (fr != PROC_SWITCHED)
            f->rax = (uint64_t)fr;
        break;
    }

    case SYS_SIGACTION: {
        struct wc_sigaction act, old;
        memset(&act, 0, sizeof act);
        memset(&old, 0, sizeof old);
        if (f->rdi < 1 || f->rdi > 31 || f->rdi == SIGKILL) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        if (f->rsi != 0) {
            if (!copy_from_user_buf(&act, f->rsi, sizeof act)) {
                f->rax = (uint64_t)(int64_t)WC_EFAULT;
                break;
            }
        }
        if (f->rdx != 0 && !user_ptr_ok(f->rdx, sizeof old, 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int r = proc_sigaction_set((int)f->rdi, f->rsi != 0 ? &act : NULL,
                                   f->rdx != 0 ? &old : NULL);
        if (r == 0 && f->rdx != 0 &&
            !copy_to_user_buf(f->rdx, &old, sizeof old))
            r = WC_EFAULT;
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SIGPROCMASK: {
        uint64_t old = 0;
        if (f->rdx != 0 && !user_ptr_ok(f->rdx, sizeof old, 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int r = proc_sigprocmask_set((int)f->rdi, f->rsi,
                                     f->rdx != 0 ? &old : NULL);
        if (r == 0 && f->rdx != 0 &&
            !copy_to_user_buf(f->rdx, &old, sizeof old))
            r = WC_EFAULT;
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SIGSUSPEND: {
        int r = proc_sigsuspend(f, f->rdi);
        if (r != PROC_SWITCHED)
            f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SIGWAIT: {
        int r = proc_sigwait_block(f, f->rdi, f->rsi);
        if (r != PROC_SWITCHED)
            f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SIGRETURN:
        proc_sigreturn(f);
        break;

    case SYS_LINK: {
        char oldpath[USER_PATH_MAX], newpath[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, oldpath, sizeof oldpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_resolved(f->rsi, newpath, sizeof newpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_link(oldpath, newpath);
        break;
    }

    case SYS_MKFIFO: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = vfs_mkfifo(path);
        if (er == 0) {
            struct proc *cur = proc_current_proc();
            uint32_t um = cur != NULL ? (cur->umask & 0777u) : 022u;
            (void)vfs_chmod(path, 0666u & ~um);
        }
        f->rax = (uint64_t)er;
        break;
    }

    case SYS_MOUNT: {
        char src[USER_PATH_MAX], tgt[USER_PATH_MAX], fstype[32];
        int64_t er = copy_user_path_resolved(f->rdi, src, sizeof src);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_resolved(f->rsi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_cstr(f->rdx, fstype, sizeof fstype, 0);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_mount(src, tgt, fstype, 0);
        break;
    }

    case SYS_MOUNT2: {
        char src[USER_PATH_MAX], tgt[USER_PATH_MAX], fstype[32];
        int64_t er = copy_user_path_resolved(f->rdi, src, sizeof src);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_resolved(f->rsi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_cstr(f->rdx, fstype, sizeof fstype, 0);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_mount(src, tgt, fstype, (uint64_t)f->r10);
        break;
    }

    case SYS_UMOUNT: {
        char tgt[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_umount(tgt, 0);
        break;
    }

    case SYS_UMOUNT2: {
        char tgt[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_umount(tgt, f->rsi != 0);
        break;
    }
    case SYS_MOUNT_FLAGS: {
        char src[USER_PATH_MAX], tgt[USER_PATH_MAX], fstype[32];
        int64_t er = copy_user_path_resolved(f->rdi, src, sizeof src);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_resolved(f->rsi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_cstr(f->rdx, fstype, sizeof fstype, 0);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_mount_flags(src, tgt, fstype, 0,
                                           (int)(f->r10 & 1));
        break;
    }

    case SYS_REMOUNT: {
        char tgt[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, tgt, sizeof tgt);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_remount(tgt, (int)(f->rsi & 1));
        break;
    }

    case SYS_MKNOD: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        uint32_t mode = (uint32_t)f->rsi;
        uint32_t dev = (uint32_t)f->rdx;
        uint32_t major = (dev >> 16) & 0xFFFFu;
        uint32_t minor = dev & 0xFFFFu;
        f->rax = (uint64_t)vfs_mknod(path, mode, major, minor);
        break;
    }

    case SYS_DISK_SCAN:
        disk_rescan();
        f->rax = 0;
        break;

    case SYS_DISK_RELOAD:
        disk_reload_volumes();
        f->rax = 0;
        break;

    /* --- Lot 0.1.842 : le reseau sous WindClone, facon Linux ------------- */
    case SYS_SOCKET: {
        int slot = wc_socket((int)f->rdi, (int)f->rsi, (int)f->rdx);
        f->rax = (uint64_t)(int64_t)sock_fd_wrap(proc_current_proc(), slot);
        break;
    }

    case SYS_BIND: {
        struct proc *cur = proc_current_proc();
        int fd = sock_slot_for(cur, (int)f->rdi);
        if (fd < 0) { f->rax = (uint64_t)(int64_t)fd; break; }
        if (wc_is_unix(fd)) {
            char path[USER_PATH_MAX];
            int64_t er = copy_user_path_resolved(f->rsi, path, sizeof path);
            if (er < 0) { f->rax = (uint64_t)er; break; }
            f->rax = (uint64_t)(int64_t)wc_bind_path(fd, path);
        } else {
            f->rax = (uint64_t)(int64_t)wc_bind(fd, (uint16_t)f->rsi);
        }
        break;
    }

    case SYS_LISTEN: {
        int fd = sock_slot_for(proc_current_proc(), (int)f->rdi);
        f->rax = fd < 0 ? (uint64_t)(int64_t)fd
                        : (uint64_t)(int64_t)wc_listen(fd, (int)f->rsi);
        break;
    }

    case SYS_ACCEPT: {
        struct proc *cur = proc_current_proc();
        int fd = sock_slot_for(cur, (int)f->rdi);
        if (fd < 0) { f->rax = (uint64_t)(int64_t)fd; break; }
        int timeout = (int)f->rdx;
        uint64_t deadline = net_ticks_deadline(timeout);
        struct wc_sockaddr peer;
        int r;
        for (;;) {
            r = wc_accept(fd, &peer);
            if (r != WC_EAGAIN)
                break;
            if (timeout <= 0 || timer_ticks() >= deadline)
                break;
            tcp_pump_all();
            proc_net_block(f, NET_WAIT_ACCEPT, fd, f->rsi, 0, 0, deadline);
        }
        if (r >= 0)
            r = sock_fd_wrap(cur, r);
        if (r >= 0 && f->rsi != 0) {
            struct wc_udp_addr from;
            from.ip = peer.addr;
            from.port = peer.port;
            from.reserved = 0;
            if (!copy_to_user_buf(f->rsi, &from, sizeof from)) {
                if (cur != NULL) (void)fds_close(cur->fds, r);
                else wc_close(r);
                r = WC_EFAULT;
            }
        }
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_CONNECT: {
        struct proc *cur = proc_current_proc();
        int fd = sock_slot_for(cur, (int)f->rdi);
        if (fd < 0) { f->rax = (uint64_t)(int64_t)fd; break; }
        int timeout = (int)f->r10;
        if (wc_is_unix(fd)) {
            char path[USER_PATH_MAX];
            int64_t er = copy_user_path_resolved(f->rsi, path, sizeof path);
            if (er < 0) { f->rax = (uint64_t)er; break; }
            f->rax = (uint64_t)(int64_t)wc_connect_path(fd, path);
            break;
        }
        uint32_t ip = (uint32_t)f->rsi;
        uint16_t port = (uint16_t)f->rdx;
        int r = wc_connect(fd, ip, port);
        if (r == 0 && wc_is_stream(fd)) {
            uint64_t deadline = net_ticks_deadline(timeout);
            for (;;) {
                int st = wc_tcp_connected(fd);
                if (st == 1) { r = 0; break; }
                if (st < 0) { r = WC_EAGAIN; break; }
                if (timeout <= 0 || timer_ticks() >= deadline) { r = WC_EAGAIN; break; }
                tcp_pump_all();
                proc_net_block(f, NET_WAIT_CONNECT, fd, 0, 0, 0, deadline);
            }
        }
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SEND: {
        struct proc *cur = proc_current_proc();
        int fd = sock_slot_for(cur, (int)f->rdi);
        if (fd < 0) { f->rax = (uint64_t)(int64_t)fd; break; }
        uint64_t ubuf = f->rsi;
        int len = (int)f->rdx;
        int timeout = (int)f->r10;
        if (len < 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        /* Copie directe : le tampon utilisateur est valide page par page
         * puis passe tel quel a wc_send(); plus de sys_bounce intermediaire. */
        if (len > 0 && !user_buf_ok(ubuf, (uint64_t)len, 0)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        uint64_t deadline = net_ticks_deadline(timeout);
        int result = 0, done = 0;
        for (;;) {
            while (done < len) {
                int chunk = len - done;
                if (chunk > (int)sizeof sys_bounce)
                    chunk = (int)sizeof sys_bounce;
                int r = wc_send(fd, (const void *)(uintptr_t)(ubuf + (uint64_t)done),
                                chunk);
                if (r > 0) {
                    done += r;
                    /* Segmenter tout de suite : sans ce pompage, les octets
                     * restaient en file jusqu'au prochain tick de 10 ms. */
                    tcp_pump_all();
                    continue;
                }
                if (r < 0 && r != WC_EAGAIN) {
                    result = r;
                    goto send_done;
                }
                break;              /* file pleine : attendre ACK/window */
            }
            if (result != 0 || done >= len) {
                result = result != 0 ? result : done;
                break;
            }
            if (timeout <= 0 || timer_ticks() >= deadline) {
                result = done > 0 ? done : WC_EAGAIN;
                break;
            }
            if (!wc_is_stream(fd) && !wc_is_unix(fd)) {
                net_wait_slice();
                continue;
            }
            uint64_t rem = (uint64_t)(len - done);
            if (rem > sizeof sys_bounce)
                rem = sizeof sys_bounce;
            tcp_pump_all();
            proc_net_block(f, NET_WAIT_SEND, fd, ubuf + (uint64_t)done,
                           rem, (uint64_t)done, deadline);
        }
send_done:
        if (result == 0)
            result = done;
        f->rax = (uint64_t)(int64_t)result;
        break;
    }

    case SYS_RECV: {
        struct proc *cur = proc_current_proc();
        int fd = sock_slot_for(cur, (int)f->rdi);
        if (fd < 0) { f->rax = (uint64_t)(int64_t)fd; break; }
        uint64_t ubuf = f->rsi;
        int cap = (int)f->rdx;
        int timeout = (int)f->r10;
        if (cap <= 0 || !user_ptr_ok(ubuf, 1, 1)) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        /* Copie directe anneau RX -> utilisateur : pas de tampon
         * intermediaire, donc une reception peut couvrir tout l'anneau
         * TCP (0.1.933, telechargement de gros fichiers). */
        if (cap > 65536)
            cap = 65536;
        if (!user_buf_ok(ubuf, (uint64_t)cap, 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        uint64_t deadline = net_ticks_deadline(timeout);
        int result;
        for (;;) {
            /* Copie directe anneau RX -> tampon utilisateur, sans bounce. */
            int r = wc_recv(fd, (void *)(uintptr_t)ubuf, cap);
            if (r > 0) {
                result = r;
                break;
            }
            if (wc_is_stream(fd)) {
                if (r == -1) { result = 0; break; }
                if (r == -2) { result = WC_EPIPE; break; }
            }
            if (r != 0 && r != WC_EAGAIN) {
                result = r;
                break;
            }
            if (timeout <= 0 || timer_ticks() >= deadline) {
                result = WC_EAGAIN;
                break;
            }
            if (!wc_is_stream(fd) && !wc_is_unix(fd)) {
                net_wait_slice();
                continue;
            }
            tcp_pump_all();
            proc_net_block(f, NET_WAIT_RECV, fd, ubuf, (uint64_t)cap, 0,
                           deadline);
        }
        f->rax = (uint64_t)(int64_t)result;
        break;
    }

    case SYS_SENDTO: {
        struct wc_udp_msg msg;
        if (!copy_from_user_buf(&msg, f->rsi, sizeof msg)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        if (msg.len == 0 || msg.len > sizeof sys_bounce) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        if (!copy_from_user_buf(sys_bounce, msg.buf, msg.len)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int sfd = sock_slot_for(proc_current_proc(), (int)f->rdi);
        if (sfd < 0) { f->rax = (uint64_t)(int64_t)sfd; break; }
        if (wc_is_unix(sfd)) {
            char path[USER_PATH_MAX];
            uint64_t ppath = msg.dst_path != 0 ? msg.dst_path
                                               : (uint64_t)msg.dst_ip;
            int64_t er = copy_user_path_resolved(ppath, path, sizeof path);
            if (er < 0) { f->rax = (uint64_t)er; break; }
            int r = wc_sendto_path(sfd, path, sys_bounce, (int)msg.len);
            f->rax = (uint64_t)(int64_t)r;
            break;
        }
        if (msg.dst_port == 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        int r = wc_sendto(sfd, sys_bounce, (int)msg.len,
                          msg.dst_ip, msg.dst_port);
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_RECVFROM: {
        struct wc_recvfrom_req req;
        if (!copy_from_user_buf(&req, f->rsi, sizeof req)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int rfd = sock_slot_for(proc_current_proc(), (int)f->rdi);
        if (rfd < 0) { f->rax = (uint64_t)(int64_t)rfd; break; }
        if (req.buf == 0 || req.cap == 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        int cap = req.cap > sizeof sys_bounce ? (int)sizeof sys_bounce : (int)req.cap;
        uint64_t deadline = net_ticks_deadline(req.timeout_ms);
        int result;
        for (;;) {
            uint32_t sip = 0;
            uint16_t sport = 0;
            int r = wc_recvfrom(rfd, sys_bounce, cap, &sip, &sport);
            if (r > 0) {
                if (!copy_to_user_buf(req.buf, sys_bounce, (uint64_t)r)) {
                    result = WC_EFAULT;
                    break;
                }
                if (req.from != 0) {
                    struct wc_udp_addr from;
                    from.ip = sip;
                    from.port = sport;
                    from.reserved = 0;
                    if (!copy_to_user_buf(req.from, &from, sizeof from)) {
                        result = WC_EFAULT;
                        break;
                    }
                }
                result = r;
                break;
            }
            if (wc_is_stream(rfd) && r == -1) {
                result = 0;
                break;
            }
            if (r != 0 && r != WC_EAGAIN) {
                result = r;
                break;
            }
            if (req.timeout_ms <= 0 || timer_ticks() >= deadline) {
                result = WC_EAGAIN;
                break;
            }
            if (wc_is_unix(rfd)) {
                proc_net_block(f, NET_WAIT_RECV, rfd, req.buf,
                               (uint64_t)cap, 0, deadline);
                continue;
            }
            net_wait_slice();
        }
        f->rax = (uint64_t)(int64_t)result;
        break;
    }

    case SYS_SOCKETPAIR: {
        int fds[2];
        if (f->r10 == 0 || !user_buf_ok(f->r10, 2 * sizeof(int), 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int r = wc_socketpair((int)f->rdi, (int)f->rsi, (int)f->rdx, fds);
        if (r == 0) {
            struct proc *cur = proc_current_proc();
            if (cur != NULL) {
                int a = sock_fd_wrap(cur, fds[0]);
                int b = a < 0 ? a : sock_fd_wrap(cur, fds[1]);
                if (b < 0) {
                    if (a >= 0) (void)fds_close(cur->fds, a);
                    r = b;
                } else {
                    fds[0] = a;
                    fds[1] = b;
                }
            }
        }
        if (r == 0 && !copy_to_user_buf(f->r10, fds, 2 * sizeof(int)))
            r = WC_EFAULT;
        f->rax = (uint64_t)(int64_t)r;
        break;
    }

    case SYS_SOCK_CLOSE: {
        struct proc *cur = proc_current_proc();
        if (cur != NULL) {
            int fd = (int)f->rdi;
            struct pfd *pf = (fd >= 0 && fd < PROC_FD_MAX)
                           ? fds_get(cur->fds, fd) : NULL;
            if (pf != NULL && pf->kind == PFD_SOCK)
                f->rax = (uint64_t)(int64_t)fds_close(cur->fds, fd);
            else
                f->rax = (uint64_t)(int64_t)WC_EBADF;
        } else {
            f->rax = (uint64_t)(int64_t)wc_close((int)f->rdi);
        }
        break;
    }

    case SYS_NET_SOCKETS: {
        struct wc_sock_info out[32];
        int max = (int)f->rsi;
        if (max < 0 || f->rdi == 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        if (max > 32)
            max = 32;
        if (max > 0 && !user_ptr_ok(f->rdi, (uint64_t)max * sizeof out[0], 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        int n = sockets_snapshot(out, max);
        if (n > 0 && !copy_to_user_buf(f->rdi, out, (uint64_t)n * sizeof out[0]))
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
        else
            f->rax = (uint64_t)(int64_t)n;
        break;
    }

    case SYS_NET_GETCONFIG: {
        struct wc_netcfg c;
        memset(&c, 0, sizeof c);
        const uint8_t *ip = net_lease_ip();
        const uint8_t *mk = net_lease_mask();
        const uint8_t *gw = net_lease_gateway();
        const uint8_t *dn = net_dns_server();
        for (int i = 0; i < 4; i++) {
            c.ip[i] = ip[i];
            c.mask[i] = mk[i];
            c.gw[i] = gw[i];
            c.dns[i] = dn[i];
        }
        netnic_mac(c.mac);
        c.dhcp = (uint8_t)(net_dhcp_enabled() ? 1 : 0);
        c.link = (uint8_t)(net_link_up() ? 1 : 0);
        c.up = (uint8_t)(net_card_enabled() ? 1 : 0);
        c.lease_secs = net_lease_secs();
        c.lease_age = (uint32_t)net_lease_age_secs();
        if (!copy_to_user_buf(f->rdi, &c, sizeof c))
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
        else
            f->rax = 0;
        break;
    }

    case SYS_NET_SETCONFIG: {
        struct wc_netcfg c;
        if (!copy_from_user_buf(&c, f->rdi, sizeof c)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        if (c.dhcp) {
            int r = net_dhcp_run(5000);
            f->rax = (uint64_t)(int64_t)(r == 0 ? 0 : WC_EAGAIN);
            break;
        }
        char ips[16], mks[16], gws[16], dns[16];
        net_ip_str(c.ip, ips);
        net_ip_str(c.mask, mks);
        net_ip_str(c.gw, gws);
        net_ip_str(c.dns, dns);
        int r = net_config_set(0, ips, mks, gws, dns);
        if (r != 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        if (net_wait_online(2000) != 0) {
            f->rax = (uint64_t)(int64_t)WC_EAGAIN;
            break;
        }
        f->rax = 0;
        break;
    }

    case SYS_NET_PING: {
        struct wc_ping_req req;
        struct wc_ping_result res;
        if (!copy_from_user_buf(&req, f->rdi, sizeof req)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        req.ip[15] = '\0';
        memset(&res, 0, sizeof res);
        for (int k = 0; k < 10; k++)
            res.rtts[k] = -1;
        int loop = (req.ip[0] == '1' && req.ip[1] == '2' && req.ip[2] == '7' &&
                    req.ip[3] == '.');
        if (!loop && net_wait_online(2000) != 0) {
            f->rax = (uint64_t)(int64_t)WC_EAGAIN;
            break;
        }
        int r = net_ping_ip_rtts(req.ip, req.count, req.timeout_ms, req.size,
                                 req.ttl, &res.sent, &res.recv, &res.rtt_min,
                                 &res.rtt_max, &res.ttl, &res.loopback,
                                 res.rtts, 10);
        if (r != 0) {
            f->rax = (uint64_t)(int64_t)(r == -1 ? WC_EINVAL : WC_EAGAIN);
            break;
        }
        if (!copy_to_user_buf(f->rsi, &res, sizeof res))
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
        else
            f->rax = 0;
        break;
    }

    case SYS_DNS_RESOLVE: {
        char name[128], out[20];
        int64_t er = copy_user_cstr(f->rdi, name, sizeof name, 0);
        if (er < 0) {
            f->rax = (uint64_t)er;
            break;
        }
        int cap = (int)f->rdx;
        if (cap > (int)sizeof out)
            cap = (int)sizeof out;
        if (cap < 8) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        int r = net_dns_lookup(name, out, cap, (int)f->r10);
        if (r != 0) {
            f->rax = (uint64_t)(int64_t)r;
            break;
        }
        uint64_t n = 0;
        while (n + 1 < (uint64_t)cap && out[n] != '\0')
            n++;
        n++;
        if (!copy_to_user_buf(f->rsi, out, n))
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
        else
            f->rax = 0;
        break;
    }


    /* --- symlink dates and *at file calls (0.1.724) ---------------------- */
    case SYS_LUTIMES: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        struct wc_timespec ts[2];
        const struct wc_timespec *tp = NULL;
        if (f->rsi != 0) {
            if (!copy_from_user_buf(ts, f->rsi, sizeof ts)) {
                f->rax = (uint64_t)(int64_t)WC_EFAULT;
                break;
            }
            tp = ts;
        }
        struct wc_utime_resolved spec;
        int ur = wc_utime_resolve(tp, rtc_unix_now(), &spec);
        if (ur < 0) { f->rax = (uint64_t)(int64_t)ur; break; }
        f->rax = (uint64_t)vfs_utimes_at(path, &spec, 1);
        break;
    }

    case SYS_RENAMEAT: {
        char from[USER_PATH_MAX], to[USER_PATH_MAX];
        int64_t er = copy_user_path_at(f->rdi, f->rsi, from, sizeof from);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_at(f->rdx, f->r10, to, sizeof to);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_rename(from, to);
        break;
    }

    case SYS_LINKAT: {
        if (f->r8 != 0) { f->rax = (uint64_t)(int64_t)WC_EINVAL; break; }
        char oldpath[USER_PATH_MAX], newpath[USER_PATH_MAX];
        int64_t er = copy_user_path_at(f->rdi, f->rsi, oldpath, sizeof oldpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_at(f->rdx, f->r10, newpath, sizeof newpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_link(oldpath, newpath);
        break;
    }

    case SYS_SYMLINKAT: {
        char target[192], linkpath[USER_PATH_MAX];
        int64_t er = copy_user_path(f->rdi, target, sizeof target);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        er = copy_user_path_at(f->rsi, f->rdx, linkpath, sizeof linkpath);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)vfs_symlink(target, linkpath);
        break;
    }

    case SYS_READLINKAT: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_at(f->rdi, f->rsi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        uint64_t len = f->r10;
        if (len == 0 || f->rdx == 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        char tbuf[192];
        int64_t r = vfs_readlink(path, tbuf, sizeof tbuf);
        if (r < 0) { f->rax = (uint64_t)r; break; }
        uint64_t n = (uint64_t)r;
        if (n > len) n = len;
        if (!copy_to_user_buf(f->rdx, tbuf, (size_t)n)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        char zero = '\0';
        if (n < len)
            (void)copy_to_user_buf(f->rdx + n, &zero, 1);
        f->rax = n;
        break;
    }

    case SYS_MKDIRAT: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_at(f->rdi, f->rsi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        f->rax = (uint64_t)sys_mkdir_path(path, f->rdx);
        break;
    }

    case SYS_UNLINKAT: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_at(f->rdi, f->rsi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        if (f->rdx == 0)
            f->rax = (uint64_t)vfs_remove(path);
        else if (f->rdx == (uint64_t)WC_AT_REMOVEDIR)
            f->rax = (uint64_t)vfs_rmdir(path);
        else
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
        break;
    }

    /* --- timestamps and descriptor-based metadata (0.1.697) ------------ */
    case SYS_UTIMENSAT: {
        char path[USER_PATH_MAX];
        int64_t er = copy_user_path_resolved(f->rdi, path, sizeof path);
        if (er < 0) { f->rax = (uint64_t)er; break; }
        if ((f->rdx & ~(uint64_t)WC_AT_SYMLINK_NOFOLLOW) != 0) {
            f->rax = (uint64_t)(int64_t)WC_EINVAL;
            break;
        }
        int nofollow = (f->rdx & (uint64_t)WC_AT_SYMLINK_NOFOLLOW) != 0;
        struct wc_timespec ts[2];
        const struct wc_timespec *tp = NULL;
        if (f->rsi != 0) {
            if (!copy_from_user_buf(ts, f->rsi, sizeof ts)) {
                f->rax = (uint64_t)(int64_t)WC_EFAULT;
                break;
            }
            tp = ts;
        }
        struct wc_utime_resolved spec;
        int ur = wc_utime_resolve(tp, rtc_unix_now(), &spec);
        if (ur < 0) { f->rax = (uint64_t)(int64_t)ur; break; }
        f->rax = (uint64_t)vfs_utimes_at(path, &spec, nofollow);
        break;
    }

    case SYS_FUTIMENS: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        struct wc_timespec ts[2];
        const struct wc_timespec *tp = NULL;
        if (f->rsi != 0) {
            if (!copy_from_user_buf(ts, f->rsi, sizeof ts)) {
                f->rax = (uint64_t)(int64_t)WC_EFAULT;
                break;
            }
            tp = ts;
        }
        struct wc_utime_resolved spec;
        int ur = wc_utime_resolve(tp, rtc_unix_now(), &spec);
        if (ur < 0) { f->rax = (uint64_t)(int64_t)ur; break; }
        f->rax = (uint64_t)vfs_utimes_fd((int)vfd, &spec);
        break;
    }

    case SYS_FCHMOD: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        f->rax = (uint64_t)vfs_fchmod((int)vfd, (uint32_t)(f->rsi & 07777u));
        break;
    }

    case SYS_FCHOWN: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        f->rax = (uint64_t)vfs_fchown((int)vfd, (uint32_t)f->rsi,
                                      (uint32_t)f->rdx);
        break;
    }

    case SYS_FTRUNCATE: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        f->rax = (uint64_t)vfs_ftruncate((int)vfd, f->rsi);
        break;
    }

    case SYS_FSTAT: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        if (!user_ptr_ok(f->rsi, sizeof(struct wc_stat), 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        struct wc_stat st;
        int64_t sr = vfs_fstat((int)vfd, &st);
        if (sr < 0) { f->rax = (uint64_t)sr; break; }
        f->rax = copy_to_user_buf(f->rsi, &st, sizeof st) ? 0
                                                          : (uint64_t)(int64_t)WC_EFAULT;
        break;
    }

    case SYS_FSTATFS: {
        int64_t vfd = sys_vfs_fd(f->rdi);
        if (vfd < 0) { f->rax = (uint64_t)vfd; break; }
        if (!user_ptr_ok(f->rsi, sizeof(struct wc_statfs), 1)) {
            f->rax = (uint64_t)(int64_t)WC_EFAULT;
            break;
        }
        struct wc_statfs st;
        int64_t sr = vfs_fstatfs((int)vfd, &st);
        if (sr < 0) { f->rax = (uint64_t)sr; break; }
        f->rax = copy_to_user_buf(f->rsi, &st, sizeof st) ? 0
                                                          : (uint64_t)(int64_t)WC_EFAULT;
        break;
    }

    case SYS_ISATTY: {
        long fd = (long)f->rdi;
        struct proc *cur = proc_current_proc();
        int tty = 0;
        if (cur != NULL) {
            struct pfd *pf = (fd >= 0 && fd < PROC_FD_MAX)
                           ? fds_get(cur->fds, (int)fd) : NULL;
            tty = pf != NULL && pf->kind == PFD_CONSOLE;
        } else {
            tty = fd >= 0 && fd < 3;
        }
        f->rax = (uint64_t)tty;
        break;
    }

    default:
        serial_write("syscall: unknown call ");
        serial_write_dec(f->rax);
        serial_write(" from ring 3\n");
        kerror("SYSCALL unknown %u from pid %d", (unsigned)f->rax,
               proc_current_pid());
        f->rax = (uint64_t)WC_ENOSYS;
        break;
    }

    /* Signal delivery point: a pending unblocked signal is acted on before
     * returning to ring 3, after the syscall result is in the saved frame. */
    if (proc_scheduler_active()) {
        int fsig = proc_signal_check_current(f);
        if (fsig > 0)
            proc_exit(f, -fsig);
    }
}
