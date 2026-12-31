/* WindClone — /bin/ip : adresses et routes, facon iproute2.
 *
 *   ip addr [show]                       etat de eth0
 *   ip addr set <ip>[/<prefix>] [gateway <gw>] [dns <dns>]
 *   ip addr add <ip>/<prefix> dev eth0  idem (forme iproute2)
 *   ip addr dhcp                        relance le client DHCP
 *   ip route [show]                     table de routage
 *   ip route add default via <gw>       change la passerelle par defaut
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

static void get_cfg(struct wc_netcfg *c)
{
    if (wc_net_getconfig(c) != 0) {
        nt_puts("ip: cannot read network configuration\n");
        wc_exit(1);
    }
}

static void show_addr(const struct wc_netcfg *c)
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
    unsigned pref = nt_prefix_of_mask(c->mask);

    unsigned n = 0;
    n = nt_app(line, n, sizeof line, "1: eth0: <UP,BROADCAST,RUNNING> mtu 1500");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "    link/ether ");
    n = nt_app(line, n, sizeof line, mac);
    n = nt_app(line, n, sizeof line, " brd ff:ff:ff:ff:ff:ff");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "    inet ");
    n = nt_app(line, n, sizeof line, ip);
    n = nt_app(line, n, sizeof line, "/");
    n = nt_app_dec(line, n, sizeof line, pref);
    n = nt_app(line, n, sizeof line, " brd ");
    n = nt_app(line, n, sizeof line, bcast);
    n = nt_app(line, n, sizeof line, " scope global eth0");
    nt_line(line, n);

    n = 0;
    n = nt_app(line, n, sizeof line, "ip: addr eth0 ip=");
    n = nt_app(line, n, sizeof line, ip);
    n = nt_app(line, n, sizeof line, " prefix=");
    n = nt_app_dec(line, n, sizeof line, pref);
    n = nt_app(line, n, sizeof line, " mask=");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, " gateway=");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, " dns=");
    n = nt_app(line, n, sizeof line, dns);
    n = nt_app(line, n, sizeof line, " mac=");
    n = nt_app(line, n, sizeof line, mac);
    n = nt_app(line, n, sizeof line, c->dhcp ? " dhcp=1" : " dhcp=0");
    n = nt_app(line, n, sizeof line, c->link ? " link=1" : " link=0");
    nt_line(line, n);
}

static void show_route(const struct wc_netcfg *c)
{
    char ip[16], gw[16], mask[16], net[16], line[200];
    nt_put_ip(c->ip, ip);
    nt_put_ip(c->gw, gw);
    nt_put_ip(c->mask, mask);
    uint8_t nb[4];
    for (int i = 0; i < 4; i++)
        nb[i] = (uint8_t)(c->ip[i] & c->mask[i]);
    nt_put_ip(nb, net);
    unsigned pref = nt_prefix_of_mask(c->mask);

    unsigned n = 0;
    n = nt_app(line, n, sizeof line, "default via ");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, c->dhcp ? " dev eth0 proto dhcp metric 100"
                                              : " dev eth0 metric 100");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, net);
    n = nt_app(line, n, sizeof line, "/");
    n = nt_app_dec(line, n, sizeof line, pref);
    n = nt_app(line, n, sizeof line, " dev eth0 proto kernel scope link src ");
    n = nt_app(line, n, sizeof line, ip);
    nt_line(line, n);

    n = 0;
    n = nt_app(line, n, sizeof line, "ip: route default via ");
    n = nt_app(line, n, sizeof line, gw);
    n = nt_app(line, n, sizeof line, " dev eth0");
    nt_line(line, n);
    n = 0;
    n = nt_app(line, n, sizeof line, "ip: route net ");
    n = nt_app(line, n, sizeof line, net);
    n = nt_app(line, n, sizeof line, " mask ");
    n = nt_app(line, n, sizeof line, mask);
    n = nt_app(line, n, sizeof line, " dev eth0 src ");
    n = nt_app(line, n, sizeof line, ip);
    nt_line(line, n);
}

static void set_addr(struct wc_netcfg *c, const char *addr, int argc,
                     char **argv, int i, int route_only)
{
    uint8_t ip[4], mask[4];
    for (int k = 0; k < 4; k++) {
        ip[k] = c->ip[k];
        mask[k] = c->mask[k];
    }
    const char *slash = 0;
    if (addr != 0)              /* `ip route add default` n'a pas d'adresse */
        for (const char *p = addr; *p; p++)
            if (*p == '/')
                slash = p;
    if (route_only) {
        /* ip route add default via <gw> */
    } else if (slash != 0) {
        char ipbuf[20];
        unsigned len = (unsigned)(slash - addr);
        if (len == 0 || len >= sizeof ipbuf) {
            nt_puts("ip: bad address\n");
            wc_exit(1);
        }
        for (unsigned k = 0; k < len; k++)
            ipbuf[k] = addr[k];
        ipbuf[len] = '\0';
        int p = 0;
        for (const char *q = slash + 1; *q; q++) {
            if (*q < '0' || *q > '9') {
                nt_puts("ip: bad prefix\n");
                wc_exit(1);
            }
            p = p * 10 + (*q - '0');
        }
        if (!nt_parse_ip(ipbuf, ip) || !nt_mask_from_prefix(p, mask)) {
            nt_puts("ip: bad address or prefix\n");
            wc_exit(1);
        }
    } else {
        if (!nt_parse_ip(addr, ip)) {
            nt_puts("ip: bad address\n");
            wc_exit(1);
        }
    }
    uint8_t gw[4], dns[4];
    for (int k = 0; k < 4; k++) {
        gw[k] = c->gw[k];
        dns[k] = c->dns[k];
    }
    if (route_only) {
        /* arguments deja verifies par l'appelant : via <gw> */
        if (!nt_parse_ip(argv[i], gw)) {
            nt_puts("ip: bad gateway\n");
            wc_exit(1);
        }
    } else {
        while (i < argc) {
            if ((nt_same(argv[i], "gateway") || nt_same(argv[i], "via")) &&
                i + 1 < argc) {
                if (!nt_parse_ip(argv[++i], gw)) {
                    nt_puts("ip: bad gateway\n");
                    wc_exit(1);
                }
            } else if (nt_same(argv[i], "dns") && i + 1 < argc) {
                if (!nt_parse_ip(argv[++i], dns)) {
                    nt_puts("ip: bad dns\n");
                    wc_exit(1);
                }
            } else if (nt_same(argv[i], "dev") && i + 1 < argc) {
                i++;
            } else {
                nt_puts("ip: unknown option\n");
                wc_exit(1);
            }
            i++;
        }
    }
    for (int k = 0; k < 4; k++) {
        c->ip[k] = ip[k];
        c->mask[k] = mask[k];
        c->gw[k] = gw[k];
        c->dns[k] = dns[k];
    }
    c->dhcp = 0;
    if (wc_net_setconfig(c) != 0) {
        nt_puts("ip: kernel refused the configuration\n");
        wc_exit(1);
    }
    get_cfg(c);
}

void _start(int argc, char **argv)
{
    struct wc_netcfg c;
    get_cfg(&c);
    if (argc < 2) {
        show_addr(&c);
        wc_exit(0);
    }
    const char *obj = argv[1];
    if (nt_same(obj, "a") || nt_same(obj, "addr") || nt_same(obj, "address")) {
        if (argc == 2 || nt_same(argv[2], "show")) {
            show_addr(&c);
            wc_exit(0);
        }
        if (nt_same(argv[2], "dhcp")) {
            c.dhcp = 1;
            if (wc_net_setconfig(&c) != 0) {
                nt_puts("ip: dhcp request failed\n");
                wc_exit(1);
            }
            get_cfg(&c);
            nt_puts("ip: addr eth0 dhcp renewed\n");
            show_addr(&c);
            wc_exit(0);
        }
        if ((nt_same(argv[2], "set") || nt_same(argv[2], "add")) && argc >= 4) {
            set_addr(&c, argv[3], argc, argv, 4, 0);
            char line[120];
            char ip[16], mask[16];
            nt_put_ip(c.ip, ip);
            nt_put_ip(c.mask, mask);
            unsigned n = nt_app(line, 0, sizeof line, "ip: addr eth0 set ip=");
            n = nt_app(line, n, sizeof line, ip);
            n = nt_app(line, n, sizeof line, " netmask ");
            n = nt_app(line, n, sizeof line, mask);
            nt_line(line, n);
            show_addr(&c);
            wc_exit(0);
        }
        nt_puts("ip: usage: ip addr [show|set <ip>/<prefix> ...|add <ip>/<prefix> dev eth0|dhcp]\n");
        wc_exit(1);
    }
    if (nt_same(obj, "r") || nt_same(obj, "route")) {
        if (argc == 2 || nt_same(argv[2], "show") || nt_same(argv[2], "list")) {
            show_route(&c);
            wc_exit(0);
        }
        if (nt_same(argv[2], "add") && argc >= 4 && nt_same(argv[3], "default")) {
            int i = 4;
            if (i + 1 < argc && nt_same(argv[i], "via"))
                i++;
            if (i >= argc) {
                nt_puts("ip: usage: ip route add default via <gw>\n");
                wc_exit(1);
            }
            set_addr(&c, 0, argc, argv, i, 1);
            char line[120], gw[16];
            nt_put_ip(c.gw, gw);
            unsigned n = nt_app(line, 0, sizeof line, "ip: route add default via ");
            n = nt_app(line, n, sizeof line, gw);
            n = nt_app(line, n, sizeof line, " ok");
            nt_line(line, n);
            show_route(&c);
            wc_exit(0);
        }
        nt_puts("ip: usage: ip route [show|add default via <gw>]\n");
        wc_exit(1);
    }
    nt_puts("ip: usage: ip addr ... | ip route ...\n");
    wc_exit(1);
}
