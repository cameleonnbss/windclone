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
static int n_mounts;
static struct wc_inode inodes[WC_INODE_MAX];
static uint64_t next_ino = 1;

void mounts_init(void)
{
    memset(mounts, 0, sizeof mounts);
    memset(inodes, 0, sizeof inodes);
    n_mounts = 0;
    next_ino = 1;
}

int mount_add(const char *path, const char *type, const char *device,
              int readonly)
{
    if (path == NULL || type == NULL || n_mounts >= WC_MOUNT_MAX)
        return -1;
    for (int i = 0; i < n_mounts; i++)
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0)
            return -1;
    struct wc_mount *m = &mounts[n_mounts++];
    m->path = path;
    m->type = type;
    m->device = device != NULL ? device : "";
    m->readonly = readonly;
    m->used = 1;
    return 0;
}

int mount_count(void) { return n_mounts; }

const struct wc_mount *mount_at(int i)
{
    if (i < 0 || i >= n_mounts)
        return NULL;
    return &mounts[i];
}

/* Montage le plus specifique qui couvre `path` (prefixe le plus long). */
const struct wc_mount *mount_lookup(const char *path)
{
    if (path == NULL)
        return NULL;
    const struct wc_mount *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < n_mounts; i++) {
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
        struct wc_volume_info v;
        const char *label = "FAT";
        if (volume_get(i, &v) == 0 && v.label[0] != '\0')
            label = v.label;
        char pathbuf[16];
        pathbuf[0] = '/'; pathbuf[1] = 'f'; pathbuf[2] = 'a';
        pathbuf[3] = 't'; pathbuf[4] = (char)('0' + i);
        pathbuf[5] = '\0';
        size_t plen = strlen(pathbuf) + 1;
        char *pp = (char *)kmalloc(plen);
        if (pp == NULL)
            continue;
        memcpy(pp, pathbuf, plen);
        mount_add(pp, "fat16", label, 0);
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
    for (int i = 0; i < n_mounts; i++) {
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
