/* WindClone Task Manager model (C++17, freestanding): column sorting,
 * refresh/selection tracking and CPU sampling math. */
#ifndef WCL_TASKMGR_MODEL_HPP
#define WCL_TASKMGR_MODEL_HPP

namespace wcl {

struct TaskRow {
    char name[24];
    int pid;
    unsigned long long mem_bytes;
    int priority;
    int cpu_pct;
};

class TaskModel {
public:
    /* col: 0 name (case-insensitive), 1 pid, 2 mem, 3 prio, 4 cpu */
    static int compare(const TaskRow &a, const TaskRow &b, int col, int asc);
    static int sort_indices(int *order, const TaskRow *rows, int n, int col,
                            int asc);
    static int find_pid(const int *pids, int n, int pid);
    static int clamp_selection(int sel, int n);
    /* Sort rows and keep the selection on keep_pid when it still exists;
     * otherwise clamp the previous selection. Returns the sorted order. */
    static int refresh(int *order, const TaskRow *rows, int n, int col,
                       int asc, int keep_pid, int sel, int *out_sel);
    static int cpu_percent(unsigned long long prev, unsigned long long now,
                           unsigned long long dt);
};

} // namespace wcl

#endif
