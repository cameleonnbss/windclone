/* WindClone — Unix directory and path layer. See unixfs.h.
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "unixfs.h"
#include "wcabi.h"
#include "vfs.h"
#include "initrd.h"
#include "tmpfs.h"
#include "procfs.h"
#include "devfs.h"
#include "string.h"

/* The standard Linux-style directories. Children are derived from these
 * strings plus the files actually present in the initrd and tmpfs. */
static const char *const std_dirs[] = {
    "/", "/bin", "/sbin", "/etc", "/usr", "/usr/bin", "/usr/sbin",
    "/usr/lib", "/usr/share", "/usr/share/doc", "/usr/local",
    "/usr/local/bin", "/lib", "/var", "/var/log", "/var/tmp", "/tmp",
    "/proc", "/sys", "/dev", "/home", "/home/user", "/root", "/mnt",
    "/opt", "/run",
};

static int path_eq(const char *a, const char *b)
{
    if (a == NULL || b == NULL)
        return 0;
    while (*a == '/' && a[1] != '\0')
        a++;
    while (*b == '/' && b[1] != '\0')
        b++;
    return strcmp(a, b) == 0;
}

static const char *no_slash(const char *p)
{
    if (p == NULL)
        return "";
    while (p[0] == '/' && p[1] != '\0')
        p++;
    return p;
}

int unixfs_resolve(const char *in, const char *cwd, char *out, unsigned cap)
{
    if (in == NULL || in[0] == '\0' || out == NULL || cap < 2)
        return WC_EINVAL;

    char joined[512];
    unsigned j = 0;
    if (in[0] == '/') {
        /* absolute */
    } else {
        const char *c = (cwd != NULL && cwd[0] == '/') ? cwd : "/";
        for (unsigned i = 0; c[i] != '\0' && j + 1 < sizeof joined; i++)
            joined[j++] = c[i];
        if (j == 0 || joined[j - 1] != '/') {
            if (j + 1 < sizeof joined)
                joined[j++] = '/';
        }
    }
    for (unsigned i = 0; in[i] != '\0' && j + 1 < sizeof joined; i++)
        joined[j++] = in[i];
    joined[j] = '\0';

    /* Walk the components, keeping a stack of segment starts in `out`. */
    unsigned olen = 0;
    out[olen++] = '/';
    unsigned pos = 0;
    while (joined[pos] != '\0') {
        while (joined[pos] == '/')
            pos++;
        if (joined[pos] == '\0')
            break;
        unsigned start = pos;
        while (joined[pos] != '\0' && joined[pos] != '/')
            pos++;
        unsigned len = pos - start;
        if (len == 1 && joined[start] == '.')
            continue;
        if (len == 2 && joined[start] == '.' && joined[start + 1] == '.') {
            if (olen > 1) {
                olen--;
                while (olen > 1 && out[olen - 1] != '/')
                    olen--;
                if (olen > 1)
                    olen--;            /* drop the separator before it */
                if (olen == 0)
                    olen = 1;
            }
            out[olen] = '\0';
            continue;
        }
        unsigned need = len + (olen > 1 ? 1 : 0);
        if (olen + need + 1 > cap)
            return WC_ENAMETOOLONG;
        if (olen > 1)
            out[olen++] = '/';
        for (unsigned k = 0; k < len; k++)
            out[olen++] = joined[start + k];
        out[olen] = '\0';
    }
    out[olen] = '\0';
    return 0;
}

int unixfs_is_std_dir(const char *path)
{
    for (unsigned i = 0; i < sizeof std_dirs / sizeof std_dirs[0]; i++)
        if (path_eq(path, std_dirs[i]))
            return 1;
    return 0;
}

/* Does any file in the archive or store live under `name/`? */
static int has_flat_children(const char *name, int *is_dir_exact)
{
    unsigned nl = (unsigned)strlen(name);
    int found_dir = 0;
    unsigned n = initrd_count();
    for (unsigned i = 0; i < n; i++) {
        const struct initrd_file *f = initrd_at(i);
        if (strcmp(f->name, name) == 0)
            *is_dir_exact = 0;
        if (strncmp(f->name, name, nl) == 0 && f->name[nl] == '/' &&
            f->name[nl + 1] != '\0')
            found_dir = 1;
    }
    struct wc_dirent de;
    for (uint64_t i = 0; tmpfs_dirent(i, &de) == 0; i++) {
        if (strcmp(de.name, name) == 0)
            *is_dir_exact = (de.flags & WC_ENTRY_DIR) ? 1 : 0;
        if (strncmp(de.name, name, nl) == 0 && de.name[nl] == '/' &&
            de.name[nl + 1] != '\0')
            found_dir = 1;
    }
    return found_dir;
}

int unixfs_isdir(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return -1;
    if (path_eq(path, "/"))
        return 1;
    if (procfs_isdir(path))
        return 1;
    if (unixfs_is_std_dir(path))
        return 1;

    const char *name = no_slash(path);
    if (procfs_exists(path))
        return 0;
    if (initrd_find(name) != NULL)
        return 0;

    int exact = -2;
    int has = has_flat_children(name, &exact);
    if (exact == 1)
        return 1;
    if (exact == 0)
        return 0;
    if (has)
        return 1;
    return -1;
}

int unixfs_exists(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    if (path_eq(path, "/"))
        return 1;
    if (procfs_exists(path))
        return 1;
    if (unixfs_is_std_dir(path))
        return 1;
    const char *name = no_slash(path);
    if (initrd_find(name) != NULL)
        return 1;
    int exact = -2;
    if (has_flat_children(name, &exact) && exact != -2)
        return 1;
    if (exact != -2)
        return 1;
    if (has_flat_children(name, &exact))
        return 1;
    return 0;
}

/* --- list building ---------------------------------------------------- */

/* Candidate children gathered from all sources, sorted by name. */
#define ULIST_MAX 512
struct uentry {
    char name[WC_NAME_MAX];
    uint64_t size;
    uint64_t flags;
};

static void add_entry(struct uentry *list, int *n, const char *name,
                      uint64_t size, uint64_t flags)
{
    if (*n >= ULIST_MAX || name == NULL || name[0] == '\0')
        return;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return;
    for (int i = 0; i < *n; i++)
        if (strcmp(list[i].name, name) == 0)
            return;
    unsigned l = (unsigned)strlen(name);
    if (l >= WC_NAME_MAX)
        l = WC_NAME_MAX - 1;
    for (unsigned i = 0; i < l; i++)
        list[*n].name[i] = name[i];
    list[*n].name[l] = '\0';
    list[*n].size = size;
    list[*n].flags = flags;
    (*n)++;
}

/* Add immediate children of `dir` from a flat full path `full`. */
static void add_flat_child(struct uentry *list, int *n, const char *dir,
                           const char *full, uint64_t size, uint64_t flags,
                           const char *filter)
{
    unsigned dl = (unsigned)strlen(dir);
    if (dl > 0 && strncmp(full, dir, dl) != 0)
        return;
    if (dl > 0 && full[dl] != '/')
        return;
    const char *rest = full + dl;
    while (*rest == '/')
        rest++;
    if (*rest == '\0')
        return;
    int nested = 0;
    for (const char *p = rest; *p != '\0'; p++)
        if (*p == '/') { nested = 1; break; }
    if (nested)
        return;
    if (filter != NULL && filter[0] != '\0' &&
        strncmp(rest, filter, strlen(filter)) != 0)
        return;
    add_entry(list, n, rest, size, flags);
}

static void sort_list(struct uentry *list, int n)
{
    for (int i = 1; i < n; i++) {
        struct uentry key = list[i];
        int j = i - 1;
        while (j >= 0 && strcmp(list[j].name, key.name) > 0) {
            list[j + 1] = list[j];
            j--;
        }
        list[j + 1] = key;
    }
}

int unixfs_list(const char *path, struct wc_dirent *out, int cap,
                const char *filter_prefix)
{
    char dir[256];
    const char *in = path != NULL && path[0] != '\0' ? path : "/";
    if (strcmp(in, "/") != 0) {
        if (unixfs_resolve(in, "/", dir, sizeof dir) != 0)
            return 0;
    } else {
        dir[0] = '/';
        dir[1] = '\0';
    }

    static struct uentry list[ULIST_MAX];
    int n = 0;

    const char *flat = dir;
    if (flat[0] == '/')
        flat++;                 /* flat stores (initrd/tmpfs) have no leading slash */

    /* 1. Standard directories directly under `dir`. */
    for (unsigned i = 0; i < sizeof std_dirs / sizeof std_dirs[0]; i++) {
        const char *d = std_dirs[i];
        if (strcmp(d, "/") == 0)
            continue;
        const char *slash = NULL;
        for (const char *p = d; *p != '\0'; p++)
            if (*p == '/')
                slash = p;
        if (slash == NULL)
            continue;
        char parent[128];
        unsigned pl = (unsigned)(slash - d);
        if (pl == 0) {
            parent[0] = '/';
            parent[1] = '\0';
        } else {
            for (unsigned k = 0; k < pl; k++)
                parent[k] = d[k];
            parent[pl] = '\0';
        }
        if (!path_eq(parent, dir))
            continue;
        const char *base = slash + 1;
        if (filter_prefix != NULL && filter_prefix[0] != '\0' &&
            strncmp(base, filter_prefix, strlen(filter_prefix)) != 0)
            continue;
        add_entry(list, &n, base, 0, WC_ENTRY_DIR);
    }

    /* 2. procfs / sysfs virtual children. */
    {
        struct wc_dirent de;
        for (uint64_t i = 0; procfs_readdir(dir, i, &de) == 0; i++) {
            if (filter_prefix != NULL && filter_prefix[0] != '\0' &&
                strncmp(de.name, filter_prefix, strlen(filter_prefix)) != 0)
                continue;
            add_entry(list, &n, de.name, de.size, de.flags);
        }
    }

    /* 2b. /dev nodes from devtmpfs (character and block devices). */
    if (path_eq(dir, "/dev")) {
        for (int i = 0; ; i++) {
            char dn[32];
            if (devfs_at(i, dn, (int)sizeof dn, NULL) != 0)
                break;
            if (filter_prefix != NULL && filter_prefix[0] != '\0' &&
                strncmp(dn, filter_prefix, strlen(filter_prefix)) != 0)
                continue;
            add_entry(list, &n, dn, 0, 0);
        }
    }

    /* 3. tmpfs entries. */
    {
        struct wc_dirent de;
        for (uint64_t i = 0; tmpfs_dirent(i, &de) == 0; i++)
            add_flat_child(list, &n, flat, de.name, de.size, de.flags,
                           filter_prefix);
    }

    /* 3b. Symbolic and hard links from the VFS link table. */
    for (int li = 0; ; li++) {
        char lpath[VFS_LINK_PATH];
        int sym = 0;
        uint64_t sz = 0;
        if (vfs_link_at(li, lpath, sizeof lpath, &sym, &sz) < 0)
            break;
        add_flat_child(list, &n, flat, lpath, sz,
                       sym ? WC_ENTRY_LINK : 0, filter_prefix);
    }

    /* 4. Archive entries. */
    unsigned nfiles = initrd_count();
    for (unsigned i = 0; i < nfiles && i < 1024; i++) {
        const struct initrd_file *f = initrd_at(i);
        if (f == NULL)
            break;
        add_flat_child(list, &n, flat, f->name, f->size, 0, filter_prefix);
    }

    sort_list(list, n);
    if (n > cap)
        n = cap;
    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof out[i]);
        unsigned l = (unsigned)strlen(list[i].name);
        if (l >= WC_NAME_MAX)
            l = WC_NAME_MAX - 1;
        for (unsigned k = 0; k < l; k++)
            out[i].name[k] = list[i].name[k];
        out[i].name[l] = '\0';
        out[i].namelen = l;
        out[i].size = list[i].size;
        out[i].flags = list[i].flags;
    }
    return n;
}

int64_t unixfs_readdir(const char *path, uint64_t index, struct wc_dirent *out)
{
    if (out == NULL)
        return WC_EINVAL;
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    int d = unixfs_isdir(path);
    if (d <= 0)
        return d == 0 ? WC_ENOTDIR : WC_ENOENT;

    static struct wc_dirent list[ULIST_MAX];
    int n = unixfs_list(path, list, ULIST_MAX, NULL);
    if (index >= (uint64_t)n)
        return WC_ENOENT;
    *out = list[index];
    return 0;
}

int unixfs_stat(const char *path, struct wc_stat *st)
{
    if (path == NULL || path[0] == '\0' || st == NULL)
        return WC_EINVAL;
    memset(st, 0, sizeof *st);

    {
        struct devfs_node dn;
        if (devfs_find(path, &dn)) {
            st->mode = (dn.type == DEVFS_TYPE_BLOCK ? WC_S_IFBLK : WC_S_IFCHR) | 0666u;
            st->rdev_major = (uint32_t)dn.major;
            st->rdev_minor = (uint32_t)dn.minor;
            st->type = 0;
            if (dn.type == DEVFS_TYPE_BLOCK)
                st->size = (uint64_t)dn.part_sectors * 512ULL;
            st->blocks = st->size / 512ULL;
            st->nlink = 1;
            return 0;
        }
    }

    if (procfs_exists(path)) {
        if (procfs_islink(path)) {
            char lb[160];
            int64_t n = procfs_readlink(path, lb, sizeof lb);
            st->size = n > 0 ? (uint64_t)n : 0;
            st->mode = 0120777u;
            st->type = WC_ENTRY_LINK;
        } else {
            st->size = procfs_size(path);
            st->mode = procfs_isdir(path) ? 0555
                      : (procfs_writable(path) ? 0644 : 0444);
            st->type = procfs_isdir(path) ? WC_ENTRY_DIR : 0;
        }
        st->mtime = 0;
        st->ctime = 0;
        return 0;
    }
    if (path_eq(path, "/tmp")) {
        st->mode = 01777;
        st->type = WC_ENTRY_DIR;
        st->uid = 0;
        st->gid = 0;
        return 0;
    }
    if (path_eq(path, "/") || unixfs_is_std_dir(path)) {
        st->mode = 0040755;
        st->type = WC_ENTRY_DIR;
        return 0;
    }

    const char *name = no_slash(path);
    const struct initrd_file *f = initrd_find(name);
    if (f != NULL) {
        st->size = f->size;
        st->mtime = f->mtime;
        st->ctime = f->mtime;
        st->atime = f->mtime;
        uint32_t defmode = (strncmp(name, "bin/", 4) == 0 || strncmp(name, "sbin/", 5) == 0)
                   ? 0100755 : 0100644;
        st->mode = f->mode ? (0100000u | (f->mode & 07777u)) : defmode;
        st->uid = f->uid;
        st->gid = f->gid;
        st->type = 0;
        return 0;
    }

    int exact = -2;
    int has = has_flat_children(name, &exact);
    if (exact >= 0) {
        int idx = tmpfs_lookup(name);
        if (idx >= 0) {
            st->size = tmpfs_size(idx);
            st->mtime = tmpfs_mtime(idx);
            st->ctime = tmpfs_ctime(idx);
            st->atime = tmpfs_atime(idx);
            st->mode = tmpfs_mode(idx);
            st->uid = tmpfs_uid(idx);
            st->gid = tmpfs_gid(idx);
            st->ino = (uint64_t)(idx + 1);
            st->nlink = 1;
            st->type = tmpfs_isdir(name) == 1 ? WC_ENTRY_DIR
                     : (tmpfs_isfifo(name) ? WC_ENTRY_FIFO
                     : (tmpfs_issock(name) ? WC_ENTRY_SOCK : 0));
            if (tmpfs_isdir(name) == 1)
                st->size = 0;
            return 0;
        }
    }
    if (has) {
        st->mode = 0040755;
        st->type = WC_ENTRY_DIR;
        return 0;
    }
    return WC_ENOENT;
}
