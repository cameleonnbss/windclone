/* WindClone — NIST P-384 (secp384r1) ECDSA verification. See ecp384.h.
 * Field arithmetic uses 12 x 32-bit limbs in Montgomery form (R = 2^384);
 * points are Jacobian and the curve uses a = -3, so the same textbook
 * formulas as ecp256.c apply with the wider constants below. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>

#include "ecp384.h"
#include "bignum.h"
#include "string.h"

static const uint32_t B_MONT_LIMB[12] = {
    0x9d412dccu, 0x08118871u, 0x7a4c32ecu, 0xf729add8u,
    0x1920022eu, 0x77f2209bu, 0x94938ae2u, 0xe3374beeu,
    0x1f022094u, 0xb62b21f4u, 0x604fbff9u, 0xcd08114bu,
};
static const uint32_t A_MONT_LIMB[12] = {
    0xfffffffcu, 0x00000003u, 0x00000000u, 0xfffffffcu,
    0xfffffffbu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
    0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
};
static const uint32_t ONE_MONT_LIMB[12] = {
    0x00000001u, 0xffffffffu, 0xffffffffu, 0x00000000u,
    0x00000001u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};
static const uint32_t R2_LIMB[12] = {
    0x00000001u, 0xfffffffeu, 0x00000000u, 0x00000002u,
    0x00000000u, 0xfffffffeu, 0x00000000u, 0x00000002u,
    0x00000001u, 0x00000000u, 0x00000000u, 0x00000000u,
};
static const uint32_t GX_MONT_LIMB[12] = {
    0x49c0b528u, 0x3dd07566u, 0xa0d6ce38u, 0x20e378e2u,
    0x541b4d6eu, 0x879c3afcu, 0x59a30effu, 0x64548684u,
    0x614ede2bu, 0x812ff723u, 0x299e1513u, 0x4d3aadc2u,
};
static const uint32_t GY_MONT_LIMB[12] = {
    0x4b03a4feu, 0x23043dadu, 0x7bb4a9acu, 0xa1bfa8bfu,
    0x2e83b050u, 0x8bade756u, 0x68f4ffd9u, 0xc6c35219u,
    0x3969a840u, 0xdd800226u, 0x5a15c5e9u, 0x2b78abc2u,
};

static const uint8_t N_BE[48] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xc7, 0x63, 0x4d, 0x81, 0xf4, 0x37, 0x2d, 0xdf, 0x58, 0x1a, 0x0d, 0xb2,
    0x48, 0xb0, 0xa7, 0x7a, 0xec, 0xec, 0x19, 0x6a, 0xcc, 0xc5, 0x29, 0x73
};
static const uint8_t NM2_BE[48] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xc7, 0x63, 0x4d, 0x81, 0xf4, 0x37, 0x2d, 0xdf, 0x58, 0x1a, 0x0d, 0xb2,
    0x48, 0xb0, 0xa7, 0x7a, 0xec, 0xec, 0x19, 0x6a, 0xcc, 0xc5, 0x29, 0x71
};

typedef struct { uint32_t v[12]; } fe;
static const fe P = { { 0xffffffffu, 0x00000000u, 0x00000000u, 0xffffffffu,
                        0xfffffffeu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
                        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu } };
static const fe PM2 = { { 0xfffffffdu, 0x00000000u, 0x00000000u, 0xffffffffu,
                          0xfffffffeu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
                          0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu } };
static const fe B_MONT = { { B_MONT_LIMB[0], B_MONT_LIMB[1], B_MONT_LIMB[2], B_MONT_LIMB[3],
                             B_MONT_LIMB[4], B_MONT_LIMB[5], B_MONT_LIMB[6], B_MONT_LIMB[7],
                             B_MONT_LIMB[8], B_MONT_LIMB[9], B_MONT_LIMB[10], B_MONT_LIMB[11] } };
static const fe A_MONT = { { A_MONT_LIMB[0], A_MONT_LIMB[1], A_MONT_LIMB[2], A_MONT_LIMB[3],
                             A_MONT_LIMB[4], A_MONT_LIMB[5], A_MONT_LIMB[6], A_MONT_LIMB[7],
                             A_MONT_LIMB[8], A_MONT_LIMB[9], A_MONT_LIMB[10], A_MONT_LIMB[11] } };
static const fe ONE_MONT = { { ONE_MONT_LIMB[0], ONE_MONT_LIMB[1], ONE_MONT_LIMB[2], ONE_MONT_LIMB[3],
                               ONE_MONT_LIMB[4], ONE_MONT_LIMB[5], ONE_MONT_LIMB[6], ONE_MONT_LIMB[7],
                               ONE_MONT_LIMB[8], ONE_MONT_LIMB[9], ONE_MONT_LIMB[10], ONE_MONT_LIMB[11] } };
static const fe R2 = { { R2_LIMB[0], R2_LIMB[1], R2_LIMB[2], R2_LIMB[3],
                         R2_LIMB[4], R2_LIMB[5], R2_LIMB[6], R2_LIMB[7],
                         R2_LIMB[8], R2_LIMB[9], R2_LIMB[10], R2_LIMB[11] } };
static const fe GX_MONT = { { GX_MONT_LIMB[0], GX_MONT_LIMB[1], GX_MONT_LIMB[2], GX_MONT_LIMB[3],
                              GX_MONT_LIMB[4], GX_MONT_LIMB[5], GX_MONT_LIMB[6], GX_MONT_LIMB[7],
                              GX_MONT_LIMB[8], GX_MONT_LIMB[9], GX_MONT_LIMB[10], GX_MONT_LIMB[11] } };
static const fe GY_MONT = { { GY_MONT_LIMB[0], GY_MONT_LIMB[1], GY_MONT_LIMB[2], GY_MONT_LIMB[3],
                              GY_MONT_LIMB[4], GY_MONT_LIMB[5], GY_MONT_LIMB[6], GY_MONT_LIMB[7],
                              GY_MONT_LIMB[8], GY_MONT_LIMB[9], GY_MONT_LIMB[10], GY_MONT_LIMB[11] } };

#define N0INV 1u

static int fe_cmp(const fe *a, const fe *b)
{
    for (int i = 11; i >= 0; i--) {
        if (a->v[i] > b->v[i]) return 1;
        if (a->v[i] < b->v[i]) return -1;
    }
    return 0;
}
static int fe_is_zero(const fe *a)
{
    uint32_t acc = 0;
    for (int i = 0; i < 12; i++) acc |= a->v[i];
    return acc == 0;
}
static void fe_sub_p(fe *a)
{
    uint64_t borrow = 0;
    for (int i = 0; i < 12; i++) {
        uint64_t d = (uint64_t)a->v[i] - P.v[i] - borrow;
        a->v[i] = (uint32_t)d;
        borrow = (d >> 32) & 1u;
    }
}
static void fe_add_p(fe *a)
{
    uint64_t carry = 0;
    for (int i = 0; i < 12; i++) {
        uint64_t s = (uint64_t)a->v[i] + P.v[i] + carry;
        a->v[i] = (uint32_t)s;
        carry = s >> 32;
    }
}
static void fe_add(fe *r, const fe *a, const fe *b)
{
    fe o;
    uint64_t carry = 0;
    for (int i = 0; i < 12; i++) {
        uint64_t s = (uint64_t)a->v[i] + b->v[i] + carry;
        o.v[i] = (uint32_t)s;
        carry = s >> 32;
    }
    if (carry || fe_cmp(&o, &P) >= 0) fe_sub_p(&o);
    *r = o;
}
static void fe_sub(fe *r, const fe *a, const fe *b)
{
    fe o;
    uint64_t borrow = 0;
    for (int i = 0; i < 12; i++) {
        uint64_t d = (uint64_t)a->v[i] - b->v[i] - borrow;
        o.v[i] = (uint32_t)d;
        borrow = (d >> 32) & 1u;
    }
    if (borrow) fe_add_p(&o);
    *r = o;
}
static void fe_mul(fe *r, const fe *a, const fe *b)
{
    uint32_t t[25];
    fe o;
    memset(t, 0, sizeof t);
    for (int i = 0; i < 12; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < 12; j++) {
            uint64_t s = (uint64_t)a->v[i] * b->v[j] + t[i + j] + carry;
            t[i + j] = (uint32_t)s;
            carry = s >> 32;
        }
        int k = i + 12;
        while (carry && k < 25) {
            uint64_t s = (uint64_t)t[k] + carry;
            t[k++] = (uint32_t)s;
            carry = s >> 32;
        }
    }
    for (int i = 0; i < 12; i++) {
        uint32_t m = t[i] * N0INV;
        uint64_t carry = 0;
        for (int j = 0; j < 12; j++) {
            uint64_t s = (uint64_t)m * P.v[j] + t[i + j] + carry;
            t[i + j] = (uint32_t)s;
            carry = s >> 32;
        }
        int k = i + 12;
        while (carry && k < 25) {
            uint64_t s = (uint64_t)t[k] + carry;
            t[k++] = (uint32_t)s;
            carry = s >> 32;
        }
    }
    int ge = 1;
    if (t[24] == 0) {
        ge = 1;
        for (int i = 11; i >= 0; i--) {
            if (t[12 + i] > P.v[i]) { ge = 1; break; }
            if (t[12 + i] < P.v[i]) { ge = 0; break; }
        }
    }
    if (ge) {
        uint64_t borrow = 0;
        for (int i = 0; i < 12; i++) {
            uint64_t d = (uint64_t)t[12 + i] - P.v[i] - borrow;
            o.v[i] = (uint32_t)d;
            borrow = (d >> 32) & 1u;
        }
    } else {
        for (int i = 0; i < 12; i++) o.v[i] = t[12 + i];
    }
    *r = o;
}
static void fe_pow(fe *r, const fe *a, const fe *e)
{
    fe acc = ONE_MONT, base = *a;
    for (int i = 383; i >= 0; i--) {
        fe_mul(&acc, &acc, &acc);
        if ((e->v[i >> 5] >> (i & 31)) & 1u) fe_mul(&acc, &acc, &base);
    }
    *r = acc;
}
static void fe_inv(fe *r, const fe *a) { fe_pow(r, a, &PM2); }
static void fe_to_mont(fe *r, const fe *a) { fe_mul(r, a, &R2); }
static void fe_from_mont(fe *r, const fe *a)
{
    fe one;
    memset(&one, 0, sizeof one);
    one.v[0] = 1;
    fe_mul(r, a, &one);
}
static void fe_from_be(fe *r, const uint8_t in[48])
{
    for (int i = 0; i < 12; i++) {
        int k = 44 - i * 4;
        r->v[i] = ((uint32_t)in[k] << 24) | ((uint32_t)in[k + 1] << 16) |
                  ((uint32_t)in[k + 2] << 8) | in[k + 3];
    }
}
static void fe_to_be(uint8_t out[48], const fe *a)
{
    for (int i = 0; i < 12; i++) {
        int k = 44 - i * 4;
        out[k] = (uint8_t)(a->v[i] >> 24);
        out[k + 1] = (uint8_t)(a->v[i] >> 16);
        out[k + 2] = (uint8_t)(a->v[i] >> 8);
        out[k + 3] = (uint8_t)a->v[i];
    }
}

typedef struct { fe x, y, z; } pt;
static void pt_inf(pt *p) { memset(p, 0, sizeof *p); }
static int pt_is_inf(const pt *p) { return fe_is_zero(&p->z); }
static void pt_double(pt *r, const pt *p)
{
    pt o;
    fe y2, s, m, x3, y3, z3, z2, z4, t;
    if (pt_is_inf(p) || fe_is_zero(&p->y)) { pt_inf(&o); *r = o; return; }
    fe_mul(&y2, &p->y, &p->y);
    fe_mul(&s, &p->x, &y2);
    fe_add(&s, &s, &s);
    fe_add(&s, &s, &s);
    fe_mul(&z2, &p->z, &p->z);
    fe_mul(&z4, &z2, &z2);
    fe_mul(&t, &p->x, &p->x);
    fe_add(&m, &t, &t);
    fe_add(&m, &m, &t);
    fe_mul(&t, &A_MONT, &z4);
    fe_add(&m, &m, &t);
    fe_mul(&x3, &m, &m);
    fe_add(&t, &s, &s);
    fe_sub(&x3, &x3, &t);
    fe_sub(&t, &s, &x3);
    fe_mul(&y3, &m, &t);
    fe_mul(&t, &y2, &y2);
    fe_add(&t, &t, &t);
    fe_add(&t, &t, &t);
    fe_add(&t, &t, &t);
    fe_sub(&y3, &y3, &t);
    fe_mul(&z3, &p->y, &p->z);
    fe_add(&z3, &z3, &z3);
    o.x = x3; o.y = y3; o.z = z3;
    *r = o;
}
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
        if (fe_cmp(&s1, &s2) == 0) pt_double(r, p);
        else { pt_inf(&o); *r = o; }
        return;
    }
    fe_sub(&h, &u2, &u1);
    fe_add(&t, &h, &h);
    fe_mul(&ii, &t, &t);
    fe_mul(&j, &h, &ii);
    fe_sub(&rr, &s2, &s1);
    fe_add(&rr, &rr, &rr);
    fe_mul(&v, &u1, &ii);
    fe_mul(&x3, &rr, &rr);
    fe_sub(&x3, &x3, &j);
    fe_add(&t, &v, &v);
    fe_sub(&x3, &x3, &t);
    fe_sub(&t, &v, &x3);
    fe_mul(&y3, &rr, &t);
    fe_mul(&t, &s1, &j);
    fe_add(&t, &t, &t);
    fe_sub(&y3, &y3, &t);
    fe_add(&t, &p->z, &q->z);
    fe_mul(&t, &t, &t);
    fe_sub(&t, &t, &z1z1);
    fe_sub(&t, &t, &z2z2);
    fe_mul(&z3, &t, &h);
    o.x = x3; o.y = y3; o.z = z3;
    *r = o;
}
static void pt_mul(pt *r, const pt *base, const uint8_t scalar[48])
{
    pt acc;
    pt_inf(&acc);
    for (int i = 0; i < 384; i++) {
        pt_double(&acc, &acc);
        if (scalar[i >> 3] & (uint8_t)(0x80u >> (i & 7)))
            pt_add(&acc, &acc, base);
    }
    *r = acc;
}
static int pt_affine(const pt *p, fe *x, fe *y)
{
    fe zi, zi2, zi3;
    if (pt_is_inf(p)) return -1;
    fe_inv(&zi, &p->z);
    fe_mul(&zi2, &zi, &zi);
    fe_mul(&zi3, &zi2, &zi);
    fe_mul(x, &p->x, &zi2);
    fe_mul(y, &p->y, &zi3);
    return 0;
}
static int point_on_curve(const fe *x, const fe *y)
{
    fe lhs, rhs, t;
    fe_mul(&lhs, y, y);
    fe_mul(&rhs, x, x);
    fe_mul(&rhs, &rhs, x);
    fe_add(&t, x, x);
    fe_add(&t, &t, x);
    fe_sub(&rhs, &rhs, &t);
    fe_add(&rhs, &rhs, &B_MONT);
    return fe_cmp(&lhs, &rhs) == 0;
}

int ecp384_verify(const uint8_t pub[97], const uint8_t hash[48],
                  const uint8_t r[48], const uint8_t s[48])
{
    static bn bnN, bnNm2, bnr, bns, bnm2e, bnw, bnu1, bnu2, bnx;
    uint8_t u1b[48], u2b[48], xb[48];
    fe x, y, xm, ym, sx, sy;
    pt g, q, r1, r2, sum;

    if (pub[0] != 0x04) return 0;
    fe_from_be(&x, pub + 1);
    fe_from_be(&y, pub + 49);
    if (fe_cmp(&x, &P) >= 0 || fe_cmp(&y, &P) >= 0) return 0;
    fe_to_mont(&xm, &x);
    fe_to_mont(&ym, &y);
    if (!point_on_curve(&xm, &ym)) return 0;

    if (bn_from_be(&bnN, N_BE, 48) < 0) return 0;
    if (bn_from_be(&bnNm2, NM2_BE, 48) < 0) return 0;
    if (bn_from_be(&bnr, r, 48) < 0) return 0;
    if (bn_from_be(&bns, s, 48) < 0) return 0;
    if (bn_is_zero(&bnr) || bn_is_zero(&bns)) return 0;
    if (bn_cmp(&bnr, &bnN) >= 0 || bn_cmp(&bns, &bnN) >= 0) return 0;

    bn_modpow(&bnw, &bns, &bnNm2, &bnN);       /* s^-1 mod n */
    if (bn_from_be(&bnm2e, hash, 48) < 0) return 0;
    bn_modmul(&bnu1, &bnm2e, &bnw, &bnN);      /* z * s^-1 */
    bn_modmul(&bnu2, &bnr, &bnw, &bnN);        /* r * s^-1 */
    bn_to_be(&bnu1, u1b, 48);
    bn_to_be(&bnu2, u2b, 48);

    g.x = GX_MONT; g.y = GY_MONT; g.z = ONE_MONT;
    q.x = xm; q.y = ym; q.z = ONE_MONT;
    pt_mul(&r1, &g, u1b);
    pt_mul(&r2, &q, u2b);
    pt_add(&sum, &r1, &r2);
    if (pt_affine(&sum, &sx, &sy) != 0) return 0;
    fe_from_mont(&sx, &sx);
    fe_to_be(xb, &sx);
    if (bn_from_be(&bnx, xb, 48) < 0) return 0;
    if (bn_cmp(&bnx, &bnN) >= 0) bn_sub(&bnx, &bnx, &bnN);
    return bn_cmp(&bnx, &bnr) == 0;
}
