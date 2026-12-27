/* WindClone — host launcher for the freestanding /bin/sh (WC_HOST).
 *
 * Builds the argv+envp layout the kernel hands to _start (argv, NULL, envp)
 * and calls the shell with argv[0] set to /bin/sh.  The host test script
 * tests/host/sh_tests.sh drives this binary through real scripts.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void wc_sh_start(int argc, char **argv);

int main(int argc, char **argv, char **envp)
{
    int envc = 0;
    while (envp != NULL && envp[envc] != NULL)
        envc++;
    char **buf = (char **)malloc((size_t)(argc + 1 + envc + 1) * sizeof(char *));
    if (buf == NULL)
        return 125;
    for (int i = 0; i < argc; i++)
        buf[i] = argv[i];
    if (argc > 0)
        buf[0] = (char *)"/bin/sh";
    buf[argc] = NULL;
    for (int i = 0; i < envc; i++)
        buf[argc + 1 + i] = envp[i];
    buf[argc + 1 + envc] = NULL;
    wc_sh_start(argc, buf);
    return 0;
}
