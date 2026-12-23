/* WindClone — recovery console (boot entry with recovery.flag).
 * Full-screen tool on the serial/graphics console: fsck of the store, boot
 * repair from the MBR backup, restore of the 0x99 MBR entry, reboot.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_RECOVERY_H
#define WINDCLONE_RECOVERY_H

void recovery_run(void);

#endif
