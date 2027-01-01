/* WindClone — per-process descriptor table. See fds.h.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "fds.h"
#include "wcabi.h"
#include "vfs.h"
#include "pipes.h"
#include "proc.h"
#include "socket.h"
#include "string.h"

void fds_init(struct pfd *t)
{
    memset(t, 0, sizeof(struct pfd) * PROC_FD_MAX);
    for (int i = 0; i < 3; i++) {
        t[i].kind = PFD_CONSOLE;
        t[i].arg = i;
    }
}

struct pfd *fds_get(struct pfd *t, int fd)
{
    if (t == NULL || fd < 0 || fd >= PROC_FD_MAX)
        return NULL;
    if (t[fd].kind == PFD_FREE)
        return NULL;
    return &t[fd];
}

int fds_alloc(struct pfd *t, int kind, int arg, int flags)
{
    if (t == NULL)
        return WC_EBADF;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        if (t[i].kind != PFD_FREE)
            continue;
        t[i].kind = kind;
        t[i].arg = arg;
        t[i].flags = flags;
        t[i].fdflags = 0;
        if (kind == PFD_PIPE_R)
            pipe_ref_read(arg);
        else if (kind == PFD_PIPE_W)
            pipe_ref_write(arg);
        else if (kind == PFD_SOCK)
            wc_socket_ref(arg);
        return i;
    }
    return WC_EMFILE;
}

static void add_ref(const struct pfd *e)
{
    if (e->kind == PFD_VFS)
        (void)vfs_ref(e->arg);
    else if (e->kind == PFD_PIPE_R)
        pipe_ref_read(e->arg);
    else if (e->kind == PFD_PIPE_W)
        pipe_ref_write(e->arg);
    else if (e->kind == PFD_SOCK)
        wc_socket_ref(e->arg);
}

int fds_dup_from(struct pfd *t, int oldfd, int minfd)
{
    if (t == NULL)
        return WC_EBADF;
    if (fds_get(t, oldfd) == NULL)
        return WC_EBADF;
    if (minfd < 0 || minfd >= PROC_FD_MAX)
        return WC_EINVAL;
    for (int i = minfd; i < PROC_FD_MAX; i++) {
        if (t[i].kind == PFD_FREE)
            return fds_dup(t, oldfd, i);
    }
    return WC_EMFILE;
}

int fds_dup(struct pfd *t, int oldfd, int newfd)
{
    if (t == NULL)
        return WC_EBADF;
    struct pfd *old = fds_get(t, oldfd);
    if (old == NULL)
        return WC_EBADF;
    if (newfd >= PROC_FD_MAX)
        return WC_EBADF;
    if (newfd == oldfd)
        return newfd;

    int target = newfd;
    if (target < 0) {
        target = -1;
        for (int i = 0; i < PROC_FD_MAX; i++) {
            if (t[i].kind == PFD_FREE) {
                target = i;
                break;
            }
        }
        if (target < 0)
            return WC_EMFILE;
    } else if (t[target].kind != PFD_FREE) {
        /* dup2 replaces the target silently. */
        (void)fds_close(t, target);
        old = fds_get(t, oldfd);       /* old could only be invalid if alias */
        if (old == NULL)
            return WC_EBADF;
    }

    t[target] = *old;
    add_ref(&t[target]);
    return target;
}

int fds_close(struct pfd *t, int fd)
{
    if (t == NULL || fd < 0 || fd >= PROC_FD_MAX || t[fd].kind == PFD_FREE)
        return WC_EBADF;

    int kind = t[fd].kind;
    int arg = t[fd].arg;
    t[fd].kind = PFD_FREE;
    t[fd].arg = 0;
    t[fd].flags = 0;
    t[fd].fdflags = 0;

    if (kind == PFD_VFS) {
        (void)vfs_close(arg);
    } else if (kind == PFD_PIPE_R) {
        pipe_unref_read(arg);
        proc_pipe_wake(arg, 1);        /* a writer may now see EPIPE */
        if (pipe_named(arg))
            pipe_reset_named(arg);     /* next reader waits for a new writer */
        else if (pipe_readers(arg) == 0 && pipe_writers(arg) == 0)
            pipe_destroy(arg);         /* last reference: release the slot */
    } else if (kind == PFD_PIPE_W) {
        pipe_unref_write(arg);
        if (pipe_writers(arg) == 0)
            proc_pipe_wake(arg, 0);    /* readers may now see EOF */
        if (!pipe_named(arg) && pipe_readers(arg) == 0 && pipe_writers(arg) == 0)
            pipe_destroy(arg);         /* last reference: release the slot */
    } else if (kind == PFD_SOCK) {
        wc_socket_unref(arg);
    }
    return 0;
}

int fds_clone(struct pfd *dst, const struct pfd *src)
{
    if (dst == NULL || src == NULL)
        return WC_EINVAL;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        dst[i] = src[i];
        if (dst[i].kind != PFD_FREE)
            add_ref(&dst[i]);
    }
    return 0;
}

int fds_release_all(struct pfd *t)
{
    int n = 0;
    if (t == NULL)
        return 0;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        if (t[i].kind == PFD_FREE)
            continue;
        (void)fds_close(t, i);
        n++;
    }
    return n;
}
