/* WindClone — banc d'essai memoire noyau : slabs + buddy (0.1.840).
 *
 * SPDX-License-Identifier: MIT
 */
#include "heapbench.h"
#include "kmalloc.h"
#include "pmm.h"
#include "buddy.h"
#include "perf.h"
#include "serial.h"
#include "string.h"

#define SLAB_SLOTS   512
#define SLAB_OPS     4096
#define SLAB_LIVE_MAX (2500ULL * 1024)   /* octets demandes vivants max */
#define BUDDY_SLOTS  512
#define BUDDY_OPS    4096
#define BUDDY_PAGES_MAX 1600             /* pages vivantes max (6,4 Mio) */
#define FRAME_RESERVE 900                /* cadres jamais consommes par le banc */

struct slab_slot {
    void *ptr;
    uint32_t req;
};

struct buddy_slot {
    uint64_t phys;
    int order;
};

static uint64_t rng_state = 0x9E3779B97F4A7C15ULL;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static void put_dec(uint64_t v)
{
    serial_write_dec(v);
}

/* Microsecondes avec deux decimales : cycles * 100000 / (cycles par ms). */
static void put_us100(uint64_t cycles)
{
    uint64_t per_ms = perf_tsc_per_ms();
    if (per_ms == 0) {
        serial_write("0.00");
        return;
    }
    uint64_t c = cycles * 100000ULL / per_ms;
    put_dec(c / 100);
    serial_write(".");
    put_dec(c % 100);
}

/* Pourcentage avec deux decimales (centiemes). */
static void put_pct100(uint64_t num, uint64_t den)
{
    if (den == 0) {
        serial_write("0.00");
        return;
    }
    uint64_t c = num * 10000ULL / den;
    put_dec(c / 100);
    serial_write(".");
    if (c % 100 < 10)
        serial_write("0");
    put_dec(c % 100);
}

/* 99e percentile (pire cas robuste) d'un histogramme par puissances de deux :
 * borne basse du seau ou le cumul atteint 99 % des appels. */
static uint64_t hist_p99(const uint32_t *hist, uint64_t total)
{
    if (total == 0)
        return 0;
    uint64_t target = (total * 99ULL + 99ULL) / 100ULL;
    if (target == 0)
        target = 1;
    uint64_t acc = 0;
    for (int b = 0; b < 64; b++) {
        acc += hist[b];
        if (acc >= target)
            return b < 1 ? 1ULL : (1ULL << b);
    }
    return 0;
}

static void hist_add(uint32_t *hist, uint64_t dt)
{
    int b = dt ? 63 - __builtin_clzll(dt) : 0;
    hist[b]++;
}

static uint32_t pick_slab_size(void)
{
    static const uint32_t small[] = {
        8, 12, 16, 20, 24, 32, 40, 48, 64, 80, 96, 128, 160, 192,
        256, 320, 384, 512, 640, 768, 1024, 1280, 1536, 2048, 2560, 3072,
    };
    static const uint32_t medium[] = {
        4096, 5000, 6144, 8192, 10000, 12288, 16384, 20480, 24576, 28672, 32768,
    };
    static const uint32_t large[] = {
        65536, 70000, 98304, 131072, 196608,
    };
    uint64_t r = rng_next() % 100;
    if (r < 72)
        return small[(rng_next() % (sizeof small / sizeof small[0]))];
    if (r < 95)
        return medium[(rng_next() % (sizeof medium / sizeof medium[0]))];
    return large[(rng_next() % (sizeof large / sizeof large[0]))];
}

/* Fragmentation du tas mesuree pendant le banc : part des octets mappes pour
 * le tas qui ne portent pas de charge utile vivante (creux des slabs, arrondi
 * aux pages des blocs). Les pages rendues au buddy quand un slab ou un bloc
 * est libere ne sont plus mappees et ne comptent donc pas comme du gaspillage.
 * Les octets de depart (etat du noyau avant le banc) sont retires. */
static uint64_t heap_frag_pct(const struct heap_stats *base,
                              const struct heap_stats *h)
{
    uint64_t mapped = h->mapped > base->mapped ? h->mapped - base->mapped : 0;
    uint64_t live = h->live_bytes > base->live_bytes
        ? h->live_bytes - base->live_bytes : 0;
    if (mapped == 0)
        return 0;
    uint64_t waste = mapped > live ? mapped - live : 0;
    return waste * 100ULL / mapped;
}

static int slab_bench(void)
{
    static struct slab_slot slots[SLAB_SLOTS];
    memset(slots, 0, sizeof slots);
    uint64_t free0 = pmm_free_frames();
    struct heap_stats start;
    heap_get_stats(&start);

    uint64_t live_req = 0, allocs = 0, frees = 0, fails = 0;
    uint64_t alloc_cyc = 0, alloc_max = 0, alloc_max_sz = 0;
    uint64_t free_cyc = 0, free_max = 0;
    uint64_t worst_frag = 0;
    uint32_t alloc_hist[64];
    memset(alloc_hist, 0, sizeof alloc_hist);

    for (int op = 0; op < SLAB_OPS; op++) {
        int occupied = 0;
        for (int i = 0; i < SLAB_SLOTS; i++)
            occupied += slots[i].ptr != NULL;

        int do_alloc = (op == 0) || (rng_next() % 100) < 54;
        if (occupied == 0)
            do_alloc = 1;
        if (occupied >= SLAB_SLOTS)
            do_alloc = 0;

        if (!do_alloc) {
            int pick = (int)(rng_next() % SLAB_SLOTS);
            for (int k = 0; k < SLAB_SLOTS; k++) {
                int i = (pick + k) % SLAB_SLOTS;
                if (slots[i].ptr == NULL)
                    continue;
                uint64_t t0 = perf_rdtsc();
                kfree(slots[i].ptr);
                uint64_t dt = perf_rdtsc() - t0;
                free_cyc += dt;
                if (dt > free_max)
                    free_max = dt;
                frees++;
                live_req -= slots[i].req;
                slots[i].ptr = NULL;
                slots[i].req = 0;
                break;
            }
        } else {
            uint32_t sz = pick_slab_size();
            if (live_req + sz > SLAB_LIVE_MAX ||
                pmm_free_frames() <= FRAME_RESERVE) {
                /* Budget atteint : cet appel devient une liberation. */
                for (int i = 0; i < SLAB_SLOTS; i++) {
                    if (slots[i].ptr == NULL)
                        continue;
                    uint64_t t0 = perf_rdtsc();
                    kfree(slots[i].ptr);
                    uint64_t dt = perf_rdtsc() - t0;
                    free_cyc += dt;
                    if (dt > free_max)
                        free_max = dt;
                    frees++;
                    live_req -= slots[i].req;
                    slots[i].ptr = NULL;
                    slots[i].req = 0;
                    break;
                }
            } else {
                int pick = (int)(rng_next() % SLAB_SLOTS);
                int slot = -1;
                for (int k = 0; k < SLAB_SLOTS; k++) {
                    int i = (pick + k) % SLAB_SLOTS;
                    if (slots[i].ptr == NULL) {
                        slot = i;
                        break;
                    }
                }
                if (slot >= 0) {
                    uint64_t t0 = perf_rdtsc();
                    void *p = kmalloc(sz);
                    uint64_t dt = perf_rdtsc() - t0;
                    if (p == NULL) {
                        fails++;
                    } else {
                        slots[slot].ptr = p;
                        slots[slot].req = sz;
                        live_req += sz;
                        allocs++;
                        alloc_cyc += dt;
                        hist_add(alloc_hist, dt);
                        if (dt > alloc_max) {
                            alloc_max = dt;
                            alloc_max_sz = sz;
                        }
                    }
                }
            }
        }
        if ((op & 255) == 255) {
            struct heap_stats h;
            heap_get_stats(&h);
            uint64_t fp = heap_frag_pct(&start, &h);
            if (fp > worst_frag)
                worst_frag = fp;
        }
    }

    struct heap_stats mid;
    heap_get_stats(&mid);
    uint64_t frag = heap_frag_pct(&start, &mid);
    if (frag > worst_frag)
        worst_frag = frag;

    serial_write("heapbench: slabs ops=");
    put_dec(SLAB_OPS);
    serial_write(" allocs=");
    put_dec(allocs);
    serial_write(" frees=");
    put_dec(frees);
    serial_write(" fails=");
    put_dec(fails);
    serial_write(" live_objs=");
    uint64_t live_objs = 0;
    for (int i = 0; i < SLAB_SLOTS; i++)
        live_objs += slots[i].ptr != NULL;
    put_dec(live_objs);
    uint64_t sum_req = 0;
    for (int i = 0; i < SLAB_SLOTS; i++)
        if (slots[i].ptr != NULL)
            sum_req += slots[i].req;
    serial_write(" requested=");
    put_dec(sum_req);
    serial_write(" live_bytes=");
    put_dec(mid.live_bytes - start.live_bytes);
    serial_write(" mapped=");
    put_dec(mid.mapped);
    uint64_t live_used = mid.live_bytes - start.live_bytes;
    serial_write(" rounding_pct=");
    put_pct100(live_used > sum_req ? live_used - sum_req : 0, sum_req);
    serial_write(" frag_pct=");
    put_dec(frag);
    serial_write(" worst_frag_pct=");
    put_dec(worst_frag);
    serial_write(" blocks=");
    put_dec(mid.blocks);
    serial_write(" free_blocks=");
    put_dec(mid.free_blocks);
    serial_write(" largest_free=");
    put_dec(mid.largest_free);
    serial_write(" alloc_avg_cycles=");
    put_dec(allocs ? alloc_cyc / allocs : 0);
    serial_write(" alloc_max_cycles=");
    put_dec(alloc_max);
    serial_write(" alloc_max_size=");
    put_dec(alloc_max_sz);
    serial_write(" alloc_avg_us=");
    put_us100(allocs ? alloc_cyc / allocs : 0);
    serial_write(" alloc_max_us=");
    put_us100(alloc_max);
    uint64_t p99 = hist_p99(alloc_hist, allocs);
    serial_write(" alloc_p99_cycles=");
    put_dec(p99);
    serial_write(" alloc_p99_us=");
    put_us100(p99);
    serial_write(" free_avg_cycles=");
    put_dec(frees ? free_cyc / frees : 0);
    serial_write(" free_max_cycles=");
    put_dec(free_max);
    serial_write("\n");

    for (int i = 0; i < SLAB_SLOTS; i++)
        if (slots[i].ptr != NULL)
            kfree(slots[i].ptr);
    int ok = 1;
    uint64_t free1 = pmm_free_frames();
    struct heap_stats end;
    heap_get_stats(&end);
    /* Tous les objets du banc sont rendus : les compteurs du tas et les
     * cadres physiques doivent revenir exactement a l'etat initial (memes
     * blocs, memes creux, meme memoire mappee). */
    if (free1 != free0 || end.live_bytes != start.live_bytes ||
        end.mapped != start.mapped || end.blocks != start.blocks ||
        end.free_blocks != start.free_blocks ||
        end.free_bytes != start.free_bytes ||
        end.largest_free != start.largest_free)
        ok = 0;
    serial_write("heapbench: slabs_restore free_frames=");
    put_dec(free0);
    serial_write("->");
    put_dec(free1);
    serial_write(" heap_live=");
    put_dec(start.live_bytes);
    serial_write("->");
    put_dec(end.live_bytes);
    serial_write(" blocks=");
    put_dec(start.blocks);
    serial_write("->");
    put_dec(end.blocks);
    serial_write(" free_blocks=");
    put_dec(start.free_blocks);
    serial_write("->");
    put_dec(end.free_blocks);
    serial_write(" free_bytes=");
    put_dec(start.free_bytes);
    serial_write("->");
    put_dec(end.free_bytes);
    serial_write(" largest_free=");
    put_dec(start.largest_free);
    serial_write("->");
    put_dec(end.largest_free);
    serial_write(ok ? " ok\n" : " FAIL\n");
    return ok;
}

static int pick_buddy_order(void)
{
    uint64_t r = rng_next() % 1000;
    if (r < 350) return 0;
    if (r < 550) return 1;
    if (r < 700) return 2;
    if (r < 800) return 3;
    if (r < 870) return 4;
    if (r < 920) return 5;
    if (r < 960) return 6;
    if (r < 980) return 7;
    if (r < 992) return 8;
    if (r < 997) return 9;
    if (r < 999) return 10;
    return 8 + (int)(rng_next() % (uint64_t)(BUDDY_MAX_ORDER - 8 + 1));
}

/* Pages libres et plus grand bloc libre par zone (DMA + NORMAL) : chaque
 * zone peut servir un grand bloc, donc on somme leurs plus grands blocs. */
static void buddy_hist(uint64_t *free_pages, uint64_t *largest_pages)
{
    uint64_t fp = 0;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++) {
        uint64_t n = buddy_free_blocks(o);
        fp += n << o;
    }
    uint64_t lp = buddy_largest_free_pages(0) + buddy_largest_free_pages(1);
    if (lp > fp)
        lp = fp;
    *free_pages = fp;
    *largest_pages = lp;
}

static int buddy_bench(void)
{
    static struct buddy_slot slots[BUDDY_SLOTS];
    memset(slots, 0, sizeof slots);
    uint64_t free0 = pmm_free_frames();
    uint64_t start_hist[BUDDY_MAX_ORDER + 1];
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        start_hist[o] = buddy_free_blocks(o);

    uint64_t pages_live = 0, allocs = 0, frees = 0, refusals = 0;
    uint64_t alloc_cyc = 0, alloc_max = 0, free_cyc = 0, free_max = 0;
    uint64_t worst_frag = 0;
    int alloc_max_order = 0;
    uint32_t alloc_hist[64];
    memset(alloc_hist, 0, sizeof alloc_hist);

    for (int op = 0; op < BUDDY_OPS; op++) {
        int occupied = 0;
        for (int i = 0; i < BUDDY_SLOTS; i++)
            occupied += slots[i].phys != 0;

        int do_alloc = (op == 0) || (rng_next() % 100) < 52;
        if (occupied == 0)
            do_alloc = 1;
        if (occupied >= BUDDY_SLOTS)
            do_alloc = 0;

        if (!do_alloc) {
            int pick = (int)(rng_next() % BUDDY_SLOTS);
            for (int k = 0; k < BUDDY_SLOTS; k++) {
                int i = (pick + k) % BUDDY_SLOTS;
                if (slots[i].phys == 0)
                    continue;
                uint64_t t0 = perf_rdtsc();
                pmm_free_order(slots[i].phys, (unsigned)slots[i].order);
                uint64_t dt = perf_rdtsc() - t0;
                free_cyc += dt;
                if (dt > free_max)
                    free_max = dt;
                frees++;
                /* size in pages is not stored separately: order is enough */
                pages_live -= 1ULL << slots[i].order;
                slots[i].phys = 0;
                slots[i].order = -1;
                break;
            }
        } else {
            int order = pick_buddy_order();
            uint64_t need = 1ULL << order;
            if (pages_live + need > BUDDY_PAGES_MAX ||
                pmm_free_frames() <= FRAME_RESERVE + need) {
                /* Budget atteint : liberer un bloc au hasard. */
                for (int i = 0; i < BUDDY_SLOTS; i++) {
                    if (slots[i].phys == 0)
                        continue;
                    uint64_t t0 = perf_rdtsc();
                    pmm_free_order(slots[i].phys, (unsigned)slots[i].order);
                    uint64_t dt = perf_rdtsc() - t0;
                    free_cyc += dt;
                    if (dt > free_max)
                        free_max = dt;
                    frees++;
                    pages_live -= 1ULL << slots[i].order;
                    slots[i].phys = 0;
                    slots[i].order = -1;
                    break;
                }
            } else {
                int slot = -1;
                int pick = (int)(rng_next() % BUDDY_SLOTS);
                for (int k = 0; k < BUDDY_SLOTS; k++) {
                    int i = (pick + k) % BUDDY_SLOTS;
                    if (slots[i].phys == 0) {
                        slot = i;
                        break;
                    }
                }
                if (slot >= 0) {
                    uint64_t t0 = perf_rdtsc();
                    uint64_t phys = pmm_alloc_order((unsigned)order);
                    uint64_t dt = perf_rdtsc() - t0;
                    if (phys == 0) {
                        refusals++;
                    } else {
                        slots[slot].phys = phys;
                        slots[slot].order = order;
                        pages_live += need;
                        allocs++;
                        alloc_cyc += dt;
                        hist_add(alloc_hist, dt);
                        if (dt > alloc_max) {
                            alloc_max = dt;
                            alloc_max_order = order;
                        }
                    }
                }
            }
        }
        if ((op & 255) == 255) {
            uint64_t fp, lp;
            buddy_hist(&fp, &lp);
            uint64_t f = fp ? (fp - lp) * 100ULL / fp : 0;
            if (f > worst_frag)
                worst_frag = f;
        }
    }

    uint64_t fp, lp;
    buddy_hist(&fp, &lp);
    uint64_t frag = fp ? (fp - lp) * 100ULL / fp : 0;
    if (frag > worst_frag)
        worst_frag = frag;

    serial_write("heapbench: buddy ops=");
    put_dec(BUDDY_OPS);
    serial_write(" allocs=");
    put_dec(allocs);
    serial_write(" frees=");
    put_dec(frees);
    serial_write(" refusals=");
    put_dec(refusals);
    serial_write(" pages_live=");
    put_dec(pages_live);
    serial_write(" free_pages=");
    put_dec(fp);
    serial_write(" largest_pages=");
    put_dec(lp);
    serial_write(" frag_pct=");
    put_dec(frag);
    serial_write(" worst_frag_pct=");
    put_dec(worst_frag);
    serial_write(" alloc_avg_cycles=");
    put_dec(allocs ? alloc_cyc / allocs : 0);
    serial_write(" alloc_max_cycles=");
    put_dec(alloc_max);
    serial_write(" alloc_max_order=");
    put_dec((uint64_t)alloc_max_order);
    serial_write(" alloc_avg_us=");
    put_us100(allocs ? alloc_cyc / allocs : 0);
    serial_write(" alloc_max_us=");
    put_us100(alloc_max);
    uint64_t bp99 = hist_p99(alloc_hist, allocs);
    serial_write(" alloc_p99_cycles=");
    put_dec(bp99);
    serial_write(" alloc_p99_us=");
    put_us100(bp99);
    serial_write(" free_avg_cycles=");
    put_dec(frees ? free_cyc / frees : 0);
    serial_write(" free_max_cycles=");
    put_dec(free_max);
    serial_write(" hist=");
    int first = 1;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++) {
        uint64_t n = buddy_free_blocks(o);
        if (n == 0)
            continue;
        if (!first)
            serial_write(",");
        first = 0;
        serial_write("o");
        put_dec((uint64_t)o);
        serial_write("=");
        put_dec(n);
    }
    serial_write("\n");

    for (int i = 0; i < BUDDY_SLOTS; i++)
        if (slots[i].phys != 0)
            pmm_free_order(slots[i].phys, (unsigned)slots[i].order);
    int ok = 1;
    uint64_t free1 = pmm_free_frames();
    if (free1 != free0)
        ok = 0;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        if (buddy_free_blocks(o) != start_hist[o])
            ok = 0;
    serial_write("heapbench: buddy_restore free_frames=");
    put_dec(free0);
    serial_write("->");
    put_dec(free1);
    uint64_t sp = 0;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        sp += start_hist[o] << o;
    serial_write(" hist_same=");
    serial_write(ok ? "1" : "0");
    serial_write(" start_free_pages=");
    put_dec(sp);
    serial_write("\n");
    return ok;
}

int heap_bench(void)
{
    uint64_t free_start = pmm_free_frames();
    int slabs_ok = slab_bench();
    int buddy_ok = buddy_bench();
    uint64_t free_end = pmm_free_frames();
    serial_write("heapbench: ");
    if (slabs_ok && buddy_ok && free_start == free_end)
        serial_write("PASS");
    else
        serial_write("FAIL");
    serial_write(" free_frames=");
    put_dec(free_start);
    serial_write("->");
    put_dec(free_end);
    serial_write(" slabs_restored=");
    serial_write(slabs_ok ? "1" : "0");
    serial_write(" buddy_restored=");
    serial_write(buddy_ok ? "1" : "0");
    serial_write("\n");
    return (slabs_ok && buddy_ok && free_start == free_end) ? 0 : -1;
}
