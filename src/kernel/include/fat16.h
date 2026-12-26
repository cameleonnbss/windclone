/* WindClone — minimal FAT16 reader (read-only).

 * Reads the boot sector, FAT and root directory of the ATA disk and prints
 * them through the serial line. No write support, no mount, no caching.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_FAT16_H
#define WINDCLONE_FAT16_H

#include <stdint.h>

/* Returns 1 if a FAT16 filesystem is present on the disk. */
int fat16_present(void);

/* Print FS info and root directory listing to serial. */
void fat16_print(void);

/* Probe the disk. Call after ata_init(). */
void fat16_init(void);

/* Write support (FAT16 root directory only). Returns 0 on success. */
int fat16_write_file(const char *name83, const void *data, uint32_t size);
int fat16_delete(const char *name83);
int fat16_mkdir(const char *name83);

/* Read a root file into buf (up to cap bytes). Returns bytes read or -1. */
int fat16_read_file(const char *name, char *buf, int cap);
/* Write/replace a root text file. Returns 0 on success. */
int fat16_write_text(const char *name, const char *text);

/* Subdirectory support. */
int fat16_list_dir(const char *path);
int fat16_mkdir_p(const char *path);
int fat16_write_file_p(const char *path, const void *data, uint32_t size);
int fat16_delete_p(const char *path);

/* Read a file at a path (may be in a subdirectory). Returns bytes read or -1. */
int fat16_read_file_p(const char *path, char *buf, int cap);

/* List entry names in a directory (cluster 0 = root). Returns count. */
int fat16_list_names(uint16_t dir_cluster, char names[][64], int max);

/* Resolve a directory path to its first cluster. 0 = root. Returns 0 on success. */
int fat16_resolve_dir(const char *path, uint16_t *cluster);

#endif