/* WindClone — VESA/VBE dispi + VMware SVGA-II (curseur matériel).
 *
 * Deux matériels QEMU sont couverts :
 *   - Bochs VBE dispi (ports 0x1CE/0x1CF), exposé par -vga std, bochs et
 *     vmware : programmation XRES/YRES/BPP/VIRT_WIDTH à chaud.
 *   - VMware SVGA-II (PCI 15ad:0405, -vga vmware) : BAR0 (E/S index/valeur),
 *     BAR2 (FIFO 64 Kio). Le FIFO reçoit DEFINE_CURSOR et les registres
 *     CURSOR_ID/X/Y/ON pilotent le curseur matériel.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "vesa.h"
#include "paging.h"
#include "pci.h"
#include "serial.h"

#define VBE_DISPI_IOPORT_INDEX 0x01CE
#define VBE_DISPI_IOPORT_DATA  0x01CF

#define SVGA_MAX_WIDTH  2560
#define SVGA_MAX_HEIGHT 1600

/* Registres SVGA-II (index dans BAR0). */
#define SVGA_REG_ID               0
#define SVGA_REG_ENABLE           1
#define SVGA_REG_WIDTH            2
#define SVGA_REG_HEIGHT           3
#define SVGA_REG_BITS_PER_PIXEL   7
#define SVGA_REG_CONFIG_DONE      20
#define SVGA_REG_SYNC             31
#define SVGA_REG_GUEST_ID         23
#define SVGA_REG_CAPABILITIES     17
#define SVGA_REG_VRAM_SIZE        11
#define SVGA_REG_MEM_START        14
#define SVGA_REG_MEM_SIZE         15
#define SVGA_REG_CURSOR_ID        24
#define SVGA_REG_CURSOR_X         25
#define SVGA_REG_CURSOR_Y         26
#define SVGA_REG_CURSOR_ON        27

#define SVGA_REG_SCRATCH_BASE     0x100

#define SVGA_FIFO_MIN  0
#define SVGA_FIFO_MAX  1
#define SVGA_FIFO_NEXT 2
#define SVGA_FIFO_STOP 3
#define SVGA_FIFO_MIN_OFF 16
#define SVGA_FIFO_SIZE    0x10000

#define SVGA_CMD_DEFINE_CURSOR 19

#define SVGA_CURSOR_ON_SHOW 1

#define SVGA_MAP_VIRT 0x13000000ULL

static inline void outw_p(uint16_t port, uint16_t v)
{
    __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint16_t inw_p(uint16_t port)
{
    uint16_t v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void outl_p(uint16_t port, uint32_t v)
{
    __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint32_t inl_p(uint16_t port)
{
    uint32_t v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* --- Bochs VBE dispi ---------------------------------------------------- */
static int vbe_present;
static int vbe_current_w, vbe_current_h;

static uint16_t vbe_read(uint16_t idx)
{
    outw_p(VBE_DISPI_IOPORT_INDEX, idx);
    return inw_p(VBE_DISPI_IOPORT_DATA);
}
static void vbe_write(uint16_t idx, uint16_t val)
{
    outw_p(VBE_DISPI_IOPORT_INDEX, idx);
    outw_p(VBE_DISPI_IOPORT_DATA, val);
}

/* --- VMware SVGA-II ----------------------------------------------------- */
static int svga_present;
static int svga_cursor;
static uint16_t svga_io;
static volatile uint32_t *svga_fifo;
static uint32_t svga_next = SVGA_FIFO_MIN_OFF;

static void svga_write(uint32_t index, uint32_t value)
{
    outl_p(svga_io, index);
    outl_p((uint16_t)(svga_io + 1), value);
}
static uint32_t svga_read(uint32_t index)
{
    outl_p(svga_io, index);
    return inl_p((uint16_t)(svga_io + 1));
}

static void svga_fifo_put(uint32_t word)
{
    if (svga_next + 4 > SVGA_FIFO_SIZE) svga_next = SVGA_FIFO_MIN_OFF;
    svga_fifo[svga_next >> 2] = word;
    svga_next += 4;
    if (svga_next >= SVGA_FIFO_SIZE) svga_next = SVGA_FIFO_MIN_OFF;
}

/* Flèche 16x16 : masque (bit 15 = pixel 0) et image ARGB. */
static const uint16_t cursor_rows[16] = {
    0x8000, 0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00,
    0xFF80, 0xFFC0, 0xFFE0, 0xFFF0, 0xFC00, 0xCC00, 0x0600, 0x0300
};

static int cursor_bit(int x, int y)
{
    if (x < 0 || x >= 16 || y < 0 || y >= 16) return 0;
    return (cursor_rows[y] >> (15 - x)) & 1;
}

static int svga_cursor_define(void)
{
    const int w = 16, h = 16;
    int x, y;
    svga_fifo_put(SVGA_CMD_DEFINE_CURSOR);
    svga_fifo_put(1);       /* id */
    svga_fifo_put(0);       /* hot_x */
    svga_fifo_put(0);       /* hot_y */
    svga_fifo_put(w);
    svga_fifo_put(h);
    svga_fifo_put(0);       /* reserved */
    svga_fifo_put(32);      /* bpp */
    for (y = 0; y < h; y++) {
        uint32_t mask = 0;
        for (x = 0; x < w; x++)
            if (cursor_bit(x, y)) mask |= 1u << (31 - x);
        svga_fifo_put(mask);
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            if (!cursor_bit(x, y)) {
                svga_fifo_put(0xFF000000u);
                continue;
            }
            int edge = !cursor_bit(x - 1, y) || !cursor_bit(x + 1, y) ||
                       !cursor_bit(x, y - 1) || !cursor_bit(x, y + 1);
            svga_fifo_put(edge ? 0xFFFFFFFFu : 0xFF000000u);
        }
    svga_fifo[SVGA_FIFO_NEXT] = svga_next;
    __asm__ volatile("mfence" ::: "memory");
    svga_write(SVGA_REG_SYNC, 1);
    svga_write(SVGA_REG_CURSOR_ID, 1);
    svga_write(SVGA_REG_CURSOR_X, 0);
    svga_write(SVGA_REG_CURSOR_Y, 0);
    svga_write(SVGA_REG_CURSOR_ON, SVGA_CURSOR_ON_SHOW);
    uint32_t id = svga_read(SVGA_REG_CURSOR_ID);
    uint32_t on = svga_read(SVGA_REG_CURSOR_ON);
    return (id == 1 && on != 0);
}

static void svga_init(int width, int height)
{
    uint8_t bdf[3];
    if (!pci_find(0x15ad, 0x0405, bdf)) return;
    uint8_t bus = bdf[0], dev = bdf[1], fn = bdf[2];
    uint64_t bar0 = pci_bar(bus, dev, fn, 0);
    uint64_t bar2 = pci_bar(bus, dev, fn, 2);
    if (bar0 == 0 || bar2 == 0) {
        serial_write("vesa: vmware svga BARs missing\n");
        return;
    }
    /* Active les décodages E/S et mémoire du contrôleur. */
    uint16_t cmd = pci_cfg_read16(bus, dev, fn, 0x04);
    pci_cfg_write16(bus, dev, fn, 0x04, (uint16_t)(cmd | 0x0003));
    svga_io = (uint16_t)bar0;

    for (uint64_t off = 0; off < SVGA_FIFO_SIZE; off += 4096)
        paging_map_page(SVGA_MAP_VIRT + off, bar2 + off, PTE_WRITE);
    svga_fifo = (volatile uint32_t *)(uintptr_t)SVGA_MAP_VIRT;

    uint32_t id = svga_read(SVGA_REG_ID);
    uint32_t caps = svga_read(SVGA_REG_CAPABILITIES);
    uint32_t vram = svga_read(SVGA_REG_VRAM_SIZE);
    svga_write(SVGA_REG_ID, 0x90000002u);   /* SVGA_ID_2 */
    svga_write(SVGA_REG_GUEST_ID, 0x500);
    svga_write(SVGA_REG_ENABLE, 0);
    svga_write(SVGA_REG_BITS_PER_PIXEL, 32);
    svga_write(SVGA_REG_WIDTH, (uint32_t)width);
    svga_write(SVGA_REG_HEIGHT, (uint32_t)height);
    svga_fifo[SVGA_FIFO_MIN] = SVGA_FIFO_MIN_OFF;
    svga_fifo[SVGA_FIFO_MAX] = SVGA_FIFO_SIZE;
    svga_fifo[SVGA_FIFO_NEXT] = SVGA_FIFO_MIN_OFF;
    svga_fifo[SVGA_FIFO_STOP] = SVGA_FIFO_MIN_OFF;
    svga_next = SVGA_FIFO_MIN_OFF;
    __asm__ volatile("mfence" ::: "memory");
    svga_write(SVGA_REG_CONFIG_DONE, 1);
    svga_write(SVGA_REG_ENABLE, 1);
    svga_present = 1;

    serial_write("vesa: vmware svga2 id=");
    serial_write_hex(id);
    serial_write(" caps=");
    serial_write_hex(caps);
    serial_write(" vram=");
    serial_write_dec(vram);
    serial_write(" fifo=");
    serial_write_hex((uint64_t)bar2);
    serial_write(" io=");
    serial_write_hex(svga_io);
    serial_write(" mode=");
    serial_write_dec((uint64_t)width);
    serial_write("x");
    serial_write_dec((uint64_t)height);
    serial_write("x32\n");

    svga_cursor = svga_cursor_define();
    serial_write("vesa: cursor_hw=");
    serial_write_dec((uint64_t)(svga_cursor ? 1 : 0));
    serial_write(" id=");
    serial_write_dec(svga_read(SVGA_REG_CURSOR_ID));
    serial_write(" x=");
    serial_write_dec(svga_read(SVGA_REG_CURSOR_X));
    serial_write(" y=");
    serial_write_dec(svga_read(SVGA_REG_CURSOR_Y));
    serial_write(" on=");
    serial_write_dec(svga_read(SVGA_REG_CURSOR_ON));
    serial_write("\n");
}

int vesa_init(int width, int height)
{
    vbe_present = 0;
    svga_present = 0;
    svga_cursor = 0;
    vbe_current_w = width;
    vbe_current_h = height;

    uint16_t id = vbe_read(0);
    if ((id & 0xFFF0) == 0xB0C0) {
        vbe_present = 1;
        uint16_t x = vbe_read(1), y = vbe_read(2), bpp = vbe_read(3);
        uint16_t vw = vbe_read(6), vh = vbe_read(7);
        uint16_t vram = vbe_read(10);
        serial_write("vesa: vbe id=");
        serial_write_hex(id);
        serial_write(" mode=");
        serial_write_dec(x);
        serial_write("x");
        serial_write_dec(y);
        serial_write("x");
        serial_write_dec(bpp);
        serial_write(" virt=");
        serial_write_dec(vw);
        serial_write("x");
        serial_write_dec(vh);
        serial_write(" vram64k=");
        serial_write_dec(vram);
        serial_write("\n");
    } else {
        serial_write("vesa: no bochs vbe dispi ports\n");
    }

    svga_init(width, height);
    if (!vbe_present && !svga_present) return 0;
    serial_write("vesa: backend=");
    serial_write(svga_present ? (vbe_present ? "svga+vbe" : "svga")
                              : "vbe");
    serial_write("\n");
    return 1;
}

int vesa_available(void) { return vbe_present || svga_present; }

const char *vesa_backend(void)
{
    if (svga_present) return vbe_present ? "svga+vbe" : "svga";
    return vbe_present ? "vbe" : "none";
}

int vesa_set_mode(int w, int h)
{
    if (!vesa_available()) return -1;
    if (w < 640 || h < 480 || w > SVGA_MAX_WIDTH || h > SVGA_MAX_HEIGHT)
        return -1;

    if (svga_present) {
        svga_write(SVGA_REG_ENABLE, 0);
        svga_write(SVGA_REG_BITS_PER_PIXEL, 32);
        svga_write(SVGA_REG_WIDTH, (uint32_t)w);
        svga_write(SVGA_REG_HEIGHT, (uint32_t)h);
        svga_write(SVGA_REG_ENABLE, 1);
        svga_write(SVGA_REG_SYNC, 1);
        vbe_current_w = w;
        vbe_current_h = h;
        serial_write("vesa: svga mode ");
        serial_write_dec((uint64_t)w);
        serial_write("x");
        serial_write_dec((uint64_t)h);
        serial_write("\n");
        return 0;
    }

    vbe_write(0x4, 0x00);
    vbe_write(0x1, (uint16_t)w);
    vbe_write(0x2, (uint16_t)h);
    vbe_write(0x3, 32);
    vbe_write(0x6, (uint16_t)w);
    vbe_write(0x7, (uint16_t)h);
    vbe_write(0x8, 0);
    vbe_write(0x9, 0);
    vbe_write(0x4, 0x41);
    vbe_current_w = w;
    vbe_current_h = h;
    serial_write("vesa: vbe mode ");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write("\n");
    return 0;
}

int vesa_hw_cursor_available(void) { return svga_cursor; }

void vesa_hw_cursor_move(int x, int y)
{
    static int last_x = -10000, last_y = -10000;
    if (!svga_cursor) return;
    svga_write(SVGA_REG_CURSOR_X, (uint32_t)x);
    svga_write(SVGA_REG_CURSOR_Y, (uint32_t)y);
    svga_write(SVGA_REG_CURSOR_ON, SVGA_CURSOR_ON_SHOW);
    int dx = x - last_x, dy = y - last_y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    if (dx + dy >= 64) {
        last_x = x;
        last_y = y;
        serial_write("vesa: cursor hw x=");
        serial_write_dec((uint64_t)svga_read(SVGA_REG_CURSOR_X));
        serial_write(" y=");
        serial_write_dec((uint64_t)svga_read(SVGA_REG_CURSOR_Y));
        serial_write(" on=");
        serial_write_dec((uint64_t)svga_read(SVGA_REG_CURSOR_ON));
        serial_write("\n");
    }
}

void vesa_hw_cursor_show(int on)
{
    if (!svga_cursor) return;
    svga_write(SVGA_REG_CURSOR_ON, on ? SVGA_CURSOR_ON_SHOW : 0);
}
