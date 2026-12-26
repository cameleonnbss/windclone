/* WindClone — /bin/id: print real/effective uid, gid and primary group.
 *
 * Reads the kernel identity (SYS_GETUID / SYS_GETGID) and resolves names from
 * /etc/passwd and /etc/group.  Options: -u uid only, -g gid only, -G groups
 * (primary group; there are no supplementary groups yet), -n names with
 * -u/-g/-G.  With no option: "uid=1000(user) gid=1000(user) groups=1000(user)".
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "passwd_core.h"

void _start(int argc, char **argv)
{
    int show_u = 0, show_g = 0, show_G = 0, names = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == '\0')
            continue;
        if (wc_streq(a, "--")) {
            break;
        }
        for (int k = 1; a[k] != '\0'; k++) {
            if (a[k] == 'u') show_u = 1;
            else if (a[k] == 'g') show_g = 1;
            else if (a[k] == 'G') show_G = 1;
            else if (a[k] == 'n') names = 1;
            else {
                ut_err3("id: invalid option '", a, "'");
                wc_exit(2);
            }
        }
    }

    long lu = wc_getuid();
    long lg = wc_getgid();
    uint32_t uid = lu < 0 ? 0u : (uint32_t)lu;
    uint32_t gid = lg < 0 ? 0u : (uint32_t)lg;

    char pwb[1024], grb[1024];
    long pn = ut_read_file("/etc/passwd", pwb, (int)sizeof pwb - 1);
    if (pn < 0)
        pn = 0;
    pwb[pn] = '\0';
    long gn = ut_read_file("/etc/group", grb, (int)sizeof grb - 1);
    if (gn < 0)
        gn = 0;
    grb[gn] = '\0';

    struct wp_user u;
    struct wp_group g;
    const char *uname = NULL;
    const char *gname = NULL;
    if (wp_find_user_uid(pwb, uid, &u))
        uname = u.name;
    if (wp_find_group_gid(grb, gid, &g))
        gname = g.name;

    char out[256];
    size_t o = 0;
    out[0] = '\0';
    if (show_u && !show_g && !show_G) {
        if (names && uname != NULL)
            o = wp_app(out, o, sizeof out, uname);
        else
            o = wp_app_u32(out, o, sizeof out, uid);
    } else if (show_g && !show_u && !show_G) {
        if (names && gname != NULL)
            o = wp_app(out, o, sizeof out, gname);
        else
            o = wp_app_u32(out, o, sizeof out, gid);
    } else if (show_G) {
        if (names && gname != NULL)
            o = wp_app(out, o, sizeof out, gname);
        else
            o = wp_app_u32(out, o, sizeof out, gid);
    } else {
        wp_format_id(out, sizeof out, uid, gid, uname, gname);
        o = wc_strlen(out);
        o = wp_app(out, o, sizeof out, " groups=");
        o = wp_app_u32(out, o, sizeof out, gid);
        if (gname != NULL) {
            o = wp_app(out, o, sizeof out, "(");
            o = wp_app(out, o, sizeof out, gname);
            o = wp_app(out, o, sizeof out, ")");
        }
    }
    o = wp_app(out, o, sizeof out, "\n");
    wc_write(STDOUT_FILENO, out, o);
    wc_exit(0);
}
