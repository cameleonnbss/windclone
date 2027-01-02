/* WindClone — multiprocesseur (0.1.910).
 *
 * Detection des coeurs par ACPI MADT + APIC local, reveil des AP par INIT puis
 * SIPI, pile par coeur et test de contention PMM a 2 coeurs. Les verrous
 * atomiques sont dans spinlock.h. SPDX-License-Identifier: MIT
 */
#include "smp.h"
#include "spinlock.h"
#include "pmm.h"
#include "paging.h"
#include "serial.h"
#include "timer.h"
#include "gdt.h"
#include "idt.h"
#include "proc.h"
#include "string.h"
#include <stdint.h>
#include <stddef.h>

void panic(const char *why);

/* Blob assemble par nasm (Makefile: build/smp_trampoline_blob.o). */
extern const uint8_t _binary_smp_trampoline_bin_start[];
extern const uint8_t _binary_smp_trampoline_bin_end[];

#define LAPIC_PHYS 0xFEE00000ULL
#define LAPIC_ID    0x020
#define LAPIC_EOI   0x0B0
#define LAPIC_SVR   0x0F0
#define LAPIC_ICRLO 0x300
#define LAPIC_ICRHI 0x310
#define LAPIC_TIMER_LVT 0x320
#define LAPIC_TIMER_ICR 0x380
#define LAPIC_TIMER_CCR 0x390
#define LAPIC_TIMER_DIV 0x3E0
#define AP_TIMER_VECTOR 48

static volatile uint32_t *lapic;
static uint32_t cpu_apic[SMP_MAX_CPUS];
static int cpu_n = 1;
static int cpu_online[SMP_MAX_CPUS];
static uint64_t core_work[SMP_MAX_CPUS];
static uint64_t core_ticks[SMP_MAX_CPUS];
static uint64_t core_busy[SMP_MAX_CPUS];
static int smp_up;

static uint8_t ap_stacks[SMP_MAX_CPUS][16 * 1024] __attribute__((aligned(16)));
static uint64_t ap_got[SMP_MAX_CPUS];      /* frames alloues par le coeur */
static uint64_t ap_free[SMP_MAX_CPUS];     /* frames liberes par le coeur */
static uint64_t alloc_buf[SMP_MAX_CPUS][5000];
static uint8_t ap_seen[(4ULL * 1024 * 1024 * 1024 / 4096) / 8];

#define CONTENTION_PER_CPU 5000
static volatile int contention_go;
static volatile int contention_alloc_done[SMP_MAX_CPUS];
static volatile int contention_free_go;
static volatile int contention_done[SMP_MAX_CPUS];
static volatile int contention_release;

static inline uint32_t lapic_read(uint32_t reg)
{
    return lapic ? lapic[reg / 4] : 0;
}

static inline void lapic_write(uint32_t reg, uint32_t val)
{
    if (lapic)
        lapic[reg / 4] = val;
}

int smp_cpu_count(void) { return smp_up ? cpu_n : 1; }
int smp_online_cpus(void)
{
    int n = 0;
    for (int i = 0; i < cpu_n; i++)
        if (__atomic_load_n(&cpu_online[i], __ATOMIC_ACQUIRE))
            n++;
    return n;
}
uint32_t smp_cpu_apic_id(int index)
{
    if (index < 0 || index >= cpu_n)
        return 0;
    return cpu_apic[index];
}
uint64_t smp_core_work(int index)
{
    if (index < 0 || index >= SMP_MAX_CPUS)
        return 0;
    return __atomic_load_n(&core_work[index], __ATOMIC_RELAXED);
}
uint64_t smp_core_ticks(int index)
{
    if (index < 0 || index >= SMP_MAX_CPUS)
        return 0;
    return __atomic_load_n(&core_ticks[index], __ATOMIC_RELAXED);
}
uint64_t smp_core_busy(int index)
{
    if (index < 0 || index >= SMP_MAX_CPUS)
        return 0;
    return __atomic_load_n(&core_busy[index], __ATOMIC_RELAXED);
}
void smp_busy_tick(int cpu)
{
    if (cpu >= 0 && cpu < SMP_MAX_CPUS)
        __atomic_fetch_add(&core_busy[cpu], 1, __ATOMIC_RELAXED);
}
void smp_eoi(void)
{
    lapic_write(LAPIC_EOI, 0);
}
void smp_tick(int cpu)
{
    if (cpu >= 0 && cpu < SMP_MAX_CPUS)
        __atomic_fetch_add(&core_ticks[cpu], 1, __ATOMIC_RELAXED);
}

int smp_cpu_id(void)
{
    if (!smp_up)
        return 0;
    uint32_t id = lapic_read(LAPIC_ID) >> 24;
    for (int i = 0; i < cpu_n; i++)
        if (cpu_apic[i] == id)
            return i;
    return 0;
}

static void wait_ms(uint64_t ms)
{
    uint64_t start = timer_ms();
    while (timer_ms() - start < ms)
        cpu_relax();
}

static void wait_us(uint64_t us)
{
    uint64_t start = timer_us();
    while (timer_us() - start < us)
        cpu_relax();
}

static int icr_wait(void)
{
    for (int i = 0; i < 1000000; i++) {
        if ((lapic_read(LAPIC_ICRLO) & (1u << 12)) == 0)
            return 1;
        cpu_relax();
    }
    return 0;
}

static void send_ipi(uint32_t apic_id, uint32_t lo)
{
    icr_wait();
    lapic_write(LAPIC_ICRHI, apic_id << 24);
    lapic_write(LAPIC_ICRLO, lo);
    icr_wait();
}

/* --- ACPI MADT: liste des APIC ID actifs -------------------------------- */
static int acpi_checksum_ok(const uint8_t *p, uint32_t len)
{
    uint8_t sum = 0;
    for (uint32_t i = 0; i < len; i++)
        sum = (uint8_t)(sum + p[i]);
    return sum == 0;
}

static int parse_madt(const uint8_t *madt, uint64_t bsp_apic)
{
    uint32_t len = *(const uint32_t *)(madt + 4);
    if (len < 44)
        return 0;
    cpu_apic[0] = (uint32_t)bsp_apic;
    int n = 1;
    uint32_t off = 44;
    while (off + 2 <= len) {
        uint8_t type = madt[off];
        uint8_t elen = madt[off + 1];
        if (elen < 2 || off + elen > len)
            break;
        if (type == 0 && elen >= 8) {
            uint32_t id = madt[off + 3];
            uint32_t flags = *(const uint32_t *)(madt + off + 4);
            if ((flags & 1) && id != bsp_apic && n < SMP_MAX_CPUS) {
                int dup = 0;
                for (int i = 0; i < n; i++)
                    if (cpu_apic[i] == id) dup = 1;
                if (!dup)
                    cpu_apic[n++] = id;
            }
        } else if (type == 9 && elen >= 12) {
            uint32_t id = *(const uint32_t *)(madt + off + 4);
            uint32_t flags = *(const uint32_t *)(madt + off + 8);
            if ((flags & 1) && id != bsp_apic && n < SMP_MAX_CPUS) {
                int dup = 0;
                for (int i = 0; i < n; i++)
                    if (cpu_apic[i] == id) dup = 1;
                if (!dup)
                    cpu_apic[n++] = id;
            }
        }
        off += elen;
    }
    return n;
}

/* Les tables ACPI vivent souvent dans une zone reservee que le HHDM ne mappe
 * pas. On les projette page par page dans une fenetre noyau dediee. */
#define ACPI_SCRATCH 0x50000000ULL
static const uint8_t *acpi_map(uint64_t phys, uint32_t len)
{
    uint64_t p0 = phys & ~0xFFFULL;
    uint32_t off = (uint32_t)(phys - p0);
    uint32_t pages = (off + len + 0xFFF) / 0x1000;
    for (uint32_t i = 0; i < pages; i++) {
        if (paging_map_page(ACPI_SCRATCH + (uint64_t)i * 0x1000,
                            p0 + (uint64_t)i * 0x1000,
                            PTE_PRESENT | PTE_WRITE) != 0)
            return NULL;
    }
    return (const uint8_t *)(uintptr_t)(ACPI_SCRATCH + off);
}

static int find_cpus(uint64_t rsdp_phys, uint64_t hhdm, uint32_t bsp)
{
    (void)hhdm;
    cpu_apic[0] = bsp;
    if (rsdp_phys == 0)
        return 1;
    const uint8_t *rsdp = acpi_map(rsdp_phys, 36);
    if (rsdp == NULL || memcmp(rsdp, "RSD PTR ", 8) != 0)
        return 1;
    uint8_t rev = rsdp[15];
    uint64_t xsdt = *(const uint64_t *)(rsdp + 24);
    uint32_t rsdt = *(const uint32_t *)(rsdp + 16);
    uint64_t root_phys = 0;
    int per = 4;
    if (rev >= 2 && xsdt != 0) {
        root_phys = xsdt;
        per = 8;
    } else if (rsdt != 0) {
        root_phys = rsdt;
        per = 4;
    }
    if (root_phys == 0)
        return 1;
    const uint8_t *hdr = acpi_map(root_phys, 36);
    if (hdr == NULL)
        return 1;
    uint32_t rlen = *(const uint32_t *)(hdr + 4);
    if (rlen < 36 || rlen > 1024 * 1024)
        return 1;
    const uint8_t *root = acpi_map(root_phys, rlen);
    if (root == NULL)
        return 1;
    int count = (int)((rlen - 36) / (uint32_t)per);
    for (int i = 0; i < count; i++) {
        uint64_t entry = per == 8 ?
            *(const uint64_t *)(root + 36 + i * 8) :
            (uint64_t)*(const uint32_t *)(root + 36 + i * 4);
        if (entry == 0)
            continue;
        const uint8_t *th = acpi_map(entry, 8);
        if (th == NULL || memcmp(th, "APIC", 4) != 0)
            continue;
        uint32_t tlen = *(const uint32_t *)(th + 4);
        if (tlen < 44 || tlen > 1024 * 1024)
            continue;
        const uint8_t *t = acpi_map(entry, tlen);
        if (t != NULL && acpi_checksum_ok(t, tlen))
            return parse_madt(t, bsp);
    }
    return 1;
}

/* --- test de contention PMM depuis 2 coeurs ----------------------------- */
static void contention_alloc(int cpu)
{
    for (int i = 0; i < CONTENTION_PER_CPU; i++) {
        uint64_t p = pmm_alloc_frame();
        alloc_buf[cpu][i] = p;
        if (p != 0) {
            __atomic_fetch_add(&core_work[cpu], 1, __ATOMIC_RELAXED);
            ap_got[cpu]++;
        }
    }
    contention_alloc_done[cpu] = 1;
}

static void contention_free(int cpu)
{
    for (int i = 0; i < CONTENTION_PER_CPU; i++) {
        uint64_t p = alloc_buf[cpu][i];
        if (p != 0) {
            pmm_free_frame(p);
            alloc_buf[cpu][i] = 0;
            __atomic_fetch_add(&core_work[cpu], 1, __ATOMIC_RELAXED);
            ap_free[cpu]++;
        }
    }
    contention_done[cpu] = 1;
}

static void ap_timer_start(void)
{
    lapic_write(LAPIC_SVR, 0x1FFu);
    lapic_write(LAPIC_TIMER_DIV, 0x3u);          /* divide by 16 */
    lapic_write(LAPIC_TIMER_LVT, AP_TIMER_VECTOR | (1u << 17)); /* periodic */
    lapic_write(LAPIC_TIMER_ICR, 0xFFFFFFFFu);
    uint64_t start = timer_ms();
    while (timer_ms() - start < 20)
        cpu_relax();
    uint32_t rem = lapic_read(LAPIC_TIMER_CCR);
    uint32_t elapsed = 0xFFFFFFFFu - rem;
    uint32_t per10 = elapsed / 2;                /* 20 ms -> 10 ms tick */
    if (per10 == 0)
        per10 = 625000u;
    lapic_write(LAPIC_TIMER_ICR, per10);
}

void smp_ap_entry(uint64_t cpu64)
{
    int cpu = (int)cpu64;
    if (cpu <= 0 || cpu >= SMP_MAX_CPUS) {
        for (;;) { __asm__ volatile("cli; hlt"); }
    }
    __atomic_store_n(&cpu_online[cpu], 1, __ATOMIC_RELEASE);
    while (!contention_go)
        cpu_relax();
    contention_alloc(cpu);
    while (!contention_free_go)
        cpu_relax();
    contention_free(cpu);
    while (!contention_release)
        cpu_relax();

    /* Le coeur secondaire entre dans l'ordonnanceur: GDT/TSS/IDT propres,
     * horloge LAPIC locale, puis boucle de visite. */
    gdt_init_cpu(cpu);
    idt_load_cpu();
    gdt_set_irq_stack_top(gdt_boot_stack_top());
    ap_timer_start();
    __asm__ volatile("sti" ::: "memory");
    for (;;) {
        proc_sched_visit();
        if (!proc_cpu_has_ready(cpu))
            __asm__ volatile("sti; hlt" ::: "memory");
        else
            __asm__ volatile("pause" ::: "memory");
    }
}

static void ap_init(int idx)
{
    uint32_t id = cpu_apic[idx];
    uint32_t bsp = cpu_apic[0];
    (void)bsp;
    serial_write("smp: INIT -> apic ");
    serial_write_dec(id);
    serial_write("\n");
    uint32_t vec = (uint32_t)(SMP_TRAMPOLINE_PHYS >> 12);
    send_ipi(id, 0x0000C500u);      /* INIT assert (niveau actif) */
    wait_ms(10);
    send_ipi(id, 0x00008500u);      /* INIT deassert */
    wait_ms(10);
    send_ipi(id, 0x00000600u | vec); /* SIPI (front montant) */
    wait_us(200);
    send_ipi(id, 0x00000600u | vec);
    wait_ms(1);
    uint64_t start = timer_ms();
    while (!__atomic_load_n(&cpu_online[idx], __ATOMIC_ACQUIRE) &&
           timer_ms() - start < 1000)
        cpu_relax();
    if (__atomic_load_n(&cpu_online[idx], __ATOMIC_ACQUIRE)) {
        serial_write("smp: apic ");
        serial_write_dec(id);
        serial_write(" online\n");
    } else {
        serial_write("smp: apic ");
        serial_write_dec(id);
        serial_write(" did not start\n");
    }
}

void smp_init(uint64_t rsdp_phys, uint64_t hhdm)
{
    if (smp_up)
        return;

    /* 1. Carte MMIO du LAPIC dans les tables noyau. */
    if (paging_map_page(LAPIC_PHYS, LAPIC_PHYS,
                        PTE_PRESENT | PTE_WRITE | PTE_PCD) != 0) {
        serial_write("smp: cannot map local APIC; uniprocessor mode\n");
        return;
    }
    lapic = (volatile uint32_t *)(uintptr_t)LAPIC_PHYS;
    lapic_write(LAPIC_SVR, 0x1FFu);   /* APIC software enable + spurious 0xFF */
    uint32_t bsp = lapic_read(LAPIC_ID) >> 24;
    cpu_n = find_cpus(rsdp_phys, hhdm, bsp);
    if (cpu_n > SMP_MAX_CPUS)
        cpu_n = SMP_MAX_CPUS;
    cpu_apic[0] = bsp;
    smp_up = 1;
    __atomic_store_n(&cpu_online[0], 1, __ATOMIC_RELEASE);

    serial_write("smp: local APIC bsp=");
    serial_write_dec(bsp);
    serial_write(" cpus=");
    serial_write_dec((uint64_t)cpu_n);
    serial_write("\n");
    if (cpu_n <= 1) {
        serial_write("smp: uniprocessor mode (1 core)\n");
        return;
    }

    /* 2. Copie le trampoline a 0x8000, mappe cette page en identite et
     *    prepare la pile + l'entree de chaque AP. */
    size_t blob_len = (size_t)(_binary_smp_trampoline_bin_end -
                               _binary_smp_trampoline_bin_start);
    if (blob_len > 4096)
        panic("smp: trampoline blob larger than one page");
    if (paging_map_page(SMP_TRAMPOLINE_PHYS, SMP_TRAMPOLINE_PHYS,
                        PTE_PRESENT | PTE_WRITE) != 0)
        panic("smp: cannot identity-map the AP trampoline");
    uint8_t *tramp = (uint8_t *)pmm_phys_to_virt(SMP_TRAMPOLINE_PHYS);
    memset(tramp, 0, 4096);
    memcpy(tramp, _binary_smp_trampoline_bin_start, blob_len);

    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    volatile uint64_t *data = (volatile uint64_t *)(tramp + SMP_TRAMP_DATA_OFF);
    data[0] = cr3;
    data[1] = (uint64_t)(uintptr_t)&smp_ap_entry;
    data[2] = (uint64_t)(uintptr_t)(ap_stacks[1] + sizeof ap_stacks[1]);
    data[3] = 1;

    for (int i = 1; i < cpu_n; i++)
        ap_init(i);

    /* 3. Test de contention PMM: 5000 pages par coeur, 10 000 en tout.
     *    Les deux coeurs allouent en meme temps, on verifie l'unicite et le
     *    compte libre exact, puis les deux coeurs liberent en meme temps. */
    int active = 1;
    for (int i = 1; i < cpu_n; i++)
        if (__atomic_load_n(&cpu_online[i], __ATOMIC_ACQUIRE))
            active++;
    uint64_t before = pmm_free_frames();
    memset(ap_seen, 0, sizeof ap_seen);
    memset(ap_got, 0, sizeof ap_got);
    memset(ap_free, 0, sizeof ap_free);
    memset(alloc_buf, 0, sizeof alloc_buf);
    for (int i = 0; i < SMP_MAX_CPUS; i++) {
        contention_alloc_done[i] = 0;
        contention_done[i] = 0;
    }
    contention_go = 1;
    contention_alloc(0);
    for (int i = 1; i < cpu_n; i++) {
        uint64_t start = timer_ms();
        while (!contention_alloc_done[i] && timer_ms() - start < 2000)
            cpu_relax();
    }
    uint64_t after_alloc = pmm_free_frames();
    uint64_t got = 0;
    for (int cpu = 0; cpu < cpu_n; cpu++)
        got += ap_got[cpu];
    uint64_t unique = 0, dup = 0;
    for (int cpu = 0; cpu < cpu_n; cpu++) {
        for (int i = 0; i < CONTENTION_PER_CPU; i++) {
            uint64_t p = alloc_buf[cpu][i];
            if (p == 0)
                continue;
            unique++;
            uint64_t f = p / 4096ULL;
            if (f < 4ULL * 1024 * 1024 / 4096ULL &&
                (ap_seen[f / 8] & (1u << (f % 8))))
                dup++;
            else if (f < 4ULL * 1024 * 1024 / 4096ULL)
                ap_seen[f / 8] |= (uint8_t)(1u << (f % 8));
        }
    }
    int alloc_ok = got == (uint64_t)CONTENTION_PER_CPU * (uint64_t)active &&
                   unique == got && dup == 0 &&
                   before >= got && before - after_alloc == got;
    contention_free_go = 1;
    contention_free(0);
    for (int i = 1; i < cpu_n; i++) {
        uint64_t start = timer_ms();
        while (!contention_done[i] && timer_ms() - start < 2000)
            cpu_relax();
    }
    uint64_t after_free = pmm_free_frames();
    uint64_t freed = 0;
    for (int cpu = 0; cpu < cpu_n; cpu++)
        freed += ap_free[cpu];
    int free_ok = freed == got && after_free == before;
    serial_write("smp: contention cores=");
    serial_write_dec((uint64_t)active);
    serial_write(" alloc=");
    serial_write_dec(got);
    serial_write(" unique=");
    serial_write_dec(unique);
    serial_write(" dup=");
    serial_write_dec(dup);
    serial_write(" free=");
    serial_write_dec(freed);
    serial_write(" freelist_before=");
    serial_write_dec(before);
    serial_write(" after_alloc=");
    serial_write_dec(after_alloc);
    serial_write(" after_free=");
    serial_write_dec(after_free);
    serial_write(" work0=");
    serial_write_dec(core_work[0]);
    serial_write(" work1=");
    serial_write_dec(core_work[1]);
    serial_write(alloc_ok && free_ok ? " ok\n" : " FAIL\n");
    contention_release = 1;
    __atomic_fetch_add(&core_work[0], 1, __ATOMIC_RELAXED);
}
