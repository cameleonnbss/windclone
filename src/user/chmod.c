/* WindClone — /bin/chmod: change permission bits (octal modes, -R).
 * Un mode symbolique (-R u+x ...) est evalue pour chaque entree par rapport
 * a son propre mode (0.1.897).
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static int parse_octal(const char *s, long *out)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    long v = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '7')
            return -1;
        v = (v << 3) | (s[i] - '0');
        if (v > 07777)
            return -1;
    }
    *out = v;
    return 0;
}

/* Apply one symbolic clause such as u+x, go-w, a=r or +x to a mode.
 * 'X' sets x only for a directory or when an execute bit is already set. */
static int apply_clause(long cur, const char *cl, int is_dir, long *out)
{
    int who = 0;
    int k = 0;
    while (cl[k] == 'u' || cl[k] == 'g' || cl[k] == 'o' || cl[k] == 'a') {
        if (cl[k] == 'u') who |= 0700;
        else if (cl[k] == 'g') who |= 0070;
        else if (cl[k] == 'o') who |= 0007;
        else who |= 0777;
        k++;
    }
    if (who == 0)
        who = 0777;
    char op = cl[k];
    if (op != '+' && op != '-' && op != '=')
        return -1;
    k++;
    long bits = 0;
    while (cl[k] != '\0') {
        char c = cl[k++];
        if (c == 'r') bits |= 0444;
        else if (c == 'w') bits |= 0222;
        else if (c == 'x') bits |= 0111;
        else if (c == 'X') {
            if (is_dir || (cur & 0111))
                bits |= 0111;
        } else return -1;
    }
    long m = cur & 07777;
    if (op == '=') {
        m &= ~who;
        m |= bits & who;
    } else if (op == '+') {
        m |= bits & who;
    } else {
        m &= ~(bits & who);
    }
    *out = m;
    return 0;
}

static int parse_symbolic(const char *spec, long cur, int is_dir, long *out)
{
    long m = cur & 07777;
    int start = 0;
    for (int i = 0; ; i++) {
        if (spec[i] == ',' || spec[i] == '\0') {
            char clause[32];
            int n = i - start;
            if (n <= 0 || n >= (int)sizeof clause)
                return -1;
            for (int k = 0; k < n; k++)
                clause[k] = spec[start + k];
            clause[n] = '\0';
            if (apply_clause(m, clause, is_dir, &m) != 0)
                return -1;
            if (spec[i] == '\0')
                break;
            start = i + 1;
        }
    }
    *out = m;
    return 0;
}

static int apply_tree(const char *path, long mode, const char *spec,
                      int recursive)
{
    int rc = 0;
    long nm = mode;
    if (spec != NULL) {
        struct wc_stat st;
        if (wc_stat(path, &st) != 0) {
            ut_err2("chmod: cannot change mode of '", path);
            return 1;
        }
        int is_dir = (st.mode & 0170000) == 0040000;
        if (parse_symbolic(spec, (long)(st.mode & 07777), is_dir, &nm) != 0) {
            ut_err2("chmod: invalid mode '", spec);
            wc_exit(2);
        }
    }
    if (wc_chmod(path, nm) != 0) {
        ut_err2("chmod: cannot change mode of '", path);
        return 1;
    }
    if (!recursive || !ut_is_dir(path) || ut_is_symlink(path))
        return 0;
    struct wc_dirent de;
    for (unsigned long i = 0; i < 512; i++) {
        if (wc_readdir(path, i, &de) != 0)
            break;
        unsigned long l = wc_strnlen(de.name, sizeof de.name);
        if (l == 0 || (l == 1 && de.name[0] == '.') ||
            (l == 2 && de.name[0] == '.' && de.name[1] == '.'))
            continue;
        char child[UT_PATH_MAX];
        ut_join(child, sizeof child, path, de.name);
        if (ut_is_symlink(child))
            continue;
        if (apply_tree(child, mode, spec, recursive) != 0)
            rc = 1;
    }
    return rc;
}

void _start(int argc, char **argv)
{
    int recursive = 0;
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            if (argv[i][k] == 'R')
                recursive = 1;
            else {
                ut_err2("chmod: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (argc - i < 2) {
        wc_puts("usage: chmod [-R] MODE FILE...  (octal or symbolic u/g/o/a +-= rwxX)\n");
        wc_exit(2);
    }
    long mode = 0;
    int symbolic = parse_octal(argv[i], &mode) != 0;
    int rc = 0;
    if (!symbolic) {
        for (i++; i < argc; i++)
            if (apply_tree(argv[i], mode, NULL, recursive) != 0)
                rc = 1;
    } else {
        /* Symbolic modes are relative to each entry's own current mode,
         * including every file reached by -R. */
        for (int a = i + 1; a < argc; a++)
            if (apply_tree(argv[a], 0, argv[i], recursive) != 0)
                rc = 1;
    }
    wc_exit(rc);
}
