/* WindClone — /bin/crontab: per-user crontabs.
 *
 *   crontab [-u USER] -l        print the crontab
 *   crontab [-u USER] FILE      validate FILE and install it
 *   crontab [-u USER] -         read from stdin (piped) and install
 *   crontab [-u USER] -e        edit with $EDITOR, then validate/install
 *   crontab [-u USER] -r        remove the crontab
 *
 * The caller's crontab lives in /var/spool/cron/crontabs/USER (root keeps
 * the historical /etc/crontab); -u NAME needs root.  crond runs each user's
 * jobs through /bin/su USER -c ... so they get that account's identity.
 * Validation uses src/user/cron_core.h (same parser as crond).  Exit status:
 * 0 success, 1 error (missing crontab, invalid line, I/O failure, bad usage).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"
#include "cron_core.h"

#define CRONTAB_MAX      8192
#define CT_SPOOL_DIR     "/var/spool/cron/crontabs"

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
    ut_err("usage: crontab [-u USER] -l | -r | -e | FILE | -\n");
}

static void ct_path_for(const char *user, char *out, int cap)
{
    if (wc_streq(user, "root")) {
        const char *p = "/etc/crontab";
        int k = 0;
        for (; p[k] && k + 1 < cap; k++) out[k] = p[k];
        out[k] = '\0';
        return;
    }
    int o = 0;
    const char *p = CT_SPOOL_DIR "/";
    for (int k = 0; p[k] && o + 1 < cap; k++) out[o++] = p[k];
    for (int k = 0; user[k] && o + 1 < cap; k++) out[o++] = user[k];
    out[o] = '\0';
}

static int ct_install(const char *path, const char *dst, unsigned mode,
                      long uid, long gid)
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
    (void)ut_mkdir_p("/etc");
    (void)ut_mkdir_p(CT_SPOOL_DIR);
    long fd = wc_open_flags(dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        ct_err("cannot write ", dst);
        return -1;
    }
    int wr = ut_write_all(fd, ct_buf, (int)n);
    wc_close(fd);
    if (wr != 0) {
        ct_err("write error on ", dst);
        return -1;
    }
    (void)wc_chown(dst, uid, gid);
    (void)wc_chmod(dst, (long)mode);
    wc_disk_sync();
    return 0;
}

static const char *ct_default_editor(void)
{
    return "/bin/vi";
}

static int ct_edit(const char *dst, unsigned mode, long uid, long gid)
{
    char ed[128];
    ed[0] = '\0';
    long gr = wc_getenv("EDITOR", ed, sizeof ed - 1);
    if (gr != 0 || ed[0] == '\0') {
        const char *def = ct_default_editor();
        int k = 0;
        for (; def[k]; k++) ed[k] = def[k];
        ed[k] = '\0';
    } else {
        int en = (int)wc_strlen(ed);
        while (en > 0 && (ed[en - 1] == ' ' || ed[en - 1] == '\t'))
            ed[--en] = '\0';
        if (en == 0) {
            const char *def = ct_default_editor();
            int k = 0;
            for (; def[k]; k++) ed[k] = def[k];
            ed[k] = '\0';
        }
    }
    char tmp[96];
    int to = 0;
    const char *pfx = "/tmp/.crontab-edit";
    for (int k = 0; pfx[k]; k++) tmp[to++] = pfx[k];
    tmp[to] = '\0';
    long n = ut_read_file(dst, ct_buf, CRONTAB_MAX);
    long fd = wc_open_flags(tmp, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        ct_err("cannot create edit file", NULL);
        return -1;
    }
    if (n > 0)
        (void)ut_write_all(fd, ct_buf, (int)n);
    wc_close(fd);
    (void)wc_chmod(tmp, 0600);
    char *av[3];
    av[0] = ed;
    av[1] = tmp;
    av[2] = 0;
    char *envp[3];
    envp[0] = (char *)"PATH=/bin:/sbin:/usr/bin:/usr/sbin";
    envp[1] = (char *)"HOME=/tmp";
    envp[2] = 0;
    /* fork + exec (not spawn): the editor may be a #! script under /tmp. */
    long pid = wc_fork();
    if (pid == 0) {
        wc_exec(ed, 2, av, envp);
        wc_exit(127);
    }
    if (pid < 0) {
        ct_err("cannot run editor ", ed);
        ct_err(" (set EDITOR)", NULL);
        wc_unlink(tmp);
        return -1;
    }
    int code = 0;
    wc_waitpid(pid, &code, 0);
    if (code < 0)
        code = 128 + (-code);
    if (code != 0) {
        ct_err("editor exited with status ", NULL);
        wc_unlink(tmp);
        return -1;
    }
    int rc = ct_install(tmp, dst, mode, uid, gid);
    wc_unlink(tmp);
    return rc;
}

void _start(int argc, char **argv)
{
    static char pwb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    char self[64];
    account_caller_name(self, (int)sizeof self);
    uint32_t uid = account_caller_uid();

    const char *target_user = self;
    const char *op = NULL;
    int have_u = 0;
    int edit = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-u")) {
            if (i + 1 >= argc) {
                ct_err("-u needs a user", NULL);
                wc_exit(1);
            }
            target_user = argv[++i];
            have_u = 1;
        } else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: crontab [-u USER] -l | -r | -e | FILE | -\n");
            wc_exit(0);
        } else if (wc_streq(a, "-l") || wc_streq(a, "-r") ||
                   wc_streq(a, "-e")) {
            op = a;
            if (wc_streq(a, "-e"))
                edit = 1;
        } else if (a[0] == '-' && a[1] != '\0' && !wc_streq(a, "-")) {
            ct_err("invalid option '", a);
            ct_usage();
            wc_exit(1);
        } else if (op == NULL) {
            op = a;
        } else {
            ct_err("too many arguments", NULL);
            ct_usage();
            wc_exit(1);
        }
    }
    if (op == NULL) {
        ct_usage();
        wc_exit(1);
    }
    struct wp_user tu;
    if (!wp_find_user_name(pwb, target_user, &tu)) {
        ct_err("unknown user '", target_user);
        wc_exit(1);
    }
    if (have_u && uid != 0 && !wc_streq(target_user, self)) {
        ct_err("only root may use -u for another user", NULL);
        wc_exit(1);
    }
    char dst[128];
    ct_path_for(target_user, dst, (int)sizeof dst);
    unsigned mode = wc_streq(target_user, "root") ? 0644u : 0600u;

    if (wc_streq(op, "-l")) {
        long n = ut_read_file(dst, ct_buf, CRONTAB_MAX);
        if (n < 0) {
            ct_err("no crontab installed for ", target_user);
            wc_exit(1);
        }
        if (ut_write_all(STDOUT_FILENO, ct_buf, (int)n) != 0) {
            ct_err("write error on stdout", NULL);
            wc_exit(1);
        }
        wc_exit(0);
    }
    if (wc_streq(op, "-r")) {
        if (ut_exists(dst)) {
            if (wc_unlink(dst) != 0) {
                ct_err("cannot remove ", dst);
                wc_exit(1);
            }
            wc_disk_sync();
            wc_exit(0);
        }
        ct_err("no crontab to remove", NULL);
        wc_exit(1);
    }
    if (edit) {
        if (argc > 3 && argc > 2) {
            /* -e plus extra args already checked above */
        }
        wc_exit(ct_edit(dst, mode, (long)tu.uid, (long)tu.gid) == 0 ? 0 : 1);
    }
    wc_exit(ct_install(op, dst, mode, (long)tu.uid, (long)tu.gid) == 0 ? 0 : 1);
}
