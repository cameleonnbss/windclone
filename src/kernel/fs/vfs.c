/* WindClone — VFS implementation. See vfs.h for the contract.
 *
 * The descriptor table is a fixed array over two stores: slices of the initrd,
 * which are read-only, and slots of tmpfs, which are not. No allocation happens
 * on the syscall path: a kmalloc here would run under whatever interrupt state
 * the program left, and a file layer that can only be used with interrupts off
 * would be a file layer we cannot keep.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "vfs.h"
#include "mount.h"
#include "initrd.h"
#include "serial.h"
#include "tmpfs.h"
#include "vga.h"
#include "string.h"
#include "disk.h"
#include "fat.h"
#include "proc.h"
#include "unixfs.h"
#include "procfs.h"
#include "perm.h"
#include "rtc.h"
#include "utime_core.h"
#include "devfs.h"
#include "ata.h"
#include "spinlock.h"
#include "ext2dev.h"
#include "ext2.h"
#include "ntfs.h"

/* Verrou de la table globale des fichiers ouverts (0.1.910). */
static spinlock_t vfs_lock = SPINLOCK_INIT;

static void vfs_current_ids(uint32_t *uid, uint32_t *gid);
static void console_write(int fd, const void *buf, uint64_t len);
static const struct wc_mount *ext2_mount_for_path(const char *path,
                                                  const char **rel_out);
static struct ext2_fs *ext2_fs_of(const struct wc_mount *m);
static int64_t ext2_wc_stat(const struct wc_mount *m, uint32_t ino,
                            int nofollow, struct wc_stat *st);
static const struct wc_mount *ntfs_mount_for_path(const char *path,
                                                  const char **rel_out);
static void *ntfs_fs_of(const struct wc_mount *m);
static int64_t ntfs_wc_stat(const struct wc_mount *m, const char *rel,
                            struct wc_stat *st);

/* FAT files opened through the VFS are buffered in one static buffer per
 * descriptor and flushed (whole file, atomically via the FAT driver) on
 * close. 64 KiB per descriptor is enough for documents and programs while
 * staying well inside the kernel's static memory budget. */
#define VFS_FAT_FILE_MAX 65536
#define VFS_FAT_PATH_MAX 160

struct open_file {
    int             used;
    int             owner;     /* pid that opened it; released on its death */
    const uint8_t  *data;      /* the bytes: initrd, tmpfs blob, or FAT buffer */
    uint8_t        *writable;  /* non-NULL only when write() may touch `data` */
    int             tidx;      /* tmpfs slot, or -1 for an archive/FAT file */
    uint32_t        gen;       /* that slot's generation at open time */
    uint64_t        size;      /* archive files: fixed. tmpfs: a snapshot,
                                * and current_size() is what reads it live. */
    uint64_t        offset;
    int             fat;       /* 1 = backed by a FAT volume */
    int             fat_vol;
    int             fat_dirty;
    int             ext2;      /* 1 = descripteur sur un montage ext2        */
    int             ext2_mnt;  /* handle ext2dev du montage                   */
    uint32_t        ext2_ino;  /* inode ext2 ouvert                           */
    int             ntfs;      /* 1 = descripteur sur un montage NTFS         */
    void           *ntfs_mnt;  /* handle NTFS du montage                      */
    uint64_t        ntfs_rec;  /* enregistrement MFT ouvert                   */
    int             refs;      /* descriptor references (dup/fork share it) */
    int             procfs;    /* 1 = virtual /proc or /sys file               */
    int             dev;       /* virtual /dev char device kind (0=none)       */
    int             blk;       /* 1 = raw block device (/dev/sd*)               */
    int             blk_slot;
    uint32_t        blk_start;
    uint32_t        blk_sectors;
    int             append;    /* WC_O_APPEND: write at current end             */
    int             store;     /* tmpfs store id this descriptor holds          */
    char            proc_path[TMPFS_NAME_MAX];
    char            fat_path[VFS_FAT_PATH_MAX];
    char            open_path[TMPFS_NAME_MAX];
    int             isdir;     /* 1 = directory descriptor (WC_O_DIRECTORY) */
    char            dir_path[512]; /* absolute/drive path of a directory fd */
    struct wc_inode *inode;   /* inode du chemin (couche montages/inodes) */
};


static void set_open_path(struct open_file *f, const char *p)
{
    if (p == NULL)
        p = "";
    size_t n = strlen(p);
    if (n >= sizeof f->open_path)
        n = sizeof f->open_path - 1;
    memcpy(f->open_path, p, n);
    f->open_path[n] = '\0';
}

static struct open_file slots[VFS_MAX_OPEN];
static uint8_t fat_bufs[VFS_MAX_OPEN][VFS_FAT_FILE_MAX];
static unsigned live;
static vfs_sink_fn console_sink;
static struct open_file *reserve(void);

/* Syscalls run under the calling process; shell built-ins and boot code run
 * on the idle loop (current pid 0) and belong to the shell slot. */
static int vfs_owner(void)
{
    int pid = proc_current_pid();
    return pid > 0 ? pid : proc_shell_pid();
}

static int holds_file(int idx);

/* --- small link table (symlinks and hard links) ------------------------- */
#define VFS_LINKS_MAX 32
#define VFS_LINK_TARGET 160
struct vfs_link {
    int used;
    int symlink;
    uint32_t uid;                  /* owner of a symlink itself (lchown)      */
    uint32_t gid;
    char path[VFS_LINK_PATH];      /* flat, no leading slash */
    char target[VFS_LINK_TARGET];  /* raw symlink target or flat hardlink */
    /* Own timestamps for a symbolic link (lutimes and
     * utimensat(AT_SYMLINK_NOFOLLOW), 0.1.724).  Hard-link aliases keep
     * zeroes here: their metadata is the target file's. */
    uint64_t atime, mtime, ctime;
};
static struct vfs_link links[VFS_LINKS_MAX];

static int link_flat(const char *in, char *out, size_t cap)
{
    if (in == NULL || out == NULL || cap < 2)
        return WC_EINVAL;
    size_t n = 0;
    const char *p = in;
    while (*p == '/')
        p++;
    while (*p != '\0') {
        if (*p == '/') {
            while (*p == '/')
                p++;
            if (*p == '\0')
                break;
            if (n + 1 >= cap)
                return WC_ENAMETOOLONG;
            out[n++] = '/';
            continue;
        }
        if (n + 1 >= cap)
            return WC_ENAMETOOLONG;
        out[n++] = *p++;
    }
    while (n > 0 && out[n - 1] == '/')
        n--;
    out[n] = '\0';
    return 0;
}

static int link_find_flat(const char *flat)
{
    for (int i = 0; i < VFS_LINKS_MAX; i++)
        if (links[i].used && strcmp(links[i].path, flat) == 0)
            return i;
    return -1;
}

static int link_find(const char *path)
{
    char flat[VFS_LINK_PATH];
    if (link_flat(path, flat, sizeof flat) != 0 || flat[0] == '\0')
        return -1;
    return link_find_flat(flat);
}

int vfs_link_count(void)
{
    int n = 0;
    for (int i = 0; i < VFS_LINKS_MAX; i++)
        if (links[i].used)
            n++;
    return n;
}

int vfs_link_at(int idx, char *path, size_t cap, int *symlink, uint64_t *size)
{
    int seen = 0;
    for (int i = 0; i < VFS_LINKS_MAX; i++) {
        if (!links[i].used)
            continue;
        if (seen++ != idx)
            continue;
        if (path != NULL && cap > 0) {
            size_t n = strlen(links[i].path);
            if (n >= cap)
                n = cap - 1;
            memcpy(path, links[i].path, n);
            path[n] = '\0';
        }
        if (symlink != NULL)
            *symlink = links[i].symlink;
        if (size != NULL)
            *size = strlen(links[i].target);
        return 0;
    }
    return WC_ENOENT;
}

static int link_add(const char *path, const char *target, int symlink)
{
    char flat[VFS_LINK_PATH];
    int rr = link_flat(path, flat, sizeof flat);
    if (rr < 0)
        return rr;
    if (flat[0] == '\0')
        return WC_EINVAL;
    if (target == NULL || target[0] == '\0')
        return WC_EINVAL;
    int tl = (int)strlen(target);
    if (tl >= VFS_LINK_TARGET)
        return WC_ENAMETOOLONG;
    for (int i = 0; i < VFS_LINKS_MAX; i++) {
        if (!links[i].used) {
            uint32_t cuid = 0, cgid = 0, now = (uint32_t)rtc_unix_now();
            vfs_current_ids(&cuid, &cgid);
            links[i].used = 1;
            links[i].symlink = symlink;
            links[i].atime = now;
            links[i].mtime = now;
            links[i].ctime = now;
            links[i].uid = cuid;
            links[i].gid = cgid;
            memcpy(links[i].path, flat, strlen(flat) + 1);
            memcpy(links[i].target, target, (size_t)tl + 1);
            return 0;
        }
    }
    return WC_ENOSPC;
}

static void link_retarget_flat(const char *oldflat, const char *newflat)
{
    for (int i = 0; i < VFS_LINKS_MAX; i++)
        if (links[i].used && !links[i].symlink &&
            strcmp(links[i].target, oldflat) == 0) {
            size_t n = strlen(newflat);
            if (n < VFS_LINK_TARGET) {
                memcpy(links[i].target, newflat, n + 1);
            }
        }
}

/* Follow links component by component. `follow_final` chooses whether the
 * last component is followed (stat/open) or kept (mkdir/unlink of a link). */
int vfs_resolve_links(const char *in, char *out, size_t cap, int follow_final)
{
    char cur[512];
    if (in == NULL || out == NULL || cap < 2)
        return WC_EINVAL;
    if (unixfs_resolve(in, "/", cur, (unsigned)sizeof cur) < 0)
        return WC_ENAMETOOLONG;
    for (int depth = 0; depth < 10; depth++) {
        char built[VFS_LINK_PATH];
        size_t bl = 1;
        built[0] = '/';
        built[1] = '\0';
        const char *p = cur;
        while (*p == '/')
            p++;
        int changed = 0;
        while (*p != '\0') {
            while (*p == '/')
                p++;
            if (*p == '\0')
                break;
            const char *st = p;
            while (*p != '\0' && *p != '/')
                p++;
            size_t cl = (size_t)(p - st);
            if (bl > 1) {
                if (bl + 1 >= sizeof built)
                    return WC_ENAMETOOLONG;
                built[bl++] = '/';
            }
            if (bl + cl >= sizeof built)
                return WC_ENAMETOOLONG;
            for (size_t k = 0; k < cl; k++)
                built[bl++] = st[k];
            built[bl] = '\0';
            int li = link_find(built);
            int is_last = (*p == '\0');
            char ptgt[160];
            int plink = 0;
            if (li < 0 && procfs_islink(built) && (follow_final || !is_last)) {
                if (procfs_readlink(built, ptgt, sizeof ptgt) >= 0)
                    plink = 1;
            }
            if ((li >= 0 || plink) && (follow_final || !is_last)) {
                const char *t = NULL;
                int abs = 1;
                int skip_slash = 0;
                if (li >= 0) {
                    t = links[li].target;
                    if (links[li].symlink) {
                        abs = (t[0] == '/');
                        skip_slash = abs;
                    } else {
                        abs = 1;       /* hard links store a flat root path */
                    }
                } else if (plink) {
                    t = ptgt;
                    abs = (t[0] == '/');
                    skip_slash = abs;
                }
                if (t == NULL)
                    continue;
                char joined[512];
                size_t j = 0;
                if (!abs) {
                    size_t last_slash = 0;
                    for (size_t k = 0; built[k] != '\0'; k++)
                        if (built[k] == '/')
                            last_slash = k;
                    if (last_slash == 0)
                        joined[j++] = '/';
                    else {
                        for (size_t k = 0; k < last_slash; k++)
                            joined[j++] = built[k];
                        joined[j++] = '/';
                    }
                } else {
                    joined[j++] = '/';
                }
                if (skip_slash)
                    t++;
                while (*t != '\0' && j + 1 < sizeof joined)
                    joined[j++] = *t++;
                if (*p != '\0') {
                    while (*p != '\0' && j + 1 < sizeof joined)
                        joined[j++] = *p++;
                }
                joined[j] = '\0';
                if (unixfs_resolve(joined, "/", cur, (unsigned)sizeof cur) < 0)
                    return WC_ENAMETOOLONG;
                changed = 1;
                break;
            }
        }
        if (!changed) {
            size_t n = strlen(cur);
            if (n >= cap)
                return WC_ENAMETOOLONG;
            memcpy(out, cur, n + 1);
            return 0;
        }
    }
    return WC_ELOOP;
}

int64_t vfs_symlink(const char *target, const char *linkpath)
{
    if (target == NULL || target[0] == '\0' || linkpath == NULL || linkpath[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(linkpath, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t cuid = 0, cgid = 0;
            vfs_current_ids(&cuid, &cgid);
            if (efs == NULL || erel[0] == '\0') return WC_EINVAL;
            return ext2_symlink(efs, target, erel, cuid, cgid);
        }
    }
    if (link_find(linkpath) >= 0 || unixfs_exists(linkpath) || procfs_exists(linkpath))
        return WC_EEXIST;
    int64_t lr = link_add(linkpath, target, 1);
    if (lr == 0) {
        int li = link_find(linkpath);
        if (li >= 0) {
            uint32_t cuid = 0, cgid = 0;
            vfs_current_ids(&cuid, &cgid);
            links[li].uid = cuid;
            links[li].gid = cgid;
        }
    }
    return lr;
}

int64_t vfs_link(const char *oldpath, const char *newpath)
{
    if (oldpath == NULL || oldpath[0] == '\0' || newpath == NULL || newpath[0] == '\0')
        return WC_EINVAL;
    {
        const char *orel = NULL, *nrel = NULL;
        const struct wc_mount *om = ext2_mount_for_path(oldpath, &orel);
        const struct wc_mount *nm = ext2_mount_for_path(newpath, &nrel);
        if (om != NULL || nm != NULL) {
            if (om == NULL || nm == NULL || om->ext2 != nm->ext2)
                return WC_EINVAL;
            struct ext2_fs *efs = ext2_fs_of(om);
            if (efs == NULL || orel[0] == '\0' || nrel[0] == '\0')
                return WC_EINVAL;
            return ext2_link(efs, orel, nrel);
        }
    }
    char resolved[512];
    int rr = vfs_resolve_links(oldpath, resolved, sizeof resolved, 1);
    if (rr < 0)
        return rr;
    struct wc_stat st;
    if (vfs_stat(resolved, &st) < 0)
        return WC_ENOENT;
    if (st.type == WC_ENTRY_DIR)
        return WC_EPERM;
    if (link_find(newpath) >= 0 || unixfs_exists(newpath) || procfs_exists(newpath))
        return WC_EEXIST;
    char flat[VFS_LINK_PATH];
    rr = link_flat(resolved, flat, sizeof flat);
    if (rr < 0)
        return rr;
    return link_add(newpath, flat, 0);
}

int64_t vfs_readlink(const char *path, char *buf, size_t cap)
{
    if (path != NULL && procfs_islink(path))
        return procfs_readlink(path, buf, cap);
    if (path != NULL) {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL || erel[0] == '\0') return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 0, &ino);
            if (lr < 0) return lr;
            char tgt[EXT2_PATH_MAX];
            int tl = ext2_readlink(efs, ino, tgt, sizeof tgt);
            if (tl < 0) return tl;
            if (buf == NULL || cap == 0)
                return WC_EINVAL;
            size_t n = (size_t)tl;
            if (n >= cap) n = cap - 1;
            memcpy(buf, tgt, n);
            buf[n] = '\0';
            return (int64_t)tl;
        }
    }
    int li = link_find(path);
    if (li < 0 || !links[li].symlink)
        return WC_EINVAL;
    size_t n = strlen(links[li].target);
    if (buf == NULL || cap == 0)
        return WC_EINVAL;
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, links[li].target, n);
    buf[n] = '\0';
    return (int64_t)strlen(links[li].target);
}

int64_t vfs_lstat(const char *path, struct wc_stat *st)
{
    if (path == NULL || path[0] == '\0' || st == NULL)
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL) return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 0, &ino);
            if (lr < 0) return lr;
            return ext2_wc_stat(em, ino, 1, st);
        }
    }
    if (procfs_islink(path)) {
        char tgt[160];
        int64_t n = procfs_readlink(path, tgt, sizeof tgt);
        memset(st, 0, sizeof *st);
        st->size = n > 0 ? (uint64_t)n : 0;
        st->mode = 0120777u;
        st->type = WC_ENTRY_LINK;
        return 0;
    }
    int li = link_find(path);
    if (li >= 0) {
        if (links[li].symlink) {
            memset(st, 0, sizeof *st);
            st->size = strlen(links[li].target);
            st->mode = 0120777u;
            st->type = WC_ENTRY_LINK;
            st->atime = links[li].atime;
            st->mtime = links[li].mtime;
            st->ctime = links[li].ctime;
            st->uid = links[li].uid;
            st->gid = links[li].gid;
            return 0;
        }
        char resolved[512];
        int rr = vfs_resolve_links(path, resolved, sizeof resolved, 1);
        if (rr < 0)
            return rr;
        return vfs_stat(resolved, st);
    }
    return vfs_stat(path, st);
}

/* Move a canonical tmpfs file to its first hard-link name before the old name
 * is removed, so the last remaining name keeps the bytes. */
static int link_promote_remove(const char *rpath, const char *flat)
{
    int alias = -1;
    for (int i = 0; i < VFS_LINKS_MAX; i++)
        if (links[i].used && !links[i].symlink &&
            strcmp(links[i].target, flat) == 0) {
            alias = i;
            break;
        }
    if (alias < 0)
        return 0;
    (void)rpath;
    char oldname[TMPFS_NAME_MAX];
    if (tmpfs_norm(flat, oldname, sizeof oldname) != 0)
        return 0;
    int idx = tmpfs_lookup(oldname);
    if (idx < 0)
        return 0;
    if (holds_file(idx))
        return WC_EBUSY;
    const char *newname = links[alias].path;
    if (tmpfs_lookup(newname) >= 0)
        return WC_EEXIST;
    int rr = tmpfs_rename(oldname, newname);
    if (rr < 0)
        return rr;
    char promoted[VFS_LINK_PATH];
    memcpy(promoted, newname, strlen(newname) + 1);
    links[alias].used = 0;
    link_retarget_flat(flat, promoted);
    return 1;
}

/* Route a path to the flat store/archive or to a FAT volume.
 * scratch receives the stripped path when the input carried a drive prefix.
 * Returns 0 with *out and *fatvol set (=-1 for non-FAT), or a negative
 * -WC_* error when the drive letter names no mounted volume. */
static int route_path(const char *path, char *scratch, size_t cap,
                      const char **out, int *fatvol)
{
    *fatvol = -1;
    *out = path;
    if (path == NULL) return 0;
    if (path[0] == '/') {
        const struct wc_mount *best = NULL;
        size_t best_len = 0;
        for (int i = 0; i < mount_count(); i++) {
            const struct wc_mount *m = mount_at(i);
            if (m == NULL || m->fat_vol < 0)
                continue;
            size_t ml = strlen(m->path);
            if (strncmp(path, m->path, ml) == 0 &&
                (path[ml] == '\0' || path[ml] == '/') && ml > best_len) {
                best = m;
                best_len = ml;
            }
        }
        if (best != NULL) {
            const char *rest = path + best_len;
            while (*rest == '/')
                rest++;
            size_t n = 0;
            while (rest[n] && n + 1 < cap) {
                scratch[n] = rest[n];
                n++;
            }
            scratch[n] = '\0';
            *out = scratch;
            *fatvol = best->fat_vol;
            return 0;
        }
    }
    char letter;
    const char *rest = NULL;
    if (!volume_is_drive_path(path, &letter, &rest))
        return 0;
    if (letter == 'C') {
        while (*rest == '/' || *rest == '\\') rest++;
        size_t n = 0;
        while (rest[n] && n + 1 < cap) {
            scratch[n] = (rest[n] == '\\') ? '/' : rest[n];
            n++;
        }
        scratch[n] = '\0';
        *out = scratch;
        return 0;
    }
    int fi = fat_by_letter(letter);
    if (fi < 0)
        return WC_ENOENT;
    while (*rest == '/' || *rest == '\\') rest++;
    size_t n = 0;
    while (rest[n] && n + 1 < cap) {
        scratch[n] = (rest[n] == '\\') ? '/' : rest[n];
        n++;
    }
    scratch[n] = '\0';
    *out = scratch;
    *fatvol = fi;
    return 0;
}

/* True when a path sits on a read-only mount (or a read-only FAT volume). */
static int path_readonly(const char *path)
{
    if (path == NULL)
        return 0;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rp = NULL;
    int fv = -1;
    if (route_path(path, scratch, sizeof scratch, &rp, &fv) == 0 && fv >= 0) {
        struct fat_vol *v = fat_volume_at(fv);
        if (v != NULL && v->read_only)
            return 1;
    }
    const struct wc_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < mount_count(); i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL || strcmp(m->path, "/") == 0)
            continue;
        size_t ml = strlen(m->path);
        if (strncmp(path, m->path, ml) == 0 &&
            (path[ml] == '\0' || path[ml] == '/') && ml > best_len) {
            best = m;
            best_len = ml;
        }
    }
    return best != NULL && best->readonly;
}


/* --- ext2 : montages, descripteurs et metadonnees (0.1.928) ------------- */
static const struct wc_mount *ext2_mount_for_path(const char *path,
                                                  const char **rel_out)
{
    if (path == NULL || path[0] != '/')
        return NULL;
    const struct wc_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < mount_count(); i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL || m->ext2 < 0)
            continue;
        size_t ml = strlen(m->path);
        if (ml > best_len && strncmp(path, m->path, ml) == 0 &&
            (path[ml] == '\0' || path[ml] == '/')) {
            best = m;
            best_len = ml;
        }
    }
    if (best == NULL)
        return NULL;
    const char *r = path + best_len;
    while (*r == '/')
        r++;
    if (rel_out != NULL)
        *rel_out = r;
    return best;
}

static struct ext2_fs *ext2_fs_of(const struct wc_mount *m)
{
    return m != NULL && m->ext2 >= 0 ? ext2dev_fs(m->ext2) : NULL;
}

static int64_t ext2_wc_stat(const struct wc_mount *m, uint32_t ino,
                            int nofollow, struct wc_stat *st)
{
    struct ext2_fs *fs = ext2_fs_of(m);
    if (fs == NULL)
        return WC_EINVAL;
    struct ext2_stat es;
    int r = ext2_stat_ino(fs, ino, &es);
    if (r < 0)
        return r;
    memset(st, 0, sizeof *st);
    st->size = es.size;
    st->mode = es.mode;
    st->mtime = es.mtime;
    st->ctime = es.ctime;
    st->atime = es.atime;
    st->uid = es.uid;
    st->gid = es.gid;
    st->ino = es.ino;
    st->nlink = es.links;
    st->blocks = (uint64_t)es.blocks512 * 512ULL;
    uint32_t kind = es.mode & EXT2_S_IFMT;
    if (kind == EXT2_S_IFDIR) {
        st->type = WC_ENTRY_DIR;
        st->size = 0;
    } else if (kind == EXT2_S_IFLNK && nofollow) {
        st->type = WC_ENTRY_LINK;
    } else {
        st->type = 0;
    }
    return 0;
}

static const struct wc_mount *ntfs_mount_for_path(const char *path,
                                                  const char **rel_out)
{
    if (path == NULL || path[0] != '/')
        return NULL;
    const struct wc_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < mount_count(); i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL || m->ntfs == NULL)
            continue;
        size_t ml = strlen(m->path);
        if (ml > best_len && strncmp(path, m->path, ml) == 0 &&
            (path[ml] == '\0' || path[ml] == '/')) {
            best = m;
            best_len = ml;
        }
    }
    if (best == NULL)
        return NULL;
    const char *r = path + best_len;
    while (*r == '/')
        r++;
    if (rel_out != NULL)
        *rel_out = r;
    return best;
}

static void *ntfs_fs_of(const struct wc_mount *m)
{
    return m != NULL ? m->ntfs : NULL;
}

int vfs_ntfs_selftest_big(const char *path)
{
    const struct wc_mount *m = ntfs_mount_for_path(path, NULL);
    if (m == NULL || m->ntfs == NULL) return -1;
    return ntfs_selftest_big(m->ntfs);
}

static int64_t ntfs_wc_stat(const struct wc_mount *m, const char *rel,
                            struct wc_stat *st)
{
    void *h = ntfs_fs_of(m);
    uint64_t rec = 0;
    struct ntfs_stat ns;
    if (h == NULL) return WC_EINVAL;
    if (ntfs_lookup(h, rel ? rel : "", &rec) != 0) return WC_ENOENT;
    if (ntfs_stat_rec(h, rec, &ns) != 0) return -5;
    memset(st, 0, sizeof *st);
    st->size = ns.size;
    st->mtime = ns.mtime;
    st->ctime = ns.ctime;
    st->atime = ns.atime;
    st->mode = ns.is_dir ? 0040755u : 0100644u;
    st->type = ns.is_dir ? WC_ENTRY_DIR : 0;
    st->nlink = 1;
    st->ino = ns.rec;
    st->uid = 0;
    st->gid = 0;
    return 0;
}

static int64_t ntfs_vfs_open_flags(const struct wc_mount *m, const char *rel,
                                   uint64_t flags, const char *full)
{
    void *h = ntfs_fs_of(m);
    if (h == NULL) return WC_EINVAL;
    if ((flags & WC_O_ACCMODE) != WC_O_RDONLY ||
        (flags & (WC_O_CREAT | WC_O_TRUNC | WC_O_APPEND)))
        return WC_EROFS;
    uint64_t rec = 0;
    if (ntfs_lookup(h, rel, &rec) != 0) return WC_ENOENT;
    struct ntfs_stat ns;
    if (ntfs_stat_rec(h, rec, &ns) != 0) return -5;
    int dirflag = (flags & WC_O_DIRECTORY) != 0;
    if (ns.is_dir && !dirflag) return WC_EISDIR;
    if (!ns.is_dir && dirflag) return WC_ENOTDIR;
    struct open_file *f = reserve();
    if (f == NULL) return WC_EMFILE;
    f->refs = 1;
    f->owner = vfs_owner();
    f->tidx = -1;
    f->fat_vol = -1;
    f->ext2 = 0;
    f->ntfs = 1;
    f->ntfs_mnt = h;
    f->ntfs_rec = rec;
    f->isdir = ns.is_dir;
    f->size = ns.size;
    f->offset = 0;
    if (ns.is_dir) {
        size_t dn = strlen(full);
        if (dn >= sizeof f->dir_path) {
            f->used = 0; live--;
            return WC_ENAMETOOLONG;
        }
        memcpy(f->dir_path, full, dn + 1);
        set_open_path(f, full);
        f->inode = inode_get(full, WC_INODE_DIR);
    } else {
        set_open_path(f, full);
        f->inode = inode_get(full, WC_INODE_FILE);
    }
    return (int64_t)(3 + (int)(f - slots));
}

static int64_t ext2_vfs_open_flags(const struct wc_mount *m, const char *rel,
                                   uint64_t flags, const char *full)
{
    struct ext2_fs *fs = ext2_fs_of(m);
    if (fs == NULL)
        return WC_EINVAL;
    const uint64_t mode = flags & WC_O_ACCMODE;
    const int want_write = mode != WC_O_RDONLY;
    const int create = (flags & WC_O_CREAT) != 0;
    const int excl   = (flags & WC_O_EXCL) != 0;
    const int trunc  = (flags & WC_O_TRUNC) != 0;
    const int append = (flags & WC_O_APPEND) != 0;
    const int dirflag = (flags & WC_O_DIRECTORY) != 0;

    uint32_t ino = 0;
    int lr = ext2_lookup(fs, rel, 1, &ino);
    int exists = (lr == 0);
    if (lr < 0 && lr != WC_ENOENT)
        return lr;
    if (exists) {
        struct ext2_stat es;
        int r = ext2_stat_ino(fs, ino, &es);
        if (r < 0)
            return r;
        uint32_t kind = es.mode & EXT2_S_IFMT;
        if (kind == EXT2_S_IFDIR) {
            if (!dirflag)
                return WC_EISDIR;
            if (want_write)
                return WC_EISDIR;
            if (create && excl)
                return WC_EEXIST;
            struct open_file *df = reserve();
            if (df == NULL)
                return WC_EMFILE;
            df->refs = 1;
            df->owner = vfs_owner();
            df->tidx = -1;
            df->gen = 0;
            df->ext2 = 1;
            df->ext2_mnt = m->ext2;
            df->ext2_ino = ino;
            df->isdir = 1;
            df->size = 0;
            size_t dn = strlen(full);
            if (dn >= sizeof df->dir_path) {
                df->used = 0; live--;
                return WC_ENAMETOOLONG;
            }
            memcpy(df->dir_path, full, dn + 1);
            set_open_path(df, full);
            df->inode = inode_get(full, WC_INODE_DIR);
            return (int64_t)(3 + (int)(df - slots));
        }
        if (dirflag)
            return WC_ENOTDIR;
        if (create && excl)
            return WC_EEXIST;
        if (want_write && m->readonly)
            return WC_EROFS;
        if (trunc && want_write) {
            int tr = ext2_truncate(fs, ino, 0);
            if (tr < 0)
                return tr;
        }
    } else {
        if (!create || dirflag)
            return dirflag ? WC_ENOENT : WC_ENOENT;
        if (m->readonly)
            return WC_EROFS;
        uint32_t cuid = 0, cgid = 0;
        vfs_current_ids(&cuid, &cgid);
        struct proc *cp = proc_current_proc();
        uint32_t um = cp ? (cp->umask & 0777u) : 0u;
        int cr = ext2_create(fs, rel, 0666u & ~um, cuid, cgid, &ino);
        if (cr < 0)
            return cr;
    }
    struct open_file *f = reserve();
    if (f == NULL) {
        if (!exists && create)
            (void)ext2_unlink(fs, rel, 0);
        return WC_EMFILE;
    }
    struct ext2_stat es;
    int sr = ext2_stat_ino(fs, ino, &es);
    if (sr < 0) {
        f->used = 0; live--;
        return sr;
    }
    f->refs = 1;
    f->owner = vfs_owner();
    f->data = NULL;
    f->writable = want_write ? (uint8_t *)1 : NULL;
    f->tidx = -1;
    f->gen = 0;
    f->ext2 = 1;
    f->ext2_mnt = m->ext2;
    f->ext2_ino = ino;
    f->size = es.size;
    f->offset = (append && want_write) ? es.size : 0;
    f->append = append && want_write;
    set_open_path(f, full);
    f->inode = inode_get(full, WC_INODE_FILE);
    return (int64_t)(3 + (int)(f - slots));
}

static void fs_type_set(struct wc_statfs *st, const char *type);
static int64_t statfs_ext2_mount(const struct wc_mount *m, struct wc_statfs *st)
{
    struct ext2_fs *fs = ext2_fs_of(m);
    if (fs == NULL)
        return WC_EINVAL;
    struct ext2_info info;
    int r = ext2_statfs(fs, &info);
    if (r < 0)
        return r;
    fs_type_set(st, "ext2");
    st->bsize = info.block_size;
    st->blocks = info.blocks_count;
    st->bfree = info.free_blocks;
    st->bavail = info.free_blocks;
    st->files = info.inodes_count;
    st->ffree = info.free_inodes;
    st->namelen = info.max_name;
    return 0;
}

/* Real runtime mounts: tmpfs bind layers on existing directories.  The
 * kernel mount table drives /proc/mounts and mount(8); unmounting removes
 * every tmpfs entry and link that lived under the mount point. */
int vfs_mount_flags(const char *source, const char *target, const char *fstype,
                    uint64_t quota_bytes, int readonly)
{
    if (source == NULL || target == NULL || fstype == NULL)
        return WC_EINVAL;
    if (unixfs_isdir(target) != 1)
        return WC_ENOENT;
    if (strcmp(target, "/") == 0 || strcmp(target, "/proc") == 0 ||
        strcmp(target, "/sys") == 0 || strcmp(target, "/dev") == 0 ||
        strcmp(target, "/tmp") == 0)
        return WC_EBUSY;
    if (mount_exact(target))
        return WC_EBUSY;
    if (strncmp(source, "/dev/", 5) == 0) {
        int slot = -1, is_part = 0;
        uint32_t start = 0, sectors = 0;
        if (disk_find_dev(source, &slot, &start, &sectors, &is_part) != 0)
            return WC_ENOENT;
        int want_ntfs = (strcmp(fstype, "ntfs") == 0);
        if (want_ntfs || strcmp(fstype, "auto") == 0) {
            void *nh = ntfsdev_mount(slot, start, sectors);
            if (nh != NULL) {
                if (mount_add_ntfs(target, source, nh) != 0) {
                    ntfsdev_umount(nh);
                    return WC_ENOSPC;
                }
                return 0;
            }
            if (want_ntfs)
                return WC_EINVAL;
        }
        int want_ext2 = (strcmp(fstype, "ext2") == 0 ||
                         strcmp(fstype, "ext2fs") == 0 ||
                         strcmp(fstype, "ext3") == 0 ||
                         strcmp(fstype, "ext4") == 0);
        int want_auto = (strcmp(fstype, "auto") == 0);
        if (want_auto) {
            void *nh = ntfsdev_mount(slot, start, sectors);
            if (nh != NULL) {
                if (mount_add_ntfs(target, source, nh) != 0) {
                    ntfsdev_umount(nh);
                    return WC_ENOSPC;
                }
                return 0;
            }
        }
        if (want_ext2 || want_auto) {
            int eh = ext2dev_mount(slot, start, sectors, readonly ? 1 : 0);
            if (eh >= 0) {
                if (mount_add_ext2(target, "ext2", source, readonly ? 1 : 0,
                                   eh) != 0) {
                    ext2dev_umount(eh);
                    return WC_ENOSPC;
                }
                return 0;
            }
            if (want_ext2)
                return eh;
        }
        int fi = -1;
        for (int i = 0; i < fat_volume_count(); i++) {
            struct fat_vol *v = fat_volume_at(i);
            if (v != NULL && v->ata_slot == slot && v->part_lba == start) {
                fi = i;
                break;
            }
        }
        int added = 0;
        if (fi < 0) {
            fi = fat_mount(slot, start, sectors);
            if (fi < 0)
                return WC_EINVAL;
            added = 1;
        }
        struct fat_vol *fv = fat_volume_at(fi);
        if (fv == NULL)
            return WC_EINVAL;
        if (readonly) {
            fv->read_only = 1;
        } else {
            int ro_other = 0;
            for (int i = 0; i < mount_count(); i++) {
                const struct wc_mount *om = mount_at(i);
                if (om != NULL && om->fat_vol == fi && om->readonly)
                    ro_other = 1;
            }
            if (!ro_other)
                fv->read_only = 0;
        }
        char ftype[16];
        int ti = 0;
        const char *ts = fv->type[0] ? fv->type : "fat16";
        while (ts[ti] != '\0' && ti < (int)sizeof ftype - 1) {
            char c = ts[ti];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            ftype[ti] = c;
            ti++;
        }
        ftype[ti] = '\0';
        if (mount_add_fat(target, ftype, source, readonly, fi) != 0)
            return WC_ENOSPC;
        if (added)
            disk_volumes_refresh();
        return 0;
    }
    if (strcmp(fstype, "tmpfs") != 0)
        return WC_EINVAL;
    int sid = tmpfs_store_new(quota_bytes, 0);
    if (sid < 0)
        return sid;
    unsigned slots = 0;
    uint64_t bytes = 0;
    tmpfs_store_info(sid, NULL, NULL, &bytes, &slots);
    if (mount_add_ex(target, "tmpfs", source, readonly, sid, bytes, slots) != 0) {
        tmpfs_store_detach(sid, 1);
        return WC_ENOSPC;
    }
    return 0;
}

int vfs_mount(const char *source, const char *target, const char *fstype,
              uint64_t quota_bytes)
{
    return vfs_mount_flags(source, target, fstype, quota_bytes, 0);
}

int vfs_remount(const char *target, int readonly)
{
    if (target == NULL)
        return WC_EINVAL;
    const struct wc_mount *m = mount_find(target);
    if (m == NULL)
        return WC_EINVAL;
    if (m->fat_vol >= 0) {
        struct fat_vol *fv = fat_volume_at(m->fat_vol);
        if (fv != NULL)
            fv->read_only = readonly ? 1 : 0;
    }
    if (m->ext2 >= 0)
        ext2dev_set_readonly(m->ext2, readonly ? 1 : 0);
    if (mount_set_readonly(target, readonly ? 1 : 0) != 0)
        return WC_EINVAL;
    return 0;
}

int vfs_umount(const char *target, int lazy)
{
    if (target == NULL)
        return WC_EINVAL;
    if (strcmp(target, "/") == 0 || strcmp(target, "/tmp") == 0 ||
        strcmp(target, "/proc") == 0 || strcmp(target, "/sys") == 0 ||
        strcmp(target, "/dev") == 0)
        return WC_EBUSY;
    const struct wc_mount *m = mount_find(target);
    if (m == NULL)
        return WC_EINVAL;
    if (!lazy && proc_any_cwd_under(target))
        return WC_EBUSY;
    if (m->fat_vol >= 0) {
        if (mount_remove(target) != 0)
            return WC_EINVAL;
        return 0;
    }
    if (m->ext2 >= 0) {
        ext2dev_umount(m->ext2);
        if (mount_remove(target) != 0)
            return WC_EINVAL;
        return 0;
    }
    if (m->ntfs != NULL) {
        ntfsdev_umount(m->ntfs);
        if (mount_remove(target) != 0)
            return WC_EINVAL;
        return 0;
    }
    if (m->store < 2)
        return WC_EINVAL;
    int sid = m->store;
    int dr = tmpfs_store_detach(sid, lazy);
    if (dr < 0)
        return dr;
    if (mount_remove(target) != 0)
        return WC_EINVAL;
    return 0;
}

/* --- arret propre : sync de tous les montages et demontage (0.1.932) --- */
int vfs_sync_all(void)
{
    int failed = 0;
    for (int i = 0; i < mount_count(); i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL)
            continue;
        if (m->ext2 >= 0) {
            int r = ext2dev_sync(m->ext2);
            serial_write("power: sync ext2 ");
            serial_write(m->path);
            serial_write(r == 0 ? " ok\n" : " failed\n");
            if (r != 0)
                failed = 1;
        } else if (m->fat_vol >= 0) {
            serial_write("power: sync fat ");
            serial_write(m->path);
            serial_write("\n");
        }
    }
    disk_sync_all();
    return failed ? WC_EINVAL : 0;
}

int vfs_shutdown(void)
{
    char paths[WC_MOUNT_MAX][64];
    int ext2_h[WC_MOUNT_MAX];
    int fat_v[WC_MOUNT_MAX];
    int n = 0;
    for (int i = 0; i < mount_count() && n < WC_MOUNT_MAX; i++) {
        const struct wc_mount *m = mount_at(i);
        if (m == NULL)
            continue;
        if (strcmp(m->path, "/") == 0 || strcmp(m->path, "/tmp") == 0 ||
            strcmp(m->path, "/proc") == 0 || strcmp(m->path, "/sys") == 0 ||
            strcmp(m->path, "/dev") == 0)
            continue;
        if (m->ext2 < 0 && m->fat_vol < 0)
            continue;
        size_t l = strlen(m->path);
        if (l >= sizeof paths[n])
            l = sizeof paths[n] - 1;
        memcpy(paths[n], m->path, l);
        paths[n][l] = '\0';
        ext2_h[n] = m->ext2;
        fat_v[n] = m->fat_vol;
        n++;
    }
    for (int i = 0; i < n; i++) {
        if (ext2_h[i] >= 0) {
            (void)ext2dev_sync(ext2_h[i]);
            ext2dev_umount(ext2_h[i]);
            (void)mount_remove(paths[i]);
            serial_write("power: umount ");
            serial_write(paths[i]);
            serial_write(" ok\n");
        } else if (fat_v[i] >= 0) {
            (void)mount_remove(paths[i]);
            serial_write("power: umount ");
            serial_write(paths[i]);
            serial_write(" ok\n");
        }
    }
    disk_sync_all();
    serial_write("power: umount done\n");
    return 0;
}

void vfs_init(void)
{
    memset(slots, 0, sizeof slots);
    memset(links, 0, sizeof links);
    live = 0;
    mounts_init();
    tmpfs_init();
    mount_add_ex("/", "initrd", "ramdisk", 1, 0, 0, 0);
    mount_add_ex("/tmp", "tmpfs", "ram", 0, 1, 0, 0);
    serial_write("vfs: mounts / (initrd, ro) + /tmp (tmpfs, rw)\n");
    serial_write("vfs: descriptor table live (fd 0/1/2 = console, fd 3+ = "
                 "initrd read-only + tmpfs writable)\n");
    serial_write("tmpfs: writable store live (RAM only, so nothing here "
                 "survives a reboot)\n");
}

/* Descriptor numbers: 0..2 are reserved for the console, so a file starts
 * at 3. That gap is the whole mapping, which is why it is one function —
 * an off-by-one here is a program reading someone else's file. */
static struct open_file *slot_of(int fd)
{
    if (fd < 3 || fd >= 3 + VFS_MAX_OPEN)
        return NULL;
    struct open_file *f = &slots[fd - 3];
    return f->used ? f : NULL;
}

/* A descriptor over a tmpfs file is a *snapshot of a live thing*: the bytes are
 * the pool's, so they cannot move, but the file can grow under us (another
 * process wrote it) and the slot can be recycled (the file was removed and a
 * different one was created in its place). Both are answered here, in one place,
 * so no reader or writer can bypass them: an fd whose file is gone is a bad fd,
 * and an fd whose file grew is a reader that gets the new length. */
static struct open_file *live_file(int fd)
{
    struct open_file *f = slot_of(fd);
    if (f == NULL)
        return NULL;
    if (!f->fat && f->tidx >= 0 && tmpfs_gen(f->tidx) != f->gen)
        return NULL;        /* the file this descriptor was opened on is gone */
    return f;
}

static uint64_t current_size(const struct open_file *f)
{
    if (f->procfs)
        return procfs_size(f->proc_path);
    if (f->fat)
        return f->size;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        struct ext2_stat es;
        if (efs != NULL && ext2_stat_ino(efs, f->ext2_ino, &es) == 0)
            return es.size;
        return f->size;
    }
    return f->tidx >= 0 ? tmpfs_size(f->tidx) : f->size;
}

/* The store's name form for a path, or WC_ENAMETOOLONG / WC_EINVAL. The archive
 * is consulted with the path as given (initrd_find strips the slash itself), so
 * a name that is too long for tmpfs can still be a real file in the tar. */
static int store_name(const char *path, char *out, size_t cap)
{
    return tmpfs_norm(path, out, cap);
}

int64_t vfs_open(const char *path)
{
    return vfs_open_flags(path, WC_O_RDONLY);
}

/* Open a path on a mounted FAT volume. The whole file is loaded into the
 * descriptor's static buffer; writes land there and are written back through
 * fat_write_file() on close. */
static int64_t fat_vfs_open(int fv, const char *rel, uint64_t flags,
                            const char *full)
{
    const uint64_t mode = flags & WC_O_ACCMODE;
    const int want_write = mode != WC_O_RDONLY;
    const int create = (flags & WC_O_CREAT) != 0;
    const int excl   = (flags & WC_O_EXCL) != 0;
    const int trunc  = (flags & WC_O_TRUNC) != 0;
    const int dirflag = (flags & WC_O_DIRECTORY) != 0;

    if (rel[0] == '\0') {
        if (dirflag && !want_write) {
            struct open_file *df = reserve();
            if (df == NULL)
                return WC_EMFILE;
            int dslot = (int)(df - slots);
            df->refs = 1;
            df->owner = vfs_owner();
            df->tidx = -1;
            df->fat_vol = fv;
            df->isdir = 1;
            size_t dn = strlen(full);
            if (dn >= sizeof df->dir_path) {
                df->used = 0; live--;
                return WC_ENAMETOOLONG;
            }
            memcpy(df->dir_path, full, dn + 1);
            set_open_path(df, "/");
            return (int64_t)(3 + dslot);
        }
        return want_write ? WC_EPERM : WC_EINVAL;
    }
    if (strlen(rel) >= VFS_FAT_PATH_MAX)
        return WC_ENAMETOOLONG;

    struct fat_entry e;
    int sr = fat_stat(fv, rel, &e);
    int exists = (sr == FAT_OK);
    if (sr != FAT_OK && sr != FAT_ENOENT)
        return sr;
    if (exists && e.is_dir) {
        if (!dirflag)
            return want_write ? WC_EPERM : WC_EINVAL;
        if (want_write)
            return WC_EISDIR;
        if (create && excl)
            return WC_EEXIST;
        struct open_file *df = reserve();
        if (df == NULL)
            return WC_EMFILE;
        int dslot = (int)(df - slots);
        df->refs = 1;
        df->owner = vfs_owner();
        df->tidx = -1;
        df->fat_vol = fv;
        df->isdir = 1;
        size_t dn = strlen(full);
        if (dn >= sizeof df->dir_path) {
            df->used = 0; live--;
            return WC_ENAMETOOLONG;
        }
        memcpy(df->dir_path, full, dn + 1);
        set_open_path(df, rel);
        df->inode = inode_get(rel, WC_INODE_FILE);
        return (int64_t)(3 + dslot);
    }
    if (dirflag)
        return WC_ENOTDIR;

    struct open_file *f = reserve();
    if (f == NULL)
        return WC_EMFILE;
    int slot_i = (int)(f - slots);
    uint8_t *buf = fat_bufs[slot_i];
    memset(f, 0, sizeof *f);
    f->used = 1;
    f->refs = 1;
    f->owner = vfs_owner();

    uint64_t size = exists ? e.size : 0;
    if (size > VFS_FAT_FILE_MAX) {
        f->used = 0; live--;
        return WC_ENOSPC;
    }
    if (!exists) {
        if (!create) {
            f->used = 0; live--;
            return WC_ENOENT;
        }
        int wr = fat_write_file(fv, rel, "", 0);
        if (wr != FAT_OK) {
            f->used = 0; live--;
            return wr;
        }
        size = 0;
    } else if (create && excl) {
        f->used = 0; live--;
        return WC_EEXIST;
    }

    f->fat = 1;
    f->fat_vol = fv;
    f->fat_dirty = want_write && (trunc || !exists) ? 1 : 0;
    memcpy(f->fat_path, rel, strlen(rel) + 1);
    set_open_path(f, rel);
    f->inode = inode_get(rel, WC_INODE_FILE);
    f->data = buf;
    f->writable = want_write ? buf : NULL;
    f->tidx = -1;
    f->gen = 0;
    f->offset = 0;
    if (exists && !trunc) {
        uint32_t got = 0;
        int rr = fat_read_file(fv, rel, buf, VFS_FAT_FILE_MAX, &got);
        if (rr < 0) {
            f->used = 0; live--;
            return rr;
        }
        size = got;
        if (want_write)
            f->fat_dirty = 0;   /* unchanged until a write arrives */
    }
    f->size = size;
    return (int64_t)(3 + slot_i);
}

/* One free descriptor, or -WC_EMFILE. Its own function because both stores need
 * it and a slot left half-initialised is a descriptor that points at nothing. */
static struct open_file *reserve(void)
{
    uint64_t irqf;
    spin_lock_irqsave(&vfs_lock, &irqf);
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (slots[i].used)
            continue;
        memset(&slots[i], 0, sizeof slots[i]);
        slots[i].used = 1;
        live++;
        spin_unlock_irqrestore(&vfs_lock, irqf);
        return &slots[i];
    }
    spin_unlock_irqrestore(&vfs_lock, irqf);
    return NULL;
}

/* Check write/execute permission on the parent directory of a normalised
 * tmpfs name ("tmp/ro/file" -> parent "tmp/ro").  Root has no parent entry to
 * check; standard/archive directories keep their historical writable-overlay
 * behaviour.  FAT has no POSIX permission bits and is not routed here. */
static int64_t vfs_parent_perm(const char *name, int need)
{
    int cut = -1;
    for (int i = 0; name[i] != '\0'; i++)
        if (name[i] == '/') cut = i;
    if (cut <= 0)
        return 0;
    if (cut >= TMPFS_NAME_MAX)
        return WC_ENAMETOOLONG;
    char parent[TMPFS_NAME_MAX];
    for (int i = 0; i < cut; i++) parent[i] = name[i];
    parent[cut] = '\0';
    int pidx = tmpfs_lookup(parent);
    if (pidx >= 0) {
        if (tmpfs_isdir(parent) != 1)
            return WC_ENOTDIR;
        uint32_t cuid = 0, cgid = 0;
        vfs_current_ids(&cuid, &cgid);
        if (!perm_check(tmpfs_mode(pidx), tmpfs_uid(pidx), tmpfs_gid(pidx),
                        cuid, cgid, need))
            return WC_EACCES;
        return 0;
    }
    /* /tmp is the shared sticky directory: mode 1777 owned by root.  Now
     * that tmpfs does not carry a "tmp" entry, its mode is applied here. */
    if (strcmp(parent, "tmp") == 0) {
        uint32_t cuid = 0, cgid = 0;
        vfs_current_ids(&cuid, &cgid);
        if (!perm_check(041777u, 0, 0, cuid, cgid, need))
            return WC_EACCES;
        return 0;
    }
    char slash_parent[TMPFS_NAME_MAX + 2];
    slash_parent[0] = '/';
    for (int i = 0; i <= cut; i++) slash_parent[i + 1] = parent[i];
    if (unixfs_is_std_dir(slash_parent))
        return 0;
    int d = unixfs_isdir(slash_parent);
    if (d == 1)
        return 0;
    if (d == 0)
        return WC_ENOTDIR;
    return WC_ENOENT;
}

/* Sticky-bit removal rule for names in tmpfs or in /tmp.  A missing child
 * is allowed (creation); an existing child is checked against the owner of
 * the sticky directory and the owner of the entry itself. */
static int64_t vfs_sticky_check(const char *name)
{
    int cut = -1;
    for (int i = 0; name[i] != '\0'; i++)
        if (name[i] == '/')
            cut = i;
    if (cut <= 0 || cut >= TMPFS_NAME_MAX)
        return 0;
    char parent[TMPFS_NAME_MAX];
    for (int i = 0; i < cut; i++)
        parent[i] = name[i];
    parent[cut] = '\0';
    uint32_t pmode = 0, puid = 0;
    int pidx = tmpfs_lookup(parent);
    if (pidx >= 0) {
        pmode = tmpfs_mode(pidx);
        puid = tmpfs_uid(pidx);
    } else if (strcmp(parent, "tmp") == 0) {
        pmode = 041777u;
        puid = 0;
    } else {
        return 0;
    }
    if ((pmode & 01000u) == 0)
        return 0;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    if (perm_sticky_ok(pmode, puid, 0, cuid, 0))
        return 0;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return 0;
    if (perm_sticky_ok(pmode, puid, tmpfs_uid(idx), cuid, 1))
        return 0;
    return WC_EACCES;
}

int64_t vfs_open_flags(const char *path, uint64_t flags)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;

    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    char full_path[512];
    size_t fp = 0;
    while (path[fp] != '\0' && fp + 1 < sizeof full_path) {
        full_path[fp] = path[fp];
        fp++;
    }
    full_path[fp] = '\0';
    {
        const char *erel = NULL;
        const struct wc_mount *nm = ntfs_mount_for_path(path, &erel);
        if (nm != NULL)
            return ntfs_vfs_open_flags(nm, erel, flags, full_path);
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL)
            return ext2_vfs_open_flags(em, erel, flags, full_path);
    }
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0)
        return rr;
    if (fatvol >= 0) {
        struct fat_vol *fv = fat_volume_at(fatvol);
        if (fv != NULL && fv->read_only &&
            (flags & WC_O_ACCMODE) != WC_O_RDONLY)
            return WC_EROFS;
        return fat_vfs_open(fatvol, rpath, flags, full_path);
    }
    if (path_readonly(full_path) &&
        (flags & WC_O_ACCMODE) != WC_O_RDONLY)
        return WC_EROFS;
    path = rpath;
    if (path[0] == '\0')
        return WC_EINVAL;
    char lpath[512];
    int lr = vfs_resolve_links(path, lpath, sizeof lpath, 1);
    if (lr < 0)
        return lr;
    path = lpath;

    const uint64_t mode = flags & WC_O_ACCMODE;
    const int want_write = mode != WC_O_RDONLY;
    const int create = (flags & WC_O_CREAT) != 0;
    const int excl   = (flags & WC_O_EXCL) != 0;
    const int trunc  = (flags & WC_O_TRUNC) != 0;
    const int append = (flags & WC_O_APPEND) != 0;

    /* devtmpfs nodes: character devices and raw block devices. */
    {
        struct devfs_node dn;
        if (devfs_find(path, &dn)) {
            if (create && excl)
                return WC_EEXIST;
            if (unixfs_isdir(path) == 1)
                return WC_EISDIR;
            struct open_file *f = reserve();
            if (f == NULL)
                return WC_EMFILE;
            f->refs = 1;
            f->owner = vfs_owner();
            f->data = NULL;
            f->writable = NULL;
            f->tidx = -1;
            f->gen = 0;
            f->size = 0;
            f->offset = 0;
            f->fat = 0;
            f->fat_dirty = 0;
            f->procfs = 0;
            f->dev = 0;
            f->blk = 0;
            f->append = 0;
            if (dn.type == DEVFS_TYPE_BLOCK) {
                if (want_write && (flags & WC_O_TRUNC))
                    return WC_EINVAL;
                f->blk = 1;
                f->blk_slot = dn.disk_slot;
                f->blk_start = dn.part_start;
                f->blk_sectors = dn.part_sectors;
                f->size = (uint64_t)dn.part_sectors * 512ULL;
                f->writable = want_write ? (uint8_t *)1 : NULL;
            } else {
                f->dev = dn.kind;
                if (f->dev == DEVFS_KIND_NONE)
                    f->dev = DEVFS_KIND_GENERIC;
                if (want_write)
                    f->writable = (uint8_t *)1;
            }
            set_open_path(f, path);
            f->inode = inode_get(path, WC_INODE_VIRT);
            return (int64_t)(3 + (int)(f - slots));
        }
    }

    /* Virtual /proc and /sys files: generated on demand; a few /sys knobs
     * accept writes. */
    if (procfs_exists(path)) {
        if (want_write && !procfs_writable(path))
            return WC_EPERM;
        if (create && excl)
            return WC_EEXIST;
        if (procfs_isdir(path))
            return WC_EISDIR;
        struct open_file *f = reserve();
        if (f == NULL)
            return WC_EMFILE;
        f->refs = 1;
        f->owner = vfs_owner();
        f->procfs = 1;
        f->tidx = -1;
        f->size = procfs_size(path);
        size_t pl = strlen(path);
        if (pl >= sizeof f->proc_path)
            pl = sizeof f->proc_path - 1;
        memcpy(f->proc_path, path, pl);
        f->proc_path[pl] = '\0';
        set_open_path(f, path);
        f->inode = inode_get(path, WC_INODE_VIRT);
        return (int64_t)(3 + (int)(f - slots));
    }

    /* A directory is never a byte stream; with WC_O_DIRECTORY it becomes a
     * descriptor usable as the dirfd of the *at calls (0.1.791). */
    if (unixfs_isdir(path) == 1) {
        if (!(flags & WC_O_DIRECTORY))
            return WC_EISDIR;
        if (want_write)
            return WC_EISDIR;
        if (create && excl)
            return WC_EEXIST;
        struct open_file *f = reserve();
        if (f == NULL)
            return WC_EMFILE;
        f->refs = 1;
        f->owner = vfs_owner();
        f->tidx = -1;
        f->fat_vol = -1;
        f->isdir = 1;
        size_t dn = strlen(path);
        if (dn >= sizeof f->dir_path) {
            f->used = 0; live--;
            return WC_ENAMETOOLONG;
        }
        memcpy(f->dir_path, path, dn + 1);
        set_open_path(f, path);
        f->inode = inode_get(path, WC_INODE_FILE);
        return (int64_t)(3 + (int)(f - slots));
    }

    char name[TMPFS_NAME_MAX];
    const struct initrd_file *file = initrd_find(path);

    /* The archive wins every time, which is the property that matters: a
     * program cannot shadow /bin/ls by saving a file under that name, because
     * the name never gets as far as the writable store. */
    if (file != NULL) {
        if (flags & WC_O_DIRECTORY)
            return WC_ENOTDIR;
        if (create && excl)
            return WC_EEXIST;     /* Linux answers this way whatever the fd
                                   * would have been opened for */
        if (want_write)
            return WC_EPERM;      /* a boot archive is not a disk; saying so
                                   * beats handing back a descriptor that cannot
                                   * do the one thing it was opened for */
        struct open_file *f = reserve();
        if (f == NULL)
            return WC_EMFILE;
        f->refs     = 1;
        f->owner    = vfs_owner();
        f->data     = file->data;
        f->writable = NULL;
        f->tidx     = -1;
        f->gen      = 0;
        f->size     = file->size;
        f->offset   = 0;
        set_open_path(f, path);
        f->inode    = inode_get(path, WC_INODE_FILE);
        return (int64_t)(3 + (int)(f - slots));
    }

    /* Nothing in the tar: the writable store is the only place left, and it
     * keeps its own rules about what a name may be. */
    int norm = store_name(path, name, sizeof name);
    if (norm != 0)
        return norm;

    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    int idx = tmpfs_lookup(name);
    int made_it = 0;
    if (idx >= 0 && tmpfs_isdir(name) == 1) {
        if (!(flags & WC_O_DIRECTORY))
            return WC_EISDIR;
        if (want_write)
            return WC_EISDIR;
        if (create && excl)
            return WC_EEXIST;
        struct open_file *f = reserve();
        if (f == NULL)
            return WC_EMFILE;
        f->refs = 1;
        f->owner = vfs_owner();
        f->tidx = -1;
        f->fat_vol = -1;
        f->isdir = 1;
        size_t dn = strlen(path);
        if (dn >= sizeof f->dir_path) {
            f->used = 0; live--;
            return WC_ENAMETOOLONG;
        }
        memcpy(f->dir_path, path, dn + 1);
        set_open_path(f, path);
        f->inode = inode_get(path, WC_INODE_FILE);
        return (int64_t)(3 + (int)(f - slots));
    }
    if (flags & WC_O_DIRECTORY)
        return WC_ENOTDIR;
    if (idx < 0) {
        if (!create)
            return WC_ENOENT;
        int64_t pe = vfs_parent_perm(name, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
        idx = tmpfs_create(name);
        if (idx < 0)
            return idx;           /* WC_ENOSPC or WC_EINVAL */
        made_it = 1;
    } else if (create && excl) {
        return WC_EEXIST;         /* O_EXCL only means something next to O_CREAT,
                                   * and this is the case it exists for */
    }
    if (made_it) {
        /* A new file belongs to its creator, with the process umask applied
         * to the default 0666. */
        struct proc *cp = proc_current_proc();
        uint32_t um = cp ? (cp->umask & 0777u) : 0u;
        tmpfs_set_uidgid(idx, cuid, cgid);
        tmpfs_set_mode(idx, 0100666u & ~um);
    } else {
        /* Owner / group / other check on the low nine bits; root bypasses. */
        int need = mode == WC_O_RDONLY ? PERM_R
                 : mode == WC_O_WRONLY ? PERM_W
                 : (PERM_R | PERM_W);
        if (!perm_check(tmpfs_mode(idx), tmpfs_uid(idx), tmpfs_gid(idx),
                        cuid, cgid, need))
            return WC_EACCES;
    }
    if (want_write && tmpfs_readonly(idx))
        return WC_EPERM;          /* attribute Lecture seule */
    if (trunc && want_write && idx >= 0)
        tmpfs_truncate(idx);
    /* O_TRUNC on a read-only open is ignored rather than obeyed. A flag that
     * destroyed a file the caller could not write to would be data loss with
     * a permission error stapled on the front of it. */

    struct open_file *f = reserve();
    if (f == NULL) {
        /* No descriptor: undo the creation this call just did, so a failed open
         * never leaves a file behind. A program that retries after an EMFILE
         * would otherwise find an empty note where it expected to make one, and
         * "open failed" that changed the filesystem is not a failed open. */
        if (made_it)
            tmpfs_remove(name);
        return WC_EMFILE;
    }
    f->refs     = 1;
    f->owner    = vfs_owner();
    /* Since 0.1.721 tmpfs bytes are block-backed and copied in/out through
     * tmpfs_read/tmpfs_write; writable stays non-NULL as the "opened for
     * writing" marker (fat files use it as a real buffer). */
    f->data     = NULL;
    f->writable = want_write ? (uint8_t *)1 : NULL;
    f->tidx     = idx;
    f->gen      = tmpfs_gen(idx);
    f->store    = tmpfs_store_of(name);
    tmpfs_store_ref(f->store);
    f->size     = tmpfs_size(idx);
    f->append   = append && want_write;
    f->offset   = f->append ? current_size(f) : 0;
    set_open_path(f, path);
    f->inode    = inode_get(path, WC_INODE_FILE);
    return (int64_t)(3 + (int)(f - slots));
}

int64_t vfs_pread(int fd, void *buf, uint64_t len, uint64_t off)
{
    const struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->isdir)
        return WC_EISDIR;
    if (buf == NULL)
        return WC_EFAULT;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL)
            return WC_EBADF;
        return ext2_read(efs, f->ext2_ino, off, buf, len);
    }
    if (f->ntfs) {
        if (f->ntfs_mnt == NULL)
            return WC_EBADF;
        return ntfs_read_rec(f->ntfs_mnt, f->ntfs_rec, off, buf, len);
    }

    /* A read past the end is 0 bytes, not an error: that is how a caller
     * loop finds EOF without special-casing the last chunk. */
    if (f->procfs)
        return procfs_read(f->proc_path, off, buf, len);
    if (f->blk) {
        uint64_t total = (uint64_t)f->blk_sectors * 512ULL;
        if (off >= total)
            return 0;
        uint64_t n = len;
        if (n > total - off)
            n = total - off;
        uint8_t sec[512];
        uint64_t done = 0;
        while (done < n) {
            uint64_t pos = off + done;
            uint64_t lba = (uint64_t)f->blk_start + pos / 512ULL;
            uint32_t insec = (uint32_t)(pos % 512ULL);
            uint32_t chunk = 512u - insec;
            if (chunk > n - done)
                chunk = (uint32_t)(n - done);
            if (ata_dev_read(f->blk_slot, lba, 1, sec) != 0)
                return done > 0 ? (int64_t)done : WC_EINVAL;
            memcpy((uint8_t *)buf + done, sec + insec, chunk);
            done += chunk;
        }
        return (int64_t)done;
    }
    if (f->dev) {
        if (f->dev == DEVFS_KIND_NULL)
            return 0;                        /* /dev/null */
        if (f->dev == DEVFS_KIND_RANDOM || f->dev == DEVFS_KIND_URANDOM) {
            static uint64_t rng = 0x9e3779b97f4a7c15ULL;
            unsigned char *d = (unsigned char *)buf;
            rng ^= (uint64_t)vfs_owner() * 0x2545F4914F6CDD1DULL +
                   (uint64_t)len + (uint64_t)off + 0x9e3779b9ULL;
            for (uint64_t i = 0; i < len; i++) {
                if ((i & 7u) == 0) {
                    rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
                }
                d[i] = (unsigned char)((rng >> ((i & 7u) * 8)) & 0xFFu);
            }
            return (int64_t)len;
        }
        if (f->dev == DEVFS_KIND_TTY) {
            /* No scheduler-driven tty queue here: an idle tty read reports
             * end-of-file until the interactive shell attaches stdin. */
            return 0;
        }
        memset(buf, 0, (size_t)len);         /* /dev/zero and /dev/full */
        return (int64_t)len;
    }
    if (f->tidx >= 0 && tmpfs_gen(f->tidx) == f->gen)
        tmpfs_touch_atime(f->tidx);
    const uint64_t size = current_size(f);
    if (off >= size)
        return 0;
    uint64_t avail = size - off;
    uint64_t n = len < avail ? len : avail;
    if (n > 0) {
        if (f->tidx >= 0) {
            int64_t got = tmpfs_read(f->tidx, off, buf, n);
            return got < 0 ? got : got;
        }
        memcpy(buf, f->data + off, (size_t)n);
    }
    return (int64_t)n;
}

int64_t vfs_read(int fd, void *buf, uint64_t len)
{
    if (fd == STDIN_FILENO)
        return WC_ENOSYS;     /* read(0) is the scheduler's now (see syscall.c);
                               * this stays for a caller outside a process, where
                               * there is no slot to put to sleep and a 0 would
                               * look exactly like end-of-file */

    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;

    int64_t n = vfs_pread(fd, buf, len, f->offset);
    if (n > 0)
        f->offset += (uint64_t)n;
    return n;
}

/* Both consoles, always: serial is what CI and the smoke tests read, the
 * screen is what a human sitting at the machine reads. Which screen depends
 * on the phase: once the desktop is up, the terminal window is the only
 * surface a user can see (0xB8000 is behind a linear framebuffer), so the
 * shell registers a sink and program output lands in its scrollback. The
 * serial port never stops receiving anything, or every CI grep would depend
 * on a window manager that has nothing to do with files. */
/* The serial log gets the text a program writes, not the RGB24 payload of
 * its picture records: a 25 fps video would otherwise pour megabytes of raw
 * pixels into the log and slow the UART path down. This stateful filter
 * recognises RS 'R' + four hex digits (small pictures) and RS 'S' + eight hex
 * digits (the 640x480 window rasters, including the browser's 612x368 page
 * frames), and RS 'P' + sixteen hex digits (a picture patch: x, y, w, h) and
 * drops the W*H*3 bytes that follow, while the console sink still receives
 * every original byte. */
static int ser_stage, ser_hdrn, ser_rem, ser_kind;
static unsigned char ser_hex[16];

static void serial_filtered(const char *buf, size_t len)
{
    char out[256];
    size_t on = 0;
    for (size_t i = 0; i < len; i++) {
        /* Payload of a picture record: drop it in one jump instead of
         * stepping on every RGB byte. A 25 fps player writes megabytes of
         * pixels per second and the per-byte walk cost more than the decode
         * itself, all of it charged to the process that called write(). */
        if (ser_stage == 3) {
            size_t left = len - i;
            size_t skip = (size_t)ser_rem < left ? (size_t)ser_rem : left;
            ser_rem -= (int)skip;
            i += skip;
            if (ser_rem <= 0) ser_stage = 0;
            if (i >= len) break;
            i--;                       /* the loop's ++ consumes the next byte */
            continue;
        }
        unsigned char c = (unsigned char)buf[i];
        if (ser_stage == 0) {
            if (c == 0x1E) ser_stage = 1;
            else out[on++] = (char)c;
        } else if (ser_stage == 1) {
            if (c == 'R' || c == 'S' || c == 'P') { ser_kind = c; ser_stage = 2; ser_hdrn = 0; }
            else if (c == 0x1E) { /* stay */ }
            else { ser_stage = 0; out[on++] = (char)c; }
        } else if (ser_stage == 2) {
            int v = -1;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            if (v < 0) { ser_stage = 0; continue; }
            ser_hex[ser_hdrn++] = (unsigned char)v;
            int want = ser_kind == 'R' ? 4 : (ser_kind == 'P' ? 16 : 8);
            if (ser_hdrn == want) {
                int w, h, okmax;
                if (ser_kind == 'R') {
                    w = ser_hex[0] * 16 + ser_hex[1];
                    h = ser_hex[2] * 16 + ser_hex[3];
                    okmax = w <= 192 && h <= 128;
                } else if (ser_kind == 'P') {
                    w = (ser_hex[8] << 12) | (ser_hex[9] << 8) |
                        (ser_hex[10] << 4) | ser_hex[11];
                    h = (ser_hex[12] << 12) | (ser_hex[13] << 8) |
                        (ser_hex[14] << 4) | ser_hex[15];
                    okmax = w <= 640 && h <= 480;
                } else {
                    w = (ser_hex[0] << 12) | (ser_hex[1] << 8) |
                        (ser_hex[2] << 4) | ser_hex[3];
                    h = (ser_hex[4] << 12) | (ser_hex[5] << 8) |
                        (ser_hex[6] << 4) | ser_hex[7];
                    okmax = w <= 640 && h <= 480;
                }
                if (w > 0 && h > 0 && okmax) {
                    ser_rem = w * h * 3;
                    ser_stage = 3;
                } else {
                    ser_stage = 0;
                }
            }
        }
        if (on >= sizeof out - 1) {
            serial_write_len(out, on);
            on = 0;
        }
    }
    if (on > 0)
        serial_write_len(out, on);
}

static void console_write(int fd, const void *buf, uint64_t len)
{
    serial_filtered((const char *)buf, (size_t)len);
    if (console_sink != NULL) {
        /* The descriptor travels with the bytes since v0.1.64: fd 1 and fd 2
         * are two streams now, and only the sink can decide where each one
         * belongs. Before this the sink could not tell them apart, which is
         * why `2>` could only be refused. */
        console_sink(fd, (const char *)buf, len);
        return;
    }
    if (vga_available())
        kprint_len((const char *)buf, (size_t)len);
}

void vfs_set_console_sink(vfs_sink_fn fn)
{
    console_sink = fn;
}

/* The path answer the shell wants before it tries to run something. Held to
 * the rule at the top of this file: the shell asks, it does not keep a
 * pointer into the archive. Both stores are asked, in open()'s order, so a
 * saved file is as real to a lookup as a packaged one. */
int vfs_writable(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    if (ntfs_mount_for_path(path, NULL) != NULL)
        return 0;
    if (ext2_mount_for_path(path, NULL) != NULL)
        return 1;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0)
        return 1;
    return initrd_find(rpath) == NULL;
}

int vfs_exists(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL) return 0;
            return ext2_lookup(efs, erel, 1, &ino) == 0 ? 1 : 0;
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0) {
        struct fat_entry e;
        return fat_stat(fatvol, rpath, &e) == FAT_OK ? 1 : 0;
    }
    if (link_find(rpath) >= 0)
        return 1;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    return unixfs_exists(rpath);
}

/* One entry of the file layer by position. The writable store comes first and
 * the archive is shifted by however many files the store holds, so a caller loop
 * sees one filesystem instead of two halves. The offset is read once, here: an
 * enumeration that a concurrent save interrupts may show a file twice or skip
 * one, which is what getdents does on a real machine and is stated rather than
 * hidden. Names longer than WC_NAME_MAX are truncated rather than refused: a
 * 100-byte name is legal in a tar and `ls` showing the first 63 characters of it
 * beats failing the whole listing over cosmetics. */
uint64_t vfs_mtime(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            struct ext2_stat es;
            if (efs != NULL && ext2_lookup(efs, erel, 1, &ino) == 0 &&
                ext2_stat_ino(efs, ino, &es) == 0)
                return es.mtime;
            return 0;
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0)
        return 0;
    const struct initrd_file *f = initrd_find(rpath);
    if (f)
        return f->mtime;
    char name[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, name, sizeof name) != 0)
        return 0;
    int idx = tmpfs_lookup(name);
    return idx >= 0 ? tmpfs_mtime(idx) : 0;
}

uint32_t vfs_mtime_sub(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0)
        return 0;
    char name[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, name, sizeof name) != 0)
        return 0;
    int idx = tmpfs_lookup(name);
    return idx >= 0 ? tmpfs_mtime_sub(idx) : 0;
}

uint32_t vfs_mtime_seq(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0)
        return 0;
    char name[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, name, sizeof name) != 0)
        return 0;
    int idx = tmpfs_lookup(name);
    return idx >= 0 ? tmpfs_mtime_seq(idx) : 0;
}

uint64_t vfs_ctime(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            struct ext2_stat es;
            if (efs != NULL && ext2_lookup(efs, erel, 1, &ino) == 0 &&
                ext2_stat_ino(efs, ino, &es) == 0)
                return es.ctime;
            return 0;
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0)
        return 0;
    const struct initrd_file *f = initrd_find(rpath);
    if (f)
        return f->mtime;
    char name[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, name, sizeof name) != 0)
        return 0;
    int idx = tmpfs_lookup(name);
    return idx >= 0 ? tmpfs_ctime(idx) : 0;
}

int64_t vfs_set_ctime(const char *path, uint64_t ctime)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0)
        return 0;
    if (initrd_find(rpath) != NULL)
        return WC_EPERM;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return WC_ENOENT;
    tmpfs_set_ctime(idx, ctime);
    return 0;
}

int64_t vfs_set_mtime(const char *path, uint64_t mtime)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0)
        return 0;              /* FAT entries keep their own date fields */
    if (initrd_find(rpath) != NULL)
        return WC_EPERM;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return WC_ENOENT;
    tmpfs_set_mtime(idx, mtime);
    return 0;
}

int64_t vfs_set_hidden(const char *path, int hidden)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0)
        return WC_EPERM;
    if (initrd_find(rpath) != NULL)
        return WC_EPERM;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return WC_ENOENT;
    tmpfs_set_hidden(idx, hidden);
    return 0;
}

static int vfs_tmpfs_attr_idx(const char *path)
{
    if (path == NULL || path[0] == '\0') return -1;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0) return -1;
    if (fatvol >= 0 || initrd_find(rpath) != NULL) return -1;
    char name[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, name, sizeof name) != 0) return -1;
    return tmpfs_lookup(name);
}

int vfs_is_hidden(const char *path)
{
    int idx = vfs_tmpfs_attr_idx(path);
    return idx >= 0 ? tmpfs_hidden(idx) : 0;
}

int vfs_is_readonly(const char *path)
{
    int idx = vfs_tmpfs_attr_idx(path);
    return idx >= 0 ? tmpfs_readonly(idx) : 0;
}

int64_t vfs_set_readonly(const char *path, int readonly)
{
    int idx = vfs_tmpfs_attr_idx(path);
    if (idx < 0) return WC_EPERM;
    tmpfs_set_readonly(idx, readonly);
    return 0;
}

int vfs_is_system(const char *path)
{
    int idx = vfs_tmpfs_attr_idx(path);
    return idx >= 0 ? tmpfs_system(idx) : 0;
}

int64_t vfs_set_system(const char *path, int system)
{
    int idx = vfs_tmpfs_attr_idx(path);
    if (idx < 0) return WC_EPERM;
    tmpfs_set_system(idx, system);
    return 0;
}

int vfs_is_archive(const char *path)
{
    int idx = vfs_tmpfs_attr_idx(path);
    return idx >= 0 ? tmpfs_archive(idx) : 0;
}

int64_t vfs_set_archive(const char *path, int archive)
{
    int idx = vfs_tmpfs_attr_idx(path);
    if (idx < 0) return WC_EPERM;
    tmpfs_set_archive(idx, archive);
    return 0;
}

static void vfs_current_ids(uint32_t *uid, uint32_t *gid)
{
    struct proc *p = proc_current_proc();
    if (p != NULL) {
        *uid = p->uid;
        *gid = p->gid;
        return;
    }
    /* Shell built-ins and desktop apps run on the idle loop, without a
     * current process. They act as the signed-in session account, not root,
     * so a shell redirect or a file saved by a desktop app belongs to the
     * user who created it. */
    proc_session_ids(uid, gid);
}

int64_t vfs_truncate(const char *path, uint64_t len)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    if (path_readonly(path))
        return WC_EROFS;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL) return WC_EINVAL;
            if (erel[0] == '\0') return WC_EISDIR;
            int lr = ext2_lookup(efs, erel, 1, &ino);
            if (lr < 0) return lr;
            return ext2_truncate(efs, ino, len);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0 || initrd_find(rpath) != NULL)
        return WC_EPERM;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0) return WC_ENOENT;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    if (tmpfs_readonly(idx))
        return WC_EPERM;
    if (!perm_check(tmpfs_mode(idx), tmpfs_uid(idx), tmpfs_gid(idx),
                    cuid, cgid, PERM_W))
        return WC_EACCES;
    return tmpfs_resize(idx, len);
}

/* v0.1.677: truncate an open descriptor, the operation behind Win32
 * SetEndOfFile. Only tmpfs files can shrink or grow; archives are read-only. */
int64_t vfs_ftruncate(int fd, uint64_t len)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->ext2) {
        if (f->writable == NULL)
            return WC_EBADF;
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL)
            return WC_EBADF;
        int64_t er = ext2_truncate(efs, f->ext2_ino, len);
        if (er == 0 && f->offset > len)
            f->offset = len;
        return er;
    }
    if (f->tidx < 0 || f->fat || f->procfs || f->dev)
        return WC_EPERM;
    if (f->writable == NULL)
        return WC_EBADF;
    int64_t r = tmpfs_resize_fd(f->tidx, len);
    if (r == 0) {
        if (f->size > len)
            f->size = len;
        if (f->offset > len)
            f->offset = len;
    }
    return r;
}

int64_t vfs_dirent(uint64_t index, struct wc_dirent *out)
{
    if (out == NULL)
        return WC_EINVAL;

    const unsigned store = tmpfs_count();
    if (index < store)
        return tmpfs_dirent(index, out);

    const struct initrd_file *f = initrd_at((unsigned)(index - store));
    if (f == NULL)
        return WC_ENOENT;

    memset(out, 0, sizeof *out);
    size_t l = strlen(f->name);
    if (l > WC_NAME_MAX - 1)
        l = WC_NAME_MAX - 1;
    memcpy(out->name, f->name, l);
    out->name[l] = '\0';
    out->namelen = l;
    out->size = f->size;
    return 0;
}

int64_t vfs_write(int fd, const void *buf, uint64_t len)
{
    if (fd == STDOUT_FILENO || fd == STDERR_FILENO) {
        if (buf == NULL)
            return WC_EFAULT;
        console_write(fd, buf, len);
        return (int64_t)len;
    }

    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->isdir)
        return WC_EISDIR;
    if (buf == NULL)
        return WC_EFAULT;
    if (f->procfs) {
        if (!procfs_writable(f->proc_path))
            return WC_EBADF;
        int64_t wr = procfs_write(f->proc_path, buf, len);
        if (wr > 0)
            f->offset += (uint64_t)wr;
        return wr;
    }
    if (f->dev) {
        if (f->dev == DEVFS_KIND_FULL)
            return WC_ENOSPC;                /* /dev/full */
        if (f->dev == DEVFS_KIND_TTY) {
            console_write(fd, buf, len);
            return (int64_t)len;
        }
        if (f->writable == NULL)
            return WC_EBADF;
        return (int64_t)len;                 /* discarded */
    }
    if (f->blk) {
        if (f->writable == NULL)
            return WC_EBADF;
        uint64_t total = (uint64_t)f->blk_sectors * 512ULL;
        if (f->offset >= total)
            return WC_ENOSPC;
        uint64_t n = len;
        if (n > total - f->offset)
            n = total - f->offset;
        uint8_t sec[512];
        static uint8_t blkbuf[8192];
        uint64_t done = 0;
        while (done < n) {
            uint64_t pos = f->offset + done;
            uint64_t lba = (uint64_t)f->blk_start + pos / 512ULL;
            uint32_t insec = (uint32_t)(pos % 512ULL);
            if (insec == 0 && n - done >= 512) {
                uint32_t ns = (uint32_t)((n - done) / 512ULL);
                if (ns > 16)
                    ns = 16;
                memcpy(blkbuf, (const uint8_t *)buf + done, (size_t)ns * 512);
                if (ata_dev_write(f->blk_slot, lba, ns, blkbuf) != 0)
                    return done > 0 ? (int64_t)done : WC_EINVAL;
                done += (uint64_t)ns * 512;
                continue;
            }
            uint32_t chunk = 512u - insec;
            if (chunk > n - done)
                chunk = (uint32_t)(n - done);
            if (ata_dev_read(f->blk_slot, lba, 1, sec) != 0)
                return done > 0 ? (int64_t)done : WC_EINVAL;
            memcpy(sec + insec, (const uint8_t *)buf + done, chunk);
            if (ata_dev_write(f->blk_slot, lba, 1, sec) != 0)
                return done > 0 ? (int64_t)done : WC_EINVAL;
            done += chunk;
        }
        f->offset += n;
        return (int64_t)n;
    }
    if (f->ext2) {
        if (f->writable == NULL)
            return WC_EBADF;
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL)
            return WC_EBADF;
        if (f->append)
            f->offset = current_size(f);
        int64_t er = ext2_write(efs, f->ext2_ino, f->offset, buf, len);
        if (er > 0) {
            f->offset += (uint64_t)er;
            f->size = f->offset;
        }
        return er;
    }
    if (f->writable == NULL)
        return WC_EBADF;      /* read-only object or read-only open */
    if (f->append)
        f->offset = current_size(f);
    if (f->fat) {
        struct fat_vol *fv = fat_volume_at(f->fat_vol);
        if (fv != NULL && fv->read_only)
            return WC_EROFS;
    }
    if (f->fat) {
        if (len == 0) return 0;
        if (f->offset >= VFS_FAT_FILE_MAX)
            return WC_ENOSPC;
        uint64_t room = VFS_FAT_FILE_MAX - f->offset;
        uint64_t n = len < room ? len : room;
        memcpy((uint8_t *)f->writable + f->offset, buf, (size_t)n);
        f->offset += n;
        if (f->offset > f->size)
            f->size = f->offset;
        f->fat_dirty = 1;
        return (int64_t)n;
    }

    int64_t n = tmpfs_write(f->tidx, f->offset, buf, len);
    if (n > 0)
        f->offset += (uint64_t)n;
    return n;
}

static int64_t vfs_close_locked(struct open_file *f);

int64_t vfs_fsync(int fd)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (!f->ext2)
        return 0;
    return ext2dev_sync(f->ext2_mnt);
}

int64_t vfs_close(int fd)
{
    uint64_t irqf;
    spin_lock_irqsave(&vfs_lock, &irqf);
    struct open_file *f = slot_of(fd);
    if (f == NULL) {
        spin_unlock_irqrestore(&vfs_lock, irqf);
        return WC_EBADF;
    }
    if (f->refs > 1) {
        f->refs--;
        spin_unlock_irqrestore(&vfs_lock, irqf);
        return 0;
    }
    int64_t result = vfs_close_locked(f);
    spin_unlock_irqrestore(&vfs_lock, irqf);
    return result;
}

static int64_t vfs_close_locked(struct open_file *f)
{
    int64_t result = 0;
    if (f->fat && f->fat_dirty) {
        int wr = fat_write_file(f->fat_vol, f->fat_path,
                                f->data, (uint32_t)f->size);
        if (wr != FAT_OK)
            result = wr;
        else
            fat_sync(f->fat_vol);
    }

    if (f->tidx >= 0)
        tmpfs_store_unref(f->store);
    inode_put(f->inode);
    f->inode = NULL;
    f->used = 0;
    f->store = 0;
    f->data = NULL;
    f->writable = NULL;
    f->tidx = -1;
    f->gen = 0;
    f->size = f->offset = 0;
    f->fat = 0;
    f->fat_dirty = 0;
    f->ext2 = 0;
    f->ext2_mnt = -1;
    f->ext2_ino = 0;
    f->refs = 0;
    f->procfs = 0;
    f->dev = 0;
    f->append = 0;
    f->proc_path[0] = '\0';
    f->isdir = 0;
    f->fat_vol = -1;
    f->dir_path[0] = '\0';
    live--;
    return result;
}

int vfs_ref(int fd)
{
    uint64_t irqf;
    spin_lock_irqsave(&vfs_lock, &irqf);
    struct open_file *f = slot_of(fd);
    if (f == NULL) {
        spin_unlock_irqrestore(&vfs_lock, irqf);
        return WC_EBADF;
    }
    f->refs++;
    spin_unlock_irqrestore(&vfs_lock, irqf);
    return 0;
}

int64_t vfs_size(int fd)
{
    const struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    return (int64_t)current_size(f);
}

unsigned vfs_open_count(void)
{
    return live;
}

/* Close every descriptor a dying process still owns. Called from
 * proc_free_space() after the process is gone, so a program killed mid-work
 * cannot leak file-table slots (or keep a FAT file dirty). Returns the count. */
int vfs_release_pid(int pid)
{
    if (pid <= 0)
        return 0;
    int closed = 0;
    for (int i = 0; i < VFS_MAX_OPEN; i++) {
        if (!slots[i].used || slots[i].owner != pid)
            continue;
        vfs_close(3 + i);
        closed++;
    }
    if (closed > 0) {
        serial_write("vfs: released ");
        serial_write_dec((uint64_t)closed);
        serial_write(" fd(s) for pid ");
        serial_write_dec((uint64_t)pid);
        serial_write("\n");
    }
    return closed;
}

/* Is any descriptor in this table holding this exact store file — the same
 * slot *and* the same generation? The generation is what makes the question
 * honest: a slot number outlives its file, and a descriptor left open on a
 * removed note must not be what keeps the *next* note in that slot undeletable.
 * Deliberately not `live_file()`: that helper answers "is this fd still
 * usable", and an fd whose file is gone is unusable in exactly the way that
 * makes it safe to delete over. */
static int holds_file(int idx)
{
    for (int i = 0; i < VFS_MAX_OPEN; i++)
        if (slots[i].used && !slots[i].fat && slots[i].tidx == idx &&
            slots[i].gen == tmpfs_gen(idx))
            return 1;
    return 0;
}

/* One path into the store's name form, after the archive gets the first
 * refusal. Both DEL and REN ask the same two questions in the same order —
 * is this a read-only name, and can the store even say it back — so they share
 * the crossing. Returns 0 when `out` holds the normalised name, or the
 * negative answer: -WC_EPERM when the archive owns the path, -WC_EINVAL /
 * -WC_ENAMETOOLONG when the store cannot name it at all. */
static int64_t store_only(const char *path, char *out, size_t cap)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    if (initrd_find(path) != NULL)
        return WC_EPERM;
    return (int64_t)tmpfs_norm(path, out, cap);
}

int64_t vfs_remove(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    if (path_readonly(path))
        return WC_EROFS;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            if (efs == NULL) return WC_EINVAL;
            if (erel[0] == '\0') return WC_EPERM;
            return ext2_unlink(efs, erel, 0);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        if (rpath[0] == '\0') return WC_EPERM;
        return fat_delete(fatvol, rpath);
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    int li = link_find(rpath);
    if (li >= 0) {
        links[li].used = 0;           /* remove the link itself */
        return 0;
    }
    char name[TMPFS_NAME_MAX];
    if (unixfs_is_std_dir(rpath) || procfs_exists(rpath))
        return WC_EPERM;

    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0)
        return r;

    int idx = tmpfs_lookup(name);
    if (idx < 0) {
        if (unixfs_isdir(rpath) == 1)
            return WC_EPERM;          /* archive directory stays read-only */
        return WC_ENOENT;
    }
    {
        int64_t pe = vfs_parent_perm(name, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
        pe = vfs_sticky_check(name);
        if (pe < 0)
            return pe;
    }
    if (holds_file(idx))
        return WC_EBUSY;
    if (tmpfs_isdir(name) == 1 && tmpfs_has_children(name))
        return WC_EBUSY;              /* Explorer says "dossier non vide" */
    char flat[VFS_LINK_PATH];
    if (link_flat(rpath, flat, sizeof flat) == 0 && flat[0] != '\0' &&
        tmpfs_isdir(name) != 1) {
        int pr = link_promote_remove(rpath, flat);
        if (pr < 0)
            return pr;
        if (pr == 1)
            return 0;
    }
    return tmpfs_remove(name);
}

int64_t vfs_rmdir(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    if (path_readonly(path))
        return WC_EROFS;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            if (efs == NULL) return WC_EINVAL;
            if (erel[0] == '\0') return WC_EBUSY;
            return ext2_unlink(efs, erel, 1);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        if (rpath[0] == '\0') return WC_EPERM;
        return fat_rmdir(fatvol, rpath);
    }
    if (unixfs_is_std_dir(rpath) || procfs_exists(rpath))
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    if (link_find(rpath) >= 0)
        return WC_ENOTDIR;
    char name[TMPFS_NAME_MAX];
    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0)
        return r;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return unixfs_isdir(rpath) == 1 ? WC_EPERM : WC_ENOENT;
    if (tmpfs_isdir(name) != 1)
        return WC_ENOTDIR;
    {
        int64_t pe = vfs_parent_perm(name, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
        pe = vfs_sticky_check(name);
        if (pe < 0)
            return pe;
    }
    if (tmpfs_has_children(name))
        return WC_ENOTEMPTY;
    if (holds_file(idx))
        return WC_EBUSY;
    return tmpfs_remove(name);
}

int64_t vfs_mkdir(const char *path)
{
    if (path_readonly(path))
        return WC_EROFS;
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            if (efs == NULL) return WC_EINVAL;
            if (erel[0] == '\0') return WC_EEXIST;
            uint32_t cuid = 0, cgid = 0;
            vfs_current_ids(&cuid, &cgid);
            struct proc *cp = proc_current_proc();
            uint32_t um = cp ? (cp->umask & 0777u) : 0u;
            return ext2_mkdir(efs, erel, 0777u & ~um, cuid, cgid, NULL);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        if (rpath[0] == '\0') return WC_EEXIST;
        return fat_mkdir(fatvol, rpath);
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    if (link_find(rpath) >= 0)
        return WC_EEXIST;
    char name[TMPFS_NAME_MAX];
    if (unixfs_isdir(rpath) == 1 || procfs_exists(rpath))
        return WC_EEXIST;

    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0)
        return r;
    {
        int64_t pe = vfs_parent_perm(name, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
    }
    /* tmpfs returns the slot index; the VFS contract is 0 on success, like
     * every other mutation here. Explorer tested `r == 0`, so the first folder
     * worked and every later one created a directory but showed an error. */
    int made = tmpfs_mkdir(name);
    if (made < 0)
        return made;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    struct proc *cp = proc_current_proc();
    uint32_t um = cp ? (cp->umask & 0777u) : 0u;
    tmpfs_set_uidgid(made, cuid, cgid);
    tmpfs_set_mode(made, 0040777u & ~um);
    return 0;
}

int64_t vfs_mkfifo(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0)
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    if (link_find(rpath) >= 0)
        return WC_EEXIST;
    char name[TMPFS_NAME_MAX];
    if (unixfs_isdir(rpath) == 1 || procfs_exists(rpath))
        return WC_EEXIST;
    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0)
        return r;
    int made = tmpfs_mkfifo(name);
    if (made < 0)
        return made;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    tmpfs_set_uidgid(made, cuid, cgid);
    return 0;
}

int64_t vfs_mksock(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0)
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    if (link_find(rpath) >= 0)
        return WC_EEXIST;
    char name[TMPFS_NAME_MAX];
    if (unixfs_isdir(rpath) == 1 || procfs_exists(rpath))
        return WC_EEXIST;
    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0)
        return r;
    int made = tmpfs_mksock(name);
    if (made < 0)
        return made;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    tmpfs_set_uidgid(made, cuid, cgid);
    return 0;
}

int64_t vfs_fifo_id(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) return WC_ENOENT;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    char name[TMPFS_NAME_MAX];
    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0) return r;
    int id = tmpfs_fifo_id(name);
    return id < 0 ? WC_ENOENT : id;
}

int64_t vfs_fifo_set_id(const char *path, int id)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) return WC_ENOENT;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    char name[TMPFS_NAME_MAX];
    int64_t r = store_only(rpath, name, sizeof name);
    if (r < 0) return r;
    return tmpfs_set_fifo_id(name, id);
}

int64_t vfs_stat(const char *path, struct wc_stat *st)
{
    if (path == NULL || path[0] == '\0' || st == NULL)
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *nm = ntfs_mount_for_path(path, &erel);
        if (nm != NULL)
            return ntfs_wc_stat(nm, erel, st);
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL) return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 1, &ino);
            if (lr < 0) return lr;
            return ext2_wc_stat(em, ino, 0, st);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        memset(st, 0, sizeof *st);
        st->nlink = 1;
        if (rpath[0] == '\0') {
            st->mode = 0040755u;
            st->type = WC_ENTRY_DIR;
            return 0;
        }
        struct fat_entry e;
        int sr = fat_stat(fatvol, rpath, &e);
        if (sr != FAT_OK)
            return sr;
        st->size = e.is_dir ? 0 : (uint64_t)e.size;
        st->mode = e.is_dir ? 0040755u : 0100644u;
        st->type = e.is_dir ? WC_ENTRY_DIR : 0;
        st->blocks = (uint64_t)fat_entry_alloc_blocks(fatvol, &e);
        return 0;
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    int64_t sr = unixfs_stat(rpath, st);
    if (sr < 0)
        return sr;
    /* Hard-link count: aliases in the link table that point at this flat
     * canonical path, plus the canonical name itself. */
    char flat[VFS_LINK_PATH];
    if (link_flat(rpath, flat, sizeof flat) == 0 && flat[0] != '\0') {
        uint32_t nl = 1;
        for (int i = 0; i < VFS_LINKS_MAX; i++)
            if (links[i].used && !links[i].symlink &&
                strcmp(links[i].target, flat) == 0)
                nl++;
        st->nlink = nl;
    }
    return 0;
}

static void fs_type_set(struct wc_statfs *st, const char *type)
{
    int i = 0;
    while (type[i] != '\0' && i < (int)sizeof st->fstype - 1) {
        st->fstype[i] = type[i];
        i++;
    }
    st->fstype[i] = '\0';
}

/* FAT counters straight from the mounted volume's driver (shared by
 * statfs on a drive path and fstatfs on an open descriptor). */
static int64_t statfs_fat(int fatvol, struct wc_statfs *st)
{
    struct fat_vol *v = fat_volume_at(fatvol);
    if (v == NULL)
        return WC_ENOENT;
    fs_type_set(st, v->bits == 12 ? "fat12" : v->bits == 16 ? "fat16" : "fat32");
    st->bsize = v->cluster_bytes ? v->cluster_bytes : 512;
    st->blocks = v->total_clusters;
    uint64_t freec = v->total_clusters > v->used_clusters
                   ? (uint64_t)(v->total_clusters - v->used_clusters) : 0;
    st->bfree = freec;
    st->bavail = freec;
    st->files = 0;
    st->ffree = 0;
    st->namelen = FAT_NAME_MAX - 1;
    return 0;
}

int64_t vfs_statfs(const char *path, struct wc_statfs *st)
{
    if (path == NULL || path[0] == '\0' || st == NULL)
        return WC_EINVAL;
    memset(st, 0, sizeof *st);
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL)
            return statfs_ext2_mount(em, st);
    }
    st->bsize = 4096;
    st->namelen = WC_NAME_MAX - 1;
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0)
        return rr;
    if (fatvol >= 0)
        return statfs_fat(fatvol, st);
    const char *rp = rpath;
    while (*rp == '/')
        rp++;
    if (strncmp(rp, "proc", 4) == 0 && (rp[4] == '\0' || rp[4] == '/')) {
        fs_type_set(st, "proc");
        st->blocks = 0;
        return 0;
    }
    if (strncmp(rp, "sys", 3) == 0 && (rp[3] == '\0' || rp[3] == '/')) {
        fs_type_set(st, "sysfs");
        st->blocks = 0;
        return 0;
    }
    if (initrd_find(rpath) != NULL) {
        fs_type_set(st, "initrd");
        uint64_t bytes = initrd_module_size();
        st->blocks = (bytes + st->bsize - 1) / st->bsize;
        st->bfree = 0;
        st->bavail = 0;
        st->files = initrd_count();
        st->ffree = 0;
        st->namelen = INITRD_NAME_MAX - 1;
        return 0;
    }
    char sname[TMPFS_NAME_MAX];
    if (tmpfs_norm(rpath, sname, sizeof sname) != 0)
        sname[0] = '\0';
    int sid = tmpfs_store_of(sname);
    uint64_t used = 0, quota = 0;
    unsigned slots = 0, qslots = 0;
    tmpfs_store_info(sid, &used, &slots, &quota, &qslots);
    st->blocks = quota / st->bsize;
    uint64_t used_blocks = (used + st->bsize - 1) / st->bsize;
    uint64_t free_blocks = st->blocks > used_blocks ? st->blocks - used_blocks : 0;
    st->bfree = free_blocks;
    st->bavail = free_blocks;
    st->files = qslots;
    st->ffree = qslots > slots ? qslots - slots : 0;
    st->namelen = TMPFS_NAME_MAX - 1;
    fs_type_set(st, "tmpfs");
    return 0;
}

int64_t vfs_fstatfs(int fd, struct wc_statfs *st)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (st == NULL)
        return WC_EINVAL;
    memset(st, 0, sizeof *st);
    st->bsize = 4096;
    st->namelen = WC_NAME_MAX - 1;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL) return WC_EBADF;
        struct ext2_info info;
        if (ext2_statfs(efs, &info) < 0) return WC_EBADF;
        fs_type_set(st, "ext2");
        st->bsize = info.block_size;
        st->blocks = info.blocks_count;
        st->bfree = info.free_blocks;
        st->bavail = info.free_blocks;
        st->files = info.inodes_count;
        st->ffree = info.free_inodes;
        st->namelen = info.max_name;
        return 0;
    }
    if (f->fat)
        return statfs_fat(f->fat_vol, st);
    if (f->isdir) {
        if (f->fat_vol >= 0)
            return statfs_fat(f->fat_vol, st);
        return vfs_statfs(f->dir_path, st);
    }
    if (f->open_path[0] == '\0')
        return WC_EBADF;
    return vfs_statfs(f->open_path, st);
}

int64_t vfs_mknod(const char *path, uint32_t mode, uint32_t major, uint32_t minor)
{
    if (path == NULL || strncmp(path, "/dev/", 5) != 0 || path[5] == '\0')
        return WC_EINVAL;
    const char *name = path + 5;
    for (int i = 0; name[i] != '\0'; i++)
        if (name[i] == '/')
            return WC_EINVAL;
    if (devfs_find(path, NULL))
        return WC_EEXIST;
    int type = (int)(mode & 0170000u);
    int created;
    if (type == WC_S_IFCHR)
        created = devfs_add_char(name, (int)major, (int)minor, 0);
    else if (type == WC_S_IFBLK)
        created = devfs_add_block(name, (int)major, (int)minor, -1, 0, 0);
    else
        return WC_EINVAL;
    return created == 0 ? 0 : WC_ENOSPC;
}

int64_t vfs_chmod(const char *path, uint32_t mode)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL || erel[0] == '\0') return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 1, &ino);
            if (lr < 0) return lr;
            return ext2_chmod(efs, ino, mode);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0 || initrd_find(rpath) != NULL ||
        unixfs_is_std_dir(rpath) || procfs_exists(rpath))
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return unixfs_isdir(rpath) == 1 ? WC_EPERM : WC_ENOENT;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    if (!perm_can_chmod(tmpfs_uid(idx), cuid))
        return WC_EACCES;         /* only the owner or root may chmod */
    uint32_t type = tmpfs_isdir(name) == 1 ? WC_S_IFDIR
                  : (tmpfs_isfifo(name) ? WC_S_IFIFO : WC_S_IFREG);
    tmpfs_set_mode(idx, type | (mode & 0777u));
    return 0;
}

int64_t vfs_chown(const char *path, uint32_t uid, uint32_t gid)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL || erel[0] == '\0') return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 1, &ino);
            if (lr < 0) return lr;
            return ext2_chown(efs, ino, uid, gid);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0 || initrd_find(rpath) != NULL ||
        unixfs_is_std_dir(rpath) || procfs_exists(rpath))
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0) return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return unixfs_isdir(rpath) == 1 ? WC_EPERM : WC_ENOENT;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    (void)cgid;
    if (!perm_can_chown(cuid))
        return WC_EACCES;         /* only root may change ownership */
    tmpfs_set_uidgid(idx, uid, gid);
    return 0;
}

/* lchown: change ownership of the final name itself; a symbolic link keeps
 * its own owner instead of following to the target. */
int64_t vfs_lchown(const char *path, uint32_t uid, uint32_t gid)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL || erel[0] == '\0') return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 0, &ino);
            if (lr < 0) return lr;
            return ext2_chown(efs, ino, uid, gid);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0 || initrd_find(rpath) != NULL ||
        unixfs_is_std_dir(rpath) || procfs_exists(rpath))
        return WC_EPERM;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    char flat[VFS_LINK_PATH];
    if (link_flat(rpath, flat, sizeof flat) != 0)
        return WC_EINVAL;
    int li = link_find_flat(flat);
    if (li < 0 || !links[li].symlink)
        return vfs_chown(path, uid, gid);
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    (void)cgid;
    if (!perm_can_chown(cuid))
        return WC_EACCES;         /* only root may change ownership */
    if (uid != (uint32_t)-1)
        links[li].uid = uid;
    if (gid != (uint32_t)-1)
        links[li].gid = gid;
    return 0;
}

/* --- timestamps and descriptor-based metadata (0.1.697) ---------------- */

/* Locate the tmpfs entry a timestamp change targets. The archive, /proc,
 * /sys, standard directories and /dev are refused with EPERM; a missing
 * name is ENOENT. Returns 0 and fills *idx_out / *st_out on success. */
static int utime_tmpfs_target(const char *path, struct wc_stat *st_out,
                              int *idx_out)
{
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0)
        return rr;
    if (fatvol >= 0)
        return WC_ENOSYS;
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    if (initrd_find(rpath) != NULL || unixfs_is_std_dir(rpath) ||
        procfs_exists(rpath))
        return WC_EPERM;
    char name[TMPFS_NAME_MAX];
    rr = tmpfs_norm(rpath, name, sizeof name);
    if (rr != 0)
        return rr;
    int idx = tmpfs_lookup(name);
    if (idx < 0)
        return unixfs_isdir(rpath) == 1 ? WC_EPERM : WC_ENOENT;
    if (idx_out != NULL)
        *idx_out = idx;
    if (st_out != NULL) {
        memset(st_out, 0, sizeof *st_out);
        st_out->size = tmpfs_size(idx);
        st_out->mtime = tmpfs_mtime(idx);
        st_out->ctime = tmpfs_ctime(idx);
        st_out->atime = tmpfs_atime(idx);
        st_out->mode = tmpfs_mode(idx);
        st_out->uid = tmpfs_uid(idx);
        st_out->gid = tmpfs_gid(idx);
        st_out->type = tmpfs_isdir(name) == 1 ? WC_ENTRY_DIR
                     : (tmpfs_isfifo(name) ? WC_ENTRY_FIFO
                     : (tmpfs_issock(name) ? WC_ENTRY_SOCK : 0));
        if (tmpfs_isdir(name) == 1)
            st_out->size = 0;
    }
    return 0;
}

int64_t vfs_utimes_at(const char *path, const struct wc_utime_resolved *spec,
                      int nofollow)
{
    if (path == NULL || path[0] == '\0' || spec == NULL)
        return WC_EINVAL;
    if (nofollow) {
        /* The link table owns a symlink's dates; resolve only intermediate
         * components so the final link itself is found. */
        char resolved[512];
        if (vfs_resolve_links(path, resolved, sizeof resolved, 0) == 0) {
            int li = link_find(resolved);
            if (li >= 0 && links[li].symlink) {
                uint32_t cuid = 0, cgid = 0;
                vfs_current_ids(&cuid, &cgid);
                if (!wc_utime_perm(0777u, links[li].uid, links[li].gid,
                                   cuid, cgid, spec->explicit_time))
                    return WC_EACCES;
                if (spec->set_atime)
                    links[li].atime = spec->atime;
                if (spec->set_mtime)
                    links[li].mtime = spec->mtime;
                links[li].ctime = rtc_unix_now();
                return 0;
            }
        }
        /* Not a symbolic link: same target as the following call. */
    }
    int idx = -1;
    int rr = utime_tmpfs_target(path, NULL, &idx);
    if (rr != 0)
        return rr;
    if (tmpfs_readonly(idx))
        return WC_EPERM;
    uint32_t cuid = 0, cgid = 0;
    vfs_current_ids(&cuid, &cgid);
    if (!wc_utime_perm(tmpfs_mode(idx), tmpfs_uid(idx), tmpfs_gid(idx),
                       cuid, cgid, spec->explicit_time))
        return WC_EACCES;
    if (spec->set_atime)
        tmpfs_set_atime(idx, spec->atime);
    if (spec->set_mtime)
        tmpfs_set_mtime(idx, spec->mtime);
    tmpfs_set_ctime(idx, rtc_unix_now());
    return 0;
}

int64_t vfs_utimes(const char *path, const struct wc_utime_resolved *spec)
{
    return vfs_utimes_at(path, spec, 0);
}

int64_t vfs_utimes_fd(int fd, const struct wc_utime_resolved *spec)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->fat)
        return WC_ENOSYS;
    if (f->dev || f->procfs)
        return WC_EPERM;
    if (f->isdir)
        return vfs_utimes(f->dir_path, spec);
    if (f->open_path[0] == '\0')
        return WC_EBADF;
    return vfs_utimes(f->open_path, spec);
}

int64_t vfs_fstat(int fd, struct wc_stat *st)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (st == NULL)
        return WC_EINVAL;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL) return WC_EBADF;
        struct ext2_stat es;
        if (ext2_stat_ino(efs, f->ext2_ino, &es) < 0) return WC_EBADF;
        memset(st, 0, sizeof *st);
        st->size = es.size;
        st->mode = es.mode;
        st->mtime = es.mtime; st->ctime = es.ctime; st->atime = es.atime;
        st->uid = es.uid; st->gid = es.gid; st->ino = es.ino;
        st->nlink = es.links;
        st->blocks = (uint64_t)es.blocks512 * 512ULL;
        st->type = (es.mode & EXT2_S_IFMT) == EXT2_S_IFDIR ? WC_ENTRY_DIR : 0;
        if (st->type == WC_ENTRY_DIR) st->size = 0;
        return 0;
    }
    if (f->isdir)
        return vfs_lstat(f->dir_path, st);
    if (f->fat)
        return WC_ENOSYS;
    if (f->open_path[0] == '\0')
        return WC_EBADF;
    /* /dev/null and /proc files are described by the same path stat that a
     * program gets from stat(); only tmpfs descriptors reach unixfs_stat. */
    return vfs_stat(f->open_path, st);
}

int64_t vfs_fchmod(int fd, uint32_t mode)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL) return WC_EBADF;
        return ext2_chmod(efs, f->ext2_ino, mode);
    }
    if (f->fat)
        return WC_ENOSYS;
    if (f->isdir)
        return vfs_chmod(f->dir_path, mode);
    if (f->open_path[0] == '\0')
        return WC_EBADF;
    return vfs_chmod(f->open_path, mode);
}

int64_t vfs_fchown(int fd, uint32_t uid, uint32_t gid)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (f->ext2) {
        struct ext2_fs *efs = ext2dev_fs(f->ext2_mnt);
        if (efs == NULL) return WC_EBADF;
        return ext2_chown(efs, f->ext2_ino, uid, gid);
    }
    if (f->fat)
        return WC_ENOSYS;
    if (f->isdir)
        return vfs_chown(f->dir_path, uid, gid);
    if (f->open_path[0] == '\0')
        return WC_EBADF;
    return vfs_chown(f->open_path, uid, gid);
}

/* Path behind a directory descriptor opened with WC_O_DIRECTORY (0.1.791).
 * The *at calls use it as the base for a relative path. */
int64_t vfs_fd_path(int fd, char *out, size_t cap)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (!f->isdir)
        return WC_ENOTDIR;
    if (out == NULL || cap == 0)
        return WC_EINVAL;
    size_t n = strlen(f->dir_path);
    if (n >= cap)
        return WC_ENAMETOOLONG;
    memcpy(out, f->dir_path, n + 1);
    return 0;
}

int64_t vfs_readdir(const char *path, uint64_t index, struct wc_dirent *out)
{
    if (path == NULL || path[0] == '\0' || out == NULL)
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *nm = ntfs_mount_for_path(path, &erel);
        if (nm != NULL) {
            void *h = ntfs_fs_of(nm);
            uint64_t rec = 0;
            if (h == NULL) return WC_EINVAL;
            if (ntfs_lookup(h, erel, &rec) != 0) return WC_ENOENT;
            char name[256];
            uint64_t child = 0, size = 0;
            int is_dir = 0;
            int rr = ntfs_readdir_rec(h, rec, (uint32_t)index, name,
                                      sizeof name, &child, &is_dir, &size);
            if (rr != 0) return WC_ENOENT;
            memset(out, 0, sizeof *out);
            size_t l = strlen(name);
            if (l > WC_NAME_MAX - 1) l = WC_NAME_MAX - 1;
            memcpy(out->name, name, l);
            out->name[l] = '\0';
            out->namelen = l;
            out->size = is_dir ? 0 : size;
            out->flags = is_dir ? WC_ENTRY_DIR : 0;
            return 0;
        }
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t dino = 0;
            if (efs == NULL) return WC_EINVAL;
            int lr = ext2_lookup(efs, erel, 1, &dino);
            if (lr < 0) return lr;
            char nm[EXT2_NAME_MAX];
            uint32_t ci = 0, cm = 0;
            uint64_t cs = 0;
            int rr = ext2_readdir(efs, dino, (uint32_t)index, nm, sizeof nm,
                                  &ci, &cm, &cs);
            if (rr < 0) return rr;
            memset(out, 0, sizeof *out);
            size_t l = strlen(nm);
            if (l > WC_NAME_MAX - 1) l = WC_NAME_MAX - 1;
            memcpy(out->name, nm, l);
            out->name[l] = '\0';
            out->namelen = l;
            uint32_t kind = cm & EXT2_S_IFMT;
            out->size = kind == EXT2_S_IFDIR ? 0 : cs;
            out->flags = kind == EXT2_S_IFDIR ? WC_ENTRY_DIR :
                         kind == EXT2_S_IFLNK ? WC_ENTRY_LINK : 0;
            return 0;
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        static struct fat_entry ents[256];
        int n = fat_list_dir(fatvol, rpath, ents, 256);
        if (n < 0)
            return n;
        if (index >= (uint64_t)n)
            return WC_ENOENT;
        memcpy(out, &(struct wc_dirent){0}, sizeof *out);
        const char *nm = ents[index].name;
        size_t l = strlen(nm);
        if (l >= WC_NAME_MAX)
            l = WC_NAME_MAX - 1;
        memcpy(out->name, nm, l);
        out->name[l] = '\0';
        out->namelen = l;
        out->size = ents[index].size;
        out->flags = ents[index].is_dir ? WC_ENTRY_DIR : 0;
        return 0;
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    return unixfs_readdir(rpath, index, out);
}

int vfs_file_key(int fd, uint64_t *key)
{
    struct open_file *f = live_file(fd);
    if (f == NULL || key == NULL)
        return WC_EBADF;
    uint64_t h = 1469598103934665603ULL;
    if (f->procfs) {
        h ^= 1;
        for (const char *s = f->proc_path; *s; s++) {
            h ^= (uint8_t)*s;
            h *= 1099511628211ULL;
        }
        *key = h;
        return 0;
    }
    if (f->fat) {
        h ^= 2;
        h ^= (uint64_t)(unsigned)f->fat_vol;
        for (const char *s = f->fat_path; *s; s++) {
            h ^= (uint8_t)*s;
            h *= 1099511628211ULL;
        }
        *key = h;
        return 0;
    }
    if (f->tidx >= 0) {
        *key = 0x100000000ULL | (uint64_t)(unsigned)f->tidx;
        return 0;
    }
    *key = 0x200000000ULL ^ (uint64_t)(uintptr_t)f->data;
    return 0;
}

int vfs_set_status_flags(int fd, uint64_t flags)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    f->append = (flags & WC_O_APPEND) != 0;
    return 0;
}

int vfs_get_status_flags(int fd)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    return f->append ? WC_O_APPEND : 0;
}

int64_t vfs_seek(int fd, int64_t off, int whence)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    int64_t base;
    if (whence == WC_SEEK_SET)
        base = 0;
    else if (whence == WC_SEEK_CUR)
        base = (int64_t)f->offset;
    else if (whence == WC_SEEK_END)
        base = (int64_t)current_size(f);
    else
        return WC_EINVAL;
    int64_t target = base + off;
    if (target < 0)
        return WC_EINVAL;
    f->offset = (uint64_t)target;
    return target;
}

/* --- recursive copy --------------------------------------------------- */

struct copy_count {
    unsigned files;
    uint64_t bytes;
};

static void vfs_copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void vfs_append_str(char *dst, size_t cap, const char *src)
{
    size_t i = strlen(dst);
    size_t j = 0;
    while (i + 1 < cap && src[j] != '\0')
        dst[i++] = src[j++];
    dst[i] = '\0';
}

static int64_t copy_one_file(const char *from, const char *to,
                             struct copy_count *n)
{
    int in = vfs_open(from);
    if (in < 0)
        return in;

    int out = vfs_open_flags(to, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        vfs_close(in);
        return out;
    }

    static uint8_t buf[4096];
    int64_t total = 0;
    for (;;) {
        int64_t got = vfs_read(in, buf, sizeof buf);
        if (got < 0) {
            vfs_close(in);
            vfs_close(out);
            return got;
        }
        if (got == 0)
            break;
        int64_t put = vfs_write(out, buf, (uint64_t)got);
        if (put != got) {
            vfs_close(in);
            vfs_close(out);
            return put < 0 ? put : WC_ENOSPC;
        }
        total += got;
    }

    uint64_t mt = vfs_mtime(from);
    uint64_t ct = vfs_ctime(from);
    vfs_close(in);
    int64_t wr = vfs_close(out);
    if (wr < 0)
        return wr;
    if (mt != 0)
        vfs_set_mtime(to, mt);
    if (ct != 0)
        vfs_set_ctime(to, ct);
    n->files++;
    n->bytes += (uint64_t)total;
    return 0;
}

static int64_t copy_tree(const char *from, const char *to,
                         struct copy_count *n)
{
    int64_t r = vfs_mkdir(to);
    if (r < 0 && r != WC_EEXIST)
        return r;

    const int flen = (int)strlen(from);
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0)
            break;
        if ((int)de.namelen <= flen + 1 ||
            strncmp(de.name, from, (size_t)flen) != 0 ||
            de.name[flen] != '/')
            continue;
        const char *rest = de.name + flen + 1;
        if (*rest == '\0')
            continue;
        int nested = 0;
        for (const char *p = rest; *p != '\0'; p++)
            if (*p == '/') { nested = 1; break; }
        if (nested)
            continue;

        char src[192], dst[192];
        if (strlen(to) + 1 + strlen(rest) >= sizeof dst)
            return WC_ENAMETOOLONG;
        vfs_copy_str(src, sizeof src, de.name);
        vfs_copy_str(dst, sizeof dst, to);
        vfs_append_str(dst, sizeof dst, "/");
        vfs_append_str(dst, sizeof dst, rest);

        if (de.flags & WC_ENTRY_DIR)
            r = copy_tree(src, dst, n);
        else
            r = copy_one_file(src, dst, n);
        if (r < 0)
            return r;
    }
    return 0;
}

static int64_t copy_fat_tree(int fv, const char *frel, const char *to,
                             struct copy_count *n)
{
    int64_t r = vfs_mkdir(to);
    if (r < 0 && r != WC_EEXIST)
        return r;
    struct fat_vol *v = fat_volume_at(fv);
    if (!v) return WC_ENOENT;
    /* List one entry at a time: a 32-entry array here used to put ~4.6 KiB on
     * the 16 KiB kernel stack, so a two-level tree overflowed during a
     * cross-volume rename. */
    for (int index = 0; ; index++) {
        struct fat_entry ent;
        int got = fat_list_dir_from(fv, frel, index, &ent, 1);
        if (got < 0)
            return got;
        if (got == 0)
            break;
        char childrel[192], src[224], dst[192];
        if (frel[0])
            vfs_copy_str(childrel, sizeof childrel, frel);
        else
            childrel[0] = '\0';
        if (childrel[0] && strlen(childrel) + 1 + strlen(ent.name) >= sizeof childrel)
            return WC_ENAMETOOLONG;
        vfs_append_str(childrel, sizeof childrel, childrel[0] ? "/" : "");
        vfs_append_str(childrel, sizeof childrel, ent.name);
        src[0] = v->letter;
        src[1] = ':';
        src[2] = '/'; src[3] = '\0';
        vfs_append_str(src, sizeof src, childrel);
        if (strlen(to) + 1 + strlen(ent.name) >= sizeof dst)
            return WC_ENAMETOOLONG;
        vfs_copy_str(dst, sizeof dst, to);
        vfs_append_str(dst, sizeof dst, "/");
        vfs_append_str(dst, sizeof dst, ent.name);
        if (ent.is_dir)
            r = copy_fat_tree(fv, childrel, dst, n);
        else
            r = copy_one_file(src, dst, n);
        if (r < 0)
            return r;
    }
    return 0;
}

int64_t vfs_copy_path(const char *from, const char *to,
                      unsigned *files_out, uint64_t *bytes_out)
{
    if (from == NULL || to == NULL || from[0] == '\0' || to[0] == '\0')
        return WC_EINVAL;

    char fscratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    char tscratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rf = NULL, *rt = NULL;
    int fvf = -1, fvt = -1;
    int64_t r = route_path(from, fscratch, sizeof fscratch, &rf, &fvf);
    if (r < 0) return r;
    r = route_path(to, tscratch, sizeof tscratch, &rt, &fvt);
    if (r < 0) return r;

    if (fvf >= 0) {
        struct fat_entry fe;
        r = fat_stat(fvf, rf, &fe);
        if (r != FAT_OK) return r;
        if (fvf == fvt) {
            int fl = (int)strlen(rf);
            if (strcmp(rf, rt) == 0 ||
                (fe.is_dir && strncmp(rt, rf, (size_t)fl) == 0 && rt[fl] == '/'))
                return WC_EINVAL;
        }
        struct copy_count n = { 0, 0 };
        if (fe.is_dir)
            r = copy_fat_tree(fvf, rf, to, &n);
        else
            r = copy_one_file(from, to, &n);
        if (r < 0) return r;
        if (files_out) *files_out = n.files;
        if (bytes_out) *bytes_out = n.bytes;
        return 0;
    }

    char src[TMPFS_NAME_MAX], dst[192];
    if (initrd_find(rf) == NULL) {
        r = tmpfs_norm(rf, src, sizeof src);
        if (r < 0) return r;
    } else {
        vfs_copy_str(src, sizeof src, rf[0] == '/' ? rf + 1 : rf);
    }
    if (fvt >= 0) {
        /* Keep the drive-qualified destination path for the FAT routing. */
        vfs_copy_str(dst, sizeof dst, to);
    } else {
        r = tmpfs_norm(rt, dst, sizeof dst);
        if (r < 0) return r;
        const int flen = (int)strlen(src);
        if (strcmp(src, dst) == 0 ||
            (strncmp(dst, src, (size_t)flen) == 0 && dst[flen] == '/'))
            return WC_EINVAL;
    }

    struct copy_count n = { 0, 0 };
    if (tmpfs_isdir(src) == 1)
        r = copy_tree(src, dst, &n);
    else
        r = copy_one_file(from[0] == 'C' || from[0] == 'c' ? from : src, dst, &n);
    if (r < 0)
        return r;
    if (files_out != NULL)
        *files_out = n.files;
    if (bytes_out != NULL)
        *bytes_out = n.bytes;
    return 0;
}

int vfs_isdir(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    {
        const char *erel = NULL;
        const struct wc_mount *nm = ntfs_mount_for_path(path, &erel);
        if (nm != NULL) {
            struct wc_stat nst;
            if (ntfs_wc_stat(nm, erel, &nst) != 0) return -1;
            return nst.type == WC_ENTRY_DIR ? 1 : 0;
        }
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            struct ext2_fs *efs = ext2_fs_of(em);
            uint32_t ino = 0;
            if (efs == NULL) return -1;
            int lr = ext2_lookup(efs, erel, 1, &ino);
            if (lr < 0) return -1;
            struct ext2_stat es;
            if (ext2_stat_ino(efs, ino, &es) < 0) return -1;
            return (es.mode & EXT2_S_IFMT) == EXT2_S_IFDIR ? 1 : 0;
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    if (route_path(path, scratch, sizeof scratch, &rpath, &fatvol) < 0)
        return 0;
    if (fatvol >= 0) {
        if (rpath[0] == '\0') return 1;
        struct fat_entry e;
        int sr = fat_stat(fatvol, rpath, &e);
        if (sr == FAT_ENOENT || sr == FAT_ENOTDIR) return -1;
        if (sr != FAT_OK) return -1;
        return e.is_dir ? 1 : 0;
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 1) == 0)
        rpath = lp;
    return unixfs_isdir(rpath);
}

static int64_t remove_tmpfs_tree(const char *path)
{
    char norm[TMPFS_NAME_MAX];
    if (tmpfs_norm(path, norm, sizeof norm) != 0)
        return WC_EINVAL;
    if (tmpfs_isdir(norm) == 1) {
        for (int guard = 0; guard < 512; guard++) {
            struct wc_dirent de;
            char child[TMPFS_NAME_MAX];
            int found = 0;
            size_t nl = strlen(norm);
            for (uint64_t i = 0; ; i++) {
                if (vfs_dirent(i, &de) < 0) break;
                if (de.namelen <= nl + 1) continue;
                if (strncmp(de.name, norm, nl) != 0 || de.name[nl] != '/') continue;
                const char *rest = de.name + nl + 1;
                int nested = 0;
                for (const char *p = rest; *p; p++)
                    if (*p == '/') { nested = 1; break; }
                if (nested) continue;
                if (strlen(rest) + 1 >= sizeof child) continue;
                vfs_copy_str(child, sizeof child, rest);
                char full[TMPFS_NAME_MAX];
                vfs_copy_str(full, sizeof full, norm);
                if (strlen(full) + 1 + strlen(rest) >= sizeof full) return WC_ENAMETOOLONG;
                vfs_append_str(full, sizeof full, "/");
                vfs_append_str(full, sizeof full, rest);
                int64_t rr = remove_tmpfs_tree(full);
                if (rr < 0) return rr;
                found = 1;
                break;
            }
            if (!found) break;
        }
    }
    return vfs_remove(norm);
}

static int64_t ext2_remove_tree_m(const struct wc_mount *m, const char *rel,
                                  int depth)
{
    if (depth > 16)
        return WC_ELOOP;
    struct ext2_fs *efs = ext2_fs_of(m);
    if (efs == NULL) return WC_EINVAL;
    uint32_t ino = 0;
    int lr = ext2_lookup(efs, rel, 0, &ino);
    if (lr < 0) return lr;
    struct ext2_stat es;
    int sr = ext2_stat_ino(efs, ino, &es);
    if (sr < 0) return sr;
    if ((es.mode & EXT2_S_IFMT) != EXT2_S_IFDIR)
        return ext2_unlink(efs, rel, 0);
    for (uint32_t i = 0; i < 512; i++) {
        char nm[EXT2_NAME_MAX];
        uint32_t ci = 0, cm = 0;
        uint64_t cs = 0;
        int rr = ext2_readdir(efs, ino, i, nm, sizeof nm, &ci, &cm, &cs);
        if (rr < 0) break;
        char child[EXT2_PATH_MAX];
        size_t rl = strlen(rel), nl = strlen(nm);
        if (rl + 1 + nl >= sizeof child)
            return WC_ENAMETOOLONG;
        memcpy(child, rel, rl);
        child[rl] = '/';
        memcpy(child + rl + 1, nm, nl + 1);
        int64_t cr = ext2_remove_tree_m(m, child, depth + 1);
        if (cr < 0) return cr;
    }
    return ext2_unlink(efs, rel, 1);
}

int64_t vfs_remove_tree(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return WC_EINVAL;
    {
        const char *erel = NULL;
        const struct wc_mount *em = ext2_mount_for_path(path, &erel);
        if (em != NULL) {
            if (path_readonly(path)) return WC_EROFS;
            if (erel[0] == '\0') return WC_EBUSY;
            return ext2_remove_tree_m(em, erel, 0);
        }
    }
    char scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rpath = NULL;
    int fatvol = -1;
    int rr = route_path(path, scratch, sizeof scratch, &rpath, &fatvol);
    if (rr < 0) return rr;
    if (fatvol >= 0) {
        if (rpath[0] == '\0') return WC_EPERM;
        return fat_delete_tree(fatvol, rpath);
    }
    char lp[512];
    if (vfs_resolve_links(rpath, lp, sizeof lp, 0) == 0)
        rpath = lp;
    int li = link_find(rpath);
    if (li >= 0) {
        links[li].used = 0;
        return 0;
    }
    return remove_tmpfs_tree(path);
}

int64_t vfs_rename(const char *from, const char *to)
{
    if (path_readonly(from) || path_readonly(to))
        return WC_EROFS;
    if (from == NULL || to == NULL || from[0] == '\0' || to[0] == '\0')
        return WC_EINVAL;
    {
        const char *frel = NULL, *trel = NULL;
        const struct wc_mount *fm = ext2_mount_for_path(from, &frel);
        const struct wc_mount *tm = ext2_mount_for_path(to, &trel);
        if (fm != NULL || tm != NULL) {
            if (fm == NULL || tm == NULL || fm->ext2 != tm->ext2)
                return WC_EINVAL;
            struct ext2_fs *efs = ext2_fs_of(fm);
            if (efs == NULL || frel[0] == '\0' || trel[0] == '\0')
                return WC_EINVAL;
            return ext2_rename(efs, frel, trel);
        }
    }
    char from_scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    char to_scratch[VFS_FAT_PATH_MAX + TMPFS_NAME_MAX];
    const char *rf = NULL, *rt = NULL;
    int fvf = -1, fvt = -1;
    int rr = route_path(from, from_scratch, sizeof from_scratch, &rf, &fvf);
    if (rr < 0) return rr;
    rr = route_path(to, to_scratch, sizeof to_scratch, &rt, &fvt);
    if (rr < 0) return rr;
    if (fvf >= 0 || fvt >= 0) {
        if (fvf >= 0 && fvt >= 0 && fvf == fvt) {
            if (rf[0] == '\0' || rt[0] == '\0') return WC_EPERM;
            return fat_rename(fvf, rf, rt);
        }
        /* Moving between two different volumes (or between C: and a disk):
         * copy first, remove the source only after the copy succeeded. */
        int is_dir = vfs_isdir(from) == 1;
        if (is_dir) {
            unsigned files = 0; uint64_t bytes = 0;
            int64_t cr = vfs_copy_path(from, to, &files, &bytes);
            if (cr < 0) return cr;
        } else {
            int64_t cr = vfs_copy_path(from, to, NULL, NULL);
            if (cr < 0) return cr;
        }
        if (fvf >= 0)
            return fat_delete_tree(fvf, rf);
        if (is_dir)
            return remove_tmpfs_tree(from);
        return vfs_remove(from);
    }

    char rfa[512], rta[512];
    if (vfs_resolve_links(rf, rfa, sizeof rfa, 0) == 0)
        rf = rfa;
    if (vfs_resolve_links(rt, rta, sizeof rta, 0) == 0)
        rt = rta;
    int sli = link_find(rf);
    if (sli >= 0) {
        if (link_find(rt) >= 0 || unixfs_exists(rt) || procfs_exists(rt))
            return WC_EEXIST;
        char oldflat[VFS_LINK_PATH], newflat[VFS_LINK_PATH];
        int rr1 = link_flat(rf, oldflat, sizeof oldflat);
        int rr2 = link_flat(rt, newflat, sizeof newflat);
        if (rr1 < 0) return rr1;
        if (rr2 < 0) return rr2;
        if (newflat[0] == '\0') return WC_EINVAL;
        memcpy(links[sli].path, newflat, strlen(newflat) + 1);
        if (!links[sli].symlink)
            link_retarget_flat(oldflat, newflat);
        return 0;
    }
    if (link_find(rt) >= 0)
        return WC_EEXIST;

    char a[TMPFS_NAME_MAX], b[TMPFS_NAME_MAX];

    int64_t r = store_only(rf, a, sizeof a);
    if (r < 0)
        return r;
    r = store_only(rt, b, sizeof b);
    if (r < 0)
        return r;

    int idx = tmpfs_lookup(a);
    if (idx < 0)
        return WC_ENOENT;
    {
        int64_t pe = vfs_parent_perm(a, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
        pe = vfs_parent_perm(b, PERM_W | PERM_X);
        if (pe < 0)
            return pe;
        pe = vfs_sticky_check(a);
        if (pe < 0)
            return pe;
        pe = vfs_sticky_check(b);
        if (pe < 0)
            return pe;
    }
    /* A directory is a prefix, so its rename moves the directory and every
     * child name in one checked pass; tmpfs refuses before editing if any new
     * name is taken. The store is flat, so this is the whole subtree. */
    if (tmpfs_isdir(a) == 1)
        return tmpfs_rename_dir(a, b);
    /* Checked before the name moves, not after the copy of a rename-two-steps:
     * a refused REN has to leave the file exactly where it was, and the only
     * way to promise that is to decide before changing anything. */
    if (holds_file(idx))
        return WC_EBUSY;
    if (strcmp(b, a) == 0)
        return 0;                     /* same name: success, no edit */
    if (tmpfs_lookup(b) >= 0)
        return WC_EEXIST;

    r = tmpfs_rename(a, b);
    if (r == 0) {
        char oldflat[VFS_LINK_PATH], newflat[VFS_LINK_PATH];
        if (link_flat(a, oldflat, sizeof oldflat) == 0 &&
            link_flat(b, newflat, sizeof newflat) == 0)
            link_retarget_flat(oldflat, newflat);
    }
    return r;
}

int vfs_describe_fd(int fd, char *out, unsigned cap)
{
    struct open_file *f = live_file(fd);
    if (f == NULL)
        return WC_EBADF;
    if (out == NULL || cap == 0)
        return WC_EINVAL;
    const char *src = f->open_path[0] ? f->open_path :
                      (f->procfs ? f->proc_path : "file");
    unsigned l = (unsigned)strlen(src);
    if (l >= cap)
        l = cap - 1;
    memcpy(out, src, l);
    out[l] = '\0';
    return 0;
}


/* --- /etc/fstab au demarrage (0.1.928) --------------------------------- */
static void fstab_ensure_dir(const char *path)
{
    char tmp[160];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof tmp || path[0] != '/')
        return;
    if (unixfs_isdir(path) == 1)
        return;
    size_t i = 1;
    while (i <= n) {
        if (i == n || path[i] == '/') {
            size_t k = i;
            if (k >= sizeof tmp) return;
            memcpy(tmp, path, k);
            tmp[k] = '\0';
            if (k > 0 && unixfs_isdir(tmp) != 1)
                (void)vfs_mkdir(tmp);
        }
        i++;
    }
}

int vfs_mount_fstab(void)
{
    int64_t fd = vfs_open("/etc/fstab");
    if (fd < 0)
        return 0;
    char buf[2048];
    int64_t got = vfs_read((int)fd, buf, sizeof buf - 1);
    vfs_close((int)fd);
    if (got <= 0)
        return 0;
    buf[got] = '\0';
    int mounted = 0;
    char *p = buf;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n') p++;
        if (*p == '\n') *p++ = '\0';
        size_t ll = strlen(line);
        if (ll > 0 && line[ll - 1] == '\r') line[ll - 1] = '\0';
        while (*line == ' ' || *line == '\t') line++;
        if (*line == '\0' || *line == '#')
            continue;
        char f[4][80];
        int nf = 0;
        char *q = line;
        while (*q && nf < 4) {
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '\0' || *q == '#') break;
            int k = 0;
            while (*q && *q != ' ' && *q != '\t' && *q != '#' && k < 79)
                f[nf][k++] = *q++;
            f[nf][k] = '\0';
            nf++;
            if (*q == '#') break;
        }
        if (nf < 3)
            continue;
        const char *fsname = f[2];
        if (strcmp(fsname, "ext2") != 0 && strcmp(fsname, "ext2fs") != 0 &&
            strcmp(fsname, "ext3") != 0 && strcmp(fsname, "ext4") != 0 &&
            strcmp(fsname, "ntfs") != 0)
            continue;
        if (strncmp(f[0], "/dev/", 5) != 0)
            continue;
        fstab_ensure_dir(f[1]);
        int ro = 0;
        if (nf >= 4 && strcmp(f[3], "ro") == 0)
            ro = 1;
        if (strcmp(fsname, "ntfs") == 0) ro = 1;
        int r = vfs_mount_flags(f[0], f[1], fsname, 0, ro);
        if (r == 0) {
            mounted++;
            serial_write("ext2: fstab mounted ");
            serial_write(f[0]);
            serial_write(" on ");
            serial_write(f[1]);
            serial_write("\n");
        } else {
            serial_write("ext2: fstab mount skipped ");
            serial_write(f[0]);
            serial_write("\n");
        }
    }
    return mounted;
}
