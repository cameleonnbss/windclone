/* WindClone — random bytes for the kernel and the TLS client.
 *
 * Sources: RDSEED, virtio-rng and RDRAND when the machine offers them, with
 * the ChaCha20 DRBG as the always-available fallback. The header is tiny on
 * purpose - the honesty about where the bytes came from lives in rand.c's
 * comment and in the boot log.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RAND_H
#define WINDCLONE_RAND_H

#include <stdint.h>

/* Probe CPU and virtio-rng once and print which source is live. Called at
 * boot; safe to call from wc_rand_bytes() if the boot forgot. */
void wc_rand_init(void);

/* Fill out[0..len) with random bytes. Never blocks, never returns an error:
 * a caller can always get bytes, even if the only thing behind them is the
 * fallback generator. */
void wc_rand_bytes(uint8_t *out, int len);

/* Name of the live hardware source ("rdseed", "virtio-rng", "rdrand") or
 * "chacha20" when only the software DRBG is available. */
const char *rand_source_name(void);

/* 1 when at least one hardware source survived initialisation. */
int rand_hw_available(void);

/* Check the ChaCha20 fallback against the RFC 8439 vector. Returns 0 on
 * success; called at boot after wc_rand_init(). */
int rand_selftest(void);

/* Exercise every detected hardware source (two draws must succeed and
 * differ). Returns 0 when all pass or none is present. */
int rand_hw_selftest(void);

#endif
