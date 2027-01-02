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
    int         store;      /* tmpfs store id, -1 for non-tmpfs mounts    */
    uint64_t    quota_bytes;/* byte quota of that store (0 = default)      */
    uint32_t    quota_slots;/* max entries of that store (0 = default)     */
    int         fat_vol;    /* FAT volume index, -1 for non-FAT mounts     */
    int         ext2;       /* handle ext2 noyau, -1 sinon                  */
    void       *ntfs;       /* handle NTFS lecture seule, NULL sinon        */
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
int  mount_add_ex(const char *path, const char *type, const char *device,
                  int readonly, int store, uint64_t quota_bytes,
                  uint32_t quota_slots);
int  mount_add_fat(const char *path, const char *type, const char *device,
                   int readonly, int fat_vol);
int  mount_add_ext2(const char *path, const char *type, const char *device,
                    int readonly, int ext2_handle);
int  mount_add_ntfs(const char *path, const char *device, void *ntfs_handle);
int  mount_set_readonly(const char *path, int readonly);
int  mount_remove(const char *path);
const struct wc_mount *mount_find(const char *path);
int  mount_store_of_name(const char *flat);
int  mount_exact(const char *path);
int  mount_count(void);
int  vfs_mount(const char *source, const char *target, const char *fstype,
               uint64_t quota_bytes);
int  vfs_mount_flags(const char *source, const char *target, const char *fstype,
                     uint64_t quota_bytes, int readonly);
int  vfs_remount(const char *target, int readonly);
int  vfs_umount(const char *target, int lazy);
const struct wc_mount *mount_at(int index);
const struct wc_mount *mount_lookup(const char *path);
void mounts_register_fat(void);
void mounts_list(void);

struct wc_inode *inode_get(const char *path, int type);
void inode_put(struct wc_inode *inode);
void inode_stats(uint64_t *live, uint64_t *cached);

#endif
