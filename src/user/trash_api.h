/* WindClone — shared trash interface and /Corbeille on-disk layout.
 *
 * The desktop and Explorer already read the same bin:
 *   /Corbeille/<unique-name>          the moved file or directory
 *   /Corbeille/<unique-name>.orig     exact original path (GUI sidecar)
 *   /Corbeille/.wc-trash-meta/<unique-name>.meta
 *                                      path, original mtime, size and type
 *
 * The sidecar keeps the GUI format unchanged (a single path, no newline).
 * The metadata directory is nested and hidden, so the desktop count and the
 * Explorer scan skip it exactly like they skip other nested entries.  Every
 * user of the bin shares these operations: list, restore, empty, purge and
 * move (trash).  The GUI does not need to know the metadata layout: it can
 * keep reading the direct items and .orig sidecars, and this header is the
 * simple reusable contract for the CLI and future GUI callers.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TRASH_API_H
#define WINDCLONE_TRASH_API_H

#include "utools.h"

#define WC_TRASH_DIR_DEFAULT "/Corbeille"
#define WC_TRASH_META_DIR    ".wc-trash-meta"
#define TRASH_MAX_ITEMS      128

/* Return codes specific to the item-index commands. */
#define TRASH_ERR_NOITEM (-5000)
#define TRASH_ERR_NOPATH (-5001)

struct trash_item {
    char name[UT_PATH_MAX];       /* direct name in /Corbeille            */
    char trash[UT_PATH_MAX];      /* full path of the trashed item        */
    char orig[UT_PATH_MAX];       /* original absolute path               */
    char meta[UT_PATH_MAX];       /* path of the metadata file            */
    uint64_t size;                /* size recorded when trashed           */
    uint64_t mtime;               /* original modification time (seconds) */
    int is_dir;
};

static inline int trash_copy(char *out, int cap, const char *s)
{
    int n = 0;
    if (cap <= 0)
        return 0;
    for (; s[n] != '\0' && n < cap - 1; n++)
        out[n] = s[n];
    out[n] = '\0';
    return n;
}

static inline int trash_ends_with(const char *s, const char *suf)
{
    unsigned long ls = wc_strlen(s), lf = wc_strlen(suf);
    if (lf > ls)
        return 0;
    return wc_streq(s + ls - lf, suf);
}

static inline int trash_starts_with(const char *s, const char *pre)
{
    unsigned long lp = wc_strlen(pre);
    for (unsigned long i = 0; i < lp; i++)
        if (s[i] != pre[i])
            return 0;
    return 1;
}

static inline int trash_append(char *buf, int cap, int *n, const char *s)
{
    while (*s != '\0') {
        if (*n >= cap - 1)
            return -1;
        buf[(*n)++] = *s++;
    }
    buf[*n] = '\0';
    return 0;
}

static inline int trash_append_u64(char *buf, int cap, int *n, uint64_t v)
{
    char digits[24];
    int d = 0;
    do {
        digits[d++] = (char)('0' + (int)(v % 10));
        v /= 10;
    } while (v != 0);
    while (d > 0) {
        if (*n >= cap - 1)
            return -1;
        buf[(*n)++] = digits[--d];
    }
    buf[*n] = '\0';
    return 0;
}

static inline int trash_path_exists(const char *path)
{
    struct wc_stat st;
    return wc_lstat(path, &st) == 0;
}

/* The root can be overridden for host tests; the guest uses /Corbeille. */
static inline void trash_root(char *out, int cap)
{
    char env[UT_PATH_MAX];
    if (wc_getenv("WC_TRASH_DIR", env, (unsigned long)sizeof env) == 0 &&
        env[0] != '\0') {
        trash_copy(out, cap, env);
        return;
    }
    trash_copy(out, cap, WC_TRASH_DIR_DEFAULT);
}

static inline void trash_join(char *out, int cap, const char *dir,
                              const char *name)
{
    ut_join(out, cap, dir, name);
}

static inline void trash_meta_path(const char *root, const char *name,
                                   char *out, int cap)
{
    char dir[UT_PATH_MAX];
    char file[UT_PATH_MAX];
    trash_join(dir, (int)sizeof dir, root, WC_TRASH_META_DIR);
    trash_copy(file, (int)sizeof file, name);
    int fl = (int)wc_strlen(file);
    if (fl + 5 < (int)sizeof file) {
        file[fl++] = '.';
        file[fl++] = 'm';
        file[fl++] = 'e';
        file[fl++] = 't';
        file[fl++] = 'a';
        file[fl] = '\0';
    }
    trash_join(out, cap, dir, file);
}

static inline void trash_orig_path(const char *trashpath, char *out, int cap)
{
    trash_copy(out, cap, trashpath);
    int n = (int)wc_strlen(out);
    if (n + 5 < cap) {
        out[n++] = '.';
        out[n++] = 'o';
        out[n++] = 'r';
        out[n++] = 'i';
        out[n++] = 'g';
        out[n] = '\0';
    }
}

static inline void trash_parent(const char *path, char *out, int cap)
{
    int cut = -1;
    for (int i = 0; path[i] != '\0'; i++)
        if (path[i] == '/')
            cut = i;
    if (cut <= 0) {
        trash_copy(out, cap, "/");
        return;
    }
    int n = 0;
    for (int i = 0; i < cut && n < cap - 1; i++)
        out[n++] = path[i];
    out[n] = '\0';
}

static inline int trash_abs_path(const char *arg, char *out, int cap)
{
    if (arg == NULL || arg[0] == '\0')
        return -WC_EINVAL;
    int drive = ((arg[0] >= 'A' && arg[0] <= 'Z') ||
                 (arg[0] >= 'a' && arg[0] <= 'z')) && arg[1] == ':' &&
                (arg[2] == '/' || arg[2] == '\\' || arg[2] == '\0');
    if (arg[0] == '/' || drive) {
        trash_copy(out, cap, arg);
    } else {
        char cwd[UT_PATH_MAX];
        if (wc_getcwd(cwd, (unsigned long)sizeof cwd) != 0)
            return -WC_ENOENT;
        int n = (int)wc_strlen(cwd);
        if (n + 1 >= cap)
            return -WC_EINVAL;
        int o = 0;
        for (int i = 0; i < n && o < cap - 1; i++)
            out[o++] = cwd[i];
        if (o == 0 || out[o - 1] != '/') {
            if (o < cap - 1)
                out[o++] = '/';
        }
        for (int i = 0; arg[i] != '\0' && o < cap - 1; i++)
            out[o++] = arg[i];
        out[o] = '\0';
    }
    int n = (int)wc_strlen(out);
    while (n > 1 && out[n - 1] == '/')
        out[--n] = '\0';
    return 0;
}

/* Build "stem (n)ext" beside a base name.  The suffix goes before the last
 * dot, the same spelling the Explorer uses for a collision. */
static inline void trash_suffixed(char *out, int cap, const char *base, int n)
{
    const char *dot = NULL;
    for (const char *p = base; *p != '\0'; p++)
        if (*p == '.')
            dot = p;
    if (dot == base)
        dot = NULL;
    int sl = dot != NULL ? (int)(dot - base) : (int)wc_strlen(base);
    int o = 0;
    for (int i = 0; i < sl && o < cap - 2; i++)
        out[o++] = base[i];
    out[o] = '\0';
    int k = o;
    if (trash_append(out, cap, &k, " (") != 0)
        return;
    if (trash_append_u64(out, cap, &k, (uint64_t)n) != 0)
        return;
    if (trash_append(out, cap, &k, ")") != 0)
        return;
    if (dot != NULL && trash_append(out, cap, &k, dot) != 0)
        return;
}

/* First free name in dir (and, when check_sidecar is set, no stale .orig). */
static inline void trash_free_name(const char *dir, const char *base,
                                   char *out, int cap, int check_sidecar)
{
    char cand[UT_PATH_MAX];
    char side[UT_PATH_MAX];
    trash_join(cand, (int)sizeof cand, dir, base);
    if (!trash_path_exists(cand)) {
        if (!check_sidecar) {
            trash_copy(out, cap, cand);
            return;
        }
        trash_orig_path(cand, side, (int)sizeof side);
        if (!trash_path_exists(side)) {
            trash_copy(out, cap, cand);
            return;
        }
    }
    for (int n = 2; n < 1000; n++) {
        char nm[UT_PATH_MAX];
        trash_suffixed(nm, (int)sizeof nm, base, n);
        trash_join(cand, (int)sizeof cand, dir, nm);
        if (trash_path_exists(cand))
            continue;
        if (check_sidecar) {
            trash_orig_path(cand, side, (int)sizeof side);
            if (trash_path_exists(side))
                continue;
        }
        trash_copy(out, cap, cand);
        return;
    }
    trash_join(out, cap, dir, base);
}

static inline int trash_write_file(const char *path, const char *data, int len)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return (int)fd;
    int wr = ut_write_all(fd, data, len);
    wc_close(fd);
    return wr == 0 ? 0 : -WC_ENOSPC;
}

static inline int trash_parse_u64(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    int any = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (uint64_t)(*s - '0');
        any = 1;
        s++;
    }
    if (!any)
        return -1;
    *out = v;
    return 0;
}

/* Read the metadata sidecar.  Returns 1 when a path was found. */
static inline int trash_read_meta(const char *meta, char *orig, int origcap,
                                  uint64_t *mtime, uint64_t *size, int *is_dir)
{
    char buf[768];
    long n = ut_read_file(meta, buf, (int)sizeof buf - 1);
    if (n < 0)
        return 0;
    buf[n] = '\0';
    int found_path = 0;
    int i = 0;
    while (buf[i] != '\0') {
        int start = i;
        while (buf[i] != '\0' && buf[i] != '\n')
            i++;
        int end = i;
        if (buf[i] == '\n')
            i++;
        if (end > start && buf[end - 1] == '\r')
            end--;
        if (end - start >= 5 && buf[start] == 'p' &&
            buf[start + 1] == 'a' && buf[start + 2] == 't' &&
            buf[start + 3] == 'h' && buf[start + 4] == '=') {
            int k = 0;
            for (int j = start + 5; j < end && k < origcap - 1; j++)
                orig[k++] = buf[j];
            orig[k] = '\0';
            found_path = 1;
        } else if (end - start >= 6 && buf[start] == 'm' &&
                   buf[start + 1] == 't' && buf[start + 2] == 'i' &&
                   buf[start + 3] == 'm' && buf[start + 4] == 'e' &&
                   buf[start + 5] == '=') {
            char num[32];
            int k = 0;
            for (int j = start + 6; j < end && k < (int)sizeof num - 1; j++)
                num[k++] = buf[j];
            num[k] = '\0';
            uint64_t v;
            if (trash_parse_u64(num, &v) == 0)
                *mtime = v;
        } else if (end - start >= 5 && buf[start] == 's' &&
                   buf[start + 1] == 'i' && buf[start + 2] == 'z' &&
                   buf[start + 3] == 'e' && buf[start + 4] == '=') {
            char num[32];
            int k = 0;
            for (int j = start + 5; j < end && k < (int)sizeof num - 1; j++)
                num[k++] = buf[j];
            num[k] = '\0';
            uint64_t v;
            if (trash_parse_u64(num, &v) == 0)
                *size = v;
        } else if (end - start >= 4 && buf[start] == 'd' &&
                   buf[start + 1] == 'i' && buf[start + 2] == 'r' &&
                   buf[start + 3] == '=') {
            *is_dir = (start + 4 < end && buf[start + 4] == '1') ? 1 : 0;
        }
    }
    return found_path;
}

static inline void trash_cleanup_meta_dir(const char *root)
{
    char dir[UT_PATH_MAX];
    trash_join(dir, (int)sizeof dir, root, WC_TRASH_META_DIR);
    (void)wc_rmdir(dir);
}

/* Byte-for-byte check of two regular files. */
static inline int trash_file_equal(const char *a, const char *b)
{
    struct wc_stat sa, sb;
    if (wc_stat(a, &sa) != 0 || wc_stat(b, &sb) != 0)
        return 0;
    if (sa.size != sb.size)
        return 0;
    long fa = wc_open(a);
    long fb = wc_open(b);
    if (fa < 0 || fb < 0) {
        if (fa >= 0) wc_close(fa);
        if (fb >= 0) wc_close(fb);
        return 0;
    }
    char ba[256], bb[256];
    int ok = 1;
    for (;;) {
        long ra = wc_read(fa, ba, sizeof ba);
        long rb = wc_read(fb, bb, sizeof bb);
        if (ra < 0 || rb < 0 || ra != rb) { ok = 0; break; }
        if (ra == 0) break;
        for (long i = 0; i < ra; i++)
            if (ba[i] != bb[i]) { ok = 0; break; }
        if (!ok) break;
    }
    wc_close(fa);
    wc_close(fb);
    return ok;
}

/* Copy a file or a whole tree, then verify every copied byte.  Returns 0 when
 * the copy is whole, or a negative WC_* code; the caller keeps the original. */
static inline int trash_copy_verify(const char *src, const char *dst)
{
    struct wc_stat sst;
    if (wc_lstat(src, &sst) == 0 &&
        sst.type != WC_ENTRY_DIR && sst.type != WC_ENTRY_LINK &&
        (sst.mode & WC_S_IFREG) != WC_S_IFREG)
        return -WC_EINVAL;
    if (ut_is_dir(src)) {
        if (ut_mkdir_p(dst) != 0 || !ut_is_dir(dst))
            return WC_EACCES;
        for (unsigned long i = 0; ; i++) {
            struct wc_dirent de;
            if (wc_readdir(src, i, &de) != 0)
                break;
            unsigned long l = wc_strnlen(de.name, sizeof de.name);
            if (l == 0 || (l == 1 && de.name[0] == '.') ||
                (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
                continue;
            char cs[UT_PATH_MAX], cd[UT_PATH_MAX];
            ut_join(cs, (int)sizeof cs, src, de.name);
            ut_join(cd, (int)sizeof cd, dst, de.name);
            int r = trash_copy_verify(cs, cd);
            if (r != 0)
                return r;
        }
        return 0;
    }
    int r = ut_copy_file(src, dst, 0);
    if (r != 0)
        return r;
    if (!trash_file_equal(src, dst))
        return WC_EINVAL;
    return 0;
}

/* Move a file or a tree, also between two different volumes (for example
 * /tmp -> /Corbeille or back).  A plain rename handles one volume; when the
 * kernel refuses it with EINVAL, copy and verify the whole item first, remove
 * the original only after the checked copy succeeded, so nothing is lost if
 * the copy fails. */
static inline int trash_xmove(const char *src, const char *dst)
{
    int rr = (int)wc_rename(src, dst);
    if (rr == 0)
        return 0;
    if (rr != WC_EINVAL)
        return rr;
    int cr = trash_copy_verify(src, dst);
    if (cr != 0) {
        (void)ut_remove_tree(dst);
        return cr;
    }
    return ut_remove_tree(src);
}

/* Move one path into the bin and write both sidecars.  Returns 0 on success
 * or a negative WC_* error. */
static inline int trash_move(const char *arg, const char *root,
                             char *out_trash, int out_cap)
{
    char orig[UT_PATH_MAX];
    int ar = trash_abs_path(arg, orig, (int)sizeof orig);
    if (ar != 0)
        return ar;
    struct wc_stat st;
    int er = (int)wc_lstat(orig, &st);
    if (er != 0)
        return er;
    if (st.type == WC_ENTRY_FIFO || (st.mode & WC_S_IFIFO) == WC_S_IFIFO)
        return -WC_EINVAL;
    if (wc_streq(orig, root) || trash_starts_with(orig, root)) {
        /* Refuse moving the bin itself into itself. */
        int rl = (int)wc_strlen(root);
        if (wc_streq(orig, root) || orig[rl] == '/')
            return -WC_EINVAL;
    }
    if (ut_mkdir_p(root) != 0 || !ut_is_dir(root))
        return -WC_EACCES;
    char meta_dir[UT_PATH_MAX];
    trash_join(meta_dir, (int)sizeof meta_dir, root, WC_TRASH_META_DIR);
    if (ut_mkdir_p(meta_dir) != 0 || !ut_is_dir(meta_dir))
        return -WC_EACCES;

    const char *base = ut_base(orig);
    if (base[0] == '\0')
        return -WC_EINVAL;
    char trashpath[UT_PATH_MAX];
    trash_free_name(root, base, trashpath, (int)sizeof trashpath, 1);

    char side[UT_PATH_MAX];
    trash_orig_path(trashpath, side, (int)sizeof side);
    int is_dir = (st.type == WC_ENTRY_DIR ||
                  (st.mode & WC_S_IFDIR) == WC_S_IFDIR) ? 1 : 0;

    char meta[UT_PATH_MAX];
    char mname[UT_PATH_MAX];
    trash_copy(mname, (int)sizeof mname, ut_base(trashpath));
    trash_meta_path(root, mname, meta, (int)sizeof meta);

    char mbuf[768];
    int mn = 0;
    mbuf[0] = '\0';
    if (trash_append(mbuf, (int)sizeof mbuf, &mn, "path=") != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, orig) != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, "\nmtime=") != 0 ||
        trash_append_u64(mbuf, (int)sizeof mbuf, &mn, st.mtime) != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, "\nsize=") != 0 ||
        trash_append_u64(mbuf, (int)sizeof mbuf, &mn, st.size) != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, "\ndir=") != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, is_dir ? "1" : "0") != 0 ||
        trash_append(mbuf, (int)sizeof mbuf, &mn, "\n") != 0)
        return -WC_EINVAL;

    int w1 = trash_write_file(side, orig, (int)wc_strlen(orig));
    if (w1 != 0)
        return w1;
    int w2 = trash_write_file(meta, mbuf, mn);
    if (w2 != 0) {
        (void)wc_unlink(side);
        return w2;
    }
    int rr = trash_xmove(orig, trashpath);
    if (rr != 0) {
        (void)wc_unlink(side);
        (void)wc_unlink(meta);
        return rr;
    }
    /* Keep the original time on the moved entry itself. */
    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)st.mtime;
    ts[0].tv_nsec = 0;
    ts[1] = ts[0];
    (void)wc_utimensat(trashpath, ts, 0);
    if (out_trash != NULL)
        trash_copy(out_trash, out_cap, trashpath);
    return 0;
}

static inline int trash_compare_items(const struct trash_item *a,
                                      const struct trash_item *b)
{
    const char *x = a->orig[0] != '\0' ? a->orig : a->name;
    const char *y = b->orig[0] != '\0' ? b->orig : b->name;
    int i = 0;
    while (x[i] != '\0' && x[i] == y[i])
        i++;
    if (x[i] != y[i])
        return (unsigned char)x[i] < (unsigned char)y[i] ? -1 : 1;
    i = 0;
    while (a->name[i] != '\0' && a->name[i] == b->name[i])
        i++;
    if (a->name[i] == b->name[i])
        return 0;
    return (unsigned char)a->name[i] < (unsigned char)b->name[i] ? -1 : 1;
}

/* List the direct items in the bin, sorted by original path.  Items without
 * metadata still work (GUI entries with a .orig sidecar, or a plain file). */
static inline int trash_list(const char *root, struct trash_item *items,
                             int cap)
{
    int count = 0;
    for (unsigned long idx = 0; count < cap; idx++) {
        struct wc_dirent de;
        if (wc_readdir(root, idx, &de) != 0)
            break;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || (l == 1 && de.name[0] == '.') ||
            (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
            continue;
        if (wc_streq(de.name, WC_TRASH_META_DIR))
            continue;
        if (trash_ends_with(de.name, ".orig"))
            continue;
        char trashpath[UT_PATH_MAX];
        trash_join(trashpath, (int)sizeof trashpath, root, de.name);
        struct wc_stat st;
        if (wc_lstat(trashpath, &st) != 0)
            continue;

        struct trash_item *it = &items[count];
        trash_copy(it->name, (int)sizeof it->name, de.name);
        trash_copy(it->trash, (int)sizeof it->trash, trashpath);
        it->orig[0] = '\0';
        it->size = st.size;
        it->mtime = st.mtime;
        it->is_dir = (st.type == WC_ENTRY_DIR ||
                      (st.mode & WC_S_IFDIR) == WC_S_IFDIR) ? 1 : 0;

        trash_meta_path(root, it->name, it->meta, (int)sizeof it->meta);
        uint64_t mm = it->mtime, ms = it->size;
        int md = it->is_dir;
        (void)trash_read_meta(it->meta, it->orig, (int)sizeof it->orig,
                              &mm, &ms, &md);
        it->mtime = mm;
        it->size = ms;
        it->is_dir = md;

        char side[UT_PATH_MAX];
        char obuf[UT_PATH_MAX];
        trash_orig_path(trashpath, side, (int)sizeof side);
        long on = ut_read_file(side, obuf, (int)sizeof obuf - 1);
        if (on >= 0) {
            obuf[on] = '\0';
            while (on > 0 && (obuf[on - 1] == '\n' || obuf[on - 1] == '\r'))
                obuf[--on] = '\0';
            if (on > 0)
                trash_copy(it->orig, (int)sizeof it->orig, obuf);
        }
        if (it->orig[0] == '\0') {
            trash_copy(it->orig, (int)sizeof it->orig, "/");
            int k = (int)wc_strlen(it->orig);
            for (int j = 0; it->name[j] != '\0' &&
                            k < (int)sizeof it->orig - 1; j++)
                it->orig[k++] = it->name[j];
            it->orig[k] = '\0';
        }
        count++;
    }
    for (int i = 1; i < count; i++) {
        struct trash_item key = items[i];
        int j = i - 1;
        while (j >= 0 && trash_compare_items(&items[j], &key) > 0) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = key;
    }
    return count;
}

static inline int trash_restore(const char *root, int index, char *out_dest,
                                int out_cap)
{
    struct trash_item items[TRASH_MAX_ITEMS];
    int n = trash_list(root, items, TRASH_MAX_ITEMS);
    if (n < 0)
        return n;
    if (index < 1 || index > n)
        return TRASH_ERR_NOITEM;
    struct trash_item *it = &items[index - 1];
    if (it->orig[0] == '\0')
        return TRASH_ERR_NOPATH;

    char dest[UT_PATH_MAX];
    trash_copy(dest, (int)sizeof dest, it->orig);
    char parent[UT_PATH_MAX];
    trash_parent(it->orig, parent, (int)sizeof parent);
    if (ut_mkdir_p(parent) != 0 || !ut_is_dir(parent))
        return -WC_EACCES;

    if (trash_path_exists(dest)) {
        const char *base = ut_base(it->orig);
        if (base[0] == '\0')
            return -WC_EINVAL;
        trash_free_name(parent, base, dest, (int)sizeof dest, 0);
    }
    int rr = trash_xmove(it->trash, dest);
    if (rr != 0)
        return rr;

    char side[UT_PATH_MAX];
    trash_orig_path(it->trash, side, (int)sizeof side);
    (void)wc_unlink(side);
    (void)wc_unlink(it->meta);
    trash_cleanup_meta_dir(root);

    struct wc_timespec ts[2];
    ts[0].tv_sec = (int64_t)it->mtime;
    ts[0].tv_nsec = 0;
    ts[1] = ts[0];
    (void)wc_utimensat(dest, ts, 0);
    if (out_dest != NULL)
        trash_copy(out_dest, out_cap, dest);
    return 0;
}

static inline int trash_purge(const char *root, int index)
{
    struct trash_item items[TRASH_MAX_ITEMS];
    int n = trash_list(root, items, TRASH_MAX_ITEMS);
    if (n < 0)
        return n;
    if (index < 1 || index > n)
        return TRASH_ERR_NOITEM;
    struct trash_item *it = &items[index - 1];
    int rr = ut_remove_tree(it->trash);
    if (rr != 0)
        return rr < 0 ? rr : -WC_EACCES;
    char side[UT_PATH_MAX];
    trash_orig_path(it->trash, side, (int)sizeof side);
    (void)wc_unlink(side);
    (void)wc_unlink(it->meta);
    trash_cleanup_meta_dir(root);
    return 0;
}

static inline int trash_empty(const char *root, int *removed)
{
    int count = 0;
    for (;;) {
        struct trash_item items[TRASH_MAX_ITEMS];
        int n = trash_list(root, items, TRASH_MAX_ITEMS);
        if (n <= 0)
            break;
        int rr = trash_purge(root, 1);
        if (rr != 0) {
            if (removed != NULL)
                *removed = count;
            return rr;
        }
        count++;
    }
    trash_cleanup_meta_dir(root);
    if (removed != NULL)
        *removed = count;
    return 0;
}

#endif /* WINDCLONE_TRASH_API_H */
