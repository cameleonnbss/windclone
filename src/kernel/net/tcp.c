/* WindClone — TCP multi-connexions : client, serveur en ecoute, fenetre
 * glissante par connexion (0.1.883).
 *
 * v0.1.29 a construit ce fichier autour d'une seule connexion et d'un seul
 * emplacement d'etat. v0.1.629 remplace ces variables globales par une table
 * de TCP_MAX_CONN connexions : chacune a ses adresses, son port local, ses
 * numeros de sequence, son anneau de reception et sa file d'emission. Une
 * trame entrante est demultiplexee par (port local, IP et port distants) ;
 * une trame SYN adressee a un port en ecoute cree une connexion enfant qui
 * repond SYN|ACK puis attend le ACK final avant d'etre remise a accept().
 *
 * Le client historique (http.c, tls.c) appelle toujours tcp_connect() et
 * tcp_send/tcp_read/tcp_close : ces fonctions designent la connexion par
 * defaut, donc aucun protocole n'a eu a changer. La couche sockets parle aux
 * handles explicites.
 *
 * Le controle de flux utilise une fenetre glissante multi-segments : jusqu'a
 * 32 Kio peuvent etre en vol, le pump emet plusieurs segments par tour et
 * acquitte les donnees recues par ACK differe (tous les 2 segments ou au bout
 * d'un tick), avec piggyback sur les donnees sortantes. La retransmission
 * repart de snd_una (go-back-N) au RTO de 200 ms ou apres 3 ACK dupliques.
 * Le FIN est retransmis de la meme facon et une fermeture sans reponse rend
 * la main au bout du budget.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "tcp.h"
#include "netnic.h"
#include "timer.h"
#include "log.h"
#include "serial.h"
#include "string.h"

/* Reveil des taches bloquees sur une E/S reseau (sched/proc.c). */
void proc_net_wake(void);

#define FIRST_PORT    12345     /* premier port ephemere                    */
#define RETRY_TICKS   20u       /* ~200ms entre deux retransmissions        */
#define MAX_TRIES     100u      /* puis abandon : le pair ne repond pas     */
#define MSS           1400      /* octets utiles par segment emis (MTU 1500) */
#define RX_MAX        32768     /* tampon de flux entrant par connexion     */
#define TX_MAX        32768     /* file d'emission par connexion            */
#define OUR_WINDOW    32768     /* fenetre annoncee, en octets              */
#define TX_BURST_SEGS 4         /* segments emis au plus par pump (rafale bornee) */
#define KA_IDLE_TICKS 1000u     /* keep-alive : 10 s sans trafic entrant    */
#define KA_INTVL_TICKS 100u     /* 1 s entre deux sondes keep-alive         */
#define KA_MAX_PROBES 5         /* puis abandon de la connexion             */

enum { TCPC_IDLE, TCPC_LISTEN, TCPC_SYN_SENT, TCPC_SYN_RCVD, TCPC_ESTAB,
       TCPC_CLOSING, TCPC_CLOSED, TCPC_FAILED };

struct tcp_conn {
    int      used;
    int      state;
    int      reap;            /* proprietaire parti : liberer une fois fini */
    int      passive;         /* cree par une socket en ecoute              */
    int      accepted;        /* SYN|ACK acquittee, visible par accept()    */
    int      claimed;         /* deja remis par accept()                    */
    uint8_t  our_ip[4];
    uint8_t  srv_ip[4];
    uint8_t  gw_mac[6];
    uint16_t srv_port;
    uint16_t local_port;

    uint32_t iss;
    uint32_t snd_una;
    uint32_t snd_nxt;
    uint32_t rcv_nxt;
    uint32_t snd_wnd;         /* fenetre annoncee par le pair            */
    uint16_t last_wnd;        /* derniere fenetre qu'on a annoncee       */

    uint64_t last_send;
    int      tries;
    unsigned conn_no;

    uint64_t last_rx;         /* dernier segment recu du pair             */
    uint64_t ka_last;         /* derniere sonde keep-alive emise          */
    int      ka_probes;       /* sondes keep-alive sans reponse           */
    int      dup_acks;        /* ACK dupliques consecutifs                */
    int      fast_retx;       /* 3 dup ACK : renvoyer depuis snd_una      */

    int      ack_pending;     /* donnees recues pas encore acquittees     */
    int      segs_since_ack;  /* segments recus depuis le dernier ACK     */
    uint64_t ack_due;         /* tick limite de l'ACK differe             */

    uint8_t  rxbuf[RX_MAX];
    int      rx_head, rx_len;

    uint8_t  txbuf[TX_MAX];
    int      tx_head, tx_len;

    int      fin_rcvd;
    int      fin_sent;
    int      fin_wanted;
};

static struct tcp_conn conns[TCP_MAX_CONN];
static uint8_t  our_mac[6];
static unsigned conn_no;
static uint16_t port_seq = FIRST_PORT;
static int      default_conn = -1;

/* Boucle locale (0.1.909) : une trame dont la source ou la destination est
 * 127.x, ou dont les deux bouts sont l'adresse locale, ne part pas vers le
 * NIC. Elle est mise en file et remise a tcp_input() par la pompe, ce qui
 * permet a httpd/telnetd et a leurs clients de vivre dans le meme noyau. */
#define LO_Q 64
#define LO_FRAME 1600
static struct { uint16_t len; uint8_t data[LO_FRAME]; } lo_q[LO_Q];
static int lo_head, lo_count, lo_draining;

static int ip_is_loop(const uint8_t ip[4])
{
    return ip[0] == 127;
}

static int conn_is_loop(const struct tcp_conn *c)
{
    if (ip_is_loop(c->our_ip) || ip_is_loop(c->srv_ip))
        return 1;
    return memcmp(c->our_ip, c->srv_ip, 4) == 0;
}

static int tcp_tx_frame(struct tcp_conn *c, const uint8_t *frame, int len)
{
    if (!conn_is_loop(c)) {
        int r = netnic_tx(frame, len);
        return r < 0 ? r : len;
    }
    if (lo_count >= LO_Q)
        return 0;                   /* file pleine : la pompe reessaiera */
    int tail = (lo_head + lo_count) % LO_Q;
    if (len > LO_FRAME)
        len = LO_FRAME;
    lo_q[tail].len = (uint16_t)len;
    for (int i = 0; i < len; i++)
        lo_q[tail].data[i] = frame[i];
    lo_count++;
    return len;
}

struct seg_info {
    uint8_t  src_mac[6];
    uint8_t  src_ip[4];
    uint8_t  dst_ip[4];
    uint16_t sport, dport;
    uint8_t  flags;
    uint32_t seq, ack;
    uint16_t wnd;
    const uint8_t *payload;
    int      plen;
};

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

static int seq_lt(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }
static int seq_gt(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

static void ring_copy_out(const uint8_t *ring, int ring_sz, int head,
                          uint8_t *out, int n);
static void ring_copy_in(uint8_t *ring, int ring_sz, int head, int used,
                         const uint8_t *src, int n);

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

static void put_ip_str(uint8_t *where, const uint8_t ip[4])
{
    for (int i = 0; i < 4; i++) where[i] = ip[i];
}

static void log_ip(uint8_t ip[4])
{
    for (int i = 0; i < 4; i++) {
        serial_write_dec(ip[i]);
        if (i < 3) serial_write(".");
    }
}

/* Build directly into a caller-supplied frame (avoids a 1 KiB copy per TX). */
static int build_into(uint8_t *f, struct tcp_conn *c, uint8_t flags,
                      uint32_t seq, uint32_t ack,
                      const uint8_t *payload, int plen)
{
    int tcp_len = 20 + plen;
    int ip_total = 20 + tcp_len;

    for (int i = 0; i < 6; i++) f[i] = c->gw_mac[i];
    for (int i = 0; i < 6; i++) f[6 + i] = our_mac[i];
    f[12] = 0x08; f[13] = 0x00;

    f[14] = 0x45; f[15] = 0x00;
    put16(&f[16], (uint16_t)ip_total);
    put16(&f[18], 0x0001);
    put16(&f[20], 0x4000);
    f[22] = 64; f[23] = 0x06;
    put16(&f[24], 0x0000);
    for (int i = 0; i < 4; i++) { f[26 + i] = c->our_ip[i]; f[30 + i] = c->srv_ip[i]; }
    put16(&f[24], cksum_bytes(0, &f[14], 20));

    uint8_t *t = &f[34];
    put16(&t[0], c->local_port);
    put16(&t[2], c->srv_port);
    put32(&t[4], seq);
    put32(&t[8], ack);
    t[12] = 0x50;
    t[13] = flags;
    {
        int w = RX_MAX - c->rx_len;
        if (w < 0) w = 0;
        if (w > OUR_WINDOW) w = OUR_WINDOW;
        put16(&t[14], (uint16_t)w);
        c->last_wnd = (uint16_t)w;
    }
    put16(&t[16], 0x0000);
    put16(&t[18], 0x0000);
    for (int i = 0; i < plen; i++) t[20 + i] = payload[i];

    uint32_t seed = 0;
    seed += ((uint32_t)c->our_ip[0] << 8) + c->our_ip[1];
    seed += ((uint32_t)c->our_ip[2] << 8) + c->our_ip[3];
    seed += ((uint32_t)c->srv_ip[0] << 8) + c->srv_ip[1];
    seed += ((uint32_t)c->srv_ip[2] << 8) + c->srv_ip[3];
    seed += 6u + (uint32_t)tcp_len;
    uint16_t cks = cksum_bytes(seed, t, tcp_len);
    put16(&t[16], cks ? cks : 0xFFFF);
    return 14 + ip_total;
}

/* Parse an Ethernet/IPv4/TCP frame without deciding whose it is yet. */
static int parse_segment(const uint8_t *f, int n, struct seg_info *s)
{
    if (n < 14 + 20 + 20) return 0;
    if (!(f[12] == 0x08 && f[13] == 0x00)) return 0;
    const uint8_t *ip = f + 14;
    if ((ip[0] >> 4) != 4) return 0;
    int ihl = (ip[0] & 0x0F) * 4;
    if (ihl < 20 || 14 + ihl + 20 > n) return 0;
    if (ip[9] != 0x06) return 0;
    int total = get16(&ip[2]);
    if (total < ihl + 20) return 0;
    int avail = 14 + total;
    if (avail > n) avail = n;
    const uint8_t *t = ip + ihl;
    int tcp_hlen = (t[12] >> 4) * 4;
    if (tcp_hlen < 20 || 14 + ihl + tcp_hlen > avail) return 0;
    int plen = avail - (14 + ihl) - tcp_hlen;
    if (plen < 0) plen = 0;

    for (int i = 0; i < 6; i++) s->src_mac[i] = f[6 + i];
    put_ip_str(s->src_ip, ip + 12);
    put_ip_str(s->dst_ip, ip + 16);
    s->sport = get16(&t[0]);
    s->dport = get16(&t[2]);
    s->seq = get32(&t[4]);
    s->ack = get32(&t[8]);
    s->flags = t[13];
    s->wnd = get16(&t[14]);
    s->payload = t + tcp_hlen;
    s->plen = plen;
    return 1;
}

static struct tcp_conn *conn_of(int h)
{
    if (h < 0 || h >= TCP_MAX_CONN || !conns[h].used)
        return NULL;
    return &conns[h];
}

static void conn_free(int h);

static struct tcp_conn *alloc_conn(void)
{
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        if (!conns[i].used) {
            memset(&conns[i], 0, sizeof conns[i]);
            conns[i].used = 1;
            return &conns[i];
        }
    }
    /* La connexion par defaut terminee reste lisible pour http.c/tls.c
     * (tcp_failed/tcp_peer_closed) mais son slot peut etre repris. */
    if (default_conn >= 0 &&
        (conns[default_conn].state == TCPC_CLOSED ||
         conns[default_conn].state == TCPC_FAILED)) {
        conn_free(default_conn);
        return alloc_conn();
    }
    return NULL;
}

static int conn_index(struct tcp_conn *c) { return (int)(c - conns); }

static void conn_free(int h)
{
    if (h < 0 || h >= TCP_MAX_CONN) return;
    memset(&conns[h], 0, sizeof conns[h]);
    if (default_conn == h) default_conn = -1;
}

static uint32_t next_iss(void)
{
    conn_no++;
    return 0x24681357u + conn_no * 4096u;
}

static int local_port_used(uint16_t port)
{
    for (int i = 0; i < TCP_MAX_CONN; i++)
        if (conns[i].used && conns[i].local_port == port)
            return 1;
    return 0;
}

static uint16_t alloc_local_port(void)
{
    for (int tries = 0; tries < 20000; tries++) {
        uint16_t p = port_seq++;
        if (port_seq < FIRST_PORT || port_seq > 60000) {
            port_seq = FIRST_PORT;
            p = port_seq++;
        }
        if (!local_port_used(p))
            return p;
    }
    return FIRST_PORT;
}

static struct tcp_conn *find_conn(const struct seg_info *s)
{
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        struct tcp_conn *c = &conns[i];
        if (!c->used || c->state == TCPC_LISTEN)
            continue;
        if (c->local_port != s->dport || c->srv_port != s->sport)
            continue;
        if (memcmp(c->srv_ip, s->src_ip, 4) != 0)
            continue;
        return c;
    }
    return NULL;
}

static void send_ack_quiet(struct tcp_conn *c)
{
    uint8_t f[64];
    int len = build_into(f, c, 0x10, c->snd_nxt, c->rcv_nxt, 0, 0);
    c->ack_pending = 0;
    c->segs_since_ack = 0;
    (void)tcp_tx_frame(c, f, len < 60 ? 60 : len);
}

static void ack_advance(struct tcp_conn *c, uint32_t ack)
{
    if (!seq_lt(c->snd_una, ack))
        return;
    uint32_t delta = ack - c->snd_una;
    if (delta > (uint32_t)c->tx_len)
        delta = (uint32_t)c->tx_len;
    if (delta > 0) {
        c->tx_head = (int)(((uint32_t)c->tx_head + delta) % TX_MAX);
        c->tx_len -= (int)delta;
    }
    c->snd_una = ack;
    if (!c->fin_sent && seq_lt(c->snd_nxt, ack))
        c->snd_nxt = ack;
    c->dup_acks = 0;
    c->fast_retx = 0;
    c->tries = 0;
    c->last_send = timer_ticks();
}

static void handle_segment(struct tcp_conn *c, const struct seg_info *s)
{
    uint8_t flags = s->flags;
    uint32_t seq = s->seq, ack = s->ack;

    if (flags & 0x04) {                 /* RST */
        klog("tcp: peer reset the connection");
        c->state = TCPC_FAILED;
        return;
    }

    if (c->state == TCPC_ESTAB || c->state == TCPC_CLOSING) {
        c->last_rx = timer_ticks();
        c->ka_probes = 0;
    }

    if (c->state == TCPC_SYN_SENT) {
        if ((flags & 0x12) != 0x12)
            return;
        c->rcv_nxt = seq + 1;
        c->snd_una = c->iss + 1;
        c->snd_nxt = c->iss + 1;
        c->snd_wnd = s->wnd;
        c->tries = 0;
        c->dup_acks = 0;
        c->fast_retx = 0;
        c->ack_pending = 0;
        c->segs_since_ack = 0;
        c->ka_probes = 0;
        c->last_rx = timer_ticks();
        c->last_send = c->last_rx;
        c->state = TCPC_ESTAB;
        klog("tcp: syn-ack received - connection established");
        send_ack_quiet(c);
        return;
    }

    if (c->state == TCPC_SYN_RCVD) {
        if (!(flags & 0x10) || ack != c->iss + 1)
            return;
        c->snd_una = c->iss + 1;
        c->snd_nxt = c->iss + 1;
        c->snd_wnd = s->wnd;
        c->tries = 0;
        c->dup_acks = 0;
        c->fast_retx = 0;
        c->ack_pending = 0;
        c->segs_since_ack = 0;
        c->ka_probes = 0;
        c->last_rx = timer_ticks();
        c->last_send = c->last_rx;
        c->state = TCPC_ESTAB;
        c->accepted = 1;
        serial_write("tcp: accepted ");
        log_ip(c->srv_ip);
        serial_write(":");
        serial_write_dec(c->srv_port);
        serial_write(" on local port ");
        serial_write_dec(c->local_port);
        serial_write("\n");
        /* fall through: the third ACK may also carry data */
    }

    if (!(flags & 0x10))                /* every later segment carries ACK */
        return;

    if (seq_lt(c->snd_una, ack)) {
        uint32_t ackv = ack;
        if (seq_gt(ackv, c->snd_nxt))
            ackv = c->snd_nxt;
        ack_advance(c, ackv);
        c->snd_wnd = s->wnd;
        c->dup_acks = 0;
        c->fast_retx = 0;
        c->tries = 0;
        c->last_send = timer_ticks();
    } else if (ack == c->snd_una) {
        c->snd_wnd = s->wnd;
        if (s->plen == 0 && (uint32_t)(c->snd_nxt - c->snd_una) > 0 &&
            seq == c->rcv_nxt && !(flags & 0x01)) {
            /* ACK duplique : trois de suite declenchent un renvoi immediat. */
            if (c->dup_acks < 1000)
                c->dup_acks++;
            if (c->dup_acks >= 3 && !c->fast_retx) {
                c->fast_retx = 1;
                c->dup_acks = 0;
                c->tries = 0;
                klog("tcp: 3 duplicate acks - fast retransmit seq=%u",
                     (unsigned)c->snd_una);
            }
        }
    }

    if (s->plen == 0 && !(flags & 0x02) && seq_lt(seq, c->rcv_nxt)) {
        /* Sonde keep-alive du pair (seq = rcv_nxt - 1) : repondre ACK. */
        send_ack_quiet(c);
    }

    if (s->plen > 0) {
        const uint8_t *pl = s->payload;
        int plen = s->plen;
        if (seq_lt(seq, c->rcv_nxt)) {
            send_ack_quiet(c);
        } else if (seq == c->rcv_nxt) {
            int room = RX_MAX - c->rx_len;
            int take = plen <= room ? plen : room;
            if (take > 0) {
                ring_copy_in(c->rxbuf, RX_MAX, c->rx_head, c->rx_len,
                             pl, take);
                c->rx_len += take;
                c->rcv_nxt += (uint32_t)take;
                c->segs_since_ack++;
                if (c->segs_since_ack >= 2) {
                    /* ACK differe : tous les deux segments au plus. */
                    send_ack_quiet(c);
                } else if (!c->ack_pending) {
                    c->ack_pending = 1;
                    c->ack_due = timer_ticks() + 1;
                }
                if (take < plen) {
                    /* Fenetre pleine : annoncer tout de suite la place
                     * restante pour que le pair reprenne au bon endroit. */
                    send_ack_quiet(c);
                }
            } else {
                send_ack_quiet(c);
            }
        } else {
            /* Segment hors sequence : ACK duplique pour que le pair
             * retransmette le trou sans attendre son RTO. */
            send_ack_quiet(c);
        }
    }

    if (flags & 0x01) {                 /* FIN */
        if (seq + (uint32_t)s->plen == c->rcv_nxt) {
            c->rcv_nxt++;
            c->fin_rcvd = 1;
            send_ack_quiet(c);
            if (c->fin_sent)
                c->state = TCPC_CLOSED;
        }
    }
}

/* A SYN to a listening connection: create the child, reply SYN|ACK from pump. */
static void accept_syn(struct tcp_conn *listener, const struct seg_info *s)
{
    struct tcp_conn *c = alloc_conn();
    if (c == NULL)
        return;
    for (int i = 0; i < 4; i++) c->our_ip[i] = listener->our_ip[i];
    for (int i = 0; i < 4; i++) c->srv_ip[i] = s->src_ip[i];
    for (int i = 0; i < 6; i++) c->gw_mac[i] = s->src_mac[i];
    c->srv_port = s->sport;
    c->local_port = listener->local_port;
    c->iss = next_iss();
    c->snd_una = c->iss;
    c->snd_nxt = c->iss;
    c->rcv_nxt = s->seq + 1;
    c->passive = 1;
    c->state = TCPC_SYN_RCVD;
    c->tries = 0;
    c->last_send = 0;
    serial_write("tcp: syn on listening port ");
    serial_write_dec(c->local_port);
    serial_write(" from ");
    log_ip(c->srv_ip);
    serial_write(":");
    serial_write_dec(c->srv_port);
    serial_write(" - syn-ack queued\n");
}

void tcp_input(const uint8_t *frame, int n)
{
    struct seg_info s;
    if (!parse_segment(frame, n, &s))
        return;
    struct tcp_conn *c = find_conn(&s);
    if (c != NULL) {
        handle_segment(c, &s);
        proc_net_wake();
        return;
    }
    if ((s.flags & 0x02) && !(s.flags & 0x10)) {
        for (int i = 0; i < TCP_MAX_CONN; i++) {
            struct tcp_conn *l = &conns[i];
            if (l->used && l->state == TCPC_LISTEN && l->local_port == s.dport) {
                accept_syn(l, &s);
                proc_net_wake();
                return;
            }
        }
    }
}

static int tcp_send_raw(struct tcp_conn *c, uint8_t flags, uint32_t seq,
                        uint32_t ack, const uint8_t *payload, int plen)
{
    uint8_t frame[14 + 20 + 20 + MSS];
    int len = build_into(frame, c, flags, seq, ack, payload, plen);
    int r = tcp_tx_frame(c, frame, len < 60 ? 60 : len);
    if (r >= 0 && (flags & 0x10)) {
        /* Un segment sortant avec ACK acquitte implicitement ce qu'on a recu. */
        c->ack_pending = 0;
        c->segs_since_ack = 0;
    }
    return r;
}

/* Copie anneau -> linéaire. Les petits transferts (lecture/écriture de 8
 * octets) restent une boucle inline : un appel memcpy() coûte plus cher que
 * les quelques octets copiés. Au-delà de 32 octets, deux memcpy sans modulo
 * remplacent la boucle octet par octet. */
static void ring_copy_out(const uint8_t *ring, int ring_sz, int head,
                          uint8_t *out, int n)
{
    if (n <= 32) {
        int pos = head;
        for (int i = 0; i < n; i++) {
            out[i] = ring[pos];
            if (++pos == ring_sz) pos = 0;
        }
        return;
    }
    int first = ring_sz - head;
    if (first > n) first = n;
    memcpy(out, &ring[head], (size_t)first);
    if (n > first)
        memcpy(out + first, &ring[0], (size_t)(n - first));
}

static void ring_copy_in(uint8_t *ring, int ring_sz, int head, int used,
                         const uint8_t *src, int n)
{
    int pos = (head + used) % ring_sz;
    if (n <= 32) {
        for (int i = 0; i < n; i++) {
            ring[pos] = src[i];
            if (++pos == ring_sz) pos = 0;
        }
        return;
    }
    int first = ring_sz - pos;
    if (first > n) first = n;
    memcpy(&ring[pos], src, (size_t)first);
    if (n > first)
        memcpy(&ring[0], src + first, (size_t)(n - first));
}

static void pump(struct tcp_conn *c)
{
    uint64_t now = timer_ticks();

    if (c->state == TCPC_LISTEN || c->state == TCPC_FAILED ||
        c->state == TCPC_CLOSED)
        return;

    if (c->state == TCPC_SYN_RCVD) {
        if (c->tries >= (int)MAX_TRIES) {
            serial_write("tcp: syn-ack unanswered - giving up\n");
            c->state = TCPC_FAILED;
            return;
        }
        if (c->tries != 0 && now < c->last_send + RETRY_TICKS)
            return;
        if (c->tries == 0)
            klog("tcp: syn-ack sent on port %u", (unsigned)c->local_port);
        if (tcp_send_raw(c, 0x12, c->iss, c->rcv_nxt, 0, 0) < 0) {
            c->state = TCPC_FAILED;
            return;
        }
        c->tries++;
        c->last_send = now;
        return;
    }

    if (c->state == TCPC_SYN_SENT) {
        if (c->tries >= (int)MAX_TRIES) {
            serial_write("tcp: the server never answered syn - giving up\n");
            c->state = TCPC_FAILED;
            return;
        }
        if (c->tries != 0 && now < c->last_send + RETRY_TICKS)
            return;
        if (c->tries == 0)
            klog("tcp: syn sent");
        if (tcp_send_raw(c, 0x02, c->snd_nxt, 0, 0, 0) < 0) {
            c->state = TCPC_FAILED;
            return;
        }
        c->tries++;
        c->last_send = now;
        return;
    }

    if (c->state != TCPC_ESTAB && c->state != TCPC_CLOSING)
        return;

    if (c->fin_sent) {
        if (c->state == TCPC_CLOSING) {
            if (c->tries >= (int)MAX_TRIES) {
                serial_write("tcp: close timed out without peer fin\n");
                c->state = TCPC_CLOSED;
                return;
            }
            if (now < c->last_send + RETRY_TICKS)
                return;
            if (tcp_send_raw(c, 0x11, c->snd_nxt - 1, c->rcv_nxt, 0, 0) < 0) {
                c->state = TCPC_FAILED;
                return;
            }
            c->tries++;
            c->last_send = now;
        }
        return;
    }

    uint32_t inflight = (uint32_t)(c->snd_nxt - c->snd_una);

    if (c->fast_retx) {
        /* Trois ACK dupliques : go-back-N depuis snd_una. */
        c->snd_nxt = c->snd_una;
        c->fast_retx = 0;
        c->tries = 0;
        c->last_send = now;
        inflight = 0;
    } else if (inflight > 0 && now >= c->last_send + RETRY_TICKS) {
        if (c->tries >= (int)MAX_TRIES) {
            serial_write("tcp: a sent segment was never acknowledged - giving up\n");
            c->state = TCPC_FAILED;
            return;
        }
        c->tries++;
        c->snd_nxt = c->snd_una;
        c->dup_acks = 0;
        c->last_send = now;
        inflight = 0;
    }

    /* Fenetre glissante : emettre des segments selon la fenetre du pair et
     * la file d'emission, sans attendre le tick suivant, mais par rafale
     * bornee (TX_BURST_SEGS) : une grosse fenetre ne vide plus 24 segments
     * d'un coup dans le NIC, ce qui rendait le debit dependant de la charge
     * de l'hote TCG et saturait les 4 descripteurs TX du RTL8139. */
    int sent_any = 0;
    int burst = 0;
    for (;;) {
        if (burst >= TX_BURST_SEGS)
            break;
        inflight = (uint32_t)(c->snd_nxt - c->snd_una);
        if (c->tx_len <= 0 || inflight >= (uint32_t)c->tx_len)
            break;
        if (inflight >= c->snd_wnd)
            break;
        int avail = c->tx_len - (int)inflight;
        int wavail = (int)(c->snd_wnd - inflight);
        int n = avail < wavail ? avail : wavail;
        if (n > MSS)
            n = MSS;
        if (n <= 0)
            break;
        uint8_t seg[MSS];
        int pos = (c->tx_head + (int)inflight) % TX_MAX;
        ring_copy_out(c->txbuf, TX_MAX, pos, seg, n);
        uint32_t seq = c->snd_nxt;
        if (tcp_send_raw(c, 0x18, seq, c->rcv_nxt, seg, n) < 0) {
            c->state = TCPC_FAILED;
            return;
        }
        c->snd_nxt += (uint32_t)n;
        sent_any = 1;
        burst++;
    }
    if (sent_any)
        c->last_send = now;

    if (c->ack_pending && now >= c->ack_due)
        send_ack_quiet(c);

    if (c->tx_len == 0 && c->snd_una == c->snd_nxt &&
        !c->fin_sent && c->fin_wanted) {
        if (tcp_send_raw(c, 0x11, c->snd_nxt, c->rcv_nxt, 0, 0) < 0) {
            c->state = TCPC_FAILED;
            return;
        }
        c->snd_nxt++;
        c->fin_sent = 1;
        c->tries = 0;
        c->last_send = now;
        c->state = c->fin_rcvd ? TCPC_CLOSED : TCPC_CLOSING;
        return;
    }

    if (c->state == TCPC_ESTAB && c->tx_len == 0 &&
        c->snd_una == c->snd_nxt) {
        /* Keep-alive : apres KA_IDLE_TICKS sans trafic du pair, une sonde
         * toutes les KA_INTVL_TICKS ; KA_MAX_PROBES sans reponse = abandon. */
        if (c->ka_probes > 0) {
            if (now < c->ka_last + KA_INTVL_TICKS)
                return;
            if (c->ka_probes >= KA_MAX_PROBES) {
                serial_write("tcp: keep-alive timed out - giving up\n");
                c->state = TCPC_FAILED;
                return;
            }
        } else if (now < c->last_rx + KA_IDLE_TICKS) {
            return;
        }
        if (tcp_send_raw(c, 0x10, c->snd_nxt - 1, c->rcv_nxt, 0, 0) < 0) {
            c->state = TCPC_FAILED;
            return;
        }
        c->ka_probes++;
        c->ka_last = now;
        if (c->ka_probes == 1)
            klog("tcp: keep-alive probe sent seq=%u",
                 (unsigned)(c->snd_nxt - 1));
        return;
    }
}

static void reap_conn(int h)
{
    struct tcp_conn *c = &conns[h];
    if (!c->used)
        return;
    if (c->reap && (c->state == TCPC_CLOSED || c->state == TCPC_FAILED)) {
        conn_free(h);
        return;
    }
    if (c->passive && !c->claimed &&
        (c->state == TCPC_CLOSED || c->state == TCPC_FAILED))
        conn_free(h);
}

static void lo_drain_one(void)
{
    if (lo_count <= 0 || lo_draining)
        return;
    uint8_t buf[LO_FRAME];
    int n = lo_q[lo_head].len;
    for (int i = 0; i < n; i++)
        buf[i] = lo_q[lo_head].data[i];
    lo_head = (lo_head + 1) % LO_Q;
    lo_count--;
    lo_draining = 1;
    tcp_input(buf, n);
    lo_draining = 0;
}

void tcp_pump_all(void)
{
    if (lo_draining) {
        for (int i = 0; i < TCP_MAX_CONN; i++)
            if (conns[i].used) pump(&conns[i]);
        return;
    }
    for (int round = 0; round < 64; round++) {
        for (int i = 0; i < TCP_MAX_CONN; i++) {
            if (!conns[i].used) continue;
            pump(&conns[i]);
            reap_conn(i);
        }
        if (lo_count <= 0)
            break;
        lo_drain_one();
    }
}

/* Chaque lot de trames recues est acquitte en fin de pompage (au lieu
 * d'attendre le tick de 10 ms pour un dernier segment isole) : l'ACK par lot
 * reduit les attentes d'ACK differe pendant un transfert sans envoyer un ACK
 * par segment quand plusieurs trames arrivent dans le meme lot. */
static void tcp_flush_acks(void)
{
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        struct tcp_conn *c = &conns[i];
        if (!c->used || c->state != TCPC_ESTAB || c->fin_sent)
            continue;
        if (c->ack_pending)
            send_ack_quiet(c);
    }
}

void tcp_poll(void)
{
    uint8_t frame[2048];
    for (int i = 0; i < 32; i++) {
        int n = netnic_rx(frame, (int)sizeof frame);
        if (n <= 0)
            break;
        tcp_input(frame, n);
    }
    tcp_flush_acks();
    tcp_pump_all();
}

int tcp_active_count(void)
{
    int n = 0;
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        if (!conns[i].used) continue;
        if (i == default_conn &&
            (conns[i].state == TCPC_CLOSED || conns[i].state == TCPC_FAILED))
            continue;            /* tombstone de la connexion par defaut */
        n++;
    }
    return n;
}

/* Octets de tampons RX+TX immobilises par les connexions vivantes :
 * RX_MAX + TX_MAX par slot, comptes pareil que tcp_active_count(). */
int tcp_buffer_bytes(void)
{
    int n = tcp_active_count();
    return n * (RX_MAX + TX_MAX);
}
/* 1 tant qu'une connexion a du travail reseau a faire (donnees en file, en
 * vol, ACK differe en attente, poignee de main ou fermeture) : la boucle
 * d'inactivite evite alors hlt et pompe sans attendre le tick de 10 ms. */
int tcp_want_poll(void)
{
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        struct tcp_conn *c = &conns[i];
        if (!c->used)
            continue;
        if (c->state == TCPC_SYN_SENT || c->state == TCPC_SYN_RCVD ||
            c->state == TCPC_CLOSING)
            return 1;
        if (c->state != TCPC_ESTAB)
            continue;
        if (c->tx_len > 0 || c->ack_pending || c->fin_wanted ||
            c->ka_probes > 0 || c->snd_nxt != c->snd_una)
            return 1;
    }
    return 0;
}

/* Disponibilite sans consommation, pour les attentes bloquees BLOCK_NET. */
int tcp_read_ready_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return 1;
    return c->rx_len > 0 || c->fin_rcvd || c->state == TCPC_CLOSED ||
           c->state == TCPC_FAILED;
}

int tcp_send_room_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return 1;
    if (c->state == TCPC_FAILED || c->state == TCPC_CLOSED)
        return 1;
    return c->tx_len < TX_MAX;
}

int tcp_listen_accept_ready(int listen_id)
{
    struct tcp_conn *l = conn_of(listen_id);
    if (l == NULL || l->state != TCPC_LISTEN)
        return 1;
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        struct tcp_conn *c = &conns[i];
        if (c->used && c->passive && c->accepted && !c->claimed &&
            c->local_port == l->local_port)
            return 1;
    }
    return 0;
}

/* --- API par handle ---------------------------------------------------- */

int tcp_open(const uint8_t *src_ip, const uint8_t *dst_ip,
             const uint8_t *gw_mac, uint16_t port)
{
    struct tcp_conn *c = alloc_conn();
    if (c == NULL)
        return -1;
    for (int i = 0; i < 4; i++) c->our_ip[i] = src_ip[i];
    for (int i = 0; i < 4; i++) c->srv_ip[i] = dst_ip[i];
    for (int i = 0; i < 6; i++) c->gw_mac[i] = gw_mac[i];
    netnic_mac(our_mac);
    c->local_port = alloc_local_port();
    c->srv_port = port;
    c->iss = next_iss();
    c->snd_una = c->iss;
    c->snd_nxt = c->iss;
    c->rcv_nxt = 0;
    c->state = TCPC_SYN_SENT;
    return conn_index(c);
}

int tcp_listen_open(const uint8_t *src_ip, uint16_t port)
{
    if (port == 0)
        return -22;
    for (int i = 0; i < TCP_MAX_CONN; i++)
        if (conns[i].used && conns[i].state == TCPC_LISTEN &&
            conns[i].local_port == port)
            return -98;
    struct tcp_conn *c = alloc_conn();
    if (c == NULL)
        return -1;
    for (int i = 0; i < 4; i++)
        c->our_ip[i] = src_ip ? src_ip[i] : 0;
    netnic_mac(our_mac);
    c->local_port = port;
    c->state = TCPC_LISTEN;
    return conn_index(c);
}

int tcp_listen_accept(int listen_id, uint8_t peer_ip[4], uint16_t *peer_port)
{
    struct tcp_conn *l = conn_of(listen_id);
    if (l == NULL)
        return -9;
    if (l->state != TCPC_LISTEN)
        return -22;
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        struct tcp_conn *c = &conns[i];
        if (!c->used || !c->passive || !c->accepted || c->claimed)
            continue;
        if (c->local_port != l->local_port)
            continue;
        c->claimed = 1;
        if (peer_ip) for (int k = 0; k < 4; k++) peer_ip[k] = c->srv_ip[k];
        if (peer_port) *peer_port = c->srv_port;
        return i;
    }
    return -11;
}

int tcp_connected_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL) return 0;
    return c->state == TCPC_ESTAB || c->state == TCPC_CLOSING;
}

int tcp_failed_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    return c != NULL && c->state == TCPC_FAILED;
}

int tcp_peer_closed_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    return c != NULL && c->fin_rcvd;
}

uint16_t tcp_local_port_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    return c ? c->local_port : 0;
}

int tcp_send_conn(int h, const uint8_t *data, int len)
{
    struct tcp_conn *c = conn_of(h);
    int n = 0, room;

    if (c == NULL || data == 0 || len <= 0)
        return 0;
    if (c->state == TCPC_LISTEN)
        return -1;
    room = TX_MAX - c->tx_len;
    if (len > room)
        len = room;
    if (len > 0) {
        ring_copy_in(c->txbuf, TX_MAX, c->tx_head, c->tx_len, data, len);
        c->tx_len += len;
        n = len;
    }
    return n;
}

int tcp_read_conn(int h, uint8_t *out, int cap)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return -1;
    if (cap <= 0 || out == 0)
        return 0;
    if (c->rx_len > 0) {
        int n = c->rx_len < cap ? c->rx_len : cap;
        ring_copy_out(c->rxbuf, RX_MAX, c->rx_head, out, n);
        c->rx_head = (c->rx_head + n) % RX_MAX;
        c->rx_len -= n;
        if (c->state == TCPC_ESTAB && !c->fin_rcvd) {
            int neww = RX_MAX - c->rx_len;
            if (neww > OUR_WINDOW) neww = OUR_WINDOW;
            if (neww >= (int)c->last_wnd + MSS ||
                (c->rx_len == 0 && c->ack_pending))
                send_ack_quiet(c);
        }
        return n;
    }
    if (c->state == TCPC_FAILED)
        return -2;
    if (c->fin_rcvd || c->state == TCPC_CLOSED)
        return -1;
    return 0;
}

void tcp_close_conn(int h)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return;
    if (c->state == TCPC_SYN_SENT || c->state == TCPC_ESTAB)
        c->state = TCPC_CLOSING;
    c->fin_wanted = 1;
}

int tcp_info_conn(int h, uint8_t local_ip[4], uint16_t *local_port,
                  uint8_t remote_ip[4], uint16_t *remote_port, int *state)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return 0;
    if (local_ip)
        for (int i = 0; i < 4; i++) local_ip[i] = c->our_ip[i];
    if (local_port)
        *local_port = c->local_port;
    if (remote_ip)
        for (int i = 0; i < 4; i++) remote_ip[i] = c->srv_ip[i];
    if (remote_port)
        *remote_port = c->srv_port;
    if (state) {
        switch (c->state) {
        case TCPC_LISTEN:   *state = 0; break;  /* LISTEN */
        case TCPC_ESTAB:    *state = 1; break;  /* ESTABLISHED */
        case TCPC_SYN_SENT: *state = 2; break;
        case TCPC_SYN_RCVD: *state = 3; break;
        case TCPC_CLOSING:  *state = 4; break;
        case TCPC_CLOSED:   *state = 5; break;
        default:            *state = 6; break;
        }
    }
    return 1;
}

void tcp_release(int h)
{
    struct tcp_conn *c = conn_of(h);
    if (c == NULL)
        return;

    if (c->state == TCPC_LISTEN) {
        uint16_t port = c->local_port;
        for (int i = 0; i < TCP_MAX_CONN; i++) {
            if (i == h) continue;
            struct tcp_conn *k = &conns[i];
            if (k->used && k->passive && !k->claimed && k->local_port == port)
                conn_free(i);
        }
        conn_free(h);
        return;
    }
    if (c->state == TCPC_ESTAB) {
        c->state = TCPC_CLOSING;
        c->fin_wanted = 1;
        c->reap = 1;
        return;
    }
    if (c->state == TCPC_CLOSING) {
        /* Never established handshake: nothing to finish politely. */
        if (!c->fin_sent && c->snd_nxt == c->iss) {
            conn_free(h);
            return;
        }
        c->reap = 1;
        return;
    }
    /* SYN_SENT, SYN_RCVD, CLOSED, FAILED, idle */
    conn_free(h);
}

/* --- API historique (connexion par defaut) ----------------------------- */

void tcp_connect(const uint8_t *src_ip, const uint8_t *dst_ip,
                 const uint8_t *mac, uint16_t port)
{
    if (default_conn >= 0)
        tcp_release(default_conn);
    default_conn = tcp_open(src_ip, dst_ip, mac, port);
}

int tcp_connected(void)
{
    return tcp_connected_conn(default_conn);
}

int tcp_failed(void)
{
    return tcp_failed_conn(default_conn);
}

int tcp_peer_closed(void)
{
    return tcp_peer_closed_conn(default_conn);
}

uint16_t tcp_port(void)
{
    struct tcp_conn *c = conn_of(default_conn);
    return c ? c->srv_port : 0;
}

int tcp_send(const uint8_t *data, int len)
{
    if (default_conn < 0)
        return 0;
    return tcp_send_conn(default_conn, data, len);
}

int tcp_read(uint8_t *out, int cap)
{
    if (default_conn < 0)
        return -1;
    return tcp_read_conn(default_conn, out, cap);
}

void tcp_close(void)
{
    tcp_close_conn(default_conn);
}

int tcp_visit(void)
{
    tcp_poll();
    struct tcp_conn *c = conn_of(default_conn);
    if (c == NULL)
        return 1;
    return c->state == TCPC_CLOSED || c->state == TCPC_FAILED;
}
