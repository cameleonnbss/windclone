/* WindClone — pure Unix permission helpers (kernel and host tests).
 *
 * Standard owner/group/other evaluation on the low 9 mode bits:
 *   - root (uid 0) bypasses read, write and execute checks;
 *   - the owner class applies when uid == owner uid;
 *   - else the group class applies when gid == owner gid;
 *   - else the other class applies.
 * Only a primary gid exists (no supplementary groups yet).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PERM_H
#define WINDCLONE_PERM_H

#include <stdint.h>

#define PERM_X 1
#define PERM_W 2
#define PERM_R 4

/* Return 1 when `uid`/`gid` may perform `want` (PERM_R/W/X mask) on a file
 * whose mode/owner/group are given. */
static inline int perm_check(uint32_t mode, uint32_t owner_uid,
                             uint32_t owner_gid, uint32_t uid, uint32_t gid,
                             int want)
{
    if (want == 0)
        return 1;
    if (uid == 0)
        return 1;
    uint32_t bits;
    if (uid == owner_uid)
        bits = (mode >> 6) & 7u;
    else if (gid == owner_gid)
        bits = (mode >> 3) & 7u;
    else
        bits = mode & 7u;
    return (bits & (uint32_t)want) == (uint32_t)want;
}

/* Sticky directory (mode bit 01000, like /tmp): removing or renaming an
 * entry is allowed for root, the directory owner, or the entry owner. */
static inline int perm_sticky_ok(uint32_t dir_mode, uint32_t dir_uid,
                                 uint32_t entry_uid, uint32_t uid,
                                 int entry_exists)
{
    if ((dir_mode & 01000u) == 0)
        return 1;
    if (uid == 0 || uid == dir_uid)
        return 1;
    if (entry_exists && uid == entry_uid)
        return 1;
    return 0;
}

/* chmod: root or the file owner. */
static inline int perm_can_chmod(uint32_t owner_uid, uint32_t uid)
{
    return uid == 0 || uid == owner_uid;
}

/* chown: root only (there are no supplementary groups to hand away). */
static inline int perm_can_chown(uint32_t uid)
{
    return uid == 0;
}

#endif
