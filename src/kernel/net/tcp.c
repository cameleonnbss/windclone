/* WindClone — a minimal TCP client that carries a byte stream, not one page.
 *
 * v0.1.29 built this file around a single job: open a connection, send one
 * GET, read the response into a buffer, hand the body to the store. That was
 * enough for HTTP and not enough for anything that speaks differently, because
 * TLS has to send and receive *several* times inside one connection: a
 * ClientHello, five handshake messages from the server, a key exchange, a
 * change-cipher-spec, a Finished, and only then the GET - all of it as bytes,
 * none of it as "the response".
 *
 * So the transport was split out of the protocol. This file owns the parts
 * that are true of any TCP connection: the three-way handshake, sequence
 * numbers, acknowledgements, one segment in flight at a time with a bounded
 * retry, an outbound queue and an inbound ring. http.c and tls.c are its two
 * customers; neither one contains an IP header.
 *
 * The design is deliberately stop-and-wait: one unacknowledged segment, a
 * 200ms retransmit, a give-up counter. That is not a fast TCP; it is a TCP
 * whose behaviour can be described in one paragraph and whose every step is
 * visible in the log. The window we advertise (8000 bytes) is larger than the
 * ring, and the receive path only accepts an in-order segment - an out-of-order
 * one is dropped and the peer retransmits, which is what our unchanged ACK
 * asks for. For the handful of kilobytes a page costs, the simplicity is worth
 * more than the throughput.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "tcp.h"
#include "e1000.h"
#include "timer.h"
#include "log.h"
#include "serial.h"
#include "string.h"

#define FIRST_PORT    12345     /* first ephemeral port; one per connection  */
#define RETRY_TICKS   20u       /* ~200ms between retransmits                */
#define MAX_TRIES     100u      /* then give up: the peer is not answering   */
#define MSS           1000      /* payload bytes per segment we send         */
#define RX_MAX        16384     /* inbound stream buffer                     */
#define TX_MAX        2048      /* outbound queue while a segment is in flight */
#define OUR_WINDOW    8000      /* what we advertise, in bytes               */

enum { TCPC_IDLE, TCPC_SYN_SENT, TCPC_ESTAB, TCPC_CLOSING,
       TCPC_CLOSED, TCPC_FAILED };

static int      tcp_state;
static uint8_t  our_ip[4];
static uint8_t  srv_ip[4] = { 10, 0, 2, 2 };
static uint8_t  our_mac[6];
static uint8_t  gw_mac[6];
static uint16_t srv_port;
static uint16_t local_port;

static uint32_t iss;          /* our initial sequence number            */
static uint32_t snd_una;      /* oldest byte the peer has not acked     */
static uint32_t snd_nxt;      /* next sequence number we have sent      */
static uint32_t rcv_nxt;      /* next byte we expect from the peer      */

static uint64_t last_send;
static int      tries;
static unsigned conn_no;

/* One segment in flight: the bytes still sit at the head of txq until the
 * acknowledgement covering them arrives, so a retransmit is a re-read of the
 * same bytes rather than a copy kept somewhere else. */
static int      inflight;         /* bytes sent but not yet acked          */
static uint32_t inflight_seq;

static uint8_t  rxbuf[RX_MAX];
static int      rx_head, rx_len;

static uint8_t  txbuf[TX_MAX];
static int      tx_head, tx_len;

static int      fin_rcvd;         /* the peer has closed its direction     */
static int      fin_sent;
static int      fin_wanted;       /* our caller asked us to close          */

/* Big-endian primitives: the wire is network byte order. */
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
           ((uint32_t)p[2] << 8)  | p[3];
}

/* Sequence arithmetic wraps at 2^32, and a plain `<` gets that wrong once the
 * numbers pass 0xFFFFFFFF. The signed difference is the standard answer: it is
 * correct for any window smaller than 2^31, which is every window here. */
static int seq_lt(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }
static int seq_le(uint32_t a, uint32_t b) { return (int32_t)(a - b) <= 0; }

/* The Internet checksum, fed by the IPv4 pseudo-header (both addresses, the
 * protocol and the segment length) and then the TCP header plus payload. A
 * wrong value here makes the peer's stack drop our segment silently. */
static uint16_t cksum_bytes(uint32_t seed, const uint8_t *p, int n)
{
    uint32_t sum = seed;
    for (int i = 0; i + 1 < n; i += 2)
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    if (n & 1)
        sum += (uint32_t)p[n - 1] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Build one TCP segment inside IPv4 inside Ethernet. flags is the low byte of
 * the TCP control field (SYN/ACK/PSH/FIN bits). Payload may be NULL. Returns
 * the frame length. The checksum is filled once every byte exists. */
static int build(uint8_t *f, uint8_t flags, uint32_t seq, uint32_t ack,
                 const uint8_t *payload, int plen)
{
    int tcp_len = 20 + plen;
    int ip_total = 20 + tcp_len;

    for (int i = 0; i < 6; i++) f[i] = gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;                       /* ethertype IPv4      */

    f[14] = 0x45; f[15] = 0x00;                       /* v4, ihl 20, tos     */
    put16(&f[16], (uint16_t)ip_total);
    put16(&f[18], 0x0001);                            /* id                  */
    put16(&f[20], 0x4000);                            /* don't fragment      */
    f[22] = 64; f[23] = 0x06;                         /* ttl, protocol TCP   */
    put16(&f[24], 0x0000);
    for (int i = 0; i < 4; i++) { f[26 + i] = our_ip[i]; f[30 + i] = srv_ip[i]; }
    put16(&f[24], cksum_bytes(0, &f[14], 20));        /* IPv4 header checksum */

    uint8_t *t = &f[34];                               /* TCP header         */
    put16(&t[0], local_port);
    put16(&t[2], srv_port);
    put32(&t[4], seq);
    put32(&t[8], ack);
    t[12] = 0x50;                                      /* data offset 5      */
    t[13] = flags;
    {
        int w = RX_MAX - rx_len;
        if (w < 0) w = 0;
        if (w > OUR_WINDOW) w = OUR_WINDOW; /* keep bursts inside the ring */
        put16(&t[14], (uint16_t)w);
    }
    put16(&t[16], 0x0000);                             /* checksum slot      */
    put16(&t[18], 0x0000);                             /* urgent             */
    for (int i = 0; i < plen; i++) t[20 + i] = payload[i];

    /* TCP checksum = pseudo-header seed + the whole segment (header+payload). */
    uint32_t seed = 0;
    seed += ((uint32_t)our_ip[0] << 8) + our_ip[1];
    seed += ((uint32_t)our_ip[2] << 8) + our_ip[3];
    seed += ((uint32_t)srv_ip[0] << 8) + srv_ip[1];
    seed += ((uint32_t)srv_ip[2] << 8) + srv_ip[3];
    seed += 6u + (uint32_t)tcp_len;
    uint16_t cks = cksum_bytes(seed, t, tcp_len);
    put16(&t[16], cks ? cks : 0xFFFF);

    return 14 + ip_total;
}

/* Is this an IPv4/TCP segment carrying our connection? On a match, report the
 * flags, the sequence and ack numbers, and hand back a pointer to the payload
 * (and its length) so the caller can inspect the handshake or the data. */
static int tcp_segment(const uint8_t *f, int n, uint8_t *flags_out,
                       uint32_t *seq_out, uint32_t *ack_out,
                       const uint8_t **payload, int *plen_out)
{
    if (n < 14 + 20 + 20) return 0;
    if (!(f[12] == 0x08 && f[13] == 0x00)) return 0;   /* IPv4               */
    if (f[23] != 0x06) return 0;                        /* protocol TCP       */
    int ihl = (f[14] & 0x0F) * 4;
    const uint8_t *t = f + 14 + ihl;
    if ((int)(t - f) + 20 > n) return 0;
    if (get16(&t[2]) != local_port) return 0;          /* to our port        */
    if (get16(&t[0]) != srv_port) return 0;            /* from our server    */
    int tcp_len = (t[12] >> 4) * 4;
    int ip_total = get16(&f[16]);
    int avail = 14 + ip_total;
    if (avail > n) avail = n;                          /* card padded frame  */
    *flags_out = t[13];
    *seq_out = get32(&t[4]);
    *ack_out = get32(&t[8]);
    *plen_out = avail - (14 + ihl) - tcp_len;
    if (*plen_out < 0) *plen_out = 0;
    *payload = t + tcp_len;
    return 1;
}

/* One ephemeral port per connection. Reusing a port across two connections
 * would let a leftover segment of the first arrive looking like an answer to
 * the second. */
void tcp_connect(const uint8_t *src_ip, const uint8_t *dst_ip,
                 const uint8_t *mac, uint16_t port)
{
    for (int i = 0; i < 4; i++) our_ip[i] = src_ip[i];
    for (int i = 0; i < 4; i++) srv_ip[i] = dst_ip[i];
    for (int i = 0; i < 6; i++) gw_mac[i] = mac[i];
    e1000_mac(our_mac);

    conn_no++;
    local_port = (uint16_t)(FIRST_PORT + (conn_no % 20000));
    srv_port = port;
    iss = 0x24681357u + conn_no * 4096u;

    snd_una = iss;
    snd_nxt = iss;
    rcv_nxt = 0;
    inflight = 0;
    inflight_seq = 0;
    tries = 0;
    last_send = 0;

    rx_head = rx_len = 0;
    tx_head = tx_len = 0;
    fin_rcvd = fin_sent = fin_wanted = 0;
    tcp_state = TCPC_SYN_SENT;
}

int tcp_connected(void) { return tcp_state == TCPC_ESTAB || tcp_state == TCPC_CLOSING; }
int tcp_failed(void)    { return tcp_state == TCPC_FAILED; }
int tcp_peer_closed(void) { return fin_rcvd; }
uint16_t tcp_port(void) { return srv_port; }

/* Queue bytes for transmission. Returns how many fitted: the caller sends
 * again with the rest rather than losing a tail it does not know about. */
int tcp_send(const uint8_t *data, int len)
{
    int room, n = 0;

    if (data == 0 || len <= 0)
        return 0;
    room = TX_MAX - tx_len;
    if (len > room)
        len = room;
    while (n < len) {
        txbuf[(tx_head + tx_len + n) % TX_MAX] = data[n];
        n++;
    }
    tx_len += n;
    return n;
}

/* Read received bytes. Returns >0 for data, 0 when nothing has arrived yet,
 * -1 when the peer has closed and the buffer is empty, -2 when the connection
 * failed. A closed connection still hands back the bytes that arrived before
 * the FIN: the last segment often carries the end of a page. */
static void send_ack(void);
static void send_ack_quiet(void);

int tcp_read(uint8_t *out, int cap)
{
    if (cap <= 0 || out == 0)
        return 0;
    if (rx_len > 0) {
        int n = rx_len < cap ? rx_len : cap;
        for (int i = 0; i < n; i++) {
            out[i] = rxbuf[(rx_head + i) % RX_MAX];
        }
        rx_head = (rx_head + n) % RX_MAX;
        rx_len -= n;
        if (rx_len == 0 && tcp_state == TCPC_ESTAB && !fin_rcvd)
            send_ack_quiet();          /* reopen the advertised window */
        return n;
    }
    if (tcp_state == TCPC_FAILED)
        return -2;
    if (fin_rcvd || tcp_state == TCPC_CLOSED)
        return -1;
    return 0;
}

/* Ask for the connection to end once the queued bytes are on the wire. */
void tcp_close(void)
{
    if (tcp_state == TCPC_SYN_SENT || tcp_state == TCPC_ESTAB)
        tcp_state = TCPC_CLOSING;
    fin_wanted = 1;
}

static void send_ack_quiet(void)
{
    uint8_t f[64];
    int len = build(f, 0x10, snd_nxt, rcv_nxt, 0, 0);
    e1000_tx(f, len < 60 ? 60 : len);
}

static void send_ack(void)
{
    uint8_t f[64];
    int len = build(f, 0x10, snd_nxt, rcv_nxt, 0, 0);
    int r = e1000_tx(f, len < 60 ? 60 : len);
    klog("tcp: ack sent seq=%u ack=%u win=%d tx=%d", (unsigned)snd_nxt, (unsigned)rcv_nxt, RX_MAX - rx_len, r);
}

/* The acknowledgement covering our in-flight segment: drop the bytes from the
 * queue, clear the flight, and let the pump send the next one. */
static void ack_advance(uint32_t ack)
{
    if (!seq_lt(snd_una, ack))
        return;                        /* old or duplicate ack               */

    uint32_t delta = ack - snd_una;
    if (delta > (uint32_t)tx_len)
        delta = (uint32_t)tx_len;      /* a peer cannot ack bytes we never queued */
    tx_head = (int)((tx_head + delta) % TX_MAX);
    tx_len -= (int)delta;
    snd_una = ack;

    if (inflight > 0 && seq_le(inflight_seq + (uint32_t)inflight, ack)) {
        inflight = 0;
        tries = 0;
    }
}

/* One received segment: handshake answer, data, FIN, or an error. */
static void handle_segment(const uint8_t *f, int n)
{
    uint8_t flags;
    uint32_t seq, ack;
    const uint8_t *pl;
    int plen;

    if (!tcp_segment(f, n, &flags, &seq, &ack, &pl, &plen))
        return;

    klog("tcp: seg flags=0x%02x seq=%u ack=%u plen=%d", flags, (unsigned)seq, (unsigned)ack, plen);

    if (flags & 0x04) {                /* RST: the peer refuses this connection */
        klog("tcp: peer reset the connection");
        tcp_state = TCPC_FAILED;
        return;
    }

    if (tcp_state == TCPC_SYN_SENT) {
        if ((flags & 0x12) != 0x12)     /* SYN|ACK */
            return;
        rcv_nxt = seq + 1;
        snd_una = iss + 1;
        snd_nxt = iss + 1;
        tries = 0;
        tcp_state = TCPC_ESTAB;
        klog("tcp: syn-ack received - connection established");
        send_ack();
        return;
    }

    if (!(flags & 0x10))                /* every later segment carries an ACK */
        return;

    ack_advance(ack);

    if (plen > 0) {
        if (seq_lt(seq, rcv_nxt)) {
            /* Retransmission of bytes we already have: re-ACK so the peer
             * stops resending, but do not append them a second time. */
            send_ack();
        } else if (seq == rcv_nxt) {
            int room = RX_MAX - rx_len;
            if (plen <= room) {
                for (int i = 0; i < plen; i++)
                    rxbuf[(rx_head + rx_len + i) % RX_MAX] = pl[i];
                rx_len += plen;
                rcv_nxt += (uint32_t)plen;
            }
            /* If the segment does not fit, keep rcv_nxt unchanged and let
             * the peer retransmit it once the reader has drained the ring. */
            send_ack();
        }
        /* An out-of-order segment is dropped on purpose: the peer will
         * retransmit from the last byte we acknowledged. */
    }

    if (flags & 0x01) {                 /* FIN: the peer will send no more    */
        if (seq + (uint32_t)plen == rcv_nxt) {
            rcv_nxt++;
            fin_rcvd = 1;
            send_ack();
            if (tcp_state == TCPC_CLOSING || fin_sent)
                tcp_state = TCPC_CLOSED;
        }
    }
}

/* Send the next segment, or retransmit the one in flight. */
static void pump(uint8_t *frame)
{
    uint64_t now = timer_ticks();

    if (tcp_state == TCPC_FAILED || tcp_state == TCPC_CLOSED)
        return;

    if (tcp_state == TCPC_SYN_SENT) {
        if (tries >= (int)MAX_TRIES) {
            serial_write("tcp: the server never answered syn - giving up\n");
            tcp_state = TCPC_FAILED;
            return;
        }
        if (tries != 0 && now < last_send + RETRY_TICKS)
            return;
        if (tries == 0)
            klog("tcp: syn sent");
        int len = build(frame, 0x02 /* SYN */, snd_nxt, 0, 0, 0);
        if (e1000_tx(frame, len) < 0) { tcp_state = TCPC_FAILED; return; }
        tries++;
        last_send = now;
        return;
    }

    if (inflight > 0) {
        if (tries >= (int)MAX_TRIES) {
            serial_write("tcp: a sent segment was never acknowledged - giving up\n");
            tcp_state = TCPC_FAILED;
            return;
        }
        if (now < last_send + RETRY_TICKS)
            return;
        uint8_t seg[MSS];
        int n = inflight;
        for (int i = 0; i < n; i++)
            seg[i] = txbuf[(tx_head + i) % TX_MAX];
        int len = build(frame, 0x18 /* PSH|ACK */, inflight_seq, rcv_nxt, seg, n);
        if (e1000_tx(frame, len) < 0) { tcp_state = TCPC_FAILED; return; }
        tries++;
        last_send = now;
        return;
    }

    if (tx_len > 0) {
        uint8_t seg[MSS];
        int n = tx_len < MSS ? tx_len : MSS;
        for (int i = 0; i < n; i++)
            seg[i] = txbuf[(tx_head + i) % TX_MAX];
        int len = build(frame, 0x18 /* PSH|ACK */, snd_nxt, rcv_nxt, seg, n);
        if (e1000_tx(frame, len) < 0) { tcp_state = TCPC_FAILED; return; }
        inflight = n;
        inflight_seq = snd_nxt;
        snd_nxt += (uint32_t)n;
        tries = 0;
        last_send = now;
        return;
    }

    if (fin_wanted && !fin_sent) {
        int len = build(frame, 0x11 /* FIN|ACK */, snd_nxt, rcv_nxt, 0, 0);
        if (e1000_tx(frame, len) < 0) { tcp_state = TCPC_FAILED; return; }
        snd_nxt++;
        fin_sent = 1;
        tcp_state = fin_rcvd ? TCPC_CLOSED : TCPC_CLOSING;
        last_send = now;
    }
}

/* Advance the connection once: take whatever arrived, then send the next
 * thing that is due. Non-blocking; the idle loop calls it. Returns 1 when the
 * connection is over (closed or failed), 0 while it is still live. */
int tcp_visit(void)
{
    static uint8_t frame[2048];

    if (tcp_state == TCPC_IDLE || tcp_state == TCPC_FAILED)
        return 1;

    for (int i = 0; i < 8; i++) {
        int n = e1000_rx(frame, (int)sizeof frame);
        if (n <= 0)
            break;
        handle_segment(frame, n);
        if (tcp_state == TCPC_FAILED)
            return 1;
    }

    pump(frame);
    return tcp_state == TCPC_CLOSED || tcp_state == TCPC_FAILED;
}
