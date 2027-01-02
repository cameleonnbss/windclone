/* WindClone — liaison ext2 noyau : disques ATA bruts + montages (0.1.928).
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_EXT2DEV_H
#define WINDCLONE_EXT2DEV_H

#include <stdint.h>
#include "ext2.h"

#define EXT2_DEV_MAX 8

/* Monte le systeme de fichiers ext2 present sur la tranche [start, start+sectors)
 * du disque ATA slot. Renvoie un handle >= 0, ou un -WC_E* en cas d'erreur. */
int ext2dev_mount(int slot, uint32_t start, uint32_t sectors, int readonly);
void ext2dev_umount(int handle);
struct ext2_fs *ext2dev_fs(int handle);
int ext2dev_sync(int handle);
void ext2dev_set_readonly(int handle, int readonly);

#endif
