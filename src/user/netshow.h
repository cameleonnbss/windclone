/* WindClone — rendu commun de ss et netstat (0.1.909).
 * Les deux outils lisent la photographie du noyau via SYS_NET_SOCKETS ;
 * aucun port n'est code en dur.  SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NETSHOW_H
#define WINDCLONE_NETSHOW_H

#include "nettool.h"

static const char *ns_state_name(unsigned st, int is_udp)
{
    if (is_udp)
        return "UNCONN";
    switch (st) {
    case WC_TCP_LISTEN:      return "LISTEN";
    case WC_TCP_ESTABLISHED: return "ESTABLISHED";
    case WC_TCP_SYN_SENT:    return "SYN-SENT";
    case WC_TCP_SYN_RECV:    return "SYN-RECV";
    case WC_TCP_CLOSE_WAIT:  return "CLOSE-WAIT";
    case WC_TCP_FIN_WAIT:    return "FIN-WAIT";
    default:                 return "CLOSED";
    }
}

static unsigned ns_app_ip32(char *out, unsigned n, unsigned max, uint32_t ip)
{
    uint8_t b[4];
    b[0] = (uint8_t)(ip >> 24);
    b[1] = (uint8_t)(ip >> 16);
    b[2] = (uint8_t)(ip >> 8);
    b[3] = (uint8_t)ip;
    return nt_app_ip(out, n, max, b);
}

static unsigned ns_app_port(char *out, unsigned n, unsigned max,
                            uint32_t ip, uint16_t port)
{
    n = ns_app_ip32(out, n, max, ip);
    n = nt_app(out, n, max, ":");
    if (port == 0)
        return nt_app(out, n, max, "*");
    return nt_app_dec(out, n, max, port);
}

static int ns_run(int argc, char **argv, int netstat_style)
{
    int want_listen = 0;
    int seen_t = 0, seen_u = 0, show_pid = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err(netstat_style
                   ? "usage: netstat [-lntuap]\n"
                   : "usage: ss [-lntuap]\n");
            return 0;
        }
        if (a[0] == '-' && a[1] != '\0') {
            for (int k = 1; a[k]; k++) {
                char c = a[k];
                if (c == 'l') want_listen = 1;
                else if (c == 't') seen_t = 1;
                else if (c == 'u') seen_u = 1;
                else if (c == 'p') show_pid = 1;
                else if (c == 'a' || c == 'n') { /* defaut */ }
                else if (c == '4' || c == '6') { /* IPv4 seulement */ }
                else {
                    ut_err("unknown option\n");
                    return 2;
                }
            }
        } else if (wc_streq(a, "--tcp")) {
            seen_t = 1;
        } else if (wc_streq(a, "--udp")) {
            seen_u = 1;
        } else if (wc_streq(a, "--listening")) {
            want_listen = 1;
        } else if (wc_streq(a, "--numeric")) {
            /* numerique par defaut */
        }
    }
    int only_tcp = seen_t && !seen_u;
    int only_udp = seen_u && !seen_t;

    struct wc_sock_info list[64];
    long n = wc_net_sockets(list, 64);
    if (n < 0) {
        ut_err(netstat_style ? "netstat: cannot read kernel sockets\n"
                             : "ss: cannot read kernel sockets\n");
        return 1;
    }
    char line[220];
    unsigned ln;
    if (netstat_style) {
        ln = 0;
        ln = nt_app(line, ln, sizeof line,
                    "Proto Recv-Q Send-Q Local Address          Foreign Address        State       PID\n");
        wc_write(1, line, ln);
    } else {
        ln = 0;
        ln = nt_app(line, ln, sizeof line,
                    "Netid State       Recv-Q Send-Q Local Address:Port      Peer Address:Port\n");
        wc_write(1, line, ln);
    }
    for (long i = 0; i < n; i++) {
        struct wc_sock_info *s = &list[i];
        int is_udp = s->type == WC_SOCK_DGRAM;
        if (only_tcp && is_udp)
            continue;
        if (only_udp && !is_udp)
            continue;
        if (want_listen && s->state != WC_TCP_LISTEN)
            continue;
        const char *st = ns_state_name(s->state, is_udp);
        ln = 0;
        if (netstat_style) {
            ln = nt_app(line, ln, sizeof line, is_udp ? "udp   " : "tcp   ");
            ln = nt_app(line, ln, sizeof line, "0      0      ");
            ln = ns_app_port(line, ln, (unsigned)sizeof line,
                             s->local_ip, s->local_port);
            for (int k = ln; k < 40 && ln < sizeof line - 1; k++)
                line[ln++] = ' ';
            ln = ns_app_port(line, ln, (unsigned)sizeof line,
                             s->remote_ip, s->remote_port);
            for (int k = ln; k < 64 && ln < sizeof line - 1; k++)
                line[ln++] = ' ';
            ln = nt_app(line, ln, sizeof line, st);
            if (show_pid) {
                ln = nt_app(line, ln, sizeof line, "  ");
                ln = nt_app_dec(line, ln, sizeof line,
                                (unsigned long)(s->pid > 0 ? s->pid : 0));
            }
        } else {
            ln = nt_app(line, ln, sizeof line, is_udp ? "udp   " : "tcp   ");
            ln = nt_app(line, ln, sizeof line, st);
            for (int k = 13 - (int)wc_strlen(st); k > 0 && ln < sizeof line - 1; k--)
                line[ln++] = ' ';
            ln = nt_app(line, ln, sizeof line, " 0      0      ");
            ln = ns_app_port(line, ln, (unsigned)sizeof line,
                             s->local_ip, s->local_port);
            for (int k = ln; k < 52 && ln < sizeof line - 1; k++)
                line[ln++] = ' ';
            ln = ns_app_port(line, ln, (unsigned)sizeof line,
                             s->remote_ip, s->remote_port);
            if (show_pid) {
                ln = nt_app(line, ln, sizeof line, " pid=");
                ln = nt_app_dec(line, ln, sizeof line,
                                (unsigned long)(s->pid > 0 ? s->pid : 0));
            }
        }
        if (ln + 1 < sizeof line) {
            line[ln++] = '\n';
            wc_write(1, line, ln);
        }
    }
    return 0;
}

#endif
