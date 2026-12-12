/* WindClone — shutdown and reboot. See power.c. */
#ifndef WINDCLONE_POWER_H
#define WINDCLONE_POWER_H

/* Remove power through ACPI S5, with QEMU's PM port as a fallback. Does not
 * return when it works. */
void power_shutdown(void);

/* Reset through the 8042 controller, with a triple fault as the fallback. */
void power_reboot(void);

#endif
