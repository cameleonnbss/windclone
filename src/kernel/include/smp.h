/* WindClone — multiprocesseur (APIC local, INIT/SIPI, verrous) (0.1.910). */
#ifndef WINDCLONE_SMP_H
#define WINDCLONE_SMP_H

#include <stdint.h>

#define SMP_MAX_CPUS 8
#define SMP_TRAMPOLINE_PHYS 0x8000ULL
#define SMP_TRAMP_DATA_OFF 0x800

void smp_init(uint64_t rsdp_phys, uint64_t hhdm);
int  smp_cpu_count(void);
int  smp_cpu_id(void);
uint32_t smp_cpu_apic_id(int index);
uint64_t smp_core_work(int index);
uint64_t smp_core_ticks(int index);
uint64_t smp_core_busy(int index);
void smp_busy_tick(int cpu);
void smp_eoi(void);
int  smp_online_cpus(void);

/* Compteur de ticks par coeur, visible par /proc/cpuinfo et top. */
void smp_tick(int cpu);

#endif
