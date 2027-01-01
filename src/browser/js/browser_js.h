/* WindClone — browser JavaScript bridge (see browser_js.c). */
#ifndef WINDCLONE_BROWSER_JS_H
#define WINDCLONE_BROWSER_JS_H

/* Execute the page's <script> tags against a small DOM, then serialize the
 * mutated DOM back into pagebuf when a script changed it. Returns the new HTML
 * length, or 0 when the page was left untouched. url is the current page URL
 * used to resolve relative links and block cross-origin fetches. */
unsigned br_js_run_page(char *pagebuf, unsigned plen, const char *url,
                        unsigned cap);
/* One-shot viewport for the next br_js_run_page() call (iframe document):
 * sets window.innerWidth/innerHeight to w x h instead of the 80x24 stub. */
void br_js_set_viewport(int w, int h);
/* Script counters of the last br_js_run_page() call. */
void br_js_last_stats(int *scripts, int *ok, int *errors);
/* 1 when the page did not fit in the JS DOM (JS_NODE_MAX nodes): the
 * serialized DOM is then only the start of the document. */
int br_js_dom_truncated(void);
/* Number of JS errors logged for the current page (reset by br_js_run_page). */
int br_js_error_count(void);
void br_js_reset_errors(void);

/* URL requested by the page (location.href / location.assign / form.submit).
 * Returns its length, or 0. The pending request is cleared. */
unsigned br_js_take_navigation(char *out, unsigned cap);
/* URL set by history.pushState/replaceState, or 0. Cleared on read. */
unsigned br_js_take_push(char *out, unsigned cap);

/* Dispatch a real "submit" event on the page form (by id, else by form
 * index) in the live JS context. Returns 1 when a handler called
 * preventDefault(), 0 when the submit may continue, -1 without a page. */
int br_js_submit_event(int form_index, const char *form_id);
int br_js_take_title(char *buf, int cap);

/* --- live page (timers, requestAnimationFrame, canvas 2D) --------------- */
/* Stop the live context of the previous page and free its Duktape heap. */
void br_js_live_reset(void);
/* Run due timers and one animation frame (if due). Returns the new serialized
 * HTML length when a callback changed the DOM (pagebuf is overwritten), or 0.
 * Canvas pixels are read separately through br_js_canvas_pixels. */
unsigned br_js_live_pump(char *pagebuf, unsigned cap);
/* Returns 1 once if a canvas was drawn since the last call, then clears it. */
int br_js_live_canvas_dirty(void);
/* Renderer lookup: canvas slot attached to the element with this id. */
int br_js_canvas_find(const char *id, int *w, int *h);
/* RGB pixels (w*h*3 bytes) of a canvas slot, or 0. */
const unsigned char *br_js_canvas_pixels(int slot, int *w, int *h);

#endif
