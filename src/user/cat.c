/* WindClone — /bin/cat: copy a file's bytes to stdout.
 *
 * The built-in this replaces printed through kprint(), which meant a file's
 * contents were really the kernel's console text: no length limit, no error
 * path, and nothing else could ever reuse it. Here the bytes travel the only
 * route a program has — open(), read() into a buffer the kernel has to
 * validate, write(1) — so this file also proves the VFS works for a caller
 * that knows nothing about it beyond the ABI in wcabi.h.
 *
 * One decision worth stating: read() returning 0 is end of file, and a
 * negative return is an error. Treating both as "stop, exit 0" would let a
 * truncated file pass as a complete one, so the two are handled apart.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "locale_user.h"

#define CHUNK 512                 /* 512 read()s of 4 KiB = a 2 MiB program */

static char buf[CHUNK];

/* Copy `fd` to stdout. Split out of cat_one() because a pipeline stage reads
 * exactly this way from descriptor 0, and a second copy of the EOF-versus-error
 * rule is a second chance to get it wrong: read() returning 0 is end of file,
 * a negative return is an error, and neither is silent. */
static int cat_fd(long fd, const char *path)
{
    for (;;) {
        long n = wc_read(fd, buf, sizeof buf);
        if (n == 0)
            break;                /* clean end of file */
        if (n < 0) {
            /* The whole line, on stderr: a message whose name went to a
             * different stream than its words is a message the redirect splits
             * in half, and `2>` would save " /tmp/x" with no idea what it
             * belongs to. */
            char suf[LOC_VAL_MAX + 4];
            loc_err_suffix(n, suf, (int)sizeof suf);
            wc_eputs("[cat] read failed on ");
            wc_write(STDERR_FILENO, path, wc_strlen(path));
            wc_eputs(suf);
            wc_eputs("\n");
            return 1;
        }
        wc_write(STDOUT_FILENO, buf, (unsigned long)n);
    }
    return 0;
}

/* Open a file and copy it. Returns 0 on a clean copy, 1 on any failure. */
static int cat_one(const char *path)
{
    long fd = wc_open(path);
    int r;

    if (fd < 0) {
        char suf[LOC_VAL_MAX + 4];
        loc_err_suffix(fd, suf, (int)sizeof suf);
        wc_eputs("[cat] cannot open ");
        wc_write(STDERR_FILENO, path, wc_strlen(path));
        wc_eputs(suf);
        wc_eputs("\n");
        return 1;
    }
    r = cat_fd(fd, path);
    wc_close(fd);
    return r;
}

void _start(int argc, char **argv)
{
    int code = 0;

    /* No arguments means standard input, which inside a pipeline is the
     * previous stage's bytes. At a prompt fd 0 is the keyboard, and this
     * keyboard has no end-of-file, so the honest answer is to say so rather
     * than sleep in a read() nobody can complete. wc_stdin_piped() is the
     * kernel's answer to "which one is it?". */
    if (argc <= 1) {
        if (!wc_stdin_piped()) {
            wc_puts("[cat] no input files, and stdin here is the keyboard\n");
            wc_exit(1);
        }
        wc_exit(cat_fd(STDIN_FILENO, "-") != 0 ? 1 : 0);
    }

    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "-")) {
            if (!wc_stdin_piped()) {
                wc_puts("[cat] - is stdin, and stdin here is the keyboard\n");
                code = 1;
                continue;
            }
            if (cat_fd(STDIN_FILENO, "-") != 0)
                code = 1;
            continue;
        }
        if (cat_one(argv[i]) != 0)
            code = 1;
    }

    wc_exit(code);
}
