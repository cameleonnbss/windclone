/* WindClone — kernel heap implementation (first-fit free list).
 * SPDX-License-Identifier: MIT
 */
#include "kmalloc.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"
#include "log.h"       /* kerror: report out-of-memory in the error journal */

void panic(const char *why);

/* Virtual window for the heap: 256 GiB mark. Comfortably far from
 * virtual 0 (NULL trap), from the kernel at -2 GiB and from whatever
 * range the HHDM occupies. */
#define HEAP_BASE        0x4000000000ULL
#define HEAP_MAX_SIZE    (64ULL * 1024 * 1024)   /* virtual reservation */
#define HEAP_GROW_STEP   (64ULL * 1024)          /* map in 64 KiB units */

#define BLOCK_MAGIC      0x5743484BU             /* "WCHEK" */
#define HDR_SIZE         32                      /* sizeof(block) padded */
#define ALIGN_UP(x, a)   (((x) + (a) - 1) & ~((uint64_t)(a) - 1))

struct block {
    uint64_t magic;               /* 0  */
    uint64_t size;                /* 8  : payload bytes */
    struct block *next;           /* 16 : always ascending addresses */
    int      used;                /* 24 */
    uint8_t  pad[4];              /* 28 -> exactly HDR_SIZE = 32 */
};

static struct block *list_head;
static uint64_t heap_used;        /* bytes of the arena already carved   */
static uint64_t heap_mapped;      /* bytes actually backed by frames     */
static uint64_t heap_live;        /* payload bytes in used blocks        */
static uint64_t heap_peak;
static uint64_t heap_alloc_calls;
static uint64_t heap_free_calls;

static void add_block(void *addr, uint64_t size)
{
    struct block *b = addr;
    b->magic = BLOCK_MAGIC;
    b->size  = size;
    b->used  = 0;
    b->next  = NULL;
    if (list_head == NULL)
        list_head = b;
    else {
        struct block *t = list_head;
        while (t->next != NULL)
            t = t->next;
        t->next = b;
    }
}

/* Back `want` more bytes of the virtual window with real frames. */
static int heap_grow(uint64_t want)
{
    uint64_t target = heap_used + ALIGN_UP(want, FRAME_SIZE);
    if (target > HEAP_MAX_SIZE)
        return 0;                       /* reservation exhausted */
    while (heap_mapped < target) {
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            return 0;
        paging_map_page(HEAP_BASE + heap_mapped, phys,
                        PTE_PRESENT | PTE_WRITE);
        heap_mapped += FRAME_SIZE;
    }
    return 1;
}

void kmalloc_init(void)
{
    list_head = NULL;
    heap_used = 0;
    heap_mapped = 0;
    heap_live = 0;
    heap_peak = 0;
    heap_alloc_calls = 0;
    heap_free_calls = 0;

    /* Seed the arena with one block right at the base. */
    if (!heap_grow(HEAP_GROW_STEP))
        panic("kmalloc: cannot back the first heap pages");
    uint64_t payload = HEAP_GROW_STEP - HDR_SIZE;
    add_block((void *)HEAP_BASE, payload);
    heap_used = HEAP_GROW_STEP;

    serial_write("kmalloc: heap live at 0x4000000000, ");
    serial_write_dec(heap_mapped / 1024);
    serial_write(" KiB mapped\n");
}

void *kmalloc(size_t bytes_v)
{
    /* Reject a request larger than the whole arena before ALIGN_UP can wrap
     * around and hand back a tiny block for a huge size (a classic overflow
     * that turns an OOM into a silent heap corruption). */
    if ((uint64_t)bytes_v > HEAP_MAX_SIZE) {
        kerror("OOM kmalloc %u bytes exceeds the heap arena",
               (unsigned)bytes_v);
        return NULL;
    }
    uint64_t bytes = ALIGN_UP((uint64_t)bytes_v, 16);
    if (bytes == 0)
        bytes = 16;

    for (struct block *b = list_head; b != NULL; b = b->next) {
        if (b->used || b->magic != BLOCK_MAGIC || b->size < bytes)
            continue;
        /* split the tail off if it is worth a new block */
        if (b->size >= bytes + HDR_SIZE + 16) {
            struct block *fresh = (struct block *)((uint8_t *)b + HDR_SIZE + bytes);
            fresh->magic = BLOCK_MAGIC;
            fresh->size  = b->size - bytes - HDR_SIZE;
            fresh->used  = 0;
            fresh->next  = b->next;
            b->next      = fresh;
            b->size      = bytes;
        }
        b->used = 1;
        heap_alloc_calls++;
        heap_live += b->size;
        if (heap_live > heap_peak)
            heap_peak = heap_live;
        return (uint8_t *)b + HDR_SIZE;
    }

    /* nothing free: grow the arena and retry once */
    if (!heap_grow(bytes + HDR_SIZE + HEAP_GROW_STEP)) {
        kerror("OOM kmalloc %u bytes (heap used %u/%u)",
               (unsigned)bytes_v, (unsigned)heap_used,
               (unsigned)HEAP_MAX_SIZE);
        return NULL;
    }
    add_block((void *)(HEAP_BASE + heap_used),
              heap_mapped - heap_used - HDR_SIZE);
    heap_used += ALIGN_UP(heap_mapped - heap_used, FRAME_SIZE);
    return kmalloc(bytes_v);
}

/* Return whole pages at the tail of the arena to pmm when the last block is
 * free. Without this the heap only ever grew: every transient allocation left
 * its frames mapped for the rest of the session. The trim keeps the arena
 * contiguous (a partially filled last page stays mapped and the last block is
 * shrunk to end on the new boundary) and never shrinks below one growth step. */
static void heap_trim(void)
{
    while (heap_used > HEAP_GROW_STEP) {
        struct block *prev = NULL, *last = list_head;
        while (last != NULL && last->next != NULL) {
            prev = last;
            last = last->next;
        }
        if (last == NULL || last->used)
            break;
        uint64_t start = (uint64_t)(uintptr_t)last - HEAP_BASE;
        uint64_t new_used;
        if ((start & (FRAME_SIZE - 1)) == 0) {
            if (start < HEAP_GROW_STEP)
                break;
            if (prev != NULL)
                prev->next = NULL;
            else
                list_head = NULL;
            new_used = start;
        } else {
            new_used = ALIGN_UP(start + HDR_SIZE + 16, FRAME_SIZE);
            if (new_used >= heap_used)
                break;
            last->size = new_used - start - HDR_SIZE;
        }
        while (heap_mapped > new_used) {
            heap_mapped -= FRAME_SIZE;
            uint64_t va = HEAP_BASE + heap_mapped;
            uint64_t phys = paging_translate(va);
            paging_unmap_page(va);
            if (phys != 0)
                pmm_free_frame(phys);
        }
        heap_used = new_used;
    }
}

void kfree(void *ptr_v)
{
    if (ptr_v == NULL)
        return;
    /* Validate the pointer against the block list before touching it: a
     * foreign pointer (stack address, interior pointer, stale free) must not
     * be dereferenced and must not halt the machine. The block stays intact
     * and the caller gets a clear error line instead of a panic. */
    struct block *prev = NULL;
    struct block *b = list_head;
    while (b != NULL && (void *)((uint8_t *)b + HDR_SIZE) != ptr_v) {
        prev = b;
        b = b->next;
    }
    if (b == NULL) {
        kerror("kfree: foreign pointer ignored (not an allocated heap block)");
        return;
    }
    if (b->magic != BLOCK_MAGIC) {
        kerror("kfree: corrupted block ignored");
        return;
    }
    if (!b->used) {
        kerror("kfree: double free ignored (block already free)");
        return;
    }
    b->used = 0;
    heap_free_calls++;
    if (heap_live >= b->size)
        heap_live -= b->size;
    else
        heap_live = 0;
    /* backward coalesce: absorb the previous block when it is adjacent and
     * free. Forward-only coalescing left a two-block hole unusable by any
     * allocation larger than one half, which is how repeated open/close of
     * different-size surfaces fragmented the heap. */
    if (prev != NULL && !prev->used &&
        (struct block *)((uint8_t *)prev + HDR_SIZE + prev->size) == b) {
        prev->size += HDR_SIZE + b->size;
        prev->next = b->next;
        b = prev;
    }
    /* forward coalesce: absorb the next block while it is adjacent
     * and already free — the classic trick that beats fragmentation */
    while (b->next != NULL && b->next->used == 0 &&
           b->next == (struct block *)((uint8_t *)b + HDR_SIZE + b->size)) {
        struct block *n = b->next;
        b->size += HDR_SIZE + n->size;
        b->next  = n->next;
    }
    heap_trim();
}

void *kcalloc(size_t count, size_t bytes)
{
    if (count == 0 || bytes == 0)
        return kmalloc(0);              /* avoid the divide-by-zero below */
    uint64_t total = (uint64_t)count * (uint64_t)bytes;
    if (total / (uint64_t)bytes != (uint64_t)count)
        return NULL;                    /* multiplication overflow */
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
    out->used = heap_used;
    out->live_bytes = heap_live;
    out->peak_bytes = heap_peak;
    out->alloc_calls = heap_alloc_calls;
    out->free_calls = heap_free_calls;
    for (struct block *b = list_head; b != NULL; b = b->next) {
        out->blocks++;
        if (!b->used) {
            out->free_blocks++;
            out->free_bytes += b->size;
            if (b->size > out->largest_free)
                out->largest_free = b->size;
        }
    }
}
