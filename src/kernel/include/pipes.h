/* WindClone — anonymous pipes for the Unix compatibility layer.
 *
 * A pipe is a fixed 4 KiB ring buffer in kernel .bss plus reader/writer
 * counts. It is deliberately small and allocation-free: the shell creates a
 * pipe with pipe(), forks children and dup2()s the ends, and a program that
 * never reads cannot grow the kernel heap.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PIPES_H
#define WINDCLONE_PIPES_H

#include <stdint.h>

#define PIPE_MAX       16
#define PIPE_BUF_SIZE  4096

void pipes_init(void);

/* Allocate an empty pipe object (readers = writers = 0). Returns its index
 * (0..PIPE_MAX-1) or -WC_ENOSPC. */
int  pipe_alloc(void);
void pipe_destroy(int id);

/* Reference counting on each end. fork() and dup() add references, close()
 * removes them. When the last writer closes, readers see EOF; when the last
 * reader closes, writers get -WC_EPIPE. */
void pipe_ref_read(int id);
void pipe_ref_write(int id);
void pipe_unref_read(int id);
void pipe_unref_write(int id);

int  pipe_readers(int id);
int  pipe_writers(int id);
int  pipe_valid(int id);
int  pipe_count(int id);           /* bytes currently buffered, 0 if invalid */
int  pipe_named(int id);           /* 1 for a FIFO-backed pipe object            */
void pipe_mark_named(int id);      /* turn a freshly allocated pipe into a FIFO  */
void pipe_reset_named(int id);     /* last reader closed: FIFO waits for a new writer */

/* Non-blocking transfer:
 *   read  -> >0 bytes, 0 = EOF (empty and no writers), -WC_EAGAIN = would block
 *   write -> >0 bytes (may be short), -WC_EAGAIN = full, -WC_EPIPE = no reader
 */
int64_t pipe_try_read(int id, void *dst, uint64_t len);
int64_t pipe_try_write(int id, const void *src, uint64_t len);
int pipe_read_ready(int id);
int pipe_write_ready(int id);

/* Drop every live pipe (boot only). */
void pipes_reset(void);

#endif
