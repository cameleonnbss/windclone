/* WindClone — fixed-capacity big integers, enough for an RSA-2048 check.
 *
 * TLS hands us two numbers a signature has to be judged with: an RSA modulus
 * read out of the server's certificate, and the signature itself. Both are 2048
 * bits in every certificate a real CA issues today, and this kernel has no
 * malloc and no libc, so the capacity is a compile-time constant instead of a
 * heap allocation: BN_LIMBS limbs of 32 bits, 64 of them, 2048 bits.
 *
 * There are no negative numbers here. Everything in this file is an unsigned
 * magnitude, which is all RSA needs; a signed type would add a sign rule to
 * every comparison without a single caller to use it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_BIGNUM_H
#define WINDCLONE_BIGNUM_H

#include <stdint.h>

/* 64 * 32 = 2048 bits. A 4096-bit key would need 128 limbs and a caller that
 * checked; refusing is honest, and tls.c refuses a certificate whose modulus
 * does not fit rather than verifying half of it. */
#define BN_LIMBS 64

/* Little-endian limbs: w[0] holds the least significant 32 bits, exactly the
 * order the arithmetic wants. `n` is the number of limbs in use, so a 256-bit
 * value costs eight limbs of work and not sixty-four. A zero has n == 0. */
typedef struct { int n; uint32_t w[BN_LIMBS]; } bn;

void bn_zero(bn *a);
void bn_set_u32(bn *a, uint32_t v);
int  bn_is_zero(const bn *a);

/* Big-endian is the wire and DER order, so these two are the only conversions
 * anybody needs. bn_from_be refuses input wider than the type (-1) instead of
 * truncating it; bn_to_be writes exactly len bytes and left-pads with zeros. */
int  bn_from_be(bn *a, const uint8_t *p, int len);
void bn_to_be(const bn *a, uint8_t *out, int len);

int  bn_cmp(const bn *a, const bn *b);          /* -1, 0, 1                   */
int  bn_bit(const bn *a, int i);                /* bit i, 0 when out of range */

void bn_add(bn *r, const bn *a, const bn *b);   /* mod 2^BN_LIMBS*32          */
void bn_sub(bn *r, const bn *a, const bn *b);   /* a >= b is required         */

/* r = (a * b) mod m. The product is formed in full (128 limbs) and reduced by
 * binary long division over the bits that are actually used, so a 256-bit
 * modulus does 256 reduction steps and not 2048. */
void bn_modmul(bn *r, const bn *a, const bn *b, const bn *m);

/* r = base^exp mod m, square-and-multiply from the top bit down. Works with an
 * exponent of any length; 65537 (the public exponent of essentially every RSA
 * key) is just a short one. */
void bn_modpow(bn *r, const bn *base, const bn *exp, const bn *m);

#endif
