/* WindClone — /bin/netbench : cout des appels systeme reseau chauds (0.1.848).
 *
 * Mesure avec RDTSC, depuis l'espace utilisateur, trois appels du lot sockets :
 *   - socket : creation de socket TCP seule (8 sockets par tour, fermeture
 *     hors mesure), cycles par appel ;
 *   - send : 960 envois de 8 octets (7680 o) sur une connexion TCP etablie
 *     vers un echo serveur de l'hote, file d'emission vide au depart ;
 *   - recv : 960 receptions de 8 octets sur la meme connexion, chaque appel
 *     etant chronometre lorsqu'il ramene des octets deja recus (l'echo des
 *     7680 octets envoyes) ; l'attente se fait par interrogation + sleep(10).
 *
 *   netbench 10.0.2.2 9001
 *
 * Chaque ligne suit le format de /bin/asmbench :
 *   netbench: <nom> <appels> calls = <cycles> cycles/call <description>
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static char out[256];
static unsigned out_len;

static void out_s(const char *s)
{
    while (*s && out_len < sizeof out - 2)
        out[out_len++] = *s++;
}

static void out_u(uint64_t v)
{
    char tmp[24];
    unsigned n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0 && out_len < sizeof out - 2)
        out[out_len++] = tmp[--n];
}

static void out_line(const char *name, uint64_t calls, uint64_t cycles,
                     const char *what)
{
    out_len = 0;
    out_s("netbench: ");
    out_s(name);
    out_s(" ");
    out_u(calls);
    out_s(" calls = ");
    out_u(calls ? cycles / calls : 0);
    out_s(" cycles/call ");
    out_s(what);
    out_s("\n");
    wc_write(STDOUT_FILENO, out, out_len);
}

static void out_bulk(uint64_t bytes, uint64_t cycles, uint64_t kibs)
{
    out_len = 0;
    out_s("netbench: bulk ");
    out_u(bytes);
    out_s(" bytes = ");
    out_u(bytes ? cycles / bytes : 0);
    out_s(" cycles/byte ");
    out_u(kibs);
    out_s(" KiB/s (echo TCP, lots de 4096 o)\n");
    wc_write(STDOUT_FILENO, out, out_len);
}

static void out_msg(const char *s)
{
    unsigned n = 0;
    while (*s && n + 1 < sizeof out)
        out[n++] = *s++;
    wc_write(STDOUT_FILENO, out, n);
}

static unsigned long ulong(const char *s)
{
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (unsigned long)(*s - '0');
        s++;
    }
    return v;
}

static unsigned parse_ip(const char *s)
{
    unsigned ip = 0, part = 0, digits = 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            part = part * 10 + (unsigned)(*s - '0');
            digits++;
        } else if (*s == '.') {
            if (!digits || part > 255)
                return 0;
            ip = (ip << 8) | part;
            part = 0;
            digits = 0;
        } else {
            return 0;
        }
    }
    if (digits)
        ip = (ip << 8) | part;
    return ip;
}

#define SOCK_ROUNDS 1500
#define SOCK_BATCH  8
#define ROUNDS      1
#define SEND_N      960
#define SEND_SZ     8
#define RECV_N      960
#define RECV_SZ     8
/* 8 lots de 120 appels (960 o par lot) : chaque echo est rendu avant le lot
 * suivant, donc la file RX du NIC ne depasse jamais deux petites trames. */
#define BATCHES     8
#define BATCH_N     (SEND_N / BATCHES)
/* Phase debit : 32 lots de 4096 octets (128 Kio) en echo TCP. Chaque lot
 * tient dans la file RX du NIC (5 segments de 1000 octets au plus) et chaque
 * envoi/reception bloquant laisse la boucle d'inactivite pomper TCP. */
#define BULK_CHUNK  4096
#define BULK_ROUNDS 32

static char payload[SEND_SZ];
static char rbuf[RECV_SZ];
static char bulkw[BULK_CHUNK];
static char bulkr[BULK_CHUNK];

void _start(int argc, char **argv)
{
    if (argc < 3) {
        out_msg("netbench: usage: netbench <ip> <port>\n");
        wc_exit(1);
    }
    unsigned ip = parse_ip(argv[1]);
    unsigned port = (unsigned)ulong(argv[2]);
    if (ip == 0 || port == 0 || port > 65535) {
        out_msg("netbench: bad ip or port\n");
        wc_exit(1);
    }

    /* --- socket : creation + fermeture hors mesure, par lots de 8 --- */
    long slot[SOCK_BATCH];
    for (int i = 0; i < SOCK_BATCH; i++) {
        slot[i] = wc_socket(2, 1, 0);
        if (slot[i] < 0) {
            out_msg("netbench: socket warmup failed\n");
            wc_exit(1);
        }
        wc_sock_close(slot[i]);
    }
    uint64_t sock_cycles = 0;
    uint64_t sock_calls = 0;
    int sock_bad = 0;
    for (int r = 0; r < SOCK_ROUNDS; r++) {
        uint64_t t0 = rdtsc();
        for (int i = 0; i < SOCK_BATCH; i++) {
            slot[i] = wc_socket(2, 1, 0);
            if (slot[i] < 0)
                sock_bad = 1;
        }
        uint64_t t1 = rdtsc();
        sock_cycles += t1 - t0;
        sock_calls += SOCK_BATCH;
        for (int i = 0; i < SOCK_BATCH; i++)
            if (slot[i] >= 0)
                wc_sock_close(slot[i]);
        if (sock_bad)
            break;
    }
    if (sock_bad) {
        out_msg("netbench: socket failed\n");
        wc_exit(1);
    }
    out_line("socket", sock_calls, sock_cycles,
             "(SYS_SOCKET seul, SYS_SOCK_CLOSE hors mesure)");

    long fd = wc_socket(2, 1, 0);
    if (fd < 0) {
        out_msg("netbench: socket failed\n");
        wc_exit(1);
    }
    long cr = wc_connect(fd, ip, port, 5000);
    if (cr != 0) {
        out_msg("netbench: connect failed\n");
        wc_sock_close(fd);
        wc_exit(1);
    }

    for (int i = 0; i < SEND_SZ; i++)
        payload[i] = (char)('A' + (i % 23));

    /* --- send/recv : 960 x 8 octets (7680 o, sous la fenetre annoncee de
     * 8000 o). Le serveur echo renvoie le lot ; seuls les appels sont
     * chronometres, le remplissage des tampons est hors mesure. --- */
    uint64_t send_cycles = 0, recv_cycles = 0;
    for (int rnd = 0; rnd < ROUNDS; rnd++) {
        for (int b = 0; b < BATCHES; b++) {
            uint64_t t0 = rdtsc();
            long sent = 0;
            for (int i = 0; i < BATCH_N; i++) {
                long r = wc_send(fd, payload, SEND_SZ, 0);
                if (r != SEND_SZ)
                    break;
                sent += r;
            }
            uint64_t t1 = rdtsc();
            if (sent != (long)BATCH_N * SEND_SZ) {
                out_msg("netbench: send failed\n");
                wc_sock_close(fd);
                wc_exit(1);
            }
            send_cycles += t1 - t0;

            /* Attend l'echo du lot en interrogeant sans bloquer : chaque
             * sleep(10) laisse la boucle d'inactivite pomper TCP (TX puis RX),
             * et seuls les appels recv qui ramenent des octets sont mesures. */
            long got = 0, calls = 0;
            int sleeps = 0;
            while (got < (long)BATCH_N * RECV_SZ && sleeps < 1000) {
                t0 = rdtsc();
                long r = wc_recv(fd, rbuf, RECV_SZ, 0);
                t1 = rdtsc();
                if (r > 0) {
                    got += r;
                    calls++;
                    recv_cycles += t1 - t0;
                    continue;
                }
                if (r == 0 || r == -11) {     /* EAGAIN : pas encore de donnees */
                    wc_sleep(10);
                    sleeps++;
                    continue;
                }
                break;                        /* erreur ou fermeture */
            }
            if (got != (long)BATCH_N * RECV_SZ || calls != BATCH_N) {
                out_msg("netbench: recv failed\n");
                wc_sock_close(fd);
                wc_exit(1);
            }
        }
    }
    out_line("send", (uint64_t)SEND_N * ROUNDS, send_cycles,
             "(SYS_SEND 8 B, file vide)");
    out_line("recv", (uint64_t)RECV_N * ROUNDS, recv_cycles,
             "(SYS_RECV 8 B, donnees en tampon)");

    /* --- debit : echo TCP par lots de 4096 octets, envoi et reception
     * bloquants (timeout 15 s). Le temps mesure couvre les appels, les tours
     * de la boucle d'inactivite et le reseau ; le debit est calcule sur
     * l'horloge 100 Hz du noyau (10 ms), arrondi au Kio/s. --- */
    for (int i = 0; i < BULK_CHUNK; i++)
        bulkw[i] = (char)((i * 7 + 3) & 0x7F);
    uint64_t bulk_bytes = 0, bulk_cycles = 0;
    int bulk_ok = 1, bulk_fail_rnd = -1, bulk_fail_phase = 0;
    long bulk_fail_r = 0, bulk_fail_sent = 0, bulk_fail_got = 0;
    unsigned long btick0 = wc_ticks();
    uint64_t bc0 = rdtsc();
    for (int rnd = 0; rnd < BULK_ROUNDS && bulk_ok; rnd++) {
        long sent = 0, got = 0;
        while (sent < BULK_CHUNK && bulk_ok) {
            long r = wc_send(fd, bulkw + sent, BULK_CHUNK - sent, 15000);
            if (r <= 0) {
                bulk_ok = 0; bulk_fail_rnd = rnd; bulk_fail_phase = 1;
                bulk_fail_r = r; bulk_fail_sent = sent;
                break;
            }
            sent += r;
        }
        while (got < BULK_CHUNK && bulk_ok) {
            long r = wc_recv(fd, bulkr + got, BULK_CHUNK - got, 15000);
            if (r <= 0) {
                bulk_ok = 0; bulk_fail_rnd = rnd; bulk_fail_phase = 2;
                bulk_fail_r = r; bulk_fail_sent = sent; bulk_fail_got = got;
                break;
            }
            got += r;
        }
        for (int i = 0; i < BULK_CHUNK && bulk_ok; i++)
            if (bulkr[i] != bulkw[i]) {
                bulk_ok = 0; bulk_fail_rnd = rnd; bulk_fail_phase = 3;
                bulk_fail_r = i; bulk_fail_sent = sent; bulk_fail_got = got;
                break;
            }
        if (bulk_ok)
            bulk_bytes += BULK_CHUNK;
    }
    uint64_t bc1 = rdtsc();
    unsigned long btick1 = wc_ticks();
    wc_sock_close(fd);
    if (!bulk_ok || bulk_bytes != (uint64_t)BULK_ROUNDS * BULK_CHUNK) {
        out_len = 0;
        out_s("netbench: bulk failed rnd="); out_u((uint64_t)bulk_fail_rnd);
        out_s(" phase="); out_u((uint64_t)bulk_fail_phase);
        out_s(" r="); out_u((uint64_t)(bulk_fail_r < 0 ? -bulk_fail_r : bulk_fail_r));
        out_s(" sent="); out_u((uint64_t)bulk_fail_sent);
        out_s(" got="); out_u((uint64_t)bulk_fail_got);
        out_s("\n");
        wc_write(STDOUT_FILENO, out, out_len);
        wc_exit(1);
    }
    bulk_cycles = bc1 - bc0;
    unsigned long bticks = btick1 > btick0 ? btick1 - btick0 : 1;
    uint64_t kibs = bulk_bytes * 100ULL / bticks / 1024ULL;

    out_bulk(bulk_bytes, bulk_cycles, kibs);

    out_msg("netbench: user selftest ok\n");
    wc_exit(0);
}
