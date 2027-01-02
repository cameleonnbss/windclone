/* WindClone — USB Mass Storage class (BOT + SCSI transparent), v0.1.925.
 *
 * The driver sits on the UHCI controller in uhci.c:
 *   - transport Bulk-Only (BOT): 31-byte CBW, data phase, 13-byte CSW;
 *   - SCSI commands used: TEST UNIT READY, INQUIRY, READ CAPACITY (10),
 *     READ (10), WRITE (10) and SYNCHRONIZE CACHE (10);
 *   - the namespace is exposed as ATA slot 5 (`usb0`) through the same
 *     ata_dev_info shape as ATA, AHCI and NVMe, so disk.c and FAT mount
 *     a USB key like any other disk.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_USBMSC_H
#define WINDCLONE_USBMSC_H

#include <stdint.h>
#include "ata.h"

/* Called by the UHCI enumeration when a class 0x08 / subclass 0x06 /
 * protocol 0x50 interface with bulk IN and OUT endpoints is found.
 * Returns 0 when the device answered INQUIRY and READ CAPACITY. */
int usbmsc_probe(uint8_t addr, uint8_t ep_in, uint8_t ep_out,
                 uint16_t mps_in, uint16_t mps_out,
                 uint16_t vid, uint16_t pid);

/* Called on port detach. Returns 1 when `addr` was the mass-storage device. */
int usbmsc_detach(uint8_t addr);

int usbmsc_present(void);
uint64_t usbmsc_sectors(void);
void usbmsc_get_info(struct ata_dev_info *out);
int usbmsc_read(uint64_t lba, uint32_t count, void *buf);
int usbmsc_write(uint64_t lba, uint32_t count, const void *buf);
int usbmsc_flush(void);

#endif
