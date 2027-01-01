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
static void awk_err(const char *a, const char *b, const char *c);
static void awk_die(const char *msg);

/* ---- input sources and getline bridge ---------------------------------- */
#define AWK_IN_FILES 8
struct awk_in_file {
    char name[UT_PATH_MAX];
    long fd;
    struct ut_reader r;
    int used;
};
struct awk_in_state {
    int argc;
    char **argv;
    int argi;                 /* next argv operand to open */
    int stdin_only;
    long fd;
    int have_reader;
    struct ut_reader r;
    const char *name;
    int first;
    struct awk_in_file files[AWK_IN_FILES];
};
static struct awk_in_state g_in;
static int awk_had_input;

/* output files opened by print/printf > FILE and >> FILE */
#define AWK_OUT_FILES 8
struct awk_out_file {
    char name[UT_PATH_MAX];
    long fd;
    int used;
};
static struct awk_out_file g_outfiles[AWK_OUT_FILES];

/* command pipes for "cmd" | getline: output captured through a temp file */
#define AWK_PIPES 8
struct awk_pipe {
    char cmd[UT_PATH_MAX];
    char tmp[UT_PATH_MAX];
    long fd;
    struct ut_reader r;
    int used;
};
static struct awk_pipe g_pipes[AWK_PIPES];

static void awk_close_pipes(void)
{
    for (int k = 0; k < AWK_PIPES; k++) {
        if (g_pipes[k].used) {
            if (g_pipes[k].fd > 2)
                wc_close(g_pipes[k].fd);
            (void)wc_unlink(g_pipes[k].tmp);
            g_pipes[k].used = 0;
        }
    }
}

static int awk_cb_system(void *ctx, const char *cmd)
{
    (void)ctx;
    if (cmd == NULL)
        return -1;
    char *av[4];
    av[0] = (char *)"sh";
    av[1] = (char *)"-c";
    av[2] = (char *)cmd;
    av[3] = NULL;
    long pid = wc_spawn_args("/bin/sh", 3, av);
    if (pid < 0)
        return -1;
    int code = 0;
    long r;
    do {
        r = wc_waitpid(pid, &code, 0);
    } while (r == WC_EAGAIN);
    if (r < 0)
        return -1;
    if (code < 0)
        return 128 + (-code);
    return code & 0xFF;
}

static int awk_cb_pipe_getline(void *ctx, const char *cmd, char *buf, int cap)
{
    (void)ctx;
    if (cmd == NULL || cmd[0] == '\0')
        return -1;
    struct awk_pipe *p = NULL;
    for (int k = 0; k < AWK_PIPES; k++) {
        if (g_pipes[k].used && wc_streq(g_pipes[k].cmd, cmd)) {
            p = &g_pipes[k];
            break;
        }
    }
    if (p == NULL) {
        int slot = -1;
        for (int k = 0; k < AWK_PIPES; k++) {
            if (!g_pipes[k].used) {
                slot = k;
                break;
            }
        }
        if (slot < 0)
            return -1;
        p = &g_pipes[slot];
        p->cmd[0] = '\0';
        p->tmp[0] = '\0';
        int n = 0;
        for (; cmd[n] != '\0' && n < UT_PATH_MAX - 1; n++)
            p->cmd[n] = cmd[n];
        p->cmd[n] = '\0';
        int to = 0;
        const char *pfx = "/tmp/.awkcmd_";
        for (int k = 0; pfx[k] != '\0' && to < UT_PATH_MAX - 1; k++)
            p->tmp[to++] = pfx[k];
        char num[32];
        int nl = 0;
        long v = wc_getpid();
        if (v == 0)
            num[nl++] = '0';
        while (v > 0) {
            num[nl++] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
        while (nl > 0 && to < UT_PATH_MAX - 1)
            p->tmp[to++] = num[--nl];
        if (to < UT_PATH_MAX - 1)
            p->tmp[to++] = '_';
        v = slot;
        if (v == 0)
            num[nl++] = '0';
        while (v > 0 && nl < (int)sizeof num) {
            num[nl++] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
        while (nl > 0 && to < UT_PATH_MAX - 1)
            p->tmp[to++] = num[--nl];
        p->tmp[to] = '\0';
        char wrapped[UT_PATH_MAX + 96];
        int wo = 0;
        const char *pfx2 = "{ ";
        for (int k = 0; pfx2[k] != '\0'; k++)
            wrapped[wo++] = pfx2[k];
        for (int k = 0; cmd[k] != '\0' && wo < (int)sizeof wrapped - 48; k++)
            wrapped[wo++] = cmd[k];
        const char *suf = "\n} > ";
        for (int k = 0; suf[k] != '\0'; k++)
            wrapped[wo++] = suf[k];
        for (int k = 0; p->tmp[k] != '\0'; k++)
            wrapped[wo++] = p->tmp[k];
        wrapped[wo] = '\0';
        char *av[4];
        av[0] = (char *)"sh";
        av[1] = (char *)"-c";
        av[2] = wrapped;
        av[3] = NULL;
        long pid = wc_spawn_args("/bin/sh", 3, av);
        if (pid < 0)
            return -1;
        int code = 0;
        long wr;
        do {
            wr = wc_waitpid(pid, &code, 0);
        } while (wr == WC_EAGAIN);
        if (wr < 0)
            return -1;
        long fd = wc_open(p->tmp);
        if (fd < 0) {
            (void)wc_unlink(p->tmp);
            return -1;
        }
        p->fd = fd;
        ut_reader_init(&p->r, fd);
        p->used = 1;
    }
    if (ut_getline(&p->r, buf, cap))
        return 1;
    return 0;
}

static void awk_close_outputs(void)
{
    for (int k = 0; k < AWK_OUT_FILES; k++) {
        if (g_outfiles[k].used) {
            if (g_outfiles[k].fd > 2)
                wc_close(g_outfiles[k].fd);
            g_outfiles[k].used = 0;
        }
    }
}

static int awk_cb_write(void *ctx, const char *target, int append,
                        const char *s, int len)
{
    (void)ctx;
    if (target == NULL || target[0] == '\0')
        return -1;
    struct awk_out_file *of = NULL;
    for (int k = 0; k < AWK_OUT_FILES; k++) {
        if (g_outfiles[k].used && wc_streq(g_outfiles[k].name, target)) {
            of = &g_outfiles[k];
            break;
        }
    }
    if (of == NULL) {
        for (int k = 0; k < AWK_OUT_FILES; k++) {
            if (!g_outfiles[k].used) {
                of = &g_outfiles[k];
                break;
            }
        }
        if (of == NULL)
            return -1;
        long flags = WC_O_WRONLY | WC_O_CREAT |
                     (append ? WC_O_APPEND : WC_O_TRUNC);
        long fd = wc_open_flags(target, flags);
        if (fd < 0)
            return -1;
        int n = 0;
        for (; target[n] != '\0' && n < UT_PATH_MAX - 1; n++)
            of->name[n] = target[n];
        of->name[n] = '\0';
        of->fd = fd;
        of->used = 1;
    }
    if (len > 0) {
        long w = wc_write(of->fd, s, (unsigned long)len);
        if (w != (long)len)
            return -1;
    }
    return 0;
}

/* Open the next main input operand; returns 1 when a reader is ready, 0 at
 * end of operands, -1 on an open error (message already written to stderr). */
static int awk_open_next(struct awk_in_state *st)
{
    if (st->have_reader)
        return 1;
    if (st->stdin_only) {
        if (st->argi)
            return 0;
        st->argi = 1;
        if (!wc_stdin_piped())
            return 0;
        st->fd = STDIN_FILENO;
        st->name = "-";
    } else {
        if (st->argi >= st->argc)
            return 0;
        st->name = st->argv[st->argi++];
        if (wc_streq(st->name, "-")) {
            if (!wc_stdin_piped()) {
                awk_err("- is stdin, and stdin here is the keyboard", NULL, NULL);
                return -1;
            }
            st->fd = STDIN_FILENO;
        } else {
            st->fd = wc_open(st->name);
            if (st->fd < 0) {
                awk_err("cannot open '", st->name, "'");
                return -1;
            }
        }
    }
    ut_reader_init(&st->r, st->fd);
    st->first = 1;
    st->have_reader = 1;
    return 1;
}

static int awk_next_line(struct awk_in_state *st, char *buf, int cap,
                         int *first, const char **name)
{
    for (;;) {
        int r = awk_open_next(st);
        if (r <= 0)
            return r;
        if (ut_getline(&st->r, buf, cap)) {
            *first = st->first;
            st->first = 0;
            *name = st->name;
            awk_had_input = 1;
            return 1;
        }
        if (st->fd != STDIN_FILENO)
            wc_close(st->fd);
        st->have_reader = 0;
    }
}

static int awk_cb_getline(void *ctx, const char *file, char *buf, int cap,
                          int *first, const char **name)
{
    struct awk_in_state *st = (struct awk_in_state *)ctx;
    if (file == NULL) {
        int r = awk_next_line(st, buf, cap, first, name);
        if (r < 0)
            wc_exit(2);
        return r;
    }
    if (file[0] == '\0')
        return -1;
    struct awk_in_file *fe = NULL;
    for (int k = 0; k < AWK_IN_FILES; k++) {
        if (st->files[k].used && wc_streq(st->files[k].name, file)) {
            fe = &st->files[k];
            break;
        }
    }
    if (fe == NULL) {
        for (int k = 0; k < AWK_IN_FILES; k++) {
            if (!st->files[k].used) {
                fe = &st->files[k];
                break;
            }
        }
        if (fe == NULL)
            return -1;
        long fd = wc_open(file);
        if (fd < 0)
            return -1;
        int n = 0;
        for (; file[n] != '\0' && n < UT_PATH_MAX - 1; n++)
            fe->name[n] = file[n];
        fe->name[n] = '\0';
        fe->fd = fd;
        fe->used = 1;
        ut_reader_init(&fe->r, fd);
    }
    if (ut_getline(&fe->r, buf, cap)) {
        *first = 0;
        if (name != NULL)
            *name = fe->name;
        return 1;
    }
    return 0;
}

static int awk_cb_close(void *ctx, const char *file)
{
    struct awk_in_state *st = (struct awk_in_state *)ctx;
    for (int k = 0; k < AWK_PIPES; k++) {
        if (g_pipes[k].used && wc_streq(g_pipes[k].cmd, file)) {
            if (g_pipes[k].fd > 2)
                wc_close(g_pipes[k].fd);
            (void)wc_unlink(g_pipes[k].tmp);
            g_pipes[k].used = 0;
            return 0;
        }
    }
    for (int k = 0; k < AWK_IN_FILES; k++) {
        if (st->files[k].used && wc_streq(st->files[k].name, file)) {
            if (st->files[k].fd > 2)
                wc_close(st->files[k].fd);
            st->files[k].used = 0;
            return 0;
        }
    }
    for (int k = 0; k < AWK_OUT_FILES; k++) {
        if (g_outfiles[k].used && wc_streq(g_outfiles[k].name, file)) {
            if (g_outfiles[k].fd > 2)
                wc_close(g_outfiles[k].fd);
            g_outfiles[k].used = 0;
            return 0;
        }
    }
    return -1;
}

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
    awk_close_outputs();
    awk_close_pipes();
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
    g_in.argc = argc;
    g_in.argv = argv;
    g_in.stdin_only = (argc - i <= 0);
    g_in.argi = g_in.stdin_only ? 0 : i;
    g_in.have_reader = 0;
    g_in.fd = -1;
    g_in.first = 1;
    g_awk.getline_ctx = &g_in;
    g_awk.getline_fn = awk_cb_getline;
    g_awk.close_fn = awk_cb_close;
    g_awk.write_fn = awk_cb_write;
    g_awk.write_ctx = NULL;
    g_awk.system_fn = awk_cb_system;
    g_awk.system_ctx = NULL;
    g_awk.pipe_getline_fn = awk_cb_pipe_getline;
    g_awk.pipe_ctx = &g_in;
    if (aw_run_begin(&g_awk) < 0) {
        awk_err(g_awk.err, NULL, NULL);
        wc_exit(2);
    }

    if (!g_awk.exiting) {
        /* POSIX: a program made only of BEGIN rules reads no input. */
        int need_input = 0;
        for (int ri = 0; ri < g_awk.nrules; ri++) {
            if (g_awk.rules[ri].kind != RK_BEGIN) {
                need_input = 1;
                break;
            }
        }
        int r = 0;
        if (need_input) {
            int files = argc - i;
            if (files <= 0 && !wc_stdin_piped())
                awk_die("no input files, and stdin here is the keyboard");
            char line[AW_LINE];
            int first = 0;
            const char *name = NULL;
            while (!g_awk.exiting &&
                   (r = awk_next_line(&g_in, line, (int)sizeof line, &first, &name)) == 1) {
                if (aw_run_record(&g_awk, line, name, first) < 0) {
                    awk_err(g_awk.err, NULL, NULL);
                    wc_exit(2);
                }
            }
        }
        if (r < 0)
            wc_exit(2);
    }
    awk_finish();
}
