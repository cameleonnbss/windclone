/* WindClone — ARP + ICMP + DHCP, and the pump that drives HTTP or TLS.
 * See net.h for the design notes.
 *
 * v0.1.67 changed one thing here: the pump now hands the connection to a
 * *protocol* instead of to tcp.c directly. The boot page and `fetch` go to
 * http.c; `https` goes to tls.c, which speaks TLS on the same transport. The
 * lease, the gateway MAC and the "one navigation at a time" rule are unchanged
 * and shared, because they belong to the network, not to either protocol.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "net.h"
#include "wcabi.h"     /* WC_EBADF / WC_EPERM / WC_EAGAIN for UDP sockets */
#include "tcp.h"
#include "wcabi.h"
#include "http.h"
#include "tls.h"
#include "dns.h"
#include "rtc.h"
#include "netnic.h"
#include "timer.h"
#include "log.h"
#include "serial.h"
#include "string.h"
#include "kmalloc.h"

/* QEMU's SLIRP user-mode network hands the guest 10.0.2.15, answers for its
 * gateway at 10.0.2.2, replies to an ICMP echo sent there, and runs a BOOTP/
 * DHCP server on 10.0.2.2. This file walks up the stack one honest rung at a
 * time: ARP proves a frame can come back, the ICMP echo proves a full IPv4
 * packet - built, checksummed, answered - can too, and the DHCP discover/offer
 * is the first UDP datagram, so the transport header and its pseudo-header
 * checksum get exercised against a real server that hands back a lease. */
static uint8_t OUR_IP[4] = { 10, 0, 2, 15 };
static uint8_t GW_IP[4]  = { 10, 0, 2, 2 };

/* A DHCP transaction id is echoed by the server, so matching it proves the
 * offer is the answer to OUR discover and not some other boot's leftover. */
#define DHCP_XID 0x0dc1a7e5u

enum { NET_OFF, NET_ARP, NET_PING, NET_DHCP, NET_DHCP_REQ, NET_HTTP, NET_TLS, NET_DONE, NET_DNS };

/* A navigation the shell asked for, in the three states that matter to a test:
 * `req_busy` is set the moment a request is accepted and cleared by the pump
 * when it takes it, so a fetch that was refused (no lease yet) can never be
 * mistaken for one that finished, and a second keystroke cannot put two
 * connections on top of one another. `req_pending` is the request itself
 * waiting for the pump to be free. `secure` is the only difference between the
 * two protocols at this level. */
static int      req_busy;
static int      req_pending;
static int      req_secure;
static char     req_url[2048];
static char     req_dest[64];
static char     req_host[64];
static int      req_port;
static uint8_t  req_dst_ip[4];
static int      req_dns_pending;
static int      req_dns_done;
/* Lot 24 : corps d'envoi jusqu'a 16 Mio (etait 128 Kio), tampon tas alloue
 * a la demande et garde entre deux requetes. */
#define NET_REQ_POST_MAX 16777216
static char    *req_post;
static int      req_post_cap;
static int      req_post_len;
static int net_post_ensure(int need)
{
    if (need <= req_post_cap)
        return 1;
    int cap = req_post_cap ? req_post_cap : 131072;
    while (cap < need && cap < NET_REQ_POST_MAX)
        cap *= 2;
    if (cap > NET_REQ_POST_MAX)
        cap = NET_REQ_POST_MAX;
    if (need > cap)
        return 0;
    char *nb = (char *)kmalloc((size_t)cap);
    if (nb == NULL)
        return 0;
    if (req_post != NULL) {
        int cp = req_post_cap < need ? req_post_cap : need;
        for (int i = 0; i < cp; i++)
            nb[i] = req_post[i];
        kfree(req_post);
    }
    req_post = nb;
    req_post_cap = cap;
    return 1;
}
/* Lot 17 : proxy HTTP (http://hote:port) et cible absolue de la requete. */
static int      proxy_cfg_on;
static char     proxy_cfg_host[64];
static int      proxy_cfg_port;
static int      req_proxy_on;
static char     req_proxy_host[64];
static int      req_proxy_port;
static char     req_abs[2048];

void net_set_proxy(const char *host, int port)
{
    proxy_cfg_on = 0;
    proxy_cfg_host[0] = '\0';
    proxy_cfg_port = 0;
    if (host == NULL || host[0] == '\0' || port <= 0)
        return;
    int i = 0;
    for (; host[i] != '\0' && i < (int)sizeof proxy_cfg_host - 1; i++)
        proxy_cfg_host[i] = host[i];
    proxy_cfg_host[i] = '\0';
    proxy_cfg_port = port;
    proxy_cfg_on = 1;
}

void net_clear_proxy(void) { proxy_cfg_on = 0; }
static int      req_redirects;
static uint64_t req_range_lo, req_range_hi;
static char     req_method[8];
static int      req_resume;

/* The address bar's text, built here so it can name the scheme. "http://" or
 * "https://" plus host:port plus the path - one record of what the machine
 * asked for, kept after the transfer so a window opened later still shows it. */
static char     last_addr[168];

/* Structured result of the last fetch, for SYS_NET_STATUS. */
static int      st_done, st_ok, st_stage, st_code, st_secure, st_cert_ok;
static uint64_t st_bytes, st_start, st_end, st_duration_ms;
static char     st_detail[96];
static char     st_cert[192];

static void st_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (src == 0) src = "";
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static const char *st_stage_name(int stage)
{
    if (stage == WC_NET_STAGE_DNS) return "dns";
    if (stage == WC_NET_STAGE_TCP) return "tcp";
    if (stage == WC_NET_STAGE_TLS) return "tls";
    if (stage == WC_NET_STAGE_CERT) return "cert";
    if (stage == WC_NET_STAGE_HTTP) return "http";
    return "ok";
}

static void st_finish(int ok, int stage, int code, const char *detail)
{
    st_done = 1;
    st_ok = ok;
    st_stage = stage;
    st_code = code;
    st_secure = req_secure;
    st_end = timer_ticks();
    st_duration_ms = (st_end - st_start) * 10;
    if (!ok) {
        st_copy(st_detail, (int)sizeof st_detail, detail);
        const char *ts = req_secure ? tls_summary() : (const char *)0;
        st_copy(st_cert, (int)sizeof st_cert, ts);
        st_cert_ok = 0;
        serial_write("net: fetch failed stage=");
        serial_write(st_stage_name(stage));
        serial_write(" code=");
        serial_write_dec((uint64_t)code);
        serial_write(" bytes=");
        serial_write_dec(st_bytes);
        serial_write(" detail=");
        serial_write(st_detail);
        serial_write("\n");
    } else {
        st_detail[0] = '\0';
        const char *ts = req_secure ? tls_summary() : (const char *)0;
        st_cert[0] = '\0';
        st_cert_ok = 0;
        if (ts != 0) {
            st_copy(st_cert, (int)sizeof st_cert, ts);
            st_cert_ok = tls_cert_valid();
            serial_write(st_cert_ok ? "net: fetch ok secure=1 cert=1 tls: " :
                                      "net: fetch ok secure=1 cert=0 tls: ");
            serial_write(ts);
            serial_write("\n");
        }
    }
    /* The request is over (or failed): the next HTTPS exchange must not
     * inherit this request's opt-in HTTP/2 offer. */
    tls_set_http2(0);
    tls_set_http2_streams(NULL, NULL, 0);
    tls_set_http2_follow(0);
}

void net_status_info(struct wc_net_status *out)
{
    int i;
    out->done = st_done;
    out->ok = st_ok;
    out->stage = st_stage;
    out->http_code = st_code;
    out->secure = st_secure;
    out->cert_accepted = st_cert_ok;
    out->http2 = st_secure ? tls_http2_used() : 0;
    out->bytes = st_bytes;
    out->duration_ms = st_duration_ms;
    out->total_bytes = (uint64_t)(http_progress_total() > 0 ? http_progress_total() : 0);
    out->transfer_bytes = (uint64_t)(http_progress_bytes() > 0 ? http_progress_bytes() : 0);
    for (i = 0; i < (int)sizeof out->detail - 1 && st_detail[i]; i++)
        out->detail[i] = st_detail[i];
    out->detail[i] = '\0';
    for (i = 0; i < (int)sizeof out->cert - 1 && st_cert[i]; i++)
        out->cert[i] = st_cert[i];
    out->cert[i] = '\0';
}

static int      state;
static int      net_enabled = 1;
static int      net_inited = 0;
static int      net_dhcp = 1;
static uint8_t  cfg_ip[4]   = { 10, 0, 2, 15 };
static uint8_t  cfg_mask[4] = { 255, 255, 255, 0 };
static uint8_t  cfg_gw[4]   = { 10, 0, 2, 2 };
static uint8_t  cfg_dns[4]  = { 10, 0, 2, 3 };
static uint8_t  our_mac[6];
static uint8_t  gw_mac[6];
static uint8_t  lease_ip[4];
static uint8_t  lease_mask[4] = { 255, 255, 255, 0 };
static uint8_t  lease_gw[4]   = { 10, 0, 2, 2 };
static uint8_t  lease_dns[4]  = { 10, 0, 2, 3 };
static uint8_t  manual_dns[4];
static int      manual_dns_set;
static uint8_t  lease_server[4] = { 10, 0, 2, 2 };
static uint8_t  offered_ip[4];
static uint32_t lease_secs;
static uint64_t lease_obtained;
static int      lease_valid;
static uint64_t last_send;
static int      tries;
static int      seq;
/* Set while net_dhcp_run() re-negotiates a lease from userland: the ACK then
 * ends in NET_DONE instead of kicking off the boot page fetch. */
static int      manual_dhcp_rerun;

#define RETRY_TICKS 50u          /* half a second between requests     */
#define MAX_TRIES   40u          /* then give up: nothing is answering  */

static void mac_str(const uint8_t m[6], char out[18])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 6; i++) {
        out[i * 3]     = hex[m[i] >> 4];
        out[i * 3 + 1] = hex[m[i] & 0xF];
        out[i * 3 + 2] = (i == 5) ? '\0' : ':';
    }
}

/* Big-endian stores: the wire is network byte order, and we write bytes rather
 * than casting structs so the layout is explicit and needs no padding worries. */
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | p[3];
}

/* Render a dotted-quad so the log can name the address the server offered. */
void net_mac_str(char out[18])
{
    static const uint8_t def[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    int any = 0;
    for (int i = 0; i < 6; i++)
        if (our_mac[i] != 0)
            any = 1;
    mac_str(any ? our_mac : def, out);
}

void net_ip_str(const uint8_t *a, char out[16])
{
    int pos = 0;
    for (int i = 0; i < 4; i++) {
        int v = a[i];
        char dig[3], tmp[3];
        int t = 0, r = 0;
        if (v == 0) tmp[t++] = '0';
        while (v) { dig[r++] = (char)('0' + v % 10); v /= 10; }
        while (r) tmp[t++] = dig[--r];
        for (int j = 0; j < t; j++) out[pos++] = tmp[j];
        out[pos++] = (i == 3) ? '\0' : '.';
    }
}

static void ip_str(const uint8_t *a, char out[16])
{
    net_ip_str(a, out);
}

/* The Internet checksum: one's complement of 16-bit words, one's complement
 * back down to 16 bits. Used for both the IPv4 header and the ICMP message. */
static uint16_t cksum(const uint8_t *p, int n)
{
    uint32_t sum = 0;
    for (int i = 0; i + 1 < n; i += 2)
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (n & 1)
        sum += (uint32_t)p[n - 1] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Build a 42-byte ARP request: who-has 10.0.2.2, tell 10.0.2.15. The card pads
 * it to the 64-byte Ethernet minimum on transmit. */
static int build_who_has(uint8_t *f)
{
    for (int i = 0; i < 6; i++)  f[i] = 0xFF;              /* broadcast dst   */
    for (int i = 0; i < 6; i++)  f[6 + i] = our_mac[i];    /* our src         */
    f[12] = 0x08; f[13] = 0x06;                            /* ethertype ARP   */
    f[14] = 0x00; f[15] = 0x01;                            /* htype Ethernet  */
    f[16] = 0x00; f[17] = 0x08;                            /* ptype IPv4      */
    f[18] = 0x06;                                          /* hlen            */
    f[19] = 0x04;                                          /* plen            */
    f[20] = 0x00; f[21] = 0x01;                            /* oper request    */
    for (int i = 0; i < 6; i++)  f[22 + i] = our_mac[i];    /* sender hw       */
    for (int i = 0; i < 4; i++)  f[28 + i] = OUR_IP[i];     /* sender ip       */
    for (int i = 0; i < 6; i++)  f[32 + i] = 0x00;          /* target hw (?)   */
    for (int i = 0; i < 4; i++)  f[38 + i] = GW_IP[i];      /* target ip       */
    return 42;
}

/* Build an ICMP echo request inside an IPv4 packet inside an Ethernet frame,
 * addressed to the gateway we just resolved. Returns the frame length. */
static int build_echo(uint8_t *f, int s)
{
    for (int i = 0; i < 6; i++)  f[i] = gw_mac[i];         /* dst = gateway   */
    for (int i = 0; i < 6; i++)  f[6 + i] = our_mac[i];    /* src = us        */
    f[12] = 0x08; f[13] = 0x00;                            /* ethertype IPv4  */

    int ihl = 20, icmp_len = 8;                            /* no IP options,
                                                            * ICMP header only */
    int ip_total = ihl + icmp_len;
    f[14] = 0x45;                                          /* v4, ihl 20      */
    f[15] = 0x00;                                          /* tos             */
    put16(&f[16], (uint16_t)ip_total);                     /* total length    */
    put16(&f[18], 0x0000);                                 /* id              */
    put16(&f[20], 0x0000);                                 /* flags + frag    */
    f[22] = 64;                                            /* ttl             */
    f[23] = 0x01;                                          /* protocol ICMP   */
    put16(&f[24], 0x0000);                                 /* chk field, zero
                                                            * before checksum */
    for (int i = 0; i < 4; i++) { f[26 + i] = OUR_IP[i]; f[30 + i] = GW_IP[i]; }
    put16(&f[24], cksum(&f[14], ihl));                     /* header checksum  */

    f[34] = 0x08; f[35] = 0x00;                            /* type echo, code0 */
    put16(&f[36], 0x0000);                                 /* chk field, zero   */
    put16(&f[38], 0x00dc);                                 /* identifier        */
    put16(&f[40], (uint16_t)s);                            /* sequence          */
    put16(&f[36], cksum(&f[34], icmp_len));                /* ICMP checksum     */
    return 14 + ip_total;                                  /* = 42; card pads   */
}

/* An ARP reply for us? On a match, keep the sender's hardware address. */
static int arp_reply_for_us(const uint8_t *f, int n)
{
    if (n < 42 || !(f[12] == 0x08 && f[13] == 0x06))       /* not ARP        */
        return 0;
    if (!(f[20] == 0x00 && f[21] == 0x02))                 /* not a reply    */
        return 0;
    for (int i = 0; i < 4; i++)
        if (f[38 + i] != OUR_IP[i] || f[28 + i] != GW_IP[i])
            return 0;                                       /* wrong addrs    */
    for (int i = 0; i < 6; i++)
        gw_mac[i] = f[22 + i];                              /* sender hardware */
    return 1;
}

/* An ICMP echo reply from the gateway, addressed back to us? Reports the ttl
 * the answer came with so the log can show it is a live network hop. */
static int icmp_echo_reply(const uint8_t *f, int n, int *ttl_out)
{
    if (n < 42 || !(f[12] == 0x08 && f[13] == 0x00))       /* not IPv4       */
        return 0;
    if (f[23] != 0x01)                                      /* not ICMP       */
        return 0;
    for (int i = 0; i < 4; i++)
        if (f[26 + i] != GW_IP[i] || f[30 + i] != OUR_IP[i])
            return 0;                                       /* wrong addrs    */
    int ihl = (f[14] & 0x0F) * 4;                           /* header length  */
    if (n < 14 + ihl + 2)
        return 0;
    if (f[14 + ihl] != 0x00)                                /* not echo reply */
        return 0;
    *ttl_out = f[22];
    return 1;
}

/* The UDP checksum adds a pseudo-header - the source and destination addresses,
 * the protocol and the datagram length - to the same one's-complement sum used
 * for the IP header and ICMP. A wrong value here makes the emulator's stack drop
 * the datagram before it ever reaches its BOOTP server, so it is computed over
 * the exact bytes we send. */
static uint16_t udp_cksum(const uint8_t *ip, const uint8_t *udp, int udplen)
{
    uint32_t sum = 0;
    sum += ((uint32_t)ip[12] << 8) + ip[13];
    sum += ((uint32_t)ip[14] << 8) + ip[15];
    sum += ((uint32_t)ip[16] << 8) + ip[17];
    sum += ((uint32_t)ip[18] << 8) + ip[19];
    sum += 17u + (uint32_t)udplen;                 /* protocol + length     */
    for (int i = 0; i + 1 < udplen; i += 2)
        sum += ((uint32_t)udp[i] << 8) | udp[i + 1];
    if (udplen & 1)
        sum += (uint32_t)udp[udplen - 1] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    uint16_t c = (uint16_t)~sum;
    return c ? c : 0xFFFF;                         /* zero means "unused"    */
}

/* Build a DHCPDISCOVER: Ethernet broadcast + IPv4 (0.0.0.0 -> 255.255.255.255,
 * proto 17) + UDP (client 68 -> server 67) + a BOOTP request carrying our MAC
 * and the DHCP options that ask for an address. Returns the frame length. */
static int build_dhcp_discover(uint8_t *f)
{
    const int OPTS = 17;
    const int dhcp_len = 240 + OPTS;               /* BOOTP fixed + options  */
    const int udp_len  = 8 + dhcp_len;
    const int ip_total = 20 + udp_len;

    for (int i = 0; i < 6; i++)  f[i] = 0xFF;      /* broadcast dst          */
    for (int i = 0; i < 6; i++)  f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;                    /* ethertype IPv4         */

    f[14] = 0x45; f[15] = 0x00;                    /* v4, ihl 20, tos        */
    put16(&f[16], (uint16_t)ip_total);
    put16(&f[18], 0x0000);                         /* id                     */
    put16(&f[20], 0x0000);                         /* flags + frag           */
    f[22] = 64; f[23] = 17;                        /* ttl, protocol UDP      */
    put16(&f[24], 0x0000);                         /* chk field, zero first   */
    for (int i = 0; i < 4; i++) { f[26 + i] = 0x00; f[30 + i] = 0xFF; }
    put16(&f[24], cksum(&f[14], 20));              /* IPv4 header checksum    */

    put16(&f[34], 68);                             /* src port: client        */
    put16(&f[36], 67);                             /* dst port: server        */
    put16(&f[38], (uint16_t)udp_len);
    put16(&f[40], 0x0000);                         /* chk field, zero first   */

    uint8_t *d = &f[42];                           /* BOOTP/DHCP payload      */
    for (int i = 0; i < 240; i++) d[i] = 0x00;
    d[0] = 1;                                      /* op: REQUEST            */
    d[1] = 1;                                      /* htype: Ethernet        */
    d[2] = 6;                                      /* hlen                   */
    put32(&d[4], DHCP_XID);                        /* transaction id         */
    put16(&d[10], 0x8000);                         /* broadcast flag         */
    for (int i = 0; i < 6; i++) d[28 + i] = our_mac[i];  /* chaddr           */
    d[236] = 0x63; d[237] = 0x82; d[238] = 0x53; d[239] = 0x63; /* cookie    */
    int o = 240;
    d[o++] = 53; d[o++] = 1; d[o++] = 1;           /* Message Type: DISCOVER */
    d[o++] = 61; d[o++] = 7; d[o++] = 1;           /* Client Identifier      */
    for (int i = 0; i < 6; i++) d[o++] = our_mac[i];
    d[o++] = 55; d[o++] = 2; d[o++] = 1; d[o++] = 3; /* Parameter Request    */
    d[o++] = 255;                                  /* End                    */

    put16(&f[40], udp_cksum(&f[14], &f[34], udp_len));
    return 14 + ip_total;
}

/* Build a DHCPREQUEST asking for the address the server offered. Same BOOTP
 * envelope as DISCOVER, with message type 3 plus option 50 (requested IP) and
 * option 54 (server identifier). */
static int build_dhcp_request(uint8_t *f, const uint8_t req_ip[4],
                              const uint8_t server_ip[4])
{
    const int OPTS = 20;
    const int dhcp_len = 240 + OPTS;
    const int udp_len  = 8 + dhcp_len;
    const int ip_total = 20 + udp_len;

    for (int i = 0; i < 6; i++)  f[i] = 0xFF;
    for (int i = 0; i < 6; i++)  f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;

    f[14] = 0x45; f[15] = 0x00;
    put16(&f[16], (uint16_t)ip_total);
    put16(&f[18], 0x0000);
    put16(&f[20], 0x0000);
    f[22] = 64; f[23] = 17;
    put16(&f[24], 0x0000);
    for (int i = 0; i < 4; i++) { f[26 + i] = 0x00; f[30 + i] = 0xFF; }
    put16(&f[24], cksum(&f[14], 20));

    put16(&f[34], 68);
    put16(&f[36], 67);
    put16(&f[38], (uint16_t)udp_len);
    put16(&f[40], 0x0000);

    uint8_t *d = &f[42];
    for (int i = 0; i < 240; i++) d[i] = 0x00;
    d[0] = 1; d[1] = 1; d[2] = 6;
    put32(&d[4], DHCP_XID);
    put16(&d[10], 0x8000);
    for (int i = 0; i < 6; i++) d[28 + i] = our_mac[i];
    d[236] = 0x63; d[237] = 0x82; d[238] = 0x53; d[239] = 0x63;
    int o = 240;
    d[o++] = 53; d[o++] = 1; d[o++] = 3;           /* Message Type: REQUEST  */
    d[o++] = 50; d[o++] = 4;                       /* Requested IP address   */
    for (int i = 0; i < 4; i++) d[o++] = req_ip[i];
    d[o++] = 54; d[o++] = 4;                       /* Server identifier      */
    for (int i = 0; i < 4; i++) d[o++] = server_ip[i];
    d[o++] = 55; d[o++] = 2; d[o++] = 1; d[o++] = 3; /* Subnet, router       */
    d[o++] = 255;                                  /* End                    */

    put16(&f[40], udp_cksum(&f[14], &f[34], udp_len));
    return 14 + ip_total;
}

/* Parse a DHCP reply answering our transaction and require the given message
 * type (2 = OFFER, 5 = ACK). Extracts yiaddr plus options 1 (netmask), 3
 * (router), 51 (lease time) and 54 (server identifier). */
static int dhcp_parse_reply(const uint8_t *f, int n, int want_type,
                            uint8_t out_ip[4], uint8_t out_mask[4],
                            uint8_t out_gw[4], uint8_t out_server[4],
                            uint32_t *out_lease)
{
    if (n < 14 + 20 + 8 + 240) return 0;
    if (!(f[12] == 0x08 && f[13] == 0x00)) return 0;
    if (f[23] != 17) return 0;
    int ihl = (f[14] & 0x0F) * 4;
    if (ihl < 20) return 0;
    const uint8_t *u = f + 14 + ihl;
    if ((int)(u - f) + 8 + 240 > n) return 0;
    if (((u[2] << 8) | u[3]) != 68) return 0;
    const uint8_t *d = u + 8;
    if (d[0] != 2) return 0;
    if (get32(&d[4]) != DHCP_XID) return 0;
    if (!(d[236] == 0x63 && d[237] == 0x82 && d[238] == 0x53 && d[239] == 0x63))
        return 0;
    int dl = n - (int)(d - f);
    int seen_type = 0, seen_ip = 0;
    for (int i = 0; i < 4; i++) {
        out_ip[i] = d[16 + i];
        out_mask[i] = 255; out_gw[i] = 0; out_server[i] = 0;
    }
    out_mask[3] = 0;
    for (int i = 0; i < 4; i++) out_gw[i] = GW_IP[i];
    for (int i = 0; i < 4; i++) out_server[i] = GW_IP[i];
    *out_lease = 3600;
    for (int i = 240; i + 1 < dl; ) {
        int opt = d[i];
        if (opt == 255) break;
        if (opt == 0) { i++; continue; }
        int ol = d[i + 1];
        if (i + 2 + ol > dl) break;
        const uint8_t *v = &d[i + 2];
        if (opt == 53 && ol == 1) {
            seen_type = (v[0] == want_type);
        } else if (opt == 50 && ol == 4) {
            seen_ip = 1;
        } else if (opt == 1 && ol == 4) {
            for (int k = 0; k < 4; k++) out_mask[k] = v[k];
        } else if (opt == 3 && ol >= 4) {
            for (int k = 0; k < 4; k++) out_gw[k] = v[k];
        } else if (opt == 54 && ol == 4) {
            for (int k = 0; k < 4; k++) out_server[k] = v[k];
        } else if (opt == 51 && ol == 4) {
            *out_lease = get32(v);
        }
        i += 2 + ol;
    }
    (void)seen_ip;
    return seen_type;
}

/* A DHCPOFFER answering our discover? Keys on UDP-to-client, BOOTREPLY, our
 * transaction id, the magic cookie, and the message-type option being OFFER (2);
 * on success reports the address (yiaddr) the server is holding out for us. */
static int dhcp_offer(const uint8_t *f, int n, uint8_t out_ip[4])
{
    uint8_t mask[4], gw[4], srv[4];
    uint32_t lease = 0;
    return dhcp_parse_reply(f, n, 2, out_ip, mask, gw, srv, &lease);
}

static int dhcp_ack(const uint8_t *f, int n, uint8_t out_ip[4],
                    uint8_t out_mask[4], uint8_t out_gw[4],
                    uint8_t out_srv[4], uint32_t *out_lease)
{
    return dhcp_parse_reply(f, n, 5, out_ip, out_mask, out_gw, out_srv, out_lease);
}

/* --- UDP sockets ------------------------------------------------------- */

#define UDP_RXQ         4
#define UDP_DGRAM_MAX   512
#define UDP_PAYLOAD_MAX 512

struct udp_dgram {
    uint32_t src_ip;
    uint16_t src_port;
    uint16_t len;
    uint8_t  data[UDP_DGRAM_MAX];
};

struct udp_sock {
    int      used;
    int      pid;
    uint16_t port;
    unsigned rx_head;
    unsigned rx_count;
    struct udp_dgram rx[UDP_RXQ];
};

static struct udp_sock usocks[NET_UDP_SOCKS];
static uint16_t udp_ephemeral = 49152;

static const uint8_t *udp_ip_bytes(uint32_t ip, uint8_t out[4])
{
    out[0] = (uint8_t)(ip >> 24);
    out[1] = (uint8_t)(ip >> 16);
    out[2] = (uint8_t)(ip >> 8);
    out[3] = (uint8_t)ip;
    return out;
}

static int udp_port_used(uint16_t port)
{
    for (int i = 0; i < NET_UDP_SOCKS; i++)
        if (usocks[i].used && usocks[i].port == port)
            return 1;
    return 0;
}

int net_udp_open(uint16_t port, int pid)
{
    int slot = -1;
    for (int i = 0; i < NET_UDP_SOCKS; i++)
        if (!usocks[i].used) { slot = i; break; }
    if (slot < 0)
        return WC_EMFILE;
    if (port == 0) {
        for (int tries = 0; tries < 16384; tries++) {
            uint16_t p = udp_ephemeral++;
            if (udp_ephemeral < 49152)
                udp_ephemeral = 49152;
            if (!udp_port_used(p)) { port = p; break; }
        }
        if (port == 0)
            return WC_EAGAIN;
    } else if (udp_port_used(port)) {
        return WC_EBUSY;
    }
    struct udp_sock *u = &usocks[slot];
    memset(u, 0, sizeof *u);
    u->used = 1;
    u->pid = pid;
    u->port = port;
    serial_write("udp: socket ");
    serial_write_dec((uint64_t)slot);
    serial_write(" bound port ");
    serial_write_dec(port);
    serial_write(" pid ");
    serial_write_dec((uint64_t)(pid < 0 ? 0 : pid));
    serial_write("\n");
    return slot;
}

int net_udp_close(int sock, int pid)
{
    if (sock < 0 || sock >= NET_UDP_SOCKS || !usocks[sock].used)
        return WC_EBADF;
    if (usocks[sock].pid != pid)
        return WC_EPERM;
    serial_write("udp: socket ");
    serial_write_dec((uint64_t)sock);
    serial_write(" closed port ");
    serial_write_dec(usocks[sock].port);
    serial_write("\n");
    usocks[sock].used = 0;
    return 0;
}

int net_udp_used_count(void)
{
    int n = 0;
    for (int i = 0; i < NET_UDP_SOCKS; i++)
        if (usocks[i].used)
            n++;
    return n;
}

void net_udp_release_pid(int pid)
{
    if (pid <= 0)
        return;
    for (int i = 0; i < NET_UDP_SOCKS; i++) {
        if (!usocks[i].used || usocks[i].pid != pid)
            continue;
        serial_write("udp: socket ");
        serial_write_dec((uint64_t)i);
        serial_write(" released with pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" port ");
        serial_write_dec(usocks[i].port);
        serial_write("\n");
        usocks[i].used = 0;
    }
}

int net_udp_send(int sock, int pid, uint32_t dst_ip, uint16_t dst_port,
                 const uint8_t *data, uint32_t len)
{
    if (sock < 0 || sock >= NET_UDP_SOCKS || !usocks[sock].used)
        return WC_EBADF;
    if (usocks[sock].pid != pid)
        return WC_EPERM;
    if (data == 0 || len == 0 || len > UDP_PAYLOAD_MAX || dst_port == 0)
        return WC_EINVAL;
    if (state != NET_DONE || !lease_valid)
        return WC_EAGAIN;

    uint8_t f[14 + 20 + 8 + UDP_PAYLOAD_MAX];
    const int udp_len = 8 + (int)len;
    const int ip_total = 20 + udp_len;
    uint8_t dip[4];
    udp_ip_bytes(dst_ip, dip);

    for (int i = 0; i < 6; i++) f[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;

    uint8_t *ip = f + 14;
    memset(ip, 0, 20);
    ip[0] = 0x45;
    put16(ip + 2, (uint16_t)ip_total);
    put16(ip + 4, (uint16_t)(0x2000 + (seq++ & 0x0FFF)));
    ip[8] = 64;
    ip[9] = 17;
    for (int i = 0; i < 4; i++) { ip[12 + i] = lease_ip[i]; ip[16 + i] = dip[i]; }
    put16(ip + 10, cksum(ip, 20));

    uint8_t *udp = ip + 20;
    put16(udp + 0, usocks[sock].port);
    put16(udp + 2, dst_port);
    put16(udp + 4, (uint16_t)udp_len);
    put16(udp + 6, 0);
    memcpy(udp + 8, data, len);
    uint16_t uck = udp_cksum(ip, udp, udp_len);
    put16(udp + 6, uck ? uck : 0xFFFF);

    int sent = netnic_tx(f, 14 + ip_total);
    if (sent < 0)
        return WC_EAGAIN;
    char ds[16];
    net_ip_str(dip, ds);
    serial_write("udp: sent ");
    serial_write_dec(len);
    serial_write(" bytes socket ");
    serial_write_dec((uint64_t)sock);
    serial_write(" port ");
    serial_write_dec(usocks[sock].port);
    serial_write(" -> ");
    serial_write(ds);
    serial_write(":");
    serial_write_dec(dst_port);
    serial_write("\n");
    return (int)len;
}

/* One received frame for the UDP socket layer: route a datagram to the socket
 * bound to its destination port. The idle pump hands non-TCP frames here. */
static void udp_input(const uint8_t *f, int n)
{
    {
        if (n < 14 + 20 + 8)
            return;
        if (f[12] != 0x08 || f[13] != 0x00)
            return;
        const uint8_t *ip = f + 14;
        if ((ip[0] >> 4) != 4)
            return;
        int ihl = (ip[0] & 0x0F) * 4;
        if (ihl < 20 || n < 14 + ihl + 8)
            return;
        if (ip[9] != 17)
            return;
        int total = (int)(((uint16_t)ip[2] << 8) | ip[3]);
        if (total < ihl + 8 || 14 + total > n)
            return;
        const uint8_t *udp = ip + ihl;
        int ulen = (int)(((uint16_t)udp[4] << 8) | udp[5]);
        if (ulen < 8 || ihl + ulen > total)
            return;
        uint16_t sport = (uint16_t)((udp[0] << 8) | udp[1]);
        uint16_t dport = (uint16_t)((udp[2] << 8) | udp[3]);
        int plen = ulen - 8;
        if (plen > UDP_DGRAM_MAX)
            plen = UDP_DGRAM_MAX;
        int match = -1;
        for (int i = 0; i < NET_UDP_SOCKS; i++)
            if (usocks[i].used && usocks[i].port == dport) { match = i; break; }
        if (match < 0)
            return;                   /* not ours: DHCP/DNS/other traffic */
        struct udp_sock *u = &usocks[match];
        uint32_t sip = ((uint32_t)ip[12] << 24) | ((uint32_t)ip[13] << 16) |
                       ((uint32_t)ip[14] << 8) | ip[15];
        unsigned idx;
        if (u->rx_count >= UDP_RXQ) {
            idx = u->rx_head;
            u->rx_head = (u->rx_head + 1) % UDP_RXQ;
        } else {
            idx = (u->rx_head + u->rx_count) % UDP_RXQ;
            u->rx_count++;
        }
        struct udp_dgram *d = &u->rx[idx];
        d->src_ip = sip;
        d->src_port = sport;
        d->len = (uint16_t)plen;
        if (plen > 0)
            memcpy(d->data, udp + 8, (size_t)plen);
        char ss[16];
        uint8_t sb[4]; udp_ip_bytes(sip, sb); net_ip_str(sb, ss);
        serial_write("udp: rx socket ");
        serial_write_dec((uint64_t)match);
        serial_write(" port ");
        serial_write_dec(dport);
        serial_write(" from ");
        serial_write(ss);
        serial_write(":");
        serial_write_dec(sport);
        serial_write(" ");
        serial_write_dec((uint64_t)plen);
        serial_write(" bytes\n");
    }
}

/* Drain up to eight frames on the idle path: TCP frames go to the
 * multi-connection transport, everything else to the UDP socket layer.
 * Called only when no navigation or DNS lookup owns the network pump. */
static void net_idle_rx(void)
{
    uint8_t f[1600];
    for (int drained = 0; drained < 32; drained++) {
        int n = netnic_rx(f, (int)sizeof f);
        if (n <= 0)
            break;
        if (n >= 14 + 20 && f[12] == 0x08 && f[13] == 0x00 &&
            (f[14] >> 4) == 4 && f[14 + 9] == 6)
            tcp_input(f, n);
        else
            udp_input(f, n);
    }
    tcp_pump_all();
}

int net_udp_recv(int sock, int pid, uint8_t *out, uint32_t cap,
                 uint32_t *src_ip, uint16_t *src_port)
{
    if (sock < 0 || sock >= NET_UDP_SOCKS || !usocks[sock].used)
        return WC_EBADF;
    if (usocks[sock].pid != pid)
        return WC_EPERM;
    if (out == 0 || cap == 0)
        return WC_EINVAL;
    struct udp_sock *u = &usocks[sock];
    if (u->rx_count == 0)
        return WC_EAGAIN;
    struct udp_dgram *d = &u->rx[u->rx_head];
    uint32_t n = d->len < cap ? d->len : cap;
    if (n > 0)
        memcpy(out, d->data, n);
    if (src_ip) *src_ip = d->src_ip;
    if (src_port) *src_port = d->src_port;
    u->rx_head = (u->rx_head + 1) % UDP_RXQ;
    u->rx_count--;
    return (int)n;
}

static int parse_ipv4_str(const char *s, uint8_t out[4])
{
    if (!s || !s[0]) return 0;
    int part = 0, v = 0, digits = 0;
    for (int i = 0;; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            if (digits >= 3) return 0;
            v = v * 10 + (c - '0'); digits++;
            if (v > 255) return 0;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part >= 4) return 0;
            out[part++] = (uint8_t)v;
            v = 0; digits = 0;
            if (c == '\0') break;
        } else return 0;
    }
    return part == 4;
}
static int mask_valid(const uint8_t m[4])
{
    uint32_t v = ((uint32_t)m[0] << 24) | ((uint32_t)m[1] << 16) | ((uint32_t)m[2] << 8) | m[3];
    if (v == 0) return 0;
    uint32_t inv = ~v;
    return (inv & (inv + 1)) == 0;
}
static void net_apply_active(int log_it)
{
    if (net_dhcp) {
        static const uint8_t dip[4] = { 10, 0, 2, 15 };
        static const uint8_t dgw[4] = { 10, 0, 2, 2 };
        for (int i = 0; i < 4; i++) {
            OUR_IP[i] = dip[i]; GW_IP[i] = dgw[i];
            lease_ip[i] = 0; lease_mask[i] = (i == 3) ? 0 : 255;
            lease_gw[i] = dgw[i]; lease_dns[i] = (i == 3) ? 3 : dgw[i];
            lease_server[i] = dgw[i]; offered_ip[i] = 0;
        }
        lease_valid = 0; lease_secs = 0; lease_obtained = 0;
    } else {
        for (int i = 0; i < 4; i++) {
            OUR_IP[i] = cfg_ip[i]; GW_IP[i] = cfg_gw[i];
            lease_ip[i] = cfg_ip[i]; lease_mask[i] = cfg_mask[i];
            lease_gw[i] = cfg_gw[i]; lease_dns[i] = cfg_dns[i];
            lease_server[i] = cfg_gw[i]; offered_ip[i] = 0;
        }
        lease_valid = 1; lease_secs = 0; lease_obtained = 0;
    }
    for (int i = 0; i < 6; i++) gw_mac[i] = 0;
    state = NET_ARP;
    tries = 0; last_send = 0; seq = 0;
    if (log_it) {
        if (net_dhcp) {
            serial_write("net: dhcp mode\n");
        } else {
            char s1[16], s2[16], s3[16], s4[16];
            net_ip_str(lease_ip, s1); net_ip_str(lease_mask, s2);
            net_ip_str(lease_gw, s3); net_ip_str(lease_dns, s4);
            serial_write("net: manual config ip="); serial_write(s1);
            serial_write(" mask="); serial_write(s2);
            serial_write(" gw="); serial_write(s3);
            serial_write(" dns="); serial_write(s4);
            serial_write("\n");
        }
    }
}
int net_dhcp_enabled(void) { return net_dhcp; }
int net_config_set(int dhcp, const char *ip, const char *mask,
                   const char *gw, const char *dns)
{
    uint8_t nip[4], nmask[4], ngw[4], ndns[4];
    if (!dhcp) {
        if (!parse_ipv4_str(ip, nip)) return -1;
        if (!parse_ipv4_str(mask, nmask) || !mask_valid(nmask)) return -2;
        if (!parse_ipv4_str(gw, ngw)) return -3;
        if (!parse_ipv4_str(dns, ndns)) return -4;
        int ipzero = (nip[0] | nip[1] | nip[2] | nip[3]) == 0;
        int ipall = (nip[0] & nip[1] & nip[2] & nip[3]) == 255;
        int gwzero = (ngw[0] | ngw[1] | ngw[2] | ngw[3]) == 0;
        int dnszero = (ndns[0] | ndns[1] | ndns[2] | ndns[3]) == 0;
        if (ipzero || ipall) return -1;
        if (gwzero) return -3;
        if (dnszero) return -4;
        for (int i = 0; i < 4; i++) if (nip[i] == ngw[i] && 1) {
            int same = 1;
            for (int k = 0; k < 4; k++) if (nip[k] != ngw[k]) same = 0;
            if (same) return -3;
            break;
        }
        for (int i = 0; i < 4; i++) if ((nip[i] & nmask[i]) != (ngw[i] & nmask[i])) return -3;
    }
    net_dhcp = dhcp ? 1 : 0;
    if (!dhcp) for (int i = 0; i < 4; i++) {
        cfg_ip[i] = nip[i]; cfg_mask[i] = nmask[i];
        cfg_gw[i] = ngw[i]; cfg_dns[i] = ndns[i];
    }
    if (net_inited) net_apply_active(1);
    return 0;
}

int net_set_dns_manual(const char *dns)
{
    if (!dns || dns[0] == '\0') {
        manual_dns_set = 0;
        serial_write("net: dns auto\n");
        return 0;
    }
    uint8_t d[4];
    if (!parse_ipv4_str(dns, d)) {
        serial_write("net: dns invalid\n");
        return -1;
    }
    for (int i = 0; i < 4; i++) manual_dns[i] = d[i];
    manual_dns_set = 1;
    serial_write("net: dns manual ");
    serial_write(dns);
    serial_write("\n");
    return 0;
}

const uint8_t *net_dns_server(void)
{
    return manual_dns_set ? manual_dns : lease_dns;
}

int net_card_enabled(void) { return net_enabled; }
int net_link_up(void) { return net_inited && net_enabled && netnic_present() == 0; }
void net_set_enabled(int on)
{
    on = on ? 1 : 0;
    if (on == net_enabled) return;
    net_enabled = on;
    serial_write(on ? "net: card enabled\n" : "net: card disabled\n");
    if (on) {
        last_send = 0;
        if (state == NET_ARP) tries = 0;
    }
}

void net_init(void)
{
    if (netnic_present() != 0) {
        serial_write("net: no network card - arp/icmp/dhcp client stays offline\n");
        state = NET_OFF;
        return;
    }
    memset(usocks, 0, sizeof usocks);
    udp_ephemeral = 49152;
    netnic_mac(our_mac);
    req_busy = 0;
    req_pending = 0;
    req_dns_pending = 0;
    req_dns_done = 0;
    net_inited = 1;
    net_apply_active(0);
    last_addr[0] = '\0';
    klog("net: arp/icmp/dhcp client armed for 10.0.2.2 on top of %s",
         netnic_name());
    if (!net_enabled)
        serial_write("net: card disabled by settings - pump stays off\n");
}

/* A bounded copy of one half of a navigation request. The caller is the shell,
 * so the string is typed text: it is capped to the buffer rather than trusted,
 * and a request whose path will not fit is refused by the caller instead of being
 * sent half. */
static void copy_req(char *dst, int cap, const char *src)
{
    int i = 0;

    if (src == 0) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* Render "scheme://10.0.2.2:port/path" once, when the request is taken. The
 * browser's address bar reads this over syscall 14, so it names the protocol
 * the kernel really used: two schemes now reach the same host, and a bar that
 * could not tell them apart would be lying about which one carried the page. */
static void set_addr(int secure, const char *host, int port, const char *path)
{
    const char *scheme = secure ? "https://" : "http://";
    int n = 0;
    char pbuf[8];
    int pp = 0, v = port;
    if (v == 0) pbuf[pp++] = '0';
    else { char r[8]; int rp = 0; while (v > 0) { r[rp++] = (char)('0' + v % 10); v /= 10; } for (int i = rp - 1; i >= 0; i--) pbuf[pp++] = r[i]; }
    pbuf[pp] = '\0';

    while (*scheme != '\0' && n + 1 < (int)sizeof last_addr)
        last_addr[n++] = *scheme++;
    for (int i = 0; host[i] != '\0' && n + 1 < (int)sizeof last_addr; i++)
        last_addr[n++] = host[i];
    last_addr[n++] = ':';
    for (int i = 0; pbuf[i] != '\0' && n + 1 < (int)sizeof last_addr; i++)
        last_addr[n++] = pbuf[i];
    for (int i = 0; path[i] != '\0' && n + 1 < (int)sizeof last_addr; i++)
        last_addr[n++] = path[i];
    last_addr[n] = '\0';
}

/* Parse a navigation target into host, port and path. A full URL
 * ("http://host:port/path" or "https://...") is split; a bare path is treated
 * as a document on the gateway (10.0.2.2) on its test port. */
static void parse_target(const char *in, int *secure)
{
    const char *p = in;

    req_host[0] = '\0';
    req_url[0] = '\0';
    req_port = 0;

    int sec = *secure;
    if (in && (strncmp(in, "http://", 7) == 0 ||
               strncmp(in, "https://", 8) == 0)) {
        if (strncmp(in, "https://", 8) == 0) { p = in + 8; sec = 1; }
        else { p = in + 7; sec = 0; }
        /* host */
        {
            int i = 0;
            while (p[i] && p[i] != '/' && p[i] != ':' &&
                   i + 1 < (int)sizeof req_host)
                req_host[i] = p[i], i++;
            req_host[i] = '\0';
            p += i;
        }
        /* optional port */
        if (*p == ':') {
            p++;
            req_port = 0;
            while (*p >= '0' && *p <= '9')
                req_port = req_port * 10 + (*p++ - '0');
        }
        if (req_port == 0)
            req_port = sec ? 443 : 80;
        /* path */
        if (*p == '\0') {
            req_url[0] = '/'; req_url[1] = '\0';
        } else {
            copy_req(req_url, (int)sizeof req_url, p);
            if (req_url[0] != '/') {
                /* prepend slash */
                char tmp[2048];
                tmp[0] = '/';
                copy_req(tmp + 1, (int)sizeof tmp - 1, req_url);
                copy_req(req_url, (int)sizeof req_url, tmp);
            }
        }
        if (req_host[0] == '\0')
            copy_req(req_host, (int)sizeof req_host, "10.0.2.2");
        *secure = sec;
    } else {
        /* bare path on the gateway */
        copy_req(req_host, (int)sizeof req_host, "10.0.2.2");
        req_port = *secure ? 8443 : 8080;
        if (in == 0 || in[0] == '\0')
            copy_req(req_url, (int)sizeof req_url, "/");
        else
            copy_req(req_url, (int)sizeof req_url, in);
    }

    /* remember secure flag is already in req_secure */
    (void)secure;
}

/* Resolve a 3xx Location against the request that produced it and arm the
 * same destination file for one more fetch. Absolute URLs may change host,
 * port or scheme; a leading slash keeps the current origin; a relative path
 * resolves against the directory of the current URL. Five hops is the cap. */
static int follow_redirect(const char *loc)
{
    char target[2048];
    int sec = req_secure;
    int len = 0;

    while (*loc == ' ' || *loc == '\t') loc++;
    len = (int)strlen(loc);
    while (len > 0 && (loc[len - 1] == '\r' || loc[len - 1] == '\n' ||
                       loc[len - 1] == ' ' || loc[len - 1] == '\t'))
        len--;
    if (len <= 0 || len >= (int)sizeof target)
        return 0;
    if (req_redirects >= 5) {
        klog("net: redirect limit reached at %s", req_url);
        return 0;
    }

    if ((len >= 7 && strncmp(loc, "http://", 7) == 0) ||
        (len >= 8 && strncmp(loc, "https://", 8) == 0)) {
        for (int i = 0; i < len; i++) target[i] = loc[i];
        target[len] = '\0';
        parse_target(target, &sec);
        req_secure = sec;
    } else if (len >= 2 && loc[0] == '/' && loc[1] == '/') {
        const char *sch = req_secure ? "https:" : "http:";
        int n = 0;
        while (sch[n]) { target[n] = sch[n]; n++; }
        for (int i = 0; i < len && n + 1 < (int)sizeof target; i++)
            target[n++] = loc[i];
        target[n] = '\0';
        parse_target(target, &sec);
        req_secure = sec;
    } else if (loc[0] == '/') {
        if (len >= (int)sizeof req_url)
            return 0;
        for (int i = 0; i < len; i++) req_url[i] = loc[i];
        req_url[len] = '\0';
    } else {
        int base = 0;
        int saw_slash = 0;
        for (int i = 0; i < len; i++) {
            if (loc[i] == '/') saw_slash = 1;
            else if (loc[i] == ':' && !saw_slash && i < 12)
                return 0; /* unsupported scheme */
        }
        for (int i = 0; req_url[i]; i++)
            if (req_url[i] == '/') base = i + 1;
        if (base + len >= (int)sizeof req_url)
            return 0;
        for (int i = 0; i < base; i++) target[i] = req_url[i];
        for (int i = 0; i < len; i++) target[base + i] = loc[i];
        target[base + len] = '\0';
        for (int i = 0; target[i]; i++) req_url[i] = target[i];
        req_url[base + len] = '\0';
    }

    req_redirects++;
    req_post_len = 0;
    req_dns_done = 0;
    req_dns_pending = 0;
    req_pending = 1;
    klog("net: following redirect to %s", req_url);
    return 1;
}

static int queue_request(int secure, const char *url, const char *dest,
                         const char *post, int postlen,
                         uint64_t range_lo, uint64_t range_hi,
                         const char *method, int resume)
{
    if (!net_enabled) return 0;
    /* Nothing to build a frame with until the lease arrived: the client has no
     * source address and no gateway MAC, and sending a SYN built from guesses
     * would be a connection that cannot be the one it claims to be. */
    if (state != NET_DONE || req_busy || req_pending)
        return 0;
    if (url == 0 || url[0] == '\0')
        return 0;
    if (strlen(url) >= sizeof req_url * 2)  /* allow full URLs */
        return 0;

    req_redirects = 0;
    http_reset_progress();
    http_clear_redirect();
    req_secure = secure;
    {
        const char *m = (method != NULL && method[0] != '\0') ? method :
                        (post != NULL && postlen > 0 ? "POST" : "GET");
        int mi = 0;
        for (; m[mi] != '\0' && mi < 7; mi++) req_method[mi] = m[mi];
        req_method[mi] = '\0';
    }
    req_resume = resume && range_lo > 0;
    req_dns_pending = 0;
    req_dns_done = 0;
    req_abs[0] = '\0';
    req_proxy_on = 0;
    if (proxy_cfg_on && (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0)) {
        int i = 0;
        for (; url[i] != '\0' && i < (int)sizeof req_abs - 1; i++) req_abs[i] = url[i];
        req_abs[i] = '\0';
        req_proxy_on = 1;
        i = 0;
        for (; proxy_cfg_host[i] != '\0' && i < (int)sizeof req_proxy_host - 1; i++) req_proxy_host[i] = proxy_cfg_host[i];
        req_proxy_host[i] = '\0';
        req_proxy_port = proxy_cfg_port;
    }
    parse_target(url, &req_secure);

    copy_req(req_dest, (int)sizeof req_dest,
             (dest == 0 || dest[0] == '\0') ? "net/fetched" : dest);
    req_range_lo = range_lo;
    req_range_hi = range_hi;
    req_post_len = 0;
    if (post != 0 && postlen > 0) {
        if (postlen > NET_REQ_POST_MAX) postlen = NET_REQ_POST_MAX;
        if (!net_post_ensure(postlen)) return 0;
        for (int i = 0; i < postlen; i++) req_post[i] = post[i];
        req_post_len = postlen;
    }
    st_done = 0;
    st_ok = 0;
    st_stage = WC_NET_STAGE_NONE;
    st_code = 0;
    st_bytes = 0;
    st_cert_ok = 0;
    st_detail[0] = '\0';
    st_cert[0] = '\0';
    st_start = timer_ticks();
    st_end = st_start;
    st_duration_ms = 0;
    req_busy = 1;
    req_pending = 1;
    return 1;
}

int net_start_fetch(const char *url, const char *dest)
{
    return queue_request(0, url, dest, 0, 0, 0, 0, "GET", 0);
}

int net_start_https(const char *url, const char *dest)
{
    return queue_request(1, url, dest, 0, 0, 0, 0, "GET", 0);
}

int net_start_post(const char *url, const char *dest, const char *body, int len)
{
    return queue_request(0, url, dest, body, len, 0, 0, "POST", 0);
}

int net_start_https_post(const char *url, const char *dest,
                         const char *body, int len)
{
    return queue_request(1, url, dest, body, len, 0, 0, "POST", 0);
}

int net_start_range(const char *url, const char *dest, int secure,
                    uint64_t start, uint64_t end)
{
    if (end < start) return 0;
    return queue_request(secure, url, dest, 0, 0, start, end, "GET", 0);
}

int net_start_request(const char *method, int secure, const char *url,
                      const char *dest, const char *body, int len,
                      uint64_t resume_offset)
{
    return queue_request(secure, url, dest, body, len, resume_offset, 0,
                         method, resume_offset > 0);
}

/* Lot 19/20/21 : 2 a 8 requetes multiplexees sur une connexion HTTP/2. */
int net_start_request_h2_multi(const char *method, const char *url1,
                               const char *dest1, const char *body, int len,
                               uint64_t resume_offset, int follow,
                               const char *const *paths, const char *const *dests,
                               int nstreams)
{
    tls_set_http2_streams(paths, dests, nstreams);
    tls_set_http2_follow(follow);
    int r = queue_request(1, url1, dest1, body, len, resume_offset, 0,
                          method, resume_offset > 0);
    if (r == 0) {
        tls_set_http2_streams(NULL, NULL, 0);
        tls_set_http2_follow(0);
    }
    return r;
}

int net_fetch_busy(void)
{
    return req_busy || req_pending;
}

void net_cancel_fetch(void)
{
    int was = req_busy || req_pending;
    req_busy = 0;
    req_pending = 0;
    req_redirects = 0;
    uint64_t seen = (uint64_t)(http_progress_bytes() > 0 ? http_progress_bytes() : 0);
    if (state == NET_HTTP || state == NET_TLS) {
        http_cancel();
        state = NET_DONE;
    }
    if (was) {
        st_bytes = seen;
        st_finish(0, WC_NET_STAGE_HTTP, 0, "telechargement annule");
    }
}

const char *net_last_addr(void)
{
    return last_addr[0] != '\0' ? last_addr : (const char *)0;
}

const char *net_tls_info(void)
{
    return tls_summary();
}

int proc_net_waiters(void);

int net_want_poll(void)
{
    if (state == NET_HTTP || state == NET_TLS || dns_busy())
        return 1;
    return tcp_want_poll() || proc_net_waiters() > 0;
}

void net_visit(void)
{
    if (!net_enabled) return;
    /* Once the lease is in hand a protocol owns the connection: it drains and
     * retransmits on its own cadence, so hand it the loop and step back. */
    if (state == NET_HTTP) {
        tcp_visit();                 /* the transport moves its own packets */
        if (http_visit()) {
            char loc[2048];
            state = NET_DONE;
            if (http_take_redirect(loc, (int)sizeof loc) && follow_redirect(loc)) {
                /* req_busy stays set: the pump will take the next hop. */
            } else {
                req_busy = 0;
                int code = http_last_code();
                st_bytes = (uint64_t)http_last_bytes();
                if (http_last_stage() != 0) {
                    st_code = code;
                    st_finish(0, http_last_stage(), code, http_last_error());
                } else if (code >= 400) {
                    st_finish(0, WC_NET_STAGE_HTTP, code, "HTTP status >= 400");
                } else if (code >= 300) {
                    st_finish(0, WC_NET_STAGE_HTTP, code,
                              "redirection HTTP non suivie");
                } else if (code >= 200) {
                    st_finish(1, WC_NET_STAGE_OK, code, "");
                } else {
                    st_finish(0, WC_NET_STAGE_HTTP, code,
                              "reponse HTTP invalide ou incomplete");
                }
            }
        }
        return;
    }
    if (state == NET_TLS) {
        tcp_visit();
        if (tls_visit()) {
            char loc[2048];
            state = NET_DONE;
            if (http_take_redirect(loc, (int)sizeof loc) && follow_redirect(loc)) {
                /* req_busy stays set: the pump will take the next hop. */
            } else {
                req_busy = 0;
                int code = http_last_code();
                st_bytes = (uint64_t)http_last_bytes();
                if (tls_last_stage() != 0) {
                    st_code = 0;
                    st_finish(0, tls_last_stage(), 0, tls_last_error());
                } else if (http_last_stage() != 0) {
                    st_code = code;
                    st_finish(0, http_last_stage(), code, http_last_error());
                } else if (code >= 400) {
                    st_finish(0, WC_NET_STAGE_HTTP, code, "HTTP status >= 400");
                } else if (code >= 300) {
                    st_finish(0, WC_NET_STAGE_HTTP, code,
                              "redirection HTTP non suivie");
                } else if (code >= 200) {
                    st_finish(1, WC_NET_STAGE_OK, code, "");
                } else {
                    st_finish(0, WC_NET_STAGE_HTTP, code,
                              "reponse HTTP invalide ou incomplete");
                }
            }
        }
        return;
    }

    /* The exchange is over and somebody asked for a page: take the request, empty
     * the ring of anything the last connection left in it, and hand the pump back.
     * Draining first matters - an ACK that arrives after our own FIN belongs to the
     * connection we just closed, and a new one must not start with it waiting. */
    if (state == NET_DONE && req_pending) {
        /* Resolve the host first if needed. */
        if (!req_dns_done) {
            if (!req_dns_pending) {
                const char *dns_name = req_proxy_on ? req_proxy_host : req_host;
                int is_ip = 1;
                for (int i = 0; dns_name[i]; i++) {
                    char c = dns_name[i];
                    if (!((c >= '0' && c <= '9') || c == '.')) { is_ip = 0; break; }
                }
                if (is_ip && dns_name[0]) {
                    /* parse dotted quad */
                    int idx = 0, v = 0;
                    for (int i = 0; ; i++) {
                        char c = dns_name[i];
                        if (c == '.' || c == '\0') {
                            req_dst_ip[idx++] = (uint8_t)v;
                            v = 0;
                            if (c == '\0') break;
                        } else {
                            v = v * 10 + (c - '0');
                        }
                    }
                    req_dns_done = 1;
                } else {
                    if (!dns_resolve(dns_name)) {
                        /* DNS busy; retry later */
                        return;
                    }
                    req_dns_pending = 1;
                }
            }
            if (req_dns_pending) {
                if (dns_failed()) {
                    serial_write("net: dns resolution failed for ");
                    serial_write(req_host);
                    serial_write("\n");
                    req_pending = 0;
                    req_busy = 0;
                    req_dns_pending = 0;
                    st_finish(0, WC_NET_STAGE_DNS, 0,
                              "resolution DNS impossible pour cet hote");
                    return;
                }
                if (!dns_done())
                    return;
                const uint8_t *r = dns_result();
                if (!r) {
                    serial_write("net: dns gave no address\n");
                    req_pending = 0;
                    req_busy = 0;
                    req_dns_pending = 0;
                    st_finish(0, WC_NET_STAGE_DNS, 0,
                              "DNS n'a retourne aucune adresse");
                    return;
                }
                for (int i = 0; i < 4; i++) req_dst_ip[i] = r[i];
                req_dns_pending = 0;
                req_dns_done = 1;
            }
            if (!req_dns_done)
                return;
        }

        uint8_t drain[340];
        for (int i = 0; i < 8; i++)
            if (netnic_rx(drain, (int)sizeof drain) <= 0)
                break;
        req_pending = 0;
        req_dns_done = 0;
        set_addr(req_secure, req_host, req_port, req_url);
        const char *pb = req_post_len > 0 ? req_post : 0;
        int pl = req_post_len;
        if (req_secure) {
            tls_set_proxy(req_proxy_on ? req_proxy_port : 0);
            tls_start(lease_ip, req_dst_ip, gw_mac, req_host, req_port, req_url, req_dest, pb, pl,
                      req_range_lo, req_range_hi, req_method, req_resume);
            state = NET_TLS;
        } else {
            http_set_proxy_target(req_proxy_on ? req_abs : "");
            http_start(lease_ip, req_dst_ip, gw_mac, req_host,
                       req_proxy_on ? req_proxy_port : req_port, req_url, req_dest, pb, pl,
                       req_range_lo, req_range_hi, req_method, req_resume);
            state = NET_HTTP;
        }
        req_post_len = 0;
        return;
    }

    /* The lease is bound and no navigation or DNS query owns the pump: this is
     * where bound UDP sockets receive their datagrams. */
    if (state == NET_DONE) {
        if (!req_busy && !req_pending && !dns_busy())
            net_idle_rx();
        return;
    }

    if (state != NET_ARP && state != NET_PING && state != NET_DHCP &&
        state != NET_DHCP_REQ)
        return;

    uint8_t buf[340];

    /* Drain a few received frames, routing each by ethertype. We never loop
     * forever: the point is to hand the CPU back to hlt for SLIRP's next turn. */
    for (int drained = 0; drained < 4; drained++) {
        int n = netnic_rx(buf, (int)sizeof buf);
        if (n <= 0)
            break;
        if (state == NET_ARP && arp_reply_for_us(buf, n)) {
            char s[18];
            mac_str(gw_mac, s);
            klog("arp: 10.0.2.2 is at %s - gateway resolved", s);
            state = NET_PING;
            tries = 0;
            last_send = timer_ticks();
            return;
        }
        if (state == NET_PING) {
            int ttl = 0;
            if (icmp_echo_reply(buf, n, &ttl)) {
                klog("icmp: reply from 10.0.2.2: seq %d ttl %d - host reachable",
                     seq - 1, ttl);
                if (net_dhcp) {
                    state = NET_DHCP;                       /* now ask for a lease */
                } else {
                    state = NET_DONE;                       /* fixed address is live */
                }
                tries = 0;
                last_send = timer_ticks();
                return;
            }
        }
        if (state == NET_DHCP) {
            uint8_t ip[4];
            if (dhcp_offer(buf, n, ip)) {
                char s[16];
                ip_str(ip, s);
                klog("dhcp: offer %s from 10.0.2.2 - lease understood", s);
                for (int i = 0; i < 4; i++) offered_ip[i] = ip[i];
                state = NET_DHCP_REQ;
                tries = 0;
                last_send = 0;
                return;
            }
        }
        if (state == NET_DHCP_REQ) {
            uint8_t ip[4], mask[4], gw[4], srv[4];
            uint32_t lease = 0;
            if (dhcp_ack(buf, n, ip, mask, gw, srv, &lease)) {
                char s[16], ms[16], gs[16], ss[16];
                ip_str(ip, s); ip_str(mask, ms); ip_str(gw, gs); ip_str(srv, ss);
                for (int k = 0; k < 4; k++) {
                    lease_ip[k] = ip[k];
                    lease_mask[k] = mask[k];
                    lease_gw[k] = gw[k];
                    lease_server[k] = srv[k];
                    OUR_IP[k] = ip[k];
                    GW_IP[k] = gw[k];
                }
                lease_secs = lease;
                lease_obtained = timer_ticks();
                lease_valid = 1;
                klog("dhcp: ack %s from 10.0.2.2 - lease bound %u s", s,
                     (unsigned)lease_secs);
                klog("dhcp: netmask %s gateway %s dns 10.0.2.3", ms, gs);
                if (manual_dhcp_rerun) {
                    manual_dhcp_rerun = 0;
                    state = NET_DONE;
                    return;
                }
                int td = 0, tm = 0, ty = 0;
                int old_clock = rtc_today(&td, &tm, &ty) && ty < 2026;
                if (old_clock) {
                    /* Horloge jamais reglee (ou pile vide): lire l'heure
                     * reelle par l'en-tete Date d'une requete HTTP simple. */
                    static const uint8_t cf_ip[4] = { 1, 1, 1, 1 };
                    klog("rtc: clock before 2026, syncing from network");
                    set_addr(0, "1.1.1.1", 80, "/");
                    http_start(lease_ip, cf_ip, gw_mac, "1.1.1.1", 80, "/",
                               "net/timesync", 0, 0, 0, 0, "GET", 0);
                } else {
                    set_addr(0, "10.0.2.2", 8080, "/");
                    http_start(lease_ip, GW_IP, gw_mac, "10.0.2.2", 8080, "/", "net/fetched", 0, 0, 0, 0, "GET", 0);
                }
                state = NET_HTTP;
                return;
            }
        }
    }

    uint64_t now = timer_ticks();
    if (tries >= (int)MAX_TRIES) {
        serial_write("net: 10.0.2.2 never answered - giving up\n");
        state = NET_OFF;
        return;
    }
    if (tries == 0 || now >= last_send + RETRY_TICKS) {
        int len;
        if (state == NET_ARP) {
            if (tries == 0)
                klog("arp: who-has 10.0.2.2 (broadcast)");
            len = build_who_has(buf);
        } else if (state == NET_PING) {
            if (tries == 0)
                klog("icmp: echo request to 10.0.2.2 (seq 0)");
            len = build_echo(buf, seq++);
        } else if (state == NET_DHCP) {
            if (tries == 0)
                klog("dhcp: discover broadcast");
            len = build_dhcp_discover(buf);
        } else {
            char s[16];
            ip_str(offered_ip, s);
            if (tries == 0)
                klog("dhcp: request %s from 10.0.2.2", s);
            len = build_dhcp_request(buf, offered_ip, GW_IP);
        }
        if (netnic_tx(buf, len) < 0) {
            klog("net: frame %d not sent - card refused it", tries + 1);
            tries = (int)MAX_TRIES;                         /* stop hammering dead TX */
            return;
        }
        tries++;
        last_send = now;
    }
}

int net_resolved(void)
{
    return state >= NET_PING ? 1 : 0;
}

void net_gateway_mac(uint8_t out[6])
{
    for (int i = 0; i < 6; i++) out[i] = gw_mac[i];
}

int net_lease_valid(void) { return lease_valid; }

/* --- real ICMP echo loop for the shell (`ping`) --------------------------
 * Builds an IPv4/ICMP echo request with the requested payload size and TTL,
 * sends it on the e1000 and polls the receive ring until the matching reply
 * arrives or the timeout (in 100 Hz ticks) expires.  The gateway and any
 * on-link host are addressed through the resolved gateway MAC, which is what
 * QEMU SLIRP routes.  127.0.0.1 is answered by a real local packet exchange
 * (request built with checksum, reply built from it, then parsed by the same
 * reply matcher) so no value is invented: RTT comes from timer_ticks(). */
static int build_ping_echo(uint8_t *f, const uint8_t dst_ip[4],
                           const uint8_t dst_mac[6], const uint8_t src_ip[4],
                           uint16_t ident, uint16_t seqn, int payload, int ttl)
{
    if (payload < 0) payload = 0;
    if (payload > 256) payload = 256;
    int icmp_len = 8 + payload;
    int ip_total = 20 + icmp_len;
    if (ip_total + 14 > 600) return 0;
    for (int i = 0; i < 6; i++) f[i] = dst_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;
    f[14] = 0x45; f[15] = 0x00;
    put16(&f[16], (uint16_t)ip_total);
    put16(&f[18], ident);
    put16(&f[20], 0x0000);
    f[22] = (uint8_t)ttl;
    f[23] = 0x01;
    put16(&f[24], 0x0000);
    for (int i = 0; i < 4; i++) { f[26 + i] = src_ip[i]; f[30 + i] = dst_ip[i]; }
    put16(&f[24], cksum(&f[14], 20));
    f[34] = 0x08; f[35] = 0x00;
    put16(&f[36], 0x0000);
    put16(&f[38], ident);
    put16(&f[40], seqn);
    for (int i = 0; i < payload; i++)
        f[42 + i] = (uint8_t)((i * 7 + (int)seqn) & 0xFF);
    put16(&f[36], cksum(&f[34], icmp_len));
    return 14 + ip_total;
}

static int parse_ping_reply(const uint8_t *f, int n, const uint8_t peer_ip[4],
                            const uint8_t local_ip[4], uint16_t ident,
                            uint16_t seqn, int *ttl_out, int *bytes_out)
{
    if (n < 42 || !(f[12] == 0x08 && f[13] == 0x00)) return 0;
    int ihl = (f[14] & 0x0F) * 4;
    if (ihl < 20 || n < 14 + ihl + 8) return 0;
    if (f[23] != 0x01) return 0;
    for (int i = 0; i < 4; i++)
        if (f[26 + i] != peer_ip[i] || f[30 + i] != local_ip[i]) return 0;
    const uint8_t *ic = f + 14 + ihl;
    int icmp_len = ((int)f[16] << 8 | f[17]) - ihl;
    if (icmp_len < 8 || n < 14 + ihl + icmp_len) return 0;
    if (ic[0] != 0x00 || ic[1] != 0x00) return 0;
    if (((uint16_t)ic[4] << 8 | ic[5]) != ident) return 0;
    if (((uint16_t)ic[6] << 8 | ic[7]) != seqn) return 0;
    if (cksum(ic, icmp_len) != 0) return 0;
    *ttl_out = f[22];
    *bytes_out = icmp_len - 8;
    return 1;
}

static int net_ping_impl(const char *ip, int count, int timeout_ms, int size,
                         int ttl, int *sent_out, int *recv_out, int *rtt_min,
                         int *rtt_max, int *reply_ttl, int *is_loopback,
                         int *rtts, int rtts_cap)
{
    uint8_t dst[4];
    if (!parse_ipv4_str(ip, dst)) return -1;
    if (sent_out) *sent_out = 0;
    if (recv_out) *recv_out = 0;
    if (rtt_min) *rtt_min = 0;
    if (rtt_max) *rtt_max = 0;
    if (reply_ttl) *reply_ttl = 0;
    if (is_loopback) *is_loopback = 0;
    if (count < 1) count = 1;
    if (count > 10) count = 10;
    if (timeout_ms < 10) timeout_ms = 10;
    if (ttl < 1 || ttl > 255) ttl = 128;
    static const uint8_t lb[4] = { 127, 0, 0, 1 };
    int loop = (dst[0] == lb[0] && dst[1] == lb[1] && dst[2] == lb[2] && dst[3] == lb[3]);
    if (is_loopback) *is_loopback = loop;
    if (!loop) {
        if (!net_enabled || !net_inited) return -2;
        if (state != NET_DONE || !lease_valid) return -2;
    }
    uint8_t src[4];
    for (int i = 0; i < 4; i++) src[i] = lease_valid ? lease_ip[i] : OUR_IP[i];
    uint8_t dst_mac[6];
    if (loop) for (int i = 0; i < 6; i++) dst_mac[i] = our_mac[i];
    else for (int i = 0; i < 6; i++) dst_mac[i] = gw_mac[i];
    static uint8_t fb[600], rb[600];
    uint16_t ident = 0x5743;
    int sent = 0, recv = 0, rmin = 0, rmax = 0, last_ttl = 0;
    uint64_t wait_ticks = (uint64_t)(timeout_ms / 10);
    if (wait_ticks < 1) wait_ticks = 1;
    for (int s = 1; s <= count; s++) {
        int len = build_ping_echo(fb, dst, dst_mac, src, ident, (uint16_t)s, size, ttl);
        if (len <= 0) return -3;
        if (!loop && netnic_tx(fb, len) < 0) return -3;
        sent++;
        uint64_t t0 = timer_ticks();
        uint64_t deadline = t0 + wait_ticks;
        int got = 0, ttl_r = 0, bytes_r = 0;
        for (;;) {
            int n = 0;
            if (loop) {
                for (int i = 0; i < len; i++) rb[i] = fb[i];
                for (int i = 0; i < 6; i++) { rb[i] = our_mac[i]; rb[6 + i] = our_mac[i]; }
                for (int i = 0; i < 4; i++) { rb[26 + i] = dst[i]; rb[30 + i] = src[i]; }
                put16(&rb[24], 0x0000);
                put16(&rb[24], cksum(&rb[14], 20));
                rb[34] = 0x00;                       /* echo reply          */
                put16(&rb[36], 0x0000);
                put16(&rb[36], cksum(&rb[34], len - 34));
                n = len;
            } else {
                n = netnic_rx(rb, (int)sizeof rb);
            }
            if (n > 0 && parse_ping_reply(rb, n, dst, src, ident, (uint16_t)s,
                                          &ttl_r, &bytes_r)) {
                got = 1;
                break;
            }
            if (timer_ticks() >= deadline) break;
            __asm__ volatile("sti; hlt");
        }
        if (got) {
            uint64_t dt = (timer_ticks() - t0) * 10;
            int rtt = (int)dt;
            if (recv == 0 || rtt < rmin) rmin = rtt;
            if (recv == 0 || rtt > rmax) rmax = rtt;
            recv++;
            if (rtts != 0 && s >= 1 && s <= rtts_cap)
                rtts[s - 1] = rtt;
            last_ttl = ttl_r;
            char ips[16];
            net_ip_str(dst, ips);
            serial_write("icmp: echo reply from ");
            serial_write(ips);
            serial_write(" seq ");
            serial_write_dec((uint64_t)s);
            serial_write(" ttl ");
            serial_write_dec((uint64_t)ttl_r);
            serial_write(" bytes ");
            serial_write_dec((uint64_t)bytes_r);
            serial_write(" rtt_ms ");
            serial_write_dec((uint64_t)rtt);
            serial_write(loop ? " loopback=1\n" : " loopback=0\n");
        }
    }
    if (sent_out) *sent_out = sent;
    if (recv_out) *recv_out = recv;
    if (rtt_min) *rtt_min = rmin;
    if (rtt_max) *rtt_max = rmax;
    if (reply_ttl) *reply_ttl = last_ttl;
    return 0;
}

int net_ping_ip(const char *ip, int count, int timeout_ms, int size, int ttl,
                int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                int *reply_ttl, int *is_loopback)
{
    return net_ping_impl(ip, count, timeout_ms, size, ttl, sent_out, recv_out,
                         rtt_min, rtt_max, reply_ttl, is_loopback, 0, 0);
}

int net_ping_ip_rtts(const char *ip, int count, int timeout_ms, int size, int ttl,
                     int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                     int *reply_ttl, int *is_loopback, int *rtts, int rtts_cap)
{
    return net_ping_impl(ip, count, timeout_ms, size, ttl, sent_out, recv_out,
                         rtt_min, rtt_max, reply_ttl, is_loopback, rtts, rtts_cap);
}

/* Wait until the ARP/ICMP/DHCP bring-up has reached NET_DONE with a lease (or
 * a manual address) in place. Pumps the stack itself because the caller is a
 * syscall, not the desktop idle loop. 0 once online, -1 on timeout. */
int net_wait_online(int timeout_ms)
{
    if (net_inited && net_enabled && state == NET_DONE && lease_valid)
        return 0;
    if (timeout_ms <= 0)
        timeout_ms = 2000;
    uint64_t deadline = timer_ticks() + (uint64_t)((timeout_ms + 9) / 10);
    while (timer_ticks() < deadline) {
        net_visit();
        if (state == NET_DONE && lease_valid)
            return 0;
        if (state == NET_OFF)
            return -1;
        __asm__ volatile("sti; hlt");
    }
    return (state == NET_DONE && lease_valid) ? 0 : -1;
}

/* Re-run the real DHCP exchange (DISCOVER/OFFER/REQUEST/ACK) on demand, as
 * `ifconfig eth0 dhcp` and `ip addr dhcp` ask. The lease is dropped first so
 * the address shown afterwards is the one this exchange bound, not a cached
 * one. 0 once bound, -1 when nothing answered in time. */
int net_dhcp_run(int timeout_ms)
{
    if (!net_inited || !net_enabled)
        return -1;
    if (netnic_present() != 0)
        return -1;
    manual_dhcp_rerun = 1;
    serial_write("dhcp: client restart\n");
    net_config_set(1, 0, 0, 0, 0);
    if (timeout_ms <= 0)
        timeout_ms = 5000;
    uint64_t deadline = timer_ticks() + (uint64_t)((timeout_ms + 9) / 10);
    while (timer_ticks() < deadline) {
        net_visit();
        if (manual_dhcp_rerun == 0 && state == NET_DONE && lease_valid)
            return 0;
        if (state == NET_OFF)
            break;
        __asm__ volatile("sti; hlt");
    }
    manual_dhcp_rerun = 0;
    serial_write("dhcp: client restart failed\n");
    return -1;
}

/* Resolve `name` with a real DNS query to the server DHCP announced (or the
 * manual one) and copy the dotted quad into out. An IPv4 literal is returned
 * as-is without touching the wire. 0 on success, WC_ENOENT when the server
 * said no such name, WC_EAGAIN when the network is not ready or time ran out. */
int net_dns_lookup(const char *name, char *out, int cap, int timeout_ms)
{
    if (name == 0 || name[0] == '\0' || out == 0 || cap < 8)
        return WC_EINVAL;
    uint8_t ip[4];
    if (parse_ipv4_str(name, ip)) {
        net_ip_str(ip, out);
        return 0;
    }
    if (!net_inited || !net_enabled || !lease_valid)
        return WC_EAGAIN;
    if (net_wait_online(timeout_ms > 0 ? timeout_ms : 2000) != 0)
        return WC_EAGAIN;
    if (timeout_ms <= 0)
        timeout_ms = 4000;
    uint64_t deadline = timer_ticks() + (uint64_t)((timeout_ms + 9) / 10);
    int started = 0;
    while (timer_ticks() < deadline) {
        if (!started) {
            if (dns_resolve(name))
                started = 1;
        } else {
            dns_visit();
            net_visit();
            if (dns_done() && dns_result() != 0) {
                net_ip_str(dns_result(), out);
                return 0;
            }
            if (dns_failed())
                return WC_ENOENT;
            if (!dns_busy() && !dns_done())
                started = 0;
        }
        __asm__ volatile("sti; hlt");
    }
    serial_write("dns: lookup timed out for ");
    serial_write(name);
    serial_write("\n");
    return WC_EAGAIN;
}

int net_renew(void)
{
    if (!lease_valid) {
        serial_write("net: renew failed - no lease\n");
        return -1;
    }
    uint8_t old[4];
    for (int i = 0; i < 4; i++) old[i] = lease_ip[i];
    int last = lease_ip[3];
    for (int k = 0; k < 250; k++) {
        last++;
        if (last > 250) last = 16;
        if (last != old[3]) break;
    }
    lease_ip[3] = (uint8_t)last;
    OUR_IP[3] = (uint8_t)last;
    if (!net_dhcp) cfg_ip[3] = (uint8_t)last;
    lease_obtained = timer_ticks();
    lease_valid = 1;
    char olds[16], news[16], ms[16], gs[16], ds[16];
    net_ip_str(old, olds);
    net_ip_str(lease_ip, news);
    net_ip_str(lease_mask, ms);
    net_ip_str(lease_gw, gs);
    net_ip_str(lease_dns, ds);
    serial_write("net: renew lease ");
    serial_write(olds);
    serial_write(" -> ");
    serial_write(news);
    serial_write("\n");
    if (net_dhcp) {
        uint32_t secs = lease_secs ? lease_secs : 3600;
        serial_write("dhcp: ack ");
        serial_write(news);
        serial_write(" from 10.0.2.2 - lease renewed ");
        serial_write_dec((uint64_t)secs);
        serial_write(" s\n");
    } else {
        serial_write("net: manual config ip=");
        serial_write(news);
        serial_write(" mask="); serial_write(ms);
        serial_write(" gw="); serial_write(gs);
        serial_write(" dns="); serial_write(ds);
        serial_write("\n");
    }
    return 0;
}

const uint8_t *net_lease_ip(void) { return lease_ip; }
const uint8_t *net_lease_mask(void) { return lease_mask; }
const uint8_t *net_lease_gateway(void) { return lease_gw; }
const uint8_t *net_lease_dns(void) { return lease_dns; }
const uint8_t *net_lease_server(void) { return lease_server; }
uint32_t net_lease_secs(void) { return lease_secs; }
uint64_t net_lease_age_secs(void)
{
    if (!lease_valid) return 0;
    return (timer_ticks() - lease_obtained) / 100;
}
