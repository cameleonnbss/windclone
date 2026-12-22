/* WindClone — X.509 certificate chain validation.
 * Parses every DER certificate in the TLS Certificate message, checks each
 * validity window against the RTC, verifies each signature with the issuer's
 * public key (RSA PKCS#1 v1.5 SHA-256/SHA-384, ECDSA P-256/P-384), and walks
 * issuer/subject links until a certificate in root_store[] is reached.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_CERT_VERIFY_H
#define WINDCLONE_CERT_VERIFY_H

#include <stdint.h>

/* `list` is the TLS certificate_list (first 3 bytes are the first cert's
 * length; listlen includes those lengths). On success returns 1 and writes the
 * matching root's display label to root_out. On failure returns 0 and writes
 * a short French reason to reason_out. */
int cert_verify_chain(const uint8_t *list, int listlen,
                      char *root_out, int root_cap,
                      char *reason_out, int reason_cap);

/* Verify an ECDSA P-256 SHA-256 signature encoded as a DER SEQUENCE of two
 * INTEGERs. Used by the TLS ServerKeyExchange check. Returns 1 if valid. */
int cert_ecdsa_p256_verify_der(const uint8_t pub[65],
                               const uint8_t *msg, int msglen,
                               const uint8_t *sig, int siglen);

#endif
