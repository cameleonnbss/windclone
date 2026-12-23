/* WindClone — Éditeur de registre.
 * Real nested registry over /settings.ini: a collapsible key tree on the
 * left, typed values on the right, keyboard editing and path jump, add/delete
 * of keys and values. Known settings are written to /settings.ini through
 * state_save and applied at once with settings_load(). */
#include <stdint.h>
#include "regedit.h"
#include "settings.h"
#include "gfx.h"
#include "state.h"
#include "serial.h"
#include "string.h"

#define RG_MAXKEYS 96
#define RG_MAXVAL  32
#define RG_TREE    250
#define RG_W       820
#define RG_H       520

struct rg_val { char key[32]; char val[64]; };
struct rg_key {
    char name[32];
    int parent;
    int expanded;
    int ro;        /* read-only (HKEY_LOCAL_MACHINE) */
    int root;      /* 0 = HKEY_CURRENT_USER, 1 = HKEY_LOCAL_MACHINE */
    int nval;
    struct rg_val vals[RG_MAXVAL];
};
static int parse_root = 0, parse_ro = 0;

static int active = 0;
static struct rg_key keys[RG_MAXKEYS];
static struct rg_key tmpk[RG_MAXKEYS];
static int nkeys = 0;
static int sel_key = 0, sel_val = 0;
static unsigned int sel_mask = 0;
static int edit_binary = 0;
static int vis[RG_MAXKEYS];
static int nvis = 0;
static int mode = 0; /* 0 normal, 1 edit value, 2 path input */
static int esc_state = 0;
static char edit_buf[96];
static int edit_len = 0;
static char path_buf[128];
static int path_len = 0;
static char raw[4096];
static char wbuf[4096];
static int search_mode = 0;
static char search_buf[64];
static int search_len = 0;
/* Import asks for confirmation before merging. 1 = dialog visible. */
static int import_confirm = 0;

static void cpyn(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void catn(char *d, int *n, int cap, const char *s)
{
    for (int i = 0; s && s[i] && *n < cap - 1; i++) d[(*n)++] = s[i];
    d[*n] = '\0';
}
static char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
static int contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && lc(hay[i+j]) == lc(needle[j])) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}
static int ceq(const char *a, const char *b)
{
    int i = 0;
    for (;; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}
static int find_child(int parent, const char *name)
{
    for (int i = 1; i < nkeys; i++)
        if (keys[i].parent == parent && ceq(keys[i].name, name)) return i;
    return -1;
}
static int find_val(int ki, const char *key)
{
    if (ki < 0 || ki >= nkeys) return -1;
    for (int i = 0; i < keys[ki].nval; i++) if (ceq(keys[ki].vals[i].key, key)) return i;
    return -1;
}
static int new_key(int parent, const char *name)
{
    if (nkeys >= RG_MAXKEYS) { serial_write("regedit: key limit\n"); return -1; }
    int id = nkeys++;
    cpyn(keys[id].name, 32, name);
    keys[id].parent = parent;
    keys[id].expanded = 1;
    keys[id].ro = parent >= 0 ? keys[parent].ro : parse_ro;
    keys[id].root = parent >= 0 ? keys[parent].root : parse_root;
    keys[id].nval = 0;
    return id;
}
static int ensure_child_path(int base, const char *path)
{
    int cur = base;
    int i = 0;
    while (path[i]) {
        while (path[i] == '\\' || path[i] == '/' || path[i] == ' ') i++;
        if (!path[i]) break;
        char comp[32]; int k = 0;
        while (path[i] && path[i] != '\\' && path[i] != '/' && k < 31) comp[k++] = path[i++];
        comp[k] = '\0';
        int c = find_child(cur, comp);
        if (c < 0) c = new_key(cur, comp);
        if (c < 0) return cur;
        cur = c;
    }
    return cur;
}
static int ensure_path(const char *path)
{
    int cur = 0, i = 0;
    while (path[i] == '\\' || path[i] == '/' || path[i] == ' ') i++;
    char first[32]; int k = 0;
    while (path[i] && path[i] != '\\' && path[i] != '/' && k < 31) first[k++] = path[i++];
    first[k] = '\0';
    if (ceq(first, "HKEY_LOCAL_MACHINE") || ceq(first, "HKLM")) cur = 1;
    else if (!ceq(first, "HKEY_CURRENT_USER") && !ceq(first, "HKCU") && !ceq(first, "ORDINATEUR")) i = 0;
    return ensure_child_path(cur, path + i);
}
static int key_path(int ki, char *out, int cap)
{
    int chain[64]; int n = 0;
    int p = ki;
    while (p >= 0 && n < 64) { chain[n++] = p; p = keys[p].parent; }
    int len = 0; out[0] = '\0';
    for (int i = n - 1; i >= 0; i--) {
        if (len) catn(out, &len, cap, "\\");
        catn(out, &len, cap, keys[chain[i]].name);
    }
    return len;
}
static void log_at(const char *what, int ki, int vi)
{
    char p[256];
    serial_write("regedit: ");
    serial_write(what);
    serial_write(" ");
    if (ki >= 0 && ki < nkeys) {
        key_path(ki, p, sizeof p);
        serial_write(p);
        if (vi >= 0 && vi < keys[ki].nval) {
            serial_write("\\");
            serial_write(keys[ki].vals[vi].key);
        }
    }
    serial_write("\n");
}
static void collect(int ki)
{
    if (nvis >= RG_MAXKEYS) return;
    vis[nvis++] = ki;
    if (!keys[ki].expanded) return;
    for (int i = 1; i < nkeys; i++)
        if (keys[i].parent == ki) collect(i);
}
static void rebuild_vis(void)
{
    nvis = 0;
    for (int i = 0; i < nkeys; i++)
        if (keys[i].parent < 0) collect(i);
}
static int has_children(int ki)
{
    for (int i = 1; i < nkeys; i++) if (keys[i].parent == ki) return 1;
    return 0;
}
static void add_val_pair(int cur, const char *key, const char *val)
{
    if (cur < 0 || keys[cur].nval >= RG_MAXVAL) return;
    struct rg_val *v = &keys[cur].vals[keys[cur].nval];
    cpyn(v->key, 32, key);
    cpyn(v->val, 64, val);
    keys[cur].nval++;
}
static void parse_ini(const char *path, int base)
{
    int got = state_load(path, raw, (int)sizeof raw);
    if (got <= 0) return;
    if (got >= (int)sizeof raw) got = (int)sizeof raw - 1;
    raw[got] = '\0';
    int p = 0, cur = base, lineno = 0;
    while (raw[p]) {
        while (raw[p] == '\n' || raw[p] == '\r') p++;
        int e = p;
        while (raw[e] && raw[e] != '\n' && raw[e] != '\r') e++;
        if (e == p) break;
        char line[160];
        int l = e - p; if (l < 0) l = 0; if (l > 159) l = 159;
        for (int i = 0; i < l; i++) line[i] = raw[p + i];
        line[l] = '\0';
        if (line[0] == ';' || line[0] == '#') { p = e; if (raw[p] == '\r') p++; if (raw[p] == '\n') p++; continue; }
        if (line[0] == '[') {
            char nm[96]; int k = 0;
            for (int i = 1; i < l && line[i] != ']' && k < 95; i++) nm[k++] = line[i];
            nm[k] = '\0';
            if (k > 0) cur = ensure_child_path(base, nm);
        } else if (l > 0) {
            int eq = -1;
            for (int i = 0; i < l; i++) if (line[i] == '=') { eq = i; break; }
            if (eq > 0) {
                char k[32], v[64];
                int kn = eq < 31 ? eq : 31;
                for (int i = 0; i < kn; i++) k[i] = line[i];
                k[kn] = '\0';
                int vn = 0;
                for (int i = eq + 1; i < l && vn < 63; i++) v[vn++] = line[i];
                v[vn] = '\0';
                add_val_pair(cur, k, v);
            } else {
                char k[32]; int kn = 0;
                const char *pre = "ligne";
                while (*pre && kn < 24) k[kn++] = *pre++;
                char nb[8]; int nn = 0, t = lineno;
                if (t == 0) nb[nn++] = '0';
                while (t > 0 && nn < 8) { nb[nn++] = (char)('0' + t % 10); t /= 10; }
                while (nn > 0 && kn < 31) k[kn++] = nb[--nn];
                k[kn] = '\0';
                add_val_pair(cur, k, line);
            }
        }
        lineno++;
        p = e;
        if (raw[p] == '\r') p++;
        if (raw[p] == '\n') p++;
    }
}
static void load_reg(void)
{
    nkeys = 0;
    parse_root = 0; parse_ro = 0;
    new_key(-1, "HKEY_CURRENT_USER");
    parse_root = 1; parse_ro = 1;
    new_key(-1, "HKEY_LOCAL_MACHINE");
    parse_root = 0; parse_ro = 0;
    int hklm = 1;
    int got = state_load("/settings.ini", raw, (int)sizeof raw);
    if (got <= 0) {
        settings_sync_file();
    }
    parse_ini("/settings.ini", 0);
    int exp = find_child(hklm, "Explorateur");
    if (exp < 0) exp = new_key(hklm, "Explorateur");
    keys[exp].expanded = 1;
    parse_ini("/explorer.ini", exp);
    int bur = find_child(hklm, "Bureau");
    if (bur < 0) bur = new_key(hklm, "Bureau");
    keys[bur].expanded = 1;
    parse_ini("/desktop.ini", bur);
    keys[0].expanded = 1;
    keys[1].expanded = 1;
}
static int is_bool_key(const char *key)
{
    static const char *const b[] = { "animations", "upd_found", "actif", "enabled", "bool", "flag" };
    for (int i = 0; i < (int)(sizeof b / sizeof b[0]); i++) if (ceq(key, b[i])) return 1;
    return 0;
}
static int bool_is_true(const char *v)
{
    return ceq(v, "1") || ceq(v, "true") || ceq(v, "oui") || ceq(v, "yes") || ceq(v, "on");
}
static int is_number(const char *v)
{
    if (!v || !v[0]) return 0;
    int i = 0;
    if (v[i] == '-') i++;
    if (!v[i]) return 0;
    for (; v[i]; i++) if (v[i] < '0' || v[i] > '9') return 0;
    return 1;
}
/* 0 text, 1 number, 2 boolean, 3 binary hex */
static int is_binary(const char *val)
{
    return val && val[0] == 'h' && val[1] == 'e' && val[2] == 'x' && val[3] == ':';
}
static int value_type(const char *key, const char *val)
{
    if (is_binary(val)) return 3;
    if (is_bool_key(key)) return 2;
    if (ceq(val, "true") || ceq(val, "false") || ceq(val, "oui") || ceq(val, "non")) return 2;
    if (is_number(val)) return 1;
    return 0;
}
static const char *type_name(const char *key, const char *val)
{
    int t = value_type(key, val);
    return t == 3 ? "BINAIRE" : (t == 2 ? "BOOLEEN" : (t == 1 ? "NOMBRE" : "TEXTE"));
}
static const char *display_val(const char *key, const char *val)
{
    if (value_type(key, val) == 3) {
        static char bb[100];
        const char *h = val + 4;
        int n = 0;
        for (int i = 0; h[i] && n < 94; i += 2) {
            if (i && n < 93) bb[n++] = ' ';
            bb[n++] = h[i];
            if (h[i + 1]) bb[n++] = h[i + 1];
        }
        bb[n] = '\0';
        return bb;
    }
    if (value_type(key, val) == 2) return bool_is_true(val) ? "OUI" : "NON";
    return val;
}
static int hex_digit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
/* Path inside the INI file: HKEY_CURRENT_USER is dropped so the section
 * names stay exactly the ones /settings.ini had before the registry view. */
static int key_path_ini(int ki, char *out, int cap)
{
    int chain[64]; int n = 0;
    int p = ki;
    while (p >= 0 && keys[p].parent >= 0 && n < 64) { chain[n++] = p; p = keys[p].parent; }
    int len = 0; out[0] = '\0';
    for (int i = n - 1; i >= 0; i--) {
        if (len) catn(out, &len, cap, "\\");
        catn(out, &len, cap, keys[chain[i]].name);
    }
    return len;
}
static int sel_readonly(void)
{
    if (sel_key > 0 && sel_key < nkeys && keys[sel_key].ro) {
        char p[256];
        key_path(sel_key, p, sizeof p);
        serial_write("regedit: read-only ");
        serial_write(p);
        serial_write("\n");
        return 1;
    }
    return 0;
}
static void write_reg(void)
{
    char p[256]; int n = 0;
    for (int i = 1; i < nkeys; i++) {
        if (keys[i].root != 0) continue;
        key_path_ini(i, p, sizeof p);
        int len = (int)strlen(p);
        if (len > 0 && len < 200) {
            wbuf[n++] = '[';
            for (int k = 0; p[k] && n < 4090; k++) wbuf[n++] = p[k];
            wbuf[n++] = ']'; wbuf[n++] = '\n';
        }
        for (int v = 0; v < keys[i].nval; v++) {
            for (int k = 0; keys[i].vals[v].key[k] && n < 4090; k++) wbuf[n++] = keys[i].vals[v].key[k];
            wbuf[n++] = '=';
            for (int k = 0; keys[i].vals[v].val[k] && n < 4090; k++) wbuf[n++] = keys[i].vals[v].val[k];
            wbuf[n++] = '\n';
        }
    }
    wbuf[n] = '\0';
    int r = state_save("/settings.ini", wbuf, n);
    settings_load();
    serial_write("regedit: saved ");
    serial_write_dec((uint64_t)n);
    serial_write(r == 0 ? " bytes applied\n" : " failed\n");
    log_at("key", sel_key, keys[sel_key].nval > 0 ? sel_val : -1);
}

static int ci_prefix(const char *s, const char *p)
{
    while (*p) {
        char a = *s++, b = *p++;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}
static void export_path(int ki, char *out, int cap)
{
    char p[256];
    key_path(ki, p, sizeof p);
    const char *src = p;
    /* REGEDIT4 files name the hive at the start, not our internal root. */
    if (ci_prefix(src, "ORDINATEUR\\")) src += 11;
    cpyn(out, cap, src);
}
static void put_escaped(char *buf, int *n, int cap, const char *s)
{
    for (int i = 0; s[i] && *n < cap - 1; i++) {
        if (s[i] == '\\' || s[i] == '"') {
            if (*n < cap - 2) buf[(*n)++] = '\\';
        }
        if (*n < cap - 1) buf[(*n)++] = s[i];
    }
}
static void put_binary(char *buf, int *n, int cap, const char *val)
{
    const char *h = val + 4;
    const char *pre = "hex:";
    for (int i = 0; pre[i] && *n < cap - 1; i++) buf[(*n)++] = pre[i];
    int first = 1;
    for (int i = 0; h[i] && *n < cap - 2; i += 2) {
        if (!first && *n < cap - 1) buf[(*n)++] = ',';
        first = 0;
        for (int k = 0; k < 2 && h[i + k] && *n < cap - 1; k++) {
            char c = h[i + k];
            if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
            buf[(*n)++] = c;
        }
    }
}
static void export_subtree(int ki, char *buf, int *n, int cap,
                           int *out_keys, int *out_vals)
{
    char p[256];
    export_path(ki, p, sizeof p);
    if (*n < cap - 1) buf[(*n)++] = '[';
    for (int k = 0; p[k] && *n < cap - 1; k++) buf[(*n)++] = p[k];
    if (*n < cap - 1) buf[(*n)++] = ']';
    if (*n < cap - 1) buf[(*n)++] = '\n';
    (*out_keys)++;
    serial_write("regedit: export key ");
    serial_write(p);
    serial_write("\n");
    for (int v = 0; v < keys[ki].nval; v++) {
        (*out_vals)++;
        if (*n < cap - 1) buf[(*n)++] = '"';
        put_escaped(buf, n, cap, keys[ki].vals[v].key);
        if (*n < cap - 1) buf[(*n)++] = '"';
        if (*n < cap - 1) buf[(*n)++] = '=';
        if (is_binary(keys[ki].vals[v].val)) {
            put_binary(buf, n, cap, keys[ki].vals[v].val);
        } else {
            if (*n < cap - 1) buf[(*n)++] = '"';
            put_escaped(buf, n, cap, keys[ki].vals[v].val);
            if (*n < cap - 1) buf[(*n)++] = '"';
        }
        if (*n < cap - 1) buf[(*n)++] = '\n';
        serial_write("regedit: export value ");
        serial_write(keys[ki].vals[v].key);
        serial_write("=");
        serial_write(display_val(keys[ki].vals[v].key, keys[ki].vals[v].val));
        serial_write("\n");
    }
    if (*n < cap - 1) buf[(*n)++] = '\n';
    for (int i = 1; i < nkeys; i++)
        if (keys[i].parent == ki) export_subtree(i, buf, n, cap, out_keys, out_vals);
}

static void regedit_export(void)
{
    if (sel_key <= 0) { serial_write("regedit: select a key first\n"); return; }
    char buf[4096]; int n = 0;
    const char *h = "REGEDIT4\n\n";
    for (int i = 0; h[i] && n < 4090; i++) buf[n++] = h[i];
    int nk = 0, nv = 0;
    export_subtree(sel_key, buf, &n, 4090, &nk, &nv);
    buf[n] = '\0';
    int r = state_save("/tmp/regedit.reg", buf, n);
    serial_write("regedit: export format REGEDIT4\n");
    serial_write("regedit: exported ");
    serial_write_dec((uint64_t)n);
    serial_write(" bytes ");
    serial_write_dec((uint64_t)nk);
    serial_write(" keys ");
    serial_write_dec((uint64_t)nv);
    serial_write(" values into /tmp/regedit.reg");
    serial_write(r == 0 ? "\n" : " failed\n");
}

static int parse_quoted(const char *buf, int *ip, int end, char *out, int cap)
{
    int i = *ip;
    int o = 0;
    while (i < end && buf[i] == ' ') i++;
    if (i < end && buf[i] == '"') {
        i++;
        while (i < end && buf[i] != '"') {
            char c = buf[i++];
            if (c == '\\' && i < end) {
                char e = buf[i++];
                if (e == '\\' || e == '"') c = e;
                else { if (o < cap - 1) out[o++] = '\\'; c = e; }
            }
            if (o < cap - 1) out[o++] = c;
        }
        if (i < end && buf[i] == '"') i++;
    } else {
        while (i < end && buf[i] != '\n' && buf[i] != '\r') {
            if (o < cap - 1) out[o++] = buf[i];
            i++;
        }
    }
    out[o] = '\0';
    while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '\r')) out[--o] = '\0';
    *ip = i;
    return o;
}
static int parse_hex_value(const char *raw, char *out, int cap)
{
    const char *p = raw;
    if (ci_prefix(p, "hex:")) p += 4;
    else if (ci_prefix(p, "dword:")) {
        /* A REGEDIT4 DWORD is a plain decimal in our string store. */
        unsigned long v = 0;
        p += 6;
        while (*p == ' ') p++;
        while (*p >= '0' && *p <= '9') { v = v * 10 + (unsigned)(*p - '0'); p++; }
        if (ci_prefix(raw, "dword:")) {
            int o = 0;
            if (v == 0) out[o++] = '0';
            else { char t[16]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0 && o < cap - 1) out[o++] = t[--ti]; }
            out[o] = '\0';
            return 0;
        }
        return -1;
    } else return -1;
    char hex[80]; int hn = 0;
    int ok = 0;
    for (; *p; p++) {
        if (*p == ',' || *p == ' ' || *p == '\t' || *p == '\\' || *p == '\r' || *p == '\n') continue;
        if (hex_digit(*p) < 0) return -1;
        if (hn < 76) {
            char c = *p;
            if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
            hex[hn++] = c;
        }
        ok = 1;
    }
    if (!ok || (hn & 1)) return -1;
    hex[hn] = '\0';
    cpyn(out, cap, "hex:");
    cpyn(out + 4, cap - 4, hex);
    return 0;
}
static void regedit_import_merge(void)
{
    char buf[4096];
    int len = state_load("/tmp/regedit.reg", buf, sizeof buf);
    if (len < 0) { serial_write("regedit: import file not found\n"); import_confirm = 0; return; }
    if (len >= (int)sizeof buf) len = (int)sizeof buf - 1;
    buf[len] = '\0';
    int i = 0, cur = -1;
    int keys_added = 0, vals_added = 0, vals_updated = 0;
    while (i < len) {
        while (i < len && (buf[i] == '\r' || buf[i] == '\n')) i++;
        if (i >= len) break;
        int e = i;
        while (e < len && buf[e] != '\n' && buf[e] != '\r') e++;
        if (buf[i] == ';' || buf[i] == '#') { i = e + 1; continue; }
        if (ci_prefix(buf + i, "REGEDIT4") || ci_prefix(buf + i, "Windows Registry Editor")) {
            i = e + 1; continue;
        }
        if (buf[i] == '[') {
            char path[128]; int pi = 0, j = i + 1;
            while (j < e && buf[j] != ']' && pi < 127) path[pi++] = buf[j++];
            path[pi] = '\0';
            int before = nkeys;
            if (pi > 0) cur = ensure_path(path);
            if (nkeys > before) keys_added += nkeys - before;
            i = e + 1;
            continue;
        }
        if (cur >= 0) {
            char key[32]; int ki = 0;
            int j = i;
            while (j < e && buf[j] == ' ') j++;
            if (j < e && buf[j] == '"') {
                j++;
                while (j < e && buf[j] != '"' && ki < 31) {
                    if (buf[j] == '\\' && j + 1 < e) j++;
                    key[ki++] = buf[j++];
                }
                if (j < e && buf[j] == '"') j++;
            } else {
                while (j < e && buf[j] != '=' && ki < 31) {
                    if (buf[j] != ' ') key[ki++] = buf[j];
                    j++;
                }
            }
            key[ki] = '\0';
            while (j < e && buf[j] != '=') j++;
            if (j < e && buf[j] == '=') j++;
            char rawval[192]; int rv = 0;
            while (j < e && rv < 191) rawval[rv++] = buf[j++];
            rawval[rv] = '\0';
            while (rv > 0 && (rawval[rv - 1] == ' ' || rawval[rv - 1] == '\t')) rawval[--rv] = '\0';
            char val[64];
            if (rawval[0] == '"') {
                int ip = 0;
                parse_quoted(rawval, &ip, rv, val, (int)sizeof val);
            } else if (parse_hex_value(rawval, val, (int)sizeof val) != 0) {
                cpyn(val, (int)sizeof val, rawval);
            }
            if (ki > 0) {
                int vidx = find_val(cur, key);
                if (vidx < 0 && keys[cur].nval < RG_MAXVAL) {
                    vidx = keys[cur].nval++;
                    cpyn(keys[cur].vals[vidx].key, 32, key);
                    vals_added++;
                } else if (vidx >= 0) vals_updated++;
                if (vidx >= 0) cpyn(keys[cur].vals[vidx].val, 64, val);
            }
        }
        i = e + 1;
    }
    write_reg();
    serial_write("regedit: imported merged keys=");
    serial_write_dec((uint64_t)keys_added);
    serial_write(" values=");
    serial_write_dec((uint64_t)vals_added);
    serial_write(" updated=");
    serial_write_dec((uint64_t)vals_updated);
    serial_write("\n");
    import_confirm = 0;
}
static void regedit_import_begin(void)
{
    char probe[8];
    int len = state_load("/tmp/regedit.reg", probe, (int)sizeof probe);
    if (len < 0) { serial_write("regedit: import file not found\n"); return; }
    import_confirm = 1;
    serial_write("regedit: import confirm /tmp/regedit.reg\n");
}
static void regedit_import_cancel(void)
{
    if (!import_confirm) return;
    import_confirm = 0;
    serial_write("regedit: import cancelled\n");
}
static void clear_marks(void);
static void clamp_sel(void);
static void tmpl_set(int ki, const char *key, const char *val)
{
    int vidx = find_val(ki, key);
    if (vidx < 0 && keys[ki].nval < RG_MAXVAL) {
        vidx = keys[ki].nval++;
        cpyn(keys[ki].vals[vidx].key, 32, key);
    }
    if (vidx >= 0) cpyn(keys[ki].vals[vidx].val, 64, val);
    serial_write("regedit: template value ");
    serial_write(key);
    serial_write("=");
    serial_write(val);
    serial_write("\n");
}
static void apply_template(int which)
{
    static const char *const paths[3] = {
        "HKEY_CURRENT_USER\\Software\\WindClone\\Associations",
        "HKEY_CURRENT_USER\\Software\\WindClone\\Paths",
        "HKEY_CURRENT_USER\\Software\\WindClone\\Appearance"
    };
    static const char *const names[3] = { "associations", "paths", "appearance" };
    if (which < 0 || which > 2) return;
    int before = nkeys;
    int ki = ensure_path(paths[which]);
    int added = nkeys - before;
    if (which == 0) {
        tmpl_set(ki, ".txt", "note");
        tmpl_set(ki, ".png", "imgview");
        tmpl_set(ki, ".mp4", "media");
        tmpl_set(ki, ".pdf", "pdfview");
    } else if (which == 1) {
        tmpl_set(ki, "Documents", "C:\\Users\\user\\Documents");
        tmpl_set(ki, "Images", "C:\\Users\\user\\Images");
        tmpl_set(ki, "Downloads", "C:\\Users\\user\\Downloads");
        tmpl_set(ki, "Desktop", "C:\\Users\\user\\Desktop");
    } else {
        tmpl_set(ki, "Theme", "light");
        tmpl_set(ki, "Accent", "blue");
        tmpl_set(ki, "Wallpaper", "1");
        tmpl_set(ki, "Animations", "1");
    }
    sel_key = ki;
    sel_val = 0;
    keys[ki].expanded = 1;
    for (int p = keys[ki].parent; p >= 0; p = keys[p].parent) keys[p].expanded = 1;
    clear_marks();
    clamp_sel();
    write_reg();
    serial_write("regedit: template ");
    serial_write(names[which]);
    serial_write(" applied keys=");
    serial_write_dec((uint64_t)(added > 0 ? added : 0));
    serial_write(" values=4\n");
}
static void import_dialog_geom(int x, int y, int w, int h, int *dx, int *dy)
{
    int mw = 420, mh = 160;
    *dx = x + (w - mw) / 2;
    *dy = y + (h - mh) / 2;
}
static int sel_pos(void)
{
    for (int i = 0; i < nvis; i++) if (vis[i] == sel_key) return i;
    return 0;
}
static void clear_marks(void) { sel_mask = 0; }
static void clamp_sel(void)
{
    rebuild_vis();
    if (nkeys <= 0) return;
    int found = 0;
    for (int i = 0; i < nvis; i++) if (vis[i] == sel_key) { found = 1; break; }
    if (!found) sel_key = 0;
    if (sel_key < 0 || sel_key >= nkeys) sel_key = 0;
    if (keys[sel_key].nval <= 0) sel_val = 0;
    else {
        if (sel_val >= keys[sel_key].nval) sel_val = keys[sel_key].nval - 1;
        if (sel_val < 0) sel_val = 0;
    }
}
static void move_key(int delta)
{
    rebuild_vis();
    int p = sel_pos();
    int np = p + delta;
    if (np < 0) np = 0;
    if (np >= nvis) np = nvis - 1;
    if (np >= 0 && np < nvis) {
        if (sel_key != vis[np]) clear_marks();
        sel_key = vis[np];
        sel_val = 0;
        clamp_sel();
        log_at("key", sel_key, keys[sel_key].nval > 0 ? sel_val : -1);
    }
}
static void expand_right(void)
{
    if (!has_children(sel_key)) return;
    if (!keys[sel_key].expanded) {
        keys[sel_key].expanded = 1;
        rebuild_vis();
        log_at("expanded", sel_key, -1);
    } else {
        int p = sel_pos();
        for (int i = p + 1; i < nvis; i++) {
            if (keys[vis[i]].parent == sel_key) {
                sel_key = vis[i]; sel_val = 0; clamp_sel();
                log_at("key", sel_key, keys[sel_key].nval > 0 ? sel_val : -1);
                break;
            }
        }
    }
}
static void collapse_left(void)
{
    if (has_children(sel_key) && keys[sel_key].expanded) {
        keys[sel_key].expanded = 0;
        rebuild_vis();
        log_at("collapsed", sel_key, -1);
    } else if (keys[sel_key].parent >= 0) {
        sel_key = keys[sel_key].parent;
        sel_val = 0;
        clamp_sel();
        log_at("key", sel_key, keys[sel_key].nval > 0 ? sel_val : -1);
    }
}
static void begin_edit(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0 || keys[sel_key].nval <= 0) return;
    const char *rawv = keys[sel_key].vals[sel_val].val;
    edit_binary = is_binary(rawv);
    if (edit_binary) {
        /* show the hexadecimal bytes without the hex: store prefix */
        int n = 0;
        for (int i = 4; rawv[i] && n < 94; i += 2) {
            if (i > 4 && n < 93) edit_buf[n++] = ' ';
            edit_buf[n++] = rawv[i];
            if (rawv[i + 1]) edit_buf[n++] = rawv[i + 1];
        }
        edit_buf[n] = '\0';
    } else {
        cpyn(edit_buf, (int)sizeof edit_buf, rawv);
    }
    edit_len = (int)strlen(edit_buf);
    mode = 1;
    log_at("editing", sel_key, sel_val);
}
static void commit_edit(void)
{
    if (sel_key > 0 && keys[sel_key].nval > 0) {
        if (edit_binary) {
            char hex[80]; int hn = 0; int ok = 1;
            const char *src = edit_buf;
            if (src[0] == 'h' && src[1] == 'e' && src[2] == 'x' && src[3] == ':') src += 4;
            for (int i = 0; src[i]; i++) {
                char c = src[i];
                if (c == ' ' || c == ':' || c == '-') continue;
                if (hex_digit(c) < 0) { ok = 0; break; }
                if (hn >= 60) { ok = 0; break; }
                char u = (c >= 'a' && c <= 'f') ? (char)(c - 'a' + 'A') : c;
                hex[hn++] = u;
            }
            if (hn == 0 || (hn & 1) != 0) ok = 0;
            if (!ok) {
                serial_write("regedit: invalid hex\n");
                return;
            }
            hex[hn] = '\0';
            char rawv[68];
            cpyn(rawv, (int)sizeof rawv, "hex:");
            cpyn(rawv + 4, (int)sizeof rawv - 4, hex);
            cpyn(keys[sel_key].vals[sel_val].val, 64, rawv);
            log_at("set", sel_key, sel_val);
            serial_write("regedit: value=hex:");
            serial_write(hex);
            serial_write(" type=BINAIRE\n");
        } else {
            /* typing hex:... in a text value promotes it to a binary value */
            if (edit_buf[0] == 'h' && edit_buf[1] == 'e' && edit_buf[2] == 'x' && edit_buf[3] == ':') {
                edit_binary = 1;
                commit_edit();
                return;
            }
            cpyn(keys[sel_key].vals[sel_val].val, 64, edit_buf);
            log_at("set", sel_key, sel_val);
            serial_write("regedit: value=");
            serial_write(edit_buf);
            serial_write(" type=");
            serial_write(type_name(keys[sel_key].vals[sel_val].key, edit_buf));
            serial_write("\n");
        }
        edit_binary = 0;
        write_reg();
    }
    mode = 0;
}
static void add_value(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0) { serial_write("regedit: select a subkey first\n"); return; }
    if (keys[sel_key].nval >= RG_MAXVAL) { serial_write("regedit: value limit\n"); return; }
    char key[32]; cpyn(key, 32, "nouvelle");
    for (int n = 2; find_val(sel_key, key) >= 0 && n < 99; n++) {
        cpyn(key, 32, "nouvelle");
        key[8] = (char)('0' + n / 10); key[9] = (char)('0' + n % 10); key[10] = '\0';
    }
    int vi = keys[sel_key].nval;
    cpyn(keys[sel_key].vals[vi].key, 32, key);
    keys[sel_key].vals[vi].val[0] = '\0';
    keys[sel_key].nval++;
    sel_val = vi;
    log_at("added value", sel_key, sel_val);
    write_reg();
    begin_edit();
}
static void add_binary_value(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0) { serial_write("regedit: select a subkey first\n"); return; }
    if (keys[sel_key].nval >= RG_MAXVAL) { serial_write("regedit: value limit\n"); return; }
    char key[32]; cpyn(key, 32, "binaire");
    for (int n = 2; find_val(sel_key, key) >= 0 && n < 99; n++) {
        cpyn(key, 32, "binaire");
        key[7] = (char)('0' + n / 10); key[8] = (char)('0' + n % 10); key[9] = '\0';
    }
    int vi = keys[sel_key].nval;
    cpyn(keys[sel_key].vals[vi].key, 32, key);
    cpyn(keys[sel_key].vals[vi].val, 64, "hex:00");
    keys[sel_key].nval++;
    sel_val = vi;
    log_at("added binary", sel_key, sel_val);
    write_reg();
    begin_edit();
}
static void toggle_mark(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0 || sel_key >= nkeys || keys[sel_key].nval <= 0) return;
    if (sel_val < 0 || sel_val >= 32 || sel_val >= keys[sel_key].nval) return;
    sel_mask ^= (1u << sel_val);
    log_at((sel_mask & (1u << sel_val)) ? "marked" : "unmarked", sel_key, sel_val);
}
static void del_value(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0 || keys[sel_key].nval <= 0) return;
    if (sel_mask) {
        int n = keys[sel_key].nval;
        int removed = 0, keep = 0, first = -1;
        for (int i = 0; i < n; i++) {
            if (i < 32 && (sel_mask & (1u << i))) {
                removed++;
                if (first < 0) first = i;
                continue;
            }
            if (keep != i) keys[sel_key].vals[keep] = keys[sel_key].vals[i];
            keep++;
        }
        keys[sel_key].nval = keep;
        sel_mask = 0;
        sel_val = first >= 0 ? first : 0;
        clamp_sel();
        char pth[256]; key_path(sel_key, pth, sizeof pth);
        /* full registry path shown in the header */
        serial_write("regedit: deleted ");
        serial_write_dec((uint64_t)removed);
        serial_write(" values ");
        serial_write(pth);
        serial_write("\n");
        write_reg();
        return;
    }
    log_at("deleted value", sel_key, sel_val);
    for (int i = sel_val; i < keys[sel_key].nval - 1; i++) keys[sel_key].vals[i] = keys[sel_key].vals[i + 1];
    keys[sel_key].nval--;
    clamp_sel();
    write_reg();
}
static void add_key(void)
{
    if (sel_readonly()) return;
    int parent = sel_key;
    char nm[32]; cpyn(nm, 32, "CLE");
    for (int n = 1; find_child(parent, nm) >= 0 && n < 99; n++) {
        cpyn(nm, 32, "CLE");
        nm[3] = (char)('0' + n / 10); nm[4] = (char)('0' + n % 10); nm[5] = '\0';
    }
    int id = new_key(parent, nm);
    if (id < 0) return;
    keys[parent].expanded = 1;
    sel_key = id; sel_val = 0;
    clamp_sel();
    log_at("added key", sel_key, -1);
    write_reg();
}
static void mark_dead(int id, int *dead)
{
    dead[id] = 1;
    for (int i = 1; i < nkeys; i++) if (keys[i].parent == id && !dead[i]) mark_dead(i, dead);
}
static void del_key(void)
{
    if (sel_readonly()) return;
    if (sel_key <= 0) { serial_write("regedit: cannot delete root\n"); return; }
    char p[256]; key_path(sel_key, p, sizeof p);
    serial_write("regedit: deleted key ");
    serial_write(p);
    serial_write("\n");
    int parent = keys[sel_key].parent;
    int dead[RG_MAXKEYS];
    for (int i = 0; i < RG_MAXKEYS; i++) dead[i] = 0;
    mark_dead(sel_key, dead);
    int map[RG_MAXKEYS];
    int nn = 0;
    for (int i = 0; i < nkeys; i++) {
        map[i] = -1;
        if (!dead[i]) {
            tmpk[nn] = keys[i];
            map[i] = nn;
            if (tmpk[nn].parent >= 0) tmpk[nn].parent = map[tmpk[nn].parent];
            nn++;
        }
    }
    for (int i = 0; i < nn; i++) keys[i] = tmpk[i];
    nkeys = nn;
    sel_key = (parent >= 0) ? parent : 0;
    sel_val = 0;
    clamp_sel();
    write_reg();
}
static void begin_path(void)
{
    mode = 2;
    path_len = 0;
    path_buf[0] = '\0';
    serial_write("regedit: path edit\n");
}
static void commit_path(void)
{
    char comps[16][32]; int nc = 0;
    int i = 0;
    while (path_buf[i] && nc < 16) {
        while (path_buf[i] == '\\' || path_buf[i] == '/' || path_buf[i] == ' ') i++;
        if (!path_buf[i]) break;
        int k = 0;
        while (path_buf[i] && path_buf[i] != '\\' && path_buf[i] != '/' && k < 31) comps[nc][k++] = path_buf[i++];
        comps[nc][k] = '\0';
        if (k > 0) nc++;
        if (path_buf[i] == '\\' || path_buf[i] == '/') i++;
    }
    int cur = 0, ci = 0;
    if (nc > 0 && ceq(comps[0], "ORDINATEUR")) ci = 1;
    else if (nc > 0 && (ceq(comps[0], "HKEY_LOCAL_MACHINE") || ceq(comps[0], "HKLM"))) { cur = 1; ci = 1; }
    else if (nc > 0 && (ceq(comps[0], "HKEY_CURRENT_USER") || ceq(comps[0], "HKCU"))) { cur = 0; ci = 1; }
    if (ci >= nc) {
        sel_key = cur; sel_val = 0;
        for (int p = keys[cur].parent; p >= 0; p = keys[p].parent) keys[p].expanded = 1;
        clamp_sel();
        log_at("jumped", sel_key, -1);
        mode = 0;
        return;
    }
    int vi = -1;
    while (ci < nc) {
        int c = find_child(cur, comps[ci]);
        if (c >= 0) { cur = c; ci++; continue; }
        if (ci == nc - 1) {
            int v = find_val(cur, comps[ci]);
            if (v >= 0) { vi = v; ci++; break; }
        }
        break;
    }
    if (ci < nc) {
        serial_write("regedit: jump failed ");
        serial_write(path_buf);
        serial_write("\n");
        mode = 0;
        return;
    }
    if (sel_key != cur) clear_marks();
    sel_key = cur;
    sel_val = vi >= 0 ? vi : 0;
    for (int p = keys[cur].parent; p >= 0; p = keys[p].parent) keys[p].expanded = 1;
    clamp_sel();
    log_at("jumped", sel_key, vi);
    mode = 0;
}

void regedit_open(void)
{
    active = 1;
    esc_state = 0;
    import_confirm = 0;
    load_reg();
    sel_key = 0; sel_val = 0; mode = 0;
    rebuild_vis();
    serial_write("regedit: opened ");
    serial_write_dec((uint64_t)nkeys);
    serial_write(" keys\n");
    log_at("key", sel_key, -1);
}
int regedit_active(void) { return active; }
void regedit_close(void)
{
    if (!active) return;
    active = 0;
    import_confirm = 0;
    serial_write("regedit: closed\n");
}
void regedit_key(int ch)
{
    if (!active) return;
    if (import_confirm) {
        if (ch == 'y' || ch == 'Y' || ch == '\n' || ch == 13) { regedit_import_merge(); return; }
        if (ch == 'n' || ch == 'N' || ch == 27) { regedit_import_cancel(); return; }
        return;
    }
    if (search_mode) {
        if (ch == 27) { search_mode = 0; search_len = 0; search_buf[0] = '\0'; return; }
        if (ch == '\n') {
            /* search */
            int count = 0, first = -1;
            for (int i = 0; i < nkeys; i++) {
                int match = 0;
                if (search_buf[0] && contains(keys[i].name, search_buf)) match = 1;
                for (int v = 0; v < keys[i].nval; v++)
                    if (search_buf[0] && (contains(keys[i].vals[v].key, search_buf) || contains(keys[i].vals[v].val, search_buf))) match = 1;
                if (match) { count++; if (first < 0) first = i; }
            }
            if (first >= 0) {
                for (int p = keys[first].parent; p >= 0; p = keys[p].parent) keys[p].expanded = 1;
                sel_key = first; sel_val = 0; clamp_sel();
            }
            serial_write("regedit: search ");
            serial_write(search_buf);
            serial_write(" results ");
            serial_write_dec((uint64_t)count);
            serial_write("\n");
            if (first >= 0) log_at("found", first, -1);
            search_mode = 0;
            return;
        }
        if (ch == '\b' || ch == 127) { if (search_len > 0) { search_len--; search_buf[search_len] = '\0'; } return; }
        if (ch >= 32 && ch < 127 && search_len < 63) { search_buf[search_len++] = (char)ch; search_buf[search_len] = '\0'; }
        return;
    }
    if (mode == 1 || mode == 2) {
        if (ch == 27) { mode = 0; return; }
        if (ch == '\n') {
            if (mode == 1) commit_edit(); else commit_path();
            return;
        }
        if (ch == '\b' || ch == 127) {
            char *b = (mode == 1) ? edit_buf : path_buf;
            int *l = (mode == 1) ? &edit_len : &path_len;
            if (*l > 0) { (*l)--; b[*l] = '\0'; }
            return;
        }
        if (ch >= 32 && ch < 127) {
            char *b = (mode == 1) ? edit_buf : path_buf;
            int *l = (mode == 1) ? &edit_len : &path_len;
            if (*l < 95) { b[(*l)++] = (char)ch; b[*l] = '\0'; }
        }
        return;
    }
    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; return; }
        esc_state = 0;
        if (ch == 27) { regedit_close(); return; }
    } else if (esc_state == 2) {
        esc_state = 0;
        if (ch == 'A') { move_key(-1); return; }
        if (ch == 'B') { move_key(1); return; }
        if (ch == 'C') { expand_right(); return; }
        if (ch == 'D') { collapse_left(); return; }
        return;
    }
    if (ch == 27) { esc_state = 1; return; }
    if (ch == 'q' || ch == 'Q') { regedit_close(); return; }
    if (ch == 'j' || ch == 'J') { move_key(1); return; }
    if (ch == 'k' || ch == 'K') { move_key(-1); return; }
    if (ch == 'l' || ch == 'L') { expand_right(); return; }
    if (ch == 'h' || ch == 'H') { collapse_left(); return; }
    if (ch == '\n' || ch == 'e' || ch == 'E') { begin_edit(); return; }
    if (ch == 'n' || ch == 'N' || ch == 'a' || ch == 'A') { add_value(); return; }
    if (ch == 'b' || ch == 'B') { add_binary_value(); return; }
    if (ch == ' ') { toggle_mark(); return; }
    if (ch == 'd' || ch == 'D') { del_value(); return; }
    if (ch == 'c' || ch == 'C') { add_key(); return; }
    if (ch == 'x' || ch == 'X') { del_key(); return; }
    if (ch == '/' || ch == 'g' || ch == 'G') { begin_path(); return; }
    if (ch == 'o' || ch == 'O') { regedit_export(); return; }
    if (ch == 'i' || ch == 'I') { regedit_import_begin(); return; }
    if (ch == '1') { apply_template(0); return; }
    if (ch == '2') { apply_template(1); return; }
    if (ch == '3') { apply_template(2); return; }
    if (ch == 's' || ch == 'S') { search_mode = 1; search_len = 0; search_buf[0] = '\0'; serial_write("regedit: search mode\n"); return; }
}
void regedit_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    if (mx < x || my < y || mx >= x + w || my >= y + h) return;
    if (import_confirm) {
        int dx, dy;
        import_dialog_geom(x, y, w, h, &dx, &dy);
        if (my >= dy + 108 && my < dy + 138) {
            if (mx >= dx + 70 && mx < dx + 200) { regedit_import_merge(); return; }
            if (mx >= dx + 220 && mx < dx + 350) { regedit_import_cancel(); return; }
        }
        return;
    }
    /* Bottom toolbar: templates and import/export. */
    if (my >= y + h - 62 && my < y + h - 38) {
        for (int i = 0; i < 3; i++) {
            int bx = x + 12 + i * 108;
            if (mx >= bx && mx < bx + 100) { apply_template(i); return; }
        }
        if (mx >= x + w - 214 && mx < x + w - 114) { regedit_export(); return; }
        if (mx >= x + w - 108 && mx < x + w - 8) { regedit_import_begin(); return; }
    }
    if (my < y + 36) { begin_path(); return; }
    if (mx < x + RG_TREE) {
        if (my >= y + 44) {
            int row = (my - (y + 44)) / 24;
            if (row >= 0 && row < nvis) {
                if (sel_key != vis[row]) clear_marks();
                sel_key = vis[row]; sel_val = 0;
                clamp_sel();
                log_at("key", sel_key, keys[sel_key].nval > 0 ? sel_val : -1);
            }
        }
        return;
    }
    if (my >= y + 64) {
        int idx = (my - (y + 64)) / 24;
        if (sel_key > 0 && idx >= 0 && idx < keys[sel_key].nval) {
            sel_val = idx;
            log_at("key", sel_key, sel_val);
        }
    }
}
static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }

void regedit_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_fill(x, y, w, 36, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x + RG_TREE - 1, y + 36, 1, h - 36, gfx_rgb(0xDD, 0xDD, 0xDD));
    text(x + 12, y + 11, "Chemin :", gfx_rgb(0x33, 0x33, 0x33));
    if (mode == 2) {
        text(x + 90, y + 11, path_buf, gfx_rgb(0x00, 0x67, 0xC0));
        gfx_fill(x + 90 + gfx_text_ui_width(path_buf), y + 10, 2, 14, gfx_rgb(0x00, 0x67, 0xC0));
    } else {
        char pth[200]; key_path(sel_key, pth, sizeof pth);
        if (sel_key > 0 && keys[sel_key].nval > 0 && sel_val >= 0 && sel_val < keys[sel_key].nval) {
            int l = (int)strlen(pth);
            catn(pth, &l, (int)sizeof pth, "\\");
            catn(pth, &l, (int)sizeof pth, keys[sel_key].vals[sel_val].key);
        }
        text(x + 90, y + 11, pth, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    rebuild_vis();
    for (int r = 0; r < nvis; r++) {
        int ki = vis[r];
        int ry = y + 44 + r * 24;
        int depth = 0;
        for (int p = keys[ki].parent; p >= 0; p = keys[p].parent) depth++;
        if (ki == sel_key) gfx_fill(x + 6, ry, RG_TREE - 12, 22, gfx_rgb(0xDC, 0xE9, 0xF8));
        int ix = x + 12 + depth * 14;
        if (has_children(ki)) text(ix, ry + 5, keys[ki].expanded ? "-" : "+", gfx_rgb(0x00, 0x67, 0xC0));
        text(ix + 14, ry + 5, keys[ki].name, ki == sel_key ? gfx_rgb(0x00, 0x40, 0x80) : gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    int rx = x + RG_TREE + 12;
    if (sel_key > 0) {
        char hp[200]; key_path(sel_key, hp, sizeof hp);
        text(rx, y + 44, hp, gfx_rgb(0x00, 0x67, 0xC0));
        if (keys[sel_key].ro)
            text(rx + gfx_text_ui_width(hp) + 12, y + 44, "[lecture seule]", gfx_rgb(0xC6, 0x28, 0x28));
        for (int i = 0; i < keys[sel_key].nval; i++) {
            int ry = y + 64 + i * 24;
            if (i == sel_val) gfx_fill(x + RG_TREE + 6, ry, w - RG_TREE - 12, 22, gfx_rgb(0xDC, 0xE9, 0xF8));
            char line[160]; int n = 0;
            if (i < 32 && (sel_mask & (1u << i))) catn(line, &n, sizeof line, "[x] ");
            catn(line, &n, sizeof line, keys[sel_key].vals[i].key);
            catn(line, &n, sizeof line, " = ");
            if (i == sel_val && mode == 1) text(rx, ry + 5, line, gfx_rgb(0x1A, 0x1A, 0x1A));
            else {
                catn(line, &n, sizeof line, display_val(keys[sel_key].vals[i].key, keys[sel_key].vals[i].val));
                text(rx, ry + 5, line, gfx_rgb(0x1A, 0x1A, 0x1A));
            }
            if (i != sel_val || mode != 1)
                text(x + w - 90, ry + 5, type_name(keys[sel_key].vals[i].key, keys[sel_key].vals[i].val), gfx_rgb(0x66, 0x66, 0x66));
        }
        if (mode == 1) {
            int k = 0; char buf[130];
            for (int i = 0; keys[sel_key].vals[sel_val].key[i] && k < 70; i++) buf[k++] = keys[sel_key].vals[sel_val].key[i];
            buf[k++] = ' '; buf[k++] = '='; buf[k++] = ' ';
            if (edit_binary) { buf[k++] = 'h'; buf[k++] = 'e'; buf[k++] = 'x'; buf[k++] = ':'; }
            for (int i = 0; edit_buf[i] && k < 124; i++) buf[k++] = edit_buf[i];
            buf[k] = '\0';
            gfx_fill(rx - 4, y + 64 + sel_val * 24, w - RG_TREE - 4, 22, gfx_rgb(0xFF, 0xFF, 0xFF));
            text(rx, y + 64 + sel_val * 24 + 5, buf, gfx_rgb(0x00, 0x00, 0x00));
            gfx_fill(rx + gfx_text_ui_width(buf), y + 68 + sel_val * 24, 2, 14, gfx_rgb(0x00, 0x67, 0xC0));
        }
    } else {
        text(rx, y + 44, "Selectionnez une cle", gfx_rgb(0x66, 0x66, 0x66));
    }
    /* Bottom toolbar: ready templates and .reg actions. */
    {
        static const char *const tl[3] = { "Associations", "Chemins", "Apparence" };
        for (int i = 0; i < 3; i++) {
            int bx = x + 12 + i * 108, by = y + h - 62;
            gfx_round_rect(bx, by, 100, 24, 4, gfx_rgb(0xE8, 0xEC, 0xF2));
            gfx_round_rect(bx, by, 100, 24, 4, gfx_rgb(0xC4, 0xCC, 0xD8));
            text(bx + (100 - gfx_text_ui_width(tl[i])) / 2, by + 7, tl[i], gfx_rgb(0x1A, 0x1A, 0x1A));
        }
        int ex = x + w - 214, im = x + w - 108, by = y + h - 62;
        gfx_round_rect(ex, by, 100, 24, 4, gfx_rgb(0xE8, 0xEC, 0xF2));
        gfx_round_rect(ex, by, 100, 24, 4, gfx_rgb(0xC4, 0xCC, 0xD8));
        text(ex + (100 - gfx_text_ui_width("Exporter .reg")) / 2, by + 7, "Exporter .reg", gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_round_rect(im, by, 100, 24, 4, gfx_rgb(0xE8, 0xEC, 0xF2));
        gfx_round_rect(im, by, 100, 24, 4, gfx_rgb(0xC4, 0xCC, 0xD8));
        text(im + (100 - gfx_text_ui_width("Importer...")) / 2, by + 7, "Importer...", gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (import_confirm) {
        int dx, dy;
        import_dialog_geom(x, y, w, h, &dx, &dy);
        gfx_fill(dx, dy, 420, 160, gfx_rgb(0xF6, 0xF7, 0xF9));
        gfx_frame(dx, dy, 420, 160, gfx_rgb(0x88, 0x92, 0xA0));
        text(dx + 18, dy + 16, "Importer et fusionner", gfx_rgb(0x1A, 0x1A, 0x1A));
        text(dx + 18, dy + 46, "Le fichier /tmp/regedit.reg va etre fusionne.", gfx_rgb(0x33, 0x33, 0x33));
        text(dx + 18, dy + 64, "Les valeurs existantes seront mises a jour.", gfx_rgb(0x66, 0x66, 0x66));
        gfx_round_rect(dx + 70, dy + 108, 130, 30, 4, gfx_rgb(0x00, 0x67, 0xC0));
        text(dx + 70 + (130 - gfx_text_ui_width("Fusionner")) / 2, dy + 116, "Fusionner", gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_round_rect(dx + 220, dy + 108, 130, 30, 4, gfx_rgb(0xE8, 0xEC, 0xF2));
        gfx_round_rect(dx + 220, dy + 108, 130, 30, 4, gfx_rgb(0xC4, 0xCC, 0xD8));
        text(dx + 220 + (130 - gfx_text_ui_width("Annuler")) / 2, dy + 116, "Annuler", gfx_rgb(0x1A, 0x1A, 0x1A));
        text(dx + 18, dy + 144, "Y / Entree : fusionner    N / Echap : annuler", gfx_rgb(0x66, 0x66, 0x66));
    }
    text(x + 12, y + h - 28, "Fleches : arbre  Entree : editer  N : valeur  B : binaire  Espace : marquer  D : suppr  C : cle  X : cle  / : chemin  O : exporter  I : importer  1/2/3 : modeles  Q : fermer",
         gfx_rgb(0x66, 0x66, 0x66));
}
