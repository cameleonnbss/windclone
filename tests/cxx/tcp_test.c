/* WindClone — host unit test for the TCP state machine (0.1.883).
 *
 * Compiles the real src/kernel/net/tcp.c with tiny timer + NIC stubs and
 * drives it with hand-built Ethernet/IPv4/TCP frames. Covers:
 *   - handshake and normal data transfer;
 *   - sliding window: several segments leave in one pump, bounded by the
 *     peer window; retransmission (go-back-N) after RTO and after 3 dup ACKs;
 *   - delayed ACK: one segment waits (max 1 tick), two segments ACK at once,
 *     application reads send a window update, out-of-order segment gets a
 *     duplicate ACK immediately;
 *   - answer to a peer keep-alive probe, outbound keep-alive probes/timeout;
 *   - tcp_buffer_bytes()/tcp_active_count() accounting with 32 KiB buffers.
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
void proc_net_wake(void) { }

static const uint8_t our_mac[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
static const uint8_t gw_mac[6]  = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };

void netnic_mac(uint8_t out[6])
{
    memcpy(out, our_mac, 6);
}

/* Derniere trame emise et journal des trames pour verifier un pump
 * multi-segments. */
static uint8_t last_frame[2048];
static int last_len;
#define TX_LOG_MAX 128
struct tx_entry { uint8_t frame[2048]; int len; };
static struct tx_entry tx_log[TX_LOG_MAX];
static int tx_count;

int netnic_tx(const uint8_t *frame, int len)
{
    if (len > (int)sizeof last_frame) len = (int)sizeof last_frame;
    memcpy(last_frame, frame, (size_t)len);
    last_len = len;
    if (tx_count < TX_LOG_MAX) {
        memcpy(tx_log[tx_count].frame, frame, (size_t)len);
        tx_log[tx_count].len = len;
    }
    tx_count++;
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

static uint16_t peer_wnd = 32768;

static uint8_t tx_flags(void) { return last_frame[TCP_OFF + 13]; }
static uint32_t tx_seq(void) { return get32(&last_frame[TCP_OFF + 4]); }
static uint32_t tx_ack(void) { return get32(&last_frame[TCP_OFF + 8]); }
static int frame_plen(const uint8_t *f)
{
    int total = get16(&f[16]);
    int hlen = (f[TCP_OFF + 12] >> 4) * 4;
    int plen = total - 20 - hlen;
    return plen < 0 ? 0 : plen;
}
static uint8_t log_flags(int i) { return tx_log[i].frame[TCP_OFF + 13]; }
static uint32_t log_seq(int i) { return get32(&tx_log[i].frame[TCP_OFF + 4]); }
static uint32_t log_ack(int i) { return get32(&tx_log[i].frame[TCP_OFF + 8]); }
static int log_plen(int i) { return frame_plen(tx_log[i].frame); }

static void tx_reset(void) { tx_count = 0; last_len = 0; }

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
    put16(&t[14], peer_wnd);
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
    uint8_t data[6000], buf[64];
    uint32_t snd, rcv;
    uint16_t dport;

    /* ---- 1. poignee de main, fenetre glissante, RTO go-back-N ---- */
    ticks = 100;
    peer_wnd = 32768;
    tx_reset();
    int h = connect_one(5000, &snd, &rcv, &dport);
    ok(h >= 0, "handshake: connection established");
    ok((tx_flags() & 0x10) && tx_ack() == rcv,
       "handshake: final ACK carries peer seq+1");
    ok(tcp_active_count() == 1 && tcp_buffer_bytes() == 32768 + 32768,
       "accounting: one active connection owns its RX+TX buffers");

    for (int i = 0; i < (int)sizeof data; i++)
        data[i] = (uint8_t)(i * 7 + 3);
    tx_reset();
    ok(tcp_send_conn(h, data, 2800) == 2800,
       "send: 2800 bytes queued");
    tcp_pump_all();
    ok(tx_count == 2,
       "window: 2800 bytes leave as two segments in one pump");
    ok((log_flags(0) & 0x18) == 0x18 && log_seq(0) == snd &&
       log_plen(0) == 1400,
       "window: first segment seq=snd_una len=1400");
    ok(memcmp(&tx_log[0].frame[PAY_OFF], data, 1400) == 0,
       "window: first payload matches ring bytes 0..1399");
    ok((log_flags(1) & 0x18) == 0x18 && log_seq(1) == snd + 1400 &&
       log_plen(1) == 1400,
       "window: second segment seq=snd+1400 len=1400");
    ok(memcmp(&tx_log[1].frame[PAY_OFF], data + 1400, 1400) == 0,
       "window: second payload matches ring bytes 1400..2799");

    /* Pas de renvoi avant le RTO. */
    ticks += 19;
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 0, "RTO: no retransmission before 20 ticks");

    /* Le vol est perdu : go-back-N depuis snd_una au RTO. */
    ticks += 1;
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 2, "RTO: both unacked segments resent");
    ok((log_flags(0) & 0x18) == 0x18 && log_seq(0) == snd &&
       log_plen(0) == 1400,
       "RTO: first retransmission seq=snd_una len=1400");
    ok(memcmp(&tx_log[0].frame[PAY_OFF], data, 1400) == 0,
       "RTO: retransmitted payload identical");
    tx_reset();
    inject(0x10, rcv, snd + 1400, NULL, 0, dport);
    tcp_pump_all();
    ok(tx_count == 0, "ACK first segment: second already in flight, no resend");
    inject(0x10, rcv, snd + 2800, NULL, 0, dport);
    tcp_pump_all();
    ok(tx_count == 0, "ACK full flight: tx quiescent");

    /* ---- 2. ACK differe, lecture/window update, hors-sequence ---- */
    const uint8_t hello[5] = { 'h', 'e', 'l', 'l', 'o' };
    tx_reset();
    inject(0x18, rcv, snd + 2800, hello, 5, dport);
    ok(tx_count == 0, "delayed ACK: first segment does not ACK immediately");
    tcp_pump_all();
    ok(tx_count == 0, "delayed ACK: still held before one tick");
    ticks += 1;
    tcp_pump_all();
    ok(tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0 &&
       log_ack(0) == rcv + 5,
       "delayed ACK: one tick deadline sends ACK for received data");
    int nr = tcp_read_conn(h, buf, (int)sizeof buf);
    ok(nr == 5 && memcmp(buf, hello, 5) == 0,
       "in-order: application reads the 5 bytes");
    ok(tx_count == 1, "window update: no extra ACK while window already wide");
    rcv += 5;

    /* Deux segments consecutifs : ACK immediat du second. */
    const uint8_t p1[5] = { 'a', 'b', 'c', 'd', 'e' };
    const uint8_t p2[3] = { 'f', 'g', 'h' };
    tx_reset();
    inject(0x18, rcv, snd + 2800, p1, 5, dport);
    ok(tx_count == 0, "delayed ACK: segment 1 pending");
    inject(0x18, rcv + 5, snd + 2800, p2, 3, dport);
    ok(tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0 &&
       log_ack(0) == rcv + 8,
       "delayed ACK: every 2 segments sends one cumulative ACK");
    nr = tcp_read_conn(h, buf, (int)sizeof buf);
    ok(nr == 8 && memcmp(buf, p1, 5) == 0 && memcmp(buf + 5, p2, 3) == 0,
       "in-order: both segments delivered in order");
    rcv += 8;

    const uint8_t bad[5] = { 'b', 'a', 'd', '!', '!' };
    tx_reset();
    inject(0x18, rcv + 100, snd + 2800, bad, 5, dport);
    ok(tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0 &&
       log_ack(0) == rcv,
       "out-of-order: duplicate ACK for expected rcv_nxt");
    ok(tcp_read_conn(h, buf, (int)sizeof buf) == 0,
       "out-of-order: payload not delivered to the application");

    /* Sonde keep-alive du pair : seq = rcv_nxt - 1, zero octet. */
    tx_reset();
    inject(0x10, rcv - 1, snd + 2800, NULL, 0, dport);
    ok(tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0 &&
       log_ack(0) == rcv,
       "keep-alive probe from peer answered with ACK");

    /* ---- 3. sondes keep-alive sortantes puis abandon ---- */
    ticks += 999;                            /* toujours sous le seuil */
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 0, "keep-alive: silent before KA_IDLE_TICKS");
    ticks += 1;
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0 &&
       log_seq(0) == snd + 2800 - 1,
       "keep-alive: zero-payload probe with seq=snd_nxt-1");
    /* Le pair repond : la connexion reste etablie, compteur remis a zero. */
    inject(0x10, rcv, snd + 2800, NULL, 0, dport);
    ok(tcp_connected_conn(h) && !tcp_failed_conn(h),
       "keep-alive: peer answer keeps connection alive");
    int probes = 0;
    for (int i = 0; i < 30 && !tcp_failed_conn(h); i++) {
        ticks += 100;
        tx_reset();
        tcp_pump_all();
        if (tx_count == 1 && (log_flags(0) & 0x10) && log_plen(0) == 0)
            probes++;
    }
    ok(tcp_failed_conn(h), "keep-alive: timeout fails the connection");
    ok(probes == 5, "keep-alive: exactly KA_MAX_PROBES (5) probes sent");

    /* ---- 4. ACK partiel, 3 ACK dupliques, fenetre pair ---- */
    uint32_t s2, r2;
    uint16_t d2;
    ticks = 10000;
    peer_wnd = 32768;
    int h2 = connect_one(9000, &s2, &r2, &d2);
    ok(h2 >= 0, "conn2: handshake");

    tx_reset();
    ok(tcp_send_conn(h2, data, 1000) == 1000, "conn2: 1000 bytes queued");
    tcp_pump_all();
    ok(tx_count == 1 && (log_flags(0) & 0x18) == 0x18 &&
       log_seq(0) == s2 && log_plen(0) == 1000,
       "conn2: first segment seq=s2");

    /* ACK partiel de 400 octets : snd_una avance, le reste est deja en vol. */
    tx_reset();
    inject(0x10, r2, s2 + 400, NULL, 0, d2);
    tcp_pump_all();
    ok(tx_count == 0, "partial ACK: remaining in-flight bytes not resent");
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);

    tx_reset();
    ok(tcp_send_conn(h2, data, 1000) == 1000, "conn2: next 1000 bytes queued");
    tcp_pump_all();
    ok(tx_count == 1 && log_flags(0) == 0x18 && log_seq(0) == s2 + 1000 &&
       log_plen(0) == 1000,
       "conn2: new segment after full ACK");
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 1er ACK duplique */
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 2e */
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 0, "dup ACK: no retransmission after only 2 duplicates");
    inject(0x10, r2, s2 + 1000, NULL, 0, d2);    /* 3e -> fast retransmit */
    tx_reset();
    tcp_pump_all();
    ok(tx_count == 1 && (log_flags(0) & 0x18) == 0x18 &&
       log_seq(0) == s2 + 1000 && log_plen(0) == 1000,
       "3 duplicate ACKs: immediate fast retransmit without RTO");
    ok(memcmp(&tx_log[0].frame[PAY_OFF], data, 1000) == 0,
       "fast retransmit: payload identical");
    inject(0x10, r2, s2 + 2000, NULL, 0, d2);

    uint32_t s3, r3;
    uint16_t d3;
    peer_wnd = 2800;
    int h3 = connect_one(12000, &s3, &r3, &d3);
    ok(h3 >= 0, "conn3: handshake with peer window 2800");
    tx_reset();
    ok(tcp_send_conn(h3, data, 6000) == 6000, "conn3: 6000 bytes queued");
    tcp_pump_all();
    ok(tx_count == 2 && log_seq(0) == s3 && log_plen(0) == 1400 &&
       log_seq(1) == s3 + 1400 && log_plen(1) == 1400,
       "peer window: only 2800 bytes in flight, rest stays queued");
    peer_wnd = 8000;
    tx_reset();
    inject(0x10, r3, s3 + 2800, NULL, 0, d3);
    tcp_pump_all();
    ok(tx_count == 3 && log_seq(0) == s3 + 2800 && log_plen(0) == 1400 &&
       log_seq(2) == s3 + 5600 && log_plen(2) == 400,
       "window update: queued 3200 bytes leave immediately");

    peer_wnd = 32768;
    (void)h2;

    if (fails) {
        printf("tcp_test: %d/%d checks failed\n", fails, checks);
        return 1;
    }
    printf("tcp_test: %d checks ok\n", checks);
    return 0;
}
