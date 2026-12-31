/* WindClone — /bin/dns : resolution d'un nom par une vraie requete DNS.
 *
 *   dns <nom>       demande l'enregistrement A au serveur DNS annonce
 *                   (DHCP, ou configure a la main) et affiche l'adresse
 *   dns -s          affiche seulement le serveur DNS utilise
 *
 * Le paquet UDP part du noyau vers le port 53 du serveur, la reponse est
 * analysee, et SYS_DNS_RESOLVE ne rend que le quadripode obtenu.
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

static void show_server(void)
{
    struct wc_netcfg c;
    char srv[16], line[120];
    if (wc_net_getconfig(&c) != 0) {
        nt_puts("dns: cannot read network configuration\n");
        return;
    }
    nt_put_ip(c.dns, srv);
    unsigned n = nt_app(line, 0, sizeof line, "dns: server ");
    n = nt_app(line, n, sizeof line, srv);
    nt_line(line, n);
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        show_server();
        nt_puts("usage: dns <name>\n");
        wc_exit(0);
    }
    if (nt_same(argv[1], "-s")) {
        show_server();
        wc_exit(0);
    }
    const char *name = argv[1];
    char out[20];
    long r = wc_dns_resolve(name, out, sizeof out, 4000);
    char line[200];
    if (r != 0) {
        unsigned n = nt_app(line, 0, sizeof line, "dns: ");
        n = nt_app(line, n, sizeof line, name);
        n = nt_app(line, n, sizeof line, ": resolution failed error=");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)(-r));
        nt_line(line, n);
        wc_exit(1);
    }
    struct wc_netcfg c;
    char srv[16];
    if (wc_net_getconfig(&c) == 0)
        nt_put_ip(c.dns, srv);
    else {
        srv[0] = '?';
        srv[1] = '\0';
    }
    int four = 1;
    for (const char *p = out; *p; p++)
        if (*p == '.')
            four++;
    unsigned n = nt_app(line, 0, sizeof line, name);
    n = nt_app(line, n, sizeof line, " has address ");
    n = nt_app(line, n, sizeof line, out);
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, "dns: ");
    n = nt_app(line, n, sizeof line, name);
    n = nt_app(line, n, sizeof line, " -> ");
    n = nt_app(line, n, sizeof line, out);
    n = nt_app(line, n, sizeof line, " server=");
    n = nt_app(line, n, sizeof line, srv);
    n = nt_app(line, n, sizeof line, " a_records=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)(four > 0 ? 1 : 0));
    nt_line(line, n);
    wc_exit(0);
}
