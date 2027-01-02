/* WindClone — kernel performance counters and boot timing.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PERF_H
#define WINDCLONE_PERF_H

#include <stdint.h>

#define PERF_MAX_MARKS 32

/* Record the TSC at kernel entry. Must be the first thing kmain_c calls. */
void perf_start(void);

/* Store a named boot milestone (the name is a static string, not copied). */
void perf_mark(const char *name);

/* Calibrate the TSC against the PIT once interrupts are running. */
void perf_calibrate(void);

/* Print every boot milestone in milliseconds since perf_start(). */
void perf_report_boot(void);

/* Counters updated by the kernel. */
void perf_count_syscall(void);
void perf_count_ctx(uint64_t cycles);
void perf_count_frame(uint64_t ns);
void perf_note_frame(uint64_t cycles);

/* Microbenchmarks that need the graphics back buffer. */
void perf_bench(void);

/* Print the full report (`perf` shell command and the boot summary). */
void perf_report(void);

/* Benchmark interactif (commande shell `perfbench`) : rendu du bureau,
 * ouverture de fenetre, changement d'application et ecriture disque. */
void perf_run_bench(void);

uint64_t perf_rdtsc(void);
uint64_t perf_tsc_per_ms(void);

#endif
