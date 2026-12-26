/* WindClone — SHA-256 and HMAC-SHA256, the hash under TLS.
 *
 * TLS 1.2's cipher suite ECDHE_RSA_WITH_AES_128_GCM_SHA256 uses SHA-256 in
 * four places, and this header is the one implementation of it:
 *
 *   - the transcript hash (every handshake message, hashed in order),
 *   - HMAC inside the TLS PRF that expands the master secret and the key
 *     block,
 *   - the DigestInfo wrapping inside an RSA PKCS#1 v1.5 signature check,
 *   - nothing else. There is no SHA-1 here on purpose: this client offers
 *     only rsa_pkcs1_sha256, so a peer can never make us choose.
 *
 * Two shapes are exported because the callers differ. A one-shot hash is what
 * a certificate check wants ("hash these 300 bytes and compare"), and the
 * streaming context is what the PRF wants: P_SHA256 hashes a label and a seed
 * that are two separate buffers, and doing that with the one-shot call would
 * mean an allocation and a copy for every block.
 *
 * HMAC streams too, for the same reason: the PRF's inner hash is
 * HMAC(secret, A(i) || label || seed), and A(i) itself came out of an earlier
 * HMAC. Copying whole messages into one buffer would need a scratch area the
 * size of the secret, which this kernel does not have to spare.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SHA256_H
#define WINDCLONE_SHA256_H

#include <stddef.h>
#include <stdint.h>

/* The running state. `total` counts message bytes, not blocks, and is the
 * only value that has to survive an update boundary: the block buffer is
 * compacted by transform() every time it fills, so `buflen` is always the
 * tail that has not been hashed yet. */
typedef struct {
    uint32_t h[8];
    uint64_t total;
    uint8_t  buf[64];
    size_t   buflen;
} sha256_ctx;

void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const void *data, size_t len);
void sha256_final(sha256_ctx *c, uint8_t out[32]);

/* One call for a message that is already in memory. */
void sha256_hash(const void *data, size_t len, uint8_t out[32]);

/* HMAC-SHA256, RFC 2104: H((K ^ opad) || H((K ^ ipad) || msg)). A key longer
 * than the 64-byte block is hashed first, as the RFC requires; a shorter one
 * is zero-padded. */
void hmac_sha256(const uint8_t *key, size_t keylen,
                 const void *msg, size_t msglen, uint8_t out[32]);

/* The streaming form. init() absorbs the key into both contexts once, so the
 * caller can then feed an unbounded message in any number of pieces. */
typedef struct {
    sha256_ctx inner;
    sha256_ctx outer;
} hmac_sha256_ctx;

void hmac_sha256_init(hmac_sha256_ctx *h, const uint8_t *key, size_t keylen);
void hmac_sha256_update(hmac_sha256_ctx *h, const void *data, size_t len);
void hmac_sha256_final(hmac_sha256_ctx *h, uint8_t out[32]);

#endif
