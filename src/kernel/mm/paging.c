/* WindClone — page table management implementation.
 * SPDX-License-Identifier: MIT
 */
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"
#include "usermode.h"   /* USER_BASE / USER_ADDR_LIMIT for the clone window */
#include "smp.h"

void panic(const char *why);

#define VGA_PHYS 0xB8000ULL          /* classic text-mode MMIO window */

static int pcpu(void)
{
    int c = smp_cpu_id();
    return (c >= 0 && c < SMP_MAX_CPUS) ? c : 0;
}
static uint64_t *p4_per_cpu[SMP_MAX_CPUS];  /* walker per core */
static uint64_t *p4_kernel;                  /* boot table, kept for cloning */
#define p4 (p4_per_cpu[pcpu()])

/* When non-NULL, next_table() reports every frame it newly allocates here so
 * the caller can free a whole private tree by list. See paging.h. */
static uint64_t *tbl_sink_per_cpu[SMP_MAX_CPUS];
static unsigned  *tbl_sink_n_per_cpu[SMP_MAX_CPUS];
static unsigned   tbl_sink_cap_per_cpu[SMP_MAX_CPUS];
#define tbl_sink (tbl_sink_per_cpu[pcpu()])
#define tbl_sink_n (tbl_sink_n_per_cpu[pcpu()])
#define tbl_sink_cap (tbl_sink_cap_per_cpu[pcpu()])

static void sink_add(uint64_t phys);

static inline uint64_t idx(uint64_t virt, int level)
{
    /* level 4 = P4 slot .. level 1 = P1 (leaf) table slot */
    return (virt >> (12 + 9 * (level - 1))) & 0x1FF;
}

/* Return a zeroed, freshly allocated table; hang it on `slot`.
 *
 * `flags` is the leaf's flag set: the USER bit has to be set on every
 * level of the walk, not just the leaf, or a ring-3 access to a mapping
 * that looks perfectly valid faults anyway. Linux walks the same way and
 * ORs the bit in for exactly this reason. */
static uint64_t *next_table(uint64_t *slot, int level, uint64_t flags)
{
    uint64_t need_user = (flags & PTE_USER) ? PTE_USER : 0;

    if (*slot & PTE_PRESENT) {
        if (*slot & PTE_PS)
            panic("paging: a huge page blocks our 4 KiB mapping path");
        if (need_user)
            *slot |= PTE_USER;
        return pmm_phys_to_virt(*slot & PTE_ADDR_MASK);
    }
    uint64_t phys = pmm_alloc_frame();
    if (phys == 0)
        return NULL;                 /* caller fails cleanly, no panic */
    sink_add(phys);                  /* private node: whoever is building owns it */
    uint64_t *tbl = pmm_phys_to_virt(phys);
    memset(tbl, 0, FRAME_SIZE);
    *slot = phys | PTE_PRESENT | PTE_WRITE | need_user;
    (void)level;
    return tbl;
}

int paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags)
{
    virt &= ~0xFFFULL;
    phys &= PTE_ADDR_MASK;

    uint64_t *tbl = p4;
    tbl = next_table(&tbl[idx(virt, 4)], 4, flags);
    if (tbl == NULL) return -1;
    tbl = next_table(&tbl[idx(virt, 3)], 3, flags);
    if (tbl == NULL) return -1;
    tbl = next_table(&tbl[idx(virt, 2)], 2, flags);
    if (tbl == NULL) return -1;
    tbl[idx(virt, 1)] = phys | flags | PTE_PRESENT;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

void paging_unmap_page(uint64_t virt)
{
    virt &= ~0xFFFULL;
    uint64_t *tbl = p4;
    /* if any level is missing there is nothing to unmap */
    for (int level = 4; level >= 2; level--) {
        uint64_t slot = tbl[idx(virt, level)];
        if (!(slot & PTE_PRESENT))
            return;
        tbl = pmm_phys_to_virt(slot & PTE_ADDR_MASK);
    }
    tbl[idx(virt, 1)] = 0;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

/* Walk to the entry that actually covers `virt`: the 4 KiB leaf, or the huge
 * page table entry that maps it directly. *shift_out counts the low address
 * bits that entry leaves free to the address itself - 12 for a 4 KiB leaf, 21
 * for a 2 MiB page, 30 for a 1 GiB one - which is what makes the physical
 * address reconstructable for either. Returns 0 on an absent slot. */
static uint64_t walk(uint64_t virt, int *shift_out)
{
    uint64_t *tbl = p4;
    /* descend P4 -> P3 -> P2 (levels 4..2); level 1 is the leaf table */
    for (int level = 4; level >= 2; level--) {
        uint64_t slot = tbl[idx(virt, level)];
        if (!(slot & PTE_PRESENT))
            return 0;
        if (slot & PTE_PS) {
            /* huge page (1 GiB at P3, 2 MiB at P2): resolve in place */
            *shift_out = 12 + 9 * (level - 1);
            return slot;
        }
        tbl = pmm_phys_to_virt(slot & PTE_ADDR_MASK);
    }
    uint64_t leaf = tbl[idx(virt, 1)];
    if (!(leaf & PTE_PRESENT))
        return 0;
    *shift_out = 12;
    return leaf;
}

uint64_t paging_translate(uint64_t virt)
{
    int shift;
    uint64_t entry = walk(virt, &shift);
    if (entry == 0)
        return 0;
    uint64_t mask = (1ULL << shift) - 1;
    return (entry & ~mask & PTE_ADDR_MASK) | (virt & mask);
}

/* The live entry for `virt`, flags included, or 0 when unmapped. Kept beside
 * paging_translate() because both walk the same way, and it is the flag bits a
 * caller wants: the address tells you a page exists, only the flags say
 * whether writing to it is allowed. A huge page reports the table entry that
 * covers it, which carries the same P|W|U bits. */
uint64_t paging_flags(uint64_t virt)
{
    int shift;
    return walk(virt, &shift);
}

void paging_init(void)
{
    /* 0. Enable EFER.NXE so the NX bit in leaf entries is honoured. */
    uint32_t efer_lo, efer_hi;
    __asm__ volatile("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080u));
    if (!(efer_lo & (1u << 11))) {
        efer_lo |= (1u << 11);
        __asm__ volatile("wrmsr" : : "c"(0xC0000080u), "a"(efer_lo), "d"(efer_hi));
    }

    /* 1. Where is Limine's P4 right now? CR3 holds its physical base. */
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    uint64_t *limine_p4 = pmm_phys_to_virt(cr3 & PTE_ADDR_MASK);

    /* 2. Our own P4. Copy ONLY the higher half (slots 256..511): that
     *    keeps the kernel + HHDM mapped exactly as Limine set them up,
     *    while the whole lower half becomes ours to hand out. Leaving
     *    virtual page 0 unmapped gives us a free NULL-pointer trap. */
    uint64_t p4_phys = pmm_alloc_frame();
    if (p4_phys == 0)
        panic("paging: no frame for the new P4");
    p4 = pmm_phys_to_virt(p4_phys);
    p4_kernel = p4;                  /* the pristine view every clone copies */
    memset(p4, 0, FRAME_SIZE);
    for (int i = 256; i < 512; i++)
        p4[i] = limine_p4[i];
    for (int c = 1; c < SMP_MAX_CPUS; c++)
        p4_per_cpu[c] = p4_kernel;

    /* 3. Go live with our tables. */
    __asm__ volatile("mov %0, %%cr3" : : "r"(p4_phys) : "memory");

    /* 4. Map the VGA text buffer at virtual 0xB8000. It is MMIO, not
     *    RAM: the Limine HHDM deliberately does not cover it, so this
     *    is the first device we page in ourselves (PCD = uncached). */
    paging_map_page(VGA_PHYS, VGA_PHYS, PTE_PRESENT | PTE_WRITE | PTE_PCD);

    serial_write("paging: own P4 live; vga window mapped at 0xB8000\n");

    /* 5. Prove the machinery works before anyone trusts it. */
    if (paging_translate(VGA_PHYS) != VGA_PHYS)
        panic("paging: self-check of the VGA mapping failed");
    if (paging_translate(0) != 0)
        panic("paging: NULL page unexpectedly mapped");
    serial_write("paging: self-checks passed (VGA translates, NULL page traps)\n");
}

/* --- per-process address spaces --------------------------------------- */

/* Report a freshly allocated private frame to whoever is building a process.
 * A no-op when no sink is installed (the shell and boot paths). */
static void sink_add(uint64_t phys)
{
    if (tbl_sink && tbl_sink_n && *tbl_sink_n < tbl_sink_cap)
        tbl_sink[(*tbl_sink_n)++] = phys;
}

void paging_set_working(uint64_t *virt_p4)
{
    p4 = virt_p4;
}

uint64_t *paging_get_working(void)
{
    return p4;
}

void paging_switch(uint64_t cr3_phys)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(cr3_phys) : "memory");
}

uint64_t paging_kernel_cr3(void)
{
    return pmm_virt_to_phys(p4_kernel);
}

void paging_use_kernel(void)
{
    p4 = p4_kernel;
    paging_switch(pmm_virt_to_phys(p4_kernel));
}

void paging_set_table_sink(uint64_t *sink, unsigned *count, unsigned cap)
{
    tbl_sink = sink;
    tbl_sink_n = count;
    tbl_sink_cap = cap;
}

void paging_free_table_frames(const uint64_t *tables, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (tables[i] != 0)
            pmm_free_frame(tables[i]);
}

/* Build a fresh P4 that sees the kernel exactly as boot did, but owns an
 * empty private copy of the user window. See the header for why the copy is
 * wholesale and only the 0..2 GiB branch is split. */
uint64_t paging_clone_address_space(void)
{
    uint64_t p4_phys = pmm_alloc_frame();
    if (p4_phys == 0)
        return 0;                    /* caller frees any sunk tables, no panic */
    uint64_t *np = pmm_phys_to_virt(p4_phys);
    memcpy(np, p4_kernel, FRAME_SIZE);
    sink_add(p4_phys);

    /* P4[0] spans the entire low half: the VGA leaf and the user window both
     * live under it, so sharing it by reference would let a process overwrite
     * another's pages. Split it - copy the PDPT, keep it writable for ring 3. */
    uint64_t l3_phys = pmm_alloc_frame();
    if (l3_phys == 0)
        return 0;
    uint64_t *l3 = pmm_phys_to_virt(l3_phys);
    memcpy(l3, pmm_phys_to_virt(p4_kernel[0] & PTE_ADDR_MASK), FRAME_SIZE);
    np[0] = l3_phys | PTE_PRESENT | PTE_WRITE | PTE_USER;
    sink_add(l3_phys);

    /* The PD under l3[0] covers 0..1 GiB: VGA sits at PD index 0, the user
     * base (4 MiB) at index 2. Copy the PD, then clear everything from the
     * user base up. The VGA entry stays pointed at the kernel's own table. */
    if (l3[0] & PTE_PRESENT) {
        uint64_t l2_phys = pmm_alloc_frame();
        if (l2_phys == 0)
            return 0;
        uint64_t *l2 = pmm_phys_to_virt(l2_phys);
        memcpy(l2, pmm_phys_to_virt(l3[0] & PTE_ADDR_MASK), FRAME_SIZE);
        for (uint64_t i = (USER_BASE >> 21); i < 512; i++)
            l2[i] = 0;               /* forget the kernel's view of the window */
        l3[0] = l2_phys | PTE_PRESENT | PTE_WRITE | PTE_USER;
        sink_add(l2_phys);
    }

    /* l3[1] covers 1..2 GiB, wholly inside the window: drop it outright so
     * the loader rebuilds that branch private. USER_ADDR_LIMIT stops at 2 GiB
     * so no higher l3 index can ever be a user address. */
    l3[1] = 0;

    return p4_phys;
}
