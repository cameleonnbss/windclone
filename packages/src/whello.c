/* WindClone — whello: petit outil de salutation (paquet apt "hello").
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    wc_puts("Bonjour de WindClone (paquet apt hello)!\n");
    wc_exit(0);
}
