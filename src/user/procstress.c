/* WindClone — /bin/procstress: fork/spawn massif sans fuite (v0.1.799).
 *
 * Le parent cree 64 enfants par fork (8 par vague, attendus et reaps), puis
 * 24 processus par spawn/exec (/bin/true). Chaque enfant fork ouvre /etc/motd,
 * lit dedans, mappe 16 Kio anonyme, ecrit, demappe et sort SANS fermer son
 * descripteur : c'est le noyau qui doit tout liberer a sa mort.
 *
 * Le parent verifie ensuite sa propre table de descripteurs : 1024
 * open/close et 256 pipe/close doivent reutiliser les memes numeros sans
 * atteindre WC_EMFILE. Le scenario QEMU compare `meminfo` avant/apres
 * (pmm_free, procs, fds, udp) apres un premier passage d'echauffement.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"

#define FORKS 64
#define WAVE 8
#define SPAWNS 24
#define FD_OPENS 1024
#define PIPE_OPS 256

static unsigned app_str(char *line, unsigned n, const char *s)
{
    while (*s && n < 150)
        line[n++] = *s++;
    return n;
}

static unsigned app_num(char *line, unsigned n, unsigned long v)
{
    char digits[24];
    unsigned d = 0;
    if (v == 0)
        digits[d++] = '0';
    while (v > 0) {
        digits[d++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (d > 0 && n < 150)
        line[n++] = digits[--d];
    return n;
}

static void report(unsigned long forks, unsigned long spawns,
                   unsigned long opens, unsigned long pipes,
                   unsigned long first_fd)
{
    char line[160];
    unsigned n = 0;
    n = app_str(line, n, "[procstress] PASS forks=");
    n = app_num(line, n, forks);
    n = app_str(line, n, " spawns=");
    n = app_num(line, n, spawns);
    n = app_str(line, n, " fd_opens=");
    n = app_num(line, n, opens);
    n = app_str(line, n, " pipes=");
    n = app_num(line, n, pipes);
    n = app_str(line, n, " first_fd=");
    n = app_num(line, n, first_fd);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

static int child_work(void)
{
    long fd = wc_open("/etc/motd");
    if (fd < 0)
        return 11;
    char buf[32];
    long r = wc_read(fd, buf, sizeof buf);
    if (r <= 0)
        return 12;
    unsigned char *p = (unsigned char *)wc_mmap(0, 16384,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED)
        return 13;
    p[0] = 0x5A;
    p[4096] = 0x6B;
    p[16383] = 0x7C;
    if (p[0] != 0x5A || p[4096] != 0x6B || p[16383] != 0x7C)
        return 14;
    if (wc_munmap(p, 16384) != 0)
        return 15;
    /* Deliberately do NOT close fd: process exit must release it. */
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    int total_fork = 0;

    for (int done = 0; done < FORKS; done += WAVE) {
        long pids[WAVE];
        int made = 0;
        for (int i = 0; i < WAVE && done + i < FORKS; i++) {
            long pid = wc_fork();
            if (pid < 0) {
                wc_puts("[procstress] fork failed\n");
                wc_exit(20);
            }
            if (pid == 0)
                wc_exit(child_work());
            pids[made++] = pid;
        }
        for (int i = 0; i < made; i++) {
            int st = -1;
            long w = wc_waitpid(pids[i], &st, 0);
            if (w != pids[i] || st != 0) {
                wc_puts("[procstress] fork child failed\n");
                wc_exit(21);
            }
            total_fork++;
        }
    }

    int total_spawn = 0;
    char *sargv[2];
    sargv[0] = (char *)"true";
    sargv[1] = 0;
    for (int i = 0; i < SPAWNS; i++) {
        long pid = wc_spawn_args("/bin/true", 1, sargv);
        if (pid < 0) {
            wc_puts("[procstress] spawn failed\n");
            wc_exit(22);
        }
        int st = -1;
        long w = wc_waitpid(pid, &st, 0);
        if (w != pid || st != 0) {
            wc_puts("[procstress] spawn child failed\n");
            wc_exit(23);
        }
        total_spawn++;
    }

    /* Descriptor table stress in the parent: every open/close must reuse the
     * same lowest free fd, and every pipe pair must come and go cleanly. */
    long first_fd = -1;
    for (int i = 0; i < FD_OPENS; i++) {
        long fd = wc_open("/etc/motd");
        if (fd < 3) {
            wc_puts("[procstress] open/close failed\n");
            wc_exit(24);
        }
        if (first_fd < 0)
            first_fd = fd;
        else if (fd != first_fd) {
            wc_puts("[procstress] fd drift\n");
            wc_exit(25);
        }
        if (wc_close(fd) != 0) {
            wc_puts("[procstress] close failed\n");
            wc_exit(26);
        }
    }
    for (int i = 0; i < PIPE_OPS; i++) {
        int fds[2] = { -1, -1 };
        if (wc_pipe(fds) != 0 || fds[0] < 3 || fds[1] < 3) {
            wc_puts("[procstress] pipe failed\n");
            wc_exit(27);
        }
        if (wc_close(fds[0]) != 0 || wc_close(fds[1]) != 0) {
            wc_puts("[procstress] pipe close failed\n");
            wc_exit(28);
        }
    }

    report((unsigned long)total_fork, (unsigned long)total_spawn,
           (unsigned long)FD_OPENS, (unsigned long)PIPE_OPS,
           (unsigned long)first_fd);
    wc_exit(0);
}
