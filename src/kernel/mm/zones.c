/* WindClone — zones memoire, statistiques et auto-test mm.
 * SPDX-License-Identifier: MIT
 */
#include "mm.h"
#include "pmm.h"
#include "buddy.h"
#include "kmalloc.h"
#include "paging.h"
#include "serial.h"
#include "string.h"

void panic(const char *why);

static int zones_ready;

void zones_init(void)
{
    zones_ready = 1;
    struct mm_zone_stats z[MM_ZONE_COUNT];
    zones_stats(z);
    serial_write("mm: zones ");
    for (int i = 0; i < MM_ZONE_COUNT; i++) {
        serial_write(z[i].name);
        serial_write(" total=");
        serial_write_dec(z[i].total_frames);
        serial_write(" free=");
        serial_write_dec(z[i].free_frames);
        if (i + 1 < MM_ZONE_COUNT)
            serial_write(" | ");
    }
    serial_write("\n");
}

void zones_stats(struct mm_zone_stats out[MM_ZONE_COUNT])
{
    if (!zones_ready)
        zones_init();
    uint64_t ram_end = pmm_total_frames() * FRAME_SIZE;
    uint64_t dma_end = MM_DMA_END < ram_end ? MM_DMA_END : ram_end;
    out[0].name = "DMA";
    pmm_range_stats(0, dma_end, &out[0].total_frames, &out[0].free_frames);
    out[1].name = "NORMAL";
    pmm_range_stats(dma_end, ram_end, &out[1].total_frames,
                    &out[1].free_frames);
}

void mm_selftest(void)
{
    uint64_t before = pmm_free_frames();

    /* Un bloc d'ordre 3 : 8 pages contigues alignees sur 32 KiB. */
    uint64_t block = pmm_alloc_order(3);
    if (block == 0 || (block & (8 * FRAME_SIZE - 1)) != 0)
        panic("mm: buddy n'a pas rendu un bloc ordre 3 aligne");
    if (pmm_free_frames() != before - 8)
        panic("mm: compteur free_frames faux apres alloc ordre 3");
    uint8_t *p = (uint8_t *)pmm_phys_to_virt(block);
    for (unsigned i = 0; i < 8 * FRAME_SIZE; i++)
        p[i] = (uint8_t)(0x5A ^ (i & 0xFF));
    for (unsigned i = 0; i < 8 * FRAME_SIZE; i++)
        if (p[i] != (uint8_t)(0x5A ^ (i & 0xFF)))
            panic("mm: le bloc buddy alloue se chevauche");

    /* Une page simple ne doit pas tomber dans le bloc encore occupe. */
    uint64_t one = pmm_alloc_frame();
    if (one == 0 || (one >= block && one < block + 8 * FRAME_SIZE))
        panic("mm: page simple allouee dans un bloc occupe");
    pmm_free_frame(one);
    pmm_free_order(block, 3);
    if (pmm_free_frames() != before)
        panic("mm: free_frames ne revient pas au niveau initial");

    /* Allocation sous 16 MiB (fenetre DMA) : allouer et liberer aussitot. */
    uint64_t low = pmm_alloc_frame_below(MM_DMA_END);
    if (low == 0 || low >= MM_DMA_END)
        panic("mm: allocation DMA hors de la zone DMA");
    pmm_free_frame(low);
    if (pmm_free_frames() != before)
        panic("mm: compteur faux apres allocation DMA");

    serial_write("mm: buddy selftest ok free=");
    serial_write_dec(pmm_free_frames());
    serial_write(" blocks o0=");
    serial_write_dec(buddy_free_blocks(0));
    serial_write(" o3=");
    serial_write_dec(buddy_free_blocks(3));
    serial_write("\n");
}

void mm_stats_print(void)
{
    struct mm_zone_stats z[MM_ZONE_COUNT];
    zones_stats(z);
    for (int i = 0; i < MM_ZONE_COUNT; i++) {
        serial_write("mmstats: zone ");
        serial_write(z[i].name);
        serial_write(" total_frames ");
        serial_write_dec(z[i].total_frames);
        serial_write(" free_frames ");
        serial_write_dec(z[i].free_frames);
        serial_write("\n");
    }
    serial_write("mmstats: buddy free");
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++) {
        uint64_t n = buddy_free_blocks(o);
        if (n == 0)
            continue;
        serial_write(" o");
        serial_write_dec((uint64_t)o);
        serial_write("=");
        serial_write_dec(n);
    }
    serial_write("\n");
    struct heap_stats h;
    heap_get_stats(&h);
    serial_write("mmstats: heap mapped ");
    serial_write_dec(h.mapped);
    serial_write(" live ");
    serial_write_dec(h.live_bytes);
    serial_write(" peak ");
    serial_write_dec(h.peak_bytes);
    serial_write(" alloc ");
    serial_write_dec(h.alloc_calls);
    serial_write(" free ");
    serial_write_dec(h.free_calls);
    serial_write("\n");
    serial_write("mmstats: memfree free_kb ");
    serial_write_dec(pmm_free_bytes() / 1024);
    serial_write(" total_kb ");
    serial_write_dec(pmm_total_bytes() / 1024);
    serial_write(" min_free_kb ");
    serial_write_dec(pmm_min_free_bytes() / 1024);
    serial_write(" heap_live ");
    serial_write_dec(h.live_bytes);
    serial_write("\n");
    serial_write("mmstats: protect null_guard=");
    serial_write(paging_translate(0) == 0 ? "ok" : "fail");
    serial_write(" user_nx=");
    serial_write(PTE_NX != 0 ? "ok" : "fail");
    serial_write("\n");
}
