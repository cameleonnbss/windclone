/* WindClone — kernel heap: size-class slabs + page-granular large blocks.
 * SPDX-License-Identifier: MIT
 *
 * 0.1.818 replaces the first-fit free list with a segregated allocator:
 *
 *  - Requests up to 64 KiB are rounded up to a size class. Small classes
 *    (16..2048 bytes) share one 4 KiB page split into fixed objects; classes
 *    from 4 KiB to 64 KiB use one page-multiple chunk per object. A chunk is
 *    backed by individually mapped frames and is returned to the PMM as soon
 *    as its slab is empty, so no frame stays trapped in a hole.
 *  - Larger requests get a page-granular extent in the large arena (header
 *    included in the first page). Free extents are coalesced and their pages
 *    are unmapped and returned to the PMM; only the virtual extent remains in
 *    the free list for reuse.
 *
 * The old 64 KiB growth step left a 64 KiB hole after every large allocation
 * (31 % fragmentation at modtest). Slabs remove the class-sized holes and the
 * page-granular large arena removes the growth step.
 */
#include "kmalloc.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"
#include "log.h"       /* kerror: report out-of-memory in the error journal */

void panic(const char *why);

#define HEAP_BASE        0x4000000000ULL
#define HEAP_MAX_SIZE    (64ULL * 1024 * 1024)
#define SLAB_AREA_SIZE   (16ULL * 1024 * 1024)   /* 4096 pages of slab region */
#define LARGE_BASE       (HEAP_BASE + SLAB_AREA_SIZE)
#define LARGE_AREA_SIZE  (HEAP_MAX_SIZE - SLAB_AREA_SIZE) /* 48 MiB */

#define SLAB_MAX_PAGES   ((int)(SLAB_AREA_SIZE / FRAME_SIZE))   /* 4096 */
#define SLAB_MAX_DESCS   SLAB_MAX_PAGES
#define LARGE_HDR_SIZE   64
#define LARGE_MAGIC      0x5743484CULL             /* "WCHL" */
#define EXT_MAX          1024
#define ALIGN_UP(x, a)   (((x) + (a) - 1) & ~((uint64_t)(a) - 1))

/* 0.1.840: 1.5x steps up to 2048 cap the rounding overhead at 1.5x instead
 * of 2x for the small classes, plus one 3072 class. Classes <= 2048 split one
 * 4 KiB page; larger classes own ceil(size/4096) pages with one object per
 * chunk. 32 classes in total. */
static const uint32_t slab_class_size[] = {
    16, 24, 32, 48, 64, 96, 128, 192,
    256, 384, 512, 768, 1024, 1536, 2048, 3072,
    4096, 8192, 12288, 16384, 20480, 24576, 28672, 32768,
    36864, 40960, 45056, 49152, 53248, 57344, 61440, 65536,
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

struct large_hdr {
    uint64_t magic;
    uint64_t size;            /* requested payload bytes (aligned 16) */
    uint64_t total;           /* whole extent bytes (page multiple) */
    struct large_hdr *next;   /* active large block list */
    struct large_hdr *prev;
    uint64_t pad[3];          /* header is exactly 64 bytes */
};

struct extent {
    uint64_t off;             /* byte offset in the large arena */
    uint64_t len;             /* byte length (page multiple) */
    struct extent *next;      /* sorted by off, ascending */
    uint8_t inuse;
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

static struct large_hdr *large_head;
static uint64_t large_carved;                 /* virtual high-water in large arena */
static struct extent ext_pool[EXT_MAX];
static struct extent *ext_free;               /* sorted free extents */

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

static void slab_destroy(struct slab *s)
{
    int ci = s->cls;
    int idx = (int)(s - slabs);
    if (s->on_list)
        slab_unlink(ci, s);
    for (int i = 0; i < s->npages; i++)
        page_owner[s->first_page + i] = 0;
    slab_unmap_chunk(s->first_page, s->npages);
    slab_pages_free(s->first_page, s->npages);
    memset(s, 0, sizeof *s);
    slab_desc_hint = idx;
}

static int class_for(size_t bytes)
{
    for (int i = 0; i < SLAB_NCLASSES; i++)
        if (bytes <= slab_class_size[i])
            return i;
    return -1;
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
    if (off % csize != 0 || off / csize >= s->nobj) {
        kerror("kfree: foreign pointer ignored (not an allocated heap block)");
        *handled = 1;
        return 1;
    }
    int slot = (int)(off / csize);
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

/* --- large page-granular arena ----------------------------------------- */

static struct extent *ext_alloc_node(void)
{
    for (int i = 0; i < EXT_MAX; i++)
        if (!ext_pool[i].inuse)
            return &ext_pool[i];
    return NULL;
}

static void ext_insert(uint64_t off, uint64_t len)
{
    struct extent *prev = NULL, *cur = ext_free;
    while (cur != NULL && cur->off < off) {
        prev = cur;
        cur = cur->next;
    }
    /* merge with the right neighbour first */
    if (cur != NULL && off + len == cur->off) {
        cur->off = off;
        cur->len += len;
        if (prev != NULL && prev->off + prev->len == cur->off) {
            prev->len += cur->len;
            prev->next = cur->next;
            cur->inuse = 0;
            cur->next = NULL;
        }
        return;
    }
    if (prev != NULL && prev->off + prev->len == off) {
        prev->len += len;
        if (cur != NULL && prev->off + prev->len == cur->off) {
            prev->len += cur->len;
            prev->next = cur->next;
            cur->inuse = 0;
            cur->next = NULL;
        }
        return;
    }
    struct extent *n = ext_alloc_node();
    if (n == NULL) {
        kerror("heap: free extent table full, %u bytes not reusable",
               (unsigned)len);
        return;
    }
    n->off = off;
    n->len = len;
    n->inuse = 1;
    n->next = cur;
    if (prev == NULL)
        ext_free = n;
    else
        prev->next = n;
}

/* Find a free extent that can hold total bytes; callers use the finder before
 * mapping and update the list with ext_take_commit() once frames are backing
 * the range, so a failed allocation leaves the free list untouched. */
static struct extent *ext_find(uint64_t total)
{
    for (struct extent *e = ext_free; e != NULL; e = e->next)
        if (e->len >= total)
            return e;
    return NULL;
}

static void ext_take_commit(struct extent *fit, uint64_t total, uint64_t *off_out)
{
    if (fit != NULL) {
        *off_out = fit->off;
        if (fit->len == total) {
            struct extent **pp = &ext_free;
            while (*pp != NULL && *pp != fit)
                pp = &(*pp)->next;
            if (*pp == fit)
                *pp = fit->next;
            fit->inuse = 0;
            fit->next = NULL;
        } else {
            fit->off += total;
            fit->len -= total;
        }
    } else {
        *off_out = large_carved;
        large_carved += total;
    }
}

static void *large_alloc(uint64_t bytes)
{
    uint64_t total = ALIGN_UP(bytes + LARGE_HDR_SIZE, FRAME_SIZE);
    if (total == 0 || total > LARGE_AREA_SIZE) {
        kerror("OOM kmalloc %u bytes (large arena %u)",
               (unsigned)bytes, (unsigned)LARGE_AREA_SIZE);
        return NULL;
    }
    int npages = (int)(total / FRAME_SIZE);
    struct extent *fit = ext_find(total);
    uint64_t off;
    if (fit != NULL) {
        off = fit->off;
    } else {
        if (total > LARGE_AREA_SIZE - large_carved) {
            kerror("OOM kmalloc %u bytes (large carved %u/%u)",
                   (unsigned)bytes, (unsigned)large_carved,
                   (unsigned)LARGE_AREA_SIZE);
            return NULL;
        }
        off = large_carved;
    }
    uint64_t va = LARGE_BASE + off;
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
    ext_take_commit(fit, total, &off);
    heap_mapped += total;
    struct large_hdr *h = (struct large_hdr *)(uintptr_t)va;
    h->magic = LARGE_MAGIC;
    h->size = bytes;
    h->total = total;
    h->prev = NULL;
    h->next = large_head;
    if (large_head != NULL)
        large_head->prev = h;
    large_head = h;
    heap_alloc_calls++;
    heap_live += bytes;
    if (heap_live > heap_peak)
        heap_peak = heap_live;
    return (uint8_t *)h + LARGE_HDR_SIZE;
}

static int large_free(void *ptr_v)
{
    uint64_t va = (uint64_t)(uintptr_t)ptr_v;
    if (va < LARGE_BASE + LARGE_HDR_SIZE ||
        va >= LARGE_BASE + LARGE_AREA_SIZE)
        return 0;
    struct large_hdr *h = (struct large_hdr *)(uintptr_t)(va - LARGE_HDR_SIZE);
    struct large_hdr *cur = large_head;
    while (cur != NULL && cur != h)
        cur = cur->next;
    if (cur == NULL)
        return 0;
    if (h->magic != LARGE_MAGIC || h->total == 0 ||
        (h->total % FRAME_SIZE) != 0) {
        kerror("kfree: corrupted block ignored");
        return 1;
    }
    uint64_t off = va - LARGE_HDR_SIZE - LARGE_BASE;
    uint64_t total = h->total;
    uint64_t size = h->size;
    if (h->prev != NULL)
        h->prev->next = h->next;
    else
        large_head = h->next;
    if (h->next != NULL)
        h->next->prev = h->prev;
    int npages = (int)(total / FRAME_SIZE);
    uint64_t base_va = LARGE_BASE + off;
    for (int i = 0; i < npages; i++) {
        uint64_t v = base_va + (uint64_t)i * FRAME_SIZE;
        uint64_t phys = paging_translate(v);
        paging_unmap_page(v);
        if (phys != 0)
            pmm_free_frame(phys);
    }
    if (heap_mapped >= total)
        heap_mapped -= total;
    heap_free_calls++;
    if (heap_live >= size)
        heap_live -= size;
    else
        heap_live = 0;
    ext_insert(off, total);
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
    memset(ext_pool, 0, sizeof ext_pool);
    ext_free = NULL;
    large_head = NULL;
    large_carved = 0;
    heap_mapped = 0;
    heap_live = 0;
    heap_peak = 0;
    heap_alloc_calls = 0;
    heap_free_calls = 0;

    serial_write("kmalloc: heap live at 0x4000000000, ");
    serial_write_dec(heap_mapped / 1024);
    serial_write(" KiB mapped, ");
    serial_write_dec((uint64_t)SLAB_NCLASSES);
    serial_write(" size classes\n");
}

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
    int ci = class_for((size_t)bytes);
    if (ci >= 0) {
        void *p = slab_alloc(ci);
        if (p == NULL) {
            kerror("OOM kmalloc %u bytes (slab table full or no frame)",
                   (unsigned)bytes_v);
            return NULL;
        }
        return p;
    }
    return large_alloc(bytes);
}

void kfree(void *ptr_v)
{
    if (ptr_v == NULL)
        return;
    int handled = 0;
    if (slab_free(ptr_v, &handled))
        return;
    if (large_free(ptr_v))
        return;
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
    out->used = heap_mapped;
    out->live_bytes = heap_live;
    out->peak_bytes = heap_peak;
    out->alloc_calls = heap_alloc_calls;
    out->free_calls = heap_free_calls;
    /* Slab slots: free slots inside active slabs. */
    for (int i = 0; i < SLAB_MAX_DESCS; i++) {
        struct slab *s = &slabs[i];
        if (!s->inuse)
            continue;
        uint32_t csize = slab_class_size[s->cls];
        uint64_t free_slots = (uint64_t)(s->nobj - s->used);
        out->blocks += s->nobj;
        out->free_blocks += free_slots;
        out->free_bytes += free_slots * csize;
        if (free_slots > 0 && csize > out->largest_free)
            out->largest_free = csize;
    }
    /* Active large blocks and free large extents. */
    for (struct large_hdr *h = large_head; h != NULL; h = h->next)
        out->blocks++;
    for (struct extent *e = ext_free; e != NULL; e = e->next) {
        out->blocks++;
        out->free_blocks++;
        uint64_t cap = e->len > LARGE_HDR_SIZE ? e->len - LARGE_HDR_SIZE : 0;
        out->free_bytes += cap;
        if (cap > out->largest_free)
            out->largest_free = cap;
    }
    out->used = heap_mapped;
    for (struct extent *e = ext_free; e != NULL; e = e->next)
        out->used += e->len;
}
