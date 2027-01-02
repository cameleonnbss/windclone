/* WindClone — services au demarrage (/etc/rc.d, /etc/rc.local, /etc/inittab). */
#ifndef WINDCLONE_SERVICES_H
#define WINDCLONE_SERVICES_H

/* Run /etc/rc.d/S* in numeric order and /etc/rc.local once at boot. */
void services_boot_run(void);

/* PID 1 supervisor tick: relaunch respawn entries from /etc/inittab. */
void services_supervise(void);

/* Arret des services avant extinction/redemarrage : tue les processus
 * respawn et execute /etc/rc.shutdown s'il existe. */
void services_shutdown(void);

#endif
