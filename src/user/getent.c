/* WindClone — /bin/getent: read account records from the merged databases.
 *
 * Usage: getent passwd|group [NAME|ID]
 *   Prints matching lines from /etc/passwd + /var/lib/users/passwd (or the
 *   group files).  Exit 0 when found (or when listing all), 2 when a name
 *   was given and nothing matched.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static int ge_key_match(const char *line, const char *key)
{
    int i = 0;
    while (key[i] && line[i] == key[i])
        i++;
    return key[i] == '\0' && (line[i] == ':' || line[i] == '\0' ||
                              line[i] == '\n' || line[i] == '\r');
}

void _start(int argc, char **argv)
{
    if (argc < 2 || argc > 3) {
        ut_err("usage: getent passwd|group [NAME|ID]\n");
        wc_exit(2);
    }
    const char *db = argv[1];
    int is_passwd, is_group;
    if (wc_streq(db, "passwd")) {
        is_passwd = 1;
        is_group = 0;
    } else if (wc_streq(db, "group")) {
        is_passwd = 0;
        is_group = 1;
    } else {
        ut_err2("getent: unsupported database '", db);
        wc_exit(2);
    }
    static char buf[ACCOUNT_BUF_MAX];
    if (is_passwd)
        account_read_users(buf, (int)sizeof buf);
    else
        account_read_groups(buf, (int)sizeof buf);
    long n = (long)wc_strlen(buf);
    const char *key = argc == 3 ? argv[2] : NULL;
    int found = 0;
    long p = 0;
    while (p < n) {
        long e = p;
        while (e < n && buf[e] != '\n')
            e++;
        long ll = e - p;
        if (ll > 0 && buf[p + ll - 1] == '\r')
            ll--;
        if (ll > 0) {
            char line[256];
            if (ll < (long)sizeof line) {
                for (long k = 0; k < ll; k++)
                    line[k] = buf[p + k];
                line[ll] = '\0';
                int hit;
                if (key == NULL) {
                    hit = 1;
                } else if (ge_key_match(line, key)) {
                    hit = 1;
                } else if (is_passwd) {
                    /* numeric uid: third field */
                    struct wp_user u;
                    uint32_t want = 0;
                    hit = wp_parse_user(line, &u) &&
                          wp_parse_u32(key, &want) == 0 && u.uid == want;
                } else {
                    struct wp_group g;
                    hit = 0;
                    uint32_t want = 0;
                    if (wp_parse_u32(key, &want) == 0 &&
                        wp_find_group_gid(line, want, &g))
                        hit = 1;
                }
                if (hit) {
                    wc_write(STDOUT_FILENO, line, (unsigned long)ll);
                    wc_write(STDOUT_FILENO, "\n", 1);
                    found++;
                }
            }
        }
        p = (e < n) ? e + 1 : n;
    }
    (void)is_group;
    if (key != NULL && found == 0)
        wc_exit(2);
    wc_exit(0);
}
