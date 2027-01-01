/* WindClone — /bin/httpd : serveur HTTP/1.0 minimal (0.1.909).
 *
 *   httpd [-p PORT] [-r ROOT]     ecoute et sert les fichiers de ROOT
 *   httpd --inetd                 sert une requete sur stdin/stdout (fd 0)
 *
 * GET et HEAD, codes 200/404/403, Content-Type selon l'extension, taille
 * exacte, refus de ".." avec 403.  SPDX-License-Identifier: MIT
 */
#include "utools.h"

#define REQ_MAX 8192

static int h_put(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1)
        b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int h_put_u64(char *b, int n, int cap, uint64_t v)
{
    char d[24];
    int k = 0;
    if (v == 0)
        d[k++] = '0';
    while (v > 0 && k < (int)sizeof d) {
        d[k++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (k > 0 && n < cap - 1)
        b[n++] = d[--k];
    b[n] = '\0';
    return n;
}

static int ci_ext_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static const char *content_type(const char *path)
{
    const char *dot = NULL;
    for (const char *p = path; *p; p++)
        if (*p == '.')
            dot = p;
    if (dot == NULL)
        return "application/octet-stream";
    dot++;
    if (ci_ext_eq(dot, "html") || ci_ext_eq(dot, "htm")) return "text/html";
    if (ci_ext_eq(dot, "txt") || ci_ext_eq(dot, "text")) return "text/plain";
    if (ci_ext_eq(dot, "css")) return "text/css";
    if (ci_ext_eq(dot, "js")) return "application/javascript";
    if (ci_ext_eq(dot, "json")) return "application/json";
    if (ci_ext_eq(dot, "png")) return "image/png";
    if (ci_ext_eq(dot, "jpg") || ci_ext_eq(dot, "jpeg")) return "image/jpeg";
    if (ci_ext_eq(dot, "gif")) return "image/gif";
    if (ci_ext_eq(dot, "svg")) return "image/svg+xml";
    return "application/octet-stream";
}

static long send_all(long fd, const char *buf, long len)
{
    long off = 0;
    while (off < len) {
        long r = wc_send(fd, buf + off, len - off, 10000);
        if (r > 0) {
            off += r;
            continue;
        }
        if (r == WC_EINTR || r == WC_EAGAIN)
            continue;
        return -1;
    }
    return 0;
}

static void send_response(long fd, int code, const char *type,
                          const char *body, uint64_t body_len, int head,
                          const char *file_path)
{
    char hdr[512];
    int n = 0;
    if (code == 200)
        n = h_put(hdr, n, sizeof hdr, "HTTP/1.0 200 OK\r\n");
    else if (code == 404)
        n = h_put(hdr, n, sizeof hdr, "HTTP/1.0 404 Not Found\r\n");
    else if (code == 403)
        n = h_put(hdr, n, sizeof hdr, "HTTP/1.0 403 Forbidden\r\n");
    else
        n = h_put(hdr, n, sizeof hdr, "HTTP/1.0 400 Bad Request\r\n");
    n = h_put(hdr, n, sizeof hdr, "Content-Type: ");
    n = h_put(hdr, n, sizeof hdr, type);
    n = h_put(hdr, n, sizeof hdr, "\r\nContent-Length: ");
    n = h_put_u64(hdr, n, sizeof hdr, body_len);
    n = h_put(hdr, n, sizeof hdr, "\r\nConnection: close\r\n\r\n");
    if (send_all(fd, hdr, n) < 0)
        return;
    if (head)
        return;
    if (file_path != NULL) {
        long f = wc_open(file_path);
        if (f < 0)
            return;
        char buf[2048];
        uint64_t sent = 0;
        while (sent < body_len) {
            long r = wc_read(f, buf, sizeof buf);
            if (r <= 0)
                break;
            if (send_all(fd, buf, r) < 0)
                break;
            sent += (uint64_t)r;
        }
        wc_close(f);
    } else if (body != NULL && body_len > 0) {
        (void)send_all(fd, body, (long)body_len);
    }
}

static void serve_one(long fd, const char *root)
{
    char req[REQ_MAX];
    int len = 0;
    int done = 0;
    while (len < REQ_MAX - 1 && !done) {
        long r = wc_recv(fd, req + len, REQ_MAX - 1 - len, 5000);
        if (r <= 0)
            break;
        len += (int)r;
        req[len] = '\0';
        for (int i = 0; i + 3 < len; i++) {
            if (req[i] == '\r' && req[i + 1] == '\n' &&
                req[i + 2] == '\r' && req[i + 3] == '\n') {
                done = 1;
                break;
            }
        }
        if (!done) {
            for (int i = 0; i + 1 < len; i++) {
                if (req[i] == '\n' && req[i + 1] == '\n') {
                    done = 1;
                    break;
                }
            }
        }
    }
    req[len] = '\0';
    if (len == 0)
        return;

    char method[16], target[1024];
    int mi = 0, ti = 0;
    while (req[mi] && req[mi] != ' ' && req[mi] != '\r' &&
           req[mi] != '\n' && mi < (int)sizeof method - 1) {
        method[mi] = req[mi];
        mi++;
    }
    method[mi] = '\0';
    int p = mi;
    while (req[p] == ' ')
        p++;
    while (req[p] && req[p] != ' ' && req[p] != '\r' && req[p] != '\n' &&
           ti < (int)sizeof target - 1) {
        target[ti++] = req[p++];
    }
    target[ti] = '\0';

    int is_head = wc_streq(method, "HEAD");
    int is_get = wc_streq(method, "GET");
    if (!is_get && !is_head) {
        const char *b = "400 Bad Request\n";
        send_response(fd, 400, "text/plain", b, (uint64_t)wc_strlen(b), 0, NULL);
        return;
    }
    if (target[0] != '/' && !(target[0] == 'h' && target[1] == 't' &&
                              target[2] == 't' && target[3] == 'p')) {
        const char *b = "403 Forbidden\n";
        send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        return;
    }
    const char *path = target;
    if (target[0] == 'h') {
        const char *q = target;
        while (*q && *q != '/' && *q != '\0' && !(q[0] == ':' && q[1] == '/' && q[2] == '/'))
            q++;
        if (q[0] == ':' && q[1] == '/' && q[2] == '/') {
            q += 3;
            while (*q && *q != '/')
                q++;
        }
        path = *q ? q : "/";
    }
    char decoded[1024];
    int di = 0;
    for (const char *q = path; *q && *q != '?' && *q != '#'; q++) {
        char c = *q;
        if (c == '%' && q[1] && q[2]) {
            int hi = -1, lo = -1;
            char a = q[1], b = q[2];
            if (a >= '0' && a <= '9') hi = a - '0';
            else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
            else if (a >= 'A' && a <= 'F') hi = a - 'A' + 10;
            if (b >= '0' && b <= '9') lo = b - '0';
            else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
            else if (b >= 'A' && b <= 'F') lo = b - 'A' + 10;
            if (hi < 0 || lo < 0)
                break;
            c = (char)((hi << 4) | lo);
            q += 2;
        }
        if (di < (int)sizeof decoded - 1)
            decoded[di++] = c;
    }
    decoded[di] = '\0';
    if (decoded[0] != '/') {
        const char *b = "403 Forbidden\n";
        send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        return;
    }
    int traversal = 0;
    for (int i = 0; decoded[i]; i++)
        if (decoded[i] == '.' && decoded[i + 1] == '.')
            traversal = 1;
    if (traversal) {
        const char *b = "403 Forbidden\n";
        send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        return;
    }
    char full[1200];
    int fn = 0;
    while (root[fn] && root[fn] != '\0' && fn < (int)sizeof full - 600) {
        full[fn] = root[fn];
        fn++;
    }
    while (fn > 1 && full[fn - 1] == '/')
        fn--;
    const char *dpath = decoded;
    unsigned dl = (unsigned)wc_strlen(dpath);
    int add_index = (dl > 0 && dpath[dl - 1] == '/');
    for (int i = 0; dpath[i] && fn < (int)sizeof full - 64; i++)
        full[fn++] = dpath[i];
    if (add_index) {
        const char *ix = "index.html";
        for (int i = 0; ix[i] && fn < (int)sizeof full - 1; i++)
            full[fn++] = ix[i];
    }
    full[fn] = '\0';

    struct wc_stat st;
    long sr = wc_stat(full, &st);
    if (sr != 0) {
        if (sr == WC_EACCES) {
            const char *b = "403 Forbidden\n";
            send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        } else {
            const char *b = "404 Not Found\n";
            send_response(fd, 404, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        }
        return;
    }
    int is_dir = st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR;
    if (is_dir) {
        const char *b = "403 Forbidden\n";
        send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        return;
    }
    if ((st.mode & 0400) == 0) {
        const char *b = "403 Forbidden\n";
        send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        return;
    }
    long f = wc_open(full);
    if (f < 0) {
        if (f == WC_EACCES) {
            const char *b = "403 Forbidden\n";
            send_response(fd, 403, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        } else {
            const char *b = "404 Not Found\n";
            send_response(fd, 404, "text/plain", b, (uint64_t)wc_strlen(b), is_head, NULL);
        }
        return;
    }
    wc_close(f);
    send_response(fd, 200, content_type(full), NULL, st.size, is_head, full);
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
    int port = 8080;
    const char *root = "/www";
    int inetd = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-p") || wc_streq(argv[i], "--port")) {
            if (i + 1 < argc)
                parse_port(argv[++i], &port);
        } else if (wc_streq(argv[i], "-r") || wc_streq(argv[i], "--root")) {
            if (i + 1 < argc)
                root = argv[++i];
        } else if (wc_streq(argv[i], "--inetd") || wc_streq(argv[i], "-i")) {
            inetd = 1;
        } else if (wc_streq(argv[i], "-h") || wc_streq(argv[i], "--help")) {
            ut_err("usage: httpd [-p PORT] [-r ROOT] | httpd --inetd\n");
            wc_exit(0);
        }
    }
    if (inetd) {
        serve_one(0, root);
        wc_exit(0);
    }
    long ls = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (ls < 0) {
        ut_err("httpd: socket failed\n");
        wc_exit(1);
    }
    if (wc_bind(ls, port) != 0) {
        ut_err("httpd: bind failed\n");
        wc_sock_close(ls);
        wc_exit(1);
    }
    if (wc_listen(ls, 8) != 0) {
        ut_err("httpd: listen failed\n");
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
            serve_one(c, root);
            wc_sock_close(c);
            wc_exit(0);
        }
        if (pid < 0) {
            serve_one(c, root);
        }
        wc_sock_close(c);
        while (wc_waitpid(-1, 0, WC_WNOHANG) > 0)
            ;
    }
    wc_sock_close(ls);
    wc_exit(0);
}
