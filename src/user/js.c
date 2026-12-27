/* WindClone — /bin/js : Duktape JavaScript runner for tool scripts (lot 7).
 *
 * The browser embeds Duktape for page scripts; this is the same engine and
 * the same freestanding port layer, exposed as a normal system tool so
 * JavaScript can serve outside the browser: JSON formatting, text search,
 * statistics, report generation. It provides print, console.log, readFile,
 * writeFile, exit and scriptArgs; Duktape's built-in JSON/Math/String/Array
 * are available as usual.
 *
 * Usage: js <script.js> [args...]
 *        js -e "<code>" [args...]
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"
#include "duktape.h"
#include "duk_port.h"

void wc_port_set_deadline(unsigned long ticks);

static char js_src[65536];

/* Duktape references strlen; duk_port.c supplies memcpy/memset/strcmp but not
 * this one (the browser's gfxfont.c provided it there). */
unsigned long strlen(const char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    return n;
}

static void out_str(const char *s, unsigned long n)
{
    if (n) wc_write(STDOUT_FILENO, s, n);
}

static void err_str(const char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    wc_write(STDERR_FILENO, s, n);
}

static duk_ret_t js_print(duk_context *ctx)
{
    int n = duk_get_top(ctx);
    for (int i = 0; i < n; i++) {
        duk_size_t len = 0;
        const char *s = duk_safe_to_lstring(ctx, i, &len);
        if (i) out_str(" ", 1);
        out_str(s, (unsigned long)len);
    }
    out_str("\n", 1);
    return 0;
}

static duk_ret_t js_readfile(duk_context *ctx)
{
    const char *path = duk_require_string(ctx, 0);
    long fd = wc_open(path);
    if (fd < 0) {
        duk_push_error_object(ctx, DUK_ERR_ERROR, "readFile: impossible d'ouvrir %s", path);
        return duk_throw(ctx);
    }
    long n = 0;
    for (;;) {
        if (n >= (long)sizeof js_src - 1) break;
        long r = wc_read(fd, js_src + n, (unsigned long)(sizeof js_src - 1 - n));
        if (r <= 0) break;
        n += r;
    }
    wc_close(fd);
    duk_push_lstring(ctx, js_src, (duk_size_t)n);
    return 1;
}

static duk_ret_t js_writefile(duk_context *ctx)
{
    const char *path = duk_require_string(ctx, 0);
    duk_size_t len = 0;
    const char *data = duk_require_lstring(ctx, 1, &len);
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        duk_push_error_object(ctx, DUK_ERR_ERROR, "writeFile: impossible d'ecrire %s", path);
        return duk_throw(ctx);
    }
    long off = 0;
    while (off < (long)len) {
        long w = wc_write(fd, data + off, len - (duk_size_t)off);
        if (w <= 0) break;
        off += w;
    }
    wc_close(fd);
    duk_push_int(ctx, (int)off);
    return 1;
}

static duk_ret_t js_exit(duk_context *ctx)
{
    int code = duk_get_top(ctx) > 0 ? duk_to_int(ctx, 0) : 0;
    wc_exit(code);
    return 0;
}

static void reg(duk_context *ctx, const char *name, duk_c_function fn, duk_idx_t nargs)
{
    duk_push_c_function(ctx, fn, nargs);
    duk_put_global_string(ctx, name);
}

static int run_source(duk_context *ctx, const char *src, int len)
{
    wc_port_set_deadline(wc_ticks() + 3000);
    if (duk_peval_lstring(ctx, src, (duk_size_t)len) != 0) {
        const char *msg = duk_safe_to_string(ctx, -1);
        err_str("js: erreur: ");
        err_str(msg ? msg : "?");
        err_str("\n");
        duk_pop(ctx);
        return 1;
    }
    duk_pop(ctx);
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        err_str("usage: js <script.js> [args...] | js -e \"<code>\" [args...]\n");
        wc_exit(2);
    }
    const char *src = 0;
    int len = 0;
    int arg_start = 2;
    if (argv[1][0] == '-' && argv[1][1] == 'e' && argv[1][2] == '\0') {
        if (argc < 3) {
            err_str("usage: js -e \"<code>\" [args...]\n");
            wc_exit(2);
        }
        src = argv[2];
        while (src[len]) len++;
        arg_start = 3;
    } else {
        long fd = wc_open(argv[1]);
        if (fd < 0) {
            err_str("js: impossible d'ouvrir ");
            err_str(argv[1]);
            err_str("\n");
            wc_exit(1);
        }
        while (len < (int)sizeof js_src - 1) {
            long r = wc_read(fd, js_src + len, (unsigned long)(sizeof js_src - 1 - len));
            if (r <= 0) break;
            len += (int)r;
        }
        wc_close(fd);
        src = js_src;
        arg_start = 2;
    }

    duk_context *ctx = duk_create_heap(
        (duk_alloc_function)duk_port_alloc,
        (duk_realloc_function)duk_port_realloc,
        (duk_free_function)duk_port_free, 0, 0);
    if (!ctx) {
        err_str("js: impossible de creer le moteur Duktape\n");
        wc_exit(1);
    }
    reg(ctx, "print", js_print, DUK_VARARGS);
    reg(ctx, "readFile", js_readfile, 1);
    reg(ctx, "writeFile", js_writefile, 2);
    reg(ctx, "exit", js_exit, 1);
    /* console.log -> print */
    duk_push_global_object(ctx);
    duk_get_prop_string(ctx, -1, "print");
    duk_idx_t pidx = duk_get_top(ctx) - 1;
    duk_push_object(ctx);
    duk_dup(ctx, pidx);
    duk_put_prop_string(ctx, -2, "log");
    duk_put_prop_string(ctx, -3, "console");
    duk_pop(ctx);
    /* scriptArgs array */
    duk_push_array(ctx);
    int n = 0;
    for (int i = arg_start; i < argc; i++) {
        duk_push_string(ctx, argv[i]);
        duk_put_prop_index(ctx, -2, (duk_uarridx_t)n++);
    }
    duk_put_global_string(ctx, "scriptArgs");
    int rc = run_source(ctx, src, len);
    duk_destroy_heap(ctx);
    wc_exit(rc);
}
