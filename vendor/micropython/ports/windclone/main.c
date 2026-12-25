#include <stddef.h>
#include <stdint.h>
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

#define MPY_HEAP_BYTES (512u * 1024u)
#define MPY_SRC_MAX    (128u * 1024u)
static unsigned char mpy_heap[MPY_HEAP_BYTES] __attribute__((aligned(16)));
static char mpy_src[MPY_SRC_MAX + 1];
static char *stack_top;

static const char *msg_usage =
    "usage: mpy [-c code | file.py | -]\n";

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

void _start(int argc, char **argv) {
    int stack_dummy;
    stack_top = (char *)&stack_dummy;
    gc_init(mpy_heap, mpy_heap + sizeof(mpy_heap));
    mp_init();
    int rc = 0;
    if (argc >= 3 && argv[1][0] == '-' && argv[1][1] == 'c' && argv[1][2] == '\0') {
        rc = run_source(argv[2], wc_strlen(argv[2]));
    } else if (argc >= 2 && argv[1][0] == '-' && argv[1][1] == '\0') {
        long n = read_all_fd(0, mpy_src, MPY_SRC_MAX);
        rc = n < 0 ? 1 : run_source(mpy_src, (size_t)n);
    } else if (argc >= 2) {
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
        out(msg_usage);
        rc = 2;
    }
    mp_deinit();
    wc_exit(rc);
}
