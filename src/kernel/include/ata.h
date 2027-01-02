/* WindClone — ATA (IDE) PIO driver: both channels, master and slave.

 * Programmed I/O, 28-bit and 48-bit LBA, 512-byte sectors, polling with
 * timeouts. Slots are fixed: 0 primary master, 1 primary slave, 2 secondary
 * master, 3 secondary slave. Each device is probed independently so a disk
 * that does not answer never hides the one beside it.

 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ATA_H
#define WINDCLONE_ATA_H

#include <stdint.h>

#define ATA_MAX_DEV 5   /* 0..3 PIO, slot 4 = AHCI SATA disk */

struct ata_dev_info {
    int      present;
    int      channel;       /* 0 primary, 1 secondary */
    int      slave;         /* 0 master, 1 slave */
    int      lba48;
    uint64_t sectors;       /* 512-byte sectors */
    char     model[41];
};

/* Probe all four slots. Call once during boot. */
void ata_init(void);
void ata_rescan(void);   /* probe slots that were absent (hotplug, 0.1.840) */

/* Fixed slot 0..3 (primary master, primary slave, secondary master,
 * secondary slave). */
int ata_dev_present(int slot);
const struct ata_dev_info *ata_dev(int slot);
uint64_t ata_dev_sectors(int slot);
const char *ata_dev_slot_name(int slot);

/* Number of answering ATA (non-ATAPI) disks, and the first present slot. */
int ata_disk_count(void);
int ata_first_slot(void);

int ata_dev_read(int slot, uint64_t lba, uint32_t count, void *buf);
int ata_dev_write(int slot, uint64_t lba, uint32_t count, const void *buf);
/* Ecriture sans FLUSH CACHE par appel : le volume FAT en gros flux groupe
 * les ecritures et ne flushe qu'a la synchronisation (0.1.933). */
int ata_dev_write_bulk(int slot, uint64_t lba, uint32_t count, const void *buf);
int ata_dev_flush(int slot);

/* Compatibility single-disk helpers (first present ATA disk). */
int ata_present(void);
uint64_t ata_sectors(void);
int ata_read(uint64_t lba, uint32_t count, void *buf);
int ata_write(uint64_t lba, uint32_t count, const void *buf);

#endif
