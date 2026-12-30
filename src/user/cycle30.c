/* WindClone — /bin/cycle30: 30 cycles de creation de processus (v0.1.804).
 *
 * Chaque cycle lance /bin/true par spawn/exec, attend sa fin et verifie son
 * code de sortie. Le scenario QEMU `cycle30` enchaine ce programme avec
 * `modtest` (30 cycles chargement/dechargement de module) et compare
 * `meminfo` avant/apres : pmm_free, procs, fds et udp doivent etre identiques.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"

#define CYCLES 30

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char *sargv[2];
    sargv[0] = (char *)"true";
    sargv[1] = 0;
    for (int i = 0; i < CYCLES; i++) {
        long pid = wc_spawn_args("/bin/true", 1, sargv);
        if (pid < 0) {
            wc_puts("[cycle30] spawn failed\n");
            wc_exit(21);
        }
        int st = -1;
        long w = wc_waitpid(pid, &st, 0);
        if (w != pid || st != 0) {
            wc_puts("[cycle30] wait failed\n");
            wc_exit(22);
        }
    }
    wc_puts("[cycle30] PASS cycles=30 spawns=30\n");
    wc_exit(0);
}
