/* WindClone — /bin/wget : telecharger une page HTTP/1.0 vers un fichier.
 *
 *   wget [-O fichier] http://hote[:port]/chemin
 *
 * Tout se passe en espace utilisateur au-dessus des sockets du noyau :
 * SYS_SOCKET(SOCK_STREAM), SYS_CONNECT (qui attend la poignee de main en
 * trois temps), SYS_SEND de la requete HTTP/1.0, SYS_RECV bloquant avec delai
 * jusqu'a la fermeture par le serveur, puis SYS_SOCK_CLOSE (FIN propre).
 * Le code de retour HTTP est affiche et renvoye : 0 pour 2xx, 8 pour une
 * erreur HTTP, 1 pour un echec reseau.
 *
 * SPDX-License-Identifier: MIT
 */
#include "nettool.h"

#define RECV_TIMEOUT_MS 5000

static unsigned long ulong(const char *s)
{
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (unsigned long)(*s - '0');
        s++;
    }
    return v;
}

static unsigned long ip_to_u32(const char *s)
{
    uint8_t b[4];
    if (!nt_parse_ip(s, b))
        return 0;
    return ((unsigned long)b[0] << 24) | ((unsigned long)b[1] << 16) |
           ((unsigned long)b[2] << 8) | (unsigned long)b[3];
}

static void err(const char *msg, long code)
{
    char line[160];
    unsigned n = nt_app(line, 0, sizeof line, "wget: ");
    n = nt_app(line, n, sizeof line, msg);
    if (code != 0) {
        n = nt_app(line, n, sizeof line, " (");
        n = nt_app_dec(line, n, sizeof line, (unsigned long)(-code));
        n = nt_app(line, n, sizeof line, ")");
    }
    nt_line(line, n);
}

void _start(int argc, char **argv)
{
    const char *url = 0;
    const char *outname = 0;
    for (int i = 1; i < argc; i++) {
        if (nt_same(argv[i], "-O") && i + 1 < argc) {
            outname = argv[++i];
        } else if (argv[i][0] != '-') {
            url = argv[i];
        } else {
            nt_puts("wget: unknown option\n");
            wc_exit(1);
        }
    }
    if (url == 0) {
        nt_puts("usage: wget [-O file] http://host[:port]/path\n");
        wc_exit(1);
    }
    if (url[0] != 'h' || url[1] != 't' || url[2] != 't' || url[3] != 'p' ||
        url[4] != ':' || url[5] != '/' || url[6] != '/') {
        nt_puts("wget: only http:// URLs are supported\n");
        wc_exit(1);
    }
    const char *p = url + 7;
    const char *host = p;
    while (*p && *p != ':' && *p != '/')
        p++;
    char hostbuf[64];
    unsigned hl = (unsigned)(p - host);
    if (hl == 0 || hl >= sizeof hostbuf) {
        nt_puts("wget: bad host\n");
        wc_exit(1);
    }
    for (unsigned i = 0; i < hl; i++)
        hostbuf[i] = host[i];
    hostbuf[hl] = '\0';
    int port = 80;
    if (*p == ':') {
        p++;
        port = (int)ulong(p);
        while (*p >= '0' && *p <= '9')
            p++;
        if (port <= 0 || port > 65535) {
            nt_puts("wget: bad port\n");
            wc_exit(1);
        }
    }
    char path[256];
    unsigned pl = 0;
    if (*p == '/') {
        while (*p && pl + 1 < sizeof path)
            path[pl++] = *p++;
    } else if (*p == '\0') {
        path[pl++] = '/';
    } else {
        nt_puts("wget: bad URL\n");
        wc_exit(1);
    }
    path[pl] = '\0';

    /* Nom de fichier : -O, sinon le dernier segment du chemin, sinon index.html. */
    char file[64];
    unsigned fl = 0;
    if (outname != 0) {
        unsigned k = (unsigned)wc_strlen(outname);
        if (k == 0 || k >= sizeof file) {
            nt_puts("wget: bad output name\n");
            wc_exit(1);
        }
        for (unsigned i = 0; i < k; i++)
            file[i] = outname[i];
        fl = k;
    } else {
        const char *last = path;
        for (const char *q = path; *q; q++)
            if (*q == '/')
                last = q + 1;
        unsigned k = (unsigned)wc_strlen(last);
        if (k == 0) {
            last = "index.html";
            k = 10;
        }
        if (k >= sizeof file)
            k = (unsigned)sizeof file - 1;
        for (unsigned i = 0; i < k; i++)
            file[i] = last[i];
        fl = k;
    }
    file[fl] = '\0';

    /* Resolution : quadripode direct, ou vraie requete DNS. */
    char ipstr[20];
    unsigned long ip = ip_to_u32(hostbuf);
    if (ip == 0) {
        long r = wc_dns_resolve(hostbuf, ipstr, sizeof ipstr, 4000);
        if (r != 0) {
            err("cannot resolve host", r);
            wc_exit(1);
        }
        ip = ip_to_u32(ipstr);
        if (ip == 0) {
            nt_puts("wget: DNS gave no IPv4 address\n");
            wc_exit(1);
        }
    } else {
        uint8_t b[4];
        b[0] = (uint8_t)(ip >> 24);
        b[1] = (uint8_t)(ip >> 16);
        b[2] = (uint8_t)(ip >> 8);
        b[3] = (uint8_t)ip;
        nt_put_ip(b, ipstr);
    }

    char line[220];
    unsigned n = nt_app(line, 0, sizeof line, "Connecting to ");
    n = nt_app(line, n, sizeof line, hostbuf);
    n = nt_app(line, n, sizeof line, " (");
    n = nt_app(line, n, sizeof line, ipstr);
    n = nt_app(line, n, sizeof line, ") port ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)port);
    nt_line(line, n);

    long fd = wc_socket(2, 1, 0);      /* AF_INET, SOCK_STREAM, 0 */
    if (fd < 0) {
        err("socket failed", fd);
        wc_exit(1);
    }
    long r = wc_connect(fd, (unsigned)ip, (unsigned)port, 5000);
    if (r != 0) {
        err("connect failed", r);
        wc_sock_close(fd);
        wc_exit(1);
    }
    nt_puts("Connected, TCP handshake complete\n");

    /* Requete HTTP/1.0 : le serveur repond puis ferme, pas de chunked. */
    char req[400];
    unsigned qn = 0;
    qn = nt_app(req, qn, sizeof req, "GET ");
    qn = nt_app(req, qn, sizeof req, path);
    qn = nt_app(req, qn, sizeof req, " HTTP/1.0\r\nHost: ");
    qn = nt_app(req, qn, sizeof req, hostbuf);
    if (port != 80) {
        qn = nt_app(req, qn, sizeof req, ":");
        qn = nt_app_dec(req, qn, sizeof req, (unsigned long)port);
    }
    qn = nt_app(req, qn, sizeof req, "\r\nUser-Agent: wget/0.1.842 (WindClone)\r\nAccept: */*\r\n\r\n");
    r = wc_send(fd, req, (long)qn, 3000);
    if (r != (long)qn) {
        err("send failed", r < 0 ? r : -11);
        wc_sock_close(fd);
        wc_exit(1);
    }

    long ofd = wc_open_flags(file, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (ofd < 0) {
        err("cannot create output file", ofd);
        wc_sock_close(fd);
        wc_exit(1);
    }

    static char buf[4096];
    int code = 0, header_done = 0, header_len = 0;
    unsigned long total = 0;
    for (;;) {
        long got = wc_recv(fd, buf + header_len, (long)sizeof buf - header_len,
                           RECV_TIMEOUT_MS);
        if (got < 0) {
            err("receive timed out or failed", got);
            wc_close(ofd);
            wc_sock_close(fd);
            wc_exit(1);
        }
        if (got == 0)
            break;
        int len = header_len + (int)got;
        if (!header_done) {
            /* Cherche la fin des en-tetes CRLFCRLF. */
            int end = -1;
            for (int i = 0; i + 3 < len; i++) {
                if (buf[i] == '\r' && buf[i + 1] == '\n' &&
                    buf[i + 2] == '\r' && buf[i + 3] == '\n') {
                    end = i + 4;
                    break;
                }
            }
            if (end < 0) {
                header_len = len;
                if (header_len >= (int)sizeof buf - 1) {
                    nt_puts("wget: response headers too large\n");
                    wc_close(ofd);
                    wc_sock_close(fd);
                    wc_exit(1);
                }
                continue;
            }
            if (len >= 12 && buf[0] == 'H' && buf[1] == 'T' && buf[2] == 'T' &&
                buf[3] == 'P' && buf[4] == '/') {
                int i = 5;
                while (i < len && buf[i] != ' ')
                    i++;
                if (i + 3 < len && buf[i] == ' ') {
                    code = (buf[i + 1] - '0') * 100 +
                           (buf[i + 2] - '0') * 10 + (buf[i + 3] - '0');
                }
            }
            n = nt_app(line, 0, sizeof line, "HTTP/1.0 response code ");
            n = nt_app_dec(line, n, sizeof line, (unsigned long)code);
            nt_line(line, n);
            header_done = 1;
            header_len = end;
        }
        int body = len - header_len;
        if (body > 0) {
            long w = wc_write(ofd, buf + header_len, (unsigned long)body);
            if (w != (long)body) {
                nt_puts("wget: write failed\n");
                wc_close(ofd);
                wc_sock_close(fd);
                wc_exit(1);
            }
            total += (unsigned long)body;
        }
        header_len = 0;
    }
    (void)header_len;
    wc_close(ofd);
    wc_sock_close(fd);

    if (!header_done || code == 0) {
        nt_puts("wget: invalid HTTP response\n");
        wc_exit(1);
    }
    n = nt_app(line, 0, sizeof line, "wget: HTTP ");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)code);
    n = nt_app(line, n, sizeof line, " bytes ");
    n = nt_app_dec(line, n, sizeof line, total);
    n = nt_app(line, n, sizeof line, " saved ");
    n = nt_app(line, n, sizeof line, file);
    nt_line(line, n);
    n = nt_app(line, 0, sizeof line, "wget: url=");
    n = nt_app(line, n, sizeof line, url);
    n = nt_app(line, n, sizeof line, " ip=");
    n = nt_app(line, n, sizeof line, ipstr);
    n = nt_app(line, n, sizeof line, " port=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)port);
    n = nt_app(line, n, sizeof line, " code=");
    n = nt_app_dec(line, n, sizeof line, (unsigned long)code);
    n = nt_app(line, n, sizeof line, " bytes=");
    n = nt_app_dec(line, n, sizeof line, total);
    n = nt_app(line, n, sizeof line, " file=");
    n = nt_app(line, n, sizeof line, file);
    nt_line(line, n);
    wc_exit((code >= 200 && code < 300) ? 0 : 8);
}
