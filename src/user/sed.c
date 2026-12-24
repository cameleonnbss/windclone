/* WindClone — /bin/sed: minimal stream editor.
 * Supports s/PATTERN/REPLACEMENT/[g][p], -n and -e SCRIPT.
 * The pattern is literal text (not a regular expression).
 * SPDX-License-Identifier: MIT */
#include "utools.h"

#define SED_PAT 128
#define SED_REPL 128

struct sed_prog {
    char pat[SED_PAT];
    char repl[SED_REPL];
    int global;
    int print;
    int ok;
};

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static int parse_script(const char *script, struct sed_prog *p)
{
    int n = 0;
    p->global = p->print = p->ok = 0;
    if (script[0] != 's' || script[1] == '\0')
        return -1;
    char delim = script[1];
    int i = 2;
    while (script[i] != '\0' && script[i] != delim) {
        if (n < SED_PAT - 1)
            p->pat[n++] = script[i];
        i++;
    }
    if (script[i] != delim)
        return -1;
    p->pat[n] = '\0';
    i++;
    n = 0;
    while (script[i] != '\0' && script[i] != delim) {
        if (n < SED_REPL - 1)
            p->repl[n++] = script[i];
        i++;
    }
    if (script[i] != delim)
        return -1;
    p->repl[n] = '\0';
    i++;
    while (script[i] != '\0') {
        if (script[i] == 'g')
            p->global = 1;
        else if (script[i] == 'p')
            p->print = 1;
        else if (script[i] != ' ' && script[i] != '\t')
            return -1;
        i++;
    }
    p->ok = 1;
    return 0;
}

/* Apply the substitution to line.  Returns 1 when something changed. */
static int apply_sub(const struct sed_prog *p, const char *line, char *out,
                     int cap)
{
    int plen = (int)wc_strlen(p->pat);
    int rlen = (int)wc_strlen(p->repl);
    int o = 0, changed = 0;
    if (plen == 0) {
        int n = 0;
        while (line[n] != '\0' && n < cap - 1) {
            out[n] = line[n];
            n++;
        }
        out[n] = '\0';
        return 0;
    }
    int i = 0;
    while (line[i] != '\0') {
        int match = 1;
        for (int k = 0; k < plen; k++) {
            if (line[i + k] != p->pat[k]) {
                match = 0;
                break;
            }
        }
        if (match) {
            for (int k = 0; k < rlen && o < cap - 1; k++)
                out[o++] = p->repl[k];
            i += plen;
            changed = 1;
            if (!p->global) {
                while (line[i] != '\0' && o < cap - 1)
                    out[o++] = line[i++];
                break;
            }
        } else {
            if (o < cap - 1)
                out[o++] = line[i];
            i++;
        }
    }
    out[o] = '\0';
    return changed;
}

static int sed_stream(long fd, const struct sed_prog *p, int quiet)
{
    struct ut_reader r;
    char line[UT_LINE_MAX];
    char out[UT_LINE_MAX * 2];
    ut_reader_init(&r, fd);
    while (ut_getline(&r, line, sizeof line)) {
        int changed = apply_sub(p, line, out, sizeof out);
        if (!quiet)
            put_text(out);
        else if (p->print && changed)
            put_text(out);
        if (!quiet || (p->print && changed))
            wc_write(STDOUT_FILENO, "\n", 1);
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int quiet = 0;
    const char *script = NULL;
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
        if (wc_streq(argv[i], "-e")) {
            if (i + 1 >= argc) {
                ut_err("sed: option -e needs a script\n");
                wc_exit(2);
            }
            script = argv[i + 1];
            i += 2;
            continue;
        }
        if (wc_streq(argv[i], "-ne") || wc_streq(argv[i], "-en")) {
            quiet = 1;
            if (i + 1 >= argc) {
                ut_err("sed: option -e needs a script\n");
                wc_exit(2);
            }
            script = argv[i + 1];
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
        ut_err("sed: unsupported script (use s/PATTERN/REPLACEMENT/[gp])\n");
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
