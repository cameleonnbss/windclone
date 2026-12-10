/* WindClone — AES-128 and AES-128-GCM, the two primitives a TLS 1.2 client
 * needs and the kernel did not have.
 *
 * Why these two and not a library: this kernel is freestanding, has no libc,
 * no external code and no room for a general crypto package. TLS 1.2 with
 * ECDHE_RSA and AES-128-GCM is one concrete suite, and it needs exactly an
 * AES block function and the GCM mode built on top of it. Everything else in
 * the handshake (SHA-256, HMAC, the PRF, P-256, RSA signature checking) lives
 * in its own small module beside this one, so each piece can be tested on its
 * own against published vectors instead of being trusted as part of a blob.
 *
 * The block cipher is the FIPS 197 AES-128 with the usual 10 rounds and an
 * 11-entry round-key schedule (176 bytes). Only encryption is implemented:
 * GCM is a counter mode, it never needs the inverse cipher, and a decryption
 * routine that nothing calls is a routine nobody has tested.
 *
 * GCM is NIST SP 800-38D. The TLS record layer uses a 12-byte IV (4 bytes of
 * salt from the key block plus 8 bytes of explicit nonce), which is the fast
 * path, but the general IV lengths 1..64 are handled too by hashing the IV the
 * way the specification says. A tag is 16 bytes.
 *
 * gcm_decrypt is the security-critical half: it authenticates *first* and
 * writes the plaintext only when the tag verifies. A caller that ignored the
 * return value would still never see forged bytes, and that is deliberate -
 * the check must not depend on the caller remembering to make it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AES_H
#define WINDCLONE_AES_H

#include <stdint.h>

/* One expanded AES-128 key: 11 round keys of 16 bytes. The struct is public
 * so a caller can keep it on its own stack (the TLS module keeps one per
 * direction) without this header having to hide anything behind an allocator
 * the kernel does not guarantee. */
typedef struct {
    uint8_t rk[176];
} aes128_ctx;

/* Expand a 16-byte key. The key bytes are copied, not referenced. */
void aes128_init(aes128_ctx *c, const uint8_t key[16]);

/* Encrypt one 16-byte block. `in` and `out` may be the same buffer. */
void aes128_encrypt_block(const aes128_ctx *c, const uint8_t in[16],
                          uint8_t out[16]);

/* A GCM context: the AES key schedule plus H = AES_K(0^128), the hash key
 * every GHASH multiplication uses. H depends only on the key, so one context
 * can encrypt or decrypt many records with different IVs. */
typedef struct {
    aes128_ctx aes;
    uint8_t    h[16];
} gcm_ctx;

/* Prepare a GCM context for a 16-byte AES-128 key. */
void gcm_init(gcm_ctx *g, const uint8_t key[16]);

/* Encrypt len bytes of `in` under `iv`, with `aad` authenticated but not
 * encrypted. Writes len bytes to `out` and the 16-byte authentication tag to
 * `tag`. `in` and `out` may be the same buffer. aad may be NULL when aadlen
 * is 0; so may in/out when len is 0 (that is a tag-only GCM call). */
void gcm_encrypt(gcm_ctx *g, const uint8_t *iv, int ivlen,
                 const uint8_t *aad, int aadlen,
                 const uint8_t *in, int len, uint8_t *out, uint8_t tag[16]);

/* Decrypt and authenticate. Returns 1 when the tag is good, 0 when it is not.
 * On a bad tag `out` is not written at all: the tag is computed over the
 * ciphertext first, and only a verified record is decrypted. On success `out`
 * receives len plaintext bytes. */
int gcm_decrypt(gcm_ctx *g, const uint8_t *iv, int ivlen,
                const uint8_t *aad, int aadlen,
                const uint8_t *in, int len, const uint8_t tag[16],
                uint8_t *out);

#endif
