/* WindClone — BearSSL platform glue: no OS entropy seeder.
 * The TLS client injects 32 bytes from wc_rand_bytes() before each handshake,
 * so BearSSL never needs to open /dev/urandom or a Win32 RNG.
 * SPDX-License-Identifier: MIT */
#include "bearssl.h"

br_prng_seeder br_prng_seeder_system(const char **name)
{
    if (name)
        *name = 0;
    return 0;
}
