/* WindClone — /bin/ifconfig : lire et regler l'interface reseau eth0.
 *
 *   ifconfig                     affiche l'etat de eth0
 *   ifconfig -a                  idem
 *   ifconfig eth0                idem
 *   ifconfig eth0 <ip> netmask <mask> [gateway <gw>] [dns <dns>]
 *   ifconfig eth0 <ip>/<prefix> [gateway <gw>] [dns <dns>]
 *   ifconfig eth0 dhcp           relance le client DHCP (vrai echange)
 *
 * Lecture et reglage passent par SYS_NET_GETCONFIG / SYS_NET_SETCONFIG : le
 * noyau valide (masque contigu, passerelle dans le sous-reseau) et applique
 * a la pile vivante, pas seulement a un affichage.
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

static void show(const struct wc_netcfg *c)
{
    char ip[16], mask[16], gw[16], dns[16], mac[18], bcast[16], line[200];
    nt_put_ip(c->ip, ip);
    nt_put_ip(c->mask, mask);
    nt_put_ip(c->gw, gw);
    nt_put_ip(c->dns, dns);
    nt_format_mac(c->mac, mac);
    uint8_t b[4];
    for (int i = 0; i < 4; i++)
        b[i] = (uint8_t)(c->ip[i] | (uint8_t)~c->mask[i]);
    nt_put_ip(b, bcast);

    unsigned n = 0;
    n = nt_app(line, n, sizeof line, "eth0: flags=4163<UP,BROADCAST,RUNNING>  mtu 1500");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "        inet ");
    n = nt_app(line, n, sizeof line, ip);
    n = nt_app(line, n, sizeof line, "  netmask ");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, "  broadcast ");
    n = nt_app(line, n, sizeof line, bcast);
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "        ether ");
    n = nt_app(line, n, sizeof line, mac);
    n = nt_app(line, n, sizeof line, "  txqueuelen 1000  (Ethernet)");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "        gateway ");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, "  dns ");
    n = nt_app(line, n, sizeof line, dns);
    n = nt_app(line, n, sizeof line, c->dhcp ? "  source dhcp" : "  source manual");
    n = nt_app(line, n, sizeof line, "  lease ");
    n = nt_app_dec(line, n, sizeof line, c->lease_secs);
    n = nt_app(line, n, sizeof line, " s");
    nt_line(line, n);

    n = 0;
    n = nt_app(line, n, sizeof line, "ifconfig: eth0 ip=");
    n = nt_app(line, n, sizeof line, ip);
    n = nt_app(line, n, sizeof line, " mask=");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, " gw=");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, " dns=");
    n = nt_app(line, n, sizeof line, dns);
    n = nt_app(line, n, sizeof line, " mac=");
    n = nt_app(line, n, sizeof line, mac);
    n = nt_app(line, n, sizeof line, c->dhcp ? " dhcp=1" : " dhcp=0");
    n = nt_app(line, n, sizeof line, c->link ? " link=1" : " link=0");
    n = nt_app(line, n, sizeof line, " lease=");
    n = nt_app_dec(line, n, sizeof line, c->lease_secs);
    nt_line(line, n);
}

static void fail(const char *msg)
{
    char line[160];
    unsigned n = nt_app(line, 0, sizeof line, "ifconfig: ");
    n = nt_app(line, n, sizeof line, msg);
    nt_line(line, n);
}

void _start(int argc, char **argv)
{
    struct wc_netcfg c;
    if (wc_net_getconfig(&c) != 0) {
        fail("cannot read network configuration");
        wc_exit(1);
    }

    int i = 1;
    if (i < argc && (nt_same(argv[i], "eth0") || nt_same(argv[i], "e1000") ||
                     nt_same(argv[i], "rtl8139")))
        i++;
    if (i >= argc || nt_same(argv[i], "-a")) {
        show(&c);
        wc_exit(0);
    }

    if (nt_same(argv[i], "dhcp")) {
        c.dhcp = 1;
        long r = wc_net_setconfig(&c);
        if (r != 0) {
            fail("dhcp request failed");
            wc_exit(1);
        }
        if (wc_net_getconfig(&c) != 0) {
            fail("cannot read network configuration");
            wc_exit(1);
        }
        nt_puts("ifconfig: eth0 dhcp renewed\n");
        show(&c);
        wc_exit(0);
    }

    /* Adresse explicite : <ip>[/prefix] puis options nommees. */
    uint8_t ip[4], mask[4], gw[4], dns[4];
    for (int k = 0; k < 4; k++) {
        mask[k] = c.mask[k];
        gw[k] = c.gw[k];
        dns[k] = c.dns[k];
    }
    const char *a = argv[i];
    const char *slash = 0;
    for (const char *p = a; *p; p++)
        if (*p == '/')
            slash = p;
    if (slash != 0) {
        char ipbuf[20];
        unsigned len = (unsigned)(slash - a);
        if (len == 0 || len >= sizeof ipbuf) {
            fail("bad address");
            wc_exit(1);
        }
        for (unsigned k = 0; k < len; k++)
            ipbuf[k] = a[k];
        ipbuf[len] = '\0';
        int p = 0;
        for (const char *q = slash + 1; *q; q++) {
            if (*q < '0' || *q > '9') {
                fail("bad prefix");
                wc_exit(1);
            }
            p = p * 10 + (*q - '0');
        }
        if (!nt_parse_ip(ipbuf, ip) || !nt_mask_from_prefix(p, mask)) {
            fail("bad address or prefix");
            wc_exit(1);
        }
        i++;
    } else {
        if (!nt_parse_ip(a, ip)) {
            fail("usage: ifconfig eth0 <ip> netmask <mask> [gateway <gw>] [dns <dns>] | dhcp");
            wc_exit(1);
        }
        i++;
    }
    while (i < argc) {
        if (nt_same(argv[i], "netmask") && i + 1 < argc) {
            if (!nt_parse_ip(argv[++i], mask)) {
                fail("bad netmask");
                wc_exit(1);
            }
        } else if ((nt_same(argv[i], "gateway") || nt_same(argv[i], "gw")) &&
                   i + 1 < argc) {
            if (!nt_parse_ip(argv[++i], gw)) {
                fail("bad gateway");
                wc_exit(1);
            }
        } else if ((nt_same(argv[i], "dns") || nt_same(argv[i], "nameserver")) &&
                   i + 1 < argc) {
            if (!nt_parse_ip(argv[++i], dns)) {
                fail("bad dns");
                wc_exit(1);
            }
        } else {
            fail("unknown option");
            wc_exit(1);
        }
        i++;
    }

    for (int k = 0; k < 4; k++) {
        c.ip[k] = ip[k];
        c.mask[k] = mask[k];
        c.gw[k] = gw[k];
        c.dns[k] = dns[k];
    }
    c.dhcp = 0;
    if (wc_net_setconfig(&c) != 0) {
        fail("kernel refused the configuration");
        wc_exit(1);
    }
    if (wc_net_getconfig(&c) != 0) {
        fail("cannot read network configuration");
        wc_exit(1);
    }
    nt_puts("ifconfig: eth0 set\n");
    show(&c);
    wc_exit(0);
}
