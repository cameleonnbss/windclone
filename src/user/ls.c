/* WindClone — /bin/ls: POSIX directory listing (-a -l -r -t -S -1 -R). */
#include "utools.h"

#define LS_MAX 256
#define LS_DEPTH 8

struct ls_ent {
    char name[64];
    struct wc_stat st;
};

static struct ls_ent ents[LS_MAX];
static int opt_l, opt_r, opt_t, opt_S, opt_R, opt_one;
static char ls_names[LS_MAX][64];
static int ls_rc;

static int name_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int ent_cmp(const void *pa, const void *pb)
{
    const struct ls_ent *a = pa, *b = pb;
    int c = 0;
    if (opt_t) {
        if (a->st.mtime != b->st.mtime)
            c = a->st.mtime < b->st.mtime ? -1 : 1;
    } else if (opt_S) {
        if (a->st.size != b->st.size)
            c = a->st.size < b->st.size ? -1 : 1;
    }
    if (c == 0)
        c = name_cmp(a->name, b->name);
    return opt_r ? -c : c;
}

static void put_dec(unsigned long v)
{
    char b[24];
    int n = 0;
    if (v == 0)
        b[n++] = '0';
    while (v) { b[n++] = (char)('0' + v % 10); v /= 10; }
    char out[24];
    for (int i = 0; i < n; i++)
        out[i] = b[n - 1 - i];
    wc_write(STDOUT_FILENO, out, (unsigned long)n);
}

static void put_str(const char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    wc_write(STDOUT_FILENO, s, n);
}

static void put_mode(unsigned mode)
{
    char m[11];
    m[0] = (mode & 0170000) == 0040000 ? 'd' :
           (mode & 0170000) == 0120000 ? 'l' :
           (mode & 0170000) == 0010000 ? 'p' :
           (mode & 0170000) == 0060000 ? 'b' :
           (mode & 0170000) == 0020000 ? 'c' : '-';
    m[1] = mode & 0400 ? 'r' : '-';
    m[2] = mode & 0200 ? 'w' : '-';
    if (mode & 04000)
        m[3] = mode & 0100 ? 's' : 'S';
    else
        m[3] = mode & 0100 ? 'x' : '-';
    m[4] = mode & 040 ? 'r' : '-';
    m[5] = mode & 020 ? 'w' : '-';
    if (mode & 02000)
        m[6] = mode & 010 ? 's' : 'S';
    else
        m[6] = mode & 010 ? 'x' : '-';
    m[7] = mode & 04 ? 'r' : '-';
    m[8] = mode & 02 ? 'w' : '-';
    if (mode & 01000)
        m[9] = mode & 01 ? 't' : 'T';
    else
        m[9] = mode & 01 ? 'x' : '-';
    m[10] = ' ';
    wc_write(STDOUT_FILENO, m, 10);
}

static void print_ent(const struct ls_ent *e)
{
    if (opt_l) {
        put_mode(e->st.mode);
        if ((e->st.mode & 0170000) == 0020000 ||
            (e->st.mode & 0170000) == 0060000) {
            put_dec((unsigned long)e->st.rdev_major);
            put_str(", ");
            put_dec((unsigned long)e->st.rdev_minor);
        } else {
            put_dec((unsigned long)e->st.size);
        }
        put_str(" ");
        put_str(e->name);
        put_str("\n");
    } else {
        put_str(e->name);
        put_str(opt_one ? "\n" : "  ");
    }
}

static void ls_dir(const char *path, int depth, int header)
{
    struct wc_dirent de;
    int n = 0;
    for (unsigned long i = 0; i < 512 && n < LS_MAX; i++) {
        if (wc_readdir(path, i, &de) != 0)
            break;
        if (de.name[0] == '\0')
            continue;
        if (de.name[0] == '.' && de.name[1] == '\0')
            continue;
        if (de.name[0] == '.' && de.name[1] == '.' && de.name[2] == '\0')
            continue;
        int k = 0;
        while (de.name[k] && k < 63) {
            ents[n].name[k] = de.name[k];
            k++;
        }
        ents[n].name[k] = '\0';
        char full[UT_PATH_MAX];
        ut_join(full, sizeof full, path, ents[n].name);
        ents[n].st.size = 0;
        ents[n].st.mtime = 0;
        ents[n].st.mode = 0;
        wc_stat(full, &ents[n].st);
        n++;
    }
    /* simple insertion sort keeps the image small and needs no libc qsort */
    for (int i = 1; i < n; i++) {
        struct ls_ent key = ents[i];
        int j = i - 1;
        while (j >= 0 && ent_cmp(&ents[j], &key) > 0) {
            ents[j + 1] = ents[j];
            j--;
        }
        ents[j + 1] = key;
    }
    if (header && n > 0) {
        if (depth > 0)
            put_str("\n");
        put_str(path);
        put_str(":\n");
    }
    for (int i = 0; i < n; i++) {
        print_ent(&ents[i]);
        if (opt_l) {
            char full[UT_PATH_MAX];
            ut_join(full, sizeof full, path, ents[i].name);
            if ((ents[i].st.mode & 0170000) == 0040000) {
                /* plain ls lists the directory itself; recursion follows it */
            }
        }
    }
    if (!opt_l && !opt_one && n > 0)
        put_str("\n");
    if (opt_R && depth < LS_DEPTH) {
        /* copy names because recursion overwrites the shared table */
        int count = n;
        for (int i = 0; i < count; i++) {
            int k = 0;
            while (ents[i].name[k] && k < 63) { ls_names[i][k] = ents[i].name[k]; k++; }
            ls_names[i][k] = '\0';
        }
        for (int i = 0; i < count; i++) {
            char full[UT_PATH_MAX];
            ut_join(full, sizeof full, path, ls_names[i]);
            struct wc_stat st;
            if (wc_stat(full, &st) == 0 && (st.mode & 0170000) == 0040000)
                ls_dir(full, depth + 1, 1);
        }
    }
}

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) { i++; break; }
        for (int k = 1; argv[i][k]; k++) {
            char c = argv[i][k];
            if (c == 'a') { /* dot entries are skipped by the VFS listing */ }
            else if (c == 'l') opt_l = 1;
            else if (c == 'r') opt_r = 1;
            else if (c == 't') opt_t = 1;
            else if (c == 'S') opt_S = 1;
            else if (c == 'R') opt_R = 1;
            else if (c == '1') opt_one = 1;
            else {
                ut_err2("ls: invalid option '", argv[i]);
                wc_exit(2);
            }
        }
        i++;
    }
    if (argc - i == 0) {
        ls_dir(".", 0, 0);
        wc_exit(ls_rc);
    }
    int multi = argc - i > 1;
    for (int a = i; a < argc; a++) {
        struct wc_stat st;
        if (wc_stat(argv[a], &st) != 0) {
            ut_err2("ls: cannot access '", argv[a]);
            ls_rc = 1;
            continue;
        }
        if ((st.mode & 0170000) == 0040000) {
            ls_dir(argv[a], 0, multi);
        } else {
            /* single file operand */
            if (opt_l) {
                struct ls_ent e;
                int k = 0;
                while (argv[a][k] && k < 63) { e.name[k] = argv[a][k]; k++; }
                e.name[k] = '\0';
                e.st = st;
                print_ent(&e);
            } else {
                put_str(argv[a]);
                put_str("\n");
            }
        }
    }
    wc_exit(ls_rc);
}
