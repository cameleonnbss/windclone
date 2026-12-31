/* WindClone — host unit test for the TCP state machine (0.1.848).
 *
 * Compiles the real src/kernel/net/tcp.c with tiny timer + NIC stubs and
 * drives it with hand-built Ethernet/IPv4/TCP frames. Covers:
 *   - handshake and normal data transfer;
 *   - retransmission of a lost segment after the RTO;
 *   - partial ACK (remaining bytes resent immediately, no RTO wait);
 *   - three duplicate ACKs (fast retransmit);
 *   - out-of-order segment (duplicate ACK for the expected sequence);
 *   - answer to a peer keep-alive probe (zero-payload seq = rcv_nxt - 1);
 *   - outbound keep-alive probes and timeout after KA_MAX_PROBES;
 *   - tcp_buffer_bytes()/tcp_active_count() accounting.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>

#include "tcp.h"

static int fails, checks;
static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) { fails++; printf("FAIL %s\n", name); }
}

static uint64_t ticks;

/* --- stubs for the kernel symbols tcp.c calls ------------------------- */

uint64_t timer_ticks(void) { return ticks; }

void serial_write(const char *s) { (void)s; }
void serial_write_dec(uint64_t v) { (void)v; }
void klog(const char *fmt, ...) { (void)fmt; }

static const uint8_t our_mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
static const uint8_t gw_mac[6]  = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };

void netnic_mac(uint8_t out[6])
{
    memcpy(out, our_mac, 6);
}

/* Derniere trame emise par la pile, pour les verifications. */
static uint8_t last_frame[2048];
static int last_len;

int netnic_tx(const uint8_t *frame, int len)
{
    if (len > (int)sizeof last_frame) len = (int)sizeof last_frame;
    memcpy(last_frame, frame, (size_t)len);
    last_len = len;
    return len;
}

int netnic_rx(uint8_t *out, int maxlen)
{
    (void)out; (void)maxlen;
    return 0;
}

/* --- helpers de trame ------------------------------------------------- */

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static uint16_t get16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

#define TCP_OFF 34
#define PAY_OFF 54

static uint8_t tx_flags(void) { return last_frame[TCP_OFF + 13]; }
static uint32_t tx_seq(void) { return get32(&last_frame[TCP_OFF + 4]); }
static uint32_t tx_ack(void) { return get32(&last_frame[TCP_OFF + 8]); }
static int tx_plen(void)
{
    int total = get16(&last_frame[16]);
    int hlen = (last_frame[TCP_OFF + 12] >> 4) * 4;
    int plen = total - 20 - hlen;
    return plen < 0 ? 0 : plen;
}

/* Fabrique une trame pair -> nous (Ethernet/IPv4/TCP, sans checksum : le
 * parseur de tcp.c ne le verifie pas). */
static void peer_frame(uint8_t *f, uint8_t flags, uint32_t seq, uint32_t ack,
                       const uint8_t *payload, int plen, uint16_t dport)
{
    memset(f, 0, (size_t)(54 + plen));
    memcpy(f, our_mac, 6);
    memcpy(f + 6, gw_mac, 6);
    f[12] = 0x08; f[13] = 0x00;
    f[14] = 0x45;
    put16(&f[16], (uint16_t)(40 + plen));
    put16(&f[18], 0x0001);
    put16(&f[20], 0x4000);
    f[22] = 64; f[23] = 0x06;
    /* pair 10.0.2.2 -> nous 10.0.2.15 */
    f[26] = 10; f[27] = 0; f[28] = 2; f[29] = 2;
    f[30] = 10; f[31] = 0; f[32] = 2; f[33] = 15;
    uint8_t *t = &f[TCP_OFF];
    put16(&t[0], 8080);
    put16(&t[2], dport);
    put32(&t[4], seq);
    put32(&t[8], ack);
    t[12] = 0x50;
    t[13] = flags;
    put16(&t[14], 8000);
    if (plen > 0)
        memcpy(&f[PAY_OFF], payload, (size_t)plen);
}

static void inject(uint8_t flags, uint32_t seq, uint32_t ack,
                   const uint8_t *payload, int plen, uint16_t dport)
{
    uint8_t f[1600];
    peer_frame(f, flags, seq, ack, payload, plen, dport);
    tcp_input(f, 54 + plen);
}

/* Ouvre une connexion cliente et termine la poignee de main. */
static int connect_one(uint32_t peer_iss, uint32_t *snd, uint32_t *rcv,
                       uint16_t *dport)
{
    static const uint8_t our_ip[4] = { 10, 0, 2, 15 };
    static const uint8_t peer_ip[4] = { 10, 0, 2, 2 };
    int h = tcp_open(our_ip, peer_ip, gw_mac, 8080);
    if (h < 0) return -1;
    tcp_pump_all();                          /* SYN */
    if (!(tx_flags() & 0x02)) return -1;
    uint32_t iss = tx_seq();
    *dport = tcp_local_port_conn(h);
    inject(0x12, peer_iss, iss + 1, NULL, 0, *dport);  /* SYN|ACK */
    if (!tcp_connected_conn(h)) return -1;
    *snd = iss + 1;
    *rcv = peer_iss + 1;
    return h;
}

int main(void)
{
    static const uint8_t our_ip[4] = { 10, 0, 2, 15 };
    static const uint8_t peer_ip[4] = { 10, 0, 2, 2 };
    uint8_t data[2800], buf[64];
    uint32_t snd, rcv;
    uint16_t dport;

    /* ---- 1. poignee de main + perte de segment / RTO ---- */
    ticks = 100;
    int h = connect_one(5000, &snd, &rcv, &dport);
    ok(h >= 0, "handshake: connection established");
    ok((tx_flags() & 0x10) && tx_ack() == rcv,
       "handshake: final ACK carries peer seq+1");
    ok(tcp_active_count() == 1 && tcp_buffer_bytes() == 16384 + 8192,
       "accounting: one active connection owns its RX+TX buffers");

    for (int i = 0; i < (int)sizeof data; i++)
        data[i] = (uint8_t)(i * 7 + 3);
    ok(tcp_send_conn(h, data, (int)sizeof data) == (int)sizeof data,
       "send: 2800 bytes queued");
    tcp_pump_all();
    ok((tx_flags() & 0x18) == 0x18 && tx_seq() == snd && tx_plen() == 1400,
       "send: first 1400-byte segment leaves with seq=snd_una");
    ok(memcmp(&last_frame[PAY_OFF], data, 1400) == 0,
       "send: payload matches ring bytes 0..1399");

    /* Pas de renvoi avant le RTO. */
    ticks += 19;
    last_len = 0;
    tcp_pump_all();
    ok(last_len == 0, "RTO: no retransmission before 20 ticks");

    /* Le segment est perdu : au RTO, meme sequence et meme charge. */
    ticks += 1;
    tcp_pump_all();
    ok(last_len > 0 && (tx_flags() & 0x18) == 0x18 &&
       tx_seq() == snd && tx_plen() == 1400,
       "RTO: lost segment retransmitted with same seq");
    ok(memcmp(&last_frame[PAY_OFF], data, 1400) == 0,
       "RTO: retransmitted payload identical");

    /* ACK du premier segment : le second part aussitot. */
    inject(0x10, rcv, snd + 1400, NULL, 0, dport);
    tcp_pump_all();
    ok((tx_flags() & 0x18) == 0x18 && tx_seq() == snd + 1400 &&
       tx_plen() == 1400,
       "ACK: next queued segment sent (seq=snd_una+1400)");
    ok(memcmp(&last_frame[PAY_OFF], data + 1400, 1400) == 0,
       "ACK: second segment carries ring bytes 1400..2799");

    /* ---- 2. hors-sequence, donnees normales, sonde keep-alive du pair ---- */
    const uint8_t bad[5] = { 'b', 'a', 'd', '!', '!' };
    last_len = 0;
    inject(0x18, rcv + 100, snd + 1400, bad, 5, dport);
    ok(last_len > 0 && (tx_flags() & 0x10) && tx_plen() == 0 &&
       tx_ack() == rcv,
       "out-of-order: duplicate ACK for expected rcv_nxt");
    ok(tcp_read_conn(h, buf, (int)sizeof buf) == 0,
       "out-of-order: payload not delivered to the application");

    const uint8_t hello[5] = { 'h', 'e', 'l', 'l', 'o' };
    last_len = 0;
    inject(0x18, rcv, snd + 1400, hello, 5, dport);
    ok(last_len > 0 && (tx_flags() & 0x10) && tx_ack() == rcv + 5,
       "in-order: ACK advances rcv_nxt by 5");
    int nr = tcp_read_conn(h, buf, (int)sizeof buf);
    ok(nr == 5 && memcmp(buf, hello, 5) == 0,
       "in-order: application reads the 5 bytes");
    rcv += 5;
    inject(0x10, rcv, snd + 2800, NULL, 0, dport);   /* solde le 2e segment */

    /* Sonde keep-alive du pair : seq = rcv_nxt - 1, zero octet. */
    last_len = 0;
    inject(0x10, rcv - 1, snd + 2800, NULL, 0, dport);
    ok(last_len > 0 && (tx_flags() & 0x10) && tx_plen() == 0 &&
       tx_ack() == rcv,
       "keep-alive probe from peer answered with ACK");

    /* ---- 3. sondes keep-alive sortantes puis abandon ---- */
    ticks += 999;                            /* toujours sous le seuil */
    last_len = 0;
    tcp_pump_all();
    ok(last_len == 0, "keep-alive: silent before KA_IDLE_TICKS");
    ticks += 1;
    tcp_pump_all();
    ok(last_len > 0 && (tx_flags() & 0x10) && tx_plen() == 0 &&
       tx_seq() == snd + 2800 - 1,
       "keep-alive: zero-payload probe with seq=snd_nxt-1");
    /* Le pair repond : la connexion reste etablie, compteur remis a zero. */
    inject(0x10, rcv, snd + 2800, NULL, 0, dport);
    ok(tcp_connected_conn(h) && !tcp_failed_conn(h),
       "keep-alive: peer answer keeps connection alive");
    int probes = 0;
    for (int i = 0; i < 30 && !tcp_failed_conn(h); i++) {
        ticks += 100;
        last_len = 0;
        tcp_pump_all();
        if (last_len > 0 && (tx_flags() & 0x10) && tx_plen() == 0)
            probes++;
    }
    ok(tcp_failed_conn(h), "keep-alive: timeout fails the connection");
    ok(probes == 5, "keep-alive: exactly KA_MAX_PROBES (5) probes sent");

    /* ---- 4. ACK partiel et 3 ACK dupliques (fast retransmit) ---- */
    uint32_t s2, r2;
    uint16_t d2;
    ticks = 10000;
    int h2 = connect_one(9000, &s2, &r2, &d2);
    ok(h2 >= 0, "conn2: handshake");

    ok(tcp_send_conn(h2, data, 1000) == 1000, "conn2: 1000 bytes queued");
    tcp_pump_all();
    ok((tx_flags() & 0x18) == 0x18 && tx_seq() == s2 && tx_plen() == 1000,
       "conn2: first segment seq=s2");

    /* ACK partiel de 400 octets : seuls 600 restent en vol et repartent
     * immediatement, avec la bonne tranche de l'anneau. */
    last_len = 0;
    inject(0x10, r2, s2 + 400, NULL, 0, d2);
    tcp_pump_all();
    ok(last_len > 0 && (tx_flags() & 0x18) == 0x18 &&
       tx_seq() == s2 + 400 && tx_plen() == 600,
       "partial ACK: remaining 600 bytes resent at ack=seq=s2+400");
    ok(memcmp(&last_frame[PAY_OFF], data + 400, 600) == 0,
       "partial ACK: resent payload is ring bytes 400..999");

    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* solde le reste */

    ok(tcp_send_conn(h2, data, 1000) == 1000, "conn2: next 1000 bytes queued");
    tcp_pump_all();
    ok((tx_flags() & 0x18) == 0x18 && tx_seq() == s2 + 1000 &&
       tx_plen() == 1000,
       "conn2: new segment after full ACK");
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 1er ACK duplique */
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 2e */
    last_len = 0;
    tcp_pump_all();
    ok(last_len == 0, "dup ACK: no retransmission after only 2 duplicates");
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 3e -> fast retransmit */
    tcp_pump_all();
    ok(last_len > 0 && (tx_flags() & 0x18) == 0x18 &&
       tx_seq() == s2 + 1000 && tx_plen() == 1000,
       "3 duplicate ACKs: immediate fast retransmit without RTO");
    ok(memcmp(&last_frame[PAY_OFF], data, 1000) == 0,
       "fast retransmit: payload identical");

    (void)our_ip; (void)peer_ip;

    if (fails) {
        printf("tcp_test: %d/%d checks failed\n", fails, checks);
        return 1;
    }
    printf("tcp_test: %d checks ok\n", checks);
    return 0;
}
