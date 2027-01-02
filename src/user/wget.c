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

/* SHA-256 (FIPS 180-4) pour --sha256 : le fichier est hache au fil de
 * l'ecriture, sans seconde lecture du disque. */
static unsigned sh_h[8];
static unsigned char sh_blk[64];
static unsigned sh_blen;
static unsigned long long sh_total;
static const char hexdig[] = "0123456789abcdef";

static unsigned sh_ror(unsigned x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void sha_transform(const unsigned char *p)
{
    static const unsigned K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
    unsigned w[64];
    for (int t = 0; t < 16; t++)
        w[t] = ((unsigned)p[t*4] << 24) | ((unsigned)p[t*4+1] << 16) |
               ((unsigned)p[t*4+2] << 8) | (unsigned)p[t*4+3];
    for (int t = 16; t < 64; t++) {
        unsigned s0 = sh_ror(w[t-15],7) ^ sh_ror(w[t-15],18) ^ (w[t-15] >> 3);
        unsigned s1 = sh_ror(w[t-2],17) ^ sh_ror(w[t-2],19) ^ (w[t-2] >> 10);
        w[t] = w[t-16] + s0 + w[t-7] + s1;
    }
    unsigned a = sh_h[0], b = sh_h[1], c = sh_h[2], d = sh_h[3];
    unsigned e = sh_h[4], f = sh_h[5], g = sh_h[6], hh = sh_h[7];
    for (int t = 0; t < 64; t++) {
        unsigned S1 = sh_ror(e,6) ^ sh_ror(e,11) ^ sh_ror(e,25);
        unsigned ch = (e & f) ^ (~e & g);
        unsigned t1 = hh + S1 + ch + K[t] + w[t];
        unsigned S0 = sh_ror(a,2) ^ sh_ror(a,13) ^ sh_ror(a,22);
        unsigned maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    sh_h[0] += a; sh_h[1] += b; sh_h[2] += c; sh_h[3] += d;
    sh_h[4] += e; sh_h[5] += f; sh_h[6] += g; sh_h[7] += hh;
}

static void sha_init(void)
{
    static const unsigned H[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    for (int i = 0; i < 8; i++) sh_h[i] = H[i];
    sh_blen = 0;
    sh_total = 0;
}

static void sha_update(const unsigned char *p, unsigned long n)
{
    sh_total += n;
    while (n--) {
        sh_blk[sh_blen++] = *p++;
        if (sh_blen == 64) { sha_transform(sh_blk); sh_blen = 0; }
    }
}

static void sha_final(unsigned char out[32])
{
    unsigned long long bits = sh_total * 8ULL;
    unsigned char pad[72];
    for (int i = 0; i < 72; i++) pad[i] = 0;
    pad[0] = 0x80;
    unsigned need = sh_blen < 56 ? 56 - sh_blen : 120 - sh_blen;
    sha_update(pad, need);
    unsigned char len[8];
    for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha_update(len, 8);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 4; j++)
            out[i*4+j] = (unsigned char)(sh_h[i] >> (24 - 8 * j));
}

static void sha_hex(const unsigned char dig[32], char hex[65])
{
    for (int i = 0; i < 32; i++) {
        hex[i * 2] = hexdig[dig[i] >> 4];
        hex[i * 2 + 1] = hexdig[dig[i] & 15];
    }
    hex[64] = '\0';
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
    /* Un ISO de plusieurs centaines de Mio occupe le CPU (SHA-256, FAT, ATA)
     * plus longtemps que le budget par defaut de 60 s. */
    wc_cpu_limit(60000);
    const char *url = 0;
    const char *outname = 0;
    const char *sha_arg = 0;
    for (int i = 1; i < argc; i++) {
        if (nt_same(argv[i], "-O") && i + 1 < argc) {
            outname = argv[++i];
        } else if (nt_same(argv[i], "--sha256") && i + 1 < argc) {
            sha_arg = argv[++i];
        } else if (argv[i][0] == '-' && argv[i][1] == '-' &&
                   argv[i][2] == 's' && argv[i][3] == 'h' &&
                   argv[i][8] == '=') {
            sha_arg = argv[i] + 9;
        } else if (argv[i][0] != '-') {
            url = argv[i];
        } else {
            nt_puts("wget: unknown option\n");
            wc_exit(1);
        }
    }
    if (url == 0) {
        nt_puts("usage: wget [--sha256 HEX] [-O file] http://host[:port]/path\n");
        wc_exit(1);
    }
    char exphex[65];
    exphex[0] = '\0';
    if (sha_arg != 0) {
        int okhex = 1;
        for (int i = 0; i < 64; i++) {
            char c = sha_arg[i];
            if (c >= '0' && c <= '9') exphex[i] = c;
            else if (c >= 'a' && c <= 'f') exphex[i] = c;
            else if (c >= 'A' && c <= 'F') exphex[i] = (char)(c + 32);
            else { okhex = 0; break; }
        }
        if (!okhex || sha_arg[64] != '\0') {
            nt_puts("wget: sha256 must be 64 hexadecimal digits\n");
            wc_exit(1);
        }
        exphex[64] = '\0';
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

    if (sha_arg != 0)
        sha_init();
    static char buf[32768];
    int code = 0, header_done = 0, header_len = 0;
    unsigned long total = 0;
    unsigned long next_report = 8ul * 1024ul * 1024ul;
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
            if (sha_arg != 0)
                sha_update((const unsigned char *)(buf + header_len),
                           (unsigned long)body);
            total += (unsigned long)body;
            if (total >= next_report) {
                n = nt_app(line, 0, sizeof line, "wget: progress ");
                n = nt_app_dec(line, n, sizeof line, total);
                n = nt_app(line, n, sizeof line, " bytes");
                nt_line(line, n);
                next_report += 8ul * 1024ul * 1024ul;
            }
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
    if (sha_arg != 0) {
        unsigned char digest[32];
        char gothex[65];
        sha_final(digest);
        sha_hex(digest, gothex);
        int same = 1;
        for (int i = 0; i < 64; i++)
            if (gothex[i] != exphex[i]) { same = 0; break; }
        n = nt_app(line, 0, sizeof line, "wget: sha256 ");
        if (same) {
            n = nt_app(line, n, sizeof line, "OK ");
            n = nt_app(line, n, sizeof line, gothex);
            n = nt_app(line, n, sizeof line, " bytes ");
            n = nt_app_dec(line, n, sizeof line, total);
            nt_line(line, n);
        } else {
            n = nt_app(line, n, sizeof line, "mismatch expected=");
            n = nt_app(line, n, sizeof line, exphex);
            n = nt_app(line, n, sizeof line, " got=");
            n = nt_app(line, n, sizeof line, gothex);
            nt_line(line, n);
            wc_exit(9);
        }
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
