#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "wcuser.h"
#include "wcstr.h"
#include "py/mpconfig.h"
#include "py/runtime.h"
#include "py/compile.h"
#include "py/lexer.h"
#include "py/parse.h"
#include "py/nlr.h"
#include "py/gc.h"
#include "py/obj.h"
#include "py/objstr.h"
#include "py/objlist.h"
#include "py/objexcept.h"
#include "py/mphal.h"
#include "py/repl.h"

#define MPY_HEAP_BYTES (512u * 1024u)
#define MPY_SRC_MAX    (128u * 1024u)
static unsigned char mpy_heap[MPY_HEAP_BYTES] __attribute__((aligned(16)));
static char mpy_src[MPY_SRC_MAX + 1];
static char *stack_top;

static const char *msg_usage =
    "usage: mpy [-c code | file.py [args] | -]\n";

static void out(const char *s) { wc_write(1, s, wc_strlen(s)); }
static void err(const char *s) { wc_write(2, s, wc_strlen(s)); }

void gc_collect(void) {
    void *dummy;
    gc_collect_start();
    gc_collect_root(&dummy, ((mp_uint_t)stack_top - (mp_uint_t)&dummy) / sizeof(mp_uint_t));
    gc_collect_end();
}

static int run_source(const char *src, size_t len) {
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        mp_lexer_t *lex = mp_lexer_new_from_str_len(MP_QSTR__lt_stdin_gt_, src, len, 0);
        qstr source_name = lex->source_name;
        mp_parse_tree_t tree = mp_parse(lex, MP_PARSE_FILE_INPUT);
        mp_obj_t fun = mp_compile(&tree, source_name, false);
        mp_call_function_0(fun);
        nlr_pop();
        return 0;
    }
    mp_obj_print_exception(&mp_plat_print, MP_OBJ_FROM_PTR(nlr.ret_val));
    return 1;
}

static long read_all_fd(long fd, char *buf, size_t cap) {
    size_t n = 0;
    while (n < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - n));
        if (r < 0) return r;
        if (r == 0) break;
        n += (size_t)r;
    }
    buf[n] = '\0';
    return (long)n;
}

static void set_sys_argv(int argc, char **argv, int first) {
    mp_obj_list_init(MP_OBJ_TO_PTR(mp_sys_argv), 0);
    for (int i = first; i < argc; i++) {
        const char *a = argv[i];
        mp_obj_list_append(mp_sys_argv,
            mp_obj_new_str_of_type(&mp_type_str, (const byte *)a, wc_strlen(a)));
    }
}

static void add_sys_path(const char *dir) {
    mp_obj_list_append(mp_sys_path,
        mp_obj_new_str_of_type(&mp_type_str, (const byte *)dir, wc_strlen(dir)));
}

/* Read one line from stdin, echoing when interactive. Returns length, -1 on
 * EOF (no pending chars) and -2 on Ctrl+C. */
static long repl_read_line(char *buf, size_t cap, int interactive) {
    size_t n = 0;
    for (;;) {
        int c = mp_hal_stdin_rx_chr();
        if (c == 4) {
            if (n == 0) return -1;
            break;
        }
        if (c == '\r' || c == '\n') {
            if (interactive) out("\r\n");
            break;
        }
        if (c == 3) {
            if (interactive) out("^C\r\n");
            buf[0] = '\0';
            return -2;
        }
        if ((c == 8 || c == 127) && n > 0) {
            n--;
            if (interactive) out("\b \b");
            continue;
        }
        if (c == 0) continue;
        if (n + 1 < cap) {
            buf[n++] = (char)c;
            if (interactive) {
                char ch = (char)c;
                wc_write(1, &ch, 1);
            }
        }
    }
    buf[n] = '\0';
    return (long)n;
}

/* Execute one REPL input (single-input parse prints expression values).
 * Returns 0 normally, 1 after a caught exception, 2 for SystemExit. */
static int repl_exec(const char *src, size_t len, int *exit_code) {
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        mp_lexer_t *lex = mp_lexer_new_from_str_len(MP_QSTR__lt_stdin_gt_, src, len, 0);
        qstr source_name = lex->source_name;
        mp_parse_tree_t tree = mp_parse(lex, MP_PARSE_SINGLE_INPUT);
        mp_obj_t fun = mp_compile(&tree, source_name, true);
        mp_call_function_0(fun);
        nlr_pop();
        return 0;
    }
    mp_obj_t exc = MP_OBJ_FROM_PTR(nlr.ret_val);
    if (mp_obj_is_type(exc, &mp_type_SystemExit)) {
        *exit_code = 0;
        mp_obj_exception_t *e = MP_OBJ_TO_PTR(exc);
        if (e->args->len > 0)
            mp_obj_get_int_maybe(e->args->items[0], exit_code);
        return 2;
    }
    mp_obj_print_exception(&mp_plat_print, exc);
    return 1;
}

static int run_repl(void) {
    int interactive = wc_stdin_piped() == 0;
    if (interactive)
        out("MicroPython 1.24.1 on WindClone (x86_64)\n");
    char line[1024];
    size_t slen = 0;
    int exit_code = 0;
    for (;;) {
        if (interactive)
            out(slen ? "... " : ">>> ");
        long n = repl_read_line(line, sizeof line, interactive);
        if (n == -1)
            break;
        if (n == -2) {
            slen = 0;
            continue;
        }
        if (slen == 0 && n == 0)
            continue;
        if (slen + (size_t)n + 2 >= MPY_SRC_MAX) {
            err("mpy: input too long\n");
            slen = 0;
            continue;
        }
        memcpy(mpy_src + slen, line, (size_t)n);
        slen += (size_t)n;
        mpy_src[slen++] = '\n';
        mpy_src[slen] = '\0';
        // Continue decision ignores the final newline: compound blocks and
        // open brackets keep reading, a blank line closes a block.
        mpy_src[slen - 1] = '\0';
        bool cont = mp_repl_continue_with_input(mpy_src);
        mpy_src[slen - 1] = '\n';
        if (cont)
            continue;
        int rc = repl_exec(mpy_src, slen, &exit_code);
        slen = 0;
        if (rc == 2)
            return exit_code;
    }
    return 0;
}

void _start(int argc, char **argv) {
    int stack_dummy;
    stack_top = (char *)&stack_dummy;
    gc_init(mpy_heap, mpy_heap + sizeof(mpy_heap));
    mp_init();
    add_sys_path("/lib/python");
    add_sys_path("/tests/python");
    int rc = 0;
    if (argc >= 3 && argv[1][0] == '-' && argv[1][1] == 'c' && argv[1][2] == '\0') {
        set_sys_argv(argc, argv, 1);
        rc = run_source(argv[2], wc_strlen(argv[2]));
    } else if (argc >= 2 && argv[1][0] == '-' && argv[1][1] == '\0') {
        set_sys_argv(argc, argv, 1);
        long n = read_all_fd(0, mpy_src, MPY_SRC_MAX);
        rc = n < 0 ? 1 : run_source(mpy_src, (size_t)n);
    } else if (argc >= 2) {
        set_sys_argv(argc, argv, 1);
        long fd = wc_open(argv[1]);
        if (fd < 0) {
            err("mpy: cannot open "); err(argv[1]); err("\n");
            rc = 2;
        } else {
            long n = read_all_fd(fd, mpy_src, MPY_SRC_MAX);
            wc_close(fd);
            rc = n < 0 ? 1 : run_source(mpy_src, (size_t)n);
        }
    } else {
        set_sys_argv(argc, argv, 1);
        rc = run_repl();
    }
    mp_deinit();
    wc_exit(rc);
}
