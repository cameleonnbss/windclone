/* WindClone — C ABI to the Rust wc_css CSS/HTML helper module.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include "rust_css.h"
#include "serial.h"
#include "kassert.h"
#include "string.h"

extern int wc_css_color(const uint8_t *ptr, size_t len);
extern int wc_css_decl(const uint8_t *ptr, size_t len, const uint8_t *prop,
                       uint8_t *out, size_t cap);
extern int wc_css_match(const uint8_t *css, size_t len, const uint8_t *tag,
                        const uint8_t *cls, const uint8_t *id,
                        const uint8_t *prop, uint8_t *out, size_t cap);
extern int wc_html_decode(const uint8_t *ptr, size_t len, uint8_t *out, size_t cap);

int rust_css_color(const char *s)
{
    if (s == NULL) return -1;
    return wc_css_color((const uint8_t *)s, strlen(s));
}

int rust_css_decl(const char *decl, int len, const char *prop, char *out, int cap)
{
    if (decl == NULL || prop == NULL || out == NULL || cap <= 0 || len < 0) return 0;
    return wc_css_decl((const uint8_t *)decl, (size_t)len,
                       (const uint8_t *)prop, (uint8_t *)out, (size_t)cap) ? 1 : 0;
}

int rust_css_match(const char *css, int len, const char *tag, const char *cls,
                   const char *id, const char *prop, char *out, int cap)
{
    if (css == NULL || tag == NULL || cls == NULL || id == NULL || prop == NULL ||
        out == NULL || cap <= 0 || len < 0)
        return 0;
    return wc_css_match((const uint8_t *)css, (size_t)len,
                        (const uint8_t *)tag, (const uint8_t *)cls,
                        (const uint8_t *)id, (const uint8_t *)prop,
                        (uint8_t *)out, (size_t)cap) ? 1 : 0;
}

int rust_html_decode(const char *in, int len, char *out, int cap)
{
    if (in == NULL || out == NULL || cap <= 0 || len < 0) return -1;
    return wc_html_decode((const uint8_t *)in, (size_t)len, (uint8_t *)out, (size_t)cap);
}

static void ccheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("rust: wc_css selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_css selftest failed");
    }
}

void rust_css_selftest(void)
{
    serial_write("rust: wc_css selftest (CSS colour/decl/rules + HTML entities)\n");
    ccheck("color hex", rust_css_color("#0078d4"), 0x0078D4);
    ccheck("color short", rust_css_color("#abc"), 0xAABBCC);
    ccheck("color name", rust_css_color("white"), 0xFFFFFF);
    ccheck("color bad", rust_css_color("zzz"), -1);
    static const char decl[] = "color: #fff; background-color: #0078d4; font-size: 14px";
    char out[48];
    ccheck("decl bg", rust_css_decl(decl, (int)sizeof decl - 1, "background-color", out, (int)sizeof out), 1);
    ccheck("decl val", strcmp(out, "#0078d4") == 0, 1);
    static const char css[] =
        "body { color: #111; } .card { color: #222; } h1, .title { color: #0078d4; }";
    ccheck("match body", rust_css_match(css, (int)sizeof css - 1, "body", "", "", "color", out, (int)sizeof out), 1);
    ccheck("match body val", strcmp(out, "#111") == 0, 1);
    ccheck("match card", rust_css_match(css, (int)sizeof css - 1, "div", "card", "", "color", out, (int)sizeof out), 1);
    ccheck("match card val", strcmp(out, "#222") == 0, 1);
    ccheck("match h1", rust_css_match(css, (int)sizeof css - 1, "h1", "", "", "color", out, (int)sizeof out), 1);
    ccheck("match h1 val", strcmp(out, "#0078d4") == 0, 1);
    ccheck("match none", rust_css_match(css, (int)sizeof css - 1, "p", "", "", "color", out, (int)sizeof out), 0);
    static const char ent[] = "a &amp; b &lt;c&gt;";
    int n = rust_html_decode(ent, (int)sizeof ent - 1, out, (int)sizeof out);
    ccheck("entities len", n, 9);
    ccheck("entities val", strcmp(out, "a & b <c>") == 0, 1);
    serial_write("rust: wc_css color/decl/rules/entities ok\n");
    serial_write("step: rust css ok (wc_css no_std CSS parser + HTML entities)\n");
}
