/* WindClone — per-process descriptor table for the Unix syscall layer.
 *
 * Before this, every open file lived in one global VFS table and fds 0/1/2
 * were hard-wired console streams. That is enough for one program at a time
 * and too small for fork/exec/pipe/dup: two processes need independent fd 0/1
 * and inherited copies of the same open file. This table is private to each
 * struct proc and maps small integers onto one of four objects: console,
 * VFS file description, pipe read end or pipe write end.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_FDS_H
#define WINDCLONE_FDS_H

#include <stdint.h>

#define PROC_FD_MAX 16

#define PFD_FREE    0
#define PFD_CONSOLE 1
#define PFD_VFS     2
#define PFD_PIPE_R  3
#define PFD_PIPE_W  4
#define PFD_SOCK    5

struct pfd {
    int kind;      /* PFD_*                                                  */
    int arg;       /* console stream (0/1/2), VFS fd, or pipe index          */
    int flags;     /* open flags for VFS entries                             */
    int fdflags;   /* WC_FD_CLOEXEC and friends                              */
};

struct proc;
struct syscall_frame;

void fds_init(struct pfd *t);
struct pfd *fds_get(struct pfd *t, int fd);

/* Install a new object in the lowest free descriptor. For PFD_VFS the caller
 * passes an already-owned vfs descriptor; for pipes the reference is added
 * here. Returns the new fd or -WC_EMFILE / -WC_EBADF. */
int fds_alloc(struct pfd *t, int kind, int arg, int flags);
int fds_dup_from(struct pfd *t, int oldfd, int minfd);

/* dup(oldfd) when newfd < 0, dup2(oldfd, newfd) otherwise. Returns new fd. */
int fds_dup(struct pfd *t, int oldfd, int newfd);

/* Close one descriptor. Pipe ends wake blocked peers when the last end of
 * one direction closes. Returns 0 or -WC_EBADF. */
int fds_close(struct pfd *t, int fd);

/* Copy a parent's descriptors into a child, adding references. */
int fds_clone(struct pfd *dst, const struct pfd *src);

/* Close every descriptor a dying process owns. Returns the count closed. */
int fds_release_all(struct pfd *t);

/* Complete a blocked pipe read/write under the process's own page tables.
 * Implemented in syscall.c, called from proc.c's wakeup_deliver(). */
void unix_pipe_resume(struct proc *q, struct syscall_frame *f);

#endif
