/* WindClone — shared userland I/O for /bin/apt and /bin/winget.
 *
 * Reads files from the VFS, downloads an HTTP/HTTPS URL through the kernel's
 * fetch syscall into /net/fetched, verifies package bytes, and gives the core
 * installer a file target on the VFS.  Freestanding (wc_* syscalls only).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WCPKG_USER_H
#define WINDCLONE_WCPKG_USER_H

#include "wcuser.h"
#include "wcstr.h"
#include "wcpkg_core.h"

#define WCPKG_FETCH_TIMEOUT_TICKS 12000UL   /* 120 s at 100 Hz */

static inline void wku_str(char *out, size_t cap, const char *s)
{
    size_t i = 0;
    for (; s[i] && i + 1 < cap; i++) out[i] = s[i];
    out[i] = '\0';
}

static inline void wku_cat(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    while (out[n] && n + 1 < cap) n++;
    for (size_t i = 0; s[i] && n + 1 < cap; i++) out[n++] = s[i];
    out[n] = '\0';
}

/* Read a whole local file into buf (at most cap-1 bytes). Returns 0 on success
 * and sets *outlen; -1 with why on error. */
static inline int wcpkg_read_file(const char *path, char *buf, size_t cap,
                                  size_t *outlen, char *why, size_t whycap)
{
    long fd = wc_open(path);
    if (fd < 0) {
        wcpkg_set_why(why, whycap, "cannot open ");
        wku_cat(why, whycap, path);
        return -1;
    }
    size_t n = 0;
    while (n + 1 < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - 1 - n));
        if (r < 0) {
            wc_close(fd);
            wcpkg_set_why(why, whycap, "read failed on ");
            wku_cat(why, whycap, path);
            return -1;
        }
        if (r == 0) break;
        n += (size_t)r;
    }
    wc_close(fd);
    buf[n] = '\0';
    *outlen = n;
    return 0;
}

/* Write a whole file, creating or truncating it. Returns 0 or -1. */
static inline int wcpkg_write_file(const char *path, const char *buf, size_t len,
                                   unsigned mode)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        long w = wc_write(fd, buf + off, (unsigned long)(len - off));
        if (w <= 0) { wc_close(fd); return -1; }
        off += (size_t)w;
    }
    wc_close(fd);
    wc_chmod(path, (long)(mode & 0777u));
    return 0;
}

/* Fetch a URL into buf: http/https through SYS_FETCH and /net/fetched, or a
 * local path through the VFS. Returns 0 and sets *outlen; -1 with why. */
static inline int wcpkg_fetch_buf(const char *url, char *buf, size_t cap,
                                  size_t *outlen, char *why, size_t whycap)
{
    if (!wcpkg_is_remote(url)) {
        const char *p = url;
        if (wcpkg_starts(p, "file://")) p += 7;
        return wcpkg_read_file(p, buf, cap, outlen, why, whycap);
    }
    if (wc_net_busy()) {
        wcpkg_set_why(why, whycap, "network busy");
        return -1;
    }
    long r = wc_fetch(url, wcpkg_is_https(url) ? 1 : 0);
    if (r < 0) {
        wcpkg_set_why(why, whycap, "fetch refused: ");
        wku_cat(why, whycap, url);
        return -1;
    }
    unsigned long start = wc_ticks();
    while (wc_net_busy()) {
        if (wc_ticks() - start > WCPKG_FETCH_TIMEOUT_TICKS) {
            wc_net_cancel();
            wcpkg_set_why(why, whycap, "download timeout: ");
            wku_cat(why, whycap, url);
            return -1;
        }
        wc_sched_yield();
    }
    struct wc_net_status st;
    if (wc_net_status(&st) != 0 || !st.done || !st.ok ||
        (st.http_code != 200 && st.http_code != 206)) {
        wcpkg_set_why(why, whycap, "download failed: ");
        wku_cat(why, whycap, url);
        if (st.http_code > 0) {
            wku_cat(why, whycap, " (http ");
            char num[16];
            int d = 0, v = st.http_code;
            if (v == 0) num[d++] = '0';
            while (v > 0) { char t[12]; int k = 0; while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; } while (k > 0) num[d++] = t[--k]; }
            num[d] = '\0';
            wku_cat(why, whycap, num);
            wku_cat(why, whycap, ")");
        } else if (st.detail[0]) {
            wku_cat(why, whycap, " (");
            wku_cat(why, whycap, st.detail);
            wku_cat(why, whycap, ")");
        }
        return -1;
    }
    size_t n = 0;
    if (wcpkg_read_file("/net/fetched", buf, cap, &n, why, whycap) != 0)
        return -1;
    *outlen = n;
    return 0;
}

/* --- VFS target for the core installer -------------------------------- */
static inline int wcpkg_full_path(const char *rel, char *out, size_t cap)
{
    if (cap < 2) return -1;
    out[0] = '/';
    return wcpkg_copy(out + 1, cap - 1, rel, wcpkg_strlen(rel));
}

static inline int wcpkg_vfs_write(void *ctx, const char *path,
                                  const uint8_t *data, size_t len, unsigned mode)
{
    (void)ctx;
    char full[WCPKG_PATH_MAX + 4];
    if (wcpkg_full_path(path, full, sizeof full) != 0) return -1;
    /* Create missing parent directories for nested payload paths. */
    for (size_t i = 1; full[i] != '\0'; i++) {
        if (full[i] == '/') {
            struct wc_stat pst;
            full[i] = '\0';
            if (wc_stat(full, &pst) != 0)
                (void)wc_mkdir(full, 0755);
            full[i] = '/';
        }
    }
    long fd = wc_open_flags(full, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        long w = wc_write(fd, data + off, (unsigned long)(len - off));
        if (w <= 0) { wc_close(fd); wc_unlink(full); return -1; }
        off += (size_t)w;
    }
    wc_close(fd);
    wc_chmod(full, (long)(mode & 0777u));
    return 0;
}

static inline int wcpkg_vfs_remove(void *ctx, const char *path)
{
    (void)ctx;
    char full[WCPKG_PATH_MAX + 4];
    if (wcpkg_full_path(path, full, sizeof full) != 0) return -1;
    struct wc_stat st;
    if (wc_stat(full, &st) != 0) return 0;   /* already gone */
    return wc_unlink(full) == 0 ? 0 : -1;
}

static inline int wcpkg_vfs_target(struct wcpkg_target *t)
{
    t->ctx = 0;
    t->write_file = wcpkg_vfs_write;
    t->remove_file = wcpkg_vfs_remove;
    return 0;
}

#endif /* WINDCLONE_WCPKG_USER_H */
