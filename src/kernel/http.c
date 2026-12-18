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
#include "tcp.h"
#include "tmpfs.h"
#include "log.h"
#include "serial.h"
#include "string.h"

#define HTTP_PORT     8080      /* the harness http.server on the host loopback */
#define RESP_MAX      131072    /* the whole response, headers and body         */
#define FETCH_NAME    "net/fetched"
#define SETTLE_LIMIT  16u       /* idle visits before we call a response done   */
#define URL_MAX       128
#define NAME_MAX      64

enum { H_IDLE, H_REQ, H_DONE, H_FAILED };

static int      hstate;
static uint8_t  resp[RESP_MAX];
static int      resp_len;
static int      settled;
static int      req_sent;

static char     url[URL_MAX];
static char     dest[NAME_MAX];
static char     host[64];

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

/* The one request line this client knows, built around the asked-for path. It
 * is HTTP/1.0 on purpose: the peer closes after its response, so a FIN is the
 * honest end of the body and the client does not have to guess. */
static int build_get(uint8_t *out, int cap)
{
    static const char h1[] = "GET ";
    static const char h2[] = " HTTP/1.0\r\nHost: ";
    static const char h3[] = "\r\n\r\n";
    int n = 0;

    for (unsigned i = 0; h1[i] != '\0' && n + 1 < cap; i++)
        out[n++] = (uint8_t)h1[i];
    for (unsigned i = 0; url[i] != '\0' && n + 1 < cap; i++)
        out[n++] = (uint8_t)url[i];
    for (unsigned i = 0; h2[i] != '\0' && n + 1 < cap; i++)
        out[n++] = (uint8_t)h2[i];
    for (unsigned i = 0; host[i] != '\0' && n + 1 < cap; i++)
        out[n++] = (uint8_t)host[i];
    for (unsigned i = 0; h3[i] != '\0' && n + 1 < cap; i++)
        out[n++] = (uint8_t)h3[i];
    return n;
}

static int http_port;

void http_start(const uint8_t *src_ip, const uint8_t *dst_ip,
                const uint8_t *mac, const char *h, int port,
                const char *u, const char *d)
{
    int pos = 0;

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
    hstate = H_REQ;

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
void http_store(const uint8_t *r, int n, int body, const char *name, int secure)
{
    int blen = n - body;

    if (blen < 0)
        blen = 0;

    int idx = tmpfs_lookup(name);
    if (idx < 0)
        idx = tmpfs_create(name);
    if (idx < 0) {
        serial_write("http: store refused the page - no slot for it\n");
        return;
    }
    tmpfs_truncate(idx);
    int64_t wrote = tmpfs_write(idx, 0, r + body, (uint64_t)blen);

    serial_write(secure ? "https: stored " : "http: stored ");
    {
        char num[16], rev[16];
        int np = 0, v = (int)(wrote < 0 ? 0 : wrote);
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
        uint8_t req[384];
        int rlen = build_get(req, (int)sizeof req);
        int sent = tcp_send(req, rlen);
        if (sent != rlen) {
            serial_write("http: the request did not fit the send queue\n");
            hstate = H_FAILED;
            return 1;
        }
        req_sent = 1;
        klog("http: GET %s sent, awaiting response", url);
        return 0;
    }

    if (!req_sent)
        return 0;

    if (got_data)
        settled = 0;
    else if (resp_len > 0)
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
        http_store(resp, resp_len, body, dest, 0);
        tcp_close();
        hstate = H_DONE;
        return 1;
    }

    return 0;
}
