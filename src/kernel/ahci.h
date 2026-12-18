/* WindClone — AHCI (SATA) controller driver, polled, one disk.
 *
 * Finds the first PCI device with class 0x010601, maps BAR5 (ABAR), selects a
 * port whose PxSSTS shows a SATA drive and PxSIG is the ATA signature, and
 * runs READ/WRITE DMA EXT and IDENTIFY through an in-memory command list,
 * command table and one 4 KiB DMA bounce page. It registers as disk slot 4
 * through ata.c so the existing disk manager and FAT stack use it unchanged.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AHCI_H
#define WINDCLONE_AHCI_H

#include <stdint.h>
#include "ata.h"

void ahci_init(void);
int ahci_present(void);
uint64_t ahci_sectors(void);
int ahci_read(uint64_t lba, uint32_t count, void *buf);
int ahci_write(uint64_t lba, uint32_t count, const void *buf);
int ahci_flush(void);

/* Fill out with the identified disk's model and geometry (present=1 when a
 * SATA disk answered). */
void ahci_get_info(struct ata_dev_info *out);

#endif
