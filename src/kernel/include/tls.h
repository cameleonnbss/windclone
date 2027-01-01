/* WindClone — the TLS 1.2 client behind https://. See tls.c for the design.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TLS_H
#define WINDCLONE_TLS_H

#include <stdint.h>

/* Fetch `url` from dst_ip:port over TLS 1.2 and store the response body under
 * `dest`. `host` is the name used for the Host header and the certificate
 * hostname check. Non-blocking. */
void tls_start(const uint8_t *src_ip, const uint8_t *dst_ip,
               const uint8_t *gw_mac, const char *host, int port,
               const char *url, const char *dest,
               const char *post, int postlen,
               uint64_t range_start, uint64_t range_end,
               const char *method, int resume);

/* Advance the handshake or the transfer once. Returns 1 when it is over
 * (stored or failed). */
int tls_visit(void);

/* The negotiation summary a program may show - "TLS 1.2 AES-128-GCM
 * CN=host - CERT VALIDE (root label)" or with CERT REJETEE and the reason,
 * or NULL before the certificate message was processed. */
const char *tls_summary(void);

/* 1 when the certificate chain, dates and host name all verified. */
int tls_cert_valid(void);

/* Lot 16 : curl -k. Quand `on` vaut 1, la chaine X.509 est encore lue
 * (CN, cle publique pour la signature de la poignee de main) mais son refus
 * n'interrompt plus le handshake. Remis a 0 par l'appelant apres la requete. */
void tls_set_insecure(int on);

/* Lot 19 : HTTP/2 over TLS via ALPN h2. Set to 1 before tls_start() to offer
 * ALPN ["h2","http/1.1"]; if the server selects h2 the client speaks binary
 * HTTP/2 (HPACK + frames), otherwise it falls back to HTTP/1.1. */
void tls_set_http2(int on);
/* Lot 19 : add a second GET on the same h2 connection (path + VFS dest). */
/* Lot 21 : flux HTTP/2 2..n (chemins et destinations) et suivi des 3xx. */
void tls_set_http2_streams(const char *const *paths, const char *const *dests, int n);
void tls_set_http2_follow(int on);
/* 1 when the most recent tls_start() completed a response over HTTP/2. */
int tls_http2_used(void);

/* Lot 18 : proxy HTTP CONNECT. `port` > 0 fait passer la connexion TCP par
 * l'IP deja resolue (celle du proxy) sur ce port, puis envoie CONNECT host:port
 * avant le ClientHello. tls_set_proxy(0) revient a la connexion directe. */
void tls_set_proxy(int port);

/* 1 once the handshake finished (the connection is encrypted). */
int tls_active(void);

/* Failure detail of the last handshake: WC_NET_STAGE_TCP, _TLS or _CERT,
 * and a short message. Stage 0 means no failure. */
const char *tls_last_error(void);
int tls_last_stage(void);

#endif
