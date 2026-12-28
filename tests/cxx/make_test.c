/* Host test for the minimal make engine (src/user/make_core.h).
 * In-memory tests use fake stat/executor callbacks; the last test writes a
 * real two-file C project to a temp directory and builds it with host gcc
 * through /bin/sh, then checks incremental rebuild and clean.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <utime.h>
#include <time.h>
#include <glob.h>

#include "make_core.h"

static int failures = 0;
static int checks = 0;

static void check(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

struct fake {
    char log[4096];
    char out[4096];
    char err[4096];
    char fail_on[64];
    int run_calls;
    struct { const char *name; long long mtime; int exists; } files[32];
    int nfiles;
};

static void append(char *dst, size_t cap, const char *s)
{
    size_t n = strlen(dst);
    size_t add = strlen(s);
    if (n + add >= cap)
        add = cap - n - 1;
    memcpy(dst + n, s, add);
    dst[n + add] = '\0';
}

static void fake_add(struct fake *f, const char *name, long long mtime)
{
    f->files[f->nfiles].name = name;
    f->files[f->nfiles].mtime = mtime;
    f->files[f->nfiles].exists = 1;
    f->nfiles++;
}

static int fake_stat(void *ctx, const char *path, long long *mtime, int *exists)
{
    struct fake *f = (struct fake *)ctx;
    for (int i = 0; i < f->nfiles; i++) {
        if (strcmp(f->files[i].name, path) == 0) {
            *exists = f->files[i].exists;
            *mtime = f->files[i].mtime;
            return 0;
        }
    }
    *exists = 0;
    *mtime = 0;
    return 0;
}

static int fake_run(void *ctx, const char *cmd)
{
    struct fake *f = (struct fake *)ctx;
    f->run_calls++;
    append(f->log, sizeof f->log, cmd);
    append(f->log, sizeof f->log, ";");
    if (f->fail_on[0] && strstr(cmd, f->fail_on) != NULL)
        return 2;
    return 0;
}

static void cap_out(void *ctx, const char *s)
{
    struct fake *f = (struct fake *)ctx;
    append(f->out, sizeof f->out, s);
}

static void cap_err(void *ctx, const char *s)
{
    struct fake *f = (struct fake *)ctx;
    append(f->err, sizeof f->err, s);
}

static int run_text(const char *text, const char *goal, int dry,
                    struct fake *f)
{
    struct make_db db;
    int pr = mk_parse(&db, text, (unsigned long)strlen(text));
    if (pr != MAKE_OK)
        return pr;
    struct make_io io;
    io.ctx = f;
    io.stat_fn = fake_stat;
    io.run_fn = fake_run;
    io.out_fn = cap_out;
    io.err_fn = cap_err;
    io.dry_run = dry;
    const char *goals[1];
    int ng = 0;
    if (goal != NULL) {
        goals[0] = goal;
        ng = 1;
    }
    return mk_run(&db, &io, goals, ng);
}

static void fake_reset(struct fake *f)
{
    memset(f, 0, sizeof *f);
}

static void test_parse_and_build(void)
{
    struct fake f;
    fake_reset(&f);
    fake_add(&f, "main.c", 10);
    fake_add(&f, "util.c", 10);
    const char *mk =
        "CC = gcc\n"
        "CFLAGS := -O2 -Wall\n"
        "CC ?= clang\n"
        "CFLAGS += -g\n"
        "OBJS = main.o \\\n"
        "       util.o\n"
        "all: app\n"
        "app: $(OBJS)\n"
        "\t@$(CC) $(CFLAGS) -o $@ $^\n"
        "main.o: main.c   # first object\n"
        "\t$(CC) $(CFLAGS) -c $< -o $@\n"
        "util.o: util.c\n"
        "\t$(CC) $(CFLAGS) -c $< -o $@\n"
        "clean:\n"
        "\t-rm -f app $(OBJS)\n"
        ".PHONY: all clean\n";
    int r = run_text(mk, NULL, 0, &f);
    check(r == MAKE_OK, "parse+build ok");
    check(strcmp(f.log,
        "gcc -O2 -Wall -g -c main.c -o main.o;"
        "gcc -O2 -Wall -g -c util.c -o util.o;"
        "gcc -O2 -Wall -g -o app main.o util.o;") == 0,
        "commands in dependency order, variables expanded");
    check(strstr(f.out, "gcc -O2 -Wall -g -o app") == NULL,
          "@ recipe line is silent");
    check(strstr(f.out, "gcc -O2 -Wall -g -c main.c") != NULL,
          "non-silent recipe is echoed");
    check(f.run_calls == 3, "three recipes ran");

    struct make_db db;
    check(mk_parse(&db, mk, strlen(mk)) == MAKE_OK, "reparse for expansion");
    char exp[MK_VAL_MAX];
    check(mk_expand(&db, "$(OBJS:.o=.c)", exp, sizeof exp, NULL, NULL, NULL,
                    0, 0) == MAKE_OK && strcmp(exp, "main.c util.c") == 0,
          "suffix substitution only rewrites matching words");
    check(mk_expand(&db, "$(OBJS:.x=.y)", exp, sizeof exp, NULL, NULL, NULL,
                    0, 0) == MAKE_OK &&
          strcmp(exp, "main.o util.o") == 0,
          "suffix substitution without match keeps words");
    check(mk_expand(&db, "${CC}", exp, sizeof exp, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(exp, "gcc") == 0, "?= does not override");
    /* := captured the old value, = follows the latest value */
    struct make_db db2;
    const char *mk2 = "A = one\nB := $(A)\nA = two\n";
    check(mk_parse(&db2, mk2, strlen(mk2)) == MAKE_OK, "immediate parse");
    check(mk_expand(&db2, "$(A)|$(B)", exp, sizeof exp, NULL, NULL, NULL,
                    0, 0) == MAKE_OK && strcmp(exp, "two|one") == 0,
          "= lazy and := immediate");
}

static void test_up_to_date_and_rebuild(void)
{
    struct fake f;
    const char *mk = "app: main.o\n\tcc -o $@ $<\n";
    fake_reset(&f);
    fake_add(&f, "app", 100);
    fake_add(&f, "main.o", 90);
    int r = run_text(mk, NULL, 0, &f);
    check(r == MAKE_OK && f.run_calls == 0, "up to date: no recipe");
    check(strstr(f.out, "make: 'app' is up to date.") != NULL,
          "up to date message");

    fake_reset(&f);
    fake_add(&f, "app", 50);
    fake_add(&f, "main.o", 100);
    r = run_text(mk, "app", 0, &f);
    check(r == MAKE_OK && f.run_calls == 1, "newer prereq rebuilds");
    check(strcmp(f.log, "cc -o app main.o;") == 0,
          "$@ and $< expanded in recipe");
}

static void test_phony_and_clean(void)
{
    struct fake f;
    const char *mk =
        ".PHONY: clean\n"
        "clean:\n"
        "\trm -f app\n";
    fake_reset(&f);
    fake_add(&f, "clean", 999);
    int r = run_text(mk, "clean", 0, &f);
    check(r == MAKE_OK && f.run_calls == 1 &&
          strcmp(f.log, "rm -f app;") == 0,
          ".PHONY target runs even when a file has its name");

    const char *mk2 = "clean:\n\trm -f app\n";
    fake_reset(&f);
    fake_add(&f, "clean", 999);
    r = run_text(mk2, "clean", 0, &f);
    check(r == MAKE_OK && f.run_calls == 0,
          "non-phony file target without newer deps is up to date");

    /* .PHONY before the target definition, multiple prerequisites $^ */
    const char *mk3 =
        "OBJS = a.o b.o\n"
        "app: $(OBJS)\n"
        "\techo link $@ from $^\n"
        "a.o:\n\tcc -c a.c\n"
        "b.o:\n\tcc -c b.c\n"
        ".PHONY: app\n";
    fake_reset(&f);
    r = run_text(mk3, "app", 0, &f);
    check(r == MAKE_OK, "phony before definition ok");
    check(strstr(f.log, "echo link app from a.o b.o;") != NULL,
          "$@ and $^ expanded");
}

static void test_missing_and_cycle(void)
{
    struct fake f;
    const char *mk = "all:\n\techo hi\n";
    fake_reset(&f);
    int r = run_text(mk, "nope", 0, &f);
    check(r == MAKE_ERR_NORULE, "unknown goal error");
    check(strstr(f.err, "No rule to make target 'nope'") != NULL,
          "unknown goal message");

    const char *mk2 = "app: missing.c\n\tcc -o app missing.c\n";
    fake_reset(&f);
    r = run_text(mk2, "app", 0, &f);
    check(r == MAKE_ERR_NORULE && f.run_calls == 0,
          "missing prerequisite error");
    check(strstr(f.err, "No rule to make target 'missing.c'") != NULL &&
          strstr(f.err, "needed by 'app'") != NULL,
          "missing prerequisite message");

    const char *mk3 =
        "a: b\n\techo a\n"
        "b: a\n\techo b\n";
    fake_reset(&f);
    r = run_text(mk3, "a", 0, &f);
    check(r == MAKE_ERR_CYCLE && f.run_calls == 0, "cycle detected");
    check(strstr(f.err, "cycle") != NULL, "cycle message");

    const char *mk4 =
        "app:\n\tfalse\n\techo never\n";
    fake_reset(&f);
    strcpy(f.fail_on, "false");
    r = run_text(mk4, "app", 0, &f);
    check(r == MAKE_ERR_CMD && f.run_calls == 1, "failed recipe stops build");
    check(strstr(f.log, "echo never") == NULL, "no command after failure");
    check(strstr(f.err, "Error 2") != NULL, "failure reports status");

    const char *mk5 =
        "app:\n\t-rm -f app\n\techo after\n";
    fake_reset(&f);
    strcpy(f.fail_on, "rm");
    r = run_text(mk5, "app", 0, &f);
    check(r == MAKE_OK && f.run_calls == 2,
          "- prefix ignores a failing recipe line");
}

static void test_dry_run_and_syntax(void)
{
    struct fake f;
    fake_reset(&f);
    const char *mk = "app:\n\tcc -o app app.c\n";
    int r = run_text(mk, "app", 1, &f);
    check(r == MAKE_OK && f.run_calls == 0, "dry-run does not execute");
    check(strstr(f.out, "cc -o app app.c") != NULL, "dry-run prints command");

    struct make_db db;
    const char *bad1 = "    echo hi\n";
    check(mk_parse(&db, bad1, strlen(bad1)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "missing separator") != NULL,
          "spaces before recipe -> missing separator");
    const char *bad2 = "\techo hi\n";
    check(mk_parse(&db, bad2, strlen(bad2)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "recipe commences before first target") != NULL,
          "recipe before target rejected");
    const char *bad3 = "A := $(B\nall:\n\techo hi\n";
    check(mk_parse(&db, bad3, strlen(bad3)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "unterminated variable reference") != NULL,
          "unterminated variable reference rejected");
    const char *empty = "# only a comment\n\n";
    check(mk_parse(&db, empty, strlen(empty)) == MAKE_OK &&
          db.target_count == 0 && db.default_index == -1,
          "comments only parse to no targets");
    fake_reset(&f);
    r = run_text(empty, NULL, 0, &f);
    check(r == MAKE_ERR_NORULE, "no targets -> error");
}

/* ---- real project test ---- */
struct real_env {
    char log[8192];
    char out[8192];
    char err[8192];
};

static int real_stat(void *ctx, const char *path, long long *mtime, int *exists)
{
    (void)ctx;
    struct stat st;
    if (stat(path, &st) != 0) {
        *exists = 0;
        *mtime = 0;
        return 0;
    }
    *exists = 1;
    *mtime = (long long)st.st_mtime;
    return 0;
}

static int real_run(void *ctx, const char *cmd)
{
    struct real_env *e = (struct real_env *)ctx;
    append(e->log, sizeof e->log, cmd);
    append(e->log, sizeof e->log, ";");
    int rc = system(cmd);
    if (rc == -1)
        return 127;
    if (WIFEXITED(rc))
        return WEXITSTATUS(rc);
    return 128;
}

static void real_out(void *ctx, const char *s)
{
    struct real_env *e = (struct real_env *)ctx;
    append(e->out, sizeof e->out, s);
}

static void real_err(void *ctx, const char *s)
{
    struct real_env *e = (struct real_env *)ctx;
    append(e->err, sizeof e->err, s);
}

static void write_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        exit(1);
    }
    fputs(text, fp);
    fclose(fp);
}

static void test_real_project(void)
{
    char dir[] = "/tmp/wc_make_test_XXXXXX";
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        exit(1);
    }
    char cwd[1024];
    if (!getcwd(cwd, sizeof cwd)) {
        perror("getcwd");
        exit(1);
    }
    char path[1200];
    snprintf(path, sizeof path, "%s/util.h", dir);
    write_text(path, "#ifndef UTIL_H\n#define UTIL_H\nint answer(void);\n#endif\n");
    snprintf(path, sizeof path, "%s/util.c", dir);
    write_text(path, "#include \"util.h\"\nint answer(void) { return 42; }\n");
    snprintf(path, sizeof path, "%s/main.c", dir);
    write_text(path,
        "#include \"util.h\"\n"
        "int main(void) { return answer() == 42 ? 0 : 1; }\n");
    const char *mk =
        "CC = gcc\n"
        "CFLAGS = -O0 -Wall -Wextra\n"
        "SRCS = main.c util.c\n"
        "OBJS = $(SRCS:.c=.o)\n"
        "all: hello\n"
        "hello: $(OBJS)\n"
        "\t$(CC) $(CFLAGS) -o $@ $^\n"
        "main.o: main.c util.h\n"
        "\t$(CC) $(CFLAGS) -c $< -o $@\n"
        "util.o: util.c util.h\n"
        "\t$(CC) $(CFLAGS) -c $< -o $@\n"
        "clean:\n"
        "\trm -f hello $(OBJS)\n"
        ".PHONY: all clean\n";
    snprintf(path, sizeof path, "%s/Makefile", dir);
    write_text(path, mk);

    if (chdir(dir) != 0) {
        perror("chdir");
        exit(1);
    }
    struct real_env e;
    memset(&e, 0, sizeof e);
    struct make_db db;
    int pr = mk_parse(&db, mk, strlen(mk));
    check(pr == MAKE_OK, "real project parses");
    struct make_io io;
    io.ctx = &e;
    io.stat_fn = real_stat;
    io.run_fn = real_run;
    io.out_fn = real_out;
    io.err_fn = real_err;
    io.dry_run = 0;

    int r = mk_run(&db, &io, NULL, 0);
    check(r == MAKE_OK, "real project builds");
    if (r != MAKE_OK)
        printf("  build err: %s\n", e.err);
    check(strstr(e.log, "gcc -O0 -Wall -Wextra -c main.c -o main.o;") != NULL,
          "real main.o compiled");
    check(strstr(e.log, "gcc -O0 -Wall -Wextra -c util.c -o util.o;") != NULL,
          "real util.o compiled");
    check(strstr(e.log, "gcc -O0 -Wall -Wextra -o hello main.o util.o;") != NULL,
          "real hello linked");
    struct stat st;
    check(stat("hello", &st) == 0 && S_ISREG(st.st_mode) &&
          access("hello", X_OK) == 0,
          "real hello executable produced");
    check(system("./hello") == 0, "built hello runs and returns 0");

    /* second invocation: everything is up to date */
    memset(&e, 0, sizeof e);
    const char *goal[1] = { "hello" };
    r = mk_run(&db, &io, goal, 1);
    check(r == MAKE_OK && e.log[0] == '\0', "second run does nothing");
    check(strstr(e.out, "make: 'hello' is up to date.") != NULL,
          "second run up-to-date message");

    /* make hello older, then touch util.c in the future: only util.o + link */
    struct utimbuf old;
    old.actime = old.modtime = 1000000000;
    utime("hello", &old);
    struct utimbuf future;
    future.actime = future.modtime = time(NULL) + 20;
    utime("util.c", &future);

    memset(&e, 0, sizeof e);
    r = mk_run(&db, &io, goal, 1);
    check(r == MAKE_OK, "incremental rebuild ok");
    check(strstr(e.log, "util.c -o util.o") != NULL,
          "incremental rebuilds changed object");
    check(strstr(e.log, "main.c -o main.o") == NULL,
          "incremental keeps unchanged object");
    check(strstr(e.log, "-o hello main.o util.o") != NULL,
          "incremental relinks executable");

    /* clean (phony) removes outputs */
    memset(&e, 0, sizeof e);
    const char *clean_goal[1] = { "clean" };
    r = mk_run(&db, &io, clean_goal, 1);
    check(r == MAKE_OK, "clean target runs");
    check(stat("hello", &st) != 0 && stat("main.o", &st) != 0 &&
          stat("util.o", &st) != 0,
          "clean removed executable and objects");

    if (chdir(cwd) != 0) {
        perror("chdir back");
        exit(1);
    }
    char rmcmd[1300];
    snprintf(rmcmd, sizeof rmcmd, "rm -rf '%s'", dir);
    int cleanup_rc = system(rmcmd);
    (void)cleanup_rc;
}

/* ---- new 0.1.664 features: pattern rules, functions, conditionals, include,
 * grouped targets (issue #106) ---- */
struct fake_host {
    const char *inc_name;
    const char *inc_body;
    char glob_out[256];
    const char *shell_out;
    int shell_status;
    char shell_log[256];
    int shell_calls;
};

static int fh_shell(void *ctx, const char *cmd, char *out, int cap, int *status)
{
    struct fake_host *h = (struct fake_host *)ctx;
    h->shell_calls++;
    append(h->shell_log, sizeof h->shell_log, cmd);
    append(h->shell_log, sizeof h->shell_log, ";");
    snprintf(out, (size_t)cap, "%s", h->shell_out ? h->shell_out : "");
    *status = h->shell_status;
    return 0;
}

static int real_shell(void *ctx, const char *cmd, char *out, int cap,
                      int *status)
{
    (void)ctx;
    out[0] = '\0';
    FILE *fp = popen(cmd, "r");
    if (!fp) {
        *status = 127;
        return -1;
    }
    size_t n = fread(out, 1, (size_t)(cap - 1), fp);
    out[n] = '\0';
    int st = pclose(fp);
    *status = (st >= 0 && WIFEXITED(st)) ? WEXITSTATUS(st) : 127;
    return 0;
}

static int fh_read(void *ctx, const char *path, char *buf, int cap, int *len)
{
    struct fake_host *h = (struct fake_host *)ctx;
    if (h->inc_name && strcmp(path, h->inc_name) == 0) {
        int n = (int)strlen(h->inc_body);
        if (n > cap - 1)
            n = cap - 1;
        memcpy(buf, h->inc_body, n);
        buf[n] = '\0';
        *len = n;
        return 0;
    }
    return -1;
}

static int fh_glob(void *ctx, const char *pattern, char *out, int cap)
{
    struct fake_host *h = (struct fake_host *)ctx;
    (void)pattern;
    snprintf(out, (size_t)cap, "%s", h->glob_out);
    return 0;
}

static int run_text_host(const char *text, const char *goal, struct fake *f,
                         const struct mk_host *host, struct make_db *db)
{
    int pr = mk_parse_host(db, text, (unsigned long)strlen(text), host);
    if (pr != MAKE_OK)
        return pr;
    struct make_io io;
    io.ctx = f;
    io.stat_fn = fake_stat;
    io.run_fn = fake_run;
    io.out_fn = cap_out;
    io.err_fn = cap_err;
    io.dry_run = 0;
    const char *goals[1];
    int ng = 0;
    if (goal != NULL) {
        goals[0] = goal;
        ng = 1;
    }
    return mk_run(db, &io, goals, ng);
}

static void test_pattern_rules(void)
{
    struct fake f;
    struct make_db db;
    fake_reset(&f);
    fake_add(&f, "main.c", 10);
    fake_add(&f, "util.c", 10);
    const char *mk =
        "OBJS = main.o util.o\n"
        "app: $(OBJS)\n"
        "\t@cc -o $@ $^\n"
        "%.o: %.c\n"
        "\tcc -c $< -o $@ stem=$*\n";
    int r = run_text_host(mk, NULL, &f, NULL, &db);
    check(r == MAKE_OK, "pattern rule build ok");
    check(strcmp(f.log,
        "cc -c main.c -o main.o stem=main;"
        "cc -c util.c -o util.o stem=util;"
        "cc -o app main.o util.o;") == 0,
        "pattern rule substitutes prerequisites and fills $*");

    /* explicit rule wins over a pattern rule */
    fake_reset(&f);
    fake_add(&f, "main.c", 10);
    const char *mk2 =
        "main.o: main.c\n"
        "\tcustom $< $@\n"
        "%.o: %.c\n"
        "\tgeneric $<\n";
    r = run_text_host(mk2, "main.o", &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "custom main.c main.o;") == 0,
          "explicit rule wins over pattern rule");

    /* pattern rule skipped when its prerequisite cannot be made */
    fake_reset(&f);
    const char *mk3 =
        "%.x: %.y\n"
        "\ttool $< $@\n";
    r = run_text_host(mk3, "a.x", &f, NULL, &db);
    check(r == MAKE_ERR_NORULE && f.run_calls == 0,
          "pattern rule with missing prerequisite is skipped");

    /* chained implicit rules */
    fake_reset(&f);
    fake_add(&f, "foo.c", 10);
    const char *mk4 =
        "%.a: %.b\n"
        "\tA $< $@\n"
        "%.b: %.c\n"
        "\tB $< $@ $*\n";
    r = run_text_host(mk4, "foo.a", &f, NULL, &db);
    check(r == MAKE_OK, "chained pattern rules build");
    check(strcmp(f.log, "B foo.c foo.b foo;A foo.b foo.a;") == 0,
          "chain builds intermediate then final target");
}

static void test_functions(void)
{
    struct make_db db;
    const char *mk =
        "SRCS = util.c main.c main.c\n"
        "EMPTY =\n"
        "F = -O2\n";
    check(mk_parse(&db, mk, (unsigned long)strlen(mk)) == MAKE_OK,
          "functions fixture parses");
    char e[MK_VAL_MAX];
    struct { const char *in; const char *want; } cases[] = {
        { "$(subst .c,.o,a.c b.c)", "a.o b.o" },
        { "$(patsubst %.c,%.o,$(SRCS))", "util.o main.o main.o" },
        { "$(strip   a   b  )", "a b" },
        { "$(findstring main,$(SRCS))", "main" },
        { "$(findstring zzz,$(SRCS))", "" },
        { "$(filter %.c,$(SRCS))", "util.c main.c main.c" },
        { "$(filter-out main.c,$(SRCS))", "util.c" },
        { "$(sort $(SRCS))", "main.c util.c" },
        { "$(words $(SRCS))", "3" },
        { "$(word 2,$(SRCS))", "main.c" },
        { "$(firstword $(SRCS))", "util.c" },
        { "$(lastword $(SRCS))", "main.c" },
        { "$(dir src/a.c b.c)", "src/ ./" },
        { "$(notdir src/a.c b.c)", "a.c b.c" },
        { "$(suffix src/a.c b)", ".c" },
        { "$(basename src/a.c b.c)", "src/a b" },
        { "$(addprefix build/,$(SRCS))", "build/util.c build/main.c build/main.c" },
        { "$(addsuffix .bak,a b)", "a.bak b.bak" },
        { "$(join a b,1 2 3)", "a1 b2 3" },
        { "$(if $(F),yes,no)", "yes" },
        { "$(if $(EMPTY),yes,no)", "no" },
        { "$(if $(EMPTY),yes)", "" },
    };
    int bad = 0;
    for (unsigned long i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int er = mk_expand(&db, cases[i].in, e, (int)sizeof e, NULL, NULL,
                           NULL, 0, 0);
        if (er != MAKE_OK || strcmp(e, cases[i].want) != 0) {
            bad++;
            printf("  formula %s -> '%s' want '%s'\n", cases[i].in, e,
                   cases[i].want);
        }
    }
    check(bad == 0, "all make functions produce expected output");

    /* wildcard through the host callback */
    struct fake_host h;
    memset(&h, 0, sizeof h);
    strcpy(h.glob_out, "a.c b.c");
    struct mk_host host = { &h, fh_read, fh_glob, NULL };
    check(mk_parse_host(&db, mk, (unsigned long)strlen(mk), &host) == MAKE_OK,
          "handle global defs");
    /* parser variables do not keep the host, mk_expand reads db->host */
    check(mk_expand(&db, "$(wildcard *.c)", e, (int)sizeof e, NULL, NULL,
                    NULL, 0, 0) == MAKE_OK && strcmp(e, "a.c b.c") == 0,
          "wildcard lists files through the glob callback");
    check(mk_expand(&db, "$(subst b,Z,$(wildcard *.c))", e, (int)sizeof e,
                    NULL, NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "a.c Z.c") == 0,
          "nested function call expands");
}

static void test_conditionals(void)
{
    struct fake f;
    struct make_db db;
    fake_reset(&f);
    const char *mk =
        "MK = gcc\n"
        "ifeq ($(MK),gcc)\n"
        "CC = gcc\n"
        "else\n"
        "CC = clang\n"
        "endif\n"
        "ifdef DEBUG\n"
        "FLAGS = -g\n"
        "else\n"
        "FLAGS = -O2\n"
        "endif\n"
        "ifneq '1' '2'\n"
        "NEST = yes\n"
        "endif\n"
        "ifeq (a,b)\n"
        "\techo must-not-run\n"
        "endif\n"
        "all:\n"
        "\techo $(CC) $(FLAGS) $(NEST)\n";
    int r = run_text_host(mk, NULL, &f, NULL, &db);
    check(r == MAKE_OK, "conditionals parse");
    check(strcmp(f.log, "echo gcc -O2 yes;") == 0,
          "ifeq/else/ifdef/ifneq pick the right branch");

    /* nested conditionals */
    fake_reset(&f);
    const char *mk2 =
        "A = 1\n"
        "ifeq ($(A),1)\n"
        "  ifeq ($(A),2)\n"
        "    R = no\n"
        "  else\n"
        "    R = ok\n"
        "  endif\n"
        "else\n"
        "  R = bad\n"
        "endif\n"
        "all:\n"
        "\techo $(R)\n";
    r = run_text_host(mk2, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo ok;") == 0,
          "nested ifeq/else resolves the inner branch");

    /* undefined variable in ifdef takes the else branch */
    fake_reset(&f);
    const char *mk3 =
        "ifdef NOPE\n"
        "V = set\n"
        "else\n"
        "V = unset\n"
        "endif\n"
        "all:\n"
        "\techo $(V)\n";
    r = run_text_host(mk3, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo unset;") == 0,
          "ifdef on an undefined variable is false");

    const char *bad1 = "else\nall:\n\techo hi\n";
    check(mk_parse(&db, bad1, (unsigned long)strlen(bad1)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "else without if") != NULL,
          "else without if rejected");
    const char *bad2 = "endif\n";
    check(mk_parse(&db, bad2, (unsigned long)strlen(bad2)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "endif without if") != NULL,
          "endif without if rejected");
    const char *bad3 = "ifeq (a,a)\nall:\n\techo hi\n";
    check(mk_parse(&db, bad3, (unsigned long)strlen(bad3)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "missing endif") != NULL,
          "missing endif rejected");
}

static void test_include_and_wildcard(void)
{
    struct fake f;
    struct fake_host h;
    struct make_db db;
    memset(&h, 0, sizeof h);
    h.inc_name = "inc.mk";
    h.inc_body = "EXTRA = inc.o\n";
    strcpy(h.glob_out, "a.c b.c");
    struct mk_host host = { &h, fh_read, fh_glob, NULL };
    fake_reset(&f);
    const char *mk =
        "include inc.mk\n"
        "SRCS := $(wildcard *.c)\n"
        "OBJS := $(patsubst %.c,%.o,$(SRCS))\n"
        "all:\n"
        "\techo $(EXTRA) $(SRCS) $(OBJS)\n";
    int r = run_text_host(mk, NULL, &f, &host, &db);
    check(r == MAKE_OK, "include + wildcard parse");
    check(strcmp(f.log, "echo inc.o a.c b.c a.o b.o;") == 0,
          "include, wildcard and patsubst combine");

    fake_reset(&f);
    const char *mk2 = "include missing.mk\nall:\n\techo hi\n";
    r = run_text_host(mk2, NULL, &f, &host, &db);
    check(r == MAKE_ERR_SYNTAX && strstr(db.err, "included") != NULL,
          "missing include is an error");

    fake_reset(&f);
    const char *mk3 = "-include missing.mk\nall:\n\techo ok\n";
    r = run_text_host(mk3, NULL, &f, &host, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo ok;") == 0,
          "-include ignores a missing file");

    /* include cycle is bounded by the depth limit */
    h.inc_name = "loop.mk";
    h.inc_body = "include loop.mk\n";
    fake_reset(&f);
    const char *mk4 = "include loop.mk\nall:\n\techo hi\n";
    r = run_text_host(mk4, NULL, &f, &host, &db);
    check(r == MAKE_ERR_SYNTAX && strstr(db.err, "nested") != NULL,
          "recursive include is rejected at the depth limit");
}

static void test_call_and_eval(void)
{
    struct fake f;
    struct make_db db;
    fake_reset(&f);
    const char *mk =
        "REV = $(2) $(1)\n"
        "TAG = [$(0):$(1):$(2)]\n"
        "NINE = $(1)$(2)$(3)$(4)$(5)$(6)$(7)$(8)$(9)\n"
        "INNER = <$(1)>\n"
        "OUTER = $(call INNER,$(1)-x)\n"
        "all:\n"
        "\techo $(call REV,a,b) $(call TAG,x) $(call NINE,a,b,c,d,e,f,g,h,i) $(call OUTER,q) $(call UNDEF,z)\n";
    int r = run_text_host(mk, NULL, &f, NULL, &db);
    check(r == MAKE_OK, "call parses");
    check(strcmp(f.log, "echo b a [TAG:x:] abcdefghi <q-x>;") == 0,
          "$(call) binds $(0)..$(9), nested calls and undefined names");

    /* call arguments are trimmed and expanded before binding */
    fake_reset(&f);
    const char *mk2 =
        "VAL = v\n"
        "SHOW = [$(1)][$(2)]\n"
        "all:\n"
        "\techo $(call SHOW, $(VAL) , $(strip  a  b ) )\n";
    r = run_text_host(mk2, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo [v][a b];") == 0,
          "call arguments expand and trim");

    /* recursive call hits the nesting limit */
    const char *loop = "LOOP = $(call LOOP)\nX := $(LOOP)\nall:\n\techo x\n";
    check(mk_parse(&db, loop, (unsigned long)strlen(loop)) == MAKE_ERR_SYNTAX,
          "recursive $(call) is rejected at the depth limit");

    /* $(eval) assigns variables, adds rules (inline recipe) and vanishes */
    fake_reset(&f);
    const char *mk3 =
        "NAME = world\n"
        "$(eval MSG := hello $(NAME))\n"
        "all: extra\n"
        "\techo $(MSG) ..\n"
        "$(eval extra: ; echo made-extra)\n";
    r = run_text_host(mk3, NULL, &f, NULL, &db);
    check(r == MAKE_OK, "eval parses");
    check(strcmp(f.log, "echo made-extra;echo hello world ..;") == 0,
          "$(eval) defines a variable and a rule with an inline recipe");
    check(strstr(f.out, "hello world ..") != NULL &&
          strstr(f.out, "made-extra") != NULL,
          "inline recipe from eval runs");

    /* syntax errors inside eval propagate */
    const char *bad = "$(eval ifeq (a,b))\nall:\n\techo x\n";
    check(mk_parse(&db, bad, (unsigned long)strlen(bad)) == MAKE_ERR_SYNTAX,
          "eval syntax error is reported");
    /* empty eval is a no-op */
    fake_reset(&f);
    const char *empty = "$(eval )\nall:\n\techo ok\n";
    r = run_text_host(empty, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo ok;") == 0,
          "empty eval is ignored");
}

static void test_shell_function(void)
{
    struct fake f;
    struct fake_host h;
    struct make_db db;
    memset(&h, 0, sizeof h);
    struct mk_host host = { &h, fh_read, fh_glob, fh_shell };

    fake_reset(&f);
    h.shell_out = "first\nsecond\n\n";
    h.shell_status = 3;
    const char *mk =
        "OUT := $(shell printf multi)\n"
        "ST := $(.SHELLSTATUS)\n"
        "all:\n"
        "\techo [$(OUT)] [$(ST)]\n";
    int r = run_text_host(mk, NULL, &f, &host, &db);
    check(r == MAKE_OK && strcmp(h.shell_log, "printf multi;") == 0,
          "$(shell) runs through the host callback");
    check(strcmp(f.log, "echo [first second] [3];") == 0,
          "shell output maps newlines to spaces, drops trailing ones, keeps status");

    /* CRLF and empty output, nonzero status */
    fake_reset(&f);
    h.shell_log[0] = '\0';
    h.shell_out = "a\r\nb\r\n";
    h.shell_status = 7;
    const char *mk2 =
        "X := $(shell one)\n"
        "S := $(.SHELLSTATUS)\n"
        "Y := $(shell one)\n"
        "T := $(.SHELLSTATUS)\n"
        "all:\n"
        "\techo [$(X)][$(S)][$(T)]\n";
    r = run_text_host(mk2, NULL, &f, &host, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo [a b][7][7];") == 0,
          "shell strips CR and updates .SHELLSTATUS on each call");

    /* no host callback: empty output, status 127 */
    fake_reset(&f);
    const char *mk3 =
        "X := $(shell echo hi)\n"
        "S := $(.SHELLSTATUS)\n"
        "all:\n"
        "\techo [$(X)][$(S)]\n";
    r = run_text_host(mk3, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo [][127];") == 0,
          "$(shell) without a host callback returns empty and 127");

    /* real /bin/sh capture through popen */
    fake_reset(&f);
    struct mk_host realhost = { NULL, NULL, NULL, real_shell };
    const char *mk4 =
        "OUT := $(shell printf 'hello\\nworld\\n')\n"
        "OK := $(shell true)\n"
        "S1 := $(.SHELLSTATUS)\n"
        "FAIL := $(shell exit 7)\n"
        "S2 := $(.SHELLSTATUS)\n"
        "all:\n"
        "\techo [$(OUT)][$(S1)][$(S2)]\n";
    r = run_text_host(mk4, NULL, &f, &realhost, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo [hello world][0][7];") == 0,
          "real shell captures output and .SHELLSTATUS");
}

static void test_order_only_and_cond_recipes(void)
{
    struct fake f;
    struct make_db db;
    /* order-only target is built before the missing target; $| lists it */
    fake_reset(&f);
    fake_add(&f, "src", 10);
    const char *mk =
        "out: src | ord\n"
        "\t@echo out $^ / $< / $|\n"
        "ord:\n"
        "\t@echo ord\n";
    int r = run_text_host(mk, "out", &f, NULL, &db);
    check(r == MAKE_OK, "order-only fixture builds");
    check(strcmp(f.log, "echo ord;echo out src / src / ord;") == 0,
          "order-only prerequisite builds first, $^/$< exclude it, $| lists it");

    /* an order-only prerequisite never forces a rebuild */
    fake_reset(&f);
    fake_add(&f, "src", 10);
    fake_add(&f, "out", 50);
    const char *mk2 =
        "out: src | ord\n"
        "\t@echo rebuilt\n"
        "ord:\n"
        "\t@echo ord\n";
    r = run_text_host(mk2, "out", &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo ord;") == 0 &&
          strstr(f.log, "rebuilt") == NULL,
          "newer or phony order-only prerequisite does not rebuild the target");

    /* normal prerequisite still forces a rebuild */
    fake_reset(&f);
    fake_add(&f, "src", 60);
    fake_add(&f, "out", 50);
    r = run_text_host(mk2, "out", &f, NULL, &db);
    check(r == MAKE_OK && strstr(f.log, "rebuilt") != NULL,
          "normal prerequisite still triggers a rebuild");

    /* missing order-only prerequisite with no rule is an error */
    fake_reset(&f);
    const char *mk3 = "out: | nodef\n\techo x\n";
    r = run_text_host(mk3, "out", &f, NULL, &db);
    check(r == MAKE_ERR_NORULE && f.run_calls == 0 &&
          strstr(f.err, "nodef") != NULL,
          "missing order-only prerequisite without rule fails");

    /* pattern rule order-only prerequisite */
    fake_reset(&f);
    fake_add(&f, "a.c", 10);
    const char *mk4 =
        "%.o: %.c | dir\n"
        "\t@echo cc $< $@ $|\n"
        "dir:\n"
        "\t@echo mkdir\n";
    r = run_text_host(mk4, "a.o", &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo mkdir;echo cc a.c a.o dir;") == 0,
          "pattern rule order-only prerequisite");

    /* recipes selected by a conditional inside the target */
    fake_reset(&f);
    const char *mk5 =
        "MODE = fast\n"
        "all:\n"
        "ifeq ($(MODE),fast)\n"
        "\t@echo fast\n"
        "else\n"
        "\t@echo slow\n"
        "endif\n"
        "ifeq ($(MODE),slow)\n"
        "\t@echo never\n"
        "endif\n"
        "\t@echo always\n";
    r = run_text_host(mk5, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo fast;echo always;") == 0,
          "conditional recipes pick the active branch and keep the target");

    /* nested conditional recipes in the false branch */
    fake_reset(&f);
    const char *mk6 =
        "MODE = slow\n"
        "all:\n"
        "ifeq ($(MODE),fast)\n"
        "\t@echo fast\n"
        "else\n"
        "\t@echo slow\n"
        "  ifeq ($(MODE),slow)\n"
        "\t@echo inner\n"
        "  endif\n"
        "endif\n";
    r = run_text_host(mk6, NULL, &f, NULL, &db);
    check(r == MAKE_OK && strcmp(f.log, "echo slow;echo inner;") == 0,
          "nested conditional recipes in the else branch");
}

static void test_define_foreach_origin(void)
{
    struct make_db db;
    char e[MK_VAL_MAX];

    /* multi-line define: recursive body keeps newlines and tabs, := is fixed */
    const char *mk =
        "A = one\n"
        "define MULTI\n"
        "line1 $(A)\n"
        "\tline2\n"
        "endef\n"
        "define GREET\n"
        "hello\n"
        "world\n"
        "endef\n"
        "define SIMPLE :=\n"
        "[$(GREET)]\n"
        "endef\n"
        "A = ONE\n";
    check(mk_parse(&db, mk, (unsigned long)strlen(mk)) == MAKE_OK,
          "define fixture parses");
    check(mk_expand(&db, "$(GREET)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "hello\nworld") == 0,
          "define body joins lines with newlines");
    check(mk_expand(&db, "$(MULTI)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "line1 ONE\n\tline2") == 0,
          "recursive define expands lazily and keeps tabs");
    check(mk_expand(&db, "$(SIMPLE)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "[hello\nworld]") == 0,
          "define := expands at definition");

    /* define ?=, += recursive and += immediate */
    const char *mk2 =
        "EXIST = keep\n"
        "define EXIST ?=\n"
        "new\n"
        "endef\n"
        "define FRESH ?=\n"
        "added\n"
        "endef\n"
        "A = one\n"
        "LIST = a\n"
        "define LIST +=\n"
        "b\n"
        "c\n"
        "endef\n"
        "IMM := x\n"
        "define IMM +=\n"
        "$(A)\n"
        "endef\n"
        "A = two\n";
    check(mk_parse(&db, mk2, (unsigned long)strlen(mk2)) == MAKE_OK,
          "define operators parse");
    check(mk_expand(&db, "$(EXIST)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "keep") == 0,
          "define ?= keeps an existing variable");
    check(mk_expand(&db, "$(FRESH)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "added") == 0,
          "define ?= defines a missing variable");
    check(mk_expand(&db, "$(LIST)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "a b\nc") == 0,
          "define += appends to a recursive variable");
    check(mk_expand(&db, "$(IMM)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "x one") == 0,
          "define += on a simple variable expands immediately");

    /* nested define, eval of a define body, inactive define skipped */
    const char *mk3 =
        "define OUTER\n"
        "define INNER\n"
        "inner $$(1)\n"
        "endef\n"
        "endef\n"
        "$(eval $(OUTER))\n"
        "ifeq (a,b)\n"
        "define NOPE\n"
        "x\n"
        "endef\n"
        "endif\n";
    check(mk_parse(&db, mk3, (unsigned long)strlen(mk3)) == MAKE_OK,
          "nested define and eval parse");
    check(mk_expand(&db, "$(call INNER,ok)", e, (int)sizeof e, NULL, NULL,
                    NULL, 0, 0) == MAKE_OK && strcmp(e, "inner ok") == 0,
          "eval of a define body defines the inner template");
    check(mk_expand(&db, "$(origin NOPE)", e, (int)sizeof e, NULL, NULL,
                    NULL, 0, 0) == MAKE_OK && strcmp(e, "undefined") == 0,
          "define inside a false branch is skipped");

    /* define fast form: define NAME:= */
    const char *mk4 =
        "V = v\n"
        "define FAST:=\n"
        "[$(V)]\n"
        "endef\n"
        "V = changed\n";
    check(mk_parse(&db, mk4, (unsigned long)strlen(mk4)) == MAKE_OK &&
          mk_expand(&db, "$(FAST)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "[v]") == 0,
          "define NAME:= without space is immediate");

    /* define errors */
    const char *bad1 = "define X\nbody\n";
    check(mk_parse(&db, bad1, (unsigned long)strlen(bad1)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "missing endef") != NULL,
          "unterminated define rejected");
    const char *bad2 = "endef\n";
    check(mk_parse(&db, bad2, (unsigned long)strlen(bad2)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "endef without define") != NULL,
          "stray endef rejected");
    const char *bad3 = "define X ??\nbody\nendef\n";
    check(mk_parse(&db, bad3, (unsigned long)strlen(bad3)) == MAKE_ERR_SYNTAX &&
          strstr(db.err, "bad define syntax") != NULL,
          "bad define operator rejected");

    /* foreach: joins results, restores the loop variable, empty list */
    const char *mk5 =
        "LIST = a b c\n"
        "x = orig\n";
    check(mk_parse(&db, mk5, (unsigned long)strlen(mk5)) == MAKE_OK,
          "foreach fixture parses");
    check(mk_expand(&db, "$(foreach x,$(LIST),<$(x)>)", e, (int)sizeof e,
                    NULL, NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "<a> <b> <c>") == 0,
          "foreach expands text per word and joins with spaces");
    check(mk_expand(&db, "$(x)", e, (int)sizeof e, NULL, NULL, NULL, 0, 0)
          == MAKE_OK && strcmp(e, "orig") == 0,
          "foreach restores an existing variable");
    check(mk_expand(&db, "$(foreach y,$(LIST),$(y))", e, (int)sizeof e,
                    NULL, NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "a b c") == 0 &&
          mk_expand(&db, "$(origin y)", e, (int)sizeof e, NULL, NULL, NULL,
                    0, 0) == MAKE_OK && strcmp(e, "undefined") == 0,
          "foreach removes a loop variable it created");
    check(mk_expand(&db, "$(foreach z,,$(z)x)", e, (int)sizeof e, NULL, NULL,
                    NULL, 0, 0) == MAKE_OK && strcmp(e, "") == 0,
          "foreach over an empty list yields empty");
    check(mk_expand(&db, "$(foreach x,$(LIST),$(foreach y,1 2,$(x)$(y)))",
                    e, (int)sizeof e, NULL, NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "a1 a2 b1 b2 c1 c2") == 0,
          "nested foreach");

    /* origin and flavor */
    check(mk_expand(&db, "$(origin LIST) $(origin NOPE) $(flavor LIST)", e,
                    (int)sizeof e, NULL, NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "file undefined recursive") == 0,
          "origin and flavor for variables");
    check(mk_parse(&db, "S := v\n", 7) == MAKE_OK &&
          mk_expand(&db, "$(flavor S) $(origin S)", e, (int)sizeof e, NULL,
                    NULL, NULL, 0, 0) == MAKE_OK &&
          strcmp(e, "simple file") == 0,
          "flavor simple for := variables");

    /* foreach + call + eval generate multi-line rules with recipes */
    struct fake f;
    fake_reset(&f);
    const char *mk6 =
        "define RULE\n"
        "$(1):\n"
        "\techo made $(1)\n"
        "endef\n"
        "$(foreach t,foo bar,$(eval $(call RULE,$(t))))\n"
        "all: foo bar\n";
    int r = run_text_host(mk6, "all", &f, NULL, &db);
    check(r == MAKE_OK, "foreach+eval rule generation builds");
    check(strcmp(f.log, "echo made foo;echo made bar;") == 0,
          "generated rules have recipes and build in order");
}

static void test_grouped_targets(void)
{
    struct fake f;
    struct make_db db;
    fake_reset(&f);
    fake_add(&f, "src", 10);
    const char *mk =
        "all: a b\n"
        "a b &: src\n"
        "\techo build $@ from $<\n";
    int r = run_text_host(mk, NULL, &f, NULL, &db);
    check(r == MAKE_OK, "grouped target build ok");
    check(strcmp(f.log, "echo build a from src;") == 0 && f.run_calls == 1,
          "grouped targets run the recipe once for all members");
}

static int rh_read(void *ctx, const char *path, char *buf, int cap, int *len)
{
    (void)ctx;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return -1;
    size_t n = fread(buf, 1, (size_t)(cap - 1), fp);
    fclose(fp);
    buf[n] = '\0';
    *len = (int)n;
    return 0;
}

static int rh_glob(void *ctx, const char *pattern, char *out, int cap)
{
    (void)ctx;
    out[0] = '\0';
    glob_t g;
    int hit = 0;
    if (glob(pattern, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            if (strchr(g.gl_pathv[i], '/') != NULL)
                continue;
            if (hit + (int)strlen(out) + 2 > cap)
                break;
            if (hit)
                strcat(out, " ");
            strcat(out, g.gl_pathv[i]);
            hit++;
        }
    }
    globfree(&g);
    return 0;
}

static void test_real_pattern_project(void)
{
    char dir[] = "/tmp/wc_make_pat_XXXXXX";
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        exit(1);
    }
    char cwd[1024];
    if (!getcwd(cwd, sizeof cwd)) {
        perror("getcwd");
        exit(1);
    }
    char path[1200];
    snprintf(path, sizeof path, "%s/config.mk", dir);
    write_text(path, "CFLAGS_EXTRA := -Wall -Wextra\nMODE := real\n");
    snprintf(path, sizeof path, "%s/msg.c", dir);
    write_text(path, "const char *msg(void) { return \"ok\"; }\n");
    snprintf(path, sizeof path, "%s/main.c", dir);
    write_text(path,
        "const char *msg(void);\n"
        "int main(void) { return msg()[0] == 'o' ? 0 : 1; }\n");
    const char *mk =
        "include config.mk\n"
        "CC = gcc\n"
        "ifeq ($(CC),gcc)\n"
        "CFLAGS = -O0 $(CFLAGS_EXTRA)\n"
        "else\n"
        "CFLAGS = -O0\n"
        "endif\n"
        "SRCS := $(wildcard *.c)\n"
        "OBJS := $(SRCS:.c=.o)\n"
        "all: prog\n"
        "prog: $(OBJS)\n"
        "\t$(CC) $(CFLAGS) -o $@ $^\n"
        "%.o: %.c\n"
        "\t$(CC) $(CFLAGS) -c $< -o $@\n"
        ".PHONY: all\n";
    snprintf(path, sizeof path, "%s/Makefile", dir);
    write_text(path, mk);
    if (chdir(dir) != 0) {
        perror("chdir");
        exit(1);
    }
    struct real_env e;
    memset(&e, 0, sizeof e);
    struct make_db db;
    struct mk_host rhost = { NULL, rh_read, rh_glob, NULL };
    int pr = mk_parse_host(&db, mk, (unsigned long)strlen(mk), &rhost);
    check(pr == MAKE_OK, "pattern project parses");
    struct make_io io;
    io.ctx = &e;
    io.stat_fn = real_stat;
    io.run_fn = real_run;
    io.out_fn = real_out;
    io.err_fn = real_err;
    io.dry_run = 0;
    int r = mk_run(&db, &io, NULL, 0);
    check(r == MAKE_OK, "pattern project builds through gcc");
    if (r != MAKE_OK)
        printf("  pattern build err: %s\n", e.err);
    check(strstr(e.log, "gcc -O0 -Wall -Wextra -c main.c -o main.o;") != NULL,
          "pattern rule compiled main.c with conditional flags");
    check(strstr(e.log, "gcc -O0 -Wall -Wextra -c msg.c -o msg.o;") != NULL,
          "wildcard source list drove the pattern rule");
    check(access("prog", X_OK) == 0 && system("./prog") == 0,
          "pattern project produced a working executable");
    /* second run is up to date */
    memset(&e, 0, sizeof e);
    const char *goal[1] = { "prog" };
    r = mk_run(&db, &io, goal, 1);
    check(r == MAKE_OK && e.log[0] == '\0',
          "pattern project second run does nothing");
    if (chdir(cwd) != 0) {
        perror("chdir back");
        exit(1);
    }
    char rmcmd[1300];
    snprintf(rmcmd, sizeof rmcmd, "rm -rf '%s'", dir);
    int cleanup_rc = system(rmcmd);
    (void)cleanup_rc;
}

int main(void)
{
    test_parse_and_build();
    test_up_to_date_and_rebuild();
    test_phony_and_clean();
    test_missing_and_cycle();
    test_dry_run_and_syntax();
    test_real_project();
    test_pattern_rules();
    test_functions();
    test_conditionals();
    test_include_and_wildcard();
    test_grouped_targets();
    test_call_and_eval();
    test_define_foreach_origin();
    test_shell_function();
    test_order_only_and_cond_recipes();
    test_real_pattern_project();
    printf("make_host_test: %d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
