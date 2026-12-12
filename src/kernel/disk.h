/* WindClone — persistent disk layer on top of the ATA driver.

 * Serialises the writable store (tmpfs) to a disk and restores it on boot,
 * so files, settings and the account survive a reboot when a disk is present.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DISK_H
#define WINDCLONE_DISK_H

#include <stdint.h>

void disk_init(void);   /* probe ATA, load persisted store if present */
void disk_save(void);   /* write the current store to disk */
int  disk_present(void);
void disk_format(void); /* wipe and initialise a disk for WindClone */

#endif
