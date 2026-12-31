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
                const char *post, int postlen,
                uint64_t range_start, uint64_t range_end,
                const char *method, int resume);

/* Lot 14 : offset de reprise pour le prochain http_store() (0 = ecrasement). */
void http_store_set_resume(uint64_t offset);

/* Cookie jar shared by HTTP and HTTPS: structured cookies (name, value,
 * domain, path, expiry, Secure, HttpOnly) learned from Set-Cookie headers,
 * persisted per user in /Users/<user>/cookies.txt and filtered by host, path
 * and scheme on every request. */
void http_cookie_context(const char *host, const char *path, int secure);
const char *http_cookie_header(void);
void http_cookie_observe(const uint8_t *resp, int len);
int http_cookie_session(const char *url, char *name, int cap);
/* Cookie jar accessors for the Settings privacy page. */
int http_cookie_count(void);
int http_cookie_get(int idx, char *name, int ncap, char *domain, int dcap,
                    char *value, int vcap);
int http_cookie_clear_all(void);
int http_cookie_delete(int idx);
int http_cookie_clear_site(const char *host);

/* Lot 15 : en-tetes personnalises et Cookie explicite pour curl. Les
 * en-tetes sont ajoutes tels quels a la requete HTTP ou HTTPS apres les
 * en-tetes par defaut ; http_set_cookie_override() remplace le Cookie du jar
 * quand il est non vide (NULL ou "" rend la main au jar). */
#define HTTP_EXTRA_HEADERS_MAX 6
void http_clear_extra_headers(void);
int  http_add_extra_header(const char *line);
int  http_extra_header_count(void);
const char *http_extra_header_at(int idx);
int  http_has_extra_header(const char *name);
void http_set_cookie_override(const char *value);
/* Lot 17 : requete HTTP envoyee a un proxy : la ligne de requete porte la
 * cible absolue `abs` (http://hote:port/chemin) au lieu du chemin seul. */
void http_set_proxy_target(const char *abs);

/* Redirect hand-off from http_store() to the network pump: the latest 3xx
 * Location header is kept here so net.c can resolve it and issue the next
 * request without the caller seeing the intermediate body. */
int http_take_redirect(char *out, int cap);
void http_clear_redirect(void);
/* HTTP/2 header callbacks: record a 3xx Location and set one Set-Cookie line
 * without rebuilding a textual response head. */
void http_set_redirect(const char *loc, int status);
void http_cookie_observe_value(const char *value);

/* Advance the fetch once. Returns 1 when it is over (stored or failed). */
int http_visit(void);

/* The status code in an accumulated response, or 0 while the status line is
 * incomplete. */
int http_status(const uint8_t *resp, int len);

/* Index one past the header terminator, or -1 while the headers are partial. */
int http_body_start(const uint8_t *resp, int len);
int http_is_chunked(const uint8_t *r, int body);
/* 1 once the complete chunked body (through the zero-size chunk) is present. */
int http_chunked_complete(const uint8_t *r, int n);
/* 1 = gzip, 2 = deflate, 0 = identity from Content-Encoding in headers. */
int http_content_encoding(const uint8_t *r, int body);

/* Store resp[body..len) under `name`. `secure` only picks the protocol word in
 * the log line ("http:" or "https:"). */
void http_store(const uint8_t *resp, int len, int body,
                const char *name, int secure);

/* Structured result of the last HTTP exchange (plain or through TLS).
 * stage is WC_NET_STAGE_TCP/HTTP on failure, 0 before a failure; error is a
 * short English description suitable for logs and the browser's error page. */
int http_last_code(void);
int http_last_bytes(void);
int http_progress_bytes(void);
int http_progress_total(void);
void http_reset_progress(void);
void http_cancel(void);
int http_last_stage(void);
const char *http_last_error(void);
void http_reset_result(void);
void http_record_result(int code, int bytes);

#endif
