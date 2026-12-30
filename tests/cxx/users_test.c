/* WindClone — host test for Unix permissions and passwd/group parsing.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "perm.h"
#include "passwd_core.h"

static int checks;
static int fails;

static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL %s\n", name);
    }
}

static const char *PASSWD =
    "# comment\n"
    "root:x:0:0:root:/root:/bin/sh\n"
    "user:x:1000:1000:user:/home/user:/bin/sh\n"
    "daemon:x:1:1:daemon:/usr/sbin:/bin/false\n"
    "badline:x:notnum:0:::\n"
    "short:x:1\n"
    "\n";

static const char *GROUP =
    "root:x:0:\n"
    "user:x:1000:\n"
    "wheel:x:100:root,user\n"
    "badgroup:x:abc:\n";

int main(void)
{
    /* --- permissions: root, owner, group, other ----------------------- */
    ok(perm_check(0000, 0, 0, 0, 0, PERM_R | PERM_W | PERM_X), "root bypasses 000");
    ok(perm_check(0000, 1000, 1000, 1000, 1000, PERM_R) == 0, "owner denied on 000");
    ok(perm_check(0600, 1000, 1000, 1000, 1000, PERM_R | PERM_W), "owner rw on 600");
    ok(perm_check(0600, 1000, 1000, 1000, 1000, PERM_X) == 0, "owner no x on 600");
    ok(perm_check(0600, 1000, 1000, 1000, 0, PERM_X) == 0, "owner uses owner bits not group");
    ok(perm_check(0040, 0, 1000, 1000, 1000, PERM_R), "group r on 040");
    ok(perm_check(0040, 0, 1000, 1000, 1000, PERM_W) == 0, "group no w on 040");
    ok(perm_check(0004, 0, 1000, 1000, 1000, PERM_R) == 0, "group member does not use other bits");
    ok(perm_check(0004, 0, 0, 1000, 1000, PERM_R), "other r on 004");
    ok(perm_check(0644, 0, 0, 1000, 1000, PERM_R), "other reads 644");
    ok(perm_check(0644, 0, 0, 1000, 1000, PERM_W) == 0, "other cannot write 644");
    ok(perm_check(0755, 0, 0, 1000, 1000, PERM_R | PERM_X), "other rx on 755");
    ok(perm_check(0755, 0, 0, 1000, 1000, PERM_R | PERM_W) == 0, "other no w on 755");
    ok(perm_check(0750, 1000, 1000, 1000, 1000, PERM_R | PERM_W | PERM_X), "owner rwx on 750");
    ok(perm_check(0750, 1000, 1000, 1000, 1000, 0), "want 0 always allowed");
    ok(perm_check(0444, 1000, 1000, 1000, 1000, PERM_W) == 0, "owner cannot write 444");
    ok(perm_check(0111, 1000, 1000, 1000, 1000, PERM_X), "owner executes 111");
    ok(perm_check(0111, 1000, 1000, 1000, 1000, PERM_R) == 0, "owner cannot read 111");
    ok(perm_check(0700, 1000, 1000, 0, 0, PERM_R | PERM_W | PERM_X), "root reads 700");

    ok(perm_can_chmod(1000, 1000), "owner may chmod");
    ok(perm_can_chmod(1000, 1001) == 0, "stranger may not chmod");
    ok(perm_can_chmod(1000, 0), "root may chmod");
    ok(perm_can_chown(0), "root may chown");
    ok(perm_can_chown(1000) == 0, "normal user may not chown");

    /* --- sticky directory (1777 /tmp) ---------------------------------- */
    ok(perm_sticky_ok(041777, 0, 1000, 1000, 1), "sticky: owner removes own file");
    ok(perm_sticky_ok(041777, 0, 1000, 1001, 1) == 0, "sticky: other user refused");
    ok(perm_sticky_ok(041777, 0, 0, 0, 1), "sticky: root removes any file");
    ok(perm_sticky_ok(041777, 1000, 0, 1000, 1), "sticky: directory owner removes");
    ok(perm_sticky_ok(041777, 1000, 9999, 1000, 1), "sticky: dir owner removes other file");
    ok(perm_sticky_ok(040755, 0, 0, 1001, 1), "non-sticky directory has no owner rule");

    /* --- passwd parsing and lookup ------------------------------------ */
    struct wp_user u;
    ok(wp_parse_user("user:x:1000:1000:user:/home/user:/bin/sh", &u) == 1, "parse user");
    ok(strcmp(u.name, "user") == 0, "user name");
    ok(u.uid == 1000 && u.gid == 1000, "user ids");
    ok(strcmp(u.dir, "/home/user") == 0, "user dir");
    ok(strcmp(u.shell, "/bin/sh") == 0, "user shell");
    ok(wp_parse_user("root:x:0:0:root:/root:/bin/sh", &u) == 1 && u.uid == 0, "parse root");
    ok(wp_parse_user("# comment", &u) == 0, "skip comment");
    ok(wp_parse_user("badline:x:notnum:0:::", &u) == 0, "reject alpha uid");
    ok(wp_parse_user("short:x:1", &u) == 0, "reject short line");
    ok(wp_parse_user("", &u) == 0, "reject empty");
    char longname[80];
    memset(longname, 'a', sizeof longname);
    longname[79] = '\0';
    char longline[200];
    snprintf(longline, sizeof longline, "%s:x:5:5:::\n", longname);
    ok(wp_parse_user(longline, &u) == 0, "reject overlong name");

    ok(wp_find_user_name(PASSWD, "user", &u) == 1 && u.uid == 1000, "find user by name");
    ok(wp_find_user_name(PASSWD, "root", &u) == 1 && u.uid == 0, "find root by name");
    ok(wp_find_user_name(PASSWD, "ghost", &u) == 0, "unknown name");
    ok(wp_find_user_uid(PASSWD, 1000, &u) == 1 && strcmp(u.name, "user") == 0, "find by uid");
    ok(wp_find_user_uid(PASSWD, 1, &u) == 1 && strcmp(u.name, "daemon") == 0, "find daemon uid");
    ok(wp_find_user_uid(PASSWD, 4242, &u) == 0, "unknown uid");

    /* --- group parsing and lookup ------------------------------------- */
    struct wp_group g;
    ok(wp_parse_group("wheel:x:100:root,user", &g) == 1, "parse group");
    ok(strcmp(g.name, "wheel") == 0 && g.gid == 100, "group fields");
    ok(wp_parse_group("root:x:0:", &g) == 1 && g.gid == 0, "parse root group");
    ok(wp_parse_group("badgroup:x:abc:", &g) == 0, "reject bad gid");
    ok(wp_parse_group("", &g) == 0, "reject empty group");
    ok(wp_find_group_name(GROUP, "user", &g) == 1 && g.gid == 1000, "find group by name");
    ok(wp_find_group_name(GROUP, "nope", &g) == 0, "unknown group name");
    ok(wp_find_group_gid(GROUP, 100, &g) == 1 && strcmp(g.name, "wheel") == 0, "find group by gid");
    ok(wp_find_group_gid(GROUP, 999, &g) == 0, "unknown gid");

    /* --- id formatting ------------------------------------------------ */
    char buf[128];
    ok(wp_format_id(buf, sizeof buf, 1000, 1000, "user", "user") > 0, "format id");
    ok(strcmp(buf, "uid=1000(user) gid=1000(user)") == 0, "id line user");
    wp_format_id(buf, sizeof buf, 0, 0, "root", "root");
    ok(strcmp(buf, "uid=0(root) gid=0(root)") == 0, "id line root");
    wp_format_id(buf, sizeof buf, 4242, 4242, NULL, NULL);
    ok(strcmp(buf, "uid=4242 gid=4242") == 0, "id line numeric");
    ok(wp_parse_u32("0", &u.uid) == 0 && u.uid == 0, "parse u32 zero");
    ok(wp_parse_u32("1000", &u.uid) == 0 && u.uid == 1000, "parse u32 1000");
    ok(wp_parse_u32("", &u.uid) != 0, "parse u32 empty");
    ok(wp_parse_u32("-1", &u.uid) != 0, "parse u32 negative");

    printf("users_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
