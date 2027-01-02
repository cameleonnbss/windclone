/* WindClone — IDT construction, exception reporting, 8259 PIC driver.
 *
 * The IDT is the table the CPU consults on every interrupt/exception:
 * entry n holds the address of stub n. Limine leaves the BIOS/UEFI
 * identity of the two 8259 PIC chips intact, so IRQ 0-7 map onto the
 * same vectors as CPU exceptions — we MUST remap them (to 32-47)
 * before enabling interrupts, or a timer tick looks like a double fault.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "idt.h"
#include "io.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "keyboard.h"
#include "mouse.h"
#include "netnic.h"
#include "proc.h"
#include "syscall.h"
#include "log.h"
#include "mmap.h"
#include "win32.h"
#include "smp.h"

/* Framebuffer panic screen, defined in kernel.c next to panic(). */
void kpanic_screen(const char *why);
void panic(const char *why);

/* --- IDT descriptor layout (AMD64 vol.2, "Interrupt Descriptor") ---- */

struct idt_entry {
    uint16_t base_low;    /* handler bits  0-15  */
    uint16_t selector;    /* code segment        */
    uint8_t  ist;         /* interrupt stack (0 = none) */
    uint8_t  type_attr;   /* 0x8E = 64-bit int gate, ring 0 */
    uint16_t base_mid;    /* handler bits 16-31  */
    uint32_t base_high;   /* handler bits 32-63  */
    uint32_t zero;        /* reserved            */
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

/* NOTE: the kernel is built -mno-sse (see Makefile). Early-boot code must
 * not contain SSE instructions: until we set up our own exception handling
 * (and CR4.XMME state is not guaranteed), a stray movdqa faults straight
 * into a triple fault. This whole file is therefore plain scalar code. */
static struct idt_entry idt_entries[256];
static struct idt_ptr   idt_pointer;

/* Kernel code selector: NOT hardcoded to the textbook 0x08 — Limine's
 * GDT keeps its own descriptors first (live cs was 0x28 on our boot).
 * We ask the CPU what segment it is actually executing in. */
static uint16_t kernel_cs;

/* Stubs defined in stubs.asm. */
extern void isr_stub_0(void);   extern void irq_stub_0(void);
#define ISR(n)  extern void isr_stub_##n(void)
#define IRQ(n)  extern void irq_stub_##n(void)
ISR(1);  ISR(2);  ISR(3);  ISR(4);  ISR(5);  ISR(6);  ISR(7);  ISR(8);
ISR(9);  ISR(10); ISR(11);  ISR(12); ISR(13); ISR(14); ISR(15); ISR(16);
ISR(17); ISR(18); ISR(19); ISR(20); ISR(21); ISR(22); ISR(23); ISR(24);
ISR(25); ISR(26); ISR(27); ISR(28); ISR(29); ISR(30); ISR(31);
IRQ(1);  IRQ(2);  IRQ(3);  IRQ(4);  IRQ(5);  IRQ(6);  IRQ(7);  IRQ(8);
IRQ(9);  IRQ(10); IRQ(11); IRQ(12); IRQ(13); IRQ(14); IRQ(15);

static const void *const isr_stubs[32] = {
    isr_stub_0,  isr_stub_1,  isr_stub_2,  isr_stub_3,
    isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7,
    isr_stub_8,  isr_stub_9,  isr_stub_10, isr_stub_11,
    isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15,
    isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19,
    isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23,
    isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27,
    isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31,
};

extern void irq_stub_16(void);
static const void *const irq_stubs[16] = {
    irq_stub_0,  irq_stub_1,  irq_stub_2,  irq_stub_3,
    irq_stub_4,  irq_stub_5,  irq_stub_6,  irq_stub_7,
    irq_stub_8,  irq_stub_9,  irq_stub_10, irq_stub_11,
    irq_stub_12, irq_stub_13, irq_stub_14, irq_stub_15,
};


void idt_set_gate_dpl(uint8_t n, const void *handler, uint8_t dpl)
{
    uint64_t addr = (uint64_t)handler;
    idt_entries[n].base_low   = (uint16_t)(addr & 0xFFFF);
    idt_entries[n].selector   = kernel_cs;
    idt_entries[n].ist        = 0;
    /* 0x8E = present, DPL 0, 64-bit interrupt gate. A gate ring 3 must be
     * able to invoke (int 0x80) carries its DPL in bits 5-6 instead. */
    idt_entries[n].type_attr  = (uint8_t)(0x8E | (uint8_t)((dpl & 3) << 5));
    idt_entries[n].base_mid   = (uint16_t)((addr >> 16) & 0xFFFF);
    idt_entries[n].base_high  = (uint32_t)((addr >> 32) & 0xFFFFFFFF);
    idt_entries[n].zero       = 0;
}

static void idt_set_gate(uint8_t n, const void *handler)
{
    idt_set_gate_dpl(n, handler, 0);
}

/* --- 8259 PIC ----------------------------------------------------------
 * Two chips, ports 0x20/0x21 (master) and 0xA0/0xA1 (slave).
 * Default vector mapping 0-7 / 8-15 collides with CPU exceptions. */

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI   0x20        /* end-of-interrupt command   */
#define ICW4_8086 0x01        /* final init word for modern CPUs */

void pic_remap(void)
{
    uint8_t mask1 = inb(PIC1_DATA);
    uint8_t mask2 = inb(PIC2_DATA);

    outb(PIC1_CMD, 0x11); io_wait();   /* ICW1: init + cascade expected */
    outb(PIC2_CMD, 0x11); io_wait();
    outb(PIC1_DATA, 32);  io_wait();   /* ICW2: IRQ0-7  -> vector 32-39 */
    outb(PIC2_DATA, 40);  io_wait();   /*       IRQ8-15 -> vector 40-47 */
    outb(PIC1_DATA, 0x04); io_wait();  /* ICW3: master has slave on IR2 */
    outb(PIC2_DATA, 0x02); io_wait();  /*       slave identity = 2      */
    outb(PIC1_DATA, ICW4_8086); io_wait();
    outb(PIC2_DATA, ICW4_8086); io_wait();

    /* Start quiet: mask every line, the timer unmask comes from timer.c */
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
    (void)mask1; (void)mask2;
}

void pic_mask(uint8_t irq)
{
    if (irq >= 16)
        return;
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) | (1 << (irq & 7)));
    /* IRQ 8..15 reach the CPU only through the master cascade line IR2.
     * Mask IR2 once every slave line is masked, so a silent slave is truly
     * silent instead of holding the cascade open for nothing. */
    if (irq >= 8 && (inb(PIC2_DATA) & 0xFF) == 0xFF)
        outb(PIC1_DATA, inb(PIC1_DATA) | (1 << 2));
}

void pic_unmask(uint8_t irq)
{
    if (irq >= 16)
        return;
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) & ~(1 << (irq & 7)));
    /* Unmasking a slave device without opening IR2 on the master is a
     * device that can never interrupt: the CPU never sees the edge. That was
     * the case for IRQ 8..15 until now, a silent hang for any such driver. */
    if (irq >= 8)
        outb(PIC1_DATA, inb(PIC1_DATA) & ~(1 << 2));
}

/* Boot self-test for the cascade rule above: save the masks, unmask a slave
 * line (IRQ 12), require both the slave line and master IR2 to open, mask it
 * back and require the cascade to close again when the slave is fully masked,
 * then restore the masks timer_init/keyboard_init expect. */
void irq_selftest(void)
{
    uint8_t save1 = inb(PIC1_DATA), save2 = inb(PIC2_DATA);
    pic_unmask(12);
    uint8_t open1 = inb(PIC1_DATA), open2 = inb(PIC2_DATA);
    int ok = ((open1 & (1u << 2)) == 0) && ((open2 & (1u << 4)) == 0);
    pic_mask(12);
    uint8_t shut1 = inb(PIC1_DATA), shut2 = inb(PIC2_DATA);
    ok = ok && ((shut2 & (1u << 4)) != 0) && ((shut1 & (1u << 2)) != 0);
    outb(PIC1_DATA, save1);
    outb(PIC2_DATA, save2);
    if (!ok) {
        serial_write("irq: pic_unmask slave cascade selftest FAILED\n");
        panic("irq: pic_unmask(12) did not open the master cascade IR2");
    }
    serial_write("irq: pic_unmask slave cascade selftest ok\n");
}

static void pic_eoi(uint8_t irq)
{
    if (irq >= 8)
        outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

/* --- exception names -------------------------------------------------- */

static const char *const exception_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow",
    "bound range", "invalid opcode", "device not available",
    "double fault", "coprocessor segment overrun", "invalid TSS",
    "segment not present", "stack segment fault", "general protection",
    "page fault", "reserved", "x87 FP", "alignment check",
    "machine check", "SIMD FP", "virtualisation", "reserved",
    "reserved", "reserved", "reserved", "reserved", "reserved",
    "reserved", "reserved", "reserved", "hypervisor injection",
    "VMM communication",
};

/* --- C-side dispatch (called from the asm stubs) ----------------------- */

static void dump_reg(const char *name, uint64_t value)
{
    serial_write(name);
    serial_write("=");
    serial_write_hex(value);
    serial_write(" ");
}

/* A ring-3 exception is the *program's* event, not the machine's.
 *
 * Until this release every CPU exception halted the CPU, and that was honest
 * for a kernel bug: a fault in ring 0 means the kernel's own invariants broke,
 * and limping on would hide it. It was wrong for a program. The kernel built
 * every page table that program walks, so it can end that process the same way
 * exit() does — free its frames, wake its parent, pick the next runnable slot —
 * and keep the machine usable. The user does not have to power the machine off
 * because one command touched a bad pointer.
 *
 * Three vectors stay fatal even from ring 3, and each has a reason: #DF means
 * the CPU could not even deliver a fault (continuing would be guesswork), NMI
 * and machine check report hardware, which no process owns.
 *
 * The frame the stub built is layout-identical to a syscall frame — the CPU
 * pushes user rsp/ss whenever it crosses to ring 0 — so proc_fault_exit() can
 * hand it to the scheduler exactly like the exit arm of a syscall, and the
 * stub's iretq resumes whoever is next. When a successor exists this function
 * returns to the stub; when none does, the switch has already unwound to the
 * idle loop and nothing below runs.
 *
 * The full register dump stays on purpose. A fault that ends a process is now
 * cheap to hit, and the dump is what makes a wrong ending diagnosable instead
 * of merely survivable. */
void isr_handler(struct regs *r)
{
    cli();

    /* FPU paresseux (0.1.840) : CR0.TS pose par le scheduler. Le piege est
     * traite ici en ring 0 comme en ring 3, puis l'instruction est rejouee. */
    if (r->vector == 7 && proc_fpu_nm())
        return;

    int from_user = (r->cs & 3) == 3;
    int recoverable = from_user && r->vector != 2 && r->vector != 8 &&
                      r->vector != 18;
    uint64_t cr2 = 0;
    if (r->vector == 14)     /* page fault: CR2 carries the bad address */
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));

    /* Demand paging: a not-present access inside an mmap VMA is ordinary
     * traffic, not a fault. Materialise the page and retry the instruction. */
    if (from_user && r->vector == 14) {
        int wrote = (r->error_code & 2) != 0;
        if ((r->error_code & 1) && wrote && proc_page_fault_cow(cr2))
            return;
        if (!(r->error_code & 1) && proc_page_fault_demand(cr2, wrote))
            return;
    }

    /* Basic SEH (v0.1.692): a Win32 PE program may own this fault through a
     * vectored handler, a __try/__except scope filter or its unhandled
     * exception filter. When one exists the frame is rewritten to enter it
     * in ring 3 and the stub's iretq resumes the handler instead of dying. */
    if (from_user && r->vector != 2 && r->vector != 8 && r->vector != 18) {
        if (win32_exception((struct syscall_frame *)r, (uint32_t)r->vector,
                            cr2, r->error_code))
            return;
    }

    serial_write("\n[WINDCLONE] CPU EXCEPTION");
    if (r->vector < 32) {
        serial_write(": ");
        serial_write(exception_names[r->vector]);
    }
    serial_write(from_user ? " (ring 3)\n" : " (ring 0)\n");

    dump_reg("vector", r->vector);
    dump_reg("err", r->error_code);
    serial_write("\nrip=");   serial_write_hex(r->rip);
    serial_write(" cs=");     serial_write_hex(r->cs);
    serial_write(" rflags="); serial_write_hex(r->rflags);
    serial_write("\n");

    dump_reg("rax", r->rax); dump_reg("rbx", r->rbx);
    dump_reg("rcx", r->rcx); dump_reg("rdx", r->rdx);
    serial_write("\n");
    dump_reg("rsi", r->rsi); dump_reg("rdi", r->rdi);
    dump_reg("rbp", r->rbp);
    /* The frame pointer is the *kernel* stack this handler runs on, not the
     * interrupted rsp - the old label said "rsp" and was read as the user's
     * stack by anyone diagnosing a fault. Say which is which, and for a ring-3
     * fault print the user rsp the CPU pushed: it is the field a corrupted
     * resume would show up in, and it costs one read to make it visible. */
    dump_reg("kstk", (uint64_t)r);
    if (from_user)
        dump_reg("ursp", ((struct syscall_frame *)r)->user_rsp);
    serial_write("\n");
    dump_reg("r8", r->r8);   dump_reg("r9", r->r9);
    dump_reg("r10", r->r10); dump_reg("r11", r->r11);
    serial_write("\n");
    dump_reg("r12", r->r12); dump_reg("r13", r->r13);
    dump_reg("r14", r->r14); dump_reg("r15", r->r15);
    serial_write("\n");

    if (r->vector == 14) {
        dump_reg("cr2", cr2);
        serial_write("\n");
    }

    if (recoverable) {
        /* One program pays; the machine does not. The helper picks the signal
         * from the vector, ends the process through the ordinary exit arm, and
         * either returns here (a successor's frame is on the stack now) or
         * unwinds to the idle loop. */
        int sig = SIGSEGV;
        if (r->vector == 0)
            sig = SIGFPE;                   /* divide error              */
        else if (r->vector == 6)
            sig = SIGILL;                   /* invalid opcode            */

        proc_fault_exit((struct syscall_frame *)r, sig, cr2, (int)r->vector);
        return;                             /* the stub iretqs the successor */
    }

    /* A fault that is about to stop the machine belongs in the error journal
     * before the CPU is halted: the serial line scrolls away, the journal is
     * what the next reader (and `errlog`) can inspect. */
    {
        const char *ename = (r->vector < 32) ? exception_names[r->vector]
                                             : "exception";
        kerror("FATAL EXC vector %d (%s) ring %d rip %p err %p cr2 %p",
               (int)r->vector, ename, (int)(from_user ? 3 : 0),
               (void *)(uintptr_t)r->rip,
               (void *)(uintptr_t)r->error_code,
               (void *)(uintptr_t)cr2);
    }

    if (from_user) {
        /* Reachable only for #DF/NMI/#MC: say why this one still stops the
         * machine instead of pretending the program could be blamed. */
        serial_write("proc: an exception the program cannot own - machine halted\n");
    }
    serial_write("\n==================== WINDCLONE KERNEL PANIC ====================\n");
    serial_write("reason: unrecoverable CPU exception (see register dump above)\n");
    serial_write("machine halted - no reboot loop; reset or power off to recover\n");
    serial_write("================================================================\n");
    serial_write("exception is fatal - CPU halted (no reboot loop).\n");
    kpanic_screen("UNRECOVERABLE CPU EXCEPTION");
    for (;;)
        hlt();
}

void irq_handler(struct regs *r)
{
    if (r->vector == 48) {
        /* Horloge LAPIC propre au coeur secondaire (10 ms). */
        int cpu = smp_cpu_id();
        smp_tick(cpu);
        smp_eoi();
        struct syscall_frame *af = (struct syscall_frame *)r;
        if (proc_kstack_check_current(af))
            proc_fault_exit(af, SIGSEGV, 0, 0);
        else
            proc_timer_preempt(af);
        return;
    }

    uint8_t irq = (uint8_t)(r->vector - 32);

    /* One-shot marker: proves the whole IRQ path (PIT -> PIC -> stub ->
     * dispatch) works end to end. CI greps the serial log for it. */
    static int first = 1;
    if (first && irq == 0) {
        serial_write("irq0: timer interrupt firing\n");
        first = 0;
    }

    /* Spurious PIC noise: IRQ7/15 can fire without a real device
     * service bit set — ignore them (no handler, no second EOI). */
    if (irq == 7 || irq == 15) {
        uint16_t rad = (irq == 7) ? 0x20 : 0xA0;
        outb(rad, 0x0B); io_wait();
        if ((inb(rad) & 0x80) == 0)
            return;
    }

    if (irq == 0) {
        timer_tick();
        proc_sleep_tick();         /* wake sleep() deadlines on the tick */
    } else if (irq == 1)
        keyboard_irq();
    else if (irq == 12)
        mouse_irq();          /* PS/2 aux channel */
    else if (irq != 0 && netnic_irq_ack()) {
        /* NIC RX: only acknowledge; the idle loop pumps the stack. */
    }

    pic_eoi(irq);

    /* Preempt on the tick, but only after accounting and EOI are done: the
     * switch may rewrite the return frame, and we must have already acked the
     * PIC for this interrupt. struct regs is an exact prefix of struct
     * syscall_frame, and a tick that interrupted ring 3 pushed user_rsp/user_ss
     * like a syscall does, so the same layout proc.c expects is on the stack.
     * Returns 0 (no-op) unless the scheduler is live and another process is
     * runnable; when it returns non-zero, iretq in irq_common resumes the other
     * process. */
    if (irq == 0) {
        if (proc_kstack_check_current((struct syscall_frame *)r))
            proc_fault_exit((struct syscall_frame *)r, SIGSEGV, 0, 0);
        else if (!proc_timer_preempt((struct syscall_frame *)r))
            win32_timer_preempt((struct syscall_frame *)r);   /* v0.1.561 */
    }
}

/* --- init --------------------------------------------------------------- */

void idt_init(void)
{
    /* Do NOT trust the firmware/bootloader interrupt flag: the legacy
     * PIC still maps IRQ0 onto vector 8 (double fault!) until pic_remap,
     * so a stray timer tick mid-init would triple-fault us. */
    cli();

    /* Ask the CPU which code selector we actually run under — Limine
     * uses 0x28, not the textbook 0x08. */
    __asm__ volatile("mov %%cs, %0" : "=r"(kernel_cs));

    memset(idt_entries, 0, sizeof(idt_entries));

    for (int i = 0; i < 32; i++)
        idt_set_gate((uint8_t)i, isr_stubs[i]);
    /* IRQ stubs live at vectors 32..47 after the PIC remap. */
    for (int i = 0; i < 16; i++)
        idt_set_gate((uint8_t)(32 + i), irq_stubs[i]);
    idt_set_gate(48, irq_stub_16);
    /* 49..255 stay NULL gates: an interrupt there is a #GP we can log. */

    idt_pointer.limit = sizeof(idt_entries) - 1;
    idt_pointer.base  = (uint64_t)&idt_entries[0];
    __asm__ volatile("lidt %0" : : "m"(idt_pointer));

    pic_remap();
}

void idt_load_cpu(void)
{
    __asm__ volatile("lidt %0" : : "m"(idt_pointer));
}
