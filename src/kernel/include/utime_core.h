/* WindClone — pure timestamp helpers shared by the kernel and host tests.
 *
 * utimensat()/futimens() take POSIX `struct wc_timespec times[2]` (atime then
 * mtime) and two sentinel tv_nsec values: UTIME_NOW stamps the current clock,
 * UTIME_OMIT leaves that field untouched. This header resolves the pair into
 * "set this field to that value" the way the kernel stores it (whole Unix
 * seconds; sub-second nanoseconds are validated and floored, never rounded).
 *
 * Permission rule (POSIX, simplified like perm.h: no supplementary groups):
 *   - an explicit date needs the owner or root (uid 0);
 *   - UTIME_NOW / UTIME_OMIT only need write access to the file.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_UTIME_CORE_H
#define WINDCLONE_UTIME_CORE_H

#include <stdint.h>

#include "wcabi.h"
#include "perm.h"

struct wc_utime_resolved {
    int      set_atime;
    int      set_mtime;
    uint64_t atime;
    uint64_t mtime;
    int      explicit_time;   /* at least one caller-chosen date, not NOW/OMIT */
};

/* Resolve `times` (NULL = both fields set to `now`) into `out`.
 * Returns 0 on success, -WC_EINVAL on a bad nanoseconds field or a negative
 * seconds field. Pure: no kernel state, safe in a host test. */
static inline int wc_utime_resolve(const struct wc_timespec *times,
                                   uint64_t now, struct wc_utime_resolved *out)
{
    if (out == NULL)
        return WC_EINVAL;
    out->set_atime = 0;
    out->set_mtime = 0;
    out->atime = 0;
    out->mtime = 0;
    out->explicit_time = 0;
    if (times == NULL) {
        out->set_atime = 1;
        out->set_mtime = 1;
        out->atime = now;
        out->mtime = now;
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        int64_t sec = times[i].tv_sec;
        int64_t nsec = times[i].tv_nsec;
        int set = 0;
        uint64_t val = 0;
        if (nsec == WC_UTIME_OMIT) {
            set = 0;
        } else if (nsec == WC_UTIME_NOW) {
            set = 1;
            val = now;
        } else if (nsec < 0 || nsec > 999999999 || sec < 0) {
            return WC_EINVAL;
        } else {
            set = 1;
            val = (uint64_t)sec;
            out->explicit_time = 1;
        }
        if (i == 0) {
            out->set_atime = set;
            out->atime = val;
        } else {
            out->set_mtime = set;
            out->mtime = val;
        }
    }
    return 0;
}

/* May `uid`/`gid` apply this resolved change to a file with `mode`, owned by
 * owner_uid/owner_gid? Owner or root always may; anyone else needs write
 * access and only for UTIME_NOW / UTIME_OMIT (no explicit dates). */
static inline int wc_utime_perm(uint32_t mode, uint32_t owner_uid,
                                uint32_t owner_gid, uint32_t uid, uint32_t gid,
                                int explicit_time)
{
    if (uid == 0 || uid == owner_uid)
        return 1;
    if (explicit_time)
        return 0;
    return perm_check(mode, owner_uid, owner_gid, uid, gid, PERM_W);
}

#endif /* WINDCLONE_UTIME_CORE_H */
