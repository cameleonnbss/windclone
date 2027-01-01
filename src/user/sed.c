/* WindClone — /bin/sed: stream editor with addresses and commands.
 * Addresses N, $, /re/, ranges; negation !; commands s///[gpI], d, p, q,
 * a, i, c, y////, r file, w file; options -n and -e (repeatable); BRE
 * patterns via uregex.h (classes, intervals, alternation).
 * SPDX-License-Identifier: MIT */
#include "utools.h"
#include "uregex.h"
#include "locale_user.h"

#define SED_PAT  UR_PAT_MAX
#define SED_REPL 512
#define SED_TEXT 512
#define SED_PATH 160
#define SED_CMD_MAX 48
#define SED_SCRIPT_MAX 4096
#define SED_LINE_MAX 8192
#define SED_HAS_SUFFIX   0x02

enum { A_NONE = 0, A_LINE, A_LAST, A_REGEX };

struct sed_addr {
    int type;
    int num;
    int step;                /* N~M: num is first, step is M (0 = off) */
    char re[SED_PAT];
};

struct sed_cmd {
    struct sed_addr a1, a2;
    int negate;
    char op;                 /* s d p q a i c y r w */
    char pat[SED_PAT];
    char repl[SED_REPL];
    char text[SED_TEXT];
    char filename[SED_PATH];
    int global, print, icase;
    int nth;                 /* s///N: replace only the Nth match (plus g) */
    int ylen;
    int wfd;                 /* opened lazily by w */
    int active;              /* range state */
    int depth;               /* number of enclosing { } blocks */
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

/* Last regular expression seen while parsing: an empty // reuses it (sed). */
static char sed_last_re[SED_PAT];

static void sed_set_last_re(const char *re)
{
    int i = 0;
    while (re[i] != '\0' && i < SED_PAT - 1) { sed_last_re[i] = re[i]; i++; }
    sed_last_re[i] = '\0';
}

static void sed_get_last_re(char *out, int cap)
{
    int i = 0;
    while (sed_last_re[i] != '\0' && i < cap - 1) { out[i] = sed_last_re[i]; i++; }
    out[i] = '\0';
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
    a->step = 0;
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
        if (*s == '~' && s[1] >= '0' && s[1] <= '9') {
            int st = 0;
            s++;
            while (*s >= '0' && *s <= '9') {
                if (st < 1000000) st = st * 10 + (*s - '0');
                s++;
            }
            if (st <= 0)
                return -1;
            a->step = st;
        }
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
        if (*s == '/') {
            /* Empty regex reuses the last one parsed. */
            if (sed_last_re[0] == '\0')
                return -1;
            sed_get_last_re(a->re, SED_PAT);
            a->type = A_REGEX;
            *sp = s + 1;
            return 1;
        }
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
        sed_set_last_re(a->re);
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
    c->wfd = -1;
}

static char sed_unescape(char c)
{
    if (c == 'n') return '\n';
    if (c == 't') return '\t';
    if (c == 'r') return '\r';
    return c;
}

/* Parse one delimited string (for y///) with backslash escapes. */
static int parse_delim_str(const char **sp, char delim, char *out, int cap,
                           int *out_len)
{
    const char *s = *sp;
    int n = 0;
    while (*s != '\0' && *s != delim) {
        if (*s == '\\' && s[1] != '\0') {
            char ch = sed_unescape(s[1]);
            if (n < cap - 1) out[n++] = ch;
            s += 2;
            continue;
        }
        if (n < cap - 1) out[n++] = *s;
        s++;
    }
    if (*s != delim)
        return -1;
    out[n] = '\0';
    if (out_len) *out_len = n;
    *sp = s + 1;
    return 0;
}

/* Text command a/i/c: optional backslash, one leading blank, then up to the
 * end of the script line. */
static int parse_text_arg(const char **sp, char *out, int cap)
{
    const char *s = *sp;
    if (*s == '\\') {
        s++;
        if (*s == '\n') s++;
    } else if (*s == ' ' || *s == '\t') {
        s++;
    }
    int n = 0;
    while (*s != '\0' && *s != '\n' && *s != '\r') {
        if (*s == '\\' && s[1] == '\n') {
            s += 2;
            if (n < cap - 1) out[n++] = '\n';
            continue;
        }
        if (n < cap - 1) out[n++] = *s;
        s++;
    }
    out[n] = '\0';
    *sp = s;
    return 0;
}

static int parse_filename_arg(const char **sp, char *out, int cap)
{
    const char *s = *sp;
    skip_ws(&s);
    int n = 0;
    while (*s != '\0' && *s != '\n' && *s != '\r') {
        if (n < cap - 1) out[n++] = *s;
        s++;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t'))
        n--;
    out[n] = '\0';
    *sp = s;
    return n > 0 ? 0 : -1;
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
    if (op == 'd' || op == 'p' || op == 'q' || op == 'Q' || op == '=' ||
        op == 'l' || op == 'z' || op == 'F' || op == 'h' || op == 'H' ||
        op == 'g' || op == 'G' || op == 'x' || op == 'n' || op == 'N' ||
        op == 'D' || op == 'P' || op == '{' || op == '}') {
        c->op = op;
        (*sp)++;
        return 0;
    }
    if (op == 'a' || op == 'i' || op == 'c') {
        c->op = op;
        (*sp)++;
        return parse_text_arg(sp, c->text, sizeof c->text);
    }
    if (op == 'r' || op == 'w') {
        c->op = op;
        (*sp)++;
        return parse_filename_arg(sp, c->filename, sizeof c->filename);
    }
    if (op == 'y') {
        (*sp)++;
        char delim = **sp;
        if (delim == '\0' || delim == '\\' || delim == '\n')
            return -1;
        (*sp)++;
        int n1 = 0, n2 = 0;
        if (parse_delim_str(sp, delim, c->pat, SED_PAT, &n1) != 0)
            return -1;
        if (parse_delim_str(sp, delim, c->repl, sizeof c->repl, &n2) != 0)
            return -1;
        /* byte counts must match in C mode; in UTF-8 mode the code point
         * counts are checked after parsing (see _start) */
        if (!ur_get_utf8() && n1 != n2)
            return -1;
        c->ylen = n1;
        c->op = 'y';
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
    if (c->pat[0] == '\0') {
        if (sed_last_re[0] == '\0')
            return -1;
        sed_get_last_re(c->pat, SED_PAT);
    } else {
        sed_set_last_re(c->pat);
    }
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
    while (**sp == 'g' || **sp == 'p' || **sp == 'I' || **sp == 'i' ||
           **sp == ' ' || **sp == '\t' ||
           (**sp >= '0' && **sp <= '9')) {
        if (**sp == 'g') c->global = 1;
        else if (**sp == 'p') c->print = 1;
        else if (**sp == 'I' || **sp == 'i') c->icase = 1;
        else if (**sp >= '0' && **sp <= '9') {
            if (c->nth < 100000)
                c->nth = c->nth * 10 + (**sp - '0');
        }
        (*sp)++;
    }
    if (c->nth == 0)
        c->nth = 1;
    c->op = 's';
    return 0;
}

static int parse_script(const char *script, struct sed_prog *p)
{
    p->n = 0;
    sed_last_re[0] = '\0';
    int depth = 0;
    const char *s = script;
    for (;;) {
        while (*s == ';' || *s == '\n' || *s == '\r' ||
               *s == ' ' || *s == '\t')
            s++;
        if (*s == '#') {
            while (*s != '\0' && *s != '\n')
                s++;
            continue;
        }
        if (*s == '\0')
            break;
        if (p->n >= SED_CMD_MAX)
            return -1;
        if (parse_one(&s, &p->cmds[p->n]) != 0)
            return -1;
        char op = p->cmds[p->n].op;
        if (op == '{') {
            p->cmds[p->n].depth = depth;
            depth++;
            if (depth >= 16)
                return -1;
        } else if (op == '}') {
            if (depth <= 0)
                return -1;
            depth--;
            p->cmds[p->n].depth = depth;
        } else {
            p->cmds[p->n].depth = depth;
        }
        p->n++;
    }
    if (depth != 0)
        return -1;
    return p->n > 0 ? 0 : -1;
}

static int addr_match(const struct sed_addr *a, int lineno, int is_last,
                      const char *text)
{
    if (a->type == A_NONE)
        return 1;
    if (a->type == A_LINE) {
        if (a->step > 0) {
            if (a->num == 0)
                return lineno % a->step == 0;
            return lineno >= a->num && (lineno - a->num) % a->step == 0;
        }
        return lineno == a->num;
    }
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
            /* POSIX: a regex second address is not tested on the same line
             * that opened the range; a numeric one can close it at once. */
            if (c->a2.type == A_REGEX)
                c->active = 1;
            else if (!addr_match(&c->a2, lineno, is_last, text))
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
    int occur = 0;
    while (from <= len) {
        int ms = 0, me = 0;
        int caps[10][2];
        if (!ur_bre_search_cap(line, c->pat, c->icase, from, &ms, &me, caps))
            break;
        occur++;
        if (occur < c->nth) {
            while (pos < me && o < cap - 1)
                out[o++] = line[pos++];
            if (me == ms) {
                if (pos < len) {
                    int cl = 1;
                    if (ur_get_utf8()) {
                        int cp;
                        cl = lu_decode(line + pos, &cp);
                    }
                    if (pos + cl > len)
                        cl = len - pos;
                    for (int k = 0; k < cl; k++)
                        if (o < cap - 1)
                            out[o++] = line[pos + k];
                    pos += cl;
                }
                from = pos < len ? pos : len + 1;
            } else {
                from = me;
            }
            continue;
        }
        while (pos < ms && o < cap - 1)
            out[o++] = line[pos++];
        const char *r = c->repl;
        while (*r != '\0') {
            if (*r == '&') {
                for (int k = ms; k < me && o < cap - 1; k++)
                    out[o++] = line[k];
                r++;
            } else if (*r == '\\' && r[1] >= '1' && r[1] <= '9') {
                int g = r[1] - '0';
                if (caps[g][0] >= 0 && caps[g][1] >= caps[g][0]) {
                    for (int k = caps[g][0]; k < caps[g][1] && o < cap - 1; k++)
                        out[o++] = line[k];
                }
                r += 2;
            } else if (*r == '\\' && r[1] != '\0') {
                r++;
                char e = *r;
                if (e == 'n') e = '\n';
                else if (e == 't') e = '\t';
                else if (e == 'r') e = '\r';
                if (o < cap - 1)
                    out[o++] = e;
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
            if (pos < len) {
                int cl = 1;
                if (ur_get_utf8()) {
                    int cp;
                    cl = lu_decode(line + pos, &cp);
                }
                if (pos + cl > len)
                    cl = len - pos;
                for (int k = 0; k < cl; k++) {
                    if (o < cap - 1)
                        out[o++] = line[pos + k];
                }
                pos += cl;
            }
            from = pos < len ? pos : len + 1;
        } else {
            from = me;
        }
    }
    while (pos < len && o < cap - 1)
        out[o++] = line[pos++];
    out[o] = '\0';
    return changed;
}

/* l command: escape bytes and wrap long output with a trailing backslash. */
static void sed_put_escaped(const char *line, int width)
{
    static char obuf[SED_LINE_MAX * 4];
    int o = 0;
    int col = 0;
    for (int i = 0; line[i] != '\0'; i++) {
        unsigned char ch = (unsigned char)line[i];
        char tmp[8];
        int tn = 0;
        if (ch == '\\') { tmp[0] = '\\'; tmp[1] = '\\'; tn = 2; }
        else if (ch == '\n') { tmp[0] = '\\'; tmp[1] = 'n'; tn = 2; }
        else if (ch == '\t') { tmp[0] = '\\'; tmp[1] = 't'; tn = 2; }
        else if (ch == '\r') { tmp[0] = '\\'; tmp[1] = 'r'; tn = 2; }
        else if (ch >= 32 && ch < 127) { tmp[0] = (char)ch; tn = 1; }
        else {
            tmp[0] = '\\';
            tmp[1] = (char)('0' + ((ch >> 6) & 7));
            tmp[2] = (char)('0' + ((ch >> 3) & 7));
            tmp[3] = (char)('0' + (ch & 7));
            tn = 4;
        }
        if (width > 0 && col + tn > width - 1) {
            obuf[o++] = '\\';
            obuf[o++] = '\n';
            col = 0;
        }
        for (int k = 0; k < tn && o < (int)sizeof obuf - 4; k++)
            obuf[o++] = tmp[k];
        col += tn;
    }
    obuf[o++] = '$';
    obuf[o++] = '\n';
    wc_write(STDOUT_FILENO, obuf, (unsigned long)o);
}

static void sed_print_file(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0)
        return;
    for (;;) {
        char buf[256];
        long n = wc_read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        wc_write(STDOUT_FILENO, buf, (unsigned long)n);
    }
    wc_close(fd);
}

static void sed_write_line(struct sed_cmd *c, const char *line)
{
    if (c->filename[0] == '\0')
        return;
    if (c->wfd < 0) {
        long fd = wc_open_flags(c->filename,
                                WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            return;
        c->wfd = (int)fd;
    }
    wc_write(c->wfd, line, wc_strlen(line));
    wc_write(c->wfd, "\n", 1);
}

static void sed_copy(char *dst, int cap, const char *src)
{
    int k = 0;
    while (src[k] != '\0' && k < cap - 1) { dst[k] = src[k]; k++; }
    dst[k] = '\0';
}

static int sed_stream(long fd, struct sed_prog *p, int quiet, const char *name)
{
    struct ut_reader r;
    static char cur[SED_LINE_MAX], next[SED_LINE_MAX], work[SED_LINE_MAX];
    static char out[SED_LINE_MAX * 2];
    static char hold[SED_LINE_MAX];
    hold[0] = '\0';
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
        const char *appends[SED_CMD_MAX];
        const char *append_files[SED_CMD_MAX];
        int nappend = 0, nappendf = 0;
        int block_active[16];
        for (int bi = 0; bi < 16; bi++)
            block_active[bi] = 0;
        int deleted = 0, quit = 0;
again:
        for (int ci = 0; ci < p->n; ci++) {
            struct sed_cmd *c = &p->cmds[ci];
            if (c->op == '{') {
                int parent = c->depth > 0 ? block_active[c->depth - 1] : 1;
                int on = parent && command_applies(c, lineno, is_last, work);
                block_active[c->depth] = on;
                continue;
            }
            if (c->op == '}') {
                if (c->depth >= 0)
                    block_active[c->depth] = 0;
                continue;
            }
            if (c->depth > 0 && !block_active[c->depth - 1])
                continue;
            if (!command_applies(c, lineno, is_last, work))
                continue;
            if (c->op == 'n') {
                if (!quiet)
                    put_line(work);
                if (!has_next) {
                    quit = 1;
                    deleted = 1;
                    break;
                }
                lineno++;
                sed_copy(work, (int)sizeof work, next);
                has_next = ut_getline(&r, next, sizeof next);
                is_last = !has_next;
                continue;
            }
            if (c->op == 'N') {
                if (!has_next) {
                    quit = 1;
                    break;
                }
                int wl = (int)wc_strlen(work);
                if (wl < SED_LINE_MAX - 2)
                    work[wl++] = '\n';
                int k = 0;
                while (next[k] != '\0' && wl < SED_LINE_MAX - 1)
                    work[wl++] = next[k++];
                work[wl] = '\0';
                lineno++;
                has_next = ut_getline(&r, next, sizeof next);
                is_last = !has_next;
                continue;
            }
            if (c->op == 'P') {
                char up[SED_LINE_MAX];
                int k = 0;
                while (work[k] != '\0' && work[k] != '\n') {
                    up[k] = work[k];
                    k++;
                }
                up[k] = '\0';
                put_line(up);
                continue;
            }
            if (c->op == 'D') {
                const char *nl = 0;
                for (int k = 0; work[k] != '\0'; k++)
                    if (work[k] == '\n') { nl = work + k + 1; break; }
                if (nl == 0) {
                    deleted = 1;
                    break;
                }
                sed_copy(work, (int)sizeof work, nl);
                deleted = 0;
                nappend = 0;
                nappendf = 0;
                goto again;
            }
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
            if (c->op == 'Q') {
                quit = 1;
                deleted = 1;
                break;
            }
            if (c->op == '=') {
                char nb[24];
                int nl = 0;
                long v = lineno;
                char t[24];
                int tl = 0;
                if (v == 0) t[tl++] = '0';
                while (v > 0 && tl < 23) { t[tl++] = (char)('0' + v % 10); v /= 10; }
                while (tl > 0) nb[nl++] = t[--tl];
                nb[nl++] = '\n';
                wc_write(STDOUT_FILENO, nb, (unsigned long)nl);
                continue;
            }
            if (c->op == 'l') {
                sed_put_escaped(work, 70);
                continue;
            }
            if (c->op == 'z') {
                work[0] = '\0';
                continue;
            }
            if (c->op == 'F') {
                const char *fn = name ? name : "-";
                put_line(fn);
                continue;
            }
            if (c->op == 'h' || c->op == 'H') {
                int hl = (int)wc_strlen(hold);
                int wl = (int)wc_strlen(work);
                if (c->op == 'h') {
                    hl = 0;
                } else if (hl < SED_LINE_MAX - 1) {
                    hold[hl++] = '\n';
                }
                if (hl + wl > SED_LINE_MAX - 1)
                    wl = SED_LINE_MAX - 1 - hl;
                for (int k = 0; k < wl; k++)
                    hold[hl + k] = work[k];
                hold[hl + wl] = '\0';
                continue;
            }
            if (c->op == 'g' || c->op == 'G') {
                int hl = (int)wc_strlen(hold);
                int wl = (int)wc_strlen(work);
                if (c->op == 'g') {
                    wl = 0;
                } else if (wl < SED_LINE_MAX - 1) {
                    work[wl++] = '\n';
                }
                if (wl + hl > SED_LINE_MAX - 1)
                    hl = SED_LINE_MAX - 1 - wl;
                for (int k = 0; k < hl; k++)
                    work[wl + k] = hold[k];
                work[wl + hl] = '\0';
                continue;
            }
            if (c->op == 'x') {
                int wl = (int)wc_strlen(work);
                int hl = (int)wc_strlen(hold);
                for (int k = 0; k <= hl && k < SED_LINE_MAX; k++)
                    out[k] = hold[k];
                for (int k = 0; k <= wl && k < SED_LINE_MAX; k++)
                    hold[k] = work[k];
                for (int k = 0; k <= hl && k < SED_LINE_MAX; k++)
                    work[k] = out[k];
                work[hl] = '\0';
                hold[wl] = '\0';
                continue;
            }
            if (c->op == 'i') {
                put_line(c->text);
                continue;
            }
            if (c->op == 'a') {
                if (nappend < SED_CMD_MAX)
                    appends[nappend++] = c->text;
                continue;
            }
            if (c->op == 'c') {
                deleted = 1;
                put_line(c->text);
                break;
            }
            if (c->op == 'r') {
                if (nappendf < SED_CMD_MAX)
                    append_files[nappendf++] = c->filename;
                continue;
            }
            if (c->op == 'w') {
                sed_write_line(c, work);
                continue;
            }
            if (c->op == 'y') {
                if (ur_get_utf8()) {
                    /* Transliterate whole code points: accented letters and
                     * multi-byte sources are matched as characters. */
                    char ybuf[UT_LINE_MAX];
                    int yo = 0;
                    const char *yp = work;
                    while (*yp != '\0' && yo < (int)sizeof ybuf - 4) {
                        int cp;
                        const char *q = yp;
                        yp += lu_decode(yp, &cp);
                        int repl = -1;
                        const char *ps = c->pat, *rs = c->repl;
                        while (*ps != '\0' && *rs != '\0') {
                            int pc, rc;
                            ps += lu_decode(ps, &pc);
                            rs += lu_decode(rs, &rc);
                            if (pc == cp) {
                                repl = rc;
                                break;
                            }
                        }
                        if (repl >= 0) {
                            char enc[4];
                            int el = lu_encode(repl, enc);
                            for (int k = 0; k < el && yo < (int)sizeof ybuf - 1; k++)
                                ybuf[yo++] = enc[k];
                        } else {
                            for (const char *r = q; r < yp && yo < (int)sizeof ybuf - 1; r++)
                                ybuf[yo++] = *r;
                        }
                    }
                    ybuf[yo] = '\0';
                    for (int k = 0; k <= yo; k++)
                        work[k] = ybuf[k];
                } else {
                    for (int k = 0; work[k] != '\0'; k++)
                        for (int j = 0; j < c->ylen; j++)
                            if (work[k] == c->pat[j]) {
                                work[k] = c->repl[j];
                                break;
                            }
                }
                continue;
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
        for (int k = 0; k < nappend; k++)
            put_line(appends[k]);
        for (int k = 0; k < nappendf; k++)
            sed_print_file(append_files[k]);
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

static int read_script_file(const char *path, char *buf, int cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return -1;
    int n = (int)wc_strlen(buf);
    if (n > 0 && n < cap - 1)
        buf[n++] = '\n';
    for (;;) {
        char tmp[128];
        long k = wc_read(fd, tmp, sizeof tmp);
        if (k <= 0)
            break;
        for (long j = 0; j < k && n < cap - 1; j++)
            buf[n++] = tmp[j];
        if (n >= cap - 1)
            break;
    }
    wc_close(fd);
    if (n > 0 && buf[n - 1] != '\n' && n < cap - 1)
        buf[n++] = '\n';
    buf[n] = '\0';
    return 0;
}

/* sed -i (0.1.595, extended 0.1.722): process the file into a temporary
 * sibling, then move it over the original.  With a suffix (-i.bak) the original
 * is renamed to path+suffix first, GNU style.  The copy is streamed, so the
 * old 256 KiB in-memory ceiling is gone.  Works on tmpfs files; read-only
 * initrd files fail cleanly with an error and the original is untouched. */
static int sed_copy_path(const char *src, const char *dst, unsigned mode, int have_mode)
{
    long in = wc_open(src);
    if (in < 0)
        return -1;
    long out = wc_open_flags(dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        wc_close(in);
        return -1;
    }
    int ok = 0;
    char buf[4096];
    for (;;) {
        long r = wc_read(in, buf, sizeof buf);
        if (r == 0)
            break;
        if (r < 0) { ok = -1; break; }
        long off = 0;
        while (off < r) {
            long w = wc_write(out, buf + off, (unsigned long)(r - off));
            if (w <= 0) { ok = -1; break; }
            off += w;
        }
        if (ok != 0)
            break;
    }
    wc_close(in);
    wc_close(out);
    if (ok == 0 && have_mode)
        (void)wc_chmod(dst, (long)(mode & 0777u));
    return ok;
}

static int sed_inplace(const char *path, struct sed_prog *p, int quiet,
                       int flags, const char *suffix)
{
    long fd = wc_open(path);
    if (fd < 0) {
        ut_err2("sed: cannot open '", path);
        return 1;
    }
    struct wc_stat st;
    unsigned mode = 0;
    int have_mode = wc_stat(path, &st) == 0 && (st.mode & 0777u) != 0;
    if (have_mode)
        mode = st.mode;
    char tmp[UT_PATH_MAX + 16];
    int n = 0;
    for (int k = 0; path[k] != '\0' && n < (int)sizeof tmp - 16; k++)
        tmp[n++] = path[k];
    const char *suf = ".sedtmp";
    for (int k = 0; suf[k] != '\0'; k++)
        tmp[n++] = suf[k];
    tmp[n] = '\0';
    long out = wc_open_flags(tmp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        wc_close(fd);
        ut_err2("sed: cannot write '", tmp);
        return 1;
    }
    long saved = wc_dup(STDOUT_FILENO);
    wc_dup2(out, STDOUT_FILENO);
    sed_stream(fd, p, quiet, path);
    wc_dup2(saved, STDOUT_FILENO);
    wc_close(saved);
    wc_close(out);
    wc_close(fd);
    int rc = 0;
    if ((flags & SED_HAS_SUFFIX) && suffix != NULL) {
        char bak[UT_PATH_MAX + 64];
        int bn = 0;
        for (int k = 0; path[k] != '\0' && bn < (int)sizeof bak - 2; k++)
            bak[bn++] = path[k];
        for (int k = 0; suffix[k] != '\0' && bn < (int)sizeof bak - 1; k++)
            bak[bn++] = suffix[k];
        bak[bn] = '\0';
        (void)wc_unlink(bak);
        if (wc_rename(path, bak) != 0) {
            ut_err2("sed: cannot back up '", path);
            wc_unlink(tmp);
            return 1;
        }
        if (wc_rename(tmp, path) != 0) {
            if (sed_copy_path(tmp, path, mode, have_mode) != 0) {
                ut_err2("sed: cannot replace '", path);
                rc = 1;
            }
            wc_unlink(tmp);
        } else if (have_mode) {
            (void)wc_chmod(path, (long)(mode & 0777u));
        }
    } else if (sed_copy_path(tmp, path, mode, have_mode) != 0) {
        ut_err2("sed: cannot replace '", path);
        rc = 1;
    }
    wc_unlink(tmp);
    return rc;
}

static int sed_cp_count(const char *s)
{
    int n = 0;
    while (*s != '\0') {
        int cp;
        s += lu_decode(s, &cp);
        n++;
    }
    return n;
}

void _start(int argc, char **argv)
{
    /* Character type from LC_ALL > LC_CTYPE > LANG (UTF-8 or byte mode). */
    char loc[LOC_NAME_MAX];
    loc_env_ctype(loc, (int)sizeof loc);
    ur_set_utf8(loc_utf8_mode(loc));
    int quiet = 0, ere = 0, inplace = 0, inplace_flags = 0;
    char inplace_suffix[64];
    inplace_suffix[0] = '\0';
    char scriptbuf[SED_SCRIPT_MAX];
    const char *script = NULL;
    scriptbuf[0] = '\0';
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (argv[i][1] == '-') {
            ut_err2("sed: invalid option '", argv[i]);
            wc_exit(2);
        }
        /* Cluster of short options: -n, -E/-r, -i[SUFFIX], -e SCRIPT, -f FILE. */
        int j = 1;
        while (argv[i][j] != '\0') {
            char o = argv[i][j++];
            if (o == 'n') { quiet = 1; continue; }
            if (o == 'E' || o == 'r') { ere = 1; continue; }
            if (o == 'i') {
                inplace = 1;
                if (argv[i][j] != '\0') {
                    int k = 0;
                    while (argv[i][j] != '\0' && k < (int)sizeof inplace_suffix - 1)
                        inplace_suffix[k++] = argv[i][j++];
                    inplace_suffix[k] = '\0';
                    inplace_flags |= SED_HAS_SUFFIX;
                }
                continue;
            }
            if (o == 'e' || o == 'f') {
                const char *arg = argv[i][j] != '\0' ? &argv[i][j] : NULL;
                if (arg == NULL) {
                    if (i + 1 >= argc) {
                        ut_err(o == 'e' ? "sed: option -e needs a script\n"
                                        : "sed: option -f needs a file\n");
                        wc_exit(2);
                    }
                    arg = argv[++i];
                }
                if (o == 'e') {
                    append_script(scriptbuf, sizeof scriptbuf, arg);
                } else {
                    if (read_script_file(arg, scriptbuf, sizeof scriptbuf) != 0) {
                        ut_err2("sed: cannot open '", arg);
                        wc_exit(2);
                    }
                }
                script = scriptbuf;
                j = 0;
                break;
            }
            ut_err("sed: invalid option '-");
            wc_write(STDERR_FILENO, &o, 1);
            ut_err("'\n");
            wc_exit(2);
        }
        i++;
    }
    if (script == NULL) {
        if (i >= argc) {
            wc_puts("usage: sed [-n] [-E] [-i[SUFFIX]] [-e SCRIPT] [-f FILE] [SCRIPT] [FILE...]\n");
            wc_exit(2);
        }
        script = argv[i++];
    }
    struct sed_prog p;
    if (parse_script(script, &p) != 0) {
        ut_err("sed: invalid script\n");
        wc_exit(2);
    }
    if (ur_get_utf8()) {
        /* y/// needs the same number of source and target characters. */
        for (int ci = 0; ci < p.n; ci++) {
            if (p.cmds[ci].op == 'y' &&
                sed_cp_count(p.cmds[ci].pat) != sed_cp_count(p.cmds[ci].repl)) {
                ut_err("sed: invalid script\n");
                wc_exit(2);
            }
        }
    }
    if (ere) {
        for (int ci = 0; ci < p.n; ci++) {
            char tmp[SED_PAT * 2];
            if (p.cmds[ci].pat[0] != '\0') {
                ur_ere_to_bre(p.cmds[ci].pat, tmp, sizeof tmp);
                int k = 0;
                while (tmp[k] && k < SED_PAT - 1) { p.cmds[ci].pat[k] = tmp[k]; k++; }
                p.cmds[ci].pat[k] = '\0';
            }
            if (p.cmds[ci].a1.type == A_REGEX) {
                ur_ere_to_bre(p.cmds[ci].a1.re, tmp, sizeof tmp);
                int k = 0;
                while (tmp[k] && k < SED_PAT - 1) { p.cmds[ci].a1.re[k] = tmp[k]; k++; }
                p.cmds[ci].a1.re[k] = '\0';
            }
            if (p.cmds[ci].a2.type == A_REGEX) {
                ur_ere_to_bre(p.cmds[ci].a2.re, tmp, sizeof tmp);
                int k = 0;
                while (tmp[k] && k < SED_PAT - 1) { p.cmds[ci].a2.re[k] = tmp[k]; k++; }
                p.cmds[ci].a2.re[k] = '\0';
            }
        }
    }
    int files = argc - i;
    if (files <= 0) {
        if (!wc_stdin_piped()) {
            ut_err("sed: no input files, and stdin here is the keyboard\n");
            wc_exit(2);
        }
        wc_exit(sed_stream(STDIN_FILENO, &p, quiet, "-"));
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
            if (inplace) {
                if (sed_inplace(argv[i], &p, quiet, inplace_flags,
                                inplace_suffix[0] ? inplace_suffix : NULL) != 0)
                    rc = 1;
                continue;
            }
            fd = wc_open(argv[i]);
            if (fd < 0) {
                ut_err2("sed: cannot open '", argv[i]);
                rc = 1;
                continue;
            }
        }
        if (inplace) {
            if (fd == STDIN_FILENO) {
                ut_err("sed: -i needs a file, not stdin\n");
                rc = 1;
            } else {
                wc_close(fd);
                if (sed_inplace(argv[i], &p, quiet, inplace_flags,
                                inplace_suffix[0] ? inplace_suffix : NULL) != 0)
                    rc = 1;
            }
            continue;
        }
        sed_stream(fd, &p, quiet, argv[i]);
        if (fd != STDIN_FILENO)
            wc_close(fd);
    }
    wc_exit(rc);
}
