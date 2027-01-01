/* WindClone — /bin/ftpd : serveur FTP (0.1.912).
 *
 *   ftpd [-p PORT] [-r ROOT]   ecoute sur PORT (defaut 21), racine ROOT (defaut /)
 *   ftpd --inetd [-r ROOT]    session sur stdin/stdout (fd 0)
 *
 * USER/PASS (comptes /etc/shadow, anonyme si /etc/ftpusers l'autorise),
 * PWD, CWD, CDUP, LIST, NLST, RETR, STOR, DELE, MKD, RMD, SIZE, PASV/EPSV,
 * PORT, TYPE, QUIT.  Toute sortie de la racine (composant "..", lien
 * symbolique) est refusee avec 550 sans lire le fichier vise.
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

#define FTP_PATH_MAX 512
#define FTP_LINE_MAX 768
#define FTP_FILE_MODE 0644

struct session {
    long ctl;
    int logged;
    int anon;
    uint32_t uid;
    uint32_t gid;
    char user[64];
    char cwd[FTP_PATH_MAX];
    const char *root;
    long pasv_ls;
    int active;
    uint32_t act_ip;
    uint16_t act_port;
};

static int f_put(char *b, int n, int cap, const char *s)
{
    while (*s && n < cap - 1)
        b[n++] = *s++;
    b[n] = '\0';
    return n;
}

static int f_put_u(char *b, int n, int cap, unsigned long long v)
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

static int f_put_2d(char *b, int n, int cap, unsigned v)
{
    if (v < 10 && n < cap - 1)
        b[n++] = '0';
    return f_put_u(b, n, cap, v);
}

static long send_all(long fd, const char *buf, long len)
{
    long off = 0;
    while (off < len) {
        long r = wc_send(fd, buf + off, len - off, 15000);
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

static void reply(long ctl, const char *s)
{
    (void)send_all(ctl, s, (long)wc_strlen(s));
}

static int read_line(long ctl, char *line, int cap)
{
    int n = 0;
    for (;;) {
        char c;
        long r = wc_recv(ctl, &c, 1, 1000);
        if (r == 0)
            return -1;
        if (r < 0) {
            if (r == WC_EAGAIN || r == WC_EINTR)
                continue;
            return -1;
        }
        if (c == '\n')
            break;
        if (c == '\r')
            continue;
        if (n < cap - 1)
            line[n++] = c;
    }
    line[n] = '\0';
    return n;
}

static void trim_arg(char *s)
{
    int n = 0;
    while (s[n])
        n++;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

static int eq_ci(const char *a, const char *b)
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

/* --- comptes et /etc/ftpusers ------------------------------------------- */

static int anonymous_allowed(void)
{
    static char buf[1024];
    long n = ut_read_file("/etc/ftpusers", buf, (int)sizeof buf - 1);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        long a = p, b = e;
        while (a < b && (buf[a] == ' ' || buf[a] == '\t'))
            a++;
        if (a < b && buf[a] != '#') {
            char tok[64];
            int k = 0;
            while (a < b && buf[a] != ' ' && buf[a] != '\t' &&
                   buf[a] != '\r' && k < (int)sizeof tok - 1)
                tok[k++] = buf[a++];
            tok[k] = '\0';
            if (eq_ci(tok, "anonymous") || eq_ci(tok, "ftp") ||
                eq_ci(tok, "allow") || eq_ci(tok, "anonymous=yes") ||
                eq_ci(tok, "ftp=yes"))
                return 1;
        }
        p = (e < n) ? e + 1 : n;
    }
    return 0;
}

static int find_user(const char *name, struct wp_user *out)
{
    static char pwb[ACCOUNT_BUF_MAX];
    if (account_read_users(pwb, (int)sizeof pwb) <= 0)
        return 0;
    return wp_find_user_name(pwb, name, out);
}

/* --- chemins sous la racine --------------------------------------------- */

static void root_trim(const char *root, char *out, int cap)
{
    int n = 0;
    if (root == NULL || root[0] == '\0')
        root = "/";
    while (root[n] && n < cap - 1) {
        out[n] = root[n];
        n++;
    }
    out[n] = '\0';
    while (n > 1 && out[n - 1] == '/')
        out[--n] = '\0';
}

/* Normalise cwd + arg en chemin virtuel absolu.  Refuse tout composant
 * ".." (meme s'il resterait dans la racine) : le serveur repond 550. */
static int resolve_vpath(const char *cwd, const char *arg, char *out, int cap)
{
    char tmp[FTP_PATH_MAX];
    int n = 0;
    if (arg == NULL || arg[0] == '\0')
        arg = ".";
    if (arg[0] == '/') {
        tmp[n++] = '/';
        tmp[n] = '\0';
    } else {
        const char *c = (cwd && cwd[0]) ? cwd : "/";
        for (int i = 0; c[i] && n < cap - 1; i++)
            tmp[n++] = c[i];
        tmp[n] = '\0';
    }
    const char *p = arg;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *s = p;
        while (*p && *p != '/')
            p++;
        int len = (int)(p - s);
        if (len == 1 && s[0] == '.')
            continue;
        if (len == 2 && s[0] == '.' && s[1] == '.')
            return -1;
        if (n == 0 && n < cap - 1)
            tmp[n++] = '/';
        if (n > 1 && tmp[n - 1] != '/')
            tmp[n++] = '/';
        for (int k = 0; k < len && n < cap - 1; k++)
            tmp[n++] = s[k];
    }
    if (n == 0)
        tmp[n++] = '/';
    tmp[n] = '\0';
    while (n > 1 && tmp[n - 1] == '/')
        tmp[--n] = '\0';
    if (n >= cap)
        return -1;
    for (int i = 0; i <= n; i++)
        out[i] = tmp[i];
    return 0;
}

static int make_full(const char *root, const char *vpath, char *out, int cap)
{
    char r[FTP_PATH_MAX];
    root_trim(root, r, (int)sizeof r);
    int n = 0;
    if (r[0] == '/' && r[1] == '\0') {
        for (int i = 0; vpath[i] && n < cap - 1; i++)
            out[n++] = vpath[i];
        if (n == 0 && n < cap - 1)
            out[n++] = '/';
    } else {
        for (int i = 0; r[i] && n < cap - 1; i++)
            out[n++] = r[i];
        for (int i = 0; vpath[i] && n < cap - 1; i++) {
            if (vpath[i] == '/' && n > 0 && out[n - 1] == '/')
                continue;
            out[n++] = vpath[i];
        }
    }
    out[n] = '\0';
    return n < cap ? 0 : -1;
}

/* Refuse tout lien symbolique sur le trajet sous la racine. */
static int no_symlink(const char *root, const char *vpath)
{
    char r[FTP_PATH_MAX], cur[FTP_PATH_MAX];
    root_trim(root, r, (int)sizeof r);
    int n = 0;
    if (!(r[0] == '/' && r[1] == '\0')) {
        for (int i = 0; r[i] && n < (int)sizeof cur - 1; i++)
            cur[n++] = r[i];
        cur[n] = '\0';
    } else {
        cur[0] = '\0';
    }
    const char *p = vpath;
    while (*p) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *s = p;
        while (*p && *p != '/')
            p++;
        int len = (int)(p - s);
        if (len == 1 && s[0] == '.')
            continue;
        if (len == 2 && s[0] == '.' && s[1] == '.')
            return -1;
        if (n + 1 + len >= (int)sizeof cur)
            return -1;
        if (n == 0)
            cur[n++] = '/';
        else if (cur[n - 1] != '/')
            cur[n++] = '/';
        for (int k = 0; k < len; k++)
            cur[n++] = s[k];
        cur[n] = '\0';
        struct wc_stat st;
        long sr = wc_lstat(cur, &st);
        if (sr < 0) {
            if (sr == WC_ENOENT)
                break;
            return -1;
        }
        if (st.type == WC_ENTRY_LINK || (st.mode & 0170000u) == WC_S_IFLNK)
            return -1;
    }
    return 0;
}

static int perm_ok(const struct session *s, const struct wc_stat *st,
                   int need)
{
    if (s->uid == 0)
        return 1;
    int shift = 0;
    if (s->uid == st->uid)
        shift = 6;
    else if (s->gid == st->gid)
        shift = 3;
    unsigned bits = (st->mode >> shift) & 7u;
    return ((int)bits & need) == need;
}

/* Resout un argument de commande et verifie qu'il reste sous la racine.
 * Retourne 0 et remplit vpath + full, ou -1 (550). */
static int resolve_arg(struct session *s, const char *arg, char *vpath,
                       char *full)
{
    if (resolve_vpath(s->cwd, arg, vpath, FTP_PATH_MAX) != 0)
        return -1;
    if (make_full(s->root, vpath, full, FTP_PATH_MAX) != 0)
        return -1;
    if (no_symlink(s->root, vpath) != 0)
        return -1;
    return 0;
}

/* --- LIST / date -------------------------------------------------------- */

static void civil_from_days(long long z, int *y, int *m, int *d)
{
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long yy = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned mm = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yy + (mm <= 2));
    *m = (int)mm;
    *d = (int)dd;
}

static void mode_str(uint32_t mode, int isdir, char out[11])
{
    out[0] = isdir ? 'd' : '-';
    const char *rwx = "rwx";
    for (int i = 0; i < 9; i++) {
        int bit = 1 << (8 - i);
        out[1 + i] = (mode & (uint32_t)bit) ? rwx[i % 3] : '-';
    }
    out[10] = '\0';
}

static void list_line(char *out, int cap, const char *name,
                      const struct wc_stat *st)
{
    static const char *months[12] = { "Jan", "Feb", "Mar", "Apr", "May",
        "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int isdir = st->type == WC_ENTRY_DIR ||
                (st->mode & 0170000u) == WC_S_IFDIR;
    char ms[11];
    mode_str(st->mode, isdir, ms);
    uint64_t t = st->mtime;
    long long days = (long long)(t / 86400u);
    unsigned secs = (unsigned)(t % 86400u);
    int y = 1970, mo = 1, d = 1;
    civil_from_days(days, &y, &mo, &d);
    if (mo < 1 || mo > 12)
        mo = 1;
    int n = 0;
    n = f_put(out, n, cap, ms);
    n = f_put(out, n, cap, " 1 owner group ");
    n = f_put_u(out, n, cap, (unsigned long long)st->size);
    n = f_put(out, n, cap, " ");
    n = f_put(out, n, cap, months[mo - 1]);
    n = f_put(out, n, cap, " ");
    n = f_put_2d(out, n, cap, (unsigned)d);
    n = f_put(out, n, cap, " ");
    n = f_put_2d(out, n, cap, secs / 3600u);
    n = f_put(out, n, cap, ":");
    n = f_put_2d(out, n, cap, (secs / 60u) % 60u);
    n = f_put(out, n, cap, " ");
    n = f_put_u(out, n, cap, (unsigned long long)(y < 0 ? 0 : y));
    n = f_put(out, n, cap, " ");
    n = f_put(out, n, cap, name);
    n = f_put(out, n, cap, "\r\n");
    (void)n;
}

/* --- connexion de donnees ----------------------------------------------- */

static long open_data(struct session *s)
{
    if (s->pasv_ls >= 0) {
        long ls = s->pasv_ls;
        s->pasv_ls = -1;
        long d = wc_accept(ls, 0, 15000);
        wc_sock_close(ls);
        return d;
    }
    if (s->active) {
        s->active = 0;
        long d = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
        if (d < 0)
            return -1;
        if (wc_connect(d, s->act_ip, s->act_port, 10000) != 0) {
            wc_sock_close(d);
            return -1;
        }
        return d;
    }
    return -2;
}

static void data_error_reply(long ctl, long d)
{
    if (d == -2)
        reply(ctl, "425 Use PASV or PORT first\r\n");
    else
        reply(ctl, "425 Cannot open data connection\r\n");
}

static void close_pasv(struct session *s)
{
    if (s->pasv_ls >= 0) {
        wc_sock_close(s->pasv_ls);
        s->pasv_ls = -1;
    }
}

static void do_pasv(struct session *s, int extended)
{
    close_pasv(s);
    s->active = 0;
    long ls = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (ls < 0) {
        reply(s->ctl, "425 Cannot create passive socket\r\n");
        return;
    }
    int base = (int)(wc_getpid() % 1000);
    int port = 0;
    for (int i = 0; i < 400; i++) {
        int p = 41000 + ((base + i) % 1000);
        if (wc_bind(ls, p) == 0) {
            port = p;
            break;
        }
        wc_sock_close(ls);
        ls = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
        if (ls < 0)
            break;
    }
    if (port == 0 || wc_listen(ls, 1) != 0) {
        if (ls >= 0)
            wc_sock_close(ls);
        reply(s->ctl, "425 Cannot listen for passive connection\r\n");
        return;
    }
    s->pasv_ls = ls;
    char b[160];
    int n = 0;
    if (extended) {
        n = f_put(b, n, (int)sizeof b, "229 Entering Extended Passive Mode (|||");
        n = f_put_u(b, n, (int)sizeof b, (unsigned long long)port);
        n = f_put(b, n, (int)sizeof b, "|)\r\n");
    } else {
        n = f_put(b, n, (int)sizeof b, "227 Entering Passive Mode (127,0,0,1,");
        n = f_put_u(b, n, (int)sizeof b, (unsigned long long)(port / 256));
        n = f_put(b, n, (int)sizeof b, ",");
        n = f_put_u(b, n, (int)sizeof b, (unsigned long long)(port % 256));
        n = f_put(b, n, (int)sizeof b, ")\r\n");
    }
    (void)send_all(s->ctl, b, n);
}

static void do_port(struct session *s, const char *arg)
{
    unsigned v[6];
    int vi = 0;
    const char *p = arg;
    while (*p && vi < 6) {
        unsigned x = 0;
        int any = 0;
        while (*p >= '0' && *p <= '9') {
            x = x * 10u + (unsigned)(*p - '0');
            p++;
            any = 1;
        }
        if (!any || x > 255)
            break;
        v[vi++] = x;
        if (*p == ',')
            p++;
        else if (*p == '\0')
            break;
        else
            break;
    }
    if (vi != 6 || *p != '\0') {
        reply(s->ctl, "501 Bad PORT syntax\r\n");
        return;
    }
    close_pasv(s);
    s->act_ip = ((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) |
                ((uint32_t)v[2] << 8) | (uint32_t)v[3];
    s->act_port = (uint16_t)(v[4] * 256u + v[5]);
    s->active = 1;
    reply(s->ctl, "200 PORT command successful\r\n");
}

/* --- commandes de fichiers ---------------------------------------------- */

static void cmd_list(struct session *s, const char *arg, int names_only)
{
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0) {
        reply(s->ctl, "550 Failed to list directory\r\n");
        return;
    }
    struct wc_stat st;
    if (wc_stat(full, &st) != 0) {
        reply(s->ctl, "550 No such file or directory\r\n");
        return;
    }
    int isdir = st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR;
    if (!perm_ok(s, &st, isdir ? 5 : 4)) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    long d = open_data(s);
    if (d < 0) {
        data_error_reply(s->ctl, d);
        return;
    }
    reply(s->ctl, "150 Opening ASCII mode data connection for file list\r\n");
    char line[FTP_LINE_MAX];
    if (!isdir) {
        if (names_only) {
            int n = f_put(line, 0, (int)sizeof line, ut_base(vpath));
            f_put(line, n, (int)sizeof line, "\r\n");
        } else {
            list_line(line, (int)sizeof line, ut_base(vpath), &st);
        }
        (void)send_all(d, line, (long)wc_strlen(line));
    } else {
        unsigned long idx = 0;
        for (;;) {
            struct wc_dirent de;
            if (wc_readdir(full, idx, &de) != 0)
                break;
            idx++;
            if (wc_streq(de.name, ".") || wc_streq(de.name, ".."))
                continue;
            if (names_only) {
                int n = f_put(line, 0, (int)sizeof line, de.name);
                f_put(line, n, (int)sizeof line, "\r\n");
            } else {
                char child[FTP_PATH_MAX];
                ut_join(child, (int)sizeof child, full, de.name);
                struct wc_stat cst;
                if (wc_stat(child, &cst) != 0) {
                    cst.size = de.size;
                    cst.mode = de.flags == WC_ENTRY_DIR ? 040755u : 0100644u;
                    cst.mtime = 0;
                    cst.uid = 0;
                    cst.gid = 0;
                    cst.type = de.flags == WC_ENTRY_DIR ? WC_ENTRY_DIR : 0;
                }
                list_line(line, (int)sizeof line, de.name, &cst);
            }
            (void)send_all(d, line, (long)wc_strlen(line));
        }
    }
    wc_sock_close(d);
    reply(s->ctl, "226 Transfer complete\r\n");
}

static void cmd_retr(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing file name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    struct wc_stat st;
    if (wc_stat(full, &st) != 0) {
        reply(s->ctl, "550 Failed to open file\r\n");
        return;
    }
    int isdir = st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR;
    if (isdir || !perm_ok(s, &st, 4)) {
        reply(s->ctl, "550 Failed to open file\r\n");
        return;
    }
    long f = wc_open(full);
    if (f < 0) {
        reply(s->ctl, "550 Failed to open file\r\n");
        return;
    }
    long d = open_data(s);
    if (d < 0) {
        data_error_reply(s->ctl, d);
        wc_close(f);
        return;
    }
    char msg[256];
    int n = 0;
    n = f_put(msg, n, (int)sizeof msg, "150 Opening BINARY mode data connection for ");
    n = f_put(msg, n, (int)sizeof msg, ut_base(vpath));
    n = f_put(msg, n, (int)sizeof msg, " (");
    n = f_put_u(msg, n, (int)sizeof msg, (unsigned long long)st.size);
    n = f_put(msg, n, (int)sizeof msg, " bytes)\r\n");
    (void)send_all(s->ctl, msg, n);
    char buf[2048];
    int ok = 1;
    for (;;) {
        long r = wc_read(f, buf, sizeof buf);
        if (r < 0) {
            ok = 0;
            break;
        }
        if (r == 0)
            break;
        if (send_all(d, buf, r) < 0) {
            ok = 0;
            break;
        }
    }
    wc_close(f);
    wc_sock_close(d);
    reply(s->ctl, ok ? "226 Transfer complete\r\n"
                     : "426 Connection closed; transfer aborted\r\n");
}

/* Dossier parent d'un chemin virtuel (coupe le dernier composant). */
static void vparent(const char *vpath, char *out, int cap)
{
    int n = (int)wc_strlen(vpath);
    while (n > 1 && vpath[n - 1] != '/')
        n--;
    if (n > 1)
        n--;
    if (n <= 0)
        n = 1;
    int o = 0;
    for (int i = 0; i < n && vpath[i] && o < cap - 1; i++)
        out[o++] = vpath[i];
    if (o == 0 && cap > 0)
        out[o++] = '/';
    out[o] = '\0';
}

static int parent_writable(struct session *s, const char *vpath)
{
    char pv[FTP_PATH_MAX], pf[FTP_PATH_MAX];
    vparent(vpath, pv, (int)sizeof pv);
    if (make_full(s->root, pv, pf, FTP_PATH_MAX) != 0)
        return 0;
    struct wc_stat pst;
    if (wc_stat(pf, &pst) != 0)
        return 0;
    if (!(pst.type == WC_ENTRY_DIR || (pst.mode & 0170000u) == WC_S_IFDIR))
        return 0;
    return perm_ok(s, &pst, 3);
}

/* Un fichier/dossier cree par la session appartient a l'utilisateur connecte.
 * Si le processus ne peut pas changer le proprietaire (hote de test non root),
 * on ouvre les droits pour que l'utilisateur simule garde l'acces. */
static void new_entry_perms(struct session *s, const char *path, int isdir)
{
    unsigned mode = isdir ? 0755u : FTP_FILE_MODE;
    if (s->uid != 0) {
        if (wc_chown(path, (long)s->uid, (long)s->gid) != 0)
            mode = isdir ? 0777u : 0666u;
    }
    (void)wc_chmod(path, (long)mode);
}

static void cmd_stor(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing file name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0 ||
        (vpath[0] == '/' && vpath[1] == '\0')) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    if (!parent_writable(s, vpath)) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    struct wc_stat dst;
    if (wc_stat(full, &dst) == 0) {
        int isdir = dst.type == WC_ENTRY_DIR ||
                    (dst.mode & 0170000u) == WC_S_IFDIR;
        if (isdir || !perm_ok(s, &dst, 2)) {
            reply(s->ctl, "550 Permission denied\r\n");
            return;
        }
    }
    long d = open_data(s);
    if (d < 0) {
        data_error_reply(s->ctl, d);
        return;
    }
    long f = wc_open_flags(full, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (f < 0) {
        wc_sock_close(d);
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    reply(s->ctl, "150 Ok to send data\r\n");
    char buf[2048];
    int ok = 1;
    for (;;) {
        long r = wc_recv(d, buf, sizeof buf, 15000);
        if (r == 0)
            break;
        if (r < 0) {
            if (r == WC_EAGAIN || r == WC_EINTR)
                continue;
            ok = 0;
            break;
        }
        int off = 0;
        while (off < (int)r) {
            long w = wc_write(f, buf + off, (unsigned long)((int)r - off));
            if (w <= 0) {
                ok = 0;
                break;
            }
            off += (int)w;
        }
        if (!ok)
            break;
    }
    wc_close(f);
    wc_sock_close(d);
    if (ok)
        new_entry_perms(s, full, 0);
    reply(s->ctl, ok ? "226 Transfer complete\r\n"
                     : "552 Exceeded storage allocation\r\n");
}

static void cmd_dele(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing file name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0 ||
        (vpath[0] == '/' && vpath[1] == '\0')) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    struct wc_stat st;
    if (wc_stat(full, &st) != 0) {
        reply(s->ctl, "550 No such file\r\n");
        return;
    }
    int isdir = st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR;
    if (isdir) {
        reply(s->ctl, "550 Is a directory\r\n");
        return;
    }
    if (!parent_writable(s, vpath)) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    if (wc_unlink(full) != 0) {
        reply(s->ctl, "550 Delete failed\r\n");
        return;
    }
    reply(s->ctl, "250 Delete operation successful\r\n");
}

static void cmd_mkd(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing directory name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0 ||
        (vpath[0] == '/' && vpath[1] == '\0')) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    if (!parent_writable(s, vpath)) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    if (ut_exists(full) || wc_mkdir(full, 0755) != 0) {
        reply(s->ctl, "550 Create directory failed\r\n");
        return;
    }
    new_entry_perms(s, full, 1);
    char msg[FTP_PATH_MAX + 32];
    int n = 0;
    n = f_put(msg, n, (int)sizeof msg, "257 \"");
    n = f_put(msg, n, (int)sizeof msg, vpath);
    n = f_put(msg, n, (int)sizeof msg, "\" created\r\n");
    (void)send_all(s->ctl, msg, n);
}

static void cmd_rmd(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing directory name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0 ||
        (vpath[0] == '/' && vpath[1] == '\0')) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    struct wc_stat st;
    if (wc_stat(full, &st) != 0) {
        reply(s->ctl, "550 No such directory\r\n");
        return;
    }
    int isdir = st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR;
    if (!isdir) {
        reply(s->ctl, "550 Not a directory\r\n");
        return;
    }
    if (!parent_writable(s, vpath)) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    if (wc_rmdir(full) != 0) {
        reply(s->ctl, "550 Remove directory failed\r\n");
        return;
    }
    reply(s->ctl, "250 Remove directory operation successful\r\n");
}

static void cmd_size(struct session *s, const char *arg)
{
    if (arg[0] == '\0') {
        reply(s->ctl, "501 Missing file name\r\n");
        return;
    }
    char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
    if (resolve_arg(s, arg, vpath, full) != 0) {
        reply(s->ctl, "550 Permission denied\r\n");
        return;
    }
    struct wc_stat st;
    if (wc_stat(full, &st) != 0 ||
        st.type == WC_ENTRY_DIR || (st.mode & 0170000u) == WC_S_IFDIR) {
        reply(s->ctl, "550 No such file\r\n");
        return;
    }
    char b[80];
    int n = 0;
    n = f_put(b, n, (int)sizeof b, "213 ");
    n = f_put_u(b, n, (int)sizeof b, (unsigned long long)st.size);
    n = f_put(b, n, (int)sizeof b, "\r\n");
    (void)send_all(s->ctl, b, n);
}

/* --- session ------------------------------------------------------------ */

static void reset_login(struct session *s)
{
    s->logged = 0;
    s->anon = 0;
    s->uid = 0;
    s->gid = 0;
    s->cwd[0] = '/';
    s->cwd[1] = '\0';
    close_pasv(s);
    s->active = 0;
}

static void serve(struct session *s)
{
    reply(s->ctl, "220 WindClone FTP server ready\r\n");
    char line[FTP_LINE_MAX];
    for (;;) {
        int ln = read_line(s->ctl, line, (int)sizeof line);
        if (ln < 0)
            break;
        if (ln == 0)
            continue;
        char cmd[16];
        int ci = 0;
        int p = 0;
        while (line[p] && line[p] != ' ' && line[p] != '\t' &&
               ci < (int)sizeof cmd - 1) {
            char c = line[p++];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 32);
            cmd[ci++] = c;
        }
        cmd[ci] = '\0';
        while (line[p] == ' ' || line[p] == '\t')
            p++;
        char *arg = line + p;
        trim_arg(arg);

        if (wc_streq(cmd, "QUIT")) {
            reply(s->ctl, "221 Goodbye\r\n");
            break;
        }
        if (wc_streq(cmd, "USER")) {
            reset_login(s);
            if (arg[0] == '\0') {
                reply(s->ctl, "501 Missing user name\r\n");
                continue;
            }
            int k = 0;
            while (arg[k] && k < (int)sizeof s->user - 1) {
                s->user[k] = arg[k];
                k++;
            }
            s->user[k] = '\0';
            if (eq_ci(s->user, "anonymous") || eq_ci(s->user, "ftp")) {
                s->anon = 1;
            } else {
                struct wp_user u;
                if (!find_user(s->user, &u) || !account_has_shadow(s->user)) {
                    s->user[0] = '\0';
                }
            }
            reply(s->ctl, "331 Please specify the password\r\n");
            continue;
        }
        if (wc_streq(cmd, "PASS")) {
            if (s->user[0] == '\0' && !s->anon) {
                reply(s->ctl, "503 Login with USER first\r\n");
                continue;
            }
            if (s->anon) {
                if (!anonymous_allowed()) {
                    reply(s->ctl, "530 Login incorrect\r\n");
                    s->anon = 0;
                    s->user[0] = '\0';
                    continue;
                }
                s->uid = 65534;
                s->gid = 65534;
                s->logged = 1;
                s->cwd[0] = '/';
                s->cwd[1] = '\0';
                reply(s->ctl, "230 Anonymous login ok\r\n");
                continue;
            }
            struct wp_user u;
            if (!find_user(s->user, &u) || !account_password_ok(s->user, arg)) {
                reply(s->ctl, "530 Login incorrect\r\n");
                s->user[0] = '\0';
                continue;
            }
            s->uid = u.uid;
            s->gid = u.gid;
            s->logged = 1;
            s->cwd[0] = '/';
            s->cwd[1] = '\0';
            reply(s->ctl, "230 Login successful\r\n");
            continue;
        }
        if (wc_streq(cmd, "NOOP")) {
            reply(s->ctl, "200 NOOP ok\r\n");
            continue;
        }
        if (wc_streq(cmd, "SYST")) {
            reply(s->ctl, "215 UNIX Type: L8\r\n");
            continue;
        }
        if (wc_streq(cmd, "FEAT")) {
            reply(s->ctl, "211-Features:\r\n PASV\r\n EPSV\r\n SIZE\r\n211 End\r\n");
            continue;
        }
        if (wc_streq(cmd, "OPTS")) {
            reply(s->ctl, "200 Always in UTF8 mode\r\n");
            continue;
        }
        if (!s->logged) {
            reply(s->ctl, "530 Please login with USER and PASS\r\n");
            continue;
        }
        if (wc_streq(cmd, "PWD") || wc_streq(cmd, "XPWD")) {
            char b[FTP_PATH_MAX + 48];
            int n = 0;
            n = f_put(b, n, (int)sizeof b, "257 \"");
            n = f_put(b, n, (int)sizeof b, s->cwd);
            n = f_put(b, n, (int)sizeof b, "\" is the current directory\r\n");
            (void)send_all(s->ctl, b, n);
        } else if (wc_streq(cmd, "CWD") || wc_streq(cmd, "XCWD")) {
            char vpath[FTP_PATH_MAX], full[FTP_PATH_MAX];
            if (resolve_arg(s, arg, vpath, full) != 0) {
                reply(s->ctl, "550 Permission denied\r\n");
                continue;
            }
            struct wc_stat st;
            int isdir = wc_stat(full, &st) == 0 &&
                        (st.type == WC_ENTRY_DIR ||
                         (st.mode & 0170000u) == WC_S_IFDIR);
            if (!isdir || !perm_ok(s, &st, 1)) {
                reply(s->ctl, "550 Failed to change directory\r\n");
                continue;
            }
            int cn = 0;
            for (int i = 0; vpath[i] && i < FTP_PATH_MAX - 1; i++)
                s->cwd[cn++] = vpath[i];
            s->cwd[cn] = '\0';
            reply(s->ctl, "250 Directory successfully changed\r\n");
        } else if (wc_streq(cmd, "CDUP") || wc_streq(cmd, "XCUP")) {
            int n = (int)wc_strlen(s->cwd);
            while (n > 1 && s->cwd[n - 1] != '/')
                n--;
            if (n > 1)
                n--;
            if (n <= 0)
                n = 1;
            s->cwd[n] = '\0';
            reply(s->ctl, "250 Directory successfully changed\r\n");
        } else if (wc_streq(cmd, "LIST")) {
            cmd_list(s, arg, 0);
        } else if (wc_streq(cmd, "NLST")) {
            cmd_list(s, arg, 1);
        } else if (wc_streq(cmd, "RETR")) {
            cmd_retr(s, arg);
        } else if (wc_streq(cmd, "STOR")) {
            cmd_stor(s, arg);
        } else if (wc_streq(cmd, "DELE")) {
            cmd_dele(s, arg);
        } else if (wc_streq(cmd, "MKD") || wc_streq(cmd, "XMKD")) {
            cmd_mkd(s, arg);
        } else if (wc_streq(cmd, "RMD") || wc_streq(cmd, "XRMD")) {
            cmd_rmd(s, arg);
        } else if (wc_streq(cmd, "SIZE")) {
            cmd_size(s, arg);
        } else if (wc_streq(cmd, "PASV")) {
            do_pasv(s, 0);
        } else if (wc_streq(cmd, "EPSV")) {
            do_pasv(s, 1);
        } else if (wc_streq(cmd, "PORT")) {
            do_port(s, arg);
        } else if (wc_streq(cmd, "TYPE")) {
            reply(s->ctl, "200 Type set\r\n");
        } else if (wc_streq(cmd, "MODE")) {
            reply(s->ctl, "200 Mode set\r\n");
        } else if (wc_streq(cmd, "STRU")) {
            reply(s->ctl, "200 Structure set\r\n");
        } else if (wc_streq(cmd, "ALLO")) {
            reply(s->ctl, "202 ALLO not needed\r\n");
        } else if (wc_streq(cmd, "ABOR")) {
            reply(s->ctl, "226 Abort successful\r\n");
        } else {
            reply(s->ctl, "502 Command not implemented\r\n");
        }
    }
    close_pasv(s);
}

static void parse_port(const char *s, int *port)
{
    int v = 0;
    int any = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return;
        v = v * 10 + (s[i] - '0');
        any = 1;
    }
    if (any && v > 0 && v < 65536)
        *port = v;
}

static void session_init(struct session *s, long ctl, const char *root)
{
    s->ctl = ctl;
    s->logged = 0;
    s->anon = 0;
    s->uid = 0;
    s->gid = 0;
    s->user[0] = '\0';
    s->cwd[0] = '/';
    s->cwd[1] = '\0';
    s->root = root;
    s->pasv_ls = -1;
    s->active = 0;
    s->act_ip = 0;
    s->act_port = 0;
}

void _start(int argc, char **argv)
{
    int port = 21;
    const char *root = "/";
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
            ut_err("usage: ftpd [-p PORT] [-r ROOT] | ftpd --inetd [-r ROOT]\n");
            wc_exit(0);
        }
    }
    struct session s;
    session_init(&s, 0, root);
    if (inetd) {
        serve(&s);
        wc_exit(0);
    }
    long ls = wc_socket(WC_AF_INET, WC_SOCK_STREAM, 0);
    if (ls < 0) {
        ut_err("ftpd: socket failed\n");
        wc_exit(1);
    }
    if (wc_bind(ls, port) != 0) {
        ut_err("ftpd: bind failed\n");
        wc_sock_close(ls);
        wc_exit(1);
    }
    if (wc_listen(ls, 8) != 0) {
        ut_err("ftpd: listen failed\n");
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
            session_init(&s, c, root);
            serve(&s);
            wc_sock_close(c);
            wc_exit(0);
        }
        if (pid < 0) {
            session_init(&s, c, root);
            serve(&s);
        }
        wc_sock_close(c);
        while (wc_waitpid(-1, 0, WC_WNOHANG) > 0)
            ;
    }
    wc_sock_close(ls);
    wc_exit(0);
}
