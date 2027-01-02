/* WindClone — process table + cooperative round-robin scheduler. See proc.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "runqueue.h"
#include "proc.h"
#include "paging.h"
#include "desktop.h"   /* desktop_key_pid: only the focused window owns keys */
#include "pmm.h"
#include "elf.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "usermode.h"   /* USER_* window + the argv convention */
#include "wcabi.h"       /* WC_ECHILD / WC_EFAULT for proc_wait */
#include "keyboard.h"    /* the ring a program's read(0) drains */
#include "shell.h"       /* shell_set_errorlevel: cmd's %ERRORLEVEL% is the code */
#include "log.h"         /* kerror: fault journal entries */
#include "gdt.h"         /* per-task RSP0 (kernel stack per TSS) */
#include "net.h"         /* net_udp_release_pid: close sockets owned by a dead pid */
#include "socket.h"      /* sockets_release_pid: libère les sockets du pid mort */
#include "fds.h"
#include "pipes.h"
#include "timer.h"
#include "perf.h"
#include "unixfs.h"
#include "mmap.h"
#include "kmalloc.h"
#include "sched.h"      /* scheduling policy in Rust (sched.c / wc_sched.rs) */
#include "tmpfs.h"       /* session user -> default uid/gid for new processes */
#include "spinlock.h"    /* table des processus protegee pour SMP (0.1.910) */
#include "smp.h"

void panic(const char *why);
extern void unix_fcntl_release_pid(int pid);
extern void unix_fcntl_abort_pid(int pid);

/* --- per-process memory accounting (0.1.797) ---------------------------- */
uint64_t proc_mem_used_bytes(const struct proc *p)
{
    if (p == NULL)
        return 0;
    return ((uint64_t)p->npages + (uint64_t)p->ntables) * 4096ULL;
}

int proc_mem_within_limit(const struct proc *p, uint64_t extra_frames)
{
    if (p == NULL || p->mem_limit == 0)
        return 1;
    uint64_t used = (uint64_t)p->npages + (uint64_t)p->ntables;
    uint64_t lim = p->mem_limit / 4096ULL;
    if (lim < used)
        return 0;
    return extra_frames <= lim - used;
}

/* Largest ELF image page count that leaves room for the fixed 512 KiB stack,
 * the TLS anchor and worst-case page-table branches inside mem_limit.  With no
 * explicit limit the historical static cap is unchanged. */
static unsigned proc_image_cap(const struct proc *p)
{
    unsigned cap = PROC_MEM_LIMIT_PAGES;
    if (p == NULL || p->mem_limit == 0)
        return cap;
    uint64_t total = p->mem_limit / 4096ULL;
    uint64_t used = (uint64_t)p->npages + (uint64_t)p->ntables;
    if (used >= total)
        return 0;
    uint64_t avail = total - used;
    uint64_t stack = (USER_STACK_SIZE / 4096ULL) + 1ULL; /* stack + TLS anchor */
    uint64_t tables_reserve = 6ULL;
    if (avail <= stack + tables_reserve)
        return 0;
    uint64_t room = avail - stack - tables_reserve;
    /* A fresh 2 MiB branch can add one page table per 512 image pages, plus
     * one for the 2 Bitmap memory regions at the top of the image. */
    uint64_t img_tables = (room + 511ULL) / 512ULL + 2ULL;
    if (room <= img_tables)
        return 0;
    uint64_t img = room - img_tables;
    if (img < cap)
        cap = (unsigned)img;
    return cap;
}

/* The privilege handover, provided by stubs.asm. usermode_enter() stashes the
 * kernel's rsp/rbp and iretq's into ring 3; user_exit_to_kernel() restores them
 * so a syscall can unwind back to whoever entered — the mechanism proc_run_all()
 * uses to get home once the last process exits. usermode_resume() is the
 * idle-driven scheduler's way in: it reloads a *saved* frame rather than
 * starting a program at its entry point, so a visit can continue a process a
 * tick left mid-loop. All three share the one kernel anchor slot, which is safe
 * because the synchronous boot runs and the idle visits never overlap. */
extern void usermode_enter(uint64_t entry, uint64_t user_rsp,
                           uint64_t argc, uint64_t argv, uint64_t auxv);
extern void usermode_resume(struct syscall_frame *ctx);
extern void usermode_resume_cpu(struct syscall_frame *ctx, int cpu);
/* src/kernel/context_asm.asm: 176-byte syscall_frame copy (22 qwords). */
extern void ctx_copy_asm(void *dst, const void *src);
/* src/kernel/context_asm.asm: resume a saved frame directly (noreturn). */
extern void ctx_resume_asm(const struct syscall_frame *ctx)
    __attribute__((noreturn));
extern void user_exit_to_kernel(void) __attribute__((noreturn));
extern void user_exit_to_kernel_cpu(int cpu) __attribute__((noreturn));

/* Ring-3 selectors, matching the GDT layout in gdt.c and the values
 * usermode_enter() pushes: cs = 0x20|3, ss = 0x18|3, rflags.IF set. */
#define PROC_USER_CS     0x23ULL
#define PROC_USER_SS     0x1BULL
#define PROC_USER_FLAGS  0x202ULL


static unsigned char fx_template[512] __attribute__((aligned(16)));
static int fx_template_valid;

static inline void fx_save_area(void *p)
{
    __asm__ volatile("fxsave64 (%0)" : : "r"(p) : "memory");
}

static inline void fx_load_area(const void *p)
{
    __asm__ volatile("fxrstor64 (%0)" : : "r"(p) : "memory");
}

void proc_fx_init(void)
{
    fx_save_area(fx_template);
    fx_template_valid = 1;
}

static struct proc table[PROC_MAX];
/* Per-core running slot and scheduler state (0.1.914). */
static int sched_current[SMP_MAX_CPUS] = { -1, -1, -1, -1, -1, -1, -1, -1 };
static inline int sched_cpu(void)
{
    int c = smp_cpu_id();
    return (c >= 0 && c < SMP_MAX_CPUS) ? c : 0;
}
#define current (sched_current[sched_cpu()])
static spinlock_t proc_table_lock = SPINLOCK_INIT;

/* --- FPU/SSE paresseux (0.1.840) --------------------------------------
 * Le noyau et le userland sont compiles sans SSE ; seuls Duktape et
 * win32_math touchent aux registres XMM. Le scheduler ne sauve donc plus
 * FXSAVE/FXRSTOR a chaque commutation : il pose CR0.TS et le processeur
 * leve #NM (vecteur 7) au premier usage reel. Le gestionnaire sauve alors
 * l'etat du proprietaire courant (fpu_owner) et charge celui de la tache
 * qui reprend. Une tache qui n'utilise pas le FPU ne paie aucun FXSAVE. */
static int sched_fpu_owner[SMP_MAX_CPUS] = { -1, -1, -1, -1, -1, -1, -1, -1 };
#define fpu_owner (sched_fpu_owner[sched_cpu()])

static inline void fpu_set_ts(void)
{
    uint64_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    if (cr0 & (1ULL << 3))
        return;                 /* TS deja pose : aucune ecriture CR0 */
    cr0 |= (1ULL << 3);
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

static inline void fpu_clear_ts(void)
{
    uint64_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ULL << 3);
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

/* #NM (vecteur 7) : TS leve par le scheduler. Retourne 1 quand le piege est
 * le notre (l'instruction fautive sera rejouee par iretq), 0 sinon. */
int proc_fpu_nm(void)
{
    uint64_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    if (!(cr0 & (1ULL << 3)))
        return 0;
    fpu_clear_ts();
    int owner = fpu_owner;
    int cur = current;
    if (owner >= 0 && owner < PROC_MAX && owner != cur) {
        fx_save_area(table[owner].fxstate);
        table[owner].fx_valid = 1;
    }
    if (cur >= 0 && cur != owner) {
        if (table[cur].fx_valid)
            fx_load_area(table[cur].fxstate);
        else if (fx_template_valid) {
            fx_load_area(fx_template);
            table[cur].fx_valid = 1;
        }
    } else if (cur < 0 && fx_template_valid) {
        fx_load_area(fx_template);
    }
    fpu_owner = cur;
    return 1;
}

/* Etat FPU logique du parent copie dans l'enfant au fork(). */
static void fpu_copy_state(struct proc *dst, int parent_idx)
{
    if (parent_idx >= 0 && parent_idx < PROC_MAX && fpu_owner == parent_idx) {
        fpu_clear_ts();
        fx_save_area(dst->fxstate);
        dst->fx_valid = 1;
    } else if (parent_idx >= 0 && parent_idx < PROC_MAX &&
               table[parent_idx].fx_valid) {
        memcpy(dst->fxstate, table[parent_idx].fxstate, sizeof dst->fxstate);
        dst->fx_valid = 1;
    } else {
        dst->fx_valid = 0;
    }
}

/* Oublie l'etat d'une tache qui sort ou dont l'image est remplacee. */
static void fpu_forget_slot(int idx)
{
    for (int c = 0; c < SMP_MAX_CPUS; c++)
        if (sched_fpu_owner[c] == idx)
            sched_fpu_owner[c] = -1;
    if (idx >= 0 && idx < PROC_MAX)
        table[idx].fx_valid = 0;
}

/* Exported for the assembly SYS_SCHED_YIELD short path (stubs.asm): 1 when
 * at least one task is READY, so a yield with no competitor can return 0
 * without saving the frame or entering the scheduler. A bitmask and a count
 * replaced the full PROC_MAX scan on every state change (0.1.840). The
 * current task is RUNNING when it issues a syscall, so any READY bit is
 * another task. */
volatile uint64_t wc_yield_other_ready;
volatile uint8_t wc_smp_mode;
static uint32_t cpu_ready_mask[SMP_MAX_CPUS];
static int cpu_ready_count[SMP_MAX_CPUS];
static spinlock_t ready_lock = SPINLOCK_INIT;
static inline __attribute__((always_inline))
void proc_state_update(int now, int idx)
{
    if (idx < 0 || idx >= PROC_MAX)
        return;
    uint64_t irqf;
    spin_lock_irqsave(&ready_lock, &irqf);
    int old = table[idx].state;
    table[idx].state = now;
    uint32_t bit = 1u << idx;
    int cpu = table[idx].cpu;
    if (cpu < 0 || cpu >= SMP_MAX_CPUS)
        cpu = 0;
    if (old == PROC_READY && now != PROC_READY) {
        cpu_ready_mask[cpu] &= ~bit;
        if (cpu_ready_count[cpu] > 0)
            cpu_ready_count[cpu]--;
    } else if (old != PROC_READY && now == PROC_READY) {
        cpu_ready_mask[cpu] |= bit;
        cpu_ready_count[cpu]++;
    }
    wc_smp_mode = (smp_online_cpus() > 1) ? 1 : 0;
    uint64_t any = 0;
    for (int c = 0; c < SMP_MAX_CPUS; c++)
        if (cpu_ready_count[c] > 0)
            any = 1;
    wc_yield_other_ready = any;
    spin_unlock_irqrestore(&ready_lock, irqf);
}
#define PROC_SET_STATE(p, st) do { \
    proc_state_update((st), (int)((p) - table)); } while (0)

/* Wake latency: stamp the TSC when a blocked task becomes READY and account
 * it when the scheduler resumes that task. A task woken by an interrupt or by
 * another task carries wake_boost so the next timer tick does not keep the
 * current task for the rest of its quantum while the new one waits. */
#ifndef WC_WAKE_BOOST
#define WC_WAKE_BOOST 1
#endif
static uint64_t wake_count;
static uint64_t wake_tsc_total;
static uint64_t wake_tsc_max;

static void wake_mark(struct proc *p)
{
    if (p->wake_tsc == 0)
        p->wake_tsc = perf_rdtsc();
#if WC_WAKE_BOOST
    p->wake_boost = 1;
#else
    p->wake_boost = 0;
#endif
}

static void wake_account(struct proc *p)
{
    if (p->wake_tsc != 0) {
        uint64_t now = perf_rdtsc();
        if (now > p->wake_tsc) {
            uint64_t d = now - p->wake_tsc;
            wake_count++;
            wake_tsc_total += d;
            if (d > wake_tsc_max)
                wake_tsc_max = d;
        }
        p->wake_tsc = 0;
    }
    p->wake_boost = 0;
}

void proc_wake_stats(uint64_t *count, uint64_t *avg_cycles,
                     uint64_t *max_cycles)
{
    if (count != NULL)
        *count = wake_count;
    if (avg_cycles != NULL)
        *avg_cycles = wake_count ? wake_tsc_total / wake_count : 0;
    if (max_cycles != NULL)
        *max_cycles = wake_tsc_max;
}
/* One private 16 KiB kernel stack per table slot. The CPU loads a task's stack
 * top from TSS.RSP0 on every ring 3 -> ring 0 transition, so two tasks never
 * share a kernel stack, and the bottom 64 bytes hold a canary checked on every
 * syscall and timer tick. */
static uint8_t kstacks[PROC_MAX][PROC_KSTACK_SIZE] __attribute__((aligned(4096)));
#define VRUN_SCALE 1024ULL
static int next_pid = 1;
/* Exported for the assembly SYS_GETPID short path (stubs.asm): the pid of the
 * task whose context is live, 0 when the scheduler is idle. Kept in step with
 * every assignment to `current` below. */
volatile uint64_t wc_current_pid;
/* Parent pid of the running task, exported for the asm SYS_GETPPID short path
 * (v0.1.801). Refreshed whenever `current` changes; adoption changes a child's
 * parent while the child is not running, so the next schedule picks it up. */
volatile uint64_t wc_current_ppid;
/* Identite du processus courant, exportee pour les chemins courts asm
 * SYS_GETUID/SYS_GETGID/SYS_RUID (0.1.856). Rafraichie a chaque changement
 * de tache, apres exec et apres setuid/setgid. */
volatile uint64_t wc_current_uid;
volatile uint64_t wc_current_gid;
volatile uint64_t wc_current_ruid;
void proc_publish_ids(void)
{
    wc_current_uid = current >= 0 ? (uint64_t)table[current].uid : 0;
    wc_current_gid = current >= 0 ? (uint64_t)table[current].gid : 0;
    wc_current_ruid = current >= 0 ? (uint64_t)table[current].ruid : 0;
}
static unsigned starve_reports;
static inline void proc_publish_current(void)
{
    if (current >= 0) {
        struct proc *p = &table[current];
        wc_current_pid = (uint64_t)p->pid;
        wc_current_ppid = (uint64_t)p->parent;
        wc_current_uid = (uint64_t)p->uid;
        wc_current_gid = (uint64_t)p->gid;
        wc_current_ruid = (uint64_t)p->ruid;
    } else {
        wc_current_pid = 0;
        wc_current_ppid = 0;
        wc_current_uid = 0;
        wc_current_gid = 0;
        wc_current_ruid = 0;
    }
}
static int sched_rr[SMP_MAX_CPUS]; /* round-robin cursor per core */
static int sched_active_cpu[SMP_MAX_CPUS]; /* visit active per core */
#define rr (sched_rr[sched_cpu()])
#define sched_active (sched_active_cpu[sched_cpu()])
static int shell_pid;       /* the shell's own slot, 0 until it is claimed */

/* A dead process is not a window's owner, but a window outlives the process it
 * was born for (see shell.c). So the exit code has to be findable *after* the
 * slot that held it is reaped — and reaping zeroes the slot's exit_code before a
 * window could ever ask. This small append-only log is the answer: the moment a
 * slot becomes EXITED, whatever its reason (an exit() or a kill that named it),
 * its (pid, code) pair is recorded here, keyed by a pid that is never reused. A
 * window's pump then reads the code by that unique pid long after the slot is
 * free. 16 entries is generous for a session; on overflow it wraps, and a window
 * looks its code up on the frame the process dies, when the entry is certainly
 * still in view. */
struct exit_record { int pid; int code; };
#define EXIT_LOG_MAX 16
static struct exit_record exit_log[EXIT_LOG_MAX];
static unsigned exit_log_n;

static void record_exit(int pid, int code)
{
    unsigned i = exit_log_n % EXIT_LOG_MAX;
    exit_log[i].pid = pid;
    exit_log[i].code = code;
    exit_log_n++;
}

/* The parent for a process created *outside* the scheduler. proc_create() is
 * called from kernel code when the shell starts a program, and "who is the
 * running process" has no answer there — so the launch path names the parent
 * explicitly instead of leaving it 0. It is set for the one create call and
 * cleared right after: the boot demos keep their parentless, kernel-started
 * meaning, and only what the shell launches gets a real owner. */
static int adopt_pid;

/* The idle-driven scheduler. proc_run_all() owns the exit anchor for the boot
 * demos, which run to completion before the idle loop ever touches ring 3; a
 * visit is a different, shorter stay that must give the CPU back so the
 * compositor can paint. sched_idle_driven marks "we are inside a visit," and the
 * two switch points (sched_switch and the tick's preempt) read it to decide
 * whether to resume another process or unwind to the visit's anchor instead.
 * visit_slices counts how many times this visit has handed off the CPU; once it
 * reaches WC_VISIT_SLICES the process is left exactly where it stands (READY,
 * still alive, memory intact) and control returns to the idle loop, so a busy
 * process cannot starve input or a repaint. A few slices keeps a short program
 * finishing inside one visit — where it behaves just like the synchronous path —
 * while guaranteeing the screen turns over for anything longer. */
static int sched_idle_cpu[SMP_MAX_CPUS];
static volatile int sched_boot_serial = 1;
static int sched_slices[SMP_MAX_CPUS];
#define sched_idle_driven (sched_idle_cpu[sched_cpu()])
#define visit_slices (sched_slices[sched_cpu()])
#define WC_VISIT_SLICES 6

/* Defined with the async block below, but used by the switch and the tick's
 * preempt, so it is forward-declared here. */
static void sched_unwind_to_idle(int free_idx);
static void sched_switch(struct syscall_frame *f, int mode, int code);

/* --- helpers ---------------------------------------------------------- */

/* An exit code of -9 is the whole point of a reap line, so the code prints
 * through serial's signed writer rather than through a local copy of it: the
 * shell reports the same number to the screen, and two printers of one claim
 * are two chances to disagree about how a process died. */

static void name_copy(char *dst, const char *src)
{
    unsigned i = 0;
    for (; i + 1 < PROC_NAME_MAX && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

/* --- per-process environment (Unix layer) ----------------------------- */

static void small_copy(char *dst, unsigned cap, const char *src)
{
    unsigned i = 0;
    if (cap == 0)
        return;
    if (src != NULL)
        for (; i + 1 < cap && src[i]; i++)
            dst[i] = src[i];
    dst[i] = '\0';
}

static int env_find(struct proc *p, const char *name)
{
    for (int i = 0; i < PROC_ENV_MAX; i++) {
        if (!p->env[i].used)
            continue;
        if (strncmp(p->env[i].name, name, PROC_ENV_NAME) == 0 &&
            p->env[i].name[PROC_ENV_NAME - 1] == '\0')
            return i;
        if (strcmp(p->env[i].name, name) == 0)
            return i;
    }
    return -1;
}

static int env_set_in(struct proc *p, const char *name, const char *value)
{
    if (name == NULL || name[0] == '\0' || strlen(name) >= PROC_ENV_NAME)
        return WC_EINVAL;
    for (const char *s = name; *s; s++)
        if (*s == '=')
            return WC_EINVAL;
    int idx = env_find(p, name);
    if (idx < 0) {
        if (value == NULL)
            return 0;
        for (int i = 0; i < PROC_ENV_MAX; i++) {
            if (!p->env[i].used) { idx = i; break; }
        }
        if (idx < 0)
            return WC_ENOSPC;
        p->env[idx].used = 1;
    }
    if (value == NULL) {
        p->env[idx].used = 0;
        p->env[idx].name[0] = '\0';
        p->env[idx].value[0] = '\0';
        return 0;
    }
    small_copy(p->env[idx].name, PROC_ENV_NAME, name);
    small_copy(p->env[idx].value, PROC_ENV_VALUE, value);
    return 0;
}

static void env_default(struct proc *p)
{
    memset(p->env, 0, sizeof p->env);
    env_set_in(p, "PATH", "/bin:/sbin:/usr/bin:/usr/sbin");
    env_set_in(p, "HOME", "/home/user");
    env_set_in(p, "USER", "user");
    env_set_in(p, "LOGNAME", "user");
    env_set_in(p, "SHELL", "/bin/sh");
    env_set_in(p, "TERM", "windclone");
}

/* One executable page shared by every address space holds the three
 * instructions a user handler returns through: mov rax, SYS_SIGRETURN;
 * int 0x80; jmp $.  Keeping it in the kernel avoids asking every program to
 * link a restorer of its own. */
static uint64_t sig_tramp_phys;
static void proc_sig_tramp_map(struct proc *p)
{
    if (p == NULL)
        return;
    if (sig_tramp_phys == 0) {
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            return;
        uint8_t *kp = (uint8_t *)(uintptr_t)pmm_phys_to_virt(phys);
        static const uint8_t code[] = {
            0x48, 0xc7, 0xc0, 0x60, 0x00, 0x00, 0x00, /* mov rax, 0x60 */
            0xcd, 0x80,                               /* int 0x80      */
            0xeb, 0xfe                                /* jmp $         */
        };
        memset(kp, 0, 0x1000);
        for (unsigned i = 0; i < sizeof code; i++)
            kp[i] = code[i];
        sig_tramp_phys = phys;
    }
    paging_map_page(PROC_SIGTRAMP_ADDR, sig_tramp_phys, PTE_USER);
}

/* Write `len` bytes of a kernel buffer into the process's page tables at `va`,
 * walking page by page through the higher-half map. Used to lay the command
 * line on a stack that is not reachable through the live CR3 (the process's own
 * table is current for mapping, but we still run on the boot CR3). */
static int proc_poke(uint64_t va, const void *src, uint64_t len)
{
    const uint8_t *s = src;
    while (len) {
        uint64_t page = va & ~0xFFFULL;
        uint64_t off  = va & 0xFFFULL;
        uint64_t n    = 4096 - off;
        if (n > len)
            n = len;
        uint64_t phys = paging_translate(page);
        if (phys == 0)
            return -1;                    /* a stack page we did not map */
        memcpy((uint8_t *)pmm_phys_to_virt(phys) + off, s, (size_t)n);
        s += n;
        va += n;
        len -= n;
    }
    return 0;
}

/* Map the user stack into the process's table (recording every frame so exit
 * can reclaim it) and lay argc/argv on it exactly the way usermode.c does, so
 * the ELF contract in wcabi.h is identical for a scheduler-started program. */
static int proc_setup_stack(struct proc *p, int argc,
                            const char *const *argv,
                            const struct elf_report *rep,
                            uint64_t *auxv_out, uint64_t *rsp_out)
{
    /* The user TLS anchor page below the stack (see usermode.h): zeroed and
     * owned by this process, freed with the rest of p->pages on exit. */
    uint64_t tls_phys = paging_translate(USER_TLS_ADDR);
    if (tls_phys == 0) {
        if (p->npages >= PROC_MEM_LIMIT_PAGES ||
            !proc_mem_within_limit(p, 2)) {
            serial_write("proc: per-process memory limit reached building the stack\n");
            return -1;
        }
        tls_phys = pmm_alloc_frame();
        if (tls_phys == 0) {
            serial_write("proc: out of frames while building the stack\n");
            return -1;
        }
        memset((void *)(uintptr_t)pmm_phys_to_virt(tls_phys), 0, 4096);
        if (paging_map_page(USER_TLS_ADDR, tls_phys,
                            PTE_WRITE | PTE_USER | PTE_NX) != 0) {
            pmm_free_frame(tls_phys);
            return -1;
        }
        p->pages[p->npages].va = USER_TLS_ADDR;
        p->pages[p->npages].phys = tls_phys;
        p->pages[p->npages].writable = 1;
        p->pages[p->npages].shared = 0;
        p->pages[p->npages].cow = 0;
        p->pages[p->npages].exec = 0;
        p->npages++;
    }

    p->cmdline_len = 0;
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (a == NULL)
            break;
        unsigned l = (unsigned)strlen(a);
        if (p->cmdline_len + (int)l + 1 > PROC_CMDLINE_MAX)
            break;
        memcpy(p->cmdline + p->cmdline_len, a, l);
        p->cmdline_len += (int)l;
        p->cmdline[p->cmdline_len++] = '\0';
    }

    static uint64_t envptrs_cpu[SMP_MAX_CPUS][PROC_ENV_MAX];
    static char envtmp_cpu[SMP_MAX_CPUS][PROC_ENV_MAX][PROC_ENV_NAME + PROC_ENV_VALUE + 2];
    int ecpu = sched_cpu();
    uint64_t *envptrs = envptrs_cpu[ecpu];
    char (*envtmp)[PROC_ENV_NAME + PROC_ENV_VALUE + 2] = envtmp_cpu[ecpu];
    int envc = 0;
    for (int i = 0; i < PROC_ENV_MAX; i++) {
        if (!p->env[i].used || p->env[i].name[0] == '\0')
            continue;
        unsigned k = 0;
        const char *s = p->env[i].name;
        while (*s && k + 1 < sizeof envtmp[0]) envtmp[envc][k++] = *s++;
        if (k + 1 < sizeof envtmp[0]) envtmp[envc][k++] = '=';
        s = p->env[i].value;
        while (*s && k + 1 < sizeof envtmp[0]) envtmp[envc][k++] = *s++;
        envtmp[envc][k] = '\0';
        envc++;
    }
    uint64_t pages = USER_STACK_SIZE / 4096;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t va = USER_STACK_TOP - (i + 1) * 4096;
        if (p->npages >= PROC_MEM_LIMIT_PAGES ||
            !proc_mem_within_limit(p, 2)) {
            serial_write("proc: per-process memory limit reached building the stack\n");
            return -1;
        }
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0) {
            serial_write("proc: out of frames while building the stack\n");
            return -1;
        }
        /* A fresh frame can hold a dead task's leftovers; zero every stack
         * page before a single argument byte is written. */
        memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 4096);
        if (paging_map_page(va, phys, PTE_WRITE | PTE_USER | PTE_NX) != 0) {
            pmm_free_frame(phys);
            return -1;
        }
        p->pages[p->npages].va = va;
        p->pages[p->npages].phys = phys;
        p->pages[p->npages].writable = 1;
        p->pages[p->npages].shared = 0;
        p->pages[p->npages].cow = 0;
        p->pages[p->npages].exec = 0;
        p->npages++;
    }

    /* Same psABI shape as usermode.c build_stack(): strings top-down, then the
     * argc / argv[] / envp[] / auxv word table, 16-byte aligned for entry. */
    uint64_t auxv[12];
    int na = 0;
    auxv[na++] = 6; auxv[na++] = 4096;
    if (rep != NULL && rep->interp_base != 0) {
        auxv[na++] = 7; auxv[na++] = rep->interp_base;
    }
    if (rep != NULL && rep->phdr != 0) {
        auxv[na++] = 3; auxv[na++] = rep->phdr;
    }
    auxv[na++] = 9;
    auxv[na++] = rep != NULL ? rep->main_entry : 0;
    auxv[na++] = 0; auxv[na++] = 0;

    uint64_t ptrs[USER_ARG_MAX];
    uint64_t words = 1 + (uint64_t)argc + 1 + (uint64_t)envc + 1 + (uint64_t)na;
    uint64_t floor = USER_STACK_BOTTOM + 16;
    uint64_t sp = USER_STACK_TOP - 16;

    for (int i = argc - 1; i >= 0; i--) {
        uint64_t l = strlen(argv[i]) + 1;
        if (l > USER_ARGV_BYTES || sp - l < floor + words * 8)
            return -1;
        sp -= l;
        if (proc_poke(sp, argv[i], l) != 0)
            return -1;
        ptrs[i] = sp;
    }
    for (int i = envc - 1; i >= 0; i--) {
        uint64_t l = strlen(envtmp[i]) + 1;
        if (sp - l < floor + words * 8)
            return -1;
        sp -= l;
        if (proc_poke(sp, envtmp[i], l) != 0)
            return -1;
        envptrs[i] = sp;
    }

    sp &= ~7ULL;
    if (sp < floor + words * 8)
        return -1;
    sp -= words * 8;
    sp &= ~0xFULL;
    /* A C function follows the SysV ABI expecting RSP % 16 == 8 at its
     * entry (as after a call pushed the return address). The old kernel
     * handed RSP % 16 == 0; harmless without SSE, but Duktape's movaps on
     * the stack faults #GP when a caller is off by 8. */
    sp -= 8;
    if (sp < floor)
        return -1;

    uint64_t table_words[USER_ARG_MAX + PROC_ENV_MAX + 24];
    uint64_t w = 0;
    table_words[w++] = (uint64_t)argc;
    for (int i = 0; i < argc; i++)
        table_words[w++] = ptrs[i];
    table_words[w++] = 0;   /* argv[argc] */
    for (int i = 0; i < envc; i++)
        table_words[w++] = envptrs[i];
    table_words[w++] = 0;   /* envp[envc] */
    uint64_t auxv_va = sp + w * 8;
    for (int i = 0; i < na; i++)
        table_words[w++] = auxv[i];
    if (proc_poke(sp, table_words, w * 8) != 0)
        return -1;

    if (auxv_out != NULL)
        *auxv_out = auxv_va;
    *rsp_out = sp;
    return 0;
}

/* Reclaim a dead process's memory. Leaf frames first (image + stack), then the
 * private page-tree nodes. Never call this while the freed table is loaded in
 * CR3 — every caller switches away first. */
static void proc_free_mem(struct proc *p)
{
    for (unsigned i = 0; i < p->npages; i++) {
        if (p->pages[i].phys == 0)
            continue;
        if (p->pages[i].cow)
            proc_cow_release(p->pages[i].phys);
        else
            unix_mmap_release_frame(p->pages[i].phys, p->pages[i].shared);
    }
    p->npages = 0;
    paging_free_table_frames(p->tables, p->ntables);
    p->ntables = 0;
    p->cr3 = 0;
    p->p4_virt = 0;
}

static void proc_free_space(struct proc *p)
{
    /* Un slot recycle ne doit jamais etre pris pour le proprietaire de
     * l'etat FPU encore vivant dans le CPU. */
    if (p >= &table[0] && p < &table[PROC_MAX])
        fpu_forget_slot((int)(p - table));
    /* Per-process descriptors, environment and cwd go with the process. */
    if (p->pid > 0)
        elf_dl_reset(p->pid);
    proc_mmap_cleanup(p);
    if (p->pid > 0)
        unix_fcntl_release_pid(p->pid);
    int vfs_closed = 0;
    int sock_slots[WC_SOCK_MAX];
    int n_sock_slots = 0;
    for (int i = 0; i < PROC_FD_MAX; i++) {
        if (p->fds[i].kind == PFD_VFS)
            vfs_closed++;
        else if (p->fds[i].kind == PFD_SOCK) {
            /* 0.1.953 : compter les sockets reellement liberes par la sortie
             * du processus (un dup du meme slot ne compte qu'une fois). */
            int sfd = p->fds[i].arg;
            int seen = 0;
            for (int j = 0; j < n_sock_slots; j++)
                if (sock_slots[j] == sfd) { seen = 1; break; }
            if (!seen && n_sock_slots < WC_SOCK_MAX)
                sock_slots[n_sock_slots++] = sfd;
        }
    }
    fds_release_all(p->fds);
    if (p->pid > 0) {
        if (vfs_closed > 0) {
            serial_write("vfs: released ");
            serial_write_dec((uint64_t)vfs_closed);
            serial_write(" fd(s) for pid ");
            serial_write_dec((uint64_t)p->pid);
            serial_write("\n");
        }
        /* Les sockets utilisateur (UDP et TCP) du processus sortant sont
         * fermés ici : sans cela, un programme qui échoue sans close() laisse
         * la table WC_SOCK_MAX pleine et les handles TCP occupés pour toujours. */
        int socks_freed = 0;
        for (int j = 0; j < n_sock_slots; j++)
            if (!wc_socket_alive(sock_slots[j]))
                socks_freed++;
        socks_freed += sockets_release_pid(p->pid);
        if (socks_freed > 0) {
            serial_write("sockets: released ");
            serial_write_dec((uint64_t)socks_freed);
            serial_write(" for pid ");
            serial_write_dec((uint64_t)p->pid);
            serial_write("\n");
        }
        net_udp_release_pid(p->pid);
    }
    proc_free_mem(p);
    memset(p->env, 0, sizeof p->env);
    p->cwd[0] = '\0';
    p->sleep_until = 0;
    p->wake_tsc = 0;
    p->wake_boost = 0;
    p->pipe_armed = 0;
    p->pipe_id = -1;
    p->pipe_wait = 0;
    p->blocked_on = BLOCK_NONE;
    p->net_armed = 0;
    p->net_wait_kind = 0;
    p->net_fd = -1;
    p->net_buf = 0;
    p->net_len = 0;
    p->net_done = 0;
    p->net_deadline = 0;
    p->wait_pid = 0;
    p->sig_pending = 0;
    p->sig_depth = 0;
    p->sig_wait_mode = 0;
    p->sig_wait_set = 0;
    p->sig_wait_out = 0;
    p->sig_interrupt = 0;
    p->poll_armed = 0;
    p->poll_n = 0;
    p->poll_deadline = 0;
    p->fcntl_armed = 0;
}

/* Is [addr, addr+len) a buffer the *running* process can write — mapped in
 * the table we are switched into, user-accessible, writable? The short sibling
 * of syscall.c's user_ptr_ok(): proc.c needs it for the four bytes wait() asks
 * the kernel to fill in, and the walk must consult p4 (the working table), not
 * trust that a user address is reachable just because the caller is ring 3. */
static int user_write_ok(uint64_t addr, uint64_t len)
{
    if (!user_range_ok(addr, len))
        return 0;
    for (uint64_t page = addr & ~0xFFFULL; page < addr + len; page += 0x1000) {
        uint64_t flags = paging_flags(page);
        if (!(flags & PTE_PRESENT) || !(flags & PTE_USER))
            return 0;
        if (flags & PTE_COW) {
            if (!proc_cow_break_addr(page))
                return 0;
            flags = paging_flags(page);
        }
        if (!(flags & PTE_WRITE))
            return 0;
    }
    return 1;
}

static uint64_t kstack_magic(int slot)
{
    return 0x57C1C0DE5A5A0000ULL ^ ((uint64_t)(slot + 1) * 0x9E3779B97F4A7C15ULL);
}

/* Bind a slot to its private kernel stack and re-arm the guard canary. */
static void kstack_bind(struct proc *p, int slot)
{
    p->kstack_base = (uint64_t)(uintptr_t)kstacks[slot];
    p->kstack_top  = p->kstack_base + PROC_KSTACK_SIZE;
    p->kstack_peak = 0;
    p->kstack_overflow = 0;
    uint64_t magic = kstack_magic(slot);
    for (int i = 0; i < PROC_KSTACK_GUARD / 8; i++)
        ((uint64_t *)(uintptr_t)p->kstack_base)[i] = magic;
}

static int proc_prio_clamp(int priority)
{
    if (priority < PROC_PRIO_MIN) return PROC_PRIO_MIN;
    if (priority > PROC_PRIO_MAX) return PROC_PRIO_MAX;
    return priority;
}

/* Scheduling policy lives in Rust (src/kernel/rust/wc_sched.rs) behind sched.c. These
 * two thin entry points keep the existing proc.c call sites readable. */
static uint64_t proc_weight(int priority)
{
    return sched_weight(priority);
}

static int proc_prio_level(int priority)
{
    return sched_level(priority);
}

static int proc_quantum_ticks(int priority)
{
    return sched_quantum(priority);
}

/* Lowest virtual runtime among runnable tasks, or 0 when none is runnable. A
 * task that wakes up starts at this value instead of carrying old credit.
 * The scan itself is wc_sched's min_vtime(); proc.c only supplies the view. */
static uint64_t proc_min_vtime(void)
{
    uint8_t runnable[PROC_MAX];
    uint64_t vt[PROC_MAX];
    for (int i = 0; i < PROC_MAX; i++) {
        runnable[i] = (table[i].state == PROC_READY ||
                       table[i].state == PROC_RUNNING) ? 1 : 0;
        vt[i] = table[i].vruntime;
    }
    return sched_min_vtime(runnable, vt, PROC_MAX);
}

/* The next process to run: weighted fair scheduling (smallest virtual runtime
 * wins, ties broken by the round-robin cursor), so a low priority number is
 * stronger but can never starve the others. -1 when nothing is READY. The
 * choice is wc_sched's pick_ready(); proc.c only supplies the READY view. */
static int pick_from_mask(uint32_t mask, int from)
{
    if (mask == 0)
        return -1;
    if ((mask & (mask - 1)) == 0)
        return __builtin_ctz(mask);
    /* 0.1.883 : jusqu'a 8 taches pretes, un balayage dans l'ordre du curseur
     * RR (vruntime minimal, egalite au premier vu) evite de construire un
     * arbre rouge-noir a chaque commutation. Meme choix que wc_sched. */
    if (__builtin_popcount(mask) <= 8) {
        int start = ((from % PROC_MAX) + PROC_MAX) % PROC_MAX;
        int best = -1;
        uint64_t best_v = 0;
        /* Ne visiter que les bits du masque (<= 8) au lieu de balayer les
         * 16 emplacements a chaque commutation. Le masque est tourne autour
         * du curseur RR : ctz les rend dans l'ordre exact du curseur, donc
         * l'egalite garde le premier vu sans comparateur supplementaire. */
        uint32_t m = (mask >> start) | (mask << (PROC_MAX - start));
        m &= (1u << PROC_MAX) - 1;
        while (m != 0) {
            int off = __builtin_ctz(m);
            m &= m - 1;
            int i = start + off;
            if (i >= PROC_MAX)
                i -= PROC_MAX;
            uint64_t v = table[i].vruntime;
            if (best < 0 || v < best_v) {
                best = i;
                best_v = v;
            }
        }
        return best;
    }
    /* File des taches PRETES dans un arbre rouge-noir, cle (vruntime, ordre
     * de scan depuis le curseur) : le minimum est la tache elue. Meme ordre
     * et meme egalite que la politique wc_sched, mais l'arbre remplace le
     * balayage lineaire. */
    struct runqueue rq;
    struct rq_node nodes[PROC_MAX];
    rq_init(&rq);
    int start = ((from % PROC_MAX) + PROC_MAX) % PROC_MAX;
    int n = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (!(mask & (1u << i)))
            continue;
        uint64_t tie = (uint64_t)((i - start + PROC_MAX) % PROC_MAX);
        rq_insert(&rq, &nodes[n++], i, table[i].vruntime, tie);
    }
    struct rq_node *m = rq_min(&rq);
    return m != NULL ? m->pid : -1;
}

static int pick_ready_excluding(int from, int exclude)
{
    int cpu = sched_cpu();
    uint64_t irqf;
    spin_lock_irqsave(&ready_lock, &irqf);
    uint32_t mask = cpu_ready_mask[cpu];
    if (exclude >= 0 && exclude < PROC_MAX)
        mask &= ~(1u << exclude);
    int best = pick_from_mask(mask, from);
    if (best < 0) {
        /* Vol de travail: un autre coeur a plus d'un processus PRET. On en
         * prend un, en conservant vruntime et cpu_ticks dans la table. */
        for (int other = 0; other < SMP_MAX_CPUS; other++) {
            if (other == cpu || cpu_ready_count[other] <= 1)
                continue;
            uint32_t om = cpu_ready_mask[other];
            if (om == 0)
                continue;
            int n = pick_from_mask(om, sched_rr[other]);
            if (n >= 0) {
                cpu_ready_mask[other] &= ~(1u << n);
                cpu_ready_count[other]--;
                table[n].cpu = cpu;
                cpu_ready_mask[cpu] |= (1u << n);
                cpu_ready_count[cpu]++;
                best = n;
                break;
            }
        }
    }
    spin_unlock_irqrestore(&ready_lock, irqf);
    return best;
}

static int pick_ready(int from)
{
    return pick_ready_excluding(from, -1);
}

/* 0.1.953 : premiere tache PRETE qui vient d'etre reveillee (wake_boost).
 * Le budget de visite ne doit pas renvoyer la tache au repos avant de l'avoir
 * servie, sinon la latence de reveil inclut toute la peinture du bureau. */
static int pick_wake_boost_excluding(int from, int exclude)
{
    int cpu = sched_cpu();
    if (cpu < 0 || cpu >= SMP_MAX_CPUS)
        return -1;
    uint64_t irqf;
    spin_lock_irqsave(&ready_lock, &irqf);
    uint32_t mask = cpu_ready_mask[cpu];
    if (exclude >= 0 && exclude < PROC_MAX)
        mask &= ~(1u << exclude);
    uint32_t bm = 0;
    for (int i = 0; i < PROC_MAX; i++)
        if ((mask & (1u << i)) && table[i].state == PROC_READY && table[i].wake_boost)
            bm |= 1u << i;
    int best = pick_from_mask(bm, from);
    spin_unlock_irqrestore(&ready_lock, irqf);
    return best;
}

int proc_any_ready(void)
{
    int any = 0;
    uint64_t irqf;
    spin_lock_irqsave(&ready_lock, &irqf);
    for (int c = 0; c < SMP_MAX_CPUS; c++)
        if (cpu_ready_count[c] > 0) {
            any = 1;
            break;
        }
    spin_unlock_irqrestore(&ready_lock, irqf);
    return any;
}

int proc_cpu_has_ready(int cpu)
{
    if (cpu < 0 || cpu >= SMP_MAX_CPUS)
        return 0;
    return __atomic_load_n(&cpu_ready_count[cpu], __ATOMIC_RELAXED) > 0;
}

int proc_tick_account_cpu(void)
{
    return current >= 0;
}

/* Check the running task's kernel stack high-water mark and canary. Called at
 * syscall entry and on the timer tick. Returns 1 once the guard is smashed (and
 * writes the overflow report once); the caller kills the task with SIGSEGV. */
int proc_kstack_check_current(struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return 0;
    if (f != NULL && (f->cs & 3) != 3)
        return 0;
    struct proc *p = &table[current];
    if (p->kstack_base == 0 || p->state == PROC_KERNEL)
        return 0;

    uint64_t rsp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(rsp));
    int bad = 0;
    if (rsp < p->kstack_base + PROC_KSTACK_GUARD || rsp > p->kstack_top) {
        bad = 1;
        if (p->kstack_peak < PROC_KSTACK_SIZE - PROC_KSTACK_GUARD)
            p->kstack_peak = PROC_KSTACK_SIZE - PROC_KSTACK_GUARD;
    } else {
        uint64_t used = p->kstack_top - rsp;
        if (used > p->kstack_peak)
            p->kstack_peak = used > PROC_KSTACK_SIZE ? PROC_KSTACK_SIZE : (uint32_t)used;
    }
    uint64_t magic = kstack_magic(current);
    for (int i = 0; i < PROC_KSTACK_GUARD / 8; i++) {
        if (((const uint64_t *)(uintptr_t)p->kstack_base)[i] != magic) {
            bad = 1;
            break;
        }
    }
    if (!bad)
        return 0;

    if (!p->kstack_overflow) {
        p->kstack_overflow = 1;
        serial_write("proc: STACK OVERFLOW pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" (");
        serial_write(p->name);
        serial_write(") kernel stack guard corrupted peak ");
        serial_write_dec((uint64_t)p->kstack_peak);
        serial_write(" / ");
        serial_write_dec((uint64_t)PROC_KSTACK_SIZE);
        serial_write(" bytes\n");
        kerror("STACK OVERFLOW pid %d (%s) kernel stack guard corrupted peak %u/%u",
               p->pid, p->name, (unsigned)p->kstack_peak,
               (unsigned)PROC_KSTACK_SIZE);
        serial_write("proc: stack overflow detected - task killed, machine keeps running\n");
    }
    return 1;
}

int proc_kstack_corrupt(int pid)
{
    if (pid <= 0 || pid == proc_shell_pid())
        return -1;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE || p->pid != pid || p->state == PROC_KERNEL)
            continue;
        if (p->kstack_base == 0)
            return -1;
        uint64_t *guard = (uint64_t *)(uintptr_t)p->kstack_base;
        guard[0] ^= 0xFFFFFFFFFFFFFFFFULL;
        serial_write("proc: injected kernel stack guard corruption pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" (");
        serial_write(p->name);
        serial_write(")\n");
        return 0;
    }
    return -1;
}

/* --- creation --------------------------------------------------------- */

/* Default Unix identity for a fresh process: the session account "user" is
 * the normal account (uid/gid 1000); root, the boot context and any other
 * session stay uid 0. fork() inherits the parent instead. Also used by the
 * VFS for kernel-context work (shell redirection, desktop apps), which has no
 * current process but still belongs to the signed-in user. */
void proc_session_ids(uint32_t *uid, uint32_t *gid)
{
    const char *u = tmpfs_current_user();
    int normal = u != NULL && u[0] != '\0' && strcmp(u, "root") != 0;
    *uid = normal ? 1000u : 0u;
    *gid = normal ? 1000u : 0u;
}

int proc_create(const char *path, int argc, const char *const *argv,
                int priority)
{
    const char *self[1];
    if (argv == NULL || argc <= 0) {
        self[0] = path;
        argv = self;
        argc = 1;
    }
    if (argc > USER_ARG_MAX) {
        serial_write("proc: too many arguments\n");
        return -1;
    }

    struct proc *p = NULL;
    int slot = -1;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state == PROC_FREE) { p = &table[i]; slot = i; break; }
    if (p == NULL || slot < 0) {
        serial_write("proc: no free process slot\n");
        return -1;
    }

    int64_t fd = vfs_open(path);
    if (fd < 0) {
        serial_write("proc: cannot open ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }

    memset(p, 0, sizeof *p);
    /* A program spawned by another ring-3 process inherits its credentials,
     * working directory, environment, umask and open descriptors, as POSIX
     * spawn/fork+exec does.  Boot-created and shell-launched programs still
     * get the session identity and the console descriptors. */
    struct proc *spawner = proc_current_proc();
    if (spawner != NULL) {
        fds_clone(p->fds, spawner->fds);
        memcpy(p->env, spawner->env, sizeof p->env);
        memcpy(p->cwd, spawner->cwd, sizeof p->cwd);
        p->cwd[sizeof p->cwd - 1] = '\0';
        p->umask = spawner->umask;
        p->uid = spawner->uid;
        p->gid = spawner->gid;
        p->ruid = spawner->ruid;
        p->mem_limit = spawner->mem_limit;
    } else {
        fds_init(p->fds);
        env_default(p);
        p->cwd[0] = '/'; p->cwd[1] = '\0';
        p->umask = 0022u;
        proc_session_ids(&p->uid, &p->gid);
        p->ruid = p->uid;
    }
    p->mmap_next = PROC_MMAP_BASE;
    p->pipe_id = -1;
    p->npages = 0;
    p->ntables = 0;
    PROC_SET_STATE(p, PROC_FREE);

    uint64_t *old_working = paging_get_working();
    paging_set_table_sink(p->tables, &p->ntables, PROC_TABLES_MAX);

    uint64_t cr3 = paging_clone_address_space();
    if (cr3 == 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_set_working(old_working);
        paging_free_table_frames(p->tables, p->ntables);
        p->ntables = 0;
        vfs_close((int)fd);
        fds_release_all(p->fds);
        serial_write("proc: out of frames building an address space for ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    p->cr3 = cr3;
    p->p4_virt = (uint64_t)(uintptr_t)pmm_phys_to_virt(cr3);
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    proc_sig_tramp_map(p);

    struct elf_report rep;
    uint64_t rsp = 0, auxv = 0;
    int rc = -1;
    unsigned cap = proc_image_cap(p);
    if (cap > 0 &&
        elf_load_pages((int)fd, &rep, p->pages, cap, &p->npages) == 0 &&
        proc_setup_stack(p, argc, argv, &rep, &auxv, &rsp) == 0) {
        rc = 0;
    }

    vfs_close((int)fd);
    paging_set_table_sink(NULL, NULL, 0);
    paging_set_working(old_working);

    if (rc != 0) {
        /* A partial build owns nothing yet worth keeping: give back every frame
         * the failed load allocated and free the slot. */
        uint64_t lim_kb = p->mem_limit ? p->mem_limit / 1024ULL
                                       : (uint64_t)PROC_MEM_LIMIT_PAGES * 4ULL;
        proc_free_space(p);
        serial_write("proc: ");
        serial_write(path);
        serial_write(" exceeds the per-process memory limit (");
        serial_write_dec(lim_kb);
        serial_write(" KiB) or is not a valid ELF\n");
        serial_write("proc: failed to build ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }

    /* The synthetic birth context: an iretq frame whose rip/rsp land _start on
     * its entry, with argc/argv in rdi/rsi as wcabi.h promises. Resuming a
     * process that has already yielded overwrites this with its real frame. */
    memset(&p->ctx, 0, sizeof p->ctx);
    p->ctx.rip = rep.entry;
    p->ctx.user_rsp = rsp;
    p->ctx.rflags = PROC_USER_FLAGS;
    p->ctx.cs = PROC_USER_CS;
    p->ctx.user_ss = PROC_USER_SS;
    p->ctx.vector = 0x80;
    p->ctx.rdi = (uint64_t)argc;
    p->ctx.rsi = rsp + 8;
    p->ctx.rdx = auxv;
    p->fx_valid = 0;

    /* The reaper link: a process spawned while the scheduler runs belongs to
     * the process that spawned it, so its zombie waits for *that* parent's
     * wait() and nobody else's. A program the *shell* starts has no running
     * parent — the shell is kernel code — so the launch path names one through
     * adopt_pid, and its children become the shell's. Boot-created demo
     * processes have neither (current < 0, no adopt) and stay parentless. */
    if (sched_active && current >= 0)
        p->parent = table[current].pid;
    else
        p->parent = adopt_pid;
    p->wait_out = 0;
    p->wake_code = 0;
    p->wake_pending = 0;
    /* The keyboard half of the slot, born empty. A recycled slot must not carry
     * a dead process's user pointer into a new one's read(0): the address would
     * belong to a different address space and the write would land somewhere the
     * reader never pointed. */
    p->blocked_on = BLOCK_NONE;
    p->net_armed = 0;
    p->net_wait_kind = 0;
    p->net_fd = -1;
    p->net_buf = 0;
    p->net_len = 0;
    p->net_done = 0;
    p->net_deadline = 0;
    p->in_buf   = 0;
    p->in_len   = 0;
    p->in_ready = 0;
    p->in_reported = 0;

    kstack_bind(p, slot);
    p->priority = proc_prio_clamp(priority);
    p->slice_left = proc_quantum_ticks(p->priority);
    p->cpu_ticks = 0;
    p->exit_code = 0;
    p->pid = next_pid++;
    p->pgid = p->pid;
    /* Sample the runnable set BEFORE publishing the new task as READY. The
     * previous order included the slot itself with its stale (zero) vruntime,
     * so every newborn started at 0 and monopolised the CPU until it caught
     * up with the existing tasks — a long-running hog lost most of its share
     * right after a normal process was spawned. */
    p->cpu = sched_cpu();
    uint64_t born_vtime = proc_min_vtime();
    PROC_SET_STATE(p, PROC_READY);
    p->vruntime = born_vtime;
    name_copy(p->name, path);

    serial_write("proc: spawned ");
    serial_write(path);
    serial_write(" as pid ");
    serial_write_dec((uint64_t)p->pid);
    serial_write(", pages ");
    serial_write_dec(p->npages);
    serial_write(", entry ");
    serial_write_hex(rep.entry);
    serial_write(", prio ");
    serial_write_signed((int64_t)p->priority);
    serial_write(", level ");
    serial_write_dec((uint64_t)proc_prio_level(p->priority));
    serial_write(", quantum ");
    serial_write_dec((uint64_t)proc_quantum_ticks(p->priority));
    serial_write("t\n");
    return p->pid;
}

/* --- Unix process calls ------------------------------------------------ */

struct proc *proc_current_proc(void)
{
    return current >= 0 ? &table[current] : NULL;
}

const char *proc_current_name(void)
{
    if (current >= 0 && table[current].name[0] != '\0')
        return table[current].name;
    return "shell";
}

const char *proc_state_name(int state)
{
    switch (state) {
    case PROC_FREE:    return "free";
    case PROC_READY:   return "ready";
    case PROC_RUNNING: return "running";
    case PROC_EXITED:  return "zombie";
    case PROC_BLOCKED: return "blocked";
    case PROC_STOPPED: return "stopped";
    case PROC_KERNEL:  return "kernel";
    default:           return "unknown";
    }
}

int proc_current_state(void)
{
    return current >= 0 ? table[current].state : PROC_KERNEL;
}

const char *proc_getcwd(void)
{
    if (current >= 0 && table[current].cwd[0] != '\0')
        return table[current].cwd;
    return "/";
}

int proc_setcwd(const char *path)
{
    if (current < 0)
        return WC_ENOSYS;
    if (path == NULL || path[0] != '/')
        return WC_EINVAL;
    unsigned l = (unsigned)strlen(path);
    if (l >= PROC_CWD_MAX)
        return WC_ENAMETOOLONG;
    memcpy(table[current].cwd, path, l + 1);
    (void)env_set_in(&table[current], "PWD", path);
    return 0;
}

int proc_env_get(const char *name, char *out, int cap)
{
    if (current < 0)
        return WC_ENOSYS;
    if (name == NULL || out == NULL || cap <= 0)
        return WC_EINVAL;
    int idx = env_find(&table[current], name);
    if (idx < 0)
        return WC_ENOENT;
    unsigned l = (unsigned)strlen(table[current].env[idx].value);
    if ((int)l + 1 > cap)
        return WC_ERANGE;
    memcpy(out, table[current].env[idx].value, l + 1);
    return 0;
}

int proc_env_set(const char *name, const char *value)
{
    if (current < 0)
        return WC_ENOSYS;
    return env_set_in(&table[current], name, value);
}

int proc_env_at(int index, char *out, int cap)
{
    if (current < 0)
        return WC_ENOSYS;
    if (out == NULL || cap <= 0 || index < 0)
        return WC_EINVAL;
    int seen = 0;
    for (int i = 0; i < PROC_ENV_MAX; i++) {
        if (!table[current].env[i].used || table[current].env[i].name[0] == '\0')
            continue;
        if (seen++ != index)
            continue;
        unsigned k = 0;
        const char *s = table[current].env[i].name;
        while (*s) {
            if ((int)k + 2 > cap) return WC_ERANGE;
            out[k++] = *s++;
        }
        if ((int)k + 2 > cap) return WC_ERANGE;
        out[k++] = '=';
        s = table[current].env[i].value;
        while (*s) {
            if ((int)k + 2 > cap) return WC_ERANGE;
            out[k++] = *s++;
        }
        out[k] = '\0';
        return 0;
    }
    return WC_ENOENT;
}

int proc_env_at_pid(int pid, int index, char *out, int cap)
{
    if (pid <= 0 || out == NULL || cap <= 0 || index < 0)
        return WC_EINVAL;
    int slot = -1;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == pid) {
            slot = i;
            break;
        }
    if (slot < 0)
        return WC_ENOENT;
    int seen = 0;
    for (int i = 0; i < PROC_ENV_MAX; i++) {
        if (!table[slot].env[i].used || table[slot].env[i].name[0] == '\0')
            continue;
        if (seen++ != index)
            continue;
        unsigned k = 0;
        const char *s = table[slot].env[i].name;
        while (*s) {
            if ((int)k + 2 > cap) return WC_ERANGE;
            out[k++] = *s++;
        }
        if ((int)k + 2 > cap) return WC_ERANGE;
        out[k++] = '=';
        s = table[slot].env[i].value;
        while (*s) {
            if ((int)k + 2 > cap) return WC_ERANGE;
            out[k++] = *s++;
        }
        out[k] = '\0';
        return 0;
    }
    return WC_ENOENT;
}

int proc_cmdline_get(int pid, char *out, int cap)
{
    if (pid <= 0 || out == NULL || cap <= 0)
        return WC_EINVAL;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_FREE && table[i].pid == pid) {
            int n = table[i].cmdline_len;
            if (n > cap)
                n = cap;
            if (n > 0)
                memcpy(out, table[i].cmdline, (size_t)n);
            return n;
        }
    }
    return WC_ENOENT;
}

int proc_env_write_current(const void *buf, uint64_t len)
{
    if (current < 0)
        return WC_ENOSYS;
    if (buf == NULL && len > 0)
        return WC_EFAULT;
    const char *s = (const char *)buf;
    uint64_t pos = 0;
    int valid = 0;
    struct proc *p = &table[current];
    while (pos < len) {
        uint64_t start = pos;
        while (pos < len && s[pos] != '\0')
            pos++;
        uint64_t ent_len = pos - start;
        if (pos < len)
            pos++;
        if (ent_len == 0)
            continue;
        uint64_t eq = 0;
        while (eq < ent_len && s[start + eq] != '=')
            eq++;
        if (eq == 0 || eq >= ent_len || eq >= PROC_ENV_NAME)
            continue;
        char name[PROC_ENV_NAME];
        for (uint64_t i = 0; i < eq; i++)
            name[i] = s[start + i];
        name[eq] = '\0';
        char value[PROC_ENV_VALUE];
        uint64_t vlen = ent_len - eq - 1;
        if (vlen >= sizeof value)
            vlen = sizeof value - 1;
        for (uint64_t i = 0; i < vlen; i++)
            value[i] = s[start + eq + 1 + i];
        value[vlen] = '\0';
        int r = env_set_in(p, name, value);
        if (r != 0)
            return r;
        valid++;
    }
    return valid > 0 ? (int)len : WC_EINVAL;
}

int proc_fork(struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    struct proc *par = &table[current];
    if (par->state != PROC_RUNNING)
        return WC_EINVAL;

    int par_over_limit = par->mem_limit &&
                         proc_mem_used_bytes(par) > par->mem_limit;

    int slot = -1;
    uint64_t irqf;
    spin_lock_irqsave(&proc_table_lock, &irqf);
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state == PROC_FREE) { slot = i; break; }
    }
    if (slot >= 0) {
        memset(&table[slot], 0, sizeof table[slot]);
        table[slot].state = PROC_BLOCKED;   /* slot reserve, pas encore libre */
    }
    spin_unlock_irqrestore(&proc_table_lock, irqf);
    if (slot < 0)
        return WC_EAGAIN;
    struct proc *ch = &table[slot];
    ch->pipe_id = -1;
    fds_clone(ch->fds, par->fds);
    memcpy(ch->env, par->env, sizeof ch->env);
    memcpy(ch->cwd, par->cwd, sizeof ch->cwd);
    memcpy(ch->cmdline, par->cmdline, sizeof ch->cmdline);
    ch->cmdline_len = par->cmdline_len;
    ch->umask = par->umask;
    ch->uid = par->uid;
    ch->gid = par->gid;
    ch->ruid = par->ruid;
    ch->mmap_next = par->mmap_next;
    ch->mem_limit = par->mem_limit;
    ch->pgid = par->pgid;
    proc_mmap_fork_copy(ch, par);
    memcpy(ch->sig_handler, par->sig_handler, sizeof ch->sig_handler);
    memcpy(ch->sig_mask, par->sig_mask, sizeof ch->sig_mask);
    ch->sig_blocked = par->sig_blocked;
    memcpy(ch->name, par->name, sizeof ch->name);
    ch->priority = par->priority;
    ch->parent = par->pid;

    uint64_t *old_working = paging_get_working();
    paging_set_table_sink(ch->tables, &ch->ntables, PROC_TABLES_MAX);
    uint64_t cr3 = paging_clone_address_space();
    if (cr3 == 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_free_table_frames(ch->tables, ch->ntables);
        ch->ntables = 0;
        proc_mmap_fork_cleanup(ch);
        fds_release_all(ch->fds);
        PROC_SET_STATE(ch, PROC_FREE);
        return WC_ENOMEM;
    }
    ch->cr3 = cr3;
    ch->p4_virt = (uint64_t)(uintptr_t)pmm_phys_to_virt(cr3);
    paging_set_working((uint64_t *)(uintptr_t)ch->p4_virt);
    proc_sig_tramp_map(ch);

    /* Copy-on-write fork (v0.1.785): private frames are shared, not copied.
     * Writable pages are mapped read-only with PTE_COW in both processes; the
     * first write copies the frame in cow_break_page(). Read-only private pages
     * are shared too (they can never be written). MAP_SHARED pages keep their
     * own pool reference so writes stay visible to both processes. */
    int ok = 1;
    for (unsigned i = 0; i < par->npages; i++) {
        if (ch->npages >= PROC_PAGES_MAX) { ok = 0; break; }
        if (par->pages[i].phys == 0) { ok = 0; break; }
        /* Child maps only page-table frames for COW pages; one branch at a time.
         * A lowered limit does not forbid fork itself: the child may inherit
         * an address space above the new limit, but cannot grow it. */
        if (!par_over_limit && !proc_mem_within_limit(ch, 1)) { ok = 0; break; }
        uint64_t phys = par->pages[i].phys;
        uint64_t flags;
        int cow = 0;
        if (par->pages[i].shared) {
            if (!unix_mmap_shared_addref(phys)) { ok = 0; break; }
            flags = PTE_USER | (par->pages[i].writable ? PTE_WRITE : 0) |
                    (par->pages[i].exec ? 0 : PTE_NX);
        } else {
            if (!proc_cow_addref(phys)) { ok = 0; break; }
            cow = 1;
            par->pages[i].cow = 1;
            flags = PTE_USER | (par->pages[i].writable ? PTE_COW : 0) |
                    (par->pages[i].exec ? 0 : PTE_NX);
        }
        if (paging_map_page(par->pages[i].va, phys, flags) != 0) {
            if (par->pages[i].shared)
                unix_mmap_release_frame(phys, 1);
            else {
                proc_cow_release(phys);
                par->pages[i].cow = 0;
            }
            ok = 0;
            break;
        }
        ch->pages[ch->npages].va = par->pages[i].va;
        ch->pages[ch->npages].phys = phys;
        ch->pages[ch->npages].writable = par->pages[i].writable;
        ch->pages[ch->npages].shared = par->pages[i].shared;
        ch->pages[ch->npages].cow = cow;
        ch->pages[ch->npages].exec = par->pages[i].exec;
        ch->npages++;
    }
    paging_set_table_sink(NULL, NULL, 0);
    /* Parent's writable private pages must lose PTE_WRITE now that the child
     * shares them; without this the parent would write the shared frame and
     * silently change the child's memory. Read-only pages already match. */
    if (ok) {
        paging_set_working(old_working);
        for (unsigned i = 0; i < par->npages; i++) {
            if (par->pages[i].shared || par->pages[i].cow == 0)
                continue;
            uint64_t flags = PTE_USER |
                             (par->pages[i].writable ? PTE_COW : 0) |
                             (par->pages[i].exec ? 0 : PTE_NX);
            paging_map_page(par->pages[i].va, par->pages[i].phys, flags);
        }
    }
    paging_set_working(old_working);
    if (!ok) {
        proc_free_mem(ch);
        proc_mmap_fork_cleanup(ch);
        fds_release_all(ch->fds);
        PROC_SET_STATE(ch, PROC_FREE);
        return WC_ENOMEM;
    }

    ch->ctx = *f;
    ch->ctx.rax = 0;                 /* fork() returns 0 in the child */
    fpu_copy_state(ch, current);
    ch->priority = proc_prio_clamp(par->priority);
    ch->slice_left = proc_quantum_ticks(ch->priority);
    ch->vruntime = proc_min_vtime();
    ch->pid = next_pid++;
    ch->cpu = sched_cpu();
    PROC_SET_STATE(ch, PROC_READY);
    kstack_bind(ch, slot);
    elf_dl_fork(par->pid, ch->pid);

    serial_write("proc: forked pid ");
    serial_write_dec((uint64_t)ch->pid);
    serial_write(" from ");
    serial_write_dec((uint64_t)par->pid);
    serial_write("\n");
    return ch->pid;
}

int proc_exec(struct syscall_frame *f, const char *path, int argc,
              const char *const *argv, const char *const *envp, int envc)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    if (path == NULL || path[0] == '\0' || argc < 0 || argc > USER_ARG_MAX)
        return WC_EINVAL;

    /* struct proc is ~540 KiB: one lazy heap copy per CPU (0.1.953, also for
     * the BSP: the static copy was half a MiB of .bss paid at boot). */
    static struct proc *exec_tmp_cpu[SMP_MAX_CPUS];
    int ecpu = sched_cpu();
    if (ecpu < 0 || ecpu >= SMP_MAX_CPUS)
        ecpu = 0;
    struct proc *tmp = exec_tmp_cpu[ecpu];
    if (tmp == NULL) {
        tmp = (struct proc *)kmalloc(sizeof(struct proc));
        if (tmp == NULL)
            return WC_ENOMEM;
        exec_tmp_cpu[ecpu] = tmp;
    }
    memset(tmp, 0, sizeof *tmp);
    tmp->pipe_id = -1;
    tmp->mem_limit = table[current].mem_limit;
    env_default(tmp);
    if (envp != NULL) {
        memset(tmp->env, 0, sizeof tmp->env);
        for (int i = 0; i < envc && i < PROC_ENV_MAX; i++) {
            const char *s = envp[i];
            if (s == NULL)
                continue;
            unsigned nl = 0;
            while (s[nl] != '\0' && s[nl] != '=')
                nl++;
            if (s[nl] != '=' || nl == 0 || nl >= PROC_ENV_NAME)
                continue;
            char nm[PROC_ENV_NAME];
            for (unsigned k = 0; k < nl; k++) nm[k] = s[k];
            nm[nl] = '\0';
            (void)env_set_in(tmp, nm, s + nl + 1);
        }
    }

    struct proc *p = &table[current];
    uint64_t *old_working = paging_get_working();
    paging_set_table_sink(tmp->tables, &tmp->ntables, PROC_TABLES_MAX);
    uint64_t cr3 = paging_clone_address_space();
    if (cr3 == 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_free_table_frames(tmp->tables, tmp->ntables);
        return WC_ENOMEM;
    }
    tmp->cr3 = cr3;
    tmp->p4_virt = (uint64_t)(uintptr_t)pmm_phys_to_virt(cr3);
    paging_set_working((uint64_t *)(uintptr_t)tmp->p4_virt);
    proc_sig_tramp_map(tmp);

    int64_t fd = vfs_open(path);
    if (fd < 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_set_working(old_working);
        proc_free_mem(tmp);
        return (int)fd;
    }

    struct elf_report rep;
    memset(&rep, 0, sizeof rep);
    uint64_t rsp = 0, auxv = 0;
    unsigned cap = proc_image_cap(tmp);
    int rc = -1;
    if (cap > 0)
        rc = elf_load_pages((int)fd, &rep, tmp->pages, cap, &tmp->npages);
    if (rc == 0)
        rc = proc_setup_stack(tmp, argc, argv, &rep, &auxv, &rsp);
    int exec_err = WC_ENOEXEC;
    if (rc != 0 && tmp->mem_limit &&
        (cap == 0 || proc_mem_used_bytes(tmp) + 4ULL * 4096ULL > tmp->mem_limit))
        exec_err = WC_ENOMEM;
    vfs_close((int)fd);
    paging_set_table_sink(NULL, NULL, 0);
    if (rc != 0) {
        paging_set_working(old_working);
        proc_free_mem(tmp);
        return exec_err;
    }

    /* Commit: switch to the fresh address space, then release the old one. */
    paging_switch(tmp->cr3);
    proc_mmap_cleanup(p);
    proc_free_mem(p);
    memset(p->vma, 0, sizeof p->vma);
    for (unsigned i = 0; i < tmp->npages; i++)
        p->pages[i] = tmp->pages[i];
    p->npages = tmp->npages;
    for (unsigned i = 0; i < tmp->ntables; i++)
        p->tables[i] = tmp->tables[i];
    p->ntables = tmp->ntables;
    p->cr3 = tmp->cr3;
    p->p4_virt = tmp->p4_virt;
    /* Setuid-root initrd executable: the effective (single) uid becomes 0
     * and the caller's id is kept in ruid for su/sudo/passwd to authenticate. */
    p->ruid = p->uid;
    {
        struct wc_stat xst;
        if (vfs_stat(path, &xst) == 0 && (xst.mode & 04000u) && xst.uid == 0) {
            p->uid = 0;
            p->gid = 0;
        }
    }
    proc_publish_ids();
    p->mmap_next = PROC_MMAP_BASE;
    /* POSIX exec keeps ignored dispositions (nohup relies on SIGHUP staying
     * SIG_IGN across the exec) and resets caught handlers to the default. */
    for (unsigned s = 0; s < sizeof p->sig_handler / sizeof p->sig_handler[0]; s++)
        if (p->sig_handler[s] != WC_SIG_IGN)
            p->sig_handler[s] = WC_SIG_DFL;
    memset(p->sig_mask, 0, sizeof p->sig_mask);
    p->sig_pending = 0;
    p->sig_blocked = 0;
    p->sig_depth = 0;
    p->sig_wait_mode = 0;
    p->sig_wait_set = 0;
    p->sig_wait_out = 0;
    p->sig_interrupt = 0;
    p->poll_armed = 0;
    p->poll_n = 0;
    p->poll_deadline = 0;
    p->fcntl_armed = 0;
    memcpy(p->env, tmp->env, sizeof p->env);
    memcpy(p->cmdline, tmp->cmdline, sizeof p->cmdline);
    p->cmdline_len = tmp->cmdline_len;
    name_copy(p->name, path);
    p->sleep_until = 0;
    p->wake_tsc = 0;
    p->wake_boost = 0;
    p->pipe_armed = 0;
    p->pipe_wait = 0;
    p->pipe_id = -1;
    p->blocked_on = BLOCK_NONE;
    p->net_armed = 0;
    p->net_wait_kind = 0;
    p->net_fd = -1;
    p->net_buf = 0;
    p->net_len = 0;
    p->net_done = 0;
    p->net_deadline = 0;
    p->wake_pending = 0;
    p->in_ready = 0;
    p->in_buf = 0;
    p->in_len = 0;
    /* Nouvelle image : l'ancien etat FPU est oublie et TS force le premier
     * usage a repartir du template propre (pas de fuite entre exec). */
    fpu_forget_slot(current);
    fpu_set_ts();

    memset(f, 0, sizeof *f);
    f->rip = rep.entry;
    f->user_rsp = rsp;
    f->rflags = PROC_USER_FLAGS;
    f->cs = PROC_USER_CS;
    f->user_ss = PROC_USER_SS;
    f->vector = 0x80;
    f->rdi = (uint64_t)argc;
    f->rsi = rsp + 8;
    f->rdx = auxv;
    f->rax = 0;
    p->ctx = *f;
    elf_dl_reset(p->pid);
    return 0;
}

int proc_sleep(struct syscall_frame *f, uint64_t ms)
{
    if (!sched_active || current < 0)
        return WC_ENOSYS;
    if (ms == 0)
        return 0;
    /* 0.1.953 : borner un sommeil enorme pour que (ms + 9) et
     * timer_ticks() + ticks ne debordent jamais. */
    if (ms > 30ULL * 24ULL * 3600ULL * 1000ULL)
        ms = 30ULL * 24ULL * 3600ULL * 1000ULL;
    uint64_t ticks = (ms + 9) / 10;
    if (ticks == 0)
        ticks = 1;
    struct proc *p = &table[current];
    p->sleep_until = timer_ticks() + ticks;
    p->blocked_on = BLOCK_SLEEP;
    sched_switch(f, SWITCH_BLOCK, 0);
    return 0;                       /* not reached */
}

void proc_sleep_tick(void)
{
    uint64_t now = timer_ticks();
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state != PROC_BLOCKED)
            continue;
        if (p->blocked_on == BLOCK_SLEEP) {
            if (p->sleep_until > now)
                continue;
            PROC_SET_STATE(p, PROC_READY);
            wake_mark(p);
            p->blocked_on = BLOCK_NONE;
            p->sleep_until = 0;
            p->ctx.rax = 0;
            p->vruntime = proc_min_vtime();
            continue;
        }
        if (p->blocked_on == BLOCK_POLL && p->poll_armed &&
            p->poll_deadline != 0 && p->poll_deadline <= now) {
            PROC_SET_STATE(p, PROC_READY);
            wake_mark(p);
            p->blocked_on = BLOCK_NONE;
            p->vruntime = proc_min_vtime();
        }
    }
    proc_net_wake();                /* deadlines et disponibilites reseau */
}

int proc_pipe_block(struct syscall_frame *f, int is_write, int pipe_id,
                    int fd, uint64_t buf, uint64_t len)
{
    if (!sched_active || current < 0)
        return 0;
    struct proc *p = &table[current];
    p->blocked_on = BLOCK_PIPE;
    p->pipe_armed = 1;
    p->pipe_wait = is_write ? 2 : 1;
    p->pipe_id = pipe_id;
    p->pipe_fd = fd;
    p->pipe_buf = buf;
    p->pipe_len = len;
    if ((is_write && pipe_write_ready(pipe_id)) ||
        (!is_write && pipe_read_ready(pipe_id))) {
        p->blocked_on = BLOCK_NONE;
        p->pipe_armed = 0;
        p->pipe_wait = 0;
        p->pipe_id = -1;
        p->pipe_buf = 0;
        p->pipe_len = 0;
        return 0;
    }
    sched_switch(f, SWITCH_BLOCK, 0);
    /* Only reached if a wake raced in before the switch: retry the syscall. */
    p->blocked_on = BLOCK_NONE;
    p->pipe_armed = 0;
    p->pipe_wait = 0;
    p->pipe_id = -1;
    p->pipe_buf = 0;
    p->pipe_len = 0;
    return 0;
}

void proc_pipe_wake(int pipe_id, int for_write)
{
    if (pipe_id < 0)
        return;
    uint64_t v = proc_min_vtime();
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->blocked_on != BLOCK_PIPE ||
            !p->pipe_armed || p->pipe_id != pipe_id)
            continue;
        if (p->pipe_wait != (for_write ? 2 : 1))
            continue;
        PROC_SET_STATE(p, PROC_READY);
        wake_mark(p);
        p->blocked_on = BLOCK_NONE;
        p->vruntime = v;
        if (p->blocked_on == BLOCK_NONE && !p->poll_armed)
            p->ctx.rax = 0;
    }
    proc_poll_notify();
}

/* --- attentes reseau (0.1.883) ----------------------------------------- */

void proc_net_block(struct syscall_frame *f, int kind, int fd,
                    uint64_t buf, uint64_t len, uint64_t done,
                    uint64_t deadline)
{
    if (!sched_active || current < 0)
        return;
    struct proc *p = &table[current];
    p->blocked_on = BLOCK_NET;
    p->net_armed = 1;
    p->net_wait_kind = kind;
    p->net_fd = fd;
    p->net_buf = buf;
    p->net_len = len;
    p->net_done = done;
    p->net_deadline = deadline;
    if ((deadline != 0 && timer_ticks() >= deadline) || unix_net_ready(p)) {
        p->blocked_on = BLOCK_NONE;
        p->net_armed = 0;
        return;
    }
    sched_switch(f, SWITCH_BLOCK, 0);
    /* Seul le chemin de course (reveil avant le switch) revient ici : le
     * syscall reprend sa boucle et retente l'operation. */
    p->blocked_on = BLOCK_NONE;
    p->net_armed = 0;
    p->net_wait_kind = 0;
    p->net_fd = -1;
    p->net_buf = 0;
    p->net_len = 0;
    p->net_done = 0;
    p->net_deadline = 0;
}

void proc_net_wake(void)
{
    uint64_t now = timer_ticks();
    int woke = 0;
    uint64_t v = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state != PROC_BLOCKED || p->blocked_on != BLOCK_NET ||
            !p->net_armed)
            continue;
        int ready = unix_net_ready(p);
        if (!ready && (p->net_deadline == 0 || now < p->net_deadline))
            continue;
        if (!woke)
            v = proc_min_vtime();
        PROC_SET_STATE(p, PROC_READY);
        wake_mark(p);
        p->blocked_on = BLOCK_NONE;
        p->vruntime = v;
        woke++;
    }
    if (woke)
        proc_poll_notify();
}

int proc_net_waiters(void)
{
    int n = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_BLOCKED && p->blocked_on == BLOCK_NET &&
            p->net_armed)
            n++;
    }
    return n;
}

/* 1 tant qu'une attente reseau est armee (bloquee ou deja reveillee, pas
 * encore reprise) : la boucle d'inactivite peut alors differer le rendu du
 * bureau quelques centaines de ms pour ne pas ralentir le transfert. */
int proc_net_busy(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].net_armed)
            return 1;
    }
    return 0;
}

void proc_poll_block(struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return;
    struct proc *p = &table[current];
    p->blocked_on = BLOCK_POLL;
    sched_switch(f, SWITCH_BLOCK, 0);
}

void proc_fcntl_block(struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return;
    struct proc *p = &table[current];
    p->blocked_on = BLOCK_FCNTL;
    sched_switch(f, SWITCH_BLOCK, 0);
}

void proc_fcntl_wake_pid(int pid)
{
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->pid != pid || p->state != PROC_BLOCKED ||
            p->blocked_on != BLOCK_FCNTL || !p->fcntl_armed)
            continue;
        PROC_SET_STATE(p, PROC_READY);
        wake_mark(p);
        p->blocked_on = BLOCK_NONE;
        p->vruntime = proc_min_vtime();
    }
}

void proc_poll_notify(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state != PROC_BLOCKED || p->blocked_on != BLOCK_POLL ||
            !p->poll_armed)
            continue;
        if (unix_poll_ready(p) <= 0)
            continue;
        PROC_SET_STATE(p, PROC_READY);
        wake_mark(p);
        p->blocked_on = BLOCK_NONE;
        p->vruntime = proc_min_vtime();
    }
}

/* True when a live process has its cwd at or below `path`.  umount uses
 * this so a mount point that somebody is standing in is refused as busy. */
int proc_any_cwd_under(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return 0;
    size_t pl = strlen(path);
    while (pl > 1 && path[pl - 1] == '/')
        pl--;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE || p->cwd[0] == '\0')
            continue;
        if (strncmp(p->cwd, path, pl) == 0 &&
            (p->cwd[pl] == '\0' || p->cwd[pl] == '/'))
            return 1;
    }
    return 0;
}

int proc_list_entries(struct wc_proc_entry *out, int cap)
{
    if (out == NULL || cap <= 0)
        return 0;
    int n = 0;
    for (int i = 0; i < PROC_MAX && n < cap; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE)
            continue;
        out[n].pid = p->pid;
        out[n].ppid = p->parent;
        out[n].state = p->state;
        out[n].reserved = 0;
        out[n].uid = (int32_t)p->uid;
        out[n].reserved2 = 0;
        const char *base = p->name;
        for (const char *s = p->name; *s; s++)
            if (*s == '/')
                base = s + 1;
        unsigned k = 0;
        while (base[k] && k + 1 < sizeof out[n].name) {
            out[n].name[k] = base[k];
            k++;
        }
        out[n].name[k] = '\0';
        n++;
    }
    return n;
}

int proc_spawn_path(const char *path)
{
    const char *argv[1] = { path };
    return proc_create(path, 1, argv, PROC_PRIO_DEFAULT);
}

/* --- the shell's own slot ---------------------------------------------
 *
 * The shell has always driven the table without being in it, and that is the
 * reason three separate lies had to be told: spawn and kill answered
 * -WC_EPERM from a prompt-started program (nothing would ever schedule the
 * child, so promising one was worse than refusing), wait answered
 * -WC_ECHILD, and every leftover slot had to be *swept* at the end of a run
 * because no parent existed to reap it. Claiming a slot removes all three: the
 * shell is now a process in the only sense this kernel means — an entry the
 * table knows about — and every program it starts is a child of it.
 *
 * It is emphatically not a schedulable context. The shell's code runs on the
 * kernel stack from the idle loop, so its slot has no address space, no page
 * tables and no trap frame; giving it PROC_READY would make the scheduler try
 * to run all of that and fault. PROC_KERNEL is a state the scheduler, the
 * killer and the sweep each have to refuse to touch, and each of those three
 * refusals is a line of code with a reason attached.
 */
int proc_shell_start(void)
{
    if (shell_pid != 0)
        return shell_pid;

    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_FREE)
            continue;
        struct proc *p = &table[i];
        memset(p, 0, sizeof *p);
        fds_init(p->fds);
        env_default(p);
        p->cwd[0] = '/'; p->cwd[1] = '\0';
        p->umask = 0022u;
        p->mmap_next = PROC_MMAP_BASE;
        p->pipe_id = -1;
        kstack_bind(p, i);
        p->pid = next_pid++;          /* 1, because the shell is claimed first */
        p->pgid = p->pid;
        PROC_SET_STATE(p, PROC_KERNEL);
        p->priority = PROC_PRIO_DEFAULT;
        name_copy(p->name, "shell");
        shell_pid = p->pid;
        serial_write("proc: shell is pid ");
        serial_write_dec((uint64_t)shell_pid);
        serial_write(", owner of every program it starts\n");
        return shell_pid;
    }

    serial_write("proc: no slot left for the shell\n");
    return 0;
}

int proc_shell_pid(void)
{
    return shell_pid;
}

/* --- the scheduler ---------------------------------------------------- */

/* The answer a blocked call is owed, written at the moment its process is
 * actually resumed. Two calls block for something outside themselves, and both
 * have to be answered under the *reader's* page tables rather than the one that
 * happened to be live when the wake arrived:
 *
 *   wait()  — the child's exit code goes to the `int *status` the parent
 *             pointed at, which is only writable once the parent's CR3 is.
 *   read(0) — the bytes queued for this process go into *its* buffer, and the
 *             count has to be whatever is waiting right now, not what was
 *             waiting when the keystroke woke it: a tick, another program's
 *             slice and a second key can all land in between, and a read() that
 *             reports fewer bytes than it could have taken is a short answer,
 *             not a wrong one — but reporting *none* of them would be.
 *
 * `f` is the frame the stub is about to iretq out of: the switch paths assign
 * the saved context into it before calling, and the visit's first entry passes
 * the slot's own frame, which usermode_resume() is about to load. Writing
 * q->ctx instead would be lost on those paths — the copy has already happened.
 * A stale or unroutable pointer is dropped honestly: a switch is not an excuse
 * for a fault, and the process simply gets 0 bytes and can ask again. */
static int sig_first(uint64_t m)
{
    for (int s = 1; s <= 31; s++)
        if (m & WC_KILL_BIT(s))
            return s;
    return 0;
}

static int sig_default_fatal(int sig)
{
    if (sig == SIGCHLD || sig == SIGCONT || sig == SIGSTOP || sig == SIGTSTP)
        return 0;
    return 1;
}

static void sig_wake_blocked(struct proc *p)
{
    PROC_SET_STATE(p, PROC_READY);
    wake_mark(p);
    p->blocked_on = BLOCK_NONE;
    p->vruntime = proc_min_vtime();
}

/* Called whenever a signal is queued for p.  Ignored/blocked signals stay
 * pending without waking anybody; an actionable signal either satisfies a
 * sigwait()/sigsuspend() waiter or interrupts a sleeping syscall. */
static void proc_sig_notify(struct proc *p, int sig)
{
    if (p == NULL || sig < 1 || sig > 31)
        return;
    uint64_t bit = WC_KILL_BIT(sig);
    p->sig_pending |= bit;
    if (p->state != PROC_BLOCKED)
        return;
    if (p->sig_wait_mode == 1) {
        if (p->sig_wait_set & bit)
            sig_wake_blocked(p);
        return;
    }
    if (p->sig_wait_mode == 2) {
        if (p->sig_blocked & bit)
            return;
        if (p->sig_handler[sig] != WC_SIG_IGN)
            sig_wake_blocked(p);
        return;
    }
    if (p->sig_blocked & bit)
        return;
    uint64_t h = p->sig_handler[sig];
    if (h == WC_SIG_IGN || (h == WC_SIG_DFL && !sig_default_fatal(sig)))
        return;
    p->sig_interrupt = 1;
    sig_wake_blocked(p);
}

int proc_sig_deliver(struct proc *q, struct syscall_frame *f)
{
    if (q == NULL || f == NULL)
        return 0;
    for (int guard = 0; guard < PROC_SIG_MAX + 2; guard++) {
        if (q->sig_wait_mode == 1) {
            uint64_t hit = q->sig_pending & q->sig_wait_set;
            if (hit) {
                int sig = sig_first(hit);
                q->sig_pending &= ~WC_KILL_BIT(sig);
                q->sig_wait_mode = 0;
                if (q->sig_wait_out != 0) {
                    if (user_write_ok(q->sig_wait_out, sizeof(int)))
                        memcpy((void *)(uintptr_t)q->sig_wait_out, &sig,
                               sizeof(int));
                    else {
                        f->rax = (uint64_t)(int64_t)WC_EFAULT;
                        return -1;
                    }
                }
                f->rax = 0;
                return -1;
            }
        }

        uint64_t pend = q->sig_pending & ~q->sig_blocked;
        if (pend == 0)
            return 0;
        int sig = sig_first(pend);
        uint64_t bit = WC_KILL_BIT(sig);

        if (q->sig_wait_mode == 2) {
            q->sig_wait_mode = 0;
            q->sig_blocked = q->sig_suspend_old;
            f->rax = (uint64_t)(int64_t)WC_EINTR;
        }

        uint64_t h = q->sig_handler[sig];
        if (h == WC_SIG_IGN) {
            q->sig_pending &= ~bit;
            continue;
        }
        if (h == WC_SIG_DFL) {
            if (!sig_default_fatal(sig)) {
                q->sig_pending &= ~bit;
                continue;
            }
            q->sig_pending &= ~bit;
            return sig;
        }
        if (q->sig_depth >= PROC_SIG_DEPTH) {
            q->sig_pending &= ~bit;
            return sig;
        }
        if (!user_range_ok(PROC_SIGTRAMP_ADDR, 8) ||
            !(paging_flags(PROC_SIGTRAMP_ADDR) & (PTE_PRESENT | PTE_USER))) {
            q->sig_pending &= ~bit;
            return sig;
        }
        uint64_t sp = f->user_rsp - 8;
        if (sp >= f->user_rsp || !user_write_ok(sp, 8)) {
            q->sig_pending &= ~bit;
            return sig;
        }
        *(uint64_t *)(uintptr_t)sp = PROC_SIGTRAMP_ADDR;
        q->sig_frames[q->sig_depth] = *f;
        q->sig_saved_blocked[q->sig_depth] = q->sig_blocked;
        q->sig_depth++;
        q->sig_pending &= ~bit;
        q->sig_blocked |= bit | q->sig_mask[sig];
        f->user_rsp = sp;
        f->rip = h;
        f->rdi = (uint64_t)sig;
        f->rsi = 0;
        f->rax = 0;
        return -1;
    }
    return 0;
}

int proc_signal_check_current(struct syscall_frame *f)
{
    if (!sched_active || current < 0 || f == NULL)
        return 0;
    struct proc *p = &table[current];
    if (p->state == PROC_FREE || p->state == PROC_EXITED || p->pid <= 0)
        return 0;
    return proc_sig_deliver(p, f);
}

int proc_sigaction_set(int sig, const struct wc_sigaction *act,
                       struct wc_sigaction *old)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    if (sig < 1 || sig > 31 || sig == SIGKILL)
        return WC_EINVAL;
    struct proc *p = &table[current];
    if (old != NULL) {
        old->handler = p->sig_handler[sig];
        old->mask = p->sig_mask[sig];
        old->flags = 0;
        old->reserved = 0;
    }
    if (act != NULL) {
        if (act->handler != WC_SIG_IGN && act->handler != WC_SIG_DFL &&
            act->handler < USER_BASE)
            return WC_EINVAL;
        p->sig_handler[sig] = act->handler;
        p->sig_mask[sig] = act->mask & 0x7FFFFFFFULL & ~WC_KILL_BIT(SIGKILL);
    }
    return 0;
}

int proc_sigprocmask_set(int how, uint64_t set, uint64_t *old)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    if (how > WC_SIG_SETMASK)
        return WC_EINVAL;
    struct proc *p = &table[current];
    if (old != NULL)
        *old = p->sig_blocked;
    set &= 0x7FFFFFFFULL & ~WC_KILL_BIT(SIGKILL);
    if (how == WC_SIG_BLOCK)
        p->sig_blocked |= set;
    else if (how == WC_SIG_UNBLOCK)
        p->sig_blocked &= ~set;
    else
        p->sig_blocked = set;
    return 0;
}

int proc_sigsuspend(struct syscall_frame *f, uint64_t mask)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    struct proc *p = &table[current];
    uint64_t old = p->sig_blocked;
    uint64_t want = mask & 0x7FFFFFFFULL & ~WC_KILL_BIT(SIGKILL);
    if (p->sig_pending & ~want) {
        p->sig_blocked = old;
        return WC_EINTR;
    }
    p->sig_wait_mode = 2;
    p->sig_suspend_old = old;
    p->sig_blocked = want;
    p->blocked_on = BLOCK_SIGNAL;
    sched_switch(f, SWITCH_BLOCK, 0);
    return PROC_SWITCHED;
}

int proc_sigwait_block(struct syscall_frame *f, uint64_t set, uint64_t uout)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    struct proc *p = &table[current];
    set &= 0x7FFFFFFFULL;
    if (set == 0)
        return WC_EINVAL;
    if (uout != 0 && !user_write_ok(uout, sizeof(int)))
        return WC_EFAULT;
    uint64_t hit = p->sig_pending & set;
    if (hit) {
        int sig = sig_first(hit);
        p->sig_pending &= ~WC_KILL_BIT(sig);
        if (uout != 0)
            memcpy((void *)(uintptr_t)uout, &sig, sizeof(int));
        return 0;
    }
    p->sig_wait_mode = 1;
    p->sig_wait_set = set;
    p->sig_wait_out = uout;
    p->blocked_on = BLOCK_SIGNAL;
    sched_switch(f, SWITCH_BLOCK, 0);
    return PROC_SWITCHED;
}

void proc_sigreturn(struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return;
    struct proc *p = &table[current];
    if (p->sig_depth <= 0) {
        f->rax = (uint64_t)(int64_t)WC_EINVAL;
        return;
    }
    p->sig_depth--;
    p->sig_blocked = p->sig_saved_blocked[p->sig_depth];
    *f = p->sig_frames[p->sig_depth];
}

static __attribute__((noinline))
void wakeup_deliver_work(struct proc *q, struct syscall_frame *f)
{
    if (q->sig_interrupt) {
        q->sig_interrupt = 0;
        if (q->pipe_armed) {
            q->pipe_armed = 0;
            q->pipe_wait = 0;
            q->pipe_id = -1;
            q->pipe_buf = 0;
            q->pipe_len = 0;
        }
        if (q->in_buf != 0 || q->in_ready != 0) {
            q->in_buf = 0;
            q->in_len = 0;
            q->in_ready = 0;
        }
        if (q->poll_armed) {
            q->poll_armed = 0;
            q->poll_n = 0;
            q->poll_deadline = 0;
        }
        if (q->fcntl_armed) {
            unix_fcntl_abort_pid(q->pid);
            q->fcntl_armed = 0;
        }
        if (q->net_armed) {
            q->net_armed = 0;
            q->net_wait_kind = 0;
            q->net_fd = -1;
            q->net_buf = 0;
            q->net_len = 0;
            q->net_done = 0;
            q->net_deadline = 0;
        }
        f->rax = (uint64_t)(int64_t)WC_EINTR;
    } else {
        if (q->fcntl_armed) {
            q->fcntl_armed = 0;
            f->rax = 0;              /* lock was granted by the unlocking pid */
            goto sig_check;
        }
        if (q->poll_armed) {
            unix_poll_resume(q, f);
            goto sig_check;
        }
        if (q->wake_pending) {
            q->wake_pending = 0;
            if (q->wait_out != 0 && user_write_ok(q->wait_out, sizeof(int)))
                memcpy((void *)(uintptr_t)q->wait_out, &q->wake_code, sizeof(int));
        }

        if (q->pipe_armed) {
            unix_pipe_resume(q, f);
            goto sig_check;
        }

        if (q->net_armed) {
            unix_net_resume(q, f);
            goto sig_check;
        }

        if (q->in_ready) {
            /* in_ready 2 means the keyboard was claimed by somebody else while this
             * read slept: the answer is "nothing for you", and the reader can tell that
             * apart from a zero-length read because it never asked for zero bytes. */
            uint64_t n = 0;
            if (q->in_ready == 1 && q->in_buf != 0 &&
                user_write_ok(q->in_buf, q->in_len))
                n = (uint64_t)keyboard_pop(q->pid, (void *)(uintptr_t)q->in_buf,
                                           (int)(q->in_len > 4096ULL ? 4096ULL
                                                                    : q->in_len));
            q->in_ready = 0;
            q->in_buf = 0;
            q->in_len = 0;
            f->rax = n;
        }
    }

sig_check: ;
    int fsig = proc_sig_deliver(q, f);
    if (fsig > 0) {
        sched_switch(f, SWITCH_EXIT, -fsig);
        return;
    }
}

/* Cas courant d'une commutation pure (benchmark, yield) : aucun travail en
 * attente. Le test est en ligne dans sched_switch, le corps complet reste
 * hors ligne. */
static inline void wakeup_deliver(struct proc *q, struct syscall_frame *f)
{
    if (q->sig_interrupt || q->fcntl_armed || q->poll_armed ||
        q->wake_pending || q->pipe_armed || q->net_armed ||
        q->in_ready || q->sig_pending != 0 || q->sig_wait_mode != 0)
        wakeup_deliver_work(q, f);
}

/* A process is dying: give back what the keyboard machinery remembers about it.
 *
 * Two separate leaks are closed here. The first is a claim: an owner that stops
 * existing would leave `cap_owner` pointing at a pid nothing owns, and every key
 * typed afterwards would be queued for a process that can never read it — the
 * screen would look deaf until some other program's read(0) took the keyboard
 * over. Returning it to 0 means the console, which is who should have it: with no
 * live window to blame, typing belongs to the command line again. The second is a
 * promise — a blocked read's user buffer, an address that stops making sense the
 * moment its page tables go. Zeroing the four fields means no later
 * wakeup_deliver() can find a half-dead slot still holding a pointer into
 * reclaimed memory. Unread keys in the ring leave with the owner, which is
 * precisely what closing a window does to typing that never reached it. */
static void proc_release_keys(struct proc *p)
{
    if (p->blocked_on == BLOCK_INPUT)
        p->blocked_on = BLOCK_NONE;
    p->in_buf = 0;
    p->in_len = 0;
    p->in_ready = 0;
    if (p->pipe_armed) {
        p->pipe_armed = 0;
        p->pipe_buf = 0;
        p->pipe_len = 0;
    }
    if (p->net_armed) {
        p->net_armed = 0;
        p->net_wait_kind = 0;
        p->net_fd = -1;
        p->net_buf = 0;
        p->net_len = 0;
        p->net_done = 0;
        p->net_deadline = 0;
    }

    if (p->pid != 0 && keyboard_owner() == p->pid) {
        keyboard_own(0);
        serial_write("proc: pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" died holding the keyboard; the console has it back\n");
    }
}

/* A child died — by its own exit() or by somebody's kill() — and its parent may
 * be sitting in wait(). When it is, the pid and the code are planted as the
 * return value of the call that blocked, exactly the way the yield arm returns
 * 0, and the zombie's slot is retired here: the wake *is* the reap. Called
 * BEFORE pick_ready so a woken parent is part of the set the scheduler chooses
 * from.
 *
 * One promise per parent is the invariant, and `wake_pending` is what holds it.
 * A second child that dies while the first wake is still undelivered (the parent
 * READY, a tick not yet resumed it) must not overwrite the planted pid, so this
 * refuses it — and that second death leaves its zombie EXITED, an ordinary reap
 * candidate for the parent's next wait().
 *
 * The table used to keep a second copy of that promise, an `armed` flag on the
 * zombie a wake spoke for, and proc_wait's scan had to skip armed slots so a
 * parent could not collect one pid twice. The cost was invisible and real: a
 * woken parent had already been *answered* but had not reaped anything, so its
 * child's slot stayed EXITED with no process able to name it again, and burned a
 * table slot until the sweep. With the retirement below there is only ever one
 * place a promise lives — the parent that holds it — so the flag is gone rather
 * than kept as a decoration. */
static int wait_filter_matches(int filter, const struct proc *c)
{
    if (filter == 0)
        return 1;
    if (filter > 0)
        return c->pid == filter;
    return c->pgid == -filter;
}

static void wake_parent(int c, int code)
{
    struct proc *cc = &table[c];
    if (cc->parent == 0)
        return;                 /* a boot demo has no parent to notify */
    int dead = (cc->state == PROC_EXITED);
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *pp = &table[i];
        if (pp->pid != cc->parent)
            continue;
        if ((pp->state == PROC_BLOCKED || pp->state == PROC_RUNNING) &&
            pp->blocked_on == BLOCK_CHILD && !pp->wake_pending) {
            if (!wait_filter_matches(pp->wait_pid, cc)) {
                if (dead && pp->state != PROC_KERNEL)
                    proc_sig_notify(pp, SIGCHLD);
                return;         /* waiting for a different child */
            }
            int pid = cc->pid;
            uint64_t v = proc_min_vtime();
            wake_mark(pp);
            pp->vruntime = v;
            pp->ctx.rax = (uint64_t)pid;
            pp->wake_pid = pid;
            pp->wake_code = code;
            pp->wake_pending = 1;
            pp->wait_pid = 0;
            if (pp->state == PROC_BLOCKED)
                PROC_SET_STATE(pp, PROC_READY);
            pp->blocked_on = BLOCK_NONE;

            /* The promise has been made, so the zombie has been answered.
             * Everything a slot kept alive for — its pid and its exit code — is
             * on its way to the one process allowed to collect them. */
            PROC_SET_STATE(cc, PROC_FREE);
            cc->parent = 0;
            cc->exit_code = 0;
            cc->wait_out = 0;
            cc->wake_pending = 0;
            cc->wake_code = 0;
            cc->name[0] = '\0';
        }
        /* SIGCHLD (0.1.887): a parent is told that its child died even when
         * it was not blocked in wait(), and also when the wait() wake above
         * already retired the zombie slot (dead remembers the child state
         * from before the retirement). The default action is non-fatal so
         * the pending bit is simply cleared at the next delivery point; a
         * handler runs and wait()/waitpid() still returns the status. */
        if (dead && pp->state != PROC_KERNEL)
            proc_sig_notify(pp, SIGCHLD);
        break;
    }
}

/* --- adoption ----------------------------------------------------------
 *
 * A process that dies while its children are still alive leaves something
 * behind, and until now that something had no owner: the child kept the pid of
 * a dead parent in its `parent` field, which meant no wait() could ever name it,
 * no kill() could be blamed on it, and its exit code — the one number a dead
 * process still carries — was written into a slot nobody would read. The end-of
 * run sweep freed the memory and the table forgot the relationship ever existed.
 * That is the hole Unix closes by having a process that never dies adopt what is
 * left, and this kernel now has one: the shell's slot, pid 1.
 *
 * One role, one function, so the answer can change without touching the rule.
 * The shell is the adopter because it is the only process in this system that
 * outlives every program it starts — it is kernel code, it cannot be killed
 * (proc_kill answers -WC_EPERM for its slot), and it is claimed before a single
 * key can be typed. A future /bin/init that really is pid 1 in ring 3 takes over
 * by being what this returns; nothing else about adoption would change.
 */
static int proc_adopter_pid(void)
{
    return shell_pid;
}

/* Place every child of the process at `c` with the adopter. Called at the moment
 * of death — from the exit arm of the switch and from the in-place arm of kill(),
 * which are the only two ways a process ends — and never anywhere else, so a
 * parent cannot lose a child by any route the table does not already witness.
 *
 * Three details are load-bearing:
 *
 *  - a zombie is moved too, not only a live child. A parent can die between the
 *    moment a child exits and the moment it would have been waited for, and the
 *    pair (pid, exit code) is the whole reason the slot still exists — dropping
 *    the relationship there would lose the one number the child left behind.
 *  - the adopter's own slot is skipped, and so is PROC_KERNEL: nothing here can
 *    make the shell anybody's child, and a live process is never adopted by the
 *    parent it already has.
 *  - when there is no adopter at all (before shell_init() has claimed its slot),
 *    the relationship is reported rather than silently dropped. The boot demos
 *    run after that claim, so this branch is not expected to print — but "we
 *    invented no parent" is the honest alternative to a line that would lie.
 */
static void proc_adopt_children(int c)
{
    int dead = table[c].pid;
    int adopter = proc_adopter_pid();

    if (dead == 0)
        return;

    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE || p->state == PROC_KERNEL)
            continue;
        if (p->parent != dead)
            continue;

        if (adopter == 0) {
            serial_write("proc: pid ");
            serial_write_dec((uint64_t)p->pid);
            serial_write(" outlived its parent ");
            serial_write_dec((uint64_t)dead);
            serial_write(" and no adopter exists\n");
            continue;
        }

        p->parent = adopter;

        serial_write("proc: pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" adopted by pid ");
        serial_write_dec((uint64_t)adopter);
        serial_write(" (parent ");
        serial_write_dec((uint64_t)dead);
        serial_write(" is gone)\n");
    }
}

/* The single switch point. Save the running context, retire the caller
 * (READY on yield, EXITED on exit, BLOCKED on wait), and either resume another
 * process by rewriting `f` for the stub's iretq, or — when none is left —
 * load the kernel table, reap the exit, and unwind to proc_run_all().
 * Interrupts are off here (int 0x80 is an interrupt gate), so nothing re-enters
 * mid-switch. */
static void sched_switch(struct syscall_frame *f, int mode, int code)
{
    uint64_t sw_t0 = perf_rdtsc();
    int c = current;
    table[c].wait_ticks = 0;
    ctx_copy_asm(&table[c].ctx, f);
    /* FPU paresseux : on ne sauve pas ici. CR0.TS fera lever #NM au premier
     * usage SSE/x87 de la prochaine tache, qui sauvera alors l'etat de son
     * proprietaire (fpu_owner) avant de charger le sien. */
    fpu_set_ts();
    if (mode == SWITCH_EXIT) {
        table[c].exit_code = code;
        PROC_SET_STATE(&table[c], PROC_EXITED);
        record_exit(table[c].pid, code);
        proc_release_keys(&table[c]);
    } else if (mode == SWITCH_BLOCK) {
        /* A wake may have raced in after the caller armed the sleep but
         * before this switch: stay runnable and let the caller retry. */
        if (table[c].blocked_on == BLOCK_NONE) {
            /* Le reveil est arrive entre l'armement et la commutation (SMP):
             * rester RUNNING et livrer la reponse au syscall courant. */
            PROC_SET_STATE(&table[c], PROC_RUNNING);
            if (table[c].wake_pending)
                f->rax = (uint64_t)(int64_t)table[c].wake_pid;
            wakeup_deliver(&table[c], f);
            table[c].wait_ticks = 0;
            return;
        }
        PROC_SET_STATE(&table[c], PROC_BLOCKED);
    } else {
        PROC_SET_STATE(&table[c], PROC_READY);
        table[c].ctx.rax = 0;      /* sched_yield() returns 0 when resumed */
        /* A voluntary yield hands back the rest of its quantum, so charge a
         * quantum of virtual time just like a timer preemption would. Without
         * this a process that yields between short bursts never raises its
         * vruntime and can monopolise an equal-priority peer — seen when the
         * reaper's three yields kept selecting the reaper instead of letting
         * the bell run, and when a worker that yields each step starved hogs. */
        if (mode == SWITCH_YIELD || mode == SWITCH_YIELD_PURE)
            table[c].vruntime += VRUN_SCALE / proc_weight(table[c].priority);
    }

    /* The trilogy's last edge, and the kill's: a child that dies while its
     * parent sits in wait() wakes it. See wake_parent() for why exactly one
     * promise per zombie is the thing that makes this safe to attempt always.
     *
     * Adoption goes first, because the wake below may retire this very slot: the
     * children have to be placed while the parent they belong to is still
     * describable. A process that dies does not take its children with it —
     * they keep running, and somebody now owns the exit code they will each
     * leave behind. */
    if (mode == SWITCH_EXIT) {
        proc_adopt_children(c);
        wake_parent(c, code);
    }

    /* The idle-driven visit runs on a budget. Once it has handed the CPU off
     * WC_VISIT_SLICES times it stops picking a successor and unwinds to the
     * visit, so the idle loop repaints and polls the keyboard/mouse before
     * resuming whoever is READY — this is the whole reason a busy program no
     * longer freezes the screen. The caller's state was saved above, so leaving
     * here loses nothing: a READY process resumes on the next visit, and an
     * EXITED one is freed here exactly as the successor path frees it (after
     * paging away from its CR3), then named by proc_reap_live() once we are back
     * in the kernel. */
    /* A pure benchmark handoff (SYS_SCHED_YIELD_PURE) keeps the visit going:
     * it does not spend the repaint/input budget, so ring 3 can time a real
     * switch without the idle hlt loop. Timer preemption still increments
     * visit_slices in proc_timer_preempt(), so a rogue loop is bounded. */
    int budget_hit = (mode != SWITCH_YIELD_PURE && sched_idle_driven &&
                      ++visit_slices >= WC_VISIT_SLICES);
    int n;
    if (budget_hit) {
        /* 0.1.953 : une tache qui vient d'etre reveillee est servie avant le
         * retour au repos ; sinon elle attendait la peinture complete du
         * bureau (plusieurs centaines de ms sous TCG). */
        n = pick_wake_boost_excluding(rr, c);
        if (n < 0)
            sched_unwind_to_idle(mode == SWITCH_EXIT ? c : -1);
        visit_slices = WC_VISIT_SLICES - 1;
    } else {
        n = pick_ready(rr);
    }
    if (n >= 0) {
        struct proc *q = &table[n];
        current = n;
        q->cpu = sched_cpu();
        proc_publish_current();
        PROC_SET_STATE(q, PROC_RUNNING);
        if (q->wake_tsc != 0 || q->wake_boost)
            wake_account(q);
        q->slice_left = proc_quantum_ticks(q->priority);
        q->wait_ticks = 0;
        rr = (n + 1) % PROC_MAX;
        gdt_set_irq_stack_top(q->kstack_top ? q->kstack_top : gdt_boot_stack_top());
        paging_set_working((uint64_t *)(uintptr_t)q->p4_virt);
        paging_switch(q->cr3);
        /* Liberer l'ancien espace seulement une fois q charge: sous SMP un
         * autre coeur peut reutiliser ses tables des qu'elles sont rendues. */
        if (mode == SWITCH_EXIT)
            proc_free_space(&table[c]);
        /* Etat FPU charge paresseusement au premier #NM de q. */
        /* ctx_resume_asm reloads q's 176-byte frame straight from the table
         * (same iretq shape as the syscall stub epilogue), so the second copy
         * - writing q->ctx back over the outgoing kernel stack - disappears.
         * wakeup_deliver answers q's pending wait/read in q->ctx first. */
        wakeup_deliver(q, &q->ctx);
        perf_count_ctx(perf_rdtsc() - sw_t0);
        ctx_resume_asm(&q->ctx);    /* iretq resumes q; never returns */
    }

    /* Nobody runnable. Either the last process exited (caller EXITED, every
     * other slot already reaped long ago) — the honest end, unwind home — or the
     * caller just blocked and nothing else can ever run: a cycle wait can only
     * sleep through. Report that truthfully instead of pretending, then unwind;
     * the blocked slot dies with the scheduler, which is exactly what "this demo
     * would hang forever" means in words.
     *
     * A sleep on input is the exception the wording has to respect: a process
     * waiting for a keystroke is not deadlocked, it is *waiting*, and the thing
     * that releases it is outside the scheduler entirely — the idle loop, which
     * still runs because this path unwinds to it. Calling that a deadlock would
     * be the same kind of lie as calling a parked car a crashed one, so the two
     * sleepers are named apart. */
    int blocked = 0, input = 0, sleepers = 0, benign = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_BLOCKED)
            continue;
        blocked++;
        if (table[i].blocked_on == BLOCK_INPUT) {
            input++;
            benign++;
        } else if (table[i].blocked_on == BLOCK_SLEEP) {
            sleepers++;
            benign++;
        } else if (table[i].blocked_on == BLOCK_NET) {
            benign++;                 /* E/S reseau externe : pas un deadlock */
        }
    }
    /* A process waiting for a child that is itself asleep is not deadlocked:
     * the timer will wake the sleeper, which then exits and wakes its parent.
     * Only a blocked set with no timer input and no key input is a true cycle. */
    if (blocked && benign < blocked && sleepers > 0)
        benign = blocked;
    if (blocked && benign == blocked) {
        if (input == 0)
            ; /* pure sleepers wait for the timer, not a deadlock */
        else {
        }
        /* Named, and only once per process. A reader blocks once for every
         * character it is handed, so a report printed at each one would be a line
         * per keystroke — the same fact said forty times a second, which hides the
         * fact instead of reporting it. The pid is who is waiting; the waiting is
         * what is not a deadlock. */
        for (int i = 0; i < PROC_MAX && input > 0; i++) {
            struct proc *s = &table[i];
            if (s->state != PROC_BLOCKED || s->blocked_on != BLOCK_INPUT ||
                s->in_reported)
                continue;
            s->in_reported = 1;
            serial_write("sched: nothing runnable — pid ");
            serial_write_dec((uint64_t)s->pid);
            serial_write(" asleep until a keystroke wakes it\n");
            break;
        }
    } else if (blocked) {
        serial_write("sched: deadlock — a process is waiting but nothing is runnable\n");
    }

    paging_use_kernel();
    if (mode == SWITCH_EXIT)
        proc_free_space(&table[c]);
    perf_count_ctx(perf_rdtsc() - sw_t0);
    current = -1;
    proc_publish_current();
    gdt_set_irq_stack_top(gdt_boot_stack_top());
    user_exit_to_kernel_cpu(sched_cpu());
}

void proc_yield(struct syscall_frame *f)
{
    if (current < 0) {
        /* Not under the scheduler: nothing to switch to, so just report
         * success rather than leaving the call number in rax. */
        f->rax = 0;
        return;
    }
    sched_switch(f, SWITCH_YIELD, 0);
}

/* Syscall 138: cooperative handoff that does not count against the visit's
 * WC_VISIT_SLICES budget. Same state transition as a normal yield, so the
 * peer is picked by the normal scheduler; only the idle-loop return is
 * skipped. */
void proc_yield_pure(struct syscall_frame *f)
{
    if (current < 0) {
        f->rax = 0;
        return;
    }
    sched_switch(f, SWITCH_YIELD_PURE, 0);
}

/* Timer-driven preemption — the step beyond the cooperative switch.
 *
 * A tick that lands on a ring-3 process interrupts it mid-instruction, and the
 * IRQ stub has just saved a frame that is layout-identical to the one a syscall
 * saves (same GPR order, and a privilege change pushed user_rsp/user_ss just
 * like int 0x80 does). So the same move works: retire the *running* process by
 * saving this frame and marking it READY, then resume another runnable one by
 * loading its CR3 and copying its frame over the one on the stack; the stub's
 * pop + iretq then returns into *that* process. Nothing here frees memory or
 * touches the exit path — a preempted process stays fully alive.
 *
 * If the interrupted context is the kernel (RPL != 3), the scheduler is not
 * driving the CPU, or this is the only runnable process, we change nothing and
 * return 0 so the caller just goes back to the same process. We run with IF
 * clear (IRQ0 is an 0x8E interrupt gate), so no second tick re-enters here. */
int proc_timer_preempt(struct syscall_frame *f)
{
    if (!sched_active || current < 0 || (f->cs & 3) != 3)
        return 0;

    int c = current;
    table[c].ctx = *f;
    PROC_SET_STATE(&table[c], PROC_READY);
    table[c].wait_ticks = 0;
    table[c].cpu_ticks++;
    smp_busy_tick(sched_cpu());
    table[c].vruntime += VRUN_SCALE / proc_weight(table[c].priority);

    /* The CPU budget: a runaway compute loop is charged one tick per timer
     * interrupt it survives. Once it crosses the per-task cap it is retired
     * through the ordinary exit arm with -SIGKILL, so its parent reaps it and
     * the machine keeps running. */
    if (table[c].cpu_ticks >= PROC_CPU_LIMIT_TICKS) {
        serial_write("proc: pid ");
        serial_write_dec((uint64_t)table[c].pid);
        serial_write(" exceeded the per-process CPU limit (");
        serial_write_dec((uint64_t)PROC_CPU_LIMIT_TICKS);
        serial_write(" ticks) - killed\n");
        kerror("proc: pid %d (%s) exceeded CPU limit %llu ticks",
               table[c].pid, table[c].name,
               (unsigned long long)table[c].cpu_ticks);
        sched_switch(f, SWITCH_EXIT, -SIGKILL);
        return 1;
    }

    /* The budget check here is what makes the release true for a process that
     * never calls sched_yield: the tick is its only hand-off point, so once the
     * visit has spent its slices the CPU goes back to the idle loop — leaving
     * this process READY and fully alive (nobody exits on a preempt, so nothing
     * is freed) — to repaint before resuming it on the next visit. Without this
     * the compositor would still freeze behind a compute loop. */
    int budget_hit = (sched_idle_driven && ++visit_slices >= WC_VISIT_SLICES);

    /* Priority quantum: decrement this tick's slice. A runnable task from a
     * higher scheduling level preempts at once; a same-or-lower level task can
     * only take over once the current quantum is spent. This keeps a spinning
     * low-priority program from freezing the desktop and keyboard while still
     * letting every level make progress. */
    int psig = proc_signal_check_current(f);
    if (psig > 0) {
        sched_switch(f, SWITCH_EXIT, -psig);
        return 1;
    }
    if (psig < 0)
        table[c].ctx = *f;

    if (table[c].slice_left > 0)
        table[c].slice_left--;
    int starve = -1;
    uint32_t starve_wait = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (i == c || p->state != PROC_READY)
            continue;
        if (p->wait_ticks < 0xFFFFFFFFu)
            p->wait_ticks++;
        if (p->wait_ticks >= PROC_STARVE_TICKS && p->wait_ticks > starve_wait) {
            starve = i;
            starve_wait = p->wait_ticks;
        }
    }
    int n = pick_ready_excluding(rr, c);
    if (n >= 0 && !table[n].wake_boost) {
        int cur_level = sched_level(table[c].priority);
        int new_level = sched_level(table[n].priority);
        /* Equal level (0.1.887): the current tick already charged c a full
         * slice of virtual time, so a peer at the same level with a lower
         * vruntime takes over now instead of waiting for the 4-tick quantum
         * to run out. Holding the whole quantum made the shares bursty: each
         * visit got a 4/2 split and one partial burst at a visit boundary
         * was a 4-tick error, which is how multitask reported 10 vs 14 ticks
         * over 80 guest ticks. At tick granularity weighted-fair vruntime
         * alternates exactly, and a stronger level still preempts at once
         * (new_level < cur_level) while a weaker one still waits its turn. */
        if (cur_level != new_level &&
            sched_keep_current(cur_level, new_level, table[c].slice_left))
            n = -1;                 /* current keeps the CPU for its quantum */
    }
    /* Starvation guard (v0.1.786): a READY task that has waited
     * PROC_STARVE_TICKS ticks takes the CPU even if the current task is on a
     * higher level and still owns its quantum. Weighted-fair vruntime already
     * guarantees progress; this hard cap bounds the wait to 40 ms. */
    /* Only break a hold by the current task. When the normal policy already
     * picked another READY task (n >= 0), weighted fairness (vruntime)
     * decides; the guard overriding that choice skewed equal-priority tasks
     * (scenario multitask: 10 vs 14 ticks over 80). */
    if (budget_hit) {
        /* 0.1.953 : servir un reveil frais avant de rendre la main au repos. */
        int boosted = -1;
        if (n >= 0 && table[n].wake_boost)
            boosted = n;
        if (boosted < 0)
            boosted = pick_wake_boost_excluding(rr, c);
        if (boosted < 0)
            sched_unwind_to_idle(-1);
        n = boosted;
        visit_slices = WC_VISIT_SLICES - 1;
    }
    if (starve >= 0 && n < 0) {
        n = starve;
        if (starve_reports < 8) {
            starve_reports++;
            serial_write("proc: starvation guard switched to pid ");
            serial_write_dec((uint64_t)table[n].pid);
            serial_write(" waited ");
            serial_write_dec((uint64_t)starve_wait);
            serial_write(" ticks\n");
        }
    }
    if (n < 0) {
        /* Nobody else to run (or the quantum still holds): give c its RUNNING
         * state back. With no competitor, refill the quantum so a later
         * arrival does not preempt instantly on a stale zero slice. */
        if (table[c].slice_left <= 0)
            table[c].slice_left = proc_quantum_ticks(table[c].priority);
        table[c].cpu = sched_cpu();
        PROC_SET_STATE(&table[c], PROC_RUNNING);
        return 0;
    }

    struct proc *q = &table[n];
    current = n;
    q->cpu = sched_cpu();
    proc_publish_current();
    PROC_SET_STATE(q, PROC_RUNNING);
    wake_account(q);
    q->slice_left = proc_quantum_ticks(q->priority);
    q->wait_ticks = 0;
    rr = (n + 1) % PROC_MAX;
    gdt_set_irq_stack_top(q->kstack_top ? q->kstack_top : gdt_boot_stack_top());
    paging_set_working((uint64_t *)(uintptr_t)q->p4_virt);
    paging_switch(q->cr3);
    fpu_set_ts();   /* l'etat FPU de q sera charge a son premier #NM */
    *f = q->ctx;
    wakeup_deliver(q, f);
    return 1;
}

void proc_exit(struct syscall_frame *f, int code)
{
    if (current < 0) {
        /* Not under the scheduler: behave like the single-program path. */
        extern void usermode_exit(int code) __attribute__((noreturn));
        usermode_exit(code);
    }
    sched_switch(f, SWITCH_EXIT, code);
}

/* A ring-3 CPU exception ended the running program (v0.1.68).
 *
 * The exception handler has already printed the CPU's own view - vector, error
 * code, CR2 for a page fault, every register - so this function adds the one
 * thing only the process table knows: *which program* paid, and what its ending
 * means to whoever waits for it. Then it takes the ordinary exit arm. That is
 * the whole trick, and it is deliberate: a program that touched a bad pointer
 * and a program that called exit(-SIGSEGV) leave the table in exactly the same
 * shape, so a parent's wait(), the shell's reap line, adoption and the idle
 * loop's cleanup need no second code path. Nothing here tries to "recover" the
 * program: there is no signal handler, no retry, no instruction to skip. The
 * process is gone, and that is the recovery.
 *
 * `f` is the faulting frame the stub built. For a ring-3 fault it carries the
 * pushed user rsp/ss, so sched_switch() can copy it into the slot and rewrite
 * it for the next process without any special case. When the scheduler is not
 * driving the CPU (the boot self-check's single-program run owns no slot), the
 * only thing to unwind is the excursion itself, and usermode_fault() does that.
 *
 * Returns only into the stub's epilogue; there is no path back to the faulting
 * instruction by design. */
void proc_fault_exit(struct syscall_frame *f, int sig, uint64_t cr2, int vector)
{
    if (current < 0 || table[current].state != PROC_RUNNING) {
        kerror("FAULT usermode vector %d sig %d cr2 %p rip %p",
               vector, sig, (void *)(uintptr_t)cr2,
               (void *)(uintptr_t)f->rip);
        usermode_fault(-sig);      /* does not return */
    }

    struct proc *p = &table[current];
    kerror("FAULT pid %d (%s) vector %d sig %d cr2 %p rip %p",
           p->pid, p->name, vector, sig,
           (void *)(uintptr_t)cr2, (void *)(uintptr_t)f->rip);
    serial_write("proc: pid ");
    serial_write_dec((uint64_t)p->pid);
    serial_write(" ");
    serial_write(p->name);
    serial_write(" faulted at ");
    serial_write_hex(cr2);
    serial_write(", rip " );
    serial_write_hex(f->rip);
    serial_write(" - killed with signal " );
    serial_write_dec((uint64_t)sig);
    serial_write(" (code -");
    serial_write_dec((uint64_t)sig);
    serial_write(")\n");
    serial_write("proc: the fault belongs to one program - the machine keeps running\n");

    sched_switch(f, SWITCH_EXIT, -sig);
}

/* wait(int *code_out) — the blocking half, and the only way a zombie dies.
 *
 * Three honest answers, in this order:
 *
 * 1. A child already EXITED (a zombie: memory returned at exit, table slot
 *    kept precisely for this moment): hand its pid and exit code back, reap
 *    the slot to FREE, and return without switching. Same-turn reaps matter —
 *    the parent's first wait after the wake-up still has a second child's
 *    zombie to take, and a real Unix behaves exactly the same way. The zombie
 *    whose death *woke* this call is not on this list: it was retired by
 *    wake_parent() when it planted the pid and the code, so the slot is already
 *    FREE by the time the parent resumes.
 * 2. No zombie but a live child (READY/RUNNING/BLOCKED): save this frame the
 *    way yield does, go BLOCKED, and switch. The call "returns" when a child
 *    exits — sched_switch plants the pid in ctx.rax and stages the code for
 *    wakeup_deliver() to write once this process's CR3 is live again.
 * 3. No children at all: -WC_ECHILD, because wait() is not a sleep timer.
 *
 * The uout pointer is validated here against *this* process's page tables (we
 * run under its CR3) and again at delivery, under the same one later. */
int proc_wait(struct syscall_frame *f, uint64_t uout)
{
    if (!sched_active || current < 0)
        return WC_ECHILD;          /* wait() outside the scheduler cannot block */

    struct proc *p = &table[current];

    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *z = &table[i];
        if (z->state == PROC_EXITED && z->parent == p->pid) {
            int pid = z->pid, code = z->exit_code;
            if (uout != 0) {
                if (!user_write_ok(uout, sizeof code))
                    return WC_EFAULT;
                memcpy((void *)(uintptr_t)uout, &code, sizeof code);
            }
            PROC_SET_STATE(z, PROC_FREE);
            z->parent = 0;
            z->wait_out = 0;
            z->wake_pending = 0;
            return pid;
        }
    }

    int live = 0;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].parent == p->pid &&
            (table[i].state == PROC_READY ||
             table[i].state == PROC_RUNNING ||
             table[i].state == PROC_BLOCKED))
            live = 1;
    if (!live)
        return WC_ECHILD;

    if (uout != 0 && !user_write_ok(uout, sizeof(int)))
        return WC_EFAULT;
    p->wait_out = uout;
    p->wait_pid = 0;
    p->blocked_on = BLOCK_CHILD;
    sched_switch(f, SWITCH_BLOCK, 0);
    /* sched_switch replaced *f with another process's context. */
    return PROC_SWITCHED;
}

int proc_waitpid(struct syscall_frame *f, int pid, uint64_t uout, int options)
{
    if (!sched_active || current < 0)
        return WC_ECHILD;
    struct proc *p = &table[current];
    int filter;
    if (pid == 0)
        filter = p->pgid > 0 ? -p->pgid : 0;
    else if (pid == -1)
        filter = 0;
    else
        filter = pid;

    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *z = &table[i];
        if (z->parent != p->pid || !wait_filter_matches(filter, z))
            continue;
        if (z->state == PROC_STOPPED && (options & WC_WUNTRACED) &&
            !z->stop_reported) {
            int code = WC_WAIT_STOPPED | (z->stop_sig & 0xFF);
            if (uout != 0) {
                if (!user_write_ok(uout, sizeof code))
                    return WC_EFAULT;
                memcpy((void *)(uintptr_t)uout, &code, sizeof code);
            }
            z->stop_reported = 1;
            return z->pid;
        }
        if ((options & WC_WCONTINUED) && z->cont_reported) {
            int code = WC_WAIT_CONTINUED | (SIGCONT & 0xFF);
            if (uout != 0) {
                if (!user_write_ok(uout, sizeof code))
                    return WC_EFAULT;
                memcpy((void *)(uintptr_t)uout, &code, sizeof code);
            }
            z->cont_reported = 0;
            return z->pid;
        }
        if (z->state != PROC_EXITED)
            continue;
        int zpid = z->pid, code = z->exit_code;
        if (uout != 0) {
            if (!user_write_ok(uout, sizeof code))
                return WC_EFAULT;
            memcpy((void *)(uintptr_t)uout, &code, sizeof code);
        }
        PROC_SET_STATE(z, PROC_FREE);
        z->parent = 0;
        z->wait_out = 0;
        z->wake_pending = 0;
        return zpid;
    }

    int live = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *c = &table[i];
        if (c->parent != p->pid || !wait_filter_matches(filter, c))
            continue;
        if (c->state == PROC_READY || c->state == PROC_RUNNING ||
            c->state == PROC_BLOCKED || c->state == PROC_STOPPED)
            live = 1;
    }
    if (!live)
        return WC_ECHILD;
    if (options & WC_WNOHANG)
        return 0;
    if (uout != 0 && !user_write_ok(uout, sizeof(int)))
        return WC_EFAULT;
    p->wait_out = uout;
    p->wait_pid = filter;
    p->blocked_on = BLOCK_CHILD;
    sched_switch(f, SWITCH_BLOCK, 0);
    return PROC_SWITCHED;
}

/* --- process groups and the terminal foreground job (v0.1.489) --------- */
static int tty_fg_pgid;

void proc_tty_set_fg(int pgid)
{
    tty_fg_pgid = pgid > 0 ? pgid : 0;
}

int proc_tty_get_fg(void)
{
    return tty_fg_pgid;
}

int proc_pgid_of_pid(int pid)
{
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == pid && pid > 0)
            return table[i].pgid;
    return 0;
}

uint32_t proc_uid_of_pid(int pid)
{
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == pid && pid > 0)
            return table[i].uid;
    return 0;
}

uint32_t proc_gid_of_pid(int pid)
{
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == pid && pid > 0)
            return table[i].gid;
    return 0;
}

int proc_setpgid(int pid, int pgid)
{
    if (!sched_active || current < 0)
        return WC_EPERM;
    struct proc *cur = &table[current];
    int target = pid == 0 ? cur->pid : pid;
    struct proc *t = NULL;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == target)
            t = &table[i];
    if (t == NULL || t->state == PROC_KERNEL)
        return WC_ESRCH;
    if (target != cur->pid && t->parent != cur->pid)
        return WC_EPERM;
    int newpg = pgid == 0 ? target : pgid;
    if (newpg <= 0 || newpg >= 0x7FFFFFFF)
        return WC_EINVAL;
    t->pgid = newpg;
    return 0;
}

int proc_getpgid(int pid)
{
    if (!sched_active || current < 0)
        return WC_ESRCH;
    int target = pid == 0 ? table[current].pid : pid;
    struct proc *t = NULL;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == target)
            t = &table[i];
    if (t == NULL)
        return WC_ESRCH;
    return t->pgid;
}

int proc_signal_group(int pgid, int sig)
{
    if (!sched_active || current < 0 || pgid <= 0)
        return WC_EINVAL;
    int pids[PROC_MAX];
    int n = 0;
    int self = table[current].pid;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *v = &table[i];
        if (v->state == PROC_FREE || v->state == PROC_EXITED ||
            v->state == PROC_KERNEL || v->pid == self)
            continue;
        if (v->pgid == pgid)
            pids[n++] = v->pid;
    }
    int killed = 0;
    for (int i = 0; i < n; i++)
        if (proc_kill(pids[i], sig, NULL) == 0)
            killed++;
    serial_write("proc: signal ");
    serial_write_dec((uint64_t)sig);
    serial_write(" to group ");
    serial_write_dec((uint64_t)pgid);
    serial_write(" killed ");
    serial_write_dec((uint64_t)killed);
    serial_write("\n");
    return killed > 0 ? 0 : WC_ESRCH;
}

/* --- read(0): the keyboard, from ring 3 -----------------------------------
 * The claim this exists to make is the one every earlier release had to refuse:
 * a program can ask for a keystroke and *wait* for one. Waiting matters more
 * than the reading — a poll loop gives up or burns the slice budget, and an
 * editor built on giving up is not an editor — so an empty keyboard puts this
 * process to sleep through the same switch wait() uses, and the idle loop that
 * queues the byte is what wakes it.
 *
 * The read also *claims*: the caller becomes the keyboard's owner, and it keeps
 * the keys only while the window manager says its window is on top (see
 * desktop_key_pid(), the other half of the rule). That is what lets the shell
 * hand the keyboard over without handing it over for good, and what makes the
 * command line come back the moment the program that took it is gone.
 *
 * The claim moving is not silent: the process that held it and was asleep on a
 * keystroke is woken with a zero-byte answer, so it can say so instead of
 * sleeping on a keyboard somebody else is now holding.
 *
 * Runs only under the scheduler. A process is a table slot or it is nothing, and
 * `current < 0` (the boot demos' single-program path, the VFS self-check) has no
 * slot to put to sleep, so it keeps the -ENOSYS it has always answered. */
/* Give the keyboard claim to `p` and wake whoever held it before with a
 * zero-byte read, so the old owner can say it lost the keys instead of
 * sleeping on a keyboard somebody else now holds. */
static void proc_keyboard_claim(struct proc *p)
{
    int prev = keyboard_owner();
    if (prev == p->pid)
        return;
    keyboard_own(p->pid);
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *o = &table[i];
        if (o->pid != prev || o->state != PROC_BLOCKED ||
            o->blocked_on != BLOCK_INPUT)
            continue;
        o->in_ready = 2;
        o->blocked_on = BLOCK_NONE;
        PROC_SET_STATE(o, PROC_READY);
        wake_mark(o);
        serial_write("proc: pid ");
        serial_write_dec((uint64_t)prev);
        serial_write(" lost the keyboard to pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write("\n");
    }
}

/* The focused window may change while its reader is already asleep in read(0):
 * the read happened when that window was on top, then the user clicked another
 * window away and back. Without this transfer the sleeping reader would never
 * receive another byte, because the idle loop only routes keys to the pid the
 * window manager names and only when that pid owns the keyboard. */
void proc_input_focus(int pid)
{
    if (pid <= 0 || keyboard_owner() == pid)
        return;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->pid != pid)
            continue;
        if (p->state == PROC_BLOCKED && p->blocked_on == BLOCK_INPUT)
            proc_keyboard_claim(p);
        return;
    }
}

void proc_input_read(struct syscall_frame *f, uint64_t ubuf, uint64_t len)
{
    if (current < 0) {
        f->rax = (uint64_t)WC_ENOSYS;
        return;
    }
    if (ubuf == 0 || len == 0) {
        f->rax = 0;
        return;
    }

    struct proc *p = &table[current];
    int target = desktop_key_pid();
    /* Only the focused program window may claim the keyboard. A background
     * window that calls read(0) used to take ownership unconditionally: the
     * idle loop then saw focused != owner and sent every keystroke to the
     * shell instead, so the focused window lost its typing until somebody
     * clicked it again. A background reader hands the claim back and sleeps
     * instead; proc_input_focus() gives it the keyboard when its window comes
     * back to the front. */
    if (target != p->pid) {
        if (keyboard_owner() == p->pid)
            keyboard_own(0);
        p->in_buf = ubuf;
        p->in_len = len;
        p->in_ready = 0;
        p->blocked_on = BLOCK_INPUT;
        sched_switch(f, SWITCH_BLOCK, 0);
        return;
    }
    if (keyboard_owner() != p->pid)
        proc_keyboard_claim(p);

    int n = keyboard_pop(p->pid, (void *)(uintptr_t)ubuf,
                         (int)(len > 4096ULL ? 4096ULL : len));
    if (n > 0) {
        f->rax = (uint64_t)n;
        return;
    }

    p->in_buf = ubuf;
    p->in_len = len;
    p->in_ready = 0;
    p->blocked_on = BLOCK_INPUT;
    sched_switch(f, SWITCH_BLOCK, 0);
    /* the switch never returns to this frame */
}

void proc_input_nonblock(struct syscall_frame *f, uint64_t ubuf, uint64_t len)
{
    if (current < 0) {
        f->rax = (uint64_t)WC_ENOSYS;
        return;
    }
    if (ubuf == 0 || len == 0) {
        f->rax = 0;
        return;
    }
    struct proc *p = &table[current];
    /* A polling reader (vidplay's read_nb loop) never blocks in read(0), but
     * it still has to ask for the keyboard so the idle loop routes focused
     * keystrokes to it instead of the shell. Only the focused window may own
     * it; a background poller reads nothing rather than stealing the claim. */
    if (desktop_key_pid() == p->pid && keyboard_owner() != p->pid)
        proc_keyboard_claim(p);
    int n = keyboard_pop(p->pid, (void *)(uintptr_t)ubuf,
                         (int)(len > 4096ULL ? 4096ULL : len));
    f->rax = n > 0 ? (uint64_t)n : 0;
}

/* A keystroke landed in `pid`'s ring: it has something to read now, so it is
 * runnable again. Only a process asleep *on input* is touched here — a parent
 * asleep in wait() must not be woken by typing, or it would come back believing
 * a child had died. The byte count is not planted either: wakeup_deliver()
 * counts what is queued at the moment the reader is really resumed, which may be
 * after more keys have arrived. */
void proc_input_wake(int pid)
{
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->pid != pid)
            continue;
        if (p->state == PROC_BLOCKED && p->blocked_on == BLOCK_INPUT) {
            p->blocked_on = BLOCK_NONE;
            p->in_ready = 1;
            p->vruntime = proc_min_vtime();
            PROC_SET_STATE(p, PROC_READY);
            wake_mark(p);
        }
        break;
    }
    proc_poll_notify();
}

/* kill(pid, SIGKILL) — one process ending another, and the reason the process
 * table has to be reachable *from* ring 3 rather than only driven by the kernel.
 *
 * The kill is synchronous, and the reason it can be is worth stating: the killer
 * is the running process, so any other target is by definition NOT on the CPU —
 * it is READY or BLOCKED, holding a saved frame and an address space no CR3
 * points at. So the kernel can retire it where it stands, exactly as an exiting
 * process retires itself (give the memory back, mark the slot EXITED with the
 * code -SIGKILL, wake its parent) without touching a trap frame at all. Two
 * alternatives were rejected on purpose: deferring death to the victim's next
 * syscall needs an "owed" flag and leaves a compute loop unkillable, and killing
 * a *running* process asynchronously means surgery on the tick's frame. Neither
 * is necessary here, so neither is done.
 *
 * Killing yourself is the one case that is not in-place: it goes through the
 * exit arm of the switch, so it does not return.
 *
 * A victim's own children are not killed with it, and they are not left ownerless
 * either: proc_adopt_children() places them with the adopter before the victim's
 * parent is told, which is what makes an exit code that nobody was going to read
 * into one the shell reaps and prints. A kill that ends a parent is therefore not
 * an excuse for losing a grandchild — see the adoption block above. */
int proc_kill(int pid, int sig, struct syscall_frame *f)
{
    if (!sched_active || current < 0)
        return WC_EPERM;        /* no table to kill from outside the scheduler */
    if (sig < 1 || sig > 31)
        return WC_EINVAL;

    int t = -1;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_FREE && table[i].pid == pid) {
            t = i;
            break;
        }
    }
    if (t < 0 || table[t].state == PROC_EXITED)
        return WC_ESRCH;
    if (table[t].state == PROC_KERNEL) {
        serial_write("proc: refused to kill pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" (the shell owns it)\n");
        return WC_EPERM;
    }

    struct proc *v = &table[t];
    uint64_t bit = WC_KILL_BIT(sig);
    if (sig == SIGCONT) {
        if (v->state == PROC_STOPPED) {
            PROC_SET_STATE(v, PROC_READY);
            v->stop_reported = 0;
            v->cont_reported = 1;
            v->vruntime = proc_min_vtime();
            wake_mark(v);
        }
        v->sig_pending &= ~WC_KILL_BIT(SIGSTOP);
        v->sig_pending &= ~WC_KILL_BIT(SIGTSTP);
        return 0;
    }
    if ((sig == SIGSTOP || sig == SIGTSTP) &&
        v->sig_handler[sig] == WC_SIG_DFL && !(v->sig_blocked & bit)) {
        if (t != current && v->state != PROC_STOPPED) {
            PROC_SET_STATE(v, PROC_STOPPED);
            v->stop_sig = sig;
            v->stop_reported = 0;
            v->cont_reported = 0;
            wake_parent(t, 0);
        }
        return 0;
    }
    int fatal_default = (v->sig_handler[sig] == WC_SIG_DFL &&
                         sig_default_fatal(sig));
    int waited = (v->sig_wait_mode == 1 && (v->sig_wait_set & bit));
    int immediate = (sig == SIGKILL) ||
                    (!waited && fatal_default && !(v->sig_blocked & bit) &&
                     v->sig_wait_mode != 2);

    if (!immediate) {
        if (v->sig_handler[sig] == WC_SIG_IGN && !waited) {
            v->sig_pending &= ~bit;
            return 0;
        }
        if (fatal_default && !(v->sig_blocked & bit)) {
            /* Default-fatal but target is inside sigsuspend with a mask that
             * leaves it unblocked: queue it so the waiter is interrupted and
             * dies at its next delivery point. */
        }
        proc_sig_notify(v, sig);
        return 0;
    }

    serial_write("proc: killed pid ");
    serial_write_dec((uint64_t)pid);
    serial_write(" (signal ");
    serial_write_dec((uint64_t)sig);
    serial_write(") by pid ");
    serial_write_dec((uint64_t)table[current].pid);
    serial_write("\n");

    if (t == current) {
        sched_switch(f, SWITCH_EXIT, -sig);
        return WC_EPERM;        /* not reached */
    }

    /* Cible en cours d'execution sur un autre coeur: on pose le signal, le
     * tick de ce coeur la fera sortir proprement (pas de liberation de son
     * espace pendant qu'elle tourne). */
    if (v->state == PROC_RUNNING && v->cpu != sched_cpu()) {
        v->sig_pending |= bit;
        v->sig_wait_mode = 0;
        return 0;
    }

    PROC_SET_STATE(v, PROC_EXITED);
    v->exit_code = -sig;
    record_exit(v->pid, -sig);
    v->wait_out = 0;
    v->wake_pending = 0;
    proc_release_keys(v);
    proc_free_space(v);
    proc_adopt_children(t);
    wake_parent(t, -sig);
    return 0;
}

int proc_current_pid(void)
{
    return current >= 0 ? table[current].pid : 0;
}

/* --- /proc/<pid>/fd and maps exports (v0.1.495) ----------------------- */
static struct proc *proc_by_pid(int pid)
{
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].pid == pid)
            return &table[i];
    return NULL;
}

int proc_fd_list(int pid, int *fds, int cap)
{
    struct proc *p = proc_by_pid(pid);
    if (p == NULL)
        return WC_ESRCH;
    if (fds == NULL || cap <= 0)
        return 0;
    int n = 0;
    if (p->state == PROC_EXITED)
        return 0;
    for (int i = 0; i < PROC_FD_MAX && n < cap; i++)
        if (p->fds[i].kind != PFD_FREE)
            fds[n++] = i;
    return n;
}

int proc_fd_target(int pid, int fd, char *out, unsigned cap)
{
    struct proc *p = proc_by_pid(pid);
    if (p == NULL)
        return WC_ESRCH;
    if (out == NULL || cap == 0)
        return WC_EINVAL;
    if (p->state == PROC_EXITED)
        return WC_EBADF;
    struct pfd *pf = fds_get(p->fds, fd);
    if (pf == NULL)
        return WC_EBADF;
    char tmp[160];
    tmp[0] = '\0';
    if (pf->kind == PFD_CONSOLE) {
        small_copy(tmp, sizeof tmp, "/dev/console");
    } else if (pf->kind == PFD_PIPE_R || pf->kind == PFD_PIPE_W) {
        small_copy(tmp, sizeof tmp, "pipe:[");
        unsigned l = (unsigned)strlen(tmp);
        char num[16];
        int k = 0;
        unsigned v = (unsigned)pf->arg;
        if (v == 0) num[k++] = '0';
        while (v > 0) { num[k++] = (char)('0' + v % 10); v /= 10; }
        while (k > 0 && l + 1 < sizeof tmp) tmp[l++] = num[--k];
        if (l + 1 < sizeof tmp) tmp[l++] = ']';
        tmp[l] = '\0';
    } else if (pf->kind == PFD_VFS) {
        if (vfs_describe_fd(pf->arg, tmp, sizeof tmp) < 0)
            small_copy(tmp, sizeof tmp, "file");
    } else {
        small_copy(tmp, sizeof tmp, "unknown");
    }
    unsigned l = (unsigned)strlen(tmp);
    if (l >= cap) l = cap - 1;
    memcpy(out, tmp, l);
    out[l] = '\0';
    return (int)l;
}

static void maps_put(char *out, unsigned cap, unsigned *n, const char *s)
{
    while (*s && *n + 1 < cap)
        out[(*n)++] = *s++;
    out[*n] = '\0';
}
static void maps_hex(char *out, unsigned cap, unsigned *n, uint64_t v)
{
    char d[20];
    int k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0) { d[k++] = "0123456789abcdef"[v & 15]; v >>= 4; }
    while (k > 0 && *n + 1 < cap) out[(*n)++] = d[--k];
    out[*n] = '\0';
}
int proc_pid_maps(int pid, char *out, unsigned cap)
{
    struct proc *p = proc_by_pid(pid);
    if (p == NULL)
        return WC_ESRCH;
    if (out == NULL || cap == 0)
        return WC_EINVAL;
    unsigned n = 0;
    out[0] = '\0';
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t e = v->start + v->pages * 0x1000ULL;
        maps_hex(out, cap, &n, v->start);
        maps_put(out, cap, &n, "-");
        maps_hex(out, cap, &n, e);
        maps_put(out, cap, &n, " ");
        char perm[5];
        perm[0] = (v->prot & WC_PROT_READ) ? 'r' : '-';
        perm[1] = (v->prot & WC_PROT_WRITE) ? 'w' : '-';
        perm[2] = (v->prot & WC_PROT_EXEC) ? 'x' : '-';
        perm[3] = v->shared ? 's' : 'p';
        perm[4] = '\0';
        maps_put(out, cap, &n, perm);
        maps_put(out, cap, &n, " ");
        maps_hex(out, cap, &n, v->file_off);
        maps_put(out, cap, &n, " 00:00 0 ");
        maps_put(out, cap, &n, v->is_file ? "[file]" : "[anon]");
        maps_put(out, cap, &n, "\n");
    }
    /* Image and stack leaf pages that are not part of a VMA, grouped into
     * contiguous ranges with the same protection. */
    for (unsigned i = 0; i < p->npages; i++) {
        uint64_t va = p->pages[i].va;
        if (proc_find_vma(p, va) != NULL)
            continue;
        int prev = 0;
        for (unsigned j = 0; j < p->npages; j++)
            if (p->pages[j].va + 0x1000ULL == va &&
                proc_find_vma(p, p->pages[j].va) == NULL)
                prev = 1;
        if (prev)
            continue;
        int w = p->pages[i].writable;
        uint64_t end = va + 0x1000ULL;
        for (;;) {
            int found = 0;
            for (unsigned j = 0; j < p->npages; j++) {
                if (p->pages[j].va == end && p->pages[j].writable == w &&
                    !p->pages[j].shared &&
                    proc_find_vma(p, end) == NULL) {
                    found = 1;
                    break;
                }
            }
            if (!found)
                break;
            end += 0x1000ULL;
        }
        maps_hex(out, cap, &n, va);
        maps_put(out, cap, &n, "-");
        maps_hex(out, cap, &n, end);
        maps_put(out, cap, &n, w ? " rw-p 00000000 00:00 0 " : " r-xp 00000000 00:00 0 ");
        if (end > USER_STACK_BOTTOM && va < USER_STACK_TOP)
            maps_put(out, cap, &n, "[stack]");
        else
            maps_put(out, cap, &n, "[image]");
        maps_put(out, cap, &n, "\n");
    }
    return (int)n;
}

int proc_get_info(int pid, struct wc_proc_info *out)
{
    if (out == 0)
        return WC_EINVAL;
    int slot = -1;
    if (pid == 0) {
        if (current >= 0 && table[current].state != PROC_FREE)
            slot = current;
    } else {
        for (int i = 0; i < PROC_MAX; i++) {
            if (table[i].state != PROC_FREE && table[i].pid == pid) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0)
        return WC_ESRCH;
    struct proc *p = &table[slot];
    memset(out, 0, sizeof *out);
    out->pid = p->pid;
    out->ppid = p->parent;
    out->state = p->state;
    out->priority = p->priority;
    out->kstack_peak = p->kstack_peak;
    out->pages = p->npages;
    out->pages_limit = p->mem_limit ? p->mem_limit / 4096ULL
                                    : (uint64_t)PROC_MEM_LIMIT_PAGES;
    out->cpu_ticks = p->cpu_ticks;
    out->cpu_limit = PROC_CPU_LIMIT_TICKS;
    out->kstack_size = PROC_KSTACK_SIZE;
    out->cpu = p->cpu;
    return 0;
}


/* Is this pid still one the scheduler would run? A window asks this once a
 * frame to notice the moment its program stopped. EXITED (a zombie awaiting a
 * wait or this visit's reap) and FREE mean "gone", so a window finalises exactly
 * when the process stops owning a CPU, not when its slot is later recycled. The
 * shell's own slot is never the answer — a launched program is. */
int proc_pid_live(int pid)
{
    if (pid <= 0)
        return 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->pid != pid)
            continue;
        return p->state == PROC_READY || p->state == PROC_RUNNING ||
               p->state == PROC_BLOCKED;
    }
    return 0;
}

/* The exit code a window owes its reader, looked up by the unique pid the window
 * was bound to. Found in the append-only log (which is why it survives the slot
 * being reaped and its exit_code zeroed). 0 = wrote *code_out, -1 = no record
 * (the process never got to EXITED, or the log wrapped past it). */
int proc_exit_status(int pid, int *code_out)
{
    for (unsigned k = 0; k < exit_log_n && k < EXIT_LOG_MAX * 2; k++) {
        unsigned i = (exit_log_n - 1 - k) % EXIT_LOG_MAX;
        if (exit_log[i].pid == pid) {
            if (code_out != NULL)
                *code_out = exit_log[i].code;
            return 0;
        }
    }
    return -1;
}

/* The parent as the table sees it *now*, which is the interesting part: an only
 * child of a program that died answers with the adopter's pid from that moment
 * on, not with the pid it was born under. A program can therefore report, from
 * ring 3, the very re-parenting the kernel performed on its behalf — and a test
 * can require the two numbers to agree across the boundary instead of trusting
 * either side alone. 0 when there is no table entry (the boot self-check's
 * single-program path) or when nothing owns this process (a kernel-started demo). */
int proc_current_ppid(void)
{
    return current >= 0 ? table[current].parent : 0;
}

int proc_scheduler_active(void)
{
    return sched_active;
}

/* Every leftover in the table at the end of a run is a dead end: an EXITED slot
 * nobody was ever the parent of (a boot demo, which the kernel started with no
 * adopter to name), or a BLOCKED sleeper the deadlock report already named.
 * Nobody can reap them — wait() only works from a running process — so without
 * this sweep those slots are burned for the rest of the session, and the boot
 * demos alone (tick, spin, waiter, reaper) would run PROC_MAX dry halfway
 * through. Memory needs no ceremony here: an EXITED slot gave its frames back at
 * exit, a BLOCKED one still holds them and proc_free_space() hands those over.
 * next_pid is deliberately NOT reset: pids are never reused, so a program holding
 * an old pid can never point at a new process by accident.
 *
 * Three slots are handled differently, and each reason is load-bearing. The
 * shell's own entry is not a leftover of this run — it is what starts the next
 * one — so it is skipped entirely. A zombie that an exiting parent handed over by
 * adoption is no longer one of the dead ends above: it arrived here as the
 * shell's child, so the line says what happened ("shell: reaped pid P code C")
 * before the slot is returned. The interactive launches the shell starts now
 * run through the idle-driven visit instead and are named by proc_reap_live();
 * this sweep only still clears the boot demos' leftovers and any orphan they
 * adopted once proc_run_all() unwinds for good. And a slot
 * already retired by the wake that answered it (wake_parent) is simply FREE, so
 * this pass never sees it. Before the shell had a slot this sweep was the only
 * reaper the desktop ever had, and before adoption an orphan reached this point
 * ownerless and was freed in silence — which is the claim that stopped being
 * true, and the reason it is written down here rather than left to the log. */
static void proc_table_sweep(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE || p->state == PROC_KERNEL)
            continue;

        if (shell_pid != 0 && p->state == PROC_EXITED && p->parent == shell_pid) {
            serial_write("shell: reaped pid ");
            serial_write_dec((uint64_t)p->pid);
            serial_write(" code ");
            serial_write_signed(p->exit_code);
            serial_write("\n");
        }

        proc_free_space(p);
        PROC_SET_STATE(p, PROC_FREE);
        p->parent = 0;
        p->wait_out = 0;
        p->wake_pending = 0;
        p->name[0] = '\0';
    }
}

void proc_run_all(void)
{
    int first = pick_ready(0);
    if (first < 0) {
        serial_write("proc: nothing to schedule\n");
        return;
    }

    serial_write("sched: round-robin over the process table\n");
    sched_active = 1;
    current = first;
    table[first].cpu = sched_cpu();
    proc_publish_current();
    PROC_SET_STATE(&table[first], PROC_RUNNING);
    wake_account(&table[first]);
    rr = (first + 1) % PROC_MAX;

    struct proc *p = &table[first];
    gdt_set_irq_stack_top(p->kstack_top ? p->kstack_top : gdt_boot_stack_top());
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    paging_switch(p->cr3);
    if (fx_template_valid) {
        fx_load_area(fx_template);
        p->fx_valid = 1;
        fpu_owner = first;
        fpu_clear_ts();
    }
    usermode_enter(p->ctx.rip, p->ctx.user_rsp, p->ctx.rdi, p->ctx.rsi,
                   p->ctx.rdx);

    /* Reached only when the last process exited and unwound here. */
    sched_active = 0;
    current = -1;
    proc_publish_current();
    gdt_set_irq_stack_top(gdt_boot_stack_top());
    paging_use_kernel();
    proc_table_sweep();
    serial_write("sched: all processes exited\n");
}

/* Le coeur secondaire ne vole des taches qu'apres la fin des demos de boot. */
void proc_smp_sched_enable(void)
{
    sched_boot_serial = 0;
}

/* The last '/' in a stored path, or the start if there is none. proc_create()
 * keeps p->name as the full path (so the spawn line can print it); the reap line
 * wants the bare program name the user actually typed or clicked, and that is
 * what this trims to without copying anything. */
static const char *proc_basename(const char *name)
{
    const char *base = name;
    for (const char *p = name; *p != '\0'; p++)
        if (*p == '/')
            base = p + 1;
    return base;
}

/* Hand the CPU back to the idle loop, leaving the current process exactly where
 * it stands. Unlike the synchronous end-of-run unwind this frees nothing that is
 * still alive: the process stays READY (or BLOCKED waiting for a child that will
 * run on a later visit) and simply stops owning the CPU while the compositor
 * paints. `free_idx` is the slot a just-exited process left behind — an EXITED
 * slot owns memory worth returning now, exactly as the successor path returns it
 * — and its state is left EXITED so proc_reap_live() can still name it once we
 * are back in the kernel; pass -1 when nobody exited. paging_use_kernel() runs
 * first because `free_idx`'s page tables cannot be freed while its CR3 is live. */
static void sched_unwind_to_idle(int free_idx)
{
    /* Etat FPU paresseux : s'il est vivant dans le CPU, fpu_owner pointe
     * encore current et sera sauve au prochain #NM d'une autre tache. */
    current = -1;
    proc_publish_current();
    gdt_set_irq_stack_top(gdt_boot_stack_top());
    paging_use_kernel();
    if (free_idx >= 0)
        proc_free_space(&table[free_idx]);
    user_exit_to_kernel_cpu(sched_cpu());
}

/* Reap what a visit left finished: only the shell's own EXITED children. A
 * zombie still owned by a *running* parent is deliberately not touched — that
 * parent has a wait() that names it and must collect it itself, and stealing it
 * here would answer a wait() that had not asked. This is the async twin of the
 * tail of proc_table_sweep, and it carries the same promise the synchronous
 * launch path used to make right where the program ended: the code comes back,
 * signed, through "shell: <name> exited with C". Emitting it here rather than in
 * launch() is what lets launch() return while the process is still running. */
static void proc_reap_live(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state != PROC_EXITED || p->parent != shell_pid)
            continue;

        const char *base = proc_basename(p->name);
        serial_write("shell: reaped pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" code ");
        serial_write_signed(p->exit_code);
        serial_write("\n");
        serial_write("shell: ");
        serial_write(base);
        serial_write(" ran and returned\n");
        serial_write("shell: ");
        serial_write(base);
        serial_write(" exited with ");
        serial_write_signed(p->exit_code);
        serial_write("\n");

        /* And the shell remembers it, because cmd's %ERRORLEVEL% is exactly this
         * number: the code of the last program that finished. Handing it over here
         * is why the reference can answer on the next line typed. */
        if (!shell_errorlevel_held())
            shell_set_errorlevel(p->exit_code);

        proc_free_space(p);
        PROC_SET_STATE(p, PROC_FREE);
        p->parent = 0;
        p->wait_out = 0;
        p->wake_pending = 0;
        p->name[0] = '\0';
    }
}

int proc_live_count(void)
{
    int n = 0;
    for (int i = 0; i < PROC_MAX; i++)
        if (table[i].state != PROC_FREE && table[i].state != PROC_KERNEL)
            n++;
    return n;
}

int proc_list(struct proc_info *out, int cap)
{
    if (out == NULL || cap <= 0)
        return 0;
    int n = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state == PROC_FREE)
            continue;
        if (n >= cap)
            break;
        out[n].pid = table[i].pid;
        out[n].state = table[i].state;
        out[n].parent = table[i].parent;
        const char *src = proc_basename(table[i].name);
        int j = 0;
        while (j < PROC_NAME_MAX - 1 && src[j] != '\0') {
            out[n].name[j] = src[j];
            j++;
        }
        out[n].name[j] = '\0';
        if (out[n].name[0] == '\0') {
            const char *fallback = (table[i].state == PROC_KERNEL) ? "kernel" : "process";
            int k = 0;
            while (k < PROC_NAME_MAX - 1 && fallback[k] != '\0') {
                out[n].name[k] = fallback[k];
                k++;
            }
            out[n].name[k] = '\0';
        }
        out[n].mem_bytes = (uint64_t)table[i].npages * 4096ULL +
                           (uint64_t)table[i].ntables * 4096ULL;
        out[n].priority = table[i].priority;
        out[n].cpu_ticks = table[i].cpu_ticks;
        out[n].cpu = table[i].cpu;
        out[n].kstack_peak = table[i].kstack_peak;
        out[n].kstack_overflow = table[i].kstack_overflow;
        out[n].kstack_base = table[i].kstack_base;
        out[n].kstack_top = table[i].kstack_top;
        out[n].cr3 = table[i].cr3;
        out[n].npages = table[i].npages;
        out[n].ntables = table[i].ntables;
        n++;
    }
    return n;
}

/* Place a program in the table as the shell's child and return its pid, without
 * running it. The difference from the old synchronous launch is the whole point
 * of the release: this call returns while the process is still about to work, so
 * the idle loop that called it stays free to repaint. Nothing here enters ring 3
 * — that is proc_sched_visit()'s job, one bounded slice at a time. */
int proc_spawn_async(const char *path, int argc, const char *const *argv,
                     int *pid_out)
{
    return proc_spawn_async_prio(path, argc, argv, pid_out, PROC_PRIO_DEFAULT);
}

int proc_spawn_async_prio(const char *path, int argc, const char *const *argv,
                          int *pid_out, int priority)
{
    if (pid_out != NULL)
        *pid_out = 0;
    if (proc_shell_start() == 0)
        return -1;
    if (sched_active || current >= 0) {
        /* Only the idle loop launches. A visit is already driving the CPU, and a
         * second entry would collide on the one kernel anchor slot the switch
         * unwinds to — the same reason a process is not allowed to start a
         * shell session. */
        serial_write("proc: cannot launch while the scheduler drives the CPU\n");
        return -1;
    }

    adopt_pid = shell_pid;
    int pid = proc_create(path, argc, argv, priority);
    adopt_pid = 0;
    if (pid < 0)
        return -1;

    if (pid_out != NULL)
        *pid_out = pid;
    return 0;
}

/* One bounded slice of the scheduler, entered from the idle loop. This is the
 * resumable counterpart to proc_run_all(): instead of running the live set to
 * empty and tearing the table down, it starts the next READY process from its
 * saved frame and returns as soon as the slice budget is spent (see the switch
 * and preempt paths) or there is nothing runnable at all. Returning does not
 * disturb a running program — it stays READY and resumes where it stopped on the
 * next visit. The sweep is NOT called here; only finished processes are reaped,
 * by proc_reap_live(). */
void proc_sched_visit(void)
{
    if (sched_cpu() != 0 && sched_boot_serial)
        return;
    int first = pick_ready(rr);
    if (first < 0) {
        /* Nothing runnable right now, but a visit is cheap and this is how a
         * just-exited orphan gets reaped when its group has no READY member
         * left to notice it. Reap and go; live-but-blocked processes stay
         * untouched for a later visit. If a sleeper is waiting on a timer and
         * the shell is driving us in a tight loop, sleep until the next tick so
         * a foreground `sleep` or `fg` does not burn the loop guard in a blink. */
        if (sched_cpu() == 0) proc_reap_live();
        int sleepers = 0;
        for (int i = 0; i < PROC_MAX; i++)
            if (table[i].state == PROC_BLOCKED &&
                (table[i].blocked_on == BLOCK_SLEEP ||
                 (table[i].blocked_on == BLOCK_POLL && table[i].poll_armed)))
                sleepers = 1;
        if (sleepers)
            __asm__ volatile("sti; hlt" : : : "memory");
        return;
    }

    sched_active = 1;
    sched_idle_driven = 1;
    visit_slices = 0;

    current = first;
    struct proc *p = &table[first];
    p->cpu = sched_cpu();
    proc_publish_current();
    PROC_SET_STATE(p, PROC_RUNNING);
    wake_account(p);
    p->slice_left = proc_quantum_ticks(p->priority);
    p->wait_ticks = 0;
    rr = (first + 1) % PROC_MAX;

    gdt_set_irq_stack_top(p->kstack_top ? p->kstack_top : gdt_boot_stack_top());
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    paging_switch(p->cr3);
    /* The answer a woken process is owed has to be written here too, not only on
     * the two switch paths that already did it. This is the common one for a key
     * press: the reader blocks, the visit unwinds home, the idle loop queues a
     * byte and wakes it, and the *next* visit picks it as `first` and resumes it
     * straight from its saved frame — a path that never reached the delivery
     * below the switch. Without this line a read(0) would sleep through its own
     * wake-up; and the same gap quietly applied to wait(), where a parent woken
     * at the exact moment the slice budget ran out kept `wake_pending` set, never
     * got its *status written, and could not be answered a second time. The fix
     * is the same one for both: deliver wherever a saved frame becomes a running
     * process, not only where a switch chooses one. */
    wakeup_deliver(p, &p->ctx);
    fpu_set_ts();                 /* FPU charge paresseusement au #NM */
    usermode_resume_cpu(&p->ctx, sched_cpu());

    /* Back only when a switch or a preempt handed the CPU home. */
    sched_active = 0;
    sched_idle_driven = 0;
    current = -1;
    proc_publish_current();
    gdt_set_irq_stack_top(gdt_boot_stack_top());
    paging_use_kernel();
    if (sched_cpu() == 0) proc_reap_live();
}


static int proc_kill_kernel_sig(int pid, int sig, const char *who)
{
    if (pid <= 0)
        return WC_ESRCH;

    int t = -1;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_FREE && table[i].pid == pid) {
            t = i;
            break;
        }
    }
    if (t < 0 || table[t].state == PROC_EXITED)
        return WC_ESRCH;
    if (table[t].state == PROC_KERNEL)
        return WC_EPERM;

    serial_write("proc: killed pid ");
    serial_write_dec((uint64_t)pid);
    if (sig == SIGINT)
        serial_write(" (SIGINT) by ");
    else if (sig == SIGTERM)
        serial_write(" (SIGTERM) by ");
    else
        serial_write(" (SIGKILL) by ");
    serial_write(who != NULL ? who : "kernel");
    serial_write("\n");

    struct proc *v = &table[t];
    if (v->state == PROC_RUNNING && v->cpu != sched_cpu()) {
        v->sig_pending |= WC_KILL_BIT(sig);
        v->sig_wait_mode = 0;
        return 0;
    }
    PROC_SET_STATE(v, PROC_EXITED);
    v->exit_code = -sig;
    record_exit(v->pid, -sig);
    v->wait_out = 0;
    v->wake_pending = 0;
    proc_release_keys(v);
    proc_free_space(v);
    proc_adopt_children(t);
    wake_parent(t, -sig);
    /* If no parent was waiting, the slot stays EXITED; retire it now so
     * callers like taskmgr see the process gone. */
    if (table[t].state == PROC_EXITED) {
        PROC_SET_STATE(&table[t], PROC_FREE);
        table[t].parent = 0;
        table[t].exit_code = 0;
        table[t].wait_out = 0;
        table[t].wake_pending = 0;
        table[t].wake_code = 0;
        table[t].name[0] = '\0';
    }
    return 0;
}

int proc_kill_kernel(int pid, const char *who)
{
    return proc_kill_kernel_sig(pid, SIGKILL, who);
}

/* Signal `pid` from kernel context with the process's own disposition
 * (0.1.887): SIG_IGN drops it, a custom handler queues it for the next
 * delivery point, a non-fatal default only sets pending, and a fatal default
 * ends the process in place through proc_kill_kernel_sig(). Returns 1 when
 * the signal was accepted (delivered, queued or ignored), 0 when the pid
 * names nothing signalable. */
static int proc_signal_pid_kernel(int pid, int sig, const char *who)
{
    if (pid <= 0 || sig < 1 || sig > 31)
        return 0;
    int t = -1;
    for (int i = 0; i < PROC_MAX; i++) {
        if (table[i].state != PROC_FREE && table[i].pid == pid) {
            t = i;
            break;
        }
    }
    if (t < 0 || table[t].state == PROC_EXITED ||
        table[t].state == PROC_KERNEL)
        return 0;
    struct proc *v = &table[t];
    if (sig == SIGKILL)
        return proc_kill_kernel_sig(pid, sig, who) == 0;
    uint64_t h = v->sig_handler[sig];
    if (h == WC_SIG_IGN) {
        v->sig_pending &= ~WC_KILL_BIT(sig);
        serial_write("proc: pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" ignored signal ");
        serial_write_dec((uint64_t)sig);
        serial_write(" by ");
        serial_write(who != NULL ? who : "kernel");
        serial_write("\n");
        return 1;
    }
    if (h != WC_SIG_DFL || !sig_default_fatal(sig)) {
        proc_sig_notify(v, sig);
        serial_write("proc: signal ");
        serial_write_dec((uint64_t)sig);
        serial_write(" sent to pid ");
        serial_write_dec((uint64_t)pid);
        serial_write(" by ");
        serial_write(who != NULL ? who : "kernel");
        serial_write("\n");
        return 1;
    }
    return proc_kill_kernel_sig(pid, sig, who) == 0;
}

/* Send `sig` to one pid from kernel context (shell Ctrl+C on the command
 * line). 0 when accepted, -WC_ESRCH when the pid is gone. */
int proc_signal_kernel(int pid, int sig, const char *who)
{
    return proc_signal_pid_kernel(pid, sig, who) ? 0 : WC_ESRCH;
}

/* Ctrl+C from the idle loop has no running process to switch out of, so it
 * cannot use proc_kill(); it retires every member of the foreground group
 * directly, waking the shell blocked in waitpid() along the way. */
int proc_signal_group_kernel(int pgid, int sig)
{
    if (pgid <= 0)
        return WC_EINVAL;
    int pids[PROC_MAX];
    int n = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *v = &table[i];
        if (v->state == PROC_FREE || v->state == PROC_EXITED ||
            v->state == PROC_KERNEL)
            continue;
        if (v->pgid == pgid)
            pids[n++] = v->pid;
    }
    if (sig == SIGTSTP || sig == SIGSTOP) {
        int stopped = 0;
        for (int k = 0; k < n; k++) {
            for (int i = 0; i < PROC_MAX; i++) {
                struct proc *v = &table[i];
                if (v->state == PROC_FREE || v->state == PROC_EXITED ||
                    v->state == PROC_KERNEL || v->pid != pids[k])
                    continue;
                if (v->state != PROC_STOPPED) {
                    PROC_SET_STATE(v, PROC_STOPPED);
                    v->stop_sig = sig;
                    v->stop_reported = 0;
                    v->cont_reported = 0;
                    wake_parent(i, 0);
                }
                stopped++;
                break;
            }
        }
        serial_write("proc: stop signal ");
        serial_write_dec((uint64_t)sig);
        serial_write(" to group ");
        serial_write_dec((uint64_t)pgid);
        serial_write("\n");
        return stopped > 0 ? 0 : WC_ESRCH;
    }
    int gone = 0;
    for (int i = 0; i < n; i++)
        if (proc_signal_pid_kernel(pids[i], sig, "tty"))
            gone++;
    serial_write("proc: signal ");
    serial_write_dec((uint64_t)sig);
    serial_write(" to group ");
    serial_write_dec((uint64_t)pgid);
    serial_write(" delivered ");
    serial_write_dec((uint64_t)gone);
    serial_write("\n");
    return gone > 0 ? 0 : WC_ESRCH;
}

int proc_set_priority(int pid, int priority)
{
    if (priority < PROC_PRIO_MIN || priority > PROC_PRIO_MAX)
        return WC_EINVAL;
    for (int i = 0; i < PROC_MAX; i++) {
        struct proc *p = &table[i];
        if (p->state == PROC_FREE || p->pid != pid)
            continue;
        if (p->state == PROC_KERNEL)
            return WC_EPERM;
        if (p->state == PROC_EXITED)
            return WC_ESRCH;
        int old = p->priority;
        p->priority = priority;
        p->slice_left = proc_quantum_ticks(priority);
        /* Re-base virtual time at the fair minimum so a priority change neither
         * rewards nor punishes with saved credit. */
        uint64_t v = 0;
        int found = 0;
        for (int k = 0; k < PROC_MAX; k++) {
            if (&table[k] == p) continue;
            if (table[k].state != PROC_READY && table[k].state != PROC_RUNNING) continue;
            if (!found || table[k].vruntime < v) { v = table[k].vruntime; found = 1; }
        }
        p->vruntime = found ? v : p->vruntime;
        serial_write("proc: pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" priority ");
        serial_write_signed((int64_t)old);
        serial_write(" -> ");
        serial_write_signed((int64_t)priority);
        serial_write(" weight ");
        serial_write_dec(proc_weight(priority));
        serial_write("/8 level ");
        serial_write_dec((uint64_t)proc_prio_level(priority));
        serial_write(" quantum ");
        serial_write_dec((uint64_t)proc_quantum_ticks(priority));
        serial_write("t\n");
        return 0;
    }
    return WC_ESRCH;
}

int proc_kill_from_kernel(int pid)
{
    return proc_kill_kernel(pid, "taskmgr");
}
