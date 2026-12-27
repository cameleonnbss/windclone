/* WindClone — random bytes for the TLS client.
 *
 * Two callers exist: the ClientHello needs 32 public random bytes, and ECDHE
 * needs a 32-byte private scalar. The header is tiny on purpose - the only
 * question a caller has is "give me bytes", and the honesty about where they
 * came from lives in rand.c's comment and in the boot log.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RAND_H
#define WINDCLONE_RAND_H

#include <stdint.h>

/* Probe the CPU once and print which source is live. Called at boot; safe to
 * call from wc_rand_bytes() if the boot forgot. */
void wc_rand_init(void);

/* Fill out[0..len) with random bytes. Never blocks, never returns an error:
 * a caller can always get bytes, even if the only thing behind them is the
 * fallback generator. */
void wc_rand_bytes(uint8_t *out, int len);

/* Check the ChaCha20 fallback against the RFC 8439 vector. Returns 0 on
 * success; called at boot after wc_rand_init(). */
int rand_selftest(void);

#endif
