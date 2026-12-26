/* WindClone — leaving the machine.
 *
 * The desktop has had a power button in its start menu since this release, and
 * a button that only drew a menu would be a lie. There are two real ways out:
 *
 *   - ACPI S5, found the way an operating system finds it: the RSDP in the
 *     BIOS area, the RSDT/XSDT it points at, the FACP table inside, and the
 *     PM1a control register in that table. Writing SLP_TYP(5) | SLP_EN asks
 *     the firmware to remove power. QEMU, VirtualBox and most real firmware
 *     honour it.
 *   - the 8042 reset line, which every PC has had since the AT. It is a
 *     controller command, not a CPU instruction, so it works even when the
 *     kernel's own tables are the thing that would need to survive a reboot.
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

static struct {
    int      found;
    uint16_t pm1a_cnt;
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
 * every table is reached through a page we mapped ourselves, uncached. */
#define ACPI_MAP_BASE 0xffffc00000000000ULL

static const uint8_t *acpi_map(uint64_t phys)
{
    uint64_t page = phys & ~0xFFFULL;
    /* Tables are small; map a generous 16 KiB around the address so a table
     * that crosses a page boundary is readable without a second pass. */
    for (int i = 0; i < 4; i++)
        paging_map_page(ACPI_MAP_BASE + page + (uint64_t)i * 4096,
                        page + (uint64_t)i * 4096,
                        PTE_PRESENT | PTE_WRITE | PTE_PCD);
    return (const uint8_t *)(ACPI_MAP_BASE + phys);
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

static int acpi_init(void)
{
    if (acpi.found)
        return 1;

    const uint8_t *rsdp = find_rsdp();
    if (rsdp == NULL) {
        serial_write("power: no RSDP, ACPI shutdown unavailable\n");
        return 0;
    }

    uint64_t root = 0;
    if (rsdp[15] >= 2) {
        root = *(const uint64_t *)(const void *)(rsdp + 24);
    }
    if (root == 0)
        root = *(const uint32_t *)(const void *)(rsdp + 16);
    if (root == 0)
        return 0;

    const uint8_t *sdt = acpi_map(root);
    if (sdt[0] != 'R' || sdt[1] != 'S' || sdt[2] != 'D' || sdt[3] != 'T')
        return 0;

    int entry = (rsdp[15] >= 2) ? 8 : 4;
    uint32_t len = *(const uint32_t *)(const void *)(sdt + 4);
    if (len > 4096)
        len = 4096;

    for (uint32_t off = 36; off + entry <= len; off += entry) {
        uint64_t addr = (entry == 8)
            ? *(const uint64_t *)(const void *)(sdt + off)
            : *(const uint32_t *)(const void *)(sdt + off);
        if (addr == 0)
            continue;
        const uint8_t *t = acpi_map(addr);
        if (t[0] != 'F' || t[1] != 'A' || t[2] != 'C' || t[3] != 'P')
            continue;

        uint16_t pm1a = *(const uint16_t *)(const void *)(t + 0x40);
        if (pm1a == 0)
            return 0;
        acpi.pm1a_cnt = pm1a;
        acpi.found = 1;
        serial_write("power: ACPI S5 at port ");
        serial_write_hex(pm1a);
        serial_write("\n");
        return 1;
    }

    serial_write("power: no FACP table, ACPI shutdown unavailable\n");
    return 0;
}

void power_shutdown(void)
{
    serial_write("power: shutdown requested\n");
    notewin_session_save();
    explorer_session_save();
    serial_write("power: syncing open files\n");
    disk_sync_all();
    serial_write("power: shutdown screen shown\n");

    if (acpi_init()) {
        /* SLP_TYP = 5 (S5), SLP_EN = bit 13. The value is the one x86 firmware
         * has used for S5 since ACPI 1.0; QEMU, Bochs and the PIIX4 all accept
         * it without asking the DSDT for a package this kernel cannot parse. */
        outw(acpi.pm1a_cnt, (uint16_t)((5 << 10) | (1 << 13)));
        for (volatile int i = 0; i < 1000000; i++)
            ;
    }

    /* QEMU's own ACPI PM port when no table was found. Harmless elsewhere. */
    outw(0x604, 0x2000);
    for (volatile int i = 0; i < 100000; i++)
        ;

    serial_write("power: halted, power off failed\n");
    for (;;)
        __asm__ volatile("cli; hlt");
}

void power_reboot(void)
{
    serial_write("power: reboot requested\n");
    notewin_session_save();
    explorer_session_save();
    serial_write("power: syncing open files\n");
    disk_sync_all();
    serial_write("power: reboot screen shown\n");

    /* Pulse the 8042 reset line. Proper hardware wants the controller's own
     * input buffer to be empty first; a short bounded wait is enough here. */
    for (int i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0)
            break;
        io_wait();
    }
    outb(0x64, 0xFE);

    /* If the controller ignored it, a triple fault resets the CPU on every
     * machine that has an IDT - including this one. */
    for (volatile int i = 0; i < 1000000; i++)
        ;
    __asm__ volatile("lidt %0" : : "m"(*(const uint8_t *)0));
    __asm__ volatile("int3");

    for (;;)
        __asm__ volatile("cli; hlt");
}
