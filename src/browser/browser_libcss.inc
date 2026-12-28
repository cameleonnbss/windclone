/* WindClone — libcss (NetSurf, MIT) bridge for browser_gfx.c.
 *
 * The home cascade stays in charge of author selectors that libcss cannot
 * express here (flex/grid placement, transforms, gradients, shadows, @media
 * counters); libcss computes the standard CSS 2.1/3 properties (display,
 * colors, fonts, margins, padding, borders, sizes, positioning, alignment)
 * and overrides the home style field by field.  The CSS text is pooled per
 * render, libcss has its own bump arena reset at the same time, and at most
 * LCSS_MAX_NODES elements are selected so a huge page cannot exhaust memory.
 */
#define LCSS_POOL_CAP (384 * 1024)
#define LCSS_BLKS 16
#define LCSS_MAX_NODES 1024

static char lcss_pool[LCSS_POOL_CAP];
static int lcss_pool_n, lcss_nblk;
static struct { int off, len, ua; } lcss_blk[LCSS_BLKS];
static int lcss_active, lcss_sheets, lcss_selected, lcss_failed;
static css_select_ctx *lcss_ctx;
static css_media lcss_media;
static css_unit_ctx lcss_uctx;
static uint16_t lcss_slot[GD_MAX];
static css_computed_style *lcss_styles[LCSS_MAX_NODES];
static css_select_results *lcss_res[LCSS_MAX_NODES];
static uint8_t lcss_composed[LCSS_MAX_NODES];
static css_stylesheet *lcss_sheet_list[LCSS_BLKS + 2];
static int lcss_nsheets;
static int lcss_ncache;

static const char lcss_ua_css[] =
    "html,body,div,p,section,article,header,footer,main,nav,aside,figure,"
    "figcaption,form,fieldset,details,address,center,h1,h2,h3,h4,h5,h6,"
    "ul,ol,li,dl,dt,dd,blockquote,pre,hr,table,caption,thead,tbody,tfoot,tr,td,th"
    "{display:block}"
    "head,script,style,title,meta,link{display:none}"
    "span,a,b,strong,i,em,u,ins,s,del,strike,small,big,sub,sup,code,mark,"
    "label,br,input,button,select,textarea,img{display:inline}"
    "html,body{margin:0;padding:0}"
    "body{color:#1f2328;background-color:#ffffff;font-size:13px}"
    "h1{font-size:28px;font-weight:bold;margin:10px 0}"
    "h2{font-size:22px;font-weight:bold;margin:12px 0 6px 0}"
    "h3{font-size:17px;font-weight:bold;margin:10px 0 5px 0}"
    "h4{font-weight:bold;margin:8px 0 4px 0}"
    "h5,h6{font-size:11px;font-weight:bold;color:#57606a;margin:6px 0 3px 0}"
    "p{margin:8px 0}"
    "strong,b{font-weight:bold}"
    "em,i,cite,var,dfn{font-style:italic}"
    "u,ins{text-decoration:underline}"
    "s,del,strike{color:#6e7781}"
    "small,sub,sup{font-size:11px}"
    "big{font-size:17px}"
    "mark{background-color:#fff8c5}"
    "code,kbd,samp,tt{font-size:11px;background-color:#eff1f3}"
    "pre{font-size:13px;background-color:#f6f8fa;white-space:pre;border-radius:6px;"
    "margin:8px 0;padding:8px 10px;border:1px solid #d0d7de}"
    "blockquote{margin:8px 0;padding-left:12px;color:#57606a;border-left:3px solid #d0d7de}"
    "a{color:#0969da;text-decoration:underline}"
    "ul,ol{margin:6px 0;padding-left:24px}"
    "li{display:list-item;margin-bottom:2px}"
    "dl{margin:6px 0}"
    "dt{font-weight:bold}"
    "dd{margin-left:20px;margin-bottom:2px}"
    "hr{margin:8px 0;height:1px;background-color:#d0d7de;border:0}"
    "table{display:table;margin:8px 0;border:1px solid #d0d7de}"
    "thead,tbody,tfoot{display:block}"
    "tr{display:table-row}"
    "td,th{display:table-cell;padding:5px;border:1px solid #d0d7de}"
    "th{font-weight:bold;background-color:#f6f8fa;text-align:center}"
    "caption{display:block;font-weight:bold;text-align:center;margin-bottom:4px}"
    "img{display:inline-block}"
    "input{display:inline-block;height:24px;padding-left:6px;padding-right:6px}"
    "button{display:inline-block;background-color:#f6f8fa;border:1px solid #d0d7de;"
    "border-radius:6px;padding:5px 10px;font-weight:bold}"
    "textarea,select{display:inline-block;background-color:#ffffff;border:1px solid #d0d7de;"
    "border-radius:5px;padding:4px 6px}"
    "textarea{width:240px;height:60px}"
    "select{height:24px}";

static int lc_ni(void *node)
{
    int v = (int)(intptr_t)node - 1;
    if (v < 0 || v >= gd_n || gd[v].type != 1) return -1;
    return v;
}

static void *lc_node(int ni) { return (void *)(intptr_t)(ni + 1); }

static void lc_copy_lwc(lwc_string *s, char *out, int cap, int lower)
{
    if (!s || cap <= 0) { if (cap > 0) out[0] = '\0'; return; }
    int n = (int)lwc_string_length(s);
    const char *d = lwc_string_data(s);
    int i = 0;
    for (; i < n && i + 1 < cap; i++) {
        char c = d[i];
        if (lower && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        out[i] = c;
    }
    out[i] = '\0';
}

static int lc_streq(const char *a, const char *b, int caseless)
{
    int i = 0;
    for (;;) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (caseless) {
            if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        }
        if (ca != cb) return 0;
        if (!ca) return 1;
        i++;
    }
}

static int lc_attr_name(void *node, lwc_string *name, char *out, int cap)
{
    int ni = lc_ni(node);
    char nm[32];
    if (ni < 0) return 0;
    lc_copy_lwc(name, nm, sizeof nm, 1);
    return gd_get_attr(ni, nm, out, cap);
}

static css_error lc_node_name(void *pw, void *node, css_qname *qname)
{
    (void)pw;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    qname->ns = NULL;
    if (lwc_intern_string(gd[ni].tag, strlen(gd[ni].tag), &qname->name) != lwc_error_ok)
        return CSS_NOMEM;
    return CSS_OK;
}

static css_error lc_node_classes(void *pw, void *node, lwc_string ***classes, uint32_t *n_classes)
{
    (void)pw;
    *classes = NULL;
    *n_classes = 0;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    const char *s = gd_attr_s(ni, gd[ni].cls_off);
    int n = 0;
    for (int i = 0; s[i];) {
        while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r') i++;
        if (!s[i]) break;
        while (s[i] && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r') i++;
        n++;
    }
    if (n <= 0) return CSS_OK;
    lwc_string **arr = (lwc_string **)wc_lcss_calloc((size_t)n, sizeof(lwc_string *));
    if (!arr) return CSS_NOMEM;
    int k = 0;
    for (int i = 0; s[i] && k < n;) {
        while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r') i++;
        int st = i;
        while (s[i] && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r') i++;
        if (i > st) {
            if (lwc_intern_string(s + st, (size_t)(i - st), &arr[k]) != lwc_error_ok) return CSS_NOMEM;
            k++;
        }
    }
    *classes = arr;
    *n_classes = (uint32_t)k;
    return CSS_OK;
}

static css_error lc_node_id(void *pw, void *node, lwc_string **id)
{
    (void)pw;
    *id = NULL;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    const char *s = gd_attr_s(ni, gd[ni].id_off);
    if (!s[0]) return CSS_OK;
    if (lwc_intern_string(s, strlen(s), id) != lwc_error_ok) return CSS_NOMEM;
    return CSS_OK;
}

static css_error lc_named_ancestor_node(void *pw, void *node, const css_qname *qname, void **ancestor)
{
    (void)pw;
    *ancestor = NULL;
    int ni = lc_ni(node);
    char nm[32];
    lc_copy_lwc(qname->name, nm, sizeof nm, 1);
    if (ni < 0) return CSS_BADPARM;
    for (int p = gd[ni].parent; p >= 0 && p != gd_root; p = gd[p].parent) {
        if (gd[p].type == 1 && lc_streq(gd[p].tag, nm, 1)) { *ancestor = lc_node(p); break; }
    }
    return CSS_OK;
}

static css_error lc_named_parent_node(void *pw, void *node, const css_qname *qname, void **parent)
{
    (void)pw;
    *parent = NULL;
    int ni = lc_ni(node);
    char nm[32];
    lc_copy_lwc(qname->name, nm, sizeof nm, 1);
    if (ni < 0) return CSS_BADPARM;
    int p = gd[ni].parent;
    while (p >= 0 && p != gd_root && gd[p].type != 1) p = gd[p].parent;
    if (p >= 0 && p != gd_root && lc_streq(gd[p].tag, nm, 1)) *parent = lc_node(p);
    return CSS_OK;
}

static int lc_prev_element(int ni)
{
    int p = gd[ni].parent;
    if (p < 0) return -1;
    int prev = -1;
    for (int c = gd[p].first; c >= 0; c = gd[c].next) {
        if (c == ni) break;
        if (gd[c].type == 1) prev = c;
    }
    return prev;
}

static css_error lc_named_sibling_node(void *pw, void *node, const css_qname *qname, void **sibling)
{
    (void)pw;
    *sibling = NULL;
    int ni = lc_ni(node);
    char nm[32];
    lc_copy_lwc(qname->name, nm, sizeof nm, 1);
    if (ni < 0) return CSS_BADPARM;
    int prev = lc_prev_element(ni);
    if (prev >= 0 && lc_streq(gd[prev].tag, nm, 1)) *sibling = lc_node(prev);
    return CSS_OK;
}

static css_error lc_named_generic_sibling_node(void *pw, void *node, const css_qname *qname, void **sibling)
{
    (void)pw;
    *sibling = NULL;
    int ni = lc_ni(node);
    char nm[32];
    lc_copy_lwc(qname->name, nm, sizeof nm, 1);
    if (ni < 0) return CSS_BADPARM;
    int p = gd[ni].parent;
    if (p < 0) return CSS_OK;
    for (int c = gd[p].first; c >= 0 && c != ni; c = gd[c].next) {
        if (gd[c].type == 1 && lc_streq(gd[c].tag, nm, 1)) { *sibling = lc_node(c); break; }
    }
    return CSS_OK;
}

static css_error lc_parent_node(void *pw, void *node, void **parent)
{
    (void)pw;
    *parent = NULL;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    int p = gd[ni].parent;
    while (p >= 0 && p != gd_root && gd[p].type != 1) p = gd[p].parent;
    if (p >= 0 && p != gd_root) *parent = lc_node(p);
    return CSS_OK;
}

static css_error lc_sibling_node(void *pw, void *node, void **sibling)
{
    (void)pw;
    *sibling = NULL;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    int prev = lc_prev_element(ni);
    if (prev >= 0) *sibling = lc_node(prev);
    return CSS_OK;
}

static css_error lc_node_has_name(void *pw, void *node, const css_qname *qname, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char nm[32];
    lc_copy_lwc(qname->name, nm, sizeof nm, 1);
    *match = ni >= 0 && lc_streq(gd[ni].tag, nm, 1);
    return CSS_OK;
}

static css_error lc_node_has_class(void *pw, void *node, lwc_string *name, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char nm[64];
    lc_copy_lwc(name, nm, sizeof nm, 0);
    *match = ni >= 0 && gd_has_class(ni, nm, strlen(nm));
    return CSS_OK;
}

static css_error lc_node_has_id(void *pw, void *node, lwc_string *name, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char nm[64];
    lc_copy_lwc(name, nm, sizeof nm, 0);
    *match = ni >= 0 && lc_streq(gd_attr_s(ni, gd[ni].id_off), nm, 0);
    return CSS_OK;
}

static css_error lc_node_has_attribute(void *pw, void *node, const css_qname *qname, bool *match)
{
    (void)pw;
    char v[2];
    *match = lc_attr_name(node, qname->name, v, sizeof v);
    return CSS_OK;
}

static css_error lc_attr_cmp(void *node, const css_qname *qname, lwc_string *val, int mode, bool *match)
{
    char v[256], w[256];
    *match = false;
    if (!lc_attr_name(node, qname->name, v, sizeof v)) return CSS_OK;
    lc_copy_lwc(val, w, sizeof w, 0);
    int vl = (int)strlen(v), wl = (int)strlen(w);
    switch (mode) {
    case 0: *match = vl == wl && lc_streq(v, w, 0); break;
    case 1: *match = vl >= wl && lc_streq(v, w, 0) && (vl == wl || v[wl] == '-'); break;
    case 2: {
        int i = 0;
        while (i < vl) {
            while (i < vl && (v[i] == ' ' || v[i] == '\t')) i++;
            int st = i;
            while (i < vl && v[i] != ' ' && v[i] != '\t') i++;
            if (i - st == wl) {
                int ok = 1;
                for (int k = 0; k < wl; k++) if (v[st + k] != w[k]) { ok = 0; break; }
                if (ok) { *match = true; break; }
            }
        }
        break;
    }
    case 3: *match = vl >= wl && !memcmp(v, w, (size_t)wl); break;
    case 4: *match = vl >= wl && !memcmp(v + vl - wl, w, (size_t)wl); break;
    default: {
        if (wl > 0) for (int i = 0; i + wl <= vl; i++)
            if (!memcmp(v + i, w, (size_t)wl)) { *match = true; break; }
        break;
    }
    }
    return CSS_OK;
}

static css_error lc_node_has_attribute_equal(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 0, m); }
static css_error lc_node_has_attribute_dashmatch(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 1, m); }
static css_error lc_node_has_attribute_includes(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 2, m); }
static css_error lc_node_has_attribute_prefix(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 3, m); }
static css_error lc_node_has_attribute_suffix(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 4, m); }
static css_error lc_node_has_attribute_substring(void *pw, void *node, const css_qname *q, lwc_string *v, bool *m)
{ (void)pw; return lc_attr_cmp(node, q, v, 5, m); }

static css_error lc_node_is_root(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    *match = ni >= 0 && gd[ni].parent == gd_root;
    return CSS_OK;
}

static css_error lc_node_count_siblings(void *pw, void *node, bool same_name, bool after, int32_t *count)
{
    (void)pw;
    *count = 0;
    int ni = lc_ni(node);
    if (ni < 0) return CSS_BADPARM;
    int p = gd[ni].parent;
    if (p < 0) return CSS_OK;
    int seen = 0;
    for (int c = gd[p].first; c >= 0; c = gd[c].next) {
        if (c == ni) { seen = 1; continue; }
        if (!after && seen) continue;
        if (after && !seen) continue;
        if (gd[c].type != 1) continue;
        if (same_name && !lc_streq(gd[c].tag, gd[ni].tag, 1)) continue;
        (*count)++;
    }
    return CSS_OK;
}

static css_error lc_node_is_empty(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    *match = false;
    if (ni < 0) return CSS_BADPARM;
    *match = true;
    for (int c = gd[ni].first; c >= 0; c = gd[c].next) {
        if (gd[c].type == 1) { *match = false; break; }
        if (gd[c].type == 3) {
            const char *t = gd_txt + gd[c].toff;
            int l = gd[c].tlen;
            for (int i = 0; i < l; i++)
                if (t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r') { *match = false; break; }
            if (!*match) break;
        }
    }
    return CSS_OK;
}

static css_error lc_node_is_link(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char v[2];
    *match = ni >= 0 && (gd_tag_is(ni, "a") || gd_tag_is(ni, "area")) &&
             gd_get_attr(ni, "href", v, sizeof v);
    return CSS_OK;
}

static css_error lc_false(void *pw, void *node, bool *match)
{ (void)pw; (void)node; *match = false; return CSS_OK; }

static css_error lc_node_is_hover(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    *match = false;
    if (ni < 0 || !g_allow_hover || g_hover_node < 0) return CSS_OK;
    int cur = g_hover_node;
    for (int guard = 0; cur >= 0 && guard < 64; guard++) {
        if (cur == ni) { *match = true; g_n_hoverm++; break; }
        if (cur == gd_root) break;
        cur = gd[cur].parent;
    }
    return CSS_OK;
}

static css_error lc_node_is_focus(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    *match = ni >= 0 && g_focus_node >= 0 && ni == g_focus_node;
    if (*match) g_n_focusm++;
    return CSS_OK;
}

static css_error lc_node_is_enabled(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char v[2];
    *match = false;
    if (ni < 0) return CSS_OK;
    if (gd_tag_is(ni, "input") || gd_tag_is(ni, "button") || gd_tag_is(ni, "select") ||
        gd_tag_is(ni, "textarea") || gd_tag_is(ni, "fieldset") || gd_tag_is(ni, "option"))
        *match = !gd_get_attr(ni, "disabled", v, sizeof v);
    return CSS_OK;
}

static css_error lc_node_is_disabled(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char v[2];
    *match = ni >= 0 && gd_get_attr(ni, "disabled", v, sizeof v);
    return CSS_OK;
}

static css_error lc_node_is_checked(void *pw, void *node, bool *match)
{
    (void)pw;
    int ni = lc_ni(node);
    char v[2];
    *match = ni >= 0 && gd_get_attr(ni, "checked", v, sizeof v);
    return CSS_OK;
}

static css_error lc_node_is_lang(void *pw, void *node, lwc_string *lang, bool *match)
{ (void)pw; (void)node; (void)lang; *match = false; return CSS_OK; }

static css_error lc_presentational_hint(void *pw, void *node, uint32_t *nhints, css_hint **hints)
{ (void)pw; (void)node; *nhints = 0; *hints = NULL; return CSS_OK; }

static css_error lc_ua_default(void *pw, uint32_t property, css_hint *hint)
{
    (void)pw;
    if (property == CSS_PROP_COLOR) {
        hint->data.color = 0xff000000u;
        hint->status = CSS_COLOR_COLOR;
        return CSS_OK;
    }
    if (property == CSS_PROP_FONT_FAMILY) {
        hint->data.strings = NULL;
        hint->status = CSS_FONT_FAMILY_SANS_SERIF;
        return CSS_OK;
    }
    if (property == CSS_PROP_QUOTES) {
        hint->data.strings = NULL;
        hint->status = CSS_QUOTES_NONE;
        return CSS_OK;
    }
    return CSS_INVALID;
}

static css_error lc_set_node_data(void *pw, void *node, void *data)
{
    (void)pw; (void)node; (void)data;
    return CSS_OK;
}

static css_error lc_get_node_data(void *pw, void *node, void **data)
{ (void)pw; (void)node; *data = NULL; return CSS_OK; }

static css_error lc_resolve(void *pw, const char *base, lwc_string *rel, lwc_string **abs)
{
    (void)pw; (void)base;
    if (!rel) { *abs = NULL; return CSS_INVALID; }
    int rl = (int)lwc_string_length(rel);
    const char *rd = lwc_string_data(rel);
    if (rl <= 0 || rl >= BR_URL_MAX - 8) { *abs = NULL; return CSS_INVALID; }
    char raw[BR_URL_MAX], full[BR_URL_MAX];
    for (int i = 0; i < rl; i++) raw[i] = rd[i];
    raw[rl] = '\0';
    if (starts(raw, "http://") || starts(raw, "https://") || starts(raw, "data:") ||
        starts(raw, "about:"))
        scopy(full, sizeof full, raw);
    else
        resolve_link(raw, full);
    if (lwc_intern_string(full, (size_t)slen(full), abs) != lwc_error_ok) {
        *abs = NULL;
        return CSS_NOMEM;
    }
    return CSS_OK;
}

static css_select_handler lcss_handler;

static void lcss_handler_init(void)
{
    memset(&lcss_handler, 0, sizeof lcss_handler);
    lcss_handler.handler_version = CSS_SELECT_HANDLER_VERSION_1;
    lcss_handler.node_name = lc_node_name;
    lcss_handler.node_classes = lc_node_classes;
    lcss_handler.node_id = lc_node_id;
    lcss_handler.named_ancestor_node = lc_named_ancestor_node;
    lcss_handler.named_parent_node = lc_named_parent_node;
    lcss_handler.named_sibling_node = lc_named_sibling_node;
    lcss_handler.named_generic_sibling_node = lc_named_generic_sibling_node;
    lcss_handler.parent_node = lc_parent_node;
    lcss_handler.sibling_node = lc_sibling_node;
    lcss_handler.node_has_name = lc_node_has_name;
    lcss_handler.node_has_class = lc_node_has_class;
    lcss_handler.node_has_id = lc_node_has_id;
    lcss_handler.node_has_attribute = lc_node_has_attribute;
    lcss_handler.node_has_attribute_equal = lc_node_has_attribute_equal;
    lcss_handler.node_has_attribute_dashmatch = lc_node_has_attribute_dashmatch;
    lcss_handler.node_has_attribute_includes = lc_node_has_attribute_includes;
    lcss_handler.node_has_attribute_prefix = lc_node_has_attribute_prefix;
    lcss_handler.node_has_attribute_suffix = lc_node_has_attribute_suffix;
    lcss_handler.node_has_attribute_substring = lc_node_has_attribute_substring;
    lcss_handler.node_is_root = lc_node_is_root;
    lcss_handler.node_count_siblings = lc_node_count_siblings;
    lcss_handler.node_is_empty = lc_node_is_empty;
    lcss_handler.node_is_link = lc_node_is_link;
    lcss_handler.node_is_visited = lc_false;
    lcss_handler.node_is_hover = lc_node_is_hover;
    lcss_handler.node_is_active = lc_false;
    lcss_handler.node_is_focus = lc_node_is_focus;
    lcss_handler.node_is_enabled = lc_node_is_enabled;
    lcss_handler.node_is_disabled = lc_node_is_disabled;
    lcss_handler.node_is_checked = lc_node_is_checked;
    lcss_handler.node_is_target = lc_false;
    lcss_handler.node_is_lang = lc_node_is_lang;
    lcss_handler.node_presentational_hint = lc_presentational_hint;
    lcss_handler.ua_default_for_property = lc_ua_default;
    lcss_handler.set_libcss_node_data = lc_set_node_data;
    lcss_handler.get_libcss_node_data = lc_get_node_data;
}

static void g_lcss_frame_reset(void)
{
    for (int i = 0; i < lcss_ncache; i++) {
        if (lcss_composed[i] && lcss_styles[i]) css_computed_style_destroy(lcss_styles[i]);
    }
    for (int i = 0; i < lcss_ncache; i++) {
        if (lcss_res[i]) css_select_results_destroy(lcss_res[i]);
    }
    if (lcss_ctx) { css_select_ctx_destroy(lcss_ctx); lcss_ctx = NULL; }
    for (int i = 0; i < lcss_nsheets; i++) {
        if (lcss_sheet_list[i]) css_stylesheet_destroy(lcss_sheet_list[i]);
    }
    wc_lcss_arena_reset();
    wc_lwapcaplet_reset();
    lcss_nsheets = 0;
    lcss_ncache = 0;
    lcss_ctx = NULL;
    lcss_pool_n = 0;
    lcss_nblk = 0;
    lcss_active = 0;
    lcss_sheets = 0;
    lcss_selected = 0;
    lcss_failed = 0;
    lcss_ctx = NULL;
    lcss_ncache = 0;
    memset(lcss_slot, 0, sizeof lcss_slot);
    wc_lcss_reset();
}

static void g_lcss_src_add(const char *css, int len, int ua)
{
    if (!css || len <= 0) return;
    if (lcss_failed) return;
    if (lcss_nblk >= LCSS_BLKS || lcss_pool_n + len > LCSS_POOL_CAP) {
        lcss_failed = 1;
        return;
    }
    int off = lcss_pool_n;
    memcpy(lcss_pool + off, css, (size_t)len);
    lcss_pool_n += len;
    lcss_blk[lcss_nblk].off = off;
    lcss_blk[lcss_nblk].len = len;
    lcss_blk[lcss_nblk].ua = ua;
    lcss_nblk++;
}

static void g_lcss_build(void)
{
    wc_lcss_reset();
    lcss_active = 0;
    lcss_selected = 0;
    lcss_ncache = 0;
    memset(lcss_slot, 0, sizeof lcss_slot);
    lcss_ctx = NULL;
    lcss_sheets = 0;
    if (lcss_failed) return;
    lcss_handler_init();
    memset(&lcss_media, 0, sizeof lcss_media);
    lcss_media.type = CSS_MEDIA_SCREEN;
    lcss_media.width = GFX_W;
    lcss_media.height = GFX_H;
    memset(&lcss_uctx, 0, sizeof lcss_uctx);
    lcss_uctx.viewport_width = GFX_W;
    lcss_uctx.viewport_height = GFX_H;
    lcss_uctx.font_size_default = 13 << CSS_RADIX_POINT;
    lcss_uctx.font_size_minimum = 6 << CSS_RADIX_POINT;
    if (css_select_ctx_create(&lcss_ctx) != CSS_OK || !lcss_ctx) { lcss_ctx = NULL; return; }
    lcss_nsheets = 0;
    int nblocks = lcss_nblk;
    /* Built-in UA sheet first. */
    {
        css_stylesheet_params p;
        css_stylesheet *sheet = NULL;
        memset(&p, 0, sizeof p);
        p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
        p.level = CSS_LEVEL_3;
        p.charset = "UTF-8";
        p.url = "wc:ua.css";
        p.title = "wc-ua";
        p.resolve = lc_resolve;
        css_error e1 = css_stylesheet_create(&p, &sheet);
        if (e1 == CSS_OK && sheet && lcss_nsheets < LCSS_BLKS + 2) lcss_sheet_list[lcss_nsheets++] = sheet;
        css_error e2 = e1 == CSS_OK ? css_stylesheet_append_data(sheet, (const uint8_t *)lcss_ua_css, sizeof lcss_ua_css - 1) : e1;
        css_error e3 = (e2 == CSS_OK || e2 == CSS_NEEDDATA) ? css_stylesheet_data_done(sheet) : e2;
        css_error e4 = e3 == CSS_OK ? css_select_ctx_append_sheet(lcss_ctx, sheet, CSS_ORIGIN_UA, NULL) : e3;
        if (e4 == CSS_OK) lcss_sheets++;
    }
    for (int i = 0; i < nblocks; i++) {
        css_stylesheet_params p;
        css_stylesheet *sheet = NULL;
        memset(&p, 0, sizeof p);
        p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
        p.level = CSS_LEVEL_3;
        p.charset = "UTF-8";
        p.url = "wc:page.css";
        p.title = "wc-page";
        p.resolve = lc_resolve;
        css_error e = css_stylesheet_create(&p, &sheet);
        if (e != CSS_OK || !sheet) continue;
        if (lcss_nsheets < LCSS_BLKS + 2) lcss_sheet_list[lcss_nsheets++] = sheet;
        const char *css = lcss_pool + lcss_blk[i].off;
        int len = lcss_blk[i].len;
        /* The sheet borrows/copies data; it stays in our static pool. */
        int chunk = 32768;
        for (int off = 0; off < len && (e == CSS_OK || e == CSS_NEEDDATA); off += chunk) {
            int n = len - off < chunk ? len - off : chunk;
            e = css_stylesheet_append_data(sheet, (const uint8_t *)(css + off), (size_t)n);
        }
        if (e == CSS_OK || e == CSS_NEEDDATA) e = css_stylesheet_data_done(sheet);
        if (e == CSS_OK &&
            css_select_ctx_append_sheet(lcss_ctx, sheet,
                lcss_blk[i].ua ? CSS_ORIGIN_AUTHOR : CSS_ORIGIN_AUTHOR, NULL) == CSS_OK)
            lcss_sheets++;
    }
    lcss_active = lcss_sheets > 0;
}

static css_computed_style *g_lcss_style(int ni, int depth)
{
    if (!lcss_active || ni < 0 || ni >= gd_n || gd[ni].type != 1 || ni == gd_root ||
        depth > 64)
        return NULL;
    if (lcss_slot[ni]) return lcss_styles[lcss_slot[ni] - 1];
    if (lcss_ncache >= LCSS_MAX_NODES) return NULL;
    css_computed_style *pst = NULL;
    int p = gd[ni].parent;
    while (p >= 0 && p != gd_root && gd[p].type != 1) p = gd[p].parent;
    if (p >= 0 && p != gd_root) pst = g_lcss_style(p, depth + 1);
    css_select_results *res = NULL;
    css_error e = css_select_style(lcss_ctx, lc_node(ni), &lcss_uctx, &lcss_media,
                                   NULL, &lcss_handler, NULL, &res);
    if (e != CSS_OK || !res || !res->styles[CSS_PSEUDO_ELEMENT_NONE]) return NULL;
    css_computed_style *raw = res->styles[CSS_PSEUDO_ELEMENT_NONE];
    css_computed_style *out = raw;
    int composed = 0;
    if (pst) {
        css_computed_style *comp = NULL;
        if (css_computed_style_compose(pst, raw, &lcss_uctx, &comp) == CSS_OK && comp) {
            out = comp;
            composed = 1;
        }
    }
    int slot = lcss_ncache++;
    lcss_styles[slot] = out;
    lcss_res[slot] = res;
    lcss_composed[slot] = (uint8_t)composed;
    lcss_slot[ni] = (uint16_t)(slot + 1);
    lcss_selected++;
    return out;
}

static int lc_px(css_fixed v, css_unit u)
{
    if (u != CSS_UNIT_PX) return -1;
    return (int)((v + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
}

static int lc_clamp16(int v)
{
    if (v < -30000) v = -30000;
    if (v > 30000) v = 30000;
    return v;
}

static uint32_t lc_rgb(css_color c) { return (uint32_t)(c & 0xffffffu); }

static int lc_ci_has(const char *hay, const char *needle)
{
    int nl = (int)strlen(needle);
    if (nl <= 0) return 0;
    for (const char *p = hay; *p; p++) {
        int ok = 1;
        for (int k = 0; k < nl; k++) {
            char a = p[k];
            if (!a) { ok = 0; break; }
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (a != needle[k]) { ok = 0; break; }
        }
        if (ok) return 1;
    }
    return 0;
}

/* Colour of one border side when libcss resolved it to a real colour. */
static int lc_border_color_side(css_computed_style *cs, int side, uint32_t *out)
{
    css_color bc = 0;
    uint8_t t;
    switch (side) {
    case 0: t = css_computed_border_top_color(cs, &bc); break;
    case 1: t = css_computed_border_right_color(cs, &bc); break;
    case 2: t = css_computed_border_bottom_color(cs, &bc); break;
    default: t = css_computed_border_left_color(cs, &bc); break;
    }
    if (t == CSS_BORDER_COLOR_COLOR && (bc >> 24)) { *out = lc_rgb(bc); return 1; }
    return 0;
}

/* Style code of one border side: 0 solid, 1 dashed, 2 dotted. */
static uint8_t lc_border_style_code(css_computed_style *cs, int side)
{
    uint8_t sty;
    switch (side) {
    case 0: sty = css_computed_border_top_style(cs); break;
    case 1: sty = css_computed_border_right_style(cs); break;
    case 2: sty = css_computed_border_bottom_style(cs); break;
    default: sty = css_computed_border_left_style(cs); break;
    }
    if (sty == CSS_BORDER_STYLE_DASHED) return 1;
    if (sty == CSS_BORDER_STYLE_DOTTED) return 2;
    return 0;
}

/* Width in pixels of one border side, 0 when the side is none or hidden. */
static int lc_border_side(css_computed_style *cs, int side)
{
    css_fixed lv = 0;
    css_unit lu = CSS_UNIT_PX;
    uint8_t sty, w;
    switch (side) {
    case 0: sty = css_computed_border_top_style(cs); w = css_computed_border_top_width(cs, &lv, &lu); break;
    case 1: sty = css_computed_border_right_style(cs); w = css_computed_border_right_width(cs, &lv, &lu); break;
    case 2: sty = css_computed_border_bottom_style(cs); w = css_computed_border_bottom_width(cs, &lv, &lu); break;
    default: sty = css_computed_border_left_style(cs); w = css_computed_border_left_width(cs, &lv, &lu); break;
    }
    if (sty == CSS_BORDER_STYLE_NONE || sty == CSS_BORDER_STYLE_HIDDEN) return 0;
    if (w == CSS_BORDER_WIDTH_WIDTH) { int px = lc_px(lv, lu); return px > 0 ? g_z(px) : 0; }
    if (w == CSS_BORDER_WIDTH_THIN) return g_z(1);
    if (w == CSS_BORDER_WIDTH_MEDIUM) return g_z(3);
    if (w == CSS_BORDER_WIDTH_THICK) return g_z(5);
    return 0;
}

static void g_lcss_apply(int ni, const struct g_style *parent, struct g_style *st)
{
    if (!lcss_active || ni == gd_root) return;
    css_computed_style *cs = g_lcss_style(ni, 0);
    if (!cs) return;

    /* display */
    uint8_t d = css_computed_display(cs, gd[ni].parent == gd_root);
    switch (d) {
    case CSS_DISPLAY_INLINE: st->display = GD_INLINE; break;
    case CSS_DISPLAY_BLOCK: st->display = GD_BLOCK; break;
    case CSS_DISPLAY_LIST_ITEM: st->display = GD_LI; break;
    case CSS_DISPLAY_INLINE_BLOCK: st->display = GD_IBLOCK; break;
    case CSS_DISPLAY_TABLE: case CSS_DISPLAY_INLINE_TABLE: st->display = GD_TABLE; break;
    case CSS_DISPLAY_TABLE_ROW: st->display = GD_ROW; break;
    case CSS_DISPLAY_TABLE_CELL: st->display = GD_CELL; break;
    case CSS_DISPLAY_NONE: st->display = GD_NONE; break;
    case CSS_DISPLAY_FLEX: case CSS_DISPLAY_INLINE_FLEX: st->display = GD_FLEX; break;
    case CSS_DISPLAY_GRID: case CSS_DISPLAY_INLINE_GRID: st->display = GD_GRID; break;
    case CSS_DISPLAY_INLINE_TABLE + 100: break;
    default: break;
    }
    if (d == CSS_DISPLAY_TABLE_ROW_GROUP || d == CSS_DISPLAY_TABLE_HEADER_GROUP ||
        d == CSS_DISPLAY_TABLE_FOOTER_GROUP || d == CSS_DISPLAY_TABLE_CAPTION)
        st->display = GD_BLOCK;

    /* colours */
    css_color col = 0;
    if (css_computed_color(cs, &col) == CSS_COLOR_COLOR && (col >> 24)) {
        uint32_t c = lc_rgb(col);
        if (!parent || c != parent->color) st->color = c;
    }
    css_color bg = 0;
    if (css_computed_background_color(cs, &bg) == CSS_BACKGROUND_COLOR_COLOR && (bg >> 24)) {
        uint32_t c = lc_rgb(bg);
        if (st->has_bg || !parent || c != parent->eff_bg) {
            st->bg = c;
            st->has_bg = 1;
        }
    }

    /* font */
    css_fixed fl = 0;
    css_unit fu = CSS_UNIT_PX;
    uint8_t ft = css_computed_font_size(cs, &fl, &fu);
    if (ft == CSS_FONT_SIZE_DIMENSION) {
        int px = lc_px(fl, fu);
        if (px > 0) {
            int zpx = g_z(px);
            int ppx = parent ? parent->fpx : 0;
            if (zpx != ppx && zpx >= 6 && zpx <= 96) st->fpx = (int16_t)zpx;
        }
    }
    uint8_t fw = css_computed_font_weight(cs);
    int bold = (fw == CSS_FONT_WEIGHT_BOLD || fw == CSS_FONT_WEIGHT_BOLDER ||
                fw >= CSS_FONT_WEIGHT_600);
    if (fw != CSS_FONT_WEIGHT_INHERIT && bold != (parent ? parent->bold : 0))
        st->bold = (uint8_t)bold;
    uint8_t fs = css_computed_font_style(cs);
    int ital = (fs == CSS_FONT_STYLE_ITALIC || fs == CSS_FONT_STYLE_OBLIQUE);
    if (fs != CSS_FONT_STYLE_INHERIT && ital != (parent ? parent->italic : 0))
        st->italic = (uint8_t)ital;
    uint8_t td = css_computed_text_decoration(cs);
    int ul = (td & CSS_TEXT_DECORATION_UNDERLINE) != 0;
    if (td != CSS_TEXT_DECORATION_NONE && ul != (parent ? parent->underline : 0))
        st->underline = (uint8_t)ul;

    /* text alignment / transform / white-space */
    uint8_t ta = css_computed_text_align(cs);
    if (ta == CSS_TEXT_ALIGN_CENTER || ta == CSS_TEXT_ALIGN_LIBCSS_CENTER) st->align = 1;
    else if (ta == CSS_TEXT_ALIGN_RIGHT || ta == CSS_TEXT_ALIGN_LIBCSS_RIGHT) st->align = 2;
    else if (ta == CSS_TEXT_ALIGN_LEFT || ta == CSS_TEXT_ALIGN_LIBCSS_LEFT ||
             ta == CSS_TEXT_ALIGN_JUSTIFY || ta == CSS_TEXT_ALIGN_DEFAULT) st->align = 0;
    uint8_t tt = css_computed_text_transform(cs);
    if (tt == CSS_TEXT_TRANSFORM_UPPERCASE) st->upper = 1;
    else if (tt == CSS_TEXT_TRANSFORM_NONE && st->upper) st->upper = 0;
    uint8_t ws = css_computed_white_space(cs);
    if (ws == CSS_WHITE_SPACE_PRE) { st->ws_mode = 1; st->pre = 1; }
    else if (ws == CSS_WHITE_SPACE_PRE_WRAP) { st->ws_mode = 2; st->pre = 1; }
    else if (ws == CSS_WHITE_SPACE_NOWRAP) { st->ws_mode = 3; st->pre = 0; }
    else if (ws == CSS_WHITE_SPACE_PRE_LINE) { st->ws_mode = 4; st->pre = 0; }
    else if (ws == CSS_WHITE_SPACE_NORMAL) { st->ws_mode = 0; st->pre = 0; }

    /* font-family: only promote the monospace family to the bitmap mono font */
    lwc_string **fams = NULL;
    uint8_t ff = css_computed_font_family(cs, &fams);
    if (ff == CSS_FONT_FAMILY_MONOSPACE) {
        st->mono = 1;
    } else {
        for (int k = 0; fams && fams[k] && k < 8; k++) {
            char fn[48];
            lc_copy_lwc(fams[k], fn, sizeof fn, 1);
            if (lc_ci_has(fn, "monospace") || lc_ci_has(fn, "courier") ||
                lc_ci_has(fn, "consolas") || lc_ci_has(fn, "menlo") ||
                lc_ci_has(fn, "mono") || lc_ci_has(fn, "code")) {
                st->mono = 1;
                break;
            }
        }
    }

    /* margins */
    css_fixed v = 0;
    css_unit u = CSS_UNIT_PX;
    uint8_t m = css_computed_margin_top(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) st->mt = (int16_t)lc_clamp16(g_z(px)); }
    else if (m == CSS_MARGIN_AUTO) st->mt = 0;
    m = css_computed_margin_right(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) { st->mr = (int16_t)lc_clamp16(g_z(px)); st->mr_auto = 0; } }
    else if (m == CSS_MARGIN_AUTO) { st->mr = 0; st->mr_auto = 1; }
    m = css_computed_margin_bottom(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) st->mb = (int16_t)lc_clamp16(g_z(px)); }
    else if (m == CSS_MARGIN_AUTO) st->mb = 0;
    m = css_computed_margin_left(cs, &v, &u);
    if (m == CSS_MARGIN_SET) { int px = lc_px(v, u); if (px >= 0) { st->ml = (int16_t)lc_clamp16(g_z(px)); st->ml_auto = 0; } }
    else if (m == CSS_MARGIN_AUTO) { st->ml = 0; st->ml_auto = 1; }

    /* paddings */
    m = css_computed_padding_top(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pt = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_right(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pr = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_bottom(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pb = (int16_t)lc_clamp16(g_z(px)); }
    m = css_computed_padding_left(cs, &v, &u);
    if (m == CSS_PADDING_SET) { int px = lc_px(v, u); if (px >= 0) st->pl = (int16_t)lc_clamp16(g_z(px)); }

    /* borders: libcss computed style is authoritative, side by side (width,
     * style, colour); the background ring fields keep the widest width and
     * the first resolved colour for the fields that still read them. */
    {
        int any_border = 0;
        uint32_t first_c = 0;
        int have_first = 0;
        for (int side = 0; side < 4; side++) {
            int sw = lc_border_side(cs, side);
            st->bw_set |= (uint8_t)(1u << side);
            st->bw_s[side] = (int16_t)sw;
            st->bs_s[side] = sw > 0 ? lc_border_style_code(cs, side) : 0;
            if (sw > any_border) any_border = sw;
            uint32_t sc = 0;
            if (lc_border_color_side(cs, side, &sc)) {
                st->bc_set |= (uint8_t)(1u << side);
                st->bc_s[side] = sc;
                if (!have_first) { first_c = sc; have_first = 1; }
            }
        }
        if (any_border > 0 || have_first) {
            st->border_w = (int16_t)any_border;
            st->has_border = (uint8_t)(any_border > 0);
            if (have_first) st->border_c = first_c;
        }
    }

    /* explicit size */
    uint8_t wt = css_computed_width(cs, &v, &u);
    if (wt == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) { st->width_px = (int16_t)lc_clamp16(g_z(lc_px(v, u))); st->width_pct = -1; }
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->width_pct = (int16_t)pc; }
    }
    uint8_t ht = css_computed_height(cs, &v, &u);
    if (ht == CSS_HEIGHT_SET) {
        if (u == CSS_UNIT_PX && v > 0) { st->height_px = (int16_t)lc_clamp16(g_z(lc_px(v, u))); st->height_pct = -1; }
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->height_pct = (int16_t)pc; }
    }
    uint8_t mw = css_computed_min_width(cs, &v, &u);
    if (mw == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) st->min_w = (int16_t)lc_clamp16(g_z(lc_px(v, u)));
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->min_w_pct = (int16_t)pc; }
    } else if (mw == CSS_WIDTH_AUTO) { st->min_w = -1; st->min_w_pct = -1; }
    mw = css_computed_max_width(cs, &v, &u);
    if (mw == CSS_WIDTH_SET) {
        if (u == CSS_UNIT_PX && v > 0) st->max_w = (int16_t)lc_clamp16(g_z(lc_px(v, u)));
        else if (u == CSS_UNIT_PCT && v > 0) { int pc = (int)((v + (1 << 9)) >> 10); if (pc > 0 && pc <= 100) st->max_w_pct = (int16_t)pc; }
    } else if (mw == CSS_WIDTH_AUTO) { st->max_w = -1; st->max_w_pct = -1; }
    uint8_t flt = css_computed_float(cs);
    if (flt == CSS_FLOAT_LEFT) st->flt = 1;
    else if (flt == CSS_FLOAT_RIGHT) st->flt = 2;
    else if (flt == CSS_FLOAT_NONE) st->flt = 0;
    uint8_t clr = css_computed_clear(cs);
    if (clr == CSS_CLEAR_LEFT) st->clr = 1;
    else if (clr == CSS_CLEAR_RIGHT) st->clr = 2;
    else if (clr == CSS_CLEAR_BOTH) st->clr = 3;
    else if (clr == CSS_CLEAR_NONE) st->clr = 0;

    /* min-height: raise only, never clear the value parsed by the built-in parser */
    uint8_t mh = css_computed_min_height(cs, &v, &u);
    if (mh == CSS_MIN_HEIGHT_SET) {
        int px = lc_px(v, u);
        if (px > 0) {
            int zpx = lc_clamp16(g_z(px));
            if (zpx > st->min_h) st->min_h = (int16_t)zpx;
        }
    }

    /* positioning */
    uint8_t pos = css_computed_position(cs);
    if (pos == CSS_POSITION_RELATIVE) st->pos = GP_REL;
    else if (pos == CSS_POSITION_ABSOLUTE) st->pos = GP_ABS;
    else if (pos == CSS_POSITION_FIXED) st->pos = GP_FIXED;
    else if (pos == CSS_POSITION_STICKY) st->pos = GP_STICKY;
    else if (pos == CSS_POSITION_STATIC) st->pos = GP_STATIC;
    uint8_t ot;
    ot = css_computed_top(cs, &v, &u);
    if (ot == CSS_TOP_SET) { int px = lc_px(v, u); if (px != -100000) { st->pos_top = (int16_t)lc_clamp16(g_z(px)); st->has_top = 1; } }
    else if (ot == CSS_TOP_AUTO) st->has_top = 0;
    ot = css_computed_left(cs, &v, &u);
    if (ot == CSS_LEFT_SET) { int px = lc_px(v, u); if (px != -100000) { st->pos_left = (int16_t)lc_clamp16(g_z(px)); st->has_left = 1; } }
    else if (ot == CSS_LEFT_AUTO) st->has_left = 0;
    int32_t zi = 0;
    if (css_computed_z_index(cs, &zi) == CSS_Z_INDEX_SET) {
        if (zi > 20) zi = 20;
        if (zi < -10) zi = -10;
        st->z_index = (int8_t)zi;
    }
    uint8_t lst = css_computed_list_style_type(cs);
    if (lst == CSS_LIST_STYLE_TYPE_NONE) st->list_none = 1;
    else if (lst != CSS_LIST_STYLE_TYPE_INHERIT && st->list_none) st->list_none = 0;

    /* box-sizing, column-gap / row-gap (grid and flex gap) */
    /* border-box is the browser default; an explicit content-box is parsed
     * by the home cascade and libcss's own default does not clear it. */
    uint8_t bsz = css_computed_box_sizing(cs);
    if (bsz == CSS_BOX_SIZING_BORDER_BOX) st->box_sizing = 1;
    {
        uint8_t gt = css_computed_column_gap(cs, &v, &u);
        if (gt == CSS_COLUMN_GAP_SET) {
            int px = lc_px(v, u);
            if (px >= 0) { if (px > 120) px = 120; st->gap = (int16_t)px; }
        }
        gt = css_computed_row_gap(cs, &v, &u);
        if (gt == CSS_ROW_GAP_SET) {
            int px = lc_px(v, u);
            if (px >= 0) { if (px > 120) px = 120; st->row_gap = (int16_t)px; }
        }
    }

    /* line-height, opacity, overflow */
    uint8_t lh = css_computed_line_height(cs, &v, &u);
    if (lh == CSS_LINE_HEIGHT_NUMBER) {
        int px = (int)((v * st->fpx + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
        if (px > 0) st->line_h = (int16_t)lc_clamp16(g_z(px));
    } else if (lh == CSS_LINE_HEIGHT_DIMENSION) {
        int px = lc_px(v, u);
        if (px <= 0 && u == CSS_UNIT_PCT) {
            int pc = (int)((v + (1 << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT);
            if (pc > 0) px = st->fpx * pc / 100;
        }
        if (px > 0) st->line_h = (int16_t)lc_clamp16(g_z(px));
    }
    css_fixed op = 0;
    if (css_computed_opacity(cs, &op) == CSS_OPACITY_SET) {
        int o = (int)((op * 255 + (1 << 9)) >> CSS_RADIX_POINT);
        if (o < 0) o = 0;
        if (o > 255) o = 255;
        st->opacity = (uint8_t)o;
    }
    uint8_t ox = css_computed_overflow_x(cs);
    uint8_t oy = css_computed_overflow_y(cs);
    if (ox == CSS_OVERFLOW_HIDDEN || ox == CSS_OVERFLOW_SCROLL || ox == CSS_OVERFLOW_AUTO ||
        oy == CSS_OVERFLOW_HIDDEN || oy == CSS_OVERFLOW_SCROLL || oy == CSS_OVERFLOW_AUTO)
        st->over_hidden = 1;
    else if (ox == CSS_OVERFLOW_VISIBLE && oy == CSS_OVERFLOW_VISIBLE) st->over_hidden = 0;
    st->over_auto = (uint8_t)((ox == CSS_OVERFLOW_AUTO || ox == CSS_OVERFLOW_SCROLL ||
                               oy == CSS_OVERFLOW_AUTO || oy == CSS_OVERFLOW_SCROLL) ? 1 : 0);

    /* visibility: hidden/collapse hides the element (and its inherited subtree). */
    uint8_t vis = css_computed_visibility(cs);
    if (vis == CSS_VISIBILITY_HIDDEN || vis == CSS_VISIBILITY_COLLAPSE) st->vis_hidden = 1;
    else if (vis == CSS_VISIBILITY_VISIBLE) st->vis_hidden = 0;

    (void)v;
}
