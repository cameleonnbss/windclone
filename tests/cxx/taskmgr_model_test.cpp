/* Host test for the C++ Task Manager model. */
#include "../../src/kernel/include/taskmgr_model.hpp"
#include <cstdio>
#include <cstring>

static int checks = 0, fails = 0;
static void check(const char *name, int got, int want)
{
    checks++;
    if (got != want) {
        fails++;
        std::printf("FAIL %s: got %d want %d\n", name, got, want);
    }
}

static wcl::TaskRow row(const char *name, int pid, unsigned long long mem,
                        int prio, int cpu)
{
    wcl::TaskRow r;
    std::memset(&r, 0, sizeof r);
    std::strncpy(r.name, name, sizeof(r.name) - 1);
    r.pid = pid; r.mem_bytes = mem; r.priority = prio; r.cpu_pct = cpu;
    return r;
}

int main()
{
    wcl::TaskRow rows[5] = {
        row("zeta", 40, 500, 2, 10),
        row("Alpha", 10, 100, 8, 30),
        row("beta", 30, 400, 4, 20),
        row("alpha", 20, 100, 6, 40),
        row("Gamma", 50, 300, 0, 0),
    };
    int order[5];
    wcl::TaskModel::sort_indices(order, rows, 5, 0, 1);
    check("name asc first", rows[order[0]].pid, 10);
    check("name asc second", rows[order[1]].pid, 20);
    check("name asc last", rows[order[4]].pid, 40);
    wcl::TaskModel::sort_indices(order, rows, 5, 0, 0);
    check("name desc first", rows[order[0]].pid, 40);
    wcl::TaskModel::sort_indices(order, rows, 5, 1, 0);
    check("pid desc first", rows[order[0]].pid, 50);
    check("pid desc last", rows[order[4]].pid, 10);
    wcl::TaskModel::sort_indices(order, rows, 5, 2, 1);
    check("mem asc first", rows[order[0]].pid, 10);
    check("mem asc second stable", rows[order[1]].pid, 20);
    wcl::TaskModel::sort_indices(order, rows, 5, 3, 1);
    check("prio asc first", rows[order[0]].pid, 50);
    wcl::TaskModel::sort_indices(order, rows, 5, 4, 0);
    check("cpu desc first", rows[order[0]].pid, 20);

    int pids[5] = {40, 10, 30, 20, 50};
    check("find pid", wcl::TaskModel::find_pid(pids, 5, 30), 2);
    check("find missing", wcl::TaskModel::find_pid(pids, 5, 99), -1);
    check("clamp low", wcl::TaskModel::clamp_selection(-2, 5), 0);
    check("clamp high", wcl::TaskModel::clamp_selection(12, 5), 4);
    check("clamp empty", wcl::TaskModel::clamp_selection(3, 0), 0);

    int sel = -1;
    wcl::TaskModel::refresh(order, rows, 5, 0, 1, 30, 0, &sel);
    check("refresh keep index", sel, 2);
    check("refresh keep pid", rows[order[sel]].pid, 30);
    wcl::TaskModel::refresh(order, rows, 5, 1, 0, 10, 0, &sel);
    check("refresh keep desc", sel, 4);
    wcl::TaskModel::refresh(order, rows, 5, 1, 1, 999, 99, &sel);
    check("refresh missing keeps clamped", sel, 4);

    check("cpu 25%", wcl::TaskModel::cpu_percent(100, 150, 200), 25);
    check("cpu clamp", wcl::TaskModel::cpu_percent(0, 500, 100), 100);
    check("cpu back", wcl::TaskModel::cpu_percent(200, 100, 100), 0);
    check("cpu dt0", wcl::TaskModel::cpu_percent(0, 500, 0), 0);

    if (fails) {
        std::printf("taskmgr_model: %d/%d checks failed\n", fails, checks);
        return 1;
    }
    std::printf("taskmgr_model: %d checks ok\n", checks);
    return 0;
}
