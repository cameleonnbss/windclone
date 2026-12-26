/* WindClone — SHA-384 for certificate signatures and ECDSA P-384.
 * FIPS 180-4, the SHA-512 compression function with the SHA-384 IV and
 * truncation to 48 bytes. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_SHA384_H
#define WINDCLONE_SHA384_H

#include <stddef.h>
#include <stdint.h>

void sha384_hash(const void *data, size_t len, uint8_t out[48]);

#endif
