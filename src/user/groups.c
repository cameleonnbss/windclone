/* WindClone — /bin/groups: print the groups an account belongs to.
 *
 * Usage: groups [USER]
 *   Reads /etc/passwd + /etc/group and the /var/lib/users overlay.  Only the
 *   primary gid and explicit member lists exist (no supplemental gid array).
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

void _start(int argc, char **argv)
{
    if (argc > 2) {
        ut_err("usage: groups [USER]\n");
        wc_exit(2);
    }
    static char pwb[ACCOUNT_BUF_MAX], grb[ACCOUNT_BUF_MAX];
    account_read_users(pwb, (int)sizeof pwb);
    account_read_groups(grb, (int)sizeof grb);
    struct wp_user u;
    const char *user = NULL;
    if (argc == 2) {
        user = argv[1];
        if (!wp_find_user_name(pwb, user, &u)) {
            ut_err2("groups: unknown user '", user);
            wc_exit(1);
        }
    } else {
        uint32_t uid = account_caller_uid();
        if (!wp_find_user_uid(pwb, uid, &u)) {
            ut_err("groups: current user not in /etc/passwd\n");
            wc_exit(1);
        }
        user = u.name;
    }
    (void)user;

    long p = 0;
    long gn = (long)wc_strlen(grb);
    int first = 1;
    while (p < gn) {
        long e = p;
        while (e < gn && grb[e] != '\n')
            e++;
        char line[256];
        long ll = e - p;
        if (ll > 0 && grb[p + ll - 1] == '\r')
            ll--;
        if (ll > 0 && ll < (long)sizeof line) {
            for (long k = 0; k < ll; k++)
                line[k] = grb[p + k];
            line[ll] = '\0';
            if (line[0] != '#' && line[0] != '\0') {
                char name[64], pw[16], gidbuf[16], members[160];
                name[0] = pw[0] = gidbuf[0] = members[0] = '\0';
                int fi = 0, fo = 0;
                for (long k = 0; k <= ll; k++) {
                    char c = line[k];
                    if (c == ':' || c == '\0') {
                        if (fi == 0) name[fo] = '\0';
                        else if (fi == 1) pw[fo] = '\0';
                        else if (fi == 2) gidbuf[fo] = '\0';
                        else if (fi == 3) members[fo] = '\0';
                        fi++;
                        fo = 0;
                        if (c == '\0') break;
                        continue;
                    }
                    if (fi == 0 && fo < (int)sizeof name - 1) name[fo++] = c;
                    else if (fi == 1 && fo < (int)sizeof pw - 1) pw[fo++] = c;
                    else if (fi == 2 && fo < (int)sizeof gidbuf - 1) gidbuf[fo++] = c;
                    else if (fi == 3 && fo < (int)sizeof members - 1) members[fo++] = c;
                }
                uint32_t gid = 0;
                uint32_t primary = u.gid;
                if (wp_parse_u32(gidbuf, &gid) == 0) {
                    int hit = (gid == primary);
                    if (!hit && members[0] != '\0') {
                        int k = 0;
                        while (members[k]) {
                            int s = k;
                            while (members[k] && members[k] != ',')
                                k++;
                            int len = k - s;
                            if (len > 0 && (int)wc_strlen(u.name) == len) {
                                int same = 1;
                                for (int q = 0; q < len; q++)
                                    if (members[s + q] != u.name[q]) same = 0;
                                if (same) hit = 1;
                            }
                            if (members[k] == ',') k++;
                        }
                    }
                    if (hit) {
                        if (!first)
                            wc_write(STDOUT_FILENO, " ", 1);
                        wc_write(STDOUT_FILENO, name, wc_strlen(name));
                        first = 0;
                    }
                }
            }
        }
        p = (e < gn) ? e + 1 : gn;
    }
    wc_write(STDOUT_FILENO, "\n", 1);
    wc_exit(0);
}
