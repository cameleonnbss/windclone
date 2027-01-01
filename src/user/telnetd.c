/* WindClone — /bin/telnetd : serveur telnet minimal (0.1.909).
 *
 *   telnetd [-p PORT]       ecoute sur PORT (defaut 23)
 *   telnetd --inetd         session sur stdin/stdout (fd 0)
 *
 * Chaque connexion lance /bin/login sur le socket (login: puis mot de passe
 * verifie dans /etc/shadow, puis shell du compte).  A la deconnexion, le
 * shell sort et le socket est ferme proprement.  SPDX-License-Identifier: MIT
 */
#include "utools.h"

static void run_login(long conn)
{
    wc_dup2(conn, 0);
    wc_dup2(conn, 1);
    wc_dup2(conn, 2);
    if (conn > 2)
        wc_sock_close(conn);
    char *argv[2];
    argv[0] = (char *)"/bin/login";
    argv[1] = 0;
    char *envp[2];
    envp[0] = (char *)"PATH=/bin:/usr/bin";
    envp[1] = 0;
    (void)wc_exec("/bin/login", 1, argv, envp);
    ut_err("telnetd: cannot exec /bin/login\n");
    wc_exit(1);
}

static void parse_port(const char *s, int *port)
{
    int v = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return;
        v = v * 10 + (s[i] - '0');
    }
    if (v > 0 && v < 65536)
        *port = v;
}

void _start(int argc, char **argv)
{
    int port = 23;
    int inetd = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-p") || wc_streq(argv[i], "--port")) {
            if (i + 1 < argc)
                parse_port(argv[++i], &port);
        } else if (wc_streq(argv[i], "--inetd") || wc_streq(argv[i], "-i")) {
            inetd = 1;
        } else if (wc_streq(argv[i], "-h") || wc_streq(argv[i], "--help")) {
            ut_err("usage: telnetd [-p PORT] | telnetd --inetd\n");
            wc_exit(0);
        }
    }
    if (inetd)
        run_login(0);

    long ls = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (ls < 0) {
        ut_err("telnetd: socket failed\n");
        wc_exit(1);
    }
    if (wc_bind(ls, port) != 0) {
        ut_err("telnetd: bind failed\n");
        wc_sock_close(ls);
        wc_exit(1);
    }
    if (wc_listen(ls, 8) != 0) {
        ut_err("telnetd: listen failed\n");
        wc_sock_close(ls);
        wc_exit(1);
    }
    for (;;) {
        long c = wc_accept(ls, 0, 200);
        if (c == WC_EAGAIN)
            continue;
        if (c < 0) {
            if (c == WC_EINTR)
                continue;
            break;
        }
        long pid = wc_fork();
        if (pid == 0) {
            wc_sock_close(ls);
            run_login(c);
        }
        if (pid < 0)
            run_login(c);
        wc_sock_close(c);
        while (wc_waitpid(-1, 0, WC_WNOHANG) > 0)
            ;
    }
    wc_sock_close(ls);
    wc_exit(0);
}
