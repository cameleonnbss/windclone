/* Amalgamated Helix MP3 decoder for freestanding kernel. */
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wsign-compare"

static char mp3_pool[256 * 1024];
static unsigned int mp3_pool_used = 0;
static void *mp3_malloc(unsigned int sz) {
    if (mp3_pool_used + sz > sizeof(mp3_pool)) return 0;
    void *p = mp3_pool + mp3_pool_used;
    mp3_pool_used += (sz + 7) & ~7u;
    return p;
}
static void mp3_free(void *p) { (void)p; }

#define DR_MP3_NO_STDIO 1

/* Use static buffers instead of malloc/free. */
#define malloc(x) mp3_malloc(x)
#define free(x) mp3_free(x)

#include "helix_mp3/pub/mp3dec.h"
#include "helix_mp3/pub/mp3common.h"

#include "helix_mp3/mp3dec.c"
#include "helix_mp3/mp3tabs.c"
#include "helix_mp3/real/buffers.c"
#include "helix_mp3/real/bitstream.c"
#include "helix_mp3/real/dct32.c"
#include "helix_mp3/real/dequant.c"
#include "helix_mp3/real/dqchan.c"
#include "helix_mp3/real/huffman.c"
#include "helix_mp3/real/hufftabs.c"
#include "helix_mp3/real/imdct.c"
#include "helix_mp3/real/polyphase.c"
#include "helix_mp3/real/scalfact.c"
#include "helix_mp3/real/stproc.c"
#include "helix_mp3/real/subband.c"
#include "helix_mp3/real/trigtabs.c"
