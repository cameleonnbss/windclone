/* WindClone — kernel heap: kmalloc / kfree.
 *
 * The heap is a fixed window of virtual addresses in the low half
 * (HEAP_BASE, far from both the kernel and the HHDM). Each page we
 * actually need gets one physical frame mapped on demand through
 * paging_map_page() — so the heap grows page by page, never back.
 *
 * Allocation strategy (0.1.843): 32 size-class slabs for requests up to
 * 64 KiB (1.5x steps to 2048; classes <= 2048 share one 4 KiB page; larger
 * classes take ceil(size/4096) pages per object). Requests above the largest
 * class get a page-aligned run in the large virtual area, mapped frame by
 * frame from the physical buddy allocator and described outside the block.
 * An empty slab returns its pages to the buddy immediately, and a freed large
 * block unmaps all its pages and returns them to the buddy (which coalesces
 * them); neither leaves a stranded page or a stale virtual extent.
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
    uint64_t mapped;       /* bytes backed by physical frames right now */
    uint64_t used;         /* mapped bytes (same as mapped)             */
    uint64_t live_bytes;   /* payload bytes in used blocks              */
    uint64_t peak_bytes;   /* highest live_bytes ever reached           */
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t blocks;       /* active slab slots + active large blocks   */
    uint64_t free_blocks;  /* unused slots + page-tail slack units      */
    uint64_t free_bytes;   /* slack inside mapped, live units           */
    uint64_t largest_free; /* largest single slack unit in mapped units */
};

void heap_get_stats(struct heap_stats *out);

#endif
