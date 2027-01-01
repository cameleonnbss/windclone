/* WindClone — C side of the Rust wc_sched scheduling policy.
 *
 * src/kernel/proc.c calls these functions instead of carrying its own weight,
 * level, quantum, pick and preemption rules. src/kernel/rust/wc_sched.rs is compiled into
 * the kernel as a module of the wc_text crate; the panic handler is shared.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "sched.h"
#include "serial.h"
#include "kassert.h"

/* Exported by src/kernel/rust/wc_sched.rs with #[no_mangle] pub extern "C". */
extern uint64_t wc_sched_weight(int priority);
extern int wc_sched_level(int priority);
extern int wc_sched_quantum(int priority);
extern uint64_t wc_sched_min_vtime(const uint8_t *runnable,
                                   const uint64_t *vruntime, int count);
extern int wc_sched_pick_ready(const uint8_t *ready, const uint64_t *vruntime,
                               int count, int from, int exclude);
extern int wc_sched_keep_current(int cur_level, int new_level, int slice_left);
extern int wc_sched_peer_preempts(int cur_level, int new_level,
                                  uint64_t cur_vtime, uint64_t new_vtime);

uint64_t sched_weight(int priority)
{
    return wc_sched_weight(priority);
}

int sched_level(int priority)
{
    return wc_sched_level(priority);
}

int sched_quantum(int priority)
{
    return wc_sched_quantum(priority);
}

uint64_t sched_min_vtime(const uint8_t *runnable, const uint64_t *vruntime,
                         int count)
{
    return wc_sched_min_vtime(runnable, vruntime, count);
}

int sched_pick_ready(const uint8_t *ready, const uint64_t *vruntime,
                     int count, int from, int exclude)
{
    return wc_sched_pick_ready(ready, vruntime, count, from, exclude);
}

int sched_keep_current(int cur_level, int new_level, int slice_left)
{
    return wc_sched_keep_current(cur_level, new_level, slice_left);
}

int sched_peer_preempts(int cur_level, int new_level, uint64_t cur_vtime,
                        uint64_t new_vtime)
{
    return wc_sched_peer_preempts(cur_level, new_level, cur_vtime, new_vtime);
}

static void scheck(const char *name, long long got, long long want)
{
    if (got != want) {
        serial_write("rust: wc_sched selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("rust: wc_sched selftest failed");
    }
}

void sched_selftest(void)
{
    serial_write("rust: wc_sched selftest (process scheduling policy)\n");
    scheck("weight -5", (long long)sched_weight(-5), 13);
    scheck("weight 0", (long long)sched_weight(0), 8);
    scheck("weight 7", (long long)sched_weight(7), 1);
    scheck("clamp weight", (long long)sched_weight(-99), 13);
    scheck("level -3", sched_level(-3), 0);
    scheck("level 0", sched_level(0), 1);
    scheck("level 2", sched_level(2), 2);
    scheck("level 4", sched_level(4), 3);
    scheck("level 7", sched_level(7), 4);
    scheck("quantum -5", sched_quantum(-5), 6);
    scheck("quantum 0", sched_quantum(0), 4);
    scheck("quantum 7", sched_quantum(7), 1);

    /* Slots: 0 blocked, 1 READY vr=50, 2 RUNNING vr=15, 3 READY vr=20.
     * Pick must skip the blocked slot and pick slot 3 (smallest READY vr);
     * excluding slot 3 leaves slot 1; min_vtime sees READY+RUNNING -> 15. */
    static const uint8_t ready[4] = { 0, 1, 0, 1 };
    static const uint8_t runnable[4] = { 0, 1, 1, 1 };
    static const uint64_t vruntime[4] = { 0, 50, 15, 20 };
    scheck("pick ready", sched_pick_ready(ready, vruntime, 4, 0, -1), 3);
    scheck("pick exclude", sched_pick_ready(ready, vruntime, 4, 0, 3), 1);
    scheck("pick round robin", sched_pick_ready(ready, vruntime, 4, 1, 3), 1);
    scheck("min vtime", (long long)sched_min_vtime(runnable, vruntime, 4), 15);
    scheck("pick none", sched_pick_ready(ready, vruntime, 0, 0, -1), -1);

    /* Preemption: a higher level preempts at once; same level keeps its
     * quantum while ticks remain, and yields at zero. */
    scheck("higher preempts", sched_keep_current(2, 1, 3), 0);
    scheck("same keeps", sched_keep_current(2, 2, 3), 1);
    scheck("spent yields", sched_keep_current(2, 2, 0), 0);

    /* Weighted fairness inside a quantum: a same-level READY peer whose
     * vruntime is at or below ours takes the CPU at once. */
    scheck("fair peer preempts", sched_peer_preempts(1, 1, 256, 128), 1);
    scheck("fair peer ties", sched_peer_preempts(1, 1, 256, 256), 1);
    scheck("peer behind waits", sched_peer_preempts(1, 1, 128, 256), 0);
    scheck("other level holds", sched_peer_preempts(1, 0, 256, 128), 0);
    serial_write("rust: weights/levels/quanta, vruntime pick and preemption rule ok\n");
    serial_write("step: rust sched ok (wc_sched no_std scheduler policy used by sched.c)\n");
}
