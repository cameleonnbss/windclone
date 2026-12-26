/* WindClone — /bin/sed: stream editor with simple addresses and commands.
 * Supports addresses N, $, /re/, ranges N,M, N,$, /re/,...; negation !;
 * commands s/re/repl/[gp], d, p, q; options -n and -e (repeatable); BRE
 * patterns via uregex.h (same operators as grep).
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"

#define SED_PAT  UR_PAT_MAX
#define SED_REPL 256
#define SED_CMD_MAX 32
#define SED_SCRIPT_MAX 1024

enum { A_NONE = 0, A_LINE, A_LAST, A_REGEX };

struct sed_addr {
    int type;
    int num;
    char re[SED_PAT];
};

struct sed_cmd {
    struct sed_addr a1, a2;
    int negate;
    char op;                 /* 's', 'd', 'p', 'q' */
    char pat[SED_PAT];
    char repl[SED_REPL];
    int global, print;
    int active;              /* range state */
};

struct sed_prog {
    struct sed_cmd cmds[SED_CMD_MAX];
    int n;
};

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void put_line(const char *s)
{
    put_text(s);
    wc_write(STDOUT_FILENO, "\n", 1);
}

static void skip_ws(const char **sp)
{
    while (**sp == ' ' || **sp == '\t')
        (*sp)++;
}

static int parse_addr(const char **sp, struct sed_addr *a)
{
    a->type = A_NONE;
    a->num = 0;
    a->re[0] = '\0';
    skip_ws(sp);
    const char *s = *sp;
    if (*s >= '0' && *s <= '9') {
        int v = 0;
        while (*s >= '0' && *s <= '9') {
            if (v < 1000000) v = v * 10 + (*s - '0');
            s++;
        }
        a->type = A_LINE;
        a->num = v;
        *sp = s;
        return 1;
    }
    if (*s == '$') {
        a->type = A_LAST;
        *sp = s + 1;
        return 1;
    }
    if (*s == '/') {
        s++;
        int n = 0;
        while (*s != '\0' && *s != '/') {
            if (*s == '\\' && s[1] != '\0') {
                if (n < SED_PAT - 2) {
                    a->re[n++] = *s;
                    a->re[n++] = s[1];
                }
                s += 2;
                continue;
            }
            if (n < SED_PAT - 1)
                a->re[n++] = *s;
            s++;
        }
        if (*s != '/')
            return -1;
        a->re[n] = '\0';
        a->type = A_REGEX;
        *sp = s + 1;
        return 1;
    }
    return 0;
}

static void zero_cmd(struct sed_cmd *c)
{
    unsigned char *b = (unsigned char *)c;
    for (unsigned long i = 0; i < sizeof *c; i++)
        b[i] = 0;
}

static int parse_one(const char **sp, struct sed_cmd *c)
{
    zero_cmd(c);
    skip_ws(sp);
    int r = parse_addr(sp, &c->a1);
    if (r < 0)
        return -1;
    if (r > 0) {
        skip_ws(sp);
        if (**sp == ',') {
            (*sp)++;
            if (parse_addr(sp, &c->a2) <= 0)
                return -1;
        }
    }
    skip_ws(sp);
    if (**sp == '!') {
        c->negate = 1;
        (*sp)++;
        skip_ws(sp);
    }
    char op = **sp;
    if (op == 'd' || op == 'p' || op == 'q') {
        c->op = op;
        (*sp)++;
        return 0;
    }
    if (op != 's')
        return -1;
    (*sp)++;
    char delim = **sp;
    if (delim == '\0' || delim == '\\' || delim == '\n')
        return -1;
    (*sp)++;
    int n = 0;
    while (**sp != '\0' && **sp != delim) {
        if (**sp == '\\' && (*sp)[1] != '\0') {
            if (n < SED_PAT - 2) {
                c->pat[n++] = **sp;
                c->pat[n++] = (*sp)[1];
            }
            *sp += 2;
            continue;
        }
        if (n < SED_PAT - 1)
            c->pat[n++] = **sp;
        (*sp)++;
    }
    if (**sp != delim)
        return -1;
    c->pat[n] = '\0';
    (*sp)++;
    n = 0;
    while (**sp != '\0' && **sp != delim) {
        if (**sp == '\\' && (*sp)[1] != '\0') {
            char nx = (*sp)[1];
            if (nx == delim) {
                if (n < SED_REPL - 1) c->repl[n++] = nx;
            } else {
                if (n < SED_REPL - 2) {
                    c->repl[n++] = '\\';
                    c->repl[n++] = nx;
                }
            }
            *sp += 2;
            continue;
        }
        if (n < SED_REPL - 1)
            c->repl[n++] = **sp;
        (*sp)++;
    }
    if (**sp != delim)
        return -1;
    c->repl[n] = '\0';
    (*sp)++;
    while (**sp == 'g' || **sp == 'p' || **sp == ' ' || **sp == '\t') {
        if (**sp == 'g') c->global = 1;
        else if (**sp == 'p') c->print = 1;
        (*sp)++;
    }
    c->op = 's';
    return 0;
}

static int parse_script(const char *script, struct sed_prog *p)
{
    p->n = 0;
    const char *s = script;
    for (;;) {
        while (*s == ';' || *s == '\n' || *s == '\r' ||
               *s == ' ' || *s == '\t')
            s++;
        if (*s == '\0')
            break;
        if (p->n >= SED_CMD_MAX)
            return -1;
        if (parse_one(&s, &p->cmds[p->n]) != 0)
            return -1;
        p->n++;
    }
    return p->n > 0 ? 0 : -1;
}

static int addr_match(const struct sed_addr *a, int lineno, int is_last,
                      const char *text)
{
    if (a->type == A_NONE)
        return 1;
    if (a->type == A_LINE)
        return lineno == a->num;
    if (a->type == A_LAST)
        return is_last;
    int ms = 0, me = 0;
    return ur_bre_search(text, a->re, 0, 0, &ms, &me);
}

static int command_applies(struct sed_cmd *c, int lineno, int is_last,
                           const char *text)
{
    int in = 0;
    if (c->a1.type == A_NONE) {
        in = 1;
    } else if (c->a2.type == A_NONE) {
        in = addr_match(&c->a1, lineno, is_last, text);
    } else if (!c->active) {
        if (addr_match(&c->a1, lineno, is_last, text)) {
            in = 1;
            if (!addr_match(&c->a2, lineno, is_last, text))
                c->active = 1;
        }
    } else {
        in = 1;
        if (addr_match(&c->a2, lineno, is_last, text))
            c->active = 0;
    }
    if (c->negate)
        in = !in;
    return in;
}

/* Apply one s/// command to line; returns 1 when something changed. */
static int apply_sub(const struct sed_cmd *c, const char *line, char *out,
                     int cap)
{
    int len = (int)wc_strlen(line);
    int o = 0, pos = 0, from = 0, changed = 0;
    while (from <= len) {
        int ms = 0, me = 0;
        if (!ur_bre_search(line, c->pat, 0, from, &ms, &me))
            break;
        while (pos < ms && o < cap - 1)
            out[o++] = line[pos++];
        const char *r = c->repl;
        while (*r != '\0') {
            if (*r == '&') {
                for (int k = ms; k < me && o < cap - 1; k++)
                    out[o++] = line[k];
                r++;
            } else if (*r == '\\' && r[1] != '\0') {
                r++;
                if (o < cap - 1)
                    out[o++] = *r;
                r++;
            } else {
                if (o < cap - 1)
                    out[o++] = *r;
                r++;
            }
        }
        changed = 1;
        pos = me;
        if (!c->global)
            break;
        if (me == ms) {
            if (pos < len && o < cap - 1)
                out[o++] = line[pos];
            pos++;
            from = pos;
        } else {
            from = me;
        }
    }
    while (pos < len && o < cap - 1)
        out[o++] = line[pos++];
    out[o] = '\0';
    return changed;
}

static int sed_stream(long fd, struct sed_prog *p, int quiet)
{
    struct ut_reader r;
    char cur[UT_LINE_MAX], next[UT_LINE_MAX], work[UT_LINE_MAX];
    char out[UT_LINE_MAX * 2];
    ut_reader_init(&r, fd);
    int have = ut_getline(&r, cur, sizeof cur);
    int lineno = 0;
    while (have) {
        lineno++;
        int has_next = ut_getline(&r, next, sizeof next);
        int is_last = !has_next;
        int n = 0;
        while (cur[n] != '\0') { work[n] = cur[n]; n++; }
        work[n] = '\0';
        int deleted = 0, quit = 0;
        for (int ci = 0; ci < p->n; ci++) {
            struct sed_cmd *c = &p->cmds[ci];
            if (!command_applies(c, lineno, is_last, work))
                continue;
            if (c->op == 'd') {
                deleted = 1;
                break;
            }
            if (c->op == 'p') {
                put_line(work);
                continue;
            }
            if (c->op == 'q') {
                quit = 1;
                break;
            }
            if (c->op == 's') {
                if (apply_sub(c, work, out, sizeof out)) {
                    n = 0;
                    while (out[n] != '\0') { work[n] = out[n]; n++; }
                    work[n] = '\0';
                    if (c->print)
                        put_line(work);
                }
                continue;
            }
        }
        if (!deleted && !quiet)
            put_line(work);
        if (quit)
            break;
        have = has_next;
        if (has_next) {
            n = 0;
            while (next[n] != '\0') { cur[n] = next[n]; n++; }
            cur[n] = '\0';
        }
    }
    return 0;
}

static void append_script(char *buf, int cap, const char *s)
{
    int n = (int)wc_strlen(buf);
    if (n > 0 && n < cap - 1)
        buf[n++] = '\n';
    for (int i = 0; s[i] != '\0' && n < cap - 1; i++)
        buf[n++] = s[i];
    buf[n] = '\0';
}

void _start(int argc, char **argv)
{
    int quiet = 0;
    char scriptbuf[SED_SCRIPT_MAX];
    const char *script = NULL;
    scriptbuf[0] = '\0';
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (wc_streq(argv[i], "-n")) {
            quiet = 1;
            i++;
            continue;
        }
        if (wc_streq(argv[i], "-e") || wc_streq(argv[i], "-ne") ||
            wc_streq(argv[i], "-en")) {
            if (wc_streq(argv[i], "-ne") || wc_streq(argv[i], "-en"))
                quiet = 1;
            if (i + 1 >= argc) {
                ut_err("sed: option -e needs a script\n");
                wc_exit(2);
            }
            append_script(scriptbuf, sizeof scriptbuf, argv[i + 1]);
            script = scriptbuf;
            i += 2;
            continue;
        }
        ut_err2("sed: invalid option '", argv[i]);
        wc_exit(2);
    }
    if (script == NULL) {
        if (i >= argc) {
            wc_puts("usage: sed [-n] [-e] SCRIPT [FILE...]\n");
            wc_exit(2);
        }
        script = argv[i++];
    }
    struct sed_prog p;
    if (parse_script(script, &p) != 0) {
        ut_err("sed: invalid script (addresses + s///, d, p, q)\n");
        wc_exit(2);
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("sed: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        wc_exit(sed_stream(STDIN_FILENO, &p, quiet));
    }
    int rc = 0;
    for (; i < argc; i++) {
        long fd;
        if (wc_streq(argv[i], "-")) {
            if (!wc_stdin_piped()) {
                ut_err("sed: - is stdin, and stdin here is the keyboard\n");
                rc = 1;
                continue;
            }
            fd = STDIN_FILENO;
        } else {
            fd = wc_open(argv[i]);
            if (fd < 0) {
                ut_err2("sed: cannot open '", argv[i]);
                rc = 1;
                continue;
            }
        }
        sed_stream(fd, &p, quiet);
        if (fd != STDIN_FILENO)
            wc_close(fd);
    }
    wc_exit(rc);
}
