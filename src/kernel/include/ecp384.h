/* WindClone — NIST P-384 (secp384r1) ECDSA verification.
 * Same Montgomery/Jacobian design as ecp256.c, for the P-384 keys that sign
 * public server certificates. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_ECP384_H
#define WINDCLONE_ECP384_H

#include <stdint.h>

/* Verify an ECDSA signature over a 48-byte SHA-384 digest.
 * pub is the uncompressed point 0x04 || X || Y (97 bytes); r and s are
 * big-endian 48-byte scalars. Returns 1 when valid, 0 otherwise. */
int ecp384_verify(const uint8_t pub[97], const uint8_t hash[48],
                  const uint8_t r[48], const uint8_t s[48]);

#endif
