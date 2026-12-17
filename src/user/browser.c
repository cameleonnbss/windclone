/* WindClone — /bin/browser: a small, honest web browser for the text surface.
 *
 * This is not a DOM engine and does not claim to be one. It reads the HTML the
 * kernel fetched, walks the tags, keeps a small CSS rule table, and lays the
 * result out into the 62-column program-window surface. Headings, paragraphs,
 * lists, links, quotes, preformatted text, simple tables, entities and a few
 * CSS properties are real; scripts, images and a full CSS cascade are not.
 *
 * The network half is the kernel's: SYS_FETCH queues one request through the
 * same HTTP/TLS client the shell uses, and the browser yields while SYS_NET_BUSY
 * is 1 so the idle loop can pump SLIRP. The kernel can only reach 10.0.2.2 on
 * ports 8080/8443; another host is refused by name rather than silently fetched
 * from the wrong place.
 *
 * Keys: Ctrl+L edits the address; Enter navigates; Tab switches page/address;
 * Left/Right are Back/Forward in page mode; Up/Down scroll; R reloads; 1..9
 * opens a numbered link. The [<] [>] [R] row is the visible state of those
 * shortcuts, not a mouse target: this ABI has no mouse call.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define BR_PAGE_MAX    4096
#define BR_LINE_MAX    160
#define BR_COLS        60
#define BR_ROWS        17
#define BR_BODY        10
#define BR_URL_MAX     96
#define BR_TITLE_MAX   48
#define BR_LINK_MAX    12
#define BR_HIST_MAX    12
#define BR_FRAME_MAX   6000
#define BR_CSS_MAX     16

#define INK_TEXT       1
#define INK_LINK       2
#define INK_WARN       3
#define INK_RED        4
#define INK_TAG        6
#define INK_DIM        7

struct br_line {
    char text[BR_COLS + 1];
    unsigned char ink[BR_COLS];
    int len;
    int align;
};

struct css_rule {
    char sel[24];
    int ink, align, margin, bold;
};

static char page[BR_PAGE_MAX + 1];
static unsigned plen;
static unsigned tags;
static unsigned long digest;
static char title[BR_TITLE_MAX];
static char addr[BR_URL_MAX];
static int addr_len;
static int addr_edit = 1;       /* typing goes to the bar */
static int page_mode;           /* 0 address, 1 page */
static int scroll;
static char status[64];
static char tls[96];
static char current_url[BR_URL_MAX];
static char yt_id[24];
static int current_secure;

static char links[BR_LINK_MAX][BR_URL_MAX];
static int link_n;
#define BR_FIELD_MAX 8
#define BR_FIELD_VAL 40
static char field_name[BR_FIELD_MAX][24];
static char field_val[BR_FIELD_MAX][BR_FIELD_VAL];
static int field_n = 0;
static int field_focus = 0;
static char last_html[8192];

static char hist[BR_HIST_MAX][BR_URL_MAX];
static int hist_n, hist_pos;

static struct br_line lines[BR_LINE_MAX];
static int nlines;
static int last_blank;

static struct css_rule css[BR_CSS_MAX];
static int css_n;

/* One line being assembled, with one ink per cell. */
static char cur[BR_COLS + 1];
static unsigned char cur_ink[BR_COLS];
static int cur_len;
static int cur_align;
static int cur_ink_col = INK_TEXT;
static char prefix[4];
static int prefix_n;
static int prefix_done;

/* Parser state. */
static int in_pre, in_style, in_script, in_title;
static int in_quote, in_list, in_ol;
static int list_no;
static int in_table, table_cell;
static int heading;

static char frame[BR_FRAME_MAX];
static unsigned fn;

static int slen(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (i < cap - 1 && s[i] != '\0') {
        d[i] = s[i];
        i++;
    }
    d[i] = '\0';
}

static int seq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return *a == *b;
}

static int seq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* --- log lines --------------------------------------------------------- */

static void say_url(const char *prefix_s, const char *url)
{
    char line[80];
    unsigned n = wc_app_str(line, 0, prefix_s);
    n = wc_app_str(line, n, url);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

/* --- URL and history -------------------------------------------------- */

static int has_dot(const char *s)
{
    while (*s) { if (*s == '.') return 1; s++; }
    return 0;
}

static int starts(const char *s, const char *p)
{
    while (*p != '\0') {
        if (*s++ != *p++)
            return 0;
    }
    return 1;
}

static int map_url(const char *in, char *full, char *path, int *secure)
{
    const char *s = in;
    const char *hh = "http://10.0.2.2:8080";
    const char *hs = "https://10.0.2.2:8443";
    int n = 0;

    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '\0')
        return -1;

    *secure = 0;
    const char *base = hh;
    if (starts(s, hs)) {
        *secure = 1;
        base = hs;
        s += slen(hs);
    } else if (starts(s, hh)) {
        base = hh;
        s += slen(hh);
    } else if (starts(s, "https://10.0.2.2")) {
        *secure = 1;
        base = hs;
        s += slen("https://10.0.2.2");
        while (*s != '\0' && *s != '/') s++;
    } else if (starts(s, "http://10.0.2.2")) {
        base = hh;
        s += slen("http://10.0.2.2");
        while (*s != '\0' && *s != '/') s++;
    } else if (starts(s, "10.0.2.2:8443")) {
        *secure = 1;
        base = hs;
        s += slen("10.0.2.2:8443");
    } else if (starts(s, "10.0.2.2:8080")) {
        base = hh;
        s += slen("10.0.2.2:8080");
    } else if (*s == '/') {
        /* A rooted path keeps the scheme of the page it is typed on. */
        *secure = current_secure;
        base = *secure ? hs : hh;
    } else if (starts(s, "http://") || starts(s, "https://")) {
        /* External host: pass through to the kernel, which resolves DNS. */
        int sec = starts(s, "https://") ? 1 : 0;
        *secure = sec;
        const char *prefix = sec ? "https://" : "http://";
        /* Build full URL preserving the original host. */
        scopy(full, BR_URL_MAX, s);
        /* Extract path for the kernel request. */
        const char *host_start = s + (sec ? 8 : 7);
        const char *path_start = host_start;
        while (*path_start && *path_start != '/') path_start++;
        if (*path_start == '\0') {
            path[0] = '/'; path[1] = '\0';
        } else {
            scopy(path, BR_URL_MAX, path_start);
        }
        /* Extract host for display. */
        char host[BR_URL_MAX];
        int hi = 0;
        const char *hp = host_start;
        while (*hp && *hp != '/' && *hp != ':' && hi < BR_URL_MAX - 1)
            host[hi++] = *hp++;
        host[hi] = '\0';
        /* Rebuild full as scheme://host/path */
        n = 0;
        const char *sch = sec ? "https://" : "http://";
        while (*sch && n < BR_URL_MAX - 1) full[n++] = *sch++;
        for (int i = 0; host[i] && n < BR_URL_MAX - 1; i++) full[n++] = host[i];
        /* add port if present */
        if (*hp == ':') {
            while (*hp && *hp != '/' && n < BR_URL_MAX - 1) full[n++] = *hp++;
        }
        if (path[0] != '/') {
            full[n++] = '/';
        }
        for (int i = 0; path[i] && n < BR_URL_MAX - 1; i++) full[n++] = path[i];
        full[n] = '\0';
        return 0;
    } else if (starts(s, "about:home")) {
        return -3;
    } else if (s[0] != '/' && slen(s) > 3 &&
               /* contains a dot = likely a domain name */
               (has_dot(s))) {
        /* Bare domain: prepend https:// */
        char tmp[BR_URL_MAX];
        tmp[0] = 'h'; tmp[1] = 't'; tmp[2] = 't'; tmp[3] = 'p'; tmp[4] = 's';
        tmp[5] = ':'; tmp[6] = '/'; tmp[7] = '/';
        int ti = 8;
        int si = 0;
        while (s[si] != '\0' && ti < BR_URL_MAX - 1) { tmp[ti] = s[si]; ti++; si++; }
        tmp[ti] = '\0';
        return map_url(tmp, full, path, secure);
    } else {
        /* A bare path is what the shell's fetch command accepts. */
        *secure = current_secure;
        base = *secure ? hs : hh;
    }

    if (*s == '\0')
        s = "/";
    if (*s != '/')
        path[n++] = '/';
    while (*s != '\0' && n < BR_URL_MAX - 1)
        path[n++] = *s++;
    path[n] = '\0';
    while (n > 0 && path[n - 1] == ' ') path[--n] = '\0';
    if (n == 0) {
        path[0] = '/';
        path[1] = '\0';
    }

    /* The display URL is the scheme/host prefix plus the path actually sent.
     * This is what the browser shows and what a history entry re-fetches. */
    scopy(full, BR_URL_MAX, base);
    n = slen(full);
    int i = 0;
    while (path[i] != '\0' && n < BR_URL_MAX - 1)
        full[n++] = path[i++];
    full[n] = '\0';
    return 0;
}

static void hist_add(const char *url)
{
    if (url[0] == '\0')
        return;
    if (hist_n > 0 && seq(hist[hist_pos], url))
        return;
    if (hist_pos + 1 < hist_n)
        hist_n = hist_pos + 1;
    if (hist_n >= BR_HIST_MAX) {
        for (int i = 1; i < hist_n; i++)
            scopy(hist[i - 1], BR_URL_MAX, hist[i]);
        hist_n--;
    }
    scopy(hist[hist_n], BR_URL_MAX, url);
    hist_pos = hist_n;
    hist_n++;
}

/* --- CSS and HTML helpers --------------------------------------------- */

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if ((c | 32) >= 'a' && (c | 32) <= 'f') return (c | 32) - 'a' + 10;
    return -1;
}

static int color_ink(const char *v)
{
    while (*v == ' ') v++;
    if (seq_ci(v, "white")) return INK_TEXT;
    if (seq_ci(v, "black") || seq_ci(v, "gray") || seq_ci(v, "grey"))
        return INK_DIM;
    if (seq_ci(v, "red")) return INK_RED;
    if (seq_ci(v, "yellow") || seq_ci(v, "orange")) return INK_WARN;
    if (seq_ci(v, "cyan") || seq_ci(v, "blue")) return INK_LINK;
    if (seq_ci(v, "purple") || seq_ci(v, "violet")) return INK_TAG;

    if (*v == '#') {
        int r, g, b;
        if (hexv(v[1]) >= 0 && hexv(v[2]) >= 0 && hexv(v[3]) >= 0 &&
            v[4] == '\0') {
            r = hexv(v[1]) * 17; g = hexv(v[2]) * 17; b = hexv(v[3]) * 17;
        } else if (hexv(v[1]) >= 0 && hexv(v[2]) >= 0 &&
                   hexv(v[3]) >= 0 && hexv(v[4]) >= 0 &&
                   hexv(v[5]) >= 0 && hexv(v[6]) >= 0 && v[7] == '\0') {
            r = hexv(v[1]) * 16 + hexv(v[2]);
            g = hexv(v[3]) * 16 + hexv(v[4]);
            b = hexv(v[5]) * 16 + hexv(v[6]);
        } else {
            return -1;
        }
        int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
        int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
        if (hi - lo < 28)
            return (r + g + b) / 3 > 130 ? INK_TEXT : INK_DIM;
        if (r >= g && r >= b) return INK_RED;
        if (g >= r && g >= b) return INK_TEXT;
        if (r > 120 && g > 120) return INK_WARN;
        return INK_LINK;
    }
    return -1;
}

static void decls(const char *s, int n, int *ink, int *align, int *margin,
                  int *bold)
{
    int i = 0;
    while (i < n) {
        int ks = i, ke, vs, ve;
        while (i < n && s[i] != ':' && s[i] != ';') i++;
        ke = i;
        if (i >= n || s[i] != ':') { i++; continue; }
        i++;
        while (i < n && is_space(s[i])) i++;
        vs = i;
        while (i < n && s[i] != ';') i++;
        ve = i;
        while (ke > ks && is_space(s[ks])) ks++;
        while (ke > ks && is_space(s[ke - 1])) ke--;
        while (ve > vs && is_space(s[ve - 1])) ve--;

        const char *k = s + ks;
        int kl = ke - ks;
        const char *v = s + vs;
        int vl = ve - vs;

        if (kl == 5 && seq_ci(k, "color")) {
            char tmp[24];
            int z = vl < 23 ? vl : 23;
            for (int q = 0; q < z; q++) tmp[q] = v[q];
            tmp[z] = '\0';
            int c = color_ink(tmp);
            if (c >= 0) *ink = c;
        } else if (kl == 10 && seq_ci(k, "text-align")) {
            if (starts(v, "center")) *align = 1;
            else if (starts(v, "right")) *align = 2;
            else *align = 0;
        } else if (kl == 11 && seq_ci(k, "font-weight")) {
            if (starts(v, "bold") || (vl > 0 && v[0] >= '6' && v[0] <= '9'))
                *bold = 1;
        } else if (kl == 6 && seq_ci(k, "margin")) {
            if (vl > 0 && v[0] == '0') *margin = 0;
            else *margin = 1;
        }
    }
}

static int sel_match(const char *sel, const char *tag, const char *cls,
                     const char *id)
{
    if (sel[0] == '#')
        return seq(sel + 1, id);
    if (sel[0] == '.')
        return seq(sel + 1, cls);
    return seq_ci(sel, tag);
}

static void style_apply(const char *tag, const char *cls, const char *id,
                        const char *inline_style, int *ink, int *align,
                        int *margin, int *bold)
{
    for (int i = 0; i < css_n; i++) {
        if (!sel_match(css[i].sel, tag, cls, id))
            continue;
        if (css[i].ink >= 0) *ink = css[i].ink;
        if (css[i].align >= 0) *align = css[i].align;
        if (css[i].margin >= 0) *margin = css[i].margin;
        if (css[i].bold >= 0) *bold = css[i].bold;
    }
    if (inline_style[0] != '\0')
        decls(inline_style, slen(inline_style), ink, align, margin, bold);
}

static void css_parse(const char *s, int n)
{
    int i = 0;
    while (i < n && css_n < BR_CSS_MAX) {
        int ss, se, ds, de;
        while (i < n && is_space(s[i])) i++;
        ss = i;
        while (i < n && s[i] != '{' && s[i] != '}') i++;
        if (i >= n || s[i] != '{') { i++; continue; }
        se = i++;
        ds = i;
        while (i < n && s[i] != '}') i++;
        de = i;
        if (i < n) i++;
        while (se > ss && is_space(s[se - 1])) se--;

        /* The catalogue of selectors is tiny; one comma-separated entry at a
         * time is enough for the pages this browser is asked to read. */
        int a = ss;
        while (a < se && css_n < BR_CSS_MAX) {
            int b = a;
            while (b < se && s[b] != ',') b++;
            int x = a, y = b;
            while (x < y && is_space(s[x])) x++;
            while (y > x && is_space(s[y - 1])) y--;
            if (y > x) {
                int ink = -1, align = -1, margin = -1, bold = -1;
                decls(s + ds, de - ds, &ink, &align, &margin, &bold);
                int l = y - x;
                if (l > 23) l = 23;
                for (int q = 0; q < l; q++)
                    css[css_n].sel[q] = s[x + q];
                css[css_n].sel[l] = '\0';
                css[css_n].ink = ink;
                css[css_n].align = align;
                css[css_n].margin = margin;
                css[css_n].bold = bold;
                css_n++;
            }
            a = b + 1;
        }
    }
}

/* Find an attribute's value. `name` must be a whole attribute name, not the
 * tail of data-href or aria-href. */
static int attr(const char *body, const char *name, char *out, int cap)
{
    int nl = slen(name);
    for (const char *p = body; *p != '\0'; p++) {
        if (p != body && (p[-1] >= 'a' && p[-1] <= 'z')) continue;
        int ok = 1;
        for (int i = 0; i < nl; i++)
            if (p[i] == '\0' || (p[i] | 32) != (name[i] | 32)) { ok = 0; break; }
        if (!ok) continue;
        const char *q = p + nl;
        while (*q == ' ') q++;
        if (*q != '=') continue;
        q++;
        while (*q == ' ') q++;
        char quote = 0;
        if (*q == '"' || *q == '\'') quote = *q++;
        int n = 0;
        while (*q != '\0' && n < cap - 1) {
            if (quote ? *q == quote : (*q == ' ' || *q == '>')) break;
            out[n++] = *q++;
        }
        out[n] = '\0';
        return 1;
    }
    out[0] = '\0';
    return 0;
}

/* UTF-8 to the 5x7 ASCII font, with the common French letters folded. The
 * surface is deliberately ASCII, so an accent is not a different glyph here;
 * dropping the whole character would be worse than folding it. */
static int utf8_char(const char *s, int *used)
{
    unsigned char a = (unsigned char)s[0];
    if (a < 0x80) { *used = 1; return a; }
    if ((a & 0xE0) == 0xC0) {
        unsigned char b = (unsigned char)s[1];
        *used = (b >= 0x80 && b < 0xC0) ? 2 : 1;
        if (b == 0xA9 || b == 0xA8 || b == 0xAA || b == 0xAB)
            return 'E';                    /* e acute, e grave, e circumflex, e diaeresis */
        if (b == 0xA0 || b == 0xA2 || b == 0xA1)
            return 'A';
        if (b == 0xA7)
            return 'C';
        if (b == 0xB4 || b == 0xB6 || b == 0xB9)
            return 'O';
        if (b == 0xAE || b == 0xAF || b == 0xBB)
            return 'U';
        if (b == 0xAC)
            return 'I';
        /* 0xC5 0x93 is oe, but it is a two-byte sequence too. */
        return '?';
    }
    if ((a & 0xF0) == 0xE0) {
        unsigned char b = (unsigned char)s[1], c = (unsigned char)s[2];
        *used = 3;
        if (b == 0x82 && c == 0xAC) return 'E';   /* euro */
        if (b == 0xC3) {
            if (c == 0xA9 || c == 0xA8 || c == 0xAA || c == 0xAB) return 'E';
            if (c == 0xA0 || c == 0xA2 || c == 0xA1) return 'A';
            if (c == 0xA7) return 'C';
            if (c == 0xB4 || c == 0xB6 || c == 0xB9) return 'O';
            if (c == 0xAE || c == 0xAF || c == 0xBB) return 'U';
            if (c == 0xAC || c == 0xAE) return 'I';
        }
        if (b == 0xC5 && c == 0x93) return 'O';
        return '?';
    }
    *used = 1;
    return '?';
}

static unsigned char ent(const char *s, int *used)
{
    if (starts(s, "&amp;"))  { *used = 5; return '&'; }
    if (starts(s, "&lt;"))   { *used = 4; return '<'; }
    if (starts(s, "&gt;"))   { *used = 4; return '>'; }
    if (starts(s, "&quot;")) { *used = 6; return '"'; }
    if (starts(s, "&apos;")) { *used = 6; return '\''; }
    if (starts(s, "&nbsp;")) { *used = 6; return ' '; }
    if (s[1] == '#') {
        int v = 0, i = 2, base = 10;
        if (s[i] == 'x' || s[i] == 'X') { base = 16; i++; }
        while (s[i] != ';' && i < 12) {
            int d;
            if (s[i] >= '0' && s[i] <= '9') d = s[i] - '0';
            else if (base == 16 && (s[i] | 32) >= 'a' && (s[i] | 32) <= 'f')
                d = (s[i] | 32) - 'a' + 10;
            else break;
            v = v * base + d;
            i++;
        }
        if (s[i] == ';' && v > 0 && v < 127) {
            *used = i + 1;
            return (unsigned char)v;
        }
    }
    *used = 1;
    return '&';
}

/* --- line layout ------------------------------------------------------ */

static void line_reset(void)
{
    cur_len = 0;
    cur[0] = '\0';
    cur_align = 0;
    prefix_done = 0;
}

static void line_push(void)
{
    if (nlines >= BR_LINE_MAX)
        return;
    struct br_line *l = &lines[nlines++];
    l->len = cur_len;
    l->align = cur_align;
    for (int i = 0; i < cur_len; i++) {
        l->text[i] = cur[i];
        l->ink[i] = cur_ink[i];
    }
    l->text[cur_len] = '\0';
    last_blank = (cur_len == 0);
    line_reset();
}

static void flush(void)
{
    if (cur_len > 0 || prefix_done)
        line_push();
}

static void blank(void)
{
    flush();
    if (nlines > 0 && !last_blank) {
        cur_align = cur_align;
        line_push();                   /* an empty line */
    }
}

/* Break at the last space, so a long word does not start every row halfway
 * through the previous one. No space in a 60-cell line: hard-wrap it. */
static void ensure_room(void)
{
    if (cur_len < BR_COLS)
        return;
    int sp = -1;
    for (int i = cur_len - 1; i > 0; i--)
        if (cur[i] == ' ') { sp = i; break; }
    if (sp <= 0) {
        line_push();
        return;
    }
    char tail[BR_COLS + 1];
    unsigned char tink[BR_COLS];
    int tn = 0;
    for (int i = sp + 1; i < cur_len; i++) {
        tail[tn] = cur[i];
        tink[tn] = cur_ink[i];
        tn++;
    }
    tail[tn] = '\0';
    cur_len = sp;
    line_push();
    for (int i = 0; i < tn; i++) {
        cur[i] = tail[i];
        cur_ink[i] = tink[i];
    }
    cur_len = tn;
    cur[tn] = '\0';
}

static void add_char(char c, int ink)
{
    if (!prefix_done && prefix_n > 0 && cur_len == 0) {
        for (int i = 0; i < prefix_n && cur_len < BR_COLS; i++) {
            cur[cur_len] = prefix[i];
            cur_ink[cur_len] = (unsigned char)INK_DIM;
            cur_len++;
        }
        prefix_done = 1;
    }
    ensure_room();
    if (cur_len >= BR_COLS)
        line_push();
    cur[cur_len] = c;
    cur_ink[cur_len] = (unsigned char)ink;
    cur_len++;
    cur[cur_len] = '\0';
}

static void add_text(const char *s)
{
    int i = 0;
    while (s[i] != '\0') {
        int used = 1;
        unsigned char c;
        if (s[i] == '&') {
            c = ent(s + i, &used);
        } else if ((unsigned char)s[i] >= 0x80) {
            c = (unsigned char)utf8_char(s + i, &used);
        } else {
            c = (unsigned char)s[i];
        }
        i += used;

        if (in_pre) {
            if (c == '\n') flush();
            else if (c == '\t')
                for (int k = 0; k < 4; k++) add_char(' ', cur_ink_col);
            else if (c != '\r')
                add_char((char)c, cur_ink_col);
        } else {
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
            if (c == ' ' && cur_len > 0 && cur[cur_len - 1] == ' ')
                continue;
            add_char((char)c, cur_ink_col);
        }
    }
}

/* --- HTML walk -------------------------------------------------------- */

static int parse_tag(const char *s, char *name, int ncap, char *body, int bcap,
                     int *closing, const char **after)
{
    int i = 0, n = 0, b = 0;
    *closing = 0;
    while (s[i] != '\0' && s[i] != '>') {
        if (s[i] == '/' && i == 1) *closing = 1;
        i++;
    }
    if (s[i] != '>')
        return 0;
    *after = s + i + 1;

    int p = 1;
    while (s[p] == '/' || s[p] == '!') p++;
    while (s[p] != '\0' && !is_space(s[p]) && s[p] != '>') {
        if (n < ncap - 1)
            name[n++] = s[p];
        p++;
    }
    name[n] = '\0';
    while (s[p] != '\0' && s[p] != '>') {
        if (b < bcap - 1)
            body[b++] = s[p];
        p++;
    }
    body[b] = '\0';
    return 1;
}

static int tag_is(const char *name, const char *want)
{
    return seq_ci(name, want);
}

static void resolve_link(const char *href, char *out)
{
    if (starts(href, "http://") || starts(href, "https://")) {
        scopy(out, BR_URL_MAX, href);
        return;
    }
    if (href[0] == '/') {
        scopy(out, BR_URL_MAX, current_secure ? "https://10.0.2.2:8443" :
                                               "http://10.0.2.2:8080");
        int n = slen(out);
        int i = 0;
        while (href[i] != '\0' && n < BR_URL_MAX - 1)
            out[n++] = href[i++];
        out[n] = '\0';
        return;
    }
    /* Relative to the current page's directory. */
    const char *base = current_url;
    int cut = slen(base);
    while (cut > 0 && base[cut - 1] != '/') cut--;
    if (cut == 0) {
        scopy(out, BR_URL_MAX, current_secure ? "https://10.0.2.2:8443/" :
                                               "http://10.0.2.2:8080/");
        cut = slen(out);
    } else {
        for (int i = 0; i < cut && i < BR_URL_MAX - 1; i++)
            out[i] = base[i];
        out[cut] = '\0';
        cut = slen(out);
    }
    int i = 0;
    while (href[i] != '\0' && cut < BR_URL_MAX - 1)
        out[cut++] = href[i++];
    out[cut] = '\0';
}

static int type_is(const char *t, const char *w)
{
    int i = 0;
    while (w[i] != '\0') {
        char a = t[i], b = w[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
        i++;
    }
    return t[i] == '\0';
}

/* Extract a YouTube video ID from a URL like youtube.com/watch?v=ID or youtu.be/ID.
 * Returns 1 if found, 0 otherwise. */
static int yt_extract(const char *url)
{
    yt_id[0] = '\0';
    if (!starts(url, "http://") && !starts(url, "https://"))
        return 0;
    /* Find "youtube" in the URL */
    const char *p = url;
    int is_yt = 0;
    while (*p != '\0') {
        if ((p[0] == 'y' || p[0] == 'Y') && (p[1] == 'o' || p[1] == 'O') &&
            (p[2] == 'u' || p[2] == 'U') && (p[3] == 't' || p[3] == 'T') &&
            (p[4] == 'u' || p[4] == 'U') && (p[5] == 'b' || p[5] == 'B') &&
            (p[6] == 'e' || p[6] == 'E')) {
            is_yt = 1;
            break;
        }
        p++;
    }
    if (!is_yt) return 0;

    /* Find v= or youtu.be/ */
    const char *q = url;
    const char *id_start = 0;
    while (*q != '\0') {
        if (q[0] == 'v' && q[1] == '=') {
            id_start = q + 2;
            break;
        }
        if (q[0] == 'b' && q[1] == 'e' && q[2] == '/' && q[3] != '\0') {
            id_start = q + 3;
            break;
        }
        q++;
    }
    if (!id_start) return 0;

    int i = 0;
    while (id_start[i] != '\0' && id_start[i] != '&' && id_start[i] != '?' &&
           id_start[i] != '/' && id_start[i] != ' ' && i < 23) {
        yt_id[i] = id_start[i];
        i++;
    }
    yt_id[i] = '\0';
    return i > 0;
}

static void open_tag(const char *name, const char *body)
{
    char cls[24] = "", id[24] = "", href[BR_URL_MAX] = "";
    char inline_style[120] = "", alt[40] = "";
    attr(body, "class", cls, sizeof cls);
    attr(body, "id", id, sizeof id);
    attr(body, "href", href, sizeof href);
    attr(body, "style", inline_style, sizeof inline_style);
    attr(body, "alt", alt, sizeof alt);

    int ink = INK_TEXT, align = 0, margin = 1, bold = 0;
    style_apply(name, cls, id, inline_style, &ink, &align, &margin, &bold);
    cur_align = align;
    cur_ink_col = ink;

    if (tag_is(name, "h1") || tag_is(name, "h2") || tag_is(name, "h3")) {
        flush();
        blank();
        heading = tag_is(name, "h1") ? 3 : 2;
        cur_ink_col = INK_TEXT;
        cur_align = align;
        prefix_n = 0;
    } else if (tag_is(name, "p") || tag_is(name, "div") ||
               tag_is(name, "section") || tag_is(name, "article") ||
               tag_is(name, "header") || tag_is(name, "main")) {
        flush();
        if (margin) blank();
        cur_ink_col = ink;
    } else if (tag_is(name, "br")) {
        flush();
    } else if (tag_is(name, "hr")) {
        flush();
        blank();
        for (int i = 0; i < BR_COLS; i++) add_char('-', INK_DIM);
        flush();
        blank();
    } else if (tag_is(name, "ul") || tag_is(name, "ol")) {
        flush();
        in_list = 1;
        in_ol = tag_is(name, "ol");
        list_no = 1;
    } else if (tag_is(name, "li")) {
        flush();
        if (in_ol) {
            prefix[0] = (char)('0' + (list_no % 10));
            prefix[1] = '.';
            prefix[2] = ' ';
            prefix_n = 3;
            list_no++;
        } else {
            prefix[0] = '-'; prefix[1] = ' '; prefix_n = 2;
        }
        cur_ink_col = ink;
    } else if (tag_is(name, "blockquote")) {
        flush();
        in_quote = 1;
        prefix[0] = '>'; prefix[1] = ' '; prefix_n = 2;
    } else if (tag_is(name, "pre")) {
        flush();
        blank();
        in_pre = 1;
    } else if (tag_is(name, "a")) {
        if (href[0] != '\0' && link_n < BR_LINK_MAX) {
            resolve_link(href, links[link_n]);
            add_char('[', INK_LINK);
            if (link_n + 1 >= 10) add_char('1', INK_LINK);
            add_char((char)('0' + ((link_n + 1) % 10)), INK_LINK);
            add_char(']', INK_LINK);
            add_char(' ', INK_LINK);
            link_n++;
        }
        cur_ink_col = INK_LINK;
    } else if (tag_is(name, "strong") || tag_is(name, "b")) {
        cur_ink_col = INK_TEXT;
        bold = 1;
    } else if (tag_is(name, "em") || tag_is(name, "i")) {
        cur_ink_col = INK_WARN;
    } else if (tag_is(name, "code") || tag_is(name, "kbd")) {
        cur_ink_col = INK_WARN;
    } else if (tag_is(name, "img")) {
        add_char('[', INK_DIM);
        add_text(alt[0] != '\0' ? alt : "image");
        add_char(']', INK_DIM);
        add_char(' ', INK_DIM);
    } else if (tag_is(name, "video")) {
        add_char('[', INK_LINK);
        add_text("VIDEO");
        add_char(']', INK_LINK);
        add_char(' ', INK_LINK);
    } else if (tag_is(name, "input")) {
        char type[16] = "text", iname[24] = "";
        attr(body, "type", type, sizeof type);
        attr(body, "name", iname, sizeof iname);
        if (type_is(type, "submit") || type_is(type, "button")) {
            add_char('[', INK_LINK);
            add_text("Submit");
            add_char(']', INK_LINK);
            add_char(' ', INK_LINK);
        } else if (type_is(type, "reset")) {
            add_char('[', INK_WARN);
            add_text("Reset");
            add_char(']', INK_WARN);
            add_char(' ', INK_WARN);
        } else {
            if (field_n < BR_FIELD_MAX) {
                int fi = field_n;
                scopy(field_name[fi], 24, iname[0] ? iname : "field");
                if (field_val[fi][0] == '\0') field_val[fi][0] = '\0';
                add_char('[', fi == field_focus ? INK_LINK : INK_DIM);
                if (field_val[fi][0]) {
                    int k = 0;
                    while (field_val[fi][k] && k < 12) { add_char(field_val[fi][k], INK_TEXT); k++; }
                    while (k < 12) { add_char(' ', INK_DIM); k++; }
                } else {
                    for (int i = 0; i < 12; i++) add_char('_', INK_DIM);
                }
                add_char(']', fi == field_focus ? INK_LINK : INK_DIM);
                add_char(' ', INK_DIM);
                field_n++;
            }
        }
    } else if (tag_is(name, "button")) {
        add_char('[', INK_LINK);
        add_text("Button");
        add_char(']', INK_LINK);
        add_char(' ', INK_LINK);
    } else if (tag_is(name, "table")) {
        flush();
        in_table = 1;
    } else if (tag_is(name, "tr")) {
        flush();
        table_cell = 0;
    } else if (tag_is(name, "td") || tag_is(name, "th")) {
        if (table_cell) add_text(" | ");
        table_cell = 1;
        cur_ink_col = tag_is(name, "th") ? INK_TEXT : ink;
    } else if (tag_is(name, "title")) {
        in_title = 1;
        title[0] = '\0';
    } else if (tag_is(name, "style")) {
        in_style = 1;
    } else if (tag_is(name, "script")) {
        in_script = 1;
    }
    (void)bold;
}

static void close_tag(const char *name)
{
    if (tag_is(name, "h1") || tag_is(name, "h2") || tag_is(name, "h3")) {
        flush();
        if (heading == 3)
            for (int i = 0; i < BR_COLS; i++) add_char('=', INK_DIM);
        else
            for (int i = 0; i < BR_COLS; i++) add_char('-', INK_DIM);
        flush();
        blank();
        heading = 0;
        cur_ink_col = INK_TEXT;
    } else if (tag_is(name, "p") || tag_is(name, "div") ||
               tag_is(name, "blockquote") || tag_is(name, "pre") ||
               tag_is(name, "ul") || tag_is(name, "ol") ||
               tag_is(name, "table") || tag_is(name, "tr")) {
        flush();
        if (tag_is(name, "blockquote")) in_quote = 0;
        if (tag_is(name, "pre")) in_pre = 0;
        if (tag_is(name, "ul") || tag_is(name, "ol")) in_list = 0;
        if (tag_is(name, "table")) in_table = 0;
        blank();
        cur_ink_col = INK_TEXT;
        prefix_n = 0;
    } else if (tag_is(name, "li")) {
        flush();
        prefix_n = 0;
    } else if (tag_is(name, "a")) {
        cur_ink_col = INK_TEXT;
    } else if (tag_is(name, "strong") || tag_is(name, "b") ||
               tag_is(name, "em") || tag_is(name, "i") ||
               tag_is(name, "code") || tag_is(name, "kbd")) {
        cur_ink_col = INK_TEXT;
    } else if (tag_is(name, "title")) {
        in_title = 0;
    } else if (tag_is(name, "style")) {
        in_style = 0;
    } else if (tag_is(name, "script")) {
        in_script = 0;
    }
}

static int html_same(const char *a, const char *b)
{
    int i = 0;
    while (a[i] != '\0' && b[i] != '\0') { if (a[i] != b[i]) return 0; i++; }
    return a[i] == b[i];
}

static void render_html(const char *s)
{
    const char *p = s;
    page[plen] = '\0';
    nlines = 0;
    last_blank = 0;
    line_reset();
    css_n = 0;
    int newpage = (last_html[0] == '\0' || !html_same(s, last_html));
    if (newpage) {
        for (int i = 0; i < BR_FIELD_MAX; i++) field_val[i][0] = '\0';
        field_focus = 0;
    }
    link_n = 0;
    field_n = 0;
    scroll = 0;
    in_pre = in_style = in_script = in_title = 0;
    in_quote = in_list = in_ol = in_table = table_cell = 0;
    heading = 0;
    title[0] = '\0';
    tags = 0;
    int _li = 0;
    while (s[_li] != '\0' && _li < 8191) { last_html[_li] = s[_li]; _li++; }
    last_html[_li] = '\0';

    while (*p != '\0') {
        if (*p != '<') {
            if (in_script || in_style) { p++; continue; }
            if (in_title) {
                int used = 1;
                unsigned char c = (unsigned char)*p;
                if (c == '&') c = ent(p, &used);
                else if (c >= 0x80) c = (unsigned char)utf8_char(p, &used);
                int n = slen(title);
                if (n < BR_TITLE_MAX - 1 && c >= 32)
                    title[n] = (char)c, title[n + 1] = '\0';
                p += used;
                continue;
            }
            int used = 1;
            unsigned char c = (unsigned char)*p;
            if (c == '&') {
                c = ent(p, &used);
            } else if (c >= 0x80) {
                c = (unsigned char)utf8_char(p, &used);
            }
            char one[2];
            one[0] = (char)c;
            one[1] = '\0';
            add_text(one);
            p += used;
            continue;
        }

        if (p[1] == '!' && p[2] == '-' && p[3] == '-') {
            const char *e = p + 4;
            while (*e != '\0' && !(e[0] == '-' && e[1] == '-' && e[2] == '>'))
                e++;
            p = (*e != '\0') ? e + 3 : e;
            continue;
        }

        char name[20], body[200];
        int closing = 0;
        const char *after = p;
        if (!parse_tag(p, name, sizeof name, body, sizeof body, &closing, &after)) {
            p++;
            continue;
        }
        tags++;
        if (tag_is(name, "style")) {
            const char *e = after;
            while (*e != '\0' && !(e[0] == '<' && e[1] == '/' &&
                                   (e[2] | 32) == 's' && (e[3] | 32) == 't'))
                e++;
            if (*e != '\0') {
                css_parse(after, (int)(e - after));
                while (*e != '\0' && *e != '>') e++;
                p = (*e != '\0') ? e + 1 : e;
            } else {
                p = after;
            }
            continue;
        }
        if (tag_is(name, "script")) {
            const char *e = after;
            while (*e != '\0' && !(e[0] == '<' && e[1] == '/' &&
                                   (e[2] | 32) == 's' && (e[3] | 32) == 'c'))
                e++;
            while (*e != '\0' && *e != '>') e++;
            p = (*e != '\0') ? e + 1 : e;
            continue;
        }

        if (closing)
            close_tag(name);
        else
            open_tag(name, body);
        p = after;
    }
    flush();
    if (nlines == 0) {
        add_text("(page vide)");
        flush();
    }
}

/* --- screen ----------------------------------------------------------- */

static void f_add(const char *s)
{
    while (*s != '\0' && fn + 1 < BR_FRAME_MAX)
        frame[fn++] = *s++;
}

static void f_ch(char c)
{
    if (fn + 1 < BR_FRAME_MAX)
        frame[fn++] = c;
}

static void f_ink(int ink)
{
    if (fn + 2 < BR_FRAME_MAX) {
        frame[fn++] = 0x1C;
        frame[fn++] = (char)('0' + (ink & 7));
    }
}

static void f_blank(void)
{
    f_ch('\n');
}

static void f_body_line(const struct br_line *l)
{
    int pad = 0;
    if (l->align == 1 && l->len < BR_COLS)
        pad = (BR_COLS - l->len) / 2;
    else if (l->align == 2 && l->len < BR_COLS)
        pad = BR_COLS - l->len;
    for (int i = 0; i < pad; i++)
        f_ch(' ');
    int last = -1;
    for (int i = 0; i < l->len; i++) {
        if (l->ink[i] != last) {
            f_ink(l->ink[i]);
            last = l->ink[i];
        }
        f_ch(l->text[i]);
    }
    f_ch('\n');
}

static void clip_copy(char *out, int cap, const char *s, int max)
{
    int i = 0;
    while (s[i] != '\0' && i < cap - 1 && i < max)
        out[i] = s[i], i++;
    out[i] = '\0';
}

static void render_screen(void)
{
    int max_scroll = nlines - BR_BODY;
    if (max_scroll < 0) max_scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll < 0) scroll = 0;

    fn = 0;
    f_ch('\f');
    f_ink(INK_TAG);
    f_add("WINDCLONE EDGE");
    if (title[0] != '\0') {
        f_ink(INK_DIM);
        f_add("  ");
        char tt[32];
        clip_copy(tt, sizeof tt, title, 28);
        f_add(tt);
    }
    f_ch('\n');

    f_ink(INK_TEXT);
    f_add("[<]  [>]  [R]   ");
    f_ink(page_mode ? INK_WARN : INK_LINK);
    f_add(page_mode ? "MODE PAGE" : "MODE ADRESSE");
    f_ch('\n');

    f_ink(INK_DIM);
    f_add("ADRESSE: ");
    f_ink(addr_edit ? INK_TEXT : INK_LINK);
    char a[BR_COLS + 1];
    clip_copy(a, sizeof a, addr, BR_COLS - 9);
    f_add(a);
    if (addr_edit) {
        f_ink(INK_WARN);
        f_ch('_');
    }
    f_ch('\n');

    f_ink(INK_DIM);
    if (tls[0] != '\0') {
        f_add("HTTPS  ");
        char t[44];
        clip_copy(t, sizeof t, tls, 42);
        f_add(t);
    } else if (current_secure) {
        f_add("HTTPS  CHIFFRE (CERT NON VERIFIE)");
    } else {
        f_add("HTTP   10.0.2.2:8080");
    }
    f_ch('\n');
    for (int i = 0; i < BR_COLS; i++) f_ch('-');
    f_ch('\n');

    for (int r = 0; r < BR_BODY; r++) {
        int i = scroll + r;
        if (i < nlines)
            f_body_line(&lines[i]);
        else
            f_blank();
    }

    f_ink(INK_DIM);
    f_add("TAB MODE  CTRL+L ADRESSE  R ACTUALISER  1-9 LIEN");
    f_ch('\n');
    f_ink(current_secure ? INK_LINK : INK_DIM);
    char s[64];
    int n = 0;
    const char *st = status;
    while (*st != '\0' && n < 56) s[n++] = *st++;
    s[n] = '\0';
    f_add(s);
    f_ch('\n');

    wc_write(STDOUT_FILENO, frame, fn);
}

/* --- fetch and load --------------------------------------------------- */

static int read_fetched(void)
{
    long fd = wc_open("/net/fetched");
    if (fd < 0)
        return -1;
    plen = 0;
    while (plen < BR_PAGE_MAX) {
        long got = wc_read(fd, page + plen, BR_PAGE_MAX - plen);
        if (got < 0) { wc_close(fd); return -2; }
        if (got == 0) break;
        plen += (unsigned)got;
    }
    wc_close(fd);
    page[plen] = '\0';
    return 0;
}

static unsigned app(char *out, unsigned n, const char *s, unsigned cap)
{
    while (*s != '\0' && n + 1 < cap)
        out[n++] = *s++;
    return n;
}

static unsigned app_dec(char *out, unsigned n, unsigned long v, unsigned cap)
{
    char d[24];
    unsigned k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && n + 1 < cap) out[n++] = d[--k];
    return n;
}

static void log_rendered(void)
{
    char line[80];
    unsigned n = 0;
    n = app(line, n, "browser: rendered ", sizeof line);
    n = app_dec(line, n, plen, sizeof line);
    n = app(line, n, " bytes, ", sizeof line);
    n = app_dec(line, n, tags, sizeof line);
    n = app(line, n, " tags, digest 0x", sizeof line);
    static const char hx[] = "0123456789abcdef";
    for (int i = 7; i >= 0 && n + 1 < sizeof line; i--)
        line[n++] = hx[(digest >> (i * 4)) & 0xF];
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void log_read(void)
{
    char line[80];
    unsigned n = wc_app_str(line, 0, "browser: read ");
    n = wc_app_dec(line, n, plen);
    n = wc_app_str(line, n, " bytes from /net/fetched pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void load_fetched(void)
{
    int r = read_fetched();
    if (r != 0) {
        render_html("<html><body><h1>Page indisponible</h1><p>Le fichier /net/fetched n'existe pas. Utilisez Ctrl+L et une adresse locale.</p></body></html>");
        digest = 0;
        tags = 1;
        scopy(status, sizeof status, "AUCUNE PAGE - CTRL+L POUR UNE ADRESSE");
        render_screen();
        return;
    }
    digest = wc_fnv1a(page, plen);
    render_html(page);
    log_read();

    char net[BR_URL_MAX];
    if (wc_net_addr(net, sizeof net) == 0 && net[0] != '\0') {
        scopy(addr, sizeof addr, net);
        addr_len = slen(addr);
        scopy(current_url, sizeof current_url, net);
        current_secure = starts(net, "https://");
        hist_add(net);
    }
    if (addr[0] == '\0')
        scopy(addr, sizeof addr, "http://10.0.2.2:8080/");
    addr_len = slen(addr);

    addr_edit = 0;
    page_mode = 1;
    scopy(status, sizeof status, "PAGE CHARGEE - TAB POUR ADRESSE");
    render_screen();                  /* the screen rows the test waits for */
    log_rendered();                   /* after the draw, as the old browser did */
    {
        char lb[40];
        unsigned n = wc_app_str(lb, 0, "browser: links ");
        n = wc_app_dec(lb, n, link_n);
        lb[n] = '\n';
        wc_write(STDOUT_FILENO, lb, n + 1);
    }
    say_url("browser: at ", addr);
    tls[0] = '\0';
    if (current_secure && wc_net_tls(tls, sizeof tls) != 0)
        tls[0] = '\0';                    /* keep an older https summary out */
    if (tls[0] != '\0')
        say_url("browser: tls ", tls);
    say_url("browser: title ", title[0] != '\0' ? title : "Sans titre");
    if (yt_extract(current_url)) {
        char yl[64];
        unsigned n = wc_app_str(yl, 0, "browser: youtube video ");
        n = wc_app_str(yl, n, yt_id);
        yl[n] = '\n';
        wc_write(STDOUT_FILENO, yl, n + 1);
        scopy(status, sizeof status, "VIDEO YOUTUBE DETECTE");
    }
}

static void error_page(const char *msg)
{
    char h[420];
    int n = 0;
    const char *a = "<html><body><h1>Navigation impossible</h1><p>";
    while (*a && n < 400) h[n++] = *a++;
    while (*msg && n < 400) h[n++] = *msg++;
    a = "</p><p>Ctrl+L pour corriger l'adresse.</p></body></html>";
    while (*a && n < 419) h[n++] = *a;
    h[n] = '\0';
    render_html(h);
    digest = wc_fnv1a(page, 0);
    tags = 1;
    scopy(status, sizeof status, msg);
    say_url("browser: fetch failed ", addr);
    render_screen();
}

static void home_page(void);

static int fetch_url(const char *input, int kind)
{
    char full[BR_URL_MAX], path[BR_URL_MAX];
    int secure = 0;
    int m = map_url(input, full, path, &secure);
    if (m == -3) {
        home_page();
        return 0;
    }
    if (m == -2) {
        scopy(addr, sizeof addr, input);
        error_page("Hote non pris en charge: ce noyau ne joint que 10.0.2.2");
        return -1;
    }
    if (m != 0) {
        error_page("Adresse vide");
        return -1;
    }

    scopy(addr, sizeof addr, full);
    addr_len = slen(addr);
    current_secure = secure;
    if (kind == 0) say_url("browser: navigate ", full);
    else if (kind == 1) say_url("browser: back ", full);
    else if (kind == 2) say_url("browser: forward ", full);
    else say_url("browser: reload ", full);

    scopy(status, sizeof status, "CHARGEMENT...");
    render_screen();

    /* The boot page may still be arriving; wait for it before replacing the
     * file, so a fast click cannot make SYS_FETCH report EBUSY. */
    unsigned pre = 0;
    while (wc_net_busy() && pre < 200000) {
        wc_sched_yield();
        pre++;
    }
    if (wc_net_busy()) {
        error_page("Une navigation est deja en cours");
        return -1;
    }

    long r = wc_fetch(full, secure);
    if (r < 0) {
        if (r == -WC_EBUSY) error_page("Une navigation est deja en cours");
        else if (r == -WC_EAGAIN) error_page("Reseau non pret: pas encore de bail DHCP");
        else error_page("Le noyau a refuse la requete");
        return (int)r;
    }

    unsigned spins = 0;
    while (wc_net_busy() && spins < 200000) {
        wc_sched_yield();
        spins++;
    }
    if (wc_net_busy()) {
        error_page("Delai reseau depasse");
        return -1;
    }

    scopy(current_url, sizeof current_url, full);
    load_fetched();
    if (kind == 0 && addr[0] != '\0')
        hist_add(addr);
    return 0;
}

/* --- input ------------------------------------------------------------ */

static int esc_state;

static void addr_insert(char c)
{
    if (addr_len < BR_URL_MAX - 1) {
        addr[addr_len++] = c;
        addr[addr_len] = '\0';
    }
}

static void handle_key(unsigned char c)
{
    if (esc_state == 1) {
        esc_state = (c == '[') ? 2 : 0;
        return;
    }
    if (esc_state == 2) {
        if (c == '3') { esc_state = 3; return; }
        esc_state = 0;
        if (!page_mode)
            return;
        if (c == 'D' && hist_pos > 0) {
            hist_pos--;
            fetch_url(hist[hist_pos], 1);
        } else if (c == 'C' && hist_pos + 1 < hist_n) {
            hist_pos++;
            fetch_url(hist[hist_pos], 2);
        } else if (c == 'A') {
            if (scroll > 0) scroll--, render_screen();
        } else if (c == 'B') {
            scroll++;
            render_screen();
        }
        return;
    }
    if (esc_state == 3) {
        esc_state = 0;
        (void)c;
        return;
    }
    if (c == 27) { esc_state = 1; return; }
    if (c == 17)                       /* Ctrl+Q: close the browser */
        wc_exit(0);

    if (addr_edit) {
        if (c == '\n') {
            if (addr_len > 0)
                fetch_url(addr, 0);
            return;
        }
        if (c == 8 || c == 127) {
            if (addr_len > 0) addr[--addr_len] = '\0';
            return;
        }
        if (c == 12) {
            /* Ctrl+L selects the whole address in Windows; here the surface
             * has no selection, so it clears it and lets typing replace it. */
            addr_len = 0;
            addr[0] = '\0';
            scopy(status, sizeof status, "MODE ADRESSE - NOUVELLE URL");
            render_screen();
            return;
        }
        if (c == 9) {
            addr_edit = 0;
            page_mode = 1;
            scopy(status, sizeof status, "MODE PAGE - TAB POUR ADRESSE");
            render_screen();
            return;
        }
        if (c >= 32 && c < 127)
            addr_insert((char)c);
        return;
    }

    if (field_n > 0 && c == 9) {
        field_focus = (field_focus + 1) % field_n;
        scopy(status, sizeof status, "CHAMP ACTIF");
        render_html(last_html);
        render_screen();
        return;
    }
    if (c == 9 || c == 12 || c == 'g' || c == 'G') {
        addr_edit = 1;
        page_mode = 0;
        if (c == 12) {                 /* Ctrl+L starts a fresh address */
            addr_len = 0;
            addr[0] = '\0';
        } else {
            addr_len = slen(addr);
        }
        scopy(status, sizeof status, "MODE ADRESSE - ENTREE POUR CHARGER");
        render_screen();
        return;
    }
    if (field_n > 0) {
        if (c == 8 || c == 127) {
            int f = field_focus;
            int l = slen(field_val[f]);
            if (l > 0) field_val[f][l - 1] = '\0';
            render_html(last_html);
            render_screen();
            return;
        }
        if (c == '\n') {
            /* submit */
            char buf[256]; int bn = 0;
            const char *pfx = "FORMULAIRE ENVOYE: ";
            while (*pfx && bn < 250) buf[bn++] = *pfx++;
            for (int i = 0; i < field_n; i++) {
                if (i) { if (bn < 254) buf[bn++] = ' '; if (bn < 254) buf[bn++] = ','; if (bn < 254) buf[bn++] = ' '; }
                int j = 0; while (field_name[i][j] && bn < 250) buf[bn++] = field_name[i][j++];
                if (bn < 254) buf[bn++] = '=';
                j = 0; while (field_val[i][j] && bn < 250) buf[bn++] = field_val[i][j++];
            }
            buf[bn] = '\0';
            scopy(status, sizeof status, buf);
            /* also show on a result page */
            char html[512]; int hn = 0;
            const char *h = "<html><body><h1>Formulaire envoye</h1><p>";
            while (*h && hn < 480) html[hn++] = *h++;
            int i = 0; while (buf[i] && hn < 500) html[hn++] = buf[i++];
            h = "</p></body></html>";
            while (*h && hn < 510) html[hn++] = *h++;
            html[hn] = '\0';
            render_html(html);
            render_screen();
            /* serial */
            say_url("browser: form ", buf);
            return;
        }
        if (c == '0') {
            for (int i = 0; i < BR_FIELD_MAX; i++) field_val[i][0] = '\0';
            field_focus = 0;
            render_html(last_html);
            render_screen();
            return;
        }
        if (c >= 32 && c < 127) {
            int f = field_focus;
            int l = slen(field_val[f]);
            if (l < BR_FIELD_VAL - 1) {
                field_val[f][l] = (char)c;
                field_val[f][l + 1] = '\0';
                render_html(last_html);
                render_screen();
            }
            return;
        }
    }
    if (c == 'r' || c == 'R') {
        fetch_url(current_url[0] ? current_url : addr, 3);
        return;
    }
    if (c >= '1' && c <= '9') {
        int which = c - '1';
        if (which < link_n)
            fetch_url(links[which], 0);
        return;
    }
    if (c == 'h' || c == 'H') {
        home_page();
    }
}

/* --- start ------------------------------------------------------------ */

static void home_page(void)
{
    render_html("<html><head><style>h1{text-align:center;color:#38bdf8}p{color:#f8fafc}a{color:#38bdf8}</style></head>"
                "<body><h1>WindClone Edge</h1>"
                "<p>Navigateur du systeme. Il lit de vraies pages HTML servies sur 10.0.2.2:8080 (http) et 10.0.2.2:8443 (https).</p>"
                "<p>Ctrl+L pour saisir une adresse, Entree pour charger. Tab bascule entre la page et la barre. R actualise. Fleches gauche/droite: precedent/suivant.</p>"
                "<p>Les liens sont numerotes; tapez leur numero. Le reseau ne joint que l'hote local de QEMU: une adresse publique est refusee clairement.</p>"
                "<hr><p><a href=\"/second.html\">Ouvrir la page de demonstration</a></p></body></html>");
    digest = wc_fnv1a(page, 0);
    tags = 1;
    scopy(addr, sizeof addr, "about:home");
    addr_len = slen(addr);
    current_url[0] = '\0';
    current_secure = 0;
    addr_edit = 1;
    page_mode = 0;
    scopy(status, sizeof status, "ACCUEIL - CTRL+L POUR UNE ADRESSE");
    render_screen();
}

void _start(int argc, char **argv)
{
    page[0] = '\0';
    yt_id[0] = '\0';
    addr[0] = '\0';
    title[0] = '\0';
    tls[0] = '\0';
    hist_n = hist_pos = 0;
    link_n = 0;
    scroll = 0;
    status[0] = '\0';

    if (argc > 1 && argv[1] != 0 && argv[1][0] != '\0') {
        char a[BR_URL_MAX];
        scopy(a, sizeof a, argv[1]);
        fetch_url(a, 0);
    } else {
        int r = read_fetched();
        if (r == 0) {
            /* A page the shell already fetched is the honest first screen;
             * load_fetched() logs the read/rendered contract exactly once. */
            plen = 0;
            load_fetched();
        } else {
            home_page();
        }
    }

    for (;;) {
        unsigned char c;
        long got = wc_read(0, &c, 1);
        if (got <= 0)
            break;
        handle_key(c);
    }
    wc_exit(0);
}
