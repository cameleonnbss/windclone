/* WindClone — C wrappers around wcl::TaskModel + boot self-test. */
#include "../../include/taskmgr_model.h"
#include "../../include/taskmgr_model.hpp"
extern "C" void serial_write(const char *s);
extern "C" void panic(const char *msg);

extern "C" void wc_task_sort(int *order, const struct wc_task_row *rows, int n,
                             int col, int asc)
{
    wcl::TaskModel::sort_indices(order,
                                 reinterpret_cast<const wcl::TaskRow *>(rows), n,
                                 col, asc);
}

extern "C" int wc_task_refresh(int *order, const struct wc_task_row *rows,
                               int n, int col, int asc, int keep_pid, int sel,
                               int *out_sel)
{
    return wcl::TaskModel::refresh(order,
                                   reinterpret_cast<const wcl::TaskRow *>(rows),
                                   n, col, asc, keep_pid, sel, out_sel);
}

extern "C" int wc_task_find_pid(const int *pids, int n, int pid)
{
    return wcl::TaskModel::find_pid(pids, n, pid);
}

extern "C" int wc_task_clamp(int sel, int n)
{
    return wcl::TaskModel::clamp_selection(sel, n);
}

extern "C" int wc_task_cpu_pct(unsigned long long prev, unsigned long long now,
                               unsigned long long dt)
{
    return wcl::TaskModel::cpu_percent(prev, now, dt);
}

static void tcheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("cxx: taskmgr model selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("cxx: taskmgr model selftest failed");
    }
}

extern "C" void wc_task_model_selftest(void)
{
    serial_write("cxx: taskmgr model selftest (sort, refresh, selection, cpu)\n");
    struct wc_task_row rows[4];
    const char *names[4] = {"zeta", "Alpha", "beta", "alpha"};
    int pids[4] = {40, 10, 30, 20};
    unsigned long long mems[4] = {500, 100, 400, 100};
    int prios[4] = {2, 8, 4, 6};
    int cpus[4] = {10, 30, 20, 40};
    for (int i = 0; i < 4; ++i) {
        int k = 0;
        while (names[i][k] && k < 23) { rows[i].name[k] = names[i][k]; k++; }
        rows[i].name[k] = '\0';
        rows[i].pid = pids[i];
        rows[i].mem_bytes = mems[i];
        rows[i].priority = prios[i];
        rows[i].cpu_pct = cpus[i];
    }
    int order[4];
    wc_task_sort(order, rows, 4, 0, 1);
    tcheck("name asc 0", rows[order[0]].pid, 10);
    tcheck("name asc 1", rows[order[1]].pid, 20);
    tcheck("name asc 2", rows[order[2]].pid, 30);
    tcheck("name asc 3", rows[order[3]].pid, 40);
    wc_task_sort(order, rows, 4, 1, 0);
    tcheck("pid desc 0", rows[order[0]].pid, 40);
    wc_task_sort(order, rows, 4, 2, 0);
    tcheck("mem desc 0", rows[order[0]].pid, 40);
    wc_task_sort(order, rows, 4, 4, 0);
    tcheck("cpu desc 0", rows[order[0]].pid, 20);
    wc_task_sort(order, rows, 4, 3, 1);
    tcheck("prio asc 0", rows[order[0]].pid, 40);
    int sel = 0;
    wc_task_refresh(order, rows, 4, 0, 1, 30, 3, &sel);
    tcheck("refresh keep pid", sel, 2);
    tcheck("refresh order", rows[order[sel]].pid, 30);
    wc_task_refresh(order, rows, 4, 0, 1, 999, 9, &sel);
    tcheck("refresh clamp", sel, 3);
    tcheck("find pid", wc_task_find_pid(pids, 4, 30), 2);
    tcheck("find missing", wc_task_find_pid(pids, 4, 99), -1);
    tcheck("clamp empty", wc_task_clamp(3, 0), 0);
    tcheck("cpu pct", wc_task_cpu_pct(100, 150, 200), 25);
    tcheck("cpu clamp", wc_task_cpu_pct(0, 500, 100), 100);
    tcheck("cpu dt0", wc_task_cpu_pct(0, 500, 0), 0);
    serial_write("cxx: taskmgr sort 0/1/2/3/4 + refresh keep-pid + cpu pct ok\n");
    serial_write("step: cxx taskmgr model ok (C++ sort/refresh for Task Manager)\n");
}
