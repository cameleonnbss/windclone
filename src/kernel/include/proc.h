/* WindClone — the process table and a cooperative round-robin scheduler.
 *
 * Phase 4 and 5 proved a program could be *loaded* and *run*; what it never
 * had was two of them alive at once. That was not laziness, it was a hard
 * limit: one address space and one fixed load base (0x400000) meant a second
 * program would overwrite the first, so `usermode_run()` finished one before
 * starting the next. This file breaks that limit.
 *
 * Each process now owns its own page tables. paging_clone_address_space()
 * copies the kernel's view wholesale — text, data, the HHDM, the heap at
 * 256 GiB, the VGA window — so the kernel keeps running unchanged no matter
 * whose CR3 is loaded, and hands back a *private, empty* user window for the
 * loader to fill. Two processes can therefore hold the same virtual address
 * 0x400000 and never see each other's bytes. That is the isolation the earlier
 * phases deliberately did not have, and it is what makes a scheduler mean
 * something rather than being a run-to-completion loop with extra steps.
 *
 * The switch itself needs no new assembly. A syscall enters through
 * syscall_stub, which builds a full `struct syscall_frame` on the kernel's
 * IRQ stack and iretq's out of it when the handler returns. So to switch from
 * A to B we save A's frame into A's table slot, load B's CR3, copy B's saved
 * frame over the one on the stack, and simply return: the stub's iretq then
 * resumes B. The kernel IRQ stack is re-loaded from the TSS on every ring 3 ->
 * ring 0 entry, so nothing of a suspended process is left stranded on it —
 * which is exactly why a *cooperative* switch (taken inside a syscall) is
 * clean here and why timer-driven preemption is the separate next step.
 *
 * Scheduling policy is round-robin over the READY set, with a numeric priority
 * as the tie-break (lower number runs first) — the "priority round-robin" the
 * roadmap named, honest about being cooperative for now.
 *
 * The table also holds one entry that is not a process in that sense: the
 * desktop shell's own slot, pid 1. It has no address space and no trap frame
 * because the shell's code runs on the kernel stack from the idle loop — what
 * it has is *parenthood*. Every program the prompt starts or the start menu
 * clicks is created as its child, which is what lets those programs use
 * spawn/wait/kill at all and lets the shell reap them instead of having the
 * end-of-run sweep forget them. See proc_shell_start() and proc_sched_visit().
 *
 * A program the shell starts is now *live*, not an excursion. The launch path
 * (proc_spawn_async) only places it in the table and returns; the idle loop then
 * drives the CPU in bounded slices (proc_sched_visit), so the compositor keeps
 * painting and the terminal keeps receiving output for as long as the process
 * runs. That is what "a window owns a live process" means here, and it is the
 * reason the visit resumes through a saved frame (usermode_resume) rather than
 * restarting a program at its entry point the way the synchronous boot demos
 * still do — those finish before the idle loop ever visits, so both models share
 * one table and one exit anchor without ever colliding.
 *
 * Parenthood has a second half, and it is the one a process tree only shows when
 * somebody dies too early: a parent that exits before its children does not take
 * them with it, and it must not leave them ownerless either. The shell slot is
 * therefore also the *adopter* — every orphan's `parent` is rewritten to pid 1 at
 * the moment of the death, whether the child was running or already a zombie, and
 * the exit code it will leave becomes collectable by somebody instead of written
 * into a slot no wait() could ever name. kill() does the same for its victim's
 * children; there are only two ways a process ends and both of them place the
 * leftovers. The claim is testable from both sides of the boundary at once: the
 * kernel prints the re-parenting, and the adopted program reads the new pid back
 * through getppid().
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PROC_H
#define WINDCLONE_PROC_H

#include <stdint.h>

#include "syscall.h"   /* struct syscall_frame — the saved context type */
#include "elf.h"       /* struct elf_page + ELF_MAX_PAGES */
#include "fds.h"       /* per-process descriptor table */

#define PROC_MAX         16     /* resident processes at once */
#define PROC_NAME_MAX    24
#define PROC_PAGES_MAX   (ELF_MAX_PAGES + 8)   /* image + the four stack pages */
#define PROC_TABLES_MAX  40     /* P4 + PDPT + PD + 32 per-2MiB page tables */
#define PROC_KSTACK_SIZE (16 * 1024)   /* private kernel stack per task */
#define PROC_KSTACK_GUARD 64            /* canary bytes at the stack bottom */
#define PROC_PRIO_MIN    (-5)
#define PROC_PRIO_MAX    7
/* Per-process resource limits. The memory budget is the same ceiling the ELF
 * loader enforces (image + stack pages, 64 MiB max so large programs such as
 * browser/vidplay still fit); the CPU budget is 6000 ticks (60 s at 100 Hz)
 * and is charged by the timer to a task that actually runs. Crossing it ends
 * only that task with -SIGKILL; the 8 process slots are the global cap. */
#define PROC_MEM_LIMIT_PAGES  PROC_PAGES_MAX
#define PROC_MMAP_BASE  0x10000000ULL   /* 256 MiB, below the 2 GiB user window */
#define PROC_MMAP_LIMIT 0x18000000ULL   /* 384 MiB                              */
#define PROC_CPU_LIMIT_TICKS  6000
/* A READY task that waits this many 100 Hz ticks is scheduled by the starvation
 * guard even if the running task is on a higher priority level and still has
 * quantum left. 4 ticks = 40 ms; the weighted-fair vruntime rule already
 * bounds the wait, this cap makes the bound explicit and testable. */
#define PROC_STARVE_TICKS     4

enum proc_state {
    PROC_FREE = 0,    /* slot unused                                       */
    PROC_READY,       /* runnable, waiting its turn                        */
    PROC_RUNNING,     /* owns the CPU now                                  */
    PROC_EXITED,      /* ran to exit(); the zombie, reaped by parent's wait —
                      * unless the wake that carried its pid and code already
                      * answered that wait, in which case it ends here       */
    PROC_BLOCKED,     /* asleep in wait(): only a child's exit wakes it     */
    PROC_STOPPED,     /* suspended by SIGSTOP/SIGTSTP until SIGCONT         */
    PROC_KERNEL       /* a slot owned by kernel code, not by a CPU context:
                       * the desktop shell's own entry. It has no address
                       * space and no trap frame, so the scheduler must never
                       * pick it, `kill` must never end it, and the sweep at
                       * the end of a run must never take it. Everything the
                       * shell starts is a child of this slot.             */
};

/* The switch a syscall asks for, passed to the scheduler's one switch point:
 * retire the caller as READY (yield), as EXITED (exit, with a code), or as
 * BLOCKED (wait found no zombie yet and there are live children). */
#define SWITCH_YIELD 0
#define SWITCH_EXIT  1
#define SWITCH_BLOCK 2
#define SWITCH_YIELD_PURE 3   /* yield without charging the idle-visit budget */

/* What a PROC_BLOCKED slot is asleep on, and so what is allowed to wake it.
 * Without this the one state would mean two different things and `wake_parent()`
 * would answer a keystroke as if it were a child's death — planting a pid in a
 * register nobody in read() is waiting for. A sleeper with no reason recorded is
 * treated as a child waiter, which is what every process blocked before this
 * field existed. */
#define BLOCK_NONE   0
#define BLOCK_CHILD  1               /* asleep in wait(): a child's exit wakes it */
#define BLOCK_INPUT  2               /* asleep in read(0): a keystroke wakes it  */
#define BLOCK_SLEEP  3               /* asleep in sleep(): the timer wakes it    */
#define BLOCK_PIPE   4               /* asleep on a full/empty pipe end          */
#define BLOCK_SIGNAL 5               /* asleep in sigsuspend()/sigwait()         */
#define BLOCK_POLL   6               /* asleep in poll()/select()                */
#define BLOCK_FCNTL  7               /* asleep in F_SETLKW() waiting on a lock   */
#define BLOCK_NET    8               /* asleep on a socket E/S (send/recv/...)*/

/* Attente reseau precise : la reprise est faite par unix_net_resume(). */
#define NET_WAIT_RECV    1
#define NET_WAIT_SEND    2
#define NET_WAIT_ACCEPT  3
#define NET_WAIT_CONNECT 4

/* Signal state carried per process (v0.1.492). */
#define PROC_SIG_MAX    32
#define PROC_SIG_DEPTH  8
#define PROC_SIGTRAMP_ADDR 0x0F000000ULL
#define WC_KILL_BIT(sig) (1ULL << ((sig) - 1))

#define PROC_ENV_MAX   64
#define PROC_ENV_NAME  24
#define PROC_ENV_VALUE 112
#define PROC_CMDLINE_MAX 256
#define PROC_CWD_MAX   128

/* One process. The context is a whole syscall_frame: for a process that has
 * already run it is what the stub will pop on resume; for one that has not run
 * yet it is a synthetic frame whose rip/rsp land _start on its entry point. */
/* One mmap() region (v0.1.494). Pages are materialised on first access. */
#define PROC_VMA_MAX 32
struct proc_vma {
    uint8_t  used;
    uint8_t  prot;
    uint8_t  shared;
    uint8_t  is_file;
    int      vfd;             /* referenced VFS descriptor, -1 for anon */
    uint64_t start;
    uint64_t pages;
    uint64_t file_off;        /* byte offset of start in file, anon 0      */
    uint64_t page_index;      /* pool index of start (file off/4096 or anon base) */
    uint64_t tag;             /* shared pool tag: file key or anon region */
};

struct proc {
    int      pid;
    int      state;
    int      priority;
    int      cpu;                  /* core that owns this task's queue     */
    uint64_t cr3;                 /* physical base of the process P4        */
    uint64_t p4_virt;             /* HHDM pointer to it, to edit later      */
    struct syscall_frame ctx;
    struct elf_page pages[PROC_PAGES_MAX];   /* image + stack leaf frames */
    unsigned npages;
    uint64_t tables[PROC_TABLES_MAX];        /* private page-table frames */
    unsigned ntables;
    int      exit_code;
    int      parent;                /* pid that may reap this zombie; 0 = none  */
    int      pgid;                  /* process group (job control)            */
    int      wait_pid;              /* waitpid filter: >0 pid, <0 pgid, 0 any */
    uint64_t wait_out;              /* blocked waiter's int *user pointer, or 0 */
    int      wake_code;             /* exit code staged for that pointer        */
    int      wake_pid;              /* pid staged for the race-path wake        */
    int      wake_pending;          /* 1 = a child's death has already promised
                                     * this wait() its pid; also the guard that
                                     * keeps a second death from overwriting it  */
    int      stop_sig;              /* signal that stopped this task (SIGTSTP)  */
    int      stop_reported;         /* 1 = parent already saw this stop event   */
    int      cont_reported;         /* 1 = SIGCONT happened, not yet reported   */
    int      blocked_on;            /* BLOCK_* — what a PROC_BLOCKED slot waits
                                     * for. The wake source has to match it, or a
                                     * keystroke would answer a wait() and a
                                     * child's death would answer a read(0).    */
    uint64_t in_buf;                /* a blocked read(0)'s user buffer, or 0    */
    uint64_t in_len;                /* bytes that call asked for                */
    int      in_ready;              /* 1 = a keystroke is waiting for it,
                                     * 2 = another process took the keyboard and
                                     * this read comes back with nothing       */
    int      in_reported;           /* 1 = the "asleep until a keystroke" line has
                                     * already been said for this process. A reader
                                     * blocks once per character it is handed, so
                                     * without this the report is a line per key —
                                     * noise that hides the one fact it states.   */
    char     name[PROC_NAME_MAX];
    uint64_t cpu_ticks;          /* 100 Hz ticks charged to this task        */
    uint64_t vruntime;           /* weighted fair-scheduler virtual time   */
    int      slice_left;         /* ticks left in this priority quantum     */
    uint32_t wait_ticks;         /* ticks spent READY since last scheduled   */
    uint64_t wake_tsc;           /* RDTSC at wake-up, 0 while not waiting    */
    uint8_t  wake_boost;         /* 1 = take CPU at the next timer tick      */
    uint32_t kstack_peak;        /* high-water mark, bytes below top        */
    int      kstack_overflow;    /* canary corrupted by a kernel stack smash */
    uint64_t kstack_base;        /* guard bytes at the bottom of the stack  */
    uint64_t kstack_top;         /* initial RSP0 for ring 3 -> ring 0       */
    /* Unix process state: descriptors, exported environment and cwd. */
    struct pfd fds[PROC_FD_MAX];
    struct {
        uint8_t used;
        char    name[PROC_ENV_NAME];
        char    value[PROC_ENV_VALUE];
    } env[PROC_ENV_MAX];
    char     cwd[PROC_CWD_MAX];
    char     cmdline[PROC_CMDLINE_MAX];
    int      cmdline_len;
    uint32_t umask;              /* permission bits cleared on create      */
    uint32_t uid;                /* real/effective Unix user id (0 = root)  */
    uint32_t gid;                /* primary Unix group id                   */
    uint32_t ruid;               /* real uid saved across a setuid exec     */
    uint64_t mmap_next;          /* next free address for mmap()           */
    uint64_t mem_limit;          /* per-process address-space bytes, 0 = default static caps */
    uint64_t cpu_limit;          /* per-process CPU ticks, 0 = PROC_CPU_LIMIT_TICKS */
    struct proc_vma vma[PROC_VMA_MAX];
    uint64_t sleep_until;        /* timer tick deadline for sleep()          */
    int      pipe_wait;          /* 1 = read, 2 = write while BLOCK_PIPE     */
    int      pipe_id;
    int      pipe_fd;
    int      pipe_armed;         /* 1 = resume must finish the pipe call     */
    uint64_t pipe_buf;           /* user buffer while blocked on a pipe      */
    uint64_t pipe_len;
    uint64_t sig_handler[PROC_SIG_MAX];
    uint64_t sig_mask[PROC_SIG_MAX];
    uint64_t sig_pending;
    uint64_t sig_blocked;
    uint64_t sig_saved_blocked[PROC_SIG_DEPTH];
    struct syscall_frame sig_frames[PROC_SIG_DEPTH];
    int      sig_depth;
    int      sig_wait_mode;      /* 0 none, 1 sigwait, 2 sigsuspend         */
    uint64_t sig_wait_set;
    uint64_t sig_wait_out;
    uint64_t sig_suspend_old;
    int      sig_interrupt;      /* blocked call must return EINTR          */
    /* poll()/select() wait state (v0.1.493). The requested descriptors are
     * snapshotted in kernel memory so a wake-up can test readiness without
     * touching the waiter's user memory until its own CR3 is live. */
    struct wc_pollfd poll_req[PROC_FD_MAX];
    int      poll_n;
    int      poll_armed;
    int      poll_is_select;
    uint64_t poll_user_fds;
    uint64_t poll_ur, poll_uw, poll_ue;
    uint64_t poll_deadline;
    int      fcntl_armed;        /* 1 = F_SETLKW blocked, resume returns 0 */
    /* Attente BLOCK_NET (0.1.883) : condition, socket et arguments du
     * syscall a terminer dans wakeup_deliver() quand les pages du processus
     * sont de nouveau actives. */
    int      net_armed;
    int      net_wait_kind;
    int      net_fd;
    uint64_t net_buf;
    uint64_t net_len;
    uint64_t net_done;
    uint64_t net_deadline;
    unsigned char fxstate[512] __attribute__((aligned(16))); /* XMM/FPU save area */
    int      fx_valid;
};

/* Address-space accounting for the per-process limit (0.1.797): leaf frames
 * recorded in pages[] plus private page-table frames in tables[].  COW frames
 * shared with a parent are counted once per process because each address space
 * maps that page; the parent's original owner was already charged.  Virtual
 * VMA reservations are charged by mmap.c on top of this when a mapping is
 * created. */
uint64_t proc_mem_used_bytes(const struct proc *p);
/* 1 when charging extra_frames more 4 KiB frames keeps p inside its mem_limit
 * (or when no explicit limit is set). */
int  proc_mem_within_limit(const struct proc *p, uint64_t extra_frames);

/* Load `path` into a fresh address space, set up its stack and command line,
 * and make it runnable. argc/argv follow the usermode_run() convention: NULL
 * or argc <= 0 means "run it as its own name". Returns the pid, or -1. */
int  proc_create(const char *path, int argc, const char *const *argv,
                 int priority);

/* Enter ring 3 on the first runnable process and drive the cooperative
 * round-robin until every process has exited. Runs on the kernel (boot) stack
 * and returns there when the last process calls exit(). A no-op when there is
 * nothing runnable. */
void proc_run_all(void);

/* Enable the CPU FPU/SSE state and record the clean XMM template used for a
 * process that has not run yet. Called once from kmain before ring 3. */
void proc_fx_init(void);

/* Rafraichit les globals d'identite (uid/gid/ruid) lus par les chemins
 * courts asm SYS_GETUID/SYS_GETGID/SYS_RUID. A appeler apres exec et
 * setuid/setgid sur le processus courant. */
void proc_publish_ids(void);

/* #NM (vecteur 7) : gere le CR0.TS paresseux du scheduler (0.1.840).
 * Retourne 1 si le piege est le notre (l'instruction est rejouee). */
int proc_fpu_nm(void);

/* Called from the syscall handler when a process gives up the CPU, or exits.
 * These rewrite `f` so the stub's iretq resumes the next process, or unwind
 * back to proc_run_all() when there is none. proc_exit does not return. */
void proc_yield(struct syscall_frame *f);
void proc_yield_pure(struct syscall_frame *f);
void proc_exit(struct syscall_frame *f, int code);

/* A CPU exception that came from ring 3 (v0.1.68). Ends the running program
 * through the ordinary exit arm with code -sig, so its parent's wait(), the
 * shell's reap line and adoption behave exactly as they do for exit(). The
 * exception handler calls this only for faults a program can own; #DF, NMI and
 * machine check still halt the machine. `cr2` is the faulting address for a
 * page fault and 0 for the other vectors, used for the log line only. Does not
 * return to the faulting instruction: either the stub's iretq resumes another
 * process, or the scheduler unwinds to the idle loop. */
void proc_fault_exit(struct syscall_frame *f, int sig, uint64_t cr2, int vector);

/* wait(int *code_out) from ring 3. Reaps a zombie child (slot back to FREE,
 * child's exit code written to *code_out) and returns its pid; blocks the
 * caller when it still has live children that have not exited; answers
 * -WC_ECHILD when it has none. Blocking rewrites `f` like yield does, so the
 * syscall "returns" only when a child's exit wakes this process. Only valid
 * while the scheduler is driving the CPU. */
/* Returned by blocking syscalls after sched_switch() has replaced *f with the
 * next process's context. The caller must not write f->rax in that case. */
#define PROC_SWITCHED 0x7ffffffe
int  proc_wait(struct syscall_frame *f, uint64_t uout);
int  proc_waitpid(struct syscall_frame *f, int pid, uint64_t uout, int options);
int  proc_setpgid(int pid, int pgid);

/* --- signals (v0.1.492) ------------------------------------------------ */
/* Deliver the first pending unblocked signal to q, rewriting f when a user
 * handler must run. Returns 0 when nothing was delivered, -1 when a handler
 * frame was installed, or the signal number when the default action is fatal. */
int  proc_sig_deliver(struct proc *q, struct syscall_frame *f);
/* Delivery point for the running process: called at syscall return and on a
 * timer tick. Returns 0 normally, -1 when a handler was entered, or a fatal
 * signal number that the caller must turn into exit. */
int  proc_signal_check_current(struct syscall_frame *f);
int  proc_sigaction_set(int sig, const struct wc_sigaction *act,
                        struct wc_sigaction *old);
int  proc_sigprocmask_set(int how, uint64_t set, uint64_t *old);
int  proc_sigsuspend(struct syscall_frame *f, uint64_t mask);
int  proc_sigwait_block(struct syscall_frame *f, uint64_t set, uint64_t uout);
void proc_sigreturn(struct syscall_frame *f);
int  proc_fd_list(int pid, int *fds, int cap);
int  proc_fd_target(int pid, int fd, char *out, unsigned cap);
int  proc_pid_maps(int pid, char *out, unsigned cap);

/* --- poll / select waiters (v0.1.493) ---------------------------------- */
void proc_poll_block(struct syscall_frame *f);
void proc_poll_notify(void);
void proc_fcntl_block(struct syscall_frame *f);
void proc_fcntl_wake_pid(int pid);
int  unix_poll_ready(struct proc *p);
void unix_poll_resume(struct proc *q, struct syscall_frame *f);

/* --- attentes reseau (v0.1.883) --------------------------------------- */
void proc_net_block(struct syscall_frame *f, int kind, int fd,
                    uint64_t buf, uint64_t len, uint64_t done,
                    uint64_t deadline);
void proc_net_wake(void);
int  proc_net_waiters(void);
int  proc_net_busy(void);
int  unix_net_ready(struct proc *p);
void unix_net_resume(struct proc *q, struct syscall_frame *f);
int  proc_getpgid(int pid);
int  proc_pgid_of_pid(int pid);
uint32_t proc_uid_of_pid(int pid);
uint32_t proc_gid_of_pid(int pid);
int  proc_signal_group(int pgid, int sig);
void proc_tty_set_fg(int pgid);
int  proc_tty_get_fg(void);

/* kill(pid, sig) from ring 3 — one process ending another. Only SIGKILL is
 * implemented (there is no delivery, no masking, no handler: this is
 * termination, not Unix in full, and the roadmap says so).
 *
 * The kill is *synchronous*, and the reason it can be is worth stating: the
 * killer is the running process, so any other target is by definition NOT on
 * the CPU — it is READY or BLOCKED, holding only a saved frame and memory no
 * CR3 points at. That means the kernel can retire it in place exactly as an
 * exiting process retires itself (free its address space, mark it EXITED with
 * code -SIGKILL, wake its parent) without touching a trap frame at all.
 * Deferring death to the victim's next syscall boundary would have needed a
 * "owed" flag and would leave a compute loop unkillable; killing a running
 * process asynchronously instead means surgery on the tick's frame. Neither
 * is necessary, so neither is done.
 *
 * Killing yourself is the one case that is not in-place: it goes through the
 * exit arm of the switch, so it does not return.
 *
 * Returns 0, -WC_EINVAL (a signal other than SIGKILL), -WC_ESRCH (no such
 * pid, or a pid already exited and awaiting its parent's wait — a zombie
 * cannot be killed twice) or -WC_EPERM (not under the scheduler, so there is
 * no table to kill from). */
int  proc_kill(int pid, int sig, struct syscall_frame *f);

/* Kernel-side termination used by the Task Manager and the shell's TASKKILL:
 * retires a process whose window is being closed, without a running syscall
 * frame. `who` names the caller in the "proc: killed pid ... (SIGKILL) by X"
 * log line; proc_kill_from_kernel() keeps the original taskmgr spelling. */
int  proc_kill_from_kernel(int pid);
int  proc_kill_kernel(int pid, const char *who);
int  proc_signal_kernel(int pid, int sig, const char *who);
int  proc_signal_group_kernel(int pgid, int sig);

/* --- the keyboard, seen from the process table -------------------------
 * The other half of `read(0)`. keyboard.c holds the bytes; these two say what
 * happens when a process wants them and there are none, which is the difference
 * between a program that can type and a program that polls. A read with nothing
 * waiting blocks the caller the way wait() blocks its own — same switch, same
 * saved frame, same resume — and the answer (the bytes, and how many) is
 * delivered at the moment the process is actually resumed, under its own page
 * tables, because that is when its buffer is reachable.
 *
 * `proc_input_read` never returns to its caller when it blocks; it returns
 * through the resume path with rax set to the byte count. A read by a process
 * that is not under the scheduler answers -WC_ENOSYS, exactly as it did before
 * this existed: there is no slot to put to sleep, and pretending otherwise
 * would be a syscall that lies about what it waited for. */
void proc_input_read(struct syscall_frame *f, uint64_t ubuf, uint64_t len);

/* Non-blocking keyboard read: returns queued bytes (0 when none) and never
 * switches the process away. Used by the video player's poll loop. */
void proc_input_nonblock(struct syscall_frame *f, uint64_t ubuf, uint64_t len);

/* Put a keystroke-blocked `pid` back in the runnable set. Called from the idle
 * loop after the byte has already been queued, so the reader wakes with
 * something to read rather than to find nothing. No-op for any other state or
 * for a sleeper waiting on a child. */
void proc_input_wake(int pid);

/* Follow a window-manager focus change: when `pid` becomes the focused
 * program and it is already asleep in read(0), transfer the keyboard claim
 * to it (waking the previous owner with a zero-byte read). Called from the
 * idle loop before key routing. Does nothing when `pid` has not asked for
 * input yet, so a compute-only focused window still lets the prompt type. */
void proc_input_focus(int pid);

/* The pid of the running process, or 0 when the scheduler is not driving
 * anything. 0 is the honest answer for the boot self-check's usermode_run(),
 * which has no table entry; a program the desktop shell starts now has one, so
 * it answers with a real pid. */
int  proc_current_pid(void);

/* Syscall-facing process snapshot (SYS_PROC_INFO): fills `out` with the pid's
 * pid/ppid/state/priority, page accounting, CPU ticks charged and the limits
 * that apply. pid 0 means the calling process. Returns 0, -WC_ESRCH for an
 * unknown/free pid, or -WC_EINVAL for a null output buffer. */
struct wc_proc_info;
int  proc_get_info(int pid, struct wc_proc_info *out);

/* Is `pid` still a process the scheduler would run (READY/RUNNING/BLOCKED)? Used
 * by a program's window to notice, once a frame, that the process it was born for
 * has stopped — so it can finalise (record the exit code, mark the window
 * finished) at the exact moment ownership ends rather than whenever a slot
 * happens to be recycled. Non-zero while live, 0 when gone or unknown. */
int  proc_pid_live(int pid);

/* The exit code a finished `pid` left, looked up by its never-reused pid in a
 * small append-only log the kernel writes at the moment a slot turns EXITED. So
 * a window can still read the code after the process slot has been reaped (which
 * zeroes the slot's own copy). 0 = wrote *code_out; -1 = no record for that pid. */
int  proc_exit_status(int pid, int *code_out);

/* The pid of the running process's parent, or 0 when it has none (a process the
 * kernel started for a boot demo) or when the scheduler is not driving anything.
 * This is the parent as the table owns it *now*, so a program that was adopted
 * when its parent died answers with the adopter's pid — the ring-3 half of the
 * evidence that adoption happened. */
int  proc_current_ppid(void);

/* Non-zero while proc_run_all() owns the exit path — the flag that tells
 * SYS_EXIT to route through the scheduler instead of unwinding to the shell's
 * caller. */
int  proc_scheduler_active(void);

/* Spawn a process by path from inside the scheduler (SYS_SPAWN). Returns the
 * new pid, or -1. The caller keeps running; the child enters the READY set. */
int  proc_spawn_path(const char *path);

/* Identity of the signed-in session: uid/gid 1000 for a normal account, 0 for
 * root or an empty session. A new process inherits it; kernel-context file
 * creation (shell redirection, desktop apps) uses it too. */
void proc_session_ids(uint32_t *uid, uint32_t *gid);

/* --- the shell as a process -------------------------------------------
 * The desktop's command line is kernel code, so it never had an entry in the
 * table it drives: every program the prompt or the start menu started was an
 * excursion into ring 3 with no parent, which is why spawn/kill/wait could
 * only refuse and why a leftover slot had to be swept rather than reaped.
 * These calls give it one, and run the shell's programs underneath it. */

/* Claim the shell's slot — once, idempotent, and the first claim takes pid 1.
 * Returns the pid, or 0 when the table has no room (which would mean the boot
 * got that far with no process table at all). */
int  proc_shell_start(void);

/* The shell slot's pid, or 0 before proc_shell_start() has run. */
int  proc_shell_pid(void);

/* --- the shell running a program, without freezing the screen -----------
 * The old path, proc_run_program(), entered ring 3 and did not come back until
 * the program and everything it spawned had exited. That is why a menu click or
 * a typed word froze the desktop: the idle loop, and with it every repaint, was
 * stuck behind the call. These three replace it, and the difference is that a
 * launch no longer *runs* — it only *places* a process in the table, and the
 * idle loop keeps the machine painting while the scheduler visits it. */

/* Start `path` as a child of the shell's slot and return its pid immediately,
 * without running it. This is what the prompt and the start menu call; the
 * process enters the READY set and the next proc_sched_visit() gives it the CPU
 * for a slice. Claims the shell slot if it somehow has not been, and returns -1
 * when the program cannot be built or there is no room in the table. The caller
 * gets a pid, not an exit code — the code arrives later, when the process
 * actually finishes, through the reap line the visit prints. Only valid from
 * kernel context, and never while the scheduler is already driving the CPU. */
int  proc_spawn_async(const char *path, int argc, const char *const *argv,
                      int *pid_out);
/* Same, with an explicit initial priority (-5..7, five scheduling levels). */
int  proc_spawn_async_prio(const char *path, int argc, const char *const *argv,
                           int *pid_out, int priority);
/* Number of scheduling priority levels derived from -5..7. */
#define PROC_PRIO_LEVELS 5
#define PROC_PRIO_DEFAULT 0

/* One bounded slice of the scheduler, driven by the idle loop. If nothing is
 * runnable it returns at once; otherwise it resumes the live processes (each
 * through its saved frame — the reason the visit can continue a program that a
 * tick interrupted mid-loop rather than restarting it), and hands the CPU back
 * after a few switches so the idle loop repaints and polls input before the
 * next visit. On the way home it reaps whatever finished. Not re-entrant: the
 * boot demos run their own synchronous proc_run_all() to completion before this
 * is ever called, so the two never share the exit anchor. */
void proc_sched_visit(void);

/* How many table slots are neither FREE nor the shell's own — the cheap test
 * the idle loop uses to skip the visit entirely when no program is live. */
/* A summary of one process, for the Task Manager and `ps`: the fields that
 * describe a slot without exposing its address space or trap frame. */
struct proc_info {
    int      pid;
    char     name[PROC_NAME_MAX];
    int      state;
    int      parent;             /* pid that owns this slot, 0 = none      */
    uint64_t mem_bytes;          /* image pages * 4096 (+ page tables)      */
    int      priority;
    uint64_t cpu_ticks;          /* 100 Hz ticks charged to this task      */
    int      cpu;                /* owning core (0 = BSP, 1 = AP)          */
    uint32_t kstack_peak;        /* bytes of private kernel stack used     */
    int      kstack_overflow;    /* 1 when the stack canary was smashed    */
    uint64_t kstack_base;
    uint64_t kstack_top;
    uint64_t cr3;              /* root page table physical address        */
    uint64_t npages;           /* mapped image/stack frames               */
    uint64_t ntables;          /* page-table frames owned by the process  */
};

/* Fill `out` with every live process (FREE slots excluded), up to `cap`.
 * Returns the number written. The shell's own slot is included. This is the
 * single read path the Task Manager uses, so it never walks windows. */
int  proc_list(struct proc_info *out, int cap);
int  proc_cpu_has_ready(int cpu);
void proc_smp_sched_enable(void);
extern volatile uint8_t wc_smp_mode;
int  proc_tick_account_cpu(void);

int  proc_live_count(void);

/* Wake latency counters (RDTSC from BLOCKED -> READY to the resume switch). */
void proc_wake_stats(uint64_t *count, uint64_t *avg_cycles, uint64_t *max_cycles);

/* Timer-driven preemption. Called from the IRQ0 path with the interrupted
 * frame after the tick is accounted and EOI'd. Returns non-zero only when it
 * actually switched: in that case it has loaded another process's CR3 and
 * overwritten `f`, so the stub's iretq resumes that process instead. When the
 * interrupted context is not ring 3, or no other process is runnable, it is a
 * no-op and returns 0 — the same process simply continues. */
int  proc_timer_preempt(struct syscall_frame *f);

/* Per-task kernel stack safety. Called on ring 3 entry/exit paths and on the
 * timer tick; samples the high-water mark and verifies the 64-byte canary at
 * the bottom of the task's private 16 KiB kernel stack. Returns 1 when the
 * guard is corrupted (and logs the overflow once); the caller then kills the
 * current task through proc_fault_exit() so one stack smash cannot halt the
 * machine. */
int  proc_kstack_check_current(struct syscall_frame *f);

/* Test hook: corrupt the guard canary of a live user task's kernel stack so
 * the next tick/syscall exercises the real overflow-detection path. Returns 0
 * when a task was corrupted, -1 when the pid is not a killable user task. */
int  proc_kstack_corrupt(int pid);

/* Change a live task's scheduler priority (-5..7, lower number runs first).
 * Returns 0, -WC_ESRCH for an unknown/zombie pid, -WC_EPERM for the kernel
 * shell slot, -WC_EINVAL for an out-of-range priority. */
int  proc_set_priority(int pid, int priority);

/* --- Unix process calls (v0.1.467) ------------------------------------- */
struct wc_proc_entry;
struct proc *proc_current_proc(void);
int  proc_fork(struct syscall_frame *f);
int  proc_exec(struct syscall_frame *f, const char *path, int argc,
               const char *const *argv, const char *const *envp, int envc);
int  proc_env_get(const char *name, char *out, int cap);
int  proc_env_set(const char *name, const char *value);
int  proc_env_at(int index, char *out, int cap);
int  proc_env_at_pid(int pid, int index, char *out, int cap);
int  proc_env_write_current(const void *buf, uint64_t len);
int  proc_cmdline_get(int pid, char *out, int cap);
const char *proc_getcwd(void);
int  proc_setcwd(const char *path);
int  proc_sleep(struct syscall_frame *f, uint64_t ms);
void proc_sleep_tick(void);
int  proc_pipe_block(struct syscall_frame *f, int is_write, int pipe_id,
                     int fd, uint64_t buf, uint64_t len);
void proc_pipe_wake(int pipe_id, int for_write);
int  proc_list_entries(struct wc_proc_entry *out, int cap);
int  proc_any_cwd_under(const char *path);
const char *proc_current_name(void);
const char *proc_state_name(int state);
int  proc_current_state(void);

#endif
