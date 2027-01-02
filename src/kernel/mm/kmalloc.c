/* WindClone — kernel heap: size-class slabs + buddy-backed large blocks.
 * SPDX-License-Identifier: MIT
 *
 * 0.1.843:
 *
 *  - Requests up to 64 KiB are rounded up to one of 28 size classes. Small
 *    classes (16..2048 bytes) share one 4 KiB page split into fixed objects;
 *    classes from 3 KiB to 64 KiB use one page-multiple chunk per object. A
 *    slab chunk is backed by frames from the physical buddy allocator and is
 *    unmapped and returned to the buddy as soon as its last object is freed
 *    (an empty class never keeps a page). The class grid keeps the 24-byte
 *    and 96-byte steps plus the 1536->2048 pair: these are the classes the
 *    real allocation mix actually hits, while dropping redundant 1.5x
 *    intermediate classes reduces the number of half-empty slabs (0.1.883).
 *  - Requests above the largest class (> 64 KiB) get a page-aligned run in the
 *    large virtual area: every block is mapped frame by frame from the buddy
 *    allocator, described in a small static table and tracked by a page owner
 *    array. kfree() unmaps the run and returns every frame to the buddy, which
 *    coalesces them immediately with free neighbours (up to its maximum
 *    order). There is no stale virtual free extent: a freed block disappears
 *    from the heap counters and the frames are reusable by any size.
 *
 * The statistics measure the bytes actually mapped for the heap: `blocks`
 * counts active slab slots and active large blocks, `free_bytes` is the slack
 * inside those live units (unused slab slots and page-rounding tail) and
 * `largest_free` is the largest single slack unit. Empty slabs and freed large
 * blocks are not counted: they are back in the buddy allocator.
 */
#include "kmalloc.h"
#include "paging.h"
#include "pmm.h"
#include "spinlock.h"
#include "serial.h"
#include "string.h"
#include "log.h"       /* kerror: report out-of-memory in the error journal */

void panic(const char *why);

#define HEAP_BASE        0x4000000000ULL
#define HEAP_MAX_SIZE    (128ULL * 1024 * 1024)  /* 0.1.958 : 64 Mio ne suffisait
                                                    plus aux tampons de WinCraft
                                                    alloues a l'ouverture */
#define SLAB_AREA_SIZE   (16ULL * 1024 * 1024)   /* 4096 pages of slab region */
#define LARGE_BASE       (HEAP_BASE + SLAB_AREA_SIZE)
#define LARGE_AREA_SIZE  (HEAP_MAX_SIZE - SLAB_AREA_SIZE) /* 112 MiB */

#define SLAB_MAX_PAGES   ((int)(SLAB_AREA_SIZE / FRAME_SIZE))   /* 4096 */
#define SLAB_MAX_DESCS   SLAB_MAX_PAGES
#define LARGE_PAGES      ((int)(LARGE_AREA_SIZE / FRAME_SIZE))  /* 28672 */
#define LARGE_MAX_BLOCKS 2048
#define ALIGN_UP(x, a)   (((x) + (a) - 1) & ~((uint64_t)(a) - 1))

/* 28 size classes tuned with heapbench (0.1.883): the small grid keeps the
 * exact steps the kernel requests most (24, 96, 1536) and powers of two,
 * then page-multiple chunks up to 64 KiB. Fewer half-full slabs lower the
 * worst fragmentation while rounding stays close to 2 %. Larger requests go
 * to the buddy-backed large area below. */
static const uint32_t slab_class_size[] = {
    16, 24, 32, 64, 96, 128, 256, 512,
    1024, 1536, 2048, 3072, 4096, 8192, 12288, 16384,
    20480, 24576, 28672, 32768, 36864, 40960, 45056, 49152,
    53248, 57344, 61440, 65536,
};
#define SLAB_NCLASSES ((int)(sizeof slab_class_size / sizeof slab_class_size[0]))

/* One slab exact layout: class<=2048 -> 1 page shared by 4096/size objects;
 * class>2048 -> ceil(class/4096) pages holding one object. */
struct slab {
    struct slab *next;        /* next slab of the same class with free room */
    uint16_t first_page;      /* first page index in the slab region */
    uint16_t npages;
    uint16_t nobj;            /* objects in this slab (<= 256) */
    uint16_t used;            /* objects currently allocated */
    uint8_t  cls;             /* class index */
    uint8_t  inuse;           /* descriptor in use */
    uint8_t  on_list;         /* linked in class_free[] */
    uint8_t  pad;
    uint64_t bits[4];         /* used bitmap: 256 objects max */
};

/* Large block descriptors: metadata lives outside the block so a request
 * costs exactly ceil(size / 4096) pages, with no in-band header. */
struct large_block {
    uint64_t va;              /* start VA (LARGE_BASE + page * FRAME_SIZE) */
    uint32_t npages;
    uint32_t size;            /* payload bytes (aligned 16) */
    uint8_t  inuse;
};

static struct slab slabs[SLAB_MAX_DESCS];
static uint16_t page_owner[SLAB_MAX_PAGES];   /* descriptor+1 or 0 when free */
static uint64_t slab_pages_used[SLAB_MAX_PAGES / 64];
static struct slab *class_free[SLAB_NCLASSES];
/* Next-fit hints: after a slab is destroyed its descriptor and its pages are
 * the first candidates again, so a mixed-size churn reuses them in O(1)
 * instead of rescanning from index 0 on every creation. */
static int slab_desc_hint;
static int slab_page_hint;

static struct large_block large_blocks[LARGE_MAX_BLOCKS];
static uint16_t large_page_owner[LARGE_PAGES]; /* block+1 or 0 when free */
static uint64_t large_pages_used[LARGE_PAGES / 64];
static int large_page_hint;
static int large_desc_hint;

static uint64_t heap_mapped;      /* bytes backed by frames right now */
static uint64_t heap_live;        /* payload/block bytes allocated */
static uint64_t heap_peak;
static uint64_t heap_alloc_calls;
static uint64_t heap_free_calls;

/* --- slab region virtual pages ---------------------------------------- */

/* First free run of npages inside [start, SLAB_MAX_PAGES). The wrap from the
 * end back to page 0 is never treated as contiguous. */
static int slab_pages_find(int start, int npages)
{
    int run = 0;
    for (int p = start; p < SLAB_MAX_PAGES; p++) {
        if (slab_pages_used[p >> 6] & (1ULL << (p & 63))) {
            run = 0;
            continue;
        }
        if (++run == npages)
            return p - npages + 1;
    }
    return -1;
}

static int slab_pages_alloc(int npages)
{
    if (npages < 1 || npages > SLAB_MAX_PAGES)
        return -1;
    int first = slab_pages_find(slab_page_hint, npages);
    if (first < 0 && slab_page_hint > 0)
        first = slab_pages_find(0, npages);
    if (first < 0)
        return -1;
    for (int q = first; q < first + npages; q++)
        slab_pages_used[q >> 6] |= 1ULL << (q & 63);
    slab_page_hint = first + npages;
    if (slab_page_hint >= SLAB_MAX_PAGES)
        slab_page_hint = 0;
    return first;
}

static void slab_pages_free(int first, int npages)
{
    for (int q = first; q < first + npages; q++)
        slab_pages_used[q >> 6] &= ~(1ULL << (q & 63));
    if (first < slab_page_hint)
        slab_page_hint = first;
}

static int slab_map_chunk(int first, int npages)
{
    uint64_t va = HEAP_BASE + (uint64_t)first * FRAME_SIZE;
    int done = 0;
    for (; done < npages; done++) {
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            break;
        if (paging_map_page(va + (uint64_t)done * FRAME_SIZE, phys,
                            PTE_PRESENT | PTE_WRITE) != 0) {
            pmm_free_frame(phys);
            break;
        }
    }
    if (done == npages) {
        heap_mapped += (uint64_t)npages * FRAME_SIZE;
        return 0;
    }
    /* rollback the pages already mapped */
    for (int i = 0; i < done; i++) {
        uint64_t v = va + (uint64_t)i * FRAME_SIZE;
        uint64_t phys = paging_translate(v);
        paging_unmap_page(v);
        if (phys != 0)
            pmm_free_frame(phys);
    }
    return -1;
}

static void slab_unmap_chunk(int first, int npages)
{
    uint64_t va = HEAP_BASE + (uint64_t)first * FRAME_SIZE;
    for (int i = 0; i < npages; i++) {
        uint64_t v = va + (uint64_t)i * FRAME_SIZE;
        uint64_t phys = paging_translate(v);
        paging_unmap_page(v);
        if (phys != 0)
            pmm_free_frame(phys);
    }
    if (heap_mapped >= (uint64_t)npages * FRAME_SIZE)
        heap_mapped -= (uint64_t)npages * FRAME_SIZE;
}

/* --- slab descriptors and class lists --------------------------------- */

static struct slab *slab_desc_alloc(void)
{
    for (int i = 0; i < SLAB_MAX_DESCS; i++) {
        int k = slab_desc_hint + i;
        if (k >= SLAB_MAX_DESCS)
            k -= SLAB_MAX_DESCS;
        if (!slabs[k].inuse) {
            slab_desc_hint = k + 1;
            if (slab_desc_hint >= SLAB_MAX_DESCS)
                slab_desc_hint = 0;
            return &slabs[k];
        }
    }
    return NULL;
}

static void slab_unlink(int ci, struct slab *s)
{
    struct slab **pp = &class_free[ci];
    while (*pp != NULL) {
        if (*pp == s) {
            *pp = s->next;
            s->next = NULL;
            s->on_list = 0;
            return;
        }
        pp = &(*pp)->next;
    }
    s->on_list = 0;
}

static void slab_list_add(int ci, struct slab *s)
{
    if (s->on_list)
        return;
    s->next = class_free[ci];
    class_free[ci] = s;
    s->on_list = 1;
}

static struct slab *slab_create(int ci)
{
    uint32_t csize = slab_class_size[ci];
    int npages = (int)((csize + FRAME_SIZE - 1) / FRAME_SIZE);
    struct slab *s = slab_desc_alloc();
    if (s == NULL)
        return NULL;
    int first = slab_pages_alloc(npages);
    if (first < 0)
        return NULL;
    if (slab_map_chunk(first, npages) != 0) {
        slab_pages_free(first, npages);
        return NULL;
    }
    memset(s, 0, sizeof *s);
    s->inuse = 1;
    s->cls = (uint8_t)ci;
    s->first_page = (uint16_t)first;
    s->npages = (uint16_t)npages;
    if (csize <= FRAME_SIZE / 2)
        s->nobj = (uint16_t)(FRAME_SIZE / csize);
    else
        s->nobj = 1;
    for (int i = 0; i < npages; i++)
        page_owner[first + i] = (uint16_t)((s - slabs) + 1);
    slab_list_add(ci, s);
    return s;
}

/* The last object of a slab is gone: unmap its chunk and give every frame
 * back to the physical buddy allocator right away. A size class that has no
 * live object therefore holds no page and no frame at all. */
static void slab_destroy(struct slab *s)
{
    int ci = s->cls;
    int idx = (int)(s - slabs);
    if (s->on_list)
        slab_unlink(ci, s);
    for (int i = 0; i < s->npages; i++)
        page_owner[s->first_page + i] = 0;
    slab_unmap_chunk(s->first_page, s->npages);
    /* Chaque cadre est rendu au buddy via pmm_free_frame(), qui fusionne
     * immediatement les voisins libres (buddy_free_order) ; le bitmap de
     * pages, lui, redevient une plage contigue pour le prochain slab. */
    slab_pages_free(s->first_page, s->npages);
    memset(s, 0, sizeof *s);
    slab_desc_hint = idx;
}

static int class_for(size_t bytes)
{
    /* Classes triees : recherche dichotomique (5 comparaisons au pire)
     * au lieu d'un balayage lineaire a chaque kmalloc. */
    if (bytes > slab_class_size[SLAB_NCLASSES - 1])
        return -1;
    int lo = 0, hi = SLAB_NCLASSES - 1;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (bytes <= slab_class_size[mid])
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

static void *slab_alloc(int ci)
{
    uint32_t csize = slab_class_size[ci];
    struct slab *s = class_free[ci];
    if (s == NULL) {
        s = slab_create(ci);
        if (s == NULL)
            return NULL;
    }
    int slot = -1;
    int words = (s->nobj + 63) / 64;
    for (int w = 0; w < words && slot < 0; w++) {
        uint64_t avail = ~s->bits[w];
        if (w == words - 1 && (s->nobj & 63) != 0)
            avail &= (1ULL << (s->nobj & 63)) - 1;
        if (avail != 0) {
            int b = 0;
            while (((avail >> b) & 1) == 0)
                b++;
            slot = w * 64 + b;
        }
    }
    if (slot < 0)
        return NULL;
    s->bits[slot >> 6] |= 1ULL << (slot & 63);
    s->used++;
    if (s->used >= s->nobj)
        slab_unlink(ci, s);
    heap_alloc_calls++;
    heap_live += csize;
    if (heap_live > heap_peak)
        heap_peak = heap_live;
    return (uint8_t *)(HEAP_BASE + (uint64_t)s->first_page * FRAME_SIZE) +
           (uint64_t)slot * csize;
}

/* Return 1 when p is a slab object (valid or double free handled here). */
static int slab_free(void *ptr_v, int *handled)
{
    uint64_t va = (uint64_t)(uintptr_t)ptr_v;
    *handled = 0;
    if (va < HEAP_BASE || va >= HEAP_BASE + SLAB_AREA_SIZE)
        return 0;
    uint64_t rel = va - HEAP_BASE;
    int page = (int)(rel / FRAME_SIZE);
    uint16_t owner = page_owner[page];
    if (owner == 0) {
        kerror("kfree: foreign pointer ignored (not an allocated heap block)");
        *handled = 1;
        return 1;
    }
    struct slab *s = &slabs[owner - 1];
    if (!s->inuse || s->cls >= SLAB_NCLASSES) {
        kerror("kfree: corrupted block ignored");
        *handled = 1;
        return 1;
    }
    uint32_t csize = slab_class_size[s->cls];
    uint64_t chunk_va = HEAP_BASE + (uint64_t)s->first_page * FRAME_SIZE;
    uint64_t off = va - chunk_va;
    int slot;
    if (s->nobj == 1) {
        /* Classes >= 3072 : un objet par chunk, l'objet est a l'offset 0. */
        if (off != 0) {
            kerror("kfree: foreign pointer ignored (not an allocated heap block)");
            *handled = 1;
            return 1;
        }
        slot = 0;
    } else {
        uint64_t q = off / csize;
        if (q * csize != off || q >= s->nobj) {
            kerror("kfree: foreign pointer ignored (not an allocated heap block)");
            *handled = 1;
            return 1;
        }
        slot = (int)q;
    }
    uint64_t mask = 1ULL << (slot & 63);
    if (!(s->bits[slot >> 6] & mask)) {
        kerror("kfree: double free ignored (block already free)");
        *handled = 1;
        return 1;
    }
    int was_full = (s->used >= s->nobj);
    s->bits[slot >> 6] &= ~mask;
    s->used--;
    heap_free_calls++;
    if (heap_live >= csize)
        heap_live -= csize;
    else
        heap_live = 0;
    if (s->used == 0) {
        slab_destroy(s);
    } else if (was_full) {
        slab_list_add(s->cls, s);
    }
    *handled = 1;
    return 1;
}

/* --- large page-run area (buddy-backed, > largest class) ---------------- */

static int large_pages_find(int start, int npages)
{
    for (int pass = 0; pass < 2; pass++) {
        int from = pass == 0 ? start : 0;
        int to = pass == 0 ? LARGE_PAGES : start;
        int run = 0;
        for (int p = from; p < to; p++) {
            if (large_pages_used[p >> 6] & (1ULL << (p & 63))) {
                run = 0;
                continue;
            }
            if (++run == npages)
                return p - npages + 1;
        }
        if (start <= 0)
            break;
    }
    return -1;
}

static int large_desc_alloc(void)
{
    for (int i = 0; i < LARGE_MAX_BLOCKS; i++) {
        int k = large_desc_hint + i;
        if (k >= LARGE_MAX_BLOCKS)
            k -= LARGE_MAX_BLOCKS;
        if (!large_blocks[k].inuse) {
            large_desc_hint = k + 1;
            if (large_desc_hint >= LARGE_MAX_BLOCKS)
                large_desc_hint = 0;
            return k;
        }
    }
    return -1;
}

static void *large_alloc(uint64_t bytes)
{
    if (bytes == 0 || bytes > LARGE_AREA_SIZE) {
        kerror("OOM kmalloc %u bytes (large area %u)",
               (unsigned)bytes, (unsigned)LARGE_AREA_SIZE);
        return NULL;
    }
    int npages = (int)((bytes + FRAME_SIZE - 1) / FRAME_SIZE);
    if (npages < 1 || npages > LARGE_PAGES) {
        kerror("OOM kmalloc %u bytes (large pages %u)",
               (unsigned)bytes, (unsigned)LARGE_PAGES);
        return NULL;
    }
    int first = large_pages_find(large_page_hint, npages);
    if (first < 0) {
        kerror("OOM kmalloc %u bytes (large VA area full)", (unsigned)bytes);
        return NULL;
    }
    int idx = large_desc_alloc();
    if (idx < 0) {
        kerror("OOM kmalloc %u bytes (large block table full)",
               (unsigned)bytes);
        return NULL;
    }
    uint64_t va = LARGE_BASE + (uint64_t)first * FRAME_SIZE;
    int done = 0;
    for (; done < npages; done++) {
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            break;
        if (paging_map_page(va + (uint64_t)done * FRAME_SIZE, phys,
                            PTE_PRESENT | PTE_WRITE) != 0) {
            pmm_free_frame(phys);
            break;
        }
    }
    if (done != npages) {
        for (int i = 0; i < done; i++) {
            uint64_t v = va + (uint64_t)i * FRAME_SIZE;
            uint64_t phys = paging_translate(v);
            paging_unmap_page(v);
            if (phys != 0)
                pmm_free_frame(phys);
        }
        kerror("OOM kmalloc %u bytes (no frames)", (unsigned)bytes);
        return NULL;
    }
    for (int i = 0; i < npages; i++) {
        int p = first + i;
        large_pages_used[p >> 6] |= 1ULL << (p & 63);
        large_page_owner[p] = (uint16_t)(idx + 1);
    }
    large_page_hint = first + npages;
    if (large_page_hint >= LARGE_PAGES)
        large_page_hint = 0;
    struct large_block *b = &large_blocks[idx];
    b->va = va;
    b->npages = (uint32_t)npages;
    b->size = (uint32_t)bytes;
    b->inuse = 1;
    heap_mapped += (uint64_t)npages * FRAME_SIZE;
    heap_alloc_calls++;
    heap_live += bytes;
    if (heap_live > heap_peak)
        heap_peak = heap_live;
    return (void *)(uintptr_t)va;
}

static int large_free(void *ptr_v)
{
    uint64_t va = (uint64_t)(uintptr_t)ptr_v;
    if (va < LARGE_BASE || va >= LARGE_BASE + LARGE_AREA_SIZE)
        return 0;
    uint64_t rel = va - LARGE_BASE;
    if ((rel % FRAME_SIZE) != 0) {
        kerror("kfree: foreign pointer ignored (not an allocated heap block)");
        return 1;
    }
    int page = (int)(rel / FRAME_SIZE);
    uint16_t owner = large_page_owner[page];
    if (owner == 0) {
        kerror("kfree: foreign pointer ignored (not an allocated heap block)");
        return 1;
    }
    struct large_block *b = &large_blocks[owner - 1];
    if (!b->inuse || b->va != va) {
        kerror("kfree: corrupted block ignored");
        return 1;
    }
    int first = page;
    int npages = (int)b->npages;
    uint64_t size = b->size;
    for (int i = 0; i < npages; i++) {
        uint64_t v = va + (uint64_t)i * FRAME_SIZE;
        uint64_t phys = paging_translate(v);
        paging_unmap_page(v);
        if (phys != 0)
            pmm_free_frame(phys);
        int p = first + i;
        large_pages_used[p >> 6] &= ~(1ULL << (p & 63));
        large_page_owner[p] = 0;
    }
    b->inuse = 0;
    b->va = 0;
    b->npages = 0;
    b->size = 0;
    /* Libération des pages voisines : pmm_free_frame() -> buddy_free_order()
     * les fusionne avec leurs jumeaux libres ; les bits de large_pages_used
     * redeviennent une plage contigue pour large_pages_find(). */
    if (first < large_page_hint)
        large_page_hint = first;
    if (heap_mapped >= (uint64_t)npages * FRAME_SIZE)
        heap_mapped -= (uint64_t)npages * FRAME_SIZE;
    heap_free_calls++;
    if (heap_live >= size)
        heap_live -= size;
    else
        heap_live = 0;
    return 1;
}

/* --- public API -------------------------------------------------------- */

void kmalloc_init(void)
{
    memset(slabs, 0, sizeof slabs);
    memset(page_owner, 0, sizeof page_owner);
    memset(slab_pages_used, 0, sizeof slab_pages_used);
    memset(class_free, 0, sizeof class_free);
    slab_desc_hint = 0;
    slab_page_hint = 0;
    memset(large_blocks, 0, sizeof large_blocks);
    memset(large_page_owner, 0, sizeof large_page_owner);
    memset(large_pages_used, 0, sizeof large_pages_used);
    large_page_hint = 0;
    large_desc_hint = 0;
    heap_mapped = 0;
    heap_live = 0;
    heap_peak = 0;
    heap_alloc_calls = 0;
    heap_free_calls = 0;

    /* Provisionner une fois les tables de pages (une par tranche de 2 Mio)
     * de toute l'arene : sans cela, le premier bloc qui franchit une tranche
     * consomme un cadre de table de pages en pleine allocation, et ce cadre
     * n'est jamais rendu au buddy quand le bloc est libere. */
    {
        uint64_t scratch = pmm_alloc_frame();
        if (scratch != 0) {
            for (uint64_t off = 0; off < HEAP_MAX_SIZE; off += 2ULL * 1024 * 1024) {
                uint64_t va = HEAP_BASE + off;
                if (paging_map_page(va, scratch, PTE_PRESENT | PTE_WRITE) == 0)
                    paging_unmap_page(va);
            }
            pmm_free_frame(scratch);
        }
    }

    serial_write("kmalloc: heap live at 0x4000000000, ");
    serial_write_dec(heap_mapped / 1024);
    serial_write(" KiB mapped, ");
    serial_write_dec((uint64_t)SLAB_NCLASSES);
    serial_write(" size classes\n");
}

/* Verrou unique du tas noyau (slabs + grands blocs) pour SMP (0.1.910). */
static spinlock_t heap_lock = SPINLOCK_INIT;

void *kmalloc(size_t bytes_v)
{
    if ((uint64_t)bytes_v > HEAP_MAX_SIZE) {
        kerror("OOM kmalloc %u bytes exceeds the heap arena",
               (unsigned)bytes_v);
        return NULL;
    }
    uint64_t bytes = ALIGN_UP((uint64_t)bytes_v, 16);
    if (bytes == 0)
        bytes = 16;
    uint64_t irqf;
    spin_lock_irqsave(&heap_lock, &irqf);
    int ci = class_for((size_t)bytes);
    if (ci >= 0) {
        void *p = slab_alloc(ci);
        spin_unlock_irqrestore(&heap_lock, irqf);
        if (p == NULL) {
            kerror("OOM kmalloc %u bytes (slab table full or no frame)",
                   (unsigned)bytes_v);
            return NULL;
        }
        return p;
    }
    void *p = large_alloc(bytes);
    spin_unlock_irqrestore(&heap_lock, irqf);
    return p;
}

void kfree(void *ptr_v)
{
    if (ptr_v == NULL)
        return;
    uint64_t irqf;
    spin_lock_irqsave(&heap_lock, &irqf);
    int handled = 0;
    if (slab_free(ptr_v, &handled)) {
        spin_unlock_irqrestore(&heap_lock, irqf);
        return;
    }
    if (large_free(ptr_v)) {
        spin_unlock_irqrestore(&heap_lock, irqf);
        return;
    }
    spin_unlock_irqrestore(&heap_lock, irqf);
    kerror("kfree: foreign pointer ignored (not an allocated heap block)");
}

void *kcalloc(size_t count, size_t bytes)
{
    if (count == 0 || bytes == 0)
        return kmalloc(0);
    uint64_t total = (uint64_t)count * (uint64_t)bytes;
    if (total / (uint64_t)bytes != (uint64_t)count)
        return NULL;
    void *p = kmalloc((size_t)total);
    if (p != NULL)
        memset(p, 0, (size_t)total);
    return p;
}

size_t heap_mapped_bytes(void)
{
    return (size_t)heap_mapped;
}

void heap_get_stats(struct heap_stats *out)
{
    if (out == NULL)
        return;
    memset(out, 0, sizeof *out);
    out->mapped = heap_mapped;
    out->live_bytes = heap_live;
    out->peak_bytes = heap_peak;
    out->alloc_calls = heap_alloc_calls;
    out->free_calls = heap_free_calls;
    out->used = heap_mapped;

    /* Active slab chunks: unused slots plus the page-rounding tail. */
    for (int i = 0; i < SLAB_MAX_DESCS; i++) {
        struct slab *s = &slabs[i];
        if (!s->inuse)
            continue;
        uint32_t csize = slab_class_size[s->cls];
        uint64_t free_slots = (uint64_t)(s->nobj - s->used);
        uint64_t slots_cap = (uint64_t)s->nobj * csize;
        uint64_t chunk_cap = (uint64_t)s->npages * FRAME_SIZE;
        out->blocks += s->nobj;
        out->free_blocks += free_slots;
        out->free_bytes += free_slots * csize;
        if (free_slots > 0 && csize > out->largest_free)
            out->largest_free = csize;
        if (chunk_cap > slots_cap) {
            uint64_t slack = chunk_cap - slots_cap;
            out->free_bytes += slack;
            if (slack > 0) {
                out->free_blocks++;
                if (slack > out->largest_free)
                    out->largest_free = slack;
            }
        }
    }
    /* Active large blocks: their page-rounding tail is the only free part. */
    for (int i = 0; i < LARGE_MAX_BLOCKS; i++) {
        struct large_block *b = &large_blocks[i];
        if (!b->inuse)
            continue;
        out->blocks++;
        uint64_t cap = (uint64_t)b->npages * FRAME_SIZE;
        if (cap > b->size) {
            uint64_t slack = cap - b->size;
            out->free_blocks++;
            out->free_bytes += slack;
            if (slack > out->largest_free)
                out->largest_free = slack;
        }
    }
}
