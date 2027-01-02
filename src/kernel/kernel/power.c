/* WindClone — leaving the machine, cleanly (0.1.932).
 *
 * Three real ways out:
 *   - ACPI S5: the RSDP is found in the BIOS area, the RSDT/XSDT it points at
 *     is walked to the FACP/FADT table, and the PM1a control and event ports
 *     plus the reset register are read at boot. Writing SLP_TYP(5) | SLP_EN to
 *     PM1a_CNT removes power; QEMU without -no-shutdown exits for good.
 *   - ACPI reset register, then the 8042 reset line, then a triple fault.
 *   - The ACPI power button: a short press asks for a clean shutdown, a long
 *     press cuts power at once. Both requests are logged.
 *
 * Before power is removed the kernel logs the short shutdown message, saves
 * sessions, syncs every mounted filesystem (ext2 included), stops services
 * and unmounts the removable filesystems.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "power.h"
#include "io.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "disk.h"
#include "notewin.h"
#include "explorer.h"
#include "gfx.h"
#include "vfs.h"
#include "services.h"
#include "string.h"

static struct {
    int      found;
    int      have_reset;
    uint16_t pm1a_evt;
    uint16_t pm1a_cnt;
    uint8_t  reset_space;
    uint8_t  reset_width;
    uint64_t reset_addr;
    uint8_t  reset_value;
} acpi;

static uint8_t rsdp_checksum(const uint8_t *p, int len)
{
    uint8_t sum = 0;
    for (int i = 0; i < len; i++)
        sum = (uint8_t)(sum + p[i]);
    return sum;
}

/* ACPI tables live in reserved memory the HHDM does not necessarily map.
 * Give them a private virtual window instead of trusting the direct map:
 * every table is reached through pages we mapped ourselves, uncached. */
#define ACPI_MAP_BASE 0xffffc00000000000ULL

static const uint8_t *acpi_map(uint64_t phys, uint32_t len)
{
    uint64_t page = phys & ~0xFFFULL;
    uint32_t need = (uint32_t)(phys & 0xFFFULL) + len;
    uint32_t pages = (need + 4095u) / 4096u;
    if (pages == 0)
        pages = 1;
    if (pages > 32)
        pages = 32;
    for (uint32_t i = 0; i < pages; i++)
        paging_map_page(ACPI_MAP_BASE + page + (uint64_t)i * 4096,
                        page + (uint64_t)i * 4096,
                        PTE_PRESENT | PTE_WRITE | PTE_PCD);
    return (const uint8_t *)(ACPI_MAP_BASE + phys);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* The RSDP is either in the first KiB of the EBDA or in the BIOS ROM area,
 * 16-byte aligned. Both are below 1 MiB and neither is RAM, so Limine's HHDM
 * leaves them unmapped: map the two windows ourselves, uncached, before the
 * first byte is read. */
static const uint8_t *find_rsdp(void)
{
    static const uint32_t windows[][2] = {
        { 0x9F000, 0xA0000 },
        { 0xE0000, 0x100000 },
    };

    for (int w = 0; w < 2; w++) {
        for (uint32_t a = windows[w][0]; a < windows[w][1]; a += 4096)
            paging_map_page(ACPI_MAP_BASE + a, a,
                            PTE_PRESENT | PTE_WRITE | PTE_PCD);
    }

    for (int w = 0; w < 2; w++) {
        for (uint32_t a = windows[w][0]; a + 20 <= windows[w][1]; a += 16) {
            const uint8_t *p = (const uint8_t *)(ACPI_MAP_BASE + a);
            if (p[0] == 'R' && p[1] == 'S' && p[2] == 'D' && p[3] == ' ' &&
                p[4] == 'P' && p[5] == 'T' && p[6] == 'R' && p[7] == ' ' &&
                rsdp_checksum(p, 20) == 0)
                return p;
        }
    }
    return NULL;
}

static void power_log(const char *msg)
{
    serial_write("power: ");
    serial_write(msg);
    serial_write("\n");
    int64_t fd = vfs_open_flags("/var/log/power.log",
                                WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND);
    if (fd >= 0) {
        vfs_write(fd, "power: ", 7);
        vfs_write(fd, msg, strlen(msg));
        vfs_write(fd, "\n", 1);
        vfs_close(fd);
    }
}

/* Read FADT at boot: PM1a event/control blocks and the reset register. */
void power_init(void)
{
    if (acpi.found)
        return;
    const uint8_t *rsdp = find_rsdp();
    if (rsdp == NULL) {
        serial_write("power: no RSDP, ACPI shutdown unavailable\n");
        return;
    }

    uint8_t rev = rsdp[15];
    uint64_t root = 0;
    if (rev >= 2)
        root = rd64(rsdp + 24);       /* XSDT */
    if (root == 0)
        root = rd32(rsdp + 16);       /* RSDT */
    if (root == 0)
        return;

    const uint8_t *sdt = acpi_map(root, 36);
    int xsdt = (sdt[0] == 'X' && sdt[1] == 'S' && sdt[2] == 'D' && sdt[3] == 'T');
    int rsdt = (sdt[0] == 'R' && sdt[1] == 'S' && sdt[2] == 'D' && sdt[3] == 'T');
    if (xsdt == 0 && rsdt == 0) {
        /* RSDP rev 2 may carry an XSDT address QEMU leaves empty; try RSDT. */
        root = rd32(rsdp + 16);
        if (root == 0)
            return;
        sdt = acpi_map(root, 36);
        rsdt = (sdt[0] == 'R' && sdt[1] == 'S' && sdt[2] == 'D' && sdt[3] == 'T');
        if (!rsdt)
            return;
    }
    int entry = xsdt ? 8 : 4;
    uint32_t len = rd32(sdt + 4);
    if (len < 36 || len > 32768)
        len = 4096;
    sdt = acpi_map(root, len);

    for (uint32_t off = 36; off + (uint32_t)entry <= len; off += (uint32_t)entry) {
        uint64_t addr = xsdt ? rd64(sdt + off) : rd32(sdt + off);
        if (addr == 0)
            continue;
        const uint8_t *t = acpi_map(addr, 276);
        if (t[0] != 'F' || t[1] != 'A' || t[2] != 'C' || t[3] != 'P')
            continue;

        uint32_t fadt_len = rd32(t + 4);
        uint16_t evt = (uint16_t)rd32(t + 0x38);
        uint16_t cnt = (uint16_t)rd32(t + 0x40);
        if (cnt == 0) {
            serial_write("power: FADT has no PM1a control port\n");
            return;
        }
        acpi.pm1a_evt = evt;
        acpi.pm1a_cnt = cnt;
        if (fadt_len >= 0x84) {
            uint8_t space = t[0x74];
            uint8_t width = t[0x75];
            uint64_t raddr = rd64(t + 0x78);
            uint8_t rval = t[0x80];
            if (raddr != 0 && width > 0 && space == 1 && raddr <= 0xFFFF) {
                acpi.have_reset = 1;
                acpi.reset_space = space;
                acpi.reset_width = width;
                acpi.reset_addr = raddr;
                acpi.reset_value = rval ? rval : (uint8_t)0x06;
            }
        }
        acpi.found = 1;
        serial_write("power: ACPI FADT rev ");
        serial_write_dec(rev);
        serial_write(" pm1a_evt=");
        serial_write_hex(evt);
        serial_write(" pm1a_cnt=");
        serial_write_hex(cnt);
        serial_write(" reset=");
        if (acpi.have_reset) {
            serial_write_hex(acpi.reset_addr);
            serial_write("/");
            serial_write_hex(acpi.reset_value);
        } else {
            serial_write("none");
        }
        serial_write("\n");
        serial_write("power: ACPI S5 at port ");
        serial_write_hex(acpi.pm1a_cnt);
        serial_write("\n");
        /* Enable the power-button fixed event (PWRBTN_EN) so the ACPI SCI
         * status bit latches for the polled short-press handler. */
        if (evt != 0) {
            uint16_t en = inw((uint16_t)(evt + 2));
            outw((uint16_t)(evt + 2), (uint16_t)(en | 0x0100u));
        }
        return;
    }
    serial_write("power: no FACP table, ACPI shutdown unavailable\n");
}

static void power_screen_message(void)
{
    if (!gfx_ready())
        return;
    int W = gfx_width(), H = gfx_height();
    gfx_fill(0, 0, W, H, 0x000000);
    const char *title = "WindClone";
    const char *msg = "Arrêt de WindClone…";
    gfx_text_ui_bold(W / 2 - gfx_text_ui_width(title) / 2, H / 2 - 34,
                     title, 0xFFFFFF);
    gfx_text_ui(W / 2 - gfx_text_ui_width(msg) / 2, H / 2,
                msg, 0xFFFFFF);
    gfx_flip();
}

/* Common clean path for shutdown and reboot. */
static void power_begin(const char *reason)
{
    if (strcmp(reason, "reboot") == 0)
        power_log("reboot requested");
    else
        power_log("shutdown requested");
    power_log("Arrêt de WindClone…");
    power_screen_message();

    notewin_session_save();
    explorer_session_save();

    /* 1. sync all mounted filesystems (ext2 included). */
    power_log("syncing filesystems");
    (void)vfs_sync_all();

    /* 2. stop services (respawn entries and /etc/rc.shutdown). */
    services_shutdown();

    /* 3. final sync and unmount of removable filesystems. */
    power_log("umounting filesystems");
    (void)vfs_shutdown();
}

static void power_hw_off(void)
{
    if (acpi.found && acpi.pm1a_cnt != 0) {
        serial_write("power: ACPI S5 write ");
        serial_write_hex((uint16_t)((5u << 10) | (1u << 13)));
        serial_write("\n");
        /* SLP_TYP = 5 (S5), SLP_EN = bit 13. */
        outw(acpi.pm1a_cnt, (uint16_t)((5u << 10) | (1u << 13)));
        for (volatile int i = 0; i < 2000000; i++)
            __asm__ volatile("pause");
    }

    /* QEMU's own ACPI PM port when no table was found; harmless elsewhere. */
    outw(0x604, 0x2000);
    for (volatile int i = 0; i < 1000000; i++)
        __asm__ volatile("pause");
    outw(0xB000, 0x2000);
    for (volatile int i = 0; i < 1000000; i++)
        __asm__ volatile("pause");

    serial_write("power: halted, power off failed\n");
    for (;;)
        __asm__ volatile("cli; hlt");
}

void power_shutdown(void)
{
    power_begin("shutdown");
    power_hw_off();
}

static void power_hw_reset(void)
{
    if (acpi.have_reset && acpi.reset_addr != 0) {
        serial_write("power: ACPI reset port ");
        serial_write_hex(acpi.reset_addr);
        serial_write("\n");
        outb((uint16_t)acpi.reset_addr, acpi.reset_value);
        for (volatile int i = 0; i < 2000000; i++)
            __asm__ volatile("pause");
    }

    /* Pulse the 8042 reset line. Proper hardware wants the controller's own
     * input buffer to be empty first; a short bounded wait is enough here. */
    for (int i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0)
            break;
        io_wait();
    }
    serial_write("power: 8042 reset\n");
    outb(0x64, 0xFE);

    /* If the controller ignored it, a triple fault resets the CPU on every
     * machine that has an IDT - including this one. */
    for (volatile int i = 0; i < 1000000; i++)
        __asm__ volatile("pause");
    __asm__ volatile("lidt %0" : : "m"(*(const uint8_t *)0));
    __asm__ volatile("int3");

    for (;;)
        __asm__ volatile("cli; hlt");
}

void power_reboot(void)
{
    power_begin("reboot");
    power_hw_reset();
}

/* ACPI power button: short press asks for the clean shutdown path. */
void power_button_short(void)
{
    power_log("bouton d'alimentation: appui court, demande d'arret propre");
    power_shutdown();
}

/* Long press: cut power at once, without syncing or unmounting. */
void power_button_long(void)
{
    power_log("bouton d'alimentation: appui long, coupure nette");
    power_hw_off();
}

/* Called from the idle loop. The ACPI fixed power-button status bit is polled
 * instead of wiring an SCI handler, so the request works before any AML
 * interpreter exists. A short press clears the bit and starts clean shutdown. */
void power_poll(void)
{
    if (!acpi.found || acpi.pm1a_evt == 0)
        return;
    uint16_t sts = inw(acpi.pm1a_evt);
    if ((sts & 0x0100u) == 0)          /* PWRBTN_STS */
        return;
    outw(acpi.pm1a_evt, 0x0100u);      /* write 1 to clear */
    power_button_short();
}
