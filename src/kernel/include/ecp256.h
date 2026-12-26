/* WindClone — NIST P-256 (secp256r1) ECDH, the curve under TLS.
 *
 * Every TLS 1.2 handshake this kernel makes with a modern server starts with
 * an ECDHE key exchange: the server picks a curve, sends a public point, and
 * both sides multiply. The curve the harness and OpenSSL will agree on is
 * P-256, so this file is the smallest honest implementation of that one curve
 * and nothing else - no ASN.1, no generic big-number library, no allocation.
 *
 * The arithmetic is the standard one from FIPS 186-4 and SEC 1:
 *
 *   p  = 2^256 - 2^224 + 2^192 + 2^96 - 1
 *   a  = -3 mod p
 *   b  = 0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b
 *
 * Field elements are eight 32-bit limbs, little-endian, and live in Montgomery
 * form (x*2^256 mod p) while a computation runs. The reason is speed, not
 * taste: Montgomery multiplication turns a reduction into eight fixed passes
 * over eight limbs, with no branch on secret data and no long division. A
 * scalar multiply - 256 doublings and about 128 additions - finishes in a few
 * milliseconds, which is what lets the kernel run the handshake from the idle
 * loop without the desktop freezing.
 *
 * Points are Jacobian (X/Z^2, Y/Z^3) during the scalar multiply, because an
 * affine addition needs a field inversion and 384 of those would cost more
 * than the whole rest of the handshake. The inversion happens once, at the
 * end, through Fermat's little theorem: Z^(p-2) mod p.
 *
 * What this file deliberately does not do: validate a certificate, generate
 * an RSA key, compress a point, or support any curve but the one above. Those
 * are separate jobs (tls.c verifies the signature; there is no RSA key to
 * generate here). The private scalar comes from wc_rand_bytes(), which lives
 * in the kernel's RNG and is declared below rather than defined, so this unit
 * stays testable on a host with a stub.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ECP256_H
#define WINDCLONE_ECP256_H

#include <stdint.h>

/* Fill `out` with `len` bytes of the kernel's random source. Implemented in
 * rand.c (RDRAND when the CPU has it, a hash-based generator otherwise); the
 * only requirement this file makes of it is that two calls do not return the
 * same bytes in a predictable pattern. */
void wc_rand_bytes(uint8_t *out, int len);

/* Generate a key pair. `priv` receives a 32-byte big-endian scalar in the
 * range [1, n-1]; `pub` receives the uncompressed point 0x04 || X || Y with X
 * and Y in 32-byte big-endian form. Returns 0 on success, -1 if the random
 * source kept handing back an unusable scalar (practically impossible, but the
 * caller gets an answer rather than a silently weak key). */
int ecp256_keygen(uint8_t priv[32], uint8_t pub[65]);

/* ECDH: multiply the peer's uncompressed point by `priv` and write the
 * 32-byte big-endian X coordinate of the shared point into `x_out`.
 *
 * The peer point is untrusted input from the network, so every check that
 * matters happens here: the encoding byte must be 0x04, both coordinates must
 * be below p, the point must satisfy y^2 = x^3 - 3x + b (a point off the curve
 * would put the multiplication in a group the server did not choose), the
 * scalar must be in [1, n-1], and the result must not be the point at
 * infinity. Returns 0 when x_out holds the secret, -1 otherwise. */
int ecp256_shared(const uint8_t priv[32], const uint8_t peer[65],
                  uint8_t x_out[32]);

/* Verify an ECDSA signature over a 32-byte SHA-256 digest. `pub` is the
 * uncompressed point 0x04 || X || Y (65 bytes); r and s are big-endian
 * 32-byte scalars. Returns 1 when valid, 0 otherwise. */
int ecp256_verify(const uint8_t pub[65], const uint8_t hash[32],
                  const uint8_t r[32], const uint8_t s[32]);

#endif
