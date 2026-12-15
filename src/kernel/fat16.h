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

#endif