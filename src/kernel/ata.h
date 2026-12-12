/* WindClone — ATA (IDE) PIO driver, primary channel, master device.

 * This is the smallest honest disk driver: programmed I/O, 28-bit LBA,
 * 512-byte sectors. It exists so the writable store can stop being the only
 * place a byte survives a reboot. It is not AHCI, not DMA, not NCQ, and it
 * does not pretend to be: one channel, one device, polling. A real driver
 * stack (PCI AHCI, NVMe) is a later phase.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ATA_H
#define WINDCLONE_ATA_H

#include <stdint.h>

/* 0 when no disk answered IDENTIFY on the primary master; 1 otherwise. */
int ata_present(void);

/* Total 512-byte sectors the device reports (0 if absent). */
uint64_t ata_sectors(void);

/* Read `count` sectors starting at LBA `lba` into `buf` (must hold
 * count*512 bytes). Returns 0 on success, -1 on error. */
int ata_read(uint64_t lba, uint32_t count, void *buf);

/* Write `count` sectors. Returns 0 on success. */
int ata_write(uint64_t lba, uint32_t count, const void *buf);

/* Probe the device. Call once during boot, before any read/write. */
void ata_init(void);

#endif
