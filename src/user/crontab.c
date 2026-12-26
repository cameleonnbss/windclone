/* WindClone — /bin/crontab: list, install and remove /etc/crontab.
 *
 *   crontab -l        print /etc/crontab
 *   crontab FILE      validate FILE and install it as /etc/crontab
 *   crontab -         read the crontab from stdin (piped) and install it
 *   crontab -r        remove /etc/crontab
 *
 * Validation uses src/user/cron_core.h (same parser as crond), so an invalid
 * crontab is rejected with the offending line number before anything is
 * written.  Exit status: 0 success, 1 error (missing crontab, invalid line,
 * I/O failure, bad usage).
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "cron_core.h"

#define CRONTAB_PATH     "/etc/crontab"
#define CRONTAB_MAX      8192

static char ct_buf[CRONTAB_MAX + 1];

static void ct_err(const char *a, const char *b)
{
    ut_err("crontab: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static void ct_usage(void)
{
    ut_err("usage: crontab -l | -r | FILE | -\n");
}

static int ct_install(const char *path)
{
    int from_stdin = wc_streq(path, "-");
    long n;
    if (from_stdin) {
        if (!wc_stdin_piped()) {
            ct_err("stdin here is the keyboard", NULL);
            return -1;
        }
        n = ut_read_fd(STDIN_FILENO, ct_buf, CRONTAB_MAX);
    } else {
        n = ut_read_file(path, ct_buf, CRONTAB_MAX);
        if (n < 0) {
            ct_err("cannot open '", path);
            return -1;
        }
    }
    if (n >= CRONTAB_MAX) {
        ct_err("crontab file too large (8192 bytes max)", NULL);
        return -1;
    }
    ct_buf[n] = '\0';

    struct cron_table tab;
    if (cron_parse(ct_buf, (unsigned long)n, &tab) != 0) {
        ut_err("crontab: ");
        ut_err(from_stdin ? "stdin" : path);
        ut_err(":");
        ut_put_num(STDERR_FILENO, (unsigned long)tab.err_line);
        ut_err(": ");
        ut_err(tab.err);
        ut_err("\n");
        return -1;
    }
    if (ut_mkdir_p("/etc") != 0) {
        ct_err("cannot create /etc", NULL);
        return -1;
    }
    long fd = wc_open_flags(CRONTAB_PATH, WC_O_WRONLY | WC_O_CREAT |
                                           WC_O_TRUNC);
    if (fd < 0) {
        ct_err("cannot write ", CRONTAB_PATH);
        return -1;
    }
    int wr = ut_write_all(fd, ct_buf, (int)n);
    wc_close(fd);
    if (wr != 0) {
        ct_err("write error on ", CRONTAB_PATH);
        return -1;
    }
    (void)wc_chmod(CRONTAB_PATH, 0644);
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        ct_usage();
        wc_exit(1);
    }
    const char *a = argv[1];
    if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
        ut_err("usage: crontab -l | -r | FILE | -\n");
        wc_exit(0);
    }
    if (wc_streq(a, "-l")) {
        long n = ut_read_file(CRONTAB_PATH, ct_buf, CRONTAB_MAX);
        if (n < 0) {
            ct_err("no crontab installed", NULL);
            wc_exit(1);
        }
        if (ut_write_all(STDOUT_FILENO, ct_buf, (int)n) != 0) {
            ct_err("write error on stdout", NULL);
            wc_exit(1);
        }
        wc_exit(0);
    }
    if (wc_streq(a, "-r")) {
        if (ut_exists(CRONTAB_PATH)) {
            if (wc_unlink(CRONTAB_PATH) != 0) {
                ct_err("cannot remove ", CRONTAB_PATH);
                wc_exit(1);
            }
            wc_exit(0);
        }
        long n = ut_read_file(CRONTAB_PATH, ct_buf, 1);
        if (n >= 0) {
            ct_err("cannot remove ", CRONTAB_PATH);
            wc_exit(1);
        }
        ct_err("no crontab to remove", NULL);
        wc_exit(1);
    }
    if (a[0] == '-' && a[1] != '\0' && !wc_streq(a, "-")) {
        ct_err("invalid option '", a);
        ct_usage();
        wc_exit(1);
    }
    if (argc > 2) {
        ct_err("too many arguments", NULL);
        ct_usage();
        wc_exit(1);
    }
    wc_exit(ct_install(a) == 0 ? 0 : 1);
}
