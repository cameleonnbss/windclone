/* WindClone — /bin/route : la table de routage IPv4 (route -n, route add).
 *
 *   route [-n]                      affiche la table
 *   route add default gw <gw>       change la passerelle par defaut
 *
 * La table n'a que deux entrees, et ce sont les vraies : la route par defaut
 * vers la passerelle de l'interface, et le sous-reseau local calcule a partir
 * de l'adresse et du masque configures.
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

static void table(const struct wc_netcfg *c)
{
    char ip[16], gw[16], mask[16], net[16], line[200];
    nt_put_ip(c->ip, ip);
    nt_put_ip(c->gw, gw);
    nt_put_ip(c->mask, mask);
    uint8_t nb[4];
    for (int i = 0; i < 4; i++)
        nb[i] = (uint8_t)(c->ip[i] & c->mask[i]);
    nt_put_ip(nb, net);

    nt_puts("Kernel IP routing table\n");
    nt_puts("Destination     Gateway         Genmask         Flags Metric Ref    Use Iface\n");
    unsigned n = nt_app(line, 0, sizeof line, "0.0.0.0         ");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, "        0.0.0.0         UG    0      0        0 eth0");
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, net);
    n = nt_app(line, n, sizeof line, "        0.0.0.0         ");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, "   U     0      0        0 eth0");
    nt_line(line, n);

    n = nt_app(line, 0, sizeof line, "route: default via ");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, " dev eth0");
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, "route: net ");
    n = nt_app(line, n, sizeof line, net);
    n = nt_app(line, n, sizeof line, " mask ");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, " dev eth0");
    nt_line(line, n);
}

void _start(int argc, char **argv)
{
    struct wc_netcfg c;
    if (wc_net_getconfig(&c) != 0) {
        nt_puts("route: cannot read network configuration\n");
        wc_exit(1);
    }
    if (argc >= 2 && nt_same(argv[1], "add")) {
        /* route add default gw <gw> */
        int i = 2;
        if (i < argc && nt_same(argv[i], "default"))
            i++;
        if (i < argc && (nt_same(argv[i], "gw") || nt_same(argv[i], "via")))
            i++;
        uint8_t gw[4];
        if (i >= argc || !nt_parse_ip(argv[i], gw)) {
            nt_puts("route: usage: route add default gw <gw>\n");
            wc_exit(1);
        }
        for (int k = 0; k < 4; k++)
            c.gw[k] = gw[k];
        c.dhcp = 0;
        if (wc_net_setconfig(&c) != 0) {
            nt_puts("route: kernel refused the gateway\n");
            wc_exit(1);
        }
        if (wc_net_getconfig(&c) != 0) {
            nt_puts("route: cannot read network configuration\n");
            wc_exit(1);
        }
        char line[120], gws[16];
        nt_put_ip(c.gw, gws);
        unsigned n = nt_app(line, 0, sizeof line, "route: add default gw ");
        n = nt_app(line, n, sizeof line, gws);
        n = nt_app(line, n, sizeof line, " ok");
        nt_line(line, n);
        table(&c);
        wc_exit(0);
    }
    if (argc >= 2 && !nt_same(argv[1], "-n")) {
        nt_puts("route: usage: route [-n] | route add default gw <gw>\n");
        wc_exit(1);
    }
    table(&c);
    wc_exit(0);
}
