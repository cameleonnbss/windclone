/* WindClone — /bin/cowtest: prove copy-on-write fork isolation (v0.1.785).
 *
 * The parent fills a BSS array, a scalar and a stack local, then forks. The
 * child must see the inherited values, overwrite them and exit 0; the parent
 * must still see its own values untouched after wait() (its stack page and
 * data page were shared read-only with PTE_COW and broke on first write).
 * Finally the parent writes its BSS page itself, proving the shared-only
 * frame is unshared even when the child has already exited.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

static volatile unsigned long gdata[1024];
static volatile unsigned long gsmall;

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    unsigned long local = 0x44444444UL;
    gdata[0] = 0x11111111UL;
    gdata[511] = 0x22222222UL;
    gdata[1023] = 0x33333333UL;
    gsmall = 0x5555UL;

    long pid = wc_fork();
    if (pid == 0) {
        if (gdata[0] != 0x11111111UL || gdata[511] != 0x22222222UL ||
            gdata[1023] != 0x33333333UL || gsmall != 0x5555UL ||
            local != 0x44444444UL) {
            wc_puts("[cowtest] child: inherited values wrong\n");
            wc_exit(2);
        }
        gdata[0] = 0xAAAAAAAAUL;
        gdata[511] = 0xBBBBBBBBUL;
        gsmall = 0xCCCCUL;
        local = 0xDDDDDDDDUL;
        if (gdata[0] != 0xAAAAAAAAUL || gdata[511] != 0xBBBBBBBBUL ||
            gsmall != 0xCCCCUL || local != 0xDDDDDDDDUL) {
            wc_puts("[cowtest] child: private writes lost\n");
            wc_exit(3);
        }
        wc_puts("[cowtest] child: private copy modified\n");
        wc_exit(0);
    }
    if (pid < 0) {
        wc_puts("[cowtest] fork failed\n");
        wc_exit(4);
    }
    int code = 999;
    long w = wc_wait(&code);
    if (w != pid || code != 0) {
        wc_puts("[cowtest] parent: wait failed\n");
        wc_exit(5);
    }
    if (gdata[0] != 0x11111111UL || gdata[511] != 0x22222222UL ||
        gdata[1023] != 0x33333333UL || gsmall != 0x5555UL ||
        local != 0x44444444UL) {
        wc_puts("[cowtest] parent: child changed parent memory\n");
        wc_exit(6);
    }
    gdata[0] = 0x99999999UL;
    local = 0xEEEEEEEEUL;
    if (gdata[0] != 0x99999999UL || local != 0xEEEEEEEEUL) {
        wc_puts("[cowtest] parent: own write lost\n");
        wc_exit(7);
    }
    wc_puts("cowtest: PASS COW child/parent isolated, stack and data copies\n");
    wc_exit(0);
}
