//! wc_sched — scheduling policy for WindClone's process scheduler.
//!
//! The process table stays in C (src/kernel/proc.c) because it owns page
//! tables, stacks and file descriptors. The policy that decides who runs next
//! lives here as no_std Rust and is called through src/kernel/sched.c:
//! priority clamp, weighted-fair-share weight, scheduling level, preemption
//! quantum, minimum virtual runtime, the READY pick with round-robin tie
//! break, and the "current keeps its quantum" preemption rule.
//!
//! Compiled into the kernel as a module of the wc_text crate (one Rust panic
//! handler per kernel image); `make test-rust` also runs these functions
//! standalone with the hosted test harness.
//!
//! SPDX-License-Identifier: MIT

/// Lowest priority number (highest priority / weight).
pub const PRIO_MIN: i32 = -5;
/// Highest priority number (lowest priority / weight).
pub const PRIO_MAX: i32 = 7;
/// Number of scheduling levels used for quanta.
pub const LEVELS: usize = 5;

/// Clamp a priority into the supported -5..=7 range.
pub fn clamp(priority: i32) -> i32 {
    if priority < PRIO_MIN {
        PRIO_MIN
    } else if priority > PRIO_MAX {
        PRIO_MAX
    } else {
        priority
    }
}

/// Weighted fair share weight: -5 weighs 13, 0 weighs 8, +7 weighs 1.
pub fn weight(priority: i32) -> u64 {
    (8 - clamp(priority)) as u64
}

/// Five scheduling levels mapped from the priority range.
pub fn level(priority: i32) -> i32 {
    let p = clamp(priority);
    if p <= -3 {
        0
    } else if p <= 0 {
        1
    } else if p <= 2 {
        2
    } else if p <= 4 {
        3
    } else {
        4
    }
}

/// Preemption quantum in 100 Hz ticks for the task's level.
pub fn quantum(priority: i32) -> i32 {
    const QUANTA: [i32; LEVELS] = [6, 4, 3, 2, 1];
    let l = level(priority);
    match QUANTA.get(l as usize) {
        Some(&q) => q,
        None => 1,
    }
}

/// Lowest virtual runtime among runnable tasks, or 0 when none is runnable.
pub fn min_vtime(runnable: &[u8], vruntime: &[u64]) -> u64 {
    let n = runnable.len().min(vruntime.len());
    let mut found = false;
    let mut best = 0u64;
    let mut i = 0usize;
    while i < n {
        if runnable[i] != 0 {
            let v = vruntime[i];
            if !found || v < best {
                best = v;
                found = true;
            }
        }
        i += 1;
    }
    if found { best } else { 0 }
}

/// Next READY task: smallest virtual runtime wins, ties follow the round-robin
/// scan order starting at `from`. `-1` when no task is READY.
pub fn pick_ready(ready: &[u8], vruntime: &[u64], from: i32, exclude: i32) -> i32 {
    let n = ready.len().min(vruntime.len());
    if n == 0 {
        return -1;
    }
    let ni = n as i64;
    let start = (((from as i64) % ni + ni) % ni) as usize;
    let mut best = -1i32;
    let mut best_v = 0u64;
    let mut k = 0usize;
    while k < n {
        let i = (start + k) % n;
        if i as i32 != exclude && ready[i] != 0 {
            let v = vruntime[i];
            if best < 0 || v < best_v {
                best = i as i32;
                best_v = v;
            }
        }
        k += 1;
    }
    best
}

/// True when the running task keeps the CPU: a same-or-lower level task cannot
/// preempt while the current quantum still has ticks left.
pub fn keep_current(cur_level: i32, new_level: i32, slice_left: i32) -> bool {
    new_level >= cur_level && slice_left > 0
}

/// True when a READY peer must take the CPU at once instead of letting the
/// running task keep the rest of its quantum: same scheduling level and the
/// peer's virtual runtime is at or below the current task's (after the tick
/// was charged). Weighted fairness then holds at tick granularity instead of
/// once per quantum, so equal-priority tasks cannot drift by a whole quantum.
pub fn peer_preempts(cur_level: i32, new_level: i32, cur_vtime: u64, new_vtime: u64) -> bool {
    new_level == cur_level && new_vtime <= cur_vtime
}

#[no_mangle]
pub extern "C" fn wc_sched_weight(priority: i32) -> u64 {
    weight(priority)
}

#[no_mangle]
pub extern "C" fn wc_sched_level(priority: i32) -> i32 {
    level(priority)
}

#[no_mangle]
pub extern "C" fn wc_sched_quantum(priority: i32) -> i32 {
    quantum(priority)
}

#[no_mangle]
pub extern "C" fn wc_sched_min_vtime(
    runnable: *const u8,
    vruntime: *const u64,
    count: i32,
) -> u64 {
    if count <= 0 || runnable.is_null() || vruntime.is_null() {
        return 0;
    }
    let n = count as usize;
    // SAFETY: the caller (src/kernel/sched.c) passes arrays of `n` entries
    // valid for the duration of this call; null/zero was rejected above.
    let r = unsafe { core::slice::from_raw_parts(runnable, n) };
    let v = unsafe { core::slice::from_raw_parts(vruntime, n) };
    min_vtime(r, v)
}

#[no_mangle]
pub extern "C" fn wc_sched_pick_ready(
    ready: *const u8,
    vruntime: *const u64,
    count: i32,
    from: i32,
    exclude: i32,
) -> i32 {
    if count <= 0 || ready.is_null() || vruntime.is_null() {
        return -1;
    }
    let n = count as usize;
    // SAFETY: same contract as wc_sched_min_vtime.
    let r = unsafe { core::slice::from_raw_parts(ready, n) };
    let v = unsafe { core::slice::from_raw_parts(vruntime, n) };
    pick_ready(r, v, from, exclude)
}

#[no_mangle]
pub extern "C" fn wc_sched_keep_current(cur_level: i32, new_level: i32, slice_left: i32) -> i32 {
    if keep_current(cur_level, new_level, slice_left) {
        1
    } else {
        0
    }
}

#[no_mangle]
pub extern "C" fn wc_sched_peer_preempts(
    cur_level: i32,
    new_level: i32,
    cur_vtime: u64,
    new_vtime: u64,
) -> i32 {
    if peer_preempts(cur_level, new_level, cur_vtime, new_vtime) {
        1
    } else {
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn weights_levels_and_quanta() {
        assert_eq!(clamp(-99), -5);
        assert_eq!(clamp(99), 7);
        assert_eq!(clamp(0), 0);
        assert_eq!(weight(-5), 13);
        assert_eq!(weight(0), 8);
        assert_eq!(weight(7), 1);
        assert_eq!(weight(-99), 13);
        assert_eq!(level(-5), 0);
        assert_eq!(level(-3), 0);
        assert_eq!(level(-2), 1);
        assert_eq!(level(0), 1);
        assert_eq!(level(1), 2);
        assert_eq!(level(2), 2);
        assert_eq!(level(3), 3);
        assert_eq!(level(4), 3);
        assert_eq!(level(5), 4);
        assert_eq!(level(7), 4);
        assert_eq!(quantum(-5), 6);
        assert_eq!(quantum(0), 4);
        assert_eq!(quantum(2), 3);
        assert_eq!(quantum(4), 2);
        assert_eq!(quantum(7), 1);
    }

    #[test]
    fn pick_smallest_vruntime_and_tie_cursor() {
        // ready: 1 and 3; vruntime: slot 1=50, slot 3=20 -> slot 3 wins.
        let ready = [0u8, 1, 0, 1];
        let vt = [0u64, 50, 0, 20];
        assert_eq!(pick_ready(&ready, &vt, 0, -1), 3);
        // Equal vruntime: first READY from the cursor wins.
        let vt2 = [0u64, 10, 0, 10];
        assert_eq!(pick_ready(&ready, &vt2, 0, -1), 1);
        assert_eq!(pick_ready(&ready, &vt2, 2, -1), 3);
        // Excluded slot is skipped; every slot blocked -> -1.
        let vt3 = [0u64, 5, 0, 9];
        assert_eq!(pick_ready(&ready, &vt3, 0, 1), 3);
        let none = [0u8; 4];
        assert_eq!(pick_ready(&none, &vt3, 0, -1), -1);
        assert_eq!(pick_ready(&[], &[], 0, -1), -1);
    }

    #[test]
    fn min_vtime_ignores_blocked_and_empty() {
        let runnable = [0u8, 1, 1, 0];
        let vt = [1u64, 40, 15, 2];
        assert_eq!(min_vtime(&runnable, &vt), 15);
        let none = [0u8; 4];
        assert_eq!(min_vtime(&none, &vt), 0);
        assert_eq!(min_vtime(&[], &[]), 0);
    }

    #[test]
    fn preemption_rule() {
        // Higher level (smaller number) always preempts, even with quantum left.
        assert!(!keep_current(2, 1, 3));
        // Same or lower level cannot preempt while the current quantum holds.
        assert!(keep_current(2, 2, 3));
        assert!(keep_current(2, 3, 3));
        // Spent quantum lets same-or-lower level take over.
        assert!(!keep_current(2, 2, 0));
        assert!(!keep_current(2, 3, 0));
    }

    #[test]
    fn fair_peer_preempts_inside_quantum() {
        // Equal level and a peer at or below our vruntime: the peer runs now,
        // even while the current quantum has ticks left.
        assert!(peer_preempts(1, 1, 256, 128));
        assert!(peer_preempts(1, 1, 256, 256));
        // A peer behind on vruntime cannot preempt a same-level task.
        assert!(!peer_preempts(1, 1, 128, 256));
        // Different level never uses this rule: quantum hold decides.
        assert!(!peer_preempts(1, 0, 256, 128));
    }
}
