/* WindClone — the TLS 1.2 client behind https://. See tls.c for the design.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TLS_H
#define WINDCLONE_TLS_H

#include <stdint.h>

/* Fetch `url` from 10.0.2.2:8443 over TLS 1.2 and store the response body
 * under `dest`. Non-blocking: the handshake and the transfer are advanced by
 * tls_visit() from the idle loop, one step per wake-up, the same way the
 * plaintext client works. */
void tls_start(const uint8_t *src_ip, const uint8_t *dst_ip,
               const uint8_t *gw_mac, const char *url, const char *dest);

/* Advance the handshake or the transfer once. Returns 1 when it is over
 * (stored or failed). */
int tls_visit(void);

/* The negotiation summary a program may show - "TLS 1.2 AES-128-GCM
 * CN=host - CERT NON VERIFIEE" - or NULL before a handshake completed. */
const char *tls_summary(void);

/* 1 once the handshake finished (the connection is encrypted). */
int tls_active(void);

#endif
