/* Host test for the pure helpers of /bin/top (0.1.604).
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
#include "top_core.h"

static int fails, checks;

static void check(const char *name, int got, int want)
{
    checks++;
    if (got != want) {
        fails++;
        printf("FAIL %s: got %d want %d\n", name, got, want);
    }
}

static void mkrow(struct top_row *r, int pid, const char *name,
                  unsigned pct, uint64_t rss)
{
    memset(r, 0, sizeof *r);
    r->pid = pid;
    strncpy(r->name, name, sizeof r->name - 1);
    r->pct = pct;
    r->rss_kb = rss;
}

int main(void)
{
    check("pct_zero_cpu", (int)top_pct_tenths(0, 100), 0);
    check("pct_half", (int)top_pct_tenths(50, 100), 500);
    check("pct_third", (int)top_pct_tenths(1, 3), 333);
    check("pct_full", (int)top_pct_tenths(100, 100), 1000);
    check("pct_clamp", (int)top_pct_tenths(250, 100), 1000);
    check("pct_no_ticks", (int)top_pct_tenths(10, 0), 0);

    struct top_row a, b;
    mkrow(&a, 10, "sh", 100, 2048);
    mkrow(&b, 20, "cpuhog", 900, 1024);
    check("cpu_before", top_row_before(TOP_KEY_CPU, 0, &a, &b), 0);
    check("cpu_before_rev", top_row_before(TOP_KEY_CPU, 1, &a, &b), 1);
    check("mem_before", top_row_before(TOP_KEY_MEM, 0, &a, &b), 1);
    check("mem_before_rev", top_row_before(TOP_KEY_MEM, 1, &a, &b), 0);
    check("pid_before", top_row_before(TOP_KEY_PID, 0, &a, &b), 1);
    check("pid_before_rev", top_row_before(TOP_KEY_PID, 1, &a, &b), 0);
    check("name_before", top_row_before(TOP_KEY_NAME, 0, &a, &b), 0);
    check("name_before_rev", top_row_before(TOP_KEY_NAME, 1, &a, &b), 1);

    /* tie on primary key breaks on pid ascending, even when reversed? The
     * reverse flag flips the whole comparison; ties stay deterministic. */
    struct top_row c;
    mkrow(&c, 5, "sh", 100, 2048);
    check("tie_pid", top_row_before(TOP_KEY_CPU, 0, &c, &a), 1);

    char tb[24];
    top_fmt_time(123, tb, sizeof tb);
    check("time_fmt_123", strcmp(tb, "0:01.23") == 0, 1);
    top_fmt_time(6123, tb, sizeof tb);
    check("time_fmt_6123", strcmp(tb, "1:01.23") == 0, 1);

    printf("top_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
