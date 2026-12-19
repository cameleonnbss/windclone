/* WindClone — /bin/vptest: deterministic video test launcher.
 * Uses local test MP4. No keyboard input or file needed.
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "vidplay_embed.c"

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    char *av[2];
    av[0] = (char *)"vptest";
    av[1] = (char *)"http://10.0.2.2:8080/demo_h264.mp4";
    vidplay_main(2, av);
    wc_exit(0);
}
