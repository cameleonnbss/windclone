/* WindClone — JavaScript in the browser.
 *
 * Duktape (vendored, MIT) runs the page's <script> tags with a small DOM:
 * getElementById, querySelector, createElement/appendChild, textContent,
 * innerHTML, document.write, console.log, window.alert, timers, XMLHttpRequest
 * / fetch on the same origin, JSON (Duktape built-in) and localStorage.
 * A throwing script is reported and the next one still runs; the page is
 * rendered even when every script fails. Mutated nodes are serialized back so
 * the text surface shows what the script changed.
 *
 * SPDX-License-Identifier: MIT
 */
#include "browser_js.h"
#include "duk_port.h"
#include "wcuser.h"
#include "duktape.h"

#define JS_NODE_MAX      1024
#define JS_TAG_MAX       16
#define JS_ID_MAX        40
#define JS_CLS_MAX       96
#define JS_ATTR_MAX      200
#define JS_TEXT_MAX      768
#define JS_SCRIPT_MAX    48
#define JS_SCRIPT_POOL   262144
#define JS_NET_MAX       65536
#define JS_SER_MAX       65536
#define JS_STACK_MAX     64
#define JS_TIMEOUT_TICKS 300
#define JS_PAGE_TICKS    1200

enum { JS_DOC = 9, JS_ELEM = 1, JS_TEXT = 3 };

struct js_node {
    unsigned char type;
    char tag[JS_TAG_MAX];
    char id[JS_ID_MAX];
    char cls[JS_CLS_MAX];
    char attrs[JS_ATTR_MAX];
    char text[JS_TEXT_MAX];
    int parent, first, last, next, prev;
};

struct js_script {
    unsigned off;
    unsigned len;
    char src[128];
    int too_big;
};

/* DOM, script pool and network buffer live in BSS: no malloc and no heap
 * fragmentation outside Duktape's own fixed 4 MiB arena (duk_port.c). */
static struct js_node nodes[JS_NODE_MAX];
static int node_count;
static int body_id = -1, head_id = -1, html_id = -1, title_id = -1;

static char script_pool[JS_SCRIPT_POOL];
static unsigned script_pool_len;
static struct js_script scripts[JS_SCRIPT_MAX];
static int script_count;

static char netbuf[JS_NET_MAX];
static char ser_tmp[JS_SER_MAX];
static char *ser_out;
static unsigned ser_cap, ser_len;
static int dom_dirty;
static const char *base_url = "";
static duk_context *g_ctx;

/* localStorage backing store (in process memory, reused across pages). */
#define JS_LS_MAX 32
static char ls_keys[JS_LS_MAX][64];
static char ls_vals[JS_LS_MAX][192];
static int ls_count;

static void jzero(void *p, unsigned long n)
{
    unsigned char *b = (unsigned char *)p;
    while (n--)
        *b++ = 0;
}

static unsigned long jlen(const char *s)
{
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

static void jcopy(char *dst, unsigned long cap, const char *src)
{
    unsigned long i = 0;
    if (cap == 0)
        return;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void jcopy_n(char *dst, unsigned long cap, const char *src,
                    unsigned long n)
{
    unsigned long i = 0;
    if (cap == 0)
        return;
    while (i < n && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int jseq_ci_n(const char *a, const char *b, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return 1;
}

static int jseq_ci(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b) {
        unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* --- DOM storage -------------------------------------------------------- */

static int new_node(int type, const char *tag)
{
    if (node_count >= JS_NODE_MAX)
        return -1;
    int id = node_count++;
    struct js_node *n = &nodes[id];
    jzero(n, sizeof *n);
    n->type = (unsigned char)type;
    n->parent = n->first = n->last = n->next = n->prev = -1;
    if (tag)
        jcopy(n->tag, sizeof n->tag, tag);
    return id;
}

static void detach_node(int id)
{
    struct js_node *n = &nodes[id];
    if (n->parent < 0)
        return;
    struct js_node *p = &nodes[n->parent];
    if (n->prev >= 0)
        nodes[n->prev].next = n->next;
    else
        p->first = n->next;
    if (n->next >= 0)
        nodes[n->next].prev = n->prev;
    else
        p->last = n->prev;
    n->parent = n->first = n->last = n->next = n->prev = -1;
}

static void clear_children(int id)
{
    if (id < 0 || id >= node_count)
        return;
    int c = nodes[id].first;
    while (c >= 0) {
        int nx = nodes[c].next;
        nodes[c].parent = nodes[c].first = nodes[c].last = -1;
        nodes[c].next = nodes[c].prev = -1;
        c = nx;
    }
    nodes[id].first = nodes[id].last = -1;
}

static void append_child_node(int parent, int child)
{
    if (parent < 0 || child < 0 || parent >= node_count || child >= node_count)
        return;
    if (child == parent)
        return;
    /* avoid cycles: child must not be an ancestor of parent */
    for (int p = parent; p >= 0; p = nodes[p].parent)
        if (p == child)
            return;
    detach_node(child);
    struct js_node *p = &nodes[parent];
    struct js_node *c = &nodes[child];
    c->parent = parent;
    c->next = -1;
    c->prev = p->last;
    if (p->last >= 0)
        nodes[p->last].next = child;
    else
        p->first = child;
    p->last = child;
}

static int find_tag(int root, const char *tag)
{
    if (root < 0)
        return -1;
    struct js_node *n = &nodes[root];
    if (n->type == JS_ELEM && jseq_ci(n->tag, tag))
        return root;
    for (int c = n->first; c >= 0; c = nodes[c].next) {
        int r = find_tag(c, tag);
        if (r >= 0)
            return r;
    }
    return -1;
}

static void collect_text(int id, char *out, unsigned long cap, unsigned long *len)
{
    if (id < 0 || id >= node_count)
        return;
    struct js_node *n = &nodes[id];
    if (n->type == JS_TEXT) {
        unsigned long l = jlen(n->text);
        for (unsigned long i = 0; i < l && *len + 1 < cap; i++)
            out[(*len)++] = n->text[i];
        return;
    }
    for (int c = n->first; c >= 0; c = nodes[c].next)
        collect_text(c, out, cap, len);
}

static void set_text_content(int id, const char *s, unsigned long slen)
{
    if (id < 0 || id >= node_count)
        return;
    clear_children(id);
    if (slen == 0)
        return;
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    unsigned long copy = slen < JS_TEXT_MAX - 1 ? slen : JS_TEXT_MAX - 1;
    jcopy_n(nodes[t].text, sizeof nodes[t].text, s, copy);
    append_child_node(id, t);
}

/* --- HTML fragment parser ---------------------------------------------- */

static int hex_digit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int jeq_n(const char *a, const char *b, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static unsigned long named_entity(const char *e, unsigned long l)
{
    static const struct { const char *name; unsigned long cp; } tab[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
        {"nbsp", 0xA0},
        {"eacute", 0xE9}, {"egrave", 0xE8}, {"ecirc", 0xEA}, {"euml", 0xEB},
        {"Eacute", 0xC9}, {"Egrave", 0xC8}, {"Ecirc", 0xCA}, {"Euml", 0xCB},
        {"agrave", 0xE0}, {"aacute", 0xE1}, {"acirc", 0xE2}, {"auml", 0xE4},
        {"atilde", 0xE3}, {"aring", 0xE5}, {"Agrave", 0xC0}, {"Aacute", 0xC1},
        {"Acirc", 0xC2}, {"Auml", 0xC4}, {"Atilde", 0xC3}, {"Aring", 0xC5},
        {"ccedil", 0xE7}, {"Ccedil", 0xC7},
        {"igrave", 0xEC}, {"iacute", 0xED}, {"icirc", 0xEE}, {"iuml", 0xEF},
        {"Igrave", 0xCC}, {"Iacute", 0xCD}, {"Icirc", 0xCE}, {"Iuml", 0xCF},
        {"ograve", 0xF2}, {"oacute", 0xF3}, {"ocirc", 0xF4}, {"ouml", 0xF6},
        {"otilde", 0xF5}, {"oslash", 0xF8}, {"Ograve", 0xD2}, {"Oacute", 0xD3},
        {"Ocirc", 0xD4}, {"Ouml", 0xD6}, {"Otilde", 0xD5}, {"Oslash", 0xD8},
        {"ugrave", 0xF9}, {"uacute", 0xFA}, {"ucirc", 0xFB}, {"uuml", 0xFC},
        {"Ugrave", 0xD9}, {"Uacute", 0xDA}, {"Ucirc", 0xDB}, {"Uuml", 0xDC},
        {"ntilde", 0xF1}, {"Ntilde", 0xD1}, {"yuml", 0xFF}, {"Yuml", 0x178},
        {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161},
        {"Zcaron", 0x17D}, {"zcaron", 0x17E},
        {"laquo", 0xAB}, {"raquo", 0xBB}, {"ldquo", 0x201C}, {"rdquo", 0x201D},
        {"bdquo", 0x201E}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A},
        {"mdash", 0x2014}, {"ndash", 0x2013}, {"minus", 0x2212},
        {"hellip", 0x2026}, {"middot", 0xB7}, {"bull", 0x2022},
        {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122},
        {"euro", 0x20AC}, {"pound", 0xA3}, {"yen", 0xA5}, {"cent", 0xA2},
        {"deg", 0xB0}, {"ordm", 0xBA}, {"ordf", 0xAA}, {"times", 0xD7},
        {"divide", 0xF7}, {"plusmn", 0xB1}, {"sup2", 0xB2}, {"sup3", 0xB3},
        {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE},
        {"iexcl", 0xA1}, {"iquest", 0xBF}, {"sect", 0xA7}, {"para", 0xB6},
        {"dagger", 0x2020}, {"permil", 0x2030}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
        {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009},
        {"zwnj", 0x200C}, {"zwj", 0x200D}, {"lrm", 0x200E}, {"rlm", 0x200F},
        {"shy", 0xAD},
    };
    for (unsigned long i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        unsigned long nl = jlen(tab[i].name);
        if (nl == l && jeq_n(e, tab[i].name, l))
            return tab[i].cp;
    }
    return 0;
}

static unsigned long decode_entities(const char *src, unsigned long n,
                                     char *dst, unsigned long cap)
{
    unsigned long o = 0;
    for (unsigned long i = 0; i < n && o + 1 < cap; ) {
        if (src[i] == '&') {
            unsigned long j = i + 1;
            while (j < n && j - i < 10 && src[j] != ';' &&
                   ((src[j] >= 'a' && src[j] <= 'z') ||
                    (src[j] >= 'A' && src[j] <= 'Z') ||
                    (src[j] >= '0' && src[j] <= '9') || src[j] == '#'))
                j++;
            if (j < n && src[j] == ';') {
                unsigned long l = j - i - 1;
                const char *e = src + i + 1;
                unsigned long c = 0;
                int ok = 1;
                if (l >= 2 && e[0] == '#') {
                    unsigned long k = 1;
                    int base = 10;
                    if (k < l && (e[k] == 'x' || e[k] == 'X')) { base = 16; k++; }
                    c = 0;
                    int any = 0;
                    for (; k < l; k++) {
                        int d = base == 16 ? hex_digit(e[k]) :
                                (e[k] >= '0' && e[k] <= '9' ? e[k] - '0' : -1);
                        if (d < 0) { ok = 0; break; }
                        c = c * (unsigned long)base + (unsigned long)d;
                        any = 1;
                    }
                    if (!any) ok = 0;
                } else {
                    c = named_entity(e, l);
                    if (!c) ok = 0;
                }
                if (ok && c) {
                    if (c < 0x80) dst[o++] = (char)c;
                    else if (c < 0x800) {
                        if (o + 2 < cap) {
                            dst[o++] = (char)(0xC0 | (c >> 6));
                            dst[o++] = (char)(0x80 | (c & 0x3F));
                        }
                    } else {
                        if (o + 3 < cap) {
                            dst[o++] = (char)(0xE0 | (c >> 12));
                            dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
                            dst[o++] = (char)(0x80 | (c & 0x3F));
                        }
                    }
                    i = j + 1;
                    continue;
                }
            }
        }
        dst[o++] = src[i++];
    }
    dst[o] = '\0';
    return o;
}

static void append_text_decoded(int parent, const char *s, unsigned long n)
{
    if (parent < 0 || n == 0)
        return;
    char tmp[JS_TEXT_MAX];
    unsigned long l = decode_entities(s, n, tmp, sizeof tmp);
    if (l == 0)
        return;
    /* merge into the previous text sibling when it has room */
    int last = nodes[parent].last;
    if (last >= 0 && nodes[last].type == JS_TEXT) {
        unsigned long have = jlen(nodes[last].text);
        unsigned long room = JS_TEXT_MAX - 1 - have;
        unsigned long copy = l < room ? l : room;
        for (unsigned long i = 0; i < copy; i++)
            nodes[last].text[have + i] = tmp[i];
        nodes[last].text[have + copy] = '\0';
        return;
    }
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    jcopy(nodes[t].text, sizeof nodes[t].text, tmp);
    append_child_node(parent, t);
}

static void append_raw_text(int parent, const char *s, unsigned long n)
{
    if (parent < 0 || n == 0)
        return;
    int t = new_node(JS_TEXT, 0);
    if (t < 0)
        return;
    unsigned long copy = n < JS_TEXT_MAX - 1 ? n : JS_TEXT_MAX - 1;
    jcopy_n(nodes[t].text, sizeof nodes[t].text, s, copy);
    append_child_node(parent, t);
}

static void attr_escape_append(char *out, unsigned long cap, unsigned long *len,
                               const char *s, unsigned long n)
{
    for (unsigned long i = 0; i < n && *len + 1 < cap; i++) {
        char c = s[i];
        if (c == '"') {
            if (*len + 7 < cap) {
                const char *e = "&quot;";
                for (int k = 0; e[k] && *len + 1 < cap; k++)
                    out[(*len)++] = e[k];
                continue;
            }
        } else if (c == '&') {
            if (*len + 6 < cap) {
                const char *e = "&amp;";
                for (int k = 0; e[k] && *len + 1 < cap; k++)
                    out[(*len)++] = e[k];
                continue;
            }
        }
        out[(*len)++] = c;
    }
    if (cap)
        out[*len < cap ? *len : cap - 1] = '\0';
}

#define JSEQ(a, b) jseq_ci((a), (b))

/* Parse the attributes inside an opening tag. When nid >= 0, fill its id,
 * class and attrs; src_out receives the src attribute if present. */
static void parse_attrs(int nid, const char *s, unsigned long n,
                        char *src_out, unsigned long src_cap)
{
    if (src_out && src_cap)
        src_out[0] = '\0';
    unsigned long i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                         s[i] == '\r' || s[i] == '/'))
            i++;
        if (i >= n)
            break;
        char name[32];
        unsigned long nl = 0;
        while (i < n && s[i] != '=' && s[i] != ' ' && s[i] != '\t' &&
               s[i] != '\n' && s[i] != '\r' && s[i] != '>' && s[i] != '/') {
            if (nl + 1 < sizeof name)
                name[nl++] = s[i];
            i++;
        }
        name[nl] = '\0';
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                         s[i] == '\r'))
            i++;
        char val[256];
        unsigned long vl = 0;
        if (i < n && s[i] == '=') {
            i++;
            while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
                             s[i] == '\r'))
                i++;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                char q = s[i++];
                while (i < n && s[i] != q && vl + 1 < sizeof val)
                    val[vl++] = s[i++];
                if (i < n && s[i] == q)
                    i++;
            } else {
                while (i < n && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' &&
                       s[i] != '\r' && s[i] != '>') {
                    if (vl + 1 < sizeof val)
                        val[vl++] = s[i];
                    i++;
                }
            }
        }
        val[vl] = '\0';
        if (!name[0])
            continue;
        if (JSEQ(name, "id")) {
            if (nid >= 0)
                jcopy(nodes[nid].id, sizeof nodes[nid].id, val);
        } else if (JSEQ(name, "class")) {
            if (nid >= 0)
                jcopy(nodes[nid].cls, sizeof nodes[nid].cls, val);
        } else if (src_out && JSEQ(name, "src")) {
            jcopy(src_out, src_cap, val);
        } else if (nid >= 0) {
            struct js_node *nd = &nodes[nid];
            unsigned long al = jlen(nd->attrs);
            if (al + nl + vl + 4 < sizeof nd->attrs) {
                nd->attrs[al++] = ' ';
                for (unsigned long k = 0; name[k] && al + 1 < sizeof nd->attrs; k++)
                    nd->attrs[al++] = name[k];
                if (vl > 0) {
                    nd->attrs[al++] = '=';
                    nd->attrs[al++] = '"';
                    attr_escape_append(nd->attrs, sizeof nd->attrs, &al, val, vl);
                    if (al + 1 < sizeof nd->attrs)
                        nd->attrs[al++] = '"';
                }
                nd->attrs[al] = '\0';
            }
        }
    }
}

static int is_void_tag(const char *t)
{
    return JSEQ(t, "br") || JSEQ(t, "img") || JSEQ(t, "input") ||
           JSEQ(t, "meta") || JSEQ(t, "link") || JSEQ(t, "hr") ||
           JSEQ(t, "area") || JSEQ(t, "base") || JSEQ(t, "col") ||
           JSEQ(t, "embed") || JSEQ(t, "source") || JSEQ(t, "track") ||
           JSEQ(t, "wbr") || JSEQ(t, "param");
}

static int find_close_tag(const char *s, unsigned long len, unsigned long from,
                          const char *tag)
{
    unsigned long tl = jlen(tag);
    for (unsigned long i = from; i + 2 + tl <= len; i++) {
        if (s[i] == '<' && s[i + 1] == '/') {
            unsigned long j = i + 2;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j + tl <= len && jseq_ci_n(s + j, tag, tl)) {
                unsigned long k = j + tl;
                if (k >= len || s[k] == '>' || s[k] == ' ' || s[k] == '\t' ||
                    s[k] == '\n' || s[k] == '\r')
                    return (int)i;
            }
        }
    }
    return -1;
}

static unsigned long find_tag_end(const char *s, unsigned long len,
                                  unsigned long from)
{
    int quote = 0;
    for (unsigned long i = from; i < len; i++) {
        char c = s[i];
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return i;
        }
    }
    return len;
}

static void parse_html(const char *s, unsigned long len, int root)
{
    int stack[JS_STACK_MAX];
    int top = 0;
    stack[0] = root;
    unsigned long i = 0;
    while (i < len) {
        if (s[i] != '<') {
            unsigned long j = i;
            while (j < len && s[j] != '<') j++;
            append_text_decoded(stack[top], s + i, j - i);
            i = j;
            continue;
        }
        if (i + 3 < len && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') {
            unsigned long j = i + 4;
            while (j + 2 < len && !(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>'))
                j++;
            i = (j + 3 <= len) ? j + 3 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '!' ) {
            unsigned long gt = find_tag_end(s, len, i + 1);
            i = gt < len ? gt + 1 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '?') {
            unsigned long gt = find_tag_end(s, len, i + 1);
            i = gt < len ? gt + 1 : len;
            continue;
        }
        if (i + 1 < len && s[i + 1] == '/') {
            unsigned long j = i + 2;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            char name[JS_TAG_MAX];
            unsigned long nl = 0;
            while (j < len && ((s[j] >= 'a' && s[j] <= 'z') ||
                               (s[j] >= 'A' && s[j] <= 'Z') ||
                               (s[j] >= '0' && s[j] <= '9') || s[j] == '-')) {
                if (nl + 1 < sizeof name) name[nl++] = s[j];
                j++;
            }
            name[nl] = '\0';
            unsigned long gt = find_tag_end(s, len, j);
            i = gt < len ? gt + 1 : len;
            if (!name[0])
                continue;
            for (int k = top; k >= 1; k--) {
                if (jseq_ci(nodes[stack[k]].tag, name)) {
                    top = k - 1;
                    break;
                }
            }
            continue;
        }
        unsigned long j = i + 1;
        char name[JS_TAG_MAX];
        unsigned long nl = 0;
        while (j < len && ((s[j] >= 'a' && s[j] <= 'z') ||
                           (s[j] >= 'A' && s[j] <= 'Z') ||
                           (s[j] >= '0' && s[j] <= '9') || s[j] == '-')) {
            char c = s[j];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (nl + 1 < sizeof name) name[nl++] = c;
            j++;
        }
        name[nl] = '\0';
        unsigned long gt = find_tag_end(s, len, j);
        if (!name[0]) {
            i = gt < len ? gt + 1 : len;
            continue;
        }
        const char *ab = s + j;
        unsigned long al = gt > j ? gt - j : 0;
        int selfclose = al > 0 && ab[al - 1] == '/';
        if (selfclose)
            al--;
        i = gt < len ? gt + 1 : len;

        if (JSEQ(name, "script")) {
            char src[128];
            parse_attrs(-1, ab, al, src, sizeof src);
            int close = find_close_tag(s, len, i, "script");
            unsigned long end = close >= 0 ? (unsigned long)close : len;
            if (script_count < JS_SCRIPT_MAX) {
                struct js_script *sc = &scripts[script_count++];
                jzero(sc, sizeof *sc);
                jcopy(sc->src, sizeof sc->src, src);
                unsigned long cl = end - i;
                if (src[0] == '\0') {
                    if (script_pool_len + cl <= JS_SCRIPT_POOL) {
                        sc->off = script_pool_len;
                        sc->len = (unsigned)cl;
                        for (unsigned long k = 0; k < cl; k++)
                            script_pool[script_pool_len + k] = s[i + k];
                        script_pool_len += (unsigned)cl;
                    } else {
                        sc->too_big = 1;
                    }
                }
            }
            if (close >= 0) {
                unsigned long cg = find_tag_end(s, len, (unsigned long)close);
                i = cg < len ? cg + 1 : len;
            }
            continue;
        }
        if (JSEQ(name, "style")) {
            int sid = new_node(JS_ELEM, "style");
            parse_attrs(sid, ab, al, 0, 0);
            if (sid >= 0)
                append_child_node(stack[top], sid);
            int close = find_close_tag(s, len, i, "style");
            unsigned long end = close >= 0 ? (unsigned long)close : len;
            if (sid >= 0)
                append_raw_text(sid, s + i, end - i);
            if (close >= 0) {
                unsigned long cg = find_tag_end(s, len, (unsigned long)close);
                i = cg < len ? cg + 1 : len;
            }
            continue;
        }

        int eid = new_node(JS_ELEM, name);
        if (eid < 0)
            continue;
        parse_attrs(eid, ab, al, 0, 0);
        append_child_node(stack[top], eid);
        if (!selfclose && !is_void_tag(name) && top + 1 < JS_STACK_MAX) {
            stack[++top] = eid;
        }
    }
}

/* --- serialization ------------------------------------------------------ */

static void ser_reset(char *out, unsigned cap)
{
    ser_out = out;
    ser_cap = cap;
    ser_len = 0;
    if (cap)
        out[0] = '\0';
}

static void ser_putc(char c)
{
    if (ser_out && ser_len + 1 < ser_cap)
        ser_out[ser_len] = c;
    ser_len++;
}

static void ser_puts(const char *s, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++)
        ser_putc(s[i]);
}

static void ser_escaped(const char *s, unsigned long n, int attr)
{
    for (unsigned long i = 0; i < n; i++) {
        char c = s[i];
        if (c == '&') ser_puts("&amp;", 5);
        else if (c == '<') ser_puts("&lt;", 4);
        else if (c == '>') ser_puts("&gt;", 4);
        else if (attr && c == '"') ser_puts("&quot;", 6);
        else ser_putc(c);
    }
}

static void serialize_children(int id);

static void serialize_node(int id, int parent_tag_style)
{
    if (id < 0 || id >= node_count)
        return;
    struct js_node *n = &nodes[id];
    if (n->type == JS_TEXT) {
        if (parent_tag_style)
            ser_puts(n->text, jlen(n->text));
        else
            ser_escaped(n->text, jlen(n->text), 0);
        return;
    }
    if (n->type != JS_ELEM) {
        serialize_children(id);
        return;
    }
    ser_putc('<');
    ser_puts(n->tag, jlen(n->tag));
    if (n->id[0]) {
        ser_puts(" id=\"", 5);
        ser_escaped(n->id, jlen(n->id), 1);
        ser_putc('"');
    }
    if (n->cls[0]) {
        ser_puts(" class=\"", 8);
        ser_escaped(n->cls, jlen(n->cls), 1);
        ser_putc('"');
    }
    if (n->attrs[0])
        ser_puts(n->attrs, jlen(n->attrs));
    ser_putc('>');
    if (JSEQ(n->tag, "style")) {
        serialize_children(id);
    } else {
        serialize_children(id);
    }
    if (!is_void_tag(n->tag)) {
        ser_puts("</", 2);
        ser_puts(n->tag, jlen(n->tag));
        ser_putc('>');
    }
}

static void serialize_children(int id)
{
    if (id < 0 || id >= node_count)
        return;
    int style = nodes[id].type == JS_ELEM && JSEQ(nodes[id].tag, "style");
    for (int c = nodes[id].first; c >= 0; c = nodes[c].next)
        serialize_node(c, style);
}

/* --- querySelector ------------------------------------------------------ */

static int class_has(const char *cls, const char *want, unsigned long wl)
{
    unsigned long i = 0;
    while (cls[i]) {
        while (cls[i] == ' ' || cls[i] == '\t') i++;
        unsigned long start = i;
        while (cls[i] && cls[i] != ' ' && cls[i] != '\t') i++;
        if (i - start == wl && jseq_ci_n(cls + start, want, wl))
            return 1;
    }
    return 0;
}

static int match_simple(int id, const char *sel, unsigned long slen)
{
    if (id < 0 || id >= node_count || nodes[id].type != JS_ELEM)
        return 0;
    struct js_node *n = &nodes[id];
    unsigned long i = 0;
    char tag[24];
    unsigned long tl = 0;
    while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':' &&
           sel[i] != '[') {
        if (tl + 1 < sizeof tag) tag[tl++] = sel[i];
        i++;
    }
    tag[tl] = '\0';
    if (tl > 0 && !JSEQ(n->tag, tag))
        return 0;
    while (i < slen) {
        if (sel[i] == '#') {
            i++;
            unsigned long st = i;
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':')
                i++;
            char idv[JS_ID_MAX];
            jcopy_n(idv, sizeof idv, sel + st, i - st);
            if (!JSEQ(n->id, idv))
                return 0;
        } else if (sel[i] == '.') {
            i++;
            unsigned long st = i;
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ':')
                i++;
            if (!class_has(n->cls, sel + st, i - st))
                return 0;
        } else if (sel[i] == ':') {
            /* pseudo classes unsupported: ignore to the next separator */
            while (i < slen && sel[i] != '#' && sel[i] != '.' && sel[i] != ' ') i++;
        } else {
            i++;
        }
    }
    return 1;
}

static int selector_match(int id, const char *sel, unsigned long slen)
{
    char parts[4][48];
    int np = 0;
    unsigned long i = 0;
    while (i < slen && np < 4) {
        while (i < slen && (sel[i] == ' ' || sel[i] == '\t' || sel[i] == '>')) i++;
        if (i >= slen) break;
        unsigned long st = i;
        while (i < slen && sel[i] != ' ' && sel[i] != '\t' && sel[i] != '>') i++;
        jcopy_n(parts[np], sizeof parts[np], sel + st, i - st);
        np++;
    }
    if (np == 0)
        return 0;
    if (!match_simple(id, parts[np - 1], jlen(parts[np - 1])))
        return 0;
    int anc = nodes[id].parent;
    for (int p = np - 2; p >= 0; p--) {
        int found = 0;
        while (anc >= 0) {
            if (match_simple(anc, parts[p], jlen(parts[p]))) {
                found = 1;
                anc = nodes[anc].parent;
                break;
            }
            anc = nodes[anc].parent;
        }
        if (!found)
            return 0;
    }
    return 1;
}

static int query_first(int root, const char *sel, int include_root)
{
    if (root < 0 || root >= node_count)
        return -1;
    if (include_root && selector_match(root, sel, jlen(sel)))
        return root;
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next) {
        int r = query_first(c, sel, 1);
        if (r >= 0)
            return r;
    }
    return -1;
}

static int query_collect(int root, const char *sel, int include_root,
                         int *out, int max, int *count)
{
    if (root < 0 || root >= node_count)
        return 0;
    if (include_root && nodes[root].type == JS_ELEM &&
        selector_match(root, sel, jlen(sel))) {
        if (*count < max)
            out[*count] = root;
        (*count)++;
    }
    for (int c = nodes[root].first; c >= 0; c = nodes[c].next)
        query_collect(c, sel, 1, out, max, count);
    return 0;
}

/* --- Duktape helpers ---------------------------------------------------- */

static int obj_nid(duk_context *ctx, duk_idx_t idx)
{
    if (!duk_is_object(ctx, idx))
        return -1;
    if (!duk_get_prop_string(ctx, idx, "__nid")) {
        duk_pop(ctx);
        return -1;
    }
    int n = duk_is_number(ctx, -1) ? (int)duk_get_int(ctx, -1) : -1;
    duk_pop(ctx);
    return (n >= 0 && n < node_count) ? n : -1;
}

static int this_nid(duk_context *ctx)
{
    duk_push_this(ctx);
    int n = obj_nid(ctx, -1);
    duk_pop(ctx);
    return n;
}

static void push_node(duk_context *ctx, int nid)
{
    duk_push_object(ctx);
    duk_push_int(ctx, nid);
    duk_put_prop_string(ctx, -2, "__nid");
    duk_get_global_string(ctx, "__wc_node_proto");
    duk_set_prototype(ctx, -2);
}

static void push_null_or_node(duk_context *ctx, int nid)
{
    if (nid >= 0 && nid < node_count)
        push_node(ctx, nid);
    else
        duk_push_null(ctx);
}

static int arg_str(duk_context *ctx, duk_idx_t idx, const char **out,
                   duk_size_t *outlen)
{
    *out = duk_safe_to_lstring(ctx, idx, outlen);
    return *out != 0;
}

static void js_log_line(const char *prefix, const char *msg)
{
    char line[360];
    unsigned long n = 0;
    unsigned long pl = jlen(prefix);
    for (unsigned long i = 0; i < pl && n + 1 < sizeof line; i++)
        line[n++] = prefix[i];
    for (unsigned long i = 0; msg[i] && n + 1 < sizeof line; i++) {
        char c = msg[i];
        if (c == '\n' || c == '\r')
            c = ' ';
        line[n++] = c;
    }
    line[n++] = '\n';
    wc_write(1, line, n);
}

/* Rebuild node attrs without the named attribute, then append a new one. */
static void node_set_attr(int nid, const char *name, const char *val)
{
    if (nid < 0 || nid >= node_count)
        return;
    struct js_node *n = &nodes[nid];
    if (JSEQ(name, "id")) {
        jcopy(n->id, sizeof n->id, val);
        dom_dirty = 1;
        return;
    }
    if (JSEQ(name, "class")) {
        jcopy(n->cls, sizeof n->cls, val);
        dom_dirty = 1;
        return;
    }
    char out[JS_ATTR_MAX];
    unsigned long o = 0;
    const char *s = n->attrs;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *st = s;
        while (*s && *s != ' ' && *s != '=') s++;
        unsigned long nl = (unsigned long)(s - st);
        const char *after = s;
        if (*s == '=') {
            s++;
            if (*s == '"') {
                s++;
                while (*s && *s != '"') s++;
                if (*s == '"') s++;
            } else {
                while (*s && *s != ' ') s++;
            }
        }
        if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
            s = after;
            if (*s == '=') {
                s++;
                if (*s == '"') {
                    s++;
                    while (*s && *s != '"') s++;
                    if (*s == '"') s++;
                } else {
                    while (*s && *s != ' ') s++;
                }
            }
            continue;
        }
        const char *seg = st;
        unsigned long sl = (unsigned long)(s - st);
        if (o + sl + 3 < sizeof out) {
            out[o++] = ' ';
            for (unsigned long k = 0; k < sl; k++) out[o++] = seg[k];
        }
    }
    unsigned long vl = jlen(val);
    unsigned long nl = jlen(name);
    if (o + nl + vl + 8 < sizeof out) {
        out[o++] = ' ';
        for (unsigned long k = 0; k < nl; k++) out[o++] = name[k];
        out[o++] = '=';
        out[o++] = '"';
        attr_escape_append(out, sizeof out, &o, val, vl);
        out[o++] = '"';
    }
    out[o] = '\0';
    jcopy(n->attrs, sizeof n->attrs, out);
    dom_dirty = 1;
}

static int node_get_attr(int nid, const char *name, char *out, unsigned long cap)
{
    if (nid < 0 || nid >= node_count)
        return 0;
    struct js_node *n = &nodes[nid];
    if (JSEQ(name, "id")) { jcopy(out, cap, n->id); return 1; }
    if (JSEQ(name, "class")) { jcopy(out, cap, n->cls); return 1; }
    const char *s = n->attrs;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *st = s;
        while (*s && *s != ' ' && *s != '=') s++;
        unsigned long nl = (unsigned long)(s - st);
        if (*s == '=') {
            s++;
            char q = 0;
            if (*s == '"' || *s == '\'') { q = *s++; }
            const char *vs = s;
            if (q) { while (*s && *s != q) s++; }
            else { while (*s && *s != ' ') s++; }
            unsigned long vl = (unsigned long)(s - vs);
            if (q && *s == q) s++;
            if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
                jcopy_n(out, cap, vs, vl);
                return 1;
            }
        } else {
            if (nl == jlen(name) && jseq_ci_n(st, name, nl)) {
                jcopy(out, cap, "");
                return 1;
            }
        }
    }
    return 0;
}

/* --- JS node methods and accessors -------------------------------------- */

static duk_ret_t js_get_textContent(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    static char buf[JS_SER_MAX];
    unsigned long l = 0;
    collect_text(nid, buf, sizeof buf, &l);
    duk_push_lstring(ctx, buf, (duk_size_t)l);
    return 1;
}

static duk_ret_t js_set_textContent(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (nid >= 0) {
        set_text_content(nid, s, (unsigned long)l);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_get_innerHTML(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    if (nodes[nid].type == JS_TEXT) {
        duk_push_string(ctx, nodes[nid].text);
        return 1;
    }
    ser_reset(ser_tmp, sizeof ser_tmp);
    serialize_children(nid);
    if (ser_len + 1 < ser_cap)
        ser_tmp[ser_len] = '\0';
    else if (ser_cap)
        ser_tmp[ser_cap - 1] = '\0';
    duk_push_string(ctx, ser_tmp);
    return 1;
}

static duk_ret_t js_set_innerHTML(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (nid >= 0) {
        clear_children(nid);
        parse_html(s, (unsigned long)l, nid);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_appendChild(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    if (parent >= 0 && child >= 0) {
        append_child_node(parent, child);
        dom_dirty = 1;
    }
    duk_dup(ctx, 0);
    return 1;
}

static duk_ret_t js_removeChild(duk_context *ctx)
{
    int parent = this_nid(ctx);
    int child = obj_nid(ctx, 0);
    if (parent >= 0 && child >= 0 && nodes[child].parent == parent) {
        detach_node(child);
        dom_dirty = 1;
    }
    duk_dup(ctx, 0);
    return 1;
}

static duk_ret_t js_node_remove(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid >= 0) {
        detach_node(nid);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_get_parentNode(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].parent : -1);
    return 1;
}

static duk_ret_t js_get_firstChild(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].first : -1);
    return 1;
}

static duk_ret_t js_get_lastChild(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].last : -1);
    return 1;
}

static duk_ret_t js_get_nextSibling(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].next : -1);
    return 1;
}

static duk_ret_t js_get_prevSibling(duk_context *ctx)
{
    int nid = this_nid(ctx);
    push_null_or_node(ctx, nid >= 0 ? nodes[nid].prev : -1);
    return 1;
}

static duk_ret_t js_get_childNodes(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_idx_t arr = duk_push_array(ctx);
    if (nid >= 0) {
        duk_uint_t i = 0;
        for (int c = nodes[nid].first; c >= 0; c = nodes[c].next) {
            push_node(ctx, c);
            duk_put_prop_index(ctx, arr, i++);
        }
    }
    return 1;
}

static duk_ret_t js_get_children(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_idx_t arr = duk_push_array(ctx);
    if (nid >= 0) {
        duk_uint_t i = 0;
        for (int c = nodes[nid].first; c >= 0; c = nodes[c].next) {
            if (nodes[c].type != JS_ELEM)
                continue;
            push_node(ctx, c);
            duk_put_prop_index(ctx, arr, i++);
        }
    }
    return 1;
}

static duk_ret_t js_get_tagName(duk_context *ctx)
{
    int nid = this_nid(ctx);
    if (nid < 0) { duk_push_string(ctx, ""); return 1; }
    if (nodes[nid].type == JS_TEXT) { duk_push_string(ctx, "#text"); return 1; }
    if (nodes[nid].type == JS_DOC) { duk_push_string(ctx, "#document"); return 1; }
    char up[JS_TAG_MAX];
    unsigned long l = jlen(nodes[nid].tag);
    for (unsigned long i = 0; i < l; i++) {
        char c = nodes[nid].tag[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        up[i] = c;
    }
    up[l] = '\0';
    duk_push_string(ctx, up);
    return 1;
}

static duk_ret_t js_get_nodeType(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_int(ctx, nid >= 0 ? nodes[nid].type : 0);
    return 1;
}

static duk_ret_t js_get_id(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_string(ctx, nid >= 0 ? nodes[nid].id : "");
    return 1;
}

static duk_ret_t js_set_id(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) {
        jcopy(nodes[nid].id, sizeof nodes[nid].id, s);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_get_className(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_string(ctx, nid >= 0 ? nodes[nid].cls : "");
    return 1;
}

static duk_ret_t js_set_className(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) {
        jcopy(nodes[nid].cls, sizeof nodes[nid].cls, s);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_setAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t nl = 0, vl = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &nl);
    const char *val = duk_safe_to_lstring(ctx, 1, &vl);
    (void)nl; (void)vl;
    if (nid >= 0)
        node_set_attr(nid, name, val);
    return 0;
}

static duk_ret_t js_getAttribute(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t nl = 0;
    const char *name = duk_safe_to_lstring(ctx, 0, &nl);
    (void)nl;
    char val[256];
    if (nid >= 0 && node_get_attr(nid, name, val, sizeof val))
        duk_push_string(ctx, val);
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_addEventListener(duk_context *ctx)
{
    (void)ctx;
    return 0;
}

static duk_ret_t js_get_style(duk_context *ctx)
{
    duk_push_object(ctx);
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "setProperty");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "getPropertyValue");
    duk_push_string(ctx, "");
    duk_put_prop_string(ctx, -2, "cssText");
    return 1;
}

static duk_ret_t js_classList_add(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    if (nid >= 0) {
        char tmp[JS_CLS_MAX];
        jcopy(tmp, sizeof tmp, nodes[nid].cls);
        if (tmp[0]) {
            unsigned long tl = jlen(tmp);
            if (tl + 2 < sizeof tmp) {
                tmp[tl] = ' ';
                jcopy(tmp + tl + 1, sizeof tmp - tl - 1, s);
            }
        } else {
            jcopy(tmp, sizeof tmp, s);
        }
        jcopy(nodes[nid].cls, sizeof nodes[nid].cls, tmp);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_classList_remove(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (nid >= 0) {
        char out[JS_CLS_MAX];
        unsigned long o = 0;
        const char *c = nodes[nid].cls;
        while (*c) {
            while (*c == ' ') c++;
            const char *st = c;
            while (*c && *c != ' ') c++;
            unsigned long wl = (unsigned long)(c - st);
            if (wl == (unsigned long)l && jseq_ci_n(st, s, wl))
                continue;
            if (o + wl + 2 < sizeof out) {
                if (o) out[o++] = ' ';
                for (unsigned long k = 0; k < wl; k++) out[o++] = st[k];
            }
        }
        out[o] = '\0';
        jcopy(nodes[nid].cls, sizeof nodes[nid].cls, out);
        dom_dirty = 1;
    }
    return 0;
}

static duk_ret_t js_classList_contains(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    int has = nid >= 0 && class_has(nodes[nid].cls, s, (unsigned long)l);
    duk_push_boolean(ctx, has);
    return 1;
}

static duk_ret_t js_get_classList(duk_context *ctx)
{
    int nid = this_nid(ctx);
    duk_push_object(ctx);
    duk_push_int(ctx, nid);
    duk_put_prop_string(ctx, -2, "__nid");
    duk_push_c_function(ctx, js_classList_add, 1);
    duk_put_prop_string(ctx, -2, "add");
    duk_push_c_function(ctx, js_classList_remove, 1);
    duk_put_prop_string(ctx, -2, "remove");
    duk_push_c_function(ctx, js_classList_contains, 1);
    duk_put_prop_string(ctx, -2, "contains");
    duk_push_c_function(ctx, js_classList_add, 1);
    duk_put_prop_string(ctx, -2, "toggle");
    return 1;
}

/* --- document methods --------------------------------------------------- */

static duk_ret_t js_getElementById(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *id = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    for (int i = 0; i < node_count; i++) {
        if (nodes[i].type == JS_ELEM && jseq_ci(nodes[i].id, id) &&
            nodes[i].id[0]) {
            push_node(ctx, i);
            return 1;
        }
    }
    duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_doc_createElement(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *tag = duk_safe_to_lstring(ctx, 0, &l);
    char low[JS_TAG_MAX];
    unsigned long n = l < sizeof low - 1 ? (unsigned long)l : sizeof low - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = tag[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        low[i] = c;
    }
    low[n] = '\0';
    int id = new_node(JS_ELEM, low);
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_doc_createTextNode(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    int id = new_node(JS_TEXT, 0);
    if (id >= 0)
        jcopy_n(nodes[id].text, sizeof nodes[id].text, s, (unsigned long)l);
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_querySelector(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    int root = 0, include = 1;
    duk_push_this(ctx);
    if (duk_is_object(ctx, -1)) {
        int n = obj_nid(ctx, -1);
        if (n >= 0) { root = n; include = 0; }
    }
    duk_pop(ctx);
    int id = query_first(root, sel, include);
    push_null_or_node(ctx, id);
    return 1;
}

static duk_ret_t js_querySelectorAll(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *sel = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    int root = 0, include = 1;
    int ids[64];
    int count = 0;
    query_collect(root, sel, include, ids, 64, &count);
    duk_idx_t arr = duk_push_array(ctx);
    for (int i = 0; i < count && i < 64; i++) {
        push_node(ctx, ids[i]);
        duk_put_prop_index(ctx, arr, (duk_uint_t)i);
    }
    return 1;
}

static duk_ret_t js_doc_write(duk_context *ctx)
{
    int top = duk_get_top(ctx);
    int target = body_id >= 0 ? body_id : 0;
    for (int i = 0; i < top; i++) {
        duk_size_t l = 0;
        const char *s = duk_safe_to_lstring(ctx, i, &l);
        parse_html(s, (unsigned long)l, target);
    }
    dom_dirty = 1;
    return 0;
}

static duk_ret_t js_doc_writeln(duk_context *ctx)
{
    js_doc_write(ctx);
    parse_html("\n", 1, body_id >= 0 ? body_id : 0);
    return 0;
}

static duk_ret_t js_doc_get_body(duk_context *ctx)
{
    (void)ctx;
    push_null_or_node(ctx, body_id);
    return 1;
}
static duk_ret_t js_doc_get_head(duk_context *ctx)
{
    (void)ctx;
    push_null_or_node(ctx, head_id);
    return 1;
}
static duk_ret_t js_doc_get_documentElement(duk_context *ctx)
{
    (void)ctx;
    int root = html_id >= 0 ? html_id : 0;
    if (html_id < 0) {
        root = nodes[0].first;
        while (root >= 0 && nodes[root].type != JS_ELEM)
            root = nodes[root].next;
    }
    push_null_or_node(ctx, root);
    return 1;
}

static duk_ret_t js_doc_get_title(duk_context *ctx)
{
    (void)ctx;
    if (title_id < 0)
        title_id = find_tag(0, "title");
    if (title_id < 0) { duk_push_string(ctx, ""); return 1; }
    static char tbuf[256];
    unsigned long l = 0;
    collect_text(title_id, tbuf, sizeof tbuf, &l);
    duk_push_lstring(ctx, tbuf, (duk_size_t)l);
    return 1;
}

static duk_ret_t js_doc_set_title(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    if (title_id < 0)
        title_id = find_tag(0, "title");
    if (title_id < 0) {
        int parent = head_id >= 0 ? head_id : 0;
        title_id = new_node(JS_ELEM, "title");
        if (title_id >= 0)
            append_child_node(parent, title_id);
    }
    if (title_id >= 0)
        set_text_content(title_id, s, (unsigned long)l);
    dom_dirty = 1;
    return 0;
}

/* --- console, alert, localStorage, fetch --------------------------------- */

static duk_ret_t js_console(duk_context *ctx)
{
    int top = duk_get_top(ctx);
    char msg[280];
    unsigned long n = 0;
    for (int i = 0; i < top; i++) {
        duk_size_t l = 0;
        const char *s = duk_safe_to_lstring(ctx, i, &l);
        if (i > 0 && n + 1 < sizeof msg) msg[n++] = ' ';
        for (unsigned long k = 0; k < (unsigned long)l && n + 1 < sizeof msg; k++)
            msg[n++] = s[k];
    }
    msg[n] = '\0';
    js_log_line("js: console ", msg);
    return 0;
}

static duk_ret_t js_alert(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    char msg[220];
    unsigned long n = l < sizeof msg - 1 ? (unsigned long)l : sizeof msg - 1;
    for (unsigned long i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\n' || c == '\r') c = ' ';
        msg[i] = c;
    }
    msg[n] = '\0';
    js_log_line("js: alert ", msg);
    return 0;
}

static duk_ret_t js_timer_error(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *s = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    js_log_line("js: erreur timer: ", s);
    return 0;
}

static duk_ret_t js_ls_get(duk_context *ctx)
{
    duk_size_t l = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &l);
    (void)l;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            duk_push_string(ctx, ls_vals[i]);
            return 1;
        }
    }
    duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_ls_set(duk_context *ctx)
{
    duk_size_t kl = 0, vl = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &kl);
    const char *v = duk_safe_to_lstring(ctx, 1, &vl);
    (void)kl; (void)vl;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            jcopy(ls_vals[i], sizeof ls_vals[i], v);
            return 0;
        }
    }
    if (ls_count < JS_LS_MAX) {
        jcopy(ls_keys[ls_count], sizeof ls_keys[0], k);
        jcopy(ls_vals[ls_count], sizeof ls_vals[0], v);
        ls_count++;
    }
    return 0;
}

static duk_ret_t js_ls_remove(duk_context *ctx)
{
    duk_size_t kl = 0;
    const char *k = duk_safe_to_lstring(ctx, 0, &kl);
    (void)kl;
    for (int i = 0; i < ls_count; i++) {
        if (JSEQ(ls_keys[i], k)) {
            for (int j = i; j + 1 < ls_count; j++) {
                jcopy(ls_keys[j], sizeof ls_keys[0], ls_keys[j + 1]);
                jcopy(ls_vals[j], sizeof ls_vals[0], ls_vals[j + 1]);
            }
            ls_count--;
            break;
        }
    }
    return 0;
}

static duk_ret_t js_ls_clear(duk_context *ctx)
{
    (void)ctx;
    ls_count = 0;
    return 0;
}

static duk_ret_t js_ls_key(duk_context *ctx)
{
    int idx = (int)duk_get_int(ctx, 0);
    if (idx >= 0 && idx < ls_count)
        duk_push_string(ctx, ls_keys[idx]);
    else
        duk_push_null(ctx);
    return 1;
}

static duk_ret_t js_ls_length(duk_context *ctx)
{
    (void)ctx;
    duk_push_int(ctx, ls_count);
    return 1;
}

static int origin_host(const char *u, char *out, unsigned long cap,
                       char *scheme, unsigned long scap)
{
    unsigned long i = 0;
    while (u[i] && u[i] != ':' && i + 1 < scap) {
        scheme[i] = u[i];
        i++;
    }
    scheme[i] = '\0';
    if (!(u[i] == ':' && u[i + 1] == '/' && u[i + 2] == '/'))
        return 0;
    i += 3;
    unsigned long o = 0;
    while (u[i] && u[i] != '/' && u[i] != '?' && u[i] != '#' && o + 1 < cap)
        out[o++] = u[i++];
    out[o] = '\0';
    return o > 0;
}

/* Resolve `rel` against page origin; refuse a different host. */
static int resolve_same_origin(const char *rel, char *out, unsigned long cap,
                               int *secure_out)
{
    char bscheme[12], bhost[96], rscheme[12], rhost[96];
    if (!origin_host(base_url, bhost, sizeof bhost, bscheme, sizeof bscheme))
        return 0;
    unsigned long rl = jlen(rel);
    if (rl == 0)
        return 0;
    if (jseq_ci_n(rel, "http://", 7) || jseq_ci_n(rel, "https://", 8)) {
        if (!origin_host(rel, rhost, sizeof rhost, rscheme, sizeof rscheme))
            return 0;
        if (!JSEQ(rhost, bhost))
            return 0;
        jcopy(out, cap, rel);
        *secure_out = jseq_ci_n(rscheme, "https", 5);
        return 1;
    }
    if (rel[0] == '/' && rel[1] == '/') {
        /* scheme-relative: same host required */
        char tmp[160];
        unsigned long bl = jlen(bscheme);
        if (bl + 1 + rl >= sizeof tmp)
            return 0;
        for (unsigned long i = 0; i < bl; i++) tmp[i] = bscheme[i];
        tmp[bl] = ':';
        for (unsigned long i = 0; i < rl; i++) tmp[bl + 1 + i] = rel[i];
        tmp[bl + 1 + rl] = '\0';
        if (!origin_host(tmp, rhost, sizeof rhost, rscheme, sizeof rscheme))
            return 0;
        if (!JSEQ(rhost, bhost))
            return 0;
        jcopy(out, cap, tmp);
        *secure_out = jseq_ci_n(rscheme, "https", 5);
        return 1;
    }
    unsigned long o = 0;
    unsigned long sl = jlen(bscheme);
    if (sl + 3 + jlen(bhost) + rl + 2 >= cap)
        return 0;
    for (unsigned long i = 0; i < sl; i++) out[o++] = bscheme[i];
    out[o++] = ':'; out[o++] = '/'; out[o++] = '/';
    for (const char *p = bhost; *p; p++) out[o++] = *p;
    if (rel[0] == '/') {
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    } else if (rel[0] == '?' || rel[0] == '#') {
        const char *bp = base_url + (jlen(base_url) - jlen(bhost) -
                                    (sl + 3));
        const char *path = bp;
        while (*path && *path != '?') path++;
        unsigned long pathlen = (unsigned long)(path - bp);
        if (pathlen == 0) out[o++] = '/';
        else for (unsigned long i = 0; i < pathlen; i++) out[o++] = bp[i];
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    } else {
        /* relative to the current directory */
        const char *p = base_url;
        const char *hostp = bhost;
        (void)hostp;
        while (*p && *p != ':') p++;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
        while (*p && *p != '/' && *p != '?' && *p != '#') p++;
        const char *dir_end = p;
        while (*dir_end && *dir_end != '?' && *dir_end != '#') dir_end++;
        const char *lastslash = 0;
        for (const char *q = p; q < dir_end; q++)
            if (*q == '/') lastslash = q;
        if (lastslash) {
            for (const char *q = p; q <= lastslash; q++) out[o++] = *q;
        } else {
            out[o++] = '/';
        }
        for (unsigned long i = 0; i < rl; i++) out[o++] = rel[i];
    }
    out[o] = '\0';
    *secure_out = jseq_ci_n(bscheme, "https", 5);
    return 1;
}

static int wait_idle(unsigned long max)
{
    unsigned long spins = 0;
    while (wc_net_busy() && spins < max) {
        wc_sched_yield();
        spins++;
    }
    return !wc_net_busy();
}

static int fetch_url_raw(const char *method, const char *url, const char *body,
                         char *out, unsigned long cap)
{
    char full[256];
    int secure = 0;
    if (!resolve_same_origin(url, full, sizeof full, &secure))
        return 0;
    if (!wait_idle(200000))
        return 0;
    long r;
    if (JSEQ(method, "POST"))
        r = wc_fetch_post(full, secure, body, jlen(body));
    else
        r = wc_fetch(full, secure);
    if (r < 0)
        return 0;
    if (!wait_idle(4000000))
        return 0;
    long fd = wc_open("/net/fetched");
    if (fd < 0)
        return 0;
    unsigned long n = 0;
    while (n + 1 < cap) {
        long got = wc_read(fd, out + n, cap - 1 - n);
        if (got <= 0)
            break;
        n += (unsigned long)got;
    }
    wc_close(fd);
    out[n] = '\0';
    struct wc_net_status st;
    if (wc_net_status(&st) == 0 && st.http_code == 0 && !st.ok)
        return 0;
    return 1;
}

static duk_ret_t js_host_fetch(duk_context *ctx)
{
    duk_size_t ml = 0, ul = 0, bl = 0;
    const char *method = duk_safe_to_lstring(ctx, 0, &ml);
    const char *url = duk_safe_to_lstring(ctx, 1, &ul);
    const char *body = "";
    if (duk_get_top(ctx) > 2 && !duk_is_null_or_undefined(ctx, 2))
        body = duk_safe_to_lstring(ctx, 2, &bl);
    (void)ml; (void)ul; (void)bl;
    int ok = fetch_url_raw(method, url, body, netbuf, sizeof netbuf);
    struct wc_net_status st;
    int status = 0;
    if (ok && wc_net_status(&st) == 0)
        status = st.http_code;
    duk_idx_t arr = duk_push_array(ctx);
    duk_push_int(ctx, status);
    duk_put_prop_index(ctx, arr, 0);
    duk_push_string(ctx, ok ? netbuf : "");
    duk_put_prop_index(ctx, arr, 1);
    return 1;
}

/* --- environment prelude ------------------------------------------------ */

static const char *js_prelude =
    "var __wcTimers=[]; var __wcTimerSeq=1;\n"
    "function setTimeout(fn,ms){var id=__wcTimerSeq++;__wcTimers.push({id:id,fn:fn,interval:false,delay:ms,count:0,cancel:false});return id;}\n"
    "function setInterval(fn,ms){var id=__wcTimerSeq++;__wcTimers.push({id:id,fn:fn,interval:true,delay:ms,count:0,cancel:false});return id;}\n"
    "function clearTimeout(id){for(var i=0;i<__wcTimers.length;i++)if(__wcTimers[i].id===id)__wcTimers[i].cancel=true;}\n"
    "var clearInterval=clearTimeout;\n"
    "function __wc_pump_timers(){var rounds=0;while(rounds++<4){var ran=false;for(var i=0;i<__wcTimers.length;i++){var t=__wcTimers[i];if(t.cancel||!t.fn)continue;if(t.interval){if(t.count>=3){t.cancel=true;continue;}t.count++;}else t.cancel=true;ran=true;try{if(typeof t.fn==='function')t.fn();else if(typeof t.fn==='string')eval(t.fn);}catch(e){__wc_timer_error(String(e));}}if(!ran)break;}}\n"
    "function XMLHttpRequest(){this.readyState=0;this.status=0;this.responseText='';this.response='';this.responseType='';this.onreadystatechange=null;this.onload=null;this.onerror=null;this._method='GET';this._url='';this.open=function(m,u,a){this._method=String(m||'GET');this._url=String(u||'');this.readyState=1;};this.setRequestHeader=function(){};this.getResponseHeader=function(){return null;};this.getAllResponseHeaders=function(){return '';};this.addEventListener=function(t,fn){if(t==='load')this.onload=fn;else if(t==='error')this.onerror=fn;else if(t==='readystatechange')this.onreadystatechange=fn;};this.send=function(body){var r=__wc_fetch(this._method,this._url,body==null?'':String(body));this.status=r[0];this.responseText=r[1];this.response=r[1];this.readyState=4;if(typeof this.onreadystatechange==='function'){try{this.onreadystatechange();}catch(e){__wc_timer_error(String(e));}}if(this.status>=200&&this.status<400){if(typeof this.onload==='function'){try{this.onload();}catch(e){__wc_timer_error(String(e));}}}else if(typeof this.onerror==='function'){try{this.onerror();}catch(e){__wc_timer_error(String(e));}}};}\n"
    "function fetch(url,opts){var m=(opts&&opts.method)||'GET';var b=(opts&&opts.body)||'';var r=__wc_fetch(String(m),String(url),String(b));var resp={ok:r[0]>=200&&r[0]<400,status:r[0],text:function(){return {then:function(cb){return cb(r[1]);}};},json:function(){var v=JSON.parse(r[1]);return {then:function(cb){return cb(v);}};}};return {then:function(cb){return cb(resp);},catch:function(){return this;}};}\n"
    "var localStorage={_k:['__wc_ls_get','__wc_ls_set'],getItem:function(k){return __wc_ls_get(String(k));},setItem:function(k,v){__wc_ls_set(String(k),String(v));},removeItem:function(k){__wc_ls_remove(String(k));},clear:function(){__wc_ls_clear();},key:function(i){return __wc_ls_key(i);},get length(){return __wc_ls_length();}};\n"
    "var sessionStorage=localStorage;\n"
    "function __wc_dummy(){}";

static void install_node_proto(duk_context *ctx)
{
    duk_push_object(ctx);
    duk_push_c_function(ctx, js_appendChild, 1);
    duk_put_prop_string(ctx, -2, "appendChild");
    duk_push_c_function(ctx, js_removeChild, 1);
    duk_put_prop_string(ctx, -2, "removeChild");
    duk_push_c_function(ctx, js_node_remove, 0);
    duk_put_prop_string(ctx, -2, "remove");
    duk_push_c_function(ctx, js_setAttribute, 2);
    duk_put_prop_string(ctx, -2, "setAttribute");
    duk_push_c_function(ctx, js_getAttribute, 1);
    duk_put_prop_string(ctx, -2, "getAttribute");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "addEventListener");
    duk_push_c_function(ctx, js_querySelector, 1);
    duk_put_prop_string(ctx, -2, "querySelector");
    duk_push_c_function(ctx, js_querySelectorAll, 1);
    duk_put_prop_string(ctx, -2, "querySelectorAll");

    const struct { const char *name; duk_c_function get; duk_c_function set; } props[] = {
        {"textContent", js_get_textContent, js_set_textContent},
        {"innerText", js_get_textContent, js_set_textContent},
        {"innerHTML", js_get_innerHTML, js_set_innerHTML},
        {"tagName", js_get_tagName, 0},
        {"nodeName", js_get_tagName, 0},
        {"nodeType", js_get_nodeType, 0},
        {"id", js_get_id, js_set_id},
        {"className", js_get_className, js_set_className},
        {"parentNode", js_get_parentNode, 0},
        {"firstChild", js_get_firstChild, 0},
        {"lastChild", js_get_lastChild, 0},
        {"nextSibling", js_get_nextSibling, 0},
        {"previousSibling", js_get_prevSibling, 0},
        {"childNodes", js_get_childNodes, 0},
        {"children", js_get_children, 0},
        {"style", js_get_style, 0},
        {"classList", js_get_classList, 0},
    };
    duk_idx_t proto_idx = duk_get_top(ctx) - 1;
    for (unsigned long i = 0; i < sizeof props / sizeof props[0]; i++) {
        duk_push_string(ctx, props[i].name);
        duk_push_c_function(ctx, props[i].get, 0);
        if (props[i].set)
            duk_push_c_function(ctx, props[i].set, 1);
        duk_uint_t flags = DUK_DEFPROP_HAVE_GETTER |
                           DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_SET_CONFIGURABLE;
        if (props[i].set)
            flags |= DUK_DEFPROP_HAVE_SETTER;
        duk_def_prop(ctx, proto_idx, flags);
    }
    duk_put_global_string(ctx, "__wc_node_proto");
}

static void install_globals(duk_context *ctx)
{
    install_node_proto(ctx);

    duk_push_object(ctx);
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "log");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "warn");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "error");
    duk_push_c_function(ctx, js_console, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "info");
    duk_put_global_string(ctx, "console");

    duk_push_c_function(ctx, js_alert, 1);
    duk_put_global_string(ctx, "alert");

    duk_push_c_function(ctx, js_host_fetch, DUK_VARARGS);
    duk_put_global_string(ctx, "__wc_fetch");
    duk_push_c_function(ctx, js_timer_error, 1);
    duk_put_global_string(ctx, "__wc_timer_error");
    duk_push_c_function(ctx, js_ls_get, 1);
    duk_put_global_string(ctx, "__wc_ls_get");
    duk_push_c_function(ctx, js_ls_set, 2);
    duk_put_global_string(ctx, "__wc_ls_set");
    duk_push_c_function(ctx, js_ls_remove, 1);
    duk_put_global_string(ctx, "__wc_ls_remove");
    duk_push_c_function(ctx, js_ls_clear, 0);
    duk_put_global_string(ctx, "__wc_ls_clear");
    duk_push_c_function(ctx, js_ls_key, 1);
    duk_put_global_string(ctx, "__wc_ls_key");
    duk_push_c_function(ctx, js_ls_length, 0);
    duk_put_global_string(ctx, "__wc_ls_length");

    duk_push_object(ctx);
    duk_push_c_function(ctx, js_getElementById, 1);
    duk_put_prop_string(ctx, -2, "getElementById");
    duk_push_c_function(ctx, js_doc_createElement, 1);
    duk_put_prop_string(ctx, -2, "createElement");
    duk_push_c_function(ctx, js_doc_createTextNode, 1);
    duk_put_prop_string(ctx, -2, "createTextNode");
    duk_push_c_function(ctx, js_querySelector, 1);
    duk_put_prop_string(ctx, -2, "querySelector");
    duk_push_c_function(ctx, js_querySelectorAll, 1);
    duk_put_prop_string(ctx, -2, "querySelectorAll");
    duk_push_c_function(ctx, js_doc_write, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "write");
    duk_push_c_function(ctx, js_doc_writeln, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "writeln");
    duk_push_c_function(ctx, js_addEventListener, DUK_VARARGS);
    duk_put_prop_string(ctx, -2, "addEventListener");
    const struct { const char *name; duk_c_function get; duk_c_function set; } dprops[] = {
        {"body", js_doc_get_body, 0},
        {"head", js_doc_get_head, 0},
        {"documentElement", js_doc_get_documentElement, 0},
        {"title", js_doc_get_title, js_doc_set_title},
    };
    duk_idx_t doc_idx = duk_get_top(ctx) - 1;
    for (unsigned long i = 0; i < sizeof dprops / sizeof dprops[0]; i++) {
        duk_push_string(ctx, dprops[i].name);
        duk_push_c_function(ctx, dprops[i].get, 0);
        duk_uint_t flags = DUK_DEFPROP_HAVE_GETTER |
                           DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_SET_CONFIGURABLE;
        if (dprops[i].set) {
            duk_push_c_function(ctx, dprops[i].set, 1);
            flags |= DUK_DEFPROP_HAVE_SETTER;
        }
        duk_def_prop(ctx, doc_idx, flags);
    }
    duk_push_string(ctx, "complete");
    duk_put_prop_string(ctx, -2, "readyState");
    duk_put_global_string(ctx, "document");

    /* window === globalThis; location/navigator/screen minimal stubs. */
    duk_push_global_object(ctx);
    duk_put_global_string(ctx, "window");
    duk_push_global_object(ctx);
    duk_put_global_string(ctx, "self");

    duk_push_object(ctx);
    duk_push_string(ctx, base_url ? base_url : "");
    duk_put_prop_string(ctx, -2, "href");
    {
        char host[96], scheme[12];
        origin_host(base_url ? base_url : "", host, sizeof host, scheme, sizeof scheme);
        if (!host[0]) { jcopy(host, sizeof host, "localhost"); jcopy(scheme, sizeof scheme, "http"); }
        char origin[128];
        jcopy(origin, sizeof origin, scheme);
        jcopy(origin + jlen(origin), sizeof origin - jlen(origin), "://");
        jcopy(origin + jlen(origin), sizeof origin - jlen(origin), host);
        duk_push_string(ctx, scheme);
        duk_put_prop_string(ctx, -2, "protocol");
        duk_push_string(ctx, host);
        duk_put_prop_string(ctx, -2, "host");
        duk_push_string(ctx, host);
        duk_put_prop_string(ctx, -2, "hostname");
        duk_push_string(ctx, origin);
        duk_put_prop_string(ctx, -2, "origin");
        const char *p = base_url ? base_url : "";
        while (*p && *p != ':') p++;
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') p += 3;
        while (*p && *p != '/' && *p != '?' && *p != '#') p++;
        char path[128];
        unsigned long pn = 0;
        if (*p == '/') {
            while (*p && *p != '?' && *p != '#' && pn + 1 < sizeof path)
                path[pn++] = *p++;
        } else {
            path[pn++] = '/';
        }
        path[pn] = '\0';
        duk_push_string(ctx, path);
        duk_put_prop_string(ctx, -2, "pathname");
        duk_push_string(ctx, "");
        duk_put_prop_string(ctx, -2, "search");
        duk_push_string(ctx, "");
        duk_put_prop_string(ctx, -2, "hash");
    }
    duk_put_global_string(ctx, "location");

    duk_push_object(ctx);
    duk_push_string(ctx, "Mozilla/5.0 (WindClone; x86_64)");
    duk_put_prop_string(ctx, -2, "userAgent");
    duk_push_string(ctx, "fr");
    duk_put_prop_string(ctx, -2, "language");
    duk_put_global_string(ctx, "navigator");

    duk_push_object(ctx);
    duk_push_int(ctx, 60);
    duk_put_prop_string(ctx, -2, "width");
    duk_push_int(ctx, 20);
    duk_put_prop_string(ctx, -2, "height");
    duk_put_global_string(ctx, "screen");
}

/* --- script runner ------------------------------------------------------ */

static void log_js_error(int idx, const char *msg)
{
    char line[360];
    unsigned long n = 0;
    char num[16];
    unsigned long k = 0;
    if (idx == 0) num[k++] = '0';
    while (idx > 0 && k < sizeof num) { num[k++] = (char)('0' + idx % 10); idx /= 10; }
    const char *p = "js: erreur script ";
    for (unsigned long i = 0; p[i] && n + 1 < sizeof line; i++) line[n++] = p[i];
    while (k > 0 && n + 1 < sizeof line) line[n++] = num[--k];
    if (n + 2 < sizeof line) { line[n++] = ':'; line[n++] = ' '; }
    for (unsigned long i = 0; msg && msg[i] && n + 1 < sizeof line; i++) {
        char c = msg[i];
        if (c == '\n' || c == '\r') c = ' ';
        line[n++] = c;
    }
    line[n++] = '\n';
    wc_write(1, line, n);
    /* keep only the first line/part for readability */
}

static int eval_script(const char *code, unsigned len, int idx,
                       unsigned long deadline_page)
{
    if (wc_ticks() > deadline_page) {
        log_js_error(idx, "budget JavaScript de la page depasse");
        return 1;
    }
    unsigned long dl = wc_ticks() + JS_TIMEOUT_TICKS;
    wc_port_set_deadline(dl);
    int rc = duk_peval_lstring(g_ctx, code, (duk_size_t)len);
    wc_port_set_deadline(0);
    if (rc != 0) {
        const char *msg = duk_safe_to_string(g_ctx, -1);
        log_js_error(idx, msg ? msg : "erreur inconnue");
        duk_pop(g_ctx);
        return 1;
    }
    duk_pop(g_ctx);
    return 0;
}

unsigned br_js_run_page(char *pagebuf, unsigned plen, const char *url,
                        unsigned cap)
{
    unsigned long start = wc_ticks();
    node_count = 0;
    body_id = head_id = html_id = title_id = -1;
    script_pool_len = 0;
    script_count = 0;
    dom_dirty = 0;
    base_url = url ? url : "";
    g_ctx = 0;

    int root = new_node(JS_DOC, 0);
    if (root < 0)
        return 0;
    parse_html(pagebuf, plen, root);

    body_id = find_tag(root, "body");
    head_id = find_tag(root, "head");
    html_id = find_tag(root, "html");
    title_id = find_tag(root, "title");
    if (body_id < 0) {
        body_id = new_node(JS_ELEM, "body");
        if (body_id >= 0) {
            int c = nodes[root].first;
            while (c >= 0) {
                int nx = nodes[c].next;
                append_child_node(body_id, c);
                c = nx;
            }
            append_child_node(root, body_id);
        }
    }

    if (script_count == 0) {
        /* Nothing to execute: leave the raw HTML and its digest untouched. */
        return 0;
    }

    duk_context *ctx = duk_create_heap(
        (duk_alloc_function)duk_port_alloc,
        (duk_realloc_function)duk_port_realloc,
        (duk_free_function)duk_port_free,
        0, 0);
    if (!ctx) {
        js_log_line("js: erreur ", "impossible de creer le moteur Duktape");
        return 0;
    }
    g_ctx = ctx;
    install_globals(ctx);
    if (duk_peval_string(ctx, js_prelude) != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        js_log_line("js: erreur prelude: ", msg ? msg : "?");
        duk_pop(ctx);
        duk_destroy_heap(ctx);
        g_ctx = 0;
        return 0;
    }
    duk_pop(ctx);

    int ok = 0, errors = 0;
    unsigned long page_deadline = start + JS_PAGE_TICKS;
    for (int i = 0; i < script_count; i++) {
        struct js_script *sc = &scripts[i];
        const char *code = 0;
        unsigned len = 0;
        if (sc->src[0]) {
            int secure = 0;
            char full[256];
            if (!resolve_same_origin(sc->src, full, sizeof full, &secure)) {
                log_js_error(i + 1, "script externe hors domaine refuse");
                errors++;
                continue;
            }
            if (!fetch_url_raw("GET", sc->src, "", netbuf, sizeof netbuf)) {
                log_js_error(i + 1, "script externe introuvable");
                errors++;
                continue;
            }
            len = (unsigned)jlen(netbuf);
            if (len > 60000) {
                log_js_error(i + 1, "script externe trop volumineux");
                errors++;
                continue;
            }
            code = netbuf;
        } else {
            if (sc->too_big) {
                log_js_error(i + 1, "script trop volumineux");
                errors++;
                continue;
            }
            code = script_pool + sc->off;
            len = sc->len;
        }
        if (eval_script(code, len, i + 1, page_deadline) == 0)
            ok++;
        else
            errors++;
    }

    /* Run timers queued by the scripts, catching timer errors separately. */
    if (duk_peval_string(ctx, "__wc_pump_timers()") != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        js_log_line("js: erreur timer: ", msg ? msg : "?");
        duk_pop(ctx);
    } else {
        duk_pop(ctx);
    }

    unsigned long ms = (wc_ticks() - start) * 10UL;
    char stats[128];
    unsigned long sn = 0;
    const char *pz = "js: scripts=";
    while (*pz) stats[sn++] = *pz++;
    char num[16];
    int k = 0;
    if (script_count == 0) num[k++] = '0';
    int v = script_count;
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " ok=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; v = ok;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " erreurs=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; v = errors;
    if (v == 0) num[k++] = '0';
    while (v > 0 && k < 16) { num[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = " time=";
    while (*pz) stats[sn++] = *pz++;
    k = 0; unsigned long mv = ms;
    if (mv == 0) num[k++] = '0';
    while (mv > 0 && k < 16) { num[k++] = (char)('0' + mv % 10); mv /= 10; }
    while (k > 0) stats[sn++] = num[--k];
    pz = "ms\n";
    while (*pz) stats[sn++] = *pz++;
    wc_write(1, stats, sn);

    duk_destroy_heap(ctx);
    g_ctx = 0;

    if (!dom_dirty)
        return 0;

    ser_reset(pagebuf, cap);
    serialize_children(root);
    if (ser_len < cap) {
        pagebuf[ser_len] = '\0';
        return (unsigned)ser_len;
    }
    pagebuf[cap ? cap - 1 : 0] = '\0';
    return cap ? cap - 1 : 0;
}
