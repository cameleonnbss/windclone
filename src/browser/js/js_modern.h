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

static int xform_span(const char *in, unsigned len, char *out, unsigned cap,
                      unsigned *outlen, int tdepth)
{
    unsigned o = 0, i = 0;
    int depth = 0, can_regex = 1;
    int async_pending = 0, want_body = 0;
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
                    struct xf_params pp;
                    unsigned after = 0;
                    if (xf_parse_arrow(in, len, k, &pp, &after)) {
                        for (unsigned z = i; z < k; z++) if (in[z] == '\n') XE('\n');
                        i = k;
                        continue;
                    }
                }
                for (unsigned k2 = 0; k2 < wl; k2++) XE(w[k2]);
                can_regex = 1;
                continue;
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
            for (unsigned k = 0; k < wl; k++) XE(w[k]);
            can_regex = xf_kw_before_regex(w, wl) ? 1 : 0;
            continue;
        }
        if (c == '(') {
            struct xf_params pp;
            unsigned after = 0;
            if (xf_parse_arrow(in, len, i, &pp, &after)) {
                XS("(function(");
                for (int z = 0; z < pp.n; z++) {
                    if (z) XE(',');
                    for (const char *nm = pp.name[z]; *nm; nm++) XE(*nm);
                }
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
                    for (int z = 0; z < pp.n; z++) {
                        if (!pp.def[z][0]) continue;
                        XS("if("); for (const char *nm = pp.name[z]; *nm; nm++) XE(*nm);
                        XS("===undefined)"); for (const char *nm = pp.name[z]; *nm; nm++) XE(*nm);
                        XS("=("); for (const char *df = pp.def[z]; *df; df++) XE(*df); XS(");");
                    }
                    fr[nfr].kind = 2; fr[nfr].depth = depth; nfr++;
                    i = j + 1;
                } else {
                    XE('{');
                    for (int z = 0; z < pp.n; z++) {
                        if (!pp.def[z][0]) continue;
                        XS("if("); for (const char *nm = pp.name[z]; *nm; nm++) XE(*nm);
                        XS("===undefined)"); for (const char *nm = pp.name[z]; *nm; nm++) XE(*nm);
                        XS("=("); for (const char *df = pp.def[z]; *df; df++) XE(*df); XS(");");
                    }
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
        if (c == '[') { XE(c); depth++; can_regex = 1; i++; continue; }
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
