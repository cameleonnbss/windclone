/* WindClone — boot messages ring buffer.
 * Drivers log through klog(): serial echo + a fixed ring of the most
 * recent LOG_MAX messages kept in kernel memory. Phase 5's debug shell
 * reads it back, so boot evidence survives even when nobody watched.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LOG_H
#define WINDCLONE_LOG_H

void log_init(void);
void klog(const char *fmt, ...);      /* log message + echo to serial */
void log_message(const char *fmt, ...); /* record only, no echo */
void log_dump_tail(int n);            /* print the n most recent messages */
int  log_entries(void);

/* Copy retained boot message `index` (0 = oldest retained) into `out`.
 * Returns 0 on success, -1 for an index outside 0..log_entries()-1. Used by
 * the shell's `dmesg` verb so the ring is readable after boot, not only on
 * the 5-second serial replay. */
int  log_copy_line(int index, char *out, int cap);

/* --- kernel error journal ---------------------------------------------
 * The boot log ring above is noisy and only keeps the last 48 messages, so a
 * fault or panic is pushed out within seconds. This second ring holds only
 * errors: panics, failed assertions, CPU exceptions and ring-3 faults, each
 * with the tick time it happened. It is separate from the boot ring so a
 * crash report stays readable long after the boot chatter has moved on, and
 * `errlog` / `errlog clear` in the shell read and reset it. */
void kerror(const char *fmt, ...);    /* record an error + echo to serial */
int  errlog_count(void);              /* entries currently retained       */
unsigned errlog_total(void);          /* entries recorded since clear     */
int  errlog_copy(int index, char *out, int cap); /* 0 = oldest retained; -1 bad index */
void errlog_clear(void);              /* empty the journal and reset total */
void errlog_selftest(void);           /* boot proof that the ring works   */

#endif
