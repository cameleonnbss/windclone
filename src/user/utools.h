/* WindClone — helpers shared by the base Unix tools in /bin.
 *
 * Freestanding C, no libc: paths are fixed buffers, errors go to stderr with
 * the tool's own name, and every loop has a hard bound.  The tools are normal
 * ring-3 programs using only the wcabi syscalls.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_UTOOLS_H
#define WINDCLONE_UTOOLS_H

#include "wcstr.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#define UT_PATH_MAX 256
#define UT_LINE_MAX 512

static inline void ut_err(const char *s)
{
    wc_write(STDERR_FILENO, s, wc_strlen(s));
}

static inline void ut_err2(const char *a, const char *b)
{
    ut_err(a);
    ut_err(b);
    ut_err("\n");
}

static inline void ut_err3(const char *a, const char *b, const char *c)
{
    ut_err(a);
    ut_err(b);
    ut_err(c);
    ut_err("\n");
}

/* One-line reason for a negative WC_* code, used after "cannot copy/move". */
static inline const char *ut_err_text(long e)
{
    if (e == WC_ENOSPC)
        return "No space left on device (tmpfs full)";
    if (e == WC_EPERM || e == WC_EACCES)
        return "Permission denied";
    if (e == WC_ENOENT)
        return "No such file or directory";
    if (e == WC_EEXIST)
        return "File exists";
    if (e == WC_EISDIR)
        return "Is a directory";
    return "I/O error";
}

static inline const char *ut_base(const char *path)
{
    const char *base = path;
    for (int i = 0; path[i] != '\0'; i++)
        if (path[i] == '/')
            base = &path[i + 1];
    return base;
}

static inline int ut_join(char *out, int cap, const char *dir, const char *name)
{
    int n = 0;
    if (dir == NULL || dir[0] == '\0') {
        for (int i = 0; name[i] != '\0' && n < cap - 1; i++)
            out[n++] = name[i];
        out[n] = '\0';
        return n;
    }
    for (int i = 0; dir[i] != '\0' && n < cap - 1; i++)
        out[n++] = dir[i];
    int last = n > 0 ? out[n - 1] : '\0';
    if (last != '/' && n < cap - 1)
        out[n++] = '/';
    for (int i = 0; name[i] != '\0' && n < cap - 1; i++)
        out[n++] = name[i];
    out[n] = '\0';
    return n;
}

static inline int ut_is_dir(const char *path)
{
    struct wc_stat st;
    if (wc_stat(path, &st) < 0)
        return 0;
    return st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) != 0;
}

static inline int ut_exists(const char *path)
{
    struct wc_stat st;
    return wc_stat(path, &st) == 0;
}

static inline int ut_is_symlink(const char *path)
{
    struct wc_stat st;
    if (wc_lstat(path, &st) != 0)
        return 0;
    return st.type == WC_ENTRY_LINK || (st.mode & WC_S_IFLNK) == WC_S_IFLNK;
}

static inline long ut_read_fd(long fd, char *buf, int cap)
{
    int n = 0;
    while (n < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    return n;
}

/* Read a whole file into buf (at most cap bytes).  Returns byte count, or a
 * negative -WC_* when the file cannot be opened. */
static inline long ut_read_file(const char *path, char *buf, int cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return fd;
    long n = ut_read_fd(fd, buf, cap);
    wc_close(fd);
    return n;
}

static inline int ut_write_all(long fd, const char *buf, int len)
{
    int off = 0;
    while (off < len) {
        long r = wc_write(fd, buf + off, (unsigned long)(len - off));
        if (r <= 0)
            return -1;
        off += (int)r;
    }
    return 0;
}

/* Copy one regular file.  Returns 0 on success, or the negative WC_* error of
 * the first failed open/read/write (WC_ENOSPC when the target store is full). */
static inline int ut_copy_file(const char *src, const char *dst, int append)
{
    static char cbuf[2048];
    long in = wc_open(src);
    if (in < 0)
        return (int)in;
    long flags = WC_O_WRONLY | WC_O_CREAT | (append ? WC_O_APPEND : WC_O_TRUNC);
    long out = wc_open_flags(dst, flags);
    if (out < 0) {
        wc_close(in);
        return (int)out;
    }
    long ok = 0;
    for (;;) {
        long r = wc_read(in, cbuf, sizeof cbuf);
        if (r == 0)
            break;
        if (r < 0) {
            ok = r;
            break;
        }
        long done = 0;
        while (done < r) {
            long w = wc_write(out, cbuf + done, (unsigned long)(r - done));
            if (w <= 0) {
                ok = w < 0 ? w : WC_ENOSPC;
                break;
            }
            done += w;
        }
        if (ok != 0)
            break;
    }
    struct wc_stat st;
    if (ok == 0 && wc_stat(src, &st) == 0 && (st.mode & 0777u) != 0)
        (void)wc_chmod(dst, (long)(st.mode & 0777u));
    wc_close(out);
    wc_close(in);
    return (int)ok;
}

/* Remove a file, or a directory and everything under it. */
static inline int ut_remove_tree(const char *path)
{
    if (ut_is_symlink(path))
        return (int)wc_unlink(path);
    if (!ut_is_dir(path))
        return (int)wc_unlink(path);
    /* Always remove the first live child: deleting while walking indices
     * would skip entries and leave the directory non-empty. No entry ceiling. */
    for (;;) {
        struct wc_dirent de;
        int found = 0;
        for (unsigned long i = 0; ; i++) {
            if (wc_readdir(path, i, &de) != 0)
                break;
            unsigned long l = wc_strnlen(de.name, sizeof de.name);
            if (l == 0 || (l == 1 && de.name[0] == '.') ||
                (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
                continue;
            found = 1;
            break;
        }
        if (!found)
            break;
        char child[UT_PATH_MAX];
        ut_join(child, sizeof child, path, de.name);
        if (ut_remove_tree(child) != 0)
            return -1;
    }
    return (int)wc_rmdir(path);
}

/* Create a directory and any missing parents (mkdir -p). */
static inline int ut_mkdir_p(const char *path)
{
    char tmp[UT_PATH_MAX];
    int n = 0;
    for (int i = 0; path[i] != '\0' && n < (int)sizeof tmp - 1; i++)
        tmp[n++] = path[i];
    tmp[n] = '\0';
    while (n > 1 && tmp[n - 1] == '/')
        tmp[--n] = '\0';
    if (n == 0)
        return -1;
    for (int i = 1; i < n; i++) {
        if (tmp[i] != '/')
            continue;
        tmp[i] = '\0';
        if (wc_mkdir(tmp, 0777) != 0 && !ut_is_dir(tmp)) {
            tmp[i] = '/';
            return -1;
        }
        tmp[i] = '/';
    }
    if (wc_mkdir(tmp, 0777) != 0 && !ut_is_dir(tmp))
        return -1;
    return 0;
}

/* Line reader for a file descriptor (0 for a pipe/stdin). */
struct ut_reader {
    long fd;
    char buf[512];
    int len;
    int pos;
};

static inline void ut_reader_init(struct ut_reader *r, long fd)
{
    r->fd = fd;
    r->len = 0;
    r->pos = 0;
}

/* Read one line, stripping the trailing newline.  Returns 1 for a line,
 * 0 at end of file.  Longer lines are truncated to cap-1 bytes. */
static inline int ut_getline(struct ut_reader *r, char *out, int cap)
{
    int n = 0;
    int got = 0;
    for (;;) {
        if (r->pos >= r->len) {
            long k = wc_read(r->fd, r->buf, sizeof r->buf);
            if (k <= 0)
                break;
            r->len = (int)k;
            r->pos = 0;
        }
        got = 1;
        char c = r->buf[r->pos++];
        if (c == '\n')
            break;
        if (c == '\r')
            continue;
        if (n < cap - 1)
            out[n++] = c;
    }
    out[n] = '\0';
    return got;
}

static inline int ut_parse_uint(const char *s, int *out)
{
    int v = 0, any = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '+')
        s++;
    while (*s >= '0' && *s <= '9') {
        any = 1;
        if (v < 100000000)
            v = v * 10 + (*s - '0');
        s++;
    }
    if (!any)
        return -1;
    if (*s != '\0')
        return -1;
    *out = v;
    return 0;
}

static inline void ut_put_num(long fd, unsigned long v)
{
    wc_put_dec(fd, v);
}

#endif
