/* WindClone — /bin/memattack: tries to write the page /bin/memvictim owns at
 * 0x12000000 (0.1.885).
 *
 *   memattack own   maps 0x12000000 in its own address space and writes it.
 *                   The page must be a fresh private page (zero), not the
 *                   victim's magic value: same virtual address, different
 *                   physical memory, so the victim cannot be touched.
 *   memattack wild  writes 0x12000000 without mapping it. Ring 3 takes a
 *                   page fault and the kernel kills only this process with
 *                   SIGSEGV (code -11). The line after the write must never
 *                   appear.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define TARGET_ADDR 0x12000000UL
#define VICTIM_MAGIC 0xCAFEBABEUL

void _start(int argc, char **argv)
{
    int wild = (argc > 1 && argv[1] != 0 && argv[1][0] == 'w');
    unsigned long *p = (unsigned long *)TARGET_ADDR;

    if (wild) {
        wc_puts("[memattack] wild write to 0x12000000 (unmapped here)\n");
        *p = 0xDEADUL;
        wc_puts("[memattack] THIS LINE MUST NOT APPEAR\n");
        wc_exit(0);
    }

    void *r = wc_mmap(p, 4096, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED,
                      -1, 0);
    if (r == WC_MAP_FAILED) {
        wc_puts("[memattack] mmap failed\n");
        wc_exit(2);
    }
    unsigned long before = *p;
    *p = 0xBAD0BEEFUL;
    unsigned long after = *p;

    char line[160];
    unsigned n = 0;
    n = wc_app_str(line, n, "[memattack] own before ");
    n = wc_app_hex(line, n, before);
    n = wc_app_str(line, n, " after ");
    n = wc_app_hex(line, n, after);
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    if (before != 0 || before == VICTIM_MAGIC || after != 0xBAD0BEEFUL) {
        wc_puts("[memattack] own copy exposed victim memory\n");
        wc_exit(3);
    }
    wc_puts("[memattack] own copy isolated (zero page, not victim magic)\n");
    wc_exit(0);
}
