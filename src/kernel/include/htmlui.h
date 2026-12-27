/* WindClone — C ABI du moteur HTML/CSS de l'interface (voir htmlui.hpp). */
#ifndef WINDCLONE_HTMLUI_H
#define WINDCLONE_HTMLUI_H

#ifdef __cplusplus
extern "C" {
#endif

/* Draw an HTML/CSS document in the box (x,y,w) with the kernel gfx
 * primitives. Returns the height used. names/vals substitute {{name}}. */
int  wc_html_draw(const char *html, int hlen, const char *css, int clen,
                  int x, int y, int w,
                  const char *const *names, const char *const *vals, int nvars);

/* Read a UTF-8 file from the initrd into buf (NUL-terminated). Returns size or -1. */
int  wc_html_read_file(const char *path, char *buf, int cap);

/* Boot self-test: reads /System/ui/login.html and /etc/theme.css, lays out
 * off-screen into a RAM surface and checks the parse/layout results. */
void wc_html_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
