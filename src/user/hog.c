/* WindClone — /bin/hog: an image larger than the per-process memory budget.
 *
 * Its 66 MiB BSS asks the loader for more pages than PROC_MEM_LIMIT_PAGES
 * allows (16392 pages including the stack, 65568 KiB, following the 64 MiB
 * ELF ceiling). It is linked above the user stack window
 * (linkers/hog.ld) so the request is refused by the page budget and not
 * earlier by the stack-collision fence. The kernel must refuse to build the
 * process without crashing, keep the shell alive, and leave the failed slot
 * free. The print below must never execute.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static volatile unsigned char hog_mem[66 * 1024 * 1024];

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    hog_mem[0] = 1;
    hog_mem[sizeof hog_mem - 1] = 2;
    wc_puts("hog: THIS LINE MUST NOT APPEAR\n");
    wc_exit(0);
}
