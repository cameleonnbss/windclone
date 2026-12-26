/* WindClone — fixed-capacity unsigned big integers. See bignum.h.
 *
 * The only job this file has is RSA signature verification, and that job is
 * short: raise a 2048-bit signature to the public exponent 65537 modulo the
 * certificate's modulus, then compare the result with an encoded digest. Two
 * design choices follow from it and are worth stating, because a reviewer will
 * ask about both.
 *
 * 1) Schoolbook multiplication into a full double-width scratch array, then a
 *    bit-at-a-time long division. Barrett or Montgomery reduction would be
 *    faster; neither would be shorter, and this code runs once per handshake,
 *    not once per packet. The cost of one 2048-bit modpow with e = 65537 is
 *    seventeen modmuls - sixteen squarings and one multiply - which is
 *    milliseconds even on the emulator this system is tested on. Simplicity
 *    buys the property that matters here: a reader can check the reduction
 *    against the definition of remainder without knowing a trick.
 *
 * 2) It is NOT constant time, and nothing pretends it is. A branch on a
 *    secret would leak timing; here every input is public - a signature, a
 *    modulus and a public exponent that are already on the wire in clear - so
 *    a timing side channel tells an attacker what it already saw. The private
 *    half of any RSA key is not in this kernel at all, which is the real
 *    reason this trade is safe.
 *
 * The scratch arrays are file-static rather than automatic: a 2048-bit product
 * is 512 bytes and a kernel stack frame has no business carrying several of
 * them (see the -mno-red-zone build). Nothing here is reentrant, and nothing
 * calls it from an interrupt.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "bignum.h"
#include "string.h"

/* Drop leading zero limbs so `n` always means "limbs that can be non-zero".
 * Every entry point and every operation ends with this, which is what keeps a
 * 256-bit modulus cheap: the reduction below looks at n and not at BN_LIMBS. */
static void bn_trim(bn *a)
{
    while (a->n > 0 && a->w[a->n - 1] == 0)
        a->n--;
    if (a->n == 0)
        memset(a->w, 0, sizeof a->w);
}

void bn_zero(bn *a)
{
    memset(a->w, 0, sizeof a->w);
    a->n = 0;
}

void bn_set_u32(bn *a, uint32_t v)
{
    bn_zero(a);
    if (v != 0) {
        a->w[0] = v;
        a->n = 1;
    }
}

int bn_is_zero(const bn *a)
{
    return a->n == 0;
}

int bn_from_be(bn *a, const uint8_t *p, int len)
{
    bn_zero(a);
    if (len < 0)
        return -1;
    if (len > BN_LIMBS * 4)
        return -1;                       /* wider than this type can hold */

    /* Walk from the least significant byte so the limb index falls out of the
     * position: byte k (from the end) belongs to limb k / 4, shift 8*(k % 4). */
    for (int k = 0; k < len; k++) {
        uint8_t byte = p[len - 1 - k];
        a->w[k / 4] |= (uint32_t)byte << (8 * (k % 4));
    }
    a->n = (len + 3) / 4;
    bn_trim(a);
    return 0;
}

void bn_to_be(const bn *a, uint8_t *out, int len)
{
    if (len <= 0)
        return;
    memset(out, 0, (size_t)len);
    /* Little-endian limbs to big-endian bytes, from the low end backwards. */
    for (int k = 0; k < len && k < BN_LIMBS * 4; k++) {
        uint32_t limb = a->w[k / 4];
        out[len - 1 - k] = (uint8_t)(limb >> (8 * (k % 4)));
    }
}

int bn_cmp(const bn *a, const bn *b)
{
    if (a->n != b->n)
        return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--) {
        if (a->w[i] != b->w[i])
            return a->w[i] < b->w[i] ? -1 : 1;
    }
    return 0;
}

int bn_bit(const bn *a, int i)
{
    if (i < 0 || i >= BN_LIMBS * 32)
        return 0;
    return (int)((a->w[i / 32] >> (i % 32)) & 1u);
}

void bn_add(bn *r, const bn *a, const bn *b)
{
    bn t;
    int n = a->n > b->n ? a->n : b->n;
    uint64_t carry = 0;

    bn_zero(&t);
    for (int i = 0; i < n; i++) {
        uint64_t s = carry;
        if (i < a->n) s += a->w[i];
        if (i < b->n) s += b->w[i];
        t.w[i] = (uint32_t)s;
        carry = s >> 32;
    }
    /* A carry past the top limb is dropped: the public contract is mod 2^2048,
     * and no caller here has a wider number to lose. */
    t.n = n;
    bn_trim(&t);
    *r = t;
}

void bn_sub(bn *r, const bn *a, const bn *b)
{
    bn t;
    int64_t borrow = 0;

    bn_zero(&t);
    for (int i = 0; i < a->n; i++) {
        int64_t d = (int64_t)a->w[i] - borrow - (i < b->n ? (int64_t)b->w[i] : 0);
        if (d < 0) {
            d += (int64_t)1 << 32;
            borrow = 1;
        } else {
            borrow = 0;
        }
        t.w[i] = (uint32_t)d;
    }
    t.n = a->n;
    bn_trim(&t);
    *r = t;
}

/* --- the scratch the contract talks about --------------------------------
 * `prod` holds twice the width because that is what an n-limb by n-limb
 * product needs. `rem` holds one limb more than the modulus: while reducing,
 * the running remainder is doubled before the compare, and a value just under
 * a 2048-bit modulus doubled needs 2049 bits. The extra limb is the space for
 * that one bit. */
static uint32_t prod[BN_LIMBS * 2];
static uint32_t rem[BN_LIMBS + 1];
static uint32_t modw[BN_LIMBS];

/* out = a * b, schoolbook, into little-endian limbs. Lengths are explicit so
 * the caller does not have to zero the rest of a full-width array. */
static int bn_mul_raw(const bn *a, const bn *b, uint32_t *out)
{
    int an = a->n, bn = b->n;

    memset(out, 0, sizeof(uint32_t) * (size_t)(an + bn));
    for (int i = 0; i < an; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < bn; j++) {
            uint64_t cur = (uint64_t)a->w[i] * b->w[j] + out[i + j] + carry;
            out[i + j] = (uint32_t)cur;
            carry = cur >> 32;
        }
        out[i + bn] = (uint32_t)carry;   /* the column was zero before */
    }
    return an + bn;
}

/* r = a mod m. `a` is a raw limb array of `an` limbs, any width; `m` is
 * normalised and non-zero and not one. This is the textbook binary division:
 * bring down one bit at a time, keep the remainder below m, subtract when the
 * shifted remainder reaches it. The cost is the bit length of `a` times the
 * limb count of `m` - which is why a 256-bit modulus is not charged for the
 * 2048-bit capacity. */
static void bn_reduce(const uint32_t *a, int an, const bn *m, bn *r)
{
    int mn = m->n;
    int top = an * 32;

    for (int i = 0; i < mn + 1; i++)
        rem[i] = 0;
    for (int i = 0; i < mn; i++)
        modw[i] = m->w[i];

    /* Skip the leading zero bits of the dividend: the first real bit brings
     * down a 0 remainder and costs a shift for nothing. */
    while (top > 0 && ((a[(top - 1) / 32] >> ((top - 1) % 32)) & 1u) == 0)
        top--;

    for (int bit = top - 1; bit >= 0; bit--) {
        /* rem = rem * 2 + the next bit of the dividend. */
        uint32_t carry = (a[bit / 32] >> (bit % 32)) & 1u;
        for (int i = 0; i < mn + 1; i++) {
            uint32_t next = rem[i] >> 31;
            rem[i] = (rem[i] << 1) | carry;
            carry = next;
        }

        /* Compare with the modulus, which lives in the low mn limbs; the extra
         * limb of rem is 0 or 1 and settles the compare when it is 1. */
        int ge;
        if (rem[mn] != 0) {
            ge = 1;
        } else {
            ge = 1;
            for (int i = mn - 1; i >= 0; i--) {
                if (rem[i] != modw[i]) {
                    ge = rem[i] > modw[i];
                    break;
                }
            }
        }
        if (ge) {
            int64_t borrow = 0;
            for (int i = 0; i < mn + 1; i++) {
                int64_t d = (int64_t)rem[i] - borrow
                            - (i < mn ? (int64_t)modw[i] : 0);
                if (d < 0) {
                    d += (int64_t)1 << 32;
                    borrow = 1;
                } else {
                    borrow = 0;
                }
                rem[i] = (uint32_t)d;
            }
        }
    }

    bn_zero(r);
    r->n = mn;
    for (int i = 0; i < mn; i++)
        r->w[i] = rem[i];
    bn_trim(r);
}

void bn_modmul(bn *r, const bn *a, const bn *b, const bn *m)
{
    bn mm = *m;
    bn res;

    bn_trim(&mm);
    if (bn_is_zero(&mm)) {
        bn_zero(r);
        return;
    }
    if (mm.n == 1 && mm.w[0] == 1) {
        bn_zero(r);
        return;
    }

    int pn = bn_mul_raw(a, b, prod);
    bn_reduce(prod, pn, &mm, &res);
    *r = res;
}

void bn_modpow(bn *r, const bn *base, const bn *exp, const bn *m)
{
    /* Local copies because the caller is allowed to alias: tls.c calls this as
     * modpow(out, sig, e, n) with distinct names, but a rule that depends on
     * that is a rule nobody will remember. The accumulator and the squared
     * temporary are static for the same stack reason as the scratch above. */
    static bn acc, tmp;
    bn mm = *m;
    bn bb = *base;
    bn ee = *exp;
    int top = ee.n * 32;

    bn_trim(&mm);
    if (bn_is_zero(&mm)) {
        bn_zero(r);
        return;
    }
    if (mm.n == 1 && mm.w[0] == 1) {
        bn_zero(r);
        return;
    }

    /* base mod m first, so every later multiply starts in range even when the
     * caller hands us a signature padded to the modulus width. Multiplying by
     * one and reducing is exactly that, and it reuses the one reduction path
     * a bug would have to be fixed in. */
    {
        bn one;
        bn_set_u32(&one, 1);
        bn_modmul(&bb, &bb, &one, &mm);   /* base mod m; safe when r == a */
        acc = one;                       /* m > 1, so 1 is in range        */
    }

    while (top > 0 && bn_bit(&ee, top - 1) == 0)
        top--;

    for (int i = top - 1; i >= 0; i--) {
        bn_modmul(&tmp, &acc, &acc, &mm);
        acc = tmp;
        if (bn_bit(&ee, i)) {
            bn_modmul(&tmp, &acc, &bb, &mm);
            acc = tmp;
        }
    }
    *r = acc;
}
