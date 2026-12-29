/* WindClone — /bin/awk: pattern-action text processor.
 *
 * The language engine lives in awk_core.h (shared with the host test
 * tests/cxx/awk_test.c).  This file is only the Unix command wrapper: options
 * -F, -v and -f, program text, input files or stdin, and the stdout writer.
 *
 * Usage: awk [-F fs] [-v var=val ...] [-f progfile ...] 'program' [file ...]
 * Exit status: 0 on success, 2 on syntax/runtime error or bad input.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "awk_core.h"
#include "locale_user.h"

#define AWK_PROG_MAX 8192
#define AWK_MAX_ASSIGN 16

static struct aw_engine g_awk;

static void awk_out(void *ctx, const char *s, int len)
{
    (void)ctx;
    if (len > 0)
        wc_write(STDOUT_FILENO, s, (unsigned long)len);
}

static void awk_err(const char *a, const char *b, const char *c)
{
    ut_err("awk: ");
    if (a != NULL)
        ut_err(a);
    if (b != NULL)
        ut_err(b);
    if (c != NULL)
        ut_err(c);
    ut_err("\n");
}

static void awk_die(const char *msg)
{
    awk_err(msg, NULL, NULL);
    wc_exit(2);
}

static int awk_read_prog_file(const char *path, char *buf, int cap)
{
    long fd = wc_open(path);
    if (fd < 0)
        return -1;
    int n = (int)wc_strlen(buf);
    if (n > 0 && n < cap - 1)
        buf[n++] = '\n';
    for (;;) {
        char tmp[256];
        long r = wc_read(fd, tmp, sizeof tmp);
        if (r <= 0)
            break;
        for (long j = 0; j < r && n < cap - 1; j++)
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

struct awk_assign {
    char text[AW_STR];
};

static void awk_finish(void)
{
    if (aw_run_end(&g_awk) < 0) {
        awk_err(g_awk.err, NULL, NULL);
        wc_exit(2);
    }
    int code = g_awk.exit_code;
    if (code < 0)
        code = 0;
    wc_exit(code & 0xFF);
}

void _start(int argc, char **argv)
{
    static char prog[AWK_PROG_MAX];
    static struct awk_assign assigns[AWK_MAX_ASSIGN];
    int nassign = 0;
    int have_fs = 0;
    char fsval[AW_STR];
    int used_f = 0;
    int i = 1;

    prog[0] = '\0';
    fsval[0] = '\0';

    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        if (argv[i][1] == 'F') {
            const char *v = argv[i][2] != '\0' ? &argv[i][2] : NULL;
            if (v == NULL) {
                if (i + 1 >= argc)
                    awk_die("option -F needs a field separator");
                v = argv[++i];
            }
            int n = 0;
            for (int k = 0; v[k] != '\0' && n < AW_STR - 1; k++) {
                char ch = v[k];
                if (ch == '\\' && v[k + 1] != '\0') {
                    char nx = v[k + 1];
                    if (nx == 't') { ch = '\t'; k++; }
                    else if (nx == 'n') { ch = '\n'; k++; }
                    else if (nx == 'r') { ch = '\r'; k++; }
                    else if (nx == '\\') { ch = '\\'; k++; }
                }
                fsval[n++] = ch;
            }
            fsval[n] = '\0';
            have_fs = 1;
            i++;
            continue;
        }
        if (argv[i][1] == 'v') {
            const char *v = argv[i][2] != '\0' ? &argv[i][2] : NULL;
            if (v == NULL) {
                if (i + 1 >= argc)
                    awk_die("option -v needs name=value");
                v = argv[++i];
            }
            if (nassign >= AWK_MAX_ASSIGN)
                awk_die("too many -v assignments");
            int k = 0;
            int has_eq = 0;
            while (v[k] != '\0' && k < AW_STR - 1) {
                assigns[nassign].text[k] = v[k];
                if (v[k] == '=')
                    has_eq = 1;
                k++;
            }
            assigns[nassign].text[k] = '\0';
            if (!has_eq || assigns[nassign].text[0] == '=')
                awk_die("option -v needs name=value");
            nassign++;
            i++;
            continue;
        }
        if (argv[i][1] == 'f') {
            const char *path = argv[i][2] != '\0' ? &argv[i][2] : NULL;
            if (path == NULL) {
                if (i + 1 >= argc)
                    awk_die("option -f needs a program file");
                path = argv[++i];
            }
            if (awk_read_prog_file(path, prog, (int)sizeof prog) != 0) {
                awk_err("cannot open program file '", path, "'");
                wc_exit(2);
            }
            used_f = 1;
            i++;
            continue;
        }
        awk_err("invalid option '", argv[i], "'");
        wc_exit(2);
    }

    if (!used_f) {
        if (i >= argc) {
            ut_err("usage: awk [-F fs] [-v var=val] [-f progfile] 'program' [file ...]\n");
            wc_exit(2);
        }
        int n = 0;
        const char *p = argv[i++];
        while (p[n] != '\0' && n < AWK_PROG_MAX - 1) {
            prog[n] = p[n];
            n++;
        }
        prog[n] = '\0';
    }

    aw_init(&g_awk, awk_out, NULL);
    {
        /* Character type from LC_ALL > LC_CTYPE > LANG (UTF-8 or byte). */
        char loc[LOC_NAME_MAX];
        loc_env_ctype(loc, (int)sizeof loc);
        aw_set_locale(&g_awk, loc);
    }
    for (int a = 0; a < nassign; a++) {
        const char *text = assigns[a].text;
        int eq = 0;
        while (text[eq] != '\0' && text[eq] != '=')
            eq++;
        char name[32];
        aw_copy(name, (int)sizeof name, text);
        if (eq < (int)sizeof name)
            name[eq] = '\0';
        aw_set_var_api(&g_awk, name, text + eq + 1);
    }
    if (have_fs)
        aw_set_var_api(&g_awk, "FS", fsval);

    if (aw_parse(&g_awk, prog) < 0) {
        awk_err("syntax error: ", g_awk.err, NULL);
        wc_exit(2);
    }
    if (aw_run_begin(&g_awk) < 0) {
        awk_err(g_awk.err, NULL, NULL);
        wc_exit(2);
    }

    if (!g_awk.exiting) {
        int files = argc - i;
        if (files <= 0) {
            if (!wc_stdin_piped()) {
                awk_die("no input files, and stdin here is the keyboard");
            }
            int first = 1;
            struct ut_reader r;
            char line[AW_LINE];
            ut_reader_init(&r, STDIN_FILENO);
            while (ut_getline(&r, line, (int)sizeof line)) {
                if (aw_run_record(&g_awk, line, "-", first) < 0) {
                    awk_err(g_awk.err, NULL, NULL);
                    wc_exit(2);
                }
                first = 0;
                if (g_awk.exiting)
                    break;
            }
        } else {
            for (int fi = i; fi < argc && !g_awk.exiting; fi++) {
                long fd;
                const char *name = argv[fi];
                if (wc_streq(name, "-")) {
                    if (!wc_stdin_piped()) {
                        awk_die("- is stdin, and stdin here is the keyboard");
                    }
                    fd = STDIN_FILENO;
                } else {
                    fd = wc_open(name);
                    if (fd < 0) {
                        awk_err("cannot open '", name, "'");
                        wc_exit(2);
                    }
                }
                int first = 1;
                struct ut_reader r;
                char line[AW_LINE];
                ut_reader_init(&r, fd);
                while (ut_getline(&r, line, (int)sizeof line)) {
                    if (aw_run_record(&g_awk, line, name, first) < 0) {
                        if (fd != STDIN_FILENO)
                            wc_close(fd);
                        awk_err(g_awk.err, NULL, NULL);
                        wc_exit(2);
                    }
                    first = 0;
                    if (g_awk.exiting)
                        break;
                }
                if (fd != STDIN_FILENO)
                    wc_close(fd);
            }
        }
    }
    awk_finish();
}
