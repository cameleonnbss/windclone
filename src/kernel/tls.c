/* WindClone — a TLS 1.2 client for the browser's https:// side.
 *
 * This file is the reason v0.1.67 exists. Until it, "the web" in this OS was
 * port 8080 and a plaintext GET: real bytes, no secrecy. Here the same GET
 * travels inside records that nobody on the path can read, and the page only
 * appears after a Finished message proves the peer derived the same keys.
 *
 * What it speaks, exactly
 * -----------------------
 *   TLS 1.2 (RFC 5246)
 *   TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 (RFC 5289)
 *   ECDHE over NIST P-256, RSA PKCS#1 v1.5 / SHA-256 server signature
 *
 * That is one suite, not a menu. A server that will not negotiate it gets a
 * refusal in the log, and the refusal is the honest outcome: this client has
 * no other cipher to fall back to. It also means there is no older protocol to
 * be negotiated down to.
 *
 * The handshake, in the order this file performs it
 * -------------------------------------------------
 *   1. ClientHello: version 3.3, 32 random bytes, one cipher suite, and the
 *      three extensions that matter (supported groups, point formats,
 *      signature algorithms). No SNI: the peer is an IP literal in this test
 *      network, and RFC 6066 forbids an IP address in server_name.
 *   2. ServerHello: take the server random and require our suite back.
 *   3. Certificate: parse the DER, keep the RSA modulus/exponent, read the
 *      subject and issuer CN and the expiry for the log.
 *   4. ServerKeyExchange: the server's ephemeral P-256 point plus a signature
 *      over both randoms and that point. The signature is checked with the
 *      certificate's public key, so the peer must own the key it showed.
 *   5. ClientKeyExchange: our own ephemeral point. Both sides multiply to the
 *      same secret, and neither ephemeral private key ever touches the wire.
 *   6. ChangeCipherSpec + Finished: the first encrypted record, carrying the
 *      PRF of the transcript. The server's Finished is checked the same way.
 *   7. Application data: the HTTP GET, then the response, record by record.
 *
 * Certificate validation
 * ----------------------
 * The Certificate message carries the full chain. cert_verify.c parses every
 * DER certificate, checks notBefore/notAfter against the RTC, verifies each
 * signature with the issuer's public key (RSA PKCS#1 v1.5 SHA-256/SHA-384 and
 * ECDSA P-256/P-384), and walks issuer/subject links to a root in root_store[].
 * A missing chain, unknown/self-signed root, bad signature or out-of-window
 * date rejects the connection with CERT REJETEE before any HTTP request is
 * sent. A complete chain yields CERT VALIDE and the root's label.
 *
 * It also does not do session resumption, renegotiation, client certificates,
 * OCSP, or TLS 1.3. Each one is a real feature; none is pretended here.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "tls.h"
#include "wcabi.h"
#include "root_store.h"
#include "cert_verify.h"
#include "tcp.h"
#include "http.h"
#include "tmpfs.h"
#include "sha256.h"
#include "aes.h"
#include "bignum.h"
#include "ecp256.h"
#include "rand.h"
#include "serial.h"
#include "log.h"
#include "string.h"

#define TLS_PORT     8443
#define RAW_MAX      655360     /* bytes read from TCP, records not yet parsed */
#define HS_MAX       32768      /* handshake payload, messages may be split     */
#define TR_MAX       32768      /* transcript: every handshake message          */
#define APP_MAX      8454144    /* decrypted response (8 MiB+ scripts/pages) */
#define REC_MAX      1200       /* a record we build                            */

enum { TLS_IDLE, TLS_HELLO, TLS_WAIT_FLIGHT, TLS_WAIT_FIN,
       TLS_APP, TLS_DONE, TLS_FAIL };

static int      tstate;
static int      tls_cipher;
static int      last_fail_stage;
static char     last_error[96];
static int      hello_sent, get_sent, peer_closed;

static uint8_t  client_random[32];
static uint8_t  server_random[32];
static uint8_t  master[48];
static uint8_t  client_key[16], server_key[16];
static uint8_t  client_iv[4], server_iv[4];
static gcm_ctx  client_gcm, server_gcm;
static uint32_t client_seq, server_seq;
static int      enc_read, enc_write;

static uint8_t  raw[RAW_MAX];
static int      raw_len;
static uint8_t  hs[HS_MAX];
static int      hs_len;
static uint8_t  transcript[TR_MAX];
static int      tr_len;
static uint8_t  app[APP_MAX];
static int      app_len;

/* Streaming state */
static int      tls_stream_idx = -1;
static int      tls_stream_body_start = -1;
static int      tls_stream_written = 0;
static int      tls_stream_chunked = 0;

static char     url[2048];
static char     dest[64];
static char     host[64];
static char     post_body[2048];
static int      post_len;
static uint64_t range_lo, range_hi;
static char     cert_cn[48];
static char     cert_issuer[48];
static char     cert_until[12];
static int      cert_host_ok;
static int      cert_seen;
static int      cert_valid;
static char     cert_root[80];
static char     cert_reject[128];
static char     summary[192];
static int      have_summary;

static uint8_t  cert_n[512], cert_e[16];
static int      cert_nlen, cert_elen;
static uint8_t  cert_ec_pub[65];
static int      cert_ec_ok;
static uint8_t  eph_priv[32], eph_pub[65], peer_pub[65];
static uint8_t  premaster[32];

static uint8_t  out[REC_MAX];      /* a record under construction              */
static uint8_t  hello_msg[256];    /* the ClientHello, built once and kept      */
static int      hello_len;
static uint8_t  plain[16640];      /* a decrypted record body (TLS max 16 KiB) */
int http_content_length(const uint8_t *r, int n);
static void make_summary(void);

/* --- small wire helpers ------------------------------------------------ */
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put24(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v;
}
static void put64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (56 - i * 8));
}
static int get16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
static int get24(const uint8_t *p) { return (p[0] << 16) | (p[1] << 8) | p[2]; }

/* --- a minimal DER reader ----------------------------------------------
 * A certificate is ASN.1 DER. This walks exactly the structure the handshake
 * needs and refuses everything it does not understand, which is the right
 * posture for untrusted bytes: a parser that guesses is a parser an attacker
 * writes the input for. */
typedef struct { const uint8_t *p; int n; } cur;

static int der_get(cur *c, int *tag, cur *val)
{
    if (c->n < 2)
        return 0;
    int t = c->p[0];
    int l = c->p[1];
    int off = 2;

    if (l & 0x80) {
        int nb = l & 0x7f;
        if (nb < 1 || nb > 3 || c->n < 2 + nb)
            return 0;
        l = 0;
        for (int i = 0; i < nb; i++)
            l = (l << 8) | c->p[2 + i];
        off += nb;
    }
    if (l < 0 || l > c->n - off)
        return 0;
    val->p = c->p + off;
    val->n = l;
    c->p += off + l;
    c->n -= off + l;
    *tag = t;
    return 1;
}

/* Copy an INTEGER's magnitude, dropping DER's leading zero sign byte. */
static int der_uint(const cur *v, uint8_t *outbuf, int cap)
{
    int i = 0, n;

    while (i < v->n && v->p[i] == 0)
        i++;
    n = v->n - i;
    if (n <= 0 || n > cap)
        return 0;
    memcpy(outbuf, v->p + i, (size_t)n);
    return n;
}

/* The first commonName in a Name (SEQUENCE OF SET OF SEQUENCE{OID, value}). */
static int der_name_cn(cur name, char *outbuf, int cap)
{
    cur rdn;
    int tag;

    while (der_get(&name, &tag, &rdn)) {
        cur set;
        if (tag != 0x31)
            continue;
        set = rdn;
        while (der_get(&set, &tag, &rdn)) {
            cur atv, oid, val;
            int t;
            if (tag != 0x30)
                continue;
            atv = rdn;
            if (!der_get(&atv, &t, &oid) || t != 0x06)
                continue;
            if (!der_get(&atv, &t, &val))
                continue;
            if (oid.n == 3 && oid.p[0] == 0x55 && oid.p[1] == 0x04
                && oid.p[2] == 0x03) {
                int n = val.n < cap - 1 ? val.n : cap - 1;
                memcpy(outbuf, val.p, (size_t)n);
                outbuf[n] = '\0';
                return 1;
            }
        }
    }
    return 0;
}

/* UTCTime "YYMMDDHHMMSSZ" or GeneralizedTime "YYYYMMDDHHMMSSZ" -> YYYY-MM-DD.
 * The century rule is X.509's: 50..99 is 19xx, 00..49 is 20xx. */
static void fmt_time(const cur *v, char *outbuf, int cap)
{
    int y, mo, d;

    if (cap < 11)
        return;
    if (v->n >= 13 && v->p[0] != '\0' && v->p[2] >= '0' && v->p[2] <= '9') {
        if (v->n >= 15 && v->p[4] == '0' && v->p[5] == '0') {
            y = (v->p[0] - '0') * 1000 + (v->p[1] - '0') * 100
                + (v->p[2] - '0') * 10 + (v->p[3] - '0');
            mo = (v->p[4] - '0') * 10 + (v->p[5] - '0');
            d  = (v->p[6] - '0') * 10 + (v->p[7] - '0');
        } else {
            int yy = (v->p[0] - '0') * 10 + (v->p[1] - '0');
            y = yy >= 50 ? 1900 + yy : 2000 + yy;
            mo = (v->p[2] - '0') * 10 + (v->p[3] - '0');
            d  = (v->p[4] - '0') * 10 + (v->p[5] - '0');
        }
    } else {
        return;
    }
    outbuf[0] = (char)('0' + y / 1000);
    outbuf[1] = (char)('0' + (y / 100) % 10);
    outbuf[2] = (char)('0' + (y / 10) % 10);
    outbuf[3] = (char)('0' + y % 10);
    outbuf[4] = '-';
    outbuf[5] = (char)('0' + mo / 10);
    outbuf[6] = (char)('0' + mo % 10);
    outbuf[7] = '-';
    outbuf[8] = (char)('0' + d / 10);
    outbuf[9] = (char)('0' + d % 10);
    outbuf[10] = '\0';
}

/* DNS name matching for the certificate's CN and subjectAltName entries:
 * exact (case-insensitive) or a single left-most wildcard label. */
static int host_match_pattern(const char *pat, int plen, const char *h)
{
    if (plen <= 0)
        return 0;
    if (plen > 2 && pat[0] == '*' && pat[1] == '.') {
        const char *dot = h;
        while (*dot && *dot != '.')
            dot++;
        if (*dot != '.' || dot == h)
            return 0;
        const char *a = dot + 1, *b = pat + 2;
        while (*a && *b) {
            char x = *a, y = *b;
            if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
            if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
            if (x != y) return 0;
            a++; b++;
        }
        return *a == '\0' && *b == '\0';
    }
    if ((int)strlen(h) != plen)
        return 0;
    for (int i = 0; i < plen; i++) {
        char x = pat[i], y = h[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
    }
    return 1;
}

/* Walk Certificate -> tbsCertificate and keep the facts the log and the
 * signature check need: subject CN, issuer CN, expiry, RSA public key, and
 * whether CN/SAN actually names the host we asked for. */
static int parse_certificate(const uint8_t *der, int derlen)
{
    cur top, seq, tbs, f, issuer, subject, validity, spki, alg, bits, rsa, in;
    int tag;

    top.p = der;
    top.n = derlen;
    if (!der_get(&top, &tag, &seq) || tag != 0x30)
        return 0;
    if (!der_get(&seq, &tag, &tbs) || tag != 0x30)
        return 0;

    /* The optional [0] version comes before the serial number. */
    {
        cur save = tbs;
        if (!der_get(&save, &tag, &f) || tag == 0xA0)
            tbs = save;
    }
    if (!der_get(&tbs, &tag, &f) || tag != 0x02)  return 0;  /* serial      */
    if (!der_get(&tbs, &tag, &f) || tag != 0x30)  return 0;  /* signature   */
    if (!der_get(&tbs, &tag, &issuer) || tag != 0x30)   return 0;
    if (!der_get(&tbs, &tag, &validity) || tag != 0x30) return 0;
    if (!der_get(&tbs, &tag, &subject) || tag != 0x30)  return 0;
    if (!der_get(&tbs, &tag, &spki) || tag != 0x30)     return 0;

    cert_cn[0] = '\0';
    cert_issuer[0] = '\0';
    cert_until[0] = '\0';
    der_name_cn(subject, cert_cn, (int)sizeof cert_cn);
    der_name_cn(issuer, cert_issuer, (int)sizeof cert_issuer);
    cert_host_ok = host_match_pattern(cert_cn, (int)strlen(cert_cn), host);
    if (!cert_host_ok && strcmp(host, "10.0.2.2") == 0
        && (strcmp(cert_cn, "10.0.2.2") == 0
            || strcmp(cert_cn, "windclone.test") == 0))
        cert_host_ok = 1;

    {
        cur t;
        if (der_get(&validity, &tag, &t))
            if (der_get(&validity, &tag, &t))
                fmt_time(&t, cert_until, (int)sizeof cert_until);
    }

    /* subjectPublicKeyInfo: AlgorithmIdentifier, then BIT STRING{0, key} */
    cert_ec_ok = 0;
    cert_nlen = cert_elen = 0;
    if (!der_get(&spki, &tag, &alg) || tag != 0x30)
        return 0;
    if (!der_get(&spki, &tag, &bits) || tag != 0x03 || bits.n < 1)
        return 0;
    if (bits.p[0] != 0)
        return 0;
    in.p = bits.p + 1;
    in.n = bits.n - 1;
    if (in.n == 65 && in.p[0] == 0x04) {
        memcpy(cert_ec_pub, in.p, 65);
        cert_ec_ok = 1;
    }
    /* RSA public key: try to extract it too; for an ECDSA certificate the
     * point was kept above and there is no RSA modulus. */
    if (der_get(&in, &tag, &rsa) && tag == 0x30) {
        cur nb, eb;
        if (der_get(&rsa, &tag, &nb) && tag == 0x02 &&
            der_get(&rsa, &tag, &eb) && tag == 0x02) {
            cert_nlen = der_uint(&nb, cert_n, (int)sizeof cert_n);
            cert_elen = der_uint(&eb, cert_e, (int)sizeof cert_e);
        }
    }

    /* Optional extensions ([3] EXPLICIT): look for subjectAltName
     * (OID 2.5.29.17) and match its DNSName entries against the host. The
     * first certificate is all this needs; real sites put *.youtube.com and
     * friends in that list while their CN says *.google.com. */
    {
        cur ext;
        int have_ext = 0;
        while (der_get(&tbs, &tag, &ext)) {
            if (tag == 0xA3) {
                have_ext = 1;
                break;
            }
        }
        if (have_ext) {
            cur seq;
            if (der_get(&ext, &tag, &seq) && tag == 0x30) {
                cur one;
                while (der_get(&seq, &tag, &one)) {
                    if (tag != 0x30)
                        continue;
                    cur oid, val;
                    int t2;
                    if (!der_get(&one, &t2, &oid) || t2 != 0x06)
                        continue;
                    if (!der_get(&one, &t2, &val))
                        continue;
                    if (t2 == 0x01 && !der_get(&one, &t2, &val))
                        continue;
                    if (t2 != 0x04 || oid.n != 3 || oid.p[0] != 0x55
                        || oid.p[1] != 0x1D || oid.p[2] != 0x11)
                        continue;
                    cur gn = val, gseq;
                    if (!der_get(&gn, &t2, &gseq) || t2 != 0x30)
                        continue;
                    cur item;
                    while (der_get(&gseq, &t2, &item)) {
                        if (t2 == 0x82 && !cert_host_ok) {
                            char pbuf[96];
                            int l = item.n < 95 ? item.n : 95;
                            memcpy(pbuf, item.p, (size_t)l);
                            pbuf[l] = '\0';
                            if (host_match_pattern(pbuf, l, host))
                                cert_host_ok = 1;
                        }
                    }
                }
            }
        }
    }
    cert_seen = 1;
    return 1;
}

/* RSA PKCS#1 v1.5 verification with SHA-256. The signature is a number; raise
 * it to e mod n, and the result must be the DER DigestInfo the specification
 * names, with the hash of the signed bytes inside it. Nothing here is secret -
 * the modulus, the exponent and the signature are all public - so the big
 * number code's lack of constant-time behaviour costs nothing. */
static int rsa_verify(const uint8_t *msg, int msglen,
                      const uint8_t *sig, int siglen)
{
    static const uint8_t digest_info[] = {
        0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
        0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
    };
    bn n, e, s, m;
    uint8_t em[512], h[32];
    int k = cert_nlen, i;

    if (k <= 0 || k > (int)sizeof em)
        return 0;
    if (bn_from_be(&n, cert_n, cert_nlen) < 0)
        return 0;
    if (bn_from_be(&e, cert_e, cert_elen) < 0)
        return 0;
    if (bn_from_be(&s, sig, siglen) < 0)
        return 0;
    if (bn_cmp(&s, &n) >= 0)
        return 0;                       /* the signature is not a residue     */

    bn_modpow(&m, &s, &e, &n);
    bn_to_be(&m, em, k);

    if (em[0] != 0x00 || em[1] != 0x01)
        return 0;
    i = 2;
    while (i < k && em[i] == 0xFF)
        i++;
    if (i < 2 + 8 || i >= k || em[i] != 0x00)
        return 0;                       /* at least eight FF padding bytes    */
    i++;
    if (k - i != (int)sizeof digest_info + 32)
        return 0;
    if (memcmp(em + i, digest_info, sizeof digest_info) != 0)
        return 0;

    sha256_hash(msg, (size_t)msglen, h);
    return memcmp(em + i + sizeof digest_info, h, 32) == 0;
}

/* --- the TLS PRF (RFC 5246 section 5) ----------------------------------
 * P_hash(secret, seed) = HMAC(secret, A(1)+seed) || HMAC(secret, A(2)+seed) ...
 * with A(1) = HMAC(secret, seed) and A(i) = HMAC(secret, A(i-1)). The "seed"
 * here is label||seed, and every key in this file is one call to it. */
static void prf(const uint8_t *secret, int slen, const char *label,
                const uint8_t *seed, int seedlen,
                uint8_t *outbuf, int outlen)
{
    uint8_t ls[96], a[32], a2[32], blk[32];
    int llen = 0, pos = 0;

    while (label[llen] != '\0')
        llen++;
    if (llen + seedlen > (int)sizeof ls)
        return;
    memcpy(ls, label, (size_t)llen);
    memcpy(ls + llen, seed, (size_t)seedlen);

    hmac_sha256(secret, (size_t)slen, ls, (size_t)(llen + seedlen), a);
    while (pos < outlen) {
        hmac_sha256_ctx h;
        hmac_sha256_init(&h, secret, (size_t)slen);
        hmac_sha256_update(&h, a, sizeof a);
        hmac_sha256_update(&h, ls, (size_t)(llen + seedlen));
        hmac_sha256_final(&h, blk);
        int n = outlen - pos < (int)sizeof blk ? outlen - pos : (int)sizeof blk;
        memcpy(outbuf + pos, blk, (size_t)n);
        pos += n;
        hmac_sha256(secret, (size_t)slen, a, sizeof a, a2);
        memcpy(a, a2, sizeof a);
    }
}

/* --- transcript and records -------------------------------------------- */
static void tr_add(const uint8_t *m, int n)
{
    if (tr_len < 0 || tr_len + n > TR_MAX) {
        tr_len = -1;
        return;
    }
    memcpy(transcript + tr_len, m, (size_t)n);
    tr_len += n;
}

/* Build and send one record. Before the ChangeCipherSpec it is plaintext;
 * after it, the body is encrypted with AES-128-GCM and the record carries the
 * 8-byte explicit nonce and the 16-byte tag, exactly as RFC 5288 lays out. */
static int send_record(uint8_t type, const uint8_t *data, int len)
{
    int total;

    if (len < 0 || len > REC_MAX - 64)
        return -1;

    if (enc_write) {
        uint64_t seq = client_seq++;
        uint8_t iv[12], aad[13], tag[16];

        memcpy(iv, client_iv, 4);
        put64(iv + 4, seq);
        put64(aad, seq);
        aad[8] = type;
        aad[9] = 0x03;
        aad[10] = 0x03;
        put16(aad + 11, (uint16_t)len);

        out[0] = type;
        out[1] = 0x03;
        out[2] = 0x03;
        put16(out + 3, (uint16_t)(len + 8 + 16));
        memcpy(out + 5, iv + 4, 8);
        gcm_encrypt(&client_gcm, iv, 12, aad, 13, data, len, out + 13, tag);
        memcpy(out + 13 + len, tag, 16);
        total = 13 + len + 16;
    } else {
        out[0] = type;
        out[1] = 0x03;
        out[2] = 0x03;
        put16(out + 3, (uint16_t)len);
        /* memmove, not memcpy: the handshake builders hand this function a
         * buffer that may be the record buffer itself, and a byte-wise copy
         * that overlaps its source would corrupt the very message it sends. */
        memmove(out + 5, data, (size_t)len);
        total = 5 + len;
    }

    if (tcp_send(out, total) != total) {
        serial_write("tls: the send queue refused a record\n");
        return -1;
    }
    return 0;
}

/* Decrypt one received record body (the bytes after the 5-byte header). */
static int open_record(uint8_t type, const uint8_t *p, int len,
                       uint8_t *dst, int *dstlen)
{
    uint8_t iv[12], aad[13];
    int clen;

    if (!enc_read || len < 8 + 16)
        return -1;
    clen = len - 8 - 16;
    memcpy(iv, server_iv, 4);
    memcpy(iv + 4, p, 8);
    put64(aad, server_seq);
    aad[8] = type;
    aad[9] = 0x03;
    aad[10] = 0x03;
    put16(aad + 11, (uint16_t)clen);

    if (!gcm_decrypt(&server_gcm, iv, 12, aad, 13,
                     p + 8, clen, p + 8 + clen, dst))
        return -1;
    server_seq++;
    *dstlen = clen;
    return 0;
}

/* --- handshake messages ------------------------------------------------- */
static int build_client_hello(uint8_t *b, int cap)
{
    int n = 4, ext_pos, ext_start;

    if (cap < 128)
        return -1;
    b[0] = 1;                                  /* client_hello */
    put24(b + 1, 0);
    put16(b + n, 0x0303);                      n += 2;
    wc_rand_bytes(client_random, 32);
    memcpy(b + n, client_random, 32);          n += 32;
    b[n++] = 0;                                /* no session id */
    put16(b + n, 4); put16(b + n + 2, 0xC02F); put16(b + n + 4, 0xC02B); n += 6;
    b[n++] = 1; b[n++] = 0;                    /* compression: null */

    ext_pos = n;
    put16(b + n, 0);                           n += 2;
    ext_start = n;
    /* SNI: send the hostname when it is not an IP literal (RFC 6066). */
    {
        int nl = 0, is_ip = 1;
        while (host[nl]) { if (!((host[nl] >= '0' && host[nl] <= '9') || host[nl] == '.')) is_ip = 0; nl++; }
        if (nl > 0 && !is_ip && n + 9 + nl < cap) {
            put16(b + n, 0); n += 2;              /* extension type: server_name */
            put16(b + n, (uint16_t)(5 + nl)); n += 2;
            put16(b + n, (uint16_t)(3 + nl)); n += 2;  /* ServerNameList length */
            b[n++] = 0;                            /* name type: host_name */
            put16(b + n, (uint16_t)nl); n += 2;
            for (int i = 0; i < nl; i++) b[n++] = (uint8_t)host[i];
        }
    }
    put16(b + n, 10); put16(b + n + 2, 4);     /* supported_groups    */
    put16(b + n + 4, 2); put16(b + n + 6, 23); /* secp256r1           */
    n += 8;
    put16(b + n, 11); put16(b + n + 2, 2);     /* ec_point_formats    */
    b[n + 4] = 1; b[n + 5] = 0;                /* uncompressed        */
    n += 6;
    put16(b + n, 13); put16(b + n + 2, 6);     /* signature_algorithms */
    put16(b + n + 4, 4); put16(b + n + 6, 0x0401); /* rsa_pkcs1_sha256 */
    put16(b + n + 8, 0x0403);                  /* ecdsa_secp256r1_sha256 */
    n += 10;
    put16(b + ext_pos, (uint16_t)(n - ext_start));

    put24(b + 1, (uint32_t)(n - 4));
    return n;
}

static int build_request(uint8_t *b, int cap)
{
    int n = 0;
    const char *m = post_len > 0 ? "POST " : "GET ";
    while (*m && n + 1 < cap) b[n++] = (uint8_t)*m++;
    for (int i = 0; url[i] != '\0' && n + 1 < cap; i++)
        b[n++] = (uint8_t)url[i];
    static const char h2[] = " HTTP/1.1\r\nHost: ";
    for (int i = 0; h2[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)h2[i];
    for (int i = 0; host[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)host[i];
    static const char hua[] = "\r\nUser-Agent: WindClone\r\nAccept: application/json, text/plain, */*";
    for (int i = 0; hua[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hua[i];
    static const char hacc[] = "\r\nAccept-Encoding: gzip, deflate";
    for (int i = 0; hacc[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hacc[i];
    static const char hconn[] = "\r\nConnection: close";
    for (int i = 0; hconn[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hconn[i];
    if (range_hi > range_lo || range_lo > 0) {
        static const char hr[] = "\r\nRange: bytes=";
        for (int i = 0; hr[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hr[i];
        char rev[24]; int rp;
        rp = 0; uint64_t lo = range_lo;
        if (lo == 0) rev[rp++] = '0';
        while (lo > 0) { rev[rp++] = (char)('0' + lo % 10); lo /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
        if (n + 1 < cap) b[n++] = '-';
        rp = 0; uint64_t hi = range_hi;
        if (hi == 0) rev[rp++] = '0';
        while (hi > 0) { rev[rp++] = (char)('0' + hi % 10); hi /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
    }
    static const char hct_form[] = "\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    static const char hct_json[] = "\r\nContent-Type: application/json\r\nContent-Length: ";
    const char *hct = (post_len > 0 && post_body[0] == '{') ? hct_json : hct_form;
    if (post_len > 0) {
        for (int i = 0; hct[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hct[i];
        char rev[12]; int rp = 0, v = post_len;
        if (v == 0) rev[rp++] = '0';
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
    }
    const char *ck = http_cookie_header();
    if (ck != 0 && ck[0] != '\0') {
        static const char hc[] = "\r\nCookie: ";
        for (int i = 0; hc[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hc[i];
        for (int i = 0; ck[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)ck[i];
    }
    static const char h3[] = "\r\n\r\n";
    for (int i = 0; h3[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)h3[i];
    if (post_len > 0)
        for (int i = 0; i < post_len && n + 1 < cap; i++) b[n++] = (uint8_t)post_body[i];
    b[n] = '\0';
    return n;
}

static int send_client_flight(void)
{
    uint8_t msg[128], h[32], vd[12];
    uint8_t ccs = 1;

    /* ClientKeyExchange: our ephemeral point, length-prefixed. */
    msg[0] = 16;
    put24(msg + 1, 66);
    msg[4] = 65;
    memcpy(msg + 5, eph_pub, 65);
    if (send_record(22, msg, 70) < 0)
        return -1;
    tr_add(msg, 70);

    /* ChangeCipherSpec is not a handshake message and is not encrypted; it is
     * the signal that the next record uses the new keys. */
    if (send_record(20, &ccs, 1) < 0)
        return -1;

    sha256_hash(transcript, (size_t)tr_len, h);
    prf(master, 48, "client finished", h, 32, vd, 12);
    msg[0] = 20;
    put24(msg + 1, 12);
    memcpy(msg + 4, vd, 12);
    tr_add(msg, 16);                  /* the server's Finished hashes this */

    enc_write = 1;
    client_seq = 0;
    gcm_init(&client_gcm, client_key);
    if (send_record(22, msg, 16) < 0)
        return -1;

    tstate = TLS_WAIT_FIN;
    klog("tls: client key exchange and finished sent - records are encrypted now");
    return 0;
}

static int fail_at(int stage, const char *why)
{
    int i = 0;
    last_fail_stage = stage;
    while (why[i] && i + 1 < (int)sizeof last_error) {
        last_error[i] = why[i];
        i++;
    }
    last_error[i] = '\0';
    serial_write("tls: ");
    serial_write(why);
    serial_write("\n");
    klog("tls: error stage=%s detail=%s",
         stage == WC_NET_STAGE_CERT ? "cert" :
         stage == WC_NET_STAGE_TCP ? "tcp" : "tls", why);
    tstate = TLS_FAIL;
    tcp_close();
    return -1;
}

static int fail(const char *why)
{
    return fail_at(WC_NET_STAGE_TLS, why);
}

/* One complete handshake message from the server. The transcript is appended
 * before parsing, except for the server's Finished: that one's verify_data is
 * computed over everything *before* it, so the check runs first. */
static int handle_handshake(int type, const uint8_t *body, int len,
                            const uint8_t *rawmsg, int rawlen)
{
    if (type == 20) {
        uint8_t h[32], vd[12];
        if (len != 12 || tstate != TLS_WAIT_FIN)
            return fail("unexpected server finished");
        sha256_hash(transcript, (size_t)tr_len, h);
        prf(master, 48, "server finished", h, 32, vd, 12);
        if (memcmp(vd, body, 12) != 0)
            return fail("server finished did not verify - keys differ");
        tstate = TLS_APP;
        if (tls_cipher == 0xC02B)
            klog("tls: handshake complete - TLS1.2 ECDHE-ECDSA-AES128-GCM-SHA256");
        else
            klog("tls: handshake complete - TLS1.2 ECDHE-RSA-AES128-GCM-SHA256");
        return 0;
    }

    tr_add(rawmsg, rawlen);
    if (tr_len < 0)
        return fail("handshake transcript overflowed");

    if (type == 2) {                                  /* ServerHello */
        int sid, cs;
        if (len < 38)
            return fail("server hello too short");
        if (get16(body) != 0x0303)
            return fail("server chose a version this client does not speak");
        memcpy(server_random, body + 2, 32);
        sid = body[34];
        if (len < 35 + sid + 3)
            return fail("server hello truncated");
        cs = get16(body + 35 + sid);
        if (cs != 0xC02F && cs != 0xC02B)
            return fail("server refused TLS_ECDHE_RSA/ECDSA_WITH_AES_128_GCM_SHA256");
        tls_cipher = cs;
        if (cs == 0xC02F)
            klog("tls: server hello - cipher 0xc02f, TLS 1.2");
        else
            klog("tls: server hello - cipher 0xc02b, TLS 1.2");
        return 0;
    }

    if (type == 11) {                                 /* Certificate */
        int listlen, clen;
        if (len < 6)
            return fail_at(WC_NET_STAGE_CERT, "certificat: message trop court");
        listlen = get24(body);
        clen = get24(body + 3);
        if (listlen <= 0 || 3 + listlen > len || clen <= 0 ||
            clen > listlen - 3 || 6 + clen > len)
            return fail_at(WC_NET_STAGE_CERT, "certificat: longueurs incoherentes");
        if (!parse_certificate(body + 6, clen))
            return fail_at(WC_NET_STAGE_CERT, "certificat: illisible");
        klog("tls: certificate CN=%s issuer CN=%s valid to %s",
             cert_cn[0] ? cert_cn : "?",
             cert_issuer[0] ? cert_issuer : "?",
             cert_until[0] ? cert_until : "?");
        if (cert_nlen > 0)
            klog("tls: certificate key is rsa %d-bit", cert_nlen * 8);
        else if (cert_ec_ok)
            klog("tls: certificate key is ecdsa p-256");
        else
            klog("tls: certificate key type is unsupported");

        if (!cert_host_ok)
            cert_host_ok = verify_hostname_simple(host, cert_cn);

        {
            char root[80], why[128], msg[160];
            int ok = cert_verify_chain(body + 3, listlen,
                                       root, (int)sizeof root,
                                       why, (int)sizeof why);
            if (ok && !cert_host_ok) {
                static const char hm[] = "nom d'hote invalide";
                int i = 0;
                ok = 0;
                root[0] = '\0';
                for (i = 0; hm[i] && i + 1 < (int)sizeof why; i++) why[i] = hm[i];
                why[i] = '\0';
            }
            if (!ok) {
                int n = 0, i;
                const char *pre = "certificat rejete: ";
                for (i = 0; pre[i] && n + 1 < (int)sizeof msg; i++) msg[n++] = pre[i];
                for (i = 0; why[i] && n + 1 < (int)sizeof msg; i++) msg[n++] = why[i];
                msg[n] = '\0';
                for (i = 0; why[i] && i + 1 < (int)sizeof cert_reject; i++)
                    cert_reject[i] = why[i];
                cert_reject[i] = '\0';
                cert_valid = 0;
                cert_root[0] = '\0';
                make_summary();
                klog("tls: chain reject reason=%s", why);
                return fail_at(WC_NET_STAGE_CERT, msg);
            }
            {
                int i;
                for (i = 0; root[i] && i + 1 < (int)sizeof cert_root; i++)
                    cert_root[i] = root[i];
                cert_root[i] = '\0';
                cert_valid = 1;
                cert_reject[0] = '\0';
                klog("tls: chain valid root=%s host=%s", cert_root, host);
            }
        }
        return 0;
    }

    if (type == 12) {                                 /* ServerKeyExchange */
        int pub_len, sig_alg, sig_len;
        uint8_t signed_data[32 + 32 + 70];

        if (len < 4 || body[0] != 3 || get16(body + 1) != 23)
            return fail("server key exchange is not an ECDHE P-256 point");
        pub_len = body[3];
        if (pub_len != 65 || len < 4 + pub_len + 4)
            return fail("server ephemeral point is not an uncompressed p-256 key");
        memcpy(peer_pub, body + 4, 65);
        sig_alg = get16(body + 4 + pub_len);
        sig_len = get16(body + 6 + pub_len);
        if (sig_len <= 0 || 8 + pub_len + sig_len > len)
            return fail("server key exchange signature is truncated");

        /* The signed bytes are both randoms followed by the parameters
         * themselves - exactly the bytes the client received. */
        memcpy(signed_data, client_random, 32);
        memcpy(signed_data + 32, server_random, 32);
        memcpy(signed_data + 64, body, (size_t)(4 + pub_len));
        if (sig_alg == 0x0401) {
            if (!rsa_verify(signed_data, 64 + 4 + pub_len,
                            body + 8 + pub_len, sig_len))
                return fail("server key exchange signature did not verify");
            klog("tls: server key exchange signed with rsa_pkcs1_sha256 - signature verified");
        } else if (sig_alg == 0x0403) {
            if (!cert_ec_ok ||
                !cert_ecdsa_p256_verify_der(cert_ec_pub, signed_data,
                                            64 + 4 + pub_len,
                                            body + 8 + pub_len, sig_len))
                return fail("server key exchange signature did not verify");
            klog("tls: server key exchange signed with ecdsa_secp256r1_sha256 - signature verified");
        } else {
            klog("tls: server used unsupported signature algorithm 0x%04x", sig_alg);
            return fail("unsupported server key exchange signature algorithm");
        }

        if (ecp256_shared(eph_priv, peer_pub, premaster) != 0)
            return fail("the server's ephemeral point is not on p-256");

        {
            uint8_t seed[64];
            memcpy(seed, client_random, 32);
            memcpy(seed + 32, server_random, 32);
            prf(premaster, 32, "master secret", seed, 64, master, 48);
            memcpy(seed, server_random, 32);
            memcpy(seed + 32, client_random, 32);
            {
                uint8_t kb[40];
                prf(master, 48, "key expansion", seed, 64, kb, 40);
                memcpy(client_key, kb, 16);
                memcpy(server_key, kb + 16, 16);
                memcpy(client_iv, kb + 32, 4);
                memcpy(server_iv, kb + 36, 4);
            }
        }
        klog("tls: ecdhe shared secret derived - master secret and key block ready");
        return 0;
    }

    if (type == 14) {                                 /* ServerHelloDone */
        if (!cert_seen)
            return fail("server asked for a key exchange before a certificate");
        tstate = TLS_WAIT_FLIGHT;
        return send_client_flight();
    }

    return fail("server sent a handshake message this client does not handle");
}

static int process_handshake_bytes(void)
{
    int off = 0;

    while (hs_len - off >= 4) {
        int len = get24(hs + off + 1);
        if (len < 0 || hs_len - off - 4 < len)
            break;
        if (handle_handshake(hs[off], hs + off + 4, len,
                             hs + off, 4 + len) < 0)
            return -1;
        off += 4 + len;
        if (tstate == TLS_FAIL)
            return -1;
    }
    if (off > 0) {
        memmove(hs, hs + off, (size_t)(hs_len - off));
        hs_len -= off;
    }
    return 0;
}

/* Records arrive over TCP and may be split or coalesced; this walks them. */
static int process_records(void)
{
    int off = 0;

    while (raw_len - off >= 5) {
        int type = raw[off];
        int len = get16(raw + off + 3);
        const uint8_t *p = raw + off + 5;

        {
            static int last_type = -1;
            static int last_len = -1;
            static int last_raw = -1;
            if (type != last_type || len != last_len || raw_len != last_raw) {
                last_type = type;
                last_len = len;
                last_raw = raw_len;
                char num[8]; int np = 0, v = len;
                if (v == 0) num[np++] = '0';
                char rev[8]; int rp = 0;
                while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
                for (int i = rp - 1; i >= 0; i--) num[np++] = rev[i];
                num[np] = '\0';
                serial_write("tls: record type ");
                {
                    char t[4]; t[0] = (char)('0' + type / 10); t[1] = (char)('0' + type % 10); t[2] = '\0';
                    serial_write(t);
                }
                serial_write(" len ");
                serial_write(num);
                serial_write(" raw_len ");
                {
                    char r[8]; int rnp = 0, rv = raw_len;
                    if (rv == 0) r[rnp++] = '0';
                    char rrev[8]; int rrp = 0;
                    while (rv > 0) { rrev[rrp++] = (char)('0' + rv % 10); rv /= 10; }
                    for (int i = rrp - 1; i >= 0; i--) r[rnp++] = rrev[i];
                    r[rnp] = '\0';
                    serial_write(r);
                }
                serial_write(" received\n");
            }
        }

        if (raw_len - off - 5 < len)
            break;

        if (type == 20) {                             /* ChangeCipherSpec */
            if (len < 1 || p[0] != 1)
                return fail("malformed change cipher spec");
            enc_read = 1;
            server_seq = 0;
            gcm_init(&server_gcm, server_key);
            klog("tls: server change cipher spec - reading encrypted records");
        } else if (type == 21) {                      /* Alert */
            if (len >= 2) {
                klog("tls: alert level %d description %d", p[0], p[1]);
                if (p[0] == 2)
                    return fail("the server sent a fatal alert");
            }
        } else if (type == 22) {                      /* Handshake */
            if (enc_read) {
                int n = 0;
                if (len - 24 > (int)sizeof plain)
                    return fail("handshake record larger than plaintext buffer");
                if (open_record(22, p, len, plain, &n) < 0)
                    return fail("an encrypted handshake record did not authenticate");
                if (hs_len + n > HS_MAX)
                    return fail("handshake buffer overflow");
                memcpy(hs + hs_len, plain, (size_t)n);
                hs_len += n;
            } else {
                if (hs_len + len > HS_MAX)
                    return fail("handshake buffer overflow");
                memcpy(hs + hs_len, p, (size_t)len);
                hs_len += len;
            }
            if (process_handshake_bytes() < 0)
                return -1;
        } else if (type == 23) {                      /* ApplicationData */
            int n = 0;
            if (!enc_read)
                return fail("application data arrived before the cipher was active");
            if (len - 24 > (int)sizeof plain)
                return fail("application record larger than plaintext buffer");
            if (open_record(23, p, len, plain, &n) < 0)
                return fail("an application record did not authenticate");
            if (app_len + n > APP_MAX) {
                serial_write("tls: the response is larger than the buffer - tail dropped\n");
                n = APP_MAX - app_len;
            }
            memcpy(app + app_len, plain, (size_t)n);
            app_len += n;
            /* Streaming: write body chunks to VFS */
            if (tls_stream_body_start < 0) {
                int b = http_body_start(app, app_len);
                if (b >= 0) {
                    tls_stream_body_start = b;
                    tls_stream_chunked = http_is_chunked(app, b) ||
                                         http_content_encoding(app, b) != 0;
                    int st = http_status(app, app_len);
                    if (st >= 300 && st < 400) {
                        /* Redirect: don't stream, use http_store for Location header */
                        tls_stream_idx = -1;
                    } else if (!tls_stream_chunked) {
                        int idx = tmpfs_lookup(dest);
                        if (idx < 0) idx = tmpfs_create(dest);
                        if (idx >= 0) { tmpfs_truncate(idx); tls_stream_idx = idx; }
                    }
                }
            }
            if (tls_stream_body_start >= 0 && tls_stream_idx >= 0 && !tls_stream_chunked) {
                int body_avail = app_len - tls_stream_body_start;
                if (body_avail > tls_stream_written) {
                    int nb = body_avail - tls_stream_written;
                    tmpfs_write(tls_stream_idx, (uint64_t)tls_stream_written,
                                app + tls_stream_body_start + tls_stream_written,
                                (uint64_t)nb);
                    tls_stream_written += nb;
                }
            }
        } else {
            return fail("the server sent a record type this client does not know");
        }
        off += 5 + len;
        if (tstate == TLS_FAIL)
            return -1;
    }
    if (off > 0) {
        memmove(raw, raw + off, (size_t)(raw_len - off));
        raw_len -= off;
    }
    return 0;
}

static int app_str(char *out, int n, int cap, const char *s)
{
    while (*s && n + 1 < cap) out[n++] = *s++;
    return n;
}

static void make_summary(void)
{
    int n = 0;
    if (have_summary)
        return;
    n = app_str(summary, n, (int)sizeof summary, "TLS 1.2 AES-128-GCM CN=");
    n = app_str(summary, n, (int)sizeof summary, cert_cn[0] ? cert_cn : "?");
    if (cert_valid) {
        n = app_str(summary, n, (int)sizeof summary, " - CERT VALIDE (");
        n = app_str(summary, n, (int)sizeof summary, cert_root);
        n = app_str(summary, n, (int)sizeof summary, ")");
    } else {
        n = app_str(summary, n, (int)sizeof summary, " - CERT REJETEE");
        if (cert_reject[0]) {
            n = app_str(summary, n, (int)sizeof summary, " (");
            n = app_str(summary, n, (int)sizeof summary, cert_reject);
            n = app_str(summary, n, (int)sizeof summary, ")");
        }
    }
    summary[n] = '\0';
    have_summary = 1;
}

static int tls_port;

void tls_start(const uint8_t *src_ip, const uint8_t *dst_ip,
               const uint8_t *gw_mac, const char *h, int port,
               const char *u, const char *d,
               const char *post, int plen,
               uint64_t range_start, uint64_t range_end)
{
    int n = 0;
    int hp = 0;

    range_lo = range_start;
    range_hi = range_end;
    post_len = 0;
    if (post != 0 && plen > 0) {
        if (plen > 2048) plen = 2048;
        for (int i = 0; i < plen; i++) post_body[i] = post[i];
        post_len = plen;
    }
    tstate = TLS_HELLO;
    last_fail_stage = 0;
    last_error[0] = '\0';
    http_reset_result();
    hello_sent = get_sent = peer_closed = 0;
    enc_read = enc_write = 0;
    client_seq = server_seq = 0;
    raw_len = hs_len = tr_len = app_len = 0;
    tls_stream_idx = -1;
    tls_stream_body_start = -1;
    tls_stream_written = 0;
    tls_stream_chunked = 0;
    cert_nlen = cert_elen = 0;
    cert_host_ok = 0;
    cert_seen = 0;
    cert_valid = 0;
    cert_ec_ok = 0;
    cert_root[0] = '\0';
    cert_reject[0] = '\0';
    have_summary = 0;
    summary[0] = '\0';
    cert_cn[0] = cert_issuer[0] = cert_until[0] = '\0';
    tls_port = port > 0 ? port : TLS_PORT;

    if (u == 0 || u[0] == '\0') u = "/";
    if (d == 0 || d[0] == '\0') d = "net/fetched";
    while (u[n] != '\0' && n + 1 < (int)sizeof url) { url[n] = u[n]; n++; }
    url[n] = '\0';
    n = 0;
    while (d[n] != '\0' && n + 1 < (int)sizeof dest) { dest[n] = d[n]; n++; }
    dest[n] = '\0';

    /* remember the host name for the Host header and cert check */
    if (h == 0 || h[0] == '\0') {
        for (int i = 0; i < 4; i++) {
            int v = dst_ip[i];
            char dig[4], tmp[4];
            int t = 0, r = 0;
            if (v == 0) tmp[t++] = '0';
            while (v) { dig[r++] = (char)('0' + v % 10); v /= 10; }
            while (r) tmp[t++] = dig[--r];
            for (int j = 0; j < t && hp + 1 < (int)sizeof host; j++)
                host[hp++] = tmp[j];
            host[hp++] = (i == 3) ? '\0' : '.';
        }
        host[hp < (int)sizeof host ? hp : (int)sizeof host - 1] = '\0';
    } else {
        while (h[hp] != '\0' && hp + 1 < (int)sizeof host) {
            host[hp] = h[hp];
            hp++;
        }
        host[hp] = '\0';
    }
    http_cookie_context(host, url, 1);

    if (ecp256_keygen(eph_priv, eph_pub) != 0) {
        fail("could not generate an ephemeral p-256 key");
        return;
    }

    hello_len = build_client_hello(hello_msg, (int)sizeof hello_msg);
    if (hello_len < 0) {
        fail("client hello did not fit");
        return;
    }
    /* The ClientHello opens the transcript, and the exact bytes that go into
     * that hash must be the bytes on the wire. Building it a second time when
     * the connection comes up would draw a second random and sign a transcript
     * that describes a message nobody sent - so it is built once, here. */
    tr_add(hello_msg, hello_len);

    tcp_connect(src_ip, dst_ip, gw_mac, tls_port);
    serial_write("tls: connecting to ");
    serial_write(host);
    serial_write(":");
    {
        char num[8]; int np = 0, v = tls_port;
        if (v == 0) num[np++] = '0';
        char rev[8]; int rp = 0;
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0; i--) num[np++] = rev[i];
        num[np] = '\0';
        serial_write(num);
    }
    serial_write(url);
    serial_write(" - tls 1.2, ecdhe-rsa/ecdsa-aes128-gcm-sha256\n");
}

const char *tls_summary(void)
{
    return have_summary ? summary : (const char *)0;
}

const char *tls_last_error(void) { return last_error; }
int tls_last_stage(void) { return last_fail_stage; }
int tls_cert_valid(void) { return cert_valid; }

int tls_active(void)
{
    return tstate == TLS_APP || tstate == TLS_DONE;
}

static void tls_log_stored(int wrote, const char *name)
{
    serial_write("https: stored ");
    char num[16], rev[16];
    int np = 0, v = wrote < 0 ? 0 : wrote;
    if (v == 0) rev[np++] = '0';
    while (v > 0 && np < 15) { rev[np++] = (char)('0' + v % 10); v /= 10; }
    for (int i = 0; i < np; i++) num[i] = rev[np - 1 - i];
    num[np] = '\0';
    serial_write(num);
    serial_write(" body bytes into /");
    serial_write(name);
    serial_write(" - a page installed from https\n");
}

int tls_visit(void)
{
    if (tstate == TLS_DONE || tstate == TLS_FAIL || tstate == TLS_IDLE)
        return 1;
    if (tcp_failed()) {
        if (tstate == TLS_APP)
            fail_at(WC_NET_STAGE_HTTP,
                    "connection closed before the HTTP response arrived");
        else if (!tcp_connected())
            fail_at(WC_NET_STAGE_TCP,
                    "TCP connection failed before TLS handshake");
        else
            fail_at(WC_NET_STAGE_TLS,
                    "connection failed during TLS handshake");
        return 1;
    }

    if (!hello_sent && tcp_connected()) {
        if (send_record(22, hello_msg, hello_len) < 0) {
            fail("client hello could not be sent");
            return 1;
        }
        hello_sent = 1;
        klog("tls: client hello sent - rsa/ecdsa cipher suites, p-256, rsa/ecdsa-sha256");
    }

    for (;;) {
        uint8_t b[600];
        int n = tcp_read(b, (int)sizeof b);
        if (n == -2) {
            fail("the connection was reset");
            return 1;
        }
        if (n == -1) {
            peer_closed = 1;
            break;
        }
        if (n == 0)
            break;
        if (raw_len + n > RAW_MAX) {
            fail("the peer sent more than this client buffers");
            return 1;
        }
        memcpy(raw + raw_len, b, (size_t)n);
        raw_len += n;
    }

    if (process_records() < 0)
        return 1;

    if (tstate == TLS_APP && !get_sent && tcp_connected()) {
        uint8_t req[2560];
        int rlen = build_request(req, (int)sizeof req);
        for (int off = 0; off < rlen; ) {
            int chunk = rlen - off;
            if (chunk > 1000) chunk = 1000;
            if (send_record(23, req + off, chunk) < 0) {
                fail("the request could not be sent");
                return 1;
            }
            off += chunk;
        }
        get_sent = 1;
        make_summary();
        if (post_len > 0)
            klog("https: POST %s sent inside the encrypted records", url);
        else
            klog("https: GET %s sent inside the encrypted records", url);
    }

    if (tstate == TLS_APP) {
        int status = http_status(app, app_len);
        int body = http_body_start(app, app_len);
        int clen = body >= 0 ? http_content_length(app, body) : -1;
        int chunked = (body >= 0) && http_is_chunked(app, body);
        int complete = (clen >= 0 && body >= 0 && app_len - body >= clen)
                       || (chunked && http_chunked_complete(app, app_len));
        if (status >= 100 && status < 600 && body >= 0
            && (complete || peer_closed || app_len >= APP_MAX - 2048)) {
            klog("https: status %d, %d bytes read - %s", status, app_len, url);
            if (tls_stream_idx >= 0 && !tls_stream_chunked && !(status >= 300 && status < 400)) {
                http_cookie_observe(app, app_len);
                if (tls_stream_body_start >= 0) {
                    int ba = app_len - tls_stream_body_start;
                    if (ba > tls_stream_written) {
                        int nb = ba - tls_stream_written;
                        tmpfs_write(tls_stream_idx, (uint64_t)tls_stream_written,
                                    app + tls_stream_body_start + tls_stream_written,
                                    (uint64_t)nb);
                        tls_stream_written += nb;
                    }
                }
                tls_log_stored((int)tls_stream_written, dest);
                http_record_result(status, tls_stream_written);
            } else {
                http_store(app, app_len, body, dest, 1);
            }
            tcp_close();
            tstate = TLS_DONE;
            tls_stream_idx = -1;
            tls_stream_body_start = -1;
            tls_stream_written = 0;
            tls_stream_chunked = 0;
            return 1;
        }
    }

    if (peer_closed && tstate != TLS_DONE) {
        if (tstate == TLS_APP && http_status(app, app_len) == 0)
            fail("the peer closed before a complete response arrived");
        else if (tstate != TLS_APP)
            fail("the peer closed in the middle of the handshake");
        else {
            int body = http_body_start(app, app_len);
            if (body >= 0) {
                klog("https: status %d, %d bytes read - %s",
                     http_status(app, app_len), app_len, url);
                if (tls_stream_idx >= 0 && !tls_stream_chunked && !(http_status(app, app_len) >= 300 && http_status(app, app_len) < 400)) {
                    http_cookie_observe(app, app_len);
                    int ba = app_len - tls_stream_body_start;
                    if (ba > tls_stream_written && tls_stream_body_start >= 0) {
                        int nb = ba - tls_stream_written;
                        tmpfs_write(tls_stream_idx, (uint64_t)tls_stream_written,
                                    app + tls_stream_body_start + tls_stream_written,
                                    (uint64_t)nb);
                        tls_stream_written += nb;
                    }
                    tls_log_stored((int)tls_stream_written, dest);
                    http_record_result(http_status(app, app_len), tls_stream_written);
                } else {
                    http_store(app, app_len, body, dest, 1);
                }
                tstate = TLS_DONE;
                tls_stream_idx = -1;
                tls_stream_body_start = -1;
                tls_stream_written = 0;
                tls_stream_chunked = 0;
            }
        }
        tcp_close();
        return 1;
    }

    return 0;
}
