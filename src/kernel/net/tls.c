/* WindClone — TLS client for the browser's https:// side.
 *
 * Since 0.1.641 the handshake, record layer, cipher suites and X.509 chain
 * validation are BearSSL (MIT, vendor/bearssl/): the engine drives
 * ECDHE_RSA/ECDSA with AES-GCM/CBC/ChaCha20, RSA/ECDSA signatures, and
 * br_x509_minimal validates signatures, dates, CA flags and the server name
 * against the 15 trust anchors derived from root_store[] (bearssl_roots.c).
 * The old hand-written TLS 1.2 client is gone. This file only glues the
 * engine to the kernel TCP socket, the HTTP/cookie streaming logic, and
 * snoops the plaintext ServerHello/Certificate messages for log and display
 * (CN, issuer, expiry) without using them for any security decision.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "tls.h"
#include "wcabi.h"
#include "root_store.h"
#include "tcp.h"
#include "http.h"
#include "tmpfs.h"
#include "rand.h"
#include "rtc.h"
#include "serial.h"
#include "log.h"
#include "string.h"
#include "bearssl.h"

#define TLS_PORT     8443
#define APP_MAX      8454144    /* decrypted response (8 MiB+ scripts/pages) */

extern const br_x509_trust_anchor br_ssl_trust_anchors[];
extern const size_t br_ssl_trust_anchors_num;

enum { TLS_IDLE, TLS_CONNECT, TLS_HELLO, TLS_APP, TLS_DONE, TLS_FAIL };

static int      tstate;
static int      tls_cipher;
static int      last_fail_stage;
static char     last_error[96];
static int      get_sent, peer_closed, eng_started, cert_valid, cert_seen;
static int      have_summary, srvhello_logged, cert_logged;

static uint8_t  app[APP_MAX];
static int      app_len;

/* Streaming state (unchanged from the previous client). */
static int      tls_stream_idx = -1;
static int      tls_stream_body_start = -1;
static int      tls_stream_written = 0;
static int      tls_stream_chunked = 0;

static char     url[2048];
static char     dest[64];
static char     host[64];
static char     post_body[4096];
static int      post_len;
static uint64_t range_lo, range_hi;
static char     req_method[8];
static int      resume_mode;

static char     cert_cn[48];
static char     cert_issuer[48];
static char     cert_until[12];
static char     cert_reject[128];
static char     summary[192];

static int      tls_port;
static int      tls_proxy_port;
static int      connect_sent, connect_rx_len;
static char     connect_rx[384];

void tls_set_proxy(int port) { tls_proxy_port = port > 0 ? port : 0; }

static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];

/* Lot 16 : -k ignore le refus de la chaine. Le moteur minimal reste celui qui
 * decode le certificat et rend la cle publique (BearSSL en a besoin pour
 * verifier la signature du handshake) ; seule la reponse de end_chain() est
 * forcee a 0. */
static int tls_insecure;
void tls_set_insecure(int on) { tls_insecure = on ? 1 : 0; }

struct tls_accept_ctx {
    const br_x509_class *vtable;
    br_x509_minimal_context min;
};
static struct tls_accept_ctx acc;

static struct tls_accept_ctx *acc_of(const br_x509_class **ctx)
{
    return (struct tls_accept_ctx *)(void *)ctx;
}

static void acc_start_chain(const br_x509_class **ctx, const char *server_name)
{
    struct tls_accept_ctx *c = acc_of(ctx);
    c->min.vtable->start_chain((const br_x509_class **)&c->min.vtable, server_name);
}

static void acc_start_cert(const br_x509_class **ctx, uint32_t length)
{
    struct tls_accept_ctx *c = acc_of(ctx);
    c->min.vtable->start_cert((const br_x509_class **)&c->min.vtable, length);
}

static void acc_append(const br_x509_class **ctx, const unsigned char *buf, size_t len)
{
    struct tls_accept_ctx *c = acc_of(ctx);
    c->min.vtable->append((const br_x509_class **)&c->min.vtable, buf, len);
}

static void acc_end_cert(const br_x509_class **ctx)
{
    struct tls_accept_ctx *c = acc_of(ctx);
    c->min.vtable->end_cert((const br_x509_class **)&c->min.vtable);
}

static unsigned acc_end_chain(const br_x509_class **ctx)
{
    struct tls_accept_ctx *c = acc_of(ctx);
    unsigned e = c->min.vtable->end_chain((const br_x509_class **)&c->min.vtable);
    if (e != 0) {
        /* get_pkey() rend la cle pour OK ou NOT_TRUSTED ; on normalise pour
         * que -k accepte aussi un certificat expire ou un nom d'hote absent. */
        c->min.err = BR_ERR_X509_NOT_TRUSTED;
        serial_write("tls: certificat ignore (-k)\n");
        return 0;
    }
    return 0;
}

static const br_x509_pkey *acc_get_pkey(const br_x509_class *const *ctx, unsigned *usages)
{
    const struct tls_accept_ctx *c = (const struct tls_accept_ctx *)(const void *)ctx;
    const br_x509_pkey *pk = c->min.vtable->get_pkey((const br_x509_class *const *)&c->min.vtable, usages);
    if (pk != 0 && usages != 0)
        *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return pk;
}

static const br_x509_class acc_vtable = {
    sizeof(struct tls_accept_ctx),
    acc_start_chain,
    acc_start_cert,
    acc_append,
    acc_end_cert,
    acc_end_chain,
    acc_get_pkey
};

/* TCP bytes read from the socket but not yet handed to the engine. */
static uint8_t  rx[8192];
static int      rx_off, rx_len;

/* Plaintext handshake snooping for logs only. */
#define SN_REC_MAX 16384
#define SN_HS_MAX  32768
static uint8_t  sn_hdr[5];
static int      sn_hdr_n, sn_rem, sn_skip, sn_rec_len;
static uint8_t  sn_rec[SN_REC_MAX];
static uint8_t  sn_hs[SN_HS_MAX];
static int      sn_hs_len, sn_hs_need;

int http_content_length(const uint8_t *r, int n);

static int get16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
static int get24(const uint8_t *p) { return (p[0] << 16) | (p[1] << 8) | p[2]; }

/* --- a small DER reader: display of CN/issuer/expiry only ------------- */
typedef struct { const uint8_t *p; int n; } cur;

static int der_get(cur *c, int *tag, cur *val)
{
    if (c->n < 2)
        return 0;
    int t = c->p[0];
    int l = c->p[1];
    int off = 2;
    if (l & 0x80) {
        int nb = l & 0x7f;
        if (nb < 1 || nb > 3 || c->n < 2 + nb)
            return 0;
        l = 0;
        for (int i = 0; i < nb; i++)
            l = (l << 8) | c->p[2 + i];
        off += nb;
    }
    if (l < 0 || l > c->n - off)
        return 0;
    val->p = c->p + off;
    val->n = l;
    c->p += off + l;
    c->n -= off + l;
    *tag = t;
    return 1;
}

static int der_name_cn(cur name, char *outbuf, int cap)
{
    cur rdn;
    int tag;
    while (der_get(&name, &tag, &rdn)) {
        cur set;
        if (tag != 0x31)
            continue;
        set = rdn;
        while (der_get(&set, &tag, &rdn)) {
            cur atv, oid, val;
            int t;
            if (tag != 0x30)
                continue;
            atv = rdn;
            if (!der_get(&atv, &t, &oid) || t != 0x06)
                continue;
            if (!der_get(&atv, &t, &val))
                continue;
            if (oid.n == 3 && oid.p[0] == 0x55 && oid.p[1] == 0x04
                && oid.p[2] == 0x03) {
                int n = val.n < cap - 1 ? val.n : cap - 1;
                memcpy(outbuf, val.p, (size_t)n);
                outbuf[n] = '\0';
                return 1;
            }
        }
    }
    return 0;
}

static void fmt_time(const cur *v, char *outbuf, int cap)
{
    int y, mo, d;
    if (cap < 11)
        return;
    if (v->n >= 13 && v->p[0] != '\0' && v->p[2] >= '0' && v->p[2] <= '9') {
        if (v->n >= 15 && v->p[4] == '0' && v->p[5] == '0') {
            y = (v->p[0] - '0') * 1000 + (v->p[1] - '0') * 100
                + (v->p[2] - '0') * 10 + (v->p[3] - '0');
            mo = (v->p[4] - '0') * 10 + (v->p[5] - '0');
            d  = (v->p[6] - '0') * 10 + (v->p[7] - '0');
        } else {
            int yy = (v->p[0] - '0') * 10 + (v->p[1] - '0');
            y = yy >= 50 ? 1900 + yy : 2000 + yy;
            mo = (v->p[2] - '0') * 10 + (v->p[3] - '0');
            d  = (v->p[4] - '0') * 10 + (v->p[5] - '0');
        }
    } else {
        return;
    }
    outbuf[0] = (char)('0' + y / 1000);
    outbuf[1] = (char)('0' + (y / 100) % 10);
    outbuf[2] = (char)('0' + (y / 10) % 10);
    outbuf[3] = (char)('0' + y % 10);
    outbuf[4] = '-';
    outbuf[5] = (char)('0' + mo / 10);
    outbuf[6] = (char)('0' + mo % 10);
    outbuf[7] = '-';
    outbuf[8] = (char)('0' + d / 10);
    outbuf[9] = (char)('0' + d % 10);
    outbuf[10] = '\0';
}

static int parse_certificate(const uint8_t *der, int derlen)
{
    cur top, seq, tbs, f, issuer, subject, validity;
    int tag = 0;

    top.p = der;
    top.n = derlen;
    if (!der_get(&top, &tag, &seq) || tag != 0x30)
        return 0;
    if (!der_get(&seq, &tag, &tbs) || tag != 0x30)
        return 0;
    {
        cur save = tbs;
        if (!der_get(&save, &tag, &f) || tag == 0xA0)
            tbs = save;
    }
    if (!der_get(&tbs, &tag, &f) || tag != 0x02)  return 0;
    if (!der_get(&tbs, &tag, &f) || tag != 0x30)  return 0;
    if (!der_get(&tbs, &tag, &issuer) || tag != 0x30)   return 0;
    if (!der_get(&tbs, &tag, &validity) || tag != 0x30) return 0;
    if (!der_get(&tbs, &tag, &subject) || tag != 0x30)  return 0;

    cert_cn[0] = '\0';
    cert_issuer[0] = '\0';
    cert_until[0] = '\0';
    der_name_cn(subject, cert_cn, (int)sizeof cert_cn);
    der_name_cn(issuer, cert_issuer, (int)sizeof cert_issuer);
    {
        cur nb, na;
        int t2;
        if (der_get(&validity, &t2, &nb) && t2 == 0x17 && der_get(&validity, &t2, &na))
            fmt_time(&na, cert_until, (int)sizeof cert_until);
        else if (t2 == 0x18 && der_get(&validity, &t2, &na))
            fmt_time(&na, cert_until, (int)sizeof cert_until);
    }
    cert_seen = 1;
    return 1;
}

/* Plaintext handshake messages: ServerHello and Certificate, for the log. */
static void handshake_message(int type, const uint8_t *b, int n)
{
    if (type == 2 && n >= 38 && !srvhello_logged) {
        int sid = b[34];
        if (35 + sid + 3 <= n) {
            tls_cipher = get16(b + 35 + sid);
            static const char hex[] = "0123456789abcdef";
            char cs[7] = { '0', 'x', hex[(tls_cipher >> 12) & 15], hex[(tls_cipher >> 8) & 15],
                           hex[(tls_cipher >> 4) & 15], hex[tls_cipher & 15], 0 };
            klog("tls: server hello - cipher 0x%s, TLS 1.2", cs + 2);
            srvhello_logged = 1;
        }
    } else if (type == 11 && n >= 6 && !cert_logged) {
        int list = get24(b);
        if (list >= 3 && 3 + 3 <= n) {
            int clen = get24(b + 3);
            if (clen > 0 && 6 + clen <= n) {
                if (parse_certificate(b + 6, clen)) {
                    klog("tls: certificate CN=%s issuer CN=%s valid to %s",
                         cert_cn[0] ? cert_cn : "?", cert_issuer[0] ? cert_issuer : "?",
                         cert_until[0] ? cert_until : "?");
                    cert_logged = 1;
                }
            }
        }
    }
}

static void sn_handshake_bytes(const uint8_t *p, int n)
{
    while (n > 0) {
        int need = sn_hs_len < 4 ? 4 : sn_hs_need;
        if (sn_hs_len < need) {
            int k = need - sn_hs_len;
            if (k > n) k = n;
            if (sn_hs_len + k > SN_HS_MAX) { sn_hs_len = sn_hs_need = 0; return; }
            memcpy(sn_hs + sn_hs_len, p, (size_t)k);
            sn_hs_len += k;
            p += k;
            n -= k;
            if (sn_hs_len == 4 && sn_hs_need == 0) {
                sn_hs_need = 4 + get24(sn_hs + 1);
                if (sn_hs_need > SN_HS_MAX) { sn_hs_len = sn_hs_need = 0; return; }
            }
        }
        if (sn_hs_len >= 4 && sn_hs_len == sn_hs_need) {
            handshake_message(sn_hs[0], sn_hs + 4, sn_hs_need - 4);
            sn_hs_len = sn_hs_need = 0;
        }
    }
}

static void snoop_feed(const uint8_t *p, int n)
{
    int i = 0;
    while (i < n) {
        if (sn_hdr_n < 5) {
            sn_hdr[sn_hdr_n++] = p[i++];
            if (sn_hdr_n == 5) {
                int type = sn_hdr[0];
                sn_rem = get16(sn_hdr + 3);
                sn_rec_len = 0;
                sn_skip = !(type == 22 && sn_rem > 0 && sn_rem <= SN_REC_MAX);
                if (sn_skip) {
                    sn_rem = 0;
                    sn_hdr_n = 0;
                }
            }
            continue;
        }
        int k = n - i;
        if (k > sn_rem) k = sn_rem;
        memcpy(sn_rec + sn_rec_len, p + i, (size_t)k);
        sn_rec_len += k;
        sn_rem -= k;
        i += k;
        if (sn_rem == 0) {
            sn_handshake_bytes(sn_rec, sn_rec_len);
            sn_hdr_n = 0;
            sn_rec_len = 0;
        }
    }
}

/* --- request builder (kept from the previous client) ------------------- */
static int build_request(uint8_t *b, int cap)
{
    int n = 0;
    const char *m = req_method[0] != '\0' ? req_method :
                    (post_len > 0 ? "POST" : "GET");
    while (*m && n + 1 < cap) b[n++] = (uint8_t)*m++;
    if (n + 1 < cap) b[n++] = ' ';
    for (int i = 0; url[i] != '\0' && n + 1 < cap; i++)
        b[n++] = (uint8_t)url[i];
    static const char h2[] = " HTTP/1.1\r\nHost: ";
    for (int i = 0; h2[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)h2[i];
    for (int i = 0; host[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)host[i];
    static const char hua[] = "\r\nUser-Agent: WindClone\r\nAccept: application/json, text/plain, */*";
    if (!http_has_extra_header("User-Agent:"))
        for (int i = 0; hua[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hua[i];
    else {
        static const char hacc0[] = "\r\nAccept: application/json, text/plain, */*";
        for (int i = 0; hacc0[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hacc0[i];
    }
    static const char hacc[] = "\r\nAccept-Encoding: gzip, deflate";
    for (int i = 0; hacc[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hacc[i];
    static const char hconn[] = "\r\nConnection: close";
    for (int i = 0; hconn[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hconn[i];
    if (range_hi > range_lo || range_lo > 0) {
        static const char hr[] = "\r\nRange: bytes=";
        for (int i = 0; hr[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hr[i];
        char rev[24]; int rp;
        rp = 0; uint64_t lo = range_lo;
        if (lo == 0) rev[rp++] = '0';
        while (lo > 0) { rev[rp++] = (char)('0' + lo % 10); lo /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
        if (n + 1 < cap) b[n++] = '-';
        if (range_hi > range_lo) {
            rp = 0; uint64_t hi = range_hi;
            if (hi == 0) rev[rp++] = '0';
            while (hi > 0) { rev[rp++] = (char)('0' + hi % 10); hi /= 10; }
            for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
        }
    }
    static const char hct_form[] = "\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    static const char hct_json[] = "\r\nContent-Type: application/json\r\nContent-Length: ";
    const char *hct = (post_len > 0 && post_body[0] == '{') ? hct_json : hct_form;
    if (post_len > 0) {
        if (!http_has_extra_header("Content-Type:"))
            for (int i = 0; hct[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hct[i];
        else {
            static const char hcl[] = "\r\nContent-Length: ";
            for (int i = 0; hcl[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hcl[i];
        }
        char rev[12]; int rp = 0, v = post_len;
        if (v == 0) rev[rp++] = '0';
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0 && n + 1 < cap; i--) b[n++] = (uint8_t)rev[i];
    }
    const char *ck = http_cookie_header();
    if (ck != 0 && ck[0] != '\0') {
        static const char hc[] = "\r\nCookie: ";
        for (int i = 0; hc[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)hc[i];
        for (int i = 0; ck[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)ck[i];
    }
    for (int e = 0; e < http_extra_header_count(); e++) {
        const char *eh = http_extra_header_at(e);
        if (n + 1 < cap) b[n++] = '\r';
        if (n + 1 < cap) b[n++] = '\n';
        for (int i = 0; eh[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)eh[i];
    }
    static const char h3[] = "\r\n\r\n";
    for (int i = 0; h3[i] != '\0' && n + 1 < cap; i++) b[n++] = (uint8_t)h3[i];
    if (post_len > 0)
        for (int i = 0; i < post_len && n + 1 < cap; i++) b[n++] = (uint8_t)post_body[i];
    b[n] = '\0';
    return n;
}

static int app_str(char *out, int n, int cap, const char *s)
{
    while (*s && n + 1 < cap) out[n++] = *s++;
    return n;
}

static const char *cipher_name(int c)
{
    switch (c) {
    case 0xc02f: return "AES-128-GCM";
    case 0xc030: return "AES-256-GCM";
    case 0xcca8: return "CHACHA20-POLY1305";
    case 0xcca9: return "CHACHA20-POLY1305";
    case 0xc027: return "AES-128-CBC-SHA256";
    case 0xc028: return "AES-256-CBC-SHA384";
    case 0xc009: return "ECDHE-ECDSA-AES128-CBC-SHA";
    case 0xc013: return "ECDHE-RSA-AES128-CBC-SHA";
    default: return "cipher";
    }
}

static void make_summary(void)
{
    int n = 0;
    if (have_summary)
        return;
    n = app_str(summary, n, (int)sizeof summary, "TLS 1.2 ");
    n = app_str(summary, n, (int)sizeof summary, cipher_name(tls_cipher));
    n = app_str(summary, n, (int)sizeof summary, " CN=");
    n = app_str(summary, n, (int)sizeof summary, cert_cn[0] ? cert_cn : "?");
    if (cert_valid) {
        n = app_str(summary, n, (int)sizeof summary, " - CERT VALIDE (BearSSL, ");
        char num[16]; int np = 0; unsigned v = (unsigned)br_ssl_trust_anchors_num;
        if (v == 0) num[np++] = '0';
        while (v > 0) { num[np++] = (char)('0' + v % 10); v /= 10; }
        while (np > 0 && n + 1 < (int)sizeof summary) summary[n++] = num[--np];
        n = app_str(summary, n, (int)sizeof summary, " racines)");
    } else if (tls_insecure) {
        n = app_str(summary, n, (int)sizeof summary, " - CERT IGNORE (-k)");
    } else {
        n = app_str(summary, n, (int)sizeof summary, " - CERT REJETEE");
        if (cert_reject[0]) {
            n = app_str(summary, n, (int)sizeof summary, " (");
            n = app_str(summary, n, (int)sizeof summary, cert_reject);
            n = app_str(summary, n, (int)sizeof summary, ")");
        }
    }
    summary[n] = '\0';
    have_summary = 1;
}

/* --- failure helpers --------------------------------------------------- */
static int fail_at(int stage, const char *why)
{
    int i = 0;
    last_fail_stage = stage;
    while (why[i] && i + 1 < (int)sizeof last_error) {
        last_error[i] = why[i];
        i++;
    }
    last_error[i] = '\0';
    serial_write("tls: ");
    serial_write(why);
    serial_write("\n");
    klog("tls: error stage=%s detail=%s",
         stage == WC_NET_STAGE_CERT ? "cert" :
         stage == WC_NET_STAGE_TCP ? "tcp" : "tls", why);
    tstate = TLS_FAIL;
    tcp_close();
    return -1;
}

static void fail_bearssl(unsigned err)
{
    if (err >= BR_ERR_X509_INVALID_VALUE && err <= BR_ERR_X509_NOT_TRUSTED) {
        const char *why;
        if (err == BR_ERR_X509_NOT_TRUSTED) {
            if (cert_cn[0] && cert_issuer[0] && strcmp(cert_cn, cert_issuer) == 0)
                why = "certificat auto-signe: racine absente de la table";
            else
                why = "chaine non reliee a une racine connue";
        } else if (err == BR_ERR_X509_EXPIRED) {
            why = "certificat expire ou pas encore valide";
        } else if (err == BR_ERR_X509_BAD_SERVER_NAME) {
            why = "nom d'hote absent du certificat";
        } else if (err == BR_ERR_X509_BAD_SIGNATURE) {
            why = "signature de certificat invalide";
        } else if (err == BR_ERR_X509_TIME_UNKNOWN) {
            why = "date de validation inconnue";
        } else {
            why = "chaine de certificats refusee par BearSSL";
        }
        cert_valid = 0;
        int j = 0;
        while (why[j] && j + 1 < (int)sizeof cert_reject) { cert_reject[j] = why[j]; j++; }
        cert_reject[j] = '\0';
        klog("tls: chain reject reason=%s", why);
        make_summary();
        char detail[96];
        int n = 0;
        detail[n++] = 'c';
        static const char pre[] = "ertificat rejete: ";
        for (int i = 0; pre[i] && n + 1 < (int)sizeof detail; i++) detail[n++] = pre[i];
        for (int i = 0; why[i] && n + 1 < (int)sizeof detail; i++) detail[n++] = why[i];
        detail[n] = '\0';
        fail_at(WC_NET_STAGE_CERT, detail);
        return;
    }
    cert_valid = 0;
    cert_reject[0] = '\0';
    make_summary();
    char why[64];
    int n = 0;
    static const char pre[] = "handshake TLS echoue (BearSSL ";
    for (int i = 0; pre[i] && n + 1 < (int)sizeof why; i++) why[n++] = pre[i];
    unsigned v = err, div = 100;
    while (div > v && div > 1) div /= 10;
    while (div > 0 && n + 1 < (int)sizeof why) {
        why[n++] = (char)('0' + (v / div) % 10);
        div /= 10;
    }
    why[n++] = ')';
    why[n] = '\0';
    fail_at(WC_NET_STAGE_TLS, why);
}

static void tls_log_stored(int wrote, const char *name)
{
    serial_write("https: stored ");
    char num[16], rev[16];
    int np = 0, v = wrote < 0 ? 0 : wrote;
    if (v == 0) rev[np++] = '0';
    while (v > 0 && np < 15) { rev[np++] = (char)('0' + v % 10); v /= 10; }
    for (int i = 0; i < np; i++) num[i] = rev[np - 1 - i];
    num[np] = '\0';
    serial_write(num);
    serial_write(" body bytes into /");
    serial_write(name);
    serial_write(" - a page installed from https\n");
}

void tls_start(const uint8_t *src_ip, const uint8_t *dst_ip,
               const uint8_t *gw_mac, const char *h, int port,
               const char *u, const char *d,
               const char *post, int plen,
               uint64_t range_start, uint64_t range_end,
               const char *method, int resume)
{
    int n = 0, hp = 0;
    (void)src_ip;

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
    http_store_set_resume(resume_mode ? range_start : 0);
    post_len = 0;
    if (post != 0 && plen > 0) {
        if (plen > (int)sizeof post_body) plen = (int)sizeof post_body;
        for (int i = 0; i < plen; i++) post_body[i] = post[i];
        post_len = plen;
    }
    tstate = tls_proxy_port ? TLS_CONNECT : TLS_HELLO;
    connect_sent = connect_rx_len = 0;
    last_fail_stage = 0;
    last_error[0] = '\0';
    http_reset_result();
    get_sent = peer_closed = eng_started = 0;
    tls_cipher = 0;
    srvhello_logged = cert_logged = 0;
    app_len = 0;
    rx_off = rx_len = 0;
    sn_hdr_n = sn_rem = sn_skip = sn_rec_len = 0;
    sn_hs_len = sn_hs_need = 0;
    tls_stream_idx = -1;
    tls_stream_body_start = -1;
    tls_stream_written = 0;
    tls_stream_chunked = 0;
    cert_valid = 0;
    cert_seen = 0;
    cert_reject[0] = '\0';
    have_summary = 0;
    summary[0] = '\0';
    cert_cn[0] = cert_issuer[0] = cert_until[0] = '\0';
    tls_port = port > 0 ? port : TLS_PORT;

    if (u == 0 || u[0] == '\0') u = "/";
    if (d == 0 || d[0] == '\0') d = "net/fetched";
    while (u[n] != '\0' && n + 1 < (int)sizeof url) { url[n] = u[n]; n++; }
    url[n] = '\0';
    n = 0;
    while (d[n] != '\0' && n + 1 < (int)sizeof dest) { dest[n] = d[n]; n++; }
    dest[n] = '\0';

    if (h == 0 || h[0] == '\0') {
        for (int i = 0; i < 4; i++) {
            int v = dst_ip[i];
            char dig[4], tmp[4];
            int t = 0, r = 0;
            if (v == 0) tmp[t++] = '0';
            while (v) { dig[r++] = (char)('0' + v % 10); v /= 10; }
            while (r) tmp[t++] = dig[--r];
            for (int j = 0; j < t && hp + 1 < (int)sizeof host; j++) host[hp++] = tmp[j];
            host[hp++] = (i == 3) ? '\0' : '.';
        }
        host[hp < (int)sizeof host ? hp : (int)sizeof host - 1] = '\0';
    } else {
        while (h[hp] != '\0' && hp + 1 < (int)sizeof host) {
            host[hp] = h[hp];
            hp++;
        }
        host[hp] = '\0';
    }
    http_cookie_context(host, url, 1);

    tcp_connect(src_ip, dst_ip, gw_mac, tls_proxy_port ? tls_proxy_port : tls_port);
    serial_write("tls: connecting to ");
    serial_write(host);
    serial_write(":");
    {
        char num[8]; int np = 0, v = tls_port;
        if (v == 0) num[np++] = '0';
        char rev[8]; int rp = 0;
        while (v > 0) { rev[rp++] = (char)('0' + v % 10); v /= 10; }
        for (int i = rp - 1; i >= 0; i--) num[np++] = rev[i];
        num[np] = '\0';
        serial_write(num);
    }
    serial_write(url);
    if (tls_proxy_port) {
        serial_write(" via proxy CONNECT port ");
        { char nb[8]; int np=0, v=tls_proxy_port; char rv[8]; int rp=0; if(!v) nb[np++]='0'; while(v){rv[rp++]=(char)('0'+v%10);v/=10;} while(rp) nb[np++]=rv[--rp]; nb[np++]='\0'; serial_write(nb); }
        serial_write(" - tls 1.2, BearSSL client, racines root_store\n");
    } else {
        serial_write(" - tls 1.2, BearSSL client, racines root_store\n");
    }
}

const char *tls_summary(void) { return have_summary ? summary : (const char *)0; }
const char *tls_last_error(void) { return last_error; }
int tls_last_stage(void) { return last_fail_stage; }
int tls_cert_valid(void) { return cert_valid; }
int tls_active(void) { return tstate == TLS_APP || tstate == TLS_DONE; }

static int finish_response(void)
{
    int status = http_status(app, app_len);
    int body = http_body_start(app, app_len);
    klog("https: status %d, %d bytes read - %s", status, app_len, url);
    if (tls_stream_idx >= 0 && !tls_stream_chunked && !(status >= 300 && status < 400)) {
        http_cookie_observe(app, app_len);
        if (tls_stream_body_start >= 0) {
            int ba = app_len - tls_stream_body_start;
            if (ba > tls_stream_written) {
                int nb = ba - tls_stream_written;
                tmpfs_write(tls_stream_idx, (uint64_t)tls_stream_written,
                            app + tls_stream_body_start + tls_stream_written,
                            (uint64_t)nb);
                tls_stream_written += nb;
            }
        }
        tls_log_stored((int)tls_stream_written, dest);
        http_record_result(status, tls_stream_written);
    } else {
        http_store(app, app_len, body, dest, 1);
    }
    tcp_close();
    tstate = TLS_DONE;
    tls_stream_idx = -1;
    tls_stream_body_start = -1;
    tls_stream_written = 0;
    tls_stream_chunked = 0;
    return 1;
}

static int start_engine(void)
{
    br_ssl_client_init_full(&sc, &xc, br_ssl_trust_anchors, br_ssl_trust_anchors_num);
    if (tls_insecure) {
        /* Le contexte minimal garde ses algorithmes et ses ancres ; le
         * vtable d'acceptation l'enveloppe pour -k. */
        acc.vtable = &acc_vtable;
        acc.min = xc;
        br_ssl_engine_set_x509(&sc.eng, &acc.vtable);
    }
    br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof iobuf, 1);
    uint64_t now = rtc_unix_now();
    uint32_t days = (uint32_t)(now / 86400 + 719528);
    uint32_t secs = (uint32_t)(now % 86400);
    br_x509_minimal_set_time(&xc, days, secs);
    if (tls_insecure)
        br_x509_minimal_set_time(&acc.min, days, secs);
    uint8_t seed[32];
    wc_rand_bytes(seed, (int)sizeof seed);
    br_ssl_engine_inject_entropy(&sc.eng, seed, sizeof seed);
    /* RFC 6066 forbids an IP literal in SNI, and BearSSL's minimal X.509
     * engine matches only DNS names; for an IP target the chain is still fully
     * validated (signatures, dates, CA flags, trust anchor). */
    const char *sni = host;
    int dots = 0, digits_only = 1;
    for (const char *p = host; *p; p++) {
        if (*p == '.') dots++;
        else if (*p < '0' || *p > '9') digits_only = 0;
    }
    if (digits_only && dots == 3)
        sni = 0;
    if (!br_ssl_client_reset(&sc, sni, 0)) {
        fail_bearssl(br_ssl_engine_last_error(&sc.eng));
        return -1;
    }
    eng_started = 1;
    serial_write("tls: client hello sent - BearSSL, x509 minimal, ");
    serial_write(host);
    serial_write("\n");
    klog("tls: BearSSL client hello - x509 minimal, %u racines",
         (unsigned)br_ssl_trust_anchors_num);
    return 0;
}

int tls_visit(void)
{
    if (tstate == TLS_DONE || tstate == TLS_FAIL || tstate == TLS_IDLE)
        return 1;
    if (tcp_failed()) {
        if (tstate == TLS_APP)
            fail_at(WC_NET_STAGE_HTTP, "connection closed before the HTTP response arrived");
        else if (!tcp_connected())
            fail_at(WC_NET_STAGE_TCP, "TCP connection failed before TLS handshake");
        else
            fail_at(WC_NET_STAGE_TLS, "TCP connection failed during TLS handshake");
        return 1;
    }
    if (tstate == TLS_CONNECT) {
        if (!tcp_connected())
            return 0;
        if (!connect_sent) {
            char cb[256];
            int cn = 0;
            const char *p1 = "CONNECT ";
            for (int i = 0; p1[i]; i++) cb[cn++] = p1[i];
            for (int i = 0; host[i] && cn < 180; i++) cb[cn++] = host[i];
            cb[cn++] = ':';
            { char rv[8]; int rp = 0, v = tls_port; if (!v) rv[rp++] = '0'; while (v) { rv[rp++] = (char)('0' + v % 10); v /= 10; } while (rp && cn < 200) cb[cn++] = rv[--rp]; }
            const char *p2 = " HTTP/1.1\r\nHost: ";
            for (int i = 0; p2[i]; i++) cb[cn++] = p2[i];
            for (int i = 0; host[i] && cn < 300; i++) cb[cn++] = host[i];
            cb[cn++] = ':';
            { char rv[8]; int rp = 0, v = tls_port; if (!v) rv[rp++] = '0'; while (v) { rv[rp++] = (char)('0' + v % 10); v /= 10; } while (rp && cn < 320) cb[cn++] = rv[--rp]; }
            const char *p3 = "\r\nProxy-Connection: keep-alive\r\n\r\n";
            for (int i = 0; p3[i]; i++) cb[cn++] = p3[i];
            int w = tcp_send((const uint8_t *)cb, cn);
            if (w <= 0)
                return 0;
            connect_sent = 1;
            serial_write("tls: proxy CONNECT ");
            serial_write(host);
            serial_write(":");
            { char rv[8]; int rp = 0, v = tls_port; if (!v) rv[rp++] = '0'; while (v) { rv[rp++] = (char)('0' + v % 10); v /= 10; } while (rp) serial_write((char[]){ rv[--rp], 0 }); }
            serial_write("\n");
        }
        if (peer_closed) {
            fail_at(WC_NET_STAGE_TLS, "proxy closed the connection before CONNECT reply");
            return 1;
        }
        int n = tcp_read((uint8_t *)connect_rx + connect_rx_len, (int)sizeof connect_rx - 1 - connect_rx_len);
        if (n == -2) {
            fail_at(WC_NET_STAGE_TLS, "proxy connection reset during CONNECT");
            return 1;
        }
        if (n == -1)
            peer_closed = 1;
        else if (n > 0)
            connect_rx_len += n;
        if (connect_rx_len > 0) {
            connect_rx[connect_rx_len] = '\0';
            int end = -1;
            for (int i = 0; i + 3 < connect_rx_len; i++)
                if (connect_rx[i] == '\r' && connect_rx[i+1] == '\n' && connect_rx[i+2] == '\r' && connect_rx[i+3] == '\n') { end = i; break; }
            if (end >= 0) {
                int sp = -1;
                for (int i = 0; i < end; i++) if (connect_rx[i] == ' ') { sp = i; break; }
                int code = 0;
                if (sp >= 0 && sp + 3 < end)
                    code = (connect_rx[sp+1]-'0')*100 + (connect_rx[sp+2]-'0')*10 + (connect_rx[sp+3]-'0');
                if (code != 200) {
                    fail_at(WC_NET_STAGE_TLS, code == 403 ? "proxy CONNECT refuse: 403" : "proxy CONNECT refuse");
                    return 1;
                }
                serial_write("tls: proxy CONNECT established 200\n");
                klog("tls: proxy CONNECT %s:%d -> 200", host, tls_port);
                connect_rx_len = 0;
                rx_off = rx_len = 0;
                tstate = TLS_HELLO;
                return 0;
            }
            if (connect_rx_len >= (int)sizeof connect_rx - 1) {
                fail_at(WC_NET_STAGE_TLS, "proxy CONNECT reply too large");
                return 1;
            }
        }
        return 0;
    }
    if (!eng_started) {
        if (!tcp_connected())
            return 0;
        if (start_engine() < 0)
            return 1;
    }

    int progress = 1;
    while (progress) {
        progress = 0;

        if (rx_len == 0) {
            int n = tcp_read(rx, (int)sizeof rx);
            if (n == -2) {
                fail_at(WC_NET_STAGE_TLS, "the connection was reset");
                return 1;
            }
            if (n == -1)
                peer_closed = 1;
            else if (n > 0) {
                if (!get_sent) snoop_feed(rx, n);
                rx_off = 0;
                rx_len = n;
            }
        }

        /* Feed transport bytes to the engine. */
        for (;;) {
            size_t cap = 0;
            unsigned char *b = br_ssl_engine_recvrec_buf(&sc.eng, &cap);
            if (b == 0 || cap == 0 || rx_len == 0)
                break;
            size_t k = cap < (size_t)rx_len ? cap : (size_t)rx_len;
            memcpy(b, rx + rx_off, k);
            rx_off += (int)k;
            rx_len -= (int)k;
            br_ssl_engine_recvrec_ack(&sc.eng, k);
            progress = 1;
            if (rx_len == 0) break;
        }
        if (rx_len == 0) rx_off = 0;

        /* Flush transport bytes the engine wants to send. */
        for (;;) {
            size_t cap = 0;
            unsigned char *b = br_ssl_engine_sendrec_buf(&sc.eng, &cap);
            if (b == 0 || cap == 0)
                break;
            int w = tcp_send(b, (int)cap);
            if (w <= 0)
                break;
            br_ssl_engine_sendrec_ack(&sc.eng, (size_t)w);
            progress = 1;
            if ((size_t)w < cap) break;
        }

        unsigned st = br_ssl_engine_current_state(&sc.eng);

        if ((st & (BR_SSL_SENDAPP | BR_SSL_RECVAPP)) && cert_valid == 0 &&
            xc.err == BR_ERR_X509_OK && !tls_insecure)
            cert_valid = 1;

        if ((st & BR_SSL_SENDAPP) && !get_sent) {
            uint8_t req[4608];
            int rlen = build_request(req, (int)sizeof req);
            for (int off = 0; off < rlen; ) {
                size_t cap = 0;
                unsigned char *b = br_ssl_engine_sendapp_buf(&sc.eng, &cap);
                if (b == 0 || cap == 0) break;
                int chunk = rlen - off;
                if ((size_t)chunk > cap) chunk = (int)cap;
                memcpy(b, req + off, (size_t)chunk);
                br_ssl_engine_sendapp_ack(&sc.eng, (size_t)chunk);
                off += chunk;
                br_ssl_engine_flush(&sc.eng, 0);
            }
            get_sent = 1;
            tstate = TLS_APP;
            if (xc.err == BR_ERR_X509_OK && !tls_insecure) cert_valid = 1;
            make_summary();
            klog("https: %s %s sent inside the encrypted records",
                 req_method[0] != '\0' ? req_method : "GET", url);
            progress = 1;
            continue;
        }

        if (st & BR_SSL_RECVAPP) {
            size_t cap = 0;
            unsigned char *b = br_ssl_engine_recvapp_buf(&sc.eng, &cap);
            if (b != 0 && cap > 0) {
                int k = (int)cap;
                if (app_len + k > APP_MAX) k = APP_MAX - app_len;
                if (k > 0) {
                    memcpy(app + app_len, b, (size_t)k);
                    app_len += k;
                }
                br_ssl_engine_recvapp_ack(&sc.eng, cap);
                progress = 1;
            }
        }

        if (tstate == TLS_APP) {
            int status = http_status(app, app_len);
            int body = http_body_start(app, app_len);
            int clen = body >= 0 ? http_content_length(app, body) : -1;
            int chunked = (body >= 0) && http_is_chunked(app, body);
            int complete = (clen >= 0 && body >= 0 && app_len - body >= clen)
                           || (chunked && http_chunked_complete(app, app_len));
            if (status >= 100 && status < 600 && body >= 0
                && (complete || peer_closed || app_len >= APP_MAX - 2048)) {
                return finish_response();
            }
        }

        if (st & BR_SSL_CLOSED) {
            unsigned err = br_ssl_engine_last_error(&sc.eng);
            if (err == 0 && tstate == TLS_APP) {
                int body = http_body_start(app, app_len);
                int is_head = (req_method[0] == 'H' && req_method[1] == 'E');
                if (body >= 0 && (app_len > body || is_head)) {
                    int status = http_status(app, app_len);
                    if (status >= 100 && status < 600)
                        return finish_response();
                }
                fail_at(WC_NET_STAGE_HTTP, "the peer closed before a complete response arrived");
                return 1;
            }
            if (peer_closed && tstate == TLS_APP && err == 0) {
                fail_at(WC_NET_STAGE_HTTP, "the peer closed before a complete response arrived");
                return 1;
            }
            fail_bearssl(err);
            return 1;
        }
    }

    if (peer_closed && tstate != TLS_DONE) {
        if (tstate == TLS_APP && http_status(app, app_len) == 0)
            fail_at(WC_NET_STAGE_HTTP, "the peer closed before a complete response arrived");
        else if (tstate != TLS_APP)
            fail_at(WC_NET_STAGE_TLS, "the peer closed in the middle of the handshake");
        else {
            int body = http_body_start(app, app_len);
            if (body >= 0) return finish_response();
        }
        tcp_close();
        return 1;
    }
    return 0;
}
