/* Host test for the C++ Markdown -> HTML converter (src/user/cxx/md_core.hpp). */
#include "md_core.hpp"
#include <cstdio>
#include <cstring>
#include <string>

static int failures;

static void check(const char *name, const std::string &got, const std::string &want)
{
    if (got == want) return;
    failures++;
    printf("FAIL %s\n  got:  %s\n  want: %s\n", name, got.c_str(), want.c_str());
}

static std::string run(const char *src)
{
    char out[8192];
    int n = wcmd::convert(src, (int)strlen(src), out, (int)sizeof out);
    if (n < 0) return "<overflow>";
    return std::string(out, (size_t)n);
}

int main()
{
    check("heading", run("# Titre\n"), "<h1>Titre</h1>\n");
    check("h3", run("### Sous-titre\n"), "<h3>Sous-titre</h3>\n");
    check("paragraph", run("bonjour\nle monde\n\nfin\n"),
          "<p>bonjour le monde</p>\n<p>fin</p>\n");
    check("inline", run("**gras** *ital* `a<b` [lien](https://x/y?a=1&b=2)\n"),
          "<p><strong>gras</strong> <em>ital</em> <code>a&lt;b</code> "
          "<a href=\"https://x/y?a=1&amp;b=2\">lien</a></p>\n");
    check("escape", run("1 < 2 & 3 > 2 \"ok\"\n"),
          "<p>1 &lt; 2 &amp; 3 &gt; 2 &quot;ok&quot;</p>\n");
    check("ul", run("- un\n- deux\n\napres\n"),
          "<ul>\n<li>un</li>\n<li>deux</li>\n</ul>\n<p>apres</p>\n");
    check("ol", run("1. premier\n2. second\n"),
          "<ol>\n<li>premier</li>\n<li>second</li>\n</ol>\n");
    check("fence", run("```c\nint x = a < b;\n```\n"),
          "<pre><code>int x = a &lt; b;\n</code></pre>\n");
    check("quote", run("> cite\n"), "<blockquote>cite</blockquote>\n");
    check("rule", run("---\n"), "<hr>\n");
    check("mixed", run("# Doc\n\nTexte **fort**.\n\n- a\n- b\n"),
          "<h1>Doc</h1>\n<p>Texte <strong>fort</strong>.</p>\n"
          "<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n");
    check("empty", run(""), "");
    if (failures) {
        printf("md2html_test: %d echec(s)\n", failures);
        return 1;
    }
    printf("md2html_test: ok (12 cas)\n");
    return 0;
}
