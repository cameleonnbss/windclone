/* WindClone — /bin/badptr: prove hostile pointers cannot fool syscall borders.
 *
 * Every call below passes NULL, a kernel address or an unmapped user address.
 * The kernel must answer -WC_EFAULT (-14) or refuse before touching the pointer.
 * Then the program reads a kernel virtual address itself: ring 3 must take a
 * page fault, the kernel must kill only this task with SIGSEGV (-11), and the
 * line at the end must never appear.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static void res(const char *what, long r)
{
    char line[96];
    unsigned n = wc_app_str(line, 0, "badptr: ");
    n = wc_app_str(line, n, what);
    n = wc_app_str(line, n, " -> ");
    n = wc_app_signed(line, n, r);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    wc_puts("badptr: probing syscall borders\n");
    res("write NULL", wc_write(1, (const void *)0, 8));
    res("write kernel", wc_write(1, (const void *)0xffffffff80000000ULL, 8));
    res("open unmapped", wc_open((const char *)0x1000));
    res("open kernel", wc_open((const char *)0xffffffff80000000ULL));
    res("rtc kernel", wc_rtc((struct wc_rtc *)0xffffffff80000000ULL));
    res("dirent kernel", wc_getdirent(0, (struct wc_dirent *)0xffffffff80000000ULL));
    res("clipboard NULL", wc_clipboard_set((const void *)0, 8));
    res("udp recv bad", wc_udp_recv(0, (void *)0xffffffff80000000ULL, 32, 0));
    res("audio info bad", wc_audio_info((struct wc_audio_info *)0xffffffff80000000ULL));
    res("audio wav bad", wc_audio_play_wav((const void *)0xffffffff80000000ULL, 64));
    res("proc info bad", wc_proc_info(0, (struct wc_proc_info *)0xffffffff80000000ULL));
    /* 64-bit register arguments must not narrow to a valid descriptor or
     * env slot: 0x100000000 aliased fd 0 and slot 0 before the border check. */
    res("write high fd", wc_write(0x100000000L, "x", 1));
    res("close high fd", wc_close(0x100000000L));
    res("lseek high fd", wc_lseek(0x100000000L, 0, 0));
    res("dup high fd", wc_dup(0x100000000L));
    res("fcntl high fd", wc_fcntl(0x100000000L, WC_F_GETFD, 0));
    char envbuf[64];
    res("getenv_at high index", wc_getenv_at(0x100000000L, envbuf, sizeof envbuf));

    wc_puts("badptr: reading kernel memory from ring 3\n");
    volatile unsigned long *k = (volatile unsigned long *)0xffffffff80000000ULL;
    unsigned long v = *k;
    (void)v;
    wc_puts("badptr: THIS LINE MUST NOT APPEAR\n");
    wc_exit(0);
}
