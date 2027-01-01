/* WindClone — /bin/groupadd: add a group to /etc/group.
 *
 * Usage: groupadd [-g GID] NAME
 *   Root only.  Without -g the next free gid above the existing groups is used.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account.h"

static int ga_valid_name(const char *s)
{
    if (s == NULL || s[0] == '\0')
        return 0;
    if (!((s[0] >= 'a' && s[0] <= 'z') || s[0] == '_'))
        return 0;
    for (int n = 0; s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-'))
            return 0;
        if (n >= 30)
            return 0;
    }
    return 1;
}

static int ga_parse_u32(const char *s, uint32_t *out)
{
    if (s == NULL || s[0] == '\0')
        return -1;
    unsigned long v = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (unsigned long)(s[i] - '0');
        if (v > 60000)
            return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

void _start(int argc, char **argv)
{
    if (wc_getuid() != 0) {
        ut_err("groupadd: must be root (use sudo groupadd)\n");
        wc_exit(1);
    }
    uint32_t gid = 0;
    int have_gid = 0;
    const char *name = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (wc_streq(a, "-h") || wc_streq(a, "--help")) {
            ut_err("usage: groupadd [-g GID] NAME\n");
            wc_exit(0);
        } else if (wc_streq(a, "-g")) {
            if (i + 1 >= argc) {
                ut_err("groupadd: option needs a value: -g\n");
                wc_exit(2);
            }
            const char *v = argv[++i];
            if (ga_parse_u32(v, &gid) != 0) {
                ut_err2("groupadd: invalid gid '", v);
                wc_exit(2);
            }
            have_gid = 1;
        } else if (a[0] == '-' && a[1] != '\0') {
            ut_err3("groupadd: invalid option '", a, "'");
            wc_exit(2);
        } else if (name == NULL) {
            name = a;
        } else {
            ut_err("groupadd: too many arguments\n");
            wc_exit(2);
        }
    }
    if (name == NULL) {
        ut_err("usage: groupadd [-g GID] NAME\n");
        wc_exit(2);
    }
    if (!ga_valid_name(name)) {
        ut_err2("groupadd: invalid group name '", name);
        wc_exit(1);
    }
    static char grb[ACCOUNT_BUF_MAX];
    account_read_groups(grb, (int)sizeof grb);
    struct wp_group g;
    if (wp_find_group_name(grb, name, &g)) {
        ut_err2("groupadd: group already exists: ", name);
        wc_exit(1);
    }
    if (have_gid) {
        if (wp_find_group_gid(grb, gid, &g)) {
            ut_err("groupadd: gid already in use\n");
            wc_exit(1);
        }
    } else {
        uint32_t max = 1000;
        long n = (long)wc_strlen(grb);
        long p = 0;
        while (p < n) {
            long e = p;
            while (e < n && grb[e] != '\n')
                e++;
            char line[256];
            long ll = e - p;
            if (ll < (long)sizeof line) {
                for (long k = 0; k < ll; k++) line[k] = grb[p + k];
                line[ll] = '\0';
                struct wp_group x;
                if (wp_parse_group(line, &x) && x.gid > max)
                    max = x.gid;
            }
            p = (e < n) ? e + 1 : n;
        }
        gid = max + 1;
    }
    if (account_append_group_name(name, gid) != 0) {
        ut_err("groupadd: cannot write /etc/group\n");
        wc_exit(1);
    }
    wc_disk_sync();
    wc_write(STDOUT_FILENO, "groupadd: group '", 17);
    wc_write(STDOUT_FILENO, name, wc_strlen(name));
    wc_write(STDOUT_FILENO, "' added (gid ", 12);
    ut_put_num(STDOUT_FILENO, gid);
    wc_write(STDOUT_FILENO, ")\n", 2);
    wc_exit(0);
}
