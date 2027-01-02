/* WindClone — engine of /bin/awk, the missing Unix text programming tool.
 *
 * A compact integer awk: rules BEGIN/END/pattern{action}, fields $0..$NF,
 * variables NR NF FNR FILENAME FS OFS ORS, BEGIN/END, if/while/for/for-in,
 * arrays, print/printf/sprintf, and the usual string builtins (length,
 * substr, index, split, tolower, toupper, int, sub, gsub, match).  Regular
 * expressions are POSIX ERE converted to the shared BRE matcher in
 * src/user/uregex.h, the same engine grep and sed use.
 *
 * The header is freestanding-friendly (no libc, no floating point) and also
 * compiles hosted so tests/cxx/awk_test.c can exercise the whole language on
 * the build machine.  Values are 64-bit signed integers or strings (no
 * doubles): windclone userland is built with -mno-sse -msoft-float, so a
 * real awk double would need a soft-float library the system does not have.
 * Output goes through a callback supplied by the embedder.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AWK_CORE_H
#define WINDCLONE_AWK_CORE_H

#include "utools.h"
#include "uregex.h"

#define AW_STR      2048
#define AW_KEY      256
#define AW_LINE     2048
#define AW_TOKS     1024
#define AW_NODES    1024
#define AW_STMTS    640
#define AW_RULES    128
#define AW_VARS     160
#define AW_ARRAYS   16
#define AW_ARR_MAX  128
#define AW_FIELDS   128
#define AW_FUNCS    16
#define AW_PARAMS   8
#define AW_CALL_DEPTH 16
#define AW_FNAME    32
#define AW_LONG_MAX 999999999999999999L

/* Token kinds.  Operator and keyword tokens double as AST operators. */
enum aw_tok_kind {
    T_EOF = 0, T_NL, T_SEMI, T_NUM, T_STR, T_IDENT, T_REGEX,
    T_LBRACE, T_RBRACE, T_LPAREN, T_RPAREN, T_LBRACKET, T_RBRACKET,
    T_COMMA, T_DOLLAR, T_QUESTION, T_COLON,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT, T_POW,
    T_ASSIGN, T_PLUSEQ, T_MINUSEQ, T_STAREQ, T_SLASHEQ, T_MODEQ,
    T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_AND, T_OR, T_PIPE, T_NOT,
    T_MATCH, T_NMATCH, T_INC, T_DEC,
    T_BEGIN, T_END, T_IF, T_ELSE, T_WHILE, T_FOR, T_DO, T_IN,
    T_BREAK, T_CONTINUE, T_NEXT, T_EXIT, T_PRINT, T_PRINTF, T_DELETE,
    T_GETLINE, T_FUNCTION, T_RETURN
};

/* AST node kinds. */
enum aw_node_kind {
    NK_NUM = 0, NK_STR, NK_VAR, NK_FIELD, NK_ARR, NK_REGEX, NK_BIN, NK_UN,
    NK_ASSIGN, NK_PRE, NK_POST, NK_TERN, NK_CALL, NK_LIST, NK_CAT, NK_IN,
    NK_GETLINE
};

/* Statement kinds. */
enum aw_stmt_kind {
    SK_EXPR = 0, SK_PRINT, SK_PRINTF, SK_IF, SK_WHILE, SK_DO_WHILE,
    SK_FOR, SK_FORIN, SK_BLOCK, SK_BREAK, SK_CONTINUE, SK_NEXT, SK_EXIT,
    SK_DELETE, SK_RETURN
};

/* Rule kinds. */
enum aw_rule_kind { RK_NORMAL = 0, RK_BEGIN, RK_END };

struct aw_tok {
    unsigned char kind;
    long num;
    char text[AW_STR];
};

struct aw_node {
    unsigned char kind;
    unsigned char op;
    int a, b, c;              /* child node indexes */
    int next;                 /* NK_LIST chain */
    long num;
    char text[AW_STR];
};

struct aw_stmt {
    unsigned char kind;
    int a, b, c, d;
    int next;                 /* SK_BLOCK statement chain */
};

struct aw_rule {
    unsigned char kind;
    int pat;                  /* node index or -1 (always true) */
    int pat2;                 /* range end node or -1 (single pattern) */
    int action;               /* stmt index or -1 (default print $0) */
    unsigned char in_range;   /* pat,pat2 range is currently open */
};

struct aw_var {
    char name[32];
    char val[AW_STR];
    unsigned char used;
};

struct aw_item {
    char key[AW_KEY];
    char val[AW_STR];
    unsigned char used;
};

struct aw_arr {
    char name[32];
    struct aw_item items[AW_ARR_MAX];
    unsigned char used;
};

struct aw_func {
    char name[AW_FNAME];
    char params[AW_PARAMS][32];
    int nparams;
    int body;
    unsigned char used;
};

struct aw_engine {
    int ntok, pos;
    int nnode, nstmt, nrules;
    struct aw_tok toks[AW_TOKS];
    struct aw_node nodes[AW_NODES];
    struct aw_stmt stmts[AW_STMTS];
    struct aw_rule rules[AW_RULES];
    struct aw_var vars[AW_VARS];
    struct aw_arr arrays[AW_ARRAYS];
    char rec[AW_LINE];
    char fields[AW_FIELDS][AW_STR];
    int nf;
    struct aw_func funcs[AW_FUNCS];
    char ret_val[AW_STR];
    int call_depth;
    char call_saved[AW_CALL_DEPTH][AW_PARAMS][AW_STR];
    char call_args[AW_CALL_DEPTH][AW_PARAMS][AW_STR];
    unsigned char call_used[AW_CALL_DEPTH][AW_PARAMS];
    int skip_record;
    int parsing_func;
    char err[128];
    int exiting;
    int exit_code;
    int utf8;                 /* LC_CTYPE locale is UTF-8 */
    int french;               /* fr_FR.UTF-8 collation */
    int print_no_gt;          /* parsing a print arg list: '>' is redirection */
    void (*out)(void *ctx, const char *s, int len);
    void *out_ctx;
    /* getline/close bridge supplied by the command wrapper (awk.c).  The
     * engine itself stays syscall-free for the host test. */
    int (*getline_fn)(void *ctx, const char *file, char *buf, int cap,
                      int *first, const char **name);
    int (*close_fn)(void *ctx, const char *file);
    void *getline_ctx;
    /* print/printf redirection bridge (> file, >> file).  target NULL means
     * stdout; append is 1 for >>.  Returns 0 on success. */
    int (*write_fn)(void *ctx, const char *target, int append,
                    const char *s, int len);
    void *write_ctx;
    /* system(cmd) and "cmd" | getline bridges (awk.c supplies them). */
    int (*system_fn)(void *ctx, const char *cmd);
    void *system_ctx;
    int (*pipe_getline_fn)(void *ctx, const char *cmd, char *buf, int cap);
    void *pipe_ctx;
};

struct aw_val {
    char s[AW_STR];
};

/* ------------------------------------------------------------------ */
/* small helpers (no libc)                                            */
/* ------------------------------------------------------------------ */

static inline int aw_len(const char *s)
{
    int n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

static inline int aw_streq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static inline int aw_strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* Character (code point) helpers for the UTF-8 locale mode (0.1.668). */
static inline int aw_cp_count(const char *s, int utf8)
{
    if (!utf8)
        return aw_len(s);
    int n = 0;
    while (*s != '\0') {
        int cp;
        s += lu_decode(s, &cp);
        n++;
    }
    return n;
}

/* Byte offset of character index `chars` (0-based) in s. */
static inline int aw_byte_of_char(const char *s, int chars, int utf8)
{
    int i = 0;
    if (!utf8) {
        int n = aw_len(s);
        return chars < n ? chars : n;
    }
    while (chars > 0 && s[i] != '\0') {
        int cp;
        i += lu_decode(s + i, &cp);
        chars--;
    }
    return i;
}

/* Number of complete characters in s[0..bytes). */
static inline int aw_char_prefix(const char *s, int bytes)
{
    int i = 0, n = 0;
    while (i < bytes && s[i] != '\0') {
        int cp;
        i += lu_decode(s + i, &cp);
        n++;
    }
    return n;
}

static inline void aw_copy(char *dst, int cap, const char *src)
{
    int n = 0;
    while (src[n] != '\0' && n < cap - 1) {
        dst[n] = src[n];
        n++;
    }
    if (cap > 0)
        dst[n] = '\0';
}

static inline void aw_copy_n(char *dst, int cap, const char *src, int len)
{
    int n = 0;
    while (n < len && n < cap - 1) {
        dst[n] = src[n];
        n++;
    }
    if (cap > 0)
        dst[n] = '\0';
}

static inline void aw_val_set(struct aw_val *v, const char *s)
{
    aw_copy(v->s, AW_STR, s);
}

static inline void aw_val_set_n(struct aw_val *v, const char *s, int len)
{
    aw_copy_n(v->s, AW_STR, s, len);
}

static inline void aw_long_str(char *out, long v)
{
    char tmp[24];
    int n = 0, o = 0;
    unsigned long mag;

    if (v < 0) {
        out[o++] = '-';
        mag = 0UL - (unsigned long)v;
    } else {
        mag = (unsigned long)v;
    }
    if (mag == 0)
        tmp[n++] = '0';
    while (mag > 0) {
        tmp[n++] = (char)('0' + (mag % 10UL));
        mag /= 10UL;
    }
    while (n > 0)
        out[o++] = tmp[--n];
    out[o] = '\0';
}

static inline long aw_num_prefix(const char *s)
{
    long sign = 1, v = 0;
    int any = 0;

    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
        s++;
    if (*s == '-') {
        sign = -1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        any = 1;
        if (v < AW_LONG_MAX / 10)
            v = v * 10 + (*s - '0');
        s++;
    }
    if (!any)
        return 0;
    return sign * v;
}

static inline int aw_is_num(const char *s, long *out)
{
    long sign = 1, v = 0;
    int any = 0;

    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
        s++;
    if (*s == '-') {
        sign = -1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        any = 1;
        if (v < AW_LONG_MAX / 10)
            v = v * 10 + (*s - '0');
        s++;
    }
    if (!any)
        return 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
        s++;
    if (*s != '\0')
        return 0;
    *out = sign * v;
    return 1;
}

static inline int aw_truth(const char *s)
{
    long v;
    if (aw_is_num(s, &v))
        return v != 0;
    return s[0] != '\0';
}

static inline int aw_errcpy(struct aw_engine *e, const char *msg)
{
    if (e->err[0] == '\0')
        aw_copy(e->err, (int)sizeof e->err, msg);
    return -1;
}

static inline int aw_emit(struct aw_engine *e, const char *s, int len)
{
    if (len > 0 && e->out != NULL)
        e->out(e->out_ctx, s, len);
    return 0;
}

/* ------------------------------------------------------------------ */
/* variables and arrays                                               */
/* ------------------------------------------------------------------ */

static inline struct aw_var *aw_var_find(struct aw_engine *e, const char *name)
{
    for (int i = 0; i < AW_VARS; i++) {
        if (e->vars[i].used && aw_streq(e->vars[i].name, name))
            return &e->vars[i];
    }
    return NULL;
}

static inline const char *aw_var_get(struct aw_engine *e, const char *name)
{
    struct aw_var *v = aw_var_find(e, name);
    return v != NULL ? v->val : "";
}

static inline void aw_var_set_raw(struct aw_engine *e, const char *name,
                                  const char *val)
{
    struct aw_var *v = aw_var_find(e, name);
    if (v == NULL) {
        for (int i = 0; i < AW_VARS; i++) {
            if (!e->vars[i].used) {
                v = &e->vars[i];
                v->used = 1;
                aw_copy(v->name, (int)sizeof v->name, name);
                aw_copy(v->val, (int)sizeof v->val, val);
                return;
            }
        }
        return;                  /* var table full: ignore */
    }
    aw_copy(v->val, (int)sizeof v->val, val);
}

static inline void aw_var_unset(struct aw_engine *e, const char *name)
{
    struct aw_var *v = aw_var_find(e, name);
    if (v != NULL)
        v->used = 0;
}

static inline void aw_var_set_num_raw(struct aw_engine *e, const char *name,
                                      long num)
{
    char buf[32];
    aw_long_str(buf, num);
    aw_var_set_raw(e, name, buf);
}

static inline struct aw_arr *aw_arr_find(struct aw_engine *e, const char *name,
                                         int create)
{
    for (int i = 0; i < AW_ARRAYS; i++) {
        if (e->arrays[i].used && aw_streq(e->arrays[i].name, name))
            return &e->arrays[i];
    }
    if (!create)
        return NULL;
    for (int i = 0; i < AW_ARRAYS; i++) {
        if (!e->arrays[i].used) {
            e->arrays[i].used = 1;
            aw_copy(e->arrays[i].name, (int)sizeof e->arrays[i].name, name);
            return &e->arrays[i];
        }
    }
    return NULL;
}

static inline const char *aw_arr_get(struct aw_engine *e, const char *name,
                                     const char *key)
{
    struct aw_arr *ar = aw_arr_find(e, name, 0);
    if (ar == NULL)
        return "";
    for (int i = 0; i < AW_ARR_MAX; i++) {
        if (ar->items[i].used && aw_streq(ar->items[i].key, key))
            return ar->items[i].val;
    }
    return "";
}

static inline int aw_arr_has(struct aw_engine *e, const char *name,
                             const char *key)
{
    struct aw_arr *ar = aw_arr_find(e, name, 0);
    if (ar == NULL)
        return 0;
    for (int i = 0; i < AW_ARR_MAX; i++) {
        if (ar->items[i].used && aw_streq(ar->items[i].key, key))
            return 1;
    }
    return 0;
}

static inline void aw_arr_set(struct aw_engine *e, const char *name,
                              const char *key, const char *val)
{
    struct aw_arr *ar = aw_arr_find(e, name, 1);
    if (ar == NULL)
        return;
    for (int i = 0; i < AW_ARR_MAX; i++) {
        if (ar->items[i].used && aw_streq(ar->items[i].key, key)) {
            aw_copy(ar->items[i].val, (int)sizeof ar->items[i].val, val);
            return;
        }
    }
    for (int i = 0; i < AW_ARR_MAX; i++) {
        if (!ar->items[i].used) {
            ar->items[i].used = 1;
            aw_copy(ar->items[i].key, (int)sizeof ar->items[i].key, key);
            aw_copy(ar->items[i].val, (int)sizeof ar->items[i].val, val);
            return;
        }
    }
}

static inline void aw_arr_delete(struct aw_engine *e, const char *name,
                                 const char *key)
{
    struct aw_arr *ar = aw_arr_find(e, name, 0);
    if (ar == NULL)
        return;
    for (int i = 0; i < AW_ARR_MAX; i++) {
        if (!ar->items[i].used)
            continue;
        if (key == NULL || aw_streq(ar->items[i].key, key))
            ar->items[i].used = 0;
    }
}

/* ------------------------------------------------------------------ */
/* records, fields and the NF special variable                        */
/* ------------------------------------------------------------------ */

static inline void aw_rebuild_record(struct aw_engine *e)
{
    const char *ofs = aw_var_get(e, "OFS");
    int o = 0;

    for (int i = 0; i < e->nf; i++) {
        if (i > 0) {
            for (int k = 0; ofs[k] != '\0' && o < AW_LINE - 1; k++)
                e->rec[o++] = ofs[k];
        }
        const char *f = e->fields[i];
        for (int k = 0; f[k] != '\0' && o < AW_LINE - 1; k++)
            e->rec[o++] = f[k];
    }
    e->rec[o] = '\0';
}

static inline void aw_add_field(struct aw_engine *e, const char *s, int len)
{
    if (e->nf >= AW_FIELDS)
        return;
    aw_copy_n(e->fields[e->nf], AW_STR, s, len);
    e->nf++;
}

struct aw_span {
    int start;
    int len;
};

/* Split s[0..len) according to FS into byte spans.  With the engine in UTF-8
 * mode (0.1.668): FS="" splits into code points, FS=" " treats Unicode
 * whitespace as separators, and a single-character FS is one code point (an
 * accented letter works).  In byte mode every rule is the legacy one. */
static inline int aw_split_spans(const struct aw_engine *e, const char *s,
                                 int len, const char *fs,
                                 struct aw_span *sp, int max)
{
    int count = 0;
    int u8 = e->utf8;
    if (len <= 0)
        return 0;
    if (fs[0] == '\0') {
        int i = 0;
        while (i < len && count < max) {
            int cl = 1;
            if (u8) {
                int cp;
                cl = lu_decode(s + i, &cp);
            }
            if (i + cl > len)
                cl = len - i;
            sp[count].start = i;
            sp[count].len = cl;
            count++;
            i += cl;
        }
        return count;
    }
    if (fs[0] == ' ' && fs[1] == '\0') {
        int i = 0;
        while (i < len) {
            while (i < len) {
                int cp, cl;
                if (u8) {
                    cl = lu_decode(s + i, &cp);
                    if (!lu_cp_space(cp))
                        break;
                } else {
                    char c = s[i];
                    if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r'))
                        break;
                    cl = 1;
                }
                i += cl;
            }
            if (i >= len)
                break;
            int start = i;
            while (i < len) {
                int cp, cl;
                if (u8) {
                    cl = lu_decode(s + i, &cp);
                    if (lu_cp_space(cp))
                        break;
                } else {
                    char c = s[i];
                    if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                        break;
                    cl = 1;
                }
                i += cl;
            }
            if (count < max) {
                sp[count].start = start;
                sp[count].len = i - start;
                count++;
            }
        }
        return count;
    }
    if (fs[1] != '\0') {
        /* Multi-character FS is an ERE (gawk behaviour); zero-length
         * matches never split a field. */
        char bre[UR_PAT_MAX * 2];
        ur_ere_to_bre(fs, bre, (int)sizeof bre);
        int pos = 0, from = 0;
        for (;;) {
            int ms = 0, me = 0;
            if (from > len || !ur_bre_search(s, bre, 0, from, &ms, &me))
                break;
            if (me <= ms) {
                if (ms >= len)
                    break;
                int cp, cl = 1;
                if (u8) {
                    cl = lu_decode(s + ms, &cp);
                    if (ms + cl > len)
                        cl = len - ms;
                }
                from = ms + cl;
                continue;
            }
            if (count < max) {
                sp[count].start = pos;
                sp[count].len = ms - pos;
                count++;
            }
            pos = me;
            from = me;
        }
        if (count < max) {
            sp[count].start = pos;
            sp[count].len = len - pos;
            count++;
        }
        return count;
    }
    int delim, dl = 1;
    if (u8)
        dl = lu_decode(fs, &delim);
    else
        delim = (unsigned char)fs[0];
    int i = 0, ended_sep = 0;
    while (i < len) {
        int start = i;
        ended_sep = 0;
        while (i < len) {
            int cp, cl;
            if (u8)
                cl = lu_decode(s + i, &cp);
            else {
                cp = (unsigned char)s[i];
                cl = 1;
            }
            if (cp == delim)
                break;
            i += cl;
        }
        if (count < max) {
            sp[count].start = start;
            sp[count].len = i - start;
            count++;
        }
        if (i >= len)
            break;
        i += dl;                 /* skip the separator */
        ended_sep = (i >= len);
    }
    if (ended_sep && count < max) {
        sp[count].start = len;
        sp[count].len = 0;
        count++;
    }
    return count;
}

static inline void aw_split_record(struct aw_engine *e)
{
    const char *fs = aw_var_get(e, "FS");
    int len = aw_len(e->rec);

    e->nf = 0;
    if (len == 0) {
        aw_var_set_num_raw(e, "NF", 0);
        return;
    }
    struct aw_span sp[AW_FIELDS];
    int count = aw_split_spans(e, e->rec, len, fs, sp, AW_FIELDS);
    for (int i = 0; i < count; i++)
        aw_add_field(e, e->rec + sp[i].start, sp[i].len);
    aw_var_set_num_raw(e, "NF", e->nf);
}

static inline void aw_get_field(struct aw_engine *e, long n, struct aw_val *out)
{
    if (n == 0) {
        aw_val_set(out, e->rec);
        return;
    }
    if (n < 0 || n > e->nf) {
        out->s[0] = '\0';
        return;
    }
    aw_val_set(out, e->fields[n - 1]);
}

static inline int aw_set_field(struct aw_engine *e, long n, const char *val)
{
    if (n == 0) {
        aw_copy(e->rec, AW_LINE, val);
        aw_split_record(e);
        return 0;
    }
    if (n < 0 || n > AW_FIELDS)
        return aw_errcpy(e, "field index out of range");
    if (n > e->nf) {
        for (int i = e->nf; i < (int)n; i++)
            e->fields[i][0] = '\0';
        e->nf = (int)n;
    }
    aw_copy(e->fields[n - 1], AW_STR, val);
    aw_rebuild_record(e);
    aw_var_set_num_raw(e, "NF", e->nf);
    return 0;
}

static inline void aw_set_var(struct aw_engine *e, const char *name,
                              const char *val)
{
    if (aw_streq(name, "NF")) {
        long v = aw_num_prefix(val);
        if (v < 0)
            v = 0;
        if (v > AW_FIELDS)
            v = AW_FIELDS;
        e->nf = (int)v;
        for (int i = e->nf; i < AW_FIELDS; i++)
            e->fields[i][0] = '\0';
        aw_rebuild_record(e);
        aw_var_set_num_raw(e, "NF", e->nf);
        return;
    }
    aw_var_set_raw(e, name, val);
}

/* Split a string into array entries "1".."n" (split built-in). */
static inline int aw_split_into(struct aw_engine *e, const char *arr,
                                const char *s, const char *fs)
{
    char key[24];
    int len = aw_len(s);

    aw_arr_delete(e, arr, NULL);
    struct aw_span sp[AW_ARR_MAX];
    int count = aw_split_spans(e, s, len, fs, sp, AW_ARR_MAX);
    for (int i = 0; i < count; i++) {
        char tmp[AW_STR];
        aw_copy_n(tmp, AW_STR, s + sp[i].start, sp[i].len);
        aw_long_str(key, i + 1);
        aw_arr_set(e, arr, key, tmp);
    }
    return count;
}

/* ------------------------------------------------------------------ */
/* regular expressions (ERE through the shared uregex BRE matcher)    */
/* ------------------------------------------------------------------ */

static inline int aw_regex_search(const char *text, const char *ere,
                                  int start, int *ms, int *me,
                                  int caps[10][2])
{
    char bre[UR_PAT_MAX * 2];
    ur_ere_to_bre(ere, bre, (int)sizeof bre);
    if (caps != NULL)
        return ur_bre_search_cap(text, bre, 0, start, ms, me, caps);
    return ur_bre_search(text, bre, 0, start, ms, me);
}

/* ------------------------------------------------------------------ */
/* lexer                                                              */
/* ------------------------------------------------------------------ */

static inline int aw_push_tok(struct aw_engine *e, int kind, const char *text,
                              long num)
{
    if (e->ntok >= AW_TOKS - 1)
        return aw_errcpy(e, "program too long");
    struct aw_tok *t = &e->toks[e->ntok++];
    t->kind = (unsigned char)kind;
    t->num = num;
    if (text != NULL)
        aw_copy(t->text, AW_STR, text);
    else
        t->text[0] = '\0';
    return 0;
}

static inline int aw_keyword(const char *s)
{
    if (aw_streq(s, "BEGIN")) return T_BEGIN;
    if (aw_streq(s, "END")) return T_END;
    if (aw_streq(s, "if")) return T_IF;
    if (aw_streq(s, "else")) return T_ELSE;
    if (aw_streq(s, "while")) return T_WHILE;
    if (aw_streq(s, "do")) return T_DO;
    if (aw_streq(s, "for")) return T_FOR;
    if (aw_streq(s, "in")) return T_IN;
    if (aw_streq(s, "break")) return T_BREAK;
    if (aw_streq(s, "continue")) return T_CONTINUE;
    if (aw_streq(s, "next")) return T_NEXT;
    if (aw_streq(s, "exit")) return T_EXIT;
    if (aw_streq(s, "print")) return T_PRINT;
    if (aw_streq(s, "printf")) return T_PRINTF;
    if (aw_streq(s, "delete")) return T_DELETE;
    if (aw_streq(s, "getline")) return T_GETLINE;
    if (aw_streq(s, "function") || aw_streq(s, "func")) return T_FUNCTION;
    if (aw_streq(s, "return")) return T_RETURN;
    return 0;
}

static inline int aw_is_alpha(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static inline int aw_is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static inline int aw_tokenize(struct aw_engine *e, const char *s)
{
    int i = 0;
    int regex_ok = 1;

    while (s[i] != '\0') {
        char c = s[i];

        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\\' && (s[i + 1] == '\n' || s[i + 1] == '\r')) {
            i++;
            if (s[i] == '\r')
                i++;
            if (s[i] == '\n')
                i++;
            continue;
        }
        if (c == '#') {
            while (s[i] != '\0' && s[i] != '\n')
                i++;
            continue;
        }
        if (c == '\n') {
            if (aw_push_tok(e, T_NL, NULL, 0) < 0)
                return -1;
            i++;
            regex_ok = 1;
            continue;
        }
        if (c == '"') {
            char buf[AW_STR];
            int n = 0;
            int closed = 0;
            i++;
            while (s[i] != '\0' && s[i] != '\n') {
                char ch = s[i++];
                if (ch == '"') {
                    closed = 1;
                    break;
                }
                if (ch == '\\' && s[i] != '\0') {
                    char nx = s[i++];
                    if (nx == 'n') ch = '\n';
                    else if (nx == 't') ch = '\t';
                    else if (nx == 'r') ch = '\r';
                    else if (nx == '\\') ch = '\\';
                    else if (nx == '"') ch = '"';
                    else if (nx == 'a') ch = '\a';
                    else if (nx == 'b') ch = '\b';
                    else if (nx == 'f') ch = '\f';
                    else if (nx == 'v') ch = '\v';
                    else ch = nx;
                }
                if (n < AW_STR - 1)
                    buf[n++] = ch;
            }
            if (!closed)
                return aw_errcpy(e, "unterminated string");
            buf[n] = '\0';
            if (aw_push_tok(e, T_STR, buf, 0) < 0)
                return -1;
            regex_ok = 0;
            continue;
        }
        if (c == '/' && regex_ok) {
            char buf[AW_STR];
            int n = 0;
            int closed = 0;
            i++;
            while (s[i] != '\0' && s[i] != '\n') {
                if (s[i] == '\\' && s[i + 1] != '\0') {
                    if (s[i + 1] == '/') {
                        if (n < AW_STR - 1)
                            buf[n++] = '/';
                    } else {
                        if (n < AW_STR - 2) {
                            buf[n++] = '\\';
                            buf[n++] = s[i + 1];
                        }
                    }
                    i += 2;
                    continue;
                }
                if (s[i] == '/') {
                    i++;
                    closed = 1;
                    break;
                }
                if (n < AW_STR - 1)
                    buf[n++] = s[i];
                i++;
            }
            if (!closed)
                return aw_errcpy(e, "unterminated regular expression");
            buf[n] = '\0';
            if (aw_push_tok(e, T_REGEX, buf, 0) < 0)
                return -1;
            regex_ok = 0;
            continue;
        }
        if (aw_is_digit(c)) {
            long v = 0;
            while (aw_is_digit(s[i])) {
                if (v < AW_LONG_MAX / 10)
                    v = v * 10 + (s[i] - '0');
                i++;
            }
            if (s[i] == '.' || aw_is_alpha(s[i]))
                return aw_errcpy(e, "invalid number (integer awk)");
            if (aw_push_tok(e, T_NUM, NULL, v) < 0)
                return -1;
            regex_ok = 0;
            continue;
        }
        if (aw_is_alpha(c)) {
            char buf[64];
            int n = 0;
            while (aw_is_alpha(s[i]) || aw_is_digit(s[i])) {
                if (n < (int)sizeof buf - 1)
                    buf[n++] = s[i];
                i++;
            }
            buf[n] = '\0';
            int kw = aw_keyword(buf);
            if (kw != 0) {
                if (aw_push_tok(e, kw, buf, 0) < 0)
                    return -1;
                regex_ok = 1;
            } else {
                if (aw_push_tok(e, T_IDENT, buf, 0) < 0)
                    return -1;
                regex_ok = 0;
            }
            continue;
        }
        if (c == '&' && s[i + 1] == '&') {
            if (aw_push_tok(e, T_AND, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '|' && s[i + 1] != '|') {
            if (aw_push_tok(e, T_PIPE, NULL, 0) < 0) return -1;
            i++; regex_ok = 1; continue;
        }
        if (c == '|' && s[i + 1] == '|') {
            if (aw_push_tok(e, T_OR, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '!' && s[i + 1] == '~') {
            if (aw_push_tok(e, T_NMATCH, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '!' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_NE, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '=' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_EQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '~') {
            if (aw_push_tok(e, T_MATCH, NULL, 0) < 0) return -1;
            i++; regex_ok = 1; continue;
        }
        if (c == '!' ) {
            if (aw_push_tok(e, T_NOT, NULL, 0) < 0) return -1;
            i++; regex_ok = 1; continue;
        }
        if (c == '<') {
            if (s[i + 1] == '=') {
                if (aw_push_tok(e, T_LE, NULL, 0) < 0) return -1;
                i += 2;
            } else {
                if (aw_push_tok(e, T_LT, NULL, 0) < 0) return -1;
                i++;
            }
            regex_ok = 1; continue;
        }
        if (c == '>') {
            if (s[i + 1] == '=') {
                if (aw_push_tok(e, T_GE, NULL, 0) < 0) return -1;
                i += 2;
            } else {
                if (aw_push_tok(e, T_GT, NULL, 0) < 0) return -1;
                i++;
            }
            regex_ok = 1; continue;
        }
        if (c == '+' && s[i + 1] == '+') {
            if (aw_push_tok(e, T_INC, NULL, 0) < 0) return -1;
            /* postfix ++ behaves as a value end; prefix ++ expects an
             * operand, but '/' after it is not a regex in practice. */
            i += 2; regex_ok = 0; continue;
        }
        if (c == '-' && s[i + 1] == '-') {
            if (aw_push_tok(e, T_DEC, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 0; continue;
        }
        if (c == '+' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_PLUSEQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '-' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_MINUSEQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '*' && s[i + 1] == '*') {
            if (aw_push_tok(e, T_POW, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '*' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_STAREQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '/' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_SLASHEQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        if (c == '%' && s[i + 1] == '=') {
            if (aw_push_tok(e, T_MODEQ, NULL, 0) < 0) return -1;
            i += 2; regex_ok = 1; continue;
        }
        {
            int kind = 0;
            switch (c) {
            case '{': kind = T_LBRACE; break;
            case '}': kind = T_RBRACE; break;
            case '(': kind = T_LPAREN; break;
            case ')': kind = T_RPAREN; break;
            case '[': kind = T_LBRACKET; break;
            case ']': kind = T_RBRACKET; break;
            case ',': kind = T_COMMA; break;
            case '$': kind = T_DOLLAR; break;
            case '?': kind = T_QUESTION; break;
            case ':': kind = T_COLON; break;
            case '+': kind = T_PLUS; break;
            case '-': kind = T_MINUS; break;
            case '*': kind = T_STAR; break;
            case '/': kind = T_SLASH; break;
            case '%': kind = T_PERCENT; break;
            case '^': kind = T_POW; break;
            case '=': kind = T_ASSIGN; break;
            case ';': kind = T_SEMI; break;
            default: break;
            }
            if (kind == 0)
                return aw_errcpy(e, "unexpected character in program");
            if (aw_push_tok(e, kind, NULL, 0) < 0)
                return -1;
            i++;
            regex_ok = !(kind == T_RPAREN || kind == T_RBRACKET);
            continue;
        }
    }
    if (e->ntok >= AW_TOKS - 1)
        return aw_errcpy(e, "program too long");
    e->toks[e->ntok].kind = T_EOF;
    e->toks[e->ntok].num = 0;
    e->toks[e->ntok].text[0] = '\0';
    return 0;
}

/* ------------------------------------------------------------------ */
/* parser                                                             */
/* ------------------------------------------------------------------ */

static inline int aw_parse_expr(struct aw_engine *e);
static inline int aw_parse_stmt(struct aw_engine *e);
static inline int aw_parse_block(struct aw_engine *e);
static inline int aw_eval(struct aw_engine *e, int node, struct aw_val *out);
static inline int aw_exec_stmt(struct aw_engine *e, int stmt);

static inline int aw_cur(struct aw_engine *e)
{
    return e->toks[e->pos].kind;
}

static inline void aw_advance(struct aw_engine *e)
{
    if (e->toks[e->pos].kind != T_EOF)
        e->pos++;
}

static inline void aw_skip_nl(struct aw_engine *e)
{
    while (aw_cur(e) == T_NL)
        aw_advance(e);
}

static inline void aw_skip_seps(struct aw_engine *e)
{
    while (aw_cur(e) == T_NL || aw_cur(e) == T_SEMI)
        aw_advance(e);
}

static inline int aw_expect(struct aw_engine *e, int kind, const char *what)
{
    if (aw_cur(e) != kind)
        return aw_errcpy(e, what);
    aw_advance(e);
    return 0;
}

static inline int aw_new_node(struct aw_engine *e, int kind)
{
    if (e->nnode >= AW_NODES)
        return aw_errcpy(e, "program too complex");
    struct aw_node *n = &e->nodes[e->nnode];
    n->kind = (unsigned char)kind;
    n->op = 0;
    n->a = n->b = n->c = n->next = -1;
    n->num = 0;
    n->text[0] = '\0';
    return e->nnode++;
}

static inline int aw_new_stmt(struct aw_engine *e, int kind)
{
    if (e->nstmt >= AW_STMTS)
        return aw_errcpy(e, "program too complex");
    struct aw_stmt *s = &e->stmts[e->nstmt];
    s->kind = (unsigned char)kind;
    s->a = s->b = s->c = s->d = s->next = -1;
    return e->nstmt++;
}

static inline int aw_starts_expr(int kind)
{
    return kind == T_NUM || kind == T_STR || kind == T_IDENT ||
           kind == T_REGEX || kind == T_DOLLAR || kind == T_LPAREN ||
           kind == T_NOT || kind == T_MINUS || kind == T_PLUS ||
           kind == T_INC || kind == T_DEC || kind == T_GETLINE;
}

static inline int aw_starts_concat(int kind)
{
    return kind == T_NUM || kind == T_STR || kind == T_IDENT ||
           kind == T_REGEX || kind == T_DOLLAR || kind == T_LPAREN;
}

static inline int aw_bin_node(struct aw_engine *e, int op, int a, int b)
{
    int n = aw_new_node(e, NK_BIN);
    if (n < 0)
        return -1;
    e->nodes[n].op = (unsigned char)op;
    e->nodes[n].a = a;
    e->nodes[n].b = b;
    return n;
}

static inline int aw_parse_or(struct aw_engine *e);
static inline int aw_parse_unary(struct aw_engine *e);

static inline int aw_parse_primary(struct aw_engine *e)
{
    int kind = aw_cur(e);

    if (kind == T_GETLINE) {
        aw_advance(e);
        int var = -1;
        if (aw_cur(e) == T_IDENT) {
            var = aw_new_node(e, NK_VAR);
            if (var < 0)
                return -1;
            aw_copy(e->nodes[var].text, AW_STR, e->toks[e->pos].text);
            aw_advance(e);
        }
        int file = -1;
        if (aw_cur(e) == T_LT) {
            aw_advance(e);
            file = aw_parse_unary(e);
            if (file < 0)
                return -1;
        }
        int n = aw_new_node(e, NK_GETLINE);
        if (n < 0)
            return -1;
        e->nodes[n].a = var;
        e->nodes[n].b = file;
        return n;
    }
    if (kind == T_NUM) {
        int n = aw_new_node(e, NK_NUM);
        if (n < 0)
            return -1;
        e->nodes[n].num = e->toks[e->pos].num;
        aw_advance(e);
        return n;
    }
    if (kind == T_STR) {
        int n = aw_new_node(e, NK_STR);
        if (n < 0)
            return -1;
        aw_copy(e->nodes[n].text, AW_STR, e->toks[e->pos].text);
        aw_advance(e);
        return n;
    }
    if (kind == T_REGEX) {
        int n = aw_new_node(e, NK_REGEX);
        if (n < 0)
            return -1;
        aw_copy(e->nodes[n].text, AW_STR, e->toks[e->pos].text);
        aw_advance(e);
        return n;
    }
    if (kind == T_IDENT) {
        char name[64];
        aw_copy(name, (int)sizeof name, e->toks[e->pos].text);
        aw_advance(e);
        if (aw_cur(e) == T_LPAREN) {
            aw_advance(e);
            int head = -1, tail = -1;
            if (aw_cur(e) != T_RPAREN) {
                for (;;) {
                    int ex = aw_parse_expr(e);
                    if (ex < 0)
                        return -1;
                    int ln = aw_new_node(e, NK_LIST);
                    if (ln < 0)
                        return -1;
                    e->nodes[ln].a = ex;
                    if (head < 0)
                        head = ln;
                    else
                        e->nodes[tail].next = ln;
                    tail = ln;
                    if (aw_cur(e) != T_COMMA)
                        break;
                    aw_advance(e);
                    aw_skip_nl(e);
                }
            }
            if (aw_expect(e, T_RPAREN, "expected ')' after arguments") < 0)
                return -1;
            int n = aw_new_node(e, NK_CALL);
            if (n < 0)
                return -1;
            aw_copy(e->nodes[n].text, AW_STR, name);
            e->nodes[n].a = head;
            return n;
        }
        if (aw_cur(e) == T_LBRACKET) {
            aw_advance(e);
            int idx = aw_parse_expr(e);
            if (idx < 0)
                return -1;
            if (aw_expect(e, T_RBRACKET, "expected ']'") < 0)
                return -1;
            int n = aw_new_node(e, NK_ARR);
            if (n < 0)
                return -1;
            aw_copy(e->nodes[n].text, AW_STR, name);
            e->nodes[n].b = idx;
            return n;
        }
        if (aw_streq(name, "length")) {
            int n = aw_new_node(e, NK_CALL);
            if (n < 0)
                return -1;
            aw_copy(e->nodes[n].text, AW_STR, name);
            e->nodes[n].a = -1;
            return n;
        }
        int n = aw_new_node(e, NK_VAR);
        if (n < 0)
            return -1;
        aw_copy(e->nodes[n].text, AW_STR, name);
        return n;
    }
    if (kind == T_DOLLAR) {
        aw_advance(e);
        int operand = aw_parse_primary(e);
        if (operand < 0)
            return -1;
        int n = aw_new_node(e, NK_FIELD);
        if (n < 0)
            return -1;
        e->nodes[n].a = operand;
        return n;
    }
    if (kind == T_LPAREN) {
        aw_advance(e);
        int saved_gt = e->print_no_gt;
        e->print_no_gt = 0;
        int ex = aw_parse_expr(e);
        e->print_no_gt = saved_gt;
        if (ex < 0)
            return -1;
        if (aw_expect(e, T_RPAREN, "expected ')'") < 0)
            return -1;
        return ex;
    }
    return aw_errcpy(e, "unexpected token in expression");
}

static inline int aw_parse_postfix(struct aw_engine *e)
{
    int p = aw_parse_primary(e);
    if (p < 0)
        return -1;
    while (aw_cur(e) == T_INC || aw_cur(e) == T_DEC) {
        int op = aw_cur(e);
        aw_advance(e);
        int n = aw_new_node(e, NK_POST);
        if (n < 0)
            return -1;
        e->nodes[n].op = (unsigned char)op;
        e->nodes[n].a = p;
        p = n;
    }
    return p;
}

static inline int aw_parse_unary(struct aw_engine *e)
{
    int kind = aw_cur(e);
    if (kind == T_NOT || kind == T_MINUS || kind == T_PLUS) {
        aw_advance(e);
        int operand = aw_parse_unary(e);
        if (operand < 0)
            return -1;
        int n = aw_new_node(e, NK_UN);
        if (n < 0)
            return -1;
        e->nodes[n].op = (unsigned char)kind;
        e->nodes[n].a = operand;
        return n;
    }
    if (kind == T_INC || kind == T_DEC) {
        aw_advance(e);
        int operand = aw_parse_unary(e);
        if (operand < 0)
            return -1;
        int n = aw_new_node(e, NK_PRE);
        if (n < 0)
            return -1;
        e->nodes[n].op = (unsigned char)kind;
        e->nodes[n].a = operand;
        return n;
    }
    return aw_parse_postfix(e);
}

static inline int aw_parse_pow(struct aw_engine *e)
{
    int left = aw_parse_unary(e);
    if (left < 0)
        return -1;
    if (aw_cur(e) == T_POW) {
        aw_advance(e);
        int right = aw_parse_pow(e);
        if (right < 0)
            return -1;
        return aw_bin_node(e, T_POW, left, right);
    }
    return left;
}

static inline int aw_parse_mul(struct aw_engine *e)
{
    int left = aw_parse_pow(e);
    if (left < 0)
        return -1;
    while (aw_cur(e) == T_STAR || aw_cur(e) == T_SLASH ||
           aw_cur(e) == T_PERCENT) {
        int op = aw_cur(e);
        aw_advance(e);
        int right = aw_parse_pow(e);
        if (right < 0)
            return -1;
        left = aw_bin_node(e, op, left, right);
        if (left < 0)
            return -1;
    }
    return left;
}

static inline int aw_parse_add(struct aw_engine *e)
{
    int left = aw_parse_mul(e);
    if (left < 0)
        return -1;
    while (aw_cur(e) == T_PLUS || aw_cur(e) == T_MINUS) {
        int op = aw_cur(e);
        aw_advance(e);
        int right = aw_parse_mul(e);
        if (right < 0)
            return -1;
        left = aw_bin_node(e, op, left, right);
        if (left < 0)
            return -1;
    }
    return left;
}

static inline int aw_parse_concat(struct aw_engine *e)
{
    int left = aw_parse_add(e);
    if (left < 0)
        return -1;
    while (aw_starts_concat(aw_cur(e))) {
        int right = aw_parse_add(e);
        if (right < 0)
            return -1;
        int n = aw_new_node(e, NK_CAT);
        if (n < 0)
            return -1;
        e->nodes[n].a = left;
        e->nodes[n].b = right;
        left = n;
    }
    return left;
}

static inline int aw_parse_compare(struct aw_engine *e)
{
    int left = aw_parse_concat(e);
    if (left < 0)
        return -1;
    for (;;) {
        int k = aw_cur(e);
        if (k == T_GT && e->print_no_gt)
            break;
        if (k == T_EQ || k == T_NE || k == T_LT || k == T_LE ||
            k == T_GT || k == T_GE || k == T_MATCH || k == T_NMATCH) {
            aw_advance(e);
            int right = aw_parse_concat(e);
            if (right < 0)
                return -1;
            left = aw_bin_node(e, k, left, right);
            if (left < 0)
                return -1;
            continue;
        }
        if (k == T_IN) {
            aw_advance(e);
            if (aw_cur(e) != T_IDENT)
                return aw_errcpy(e, "expected array name after in");
            int n = aw_new_node(e, NK_IN);
            if (n < 0)
                return -1;
            e->nodes[n].a = left;
            aw_copy(e->nodes[n].text, AW_STR, e->toks[e->pos].text);
            aw_advance(e);
            left = n;
            continue;
        }
        break;
    }
    return left;
}

static inline int aw_parse_and(struct aw_engine *e)
{
    int left = aw_parse_compare(e);
    if (left < 0)
        return -1;
    while (aw_cur(e) == T_AND) {
        aw_advance(e);
        int right = aw_parse_compare(e);
        if (right < 0)
            return -1;
        left = aw_bin_node(e, T_AND, left, right);
        if (left < 0)
            return -1;
    }
    return left;
}

static inline int aw_parse_or(struct aw_engine *e)
{
    int left = aw_parse_and(e);
    if (left < 0)
        return -1;
    while (aw_cur(e) == T_OR) {
        aw_advance(e);
        int right = aw_parse_and(e);
        if (right < 0)
            return -1;
        left = aw_bin_node(e, T_OR, left, right);
        if (left < 0)
            return -1;
    }
    return left;
}

static inline int aw_parse_ternary(struct aw_engine *e)
{
    int c = aw_parse_or(e);
    if (c < 0)
        return -1;
    if (aw_cur(e) == T_QUESTION) {
        aw_advance(e);
        int t = aw_parse_expr(e);
        if (t < 0)
            return -1;
        if (aw_expect(e, T_COLON, "expected ':' in ?:") < 0)
            return -1;
        int f = aw_parse_ternary(e);
        if (f < 0)
            return -1;
        int n = aw_new_node(e, NK_TERN);
        if (n < 0)
            return -1;
        e->nodes[n].a = c;
        e->nodes[n].b = t;
        e->nodes[n].c = f;
        return n;
    }
    return c;
}

static inline int aw_is_assign_op(int k)
{
    return k == T_ASSIGN || k == T_PLUSEQ || k == T_MINUSEQ ||
           k == T_STAREQ || k == T_SLASHEQ || k == T_MODEQ;
}

static inline int aw_parse_expr(struct aw_engine *e)
{
    int left = aw_parse_ternary(e);
    if (left < 0)
        return -1;
    while (aw_cur(e) == T_PIPE) {
        aw_advance(e);
        if (aw_cur(e) != T_GETLINE)
            return aw_errcpy(e, "expected getline after |");
        aw_advance(e);
        int pvar = -1;
        if (aw_cur(e) == T_IDENT) {
            pvar = aw_new_node(e, NK_VAR);
            if (pvar < 0)
                return -1;
            aw_copy(e->nodes[pvar].text, AW_STR, e->toks[e->pos].text);
            aw_advance(e);
        }
        int pn = aw_new_node(e, NK_GETLINE);
        if (pn < 0)
            return -1;
        e->nodes[pn].a = pvar;
        e->nodes[pn].b = -1;
        e->nodes[pn].c = left;
        left = pn;
    }
    if (aw_is_assign_op(aw_cur(e))) {
        int op = aw_cur(e);
        aw_advance(e);
        int right = aw_parse_expr(e);
        if (right < 0)
            return -1;
        int n = aw_new_node(e, NK_ASSIGN);
        if (n < 0)
            return -1;
        e->nodes[n].op = (unsigned char)op;
        e->nodes[n].a = left;
        e->nodes[n].b = right;
        return n;
    }
    return left;
}

static inline int aw_parse_arglist(struct aw_engine *e)
{
    int head = -1, tail = -1;
    if (!aw_starts_expr(aw_cur(e)))
        return -1;
    for (;;) {
        int ex = aw_parse_expr(e);
        if (ex < 0)
            return -1;
        int ln = aw_new_node(e, NK_LIST);
        if (ln < 0)
            return -1;
        e->nodes[ln].a = ex;
        if (head < 0)
            head = ln;
        else
            e->nodes[tail].next = ln;
        tail = ln;
        if (aw_cur(e) != T_COMMA)
            break;
        aw_advance(e);
        aw_skip_nl(e);
    }
    return head;
}

/* Parse `( expr, expr, ... )` for print/printf, only if the closing ')' ends
 * the statement.  Returns 1 when accepted, 0 when the caller must reparse as
 * a normal expression list (e.g. `print (1+2)*3`). */
static inline int aw_try_paren_args(struct aw_engine *e, int *args_out)
{
    int save = e->pos;
    int save_nnode = e->nnode;
    int save_gt = e->print_no_gt;

    aw_advance(e);               /* '(' */
    aw_skip_nl(e);
    int head = -1, tail = -1;
    if (aw_cur(e) != T_RPAREN) {
        for (;;) {
            e->print_no_gt = 0;
            int ex = aw_parse_expr(e);
            e->print_no_gt = save_gt;
            if (ex < 0) {
                e->pos = save;
                e->nnode = save_nnode;
                e->err[0] = '\0';
                e->print_no_gt = save_gt;
                return 0;
            }
            int ln = aw_new_node(e, NK_LIST);
            if (ln < 0) {
                e->pos = save;
                e->nnode = save_nnode;
                e->err[0] = '\0';
                e->print_no_gt = save_gt;
                return 0;
            }
            e->nodes[ln].a = ex;
            if (head < 0)
                head = ln;
            else
                e->nodes[tail].next = ln;
            tail = ln;
            aw_skip_nl(e);
            if (aw_cur(e) != T_COMMA)
                break;
            aw_advance(e);
            aw_skip_nl(e);
        }
    }
    if (aw_cur(e) != T_RPAREN) {
        e->pos = save;
        e->nnode = save_nnode;
        e->err[0] = '\0';
        e->print_no_gt = save_gt;
        return 0;
    }
    aw_advance(e);
    int after = aw_cur(e);
    if (after != T_NL && after != T_SEMI && after != T_RBRACE &&
        after != T_EOF && after != T_ELSE) {
        e->pos = save;
        e->nnode = save_nnode;
        e->err[0] = '\0';
        e->print_no_gt = save_gt;
        return 0;
    }
    e->print_no_gt = save_gt;
    *args_out = head;
    return 1;
}

/* Skip newlines (and an optional ';') only when `else` follows. */
static inline void aw_skip_nl_before_else(struct aw_engine *e)
{
    int save = e->pos;
    while (aw_cur(e) == T_NL || aw_cur(e) == T_SEMI)
        aw_advance(e);
    if (aw_cur(e) != T_ELSE)
        e->pos = save;
}

static inline int aw_parse_stmt(struct aw_engine *e)
{
    int kind = aw_cur(e);

    if (kind == T_LBRACE)
        return aw_parse_block(e);

    if (kind == T_IF) {
        aw_advance(e);
        if (aw_expect(e, T_LPAREN, "expected '(' after if") < 0)
            return -1;
        int cond = aw_parse_expr(e);
        if (cond < 0)
            return -1;
        if (aw_expect(e, T_RPAREN, "expected ')' after if condition") < 0)
            return -1;
        aw_skip_nl(e);
        int then_s = aw_parse_stmt(e);
        if (then_s < 0)
            return -1;
        int else_s = -1;
        aw_skip_nl_before_else(e);
        if (aw_cur(e) == T_ELSE) {
            aw_advance(e);
            aw_skip_nl(e);
            else_s = aw_parse_stmt(e);
            if (else_s < 0)
                return -1;
        }
        int s = aw_new_stmt(e, SK_IF);
        if (s < 0)
            return -1;
        e->stmts[s].a = cond;
        e->stmts[s].b = then_s;
        e->stmts[s].c = else_s;
        return s;
    }

    if (kind == T_WHILE) {
        aw_advance(e);
        if (aw_expect(e, T_LPAREN, "expected '(' after while") < 0)
            return -1;
        int cond = aw_parse_expr(e);
        if (cond < 0)
            return -1;
        if (aw_expect(e, T_RPAREN, "expected ')' after while condition") < 0)
            return -1;
        aw_skip_nl(e);
        int body = aw_parse_stmt(e);
        if (body < 0)
            return -1;
        int s = aw_new_stmt(e, SK_WHILE);
        if (s < 0)
            return -1;
        e->stmts[s].a = cond;
        e->stmts[s].b = body;
        return s;
    }

    if (kind == T_DO) {
        aw_advance(e);
        aw_skip_nl(e);
        int body = aw_parse_stmt(e);
        if (body < 0)
            return -1;
        aw_skip_nl(e);
        if (aw_expect(e, T_WHILE, "expected 'while' after do body") < 0)
            return -1;
        if (aw_expect(e, T_LPAREN, "expected '(' after while") < 0)
            return -1;
        int cond = aw_parse_expr(e);
        if (cond < 0)
            return -1;
        if (aw_expect(e, T_RPAREN, "expected ')' after do while condition") < 0)
            return -1;
        int s = aw_new_stmt(e, SK_DO_WHILE);
        if (s < 0)
            return -1;
        e->stmts[s].a = cond;
        e->stmts[s].b = body;
        return s;
    }

    if (kind == T_FOR) {
        aw_advance(e);
        if (aw_expect(e, T_LPAREN, "expected '(' after for") < 0)
            return -1;
        /* for (name in array) body */
        if (aw_cur(e) == T_IDENT &&
            e->toks[e->pos + 1].kind == T_IN) {
            int vnode = aw_new_node(e, NK_VAR);
            if (vnode < 0)
                return -1;
            aw_copy(e->nodes[vnode].text, AW_STR, e->toks[e->pos].text);
            aw_advance(e);
            aw_advance(e);       /* in */
            if (aw_cur(e) != T_IDENT)
                return aw_errcpy(e, "expected array name in for-in");
            int anode = aw_new_node(e, NK_VAR);
            if (anode < 0)
                return -1;
            aw_copy(e->nodes[anode].text, AW_STR, e->toks[e->pos].text);
            aw_advance(e);
            if (aw_expect(e, T_RPAREN, "expected ')' after for-in") < 0)
                return -1;
            aw_skip_nl(e);
            int body = aw_parse_stmt(e);
            if (body < 0)
                return -1;
            int s = aw_new_stmt(e, SK_FORIN);
            if (s < 0)
                return -1;
            e->stmts[s].a = vnode;
            e->stmts[s].b = anode;
            e->stmts[s].c = body;
            return s;
        }
        int init = -1, cond = -1, incr = -1;
        if (aw_cur(e) != T_SEMI) {
            init = aw_parse_expr(e);
            if (init < 0)
                return -1;
        }
        if (aw_expect(e, T_SEMI, "expected ';' in for") < 0)
            return -1;
        if (aw_cur(e) != T_SEMI) {
            cond = aw_parse_expr(e);
            if (cond < 0)
                return -1;
        }
        if (aw_expect(e, T_SEMI, "expected ';' in for") < 0)
            return -1;
        if (aw_cur(e) != T_RPAREN) {
            incr = aw_parse_expr(e);
            if (incr < 0)
                return -1;
        }
        if (aw_expect(e, T_RPAREN, "expected ')' after for") < 0)
            return -1;
        aw_skip_nl(e);
        int body = aw_parse_stmt(e);
        if (body < 0)
            return -1;
        int s = aw_new_stmt(e, SK_FOR);
        if (s < 0)
            return -1;
        e->stmts[s].a = init;
        e->stmts[s].b = cond;
        e->stmts[s].c = incr;
        e->stmts[s].d = body;
        return s;
    }

    if (kind == T_BREAK || kind == T_CONTINUE || kind == T_NEXT) {
        aw_advance(e);
        int s = aw_new_stmt(e, kind == T_BREAK ? SK_BREAK :
                            kind == T_CONTINUE ? SK_CONTINUE : SK_NEXT);
        return s;
    }

    if (kind == T_RETURN) {
        if (!e->parsing_func)
            return aw_errcpy(e, "return outside function");
        aw_advance(e);
        int ex = -1;
        if (aw_starts_expr(aw_cur(e))) {
            ex = aw_parse_expr(e);
            if (ex < 0)
                return -1;
        }
        int s = aw_new_stmt(e, SK_RETURN);
        if (s < 0)
            return -1;
        e->stmts[s].a = ex;
        return s;
    }

    if (kind == T_EXIT) {
        aw_advance(e);
        int code = -1;
        if (aw_starts_expr(aw_cur(e))) {
            code = aw_parse_expr(e);
            if (code < 0)
                return -1;
        }
        int s = aw_new_stmt(e, SK_EXIT);
        if (s < 0)
            return -1;
        e->stmts[s].a = code;
        return s;
    }

    if (kind == T_PRINT || kind == T_PRINTF) {
        aw_advance(e);
        int args = -1;
        int accepted = 0;
        int saved_gt = e->print_no_gt;
        if (aw_cur(e) == T_LPAREN) {
            e->print_no_gt = 1;
            accepted = aw_try_paren_args(e, &args);
            e->print_no_gt = saved_gt;
        }
        if (!accepted) {
            if (aw_cur(e) == T_NL || aw_cur(e) == T_SEMI ||
                aw_cur(e) == T_RBRACE || aw_cur(e) == T_EOF ||
                aw_cur(e) == T_GT)
                args = -1;
            else {
                e->print_no_gt = 1;
                args = aw_parse_arglist(e);
                e->print_no_gt = saved_gt;
                if (args < 0)
                    return -1;
            }
        }
        int target = -1, append = 0;
        if (aw_cur(e) == T_GT) {
            aw_advance(e);
            if (aw_cur(e) == T_GT) {
                append = 1;
                aw_advance(e);
            }
            e->print_no_gt = 0;
            target = aw_parse_expr(e);
            e->print_no_gt = saved_gt;
            if (target < 0)
                return -1;
        }
        int s = aw_new_stmt(e, kind == T_PRINT ? SK_PRINT : SK_PRINTF);
        if (s < 0)
            return -1;
        e->stmts[s].a = args;
        e->stmts[s].b = target;
        e->stmts[s].c = append;
        return s;
    }

    if (kind == T_DELETE) {
        aw_advance(e);
        if (aw_cur(e) != T_IDENT)
            return aw_errcpy(e, "expected array name after delete");
        int vnode = aw_new_node(e, NK_VAR);
        if (vnode < 0)
            return -1;
        aw_copy(e->nodes[vnode].text, AW_STR, e->toks[e->pos].text);
        aw_advance(e);
        int idx = -1;
        if (aw_cur(e) == T_LBRACKET) {
            aw_advance(e);
            idx = aw_parse_expr(e);
            if (idx < 0)
                return -1;
            if (aw_expect(e, T_RBRACKET, "expected ']'") < 0)
                return -1;
        }
        int s = aw_new_stmt(e, SK_DELETE);
        if (s < 0)
            return -1;
        e->stmts[s].a = vnode;
        e->stmts[s].b = idx;
        return s;
    }

    {
        int ex = aw_parse_expr(e);
        if (ex < 0)
            return -1;
        int s = aw_new_stmt(e, SK_EXPR);
        if (s < 0)
            return -1;
        e->stmts[s].a = ex;
        return s;
    }
}

static inline int aw_parse_block(struct aw_engine *e)
{
    if (aw_expect(e, T_LBRACE, "expected '{'") < 0)
        return -1;
    int head = -1, tail = -1;
    for (;;) {
        aw_skip_seps(e);
        if (aw_cur(e) == T_RBRACE) {
            aw_advance(e);
            break;
        }
        if (aw_cur(e) == T_EOF)
            return aw_errcpy(e, "missing '}'");
        int si = aw_parse_stmt(e);
        if (si < 0)
            return -1;
        if (head < 0)
            head = si;
        else
            e->stmts[tail].next = si;
        tail = si;
    }
    int b = aw_new_stmt(e, SK_BLOCK);
    if (b < 0)
        return -1;
    e->stmts[b].a = head;
    return b;
}

static inline int aw_parse_rules(struct aw_engine *e)
{
    for (;;) {
        aw_skip_seps(e);
        if (aw_cur(e) == T_EOF)
            break;
        if (aw_cur(e) == T_FUNCTION) {
            aw_advance(e);
            if (aw_cur(e) != T_IDENT)
                return aw_errcpy(e, "expected function name");
            char fname[AW_FNAME];
            aw_copy(fname, (int)sizeof fname, e->toks[e->pos].text);
            aw_advance(e);
            if (aw_expect(e, T_LPAREN, "expected '(' after function name") < 0)
                return -1;
            struct aw_func *nf = NULL;
            for (int fi = 0; fi < AW_FUNCS; fi++) {
                if (!e->funcs[fi].used) {
                    nf = &e->funcs[fi];
                    break;
                }
            }
            if (nf == NULL)
                return aw_errcpy(e, "too many functions");
            nf->used = 1;
            aw_copy(nf->name, AW_FNAME, fname);
            nf->nparams = 0;
            nf->body = -1;
            while (aw_cur(e) != T_RPAREN) {
                if (aw_cur(e) != T_IDENT)
                    return aw_errcpy(e, "expected parameter name");
                if (nf->nparams >= AW_PARAMS)
                    return aw_errcpy(e, "too many function parameters");
                aw_copy(nf->params[nf->nparams], 32, e->toks[e->pos].text);
                nf->nparams++;
                aw_advance(e);
                if (aw_cur(e) == T_COMMA) {
                    aw_advance(e);
                    continue;
                }
                if (aw_cur(e) != T_RPAREN)
                    return aw_errcpy(e, "expected ',' or ')' in parameter list");
            }
            aw_advance(e);
            aw_skip_nl(e);
            e->parsing_func = 1;
            nf->body = aw_parse_block(e);
            e->parsing_func = 0;
            if (nf->body < 0)
                return -1;
            continue;
        }
        if (e->nrules >= AW_RULES)
            return aw_errcpy(e, "too many rules");
        int kind = RK_NORMAL, pat = -1, action = -1;
        if (aw_cur(e) == T_BEGIN || aw_cur(e) == T_END) {
            kind = aw_cur(e) == T_BEGIN ? RK_BEGIN : RK_END;
            aw_advance(e);
            aw_skip_nl(e);
            action = aw_parse_block(e);
            if (action < 0)
                return -1;
        } else if (aw_cur(e) == T_LBRACE) {
            action = aw_parse_block(e);
            if (action < 0)
                return -1;
        } else {
            pat = aw_parse_expr(e);
            if (pat < 0)
                return -1;
            int pat2 = -1;
            if (aw_cur(e) == T_COMMA) {
                aw_advance(e);
                aw_skip_nl(e);
                pat2 = aw_parse_expr(e);
                if (pat2 < 0)
                    return -1;
            }
            if (aw_cur(e) == T_LBRACE) {
                action = aw_parse_block(e);
                if (action < 0)
                    return -1;
            }
            struct aw_rule *rr = &e->rules[e->nrules++];
            rr->kind = (unsigned char)kind;
            rr->pat = pat;
            rr->pat2 = pat2;
            rr->action = action;
            rr->in_range = 0;
            int kk = aw_cur(e);
            if (action < 0 && kk != T_NL && kk != T_SEMI && kk != T_EOF)
                return aw_errcpy(e, "unexpected token after rule");
            continue;
        }
        struct aw_rule *r = &e->rules[e->nrules++];
        r->kind = (unsigned char)kind;
        r->pat = pat;
        r->pat2 = -1;
        r->action = action;
        r->in_range = 0;
        int k = aw_cur(e);
        /* A pattern with no action must end at a separator; a rule with an
         * action ends at its closing '}', so the next rule may start at
         * once (BEGIN{...}{...}END{...} on one line). */
        if (action < 0 && k != T_NL && k != T_SEMI && k != T_EOF)
            return aw_errcpy(e, "unexpected token after rule");
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* expression evaluation                                              */
/* ------------------------------------------------------------------ */

static inline int aw_lvalue_get(struct aw_engine *e, int node,
                                struct aw_val *out)
{
    struct aw_node *n = &e->nodes[node];
    if (n->kind == NK_VAR) {
        aw_val_set(out, aw_var_get(e, n->text));
        return 0;
    }
    if (n->kind == NK_FIELD) {
        struct aw_val idx;
        if (aw_eval(e, n->a, &idx) < 0)
            return -1;
        aw_get_field(e, aw_num_prefix(idx.s), out);
        return 0;
    }
    if (n->kind == NK_ARR) {
        struct aw_val key;
        if (aw_eval(e, n->b, &key) < 0)
            return -1;
        aw_val_set(out, aw_arr_get(e, n->text, key.s));
        return 0;
    }
    return aw_errcpy(e, "invalid assignment target");
}

static inline int aw_lvalue_set(struct aw_engine *e, int node,
                                const char *val)
{
    struct aw_node *n = &e->nodes[node];
    if (n->kind == NK_VAR) {
        aw_set_var(e, n->text, val);
        return 0;
    }
    if (n->kind == NK_FIELD) {
        struct aw_val idx;
        if (aw_eval(e, n->a, &idx) < 0)
            return -1;
        return aw_set_field(e, aw_num_prefix(idx.s), val);
    }
    if (n->kind == NK_ARR) {
        struct aw_val key;
        if (aw_eval(e, n->b, &key) < 0)
            return -1;
        aw_arr_set(e, n->text, key.s, val);
        return 0;
    }
    return aw_errcpy(e, "invalid assignment target");
}

static inline int aw_arg_node(struct aw_engine *e, int list, int idx)
{
    int k = 0;
    while (list >= 0) {
        struct aw_node *ln = &e->nodes[list];
        if (k == idx)
            return ln->a;
        list = ln->next;
        k++;
    }
    return -1;
}

static inline int aw_arg_get(struct aw_engine *e, int list, int idx,
                             struct aw_val *out)
{
    int en = aw_arg_node(e, list, idx);
    if (en < 0) {
        out->s[0] = '\0';
        return 0;
    }
    return aw_eval(e, en, out);
}

/* Like aw_arg_get, but a regex literal keeps its pattern text instead of
 * evaluating to 1/0 (sub, gsub and match expect a pattern). */
static inline int aw_arg_regex(struct aw_engine *e, int list, int idx,
                               struct aw_val *out)
{
    int en = aw_arg_node(e, list, idx);
    if (en < 0) {
        out->s[0] = '\0';
        return 0;
    }
    if (e->nodes[en].kind == NK_REGEX) {
        aw_val_set(out, e->nodes[en].text);
        return 0;
    }
    return aw_eval(e, en, out);
}

static inline int aw_buf_put(char *out, int cap, int *len, char c)
{
    if (*len < cap - 1) {
        out[(*len)++] = c;
        return 1;
    }
    return 0;
}

static inline int aw_buf_puts(char *out, int cap, int *len, const char *s,
                              int n)
{
    for (int i = 0; i < n; i++)
        aw_buf_put(out, cap, len, s[i]);
    return 0;
}

static inline void aw_uint_str(char *out, unsigned long v, int base,
                               int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[24];
    int n = 0, o = 0;

    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < 24) {
        tmp[n++] = digits[v % (unsigned long)base];
        v /= (unsigned long)base;
    }
    while (n > 0)
        out[o++] = tmp[--n];
    out[o] = '\0';
}

static inline int aw_format(struct aw_engine *e, const char *fmt, int args,
                            char *out, int cap)
{
    int o = 0;
    int cur = args;

    for (int i = 0; fmt[i] != '\0'; i++) {
        if (fmt[i] != '%') {
            aw_buf_put(out, cap, &o, fmt[i]);
            continue;
        }
        i++;
        if (fmt[i] == '%') {
            aw_buf_put(out, cap, &o, '%');
            continue;
        }
        int left = 0, zero = 0, plus = 0;
        while (fmt[i] == '-' || fmt[i] == '0' || fmt[i] == '+' ||
               fmt[i] == ' ') {
            if (fmt[i] == '-') left = 1;
            else if (fmt[i] == '0') zero = 1;
            else if (fmt[i] == '+') plus = 1;
            i++;
        }
        int width = 0;
        while (fmt[i] >= '0' && fmt[i] <= '9') {
            width = width * 10 + (fmt[i] - '0');
            i++;
        }
        int prec = -1;
        if (fmt[i] == '.') {
            i++;
            prec = 0;
            while (fmt[i] >= '0' && fmt[i] <= '9') {
                prec = prec * 10 + (fmt[i] - '0');
                i++;
            }
        }
        char conv = fmt[i];
        if (conv == '\0')
            break;
        struct aw_val v;
        if (cur >= 0) {
            int en = aw_arg_node(e, cur, 0);
            cur = e->nodes[cur].next;
            if (en >= 0) {
                if (aw_eval(e, en, &v) < 0)
                    return -1;
            } else {
                v.s[0] = '\0';
            }
        } else {
            v.s[0] = '\0';
        }
        char piece[AW_STR + 32];
        int plen = 0;
        if (conv == 's') {
            int n = aw_len(v.s);
            if (prec >= 0 && prec < n)
                n = prec;
            for (int k = 0; k < n; k++)
                piece[plen++] = v.s[k];
        } else if (conv == 'c') {
            long cnum;
            unsigned char ch;
            if (aw_is_num(v.s, &cnum))
                ch = (unsigned char)(cnum & 0xFF);
            else
                ch = (unsigned char)v.s[0];
            piece[plen++] = (char)ch;
        } else if (conv == 'd' || conv == 'i' || conv == 'u' ||
                   conv == 'x' || conv == 'X' || conv == 'o') {
            long num = aw_num_prefix(v.s);
            char digits[40];
            unsigned long mag;
            int neg = num < 0;
            if (neg)
                mag = 0UL - (unsigned long)num;
            else
                mag = (unsigned long)num;
            if (conv == 'x' || conv == 'X')
                aw_uint_str(digits, mag, 16, conv == 'X');
            else if (conv == 'o')
                aw_uint_str(digits, mag, 8, 0);
            else
                aw_uint_str(digits, mag, 10, 0);
            if (conv == 'd' || conv == 'i') {
                if (neg)
                    piece[plen++] = '-';
                else if (plus)
                    piece[plen++] = '+';
            }
            int dlen = aw_len(digits);
            while (prec > dlen) {
                piece[plen++] = '0';
                dlen++;
            }
            for (int k = 0; digits[k] != '\0'; k++)
                piece[plen++] = digits[k];
        } else {
            return aw_errcpy(e, "unsupported printf conversion");
        }
        if (width > plen) {
            int padn = width - plen;
            char padc = (zero && !left) ? '0' : ' ';
            if (left) {
                aw_buf_puts(out, cap, &o, piece, plen);
                for (int k = 0; k < padn; k++)
                    aw_buf_put(out, cap, &o, ' ');
            } else if (padc == '0' && plen > 0 &&
                       (piece[0] == '-' || piece[0] == '+')) {
                aw_buf_put(out, cap, &o, piece[0]);
                for (int k = 0; k < padn; k++)
                    aw_buf_put(out, cap, &o, '0');
                aw_buf_puts(out, cap, &o, piece + 1, plen - 1);
            } else {
                for (int k = 0; k < padn; k++)
                    aw_buf_put(out, cap, &o, padc);
                aw_buf_puts(out, cap, &o, piece, plen);
            }
        } else {
            aw_buf_puts(out, cap, &o, piece, plen);
        }
    }
    out[o] = '\0';
    return o;
}

/* Build the replacement loop shared by sub() and gsub(). */
static inline int aw_do_sub(const char *input, const char *ere,
                            const char *repl, int global, char *out, int cap)
{
    char bre[UR_PAT_MAX * 2];
    int len = aw_len(input);
    int pos = 0, from = 0, o = 0, count = 0;

    ur_ere_to_bre(ere, bre, (int)sizeof bre);
    while (from <= len) {
        int ms = 0, me = 0;
        int caps[10][2];
        if (!ur_bre_search_cap(input, bre, 0, from, &ms, &me, caps))
            break;
        while (pos < ms)
            aw_buf_put(out, cap, &o, input[pos++]);
        for (int r = 0; repl[r] != '\0'; ) {
            if (repl[r] == '&') {
                for (int k = ms; k < me; k++)
                    aw_buf_put(out, cap, &o, input[k]);
                r++;
            } else if (repl[r] == '\\' && repl[r + 1] >= '1' &&
                       repl[r + 1] <= '9') {
                int g = repl[r + 1] - '0';
                if (caps[g][0] >= 0 && caps[g][1] >= caps[g][0]) {
                    for (int k = caps[g][0]; k < caps[g][1]; k++)
                        aw_buf_put(out, cap, &o, input[k]);
                }
                r += 2;
            } else if (repl[r] == '\\' && repl[r + 1] != '\0') {
                aw_buf_put(out, cap, &o, repl[r + 1]);
                r += 2;
            } else {
                aw_buf_put(out, cap, &o, repl[r++]);
            }
        }
        count++;
        pos = me;
        if (!global)
            break;
        if (me == ms) {
            if (pos < len) {
                int cl = 1;
                if (ur_get_utf8()) {
                    int cp;
                    cl = lu_decode(input + pos, &cp);
                    if (pos + cl > len)
                        cl = len - pos;
                }
                for (int k = 0; k < cl; k++)
                    aw_buf_put(out, cap, &o, input[pos++]);
            } else {
                pos++;
            }
            from = pos;
        } else {
            from = me;
        }
    }
    while (pos < len)
        aw_buf_put(out, cap, &o, input[pos++]);
    out[o] = '\0';
    return count;
}

static inline int aw_eval_call(struct aw_engine *e, struct aw_node *n,
                               struct aw_val *out)
{
    const char *fn = n->text;
    int args = n->a;

    if (aw_streq(fn, "system")) {
        struct aw_val cv;
        if (aw_arg_get(e, args, 0, &cv) < 0)
            return -1;
        void *sctx = e->system_ctx != NULL ? e->system_ctx : e->getline_ctx;
        int sr = e->system_fn != NULL ? e->system_fn(sctx, cv.s) : -1;
        aw_long_str(out->s, sr);
        return 0;
    }
            if (aw_streq(fn, "length")) {
        struct aw_val v;
        int an = aw_arg_node(e, args, 0);
        if (an < 0) {
            aw_val_set(&v, e->rec);
        } else if (e->nodes[an].kind == NK_VAR) {
            struct aw_arr *ar = aw_arr_find(e, e->nodes[an].text, 0);
            if (ar != NULL) {
                int n = 0;
                for (int k = 0; k < AW_ARR_MAX; k++)
                    if (ar->items[k].used)
                        n++;
                aw_long_str(out->s, n);
                return 0;
            }
            if (aw_arg_get(e, args, 0, &v) < 0)
                return -1;
        } else if (aw_arg_get(e, args, 0, &v) < 0) {
            return -1;
        }
        aw_long_str(out->s, aw_cp_count(v.s, e->utf8));
        return 0;
    }
    if (aw_streq(fn, "substr")) {
        struct aw_val s, mv, nv;
        if (aw_arg_get(e, args, 0, &s) < 0 ||
            aw_arg_get(e, args, 1, &mv) < 0)
            return -1;
        long m = aw_num_prefix(mv.s);
        int len = aw_len(s.s);
        int start = aw_byte_of_char(s.s, m < 1 ? 0 : (int)m - 1, e->utf8);
        if (start > len)
            start = len;
        int nbytes = len - start;
        if (aw_arg_node(e, args, 2) >= 0) {
            if (aw_arg_get(e, args, 2, &nv) < 0)
                return -1;
            long want = aw_num_prefix(nv.s);
            if (want < 0)
                want = 0;
            int wb = aw_byte_of_char(s.s + start, (int)want, e->utf8);
            if (wb < nbytes)
                nbytes = wb;
        }
        aw_val_set_n(out, s.s + start, nbytes);
        return 0;
    }
    if (aw_streq(fn, "index")) {
        struct aw_val s, t;
        if (aw_arg_get(e, args, 0, &s) < 0 ||
            aw_arg_get(e, args, 1, &t) < 0)
            return -1;
        int sl = aw_len(s.s), tl = aw_len(t.s);
        int found = 0;
        if (tl == 0) {
            found = 1;
        } else if (e->utf8) {
            /* character positions, matches only on code point boundaries */
            const char *p = s.s;
            int chars = 0;
            while (*p != '\0') {
                int ok = 1;
                for (int k = 0; k < tl; k++) {
                    if (p[k] != t.s[k]) {
                        ok = 0;
                        break;
                    }
                }
                if (ok) {
                    found = chars + 1;
                    break;
                }
                int cp;
                p += lu_decode(p, &cp);
                chars++;
            }
        } else {
            for (int i = 0; i + tl <= sl; i++) {
                int ok = 1;
                for (int k = 0; k < tl; k++)
                    if (s.s[i + k] != t.s[k]) {
                        ok = 0;
                        break;
                    }
                if (ok) {
                    found = i + 1;
                    break;
                }
            }
        }
        aw_long_str(out->s, found);
        return 0;
    }
    if (aw_streq(fn, "tolower") || aw_streq(fn, "toupper")) {
        struct aw_val s;
        if (aw_arg_get(e, args, 0, &s) < 0)
            return -1;
        int lower = aw_streq(fn, "tolower");
        if (e->utf8) {
            char buf[AW_STR];
            int o = 0;
            const char *p = s.s;
            while (*p != '\0' && o < AW_STR - 4) {
                int cp;
                p += lu_decode(p, &cp);
                int v = lower ? lu_cp_to_lower(cp) : lu_cp_to_upper(cp);
                char enc[4];
                int el = lu_encode(v, enc);
                for (int k = 0; k < el && o < AW_STR - 1; k++)
                    buf[o++] = enc[k];
            }
            buf[o] = '\0';
            aw_val_set(out, buf);
            return 0;
        }
        aw_val_set(out, s.s);
        for (int i = 0; out->s[i] != '\0'; i++) {
            char c = out->s[i];
            if (lower && c >= 'A' && c <= 'Z')
                out->s[i] = (char)(c - 'A' + 'a');
            else if (!lower && c >= 'a' && c <= 'z')
                out->s[i] = (char)(c - 'a' + 'A');
        }
        return 0;
    }
    if (aw_streq(fn, "int")) {
        struct aw_val s;
        if (aw_arg_get(e, args, 0, &s) < 0)
            return -1;
        aw_long_str(out->s, aw_num_prefix(s.s));
        return 0;
    }
    if (aw_streq(fn, "split")) {
        struct aw_val s, fsv;
        if (aw_arg_get(e, args, 0, &s) < 0)
            return -1;
        int arrnode = aw_arg_node(e, args, 1);
        if (arrnode < 0 || e->nodes[arrnode].kind != NK_VAR)
            return aw_errcpy(e, "split: second argument must be an array");
        const char *fs = aw_var_get(e, "FS");
        if (aw_arg_node(e, args, 2) >= 0) {
            if (aw_arg_get(e, args, 2, &fsv) < 0)
                return -1;
            fs = fsv.s;
        }
        int count = aw_split_into(e, e->nodes[arrnode].text, s.s, fs);
        aw_long_str(out->s, count);
        return 0;
    }
    if (aw_streq(fn, "sub") || aw_streq(fn, "gsub")) {
        struct aw_val rev, rplv, old;
        if (aw_arg_regex(e, args, 0, &rev) < 0 ||
            aw_arg_get(e, args, 1, &rplv) < 0)
            return -1;
        int target = aw_arg_node(e, args, 2);
        if (target >= 0) {
            if (aw_lvalue_get(e, target, &old) < 0)
                return -1;
        } else {
            aw_val_set(&old, e->rec);
        }
        char buf[AW_LINE];
        int count = aw_do_sub(old.s, rev.s, rplv.s,
                              aw_streq(fn, "gsub"), buf, (int)sizeof buf);
        if (target >= 0) {
            if (aw_lvalue_set(e, target, buf) < 0)
                return -1;
        } else if (aw_set_field(e, 0, buf) < 0) {
            return -1;
        }
        aw_long_str(out->s, count);
        return 0;
    }
    if (aw_streq(fn, "match")) {
        struct aw_val s, rev;
        if (aw_arg_get(e, args, 0, &s) < 0 ||
            aw_arg_regex(e, args, 1, &rev) < 0)
            return -1;
        int ms = 0, me = 0;
        if (aw_regex_search(s.s, rev.s, 0, &ms, &me, NULL)) {
            int rs = ms + 1, rl = me - ms;
            if (e->utf8) {
                rs = aw_char_prefix(s.s, ms) + 1;
                rl = aw_char_prefix(s.s, me) - (rs - 1);
            }
            aw_var_set_num_raw(e, "RSTART", rs);
            aw_var_set_num_raw(e, "RLENGTH", rl);
            aw_long_str(out->s, rs);
        } else {
            aw_var_set_num_raw(e, "RSTART", 0);
            aw_var_set_num_raw(e, "RLENGTH", -1);
            out->s[0] = '0';
            out->s[1] = '\0';
        }
        return 0;
    }
    if (aw_streq(fn, "sprintf")) {
        struct aw_val fmt;
        if (aw_arg_get(e, args, 0, &fmt) < 0)
            return -1;
        int rest = args >= 0 ? e->nodes[args].next : -1;
        char buf[AW_LINE];
        if (aw_format(e, fmt.s, rest, buf, (int)sizeof buf) < 0)
            return -1;
        aw_val_set(out, buf);
        return 0;
    }
    if (aw_streq(fn, "close")) {
        struct aw_val fv;
        if (aw_arg_get(e, args, 0, &fv) < 0)
            return -1;
        int r = e->close_fn ? e->close_fn(e->getline_ctx, fv.s) : 0;
        aw_long_str(out->s, r);
        return 0;
    }
    for (int fi = 0; fi < AW_FUNCS; fi++) {
        struct aw_func *f = &e->funcs[fi];
        if (!f->used || !aw_streq(f->name, fn))
            continue;
        if (e->call_depth >= AW_CALL_DEPTH)
            return aw_errcpy(e, "function recursion too deep");
        int d = e->call_depth;
        /* Evaluate arguments in the caller's environment before binding. */
        for (int i = 0; i < f->nparams; i++) {
            struct aw_val av;
            if (aw_arg_get(e, args, i, &av) < 0)
                return -1;
            aw_copy(e->call_args[d][i], AW_STR, av.s);
        }
        /* Save the caller's variables that have the parameter names. */
        for (int i = 0; i < f->nparams; i++) {
            struct aw_var *old = aw_var_find(e, f->params[i]);
            e->call_used[d][i] = old != NULL ? 1 : 0;
            if (old != NULL)
                aw_copy(e->call_saved[d][i], AW_STR, old->val);
            else
                e->call_saved[d][i][0] = '\0';
        }
        e->call_depth = d + 1;
        for (int i = 0; i < f->nparams; i++)
            aw_var_set_raw(e, f->params[i], e->call_args[d][i]);
        e->ret_val[0] = '\0';
        int r = aw_exec_stmt(e, f->body);
        for (int i = 0; i < f->nparams; i++) {
            if (e->call_used[d][i])
                aw_var_set_raw(e, f->params[i], e->call_saved[d][i]);
            else
                aw_var_unset(e, f->params[i]);
        }
        e->call_depth = d;
        if (r < 0)
            return -1;
        if (r == 3)
            e->skip_record = 1;
        if (r == 4)
            e->exiting = 1;
        if (r == 5) {
            aw_val_set(out, e->ret_val);
            return 0;
        }
        out->s[0] = '\0';
        return 0;
    }
    return aw_errcpy(e, "unknown function");
}

static inline int aw_eval(struct aw_engine *e, int node, struct aw_val *out)
{
    if (node < 0 || node >= e->nnode)
        return aw_errcpy(e, "bad expression");
    struct aw_node *n = &e->nodes[node];

    switch (n->kind) {
    case NK_NUM:
        aw_long_str(out->s, n->num);
        return 0;
    case NK_STR:
        aw_val_set(out, n->text);
        return 0;
    case NK_VAR:
        aw_val_set(out, aw_var_get(e, n->text));
        return 0;
    case NK_FIELD: {
        struct aw_val idx;
        if (aw_eval(e, n->a, &idx) < 0)
            return -1;
        aw_get_field(e, aw_num_prefix(idx.s), out);
        return 0;
    }
    case NK_ARR: {
        struct aw_val key;
        if (aw_eval(e, n->b, &key) < 0)
            return -1;
        aw_val_set(out, aw_arr_get(e, n->text, key.s));
        return 0;
    }
    case NK_REGEX: {
        int ms = 0, me = 0;
        int ok = aw_regex_search(e->rec, n->text, 0, &ms, &me, NULL);
        out->s[0] = ok ? '1' : '0';
        out->s[1] = '\0';
        return 0;
    }
    case NK_CAT: {
        struct aw_val a, b;
        if (aw_eval(e, n->a, &a) < 0 || aw_eval(e, n->b, &b) < 0)
            return -1;
        int al = aw_len(a.s);
        int bl = aw_len(b.s);
        int total = al + bl;
        if (total > AW_STR - 1)
            total = AW_STR - 1;
        int o = 0;
        for (int i = 0; i < al && o < total; i++)
            out->s[o++] = a.s[i];
        for (int i = 0; i < bl && o < total; i++)
            out->s[o++] = b.s[i];
        out->s[o] = '\0';
        return 0;
    }
    case NK_BIN: {
        int op = n->op;
        if (op == T_AND || op == T_OR) {
            struct aw_val a;
            if (aw_eval(e, n->a, &a) < 0)
                return -1;
            int ta = aw_truth(a.s);
            if (op == T_AND && !ta) {
                out->s[0] = '0';
                out->s[1] = '\0';
                return 0;
            }
            if (op == T_OR && ta) {
                out->s[0] = '1';
                out->s[1] = '\0';
                return 0;
            }
            struct aw_val b;
            if (aw_eval(e, n->b, &b) < 0)
                return -1;
            out->s[0] = aw_truth(b.s) ? '1' : '0';
            out->s[1] = '\0';
            return 0;
        }
        if (op == T_MATCH || op == T_NMATCH) {
            struct aw_val a, b;
            if (aw_eval(e, n->a, &a) < 0)
                return -1;
            const char *pat;
            if (e->nodes[n->b].kind == NK_REGEX) {
                pat = e->nodes[n->b].text;
            } else {
                if (aw_eval(e, n->b, &b) < 0)
                    return -1;
                pat = b.s;
            }
            int ms = 0, me = 0;
            int ok = aw_regex_search(a.s, pat, 0, &ms, &me, NULL);
            if (op == T_NMATCH)
                ok = !ok;
            out->s[0] = ok ? '1' : '0';
            out->s[1] = '\0';
            return 0;
        }
        struct aw_val a, b;
        if (aw_eval(e, n->a, &a) < 0 || aw_eval(e, n->b, &b) < 0)
            return -1;
        if (op == T_PLUS || op == T_MINUS || op == T_STAR ||
            op == T_SLASH || op == T_PERCENT || op == T_POW) {
            long x = aw_num_prefix(a.s), y = aw_num_prefix(b.s), r = 0;
            if (op == T_PLUS) r = x + y;
            else if (op == T_MINUS) r = x - y;
            else if (op == T_STAR) r = x * y;
            else if (op == T_POW) {
                if (y < 0) {
                    r = (x == 1) ? 1 : (x == -1) ? ((y & 1) ? -1 : 1) : 0;
                } else {
                    r = 1;
                    long base = x, exp = y;
                    while (exp > 0 && r < AW_LONG_MAX / 2) {
                        if (exp & 1)
                            r *= base;
                        exp >>= 1;
                        if (exp > 0)
                            base *= base;
                    }
                    if (exp > 0)
                        r = AW_LONG_MAX;
                }
            } else if (op == T_SLASH) {
                if (y == 0)
                    return aw_errcpy(e, "division by zero");
                r = x / y;
            } else {
                if (y == 0)
                    return aw_errcpy(e, "division by zero");
                r = x % y;
            }
            aw_long_str(out->s, r);
            return 0;
        }
        if (op == T_EQ || op == T_NE || op == T_LT || op == T_LE ||
            op == T_GT || op == T_GE) {
            long x, y;
            int cmp;
            int nx = aw_is_num(a.s, &x), ny = aw_is_num(b.s, &y);
            int ordering = (op == T_LT || op == T_LE || op == T_GT ||
                            op == T_GE);
            if (nx && ny) {
                cmp = (x < y) ? -1 : (x > y) ? 1 : 0;
            } else if (ordering && e->utf8 && e->french) {
                /* French collation for sorting: accents secondary, case
                 * tertiary.  Equality stays byte-exact. */
                cmp = lu_strcoll(a.s, b.s, 1, 1);
            } else {
                cmp = aw_strcmp(a.s, b.s);
            }
            int ok = 0;
            if (op == T_EQ) ok = cmp == 0;
            else if (op == T_NE) ok = cmp != 0;
            else if (op == T_LT) ok = cmp < 0;
            else if (op == T_LE) ok = cmp <= 0;
            else if (op == T_GT) ok = cmp > 0;
            else ok = cmp >= 0;
            out->s[0] = ok ? '1' : '0';
            out->s[1] = '\0';
            return 0;
        }
        return aw_errcpy(e, "bad operator");
    }
    case NK_UN: {
        struct aw_val a;
        if (aw_eval(e, n->a, &a) < 0)
            return -1;
        if (n->op == T_NOT) {
            out->s[0] = aw_truth(a.s) ? '0' : '1';
            out->s[1] = '\0';
        } else if (n->op == T_MINUS) {
            aw_long_str(out->s, -aw_num_prefix(a.s));
        } else {
            aw_long_str(out->s, aw_num_prefix(a.s));
        }
        return 0;
    }
    case NK_ASSIGN: {
        struct aw_val rhs;
        if (aw_eval(e, n->b, &rhs) < 0)
            return -1;
        if (n->op != T_ASSIGN) {
            struct aw_val old;
            if (aw_lvalue_get(e, n->a, &old) < 0)
                return -1;
            long x = aw_num_prefix(old.s), y = aw_num_prefix(rhs.s), r = 0;
            if (n->op == T_PLUSEQ) r = x + y;
            else if (n->op == T_MINUSEQ) r = x - y;
            else if (n->op == T_STAREQ) r = x * y;
            else if (n->op == T_SLASHEQ) {
                if (y == 0)
                    return aw_errcpy(e, "division by zero");
                r = x / y;
            } else {
                if (y == 0)
                    return aw_errcpy(e, "division by zero");
                r = x % y;
            }
            aw_long_str(rhs.s, r);
        }
        if (aw_lvalue_set(e, n->a, rhs.s) < 0)
            return -1;
        aw_val_set(out, rhs.s);
        return 0;
    }
    case NK_PRE:
    case NK_POST: {
        struct aw_val old;
        if (aw_lvalue_get(e, n->a, &old) < 0)
            return -1;
        long v = aw_num_prefix(old.s);
        long nv = (n->op == T_INC) ? v + 1 : v - 1;
        char nbuf[32];
        aw_long_str(nbuf, nv);
        if (aw_lvalue_set(e, n->a, nbuf) < 0)
            return -1;
        aw_long_str(out->s, n->kind == NK_PRE ? nv : v);
        return 0;
    }
    case NK_TERN: {
        struct aw_val c;
        if (aw_eval(e, n->a, &c) < 0)
            return -1;
        return aw_eval(e, aw_truth(c.s) ? n->b : n->c, out);
    }
    case NK_IN: {
        struct aw_val key;
        if (aw_eval(e, n->a, &key) < 0)
            return -1;
        out->s[0] = aw_arr_has(e, n->text, key.s) ? '1' : '0';
        out->s[1] = '\0';
        return 0;
    }
    case NK_CALL:
        return aw_eval_call(e, n, out);
    case NK_GETLINE: {
        if (n->c >= 0) {
            struct aw_val pv;
            if (aw_eval(e, n->c, &pv) < 0)
                return -1;
            if (e->pipe_getline_fn == NULL)
                return aw_errcpy(e, "command pipe getline not available");
            void *pctx = e->pipe_ctx != NULL ? e->pipe_ctx : e->getline_ctx;
            char pline[AW_LINE];
            int pr = e->pipe_getline_fn(pctx, pv.s, pline, (int)sizeof pline);
            if (pr > 0) {
                aw_var_set_num_raw(e, "NR",
                    aw_num_prefix(aw_var_get(e, "NR")) + 1);
                if (n->a >= 0) {
                    aw_var_set_raw(e, e->nodes[n->a].text, pline);
                } else {
                    aw_copy(e->rec, AW_LINE, pline);
                    aw_split_record(e);
                }
            }
            aw_long_str(out->s, pr < 0 ? -1 : pr);
            return 0;
        }
        if (e->getline_fn == NULL)
            return aw_errcpy(e, "getline not available");
        char fbuf[AW_STR];
        const char *file = NULL;
        if (n->b >= 0) {
            struct aw_val fv;
            if (aw_eval(e, n->b, &fv) < 0)
                return -1;
            aw_copy(fbuf, AW_STR, fv.s);
            file = fbuf;
        }
        char line[AW_LINE];
        int first = 0;
        const char *name = NULL;
        int r = e->getline_fn(e->getline_ctx, file, line, (int)sizeof line,
                              &first, &name);
        if (r > 0) {
            if (file == NULL) {
                if (first)
                    aw_var_set_num_raw(e, "FNR", 0);
                aw_var_set_num_raw(e, "FNR",
                    aw_num_prefix(aw_var_get(e, "FNR")) + 1);
                aw_var_set_num_raw(e, "NR",
                    aw_num_prefix(aw_var_get(e, "NR")) + 1);
                if (name != NULL)
                    aw_var_set_raw(e, "FILENAME", name);
            }
            if (n->a >= 0) {
                aw_var_set_raw(e, e->nodes[n->a].text, line);
            } else {
                aw_copy(e->rec, AW_LINE, line);
                aw_split_record(e);
            }
        }
        aw_long_str(out->s, r < 0 ? -1 : r);
        return 0;
    }
    default:
        return aw_errcpy(e, "bad expression node");
    }
}

/* ------------------------------------------------------------------ */
/* statement execution                                                */
/* ------------------------------------------------------------------ */

static inline int aw_exec_list(struct aw_engine *e, int first)
{
    int si = first;
    while (si >= 0) {
        int r = aw_exec_stmt(e, si);
        if (r != 0)
            return r;
        if (e->skip_record)
            return 3;
        if (e->exiting)
            return 4;
        si = e->stmts[si].next;
    }
    return 0;
}

static inline int aw_write_text(struct aw_engine *e, int stmt,
                                const char *s, int len)
{
    int target = e->stmts[stmt].b;
    if (target >= 0) {
        struct aw_val tv;
        if (aw_eval(e, target, &tv) < 0)
            return -1;
        if (e->write_fn == NULL)
            return aw_errcpy(e, "redirection not available");
        if (e->write_fn(e->write_ctx, tv.s, e->stmts[stmt].c, s, len) != 0)
            return aw_errcpy(e, "cannot write output file");
        return 0;
    }
    return aw_emit(e, s, len);
}

static inline int aw_print_record(struct aw_engine *e)
{
    const char *ors = aw_var_get(e, "ORS");
    aw_emit(e, e->rec, aw_len(e->rec));
    aw_emit(e, ors, aw_len(ors));
    return 0;
}

static inline int aw_exec_stmt(struct aw_engine *e, int stmt)
{
    struct aw_stmt *s = &e->stmts[stmt];

    switch (s->kind) {
    case SK_EXPR: {
        struct aw_val v;
        if (aw_eval(e, s->a, &v) < 0)
            return -1;
        return 0;
    }
    case SK_PRINT: {
        if (s->a < 0) {
            const char *ors = aw_var_get(e, "ORS");
            if (s->b >= 0) {
                if (aw_write_text(e, stmt, e->rec, aw_len(e->rec)) < 0)
                    return -1;
                return aw_write_text(e, stmt, ors, aw_len(ors));
            }
            aw_emit(e, e->rec, aw_len(e->rec));
            aw_emit(e, ors, aw_len(ors));
            return 0;
        }
        const char *ofs = aw_var_get(e, "OFS");
        const char *ors = aw_var_get(e, "ORS");
        int first = 1;
        int ln = s->a;
        while (ln >= 0) {
            struct aw_val v;
            if (aw_eval(e, e->nodes[ln].a, &v) < 0)
                return -1;
            if (!first && aw_write_text(e, stmt, ofs, aw_len(ofs)) < 0)
                return -1;
            if (aw_write_text(e, stmt, v.s, aw_len(v.s)) < 0)
                return -1;
            first = 0;
            ln = e->nodes[ln].next;
        }
        if (aw_write_text(e, stmt, ors, aw_len(ors)) < 0)
            return -1;
        return 0;
    }
    case SK_PRINTF: {
        if (s->a < 0)
            return 0;
        int fmtnode = aw_arg_node(e, s->a, 0);
        struct aw_val fmt;
        if (fmtnode < 0 || aw_eval(e, fmtnode, &fmt) < 0)
            return -1;
        int rest = e->nodes[s->a].next;
        char buf[AW_LINE];
        if (aw_format(e, fmt.s, rest, buf, (int)sizeof buf) < 0)
            return -1;
        if (s->b >= 0)
            return aw_write_text(e, stmt, buf, aw_len(buf));
        aw_emit(e, buf, aw_len(buf));
        return 0;
    }
    case SK_IF: {
        struct aw_val c;
        if (aw_eval(e, s->a, &c) < 0)
            return -1;
        if (aw_truth(c.s))
            return aw_exec_stmt(e, s->b);
        if (s->c >= 0)
            return aw_exec_stmt(e, s->c);
        return 0;
    }
    case SK_WHILE: {
        for (;;) {
            struct aw_val c;
            if (aw_eval(e, s->a, &c) < 0)
                return -1;
            if (!aw_truth(c.s))
                break;
            int r = aw_exec_stmt(e, s->b);
            if (r == 1)
                break;
            if (r == 2)
                continue;
            if (r != 0)
                return r;
        }
        return 0;
    }
    case SK_DO_WHILE: {
        for (;;) {
            int r = aw_exec_stmt(e, s->b);
            if (r == 1)
                break;
            if (r != 0 && r != 2)
                return r;
            struct aw_val c;
            if (aw_eval(e, s->a, &c) < 0)
                return -1;
            if (!aw_truth(c.s))
                break;
        }
        return 0;
    }
    case SK_FOR: {
        struct aw_val v;
        if (s->a >= 0 && aw_eval(e, s->a, &v) < 0)
            return -1;
        for (;;) {
            if (s->b >= 0) {
                if (aw_eval(e, s->b, &v) < 0)
                    return -1;
                if (!aw_truth(v.s))
                    break;
            }
            int r = aw_exec_stmt(e, s->d);
            if (r == 1)
                break;
            if (r != 0 && r != 2)
                return r;
            if (s->c >= 0 && aw_eval(e, s->c, &v) < 0)
                return -1;
        }
        return 0;
    }
    case SK_FORIN: {
        const char *vname = e->nodes[s->a].text;
        const char *aname = e->nodes[s->b].text;
        struct aw_arr *ar = aw_arr_find(e, aname, 0);
        if (ar == NULL)
            return 0;
        /* In UTF-8 locales the keys are visited in locale collation order
         * (French: accents secondary); C locale keeps slot order. */
        int order[AW_ARR_MAX];
        int norder = 0;
        for (int i = 0; i < AW_ARR_MAX; i++) {
            if (ar->items[i].used)
                order[norder++] = i;
        }
        if (e->utf8) {
            for (int i = 1; i < norder; i++) {
                int keyi = order[i];
                int j = i - 1;
                while (j >= 0 &&
                       lu_strcoll(ar->items[order[j]].key,
                                  ar->items[keyi].key, 1, e->french) > 0) {
                    order[j + 1] = order[j];
                    j--;
                }
                order[j + 1] = keyi;
            }
        }
        for (int oi = 0; oi < norder; oi++) {
            int i = order[oi];
            char key[AW_KEY];
            aw_copy(key, (int)sizeof key, ar->items[i].key);
            aw_set_var(e, vname, key);
            int r = aw_exec_stmt(e, s->c);
            if (r == 1)
                break;
            if (r == 2)
                continue;
            if (r != 0)
                return r;
        }
        return 0;
    }
    case SK_BLOCK:
        return aw_exec_list(e, s->a);
    case SK_BREAK:
        return 1;
    case SK_CONTINUE:
        return 2;
    case SK_NEXT:
        return 3;
    case SK_RETURN: {
        if (s->a >= 0) {
            struct aw_val v;
            if (aw_eval(e, s->a, &v) < 0)
                return -1;
            aw_copy(e->ret_val, AW_STR, v.s);
        } else {
            e->ret_val[0] = '\0';
        }
        return 5;
    }
    case SK_EXIT: {
        long code = 0;
        if (s->a >= 0) {
            struct aw_val v;
            if (aw_eval(e, s->a, &v) < 0)
                return -1;
            code = aw_num_prefix(v.s);
        }
        e->exit_code = (int)code;
        return 4;
    }
    case SK_DELETE: {
        const char *aname = e->nodes[s->a].text;
        if (s->b >= 0) {
            struct aw_val key;
            if (aw_eval(e, s->b, &key) < 0)
                return -1;
            aw_arr_delete(e, aname, key.s);
        } else {
            aw_arr_delete(e, aname, NULL);
        }
        return 0;
    }
    default:
        return aw_errcpy(e, "bad statement");
    }
}

/* ------------------------------------------------------------------ */
/* public API                                                         */
/* ------------------------------------------------------------------ */

/* Select the character-type locale (canonical name from locale_core.h).
 * UTF-8 for en_US.UTF-8 / fr_FR.UTF-8; french enables the fr_FR collation.
 * Call after aw_init; the default is the legacy C byte mode. */
static inline void aw_set_locale(struct aw_engine *e, const char *canon)
{
    e->utf8 = lu_utf8_locale(canon);
    e->french = lu_french_locale(canon);
    ur_set_utf8(e->utf8);
}

static inline void aw_init(struct aw_engine *e,
                           void (*out)(void *ctx, const char *s, int len),
                           void *out_ctx)
{
    unsigned char *p = (unsigned char *)e;
    for (unsigned long i = 0; i < (unsigned long)sizeof *e; i++)
        p[i] = 0;
    e->out = out;
    e->out_ctx = out_ctx;
    e->print_no_gt = 0;
    ur_set_utf8(0);
    aw_var_set_raw(e, "FS", " ");
    aw_var_set_raw(e, "OFS", " ");
    aw_var_set_raw(e, "ORS", "\n");
    aw_var_set_raw(e, "NR", "0");
    aw_var_set_raw(e, "FNR", "0");
    aw_var_set_raw(e, "NF", "0");
    aw_var_set_raw(e, "FILENAME", "");
    aw_var_set_raw(e, "SUBSEP", "\034");
    aw_var_set_raw(e, "RSTART", "0");
    aw_var_set_raw(e, "RLENGTH", "-1");
}

static inline int aw_parse(struct aw_engine *e, const char *src)
{
    e->ntok = 0;
    e->pos = 0;
    e->nnode = 0;
    e->nstmt = 0;
    e->nrules = 0;
    e->err[0] = '\0';
    e->exiting = 0;
    e->exit_code = 0;
    e->call_depth = 0;
    e->skip_record = 0;
    e->parsing_func = 0;
    e->ret_val[0] = '\0';
    for (int fi = 0; fi < AW_FUNCS; fi++)
        e->funcs[fi].used = 0;
    if (aw_tokenize(e, src) < 0)
        return -1;
    return aw_parse_rules(e);
}

static inline void aw_set_var_api(struct aw_engine *e, const char *name,
                                  const char *val)
{
    aw_set_var(e, name, val);
}

static inline int aw_run_begin(struct aw_engine *e)
{
    for (int i = 0; i < e->nrules; i++) {
        if (e->rules[i].kind != RK_BEGIN)
            continue;
        int r = aw_exec_stmt(e, e->rules[i].action);
        if (r < 0)
            return -1;
        if (r == 4)
            e->exiting = 1;
        if (e->exiting)
            break;
    }
    return 0;
}

static inline int aw_run_record(struct aw_engine *e, const char *line,
                                const char *filename, int first_in_file)
{
    if (e->exiting)
        return 0;
    aw_var_set_raw(e, "FILENAME", filename);
    if (first_in_file)
        aw_var_set_num_raw(e, "FNR", 0);
    aw_var_set_num_raw(e, "FNR", aw_num_prefix(aw_var_get(e, "FNR")) + 1);
    aw_var_set_num_raw(e, "NR", aw_num_prefix(aw_var_get(e, "NR")) + 1);
    aw_copy(e->rec, AW_LINE, line);
    aw_split_record(e);
    e->skip_record = 0;
    for (int i = 0; i < e->nrules; i++) {
        struct aw_rule *rule = &e->rules[i];
        if (rule->kind != RK_NORMAL)
            continue;
        if (rule->pat >= 0) {
            struct aw_val pv;
            if (aw_eval(e, rule->pat, &pv) < 0)
                return -1;
            if (rule->pat2 >= 0) {
                /* Range pattern pat1,pat2: starts when pat1 is true and keeps
                 * matching until pat2 is true on the same or a later record. */
                int on = aw_truth(pv.s);
                if (!rule->in_range) {
                    if (!on)
                        continue;
                    rule->in_range = 1;
                }
                if (rule->in_range) {
                    struct aw_val pv2;
                    if (aw_eval(e, rule->pat2, &pv2) < 0)
                        return -1;
                    if (aw_truth(pv2.s))
                        rule->in_range = 0;
                }
            } else if (!aw_truth(pv.s)) {
                continue;
            }
        }
        int r = rule->action >= 0 ? aw_exec_stmt(e, rule->action)
                                  : aw_print_record(e);
        if (r < 0)
            return -1;
        if (r == 3 || e->skip_record)
            break;               /* next record */
        if (r == 4) {
            e->exiting = 1;
            break;
        }
        if (e->exiting)
            break;
    }
    return 0;
}

static inline int aw_run_end(struct aw_engine *e)
{
    for (int i = 0; i < e->nrules; i++) {
        if (e->rules[i].kind != RK_END)
            continue;
        int r = aw_exec_stmt(e, e->rules[i].action);
        if (r < 0)
            return -1;
        if (r == 4)
            e->exiting = 1;
        if (e->exiting)
            break;
    }
    return 0;
}

#endif
