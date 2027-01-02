/* WindClone — host syscall emulation for userland tests (WC_HOST).
 *
 * Maps the windclone syscall numbers and argument conventions to the host
 * POSIX calls so a freestanding userland program (compiled with -DWC_HOST)
 * can be exercised on the build machine.  Used by build/sh_host and the host
 * shell test script; it is NOT part of the kernel or the initrd.
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/un.h>
#include <poll.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>

#include "wcuser.h"

static long neg_errno(void)
{
    return -errno;
}

static int host_prio_val[4096];
static unsigned char host_prio_set[4096];

static const char *host_map_exec(const char *path)
{
    const char *dir = getenv("WC_HOST_BIN_DIR");
    if (dir == NULL || dir[0] == '\0' || path == NULL || path[0] != '/')
        return path;
    const char *base = path;
    for (const char *q = path; *q; q++)
        if (*q == '/')
            base = q + 1;
    static char bufs[4][4096];
    static unsigned idx;
    char *b = bufs[idx++ % 4];
    if (strcmp(base, "sh") == 0)
        snprintf(b, sizeof bufs[0], "%s/sh_host", dir);
    else
        snprintf(b, sizeof bufs[0], "%s/%s_host_bin", dir, base);
    if (access(b, X_OK) == 0)
        return b;
    return path;
}

static const char *host_map_path(const char *path)
{
    if (path == NULL)
        return path;
    {
        const char *root = getenv("WC_HOST_ROOT");
        if (root != NULL && root[0] != '\0' && path[0] == '/') {
            static char mapbuf[8][4096];
            static unsigned mapidx;
            char *b = mapbuf[mapidx++ % 8];
            snprintf(b, sizeof mapbuf[0], "%s%s", root, path);
            return b;
        }
    }
    if (strcmp(path, "/proc/kmsg") == 0) {
        const char *alt = getenv("WC_HOST_KMSG");
        if (alt != NULL && alt[0] != '\0')
            return alt;
    }
    return path;
}

static long host_open_dir(int dirfd, const char *path, long flags)
{
    int f = 0;
    long acc = flags & WC_O_ACCMODE;
    if (acc == WC_O_WRONLY) f |= O_WRONLY;
    else if (acc == WC_O_RDWR) f |= O_RDWR;
    else f |= O_RDONLY;
    if (flags & WC_O_CREAT) f |= O_CREAT;
    if (flags & WC_O_TRUNC) f |= O_TRUNC;
    if (flags & WC_O_EXCL) f |= O_EXCL;
    if (flags & WC_O_APPEND) f |= O_APPEND;
    if (flags & WC_O_DIRECTORY) f |= O_DIRECTORY;
    if (dirfd == WC_AT_FDCWD) {
        int r = open(host_map_path(path), f, 0644);
        return r < 0 ? neg_errno() : r;
    }
    int r = openat((int)dirfd, host_map_path(path), f, 0644);
    return r < 0 ? neg_errno() : r;
}

static long host_open(const char *path, long flags)
{
    return host_open_dir(WC_AT_FDCWD, path, flags);
}

static void host_store_stat(const struct stat *st, struct wc_stat *out)
{
    memset(out, 0, sizeof *out);
    out->size = (uint64_t)st->st_size;
    out->mtime = (uint64_t)st->st_mtime;
    out->atime = (uint64_t)st->st_atime;
    out->ctime = (uint64_t)st->st_ctime;
    out->mode = (uint32_t)st->st_mode;
    out->uid = (uint32_t)st->st_uid;
    out->gid = (uint32_t)st->st_gid;
    out->ino = (uint64_t)st->st_ino;
    out->nlink = (uint32_t)st->st_nlink;
    if (S_ISCHR(st->st_mode) || S_ISBLK(st->st_mode)) {
        out->rdev_major = (uint32_t)major(st->st_rdev);
        out->rdev_minor = (uint32_t)minor(st->st_rdev);
    }
    if (S_ISDIR(st->st_mode))
        out->type = WC_ENTRY_DIR;
    else if (S_ISLNK(st->st_mode))
        out->type = WC_ENTRY_LINK;
    else if (S_ISFIFO(st->st_mode))
        out->type = WC_ENTRY_FIFO;
    else if (S_ISSOCK(st->st_mode))
        out->type = WC_ENTRY_SOCK;
    else
        out->type = 0;
}

static long host_stat_common(const char *path, struct wc_stat *out, int follow)
{
    struct stat st;
    const char *mp = host_map_path(path);
    int r = follow ? stat(mp, &st) : lstat(mp, &st);
    if (r < 0)
        return neg_errno();
    host_store_stat(&st, out);
    return 0;
}

static long host_fd_stat(int fd, struct wc_stat *out)
{
    struct stat st;
    if (fstat(fd, &st) < 0)
        return neg_errno();
    host_store_stat(&st, out);
    return 0;
}

/* Convert wc_timespec[2] to timespec[2], refusing what the kernel refuses. */
static long host_times(const struct wc_timespec *in, struct timespec ts[2],
                       struct timespec **out)
{
    *out = NULL;
    if (in == NULL)
        return 0;
    for (int i = 0; i < 2; i++) {
        int64_t ns = in[i].tv_nsec;
        if (in[i].tv_sec < 0)
            return -EINVAL;
        ts[i].tv_sec = (time_t)in[i].tv_sec;
        if (ns == WC_UTIME_NOW)
            ts[i].tv_nsec = UTIME_NOW;
        else if (ns == WC_UTIME_OMIT)
            ts[i].tv_nsec = UTIME_OMIT;
        else if (ns < 0 || ns > 999999999)
            return -EINVAL;
        else
            ts[i].tv_nsec = (long)ns;
    }
    *out = ts;
    return 0;
}

static long host_readdir(const char *path, unsigned long index,
                         struct wc_dirent *out)
{
    const char *mp = host_map_path(path);
    DIR *d = opendir(mp);
    if (d == NULL)
        return neg_errno();
    struct dirent *de;
    unsigned long i = 0;
    while ((de = readdir(d)) != NULL) {
        if (i == index) {
            struct stat st;
            char full[4096];
            memset(out, 0, sizeof *out);
            snprintf(full, sizeof full, "%s/%s", mp, de->d_name);
            int ok = stat(full, &st) == 0;
            if (ok && S_ISDIR(st.st_mode))
                out->flags = WC_ENTRY_DIR;
            size_t n = strlen(de->d_name);
            if (n >= sizeof out->name)
                n = sizeof out->name - 1;
            memcpy(out->name, de->d_name, n);
            out->name[n] = '\0';
            out->namelen = n;
            out->size = ok ? (uint64_t)st.st_size : 0;
            closedir(d);
            return 0;
        }
        i++;
    }
    closedir(d);
    return -ENOENT;
}

static void host_sig_handler(int sig)
{
    /* nothing: wc_sigaction installed a real handler through a trampoline */
    (void)sig;
}

static struct sigaction g_sa[65];
static int g_sig_installed[65];

static void host_dispatch(int sig)
{
    struct sigaction *sa = &g_sa[sig];
    if (sa->sa_handler != SIG_DFL && sa->sa_handler != SIG_IGN) {
        void (*fn)(int) = (void (*)(int))(uintptr_t)sa->sa_handler;
        fn(sig);
    }
}


/* --- AF_UNIX socket emulation for host userland tests (0.1.908) --------- */
#define HOST_SOCK_MAX 4096
static int host_sock_dom[HOST_SOCK_MAX];
static int host_sock_typ[HOST_SOCK_MAX];
static int host_sock_pair[HOST_SOCK_MAX];
static char host_sock_bound[HOST_SOCK_MAX][160];

static void host_sock_note(int fd, int dom, int typ)
{
    if (fd >= 0 && fd < HOST_SOCK_MAX) {
        host_sock_dom[fd] = dom;
        host_sock_typ[fd] = typ;
        host_sock_pair[fd] = 0;
        host_sock_bound[fd][0] = '\0';
    }
}

static int host_sock_domain(int fd)
{
    if (fd >= 0 && fd < HOST_SOCK_MAX)
        return host_sock_dom[fd];
    return 0;
}

static long long host_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int host_poll_fd(int fd, short events, long timeout_ms)
{
    struct pollfd p;
    p.fd = fd;
    p.events = events;
    p.revents = 0;
    int r;
    do {
        r = poll(&p, 1, timeout_ms > 0 ? (int)timeout_ms : 0);
    } while (r < 0 && errno == EINTR);
    return r;
}

static int host_un_addr(struct sockaddr_un *sa, const char *path)
{
    memset(sa, 0, sizeof *sa);
    sa->sun_family = AF_UNIX;
    const char *mapped = host_map_path(path);
    if (mapped == NULL || strlen(mapped) >= sizeof sa->sun_path)
        return -ENAMETOOLONG;
    size_t ml = strlen(mapped);
    memcpy(sa->sun_path, mapped, ml + 1);
    return 0;
}

long wc_call1(long nr, long a0)
{
    return wc_call2(nr, a0, 0);
}

long wc_call2(long nr, long a0, long a1)
{
    return wc_call3(nr, a0, a1, 0);
}

long wc_call3(long nr, long a0, long a1, long a2)
{
    return wc_call4(nr, a0, a1, a2, 0);
}

long wc_call4(long nr, long a0, long a1, long a2, long a3)
{
    return wc_call5(nr, a0, a1, a2, a3, 0);
}

long wc_call5(long nr, long a0, long a1, long a2, long a3, long a4)
{
    (void)a4;
    switch (nr) {
    case SYS_WRITE:
        return (long)write((int)a0, (const void *)a1, (size_t)a2);
    case SYS_READ:
        return (long)read((int)a0, (void *)a1, (size_t)a2);
    case SYS_EXIT:
        _exit((int)a0);
    case SYS_OPEN:
        return host_open((const char *)a0, 0);
    case SYS_OPEN2:
        return host_open((const char *)a0, a1);
    case SYS_OPENAT:
        return host_open_dir((int)a0, (const char *)a1, a2);
    case SYS_FSTATAT: {
        if ((a3 & ~(long)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
            return -EINVAL;
        struct stat st;
        int fl = 0;
        if (a3 & WC_AT_SYMLINK_NOFOLLOW) fl |= AT_SYMLINK_NOFOLLOW;
        if (a3 & WC_AT_EMPTY_PATH) fl |= AT_EMPTY_PATH;
        if (fstatat((int)a0, host_map_path((const char *)a1), &st, fl) < 0)
            return neg_errno();
        host_store_stat(&st, (struct wc_stat *)a2);
        return 0;
    }
    case SYS_FCHMODAT: {
        if ((a3 & ~(long)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
            return -EINVAL;
        const char *path = (const char *)a1;
        if ((a3 & WC_AT_EMPTY_PATH) && path != NULL && path[0] == '\0')
            return fchmod((int)a0, (mode_t)a2) < 0 ? neg_errno() : 0;
        if (a3 & WC_AT_SYMLINK_NOFOLLOW) {
            struct stat st;
            if (fstatat((int)a0, path, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISLNK(st.st_mode))
                return -EOPNOTSUPP;
        }
        if (fchmodat((int)a0, path, (mode_t)a2, 0) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_FCHOWNAT: {
        if ((a4 & ~(long)(WC_AT_SYMLINK_NOFOLLOW | WC_AT_EMPTY_PATH)) != 0)
            return -EINVAL;
        int fl = 0;
        if (a4 & WC_AT_SYMLINK_NOFOLLOW) fl |= AT_SYMLINK_NOFOLLOW;
        if (a4 & WC_AT_EMPTY_PATH) fl |= AT_EMPTY_PATH;
        if (fchownat((int)a0, host_map_path((const char *)a1), (uid_t)a2, (gid_t)a3, fl) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_CLOSE:
        return close((int)a0) < 0 ? neg_errno() : 0;
    case SYS_GETPID:
        return (long)getpid();
    case SYS_GETPPID:
        return (long)getppid();
    case SYS_FORK:
        return (long)fork();
    case SYS_SPAWN: {
        const char *spath = (const char *)a0;
        char **sargv = (char **)a2;
        long spid = (long)fork();
        if (spid < 0)
            return neg_errno();
        if (spid == 0) {
            if (sargv != NULL && sargv[1] != NULL && sargv[1][0] == '/' &&
                strcmp(spath, "/bin/sh") == 0)
                sargv[1] = (char *)host_map_path(sargv[1]);
            execv(host_map_exec(spath), sargv);
            _exit(127);
        }
        return spid;
    }
    case SYS_EXEC: {
        const char *path = (const char *)a0;
        char **argv = (char **)a2;
        char **envp = (char **)a3;
        extern char **environ;
        static char *merged[256];
        int m = 0;
        if (environ != NULL) {
            for (int i = 0; environ[i] != NULL && m < 250; i++) {
                const char *eq = environ[i];
                while (*eq && *eq != '=')
                    eq++;
                int over = 0;
                if (*eq == '=' && envp != NULL) {
                    size_t nl = (size_t)(eq - environ[i]);
                    for (int k = 0; envp[k] != NULL; k++) {
                        if (strncmp(envp[k], environ[i], nl) == 0 &&
                            envp[k][nl] == '=') {
                            over = 1;
                            break;
                        }
                    }
                }
                if (!over)
                    merged[m++] = environ[i];
            }
        }
        if (envp != NULL)
            for (int k = 0; envp[k] != NULL && m < 255; k++)
                merged[m++] = envp[k];
        merged[m] = NULL;
        execve(host_map_exec(path), argv, merged);
        return -errno;
    }
    case SYS_PIPE: {
        int fds[2];
        if (pipe(fds) < 0)
            return neg_errno();
        ((int *)a0)[0] = fds[0];
        ((int *)a0)[1] = fds[1];
        return 0;
    }
    case SYS_DUP:
        return (long)dup((int)a0);
    case SYS_DUP2:
        return dup2((int)a0, (int)a1) < 0 ? neg_errno() : a1;
    case SYS_FCNTL:
        if (a1 == WC_F_GETFD) {
            int fl = fcntl((int)a0, F_GETFD);
            return fl < 0 ? neg_errno() : (long)fl;
        }
        return -EINVAL;
    case SYS_STAT:
        return host_stat_common((const char *)a0, (struct wc_stat *)a1, 1);
    case SYS_LSTAT:
        return host_stat_common((const char *)a0, (struct wc_stat *)a1, 0);
    case SYS_READDIR:
        return host_readdir((const char *)a0, (unsigned long)a1,
                            (struct wc_dirent *)a2);
    case SYS_MKDIR:
        return mkdir(host_map_path((const char *)a0), (mode_t)a1) < 0 ? neg_errno() : 0;
    case SYS_RMDIR:
        return rmdir(host_map_path((const char *)a0)) < 0 ? neg_errno() : 0;
    case SYS_MKFIFO:
        return mkfifo(host_map_path((const char *)a0), (mode_t)a1) < 0
                   ? neg_errno() : 0;
    case SYS_UNLINK:
        return unlink(host_map_path((const char *)a0)) < 0 ? neg_errno() : 0;
    case SYS_RENAME:
        return rename(host_map_path((const char *)a0),
                      host_map_path((const char *)a1)) < 0 ? neg_errno() : 0;
    case SYS_CHMOD:
        return chmod(host_map_path((const char *)a0), (mode_t)a1) < 0 ? neg_errno() : 0;
    case SYS_CHOWN:
        return chown(host_map_path((const char *)a0), (uid_t)a1, (gid_t)a2) < 0 ? neg_errno() : 0;
    case SYS_LCHOWN:
        return lchown(host_map_path((const char *)a0), (uid_t)a1, (gid_t)a2) < 0 ? neg_errno() : 0;
    case SYS_UMASK:
        if ((unsigned long)a0 == ~0UL) {
            mode_t old = umask(0);
            umask(old);
            return (long)old;
        }
        {
            mode_t old = umask((mode_t)a0 & 0777);
            return (long)old;
        }
    case SYS_ACCESS:
        return access(host_map_path((const char *)a0), (int)a1) < 0 ? neg_errno() : 0;
    case SYS_GETENV_AT: {
        extern char **environ;
        unsigned long idx = (unsigned long)a0;
        if (environ == NULL)
            return -ENOENT;
        for (unsigned long i = 0; i < idx && environ[i] != NULL; i++)
            ;
        if (environ[idx] == NULL)
            return -ENOENT;
        size_t len = strlen(environ[idx]);
        if (len + 1 > (size_t)a2)
            return -ERANGE;
        memcpy((char *)a1, environ[idx], len + 1);
        return 0;   /* same contract as SYS_GETENV_AT in the kernel */
    }
    case SYS_GETENV: {
        const char *v = getenv((const char *)a0);
        if (v == NULL)
            return -ENOENT;
        size_t len = strlen(v);
        if (len + 1 > (size_t)a2)
            return -ERANGE;
        memcpy((char *)a1, v, len + 1);
        return 0;
    }
    case SYS_SETENV:
        if (a1 == 0) {
            unsetenv((const char *)a0);
            return 0;
        }
        return setenv((const char *)a0, (const char *)a1, 1) < 0 ? neg_errno() : 0;
    case SYS_SLEEP:
        usleep((useconds_t)(a0 * 1000));
        return 0;
    case SYS_CHDIR:
        return chdir(host_map_path((const char *)a0)) < 0 ? neg_errno() : 0;
    case SYS_GETCWD:
        if (getcwd((char *)a0, (size_t)a1) == NULL)
            return neg_errno();
        return 0;
    case SYS_STDIN: {
        struct stat sst;
        if (fstat(0, &sst) == 0 && S_ISSOCK(sst.st_mode))
            return 0;               /* socket: interactive shell */
        return !isatty(0);
    }
    case SYS_WAITPID: {
        int st = 0;
        int opts = (int)a2;
        int wopts = 0;
        if (opts & WC_WNOHANG)
            wopts |= WNOHANG;
        if (opts & WC_WUNTRACED)
            wopts |= WUNTRACED;
#ifdef WCONTINUED
        if (opts & WC_WCONTINUED)
            wopts |= WCONTINUED;
#endif
        long r;
        do {
            r = (long)waitpid((pid_t)a0, &st, wopts);
        } while (r < 0 && errno == EINTR);
        if (r < 0)
            return neg_errno();
        if (r == 0)
            return 0;
        if (a1 != 0) {
            if (WIFEXITED(st))
                *(int *)a1 = WEXITSTATUS(st);
            else if (WIFSIGNALED(st))
                *(int *)a1 = -WTERMSIG(st);
            else if (WIFSTOPPED(st))
                *(int *)a1 = WC_WAIT_STOPPED | WSTOPSIG(st);
#ifdef WIFCONTINUED
            else if (WIFCONTINUED(st))
                *(int *)a1 = WC_WAIT_CONTINUED | SIGCONT;
#endif
            else
                *(int *)a1 = 0;
        }
        return r;
    }
    case SYS_KILL:
        return kill((pid_t)a0, (int)a1) < 0 ? neg_errno() : 0;
    case SYS_SETPGID:
        return setpgid((pid_t)a0, (pid_t)a1) < 0 ? neg_errno() : 0;
    case SYS_GETPGID:
        return (long)getpgid((pid_t)a0);
    case SYS_TCSETPGRP:
        return 0;
    case SYS_SIGACTION: {
        int sig = (int)a0;
        const struct wc_sigaction *act = (const struct wc_sigaction *)a1;
        if (sig <= 0 || sig > 64 || act == 0)
            return -EINVAL;
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        if (act->handler == WC_SIG_IGN) {
            sa.sa_handler = SIG_IGN;
            g_sa[sig].sa_handler = SIG_IGN;
        } else if (act->handler == WC_SIG_DFL) {
            sa.sa_handler = SIG_DFL;
            g_sa[sig].sa_handler = SIG_DFL;
        } else {
            g_sa[sig].sa_handler = (void (*)(int))(uintptr_t)act->handler;
            sa.sa_handler = host_dispatch;
            g_sig_installed[sig] = 1;
        }
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(sig, &sa, NULL);
        (void)host_sig_handler;
        return 0;
    }
    case SYS_SYMLINK:
        return symlink((const char *)a0, host_map_path((const char *)a1)) < 0 ? neg_errno() : 0;
    case SYS_READLINK: {
        ssize_t r = readlink(host_map_path((const char *)a0), (char *)a1, (size_t)a2);
        return r < 0 ? neg_errno() : (long)r;
    }
    case SYS_LINK:
        return link((const char *)a0, (const char *)a1) < 0 ? neg_errno() : 0;
    case SYS_TRUNCATE:
        return truncate((const char *)a0, (off_t)a1) < 0 ? neg_errno() : 0;
    case SYS_LSEEK:
        return (long)lseek((int)a0, (off_t)a1, (int)a2);
    case SYS_UTIMENSAT: {
        struct timespec ts[2];
        struct timespec *tp;
        if ((a2 & ~(long)WC_AT_SYMLINK_NOFOLLOW) != 0)
            return -EINVAL;
        long r = host_times((const struct wc_timespec *)a1, ts, &tp);
        if (r < 0)
            return r;
        int fl = (a2 & WC_AT_SYMLINK_NOFOLLOW) ? AT_SYMLINK_NOFOLLOW : 0;
        if (utimensat(AT_FDCWD, host_map_path((const char *)a0), tp, fl) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_LUTIMES: {
        struct timespec ts[2];
        struct timespec *tp;
        long r = host_times((const struct wc_timespec *)a1, ts, &tp);
        if (r < 0)
            return r;
        if (utimensat(AT_FDCWD, host_map_path((const char *)a0), tp, AT_SYMLINK_NOFOLLOW) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_RENAMEAT:
        return renameat((int)a0, (const char *)a1, (int)a2,
                        (const char *)a3) < 0 ? neg_errno() : 0;
    case SYS_LINKAT:
        if (a4 != 0)
            return -EINVAL;
        return linkat((int)a0, (const char *)a1, (int)a2, (const char *)a3,
                      0) < 0 ? neg_errno() : 0;
    case SYS_SYMLINKAT:
        return symlinkat((const char *)a0, (int)a1,
                         (const char *)a2) < 0 ? neg_errno() : 0;
    case SYS_READLINKAT: {
        ssize_t r = readlinkat((int)a0, (const char *)a1, (char *)a2,
                               (size_t)a3);
        return r < 0 ? neg_errno() : (long)r;
    }
    case SYS_MKDIRAT:
        return mkdirat((int)a0, host_map_path((const char *)a1), (mode_t)a2) < 0
               ? neg_errno() : 0;
    case SYS_UNLINKAT:
        return unlinkat((int)a0, host_map_path((const char *)a1),
                        (int)a2) < 0 ? neg_errno() : 0;
    case SYS_FSTATFS: {
        struct statvfs sv;
        if (fstatvfs((int)a0, &sv) < 0)
            return neg_errno();
        struct wc_statfs *out = (struct wc_statfs *)a1;
        memset(out, 0, sizeof *out);
        out->bsize = sv.f_bsize;
        out->blocks = sv.f_blocks;
        out->bfree = sv.f_bfree;
        out->bavail = sv.f_bavail;
        out->files = sv.f_files;
        out->ffree = sv.f_ffree;
        out->namelen = sv.f_namemax;
        memcpy(out->fstype, "host", 5);
        return 0;
    }
    case SYS_FUTIMENS: {
        struct timespec ts[2];
        struct timespec *tp;
        long r = host_times((const struct wc_timespec *)a1, ts, &tp);
        if (r < 0)
            return r;
        if (futimens((int)a0, tp) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_FCHMOD:
        return fchmod((int)a0, (mode_t)a1) < 0 ? neg_errno() : 0;
    case SYS_FCHOWN:
        return fchown((int)a0, (uid_t)a1, (gid_t)a2) < 0 ? neg_errno() : 0;
    case SYS_FTRUNCATE:
        return ftruncate((int)a0, (off_t)a1) < 0 ? neg_errno() : 0;
    case SYS_FSTAT:
        return host_fd_stat((int)a0, (struct wc_stat *)a1);
    case SYS_UNAME: {
        struct wc_utsname *u = (struct wc_utsname *)a0;
        memset(u, 0, sizeof *u);
        snprintf(u->sysname, sizeof u->sysname, "Linux");
        snprintf(u->nodename, sizeof u->nodename, "windclone");
        snprintf(u->release, sizeof u->release, "0.1.830");
        snprintf(u->version, sizeof u->version, "WindClone Unix #1");
        snprintf(u->machine, sizeof u->machine, "x86_64");
        return 0;
    }
    case SYS_GETUID:
        return getenv("WC_HOST_FAKE_ROOT") ? 0 : (long)getuid();
    case SYS_GETGID:
        return (long)getgid();
    case SYS_SETUID:
    case SYS_SETGID:
        return 0;                   /* host tests keep the caller's uid */
    case SYS_RUID:
        return getenv("WC_HOST_FAKE_ROOT") ? 0 : (long)getuid();
    case SYS_SCHED_YIELD:
        return 0;
    case SYS_TICKS:
        return (long)(time(NULL) * 1000);
    case SYS_MEM_LIMIT: {
        static long host_limit;
        long old = host_limit;
        if (a0 == 0)
            return host_limit;
        if (a0 < 0) {
            host_limit = 0;
            return old;
        }
        if (a0 < 4096)
            return -EINVAL;
        host_limit = a0;
        return old;
    }
    case SYS_PROC_LIST: {
        struct wc_proc_entry *out = (struct wc_proc_entry *)a0;
        long cap = a1;
        if (out == NULL || cap <= 0)
            return 0;
        int n = 0;
        if (cap > n) {
            memset(&out[n], 0, sizeof out[n]);
            out[n].pid = (int32_t)getpid();
            out[n].ppid = (int32_t)getppid();
            out[n].state = 2; /* running */
            snprintf(out[n].name, sizeof out[n].name, "%s", "ps");
            out[n].uid = (int32_t)getuid();
            n++;
        }
        if (cap > n) {
            memset(&out[n], 0, sizeof out[n]);
            out[n].pid = 4001;
            out[n].ppid = (int32_t)getpid();
            out[n].state = 4; /* sleeping */
            snprintf(out[n].name, sizeof out[n].name, "%s", "sleep");
            out[n].uid = (int32_t)getuid();
            n++;
        }
        if (cap > n) {
            memset(&out[n], 0, sizeof out[n]);
            out[n].pid = 4002;
            out[n].ppid = (int32_t)getpid();
            out[n].state = 3; /* zombie */
            snprintf(out[n].name, sizeof out[n].name, "%s", "defunct");
            out[n].uid = (int32_t)getuid();
            n++;
        }
        {
            const char *ep = getenv("WC_HOST_PROC_PID");
            if (ep != NULL && ep[0] != '\0' && cap > n) {
                int epi = atoi(ep);
                const char *en = getenv("WC_HOST_PROC_NAME");
                memset(&out[n], 0, sizeof out[n]);
                out[n].pid = epi;
                out[n].ppid = (int32_t)getpid();
                out[n].state = 4;
                snprintf(out[n].name, sizeof out[n].name, "%s",
                         (en != NULL && en[0] != '\0') ? en : "sleep");
                out[n].uid = (int32_t)getuid();
                n++;
            }
        }
        return n;
    }
    case SYS_PROC_INFO: {
        int32_t pid = (int32_t)a0;
        if (pid == 0)
            pid = (int32_t)getpid();
        if (pid != (int32_t)getpid() && pid != 4001 && pid != 4002)
            return -ESRCH;
        struct wc_proc_info *pi = (struct wc_proc_info *)a1;
        if (pi == NULL)
            return -EFAULT;
        memset(pi, 0, sizeof *pi);
        pi->pid = pid;
        pi->ppid = (pid == (int32_t)getpid()) ? (int32_t)getppid() : (int32_t)getpid();
        pi->state = pid == 4001 ? 4 : pid == 4002 ? 3 : 2;
        pi->cpu_ticks = pid == 4001 ? 25 : (uint64_t)((long double)clock() * 100.0L /
                                   (long double)CLOCKS_PER_SEC);
        pi->pages = pid == 4001 ? 32 : pid == 4002 ? 8 : 128;
        if (pid >= 0 && pid < 4096 && host_prio_set[pid])
            pi->priority = host_prio_val[pid];
        else
            pi->priority = 0;
        pi->pages_limit = 16384ULL * 4096ULL;
        pi->cpu_limit = 6000;
        pi->kstack_size = 16 * 1024;
        return 0;
    }
    case SYS_SETPRIORITY: {
        int32_t spid = (int32_t)a0;
        if (spid == 0)
            spid = (int32_t)getpid();
        if (spid < 0 || spid >= 4096 || a1 < -5 || a1 > 7)
            return -EINVAL;
        host_prio_val[spid] = (int)a1;
        host_prio_set[spid] = 1;
        return 0;
    }
    case SYS_SOCKET: {
        int dom = (a0 == WC_AF_UNIX) ? AF_UNIX : (a0 == WC_AF_INET) ? AF_INET : -1;
        int typ = (a1 == WC_SOCK_STREAM) ? SOCK_STREAM :
                  (a1 == WC_SOCK_DGRAM) ? SOCK_DGRAM : -1;
        if (dom < 0)
            return -EAFNOSUPPORT;
        if (typ < 0)
            return -EINVAL;
        int fd = socket(dom, typ, 0);
        if (fd < 0)
            return neg_errno();
        if (dom == AF_INET) {
            int one = 1;
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        }
        host_sock_note(fd, dom, typ);
        return fd;
    }
    case SYS_SOCKETPAIR: {
        int dom = (a0 == WC_AF_UNIX) ? AF_UNIX : -1;
        int typ = (a1 == WC_SOCK_STREAM) ? SOCK_STREAM :
                  (a1 == WC_SOCK_DGRAM) ? SOCK_DGRAM : -1;
        if (dom < 0)
            return -EAFNOSUPPORT;
        if (typ < 0 || a3 == 0)
            return -EINVAL;
        int fds[2];
        if (socketpair(AF_UNIX, typ, 0, fds) < 0)
            return neg_errno();
        host_sock_note(fds[0], AF_UNIX, typ);
        host_sock_note(fds[1], AF_UNIX, typ);
        host_sock_pair[fds[0]] = 1;
        host_sock_pair[fds[1]] = 1;
        ((int *)a3)[0] = fds[0];
        ((int *)a3)[1] = fds[1];
        return 0;
    }
    case SYS_BIND: {
        int fd = (int)a0;
        if (host_sock_domain(fd) == AF_UNIX) {
            struct sockaddr_un sa;
            const char *path = (const char *)a1;
            if (path == NULL)
                return -EINVAL;
            int er = host_un_addr(&sa, path);
            if (er < 0)
                return er;
            if (fd >= 0 && fd < HOST_SOCK_MAX && host_sock_pair[fd])
                return -EINVAL;
            if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0)
                return neg_errno();
            if (fd >= 0 && fd < HOST_SOCK_MAX) {
                size_t bl = strlen(sa.sun_path);
                if (bl >= sizeof host_sock_bound[0])
                    bl = sizeof host_sock_bound[0] - 1;
                memcpy(host_sock_bound[fd], sa.sun_path, bl);
                host_sock_bound[fd][bl] = '\0';
            }
            return 0;
        }
        if (host_sock_domain(fd) == AF_INET) {
            struct sockaddr_in sin;
            memset(&sin, 0, sizeof sin);
            sin.sin_family = AF_INET;
            sin.sin_port = htons((uint16_t)a1);
            sin.sin_addr.s_addr = htonl(INADDR_ANY);
            if (bind(fd, (struct sockaddr *)&sin, sizeof sin) < 0)
                return neg_errno();
            return 0;
        }
        return -EOPNOTSUPP;
    }
    case SYS_LISTEN:
        if (listen((int)a0, (int)a1) < 0)
            return neg_errno();
        return 0;
    case SYS_ACCEPT: {
        int fd = (int)a0;
        long timeout = (long)(int32_t)a2;
        long long deadline = host_now_ms() + (timeout > 0 ? timeout : 0);
        for (;;) {
            long rem = timeout > 0 ? deadline - host_now_ms() : 0;
            if (timeout > 0 && rem < 0)
                rem = 0;
            int pr = host_poll_fd(fd, POLLIN, rem);
            if (pr < 0)
                return neg_errno();
            if (pr == 0)
                return -EAGAIN;
            struct sockaddr_storage ss;
            socklen_t sl = sizeof ss;
            int child = accept(fd, (struct sockaddr *)&ss, &sl);
            if (child < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                    continue;
                return neg_errno();
            }
            int dom = host_sock_domain(fd);
            if (dom == 0)
                dom = ss.ss_family == AF_INET ? AF_INET : AF_UNIX;
            host_sock_note(child, dom, host_sock_typ[fd]);
            if (a1 != 0) {
                struct wc_udp_addr *peer = (struct wc_udp_addr *)a1;
                memset(peer, 0, sizeof *peer);
                if (dom == AF_INET && ss.ss_family == AF_INET) {
                    struct sockaddr_in *sin = (struct sockaddr_in *)&ss;
                    peer->ip = ntohl(sin->sin_addr.s_addr);
                    peer->port = ntohs(sin->sin_port);
                }
            }
            return child;
        }
    }
    case SYS_CONNECT: {
        int fd = (int)a0;
        if (host_sock_domain(fd) == AF_UNIX) {
            struct sockaddr_un sa;
            int er = host_un_addr(&sa, (const char *)a1);
            if (er < 0)
                return er;
            if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
                if (errno == ENOENT || errno == EPROTOTYPE)
                    return -ECONNREFUSED;
                return neg_errno();
            }
            return 0;
        }
        if (host_sock_domain(fd) == AF_INET) {
            struct sockaddr_in sin;
            memset(&sin, 0, sizeof sin);
            sin.sin_family = AF_INET;
            sin.sin_port = htons((uint16_t)a2);
            sin.sin_addr.s_addr = htonl((uint32_t)a1);
            if (connect(fd, (struct sockaddr *)&sin, sizeof sin) < 0)
                return neg_errno();
            return 0;
        }
        return -EOPNOTSUPP;
    }
    case SYS_SEND: {
        int fd = (int)a0;
        const void *buf = (const void *)a1;
        size_t len = (size_t)a2;
        long timeout = (long)(int32_t)a3;
        long long deadline = host_now_ms() + (timeout > 0 ? timeout : 0);
        size_t done = 0;
        while (done < len) {
            ssize_t n = send(fd, (const char *)buf + done, len - done,
                             MSG_DONTWAIT);
            if (n > 0) {
                done += (size_t)n;
                continue;
            }
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (timeout <= 0)
                    return done > 0 ? (long)done : -EAGAIN;
                long rem = deadline - host_now_ms();
                if (rem <= 0)
                    return done > 0 ? (long)done : -EAGAIN;
                int pr = host_poll_fd(fd, POLLOUT, rem);
                if (pr <= 0)
                    return done > 0 ? (long)done : (pr < 0 ? neg_errno() : -EAGAIN);
                continue;
            }
            return done > 0 ? (long)done : neg_errno();
        }
        return (long)done;
    }
    case SYS_RECV: {
        int fd = (int)a0;
        void *buf = (void *)a1;
        size_t cap = (size_t)a2;
        long timeout = (long)(int32_t)a3;
        if (cap == 0)
            return -EINVAL;
        int pr = host_poll_fd(fd, POLLIN, timeout);
        if (pr < 0)
            return neg_errno();
        if (pr == 0)
            return -EAGAIN;
        ssize_t n;
        do {
            n = recv(fd, buf, cap, MSG_DONTWAIT);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            return neg_errno();
        return (long)n;
    }
    case SYS_SENDTO: {
        int fd = (int)a0;
        struct wc_udp_msg *m = (struct wc_udp_msg *)a1;
        if (m == NULL)
            return -EINVAL;
        if (host_sock_domain(fd) == AF_UNIX) {
            struct sockaddr_un sa;
            uint64_t ppath = m->dst_path != 0 ? m->dst_path
                                              : (uint64_t)m->dst_ip;
            int er = host_un_addr(&sa, (const char *)(uintptr_t)ppath);
            if (er < 0)
                return er;
            ssize_t n = sendto(fd, (const void *)(uintptr_t)m->buf,
                               (size_t)m->len, 0, (struct sockaddr *)&sa,
                               sizeof sa);
            if (n < 0)
                return neg_errno();
            return (long)n;
        }
        return -EOPNOTSUPP;
    }
    case SYS_RECVFROM: {
        int fd = (int)a0;
        struct wc_recvfrom_req *req = (struct wc_recvfrom_req *)a1;
        if (req == NULL || req->buf == 0 || req->cap == 0)
            return -EINVAL;
        int pr = host_poll_fd(fd, POLLIN, req->timeout_ms);
        if (pr < 0)
            return neg_errno();
        if (pr == 0)
            return -EAGAIN;
        ssize_t n;
        do {
            n = recvfrom(fd, (void *)(uintptr_t)req->buf, (size_t)req->cap,
                         MSG_DONTWAIT, NULL, NULL);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            return neg_errno();
        if (req->from != 0) {
            struct wc_udp_addr from;
            memset(&from, 0, sizeof from);
            memcpy((void *)(uintptr_t)req->from, &from, sizeof from);
        }
        return (long)n;
    }
    case SYS_SOCK_CLOSE: {
        int fd = (int)a0;
        int r = close(fd) < 0 ? neg_errno() : 0;
        if (fd >= 0 && fd < HOST_SOCK_MAX) {
            if (host_sock_bound[fd][0] != '\0')
                unlink(host_sock_bound[fd]);
            host_sock_dom[fd] = 0;
            host_sock_typ[fd] = 0;
            host_sock_pair[fd] = 0;
            host_sock_bound[fd][0] = '\0';
        }
        return r;
    }
    case SYS_NET_SOCKETS: {
        struct wc_sock_info *out = (struct wc_sock_info *)a0;
        long max = a1;
        if (out == NULL || max < 0)
            return -EINVAL;
        FILE *fp = fopen("/proc/net/tcp", "r");
        if (fp == NULL)
            return 0;
        char line[512];
        if (fgets(line, sizeof line, fp) == NULL) {
            fclose(fp);
            return 0;
        }
        long n = 0;
        while (n < max && fgets(line, sizeof line, fp) != NULL) {
            unsigned lip = 0, lport = 0, rip = 0, rport = 0, st = 0;
            if (sscanf(line, " %*d: %x:%x %x:%x %x", &lip, &lport,
                       &rip, &rport, &st) != 5)
                continue;
            struct wc_sock_info info;
            memset(&info, 0, sizeof info);
            info.local_ip = ntohl(lip);
            info.local_port = (uint16_t)lport;
            info.remote_ip = ntohl(rip);
            info.remote_port = (uint16_t)rport;
            info.family = WC_AF_INET;
            info.type = WC_SOCK_STREAM;
            info.pid = 0;
            if (st == 0x0A)
                info.state = WC_TCP_LISTEN;
            else if (st == 0x01)
                info.state = WC_TCP_ESTABLISHED;
            else if (st == 0x06)
                info.state = WC_TCP_CLOSE_WAIT;
            else if (st == 0x04 || st == 0x05)
                info.state = WC_TCP_FIN_WAIT;
            else
                info.state = WC_TCP_CLOSED;
            out[n++] = info;
        }
        fclose(fp);
        return n;
    }
    case SYS_MKNOD: {
        const char *path = (const char *)a0;
        mode_t mode = (mode_t)a1;
        long dev = a2;
        unsigned maj = (unsigned)((dev >> 16) & 0xFFFF);
        unsigned min = (unsigned)(dev & 0xFFFF);
        if (mknod(path, mode, makedev(maj, min)) < 0)
            return neg_errno();
        return 0;
    }
    case SYS_MOUNT_FLAGS:
        return -ENOSYS;
    case SYS_REMOUNT:
        return -ENOSYS;
    case SYS_DISK_SCAN:
    case SYS_DISK_RELOAD:
        return 0;
    default:
        return -38; /* ENOSYS, as the kernel would answer */
    }
}

long wc_call6(long nr, long a0, long a1, long a2, long a3, long a4, long a5)
{
    (void)a5;
    return wc_call5(nr, a0, a1, a2, a3, a4);
}
