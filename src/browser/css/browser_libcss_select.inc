/* WindClone — libcss (NetSurf, MIT) bridge for browser_gfx.c.
 *
 * The home cascade stays in charge of author selectors that libcss cannot
 * express here (flex/grid placement, transforms, gradients, shadows, @media
 * counters); libcss computes the standard CSS 2.1/3 properties (display,
 * colors, fonts, margins, padding, borders, sizes, positioning, alignment)
 * and overrides the home style field by field.  The CSS text is pooled per
 * render, libcss uses its own reset-per-render arena, and every DOM node can
 * be selected (LCSS_MAX_NODES = GD_MAX = 12 288).  The per-node cache arrays
 * are allocated from that arena for gd_n nodes at each render, not in BSS.
 */
#define LCSS_POOL_CAP (384 * 1024)
#define LCSS_BLKS 16
#define LCSS_MAX_NODES GD_MAX

static char lcss_pool[LCSS_POOL_CAP];
static int lcss_pool_n, lcss_nblk;
static struct { int off, len, ua; } lcss_blk[LCSS_BLKS];
static int lcss_active, lcss_sheets, lcss_selected, lcss_failed;
static css_select_ctx *lcss_ctx;
static css_media lcss_media;
static css_unit_ctx lcss_uctx;
static uint16_t lcss_slot[GD_MAX];
static css_computed_style **lcss_styles;
static css_select_results **lcss_res;
static uint8_t *lcss_composed;
static css_stylesheet *lcss_sheet_list[LCSS_BLKS + 2];
static css_stylesheet *lcss_empty_import;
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

