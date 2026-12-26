/* WindClone — /bin/texttest: sed addresses/commands and grep basic regex.
 * SPDX-License-Identifier: MIT */
#include "utools.h"

static void out(const char *s)
{
    wc_write(STDOUT_FILENO, s, wc_strlen(s));
}

static const char *data =
    "alpha one\n"
    "beta two\n"
    "gamma three\n"
    "delta 42\n"
    "omega 7\n";

static int run_capture(const char *path, char **argv, int argc,
                       char *cap, int capsz, int *status)
{
    const char *cap_path = "/tmp/texttest-cap";
    wc_unlink(cap_path);
    long pid = wc_fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        long fd = wc_open_flags(cap_path,
                                WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0)
            wc_exit(97);
        if (fd != STDOUT_FILENO) {
            if (wc_dup2(fd, STDOUT_FILENO) != STDOUT_FILENO)
                wc_exit(98);
            wc_close(fd);
        }
        wc_exec(path, argc, argv, 0);
        wc_exit(99);
    }
    int st = -1;
    if (wc_waitpid(pid, &st, 0) != pid)
        return -1;
    *status = st;
    long fd = wc_open(cap_path);
    if (fd < 0)
        return -1;
    int n = 0;
    for (;;) {
        char buf[128];
        long k = wc_read(fd, buf, sizeof buf);
        if (k <= 0)
            break;
        for (long i = 0; i < k; i++)
            if (n < capsz - 1)
                cap[n++] = buf[i];
    }
    cap[n] = '\0';
    wc_close(fd);
    wc_unlink(cap_path);
    return n;
}

static int check_cmd(const char *path, int argc, char **argv,
                     const char *expect, int expect_status)
{
    char cap[1024];
    int st = 0;
    if (run_capture(path, argv, argc, cap, sizeof cap, &st) < 0)
        return 1;
    if (st != expect_status)
        return 2;
    if (!wc_streq(cap, expect))
        return 3;
    return 0;
}

static int check_file(const char *path, const char *expect)
{
    long fd = wc_open(path);
    if (fd < 0)
        return 1;
    char buf[256];
    int n = 0;
    for (;;) {
        long k = wc_read(fd, buf + n, sizeof buf - 1 - (unsigned)n);
        if (k <= 0)
            break;
        n += (int)k;
        if (n >= (int)sizeof buf - 1)
            break;
    }
    buf[n] = '\0';
    wc_close(fd);
    return wc_streq(buf, expect) ? 0 : 2;
}

static int test_sed(const char *path)
{
    char *a1[] = { "sed", "-n", "2p", (char *)path, 0 };
    int r = check_cmd("/bin/sed", 4, a1, "beta two\n", 0);
    if (r) return 10 + r;

    char *a2[] = { "sed", "1,2d", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a2,
                  "gamma three\ndelta 42\nomega 7\n", 0);
    if (r) return 20 + r;

    char *a3[] = { "sed", "s/[0-9]\\+/NUM/g", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a3,
                  "alpha one\nbeta two\ngamma three\n"
                  "delta NUM\nomega NUM\n", 0);
    if (r) return 30 + r;

    char *a4[] = { "sed", "-n", "/^g/p", (char *)path, 0 };
    r = check_cmd("/bin/sed", 4, a4, "gamma three\n", 0);
    if (r) return 40 + r;

    char *a5[] = { "sed", "s/[0-9]\\+/<&>/", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a5,
                  "alpha one\nbeta two\ngamma three\n"
                  "delta <42>\nomega <7>\n", 0);
    if (r) return 50 + r;

    char *a6[] = { "sed", "$s/7/SEVEN/", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a6,
                  "alpha one\nbeta two\ngamma three\n"
                  "delta 42\nomega SEVEN\n", 0);
    if (r) return 60 + r;

    char *a7[] = { "sed", "-n", "2!p", (char *)path, 0 };
    r = check_cmd("/bin/sed", 4, a7,
                  "alpha one\ngamma three\ndelta 42\nomega 7\n", 0);
    if (r) return 70 + r;

    char *a8b[] = { "sed", "-n", "-e", "2p", (char *)path, 0 };
    r = check_cmd("/bin/sed", 5, a8b, "beta two\n", 0);
    if (r) return 80 + r;

    char *a9[] = { "sed", "s/[[:digit:]]\\{2\\}/NN/", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a9,
                  "alpha one\nbeta two\ngamma three\n"
                  "delta NN\nomega 7\n", 0);
    if (r) return 90 + r;

    char *a10[] = { "sed", "s/ALPHA/x/I", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a10,
                  "x one\nbeta two\ngamma three\ndelta 42\nomega 7\n", 0);
    if (r) return 100 + r;

    char *a11[] = { "sed", "1a APPEND", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a11,
                  "alpha one\nAPPEND\nbeta two\ngamma three\n"
                  "delta 42\nomega 7\n", 0);
    if (r) return 110 + r;

    char *a12[] = { "sed", "2i BEFORE", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a12,
                  "alpha one\nBEFORE\nbeta two\ngamma three\n"
                  "delta 42\nomega 7\n", 0);
    if (r) return 120 + r;

    char *a13[] = { "sed", "3c CHANGED", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a13,
                  "alpha one\nbeta two\nCHANGED\ndelta 42\nomega 7\n", 0);
    if (r) return 130 + r;

    char *a14[] = { "sed", "y/ab/AB/", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a14,
                  "AlphA one\nBetA two\ngAmmA three\n"
                  "deltA 42\nomegA 7\n", 0);
    if (r) return 140 + r;

    const char *addpath = "/tmp/texttest-add";
    wc_unlink(addpath);
    long afd = wc_open_flags(addpath, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (afd < 0) return 150;
    wc_write(afd, "EXTRA\n", 6);
    wc_close(afd);
    char *a15[] = { "sed", "2r /tmp/texttest-add", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a15,
                  "alpha one\nbeta two\nEXTRA\ngamma three\n"
                  "delta 42\nomega 7\n", 0);
    wc_unlink(addpath);
    if (r) return 150 + r;

    const char *wpath = "/tmp/texttest-w";
    wc_unlink(wpath);
    char *a16[] = { "sed", "2w /tmp/texttest-w", (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a16, data, 0);
    if (!r) r = check_file(wpath, "beta two\n");
    wc_unlink(wpath);
    if (r) return 160 + r;

    const char *spath = "/tmp/texttest-sedscript";
    wc_unlink(spath);
    long sfd = wc_open_flags(spath, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (sfd < 0) return 170;
    const char *stext = "2a AFTER\ns/[[:digit:]]\\{2\\}/NN/\n";
    wc_write(sfd, stext, wc_strlen(stext));
    wc_close(sfd);
    char *a17[] = { "sed", "-f", (char *)spath, (char *)path, 0 };
    r = check_cmd("/bin/sed", 4, a17,
                  "alpha one\nbeta two\nAFTER\ngamma three\n"
                  "delta NN\nomega 7\n", 0);
    wc_unlink(spath);
    if (r) return 170 + r;

    char *a18[] = { "sed", "1s/\\([[:alpha:]]*\\) \\([[:alpha:]]*\\)/\\2 \\1/",
                    (char *)path, 0 };
    r = check_cmd("/bin/sed", 3, a18,
                  "one alpha\nbeta two\ngamma three\n"
                  "delta 42\nomega 7\n", 0);
    if (r) return 180 + r;

    char *a19[] = { "sed", "-n", "-E", "/alpha|omega/p", (char *)path, 0 };
    r = check_cmd("/bin/sed", 5, a19, "alpha one\nomega 7\n", 0);
    if (r) return 190 + r;

    char *a20[] = { "sed", "-E", "s/[0-9]+/E/", (char *)path, 0 };
    r = check_cmd("/bin/sed", 4, a20,
                  "alpha one\nbeta two\ngamma three\n"
                  "delta E\nomega E\n", 0);
    if (r) return 200 + r;
    out("texttest: sed ok\n");
    return 0;
}

static int test_grep(const char *path)
{
    char *g1[] = { "grep", "-n", "a.*a", (char *)path, 0 };
    int r = check_cmd("/bin/grep", 4, g1, "1:alpha one\n3:gamma three\n", 0);
    if (r) return 10 + r;

    char *g2[] = { "grep", "[0-9]\\+", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g2, "delta 42\nomega 7\n", 0);
    if (r) return 20 + r;

    char *g3[] = { "grep", "^[ab]", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g3, "alpha one\nbeta two\n", 0);
    if (r) return 30 + r;

    char *g4[] = { "grep", "-v", "[0-9]", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g4,
                  "alpha one\nbeta two\ngamma three\n", 0);
    if (r) return 40 + r;

    char *g5[] = { "grep", "-c", "a", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g5, "5\n", 0);
    if (r) return 50 + r;

    char *g6[] = { "grep", "-w", "two", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g6, "beta two\n", 0);
    if (r) return 60 + r;

    char *g7[] = { "grep", "-o", "[0-9]\\+", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g7, "42\n7\n", 0);
    if (r) return 70 + r;

    char *g8[] = { "grep", "cat\\|42", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g8, "delta 42\n", 0);
    if (r) return 80 + r;

    char *g9[] = { "grep", "-x", "beta two", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g9, "beta two\n", 0);
    if (r) return 90 + r;

    char *g10[] = { "grep", "-i", "ALPHA", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g10, "alpha one\n", 0);
    if (r) return 100 + r;

    char *g11[] = { "grep", "-q", "nomatch", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g11, "", 1);
    if (r) return 110 + r;

    char *g12b[] = { "grep", "-hn", "a", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g12b,
                  "1:alpha one\n2:beta two\n3:gamma three\n"
                  "4:delta 42\n5:omega 7\n", 0);
    if (r) return 120 + r;

    char *g13[] = { "grep", "[[:alpha:]]\\{5\\}", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g13,
                  "alpha one\ngamma three\ndelta 42\nomega 7\n", 0);
    if (r) return 130 + r;

    char *g14[] = { "grep", "[[:digit:]]\\{2\\}", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g14, "delta 42\n", 0);
    if (r) return 140 + r;

    char *g15[] = { "grep", "^[[:alpha:]]\\{4\\}[[:space:]]", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g15, "beta two\n", 0);
    if (r) return 150 + r;

    char *g16[] = { "grep", "[[:upper:]]", (char *)path, 0 };
    r = check_cmd("/bin/grep", 3, g16, "", 1);
    if (r) return 160 + r;

    char *g17[] = { "grep", "-o", "[[:alpha:]]\\{5\\}", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g17, "alpha\ngamma\nthree\ndelta\nomega\n", 0);
    if (r) return 170 + r;

    char *g18[] = { "grep", "-E", "alpha|omega", (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g18, "alpha one\nomega 7\n", 0);
    if (r) return 180 + r;

    char *g19[] = { "grep", "-E", "^[[:alpha:]]+[[:space:]][[:digit:]]+",
                    (char *)path, 0 };
    r = check_cmd("/bin/grep", 4, g19, "delta 42\nomega 7\n", 0);
    if (r) return 190 + r;

    char *g20[] = { "grep", "-P", "-o", "\\d+", (char *)path, 0 };
    r = check_cmd("/bin/grep", 5, g20, "42\n7\n", 0);
    if (r) return 200 + r;
    out("texttest: grep ok\n");
    return 0;
}

void _start(int argc, char **argv)
{
    (void)argc; (void)argv;
    const char *path = "/tmp/texttest-data";
    long fd = wc_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) wc_exit(1);
    unsigned len = (unsigned)wc_strlen(data);
    if (wc_write(fd, data, len) != (long)len) wc_exit(2);
    wc_close(fd);
    int r = test_sed(path);
    if (r) {
        out("texttest: FAIL sed ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)r);
        out("\n");
        wc_exit(3);
    }
    r = test_grep(path);
    if (r) {
        out("texttest: FAIL grep ");
        wc_put_dec(STDOUT_FILENO, (unsigned long)r);
        out("\n");
        wc_exit(4);
    }
    wc_unlink(path);
    out("texttest: ALL OK\n");
    wc_exit(0);
}
