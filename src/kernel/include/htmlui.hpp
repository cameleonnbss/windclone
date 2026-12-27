/* WindClone — moteur de mise en page HTML/CSS de l'interface (lot 7).
 *
 * La classe wcl::HtmlDoc lit un sous-ensemble HTML (div, p, h1/h2/h3, ul/li,
 * span, b/i, code, a, br, hr) et une feuille CSS (couleurs, taille, gras,
 * marges, padding, fond, bord et rayon). Elle produit une liste de commandes
 * de dessin (rectangles et fragments de texte) via des callbacks, ce qui la
 * rend testable sur l'hote et utilisable dans le noyau avec gfx.
 *
 * Aucune allocation dynamique, aucune exception, aucune STL.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_HTMLUI_HPP
#define WINDCLONE_HTMLUI_HPP

namespace wcl {

struct HtmlCanvas {
    void (*rect)(void *ud, int x, int y, int w, int h, unsigned rgb,
                 int radius, int border_rgb);
    void (*text)(void *ud, int x, int y, const char *s, int style, unsigned rgb);
    int  (*measure)(void *ud, const char *s, int style);
};

class HtmlDoc {
public:
    static const int MAX_NODES = 224;
    static const int MAX_DEPTH = 20;
    static const int MAX_CSS = 2048;

    /* Parse the HTML slice and build the stylesheet from css + <style> tags.
     * The html/cs slices only need to stay valid until layout() returns. */
    bool parse(const char *html, int len, const char *css, int csslen);

    /* Lay out and draw the document in the box (x,y,w). Returns the total
     * height used. Variables named {{name}} in text are replaced from
     * names/vals. */
    int layout(int x, int y, int w, const HtmlCanvas &cv, void *ud,
               const char *const *names, const char *const *vals, int nvars);

    int node_count() const { return nodes_n; }
    int css_length() const { return css_n; }

private:
    enum Tag {
        T_ROOT, T_DIV, T_P, T_H1, T_H2, T_H3, T_UL, T_OL, T_LI, T_SPAN,
        T_B, T_I, T_CODE, T_A, T_BR, T_HR, T_STRONG, T_EM, T_TEXT
    };
    struct Node {
        unsigned char tag;
        short parent, next;
        int first, last;
        const char *cls;   int clslen;
        const char *id;    int idlen;
        const char *style; int stylelen;
        const char *text;  int textlen;
        int y, h;
    };
    Node nodes[MAX_NODES];
    int nodes_n;
    char cssbuf[MAX_CSS];
    int css_n;
    const HtmlCanvas *cv;
    void *ud;
    const char *const *vnames;
    const char *const *vvals;
    int nvars;

    int add_node(int tag, int parent);
    void parse_attrs(const char *s, int n, const char **cls, int *clslen,
                     const char **id, int *idlen, const char **style, int *stylelen,
                     bool *selfclose);
    void css_get(const Node &n, const char *prop, char *out, int cap);
    bool css_color(const Node &n, const char *prop, unsigned *out);
    int  css_px(const Node &n, const char *prop, int fallback);
    int  style_base(const Node &n) const;
    unsigned inherited_color(const Node &n, int depth);
    bool inherited_bold(const Node &n);
    int  build_text(const Node &n, char *out, int cap);
    int  measure(const char *s, int style);
    void emit_rect(int x, int y, int w, int h, unsigned rgb, int radius, int border_rgb);
    void emit_text(int x, int y, const char *s, int style, unsigned rgb);
    int  flow_inline(int idx, int x, int y, int w, bool draw,
                     unsigned color, int base_style, int *out_next);
    int  flow_run(int idx, int x, int y, int w, bool draw, unsigned color,
                  int base_style, int *cx, int *cy, int *line_h, int *out_next);
    int  margin_px(const Node &n, const char *prop, int fallback);
    int  layout_block(int idx, int x, int y, int w);
    void paint_block(int idx, int x, int y, int w);
    int  node_tag_name(const Node &n, char *out, int cap);
    const char *tag_name(int tag) const;
    static bool is_inline_tag(int tag);
};

} // namespace wcl

#endif
