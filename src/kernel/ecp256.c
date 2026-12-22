/* WindClone — NIST P-256 (secp256r1) ECDH. See ecp256.h for the contract.
 *
 * The whole file is one choice repeated: do the arithmetic the way a 1970s
 * textbook would, then make it fast enough by changing the representation, not
 * the algorithm. A field element is eight 32-bit words; addition and
 * subtraction are word loops with one conditional subtraction of p;
 * multiplication is schoolbook 8x8 followed by Montgomery reduction. Nothing
 * here branches on the value of a secret scalar except the loop that reads its
 * bits, and that is the same loop a double-and-add always has.
 *
 * Layout of this file:
 *   1. the curve constants, in Montgomery form where they are used as fields
 *   2. field addition, subtraction, comparison and conversion
 *   3. Montgomery multiplication and inversion
 *   4. Jacobian point double, add and scalar multiply
 *   5. the two public entry points
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "ecp256.h"
#include "bignum.h"
#include "string.h"

/* --- 1. the curve ------------------------------------------------------- */

/* p = 2^256 - 2^224 + 2^192 + 2^96 - 1, little-endian 32-bit limbs. Its low
 * word is 0xffffffff, which is why the Montgomery constant below is 1: -p^-1
 * mod 2^32 = 1 when p = -1 mod 2^32. */
static const uint32_t P_LIMB[8] = {
    0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000001u, 0xffffffffu,
};

/* The group order n, used only to reject a private scalar outside [1, n-1]. */
static const uint32_t N_LIMB[8] = {
    0xfc632551u, 0xf3b9cac2u, 0xa7179e84u, 0xbce6faadu,
    0xffffffffu, 0xffffffffu, 0x00000000u, 0xffffffffu,
};

/* p - 2, the exponent of the Fermat inversion a^(p-2). */
static const uint32_t P_MINUS_2_LIMB[8] = {
    0xfffffffdu, 0xffffffffu, 0xffffffffu, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000001u, 0xffffffffu,
};

/* Montgomery constants: R = 2^256. b*R, -3*R, R and R^2 mod p are precomputed
 * so no boot-time setup is needed; they were derived with Python and are part
 * of the curve, not of the machine. */
static const uint32_t B_MONT_LIMB[8] = {
    0x29c4bddfu, 0xd89cdf62u, 0x78843090u, 0xacf005cdu,
    0xf7212ed6u, 0xe5a220abu, 0x04874834u, 0xdc30061du,
};
static const uint32_t A_MONT_LIMB[8] = {          /* a = -3 */
    0xfffffffcu, 0xffffffffu, 0xffffffffu, 0x00000003u,
    0x00000000u, 0x00000000u, 0x00000004u, 0xfffffffcu,
};
static const uint32_t ONE_MONT_LIMB[8] = {        /* 1 * R mod p */
    0x00000001u, 0x00000000u, 0x00000000u, 0xffffffffu,
    0xffffffffu, 0xffffffffu, 0xfffffffeu, 0x00000000u,
};
static const uint32_t R2_LIMB[8] = {              /* R^2 mod p */
    0x00000003u, 0x00000000u, 0xffffffffu, 0xfffffffbu,
    0xfffffffeu, 0xffffffffu, 0xfffffffdu, 0x00000004u,
};

/* The base point G, in Montgomery form. */
static const uint32_t GX_MONT_LIMB[8] = {
    0x18a9143cu, 0x79e730d4u, 0x5fedb601u, 0x75ba95fcu,
    0x77622510u, 0x79fb732bu, 0xa53755c6u, 0x18905f76u,
};
static const uint32_t GY_MONT_LIMB[8] = {
    0xce95560au, 0xddf25357u, 0xba19e45cu, 0x8b4ab8e4u,
    0xdd21f325u, 0xd2e88688u, 0x25885d85u, 0x8571ff18u,
};

typedef struct { uint32_t v[8]; } fe;

static const fe P       = { { P_LIMB[0], P_LIMB[1], P_LIMB[2], P_LIMB[3],
                              P_LIMB[4], P_LIMB[5], P_LIMB[6], P_LIMB[7] } };
static const fe N       = { { N_LIMB[0], N_LIMB[1], N_LIMB[2], N_LIMB[3],
                              N_LIMB[4], N_LIMB[5], N_LIMB[6], N_LIMB[7] } };
static const fe P_MINUS_2 = { { P_MINUS_2_LIMB[0], P_MINUS_2_LIMB[1],
                                P_MINUS_2_LIMB[2], P_MINUS_2_LIMB[3],
                                P_MINUS_2_LIMB[4], P_MINUS_2_LIMB[5],
                                P_MINUS_2_LIMB[6], P_MINUS_2_LIMB[7] } };
static const fe B_MONT    = { { B_MONT_LIMB[0], B_MONT_LIMB[1], B_MONT_LIMB[2],
                                B_MONT_LIMB[3], B_MONT_LIMB[4], B_MONT_LIMB[5],
                                B_MONT_LIMB[6], B_MONT_LIMB[7] } };
static const fe A_MONT    = { { A_MONT_LIMB[0], A_MONT_LIMB[1], A_MONT_LIMB[2],
                                A_MONT_LIMB[3], A_MONT_LIMB[4], A_MONT_LIMB[5],
                                A_MONT_LIMB[6], A_MONT_LIMB[7] } };
static const fe ONE_MONT  = { { ONE_MONT_LIMB[0], ONE_MONT_LIMB[1],
                                ONE_MONT_LIMB[2], ONE_MONT_LIMB[3],
                                ONE_MONT_LIMB[4], ONE_MONT_LIMB[5],
                                ONE_MONT_LIMB[6], ONE_MONT_LIMB[7] } };
static const fe R2        = { { R2_LIMB[0], R2_LIMB[1], R2_LIMB[2], R2_LIMB[3],
                                R2_LIMB[4], R2_LIMB[5], R2_LIMB[6],
                                R2_LIMB[7] } };
static const fe GX_MONT   = { { GX_MONT_LIMB[0], GX_MONT_LIMB[1],
                                GX_MONT_LIMB[2], GX_MONT_LIMB[3],
                                GX_MONT_LIMB[4], GX_MONT_LIMB[5],
                                GX_MONT_LIMB[6], GX_MONT_LIMB[7] } };
static const fe GY_MONT   = { { GY_MONT_LIMB[0], GY_MONT_LIMB[1],
                                GY_MONT_LIMB[2], GY_MONT_LIMB[3],
                                GY_MONT_LIMB[4], GY_MONT_LIMB[5],
                                GY_MONT_LIMB[6], GY_MONT_LIMB[7] } };

/* -p^-1 mod 2^32. p ends in ...ffffffff, so p^-1 ends in ...ffffffff too and
 * the negated value is 1. Written as a name anyway: the Montgomery loop below
 * is not the place to hide that fact in a literal. */
#define N0INV 1u

/* --- 2. field arithmetic mod p ------------------------------------------ */

static int fe_cmp(const fe *a, const fe *b)
{
    for (int i = 7; i >= 0; i--) {
        if (a->v[i] > b->v[i])
            return 1;
        if (a->v[i] < b->v[i])
            return -1;
    }
    return 0;
}

static int fe_is_zero(const fe *a)
{
    uint32_t acc = 0;

    for (int i = 0; i < 8; i++)
        acc |= a->v[i];
    return acc == 0;
}

/* a -= p. The caller has already established that a >= p, so the borrow out of
 * the top word is set and discarded: the low 256 bits are the answer. */
static void fe_sub_p(fe *a)
{
    uint64_t borrow = 0;

    for (int i = 0; i < 8; i++) {
        uint64_t d = (uint64_t)a->v[i] - P.v[i] - borrow;
        a->v[i] = (uint32_t)d;
        borrow = (d >> 32) & 1u;
    }
}

/* a += p, discarding the carry out. Used to undo a borrow in subtraction,
 * where the true value is a + 2^256 and the carry is exactly what makes the
 * low 256 bits the residue. */
static void fe_add_p(fe *a)
{
    uint64_t carry = 0;

    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->v[i] + P.v[i] + carry;
        a->v[i] = (uint32_t)s;
        carry = s >> 32;
    }
}

static void fe_add(fe *r, const fe *a, const fe *b)
{
    fe o;
    uint64_t carry = 0;

    for (int i = 0; i < 8; i++) {
        uint64_t s = (uint64_t)a->v[i] + b->v[i] + carry;
        o.v[i] = (uint32_t)s;
        carry = s >> 32;
    }
    if (carry || fe_cmp(&o, &P) >= 0)
        fe_sub_p(&o);
    *r = o;
}

static void fe_sub(fe *r, const fe *a, const fe *b)
{
    fe o;
    uint64_t borrow = 0;

    for (int i = 0; i < 8; i++) {
        uint64_t d = (uint64_t)a->v[i] - b->v[i] - borrow;
        o.v[i] = (uint32_t)d;
        borrow = (d >> 32) & 1u;
    }
    if (borrow)
        fe_add_p(&o);
    *r = o;
}

/* --- 3. Montgomery multiplication and inversion ------------------------- */

/* r = a * b / R mod p, with R = 2^256. The product is built into seventeen
 * words - sixteen for a*b, one for the carry the reduction can leave - then
 * eight passes of "add m*p shifted by one word" clear the low half. The high
 * half is the result, still possibly >= p by at most one p, so one comparison
 * and one subtraction finish it. */
static void fe_mul(fe *r, const fe *a, const fe *b)
{
    uint32_t t[17];
    fe o;

    memset(t, 0, sizeof t);

    for (int i = 0; i < 8; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < 8; j++) {
            uint64_t s = (uint64_t)a->v[i] * b->v[j] + t[i + j] + carry;
            t[i + j] = (uint32_t)s;
            carry = s >> 32;
        }
        int k = i + 8;
        while (carry && k < 17) {
            uint64_t s = (uint64_t)t[k] + carry;
            t[k++] = (uint32_t)s;
            carry = s >> 32;
        }
    }

    for (int i = 0; i < 8; i++) {
        uint32_t m = t[i] * N0INV;          /* clears t[i] after the add */
        uint64_t carry = 0;
        for (int j = 0; j < 8; j++) {
            uint64_t s = (uint64_t)m * P.v[j] + t[i + j] + carry;
            t[i + j] = (uint32_t)s;
            carry = s >> 32;
        }
        int k = i + 8;
        while (carry && k < 17) {
            uint64_t s = (uint64_t)t[k] + carry;
            t[k++] = (uint32_t)s;
            carry = s >> 32;
        }
    }

    /* The value is now t[8..16] with at most one p too many. Subtract p when
     * the ninth word is set or the low eight compare at least as large. */
    int ge;
    if (t[16] != 0) {
        ge = 1;
    } else {
        ge = 1;
        for (int i = 7; i >= 0; i--) {
            if (t[8 + i] > P.v[i]) { ge = 1; break; }
            if (t[8 + i] < P.v[i]) { ge = 0; break; }
        }
    }

    if (ge) {
        uint64_t borrow = 0;
        for (int i = 0; i < 8; i++) {
            uint64_t d = (uint64_t)t[8 + i] - P.v[i] - borrow;
            o.v[i] = (uint32_t)d;
            borrow = (d >> 32) & 1u;
        }
    } else {
        for (int i = 0; i < 8; i++)
            o.v[i] = t[8 + i];
    }
    *r = o;
}

/* a^e mod p, in Montgomery form, by square-and-multiply from the top bit. The
 * exponent here is always p-2, so the bit test walks a constant, not a secret:
 * the secret is the base and every multiply reads it the same way. */
static void fe_pow(fe *r, const fe *a, const fe *e)
{
    fe acc = ONE_MONT;
    fe base = *a;

    for (int i = 255; i >= 0; i--) {
        fe_mul(&acc, &acc, &acc);
        if ((e->v[i >> 5] >> (i & 31)) & 1u)
            fe_mul(&acc, &acc, &base);
    }
    *r = acc;
}

static void fe_inv(fe *r, const fe *a)
{
    fe_pow(r, a, &P_MINUS_2);
}

/* Plain value -> Montgomery form, and back. Both are one Montgomery multiply:
 * x*R = x*R^2/R, and x/R = x*1/R. */
static void fe_to_mont(fe *r, const fe *a)
{
    fe_mul(r, a, &R2);
}

static void fe_from_mont(fe *r, const fe *a)
{
    /* Multiply by plain 1 (a residue of 1 would be R): the reduction then
     * divides by R and leaves the ordinary value. */
    fe one;

    memset(&one, 0, sizeof one);
    one.v[0] = 1;
    fe_mul(r, a, &one);
}

static void fe_from_be(fe *r, const uint8_t in[32])
{
    for (int i = 0; i < 8; i++) {
        int k = 28 - i * 4;
        r->v[i] = ((uint32_t)in[k] << 24) | ((uint32_t)in[k + 1] << 16) |
                  ((uint32_t)in[k + 2] << 8) | in[k + 3];
    }
}

static void fe_to_be(uint8_t out[32], const fe *a)
{
    for (int i = 0; i < 8; i++) {
        int k = 28 - i * 4;
        out[k]     = (uint8_t)(a->v[i] >> 24);
        out[k + 1] = (uint8_t)(a->v[i] >> 16);
        out[k + 2] = (uint8_t)(a->v[i] >> 8);
        out[k + 3] = (uint8_t)a->v[i];
    }
}

/* A private scalar is valid when it is not zero and below n. Both checks read
 * the scalar's limbs directly, in the clear; a scalar is a key, not a message,
 * and the branches here reveal only whether the random source produced
 * something usable. */
static int scalar_ok(const uint8_t s[32])
{
    fe v;
    uint32_t acc = 0;

    for (int i = 0; i < 32; i++)
        acc |= s[i];
    if (acc == 0)
        return 0;
    fe_from_be(&v, s);
    return fe_cmp(&v, &N) < 0;
}

/* --- 4. Jacobian points ------------------------------------------------- */

typedef struct { fe x, y, z; } pt;

static void pt_inf(pt *p)
{
    memset(p, 0, sizeof *p);       /* Z = 0 is the point at infinity */
}

static int pt_is_inf(const pt *p)
{
    return fe_is_zero(&p->z);
}

/* R = 2P. The formula is the general Jacobian one with a = -3 substituted:
 * M = 3X^2 + aZ^4, S = 4XY^2, X3 = M^2 - 2S, Y3 = M(S-X3) - 8Y^4,
 * Z3 = 2YZ. Y = 0 means P has order two; on P-256 no such point is in the
 * subgroup we use, but the check keeps the formula from returning garbage. */
static void pt_double(pt *r, const pt *p)
{
    pt o;
    fe y2, s, m, x3, y3, z3, z2, z4, t;

    if (pt_is_inf(p) || fe_is_zero(&p->y)) {
        pt_inf(&o);
        *r = o;
        return;
    }

    fe_mul(&y2, &p->y, &p->y);                 /* Y^2              */
    fe_mul(&s, &p->x, &y2);                    /* X*Y^2            */
    fe_add(&s, &s, &s);
    fe_add(&s, &s, &s);                        /* S = 4*X*Y^2      */

    fe_mul(&z2, &p->z, &p->z);
    fe_mul(&z4, &z2, &z2);
    fe_mul(&t, &p->x, &p->x);
    fe_add(&m, &t, &t);
    fe_add(&m, &m, &t);                        /* 3*X^2            */
    fe_mul(&t, &A_MONT, &z4);                  /* a*Z^4            */
    fe_add(&m, &m, &t);                        /* M = 3X^2 + aZ^4  */

    fe_mul(&x3, &m, &m);
    fe_add(&t, &s, &s);
    fe_sub(&x3, &x3, &t);                      /* X3 = M^2 - 2S    */

    fe_sub(&t, &s, &x3);
    fe_mul(&y3, &m, &t);                       /* M*(S - X3)       */
    fe_mul(&t, &y2, &y2);                      /* Y^4              */
    fe_add(&t, &t, &t);
    fe_add(&t, &t, &t);
    fe_add(&t, &t, &t);                        /* 8*Y^4            */
    fe_sub(&y3, &y3, &t);

    fe_mul(&z3, &p->y, &p->z);
    fe_add(&z3, &z3, &z3);                     /* Z3 = 2*Y*Z       */

    o.x = x3;
    o.y = y3;
    o.z = z3;
    *r = o;
}

/* R = P + Q in Jacobian coordinates (add-2007-bl). The equal-x branch is not
 * an optimisation: two points with the same x and opposite y sum to infinity,
 * and doubling is what the same-x-and-same-y case means. Without that split
 * the formula below divides by zero, which in a curve implementation is how a
 * peer chooses your shared secret for you. */
static void pt_add(pt *r, const pt *p, const pt *q)
{
    pt o;
    fe z1z1, z2z2, u1, u2, s1, s2, h, ii, j, rr, v, x3, y3, z3, t;

    if (pt_is_inf(p)) { *r = *q; return; }
    if (pt_is_inf(q)) { *r = *p; return; }

    fe_mul(&z1z1, &p->z, &p->z);
    fe_mul(&z2z2, &q->z, &q->z);
    fe_mul(&u1, &p->x, &z2z2);
    fe_mul(&u2, &q->x, &z1z1);
    fe_mul(&s1, &p->y, &q->z);
    fe_mul(&s1, &s1, &z2z2);
    fe_mul(&s2, &q->y, &p->z);
    fe_mul(&s2, &s2, &z1z1);

    if (fe_cmp(&u1, &u2) == 0) {
        if (fe_cmp(&s1, &s2) == 0)
            pt_double(r, p);
        else {
            pt_inf(&o);
            *r = o;
        }
        return;
    }

    fe_sub(&h, &u2, &u1);
    fe_add(&t, &h, &h);
    fe_mul(&ii, &t, &t);                       /* I = (2H)^2       */
    fe_mul(&j, &h, &ii);                       /* J = H*I          */
    fe_sub(&rr, &s2, &s1);
    fe_add(&rr, &rr, &rr);                     /* r = 2*(S2-S1)    */
    fe_mul(&v, &u1, &ii);                      /* V = U1*I         */

    fe_mul(&x3, &rr, &rr);
    fe_sub(&x3, &x3, &j);
    fe_add(&t, &v, &v);                        /* 2V, not V-V     */
    fe_sub(&x3, &x3, &t);                      /* X3 = r^2-J-2V    */

    fe_sub(&t, &v, &x3);
    fe_mul(&y3, &rr, &t);
    fe_mul(&t, &s1, &j);
    fe_add(&t, &t, &t);
    fe_sub(&y3, &y3, &t);                      /* Y3 = r(V-X3)-2S1J */

    fe_add(&t, &p->z, &q->z);
    fe_mul(&t, &t, &t);
    fe_sub(&t, &t, &z1z1);
    fe_sub(&t, &t, &z2z2);
    fe_mul(&z3, &t, &h);                       /* Z3 = ((Z1+Z2)^2-Z1Z1-Z2Z2)H */

    o.x = x3;
    o.y = y3;
    o.z = z3;
    *r = o;
}

/* R = k*P, double-and-add from the most significant bit. Starting from the
 * point at infinity means the top zero bits of a small scalar cost a doubling
 * of infinity and nothing else. No window, no ladder: at 256 bits a plain
 * double-and-add is a few milliseconds with the Montgomery multiplier, and a
 * shorter loop is a shorter thing to be wrong in. */
static void pt_mul(pt *r, const pt *base, const uint8_t scalar[32])
{
    pt acc;

    pt_inf(&acc);
    for (int i = 0; i < 256; i++) {
        pt_double(&acc, &acc);
        if (scalar[i >> 3] & (uint8_t)(0x80u >> (i & 7)))
            pt_add(&acc, &acc, base);
    }
    *r = acc;
}

/* Jacobian -> affine: x = X/Z^2, y = Y/Z^3. Returns -1 for infinity, which is
 * not a point a shared secret may be. */
static int pt_affine(const pt *p, fe *x, fe *y)
{
    fe zi, zi2, zi3;

    if (pt_is_inf(p))
        return -1;
    fe_inv(&zi, &p->z);
    fe_mul(&zi2, &zi, &zi);
    fe_mul(&zi3, &zi2, &zi);
    fe_mul(x, &p->x, &zi2);
    fe_mul(y, &p->y, &zi3);
    return 0;
}

/* y^2 == x^3 - 3x + b, in Montgomery form. A point that fails this is not on
 * the curve, and multiplying by it would compute in a group the peer picked. */
static int point_on_curve(const fe *x, const fe *y)
{
    fe lhs, rhs, t;

    fe_mul(&lhs, y, y);
    fe_mul(&rhs, x, x);
    fe_mul(&rhs, &rhs, x);
    fe_add(&t, x, x);
    fe_add(&t, &t, x);                         /* 3x               */
    fe_sub(&rhs, &rhs, &t);
    fe_add(&rhs, &rhs, &B_MONT);
    return fe_cmp(&lhs, &rhs) == 0;
}

/* --- 5. entry points ---------------------------------------------------- */

int ecp256_keygen(uint8_t priv[32], uint8_t pub[65])
{
    pt g;

    g.x = GX_MONT;
    g.y = GY_MONT;
    g.z = ONE_MONT;

    /* A random scalar above n is not a key, so draw again. n is within
     * 2^-32 of 2^256, so the loop runs once in practice; the bound only
     * stops a broken random source from spinning here forever. */
    for (int attempt = 0; attempt < 64; attempt++) {
        pt acc;
        fe x, y;

        wc_rand_bytes(priv, 32);
        priv[0] &= 0x7f;               /* keep the scalar below 2^255 */
        if (!scalar_ok(priv))
            continue;

        pt_mul(&acc, &g, priv);
        if (pt_affine(&acc, &x, &y) != 0)
            continue;

        pub[0] = 0x04;
        fe_from_mont(&x, &x);
        fe_from_mont(&y, &y);
        fe_to_be(pub + 1, &x);
        fe_to_be(pub + 33, &y);
        return 0;
    }
    return -1;
}

int ecp256_shared(const uint8_t priv[32], const uint8_t peer[65],
                  uint8_t x_out[32])
{
    fe x, y, xm, ym, sx, sy;
    pt base, acc;

    if (!scalar_ok(priv))
        return -1;

    /* The wire encoding is fixed: a single 0x04 byte, then X and Y. Anything
     * else - a compressed point, an infinity byte, a truncated point - is
     * refused rather than guessed at. */
    if (peer[0] != 0x04)
        return -1;

    fe_from_be(&x, peer + 1);
    fe_from_be(&y, peer + 33);
    if (fe_cmp(&x, &P) >= 0 || fe_cmp(&y, &P) >= 0)
        return -1;

    fe_to_mont(&xm, &x);
    fe_to_mont(&ym, &y);
    if (!point_on_curve(&xm, &ym))
        return -1;

    base.x = xm;
    base.y = ym;
    base.z = ONE_MONT;

    pt_mul(&acc, &base, priv);
    if (pt_affine(&acc, &sx, &sy) != 0)
        return -1;

    fe_from_mont(&sx, &sx);
    fe_to_be(x_out, &sx);
    return 0;
}

/* ECDSA verification over P-256. The scalar arithmetic uses the kernel's
 * bignum module modulo the group order n; the point multiplication reuses the
 * same Jacobian code as ECDH. The digest is exactly 256 bits, so it is used
 * directly as z. Public keys and signatures are untrusted input: r and s must
 * be in [1, n-1], the point must be on the curve, and R must not be infinity. */
static const uint8_t N256_BE[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84,
    0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51
};
static const uint8_t NM2_256_BE[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84,
    0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x4f
};

int ecp256_verify(const uint8_t pub[65], const uint8_t hash[32],
                  const uint8_t r[32], const uint8_t s[32])
{
    static bn bnN, bnNm2, bnr, bns, bnm2e, bnw, bnu1, bnu2, bnx;
    uint8_t u1b[32], u2b[32], xb[32];
    fe x, y, xm, ym, sx, sy;
    pt g, q, r1, r2, sum;

    if (pub[0] != 0x04)
        return 0;
    fe_from_be(&x, pub + 1);
    fe_from_be(&y, pub + 33);
    if (fe_cmp(&x, &P) >= 0 || fe_cmp(&y, &P) >= 0)
        return 0;
    fe_to_mont(&xm, &x);
    fe_to_mont(&ym, &y);
    if (!point_on_curve(&xm, &ym))
        return 0;

    if (bn_from_be(&bnN, N256_BE, 32) < 0) return 0;
    if (bn_from_be(&bnNm2, NM2_256_BE, 32) < 0) return 0;
    if (bn_from_be(&bnr, r, 32) < 0) return 0;
    if (bn_from_be(&bns, s, 32) < 0) return 0;
    if (bn_is_zero(&bnr) || bn_is_zero(&bns)) return 0;
    if (bn_cmp(&bnr, &bnN) >= 0 || bn_cmp(&bns, &bnN) >= 0) return 0;

    bn_modpow(&bnw, &bns, &bnNm2, &bnN);       /* s^-1 mod n */
    if (bn_from_be(&bnm2e, hash, 32) < 0) return 0;
    bn_modmul(&bnu1, &bnm2e, &bnw, &bnN);
    bn_modmul(&bnu2, &bnr, &bnw, &bnN);
    bn_to_be(&bnu1, u1b, 32);
    bn_to_be(&bnu2, u2b, 32);

    g.x = GX_MONT; g.y = GY_MONT; g.z = ONE_MONT;
    q.x = xm; q.y = ym; q.z = ONE_MONT;
    pt_mul(&r1, &g, u1b);
    pt_mul(&r2, &q, u2b);
    pt_add(&sum, &r1, &r2);
    if (pt_affine(&sum, &sx, &sy) != 0)
        return 0;
    fe_from_mont(&sx, &sx);
    fe_to_be(xb, &sx);
    if (bn_from_be(&bnx, xb, 32) < 0) return 0;
    if (bn_cmp(&bnx, &bnN) >= 0)
        bn_sub(&bnx, &bnx, &bnN);
    return bn_cmp(&bnx, &bnr) == 0;
}
