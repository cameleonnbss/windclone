/* Amalgamated AAC decoder (Helix) for freestanding kernel. */
#include <stddef.h>
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wsign-compare"

static char aac_pool[256 * 1024];
static unsigned int aac_pool_used = 0;
static void *aac_pool_malloc(size_t sz) {
    if (aac_pool_used + sz > sizeof(aac_pool)) return 0;
    void *p = aac_pool + aac_pool_used;
    aac_pool_used += (sz + 7) & ~7u;
    return p;
}
static void aac_pool_free(void *p) { (void)p; }

/* Use static buffers instead of malloc/free. */
#define malloc(x) aac_pool_malloc(x)
#define free(x) aac_pool_free(x)

/* The AAC common header ships a strlen shim; rename it so it does not
 * collide with the kernel's own strlen. */
#define strlen aac_strlen

#include "../user/audio_aac.h"
#include "../user/audio_aac.c"
