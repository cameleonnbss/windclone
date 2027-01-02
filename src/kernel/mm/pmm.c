/* WindClone — physical frame allocator implementation.
 * SPDX-License-Identifier: MIT
 */
#include "pmm.h"
#include "buddy.h"
#include "serial.h"
#include "string.h"
#include "log.h"       /* kerror: report frame exhaustion in the error journal */
#include "spinlock.h"

/* Un seul verrou pour tout l'allocateur physique (bitmap + buddy) : deux
 * coeurs qui allouent et liberent en meme temps ne perdent ni ne doublent
 * aucune page. */
static spinlock_t pmm_lock = SPINLOCK_INIT;

void panic(const char *why);

/* Bitmap covers up to PMM_MAX_PHYS bytes of RAM. 1 bit per 4 KiB frame:
 * 4 GiB of RAM -> 1 MiB of bitmap. Anything above the cap is simply not
 * managed yet (we boot QEMU with 512 MiB; raise the cap when needed). */
#define PMM_MAX_PHYS (4ULL * 1024 * 1024 * 1024)
#define PMM_MAX_FRAMES (PMM_MAX_PHYS / FRAME_SIZE)

static uint8_t bitmap[PMM_MAX_FRAMES / 8];

static uint64_t hhdm;            /* HHDM offset, cached for translations   */
static uint64_t top_frame;       /* first frame *above* managed RAM        */
static uint64_t free_frames;     /* allocatable frames right now           */
static uint64_t min_free_frames; /* lowest free_frames seen since pmm_init */
static uint64_t total_frames;

static inline void set_used(uint64_t f)
{
    if (f < top_frame && !(bitmap[f / 8] & (1u << (f % 8)))) {
        bitmap[f / 8] |= (uint8_t)(1u << (f % 8));
        free_frames--;
        if (free_frames < min_free_frames)
            min_free_frames = free_frames;
    }
}

static inline void set_free(uint64_t f)
{
    if (f < top_frame && (bitmap[f / 8] & (1u << (f % 8)))) {
        bitmap[f / 8] &= (uint8_t)~(1u << (f % 8));
        free_frames++;
    }
}

void pmm_init(struct limine_memmap_response *memmap,
              uint64_t hhdm_offset,
              uint64_t kernel_virt_start, uint64_t kernel_virt_end)
{
    if (memmap == NULL)
        panic("pmm: bootloader gave us no memory map");
    hhdm = hhdm_offset;

    /* Start from "everything is used" and open holes only where the
     * firmware says the RAM is actually usable. */
    memset(bitmap, 0xFF, sizeof(bitmap));

    /* Boot proof: dump the real Limine memory map (bounded to 32 entries)
     * to the serial journal so the usable-RAM figure can be audited. */
    serial_write("pmm: memmap entries=");
    serial_write_dec(memmap->entry_count);
    serial_write("\n");
    for (uint64_t i = 0; i < memmap->entry_count && i < 32; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        serial_write("pmm: map ");
        serial_write_dec(i);
        serial_write(" type=");
        serial_write_dec(e->type);
        serial_write(" base=0x");
        serial_write_hex(e->base);
        serial_write(" len_kb=");
        serial_write_dec(e->length / 1024);
        serial_write("\n");
    }

    uint64_t highest = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE && e->base + e->length > highest)
            highest = e->base + e->length;
    }
    if (highest > PMM_MAX_PHYS)
        highest = PMM_MAX_PHYS;          /* cap; report below via serial */
    top_frame = (highest + FRAME_SIZE - 1) / FRAME_SIZE;
    total_frames = top_frame;

    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE)
            continue;                     /* reserved/bad: stay marked used */
        uint64_t base = e->base, end = e->base + e->length;
        if (end > PMM_MAX_PHYS)
            end = PMM_MAX_PHYS;
        /* frame-align the range inward: partial frames stay reserved */
        base = (base + FRAME_SIZE - 1) / FRAME_SIZE * FRAME_SIZE;
        end  = end / FRAME_SIZE * FRAME_SIZE;
        for (uint64_t a = base; a < end; a += FRAME_SIZE)
            set_free(a / FRAME_SIZE);
    }

    /* Reserve the first MiB: real-mode IVT, BIOS data area, the VGA
     * window at 0xB8000, and whatever the 16-bit world left there. */
    for (uint64_t f = 0; f < 0x100000 / FRAME_SIZE; f++)
        set_used(f);

    /* Reserve our own kernel image: virtual -> physical via the HHDM
     * (Limine loads it as one contiguous run, .bss included). */
    uint64_t kphys_start = kernel_virt_start - hhdm;
    uint64_t kphys_end   = kernel_virt_end - hhdm;
    kphys_start = kphys_start / FRAME_SIZE * FRAME_SIZE;
    kphys_end   = (kphys_end + FRAME_SIZE - 1) / FRAME_SIZE * FRAME_SIZE;
    for (uint64_t a = kphys_start; a < kphys_end; a += FRAME_SIZE)
        set_used(a / FRAME_SIZE);

    /* Toutes les reservations sont posees : ranger les pages libres en
     * blocs buddy (ordre 0..BUDDY_MAX_ORDER). Le repere de pmm reste la
     * source de verite pour free_frames et pour pmm_free_frames(). */
    buddy_init(hhdm, top_frame, bitmap, set_used, set_free);
    min_free_frames = free_frames;

    serial_write("pmm: frames=");
    serial_write_dec(total_frames);
    serial_write(" free=");
    serial_write_dec(free_frames);
    serial_write(" (bitmap covers ");
    serial_write_dec(PMM_MAX_PHYS / (1024 * 1024));
    serial_write(" MiB)\n");
}

uint64_t pmm_alloc_order(unsigned order)
{
    uint64_t irqf;
    spin_lock_irqsave(&pmm_lock, &irqf);
    uint64_t f = buddy_alloc_order((int)order);
    uint64_t free_now = free_frames;
    spin_unlock_irqrestore(&pmm_lock, irqf);
    if (f == 0) {
        if (order == 0)
            kerror("OOM pmm_alloc_frame exhausted (free %u frames)",
                   (unsigned)free_now);
        return 0;
    }
    return f * FRAME_SIZE;
}

void pmm_free_order(uint64_t phys, unsigned order)
{
    if (phys == 0)
        return;
    uint64_t irqf;
    spin_lock_irqsave(&pmm_lock, &irqf);
    buddy_free_order(phys / FRAME_SIZE, (int)order);
    spin_unlock_irqrestore(&pmm_lock, irqf);
}

uint64_t pmm_alloc_frame(void)
{
    return pmm_alloc_order(0);
}

uint64_t pmm_alloc_frame_below(uint64_t max_phys)
{
    uint64_t limit = max_phys / FRAME_SIZE;
    if (limit > top_frame)
        limit = top_frame;
    uint64_t irqf;
    spin_lock_irqsave(&pmm_lock, &irqf);
    uint64_t f = buddy_alloc_below(0, limit);
    spin_unlock_irqrestore(&pmm_lock, irqf);
    return f ? f * FRAME_SIZE : 0;
}

void pmm_free_frame(uint64_t phys)
{
    if (phys == 0)
        return;
    uint64_t f = phys / FRAME_SIZE;
    if (f >= top_frame)
        return;                           /* outside managed RAM: ignore */
    uint64_t irqf;
    spin_lock_irqsave(&pmm_lock, &irqf);
    buddy_free_order(f, 0);
    spin_unlock_irqrestore(&pmm_lock, irqf);
}

void *pmm_phys_to_virt(uint64_t phys)
{
    return (void *)(uintptr_t)(phys + hhdm);
}

uint64_t pmm_virt_to_phys(void *virt)
{
    return (uint64_t)(uintptr_t)virt - hhdm;
}

uint64_t pmm_total_frames(void) { return total_frames; }
uint64_t pmm_free_frames(void)  { return __atomic_load_n(&free_frames, __ATOMIC_RELAXED); }
uint64_t pmm_min_free_frames(void) { return __atomic_load_n(&min_free_frames, __ATOMIC_RELAXED); }
uint64_t pmm_total_bytes(void)  { return total_frames * FRAME_SIZE; }
uint64_t pmm_free_bytes(void)   { return pmm_free_frames() * FRAME_SIZE; }
uint64_t pmm_min_free_bytes(void) { return pmm_min_free_frames() * FRAME_SIZE; }

/* Statistiques par zone : compte les pages gerees et libres dans
 * [lo_phys, hi_phys). Utilise par mm/zones.c et la commande mmstats. */
void pmm_range_stats(uint64_t lo_phys, uint64_t hi_phys,
                     uint64_t *total, uint64_t *free_out)
{
    uint64_t lo = lo_phys / FRAME_SIZE;
    uint64_t hi = hi_phys / FRAME_SIZE;
    if (lo > top_frame) lo = top_frame;
    if (hi > top_frame) hi = top_frame;
    uint64_t t = hi > lo ? hi - lo : 0;
    uint64_t fr = 0;
    for (uint64_t f = lo; f < hi; f++)
        if (!(bitmap[f / 8] & (1u << (f % 8))))
            fr++;
    if (total) *total = t;
    if (free_out) *free_out = fr;
}
