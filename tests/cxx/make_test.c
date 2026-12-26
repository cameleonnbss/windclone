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

int main(void)
{
    test_parse_and_build();
    test_up_to_date_and_rebuild();
    test_phony_and_clean();
    test_missing_and_cycle();
    test_dry_run_and_syntax();
    test_real_project();
    printf("make_host_test: %d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
