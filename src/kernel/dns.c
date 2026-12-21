/* WindClone — a minimal DNS client (A record, IPv4). See dns.h. */
#include <stdint.h>
#include <stddef.h>

#include "dns.h"
#include "net.h"
#include "e1000.h"
#include "timer.h"
#include "log.h"
#include "serial.h"
#include "string.h"

static const uint8_t OUR_IP[4] = { 10, 0, 2, 15 };
static const uint8_t DNS_IP[4] = { 10, 0, 2, 3 };

#define DNS_PORT 53
#define SRC_PORT 12345
#define RETRY_TICKS 50u
#define MAX_TRIES   6u

enum { DNS_IDLE, DNS_QUERY, DNS_WAIT, DNS_DONE, DNS_FAIL };

static int state = DNS_IDLE;
static char qname[128];
static uint8_t result_ip[4];
static int have_result;
static int failed;
static uint64_t last_send;
static int tries;
static uint16_t tid = 0xD35u;
static uint32_t last_ttl;

/* Small TTL cache: names are compared case-insensitively, an entry expires
 * when its TTL has elapsed since the response landed, and a lookup hit never
 * touches the network. */
#define DNS_CACHE_MAX 12
struct dns_cache_entry {
    char     name[128];
    uint8_t  ip[4];
    uint32_t ttl_secs;
    uint64_t expire_tick;
    int      used;
};
static struct dns_cache_entry cache[DNS_CACHE_MAX];
static unsigned cache_rr;

static char lower_ch(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int name_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (lower_ch(*a) != lower_ch(*b)) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static void cache_name(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src[i] && i + 1 < cap) { dst[i] = lower_ch(src[i]); i++; }
    dst[i] = '\0';
}

static int cache_lookup(const char *name, uint8_t out[4], uint32_t *ttl_left)
{
    uint64_t now = timer_ticks();
    for (int i = 0; i < DNS_CACHE_MAX; i++) {
        if (!cache[i].used) continue;
        if (!name_eq_ci(cache[i].name, name)) continue;
        if (now < cache[i].expire_tick) {
            for (int k = 0; k < 4; k++) out[k] = cache[i].ip[k];
            if (ttl_left) *ttl_left = (uint32_t)((cache[i].expire_tick - now) / 100);
            return 1;
        }
        cache[i].used = 0;
    }
    return 0;
}

static void cache_store(const char *name, const uint8_t ip[4], uint32_t ttl)
{
    if (ttl == 0) return;
    int slot = -1;
    for (int i = 0; i < DNS_CACHE_MAX; i++) {
        if (cache[i].used && name_eq_ci(cache[i].name, name)) { slot = i; break; }
    }
    if (slot < 0) {
        for (int i = 0; i < DNS_CACHE_MAX; i++)
            if (!cache[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        slot = (int)(cache_rr++ % DNS_CACHE_MAX);
    }
    cache_name(cache[slot].name, (int)sizeof cache[slot].name, name);
    for (int k = 0; k < 4; k++) cache[slot].ip[k] = ip[k];
    cache[slot].ttl_secs = ttl;
    cache[slot].expire_tick = timer_ticks() + (uint64_t)ttl * 100ULL;
    cache[slot].used = 1;
    char s[16];
    net_ip_str(ip, s);
    serial_write("dns: cache store ");
    serial_write(cache[slot].name);
    serial_write(" -> ");
    serial_write(s);
    serial_write(" ttl ");
    serial_write_dec((uint64_t)ttl);
    serial_write("s\n");
}

static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static uint16_t get16(const uint8_t *p){ return (uint16_t)(((uint16_t)p[0]<<8)|p[1]); }

static uint16_t cksum(const uint8_t *p, int n)
{
    uint32_t sum = 0;
    for (int i = 0; i + 1 < n; i += 2)
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (n & 1) sum += (uint32_t)p[n - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Encode "a.b" into DNS labels. Returns length, or -1 on bad input. */
static int encode_name(const char *name, uint8_t *out, int cap)
{
    int n = 0;
    const char *p = name;
    while (*p) {
        const char *dot = p;
        int lab = 0;
        while (*dot && *dot != '.') { dot++; lab++; }
        if (lab == 0 || lab > 63 || n + 1 + lab >= cap) return -1;
        out[n++] = (uint8_t)lab;
        for (int i = 0; i < lab; i++) out[n++] = (uint8_t)p[i];
        p = *dot ? dot + 1 : dot;
        if (*dot == '\0') break;
    }
    if (n + 1 > cap) return -1;
    out[n++] = 0;
    return n;
}

static int build_query(uint8_t *buf)
{
    int n = 0;
    /* DNS header */
    put16(buf + n, tid); n += 2;
    put16(buf + n, 0x0100); n += 2; /* standard query, RD */
    put16(buf + n, 1); n += 2;      /* QDCOUNT */
    put16(buf + n, 0); n += 2;
    put16(buf + n, 0); n += 2;
    put16(buf + n, 0); n += 2;
    int enc = encode_name(qname, buf + n, 256 - n);
    if (enc < 0) return -1;
    n += enc;
    put16(buf + n, 1); n += 2; /* type A */
    put16(buf + n, 1); n += 2; /* class IN */
    return n;
}

static int send_query(void)
{
    if (!net_card_enabled()) return 0;
    if (!net_resolved()) return 0;
    uint8_t gw_mac[6];
    net_gateway_mac(gw_mac);

    uint8_t dnsbuf[256];
    int dnlen = build_query(dnsbuf);
    if (dnlen < 0) return 0;

    int udplen = 8 + dnlen;
    int iplen = 20 + udplen;
    int framelen = 14 + iplen;
    uint8_t frame[600];
    if (framelen > (int)sizeof frame) return 0;

    /* Ethernet */
    for (int i = 0; i < 6; i++) frame[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) frame[6 + i] = 0; /* filled below */
    /* our mac */
    /* net module hides mac; use e1000_mac */
    e1000_mac(frame + 6);
    frame[12] = 0x08; frame[13] = 0x00;

    uint8_t *ip = frame + 14;
    ip[0] = 0x45; ip[1] = 0;
    put16(ip + 2, (uint16_t)iplen);
    put16(ip + 4, 0x1234); ip[6]=0; ip[7]=0;
    ip[8] = 64; ip[9] = 17;
    put16(ip + 10, 0);
    for (int i = 0; i < 4; i++) ip[12 + i] = OUR_IP[i];
    for (int i = 0; i < 4; i++) ip[16 + i] = DNS_IP[i];
    put16(ip + 10, cksum(ip, 20));

    uint8_t *udp = ip + 20;
    put16(udp + 0, SRC_PORT);
    put16(udp + 2, DNS_PORT);
    put16(udp + 4, (uint16_t)udplen);
    put16(udp + 6, 0);

    /* UDP checksum with pseudo header */
    uint8_t pseudo[12 + 8 + 256];
    int p = 0;
    for (int i = 0; i < 4; i++) pseudo[p++] = OUR_IP[i];
    for (int i = 0; i < 4; i++) pseudo[p++] = DNS_IP[i];
    pseudo[p++] = 0;
    pseudo[p++] = 17;
    put16(pseudo + p, (uint16_t)udplen); p += 2;
    for (int i = 0; i < 8; i++) pseudo[p++] = udp[i];
    for (int i = 0; i < dnlen; i++) pseudo[p++] = dnsbuf[i];
    if (p & 1) pseudo[p++] = 0;
    put16(udp + 6, cksum(pseudo, p));

    for (int i = 0; i < dnlen; i++) udp[8 + i] = dnsbuf[i];

    int r = e1000_tx(frame, framelen);
    if (r < 0) return 0;
    return 1;
}

static int skip_name(const uint8_t *p, int len, int pos)
{
    while (pos < len) {
        if (p[pos] == 0) return pos + 1;
        if ((p[pos] & 0xC0) == 0xC0) return pos + 2;
        if (p[pos] > 63) return -1;
        pos += 1 + p[pos];
    }
    return -1;
}

static int parse_response(const uint8_t *frame, int flen)
{
    if (flen < 14 + 20 + 8) return 0;
    if (frame[12] != 0x08 || frame[13] != 0x00) return 0;
    const uint8_t *ip = frame + 14;
    if ((ip[0] >> 4) != 4) return 0;
    if (ip[9] != 17) return 0;
    int ihl = (ip[0] & 0x0F) * 4;
    if (ihl < 20) return 0;
    int total = get16(ip + 2);
    if (total < ihl + 8) return 0;
    if (total > flen - 14) total = flen - 14;
    /* check dst ip is us */
    for (int i = 0; i < 4; i++) if (ip[16 + i] != OUR_IP[i]) return 0; /* src? actually ip+12 src, ip+16 dst */
    /* Wait: ip+12 = src, ip+16 = dst. We want src DNS, dst us. Fix below. */
    const uint8_t *udp = ip + ihl;
    if (get16(udp + 0) != DNS_PORT) return 0;
    if (get16(udp + 2) != SRC_PORT) return 0;
    int udplen = get16(udp + 4);
    if (udplen < 8) return 0;
    const uint8_t *dns = udp + 8;
    int dnslen = udplen - 8;
    if (dnslen < 12) return 0;

    /* verify src ip is DNS server */
    for (int i = 0; i < 4; i++) if (ip[12 + i] != DNS_IP[i]) return 0;

    uint16_t id = get16(dns + 0);
    if (id != tid) return 0;
    uint16_t flags = get16(dns + 2);
    if (!(flags & 0x8000)) return 0; /* response */
    if (flags & 0x000F) return 0;    /* rcode */
    uint16_t qd = get16(dns + 4);
    uint16_t an = get16(dns + 6);
    if (qd < 1 || an < 1) return 0;

    int pos = 12;
    /* skip questions */
    for (int q = 0; q < qd; q++) {
        pos = skip_name(dns, dnslen, pos);
        if (pos < 0 || pos + 4 > dnslen) return 0;
        pos += 4; /* type + class */
    }
    /* answers */
    for (int a = 0; a < an; a++) {
        pos = skip_name(dns, dnslen, pos);
        if (pos < 0 || pos + 10 > dnslen) return 0;
        uint16_t type = get16(dns + pos); pos += 2;
        uint16_t cls = get16(dns + pos); pos += 2;
        uint32_t rec_ttl = ((uint32_t)dns[pos] << 24) | ((uint32_t)dns[pos + 1] << 16) |
                           ((uint32_t)dns[pos + 2] << 8) | dns[pos + 3];
        pos += 4;
        uint16_t rdlen = get16(dns + pos); pos += 2;
        if (pos + rdlen > dnslen) return 0;
        if (type == 1 && cls == 1 && rdlen == 4) {
            for (int i = 0; i < 4; i++) result_ip[i] = dns[pos + i];
            have_result = 1;
            last_ttl = rec_ttl;
            return 1;
        }
        pos += rdlen;
    }
    return 0;
}

void dns_init(void)
{
    state = DNS_IDLE;
    have_result = 0;
    failed = 0;
    tries = 0;
    last_send = 0;
    last_ttl = 0;
    cache_rr = 0;
    for (int i = 0; i < DNS_CACHE_MAX; i++) cache[i].used = 0;
}

int dns_resolve(const char *name)
{
    if (!net_card_enabled()) return 0;
    if (state != DNS_IDLE && state != DNS_DONE && state != DNS_FAIL) return 0;
    if (name == 0 || name[0] == '\0') return 0;
    int i = 0;
    while (name[i] && i < (int)sizeof qname - 1) { qname[i] = name[i]; i++; }
    qname[i] = '\0';
    have_result = 0;
    failed = 0;
    tries = 0;
    last_send = 0;
    uint8_t cached[4];
    uint32_t left = 0;
    if (cache_lookup(qname, cached, &left)) {
        char s[16];
        net_ip_str(cached, s);
        for (int k = 0; k < 4; k++) result_ip[k] = cached[k];
        have_result = 1;
        state = DNS_DONE;
        serial_write("dns: cache hit ");
        serial_write(qname);
        serial_write(" -> ");
        serial_write(s);
        serial_write(" ttl ");
        serial_write_dec((uint64_t)left);
        serial_write("s\n");
        return 1;
    }
    serial_write("dns: cache miss ");
    serial_write(qname);
    serial_write("\n");
    state = DNS_QUERY;
    tid++;
    if (tid == 0) tid = 1;
    return 1;
}

void dns_visit(void)
{
    if (state == DNS_IDLE || state == DNS_DONE || state == DNS_FAIL) return;

    if (state == DNS_QUERY) {
        if ((unsigned)tries >= MAX_TRIES) {
            state = DNS_FAIL;
            failed = 1;
            serial_write("dns: resolution failed\n");
            return;
        }
        if (last_send == 0 || timer_ticks() - last_send >= RETRY_TICKS) {
            tries++;
            if (send_query()) {
                last_send = timer_ticks();
                state = DNS_WAIT;
            } else {
                /* not ready; try later */
                last_send = timer_ticks();
            }
        }
        return;
    }

    if (state == DNS_WAIT) {
        /* receive */
        for (int drained = 0; drained < 8; drained++) {
            uint8_t buf[600];
            int n = e1000_rx(buf, (int)sizeof buf);
            if (n <= 0) break;
            if (parse_response(buf, n)) {
                state = DNS_DONE;
                char s[16];
                /* ip_str local */
                int pos = 0;
                for (int i = 0; i < 4; i++) {
                    int v = result_ip[i];
                    char dig[4]; int t=0;
                    if (v==0) dig[t++]= '0';
                    else { char tmp[4]; int tr=0; while(v){tmp[tr++]='0'+v%10; v/=10;} while(tr) dig[t++]=tmp[--tr]; }
                    dig[t]='\0';
                    for (int j=0; dig[j]; j++) s[pos++]=dig[j];
                    s[pos++] = (i==3)?'\0':'.';
                }
                serial_write("dns: resolved ");
                serial_write(qname);
                serial_write(" -> ");
                serial_write(s);
                serial_write("\n");
                cache_store(qname, result_ip, last_ttl);
                return;
            }
        }
        if (timer_ticks() - last_send >= RETRY_TICKS) {
            state = DNS_QUERY;
        }
    }
}

int dns_busy(void) { return state == DNS_QUERY || state == DNS_WAIT; }
int dns_done(void) { return state == DNS_DONE; }
int dns_failed(void) { return state == DNS_FAIL; }
const uint8_t *dns_result(void) { return have_result ? result_ip : 0; }
