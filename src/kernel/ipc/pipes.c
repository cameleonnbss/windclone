/* WindClone — pipe implementation. See pipes.h.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "pipes.h"
#include "wcabi.h"
#include "string.h"

struct wc_pipe {
    int      used;
    int      readers;
    int      writers;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    int      named;        /* FIFO: survives close(), destroyed by unlink */
    int      had_writer;   /* FIFO: a writer has opened at least once     */
    uint8_t  buf[PIPE_BUF_SIZE];
};

static struct wc_pipe pool[PIPE_MAX];

void pipes_init(void)
{
    memset(pool, 0, sizeof pool);
}

void pipes_reset(void)
{
    pipes_init();
}

int pipe_valid(int id)
{
    return id >= 0 && id < PIPE_MAX && pool[id].used;
}

int pipe_alloc(void)
{
    for (int i = 0; i < PIPE_MAX; i++) {
        if (pool[i].used)
            continue;
        memset(&pool[i], 0, sizeof pool[i]);
        pool[i].used = 1;
        return i;
    }
    return WC_ENOSPC;
}

void pipe_destroy(int id)
{
    if (pipe_valid(id))
        memset(&pool[id], 0, sizeof pool[id]);
}

void pipe_ref_read(int id)
{
    if (pipe_valid(id))
        pool[id].readers++;
}

void pipe_ref_write(int id)
{
    if (pipe_valid(id)) {
        pool[id].writers++;
        pool[id].had_writer = 1;
    }
}

void pipe_unref_read(int id)
{
    if (pipe_valid(id) && pool[id].readers > 0)
        pool[id].readers--;
}

void pipe_unref_write(int id)
{
    if (pipe_valid(id) && pool[id].writers > 0)
        pool[id].writers--;
}

int pipe_readers(int id)
{
    return pipe_valid(id) ? pool[id].readers : 0;
}

int pipe_writers(int id)
{
    return pipe_valid(id) ? pool[id].writers : 0;
}

int pipe_count(int id)
{
    return pipe_valid(id) ? (int)pool[id].count : 0;
}

int pipe_named(int id)
{
    return pipe_valid(id) ? pool[id].named : 0;
}

void pipe_mark_named(int id)
{
    if (pipe_valid(id))
        pool[id].named = 1;
}

void pipe_reset_named(int id)
{
    if (!pipe_valid(id) || !pool[id].named)
        return;
    if (pool[id].readers == 0 && pool[id].writers == 0) {
        pool[id].had_writer = 0;
        pool[id].head = 0;
        pool[id].tail = 0;
        pool[id].count = 0;
    }
}


/* Ready checks used by the blocking path to close the lost-wakeup window:
 * arm the sleep, then test whether the pipe already has data/EOF (read) or
 * room/no reader (write) before switching out. */
int pipe_read_ready(int id)
{
    if (!pipe_valid(id))
        return 1;
    struct wc_pipe *p = &pool[id];
    if (p->count > 0)
        return 1;
    if (p->writers == 0 && (!p->named || p->had_writer))
        return 1;
    return 0;
}

int pipe_write_ready(int id)
{
    if (!pipe_valid(id))
        return 1;
    struct wc_pipe *p = &pool[id];
    if (p->readers == 0 && !p->named)
        return 1;
    return p->count < PIPE_BUF_SIZE;
}

int64_t pipe_try_read(int id, void *dst, uint64_t len)
{
    if (!pipe_valid(id))
        return WC_EBADF;
    struct wc_pipe *p = &pool[id];
    if (len == 0)
        return 0;
    if (p->count == 0) {
        if (p->writers == 0 && (!p->named || p->had_writer))
            return 0;              /* EOF: last writer closed (or plain pipe) */
        return WC_EAGAIN;
    }

    uint64_t n = len < p->count ? len : p->count;
    uint8_t *out = (uint8_t *)dst;
    for (uint64_t i = 0; i < n; i++) {
        out[i] = p->buf[p->tail];
        p->tail = (p->tail + 1) % PIPE_BUF_SIZE;
    }
    p->count -= (uint32_t)n;
    return (int64_t)n;
}

int64_t pipe_try_write(int id, const void *src, uint64_t len)
{
    if (!pipe_valid(id))
        return WC_EBADF;
    struct wc_pipe *p = &pool[id];
    if (p->readers == 0 && !p->named)
        return WC_EPIPE;           /* a FIFO writer may run before its reader */
    if (len == 0)
        return 0;
    if (p->count >= PIPE_BUF_SIZE)
        return WC_EAGAIN;

    uint64_t room = PIPE_BUF_SIZE - p->count;
    uint64_t n = len < room ? len : room;
    const uint8_t *in = (const uint8_t *)src;
    for (uint64_t i = 0; i < n; i++) {
        p->buf[p->head] = in[i];
        p->head = (p->head + 1) % PIPE_BUF_SIZE;
    }
    p->count += (uint32_t)n;
    return (int64_t)n;
}
