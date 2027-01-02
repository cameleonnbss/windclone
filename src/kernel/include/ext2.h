/* WindClone — noyau ext2 portable (voir fs/ext2_core.c).
 * Le coeur ne depend ni du noyau ni de la libc : il parle a un disque par
 * trois callbacks (lecture/ecriture octets + flush). Le noyau ATA et le
 * test hote fournissent chacun leurs callbacks.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXT2_H
#define WINDCLONE_EXT2_H

#include <stdint.h>
#include <stddef.h>

#define EXT2_BLOCK_MAX 4096
#define EXT2_PATH_MAX  512
#define EXT2_NAME_MAX  256

/* Memes valeurs que WC_E* dans wcabi.h. */
#define EXT2_EPERM   (-1)
#define EXT2_ENOENT  (-2)
#define EXT2_EIO     (-5)
#define EXT2_ENOMEM  (-12)
#define EXT2_EACCES  (-13)
#define EXT2_ENOTDIR (-20)
#define EXT2_EISDIR  (-21)
#define EXT2_EINVAL  (-22)
#define EXT2_ENOSPC  (-28)
#define EXT2_EROFS   (-30)
#define EXT2_ENAMETOOLONG (-36)
#define EXT2_EEXIST  (-17)
#define EXT2_ENOTEMPTY (-39)
#define EXT2_ELOOP   (-40)
#define EXT2_EFBIG   (-27)

#define EXT2_S_IFMT   0170000u
#define EXT2_S_IFREG  0100000u
#define EXT2_S_IFDIR  0040000u
#define EXT2_S_IFLNK  0120000u

struct ext2_dev {
    void *ctx;
    int (*read)(void *ctx, uint64_t off, uint32_t len, void *buf);
    int (*write)(void *ctx, uint64_t off, uint32_t len, const void *buf);
    int (*flush)(void *ctx);
    uint32_t (*now)(void *ctx);
};

struct ext2_fs {
    struct ext2_dev dev;
    int in_use;
    int readonly;
    int dirty;
    uint8_t sb[1024];
    uint32_t block_size;
    uint32_t blocks_count;
    uint32_t free_blocks_count;
    uint32_t inodes_count;
    uint32_t free_inodes_count;
    uint32_t first_data_block;
    uint32_t blocks_per_group;
    uint32_t inodes_per_group;
    uint32_t inode_size;
    uint32_t first_ino;
    uint32_t groups;
    uint32_t desc_size;
    uint32_t feature_incompat;
    uint32_t feature_ro_compat;
};

struct ext2_stat {
    uint32_t ino;
    uint16_t mode;
    uint16_t links;
    uint32_t uid;
    uint32_t gid;
    uint64_t size;
    uint32_t atime;
    uint32_t ctime;
    uint32_t mtime;
    uint32_t blocks512;
    uint32_t flags;
};

struct ext2_info {
    uint32_t block_size;
    uint32_t blocks_count;
    uint32_t free_blocks;
    uint32_t inodes_count;
    uint32_t free_inodes;
    uint32_t first_ino;
    uint32_t max_name;
};

int  ext2_mount(struct ext2_fs *fs, const struct ext2_dev *dev, int readonly);
void ext2_umount(struct ext2_fs *fs);
int  ext2_sync(struct ext2_fs *fs);
int  ext2_statfs(struct ext2_fs *fs, struct ext2_info *info);
int  ext2_stat_ino(struct ext2_fs *fs, uint32_t ino, struct ext2_stat *st);
int  ext2_lookup(struct ext2_fs *fs, const char *path, int follow_final,
                 uint32_t *ino_out);
int  ext2_create(struct ext2_fs *fs, const char *path, uint32_t mode,
                 uint32_t uid, uint32_t gid, uint32_t *ino_out);
int  ext2_mkdir(struct ext2_fs *fs, const char *path, uint32_t mode,
                uint32_t uid, uint32_t gid, uint32_t *ino_out);
int  ext2_unlink(struct ext2_fs *fs, const char *path, int rmdir);
int  ext2_rename(struct ext2_fs *fs, const char *oldpath, const char *newpath);
int  ext2_symlink(struct ext2_fs *fs, const char *target, const char *path,
                  uint32_t uid, uint32_t gid);
int  ext2_link(struct ext2_fs *fs, const char *oldpath, const char *newpath);
int  ext2_readlink(struct ext2_fs *fs, uint32_t ino, char *buf, uint32_t cap);
int64_t ext2_read(struct ext2_fs *fs, uint32_t ino, uint64_t off,
                  void *buf, uint64_t len);
int64_t ext2_write(struct ext2_fs *fs, uint32_t ino, uint64_t off,
                   const void *buf, uint64_t len);
int  ext2_truncate(struct ext2_fs *fs, uint32_t ino, uint64_t len);
int  ext2_readdir(struct ext2_fs *fs, uint32_t dir_ino, uint32_t index,
                  char *name, uint32_t name_cap, uint32_t *child_ino,
                  uint32_t *child_mode, uint64_t *child_size);
int  ext2_chmod(struct ext2_fs *fs, uint32_t ino, uint32_t mode);
int  ext2_chown(struct ext2_fs *fs, uint32_t ino, uint32_t uid, uint32_t gid);

#endif
