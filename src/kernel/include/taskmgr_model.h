/* WindClone — C ABI for the C++ Task Manager model. */
#ifndef WCL_TASKMGR_MODEL_H
#define WCL_TASKMGR_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif

struct wc_task_row {
    char name[24];
    int pid;
    unsigned long long mem_bytes;
    int priority;
    int cpu_pct;
};

void wc_task_sort(int *order, const struct wc_task_row *rows, int n, int col,
                  int asc);
int wc_task_refresh(int *order, const struct wc_task_row *rows, int n, int col,
                    int asc, int keep_pid, int sel, int *out_sel);
int wc_task_find_pid(const int *pids, int n, int pid);
int wc_task_clamp(int sel, int n);
int wc_task_cpu_pct(unsigned long long prev, unsigned long long now,
                    unsigned long long dt);
void wc_task_model_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
