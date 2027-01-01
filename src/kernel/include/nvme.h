/* WindClone — NVMe (PCIe SSD) controller driver, polled, one namespace.
 *
 * Finds the first PCI device with class 0x010802 (mass storage, NVM, NVMe),
 * maps BAR0, brings the controller up through the ACPI-independent NVMe
 * initialization sequence (CC.EN reset, admin queues, Identify controller and
 * namespace 1, one I/O completion/submission queue pair) and runs read/write
 * and flush through the I/O queue. Data moves through one 4 KiB DMA bounce
 * frame. It registers as disk slot 5 through ata.c so the existing disk
 * manager, partition parser and FAT stack use it unchanged.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NVME_H
#define WINDCLONE_NVME_H

#include <stdint.h>
#include "ata.h"

void nvme_init(void);
int nvme_present(void);
uint64_t nvme_sectors(void);
int nvme_read(uint64_t lba, uint32_t count, void *buf);
int nvme_write(uint64_t lba, uint32_t count, const void *buf);
int nvme_flush(void);

/* Fill out with the identified namespace's model and geometry (present=1 when
 * an NVMe namespace answered with 512-byte sectors). */
void nvme_get_info(struct ata_dev_info *out);

#endif
