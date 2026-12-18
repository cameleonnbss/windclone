/* WindClone — the HTTP/1.0 client: request, response, body into the store.
 *
 * http.c owns no socket. It is a customer of tcp.c, and tls.c is another: the
 * helpers below (status, body start, store) are exported because an HTTPS
 * response is an HTTP response that happened to arrive through a record
 * layer, and parsing it twice would be two chances to disagree.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_HTTP_H
#define WINDCLONE_HTTP_H

#include <stdint.h>

/* Fetch `url` (a path) from dst_ip:port and store the body under `dest` in
 * the writable store. `host` is the name put in the Host header (and may be
 * a dotted quad). Either url/dest may be NULL for the defaults. */
void http_start(const uint8_t *src_ip, const uint8_t *dst_ip,
                const uint8_t *gw_mac, const char *host, int port,
                const char *url, const char *dest,
                const char *post, int postlen);

/* Cookie jar shared by HTTP and HTTPS: one name=value pair learned from the
 * latest Set-Cookie header and sent back on every later request. */
const char *http_cookie_header(void);
void http_cookie_observe(const uint8_t *resp, int len);

/* Advance the fetch once. Returns 1 when it is over (stored or failed). */
int http_visit(void);

/* The status code in an accumulated response, or 0 while the status line is
 * incomplete. */
int http_status(const uint8_t *resp, int len);

/* Index one past the header terminator, or -1 while the headers are partial. */
int http_body_start(const uint8_t *resp, int len);

/* Store resp[body..len) under `name`. `secure` only picks the protocol word in
 * the log line ("http:" or "https:"). */
void http_store(const uint8_t *resp, int len, int body,
                const char *name, int secure);

#endif
