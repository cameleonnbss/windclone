/* Host test for the timestamp rules of utimensat/futimens (0.1.697, #107).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include "utime_core.h"

static int checks, fails;

static void check(const char *name, int got, int want)
{
    checks++;
    if (got != want) {
        fails++;
        printf("FAIL %s: got %d want %d\n", name, got, want);
    }
}

static void check_u64(const char *name, uint64_t got, uint64_t want)
{
    checks++;
    if (got != want) {
        fails++;
        printf("FAIL %s: got %llu want %llu\n", name,
               (unsigned long long)got, (unsigned long long)want);
    }
}

static struct wc_timespec ts_pair(int64_t a_sec, int64_t a_nsec,
                                  int64_t m_sec, int64_t m_nsec,
                                  struct wc_timespec t[2])
{
    t[0].tv_sec = a_sec;
    t[0].tv_nsec = a_nsec;
    t[1].tv_sec = m_sec;
    t[1].tv_nsec = m_nsec;
    return t[0];
}

int main(void)
{
    struct wc_utime_resolved r;
    struct wc_timespec t[2];
    const uint64_t NOW = 1700000000ULL;

    /* NULL times: both fields to now, no explicit date. */
    check("null_ok", wc_utime_resolve(NULL, NOW, &r), 0);
    check("null_set_a", r.set_atime, 1);
    check("null_set_m", r.set_mtime, 1);
    check_u64("null_atime", r.atime, NOW);
    check_u64("null_mtime", r.mtime, NOW);
    check("null_explicit", r.explicit_time, 0);

    /* Two explicit dates. */
    ts_pair(100, 0, 200, 0, t);
    check("explicit_ok", wc_utime_resolve(t, NOW, &r), 0);
    check_u64("explicit_a", r.atime, 100);
    check_u64("explicit_m", r.mtime, 200);
    check("explicit_flag", r.explicit_time, 1);
    check("explicit_sets", r.set_atime == 1 && r.set_mtime == 1, 1);

    /* Nanoseconds are accepted and floored, never rounded up. */
    ts_pair(100, 999999999, 200, 500000000, t);
    check("nsec_ok", wc_utime_resolve(t, NOW, &r), 0);
    check_u64("nsec_floor_a", r.atime, 100);
    check_u64("nsec_floor_m", r.mtime, 200);
    check("nsec_explicit", r.explicit_time, 1);

    /* UTIME_NOW stamps the clock; UTIME_OMIT keeps the field. */
    ts_pair(0, WC_UTIME_NOW, 0, WC_UTIME_OMIT, t);
    check("now_ok", wc_utime_resolve(t, NOW, &r), 0);
    check("now_set_a", r.set_atime, 1);
    check_u64("now_atime", r.atime, NOW);
    check("now_omit_m", r.set_mtime, 0);
    check("now_not_explicit", r.explicit_time, 0);

    /* Both omitted: nothing set, still a valid call. */
    ts_pair(0, WC_UTIME_OMIT, 0, WC_UTIME_OMIT, t);
    check("omit_ok", wc_utime_resolve(t, NOW, &r), 0);
    check("omit_none", r.set_atime == 0 && r.set_mtime == 0, 1);

    /* One explicit, one NOW: still an explicit date for permissions. */
    ts_pair(0, WC_UTIME_NOW, 500, 0, t);
    check("mixed_ok", wc_utime_resolve(t, NOW, &r), 0);
    check("mixed_explicit", r.explicit_time, 1);
    check_u64("mixed_a", r.atime, NOW);
    check_u64("mixed_m", r.mtime, 500);

    /* Validation: out-of-range nanoseconds and negative seconds are EINVAL. */
    ts_pair(1, 1000000000, 2, 0, t);
    check("nsec_too_big", wc_utime_resolve(t, NOW, &r), WC_EINVAL);
    ts_pair(1, 0, 2, -1, t);
    check("nsec_negative", wc_utime_resolve(t, NOW, &r), WC_EINVAL);
    ts_pair(-1, 0, 2, 0, t);
    check("sec_negative", wc_utime_resolve(t, NOW, &r), WC_EINVAL);
    check("null_out", wc_utime_resolve(NULL, NOW, NULL), WC_EINVAL);

    /* Permission rule: owner or root always; others need write access and
     * only UTIME_NOW / UTIME_OMIT. Mode 0644, owner uid 1000 gid 1000. */
    check("owner_explicit", wc_utime_perm(0100644, 1000, 1000, 1000, 1000, 1), 1);
    check("root_explicit", wc_utime_perm(0100000, 1000, 1000, 0, 0, 1), 1);
    check("other_explicit", wc_utime_perm(0100777, 1000, 1000, 1001, 1001, 1), 0);
    check("other_now_readonly", wc_utime_perm(0100644, 1000, 1000, 1001, 1001, 0), 0);
    check("other_now_writable", wc_utime_perm(0100666, 1000, 1000, 1001, 1001, 0), 1);
    check("group_now_writable", wc_utime_perm(0100660, 1000, 1000, 1001, 1000, 0), 1);
    check("group_now_readonly", wc_utime_perm(0100640, 1000, 1000, 1001, 1000, 0), 0);
    check("owner_now_readonly", wc_utime_perm(0100400, 1000, 1000, 1000, 1000, 0), 1);

    if (fails) {
        printf("utime_test: %d/%d FAILED\n", fails, checks);
        return 1;
    }
    printf("utime_test: %d checks ok\n", checks);
    return 0;
}
