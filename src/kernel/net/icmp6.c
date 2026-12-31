/* WindClone — ICMPv6 echo ("ping -6"), lot 17.
 *
 * The IPv4 stack in net.c is untouched: this file speaks IPv6 on the e1000
 * directly, polling the receive ring the same way net_ping_ip() does. What it
 * really sends and checks:
 *  - an ICMPv6 Neighbor Solicitation (type 135) to the solicited-node
 *    multicast address, then a Neighbor Advertisement (type 136) parsed for the
 *    target link-layer address option (type 2) or the Ethernet source;
 *  - an ICMPv6 Echo Request (type 128) with the IPv6 pseudo-header checksum,
 *    answered by an Echo Reply (type 129) whose checksum, addresses, id and
 *    sequence are verified;
 *  - for ::1, the request is turned into the reply by a byte-level exchange
 *    and parsed by the very same matcher (is_loopback=1).
 *
 * QEMU SLIRP's default IPv6 network is fec0::/64 with the host at fec0::2
 * (qemu-system docs, ipv6-net default fec0::/64, ipv6-host default xxxx::2).
 * The guest takes fec0::15 for fec0::/64 destinations and an EUI-64 link-local
 * address for fe80::/10 destinations; libslirp answers NDP and local ICMPv6
 * echo, while external ICMPv6 is not supported by SLIRP.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "icmp6.h"
#include "netnic.h"
#include "net.h"
#include "timer.h"
#include "serial.h"
#include "string.h"

#define ICMP6_NDP_NS      135
#define ICMP6_NDP_NA      136
#define ICMP6_ECHO_REQ    128
#define ICMP6_ECHO_REP    129
#define ICMP6_HDR_LEN     8
#define ICMP6_PAYLOAD_MAX 1024

static uint16_t icmp6_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
    return v;
}

static uint16_t icmp6_get16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* One's-complement sum helper over an even/odd byte range. */
static uint32_t icmp6_sum_words(uint32_t sum, const uint8_t *p, int n)
{
    int i = 0;
    while (i + 1 < n) {
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
        i += 2;
    }
    if (i < n)
        sum += (uint32_t)p[i] << 8;
    return sum;
}

static uint16_t icmp6_fold(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

/* ICMPv6 checksum over the IPv6 pseudo-header (RFC 8200 8.1) and message. */
static uint16_t icmp6_cksum(const uint8_t src[16], const uint8_t dst[16],
                            const uint8_t *msg, int len)
{
    uint32_t sum = 0;
    sum = icmp6_sum_words(sum, src, 16);
    sum = icmp6_sum_words(sum, dst, 16);
    sum += (uint32_t)((len >> 16) & 0xFFFF);
    sum += (uint32_t)(len & 0xFFFF);
    sum += 58u;                       /* next header: ICMPv6 */
    sum = icmp6_sum_words(sum, msg, len);
    return icmp6_fold(sum);
}

static int icmp6_memcmp(const uint8_t *a, const uint8_t *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 1;
    return 0;
}

static int icmp6_memeq(const uint8_t *a, const uint8_t *b, int n)
{
    return icmp6_memcmp(a, b, n) == 0;
}

/* Parse an IPv6 literal: hex groups separated by ':', at most one "::".
 * Does not accept brackets, zone ids or an embedded dotted quad: the shell
 * passes a literal that is already split from options. */
int ipv6_ping_parse(const char *s, uint8_t out[16])
{
    uint16_t words[8];
    int nw = 0, gap = -1;
    if (s == NULL || s[0] == '\0')
        return 0;
    const char *p = s;
    if (p[0] == ':' && p[1] == ':') {
        gap = 0;
        p += 2;
        if (*p == '\0') {
            for (int i = 0; i < 16; i++) out[i] = 0;
            out[15] = 0;
            return 0;                 /* "::" alone is unspecified, refuse */
        }
    } else if (p[0] == ':') {
        return 0;
    }
    while (*p != '\0') {
        if (nw >= 8)
            return 0;
        uint32_t v = 0;
        int digits = 0;
        while (*p != '\0' && *p != ':') {
            char c = *p;
            int d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return 0;
            v = (v << 4) | (uint32_t)d;
            digits++;
            if (digits > 4)
                return 0;
            p++;
        }
        if (digits == 0)
            return 0;
        words[nw++] = (uint16_t)v;
        if (*p == ':') {
            p++;
            if (*p == ':') {
                if (gap >= 0)
                    return 0;
                gap = nw;
                p++;
                if (*p == '\0')
                    break;
            } else if (*p == '\0') {
                return 0;             /* trailing single ':' */
            }
        }
    }
    if (gap < 0 && nw != 8)
        return 0;
    if (gap >= 0 && nw >= 8)
        return 0;
    for (int i = 0; i < 16; i++) out[i] = 0;
    int at = 0;
    for (int i = 0; i < nw; i++) {
        if (gap >= 0 && i == gap)
            at = 8 - (nw - gap);
        int w = (gap >= 0 && i >= gap) ? at + (i - gap) : i;
        out[w * 2] = (uint8_t)(words[i] >> 8);
        out[w * 2 + 1] = (uint8_t)(words[i] & 0xFF);
    }
    return 1;
}

static int icmp6_is_loopback(const uint8_t a[16])
{
    for (int i = 0; i < 15; i++)
        if (a[i] != 0)
            return 0;
    return a[15] == 1;
}

static int icmp6_is_multicast(const uint8_t a[16])
{
    return a[0] == 0xFF;
}

static int icmp6_is_linklocal(const uint8_t a[16])
{
    return a[0] == 0xFE && (a[1] & 0xC0) == 0x80;
}

/* Build the Ethernet + IPv6 + ICMPv6 header, fill the checksum. */
static int icmp6_build(uint8_t *f, const uint8_t dst_mac[6],
                       const uint8_t src_mac[6], const uint8_t src_ip[16],
                       const uint8_t dst_ip[16], int payload_len,
                       uint8_t type)
{
    int icmp_len = ICMP6_HDR_LEN + payload_len;
    int ip_payload = icmp_len;
    int total = 14 + 40 + ip_payload;
    for (int i = 0; i < 6; i++) f[i] = dst_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = src_mac[i];
    f[12] = 0x86; f[13] = 0xDD;
    uint8_t *ip = f + 14;
    ip[0] = 0x60; ip[1] = 0; ip[2] = 0; ip[3] = 0;
    icmp6_put16(ip + 4, (uint16_t)ip_payload);
    ip[6] = 58;                       /* ICMPv6 */
    ip[7] = 64;                       /* hop limit */
    for (int i = 0; i < 16; i++) ip[8 + i] = src_ip[i];
    for (int i = 0; i < 16; i++) ip[24 + i] = dst_ip[i];
    uint8_t *ic = ip + 40;
    ic[0] = type;
    ic[1] = 0;
    icmp6_put16(ic + 2, 0);
    for (int i = 0; i < payload_len; i++)
        ic[ICMP6_HDR_LEN + i] = (uint8_t)((i * 7 + 3) & 0xFF);
    return total;
}

/* NS: payload = 4 reserved + 16 target + 8 option (src LL address). */
static int icmp6_build_ns(uint8_t *f, const uint8_t src_mac[6],
                          const uint8_t src_ip[16], const uint8_t target[16])
{
    uint8_t mcast[6];
    mcast[0] = 0x33; mcast[1] = 0x33;
    mcast[2] = 0xFF;
    mcast[3] = target[13];
    mcast[4] = target[14];
    mcast[5] = target[15];
    uint8_t snode[16];
    for (int i = 0; i < 16; i++) snode[i] = 0;
    snode[0] = 0xFF; snode[1] = 0x02;
    snode[11] = 0x01;
    snode[12] = 0xFF;
    snode[13] = target[13];
    snode[14] = target[14];
    snode[15] = target[15];
    int total = icmp6_build(f, mcast, src_mac, src_ip, snode, 24, ICMP6_NDP_NS);
    f[14 + 7] = 255;                  /* RFC 4861: NDP hop limit must be 255 */
    uint8_t *ic = f + 14 + 40;
    for (int i = 0; i < 4; i++) ic[4 + i] = 0;
    for (int i = 0; i < 16; i++) ic[8 + i] = target[i];
    ic[24] = 1;                       /* source link-layer address */
    ic[25] = 1;                       /* length in units of 8 bytes */
    for (int i = 0; i < 6; i++) ic[26 + i] = src_mac[i];
    uint16_t c = icmp6_cksum(src_ip, snode, ic, 32);
    icmp6_put16(ic + 2, c);
    return total;
}

/* Match a Neighbor Advertisement for `target`; extract the LL address. */
static int icmp6_ndp_reply(const uint8_t *f, int n, const uint8_t target[16],
                           uint8_t mac_out[6])
{
    if (n < 14 + 40 + 24) return 0;
    if (!(f[12] == 0x86 && f[13] == 0xDD)) return 0;
    const uint8_t *ip = f + 14;
    if ((ip[0] >> 4) != 6) return 0;
    if (ip[6] != 58) return 0;
    int plen = icmp6_get16(ip + 4);
    if (plen < 24 || n < 14 + 40 + plen) return 0;
    const uint8_t *ic = ip + 40;
    if (ic[0] != ICMP6_NDP_NA || ic[1] != 0) return 0;
    if (!icmp6_memeq(ic + 8, target, 16)) return 0;
    if (icmp6_cksum(ip + 8, ip + 24, ic, plen) != 0) return 0;
    int mac_found = 0;
    int off = 24;
    while (off + 2 <= plen) {
        int type = ic[off], len = ic[off + 1] * 8;
        if (len <= 0 || off + len > plen) break;
        if (type == 2 && len >= 8) {
            for (int i = 0; i < 6; i++) mac_out[i] = ic[off + 2 + i];
            mac_found = 1;
            break;
        }
        off += len;
    }
    if (!mac_found)
        for (int i = 0; i < 6; i++) mac_out[i] = f[6 + i];
    return 1;
}

/* Resolve `target` to a MAC with real NDP (up to 3 solicitations). */
static int icmp6_resolve(const uint8_t src_ip[16], const uint8_t target[16],
                         const uint8_t our_mac[6], uint8_t mac_out[6],
                         int timeout_ms)
{
    static uint8_t fb[128], rb[1600];
    int len = icmp6_build_ns(fb, our_mac, src_ip, target);
    uint64_t wait_ticks = (uint64_t)(timeout_ms / 10);
    if (wait_ticks < 20) wait_ticks = 20;
    for (int tries = 0; tries < 3; tries++) {
        if (netnic_tx(fb, len) < 0) return -3;
        uint64_t t0 = timer_ticks();
        uint64_t deadline = t0 + wait_ticks;
        for (;;) {
            int n = netnic_rx(rb, (int)sizeof rb);
            if (n > 0 && icmp6_ndp_reply(rb, n, target, mac_out))
                return 1;
            if (timer_ticks() >= deadline) break;
            __asm__ volatile("sti; hlt");
        }
    }
    return 0;
}

static int icmp6_parse_reply(const uint8_t *f, int n, const uint8_t peer[16],
                             const uint8_t local[16], uint16_t ident,
                             uint16_t seqn, int *hop_out, int *bytes_out)
{
    if (n < 14 + 40 + 8) return 0;
    if (!(f[12] == 0x86 && f[13] == 0xDD)) return 0;
    const uint8_t *ip = f + 14;
    if ((ip[0] >> 4) != 6) return 0;
    if (ip[6] != 58) return 0;
    int plen = icmp6_get16(ip + 4);
    if (plen < 8 || n < 14 + 40 + plen) return 0;
    if (!icmp6_memeq(ip + 8, peer, 16) || !icmp6_memeq(ip + 24, local, 16))
        return 0;
    const uint8_t *ic = ip + 40;
    if (ic[0] != ICMP6_ECHO_REP || ic[1] != 0) return 0;
    if (icmp6_get16(ic + 4) != ident) return 0;
    if (icmp6_get16(ic + 6) != seqn) return 0;
    if (icmp6_cksum(ip + 8, ip + 24, ic, plen) != 0) return 0;
    *hop_out = ip[7];
    *bytes_out = plen - ICMP6_HDR_LEN;
    return 1;
}

int net_ping_ip6(const char *addr, int count, int timeout_ms, int size,
                 int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                 int *hop_limit, int *is_loopback)
{
    uint8_t dst[16];
    if (!ipv6_ping_parse(addr, dst)) return -1;
    if (sent_out) *sent_out = 0;
    if (recv_out) *recv_out = 0;
    if (rtt_min) *rtt_min = 0;
    if (rtt_max) *rtt_max = 0;
    if (hop_limit) *hop_limit = 0;
    if (is_loopback) *is_loopback = 0;
    if (count < 1) count = 1;
    if (count > 10) count = 10;
    if (timeout_ms < 10) timeout_ms = 10;
    if (size < 0) size = 0;
    if (size > ICMP6_PAYLOAD_MAX) size = ICMP6_PAYLOAD_MAX;

    int loop = icmp6_is_loopback(dst);
    if (is_loopback) *is_loopback = loop;

    static uint8_t src[16];
    memset(src, 0, 16);
    static uint8_t peer_mac[6];
    static uint8_t our_mac[6];
    for (int i = 0; i < 6; i++) { peer_mac[i] = 0; our_mac[i] = 0; }

    if (loop) {
        src[15] = 1;
    } else {
        if (!net_link_up()) return -2;
        if (netnic_present() != 0) return -2;
        netnic_mac(our_mac);
        if (icmp6_is_linklocal(dst)) {
            src[0] = 0xFE; src[1] = 0x80;
            src[8] = (uint8_t)(our_mac[0] ^ 0x02);
            src[9] = our_mac[1];
            src[10] = our_mac[2];
            src[11] = 0xFF;
            src[12] = 0xFE;
            src[13] = our_mac[3];
            src[14] = our_mac[4];
            src[15] = our_mac[5];
        } else {
            src[0] = 0xFE; src[1] = 0xC0;
            src[15] = 0x15;           /* QEMU SLIRP fec0::/64 guest */
        }
        if (icmp6_is_multicast(dst)) {
            peer_mac[0] = 0x33; peer_mac[1] = 0x33;
            peer_mac[2] = dst[12]; peer_mac[3] = dst[13];
            peer_mac[4] = dst[14]; peer_mac[5] = dst[15];
        } else {
            int rr = icmp6_resolve(src, dst, our_mac, peer_mac, timeout_ms);
            if (rr < 0) return -3;
            if (rr == 0) {
                /* On-link in SLIRP's fec0::/64 means directly reachable; any
                 * other destination is sent to the SLIRP default gateway
                 * fec0::2 resolved by the same NDP exchange. */
                if (dst[0] == 0xFE && dst[1] == 0xC0)
                    return -2;
                uint8_t gw[16];
                memset(gw, 0, 16);
                gw[0] = 0xFE; gw[1] = 0xC0; gw[15] = 2;
                if (icmp6_resolve(src, gw, our_mac, peer_mac, timeout_ms) <= 0)
                    return -2;
            }
        }
    }

    static uint8_t fb[14 + 40 + ICMP6_HDR_LEN + ICMP6_PAYLOAD_MAX];
    static uint8_t rb[14 + 40 + ICMP6_HDR_LEN + ICMP6_PAYLOAD_MAX + 64];
    uint16_t ident = 0x5743;
    int sent = 0, recv = 0, rmin = 0, rmax = 0, last_hop = 0;
    uint64_t wait_ticks = (uint64_t)(timeout_ms / 10);
    if (wait_ticks < 2) wait_ticks = 2;

    for (int s = 1; s <= count; s++) {
        int len = icmp6_build(fb, peer_mac, our_mac, src, dst, size,
                              ICMP6_ECHO_REQ);
        uint8_t *ip = fb + 14;
        uint8_t *ic = ip + 40;
        icmp6_put16(ic + 4, ident);
        icmp6_put16(ic + 6, (uint16_t)s);
        icmp6_put16(ic + 2, 0);
        icmp6_put16(ic + 2, icmp6_cksum(src, dst, ic, ICMP6_HDR_LEN + size));
        if (!loop && netnic_tx(fb, len) < 0) return -3;
        sent++;
        uint64_t t0 = timer_ticks();
        uint64_t deadline = t0 + wait_ticks;
        int got = 0, hop_r = 0, bytes_r = 0;
        for (;;) {
            int n = 0;
            if (loop) {
                for (int i = 0; i < len; i++) rb[i] = fb[i];
                /* reply: swap addresses, turn type 128 into 129, redo ICMPv6 checksum */
                for (int i = 0; i < 16; i++) {
                    rb[14 + 8 + i] = dst[i];
                    rb[14 + 24 + i] = src[i];
                }
                uint8_t *ric = rb + 14 + 40;
                ric[0] = ICMP6_ECHO_REP;
                icmp6_put16(ric + 2, 0);
                icmp6_put16(ric + 2, icmp6_cksum(dst, src, ric, ICMP6_HDR_LEN + size));
                n = len;
            } else {
                n = netnic_rx(rb, (int)sizeof rb);
            }
            if (n > 0 && icmp6_parse_reply(rb, n, dst, src, ident, (uint16_t)s,
                                           &hop_r, &bytes_r)) {
                got = 1;
                break;
            }
            if (loop || timer_ticks() >= deadline) break;
            __asm__ volatile("sti; hlt");
        }
        if (got) {
            uint64_t dt = (timer_ticks() - t0) * 10;
            int rtt = (int)dt;
            if (recv == 0 || rtt < rmin) rmin = rtt;
            if (recv == 0 || rtt > rmax) rmax = rtt;
            recv++;
            last_hop = hop_r;
            (void)bytes_r;
        }
    }
    if (sent_out) *sent_out = sent;
    if (recv_out) *recv_out = recv;
    if (rtt_min) *rtt_min = rmin;
    if (rtt_max) *rtt_max = rmax;
    if (hop_limit) *hop_limit = last_hop;
    serial_write("icmp6: ");
    serial_write(loop ? "loopback ::1" : "wire");
    serial_write(" sent=");
    serial_write_dec((uint64_t)sent);
    serial_write(" recv=");
    serial_write_dec((uint64_t)recv);
    serial_write("\n");
    return 0;
}
