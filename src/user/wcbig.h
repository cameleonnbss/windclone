/* Demand-paged mmap buffers for the browser (big page, JS, video, images).
 * Each buffer is a separate anonymous VMA mapped on first use: only the pages
 * actually touched use physical RAM, and the browser ELF image stays well
 * below the 64 MiB loader ceiling. Returns 0 if the kernel refuses the VMA. */
#ifndef WINDCLONE_WCBIG_H
#define WINDCLONE_WCBIG_H
#include "wcuser.h"
static void *wc_big_alloc(void **slot, unsigned long bytes)
{
    if (*slot)
        return *slot;
    void *p = wc_mmap(0, bytes, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == WC_MAP_FAILED || (long)p < 0)
        return 0;
    *slot = p;
    return p;
}
#endif
