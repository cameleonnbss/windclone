/* WindClone — make engine shared by /bin/make and tests/cxx/make_test.c.
 *
 * Supported subset (deliberately small but real, 0.1.669):
 *   - targets, prerequisites, order-only prerequisites (`a: b | ordre`, built
 *     but never causing a rebuild, `$|` lists them, `$^`/`$<` exclude them),
 *     inline `target: deps ; recipe`, and tab-indented recipes (backslash
 *     continuations, also inside active conditional branches);
 *   - simple variables: NAME = value, NAME := value, NAME ?= value, NAME += value,
 *     $(NAME) / ${NAME} expansion, $(NAME:.c=.o) suffix substitution;
 *   - automatic recipe variables $@ (target), $< (first prerequisite),
 *     $^ (all normal prerequisites, de-duplicated, in order), $* (pattern
 *     stem), $| (order-only prerequisites);
 *   - functions: subst, patsubst, strip, findstring, filter, filter-out,
 *     sort, words, word, firstword, lastword, dir, notdir, suffix, basename,
 *     addprefix, addsuffix, join, wildcard, if, shell, call, eval, foreach,
 *     origin, flavor;
 *   - multi-line variables `define NAME [op] ... endef` with the assignment
 *     operators `=`, `:=`, `?=`, `+=`, nesting up to 4 (bodies keep tabs and
 *     blank lines, joined by newlines); `$(foreach var,list,text)` binds var
 *     to each word of list, expands text and joins the results with spaces;
 *     `$(origin var)` returns file/undefined, `$(flavor var)` recursive/
 *     simple/undefined;
 *   - $(shell command): captures stdout through the host shell callback
 *     (newlines become spaces, trailing newlines dropped); the exit status is
 *     kept in the .SHELLSTATUS variable;
 *   - $(call VAR,arg1,...): $(0) is VAR, $(1)..$(9) are the trimmed,
 *     already-expanded arguments, nested calls up to 8 deep;
 *   - $(eval text): parses text as makefile syntax at expansion time
 *     (standalone `$(eval ...)` lines are removed); nesting limit 4;
 *   - conditionals ifeq/ifneq/ifdef/ifndef ... else ... endif (nesting 8);
 *   - include FILE... / -include FILE... (reader callback, depth 3);
 *   - .PHONY targets, pattern rules %.o: %.c (implicit rule search, chains
 *     up to 4 deep), grouped targets `a b &: deps` (one recipe run);
 *   - rebuild when the target is missing or older than a normal prerequisite
 *     (timestamps come from a callback, so the same code runs on the VFS and
 *     in the host tests), depth-first dependency order, cycle detection;
 *   - recipe execution through a callback (the CLI runs /bin/sh -c per line);
 *     a leading '@' silences the echo, a leading '-' ignores the exit status;
 *   - dry-run (-n) prints commands without calling the executor;
 *   - parallel scheduler (0.1.673): mk_run uses it when io->job_limit > 1 or
 *     io->keep_going, with job_start_fn/job_wait_fn/job_abort_fn.  Independent
 *     targets run concurrently up to job_limit (1..MK_MAX_JOBS = 8), each
 *     target's echoed commands and command output are buffered (MK_PAR_OUT_MAX
 *     = 1024 bytes) and flushed as one block when the target completes, the
 *     first error without keep_going kills and reaps running children, and
 *     -k keeps independent targets going while dependants fail.  Dry-run and
 *     the synchronous host callbacks keep the serial depth-first path.
 *   - recursive make (0.1.675): `$(MAKE)` is predefined to "make" and can be
 *     overridden; mk_run takes one shared job token (token_acquire_fn) per
 *     command when a pool is active and releases it on completion/abort, so a
 *     sub-make shares the parent's budget; mk_makeflags_put/parse and
 *     mk_inherit_jobs implement the `-jN --jobserver-auth=PATH` protocol.
 *
 * Not supported: $(origin) values other than file/environment/command line/default/
 *     automatic/undefined (override is not a parser directive), $(foreach) over
 * non-word lists, timestamps at sub-second resolution, GNU jobserver file
 * descriptors (tokens are files in /tmp/.make-js-PID), -k propagation in
 * MAKEFLAGS.
 * Fixed static pools (no malloc, no libc).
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

#define MK_MAX_VARS      32
#define MK_MAX_TARGETS   40
#define MK_MAX_PATTERNS  12
#define MK_MAX_DEPS      8
#define MK_MAX_RECIPES   8
#define MK_MAX_CALLS     8
#define MK_MAX_FUNC_ARGS 10
#define MK_ARG_MAX       256
#define MK_NAME_MAX      64
#define MK_VAL_MAX       512
#define MK_RECIPE_MAX    192
#define MK_DEPS_JOIN     512
#define MK_CMD_MAX       1024
#define MK_MAX_JOBS      8
#define MK_PAR_OUT_MAX   1024
#define MK_ERR_MAX       160
#define MK_MAX_PHONY     16
#define MK_MAX_CONDS     8
#define MK_INC_MAX       4096
#define MK_INC_DEPTH     3

/* Variable origin reported by $(origin NAME). */
#define MK_ORIGIN_FILE     0
#define MK_ORIGIN_ENV      1
#define MK_ORIGIN_CMDLINE  2
#define MK_ORIGIN_DEFAULT  3
#define MK_ORIGIN_OVERRIDE 6

struct mk_var {
    char name[32];
    char value[MK_VAL_MAX];
    int immediate;               /* value was expanded at assignment (:=) */
    int origin;                  /* MK_ORIGIN_* */
};

struct mk_target {
    char name[MK_NAME_MAX];
    char deps[MK_MAX_DEPS][MK_NAME_MAX];
    int dep_count;
    char odeps[MK_MAX_DEPS][MK_NAME_MAX];
    int odep_count;
    char recipes[MK_MAX_RECIPES][MK_RECIPE_MAX];
    int recipe_count;
    int phony;
    int group;                   /* > 0: grouped targets sharing one recipe run */
    char stem[MK_NAME_MAX];      /* pattern stem for $* (implicit rules) */
};

struct mk_pattern {
    char target[MK_NAME_MAX];
    char deps[MK_MAX_DEPS][MK_NAME_MAX];
    int dep_count;
    char odeps[MK_MAX_DEPS][MK_NAME_MAX];
    int odep_count;
    char recipes[MK_MAX_RECIPES][MK_RECIPE_MAX];
    int recipe_count;
};

struct mk_call {
    char name[32];
    char args[MK_MAX_FUNC_ARGS][MK_VAL_MAX];
    int nargs;
};

/* Host services needed by include and wildcard (NULL in pure memory tests). */
struct mk_host {
    void *ctx;
    /* Read a file into buf (NUL-terminated) and store the length.  0 ok, -1 error. */
    int (*read_fn)(void *ctx, const char *path, char *buf, int cap, int *len);
    /* List files matching a simple pattern (dir + name wildcard), sorted,
     * space-separated, into out.  0 ok. */
    int (*glob_fn)(void *ctx, const char *pattern, char *out, int cap);
    /* Run a shell command and capture its stdout into out (NUL-terminated,
     * raw, trailing newlines kept); store the exit status in *status.  0 ok. */
    int (*shell_fn)(void *ctx, const char *cmd, char *out, int cap, int *status);
};

struct make_db {
    struct mk_var vars[MK_MAX_VARS];
    int var_count;
    struct mk_target targets[MK_MAX_TARGETS];
    int target_count;
    struct mk_pattern patterns[MK_MAX_PATTERNS];
    int pattern_count;
    int default_index;
    int err_line;
    char err[MK_ERR_MAX];
    char phony_names[MK_MAX_PHONY][MK_NAME_MAX];
    int phony_count;
    int group_next;
    const struct mk_host *host;
    char cur_stem[MK_NAME_MAX];
    char cur_obar[MK_DEPS_JOIN];
    struct mk_call calls[MK_MAX_CALLS];
    int call_depth;
    int eval_depth;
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
    int silent;         /* -s: do not echo recipe commands */
    /* Parallel jobs (0.1.673): when job_limit > 1 (or keep_going is set)
     * and the async callbacks are present, mk_run schedules independent
     * targets concurrently instead of the serial mk_build path.  Output of a
     * target is buffered (MK_PAR_OUT_MAX bytes) and flushed as one block when
     * that target completes. */
    int job_limit;      /* 1..MK_MAX_JOBS; 1 = one job at a time */
    int keep_going;     /* -k: keep independent targets after an error */
    int (*job_start_fn)(void *ctx, int slot, const char *cmd,
                        const char *target);
    int (*job_wait_fn)(void *ctx, int *slot, int *status, char *out,
                       int cap);
    void (*job_abort_fn)(void *ctx);  /* kill and reap running jobs */
    /* Shared job tokens (0.1.675): when token_acquire_fn is set, a token is
     * taken before every command and released when it finishes.  Returning
     * non-zero means "no token right now": the scheduler keeps other jobs
     * running, calls idle_fn when nothing local runs, and retries. */
    int (*token_acquire_fn)(void *ctx);
    void (*token_release_fn)(void *ctx);
    void (*idle_fn)(void *ctx);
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

static inline int mk_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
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
    for (int i = 0; i < len && src[i] && n < cap - 1; i++) {
        dst[n++] = src[i];
    }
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

/* Append one line to a define body buffer (newline-separated). */
static inline int mk_def_line(char *buf, int cap, int *len, const char *line)
{
    int n = *len;
    if (n > 0) {
        if (n >= cap - 1)
            return -1;
        buf[n++] = '\n';
    }
    for (int i = 0; line[i]; i++) {
        if (n >= cap - 1)
            return -1;
        buf[n++] = line[i];
    }
    buf[n] = '\0';
    *len = n;
    return 0;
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

static inline void mk_set_var(struct make_db *db, const char *name,
                              const char *value, int immediate);

static inline void mk_init(struct make_db *db)
{
    db->var_count = 0;
    db->target_count = 0;
    db->pattern_count = 0;
    db->default_index = -1;
    db->err_line = 0;
    db->err[0] = '\0';
    db->phony_count = 0;
    db->group_next = 0;
    db->host = 0;
    db->cur_stem[0] = '\0';
    db->cur_obar[0] = '\0';
    db->call_depth = 0;
    db->eval_depth = 0;
    /* $(MAKE) is predefined to "make" and can be overridden in the makefile
     * (0.1.675).  It is a normal recursive variable, origin reports file. */
    mk_set_var(db, "MAKE", "make", 0);
    if (db->var_count > 0)
        db->vars[0].origin = MK_ORIGIN_DEFAULT;
}

/* Bit flags carried by MAKEFLAGS between make and its recursive children
 * (0.1.675, extended 0.1.678). */
#define MK_FLAG_KEEP   1
#define MK_FLAG_DRY    2
#define MK_FLAG_SILENT 4

/* Token age limit (seconds) after which a jobserver token is treated as
 * orphaned even if its recorded PID still exists (PID reuse).  24 hours. */
#define MK_TOKEN_MAX_AGE 86400LL

static inline int mk_token_expired(long long mtime, long long now)
{
    if (mtime <= 0 || now <= 0)
        return 0;
    return now > mtime + MK_TOKEN_MAX_AGE;
}

/* MAKEFLAGS format used between make and its recursive children:
 * "-jN [-k] [-n] [-s] --jobserver-auth=/tmp/.make-js-PID". */
static inline void mk_makeflags_put(char *buf, int cap, int jobs,
                                    const char *pool, int flags)
{
    buf[0] = '\0';
    if (jobs > 1) {
        mk_append(buf, cap, "-j");
        mk_append_num(buf, cap, jobs);
    }
    if (flags & MK_FLAG_KEEP) {
        if (buf[0])
            mk_append(buf, cap, " ");
        mk_append(buf, cap, "-k");
    }
    if (flags & MK_FLAG_DRY) {
        if (buf[0])
            mk_append(buf, cap, " ");
        mk_append(buf, cap, "-n");
    }
    if (flags & MK_FLAG_SILENT) {
        if (buf[0])
            mk_append(buf, cap, " ");
        mk_append(buf, cap, "-s");
    }
    if (pool && pool[0]) {
        if (buf[0])
            mk_append(buf, cap, " ");
        mk_append(buf, cap, "--jobserver-auth=");
        mk_append(buf, cap, pool);
    }
}

/* Budget of a recursive child when its parent already owns a pool of
 * parent_jobs tokens: the child never creates a new pool and never exceeds
 * the parent budget; an explicit smaller -j (cli_set) is kept, a larger one is
 * capped to the parent budget. */
static inline int mk_inherit_jobs(int parent_jobs, int cli_jobs, int cli_set)
{
    if (parent_jobs < 2)
        return cli_jobs;
    if (cli_set && cli_jobs < parent_jobs)
        return cli_jobs;
    return parent_jobs;
}

/* Parse our MAKEFLAGS subset.  Stores jobs (0 when absent), the pool path
 * (empty when absent) and MK_FLAG_* bits.  Unknown tokens are ignored.
 * Returns 0. */
static inline int mk_makeflags_parse(const char *flags, int *jobs, char *pool,
                                     int cap, int *flags_out)
{
    *jobs = 0;
    if (flags_out)
        *flags_out = 0;
    if (pool && cap > 0)
        pool[0] = '\0';
    if (!flags)
        return 0;
    const char *p = flags;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        const char *e = p;
        while (*e && *e != ' ' && *e != '\t')
            e++;
        int len = (int)(e - p);
        if (len >= 2 && p[0] == '-' && p[1] == 'j') {
            int n = 0, ok = 1;
            for (int i = 2; i < len; i++) {
                if (p[i] < '0' || p[i] > '9') {
                    ok = 0;
                    break;
                }
                if (n < 1000)
                    n = n * 10 + (p[i] - '0');
            }
            if (ok && n > 0)
                *jobs = n;
        } else if (len >= 2 && p[0] == '-' && p[1] != '-' &&
                   p[1] != 'j') {
            int bits = 0;
            for (int i = 1; i < len; i++) {
                if (p[i] == 'k')
                    bits |= MK_FLAG_KEEP;
                else if (p[i] == 'n')
                    bits |= MK_FLAG_DRY;
                else if (p[i] == 's')
                    bits |= MK_FLAG_SILENT;
            }
            if (flags_out)
                *flags_out |= bits;
        } else if (len > 17 && p[0] == '-' && p[1] == '-' &&
                   mk_starts(p, "--jobserver-auth=")) {
            int n = len - 17;
            if (pool && cap > 0) {
                if (n >= cap)
                    n = cap - 1;
                for (int i = 0; i < n; i++)
                    pool[i] = p[17 + i];
                pool[n] = '\0';
            }
        }
        p = e;
    }
    return 0;
}

/* Create or replace a variable with an immediate (already expanded) value. */
static inline void mk_set_var(struct make_db *db, const char *name,
                              const char *value, int immediate);

/* Return the value of $(digit) from the innermost $(call) frame, or NULL. */
static inline const char *mk_call_lookup(struct make_db *db, const char *name)
{
    if (db->call_depth <= 0 || name[0] == '\0' || name[1] != '\0')
        return 0;
    char c = name[0];
    if (c < '0' || c > '9')
        return 0;
    int idx = c - '0';
    struct mk_call *fr = &db->calls[db->call_depth - 1];
    if (idx == 0)
        return fr->name;
    if (idx > fr->nargs)
        return "";
    return fr->args[idx];
}

static inline struct mk_var *mk_find_var(struct make_db *db, const char *name)
{
    for (int i = 0; i < db->var_count; i++)
        if (mk_streq(db->vars[i].name, name))
            return &db->vars[i];
    return 0;
}

static inline void mk_set_var(struct make_db *db, const char *name,
                              const char *value, int immediate)
{
    struct mk_var *v = mk_find_var(db, name);
    if (v == 0) {
        if (db->var_count >= MK_MAX_VARS)
            return;
        v = &db->vars[db->var_count++];
        mk_copy(v->name, (int)sizeof v->name, name);
    }
    mk_copy(v->value, (int)sizeof v->value, value);
    v->immediate = immediate;
    v->origin = MK_ORIGIN_FILE;
}

/* Set a variable with an explicit origin.  A command-line assignment wins
 * over makefile assignments (GNU make rule). */
static inline void mk_set_var_origin(struct make_db *db, const char *name,
                                     const char *value, int immediate,
                                     int origin)
{
    struct mk_var *v = mk_find_var(db, name);
    if (v != 0 && v->origin == MK_ORIGIN_OVERRIDE &&
        origin != MK_ORIGIN_OVERRIDE)
        return;
    if (v != 0 && v->origin == MK_ORIGIN_CMDLINE &&
        origin != MK_ORIGIN_CMDLINE && origin != MK_ORIGIN_OVERRIDE)
        return;
    mk_set_var(db, name, value, immediate);
    v = mk_find_var(db, name);
    if (v != 0)
        v->origin = origin;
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

/* ---- pattern / wildcard helpers ---- */
/* Shell-style wildcard: * ? [abc] [a-z] [!..]. */
static inline int mk_wild_match(const char *pat, const char *s)
{
    const char *star = 0, *ss = 0;
    while (*s) {
        if (*pat == '*') {
            star = pat++;
            ss = s;
        } else if (*pat == '?') {
            pat++;
            s++;
        } else if (*pat == '[') {
            const char *q = pat + 1;
            int neg = 0, hit = 0;
            if (*q == '!' || *q == '^') {
                neg = 1;
                q++;
            }
            while (*q && *q != ']') {
                char a = *q++;
                if (*q == '-' && q[1] && q[1] != ']') {
                    char b = q[1];
                    q += 2;
                    if (*s >= a && *s <= b)
                        hit = 1;
                } else if (*s == a) {
                    hit = 1;
                }
            }
            if (*q == ']')
                q++;
            if (hit == neg) {
                if (star) {
                    pat = star + 1;
                    s = ++ss;
                    continue;
                }
                return 0;
            }
            pat = q;
            s++;
        } else if (*pat == *s) {
            pat++;
            s++;
        } else if (star) {
            pat = star + 1;
            s = ++ss;
        } else {
            return 0;
        }
    }
    while (*pat == '*')
        pat++;
    return *pat == '\0';
}

/* '%' pattern match (make pattern rules, filter, patsubst).  A pattern
 * without '%' matches only the exact word.  Fills stem when matched. */
static inline int mk_percent_match(const char *pat, const char *name,
                                   char *stem, int stemcap, int need_nonempty)
{
    const char *pc = 0;
    for (int i = 0; pat[i]; i++)
        if (pat[i] == '%') {
            pc = &pat[i];
            break;
        }
    if (!pc)
        return mk_streq(pat, name);
    int plen = (int)(pc - pat);
    int slen = 0;
    while (pc[1 + slen])
        slen++;
    int nlen = 0;
    while (name[nlen])
        nlen++;
    if (nlen < plen + slen)
        return 0;
    if (need_nonempty && nlen == plen + slen)
        return 0;
    for (int i = 0; i < plen; i++)
        if (pat[i] != name[i])
            return 0;
    for (int i = 0; i < slen; i++)
        if (pc[1 + i] != name[nlen - slen + i])
            return 0;
    int stlen = nlen - plen - slen;
    if (stem) {
        if (stlen >= stemcap)
            return 0;
        for (int i = 0; i < stlen; i++)
            stem[i] = name[plen + i];
        stem[stlen] = '\0';
    }
    return 1;
}

static inline void mk_percent_subst(const char *pat, const char *stem,
                                    char *out, int cap)
{
    int o = 0;
    for (int i = 0; pat[i]; i++) {
        if (pat[i] == '%') {
            for (int k = 0; stem[k] && o < cap - 1; k++)
                out[o++] = stem[k];
        } else if (o < cap - 1) {
            out[o++] = pat[i];
        }
    }
    out[o] = '\0';
}

/* Copy the next whitespace-delimited word from *pp into out. */
static inline int mk_word_next(const char **pp, char *out, int cap)
{
    const char *p = *pp;
    while (*p && mk_isspace(*p))
        p++;
    if (!*p) {
        *pp = p;
        if (cap > 0)
            out[0] = '\0';
        return 0;
    }
    int n = 0;
    while (*p && !mk_isspace(*p)) {
        if (n < cap - 1)
            out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    *pp = p;
    return 1;
}

static inline void mk_str_subst(const char *from, const char *to,
                                const char *in, char *out, int cap)
{
    int flen = 0;
    while (from[flen])
        flen++;
    int o = 0;
    if (flen == 0) {
        mk_copy(out, cap, in);
        return;
    }
    for (int i = 0; in[i]; ) {
        int match = 1;
        for (int k = 0; k < flen; k++)
            if (in[i + k] != from[k]) {
                match = 0;
                break;
            }
        if (match) {
            for (int k = 0; to[k] && o < cap - 1; k++)
                out[o++] = to[k];
            i += flen;
        } else {
            if (o < cap - 1)
                out[o++] = in[i];
            i++;
        }
    }
    out[o] = '\0';
}

static inline int mk_is_func(const char *n)
{
    return mk_streq(n, "subst") || mk_streq(n, "patsubst") ||
           mk_streq(n, "strip") || mk_streq(n, "findstring") ||
           mk_streq(n, "filter") || mk_streq(n, "filter-out") ||
           mk_streq(n, "sort") || mk_streq(n, "words") ||
           mk_streq(n, "word") || mk_streq(n, "firstword") ||
           mk_streq(n, "lastword") || mk_streq(n, "dir") ||
           mk_streq(n, "notdir") || mk_streq(n, "suffix") ||
           mk_streq(n, "basename") || mk_streq(n, "addprefix") ||
           mk_streq(n, "addsuffix") || mk_streq(n, "join") ||
           mk_streq(n, "wildcard") || mk_streq(n, "if") ||
           mk_streq(n, "shell") || mk_streq(n, "call") ||
           mk_streq(n, "eval") || mk_streq(n, "foreach") ||
           mk_streq(n, "origin") || mk_streq(n, "flavor");
}

static inline int mk_parse_inner(struct make_db *db, const char *text,
                                 unsigned long len, int inc_depth);
static inline int mk_expand(struct make_db *db, const char *in, char *out,
                            int cap, const char *at, const char *lt,
                            const char *caret, int depth, int line);

/* Evaluate a make function with already-expanded arguments.
 * Returns MAKE_OK or MAKE_ERR_SYNTAX (with db->err set). */
static inline int mk_eval_func(struct make_db *db, const char *fname,
                               char args[MK_MAX_FUNC_ARGS][MK_ARG_MAX],
                               int nargs, char *res, int cap,
                               int depth, int line, const char *at,
                               const char *lt, const char *caret)
{
    res[0] = '\0';
    char word[256];
    if (mk_streq(fname, "strip")) {
        const char *p = nargs > 0 ? args[0] : "";
        int first = 1;
        while (mk_word_next(&p, word, (int)sizeof word)) {
            if (!first)
                mk_append(res, cap, " ");
            mk_append(res, cap, word);
            first = 0;
        }
    } else if (mk_streq(fname, "subst")) {
        if (nargs >= 3)
            mk_str_subst(args[0], args[1], args[2], res, cap);
    } else if (mk_streq(fname, "patsubst")) {
        const char *pat = nargs > 0 ? args[0] : "";
        const char *repl = nargs > 1 ? args[1] : "";
        const char *p = nargs > 2 ? args[2] : "";
        int has_pct = 0;
        for (int i = 0; pat[i]; i++)
            if (pat[i] == '%')
                has_pct = 1;
        int first = 1;
        while (mk_word_next(&p, word, (int)sizeof word)) {
            char outw[256];
            if (has_pct) {
                char stem[128];
                if (mk_percent_match(pat, word, stem, (int)sizeof stem, 0))
                    mk_percent_subst(repl, stem, outw, (int)sizeof outw);
                else
                    mk_copy(outw, (int)sizeof outw, word);
            } else if (mk_streq(pat, word)) {
                mk_copy(outw, (int)sizeof outw, repl);
            } else {
                mk_copy(outw, (int)sizeof outw, word);
            }
            if (!first)
                mk_append(res, cap, " ");
            mk_append(res, cap, outw);
            first = 0;
        }
    } else if (mk_streq(fname, "findstring")) {
        if (nargs >= 2) {
            const char *f = args[0];
            const char *in = args[1];
            int fl = 0;
            while (f[fl])
                fl++;
            if (fl == 0) {
                mk_copy(res, cap, "");
            } else {
                for (int i = 0; in[i]; i++) {
                    int k = 0;
                    while (k < fl && in[i + k] == f[k])
                        k++;
                    if (k == fl) {
                        mk_copy(res, cap, f);
                        break;
                    }
                }
            }
        }
    } else if (mk_streq(fname, "filter") || mk_streq(fname, "filter-out")) {
        int keep = mk_streq(fname, "filter");
        const char *pats = nargs > 0 ? args[0] : "";
        const char *p = nargs > 1 ? args[1] : "";
        int first = 1;
        while (mk_word_next(&p, word, (int)sizeof word)) {
            int hit = 0;
            const char *pp = pats;
            char pat[128];
            while (mk_word_next(&pp, pat, (int)sizeof pat)) {
                if (mk_percent_match(pat, word, 0, 0, 0)) {
                    hit = 1;
                    break;
                }
            }
            if (hit == keep) {
                if (!first)
                    mk_append(res, cap, " ");
                mk_append(res, cap, word);
                first = 0;
            }
        }
    } else if (mk_streq(fname, "sort")) {
        char list[48][MK_NAME_MAX];
        int n = 0;
        const char *p = nargs > 0 ? args[0] : "";
        while (n < 48 && mk_word_next(&p, word, (int)sizeof word))
            mk_copy(list[n++], MK_NAME_MAX, word);
        for (int i = 1; i < n; i++) {
            char key[MK_NAME_MAX];
            mk_copy(key, (int)sizeof key, list[i]);
            int j = i - 1;
            while (j >= 0 && mk_strcmp(list[j], key) > 0) {
                mk_copy(list[j + 1], MK_NAME_MAX, list[j]);
                j--;
            }
            mk_copy(list[j + 1], MK_NAME_MAX, key);
        }
        int first = 1;
        for (int i = 0; i < n; i++) {
            if (i > 0 && mk_streq(list[i], list[i - 1]))
                continue;
            if (!first)
                mk_append(res, cap, " ");
            mk_append(res, cap, list[i]);
            first = 0;
        }
    } else if (mk_streq(fname, "words")) {
        int count = 0;
        const char *p = nargs > 0 ? args[0] : "";
        while (mk_word_next(&p, word, (int)sizeof word))
            count++;
        mk_append_num(res, cap, count);
    } else if (mk_streq(fname, "word")) {
        if (nargs >= 2) {
            int want = 0, any = 0;
            for (int i = 0; args[0][i] >= '0' && args[0][i] <= '9'; i++) {
                want = want * 10 + (args[0][i] - '0');
                any = 1;
            }
            const char *p = args[1];
            int idx = 0;
            while (mk_word_next(&p, word, (int)sizeof word)) {
                idx++;
                if (any && idx == want) {
                    mk_copy(res, cap, word);
                    break;
                }
            }
        }
    } else if (mk_streq(fname, "firstword") || mk_streq(fname, "lastword")) {
        const char *p = nargs > 0 ? args[0] : "";
        int last = mk_streq(fname, "lastword");
        while (mk_word_next(&p, word, (int)sizeof word)) {
            if (!last) {
                mk_copy(res, cap, word);
                break;
            }
            mk_copy(res, cap, word);
        }
    } else if (mk_streq(fname, "dir") || mk_streq(fname, "notdir") ||
               mk_streq(fname, "suffix") || mk_streq(fname, "basename")) {
        const char *p = nargs > 0 ? args[0] : "";
        int first = 1;
        while (mk_word_next(&p, word, (int)sizeof word)) {
            int n = 0;
            while (word[n])
                n++;
            int slash = -1, dot = -1;
            for (int i = 0; i < n; i++)
                if (word[i] == '/')
                    slash = i;
            for (int i = slash + 1; i < n; i++)
                if (word[i] == '.')
                    dot = i;
            char outw[256];
            outw[0] = '\0';
            if (mk_streq(fname, "dir")) {
                if (slash >= 0)
                    mk_append_n(outw, (int)sizeof outw, word, slash + 1);
                else
                    mk_copy(outw, (int)sizeof outw, "./");
            } else if (mk_streq(fname, "notdir")) {
                mk_copy(outw, (int)sizeof outw, slash >= 0 ? word + slash + 1 : word);
            } else if (mk_streq(fname, "suffix")) {
                if (dot > 0)
                    mk_copy(outw, (int)sizeof outw, word + dot);
            } else {
                if (dot > 0)
                    mk_append_n(outw, (int)sizeof outw, word, dot);
                else
                    mk_copy(outw, (int)sizeof outw, word);
            }
            if (outw[0] == '\0')
                continue;
            if (!first)
                mk_append(res, cap, " ");
            mk_append(res, cap, outw);
            first = 0;
        }
    } else if (mk_streq(fname, "addprefix") || mk_streq(fname, "addsuffix")) {
        const char *aff = nargs > 0 ? args[0] : "";
        const char *p = nargs > 1 ? args[1] : "";
        int pre = mk_streq(fname, "addprefix");
        int first = 1;
        while (mk_word_next(&p, word, (int)sizeof word)) {
            if (!first)
                mk_append(res, cap, " ");
            if (pre) {
                mk_append(res, cap, aff);
                mk_append(res, cap, word);
            } else {
                mk_append(res, cap, word);
                mk_append(res, cap, aff);
            }
            first = 0;
        }
    } else if (mk_streq(fname, "join")) {
        const char *p1 = nargs > 0 ? args[0] : "";
        const char *p2 = nargs > 1 ? args[1] : "";
        int more1 = 1, more2 = 1, first = 1;
        for (;;) {
            more1 = mk_word_next(&p1, word, 128);
            char w2[128];
            more2 = mk_word_next(&p2, w2, (int)sizeof w2);
            if (!more1 && !more2)
                break;
            if (!first)
                mk_append(res, cap, " ");
            if (more1 && more2) {
                mk_append(res, cap, word);
                mk_append(res, cap, w2);
            } else if (more1) {
                mk_append(res, cap, word);
            } else {
                mk_append(res, cap, w2);
            }
            first = 0;
        }
    } else if (mk_streq(fname, "wildcard")) {
        if (db->host && db->host->glob_fn && nargs > 0) {
            const char *p = args[0];
            int first = 1;
            while (mk_word_next(&p, word, (int)sizeof word)) {
                char hits[256];
                if (db->host->glob_fn(db->host->ctx, word, hits,
                                      (int)sizeof hits) == 0 && hits[0]) {
                    if (!first)
                        mk_append(res, cap, " ");
                    mk_append(res, cap, hits);
                    first = 0;
                }
            }
        }
    } else if (mk_streq(fname, "if")) {
        const char *cond = nargs > 0 ? args[0] : "";
        while (*cond && mk_isspace(*cond))
            cond++;
        int nonempty = *cond != '\0';
        if (nonempty)
            mk_copy(res, cap, nargs > 1 ? args[1] : "");
        else
            mk_copy(res, cap, nargs > 2 ? args[2] : "");
    } else if (mk_streq(fname, "shell")) {
        const char *cmd = nargs > 0 ? args[0] : "";
        char raw[MK_DEPS_JOIN];
        raw[0] = '\0';
        int st = 127;
        if (db->host && db->host->shell_fn)
            (void)db->host->shell_fn(db->host->ctx, cmd, raw,
                                     (int)sizeof raw, &st);
        int n = 0;
        while (raw[n])
            n++;
        while (n > 0 && (raw[n - 1] == '\n' || raw[n - 1] == '\r'))
            n--;
        int o = 0;
        for (int i = 0; i < n; i++) {
            char c = raw[i];
            if (c == '\r')
                continue;
            if (c == '\n')
                c = ' ';
            if (o < cap - 1)
                res[o++] = c;
        }
        res[o] = '\0';
        char num[16];
        num[0] = '\0';
        mk_append_num(num, (int)sizeof num, st);
        mk_set_var(db, ".SHELLSTATUS", num, 1);
    } else if (mk_streq(fname, "call")) {
        if (nargs < 1 || args[0][0] == '\0')
            return MAKE_OK;
        struct mk_var *v = mk_find_var(db, args[0]);
        if (v == 0)
            return MAKE_OK;
        if (db->call_depth >= MK_MAX_CALLS) {
            mk_seterr(db, line, "call nested too deeply");
            return MAKE_ERR_SYNTAX;
        }
        struct mk_call *fr = &db->calls[db->call_depth];
        mk_copy(fr->name, (int)sizeof fr->name, args[0]);
        fr->nargs = 0;
        for (int a = 1; a < nargs && a < MK_MAX_FUNC_ARGS; a++) {
            mk_copy(fr->args[a], MK_VAL_MAX, args[a]);
            fr->nargs = a;
        }
        db->call_depth++;
        int er = MAKE_OK;
        if (v->immediate) {
            mk_copy(res, cap, v->value);
        } else {
            er = mk_expand(db, v->value, res, cap, at, lt, caret, depth + 1,
                           line);
        }
        db->call_depth--;
        return er;
    } else if (mk_streq(fname, "origin") || mk_streq(fname, "flavor")) {
        const char *nm = nargs > 0 ? args[0] : "";
        struct mk_var *v = mk_find_var(db, nm);
        if (mk_streq(fname, "origin")) {
            const char *o = "undefined";
            if (nm[0] == '@' || nm[0] == '<' || nm[0] == '^' || nm[0] == '*' ||
                nm[0] == '?' || nm[0] == '+')
                o = "automatic";
            else if (v != 0) {
                if (v->origin == MK_ORIGIN_ENV)
                    o = "environment";
                else if (v->origin == MK_ORIGIN_CMDLINE)
                    o = "command line";
                else if (v->origin == MK_ORIGIN_DEFAULT)
                    o = "default";
                else if (v->origin == MK_ORIGIN_OVERRIDE)
                    o = "override";
                else
                    o = "file";
            }
            mk_copy(res, cap, o);
        } else if (!v) {
            mk_copy(res, cap, "undefined");
        } else {
            mk_copy(res, cap, v->immediate ? "simple" : "recursive");
        }
    } else if (mk_streq(fname, "foreach")) {
        /* handled directly in mk_expand (needs raw, unexpanded text) */
        mk_copy(res, cap, "");
    } else if (mk_streq(fname, "eval")) {
        const char *text = nargs > 0 ? args[0] : "";
        if (db->eval_depth >= 4) {
            mk_seterr(db, line, "eval nested too deeply");
            return MAKE_ERR_SYNTAX;
        }
        db->eval_depth++;
        int er = MAKE_OK;
        if (text[0] != '\0') {
            int tl = 0;
            while (text[tl])
                tl++;
            er = mk_parse_inner(db, text, (unsigned long)tl, 0);
            if (er != MAKE_OK && db->err_line == 0)
                mk_seterr(db, line, db->err[0] ? db->err : "eval failed");
        }
        db->eval_depth--;
        return er;
    }
    return MAKE_OK;
}

/* Expand $(VAR), ${VAR}, $(VAR:from=to), functions, $@, $<, $^, $*, $$.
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
        if (n == '@' || n == '<' || n == '^' || n == '*' || n == '|') {
            const char *v = n == '@' ? at : (n == '<' ? lt :
                            (n == '^' ? caret :
                            (n == '|' ? db->cur_obar : db->cur_stem)));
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
            /* single-character variable name, e.g. $X or $(call) argument $1 */
            char name[2];
            name[0] = n;
            name[1] = '\0';
            const char *cv = mk_call_lookup(db, name);
            if (cv != 0) {
                mk_append(out, cap, cv);
                o = 0;
                while (out[o])
                    o++;
            } else {
                struct mk_var *v = mk_find_var(db, name);
                if (v != 0) {
                    if (v->immediate) {
                        mk_append(out, cap, v->value);
                    } else {
                        if (mk_expand(db, v->value, out + o, cap - o, 0, 0, 0,
                                      depth + 1, line) != MAKE_OK)
                            return MAKE_ERR_SYNTAX;
                    }
                    o = 0;
                    while (out[o])
                        o++;
                }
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
        char content[256];
        int clen = end - start;
        if (clen >= (int)sizeof content)
            clen = (int)sizeof content - 1;
        for (int k = 0; k < clen; k++)
            content[k] = in[start + k];
        content[clen] = '\0';
        char *cname = mk_trim(content);
        const char *carg = mk_call_lookup(db, cname);
        if (carg != 0) {
            mk_append(out, cap, carg);
            o = 0;
            while (out[o])
                o++;
            i = end;
            continue;
        }

        /* function call: lowercase name followed by space or tab */
        {
            char fname[16];
            int fi = 0, k = 0;
            while ((cname[k] >= 'a' && cname[k] <= 'z') || cname[k] == '-') {
                if (fi < 15)
                    fname[fi++] = cname[k];
                k++;
            }
            fname[fi] = '\0';
            if (fi > 0 && (cname[k] == ' ' || cname[k] == '\t') &&
                    mk_is_func(fname)) {
                char rawargs[MK_MAX_FUNC_ARGS][MK_ARG_MAX];
                int na = 1, al = 0, pd = 0;
                rawargs[0][0] = '\0';
                int q = k;
                while (cname[q] == ' ' || cname[q] == '\t')
                    q++;
                for (; cname[q]; q++) {
                    char ch = cname[q];
                    if (ch == '(' || ch == '{')
                        pd++;
                    else if ((ch == ')' || ch == '}') && pd > 0)
                        pd--;
                    if (pd == 0 && ch == ',') {
                        if (na < MK_MAX_FUNC_ARGS) {
                            rawargs[na - 1][al] = '\0';
                            na++;
                            al = 0;
                            continue;
                        }
                    }
                    if (al < MK_ARG_MAX - 1)
                        rawargs[na - 1][al++] = ch;
                }
                rawargs[na - 1][al] = '\0';
                char res[MK_DEPS_JOIN];
                res[0] = '\0';
                if (mk_streq(fname, "foreach")) {
                    /* $(foreach var,list,text): text stays unexpanded until
                     * each iteration binds var. */
                    char vname[MK_NAME_MAX];
                    if (mk_expand(db, mk_trim(rawargs[0]), vname,
                                  (int)sizeof vname, at, lt, caret,
                                  depth + 1, line) != MAKE_OK)
                        return MAKE_ERR_SYNTAX;
                    char *vp = mk_trim(vname);
                    char list[MK_DEPS_JOIN];
                    list[0] = '\0';
                    if (na >= 2 &&
                            mk_expand(db, mk_trim(rawargs[1]), list,
                                      (int)sizeof list, at, lt, caret,
                                      depth + 1, line) != MAKE_OK)
                        return MAKE_ERR_SYNTAX;
                    if (vp[0] != '\0' && na >= 3) {
                        int oi = -1;
                        for (int k = 0; k < db->var_count; k++)
                            if (mk_streq(db->vars[k].name, vp)) {
                                oi = k;
                                break;
                            }
                        char oldval[MK_VAL_MAX];
                        int oldimm = 0;
                        if (oi >= 0) {
                            mk_copy(oldval, (int)sizeof oldval,
                                    db->vars[oi].value);
                            oldimm = db->vars[oi].immediate;
                        }
                        const char *lp = list;
                        char wd[MK_NAME_MAX];
                        int first = 1;
                        int ro = 0;
                        while (mk_word_next(&lp, wd, (int)sizeof wd)) {
                            mk_set_var(db, vp, wd, 1);
                            char chunk[MK_DEPS_JOIN];
                            if (mk_expand(db, rawargs[2], chunk,
                                          (int)sizeof chunk, at, lt, caret,
                                          depth + 1, line) != MAKE_OK)
                                return MAKE_ERR_SYNTAX;
                            if (!first) {
                                if (ro < (int)sizeof res - 1)
                                    res[ro++] = ' ';
                            }
                            for (int k = 0; chunk[k] && ro < (int)sizeof res - 1;
                                 k++)
                                res[ro++] = chunk[k];
                            first = 0;
                        }
                        res[ro] = '\0';
                        if (oi >= 0) {
                            mk_copy(db->vars[oi].value,
                                    (int)sizeof db->vars[oi].value, oldval);
                            db->vars[oi].immediate = oldimm;
                        } else {
                            for (int k = 0; k < db->var_count; k++)
                                if (mk_streq(db->vars[k].name, vp)) {
                                    for (int e = k; e + 1 < db->var_count; e++)
                                        db->vars[e] = db->vars[e + 1];
                                    db->var_count--;
                                    break;
                                }
                        }
                    }
                } else {
                    char eargs[MK_MAX_FUNC_ARGS][MK_ARG_MAX];
                    for (int a = 0; a < na; a++) {
                        char *argp = mk_trim(rawargs[a]);
                        if (mk_expand(db, argp, eargs[a], (int)sizeof eargs[a],
                                      at, lt, caret, depth + 1, line) != MAKE_OK)
                            return MAKE_ERR_SYNTAX;
                    }
                    if (mk_eval_func(db, fname, eargs, na, res,
                                     (int)sizeof res, depth, line, at, lt,
                                     caret) != MAKE_OK)
                        return MAKE_ERR_SYNTAX;
                }
                mk_append(out, cap, res);
                o = 0;
                while (out[o])
                    o++;
                i = end;
                continue;
            }
        }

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
    t->odep_count = 0;
    t->recipe_count = 0;
    t->phony = mk_is_phony_name(db, name);
    t->group = 0;
    t->stem[0] = '\0';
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

struct mk_cond {
    int parent;
    int taken;
    int active;
};

/* Evaluate ifeq/ifneq/ifdef/ifndef.  Returns MAKE_OK or MAKE_ERR_SYNTAX. */
static inline int mk_eval_cond(struct make_db *db, const char *kw, char *arg,
                               int line, int *val)
{
    char *s = arg;
    while (*s == ' ' || *s == '\t')
        s++;
    if (mk_streq(kw, "ifdef") || mk_streq(kw, "ifndef")) {
        char name[MK_VAL_MAX];
        if (mk_expand(db, s, name, (int)sizeof name, 0, 0, 0, 0, line)
                != MAKE_OK)
            return MAKE_ERR_SYNTAX;
        char *nm = mk_trim(name);
        int def = 0;
        struct mk_var *v = mk_find_var(db, nm);
        if (v != 0) {
            char tmp[MK_VAL_MAX];
            if (v->immediate)
                mk_copy(tmp, (int)sizeof tmp, v->value);
            else if (mk_expand(db, v->value, tmp, (int)sizeof tmp, 0, 0, 0,
                               0, line) != MAKE_OK)
                return MAKE_ERR_SYNTAX;
            def = tmp[0] != '\0';
        }
        if (mk_streq(kw, "ifndef"))
            def = !def;
        *val = def;
        return MAKE_OK;
    }
    int neg = mk_streq(kw, "ifneq");
    char a[MK_VAL_MAX], b[MK_VAL_MAX];
    char lhs[MK_VAL_MAX], rhs[MK_VAL_MAX];
    if (*s == '(') {
        s++;
        int depth = 1, end = -1, comma = -1, quote = 0;
        for (int i = 0; s[i]; i++) {
            char ch = s[i];
            if (quote) {
                if (ch == quote)
                    quote = 0;
                continue;
            }
            if (ch == '"' || ch == '\'') {
                quote = ch;
                continue;
            }
            if (ch == '(') {
                depth++;
            } else if (ch == ')') {
                depth--;
                if (depth == 0) {
                    end = i;
                    break;
                }
            } else if (ch == ',' && depth == 1 && comma < 0) {
                comma = i;
            }
        }
        if (end < 0 || comma < 0) {
            mk_seterr(db, line, "malformed conditional");
            return MAKE_ERR_SYNTAX;
        }
        int al = 0;
        for (int i = 0; i < comma && al < (int)sizeof a - 1; i++)
            a[al++] = s[i];
        a[al] = '\0';
        int bl = 0;
        for (int i = comma + 1; i < end && bl < (int)sizeof b - 1; i++)
            b[bl++] = s[i];
        b[bl] = '\0';
    } else if (*s == '"' || *s == '\'') {
        char q = *s++;
        int al = 0;
        while (*s && *s != q && al < (int)sizeof a - 1)
            a[al++] = *s++;
        a[al] = '\0';
        if (*s != q) {
            mk_seterr(db, line, "malformed conditional");
            return MAKE_ERR_SYNTAX;
        }
        s++;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s != '"' && *s != '\'') {
            mk_seterr(db, line, "malformed conditional");
            return MAKE_ERR_SYNTAX;
        }
        q = *s++;
        int bl = 0;
        while (*s && *s != q && bl < (int)sizeof b - 1)
            b[bl++] = *s++;
        b[bl] = '\0';
    } else {
        mk_seterr(db, line, "malformed conditional");
        return MAKE_ERR_SYNTAX;
    }
    char *ap = mk_trim(a);
    char *bp = mk_trim(b);
    if (mk_expand(db, ap, lhs, (int)sizeof lhs, 0, 0, 0, 0, line) != MAKE_OK)
        return MAKE_ERR_SYNTAX;
    if (mk_expand(db, bp, rhs, (int)sizeof rhs, 0, 0, 0, 0, line) != MAKE_OK)
        return MAKE_ERR_SYNTAX;
    int eq = mk_streq(lhs, rhs);
    *val = neg ? !eq : eq;
    return MAKE_OK;
}

static inline int mk_parse_inner(struct make_db *db, const char *text,
                                 unsigned long len, int inc_depth)
{
    struct mk_cursor cur;
    cur.s = text;
    cur.len = len;
    cur.pos = 0;
    cur.line = 0;

    char raw[520];
    char logical[MK_CMD_MAX];
    int cur_targets[MK_MAX_TARGETS];
    int cur_n = 0;
    int cur_pat = -1;
    struct mk_cond cond[MK_MAX_CONDS];
    int cd = 0;
    int def_open = 0, def_skip = 0, def_depth = 0, deflen = 0;
    int def_override = 0;
    char defbuf[MK_VAL_MAX];
    char defname[MK_NAME_MAX], defop[4];
    defbuf[0] = '\0';
    defname[0] = '\0';
    defop[0] = '='; defop[1] = '\0';

    for (;;) {
        char phys[520];
        int r = mk_next_phys(&cur, phys, (int)sizeof phys);
        if (r == 0)
            break;
        int line = cur.line;
        int active = cd == 0 ? 1 : cond[cd - 1].active;
        if (def_open || def_skip) {
            if (r < 0) {
                mk_seterr(db, line, "line too long");
                return MAKE_ERR_SYNTAX;
            }
            char tdb[520];
            mk_copy(tdb, (int)sizeof tdb, phys);
            char *tq = mk_trim(tdb);
            int inner_def = 0, is_end = 0;
            if (phys[0] != '\t') {
                if (mk_streq(tq, "endef"))
                    is_end = 1;
                else if (mk_streq(tq, "define") || mk_starts(tq, "define ") ||
                         mk_starts(tq, "define\t"))
                    inner_def = 1;
            }
            if (inner_def) {
                def_depth++;
                if (def_open && mk_def_line(defbuf, (int)sizeof defbuf,
                                            &deflen, phys) != 0) {
                    mk_seterr(db, line, "define body too long");
                    return MAKE_ERR_SYNTAX;
                }
                continue;
            }
            if (is_end) {
                def_depth--;
                if (def_depth > 0) {
                    if (def_open && mk_def_line(defbuf, (int)sizeof defbuf,
                                                &deflen, phys) != 0) {
                        mk_seterr(db, line, "define body too long");
                        return MAKE_ERR_SYNTAX;
                    }
                    continue;
                }
                if (def_open) {
                    struct mk_var *v = mk_find_var(db, defname);
                    int skip = mk_streq(defop, "?=") && v != 0;
                    if (!def_override && v != 0 &&
                        (v->origin == MK_ORIGIN_CMDLINE ||
                         v->origin == MK_ORIGIN_OVERRIDE))
                        skip = 1;
                    if (!skip) {
                        if (v == 0) {
                            if (db->var_count >= MK_MAX_VARS) {
                                mk_seterr(db, line, "too many variables");
                                return MAKE_ERR_SYNTAX;
                            }
                            v = &db->vars[db->var_count++];
                            mk_copy(v->name, (int)sizeof v->name, defname);
                            v->value[0] = '\0';
                            v->immediate = 0;
                        }
                        v->origin = def_override ? MK_ORIGIN_OVERRIDE
                                                 : MK_ORIGIN_FILE;
                        if (mk_streq(defop, ":=")) {
                            char tmp[MK_VAL_MAX];
                            if (mk_expand(db, defbuf, tmp, (int)sizeof tmp,
                                          0, 0, 0, 0, line) != MAKE_OK)
                                return MAKE_ERR_SYNTAX;
                            mk_copy(v->value, (int)sizeof v->value, tmp);
                            v->immediate = 1;
                        } else if (mk_streq(defop, "+=")) {
                            if (v->immediate) {
                                char tmp[MK_VAL_MAX];
                                if (mk_expand(db, defbuf, tmp, (int)sizeof tmp,
                                              0, 0, 0, 0, line) != MAKE_OK)
                                    return MAKE_ERR_SYNTAX;
                                if (v->value[0] != '\0')
                                    mk_append(v->value, (int)sizeof v->value, " ");
                                mk_append(v->value, (int)sizeof v->value, tmp);
                            } else {
                                if (v->value[0] != '\0')
                                    mk_append(v->value, (int)sizeof v->value, " ");
                                mk_append(v->value, (int)sizeof v->value, defbuf);
                            }
                        } else {
                            mk_copy(v->value, (int)sizeof v->value, defbuf);
                            v->immediate = 0;
                        }
                    }
                }
                def_open = 0;
                def_skip = 0;
                def_override = 0;
                def_depth = 0;
                deflen = 0;
                defbuf[0] = '\0';
                continue;
            }
            if (def_open && mk_def_line(defbuf, (int)sizeof defbuf,
                                        &deflen, phys) != 0) {
                mk_seterr(db, line, "define body too long");
                return MAKE_ERR_SYNTAX;
            }
            continue;
        }
        if (r < 0) {
            if (active) {
                mk_seterr(db, line, "line too long");
                return MAKE_ERR_SYNTAX;
            }
            continue;
        }
        if (phys[0] == '\t') {
            if (!active)
                continue;
            if (cur_n == 0 && cur_pat < 0) {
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
            if (cur_pat >= 0) {
                struct mk_pattern *pr = &db->patterns[cur_pat];
                if (pr->recipe_count >= MK_MAX_RECIPES) {
                    mk_seterr(db, line, "too many recipe lines for target");
                    return MAKE_ERR_SYNTAX;
                }
                if (cl >= MK_RECIPE_MAX - 1) {
                    mk_seterr(db, line, "recipe line too long");
                    return MAKE_ERR_SYNTAX;
                }
                mk_copy(pr->recipes[pr->recipe_count], MK_RECIPE_MAX, cmd);
                pr->recipe_count++;
                continue;
            }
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

        /* `override` prefix for variable assignments and define (GNU make):
         * it wins over command-line variables and $(origin) reports it. */
        int override_line = 0;
        if (mk_streq(p, "override") || mk_starts(p, "override ") ||
            mk_starts(p, "override\t")) {
            override_line = 1;
            p = mk_trim(p + 8);
            if (*p == '\0') {
                mk_seterr(db, line, "missing variable name after override");
                return MAKE_ERR_SYNTAX;
            }
        }

        /* define NAME [op] ... endef (also skipped inside false branches) */
        if (mk_streq(p, "define") || mk_starts(p, "define ") ||
                mk_starts(p, "define\t")) {
            if (!active) {
                def_skip = 1;
                def_depth = 1;
                continue;
            }
            char hdr[MK_NAME_MAX + 8];
            mk_copy(hdr, (int)sizeof hdr, p + 6);
            char *hs = mk_trim(hdr);
            char *sp = hs;
            while (*sp && !mk_isspace(*sp))
                sp++;
            if (*hs == '\0') {
                mk_seterr(db, line, "missing variable name");
                return MAKE_ERR_SYNTAX;
            }
            if (*sp)
                *sp++ = '\0';
            char *rest = mk_trim(sp);
            char op[4];
            op[0] = '='; op[1] = '\0';
            if (rest[0] == '\0') {
                /* allow `define NAME :=` and `define NAME:=` */
                int nl = 0;
                while (hs[nl])
                    nl++;
                if (nl >= 2 && (mk_streq(hs + nl - 2, ":=") ||
                                mk_streq(hs + nl - 2, "?=") ||
                                mk_streq(hs + nl - 2, "+="))) {
                    op[0] = hs[nl - 2]; op[1] = '='; op[2] = '\0';
                    hs[nl - 2] = '\0';
                } else if (nl >= 1 && hs[nl - 1] == '=') {
                    hs[nl - 1] = '\0';
                }
            } else if (mk_streq(rest, ":=") || mk_streq(rest, "?=") ||
                       mk_streq(rest, "+=") || mk_streq(rest, "=")) {
                mk_copy(op, (int)sizeof op, rest);
            } else {
                mk_seterr(db, line, "bad define syntax");
                return MAKE_ERR_SYNTAX;
            }
            if (hs[0] == '\0') {
                mk_seterr(db, line, "missing variable name");
                return MAKE_ERR_SYNTAX;
            }
            for (int k = 0; hs[k]; k++) {
                if (mk_isspace(hs[k])) {
                    mk_seterr(db, line, "invalid variable name");
                    return MAKE_ERR_SYNTAX;
                }
            }
            /* GNU make expands the variable name: define $(NAME) ... */
            char expname[MK_NAME_MAX];
            if (hs[0] == '$') {
                if (mk_expand(db, hs, expname, (int)sizeof expname,
                              0, 0, 0, 0, line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                if (expname[0] == '\0') {
                    mk_seterr(db, line, "missing variable name");
                    return MAKE_ERR_SYNTAX;
                }
                for (int k = 0; expname[k]; k++) {
                    if (mk_isspace(expname[k])) {
                        mk_seterr(db, line, "invalid variable name");
                        return MAKE_ERR_SYNTAX;
                    }
                }
                mk_copy(hs, (int)sizeof hdr, expname);
            }
            mk_copy(defname, (int)sizeof defname, hs);
            mk_copy(defop, (int)sizeof defop, op);
            defbuf[0] = '\0';
            deflen = 0;
            def_open = 1;
            def_override = override_line;
            def_skip = 0;
            def_depth = 1;
            continue;
        }
        if (mk_streq(p, "endef")) {
            if (active) {
                mk_seterr(db, line, "endef without define");
                return MAKE_ERR_SYNTAX;
            }
            continue;
        }

        /* conditional directives */
        {
            char kw[16];
            int ki = 0, q = 0;
            while (((p[q] >= 'a' && p[q] <= 'z') || p[q] == '-') && ki < 15)
                kw[ki++] = p[q++];
            kw[ki] = '\0';
            int is_if = (mk_streq(kw, "ifeq") || mk_streq(kw, "ifneq") ||
                         mk_streq(kw, "ifdef") || mk_streq(kw, "ifndef")) &&
                        (p[q] == ' ' || p[q] == '\t' || p[q] == '(' ||
                         p[q] == '"' || p[q] == '\'');
            int is_else = mk_streq(kw, "else") && (p[q] == '\0' || p[q] == ' ' || p[q] == '\t');
            int is_endif = mk_streq(kw, "endif") && (p[q] == '\0' || p[q] == ' ' || p[q] == '\t');
            if (is_if) {
                if (cd >= MK_MAX_CONDS) {
                    mk_seterr(db, line, "too many nested conditionals");
                    return MAKE_ERR_SYNTAX;
                }
                int parent = cd == 0 ? 1 : cond[cd - 1].active;
                int v = 0;
                if (parent) {
                    int cr = mk_eval_cond(db, kw, p + q, line, &v);
                    if (cr != MAKE_OK)
                        return cr;
                }
                cond[cd].parent = parent;
                cond[cd].taken = parent && v;
                cond[cd].active = parent && v;
                cd++;
                /* keep cur_n/cur_pat: a conditional may wrap recipe lines */
                continue;
            }
            if (is_else) {
                if (cd == 0) {
                    mk_seterr(db, line, "else without if");
                    return MAKE_ERR_SYNTAX;
                }
                if (cond[cd - 1].taken)
                    cond[cd - 1].active = 0;
                else {
                    cond[cd - 1].active = cond[cd - 1].parent;
                    cond[cd - 1].taken = cond[cd - 1].parent;
                }
                continue;
            }
            if (is_endif) {
                if (cd == 0) {
                    mk_seterr(db, line, "endif without if");
                    return MAKE_ERR_SYNTAX;
                }
                cd--;
                continue;
            }
            if (!active)
                continue;

            /* include / -include */
            int is_inc = (mk_streq(kw, "include") || mk_streq(kw, "-include")) &&
                         (p[q] == ' ' || p[q] == '\t');
            if (is_inc) {
                int quiet = kw[0] == '-';
                char list[MK_VAL_MAX];
                if (mk_expand(db, p + q, list, (int)sizeof list, 0, 0, 0, 0,
                              line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                const char *lp = list;
                char w[128];
                while (mk_word_next(&lp, w, (int)sizeof w)) {
                    if (inc_depth >= MK_INC_DEPTH) {
                        mk_seterr(db, line, "include nested too deeply");
                        return MAKE_ERR_SYNTAX;
                    }
                    if (!db->host || !db->host->read_fn) {
                        if (quiet)
                            continue;
                        mk_seterr(db, line, "cannot read included file");
                        return MAKE_ERR_SYNTAX;
                    }
                    char inc[MK_INC_MAX];
                    int ilen = 0;
                    if (db->host->read_fn(db->host->ctx, w, inc,
                                          (int)sizeof inc, &ilen) != 0) {
                        if (quiet)
                            continue;
                        char msg[MK_ERR_MAX];
                        mk_copy(msg, (int)sizeof msg, "cannot read included file ");
                        mk_append(msg, (int)sizeof msg, w);
                        mk_seterr(db, line, msg);
                        return MAKE_ERR_SYNTAX;
                    }
                    int ir = mk_parse_inner(db, inc, (unsigned long)ilen,
                                            inc_depth + 1);
                    if (ir != MAKE_OK) {
                        mk_seterr(db, line, db->err);
                        return ir;
                    }
                }
                cur_n = 0;
                cur_pat = -1;
                continue;
            }
        }

        /* standalone $(...) / ${...} line (eval, foreach of eval...): when it
         * expands to nothing or only whitespace, the line disappears. */
        if (p[0] == '$' && (p[1] == '(' || p[1] == '{')) {
            int open = p[1];
            int close = open == '(' ? ')' : '}';
            int d = 0, last = -1;
            for (int i = 0; p[i]; i++) {
                if (p[i] == open)
                    d++;
                else if (p[i] == close) {
                    d--;
                    if (d == 0) {
                        last = i;
                        break;
                    }
                }
            }
            if (last >= 0 && p[last + 1] == '\0') {
                char tmp[MK_CMD_MAX];
                tmp[0] = '\0';
                if (mk_expand(db, p, tmp, (int)sizeof tmp, 0, 0, 0, 0,
                              line) != MAKE_OK)
                    return MAKE_ERR_SYNTAX;
                char *tp = mk_trim(tmp);
                if (*tp == '\0')
                    continue;
            }
        }

        /* find first '=' and first ':' */
        int eq = -1, colon = -1;
        for (int i = 0; p[i]; i++) {
            if (p[i] == '#')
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
            cur_pat = -1;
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
            if (v != 0 && v->origin == MK_ORIGIN_CMDLINE && !override_line)
                continue;
            if (v != 0 && v->origin == MK_ORIGIN_OVERRIDE && !override_line)
                continue;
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
                v->origin = MK_ORIGIN_FILE;
            }
            v->origin = override_line ? MK_ORIGIN_OVERRIDE : MK_ORIGIN_FILE;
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
        /* grouped targets: `a b &: deps` (the '&' sits before ':') */
        int grouped = colon > 0 && p[colon - 1] == '&';
        char lhs_raw[512], rhs_raw[512], inline_rec[MK_RECIPE_MAX];
        inline_rec[0] = '\0';
        int cl = colon - (grouped ? 1 : 0);
        if (cl >= (int)sizeof lhs_raw)
            cl = (int)sizeof lhs_raw - 1;
        for (int i = 0; i < cl; i++)
            lhs_raw[i] = p[i];
        lhs_raw[cl] = '\0';
        mk_copy(rhs_raw, (int)sizeof rhs_raw, p + colon + 1);
        /* inline recipe after an unquoted ';' on a rule line */
        {
            int semi = -1;
            for (int i = 0; rhs_raw[i]; i++) {
                if (rhs_raw[i] == ';') {
                    semi = i;
                    break;
                }
            }
            if (semi >= 0) {
                char *ir = mk_trim(rhs_raw + semi + 1);
                mk_copy(inline_rec, (int)sizeof inline_rec, ir);
                rhs_raw[semi] = '\0';
            }
        }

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

        /* collect rhs words: normal prerequisites then order-only after '|' */
        char rwords[MK_MAX_DEPS][MK_NAME_MAX];
        char owords[MK_MAX_DEPS][MK_NAME_MAX];
        int rn = 0, on = 0;
        int rp = 0;
        int in_order = 0;
        while (rhs[rp]) {
            while (rhs[rp] && mk_isspace(rhs[rp]))
                rp++;
            if (!rhs[rp])
                break;
            int ws = rp;
            while (rhs[rp] && !mk_isspace(rhs[rp]))
                rp++;
            int wl = rp - ws;
            if (wl == 1 && rhs[ws] == '|' && !in_order) {
                in_order = 1;
                continue;
            }
            if (wl >= MK_NAME_MAX)
                wl = MK_NAME_MAX - 1;
            if (in_order) {
                if (on >= MK_MAX_DEPS) {
                    mk_seterr(db, line, "too many order-only prerequisites");
                    return MAKE_ERR_SYNTAX;
                }
                for (int k = 0; k < wl; k++)
                    owords[on][k] = rhs[ws + k];
                owords[on][wl] = '\0';
                on++;
            } else {
                if (rn >= MK_MAX_DEPS) {
                    mk_seterr(db, line, "too many prerequisites");
                    return MAKE_ERR_SYNTAX;
                }
                for (int k = 0; k < wl; k++)
                    rwords[rn][k] = rhs[ws + k];
                rwords[rn][wl] = '\0';
                rn++;
            }
        }

        if (ln == 1 && mk_streq(lwords[0], ".PHONY")) {
            for (int k = 0; k < rn; k++)
                mk_mark_phony(db, rwords[k]);
            cur_n = 0;
            cur_pat = -1;
            continue;
        }
        if (lwords[0][0] == '.' && ln == 1
                && !mk_streq(lwords[0], ".PHONY")) {
            /* unsupported special target: ignore silently (e.g. .SUFFIXES) */
            cur_n = 0;
            cur_pat = -1;
            continue;
        }

        /* pattern rule (a '%' in the target name) */
        int has_pct = 0;
        for (int k = 0; k < ln; k++)
            for (int c = 0; lwords[k][c]; c++)
                if (lwords[k][c] == '%')
                    has_pct = 1;
        if (has_pct) {
            if (ln != 1) {
                mk_seterr(db, line, "pattern rule needs one target");
                return MAKE_ERR_SYNTAX;
            }
            if (db->pattern_count >= MK_MAX_PATTERNS) {
                mk_seterr(db, line, "too many pattern rules");
                return MAKE_ERR_SYNTAX;
            }
            struct mk_pattern *pr = &db->patterns[db->pattern_count];
            mk_copy(pr->target, (int)sizeof pr->target, lwords[0]);
            pr->dep_count = 0;
            for (int d = 0; d < rn && d < MK_MAX_DEPS; d++)
                mk_copy(pr->deps[pr->dep_count++], MK_NAME_MAX, rwords[d]);
            pr->odep_count = 0;
            for (int d = 0; d < on && d < MK_MAX_DEPS; d++)
                mk_copy(pr->odeps[pr->odep_count++], MK_NAME_MAX, owords[d]);
            pr->recipe_count = 0;
            if (inline_rec[0] != '\0')
                mk_copy(pr->recipes[pr->recipe_count++], MK_RECIPE_MAX, inline_rec);
            cur_pat = db->pattern_count++;
            cur_n = 0;
            continue;
        }

        cur_pat = -1;
        cur_n = 0;
        int gid = grouped ? ++db->group_next : 0;
        for (int k = 0; k < ln; k++) {
            int idx = mk_ensure_target(db, lwords[k], line);
            if (idx < 0)
                return MAKE_ERR_SYNTAX;
            struct mk_target *t = &db->targets[idx];
            if (gid != 0)
                t->group = gid;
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
            for (int d = 0; d < on; d++) {
                int dup = 0;
                for (int e = 0; e < t->odep_count; e++)
                    if (mk_streq(t->odeps[e], owords[d]))
                        dup = 1;
                if (!dup) {
                    if (t->odep_count >= MK_MAX_DEPS) {
                        mk_seterr(db, line, "too many prerequisites for target");
                        return MAKE_ERR_SYNTAX;
                    }
                    mk_copy(t->odeps[t->odep_count], MK_NAME_MAX, owords[d]);
                    t->odep_count++;
                }
            }
            if (inline_rec[0] != '\0') {
                if (t->recipe_count >= MK_MAX_RECIPES) {
                    mk_seterr(db, line, "too many recipe lines for target");
                    return MAKE_ERR_SYNTAX;
                }
                mk_copy(t->recipes[t->recipe_count++], MK_RECIPE_MAX,
                        inline_rec);
            }
            if (cur_n < 4)
                cur_targets[cur_n++] = idx;
        }
    }
    if (cd != 0) {
        mk_seterr(db, cur.line, "missing endif");
        return MAKE_ERR_SYNTAX;
    }
    if (def_open || def_skip) {
        mk_seterr(db, cur.line, "missing endef");
        return MAKE_ERR_SYNTAX;
    }
    return MAKE_OK;
}

static inline int mk_parse_host(struct make_db *db, const char *text,
                                unsigned long len, const struct mk_host *host)
{
    mk_init(db);
    db->host = host;
    return mk_parse_inner(db, text, len, 0);
}

static inline int mk_parse(struct make_db *db, const char *text,
                           unsigned long len)
{
    return mk_parse_host(db, text, len, 0);
}

/* ---- implicit rule search ---- */
/* Try pattern rules to build `name`; returns the target index or -1. */
static inline int mk_try_implicit(struct make_db *db, const char *name,
                                  const struct make_io *io, int depth)
{
    if (depth > 4)
        return -1;
    for (int p = 0; p < db->pattern_count; p++) {
        struct mk_pattern *pr = &db->patterns[p];
        if (pr->recipe_count == 0)
            continue;
        char stem[MK_NAME_MAX];
        if (!mk_percent_match(pr->target, name, stem, (int)sizeof stem, 1))
            continue;
        char deps[MK_MAX_DEPS][MK_NAME_MAX];
        int dn = pr->dep_count;
        int ok = 1;
        for (int d = 0; d < dn; d++) {
            mk_percent_subst(pr->deps[d], stem, deps[d], MK_NAME_MAX);
            if (mk_find_target(db, deps[d]) >= 0)
                continue;
            long long mt = 0;
            int exists = 0;
            if (io->stat_fn &&
                    io->stat_fn(io->ctx, deps[d], &mt, &exists) == 0 && exists)
                continue;
            if (depth < 4 && mk_try_implicit(db, deps[d], io, depth + 1) >= 0)
                continue;
            ok = 0;
            break;
        }
        if (!ok)
            continue;
        int idx = mk_ensure_target(db, name, 0);
        if (idx < 0)
            return -1;
        struct mk_target *t = &db->targets[idx];
        mk_copy(t->stem, (int)sizeof t->stem, stem);
        for (int d = 0; d < dn; d++) {
            int dup = 0;
            for (int e = 0; e < t->dep_count; e++)
                if (mk_streq(t->deps[e], deps[d]))
                    dup = 1;
            if (dup)
                continue;
            if (t->dep_count >= MK_MAX_DEPS)
                return -1;
            mk_copy(t->deps[t->dep_count], MK_NAME_MAX, deps[d]);
            t->dep_count++;
        }
        char odeps[MK_MAX_DEPS][MK_NAME_MAX];
        int odn = pr->odep_count;
        for (int d = 0; d < odn; d++) {
            mk_percent_subst(pr->odeps[d], stem, odeps[d], MK_NAME_MAX);
            int dup = 0;
            for (int e = 0; e < t->odep_count; e++)
                if (mk_streq(t->odeps[e], odeps[d]))
                    dup = 1;
            if (dup)
                continue;
            if (t->odep_count >= MK_MAX_DEPS)
                return -1;
            mk_copy(t->odeps[t->odep_count], MK_NAME_MAX, odeps[d]);
            t->odep_count++;
        }
        t->recipe_count = 0;
        for (int r = 0; r < pr->recipe_count && r < MK_MAX_RECIPES; r++)
            mk_copy(t->recipes[t->recipe_count++], MK_RECIPE_MAX,
                    pr->recipes[r]);
        return idx;
    }
    return -1;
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
        if (di < 0)
            di = mk_try_implicit(db, t->deps[d], io, 0);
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
    /* Order-only prerequisites are built but never force a rebuild. */
    for (int d = 0; d < t->odep_count; d++) {
        int di = mk_find_target(db, t->odeps[d]);
        if (di < 0)
            di = mk_try_implicit(db, t->odeps[d], io, 0);
        if (di >= 0) {
            int r = mk_build(ex, di, did_work);
            if (r != MAKE_OK)
                return r;
        } else {
            long long mt = 0;
            int exists = 0;
            if (!io->stat_fn || io->stat_fn(io->ctx, t->odeps[d], &mt, &exists) != 0) {
                mk_io_err(io, "make: cannot stat '", t->odeps[d], "'");
                return MAKE_ERR_IO;
            }
            if (!exists) {
                char msg[320];
                mk_copy(msg, (int)sizeof msg, "make: *** No rule to make target '");
                mk_append(msg, (int)sizeof msg, t->odeps[d]);
                mk_append(msg, (int)sizeof msg, "', needed by '");
                mk_append(msg, (int)sizeof msg, t->name);
                mk_append(msg, (int)sizeof msg, "'.  Stop.");
                if (io->err_fn)
                    io->err_fn(io->ctx, msg);
                return MAKE_ERR_NORULE;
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

    char saved_stem[MK_NAME_MAX];
    mk_copy(saved_stem, (int)sizeof saved_stem, db->cur_stem);
    mk_copy(db->cur_stem, (int)sizeof db->cur_stem, t->stem);
    char obar[MK_DEPS_JOIN];
    obar[0] = '\0';
    for (int d = 0; d < t->odep_count; d++) {
        if (d > 0)
            mk_append(obar, (int)sizeof obar, " ");
        mk_append(obar, (int)sizeof obar, t->odeps[d]);
    }
    mk_copy(db->cur_obar, (int)sizeof db->cur_obar, obar);

    for (int r = 0; r < t->recipe_count; r++) {
        char cmd[MK_CMD_MAX];
        if (mk_expand(db, t->recipes[r], cmd, (int)sizeof cmd, t->name, lt,
                      caret, 0, db->err_line) != MAKE_OK) {
            mk_io_err(io, "make: ", db->err, NULL);
            mk_copy(db->cur_stem, (int)sizeof db->cur_stem, saved_stem);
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
        if ((!silent && !io->silent) || io->dry_run) {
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
            mk_copy(db->cur_stem, (int)sizeof db->cur_stem, saved_stem);
            return MAKE_ERR_CMD;
        }
        *did_work = 1;
    }
    mk_copy(db->cur_stem, (int)sizeof db->cur_stem, saved_stem);
    db->cur_obar[0] = '\0';
    ex->state[idx] = 2;
    if (t->group != 0) {
        /* grouped targets: one recipe run satisfies every member */
        for (int i = 0; i < db->target_count; i++)
            if (db->targets[i].group == t->group)
                ex->state[i] = 2;
    }
    return MAKE_OK;
}

/* ---- parallel scheduler (-j N, -k, 0.1.673) ----
 *
 * State per target: PS_NEW 0 (not reached), 1 (to prepare), 2 (waiting for
 * prerequisites), 3 (recipe ready / next line to start), 4 (one command line
 * running in a slot), 5 (done), 6 (failed), 7 (waiting for another member of
 * the same grouped target).  The scheduler never recurses: each loop pass
 * prepares new targets, checks prerequisites, starts recipe lines in free
 * slots and waits for one completion.  Only the main loop touches db, so
 * expansion ($@, $*, $|) stays safe; commands run in child processes started
 * by job_start_fn.  Output and echoed command lines are collected per target
 * and flushed as one block when the target finishes.  On the first error
 * without -k, job_abort_fn kills and reaps the running children. */
enum {
    MK_PS_NEW = 0, MK_PS_PREP = 1, MK_PS_WAIT = 2, MK_PS_READY = 3,
    MK_PS_RUN = 4, MK_PS_DONE = 5, MK_PS_FAIL = 6, MK_PS_GROUP = 7
};

struct mk_par_state {
    int dep_idx[MK_MAX_TARGETS][MK_MAX_DEPS];
    int odep_idx[MK_MAX_TARGETS][MK_MAX_DEPS];
    unsigned char pstate[MK_MAX_TARGETS];
    unsigned char did[MK_MAX_TARGETS];
    int recipe_pos[MK_MAX_TARGETS];
    int out_len[MK_MAX_TARGETS];
    int slot_target[MK_MAX_JOBS];
    int slot_ignore[MK_MAX_JOBS];
    int slot_token[MK_MAX_JOBS];
    int running;
    int jobs;
    int keep_going;
    char out[MK_MAX_TARGETS][MK_PAR_OUT_MAX];
};

static struct mk_par_state mk_par;

static inline int mk_slen(const char *s)
{
    int n = 0;
    while (s && s[n])
        n++;
    return n;
}

static inline void mk_par_out_add(int idx, const char *s, int len)
{
    if (len < 0)
        len = mk_slen(s);
    int room = MK_PAR_OUT_MAX - 1 - mk_par.out_len[idx];
    if (room <= 0)
        return;
    if (len > room)
        len = room;
    for (int i = 0; i < len; i++)
        mk_par.out[idx][mk_par.out_len[idx] + i] = s[i];
    mk_par.out_len[idx] += len;
    mk_par.out[idx][mk_par.out_len[idx]] = '\0';
}

static inline void mk_par_out_str(int idx, const char *s)
{
    mk_par_out_add(idx, s, -1);
}

static inline void mk_par_flush(const struct make_io *io, int idx)
{
    if (mk_par.out_len[idx] > 0) {
        mk_io_out(io, mk_par.out[idx]);
        mk_par.out_len[idx] = 0;
        mk_par.out[idx][0] = '\0';
    }
}

static inline void mk_par_mark_new(struct make_db *db, int old_count)
{
    for (int i = old_count; i < db->target_count && i < MK_MAX_TARGETS; i++)
        if (mk_par.pstate[i] == MK_PS_NEW)
            mk_par.pstate[i] = MK_PS_PREP;
}

static inline void mk_par_fail_group(struct make_db *db, int idx)
{
    int g = db->targets[idx].group;
    mk_par.pstate[idx] = MK_PS_FAIL;
    if (g == 0)
        return;
    for (int i = 0; i < db->target_count; i++)
        if (i != idx && db->targets[i].group == g &&
                mk_par.pstate[i] == MK_PS_GROUP)
            mk_par.pstate[i] = MK_PS_FAIL;
}

static inline void mk_par_done_group(struct make_db *db, int idx)
{
    int g = db->targets[idx].group;
    mk_par.pstate[idx] = MK_PS_DONE;
    if (g == 0)
        return;
    for (int i = 0; i < db->target_count; i++)
        if (i != idx && db->targets[i].group == g &&
                mk_par.pstate[i] != MK_PS_DONE &&
                mk_par.pstate[i] != MK_PS_FAIL)
            mk_par.pstate[i] = MK_PS_DONE;
}

static inline int mk_run_parallel(struct make_db *db, const struct make_io *io,
                                  const char *const *goals, int ngoals)
{
    struct mk_par_state *ps = &mk_par;
    for (int i = 0; i < MK_MAX_TARGETS; i++) {
        ps->pstate[i] = MK_PS_NEW;
        ps->did[i] = 0;
        ps->recipe_pos[i] = 0;
        ps->out_len[i] = 0;
        ps->out[i][0] = '\0';
        for (int d = 0; d < MK_MAX_DEPS; d++) {
            ps->dep_idx[i][d] = -1;
            ps->odep_idx[i][d] = -1;
        }
    }
    for (int s = 0; s < MK_MAX_JOBS; s++) {
        ps->slot_target[s] = -1;
        ps->slot_ignore[s] = 0;
        ps->slot_token[s] = 0;
    }
    ps->running = 0;
    ps->jobs = io->job_limit;
    if (ps->jobs < 1)
        ps->jobs = 1;
    if (ps->jobs > MK_MAX_JOBS)
        ps->jobs = MK_MAX_JOBS;
    ps->keep_going = io->keep_going;

    int err = MAKE_OK;
    int aborting = 0;
    int goal_idx[MK_MAX_TARGETS];
    int ngoal_idx = 0;

    if (ngoals == 0) {
        if (db->default_index < 0) {
            mk_io_err(io, "make: *** No targets specified and no makefile found.  Stop.",
                      NULL, NULL);
            return MAKE_ERR_NORULE;
        }
        int idx = db->default_index;
        ps->pstate[idx] = MK_PS_PREP;
        goal_idx[ngoal_idx++] = idx;
    } else {
        for (int g = 0; g < ngoals; g++) {
            const char *name = goals[g];
            int idx = mk_find_target(db, name);
            if (idx < 0)
                idx = mk_try_implicit(db, name, io, 0);
            if (idx < 0) {
                long long mt = 0;
                int exists = 0;
                if (io->stat_fn && io->stat_fn(io->ctx, name, &mt, &exists) == 0
                        && exists) {
                    char msg[256];
                    msg[0] = '\0';
                    mk_append(msg, (int)sizeof msg, "make: Nothing to be done for '");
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
                if (err == MAKE_OK)
                    err = MAKE_ERR_NORULE;
                if (!ps->keep_going)
                    return MAKE_ERR_NORULE;
                continue;
            }
            if (ps->pstate[idx] == MK_PS_NEW)
                ps->pstate[idx] = MK_PS_PREP;
            goal_idx[ngoal_idx++] = idx;
        }
    }

    for (;;) {
        int progress = 0;
        int token_busy = 0;

        /* Prepare targets and advance those whose prerequisites are done. */
        for (int i = 0; i < db->target_count; i++) {
            if (ps->pstate[i] == MK_PS_PREP) {
                struct mk_target *t = &db->targets[i];
                int bad = 0;
                int bad_code = MAKE_OK;
                for (int d = 0; d < t->dep_count; d++) {
                    int di = mk_find_target(db, t->deps[d]);
                    if (di < 0) {
                        int old = db->target_count;
                        di = mk_try_implicit(db, t->deps[d], io, 0);
                        mk_par_mark_new(db, old);
                    }
                    if (di >= 0) {
                        ps->dep_idx[i][d] = di;
                        if (ps->pstate[di] == MK_PS_NEW)
                            ps->pstate[di] = MK_PS_PREP;
                    } else {
                        long long mt = 0;
                        int exists = 0;
                        if (!io->stat_fn ||
                                io->stat_fn(io->ctx, t->deps[d], &mt, &exists) != 0) {
                            mk_io_err(io, "make: cannot stat '", t->deps[d], "'");
                            bad = 1;
                            bad_code = MAKE_ERR_IO;
                        } else if (!exists) {
                            char msg[320];
                            mk_copy(msg, (int)sizeof msg,
                                    "make: *** No rule to make target '");
                            mk_append(msg, (int)sizeof msg, t->deps[d]);
                            mk_append(msg, (int)sizeof msg, "', needed by '");
                            mk_append(msg, (int)sizeof msg, t->name);
                            mk_append(msg, (int)sizeof msg, "'.  Stop.");
                            if (io->err_fn)
                                io->err_fn(io->ctx, msg);
                            bad = 1;
                            bad_code = MAKE_ERR_NORULE;
                        }
                    }
                    if (bad)
                        break;
                }
                if (!bad) {
                    for (int d = 0; d < t->odep_count; d++) {
                        int di = mk_find_target(db, t->odeps[d]);
                        if (di < 0) {
                            int old = db->target_count;
                            di = mk_try_implicit(db, t->odeps[d], io, 0);
                            mk_par_mark_new(db, old);
                        }
                        if (di >= 0) {
                            ps->odep_idx[i][d] = di;
                            if (ps->pstate[di] == MK_PS_NEW)
                                ps->pstate[di] = MK_PS_PREP;
                        } else {
                            long long mt = 0;
                            int exists = 0;
                            if (!io->stat_fn ||
                                    io->stat_fn(io->ctx, t->odeps[d], &mt, &exists) != 0) {
                                mk_io_err(io, "make: cannot stat '", t->odeps[d], "'");
                                bad = 1;
                                bad_code = MAKE_ERR_IO;
                            } else if (!exists) {
                                char msg[320];
                                mk_copy(msg, (int)sizeof msg,
                                        "make: *** No rule to make target '");
                                mk_append(msg, (int)sizeof msg, t->odeps[d]);
                                mk_append(msg, (int)sizeof msg, "', needed by '");
                                mk_append(msg, (int)sizeof msg, t->name);
                                mk_append(msg, (int)sizeof msg, "'.  Stop.");
                                if (io->err_fn)
                                    io->err_fn(io->ctx, msg);
                                bad = 1;
                                bad_code = MAKE_ERR_NORULE;
                            }
                        }
                        if (bad)
                            break;
                    }
                }
                if (bad) {
                    mk_par_fail_group(db, i);
                    if (err == MAKE_OK)
                        err = bad_code;
                    if (!ps->keep_going)
                        aborting = 1;
                } else {
                    ps->pstate[i] = MK_PS_WAIT;
                }
                progress = 1;
            }
            if (ps->pstate[i] == MK_PS_WAIT) {
                struct mk_target *t = &db->targets[i];
                int failed = 0, waiting = 0;
                for (int d = 0; d < t->dep_count; d++) {
                    int di = ps->dep_idx[i][d];
                    if (di < 0)
                        continue;
                    if (ps->pstate[di] == MK_PS_FAIL)
                        failed = 1;
                    else if (ps->pstate[di] != MK_PS_DONE)
                        waiting = 1;
                }
                for (int d = 0; d < t->odep_count; d++) {
                    int di = ps->odep_idx[i][d];
                    if (di < 0)
                        continue;
                    if (ps->pstate[di] == MK_PS_FAIL)
                        failed = 1;
                    else if (ps->pstate[di] != MK_PS_DONE)
                        waiting = 1;
                }
                if (failed) {
                    mk_par_fail_group(db, i);
                    if (err == MAKE_OK)
                        err = MAKE_ERR_CMD;
                    if (!ps->keep_going)
                        aborting = 1;
                    progress = 1;
                    continue;
                }
                if (waiting)
                    continue;

                /* All prerequisites are done: decide whether to rebuild. */
                long long tmtime = 0;
                int texists = 0;
                if (io->stat_fn)
                    (void)io->stat_fn(io->ctx, t->name, &tmtime, &texists);
                int need = t->phony ? 1 : !texists;
                if (!need) {
                    for (int d = 0; d < t->dep_count; d++) {
                        int di = ps->dep_idx[i][d];
                        if (di >= 0) {
                            if (db->targets[di].phony) {
                                need = 1;
                                break;
                            }
                            long long mt = 0;
                            int ex = 0;
                            if (io->stat_fn &&
                                    io->stat_fn(io->ctx, t->deps[d], &mt, &ex) == 0
                                    && ex && mt > tmtime) {
                                need = 1;
                                break;
                            }
                        } else {
                            long long mt = 0;
                            int ex = 0;
                            if (io->stat_fn &&
                                    io->stat_fn(io->ctx, t->deps[d], &mt, &ex) == 0
                                    && ex && mt > tmtime) {
                                need = 1;
                                break;
                            }
                        }
                    }
                }
                if (!need || t->recipe_count == 0) {
                    mk_par_done_group(db, i);
                    progress = 1;
                } else {
                    ps->recipe_pos[i] = 0;
                    ps->pstate[i] = MK_PS_READY;
                    progress = 1;
                }
            }
        }

        /* Start recipe lines while slots are free. */
        for (int i = 0; i < db->target_count && !aborting && !token_busy; i++) {
            while (ps->pstate[i] == MK_PS_READY) {
                if (ps->running >= ps->jobs)
                    break;
                struct mk_target *t = &db->targets[i];
                if (t->group != 0) {
                    int busy = 0, done = 0;
                    for (int j = 0; j < db->target_count; j++) {
                        if (j == i || db->targets[j].group != t->group)
                            continue;
                        if (ps->pstate[j] == MK_PS_RUN)
                            busy = 1;
                        if (ps->pstate[j] == MK_PS_DONE)
                            done = 1;
                    }
                    if (done) {
                        mk_par_done_group(db, i);
                        progress = 1;
                        break;
                    }
                    if (busy) {
                        ps->pstate[i] = MK_PS_GROUP;
                        progress = 1;
                        break;
                    }
                }
                if (ps->recipe_pos[i] >= t->recipe_count) {
                    mk_par_done_group(db, i);
                    mk_par_flush(io, i);
                    progress = 1;
                    break;
                }
                int slot = -1;
                for (int s = 0; s < ps->jobs; s++)
                    if (ps->slot_target[s] < 0) {
                        slot = s;
                        break;
                    }
                if (slot < 0)
                    break;
                int got_token = 0;
                if (io->token_acquire_fn) {
                    if (io->token_acquire_fn(io->ctx) != 0) {
                        token_busy = 1;
                        break;
                    }
                    got_token = 1;
                }
                char cmd[MK_CMD_MAX];
                char caret[MK_DEPS_JOIN];
                caret[0] = '\0';
                for (int d = 0; d < t->dep_count; d++) {
                    if (d > 0)
                        mk_append(caret, (int)sizeof caret, " ");
                    mk_append(caret, (int)sizeof caret, t->deps[d]);
                }
                char saved_stem[MK_NAME_MAX];
                mk_copy(saved_stem, (int)sizeof saved_stem, db->cur_stem);
                mk_copy(db->cur_stem, (int)sizeof db->cur_stem, t->stem);
                char obar[MK_DEPS_JOIN];
                obar[0] = '\0';
                for (int d = 0; d < t->odep_count; d++) {
                    if (d > 0)
                        mk_append(obar, (int)sizeof obar, " ");
                    mk_append(obar, (int)sizeof obar, t->odeps[d]);
                }
                mk_copy(db->cur_obar, (int)sizeof db->cur_obar, obar);
                int exr = mk_expand(db, t->recipes[ps->recipe_pos[i]], cmd,
                                    (int)sizeof cmd, t->name,
                                    t->dep_count > 0 ? t->deps[0] : "",
                                    caret, 0, db->err_line);
                mk_copy(db->cur_stem, (int)sizeof db->cur_stem, saved_stem);
                db->cur_obar[0] = '\0';
                if (exr != MAKE_OK) {
                    if (got_token && io->token_release_fn)
                        io->token_release_fn(io->ctx);
                    mk_io_err(io, "make: ", db->err, NULL);
                    mk_par_fail_group(db, i);
                    if (err == MAKE_OK)
                        err = MAKE_ERR_SYNTAX;
                    if (!ps->keep_going)
                        aborting = 1;
                    progress = 1;
                    break;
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
                if (*c == '\0') {
                    if (got_token && io->token_release_fn)
                        io->token_release_fn(io->ctx);
                    ps->recipe_pos[i]++;
                    if (ps->recipe_pos[i] >= t->recipe_count) {
                        mk_par_done_group(db, i);
                        mk_par_flush(io, i);
                    }
                    progress = 1;
                    continue;
                }
                if (!silent && !io->silent) {
                    mk_par_out_str(i, c);
                    mk_par_out_str(i, "\n");
                }
                int sr = io->job_start_fn(io->ctx, slot, c, t->name);
                if (sr != 0) {
                    /* Spawn failure behaves like exit status 127. */
                    if (got_token && io->token_release_fn)
                        io->token_release_fn(io->ctx);
                    mk_par_flush(io, i);
                    char msg[320];
                    msg[0] = '\0';
                    mk_append(msg, (int)sizeof msg, "make: *** [");
                    mk_append(msg, (int)sizeof msg, t->name);
                    mk_append(msg, (int)sizeof msg, "] Error 127\n");
                    if (io->err_fn)
                        io->err_fn(io->ctx, msg);
                    mk_par_fail_group(db, i);
                    if (err == MAKE_OK)
                        err = MAKE_ERR_CMD;
                    if (!ps->keep_going)
                        aborting = 1;
                    progress = 1;
                    break;
                }
                ps->slot_target[slot] = i;
                ps->slot_ignore[slot] = ignore;
                ps->slot_token[slot] = got_token;
                ps->running++;
                ps->pstate[i] = MK_PS_RUN;
                progress = 1;
                break;
            }
        }

        /* Wait for one job when no more work can start right now. */
        int ready_count = 0;
        for (int i = 0; i < db->target_count; i++)
            if (ps->pstate[i] == MK_PS_READY)
                ready_count++;
        if (ps->running > 0 &&
                (ps->running >= ps->jobs || ready_count == 0 || token_busy)) {
            char out[MK_PAR_OUT_MAX];
            out[0] = '\0';
            int slot = -1, status = 0;
            int wr = io->job_wait_fn(io->ctx, &slot, &status, out,
                                     (int)sizeof out);
            if (wr != 0 || slot < 0 || slot >= ps->jobs ||
                    ps->slot_target[slot] < 0) {
                if (err == MAKE_OK)
                    err = MAKE_ERR_CMD;
                aborting = 1;
                progress = 1;
            } else {
                int ti = ps->slot_target[slot];
                int ign = ps->slot_ignore[slot];
                if (ps->slot_token[slot] && io->token_release_fn)
                    io->token_release_fn(io->ctx);
                ps->slot_token[slot] = 0;
                ps->slot_target[slot] = -1;
                ps->running--;
                mk_par_out_str(ti, out);
                if (status != 0 && !ign) {
                    mk_par_flush(io, ti);
                    char msg[320];
                    msg[0] = '\0';
                    mk_append(msg, (int)sizeof msg, "make: *** [");
                    mk_append(msg, (int)sizeof msg, db->targets[ti].name);
                    mk_append(msg, (int)sizeof msg, "] Error ");
                    mk_append_num(msg, (int)sizeof msg, (unsigned long)status);
                    mk_append(msg, (int)sizeof msg, "\n");
                    if (io->err_fn)
                        io->err_fn(io->ctx, msg);
                    mk_par_fail_group(db, ti);
                    if (err == MAKE_OK)
                        err = MAKE_ERR_CMD;
                    if (!ps->keep_going)
                        aborting = 1;
                } else {
                    ps->did[ti] = 1;
                    ps->recipe_pos[ti]++;
                    if (ps->recipe_pos[ti] >= db->targets[ti].recipe_count) {
                        mk_par_done_group(db, ti);
                        mk_par_flush(io, ti);
                    } else {
                        ps->pstate[ti] = MK_PS_READY;
                    }
                }
                progress = 1;
            }
        }

        if (aborting) {
            if (ps->running > 0 && io->job_abort_fn) {
                io->job_abort_fn(io->ctx);
                for (int s = 0; s < ps->jobs; s++) {
                    int ti = ps->slot_target[s];
                    if (ti >= 0) {
                        mk_par_fail_group(db, ti);
                        mk_par_flush(io, ti);
                        if (ps->slot_token[s] && io->token_release_fn)
                            io->token_release_fn(io->ctx);
                        ps->slot_token[s] = 0;
                        ps->slot_target[s] = -1;
                    }
                }
                ps->running = 0;
            }
            return err != MAKE_OK ? err : MAKE_ERR_CMD;
        }

        int active = 0;
        for (int i = 0; i < db->target_count; i++) {
            int s = ps->pstate[i];
            if (s >= MK_PS_PREP && s <= MK_PS_GROUP)
                active = 1;
        }
        if (!active)
            break;

        /* No local job running but a token is held by another make process:
         * wait briefly and retry instead of declaring a cycle. */
        if (ps->running == 0 && token_busy) {
            if (io->idle_fn)
                io->idle_fn(io->ctx);
            progress = 1;
        }

        if (!progress && ps->running == 0) {
            /* Stalled: waiting targets with no job running form a cycle. */
            int found = -1;
            for (int i = 0; i < db->target_count; i++)
                if (ps->pstate[i] == MK_PS_WAIT ||
                        ps->pstate[i] == MK_PS_GROUP) {
                    found = i;
                    break;
                }
            if (found >= 0) {
                mk_io_err(io, "make: dependency cycle detected at '",
                          db->targets[found].name, "'");
                mk_par_fail_group(db, found);
                if (err == MAKE_OK)
                    err = MAKE_ERR_CYCLE;
                if (!ps->keep_going) {
                    aborting = 1;
                    continue;
                }
                progress = 1;
            } else {
                break;
            }
        }
    }

    /* "Nothing to be done" / "up to date" for goals that did no work. */
    for (int g = 0; g < ngoal_idx; g++) {
        int idx = goal_idx[g];
        if (ps->pstate[idx] != MK_PS_DONE || ps->did[idx])
            continue;
        char msg[256];
        msg[0] = '\0';
        if (db->targets[idx].phony) {
            mk_append(msg, (int)sizeof msg, "make: Nothing to be done for '");
            mk_append(msg, (int)sizeof msg, db->targets[idx].name);
            mk_append(msg, (int)sizeof msg, "'.\n");
        } else {
            mk_append(msg, (int)sizeof msg, "make: '");
            mk_append(msg, (int)sizeof msg, db->targets[idx].name);
            mk_append(msg, (int)sizeof msg, "' is up to date.\n");
        }
        mk_io_out(io, msg);
    }
    return err;
}

/* Build the requested goals (NULL/0 goals -> first target).  Shared targets
 * are built once.  Returns MAKE_OK or a MAKE_ERR_* code. */
static inline int mk_run(struct make_db *db, const struct make_io *io,
                         const char *const *goals, int ngoals)
{
    if (!io->dry_run && io->job_start_fn && io->job_wait_fn &&
            (io->job_limit > 1 || io->keep_going))
        return mk_run_parallel(db, io, goals, ngoals);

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
        if (idx < 0)
            idx = mk_try_implicit(db, name, io, 0);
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
