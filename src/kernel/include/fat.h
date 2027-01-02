/* WindClone — FAT12/16/32 filesystem driver, multi-volume.

 * Each mounted volume is one FAT filesystem on one ATA disk (whole disk or an
 * MBR primary partition). The driver supports reading, writing, directories,
 * long file names, cluster chains of any length, and exact free-space counts.
 * Every metadata write is synchronised to all FAT copies and flushed to the
 * disk, so a clean shutdown or a reboot loses nothing.

 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_FAT_H
#define WINDCLONE_FAT_H

#include <stdint.h>

#define FAT_MAX_VOLUMES 8
#define FAT_NAME_MAX    128
#define FAT_CLUSTER_MAX 32768

/* Error codes match the WC_* ABI values where one exists. */
#define FAT_OK        0
#define FAT_EPERM    (-1)
#define FAT_ENOENT   (-2)
#define FAT_EIO      (-5)
#define FAT_EBUSY    (-16)
#define FAT_EEXIST   (-17)
#define FAT_ENOTEMPTY (-39)
#define FAT_ENOTDIR  (-20)
#define FAT_EISDIR   (-21)
#define FAT_EINVAL   (-22)
#define FAT_ENOSPC   (-28)
#define FAT_ENAMETOOLONG (-36)

struct fat_vol {
    int      used;
    int      ata_slot;
    uint32_t part_lba;
    uint32_t part_sectors;
    int      bits;              /* 12, 16 or 32 */
    uint32_t bytes_per_sector;  /* 512 */
    uint32_t sec_per_cluster;
    uint32_t cluster_bytes;
    uint32_t reserved_sectors;
    uint8_t  num_fats;
    uint32_t fat_lba;           /* absolute LBA of first FAT */
    uint32_t fat_sectors;       /* sectors per FAT */
    uint32_t root_lba;          /* absolute, FAT12/16 fixed root */
    uint32_t root_sectors;
    uint32_t root_cluster;      /* FAT32 root cluster */
    uint32_t data_lba;          /* absolute first data sector */
    uint32_t total_clusters;
    uint32_t used_clusters;
    uint64_t total_sectors;
    uint64_t total_bytes;
    uint32_t serial;
    uint32_t fsinfo_lba;        /* absolute, 0 if absent */
    uint32_t alloc_hint;
    char     label[12];
    char     type[9];
    char     letter;
    int      check_errors;       /* mount integrity check result */
    int      check_repaired;     /* harmless metadata copies repaired */
    int      read_only;          /* 1 while a mount is read-only (0.1.840) */
    int      stream_bulk;        /* flux d'ecriture ouverts : pas de flush par appel */
    /* one-sector FAT read cache (write-through) */
    uint8_t  fat_cache[512];
    uint32_t fat_cache_lba;
    int      fat_cache_valid;
};

struct fat_entry {
    char     name[FAT_NAME_MAX];
    uint32_t size;
    uint32_t first_cluster;
    uint8_t  attr;
    int      is_dir;
};

void fat_init(void);
int  fat_probe(int ata_slot, uint32_t part_lba, uint32_t part_sectors,
               struct fat_vol *out);
int  fat_mount(int ata_slot, uint32_t part_lba, uint32_t part_sectors);
void fat_unmount_all(void);
int  fat_volume_count(void);
struct fat_vol *fat_volume_at(int idx);
int  fat_find_letter(char letter);
int  fat_by_letter(char letter);
void fat_set_letter(int idx, char letter);
void fat_sync(int idx);
void fat_set_readonly(int idx, int ro);
int  fat_alloc_blocks(int vidx, uint32_t first_cluster);
int  fat_entry_alloc_blocks(int vidx, const struct fat_entry *e);
void fat_sync_all(void);

int  fat_list_dir(int vidx, const char *path, struct fat_entry *out, int max);
int  fat_stat(int vidx, const char *path, struct fat_entry *out);
int  fat_read_file(int vidx, const char *path, void *buf, uint32_t cap,
                   uint32_t *size_out);
int  fat_write_file(int vidx, const char *path, const void *data, uint32_t size);

/* Flux de fichier sans limite de taille (0.1.933) : ouvert pour lecture ou
 * ecriture, lu/ecrit a une position, la taille FAT est mise a jour a la
 * fermeture. Sert aux fichiers plus grands que le tampon VFS de 64 Kio
 * (ISO telechargee par wget, verification sha256sum). */
int  fat_stream_open(int vidx, const char *path, int write, int truncate,
                     int *handle_out, uint32_t *size_out);
int  fat_stream_read(int handle, uint64_t offset, void *buf, uint32_t len,
                     uint32_t *got_out);
int  fat_stream_write(int handle, uint64_t offset, const void *buf,
                      uint32_t len, uint32_t *written_out);
int  fat_stream_sync(int handle);
int  fat_stream_close(int handle);

int  fat_mkdir(int vidx, const char *path);
int  fat_mkdir_p(int vidx, const char *path);
int  fat_delete(int vidx, const char *path);
int  fat_rmdir(int vidx, const char *path);
int  fat_delete_tree(int vidx, const char *path);
int  fat_rename(int vidx, const char *from, const char *to);
int  fat_is_dir(int vidx, const char *path);
void fat_cache_stats(uint64_t *hits, uint64_t *misses);

#endif
