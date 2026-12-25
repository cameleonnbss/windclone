/* WindClone — /bin/sh: a small POSIX-style shell in freestanding C.
 *
 * Language subset:
 *   NAME=value, $NAME, ${NAME}, $?, $$, $0
 *   quoting '...' "..." and backslash
 *   > >> < redirections, 2> 2>> 2>&1
 *   | pipes, && and || lists, ; and newline separators
 *   * and ? pathname globbing from readdir()
 *   builtins: cd, pwd, export, echo, exit, unset, umask, jobs, fg, bg,
 *             true, false
 *   job control: cmd &, jobs, fg, bg, process groups and Ctrl+C
 *
 * Modes: sh -c "script", sh script, or interactive / stdin script.
 * No malloc, no libc: fixed static pools sized for shell command lines.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define SH_LINE_MAX     8192
#define SH_TOK_MAX      192
#define SH_WORD_MAX     192
#define SH_ARGS_MAX     32
#define SH_WORDS_POOL   64
#define SH_MAX_STAGES   8

#define VAR_MAX         64
#define VAR_NAME        24
#define VAR_VALUE       180
#define ENV_LINE_MAX    131

enum {
    T_WORD = 1, T_PIPE, T_AND, T_OR, T_SEMI, T_BG,
    T_GT, T_GTGT, T_LT, T_2GT, T_2GTGT, T_2GTA1,
};

struct sh_token {
    int type;
    char raw[SH_WORD_MAX];
};

struct sh_var {
    int used;
    int exported;
    char name[VAR_NAME];
    char val[VAR_VALUE];
};

struct stage_cmd {
    int argc;
    char *argv[SH_ARGS_MAX];
    const char *redir_in;
    const char *redir_out;
    const char *redir_err;
    int append_out;
    int append_err;
    int err_to_out;
    char assign_names[8][VAR_NAME];
    int assign_count;
};

static struct sh_token toks[SH_TOK_MAX];
static int ntok;
static char wordpool[SH_WORDS_POOL][SH_WORD_MAX];
static int wordpool_used;
static struct sh_var vars[VAR_MAX];
static char env_store[VAR_MAX][ENV_LINE_MAX + 2];
static char *env_ptrs[VAR_MAX + 1];
static char filebuf[SH_LINE_MAX + 1];

static int last_status;
static int shell_exit_flag;
static int shell_exit_code;
static int in_child_process;
static const char *shell_name = "sh";
static int interactive_shell;
static long shell_pgid;
static long last_bg_pid;

#define SH_JOB_MAX 8
struct sh_job {
    int used;
    int pgid;
    int pids[SH_MAX_STAGES];
    int npids;
    int reaped;
    int done;
    int last_code;
    char cmd[80];
};
static struct sh_job jobs[SH_JOB_MAX];
static int status_from_code(int code);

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

static const char *last_ch(const char *s, char c)
{
    const char *last = 0;
    while (*s != '\0') {
        if (*s == c)
            last = s;
        s++;
    }
    return last;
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
    while (*s != '\0')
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
    for (int n = 0; n < VAR_MAX && envp[n] != 0; n++) {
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

/* Build envp[] from exported variables. The kernel copies each string into a
 * 138-byte slot, so long lines are clipped to ENV_LINE_MAX. */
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

/* --- lexer ------------------------------------------------------------ */

static void emit_token(int type, const char *s, int len)
{
    if (ntok >= SH_TOK_MAX)
        return;
    toks[ntok].type = type;
    if (s == 0) {
        toks[ntok].raw[0] = '\0';
    } else {
        int k = 0;
        while (k < len && k + 1 < SH_WORD_MAX) {
            toks[ntok].raw[k] = s[k];
            k++;
        }
        toks[ntok].raw[k] = '\0';
    }
    ntok++;
}

static void lex_script(const char *s)
{
    ntok = 0;
    int i = 0;
    while (s[i] != '\0') {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\n' || c == ';') {
            emit_token(T_SEMI, 0, 0);
            i++;
            continue;
        }
        if (c == '#') {
            while (s[i] != '\0' && s[i] != '\n')
                i++;
            continue;
        }
        if (c == '&' && s[i + 1] == '&') {
            emit_token(T_AND, 0, 0);
            i += 2;
            continue;
        }
        if (c == '|' && s[i + 1] == '|') {
            emit_token(T_OR, 0, 0);
            i += 2;
            continue;
        }
        if (c == '|') {
            emit_token(T_PIPE, 0, 0);
            i++;
            continue;
        }
        if (c == '>') {
            if (s[i + 1] == '>') { emit_token(T_GTGT, 0, 0); i += 2; }
            else { emit_token(T_GT, 0, 0); i++; }
            continue;
        }
        if (c == '<') {
            emit_token(T_LT, 0, 0);
            i++;
            continue;
        }
        if (c == '2' && s[i + 1] == '>') {
            if (s[i + 2] == '>' && s[i + 3] == '&' && s[i + 4] == '1') {
                emit_token(T_2GTGT, 0, 0); i += 5; continue;
            }
            if (s[i + 2] == '>') { emit_token(T_2GTGT, 0, 0); i += 3; continue; }
            if (s[i + 2] == '&' && s[i + 3] == '1') { emit_token(T_2GTA1, 0, 0); i += 4; continue; }
            emit_token(T_2GT, 0, 0); i += 2; continue;
        }
        if (c == '&') {
            emit_token(T_BG, 0, 0);
            i++;
            continue;
        }

        char raw[SH_WORD_MAX];
        int o = 0;
        char quote = 0;
        while (s[i] != '\0') {
            char ch = s[i];
            if (quote != 0) {
                if (o + 1 >= SH_WORD_MAX) { i++; continue; }
                raw[o++] = ch;
                i++;
                if (ch == quote)
                    quote = 0;
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
                ch == ';' || ch == '&' || ch == '|' || ch == '<' || ch == '>')
                break;
            if (ch == '\'' || ch == '"') {
                quote = ch;
                if (o + 1 < SH_WORD_MAX) raw[o++] = ch;
                i++;
                continue;
            }
            if (ch == '\\' && s[i + 1] != '\0') {
                if (o + 2 < SH_WORD_MAX) { raw[o++] = ch; raw[o++] = s[i + 1]; }
                i += 2;
                continue;
            }
            if (o + 1 >= SH_WORD_MAX) { i++; continue; }
            raw[o++] = ch;
            i++;
        }
        raw[o] = '\0';
        if (o > 0)
            emit_token(T_WORD, raw, o);
    }
}

/* --- expansion -------------------------------------------------------- */

static void expand_dollar(const char *raw, int *ip, char *out, int *o, int cap)
{
    int j = *ip + 1;
    if (raw[j] == '\0') {
        app_ch(out, o, cap, '$');
        *ip = j;
        return;
    }
    if (raw[j] == '{') {
        j++;
        char nm[VAR_NAME];
        int k = 0;
        while (raw[j] != '\0' && raw[j] != '}') {
            if (k + 1 < VAR_NAME) nm[k++] = raw[j];
            j++;
        }
        nm[k] = '\0';
        if (raw[j] == '}') j++;
        const char *v = k > 0 ? var_get(nm) : 0;
        if (v) app_strn(out, o, cap, v);
        *ip = j;
        return;
    }
    if (raw[j] == '?') {
        app_num(out, o, cap, last_status);
        *ip = j + 1;
        return;
    }
    if (raw[j] == '$') {
        app_num(out, o, cap, wc_getpid());
        *ip = j + 1;
        return;
    }
    if (raw[j] == '!') {
        app_num(out, o, cap, last_bg_pid);
        *ip = j + 1;
        return;
    }
    if (raw[j] == '0') {
        app_strn(out, o, cap, shell_name);
        *ip = j + 1;
        return;
    }
    if (raw[j] == '#') {
        app_num(out, o, cap, 0);
        *ip = j + 1;
        return;
    }
    if (!sh_isname_start((unsigned char)raw[j])) {
        app_ch(out, o, cap, '$');
        *ip = j;
        return;
    }
    char nm[VAR_NAME];
    int k = 0;
    while (sh_isname((unsigned char)raw[j])) {
        if (k + 1 < VAR_NAME) nm[k++] = raw[j];
        j++;
    }
    nm[k] = '\0';
    const char *v = var_get(nm);
    if (v) app_strn(out, o, cap, v);
    *ip = j;
}

static void expand_word(const char *raw, char *out, int cap, int *has_glob)
{
    int i = 0, o = 0;
    *has_glob = 0;
    while (raw[i] != '\0') {
        char c = raw[i];
        if (c == '\'') {
            i++;
            while (raw[i] != '\0' && raw[i] != '\'')
                app_ch(out, &o, cap, raw[i++]);
            if (raw[i] == '\'') i++;
            continue;
        }
        if (c == '"') {
            i++;
            while (raw[i] != '\0' && raw[i] != '"') {
                if (raw[i] == '\\' && raw[i + 1] != '\0' &&
                    (raw[i + 1] == '"' || raw[i + 1] == '\\' ||
                     raw[i + 1] == '$' || raw[i + 1] == '`')) {
                    i++;
                    app_ch(out, &o, cap, raw[i++]);
                } else if (raw[i] == '$') {
                    expand_dollar(raw, &i, out, &o, cap);
                } else {
                    app_ch(out, &o, cap, raw[i++]);
                }
            }
            if (raw[i] == '"') i++;
            continue;
        }
        if (c == '\\') {
            i++;
            if (raw[i] != '\0')
                app_ch(out, &o, cap, raw[i++]);
            continue;
        }
        if (c == '$') {
            expand_dollar(raw, &i, out, &o, cap);
            continue;
        }
        if (c == '*' || c == '?')
            *has_glob = 1;
        app_ch(out, &o, cap, c);
        i++;
    }
    out[o] = '\0';
}

/* --- globbing --------------------------------------------------------- */

static int wild_match(const char *pat, const char *str)
{
    while (*pat != '\0') {
        if (*pat == '*') {
            while (*pat == '*') pat++;
            if (*pat == '\0') return 1;
            for (const char *s = str; ; s++) {
                if (wild_match(pat, s)) return 1;
                if (*s == '\0') break;
            }
            return 0;
        }
        if (*pat == '?' || *pat == *str) {
            if (*str == '\0') return 0;
            pat++;
            str++;
        } else {
            return 0;
        }
    }
    return *str == '\0';
}

static int add_word(const char *s)
{
    if (wordpool_used >= SH_WORDS_POOL)
        return -1;
    copy_bounded(wordpool[wordpool_used], SH_WORD_MAX, s);
    return wordpool_used++;
}

static int cmd_add_arg(struct stage_cmd *c, const char *s)
{
    if (c->argc >= SH_ARGS_MAX)
        return -1;
    int idx = add_word(s);
    if (idx < 0)
        return -1;
    c->argv[c->argc++] = wordpool[idx];
    return 0;
}

static void cmd_add_glob(struct stage_cmd *c, const char *pat)
{
    const char *slash = last_ch(pat, '/');
    char dir[SH_WORD_MAX];
    const char *filepat;
    int had_slash = slash != 0;
    if (had_slash) {
        int dl = (int)(slash - pat);
        if (dl == 0) {
            copy_bounded(dir, sizeof dir, "/");
        } else {
            if (dl >= SH_WORD_MAX) dl = SH_WORD_MAX - 1;
            for (int i = 0; i < dl; i++) dir[i] = pat[i];
            dir[dl] = '\0';
        }
        filepat = slash + 1;
    } else {
        copy_bounded(dir, sizeof dir, ".");
        filepat = pat;
    }
    if (filepat[0] == '\0') {
        cmd_add_arg(c, pat);
        return;
    }

    int matches = 0;
    for (unsigned long idx = 0; ; idx++) {
        struct wc_dirent de;
        if (wc_readdir(dir, idx, &de) < 0)
            break;
        if (de.name[0] == '.' && filepat[0] != '.')
            continue;
        if (!wild_match(filepat, de.name))
            continue;
        char full[SH_WORD_MAX];
        int o = 0;
        if (had_slash) {
            int dl = (int)(slash - pat);
            if (dl == 0) {
                app_ch(full, &o, sizeof full, '/');
            } else {
                for (int k = 0; k < dl; k++)
                    app_ch(full, &o, sizeof full, pat[k]);
                app_ch(full, &o, sizeof full, '/');
            }
        }
        app_strn(full, &o, sizeof full, de.name);
        full[o] = '\0';
        if (cmd_add_arg(c, full) < 0)
            break;
        matches++;
    }
    if (matches == 0)
        cmd_add_arg(c, pat);
}

/* --- stage parsing ---------------------------------------------------- */

static int split_assignment(const char *s, char *name, int ncap, const char **val_out)
{
    const char *eq = find_ch(s, '=');
    if (eq == 0 || eq == s)
        return 0;
    if (!sh_isname_start((unsigned char)s[0]))
        return 0;
    for (const char *p = s; p < eq; p++)
        if (!sh_isname((unsigned char)*p))
            return 0;
    unsigned long len = (unsigned long)(eq - s);
    if (len >= (unsigned long)ncap)
        return 0;
    for (unsigned long k = 0; k < len; k++)
        name[k] = s[k];
    name[len] = '\0';
    *val_out = eq + 1;
    return 1;
}

static int parse_redir_target(struct stage_cmd *c, int ti, char *out, int cap)
{
    (void)c;
    if (ti >= ntok || toks[ti].type != T_WORD) {
        err_str("sh: syntax error: missing redirection target\n");
        return -1;
    }
    int glob = 0;
    expand_word(toks[ti].raw, out, cap, &glob);
    (void)glob;
    return 0;
}

static int parse_stage(int ts, int te, struct stage_cmd *c)
{
    c->argc = 0;
    c->redir_in = 0;
    c->redir_out = 0;
    c->redir_err = 0;
    c->append_out = 0;
    c->append_err = 0;
    c->err_to_out = 0;
    c->assign_count = 0;
    wordpool_used = 0;

    for (int i = ts; i < te; i++) {
        int tp = toks[i].type;
        if (tp == T_WORD) {
            char exp[SH_WORD_MAX];
            int glob = 0;
            expand_word(toks[i].raw, exp, sizeof exp, &glob);
            if (c->argc == 0) {
                char nm[VAR_NAME];
                const char *val = 0;
                if (split_assignment(exp, nm, VAR_NAME, &val)) {
                    var_set(nm, val, 0);
                    if (c->assign_count < 8) {
                        copy_bounded(c->assign_names[c->assign_count], VAR_NAME, nm);
                        c->assign_count++;
                    }
                    continue;
                }
            }
            if (glob && (find_ch(exp, '*') || find_ch(exp, '?')))
                cmd_add_glob(c, exp);
            else if (cmd_add_arg(c, exp) < 0)
                return -1;
            continue;
        }
        if (tp == T_GT || tp == T_GTGT) {
            char target[SH_WORD_MAX];
            if (i + 1 >= te || parse_redir_target(c, i + 1, target, sizeof target) < 0)
                return -1;
            int idx = add_word(target);
            if (idx < 0) return -1;
            c->redir_out = wordpool[idx];
            c->append_out = (tp == T_GTGT);
            i++;
            continue;
        }
        if (tp == T_2GT || tp == T_2GTGT) {
            char target[SH_WORD_MAX];
            if (i + 1 >= te || parse_redir_target(c, i + 1, target, sizeof target) < 0)
                return -1;
            int idx = add_word(target);
            if (idx < 0) return -1;
            c->redir_err = wordpool[idx];
            c->append_err = (tp == T_2GTGT);
            i++;
            continue;
        }
        if (tp == T_2GTA1) {
            c->err_to_out = 1;
            continue;
        }
        if (tp == T_LT) {
            char target[SH_WORD_MAX];
            if (i + 1 >= te || parse_redir_target(c, i + 1, target, sizeof target) < 0)
                return -1;
            int idx = add_word(target);
            if (idx < 0) return -1;
            c->redir_in = wordpool[idx];
            i++;
            continue;
        }
    }

    if (c->argc > 0)
        for (int k = 0; k < c->assign_count; k++)
            var_export(c->assign_names[k]);
    return 0;
}

/* --- redirections ----------------------------------------------------- */

static long open_out(const char *path, int append)
{
    long flags = WC_O_WRONLY | WC_O_CREAT | (append ? WC_O_APPEND : WC_O_TRUNC);
    return wc_open_flags(path, flags);
}

static int apply_redirs(const struct stage_cmd *c)
{
    if (c->redir_in != 0) {
        long fd = wc_open(c->redir_in);
        if (fd < 0) {
            err2("sh: ", c->redir_in, ": cannot open");
            return -1;
        }
        if (fd != STDIN_FILENO) {
            wc_dup2(fd, STDIN_FILENO);
            wc_close(fd);
        }
    }
    if (c->redir_out != 0) {
        long fd = open_out(c->redir_out, c->append_out);
        if (fd < 0) {
            err2("sh: ", c->redir_out, ": cannot write");
            return -1;
        }
        if (fd != STDOUT_FILENO) {
            wc_dup2(fd, STDOUT_FILENO);
            wc_close(fd);
        }
    }
    if (c->redir_err != 0) {
        long fd = open_out(c->redir_err, c->append_err);
        if (fd < 0) {
            err2("sh: ", c->redir_err, ": cannot write");
            return -1;
        }
        if (fd != STDERR_FILENO) {
            wc_dup2(fd, STDERR_FILENO);
            wc_close(fd);
        }
    }
    if (c->err_to_out)
        wc_dup2(STDOUT_FILENO, STDERR_FILENO);
    return 0;
}

static int has_redirs(const struct stage_cmd *c)
{
    return c->redir_in != 0 || c->redir_out != 0 || c->redir_err != 0 ||
           c->err_to_out;
}

/* --- builtins --------------------------------------------------------- */

static long parse_long(const char *s)
{
    long v = 0;
    int sign = 1;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (sh_isdigit((unsigned char)*s)) {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v * sign;
}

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
        return 1;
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
            for (unsigned long k = 0; k < len; k++) nm[k] = argv[a][k];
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

static int builtin_unset(int argc, char **argv)
{
    for (int a = 1; a < argc; a++) {
        var_unset(argv[a]);
        (void)wc_setenv(argv[a], 0);
    }
    return 0;
}

static void reap_jobs(void)
{
    for (int j = 0; j < SH_JOB_MAX; j++) {
        struct sh_job *jb = &jobs[j];
        if (!jb->used || jb->done)
            continue;
        while (jb->reaped < jb->npids) {
            int code = 0;
            long r = wc_waitpid(-(long)jb->pgid, &code, WC_WNOHANG);
            if (r <= 0)
                break;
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

static int builtin_jobs(int argc, char **argv)
{
    (void)argc; (void)argv;
    reap_jobs();
    for (int j = 0; j < SH_JOB_MAX; j++) {
        if (!jobs[j].used)
            continue;
        job_print(j, jobs[j].done ? "Done" : "Running");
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
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, jb->pgid);
    int code = 0;
    while (jb->reaped < jb->npids) {
        long r = wc_waitpid(-(long)jb->pgid, &code, 0);
        if (r < 0) {
            if (r == -WC_EAGAIN)
                continue;
            break;
        }
        jb->reaped++;
        jb->last_code = code;
    }
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, shell_pgid);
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
        err_str("sh: bg: no current job\n");
        return 1;
    }
    if (jobs[j].done) {
        job_print(j, "Done");
        jobs[j].used = 0;
        return 0;
    }
    job_print(j, "Running");
    return 0;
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

static int builtin_exit(int argc, char **argv)
{
    int code = last_status;
    if (argc > 1)
        code = (int)parse_long(argv[1]);
    code &= 0xFF;
    if (in_child_process)
        wc_exit(code);
    shell_exit_flag = 1;
    shell_exit_code = code;
    return code;
}

static int is_builtin(const char *name)
{
    return wc_streq(name, "cd") || wc_streq(name, "pwd") ||
           wc_streq(name, "export") || wc_streq(name, "echo") ||
           wc_streq(name, "exit") || wc_streq(name, "unset") ||
           wc_streq(name, "umask") || wc_streq(name, "jobs") ||
           wc_streq(name, "fg") || wc_streq(name, "bg") ||
           wc_streq(name, "true") || wc_streq(name, "false");
}

static int run_builtin(struct stage_cmd *c, int child)
{
    in_child_process = child;
    const char *n = c->argv[0];
    if (wc_streq(n, "cd")) return builtin_cd(c->argc, c->argv);
    if (wc_streq(n, "pwd")) return builtin_pwd();
    if (wc_streq(n, "export")) return builtin_export(c->argc, c->argv);
    if (wc_streq(n, "echo")) return builtin_echo(c->argc, c->argv);
    if (wc_streq(n, "exit")) return builtin_exit(c->argc, c->argv);
    if (wc_streq(n, "unset")) return builtin_unset(c->argc, c->argv);
    if (wc_streq(n, "umask")) return builtin_umask(c->argc, c->argv);
    if (wc_streq(n, "jobs")) return builtin_jobs(c->argc, c->argv);
    if (wc_streq(n, "fg")) return builtin_fg(c->argc, c->argv);
    if (wc_streq(n, "bg")) return builtin_bg(c->argc, c->argv);
    if (wc_streq(n, "true")) return 0;
    if (wc_streq(n, "false")) return 1;
    return 127;
}

/* --- external command execution --------------------------------------- */

/* A script whose first line is #!/bin/mpy runs on the embedded interpreter.
 * Returns 1 when the file was such a script and wc_exec was attempted, so
 * the caller reports the usual "cannot execute" only if the exec failed. */
static int try_mpy_script(struct stage_cmd *c, const char *path, char **envp)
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
    for (int k = 1; k < c->argc && na < SH_ARGS_MAX + 1; k++)
        nargv[na++] = c->argv[k];
    nargv[na] = 0;
    wc_exec("/bin/mpy", na, nargv, envp);
    return 1;
}

static void exec_external(struct stage_cmd *c)
{
    build_env_ptrs();
    const char *name = c->argv[0];
    if (find_ch(name, '/') != 0) {
        if (!try_mpy_script(c, name, env_ptrs))
            wc_exec(name, c->argc, c->argv, env_ptrs);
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
            if (!try_mpy_script(c, cand, env_ptrs))
                wc_exec(cand, c->argc, c->argv, env_ptrs);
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
    if (code < 0)
        return 128 + (-code);
    return code & 0xFF;
}

/* --- pipeline / list execution ---------------------------------------- */

static int run_single_stage(int ts, int te)
{
    struct stage_cmd c;
    if (parse_stage(ts, te, &c) < 0)
        return 2;

    if (c.argc == 0) {
        /* Assignments and/or redirections only. */
        int saved[3] = { -1, -1, -1 };
        int r = 0;
        if (has_redirs(&c)) {
            saved[0] = (int)wc_dup(0);
            saved[1] = (int)wc_dup(1);
            saved[2] = (int)wc_dup(2);
            if (apply_redirs(&c) < 0)
                r = 1;
            for (int f = 0; f < 3; f++) {
                if (saved[f] >= 0) {
                    wc_dup2(saved[f], f);
                    wc_close(saved[f]);
                }
            }
        }
        return r;
    }

    if (is_builtin(c.argv[0])) {
        int saved[3] = { -1, -1, -1 };
        if (has_redirs(&c)) {
            saved[0] = (int)wc_dup(0);
            saved[1] = (int)wc_dup(1);
            saved[2] = (int)wc_dup(2);
            if (apply_redirs(&c) < 0) {
                for (int f = 0; f < 3; f++) {
                    if (saved[f] >= 0) {
                        wc_dup2(saved[f], f);
                        wc_close(saved[f]);
                    }
                }
                return 1;
            }
        }
        int st = run_builtin(&c, 0);
        in_child_process = 0;
        if (has_redirs(&c)) {
            for (int f = 0; f < 3; f++) {
                if (saved[f] >= 0) {
                    wc_dup2(saved[f], f);
                    wc_close(saved[f]);
                }
            }
        }
        return st;
    }

    long pid = wc_fork();
    if (pid == 0) {
        (void)wc_setpgid(0, 0);
        if (has_redirs(&c) && apply_redirs(&c) < 0)
            wc_exit(1);
        exec_external(&c);
        wc_exit(127);
    }
    if (pid < 0) {
        err_str("sh: fork failed\n");
        return 1;
    }
    (void)wc_setpgid(pid, pid);
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, pid);
    int code = 0;
    long r;
    do {
        r = wc_waitpid(pid, &code, 0);
    } while (r == -WC_EAGAIN);
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, shell_pgid);
    if (r < 0)
        return 127;
    if (code < 0)
        out_str(STDOUT_FILENO, "\n");
    return status_from_code(code);
}

static int exec_pipeline_range(int start, int stop)
{
    int stages = 0;
    int starts[SH_MAX_STAGES], ends[SH_MAX_STAGES];
    int s = start;
    for (int i = start; i <= stop; i++) {
        if (i == stop || toks[i].type == T_PIPE) {
            if (stages >= SH_MAX_STAGES) {
                err_str("sh: too many pipeline stages\n");
                return 2;
            }
            starts[stages] = s;
            ends[stages] = i;
            stages++;
            s = i + 1;
        }
    }
    for (int k = 0; k < stages; k++) {
        if (starts[k] >= ends[k]) {
            err_str("sh: syntax error near '|'\n");
            return 2;
        }
    }
    if (stages == 1)
        return run_single_stage(starts[0], ends[0]);

    int pipes[SH_MAX_STAGES - 1][2];
    for (int k = 0; k < stages - 1; k++) {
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
    for (int k = 0; k < stages; k++) {
        long pid = wc_fork();
        if (pid == 0) {
            in_child_process = 1;
            (void)wc_setpgid(0, k == 0 ? 0 : first_pid);
            if (k > 0)
                wc_dup2(pipes[k - 1][0], STDIN_FILENO);
            if (k < stages - 1)
                wc_dup2(pipes[k][1], STDOUT_FILENO);
            for (int j = 0; j < stages - 1; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            struct stage_cmd c;
            if (parse_stage(starts[k], ends[k], &c) < 0)
                wc_exit(2);
            if (has_redirs(&c) && apply_redirs(&c) < 0)
                wc_exit(1);
            if (c.argc == 0)
                wc_exit(0);
            if (is_builtin(c.argv[0])) {
                int st = run_builtin(&c, 1);
                wc_exit(st);
            }
            exec_external(&c);
            wc_exit(127);
        }
        if (pid < 0) {
            err_str("sh: fork failed\n");
            for (int j = 0; j < stages - 1; j++) {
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

    for (int k = 0; k < stages - 1; k++) {
        wc_close(pipes[k][0]);
        wc_close(pipes[k][1]);
    }
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, first_pid);

    int last_code = 0;
    for (int k = 0; k < stages; k++) {
        int code = 0;
        long r;
        do {
            r = wc_waitpid(pids[k], &code, 0);
        } while (r == -WC_EAGAIN);
        if (r == pids[stages - 1])
            last_code = code;
    }
    if (interactive_shell)
        (void)wc_tcsetpgrp(0, shell_pgid);
    if (last_code < 0)
        out_str(STDOUT_FILENO, "\n");
    return status_from_code(last_code);
}

static int job_add(long pgid, const long *pids, int npids, int start, int stop)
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
    jb->last_code = 0;
    for (int k = 0; k < npids && k < SH_MAX_STAGES; k++)
        jb->pids[k] = (int)pids[k];
    int o = 0;
    for (int t = start; t < stop && o + 2 < (int)sizeof jb->cmd; t++) {
        const char *s = toks[t].raw;
        if (o > 0)
            jb->cmd[o++] = ' ';
        for (int k = 0; s[k] != '\0' && o + 2 < (int)sizeof jb->cmd; k++)
            jb->cmd[o++] = s[k];
    }
    if (o + 2 < (int)sizeof jb->cmd) {
        jb->cmd[o++] = ' ';
        jb->cmd[o++] = '&';
    }
    jb->cmd[o] = '\0';
    return slot;
}

static int exec_pipeline_background(int start, int stop)
{
    int stages = 0;
    int starts[SH_MAX_STAGES], ends[SH_MAX_STAGES];
    int s = start;
    for (int i = start; i <= stop; i++) {
        if (i == stop || toks[i].type == T_PIPE) {
            if (stages >= SH_MAX_STAGES) {
                err_str("sh: too many pipeline stages\n");
                return 2;
            }
            starts[stages] = s;
            ends[stages] = i;
            stages++;
            s = i + 1;
        }
    }
    for (int k = 0; k < stages; k++) {
        if (starts[k] >= ends[k]) {
            err_str("sh: syntax error near '|'\n");
            return 2;
        }
    }
    int pipes[SH_MAX_STAGES - 1][2];
    for (int k = 0; k < stages - 1; k++) {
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
    for (int k = 0; k < stages; k++) {
        long pid = wc_fork();
        if (pid == 0) {
            in_child_process = 1;
            (void)wc_setpgid(0, k == 0 ? 0 : pgid);
            if (k > 0)
                wc_dup2(pipes[k - 1][0], STDIN_FILENO);
            if (k < stages - 1)
                wc_dup2(pipes[k][1], STDOUT_FILENO);
            for (int j = 0; j < stages - 1; j++) {
                wc_close(pipes[j][0]);
                wc_close(pipes[j][1]);
            }
            struct stage_cmd c;
            if (parse_stage(starts[k], ends[k], &c) < 0)
                wc_exit(2);
            if (has_redirs(&c) && apply_redirs(&c) < 0)
                wc_exit(1);
            if (c.argc == 0)
                wc_exit(0);
            if (is_builtin(c.argv[0])) {
                int st = run_builtin(&c, 1);
                wc_exit(st);
            }
            exec_external(&c);
            wc_exit(127);
        }
        if (pid < 0) {
            err_str("sh: fork failed\n");
            for (int j = 0; j < stages - 1; j++) {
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
    for (int k = 0; k < stages - 1; k++) {
        wc_close(pipes[k][0]);
        wc_close(pipes[k][1]);
    }
    int slot = job_add(pgid, pids, stages, start, stop);
    if (slot < 0) {
        err_str("sh: too many jobs\n");
        return 1;
    }
    last_bg_pid = pgid;
    out_str(STDOUT_FILENO, "[");
    wc_put_dec(STDOUT_FILENO, (unsigned long)(slot + 1));
    out_str(STDOUT_FILENO, "] ");
    wc_put_dec(STDOUT_FILENO, (unsigned long)pgid);
    out_str(STDOUT_FILENO, "\n");
    return 0;
}

static int skip_pipeline(int *pos, int end)
{
    int stop = *pos;
    while (stop < end && toks[stop].type != T_AND &&
           toks[stop].type != T_OR && toks[stop].type != T_SEMI &&
           toks[stop].type != T_BG)
        stop++;
    *pos = stop;
    return last_status;
}

static int exec_pipeline_advance(int *pos, int end)
{
    int start = *pos;
    int stop = start;
    while (stop < end && toks[stop].type != T_AND &&
           toks[stop].type != T_OR && toks[stop].type != T_SEMI &&
           toks[stop].type != T_BG)
        stop++;
    *pos = stop;
    int bg = (stop < end && toks[stop].type == T_BG);
    int st = bg ? exec_pipeline_background(start, stop)
                : exec_pipeline_range(start, stop);
    last_status = st;
    return st;
}

static int exec_and_or(int *pos, int end)
{
    int status = exec_pipeline_advance(pos, end);
    while (*pos < end && (toks[*pos].type == T_AND || toks[*pos].type == T_OR)) {
        int op = toks[*pos].type;
        (*pos)++;
        if ((op == T_AND && status != 0) || (op == T_OR && status == 0)) {
            skip_pipeline(pos, end);
        } else {
            status = exec_pipeline_advance(pos, end);
        }
        if (shell_exit_flag)
            break;
    }
    last_status = status;
    return status;
}

static int exec_sequence(int *pos, int end)
{
    int status = last_status;
    while (*pos < end) {
        while (*pos < end && (toks[*pos].type == T_SEMI || toks[*pos].type == T_BG))
            (*pos)++;
        if (*pos >= end)
            break;
        status = exec_and_or(pos, end);
        last_status = status;
        if (shell_exit_flag)
            break;
        if (*pos < end && toks[*pos].type == T_SEMI)
            (*pos)++;
        else if (*pos < end && toks[*pos].type != T_AND &&
                 toks[*pos].type != T_OR && toks[*pos].type != T_BG)
            (*pos)++;
    }
    return status;
}

static int run_script_text(const char *text)
{
    lex_script(text);
    int pos = 0;
    return exec_sequence(&pos, ntok);
}

/* --- scripts and interactive mode ------------------------------------- */

static long read_file_text(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0)
        return fd;
    long n = 0;
    while (n < SH_LINE_MAX) {
        long r = wc_read(fd, filebuf + n, (unsigned long)(SH_LINE_MAX - n));
        if (r <= 0)
            break;
        n += r;
    }
    wc_close(fd);
    filebuf[n] = '\0';
    return n;
}

static void load_profile(void)
{
    long n = read_file_text("/etc/profile");
    if (n > 0) {
        int saved_flag = shell_exit_flag;
        int saved_code = shell_exit_code;
        shell_exit_flag = 0;
        (void)run_script_text(filebuf);
        shell_exit_flag = saved_flag;
        shell_exit_code = saved_code;
    }
}

static void run_stdin_all(void)
{
    long n = 0;
    while (n < SH_LINE_MAX) {
        long r = wc_read(STDIN_FILENO, filebuf + n,
                         (unsigned long)(SH_LINE_MAX - n));
        if (r <= 0)
            break;
        n += r;
    }
    filebuf[n] = '\0';
    (void)run_script_text(filebuf);
}

static void interactive_loop(void)
{
    interactive_shell = 1;
    shell_pgid = wc_getpid();
    (void)wc_setpgid(0, shell_pgid);
    (void)wc_tcsetpgrp(0, shell_pgid);
    char line[1024];
    for (;;) {
        reap_jobs();
        out_str(STDOUT_FILENO, "$ ");
        int len = 0;
        for (;;) {
            char ch;
            long r = wc_read(STDIN_FILENO, &ch, 1);
            if (r <= 0)
                goto done;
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
            if (ch >= 32 && len + 1 < (int)sizeof line) {
                line[len++] = ch;
                wc_write(STDOUT_FILENO, &ch, 1);
            }
        }
        line[len] = '\0';
        if (len == 0)
            continue;
        shell_exit_flag = 0;
        (void)run_script_text(line);
        if (shell_exit_flag)
            break;
    }
done:
    wc_exit(shell_exit_flag ? shell_exit_code : last_status);
}

void _start(int argc, char **argv)
{
    char **envp = argv + argc + 1;
    if (argc > 0 && argv[0] != 0)
        shell_name = argv[0];
    var_init(envp);
    ensure_default("PATH", "/bin:/sbin:/usr/bin:/usr/sbin");
    ensure_default("HOME", "/home/user");
    ensure_default("USER", "user");
    ensure_default("SHELL", "/bin/sh");
    ensure_default("TERM", "windclone");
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
        int code = run_script_text(argv[2]);
        if (shell_exit_flag)
            code = shell_exit_code;
        wc_exit(code & 0xFF);
    }

    if (argc >= 2) {
        long n = read_file_text(argv[1]);
        if (n < 0) {
            err2("sh: ", argv[1], ": cannot open");
            wc_exit(127);
        }
        int code = run_script_text(filebuf);
        if (shell_exit_flag)
            code = shell_exit_code;
        wc_exit(code & 0xFF);
    }

    shell_pgid = wc_getpid();
    if (wc_stdin_piped()) {
        run_stdin_all();
        wc_exit((shell_exit_flag ? shell_exit_code : last_status) & 0xFF);
    }

    load_profile();
    interactive_loop();
}
