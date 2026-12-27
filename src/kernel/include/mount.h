/* WindClone — couche de montage et inodes du VFS.
 *
 * Le VFS garde ses trois stockages (initrd, tmpfs, FAT) derriere un tableau
 * de montages et un cache d'inodes. Chaque descripteur ouvert (open_file)
 * reference l'inode de son chemin ; l'inode porte le numero, le type et le
 * montage qui le porte. FAT et tmpfs sont branches sur ce meme tableau.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MOUNT_H
#define WINDCLONE_MOUNT_H

#include <stdint.h>

#define WC_MOUNT_MAX 16
#define WC_INODE_MAX 64

enum wc_inode_type {
    WC_INODE_FILE = 1,
    WC_INODE_DIR  = 2,
    WC_INODE_VIRT = 3
};

struct wc_mount {
    const char *path;       /* "/", "/tmp", "/fat0" ...                     */
    const char *type;       /* "initrd", "tmpfs", "fat16"                   */
    const char *device;     /* origine lisible                              */
    int         readonly;
    int         used;
};

struct wc_inode {
    uint64_t    ino;
    int         type;
    int         refs;
    int         used;
    char        path[192];
    const struct wc_mount *mount;
};

void mounts_init(void);
int  mount_add(const char *path, const char *type, const char *device,
               int readonly);
int  mount_remove(const char *path);
int  mount_exact(const char *path);
int  mount_count(void);
int  vfs_mount(const char *source, const char *target, const char *fstype);
int  vfs_umount(const char *target);
const struct wc_mount *mount_at(int index);
const struct wc_mount *mount_lookup(const char *path);
void mounts_register_fat(void);
void mounts_list(void);

struct wc_inode *inode_get(const char *path, int type);
void inode_put(struct wc_inode *inode);
void inode_stats(uint64_t *live, uint64_t *cached);

#endif
