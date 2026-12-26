/* WindClone — tiny DEFLATE/gzip/zlib decoder for fetched pages. */
#ifndef WINDCLONE_INFLATE_H
#define WINDCLONE_INFLATE_H

#include <stdint.h>

/* encoding: 1 = gzip, 2 = zlib/raw deflate. Returns 0 on success. */
int inflate_decode(const uint8_t *in, int inlen, int encoding,
                   uint8_t *out, int outcap, int *outlen);

#endif
