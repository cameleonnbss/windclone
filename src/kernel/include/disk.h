/* WindClone — storage manager: ATA disks, FAT volumes, drive letters and the
 * persistent WindClone store.

 * The manager probes all ATA slots, mounts every FAT12/16/32 partition it
 * finds, assigns letters (C: = WindClone store, D: = first FAT volume, ...),
 * and only writes the WindClone persistence blob to a disk that is either
 * already formatted for it or blank. A disk holding a filesystem is never
 * overwritten by accident.

 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DISK_H
#define WINDCLONE_DISK_H

#include <stdint.h>
#include "fat.h"

#define VOLUME_MAX (1 + FAT_MAX_VOLUMES)
#define DISK_HW_MAX 8
#define DISK_PART_MAX 32

struct wc_disk_info {
    int      slot;
    char     name[8];       /* sda, sdb ... */
    uint64_t sectors;
    char     model[41];
};

struct wc_part_info {
    char     name[16];      /* sda1 ... */
    int      slot;
    int      index;         /* entry slot (MBR 0..3, GPT 0..n) */
    uint32_t start;
    uint32_t sectors;
    uint8_t  type;          /* MBR type byte, 0xEE for GPT */
    uint8_t  gpt;
    uint8_t  type_guid[16];
};

struct wc_volume_info {
    char     letter;
    char     label[16];
    char     fstype[12];
    uint64_t total_bytes;
    uint64_t free_bytes;
    int      kind;          /* 0 = WindClone store (C:), 1 = FAT volume */
    int      fat_index;     /* index into fat_volume_at(), or -1 */
    int      ata_slot;      /* ATA slot, or -1 for the RAM store */
    uint64_t sectors;
};

void disk_init(void);        /* probe ATA + FAT volumes, load persisted store */
void disk_save(void);        /* write the current store to the data disk */
int  disk_present(void);     /* a WindClone data disk is selected */
void disk_format(void);      /* initialise the selected safe data disk */
void disk_sync_all(void);    /* flush FAT volumes and save the store */
void disk_probe_volumes(void);

int  volume_count(void);
int  volume_get(int i, struct wc_volume_info *out);
int  volume_by_letter(char letter, struct wc_volume_info *out);

/* Syntax check for "X:" / "X:/..." paths. Returns 1 and sets letter/rest. */
int  volume_is_drive_path(const char *path, char *letter, const char **rest);

int  disk_hw_count(void);
int  disk_hw_get(int i, struct wc_disk_info *out);
int  disk_part_count(void);
int  disk_part_get(int i, struct wc_part_info *out);
int  disk_find_dev(const char *dev, int *slot, uint32_t *start,
                   uint32_t *sectors, int *is_part);
void disk_rescan(void);
void disk_reload_volumes(void);
void disk_volumes_refresh(void);
int  disk_ata_count(void);
int  disk_data_slot(void);
/* Forget the mounted data disk after the installer wrote a raw image over it,
 * so a later sync or shutdown cannot put the store header back over sector 0. */
void disk_detach_for_install(void);

/* WindClone data partition (MBR type 0x99) support. The installer writes a
 * second MBR partition holding the persistent store; the boot fsck validates
 * the header and index and reports corruption through disk_boot_message(). */
uint64_t disk_store_base(void);
uint64_t disk_store_sectors(void);
int  disk_has_data_partition(void);
const char *disk_boot_message(void);
int  disk_was_corrupt(void);

/* Recovery console helpers (recovery.flag boot entry):
 *  - disk_recovery_fsck(): validate the store on disk, drop invalid index
 *    entries and rewrite a clean header/index (returns files kept, -1 if no
 *    store was found);
 *  - disk_recovery_restore_mbr(): rebuild the MBR entry 2 (type 0x99) that
 *    points at the store, keeping the boot code, and refresh the backup;
 *  - disk_recovery_repair_boot(): restore the MBR from the backup written by
 *    the installer at LBA start-1. */
void disk_set_recovery_mode(int on);   /* skip the automatic fsck save at boot */
int disk_recovery_fsck(void);
int disk_recovery_restore_mbr(uint64_t *start_out, uint64_t *sectors_out);
int disk_recovery_repair_boot(uint64_t *start_out, uint64_t *sectors_out);

#endif
