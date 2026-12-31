/* WindClone — raw /dev/sd* sector I/O helpers for userland disk tools. */
#ifndef WINDCLONE_DEVIO_H
#define WINDCLONE_DEVIO_H

#include "utools.h"
#include "vfat_core.h"

struct devio_ctx {
    long fd;
    uint64_t sectors;
};

static inline int devio_read(void *ctx, uint32_t lba, uint32_t count, void *buf)
{
    struct devio_ctx *d = (struct devio_ctx *)ctx;
    if (count == 0)
        return 0;
    long off = (long)((uint64_t)lba * 512ULL);
    if (wc_lseek(d->fd, off, 0) < 0)
        return -1;
    long total = (long)count * 512L, got = 0;
    uint8_t *p = (uint8_t *)buf;
    while (got < total) {
        long r = wc_read(d->fd, p + got, (unsigned long)(total - got));
        if (r <= 0)
            return -1;
        got += r;
    }
    return 0;
}

static inline int devio_write(void *ctx, uint32_t lba, uint32_t count,
                              const void *buf)
{
    struct devio_ctx *d = (struct devio_ctx *)ctx;
    if (count == 0)
        return 0;
    long off = (long)((uint64_t)lba * 512ULL);
    if (wc_lseek(d->fd, off, 0) < 0)
        return -1;
    long total = (long)count * 512L, put = 0;
    const uint8_t *p = (const uint8_t *)buf;
    while (put < total) {
        long r = wc_write(d->fd, p + put, (unsigned long)(total - put));
        if (r <= 0)
            return -1;
        put += r;
    }
    return 0;
}

static inline int devio_open(const char *path, int writable, struct devio_ctx *ctx,
                             struct vfat_io *io)
{
    struct wc_stat st;
    if (wc_stat(path, &st) != 0)
        return -1;
    if ((st.mode & 0170000) != WC_S_IFBLK)
        return -1;
    long flags = writable ? (WC_O_RDWR) : 0;
    long fd = wc_open_flags(path, flags);
    if (fd < 0)
        return -1;
    ctx->fd = fd;
    ctx->sectors = st.size / 512ULL;
    if (io != 0) {
        io->ctx = ctx;
        io->sectors = ctx->sectors;
        io->read = devio_read;
        io->write = devio_write;
    }
    return 0;
}

#endif
