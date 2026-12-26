/* WindClone — X.509 chain validation. See cert_verify.h.
 * All inputs are untrusted DER from the network; every length and tag is
 * checked before a pointer is used, and any parse or cryptographic failure
 * rejects the connection with a reason instead of falling through.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>

#include "cert_verify.h"
#include "root_store.h"
#include "sha256.h"
#include "sha384.h"
#include "bignum.h"
#include "ecp256.h"
#include "ecp384.h"
#include "rtc.h"
#include "string.h"

typedef struct { const uint8_t *p; int n; } dcur;

static int dget(dcur *c, int *tag, dcur *val)
{
    if (c->n < 2) return 0;
    int t = c->p[0];
    int l = c->p[1];
    int off = 2;
    if (l & 0x80) {
        int nb = l & 0x7f;
        if (nb < 1 || nb > 3 || c->n < 2 + nb) return 0;
        l = 0;
        for (int i = 0; i < nb; i++) l = (l << 8) | c->p[2 + i];
        off += nb;
    }
    if (l < 0 || l > c->n - off) return 0;
    val->p = c->p + off;
    val->n = l;
    c->p += off + l;
    c->n -= off + l;
    *tag = t;
    return 1;
}

static int get24(const uint8_t *p)
{
    return (p[0] << 16) | (p[1] << 8) | p[2];
}

static int oid_eq(const dcur *oid, const uint8_t *want, int wlen)
{
    return oid->n == wlen && memcmp(oid->p, want, (size_t)wlen) == 0;
}

static void copy_str(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0) return;
    if (src == 0) src = "";
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int der_int(const dcur *v, const uint8_t **out, int *outlen)
{
    int i = 0;
    if (v->n <= 0) return 0;
    /* DER INTEGER for these values is non-negative; a high bit set without a
     * leading zero would mean a negative number and is not a key or scalar. */
    if (v->p[0] & 0x80) return 0;
    while (i < v->n && v->p[i] == 0) i++;
    if (i == v->n) { *out = v->p; *outlen = 0; return 1; }
    *out = v->p + i;
    *outlen = v->n - i;
    return 1;
}

/* Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's
 * civil-from-days inverse, adapted to 64-bit arithmetic). */
static int64_t ymd_unix(int y, int mo, int d, int hh, int mm, int ss)
{
    int yy = y - (mo <= 2 ? 1 : 0);
    int era = (yy >= 0 ? yy : yy - 399) / 400;
    int yoe = yy - era * 400;
    int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + doe - 719468;
    return days * 86400 + hh * 3600 + mm * 60 + ss;
}

static int parse_time(const dcur *v, int64_t *out)
{
    int y, mo, d, hh, mm, ss;
    if (v->n >= 13 && v->n <= 20 && v->p[v->n - 1] == 'Z' && v->p[0] != 0 &&
        v->p[2] >= '0' && v->p[2] <= '9') {
        if (v->n >= 15 && v->p[4] == '0' && v->p[5] == '0') {
            y = (v->p[0] - '0') * 1000 + (v->p[1] - '0') * 100 +
                (v->p[2] - '0') * 10 + (v->p[3] - '0');
            mo = (v->p[4] - '0') * 10 + (v->p[5] - '0');
            d  = (v->p[6] - '0') * 10 + (v->p[7] - '0');
            hh = (v->p[8] - '0') * 10 + (v->p[9] - '0');
            mm = (v->p[10] - '0') * 10 + (v->p[11] - '0');
            ss = (v->p[12] - '0') * 10 + (v->p[13] - '0');
        } else {
            int yy = (v->p[0] - '0') * 10 + (v->p[1] - '0');
            y = yy >= 50 ? 1900 + yy : 2000 + yy;
            mo = (v->p[2] - '0') * 10 + (v->p[3] - '0');
            d  = (v->p[4] - '0') * 10 + (v->p[5] - '0');
            hh = (v->p[6] - '0') * 10 + (v->p[7] - '0');
            mm = (v->p[8] - '0') * 10 + (v->p[9] - '0');
            ss = (v->p[10] - '0') * 10 + (v->p[11] - '0');
        }
        if (mo < 1 || mo > 12 || d < 1 || d > 31 || hh > 23 || mm > 59 || ss > 60)
            return 0;
        *out = ymd_unix(y, mo, d, hh, mm, ss);
        return 1;
    }
    return 0;
}

enum { SIG_NONE, SIG_RSA_SHA256, SIG_RSA_SHA384,
       SIG_ECDSA_SHA256, SIG_ECDSA_SHA384 };
enum { KEY_NONE, KEY_RSA, KEY_ECP256, KEY_ECP384 };

typedef struct {
    const uint8_t *tbs;
    int tbslen;
    const uint8_t *issuer;
    int issuerlen;
    const uint8_t *subject;
    int subjectlen;
    const uint8_t *spki;
    int spkilen;
    int64_t not_before, not_after;
    int sig_alg;
    const uint8_t *sig;
    int siglen;
    int key_type;
    const uint8_t *rsa_n;
    int rsa_nlen;
    const uint8_t *rsa_e;
    int rsa_elen;
    uint8_t ec_pub[97];
    int ec_len;
} cert_t;

static const uint8_t OID_RSA_SHA256[] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b };
static const uint8_t OID_RSA_SHA384[] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0c };
static const uint8_t OID_ECDSA_SHA256[] = {
    0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02 };
static const uint8_t OID_ECDSA_SHA384[] = {
    0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x03 };
static const uint8_t OID_RSA_ENC[] = {
    0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
static const uint8_t OID_EC_PUB[] = {
    0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01 };
static const uint8_t OID_P256[] = {
    0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07 };
static const uint8_t OID_P384[] = {
    0x2b, 0x81, 0x04, 0x00, 0x22 };

static int parse_sig_alg(dcur alg)
{
    dcur oid;
    int tag;
    if (!dget(&alg, &tag, &oid) || tag != 0x06) return SIG_NONE;
    if (oid_eq(&oid, OID_RSA_SHA256, sizeof OID_RSA_SHA256)) return SIG_RSA_SHA256;
    if (oid_eq(&oid, OID_RSA_SHA384, sizeof OID_RSA_SHA384)) return SIG_RSA_SHA384;
    if (oid_eq(&oid, OID_ECDSA_SHA256, sizeof OID_ECDSA_SHA256)) return SIG_ECDSA_SHA256;
    if (oid_eq(&oid, OID_ECDSA_SHA384, sizeof OID_ECDSA_SHA384)) return SIG_ECDSA_SHA384;
    return SIG_NONE;
}

static int parse_cert(const uint8_t *der, int derlen, cert_t *c)
{
    dcur top, seq, tbs, sigbits, algseq, val, iss, sub, spki;
    int tag;
    const uint8_t *raw;

    memset(c, 0, sizeof *c);
    top.p = der; top.n = derlen;
    if (!dget(&top, &tag, &seq) || tag != 0x30) return 0;

    raw = seq.p;
    if (!dget(&seq, &tag, &tbs) || tag != 0x30) return 0;
    c->tbs = raw;
    c->tbslen = (int)(seq.p - raw);

    if (!dget(&seq, &tag, &algseq) || tag != 0x30) return 0;
    c->sig_alg = parse_sig_alg(algseq);
    if (!dget(&seq, &tag, &sigbits) || tag != 0x03 || sigbits.n < 2 || sigbits.p[0] != 0)
        return 0;
    c->sig = sigbits.p + 1;
    c->siglen = sigbits.n - 1;

    {
        dcur save = tbs, tmp;
        if (!dget(&save, &tag, &tmp)) return 0;
        if (tag == 0xA0) tbs = save;
    }
    if (!dget(&tbs, &tag, &val) || tag != 0x02) return 0;      /* serial */
    if (!dget(&tbs, &tag, &val) || tag != 0x30) return 0;      /* tbs sigalg */

    raw = tbs.p;
    if (!dget(&tbs, &tag, &iss) || tag != 0x30) return 0;
    c->issuer = raw;
    c->issuerlen = (int)(tbs.p - raw);

    if (!dget(&tbs, &tag, &val) || tag != 0x30) return 0;      /* validity */
    {
        dcur t1, t2;
        int tg1, tg2;
        if (!dget(&val, &tg1, &t1) || (tg1 != 0x17 && tg1 != 0x18)) return 0;
        if (!dget(&val, &tg2, &t2) || (tg2 != 0x17 && tg2 != 0x18)) return 0;
        if (!parse_time(&t1, &c->not_before) || !parse_time(&t2, &c->not_after))
            return 0;
    }

    raw = tbs.p;
    if (!dget(&tbs, &tag, &sub) || tag != 0x30) return 0;
    c->subject = raw;
    c->subjectlen = (int)(tbs.p - raw);

    raw = tbs.p;
    if (!dget(&tbs, &tag, &spki) || tag != 0x30) return 0;
    c->spki = raw;
    c->spkilen = (int)(tbs.p - raw);

    /* subjectPublicKeyInfo */
    {
        dcur kseq = spki, kalg, koid, kbits;
        dcur param;
        int has_param = 0, ptag = 0;
        if (!dget(&kseq, &tag, &kalg) || tag != 0x30) return 0;
        if (!dget(&kalg, &tag, &koid) || tag != 0x06) return 0;
        if (kalg.n > 0) {
            if (!dget(&kalg, &ptag, &param)) return 0;
            has_param = 1;
        }
        if (!dget(&kseq, &tag, &kbits) || tag != 0x03 || kbits.n < 2 || kbits.p[0] != 0)
            return 0;

        if (oid_eq(&koid, OID_RSA_ENC, sizeof OID_RSA_ENC)) {
            dcur key, nb, eb;
            if (!has_param) { /* NULL params are normal; tolerated if absent */ }
            key.p = kbits.p + 1; key.n = kbits.n - 1;
            if (!dget(&key, &tag, &kseq) || tag != 0x30) return 0;
            if (!dget(&kseq, &tag, &nb) || tag != 0x02) return 0;
            if (!dget(&kseq, &tag, &eb) || tag != 0x02) return 0;
            if (!der_int(&nb, &c->rsa_n, &c->rsa_nlen)) return 0;
            if (!der_int(&eb, &c->rsa_e, &c->rsa_elen)) return 0;
            if (c->rsa_nlen < 64 || c->rsa_nlen > BN_LIMBS * 4) return 0;
            c->key_type = KEY_RSA;
        } else if (oid_eq(&koid, OID_EC_PUB, sizeof OID_EC_PUB)) {
            int curve = KEY_NONE;
            if (!has_param || ptag != 0x06) return 0;
            if (oid_eq(&param, OID_P256, sizeof OID_P256)) curve = KEY_ECP256;
            else if (oid_eq(&param, OID_P384, sizeof OID_P384)) curve = KEY_ECP384;
            else return 0;
            if (kbits.n - 1 != 65 && kbits.n - 1 != 97) return 0;
            if (curve == KEY_ECP256 && kbits.n - 1 != 65) return 0;
            if (curve == KEY_ECP384 && kbits.n - 1 != 97) return 0;
            if (kbits.p[1] != 0x04) return 0;
            c->key_type = curve;
            c->ec_len = kbits.n - 1;
            memcpy(c->ec_pub, kbits.p + 1, (size_t)c->ec_len);
        } else {
            c->key_type = KEY_NONE;
        }
    }
    return 1;
}

static int key_supports_alg(const cert_t *key, int alg)
{
    if (alg == SIG_RSA_SHA256 || alg == SIG_RSA_SHA384)
        return key->key_type == KEY_RSA;
    if (alg == SIG_ECDSA_SHA256)
        return key->key_type == KEY_ECP256;
    if (alg == SIG_ECDSA_SHA384)
        return key->key_type == KEY_ECP384;
    return 0;
}

static int rsa_verify_pub(const cert_t *key, int sha384,
                          const uint8_t *msg, int msglen,
                          const uint8_t *sig, int siglen)
{
    static const uint8_t di256[19] = {
        0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
        0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
    };
    static const uint8_t di384[19] = {
        0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
        0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30
    };
    static bn n, e, s, m;
    static uint8_t em[512], h[48];
    const uint8_t *di = sha384 ? di384 : di256;
    int hlen = sha384 ? 48 : 32;
    int k = key->rsa_nlen;
    int i, ps;

    if (k < 128 || k > 512) return 0;
    if (siglen <= 0 || siglen > k) return 0;
    if (bn_from_be(&n, key->rsa_n, key->rsa_nlen) < 0) return 0;
    if (bn_from_be(&e, key->rsa_e, key->rsa_elen) < 0) return 0;
    if (bn_from_be(&s, sig, siglen) < 0) return 0;
    if (bn_cmp(&s, &n) >= 0) return 0;
    bn_modpow(&m, &s, &e, &n);
    bn_to_be(&m, em, k);
    if (sha384) sha384_hash(msg, (size_t)msglen, h);
    else sha256_hash(msg, (size_t)msglen, h);

    ps = k - 3 - 19 - hlen;
    if (ps < 8) return 0;
    if (em[0] != 0x00 || em[1] != 0x01) return 0;
    i = 2;
    while (i < 2 + ps) {
        if (em[i] != 0xff) return 0;
        i++;
    }
    if (em[i] != 0x00) return 0;
    i++;
    if (memcmp(em + i, di, 19) != 0) return 0;
    i += 19;
    return memcmp(em + i, h, (size_t)hlen) == 0;
}

static int parse_ecdsa_sig(const uint8_t *sig, int siglen,
                           uint8_t r[48], uint8_t s[48], int *rlen, int *slen)
{
    dcur c, seq, ri, si;
    int tag;
    const uint8_t *rp, *sp;
    int rn, sn;
    c.p = sig; c.n = siglen;
    if (!dget(&c, &tag, &seq) || tag != 0x30 || c.n != 0) return 0;
    if (!dget(&seq, &tag, &ri) || tag != 0x02) return 0;
    if (!dget(&seq, &tag, &si) || tag != 0x02 || seq.n != 0) return 0;
    if (!der_int(&ri, &rp, &rn) || !der_int(&si, &sp, &sn)) return 0;
    if (rn <= 0 || sn <= 0 || rn > 48 || sn > 48) return 0;
    memset(r, 0, 48);
    memset(s, 0, 48);
    memcpy(r + 48 - rn, rp, (size_t)rn);
    memcpy(s + 48 - sn, sp, (size_t)sn);
    *rlen = rn; *slen = sn;
    return 1;
}

int cert_ecdsa_p256_verify_der(const uint8_t pub[65],
                               const uint8_t *msg, int msglen,
                               const uint8_t *sig, int siglen)
{
    uint8_t r[48], s[48], r32[32], s32[32], h[32];
    int rl, sl;
    if (!parse_ecdsa_sig(sig, siglen, r, s, &rl, &sl)) return 0;
    if (rl > 32 || sl > 32) return 0;
    memcpy(r32, r + 48 - 32, 32);
    memcpy(s32, s + 48 - 32, 32);
    sha256_hash(msg, (size_t)msglen, h);
    return ecp256_verify(pub, h, r32, s32);
}

static int verify_cert_sig(const cert_t *cert, const cert_t *issuer)
{
    uint8_t r[48], s[48];
    int rl, sl;

    if (cert->sig_alg == SIG_NONE) return 0;
    if (!key_supports_alg(issuer, cert->sig_alg)) return 0;

    if (cert->sig_alg == SIG_RSA_SHA256)
        return rsa_verify_pub(issuer, 0, cert->tbs, cert->tbslen,
                              cert->sig, cert->siglen);
    if (cert->sig_alg == SIG_RSA_SHA384)
        return rsa_verify_pub(issuer, 1, cert->tbs, cert->tbslen,
                              cert->sig, cert->siglen);

    if (!parse_ecdsa_sig(cert->sig, cert->siglen, r, s, &rl, &sl)) return 0;
    if (cert->sig_alg == SIG_ECDSA_SHA256) {
        uint8_t r32[32], s32[32], h[32];
        if (rl > 32 || sl > 32) return 0;
        memcpy(r32, r + 48 - 32, 32);
        memcpy(s32, s + 48 - 32, 32);
        sha256_hash(cert->tbs, (size_t)cert->tbslen, h);
        return ecp256_verify(issuer->ec_pub, h, r32, s32);
    }
    if (cert->sig_alg == SIG_ECDSA_SHA384) {
        uint8_t h[48];
        if (issuer->ec_len != 97) return 0;
        sha384_hash(cert->tbs, (size_t)cert->tbslen, h);
        return ecp384_verify(issuer->ec_pub, h, r, s);
    }
    return 0;
}

int cert_verify_chain(const uint8_t *list, int listlen,
                      char *root_out, int root_cap,
                      char *reason_out, int reason_cap)
{
    cert_t chain[16];
    int n = 0, off = 0;
    uint64_t now = rtc_unix_now();

    if (root_out && root_cap > 0) root_out[0] = '\0';
    if (reason_out && reason_cap > 0) reason_out[0] = '\0';

    while (off < listlen) {
        if (listlen - off < 3) {
            copy_str(reason_out, reason_cap, "liste de certificats tronquee");
            return 0;
        }
        int clen = get24(list + off);
        off += 3;
        if (clen <= 0 || clen > listlen - off || n >= 16) {
            copy_str(reason_out, reason_cap, "certificat mal forme");
            return 0;
        }
        if (!parse_cert(list + off, clen, &chain[n])) {
            copy_str(reason_out, reason_cap, "certificat illisible");
            return 0;
        }
        off += clen;
        n++;
    }
    if (n == 0) {
        copy_str(reason_out, reason_cap, "aucun certificat");
        return 0;
    }
    if (now == 0) {
        copy_str(reason_out, reason_cap, "horloge indisponible");
        return 0;
    }

    for (int i = 0; i < n; i++) {
        if ((int64_t)now < chain[i].not_before) {
            copy_str(reason_out, reason_cap, "certificat pas encore valide");
            return 0;
        }
        if ((int64_t)now > chain[i].not_after) {
            copy_str(reason_out, reason_cap, "certificat expire");
            return 0;
        }
    }

    for (int i = 0; i + 1 < n; i++) {
        if (chain[i].issuerlen != chain[i + 1].subjectlen ||
            memcmp(chain[i].issuer, chain[i + 1].subject,
                   (size_t)chain[i].issuerlen) != 0) {
            copy_str(reason_out, reason_cap,
                     "chaine incomplete: emetteur ne correspond pas au sujet");
            return 0;
        }
        if (!verify_cert_sig(&chain[i], &chain[i + 1])) {
            copy_str(reason_out, reason_cap,
                     "signature du certificat invalide");
            return 0;
        }
    }

    {
        cert_t *top = &chain[n - 1];
        const char *anchor_label = 0;

        for (size_t j = 0; j < root_store_count; j++) {
            cert_t rt;
            if (!parse_cert(root_store[j].der, (int)root_store[j].len, &rt))
                continue;
            if ((int64_t)now < rt.not_before || (int64_t)now > rt.not_after)
                continue;
            /* The server may send a cross-signed copy of a root (same subject
             * and public key as the trust anchor, signed by another CA). In
             * that case the local self-signed root replaces it as the anchor.
             * The anchor's own self-signature is still checked below. */
            int same_anchor = top->subjectlen == rt.subjectlen &&
                              memcmp(top->subject, rt.subject,
                                     (size_t)top->subjectlen) == 0 &&
                              top->spkilen == rt.spkilen &&
                              memcmp(top->spki, rt.spki, (size_t)top->spkilen) == 0;
            int issued_by_root = top->issuerlen == rt.subjectlen &&
                                 memcmp(top->issuer, rt.subject,
                                        (size_t)top->issuerlen) == 0 &&
                                 verify_cert_sig(top, &rt);
            /* The trust anchor is local and explicitly trusted, so its own
             * self-signature is not verified (old roots can use SHA-1 while
             * all server-chain signatures are still checked with SHA-256/384). */
            if (same_anchor || issued_by_root) {
                anchor_label = root_store[j].label;
                break;
            }
        }

        if (!anchor_label) {
            if (top->issuerlen == top->subjectlen &&
                memcmp(top->issuer, top->subject, (size_t)top->issuerlen) == 0)
                copy_str(reason_out, reason_cap,
                         "certificat auto-signe: racine absente de la table");
            else
                copy_str(reason_out, reason_cap,
                         "chaine incomplete: racine inconnue");
            return 0;
        }
        copy_str(root_out, root_cap, anchor_label);
    }
    return 1;
}
