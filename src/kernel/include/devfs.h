/* WindClone — devtmpfs node table (0.1.840).
 *
 * Built-in character devices (null, zero, full, random, urandom, tty) live
 * here beside block-device nodes built from the real ATA/AHCI disks and
 * their MBR/GPT partitions.  mknod adds a node to the same table; ls -l
 * reads the major/minor through struct wc_stat.  SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DEVFS_H
#define WINDCLONE_DEVFS_H

#include <stdint.h>

#define DEVFS_MAX 96
#define DEVFS_TYPE_CHAR  1
#define DEVFS_TYPE_BLOCK 2

#define DEVFS_KIND_NONE   0
#define DEVFS_KIND_NULL   1
#define DEVFS_KIND_ZERO   2
#define DEVFS_KIND_FULL   3
#define DEVFS_KIND_RANDOM 4
#define DEVFS_KIND_URANDOM 5
#define DEVFS_KIND_TTY    6
#define DEVFS_KIND_GENERIC 7

struct devfs_node {
    int      used;
    int      type;          /* DEVFS_TYPE_CHAR or DEVFS_TYPE_BLOCK */
    int      major;
    int      minor;
    int      kind;          /* character sub-kind                       */
    int      disk_slot;     /* block: ATA slot                          */
    uint32_t part_start;    /* block: absolute start LBA                */
    uint32_t part_sectors;  /* block: sector count                      */
    char     name[32];
};

void devfs_init(void);
void devfs_reset_blocks(void);
int  devfs_add_char(const char *name, int major, int minor, int kind);
int  devfs_add_block(const char *name, int major, int minor,
                     int slot, uint32_t start, uint32_t sectors);
int  devfs_remove(const char *path);
int  devfs_find(const char *path, struct devfs_node *out);
int  devfs_count(void);
int  devfs_at(int idx, char *name, int cap, struct devfs_node *out);

#endif
