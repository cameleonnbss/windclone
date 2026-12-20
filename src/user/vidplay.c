/* WindClone — /bin/vidplay: thin entry point sharing vidplay_embed.c.
 *
 * The full implementation (MP4/AVI/raw, H.264, AAC master clock, streaming,
 * 20 s timer exit, `vidplay: done frames=` marker, ring-buffer reader) lives in
 * vidplay_embed.c, which is also included by the browser. Keeping a single
 * copy avoids drift between the standalone player and the embedded one.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "jpeg.h"
#include "vidbuf.h"
#include "vidplay_embed.c"

void _start(int argc, char **argv)
{
    vidplay_main(argc, argv);
}
