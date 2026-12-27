/* WindClone — C side of the Rust wc_css module (CSS + HTML text helpers). */
#ifndef WINDCLONE_RUST_CSS_H
#define WINDCLONE_RUST_CSS_H

int  rust_css_color(const char *s);
int  rust_css_decl(const char *decl, int len, const char *prop, char *out, int cap);
int  rust_css_match(const char *css, int len, const char *tag, const char *cls,
                    const char *id, const char *prop, char *out, int cap);
int  rust_html_decode(const char *in, int len, char *out, int cap);
void rust_css_selftest(void);

#endif
