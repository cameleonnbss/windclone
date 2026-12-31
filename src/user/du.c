/* WindClone — /bin/du: estimate file space usage (0.1.560).
 *
 * Walks files and directories with lstat/readdir and sums regular file sizes.
 * Default output is 1K blocks rounded up per file; -h prints human sizes,
 * -s prints only the total of each argument, -a also prints every file,
 * -L follows symbolic links instead of lstat.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "dfdu_core.h"

static int opt_all;
static int opt_sum;
static int opt_human;
static int opt_follow;
static int rc;

static void put_text(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static void put_size(uint64_t bytes)
{
    if (opt_human) {
        char b[24];
        dfd_human(bytes, b, (int)sizeof b);
        put_text(b);
    } else {
        wc_put_dec(STDOUT_FILENO, (unsigned long)dfd_blocks(bytes));
    }
}

static void emit(const char *path, uint64_t bytes)
{
    put_size(bytes);
    wc_write(STDOUT_FILENO, "\t", 1);
    put_text(path);
    wc_write(STDOUT_FILENO, "\n", 1);
}

static int name_ok(const char *n, unsigned long l)
{
    if (l == 0)
        return 0;
    if (l == 1 && n[0] == '.')
        return 0;
    if (l == 2 && n[0] == '.' && n[1] == '.')
        return 0;
    return 1;
}

static uint64_t walk(const char *path, int depth)
{
    struct wc_stat st;
    if ((opt_follow ? wc_stat(path, &st) : wc_lstat(path, &st)) != 0) {
        ut_err("du: cannot access '");
        ut_err(path);
        ut_err("'\n");
        rc = 1;
        return 0;
    }
    int isdir = st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR) == WC_S_IFDIR;
    int islnk = st.type == WC_ENTRY_LINK || (st.mode & WC_S_IFLNK) == WC_S_IFLNK;
    uint64_t total;
    if (islnk)
        total = 0;
    else if (isdir)
        total = st.blocks ? (uint64_t)dfd_du_bytes(0, (uint64_t)st.blocks) : 0;
    else
        total = (uint64_t)dfd_du_bytes((uint64_t)st.size, (uint64_t)st.blocks);
    if (isdir && depth < 16) {
        struct wc_dirent de;
        for (unsigned long i = 0; i < 512; i++) {
            if (wc_readdir(path, i, &de) != 0)
                break;
            unsigned long l = wc_strnlen(de.name, sizeof de.name);
            if (!name_ok(de.name, l))
                continue;
            char child[UT_PATH_MAX];
            ut_join(child, (int)sizeof child, path, de.name);
            uint64_t sub = walk(child, depth + 1);
            total += sub;
            if (opt_all && !opt_sum)
                emit(child, sub);
        }
    }
    if (!opt_sum || depth == 0)
        emit(path, total);
    return total;
}

void _start(int argc, char **argv)
{
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        if (wc_streq(argv[i], "--")) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k] != '\0'; k++) {
            char c = argv[i][k];
            if (c == 'a')
                opt_all = 1;
            else if (c == 's')
                opt_sum = 1;
            else if (c == 'h')
                opt_human = 1;
            else if (c == 'L')
                opt_follow = 1;
            else if (c == 'k')
                ;
            else {
                ut_err2("du: invalid option '", argv[i]);
                ut_err("usage: du [-aLshk] [FILE...]\n");
                wc_exit(2);
            }
        }
        i++;
    }
    if (i >= argc) {
        walk(".", 0);
    } else {
        for (; i < argc; i++)
            walk(argv[i], 0);
    }
    wc_exit(rc);
}
