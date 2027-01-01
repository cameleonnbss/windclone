/* WindClone — /bin/memvictim: a process whose private page another process
 * will try to touch (0.1.884).
 *
 * It maps one page at the fixed address 0x12000000, writes a magic value,
 * prints "[memvictim] ready pid N magic cafebabe" and sleeps. After
 * the sleep it reads the page again: the value must still be the magic one.
 * Paired with /bin/memattack in the memisol scenario:
 *   - memattack own  maps the same virtual address in its own address space
 *                    and sees a private page (zero, not the magic value);
 *   - memattack wild writes the address without mapping it, takes a page
 *                    fault and is killed with SIGSEGV (-11).
 * If either attack changed this page, "[memvictim] CORRUPTED" is printed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define VICTIM_ADDR 0x12000000UL
#define VICTIM_MAGIC 0xCAFEBABEUL

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    unsigned long *page = (unsigned long *)VICTIM_ADDR;
    void *r = wc_mmap(page, 4096, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS | WC_MAP_FIXED,
                      -1, 0);
    if (r == WC_MAP_FAILED) {
        wc_puts("[memvictim] mmap failed\n");
        wc_exit(2);
    }
    *page = VICTIM_MAGIC;
    long pid = wc_getpid();

    char line[128];
    unsigned n = 0;
    n = wc_app_str(line, n, "[memvictim] ready pid ");
    n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
    n = wc_app_str(line, n, " magic ");
    n = wc_app_hex(line, n, (unsigned long)*page);
    n = wc_app_str(line, n, "\n");
    wc_write(STDOUT_FILENO, line, n);

    wc_sleep(3000);

    n = 0;
    if (*page == VICTIM_MAGIC) {
        n = wc_app_str(line, n, "[memvictim] intact pid ");
        n = wc_app_dec(line, n, (unsigned long)(pid < 0 ? 0 : pid));
        n = wc_app_str(line, n, " magic ");
        n = wc_app_hex(line, n, (unsigned long)*page);
        n = wc_app_str(line, n, "\n");
        wc_write(STDOUT_FILENO, line, n);
        wc_exit(0);
    }
    wc_puts("[memvictim] CORRUPTED by another process\n");
    wc_exit(3);
}
