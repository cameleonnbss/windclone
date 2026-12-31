/* WindClone — /bin/netfail : outil de test des fuites de sockets (0.1.848).
 *
 * Ouvre plusieurs sockets TCP vers un port ferme, tente la connexion, puis
 * sort SANS appeler SYS_SOCK_CLOSE. Le noyau doit rendre les sockets et les
 * connexions TCP du processus mort : sans ce nettoyage, la table de sockets
 * (8 places) et les handles TCP restent occupes pour toujours.
 *
 *   netfail [nombre] [port]     (defauts : 8 sockets, port 9, 10.0.2.2)
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"

static char line[160];

static unsigned app_s(char *out, unsigned n, const char *s)
{
    while (*s && n + 1 < sizeof line)
        out[n++] = *s++;
    return n;
}

static unsigned app_u(char *out, unsigned n, unsigned long v)
{
    char tmp[24];
    unsigned k = 0;
    if (v == 0)
        tmp[k++] = '0';
    while (v > 0) {
        tmp[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k > 0 && n + 1 < sizeof line)
        out[n++] = tmp[--k];
    return n;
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

void _start(int argc, char **argv)
{
    int want = argc > 1 ? (int)ulong(argv[1]) : 8;
    unsigned port = argc > 2 ? (unsigned)ulong(argv[2]) : 9;
    unsigned ip = 0x0a000202u;             /* 10.0.2.2 */
    if (want < 1) want = 1;
    if (want > 8) want = 8;

    int opened = 0, conn_failed = 0, refused = 0;
    for (int i = 0; i < want; i++) {
        long fd = wc_socket(2, 1, 0);      /* AF_INET, SOCK_STREAM */
        if (fd < 0) {
            refused++;
            break;
        }
        opened++;
        long r = wc_connect(fd, ip, port, 250);
        if (r != 0) conn_failed++;
        /* Pas de wc_sock_close(fd) : on sort avec le descripteur ouvert. */
    }

    unsigned n = 0;
    n = app_s(line, n, "netfail: opened ");
    n = app_u(line, n, (unsigned long)opened);
    n = app_s(line, n, " connect_failed ");
    n = app_u(line, n, (unsigned long)conn_failed);
    n = app_s(line, n, " refused ");
    n = app_u(line, n, (unsigned long)refused);
    n = app_s(line, n, " without close\n");
    wc_write(STDOUT_FILENO, line, n);
    wc_exit(0);
}
