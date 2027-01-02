/* WindClone — the program's side of the syscall boundary.
 *
 * A freestanding program has no libc, so these inline wrappers are the whole
 * standard library for now. They are correct only because of one fact
 * about this kernel's entry path, worth stating before anyone "optimises" it:
 *
 *   int 0x80 lands in syscall_stub (src/kernel/stubs.asm), which pushes all
 *   sixteen GPRs, calls C with the frame, and pops them again — so every
 *   register the compiler had live comes back untouched, and so does rflags.
 *   That is why the asm below declares no register clobbers at all. It is NOT
 *   because syscalls are cheap; a kernel that entered with SYSCALL instead
 *   (which overwrites rcx and r11) would need "rcx", "r11" here *and* a
 *   kernel-side promise to preserve rdi/rsi/rdx/r8/r9/r10. See wcabi.h.
 *
 * "memory" is the one clobber that is genuinely required: the kernel writes
 * into the buffer passed to read(), and gcc must not keep a cached copy of
 * those bytes in a register across the call.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCUSER_H
#define WINDCLONE_WCUSER_H

#include "wcabi.h"

#ifdef WC_HOST
long wc_call1(long nr, long a0);
long wc_call2(long nr, long a0, long a1);
long wc_call3(long nr, long a0, long a1, long a2);
long wc_call4(long nr, long a0, long a1, long a2, long a3);
long wc_call5(long nr, long a0, long a1, long a2, long a3, long a4);
long wc_call6(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
#endif

#ifndef WC_HOST
static inline long wc_call1(long nr, long a0)
{
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0)
                     : "memory");
    return ret;
}
#endif

#ifndef WC_HOST
static inline long wc_call2(long nr, long a0, long a1)
{
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1)
                     : "memory");
    return ret;
}
#endif

#ifndef WC_HOST
static inline long wc_call3(long nr, long a0, long a1, long a2)
{
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2)
                     : "memory");
    return ret;
}
#endif

static inline long wc_write(long fd, const void *buf, unsigned long len)
{
    return wc_call3(SYS_WRITE, fd, (long)buf, (long)len);
}

static inline long wc_clipboard_set(const void *buf, unsigned long len)
{
    return wc_call3(SYS_CLIPBOARD_SET, 0, (long)buf, (long)len);
}

static inline long wc_clipboard_get(void *buf, unsigned long len)
{
    return wc_call3(SYS_CLIPBOARD_GET, 0, (long)buf, (long)len);
}

static inline long wc_read(long fd, void *buf, unsigned long len)
{
    return wc_call3(SYS_READ, fd, (long)buf, (long)len);
}

static inline long wc_lang(void)
{
    return wc_call1(SYS_LANG, 0);
}

static inline long wc_open(const char *path)
{
    return wc_call1(SYS_OPEN, (long)path);
}

/* The same, with intent. `flags` is the WC_O_* set: 0 for read-only (exactly
 * what wc_open() does), WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC to replace a file,
 * WC_O_WRONLY | WC_O_CREAT without the trunc to write it from byte 0 again (there
 * is no lseek() and no O_APPEND yet, so a descriptor always starts at 0 and a
 * shorter new content leaves the old tail past the end of what was written —
 * which is why saving wants O_TRUNC).
 *
 * This is SYS_OPEN2 and not a second argument on wc_open(), because a program
 * built before this call existed sets rdi and leaves rsi alone: if the old number
 * had grown a parameter, that leftover register would decide whether the program
 * was about to overwrite a file. Errors worth handling: -WC_ENOENT (no such
 * file, and O_CREAT was not asked for), -WC_EPERM (the initrd has that name and
 * it is read-only), -WC_EEXIST (O_CREAT | O_EXCL on a name already there),
 * -WC_ENOSPC (the store is full), -WC_EMFILE (eight descriptors are already
 * open in this process table). */
static inline long wc_open_flags(const char *path, long flags)
{
    return wc_call2(SYS_OPEN2, (long)path, flags);
}

static inline long wc_close(long fd)
{
    return wc_call1(SYS_CLOSE, fd);
}

/* One entry of the archive, by index. Returns 0 when `out` holds a name, and
 * -WC_ENOENT past the last file — which is how a caller loop finds the end
 * without a separate "how many" call. The kernel copies the whole struct into
 * the buffer below, so it must be a real `struct wc_dirent`, not a pointer to
 * something the compiler may lay out differently. */
static inline long wc_getdirent(unsigned long index, struct wc_dirent *out)
{
    return wc_call2(SYS_GETDIRENT, (long)index, (long)out);
}

/* The calling process's id — the one thing a program cannot read from its own
 * address space and has to ask the kernel for. */
static inline long wc_getpid(void)
{
    return wc_call1(SYS_GETPID, 0);
}

/* The pid of whoever the table says owns us *right now*. It is the only number
 * here that can change during a program's life: if the process that spawned us
 * dies first, the kernel re-parents us to its adopter (the shell, pid 1) and this
 * call starts answering that instead. An orphan is therefore able to witness its
 * own adoption from ring 3 rather than take the kernel's log line on trust. */
static inline long wc_getppid(void)
{
    return wc_call1(SYS_GETPPID, 0);
}

/* The kernel's own record of the last address it fetched — "10.0.2.2:8080/page"
 * as tcp.c put it on the wire, not a string this program can invent. 0 fills
 * buf with the NUL-terminated text; -WC_ENOENT means nothing has been fetched
 * yet, and an address bar that prints "no request" on that error is honest in a
 * way a bar that prints nothing is not. */
static inline long wc_net_addr(char *buf, unsigned long len)
{
    return wc_call2(SYS_NET_ADDR, (long)buf, (long)len);
}

/* The kernel's one-line TLS summary for the last handshake, or -WC_ENOENT when
 * there was none. A browser that printed "encrypted" without asking would be
 * painting a belief; this asks the module that did the handshake. */
static inline long wc_net_tls(char *buf, unsigned long len)
{
    return wc_call2(SYS_NET_TLS, (long)buf, (long)len);
}

/* Start one navigation through the kernel's own HTTP/TLS client. `url` is the
 * path put in the GET line, `secure` selects the TLS port. Returns 0 once the
 * request is queued; the caller then yields while wc_net_busy() is 1, because
 * only the kernel's idle loop can pump the emulated network. The result lands
 * in /net/fetched. */
static inline long wc_fetch(const char *url, long secure)
{
    return wc_call2(SYS_FETCH, (long)url, secure ? 1 : 0);
}

#ifndef WC_HOST
static inline long wc_call5(long nr, long a0, long a1, long a2, long a3,
                            long a4)
{
    register long r10 __asm__("r10") = a3;
    register long r8 __asm__("r8") = a4;
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2),
                       "r"(r10), "r"(r8)
                     : "memory");
    return ret;
}
#endif

#ifndef WC_HOST
static inline long wc_call6(long nr, long a0, long a1, long a2, long a3,
                            long a4, long a5)
{
    register long r10 __asm__("r10") = a3;
    register long r8 __asm__("r8") = a4;
    register long r9 __asm__("r9") = a5;
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2),
                       "r"(r10), "r"(r8), "r"(r9)
                     : "memory");
    return ret;
}
#endif

#ifndef WC_HOST
static inline long wc_call4(long nr, long a0, long a1, long a2, long a3)
{
    register long r10 __asm__("r10") = a3;
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(nr), "D"(a0), "S"(a1), "d"(a2), "r"(r10)
                     : "memory");
    return ret;
}
#endif

/* Range GET through the kernel HTTP/TLS client. `start` and `end` are byte
 * offsets, inclusive. The selected body lands in /net/fetched. */
static inline long wc_fetch_range(const char *url, long secure,
                                  unsigned long long start,
                                  unsigned long long end)
{
    return wc_call4(SYS_FETCH_RANGE, (long)url, secure ? 1 : 0,
                    (long)start, (long)end);
}

/* POST a form body through the kernel HTTP/TLS client. */
static inline long wc_fetch_post(const char *url, long secure,
                                 const char *body, unsigned long len)
{
    return wc_call4(SYS_FETCH_POST, (long)url, secure ? 1 : 0,
                    (long)body, (long)len);
}

/* Fullscreen for this program's window: 1 on, 0 restored, <0 no window. */
static inline long wc_wm_fullscreen(void)
{
    return wc_call1(SYS_WM_FULLSCREEN, 0);
}

/* Caption buttons for a frameless program window: 0 minimise, 1 max/restore. */
static inline long wc_wm_caption(long action)
{
    return wc_call1(SYS_WM_CAPTION, action);
}

/* Pointer snapshot and click latch for this program's window. */
static inline long wc_wm_pointer(struct wc_pointer_info *out)
{
    return wc_call1(SYS_WM_POINTER, (long)out);
}

/* Wheel delta accumulated for this program's window (positive = up). */
static inline long wc_wm_wheel(void)
{
    return wc_call1(SYS_WM_WHEEL, 0);
}

/* Structured result of the last kernel fetch. */
static inline long wc_net_status(struct wc_net_status *out)
{
    return wc_call1(SYS_NET_STATUS, (long)out);
}

/* 1 when a valid session cookie applies to this URL, 0 otherwise. */
static inline long wc_cookie_session(const char *url, char *name,
                                     unsigned long len)
{
    return wc_call3(SYS_COOKIE_SESSION, (long)url, (long)name, (long)len);
}

/* Cookie jar control: op 0 count, 1 get(idx, buf, cap), 2 delete(idx),
 * 3 clear site(host), 4 clear all. */
static inline long wc_cookie_ctl(long op, long a, long b, long c)
{
    return wc_call4(SYS_COOKIE_CTL, op, a, b, c);
}

static inline long wc_audio_tone(unsigned hz, unsigned ms)
{
    return wc_call2(SYS_AUDIO_TONE, (long)hz, (long)ms);
}

static inline long wc_audio_pcm(const void *samples, unsigned len, unsigned rate)
{
    return wc_call3(SYS_AUDIO_PCM, (long)samples, (long)len, (long)rate);
}

static inline long wc_audio_pcm16(const void *samples, unsigned len, unsigned rate)
{
    return wc_call3(SYS_AUDIO_PCM16, (long)samples, (long)len, (long)rate);
}

static inline long wc_audio_pcm16_async(const void *samples, unsigned len, unsigned rate)
{
    return wc_call3(SYS_AUDIO_PCM16_ASYNC, (long)samples, (long)len, (long)rate);
}

/* Append samples to the continuous PCM stream queue. Returns 0 on success. */
static inline long wc_audio_pcm16_append(const void *samples, unsigned len,
                                         unsigned rate)
{
    return wc_call3(SYS_AUDIO_PCM16_APPEND, (long)samples, (long)len,
                    (long)rate);
}

static inline long wc_audio_pcm16_poll(void)
{
    return wc_call1(SYS_AUDIO_PCM16_POLL, 0);
}

static inline long wc_audio_pcm16_pos(void)
{
    return wc_call1(SYS_AUDIO_PCM16_POS, 0);
}

/* v0.1.247: audio control/WAV playback, UDP sockets and process statistics. */
static inline long wc_audio_info(struct wc_audio_info *out)
{
    return wc_call1(SYS_AUDIO_INFO, (long)out);
}

static inline long wc_audio_play(const void *pcm, unsigned long len,
                                 unsigned long rate)
{
    return wc_call3(SYS_AUDIO_PCM, (long)pcm, (long)len, (long)rate);
}

static inline long wc_audio_play_wav(const void *wav, unsigned long len)
{
    return wc_call2(SYS_AUDIO_PLAY_WAV, (long)wav, (long)len);
}

static inline long wc_audio_stop(void)
{
    return wc_call1(SYS_AUDIO_STOP, 0);
}

static inline long wc_audio_beep(unsigned hz, unsigned ms)
{
    return wc_call2(SYS_AUDIO_BEEP, (long)hz, (long)ms);
}

static inline long wc_udp_open(unsigned port)
{
    return wc_call1(SYS_UDP_OPEN, (long)port);
}

static inline long wc_udp_send(long sock, unsigned dst_ip, unsigned dst_port,
                               const void *buf, unsigned long len)
{
    struct wc_udp_msg m;
    m.dst_ip = dst_ip;
    m.dst_port = (uint16_t)dst_port;
    m.reserved = 0;
    m.buf = (uint64_t)(unsigned long)buf;
    m.len = (uint64_t)len;
    return wc_call2(SYS_UDP_SEND, sock, (long)&m);
}

static inline long wc_udp_recv(long sock, void *buf, unsigned long cap,
                               struct wc_udp_addr *from)
{
    return wc_call4(SYS_UDP_RECV, sock, (long)buf, (long)cap, (long)from);
}

static inline long wc_udp_close(long sock)
{
    return wc_call1(SYS_UDP_CLOSE, sock);
}

/* --- Lot 0.1.842 : sockets generiques, configuration et outils reseau -----
 * Les appels bloquants prennent un delai en millisecondes : 0 teste une fois
 * et rend -WC_EAGAIN si rien n'est pret, une valeur positive attend jusque
 * la. La pile pompe les trames pendant l'attente. */
static inline long wc_socket(long domain, long type, long protocol)
{
    return wc_call3(SYS_SOCKET, domain, type, protocol);
}

static inline long wc_bind(long sock, long port)
{
    return wc_call2(SYS_BIND, sock, port);
}

/* AF_UNIX: bind sur un chemin du systeme de fichiers. */
static inline long wc_bind_path(long sock, const char *path)
{
    return wc_call2(SYS_BIND, sock, (long)path);
}
static inline long wc_bind_unix(long sock, const char *path)
{
    return wc_bind_path(sock, path);
}

static inline long wc_listen(long sock, long backlog)
{
    return wc_call2(SYS_LISTEN, sock, backlog);
}

static inline long wc_accept(long sock, struct wc_udp_addr *peer, long timeout_ms)
{
    return wc_call3(SYS_ACCEPT, sock, (long)peer, timeout_ms);
}

static inline long wc_connect(long sock, unsigned dst_ip, unsigned dst_port,
                              long timeout_ms)
{
    return wc_call4(SYS_CONNECT, sock, (long)dst_ip, (long)dst_port, timeout_ms);
}

/* AF_UNIX: connect vers un chemin de socket. */
static inline long wc_connect_path(long sock, const char *path, long timeout_ms)
{
    return wc_call4(SYS_CONNECT, sock, (long)path, 0, timeout_ms);
}
static inline long wc_connect_unix(long sock, const char *path, long timeout_ms)
{
    return wc_connect_path(sock, path, timeout_ms);
}

static inline long wc_send(long sock, const void *buf, long len, long timeout_ms)
{
    return wc_call4(SYS_SEND, sock, (long)buf, len, timeout_ms);
}

static inline long wc_recv(long sock, void *buf, long cap, long timeout_ms)
{
    return wc_call4(SYS_RECV, sock, (long)buf, cap, timeout_ms);
}

static inline long wc_sendto(long sock, unsigned dst_ip, unsigned dst_port,
                             const void *buf, unsigned long len)
{
    struct wc_udp_msg m;
    m.dst_ip = dst_ip;
    m.dst_port = (uint16_t)dst_port;
    m.reserved = 0;
    m.buf = (uint64_t)(unsigned long)buf;
    m.len = (uint64_t)len;
    m.dst_path = 0;
    return wc_call2(SYS_SENDTO, sock, (long)&m);
}

/* AF_UNIX: sendto vers un chemin de socket (datagrammes). */
static inline long wc_sendto_path(long sock, const char *path,
                                  const void *buf, unsigned long len)
{
    struct wc_udp_msg m;
    m.dst_ip = 0;
    m.dst_port = 0;
    m.reserved = 0;
    m.buf = (uint64_t)(unsigned long)buf;
    m.len = (uint64_t)len;
    m.dst_path = (uint64_t)(unsigned long)path;
    return wc_call2(SYS_SENDTO, sock, (long)&m);
}
static inline long wc_sendto_unix(long sock, const char *path,
                                  const void *buf, unsigned long len)
{
    return wc_sendto_path(sock, path, buf, len);
}

static inline long wc_socketpair(long domain, long type, long protocol,
                                 int fds[2])
{
    return wc_call4(SYS_SOCKETPAIR, domain, type, protocol, (long)fds);
}

static inline long wc_recvfrom(long sock, void *buf, unsigned long cap,
                               struct wc_udp_addr *from, long timeout_ms)
{
    struct wc_recvfrom_req r;
    r.buf = (uint64_t)(unsigned long)buf;
    r.cap = (uint64_t)cap;
    r.from = (uint64_t)(unsigned long)from;
    r.timeout_ms = (int32_t)timeout_ms;
    r.reserved = 0;
    return wc_call2(SYS_RECVFROM, sock, (long)&r);
}

static inline long wc_sock_close(long sock)
{
    return wc_call1(SYS_SOCK_CLOSE, sock);
}

static inline long wc_net_sockets(struct wc_sock_info *out, long max)
{
    return wc_call2(SYS_NET_SOCKETS, (long)out, max);
}

static inline long wc_net_getconfig(struct wc_netcfg *out)
{
    return wc_call1(SYS_NET_GETCONFIG, (long)out);
}

static inline long wc_net_setconfig(const struct wc_netcfg *in)
{
    return wc_call1(SYS_NET_SETCONFIG, (long)in);
}

static inline long wc_net_ping(const struct wc_ping_req *req,
                               struct wc_ping_result *out)
{
    return wc_call2(SYS_NET_PING, (long)req, (long)out);
}

static inline long wc_dns_resolve(const char *name, char *out,
                                  unsigned long cap, long timeout_ms)
{
    return wc_call4(SYS_DNS_RESOLVE, (long)name, (long)out, (long)cap, timeout_ms);
}

static inline long wc_mount(const char *source, const char *target, const char *fstype)
{
    return wc_call3(SYS_MOUNT, (long)source, (long)target, (long)fstype);
}

static inline long wc_mount_opts(const char *source, const char *target,
                                 const char *fstype, unsigned long quota)
{
    return wc_call4(SYS_MOUNT2, (long)source, (long)target, (long)fstype,
                    (long)quota);
}

static inline long wc_umount(const char *target)
{
    return wc_call1(SYS_UMOUNT, (long)target);
}

static inline long wc_umount_opts(const char *target, long flags)
{
    return wc_call2(SYS_UMOUNT2, (long)target, flags);
}

static inline long wc_isatty(long fd)
{
    return wc_call1(SYS_ISATTY, fd);
}

/* utimensat/futimens and descriptor-based metadata (0.1.697). `times` is two
 * wc_timespec (atime, mtime) or NULL for "both = now"; WC_UTIME_NOW and
 * WC_UTIME_OMIT are accepted in tv_nsec. WC_AT_SYMLINK_NOFOLLOW acts on the
 * link itself; any other flag is refused. */
static inline long wc_utimensat(const char *path, const struct wc_timespec *times,
                                long flags)
{
    return wc_call3(SYS_UTIMENSAT, (long)path, (long)times, flags);
}

/* lutimes(path, times) — never follows the final symbolic link (0.1.724). */
static inline long wc_lutimes(const char *path, const struct wc_timespec *times)
{
    return wc_call2(SYS_LUTIMES, (long)path, (long)times);
}

/* *at calls (0.1.724): dirfd is WC_AT_FDCWD for a path resolved against the
 * current directory.  WindClone cannot open a directory, so another dirfd
 * answers -WC_ENOTDIR (or -WC_EBADF when it names no open descriptor). */
static inline long wc_renameat(long olddirfd, const char *oldpath,
                               long newdirfd, const char *newpath)
{
    return wc_call4(SYS_RENAMEAT, olddirfd, (long)oldpath, newdirfd,
                    (long)newpath);
}

static inline long wc_linkat(long olddirfd, const char *oldpath,
                             long newdirfd, const char *newpath, long flags)
{
    return wc_call5(SYS_LINKAT, olddirfd, (long)oldpath, newdirfd,
                    (long)newpath, flags);
}

static inline long wc_symlinkat(const char *target, long newdirfd,
                                const char *linkpath)
{
    return wc_call3(SYS_SYMLINKAT, (long)target, newdirfd, (long)linkpath);
}

static inline long wc_readlinkat(long dirfd, const char *path, char *buf,
                                 unsigned long len)
{
    return wc_call4(SYS_READLINKAT, dirfd, (long)path, (long)buf, (long)len);
}

static inline long wc_mkdirat(long dirfd, const char *path, long mode)
{
    return wc_call3(SYS_MKDIRAT, dirfd, (long)path, mode);
}

static inline long wc_unlinkat(long dirfd, const char *path, long flags)
{
    return wc_call3(SYS_UNLINKAT, dirfd, (long)path, flags);
}

static inline long wc_fstatfs(long fd, struct wc_statfs *out)
{
    return wc_call2(SYS_FSTATFS, fd, (long)out);
}

/* Directory-relative calls (0.1.791).  A dirfd is WC_AT_FDCWD or a directory
 * descriptor opened with WC_O_DIRECTORY; relative paths resolve against it. */
static inline long wc_openat(long dirfd, const char *path, long flags)
{
    return wc_call3(SYS_OPENAT, dirfd, (long)path, flags);
}

static inline long wc_fstatat(long dirfd, const char *path,
                              struct wc_stat *out, long flags)
{
    return wc_call4(SYS_FSTATAT, dirfd, (long)path, (long)out, flags);
}

static inline long wc_fchmodat(long dirfd, const char *path, long mode,
                               long flags)
{
    return wc_call4(SYS_FCHMODAT, dirfd, (long)path, mode, flags);
}

static inline long wc_fchownat(long dirfd, const char *path, long uid,
                               long gid, long flags)
{
    return wc_call5(SYS_FCHOWNAT, dirfd, (long)path, uid, gid, flags);
}

static inline long wc_futimens(long fd, const struct wc_timespec *times)
{
    return wc_call2(SYS_FUTIMENS, fd, (long)times);
}

static inline long wc_fchmod(long fd, long mode)
{
    return wc_call2(SYS_FCHMOD, fd, mode);
}

static inline long wc_fchown(long fd, long uid, long gid)
{
    return wc_call3(SYS_FCHOWN, fd, uid, gid);
}

static inline long wc_ftruncate(long fd, unsigned long len)
{
    return wc_call2(SYS_FTRUNCATE, fd, (long)len);
}

static inline long wc_fstat(long fd, struct wc_stat *out)
{
    return wc_call2(SYS_FSTAT, fd, (long)out);
}

static inline long wc_proc_info(long pid, struct wc_proc_info *out)
{
    return wc_call2(SYS_PROC_INFO, pid, (long)out);
}

static inline long wc_net_busy(void)
{
    return wc_call1(SYS_NET_BUSY, 0);
}

static inline long wc_net_cancel(void)
{
    return wc_call1(SYS_NET_CANCEL, 0);
}

static inline long wc_remove(const char *path)
{
    return wc_call1(SYS_UNLINK, (long)path);
}

/* Poll the keyboard without sleeping: 0 when no key is waiting. */
static inline long wc_read_nb(long fd, void *buf, unsigned long len)
{
    return wc_call3(SYS_READ_NB, fd, (long)buf, (long)len);
}

/* The kernel's 100 Hz tick counter. */
static inline unsigned long wc_ticks(void)
{
    return (unsigned long)wc_call1(SYS_TICKS, 0);
}

/* The CMOS clock, decoded by the driver rather than guessed by us. 0 fills
 * `out`; -WC_ENOENT means no chip answered at boot, and a program that printed
 * a plausibly-formatted date on that error would not be a clock, it would be a
 * calendar prop. The struct is the kernel's own, so this is a struct copy
 * across the border like getdirent, not a string parse. */
static inline long wc_rtc(struct wc_rtc *out)
{
    return wc_call1(SYS_RTC, (long)out);
}

/* Give the CPU up and come back later. This is the cooperative half of the
 * scheduler: the kernel switches to the next runnable process and returns here
 * as if the call had simply finished. Returns 0. */
static inline long wc_sched_yield(void)
{
    return wc_call1(SYS_SCHED_YIELD, 0);
}

/* Like wc_sched_yield(), but the handoff skips the idle-visit slice budget:
 * the scheduler picks the next READY process directly. Used to measure pure
 * ring-3 switch latency without the idle loop (0.1.818). */
static inline long wc_sched_yield_pure(void)
{
    return wc_call1(SYS_SCHED_YIELD_PURE, 0);
}

/* Start another program from the archive; returns its pid, or a -WC_* error.
 * The new process shares nothing with us but the CPU: it gets its own address
 * space and its own copy of the argv convention we were handed. */
static inline long wc_spawn(const char *path)
{
    return wc_call1(SYS_SPAWN, (long)path);
}

/* The same, with a real command line: argc words from argv[] are copied into
 * the child's address space by the kernel, so the strings may live in our own
 * stack or .rodata — the child never points back at them. */
static inline long wc_spawn_args(const char *path, long argc, char **argv)
{
    return wc_call3(SYS_SPAWN, (long)path, argc, (long)argv);
}

/* Spawn a child and give it its own desktop window. */
static inline long wc_spawn_window(const char *path, long argc, char **argv)
{
    return wc_call3(SYS_SPAWN_WIN, (long)path, argc, (long)argv);
}

/* Block until one of our children exits, then reap it: returns the child's
 * pid and, if code_out is not NULL, stores its exit code through code_out.
 * -WC_ECHILD when there is no child to wait for. This is the call that makes
 * the scheduler a *blocking* one — the CPU goes to another process while we
 * sleep, and this line of user code resumes only when a child dies. */
static inline long wc_wait(int *code_out)
{
    return wc_call1(SYS_WAIT, (long)code_out);
}

/* Does not come back: the kernel unwinds its own copy of this stack frame
 * instead of returning through it. The loop is for the compiler, not the CPU. */
static inline void wc_exit(int code)
{
    wc_call1(SYS_EXIT, code);
    for (;;)
        ;
}

/* End another process. Only SIGKILL exists, and it cannot be caught, blocked
 * or ignored — there is no delivery at all, the victim is simply retired. 0 on
 * success, -WC_ESRCH for a pid that is not alive (including one that already
 * exited and awaits its parent's wait), -WC_EINVAL for another signal.
 *
 * Killing your own pid is how a program exits with "I was killed" as its code;
 * that call does not return, so treat it exactly like wc_exit(). */
static inline long wc_kill(long pid, long sig)
{
    return wc_call2(SYS_KILL, pid, sig);
}

/* Is standard input a pipeline? 1 when the shell ran this program as a stage
 * of `a | b` and bound the previous stage's bytes to fd 0, 0 when fd 0 is the
 * keyboard. This is what lets `find x` and `sort` read stdin when they are
 * given no file - cmd's behaviour - without hanging at a prompt where no
 * end-of-file can ever arrive. It is a fact about how the program was started,
 * so it is a query and not a request, and it never fails. */
static inline long wc_stdin_piped(void)
{
    return wc_call1(SYS_STDIN, 0);
}

/* Flush the VFS state files to the data disk now, so a browser state file
 * written just before an abrupt power-off is on disk at the next boot. */

/* --- Unix/Linux compatibility wrappers (v0.1.467+) -------------------- */
static inline long wc_fork(void)
{
    return wc_call1(SYS_FORK, 0);
}

static inline long wc_exec(const char *path, long argc, char **argv, char **envp)
{
    return wc_call4(SYS_EXEC, (long)path, argc, (long)argv, (long)envp);
}

static inline long wc_pipe(int fds[2])
{
    return wc_call1(SYS_PIPE, (long)fds);
}

static inline long wc_dup(long oldfd)
{
    return wc_call1(SYS_DUP, oldfd);
}

static inline long wc_dup2(long oldfd, long newfd)
{
    return wc_call2(SYS_DUP2, oldfd, newfd);
}

static inline long wc_stat(const char *path, struct wc_stat *st)
{
    return wc_call2(SYS_STAT, (long)path, (long)st);
}

static inline long wc_mkdir(const char *path, long mode)
{
    return wc_call2(SYS_MKDIR, (long)path, mode);
}

static inline long wc_rmdir(const char *path)
{
    return wc_call1(SYS_RMDIR, (long)path);
}

static inline long wc_readdir(const char *path, unsigned long index,
                              struct wc_dirent *out)
{
    return wc_call3(SYS_READDIR, (long)path, (long)index, (long)out);
}

static inline long wc_chmod(const char *path, long mode)
{
    return wc_call2(SYS_CHMOD, (long)path, mode);
}

static inline long wc_getenv(const char *name, char *buf, unsigned long len)
{
    return wc_call3(SYS_GETENV, (long)name, (long)buf, (long)len);
}

static inline long wc_setenv(const char *name, const char *value)
{
    return wc_call2(SYS_SETENV, (long)name, (long)value);
}

static inline long wc_dlopen(const char *path)
{
    return wc_call1(SYS_DLOPEN, (long)path);
}

static inline long wc_dlsym(long handle, const char *name)
{
    return wc_call2(SYS_DLSYM, handle, (long)name);
}

static inline long wc_dlclose(long handle)
{
    return wc_call1(SYS_DLCLOSE, handle);
}

static inline long wc_getenv_at(long index, char *buf, unsigned long len)
{
    return wc_call3(SYS_GETENV_AT, index, (long)buf, (long)len);
}

static inline long wc_sleep(unsigned long ms)
{
    return wc_call1(SYS_SLEEP, (long)ms);
}

static inline long wc_chdir(const char *path)
{
    return wc_call1(SYS_CHDIR, (long)path);
}

static inline long wc_getcwd(char *buf, unsigned long len)
{
    return wc_call2(SYS_GETCWD, (long)buf, (long)len);
}

static inline long wc_lseek(long fd, long off, long whence)
{
    return wc_call3(SYS_LSEEK, fd, off, whence);
}

static inline long wc_uname(struct wc_utsname *out)
{
    return wc_call1(SYS_UNAME, (long)out);
}

static inline long wc_proc_list(struct wc_proc_entry *out, long cap)
{
    return wc_call2(SYS_PROC_LIST, (long)out, cap);
}

static inline long wc_unlink(const char *path)
{
    return wc_call1(SYS_UNLINK, (long)path);
}

static inline long wc_rename(const char *from, const char *to)
{
    return wc_call2(SYS_RENAME, (long)from, (long)to);
}

static inline long wc_access(const char *path, long mode)
{
    return wc_call2(SYS_ACCESS, (long)path, mode);
}

static inline long wc_truncate(const char *path, unsigned long len)
{
    return wc_call2(SYS_TRUNCATE, (long)path, (long)len);
}

static inline long wc_fsync(long fd)
{
    return wc_call1(SYS_FSYNC, fd);
}

static inline long wc_lstat(const char *path, struct wc_stat *st)
{
    return wc_call2(SYS_LSTAT, (long)path, (long)st);
}

static inline long wc_statfs(const char *path, struct wc_statfs *st)
{
    return wc_call2(SYS_STATFS, (long)path, (long)st);
}

static inline long wc_getuid(void)
{
    return wc_call1(SYS_GETUID, 0);
}

static inline long wc_getgid(void)
{
    return wc_call1(SYS_GETGID, 0);
}

static inline long wc_getruid(void)
{
    return wc_call1(SYS_RUID, 0);
}

static inline long wc_setuid(long uid)
{
    return wc_call1(SYS_SETUID, uid);
}

static inline long wc_setgid(long gid)
{
    return wc_call1(SYS_SETGID, gid);
}

static inline long wc_symlink(const char *target, const char *linkpath)
{
    return wc_call2(SYS_SYMLINK, (long)target, (long)linkpath);
}

static inline long wc_readlink(const char *path, char *buf, unsigned long len)
{
    return wc_call3(SYS_READLINK, (long)path, (long)buf, (long)len);
}

static inline long wc_link(const char *oldpath, const char *newpath)
{
    return wc_call2(SYS_LINK, (long)oldpath, (long)newpath);
}

static inline long wc_mkfifo(const char *path)
{
    return wc_call1(SYS_MKFIFO, (long)path);
}
static inline long wc_mount_flags(const char *source, const char *target,
                                   const char *fstype, long readonly)
{
    return wc_call4(SYS_MOUNT_FLAGS, (long)source, (long)target,
                    (long)fstype, readonly ? 1 : 0);
}

static inline long wc_remount(const char *target, long readonly)
{
    return wc_call2(SYS_REMOUNT, (long)target, readonly ? 1 : 0);
}

static inline long wc_mknod(const char *path, long mode,
                            long major, long minor)
{
    long dev = ((major & 0xFFFF) << 16) | (minor & 0xFFFF);
    return wc_call3(SYS_MKNOD, (long)path, mode, dev);
}

static inline long wc_disk_scan(void)
{
    return wc_call1(SYS_DISK_SCAN, 0);
}

static inline long wc_disk_reload(void)
{
    return wc_call1(SYS_DISK_RELOAD, 0);
}

static inline long wc_disk_sync(void)
{
    return wc_call1(SYS_DISK_SYNC, 0);
}


static inline long wc_chown(const char *path, long uid, long gid)
{
    return wc_call3(SYS_CHOWN, (long)path, uid, gid);
}

static inline long wc_lchown(const char *path, long uid, long gid)
{
    return wc_call3(SYS_LCHOWN, (long)path, uid, gid);
}

static inline long wc_umask(long mask)
{
    return wc_call1(SYS_UMASK, mask);
}

/* Per-process address-space limit in bytes: 0 queries, -1 resets the default
 * (unlimited), a positive value sets a new ceiling. Returns the previous
 * value (or the current value for a query), negative -WC_* on error. */
static inline long wc_mem_limit(long bytes)
{
    return wc_call1(SYS_MEM_LIMIT, bytes);
}

/* Per-process CPU budget in 100 Hz ticks: 0 queries, -1 resets the default
 * (6000 ticks), a positive value sets a new cap. Returns the previous
 * effective limit, negative -WC_* on error. */
static inline long wc_cpu_limit(long ticks)
{
    return wc_call1(SYS_CPU_LIMIT, ticks);
}

static inline void *wc_mmap(void *addr, unsigned long len, long prot,
                            long flags, long fd, unsigned long offset)
{
    long r = wc_call6(SYS_MMAP, (long)addr, (long)len, prot, flags, fd,
                      (long)offset);
    if (r < 0)
        return WC_MAP_FAILED;
    return (void *)r;
}

static inline long wc_munmap(void *addr, unsigned long len)
{
    return wc_call2(SYS_MUNMAP, (long)addr, (long)len);
}

static inline long wc_mprotect(void *addr, unsigned long len, long prot)
{
    return wc_call3(SYS_MPROTECT, (long)addr, (long)len, prot);
}

static inline long wc_msync(void *addr, unsigned long len, long flags)
{
    return wc_call3(SYS_MSYNC, (long)addr, (long)len, flags);
}

static inline long wc_poll(struct wc_pollfd *fds, unsigned long nfds,
                           long timeout_ms)
{
    return wc_call3(SYS_POLL, (long)fds, (long)nfds, timeout_ms);
}

static inline long wc_waitpid(long pid, int *code_out, long options)
{
    return wc_call3(SYS_WAITPID, pid, (long)code_out, options);
}

static inline long wc_setpriority(long pid, long priority)
{
    return wc_call2(SYS_SETPRIORITY, pid, priority);
}

static inline long wc_setpgid(long pid, long pgid)
{
    return wc_call2(SYS_SETPGID, pid, pgid);
}

static inline long wc_getpgid(long pid)
{
    return wc_call1(SYS_GETPGID, pid);
}

static inline long wc_tcsetpgrp(long fd, long pgid)
{
    return wc_call2(SYS_TCSETPGRP, fd, pgid);
}

static inline long wc_tcgetpgrp(long fd)
{
    return wc_call1(SYS_TCGETPGRP, fd);
}

static inline long wc_select(long nfds, unsigned long *rfds,
                             unsigned long *wfds, unsigned long *efds,
                             struct wc_timeval *tv)
{
    return wc_call5(SYS_SELECT, nfds, (long)rfds, (long)wfds, (long)efds,
                    (long)tv);
}

/* --- fcntl / signals (v0.1.492) ---------------------------------------- */
static inline long wc_fcntl(long fd, long cmd, long arg)
{
    return wc_call3(SYS_FCNTL, fd, cmd, arg);
}

static inline long wc_sigaction(long sig, const struct wc_sigaction *act,
                                struct wc_sigaction *old)
{
    return wc_call3(SYS_SIGACTION, sig, (long)act, (long)old);
}

static inline long wc_sigprocmask(long how, unsigned long set,
                                  unsigned long *old)
{
    return wc_call3(SYS_SIGPROCMASK, how, (long)set, (long)old);
}

static inline long wc_sigsuspend(unsigned long mask)
{
    return wc_call1(SYS_SIGSUSPEND, (long)mask);
}

static inline long wc_sigwait(unsigned long set, int *sig)
{
    return wc_call2(SYS_SIGWAIT, (long)set, (long)sig);
}

static inline long wc_raise(long sig)
{
    return wc_kill(wc_getpid(), sig);
}

static inline long wc_signal(long sig, void (*handler)(int))
{
    struct wc_sigaction sa, old;
    sa.handler = (uint64_t)handler;
    sa.mask = 0;
    sa.flags = 0;
    sa.reserved = 0;
    long r = wc_sigaction(sig, &sa, &old);
    return r < 0 ? r : (long)old.handler;
}

/* Write a literal's bytes without a strlen() call to link against. `sizeof s -
 * 1` is computed at compile time, which is also why the strings below are
 * arrays and not pointers. */
#define wc_puts(s) wc_write(STDOUT_FILENO, (s), sizeof(s) - 1)

/* The same literal, on the error stream. Since v0.1.64 the kernel keeps fd 1
 * and fd 2 apart, so a program that reports a problem on stderr can be
 * redirected on its own (`cat nope 2> err`) while its output stays on screen. */
#define wc_eputs(s) wc_write(STDERR_FILENO, (s), sizeof(s) - 1)

#endif
