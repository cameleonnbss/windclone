/* WindClone — modern JavaScript source rewrite (ES2015 syntax -> Duktape ES5).
 *
 * Real pages bundle arrow functions, template literals, let/const and
 * async/await. Our fetch/Promise path is synchronous, so `await x` becomes
 * __wc_await(x) and `async function` becomes a normal function returning
 * Promise.resolve(). Arrow functions become (function(p){...}).bind(this) so
 * lexical `this` is kept, default parameters become undefined checks at the
 * top of the body, template literals become string concatenation and
 * let/const become var. Newlines are never removed so line numbers in error
 * reports stay meaningful. xform_async() returns 0 if the output would not
 * fit and the caller then compiles the raw source. Original WindClone code,
 * MIT licence. Included by browser_js.c after utf8_seq_len(). */

struct xf_frame { int kind; int depth; }; /* 1 expr arrow, 2 block arrow, 3 async body */
struct xf_params { int n; int has_def; char name[12][32]; char def[12][96]; };
static int xform_span(const char *in, unsigned len, char *out, unsigned cap,
                      unsigned *outlen, int tdepth);

static int xf_ident_ch(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '$';
}

static int xf_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

static int xf_word_eq(const char *s, unsigned n, const char *lit)
{
    unsigned l = (unsigned)strlen(lit);
    if (n != l) return 0;
    for (unsigned k = 0; k < n; k++)
        if (s[k] != lit[k]) return 0;
    return 1;
}

static int xf_kw_before_regex(const char *s, unsigned n)
{
    static const char *kw[] = {"return", "typeof", "case", "delete", "void", "new",
                               "in", "of", "instanceof", "else", "do", "yield",
                               "await", "throw", "default"};
    for (unsigned k = 0; k < sizeof(kw) / sizeof(kw[0]); k++)
        if (xf_word_eq(s, n, kw[k])) return 1;
    return 0;
}

/* Skip a template literal starting at *ip (which points at the backtick).
 * Moves *ip past the closing backtick. */
static int xf_skip_template(const char *in, unsigned len, unsigned *ip)
{
    unsigned i = *ip + 1;
    while (i < len) {
        char c = in[i];
        if (c == '\\' && i + 1 < len) { i += 2; continue; }
        if (c == '`') { *ip = i + 1; return 1; }
        if (c == '$' && i + 1 < len && in[i + 1] == '{') {
            i += 2;
            int d = 1;
            while (i < len && d > 0) {
                char e = in[i];
                if (e == '\\' && i + 1 < len) { i += 2; continue; }
                if (e == '"' || e == '\'') {
                    char q = e; i++;
                    while (i < len) {
                        if (in[i] == '\\' && i + 1 < len) { i += 2; continue; }
                        if (in[i] == q) { i++; break; }
                        i++;
                    }
                    continue;
                }
                if (e == '`') { unsigned j = i; if (!xf_skip_template(in, len, &j)) return 0; i = j; continue; }
                if (e == '{') d++;
                else if (e == '}') d--;
                i++;
            }
            if (d > 0) return 0;
            continue;
        }
        i++;
    }
    return 0;
}

/* Index of the '}' that closes a ${ ... } expression starting at start
 * (start points just after the opening brace). Returns 0 when unterminated. */
static int xf_template_expr_end(const char *in, unsigned len, unsigned start, unsigned *end)
{
    unsigned i = start;
    int d = 1;
    while (i < len && d > 0) {
        char e = in[i];
        if (e == '\\' && i + 1 < len) { i += 2; continue; }
        if (e == '"' || e == '\'') {
            char q = e; i++;
            while (i < len) {
                if (in[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (in[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (e == '`') { unsigned j = i; if (!xf_skip_template(in, len, &j)) return 0; i = j; continue; }
        if (e == '{') d++;
        else if (e == '}') { d--; if (!d) { *end = i; return 1; } }
        i++;
    }
    return 0;
}

/* Skip a string literal, template literal or comment at *ip. */
static int xf_scan_token(const char *in, unsigned len, unsigned *ip)
{
    unsigned i = *ip;
    if (i >= len) return 0;
    char c = in[i];
    if (c == '"' || c == '\'') {
        char q = c; i++;
        while (i < len) {
            if (in[i] == '\\' && i + 1 < len) { i += 2; continue; }
            if (in[i] == q) { i++; break; }
            i++;
        }
        *ip = i; return 1;
    }
    if (c == '`') {
        unsigned j = i;
        if (xf_skip_template(in, len, &j)) { *ip = j; return 1; }
        return 0;
    }
    if (c == '/' && i + 1 < len && in[i + 1] == '/') {
        i += 2;
        while (i < len && in[i] != '\n') i++;
        *ip = i; return 1;
    }
    if (c == '/' && i + 1 < len && in[i + 1] == '*') {
        i += 2;
        while (i + 1 < len && !(in[i] == '*' && in[i + 1] == '/')) i++;
        if (i + 1 < len) i += 2;
        *ip = i; return 1;
    }
    return 0;
}

static int xf_find_match(const char *in, unsigned len, unsigned open_idx,
                         char open, char close, unsigned *close_idx)
{
    if (open_idx >= len || in[open_idx] != open) return 0;
    unsigned i = open_idx + 1;
    int d = 1;
    while (i < len) {
        unsigned j = i;
        if (xf_scan_token(in, len, &j)) { i = j; continue; }
        char c = in[i];
        if (c == open) d++;
        else if (c == close) { d--; if (!d) { *close_idx = i; return 1; } }
        i++;
    }
    return 0;
}

/* Detect "(params) =>" at '(' index at. Returns 1 and sets *pc (the ')'
 * index) and *after (index just after "=>"). */
static int xf_arrow_after_paren(const char *in, unsigned len, unsigned at,
                                unsigned *pc, unsigned *after)
{
    if (at >= len || in[at] != '(') return 0;
    unsigned c = 0;
    if (!xf_find_match(in, len, at, '(', ')', &c)) return 0;
    unsigned j = c + 1;
    while (j < len && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) j++;
    if (j + 1 >= len || in[j] != '=' || in[j + 1] != '>') return 0;
    *pc = c;
    *after = j + 2;
    return 1;
}

struct xf_member {
    unsigned name_s, name_len;
    unsigned params_s, params_len;
    unsigned body_s, body_len;
    unsigned end;
    int is_static, is_ctor, is_get, is_set, is_field;
    char name[64];
};

static int xf_member_next(const char *in, unsigned len, unsigned *pp, unsigned end,
                          struct xf_member *m)
{
    unsigned i = *pp;
    for (;;) {
        while (i < end && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' ||
                           in[i] == '\n' || in[i] == ';')) i++;
        if (i >= end) return 0;
        if (in[i] == '/' && i + 1 < end && (in[i + 1] == '/' || in[i + 1] == '*')) {
            unsigned j = i;
            if (xf_scan_token(in, len, &j) && j <= end) { i = j; continue; }
            return -1;
        }
        break;
    }
    memset(m, 0, sizeof *m);
    for (int mod = 0; mod < 4; mod++) {
        if (i >= end || !xf_ident_start(in[i])) break;
        unsigned ws = i;
        while (i < end && xf_ident_ch(in[i])) i++;
        unsigned wl = i - ws;
        const char *w = in + ws;
        int is_mod = 0;
        if (xf_word_eq(w, wl, "static")) { is_mod = 1; m->is_static = 1; }
        else if (xf_word_eq(w, wl, "get")) { is_mod = 1; m->is_get = 1; }
        else if (xf_word_eq(w, wl, "set")) { is_mod = 1; m->is_set = 1; }
        else if (xf_word_eq(w, wl, "async")) { is_mod = 1; }
        unsigned j = i;
        while (j < end && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) j++;
        if (is_mod && j < end && (xf_ident_start(in[j]) || in[j] == '"' || in[j] == '\'' ||
                                  in[j] == '#')) {
            i = j;
            continue;
        }
        i = ws;
        break;
    }
    if (i < end && in[i] == '*') { i++; while (i < end && (in[i] == ' ' || in[i] == '\t')) i++; }
    if (i >= end) return 0;
    unsigned ns = i;
    char raw[72]; unsigned rl = 0;
    if (in[i] == '"' || in[i] == '\'') {
        char q = in[i++];
        while (i < end && in[i] != q) {
            if (in[i] == '\\' && i + 1 < end) i++;
            if (rl + 1 < sizeof raw) raw[rl++] = in[i];
            i++;
        }
        if (i < end) i++;
        m->name_len = (unsigned)(i - ns);
    } else if (in[i] == '[') {
        return -1;
    } else if (xf_ident_start(in[i])) {
        unsigned s2 = i;
        while (i < end && xf_ident_ch(in[i])) i++;
        m->name_len = i - s2;
        for (unsigned k = 0; k < m->name_len && k < sizeof raw - 1; k++) raw[rl++] = in[s2 + k];
    } else {
        return -1;
    }
    raw[rl] = '\0';
    for (unsigned k = 0; k <= rl && k < sizeof m->name; k++) m->name[k] = raw[k];
    m->name_s = ns;
    unsigned j = i;
    while (j < end && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) j++;
    if (j < end && in[j] == '(') {
        unsigned pc = 0;
        if (!xf_find_match(in, len, j, '(', ')', &pc) || pc >= end) return -1;
        m->params_s = j + 1;
        m->params_len = pc - (j + 1);
        unsigned b = pc + 1;
        while (b < end && (in[b] == ' ' || in[b] == '\t' || in[b] == '\r' || in[b] == '\n')) b++;
        if (b >= end || in[b] != '{') return -1;
        unsigned bc = 0;
        if (!xf_find_match(in, len, b, '{', '}', &bc) || bc >= end) return -1;
        m->body_s = b + 1;
        m->body_len = bc - (b + 1);
        m->end = bc + 1;
        m->is_ctor = !m->is_static && xf_word_eq(m->name, (unsigned)strlen(m->name), "constructor");
        *pp = m->end;
        return 1;
    }
    if (j < end && (in[j] == '=' || in[j] == ';')) {
        unsigned e = j;
        int d = 0;
        while (e < end) {
            unsigned t = e;
            if (xf_scan_token(in, len, &t)) { e = t; continue; }
            char c = in[e];
            if (c == '(' || c == '[' || c == '{') d++;
            else if (c == ')' || c == ']' || c == '}') { if (d > 0) d--; }
            else if (c == ';' && d == 0) { e++; break; }
            e++;
        }
        m->is_field = 1;
        m->end = e;
        *pp = e;
        return 1;
    }
    return -1;
}

/* Emit ES5 bindings for a flat destructuring pattern: p[0..n) is "{...}"
 * or "[...]" and tmp is the temporary that holds the source value. */
static int xf_pattern_bind(const char *p, unsigned n, const char *tmp, char *inj,
                           unsigned cap, unsigned *il)
{
    if (n < 2) return 0;
    char op = p[0];
    if ((op == '{' && p[n - 1] != '}') || (op == '[' && p[n - 1] != ']')) return 0;
    unsigned i0 = *il;
#define PB(s2) do { const char *_s = (s2); while (*_s) { if (i0 + 1 >= cap) return 0; inj[i0++] = *_s++; } } while (0)
#define PBC(c) do { if (i0 + 1 >= cap) return 0; inj[i0++] = (c); } while (0)
    PB("var ");
    int first = 1, idx = 0;
    unsigned pp = 1, pe = n - 1;
    while (pp < pe) {
        while (pp < pe && (p[pp] == ' ' || p[pp] == '\t' || p[pp] == '\r' || p[pp] == '\n')) pp++;
        if (pp >= pe) break;
        if (p[pp] == ',') { idx++; pp++; continue; }
        unsigned es = pp, ee = pp, d = 0;
        while (ee < pe) {
            char c = p[ee];
            if (c == '"' || c == '\'') {
                char q = c; ee++;
                while (ee < pe) {
                    if (p[ee] == '\\' && ee + 1 < pe) { ee += 2; continue; }
                    if (p[ee] == q) { ee++; break; }
                    ee++;
                }
                continue;
            }
            if (c == '(' || c == '[' || c == '{') d++;
            else if (c == ')' || c == ']' || c == '}') d--;
            else if (c == ',' && d == 0) break;
            ee++;
        }
        pp = ee + (ee < pe ? 1 : 0);
        if (op == '{') {
            if (p[es] == '.' && es + 2 < ee && p[es + 1] == '.' && p[es + 2] == '.') return 0;
            unsigned ks = es, ke = es;
            if (p[ks] == '"' || p[ks] == '\'') {
                char q = p[ks]; ke = ks + 1;
                while (ke < ee) {
                    if (p[ke] == '\\' && ke + 1 < ee) { ke += 2; continue; }
                    if (p[ke] == q) break;
                    ke++;
                }
                if (ke >= ee) return 0;
            } else {
                while (ke < ee && p[ke] != ':' && p[ke] != '=' && p[ke] != ' ' && p[ke] != '\t') ke++;
                if (ke == ks) return 0;
            }
            unsigned bs = ke, be = ke;
            if (ke < ee && p[ke] == ':') {
                unsigned q = ke + 1;
                while (q < ee && (p[q] == ' ' || p[q] == '\t')) q++;
                bs = q; be = q;
                while (be < ee && xf_ident_ch(p[be])) be++;
                if (be == bs) return 0;
            } else {
                if (p[ks] == '"' || p[ks] == '\'') return 0;
                bs = ks; be = ke;
            }
            if (!first) PBC(',');
            first = 0;
            for (unsigned z = bs; z < be; z++) PBC(p[z]);
            PBC('=');
            char kb[80]; int kl = 0;
            kb[kl++] = '['; kb[kl++] = '"';
            if (p[ks] == '"' || p[ks] == '\'') {
                for (unsigned z = ks + 1; z < ke && kl < 74; z++) {
                    if (p[z] == '"' || p[z] == '\\') kb[kl++] = '\\';
                    kb[kl++] = p[z];
                }
            } else {
                for (unsigned z = ks; z < ke && kl < 76; z++) kb[kl++] = p[z];
            }
            kb[kl++] = '"'; kb[kl++] = ']'; kb[kl] = '\0';
            unsigned df = be;
            while (df < ee && (p[df] == ' ' || p[df] == '\t')) df++;
            if (df < ee && p[df] == '=') {
                PBC('('); PB(tmp); PB(kb);
                PB("===undefined?(");
                for (unsigned z = df + 1; z < ee; z++) PBC(p[z]);
                PB("):"); PB(tmp); PB(kb); PBC(')');
            } else {
                PB(tmp); PB(kb);
            }
        } else {
            if (p[es] == '.' && es + 2 < ee && p[es + 1] == '.' && p[es + 2] == '.') {
                unsigned rs = es + 3, re2 = rs;
                while (re2 < ee && (p[re2] == ' ' || p[re2] == '\t')) re2++;
                unsigned rs2 = re2;
                while (re2 < ee && xf_ident_ch(p[re2])) re2++;
                if (re2 == rs2) return 0;
                if (!first) PBC(',');
                first = 0;
                for (unsigned z = rs2; z < re2; z++) PBC(p[z]);
                PB("=Array.prototype.slice.call("); PB(tmp); PBC(',');
                char nb[8]; int nl2 = 0, nv = idx;
                if (nv == 0) nb[nl2++] = '0';
                while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
                for (int z = 0; z < nl2; z++) PBC(nb[nl2 - 1 - z]);
                PBC(')');
                idx++;
                continue;
            }
            unsigned bs = es, be = es;
            while (be < ee && xf_ident_ch(p[be])) be++;
            if (be == bs) return 0;
            if (!first) PBC(',');
            first = 0;
            for (unsigned z = bs; z < be; z++) PBC(p[z]);
            PBC('=');
            char ix[16]; int il2 = 0; ix[il2++] = '[';
            char nb[8]; int nl2 = 0, nv = idx;
            if (nv == 0) nb[nl2++] = '0';
            while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
            for (int z = 0; z < nl2; z++) ix[il2++] = nb[nl2 - 1 - z];
            ix[il2++] = ']'; ix[il2] = '\0';
            unsigned df = be;
            while (df < ee && (p[df] == ' ' || p[df] == '\t')) df++;
            if (df < ee && p[df] == '=') {
                PBC('('); PB(tmp); PB(ix); PB("===undefined?(");
                for (unsigned z = df + 1; z < ee; z++) PBC(p[z]);
                PB("):"); PB(tmp); PB(ix); PBC(')');
            } else {
                PB(tmp); PB(ix);
            }
            idx++;
        }
    }
    PBC(';');
    *il = i0;
    return 1;
#undef PB
#undef PBC
}

static int xf_emit_params(const char *in, unsigned s, unsigned n, char *out,
                          unsigned cap, unsigned *op, char *inject, unsigned inject_cap,
                          unsigned *inject_len)
{
    unsigned o = *op, il = 0;
#define XPE(c) do { if (o + 1 >= cap) return 0; out[o++] = (c); } while (0)
#define XPI(s2) do { const char *_s = (s2); while (*_s) { if (il + 1 >= inject_cap) return 0; inject[il++] = *_s++; } } while (0)
    unsigned i = 0;
    int first = 1, pid = 0, pidx = 0;
    while (i <= n) {
        unsigned st = i;
        int d = 0;
        while (i < n) {
            char c = in[s + i];
            if (c == '(' || c == '[' || c == '{') d++;
            else if (c == ')' || c == ']' || c == '}') d--;
            else if (c == ',' && d == 0) break;
            i++;
        }
        unsigned e = i;
        while (st < e && (in[s + st] == ' ' || in[s + st] == '\t' || in[s + st] == '\r' || in[s + st] == '\n')) st++;
        while (e > st && (in[s + e - 1] == ' ' || in[s + e - 1] == '\t' || in[s + e - 1] == '\r' || in[s + e - 1] == '\n')) e--;
        if (e > st) {
            if (in[s + st] == '.' && st + 2 < e && in[s + st + 1] == '.' && in[s + st + 2] == '.') {
                unsigned rs = st + 3;
                while (rs < e && (in[s + rs] == ' ' || in[s + rs] == '\t')) rs++;
                unsigned re2 = rs;
                while (re2 < e && xf_ident_ch(in[s + re2])) re2++;
                if (re2 == rs) return 0;
                XPI("var ");
                for (unsigned k = rs; k < re2; k++) { if (il + 1 >= inject_cap) return 0; inject[il++] = in[s + k]; }
                XPI("=Array.prototype.slice.call(arguments,");
                char nb[8]; int nl2 = 0, nv = pidx;
                if (nv == 0) nb[nl2++] = '0';
                while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
                for (int z = nl2 - 1; z >= 0; z--) { if (il + 1 >= inject_cap) return 0; inject[il++] = nb[z]; }
                XPI(");");
                if (i >= n) break;
                i++;
                continue;
            }
            if (in[s + st] == '{' || in[s + st] == '[') {
                char op = in[s + st], cl = (op == '{') ? '}' : ']';
                unsigned close = 0;
                if (!xf_find_match(in, s + e, s + st, op, cl, &close)) return 0;
                unsigned cf = close - s;
                unsigned dq = cf + 1;
                while (dq < e && (in[s + dq] == ' ' || in[s + dq] == '\t')) dq++;
                unsigned dstart = 0, dend = 0;
                if (dq < e && in[s + dq] == '=') {
                    dstart = dq + 1; dend = e;
                    while (dstart < dend && (in[s + dstart] == ' ' || in[s + dstart] == '\t')) dstart++;
                }
                char tmp[20]; int tl = 0;
                tmp[tl++] = '_'; tmp[tl++] = '_'; tmp[tl++] = 'w'; tmp[tl++] = 'c'; tmp[tl++] = '_'; tmp[tl++] = 'd'; tmp[tl++] = 'p';
                char nb[8]; int nl2 = 0, nv = pid++;
                if (nv == 0) nb[nl2++] = '0';
                while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
                for (int z = nl2 - 1; z >= 0; z--) tmp[tl++] = nb[z];
                tmp[tl] = '\0';
                if (!first) XPE(',');
                first = 0; pidx++;
                for (int z = 0; z < tl; z++) XPE(tmp[z]);
                if (dend > dstart) {
                    XPI("if("); XPI(tmp); XPI("===undefined)"); XPI(tmp); XPI("=(");
                    for (unsigned k = dstart; k < dend; k++) { if (il + 1 >= inject_cap) return 0; inject[il++] = in[s + k]; }
                    XPI(");");
                }
                if (!xf_pattern_bind(in + s + st, cf - st + 1, tmp, inject, inject_cap, &il)) return 0;
                if (i >= n) break;
                i++;
                continue;
            }
            unsigned eq = st;
            int pd = 0;
            while (eq < e) {
                char c = in[s + eq];
                if (c == '(' || c == '[' || c == '{') pd++;
                else if (c == ')' || c == ']' || c == '}') pd--;
                else if (c == '=' && pd == 0 && eq + 1 < e && in[s + eq + 1] != '=') break;
                eq++;
            }
            if (!first) XPE(',');
            first = 0; pidx++;
            if (eq < e) {
                unsigned ns = st, ne = eq;
                while (ne > ns && (in[s + ne - 1] == ' ' || in[s + ne - 1] == '\t')) ne--;
                for (unsigned k = ns; k < ne; k++) XPE(in[s + k]);
                unsigned ds = eq + 1, de = e;
                while (ds < de && (in[s + ds] == ' ' || in[s + ds] == '\t')) ds++;
                XPI("if(");
                for (unsigned k = ns; k < ne; k++) { if (il + 1 >= inject_cap) return 0; inject[il++] = in[s + k]; }
                XPI("===undefined)");
                for (unsigned k = ns; k < ne; k++) { if (il + 1 >= inject_cap) return 0; inject[il++] = in[s + k]; }
                XPI("=(");
                for (unsigned k = ds; k < de; k++) { if (il + 1 >= inject_cap) return 0; inject[il++] = in[s + k]; }
                XPI(");");
            } else {
                for (unsigned k = st; k < e; k++) XPE(in[s + k]);
            }
        }
        if (i >= n) break;
        i++;
    }
    *op = o;
    *inject_len = il;
    return 1;
#undef XPE
#undef XPI
}

static unsigned xf_rewrite_super(char *dst, const char *src, unsigned n)
{
    unsigned i = 0, o = 0;
    while (i < n) {
        char c = src[i];
        if (c == '"' || c == '\'') {
            char q = c; dst[o++] = src[i++];
            while (i < n) {
                char d = src[i];
                dst[o++] = d; i++;
                if (d == '\\' && i < n) { dst[o++] = src[i++]; continue; }
                if (d == q) break;
            }
            continue;
        }
        if (c == '/' && i + 1 < n && (src[i + 1] == '/' || src[i + 1] == '*')) {
            if (src[i + 1] == '/') {
                while (i < n && src[i] != '\n') dst[o++] = src[i++];
            } else {
                dst[o++] = src[i++]; dst[o++] = src[i++];
                while (i < n && !(src[i] == '*' && i + 1 < n && src[i + 1] == '/')) dst[o++] = src[i++];
                if (i < n) { dst[o++] = src[i++]; if (i < n) dst[o++] = src[i++]; }
            }
            continue;
        }
        if (xf_ident_start(c)) {
            unsigned st = i;
            while (i < n && xf_ident_ch(src[i])) i++;
            unsigned wl = i - st;
            if (xf_word_eq(src + st, wl, "super")) {
                unsigned k = i;
                while (k < n && (src[k] == ' ' || src[k] == '\t' || src[k] == '\r' || src[k] == '\n')) k++;
                if (k < n && src[k] == '(') {
                    const char *rep = "__super.call(this,";
                    while (*rep) dst[o++] = *rep++;
                    i = k + 1;
                    continue;
                }
                const char *rep = "__super";
                while (*rep) dst[o++] = *rep++;
                continue;
            }
            for (unsigned k = st; k < i; k++) dst[o++] = src[k];
            continue;
        }
        dst[o++] = src[i++];
    }
    return o;
}

static int xf_emit_class_body(const char *in, unsigned len, unsigned bs, unsigned bl,
                              int has_base, char *out, unsigned cap, unsigned *op,
                              int tdepth)
{
    unsigned o = *op;
    unsigned reserve = 64;
    if (has_base) {
        for (unsigned k = 0; k + 4 < bl; k++)
            if (in[bs + k] == 's' && in[bs + k + 1] == 'u' && in[bs + k + 2] == 'p' &&
                in[bs + k + 3] == 'e' && in[bs + k + 4] == 'r') reserve += 20;
    }
    if (o + reserve >= cap) return 0;
    unsigned sub = 0;
    if (!xform_span(in + bs, bl, out + o + reserve, cap - o - reserve, &sub, tdepth + 1))
        return 0;
    unsigned o2 = o;
    if (has_base) {
        unsigned w = xf_rewrite_super(out + o2, out + o + reserve, sub);
        o2 += w;
    } else {
        if (sub > 0) {
            for (unsigned k = 0; k < sub; k++) out[o2 + k] = out[o + reserve + k];
            o2 += sub;
        }
    }
    *op = o2;
    return 1;
}

static int xf_emit_class(const char *in, unsigned len, unsigned *ip, char *out,
                         unsigned cap, unsigned *op, int tdepth)
{
    unsigned o = *op;
#define XCE(c) do { if (o + 1 >= cap) return 0; out[o++] = (c); } while (0)
#define XCS(s2) do { const char *_s = (s2); while (*_s) { if (o + 1 >= cap) return 0; out[o++] = *_s++; } } while (0)
    unsigned i = *ip;
    while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')) i++;
    char name[64]; name[0] = '\0';
    int has_name = 0;
    if (i < len && xf_ident_start(in[i])) {
        unsigned ns = i;
        while (i < len && xf_ident_ch(in[i])) i++;
        unsigned nl = i - ns;
        if (nl >= sizeof name) return 0;
        for (unsigned k = 0; k < nl; k++) name[k] = in[ns + k];
        name[nl] = '\0';
        has_name = 1;
    }
    while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')) i++;
    char base[192]; base[0] = '\0';
    int has_base = 0;
    if (i + 7 < len && xf_word_eq(in + i, 7, "extends") &&
        !xf_ident_ch(in[i + 7])) {
        i += 7;
        unsigned bs = i;
        int d = 0;
        while (i < len) {
            unsigned j = i;
            if (xf_scan_token(in, len, &j)) { i = j; continue; }
            char c = in[i];
            if (c == '{' && d == 0) break;
            if (c == '(' || c == '[' || c == '{') d++;
            else if (c == ')' || c == ']' || c == '}') { if (d > 0) d--; }
            i++;
        }
        unsigned be = i;
        while (be > bs && (in[be - 1] == ' ' || in[be - 1] == '\t' || in[be - 1] == '\r' || in[be - 1] == '\n')) be--;
        unsigned bl = be - bs;
        if (bl == 0 || bl >= sizeof base) return 0;
        for (unsigned k = 0; k < bl; k++) base[k] = in[bs + k];
        base[bl] = '\0';
        has_base = 1;
    }
    if (i >= len || in[i] != '{') return 0;
    unsigned bclose = 0;
    if (!xf_find_match(in, len, i, '{', '}', &bclose)) return 0;
    unsigned bs = i + 1, be = bclose;

    struct xf_member ctor, m;
    int have_ctor = 0;
    {
        unsigned p = bs;
        int r;
        while ((r = xf_member_next(in, len, &p, be, &m)) > 0) {
            if (m.is_ctor && !have_ctor) { ctor = m; have_ctor = 1; }
        }
        if (r < 0) return 0;
    }
    const char *cname = has_name ? name : "__wc_class";
    if (has_name) { XCS("var "); XCS(cname); XCE('='); }
    XCS("(function(){");
    if (has_base) { XCS("var __super=("); XCS(base); XCS(");"); }
    XCS("function "); XCS(cname); XCE('(');
    {
        unsigned ps = 0, pl = 0;
        if (have_ctor) { ps = ctor.params_s; pl = ctor.params_len; }
        char inject[768]; unsigned inject_len = 0;
        if (!xf_emit_params(in, ps, pl, out, cap, &o, inject, sizeof inject, &inject_len))
            return 0;
        XCE(')'); XCE('{');
        if (!have_ctor && has_base) XCS("__super.apply(this,arguments);");
        for (unsigned k = 0; k < inject_len; k++) XCE(inject[k]);
        if (have_ctor) {
            if (!xf_emit_class_body(in, len, ctor.body_s, ctor.body_len, has_base,
                                    out, cap, &o, tdepth)) return 0;
        }
        XCE('}');
    }
    if (has_base) {
        XCS(cname); XCS(".prototype=Object.create(__super.prototype);");
        XCS(cname); XCS(".prototype.constructor="); XCS(cname); XCE(';');
    }
    {
        unsigned p = bs;
        int r;
        while ((r = xf_member_next(in, len, &p, be, &m)) > 0) {
            if (m.is_ctor || m.is_field) continue;
            char inject[768]; unsigned inject_len = 0;
            int is_ident_name = 1;
            if (!m.name[0] || !xf_ident_start(m.name[0])) is_ident_name = 0;
            for (unsigned k = 1; m.name[k]; k++)
                if (!xf_ident_ch(m.name[k])) is_ident_name = 0;
            if (m.is_get || m.is_set) {
                XCS("Object.defineProperty("); XCS(cname);
                XCS(m.is_static ? "" : ".prototype");
                XCS(",\""); XCS(m.name); XCS("\",{");
                XCS(m.is_get ? "get:" : "set:");
            } else if (m.is_static) {
                XCS(cname); XCE('.');
                if (is_ident_name) XCS(m.name);
                else { XCE('['); XCE('"'); XCS(m.name); XCE('"'); XCE(']'); }
                XCE('=');
            } else {
                XCS(cname); XCS(".prototype");
                if (is_ident_name) { XCE('.'); XCS(m.name); }
                else { XCE('['); XCE('"'); XCS(m.name); XCE('"'); XCE(']'); }
                XCE('=');
            }
            XCS("function(");
            if (!xf_emit_params(in, m.params_s, m.params_len, out, cap, &o,
                                inject, sizeof inject, &inject_len)) return 0;
            XCE(')'); XCE('{');
            for (unsigned k = 0; k < inject_len; k++) XCE(inject[k]);
            if (!xf_emit_class_body(in, len, m.body_s, m.body_len, has_base,
                                    out, cap, &o, tdepth)) return 0;
            XCE('}');
            if (m.is_get || m.is_set) XCS(",configurable:true});");
            else XCE(';');
        }
        if (r < 0) return 0;
    }
    XCS("return "); XCS(cname); XCE(';');
    XCS("})()");
    if (has_name) XCE(';');
    *ip = bclose + 1;
    *op = o;
    return 1;
#undef XCE
#undef XCS
}

static int xform_span(const char *in, unsigned len, char *out, unsigned cap,
                      unsigned *outlen, int tdepth);

/* Template literal at *ip: emits ("chunk"+(expr)+"chunk") and moves *ip past
 * the closing backtick. The ${expr} parts are rewritten recursively. */
static int xf_emit_template(const char *in, unsigned len, unsigned *ip, char *out,
                            unsigned cap, unsigned *op, int tdepth)
{
    if (tdepth > 6) return 0;
    unsigned o = *op, i = *ip + 1;
    int first = 1;
#define XE(c) do { if (o + 1 >= cap) return 0; out[o++] = (c); } while (0)
#define XS(s) do { const char *_s = (s); while (*_s) { if (o + 1 >= cap) return 0; out[o++] = *_s++; } } while (0)
    XE('(');
    while (i < len) {
        char c = in[i];
        if (c == '`') {
            if (first) { XS("\"\""); }
            else XE('"');
            XE(')');
            *ip = i + 1;
            *op = o;
            return 1;
        }
        if (c == '\\' && i + 1 < len) {
            char d = in[i + 1];
            if (d == '`' || d == '$') { if (first) { XE('"'); first = 0; } XE(d); }
            else {
                if (first) { XE('"'); first = 0; }
                XE('\\'); XE(d);
            }
            i += 2;
            continue;
        }
        if (c == '$' && i + 1 < len && in[i + 1] == '{') {
            unsigned e = 0;
            if (!xf_template_expr_end(in, len, i + 2, &e)) return 0;
            if (first) { XE('"'); first = 0; }
            XE('"');
            XS("+(");
            if (e > i + 2) {
                unsigned sub = 0;
                if (!xform_span(in + i + 2, e - (i + 2), out + o, cap - o, &sub, tdepth + 1))
                    return 0;
                o += sub;
            } else {
                XS("undefined");
            }
            XS(")+");
            XE('"');
            i = e + 1;
            continue;
        }
        if (first) { XE('"'); first = 0; }
        if (c == '"') { XS("\\\""); i++; continue; }
        if (c == '\n') { XS("\\n"); i++; continue; }
        if (c == '\r') { i++; continue; }
        XE(c);
        i++;
    }
    return 0;
#undef XE
#undef XS
}

/* Parse "(a, b = 1, c) =>" at '(' index at. Returns 1 and fills pp when the
 * parentheses hold a plain parameter list followed by =>; *after gets the
 * index just after =>. Destructuring, rest parameters and computed defaults
 * are refused so the raw source is compiled instead of a wrong rewrite. */
static int xf_parse_arrow(const char *in, unsigned len, unsigned at,
                          struct xf_params *pp, unsigned *after)
{
    memset(pp, 0, sizeof *pp);
    if (at >= len || in[at] != '(') return 0;
    unsigned i = at + 1;
    for (;;) {
        while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')) i++;
        if (i >= len) return 0;
        if (in[i] == ')') { i++; break; }
        if (in[i] == '.') return 0; /* rest parameter */
        if (!xf_ident_start(in[i])) return 0;
        if (pp->n >= 12) return 0;
        unsigned ns = i;
        while (i < len && xf_ident_ch(in[i])) i++;
        unsigned nl = i - ns;
        if (nl == 0 || nl >= 32) return 0;
        for (unsigned k = 0; k < nl; k++) pp->name[pp->n][k] = in[ns + k];
        pp->name[pp->n][nl] = '\0';
        unsigned j = i;
        while (j < len && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) j++;
        if (j < len && in[j] == '=') {
            j++;
            unsigned ds = j;
            int pd = 0;
            while (j < len) {
                char c = in[j];
                if (c == '"' || c == '\'') {
                    char q = c; j++;
                    while (j < len) {
                        if (in[j] == '\\' && j + 1 < len) { j += 2; continue; }
                        if (in[j] == q) { j++; break; }
                        j++;
                    }
                    continue;
                }
                if (c == '(' || c == '[' || c == '{') pd++;
                else if (c == ')') { if (pd == 0) break; pd--; }
                else if (c == ']' || c == '}') { if (pd > 0) pd--; }
                else if (c == ',' && pd == 0) break;
                if (c == ';') return 0;
                j++;
            }
            unsigned dl = j - ds;
            while (dl > 0 && (in[ds + dl - 1] == ' ' || in[ds + dl - 1] == '\t')) dl--;
            if (dl == 0 || dl >= 96 || pd != 0) return 0;
            for (unsigned k = 0; k < dl; k++) pp->def[pp->n][k] = in[ds + k];
            pp->def[pp->n][dl] = '\0';
            pp->has_def = 1;
        }
        pp->n++;
        i = j;
        while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')) i++;
        if (i < len && in[i] == ',') { i++; continue; }
        if (i < len && in[i] == ')') { i++; break; }
        return 0;
    }
    while (i < len && (in[i] == ' ' || in[i] == '\t' || in[i] == '\r' || in[i] == '\n')) i++;
    if (i + 1 >= len || in[i] != '=' || in[i + 1] != '>') return 0;
    *after = i + 2;
    return 1;
}

/* Find a destructuring declarator after a comma in a let/const/var
 * declaration: `const a = 1, b = 2, [x] = arr;`. Returns 1 and sets *pat
 * to the `[` or `{` start. */
static int xf_decl_mixed_pattern(const char *in, unsigned len, unsigned dk,
                                 unsigned *pat)
{
    unsigned i = dk;
    int dep = 0;
    while (i < len) {
        char c = in[i];
        if (c == '"' || c == '\'' || c == '`') {
            char q = c; i++;
            while (i < len) {
                if (in[i] == '\\' && i + 1 < len) { i += 2; continue; }
                if (in[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '/') {
            while (i < len && in[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(in[i] == '*' && in[i + 1] == '/')) i++;
            if (i + 1 < len) i += 2;
            continue;
        }
        if (c == '(' || c == '[' || c == '{') dep++;
        else if (c == ')' || c == ']' || c == '}') { if (dep == 0) break; dep--; }
        else if (c == ';' && dep == 0) break;
        else if (c == ',' && dep == 0) {
            unsigned nx = i + 1;
            while (nx < len && (in[nx] == ' ' || in[nx] == '\t' ||
                                in[nx] == '\r' || in[nx] == '\n')) nx++;
            if (nx < len && (in[nx] == '{' || in[nx] == '[')) { *pat = nx; return 1; }
        }
        i++;
    }
    return 0;
}

static int xf_emit_decl_pattern(const char *in, unsigned len, unsigned dq,
                                char *out, unsigned cap, unsigned *outlen,
                                int tdepth, int *ndecl, int first,
                                unsigned *next)
{
    unsigned o = *outlen;
#define XE(c) do { if (o + 1 >= cap) return 0; out[o++] = (c); } while (0)
#define XS(s) do { const char *_s = (s); while (*_s) { if (o + 1 >= cap) return 0; out[o++] = *_s++; } } while (0)
    int dfail = 0, dfirst = first;
                    while (!dfail && dq < len) {
                        while (dq < len && (in[dq] == ' ' || in[dq] == '\t' || in[dq] == '\r' || in[dq] == '\n')) dq++;
                        if (dq >= len || (in[dq] != '{' && in[dq] != '[')) break;
                        char op = in[dq], cl = (op == '{') ? '}' : ']';
                        unsigned close = 0;
                        if (!xf_find_match(in, len, dq, op, cl, &close)) { dfail = 1; break; }
                        unsigned eq = close + 1;
                        while (eq < len && (in[eq] == ' ' || in[eq] == '\t' || in[eq] == '\r' || in[eq] == '\n')) eq++;
                        if (eq >= len || in[eq] != '=') { dfail = 1; break; }
                        unsigned ee = eq + 1, ed = 0;
                        while (ee < len) {
                            char ec = in[ee];
                            if (ec == '"' || ec == '\'' || ec == '`') {
                                char qq = ec; ee++;
                                while (ee < len) {
                                    if (in[ee] == '\\' && ee + 1 < len) { ee += 2; continue; }
                                    if (in[ee] == qq) { ee++; break; }
                                    ee++;
                                }
                                continue;
                            }
                            if (ec == '(' || ec == '[' || ec == '{') ed++;
                            else if (ec == ')' || ec == ']' || ec == '}') { if (ed > 0) ed--; else break; }
                            else if (ed == 0 && (ec == ',' || ec == ';')) break;
                            ee++;
                        }
                        if (ee >= len) { dfail = 1; break; }
                        if (dfirst) { XS("var "); dfirst = 0; } else { XE(','); }
                        char idb[12]; int idl = 0; int idv = (*ndecl)++;
                        if (idv == 0) idb[idl++] = '0';
                        while (idv > 0 && idl < 11) { idb[idl++] = (char)('0' + idv % 10); idv /= 10; }
                        char ids[16]; ids[0] = '_'; ids[1] = '_'; ids[2] = 'w'; ids[3] = 'c'; ids[4] = '_'; ids[5] = 'd';
                        for (int z = 0; z < idl; z++) ids[6 + z] = idb[idl - 1 - z];
                        ids[6 + idl] = '\0';
                        XS(ids); XE('='); XE('(');
                        unsigned sub = 0;
                        if (!xform_span(in + eq + 1, ee - (eq + 1), out + o, cap - o, &sub, tdepth)) return 0;
                        o += sub;
                        XE(')');
                        unsigned pp = dq + 1, pe = close;
                        int idx = 0;
                        while (pp < pe && !dfail) {
                            while (pp < pe && (in[pp] == ' ' || in[pp] == '\t' || in[pp] == '\r' || in[pp] == '\n')) pp++;
                            if (pp >= pe) break;
                            if (in[pp] == ',') { idx++; pp++; continue; }
                            unsigned ent_s = pp, ent_e = pp, dd = 0;
                            while (ent_e < pe) {
                                char ec = in[ent_e];
                                if (ec == '"' || ec == '\'' || ec == '`') {
                                    char qq = ec; ent_e++;
                                    while (ent_e < pe) {
                                        if (in[ent_e] == '\\' && ent_e + 1 < pe) { ent_e += 2; continue; }
                                        if (in[ent_e] == qq) { ent_e++; break; }
                                        ent_e++;
                                    }
                                    continue;
                                }
                                if (ec == '(' || ec == '[' || ec == '{') dd++;
                                else if (ec == ')' || ec == ']' || ec == '}') dd--;
                                else if (ec == ',' && dd == 0) break;
                                ent_e++;
                            }
                            pp = ent_e + (ent_e < pe ? 1 : 0);
                            if (op == '{') {
                                if (in[ent_s] == '.' && ent_s + 2 < ent_e && in[ent_s + 1] == '.' && in[ent_s + 2] == '.') { dfail = 1; break; }
                                unsigned kk = ent_s, ke = ent_s;
                                if (in[kk] == '"' || in[kk] == '\'') {
                                    char qq = in[kk]; ke = kk + 1;
                                    while (ke < ent_e) {
                                        if (in[ke] == '\\' && ke + 1 < ent_e) { ke += 2; continue; }
                                        if (in[ke] == qq) break;
                                        ke++;
                                    }
                                    if (ke >= ent_e) { dfail = 1; break; }
                                } else {
                                    while (ke < ent_e && in[ke] != ':' && in[ke] != '=' && in[ke] != ' ' && in[ke] != '\t') ke++;
                                    if (ke == kk) { dfail = 1; break; }
                                }
                                unsigned bs = ke, be = ke;
                                if (ke < ent_e && in[ke] == ':') {
                                    unsigned q2 = ke + 1;
                                    while (q2 < ent_e && (in[q2] == ' ' || in[q2] == '\t')) q2++;
                                    bs = q2; be = q2;
                                    while (be < ent_e && xf_ident_ch(in[be])) be++;
                                    if (be == bs) { dfail = 1; break; }
                                } else {
                                    bs = kk; be = ke;
                                    if (in[kk] == '"' || in[kk] == '\'') { dfail = 1; break; }
                                }
                                char kbuf[64]; int kl = 0;
                                kbuf[kl++] = '['; kbuf[kl++] = '"';
                                if (in[kk] == '"' || in[kk] == '\'') {
                                    for (unsigned z = kk + 1; z < ke && kl < 58; z++) {
                                        if (in[z] == '"' || in[z] == '\\') kbuf[kl++] = '\\';
                                        kbuf[kl++] = in[z];
                                    }
                                } else {
                                    for (unsigned z = kk; z < ke && kl < 60; z++) kbuf[kl++] = in[z];
                                }
                                kbuf[kl++] = '"'; kbuf[kl++] = ']'; kbuf[kl] = '\0';
                                XE(','); for (unsigned z = bs; z < be; z++) XE(in[z]);
                                unsigned df = be;
                                while (df < ent_e && (in[df] == ' ' || in[df] == '\t')) df++;
                                XE('=');
                                if (df < ent_e && in[df] == '=') {
                                    XE('('); XS(ids); XS(kbuf);
                                    XS("===undefined?(");
                                    unsigned sub2 = 0;
                                    if (!xform_span(in + df + 1, ent_e - (df + 1), out + o, cap - o, &sub2, tdepth)) return 0;
                                    o += sub2;
                                    XS("):"); XS(ids); XS(kbuf); XE(')');
                                } else {
                                    XS(ids); XS(kbuf);
                                }
                            } else {
                                if (in[ent_s] == '.' && ent_s + 2 < ent_e && in[ent_s + 1] == '.' && in[ent_s + 2] == '.') {
                                    unsigned rs = ent_s + 3, re2 = rs;
                                    while (re2 < ent_e && xf_ident_ch(in[re2])) re2++;
                                    if (re2 == rs) { dfail = 1; break; }
                                    XE(','); for (unsigned z = rs; z < re2; z++) XE(in[z]);
                                    XS("=Array.prototype.slice.call("); XS(ids);
                                    XS(",");
                                    char nb[8]; int nl2 = 0; int nv = idx;
                                    if (nv == 0) nb[nl2++] = '0';
                                    while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
                                    for (int z = 0; z < nl2; z++) XE(nb[nl2 - 1 - z]);
                                    XE(')');
                                } else {
                                    unsigned bs = ent_s, be = ent_s;
                                    while (be < ent_e && xf_ident_ch(in[be])) be++;
                                    if (be == bs) { dfail = 1; break; }
                                    XE(','); for (unsigned z = bs; z < be; z++) XE(in[z]);
                                    XE('=');
                                    char nb[8]; int nl2 = 0; int nv = idx;
                                    if (nv == 0) nb[nl2++] = '0';
                                    while (nv > 0 && nl2 < 7) { nb[nl2++] = (char)('0' + nv % 10); nv /= 10; }
                                    char ix[12]; int il = 0; ix[il++] = '[';
                                    for (int z = 0; z < nl2; z++) ix[il++] = nb[nl2 - 1 - z];
                                    ix[il++] = ']'; ix[il] = '\0';
                                    unsigned df = be;
                                    while (df < ent_e && (in[df] == ' ' || in[df] == '\t')) df++;
                                    if (df < ent_e && in[df] == '=') {
                                        XS("("); XS(ids); XS(ix); XS("===undefined?(");
                                        unsigned sub2 = 0;
                                        if (!xform_span(in + df + 1, ent_e - (df + 1), out + o, cap - o, &sub2, tdepth)) return 0;
                                        o += sub2;
                                        XS("):"); XS(ids); XS(ix); XE(')');
                                    } else {
                                        XS(ids); XS(ix);
                                    }
                                }
                                idx++;
                            }
                        }
                        dq = ee;
                        if (dq < len && in[dq] == ',') {
                            unsigned nx = dq + 1;
                            while (nx < len && (in[nx] == ' ' || in[nx] == '\t' || in[nx] == '\r' || in[nx] == '\n')) nx++;
                            if (nx < len && (in[nx] == '{' || in[nx] == '[')) { dq++; continue; }
                            unsigned se2 = dq + 1, sd = 0;
                            while (se2 < len) {
                                char ec = in[se2];
                                if (ec == '"' || ec == '\'' || ec == '`') {
                                    char qq = ec; se2++;
                                    while (se2 < len) {
                                        if (in[se2] == '\\' && se2 + 1 < len) { se2 += 2; continue; }
                                        if (in[se2] == qq) { se2++; break; }
                                        se2++;
                                    }
                                    continue;
                                }
                                if (ec == '(' || ec == '[' || ec == '{') sd++;
                                else if (ec == ')' || ec == ']' || ec == '}') { if (sd > 0) sd--; else break; }
                                else if (ec == ';' && sd == 0) break;
                                se2++;
                            }
                            XE(',');
                            unsigned sub3 = 0;
                            if (!xform_span(in + dq + 1, se2 - (dq + 1), out + o, cap - o, &sub3, tdepth)) return 0;
                            o += sub3;
                            dq = se2;
                            break;
                        }
                        if (dq < len && in[dq] == ';') { XE(';'); dq++; }
                        break;
                    }
    if (dfail) return 0;
    *outlen = o;
    *next = dq;
    return 1;
#undef XE
#undef XS
}

static int xform_span(const char *in, unsigned len, char *out, unsigned cap,
                      unsigned *outlen, int tdepth)
{
    unsigned o = 0, i = 0;
    int depth = 0, can_regex = 1;
    int async_pending = 0, want_body = 0, nfor = 0, ndecl = 0;
    struct xf_frame fr[48];
    int nfr = 0;
#define XE(c) do { if (o + 1 >= cap) return 0; out[o++] = (c); } while (0)
#define XS(s) do { const char *_s = (s); while (*_s) { if (o + 1 >= cap) return 0; out[o++] = *_s++; } } while (0)
#define XF_CLOSE_EXPR(min_depth) do { \
        while (nfr > 0 && fr[nfr - 1].kind == 1 && fr[nfr - 1].depth >= (min_depth)) { \
            nfr--; \
            XS(";}).bind(this)"); \
        } \
    } while (0)
    while (i < len) {
        unsigned char uc = (unsigned char)in[i];
        if (uc >= 0x80 || uc == 0) {
            if (uc == 0) { XE(' '); i++; continue; }
            int ul = utf8_seq_len(in, len, i);
            if (ul > 0) {
                for (int k = 0; k < ul; k++) XE(in[i + (unsigned)k]);
                i += (unsigned)ul;
            } else { XE('?'); i++; }
            can_regex = 0;
            continue;
        }
        char c = in[i];
        if (c == '"' || c == '\'') {
            char q = c;
            XE(c); i++;
            while (i < len) {
                char d = in[i];
                XE(d); i++;
                if (d == '\\' && i < len) { XE(in[i]); i++; continue; }
                if (d == q) break;
            }
            can_regex = 0;
            continue;
        }
        if (c == '`') {
            if (!xf_emit_template(in, len, &i, out, cap, &o, tdepth)) return 0;
            can_regex = 0;
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '/') {
            while (i < len && in[i] != '\n') XE(in[i++]);
            continue;
        }
        if (c == '/' && i + 1 < len && in[i + 1] == '*') {
            XE(in[i++]); XE(in[i++]);
            while (i < len) {
                char d = in[i++];
                XE(d);
                if (d == '*' && i < len && in[i] == '/') { XE(in[i++]); break; }
            }
            continue;
        }
        if (c == '/' && can_regex) {
            XE(in[i++]);
            int cls = 0;
            while (i < len) {
                char d = in[i];
                if (d == '\\' && i + 1 < len) { XE(in[i++]); XE(in[i++]); continue; }
                if (d == '[') cls = 1;
                else if (d == ']') cls = 0;
                else if (d == '/' && !cls) { XE(in[i++]); break; }
                else if (d == '\n') break;
                XE(in[i++]);
            }
            while (i < len && xf_ident_ch(in[i])) XE(in[i++]);
            can_regex = 0;
            continue;
        }
        if (xf_ident_start(c)) {
            unsigned st = i;
            while (i < len && xf_ident_ch(in[i])) i++;
            unsigned wl = i - st;
            const char *w = in + st;
            if (xf_word_eq(w, wl, "class")) {
                unsigned pv = st;
                while (pv > 0 && (in[pv - 1] == ' ' || in[pv - 1] == '\t')) pv--;
                int after_dot = (pv > 0 && in[pv - 1] == '.');
                if (!after_dot) {
                    unsigned j = i;
                    if (xf_emit_class(in, len, &j, out, cap, &o, tdepth)) {
                        i = j;
                        can_regex = 0;
                        continue;
                    }
                }
            }
            if (xf_word_eq(w, wl, "for")) {
                unsigned k = i;
                while (k < len && (in[k] == ' ' || in[k] == '\t' || in[k] == '\r' || in[k] == '\n')) {
                    if (in[k] == '\n') XE('\n');
                    k++;
                }
                if (k < len && in[k] == '(') {
                    unsigned pc = 0;
                    if (xf_find_match(in, len, k, '(', ')', &pc)) {
                        unsigned q = k + 1;
                        while (q < pc && (in[q] == ' ' || in[q] == '\t' || in[q] == '\r' || in[q] == '\n')) q++;
                        if (q + 5 < pc && xf_word_eq(in + q, 5, "await") &&
                            (in[q + 5] == ' ' || in[q + 5] == '\t')) {
                            q += 5;
                            while (q < pc && (in[q] == ' ' || in[q] == '\t')) q++;
                        }
                        int decl = 0;
                        if (q + 3 < pc && xf_word_eq(in + q, 3, "var") && !xf_ident_ch(in[q + 3])) { decl = 1; q += 3; }
                        else if (q + 3 < pc && xf_word_eq(in + q, 3, "let") && !xf_ident_ch(in[q + 3])) { decl = 1; q += 3; }
                        else if (q + 5 < pc && xf_word_eq(in + q, 5, "const") && !xf_ident_ch(in[q + 5])) { decl = 1; q += 5; }
                        if (decl) {
                            while (q < pc && (in[q] == ' ' || in[q] == '\t')) q++;
                            unsigned vs = q;
                            int is_pat = 0;
                            if (q < pc && (in[q] == '{' || in[q] == '[')) {
                                unsigned pcl = 0;
                                if (xf_find_match(in, len, q, in[q], in[q] == '{' ? '}' : ']', &pcl) && pcl < pc) {
                                    q = pcl + 1;
                                    is_pat = 1;
                                }
                            } else if (q < pc && xf_ident_start(in[q])) {
                                while (q < pc && xf_ident_ch(in[q])) q++;
                            }
                            unsigned vl = q - vs;
                            unsigned r2 = q;
                            while (r2 < pc && (in[r2] == ' ' || in[r2] == '\t' || in[r2] == '\r' || in[r2] == '\n')) r2++;
                            int is_of = (vl > 0 && vl < 40 && r2 + 2 <= pc &&
                                         in[r2] == 'o' && in[r2 + 1] == 'f' &&
                                         (r2 + 2 == pc || !xf_ident_ch(in[r2 + 2])));
                            unsigned es = r2 + 2;
                            while (es < pc && (in[es] == ' ' || in[es] == '\t' || in[es] == '\r' || in[es] == '\n')) es++;
                            unsigned ee = pc;
                            while (ee > es && (in[ee - 1] == ' ' || in[ee - 1] == '\t' || in[ee - 1] == '\r' || in[ee - 1] == '\n')) ee--;
                            unsigned b = pc + 1;
                            while (b < len && (in[b] == ' ' || in[b] == '\t' || in[b] == '\r' || in[b] == '\n')) b++;
                            if (is_of && ee > es && b < len) {
                                int brace_body = (in[b] == '{');
                                char idb[12]; int idl = 0; int idv = nfor++;
                                if (idv == 0) idb[idl++] = '0';
                                while (idv > 0 && idl < 11) { idb[idl++] = (char)('0' + idv % 10); idv /= 10; }
                                char ids[12]; for (int z = 0; z < idl; z++) ids[z] = idb[idl - 1 - z];
                                ids[idl] = '\0';
                                XS("for(var __wc_a"); XS(ids); XS("=(");
                                unsigned sub = 0;
                                if (!xform_span(in + es, ee - es, out + o, cap - o, &sub, tdepth)) return 0;
                                o += sub;
                                XS("),__wc_i"); XS(ids); XS("=0;__wc_i"); XS(ids);
                                XS("<__wc_a"); XS(ids); XS(".length;__wc_i"); XS(ids); XS("++){var ");
                                if (is_pat) {
                                    char pv[24]; int pvl = 0;
                                    pv[pvl++] = '_'; pv[pvl++] = '_'; pv[pvl++] = 'w'; pv[pvl++] = 'c'; pv[pvl++] = '_'; pv[pvl++] = 'v';
                                    for (int z = 0; z < idl; z++) pv[pvl++] = ids[z];
                                    pv[pvl] = '\0';
                                    XS(pv);
                                    XS("=__wc_a"); XS(ids); XS("[__wc_i"); XS(ids); XS("];");
                                    char pb[512]; unsigned pbl = 0;
                                    if (!xf_pattern_bind(in + vs, vl, pv, pb, sizeof pb, &pbl)) return 0;
                                    for (unsigned z = 0; z < pbl; z++) XE(pb[z]);
                                } else {
                                    for (unsigned z = 0; z < vl; z++) XE(in[vs + z]);
                                    XS("=__wc_a"); XS(ids); XS("[__wc_i"); XS(ids); XS("];");
                                }
                                if (brace_body) {
                                    XE('{');
                                    depth += 2;
                                    if (nfr >= 48) return 0;
                                    fr[nfr].kind = 4; fr[nfr].depth = depth; nfr++;
                                    i = b + 1;
                                } else {
                                    XE('{');
                                    depth += 2;
                                    if (nfr >= 48) return 0;
                                    fr[nfr].kind = 5; fr[nfr].depth = depth; nfr++;
                                    i = b;
                                }
                                can_regex = 1;
                                continue;
                            }
                        }
                    }
                }
            }
            if (xf_word_eq(w, wl, "async")) {
                unsigned k = i;
                while (k < len && (in[k] == ' ' || in[k] == '\t' || in[k] == '\r' || in[k] == '\n')) k++;
                if (k + 8 <= len && xf_word_eq(in + k, 8, "function") &&
                    (k + 8 >= len || !xf_ident_ch(in[k + 8]))) {
                    for (; i < k; i++) XE(in[i]);
                    async_pending = 1;
                    can_regex = 1;
                    continue;
                }
                if (k < len && xf_ident_start(in[k])) {
                    unsigned k2 = k;
                    while (k2 < len && xf_ident_ch(in[k2])) k2++;
                    unsigned k3 = k2;
                    while (k3 < len && (in[k3] == ' ' || in[k3] == '\t' || in[k3] == '\r' || in[k3] == '\n')) k3++;
                    if (k3 + 1 < len && in[k3] == '=' && in[k3 + 1] == '>') {
                        for (unsigned z = i; z < k; z++) if (in[z] == '\n') XE('\n');
                        i = k;
                        continue;
                    }
                }
                if (k < len && in[k] == '(') {
                    unsigned apc = 0, aafter = 0;
                    if (xf_arrow_after_paren(in, len, k, &apc, &aafter)) {
                        for (unsigned z = i; z < k; z++) if (in[z] == '\n') XE('\n');
                        i = k;
                        continue;
                    }
                }
                for (unsigned k2 = 0; k2 < wl; k2++) XE(w[k2]);
                can_regex = 1;
                continue;
            }
            if (xf_word_eq(w, wl, "let") || xf_word_eq(w, wl, "const") ||
                xf_word_eq(w, wl, "var")) {
                unsigned dk = i;
                while (dk < len && (in[dk] == ' ' || in[dk] == '\t')) dk++;
                if (dk < len && (in[dk] == '{' || in[dk] == '[')) {
                    /* ES2015 destructuring declaration -> ES5 assignments. */
                    unsigned dnext = dk;
                    if (!xf_emit_decl_pattern(in, len, dk, out, cap, &o, tdepth,
                                              &ndecl, 1, &dnext)) return 0;
                    i = dnext;
                    can_regex = 1;
                    continue;
                }
                if (dk < len && xf_ident_start(in[dk])) {
                    unsigned pat = 0;
                    if (xf_decl_mixed_pattern(in, len, dk, &pat)) {
                        XS("var ");
                        unsigned cur = dk;
                        while (cur < pat) {
                            unsigned e = cur;
                            int dep = 0;
                            while (e < len) {
                                char ec = in[e];
                                if (ec == '"' || ec == '\'' || ec == '`') {
                                    char q = ec; e++;
                                    while (e < len) {
                                        if (in[e] == '\\' && e + 1 < len) { e += 2; continue; }
                                        if (in[e] == q) { e++; break; }
                                        e++;
                                    }
                                    continue;
                                }
                                if (ec == '(' || ec == '[' || ec == '{') dep++;
                                else if (ec == ')' || ec == ']' || ec == '}') { if (dep > 0) dep--; else break; }
                                else if (dep == 0 && (ec == ',' || ec == ';' || ec == '\n')) break;
                                e++;
                            }
                            if (e > cur) {
                                unsigned sub = 0;
                                if (!xform_span(in + cur, e - cur, out + o, cap - o, &sub, tdepth)) return 0;
                                o += sub;
                            }
                            if (e < len && in[e] == ',') {
                                cur = e + 1;
                                while (cur < len && (in[cur] == ' ' || in[cur] == '\t' ||
                                                     in[cur] == '\r' || in[cur] == '\n')) cur++;
                                if (cur < pat) XE(',');
                            } else break;
                        }
                        unsigned dnext = pat;
                        if (!xf_emit_decl_pattern(in, len, pat, out, cap, &o, tdepth,
                                                  &ndecl, 0, &dnext)) return 0;
                        i = dnext;
                        can_regex = 1;
                        continue;
                    }
                }
            }
            if (xf_word_eq(w, wl, "let") || xf_word_eq(w, wl, "const")) {
                unsigned k = i;
                while (k < len && (in[k] == ' ' || in[k] == '\t')) k++;
                int prev_dot = 0;
                for (unsigned p = st; p > 0; ) {
                    char pc = in[p - 1];
                    if (pc == ' ' || pc == '\t' || pc == '\r' || pc == '\n') { p--; continue; }
                    prev_dot = (pc == '.');
                    break;
                }
                if (!prev_dot && k < len && (xf_ident_start(in[k]) || in[k] == '[' || in[k] == '{')) {
                    XS("var");
                    can_regex = 1;
                    continue;
                }
            }
            if (xf_word_eq(w, wl, "function") && async_pending) {
                want_body = 1;
                async_pending = 0;
            }
            if (xf_word_eq(w, wl, "await")) {
                XS("__wc_await(");
                unsigned j = i;
                while (j < len && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) j++;
                int ad = 0;
                while (j < len) {
                    char d = in[j];
                    if (d == '"' || d == '\'' || d == '`') {
                        char q = d; j++;
                        while (j < len) {
                            if (in[j] == '\\' && j + 1 < len) { j += 2; continue; }
                            if (in[j] == q) { j++; break; }
                            j++;
                        }
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{') ad++;
                    else if (d == ')' || d == ']' || d == '}') {
                        if (ad == 0) break;
                        ad--;
                    } else if (ad == 0 && (d == ';' || d == ',' || d == '\n')) break;
                    j++;
                }
                unsigned ae = j;
                while (ae > i && (in[ae - 1] == ' ' || in[ae - 1] == '\t' || in[ae - 1] == '\r')) ae--;
                unsigned sub = 0;
                if (!xform_span(in + i, ae - i, out + o, cap - o, &sub, tdepth)) return 0;
                o += sub;
                i = ae;
                XE(')');
                can_regex = 0;
                continue;
            }
            /* single identifier parameter arrow: x => ... */
            if (!xf_kw_before_regex(w, wl) && !xf_word_eq(w, wl, "function") &&
                !xf_word_eq(w, wl, "this") && !xf_word_eq(w, wl, "new") &&
                !xf_word_eq(w, wl, "typeof") && !xf_word_eq(w, wl, "delete") &&
                !xf_word_eq(w, wl, "void") && !xf_word_eq(w, wl, "return") &&
                !xf_word_eq(w, wl, "let") && !xf_word_eq(w, wl, "const") &&
                !xf_word_eq(w, wl, "var") && !xf_word_eq(w, wl, "else") &&
                !xf_word_eq(w, wl, "throw") && !xf_word_eq(w, wl, "case") &&
                !xf_word_eq(w, wl, "default") && !xf_word_eq(w, wl, "await") &&
                !xf_word_eq(w, wl, "async")) {
                unsigned k = i;
                while (k < len && (in[k] == ' ' || in[k] == '\t' || in[k] == '\r' || in[k] == '\n')) k++;
                if (k + 1 < len && in[k] == '=' && in[k + 1] == '>' && wl < 32) {
                    unsigned j = k + 2;
                    for (unsigned z = i; z < j; z++) if (in[z] == '\n') XE('\n');
                    while (j < len && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) {
                        if (in[j] == '\n') XE('\n');
                        j++;
                    }
                    XS("(function(");
                    for (unsigned z = 0; z < wl; z++) XE(w[z]);
                    XE(')');
                    if (nfr >= 48) return 0;
                    if (j < len && in[j] == '{') {
                        XE('{');
                        depth++;
                        fr[nfr].kind = 2; fr[nfr].depth = depth; nfr++;
                        i = j + 1;
                    } else {
                        XE('{');
                        XS("return ");
                        fr[nfr].kind = 1; fr[nfr].depth = depth; nfr++;
                        i = j;
                    }
                    can_regex = 1;
                    continue;
                }
            }
            /* plain call with a single spread argument: f(...a) -> f.apply(null, a) */
            if (!xf_kw_before_regex(w, wl)) {
                unsigned pv2 = st;
                while (pv2 > 0 && (in[pv2 - 1] == ' ' || in[pv2 - 1] == '\t')) pv2--;
                int prev_dot2 = (pv2 > 0 && in[pv2 - 1] == '.');
                unsigned k2 = i;
                while (k2 < len && (in[k2] == ' ' || in[k2] == '\t')) k2++;
                if (!prev_dot2 && k2 < len && in[k2] == '(' && k2 + 4 < len &&
                    in[k2 + 1] == '.' && in[k2 + 2] == '.' && in[k2 + 3] == '.') {
                    unsigned pc2 = 0;
                    if (xf_find_match(in, len, k2, '(', ')', &pc2) && pc2 > k2 + 4) {
                        int cma = 0, dd2 = 0;
                        for (unsigned z = k2 + 4; z < pc2; z++) {
                            char zc = in[z];
                            if (zc == '(' || zc == '[' || zc == '{') dd2++;
                            else if (zc == ')' || zc == ']' || zc == '}') dd2--;
                            else if (zc == ',' && dd2 == 0) { cma = 1; break; }
                        }
                        if (!cma) {
                            for (unsigned k = 0; k < wl; k++) XE(w[k]);
                            XS(".apply(null,");
                            unsigned sub4 = 0;
                            if (!xform_span(in + k2 + 4, pc2 - (k2 + 4), out + o, cap - o, &sub4, tdepth)) return 0;
                            o += sub4;
                            XE(')');
                            i = pc2 + 1;
                            can_regex = 0;
                            continue;
                        }
                    }
                }
            }
            for (unsigned k = 0; k < wl; k++) XE(w[k]);
            can_regex = xf_kw_before_regex(w, wl) ? 1 : 0;
            continue;
        }
        if (c == '(') {
            unsigned apc = 0, after = 0;
            if (xf_arrow_after_paren(in, len, i, &apc, &after)) {
                char inject[1024]; unsigned inject_len = 0;
                XS("(function(");
                if (!xf_emit_params(in, i + 1, apc - (i + 1), out, cap, &o,
                                    inject, sizeof inject, &inject_len)) return 0;
                XE(')');
                unsigned j = after;
                for (unsigned z = i; z < j; z++) if (in[z] == '\n') XE('\n');
                while (j < len && (in[j] == ' ' || in[j] == '\t' || in[j] == '\r' || in[j] == '\n')) {
                    if (in[j] == '\n') XE('\n');
                    j++;
                }
                if (nfr >= 48) return 0;
                if (j < len && in[j] == '{') {
                    XE('{');
                    depth++;
                    for (unsigned z = 0; z < inject_len; z++) XE(inject[z]);
                    fr[nfr].kind = 2; fr[nfr].depth = depth; nfr++;
                    i = j + 1;
                } else {
                    XE('{');
                    for (unsigned z = 0; z < inject_len; z++) XE(inject[z]);
                    XS("return ");
                    fr[nfr].kind = 1; fr[nfr].depth = depth; nfr++;
                    i = j;
                }
                can_regex = 1;
                continue;
            }
            XE(c);
            depth++;
            can_regex = 1;
            i++;
            continue;
        }
        if (c == '[') {
            /* [...expr] (array spread) -> Array.prototype.slice.call(expr) */
            if (i + 3 < len && in[i + 1] == '.' && in[i + 2] == '.' && in[i + 3] == '.') {
                unsigned pc = 0;
                if (xf_find_match(in, len, i, '[', ']', &pc) && pc > i + 4) {
                    int comma = 0, dd = 0;
                    for (unsigned z = i + 4; z < pc; z++) {
                        char zc = in[z];
                        if (zc == '(' || zc == '[' || zc == '{') dd++;
                        else if (zc == ')' || zc == ']' || zc == '}') dd--;
                        else if (zc == ',' && dd == 0) { comma = 1; break; }
                    }
                    if (!comma) {
                        XS("Array.prototype.slice.call(");
                        unsigned sub = 0;
                        if (!xform_span(in + i + 4, pc - (i + 4), out + o, cap - o, &sub, tdepth)) return 0;
                        o += sub;
                        XE(')');
                        i = pc + 1;
                        can_regex = 0;
                        continue;
                    }
                }
            }
            XE(c); depth++; can_regex = 1; i++; continue;
        }
        if (c == ')' || c == ']') {
            if (c == ')') XF_CLOSE_EXPR(depth);
            XE(c);
            if (depth > 0) depth--;
            can_regex = 0;
            i++;
            continue;
        }
        if (c == '{') {
            XE(c);
            if (want_body) {
                want_body = 0;
                const char *pre = "var __wc_this=this,__wc_args=arguments;return Promise.resolve().then(function(){return (function(){";
                for (const char *q = pre; *q; q++) XE(*q);
                depth++;
                if (nfr >= 48) return 0;
                fr[nfr].kind = 3; fr[nfr].depth = depth; nfr++;
                i++;
                can_regex = 1;
                continue;
            }
            depth++;
            can_regex = 1;
            i++;
            continue;
        }
        if (c == '}') {
            XF_CLOSE_EXPR(depth);
            while (nfr > 0 && fr[nfr - 1].kind == 5 && fr[nfr - 1].depth == depth) {
                nfr--;
                XE(';'); XE('}'); XE('}');
                depth -= 2;
            }
            if (nfr > 0 && fr[nfr - 1].kind == 4 && fr[nfr - 1].depth == depth) {
                nfr--;
                XE('}'); XE('}');
                depth -= 2;
                i++;
                can_regex = 0;
                continue;
            }
            if (nfr > 0 && fr[nfr - 1].depth == depth &&
                (fr[nfr - 1].kind == 2 || fr[nfr - 1].kind == 3)) {
                int kind = fr[nfr - 1].kind;
                nfr--;
                if (kind == 2) {
                    XE('}');
                    XS(").bind(this)");
                } else {
                    const char *post = "}).apply(__wc_this,__wc_args);});}";
                    for (const char *q = post; *q; q++) XE(*q);
                }
                if (depth > 0) depth--;
                can_regex = 0;
                i++;
                continue;
            }
            XE(c);
            if (depth > 0) depth--;
            can_regex = 0;
            i++;
            continue;
        }
        if (c == ',' || c == ';') {
            XF_CLOSE_EXPR(depth);
            if (c == ';' && nfr > 0 && fr[nfr - 1].kind == 5 && fr[nfr - 1].depth == depth) {
                XE(';');
                while (nfr > 0 && fr[nfr - 1].kind == 5 && fr[nfr - 1].depth == depth) {
                    nfr--;
                    XE('}'); XE('}');
                    depth -= 2;
                }
                i++;
                can_regex = 1;
                continue;
            }
            if (c == ',') {
                /* Duktape rejects a trailing comma in calls; drop it when it
                 * is not an elision in an array literal (previous not ','). */
                unsigned nx = i + 1;
                while (nx < len && (in[nx] == ' ' || in[nx] == '\t' || in[nx] == '\r' || in[nx] == '\n')) nx++;
                unsigned pv = i;
                while (pv > 0 && (in[pv - 1] == ' ' || in[pv - 1] == '\t' || in[pv - 1] == '\r' || in[pv - 1] == '\n')) pv--;
                if (nx < len && (in[nx] == ')' || in[nx] == ']') && (pv == 0 || in[pv - 1] != ',')) {
                    i++;
                    continue;
                }
            }
            XE(c);
            can_regex = 1;
            i++;
            continue;
        }
        if (c == '\n') {
            if (nfr > 0 && fr[nfr - 1].kind == 1 && fr[nfr - 1].depth == depth) {
                unsigned nx = i + 1;
                while (nx < len && (in[nx] == ' ' || in[nx] == '\t' || in[nx] == '\r')) nx++;
                char nxc = nx < len ? in[nx] : '\0';
                int cont = (nxc == '.' || nxc == '?' || nxc == ':' || nxc == '+' ||
                            nxc == '-' || nxc == '*' || nxc == '/' || nxc == '%' ||
                            nxc == '&' || nxc == '|' || nxc == '^' || nxc == '=' ||
                            nxc == '<' || nxc == '>');
                unsigned pv = i;
                while (pv > 0 && (in[pv - 1] == ' ' || in[pv - 1] == '\t' || in[pv - 1] == '\r')) pv--;
                char pvc = pv > 0 ? in[pv - 1] : '\0';
                int prev_cont = (pvc == '+' || pvc == '-' || pvc == '*' || pvc == '/' ||
                                 pvc == '%' || pvc == '&' || pvc == '|' || pvc == '^' ||
                                 pvc == '=' || pvc == '<' || pvc == '>' || pvc == ',' ||
                                 pvc == '?' || pvc == ':' || pvc == '(' || pvc == '[');
                if (!cont && !prev_cont && nxc != ')' && nxc != ']' && nxc != '}' &&
                    nxc != ';' && nxc != ',' && nxc != '\0') {
                    XF_CLOSE_EXPR(depth);
                }
            }
            XE('\n');
            i++;
            continue;
        }
        if (c == '?' && i + 1 < len && in[i + 1] == '?') { XS("||"); i += 2; can_regex = 1; continue; }
        if (c == '?' && i + 1 < len && in[i + 1] == '.') {
            if (i + 2 < len && (in[i + 2] == '[' || in[i + 2] == '(')) i += 2;
            else i += 1;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') { XE(c); i++; continue; }
        if (c == '+' && i + 1 < len && in[i + 1] == '+') { XE(c); XE(in[i + 1]); i += 2; can_regex = 0; continue; }
        if (c == '-' && i + 1 < len && in[i + 1] == '-') { XE(c); XE(in[i + 1]); i += 2; can_regex = 0; continue; }
        if (c == '.') {
            XE(c); i++;
            if (i < len && xf_ident_start(in[i])) {
                unsigned st2 = i;
                while (i < len && xf_ident_ch(in[i])) i++;
                for (unsigned k = 0; k < i - st2; k++) XE(in[st2 + k]);
                can_regex = 0;
                continue;
            }
            can_regex = 0;
            continue;
        }
        can_regex = (c == '/' || c == '=' || c == '+' || c == '-' || c == '*' ||
                     c == '%' || c == '&' || c == '|' || c == '^' || c == '?' ||
                     c == ':' || c == ',') ? 1 : 0;
        XE(c);
        i++;
    }
    while (nfr > 0 && fr[nfr - 1].kind == 5) {
        nfr--;
        XE(';'); XE('}'); XE('}');
        if (depth >= 2) depth -= 2;
    }
    XF_CLOSE_EXPR(0);
    out[o] = '\0';
    *outlen = o;
    return 1;
#undef XF_CLOSE_EXPR
#undef XE
#undef XS
}

static int xform_async(const char *in, unsigned len, char *out, unsigned cap,
                       unsigned *outlen)
{
    unsigned i = 0;
    if (len >= 3 && (unsigned char)in[0] == 0xEF && (unsigned char)in[1] == 0xBB &&
        (unsigned char)in[2] == 0xBF)
        i = 3;                          /* strip UTF-8 BOM */
    return xform_span(in + i, len - i, out, cap, outlen, 0);
}
