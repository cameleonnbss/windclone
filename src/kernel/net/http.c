/* WindClone — the HTTP/1.1 client, now a customer of the TCP stream.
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
#include "state.h"
#include "rtc.h"
#include "log.h"
#include "serial.h"
#include "string.h"
#include "inflate.h"
#include "settings.h"
#include "kmalloc.h"

#define HTTP_PORT     8080      /* the harness http.server on the host loopback */
#define RESP_MAX      8454144    /* the whole response, headers and body (8 MiB+) */
#define FETCH_NAME    "net/fetched"
#define URL_MAX       2048
#define NAME_MAX      64

enum { H_IDLE, H_REQ, H_DONE, H_FAILED };

static int      hstate;
/* 0.1.953 : reponse allouee a la premiere requete au lieu de 8 Mio de .bss. */
static uint8_t *resp;
static int      resp_len;
static int      req_sent;

/* Streaming state: write body chunks to VFS as they arrive */
static int      stream_idx = -1;       /* tmpfs slot for the streaming file */
static int      stream_body_start = -1; /* offset in resp[] where body begins */
static int      stream_written = 0;     /* body bytes already written to VFS */
static int      stream_chunked = 0;     /* 1 if response is chunked (no stream) */
static char     req_method[8];
static int      resume_mode;
static uint64_t store_resume_off;
static int      stream_base;

void http_store_set_resume(uint64_t offset)
{
    store_resume_off = offset;
}

static char     url[URL_MAX];
static char     dest[NAME_MAX];
static char     host[64];

/* Result of the last exchange, consumed by net.c for SYS_NET_STATUS. */
static int      last_code;
static int      last_bytes;
static int      last_stage;
static char     last_error[96];
static int      progress_bytes;
static int      progress_total;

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
    progress_bytes = 0;
    progress_total = 0;
}

void http_reset_progress(void) { progress_bytes = 0; progress_total = 0; }
int http_progress_bytes(void) { return progress_bytes; }
int http_progress_total(void) { return progress_total; }
void http_cancel(void)
{
    tcp_close();
    hstate = H_IDLE;
    resp_len = 0;
    req_sent = 0;
    stream_idx = -1;
    stream_body_start = -1;
    stream_written = 0;
    stream_chunked = 0;
    stream_base = 0;
    progress_bytes = 0;
    progress_total = 0;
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
static char post_body[4096];
static int post_len;
/* Lot 17 : cible absolue "http://hote:port/chemin" pour un proxy HTTP. */
static char proxy_target[2048];
static int proxy_mode;
static int http_port = 80;
void http_set_proxy_target(const char *abs)
{
    proxy_mode = 0;
    proxy_target[0] = '\0';
    if (abs == NULL || abs[0] == '\0')
        return;
    int i = 0;
    for (; abs[i] != '\0' && i < (int)sizeof proxy_target - 1; i++)
        proxy_target[i] = abs[i];
    proxy_target[i] = '\0';
    proxy_mode = 1;
}
static uint64_t range_lo, range_hi;

/* Cookie jar: full RFC-style attributes (name, value, domain, path, expiry,
 * Secure, HttpOnly) stored per domain and filtered on every request by host,
 * path and scheme. It is persisted in /Users/<user>/cookies.txt, one file per
 * user, through state_save() so the data disk keeps it across a reboot. */
#define COOKIE_MAX        12
#define COOKIE_NAME_MAX   32
#define COOKIE_VAL_MAX    96
#define COOKIE_DOMAIN_MAX 64
#define COOKIE_PATH_MAX   48
#define COOKIE_LINE_MAX   520
#define COOKIE_FILE_MAX   6144

struct cookie {
    char name[COOKIE_NAME_MAX];
    char value[COOKIE_VAL_MAX];
    char domain[COOKIE_DOMAIN_MAX];
    char path[COOKIE_PATH_MAX];
    uint64_t expires;            /* Unix seconds, 0 = session cookie */
    int secure;
    int httponly;
    int host_only;
};
static struct cookie cookies[COOKIE_MAX];
static int cookie_n;
static char cookie_header[COOKIE_MAX * (COOKIE_NAME_MAX + COOKIE_VAL_MAX + 3) + 1];
static char cookie_user[32];
static int cookie_loaded;
static char cookie_req_host[64];
static char cookie_req_path[128] = "/";
static int cookie_req_secure;

/* Lot 15 : en-tetes personnalises (curl -H) et Cookie explicite (curl -b). */
#define HTTP_EXTRA_LEN 176
static char extra_headers[HTTP_EXTRA_HEADERS_MAX][HTTP_EXTRA_LEN];
static int extra_header_n;
static char cookie_override[512];

void http_clear_extra_headers(void) { extra_header_n = 0; }

int http_add_extra_header(const char *line)
{
    if (line == NULL || line[0] == '\0' || extra_header_n >= HTTP_EXTRA_HEADERS_MAX)
        return 0;
    int n = 0;
    for (; line[n] != '\0'; n++) {
        if (line[n] == '\r' || line[n] == '\n')
            return 0;
        if (n >= HTTP_EXTRA_LEN - 1)
            return 0;
    }
    int slot = extra_header_n;
    for (int i = 0; i < extra_header_n; i++) {
        int k = 0, same = 1;
        for (; line[k] != '\0' && line[k] != ':'; k++) {
            int a = line[k], b = extra_headers[i][k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) { same = 0; break; }
        }
        if (same && line[k] == ':' && extra_headers[i][k] == ':') {
            slot = i;
            break;
        }
    }
    for (int i = 0; i < n; i++) extra_headers[slot][i] = line[i];
    extra_headers[slot][n] = '\0';
    if (slot == extra_header_n)
        extra_header_n++;
    return 1;
}

int http_extra_header_count(void) { return extra_header_n; }
const char *http_extra_header_at(int idx)
{
    if (idx < 0 || idx >= extra_header_n) return "";
    return extra_headers[idx];
}

/* 1 when a custom header already covers `name:` (case-insensitive). */
int http_has_extra_header(const char *name)
{
    int nl = 0;
    while (name[nl] != '\0') nl++;
    for (int i = 0; i < extra_header_n; i++) {
        int k = 0;
        for (; k < nl; k++) {
            int a = name[k], b = extra_headers[i][k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
        }
        if (k == nl) return 1;
    }
    return 0;
}

void http_set_cookie_override(const char *value)
{
    int n = 0;
    if (value != NULL) {
        for (; value[n] != '\0' && n < (int)sizeof cookie_override - 1; n++) {
            if (value[n] == '\r' || value[n] == '\n') break;
            cookie_override[n] = value[n];
        }
    }
    cookie_override[n] = '\0';
}

static int ck_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int ck_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (ck_lower((unsigned char)*a) != ck_lower((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}
static void ck_copy(char *dst, int cap, const char *src, int n)
{
    int i = 0;
    while (i < n && i + 1 < cap && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}
static void ck_copy_lower(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = (char)ck_lower((unsigned char)src[i]);
        i++;
    }
    dst[i] = '\0';
}
static void serial_ck_u64(uint64_t v)
{
    char rev[24]; int n = 0;
    if (v == 0) rev[n++] = '0';
    while (v > 0 && n < 23) { rev[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) {
        char b[2]; b[0] = rev[--n]; b[1] = '\0';
        serial_write(b);
    }
}

static void cookie_file_path(char *out, int cap)
{
    const char *u = tmpfs_current_user();
    int n = 0;
    const char *p = "/Users/";
    while (*p && n + 1 < cap) out[n++] = *p++;
    if (u && u[0]) {
        int i = 0;
        while (u[i] && n + 16 < cap) out[n++] = u[i++];
        const char *s = "/cookies.txt";
        while (*s && n + 1 < cap) out[n++] = *s++;
    } else {
        const char *s = "user/cookies.txt";
        while (*s && n + 1 < cap) out[n++] = *s++;
    }
    out[n] = '\0';
}

static int cookie_expired(const struct cookie *c)
{
    if (c->expires == 0) return 0;
    uint64_t now = rtc_unix_now();
    return now > 0 && c->expires <= now;
}

static void cookie_save(void)
{
    char buf[COOKIE_FILE_MAX];
    int n = 0;
    const char *ver = "# WindClone cookies v1\n";
    while (*ver && n < (int)sizeof buf - 1) buf[n++] = *ver++;
    for (int i = 0; i < cookie_n; i++) {
        struct cookie *c = &cookies[i];
        if (cookie_expired(c)) continue;
        const char *parts[8];
        char num1[24];
        parts[0] = c->name; parts[1] = c->value;
        parts[2] = c->domain; parts[3] = c->path;
        int p = 0; uint64_t v = c->expires;
        char rev[24]; int rn = 0;
        if (v == 0) rev[rn++] = '0';
        while (v > 0 && rn < 23) { rev[rn++] = (char)('0' + v % 10); v /= 10; }
        while (rn > 0 && p < 23) num1[p++] = rev[--rn];
        num1[p] = '\0';
        parts[4] = num1;
        parts[5] = c->secure ? "1" : "0";
        parts[6] = c->httponly ? "1" : "0";
        parts[7] = c->host_only ? "1" : "0";
        for (int k = 0; k < 8; k++) {
            if (k > 0 && n < (int)sizeof buf - 1) buf[n++] = '\t';
            const char *s = parts[k];
            while (*s && n < (int)sizeof buf - 2) buf[n++] = *s++;
        }
        if (n < (int)sizeof buf - 1) buf[n++] = '\n';
    }
    char path[96];
    cookie_file_path(path, (int)sizeof path);
    state_save(path, buf, n);
    serial_write("http: cookies saved ");
    serial_write(path);
    serial_write(" ");
    serial_ck_u64((uint64_t)cookie_n);
    serial_write("\n");
}

static void cookie_load(void)
{
    cookie_n = 0;
    char path[96];
    cookie_file_path(path, (int)sizeof path);
    static char buf[COOKIE_FILE_MAX];
    int got = state_load(path, buf, (int)sizeof buf);
    if (got > 0) {
        const char *p = buf;
        while (*p) {
            char line[COOKIE_LINE_MAX];
            int li = 0;
            while (*p && *p != '\n' && *p != '\r' && li < (int)sizeof line - 1)
                line[li++] = *p++;
            line[li] = '\0';
            while (*p && *p != '\n') p++;
            if (*p == '\n') p++;
            if (line[0] == '#' || line[0] == '\0') continue;
            char *f[8]; int nf = 0; int start = 0;
            for (int i = 0; ; i++) {
                if (line[i] == '\t' || line[i] == '\0') {
                    if (nf < 8) f[nf++] = &line[start];
                    if (line[i] == '\0') break;
                    line[i] = '\0';
                    start = i + 1;
                }
            }
            if (nf < 8 || f[0][0] == '\0' || f[2][0] == '\0') continue;
            if (cookie_n >= COOKIE_MAX) break;
            struct cookie *c = &cookies[cookie_n];
            ck_copy(c->name, sizeof c->name, f[0], (int)strlen(f[0]));
            ck_copy(c->value, sizeof c->value, f[1], (int)strlen(f[1]));
            ck_copy_lower(c->domain, sizeof c->domain, f[2]);
            ck_copy(c->path, sizeof c->path, f[3], (int)strlen(f[3]));
            if (c->path[0] != '/') c->path[0] = '\0';
            uint64_t ex = 0;
            for (int i = 0; f[4][i] >= '0' && f[4][i] <= '9'; i++) ex = ex * 10 + (uint64_t)(f[4][i] - '0');
            c->expires = ex;
            c->secure = f[5][0] == '1';
            c->httponly = f[6][0] == '1';
            c->host_only = f[7][0] == '1';
            if (!cookie_expired(c)) cookie_n++;
        }
    }
    cookie_loaded = 1;
    if (got > 0) {
        serial_write("http: cookies loaded ");
        serial_write(path);
        serial_write(" ");
        serial_ck_u64((uint64_t)cookie_n);
        serial_write("\n");
    }
}

static void cookie_ensure_user(void)
{
    const char *u = tmpfs_current_user();
    char cur[32]; int n = 0;
    if (u) while (u[n] && n < 31) { cur[n] = u[n]; n++; }
    cur[n] = '\0';
    if (cookie_loaded && strcmp(cur, cookie_user) == 0) return;
    int i = 0;
    while (cur[i]) { cookie_user[i] = cur[i]; i++; }
    cookie_user[i] = '\0';
    cookie_load();
}

void http_cookie_context(const char *h, const char *path, int secure)
{
    cookie_ensure_user();
    ck_copy_lower(cookie_req_host, (int)sizeof cookie_req_host, h ? h : "");
    if (path == 0 || path[0] != '/') {
        cookie_req_path[0] = '/';
        cookie_req_path[1] = '\0';
    } else {
        int i = 0;
        while (path[i] && i + 1 < (int)sizeof cookie_req_path) {
            cookie_req_path[i] = path[i];
            i++;
        }
        cookie_req_path[i] = '\0';
    }
    cookie_req_secure = secure ? 1 : 0;
}

static int cookie_domain_match(const struct cookie *c, const char *host)
{
    if (ck_ci_eq(c->domain, host)) return 1;
    if (c->host_only) return 0;
    int hl = (int)strlen(host), dl = (int)strlen(c->domain);
    if (hl <= dl || host[hl - dl - 1] != '.') return 0;
    for (int i = 0; i < dl; i++)
        if (ck_lower((unsigned char)host[hl - dl + i]) != ck_lower((unsigned char)c->domain[i]))
            return 0;
    return 1;
}

static int cookie_path_match(const struct cookie *c, const char *path)
{
    int cl = (int)strlen(c->path);
    if (cl == 0) return 1;
    if (strncmp(path, c->path, (size_t)cl) != 0) return 0;
    if (cl == 1 && c->path[0] == '/') return 1;
    return path[cl] == '\0' || path[cl] == '/' || c->path[cl - 1] == '/';
}

const char *http_cookie_header(void)
{
    cookie_ensure_user();
    cookie_header[0] = '\0';
    if (cookie_override[0] != '\0')
        return cookie_override;
    if (!settings_cookies_enabled())
        return cookie_header;
    int n = 0;
    for (int i = 0; i < cookie_n && i < COOKIE_MAX; i++) {
        struct cookie *c = &cookies[i];
        if (cookie_expired(c)) continue;
        if (!cookie_domain_match(c, cookie_req_host)) continue;
        if (!cookie_path_match(c, cookie_req_path)) continue;
        if (c->secure && !cookie_req_secure) {
            serial_write("http: cookie secure refuse en clair ");
            serial_write(c->name);
            serial_write(" domain=");
            serial_write(c->domain);
            serial_write("\n");
            continue;
        }
        if (n > 0 && n + 2 < (int)sizeof cookie_header) {
            cookie_header[n++] = ';';
            cookie_header[n++] = ' ';
        }
        const char *s = c->name;
        while (*s && n + 1 < (int)sizeof cookie_header) cookie_header[n++] = *s++;
        if (n + 1 < (int)sizeof cookie_header) cookie_header[n++] = '=';
        s = c->value;
        while (*s && n + 1 < (int)sizeof cookie_header) cookie_header[n++] = *s++;
    }
    cookie_header[n] = '\0';
    return cookie_header;
}

static int cookie_parse_int(const char **pp)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    int v = 0, any = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
    if (!any) return -1;
    *pp = p;
    return v;
}

/* Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm). */
static int64_t cookie_days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - (int)(era * 400);
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static uint64_t cookie_parse_date(const char *s)
{
    static const char *mons[] = {"jan","feb","mar","apr","may","jun",
                                 "jul","aug","sep","oct","nov","dec"};
    const char *p = s;
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int day = cookie_parse_int(&p);
    if (day < 1) return 0;
    while (*p == ' ' || *p == '\t') p++;
    int mon = 0;
    for (int i = 0; i < 12; i++) {
        if (ck_lower((unsigned char)p[0]) == mons[i][0] &&
            ck_lower((unsigned char)p[1]) == mons[i][1] &&
            ck_lower((unsigned char)p[2]) == mons[i][2]) { mon = i + 1; break; }
    }
    if (mon == 0) return 0;
    while (*p && *p != ' ' && *p != '\t') p++;
    int year = cookie_parse_int(&p);
    if (year < 100) year += (year < 70) ? 2000 : 1900;
    if (year < 1970) return 0;
    while (*p == ' ' || *p == '\t') p++;
    int hh = cookie_parse_int(&p);
    if (*p == ':') p++; else return 0;
    int mm = cookie_parse_int(&p);
    if (*p == ':') p++; else return 0;
    int ss = cookie_parse_int(&p);
    if (hh < 0 || mm < 0 || ss < 0) return 0;
    int64_t days = cookie_days_from_civil(year, mon, day);
    return (uint64_t)(days * 86400 + hh * 3600 + mm * 60 + ss);
}

/* Learn the clock from an HTTP "Date:" header (RFC 1123). Local test
 * servers on 10.0.2.2 do not move the clock: deterministic scenarios keep
 * their seeded time and only real servers on the network teach the date. */
static void http_note_date(const uint8_t *r, int hlen)
{
    if (hlen <= 0) return;
    if (host[0] == '1' && host[1] == '0' && host[2] == '.' &&
        host[3] == '0' && host[4] == '.' && host[5] == '2' &&
        host[6] == '.' && host[7] == '2' && host[8] == '\0')
        return;
    for (int i = 0; i + 5 < hlen; i++) {
        if (i > 0 && r[i - 1] != '\n' && r[i - 1] != '\r') continue;
        uint8_t c0 = r[i], c1 = r[i + 1], c2 = r[i + 2], c3 = r[i + 3];
        if ((c0 | 32) == 'd' && (c1 | 32) == 'a' && (c2 | 32) == 't' &&
            (c3 | 32) == 'e' && r[i + 4] == ':') {
            char buf[64];
            int j = i + 5, k = 0;
            while (j < hlen && k + 1 < (int)sizeof buf &&
                   r[j] != '\r' && r[j] != '\n')
                buf[k++] = (char)r[j++];
            buf[k] = '\0';
            uint64_t e = cookie_parse_date(buf);
            if (e > 0) rtc_sync_epoch(e);
            return;
        }
    }
}

static void cookie_default_path(const char *req, char *out, int cap)
{
    int last = -1;
    for (int i = 0; req[i]; i++) if (req[i] == '/') last = i;
    if (last <= 0) {
        ck_copy(out, cap, "/", 1);
        return;
    }
    int n = last;
    if (n >= cap) n = cap - 1;
    for (int i = 0; i < n; i++) out[i] = req[i];
    out[n] = '\0';
}

static void cookie_delete(struct cookie *c)
{
    int idx = (int)(c - cookies);
    if (idx < 0 || idx >= cookie_n) return;
    for (int i = idx; i + 1 < cookie_n; i++) cookies[i] = cookies[i + 1];
    cookie_n--;
}

static void cookie_store_line(const char *line_in)
{
    char line[COOKIE_LINE_MAX];
    ck_copy(line, (int)sizeof line, line_in, (int)strlen(line_in));
    char *semi = line;
    while (*semi && *semi != ';') semi++;
    char *attrs = *semi ? semi + 1 : semi;
    if (*semi) *semi = '\0';
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    char *eq = p;
    while (*eq && *eq != '=') eq++;
    if (*eq != '=') return;
    *eq = '\0';
    char *name = p;
    char *val = eq + 1;
    while (*name == ' ' || *name == '\t') name++;
    int nl = (int)strlen(name);
    while (nl > 0 && (name[nl - 1] == ' ' || name[nl - 1] == '\t')) name[--nl] = '\0';
    if (nl == 0) return;

    struct cookie c;
    memset(&c, 0, sizeof c);
    ck_copy(c.name, (int)sizeof c.name, name, nl);
    ck_copy(c.value, (int)sizeof c.value, val, (int)strlen(val));
    ck_copy_lower(c.domain, (int)sizeof c.domain, cookie_req_host);
    cookie_default_path(cookie_req_path, c.path, (int)sizeof c.path);
    c.host_only = 1;
    int max_age_given = 0, max_age = 0;
    uint64_t expires_attr = 0;

    char *a = attrs;
    while (*a) {
        char *end = a;
        while (*end && *end != ';') end++;
        char *next = *end ? end + 1 : end;
        if (*end) *end = '\0';
        while (*a == ' ' || *a == '\t') a++;
        int al = (int)strlen(a);
        while (al > 0 && (a[al - 1] == ' ' || a[al - 1] == '\t')) a[--al] = '\0';
        if (al > 0) {
            char *av = a;
            while (*av && *av != '=') av++;
            if (*av == '=') { *av = '\0'; av++; }
            else av = 0;
            if (ck_ci_eq(a, "domain") && av) {
                while (*av == ' ' || *av == '\t') av++;
                while (*av == '.') av++;
                if (*av) {
                    char dom[COOKIE_DOMAIN_MAX];
                    ck_copy_lower(dom, (int)sizeof dom, av);
                    int dl = (int)strlen(dom), hl = (int)strlen(cookie_req_host);
                    int ok = ck_ci_eq(dom, cookie_req_host);
                    if (!ok && hl > dl && cookie_req_host[hl - dl - 1] == '.' &&
                        ck_ci_eq(cookie_req_host + hl - dl, dom)) ok = 1;
                    if (ok && dl > 0 && dom[0] != '.') {
                        ck_copy(c.domain, (int)sizeof c.domain, dom, dl);
                        c.host_only = 0;
                    } else {
                        serial_write("http: cookie refused domain=");
                        serial_write(dom);
                        serial_write("\n");
                        return;
                    }
                }
            } else if (ck_ci_eq(a, "path") && av && av[0] == '/') {
                ck_copy(c.path, (int)sizeof c.path, av, (int)strlen(av));
            } else if (ck_ci_eq(a, "expires") && av) {
                uint64_t e = cookie_parse_date(av);
                if (e > 0) expires_attr = e;
            } else if (ck_ci_eq(a, "max-age") && av) {
                int sign = 1;
                while (*av == ' ' || *av == '\t') av++;
                if (*av == '-') { sign = -1; av++; }
                else if (*av == '+') av++;
                int v = 0, any = 0;
                while (*av >= '0' && *av <= '9') { v = v * 10 + (*av - '0'); av++; any = 1; }
                if (any) { max_age_given = 1; max_age = sign * v; }
            } else if (ck_ci_eq(a, "secure")) {
                c.secure = 1;
            } else if (ck_ci_eq(a, "httponly")) {
                c.httponly = 1;
            }
        }
        a = next;
    }

    uint64_t now = rtc_unix_now();
    if (max_age_given) {
        if (max_age <= 0) c.expires = 1;
        else c.expires = now + (uint64_t)max_age;
    } else if (expires_attr > 0) {
        c.expires = expires_attr;
    }

    int slot = -1;
    for (int i = 0; i < cookie_n; i++) {
        if (ck_ci_eq(cookies[i].name, c.name) &&
            ck_ci_eq(cookies[i].domain, c.domain) &&
            strcmp(cookies[i].path, c.path) == 0) { slot = i; break; }
    }
    int expired_now = (c.expires != 0 && now > 0 && c.expires <= now);
    if (expired_now) {
        if (slot >= 0) cookie_delete(&cookies[slot]);
        serial_write("http: cookie expire ");
        serial_write(c.name);
        serial_write("\n");
        cookie_save();
        return;
    }
    if (slot < 0) {
        if (cookie_n < COOKIE_MAX) slot = cookie_n++;
        else {
            for (int i = 1; i < COOKIE_MAX; i++) cookies[i - 1] = cookies[i];
            slot = COOKIE_MAX - 1;
        }
    }
    cookies[slot] = c;
    serial_write("http: cookie set ");
    serial_write(c.name);
    serial_write("=");
    serial_write(c.value);
    serial_write("\n");
    serial_write("http: cookie stored name=");
    serial_write(c.name);
    serial_write(" domain=");
    serial_write(c.domain);
    serial_write(" path=");
    serial_write(c.path);
    serial_write(" expires=");
    serial_ck_u64(c.expires);
    serial_write(" secure=");
    serial_ck_u64((uint64_t)c.secure);
    serial_write(" httponly=");
    serial_ck_u64((uint64_t)c.httponly);
    serial_write(" hostonly=");
    serial_ck_u64((uint64_t)c.host_only);
    serial_write("\n");
    cookie_save();
    klog("http: cookie set %s=%s domain=%s secure=%d httponly=%d",
         c.name, c.value, c.domain, c.secure, c.httponly);
}

void http_cookie_observe(const uint8_t *r, int n)
{
    static const char key[] = "set-cookie:";
    cookie_ensure_user();
    if (!settings_cookies_enabled()) {
        serial_write("http: cookies blocked by privacy\n");
        return;
    }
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
        char line[COOKIE_LINE_MAX];
        int v = 0;
        while (j < limit && r[j] != '\r' && r[j] != '\n' && v < (int)sizeof line - 1)
            line[v++] = (char)r[j++];
        line[v] = '\0';
        cookie_store_line(line);
        i = j;
    }
}

/* One Set-Cookie value decoded from an HTTP/2 HEADERS block. */
void http_cookie_observe_value(const char *value)
{
    cookie_ensure_user();
    if (!value || !value[0]) return;
    if (!settings_cookies_enabled()) {
        serial_write("http: cookies blocked by privacy\n");
        return;
    }
    cookie_store_line(value);
}

int http_cookie_count(void)
{
    cookie_ensure_user();
    int n = 0;
    for (int i = 0; i < cookie_n; i++)
        if (!cookie_expired(&cookies[i])) n++;
    return n;
}

int http_cookie_get(int idx, char *name, int ncap, char *domain, int dcap,
                    char *value, int vcap)
{
    cookie_ensure_user();
    if (idx < 0) return 0;
    int active = 0;
    for (int i = 0; i < cookie_n; i++) {
        if (cookie_expired(&cookies[i])) continue;
        if (active == idx) {
            if (name && ncap > 0) ck_copy(name, ncap, cookies[i].name, (int)strlen(cookies[i].name));
            if (domain && dcap > 0) ck_copy(domain, dcap, cookies[i].domain, (int)strlen(cookies[i].domain));
            if (value && vcap > 0) ck_copy(value, vcap, cookies[i].value, (int)strlen(cookies[i].value));
            return 1;
        }
        active++;
    }
    return 0;
}

int http_cookie_delete(int idx)
{
    cookie_ensure_user();
    if (idx < 0) return 0;
    int active = 0;
    for (int i = 0; i < cookie_n; i++) {
        if (cookie_expired(&cookies[i])) continue;
        if (active == idx) {
            for (int j = i; j + 1 < cookie_n; j++) cookies[j] = cookies[j + 1];
            cookie_n--;
            cookie_save();
            serial_write("http: cookie deleted ");
            serial_write(cookies[i].name[0] ? cookies[i].name : "site");
            serial_write("\n");
            return 1;
        }
        active++;
    }
    return 0;
}

int http_cookie_clear_site(const char *host)
{
    cookie_ensure_user();
    if (host == 0 || host[0] == '\0') return 0;
    char h[96];
    ck_copy_lower(h, (int)sizeof h, host);
    int removed = 0, out = 0;
    for (int i = 0; i < cookie_n; i++) {
        if (cookie_expired(&cookies[i])) continue;
        int match = cookie_domain_match(&cookies[i], h) || ck_ci_eq(cookies[i].domain, h);
        if (match) { removed++; continue; }
        if (out != i) cookies[out] = cookies[i];
        out++;
    }
    cookie_n = out;
    if (removed > 0) cookie_save();
    serial_write("http: cookies site cleared ");
    serial_write(h);
    serial_write(" ");
    serial_ck_u64((uint64_t)removed);
    serial_write("\n");
    return removed;
}

int http_cookie_clear_all(void)
{
    cookie_ensure_user();
    int had = 0;
    for (int i = 0; i < cookie_n; i++)
        if (!cookie_expired(&cookies[i])) had++;
    cookie_n = 0;
    cookie_save();
    serial_write("http: cookies cleared ");
    serial_write_dec((uint64_t)had);
    serial_write("\n");
    klog("http: cookies cleared %d", had);
    return had;
}

/* Returns 1 when a non-expired session cookie applies to `url`, and copies its
 * name into `name`. The browser uses this to show the connected state. */
int http_cookie_session(const char *url, char *name, int cap)
{
    cookie_ensure_user();
    if (url == 0) return 0;
    const char *p = url;
    int secure = 0;
    if (strncmp(p, "https://", 8) == 0) { secure = 1; p += 8; }
    else if (strncmp(p, "http://", 7) == 0) { p += 7; }
    char h[64]; int hn = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && hn < (int)sizeof h - 1)
        h[hn++] = *p++;
    h[hn] = '\0';
    while (*p && *p != '/' && *p != '?' && *p != '#') p++;
    char path[128];
    if (*p == '/') {
        int pn = 0;
        while (p[pn] && p[pn] != '?' && p[pn] != '#' && pn < (int)sizeof path - 1)
            path[pn] = p[pn], pn++;
        path[pn] = '\0';
    } else {
        path[0] = '/'; path[1] = '\0';
    }
    char host[64];
    ck_copy_lower(host, (int)sizeof host, h);
    for (int i = 0; i < cookie_n; i++) {
        struct cookie *c = &cookies[i];
        if (cookie_expired(c)) continue;
        if (c->secure && !secure) continue;
        if (!cookie_domain_match(c, host)) continue;
        if (!cookie_path_match(c, path)) continue;
        int is_sess = 0;
        int nlen = (int)strlen(c->name);
        for (int q = 0; q + 7 <= nlen; q++) {
            if (ck_lower((unsigned char)c->name[q]) == 's' &&
                ck_lower((unsigned char)c->name[q + 1]) == 'e' &&
                ck_lower((unsigned char)c->name[q + 2]) == 's' &&
                ck_lower((unsigned char)c->name[q + 3]) == 's' &&
                ck_lower((unsigned char)c->name[q + 4]) == 'i' &&
                ck_lower((unsigned char)c->name[q + 5]) == 'o' &&
                ck_lower((unsigned char)c->name[q + 6]) == 'n') { is_sess = 1; break; }
        }
        if (!is_sess && (ck_ci_eq(c->name, "sid") || ck_ci_eq(c->name, "auth") ||
                         ck_ci_eq(c->name, "token") || ck_ci_eq(c->name, "connecte")))
            is_sess = 1;
        if (!is_sess) continue;
        if (name && cap > 0) ck_copy(name, cap, c->name, (int)strlen(c->name));
        return 1;
    }
    return 0;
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

/* HTTP/2 response headers arrive decoded (name/value pairs). Record a 3xx
 * Location with the same hand-off http_store() uses for HTTP/1.1. */
void http_set_redirect(const char *loc, int status)
{
    if (!loc || !loc[0]) return;
    if (!(status == 301 || status == 302 || status == 303 ||
          status == 307 || status == 308)) return;
    int llen = 0;
    while (loc[llen] && llen < URL_MAX - 1) {
        redirect_to[llen] = loc[llen];
        llen++;
    }
    redirect_to[llen] = '\0';
    if (llen > 0) {
        redirect_pending = 1;
        serial_write("https: redirect to ");
        serial_write(redirect_to);
        serial_write("\n");
    }
}

static int build_request(uint8_t *out, int cap)
{
    int n = 0;
    const char *m = req_method[0] != '\0' ? req_method :
                    (post_len > 0 ? "POST" : "GET");
    while (*m && n + 1 < cap) out[n++] = (uint8_t)*m++;
    if (n + 1 < cap) out[n++] = ' ';
    const char *tgt = (proxy_mode && proxy_target[0] != '\0') ? proxy_target : url;
    for (int i = 0; tgt[i] && n + 1 < cap; i++) out[n++] = (uint8_t)tgt[i];
    static const char h2[] = " HTTP/1.1\r\nHost: ";
    for (int i = 0; h2[i] && n + 1 < cap; i++) out[n++] = (uint8_t)h2[i];
    for (int i = 0; host[i] && n + 1 < cap; i++) out[n++] = (uint8_t)host[i];
    /* Lot 17 : Host porte le port d'origine quand ce n'est pas 80 (et, via un
     * proxy, le port de l'URL absolue et non celui du proxy). */
    {
        int hport = http_port;
        if (proxy_mode && proxy_target[0] != '\0') {
            const char *q = proxy_target;
            hport = 80;
            while (q[0] != '\0' && !(q[0] == ':' && q[1] == '/' && q[2] == '/')) q++;
            if (q[0] != '\0') {
                q += 3;
                while (*q != '\0' && *q != ':' && *q != '/') q++;
                if (*q == ':') {
                    q++; int v = 0;
                    while (*q >= '0' && *q <= '9') { v = v * 10 + (*q - '0'); q++; }
                    if (v > 0) hport = v;
                }
            }
        }
        if (hport != 80 && hport > 0 && n + 5 < cap) {
            out[n++] = ':';
            char rev[8]; int rp = 0, v = hport;
            while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
            while (rp > 0 && n + 1 < cap) out[n++] = (uint8_t)rev[--rp];
        }
    }
    static const char hua[] = "\r\nUser-Agent: WindClone\r\nAccept: application/json, text/plain, */*";
    if (!http_has_extra_header("User-Agent:"))
        for (int i = 0; hua[i] != '\0' && n + 1 < cap; i++) out[n++] = (uint8_t)hua[i];
    else {
        static const char hacc0[] = "\r\nAccept: application/json, text/plain, */*";
        for (int i = 0; hacc0[i] != '\0' && n + 1 < cap; i++) out[n++] = (uint8_t)hacc0[i];
    }
    static const char hacc[] = "\r\nAccept-Encoding: gzip, deflate";
    for (int i = 0; hacc[i] != '\0' && n + 1 < cap; i++) out[n++] = (uint8_t)hacc[i];
    static const char hconn[] = "\r\nConnection: close";
    for (int i = 0; hconn[i] != '\0' && n + 1 < cap; i++) out[n++] = (uint8_t)hconn[i];
    if (range_hi > range_lo || range_lo > 0) {
        static const char hr[] = "\r\nRange: bytes=";
        for (int i = 0; hr[i] && n + 1 < cap; i++) out[n++] = (uint8_t)hr[i];
        char rev[24]; int rp;
        rp = 0; uint64_t lo = range_lo;
        if (lo == 0) rev[rp++] = '0';
        while (lo > 0) { rev[rp++] = (char)('0' + lo % 10); lo /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) out[n++] = (uint8_t)rev[i];
        if (n + 1 < cap) out[n++] = '-';
        if (range_hi > range_lo) {
            rp = 0; uint64_t hi = range_hi;
            if (hi == 0) rev[rp++] = '0';
            while (hi > 0) { rev[rp++] = (char)('0' + hi % 10); hi /= 10; }
            for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) out[n++] = (uint8_t)rev[i];
        }
    }
    static const char hct_form[] = "\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    static const char hct_json[] = "\r\nContent-Type: application/json\r\nContent-Length: ";
    const char *hct = (post_len > 0 && post_body[0] == '{') ? hct_json : hct_form;
    if (post_len > 0) {
        if (!http_has_extra_header("Content-Type:"))
            for (int i = 0; hct[i] && n + 1 < cap; i++) out[n++] = (uint8_t)hct[i];
        else {
            static const char hcl[] = "\r\nContent-Length: ";
            for (int i = 0; hcl[i] && n + 1 < cap; i++) out[n++] = (uint8_t)hcl[i];
        }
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
    for (int e = 0; e < http_extra_header_count(); e++) {
        const char *eh = http_extra_header_at(e);
        if (n + 1 < cap) out[n++] = '\r';
        if (n + 1 < cap) out[n++] = '\n';
        for (int i = 0; eh[i] != '\0' && n + 1 < cap; i++) out[n++] = (uint8_t)eh[i];
    }
    static const char h3[] = "\r\n\r\n";
    for (int i = 0; h3[i] && n + 1 < cap; i++) out[n++] = (uint8_t)h3[i];
    if (post_len > 0)
        for (int i = 0; i < post_len && n + 1 < cap; i++) out[n++] = (uint8_t)post_body[i];
    return n;
}


void http_start(const uint8_t *src_ip, const uint8_t *dst_ip,
                const uint8_t *mac, const char *h, int port,
                const char *u, const char *d,
                const char *post, int plen,
                uint64_t range_start, uint64_t range_end,
                const char *method, int resume)
{
    int pos = 0;

    range_lo = range_start;
    range_hi = range_end;
    {
        const char *m = (method != NULL && method[0] != '\0') ? method :
                        (plen > 0 ? "POST" : "GET");
        int mi = 0;
        for (; m[mi] != '\0' && mi < 7; mi++) req_method[mi] = m[mi];
        req_method[mi] = '\0';
    }
    resume_mode = resume && range_start > 0;
    store_resume_off = resume_mode ? range_start : 0;
    stream_base = 0;
    post_len = 0;
    if (post != 0 && plen > 0) {
        if (plen > (int)sizeof post_body) plen = (int)sizeof post_body;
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
    http_cookie_context(host, url, 0);

    resp_len = 0;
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

/* Walk the chunk-size lines and body bytes from `body` to the end of `r`.
 * A response with Transfer-Encoding: chunked is complete only once the
 * zero-size terminating chunk arrives; an idle tick is not an end marker. */
int http_chunked_complete(const uint8_t *r, int n)
{
    int body = http_body_start(r, n);
    if (body < 0 || !http_is_chunked(r, body))
        return 0;
    const uint8_t *p = r + body;
    const uint8_t *end = r + n;
    while (p < end) {
        int sz = 0, digits = 0;
        while (p < end && *p != '\r' && *p != '\n') {
            uint8_t c = *p++;
            if (c == ';') {
                while (p < end && *p != '\r' && *p != '\n') p++;
                break;
            }
            if (c >= '0' && c <= '9') sz = sz * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') sz = sz * 16 + (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') sz = sz * 16 + (c - 'A' + 10);
            else return 0;
            digits++;
        }
        if (digits == 0 || p >= end)
            return 0;
        if (*p == '\r') {
            p++;
            if (p >= end)
                return 0;
        }
        if (*p != '\n')
            return 0;
        p++;
        if (sz == 0)
            return 1;
        if (p + sz > end)
            return 0;
        p += sz;
        if (p < end && *p == '\r') p++;
        if (p < end && *p == '\n') p++;
    }
    return 0;
}

int http_content_encoding(const uint8_t *r, int body)
{
    static const char key[] = "content-encoding:";
    for (int i = 0; i + 17 < body; i++) {
        int k = 0;
        while (k < 17) {
            uint8_t c = r[i + k];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
            if (c != (uint8_t)key[k]) break;
            k++;
        }
        if (k == 17) {
            int j = i + 17;
            while (j < body && (r[j] == ' ' || r[j] == '\t')) j++;
            if (j + 4 <= body &&
                (r[j] | 32) == 'g' && (r[j + 1] | 32) == 'z' &&
                (r[j + 2] | 32) == 'i' && (r[j + 3] | 32) == 'p')
                return 1;
            if (j + 7 <= body &&
                (r[j] | 32) == 'd' && (r[j + 1] | 32) == 'e' &&
                (r[j + 2] | 32) == 'f' && (r[j + 3] | 32) == 'l' &&
                (r[j + 4] | 32) == 'a' && (r[j + 5] | 32) == 't' &&
                (r[j + 6] | 32) == 'e')
                return 2;
            return 0;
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

static void write_dec_log(int is_gzip, int before, int after)
{
    static const char *pfx[2] = { "http: decoded deflate ", "http: decoded gzip " };
    serial_write(pfx[is_gzip ? 1 : 0]);
    char nb[32]; int np = 0, v = before;
    char rev[24]; int rp = 0;
    if (v == 0) rev[rp++] = '0';
    while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
    for (int i = rp - 1; i >= 0; i--) nb[np++] = rev[i];
    nb[np++] = ' '; nb[np++] = '-'; nb[np++] = '>'; nb[np++] = ' ';
    int q = 0; v = after; char rv[24];
    if (v == 0) rv[q++] = '0';
    while (v > 0) { rv[q++] = (char)('0' + v % 10); v /= 10; }
    for (int i = q - 1; i >= 0; i--) nb[np++] = rv[i];
    nb[np++] = ' '; nb[np++] = 'b'; nb[np++] = 'y'; nb[np++] = 't'; nb[np++] = 'e'; nb[np++] = 's';
    nb[np++] = '\n';
    /* serial_write takes NUL-terminated strings; terminate and send */
    nb[np < (int)sizeof nb ? np : (int)sizeof nb - 1] = '\0';
    serial_write(nb);
}

void http_store(const uint8_t *r, int n, int body, const char *name, int secure)
{
    int blen = n - body;
    if (body > 0) http_note_date(r, body < n ? body : n);

    if (blen < 0)
        blen = 0;
    http_cookie_observe(r, n);

    /* De-chunk if Transfer-Encoding: chunked (tampon paresseux, 0.1.953) */
    static uint8_t *dechunked;
    if (dechunked == NULL)
        dechunked = (uint8_t *)kmalloc(RESP_MAX);
    int dechunked_len = 0;
    if (dechunked != NULL && http_is_chunked(r, body) && blen > 0) {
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
            if (dechunked_len + sz > RESP_MAX) sz = RESP_MAX - dechunked_len;
            for (int i = 0; i < sz && p < end && dechunked_len < RESP_MAX; i++) {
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
            if (dechunked != NULL && llen > 0 && llen < RESP_MAX) {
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

    const uint8_t *write_ptr = (dechunked_len > 0) ? dechunked : (r + body);
    int enc = http_content_encoding(r, body);
    if (enc && blen > 0) {
        static uint8_t *decoded;
        if (decoded == NULL)
            decoded = (uint8_t *)kmalloc(RESP_MAX);
        int dlen = 0;
        if (decoded != NULL &&
            inflate_decode(write_ptr, blen, enc, decoded, RESP_MAX,
                           &dlen) == 0) {
            write_dec_log(enc == 1 ? 1 : 0, blen, dlen);
            write_ptr = decoded;
            blen = dlen;
        } else {
            serial_write("http: decompression failed - raw body kept\n");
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
    int append_resume = (status == 206 && store_resume_off > 0);
    int64_t wrote;
    if (append_resume) {
        wrote = tmpfs_write(idx, store_resume_off, write_ptr, (uint64_t)blen);
        last_code = status;
        last_bytes = (int)(store_resume_off + (wrote > 0 ? (uint64_t)wrote : 0));
    } else {
        tmpfs_truncate(idx);
        wrote = tmpfs_write(idx, 0, write_ptr, (uint64_t)blen);
        last_code = status;
        last_bytes = (int)(wrote > 0 ? wrote : 0);
    }
    last_stage = 0;
    last_error[0] = '\0';

    http_log_stored(last_bytes, name, secure);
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
    if (resp == NULL) {
        resp = (uint8_t *)kmalloc(RESP_MAX);
        if (resp == NULL) {
            set_fail(WC_NET_STAGE_HTTP, "memoire insuffisante pour la reponse HTTP");
            hstate = H_FAILED;
            tcp_close();
            return 1;
        }
    }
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
        uint8_t req[4608];
        int rlen = build_request(req, (int)sizeof req);
        int sent = tcp_send(req, rlen);
        if (sent != rlen) {
            serial_write("http: the request did not fit the send queue\n");
            set_fail(WC_NET_STAGE_HTTP, "file d'envoi HTTP pleine");
            hstate = H_FAILED;
            return 1;
        }
        req_sent = 1;
        klog("http: %s %s sent, awaiting response",
             req_method[0] != '\0' ? req_method : "GET", url);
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
                stream_chunked = http_is_chunked(resp, b) ||
                                 http_content_encoding(resp, b) != 0;
                int cl0 = http_content_length(resp, b);
                if (cl0 > 0) progress_total = cl0;
                if (!stream_chunked) {
                    /* Create VFS file for streaming */
                    int st0 = http_status(resp, resp_len);
                    int resume_append = (resume_mode && st0 == 206 && range_lo > 0);
                    int idx = tmpfs_lookup(dest);
                    if (idx < 0)
                        idx = tmpfs_create(dest);
                    if (idx >= 0) {
                        if (!resume_append) tmpfs_truncate(idx);
                        stream_idx = idx;
                        stream_written = 0;
                        stream_base = resume_append ? (int)range_lo : 0;
                    }
                }
            }
        }
        if (stream_body_start >= 0 && stream_idx >= 0 && !stream_chunked) {
            int body_avail = resp_len - stream_body_start;
            if (body_avail > stream_written) {
                int new_bytes = body_avail - stream_written;
                tmpfs_write(stream_idx, (uint64_t)(stream_base + stream_written),
                            resp + stream_body_start + stream_written,
                            (uint64_t)new_bytes);
                stream_written += new_bytes;
                progress_bytes = stream_base + stream_written;
            }
        }
    }

    int status = http_status(resp, resp_len);
    int body = http_body_start(resp, resp_len);
    int clen = (body >= 0) ? http_content_length(resp, body) : -1;
    int chunked = (body >= 0) && http_is_chunked(resp, body);
    int complete = (clen >= 0 && body >= 0 && resp_len - body >= clen)
                   || (chunked && http_chunked_complete(resp, resp_len));
    if (status >= 100 && status < 600 && body >= 0
        && (complete || tcp_peer_closed()
            || resp_len >= RESP_MAX - 2048)) {
        klog("http: status %d, %d bytes read - first web fetch over tcp: %s",
             status, resp_len, url);
        last_code = status;
        last_stage = 0;
        last_error[0] = '\0';
        /* If streamed (non-chunked), body already in VFS; handle cookies/redirect */
        if (stream_idx >= 0 && !stream_chunked) {
            if (body > 0) http_note_date(resp, body);
            http_cookie_observe(resp, resp_len);
            /* Final write of any remaining bytes */
            if (stream_body_start >= 0) {
                int body_avail = resp_len - stream_body_start;
                if (body_avail > stream_written) {
                    int new_bytes = body_avail - stream_written;
                    tmpfs_write(stream_idx, (uint64_t)(stream_base + stream_written),
                                resp + stream_body_start + stream_written,
                                (uint64_t)new_bytes);
                    stream_written += new_bytes;
                }
                progress_bytes = stream_base + stream_written;
            }
            if (clen > 0) progress_total = clen;
            /* Check redirect */
            int is_redir = (status == 301 || status == 302 || status == 303 ||
                            status == 307 || status == 308);
            if (is_redir && body > 0) {
                /* Overwrite file with redirect URL */
                tmpfs_truncate(stream_idx);
                stream_base = 0;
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
                http_log_stored(stream_base + stream_written, dest, 0);
                last_bytes = stream_base + stream_written;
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
