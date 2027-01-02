/* WindClone — the userland ABI.
 *
 * This is the contract between a program and the kernel, and the only
 * header both sides include. It is frozen from here on: a program built for
 * v0.1.0 has to keep working, so numbers never get renumbered and the
 * register roles never change.
 *
 *   entry:   int 0x80, with rax = the call number
 *   args:    rdi, rsi, rdx, r10
 *   result:  rax; a negative value is one of the -WC_* errors below
 *
 * How a program starts (the Part 5 addition, frozen like everything else):
 *
 *   _start is entered with rdi = argc and rsi = argv, *and* the same
 *   information sits on the stack the way the AMD64 psABI describes it:
 *
 *     (%rsp)  argc
 *             argv[0] .. argv[argc-1], NULL
 *             envp[0] = NULL            (no environment yet)
 *             0, 0                      (an empty auxv: AT_NULL)
 *
 *   Registers are the convenient contract, the stack is the honest one: a
 *   Linux binary reads argv from memory, never from rdi, so passing both now
 *   is what lets Part 7 run one without rewriting the loader.
 *
 * Two choices here are deliberate and worth defending:
 *
 * 1) The fourth argument is r10, not rcx. rcx is scratch in this ABI, and a
 *    later move to syscall/sysret (Phase 7) would make the CPU overwrite it
 *    with the return address. Keeping it out of the argument set now means
 *    programs survive that switch unchanged.
 *
 * 2) A C wrapper needs no register clobbers, because int 0x80 lands in
 *    syscall_stub (stubs.asm), which saves all sixteen GPRs, calls C with
 *    the frame, and restores everything except rax. That stops being true
 *    the moment SYSCALL replaces it: SYSCALL clobbers only rcx and r11, so
 *    gcc keeps rdi/rsi/rdx/r8/r9/r10 live across the instruction and the
 *    *kernel* has to preserve them if it wants to run C code. Anyone
 *    making that switch must snapshot those six, or user programs will
 *    silently receive the kernel's leftovers as their own arguments.
 *
 * Error values are Linux's errno numbers, negated. Phase 7 promises to run
 * static Linux binaries; matching errno now is what keeps that translation
 * layer thin.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCABI_H
#define WINDCLONE_WCABI_H

/* The dirent struct below needs fixed-width types, and a freestanding program
 * has no reason to have included stdint.h before this header. gcc ships
 * stdint.h for -ffreestanding builds, so both sides of the boundary get the
 * same 8-byte uint64_t - which is the whole point of freezing a struct here. */
#include <stdint.h>

/* --- call numbers ----------------------------------------------------- */
#define SYS_WRITE   1
#define SYS_EXIT    2
#define SYS_OPEN    3
#define SYS_READ    4
#define SYS_CLOSE   5
#define SYS_GETDIRENT 6
#define SYS_GETPID  7
#define SYS_SCHED_YIELD 8
#define SYS_SPAWN   9
#define SYS_WAIT   10
#define SYS_KILL   11
/* getppid() — the twelfth call, and the only one whose answer can change during a
 * program's life: it names whoever the table says owns the caller *now*, so when
 * the process that spawned it dies first, the answer becomes the adopter's pid
 * (pid 1, the shell). A program can therefore report the re-parenting the kernel
 * performed on its behalf, which is the half of an orphan story the kernel's own
 * log line cannot testify to. */
#define SYS_GETPPID 12

/* open(path, flags) — the thirteenth call, and the reason the twelfth one is
 * still twelve. SYS_OPEN above takes one argument, and a program compiled
 * against it sets only rdi: rsi is whatever the compiler had lying around, so
 * giving SYS_OPEN a second, *meaningful* argument would make existing binaries
 * create files or open for writing by accident, depending on garbage. A new
 * number is the only safe way to add a parameter, which is exactly what
 * "frozen" is for. */
#define SYS_OPEN2 13

/* --- open flags (the argument of SYS_OPEN2) ----------------------------- */
/* Linux's values, with the same split Linux uses: the low two bits select the
 * access mode, the rest are bit flags. A program that wants to create a file
 * asks for O_WRONLY | O_CREAT | O_TRUNC; nothing here implements O_APPEND,
 * O_SYNC or O_NONBLOCK, and unknown bits are ignored rather than refused so a
 * later addition cannot break an older caller that happened to pass one. */
#define WC_O_RDONLY   0       /* ask for nothing: the old SYS_OPEN behaviour */
#define WC_O_WRONLY   1
#define WC_O_RDWR     2
#define WC_O_ACCMODE  3       /* mask for the three bits above               */
#define WC_O_CREAT    0x40    /* 0100: make the file if it is not there      */
#define WC_O_TRUNC    0x200   /* 01000: throw away what is already in it     */
#define WC_O_EXCL     0x400   /* 04000: fail if O_CREAT finds it already there */
#define WC_O_APPEND   0x800   /* 02000: every write goes to the current end    */
#define WC_O_DIRECTORY 0x10000 /* open a directory; the fd is a base for *at    */

/* net_addr(buf, len) — the fourteenth call, added with v0.1.31's browser. The
 * address bar of a browser must show the request the *machine* actually put on
 * the wire, and that record lives in the kernel (tcp.c), not in any file a
 * program could open. Handing ring 3 a kernel pointer would break the border,
 * and storing the text in a side file would make every scenario that counts
 * the files in the store wrong; so this copies the kernel's own words into a
 * caller-owned buffer, checked page by page like every other return. 0 on
 * success (buf holds a NUL-terminated address), -WC_ENOENT when nothing has
 * been fetched this boot, -WC_EFAULT for an unmapped or read-only buffer and
 * -WC_ERANGE when the buffer cannot hold the whole string plus its NUL. */
#define SYS_NET_ADDR 14

/* rtc(struct wc_rtc *out) — the fifteenth call, added with v0.1.48's /bin/date.
 * The CMOS chip's decoded time and date lived in the kernel (rtc.c feeds the
 * taskbar tray); a program asking "what day is it?" could only read the tray's
 * pixels, which is not an answer, it is a screenshot of one. This copies the
 * driver's last stable read into a caller-owned struct, checked like every
 * other return. 0 on success; -WC_ENOENT when no chip ever answered at boot —
 * a date program that printed 1970-01-01 on that error would be inventing a
 * calendar, so it must say there is none instead. There is no fourth argument
 * and no flags word: time is not something a border crossing should make
 * configurable from ring 3.
 *
 * `year2` is the chip's own two-digit year. The century is not stored on every
 * firmware (rtc.h refuses to invent one), so it is the caller's declared rule
 * that turns 26 into 2026, and any test of that answer checks the weekday is
 * consistent with the full date rather than trusting either. */
#define SYS_RTC 15

/* stdin_kind() — the sixteenth call, added with v0.1.61's pipelines. `find x`
 * and `sort` read standard input when they are given no file, which is what a
 * real cmd does; but a program that guessed wrong at the prompt would sit in
 * read(0) waiting for a keystroke it can never end, because this keyboard has
 * no end-of-file. So the question the program actually has is "is fd 0 a
 * pipe?", and that is exactly what this answers: 1 when the shell ran this
 * program as a pipeline stage and bound the previous stage's bytes to its
 * stdin, 0 when fd 0 is the keyboard. No argument is read and there is no
 * error: it is a fact about the caller's own slot, not a request, and it is
 * the only syscall here whose answer is about *how* the program was started.
 * A program that checks it can say "give me a file" at a prompt instead of
 * blocking forever, which is the difference between a refusal and a hang. */
#define SYS_STDIN 16

/* net_tls(buf, len) — the seventeenth call, added with v0.1.67's HTTPS client.
 * A browser window that says "encrypted" must be saying something the kernel
 * observed, not something a program decided to paint. The TLS module keeps a
 * one-line summary of the last handshake ("TLS 1.2 AES-128-GCM CN=... -
 * CERT VALIDE (root)" or "CERT REJETEE (...)" ), and this copies it into a
 * caller-owned buffer exactly
 * like SYS_NET_ADDR copies the address. 0 on success, -WC_ENOENT when no
 * handshake has completed, -WC_EFAULT for a bad buffer, -WC_ERANGE when it is
 * too small. It is a new number rather than a field in a struct because a
 * struct layout is frozen the moment a program is built against it. */
#define SYS_NET_TLS 17

/* fetch(url, secure) — the eighteenth call, added with v0.1.77's browser.
 * Ring 3 can ask the same network client the shell drives for one page: the
 * kernel removes the previous /net/fetched, queues the request (secure != 0
 * selects the TLS path), and returns 0. It does not wait inside the handler —
 * a syscall cannot yield and resume in the middle of itself — so a browser
 * polls SYS_NET_BUSY and calls SYS_SCHED_YIELD until the idle loop has pumped
 * the transfer. `url` is the path the HTTP/TLS client puts on the wire; the
 * only host this kernel can reach is 10.0.2.2 (ports 8080 and 8443), and the
 * browser says so instead of pretending a public host resolved.
 * Errors: -WC_EINVAL for an empty path, -WC_EBUSY while another fetch runs,
 * -WC_EAGAIN when the lease/gateway is not ready yet. */
#define SYS_FETCH 18

/* net_busy() — the nineteenth call. 1 while the queued fetch is still in
 * flight, 0 when it has finished (stored or failed). A caller that polls it
 * must yield while it is 1, or the kernel never gets back to net_visit(). */
#define SYS_NET_BUSY 19

/* clipboard_set(buf, len) — the twentieth call. Copies up to 4096 bytes from
 * a caller-owned buffer into the kernel's shared clipboard. Returns the number
 * of bytes stored. */
#define SYS_CLIPBOARD_SET 20
/* clipboard_get(buf, len) — the twenty-first call. Copies the clipboard into
 * a caller-owned buffer. Returns the number of bytes copied (0 if empty). */
#define SYS_CLIPBOARD_GET 21

/* read_nb(fd, buf, len) — the twenty-second call. The non-blocking sibling of
 * read(): fd 0 (the keyboard) returns whatever bytes are queued for this
 * program right now, or 0 when there is none, without sleeping. It is what a
 * video player uses to poll pause/step/quit while it paints frames. */
#define SYS_READ_NB 22

/* ticks() — the twenty-third call. Returns the 100 Hz timer tick count, the
 * clock the video player measures its frames per second against. */
#define SYS_TICKS 23

/* spawn_win(path, argc, argv) — the twenty-fourth call. Same as spawn(), but
 * the child also gets a program window owned by the shell/desktop, which is
 * how the browser opens /bin/vidplay on a video it found in a page. */
#define SYS_SPAWN_WIN 24

/* POST navigation: url, secure, body pointer, body length. The kernel keeps a
 * copy of the form body (max 2048 bytes) until the request is sent. */
#define SYS_FETCH_POST 25

/* Toggle fullscreen (maximise/restore) for the calling program's window.
 * Returns 1 when fullscreen is now on, 0 when restored, negative on error. */
#define SYS_WM_FULLSCREEN 26

/* Play a short square-wave tone through the Sound Blaster 16 (hz, ms).
 * Returns 0 when the samples reached the card, negative when absent. */
#define SYS_AUDIO_TONE 27

/* lang() — returns 0 for French, 1 for English. */
#define SYS_LANG 28

/* Play unsigned 8-bit mono PCM (0x80 = silence) at `rate` Hz through the SB16.
 * rdi = pointer to samples, rsi = length in bytes, rdx = sample rate.
 * Samples are copied into the kernel queue and played asynchronously by the
 * idle loop; returns the sample count accepted, or -1 on error. */
#define SYS_AUDIO_PCM 29
/* Play signed 16-bit mono PCM at `rate` Hz; same async contract, len is the
 * number of 16-bit samples. */
#define SYS_AUDIO_PCM16 30
#define SYS_AUDIO_PCM16_ASYNC 31   /* (samples, len, rate) async 16-bit PCM    */
#define SYS_AUDIO_PCM16_POLL  32   /* () 1 still playing, 0 done, -1 absent    */
#define SYS_AUDIO_PCM16_POS   42   /* () samples consumed so far (async)        */


/* v0.1.247: audio control/WAV output, UDP sockets and process statistics. */
#define SYS_AUDIO_INFO     33   /* (struct wc_audio_info *out)               */
#define SYS_AUDIO_STOP     34   /* () stop asynchronous playback             */
#define SYS_AUDIO_PLAY_WAV 35   /* (buf, len) RIFF/WAVE PCM buffer           */
#define SYS_AUDIO_BEEP     36   /* (hz, ms) short asynchronous beep          */
#define SYS_UDP_OPEN       37   /* (port) -> socket slot, 0 = ephemeral      */
#define SYS_UDP_SEND       38   /* (sock, struct wc_udp_msg *msg)            */
#define SYS_UDP_RECV       39   /* (sock, buf, cap, struct wc_udp_addr *from) */
#define SYS_UDP_CLOSE      40   /* (sock)                                    */
#define SYS_PROC_INFO      41   /* (pid, struct wc_proc_info *out), 0 = self */
/* Pointer snapshot for the calling program's window: local coordinates in
 * the window content area, content size, left button, and one-shot click
 * latch. Returns 0 on success, -WC_ENOENT when no window is bound. */
#define SYS_WM_POINTER     43   /* (struct wc_pointer_info *out)             */
/* Wheel delta for the calling program's window (positive = up), consumed by
 * the read. Returns 0 when no window or nothing pending. Kept separate from
 * wc_pointer_info so older programs keep their smaller struct layout. */
#define SYS_WM_WHEEL       45   /* () -> signed wheel delta                  */
/* Session cookie check for a URL: returns 1 when a valid session cookie
 * applies to it, 0 otherwise. Copies the cookie name into `name` when given. */
#define SYS_COOKIE_SESSION 46   /* (url, name, namelen) -> 1/0/-err         */
/* Range GET: asks for bytes [start, end] inclusive into /net/fetched. */
#define SYS_FETCH_RANGE 47      /* (url, secure, start, end) -> 0/queued or -err */
/* Append PCM16 samples to the running stream queue (rate 4000..44100). */
#define SYS_AUDIO_PCM16_APPEND 48 /* (samples, len, rate) -> 0 or -1 */
#define SYS_DISK_SYNC          49 /* () flush VFS state to the data disk      */
#define SYS_NET_CANCEL         50 /* () cancel the running fetch              */
#define SYS_UNLINK             51 /* (path) -> 0 or -err                      */

/* --- Unix/Linux compatibility calls (v0.1.467) -------------------------
 * New numbers are appended; 1..51 above stay frozen.  The argument
 * registers stay rdi, rsi, rdx, r10 and results keep the -WC_* convention.
 */
#define SYS_FORK       52   /* () -> child pid to parent, 0 to child          */
#define SYS_EXEC       53   /* (path, argc, argv, envp) -> does not return on ok */
#define SYS_PIPE       54   /* (int fds[2]) -> 0 or -err                      */
#define SYS_DUP        55   /* (oldfd) -> new fd                              */
#define SYS_DUP2       56   /* (oldfd, newfd) -> newfd                        */
#define SYS_STAT       57   /* (path, struct wc_stat *out) -> 0 or -err       */
#define SYS_MKDIR      58   /* (path, mode) -> 0 or -err                      */
#define SYS_READDIR    59   /* (path, index, struct wc_dirent *out) -> 0/-err */
#define SYS_CHMOD      60   /* (path, mode) -> 0 or -err                      */
#define SYS_GETENV     61   /* (name, buf, len) -> 0, -ENOENT or -ERANGE      */
#define SYS_SETENV     62   /* (name, value) -> 0 or -err; value 0 unsets     */
#define SYS_GETENV_AT  63   /* (index, buf, len) -> 0, "NAME=VALUE"           */
#define SYS_SLEEP      64   /* (milliseconds) -> 0 after the wait             */
#define SYS_CHDIR      65   /* (path) -> 0 or -err                            */
#define SYS_GETCWD     66   /* (buf, len) -> 0 with NUL-terminated cwd        */
#define SYS_LSEEK      67   /* (fd, offset, whence) -> new offset or -err     */
#define SYS_RMDIR      68   /* (path) -> 0 or -err                            */
#define SYS_UNAME      69   /* (struct wc_utsname *out) -> 0 or -err          */
#define SYS_PROC_LIST  70   /* (struct wc_proc_entry *out, cap) -> count      */
#define SYS_RENAME     71   /* (oldpath, newpath) -> 0 or -err                */
#define SYS_ACCESS     72   /* (path, mode) -> 0 or -err                      */
#define SYS_TRUNCATE   73   /* (path, length) -> 0/-err (length 0 truncates)  */
#define SYS_FSYNC      74   /* (fd) -> 0 or -err                              */
#define SYS_LSTAT      75   /* (path, struct wc_stat *out) -> 0 or -err       */
#define SYS_SYMLINK    76   /* (target, linkpath) -> 0 or -err                */
#define SYS_READLINK   77   /* (path, buf, len) -> target length or -err      */
#define SYS_LINK       78   /* (oldpath, newpath) -> 0 or -err                */
#define SYS_CHOWN      79   /* (path, uid, gid) -> 0 or -err; -1 keeps field  */
#define SYS_UMASK      80   /* (mask) -> old mask; (uint64)-1 queries only    */
#define SYS_MMAP       81   /* (addr, len, prot, flags, fd, offset) -> addr   */
#define SYS_MUNMAP     82   /* (addr, len) -> 0 or -err                       */
#define SYS_MPROTECT   83   /* (addr, len, prot) -> 0 or -err                 */
#define SYS_POLL       84   /* (struct wc_pollfd *, nfds, timeout_ms) -> n    */
#define SYS_SELECT     85   /* (nfds, rfdset, wfdset, efdset, timeval *) -> n */
#define SYS_SETPGID    86   /* (pid, pgid) -> 0 or -err                       */
#define SYS_GETPGID    87   /* (pid) -> pgid or -err                          */
#define SYS_TCSETPGRP  88   /* (fd, pgid) -> 0 or -err                        */
#define SYS_TCGETPGRP  89   /* (fd) -> foreground pgid                        */
#define SYS_WAITPID    90   /* (pid, status *, options) -> pid / 0 / -err     */
#define SYS_FCNTL      91   /* (fd, cmd, arg) -> result or -err              */
#define SYS_SIGACTION  92   /* (sig, act, oldact) -> 0 or -err               */
#define SYS_SIGPROCMASK 93  /* (how, set, oldset) -> 0 or -err               */
#define SYS_SIGSUSPEND 94   /* (mask) -> -EINTR after a handler              */
#define SYS_SIGWAIT    95   /* (set, int *sig) -> 0 or -err                  */
#define SYS_SIGRETURN  96   /* () internal: return from a user handler       */
#define SYS_MSYNC      99   /* (addr, len, flags) -> 0 or -err (97/98 Win32) */
#define SYS_DLOPEN     100  /* (path) -> handle or -err                       */
#define SYS_DLSYM      101  /* (handle, name) -> address or -err              */
#define SYS_DLCLOSE    102  /* (handle) -> 0 or -err                          */
#define SYS_RTPLT      103  /* (reloc index, token) internal lazy resolver    */
#define SYS_STATFS     104  /* (path, struct wc_statfs *out) -> 0 or -err      */
#define SYS_GETUID     105  /* () -> current uid                                */
#define SYS_GETGID     106  /* () -> current gid                                */
#define SYS_SETUID     107  /* (uid) -> 0 or -err (root, or same uid)           */
#define SYS_SETGID     108  /* (gid) -> 0 or -err (root, or same gid)           */
/* Browser cookie screen: op 0 count, 1 get(idx, buf, cap) -> text
 * "name\tvalue\tdomain\n", 2 delete(idx), 3 clear site(host), 4 clear all. */
#define SYS_COOKIE_CTL 109  /* (op, a, b, c) -> count/bytes/1/0/-err          */
#define SYS_WM_CAPTION 110 /* (action) 0 minimise, 1 maximise/restore -> 0/1/-err */
#define SYS_MOUNT      111 /* (source, target, fstype) -> 0 or -err          */
#define SYS_UMOUNT     112 /* (target) -> 0 or -err                          */
#define SYS_MOUNT2     113 /* (source, target, fstype, quota_bytes)           */
#define SYS_UMOUNT2    114 /* (target, flags) flags=1 lazy                    */
#define SYS_ISATTY     115 /* (fd) -> 1 if a terminal, 0 otherwise           */
#define SYS_UTIMENSAT  116 /* (path, struct wc_timespec times[2], flags)     */
#define SYS_FUTIMENS   117 /* (fd, struct wc_timespec times[2])              */
#define SYS_FCHMOD     118 /* (fd, mode) -> 0 or -err                        */
#define SYS_FCHOWN     119 /* (fd, uid, gid) -> 0 or -err; -1 keeps field    */
#define SYS_FTRUNCATE  120 /* (fd, length) -> 0 or -err (writable fd only)   */
#define SYS_FSTAT      121 /* (fd, struct wc_stat *out) -> 0 or -err         */
#define SYS_RUID       122 /* () -> real uid saved before a setuid exec      */
#define SYS_LCHOWN     123 /* (path, uid, gid) -> 0 or -err; -1 keeps, no link follow */
/* --- symlink dates and *at file calls (0.1.724) ------------------------- */
#define SYS_LUTIMES    124 /* (path, struct wc_timespec times[2]) -> 0/-err  */
#define SYS_RENAMEAT   125 /* (olddirfd, oldpath, newdirfd, newpath) -> 0/-err */
#define SYS_LINKAT     126 /* (olddirfd, oldpath, newdirfd, newpath, flags)  */
#define SYS_SYMLINKAT  127 /* (target, newdirfd, linkpath) -> 0 or -err      */
#define SYS_READLINKAT 128 /* (dirfd, path, buf, len) -> target length/-err  */
#define SYS_MKDIRAT    129 /* (dirfd, path, mode) -> 0 or -err               */
#define SYS_UNLINKAT   130 /* (dirfd, path, flags) -> 0 or -err              */
#define SYS_FSTATFS    131 /* (fd, struct wc_statfs *out) -> 0 or -err       */
#define SYS_MKFIFO     132 /* (path) -> 0 or -err; create a named pipe        */
/* --- directory-relative calls and *at metadata (0.1.791) ---------------- */
#define SYS_OPENAT     133 /* (dirfd, path, flags) -> fd or -err              */
#define SYS_FSTATAT    134 /* (dirfd, path, struct wc_stat *out, flags)       */
#define SYS_FCHMODAT   135 /* (dirfd, path, mode, flags) -> 0 or -err         */
#define SYS_FCHOWNAT   136 /* (dirfd, path, uid, gid, flags) -> 0 or -err     */
#define SYS_MEM_LIMIT  137 /* (bytes, 0 = query) -> current/old limit bytes or -err; per-process address-space limit */
/* sched_yield_pure() — the 138th call (0.1.818). A cooperative handoff like
 * SYS_SCHED_YIELD, but this one handoff does not count toward the idle-visit
 * slice budget: the scheduler switches straight to the next READY process
 * instead of returning to the idle loop when the budget is reached. Used by
 * /bin/schedbench to measure pure ring-3 switch latency apart from the idle
 * loop's hlt/repaint work; timer ticks still bound the visit normally. */
#define SYS_SCHED_YIELD_PURE 138
#define SYS_SETPRIORITY 139 /* (pid, -5..7) -> 0 or -err; scheduler priority (-5 runs first) */
/* --- devices and disks (0.1.840) --------------------------------------- */
#define SYS_MKNOD       140 /* (path, mode, dev) -> 0 or -err; dev=major<<16|minor */
#define SYS_MOUNT_FLAGS 141 /* (source, target, fstype, flags) flags=1 readonly      */
#define SYS_REMOUNT     142 /* (target, flags) flags=1 readonly, 0 read-write        */
#define SYS_DISK_SCAN   143 /* () -> 0; rescan ATA/AHCI hotplug disks and devtmpfs   */
#define SYS_DISK_RELOAD 144 /* re-probe FAT volumes after mkfs/fsck          */

/* --- Lot 0.1.842 : le reseau sous WindClone, facon Linux ------------------
 * Sockets generiques pour l'espace utilisateur (les appels bloquants portent
 * un delai en millisecondes), configuration IP, ping ICMP avec temps par
 * echo, et resolution DNS reelle. */
#define SYS_SOCKET        145 /* (domain, type, proto) -> socket ou -err       */
#define SYS_BIND          146 /* (sock, port) -> 0 ou -err                     */
#define SYS_LISTEN        147 /* (sock, backlog) -> 0 ou -err                  */
#define SYS_ACCEPT        148 /* (sock, struct wc_udp_addr *peer, timeout_ms)  */
#define SYS_CONNECT       149 /* (sock, ip, port, timeout_ms) -> 0 ou -err     */
#define SYS_SEND          150 /* (sock, buf, len, timeout_ms) -> octets ou -err */
#define SYS_RECV          151 /* (sock, buf, cap, timeout_ms) -> octets/0/-err */
#define SYS_SENDTO        152 /* (sock, struct wc_udp_msg *msg) -> octets/-err */
#define SYS_RECVFROM      153 /* (sock, struct wc_recvfrom_req *) -> octets/-err */
#define SYS_SOCK_CLOSE    154 /* (sock) -> 0 ou -err                           */
#define SYS_NET_GETCONFIG 155 /* (struct wc_netcfg *out) -> 0 ou -err          */
#define SYS_NET_SETCONFIG 156 /* (struct wc_netcfg *in) -> 0 ou -err           */
#define SYS_NET_PING      158 /* (struct wc_ping_req *, struct wc_ping_result *) */
#define SYS_DNS_RESOLVE   159 /* (name, buf, len, timeout_ms) -> 0 ou -err     */
#define SYS_SOCKETPAIR    160 /* (domain, type, proto, int out[2]) -> 0 ou -err */
#define SYS_NET_SOCKETS   161 /* (struct wc_sock_info *out, max) -> n ou -err  */
#define SYS_CPU_LIMIT     162 /* (ticks, 0 = query, -1 = default) -> old limit ticks ou -err */

/* Etat d'une socket TCP renvoye par net_sockets (ss/netstat). */
#define WC_TCP_LISTEN      0
#define WC_TCP_ESTABLISHED 1
#define WC_TCP_SYN_SENT    2
#define WC_TCP_SYN_RECV    3
#define WC_TCP_CLOSE_WAIT  4
#define WC_TCP_FIN_WAIT    5
#define WC_TCP_CLOSED      6

struct wc_sock_info {
    uint32_t local_ip;      /* IPv4 host order (10.0.2.15 = 0x0a00020f)   */
    uint16_t local_port;
    uint16_t state;         /* WC_TCP_*                                   */
    uint32_t remote_ip;
    uint16_t remote_port;
    uint16_t family;        /* WC_AF_INET / WC_AF_UNIX                    */
    uint32_t type;          /* WC_SOCK_STREAM / WC_SOCK_DGRAM             */
    int32_t  pid;
};
#define WC_WNOHANG     1    /* waitpid: return 0 at once if still running     */
#define WC_WUNTRACED   2    /* waitpid: also report stopped children          */
#define WC_WCONTINUED  4    /* waitpid: report continued children             */
#define WC_WAIT_STOPPED   0x7f00 /* wait status prefix: low byte = stop signal */
#define WC_WAIT_CONTINUED 0x7e00 /* wait status prefix: low byte = SIGCONT     */

/* --- fcntl / signals (v0.1.492) --------------------------------------- */
#define WC_F_DUPFD     0
#define WC_F_GETFD     1
#define WC_F_SETFD     2
#define WC_F_GETFL     3
#define WC_F_SETFL     4
#define WC_F_GETLK     5
#define WC_F_SETLK     6
#define WC_F_SETLKW    7
#define WC_FD_CLOEXEC  1
#define WC_O_NONBLOCK  0x800
#define WC_F_RDLCK     0
#define WC_F_WRLCK     1
#define WC_F_UNLCK     2

struct wc_flock {
    int16_t  l_type;
    int16_t  l_whence;
    int32_t  l_pid;
    int64_t  l_start;
    int64_t  l_len;
    int32_t  l_reserved;
    int32_t  l_pad;
};

#define WC_SIG_BLOCK   0
#define WC_SIG_UNBLOCK 1
#define WC_SIG_SETMASK 2
#define WC_SIG_DFL     0ULL
#define WC_SIG_IGN     1ULL
#define WC_SIG_ERR     ((void *)-1)
#define WC_SIG_BIT(s)  (1ULL << ((s) - 1))

struct wc_sigaction {
    uint64_t handler;   /* user function address, WC_SIG_DFL or WC_SIG_IGN */
    uint64_t mask;      /* signals blocked while the handler runs            */
    uint64_t flags;     /* reserved, must be zero                            */
    uint64_t reserved;
};
/* --- Win32 runtime bridge (v0.1.508) -----------------------------------
 * A PE program never calls the kernel directly: every Win32 function it
 * imports is a stub inside WIN32.DLL that puts the API number (win32_api.h)
 * in r10 and raises SYS_WIN32. The Win32 arguments stay in the Windows x64
 * registers rcx, rdx, r8, r9 (and on the stack beyond four), which the syscall
 * stub already saves, so one call number carries the whole API set. rdi and
 * rsi are unused by SYS_WIN32. SYS_WIN32_RET comes from the tiny user stub a
 * window procedure returns into after the kernel made an upcall for WM_PAINT:
 * it tells the handler the outer syscall frame can be resumed. 91 and 92 are
 * already SYS_FCNTL and SYS_SIGACTION on main, so the bridge starts at 97. */
#define SYS_WIN32      97
#define SYS_WIN32_RET  98

/* --- mmap / poll / select (v0.1.488) ----------------------------------- */
#define WC_PROT_NONE   0
#define WC_PROT_READ   1
#define WC_PROT_WRITE  2
#define WC_PROT_EXEC   4
#define WC_MAP_SHARED    1
#define WC_MAP_PRIVATE   2
#define WC_MAP_FIXED     0x10
#define WC_MAP_ANONYMOUS 0x20
#define WC_MAP_FAILED  ((void *)-1)
#define WC_MS_ASYNC      1
#define WC_MS_INVALIDATE 2
#define WC_MS_SYNC       4

#define WC_POLLIN    0x0001
#define WC_POLLOUT   0x0004
#define WC_POLLERR   0x0008
#define WC_POLLHUP   0x0010
#define WC_POLLNVAL  0x0020
#define WC_POLLRDNORM 0x0040
#define WC_POLLWRNORM 0x0100

struct wc_pollfd {
    int32_t fd;
    int16_t events;
    int16_t revents;
};

struct wc_timeval {
    int64_t tv_sec;
    int64_t tv_usec;
};

/* --- utimensat / futimens (0.1.697) ------------------------------------ */
struct wc_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;                /* 0..999999999, or WC_UTIME_NOW/OMIT     */
};
#define WC_UTIME_NOW  ((int64_t)1073741823)  /* (1<<30)-1: stamp the clock  */
#define WC_UTIME_OMIT ((int64_t)1073741822)  /* (1<<30)-2: keep the field   */
#define WC_AT_SYMLINK_NOFOLLOW 0x100         /* act on the link itself      */
#define WC_AT_REMOVEDIR        0x200         /* unlinkat: remove a directory */
#define WC_AT_FDCWD            (-100)        /* *at: resolve against cwd     */
#define WC_AT_EMPTY_PATH       0x1000        /* fstatat/fchmodat/fchownat: empty path = fd */

#define WC_F_OK 0
#define WC_X_OK 1
#define WC_W_OK 2
#define WC_R_OK 4

/* --- Unix stat / uname / process listing ------------------------------- */
#define WC_DT_REG 1
#define WC_DT_DIR 2
#define WC_S_IFDIR 0040000u
#define WC_S_IFREG 0100000u
#define WC_S_IFLNK 0120000u
#define WC_S_IFCHR 0020000u
#define WC_S_IFBLK 0060000u
#define WC_S_IFIFO 0010000u
#define WC_S_IFSOCK 0140000u

struct wc_stat {
    uint64_t size;
    uint64_t mtime;                 /* Unix seconds                           */
    uint64_t ctime;
    uint32_t mode;                  /* type bits + permission bits            */
    uint32_t type;                  /* 0 regular, WC_ENTRY_DIR directory      */
    uint32_t uid;                   /* owner uid (chown)                      */
    uint32_t gid;                   /* owner gid (chown)                      */
    uint64_t atime;                 /* last access time (Unix seconds)        */
    uint64_t ino;                   /* file identity (0 when not exposed)     */
    uint32_t nlink;                 /* hard-link count (0 when unknown)       */
    uint32_t reserved;              /* keep the layout 8-byte aligned         */
    uint64_t blocks;                /* allocated 512-byte blocks (0 unknown)  */
    uint32_t rdev_major;            /* device major (char/block nodes)        */
    uint32_t rdev_minor;            /* device minor (char/block nodes)        */
};

/* File system counters filled by SYS_STATFS (statfs).  Mirrors the fields of
 * POSIX struct statfs in fixed 64-bit slots so userland and the host tests can
 * share the layout.  bsize is the allocation unit in bytes (4096 for the RAM
 * store, the cluster size for FAT); files/ffree are 0 for file systems that do
 * not report inode counts.  fstype is NUL-terminated: "tmpfs", "initrd",
 * "fat12", "fat16", "fat32", "proc", "sysfs".  The values come from the
 * kernel's live stores (tmpfs slot table, initrd module, FAT volume counters),
 * never from /proc/meminfo. */
struct wc_statfs {
    uint64_t bsize;
    uint64_t blocks;
    uint64_t bfree;
    uint64_t bavail;
    uint64_t files;
    uint64_t ffree;
    uint64_t namelen;
    char     fstype[16];
    char     reserved[8];
};

struct wc_utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domain[65];
};

struct wc_proc_entry {
    int32_t pid;
    int32_t ppid;
    int32_t state;
    int32_t reserved;
    char    name[24];
    int32_t uid;      /* owner uid, 0.1.823: ps USER column */
    int32_t reserved2;
};

#define WC_SEEK_SET 0
#define WC_SEEK_CUR 1
#define WC_SEEK_END 2

/* Structured result of the last kernel fetch: final URL status with HTTP code,
 * received body bytes, duration, certificate state and the failed stage.
 * Written into a caller-owned struct (checked like wc_net_tls). */
#define SYS_NET_STATUS     44   /* (struct wc_net_status *out)               */
#define WC_NET_STAGE_NONE  0
#define WC_NET_STAGE_DNS   1
#define WC_NET_STAGE_TCP   2
#define WC_NET_STAGE_TLS   3
#define WC_NET_STAGE_CERT  4
#define WC_NET_STAGE_HTTP  5
#define WC_NET_STAGE_OK    6

struct wc_net_status {
    int32_t  done;                  /* 1 once the request finished              */
    int32_t  ok;                    /* 1 when a page/body was stored            */
    int32_t  stage;                 /* failed WC_NET_STAGE_* or OK              */
    int32_t  http_code;             /* last HTTP status code, 0 if none         */
    int32_t  secure;                /* 1 for https://                           */
    int32_t  cert_accepted;         /* 1 when hostname/issuer checks passed     */
    int32_t  http2;                 /* 1 when the response came over HTTP/2     */
    uint64_t bytes;                 /* body bytes received (decoded for chunked)*/
    uint64_t duration_ms;           /* transfer time, 100 Hz ticks * 10         */
    char     detail[96];            /* failure message or empty                 */
    char     cert[192];             /* TLS/certificate summary or empty         */
    uint64_t total_bytes;           /* announced body size, 0 if unknown        */
    uint64_t transfer_bytes;        /* live body bytes received so far          */
};

struct wc_audio_info {
    int32_t  present;
    int32_t  playing;
    int32_t  rate;
    int32_t  volume;
    uint32_t reserved;
    uint64_t total;
    uint64_t position;
};

struct wc_udp_addr {
    uint32_t ip;                    /* packed big-endian: 10.0.2.2 = 0x0a000202 */
    uint16_t port;
    uint16_t reserved;
};

struct wc_udp_msg {
    uint32_t dst_ip;
    uint16_t dst_port;
    uint16_t reserved;
    uint64_t buf;
    uint64_t len;
    uint64_t dst_path;          /* AF_UNIX: chemin complet (0 si IPv4) */
};

/* Requete de reception bloquante sur un socket (UDP ou TCP). */
struct wc_recvfrom_req {
    uint64_t buf;
    uint64_t cap;
    uint64_t from;              /* struct wc_udp_addr * ou 0 */
    int32_t  timeout_ms;
    int32_t  reserved;
};

/* Etat de l'interface tel que `ifconfig`, `ip addr` et `route` le lisent. */
struct wc_netcfg {
    uint8_t  ip[4];
    uint8_t  mask[4];
    uint8_t  gw[4];
    uint8_t  dns[4];
    uint8_t  mac[6];
    uint8_t  dhcp;              /* 1 = bail DHCP, 0 = adresse manuelle       */
    uint8_t  link;              /* 1 = carte prete + adresse en place       */
    uint8_t  up;                /* 1 = carte active                         */
    uint8_t  reserved;
    uint16_t reserved2;
    uint32_t lease_secs;
    uint32_t lease_age;
};

/* Requete du ping ICMP reel : adresse ou nom deja resolu en quadripode. */
struct wc_ping_req {
    char     ip[16];
    int32_t  count;             /* 1..10                                   */
    int32_t  timeout_ms;        /* attente par echo                        */
    int32_t  size;              /* octets de donnees (0..256)              */
    int32_t  ttl;
};

/* Resultat du ping : compteurs, bornes et duree de chaque echo en ms. */
struct wc_ping_result {
    int32_t  sent;
    int32_t  recv;
    int32_t  rtt_min;
    int32_t  rtt_max;
    int32_t  ttl;
    int32_t  loopback;
    int32_t  rtts[10];
};

struct wc_pointer_info {
    int32_t  x, y;                  /* pointer relative to content area, px     */
    int32_t  width, height;         /* content area size in px                  */
    int32_t  left;                  /* left button currently held               */
    int32_t  clicked;               /* 1 = unconsumed click in the window body  */
    int32_t  click_x, click_y;      /* that click, in content coordinates       */
    int32_t  fullscreen;            /* 1 while the window fills the screen      */
    int32_t  reserved;
    int32_t  right_clicked;         /* 1 = unconsumed right click in body       */
    int32_t  right_click_x, right_click_y; /* right click in content coords     */
    int32_t  middle_clicked;        /* 1 = unconsumed middle click in body      */
    int32_t  middle_click_x, middle_click_y; /* middle click in content coords   */
};

struct wc_proc_info {
    int32_t  pid;
    int32_t  ppid;
    int32_t  state;                 /* enum proc_state value (2 = READY/RUNNING) */
    int32_t  priority;
    uint32_t reserved;
    uint32_t kstack_peak;           /* kernel stack high-water mark, bytes       */
    uint64_t pages;                 /* image + stack leaf frames mapped          */
    uint64_t pages_limit;           /* PROC_MEM_LIMIT_PAGES                      */
    uint64_t cpu_ticks;             /* 100 Hz ticks charged to this task         */
    uint64_t cpu_limit;             /* PROC_CPU_LIMIT_TICKS                      */
    uint64_t kstack_size;           /* PROC_KSTACK_SIZE                          */
    int32_t  cpu;                   /* owning core (0 = BSP, 1 = AP)             */
};

struct wc_rtc {
    int32_t hour, minute, second;   /* 24-hour, decoded by the driver   */
    int32_t day, month, year2;      /* day 1..31, month 1..12, two-digit year */
};

/* --- signals ------------------------------------------------------------ */
/* Only SIGKILL can be *sent* by kill(): there is no delivery, no masking, no
 * handler. It is Linux's number because Linux's numbers are the whole reason
 * for this header's errno choices.
 *
 * v0.1.68 gives the same numbers a second job: when the CPU raises a fault in
 * ring 3, the kernel ends that program with code -SIGSEGV, -SIGILL or -SIGFPE
 * and prints it like any other exit. A parent's wait() therefore sees -11 for a
 * page fault, -4 for an illegal instruction and -8 for a division by zero, and
 * a window's "finished" row says the same. These are exit codes, not signals
 * delivered to a handler. */
#define SIGHUP        1
#define SIGINT        2
#define SIGQUIT       3
#define SIGILL        4                /* invalid opcode               */
#define SIGFPE        8                /* divide error                 */
#define SIGKILL       9
#define SIGUSR1      10
#define SIGUSR2      12
#define SIGSEGV      11
#define SIGALRM      14
#define SIGCONT      18
#define SIGSTOP      19
#define SIGTSTP      20                /* interactive stop (Ctrl+Z)       */
#define SIGPIPE      13
#define SIGTERM      15
#define SIGCHLD      17

/* --- directory entries ------------------------------------------------- */
/* One file's metadata, copied to the caller by SYS_GETDIRENT. Fixed size and
 * fixed offsets because it crosses a privilege boundary: a program built for
 * this kernel has to be able to lay the same bytes out without our headers.
 * `name` has no leading '/' - the initrd stores it that way - and is always
 * NUL-terminated inside the 64 bytes. */
#define WC_NAME_MAX 64

struct wc_dirent {
    uint64_t size;
    uint64_t namelen;               /* strlen(name), excluding the NUL */
    /* 1 when the entry is a directory. The two stores are flat, so this is a
     * label on a name ("tmp/Projets") rather than an inode; Explorer reads it
     * to draw a folder and to decide whether a path is one. */
    uint64_t flags;
    char     name[WC_NAME_MAX];
};

#define WC_ENTRY_DIR 1
#define WC_ENTRY_HIDDEN 2
#define WC_ENTRY_LINK 4
#define WC_ENTRY_FIFO 8
#define WC_ENTRY_SOCK 16

/* --- the three standard descriptors ----------------------------------- */
#define STDIN_FILENO   0
#define STDOUT_FILENO  1
#define STDERR_FILENO  2

/* Anything the kernel hands back to userland is negative on failure, so a
 * program can test `rax < 0` without knowing the table. */
#define WC_EPERM    (-1)
#define WC_ENOENT   (-2)
#define WC_ENOEXEC  (-8)
#define WC_ESRCH    (-3)                /* no such process               */
#define WC_EINTR    (-4)                /* interrupted by a signal       */
#define WC_EBADF    (-9)
#define WC_ECHILD   (-10)               /* no children to wait for   */
#define WC_EAGAIN   (-11)               /* try again: resource not ready */
#define WC_ENOMEM   (-12)
#define WC_EACCES   (-13)
#define WC_EFAULT   (-14)
#define WC_ENOTDIR  (-20)
#define WC_EISDIR   (-21)
#define WC_EPIPE    (-32)
#define WC_ENOTEMPTY (-39)
#define WC_EBUSY    (-16)                /* somebody else is using it now */
#define WC_EEXIST   (-17)               /* the name is already taken    */
#define WC_AF_UNIX  1
#define WC_AF_INET  2
#define WC_SOCK_STREAM 1
#define WC_SOCK_DGRAM  2
#define WC_EINVAL   (-22)
#define WC_EMFILE   (-24)
#define WC_ENOSPC   (-28)               /* the writable store is full   */
#define WC_ESPIPE   (-29)               /* lseek on a pipe/console      */
#define WC_ENAMETOOLONG (-36)
#define WC_ENOSYS   (-38)
#define WC_EROFS   (-30)                /* read-only file system        */
#define WC_EOPNOTSUPP (-95)
#define WC_ELOOP    (-40)                /* too many symbolic links */
#define WC_ERANGE   (-75)
#define WC_EAFNOSUPPORT (-97)           /* adresse/socket family not supported */
#define WC_EADDRINUSE   (-98)           /* path or port already bound         */
#define WC_ECONNREFUSED (-111)          /* nobody is listening at that path   */
#define WC_ENOTCONN     (-107)          /* socket is not connected            */
#define WC_EDESTADDRREQ (-89)           /* no destination address given       */
#define WC_EMSGSIZE     (-90)           /* datagram is too large              */
#define WC_ENOTSOCK     (-88)           /* descriptor is not a socket         */

#endif
