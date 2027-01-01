/* WindClone — seed the writable /etc account databases in tmpfs (0.1.905).
 *
 * /etc/passwd, /etc/group, /etc/shadow and /etc/sudoers are kept out of the
 * read-only initrd archive so root (and setuid helpers) can edit them like on
 * Unix.  On a fresh boot they are created here with the base accounts; after
 * a disk restore the files already exist and are left untouched.
 *
 * SPDX-License-Identifier: MIT
 */
#include "account_files.h"
#include "vfs.h"
#include "wcabi.h"
#include <stddef.h>
#include <stdint.h>

static const char base_passwd[] =
    "root:x:0:0:root:/root:/bin/sh\n"
    "user:x:1000:1000:user:/home/user:/bin/sh\n";

static const char base_group[] =
    "root:x:0:\n"
    "user:x:1000:\n";

static const char base_shadow[] =
    "# WindClone base shadow\n";

static const char base_sudoers[] =
    "# WindClone sudoers - base policy\n"
    "# Format: user HOST=(runas) [NOPASSWD:] /path/to/command[, ...]\n"
    "#         %group HOST=(ALL) ALL\n"
    "root ALL=(ALL) NOPASSWD: ALL\n"
    "user ALL=(root) NOPASSWD: /bin/id, /bin/useradd, /bin/userdel, /bin/passwd, /bin/groupadd, /bin/groupdel, /bin/usermod, /bin/chown, /bin/chgrp, /bin/crontab, /bin/crond, /bin/atd, /bin/login, /bin/getty, /bin/tee, /bin/grep\n"
    "user ALL=(alice) NOPASSWD: /bin/id\n"
    "alice ALL=(root) /bin/id\n";

static void seed_one(const char *path, const char *data, uint32_t mode)
{
    if (vfs_exists(path))
        return;
    int fd = (int)vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    size_t len = 0;
    while (data[len] != '\0')
        len++;
    (void)vfs_write(fd, data, (uint64_t)len);
    vfs_close(fd);
    (void)vfs_chmod(path, mode);
}

void account_files_seed(void)
{
    seed_one("/etc/passwd", base_passwd, 0644);
    seed_one("/etc/group", base_group, 0644);
    seed_one("/etc/shadow", base_shadow, 0600);
    seed_one("/etc/sudoers", base_sudoers, 0440);
}
