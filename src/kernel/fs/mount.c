/* WindClone — montages et inodes du VFS (voir include/mount.h).
 * SPDX-License-Identifier: MIT
 */
#include "mount.h"
#include "kmalloc.h"
#include "fat.h"
#include "disk.h"
#include "serial.h"
#include "string.h"

static struct wc_mount mounts[WC_MOUNT_MAX];
static char m_paths[WC_MOUNT_MAX][64];
static char m_types[WC_MOUNT_MAX][24];
static char m_devs[WC_MOUNT_MAX][40];
static int n_mounts;
static struct wc_inode inodes[WC_INODE_MAX];
static uint64_t next_ino = 1;

void mounts_init(void)
{
    memset(mounts, 0, sizeof mounts);
    memset(m_paths, 0, sizeof m_paths);
    memset(m_types, 0, sizeof m_types);
    memset(m_devs, 0, sizeof m_devs);
    memset(inodes, 0, sizeof inodes);
    n_mounts = 0;
    next_ino = 1;
}

int mount_add(const char *path, const char *type, const char *device,
              int readonly)
{
    return mount_add_ex(path, type, device, readonly, -1, 0, 0);
}

int mount_add_ex(const char *path, const char *type, const char *device,
                 int readonly, int store, uint64_t quota_bytes,
                 uint32_t quota_slots)
{
    if (path == NULL || type == NULL)
        return -1;
    for (int i = 0; i < WC_MOUNT_MAX; i++)
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0)
            return -1;
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (mounts[i].used)
            continue;
        struct wc_mount *m = &mounts[i];
        size_t n = strlen(path);
        if (n >= sizeof m_paths[i]) n = sizeof m_paths[i] - 1;
        memcpy(m_paths[i], path, n); m_paths[i][n] = '\0';
        n = strlen(type);
        if (n >= sizeof m_types[i]) n = sizeof m_types[i] - 1;
        memcpy(m_types[i], type, n); m_types[i][n] = '\0';
        const char *dv = device != NULL ? device : "";
        n = strlen(dv);
        if (n >= sizeof m_devs[i]) n = sizeof m_devs[i] - 1;
        memcpy(m_devs[i], dv, n); m_devs[i][n] = '\0';
        m->path = m_paths[i];
        m->type = m_types[i];
        m->device = m_devs[i];
        m->readonly = readonly;
        m->store = store;
        m->quota_bytes = quota_bytes;
        m->quota_slots = quota_slots;
        m->fat_vol = -1;
        m->ext2 = -1;
        m->ntfs = NULL;
        m->used = 1;
        n_mounts++;
        return 0;
    }
    return -1;
}

int mount_add_fat(const char *path, const char *type, const char *device,
                  int readonly, int fat_vol)
{
    int r = mount_add_ex(path, type, device, readonly, -1, 0, 0);
    if (r != 0)
        return r;
    struct wc_mount *m = (struct wc_mount *)mount_find(path);
    if (m != NULL)
        m->fat_vol = fat_vol;
    return 0;
}

int mount_add_ext2(const char *path, const char *type, const char *device,
                   int readonly, int ext2_handle)
{
    int r = mount_add_ex(path, type, device, readonly, -1, 0, 0);
    if (r != 0)
        return r;
    struct wc_mount *m = (struct wc_mount *)mount_find(path);
    if (m != NULL)
        m->ext2 = ext2_handle;
    return 0;
}

int mount_add_ntfs(const char *path, const char *device, void *ntfs_handle)
{
    int r = mount_add_ex(path, "ntfs", device, 1, -1, 0, 0);
    if (r != 0) return r;
    struct wc_mount *m = (struct wc_mount *)mount_find(path);
    if (m != NULL) m->ntfs = ntfs_handle;
    return 0;
}

int mount_set_readonly(const char *path, int readonly)
{
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0) {
            mounts[i].readonly = readonly ? 1 : 0;
            return 0;
        }
    }
    return -1;
}

int mount_remove(const char *path)
{
    if (path == NULL)
        return -1;
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0) {
            mounts[i].used = 0;
            if (n_mounts > 0) n_mounts--;
            return 0;
        }
    }
    return -1;
}

int mount_exact(const char *path)
{
    if (path == NULL)
        return 0;
    for (int i = 0; i < WC_MOUNT_MAX; i++)
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0)
            return 1;
    return 0;
}

const struct wc_mount *mount_find(const char *path)
{
    if (path == NULL)
        return NULL;
    for (int i = 0; i < WC_MOUNT_MAX; i++)
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0)
            return &mounts[i];
    return NULL;
}

/* Store id for a flat tmpfs name ("tmp/foo", "mnt/a/f"): longest matching
 * tmpfs mount prefix, with the root writable store 0 as the fallback. */
int mount_store_of_name(const char *flat)
{
    if (flat == NULL)
        return 0;
    int best_store = 0;
    size_t best_len = 0;
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (!mounts[i].used || mounts[i].store < 0)
            continue;
        const char *mp = mounts[i].path;
        while (*mp == '/')
            mp++;
        size_t ml = strlen(mp);
        if (ml == 0) {
            if (best_len == 0)
                best_store = mounts[i].store;
            continue;
        }
        /* The mount point itself stays in the store that holds the directory
         * being covered, so its ownership and mode remain visible; only names
         * strictly below it live in the mounted store. */
        if (strncmp(flat, mp, ml) == 0 && flat[ml] == '/') {
            if (ml > best_len) {
                best_len = ml;
                best_store = mounts[i].store;
            }
        }
    }
    return best_store;
}

int mount_count(void) { return n_mounts; }

const struct wc_mount *mount_at(int i)
{
    if (i < 0 || i >= n_mounts)
        return NULL;
    int seen = 0;
    for (int k = 0; k < WC_MOUNT_MAX; k++) {
        if (!mounts[k].used)
            continue;
        if (seen++ == i)
            return &mounts[k];
    }
    return NULL;
}

/* Montage le plus specifique qui couvre `path` (prefixe le plus long). */
const struct wc_mount *mount_lookup(const char *path)
{
    if (path == NULL)
        return NULL;
    const struct wc_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (!mounts[i].used)
            continue;
        const char *mp = mounts[i].path;
        size_t ml = strlen(mp);
        if (ml == 1 && mp[0] == '/') {
            if (best == NULL) {
                best = &mounts[i];
                best_len = 0;
            }
            continue;
        }
        if (strncmp(path, mp, ml) == 0 &&
            (path[ml] == '\0' || path[ml] == '/')) {
            if (best == NULL || ml > best_len) {
                best = &mounts[i];
                best_len = ml;
            }
        }
    }
    return best;
}

void mounts_register_fat(void)
{
    for (int i = 0; i < fat_volume_count(); i++) {
        struct fat_vol *fv = fat_volume_at(i);
        if (fv == NULL)
            continue;
        const char *label = fv->label[0] ? fv->label : "FAT";
        char pathbuf[16];
        pathbuf[0] = '/'; pathbuf[1] = 'f'; pathbuf[2] = 'a';
        pathbuf[3] = 't'; pathbuf[4] = (char)('0' + i);
        pathbuf[5] = '\0';
        char ftype[16];
        int ti = 0;
        const char *src = fv->type[0] ? fv->type : "fat16";
        while (src[ti] != '\0' && ti < (int)sizeof ftype - 1) {
            char c = src[ti];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            ftype[ti] = c;
            ti++;
        }
        ftype[ti] = '\0';
        if (!mount_exact(pathbuf))
            mount_add_fat(pathbuf, ftype, label, 0, i);
    }
}

struct wc_inode *inode_get(const char *path, int type)
{
    if (path == NULL)
        return NULL;
    for (int i = 0; i < WC_INODE_MAX; i++) {
        if (inodes[i].used && inodes[i].refs > 0 &&
            strcmp(inodes[i].path, path) == 0) {
            inodes[i].refs++;
            return &inodes[i];
        }
    }
    for (int i = 0; i < WC_INODE_MAX; i++) {
        if (inodes[i].used && inodes[i].refs > 0)
            continue;
        struct wc_inode *in = &inodes[i];
        memset(in, 0, sizeof *in);
        in->used = 1;
        in->ino = next_ino++;
        in->type = type;
        in->refs = 1;
        in->mount = mount_lookup(path);
        size_t n = strlen(path);
        if (n >= sizeof in->path)
            n = sizeof in->path - 1;
        memcpy(in->path, path, n);
        in->path[n] = '\0';
        return in;
    }
    return NULL;
}

void inode_put(struct wc_inode *inode)
{
    if (inode == NULL)
        return;
    if (inode->refs > 0)
        inode->refs--;
}

void inode_stats(uint64_t *live, uint64_t *cached)
{
    uint64_t l = 0, c = 0;
    for (int i = 0; i < WC_INODE_MAX; i++) {
        if (!inodes[i].used)
            continue;
        c++;
        if (inodes[i].refs > 0)
            l++;
    }
    if (live) *live = l;
    if (cached) *cached = c;
}

void mounts_list(void)
{
    for (int i = 0; i < WC_MOUNT_MAX; i++) {
        if (!mounts[i].used)
            continue;
        const struct wc_mount *m = &mounts[i];
        serial_write("mounts: ");
        serial_write(m->path);
        serial_write(" type=");
        serial_write(m->type);
        serial_write(" device=");
        serial_write(m->device);
        serial_write(m->readonly ? " ro" : " rw");
        serial_write("\n");
    }
    uint64_t live = 0, cached = 0;
    inode_stats(&live, &cached);
    serial_write("mounts: inodes live=");
    serial_write_dec(live);
    serial_write(" cached=");
    serial_write_dec(cached);
    serial_write("\n");
}
