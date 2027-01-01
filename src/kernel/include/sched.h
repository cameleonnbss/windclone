/* WindClone — scheduling policy bridge to the Rust wc_sched module.
 *
 * proc.c owns the process table and the switch; sched.c holds the policy
 * calls that decide weights, levels, quanta, the next READY task and the
 * timer-preemption rule. Those decisions are implemented in no_std Rust
 * (src/kernel/rust/wc_sched.rs) and reached through the C ABI exported there.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SCHED_H
#define WINDCLONE_SCHED_H

#include <stdint.h>

/* Weighted fair share: priority -5 weighs 13, 0 weighs 8, +7 weighs 1. */
uint64_t sched_weight(int priority);

/* Five scheduling levels mapped from the clamped priority range. */
int sched_level(int priority);

/* Preemption quantum in 100 Hz ticks for the task's level. */
int sched_quantum(int priority);

/* Lowest virtual runtime among runnable tasks, or 0 when none is runnable. */
uint64_t sched_min_vtime(const uint8_t *runnable, const uint64_t *vruntime,
                         int count);

/* Next READY task (smallest vruntime, round-robin cursor ties), or -1. */
int sched_pick_ready(const uint8_t *ready, const uint64_t *vruntime,
                     int count, int from, int exclude);

/* 1 when the running task keeps the CPU for the rest of its quantum. */
int sched_keep_current(int cur_level, int new_level, int slice_left);

/* 1 when a same-level READY peer with vruntime <= the current task's takes
 * the CPU now, inside the quantum: weighted fairness at tick granularity. */
int sched_peer_preempts(int cur_level, int new_level, uint64_t cur_vtime,
                        uint64_t new_vtime);

/* Boot self-test: prints markers and panics on a mismatch. */
void sched_selftest(void);

#endif
