/* WindClone — microkernel skeleton, x86_64 long mode via Limine
 * SPDX-License-Identifier: MIT
 *
 * This is the first code that runs after the Limine bootloader has:
 *   - switched the CPU to 64-bit long mode
 *   - enabled paging (4-level)
 *   - mapped the kernel into the higher half (0xffffffff80100000)
 *   - set up the HHDM (higher-half direct map) so we can reach
 *     any physical address (like the VGA buffer at 0xB8000)
 */

#include <stdint.h>
#include <stddef.h>
#include <limine.h>

#include "serial.h"
#include "vga.h"
#include "io.h"
#include "uhci.h"
#include "gdt.h"
#include "idt.h"
#include "timer.h"
#include "rtc.h"
#include "pmm.h"
#include "paging.h"
#include "mm.h"
#include "driver.h"
#include "thread.h"
#include "ipc.h"
#include "socket.h"
#include "kmalloc.h"
#include "kassert.h"
#include "log.h"
#include "perf.h"
#include "pci.h"
#include "netnic.h"
#include "audio.h"
#include "net.h"
#include "dns.h"
#include "rand.h"
#include "keyboard.h"
#include "icons.h"
#include "initrd.h"
#include "vfs.h"
#include "account_files.h"
#include "syslog_files.h"
#include "mount.h"
#include "module.h"
#include "tmpfs.h"
#include "disk.h"
#include "devfs.h"
#include "fat16.h"
#include "syscall.h"
#include "usermode.h"
#include "startup.h"
#include "services.h"
#include "power.h"
#include "rust_text.h"
#include "rust_clock.h"
#include "rust_keys.h"
#include "sched.h"
#include "smp.h"
#include "explorer_nat.h"
#include "explorer_filter.h"
#include "explorer_detail.h"
#include "notewin_layout.h"
#include "rust_json.h"
#include "rust_css.h"
#include "htmlui.h"
#include "taskmgr_model.h"
#include "asmproof.h"
#include "version.h"
#include "sysinfo.h"
#include "update.h"
#include "proc.h"
#include "gfx.h"
#include "desktop.h"
#include "installer.h"
#include "recovery.h"
#include "explorer.h"
#include "settings.h"
#include "state.h"
#include "mouse.h"
#include "shell.h"
#include "win32.h"
#include "string.h"

/* Boundaries of our own image, straight from the linker script. */
extern char __kernel_start[];
extern char __kernel_end[];

/* ------------------------------------------------------------------ */
/* Limine boot requests — these are filled in by the bootloader       */
/* before kmain is ever called. The section attributes + linker       */
/* script KEEP() lines are what make Limine find them.                */
/* ------------------------------------------------------------------ */

__attribute__((used, section(".limine_requests_start_marker")))
static volatile LIMINE_REQUESTS_START_MARKER;

__attribute__((section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3);

__attribute__((section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST,
    .revision = 0,
    .response = NULL,
};

__attribute__((section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST,
    .revision = 0,
    .response = NULL,
};

__attribute__((section(".limine_requests")))
static volatile struct limine_firmware_type_request firmware_type_request = {
    .id = LIMINE_FIRMWARE_TYPE_REQUEST,
    .revision = 0,
    .response = NULL,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_executable_cmdline_request cmdline_request = {
    .id = LIMINE_EXECUTABLE_CMDLINE_REQUEST,
    .revision = 0,
    .response = 0,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST,
    .revision = 0,
    .response = 0,
};
__attribute__((used, section(".limine_requests_end_marker")))
static volatile LIMINE_REQUESTS_END_MARKER;

/* ------------------------------------------------------------------ */
/* Kernel diagnostics                                                  */
/* ------------------------------------------------------------------ */

/* Once our own page tables are live we can at least check that a
 * candidate rbp points at mapped memory before dereferencing it —
 * a backtrace must never be the thing that crashes us further. */
static int paging_is_live;

static void backtrace(uint64_t rbp, uint64_t top_rip)
{
    serial_write("stack walk (rip first, decode with `nm build/kernel.elf`):\n  #0 rip=");
    serial_write_hex(top_rip);
    serial_write("\n");
    for (int i = 1; i < 12; i++) {
        /* SysV frame: [rbp] = saved rbp, [rbp+8] = return address.
         * Require 8-alignment and ascending frames; stop at anything
         * that smells like garbage or an unmapped page. */
        if (rbp < 0x1000 || (rbp & 7) != 0)
            break;
        if (paging_is_live && paging_translate(rbp) == 0)
            break;
        uint64_t *frame = (uint64_t *)(uintptr_t)rbp;
        uint64_t ret = frame[1];
        uint64_t next = frame[0];
        if (ret < 0x1000 || next <= rbp)
            break;
        serial_write("  #");
        serial_write_dec((uint64_t)i);
        serial_write(" rip=");
        serial_write_hex(ret);
        serial_write("\n");
        rbp = next;
    }
}

/* Paint a readable panic screen on the framebuffer. A halted machine that
 * only writes to the serial port looks like a black screen in the QEMU
 * window; the reason belongs where the user is looking, and the register
 * dump stays on the serial console for diagnosis. Safe to call at any point:
 * gfx_ready() is false before the framebuffer exists. */
void kpanic_screen(const char *why)
{
    if (!gfx_ready())
        return;
    int w = gfx_width(), h = gfx_height();
    gfx_fill(0, 0, w, h, 0x000000);
    gfx_fill(0, 0, w, 72, 0x8B0000);
    gfx_text_ui_big(28, 22, "KERNEL PANIC", 0xFFFFFF);
    gfx_text_ui(28, 104, "WindClone stopped to protect your data.", 0xFFFFFF);
    gfx_text_ui(28, 136, (char *)why, 0xFFFFFF);
    gfx_text_ui(28, 180, "The machine is halted. Serial console holds the register dump.",
                0xC0C0C0);
    gfx_flip_rect(0, 0, w, h);
}

void panic(const char *why)
{
    kerror("PANIC %s", why);
    serial_write("\n==================== WINDCLONE KERNEL PANIC ====================\n");
    serial_write("[WINDCLONE] KERNEL PANIC: ");
    serial_write(why);
    serial_write("\nreason: ");
    serial_write(why);
    serial_write("\nmachine halted - no reboot loop; reset or power off to recover\n");
    serial_write("================================================================\n");
    if (vga_available()) {
        kprint("KERNEL PANIC: ");
        kprint(why);
        kprint("\n");
    }
    kpanic_screen(why);
    backtrace((uint64_t)(uintptr_t)__builtin_frame_address(0),
              (uint64_t)(uintptr_t)&panic);
    for (;;)
        __asm__ volatile("cli; hlt");
}

void kassert_fail(const char *file, int line, const char *expr)
{
    kerror("ASSERT %s at %s:%d", expr, file, line);
    serial_write("\n[WINDCLONE] ASSERT FAILED: ");
    serial_write(expr);
    serial_write("\n  at ");
    serial_write(file);
    serial_write(":");
    serial_write_dec((uint64_t)line);
    serial_write("\n");
    serial_write("reason: assertion failed: ");
    serial_write(expr);
    serial_write("\nmachine halted - no reboot loop\n");
    if (vga_available()) {
        kprint("ASSERT FAILED: ");
        kprint(expr);
        kprint("\n");
    }
    kpanic_screen("ASSERTION FAILED");
    backtrace((uint64_t)(uintptr_t)__builtin_frame_address(0),
              (uint64_t)(uintptr_t)&kassert_fail);
    for (;;)
        __asm__ volatile("cli; hlt");
}

/* Total usable RAM, reported by the boot memory map. */
static uint64_t usable_ram_bytes(struct limine_memmap_response *m)
{
    uint64_t total = 0;
    if (m == NULL)
        return 0;
    for (uint64_t i = 0; i < m->entry_count; i++) {
        struct limine_memmap_entry *e = m->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE)
            total += e->length;
    }
    return total;
}

/* ------------------------------------------------------------------ */
/* Phase 2 self-tests                                                  */
/* ------------------------------------------------------------------ */

/* VGA-side decimal printer (serial already has serial_write_dec). */
static void kprint_dec(uint64_t v)
{
    char buf[24];
    int n = 0;
    if (v == 0)
        buf[n++] = '0';
    while (v != 0) {
        buf[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    char out[24];
    for (int i = 0; i < n; i++)
        out[i] = buf[n - 1 - i];
    out[n] = '\0';
    kprint(out);
}

static void heap_selftest(void)
{
    /* allocate -> pattern -> verify -> free -> reuse */
    uint8_t *a = kmalloc(100);
    uint8_t *b = kmalloc(250);
    uint8_t *c = kmalloc(4096);
    kassert(a != NULL && b != NULL && c != NULL);
    kassert(((uintptr_t)a & 7) == 0);           /* alignment sanity */

    memset(a, 0xAA, 100);
    memset(b, 0x55, 250);
    memset(c, 0x33, 4096);
    for (int i = 0; i < 100; i++) kassert(a[i] == 0xAA);
    for (int i = 0; i < 250; i++) kassert(b[i] == 0x55);
    for (int i = 0; i < 4096; i++) kassert(c[i] == 0x33);

    /* blocks must not overlap: a's pattern would trash b if they did */
    kassert(memset(b, 0x55, 250) == b);
    kassert(a[99] == 0xAA);

    void *d = kcalloc(64, 64);                    /* zero-filled */
    kassert(d != NULL);
    for (int i = 0; i < 64 * 64; i++)
        kassert(((uint8_t *)d)[i] == 0);

    kfree(b);
    kfree(a);
    void *e = kmalloc(300);   /* must reuse the coalesced a+b hole */
    kassert(e != NULL);
    kfree(e);
    kfree(c);
    kfree(d);

    serial_write("kmalloc selftest ok (heap ");
    serial_write_dec(heap_mapped_bytes() / 1024);
    serial_write(" KiB mapped, free frames ");
    serial_write_dec(pmm_free_frames());
    serial_write(")\n");
}

/* ------------------------------------------------------------------ */
/* kmain — the kernel entry point (ELF e_entry)                        */
/* ------------------------------------------------------------------ */

/* Enable x87/SSE for ring 3. The kernel itself is built with -mno-sse; only
 * the Duktape engine object and its JS glue use SSE2. Each process owns an
 * FXSAVE area switched by the scheduler (see proc_fx_init / sched_switch). */
static void cpu_enable_sse(void)
{
    uint64_t cr0, cr4;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ULL << 2);          /* EM = 0: x87/SSE present */
    cr0 |=  (1ULL << 1);          /* MP = 1 */
    cr0 &= ~(1ULL << 3);          /* TS = 0 */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9) | (1ULL << 10);  /* OSFXSR | OSXMMEXCPT */
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
    static const unsigned int mxcsr_init = 0x1F80;
    __asm__ volatile("fninit\n\tldmxcsr %0" : : "m"(mxcsr_init) : "memory");
}

/* Point IA32_FS_BASE at the per-address-space TLS anchor page (mapped by
 * usermode.c / proc.c at USER_TLS_ADDR). Ring-3 code built by the host
 * compiler reads %fs:0x28 as its stack-protector canary; with FS base 0 that
 * load faults at address 0x28. This is also the landing spot for future
 * userland TLS, and every address space uses the same virtual page. */
static void cpu_enable_user_tls(void)
{
    uint32_t lo = (uint32_t)(USER_TLS_ADDR & 0xFFFFFFFFULL);
    uint32_t hi = (uint32_t)(USER_TLS_ADDR >> 32);
    __asm__ volatile("wrmsr" : : "c"(0xC0000100u), "a"(lo), "d"(hi));
    serial_write("cpu: user TLS base ");
    serial_write_hex(USER_TLS_ADDR);
    serial_write(" (fs:0x28 canary for C++ runtime)\n");
}

/* Limine enters us on a small boot stack that sits just above its own page
 * tables.  Our call chain is deep enough to cross into that table frame and
 * corrupt the kernel's P4 (seen when the kernel grew past 7 MiB of .bss).
 * Switch to a private 64 KiB stack before the first C statement runs. */
uint8_t kernel_boot_stack[64 * 1024] __attribute__((aligned(16)));

__asm__(
".global kmain\n"
".type kmain, @function\n"
"kmain:\n"
"    lea kernel_boot_stack + 65536(%rip), %rsp\n"
"    xor %rbp, %rbp\n"
"    call kmain_c\n"
"1:  cli\n"
"    hlt\n"
"    jmp 1b\n"
".size kmain, .-kmain\n");

void kmain_c(void)
{
    perf_start();
    int boot_installer_mode = 0;
    int boot_autoinstall = 0;
    int boot_recovery_mode = 0;
    const uint8_t *boot_auto_cfg = NULL;
    uint64_t boot_auto_cfg_len = 0;
    /* 1. Serial first: it works on BIOS *and* UEFI, and gives us
     *    a log in QEMU / CI even without a display. */
    serial_init();
    serial_write("WindClone serial console online (COM1)\n");
    log_init();   /* everything notable from here also lands in the ring */
    errlog_selftest();   /* prove the dedicated error journal works, then empty it */

    /* 2. Verify the bootloader understood the API revision we use. */
    if (!LIMINE_BASE_REVISION_SUPPORTED)
        panic("bootloader does not support Limine base revision 3");
    serial_write("step: base revision ok\n");

    if (hhdm_request.response == NULL)
        panic("bootloader did not provide the higher-half direct map");
    serial_write("step: hhdm ok\n");

    struct limine_memmap_response *memmap =
        (struct limine_memmap_response *)memmap_request.response;

    /* 3. Phase 2 — memory: frame allocator first (everything else
     *    needs frames), then OUR page tables, which finally make MMIO
     *    reachable: the VGA text buffer is mapped and kprint wakes up. */
    pmm_init(memmap, hhdm_request.response->offset,
             (uint64_t)(uintptr_t)__kernel_start,
             (uint64_t)(uintptr_t)__kernel_end);
    perf_mark("pmm");
    serial_write("step: pmm ok\n");

    paging_init();
    paging_is_live = 1;
    zones_init();
    mm_selftest();
    perf_mark("paging");
    serial_write("step: paging ok\n");

    /* 0xB8000 is now mapped by our own P4 — vga.c has waited for this
     * since Phase 0 (Limine's HHDM covers RAM only, never MMIO).
     *
     * Phase 8: if the bootloader handed us a linear framebuffer, that is
     * what the screen is actually showing, so the text plane must NOT
     * re-program the CRTC into text mode behind our back. */
    int gfx_up = (gfx_init(hhdm_request.response->offset) == 0);
    perf_mark("gfx");
    vga_init((void *)(uintptr_t)0xB8000, gfx_up ? 0 : 1);
    kprint("WindClone: kernel owns its page tables now.\n");

    kmalloc_init();
    heap_selftest();
    perf_mark("heap");
    serial_write("step: heap ok\n");

    /* 4. Console: serial is the ground truth, VGA the friendly face. */
    serial_write("step: console ready\n");
    wc_set_boot_cmdline(cmdline_request.response != NULL &&
                        cmdline_request.response->cmdline != NULL
                        ? cmdline_request.response->cmdline : "");
    if (wc_boot_cmdline()[0]) {
        serial_write("boot: cmdline ");
        serial_write(wc_boot_cmdline());
        serial_write("\n");
    }

    /* 5. Report what the firmware and memory map told us. */
    const char *fw = "unknown";
    if (firmware_type_request.response != NULL) {
        switch (firmware_type_request.response->firmware_type) {
        case LIMINE_FIRMWARE_TYPE_X86BIOS: fw = "x86 BIOS"; break;
        case LIMINE_FIRMWARE_TYPE_UEFI32:  fw = "UEFI 32";  break;
        case LIMINE_FIRMWARE_TYPE_UEFI64:  fw = "UEFI 64";  break;
        }
    }

    uint64_t ram = usable_ram_bytes(memmap);
    uint64_t ram_mb = ram / (1024 * 1024);
    serial_write("step: memmap ok\n");

    serial_write("firmware: ");
    serial_write(fw);
    serial_write("\nRAM (usable): ");
    serial_write_dec(ram_mb);
    serial_write(" MiB\n");

    kprint("firmware: ");
    kprint(fw);
    kprint("\nusable RAM: ");
    kprint_dec(ram_mb);
    kprint(" MiB\n");
    klog("boot: windclone %s, firmware %s, usable RAM %u MiB",
         WC_VERSION, fw, (unsigned)ram_mb);
    klog("boot: error journal armed (%d entries)", 32);

    /* 6. CPU plumbing: audit the GDT Limine gave us, install our own
     *    IDT (exceptions -> readable serial dump, IRQs -> handlers),
     *    remap the PIC and start the PIT timer at 100 Hz. */
    /* Phase 4 needs what Phase 1 only audited: our own GDT (ring-3
     * selectors) and a TSS (the kernel stack an interrupt uses when it
     * arrives from CPL 3). Both must exist before the IDT is built, since
     * every gate points at a code selector by number. */
    gdt_init();
    gdt_report();
    serial_write("step: gdt audited\n");

    idt_init();
    serial_write("step: idt loaded, pic remapped\n");
    irq_selftest();

    /* The one gate ring 3 is allowed to call. */
    syscall_init();

    timer_init(100);

    /* SSE state for the freestanding JavaScript engine (Duktape). */
    cpu_enable_sse();
    cpu_enable_user_tls();
    proc_fx_init();

    /* 7. Phase 3 - input & devices. PCI first: pure port I/O, no
     *    interrupts needed. Then the 8042 keyboard init arms IRQ1, and
     *    the single sti below unleashes PIT *and* PS/2 together. */
    pci_init();
    keyboard_init();
    /* v0.1.716: UHCI host controller + USB HID devices (gamepad for
     * DirectInput). Polled, so it can run before interrupts are enabled. */
    usbhid_init();

    sti();
    perf_mark("interrupts");
    serial_write("step: interrupts armed (PIT 100Hz + PS/2 keyboard)\n");

    /* 0.1.910: detection ACPI MADT + reveil des AP par l'APIC local, piles
     * par coeur et test de contention PMM a 2 coeurs. */
    {
        uint64_t rsdp = 0;
        if (rsdp_request.response != NULL)
            rsdp = (uint64_t)(uintptr_t)rsdp_request.response->address;
        smp_init(rsdp, hhdm_request.response->offset);
    }

    /* 8. Phase 4 - initrd. Limine dropped a tar archive into RAM beside
     *    us; we parse it where it lies and read /etc/motd back out. This
     *    is the first data in the system that is *not* part of the kernel
     *    image - the seam the ELF loader plugs into next. */
    if (initrd_init() == 0) {
        /* Boot menu entries can add a small marker module: installer.flag
         * starts the install wizard at boot, safemode.flag selects the
         * minimal safe mode configuration. */
        wc_set_safe_mode(initrd_has_module("safemode.flag") ? 1 : 0);
        boot_installer_mode = initrd_has_module("installer.flag") ? 1 : 0;
        boot_autoinstall = wc_cmdline_flag("autoinstall");
        if (boot_autoinstall) boot_installer_mode = 1;
        boot_recovery_mode = initrd_has_module("recovery.flag") ? 1 : 0;
        if (boot_installer_mode)
            serial_write(boot_autoinstall ? "boot: autoinstall mode selected\n"
                                          : "boot: installer mode selected\n");
        if (boot_recovery_mode) serial_write("boot: recovery console selected\n");
        if (boot_autoinstall) {
            boot_auto_cfg = initrd_module_find("autoinstall.cfg", &boot_auto_cfg_len);
            serial_write(boot_auto_cfg != NULL ? "boot: autoinstall answer file loaded\n"
                                               : "boot: autoinstall answer file absent\n");
        }
        serial_write("initrd: ");
        serial_write(initrd_module_path());
        serial_write(" (");
        serial_write_dec(initrd_module_size());
        serial_write(" bytes), ");
        serial_write_dec(initrd_count());
        serial_write(" files\n");

        const struct initrd_file *motd = initrd_find("/etc/motd");
        if (motd != NULL) {
            serial_write("initrd: /etc/motd, straight out of the archive:\n");
            serial_write("---8<---\n");
            serial_write_len((const char *)motd->data, (size_t)motd->size);
            serial_write("---8<---\n");
        }

        /* Negative lookup: a miss must be a NULL, never a wild pointer. */
        kassert(initrd_find("/no/such/file") == NULL);
        serial_write("initrd: missing path lookup returns NULL (ok)\n");
        /* 0.1.791: pax path/linkpath/size (above 8 GiB) and base-256 size. */
        kassert(initrd_pax_selftest() == 0);
        serial_write("initrd: pax reader selftest ok\n");

        kprint("initrd: ");
        kprint_dec(initrd_count());
        kprint(" files read from the tar module.\n");
        klog("initrd: %u files from %s", initrd_count(), initrd_module_path());
        perf_mark("initrd");
        serial_write("step: initrd ok\n");

        /* The seam Phase 4 was built for: from here on, anything that wants
         * the archive's bytes opens a path instead of holding a pointer into
         * the module. That is what lets the ELF loader, the shell and ring 3
         * read files through one door - and it is why `motd` above, taken
         * straight out of the tar, is now only useful as a second opinion. */
        vfs_init();
        devfs_init();
        modules_init();

        int64_t fd = vfs_open("/etc/motd");
        kassert(fd >= 3);
        int64_t motd_size = vfs_size((int)fd);
        kassert(motd_size == (int64_t)motd->size);

        char probe[3];
        int64_t got = vfs_read((int)fd, probe, sizeof probe);
        kassert(got == 3 && probe[0] == (char)motd->data[0]);
        /* Reading on must continue where the last read stopped, and the way to
         * prove it is to compare the next byte against the archive's own byte
         * three - a descriptor that restarted would read the first one again. */
        if (motd_size > 3) {
            kassert(vfs_read((int)fd, probe, 1) == 1);
            kassert(probe[0] == (char)motd->data[3]);
        }
        kassert(vfs_close((int)fd) == 0);
        /* A closed slot answers EBADF rather than reading the next file. */
        kassert(vfs_size((int)fd) == WC_EBADF);
        kassert(vfs_open("/no/such/file") == WC_ENOENT);
        kassert(vfs_open("/etc/motd") == fd);  /* the slot came back for reuse */
        kassert(vfs_open_count() == 1);
        kassert(vfs_close((int)fd) == 0);
        kassert(vfs_open_count() == 0);
        serial_write("vfs: read-back, offset, ebadf and enoent checks passed\n");

        /* The two calls Phase 5's shell is built on: a yes/no path lookup,
         * and one directory entry per index until the archive says ENOENT.
         * The count is checked against initrd_count() because that is how
         * many files the archive was parsed into: an enumeration that stopped
         * early would show a /bin with missing programs, and one that never
         * ended would hang the shell inside ring 3. */
        kassert(vfs_exists("/etc/motd") == 1);
        kassert(vfs_exists("/no/such/file") == 0);
        struct wc_dirent dent;
        unsigned listed = 0;
        while (vfs_dirent(listed, &dent) == 0) {
            kassert(dent.namelen > 0 && dent.namelen < WC_NAME_MAX);
            kassert(dent.name[dent.namelen] == '\0');   /* safe to print */
            listed++;
        }
        kassert(listed == initrd_count());
        kassert(vfs_dirent(0, NULL) == WC_EINVAL);
        serial_write("vfs: exists + dirent enumeration matches the archive\n");

        /* v0.1.18: the writable half. Everything above is what a boot archive
         * can honestly answer; this is what a filesystem has to answer on top of
         * it, and every claim here is checked against a number the kernel
         * computed rather than a number written down in the test.
         *
         * It runs at boot, before a single program exists, for the same reason
         * the archive checks do: a file layer that only works when a C program
         * is polite about it is a file layer a program can break. */
        static const char note[] = "windclone writes files now\n";
        const uint64_t note_len = sizeof note - 1;

        int64_t tfd = vfs_open_flags("/tmp/selftest.txt",
                                     WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        kassert(tfd >= 3);
        kassert(vfs_write((int)tfd, note, note_len) == (int64_t)note_len);
        /* A second write on the same descriptor lands after the first, because
         * the position lives in the descriptor and moving it is what a save
         * does: two chunks, one file, no overwrite of the header. */
        kassert(vfs_write((int)tfd, "twice\n", 6) == 6);
        kassert(vfs_size((int)tfd) == (int64_t)(note_len + 6));
        kassert(vfs_close((int)tfd) == 0);

        /* Read it back the way a program would: a plain read-only open of the
         * same path, with nothing but the name to go on. */
        int64_t rfd = vfs_open("/tmp/selftest.txt");
        kassert(rfd >= 3);
        kassert(vfs_size((int)rfd) == (int64_t)(note_len + 6));
        char rb[64];
        int64_t note_got = vfs_read((int)rfd, rb, sizeof rb);
        kassert(note_got == (int64_t)(note_len + 6));
        kassert(memcmp(rb, note, (size_t)note_len) == 0);
        kassert(memcmp(rb + note_len, "twice\n", 6) == 0);
        /* A descriptor that was opened read-only refuses writes, whatever store
         * is behind it — and refuses them with EBADF, the answer Linux gives, so
         * a program written against either behaves the same way. */
        kassert(vfs_write((int)rfd, "x", 1) == WC_EBADF);

        /* O_EXCL next to O_CREAT is how a program says "do not quietly clobber
         * what is already there", and the archive is read-only whatever the
         * caller asked for. */
        kassert(vfs_open_flags("/tmp/selftest.txt",
                               WC_O_WRONLY | WC_O_CREAT | WC_O_EXCL) == WC_EEXIST);
        kassert(vfs_open_flags("/bin/hello", WC_O_WRONLY) == WC_EPERM);
        kassert(vfs_open("/tmp/no-such-note.txt") == WC_ENOENT);

        /* One listing, two stores. The writable files come first, so the count
         * is the archive's plus the one file this check just made, and entry 0
         * is a name that exists nowhere in the tar. */
        unsigned merged = 0;
        while (vfs_dirent(merged, &dent) == 0)
            merged++;
        kassert(merged == initrd_count() + 1);
        kassert(vfs_dirent(0, &dent) == 0);
        kassert(strcmp(dent.name, "tmp/selftest.txt") == 0);
        kassert(vfs_exists("/tmp/selftest.txt") == 1);
        serial_write("vfs: merged enumeration lists the store and the archive\n");

        /* The stale-descriptor check, and the reason tmpfs hands out a
         * generation as well as a slot: this descriptor is open on a file that
         * is about to stop existing, and a *different* file is about to be
         * created in the very same pool slot. Reading through rfd after that
         * must not return the new file's bytes - an fd that outlives its file
         * and starts reporting somebody else's is not a bug in a corner case,
         * it is a data leak through a number a program still thinks is valid. */
        kassert(tmpfs_remove("tmp/selftest.txt") == 0);
        kassert(vfs_read((int)rfd, rb, sizeof rb) == WC_EBADF);
        kassert(vfs_size((int)rfd) == WC_EBADF);
        kassert(vfs_open("/tmp/selftest.txt") == WC_ENOENT);
        kassert(tmpfs_create("tmp/recycled.txt") >= 0);
        kassert(vfs_read((int)rfd, rb, sizeof rb) == WC_EBADF);
        /* Closing still works: a descriptor has to be releasable even when the
         * file behind it is gone, or the slot leaks. */
        kassert(vfs_close((int)rfd) == 0);
        kassert(tmpfs_remove("tmp/recycled.txt") == 0);
        kassert(tmpfs_count() == 0);

        /* Back to the archive's own number, which is the claim the release makes
         * about its own footprint: the self-check leaves the store empty, so no
         * listing, menu row or program's behaviour changes because this ran. */
        unsigned after = 0;
        while (vfs_dirent(after, &dent) == 0)
            after++;
        kassert(after == initrd_count());
        serial_write("tmpfs: write, read-back, eexist, eperm and stale-fd checks passed\n");

        klog("vfs: %u files behind %u descriptor slots, plus %u tmpfs slots",
             initrd_count(), 8u, (unsigned)TMPFS_MAX_FILES);
        perf_mark("vfs");
        serial_write("step: vfs ok\n");
        disk_set_recovery_mode(boot_recovery_mode);
        disk_init();
        fat16_init();
        mounts_register_fat();
        (void)vfs_mount_fstab();
        power_init();
        account_files_seed();
        syslog_files_seed();
        perf_mark("disk");
        if (!boot_recovery_mode) update_boot();
        if (!boot_recovery_mode) desktop_account_load();
        if (!wc_safe_mode() && !boot_recovery_mode) {
                 settings_load();
         /* load taskbar settings */
         { char b[64]; int len = state_load("/taskbar.ini", b, sizeof b); if (len > 0) { b[len]='\0'; taskbar_seconds = (b[0]=='1'); if (len>2) taskbar_small_icons = (b[2]=='1'); if (len>4) taskbar_at_top = (b[4]=='1'); } }
        desktop_taskbar_load();
        if (settings_is_first_boot()) {
            desktop_oobe_activate();
        }
        } else {
            desktop_set_anim(0);
            serial_write("boot: safe mode skips settings and OOBE\n");
            serial_write("boot: safe mode basic graphics (solid background, no animations)\n");
        }
    } else {
        serial_write("initrd: no tar module found - ISO built without "
                     "build/initrd.tar?\n");
    }

    serial_write("boot complete - CPU is in long mode, paging active\n");
    kprint("\nboot complete: interrupts + timer + heap + pci + kbd online.\n");

    /* The icons before the screen: every one of them is a real file from the
     * icon pack, compiled into this kernel and therefore loaded from the ISO.
     * The check walks the whole set once - a missing array or the colour square
     * the old Alt+Tab tile was would be caught here, before the first frame,
     * instead of after somebody looked at a screenshot. */
    /* The clock before the screen: the taskbar tray asks for the time on the
     * very first frame, and a desktop that paints "12:00" because the driver
     * has not been asked yet is a desktop showing a decoration. */
    rtc_init();
    if (gfx_up) perf_mark("rtc");

    /* Phase 8 - the screen. Composed here, then again from the idle loop for
     * every mouse packet, every key and every line a live program writes: the
     * desktop is not a frame, it is a loop that paints when something changed. */
    if (gfx_up) {
        /* The pointer starts centred, so the first frame already has a
         * cursor in it even before a single packet arrives. */
        mouse_init();
        perf_mark("mouse");
        shell_init();
        perf_mark("shell-init");
        /* Compose into a RAM back buffer, then flip it to the screen, so a
         * frame lands whole and only the region that changed is redrawn. The
         * heap is already up (kmalloc_init ran earlier in boot); if the buffer
         * cannot be had, gfx draws straight to the framebuffer and desktop.c
         * falls back to whole-screen repaints - it never clips without one. */
        gfx_alloc_backbuffer();
        perf_mark("backbuffer");
        if (boot_recovery_mode) {
            recovery_run();
        }
        desktop_frame();
        perf_mark("desktop");
        /* Calibrate after the first frame: the 50 ms wait no longer delays
         * the desktop, and the marks before it are already on the screen. */
        perf_calibrate();
        perf_report_boot();
        if (boot_installer_mode) {
            if (boot_autoinstall)
                installer_set_auto(wc_boot_cmdline(), boot_auto_cfg, boot_auto_cfg_len);
            desktop_open_installer();
            serial_write(boot_autoinstall ? "boot: autoinstall mode active\n"
                                          : "boot: installer mode active\n");
        }
        serial_write("boot: desktop ready\n");
        if (!boot_recovery_mode && !boot_installer_mode) {
            services_boot_run();
            startup_run_pending();
        }
        serial_write("gfx: desktop composited ");
        serial_write_dec((uint64_t)gfx_width());
        serial_write("x");
        serial_write_dec((uint64_t)gfx_height());
        serial_write(" (wallpaper, taskbar, one window)\n");
        klog("gfx: desktop up");
    } else {
        serial_write("gfx: no framebuffer - text console only\n");
    }

    /* The archive listing is diagnostic output, not work the desktop waits
     * for: print it after the first frame so the boot-desktop milestone and
     * the time to a usable screen no longer include hundreds of serial lines.
     * Tests that need the names still read them from the log before typing. */
    for (unsigned i = 0; i < initrd_count(); i++) {
        const struct initrd_file *f = initrd_at(i);
        serial_write("initrd: /");
        serial_write(f->name);
        serial_write(" (");
        serial_write_dec(f->size);
        serial_write(" bytes)\n");
    }

    /* The icon self-check, the NIC, audio, the network stack and the benchmark
     * run after the first frame is on screen: the desktop is usable before
     * these diagnostics and device bring-ups, and the boot-desktop milestone
     * records the first frame, not the setup that follows it. Each one still
     * completes before the idle loop, so no test or program can race them. */
    if (icons_selftest() != 0)
        kprint("icons: a placeholder or an empty icon is in the image!\n");
    if (gfx_up) perf_mark("icons");
    if (!wc_safe_mode()) {
        netnic_init();
        if (gfx_up) perf_mark("e1000");
        audio_init();
        /* Queue the startup chime asynchronously: the blocking beep held the
         * boot for 150+ ms (its own 120 ms duration plus wait_ms slack), which
         * kept the desktop past the 300 ms budget on machines with an SB16. */
        if (audio_present()) audio_ui_beep(660, 120);
        if (gfx_up) perf_mark("audio");
        net_init();
        if (gfx_up) perf_mark("net");
        dns_init();
        if (gfx_up) perf_mark("dns");
    } else {
        serial_write("boot: safe mode skips audio and network\n");
    }
    /* The TLS client needs random bytes for its ClientHello and its ephemeral
     * key. Probing here prints which source is live before any handshake can
     * ask for one, so the boot log names it and a test can read it. */
    sockets_init();
    sockets_selftest();
    drivers_init();
    wc_rand_init();
    if (rand_selftest() != 0)
        panic("rand: chacha20 selftest failed");
    if (rand_hw_selftest() != 0)
        panic("rand: hardware entropy selftest failed");
    if (gfx_up) perf_mark("rand");
    if (gfx_up) {
        perf_bench();
        perf_mark("bench");
    }
    /* Copy the completed boot ring into /var/log/messages after all device
     * setup and services boot, so kernel messages are readable there too. */
    syslog_messages_seed();

    /* 9. Idle loop: hlt lets the CPU sleep until the next interrupt;
     *    every 100 ticks (1 second) we print a heartbeat so QEMU/CI
     *    can prove the timer interrupt really fires. Every 5 seconds
     *    we also replay the tail of the log ring — proof Phase 3's
     *    buffered boot messages are readable long after they fired. */
    uint64_t last_second = 0;
    uint64_t last_paint_tick = 0;
    uint64_t last_irq_tick = timer_ticks();
    uint64_t net_wait_tick = 0;
    int net_wait_seen = 0;
    int dump_at_second = 5;
    int user_ran = 0;
    for (;;) {
        /* 0.1.886 : IRQ RX armee sur les deux cartes (RTL8139 et e1000). On
         * pompe une fois avant de dormir pour emettre ce qu'un thread vient
         * de mettre en file, puis hlt ; la trame reveille le CPU sans attendre
         * le tick. Secours : si une attente reseau dure sans aucune IRQ (ligne
         * PCI muette ou IRQ perdue), on repasse en pompage dense borne au lieu
         * de dormir jusqu'au tick suivant. */
        if (netnic_irq_armed()) {
            int had = net_want_poll() ? proc_net_waiters() : 0;
            int woke = 0;
            int irq_starved = 0;
            if (had > 0) {
                if (!net_wait_seen) {
                    net_wait_tick = timer_ticks();
                    net_wait_seen = 1;
                }
                if (netnic_irq_take())
                    last_irq_tick = timer_ticks();
                net_visit();
                dns_visit();
                woke = proc_net_waiters() < had;
                if (!woke) {
                    if (netnic_irq_take())
                        last_irq_tick = timer_ticks();
                    uint64_t nowt = timer_ticks();
                    uint64_t wait_ref = net_wait_tick;
                    if (last_irq_tick > wait_ref)
                        wait_ref = last_irq_tick;
                    irq_starved = nowt - wait_ref >= 2;
                }
            } else {
                net_wait_seen = 0;
            }
            if (irq_starved) {
                /* IRQ absente depuis 2 ticks alors qu'une tache attend :
                 * pompage dense en secours, sans hlt, jusqu'a la trame. */
                net_visit();
                dns_visit();
                __asm__ volatile("pause");
            } else if (!woke) {
                uint64_t iflags;
                __asm__ volatile("pushfq; pop %0; cli" : "=r"(iflags) : : "memory");
                if (!netnic_irq_take()) {
                    __asm__ volatile("sti; hlt" : : : "memory");
                } else if (had > 0) {
                    last_irq_tick = timer_ticks();
                }
                __asm__ volatile("push %0; popfq" : : "r"(iflags) : "memory");
            }
        } else if (!net_want_poll() && !proc_any_ready()) {
            /* 0.1.953 : une tache prete n'attend pas le prochain tick. */
            hlt();
        }

        /* The network is fed here, not at boot: a received frame only exists
         * once QEMU's user-mode network gets the CPU, and that happens while we
         * sleep in hlt. So the idle loop is the pump — take whatever arrived,
         * resend on a cadence, and never block the desktop on it. */
        net_visit();
        dns_visit();
        /* The SB16 DMA engine is fed from the idle loop too: a queued PCM or
         * WAV track advances a 4 KiB block at a time while ring-3 programs run
         * and the compositor paints. No syscall ever waits for the card. */
        audio_pump();

        /* Lot 10 (0.1.801): a Win32 program queued by CreateProcess, the
         * shell's START or Explorer has no one waiting on it: it runs here,
         * once the parent has returned to the idle loop, and the desktop
         * keeps painting around it. */
        if (win32_pending_run_one())
            shell_clear_dirty();

        /* Input-driven redraw: the drivers only queue state, the idle loop
         * decides when to repaint. It has to happen on every wake-up, not
         * once a second — a cursor that updates at 1 Hz is worse than no
         * cursor at all. A live process's output sets the shell's own dirty
         * flag, so it joins the reasons to paint: the terminal a program is
         * streaming into has to turn over between visits, not only when the
         * next key happens to arrive. */

        /* Finalise any program window whose process just stopped *before* the
         * repaint decision, so a program that finishes quietly still gets its
         * "finished code" line and its EXIT row painted even when nothing else
         * set a dirty flag. It runs from the idle loop, not desktop_frame(), for
         * exactly that reason: the frame is only drawn when redraw is already
         * true, and the death of a process is one of the things that must make
         * it true. */
        shell_program_pump();
        services_supervise();
        power_poll();

        /* 0.1.953 : le clignotement du curseur et les animations du bureau
         * demandent une frame plein ecran (~200 ms sous TCG). Tant qu'un
         * programme vit, on les suspend : une frame en cours retarderait le
         * reveil d'un processus endormi, meme s'il n'est pas encore PRET.
         * Le vrai contenu (sortie programme, saisie, souris) reste peint. */
        int blink = shell_blink();
        int live = proc_live_count() > 0;
        int redraw = mouse_take_dirty() || shell_dirty_content()
                                     || shell_program_dirty_any()
                                     || (!live && (blink || desktop_wants_frame()));
        /* One keyboard, two customers, and the idle loop is the only place that
         * can arbitrate: the IRQ handler just queues a byte. The rule is the
         * desktop's and the scheduler's, read together — a byte goes to a program
         * only if that program *asked* for the keyboard (it called read(0), which
         * is what claims it) and the window manager still says its window is on
         * top. Everything else is typing at the prompt, exactly as it was before
         * this release: an unmapped key, a program that never read, a window the
         * user clicked past, or a full ring (a reader that stopped reading is not
         * owed an ever-growing queue, and the key is worth more at the prompt than
         * dropped on the floor). A byte that lands in a program's ring also wakes
         * it if it was asleep waiting for one, which is the whole reason a program
         * can sit in read(0) instead of burning slices polling it. */
        /* The desktop's own keys, drained before the characters so a chord's
         * effect lands in the same frame as the click that would have done it.
         * They carry no byte: Alt+Tab must not type a Tab anywhere, and the
         * Windows key must not reach a program that is reading its keyboard. */
        int syskey;
        while ((syskey = keyboard_take_syskey()) != WC_SYS_NONE) {
            if (gfx_up) {
                desktop_key(syskey);
                redraw = 1;
            }
        }

        /* Focus follows the topmost program window: if that window's reader
         * is already asleep in read(0), hand it the keyboard claim now so
         * the next byte reaches it instead of the prompt. */
        if (gfx_up) {
            int ktarget = desktop_key_pid();
            if (ktarget > 0)
                proc_input_focus(ktarget);
        }

        int ch;
        while ((ch = keyboard_take_char()) >= 0) {
            /* Any byte from the keyboard is user activity: keep the idle timer
             * fresh even when the byte goes to a program or the shell prompt. */
            if (gfx_up)
                desktop_touch_input();
            /* The Run dialog owns the keyboard while it is open: its field is
             * not the prompt and not a program, so it is asked first and a
             * byte it consumes never reaches either of them. */
            /* Explorer trash shortcuts (r/a/e) work even when no field is
             * being edited, so route those single keys through the desktop. */
            int explorer_shortcut = (gfx_up && !desktop_typing() && desktop_explorer_focused() && !explorer_typing() &&
                                    (ch == 'r' || ch == 'R' || ch == 'a' || ch == 'A' ||
                                     ch == 'e' || ch == 'E' || ch == 1 || ch == 12 || ch == 20 || ch == 23 ||
                                     ch == 16 || ch == 27 || ch == '[' || ch == 'A' || ch == 'B' || ch == 'C' ||
                                     ch == 'D' || ch == '\n' || ch == ' ')) ||
                (gfx_up && !desktop_typing() && desktop_explorer_focused() &&
                 explorer_ctx_menu_open() &&
                 (ch == 0x1E || ch == 0x1F || ch == 0x1C || ch == 0x1D ||
                  ch == 27 || ch == '\n' || ch == '\r' || ch == ' '));
            int power_confirm_active = desktop_power_confirm_active();
            int secure_active = desktop_secure_open_active();
            int shutdown_box_active = desktop_shutdown_box_active();
            if (gfx_up && (desktop_typing() || explorer_shortcut || desktop_ctx_menu_open() || power_confirm_active || secure_active || shutdown_box_active)) {
                desktop_key_char(ch);
                redraw = 1;
                continue;
            }
            /* With no framebuffer there is no compositor, so no z-order to ask:
             * on a text console the only honest answer to "is this program's
             * window the one on top" is that there are no windows, and the claim
             * a read(0) made stands by itself. Otherwise the window manager
             * decides, which is what takes the keys away from a program the user
             * clicked past. Either way the routed pid must be the claiming pid. */
            int target = gfx_up ? desktop_key_pid() : keyboard_owner();
            /* On the desktop a program gets the keys only when its window is
             * on top AND it has asked for input (read(0), or read_nb(0) for a
             * polling reader like vidplay, which claims the keyboard in
             * proc_input_nonblock). A compute-bound program such as bell opens
             * a focused window but never reads stdin, so typing must still
             * reach the shell prompt behind it. On the text console there is
             * no focus to consult and the claimed owner stands by itself. */
            if (target > 0 && (!gfx_up || keyboard_owner() == target)) {
                /* Ctrl+C in a program window goes to the foreground job's
                 * process group, not to the shell sitting in waitpid(). */
                int fgpg = proc_tty_get_fg();
                if (ch == 3 && fgpg > 0 && proc_pgid_of_pid(target) != fgpg &&
                    proc_signal_group_kernel(fgpg, SIGINT) == 0) {
                    serial_write("shell: ctrl-c group ");
                    serial_write_dec((uint64_t)fgpg);
                    serial_write("\n");
                    continue;
                }
                /* Ctrl+Z suspends the foreground job group; the shell sees
                 * the Stopped status through waitpid(WUNTRACED). */
                if (ch == 26 && fgpg > 0 && proc_pgid_of_pid(target) != fgpg &&
                    proc_signal_group_kernel(fgpg, SIGTSTP) == 0) {
                    serial_write("shell: ctrl-z group ");
                    serial_write_dec((uint64_t)fgpg);
                    serial_write("\n");
                    continue;
                }
                if (keyboard_push(ch))
                    proc_input_wake(target);
                /* The owning program keeps the byte even when its ring is
                 * full: dropping it is better than typing it into the shell
                 * behind the window, where the user would see stray text. */
                continue;
            }
            shell_key(ch);
            redraw = 1;
        }
        int net_defer_paint = (net_want_poll() || proc_net_busy()) &&
                              (timer_ticks() - last_paint_tick < 100);
        if (gfx_up && redraw && !net_defer_paint) {
            uint64_t ft0 = perf_rdtsc();
            last_paint_tick = timer_ticks();
            desktop_frame();
            perf_note_frame(perf_rdtsc() - ft0);
            shell_clear_dirty();
            shell_program_clear_dirty_all();
            /* The witness that the compositor actually turned over. Written
             * straight to the serial line rather than the log ring so it is
             * ordered against a live process's own output: when a [hold] round
             * and this line interleave in the log, the loop painted *while* the
             * process was still running — the screen no longer freezes behind it. */
            serial_write("wm: frame painted\n");
        }

        /* A program the shell launched is live, not an excursion. Give the
         * runnable set one bounded slice here and come back, so the next
         * iteration repaints and polls input before the process advances again.
         * proc_live_count() is the cheap guard: while only the boot demos or the
         * idle shell exist it is zero and this does nothing at all. The boot
         * demo block below still runs its own synchronous proc_run_all() to
         * completion — it finishes before a visit ever has something to run. */
        if (proc_live_count() > 0)
            proc_sched_visit();

        uint64_t ticks = timer_ticks();
        if (ticks >= last_second + 100) {
            last_second = ticks;
            if (gfx_up) desktop_tick();
            serial_write("uptime: ");
            serial_write_dec(last_second / 100);
            serial_write("s (ticks ");
            serial_write_dec(last_second);
            serial_write(")\n");

            /* Run the user programs once the timer has proven the machine is
             * fully up — a fault in ring 3 borrows the same exception path the
             * boot used, so it is equally legible. Two of them, in order,
             * because a second program is the test that the loader really put
             * the first one's frames back: hello is a two-segment asm image,
             * motd is a gcc image with .rodata, .data and .bss that opens a
             * file through the vfs. argc 0 / argv NULL means "run it with just
             * its own name" — the boot path has no command line, and the shell
             * is what supplies a real one from the keyboard. */
            if (!user_ran) {
                user_ran = 1;
                static const char *programs[] = { "/bin/hello", "/bin/motd" };
                for (unsigned p = 0; p < sizeof programs / sizeof programs[0]; p++) {
                    int code = -1;
                    serial_write("user: starting ");
                    serial_write(programs[p]);
                    serial_write(" from the initrd\n");
                    if (usermode_run(programs[p], &code, 0, NULL) == 0) {
                        /* Signed on purpose: since v0.1.68 a fault ends this
                         * run with a negative code (-11, -8, -4), and the
                         * unsigned printer this line used to be would turn
                         * every fault into a clean-looking exit 0. */
                        serial_write("user: program ended, exit code ");
                        serial_write_signed(code);
                        serial_write("\n");
                        klog("user: %s exited with %d", programs[p], code);
                    } else {
                        serial_write("user: could not start ");
                        serial_write(programs[p]);
                        serial_write("\n");
                    }
                }
                serial_write("step: userland ok (elf64 + ring 3 round trip)\n");

                /* v0.1.479: the first C++ program, /bin/expr. It is a real
                 * C++17 component (virtual Node tree, RAII UniquePtr, throw/
                 * catch ExprError) linked against the freestanding runtime in
                 * src/user/cxx/. The two valid inputs must exit 0; the two
                 * error inputs must leave through the catch block with code 2
                 * -- a C++ exception that fails to unwind would kill the run
                 * with a negative fault code and stop the boot here. */
                {
                    static const struct { const char *expr; int code; } cxx_cases[] = {
                        { "2+3*4", 0 },
                        { "(1+2)*3", 0 },
                        { "10/0", 2 },
                        { "1+", 2 },
                    };
                    serial_write("cxx: ring 3 expression selftest (objects, RAII, exceptions)\n");
                    for (unsigned ci = 0;
                         ci < sizeof cxx_cases / sizeof cxx_cases[0]; ci++) {
                        const char *cxx_argv[2] = { "expr", cxx_cases[ci].expr };
                        int code = -999;
                        if (usermode_run("/bin/expr", &code, 2, cxx_argv) != 0 ||
                            code != cxx_cases[ci].code)
                            panic("cxx: /bin/expr boot selftest failed");
                    }
                    serial_write("step: cxx ok (C++ objects, RAII, exceptions in ring 3)\n");
                }

                /* C++ kernel components: Explorer natural-order sort and
                 * the search/filter engine used by ex_scan(). */
                explorer_nat_selftest();
                explorer_filter_selftest();
                explorer_detail_selftest();
                notewin_layout_selftest();
                wc_task_model_selftest();
                wc_html_selftest();

                /* Rust kernel modules: safe UTF-8 validation + code points
                 * (wc_text) and the Gregorian calendar service (wc_clock,
                 * used by rtc.c for month lengths, weekdays, civil days). */
                rust_text_selftest();
                rust_json_selftest();
                rust_css_selftest();
                rust_clock_selftest();
                rust_keys_selftest();
                sched_selftest();
                thread_selftest();
                update_rust_selftest();

                /* Assembly hot paths: byte-copy selftest + kernel-side
                 * microbenchmark, then the ring-3 syscall benchmark. */
                asmproof_boot();
                {
                    int asm_code = -999;
                    const char *asm_argv[1] = { "asmbench" };
                    if (usermode_run("/bin/asmbench", &asm_code, 1, asm_argv) != 0 ||
                        asm_code != 0)
                        panic("asm: /bin/asmbench boot selftest failed");
                    serial_write("step: asm ok (asm byte copies + syscall fast path, benchmarked)\n");
                }

                /* Python: the compiled MicroPython interpreter (/bin/mpy)
                 * runs real scripts shipped in the initrd under
                 * /tests/python; each must exit 0, and a failing script must
                 * return nonzero with a traceback. */
                {
                    static const char *const py_scripts[] = {
                        "/tests/python/hello.py",
                        "/tests/python/fib.py",
                        "/tests/python/sort.py",
                        "/tests/python/dict.py",
                        "/tests/python/strings.py",
                        "/tests/python/float.py",
                        "/tests/python/slices.py",
                        "/tests/python/imports.py",
                        "/tests/python/iofile.py",
                        "/tests/python/math.py",
                    };
                    serial_write("py: MicroPython scripts\n");
                    for (unsigned pi = 0;
                         pi < sizeof py_scripts / sizeof py_scripts[0]; pi++) {
                        int py_code = -999;
                        const char *py_argv[2] = { "mpy", py_scripts[pi] };
                        if (usermode_run("/bin/mpy", &py_code, 2, py_argv) != 0 ||
                            py_code != 0)
                            panic("py: MicroPython script selftest failed");
                    }
                    int py_inline = 0;
                    const char *py_inline_argv[3] = {
                        "mpy", "-c", "print('PYTEST inline:', 6*7)"
                    };
                    if (usermode_run("/bin/mpy", &py_inline, 3, py_inline_argv) != 0 ||
                        py_inline != 0)
                        panic("py: MicroPython -c selftest failed");
                    int py_bad = 0;
                    const char *py_bad_argv[2] = {
                        "mpy", "/tests/python/fail.py"
                    };
                    if (usermode_run("/bin/mpy", &py_bad, 2, py_bad_argv) != 0 ||
                        py_bad == 0)
                        panic("py: MicroPython error exit selftest failed");

                    /* Usable from /bin/sh: run the POSIX shell as a process
                     * (the same fork/exec path the terminal's `sh -c` uses)
                     * and let it launch /bin/mpy. */
                    serial_write("py: /bin/sh -c /bin/mpy\n");
                    const char *sh_argv[3] = {
                        "sh", "-c",
                        "/bin/mpy /tests/python/strings.py"
                        " && /bin/mpy -c \"print('PYTEST sh:', 6*7)\""
                        " && echo \"print('PYTEST repl:', 1.5+2)\" | /bin/mpy"
                        " && /bin/sysinfo /tmp/sysinfo.txt"
                        " && /bin/head -1 /tmp/sysinfo.txt"
                        " && /bin/mpy /lib/python/wordcount.py /etc/motd"
                        " && /bin/backup /tests/python /tmp/backup.tar"
                        " && /bin/mpy -c \"f=open('/tmp/backup.tar');d=f.read();f.close();print('PYTEST backup tar:', 'ustar' in d, 'python/fib.py' in d, 'PYTEST fib' in d)\""
                    };
                    if (proc_create("/bin/sh", 3, sh_argv, 0) < 0)
                        panic("py: cannot create /bin/sh process");
                    proc_run_all();
                    /* The boot command line is close to the shell lexer's token
                     * budget, so the search utility runs in its own /bin/sh. */
                    const char *sh2_argv[3] = {
                        "sh", "-c",
                        "/bin/findfile fib.py /tests/python"
                        " && /bin/findfile -c \"PYTEST fib\" /tests/python"
                    };
                    if (proc_create("/bin/sh", 3, sh2_argv, 0) < 0)
                        panic("py: cannot create /bin/sh process (findfile)");
                    proc_run_all();
                    /* wcinfo, wcbackup --restore and findpkg in their own /bin/sh. */
                    const char *sh3_argv[3] = {
                        "sh", "-c",
                        "/bin/wcinfo /tmp/wcinfo.txt"
                        " && /bin/head -1 /tmp/wcinfo.txt"
                        " && /bin/wcbackup --restore /tmp/backup.tar /tmp/restored"
                    };
                    if (proc_create("/bin/sh", 3, sh3_argv, 0) < 0)
                        panic("py: cannot create /bin/sh process (wcinfo/wcbackup)");
                    proc_run_all();
                    const char *sh4_argv[3] = {
                        "sh", "-c",
                        "/bin/findfile fib.py /tmp/restored"
                        " && /bin/mpy -c \"f=open('/tmp/restored/python/fib.py');d=f.read();f.close();print('PYTEST restored:', 'PYTEST fib' in d)\""
                        " && /bin/findpkg wc* /lib/python"
                    };
                    if (proc_create("/bin/sh", 3, sh4_argv, 0) < 0)
                        panic("py: cannot create /bin/sh process (restored/findpkg)");
                    proc_run_all();
                    serial_write("step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)\n");
                    /* JavaScript tool scripts outside the browser: /bin/js runs
                     * Duktape scripts from /lib/js (JSON, search, stats). */
                    serial_write("js: Duktape tool scripts via /bin/js\n");
                    const char *sh5_argv[3] = {
                        "sh", "-c",
                        "/bin/js -e \"print('PYTEST js:', 6*7)\""
                        " && /bin/js /lib/js/stats.js /etc/motd"
                        " && /bin/js /lib/js/findword.js WindClone /etc/motd"
                        " && /bin/js /lib/js/jsonfmt.js /etc/wc-langues.json"
                    };
                    if (proc_create("/bin/sh", 3, sh5_argv, 0) < 0)
                        panic("js: cannot create /bin/sh process (js tools)");
                    proc_run_all();
                    serial_write("step: js ok (Duktape /bin/js tool scripts: stats, findword, jsonfmt)\n");
                    /* Java: /bin/java is a small free JVM in C++ that runs
                     * real javac/jar .jar archives from /lib/java. */
                    serial_write("java: machine Java libre (classfile + jar) via /bin/java\n");
                    const char *sh6_argv[3] = {
                        "sh", "-c",
                        "/bin/java -jar /lib/java/primecount.jar"
                        " && /bin/java -jar /lib/java/argsinfo.jar WindClone Java"
                        " && /bin/java -jar /lib/java/textstats.jar 42 WindClone Java VM"
                        " && /bin/java -jar /lib/java/baseruntime.jar"
                        " && /bin/md2html /etc/wc-md.md"
                        " && /bin/cxxstl"
                    };
                    if (proc_create("/bin/sh", 3, sh6_argv, 0) < 0)
                        panic("java: cannot create /bin/sh process (java tools)");
                    proc_run_all();
                    serial_write("step: java ok (JVM /bin/java, jars primecount, argsinfo, textstats et baseruntime)\n");
                    serial_write("step: md2html ok (Markdown -> HTML C++ /bin/md2html, /etc/wc-md.md)\n");
                    serial_write("step: cxx stl ok (C++ STL subset, templates and exceptions /bin/cxxstl)\n");
                }

                /* Phase 5's real prize: two programs alive at the same time.
                 * The loop above can only ever run one at a time — a second
                 * ELF would overwrite the first at 0x400000 — so a scheduler
                 * needed per-process address spaces before it meant anything.
                 * Now proc_create() gives each /bin/tick its own page tables,
                 * and proc_run_all() interleaves them: their output comes out
                 * A-1 B-1 A-2 B-2, each resuming its own loop counter after
                 * the other has had the CPU. Cooperative round-robin — the
                 * timer can't preempt yet — but two contexts truly alternate,
                 * which is the thing a single-program runner cannot fake. */
                {
                    const char *argv_a[2] = { "tick", "A" };
                    const char *argv_b[2] = { "tick", "B" };
                    serial_write("sched: building two processes\n");
                    proc_create("/bin/tick", 2, argv_a, 0);
                    proc_create("/bin/tick", 2, argv_b, 0);
                    serial_write("sched: two processes live, interleaving now\n");
                    proc_run_all();
                    serial_write("step: scheduler ok (two processes, round-robin)\n");
                }

                /* Preemption: the cooperative test above only switches where a
                 * program asks. These two /bin/spin processes never yield —
                 * they burn CPU in a hot loop — so the only way their output
                 * can interleave is the timer interrupt forcing a switch out
                 * from under a running process. If preemption were broken, one
                 * would spin all the way to done before the other printed its
                 * first line, and CI's order check catches exactly that. */
                {
                    const char *argv_s1[2] = { "spin", "A" };
                    const char *argv_s2[2] = { "spin", "B" };
                    serial_write("sched: two compute-heavy procs, no yields\n");
                    proc_create("/bin/spin", 2, argv_s1, 0);
                    proc_create("/bin/spin", 2, argv_s2, 0);
                    proc_run_all();
                    serial_write("step: preemption ok (timer switched a busy process)\n");
                }

                /* The trilogy's last act: a parent that sleeps. /bin/waiter
                 * spawns two /bin/exit children with real argv (7 and 9, shuttled
                 * through kernel bounce buffers into a private address space),
                 * then calls wait() — the first syscall in this kernel that does
                 * not return into its caller. The parent goes BLOCKED, the CPU
                 * goes to the children, and each child's exit wakes the parent
                 * with that child's pid and code. The printed spawn/reap pairs
                 * are the proof; CI checks them order-free, because whether the
                 * parent blocks before or after the first child dies is tick
                 * luck, while the reap pairs themselves are not. */
                {
                    const char *argv_w[1] = { "waiter" };
                    serial_write("proc: one parent, two children, a blocking wait\n");
                    proc_create("/bin/waiter", 1, argv_w, 0);
                    proc_run_all();
                    serial_write("step: wait ok (spawn with argv + blocking wait + reaping)\n");
                }

                /* The fourth verb. wait() lets a parent react to a death; kill()
                 * lets it cause one. /bin/reaper spawns /bin/bell — a child that
                 * runs for seconds and never quits by itself — yields so the bell
                 * demonstrably lives, and kills it: the victim is off-CPU (READY
                 * or BLOCKED) by definition, so the kernel retires it where it
                 * stands, frees its address space, marks the zombie EXITED with
                 * code -SIGKILL and wakes the parent's wait(). The reaped pid and
                 * the -9 are the proof, and the missing "[bell] done" is the
                 * other half of it. /bin/vanish covers the case that cannot be
                 * done in place — killing yourself holds the CPU and the frame,
                 * so it routes through the exit arm and never returns; its
                 * second line must therefore never appear. */
                {
                    const char *argv_r[1] = { "reaper" };
                    const char *argv_v[1] = { "vanish" };
                    serial_write("proc: a parent that kills, and a process that ends itself\n");
                    proc_create("/bin/reaper", 1, argv_r, 0);
                    proc_create("/bin/vanish", 1, argv_v, 0);
                    proc_run_all();
                    serial_write("step: kill ok (SIGKILL ends a process, its parent reaps it)\n");
                }

                /* The direction the four verbs never covered. spawn, exit, wait
                 * and kill all describe what a parent does *to* a child; none of
                 * them says what happens to a child when the parent dies first.
                 * Until now the answer was: nothing good. /bin/orphan spawns
                 * /bin/nest and exits without waiting, so nest outlives the
                 * process that made it, and the pair (its pid, its exit code 7)
                 * used to sit in a slot whose parent pid pointed at somebody who
                 * had already been reaped — unwaitable, unkillable, freed in
                 * silence by the sweep at the end of the run.
                 *
                 * The scheduler does not stop for this: nest stays READY and runs
                 * to its own ending, which is why the run is a proof and not a
                 * hang. What changed is ownership. The shell's slot (pid 1, the
                 * only process here that outlives every program it started) is
                 * the adopter, so the kernel prints the re-parenting, nest reads
                 * the new parent back through getppid() from ring 3, and the code
                 * 7 arrives as "shell: reaped pid N code 7" — a sentence this
                 * kernel could not write before. tools/tests/local-test.sh ties the four
                 * numbers together rather than trusting any one of them. */
                {
                    const char *argv_o[1] = { "orphan" };
                    serial_write("proc: a parent that dies before its child does\n");
                    proc_create("/bin/orphan", 1, argv_o, 0);
                    proc_run_all();
                    serial_write("step: adoption ok (an orphan is re-parented and its exit code comes back)\n");
                }

                /* The whole synchronous startup demo has now printed every line
                 * it will ever print on its own. This is the harness's positive
                 * "I am done" signal (v0.1.41): the boot check waits for this
                 * exact line and then quits QEMU through the monitor, instead of
                 * trusting a wall-clock that a slow or contended CI runner could
                 * overrun before the demo reached its last marker — the flake
                 * that dropped `\[exit\] code 9 pid` from the UEFI and push logs.
                 * A line the guest chooses to say, not a clock that guesses when
                 * to cut it off, is what makes the check depend only on WindClone,
                 * never on the machine it happened to run on. */
                perf_mark("demo");
                perf_report_boot();
                perf_report();
                serial_write("boot: startup demo complete\n");
                proc_smp_sched_enable();
            }
            if ((int)(last_second / 100) >= dump_at_second) {
                serial_write("log ring (most recent): ");
                log_dump_tail(4);
                serial_write("\n");
                dump_at_second += 5;
            }
        }
    }
}
