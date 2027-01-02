/* WindClone - registre Win32 partage avec le registre du bureau (0.1.956).
 *
 * Le stockage est /settings.ini, le fichier du registre du bureau (Regedit) :
 * HKEY_CURRENT_USER\Software\X est la section [Software\X], chaque valeur est
 * une ligne nom=valeur. Les autres ruches sont rangees sous un prefixe
 * (Machine\ pour HKEY_LOCAL_MACHINE) pour ne pas melanger les cles.
 * Lignes : REG_SZ et REG_EXPAND_SZ en texte, REG_DWORD en decimal (type
 * NOMBRE dans Regedit), REG_BINARY en hex:XXYY (type BINAIRE dans Regedit).
 * Chaque appel relit le fichier, donc une valeur ecrite par Regedit est vue
 * par l'application et inversement, sans toucher aux autres cles.
 * Inclus par win32.c apres win32_msg.inc. SPDX-License-Identifier: MIT */
#define RG_FILE "/settings.ini"
#define RG_BUF  8192
#define RG_HANDLES 32
#define RG_HANDLE_BASE 0x9100

struct rg_handle {
    int used;
    char path[192];
};
static struct rg_handle rg_h[RG_HANDLES];
static char rg_buf[RG_BUF];
static char rg_out[RG_BUF + 256];

static void rg_reset(void)
{
    memset(rg_h, 0, sizeof rg_h);
}

static unsigned rg_len(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static char rg_lc(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int rg_ieq_n(const char *a, int alen, const char *b, int blen)
{
    if (alen != blen) return 0;
    for (int i = 0; i < alen; i++)
        if (rg_lc(a[i]) != rg_lc(b[i])) return 0;
    return 1;
}

static int rg_ieq(const char *a, const char *b)
{
    int al = (int)rg_len(a), bl = (int)rg_len(b);
    return rg_ieq_n(a, al, b, bl);
}

static int rg_has_prefix(const char *s, int slen, const char *p, int plen)
{
    return slen >= plen && rg_ieq_n(s, plen, p, plen);
}

/* Normalise une sous-cle : / devient \, pas de separateur en tete ni en fin. */
static int rg_norm(const char *src, char *dst, int cap)
{
    int o = 0;
    int last_sep = 1;
    if (src == NULL) { dst[0] = 0; return 0; }
    for (int i = 0; src[i]; i++) {
        char c = src[i];
        if (c == '/' || c == '\\') {
            if (last_sep) continue;
            if (o + 1 >= cap) return -1;
            dst[o++] = '\\';
            last_sep = 1;
            continue;
        }
        if (o + 1 >= cap) return -1;
        dst[o++] = c;
        last_sep = 0;
    }
    if (o > 0 && dst[o - 1] == '\\') o--;
    dst[o] = 0;
    return 0;
}

static const char *rg_root_prefix(uint64_t h)
{
    switch ((uint32_t)h) {
    case 0x80000000u: return "Classes";
    case 0x80000001u: return "";
    case 0x80000002u: return "Machine";
    case 0x80000003u: return "Users";
    default: return NULL;
    }
}

static int rg_handle_index(uint64_t h)
{
    if (h >= RG_HANDLE_BASE && h < RG_HANDLE_BASE + RG_HANDLES) {
        int i = (int)(h - RG_HANDLE_BASE);
        if (rg_h[i].used) return i;
    }
    return -1;
}

static int64_t rg_handle_new(const char *path)
{
    for (int i = 0; i < RG_HANDLES; i++) {
        if (!rg_h[i].used) {
            rg_h[i].used = 1;
            unsigned n = rg_len(path);
            if (n >= sizeof rg_h[i].path) n = sizeof rg_h[i].path - 1;
            memcpy(rg_h[i].path, path, n);
            rg_h[i].path[n] = 0;
            return RG_HANDLE_BASE + i;
        }
    }
    return 0;
}

/* Resout (hkey, sous-cle) vers le chemin complet dans /settings.ini. */
static int rg_resolve(uint64_t hkey, uint64_t sub, int wide, char *out, int cap)
{
    char base[192];
    const char *root = rg_root_prefix(hkey);
    if (root != NULL) {
        unsigned n = rg_len(root);
        if ((int)n >= cap) return -1;
        memcpy(base, root, n + 1);
    } else {
        int i = rg_handle_index(hkey);
        if (i < 0) return -1;
        unsigned n = rg_len(rg_h[i].path);
        if ((int)n >= (int)sizeof base) return -1;
        memcpy(base, rg_h[i].path, n + 1);
    }
    char raw[192], subn[192];
    raw[0] = 0;
    if (sub != 0) {
        if (wide) {
            if (u_wstr_ascii(sub, raw, sizeof raw) < 0) return -1;
        } else {
            if (u_cstr(sub, raw, sizeof raw) < 0) return -1;
        }
    }
    if (rg_norm(raw, subn, sizeof subn) != 0) return -1;
    int bl = (int)rg_len(base), sl = (int)rg_len(subn);
    if (bl == 0) {
        if (sl >= cap) return -1;
        memcpy(out, subn, (unsigned)sl + 1);
    } else if (sl == 0) {
        if (bl >= cap) return -1;
        memcpy(out, base, (unsigned)bl + 1);
    } else {
        if (bl + 1 + sl >= cap) return -1;
        memcpy(out, base, (unsigned)bl);
        out[bl] = '\\';
        memcpy(out + bl + 1, subn, (unsigned)sl + 1);
    }
    return 0;
}

/* --- lecture / ecriture du fichier INI -------------------------------- */
static int rg_load(void)
{
    int got = state_load(RG_FILE, rg_buf, RG_BUF - 1);
    if (got < 0) got = 0;
    if (got >= RG_BUF) got = RG_BUF - 1;
    rg_buf[got] = 0;
    return got;
}

static int rg_save(int len)
{
    if (len < 0 || len >= RG_BUF + 256) return -1;
    return state_save(RG_FILE, rg_out, len);
}

/* Une ligne [..] : renvoie 1 et copie le nom de section dans name. */
static int rg_section_line(const char *buf, int ls, int le, char *name, int cap)
{
    while (ls < le && (buf[ls] == ' ' || buf[ls] == '\t')) ls++;
    if (ls >= le || buf[ls] != '[') return 0;
    int p = ls + 1, o = 0;
    while (p < le && buf[p] != ']') {
        if (o + 1 < cap) name[o++] = buf[p];
        p++;
    }
    name[o] = 0;
    return 1;
}

static int rg_line_eq(const char *buf, int ls, int le)
{
    int p = ls;
    while (p < le && (buf[p] == ' ' || buf[p] == '\t')) p++;
    if (p >= le) return -1;
    if (buf[p] == ';' || buf[p] == '#') return -1;
    for (int i = p; i < le; i++)
        if (buf[i] == '=') return i;
    return -1;
}

static int rg_key_exists(const char *buf, int len, const char *path)
{
    int pl = (int)rg_len(path);
    if (pl == 0) return 1;
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && buf[pos] != '\n') pos++;
        int le = pos;
        if (le > ls && buf[le - 1] == '\r') le--;
        if (pos < len && buf[pos] == '\n') pos++;
        char sec[192];
        if (rg_section_line(buf, ls, le, sec, sizeof sec)) {
            int sl = (int)rg_len(sec);
            if (rg_ieq_n(sec, sl, path, pl)) return 1;
            if (sl > pl && rg_has_prefix(sec, sl, path, pl) && sec[pl] == '\\')
                return 1;
        }
    }
    return 0;
}

/* Copie une ligne source avec son saut de ligne. */
static int rg_copy_line(char *out, int *o, const char *src, int ls, int le,
                        int had_nl, int cap)
{
    for (int i = ls; i < le; i++) {
        if (*o + 1 >= cap) return -1;
        out[(*o)++] = src[i];
    }
    if (had_nl) {
        if (*o + 1 >= cap) return -1;
        out[(*o)++] = '\n';
    }
    return 0;
}

static int rg_append(char *out, int *o, const char *s, int cap)
{
    for (int i = 0; s[i]; i++) {
        if (*o + 1 >= cap) return -1;
        out[(*o)++] = s[i];
    }
    return 0;
}

/* Insere ou remplace name=val dans la section path. Cree la section si besoin. */
static int rg_set_value(const char *path, const char *name, const char *val)
{
    int len = rg_load();
    int fullcap = RG_BUF + 255;
    int o = 0, found = 0, written = 0, in_target = 0;
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && rg_buf[pos] != '\n') pos++;
        int had_nl = pos < len && rg_buf[pos] == '\n';
        int le = pos;
        if (le > ls && rg_buf[le - 1] == '\r') le--;
        if (pos < len) pos++;
        char sec[192];
        int is_sec = rg_section_line(rg_buf, ls, le, sec, sizeof sec);
        if (is_sec) {
            if (in_target && !written) {
                if (rg_append(rg_out, &o, name, fullcap) < 0 ||
                    rg_append(rg_out, &o, "=", fullcap) < 0 ||
                    rg_append(rg_out, &o, val, fullcap) < 0 ||
                    rg_append(rg_out, &o, "\n", fullcap) < 0)
                    return 8;
                written = 1;
            }
            in_target = rg_ieq(sec, path);
            if (in_target) found = 1;
            if (rg_copy_line(rg_out, &o, rg_buf, ls, le, had_nl, fullcap) < 0)
                return 8;
            continue;
        }
        if (in_target) {
            int eq = rg_line_eq(rg_buf, ls, le);
            if (eq >= 0) {
                int kstart = ls;
                while (kstart < eq && (rg_buf[kstart] == ' ' || rg_buf[kstart] == '\t'))
                    kstart++;
                int kend = eq;
                while (kend > kstart && (rg_buf[kend - 1] == ' ' ||
                                         rg_buf[kend - 1] == '\t'))
                    kend--;
                if (rg_ieq_n(rg_buf + kstart, kend - kstart, name, (int)rg_len(name))) {
                    if (rg_append(rg_out, &o, name, fullcap) < 0 ||
                        rg_append(rg_out, &o, "=", fullcap) < 0 ||
                        rg_append(rg_out, &o, val, fullcap) < 0 ||
                        rg_append(rg_out, &o, "\n", fullcap) < 0)
                        return 8;
                    written = 1;
                    continue;
                }
            }
        }
        if (rg_copy_line(rg_out, &o, rg_buf, ls, le, had_nl, fullcap) < 0)
            return 8;
    }
    if (found) {
        if (!written) {
            if (o > 0 && rg_out[o - 1] != '\n') {
                if (o + 1 >= fullcap) return 8;
                rg_out[o++] = '\n';
            }
            if (rg_append(rg_out, &o, name, fullcap) < 0 ||
                rg_append(rg_out, &o, "=", fullcap) < 0 ||
                rg_append(rg_out, &o, val, fullcap) < 0 ||
                rg_append(rg_out, &o, "\n", fullcap) < 0)
                return 8;
        }
    } else {
        if (o > 0 && rg_out[o - 1] != '\n') {
            if (o + 1 >= fullcap) return 8;
            rg_out[o++] = '\n';
        }
        if (rg_append(rg_out, &o, "[", fullcap) < 0 ||
            rg_append(rg_out, &o, path, fullcap) < 0 ||
            rg_append(rg_out, &o, "]\n", fullcap) < 0 ||
            rg_append(rg_out, &o, name, fullcap) < 0 ||
            rg_append(rg_out, &o, "=", fullcap) < 0 ||
            rg_append(rg_out, &o, val, fullcap) < 0 ||
            rg_append(rg_out, &o, "\n", fullcap) < 0)
            return 8;
    }
    rg_out[o] = 0;
    return rg_save(o) == 0 ? 0 : 5;
}

static int rg_create_section(const char *path)
{
    int len = rg_load();
    if (rg_key_exists(rg_buf, len, path)) return 0;
    int o = 0;
    int fullcap = RG_BUF + 255;
    for (int i = 0; i < len; i++) {
        if (o + 1 >= fullcap) return 8;
        rg_out[o++] = rg_buf[i];
    }
    if (o > 0 && rg_out[o - 1] != '\n') {
        if (o + 1 >= fullcap) return 8;
        rg_out[o++] = '\n';
    }
    if (rg_append(rg_out, &o, "[", fullcap) < 0 ||
        rg_append(rg_out, &o, path, fullcap) < 0 ||
        rg_append(rg_out, &o, "]\n", fullcap) < 0)
        return 8;
    rg_out[o] = 0;
    return rg_save(o) == 0 ? 0 : 5;
}

static int rg_delete_value(const char *path, const char *name)
{
    int len = rg_load();
    int o = 0, in_target = 0, removed = 0;
    int fullcap = RG_BUF + 255;
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && rg_buf[pos] != '\n') pos++;
        int had_nl = pos < len && rg_buf[pos] == '\n';
        int le = pos;
        if (le > ls && rg_buf[le - 1] == '\r') le--;
        if (pos < len) pos++;
        char sec[192];
        if (rg_section_line(rg_buf, ls, le, sec, sizeof sec)) {
            in_target = rg_ieq(sec, path);
        } else if (in_target) {
            int eq = rg_line_eq(rg_buf, ls, le);
            if (eq >= 0) {
                int kstart = ls;
                while (kstart < eq && (rg_buf[kstart] == ' ' || rg_buf[kstart] == '\t'))
                    kstart++;
                int kend = eq;
                while (kend > kstart && (rg_buf[kend - 1] == ' ' ||
                                         rg_buf[kend - 1] == '\t'))
                    kend--;
                if (rg_ieq_n(rg_buf + kstart, kend - kstart, name, (int)rg_len(name))) {
                    removed = 1;
                    continue;
                }
            }
        }
        if (rg_copy_line(rg_out, &o, rg_buf, ls, le, had_nl, fullcap) < 0)
            return 8;
    }
    if (!removed) return 2;
    rg_out[o] = 0;
    return rg_save(o) == 0 ? 0 : 5;
}

static int rg_delete_key(const char *path)
{
    int pl = (int)rg_len(path);
    if (pl == 0) return 87;
    int len = rg_load();
    if (!rg_key_exists(rg_buf, len, path)) return 2;
    int o = 0, skip = 0;
    int fullcap = RG_BUF + 255;
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && rg_buf[pos] != '\n') pos++;
        int had_nl = pos < len && rg_buf[pos] == '\n';
        int le = pos;
        if (le > ls && rg_buf[le - 1] == '\r') le--;
        if (pos < len) pos++;
        char sec[192];
        if (rg_section_line(rg_buf, ls, le, sec, sizeof sec)) {
            int sl = (int)rg_len(sec);
            skip = rg_ieq_n(sec, sl, path, pl) ||
                   (sl > pl && rg_has_prefix(sec, sl, path, pl) && sec[pl] == '\\');
        }
        if (skip) continue;
        if (rg_copy_line(rg_out, &o, rg_buf, ls, le, had_nl, fullcap) < 0)
            return 8;
    }
    rg_out[o] = 0;
    return rg_save(o) == 0 ? 0 : 5;
}

static int rg_enum_key(const char *path, uint32_t want, char *out, int cap)
{
    int len = rg_load();
    int pl = (int)rg_len(path);
    char seen[24][48];
    int nseen = 0;
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && rg_buf[pos] != '\n') pos++;
        int le = pos;
        if (le > ls && rg_buf[le - 1] == '\r') le--;
        if (pos < len) pos++;
        char sec[192];
        if (!rg_section_line(rg_buf, ls, le, sec, sizeof sec)) continue;
        int sl = (int)rg_len(sec);
        const char *rest = NULL;
        if (pl == 0) {
            rest = sec;
        } else if (sl > pl && rg_has_prefix(sec, sl, path, pl) && sec[pl] == '\\') {
            rest = sec + pl + 1;
        }
        if (rest == NULL || *rest == 0) continue;
        char child[48];
        int cl = 0;
        while (rest[cl] && rest[cl] != '\\' && cl < 47) {
            child[cl] = rest[cl];
            cl++;
        }
        child[cl] = 0;
        if (cl == 0) continue;
        int dup = 0;
        for (int i = 0; i < nseen; i++)
            if (rg_ieq(seen[i], child)) { dup = 1; break; }
        if (dup) continue;
        if (nseen < 24) {
            memcpy(seen[nseen], child, (unsigned)cl + 1);
            nseen++;
        }
    }
    if ((int)want >= nseen) return 259;
    unsigned n = rg_len(seen[want]);
    if ((int)n >= cap) n = (unsigned)(cap - 1);
    memcpy(out, seen[want], n);
    out[n] = 0;
    return 0;
}

/* --- conversion valeur <-> texte INI ---------------------------------- */
static int rg_u32_to_dec(uint32_t v, char *out)
{
    char tmp[16];
    int n = 0, o = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) out[o++] = tmp[--n];
    out[o] = 0;
    return o;
}

static int rg_format_value(uint32_t type, uint64_t data, uint32_t cb, int wide,
                           char *out, int cap)
{
    if (type == 1 || type == 2) {
        char text[256];
        if (wide) {
            if (data == 0 || u_wstr_ascii(data, text, sizeof text) < 0) return 87;
        } else {
            uint32_t n = cb;
            if (data == 0) return 87;
            if (n == 0) return 87;
            if (n > sizeof text - 1) n = sizeof text - 1;
            if (!u_read(data, text, n)) return 87;
            text[n] = 0;
        }
        int o = 0;
        for (int i = 0; text[i] && o + 1 < cap; i++) {
            char c = text[i];
            if (c == '\n' || c == '\r') c = ' ';
            if (c == '=') c = ' ';
            out[o++] = c;
        }
        out[o] = 0;
        return 0;
    }
    if (type == 4) {
        uint32_t v = 0;
        if (cb < 4 || data == 0 || !u_read(data, &v, 4)) return 87;
        rg_u32_to_dec(v, out);
        return 0;
    }
    if (type == 3) {
        static const char hex[] = "0123456789ABCDEF";
        if (cb > 60) cb = 60;
        int o = 0;
        const char pre[] = "hex:";
        for (int i = 0; pre[i] && o + 1 < cap; i++) out[o++] = pre[i];
        for (uint32_t i = 0; i < cb; i++) {
            uint8_t b = 0;
            if (!u_read(data + i, &b, 1)) return 87;
            if (o + 2 >= cap) break;
            out[o++] = hex[(b >> 4) & 15];
            out[o++] = hex[b & 15];
        }
        out[o] = 0;
        return 0;
    }
    return 87;
}

struct rg_dec {
    uint32_t type;
    uint8_t bytes[256];
    uint32_t size;
};

static int rg_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode le texte INI d'une valeur. Les types suivent les conventions de
 * Regedit : hex: -> REG_BINARY, nombre -> REG_DWORD, %VAR% -> REG_EXPAND_SZ,
 * sinon REG_SZ. */
static void rg_decode(const char *val, struct rg_dec *d)
{
    memset(d, 0, sizeof *d);
    int vl = (int)rg_len(val);
    if (vl >= 4 && rg_lc(val[0]) == 'h' && rg_lc(val[1]) == 'e' &&
        rg_lc(val[2]) == 'x' && val[3] == ':') {
        d->type = 3;
        uint32_t n = 0;
        int hi = -1;
        for (int i = 4; i < vl && n < sizeof d->bytes; i++) {
            int h = rg_hexval(val[i]);
            if (h < 0) continue;
            if (hi < 0) hi = h;
            else {
                d->bytes[n++] = (uint8_t)((hi << 4) | h);
                hi = -1;
            }
        }
        d->size = n;
        return;
    }
    int i = 0, neg = 0, digits = 0;
    uint64_t num = 0;
    if (i < vl && val[i] == '-') { neg = 1; i++; }
    for (; i < vl; i++) {
        if (val[i] < '0' || val[i] > '9') { digits = 0; break; }
        digits++;
        num = num * 10 + (uint64_t)(val[i] - '0');
    }
    if (digits > 0) {
        uint32_t v = neg ? (uint32_t)(-(int32_t)num) : (uint32_t)num;
        d->type = 4;
        d->size = 4;
        memcpy(d->bytes, &v, 4);
        return;
    }
    int expand = 0;
    for (int k = 0; k < vl; k++)
        if (val[k] == '%') expand = 1;
    d->type = expand ? 2 : 1;
    unsigned n = (unsigned)vl;
    if (n > sizeof d->bytes - 1) n = sizeof d->bytes - 1;
    memcpy(d->bytes, val, n);
    d->bytes[n] = 0;
    d->size = n + 1;
}

/* Ecrit une valeur vers le pointeur utilisateur (RegQueryValueEx / EnumValue). */
static int64_t rg_put_data(uint64_t data, uint64_t szp, struct rg_dec *d, int wide)
{
    uint32_t need = d->size;
    uint8_t wbuf[512];
    const uint8_t *src = d->bytes;
    if (wide && (d->type == 1 || d->type == 2)) {
        unsigned chars = d->size > 0 ? d->size - 1 : 0;
        if (chars > 250) chars = 250;
        for (unsigned i = 0; i < chars; i++) {
            wbuf[i * 2] = d->bytes[i];
            wbuf[i * 2 + 1] = 0;
        }
        wbuf[chars * 2] = 0;
        wbuf[chars * 2 + 1] = 0;
        need = (chars + 1) * 2;
        src = wbuf;
    }
    if (data != 0) {
        uint32_t cap = 0;
        if (szp == 0 || !u_read(szp, &cap, 4)) return 87;
        if (cap < need) {
            u_write(szp, &need, 4);
            return 234;
        }
        if (need != 0 && !u_write(data, src, need)) return 87;
    }
    if (szp != 0) u_write(szp, &need, 4);
    return 0;
}

/* Cherche une valeur dans la section path. Renvoie 1 et copie le texte. */
static int rg_find_value(const char *buf, int len, const char *path,
                         const char *name, char *val, int cap)
{
    int in_target = 0, namelen = (int)rg_len(name);
    int pos = 0;
    while (pos < len) {
        int ls = pos;
        while (pos < len && buf[pos] != '\n') pos++;
        int le = pos;
        if (le > ls && buf[le - 1] == '\r') le--;
        if (pos < len) pos++;
        char sec[192];
        if (rg_section_line(buf, ls, le, sec, sizeof sec)) {
            in_target = rg_ieq(sec, path);
            continue;
        }
        if (!in_target) continue;
        int eq = rg_line_eq(buf, ls, le);
        if (eq < 0) continue;
        int kstart = ls;
        while (kstart < eq && (buf[kstart] == ' ' || buf[kstart] == '\t')) kstart++;
        int kend = eq;
        while (kend > kstart && (buf[kend - 1] == ' ' || buf[kend - 1] == '\t'))
            kend--;
        if (!rg_ieq_n(buf + kstart, kend - kstart, name, namelen)) continue;
        int o = 0;
        for (int i = eq + 1; i < le && o + 1 < cap; i++) val[o++] = buf[i];
        val[o] = 0;
        return 1;
    }
    return 0;
}

/* --- point d'entree : intercepte les API du registre ------------------- */
static int64_t rg_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    int upcalled = 0;
    (void)upcalled;
    switch (id) {
    case WIN32_API_RegOpenKeyExA:
    case WIN32_API_RegOpenKeyExW: {
        int wide = id == WIN32_API_RegOpenKeyExW;
        char path[192];
        if (rg_resolve(a1, a2, wide, path, sizeof path) != 0) return 2;
        int len = rg_load();
        if (!rg_key_exists(rg_buf, len, path)) return 2;
        uint64_t ph = arg_on_stack(f, 5);
        int64_t h = rg_handle_new(path);
        if (h == 0) return 8;
        if (ph == 0 || !u_write(ph, &h, 8)) return 87;
        return 0;
    }
    case WIN32_API_RegCreateKeyExA:
    case WIN32_API_RegCreateKeyExW: {
        int wide = id == WIN32_API_RegCreateKeyExW;
        char path[192];
        if (rg_resolve(a1, a2, wide, path, sizeof path) != 0) return 87;
        int len = rg_load();
        int existed = rg_key_exists(rg_buf, len, path);
        if (!existed) {
            int cr = rg_create_section(path);
            if (cr != 0) return cr;
        }
        uint64_t ph = arg_on_stack(f, 8);
        uint64_t disp = arg_on_stack(f, 9);
        int64_t h = rg_handle_new(path);
        if (h == 0) return 8;
        uint32_t d = existed ? 2u : 1u;
        if (ph == 0 || !u_write(ph, &h, 8)) return 87;
        if (disp != 0) u_write(disp, &d, 4);
        return 0;
    }
    case WIN32_API_RegSetValueExA:
    case WIN32_API_RegSetValueExW: {
        int wide = id == WIN32_API_RegSetValueExW;
        int hi = rg_handle_index(a1);
        if (hi < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        uint32_t type = (uint32_t)a4;
        uint64_t data = arg_on_stack(f, 5);
        uint32_t cb = (uint32_t)arg_on_stack(f, 6);
        char val[160];
        int fr = rg_format_value(type, data, cb, wide, val, sizeof val);
        if (fr != 0) return fr;
        int r = rg_set_value(rg_h[hi].path, name, val);
        if (r == 0) {
            serial_write("win32: RegSetValue key ");
            serial_write(rg_h[hi].path);
            serial_write(" name ");
            serial_write(name);
            serial_write(" type ");
            serial_write_dec(type);
            serial_write("\n");
        }
        return r;
    }
    case WIN32_API_RegQueryValueExA:
    case WIN32_API_RegQueryValueExW: {
        int wide = id == WIN32_API_RegQueryValueExW;
        int hi = rg_handle_index(a1);
        if (hi < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        int len = rg_load();
        char val[160];
        if (!rg_find_value(rg_buf, len, rg_h[hi].path, name, val, sizeof val))
            return 2;
        struct rg_dec d;
        rg_decode(val, &d);
        if (a4 != 0) { uint32_t ty = d.type; u_write(a4, &ty, 4); }
        return rg_put_data(arg_on_stack(f, 5), arg_on_stack(f, 6), &d, wide);
    }
    case WIN32_API_RegEnumValueA:
    case WIN32_API_RegEnumValueW: {
        int wide = id == WIN32_API_RegEnumValueW;
        int hi = rg_handle_index(a1);
        if (hi < 0) return 6;
        uint32_t want = (uint32_t)a2;
        uint64_t nameptr = a3, cchptr = a4;
        uint64_t typtr = arg_on_stack(f, 6);
        uint64_t data = arg_on_stack(f, 7), szp = arg_on_stack(f, 8);
        int len = rg_load();
        int in_target = 0, seen = 0;
        int pos = 0;
        while (pos < len) {
            int ls = pos;
            while (pos < len && rg_buf[pos] != '\n') pos++;
            int le = pos;
            if (le > ls && rg_buf[le - 1] == '\r') le--;
            if (pos < len) pos++;
            char sec[192];
            if (rg_section_line(rg_buf, ls, le, sec, sizeof sec)) {
                in_target = rg_ieq(sec, rg_h[hi].path);
                continue;
            }
            if (!in_target) continue;
            int eq = rg_line_eq(rg_buf, ls, le);
            if (eq < 0) continue;
            int kstart = ls;
            while (kstart < eq && (rg_buf[kstart] == ' ' || rg_buf[kstart] == '\t'))
                kstart++;
            int kend = eq;
            while (kend > kstart && (rg_buf[kend - 1] == ' ' ||
                                     rg_buf[kend - 1] == '\t'))
                kend--;
            int nlen = kend - kstart;
            if (seen++ != (int)want) continue;
            if (nameptr != 0 && cchptr != 0) {
                uint32_t cap = 0;
                if (!u_read(cchptr, &cap, 4)) return 87;
                if ((int)cap < nlen + 1) {
                    uint32_t need = (uint32_t)(nlen + 1);
                    u_write(cchptr, &need, 4);
                    return 234;
                }
                if (wide) {
                    uint16_t wname[64];
                    if (nlen > 62) nlen = 62;
                    for (int i = 0; i < nlen; i++)
                        wname[i] = (uint16_t)(unsigned char)rg_buf[kstart + i];
                    wname[nlen] = 0;
                    if (!u_write(nameptr, wname, (uint64_t)(nlen + 1) * 2)) return 87;
                } else {
                    if (!u_write(nameptr, rg_buf + kstart, (uint64_t)nlen)) return 87;
                    uint8_t z = 0;
                    if (!u_write(nameptr + (uint64_t)nlen, &z, 1)) return 87;
                }
                uint32_t got = (uint32_t)nlen;
                u_write(cchptr, &got, 4);
            }
            char val[160];
            int o = 0;
            for (int i = eq + 1; i < le && o + 1 < (int)sizeof val; i++)
                val[o++] = rg_buf[i];
            val[o] = 0;
            struct rg_dec d;
            rg_decode(val, &d);
            if (typtr != 0) { uint32_t ty = d.type; u_write(typtr, &ty, 4); }
            return rg_put_data(data, szp, &d, wide);
        }
        return 259;
    }
    case WIN32_API_RegDeleteValueA:
    case WIN32_API_RegDeleteValueW: {
        int wide = id == WIN32_API_RegDeleteValueW;
        int hi = rg_handle_index(a1);
        if (hi < 0) return 6;
        char name[64];
        name[0] = 0;
        if (a2 != 0) {
            if (wide) { if (u_wstr_ascii(a2, name, sizeof name) < 0) return 87; }
            else if (u_cstr(a2, name, sizeof name) < 0) return 87;
        }
        return rg_delete_value(rg_h[hi].path, name);
    }
    case WIN32_API_RegDeleteKeyA:
    case WIN32_API_RegDeleteKeyW: {
        int wide = id == WIN32_API_RegDeleteKeyW;
        char path[192];
        if (rg_resolve(a1, a2, wide, path, sizeof path) != 0) return 2;
        return rg_delete_key(path);
    }
    case WIN32_API_RegEnumKeyExA:
    case WIN32_API_RegEnumKeyExW: {
        int wide = id == WIN32_API_RegEnumKeyExW;
        int hi = rg_handle_index(a1);
        if (hi < 0) return 6;
        char child[64];
        int r = rg_enum_key(rg_h[hi].path, (uint32_t)a2, child, sizeof child);
        if (r != 0) return r;
        int cl = (int)rg_len(child);
        uint32_t cap = 0;
        if (a4 != 0) u_read(a4, &cap, 4);
        if (cap == 0) return 87;
        if ((int)cap < cl + 1) {
            uint32_t need = (uint32_t)(cl + 1);
            if (a4 != 0) u_write(a4, &need, 4);
            return 234;
        }
        if (wide) {
            uint16_t wname[64];
            for (int k = 0; k < cl && k < 63; k++) wname[k] = (uint16_t)(unsigned char)child[k];
            wname[cl < 63 ? cl : 63] = 0;
            if (!u_write(a3, wname, (uint64_t)(cl + 1) * 2)) return 87;
        } else {
            if (!u_write(a3, child, (uint64_t)cl + 1)) return 87;
        }
        if (a4 != 0) { uint32_t got = (uint32_t)cl; u_write(a4, &got, 4); }
        uint64_t classptr = arg_on_stack(f, 5);
        uint64_t classlen = arg_on_stack(f, 6);
        if (classptr != 0 && classlen != 0) {
            uint32_t z = 0;
            u_write(classptr, &z, 1);
            u_write(classlen, &z, 4);
        }
        return 0;
    }
    case WIN32_API_RegCloseKey: {
        int hi = rg_handle_index(a1);
        if (hi >= 0) rg_h[hi].used = 0;
        return 0;
    }
    default:
        return win32_msg_syscall(f);
    }
}
