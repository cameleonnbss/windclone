/* Host test for the C++ HTML/CSS layout engine (src/kernel/ui/desktop/htmlui.cpp).
 * The Rust wc_css helpers are stubbed with a small parser for the test CSS. */
#include "htmlui.hpp"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

extern "C" {
int rust_css_color(const char *s)
{
    if (!s) return -1;
    if (s[0] == '#') {
        unsigned v = (unsigned)strtoul(s + 1, nullptr, 16);
        if (strlen(s) == 4) {
            unsigned r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
            return (int)((r * 17) << 16 | (g * 17) << 8 | (b * 17));
        }
        return (int)v;
    }
    if (!strcmp(s, "white")) return 0xFFFFFF;
    if (!strcmp(s, "black")) return 0;
    return -1;
}
int rust_css_decl(const char *decl, int len, const char *prop, char *out, int cap)
{
    std::string d(decl, (size_t)len);
    std::string p = prop;
    size_t pos = 0;
    bool found = false;
    std::string val;
    while (pos < d.size()) {
        size_t e = d.find(';', pos);
        if (e == std::string::npos) e = d.size();
        std::string item = d.substr(pos, e - pos);
        size_t c = item.find(':');
        if (c != std::string::npos) {
            std::string k = item.substr(0, c);
            while (!k.empty() && k.back() == ' ') k.pop_back();
            while (!k.empty() && k.front() == ' ') k.erase(k.begin());
            if (k == p) {
                val = item.substr(c + 1);
                while (!val.empty() && val.front() == ' ') val.erase(val.begin());
                while (!val.empty() && val.back() == ' ') val.pop_back();
                found = true;
            }
        }
        pos = e + 1;
    }
    if (!found) return 0;
    snprintf(out, (size_t)cap, "%s", val.c_str());
    return 1;
}
int rust_css_match(const char *css, int len, const char *tag, const char *cls,
                   const char *id, const char *prop, char *out, int cap)
{
    (void)id;
    std::string s(css, (size_t)len);
    size_t pos = 0;
    bool found = false;
    while (pos < s.size()) {
        size_t b = s.find('{', pos);
        if (b == std::string::npos) break;
        size_t e = s.find('}', b);
        if (e == std::string::npos) break;
        std::string sel = s.substr(pos, b - pos);
        while (!sel.empty() && (sel.back() == ' ' || sel.back() == '\n')) sel.pop_back();
        size_t st = 0;
        while (st < sel.size() && (sel[st] == ' ' || sel[st] == '\n')) st++;
        std::string sel2 = sel.substr(st);
        bool match = (sel2 == std::string("*")) || (sel2 == tag);
        if (!match && sel2.size() > 1 && sel2[0] == '.') {
            std::string want = sel2.substr(1);
            std::string cl = cls;
            match = (" " + cl + " ").find(" " + want + " ") != std::string::npos;
        }
        if (!match && sel2 == "body") match = false;
        if (match) {
            std::string body = s.substr(b + 1, e - b - 1);
            if (rust_css_decl(body.c_str(), (int)body.size(), prop, out, cap)) found = true;
        }
        pos = e + 1;
    }
    return found ? 1 : 0;
}
int rust_html_decode(const char *in, int len, char *out, int cap)
{
    int o = 0;
    for (int i = 0; i < len && o + 1 < cap; ) {
        if (in[i] == '&') {
            if (i + 4 < len && !strncmp(in + i, "&amp;", 5)) { out[o++] = '&'; i += 5; continue; }
            if (i + 3 < len && !strncmp(in + i, "&lt;", 4)) { out[o++] = '<'; i += 4; continue; }
            if (i + 3 < len && !strncmp(in + i, "&gt;", 4)) { out[o++] = '>'; i += 4; continue; }
        }
        out[o++] = in[i++];
    }
    out[o] = 0;
    return o;
}
}

struct Rec {
    std::vector<std::string> texts;
    int rects = 0;
    int max_right = 0;
    int bad_rects = 0;
};

static void t_rect(void *ud, int x, int y, int w, int h, unsigned rgb,
                   int radius, int border)
{
    (void)y; (void)radius; (void)border;
    Rec *r = (Rec *)ud;
    r->rects++;
    if (rgb == 0 && border < 0) r->bad_rects++;
    if (x + w > r->max_right) r->max_right = x + w;
    (void)h;
}

static void t_text(void *ud, int x, int y, const char *s, int style, unsigned rgb)
{
    (void)y; (void)style; (void)rgb;
    Rec *r = (Rec *)ud;
    r->texts.push_back(s);
    if (x > 1000) r->bad_rects++;
}

static int t_measure(void *ud, const char *s, int style)
{
    (void)ud;
    int n = (int)strlen(s);
    return n * (style >= 3 ? 14 : (style >= 2 ? 10 : 7));
}

static int failures = 0;
static void check(const char *what, bool ok)
{
    if (!ok) { printf("htmlui_test: FAIL %s\n", what); failures++; }
}

int main()
{
    const char *css =
        ".card { background: #ffffff; border-color: #dcdcdc; padding: 8px; border-radius: 6px; }\n"
        "h1 { color: #0078d4; font-size: 28px; }\n"
        ".muted { color: #666666; }\n";
    const char *html =
        "<div class=\"card\"><h1>WindClone &amp; {{version}}</h1>"
        "<p class=\"muted\">Bonjour {{user}}, ceci est un paragraphe assez long pour etre coupe en plusieurs lignes par le moteur de mise en page.</p>"
        "<ul><li>un</li><li>deux</li></ul>"
        "<p>texte <b>gras</b> et <code>code</code></p></div>";
    wcl::HtmlDoc doc;
    check("parse", doc.parse(html, (int)strlen(html), css, (int)strlen(css)));
    check("nodes", doc.node_count() > 8);
    check("css", doc.css_length() > 100);
    const char *names[2] = { "version", "user" };
    const char *vals[2] = { "0.1.642", "Florian" };
    Rec rec;
    wcl::HtmlCanvas cv = { t_rect, t_text, t_measure };
    int h = doc.layout(10, 20, 320, cv, &rec, names, vals, 2);
    check("height", h > 60 && h < 600);
    check("rects", rec.rects >= 1);
    check("texts", rec.texts.size() >= 8);
    check("width", rec.max_right <= 10 + 320 + 1);
    bool saw_version = false, saw_user = false, saw_bold = false, saw_code = false;
    for (auto &t : rec.texts) {
        if (t.find("0.1.642") != std::string::npos) saw_version = true;
        if (t.find("Florian") != std::string::npos) saw_user = true;
        if (t == "gras") saw_bold = true;
        if (t == "code") saw_code = true;
    }
    check("version subst", saw_version);
    check("user subst", saw_user);
    check("bold inline", saw_bold);
    check("code inline", saw_code);
    check("no bad rect", rec.bad_rects == 0);
    // Variables without values stay literal.
    wcl::HtmlDoc doc2;
    check("parse2", doc2.parse("<p>{{inconnu}}</p>", 16, "", 0));
    Rec r2;
    doc2.layout(0, 0, 200, cv, &r2, nullptr, nullptr, 0);
    bool literal = !r2.texts.empty() && r2.texts[0].find("{{inconnu}}") != std::string::npos;
    check("literal placeholder", literal);
    if (failures) { printf("htmlui_test: %d failure(s)\n", failures); return 1; }
    printf("htmlui_test: OK (parse, css, wrap, vars, inline, %d rects, %d texts, h=%d)\n",
           rec.rects, (int)rec.texts.size(), h);
    return 0;
}
