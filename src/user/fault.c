/* WindClone — /bin/fault: the program that proves a bad program does not take
 * the machine with it.
 *
 * Before v0.1.68 every CPU exception halted the kernel, so a single program
 * that touched an unmapped address stopped the desktop, the shell and every
 * other process — and the only way out was the power button. That was honest
 * for a kernel bug, but it was never honest for a *program's* mistake.
 *
 * This program makes the three mistakes a real one makes, chosen by argv:
 *
 *     fault        write to 0x1007fff4e — no page exists there, and the address
 *                  is the one the intermittent waiter fault reported once, so
 *                  the shape of the fault is the shape that was observed
 *     fault div    divide by zero (vector 0, SIGFPE)
 *     fault ud     execute ud2 (vector 6, SIGILL)
 *     fault ro     write to a .rodata string: the ELF loader mapped the
 *                  segment read-only, so the protection must hold (vector 14)
 *
 * Every run must end with the kernel saying which pid faulted, which signal
 * ended it and that the machine kept running. The line after the fault must
 * never appear; the shell's next prompt must. That is the whole claim, and a
 * test can check both halves without a screenshot.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

void _start(int argc, char **argv)
{
    wc_puts("[fault] alive - about to do something no program may do\n");

    if (argc > 1 && argv[1][0] == 'd') {
        wc_puts("[fault] dividing by zero\n");
        /* Inline asm, not 1 / zero: the C expression is undefined behaviour and
         * an optimiser is allowed to replace it with anything, including the
         * exit call below. The instruction is what the test needs to see. */
        __asm__ volatile("xor %%ecx, %%ecx\n\t"
                         "mov $1, %%eax\n\t"
                         "xor %%edx, %%edx\n\t"
                         "div %%ecx"
                         ::: "eax", "ecx", "edx", "cc");
    } else if (argc > 1 && argv[1][0] == 'u') {
        wc_puts("[fault] executing an invalid opcode\n");
        __asm__ volatile("ud2");
    } else if (argc > 1 && argv[1][0] == 'r') {
        wc_puts("[fault] writing to read-only .rodata\n");
        static const char rodata[] = "RODATA-PROTECTED";
        volatile char *p = (volatile char *)(uintptr_t)rodata;
        __asm__ volatile("" : "+r"(p));
        *p = 'X';                       /* #PF: PTE_USER without PTE_WRITE */
    } else {
        wc_puts("[fault] writing to 0x1007fff4e\n");
        volatile unsigned char *bad = (volatile unsigned char *)0x1007fff4eULL;
        *bad = 1;                       /* #PF: no page table entry there */
    }

    /* Reachable only if the kernel failed to end this process, which is the
     * failure the scenario is looking for. */
    wc_puts("[fault] THIS LINE MUST NOT APPEAR\n");
    wc_exit(0);
}
