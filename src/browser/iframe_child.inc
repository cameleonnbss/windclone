/* Real child documents in <iframe src="..."> with an isolated JavaScript
 * context, scoped CSS and their own fixed-size scroll viewport (lot 0.1.920).
 *
 * Two steps around the parent page script run:
 *   1. iframe_prepare_page(): fetch each child over HTTP/HTTPS, run its
 *      scripts in a separate Duktape heap with window.innerWidth/innerHeight
 *      set to the iframe size, scope its CSS under .wc-iframe-doc and replace
 *      the <iframe> tag with a placeholder box. The parent JS DOM never sees
 *      the child elements and the child scripts never run in the parent.
 *   2. iframe_finish_page(): after the parent scripts ran, inject each stored
 *      child body into its placeholder and add the scoped CSS to <head>.
 * No image is involved. */
#define IF_MAX 4
#define IF_CSS_CAP (192u * 1024u)
#define IF_STORE_CAP (2u * 1024u * 1024u)

static char *iframe_child_buf, *iframe_out_buf, *iframe_css_buf, *iframe_store_buf;
static unsigned iframe_css_len, iframe_store_len;
static int iframe_n;
static struct ifr_frame {
    unsigned off, len;
    char url[BR_URL_MAX];
    unsigned long bytes;
    int js, js_ok, js_err;
    unsigned w, h;
} iframes[IF_MAX];

static int iframe_ci_eq(const char *s, int n, const char *w)
{
    int i = 0;
    for (; i < n && w[i]; i++) {
        char a = s[i], b = w[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return i == n && w[i] == '\0';
}

static int iframe_ci_find(const char *s, unsigned n, const char *pat, unsigned from)
{
    unsigned pl = (unsigned)slen(pat);
    if (pl == 0 || from >= n) return -1;
    for (unsigned i = from; i + pl <= n; i++)
        if (iframe_ci_eq(s + i, (int)pl, pat)) return (int)i;
    return -1;
}

static int ifr_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int ifr_ident(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

static int iframe_tag_attr(const char *tag, int len, const char *name, char *out, int cap)
{
    int i = 0;
    int nl = slen(name);
    while (i < len) {
        while (i < len && (tag[i] == ' ' || tag[i] == '\t' || tag[i] == '\n' || tag[i] == '\r' || tag[i] == '/')) i++;
        int ns = i;
        while (i < len && tag[i] != '=' && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '\n' && tag[i] != '\r' && tag[i] != '>') i++;
        int ne = i;
        while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
        int has = 0, vs = 0, ve = 0;
        if (i < len && tag[i] == '=') {
            i++;
            while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
            char q = 0;
            if (i < len && (tag[i] == '"' || tag[i] == '\'')) q = tag[i++];
            vs = i;
            if (q) { while (i < len && tag[i] != q) i++; ve = i; if (i < len) i++; }
            else { while (i < len && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '>' && tag[i] != '/') i++; ve = i; }
            has = 1;
        }
        if (ne - ns == nl && iframe_ci_eq(tag + ns, ne - ns, name)) {
            if (!has) { if (cap > 0) out[0] = '\0'; return 1; }
            int l = ve - vs;
            if (l > cap - 1) l = cap - 1;
            if (l < 0) l = 0;
            for (int k = 0; k < l; k++) out[k] = tag[vs + k];
            out[l] = '\0';
            return 1;
        }
    }
    return 0;
}

/* --- scoped child CSS ---------------------------------------------------- */

static void ifr_css_char(char c)
{
    if (iframe_css_len + 2 < IF_CSS_CAP) iframe_css_buf[iframe_css_len++] = c;
}

static void ifr_css_mem(const char *s, unsigned n)
{
    for (unsigned i = 0; i < n; i++) ifr_css_char(s[i]);
}

static void ifr_css_puts(const char *s)
{
    while (*s) ifr_css_char(*s++);
}

/* Prefix one selector with the iframe document scope. html/body/:root become
 * .wc-iframe-doc; every other selector gets a descendant prefix so child
 * rules cannot style the parent page. */
static void ifr_scope_selector(const char *s, unsigned n)
{
    unsigned st = 0, en = n;
    while (st < en && ifr_space(s[st])) st++;
    while (en > st && ifr_space(s[en - 1])) en--;
    if (en <= st) return;
    const char *p = s + st;
    unsigned pl = en - st;
    if (pl >= 4 && iframe_ci_eq(p, 4, "body") && (pl == 4 || !ifr_ident(p[4]))) {
        ifr_css_puts(".wc-iframe-doc");
        ifr_css_mem(p + 4, pl - 4);
        return;
    }
    if (pl >= 4 && iframe_ci_eq(p, 4, "html") && (pl == 4 || !ifr_ident(p[4]))) {
        ifr_css_puts(".wc-iframe-doc");
        ifr_css_mem(p + 4, pl - 4);
        return;
    }
    if (pl >= 5 && iframe_ci_eq(p, 5, ":root")) {
        ifr_css_puts(".wc-iframe-doc");
        ifr_css_mem(p + 5, pl - 5);
        return;
    }
    ifr_css_puts(".wc-iframe-doc ");
    ifr_css_mem(p, pl);
}

static void ifr_scope_rule(const char *s, unsigned n)
{
    unsigned i = 0;
    int first = 1;
    while (i < n) {
        while (i < n && s[i] != ',') i++;
        unsigned st = 0;
        unsigned start = 0;
        (void)st;
        /* start of this selector = previous comma + 1 */
        unsigned k = i;
        while (k > 0 && s[k - 1] != ',') k--;
        start = k;
        unsigned en = i;
        while (start < en && ifr_space(s[start])) start++;
        while (en > start && ifr_space(s[en - 1])) en--;
        if (en > start) {
            if (!first) ifr_css_puts(", ");
            first = 0;
            ifr_scope_selector(s + start, en - start);
        }
        if (i < n && s[i] == ',') i++;
        if (i >= n) break;
    }
}

static void ifr_scope_css(const char *css, unsigned len)
{
    unsigned i = 0;
    while (i < len) {
        for (;;) {
            while (i < len && ifr_space(css[i])) i++;
            if (i + 1 < len && css[i] == '/' && css[i + 1] == '*') {
                i += 2;
                while (i + 1 < len && !(css[i] == '*' && css[i + 1] == '/')) i++;
                if (i + 1 < len) i += 2;
                continue;
            }
            break;
        }
        if (i >= len) break;
        unsigned st = i;
        int q = 0;
        while (i < len) {
            char c = css[i];
            if (q) { if (c == q) q = 0; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == '{' || c == ';') break;
            i++;
        }
        if (i >= len) break;
        if (css[i] == ';') {
            ifr_css_mem(css + st, i + 1 - st);
            i++;
            continue;
        }
        unsigned pre_st = st, pre_en = i;
        unsigned j = i + 1;
        int depth = 1;
        q = 0;
        while (j < len && depth > 0) {
            char c = css[j];
            if (q) { if (c == q) q = 0; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == '{') depth++;
            else if (c == '}') depth--;
            j++;
        }
        unsigned inner_st = i + 1;
        unsigned inner_en = (depth == 0 && j > inner_st) ? j - 1 : j;
        unsigned ps = pre_st;
        while (ps < pre_en && ifr_space(css[ps])) ps++;
        int at = ps < pre_en && css[ps] == '@';
        int group = 0;
        if (at) {
            unsigned pn = pre_en - ps;
            if ((pn >= 6 && iframe_ci_eq(css + ps, 6, "@media")) ||
                (pn >= 9 && iframe_ci_eq(css + ps, 9, "@supports")) ||
                (pn >= 6 && iframe_ci_eq(css + ps, 6, "@layer")))
                group = 1;
        }
        if (at && group) {
            ifr_css_mem(css + pre_st, pre_en - pre_st);
            ifr_css_char('{');
            ifr_scope_css(css + inner_st, inner_en - inner_st);
            ifr_css_char('}');
        } else if (at) {
            ifr_css_mem(css + pre_st, (j <= len ? j : len) - pre_st);
        } else {
            ifr_scope_rule(css + pre_st, pre_en - pre_st);
            ifr_css_char('{');
            ifr_css_mem(css + inner_st, inner_en - inner_st);
            ifr_css_char('}');
        }
        i = j;
    }
}

/* --- child HTML helpers --------------------------------------------------- */

static int ifr_tag_at(const char *s, unsigned n, unsigned k, const char *tag)
{
    unsigned tl = (unsigned)slen(tag);
    if (k >= n || s[k] != '<') return 0;
    if (k + 1 + tl > n) return 0;
    if (!iframe_ci_eq(s + k + 1, (int)tl, tag)) return 0;
    if (k + 1 + tl < n && ifr_ident(s[k + 1 + tl])) return 0;
    return 1;
}

/* Copy body inner HTML into the store, skipping <script> and <style> blocks:
 * child scripts already ran in their own context and child styles were scoped
 * into the parent head, so neither may execute again in the parent page. */
static void ifr_store_body(const char *src, unsigned start, unsigned end)
{
    unsigned k = start;
    while (k < end) {
        if (ifr_tag_at(src, end, k, "script") || ifr_tag_at(src, end, k, "style")) {
            const char *tag = ifr_tag_at(src, end, k, "script") ? "script" : "style";
            unsigned tl = (unsigned)slen(tag);
            unsigned k2 = k + 1 + tl;
            while (k2 < end && src[k2] != '>') k2++;
            if (k2 < end) k2++;
            while (k2 + 2 + tl <= end) {
                if (src[k2] == '<' && src[k2 + 1] == '/' &&
                    iframe_ci_eq(src + k2 + 2, (int)tl, tag)) {
                    k2 += 2 + tl;
                    while (k2 < end && src[k2] != '>') k2++;
                    if (k2 < end) k2++;
                    break;
                }
                k2++;
            }
            k = k2;
            continue;
        }
        if (iframe_store_len + 1 < IF_STORE_CAP)
            iframe_store_buf[iframe_store_len++] = src[k];
        k++;
    }
}

static void iframe_prepare_page(const char *base_url)
{
    iframe_n = 0;
    iframe_css_len = 0;
    iframe_store_len = 0;
    if (!page || plen == 0) return;
    int first = iframe_ci_find(page, plen, "<iframe", 0);
    if (first < 0) return;
    if (!iframe_child_buf) wc_big_alloc((void **)(void *)&iframe_child_buf, 512u * 1024u);
    if (!iframe_out_buf) wc_big_alloc((void **)(void *)&iframe_out_buf, BR_PAGE_MAX);
    if (!iframe_css_buf) wc_big_alloc((void **)(void *)&iframe_css_buf, IF_CSS_CAP);
    if (!iframe_store_buf) wc_big_alloc((void **)(void *)&iframe_store_buf, IF_STORE_CAP);
    if (!iframe_child_buf || !iframe_out_buf || !iframe_css_buf || !iframe_store_buf) return;
    unsigned o = 0, i = 0;
    while (i < plen && o + 128 < BR_PAGE_MAX) {
        int at = iframe_ci_find(page, plen, "<iframe", i);
        if (at < 0) break;
        int p = at + 7;
        if (p < (int)plen && page[p] != ' ' && page[p] != '\t' && page[p] != '\n' && page[p] != '\r' && page[p] != '>') {
            while (i <= (unsigned)at && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        int gt = -1, q = 0;
        for (int k = p; k < (int)plen; k++) {
            char c = page[k];
            if (q) { if (c == q) q = 0; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == '>') { gt = k; break; }
        }
        if (gt < 0) break;
        char src[BR_URL_MAX], wv[16], hv[16];
        src[0] = wv[0] = hv[0] = '\0';
        iframe_tag_attr(page + at + 7, gt - (at + 7), "src", src, sizeof src);
        iframe_tag_attr(page + at + 7, gt - (at + 7), "width", wv, sizeof wv);
        iframe_tag_attr(page + at + 7, gt - (at + 7), "height", hv, sizeof hv);
        int end = gt + 1;
        int cl = iframe_ci_find(page, plen, "</iframe>", (unsigned)end);
        if (cl >= 0) end = cl + 9;
        int wpx = 300, hpx = 150;
        for (int k = 0; wv[k] >= '0' && wv[k] <= '9'; k++) { if (k == 0) wpx = 0; wpx = wpx * 10 + (wv[k] - '0'); }
        for (int k = 0; hv[k] >= '0' && hv[k] <= '9'; k++) { if (k == 0) hpx = 0; hpx = hpx * 10 + (hv[k] - '0'); }
        if (wpx < 20) wpx = 300;
        if (hpx < 20) hpx = 150;
        int ok = 0;
        char res[BR_URL_MAX];
        res[0] = '\0';
        unsigned long bytes = 0;
        int jsc = 0, jsok = 0, jserr = 0;
        unsigned cstart = 0, cend = 0;
        unsigned store_off = iframe_store_len;
        if (src[0] && iframe_n < IF_MAX) {
            char save[BR_URL_MAX];
            scopy(save, sizeof save, current_url);
            scopy(current_url, sizeof current_url, base_url);
            resolve_link(src, res);
            scopy(current_url, sizeof current_url, save);
            if (starts(res, "http://") || starts(res, "https://")) {
                if (fetch_sync(res) == 0) {
                    bytes = read_net_into((unsigned char *)iframe_child_buf, 512u * 1024u - 1);
                    if (bytes > 0) {
                        iframe_child_buf[bytes] = '\0';
                        /* Separate JS context: own Duktape heap and own DOM,
                         * viewport set to the iframe box size. */
                        br_js_set_viewport(wpx, hpx);
                        unsigned nlen = br_js_run_page(iframe_child_buf, (unsigned)bytes,
                                                       res, 512u * 1024u - 1);
                        br_js_last_stats(&jsc, &jsok, &jserr);
                        int trunc = br_js_dom_truncated();
                        br_js_live_reset();
                        if (nlen != 0 && !trunc) bytes = nlen;
                        int bp = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "<body", 0);
                        if (bp >= 0) {
                            int bg = bp + 5, bq = 0;
                            while (bg < (int)bytes && iframe_child_buf[bg] != '>') {
                                if (bq) { if (iframe_child_buf[bg] == bq) bq = 0; }
                                else if (iframe_child_buf[bg] == '"' || iframe_child_buf[bg] == '\'') bq = iframe_child_buf[bg];
                                bg++;
                            }
                            cstart = (unsigned)(bg < (int)bytes ? bg + 1 : (int)bytes);
                            int be = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "</body", cstart);
                            cend = (unsigned)(be >= 0 ? be : (int)bytes);
                            /* Scope every child <style> block under .wc-iframe-doc. */
                            unsigned sp = 0;
                            while ((sp = (unsigned)iframe_ci_find(iframe_child_buf, (unsigned)bytes, "<style", sp)) != (unsigned)-1) {
                                int sg = iframe_ci_find(iframe_child_buf, (unsigned)bytes, ">", sp + 6);
                                if (sg < 0) break;
                                int se = iframe_ci_find(iframe_child_buf, (unsigned)bytes, "</style>", (unsigned)sg + 1);
                                if (se < 0) break;
                                ifr_scope_css(iframe_child_buf + sg + 1, (unsigned)(se - (sg + 1)));
                                ifr_css_char('\n');
                                sp = (unsigned)se + 8;
                            }
                            ifr_store_body(iframe_child_buf, cstart, cend);
                            ok = 1;
                        }
                    }
                }
            }
        }
        if (!ok) {
            while (i < (unsigned)end && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        int idx = iframe_n;
        iframes[idx].off = store_off;
        iframes[idx].len = iframe_store_len - store_off;
        scopy(iframes[idx].url, sizeof iframes[idx].url, res);
        iframes[idx].bytes = bytes;
        iframes[idx].js = jsc;
        iframes[idx].js_ok = jsok;
        iframes[idx].js_err = jserr;
        iframes[idx].w = (unsigned)wpx;
        iframes[idx].h = (unsigned)hpx;
        iframe_n++;
        while (i < (unsigned)at && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
        char head[320];
        int hn = app(head, 0, "<div class=\"wc-iframe\" style=\"width:", sizeof head);
        hn = app_dec(head, hn, (unsigned long)wpx, sizeof head);
        hn = app(head, hn, "px;height:", sizeof head);
        hn = app_dec(head, hn, (unsigned long)hpx, sizeof head);
        hn = app(head, hn, "px;box-sizing:border-box;overflow:auto;border:1px solid #94a3b8;background:#ffffff;\"><div class=\"wc-iframe-doc\" style=\"width:100%;\">__WC_IFRAME_", sizeof head);
        hn = app_dec(head, hn, (unsigned long)idx, sizeof head);
        hn = app(head, hn, "__</div></div>", sizeof head);
        if (hn >= sizeof head) hn = sizeof head - 1;
        head[hn] = '\0';
        o = h_app(iframe_out_buf, o, head, BR_PAGE_MAX);
        char lb[BR_URL_MAX + 128];
        unsigned ln = app(lb, 0, "browser: iframe child url=", sizeof lb);
        ln = app(lb, ln, res, sizeof lb);
        ln = app(lb, ln, " bytes=", sizeof lb);
        ln = app_dec(lb, ln, bytes, sizeof lb);
        ln = app(lb, ln, " js=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)jsc, sizeof lb);
        ln = app(lb, ln, " ok=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)jsok, sizeof lb);
        ln = app(lb, ln, " err=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)jserr, sizeof lb);
        ln = app(lb, ln, " vw=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)wpx, sizeof lb);
        ln = app(lb, ln, " vh=", sizeof lb);
        ln = app_dec(lb, ln, (unsigned long)hpx, sizeof lb);
        lb[ln++] = '\n';
        wc_write(STDOUT_FILENO, lb, ln);
        i = (unsigned)end;
    }
    if (iframe_n == 0) return;
    while (i < plen && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
    iframe_out_buf[o] = '\0';
    for (unsigned k = 0; k < o; k++) page[k] = iframe_out_buf[k];
    page[o] = '\0';
    plen = o;
}

static void iframe_finish_page(void)
{
    if (iframe_n <= 0 || !page || plen == 0) return;
    if (!iframe_out_buf) return;
    unsigned o = 0, i = 0;
    while (i < plen && o + 128 < BR_PAGE_MAX) {
        int at = iframe_ci_find(page, plen, "__WC_IFRAME_", i);
        if (at < 0) break;
        int idx = 0, digits = 0;
        unsigned p = (unsigned)at + 12;
        while (p < plen && page[p] >= '0' && page[p] <= '9') {
            idx = idx * 10 + (page[p] - '0');
            p++;
            digits++;
        }
        if (digits == 0 || p + 2 > plen || page[p] != '_' || page[p + 1] != '_') {
            while (i < p && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        p += 2;
        if (idx < 0 || idx >= iframe_n) {
            while (i < p && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
            continue;
        }
        while (i < (unsigned)at && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
        struct ifr_frame *f = &iframes[idx];
        for (unsigned k = 0; k < f->len && o + 1 < BR_PAGE_MAX; k++)
            iframe_out_buf[o++] = iframe_store_buf[f->off + k];
        i = p;
    }
    while (i < plen && o + 1 < BR_PAGE_MAX) iframe_out_buf[o++] = page[i++];
    if (iframe_css_len > 0) {
        int hc = iframe_ci_find(iframe_out_buf, o, "</head", 0);
        unsigned add = iframe_css_len + 15u; /* <style> + </style> */
        if (hc >= 0 && o + add + 1 < BR_PAGE_MAX) {
            for (unsigned k = o; k > (unsigned)hc; k--)
                iframe_out_buf[k - 1 + add] = iframe_out_buf[k - 1];
            unsigned p = (unsigned)hc;
            const char *pre = "<style>";
            while (*pre) iframe_out_buf[p++] = *pre++;
            for (unsigned k = 0; k < iframe_css_len; k++)
                iframe_out_buf[p++] = iframe_css_buf[k];
            const char *post = "</style>";
            while (*post) iframe_out_buf[p++] = *post++;
            o += add;
        }
    }
    iframe_out_buf[o] = '\0';
    for (unsigned k = 0; k < o; k++) page[k] = iframe_out_buf[k];
    page[o] = '\0';
    plen = o;
    char lb[64];
    unsigned ln = app(lb, 0, "browser: iframe finish frames=", sizeof lb);
    ln = app_dec(lb, ln, (unsigned long)iframe_n, sizeof lb);
    lb[ln++] = '\n';
    wc_write(STDOUT_FILENO, lb, ln);
}
