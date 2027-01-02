/* WindClone — lecture seule NTFS (MFT, attributs, noms longs, repertoires).
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NTFS_H
#define WINDCLONE_NTFS_H

#include <stdint.h>

#define NTFS_DEV_MAX 4

struct ntfs_stat {
    uint64_t rec;
    uint64_t size;
    uint32_t mtime;
    uint32_t ctime;
    uint32_t atime;
    int is_dir;
};

void *ntfsdev_mount(int slot, uint32_t start, uint32_t sectors);
void  ntfsdev_umount(void *handle);
int   ntfs_lookup(void *handle, const char *rel, uint64_t *rec_out);
int   ntfs_stat_rec(void *handle, uint64_t rec, struct ntfs_stat *st);
int64_t ntfs_read_rec(void *handle, uint64_t rec, uint64_t off, void *buf,
                      uint64_t len);
int   ntfs_readdir_rec(void *handle, uint64_t dir_rec, uint32_t index,
                       char *name, uint32_t cap, uint64_t *child_rec,
                       int *is_dir, uint64_t *size);
int   ntfs_selftest_big(void *handle);

#endif
