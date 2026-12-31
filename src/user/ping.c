/* WindClone — /bin/ping : echo ICMP reel avec les temps de reponse.
 *
 *   ping [-c count] [-W timeout_ms] [-s size] [-i ttl] <hote>
 *
 * Un nom non numerique passe d'abord par une vraie requete DNS vers le
 * serveur annonce par DHCP (ou configure). Ensuite SYS_NET_PING envoie de
 * vraies trames IPv4/ICMP echo et rend la duree de chaque reponse en
 * millisecondes ; la sortie reprend la forme de ping(8).
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

static unsigned long nt_ulong(const char *s)
{
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (unsigned long)(*s - '0');
        s++;
    }
    return v;
}

void _start(int argc, char **argv)
{
    const char *host = 0;
    int count = 4, timeout_ms = 1000, size = 32, ttl = 128;
    for (int i = 1; i < argc; i++) {
        if (nt_same(argv[i], "-c") && i + 1 < argc) {
            count = (int)nt_ulong(argv[++i]);
            if (count < 1) count = 1;
            if (count > 10) count = 10;
        } else if (nt_same(argv[i], "-W") && i + 1 < argc) {
            timeout_ms = (int)nt_ulong(argv[++i]);
        } else if (nt_same(argv[i], "-w") && i + 1 < argc) {
            timeout_ms = (int)nt_ulong(argv[++i]) * 1000;
        } else if (nt_same(argv[i], "-s") && i + 1 < argc) {
            size = (int)nt_ulong(argv[++i]);
            if (size > 256) size = 256;
        } else if (nt_same(argv[i], "-i") && i + 1 < argc) {
            ttl = (int)nt_ulong(argv[++i]);
        } else if (nt_same(argv[i], "-4")) {
            /* IPv4 uniquement : rien a faire */
        } else if (argv[i][0] != '-') {
            host = argv[i];
        } else {
            nt_puts("ping: unknown option\n");
            wc_exit(2);
        }
    }
    if (host == 0) {
        nt_puts("usage: ping [-c count] [-W timeout_ms] [-s size] [-i ttl] host\n");
        wc_exit(2);
    }
    if (timeout_ms < 10) timeout_ms = 10;
    if (ttl < 1 || ttl > 255) ttl = 128;

    char ipstr[20];
    int resolved = 0;
    uint8_t tmp[4];
    if (nt_parse_ip(host, tmp)) {
        nt_put_ip(tmp, ipstr);
        resolved = 1;
    } else {
        long r = wc_dns_resolve(host, ipstr, sizeof ipstr, 4000);
        if (r == 0) {
            resolved = 1;
        } else {
            char line[160];
            unsigned n = nt_app(line, 0, sizeof line, "ping: ");
            n = nt_app(line, n, sizeof line, host);
            n = nt_app(line, n, sizeof line, ": name resolution failed\n");
            nt_line(line, n - 1);
        }
    }
    if (!resolved)
        wc_exit(2);

    char line[200];
    unsigned n = nt_app(line, 0, sizeof line, "PING ");
    n = nt_app(line, n, sizeof line, host);
    n = nt_app(line, n, sizeof line, " (");
    n = nt_app(line, n, sizeof line, ipstr);
    n = nt_app(line, n, sizeof line, ") ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)size);
    n = nt_app(line, n, sizeof line, " data bytes");
    nt_line(line, n);

    struct wc_ping_req req;
    struct wc_ping_result res;
    for (int i = 0; i < 16; i++)
        req.ip[i] = '\0';
    for (int i = 0; ipstr[i] && i < 15; i++)
        req.ip[i] = ipstr[i];
    req.count = count;
    req.timeout_ms = timeout_ms;
    req.size = size;
    req.ttl = ttl;
    long r = wc_net_ping(&req, &res);
    if (r != 0) {
        n = nt_app(line, 0, sizeof line, "ping: request failed error=");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)(-r));
        nt_line(line, n);
        wc_exit(1);
    }

    for (int s = 1; s <= res.sent && s <= 10; s++) {
        if (res.rtts[s - 1] < 0)
            continue;
        n = nt_app(line, 0, sizeof line, "32 bytes from ");
        n = nt_app(line, n, sizeof line, ipstr);
        n = nt_app(line, n, sizeof line, ": icmp_seq=");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)s);
        n = nt_app(line, n, sizeof line, " ttl=");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)res.ttl);
        n = nt_app(line, n, sizeof line, " time=");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)res.rtts[s - 1]);
        n = nt_app(line, n, sizeof line, " ms");
        nt_line(line, n);
    }

    int loss = res.sent > 0 ? ((res.sent - res.recv) * 100) / res.sent : 0;
    n = nt_app(line, 0, sizeof line, "--- ");
    n = nt_app(line, n, sizeof line, host);
    n = nt_app(line, n, sizeof line, " ping statistics ---");
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, "");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.sent);
    n = nt_app(line, n, sizeof line, " packets transmitted, ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.recv);
    n = nt_app(line, n, sizeof line, " received, ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)loss);
    n = nt_app(line, n, sizeof line, "% packet loss");
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, "rtt min/max = ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.rtt_min);
    n = nt_app(line, n, sizeof line, "/");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.rtt_max);
    n = nt_app(line, n, sizeof line, " ms");
    nt_line(line, n);

    n = nt_app(line, 0, sizeof line, "ping: host=");
    n = nt_app(line, n, sizeof line, host);
    n = nt_app(line, n, sizeof line, " ip=");
    n = nt_app(line, n, sizeof line, ipstr);
    n = nt_app(line, n, sizeof line, " sent=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.sent);
    n = nt_app(line, n, sizeof line, " recv=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.recv);
    n = nt_app(line, n, sizeof line, " loss=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)loss);
    n = nt_app(line, n, sizeof line, " rtt_min=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.rtt_min);
    n = nt_app(line, n, sizeof line, " rtt_max=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.rtt_max);
    n = nt_app(line, n, sizeof line, " ttl=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)res.ttl);
    n = nt_app(line, n, sizeof line, res.loopback ? " loopback=1" : " loopback=0");
    nt_line(line, n);
    wc_exit(res.recv > 0 ? 0 : 1);
}
