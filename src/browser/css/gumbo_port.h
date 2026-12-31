/* WindClone — freestanding glue for the vendored gumbo-parser (Apache-2.0). */
#ifndef WC_GUMBO_PORT_H
#define WC_GUMBO_PORT_H
#include <stddef.h>
void *wc_gumbo_alloc(void *ud, size_t size);
void wc_gumbo_free(void *ud, void *ptr);
void wc_gumbo_reset(void);
size_t wc_gumbo_used(void);
void wc_gumbo_release(void);
#endif
