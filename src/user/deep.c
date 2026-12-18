/* WindClone — /bin/deep: overflow the user stack on purpose.
 *
 * Each frame carries a 256-byte volatile pad and recurses without a base case.
 * The user stack is mapped only down to USER_STACK_BOTTOM (0x7FC000), so the
 * next frames hit an unmapped page and the CPU raises #PF in ring 3. The
 * kernel must end this one process with SIGSEGV and keep the desktop, shell
 * and other tasks alive; the final line below must never appear. */
#include "wcstr.h"

static volatile unsigned long sink;
static volatile int keep_going = 1;

static void dive(unsigned long depth)
{
    if (!keep_going)
        return;
    volatile unsigned char pad[256];
    pad[0] = (unsigned char)depth;
    pad[255] = (unsigned char)(depth >> 8);
    sink += (unsigned long)pad[0] + (unsigned long)pad[255] + pad[128];
    dive(depth + 1);
    sink += pad[0];                 /* keeps the call from becoming a tail call */
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    wc_puts("[deep] recursing until the user stack guard page\n");
    dive(0);
    wc_puts("[deep] THIS LINE MUST NOT APPEAR\n");
    wc_exit(0);
}
