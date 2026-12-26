/* WindClone Task Manager model (C++17, freestanding). */
#include "../../include/taskmgr_model.hpp"

namespace wcl {

static int name_cmp(const char *x, const char *y)
{
    int i = 0;
    for (;;) {
        char ca = x[i], cb = y[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return (unsigned char)ca < (unsigned char)cb ? -1 : 1;
        if (!ca) return 0;
        i++;
    }
}

int TaskModel::compare(const TaskRow &a, const TaskRow &b, int col, int asc)
{
    int r = 0;
    if (col == 0) r = name_cmp(a.name, b.name);
    else if (col == 1) r = a.pid < b.pid ? -1 : (a.pid > b.pid ? 1 : 0);
    else if (col == 2)
        r = a.mem_bytes < b.mem_bytes ? -1 : (a.mem_bytes > b.mem_bytes ? 1 : 0);
    else if (col == 4)
        r = a.cpu_pct < b.cpu_pct ? -1 : (a.cpu_pct > b.cpu_pct ? 1 : 0);
    else
        r = a.priority < b.priority ? -1 : (a.priority > b.priority ? 1 : 0);
    return asc ? (r < 0) : (r > 0);
}

int TaskModel::sort_indices(int *order, const TaskRow *rows, int n, int col,
                            int asc)
{
    if (n < 0) n = 0;
    for (int i = 0; i < n; ++i) order[i] = i;
    /* Same adjacent-exchange shape as the original C sorter so equal rows
     * keep their previous relative order. */
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (compare(rows[order[j]], rows[order[i]], col, asc)) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    return n;
}

int TaskModel::find_pid(const int *pids, int n, int pid)
{
    for (int i = 0; i < n; ++i)
        if (pids[i] == pid) return i;
    return -1;
}

int TaskModel::clamp_selection(int sel, int n)
{
    if (n <= 0) return 0;
    if (sel >= n) sel = n - 1;
    if (sel < 0) sel = 0;
    return sel;
}

int TaskModel::refresh(int *order, const TaskRow *rows, int n, int col,
                       int asc, int keep_pid, int sel, int *out_sel)
{
    sort_indices(order, rows, n, col, asc);
    int next = clamp_selection(sel, n);
    if (keep_pid != -9999) {
        for (int i = 0; i < n; ++i) {
            if (rows[order[i]].pid == keep_pid) {
                next = i;
                break;
            }
        }
    }
    if (out_sel) *out_sel = next;
    return n;
}

int TaskModel::cpu_percent(unsigned long long prev, unsigned long long now,
                           unsigned long long dt)
{
    if (dt == 0) return 0;
    unsigned long long d = now > prev ? now - prev : 0;
    unsigned long long pct = (d * 100ULL) / dt;
    if (pct > 100) pct = 100;
    return (int)pct;
}

} // namespace wcl
