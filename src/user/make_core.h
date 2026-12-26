/* WindClone — minimal make engine shared by /bin/make and tests/cxx/make_test.c.
 *
 * Supported subset (deliberately small but real):
 *   - targets, prerequisites and tab-indented recipes (backslash continuations);
 *   - simple variables: NAME = value, NAME := value, NAME ?= value, NAME += value,
 *     $(NAME) / ${NAME} expansion, $(NAME:.c=.o) suffix substitution;
 *   - automatic recipe variables $@ (target), $< (first prerequisite),
 *     $^ (all prerequisites, de-duplicated, in order);
 *   - .PHONY targets;
 *   - rebuild when the target is missing or older than a prerequisite
 *     (timestamps come from a callback, so the same code runs on the VFS and
 *     in the host tests), depth-first dependency order, cycle detection;
 *   - recipe execution through a callback (the CLI runs /bin/sh -c per line);
 *     a leading '@' silences the echo, a leading '-' ignores the exit status;
 *   - dry-run (-n) prints commands without calling the executor.
 *
 * Not supported: pattern rules (%.o), functions, conditionals, includes,
 * grouped targets, order-only prerequisites, parallel jobs, timestamps at
 * sub-second resolution.  Fixed static pools (no malloc, no libc).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MAKE_CORE_H
#define WINDCLONE_MAKE_CORE_H

#define MAKE_OK          0
#define MAKE_ERR_SYNTAX  (-1)
#define MAKE_ERR_NORULE  (-2)
#define MAKE_ERR_CYCLE   (-3)
#define MAKE_ERR_CMD     (-4)
#define MAKE_ERR_IO      (-5)

#define MK_MAX_VARS     24
#define MK_MAX_TARGETS  32
#define MK_MAX_DEPS     8
#define MK_MAX_RECIPES  8
#define MK_NAME_MAX     64
#define MK_VAL_MAX      192
#define MK_RECIPE_MAX   192
#define MK_DEPS_JOIN    512
#define MK_CMD_MAX      1024
#define MK_ERR_MAX      160
#define MK_MAX_PHONY    16

struct mk_var {
    char name[32];
    char value[MK_VAL_MAX];
    int immediate;               /* value was expanded at assignment (:=) */
};

struct mk_target {
    char name[MK_NAME_MAX];
    char deps[MK_MAX_DEPS][MK_NAME_MAX];
    int dep_count;
    char recipes[MK_MAX_RECIPES][MK_RECIPE_MAX];
    int recipe_count;
    int phony;
};

struct make_db {
    struct mk_var vars[MK_MAX_VARS];
    int var_count;
    struct mk_target targets[MK_MAX_TARGETS];
    int target_count;
    int default_index;
    int err_line;
    char err[MK_ERR_MAX];
    char phony_names[MK_MAX_PHONY][MK_NAME_MAX];
    int phony_count;
};

struct make_io {
    void *ctx;
    /* stat path: set exists (1/0) and mtime (seconds); return 0 on success. */
    int (*stat_fn)(void *ctx, const char *path, long long *mtime, int *exists);
    /* run one shell command; return 0 on success, non-zero exit status. */
    int (*run_fn)(void *ctx, const char *cmd);
    void (*out_fn)(void *ctx, const char *s);
    void (*err_fn)(void *ctx, const char *s);
    int dry_run;
};

/* ---- tiny string helpers (no libc) ---- */
static inline int mk_isspace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static inline int mk_streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static inline int mk_starts(const char *s, const char *prefix)
{
    while (*prefix) {
        if (*s != *prefix)
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

static inline void mk_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return;
    while (src[i] && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static inline void mk_append(char *dst, int cap, const char *src)
{
    int n = 0;
    while (n < cap - 1 && dst[n])
        n++;
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = '\0';
}

static inline void mk_append_n(char *dst, int cap, const char *src, int len)
{
    int n = 0;
    while (n < cap - 1 && dst[n])
        n++;
    for (int i = 0; i < len && src[i] && n < cap - 1; i++)
        dst[n++] = src[i];
    dst[n] = '\0';
}

static inline void mk_append_num(char *dst, int cap, int v)
{
    char tmp[16];
    int n = 0;
    if (v < 0) {
        mk_append(dst, cap, "-");
        v = -v;
    }
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    char out[17];
    for (int i = 0; i < n; i++)
        out[i] = tmp[n - 1 - i];
    out[n] = '\0';
    mk_append(dst, cap, out);
}

/* Trim in place (leading/trailing whitespace); returns pointer inside s. */
static inline char *mk_trim(char *s)
{
    while (mk_isspace(*s))
        s++;
    int n = 0;
    while (s[n])
        n++;
    while (n > 0 && mk_isspace(s[n - 1]))
        s[--n] = '\0';
    return s;
}

static inline void mk_seterr(struct make_db *db, int line, const char *msg)
{
    db->err_line = line;
    mk_copy(db->err, (int)sizeof db->err, msg);
}

static inline void mk_init(struct make_db *db)
{
    db->var_count = 0;
    db->target_count = 0;
    db->default_index = -1;
    db->err_line = 0;
    db->err[0] = '\0';
    db->phony_count = 0;
}

static inline struct mk_var *mk_find_var(struct make_db *db, const char *name)
{
    for (int i = 0; i < db->var_count; i++)
        if (mk_streq(db->vars[i].name, name))
            return &db->vars[i];
    return 0;
}

static inline int mk_find_target(struct make_db *db, const char *name)
{
    for (int i = 0; i < db->target_count; i++)
        if (mk_streq(db->targets[i].name, name))
            return i;
    return -1;
}

static inline int mk_is_phony_name(struct make_db *db, const char *name)
{
    for (int i = 0; i < db->phony_count; i++)
        if (mk_streq(db->phony_names[i], name))
            return 1;
    return 0;
}

/* Expand $(VAR), ${VAR}, $(VAR:from=to), $@, $<, $^, $$.
 * at/lt/caret may be NULL outside recipes.  Returns 0 or MAKE_ERR_SYNTAX. */
static inline int mk_expand(struct make_db *db, const char *in, char *out,
                            int cap, const char *at, const char *lt,
                            const char *caret, int depth, int line)
{
    int o = 0;
    if (cap <= 0)
        return MAKE_OK;
    out[0] = '\0';
    if (depth > 8) {
        mk_seterr(db, line, "variable expansion nested too deeply");
        return MAKE_ERR_SYNTAX;
    }
    for (int i = 0; in[i] != '\0'; i++) {
        char c = in[i];
        if (c != '$') {
            if (o < cap - 1)
                out[o++] = c;
            out[o] = '\0';
            continue;
        }
        char n = in[i + 1];
        if (n == '\0') {
            if (o < cap - 1)
                out[o++] = '$';
            out[o] = '\0';
            break;
        }
        if (n == '$') {
            if (o < cap - 1)
                out[o++] = '$';
            out[o] = '\0';
            i++;
            continue;
        }
        if (n == '@' || n == '<' || n == '^') {
            const char *v = n == '@' ? at : (n == '<' ? lt : caret);
            if (v != 0) {
                mk_append(out, cap, v);
                o = 0;
                while (out[o])
                    o++;
            }
            i++;
            continue;
        }
        if (n != '(' && n != '{') {
            /* single-character variable name, e.g. $X */
            char name[2];
            name[0] = n;
            name[1] = '\0';
            struct mk_var *v = mk_find_var(db, name);
            if (v != 0) {
                if (v->immediate)
                    mk_append(out, cap, v->value);
                else if (mk_expand(db, v->value, out + o, cap - o, 0, 0, 0,
                                   depth + 1, line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                o = 0;
                while (out[o])
                    o++;
            }
            i++;
            continue;
        }
        char close = n == '(' ? ')' : '}';
        int start = i + 2;
        int end = start;
        int nest = 1;
        while (in[end] != '\0') {
            if (in[end] == n)
                nest++;
            else if (in[end] == close) {
                nest--;
                if (nest == 0)
                    break;
            }
            end++;
        }
        if (in[end] == '\0') {
            mk_seterr(db, line, "unterminated variable reference");
            return MAKE_ERR_SYNTAX;
        }
        char content[128];
        int clen = end - start;
        if (clen >= (int)sizeof content)
            clen = (int)sizeof content - 1;
        for (int k = 0; k < clen; k++)
            content[k] = in[start + k];
        content[clen] = '\0';
        char *cname = mk_trim(content);

        char *colon = 0;
        for (int k = 0; cname[k]; k++) {
            if (cname[k] == ':') {
                colon = &cname[k];
                break;
            }
        }
        if (colon != 0) {
            /* substitution reference: $(NAME:from=to) */
            *colon = '\0';
            char *from = colon + 1;
            char *eq = 0;
            for (int k = 0; from[k]; k++) {
                if (from[k] == '=') {
                    eq = &from[k];
                    break;
                }
            }
            if (eq == 0) {
                mk_seterr(db, line, "bad substitution reference");
                return MAKE_ERR_SYNTAX;
            }
            *eq = '\0';
            char *nm = mk_trim(cname);
            char val[MK_VAL_MAX];
            val[0] = '\0';
            struct mk_var *v = mk_find_var(db, nm);
            if (v != 0) {
                if (v->immediate) {
                    mk_copy(val, (int)sizeof val, v->value);
                } else if (mk_expand(db, v->value, val, (int)sizeof val,
                                     0, 0, 0, depth + 1, line) != MAKE_OK) {
                    return MAKE_ERR_SYNTAX;
                }
            }
            int flen = 0, tlen = 0;
            while (from[flen])
                flen++;
            while (eq[1 + tlen])
                tlen++;
            int p = 0;
            int first = 1;
            while (val[p] != '\0') {
                while (val[p] != '\0' && mk_isspace(val[p]))
                    p++;
                if (val[p] == '\0')
                    break;
                int ws = p;
                while (val[p] != '\0' && !mk_isspace(val[p]))
                    p++;
                int wl = p - ws;
                if (!first && o < cap - 1)
                    out[o++] = ' ';
                first = 0;
                if (wl >= flen && flen > 0) {
                    int match = 1;
                    for (int k = 0; k < flen; k++)
                        if (val[ws + wl - flen + k] != from[k]) {
                            match = 0;
                            break;
                        }
                    if (match) {
                        for (int k = 0; k < wl - flen && o < cap - 1; k++)
                            out[o++] = val[ws + k];
                        for (int k = 0; k < tlen && o < cap - 1; k++)
                            out[o++] = eq[1 + k];
                        continue;
                    }
                }
                for (int k = 0; k < wl && o < cap - 1; k++)
                    out[o++] = val[ws + k];
            }
            out[o] = '\0';
            i = end;
            continue;
        }

        struct mk_var *v = mk_find_var(db, cname);
        if (v != 0) {
            if (v->immediate) {
                mk_append(out, cap, v->value);
                o = 0;
                while (out[o])
                    o++;
            } else {
                if (mk_expand(db, v->value, out + o, cap - o, 0, 0, 0,
                              depth + 1, line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                o = 0;
                while (out[o])
                    o++;
            }
        }
        i = end;
    }
    out[o] = '\0';
    return MAKE_OK;
}

/* ---- parsing ---- */
struct mk_cursor {
    const char *s;
    unsigned long len;
    unsigned long pos;
    int line;
};

/* Reads one physical line (without \n or \r).  Returns 1, 0 at EOF, -1 if too long. */
static inline int mk_next_phys(struct mk_cursor *cur, char *buf, int cap)
{
    if (cur->pos >= cur->len)
        return 0;
    int n = 0;
    int over = 0;
    while (cur->pos < cur->len && cur->s[cur->pos] != '\n') {
        char c = cur->s[cur->pos++];
        if (c == '\r')
            continue;
        if (n < cap - 1)
            buf[n++] = c;
        else
            over = 1;
    }
    if (cur->pos < cur->len && cur->s[cur->pos] == '\n')
        cur->pos++;
    buf[n] = '\0';
    cur->line++;
    return over ? -1 : 1;
}

static inline int mk_ensure_target(struct make_db *db, const char *name, int line)
{
    int idx = mk_find_target(db, name);
    if (idx >= 0)
        return idx;
    if (db->target_count >= MK_MAX_TARGETS) {
        mk_seterr(db, line, "too many targets");
        return -1;
    }
    idx = db->target_count++;
    struct mk_target *t = &db->targets[idx];
    mk_copy(t->name, (int)sizeof t->name, name);
    t->dep_count = 0;
    t->recipe_count = 0;
    t->phony = mk_is_phony_name(db, name);
    if (db->default_index < 0 && name[0] != '.')
        db->default_index = idx;
    return idx;
}

static inline void mk_mark_phony(struct make_db *db, const char *name)
{
    int idx = mk_find_target(db, name);
    if (idx >= 0)
        db->targets[idx].phony = 1;
    if (!mk_is_phony_name(db, name) && db->phony_count < MK_MAX_PHONY) {
        mk_copy(db->phony_names[db->phony_count], MK_NAME_MAX, name);
        db->phony_count++;
    }
}

static inline void mk_strip_comment(char *s)
{
    for (int i = 0; s[i]; i++) {
        if (s[i] == '#' && (i == 0 || s[i - 1] != '\\')) {
            s[i] = '\0';
            return;
        }
    }
}

static inline int mk_parse(struct make_db *db, const char *text,
                           unsigned long len)
{
    struct mk_cursor cur;
    cur.s = text;
    cur.len = len;
    cur.pos = 0;
    cur.line = 0;
    mk_init(db);

    char raw[520];
    char logical[MK_CMD_MAX];
    int cur_targets[MK_MAX_TARGETS];
    int cur_n = 0;

    for (;;) {
        char phys[520];
        int r = mk_next_phys(&cur, phys, (int)sizeof phys);
        if (r == 0)
            break;
        int line = cur.line;
        if (r < 0) {
            mk_seterr(db, line, "line too long");
            return MAKE_ERR_SYNTAX;
        }
        if (phys[0] == '\t') {
            if (cur_n == 0) {
                mk_seterr(db, line, "recipe commences before first target");
                return MAKE_ERR_SYNTAX;
            }
            mk_copy(raw, (int)sizeof raw, phys + 1);
            while (1) {
                int rl = 0;
                while (raw[rl])
                    rl++;
                /* continuation: trailing backslash followed by whitespace? */
                while (rl > 0 && (raw[rl - 1] == ' ' || raw[rl - 1] == '\r'))
                    rl--;
                if (rl == 0 || raw[rl - 1] != '\\')
                    break;
                raw[rl - 1] = '\0';
                char next[520];
                int nr = mk_next_phys(&cur, next, (int)sizeof next);
                if (nr <= 0)
                    break;
                mk_copy(raw + rl - 1, (int)sizeof raw - (rl - 1), " ");
                const char *cont = next;
                while (*cont == '\t')
                    cont++;
                mk_append(raw, (int)sizeof raw, cont);
            }
            char *cmd = raw;
            while (*cmd == ' ' || *cmd == '\t')
                cmd++;
            int cl = 0;
            while (cmd[cl])
                cl++;
            while (cl > 0 && (cmd[cl - 1] == ' ' || cmd[cl - 1] == '\t'))
                cmd[--cl] = '\0';
            if (cl == 0)
                continue;
            for (int k = 0; k < cur_n; k++) {
                struct mk_target *t = &db->targets[cur_targets[k]];
                if (t->recipe_count >= MK_MAX_RECIPES) {
                    mk_seterr(db, line, "too many recipe lines for target");
                    return MAKE_ERR_SYNTAX;
                }
                if (cl >= MK_RECIPE_MAX - 1) {
                    mk_seterr(db, line, "recipe line too long");
                    return MAKE_ERR_SYNTAX;
                }
                mk_copy(t->recipes[t->recipe_count], MK_RECIPE_MAX, cmd);
                t->recipe_count++;
            }
            continue;
        }

        /* non-recipe logical line with backslash continuation */
        mk_copy(logical, (int)sizeof logical, phys);
        while (1) {
            int ll = 0;
            while (logical[ll])
                ll++;
            if (ll == 0 || logical[ll - 1] != '\\')
                break;
            logical[ll - 1] = '\0';
            char next[520];
            int nr = mk_next_phys(&cur, next, (int)sizeof next);
            if (nr < 0) {
                mk_seterr(db, cur.line, "line too long");
                return MAKE_ERR_SYNTAX;
            }
            if (nr == 0)
                break;
            mk_append(logical, (int)sizeof logical, " ");
            char *cont = next;
            while (*cont == ' ' || *cont == '\t')
                cont++;
            mk_append(logical, (int)sizeof logical, cont);
        }
        mk_strip_comment(logical);
        char *p = mk_trim(logical);
        if (*p == '\0')
            continue;

        /* find first '=' and first ':' */
        int eq = -1, colon = -1;
        for (int i = 0; p[i]; i++) {
            if (p[i] == '#' )
                break;
            if (p[i] == '=' && eq < 0)
                eq = i;
            if (p[i] == ':' && colon < 0)
                colon = i;
        }
        int is_assign = 0;
        if (eq >= 0 && (colon < 0 || eq <= colon + 1))
            is_assign = 1;

        if (is_assign) {
            cur_n = 0;           /* a variable assignment ends any target context */
            int op_start = eq;
            char op[3];
            op[0] = '=';
            op[1] = '\0';
            if (eq > 0 && p[eq - 1] == ':') {
                op[0] = ':';
                op[1] = '=';
                op[2] = '\0';
                op_start = eq - 1;
            } else if (eq > 0 && p[eq - 1] == '?') {
                op[0] = '?';
                op[1] = '=';
                op[2] = '\0';
                op_start = eq - 1;
            } else if (eq > 0 && p[eq - 1] == '+') {
                op[0] = '+';
                op[1] = '=';
                op[2] = '\0';
                op_start = eq - 1;
            }
            char name[128];
            int nl = op_start;
            if (nl >= (int)sizeof name)
                nl = (int)sizeof name - 1;
            for (int i = 0; i < nl; i++)
                name[i] = p[i];
            name[nl] = '\0';
            char *nm = mk_trim(name);
            if (*nm == '\0') {
                mk_seterr(db, line, "missing variable name");
                return MAKE_ERR_SYNTAX;
            }
            int bad = 0;
            for (int i = 0; nm[i]; i++)
                if (mk_isspace(nm[i]))
                    bad = 1;
            if (bad) {
                mk_seterr(db, line, "invalid variable name");
                return MAKE_ERR_SYNTAX;
            }
            char *val = mk_trim(p + eq + 1);
            struct mk_var *v = mk_find_var(db, nm);
            if (mk_streq(op, "?=") && v != 0)
                continue;
            if (v == 0) {
                if (db->var_count >= MK_MAX_VARS) {
                    mk_seterr(db, line, "too many variables");
                    return MAKE_ERR_SYNTAX;
                }
                v = &db->vars[db->var_count++];
                mk_copy(v->name, (int)sizeof v->name, nm);
                v->value[0] = '\0';
                v->immediate = 0;
            }
            if (mk_streq(op, ":=")) {
                char tmp[MK_VAL_MAX];
                if (mk_expand(db, val, tmp, (int)sizeof tmp, 0, 0, 0, 0,
                              line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                mk_copy(v->value, (int)sizeof v->value, tmp);
                v->immediate = 1;
            } else if (mk_streq(op, "+=")) {
                if (v->immediate) {
                    char tmp[MK_VAL_MAX];
                    if (mk_expand(db, val, tmp, (int)sizeof tmp, 0, 0, 0, 0,
                                  line) != MAKE_OK)
                        return MAKE_ERR_SYNTAX;
                    if (v->value[0] != '\0')
                        mk_append(v->value, (int)sizeof v->value, " ");
                    mk_append(v->value, (int)sizeof v->value, tmp);
                } else {
                    if (v->value[0] != '\0')
                        mk_append(v->value, (int)sizeof v->value, " ");
                    mk_append(v->value, (int)sizeof v->value, val);
                }
            } else {
                mk_copy(v->value, (int)sizeof v->value, val);
                v->immediate = 0;
            }
            continue;
        }

        if (colon < 0) {
            mk_seterr(db, line, "missing separator");
            return MAKE_ERR_SYNTAX;
        }
        /* rule line: expand each side, split words */
        char lhs_raw[512], rhs_raw[512];
        int cl = colon;
        if (cl >= (int)sizeof lhs_raw)
            cl = (int)sizeof lhs_raw - 1;
        for (int i = 0; i < cl; i++)
            lhs_raw[i] = p[i];
        lhs_raw[cl] = '\0';
        mk_copy(rhs_raw, (int)sizeof rhs_raw, p + colon + 1);

        char lhs[MK_DEPS_JOIN], rhs[MK_DEPS_JOIN];
        if (mk_expand(db, lhs_raw, lhs, (int)sizeof lhs, 0, 0, 0, 0, line)
                != MAKE_OK)
            return MAKE_ERR_SYNTAX;
        if (mk_expand(db, rhs_raw, rhs, (int)sizeof rhs, 0, 0, 0, 0, line)
                != MAKE_OK)
            return MAKE_ERR_SYNTAX;

        /* collect lhs words */
        char lwords[8][MK_NAME_MAX];
        int ln = 0;
        int lp = 0;
        while (lhs[lp]) {
            while (lhs[lp] && mk_isspace(lhs[lp]))
                lp++;
            if (!lhs[lp])
                break;
            int ws = lp;
            while (lhs[lp] && !mk_isspace(lhs[lp]))
                lp++;
            int wl = lp - ws;
            if (ln >= 8) {
                mk_seterr(db, line, "too many targets on one rule");
                return MAKE_ERR_SYNTAX;
            }
            if (wl >= MK_NAME_MAX)
                wl = MK_NAME_MAX - 1;
            for (int k = 0; k < wl; k++)
                lwords[ln][k] = lhs[ws + k];
            lwords[ln][wl] = '\0';
            ln++;
        }
        if (ln == 0) {
            mk_seterr(db, line, "missing target name");
            return MAKE_ERR_SYNTAX;
        }

        /* collect rhs words (stop at order-only '|') */
        char rwords[MK_MAX_DEPS][MK_NAME_MAX];
        int rn = 0;
        int rp = 0;
        while (rhs[rp]) {
            while (rhs[rp] && mk_isspace(rhs[rp]))
                rp++;
            if (!rhs[rp])
                break;
            int ws = rp;
            while (rhs[rp] && !mk_isspace(rhs[rp]))
                rp++;
            int wl = rp - ws;
            if (wl == 1 && rhs[ws] == '|')
                break;
            if (rn >= MK_MAX_DEPS) {
                mk_seterr(db, line, "too many prerequisites");
                return MAKE_ERR_SYNTAX;
            }
            if (wl >= MK_NAME_MAX)
                wl = MK_NAME_MAX - 1;
            for (int k = 0; k < wl; k++)
                rwords[rn][k] = rhs[ws + k];
            rwords[rn][wl] = '\0';
            rn++;
        }

        if (ln == 1 && mk_streq(lwords[0], ".PHONY")) {
            for (int k = 0; k < rn; k++)
                mk_mark_phony(db, rwords[k]);
            cur_n = 0;
            continue;
        }
        if (lwords[0][0] == '.' && ln == 1
                && !mk_streq(lwords[0], ".PHONY")) {
            /* unsupported special target: ignore silently (e.g. .SUFFIXES) */
            cur_n = 0;
            continue;
        }

        cur_n = 0;
        for (int k = 0; k < ln; k++) {
            int idx = mk_ensure_target(db, lwords[k], line);
            if (idx < 0)
                return MAKE_ERR_SYNTAX;
            struct mk_target *t = &db->targets[idx];
            for (int d = 0; d < rn; d++) {
                int dup = 0;
                for (int e = 0; e < t->dep_count; e++)
                    if (mk_streq(t->deps[e], rwords[d]))
                        dup = 1;
                if (!dup) {
                    if (t->dep_count >= MK_MAX_DEPS) {
                        mk_seterr(db, line, "too many prerequisites for target");
                        return MAKE_ERR_SYNTAX;
                    }
                    mk_copy(t->deps[t->dep_count], MK_NAME_MAX, rwords[d]);
                    t->dep_count++;
                }
            }
            if (cur_n < 4)
                cur_targets[cur_n++] = idx;
        }
    }
    return MAKE_OK;
}

/* ---- execution ---- */
struct mk_exec {
    struct make_db *db;
    const struct make_io *io;
    unsigned char state[MK_MAX_TARGETS];  /* 0 new, 1 visiting, 2 done */
};

static inline void mk_io_err(const struct make_io *io, const char *a,
                             const char *b, const char *c)
{
    char buf[320];
    buf[0] = '\0';
    if (a) mk_append(buf, (int)sizeof buf, a);
    if (b) mk_append(buf, (int)sizeof buf, b);
    if (c) mk_append(buf, (int)sizeof buf, c);
    mk_append(buf, (int)sizeof buf, "\n");
    if (io->err_fn)
        io->err_fn(io->ctx, buf);
}

static inline void mk_io_out(const struct make_io *io, const char *s)
{
    if (io->out_fn)
        io->out_fn(io->ctx, s);
}

static inline int mk_build(struct mk_exec *ex, int idx, int *did_work)
{
    struct make_db *db = ex->db;
    const struct make_io *io = ex->io;
    struct mk_target *t = &db->targets[idx];

    if (ex->state[idx] == 2)
        return MAKE_OK;
    if (ex->state[idx] == 1) {
        mk_io_err(io, "make: dependency cycle detected at '", t->name, "'");
        return MAKE_ERR_CYCLE;
    }
    ex->state[idx] = 1;

    long long dep_mtime[MK_MAX_DEPS];
    int dep_phony[MK_MAX_DEPS];
    for (int d = 0; d < t->dep_count; d++) {
        dep_mtime[d] = 0;
        dep_phony[d] = 0;
        int di = mk_find_target(db, t->deps[d]);
        if (di >= 0) {
            int r = mk_build(ex, di, did_work);
            if (r != MAKE_OK)
                return r;
            dep_phony[d] = db->targets[di].phony;
            long long mt = 0;
            int exists = 0;
            if (io->stat_fn && io->stat_fn(io->ctx, t->deps[d], &mt, &exists) == 0
                    && exists)
                dep_mtime[d] = mt;
        } else {
            long long mt = 0;
            int exists = 0;
            if (!io->stat_fn || io->stat_fn(io->ctx, t->deps[d], &mt, &exists) != 0) {
                mk_io_err(io, "make: cannot stat '", t->deps[d], "'");
                return MAKE_ERR_IO;
            }
            if (!exists) {
                char msg[320];
                mk_copy(msg, (int)sizeof msg, "make: *** No rule to make target '");
                mk_append(msg, (int)sizeof msg, t->deps[d]);
                mk_append(msg, (int)sizeof msg, "', needed by '");
                mk_append(msg, (int)sizeof msg, t->name);
                mk_append(msg, (int)sizeof msg, "'.  Stop.");
                if (io->err_fn)
                    io->err_fn(io->ctx, msg);
                return MAKE_ERR_NORULE;
            }
            dep_mtime[d] = mt;
        }
    }

    long long tmtime = 0;
    int texists = 0;
    if (io->stat_fn)
        (void)io->stat_fn(io->ctx, t->name, &tmtime, &texists);

    int need = t->phony ? 1 : !texists;
    if (!need) {
        for (int d = 0; d < t->dep_count; d++) {
            if (dep_phony[d] || dep_mtime[d] > tmtime) {
                need = 1;
                break;
            }
        }
    }
    if (!need) {
        ex->state[idx] = 2;
        return MAKE_OK;
    }
    if (t->recipe_count == 0) {
        /* aggregate target (e.g. all: prog) or empty rule */
        ex->state[idx] = 2;
        return MAKE_OK;
    }

    char caret[MK_DEPS_JOIN];
    caret[0] = '\0';
    for (int d = 0; d < t->dep_count; d++) {
        if (d > 0)
            mk_append(caret, (int)sizeof caret, " ");
        mk_append(caret, (int)sizeof caret, t->deps[d]);
    }
    const char *lt = t->dep_count > 0 ? t->deps[0] : "";

    for (int r = 0; r < t->recipe_count; r++) {
        char cmd[MK_CMD_MAX];
        if (mk_expand(db, t->recipes[r], cmd, (int)sizeof cmd, t->name, lt,
                      caret, 0, db->err_line) != MAKE_OK) {
            mk_io_err(io, "make: ", db->err, NULL);
            return MAKE_ERR_SYNTAX;
        }
        char *c = mk_trim(cmd);
        int silent = 0, ignore = 0;
        for (;;) {
            if (*c == '@') {
                silent = 1;
                c++;
            } else if (*c == '-') {
                ignore = 1;
                c++;
            } else if (*c == '+') {
                c++;
            } else {
                break;
            }
        }
        c = mk_trim(c);
        if (*c == '\0')
            continue;
        if (!silent || io->dry_run) {
            char linebuf[MK_CMD_MAX + 2];
            mk_copy(linebuf, (int)sizeof linebuf, c);
            mk_append(linebuf, (int)sizeof linebuf, "\n");
            mk_io_out(io, linebuf);
        }
        if (io->dry_run) {
            *did_work = 1;
            continue;
        }
        int rc = io->run_fn ? io->run_fn(io->ctx, c) : 127;
        if (rc != 0) {
            if (ignore)
                continue;
            char msg[320];
            msg[0] = '\0';
            mk_append(msg, (int)sizeof msg, "make: *** [");
            mk_append(msg, (int)sizeof msg, t->name);
            mk_append(msg, (int)sizeof msg, "] Error ");
            mk_append_num(msg, (int)sizeof msg, rc);
            mk_append(msg, (int)sizeof msg, "\n");
            if (io->err_fn)
                io->err_fn(io->ctx, msg);
            return MAKE_ERR_CMD;
        }
        *did_work = 1;
    }
    ex->state[idx] = 2;
    return MAKE_OK;
}

/* Build the requested goals (NULL/0 goals -> first target).  Shared targets
 * are built once.  Returns MAKE_OK or a MAKE_ERR_* code. */
static inline int mk_run(struct make_db *db, const struct make_io *io,
                         const char *const *goals, int ngoals)
{
    struct mk_exec ex;
    ex.db = db;
    ex.io = io;
    for (int i = 0; i < MK_MAX_TARGETS; i++)
        ex.state[i] = 0;

    if (ngoals == 0) {
        if (db->default_index < 0) {
            mk_io_err(io, "make: *** No targets specified and no makefile found.  Stop.",
                      NULL, NULL);
            return MAKE_ERR_NORULE;
        }
        const char *g = db->targets[db->default_index].name;
        int did = 0;
        int r = mk_build(&ex, db->default_index, &did);
        if (r != MAKE_OK)
            return r;
        if (!did) {
            char msg[256];
            msg[0] = '\0';
            if (db->targets[db->default_index].phony) {
                mk_append(msg, (int)sizeof msg, "make: Nothing to be done for '");
                mk_append(msg, (int)sizeof msg, g);
                mk_append(msg, (int)sizeof msg, "'.\n");
            } else {
                mk_append(msg, (int)sizeof msg, "make: '");
                mk_append(msg, (int)sizeof msg, g);
                mk_append(msg, (int)sizeof msg, "' is up to date.\n");
            }
            mk_io_out(io, msg);
        }
        return MAKE_OK;
    }

    for (int g = 0; g < ngoals; g++) {
        const char *name = goals[g];
        int idx = mk_find_target(db, name);
        if (idx < 0) {
            long long mt = 0;
            int exists = 0;
            if (io->stat_fn && io->stat_fn(io->ctx, name, &mt, &exists) == 0
                    && exists) {
                char msg[256];
                msg[0] = '\0';
                mk_append(msg, (int)sizeof msg,
                          "make: Nothing to be done for '");
                mk_append(msg, (int)sizeof msg, name);
                mk_append(msg, (int)sizeof msg, "'.\n");
                mk_io_out(io, msg);
                continue;
            }
            char msg[320];
            msg[0] = '\0';
            mk_append(msg, (int)sizeof msg,
                      "make: *** No rule to make target '");
            mk_append(msg, (int)sizeof msg, name);
            mk_append(msg, (int)sizeof msg, "'.  Stop.\n");
            if (io->err_fn)
                io->err_fn(io->ctx, msg);
            return MAKE_ERR_NORULE;
        }
        int did = 0;
        int r = mk_build(&ex, idx, &did);
        if (r != MAKE_OK)
            return r;
        if (!did) {
            char msg[256];
            msg[0] = '\0';
            if (db->targets[idx].phony) {
                mk_append(msg, (int)sizeof msg, "make: Nothing to be done for '");
                mk_append(msg, (int)sizeof msg, name);
                mk_append(msg, (int)sizeof msg, "'.\n");
            } else {
                mk_append(msg, (int)sizeof msg, "make: '");
                mk_append(msg, (int)sizeof msg, name);
                mk_append(msg, (int)sizeof msg, "' is up to date.\n");
            }
            mk_io_out(io, msg);
        }
    }
    return MAKE_OK;
}

#endif
