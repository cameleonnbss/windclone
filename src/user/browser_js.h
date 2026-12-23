/* WindClone — browser JavaScript bridge (see browser_js.c). */
#ifndef WINDCLONE_BROWSER_JS_H
#define WINDCLONE_BROWSER_JS_H

/* Execute the page's <script> tags against a small DOM, then serialize the
 * mutated DOM back into pagebuf when a script changed it. Returns the new HTML
 * length, or 0 when the page was left untouched. url is the current page URL
 * used to resolve relative links and block cross-origin fetches. */
unsigned br_js_run_page(char *pagebuf, unsigned plen, const char *url,
                        unsigned cap);

/* URL requested by the page (location.href / location.assign / form.submit).
 * Returns its length, or 0. The pending request is cleared. */
unsigned br_js_take_navigation(char *out, unsigned cap);
/* URL set by history.pushState/replaceState, or 0. Cleared on read. */
unsigned br_js_take_push(char *out, unsigned cap);

#endif
