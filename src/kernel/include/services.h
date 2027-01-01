/* WindClone — services au demarrage (/etc/rc.d, /etc/rc.local, /etc/inittab). */
#ifndef WINDCLONE_SERVICES_H
#define WINDCLONE_SERVICES_H

/* Run /etc/rc.d/S* in numeric order and /etc/rc.local once at boot. */
void services_boot_run(void);

/* PID 1 supervisor tick: relaunch respawn entries from /etc/inittab. */
void services_supervise(void);

#endif
