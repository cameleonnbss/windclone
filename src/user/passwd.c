/* WindClone — /bin/passwd: change an account password (setuid root).
 *
 * Usage: passwd [-d] [-l] [USER]
 *   No USER changes the caller's own password; another name needs root.
 *   The new password is read twice from stdin (a pipe works for scripts).
 *   -d removes the shadow entry (no password, su denies it), -l locks it.
 *   Accounts live in /etc/passwd plus /var/lib/users/passwd; hashes live in
 *   /var/lib/users/shadow (SHA-256 with a per-entry salt).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static void pw_err(const char *a, const char *b)
{
    ut_err("passwd: ");
    ut_err(a);
    if (b != NULL)
        ut_err(b);
    ut_err("\n");
}

static void pw_usage(void)
{
    ut_err("usage: passwd [-d] [-l] [USER]\n");
}

void _start(int argc, char **argv)
{
    int del = 0, lock = 0;
    const char *user = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-d")) del = 1;
        else if (wc_streq(a, "-l")) lock = 1;
        else if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: passwd [-d] [-l] [USER]\n");
            wc_exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("passwd: invalid option '", a, "'");
            wc_exit(2);
        } else if (user == NULL) {
            user = a;
        } else {
            pw_err("too many arguments", NULL);
            wc_exit(2);
        }
    }

    static char pwb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    char self[64];
    account_caller_name(self, (int)sizeof self);
    uint32_t caller = account_caller_uid();
    uint32_t my_uid = caller;
    if (user == NULL)
        user = self;
    (void)pw_usage;

    struct wp_user target;
    if (!wp_find_user_name(pwb, user, &target)) {
        pw_err("unknown user '", user);
        wc_exit(1);
    }
    if (my_uid != 0 && !wc_streq(user, self)) {
        pw_err("permission denied for user '", user);
        wc_exit(1);
    }
    if ((del || lock) && my_uid != 0) {
        pw_err("only root may lock or delete a password", NULL);
        wc_exit(1);
    }

    if (del) {
        if (account_shadow_set(user, NULL, 0) != 0) {
            pw_err("cannot update shadow", NULL);
            wc_exit(1);
        }
        wc_disk_sync();
        ut_err2("passwd: password removed for ", user);
        wc_exit(0);
    }
    if (lock) {
        if (account_shadow_set(user, NULL, 1) != 0) {
            pw_err("cannot update shadow", NULL);
            wc_exit(1);
        }
        wc_disk_sync();
        ut_err2("passwd: password locked for ", user);
        wc_exit(0);
    }

    char pw1[80], pw2[80];
    wc_write(STDERR_FILENO, "New password: ", 14);
    int n1 = account_read_secret(pw1, (int)sizeof pw1);
    wc_write(STDERR_FILENO, "Retype new password: ", 21);
    int n2 = account_read_secret(pw2, (int)sizeof pw2);
    if (n1 <= 0 || n2 <= 0) {
        pw_err("empty password", NULL);
        wc_exit(1);
    }
    if (n1 < 0 || n2 < 0) {
        pw_err("password too long", NULL);
        wc_exit(1);
    }
    if (!wc_streq(pw1, pw2)) {
        pw_err("passwords do not match", NULL);
        wc_exit(1);
    }
    if (account_shadow_set(user, pw1, 0) != 0) {
        pw_err("cannot update shadow", NULL);
        wc_exit(1);
    }
    wc_disk_sync();
    ut_err2("passwd: password updated for ", user);
    wc_exit(0);
}
