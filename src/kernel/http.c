/* WindClone — the HTTP/1.0 client, now a customer of the TCP stream.
 *
 * This is the code that used to live inside tcp.c. v0.1.67 split it out for
 * one reason: TLS speaks a different protocol on the same connection, and a
 * transport that contains one protocol's request line and response buffer
 * cannot carry another's handshake.
 *
 * The behaviour is unchanged on purpose, line for line, because the whole
 * existing test suite - net, pkg, browser, redirect - was written against
 * those log lines:
 *
 *   tcp: connecting to 10.0.2.2:8080/second.html from the leased address
 *   tcp: syn sent
 *   tcp: syn-ack received - connection established
 *   http: GET /second.html sent, awaiting response
 *   http: status 200, 412 bytes read - first web fetch over tcp: /second.html
 *   http: stored 331 body bytes into /net/fetched - a page installed from http
 *
 * What changed is only where the bytes come from: tcp_send() and tcp_read().
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "http.h"
#include "wcabi.h"
#include "tcp.h"
#include "tmpfs.h"
#include "log.h"
#include "serial.h"
#include "string.h"

#define HTTP_PORT     8080      /* the harness http.server on the host loopback */
#define RESP_MAX      4194304    /* the whole response, headers and body         */
#define FETCH_NAME    "net/fetched"
#define SETTLE_LIMIT  16u       /* idle visits before we call a response done   */
#define URL_MAX       2048
#define NAME_MAX      64

enum { H_IDLE, H_REQ, H_DONE, H_FAILED };

static int      hstate;
static uint8_t  resp[RESP_MAX];
static int      resp_len;
static int      settled;
static int      req_sent;

/* Streaming state: write body chunks to VFS as they arrive */
static int      stream_idx = -1;       /* tmpfs slot for the streaming file */
static int      stream_body_start = -1; /* offset in resp[] where body begins */
static int      stream_written = 0;     /* body bytes already written to VFS */
static int      stream_chunked = 0;     /* 1 if response is chunked (no stream) */

static char     url[URL_MAX];
static char     dest[NAME_MAX];
static char     host[64];

/* Result of the last exchange, consumed by net.c for SYS_NET_STATUS. */
static int      last_code;
static int      last_bytes;
static int      last_stage;
static char     last_error[96];

static void set_fail(int stage, const char *msg)
{
    last_stage = stage;
    last_code = 0;
    last_bytes = 0;
    int i = 0;
    while (msg[i] && i + 1 < (int)sizeof last_error) {
        last_error[i] = msg[i];
        i++;
    }
    last_error[i] = '\0';
}

void http_reset_result(void)
{
    last_code = 0;
    last_bytes = 0;
    last_stage = 0;
    last_error[0] = '\0';
}

void http_record_result(int code, int bytes)
{
    last_code = code;
    last_bytes = bytes;
    last_stage = 0;
    last_error[0] = '\0';
}

int http_last_code(void) { return last_code; }
int http_last_bytes(void) { return last_bytes; }
int http_last_stage(void) { return last_stage; }
const char *http_last_error(void) { return last_error; }

static void copy_str(char *dst, int cap, const char *src, const char *dflt)
{
    int n = 0;

    if (src == 0 || src[0] == '\0')
        src = dflt;
    while (src[n] != '\0' && n + 1 < cap) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = '\0';
}

/* Request builder: GET, or POST with a form body when post_len > 0. Every
 * request carries the cookie jar when it has a value, and POST announces its
 * content type and length so Python's handler can read the body. */
static char post_body[2048];
static int post_len;

/* Cookie jar: real pages set several names in one response (session, theme,
 * consent, ...), and replace one value without dropping the others. Each pair
 * is name=value with same-name replacement, capped at eight cookies so the
 * Cookie request header still fits the kernel's 2.5 KiB request buffer. */
#define COOKIE_MAX       8
#define COOKIE_PAIR_MAX  100
static char cookie_pairs[COOKIE_MAX][COOKIE_PAIR_MAX];
static int  cookie_n;
static char cookie_header[COOKIE_MAX * (COOKIE_PAIR_MAX + 2) + 1];

static void cookie_rebuild(void)
{
    int n = 0;
    for (int i = 0; i < cookie_n; i++) {
        if (i > 0 && n + 2 < (int)sizeof cookie_header) {
            cookie_header[n++] = ';';
            cookie_header[n++] = ' ';
        }
        for (int j = 0; cookie_pairs[i][j] && n + 1 < (int)sizeof cookie_header; j++)
            cookie_header[n++] = cookie_pairs[i][j];
    }
    cookie_header[n] = '\0';
}

static void cookie_store(char *pair)
{
    int v = 0;
    while (pair[v]) v++;
    while (v > 0 && (pair[v - 1] == ' ' || pair[v - 1] == '\t'))
        pair[--v] = '\0';
    if (v == 0)
        return;
    int name_len = 0;
    while (name_len < v && pair[name_len] != '=') name_len++;
    int slot = -1;
    for (int i = 0; i < cookie_n; i++) {
        int k = 0;
        while (k < name_len && cookie_pairs[i][k] == pair[k]) k++;
        if (k == name_len &&
            (cookie_pairs[i][k] == '\0' || cookie_pairs[i][k] == '=')) {
            slot = i;
            break;
        }
    }
    if (slot < 0 && cookie_n < COOKIE_MAX)
        slot = cookie_n++;
    if (slot >= 0) {
        int j = 0;
        while (pair[j] && j < COOKIE_PAIR_MAX - 1) {
            cookie_pairs[slot][j] = pair[j];
            j++;
        }
        cookie_pairs[slot][j] = '\0';
    }
    cookie_rebuild();
    serial_write("http: cookie set ");
    serial_write(pair);
    serial_write("\n");
    klog("http: cookie set %s", pair);
}

const char *http_cookie_header(void) { return cookie_header; }

void http_cookie_observe(const uint8_t *r, int n)
{
    static const char key[] = "set-cookie:";
    int body = http_body_start(r, n);
    int limit = body > 0 && body <= n ? body : n;
    for (int i = 0; i + 11 < limit; i++) {
        if (i > 0 && r[i - 1] != '\n') continue;
        int k = 0;
        while (k < 11) {
            uint8_t c = r[i + k];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
            if (c != (uint8_t)key[k]) break;
            k++;
        }
        if (k != 11) continue;
        int j = i + 11;
        while (j < limit && (r[j] == ' ' || r[j] == '\t')) j++;
        char pair[COOKIE_PAIR_MAX];
        int v = 0;
        while (j < limit && r[j] != ';' && r[j] != '\r' && r[j] != '\n'
               && r[j] != ' ' && v < (int)sizeof pair - 1)
            pair[v++] = (char)r[j++];
        pair[v] = '\0';
        cookie_store(pair);
        i = j;
    }
}

/* The last redirect Location seen by http_store(), for net.c to follow. */
static char redirect_to[URL_MAX];
static int redirect_pending;

int http_take_redirect(char *out, int cap)
{
    if (!redirect_pending || cap < 1)
        return 0;
    redirect_pending = 0;
    int i = 0;
    while (redirect_to[i] && i + 1 < cap) {
        out[i] = redirect_to[i];
        i++;
    }
    out[i] = '\0';
    return i > 0;
}

void http_clear_redirect(void)
{
    redirect_pending = 0;
    redirect_to[0] = '\0';
}

static int build_request(uint8_t *out, int cap)
{
    int n = 0;
    const char *m = post_len > 0 ? "POST " : "GET ";
    while (*m && n + 1 < cap) out[n++] = (uint8_t)*m++;
    for (int i = 0; url[i] && n + 1 < cap; i++) out[n++] = (uint8_t)url[i];
    static const char h2[] = " HTTP/1.0\r\nHost: ";
    for (int i = 0; h2[i] && n + 1 < cap; i++) out[n++] = (uint8_t)h2[i];
    for (int i = 0; host[i] && n + 1 < cap; i++) out[n++] = (uint8_t)host[i];
    static const char hct_form[] = "\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    static const char hct_json[] = "\r\nContent-Type: application/json\r\nContent-Length: ";
    const char *hct = (post_len > 0 && post_body[0] == '{') ? hct_json : hct_form;
    if (post_len > 0) {
        for (int i = 0; hct[i] && n + 1 < cap; i++) out[n++] = (uint8_t)hct[i];
        char num[12]; int np = 0, v = post_len;
        if (v == 0) num[np++] = '0';
        char rev[12]; int rp = 0;
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) out[n++] = (uint8_t)rev[i];
        (void)num; (void)np;
    }
    const char *ck = http_cookie_header();
    if (ck != 0 && ck[0] != '\0') {
        static const char hc[] = "\r\nCookie: ";
        for (int i = 0; hc[i] && n + 1 < cap; i++) out[n++] = (uint8_t)hc[i];
        for (int i = 0; ck[i] && n + 1 < cap; i++) out[n++] = (uint8_t)ck[i];
    }
    static const char h3[] = "\r\n\r\n";
    for (int i = 0; h3[i] && n + 1 < cap; i++) out[n++] = (uint8_t)h3[i];
    if (post_len > 0)
        for (int i = 0; i < post_len && n + 1 < cap; i++) out[n++] = (uint8_t)post_body[i];
    return n;
}

static int http_port;

void http_start(const uint8_t *src_ip, const uint8_t *dst_ip,
                const uint8_t *mac, const char *h, int port,
                const char *u, const char *d,
                const char *post, int plen)
{
    int pos = 0;

    post_len = 0;
    if (post != 0 && plen > 0 && plen <= (int)sizeof post_body) {
        if (plen > 2048) plen = 2048;
        for (int i = 0; i < plen; i++) post_body[i] = post[i];
        post_len = plen;
    }
    copy_str(url, (int)sizeof url, u, "/");
    copy_str(dest, (int)sizeof dest, d, FETCH_NAME);
    http_port = port > 0 ? port : HTTP_PORT;

    /* remember the host name for the Host header */
    if (h == 0 || h[0] == '\0') {
        /* fall back to the dotted quad of the destination */
        for (int i = 0; i < 4; i++) {
            int v = dst_ip[i];
            char dig[4], tmp[4];
            int t = 0, r = 0;
            if (v == 0) tmp[t++] = '0';
            while (v) { dig[r++] = (char)('0' + v % 10); v /= 10; }
            while (r) tmp[t++] = dig[--r];
            for (int j = 0; j < t && pos + 1 < (int)sizeof host; j++)
                host[pos++] = tmp[j];
            host[pos++] = (i == 3) ? '\0' : '.';
        }
        host[pos < (int)sizeof host ? pos : (int)sizeof host - 1] = '\0';
    } else {
        while (h[pos] != '\0' && pos + 1 < (int)sizeof host) {
            host[pos] = h[pos];
            pos++;
        }
        host[pos] = '\0';
    }

    resp_len = 0;
    settled = 0;
    req_sent = 0;
    http_reset_result();
    hstate = H_REQ;
    stream_idx = -1;
    stream_body_start = -1;
    stream_written = 0;
    stream_chunked = 0;

    tcp_connect(src_ip, dst_ip, mac, http_port);

    serial_write("tcp: connecting to ");
    serial_write(host);
    serial_write(":");
    {
        char num[8]; int np = 0, v = http_port;
        if (v == 0) num[np++] = '0';
        char rev[8]; int rp = 0;
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0; i--) num[np++] = rev[i];
        num[np] = '\0';
        serial_write(num);
    }
    serial_write(url);
    serial_write(" from the leased address\n");
}

/* The 3 digits after "HTTP/1.x " in the accumulated response, or 0 until the
 * whole status line has arrived. Read from the buffer and not a single
 * segment, so a response split across packets is still recognised. */
int http_status(const uint8_t *r, int n)
{
    if (n < 12 || r[0] != 'H' || r[1] != 'T'
        || r[2] != 'T' || r[3] != 'P' || r[4] != '/' || r[5] != '1')
        return 0;
    int k = 8;                                   /* skip "HTTP/1.x " */
    while (k < n && (r[k] < '0' || r[k] > '9'))
        k++;
    if (k + 2 >= n)
        return 0;
    int d0 = r[k], d1 = r[k + 1], d2 = r[k + 2];
    if (d0 < '0' || d0 > '9' || d1 < '0' || d1 > '9' || d2 < '0' || d2 > '9')
        return 0;
    return (d0 - '0') * 100 + (d1 - '0') * 10 + (d2 - '0');
}

/* One past the blank line that ends the headers - "\r\n\r\n" - or -1 while it
 * has not arrived. Everything at or after it is the body. */
int http_body_start(const uint8_t *r, int n)
{
    for (int i = 3; i < n; i++)
        if (r[i - 3] == '\r' && r[i - 2] == '\n'
            && r[i - 1] == '\r' && r[i] == '\n')
            return i + 1;
    return -1;
}

/* Hand the fetched body to the writable store under a real path, so a program
 * (here, /bin/pkg or /bin/browser) can open it exactly like any other file.
 * `secure` only chooses the word in the log line: the bytes are the same bytes,
 * and a reader of the log should be able to tell which protocol installed them
 * without cross-referencing another line. */
/* Check if the response headers indicate chunked transfer encoding. */
int http_is_chunked(const uint8_t *r, int body)
{
    /* Search headers (before body) for Transfer-Encoding: chunked */
    static const char key[] = "transfer-encoding:";
    for (int i = 0; i + 18 < body; i++) {
        int k = 0;
        while (k < 18) {
            uint8_t c = r[i + k];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
            if (c != (uint8_t)key[k]) break;
            k++;
        }
        if (k == 18) {
            int j = i + 18;
            while (j < body && (r[j] == ' ' || r[j] == '\t')) j++;
            /* check for "chunked" */
            if (j + 7 <= body && (r[j]=='c' || r[j]=='C') && (r[j+1]=='h' || r[j+1]=='H')) {
                return 1;
            }
        }
    }
    return 0;
}

static void http_log_stored(int wrote, const char *name, int secure)
{
    serial_write(secure ? "https: stored " : "http: stored ");
    {
        char num[16], rev[16];
        int np = 0, v = wrote < 0 ? 0 : wrote;
        if (v == 0) rev[np++] = '0';
        while (v > 0 && np < 15) { rev[np++] = (char)('0' + v % 10); v /= 10; }
        for (int i = 0; i < np; i++)
            num[i] = rev[np - 1 - i];
        num[np] = '\0';
        serial_write(num);
    }
    serial_write(" body bytes into /");
    serial_write(name);
    serial_write(secure
                 ? " - a page installed from https\n"
                 : " - a page installed from http\n");
}

void http_store(const uint8_t *r, int n, int body, const char *name, int secure)
{
    int blen = n - body;

    if (blen < 0)
        blen = 0;
    http_cookie_observe(r, n);

    /* De-chunk if Transfer-Encoding: chunked */
    static uint8_t dechunked[RESP_MAX];
    int dechunked_len = 0;
    if (http_is_chunked(r, body) && blen > 0) {
        const uint8_t *p = r + body;
        const uint8_t *end = p + blen;
        while (p < end) {
            /* read chunk size (hex) */
            int sz = 0;
            int hexdigits = 0;
            while (p < end && *p != '\r' && *p != '\n') {
                uint8_t c = *p++;
                if (c >= '0' && c <= '9') sz = sz * 16 + (c - '0');
                else if (c >= 'a' && c <= 'f') sz = sz * 16 + (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') sz = sz * 16 + (c - 'A' + 10);
                else break;
                hexdigits++;
            }
            if (hexdigits == 0) break;
            /* skip to end of chunk size line */
            while (p < end && *p != '\n') p++;
            if (p < end) p++; /* skip \n */
            if (sz == 0) break; /* last chunk */
            if (dechunked_len + sz > (int)sizeof(dechunked)) sz = (int)sizeof(dechunked) - dechunked_len;
            for (int i = 0; i < sz && p < end && dechunked_len < (int)sizeof(dechunked); i++) {
                dechunked[dechunked_len++] = *p++;
            }
            /* skip trailing \r\n */
            if (p < end && *p == '\r') p++;
            if (p < end && *p == '\n') p++;
        }
        blen = dechunked_len;
    }

    /* Follow redirect: if 301/302, store the Location header value instead of body */
    int status = http_status(r, n);
    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && body > 0) {
        /* find Location header */
        static const char key[] = "location:";
        int loc_start = -1, loc_end = -1;
        for (int i = 0; i + 9 < body; i++) {
            int k = 0;
            while (k < 9) {
                uint8_t c = r[i + k];
                if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
                if (c != (uint8_t)key[k]) break;
                k++;
            }
            if (k == 9) {
                int j = i + 9;
                while (j < body && (r[j] == ' ' || r[j] == '\t')) j++;
                loc_start = j;
                while (j < body && r[j] != '\r' && r[j] != '\n') j++;
                loc_end = j;
                break;
            }
        }
        if (loc_start >= 0 && loc_end > loc_start) {
            int llen = loc_end - loc_start;
            if (llen > 0 && llen < (int)sizeof(dechunked)) {
                for (int i = 0; i < llen; i++) dechunked[i] = r[loc_start + i];
                dechunked[llen] = '\0';
                blen = llen;
                dechunked_len = llen;
                if (llen < URL_MAX) {
                    for (int i = 0; i < llen; i++) redirect_to[i] = (char)r[loc_start + i];
                    redirect_to[llen] = '\0';
                    redirect_pending = 1;
                }
                serial_write(secure ? "https: redirect to " : "http: redirect to ");
                serial_write((const char *)dechunked);
                serial_write("\n");
            }
        }
    }

    int idx = tmpfs_lookup(name);
    if (idx < 0)
        idx = tmpfs_create(name);
    if (idx < 0) {
        serial_write("http: store refused the page - no slot for it\n");
        last_code = status;
        set_fail(WC_NET_STAGE_HTTP, "stockage impossible: magasin plein");
        last_code = status;
        return;
    }
    tmpfs_truncate(idx);
    const uint8_t *write_ptr = (dechunked_len > 0) ? dechunked : (r + body);
    int64_t wrote = tmpfs_write(idx, 0, write_ptr, (uint64_t)blen);
    last_code = status;
    last_bytes = (int)(wrote > 0 ? wrote : 0);
    last_stage = 0;
    last_error[0] = '\0';

    http_log_stored((int)wrote, name, secure);
}

/* Parse a Content-Length header (case-insensitive) in the response head. -1
 * when the server did not send one. A known length lets a multi-segment body
 * (video files, large pages) finish completely instead of stopping at the
 * first quiet moment between TCP segments. */
int http_content_length(const uint8_t *r, int n)
{
    static const char key[] = "content-length:";
    for (int i = 0; i + 15 < n; i++) {
        int k = 0;
        while (k < 15) {
            uint8_t c = r[i + k];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
            if (c != (uint8_t)key[k]) break;
            k++;
        }
        if (k == 15) {
            int j = i + 15;
            while (j < n && (r[j] == ' ' || r[j] == '\t')) j++;
            int v = 0, digits = 0;
            while (j < n && r[j] >= '0' && r[j] <= '9') {
                if (v < 100000000) v = v * 10 + (r[j] - '0');
                j++; digits++;
            }
            if (digits > 0) return v;
            return -1;
        }
    }
    return -1;
}

int http_visit(void)
{
    static uint8_t buf[600];

    if (hstate == H_DONE || hstate == H_FAILED || hstate == H_IDLE)
        return 1;
    if (tcp_failed()) {
        hstate = H_FAILED;
        if (!last_stage) {
            if (tcp_connected())
                set_fail(WC_NET_STAGE_HTTP, "connexion fermee avant la reponse HTTP");
            else
                set_fail(WC_NET_STAGE_TCP, "connexion TCP impossible (pas de reponse ou refus)");
        }
        return 1;
    }

    /* Take whatever arrived. The count of bytes that landed in this visit is
     * what tells the settle counter the pipe is still moving. */
    int got_data = 0;
    for (;;) {
        int n = tcp_read(buf, (int)sizeof buf);
        if (n <= 0)
            break;
        for (int i = 0; i < n && resp_len < RESP_MAX; i++)
            resp[resp_len++] = buf[i];
        got_data = 1;
    }

    if (!req_sent && tcp_connected()) {
        uint8_t req[2560];
        int rlen = build_request(req, (int)sizeof req);
        int sent = tcp_send(req, rlen);
        if (sent != rlen) {
            serial_write("http: the request did not fit the send queue\n");
            set_fail(WC_NET_STAGE_HTTP, "file d'envoi HTTP pleine");
            hstate = H_FAILED;
            return 1;
        }
        req_sent = 1;
        if (post_len > 0)
            klog("http: POST %s sent, awaiting response", url);
        else
            klog("http: GET %s sent, awaiting response", url);
        return 0;
    }

    if (!req_sent)
        return 0;

    /* Streaming: write body chunks to VFS as they arrive */
    if (got_data) {
        if (stream_body_start < 0) {
            int b = http_body_start(resp, resp_len);
            if (b >= 0) {
                stream_body_start = b;
                stream_chunked = http_is_chunked(resp, b);
                if (!stream_chunked) {
                    /* Create VFS file for streaming */
                    int idx = tmpfs_lookup(dest);
                    if (idx < 0)
                        idx = tmpfs_create(dest);
                    if (idx >= 0) {
                        tmpfs_truncate(idx);
                        stream_idx = idx;
                    }
                }
            }
        }
        if (stream_body_start >= 0 && stream_idx >= 0 && !stream_chunked) {
            int body_avail = resp_len - stream_body_start;
            if (body_avail > stream_written) {
                int new_bytes = body_avail - stream_written;
                tmpfs_write(stream_idx, (uint64_t)stream_written,
                            resp + stream_body_start + stream_written,
                            (uint64_t)new_bytes);
                stream_written += new_bytes;
            }
        }
        settled = 0;
    } else if (resp_len > 0)
        settled++;

    int status = http_status(resp, resp_len);
    int body = http_body_start(resp, resp_len);
    int clen = (body >= 0) ? http_content_length(resp, body) : -1;
    int complete = (clen >= 0 && body >= 0 && resp_len - body >= clen);
    if (status >= 100 && status < 600 && body >= 0
        && (complete || tcp_peer_closed()
            || resp_len >= RESP_MAX - 2048
            || (clen < 0 && settled >= (int)SETTLE_LIMIT))) {
        klog("http: status %d, %d bytes read - first web fetch over tcp: %s",
             status, resp_len, url);
        last_code = status;
        last_stage = 0;
        last_error[0] = '\0';
        /* If streamed (non-chunked), body already in VFS; handle cookies/redirect */
        if (stream_idx >= 0 && !stream_chunked) {
            http_cookie_observe(resp, resp_len);
            /* Final write of any remaining bytes */
            if (stream_body_start >= 0) {
                int body_avail = resp_len - stream_body_start;
                if (body_avail > stream_written) {
                    int new_bytes = body_avail - stream_written;
                    tmpfs_write(stream_idx, (uint64_t)stream_written,
                                resp + stream_body_start + stream_written,
                                (uint64_t)new_bytes);
                    stream_written += new_bytes;
                }
            }
            /* Check redirect */
            int is_redir = (status == 301 || status == 302 || status == 303 ||
                            status == 307 || status == 308);
            if (is_redir && body > 0) {
                /* Overwrite file with redirect URL */
                tmpfs_truncate(stream_idx);
                /* find Location header */
                static const char key[] = "location:";
                for (int i = 0; i + 9 < body; i++) {
                    int k = 0;
                    while (k < 9) {
                        uint8_t c = resp[i + k];
                        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
                        if (c != (uint8_t)key[k]) break;
                        k++;
                    }
                    if (k == 9) {
                        int j = i + 9;
                        while (j < body && (resp[j] == ' ' || resp[j] == '\t')) j++;
                        int ls = j;
                        while (j < body && resp[j] != '\r' && resp[j] != '\n') j++;
                        int le = j;
                        if (le > ls) {
                            char rbuf[URL_MAX];
                            int rl = le - ls;
                            if (rl >= URL_MAX) rl = URL_MAX - 1;
                            for (int x = 0; x < rl; x++) rbuf[x] = (char)resp[ls + x];
                            rbuf[rl] = '\0';
                            tmpfs_write(stream_idx, 0, rbuf, (uint64_t)rl);
                            for (int x = 0; x < rl; x++) redirect_to[x] = rbuf[x];
                            redirect_to[rl] = '\0';
                            redirect_pending = 1;
                            serial_write("http: redirect to ");
                            serial_write(rbuf);
                            serial_write("\n");
                            http_log_stored(rl, dest, 0);
                        }
                        break;
                    }
                }
            } else {
                http_log_stored((int)stream_written, dest, 0);
                last_bytes = stream_written;
            }
        } else {
            http_store(resp, resp_len, body, dest, 0);
        }
        last_code = status;
        tcp_close();
        hstate = H_DONE;
        /* reset streaming state */
        stream_idx = -1;
        stream_body_start = -1;
        stream_written = 0;
        stream_chunked = 0;
        return 1;
    }

    return 0;
}
