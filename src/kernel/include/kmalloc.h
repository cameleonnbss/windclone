/* WindClone — kernel heap: kmalloc / kfree.
 *
 * The heap is a fixed window of virtual addresses in the low half
 * (HEAP_BASE, far from both the kernel and the HHDM). Each page we
 * actually need gets one physical frame mapped on demand through
 * paging_map_page() — so the heap grows page by page, never back.
 *
 * Allocation strategy (0.1.840): 32 size-class slabs for requests up to
 * 64 KiB (1.5x steps to 2048; classes <= 2048 share one 4 KiB page; larger
 * classes take ceil(size/4096) pages per object) and a page-granular large
 * arena with coalesced free extents
 * above that. An empty slab returns its frames to the PMM immediately; a freed
 * large extent unmaps its pages and keeps only the virtual range for reuse.
 *
 * NOT interrupt-safe: do not call kmalloc() from an IRQ handler yet.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_KMALLOC_H
#define WINDCLONE_KMALLOC_H

#include <stdint.h>
#include <stddef.h>

/* Map + initialise the heap arena. Requires paging_init() first. */
void kmalloc_init(void);

void *kmalloc(size_t bytes);
void  kfree(void *ptr);
void *kcalloc(size_t count, size_t bytes);   /* zeroed, one block */

/* Bytes of heap that are currently mapped into physical frames. */
size_t heap_mapped_bytes(void);

struct heap_stats {
    uint64_t mapped;       /* bytes backed by physical frames        */
    uint64_t used;         /* bytes of the virtual arena carved      */
    uint64_t live_bytes;   /* payload bytes in used blocks           */
    uint64_t peak_bytes;   /* highest live_bytes ever reached        */
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t blocks;       /* slab slots + large blocks + free extents */
    uint64_t free_blocks;  /* free slab slots + free large extents   */
    uint64_t free_bytes;   /* payload bytes in free blocks/extents   */
    uint64_t largest_free; /* payload bytes of the largest free unit */
};

void heap_get_stats(struct heap_stats *out);

#endif
