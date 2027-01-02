/* WindClone — /bin/sh: a POSIX-style shell in freestanding C (0.1.593).
 *
 * Language:
 *   if / elif / else / fi, for .. in .. do .. done, while, until,
 *   case .. in pat) .. ;; esac, brace groups { }, subshells ( ),
 *   functions name() { ... } with $1..$9, $@, $#, $*, $?, $$, $!, $0,
 *   local, return, break, continue, shift, set -e, exit, trap, eval,
 *   . / source, command substitution $(...) and `...`, arithmetic $((...)),
 *   ${VAR:-def} ${VAR:=def} ${VAR:?msg} ${VAR:+alt} ${VAR#pat} ${VAR##pat}
 *   ${VAR%pat} ${VAR%%pat} ${#VAR}, single/double quoting, globbing,
 *   > >> < 2> 2>> 2>&1 pipes, && || ; & background, job control,
 *   builtins: cd pwd export unset echo exit return break continue local set
 *   shift source eval trap true false : umask jobs fg bg wait, plus
 *   alias/unalias, type, command, exec and set -o pipefail (0.1.606);
 *   field splitting follows IFS
 *
 * Modes: sh -c "script", sh script, or interactive / stdin script.
 * No malloc, no libc: fixed static pools sized for shell scripts.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "sh_core.h"
#include "locale_core.h"
#include "passwd_core.h"
#include <stddef.h>
#include "uregex.h"

#define SH_SCRIPT_MAX  32768
#define SH_WORD_MAX    1024
#define SH_FIELD_MAX   4096
#define SH_ARGS_MAX    32
#define SH_MAX_FIELDS  24
#define SH_MAX_STAGES  8
#define SH_LINE_MAX    8192

#define VAR_MAX        256
#define VAR_NAME       32
#define VAR_VALUE      4096
#define ENV_LINE_MAX   131

#define SH_MAX_POS     16
#define SH_PARAM_MAX   384
#define SH_FUNC_MAX    32
#define SH_FUNC_DEPTH  8
#define SH_LOCAL_MAX   128

#define SH_MAX_NODES   3072
#define SH_MAX_SCMDS   768
#define SH_MAX_LISTS   64
#define SH_LIST_ITEMS  512
#define SH_MAX_WLISTS  64
#define SH_WLISTS_MAX  32
#define SH_MAX_CITEMS  128
#define SH_CITEM_PATS  8
#define SH_MAX_GREDIRS 1536
#define SH_SPOOL_SIZE  196608

/* tokens */
enum {
    T_EOF = 0, T_WORD, T_SEMI, T_PIPE, T_PIPEAMP, T_AND, T_OR, T_BG,
    T_LT, T_GT, T_GTGT, T_2GT, T_2GTGT, T_2GTA1, T_GTA2, T_HERESTR,
    T_FDUP, T_FDREDIR, T_LPAREN, T_RPAREN, T_DSEMI,
};

/* AST node kinds */
enum {
    N_SIMPLE = 1, N_PIPE, N_AND, N_OR, N_LIST, N_BG, N_IF, N_WHILE,
    N_FOR, N_SELECT, N_CASE, N_FUNC, N_BRACE, N_SUBSHELL, N_REDIR, N_NOT,
    N_DBRACKET,
};

/* redirection kinds */
enum {
    R_IN = 1, R_OUT, R_APPEND, R_ERR, R_ERRAPPEND, R_ERRTOOUT, R_OUTTOERR,
    R_HERESTR, R_DUP,
};

struct sh_token {
    int type;
    int quoted;
    int line;
    char raw[SH_WORD_MAX];
};

struct sh_var {
    int used;
    int exported;
    char name[VAR_NAME];
    char val[VAR_VALUE];
};

struct node {
    int type;
    int a, b, c, d;
    int next;
    int line;
};

struct scmd {
    int nw;
    int woff[SH_ARGS_MAX + 8];
    int nr;
    int roff;
};

struct wlist {
    int n;
    int off[SH_WLISTS_MAX];
};

struct citem {
    int npat;
    int pat[SH_CITEM_PATS];
    int body;
};

struct gredir {
    int type;
    int fd;          /* target descriptor for file redirections */
    int target;      /* spool offset of raw target, or -1 */
    int dup_from;    /* N>&M: source descriptor */
    int dup_to;      /* N>&M: destination descriptor */
};

struct listpool {
    int n;
    int items[SH_LIST_ITEMS];
};

/* --- global state ----------------------------------------------------- */

static struct node nodes[SH_MAX_NODES];
static unsigned char node_pipe_err[SH_MAX_NODES];
static int nnodes = 1;
static struct scmd scmds[SH_MAX_SCMDS];
static int nscmds;
static struct listpool lsts[SH_MAX_LISTS];
static int nlsts;
static struct wlist wlists[SH_MAX_WLISTS];
static int nwlists;
static struct citem citems[SH_MAX_CITEMS];
static int ncitems;

#define SH_DB_EXPR_MAX 64
#define SH_DB_TOK_MAX  32
struct sh_dbexpr { int n; int off[SH_DB_TOK_MAX]; };
static struct sh_dbexpr dbexprs[SH_DB_EXPR_MAX];
static int ndbexprs;
static struct gredir gredirs[SH_MAX_GREDIRS];
static int ngredirs;
static char spool[SH_SPOOL_SIZE];
static int nspool;

static struct sh_var vars[VAR_MAX];
static char env_store[VAR_MAX][ENV_LINE_MAX + 2];
static char *env_ptrs[VAR_MAX + 1];
static char filebuf[SH_SCRIPT_MAX + 1];

static int last_status;
static int current_lineno = 1;
static int shell_exit_flag;
static int shell_exit_code;
static int in_child_process;
static int direct_exec_simple;
static const char *shell_name = "sh";
static long shell_pid;
static int interactive_shell;
static long shell_pgid;
static long last_bg_pid;

static int errexit;
static int pipefail_flag;
static int nounset_flag;
static int noglob_flag;
static int xtrace_flag;

#define SH_ALIAS_MAX 32
struct sh_alias {
    int used;
    char name[VAR_NAME];
    char val[SH_FIELD_MAX];
};
static struct sh_alias aliases[SH_ALIAS_MAX];
static int alias_find(const char *name)
{
    for (int i = 0; i < SH_ALIAS_MAX; i++)
        if (aliases[i].used && wc_streq(aliases[i].name, name))
            return i;
    return -1;
}
static int alias_set(const char *name, const char *val)
{
    if (name == 0 || name[0] == '\0' || wc_strlen(name) >= VAR_NAME)
        return -1;
    int i = alias_find(name);
    if (i < 0) {
        for (int k = 0; k < SH_ALIAS_MAX; k++)
            if (!aliases[k].used) { i = k; break; }
        if (i < 0)
            return -1;
        aliases[i].used = 1;
        int nn = 0;
        while (name[nn] != '\0' && nn < VAR_NAME - 1) { aliases[i].name[nn] = name[nn]; nn++; }
        aliases[i].name[nn] = '\0';
    }
    int vn = 0;
    while (val[vn] != '\0' && vn < SH_FIELD_MAX - 1) { aliases[i].val[vn] = val[vn]; vn++; }
    aliases[i].val[vn] = '\0';
    return 0;
}
static void alias_remove(const char *name)
{
    int i = alias_find(name);
    if (i >= 0) {
        aliases[i].used = 0;
        aliases[i].name[0] = '\0';
        aliases[i].val[0] = '\0';
    }
}
/* Resolve a leading alias, following chains of alias names up to depth 8. */
static int alias_lookup_resolve(const char *name, char *out, int cap, int depth)
{
    int i = alias_find(name);
    if (i < 0 || depth >= 8)
        return 0;
    const char *v = aliases[i].val;
    int tl = 0;
    while (v[tl] != '\0' && v[tl] != ' ' && v[tl] != '\t' && v[tl] != '\n')
        tl++;
    if (tl > 0 && tl < VAR_NAME && v[tl] != '\0') {
        char first[VAR_NAME];
        for (int k = 0; k < tl; k++) first[k] = v[k];
        first[tl] = '\0';
        char sub[SH_FIELD_MAX];
        if (alias_lookup_resolve(first, sub, (int)sizeof sub, depth + 1)) {
            int o = 0;
            while (sub[o] != '\0' && o < cap - 1) { out[o] = sub[o]; o++; }
            const char *rest = v + tl;
            while (*rest != '\0' && o < cap - 1) out[o++] = *rest++;
            out[o] = '\0';
            return 1;
        }
    }
    int o = 0;
    while (v[o] != '\0' && o < cap - 1) { out[o] = v[o]; o++; }
    out[o] = '\0';
    return 1;
}

static int break_count;
static int continue_count;
static int return_flag;
static int return_code;
static int func_depth;
static int loop_depth;

/* positional parameters and function call frames */
static int npos;
static char pos_params[SH_MAX_POS][SH_PARAM_MAX];
struct pos_save {
    int npos;
    char params[SH_MAX_POS][SH_PARAM_MAX];
};
static struct pos_save pos_stack[SH_FUNC_DEPTH];

struct local_save {
    int used;
    int exported;
    char name[VAR_NAME];
    char val[VAR_VALUE];
};
static struct local_save locals[SH_LOCAL_MAX];
static int nlocals;
static int local_base[SH_FUNC_DEPTH];

struct sh_func {
    int used;
    int body;
    char name[VAR_NAME];
};
static struct sh_func funcs[SH_FUNC_MAX];

static char trap_exit[SH_WORD_MAX];
static char trap_int[SH_WORD_MAX];
static char trap_term[SH_WORD_MAX];
static char trap_hup[SH_WORD_MAX];
static int trap_hup_ign, trap_int_ign, trap_term_ign;
static volatile int sig_pending;
static int andor_skipped;

#define SH_JOB_MAX 8
struct sh_job {
    int used;
    int pgid;
    int pids[SH_MAX_STAGES];
    int npids;
    int reaped;
    int done;
    int stopped;
    int stop_sig;
    int last_code;
    char cmd[80];
};
static struct sh_job jobs[SH_JOB_MAX];
static int status_from_code(int code);

/* reusable expansion buffers (single-threaded per process) */
struct xw {
    int n;
    struct { char s[SH_FIELD_MAX]; int glob; } f[SH_MAX_FIELDS];
};

#define SH_LOOP_POOL 8
#define SH_SINGLE_XW_POOL 8
static struct xw xw_tmp;
static struct xw single_xw_pool[SH_SINGLE_XW_POOL];
static int single_xw_depth;
static char loop_values_pool[SH_LOOP_POOL][64][SH_FIELD_MAX];
static int loop_values_depth;
static char argstore[SH_ARGS_MAX][SH_FIELD_MAX];
static char redir_targets[8][SH_FIELD_MAX];
static int herestr_seq;
static char csub_buf[6144];
static char split_buf[SH_MAX_FIELDS][SH_FIELD_MAX];
static char scratch[SH_SCRIPT_MAX + 1];

/* --- small helpers ---------------------------------------------------- */

static void out_str(long fd, const char *s)
{
    wc_write(fd, s, wc_strlen(s));
}

static void err_str(const char *s)
{
    out_str(STDERR_FILENO, s);
}

static void err2(const char *a, const char *b, const char *c)
{
    err_str(a);
    if (b) err_str(b);
    if (c) err_str(c);
    err_str("\n");
}

static const char *sh_errno_text(long e)
{
    if (e == WC_EACCES) return "Permission denied";
    if (e == WC_ENOENT) return "No such file or directory";
    if (e == WC_EISDIR) return "Is a directory";
    if (e == WC_ENOTDIR) return "Not a directory";
    if (e == WC_EPERM) return "Operation not permitted";
    if (e == WC_ENOSPC) return "No space left on device";
    if (e == WC_EROFS) return "Read-only file system";
    return "error";
}

static int sh_isdigit(int c) { return c >= '0' && c <= '9'; }
static int sh_isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int sh_isalnum(int c) { return sh_isalpha(c) || sh_isdigit(c); }
static int sh_isname_start(int c) { return sh_isalpha(c) || c == '_'; }
static int sh_isname(int c) { return sh_isalnum(c) || c == '_'; }

static const char *find_ch(const char *s, char c)
{
    while (*s != '\0') {
        if (*s == c)
            return s;
        s++;
    }
    return 0;
}

static void copy_bounded(char *dst, int cap, const char *src)
{
    int i = 0;
    if (cap <= 0)
        return;
    if (src != 0)
        while (src[i] != '\0' && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    dst[i] = '\0';
}

static void app_ch(char *out, int *o, int cap, char c)
{
    if (*o + 1 < cap)
        out[(*o)++] = c;
}

static void app_strn(char *out, int *o, int cap, const char *s)
{
    while (s != 0 && *s != '\0')
        app_ch(out, o, cap, *s++);
}

static void app_num(char *out, int *o, int cap, long v)
{
    char d[24];
    int n = 0;
    unsigned long u;
    if (v < 0) {
        app_ch(out, o, cap, '-');
        u = 0UL - (unsigned long)v;
    } else {
        u = (unsigned long)v;
    }
    if (u == 0) {
        app_ch(out, o, cap, '0');
        return;
    }
    while (u > 0 && n < 24) {
        d[n++] = (char)('0' + (u % 10));
        u /= 10;
    }
    while (n > 0)
        app_ch(out, o, cap, d[--n]);
}

static long parse_long(const char *s)
{
    long v = 0;
    int sign = 1;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (sh_isdigit((unsigned char)*s)) {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v * sign;
}

/* --- variables -------------------------------------------------------- */

static int var_find(const char *name)
{
    for (int i = 0; i < VAR_MAX; i++) {
        if (vars[i].used && wc_streq(vars[i].name, name))
            return i;
    }
    return -1;
}

static const char *var_get(const char *name)
{
    int i = var_find(name);
    return i >= 0 ? vars[i].val : 0;
}

/* Character-type locale for pattern matching: LC_ALL > LC_CTYPE > LANG,
 * canonicalized by the shared locale engine.  C/POSIX stays byte mode. */
static int sh_utf8_mode(void)
{
    const char *v = var_get("LC_ALL");
    if (v == 0 || v[0] == '\0')
        v = var_get("LC_CTYPE");
    if (v == 0 || v[0] == '\0')
        v = var_get("LANG");
    char canon[LOC_NAME_MAX];
    if (v == 0 || !loc_canon(v, canon, (int)sizeof canon))
        return 0;
    return lu_utf8_locale(canon);
}

static int var_set(const char *name, const char *val, int export_it)
{
    if (name == 0 || name[0] == '\0' || wc_strlen(name) >= VAR_NAME)
        return -1;
    int idx = var_find(name);
    if (idx < 0) {
        for (int i = 0; i < VAR_MAX; i++) {
            if (!vars[i].used) { idx = i; break; }
        }
        if (idx < 0)
            return -1;
        vars[idx].used = 1;
        vars[idx].exported = 0;
        copy_bounded(vars[idx].name, VAR_NAME, name);
    }
    copy_bounded(vars[idx].val, VAR_VALUE, val != 0 ? val : "");
    if (export_it)
        vars[idx].exported = 1;
    return 0;
}

static void var_unset(const char *name)
{
    int i = var_find(name);
    if (i >= 0) {
        vars[i].used = 0;
        vars[i].exported = 0;
        vars[i].name[0] = '\0';
        vars[i].val[0] = '\0';
    }
}

static void var_export(const char *name)
{
    int i = var_find(name);
    if (i >= 0)
        vars[i].exported = 1;
    else
        var_set(name, "", 1);
}

static void var_init(char **envp)
{
    for (int i = 0; i < VAR_MAX; i++) {
        vars[i].used = 0;
        vars[i].exported = 0;
        vars[i].name[0] = '\0';
        vars[i].val[0] = '\0';
    }
    if (envp == 0)
        return;
    for (int n = 0; n < VAR_MAX - 32 && envp[n] != 0; n++) {
        const char *s = envp[n];
        const char *eq = find_ch(s, '=');
        if (eq == 0 || eq == s)
            continue;
        char nm[VAR_NAME];
        unsigned long len = (unsigned long)(eq - s);
        if (len >= VAR_NAME)
            len = VAR_NAME - 1;
        for (unsigned long k = 0; k < len; k++)
            nm[k] = s[k];
        nm[len] = '\0';
        var_set(nm, eq + 1, 1);
    }
}

static void ensure_default(const char *name, const char *val)
{
    if (var_get(name) == 0)
        var_set(name, val, 1);
}

/* Home directory of a named user, read from /etc/passwd (0.1.913). */
static int sh_user_home(const char *uname, char *home, int cap)
{
    long fd = wc_open("/etc/passwd");
    if (fd < 0)
        return 0;
    static char pwb[4096];
    long pn = 0;
    while (pn < (long)sizeof pwb - 1) {
        long pr = wc_read(fd, pwb + pn, (unsigned long)(sizeof pwb - 1 - pn));
        if (pr <= 0)
            break;
        pn += pr;
    }
    pwb[pn] = '\0';
    wc_close(fd);
    const char *p = pwb;
    while (*p != '\0') {
        struct wp_user u;
        if (wp_parse_user(p, &u) && wc_streq(u.name, uname)) {
            copy_bounded(home, cap, u.dir);
            return home[0] != '\0';
        }
        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
    }
    return 0;
}

static void sh_home_default(char *home, int cap)
{
    const char *hv = var_get("HOME");
    if (hv == 0 || hv[0] == '\0') {
        const char *uv = var_get("USER");
        if (uv == 0 || uv[0] == '\0' || !sh_user_home(uv, home, cap)) {
            copy_bounded(home, cap, "/home/user");
            return;
        }
        return;
    }
    copy_bounded(home, cap, hv);
}

static void build_env_ptrs(void)
{
    int n = 0;
    for (int i = 0; i < VAR_MAX && n < VAR_MAX; i++) {
        if (!vars[i].used || !vars[i].exported || vars[i].name[0] == '\0')
            continue;
        int o = 0;
        const char *s = vars[i].name;
        while (*s && o < ENV_LINE_MAX - 1)
            env_store[n][o++] = *s++;
        if (o < ENV_LINE_MAX - 1)
            env_store[n][o++] = '=';
        s = vars[i].val;
        while (*s && o < ENV_LINE_MAX - 1)
            env_store[n][o++] = *s++;
        env_store[n][o] = '\0';
        env_ptrs[n] = env_store[n];
        n++;
    }
    env_ptrs[n] = 0;
}

/* --- spool ------------------------------------------------------------ */

static int spool_add(const char *s, int len)
{
    if (len < 0)
        len = (int)wc_strlen(s);
    if (nspool + len + 1 > SH_SPOOL_SIZE)
        return -1;
    int off = nspool;
    for (int i = 0; i < len; i++)
        spool[off + i] = s[i];
    spool[off + len] = '\0';
    nspool += len + 1;
    return off;
}

static const char *spool_get(int off)
{
    return off >= 0 && off < SH_SPOOL_SIZE ? spool + off : "";
}

/* --- tokenizer -------------------------------------------------------- */

struct lexer {
    const char *s;
    int i;
};

static int sh_cmd_incomplete(const char *p, int n);

static void copy_seq_balanced(struct lexer *lx, struct sh_token *t, int *o, int open,
                              int close)
{
    /* lx->i points at the opening char. Copy through the matching close,
     * skipping over quoted runs and nested pairs. */
    int depth = 0;
    int seq_start = *o;
    while (lx->s[lx->i] != '\0') {
        char c = lx->s[lx->i];
        if (c == '\\' && lx->s[lx->i + 1] != '\0') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
            lx->i++;
            continue;
        }
        if (c == '\'') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '\'') {
                app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '\'') {
                app_ch(t->raw, o, SH_WORD_MAX, '\'');
                lx->i++;
            }
            continue;
        }
        if (c == '"') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '"') {
                if (lx->s[lx->i] == '\\' && lx->s[lx->i + 1] != '\0') {
                    app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                    lx->i++;
                }
                app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '"') {
                app_ch(t->raw, o, SH_WORD_MAX, '"');
                lx->i++;
            }
            continue;
        }
        if (c == '`') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '`') {
                if (lx->s[lx->i] == '\\' && lx->s[lx->i + 1] != '\0') {
                    app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                    lx->i++;
                }
                app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '`') {
                app_ch(t->raw, o, SH_WORD_MAX, '`');
                lx->i++;
            }
            continue;
        }
        if (c == open) {
            depth++;
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            continue;
        }
        if (c == close) {
            if (open == '(' && close == ')' &&
                sh_cmd_incomplete(t->raw + seq_start + 1,
                                  *o - (seq_start + 1))) {
                app_ch(t->raw, o, SH_WORD_MAX, c);
                lx->i++;
                continue;
            }
            depth--;
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            if (depth == 0)
                return;
            continue;
        }
        app_ch(t->raw, o, SH_WORD_MAX, c);
        lx->i++;
    }
}

/* Braces inside ${...}: copy through matching '}', skipping nested ${...}
 * and quoted runs. Also handles $(...) inside. */
static void copy_brace(struct lexer *lx, struct sh_token *t, int *o)
{
    int depth = 0;
    while (lx->s[lx->i] != '\0') {
        char c = lx->s[lx->i];
        if (c == '\\' && lx->s[lx->i + 1] != '\0') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
            lx->i++;
            continue;
        }
        if (c == '$' && lx->s[lx->i + 1] == '(') {
            app_ch(t->raw, o, SH_WORD_MAX, '$');
            lx->i++;
            copy_seq_balanced(lx, t, o, '(', ')');
            continue;
        }
        if (c == '{') {
            depth++;
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            continue;
        }
        if (c == '}') {
            depth--;
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            if (depth == 0)
                return;
            continue;
        }
        if (c == '\'' || c == '"') {
            char q = c;
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != q) {
                if (q == '"' && lx->s[lx->i] == '\\' && lx->s[lx->i + 1] != '\0') {
                    app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                    lx->i++;
                }
                app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == q) {
                app_ch(t->raw, o, SH_WORD_MAX, q);
                lx->i++;
            }
            continue;
        }
        app_ch(t->raw, o, SH_WORD_MAX, c);
        lx->i++;
    }
}

static void copy_dquote(struct lexer *lx, struct sh_token *t, int *o)
{
    /* lx->i points at the opening '"'. */
    app_ch(t->raw, o, SH_WORD_MAX, '"');
    lx->i++;
    while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '"') {
        char c = lx->s[lx->i];
        if (c == '\\' && lx->s[lx->i + 1] != '\0') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
            lx->i++;
            continue;
        }
        if (c == '$' && lx->s[lx->i + 1] == '(') {
            app_ch(t->raw, o, SH_WORD_MAX, '$');
            lx->i++;
            copy_seq_balanced(lx, t, o, '(', ')');
            continue;
        }
        if (c == '$' && lx->s[lx->i + 1] == '{') {
            app_ch(t->raw, o, SH_WORD_MAX, '$');
            lx->i++;
            copy_brace(lx, t, o);
            continue;
        }
        if (c == '`') {
            app_ch(t->raw, o, SH_WORD_MAX, c);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '`') {
                if (lx->s[lx->i] == '\\' && lx->s[lx->i + 1] != '\0') {
                    app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                    lx->i++;
                }
                app_ch(t->raw, o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '`') {
                app_ch(t->raw, o, SH_WORD_MAX, '`');
                lx->i++;
            }
            continue;
        }
        app_ch(t->raw, o, SH_WORD_MAX, c);
        lx->i++;
    }
    if (lx->s[lx->i] == '"') {
        app_ch(t->raw, o, SH_WORD_MAX, '"');
        lx->i++;
    }
}

static int count_newlines_to(const char *s, int end)
{
    int n = 0;
    for (int i = 0; i < end && s[i] != '\0'; i++)
        if (s[i] == '\n')
            n++;
    return n;
}

static void lex_token(struct lexer *lx, struct sh_token *t)
{
    t->type = T_EOF;
    t->quoted = 0;
    t->line = 1;
    t->raw[0] = '\0';
    for (;;) {
        char c = lx->s[lx->i];
        if (c == ' ' || c == '\t' || c == '\r') {
            lx->i++;
            continue;
        }
        if (c == '#') {
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '\n')
                lx->i++;
            continue;
        }
        break;
    }
    t->line = 1 + count_newlines_to(lx->s, lx->i);
    char c = lx->s[lx->i];
    if (c == '\0')
        return;
    if (c == '\n' || c == ';') {
        if (c == ';' && lx->s[lx->i + 1] == ';') {
            lx->i += 2;
            t->type = T_DSEMI;
            return;
        }
        lx->i++;
        t->type = T_SEMI;
        return;
    }
    if (c == '&' && lx->s[lx->i + 1] == '&') { lx->i += 2; t->type = T_AND; return; }
    if (c == '|' && lx->s[lx->i + 1] == '|') { lx->i += 2; t->type = T_OR; return; }
    if (c == '|' && lx->s[lx->i + 1] == '&') { lx->i += 2; t->type = T_PIPEAMP; return; }
    if (c == '|') { lx->i++; t->type = T_PIPE; return; }
    if (c == '&') { lx->i++; t->type = T_BG; return; }
    if (c == '(') { lx->i++; t->type = T_LPAREN; return; }
    if (c == ')') { lx->i++; t->type = T_RPAREN; return; }
    if (c == '<') {
        if (lx->s[lx->i + 1] == '<' && lx->s[lx->i + 2] == '<') {
            lx->i += 3;
            t->type = T_HERESTR;
            return;
        }
        if (lx->s[lx->i + 1] == '&' &&
            ((lx->s[lx->i + 2] >= '0' && lx->s[lx->i + 2] <= '9') || lx->s[lx->i + 2] == '-')) {
            int dash = lx->s[lx->i + 2] == '-';
            int r = lx->i + 2;
            int to = 0;
            if (dash) r = lx->i + 3;
            else {
                while (lx->s[r] >= '0' && lx->s[r] <= '9') {
                    to = to * 10 + (lx->s[r] - '0');
                    r++;
                }
            }
            int oo = 0;
            t->raw[oo++] = '0';
            t->raw[oo++] = ' ';
            if (dash) t->raw[oo++] = '-';
            else app_num(t->raw, &oo, SH_WORD_MAX, to);
            t->raw[oo] = '\0';
            lx->i = r;
            t->type = T_FDUP;
            return;
        }
        lx->i++;
        t->type = T_LT;
        return;
    }
    if (c == '>') {
        if (lx->s[lx->i + 1] == '&' &&
            ((lx->s[lx->i + 2] >= '0' && lx->s[lx->i + 2] <= '9') || lx->s[lx->i + 2] == '-')) {
            int dash = lx->s[lx->i + 2] == '-';
            int r = lx->i + 2;
            int to = 0;
            if (dash) r = lx->i + 3;
            else {
                while (lx->s[r] >= '0' && lx->s[r] <= '9') {
                    to = to * 10 + (lx->s[r] - '0');
                    r++;
                }
            }
            int oo = 0;
            t->raw[oo++] = '1';
            t->raw[oo++] = ' ';
            if (dash) t->raw[oo++] = '-';
            else app_num(t->raw, &oo, SH_WORD_MAX, to);
            t->raw[oo] = '\0';
            lx->i = r;
            t->type = T_FDUP;
            return;
        }
        if (lx->s[lx->i + 1] == '&' && lx->s[lx->i + 2] == '2') {
            lx->i += 3;
            t->type = T_GTA2;
        } else if (lx->s[lx->i + 1] == '>') { lx->i += 2; t->type = T_GTGT; }
        else if (lx->s[lx->i + 1] == '|') { lx->i += 2; t->type = T_GT; }
        else { lx->i++; t->type = T_GT; }
        return;
    }
    if (c >= '0' && c <= '9') {
        int q = lx->i;
        while (lx->s[q] >= '0' && lx->s[q] <= '9')
            q++;
        if (lx->s[q] == '>' && lx->s[q + 1] == '&' &&
            ((lx->s[q + 2] >= '0' && lx->s[q + 2] <= '9') || lx->s[q + 2] == '-')) {
            int dash = lx->s[q + 2] == '-';
            int r = q + 2;
            if (dash) r = q + 3;
            else while (lx->s[r] >= '0' && lx->s[r] <= '9')
                r++;
            int fo = 0, to = 0;
            for (int k = lx->i; k < q; k++)
                fo = fo * 10 + (lx->s[k] - '0');
            if (!dash)
                for (int k = q + 2; k < r; k++)
                    to = to * 10 + (lx->s[k] - '0');
            int oo = 0;
            app_num(t->raw, &oo, SH_WORD_MAX, fo);
            app_ch(t->raw, &oo, SH_WORD_MAX, ' ');
            if (dash)
                app_ch(t->raw, &oo, SH_WORD_MAX, '-');
            else
                app_num(t->raw, &oo, SH_WORD_MAX, to);
            t->raw[oo] = '\0';
            lx->i = r;
            t->type = T_FDUP;
            return;
        }
        if (lx->s[q] == '>' || lx->s[q] == '<') {
            int fo = 0;
            for (int k = lx->i; k < q; k++)
                fo = fo * 10 + (lx->s[k] - '0');
            int oo = 0;
            app_num(t->raw, &oo, SH_WORD_MAX, fo);
            app_ch(t->raw, &oo, SH_WORD_MAX, ' ');
            if (lx->s[q] == '>' && lx->s[q + 1] == '>') {
                app_ch(t->raw, &oo, SH_WORD_MAX, 'a');
                lx->i = q + 2;
            } else {
                app_ch(t->raw, &oo, SH_WORD_MAX, lx->s[q]);
                lx->i = q + 1;
            }
            t->raw[oo] = '\0';
            t->type = T_FDREDIR;
            return;
        }
    }
    if (c == '1' && lx->s[lx->i + 1] == '>' && lx->s[lx->i + 2] == '&' &&
        lx->s[lx->i + 3] == '2') {
        lx->i += 4;
        t->type = T_GTA2;
        return;
    }
    if (c == '2' && lx->s[lx->i + 1] == '>') {
        if (lx->s[lx->i + 2] == '>' && lx->s[lx->i + 3] == '&' &&
            lx->s[lx->i + 4] == '1') {
            lx->i += 5;
            t->type = T_2GTGT;
            return;
        }
        if (lx->s[lx->i + 2] == '>') { lx->i += 3; t->type = T_2GTGT; return; }
        if (lx->s[lx->i + 2] == '&' && lx->s[lx->i + 3] == '1') {
            lx->i += 4;
            t->type = T_2GTA1;
            return;
        }
        if (lx->s[lx->i + 2] == '&' && lx->s[lx->i + 3] == '-') {
            lx->i += 4;
            t->raw[0] = '2';
            t->raw[1] = ' ';
            t->raw[2] = '-';
            t->raw[3] = '\0';
            t->type = T_FDUP;
            return;
        }
        lx->i += 2;
        t->type = T_2GT;
        return;
    }

    int o = 0;
    t->type = T_WORD;
    while (lx->s[lx->i] != '\0') {
        char ch = lx->s[lx->i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
            ch == ';' || ch == '&' || ch == '|' || ch == '<' || ch == '>' ||
            ch == '(' || ch == ')')
            break;
        if (ch == '\\' && lx->s[lx->i + 1] != '\0') {
            t->quoted = 1;
            app_ch(t->raw, &o, SH_WORD_MAX, ch);
            lx->i++;
            app_ch(t->raw, &o, SH_WORD_MAX, lx->s[lx->i]);
            lx->i++;
            continue;
        }
        if (ch == '\'') {
            t->quoted = 1;
            app_ch(t->raw, &o, SH_WORD_MAX, ch);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '\'') {
                app_ch(t->raw, &o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '\'') {
                app_ch(t->raw, &o, SH_WORD_MAX, '\'');
                lx->i++;
            }
            continue;
        }
        if (ch == '"') {
            t->quoted = 1;
            copy_dquote(lx, t, &o);
            continue;
        }
        if (ch == '$' && lx->s[lx->i + 1] == '(') {
            app_ch(t->raw, &o, SH_WORD_MAX, '$');
            lx->i++;
            copy_seq_balanced(lx, t, &o, '(', ')');
            continue;
        }
        if (ch == '$' && lx->s[lx->i + 1] == '{') {
            app_ch(t->raw, &o, SH_WORD_MAX, '$');
            lx->i++;
            copy_brace(lx, t, &o);
            continue;
        }
        if (ch == '`') {
            app_ch(t->raw, &o, SH_WORD_MAX, ch);
            lx->i++;
            while (lx->s[lx->i] != '\0' && lx->s[lx->i] != '`') {
                if (lx->s[lx->i] == '\\' && lx->s[lx->i + 1] != '\0') {
                    app_ch(t->raw, &o, SH_WORD_MAX, lx->s[lx->i]);
                    lx->i++;
                }
                app_ch(t->raw, &o, SH_WORD_MAX, lx->s[lx->i]);
                lx->i++;
            }
            if (lx->s[lx->i] == '`') {
                app_ch(t->raw, &o, SH_WORD_MAX, '`');
                lx->i++;
            }
            continue;
        }
        app_ch(t->raw, &o, SH_WORD_MAX, ch);
        lx->i++;
    }
    t->raw[o] = '\0';
}

/* --- parser ----------------------------------------------------------- */

struct parser {
    struct lexer lx;
    struct sh_token cur;
    int err;
    int depth;
};

static int node_new(int type, int a, int b, int c)
{
    if (nnodes >= SH_MAX_NODES)
        return -1;
    int i = nnodes++;
    nodes[i].type = type;
    nodes[i].a = a;
    nodes[i].b = b;
    nodes[i].c = c;
    nodes[i].d = 0;
    nodes[i].next = 0;
    nodes[i].line = 0;
    return i;
}

static void par_advance(struct parser *p)
{
    lex_token(&p->lx, &p->cur);
}

static int tok_is_word(const struct sh_token *t, const char *s)
{
    return t->type == T_WORD && !t->quoted && wc_streq(t->raw, s);
}

static int in_stops(const struct sh_token *t, const char *const *stops, int n)
{
    for (int i = 0; i < n; i++)
        if (tok_is_word(t, stops[i]))
            return 1;
    return 0;
}

static void par_err(struct parser *p, const char *what)
{
    if (!p->err) {
        p->err = 1;
        err2("sh: syntax error near '", what, "'");
    }
}

static int parse_list(struct parser *p, const char *const *stops, int nstops);
static int parse_command(struct parser *p);
static int parse_dbracket(struct parser *p);

static int is_redir_token(int type)
{
    return type == T_LT || type == T_GT || type == T_GTGT || type == T_2GT ||
           type == T_2GTGT || type == T_2GTA1 || type == T_GTA2 ||
           type == T_HERESTR || type == T_FDUP || type == T_FDREDIR;
}

static void parse_redir_into(struct parser *p, int *rstart, int *rcount)
{
    while (is_redir_token(p->cur.type)) {
        if (ngredirs >= SH_MAX_GREDIRS) {
            par_err(p, "too many redirections");
            return;
        }
        struct gredir r;
        int tp = p->cur.type;
        r.target = -1;
        r.fd = -1;
        r.dup_from = -1;
        r.dup_to = -1;
        if (tp == T_FDREDIR) {
            int fv = 0;
            const char *fp = p->cur.raw;
            while (*fp >= '0' && *fp <= '9') { fv = fv * 10 + (*fp - '0'); fp++; }
            while (*fp == ' ') fp++;
            char op = *fp;
            r.fd = fv;
            if (op == '>') r.type = R_OUT;
            else if (op == 'a') r.type = R_APPEND;
            else r.type = R_IN;
            par_advance(p);
            if (p->cur.type != T_WORD) {
                par_err(p, "redirection");
                return;
            }
            r.target = spool_add(p->cur.raw, -1);
            if (r.target < 0) {
                par_err(p, "script too long");
                return;
            }
            par_advance(p);
            if (*rcount == 0)
                *rstart = ngredirs;
            gredirs[ngredirs++] = r;
            (*rcount)++;
            if (p->cur.type == T_EOF)
                break;
            continue;
        }
        if (tp == T_FDUP) {
            r.type = R_DUP;
            int fv = 0, tv = 0;
            const char *fp = p->cur.raw;
            while (*fp >= '0' && *fp <= '9') { fv = fv * 10 + (*fp - '0'); fp++; }
            while (*fp == ' ') fp++;
            if (*fp == '-') {
                tv = -1;
                fp++;
            } else {
                while (*fp >= '0' && *fp <= '9') { tv = tv * 10 + (*fp - '0'); fp++; }
            }
            r.dup_from = fv;
            r.dup_to = tv;
            par_advance(p);
            if (*rcount == 0)
                *rstart = ngredirs;
            gredirs[ngredirs++] = r;
            (*rcount)++;
            continue;
        }
        if (tp == T_LT) r.type = R_IN;
        else if (tp == T_HERESTR) r.type = R_HERESTR;
        else if (tp == T_GT) r.type = R_OUT;
        else if (tp == T_GTGT) r.type = R_APPEND;
        else if (tp == T_GTA2) r.type = R_OUTTOERR;
        else if (tp == T_2GT || tp == T_2GTGT || tp == T_2GTA1) {
            if (tp == T_2GT) r.type = R_ERR;
            else if (tp == T_2GTGT) r.type = R_ERRAPPEND;
            else r.type = R_ERRTOOUT;
        } else {
            r.type = R_IN;
        }
        if (r.fd < 0) {
            if (r.type == R_IN || r.type == R_HERESTR) r.fd = 0;
            else if (r.type == R_OUT || r.type == R_APPEND) r.fd = 1;
            else if (r.type == R_ERR || r.type == R_ERRAPPEND) r.fd = 2;
        }
        par_advance(p);
        if (r.type != R_ERRTOOUT && r.type != R_OUTTOERR) {
            if (p->cur.type != T_WORD) {
                par_err(p, "redirection");
                return;
            }
            r.target = spool_add(p->cur.raw, -1);
            if (r.target < 0) {
                par_err(p, "script too long");
                return;
            }
            par_advance(p);
        }
        if (*rcount == 0)
            *rstart = ngredirs;
        gredirs[ngredirs++] = r;
        (*rcount)++;
        if (p->cur.type == T_EOF)
            break;
    }
}

static int parse_simple(struct parser *p)
{
    if (nscmds >= SH_MAX_SCMDS) {
        par_err(p, "too many commands");
        return -1;
    }
    int si = nscmds++;
    struct scmd *c = &scmds[si];
    c->nw = 0;
    c->nr = 0;
    c->roff = 0;
    int start_line = p->cur.line;
    int rstart = 0, rcount = 0;
    while (p->cur.type == T_WORD || is_redir_token(p->cur.type)) {
        if (p->cur.type == T_WORD) {
            if (c->nw >= SH_ARGS_MAX + 8) {
                par_err(p, "too many arguments");
                return -1;
            }
            int off = spool_add(p->cur.raw, -1);
            if (off < 0) {
                par_err(p, "script too long");
                return -1;
            }
            c->woff[c->nw++] = off;
            par_advance(p);
        } else {
            parse_redir_into(p, &rstart, &rcount);
            if (p->err)
                return -1;
        }
    }
    if (c->nw == 0 && rcount == 0) {
        par_err(p, "command");
        return -1;
    }
    if (rcount > 0) {
        c->roff = rstart;
        c->nr = rcount;
    }
    int ni = node_new(N_SIMPLE, si, 0, 0);
    if (ni < 0) {
        par_err(p, "too complex");
        return -1;
    }
    nodes[ni].line = start_line;
    return ni;
}

static int valid_name(const char *s)
{
    if (!sh_isname_start((unsigned char)s[0]))
        return 0;
    for (int i = 1; s[i] != '\0'; i++)
        if (!sh_isname((unsigned char)s[i]))
            return 0;
    return 1;
}

static int parse_if_tail(struct parser *p);

static int finish_compound(struct parser *p, int n)
{
    if (n < 0) {
        par_err(p, "too complex");
        return -1;
    }
    int rstart = 0, rcount = 0;
    parse_redir_into(p, &rstart, &rcount);
    if (p->err)
        return -1;
    if (rcount > 0) {
        int w = node_new(N_REDIR, n, rstart, rcount);
        if (w < 0) {
            par_err(p, "too complex");
            return -1;
        }
        return w;
    }
    return n;
}

static int parse_compound(struct parser *p)
{
    if (p->cur.type == T_LPAREN) {
        par_advance(p);
        int body = parse_list(p, 0, 0);
        if (p->err)
            return -1;
        if (p->cur.type != T_RPAREN) {
            par_err(p, ")");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_SUBSHELL, body, 0, 0));
    }
    if (tok_is_word(&p->cur, "if")) {
        par_advance(p);
        static const char *const st_then[] = { "then" };
        static const char *const st_body[] = { "elif", "else", "fi" };
        int cond = parse_list(p, st_then, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "then")) {
            par_err(p, "then");
            return -1;
        }
        par_advance(p);
        int body = parse_list(p, st_body, 3);
        if (p->err)
            return -1;
        int tail = parse_if_tail(p);
        if (p->err)
            return -1;
        return finish_compound(p, node_new(N_IF, cond, body, tail));
    }
    if (tok_is_word(&p->cur, "for")) {
        par_advance(p);
        if (p->cur.type != T_WORD || !valid_name(p->cur.raw)) {
            par_err(p, "for");
            return -1;
        }
        int nameoff = spool_add(p->cur.raw, -1);
        if (nameoff < 0) {
            par_err(p, "script too long");
            return -1;
        }
        par_advance(p);
        int wi = -1;
        if (tok_is_word(&p->cur, "in")) {
            par_advance(p);
            if (nwlists >= SH_MAX_WLISTS) {
                par_err(p, "too many for lists");
                return -1;
            }
            wi = nwlists++;
            wlists[wi].n = 0;
            while (p->cur.type == T_WORD) {
                if (wlists[wi].n >= SH_WLISTS_MAX) {
                    par_err(p, "too many for words");
                    return -1;
                }
                int off = spool_add(p->cur.raw, -1);
                if (off < 0) {
                    par_err(p, "script too long");
                    return -1;
                }
                wlists[wi].off[wlists[wi].n++] = off;
                par_advance(p);
            }
        }
        while (p->cur.type == T_SEMI)
            par_advance(p);
        if (!tok_is_word(&p->cur, "do")) {
            par_err(p, "do");
            return -1;
        }
        par_advance(p);
        static const char *const st_done[] = { "done" };
        int body = parse_list(p, st_done, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "done")) {
            par_err(p, "done");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_FOR, body, wi, nameoff));
    }
    if (tok_is_word(&p->cur, "select")) {
        par_advance(p);
        if (p->cur.type != T_WORD || !valid_name(p->cur.raw)) {
            par_err(p, "select");
            return -1;
        }
        int nameoff = spool_add(p->cur.raw, -1);
        if (nameoff < 0) {
            par_err(p, "script too long");
            return -1;
        }
        par_advance(p);
        int wi = -1;
        if (tok_is_word(&p->cur, "in")) {
            par_advance(p);
            if (nwlists >= SH_MAX_WLISTS) {
                par_err(p, "too many select lists");
                return -1;
            }
            wi = nwlists++;
            wlists[wi].n = 0;
            while (p->cur.type == T_WORD) {
                if (wlists[wi].n >= SH_WLISTS_MAX) {
                    par_err(p, "too many select words");
                    return -1;
                }
                int off = spool_add(p->cur.raw, -1);
                if (off < 0) {
                    par_err(p, "script too long");
                    return -1;
                }
                wlists[wi].off[wlists[wi].n++] = off;
                par_advance(p);
            }
        }
        while (p->cur.type == T_SEMI)
            par_advance(p);
        if (!tok_is_word(&p->cur, "do")) {
            par_err(p, "do");
            return -1;
        }
        par_advance(p);
        static const char *const st_done[] = { "done" };
        int body = parse_list(p, st_done, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "done")) {
            par_err(p, "done");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_SELECT, body, wi, nameoff));
    }
    if (tok_is_word(&p->cur, "while") || tok_is_word(&p->cur, "until")) {
        int until = tok_is_word(&p->cur, "until");
        par_advance(p);
        static const char *const st_do[] = { "do" };
        static const char *const st_done[] = { "done" };
        int cond = parse_list(p, st_do, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "do")) {
            par_err(p, "do");
            return -1;
        }
        par_advance(p);
        int body = parse_list(p, st_done, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "done")) {
            par_err(p, "done");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_WHILE, cond, body, until));
    }
    if (tok_is_word(&p->cur, "case")) {
        par_advance(p);
        if (p->cur.type != T_WORD) {
            par_err(p, "case");
            return -1;
        }
        int woff = spool_add(p->cur.raw, -1);
        if (woff < 0) {
            par_err(p, "script too long");
            return -1;
        }
        par_advance(p);
        while (p->cur.type == T_SEMI)
            par_advance(p);
        if (!tok_is_word(&p->cur, "in")) {
            par_err(p, "in");
            return -1;
        }
        par_advance(p);
        int first = ncitems;
        static const char *const st_esac[] = { "esac" };
        for (;;) {
            while (p->cur.type == T_SEMI)
                par_advance(p);
            if (p->cur.type == T_EOF)
                break;
            if (tok_is_word(&p->cur, "esac"))
                break;
            if (ncitems >= SH_MAX_CITEMS) {
                par_err(p, "too many case items");
                return -1;
            }
            int ci = ncitems++;
            citems[ci].npat = 0;
            citems[ci].body = 0;
            if (p->cur.type == T_LPAREN)
                par_advance(p);
            for (;;) {
                if (p->cur.type != T_WORD) {
                    par_err(p, "case pattern");
                    return -1;
                }
                if (citems[ci].npat >= SH_CITEM_PATS) {
                    par_err(p, "too many case patterns");
                    return -1;
                }
                int poff = spool_add(p->cur.raw, -1);
                if (poff < 0) {
                    par_err(p, "script too long");
                    return -1;
                }
                citems[ci].pat[citems[ci].npat++] = poff;
                par_advance(p);
                if (p->cur.type == T_PIPE) {
                    par_advance(p);
                    continue;
                }
                break;
            }
            if (p->cur.type != T_RPAREN) {
                par_err(p, ")");
                return -1;
            }
            par_advance(p);
            int body = parse_list(p, st_esac, 1);
            if (p->err)
                return -1;
            citems[ci].body = body;
            if (p->cur.type == T_DSEMI) {
                par_advance(p);
                continue;
            }
            break;
        }
        if (!tok_is_word(&p->cur, "esac")) {
            par_err(p, "esac");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_CASE, woff, first, ncitems - first));
    }
    if (tok_is_word(&p->cur, "{")) {
        par_advance(p);
        static const char *const st_brace[] = { "}" };
        int body = parse_list(p, st_brace, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "}")) {
            par_err(p, "}");
            return -1;
        }
        par_advance(p);
        return finish_compound(p, node_new(N_BRACE, body, 0, 0));
    }
    par_err(p, "command");
    return -1;
}

static int parse_if_tail(struct parser *p)
{
    if (tok_is_word(&p->cur, "elif")) {
        par_advance(p);
        static const char *const st_then[] = { "then" };
        static const char *const st_body[] = { "elif", "else", "fi" };
        int cond = parse_list(p, st_then, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "then")) {
            par_err(p, "then");
            return -1;
        }
        par_advance(p);
        int body = parse_list(p, st_body, 3);
        if (p->err)
            return -1;
        int tail = parse_if_tail(p);
        if (p->err)
            return -1;
        int n = node_new(N_IF, cond, body, tail);
        if (n < 0) {
            par_err(p, "too complex");
            return -1;
        }
        return n;
    }
    if (tok_is_word(&p->cur, "else")) {
        par_advance(p);
        static const char *const st_fi[] = { "fi" };
        int body = parse_list(p, st_fi, 1);
        if (p->err)
            return -1;
        if (!tok_is_word(&p->cur, "fi")) {
            par_err(p, "fi");
            return -1;
        }
        par_advance(p);
        return body;
    }
    if (tok_is_word(&p->cur, "fi")) {
        par_advance(p);
        return 0;
    }
    par_err(p, "fi");
    return -1;
}

static int parse_command(struct parser *p)
{
    if (p->depth > 48) {
        par_err(p, "nesting too deep");
        return -1;
    }
    p->depth++;
    int result = -1;
    if (tok_is_word(&p->cur, "[[")) {
        result = parse_dbracket(p);
        p->depth--;
        return result;
    }
    if (p->cur.type == T_LPAREN || tok_is_word(&p->cur, "if") ||
        tok_is_word(&p->cur, "for") || tok_is_word(&p->cur, "while") ||
        tok_is_word(&p->cur, "until") || tok_is_word(&p->cur, "case") ||
        tok_is_word(&p->cur, "select") || tok_is_word(&p->cur, "{")) {
        result = parse_compound(p);
        p->depth--;
        return result;
    }
    /* function definition: NAME ( ) compound */
    if (p->cur.type == T_WORD && valid_name(p->cur.raw)) {
        struct lexer lx2 = p->lx;
        struct sh_token t2;
        lex_token(&lx2, &t2);
        if (t2.type == T_LPAREN) {
            int nameoff = spool_add(p->cur.raw, -1);
            if (nameoff < 0) {
                par_err(p, "script too long");
                p->depth--;
                return -1;
            }
            par_advance(p); /* name */
            par_advance(p); /* ( */
            if (p->cur.type != T_RPAREN) {
                par_err(p, ")");
                p->depth--;
                return -1;
            }
            par_advance(p);
            int body = parse_command(p);
            if (p->err) {
                p->depth--;
                return -1;
            }
            int n = node_new(N_FUNC, body, nameoff, 0);
            if (n < 0) {
                par_err(p, "too complex");
                p->depth--;
                return -1;
            }
            p->depth--;
            return n;
        }
    }
    result = parse_simple(p);
    p->depth--;
    return result;
}

static int parse_pipeline(struct parser *p)
{
    if (tok_is_word(&p->cur, "!")) {
        par_advance(p);
        int inner = parse_pipeline(p);
        if (p->err)
            return -1;
        int n = node_new(N_NOT, inner, 0, 0);
        if (n < 0) {
            par_err(p, "too complex");
            return -1;
        }
        return n;
    }
    int stages[SH_MAX_STAGES];
    int ns = 0;
    int first = parse_command(p);
    if (p->err)
        return -1;
    stages[ns++] = first;
    while (p->cur.type == T_PIPE || p->cur.type == T_PIPEAMP) {
        int amp = p->cur.type == T_PIPEAMP;
        if (amp)
            node_pipe_err[stages[ns - 1]] = 1;
        par_advance(p);
        if (ns >= SH_MAX_STAGES) {
            par_err(p, "too many pipeline stages");
            return -1;
        }
        int nxt = parse_command(p);
        if (p->err)
            return -1;
        stages[ns++] = nxt;
    }
    if (ns == 1)
        return first;
    for (int k = 0; k < ns - 1; k++)
        nodes[stages[k]].next = stages[k + 1];
    int n = node_new(N_PIPE, stages[0], ns, 0);
    if (n < 0) {
        par_err(p, "too complex");
        return -1;
    }
    return n;
}

static int parse_andor(struct parser *p)
{
    int left = parse_pipeline(p);
    if (p->err)
        return -1;
    while (p->cur.type == T_AND || p->cur.type == T_OR) {
        int op = p->cur.type == T_AND ? N_AND : N_OR;
        par_advance(p);
        int right = parse_pipeline(p);
        if (p->err)
            return -1;
        int n = node_new(op, left, right, 0);
        if (n < 0) {
            par_err(p, "too complex");
            return -1;
        }
        left = n;
    }
    return left;
}

static int parse_list(struct parser *p, const char *const *stops, int nstops)
{
    if (nlsts >= SH_MAX_LISTS) {
        par_err(p, "too many lists");
        return -1;
    }
    int li = nlsts++;
    lsts[li].n = 0;
    int any = 0;
    for (;;) {
        while (p->cur.type == T_SEMI)
            par_advance(p);
        if (p->cur.type == T_EOF || p->cur.type == T_RPAREN ||
            p->cur.type == T_DSEMI)
            break;
        if (p->cur.type == T_WORD && !p->cur.quoted &&
            in_stops(&p->cur, stops, nstops))
            break;
        int item = parse_andor(p);
        if (p->err)
            return -1;
        if (p->cur.type == T_BG) {
            par_advance(p);
            int b = node_new(N_BG, item, 0, 0);
            if (b < 0) {
                par_err(p, "too complex");
                return -1;
            }
            item = b;
        }
        if (lsts[li].n >= SH_LIST_ITEMS) {
            par_err(p, "list too long");
            return -1;
        }
        lsts[li].items[lsts[li].n++] = item;
        any = 1;
        if (p->cur.type == T_SEMI) {
            par_advance(p);
            continue;
        }
        if (p->cur.type == T_EOF || p->cur.type == T_RPAREN ||
            p->cur.type == T_DSEMI)
            break;
        if (p->cur.type == T_WORD && !p->cur.quoted &&
            in_stops(&p->cur, stops, nstops))
            break;
    }
    if (!any)
        return 0;
    int n = node_new(N_LIST, li, 0, 0);
    if (n < 0) {
        par_err(p, "too complex");
        return -1;
    }
    return n;
}

/* `[[ expr ]]`: collect the raw tokens up to `]]` into a dbexpr. Each token
 * keeps its quoting so expansion can strip it at run time. */
static int parse_dbracket(struct parser *p)
{
    par_advance(p);                         /* [[ */
    if (ndbexprs >= SH_DB_EXPR_MAX) {
        par_err(p, "too many [[ ]]");
        return -1;
    }
    int ei = ndbexprs++;
    dbexprs[ei].n = 0;
    for (;;) {
        if (p->cur.type == T_EOF) {
            par_err(p, "]]");
            return -1;
        }
        if (tok_is_word(&p->cur, "]]"))
            break;
        const char *raw = 0;
        if (p->cur.type == T_WORD)
            raw = p->cur.raw;
        else if (p->cur.type == T_AND)
            raw = "&&";
        else if (p->cur.type == T_OR)
            raw = "||";
        else if (p->cur.type == T_LT)
            raw = "<";
        else if (p->cur.type == T_GT)
            raw = ">";
        else if (p->cur.type == T_LPAREN)
            raw = "(";
        else if (p->cur.type == T_RPAREN)
            raw = ")";
        else {
            par_err(p, "]]");
            return -1;
        }
        if (dbexprs[ei].n >= SH_DB_TOK_MAX) {
            par_err(p, "[[ ]] too long");
            return -1;
        }
        int off = spool_add(raw, -1);
        if (off < 0) {
            par_err(p, "script too long");
            return -1;
        }
        dbexprs[ei].off[dbexprs[ei].n++] = off;
        par_advance(p);
    }
    par_advance(p);                         /* ]] */
    return node_new(N_DBRACKET, ei, 0, 0);
}

static int parse_script_text(const char *text)
{
    struct parser p;
    p.lx.s = text;
    p.lx.i = 0;
    p.err = 0;
    p.depth = 0;
    par_advance(&p);
    int root = parse_list(&p, 0, 0);
    if (!p.err && p.cur.type != T_EOF)
        par_err(&p, p.cur.type == T_WORD ? p.cur.raw : "end");
    if (p.err)
        return -1;
    return root;
}

/* --- functions table -------------------------------------------------- */

static int func_find(const char *name)
{
    for (int i = 0; i < SH_FUNC_MAX; i++)
        if (funcs[i].used && wc_streq(funcs[i].name, name))
            return i;
    return -1;
}

static int func_define(const char *name, int body)
{
    int i = func_find(name);
    if (i < 0) {
        for (int k = 0; k < SH_FUNC_MAX; k++)
            if (!funcs[k].used) { i = k; break; }
        if (i < 0)
            return -1;
        funcs[i].used = 1;
        copy_bounded(funcs[i].name, VAR_NAME, name);
    }
    funcs[i].body = body;
    return 0;
}

/* --- expansion -------------------------------------------------------- */

struct expstate {
    const char *s;
    int i;
    int quoted;     /* "$..." context: no splitting, no globbing */
    int nosplit;    /* assignment/redirection/pattern context */
    int o;
    int started;
    int glob;
};

static void xw_add(struct xw *x, const char *s, int glob)
{
    if (x->n >= SH_MAX_FIELDS)
        return;
    copy_bounded(x->f[x->n].s, SH_FIELD_MAX, s);
    x->f[x->n].glob = glob;
    x->n++;
}

/* Expansion writes its current field into a dedicated buffer carried in
 * the state so flush can copy it to the output word list. */
struct expbuf {
    char cur[SH_FIELD_MAX];
};

static void exp_flush(struct expstate *e, struct xw *x, struct expbuf *b, int force)
{
    if (force || e->started || e->o > 0) {
        b->cur[e->o] = '\0';
        xw_add(x, b->cur, e->glob);
    }
    e->o = 0;
    e->started = 0;
    e->glob = 0;
}

static void exp_app(struct expstate *e, struct expbuf *b, char c)
{
    if (e->o + 1 < SH_FIELD_MAX)
        b->cur[e->o++] = c;
}

static void exp_apps(struct expstate *e, struct expbuf *b, const char *s)
{
    while (s != 0 && *s != '\0')
        exp_app(e, b, *s++);
}

static int arith_depth;
static long arith_get(const char *name, void *ctx);
static void arith_set(const char *name, long value, void *ctx);

static int eval_arith(const char *expr, long *out)
{
    int ok = 0;
    if (arith_depth > 8) {
        *out = 0;
        return -1;
    }
    arith_depth++;
    long v = shc_arith_eval(expr, arith_get, arith_set, 0, &ok);
    arith_depth--;
    *out = v;
    return ok ? 0 : -1;
}

static long arith_get(const char *name, void *ctx)
{
    (void)ctx;
    if (wc_streq(name, "#")) {
        return npos;
    }
    if (name[0] == '?' && name[1] == '\0')
        return last_status;
    const char *val = var_get(name);
    if (val == 0 || val[0] == '\0')
        return 0;
    if (arith_depth < 8) {
        long v = 0;
        if (eval_arith(val, &v) == 0)
            return v;
    }
    return parse_long(val);
}

static void arith_set(const char *name, long value, void *ctx)
{
    (void)ctx;
    char buf[32];
    int o = 0;
    app_num(buf, &o, sizeof buf, value);
    buf[o] = '\0';
    var_set(name, buf, 0);
}

static const char *param_get(int n)
{
    if (n == 0)
        return shell_name;
    if (n < 1 || n > npos)
        return "";
    return pos_params[n - 1];
}

static int run_script_text(const char *text);
static void shell_finish(int code);
static void reset_child_traps(void);
static int had_cmdsub;
static int cmdsub_status;

static int run_cmdsub(const char *cmd)
{
    csub_buf[0] = '\0';
    char path[64];
    int o = 0;
    app_strn(path, &o, sizeof path, "/tmp/.shc");
    app_num(path, &o, sizeof path, wc_getpid());
    app_num(path, &o, sizeof path, npos + nnodes);
    path[o] = '\0';
    long pid = wc_fork();
    if (pid == 0) {
        long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd >= 0) {
            wc_dup2(fd, STDOUT_FILENO);
            if (fd != STDOUT_FILENO)
                wc_close(fd);
        }
        in_child_process = 1;
        /* A command substitution is a subshell: traps of the parent do not
         * apply, and its own EXIT trap runs before it returns. */
        reset_child_traps();
        int st = run_script_text(cmd);
        if (shell_exit_flag)
            st = shell_exit_code;
        shell_finish(st);
    }
    if (pid < 0) {
        had_cmdsub = 1;
        return 0;
    }
    int code = 0;
    long r;
    do {
        r = wc_waitpid(pid, &code, 0);
    } while (r == WC_EAGAIN);
    last_status = status_from_code(code);
    cmdsub_status = last_status;
    had_cmdsub = 1;
    long fd = wc_open(path);
    if (fd < 0)
        return 0;
    int n = 0;
    while (n < (int)sizeof csub_buf - 1) {
        long got = wc_read(fd, csub_buf + n, (unsigned long)(sizeof csub_buf - 1 - n));
        if (got <= 0)
            break;
        n += (int)got;
    }
    wc_close(fd);
    wc_unlink(path);
    while (n > 0 && (csub_buf[n - 1] == '\n' || csub_buf[n - 1] == '\r'))
        n--;
    csub_buf[n] = '\0';
    return n;
}

static int expand_word_mode(const char *raw, struct xw *x, int nosplit);
static int expand_single(const char *raw, char *out, int cap);

static void expand_word_append(struct expstate *e, struct xw *x,
                               struct expbuf *b, const char *word)
{
    if (single_xw_depth >= SH_SINGLE_XW_POOL)
        return;
    struct xw *tmp = &single_xw_pool[single_xw_depth++];
    if (e->quoted) {
        char wrap[SH_FIELD_MAX + 2];
        int wo = 0;
        app_ch(wrap, &wo, (int)sizeof wrap, '"');
        app_strn(wrap, &wo, (int)sizeof wrap, word);
        app_ch(wrap, &wo, (int)sizeof wrap, '"');
        wrap[wo] = '\0';
        expand_word_mode(wrap, tmp, 1);
    } else if (e->nosplit) {
        expand_word_mode(word, tmp, 1);
    } else {
        expand_word_mode(word, tmp, 0);
    }
    if (e->quoted || e->nosplit) {
        for (int k = 0; k < tmp->n; k++) {
            if (k > 0)
                exp_app(e, b, ' ');
            exp_apps(e, b, tmp->f[k].s);
            e->started = 1;
        }
    } else {
        for (int k = 0; k < tmp->n; k++) {
            if (k > 0)
                exp_flush(e, x, b, 1);
            exp_apps(e, b, tmp->f[k].s);
            e->started = 1;
            if (tmp->f[k].glob)
                e->glob = 1;
        }
    }
    single_xw_depth--;
}

static void opts_string(char *out, int cap)
{
    int on = 0;
    if (errexit)
        out[on++] = 'e';
    if (nounset_flag)
        out[on++] = 'u';
    if (noglob_flag)
        out[on++] = 'f';
    if (xtrace_flag)
        out[on++] = 'x';
    out[on] = '\0';
    (void)cap;
}

/* Split on the current IFS value (default space/tab/newline when unset). */
static int split_ifs_fields(const char *val, char *out, int stride, int max)
{
    const char *ifs = var_get("IFS");
    if (ifs == 0)
        ifs = " \t\n";
    return shc_split_ifs(val, ifs, out, stride, max);
}

static int field_glob_meta(const char *s)
{
    for (; s != 0 && *s != '\0'; s++)
        if (*s == '*' || *s == '?' || *s == '[')
            return 1;
    return 0;
}

static void exp_note_glob(struct expstate *e, const char *s)
{
    if (field_glob_meta(s))
        e->glob = 1;
}

static void append_value(struct expstate *e, struct xw *x, struct expbuf *b,
                         const char *val)
{
    if (e->quoted || e->nosplit) {
        e->started = 1;
        exp_apps(e, b, val);
        return;
    }
    int n = split_ifs_fields(val, &split_buf[0][0], SH_FIELD_MAX, SH_MAX_FIELDS);
    for (int k = 0; k < n; k++) {
        exp_apps(e, b, split_buf[k]);
        exp_note_glob(e, split_buf[k]);
        e->started = 1;
        if (k < n - 1)
            exp_flush(e, x, b, 1);
    }
}

static void expand_dollar(struct expstate *e, struct xw *x, struct expbuf *b);
static void preprocess_arith(const char *in, char *out, int cap);

static void nounset_error(const char *name, struct expstate *e, struct xw *x, struct expbuf *b)
{
    err2("sh: ", name, ": parameter not set");
    shell_exit_flag = 1;
    shell_exit_code = 1;
    append_value(e, x, b, "");
}

static void append_param(struct expstate *e, struct xw *x, struct expbuf *b, int n)
{
    append_value(e, x, b, param_get(n));
}

static void expand_braces(struct expstate *e, struct xw *x, struct expbuf *b,
                          const char *content)
{
    const char *p = content;
    int show_len = 0;
    if (*p == '#' && p[1] != '\0') {
        show_len = 1;
        p++;
    }
    char name[VAR_NAME];
    int k = 0;
    int posnum = -1;
    char special = 0;
    if (*p == '*' || *p == '@' || *p == '?' || *p == '$' ||
        *p == '!' || *p == '-' || *p == '#') {
        special = *p;
        name[k++] = *p++;
        name[k] = '\0';
    } else if (sh_isdigit((unsigned char)*p)) {
        int num = 0;
        while (sh_isdigit((unsigned char)*p)) {
            num = num * 10 + (*p - '0');
            p++;
        }
        posnum = num;
    } else {
        while (sh_isname((unsigned char)*p)) {
            if (k < VAR_NAME - 1)
                name[k++] = *p;
            p++;
        }
        name[k] = '\0';
        if (k == 0) {
            err2("sh: bad substitution: ", content, "");
            return;
        }
    }
    const char *val;
    int is_set;
    char lineno_buf[24];
    char special_buf[32];
    int so = 0;
    if (posnum >= 0) {
        val = param_get(posnum);
        is_set = (posnum == 0) || (posnum >= 1 && posnum <= npos);
    } else if (special != 0) {
        special_buf[0] = '\0';
        if (special == '*' || special == '@' || special == '#') {
            app_num(special_buf, &so, sizeof special_buf, npos);
        } else if (special == '?') {
            app_num(special_buf, &so, sizeof special_buf, last_status);
        } else if (special == '$') {
            app_num(special_buf, &so, sizeof special_buf, shell_pid);
        } else if (special == '!') {
            if (last_bg_pid != 0)
                app_num(special_buf, &so, sizeof special_buf, last_bg_pid);
        } else if (special == '-') {
            opts_string(special_buf, (int)sizeof special_buf);
            so = (int)wc_strlen(special_buf);
        }
        special_buf[so] = '\0';
        val = special_buf;
        is_set = 1;
    } else if (wc_streq(name, "LINENO")) {
        int lo = 0;
        app_num(lineno_buf, &lo, sizeof lineno_buf, current_lineno);
        lineno_buf[lo] = '\0';
        val = lineno_buf;
        is_set = 1;
    } else {
        val = var_get(name);
        is_set = val != 0;
    }
    int is_nonempty = is_set && val[0] != '\0';
    if (show_len) {
        if (wc_streq(name, "*") || wc_streq(name, "@")) {
            char nb[24];
            int o = 0;
            app_num(nb, &o, sizeof nb, npos);
            nb[o] = '\0';
            append_value(e, x, b, nb);
            return;
        }
        if (nounset_flag && !is_set) {
            nounset_error(posnum >= 0 ? "?" : name, e, x, b);
            return;
        }
        char nb[24];
        int o = 0;
        long l = is_set ? (long)wc_strlen(val) : 0;
        app_num(nb, &o, sizeof nb, l);
        nb[o] = '\0';
        append_value(e, x, b, nb);
        return;
    }
    if (*p == '\0') {
        if (nounset_flag && !is_set) {
            nounset_error(posnum >= 0 ? "?" : name, e, x, b);
            return;
        }
        append_value(e, x, b, is_set ? val : "");
        return;
    }
    int colon = 0;
    if (*p == ':') {
        colon = 1;
        p++;
    }
    /* ${var:offset[:length]} and ${@:offset:length}: a ':' followed by a
     * digit, a blank or a signed number is a substring, not ":-". */
    if (colon && (*p == ' ' || *p == '\t' || *p == '$' ||
                 sh_isdigit((unsigned char)*p) ||
                 ((*p == '-' || *p == '+') &&
                  (sh_isdigit((unsigned char)p[1]) || p[1] == ' ' || p[1] == '\t')))) {
        char offs[64], lens[64], pexpr[SH_WORD_MAX];
        int oi = 0, li = 0, have_len = 0;
        while (*p == ' ' || *p == '\t') p++;
        while (*p != '\0' && *p != ':' && oi < 63) offs[oi++] = *p++;
        offs[oi] = '\0';
        if (*p == ':') {
            p++;
            have_len = 1;
            while (*p == ' ' || *p == '\t') p++;
            while (*p != '\0' && li < 63) lens[li++] = *p++;
            lens[li] = '\0';
        }
        long off = 0, lenv = 0;
        if (oi > 0) {
            preprocess_arith(offs, pexpr, sizeof pexpr);
            if (eval_arith(pexpr, &off) != 0) off = 0;
        }
        if (have_len && li > 0) {
            preprocess_arith(lens, pexpr, sizeof pexpr);
            if (eval_arith(pexpr, &lenv) != 0) lenv = 0;
        }
        if (nounset_flag && !is_set) {
            nounset_error(posnum >= 0 ? "?" : name, e, x, b);
            return;
        }
        if (wc_streq(name, "@") || wc_streq(name, "*")) {
            /* Positional slice: offset 0 starts at $0, offset 1 at $1. */
            int total = npos + 1;
            long start = off < 0 ? total + off : off;
            long stop = have_len ? start + lenv : total;
            if (lenv < 0) stop = total + lenv;
            if (start < 0) start = 0;
            if (stop > total) stop = total;
            char joined[SH_FIELD_MAX];
            int jo = 0;
            int first = 1;
            for (long idx = start; idx < stop; idx++) {
                const char *pv = idx == 0 ? shell_name : param_get((int)idx);
                if (e->quoted && wc_streq(name, "@")) {
                    exp_apps(e, b, pv);
                    e->started = 1;
                    if (idx + 1 < stop)
                        exp_flush(e, x, b, 1);
                } else if (e->quoted) {
                    const char *ifs = var_get("IFS");
                    char sep = (ifs == 0) ? ' ' : ifs[0];
                    if (!first && sep != '\0' && jo < SH_FIELD_MAX - 1)
                        joined[jo++] = sep;
                    app_strn(joined, &jo, sizeof joined, pv);
                    first = 0;
                } else {
                    append_value(e, x, b, pv);
                }
            }
            if (e->quoted && wc_streq(name, "*")) {
                joined[jo] = '\0';
                e->started = 1;
                exp_apps(e, b, joined);
            }
            return;
        }
        const char *sv = (is_set && val != 0) ? val : "";
        long slen = (long)wc_strlen(sv);
        long start = off < 0 ? slen + off : off;
        if (start < 0) start = 0;
        if (start > slen) start = slen;
        long end = slen;
        if (have_len) {
            if (lenv < 0) end = slen + lenv;
            else end = start + lenv;
        }
        if (end < start) end = start;
        if (end > slen) end = slen;
        char res[SH_FIELD_MAX];
        int ro = 0;
        for (long idx = start; idx < end && ro < SH_FIELD_MAX - 1; idx++)
            res[ro++] = sv[idx];
        res[ro] = '\0';
        append_value(e, x, b, res);
        return;
    }
    char op[3];
    op[0] = *p;
    op[1] = '\0';
    if (op[0] == '\0') {
        append_value(e, x, b, is_set ? val : "");
        return;
    }
    p++;
    if ((op[0] == '#' || op[0] == '%') && *p == op[0] && colon == 0) {
        op[1] = op[0];
        p++;
    }
    char word[SH_FIELD_MAX];
    int wlen = 0;
    while (*p != '\0' && wlen < SH_FIELD_MAX - 1)
        word[wlen++] = *p++;
    word[wlen] = '\0';
    char use_default = (colon ? !is_nonempty : !is_set);

    if (op[0] == '-' || op[0] == '=' || op[0] == '?' || op[0] == '+') {
        if (op[0] == '+')
            use_default = !use_default;
        if (use_default) {
            if (op[0] == '-' || op[0] == '+') {
                expand_word_append(e, x, b, word);
                return;
            }
            char ex[SH_FIELD_MAX];
            expand_single(word, ex, sizeof ex);
            if (op[0] == '=') {
                var_set(name, ex, 0);
                append_value(e, x, b, ex);
            } else {
                err_str("sh: ");
                err_str(name);
                err_str(": ");
                if (ex[0] != '\0') {
                    err_str(ex);
                    err_str("\n");
                } else {
                    err_str("parameter null or not set\n");
                }
                shell_exit_flag = 1;
                shell_exit_code = 2;
                append_value(e, x, b, "");
            }
        } else {
            append_value(e, x, b, is_set ? val : "");
        }
        return;
    }
    if (op[0] == '#') {
        char pat[SH_FIELD_MAX], out[SH_FIELD_MAX];
        expand_single(word, pat, sizeof pat);
        if (shc_trim_pattern_utf8(is_set ? val : "", pat,
                             op[1] == '#' ? 1 : 0, out, sizeof out,
                             sh_utf8_mode()) == 0)
            append_value(e, x, b, out);
        else
            append_value(e, x, b, is_set ? val : "");
        return;
    }
    if (op[0] == '%') {
        char pat[SH_FIELD_MAX], out[SH_FIELD_MAX];
        expand_single(word, pat, sizeof pat);
        if (shc_trim_pattern_utf8(is_set ? val : "", pat,
                             2 | (op[1] == '%' ? 1 : 0), out, sizeof out,
                             sh_utf8_mode()) == 0)
            append_value(e, x, b, out);
        else
            append_value(e, x, b, is_set ? val : "");
        return;
    }
    append_value(e, x, b, is_set ? val : "");
}

/* Expand $name/$N/$(...) inside an arithmetic expression, leaving plain
 * variable names for shc_arith_eval. */
static void preprocess_arith(const char *in, char *out, int cap)
{
    int o = 0;
    int i = 0;
    while (in[i] != '\0') {
        char c = in[i];
        if (c != '$') {
            app_ch(out, &o, cap, c);
            i++;
            continue;
        }
        i++;
        if (in[i] == '(') {
            int depth = 0;
            int k = i + 1;
            char iq = 0;
            while (in[k] != '\0') {
                char ch = in[k];
                if (iq != 0) {
                    if (ch == '\\' && iq == '"' && in[k + 1] != '\0') k++;
                    else if (ch == iq) iq = 0;
                    k++;
                    continue;
                }
                if (ch == '\\' && in[k + 1] != '\0') { k += 2; continue; }
                if (ch == '\'' || ch == '"') { iq = ch; k++; continue; }
                if (ch == '(') depth++;
                else if (ch == ')') {
                    if (depth == 0) break;
                    depth--;
                }
                k++;
            }
            if (in[k] != ')') { i = k; continue; }
            char cmd[SH_WORD_MAX];
            int cl = k - (i + 1);
            if (cl >= (int)sizeof cmd) cl = (int)sizeof cmd - 1;
            for (int q = 0; q < cl; q++) cmd[q] = in[i + 1 + q];
            cmd[cl] = '\0';
            int sv = last_status;
            run_cmdsub(cmd);
            last_status = sv;
            app_strn(out, &o, cap, csub_buf);
            i = k + 1;
            continue;
        }
        if (in[i] == '{') {
            int k = i + 1;
            while (in[k] != '\0' && in[k] != '}') k++;
            char content[SH_WORD_MAX];
            int cl = k - (i + 1);
            if (cl < 0) cl = 0;
            if (cl >= (int)sizeof content) cl = (int)sizeof content - 1;
            for (int q = 0; q < cl; q++) content[q] = in[i + 1 + q];
            content[cl] = '\0';
            const char *v = "";
            if (sh_isdigit((unsigned char)content[0])) {
                int n = 0, q = 0;
                while (sh_isdigit((unsigned char)content[q])) { n = n * 10 + (content[q] - '0'); q++; }
                v = param_get(n);
            } else {
                const char *gv = var_get(content);
                if (gv != 0) v = gv;
            }
            app_strn(out, &o, cap, v[0] != '\0' ? v : "0");
            i = (in[k] == '}') ? k + 1 : k;
            continue;
        }
        if (in[i] == '?') { char nb[24]; int no = 0; app_num(nb, &no, sizeof nb, last_status); nb[no] = 0; app_strn(out, &o, cap, nb); i++; continue; }
        if (in[i] == '#') { char nb[24]; int no = 0; app_num(nb, &no, sizeof nb, npos); nb[no] = 0; app_strn(out, &o, cap, nb); i++; continue; }
        if (sh_isdigit((unsigned char)in[i])) {
            int n = 0;
            while (sh_isdigit((unsigned char)in[i])) { n = n * 10 + (in[i] - '0'); i++; }
            const char *v = param_get(n);
            app_strn(out, &o, cap, v[0] != '\0' ? v : "0");
            continue;
        }
        if (sh_isname_start((unsigned char)in[i])) {
            char nm[VAR_NAME];
            int k = 0;
            while (sh_isname((unsigned char)in[i])) {
                if (k < VAR_NAME - 1) nm[k++] = in[i];
                i++;
            }
            nm[k] = '\0';
            const char *v = var_get(nm);
            app_strn(out, &o, cap, v != 0 && v[0] != '\0' ? v : "0");
            continue;
        }
        app_ch(out, &o, cap, '$');
    }
    out[o] = '\0';
}

static int sh_kw_eq(const char *p, int n, const char *kw)
{
    int i = 0;
    while (i < n && kw[i] != '\0' && p[i] == kw[i])
        i++;
    return i == n && kw[i] == '\0';
}

/* Heuristic: does this command text still have an unmatched compound
 * keyword, so a ')' seen at depth 0 belongs to a case pattern instead of
 * closing the surrounding $( ... )? */
static int sh_cmd_incomplete(const char *p, int n)
{
    int need = 0;
    int i = 0;
    while (i < n) {
        char c = p[i];
        if (c == '\'' || c == '"') {
            char q = c;
            i++;
            while (i < n && p[i] != q) {
                if (q == '"' && p[i] == '\\' && i + 1 < n)
                    i += 2;
                else
                    i++;
            }
            if (i < n)
                i++;
            continue;
        }
        if (c == '\\' && i + 1 < n) {
            i += 2;
            continue;
        }
        if (c == '#') {
            while (i < n && p[i] != '\n')
                i++;
            continue;
        }
        if (sh_isname_start((unsigned char)c)) {
            int st = i;
            while (i < n && sh_isname((unsigned char)p[i]))
                i++;
            int wl = i - st;
            const char *w = p + st;
            if (sh_kw_eq(w, wl, "case") || sh_kw_eq(w, wl, "if") ||
                sh_kw_eq(w, wl, "for") || sh_kw_eq(w, wl, "while") ||
                sh_kw_eq(w, wl, "until"))
                need++;
            else if (sh_kw_eq(w, wl, "esac") || sh_kw_eq(w, wl, "fi") ||
                     sh_kw_eq(w, wl, "done"))
                need--;
            continue;
        }
        i++;
    }
    return need > 0;
}

static void expand_dollar(struct expstate *e, struct xw *x, struct expbuf *b)
{
    const char *s = e->s;
    int j = e->i + 1;
    char c = s[j];
    if (c == '\0') {
        exp_app(e, b, '$');
        e->i = j;
        return;
    }
    if (c == '(') {
        if (s[j + 1] == '(') {
            /* arithmetic $(( ... )) */
            int depth = 0;
            int k = j + 2;
            int last_close = -1;
            while (s[k] != '\0') {
                if (s[k] == '(')
                    depth++;
                else if (s[k] == ')') {
                    if (depth == 0) {
                        last_close = k;
                        break;
                    }
                    depth--;
                }
                k++;
            }
            if (last_close < 0) {
                err_str("sh: syntax error: missing ))\n");
                e->i = j + 1;
                return;
            }
            /* require the next ')' too */
            int end = last_close;
            char expr[SH_WORD_MAX];
            int el = end - (j + 2);
            if (el < 0) el = 0;
            if (el >= (int)sizeof expr) el = (int)sizeof expr - 1;
            for (int q = 0; q < el; q++)
                expr[q] = s[j + 2 + q];
            expr[el] = '\0';
            char pexpr[SH_WORD_MAX];
            preprocess_arith(expr, pexpr, sizeof pexpr);
            long v = 0;
            if (eval_arith(pexpr, &v) != 0) {
                err2("sh: arithmetic error: ", expr, "");
                shell_exit_flag = 1;
                shell_exit_code = 2;
                e->i = last_close + 2;
                if (s[last_close + 1] != ')')
                    e->i = last_close + 1;
                return;
            }
            char nb[32];
            int no = 0;
            app_num(nb, &no, sizeof nb, v);
            nb[no] = '\0';
            e->started = 1;
            exp_apps(e, b, nb);
            e->i = last_close + 2;
            if (s[last_close + 1] != ')') {
                /* tolerate missing second ')' */
                e->i = last_close + 1;
            }
            return;
        }
        /* command substitution $( ... ) */
        int depth = 0;
        int k = j + 1;
        char in_quote = 0;
        while (s[k] != '\0') {
            char ch = s[k];
            if (in_quote != 0) {
                if (ch == '\\' && in_quote == '"' && s[k + 1] != '\0')
                    k++;
                else if (ch == in_quote)
                    in_quote = 0;
                k++;
                continue;
            }
            if (ch == '\\' && s[k + 1] != '\0') {
                k += 2;
                continue;
            }
            if (ch == '\'' || ch == '"') {
                in_quote = ch;
                k++;
                continue;
            }
            if (ch == '(')
                depth++;
            else if (ch == ')') {
                if (sh_cmd_incomplete(s + j + 1, k - (j + 1))) {
                    k++;
                    continue;
                }
                if (depth == 0)
                    break;
                depth--;
            }
            k++;
        }
        if (s[k] != ')') {
            err_str("sh: syntax error: missing )\n");
            e->i = j + 1;
            return;
        }
        char cmd[SH_WORD_MAX];
        int cl = k - (j + 1);
        if (cl >= (int)sizeof cmd) cl = (int)sizeof cmd - 1;
        for (int q = 0; q < cl; q++)
            cmd[q] = s[j + 1 + q];
        cmd[cl] = '\0';
        int save_status = last_status;
        run_cmdsub(cmd);
        last_status = save_status;
        e->i = k + 1;
        e->started = 1;
        if (e->quoted || e->nosplit) {
            exp_apps(e, b, csub_buf);
        } else {
            int n = split_ifs_fields(csub_buf, &split_buf[0][0], SH_FIELD_MAX, SH_MAX_FIELDS);
            for (int q = 0; q < n; q++) {
                exp_apps(e, b, split_buf[q]);
                exp_note_glob(e, split_buf[q]);
                e->started = 1;
                if (q < n - 1)
                    exp_flush(e, x, b, 1);
            }
            if (n == 0)
                e->started = 1;
        }
        return;
    }
    if (c == '{') {
        int depth = 0;
        int k = j;
        char in_quote = 0;
        while (s[k] != '\0') {
            char ch = s[k];
            if (in_quote != 0) {
                if (ch == '\\' && in_quote == '"' && s[k + 1] != '\0')
                    k++;
                else if (ch == in_quote)
                    in_quote = 0;
                k++;
                continue;
            }
            if (ch == '\\' && s[k + 1] != '\0') {
                k += 2;
                continue;
            }
            if (ch == '\'' || ch == '"') {
                in_quote = ch;
                k++;
                continue;
            }
            if (ch == '{')
                depth++;
            else if (ch == '}') {
                depth--;
                if (depth == 0)
                    break;
            }
            k++;
        }
        if (s[k] != '}') {
            err_str("sh: syntax error: missing }\n");
            e->i = j + 1;
            return;
        }
        char content[SH_WORD_MAX];
        int cl = k - (j + 1);
        if (cl >= (int)sizeof content) cl = (int)sizeof content - 1;
        for (int q = 0; q < cl; q++)
            content[q] = s[j + 1 + q];
        content[cl] = '\0';
        e->i = k + 1;
        expand_braces(e, x, b, content);
        return;
    }
    if (c == '-') {
        char opts[8];
        int on = 0;
        if (errexit) opts[on++] = 'e';
        if (nounset_flag) opts[on++] = 'u';
        if (noglob_flag) opts[on++] = 'f';
        if (xtrace_flag) opts[on++] = 'x';
        opts[on] = '\0';
        e->started = 1;
        exp_apps(e, b, opts);
        e->i = j + 1;
        return;
    }
    if (c == '?') {
        char nb[24];
        int no = 0;
        app_num(nb, &no, sizeof nb, last_status);
        nb[no] = '\0';
        e->started = 1;
        exp_apps(e, b, nb);
        e->i = j + 1;
        return;
    }
    if (c == '$') {
        char nb[24];
        int no = 0;
        app_num(nb, &no, sizeof nb, shell_pid);
        nb[no] = '\0';
        e->started = 1;
        exp_apps(e, b, nb);
        e->i = j + 1;
        return;
    }
    if (c == '!') {
        char nb[24];
        int no = 0;
        app_num(nb, &no, sizeof nb, last_bg_pid);
        nb[no] = '\0';
        e->started = 1;
        exp_apps(e, b, nb);
        e->i = j + 1;
        return;
    }
    if (c == '#') {
        char nb[24];
        int no = 0;
        app_num(nb, &no, sizeof nb, npos);
        nb[no] = '\0';
        e->started = 1;
        exp_apps(e, b, nb);
        e->i = j + 1;
        return;
    }
    if (c == '0') {
        e->started = 1;
        exp_apps(e, b, shell_name);
        e->i = j + 1;
        return;
    }
    if (c == '@' || c == '*') {
        e->i = j + 1;
        if (c == '*') {
            if (e->quoted || e->nosplit) {
                const char *ifs = var_get("IFS");
                char sep = (ifs == 0) ? ' ' : ifs[0];
                char joined[SH_PARAM_MAX * 2];
                int o = 0;
                for (int n = 1; n <= npos; n++) {
                    if (n > 1 && sep != '\0')
                        app_ch(joined, &o, sizeof joined, sep);
                    app_strn(joined, &o, sizeof joined, param_get(n));
                }
                joined[o] = '\0';
                e->started = 1;
                exp_apps(e, b, joined);
                return;
            }
            /* unquoted $*: each parameter is split like $@ */
            for (int n = 1; n <= npos; n++) {
                append_value(e, x, b, param_get(n));
                if (n < npos)
                    exp_flush(e, x, b, 1);
            }
            if (npos == 0)
                e->started = 1;
            return;
        }
        if (npos == 0) {
            if (e->quoted)
                e->started = 1;
            return;
        }
        if (e->quoted || e->nosplit) {
            for (int n = 1; n <= npos; n++) {
                exp_apps(e, b, param_get(n));
                e->started = 1;
                if (n < npos)
                    exp_flush(e, x, b, 1);
            }
            return;
        }
        /* unquoted $@: each parameter is split on IFS; the prefix stays on
         * the first field and the suffix on the last one (POSIX). */
        for (int n = 1; n <= npos; n++) {
            const char *pv = param_get(n);
            int nf = split_ifs_fields(pv, &split_buf[0][0], SH_FIELD_MAX, SH_MAX_FIELDS);
            for (int q = 0; q < nf; q++) {
                exp_apps(e, b, split_buf[q]);
                exp_note_glob(e, split_buf[q]);
                e->started = 1;
                if (q < nf - 1 || n < npos)
                    exp_flush(e, x, b, 1);
            }
        }
        return;
    }
    if (sh_isdigit((unsigned char)c)) {
        int n = c - '0';
        e->i = j + 1;
        append_param(e, x, b, n);
        return;
    }
    if (!sh_isname_start((unsigned char)c)) {
        exp_app(e, b, '$');
        e->i = j;
        return;
    }
    char nm[VAR_NAME];
    int k = 0;
    int q = j;
    while (sh_isname((unsigned char)s[q])) {
        if (k < VAR_NAME - 1)
            nm[k++] = s[q];
        q++;
    }
    nm[k] = '\0';
    e->i = q;
    if (wc_streq(nm, "LINENO")) {
        char nb[24];
        int no = 0;
        app_num(nb, &no, sizeof nb, current_lineno);
        nb[no] = '\0';
        append_value(e, x, b, nb);
    } else {
        const char *vv = var_get(nm);
        if (vv == 0 && nounset_flag) {
            nounset_error(nm, e, x, b);
            return;
        }
        append_value(e, x, b, vv != 0 ? vv : "");
    }
}

static const char *backtick_body(const char *s, int *ip, char *out, int cap)
{
    /* s[*ip] is the opening backtick; copy body, unescape \` \\ \$, return
     * position after closing backtick via *ip. */
    int i = *ip + 1;
    int o = 0;
    while (s[i] != '\0' && s[i] != '`') {
        if (s[i] == '\\' && s[i + 1] != '\0' &&
            (s[i + 1] == '`' || s[i + 1] == '\\' || s[i + 1] == '$')) {
            i++;
        }
        if (o + 1 < cap)
            out[o++] = s[i];
        i++;
    }
    out[o] = '\0';
    if (s[i] == '`')
        i++;
    *ip = i;
    return out;
}

static int expand_word_mode(const char *raw, struct xw *x, int nosplit)
{
    x->n = 0;
    struct expstate e;
    struct expbuf b;
    e.s = raw;
    e.i = 0;
    e.quoted = 0;
    e.nosplit = nosplit;
    e.o = 0;
    e.started = 0;
    e.glob = 0;
    b.cur[0] = '\0';
    while (raw[e.i] != '\0') {
        char c = raw[e.i];
        if ((c == ' ' || c == '\t' || c == '\n') && !e.quoted && !nosplit) {
            const char *ifs = var_get("IFS");
            int in_ifs = (ifs == 0) ? 1 : 0;
            if (ifs != 0)
                for (const char *ip = ifs; *ip != '\0'; ip++)
                    if (*ip == c) { in_ifs = 1; break; }
            if (in_ifs) {
                if (e.started || e.o > 0)
                    exp_flush(&e, x, &b, 1);
                e.i++;
                continue;
            }
        }
        if (c == '\'') {
            e.i++;
            e.started = 1;
            while (raw[e.i] != '\0' && raw[e.i] != '\'')
                exp_app(&e, &b, raw[e.i++]);
            if (raw[e.i] == '\'')
                e.i++;
            continue;
        }
        if (c == '"') {
            e.i++;
            e.quoted = 1;
            e.started = 1;
            while (raw[e.i] != '\0' && raw[e.i] != '"') {
                char ch = raw[e.i];
                if (ch == '\\' && raw[e.i + 1] != '\0' &&
                    (raw[e.i + 1] == '"' || raw[e.i + 1] == '\\' ||
                     raw[e.i + 1] == '$' || raw[e.i + 1] == '`')) {
                    e.i++;
                    exp_app(&e, &b, raw[e.i++]);
                } else if (ch == '$') {
                    expand_dollar(&e, x, &b);
                } else if (ch == '`') {
                    int pos = e.i;
                    char tmp[SH_WORD_MAX];
                    backtick_body(raw, &pos, tmp, sizeof tmp);
                    e.i = pos;
                    int sv = last_status;
                    run_cmdsub(tmp);
                    last_status = sv;
                    e.started = 1;
                    exp_apps(&e, &b, csub_buf);
                } else {
                    exp_app(&e, &b, ch);
                    e.i++;
                }
            }
            if (raw[e.i] == '"')
                e.i++;
            e.quoted = 0;
            continue;
        }
        if (c == '\\') {
            e.i++;
            if (raw[e.i] == '\n') {
                e.i++;
                continue;
            }
            if (raw[e.i] != '\0') {
                e.started = 1;
                exp_app(&e, &b, raw[e.i++]);
            }
            continue;
        }
        if (c == '$') {
            expand_dollar(&e, x, &b);
            continue;
        }
        if (c == '`') {
            int pos = e.i;
            char tmp[SH_WORD_MAX];
            backtick_body(raw, &pos, tmp, sizeof tmp);
            e.i = pos;
            int sv = last_status;
            run_cmdsub(tmp);
            last_status = sv;
            e.started = 1;
            if (e.nosplit) {
                exp_apps(&e, &b, csub_buf);
            } else {
                int n = split_ifs_fields(csub_buf, &split_buf[0][0], SH_FIELD_MAX, SH_MAX_FIELDS);
                for (int q = 0; q < n; q++) {
                    exp_apps(&e, &b, split_buf[q]);
                    exp_note_glob(&e, split_buf[q]);
                    e.started = 1;
                    if (q < n - 1)
                        exp_flush(&e, x, &b, 1);
                }
            }
            continue;
        }
        if (c == '~' && (e.i == 0 || (raw[e.i - 1] == '=' && e.i > 1))) {
            int okpos = 1;
            if (e.i > 0) {
                if (!sh_isname_start((unsigned char)raw[0]))
                    okpos = 0;
                for (int t = 0; t < e.i - 1 && okpos; t++)
                    if (!sh_isname((unsigned char)raw[t]))
                        okpos = 0;
            }
            if (okpos) {
                int te = e.i + 1;
                while (raw[te] != '\0' && raw[te] != '/' && raw[te] != '"' &&
                       raw[te] != '\'' && raw[te] != '\\' && raw[te] != '$')
                    te++;
                char uname[VAR_NAME];
                int ul = te - (e.i + 1);
                if (ul >= VAR_NAME) ul = VAR_NAME - 1;
                for (int t = 0; t < ul; t++)
                    uname[t] = raw[e.i + 1 + t];
                uname[ul] = '\0';
                char home[SH_FIELD_MAX];
                int have = 0;
                if (ul == 0) {
                    const char *hv = var_get("HOME");
                    if (hv == 0 || hv[0] == '\0') hv = "/home/user";
                    copy_bounded(home, sizeof home, hv);
                    have = 1;
                } else {
                    have = sh_user_home(uname, home, (int)sizeof home);
                }
                if (have) {
                    exp_apps(&e, &b, home);
                    e.started = 1;
                    e.i = te;
                    continue;
                }
            }
        }
        if (c == '*' || c == '?' || c == '[')
            if (!e.quoted && !nosplit)
                e.glob = 1;
        e.started = 1;
        exp_app(&e, &b, c);
        e.i++;
    }
    exp_flush(&e, x, &b, e.started || e.o > 0);
    return x->n;
}

static int expand_single(const char *raw, char *out, int cap)
{
    if (single_xw_depth >= SH_SINGLE_XW_POOL) {
        out[0] = '\0';
        return 0;
    }
    struct xw *tmp = &single_xw_pool[single_xw_depth++];
    expand_word_mode(raw, tmp, 1);
    if (tmp->n == 0) {
        single_xw_depth--;
        out[0] = '\0';
        return 0;
    }
    int o = 0;
    for (int k = 0; k < tmp->n; k++) {
        if (k > 0)
            app_ch(out, &o, cap, ' ');
        app_strn(out, &o, cap, tmp->f[k].s);
    }
    out[o] = '\0';
    single_xw_depth--;
    return o;
}

/* --- globbing --------------------------------------------------------- */

static int cmd_add_arg(char **argv, int *argc, int max, const char *s)
{
    if (*argc >= max)
        return -1;
    copy_bounded(argstore[*argc], SH_FIELD_MAX, s);
    argv[*argc] = argstore[*argc];
    (*argc)++;
    return 0;
}

static int sh_strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int path_has_glob(const char *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] == '*' || s[i] == '?' || s[i] == '[')
            return 1;
    return 0;
}

/* Recursive pathname expansion, one path component at a time (POSIX):
 * star-slash-x.txt and a/star/x.c expand every component, not only the
 * last one. */
static void glob_rec(const char *prefix, const char *rest,
                     char out[][SH_FIELD_MAX], int max, int *count, int depth)
{
    if (depth > 16 || *count >= max)
        return;
    if (*rest == '\0') {
        if (prefix[0] != '\0') {
            copy_bounded(out[*count], SH_FIELD_MAX, prefix);
            (*count)++;
        }
        return;
    }
    const char *slash = 0;
    for (const char *q = rest; *q != '\0'; q++)
        if (*q == '/')
            slash = q;
    /* slash is the first slash: use first component, not last */
    slash = 0;
    for (const char *q = rest; *q != '\0'; q++)
        if (*q == '/') { slash = q; break; }
    int clen = slash ? (int)(slash - rest) : (int)wc_strlen(rest);
    const char *tail = slash ? slash + 1 : 0;
    char comp[128];
    if (clen >= (int)sizeof comp) clen = (int)sizeof comp - 1;
    for (int i = 0; i < clen; i++)
        comp[i] = rest[i];
    comp[clen] = '\0';
    if (!path_has_glob(comp, clen)) {
        if (clen == 0) {
            /* empty component: keep the slash and continue */
            char np[SH_FIELD_MAX];
            int o = 0;
            if (prefix[0] == '\0') app_ch(np, &o, sizeof np, '/');
            else { app_strn(np, &o, sizeof np, prefix); app_ch(np, &o, sizeof np, '/'); }
            np[o] = '\0';
            glob_rec(np, tail ? tail : "", out, max, count, depth + 1);
            return;
        }
        char np[SH_FIELD_MAX];
        int o = 0;
        if (prefix[0] == '\0') {
            app_strn(np, &o, sizeof np, comp);
        } else if (wc_streq(prefix, "/")) {
            app_ch(np, &o, sizeof np, '/');
            app_strn(np, &o, sizeof np, comp);
        } else {
            app_strn(np, &o, sizeof np, prefix);
            app_ch(np, &o, sizeof np, '/');
            app_strn(np, &o, sizeof np, comp);
        }
        np[o] = '\0';
        if (tail == 0) {
            /* final literal component: keep only if the path exists */
            struct wc_stat st;
            if (wc_lstat(np, &st) == 0) {
                copy_bounded(out[*count], SH_FIELD_MAX, np);
                (*count)++;
            }
        } else {
            glob_rec(np, tail, out, max, count, depth + 1);
        }
        return;
    }
    const char *dir = prefix[0] == '\0' ? "." : prefix;
    static char names[512][128];
    int nn = 0;
    for (unsigned long idx = 0; idx < 512; idx++) {
        struct wc_dirent de;
        if (wc_readdir(dir, idx, &de) < 0)
            break;
        unsigned long nl = wc_strnlen(de.name, sizeof de.name);
        if (nl == 0 || nl >= sizeof names[0])
            continue;
        if (de.name[0] == '.' && comp[0] != '.')
            continue;
        char name[128];
        for (unsigned long k = 0; k < nl; k++)
            name[k] = de.name[k];
        name[nl] = '\0';
        if (!shc_wild_match_utf8(comp, name, sh_utf8_mode()))
            continue;
        copy_bounded(names[nn++], 128, name);
        if (nn >= 512)
            break;
    }
    for (int i = 1; i < nn; i++) {
        char key[128];
        copy_bounded(key, sizeof key, names[i]);
        int j = i - 1;
        while (j >= 0 && sh_strcmp(names[j], key) > 0) {
            copy_bounded(names[j + 1], 128, names[j]);
            j--;
        }
        copy_bounded(names[j + 1], 128, key);
    }
    for (int i = 0; i < nn && *count < max; i++) {
        char np[SH_FIELD_MAX];
        int o = 0;
        if (prefix[0] == '\0') {
            app_strn(np, &o, sizeof np, names[i]);
        } else if (wc_streq(prefix, "/")) {
            app_ch(np, &o, sizeof np, '/');
            app_strn(np, &o, sizeof np, names[i]);
        } else {
            app_strn(np, &o, sizeof np, prefix);
            app_ch(np, &o, sizeof np, '/');
            app_strn(np, &o, sizeof np, names[i]);
        }
        np[o] = '\0';
        if (tail == 0)
            glob_rec(np, "", out, max, count, depth + 1);
        else
            glob_rec(np, tail, out, max, count, depth + 1);
    }
}

static void cmd_add_glob(char **argv, int *argc, int max, const char *pat)
{
    int room = max - *argc;
    if (room > SH_ARGS_MAX) room = SH_ARGS_MAX;
    if (room < 0) room = 0;
    static char m[SH_ARGS_MAX][SH_FIELD_MAX];
    int nm = 0;
    if (pat[0] == '/')
        glob_rec("/", pat + 1, m, room, &nm, 0);
    else
        glob_rec("", pat, m, room, &nm, 0);
    /* POSIX shells return glob matches sorted. */
    for (int i = 1; i < nm; i++) {
        char key[SH_FIELD_MAX];
        copy_bounded(key, sizeof key, m[i]);
        int j = i - 1;
        while (j >= 0 && sh_strcmp(m[j], key) > 0) {
            copy_bounded(m[j + 1], SH_FIELD_MAX, m[j]);
            j--;
        }
        copy_bounded(m[j + 1], SH_FIELD_MAX, key);
    }
    for (int i = 0; i < nm; i++)
        cmd_add_arg(argv, argc, max, m[i]);
    if (nm == 0)
        cmd_add_arg(argv, argc, max, pat);
}

static int has_glob_chars(const char *s)
{
    for (; *s != '\0'; s++)
        if (*s == '*' || *s == '?' || *s == '[')
            return 1;
    return 0;
}

/* --- redirections ----------------------------------------------------- */

static long open_out(const char *path, int append)
{
    long flags = WC_O_WRONLY | WC_O_CREAT | (append ? WC_O_APPEND : WC_O_TRUNC);
    return wc_open_flags(path, flags);
}

struct applied_redirs {
    int saved[10];
    int active;
};

/* --- here-documents: bodies stream to tmpfs, no fixed body size --------- */
#define HD_MAX 64
static char hd_path[HD_MAX][64];
static char hd_exp_path[HD_MAX][64];
static int hd_quoted[HD_MAX];
static int hd_count;
static char hd_src[SH_SCRIPT_MAX + 1];

static int hd_path_for(int id, char *out, int cap)
{
    int pid = (int)wc_getpid();
    int o = 0;
    app_strn(out, &o, cap, "/tmp/.wc_hd_");
    app_num(out, &o, cap, pid);
    app_ch(out, &o, cap, '_');
    app_num(out, &o, cap, id);
    out[o] = '\0';
    return o;
}

static int hd_exp_path_for(int id, char *out, int cap)
{
    int pid = (int)wc_getpid();
    int o = 0;
    app_strn(out, &o, cap, "/tmp/.wc_hdx_");
    app_num(out, &o, cap, pid);
    app_ch(out, &o, cap, '_');
    app_num(out, &o, cap, id);
    out[o] = '\0';
    return o;
}

static int hd_find_path(const char *p)
{
    for (int i = 0; i < hd_count; i++)
        if (wc_streq(hd_path[i], p))
            return i;
    return -1;
}

static void hd_fd_write_all(long fd, const char *b, int n)
{
    int off = 0;
    while (off < n) {
        long w = wc_write(fd, b + off, (unsigned long)(n - off));
        if (w <= 0) break;
        off += (int)w;
    }
}

static int hd_getc(long fd, int *ungot)
{
    if (*ungot >= 0) {
        int c = *ungot;
        *ungot = -1;
        return c;
    }
    unsigned char b;
    long r = wc_read(fd, &b, 1);
    return r > 0 ? (int)b : -1;
}

struct hd_out {
    long fd;
    char buf[256];
    int n;
};

static void hd_outc(struct hd_out *o, int c)
{
    o->buf[o->n++] = (char)c;
    if (o->n == (int)sizeof o->buf) {
        wc_write(o->fd, o->buf, (unsigned long)o->n);
        o->n = 0;
    }
}

static void hd_outs(struct hd_out *o, const char *s)
{
    while (*s != '\0')
        hd_outc(o, *s++);
}

static void hd_outflush(struct hd_out *o)
{
    if (o->n > 0)
        wc_write(o->fd, o->buf, (unsigned long)o->n);
    o->n = 0;
}

/* Expand $VAR, ${...}, $(...), `...` and backslash escapes in a here-doc
 * body, streaming from `in` to `outfd`: the body can be as large as the
 * tmpfs file limit, with no fixed 2048-byte buffer. */
static void hd_expand_stream(long in, long outfd)
{
    char tok[SH_WORD_MAX];
    char val[SH_FIELD_MAX];
    struct hd_out out;
    out.fd = outfd;
    out.n = 0;
    int ungot = -1;
    for (;;) {
        int c = hd_getc(in, &ungot);
        if (c < 0)
            break;
        if (c == '\\') {
            int n = hd_getc(in, &ungot);
            if (n < 0) { hd_outc(&out, '\\'); break; }
            if (n == '\n') continue;
            if (n == '$' || n == '`' || n == '\\') { hd_outc(&out, n); continue; }
            hd_outc(&out, '\\');
            hd_outc(&out, n);
            continue;
        }
        if (c == '$' || c == '`') {
            int tl = 0;
            tok[tl++] = (char)c;
            if (c == '`') {
                for (;;) {
                    int ch = hd_getc(in, &ungot);
                    if (ch < 0) break;
                    if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)ch;
                    if (ch == '`') break;
                    if (ch == '\\') {
                        int c2 = hd_getc(in, &ungot);
                        if (c2 < 0) break;
                        if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)c2;
                        if (c2 == '`') break;
                    }
                }
            } else {
                int next = hd_getc(in, &ungot);
                if (next < 0) { hd_outc(&out, '$'); break; }
                if (next == '{') {
                    int depth = 1, iq = 0, esc = 0;
                    if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)next;
                    while (depth > 0) {
                        int ch = hd_getc(in, &ungot);
                        if (ch < 0) break;
                        if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)ch;
                        if (esc) { esc = 0; continue; }
                        if (iq != 0) {
                            if (ch == '\\' && iq == '"') esc = 1;
                            else if (ch == iq) iq = 0;
                            continue;
                        }
                        if (ch == '\\') { esc = 1; continue; }
                        if (ch == '\'' || ch == '"') { iq = ch; continue; }
                        if (ch == '{') depth++;
                        else if (ch == '}') depth--;
                    }
                } else if (next == '(') {
                    int depth = 1, iq = 0, esc = 0;
                    if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)next;
                    while (depth > 0) {
                        int ch = hd_getc(in, &ungot);
                        if (ch < 0) break;
                        if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)ch;
                        if (esc) { esc = 0; continue; }
                        if (iq != 0) {
                            if (ch == '\\' && iq == '"') esc = 1;
                            else if (ch == iq) iq = 0;
                            continue;
                        }
                        if (ch == '\\') { esc = 1; continue; }
                        if (ch == '\'' || ch == '"') { iq = ch; continue; }
                        if (ch == '(') depth++;
                        else if (ch == ')') {
                            if (tl >= 3 && sh_cmd_incomplete(tok + 2, tl - 3))
                                continue;
                            depth--;
                        }
                    }
                } else if (sh_isname((unsigned char)next) ||
                           sh_isdigit((unsigned char)next) || next == '?' ||
                           next == '#' || next == '$' || next == '!' ||
                           next == '@' || next == '*') {
                    if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)next;
                    if (sh_isname((unsigned char)next)) {
                        for (;;) {
                            int ch = hd_getc(in, &ungot);
                            if (ch < 0) break;
                            if (sh_isname((unsigned char)ch)) {
                                if (tl < SH_WORD_MAX - 1) tok[tl++] = (char)ch;
                            } else {
                                ungot = ch;
                                break;
                            }
                        }
                    }
                } else {
                    hd_outc(&out, '$');
                    hd_outc(&out, next);
                    continue;
                }
            }
            tok[tl] = '\0';
            val[0] = '\0';
            expand_single(tok, val, (int)sizeof val);
            hd_outs(&out, val);
            continue;
        }
        hd_outc(&out, c);
    }
    hd_outflush(&out);
}

static int hd_expand_file(int id)
{
    long in = wc_open(hd_path[id]);
    if (in < 0)
        return -1;
    long out = wc_open_flags(hd_exp_path[id],
                             WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (out < 0) {
        wc_close(in);
        return -1;
    }
    hd_expand_stream(in, out);
    wc_close(out);
    wc_close(in);
    return 0;
}

/* Rewrite `<<EOF`, `<<-EOF`, `<<'EOF'` and `<<"EOF"` into an input redirection
 * to a private tmpfs file and stream the body lines after the command's
 * newline straight to that file. Returns 0 on success, -1 on an unterminated
 * body. No body-size ceiling and up to HD_MAX here-docs per command. */
static int hd_prepare(const char *in, char *out, int cap)
{
    int o = 0;
    int pend_id[HD_MAX], pend_strip[HD_MAX], np = 0;
    char pend_delim[HD_MAX][64];
    const char *p = in;
    int quote = 0;
    while (*p != '\0') {
        char c = *p;
        if (quote) {
            if (o < cap - 1) out[o++] = c;
            if (c == '\\' && quote == '"' && p[1] != '\0') {
                p++;
                if (o < cap - 1) out[o++] = *p;
                p++;
                continue;
            }
            if ((quote == '\'' && c == '\'') || (quote == '"' && c == '"'))
                quote = 0;
            p++;
            continue;
        }
        if (c == '\\' && p[1] != '\0') {
            if (o < cap - 1) out[o++] = c;
            p++;
            if (o < cap - 1) out[o++] = *p;
            p++;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            if (o < cap - 1) out[o++] = c;
            p++;
            continue;
        }
        if (c == '#' && (p == in || p[-1] == ' ' || p[-1] == '\t' ||
                         p[-1] == '\n' || p[-1] == ';' || p[-1] == '&' ||
                         p[-1] == '|')) {
            while (*p != '\0' && *p != '\n') {
                if (o < cap - 1) out[o++] = *p;
                p++;
            }
            continue;
        }
        if (c == '$' && (p[1] == '(' || p[1] == '{')) {
            /* Do not mistake arithmetic `1<<4` or `${...}` for a here-doc. */
            char open = p[1], close = p[1] == '(' ? ')' : '}';
            int depth = 0, inq = 0, esc = 0;
            const char *q = p + 1;
            while (*q != '\0') {
                char ch = *q;
                if (esc) { esc = 0; q++; continue; }
                if (inq != 0) {
                    if (ch == '\\' && inq == '"') esc = 1;
                    else if (ch == inq) inq = 0;
                    q++;
                    continue;
                }
                if (ch == '\\') { esc = 1; q++; continue; }
                if (ch == '\'' || ch == '"') { inq = ch; q++; continue; }
                if (ch == open) depth++;
                else if (ch == close) {
                    if (open == '(' && sh_cmd_incomplete(p + 2, (int)(q - (p + 2)))) {
                        q++;
                        continue;
                    }
                    depth--;
                    if (depth == 0) {
                        q++;
                        break;
                    }
                }
                q++;
            }
            while (p < q && o < cap - 1) out[o++] = *p++;
            continue;
        }
        if (c == '<' && p[1] == '<' && p[2] == '<') {
            if (o < cap - 3) { out[o++] = '<'; out[o++] = '<'; out[o++] = '<'; }
            p += 3;
            continue;
        }
        if (c == '<' && p[1] == '<' && p[2] != '<') {
            const char *q = p + 2;
            int strip = 0;
            if (*q == '-') { strip = 1; q++; }
            while (*q == ' ' || *q == '\t') q++;
            char delim[64]; int dl = 0; int quoted = 0;
            while (*q != '\0' && *q != ' ' && *q != '\t' && *q != '\n' &&
                   *q != ';' && *q != '&' && *q != '|' && *q != '<' && *q != '>') {
                if (*q == '\'' || *q == '"') {
                    char qc = *q++;
                    quoted = 1;
                    while (*q != '\0' && *q != qc) {
                        if (dl < 63) delim[dl++] = *q;
                        q++;
                    }
                    if (*q == qc) q++;
                } else if (*q == '\\' && q[1] != '\0') {
                    quoted = 1; q++;
                    if (dl < 63) delim[dl++] = *q;
                    q++;
                } else {
                    if (dl < 63) delim[dl++] = *q;
                    q++;
                }
            }
            delim[dl] = '\0';
            if (dl == 0 || hd_count >= HD_MAX) {
                while (p < q && o < cap - 1) out[o++] = *p++;
                continue;
            }
            int id = hd_count++;
            hd_path_for(id, hd_path[id], (int)sizeof hd_path[id]);
            hd_exp_path_for(id, hd_exp_path[id], (int)sizeof hd_exp_path[id]);
            hd_quoted[id] = quoted;
            if (np < HD_MAX) {
                pend_id[np] = id;
                pend_strip[np] = strip;
                int z = 0;
                while (delim[z] && z < 63) { pend_delim[np][z] = delim[z]; z++; }
                pend_delim[np][z] = '\0';
                np++;
            }
            if (o < cap - 2) { out[o++] = '<'; out[o++] = ' '; }
            for (int z = 0; hd_path[id][z] && o < cap - 1; z++) out[o++] = hd_path[id][z];
            p = q;
            continue;
        }
        if (o < cap - 1) out[o++] = c;
        if (c == '\n' && np > 0) {
            p++;             /* move from the command's newline to the body */
            for (int k = 0; k < np; k++) {
                int id = pend_id[k];
                long fd = wc_open_flags(hd_path[id],
                                        WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
                if (fd < 0) { out[o] = '\0'; return -1; }
                for (;;) {
                    if (*p == '\0') {
                        wc_close(fd);
                        out[o] = '\0';
                        return -1;
                    }
                    const char *ls = p;
                    while (*p != '\0' && *p != '\n') p++;
                    int ll = (int)(p - ls);
                    const char *lcheck = ls;
                    int lclen = ll;
                    if (pend_strip[k]) {
                        while (lclen > 0 && *lcheck == '\t') { lcheck++; lclen--; }
                    }
                    int pdl = (int)wc_strlen(pend_delim[k]);
                    int is_end = (lclen == pdl);
                    for (int z = 0; is_end && z < pdl; z++)
                        if (lcheck[z] != pend_delim[k][z]) is_end = 0;
                    if (is_end) {
                        if (*p == '\n') p++;
                        break;
                    }
                    const char *bc = ls;
                    int bcl = ll;
                    if (pend_strip[k]) {
                        while (bcl > 0 && *bc == '\t') { bc++; bcl--; }
                    }
                    hd_fd_write_all(fd, bc, bcl);
                    if (*p == '\n') {
                        hd_fd_write_all(fd, "\n", 1);
                        p++;
                    }
                    if (*p == '\0') {
                        wc_close(fd);
                        out[o] = '\0';
                        return -1;
                    }
                }
                wc_close(fd);
            }
            np = 0;
            continue;   /* p already points past the delimiter newline */
        }
        p++;
    }
    out[o] = '\0';
    if (np > 0)
        return -1;
    return 0;
}

static int hd_tty_readline(char *buf, int cap, int *too_long)
{
    out_str(STDOUT_FILENO, "> ");
    int len = 0;
    *too_long = 0;
    for (;;) {
        char ch;
        long r = wc_read(STDIN_FILENO, &ch, 1);
        if (r <= 0) {
            if (len == 0)
                return -1;
            break;
        }
        if (ch == '\r' || ch == '\n') {
            out_str(STDOUT_FILENO, "\n");
            break;
        }
        if (ch == '\b' || ch == 127) {
            if (len > 0) {
                len--;
                out_str(STDOUT_FILENO, "\b \b");
            }
            continue;
        }
        if (ch >= 32) {
            if (len + 1 < cap) buf[len++] = ch;
            else *too_long = 1;
            wc_write(STDOUT_FILENO, &ch, 1);
        }
    }
    buf[len] = '\0';
    return len;
}

/* Interactive here-documents: rewrite one typed command line, then read the
 * body lines from the terminal until each delimiter, streaming them to the
 * tmpfs file. Returns 0 on success, -1 on EOF before a delimiter. */
static int hd_interactive_prepare(const char *in, char *out, int cap)
{
    int o = 0;
    int pend_id[HD_MAX], pend_strip[HD_MAX], np = 0;
    char pend_delim[HD_MAX][64];
    const char *p = in;
    int quote = 0;
    while (*p != '\0') {
        char c = *p;
        if (quote) {
            if (o < cap - 1) out[o++] = c;
            if (c == '\\' && quote == '"' && p[1] != '\0') {
                p++;
                if (o < cap - 1) out[o++] = *p;
                p++;
                continue;
            }
            if ((quote == '\'' && c == '\'') || (quote == '"' && c == '"'))
                quote = 0;
            p++;
            continue;
        }
        if (c == '\\' && p[1] != '\0') {
            if (o < cap - 1) out[o++] = c;
            p++;
            if (o < cap - 1) out[o++] = *p;
            p++;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            if (o < cap - 1) out[o++] = c;
            p++;
            continue;
        }
        if (c == '#' && (p == in || p[-1] == ' ' || p[-1] == '\t' ||
                         p[-1] == '\n' || p[-1] == ';' || p[-1] == '&' ||
                         p[-1] == '|')) {
            while (*p != '\0' && *p != '\n') {
                if (o < cap - 1) out[o++] = *p;
                p++;
            }
            continue;
        }
        if (c == '$' && (p[1] == '(' || p[1] == '{')) {
            /* Do not mistake arithmetic `1<<4` or `${...}` for a here-doc. */
            char open = p[1], close = p[1] == '(' ? ')' : '}';
            int depth = 0, inq = 0, esc = 0;
            const char *q = p + 1;
            while (*q != '\0') {
                char ch = *q;
                if (esc) { esc = 0; q++; continue; }
                if (inq != 0) {
                    if (ch == '\\' && inq == '"') esc = 1;
                    else if (ch == inq) inq = 0;
                    q++;
                    continue;
                }
                if (ch == '\\') { esc = 1; q++; continue; }
                if (ch == '\'' || ch == '"') { inq = ch; q++; continue; }
                if (ch == open) depth++;
                else if (ch == close) {
                    if (open == '(' && sh_cmd_incomplete(p + 2, (int)(q - (p + 2)))) {
                        q++;
                        continue;
                    }
                    depth--;
                    if (depth == 0) {
                        q++;
                        break;
                    }
                }
                q++;
            }
            while (p < q && o < cap - 1) out[o++] = *p++;
            continue;
        }
        if (c == '<' && p[1] == '<' && p[2] == '<') {
            if (o < cap - 3) { out[o++] = '<'; out[o++] = '<'; out[o++] = '<'; }
            p += 3;
            continue;
        }
        if (c == '<' && p[1] == '<' && p[2] != '<') {
            const char *q = p + 2;
            int strip = 0;
            if (*q == '-') { strip = 1; q++; }
            while (*q == ' ' || *q == '\t') q++;
            char delim[64]; int dl = 0; int quoted = 0;
            while (*q != '\0' && *q != ' ' && *q != '\t' && *q != '\n' &&
                   *q != ';' && *q != '&' && *q != '|' && *q != '<' && *q != '>') {
                if (*q == '\'' || *q == '"') {
                    char qc = *q++;
                    quoted = 1;
                    while (*q != '\0' && *q != qc) {
                        if (dl < 63) delim[dl++] = *q;
                        q++;
                    }
                    if (*q == qc) q++;
                } else if (*q == '\\' && q[1] != '\0') {
                    quoted = 1; q++;
                    if (dl < 63) delim[dl++] = *q;
                    q++;
                } else {
                    if (dl < 63) delim[dl++] = *q;
                    q++;
                }
            }
            delim[dl] = '\0';
            if (dl == 0 || hd_count >= HD_MAX) {
                while (p < q && o < cap - 1) out[o++] = *p++;
                continue;
            }
            int id = hd_count++;
            hd_path_for(id, hd_path[id], (int)sizeof hd_path[id]);
            hd_exp_path_for(id, hd_exp_path[id], (int)sizeof hd_exp_path[id]);
            hd_quoted[id] = quoted;
            if (np < HD_MAX) {
                pend_id[np] = id;
                pend_strip[np] = strip;
                int z = 0;
                while (delim[z] && z < 63) { pend_delim[np][z] = delim[z]; z++; }
                pend_delim[np][z] = '\0';
                np++;
            }
            if (o < cap - 2) { out[o++] = '<'; out[o++] = ' '; }
            for (int z = 0; hd_path[id][z] && o < cap - 1; z++) out[o++] = hd_path[id][z];
            p = q;
            continue;
        }
        if (o < cap - 1) out[o++] = c;
        p++;
    }
    out[o] = '\0';
    for (int k = 0; k < np; k++) {
        int id = pend_id[k];
        long fd = wc_open_flags(hd_path[id],
                                WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            return -1;
        for (;;) {
            char line[SH_LINE_MAX];
            int too_long = 0;
            int ll = hd_tty_readline(line, (int)sizeof line, &too_long);
            if (ll < 0) {
                wc_close(fd);
                return -1;
            }
            const char *lcheck = line;
            int lclen = ll;
            if (pend_strip[k]) {
                while (lclen > 0 && *lcheck == '\t') { lcheck++; lclen--; }
            }
            int pdl = (int)wc_strlen(pend_delim[k]);
            int is_end = (!too_long && lclen == pdl);
            for (int z = 0; is_end && z < pdl; z++)
                if (lcheck[z] != pend_delim[k][z]) is_end = 0;
            if (is_end)
                break;
            const char *bc = line;
            int bcl = ll;
            if (pend_strip[k]) {
                while (bcl > 0 && *bc == '\t') { bc++; bcl--; }
            }
            hd_fd_write_all(fd, bc, bcl);
            hd_fd_write_all(fd, "\n", 1);
        }
        wc_close(fd);
    }
    return 0;
}

static int apply_redirs(const struct gredir *rs, int nr, char targets[][SH_FIELD_MAX])
{
    for (int i = 0; i < nr; i++) {
        const char *t = targets[i];
        switch (rs[i].type) {
        case R_IN: {
            int hdi = hd_find_path(t);
            if (hdi >= 0 && !hd_quoted[hdi]) {
                if (hd_expand_file(hdi) == 0)
                    t = hd_exp_path[hdi];
            }
            int tfd = rs[i].fd >= 0 ? rs[i].fd : 0;
            long fd = wc_open(t);
            if (fd < 0) {
                err2("sh: ", t, ": ");
                err2(sh_errno_text(fd), NULL, NULL);
                return -1;
            }
            if (fd != tfd) {
                wc_dup2(fd, tfd);
                wc_close(fd);
            }
            break;
        }
        case R_OUT:
        case R_APPEND: {
            int tfd = rs[i].fd >= 0 ? rs[i].fd : 1;
            long fd = open_out(t, rs[i].type == R_APPEND);
            if (fd < 0) {
                err2("sh: ", t, ": ");
                err2(sh_errno_text(fd), NULL, NULL);
                return -1;
            }
            if (fd != tfd) {
                wc_dup2(fd, tfd);
                wc_close(fd);
            }
            break;
        }
        case R_ERR:
        case R_ERRAPPEND: {
            int tfd = rs[i].fd >= 0 ? rs[i].fd : 2;
            long fd = open_out(t, rs[i].type == R_ERRAPPEND);
            if (fd < 0) {
                err2("sh: ", t, ": ");
                err2(sh_errno_text(fd), NULL, NULL);
                return -1;
            }
            if (fd != tfd) {
                wc_dup2(fd, tfd);
                wc_close(fd);
            }
            break;
        }
        case R_HERESTR: {
            char path[64];
            int o = 0;
            app_strn(path, &o, (int)sizeof path, "/tmp/.shhs");
            app_num(path, &o, (int)sizeof path, wc_getpid());
            app_ch(path, &o, (int)sizeof path, '-');
            app_num(path, &o, (int)sizeof path, (long)(herestr_seq++));
            path[o] = '\0';
            long wf = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
            if (wf < 0) {
                err2("sh: ", path, ": cannot create");
                return -1;
            }
            wc_write(wf, t, wc_strlen(t));
            wc_write(wf, "\n", 1);
            wc_close(wf);
            int tfd = rs[i].fd >= 0 ? rs[i].fd : 0;
            long fd = wc_open(path);
            if (fd < 0) {
                err2("sh: ", path, ": cannot open");
                return -1;
            }
            if (fd != tfd) {
                wc_dup2(fd, tfd);
                wc_close(fd);
            }
            (void)wc_unlink(path);
            break;
        }
        case R_DUP:
            if (rs[i].dup_from >= 0) {
                if (rs[i].dup_to >= 0)
                    (void)wc_dup2(rs[i].dup_to, rs[i].dup_from);
                else
                    (void)wc_close(rs[i].dup_from);
            }
            break;
        case R_ERRTOOUT:
            wc_dup2(STDOUT_FILENO, STDERR_FILENO);
            break;
        case R_OUTTOERR:
            wc_dup2(STDERR_FILENO, STDOUT_FILENO);
            break;
        }
    }
    return 0;
}

static void save_fds(int saved[10])
{
    int was_open[10];
    for (int f = 0; f < 10; f++)
        was_open[f] = wc_fcntl(f, WC_F_GETFD, 0) >= 0;
    for (int f = 0; f < 10; f++)
        saved[f] = was_open[f] ? (int)wc_dup(f) : -2;
}

static void restore_fds(int saved[10])
{
    for (int f = 0; f < 10; f++) {
        if (saved[f] >= 0) {
            wc_dup2(saved[f], f);
            wc_close(saved[f]);
            saved[f] = -1;
        }
    }
    for (int f = 0; f < 10; f++)
        if (saved[f] == -2)
            (void)wc_close(f);
}

static int expand_redir_targets(const struct gredir *rs, int nr,
                                char targets[8][SH_FIELD_MAX])
{
    for (int i = 0; i < nr; i++) {
        targets[i][0] = '\0';
        if (rs[i].type == R_ERRTOOUT || rs[i].type == R_OUTTOERR ||
            rs[i].type == R_DUP)
            continue;
        const char *raw = spool_get(rs[i].target);
        if (expand_single(raw, targets[i], SH_FIELD_MAX) == 0 && raw[0] != '\0') {
            /* keep empty name as error at open time */
        }
    }
    return 0;
}

/* --- builtins --------------------------------------------------------- */

static void reap_jobs(void);

static int builtin_cd(int argc, char **argv)
{
    const char *target = argc > 1 ? argv[1] : var_get("HOME");
    if (target == 0 || target[0] == '\0')
        target = "/";
    char old[128];
    if (argc > 1 && wc_streq(argv[1], "-")) {
        const char *op = var_get("OLDPWD");
        if (op != 0 && op[0] != '\0')
            target = op;
    }
    long r = wc_chdir(target);
    if (r < 0) {
        err2("sh: cd: ", target, ": no such directory");
        return 2;
    }
    const char *prev = var_get("PWD");
    if (prev != 0)
        copy_bounded(old, sizeof old, prev);
    char cwd[128];
    if (wc_getcwd(cwd, sizeof cwd) == 0) {
        if (old[0] != '\0') {
            var_set("OLDPWD", old, 1);
            wc_setenv("OLDPWD", old);
        }
        var_set("PWD", cwd, 1);
        wc_setenv("PWD", cwd);
    }
    return 0;
}

static int builtin_pwd(void)
{
    char cwd[128];
    if (wc_getcwd(cwd, sizeof cwd) == 0) {
        out_str(STDOUT_FILENO, cwd);
        out_str(STDOUT_FILENO, "\n");
        return 0;
    }
    err_str("sh: pwd: failed\n");
    return 1;
}

static int builtin_export(int argc, char **argv)
{
    if (argc > 1 && wc_streq(argv[1], "-p"))
        argc = 1;
    if (argc <= 1) {
        for (int i = 0; i < VAR_MAX; i++) {
            if (!vars[i].used || !vars[i].exported)
                continue;
            out_str(STDOUT_FILENO, "export ");
            out_str(STDOUT_FILENO, vars[i].name);
            out_str(STDOUT_FILENO, "=");
            out_str(STDOUT_FILENO, vars[i].val);
            out_str(STDOUT_FILENO, "\n");
        }
        return 0;
    }
    for (int a = 1; a < argc; a++) {
        const char *eq = find_ch(argv[a], '=');
        if (eq == 0) {
            if (wc_strlen(argv[a]) >= VAR_NAME) {
                err2("sh: export: ", argv[a], ": invalid name");
                continue;
            }
            var_export(argv[a]);
            (void)wc_setenv(argv[a], var_get(argv[a]) ? var_get(argv[a]) : "");
        } else {
            char nm[VAR_NAME];
            unsigned long len = (unsigned long)(eq - argv[a]);
            if (len == 0 || len >= VAR_NAME) {
                err2("sh: export: ", argv[a], ": invalid name");
                continue;
            }
            for (unsigned long k = 0; k < len; k++)
                nm[k] = argv[a][k];
            nm[len] = '\0';
            var_set(nm, eq + 1, 1);
            (void)wc_setenv(nm, eq + 1);
        }
    }
    return 0;
}

static int builtin_echo(int argc, char **argv)
{
    int nl = 1;
    int first = 1;
    if (argc > 1 && wc_streq(argv[1], "-n")) {
        nl = 0;
        first = 2;
    }
    for (int a = first; a < argc; a++) {
        if (a > first)
            out_str(STDOUT_FILENO, " ");
        out_str(STDOUT_FILENO, argv[a]);
    }
    if (nl)
        out_str(STDOUT_FILENO, "\n");
    return 0;
}

static int builtin_read(int argc, char **argv)
{
    int raw = 0;
    int delim = '\n';
    int a = 1;
    while (a < argc && argv[a][0] == '-' && argv[a][1] != '\0') {
        const char *opt = argv[a];
        if (wc_streq(opt, "--")) {
            a++;
            break;
        }
        if (wc_streq(opt, "-r")) {
            raw = 1;
            a++;
            continue;
        }
        if (wc_streq(opt, "-d")) {
            if (a + 1 >= argc) {
                err_str("sh: read: -d requires an argument\n");
                return 2;
            }
            delim = (unsigned char)argv[a + 1][0];
            a += 2;
            continue;
        }
        if (opt[1] == 'd' && opt[2] != '\0') {
            delim = (unsigned char)opt[2];
            a++;
            continue;
        }
        err_str("sh: read: invalid option\n");
        return 2;
    }
    char line[SH_LINE_MAX];
    int n = 0;
    int got = 0;
    while (1) {
        char ch = 0;
        long r = wc_read(STDIN_FILENO, &ch, 1);
        if (r <= 0)
            break;
        got = 1;
        if ((unsigned char)ch == (unsigned char)delim)
            break;
        if (!raw && ch == '\\') {
            long r2 = wc_read(STDIN_FILENO, &ch, 1);
            if (r2 <= 0)
                break;
            if ((unsigned char)ch == (unsigned char)'\n')
                continue;
            if (n + 2 < SH_LINE_MAX) {
                line[n++] = '\\';
                line[n++] = ch;
            }
            continue;
        }
        if (n + 1 < SH_LINE_MAX) line[n++] = ch;
    }
    line[n] = '\0';
    if (!got) {
        for (int i = a; i < argc; i++)
            var_set(argv[i], "", 1);
        return 1;
    }
    char *names[SH_ARGS_MAX];
    int nv = 0;
    for (int i = a; i < argc && nv < SH_ARGS_MAX; i++)
        names[nv++] = argv[i];
    static char default_name[8] = "REPLY";
    if (nv == 0)
        names[nv++] = default_name;
    const char *ifs = var_get("IFS");
    if (ifs == 0)
        ifs = " \t\n";
    const char *p = line;
    for (int i = 0; i < nv; i++) {
        while (*p != '\0' && shc_ifs_ws(*p, ifs))
            p++;
        char val[SH_FIELD_MAX];
        int o = 0;
        if (i == nv - 1) {
            int last_real = -1;
            while (*p != '\0') {
                if (!raw && *p == '\\' && p[1] != '\0') {
                    p++;
                    if (o + 1 < (int)sizeof val) {
                        val[o] = *p;
                        last_real = o;
                        o++;
                    }
                    p++;
                    continue;
                }
                char c = *p++;
                if (o + 1 < (int)sizeof val) {
                    val[o] = c;
                    if (!shc_ifs_ws(c, ifs))
                        last_real = o;
                    o++;
                }
            }
            o = last_real + 1;
            if (o < 0) o = 0;
        } else {
            while (*p != '\0') {
                if (!raw && *p == '\\' && p[1] != '\0') {
                    p++;
                    if (o + 1 < (int)sizeof val) {
                        val[o++] = *p;
                        p++;
                    } else {
                        p++;
                    }
                    continue;
                }
                if (shc_ifs_member(*p, ifs))
                    break;
                if (o + 1 < (int)sizeof val)
                    val[o++] = *p;
                p++;
            }
            if (*p != '\0') {
                if (shc_ifs_ws(*p, ifs)) {
                    while (*p != '\0' && shc_ifs_ws(*p, ifs))
                        p++;
                } else {
                    p++;
                    while (*p != '\0' && shc_ifs_ws(*p, ifs))
                        p++;
                }
            }
        }
        val[o] = '\0';
        var_set(names[i], val, 1);
    }
    return 0;
}

static int builtin_unset(int argc, char **argv)
{
    for (int a = 1; a < argc; a++) {
        var_unset(argv[a]);
        (void)wc_setenv(argv[a], 0);
    }
    return 0;
}

static int builtin_local(int argc, char **argv)
{
    for (int a = 1; a < argc; a++) {
        char nm[VAR_NAME];
        const char *val = "";
        const char *eq = find_ch(argv[a], '=');
        if (eq != 0) {
            unsigned long len = (unsigned long)(eq - argv[a]);
            if (len == 0 || len >= VAR_NAME)
                continue;
            for (unsigned long k = 0; k < len; k++)
                nm[k] = argv[a][k];
            nm[len] = '\0';
            val = eq + 1;
        } else {
            if (wc_strlen(argv[a]) >= VAR_NAME)
                continue;
            copy_bounded(nm, sizeof nm, argv[a]);
        }
        if (!valid_name(nm)) {
            err2("sh: local: ", nm, ": invalid name");
            return 1;
        }
        if (nlocals < SH_LOCAL_MAX) {
            int idx = var_find(nm);
            struct local_save *ls = &locals[nlocals++];
            ls->used = 0;
            ls->exported = 0;
            copy_bounded(ls->name, VAR_NAME, nm);
            if (idx >= 0) {
                ls->used = vars[idx].used;
                ls->exported = vars[idx].exported;
                copy_bounded(ls->val, VAR_VALUE, vars[idx].val);
            }
        }
        int idx = var_find(nm);
        if (eq == 0 && idx >= 0)
            continue;
        var_set(nm, val, 0);
    }
    return 0;
}

static void restore_locals(int base)
{
    while (nlocals > base) {
        struct local_save *ls = &locals[--nlocals];
        int idx = var_find(ls->name);
        if (!ls->used) {
            if (idx >= 0)
                var_unset(ls->name);
            continue;
        }
        if (idx < 0) {
            var_set(ls->name, ls->val, 0);
            idx = var_find(ls->name);
        } else {
            copy_bounded(vars[idx].val, VAR_VALUE, ls->val);
        }
        if (idx >= 0) {
            vars[idx].used = 1;
            vars[idx].exported = ls->exported;
        }
    }
}

static int builtin_set(int argc, char **argv)
{
    if (argc == 1) {
        for (int v = 0; v < VAR_MAX; v++) {
            if (!vars[v].used)
                continue;
            out_str(STDOUT_FILENO, vars[v].name);
            out_str(STDOUT_FILENO, "=");
            out_str(STDOUT_FILENO, vars[v].val);
            out_str(STDOUT_FILENO, "\n");
        }
        return 0;
    }
    int i = 1;
    if (i < argc && wc_streq(argv[i], "--")) {
        i++;
        npos = 0;
        for (; i < argc && npos < SH_MAX_POS; i++)
            copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
        return 0;
    }
    for (; i < argc; i++) {
        if ((wc_streq(argv[i], "-o") || wc_streq(argv[i], "+o")) && i + 1 < argc) {
            int on = wc_streq(argv[i], "-o");
            const char *opt = argv[++i];
            if (wc_streq(opt, "pipefail")) pipefail_flag = on;
            else if (wc_streq(opt, "errexit")) errexit = on;
            else if (wc_streq(opt, "nounset")) nounset_flag = on;
            else if (wc_streq(opt, "noglob")) noglob_flag = on;
            else if (wc_streq(opt, "xtrace")) xtrace_flag = on;
            else {
                err2("sh: set: invalid option name: ", opt, "");
                return 2;
            }
            continue;
        }
        if (wc_streq(argv[i], "--")) {
            i++;
            npos = 0;
            for (; i < argc && npos < SH_MAX_POS; i++)
                copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
            return 0;
        }
        if ((argv[i][0] == '-' || argv[i][0] == '+') && argv[i][1] != '\0') {
            int on = argv[i][0] == '-';
            for (int k = 1; argv[i][k] != '\0'; k++) {
                char o = argv[i][k];
                if (o == 'e') errexit = on;
                else if (o == 'u') nounset_flag = on;
                else if (o == 'x') xtrace_flag = on;
                else if (o == 'f') noglob_flag = on;
                else {
                    err2("sh: set: invalid option: ", argv[i], "");
                    return 2;
                }
            }
            continue;
        }
        /* positional parameter list */
        npos = 0;
        for (; i < argc && npos < SH_MAX_POS; i++)
            copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
        return 0;
    }
    return 0;
}

static int builtin_shift(int argc, char **argv)
{
    int n = 1;
    if (argc > 1)
        n = (int)parse_long(argv[1]);
    if (n < 0 || n > npos) {
        err_str("sh: shift: bad count\n");
        return 1;
    }
    for (int i = n; i < npos; i++)
        copy_bounded(pos_params[i - n], SH_PARAM_MAX, pos_params[i]);
    npos -= n;
    return 0;
}

static int wait_code_stopped(int code)
{
    return (code & 0xff00) == WC_WAIT_STOPPED;
}

static int wait_code_continued(int code)
{
    return (code & 0xff00) == WC_WAIT_CONTINUED;
}

static void reap_jobs(void)
{
    for (int j = 0; j < SH_JOB_MAX; j++) {
        struct sh_job *jb = &jobs[j];
        if (!jb->used || jb->done)
            continue;
        while (jb->reaped < jb->npids) {
            int code = 0;
            long r = wc_waitpid(-(long)jb->pgid, &code,
                                WC_WNOHANG | WC_WUNTRACED | WC_WCONTINUED);
            if (r <= 0)
                break;
            if (wait_code_stopped(code)) {
                jb->stopped = 1;
                jb->stop_sig = code & 0xff;
                continue;
            }
            if (wait_code_continued(code)) {
                jb->stopped = 0;
                continue;
            }
            jb->reaped++;
            jb->last_code = code;
        }
        if (jb->reaped >= jb->npids)
            jb->done = 1;
    }
}

static int pick_job(const char *arg)
{
    if (arg == 0 || arg[0] == '\0') {
        for (int j = SH_JOB_MAX - 1; j >= 0; j--)
            if (jobs[j].used)
                return j;
        return -1;
    }
    if (arg[0] == '%')
        arg++;
    if (arg[0] < '1' || arg[0] > '9')
        return -1;
    int n = 0;
    for (int i = 0; arg[i] != '\0'; i++) {
        if (arg[i] < '0' || arg[i] > '9')
            return -1;
        n = n * 10 + (arg[i] - '0');
        if (n > SH_JOB_MAX)
            return -1;
    }
    return (n >= 1 && jobs[n - 1].used) ? n - 1 : -1;
}

static void job_print(int j, const char *state)
{
    out_str(STDOUT_FILENO, "[");
    wc_put_dec(STDOUT_FILENO, (unsigned long)(j + 1));
    out_str(STDOUT_FILENO, "] ");
    out_str(STDOUT_FILENO, state);
    out_str(STDOUT_FILENO, "  ");
    out_str(STDOUT_FILENO, jobs[j].cmd);
    out_str(STDOUT_FILENO, "\n");
}

static const char *job_state(int j)
{
    if (jobs[j].done)
        return "Done";
    if (jobs[j].stopped)
        return "Stopped";
    return "Running";
}

static void job_print_long(int j)
{
    struct sh_job *jb = &jobs[j];
    out_str(STDOUT_FILENO, "[");
    wc_put_dec(STDOUT_FILENO, (unsigned long)(j + 1));
    out_str(STDOUT_FILENO, "] ");
    wc_put_dec(STDOUT_FILENO, (unsigned long)jb->pgid);
    out_str(STDOUT_FILENO, " ");
    out_str(STDOUT_FILENO, job_state(j));
    if (jb->done) {
        out_str(STDOUT_FILENO, " exit=");
        wc_put_dec(STDOUT_FILENO,
                   (unsigned long)status_from_code(jb->last_code));
    } else if (jb->stopped) {
        out_str(STDOUT_FILENO, " signal=");
        wc_put_dec(STDOUT_FILENO, (unsigned long)jb->stop_sig);
    }
    out_str(STDOUT_FILENO, "  ");
    out_str(STDOUT_FILENO, jb->cmd);
    out_str(STDOUT_FILENO, "\n");
}

static int builtin_jobs(int argc, char **argv)
{
    int long_fmt = 0;
    for (int i = 1; i < argc; i++)
        if (wc_streq(argv[i], "-l"))
            long_fmt = 1;
    reap_jobs();
    for (int j = 0; j < SH_JOB_MAX; j++) {
        if (!jobs[j].used)
            continue;
        if (long_fmt)
            job_print_long(j);
        else
            job_print(j, job_state(j));
        if (jobs[j].done)
            jobs[j].used = 0;
    }
    return 0;
}

static int builtin_fg(int argc, char **argv)
{
    reap_jobs();
    int j = pick_job(argc > 1 ? argv[1] : 0);
    if (j < 0) {
        if (argc > 1 && argv[1] != 0 && argv[1][0] != '\0')
            err2("sh: fg: ", argv[1], ": no such job");
        else
            err_str("sh: fg: no current job\n");
        return 1;
    }
    struct sh_job *jb = &jobs[j];
    if (jb->done) {
        job_print(j, "Done");
        int st = status_from_code(jb->last_code);
        jb->used = 0;
        return st;
    }
    if (jb->stopped) {
        (void)wc_kill(-(long)jb->pgid, SIGCONT);
        jb->stopped = 0;
    }
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, jb->pgid);
    int code = 0;
    int stopped_now = 0;
    while (jb->reaped < jb->npids) {
        long r = wc_waitpid(-(long)jb->pgid, &code,
                            WC_WUNTRACED | WC_WCONTINUED);
        if (r < 0) {
            if (r == WC_EAGAIN)
                continue;
            break;
        }
        if (wait_code_stopped(code)) {
            jb->stopped = 1;
            jb->stop_sig = code & 0xff;
            stopped_now = 1;
            break;
        }
        if (wait_code_continued(code)) {
            jb->stopped = 0;
            continue;
        }
        jb->reaped++;
        jb->last_code = code;
    }
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, shell_pgid);
    if (stopped_now) {
        job_print_long(j);
        last_status = 128 + jb->stop_sig;
        return last_status;
    }
    int st = status_from_code(jb->last_code);
    jb->used = 0;
    if (jb->last_code < 0)
        out_str(STDOUT_FILENO, "\n");
    last_status = st;
    return st;
}

static int builtin_bg(int argc, char **argv)
{
    reap_jobs();
    int j = pick_job(argc > 1 ? argv[1] : 0);
    if (j < 0) {
        if (argc > 1 && argv[1] != 0 && argv[1][0] != '\0')
            err2("sh: bg: ", argv[1], ": no such job");
        else
            err_str("sh: bg: no current job\n");
        return 1;
    }
    if (jobs[j].done) {
        job_print(j, "Done");
        jobs[j].used = 0;
        return 0;
    }
    if (jobs[j].stopped) {
        long r = wc_kill(-(long)jobs[j].pgid, SIGCONT);
        if (r < 0)
            (void)wc_kill((long)jobs[j].pgid, SIGCONT);
        jobs[j].stopped = 0;
    }
    job_print(j, "Running");
    return 0;
}

static int builtin_disown(int argc, char **argv)
{
    reap_jobs();
    int j;
    if (argc <= 1) {
        j = pick_job(0);
        if (j < 0) {
            err_str("sh: disown: no current job\n");
            return 1;
        }
    } else {
        j = pick_job(argv[1]);
        if (j < 0) {
            err2("sh: disown: ", argv[1], ": no such job");
            return 1;
        }
    }
    jobs[j].used = 0;
    return 0;
}

static int wait_job(int j)
{
    struct sh_job *jb = &jobs[j];
    if (jb->done) {
        int st = status_from_code(jb->last_code);
        jb->used = 0;
        return st;
    }
    while (jb->reaped < jb->npids) {
        int c = 0;
        long r = wc_waitpid(-(long)jb->pgid, &c, 0);
        if (r < 0) {
            if (r == WC_EAGAIN)
                continue;
            break;
        }
        jb->reaped++;
        jb->last_code = c;
    }
    jb->done = 1;
    int st = status_from_code(jb->last_code);
    jb->used = 0;
    return st;
}

static int builtin_wait(int argc, char **argv)
{
    if (argc > 1) {
        int ret = 0;
        for (int i = 1; i < argc; i++) {
            const char *a = argv[i];
            if (a[0] == '%') {
                int j = pick_job(a);
                if (j < 0) {
                    err2("sh: wait: ", a, ": no such job");
                    ret = 127;
                    continue;
                }
                ret = wait_job(j);
                continue;
            }
            long pid = parse_long(a);
            if (pid <= 0) {
                err2("sh: wait: ", a, ": invalid pid");
                ret = 2;
                continue;
            }
            reap_jobs();
            int j = -1;
            for (int k = 0; k < SH_JOB_MAX; k++)
                if (jobs[k].used && jobs[k].pgid == (int)pid)
                    j = k;
            if (j >= 0) {
                ret = wait_job(j);
                continue;
            }
            int code = 0;
            long r;
            do {
                r = wc_waitpid(pid, &code, 0);
            } while (r == WC_EAGAIN);
            if (r < 0) {
                err2("sh: wait: ", a, ": no such process");
                ret = 127;
            } else {
                ret = status_from_code(code);
            }
        }
        return ret;
    }
    reap_jobs();
    int any = 0;
    int ret = 0;
    for (int j = 0; j < SH_JOB_MAX; j++) {
        if (!jobs[j].used)
            continue;
        ret = wait_job(j);
        any = 1;
    }
    if (any)
        return ret;
    int code = 0;
    for (;;) {
        int st = 0;
        long r = wc_waitpid(-1, &st, 0);
        if (r <= 0) {
            if (r == WC_EAGAIN)
                continue;
            break;
        }
        code = status_from_code(st);
    }
    reap_jobs();
    return code;
}

static int sh_parse_sig(const char *s, int *out)
{
    if (s == 0 || s[0] == '\0')
        return 0;
    if (s[0] >= '0' && s[0] <= '9') {
        int v = 0;
        for (int i = 0; s[i]; i++) {
            if (s[i] < '0' || s[i] > '9')
                return 0;
            v = v * 10 + (s[i] - '0');
            if (v > 64)
                return 0;
        }
        *out = v;
        return 1;
    }
    if (wc_streq(s, "TERM")) { *out = SIGTERM; return 1; }
    if (wc_streq(s, "KILL")) { *out = SIGKILL; return 1; }
    if (wc_streq(s, "INT")) { *out = SIGINT; return 1; }
    if (wc_streq(s, "HUP")) { *out = SIGHUP; return 1; }
    if (wc_streq(s, "QUIT")) { *out = SIGQUIT; return 1; }
    if (wc_streq(s, "USR1")) { *out = SIGUSR1; return 1; }
    if (wc_streq(s, "USR2")) { *out = SIGUSR2; return 1; }
    if (wc_streq(s, "ALRM")) { *out = SIGALRM; return 1; }
    if (wc_streq(s, "PIPE")) { *out = SIGPIPE; return 1; }
    if (wc_streq(s, "CHLD")) { *out = SIGCHLD; return 1; }
    if (wc_streq(s, "CONT")) { *out = SIGCONT; return 1; }
    if (wc_streq(s, "STOP")) { *out = SIGSTOP; return 1; }
    if (wc_streq(s, "TSTP")) { *out = SIGTSTP; return 1; }
    return 0;
}

static int builtin_kill(int argc, char **argv)
{
    int sig = SIGTERM;
    int i = 1;
    if (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-l")) {
            out_str(STDOUT_FILENO, "HUP INT QUIT ILL FPE KILL SEGV PIPE ALRM "
                                   "TERM USR1 USR2 CHLD CONT STOP\n");
            return 0;
        }
        if (!sh_parse_sig(argv[i] + 1, &sig)) {
            err2("sh: kill: ", argv[i], ": invalid signal");
            return 1;
        }
        i++;
    }
    if (i >= argc) {
        err_str("sh: kill: usage: kill [-SIG] PID|%JOB ...\n");
        return 1;
    }
    int rc = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '%') {
            reap_jobs();
            int j = pick_job(a);
            if (j < 0) {
                err2("sh: kill: ", a, ": no such job");
                rc = 1;
                continue;
            }
            struct sh_job *jb = &jobs[j];
            if (jb->done) {
                job_print(j, "Done");
                jb->used = 0;
                rc = 1;
                continue;
            }
            long r = wc_kill(-(long)jb->pgid, sig);
            if (r < 0)
                r = wc_kill((long)jb->pgid, sig);
            if (r < 0) {
                err2("sh: kill: ", a, ": kill failed");
                rc = 1;
            }
            continue;
        }
        long pid = parse_long(a);
        if (pid <= 0) {
            err2("sh: kill: ", a, ": invalid pid");
            rc = 1;
            continue;
        }
        long r = wc_kill(pid, sig);
        if (r < 0) {
            err2("sh: kill: ", a, ": no such process");
            rc = 1;
        }
    }
    return rc;
}

static int builtin_umask(int argc, char **argv)
{
    if (argc <= 1) {
        long m = wc_umask(-1) & 0777;
        char out[5];
        out[0] = '0';
        out[1] = (char)('0' + ((m >> 6) & 7));
        out[2] = (char)('0' + ((m >> 3) & 7));
        out[3] = (char)('0' + (m & 7));
        out[4] = '\0';
        out_str(STDOUT_FILENO, out);
        out_str(STDOUT_FILENO, "\n");
        return 0;
    }
    long v = 0;
    const char *s = argv[1];
    if (s == 0 || s[0] == '\0') {
        err_str("sh: umask: invalid mask\n");
        return 1;
    }
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '7') {
            err2("sh: umask: ", s, ": invalid mask");
            return 1;
        }
        v = (v << 3) | (s[i] - '0');
        if (v > 0777) {
            err2("sh: umask: ", s, ": invalid mask");
            return 1;
        }
    }
    (void)wc_umask(v);
    return 0;
}

/* --- getopts (0.1.797) ------------------------------------------------ */
static int go_explicit;
static const char **go_args;
static int go_nargs;
static long go_last_ind = -1;
static unsigned long go_hash;
static int go_off;

static const char *go_arg_at(int idx)
{
    if (go_explicit)
        return (idx >= 1 && idx <= go_nargs) ? go_args[idx - 1] : 0;
    return (idx >= 1 && idx <= npos) ? pos_params[idx - 1] : 0;
}

static void go_set_optind(long v)
{
    char nb[24];
    int o = 0;
    app_num(nb, &o, sizeof nb, v);
    nb[o] = '\0';
    var_set("OPTIND", nb, 0);
}

static int builtin_getopts(int argc, char **argv)
{
    if (argc < 3) {
        err_str("sh: getopts: usage: getopts optstring name [arg...]\n");
        return 2;
    }
    const char *optstr = argv[1];
    const char *name = argv[2];
    if (!valid_name(name)) {
        err2("sh: getopts: ", name, ": invalid variable name");
        return 2;
    }
    int silent = (optstr[0] == ':');
    const char *opts = silent ? optstr + 1 : optstr;
    go_explicit = (argc > 3);
    if (go_explicit) {
        go_args = (const char **)&argv[3];
        go_nargs = argc - 3;
    } else {
        go_args = 0;
        go_nargs = npos;
    }
    unsigned long h = 1469598103934665603UL;
    h ^= go_explicit ? 0x11UL : 0x22UL;
    h *= 1099511628211UL;
    for (int i = 1; i <= go_nargs; i++) {
        const char *a = go_arg_at(i);
        if (a == 0)
            break;
        for (const unsigned char *q = (const unsigned char *)a; *q != 0; q++) {
            h ^= (unsigned long)*q;
            h *= 1099511628211UL;
        }
        h ^= 0xFFUL;
        h *= 1099511628211UL;
    }
    long optind = 1;
    const char *oi = var_get("OPTIND");
    if (oi != 0 && oi[0] != '\0')
        optind = parse_long(oi);
    if (optind < 1)
        optind = 1;
    if (optind != go_last_ind || h != go_hash)
        go_off = 0;
    const char *arg = go_arg_at((int)optind);
    if (arg == 0 || arg[0] != '-' || arg[1] == '\0') {
        var_set(name, "?", 0);
        go_last_ind = optind;
        go_hash = h;
        go_set_optind(optind);
        return 1;
    }
    if (arg[1] == '-' && arg[2] == '\0') {
        optind++;
        go_off = 0;
        var_set(name, "?", 0);
        go_last_ind = optind;
        go_hash = h;
        go_set_optind(optind);
        return 1;
    }
    if (go_off == 0)
        go_off = 1;
    char oc = arg[go_off++];
    const char *rest = 0;
    if (arg[go_off] == '\0') {
        optind++;
        go_off = 0;
    } else {
        rest = arg + go_off;
    }
    char ocs[2];
    ocs[0] = oc;
    ocs[1] = '\0';
    const char *q = opts;
    while (*q != '\0' && *q != oc)
        q++;
    if (*q == '\0') {
        var_set(name, "?", 0);
        var_set("OPTARG", ocs, 0);
        if (!silent)
            err2("sh: getopts: illegal option -- ", ocs, "");
        go_last_ind = optind;
        go_hash = h;
        go_set_optind(optind);
        return 0;
    }
    if (q[1] == ':') {
        const char *val = 0;
        if (rest != 0) {
            val = rest;
            optind++;
            go_off = 0;
        } else {
            const char *next = go_arg_at((int)optind);
            if (next != 0) {
                val = next;
                optind++;
            }
        }
        if (val == 0) {
            if (silent) {
                var_set(name, ":", 0);
                var_set("OPTARG", ocs, 0);
            } else {
                var_set(name, "?", 0);
                err2("sh: getopts: option requires an argument -- ", ocs, "");
            }
        } else {
            var_set(name, ocs, 0);
            var_set("OPTARG", val, 0);
        }
    } else {
        var_set(name, ocs, 0);
        var_unset("OPTARG");
    }
    go_last_ind = optind;
    go_hash = h;
    go_set_optind(optind);
    return 0;
}

/* --- times / ulimit (0.1.797) ----------------------------------------- */
static void fmt_time_ticks(long ticks, char *out, int cap)
{
    if (ticks < 0)
        ticks = 0;
    long ms = ticks * 10;
    long sec = ms / 1000;
    long m = sec / 60;
    long s = sec % 60;
    long f = ms % 1000;
    int o = 0;
    app_num(out, &o, cap, m);
    app_ch(out, &o, cap, 'm');
    app_num(out, &o, cap, s);
    app_ch(out, &o, cap, '.');
    if (f < 100) app_ch(out, &o, cap, '0');
    if (f < 10) app_ch(out, &o, cap, '0');
    app_num(out, &o, cap, f);
    app_ch(out, &o, cap, 's');
    out[o < cap ? o : cap - 1] = '\0';
}

static int builtin_times(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    struct wc_proc_info pi;
    long ticks = 0;
    if (wc_proc_info(0, &pi) == 0)
        ticks = (long)pi.cpu_ticks;
    char a[40], b[40];
    fmt_time_ticks(ticks, a, (int)sizeof a);
    fmt_time_ticks(0, b, (int)sizeof b);
    out_str(STDOUT_FILENO, a);
    out_str(STDOUT_FILENO, " ");
    out_str(STDOUT_FILENO, b);
    out_str(STDOUT_FILENO, "\n");
    out_str(STDOUT_FILENO, b);
    out_str(STDOUT_FILENO, " ");
    out_str(STDOUT_FILENO, b);
    out_str(STDOUT_FILENO, "\n");
    return 0;
}

static int builtin_ulimit(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "-v")) {
            i++;
            continue;
        }
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        err2("sh: ulimit: unsupported option: ", argv[i], "");
        return 2;
    }
    if (i >= argc) {
        long r = wc_mem_limit(0);
        if (r < 0) {
            err_str("sh: ulimit: cannot read limit\n");
            return 1;
        }
        if (r == 0) {
            out_str(STDOUT_FILENO, "unlimited\n");
        } else {
            wc_put_dec(STDOUT_FILENO, (unsigned long)(r / 1024));
            out_str(STDOUT_FILENO, "\n");
        }
        return 0;
    }
    if (i + 1 < argc) {
        err_str("sh: ulimit: too many arguments\n");
        return 2;
    }
    const char *arg = argv[i];
    long bytes;
    if (wc_streq(arg, "unlimited")) {
        bytes = -1;
    } else {
        if (arg[0] == '\0') {
            err2("sh: ulimit: ", arg, ": invalid limit");
            return 1;
        }
        long kb = 0;
        for (int k = 0; arg[k] != '\0'; k++) {
            if (arg[k] < '0' || arg[k] > '9') {
                err2("sh: ulimit: ", arg, ": invalid limit");
                return 1;
            }
            kb = kb * 10 + (arg[k] - '0');
            if (kb > 1048576L) {
                err2("sh: ulimit: ", arg, ": limit too large");
                return 1;
            }
        }
        if (kb <= 0) {
            err2("sh: ulimit: ", arg, ": invalid limit");
            return 1;
        }
        bytes = kb * 1024;
    }
    long r = wc_mem_limit(bytes);
    if (r < 0) {
        err2("sh: ulimit: ", arg, ": cannot set limit");
        return 1;
    }
    return 0;
}

static int builtin_exit(int argc, char **argv)
{
    int code = last_status;
    if (argc > 1)
        code = (int)parse_long(argv[1]);
    code &= 0xFF;
    if (in_child_process)
        shell_finish(code);
    shell_exit_flag = 1;
    shell_exit_code = code;
    return code;
}

static int builtin_return(int argc, char **argv)
{
    int code = last_status;
    if (argc > 1)
        code = (int)parse_long(argv[1]);
    return_flag = 1;
    return_code = code & 0xFF;
    return return_code;
}

static int builtin_break_continue(int argc, char **argv, int is_break)
{
    int n = 1;
    if (argc > 1) {
        n = (int)parse_long(argv[1]);
        if (n < 1)
            n = 1;
    }
    if (loop_depth <= 0) {
        err_str(is_break ? "sh: break: only meaningful in a loop\n"
                         : "sh: continue: only meaningful in a loop\n");
        return 0;
    }
    if (is_break)
        break_count = n;
    else
        continue_count = n;
    return 0;
}

static long read_file_into(const char *path, char *buf, int cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return fd;
    long n = 0;
    while (n < cap) {
        long r = wc_read(fd, buf + n, (unsigned long)(cap - n));
        if (r <= 0)
            break;
        n += r;
    }
    wc_close(fd);
    buf[n] = '\0';
    return n;
}

static void sh_sig_handler(int sig)
{
    sig_pending = sig;
}

static void set_sig(int sig, uint64_t handler)
{
    struct wc_sigaction sa;
    sa.handler = handler;
    sa.mask = 0;
    sa.flags = 0;
    sa.reserved = 0;
    (void)wc_sigaction(sig, &sa, 0);
}

static char *trap_slot(int sig)
{
    if (sig == 1) return trap_hup;
    if (sig == 2) return trap_int;
    if (sig == 15) return trap_term;
    return 0;
}

static int *trap_ign_slot(int sig)
{
    if (sig == 1) return &trap_hup_ign;
    if (sig == 2) return &trap_int_ign;
    if (sig == 15) return &trap_term_ign;
    return 0;
}

static void reset_child_traps(void)
{
    trap_exit[0] = '\0';
    if (trap_hup[0] != '\0')
        set_sig(1, WC_SIG_DFL);
    if (trap_int[0] != '\0')
        set_sig(2, WC_SIG_DFL);
    if (trap_term[0] != '\0')
        set_sig(15, WC_SIG_DFL);
    trap_hup[0] = '\0';
    trap_int[0] = '\0';
    trap_term[0] = '\0';
    trap_hup_ign = trap_int_ign = trap_term_ign = 0;
    sig_pending = 0;
}

static void trap_print_one(const char *name, const char *cmd, int ign)
{
    if (cmd[0] == '\0' && !ign)
        return;
    out_str(STDOUT_FILENO, "trap -- '");
    if (!ign) {
        for (const char *p = cmd; *p != '\0'; p++) {
            if (*p == '\'')
                out_str(STDOUT_FILENO, "'\\''");
            else {
                char ch[2];
                ch[0] = *p;
                ch[1] = '\0';
                out_str(STDOUT_FILENO, ch);
            }
        }
    }
    out_str(STDOUT_FILENO, "' ");
    out_str(STDOUT_FILENO, name);
    out_str(STDOUT_FILENO, "\n");
}

static void trap_list(void)
{
    trap_print_one("EXIT", trap_exit, 0);
    trap_print_one("HUP", trap_hup, trap_hup_ign);
    trap_print_one("INT", trap_int, trap_int_ign);
    trap_print_one("TERM", trap_term, trap_term_ign);
}

static int builtin_trap(int argc, char **argv)
{
    if (argc < 2) {
        trap_list();
        return 0;
    }
    const char *cmd = argv[1];
    for (int a = 2; a < argc; a++) {
        const char *sig = argv[a];
        if (wc_streq(sig, "EXIT") || wc_streq(sig, "0")) {
            if (wc_streq(cmd, "-")) {
                trap_exit[0] = '\0';
            } else {
                copy_bounded(trap_exit, sizeof trap_exit, cmd);
            }
            continue;
        }
        int sn = 0;
        if (wc_streq(sig, "INT") || wc_streq(sig, "SIGINT")) sn = 2;
        else if (wc_streq(sig, "TERM") || wc_streq(sig, "SIGTERM")) sn = 15;
        else if (wc_streq(sig, "HUP") || wc_streq(sig, "SIGHUP")) sn = 1;
        else if (sh_isdigit((unsigned char)sig[0])) sn = (int)parse_long(sig);
        char *slot = trap_slot(sn);
        int *ign = trap_ign_slot(sn);
        if (slot == 0)
            continue;
        if (wc_streq(cmd, "-")) {
            slot[0] = '\0';
            *ign = 0;
            set_sig(sn, WC_SIG_DFL);
        } else {
            copy_bounded(slot, SH_WORD_MAX, cmd);
            if (cmd[0] == '\0') {
                slot[0] = '\0';
                *ign = 1;
                set_sig(sn, WC_SIG_IGN);
            } else {
                *ign = 0;
                set_sig(sn, (uint64_t)sh_sig_handler);
            }
        }
    }
    return 0;
}

static int builtin_eval(int argc, char **argv)
{
    char joined[SH_WORD_MAX];
    int o = 0;
    for (int a = 1; a < argc; a++) {
        if (a > 1)
            app_ch(joined, &o, sizeof joined, ' ');
        app_strn(joined, &o, sizeof joined, argv[a]);
    }
    joined[o] = '\0';
    return run_script_text(joined);
}

static int builtin_source(int argc, char **argv)
{
    if (argc < 2) {
        err_str("sh: source: filename argument required\n");
        return 2;
    }
    long n = read_file_into(argv[1], scratch, SH_SCRIPT_MAX);
    if (n < 0) {
        err2("sh: ", argv[1], ": cannot open");
        return 1;
    }
    return run_script_text(scratch);
}

struct btctx { char **v; int i; int end; int bad; };

static int bt_primary(struct btctx *c);

static int bt_unary_op(const char *op)
{
    return wc_streq(op, "-n") || wc_streq(op, "-z") || wc_streq(op, "-e") ||
           wc_streq(op, "-f") || wc_streq(op, "-d") || wc_streq(op, "-r") ||
           wc_streq(op, "-w") || wc_streq(op, "-x") || wc_streq(op, "-s") ||
           wc_streq(op, "-L") || wc_streq(op, "-h") || wc_streq(op, "-p") ||
           wc_streq(op, "-c") || wc_streq(op, "-b") || wc_streq(op, "-S");
}

static int bt_primary(struct btctx *c)
{
    if (c->i >= c->end) { c->bad = 1; return 0; }
    const char *t = c->v[c->i];
    if (bt_unary_op(t) && c->i + 1 < c->end) {
        const char *arg = c->v[c->i + 1];
        c->i += 2;
        struct wc_stat st;
        int have = wc_stat(arg, &st) == 0;
        if (wc_streq(t, "-n")) return arg[0] != '\0';
        if (wc_streq(t, "-z")) return arg[0] == '\0';
        if (wc_streq(t, "-e")) return have;
        if (wc_streq(t, "-f")) {
            if (!have) return 0;
            unsigned ft = st.mode & 0170000u;
            if (st.type == WC_ENTRY_DIR || ft == 0040000u) return 0;
            if (ft == 0010000u || ft == 0020000u || ft == 0060000u || ft == 0140000u) return 0;
#ifdef WC_ENTRY_FIFO
            if (st.type == WC_ENTRY_FIFO) return 0;
#endif
            return 1;
        }
        if (wc_streq(t, "-d")) return have && st.type == WC_ENTRY_DIR;
        if (wc_streq(t, "-r")) return wc_access(arg, WC_R_OK) == 0;
        if (wc_streq(t, "-w")) return wc_access(arg, WC_W_OK) == 0;
        if (wc_streq(t, "-x")) return wc_access(arg, WC_X_OK) == 0;
        if (wc_streq(t, "-s")) return have && st.size > 0;
        if (wc_streq(t, "-L") || wc_streq(t, "-h")) return have && st.type == WC_ENTRY_LINK;
        if (wc_streq(t, "-p")) return have && (st.mode & 0170000u) == 0010000u;
        if (wc_streq(t, "-S")) return have && (st.mode & 0170000u) == 0140000u;
        if (wc_streq(t, "-c")) return have && (st.mode & 0170000u) == 0020000u;
        if (wc_streq(t, "-b")) return have && (st.mode & 0170000u) == 0060000u;
        return 0;
    }
    c->i++;
    if (c->i < c->end) {
        const char *op = c->v[c->i];
        int is_bin = wc_streq(op, "=") || wc_streq(op, "==") || wc_streq(op, "!=") ||
                     wc_streq(op, "<") || wc_streq(op, ">") ||
                     wc_streq(op, "-eq") || wc_streq(op, "-ne") || wc_streq(op, "-lt") ||
                     wc_streq(op, "-le") || wc_streq(op, "-gt") || wc_streq(op, "-ge");
        if (is_bin) {
            if (c->i + 1 >= c->end) { c->bad = 1; return 0; }
            const char *rhs = c->v[c->i + 1];
            c->i += 2;
            if (wc_streq(op, "=") || wc_streq(op, "==")) return wc_streq(t, rhs);
            if (wc_streq(op, "!=")) return !wc_streq(t, rhs);
            if (wc_streq(op, "<") || wc_streq(op, ">")) {
                int k = 0;
                while (t[k] != '\0' && t[k] == rhs[k]) k++;
                int cmp = (unsigned char)t[k] - (unsigned char)rhs[k];
                return wc_streq(op, ">") ? cmp > 0 : cmp < 0;
            }
            long a = parse_long(t), b = parse_long(rhs);
            if (wc_streq(op, "-eq")) return a == b;
            if (wc_streq(op, "-ne")) return a != b;
            if (wc_streq(op, "-lt")) return a < b;
            if (wc_streq(op, "-le")) return a <= b;
            if (wc_streq(op, "-gt")) return a > b;
            return a >= b;
        }
    }
    return t[0] != '\0';
}

static int bt_not(struct btctx *c)
{
    if (c->i < c->end && wc_streq(c->v[c->i], "!")) {
        c->i++;
        return !bt_not(c);
    }
    return bt_primary(c);
}

static int bt_or(struct btctx *c);

static int bt_primary_paren(struct btctx *c)
{
    if (c->i < c->end && wc_streq(c->v[c->i], "(")) {
        c->i++;
        int v = bt_or(c);
        if (c->i >= c->end || !wc_streq(c->v[c->i], ")")) { c->bad = 1; return 0; }
        c->i++;
        return v;
    }
    return bt_not(c);
}

static int bt_and_p(struct btctx *c)
{
    int v = bt_primary_paren(c);
    while (c->i < c->end && wc_streq(c->v[c->i], "-a")) {
        c->i++;
        int r = bt_primary_paren(c);
        v = v && r;
    }
    return v;
}

static int bt_or(struct btctx *c)
{
    int v = bt_and_p(c);
    while (c->i < c->end && wc_streq(c->v[c->i], "-o")) {
        c->i++;
        int r = bt_and_p(c);
        v = v || r;
    }
    return v;
}

static int builtin_test(int argc, char **argv)
{
    int end = argc;
    if (wc_streq(argv[0], "[")) {
        if (argc < 2 || !wc_streq(argv[argc - 1], "]")) {
            err_str("sh: [: missing ]\n");
            return 2;
        }
        end = argc - 1;
    }
    if (end <= 1)
        return 1;
    struct btctx c;
    c.v = argv;
    c.i = 1;
    c.end = end;
    c.bad = 0;
    int v = bt_or(&c);
    if (c.bad || c.i != c.end) {
        err_str("sh: test: unexpected operand\n");
        return 2;
    }
    return v ? 0 : 1;
}

static int is_builtin_forward(const char *name);
static int lookup_function_forward(const char *name);

static int builtin_alias(int argc, char **argv)
{
    if (argc < 2) {
        for (int i = 0; i < SH_ALIAS_MAX; i++) {
            if (!aliases[i].used)
                continue;
            out_str(STDOUT_FILENO, aliases[i].name);
            out_str(STDOUT_FILENO, "='");
            out_str(STDOUT_FILENO, aliases[i].val);
            out_str(STDOUT_FILENO, "'\n");
        }
        return 0;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *eq = find_ch(a, '=');
        if (eq != 0) {
            char nm[VAR_NAME];
            int l = (int)(eq - a);
            if (l <= 0 || l >= VAR_NAME) {
                err2("sh: alias: invalid name: ", a, "");
                rc = 1;
                continue;
            }
            for (int k = 0; k < l; k++) nm[k] = a[k];
            nm[l] = '\0';
            if (alias_set(nm, eq + 1) != 0) {
                err_str("sh: alias: table full\n");
                rc = 1;
            }
        } else {
            int idx = alias_find(a);
            if (idx < 0) {
                err2("sh: alias: ", a, ": not found");
                rc = 1;
            } else {
                out_str(STDOUT_FILENO, aliases[idx].name);
                out_str(STDOUT_FILENO, "='");
                out_str(STDOUT_FILENO, aliases[idx].val);
                out_str(STDOUT_FILENO, "'\n");
            }
        }
    }
    return rc;
}

static int builtin_unalias(int argc, char **argv)
{
    if (argc < 2) {
        err_str("sh: unalias: usage: unalias [-a] NAME...\n");
        return 2;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-a")) {
            for (int k = 0; k < SH_ALIAS_MAX; k++) {
                aliases[k].used = 0;
                aliases[k].name[0] = '\0';
                aliases[k].val[0] = '\0';
            }
            continue;
        }
        if (alias_find(argv[i]) < 0) {
            err2("sh: unalias: ", argv[i], ": not found");
            rc = 1;
        } else {
            alias_remove(argv[i]);
        }
    }
    return rc;
}

static int find_in_path(const char *name, char *out, int cap)
{
    if (name == 0 || name[0] == '\0')
        return 0;
    if (find_ch(name, '/') != 0) {
        if (wc_access(name, WC_X_OK) != 0)
            return 0;
        copy_bounded(out, cap, name);
        return 1;
    }
    const char *path = var_get("PATH");
    if (path == 0 || path[0] == '\0')
        path = "/bin:/sbin:/usr/bin:/usr/sbin";
    const char *p = path;
    while (*p != '\0') {
        const char *colon = find_ch(p, ':');
        int dl = colon ? (int)(colon - p) : (int)wc_strlen(p);
        char cand[SH_WORD_MAX];
        int o = 0;
        if (dl == 0) {
            cand[o++] = '.';
            cand[o++] = '/';
        } else {
            for (int k = 0; k < dl && o < SH_WORD_MAX - 2; k++)
                cand[o++] = p[k];
            if (o == 0 || cand[o - 1] != '/')
                cand[o++] = '/';
        }
        for (const char *s = name; *s != '\0' && o < SH_WORD_MAX - 1; s++)
            cand[o++] = *s;
        cand[o] = '\0';
        if (wc_access(cand, WC_X_OK) == 0) {
            copy_bounded(out, cap, cand);
            return 1;
        }
        if (colon == 0)
            break;
        p = colon + 1;
    }
    return 0;
}

static int builtin_type(int argc, char **argv)
{
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        const char *n = argv[i];
        int ai = alias_find(n);
        if (ai >= 0) {
            out_str(STDOUT_FILENO, n);
            out_str(STDOUT_FILENO, " is aliased to '");
            out_str(STDOUT_FILENO, aliases[ai].val);
            out_str(STDOUT_FILENO, "'\n");
        } else if (lookup_function_forward(n) >= 0) {
            out_str(STDOUT_FILENO, n);
            out_str(STDOUT_FILENO, " is a shell function\n");
        } else if (is_builtin_forward(n)) {
            out_str(STDOUT_FILENO, n);
            out_str(STDOUT_FILENO, " is a shell builtin\n");
        } else {
            char path[SH_WORD_MAX];
            if (find_in_path(n, path, (int)sizeof path)) {
                out_str(STDOUT_FILENO, n);
                out_str(STDOUT_FILENO, " is ");
                out_str(STDOUT_FILENO, path);
                out_str(STDOUT_FILENO, "\n");
            } else {
                err2("sh: type: ", n, ": not found");
                rc = 1;
            }
        }
    }
    return rc;
}

static void exec_external(int argc, char **argv);

static int builtin_exec(int argc, char **argv)
{
    if (argc < 2)
        return 0;
    exec_external(argc - 1, argv + 1);
    return 127;
}

static int is_builtin_forward(const char *name);
static int builtin_history(int argc, char **argv);
static int is_builtin(const char *name)
{
    return wc_streq(name, "cd") || wc_streq(name, "pwd") ||
           wc_streq(name, "export") || wc_streq(name, "echo") ||
           wc_streq(name, "exit") || wc_streq(name, "logout") || wc_streq(name, "unset") ||
           wc_streq(name, "umask") || wc_streq(name, "ulimit") ||
           wc_streq(name, "getopts") || wc_streq(name, "times") ||
           wc_streq(name, "jobs") ||
           wc_streq(name, "fg") || wc_streq(name, "bg") ||
           wc_streq(name, "disown") || wc_streq(name, "read") ||
           wc_streq(name, "true") || wc_streq(name, "false") ||
           wc_streq(name, ":") || wc_streq(name, "local") ||
           wc_streq(name, "return") || wc_streq(name, "break") ||
           wc_streq(name, "continue") || wc_streq(name, "set") ||
           wc_streq(name, "shift") || wc_streq(name, "trap") ||
           wc_streq(name, "eval") || wc_streq(name, "source") ||
           wc_streq(name, ".") || wc_streq(name, "wait") ||
           wc_streq(name, "kill") ||
           wc_streq(name, "alias") || wc_streq(name, "unalias") ||
           wc_streq(name, "type") || wc_streq(name, "command") ||
           wc_streq(name, "test") || wc_streq(name, "[" ) ||
           wc_streq(name, "history") ||
           wc_streq(name, "exec");
}

static int is_builtin_forward(const char *name)
{
    return is_builtin(name);
}

static int run_builtin(int argc, char **argv)
{
    const char *n = argv[0];
    if (wc_streq(n, "cd")) return builtin_cd(argc, argv);
    if (wc_streq(n, "pwd")) return builtin_pwd();
    if (wc_streq(n, "export")) return builtin_export(argc, argv);
    if (wc_streq(n, "echo")) return builtin_echo(argc, argv);
    if (wc_streq(n, "exit")) return builtin_exit(argc, argv);
    if (wc_streq(n, "logout")) return builtin_exit(argc, argv);
    if (wc_streq(n, "unset")) return builtin_unset(argc, argv);
    if (wc_streq(n, "umask")) return builtin_umask(argc, argv);
    if (wc_streq(n, "ulimit")) return builtin_ulimit(argc, argv);
    if (wc_streq(n, "getopts")) return builtin_getopts(argc, argv);
    if (wc_streq(n, "times")) return builtin_times(argc, argv);
    if (wc_streq(n, "jobs")) return builtin_jobs(argc, argv);
    if (wc_streq(n, "fg")) return builtin_fg(argc, argv);
    if (wc_streq(n, "bg")) return builtin_bg(argc, argv);
    if (wc_streq(n, "disown")) return builtin_disown(argc, argv);
    if (wc_streq(n, "read")) return builtin_read(argc, argv);
    if (wc_streq(n, "true") || wc_streq(n, ":")) return 0;
    if (wc_streq(n, "false")) return 1;
    if (wc_streq(n, "local")) return builtin_local(argc, argv);
    if (wc_streq(n, "return")) return builtin_return(argc, argv);
    if (wc_streq(n, "break")) return builtin_break_continue(argc, argv, 1);
    if (wc_streq(n, "continue")) return builtin_break_continue(argc, argv, 0);
    if (wc_streq(n, "set")) return builtin_set(argc, argv);
    if (wc_streq(n, "shift")) return builtin_shift(argc, argv);
    if (wc_streq(n, "trap")) return builtin_trap(argc, argv);
    if (wc_streq(n, "eval")) return builtin_eval(argc, argv);
    if (wc_streq(n, "source") || wc_streq(n, ".")) return builtin_source(argc, argv);
    if (wc_streq(n, "wait")) return builtin_wait(argc, argv);
    if (wc_streq(n, "kill")) return builtin_kill(argc, argv);
    if (wc_streq(n, "alias")) return builtin_alias(argc, argv);
    if (wc_streq(n, "unalias")) return builtin_unalias(argc, argv);
    if (wc_streq(n, "history")) return builtin_history(argc, argv);
    if (wc_streq(n, "type")) return builtin_type(argc, argv);
    if (wc_streq(n, "exec")) return builtin_exec(argc, argv);
    if (wc_streq(n, "test") || wc_streq(n, "[")) return builtin_test(argc, argv);
    if (wc_streq(n, "command")) {
        if (argc >= 2 && wc_streq(argv[1], "-v")) {
            int rc = 0;
            for (int i = 2; i < argc; i++) {
                const char *cn = argv[i];
                int ai = alias_find(cn);
                char path[SH_WORD_MAX];
                if (ai >= 0) {
                    out_str(STDOUT_FILENO, "alias ");
                    out_str(STDOUT_FILENO, cn);
                    out_str(STDOUT_FILENO, "='");
                    out_str(STDOUT_FILENO, aliases[ai].val);
                    out_str(STDOUT_FILENO, "'\n");
                } else if (is_builtin(cn) || lookup_function_forward(cn) >= 0) {
                    out_str(STDOUT_FILENO, cn);
                    out_str(STDOUT_FILENO, "\n");
                } else if (find_in_path(cn, path, (int)sizeof path)) {
                    out_str(STDOUT_FILENO, path);
                    out_str(STDOUT_FILENO, "\n");
                } else {
                    rc = 1;
                }
            }
            return rc;
        }
        return 0;
    }
    return 127;
}

/* --- external command execution --------------------------------------- */

static int try_mpy_script(int argc, char **argv, const char *path, char **envp)
{
    long fd = wc_open(path);
    if (fd < 0)
        return 0;
    char head[48];
    long got = wc_read(fd, head, sizeof head - 1);
    wc_close(fd);
    if (got < 3 || head[0] != '#' || head[1] != '!')
        return 0;
    int i = 2;
    while (i < got && (head[i] == ' ' || head[i] == '\t'))
        i++;
    static const char want[] = "/bin/mpy";
    int n = (int)sizeof(want) - 1;
    if (i + n > got)
        return 0;
    for (int k = 0; k < n; k++)
        if (head[i + k] != want[k])
            return 0;
    if (i + n < got && head[i + n] != '\n' && head[i + n] != '\r' &&
        head[i + n] != ' ' && head[i + n] != '\t')
        return 0;
    char *nargv[SH_ARGS_MAX + 2];
    int na = 0;
    nargv[na++] = (char *)"/bin/mpy";
    nargv[na++] = (char *)path;
    for (int k = 1; k < argc && na < SH_ARGS_MAX + 1; k++)
        nargv[na++] = argv[k];
    nargv[na] = 0;
    wc_exec("/bin/mpy", na, nargv, envp);
    return 1;
}

static void exec_external(int argc, char **argv)
{
    build_env_ptrs();
    const char *name = argv[0];
    if (find_ch(name, '/') != 0) {
        if (!try_mpy_script(argc, argv, name, env_ptrs))
            wc_exec(name, argc, argv, env_ptrs);
        err2("sh: ", name, ": cannot execute");
        wc_exit(127);
    }
    const char *path = var_get("PATH");
    if (path == 0 || path[0] == '\0')
        path = "/bin:/sbin:/usr/bin:/usr/sbin";
    const char *p = path;
    while (1) {
        const char *colon = find_ch(p, ':');
        unsigned long dl = colon ? (unsigned long)(colon - p) : wc_strlen(p);
        char cand[SH_WORD_MAX];
        int o = 0;
        if (dl == 0) {
            copy_bounded(cand, sizeof cand, ".");
        } else {
            for (unsigned long k = 0; k < dl && o + 1 < SH_WORD_MAX; k++)
                cand[o++] = p[k];
            cand[o] = '\0';
        }
        if (o + 1 + (int)wc_strlen(name) + 1 < SH_WORD_MAX) {
            cand[o++] = '/';
            cand[o] = '\0';
            app_strn(cand, &o, sizeof cand, name);
            cand[o] = '\0';
            if (!try_mpy_script(argc, argv, cand, env_ptrs))
                wc_exec(cand, argc, argv, env_ptrs);
        }
        if (colon == 0)
            break;
        p = colon + 1;
    }
    err2("sh: ", name, ": not found");
    wc_exit(127);
}

static int status_from_code(int code)
{
    if ((code & 0xff00) == WC_WAIT_STOPPED)
        return 128 + (code & 0xff);
    if ((code & 0xff00) == WC_WAIT_CONTINUED)
        return 0;
    if (code < 0)
        return 128 + (-code);
    return code & 0xFF;
}

/* --- execution -------------------------------------------------------- */

static int exec_node(int ni, int cond_mode);
static int exec_in_child(int ni);

static void check_pending_signal(void)
{
    int sig = sig_pending;
    if (sig == 0)
        return;
    sig_pending = 0;
    char *slot = trap_slot(sig);
    if (slot != 0 && slot[0] != '\0') {
        int saved = last_status;
        char cmd[SH_WORD_MAX];
        copy_bounded(cmd, sizeof cmd, slot);
        (void)run_script_text(cmd);
        last_status = saved;
    }
}

static int lookup_function_forward(const char *name);
static int lookup_function(const char *name)
{
    return func_find(name);
}

static int call_function(int fi, int argc, char **argv, int cond_mode)
{
    if (func_depth >= SH_FUNC_DEPTH) {
        err_str("sh: function nesting too deep\n");
        return 1;
    }
    if (fi < 0 || fi >= SH_FUNC_MAX || !funcs[fi].used)
        return 1;
    int fdepth = func_depth;
    struct pos_save *ps = &pos_stack[fdepth];
    ps->npos = npos;
    for (int i = 0; i < npos; i++)
        copy_bounded(ps->params[i], SH_PARAM_MAX, pos_params[i]);
    npos = 0;
    for (int i = 1; i < argc && npos < SH_MAX_POS; i++)
        copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
    local_base[fdepth] = nlocals;
    func_depth++;
    int body = funcs[fi].body;
    int st = exec_node(body, cond_mode);
    func_depth--;
    if (return_flag) {
        return_flag = 0;
        st = return_code;
    }
    restore_locals(local_base[fdepth]);
    npos = ps->npos;
    for (int i = 0; i < npos; i++)
        copy_bounded(pos_params[i], SH_PARAM_MAX, ps->params[i]);
    return st;
}

static int split_assignment_raw(const char *raw, char *name, int ncap,
                                const char **valraw)
{
    /* raw is the unexpanded token; name must be plain characters, then '=' */
    int i = 0;
    if (!sh_isname_start((unsigned char)raw[0]))
        return 0;
    while (sh_isname((unsigned char)raw[i])) {
        if (i >= ncap - 1)
            return 0;
        name[i] = raw[i];
        i++;
    }
    if (raw[i] != '=')
        return 0;
    name[i] = '\0';
    *valraw = raw + i + 1;
    return 1;
}

struct asg {
    char name[VAR_NAME];
    char val[SH_FIELD_MAX];
};

static int lookup_function_forward(const char *name)
{
    return lookup_function(name);
}

static int wait_code_stopped(int code);
static int wait_code_continued(int code);
static int job_add_foreground(long pgid, long pid, int si);
static void job_print(int j, const char *state);

static int exec_simple(int si, int cond_mode)
{
    had_cmdsub = 0;
    struct scmd *c = &scmds[si];
    char *argv[SH_ARGS_MAX + 1];
    int argc = 0;
    struct asg asgs[8];
    int nasg = 0;
    int saw_cmd = 0;
    int status = 0;

    for (int w = 0; w < c->nw; w++) {
        const char *raw = spool_get(c->woff[w]);
        if (!saw_cmd && argc == 0) {
            char nm[VAR_NAME];
            const char *vraw = 0;
            if (split_assignment_raw(raw, nm, VAR_NAME, &vraw)) {
                if (nasg < 8) {
                    copy_bounded(asgs[nasg].name, VAR_NAME, nm);
                    expand_single(vraw, asgs[nasg].val, SH_FIELD_MAX);
                    nasg++;
                }
                continue;
            }
            char atext[SH_FIELD_MAX];
            if (valid_name(raw) && alias_lookup_resolve(raw, atext, (int)sizeof atext, 0)) {
                static char atoks[16][SH_FIELD_MAX];
                int nt = shc_split_fields(atext, &atoks[0][0], SH_FIELD_MAX, 16);
                for (int t = 0; t < nt; t++) {
                    expand_word_mode(atoks[t], &xw_tmp, 0);
                    for (int k = 0; k < xw_tmp.n; k++) {
                        if (!noglob_flag && xw_tmp.f[k].glob && has_glob_chars(xw_tmp.f[k].s))
                            cmd_add_glob(argv, &argc, SH_ARGS_MAX, xw_tmp.f[k].s);
                        else
                            cmd_add_arg(argv, &argc, SH_ARGS_MAX, xw_tmp.f[k].s);
                    }
                }
                saw_cmd = 1;
                continue;
            }
        }
        saw_cmd = 1;
        expand_word_mode(raw, &xw_tmp, 0);
        for (int k = 0; k < xw_tmp.n; k++) {
            if (!noglob_flag && xw_tmp.f[k].glob && has_glob_chars(xw_tmp.f[k].s))
                cmd_add_glob(argv, &argc, SH_ARGS_MAX, xw_tmp.f[k].s);
            else
                cmd_add_arg(argv, &argc, SH_ARGS_MAX, xw_tmp.f[k].s);
        }
    }
    argv[argc] = 0;
    if (shell_exit_flag)
        return shell_exit_code;
    if (xtrace_flag && argc > 0) {
        err_str("+ ");
        for (int k = 0; k < argc; k++) {
            if (k > 0)
                err_str(" ");
            err_str(argv[k]);
        }
        err_str("\n");
    }

    /* Redirection targets. */
    if (c->nr > 0)
        expand_redir_targets(&gredirs[c->roff], c->nr, redir_targets);

    /* Prefix assignments. */
    for (int a = 0; a < nasg; a++) {
        int export_it = argc > 0 ? 1 : 0;
        var_set(asgs[a].name, asgs[a].val, export_it);
        if (export_it)
            (void)wc_setenv(asgs[a].name, asgs[a].val);
    }
    if (argc == 0) {
        /* Assignments and/or redirections only: the exit status is that of
         * the last command substitution, if any. */
        if (had_cmdsub)
            status = cmdsub_status;
        if (c->nr > 0) {
            int saved[10];
            save_fds(saved);
            if (apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0)
                status = 1;
            restore_fds(saved);
        }
        return status;
    }

    int skip_fn = 0;
    if (wc_streq(argv[0], "command")) {
        if (argc >= 2 && wc_streq(argv[1], "-v"))
            return run_builtin(argc, argv);
        if (argc < 2)
            return 0;
        for (int k = 1; k < argc; k++)
            argv[k - 1] = argv[k];
        argc--;
        argv[argc] = 0;
        skip_fn = 1;
    }
    int isfn = skip_fn ? -1 : lookup_function(argv[0]);
    int isbi = is_builtin(argv[0]);

    if (isfn >= 0) {
        int saved[10];
        int has_red = c->nr > 0;
        if (has_red) {
            save_fds(saved);
            if (apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0) {
                restore_fds(saved);
                return 1;
            }
        }
        status = call_function(isfn, argc, argv, cond_mode);
        if (has_red)
            restore_fds(saved);
        return status;
    }
    if (isbi) {
        if (wc_streq(argv[0], "exec") && argc == 1) {
            if (c->nr > 0 && apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0)
                return 1;
            return 0;
        }
        int saved[10];
        int has_red = c->nr > 0;
        if (has_red) {
            save_fds(saved);
            if (apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0) {
                restore_fds(saved);
                return 1;
            }
        }
        status = run_builtin(argc, argv);
        if (has_red)
            restore_fds(saved);
        return status;
    }

    if (direct_exec_simple) {
        if (c->nr > 0 && apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0)
            wc_exit(1);
        exec_external(argc, argv);
        wc_exit(127);
    }
    long pid = wc_fork();
    if (pid == 0) {
        in_child_process = 1;
        reset_child_traps();
        (void)wc_setpgid(0, 0);
        if (c->nr > 0 && apply_redirs(&gredirs[c->roff], c->nr, redir_targets) < 0)
            wc_exit(1);
        if (isfn >= 0)
            wc_exit(call_function(isfn, argc, argv, 0) & 0xFF);
        exec_external(argc, argv);
        wc_exit(127);
    }
    if (pid < 0) {
        err_str("sh: fork failed\n");
        return 1;
    }
    (void)wc_setpgid(pid, pid);
    int fslot = -1;
    if (interactive_shell) {
        fslot = job_add_foreground(pid, pid, si);
        (void)wc_tcsetpgrp(0, pid);
    }
    int code = 0;
    long r;
    int stopped_now = 0;
    if (interactive_shell) {
        for (;;) {
            r = wc_waitpid(pid, &code, WC_WUNTRACED | WC_WCONTINUED);
            if (r == WC_EAGAIN)
                continue;
            if (r < 0)
                break;
            if (wait_code_stopped(code)) {
                stopped_now = 1;
                if (fslot >= 0) {
                    jobs[fslot].stopped = 1;
                    jobs[fslot].stop_sig = code & 0xff;
                }
                break;
            }
            if (wait_code_continued(code))
                continue;
            break;
        }
        (void)wc_tcsetpgrp(0, shell_pgid);
    } else {
        do {
            r = wc_waitpid(pid, &code, 0);
        } while (r == WC_EAGAIN);
    }
    if (stopped_now) {
        int sig = code & 0xff;
        if (fslot >= 0) {
            jobs[fslot].last_code = 0;
            job_print(fslot, "Stopped");
        }
        last_status = 128 + sig;
        return last_status;
    }
    if (fslot >= 0)
        jobs[fslot].used = 0;
    if (r < 0)
        return 127;
    if (code < 0)
        out_str(STDOUT_FILENO, "\n");
    return status_from_code(code);
}

static int job_alloc(long pgid, const long *pids, int npids)
{
    int slot = -1;
    for (int j = 0; j < SH_JOB_MAX; j++)
        if (!jobs[j].used) { slot = j; break; }
    if (slot < 0)
        return -1;
    struct sh_job *jb = &jobs[slot];
    jb->used = 1;
    jb->pgid = (int)pgid;
    jb->npids = npids;
    jb->reaped = 0;
    jb->done = 0;
    jb->stopped = 0;
    jb->stop_sig = 0;
    jb->last_code = 0;
    for (int k = 0; k < npids && k < SH_MAX_STAGES; k++)
        jb->pids[k] = (int)pids[k];
    jb->cmd[0] = '\0';
    return slot;
}

static void job_cmd_scmd(struct sh_job *jb, int si, int amp)
{
    int o = 0;
    int have_cmd = 0;
    if (si >= 0 && si < nscmds) {
        struct scmd *sc = &scmds[si];
        for (int w = 0; w < sc->nw; w++) {
            const char *s = spool_get(sc->woff[w]);
            if (s == 0)
                continue;
            if (have_cmd && o + 2 < (int)sizeof jb->cmd)
                jb->cmd[o++] = ' ';
            for (int k = 0; s[k] != '\0' && o + 2 < (int)sizeof jb->cmd; k++)
                jb->cmd[o++] = s[k];
            have_cmd = 1;
        }
    }
    if (!have_cmd) {
        const char *s = "job";
        for (int k = 0; s[k] != '\0' && o + 2 < (int)sizeof jb->cmd; k++)
            jb->cmd[o++] = s[k];
    }
    if (amp && o + 2 < (int)sizeof jb->cmd) {
        jb->cmd[o++] = ' ';
        jb->cmd[o++] = '&';
    }
    jb->cmd[o] = '\0';
}

static int job_add(long pgid, const long *pids, int npids, int node, int amp)
{
    int slot = job_alloc(pgid, pids, npids);
    if (slot < 0)
        return -1;
    int si = -1;
    if (node >= 0 && node < nnodes && nodes[node].type == N_SIMPLE)
        si = nodes[node].a;
    job_cmd_scmd(&jobs[slot], si, amp);
    return slot;
}

static int job_add_foreground(long pgid, long pid, int si)
{
    int slot = job_alloc(pgid, &pid, 1);
    if (slot < 0)
        return -1;
    job_cmd_scmd(&jobs[slot], si, 0);
    return slot;
}

static int exec_pipeline(int ni, int cond_mode)
{
    int stages[SH_MAX_STAGES];
    int ns = 0;
    for (int k = nodes[ni].a; k > 0 && ns < SH_MAX_STAGES; k = nodes[k].next)
        stages[ns++] = k;
    if (ns == 1)
        return exec_node(stages[0], cond_mode);

    int pipes[SH_MAX_STAGES - 1][2];
    for (int k = 0; k < ns - 1; k++) {
        if (wc_pipe(pipes[k]) < 0) {
            err_str("sh: pipe failed\n");
            for (int j = 0; j < k; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            return 1;
        }
    }
    long pids[SH_MAX_STAGES];
    long first_pid = 0;
    for (int k = 0; k < ns; k++) {
        long pid = wc_fork();
        if (pid == 0) {
            in_child_process = 1;
            (void)wc_setpgid(0, k == 0 ? 0 : first_pid);
            if (k > 0)
                wc_dup2(pipes[k - 1][0], STDIN_FILENO);
            if (k < ns - 1) {
                wc_dup2(pipes[k][1], STDOUT_FILENO);
                if (node_pipe_err[stages[k]])
                    wc_dup2(pipes[k][1], STDERR_FILENO);
            }
            for (int j = 0; j < ns - 1; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            int st = exec_in_child(stages[k]);
            wc_exit(st & 0xFF);
        }
        if (pid < 0) {
            err_str("sh: fork failed\n");
            for (int j = 0; j < ns - 1; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            for (int j = 0; j < k; j++) {
                int dummy;
                (void)wc_waitpid(pids[j], &dummy, 0);
            }
            return 1;
        }
        if (k == 0)
            first_pid = pid;
        (void)wc_setpgid(pid, first_pid);
        pids[k] = pid;
    }
    for (int k = 0; k < ns - 1; k++) {
        wc_close(pipes[k][0]);
        wc_close(pipes[k][1]);
    }
    int last_code = 0;
    int codes[SH_MAX_STAGES];
    for (int k = 0; k < ns; k++)
        codes[k] = 0;
    int fslot = -1;
    int stopped_now = 0;
    int stop_sig = 0;
    if (interactive_shell) {
        fslot = job_add(first_pid, pids, ns, stages[0], 0);
        (void)wc_tcsetpgrp(0, first_pid);
        int reaped = 0;
        for (;;) {
            int code = 0;
            long r = wc_waitpid(-first_pid, &code,
                                WC_WUNTRACED | WC_WCONTINUED);
            if (r == WC_EAGAIN)
                continue;
            if (r < 0)
                break;
            if (wait_code_stopped(code)) {
                stopped_now = 1;
                stop_sig = code & 0xff;
                if (fslot >= 0) {
                    jobs[fslot].stopped = 1;
                    jobs[fslot].stop_sig = stop_sig;
                }
                break;
            }
            if (wait_code_continued(code)) {
                if (fslot >= 0)
                    jobs[fslot].stopped = 0;
                continue;
            }
            for (int k = 0; k < ns; k++) {
                if (pids[k] == r) {
                    codes[k] = status_from_code(code);
                    if (k == ns - 1)
                        last_code = code;
                    break;
                }
            }
            reaped++;
            if (reaped >= ns)
                break;
        }
        (void)wc_tcsetpgrp(0, shell_pgid);
        if (stopped_now) {
            if (fslot >= 0) {
                jobs[fslot].last_code = 0;
                job_print(fslot, "Stopped");
            }
            last_status = 128 + stop_sig;
            return last_status;
        }
        if (fslot >= 0)
            jobs[fslot].used = 0;
    } else {
        for (int k = 0; k < ns; k++) {
            int code = 0;
            long r;
            do {
                r = wc_waitpid(pids[k], &code, 0);
            } while (r == WC_EAGAIN);
            if (r == pids[ns - 1] || k == ns - 1)
                last_code = code;
            codes[k] = status_from_code(code);
        }
    }
    if (last_code < 0)
        out_str(STDOUT_FILENO, "\n");
    int ret = status_from_code(last_code);
    if (pipefail_flag) {
        for (int k = 0; k < ns; k++)
            if (codes[k] != 0)
                ret = codes[k];
    }
    return ret;
}

static int exec_background(int ni)
{
    int stages[SH_MAX_STAGES];
    int ns = 0;
    if (nodes[ni].type == N_PIPE) {
        for (int k = nodes[ni].a; k > 0 && ns < SH_MAX_STAGES; k = nodes[k].next)
            stages[ns++] = k;
    } else {
        stages[ns++] = ni;
    }
    int pipes[SH_MAX_STAGES - 1][2];
    for (int k = 0; k < ns - 1; k++) {
        if (wc_pipe(pipes[k]) < 0) {
            err_str("sh: pipe failed\n");
            for (int j = 0; j < k; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            return 1;
        }
    }
    long pids[SH_MAX_STAGES];
    long pgid = 0;
    for (int k = 0; k < ns; k++) {
        long pid = wc_fork();
        if (pid == 0) {
            in_child_process = 1;
            if (ns > 1) {
                (void)wc_setpgid(0, k == 0 ? 0 : pgid);
                if (k > 0)
                    wc_dup2(pipes[k - 1][0], STDIN_FILENO);
                if (k < ns - 1) {
                    wc_dup2(pipes[k][1], STDOUT_FILENO);
                    if (node_pipe_err[stages[k]])
                        wc_dup2(pipes[k][1], STDERR_FILENO);
                }
                for (int j = 0; j < ns - 1; j++) {
                    wc_close(pipes[j][0]);
                    wc_close(pipes[j][1]);
                }
            } else {
                (void)wc_setpgid(0, 0);
            }
            if (nodes[stages[k]].type == N_SIMPLE)
                direct_exec_simple = 1;
            int st = exec_in_child(stages[k]);
            wc_exit(st & 0xFF);
        }
        if (pid < 0) {
            err_str("sh: fork failed\n");
            for (int j = 0; j < ns - 1; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            for (int j = 0; j < k; j++) {
                int dummy;
                (void)wc_waitpid(pids[j], &dummy, 0);
            }
            return 1;
        }
        pids[k] = pid;
        if (pgid == 0)
            pgid = pid;
        (void)wc_setpgid(pid, pgid);
    }
    for (int k = 0; k < ns - 1; k++) {
        wc_close(pipes[k][0]);
        wc_close(pipes[k][1]);
    }
    int slot = job_add(pgid, pids, ns, stages[0], 1);
    if (slot < 0) {
        err_str("sh: too many jobs\n");
        return 1;
    }
    last_bg_pid = pgid;
    if (interactive_shell) {
        out_str(STDOUT_FILENO, "[");
        wc_put_dec(STDOUT_FILENO, (unsigned long)(slot + 1));
        out_str(STDOUT_FILENO, "] ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)pgid);
        out_str(STDOUT_FILENO, "\n");
    }
    return 0;
}

static int exec_in_child(int ni)
{
    in_child_process = 1;
    reset_child_traps();
    int st = exec_node(ni, 1);
    if (shell_exit_flag)
        st = shell_exit_code;
    return st;
}

static int exec_list(int li, int cond_mode)
{
    int status = 0;
    for (int k = 0; k < lsts[li].n; k++) {
        andor_skipped = 0;
        status = exec_node(lsts[li].items[k], cond_mode);
        last_status = status;
        check_pending_signal();
        if (shell_exit_flag || return_flag || break_count > 0 ||
            continue_count > 0)
            break;
        if (errexit && !cond_mode && status != 0 && !andor_skipped) {
            shell_exit_flag = 1;
            shell_exit_code = status & 0xFF;
            break;
        }
    }
    return status;
}

static int exec_for(int ni, int cond_mode)
{
    int body = nodes[ni].a;
    int wi = nodes[ni].b;
    const char *name = spool_get(nodes[ni].c);
    if (loop_values_depth >= SH_LOOP_POOL) {
        err_str("sh: too many nested loops\n");
        return 1;
    }
    char (*values)[SH_FIELD_MAX] = loop_values_pool[loop_values_depth++];
    int nvals = 0;
    if (wi < 0) {
        for (int i = 0; i < npos && nvals < 64; i++)
            copy_bounded(values[nvals++], SH_FIELD_MAX, pos_params[i]);
    } else {
        for (int w = 0; w < wlists[wi].n; w++) {
            expand_word_mode(spool_get(wlists[wi].off[w]), &xw_tmp, 0);
            for (int k = 0; k < xw_tmp.n && nvals < 64; k++)
                copy_bounded(values[nvals++], SH_FIELD_MAX, xw_tmp.f[k].s);
        }
    }
    int status = 0;
    loop_depth++;
    for (int v = 0; v < nvals; v++) {
        var_set(name, values[v], 0);
        status = exec_node(body, cond_mode);
        last_status = status;
        if (shell_exit_flag || return_flag)
            break;
        if (break_count > 0) {
            break_count--;
            break;
        }
        if (continue_count > 0) {
            continue_count--;
            if (continue_count > 0)
                break;
        }
    }
    loop_depth--;
    loop_values_depth--;
    return status;
}

static int exec_select(int ni, int cond_mode)
{
    int body = nodes[ni].a;
    int wi = nodes[ni].b;
    const char *name = spool_get(nodes[ni].c);
    if (loop_values_depth >= SH_LOOP_POOL) {
        err_str("sh: too many nested loops\n");
        return 1;
    }
    char (*values)[SH_FIELD_MAX] = loop_values_pool[loop_values_depth++];
    int nvals = 0;
    if (wi < 0) {
        for (int i = 0; i < npos && nvals < 64; i++)
            copy_bounded(values[nvals++], SH_FIELD_MAX, pos_params[i]);
    } else {
        for (int w = 0; w < wlists[wi].n; w++) {
            expand_word_mode(spool_get(wlists[wi].off[w]), &xw_tmp, 0);
            for (int k = 0; k < xw_tmp.n && nvals < 64; k++)
                copy_bounded(values[nvals++], SH_FIELD_MAX, xw_tmp.f[k].s);
        }
    }
    int status = 0;
    loop_depth++;
    for (;;) {
        for (int i = 0; i < nvals; i++) {
            out_str(STDERR_FILENO, " ");
            wc_put_dec(STDERR_FILENO, (unsigned long)(i + 1));
            out_str(STDERR_FILENO, ") ");
            out_str(STDERR_FILENO, values[i]);
            out_str(STDERR_FILENO, "\n");
        }
        const char *ps3 = var_get("PS3");
        out_str(STDERR_FILENO, (ps3 != 0 && ps3[0] != '\0') ? ps3 : "#? ");
        char line[SH_LINE_MAX];
        int n = 0;
        int got = 0;
        for (;;) {
            char ch = 0;
            long r = wc_read(STDIN_FILENO, &ch, 1);
            if (r <= 0)
                break;
            got = 1;
            if (ch == '\n')
                break;
            if (ch == '\r')
                continue;
            if (n + 1 < (int)sizeof line)
                line[n++] = ch;
        }
        if (!got) {
            status = 1;
            break;
        }
        line[n] = '\0';
        const char *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        long choice = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            if (choice < 1000000)
                choice = choice * 10 + (*p - '0');
            p++;
            digits = 1;
        }
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (!digits || *p != '\0' || choice < 1 || choice > nvals)
            var_set(name, "", 0);
        else
            var_set(name, values[choice - 1], 0);
        status = exec_node(body, cond_mode);
        last_status = status;
        if (shell_exit_flag || return_flag)
            break;
        if (break_count > 0) {
            break_count--;
            break;
        }
        if (continue_count > 0) {
            continue_count--;
            if (continue_count > 0)
                break;
        }
    }
    loop_depth--;
    return status;
}

static int exec_while(int ni, int cond_mode)
{
    int cond = nodes[ni].a;
    int body = nodes[ni].b;
    int until = nodes[ni].c;
    int status = 0;
    loop_depth++;
    for (;;) {
        int cs = exec_node(cond, 1);
        if (shell_exit_flag || return_flag)
            break;
        if (until ? (cs == 0) : (cs != 0))
            break;
        status = exec_node(body, cond_mode);
        last_status = status;
        if (shell_exit_flag || return_flag)
            break;
        if (break_count > 0) {
            break_count--;
            break;
        }
        if (continue_count > 0) {
            continue_count--;
            if (continue_count > 0)
                break;
        }
    }
    loop_depth--;
    loop_values_depth--;
    return status;
}

static int exec_case(int ni, int cond_mode)
{
    char subject[SH_FIELD_MAX];
    expand_single(spool_get(nodes[ni].a), subject, sizeof subject);
    int first = nodes[ni].b;
    int n = nodes[ni].c;
    for (int k = 0; k < n; k++) {
        struct citem *ci = &citems[first + k];
        for (int p = 0; p < ci->npat; p++) {
            char pat[SH_FIELD_MAX];
            expand_single(spool_get(ci->pat[p]), pat, sizeof pat);
            if (shc_wild_match_utf8(pat, subject, sh_utf8_mode())) {
                if (ci->body == 0)
                    return 0;
                return exec_node(ci->body, cond_mode);
            }
        }
    }
    return 0;
}

/* --- [[ expr ]]: recursive descent on the collected tokens ------------- */
struct dbctx { int ei; int pos; int bad; };

static const char *db_raw(struct dbctx *c, int k)
{
    if (k < 0 || k >= dbexprs[c->ei].n)
        return 0;
    return spool_get(dbexprs[c->ei].off[k]);
}

static int db_is(struct dbctx *c, const char *s)
{
    const char *t = db_raw(c, c->pos);
    return t != 0 && wc_streq(t, s);
}

static int db_word(struct dbctx *c, char *out, int cap)
{
    const char *t = db_raw(c, c->pos);
    if (t == 0) { c->bad = 1; return 0; }
    c->pos++;
    expand_single(t, out, cap);
    return 1;
}

static int db_or(struct dbctx *c);

static int db_primary(struct dbctx *c)
{
    char lhs[SH_FIELD_MAX], rhs[SH_FIELD_MAX];
    if (db_is(c, "(")) {
        c->pos++;
        int v = db_or(c);
        if (!db_is(c, ")")) { c->bad = 1; return 0; }
        c->pos++;
        return v;
    }
    if (db_is(c, "-n") || db_is(c, "-z") || db_is(c, "-e") ||
        db_is(c, "-f") || db_is(c, "-d") || db_is(c, "-r") ||
        db_is(c, "-w") || db_is(c, "-x") || db_is(c, "-s") ||
        db_is(c, "-L") || db_is(c, "-h") || db_is(c, "-p") || db_is(c, "-S")) {
        char op[8];
        for (int k = 0; db_raw(c, c->pos)[k] != '\0' && k < 7; k++)
            op[k] = db_raw(c, c->pos)[k];
        int ol = 0;
        while (db_raw(c, c->pos)[ol] != '\0' && ol < 7) ol++;
        op[ol] = '\0';
        c->pos++;
        if (!db_word(c, lhs, (int)sizeof lhs)) return 0;
        struct wc_stat st;
        int have = wc_stat(lhs, &st) == 0;
        if (wc_streq(op, "-n")) return lhs[0] != '\0';
        if (wc_streq(op, "-z")) return lhs[0] == '\0';
        if (wc_streq(op, "-e")) return have;
        if (wc_streq(op, "-f")) return have && st.type != WC_ENTRY_DIR &&
                                       st.type != WC_ENTRY_LINK;
        if (wc_streq(op, "-d")) return have && st.type == WC_ENTRY_DIR;
        if (wc_streq(op, "-r")) return wc_access(lhs, WC_R_OK) == 0;
        if (wc_streq(op, "-w")) return wc_access(lhs, WC_W_OK) == 0;
        if (wc_streq(op, "-x")) return wc_access(lhs, WC_X_OK) == 0;
        if (wc_streq(op, "-s")) return have && st.size > 0;
        if (wc_streq(op, "-L") || wc_streq(op, "-h"))
            return have && st.type == WC_ENTRY_LINK;
        if (wc_streq(op, "-p")) return have && (st.mode & 0170000u) == 0010000u;
        if (wc_streq(op, "-S")) return have && (st.mode & 0170000u) == 0140000u;
        return 0;
    }
    if (!db_word(c, lhs, (int)sizeof lhs)) return 0;
    if (db_is(c, "=~")) {
        const char *rraw = db_raw(c, c->pos + 1);
        int quoted = rraw != 0 && (rraw[0] == '"' || rraw[0] == '\'');
        c->pos++;
        if (!db_word(c, rhs, (int)sizeof rhs)) return 0;
        if (quoted)
            return wc_streq(lhs, rhs);
        char bre[SH_FIELD_MAX * 2];
        ur_ere_to_bre(rhs, bre, (int)sizeof bre);
        int ms = 0, me = 0;
        return ur_bre_search(lhs, bre, 0, 0, &ms, &me);
    }
    if (db_is(c, "==") || db_is(c, "=") || db_is(c, "!=")) {
        int ne = db_is(c, "!=");
        c->pos++;
        if (!db_word(c, rhs, (int)sizeof rhs)) return 0;
        int m = shc_wild_match_utf8(rhs, lhs, sh_utf8_mode());
        return ne ? !m : m;
    }
    if (db_is(c, "-eq") || db_is(c, "-ne") || db_is(c, "-lt") ||
        db_is(c, "-le") || db_is(c, "-gt") || db_is(c, "-ge")) {
        char op[8];
        int ol = 0;
        while (db_raw(c, c->pos)[ol] != '\0' && ol < 7) { op[ol] = db_raw(c, c->pos)[ol]; ol++; }
        op[ol] = '\0';
        c->pos++;
        if (!db_word(c, rhs, (int)sizeof rhs)) return 0;
        long a = parse_long(lhs), b = parse_long(rhs);
        if (wc_streq(op, "-eq")) return a == b;
        if (wc_streq(op, "-ne")) return a != b;
        if (wc_streq(op, "-lt")) return a < b;
        if (wc_streq(op, "-le")) return a <= b;
        if (wc_streq(op, "-gt")) return a > b;
        return a >= b;
    }
    if (db_is(c, "<") || db_is(c, ">")) {
        int gt = db_is(c, ">");
        c->pos++;
        if (!db_word(c, rhs, (int)sizeof rhs)) return 0;
        int i = 0;
        while (lhs[i] != '\0' && lhs[i] == rhs[i]) i++;
        int cmp = (unsigned char)lhs[i] - (unsigned char)rhs[i];
        return gt ? cmp > 0 : cmp < 0;
    }
    return lhs[0] != '\0';
}

static int db_not(struct dbctx *c)
{
    if (db_is(c, "!")) {
        c->pos++;
        return !db_not(c);
    }
    return db_primary(c);
}

static int db_and(struct dbctx *c)
{
    int v = db_not(c);
    while (db_is(c, "&&")) {
        c->pos++;
        int r = db_not(c);
        v = v && r;
    }
    return v;
}

static int db_or(struct dbctx *c)
{
    int v = db_and(c);
    while (db_is(c, "||")) {
        c->pos++;
        int r = db_and(c);
        v = v || r;
    }
    return v;
}

static int exec_dbracket(int ni)
{
    ur_set_utf8(0);
    struct dbctx c;
    c.ei = nodes[ni].a;
    c.pos = 0;
    c.bad = 0;
    int v = db_or(&c);
    if (c.pos != dbexprs[c.ei].n) {
        err_str("sh: [[: unexpected operand\n");
        return 2;
    }
    if (c.bad) {
        err_str("sh: [[: missing operand\n");
        return 2;
    }
    return v ? 0 : 1;
}

static int exec_node(int ni, int cond_mode)
{
    if (ni <= 0 || ni >= nnodes)
        return 0;
    struct node *n = &nodes[ni];
    if (n->line > 0)
        current_lineno = n->line;
    switch (n->type) {
    case N_SIMPLE:
        return exec_simple(n->a, cond_mode);
    case N_DBRACKET:
        return exec_dbracket(ni);
    case N_LIST:
        return exec_list(n->a, cond_mode);
    case N_PIPE:
        return exec_pipeline(ni, cond_mode);
    case N_AND: {
        int a = exec_node(n->a, 1);
        if (a != 0) {
            andor_skipped = 1;
            return a;
        }
        andor_skipped = 0;
        return exec_node(n->b, cond_mode);
    }
    case N_OR: {
        int a = exec_node(n->a, 1);
        if (a == 0) {
            andor_skipped = 1;
            return 0;
        }
        andor_skipped = 0;
        return exec_node(n->b, cond_mode);
    }
    case N_BG:
        return exec_background(n->a);
    case N_NOT:
        return exec_node(n->a, 1) == 0 ? 1 : 0;
    case N_IF: {
        int c = exec_node(n->a, 1);
        if (shell_exit_flag || return_flag)
            return c;
        if (c == 0) {
            if (n->b == 0)
                return 0;
            return exec_node(n->b, cond_mode);
        }
        if (n->c != 0)
            return exec_node(n->c, cond_mode);
        return 0;
    }
    case N_WHILE:
        return exec_while(ni, cond_mode);
    case N_FOR:
        return exec_for(ni, cond_mode);
    case N_SELECT:
        return exec_select(ni, cond_mode);
    case N_CASE:
        return exec_case(ni, cond_mode);
    case N_FUNC:
        if (func_define(spool_get(n->b), n->a) != 0) {
            err_str("sh: too many functions\n");
            return 1;
        }
        return 0;
    case N_BRACE:
        if (n->a == 0)
            return 0;
        return exec_node(n->a, cond_mode);
    case N_SUBSHELL: {
        long pid = wc_fork();
        if (pid == 0) {
            in_child_process = 1;
            reset_child_traps();
            int st = n->a != 0 ? exec_node(n->a, 0) : 0;
            if (shell_exit_flag)
                st = shell_exit_code;
            if (trap_exit[0] != '\0') {
                char cmd[SH_WORD_MAX];
                copy_bounded(cmd, sizeof cmd, trap_exit);
                trap_exit[0] = '\0';
                int saved_flag = shell_exit_flag;
                shell_exit_flag = 0;
                last_status = st & 0xFF;
                (void)run_script_text(cmd);
                if (shell_exit_flag)
                    st = shell_exit_code;
                shell_exit_flag = saved_flag;
            }
            wc_exit(st & 0xFF);
        }
        if (pid < 0) {
            err_str("sh: fork failed\n");
            return 1;
        }
        int code = 0;
        long r;
        do {
            r = wc_waitpid(pid, &code, 0);
        } while (r == WC_EAGAIN);
        return r < 0 ? 127 : status_from_code(code);
    }
    case N_REDIR: {
        int saved[10];
        save_fds(saved);
        char targets[8][SH_FIELD_MAX];
        expand_redir_targets(&gredirs[n->b], n->c, targets);
        if (apply_redirs(&gredirs[n->b], n->c, targets) < 0) {
            restore_fds(saved);
            return 1;
        }
        int st = exec_node(n->a, cond_mode);
        restore_fds(saved);
        return st;
    }
    default:
        return 0;
    }
}

static int run_script_text(const char *text)
{
    int saved_nnodes = nnodes;
    int saved_nscmds = nscmds;
    int saved_nlsts = nlsts;
    int saved_nwlists = nwlists;
    int saved_ncitems = ncitems;
    int saved_ndb = ndbexprs;
    int saved_ngredirs = ngredirs;
    int saved_nspool = nspool;
    int saved_hd = hd_count;
    int root;
    int hd_bad = 0;
    if (hd_prepare(text, hd_src, (int)sizeof hd_src) < 0) {
        root = -1;
        hd_bad = 1;
    } else {
        root = parse_script_text(hd_src);
    }
    if (root < 0) {
        nnodes = saved_nnodes;
        nscmds = saved_nscmds;
        nlsts = saved_nlsts;
        nwlists = saved_nwlists;
        ncitems = saved_ncitems;
        ndbexprs = saved_ndb;
        ngredirs = saved_ngredirs;
        nspool = saved_nspool;
        for (int h = saved_hd; h < hd_count; h++) {
            wc_unlink(hd_path[h]);
            wc_unlink(hd_exp_path[h]);
        }
        hd_count = saved_hd;
        last_status = 2;
        if (hd_bad)
            err_str("sh: syntax error: unterminated here-document\n");
        return 2;
    }
    int st = exec_node(root, 0);
    /* Functions defined by the sourced/eval'd script must keep their body
     * nodes alive, so the arena is only rolled back when nothing lasting was
     * defined.  Keeping it is safe and bounded by SH_MAX_NODES. */
    if (nspool > SH_SPOOL_SIZE - 2048 || nnodes > SH_MAX_NODES - 128) {
        nnodes = saved_nnodes;
        nscmds = saved_nscmds;
        nlsts = saved_nlsts;
        nwlists = saved_nwlists;
        ncitems = saved_ncitems;
        ndbexprs = saved_ndb;
        ngredirs = saved_ngredirs;
        nspool = saved_nspool;
    }
    for (int h = saved_hd; h < hd_count; h++) {
        wc_unlink(hd_path[h]);
        wc_unlink(hd_exp_path[h]);
    }
    hd_count = saved_hd;
    return st;
}

/* --- scripts and interactive mode ------------------------------------- */

static void load_profile(void)
{
    long n = read_file_into("/etc/profile", scratch, SH_SCRIPT_MAX);
    if (n > 0) {
        int saved_flag = shell_exit_flag;
        int saved_code = shell_exit_code;
        shell_exit_flag = 0;
        (void)run_script_text(scratch);
        shell_exit_flag = saved_flag;
        shell_exit_code = saved_code;
    }
}

static void run_stdin_all(void)
{
    long n = 0;
    while (n < SH_SCRIPT_MAX) {
        long r = wc_read(STDIN_FILENO, filebuf + n,
                         (unsigned long)(SH_SCRIPT_MAX - n));
        if (r <= 0)
            break;
        n += r;
    }
    filebuf[n] = '\0';
    (void)run_script_text(filebuf);
}

static void shell_finish(int code)
{
    if (trap_exit[0] != '\0') {
        char cmd[SH_WORD_MAX];
        copy_bounded(cmd, sizeof cmd, trap_exit);
        trap_exit[0] = '\0';
        int saved_flag = shell_exit_flag;
        shell_exit_flag = 0;
        last_status = code & 0xFF;
        (void)run_script_text(cmd);
        if (shell_exit_flag)
            code = shell_exit_code;
        shell_exit_flag = saved_flag;
    }
    wc_exit(code & 0xFF);
}

/* --- persistent history, alias helpers and completion (0.1.913) ------- */
#define SH_HIST_MAX 100
#define SH_HIST_LINE 512
#define SH_COMP_MAX 128
#define SH_COMP_LEN SH_FIELD_MAX
static char sh_hist[SH_HIST_MAX][SH_HIST_LINE];
static int sh_hist_n;

static void sh_hist_file(char *out, int cap)
{
    char home[256];
    sh_home_default(home, sizeof home);
    int o = 0;
    app_strn(out, &o, cap, home);
    app_strn(out, &o, cap, "/.sh_history");
    out[o] = '\0';
}

static void sh_hist_add(const char *s)
{
    if (s == 0 || s[0] == '\0')
        return;
    if (sh_hist_n >= SH_HIST_MAX) {
        for (int i = 1; i < SH_HIST_MAX; i++)
            copy_bounded(sh_hist[i - 1], SH_HIST_LINE, sh_hist[i]);
        sh_hist_n = SH_HIST_MAX - 1;
    }
    copy_bounded(sh_hist[sh_hist_n], SH_HIST_LINE, s);
    sh_hist_n++;
}

static void sh_hist_load(void)
{
    sh_hist_n = 0;
    char path[320];
    sh_hist_file(path, (int)sizeof path);
    long fd = wc_open(path);
    if (fd < 0)
        return;
    char buf[SH_HIST_LINE];
    int bl = 0;
    char chunk[256];
    for (;;) {
        long r = wc_read(fd, chunk, sizeof chunk);
        if (r <= 0)
            break;
        for (long i = 0; i < r; i++) {
            char c = chunk[i];
            if (c == '\n') {
                buf[bl] = '\0';
                if (bl > 0)
                    sh_hist_add(buf);
                bl = 0;
            } else if (c != '\r' && bl < SH_HIST_LINE - 1) {
                buf[bl++] = c;
            }
        }
    }
    if (bl > 0) {
        buf[bl] = '\0';
        sh_hist_add(buf);
    }
    wc_close(fd);
}

static void sh_hist_save_all(void)
{
    char path[320];
    sh_hist_file(path, (int)sizeof path);
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    for (int i = 0; i < sh_hist_n; i++) {
        wc_write(fd, sh_hist[i], wc_strlen(sh_hist[i]));
        wc_write(fd, "\n", 1);
    }
    wc_close(fd);
}

static int sh_hist_has(const char *hay, const char *needle, int nlen)
{
    if (nlen <= 0)
        return 1;
    for (int i = 0; hay[i] != '\0'; i++) {
        int k = 0;
        while (k < nlen && hay[i + k] == needle[k])
            k++;
        if (k == nlen)
            return 1;
    }
    return 0;
}

static int sh_hist_find(const char *q, int qlen, int from)
{
    if (qlen <= 0 || sh_hist_n <= 0)
        return -1;
    if (from >= sh_hist_n)
        from = sh_hist_n - 1;
    for (int i = from; i >= 0; i--)
        if (sh_hist_has(sh_hist[i], q, qlen))
            return i;
    return -1;
}

static void sh_hist_last_arg(const char *cmd, char *out, int cap)
{
    const char *p = cmd;
    const char *last = 0;
    int last_len = 0;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
        if (*p == '\0')
            break;
        const char *st = p;
        int quote = 0;
        while (*p != '\0') {
            char c = *p;
            if (quote != 0) {
                if (c == '\\' && quote == '"' && p[1] != '\0') { p += 2; continue; }
                if (c == quote) quote = 0;
                p++;
                continue;
            }
            if (c == '\\' && p[1] != '\0') { p += 2; continue; }
            if (c == '\'' || c == '"') { quote = c; p++; continue; }
            if (c == ' ' || c == '\t' || c == '\n') break;
            p++;
        }
        last = st;
        last_len = (int)(p - st);
    }
    int o = 0;
    if (last != 0)
        for (int i = 0; i < last_len && o + 1 < cap; i++)
            out[o++] = last[i];
    out[o] = '\0';
}

static int sh_hist_starts(const char *cmd, const char *pre, int plen)
{
    for (int k = 0; k < plen; k++)
        if (cmd[k] != pre[k])
            return 0;
    return 1;
}

/* Expand !!, !N, !-N, !$ , !prefix and !?word from the current history.
 * Returns 0 on success and -1 when an event is missing (the token is copied
 * to err). */
static int sh_hist_expand(const char *in, char *out, int cap, char *err, int errcap)
{
    int o = 0;
    int insq = 0, indq = 0;
    int i = 0;
    out[0] = '\0';
    for (; in[i] != '\0';) {
        char c = in[i];
        if (c == '\\' && in[i + 1] != '\0') {
            app_ch(out, &o, cap, c);
            app_ch(out, &o, cap, in[i + 1]);
            i += 2;
            continue;
        }
        if (c == '\'' && !indq) {
            insq = !insq;
            app_ch(out, &o, cap, c);
            i++;
            continue;
        }
        if (c == '"' && !insq) {
            indq = !indq;
            app_ch(out, &o, cap, c);
            i++;
            continue;
        }
        if (c == '!' && !insq) {
            char n = in[i + 1];
            if (n == '!') {
                if (sh_hist_n <= 0) goto notfound;
                app_strn(out, &o, cap, sh_hist[sh_hist_n - 1]);
                i += 2;
                continue;
            }
            if (n == '$') {
                if (sh_hist_n <= 0) goto notfound;
                char arg[SH_FIELD_MAX];
                sh_hist_last_arg(sh_hist[sh_hist_n - 1], arg, (int)sizeof arg);
                if (arg[0] == '\0') goto notfound;
                app_strn(out, &o, cap, arg);
                i += 2;
                continue;
            }
            if (n == '-') {
                long num = 0;
                int j = i + 2;
                if (in[j] < '0' || in[j] > '9') {
                    app_ch(out, &o, cap, c);
                    i++;
                    continue;
                }
                while (in[j] >= '0' && in[j] <= '9') {
                    num = num * 10 + (in[j] - '0');
                    if (num > 1000000) break;
                    j++;
                }
                if (num < 1 || num > sh_hist_n) goto notfound;
                app_strn(out, &o, cap, sh_hist[sh_hist_n - (int)num]);
                i = j;
                continue;
            }
            if (n == '?') {
                char q[SH_HIST_LINE];
                int ql = 0;
                int j = i + 2;
                while (in[j] != '\0' && in[j] != '?' && in[j] != ' ' &&
                       in[j] != '\t' && in[j] != '\n' && ql < SH_HIST_LINE - 1)
                    q[ql++] = in[j++];
                q[ql] = '\0';
                if (in[j] == '?')
                    j++;
                if (ql == 0) goto notfound;
                {
                    int h = sh_hist_n - 1;
                    while (h >= 0 && !sh_hist_has(sh_hist[h], q, ql))
                        h--;
                    if (h < 0) goto notfound;
                    app_strn(out, &o, cap, sh_hist[h]);
                }
                i = j;
                continue;
            }
            if (n >= '0' && n <= '9') {
                long num = 0;
                int j = i + 1;
                while (in[j] >= '0' && in[j] <= '9') {
                    num = num * 10 + (in[j] - '0');
                    if (num > 1000000) break;
                    j++;
                }
                if (num < 1 || num > sh_hist_n) goto notfound;
                app_strn(out, &o, cap, sh_hist[num - 1]);
                i = j;
                continue;
            }
            if ((n >= 'a' && n <= 'z') || (n >= 'A' && n <= 'Z') ||
                n == '_' || n == '.' || n == '/') {
                char pre[SH_HIST_LINE];
                int pl = 0;
                int j = i + 1;
                while (in[j] != '\0' && in[j] != ' ' && in[j] != '\t' &&
                       in[j] != '\n' && in[j] != ';' && in[j] != '|' &&
                       in[j] != '&' && in[j] != '<' && in[j] != '>' &&
                       in[j] != '(' && in[j] != ')' && pl < SH_HIST_LINE - 1)
                    pre[pl++] = in[j++];
                pre[pl] = '\0';
                int h = sh_hist_n - 1;
                while (h >= 0 && !sh_hist_starts(sh_hist[h], pre, pl))
                    h--;
                if (h < 0) goto notfound;
                app_strn(out, &o, cap, sh_hist[h]);
                i = j;
                continue;
            }
            app_ch(out, &o, cap, c);
            i++;
            continue;
        }
        app_ch(out, &o, cap, c);
        i++;
    }
    out[o] = '\0';
    return 0;
notfound:
    {
        int eo = 0;
        int k = i;
        while (in[k] != '\0' && in[k] != ' ' && in[k] != '\t' && in[k] != '\n' &&
               eo + 1 < errcap)
            err[eo++] = in[k++];
        if (eo == 0)
            err[eo++] = '!';
        err[eo] = '\0';
    }
    return -1;
}

/* --- Line editor helpers ----------------------------------------------- */
static void ed_move_left(int n)
{
    for (int i = 0; i < n; i++)
        out_str(STDOUT_FILENO, "\b");
}

/* Redraw the text after the "$ " prompt. The screen cursor is at
 * old_cursor; the old text has old_len characters. Only backspaces, plain
 * characters and spaces are used, so both a real pty and the WindClone
 * surface can render it. */
static void ed_redraw(const char *line, int len, int cursor, int old_len, int old_cursor)
{
    ed_move_left(old_cursor);
    if (len > 0)
        wc_write(STDOUT_FILENO, line, len);
    int max = len > old_len ? len : old_len;
    for (int i = len; i < max; i++)
        out_str(STDOUT_FILENO, " ");
    ed_move_left(max - cursor);
}

/* Ctrl+R with live preview. Returns 0 = cancelled (original line restored),
 * 1 = candidate accepted and Enter pressed, 2 = candidate accepted with Tab
 * (line stays editable). */
static int sh_hist_search(char *line, int *plen, int *pcursor)
{
    static char orig[SH_LINE_MAX];
    copy_bounded(orig, sizeof orig, line);
    int olen = *plen;
    int ocur = *pcursor;
    char q[128];
    int qlen = 0;
    int found = -1;
    int from = sh_hist_n - 1;
    int disp_len = olen;
    char disp[SH_LINE_MAX];

#define SEARCH_DRAW() do { \
        int d = 0; \
        app_strn(disp, &d, (int)sizeof disp, "(reverse-i-search) "); \
        for (int qi = 0; qi < qlen; qi++) \
            app_ch(disp, &d, (int)sizeof disp, q[qi]); \
        if (found >= 0) { \
            app_strn(disp, &d, (int)sizeof disp, " -> "); \
            app_strn(disp, &d, (int)sizeof disp, sh_hist[found]); \
        } \
        disp[d] = '\0'; \
        ed_redraw(disp, d, d, disp_len, disp_len); \
        disp_len = d; \
    } while (0)

    SEARCH_DRAW();
    for (;;) {
        char ch;
        long r = wc_read(STDIN_FILENO, &ch, 1);
        if (r <= 0) {
            ed_redraw(orig, olen, olen, disp_len, disp_len);
            copy_bounded(line, SH_LINE_MAX, orig);
            *plen = olen;
            *pcursor = olen;
            return 1;
        }
        if (ch == '\r' || ch == '\n') {
            if (found >= 0) {
                copy_bounded(line, SH_LINE_MAX, sh_hist[found]);
                *plen = (int)wc_strlen(line);
                *pcursor = *plen;
                ed_redraw(line, *plen, *pcursor, disp_len, disp_len);
            } else {
                copy_bounded(line, SH_LINE_MAX, orig);
                *plen = olen;
                *pcursor = olen;
                ed_redraw(line, *plen, *pcursor, disp_len, disp_len);
            }
            return 1;
        }
        if (ch == '\t') {
            if (found >= 0) {
                copy_bounded(line, SH_LINE_MAX, sh_hist[found]);
                *plen = (int)wc_strlen(line);
                *pcursor = *plen;
                ed_redraw(line, *plen, *pcursor, disp_len, disp_len);
                return 2;
            }
            continue;
        }
        if (ch == 3 || ch == 27) {
            copy_bounded(line, SH_LINE_MAX, orig);
            *plen = olen;
            *pcursor = ocur;
            ed_redraw(line, *plen, *pcursor, disp_len, disp_len);
            return 0;
        }
        if (ch == 18) {
            if (qlen > 0) {
                if (found >= 0)
                    from = found - 1;
                else
                    from = sh_hist_n - 1;
                found = sh_hist_find(q, qlen, from);
                SEARCH_DRAW();
            }
            continue;
        }
        if (ch == '\b' || ch == 127) {
            if (qlen > 0) {
                qlen--;
                q[qlen] = '\0';
                found = qlen > 0 ? sh_hist_find(q, qlen, sh_hist_n - 1) : -1;
                from = found >= 0 ? found - 1 : sh_hist_n - 1;
                SEARCH_DRAW();
            }
            continue;
        }
        if (ch >= 32) {
            if (qlen < (int)sizeof q - 1) {
                q[qlen++] = ch;
                q[qlen] = '\0';
                found = sh_hist_find(q, qlen, sh_hist_n - 1);
                from = found >= 0 ? found - 1 : sh_hist_n - 1;
                SEARCH_DRAW();
            }
        }
    }
#undef SEARCH_DRAW
}

/* --- Tab completion ---------------------------------------------------- */
static char cm[SH_COMP_MAX][SH_COMP_LEN];
static int cmn;
static int tab_armed;
static int tab_sig_cursor;
static char tab_sig[SH_LINE_MAX];

static void comp_add(const char *s)
{
    for (int i = 0; i < cmn; i++)
        if (wc_streq(cm[i], s))
            return;
    if (cmn < SH_COMP_MAX)
        copy_bounded(cm[cmn++], SH_COMP_LEN, s);
}

static void comp_sort(void)
{
    for (int i = 1; i < cmn; i++) {
        char key[SH_COMP_LEN];
        copy_bounded(key, SH_COMP_LEN, cm[i]);
        int j = i - 1;
        while (j >= 0 && sh_strcmp(cm[j], key) > 0) {
            copy_bounded(cm[j + 1], SH_COMP_LEN, cm[j]);
            j--;
        }
        copy_bounded(cm[j + 1], SH_COMP_LEN, key);
    }
}

static int sh_has_prefix(const char *s, const char *p)
{
    int i = 0;
    while (p[i] != '\0') {
        if (s[i] != p[i])
            return 0;
        i++;
    }
    return 1;
}

static void comp_scan_dir(const char *scan, const char *base, const char *prefix)
{
    int bl = (int)wc_strlen(base);
    for (unsigned long idx = 0; idx < 1024; idx++) {
        struct wc_dirent de;
        if (wc_readdir(scan, idx, &de) < 0)
            break;
        int nl = 0;
        while (nl < WC_NAME_MAX && de.name[nl] != '\0')
            nl++;
        if (nl == 0 || nl >= WC_NAME_MAX)
            continue;
        if ((nl == 1 && de.name[0] == '.') ||
            (nl == 2 && de.name[0] == '.' && de.name[1] == '.'))
            continue;
        if (de.name[0] == '.' && base[0] != '.')
            continue;
        int k = 0;
        while (k < bl && k < nl && de.name[k] == base[k])
            k++;
        if (k != bl)
            continue;
        char m[SH_COMP_LEN];
        int o = 0;
        app_strn(m, &o, sizeof m, prefix);
        for (int j = 0; j < nl; j++)
            app_ch(m, &o, sizeof m, de.name[j]);
        if ((de.flags & WC_ENTRY_DIR) != 0 && (o == 0 || m[o - 1] != '/'))
            app_ch(m, &o, sizeof m, '/');
        m[o] = '\0';
        comp_add(m);
    }
}

static void comp_commands(const char *word)
{
    const char *path = var_get("PATH");
    if (path == 0 || path[0] == '\0')
        path = "/bin:/sbin:/usr/bin:/usr/sbin";
    const char *p = path;
    while (*p != '\0') {
        const char *colon = find_ch(p, ':');
        int dl = colon ? (int)(colon - p) : (int)wc_strlen(p);
        char dir[SH_WORD_MAX];
        int o = 0;
        if (dl == 0) {
            dir[o++] = '.';
        } else {
            for (int k = 0; k < dl && o < SH_WORD_MAX - 2; k++)
                dir[o++] = p[k];
        }
        dir[o] = '\0';
        for (unsigned long idx = 0; idx < 1024; idx++) {
            struct wc_dirent de;
            if (wc_readdir(dl == 0 ? "." : dir, idx, &de) < 0)
                break;
            int nl = 0;
            while (nl < WC_NAME_MAX && de.name[nl] != '\0')
                nl++;
            if (nl == 0 || nl >= WC_NAME_MAX || de.name[0] == '.')
                continue;
            if ((de.flags & WC_ENTRY_DIR) != 0)
                continue;
            if (nl < (int)wc_strlen(word))
                continue;
            char name[WC_NAME_MAX];
            for (int k = 0; k < nl; k++)
                name[k] = de.name[k];
            name[nl] = '\0';
            if (!sh_has_prefix(name, word))
                continue;
            char full[SH_WORD_MAX];
            int fo = 0;
            app_strn(full, &fo, sizeof full, dir);
            if (fo == 0 || full[fo - 1] != '/')
                app_ch(full, &fo, sizeof full, '/');
            app_strn(full, &fo, sizeof full, name);
            full[fo] = '\0';
            if (wc_access(full, WC_X_OK) == 0)
                comp_add(name);
        }
        if (colon == 0)
            break;
        p = colon + 1;
    }
}

static int comp_tilde_dir(const char *s, int len, char *out, int cap)
{
    if (len == 1) {
        sh_home_default(out, cap);
        return 1;
    }
    char user[VAR_NAME];
    int ul = len - 1;
    if (ul <= 0 || ul >= VAR_NAME)
        return 0;
    for (int i = 0; i < ul; i++)
        user[i] = s[i + 1];
    user[ul] = '\0';
    return sh_user_home(user, out, cap);
}

static void comp_path(const char *word)
{
    const char *slash = 0;
    for (const char *q = word; *q != '\0'; q++)
        if (*q == '/')
            slash = q;
    char scan[SH_WORD_MAX];
    char prefix[SH_WORD_MAX];
    const char *base;
    if (slash == 0) {
        scan[0] = '.';
        scan[1] = '\0';
        prefix[0] = '\0';
        base = word;
    } else {
        int dirlen = (int)(slash - word);
        int plen = dirlen + 1;
        for (int i = 0; i < plen; i++)
            prefix[i] = word[i];
        prefix[plen] = '\0';
        base = slash + 1;
        if (dirlen == 0) {
            copy_bounded(scan, sizeof scan, "/");
        } else if (word[0] == '~') {
            if (!comp_tilde_dir(word, dirlen, scan, (int)sizeof scan)) {
                copy_bounded(scan, sizeof scan, ".");
            }
        } else {
            for (int i = 0; i < dirlen; i++)
                scan[i] = word[i];
            scan[dirlen] = '\0';
        }
    }
    comp_scan_dir(scan, base, prefix);
}

static int ed_token_start(const char *line, int cursor, int *qmode)
{
    int ws = 0, quote = 0, esc = 0;
    for (int i = 0; i < cursor; i++) {
        char c = line[i];
        if (esc) { esc = 0; continue; }
        if (quote == '\'') {
            if (c == '\'') quote = 0;
            continue;
        }
        if (quote == '"') {
            if (c == '\\') esc = 1;
            else if (c == '"') quote = 0;
            continue;
        }
        if (c == '\\') { esc = 1; continue; }
        if (c == '\'' || c == '"') { quote = c; continue; }
        if (c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&' ||
            c == '<' || c == '>' || c == '(' || c == ')')
            ws = i + 1;
    }
    *qmode = 0;
    if (ws < cursor) {
        if (line[ws] == '"') *qmode = '"';
        else if (line[ws] == '\'') *qmode = '\'';
    }
    return ws;
}

static void tok_unquote(const char *raw, int n, char *out, int cap)
{
    int o = 0, quote = 0;
    for (int i = 0; i < n; i++) {
        char c = raw[i];
        if (quote == '\'') {
            if (c == '\'') quote = 0;
            else app_ch(out, &o, cap, c);
        } else if (quote == '"') {
            if (c == '\\' && i + 1 < n) app_ch(out, &o, cap, raw[++i]);
            else if (c == '"') quote = 0;
            else app_ch(out, &o, cap, c);
        } else {
            if (c == '\\' && i + 1 < n) app_ch(out, &o, cap, raw[++i]);
            else if (c == '\'' || c == '"') quote = c;
            else app_ch(out, &o, cap, c);
        }
    }
    if (o < cap) out[o] = '\0';
}

static int comp_need_escape(char c)
{
    return c == ' ' || c == '\t' || c == '\\' || c == '\'' || c == '"' ||
           c == ';' || c == '&' || c == '|' || c == '<' || c == '>' ||
           c == '(' || c == ')' || c == '$' || c == '`' || c == '*' ||
           c == '?' || c == '[' || c == ']' || c == '#' || c == '!' ||
           c == '{' || c == '}';
}

static void comp_render(const char *m, int qmode, int closing, char *out, int cap)
{
    int o = 0;
    if (qmode == '"' || qmode == '\'')
        app_ch(out, &o, cap, (char)qmode);
    for (int i = 0; m[i] != '\0'; i++) {
        char c = m[i];
        if (qmode == '"') {
            if (c == '"' || c == '\\' || c == '$' || c == '`')
                app_ch(out, &o, cap, '\\');
            app_ch(out, &o, cap, c);
        } else if (qmode == '\'') {
            if (c == '\'') {
                app_strn(out, &o, cap, "'\\''");
            } else {
                app_ch(out, &o, cap, c);
            }
        } else {
            if (comp_need_escape(c))
                app_ch(out, &o, cap, '\\');
            app_ch(out, &o, cap, c);
        }
    }
    if (closing && qmode != 0)
        app_ch(out, &o, cap, (char)qmode);
    if (o < cap) out[o] = '\0';
}

static void comp_command_before(const char *line, int ws, char *out, int cap)
{
    int seg = 0, quote = 0, esc = 0;
    for (int i = 0; i < ws; i++) {
        char c = line[i];
        if (esc) { esc = 0; continue; }
        if (quote == '\'') { if (c == '\'') quote = 0; continue; }
        if (quote == '"') {
            if (c == '\\') esc = 1;
            else if (c == '"') quote = 0;
            continue;
        }
        if (c == '\\') { esc = 1; continue; }
        if (c == '\'' || c == '"') { quote = c; continue; }
        if (c == ';' || c == '|' || c == '&')
            seg = i + 1;
    }
    int i = seg;
    while (i < ws && (line[i] == ' ' || line[i] == '\t')) i++;
    int e = i;
    while (e < ws && line[e] != ' ' && line[e] != '\t' && line[e] != ';' &&
           line[e] != '|' && line[e] != '&' && line[e] != '<' && line[e] != '>')
        e++;
    char raw[SH_WORD_MAX];
    int rl = e - i;
    if (rl >= (int)sizeof raw) rl = (int)sizeof raw - 1;
    for (int k = 0; k < rl; k++) raw[k] = line[i + k];
    raw[rl] = '\0';
    tok_unquote(raw, rl, out, cap);
}

/* Option tables for the system commands (0.1.917). One string per command,
 * tokens separated by spaces: short and long options live in the same list
 * so `--<Tab>` can list them all and the filter below picks the right kind. */
struct comp_opt_cmd {
    const char *cmd;
    const char *opts;
};

static const struct comp_opt_cmd comp_opt_cmds[] = {
    { "ls", "-a --all -A -l --long -h --human-readable -r --reverse -R --recursive -d --directory -F --classify -t --time -S --size -1" },
    { "cp", "-r -R --recursive -a --archive -f --force -i --interactive -n --no-clobber -u --update -v --verbose -p --preserve" },
    { "mv", "-f --force -i --interactive -n --no-clobber -u --update -v --verbose -t --target-directory" },
    { "rm", "-f --force -i --interactive -I --interactive=once -r -R --recursive -d --dir -v --verbose" },
    { "mkdir", "-p --parents -m --mode -v --verbose" },
    { "rmdir", "-p --parents -v --verbose --ignore-fail-on-non-empty" },
    { "tar", "-c --create -x --extract -t --list -f --file -v --verbose -z --gzip -j --bzip2 -J --xz -C --directory -p --preserve-permissions" },
    { "grep", "-i --ignore-case -v --invert-match -n --line-number -c --count -l --files-with-matches -L --files-without-match -E --extended-regexp -F --fixed-strings -r -R --recursive -q --quiet -h --no-filename -w --word-regexp -x --line-regexp" },
    { "ps", "-a --all -e --everyone -f --full-format -l --long -u --user -x --no-header -T --tree" },
    { "find", "-name -iname -type -maxdepth -mindepth -size -mtime -mmin -user -perm -not -print -delete -exec -empty --help" },
    { "cat", "-n --number -b --number-nonblank -s --squeeze-blank -A --show-all -e --show-ends -t --show-tabs -v --show-nonprinting" },
    { "head", "-n --lines -c --bytes -q --quiet -v --verbose" },
    { "tail", "-n --lines -c --bytes -q --quiet -v --verbose -f --follow" },
    { "wc", "-l --lines -w --words -c --bytes -m --chars -L --max-line-length" },
    { "sort", "-r --reverse -n --numeric-sort -u --unique -f --ignore-case -k --key -t --field-separator -o --output -h --human-numeric-sort" },
    { "uniq", "-c --count -d --repeated -D --all-repeated -u --unique -i --ignore-case -f --skip-fields -s --skip-chars" },
    { "cut", "-b --bytes -c --characters -d --delimiter -f --fields -s --only-delimited --complement" },
    { "tr", "-d --delete -s --squeeze-repeats -c --complement -t --truncate-set1" },
    { "sed", "-n --quiet --silent -e --expression -f --file -i --in-place -E --regexp-extended -r" },
    { "awk", "-F --field-separator -v --assign -f --file" },
    { "chmod", "-R --recursive -v --verbose -f --silent --changes -c --reference" },
    { "chown", "-R --recursive -v --verbose -f --silent --changes -h --no-dereference --reference" },
    { "touch", "-a --atime-only -m --mtime-only -c --no-create -d --date -r --reference -v --verbose" },
    { "ln", "-s --symbolic -f --force -n --no-dereference -v --verbose -r --relative -T --no-target-directory" },
    { "stat", "-c --format -f --file-system -L --dereference -t --terse" },
    { "df", "-h --human-readable -k --kilobytes -i --inodes -T --print-type -P --portability -a --all" },
    { "du", "-h --human-readable -s --summarize -a --all -k --kilobytes -c --total -d --max-depth -x --one-file-system" },
    { "date", "-u --utc -d --date -r --reference -R --rfc-email -I --iso-8601 -s --set" },
    { "sleep", "--help --version" },
    { "kill", "-l --list -s --signal -9 -KILL -15 -TERM -1 -HUP -2 -INT" },
    { "id", "-u --user -g --group -G --groups -n --name -r --real -a --all" },
    { "whoami", "--help --version" },
    { "hostname", "-s --short -f --fqdn -i --ip-address -I --all-ip-addresses -d --domain" },
    { "uname", "-a --all -s --kernel-name -n --nodename -r --kernel-release -v --kernel-version -m --machine -p --processor -o --operating-system" },
    { "env", "-i --ignore-environment -u --unset -C --chdir -S --split-string -v --debug" },
    { "printf", "--help --version" },
    { "test", "-e -f -d -r -w -x -s -L -z -n -h -p -S -b -c -t --help --version" },
    { "echo", "-n -e -E --help --version" },
    { "sh", "-c --command -i --interactive -x --xtrace -e --errexit -u --nounset -v --verbose -n --noexec --help" },
    { "make", "-f --file -C --directory -j --jobs -k --keep-going -n --dry-run -s --silent -B --always-make -i --ignore-errors -t --touch --debug" },
    { "gzip", "-d --decompress -c --stdout -f --force -k --keep -r --recursive -v --verbose -1 -2 -3 -4 -5 -6 -7 -8 -9 --fast --best --list -l -t --test" },
    { "gunzip", "-c --stdout -f --force -k --keep -r --recursive -v --verbose -l --list -t --test" },
    { "zip", "-r --recurse-paths -q --quiet -v --verbose -d --delete -j --junk-paths -u --update -f --freshen -m --move -0 --store -9 --compress" },
    { "unzip", "-l --list -o --overwrite -n --never-overwrite -q --quiet -v --verbose -d --directory -t --test -p --pipe" },
    { "ping", "-c --count -i --interval -s --size -t --ttl -q --quiet -W --timeout -n --numeric" },
    { "curl", "-s --silent -S --show-error -f --fail -L --location -o --output -O --remote-name -H --header -d --data -X --request -u --user -I --head -v --verbose -k --insecure" },
    { "wget", "-q --quiet -O --output-document -P --directory-prefix -c --continue -T --timeout -S --server-response --no-check-certificate" },
    { "netstat", "-a --all -n --numeric -t --tcp -u --udp -l --listening -p --program -r --route -s --statistics" },
    { "ss", "-a --all -n --numeric -t --tcp -u --udp -l --listening -p --processes -s --summary -4 -6" },
    { "useradd", "-m --create-home -d --home-dir -s --shell -u --uid -g --gid -G --groups -c --comment -r --system -p --password" },
    { "userdel", "-r --remove -f --force" },
    { "usermod", "-d --home -s --shell -u --uid -g --gid -G --groups -l --login -c --comment -L --lock -U --unlock" },
    { "passwd", "-d --delete -l --lock -u --unlock -e --expire -S --status" },
    { 0, 0 }
};

static int comp_option_sep(char c)
{
    return c == ' ' || c == '\t' || c == ';' || c == '|' || c == '&' ||
           c == '<' || c == '>' || c == '(' || c == ')';
}

/* True when the exact option is already another word of the command line.
 * The word being completed (starting at ws) is skipped. */
static int comp_option_used(const char *line, int ws, const char *opt)
{
    int n = (int)wc_strlen(line);
    int i = 0;
    while (i < n) {
        while (i < n && comp_option_sep(line[i])) i++;
        if (i >= n) break;
        int st = i, quote = 0, esc = 0;
        while (i < n) {
            char c = line[i];
            if (esc) { esc = 0; i++; continue; }
            if (quote == '\'') { if (c == '\'') quote = 0; i++; continue; }
            if (quote == '"') {
                if (c == '\\') esc = 1;
                else if (c == '"') quote = 0;
                i++;
                continue;
            }
            if (c == '\\') { esc = 1; i++; continue; }
            if (c == '\'' || c == '"') { quote = c; i++; continue; }
            if (comp_option_sep(c)) break;
            i++;
        }
        if (st == ws)
            continue;
        char val[SH_COMP_LEN];
        tok_unquote(line + st, i - st, val, (int)sizeof val);
        if (wc_streq(val, opt))
            return 1;
    }
    return 0;
}

/* Returns 0 when cmd has a table, -1 when the command has no known options. */
static int comp_options(const char *cmd, const char *word, const char *line, int ws)
{
    const struct comp_opt_cmd *ent = 0;
    for (int i = 0; comp_opt_cmds[i].cmd != 0; i++) {
        if (wc_streq(comp_opt_cmds[i].cmd, cmd)) {
            ent = &comp_opt_cmds[i];
            break;
        }
    }
    if (ent == 0)
        return -1;
    int all = wc_streq(word, "--");
    int want_long = word[0] == '-' && word[1] == '-';
    int want_short = word[0] == '-' && !want_long;
    const char *p = ent->opts;
    while (*p != '\0') {
        while (*p == ' ') p++;
        if (*p == '\0') break;
        const char *st = p;
        while (*p != '\0' && *p != ' ') p++;
        int ol = (int)(p - st);
        if (ol <= 0 || ol >= SH_COMP_LEN)
            continue;
        char opt[SH_COMP_LEN];
        for (int k = 0; k < ol; k++)
            opt[k] = st[k];
        opt[ol] = '\0';
        int is_long = opt[0] == '-' && opt[1] == '-';
        int match;
        if (all)
            match = 1;
        else if (want_long)
            match = is_long && sh_has_prefix(opt, word);
        else if (want_short)
            match = !is_long && sh_has_prefix(opt, word);
        else
            match = sh_has_prefix(opt, word);
        if (match && !comp_option_used(line, ws, opt))
            comp_add(opt);
    }
    return 0;
}

static void comp_replace_at(char *line, int *plen, int *pcursor, int ws,
                            const char *rep, int add_space)
{
    int len = *plen, cursor = *pcursor;
    char nbuf[SH_LINE_MAX];
    int o = 0;
    for (int i = 0; i < ws && o < SH_LINE_MAX - 2; i++)
        nbuf[o++] = line[i];
    for (int i = 0; rep[i] != '\0' && o < SH_LINE_MAX - 2; i++)
        nbuf[o++] = rep[i];
    int newcur = o;
    if (add_space && o < SH_LINE_MAX - 2)
        nbuf[o++] = ' ';
    for (int i = cursor; i < len && o < SH_LINE_MAX - 1; i++)
        nbuf[o++] = line[i];
    nbuf[o] = '\0';
    for (int i = 0; i < o; i++)
        line[i] = nbuf[i];
    line[o] = '\0';
    *plen = o;
    *pcursor = add_space ? newcur + 1 : newcur;
    ed_redraw(line, o, *pcursor, len, cursor);
}

static void comp_show_list(const char *line, int len, int cursor)
{
    out_str(STDOUT_FILENO, "\n");
    int col = 0;
    for (int i = 0; i < cmn; i++) {
        int ml = (int)wc_strlen(cm[i]);
        if (col > 0 && col + 2 + ml > 78) {
            out_str(STDOUT_FILENO, "\n");
            col = 0;
        } else if (col > 0) {
            out_str(STDOUT_FILENO, "  ");
            col += 2;
        }
        out_str(STDOUT_FILENO, cm[i]);
        col += ml;
    }
    out_str(STDOUT_FILENO, "\n$ ");
    if (len > 0)
        wc_write(STDOUT_FILENO, line, len);
    ed_move_left(len - cursor);
}

static int sh_comp_tab(char *line, int *plen, int *pcursor)
{
    int len = *plen;
    int cursor = *pcursor;
    int qmode = 0;
    int ws = ed_token_start(line, cursor, &qmode);
    char raw[SH_WORD_MAX];
    int rl = cursor - ws;
    if (rl >= (int)sizeof raw) rl = (int)sizeof raw - 1;
    for (int i = 0; i < rl; i++) raw[i] = line[ws + i];
    raw[rl] = '\0';
    char word[SH_WORD_MAX];
    tok_unquote(raw, rl, word, (int)sizeof word);
    int wl = (int)wc_strlen(word);
    int k = ws;
    while (k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\t'))
        k--;
    int cmdpos = (k == 0) || line[k - 1] == ';' || line[k - 1] == '|' ||
                 line[k - 1] == '&' || line[k - 1] == '(';
    cmn = 0;
    int options_mode = 0;
    if (!cmdpos && word[0] == '-') {
        char cmd[SH_WORD_MAX];
        comp_command_before(line, ws, cmd, (int)sizeof cmd);
        int orc = comp_options(cmd, word, line, ws);
        if (orc < 0) {
            tab_armed = 0;
            out_str(STDOUT_FILENO, "\nsh: ");
            out_str(STDOUT_FILENO, cmd[0] != '\0' ? cmd : "?");
            out_str(STDOUT_FILENO, ": no known options\n$ ");
            if (len > 0)
                wc_write(STDOUT_FILENO, line, len);
            ed_move_left(len - cursor);
            return len;
        }
        options_mode = 1;
    }
    if (!options_mode) {
        if (cmdpos && find_ch(word, '/') == 0)
            comp_commands(word);
        else
            comp_path(word);
    }
    if (cmn == 0) {
        tab_armed = 0;
        return len;
    }
    comp_sort();
    if (cmn == 1) {
        if (options_mode && wc_streq(cm[0], word)) {
            tab_armed = 0;
            return len;
        }
        int sl = (int)wc_strlen(cm[0]);
        int add_space = sl == 0 || cm[0][sl - 1] != '/';
        char rep[SH_COMP_LEN * 2];
        comp_render(cm[0], qmode, 1, rep, (int)sizeof rep);
        comp_replace_at(line, plen, pcursor, ws, rep, add_space);
        tab_armed = 0;
        return *plen;
    }
    int lcp = (int)wc_strlen(cm[0]);
    for (int i = 1; i < cmn; i++) {
        int j = 0;
        while (j < lcp && cm[0][j] != '\0' && cm[0][j] == cm[i][j])
            j++;
        lcp = j;
    }
    if (lcp > wl) {
        char pre[SH_COMP_LEN];
        for (int i = 0; i < lcp; i++)
            pre[i] = cm[0][i];
        pre[lcp] = '\0';
        char rep[SH_COMP_LEN * 2];
        comp_render(pre, qmode, 0, rep, (int)sizeof rep);
        comp_replace_at(line, plen, pcursor, ws, rep, 0);
        tab_armed = 1;
        tab_sig_cursor = *pcursor;
        copy_bounded(tab_sig, sizeof tab_sig, line);
        return *plen;
    }
    if (options_mode ||
        (tab_armed && tab_sig_cursor == cursor && wc_streq(tab_sig, line))) {
        comp_show_list(line, len, cursor);
        tab_armed = 0;
        return len;
    }
    tab_armed = 1;
    tab_sig_cursor = cursor;
    copy_bounded(tab_sig, sizeof tab_sig, line);
    return len;
}

static int builtin_history(int argc, char **argv)
{
    if (argc > 1 && wc_streq(argv[1], "-c")) {
        sh_hist_n = 0;
        sh_hist_save_all();
        return 0;
    }
    for (int i = 0; i < sh_hist_n; i++) {
        char n[16];
        int o = 0;
        app_num(n, &o, (int)sizeof n, i + 1);
        n[o] = '\0';
        int pad = 5 - o;
        for (int p = 0; p < pad; p++)
            out_str(STDOUT_FILENO, " ");
        out_str(STDOUT_FILENO, n);
        out_str(STDOUT_FILENO, "  ");
        out_str(STDOUT_FILENO, sh_hist[i]);
        out_str(STDOUT_FILENO, "\n");
    }
    return 0;
}

static void interactive_loop(void)
{
    interactive_shell = 1;
    shell_pgid = wc_getpid();
    (void)wc_setpgid(0, shell_pgid);
    (void)wc_tcsetpgrp(0, shell_pgid);
    sh_hist_load();
    static char line[SH_LINE_MAX];
    static char acc[SH_SCRIPT_MAX];
    int alen = 0;
    for (;;) {
        reap_jobs();
        out_str(STDOUT_FILENO, "$ ");
        int len = 0;
        int cursor = 0;
        int eof = 0;
        int hidx = -1;
        static char hsave[SH_LINE_MAX];
        tab_armed = 0;
        for (;;) {
            char ch;
            long r = wc_read(STDIN_FILENO, &ch, 1);
            if (r <= 0) {
                eof = 1;
                break;
            }
            if (ch == '\r' || ch == '\n') {
                out_str(STDOUT_FILENO, "\n");
                break;
            }
            if (ch == '\t') {
                line[len] = '\0';
                (void)sh_comp_tab(line, &len, &cursor);
                line[len] = '\0';
                continue;
            }
            if (ch == 18) {
                line[len] = '\0';
                int sr = sh_hist_search(line, &len, &cursor);
                line[len] = '\0';
                tab_armed = 0;
                if (sr == 1) {
                    out_str(STDOUT_FILENO, "\n");
                    break;
                }
                continue;
            }
            if (ch == 27) {
                char a;
                if (wc_read(STDIN_FILENO, &a, 1) <= 0)
                    continue;
                if (a != '[' && a != 'O')
                    continue;
                char seq[8];
                int sn = 0;
                while (sn < 7) {
                    char c2;
                    if (wc_read(STDIN_FILENO, &c2, 1) <= 0)
                        break;
                    seq[sn++] = c2;
                    if ((c2 >= 'A' && c2 <= 'Z') || (c2 >= 'a' && c2 <= 'z') ||
                        c2 == '~')
                        break;
                }
                seq[sn] = '\0';
                tab_armed = 0;
                if (wc_streq(seq, "A") || wc_streq(seq, "B")) {
                    int old_len = len, old_cur = cursor;
                    if (wc_streq(seq, "A")) {
                        if (sh_hist_n <= 0)
                            continue;
                        if (hidx == -1) {
                            for (int k = 0; k < len; k++)
                                hsave[k] = line[k];
                            hsave[len] = '\0';
                            hidx = sh_hist_n - 1;
                        } else if (hidx > 0) {
                            hidx--;
                        } else {
                            continue;
                        }
                        copy_bounded(line, SH_LINE_MAX, sh_hist[hidx]);
                    } else {
                        if (hidx < 0)
                            continue;
                        if (hidx + 1 < sh_hist_n) {
                            hidx++;
                            copy_bounded(line, SH_LINE_MAX, sh_hist[hidx]);
                        } else {
                            hidx = -1;
                            copy_bounded(line, SH_LINE_MAX, hsave);
                        }
                    }
                    len = (int)wc_strlen(line);
                    cursor = len;
                    ed_redraw(line, len, cursor, old_len, old_cur);
                    continue;
                }
                if (wc_streq(seq, "D")) {
                    if (cursor > 0) {
                        cursor--;
                        out_str(STDOUT_FILENO, "\b");
                    }
                } else if (wc_streq(seq, "C")) {
                    if (cursor < len) {
                        wc_write(STDOUT_FILENO, &line[cursor], 1);
                        cursor++;
                    }
                } else if (wc_streq(seq, "H") || wc_streq(seq, "1~") ||
                           wc_streq(seq, "7~")) {
                    ed_move_left(cursor);
                    cursor = 0;
                } else if (wc_streq(seq, "F") || wc_streq(seq, "4~") ||
                           wc_streq(seq, "8~")) {
                    if (cursor < len) {
                        wc_write(STDOUT_FILENO, &line[cursor], len - cursor);
                        cursor = len;
                    }
                } else if (wc_streq(seq, "3~")) {
                    if (cursor < len) {
                        int old_len = len, old_cur = cursor;
                        for (int k = cursor; k < len - 1; k++)
                            line[k] = line[k + 1];
                        len--;
                        line[len] = '\0';
                        ed_redraw(line, len, cursor, old_len, old_cur);
                    }
                }
                continue;
            }
            if (ch == 1) {
                ed_move_left(cursor);
                cursor = 0;
                tab_armed = 0;
                continue;
            }
            if (ch == 5) {
                if (cursor < len) {
                    wc_write(STDOUT_FILENO, &line[cursor], len - cursor);
                    cursor = len;
                }
                tab_armed = 0;
                continue;
            }
            if (ch == 11) {
                tab_armed = 0;
                if (cursor < len) {
                    int old_len = len, old_cur = cursor;
                    len = cursor;
                    line[len] = '\0';
                    ed_redraw(line, len, cursor, old_len, old_cur);
                }
                continue;
            }
            if (ch == 21) {
                tab_armed = 0;
                if (cursor > 0) {
                    int old_len = len, old_cur = cursor;
                    int rest = len - cursor;
                    for (int k = 0; k < rest; k++)
                        line[k] = line[cursor + k];
                    len = rest;
                    cursor = 0;
                    line[len] = '\0';
                    ed_redraw(line, len, cursor, old_len, old_cur);
                }
                continue;
            }
            if (ch == 4) {
                tab_armed = 0;
                if (cursor < len) {
                    int old_len = len, old_cur = cursor;
                    for (int k = cursor; k < len - 1; k++)
                        line[k] = line[k + 1];
                    len--;
                    line[len] = '\0';
                    ed_redraw(line, len, cursor, old_len, old_cur);
                }
                continue;
            }
            if (ch == '\b' || ch == 127) {
                tab_armed = 0;
                if (cursor > 0) {
                    int old_len = len, old_cur = cursor;
                    for (int k = cursor - 1; k < len - 1; k++)
                        line[k] = line[k + 1];
                    len--;
                    cursor--;
                    line[len] = '\0';
                    ed_redraw(line, len, cursor, old_len, old_cur);
                }
                continue;
            }
            if (ch >= 32 && len + 1 < (int)sizeof line) {
                tab_armed = 0;
                int old_len = len, old_cur = cursor;
                for (int k = len; k > cursor; k--)
                    line[k] = line[k - 1];
                line[cursor] = ch;
                len++;
                cursor++;
                line[len] = '\0';
                ed_redraw(line, len, cursor, old_len, old_cur);
            }
        }
        line[len] = '\0';
        if (eof && len == 0)
            break;
        if (len == 0)
            continue;
        {
            char expanded[SH_LINE_MAX];
            char ev[128];
            if (sh_hist_expand(line, expanded, (int)sizeof expanded, ev, (int)sizeof ev) != 0) {
                err2("sh: ", ev, ": event not found");
                last_status = 1;
                continue;
            }
            copy_bounded(line, sizeof line, expanded);
            len = (int)wc_strlen(line);
            if (len == 0)
                continue;
            sh_hist_add(line);
            sh_hist_save_all();
        }
        /* line continuation with trailing backslash */
        while (len > 0 && line[len - 1] == '\\' && alen + len < (int)sizeof acc) {
            for (int k = 0; k < len - 1; k++)
                acc[alen++] = line[k];
            len = 0;
            long r = wc_read(STDIN_FILENO, &line[0], 1);
            while (r > 0 && (line[0] == '\n' || line[0] == '\r'))
                r = wc_read(STDIN_FILENO, &line[0], 1);
            out_str(STDOUT_FILENO, "> ");
            while (r > 0 && line[len] != '\n' && line[len] != '\r' &&
                   len + 1 < (int)sizeof line) {
                len++;
                r = wc_read(STDIN_FILENO, &line[len], 1);
            }
            line[len] = '\0';
        }
        for (int k = 0; k < len && alen + 1 < (int)sizeof acc; k++)
            acc[alen++] = line[k];
        acc[alen++] = '\n';
        acc[alen] = '\0';
        shell_exit_flag = 0;
        {
            int hd_base = hd_count;
            static char icmd[SH_SCRIPT_MAX + 1];
            if (hd_interactive_prepare(acc, icmd, (int)sizeof icmd) == 0) {
                (void)run_script_text(icmd);
            } else {
                err_str("sh: unterminated here-document\n");
                last_status = 2;
            }
            for (int h = hd_base; h < hd_count; h++) {
                wc_unlink(hd_path[h]);
                wc_unlink(hd_exp_path[h]);
            }
            hd_count = hd_base;
        }
        check_pending_signal();
        alen = 0;
        if (shell_exit_flag)
            break;
    }
    shell_finish(shell_exit_flag ? shell_exit_code : last_status);
}

void _start(int argc, char **argv)
{
    shell_pid = wc_getpid();
    char **envp = argv + argc + 1;
    if (argc > 0 && argv[0] != 0)
        shell_name = argv[0];
    var_init(envp);
    ensure_default("PATH", "/bin:/sbin:/usr/bin:/usr/sbin");
    ensure_default("HOME", "/home/user");
    ensure_default("USER", "user");
    ensure_default("SHELL", "/bin/sh");
    ensure_default("TERM", "windclone");
    ensure_default("IFS", " \t\n");
    char cwd[128];
    if (wc_getcwd(cwd, sizeof cwd) == 0) {
        var_set("PWD", cwd, 1);
        ensure_default("OLDPWD", cwd);
    }

    if (argc >= 2 && wc_streq(argv[1], "-c")) {
        if (argc < 3) {
            err_str("sh: -c requires a command string\n");
            wc_exit(2);
        }
        npos = 0;
        for (int i = 4; i < argc && npos < SH_MAX_POS; i++)
            copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
        if (argc >= 4)
            shell_name = argv[3];
        int code = run_script_text(argv[2]);
        if (return_flag) {
            return_flag = 0;
            code = return_code;
        }
        if (shell_exit_flag)
            code = shell_exit_code;
        shell_finish(code & 0xFF);
    }

    if (argc >= 2) {
        npos = 0;
        for (int i = 2; i < argc && npos < SH_MAX_POS; i++)
            copy_bounded(pos_params[npos++], SH_PARAM_MAX, argv[i]);
        long n = read_file_into(argv[1], filebuf, SH_SCRIPT_MAX);
        if (n < 0) {
            err2("sh: ", argv[1], ": cannot open");
            wc_exit(127);
        }
        int code = run_script_text(filebuf);
        if (return_flag) {
            return_flag = 0;
            code = return_code;
        }
        if (shell_exit_flag)
            code = shell_exit_code;
        shell_finish(code & 0xFF);
    }

    shell_pgid = wc_getpid();
    if (wc_stdin_piped()) {
        run_stdin_all();
        shell_finish(shell_exit_flag ? shell_exit_code : last_status);
    }

    load_profile();
    interactive_loop();
}
