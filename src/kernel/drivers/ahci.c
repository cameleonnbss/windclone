/* WindClone — AHCI SATA driver. See ahci.h. */
#include <stdint.h>
#include <stddef.h>

#include "ahci.h"
#include "pci.h"
#include "paging.h"
#include "pmm.h"
#include "io.h"
#include "serial.h"
#include "string.h"
#include "log.h"

/* Above the 2 GiB user window (384 GiB + 1 MiB), in the shared kernel branch
 * of P4[0]: every process page table keeps this MMIO mapping, so FAT reads and
 * writes issued from a ring-3 syscall (copy, explorer, notewin) reach ABAR. */
#define AHCI_VIRT      0x6000100000ULL
#define AHCI_MAP_PAGES 2u

/* Generic host control registers. */
#define HBA_CAP        0x00
#define HBA_GHC        0x04
#define HBA_IS         0x08
#define HBA_PI         0x0C
#define HBA_VS         0x10

#define GHC_AE         (1u << 31)

/* Port register offsets from the port base. */
#define PX_CLB         0x00
#define PX_CLBU        0x04
#define PX_FB          0x08
#define PX_FBU         0x0C
#define PX_IS          0x10
#define PX_IE          0x14
#define PX_CMD         0x18
#define PX_TFD         0x20
#define PX_SIG         0x24
#define PX_SSTS        0x28
#define PX_SCTL        0x2C
#define PX_SERR        0x30
#define PX_CI          0x38

#define PXCMD_ST       (1u << 0)
#define PXCMD_SUD      (1u << 1)
#define PXCMD_POD      (1u << 2)
#define PXCMD_FRE      (1u << 4)
#define PXCMD_FR       (1u << 14)
#define PXCMD_CR       (1u << 15)

#define PXTFD_ERR      (1u << 0)
#define PXTFD_DRQ      (1u << 3)
#define PXTFD_BSY      (1u << 7)

#define PXIS_TFES      (1u << 30)

#define SATA_SIG_ATA   0x00000101u

#define CMD_IDENTIFY    0xEC
#define CMD_READ_DMA_EXT  0x25
#define CMD_WRITE_DMA_EXT 0x35
#define CMD_FLUSH_EXT   0xEA

struct ahci_cmd_hdr {
    uint32_t dw0;      /* CFL bits 4:0, W bit 6, PRDTL bits 31:16 */
    uint32_t dw1;      /* PRDBC */
    uint32_t ctba;     /* command table physical low */
    uint32_t ctbau;    /* command table physical high */
    uint32_t rsv[4];
} __attribute__((packed));

struct ahci_prdt {
    uint32_t dba;
    uint32_t dbau;
    uint32_t rsv;
    uint32_t dbc;      /* byte count - 1 bits 21:0, I bit 31 */
} __attribute__((packed));

static volatile uint32_t *mmio;
static int present;
static int port;
static uint64_t sectors;
static char model[41];
static uint8_t bdf[3];
static uint64_t dev_id;

static uint64_t clb_phys, fb_phys, ct_phys, data_phys;
static uint8_t *clb_virt, *fb_virt, *ct_virt, *data_virt;

static inline uint32_t r32(uint32_t off) { return mmio[off / 4]; }
static inline void w32(uint32_t off, uint32_t v) { mmio[off / 4] = v; }

static inline uint32_t pr32(int p, uint32_t off)
{
    return r32(0x100u + (uint32_t)p * 0x80u + off);
}
static inline void pw32(int p, uint32_t off, uint32_t v)
{
    w32(0x100u + (uint32_t)p * 0x80u + off, v);
}

/* One AHCI command through slot 0. buf is a kernel virtual buffer (bounced
 * through the 4 KiB DMA page, so it need not be physically contiguous). */
static int ahci_exec(int p, uint8_t command, uint64_t lba, uint16_t count,
                     int write, void *buf, uint32_t bytes)
{
    if (bytes > 4096)
        return -1;
    int port_ready = 0;
    for (unsigned i = 0; i < 2000000; i++) {
        if ((pr32(p, PX_TFD) & (PXTFD_BSY | PXTFD_DRQ)) == 0) {
            port_ready = 1;
            break;
        }
        __asm__ volatile("pause");
    }
    if (!port_ready) {
        serial_write("ahci: port busy before command opcode=0x");
        serial_write_hex(command);
        serial_write(" lba=");
        serial_write_dec(lba);
        serial_write("\n");
        return -1;
    }

    memset(clb_virt, 0, 4096);
    memset(ct_virt, 0, 4096);
    memset(fb_virt, 0, 256);
    if (bytes > 0 && write && buf != NULL)
        memcpy(data_virt, buf, bytes);

    uint8_t *fis = ct_virt;
    fis[0] = 0x27;                  /* H2D Register FIS */
    fis[1] = 0x80;                  /* C = command */
    fis[2] = command;
    fis[4] = (uint8_t)(lba & 0xFF);
    fis[5] = (uint8_t)((lba >> 8) & 0xFF);
    fis[6] = (uint8_t)((lba >> 16) & 0xFF);
    fis[7] = (uint8_t)(0x40 | ((lba >> 24) & 0x0F));
    fis[8] = (uint8_t)((lba >> 24) & 0xFF);
    fis[9] = (uint8_t)((lba >> 32) & 0xFF);
    fis[10] = (uint8_t)((lba >> 40) & 0xFF);
    fis[12] = (uint8_t)(count & 0xFF);
    fis[13] = (uint8_t)((count >> 8) & 0xFF);

    uint32_t prdtl = 0;
    if (bytes > 0) {
        prdtl = 1;
        struct ahci_prdt *prdt = (struct ahci_prdt *)(ct_virt + 0x80);
        prdt->dba = (uint32_t)data_phys;
        prdt->dbau = (uint32_t)(data_phys >> 32);
        prdt->rsv = 0;
        prdt->dbc = (bytes - 1u) | (1u << 31);
    }

    struct ahci_cmd_hdr *hdr = (struct ahci_cmd_hdr *)clb_virt;
    hdr->dw0 = (prdtl << 16) | (write ? (1u << 6) : 0u) | 5u;
    hdr->dw1 = 0;
    hdr->ctba = (uint32_t)ct_phys;
    hdr->ctbau = (uint32_t)(ct_phys >> 32);

    pw32(p, PX_IS, 0xFFFFFFFFu);
    pw32(p, PX_SERR, 0xFFFFFFFFu);
    __asm__ volatile("wbinvd" ::: "memory");
    pw32(p, PX_CI, 1u);

    int done = 0;
    for (unsigned i = 0; i < 4000000; i++) {
        uint32_t ci = pr32(p, PX_CI) & 1u;
        uint32_t is = pr32(p, PX_IS);
        uint32_t tfd = pr32(p, PX_TFD);
        if ((is & PXIS_TFES) || (tfd & PXTFD_ERR)) {
            break;
        }
        if (!ci) {
            done = 1;
            break;
        }
        if (tfd & PXTFD_BSY)
            continue;
    }
    __asm__ volatile("wbinvd" ::: "memory");
    uint32_t is = pr32(p, PX_IS);
    uint32_t tfd = pr32(p, PX_TFD);
    if (is & PXIS_TFES) {
        serial_write("ahci: command failed (TFES) opcode=0x");
        serial_write_hex(command);
        serial_write(" lba=");
        serial_write_dec(lba);
        serial_write("\n");
        return -1;
    }
    if (tfd & PXTFD_ERR) {
        serial_write("ahci: command failed (ERR) opcode=0x");
        serial_write_hex(command);
        serial_write(" lba=");
        serial_write_dec(lba);
        serial_write("\n");
        return -1;
    }
    if (!done && (pr32(p, PX_CI) & 1u)) {
        serial_write("ahci: command timed out opcode=0x");
        serial_write_hex(command);
        serial_write(" lba=");
        serial_write_dec(lba);
        serial_write("\n");
        return -1;
    }
    if (bytes > 0 && !write && buf != NULL)
        memcpy(buf, data_virt, bytes);
    return 0;
}

static int find_controller(uint8_t out[3])
{
    for (uint32_t bus = 0; bus < 256; bus++)
        for (uint32_t dev = 0; dev < 32; dev++)
            for (uint32_t func = 0; func < 8; func++) {
                uint32_t vd = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                             (uint8_t)func, 0x00);
                if (vd == 0xFFFFFFFFu || vd == 0) {
                    if (func == 0) break;
                    continue;
                }
                uint32_t ccrev = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                                (uint8_t)func, 0x08);
                if (((ccrev >> 8) & 0xFFFFFFu) == 0x010601u) {
                    out[0] = (uint8_t)bus; out[1] = (uint8_t)dev;
                    out[2] = (uint8_t)func;
                    return 1;
                }
                uint32_t hdr = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                              (uint8_t)func, 0x0C);
                if (((hdr >> 16) & 0x80u) == 0)
                    break;
            }
    return 0;
}

static int port_init(int p)
{
    /* Stop the command engine before rewriting the list pointers. */
    uint32_t cmd = pr32(p, PX_CMD);
    cmd &= ~(PXCMD_ST | PXCMD_FRE);
    pw32(p, PX_CMD, cmd);
    for (unsigned i = 0; i < 1000000; i++) {
        if ((pr32(p, PX_CMD) & (PXCMD_CR | PXCMD_FR)) == 0)
            break;
        __asm__ volatile("pause");
    }
    for (unsigned i = 0; i < 2000000; i++) {
        if ((pr32(p, PX_TFD) & (PXTFD_BSY | PXTFD_DRQ)) == 0)
            break;
        __asm__ volatile("pause");
    }
    pw32(p, PX_CLB, (uint32_t)clb_phys);
    pw32(p, PX_CLBU, (uint32_t)(clb_phys >> 32));
    pw32(p, PX_FB, (uint32_t)fb_phys);
    pw32(p, PX_FBU, (uint32_t)(fb_phys >> 32));
    pw32(p, PX_IS, 0xFFFFFFFFu);
    pw32(p, PX_SERR, 0xFFFFFFFFu);
    pw32(p, PX_IE, 0u);

    cmd = pr32(p, PX_CMD);
    cmd &= ~PXCMD_FRE;
    pw32(p, PX_CMD, cmd);
    cmd |= PXCMD_FRE;
    pw32(p, PX_CMD, cmd);
    for (unsigned i = 0; i < 1000000; i++) {
        if (pr32(p, PX_CMD) & PXCMD_FR)
            break;
        __asm__ volatile("pause");
    }
    cmd = pr32(p, PX_CMD);
    cmd |= PXCMD_ST | PXCMD_POD | PXCMD_SUD;
    pw32(p, PX_CMD, cmd);
    for (unsigned i = 0; i < 1000000; i++) {
        if (pr32(p, PX_CMD) & PXCMD_CR)
            return 0;
        __asm__ volatile("pause");
    }
    serial_write("ahci: port engine did not start\n");
    return -1;
}

void ahci_init(void)
{
    present = 0;
    port = -1;
    sectors = 0;
    model[0] = '\0';
    mmio = NULL;

    if (!find_controller(bdf)) {
        serial_write("ahci: no PCI AHCI controller (class 0x010601)\n");
        return;
    }
    uint32_t vd = pci_cfg_read32(bdf[0], bdf[1], bdf[2], 0x00);
    dev_id = vd >> 16;
    serial_write("ahci: controller ");
    serial_write_hex(vd & 0xFFFFu);
    serial_write(":");
    serial_write_hex(dev_id);
    serial_write(" at ");
    serial_write_dec(bdf[0]);
    serial_write(":");
    serial_write_dec(bdf[1]);
    serial_write(".");
    serial_write_dec(bdf[2]);
    serial_write("\n");

    pci_enable_mmio_and_bus_master(bdf[0], bdf[1], bdf[2]);
    uint64_t bar = pci_bar(bdf[0], bdf[1], bdf[2], 5);
    if (bar == 0) {
        serial_write("ahci: BAR5 is not assigned\n");
        return;
    }
    for (uint32_t i = 0; i < AHCI_MAP_PAGES; i++)
        paging_map_page(AHCI_VIRT + (uint64_t)i * 4096, bar + (uint64_t)i * 4096,
                        PTE_WRITE | PTE_PCD);
    mmio = (volatile uint32_t *)(uintptr_t)AHCI_VIRT;
    uint32_t cap = r32(HBA_CAP);
    if (cap == 0xFFFFFFFFu || cap == 0) {
        serial_write("ahci: ABAR reads all-ones - bad BAR mapping\n");
        mmio = NULL;
        return;
    }
    serial_write("ahci: ABAR=0x");
    serial_write_hex(bar);
    serial_write(" CAP=0x");
    serial_write_hex(cap);
    serial_write(" PI=0x");
    serial_write_hex(r32(HBA_PI));
    serial_write(" VS=0x");
    serial_write_hex(r32(HBA_VS));
    serial_write("\n");

    w32(HBA_GHC, r32(HBA_GHC) | GHC_AE);

    /* Allocate the four DMA structures: command list (1 KiB), FIS receive
     * (256 B), command table (128 B) and one 4 KiB data bounce page. */
    clb_phys = pmm_alloc_frame();
    fb_phys = pmm_alloc_frame();
    ct_phys = pmm_alloc_frame();
    data_phys = pmm_alloc_frame();
    if (!clb_phys || !fb_phys || !ct_phys || !data_phys) {
        serial_write("ahci: out of DMA frames\n");
        return;
    }
    clb_virt = (uint8_t *)pmm_phys_to_virt(clb_phys);
    fb_virt = (uint8_t *)pmm_phys_to_virt(fb_phys);
    ct_virt = (uint8_t *)pmm_phys_to_virt(ct_phys);
    data_virt = (uint8_t *)pmm_phys_to_virt(data_phys);
    memset(clb_virt, 0, 4096);
    memset(fb_virt, 0, 4096);
    memset(ct_virt, 0, 4096);
    memset(data_virt, 0, 4096);

    uint32_t pi = r32(HBA_PI);
    int found_port = -1;
    for (int p = 0; p < 32; p++) {
        if (!(pi & (1u << p)))
            continue;
        uint32_t ssts = pr32(p, PX_SSTS);
        uint32_t sig = pr32(p, PX_SIG);
        uint32_t det = ssts & 0x0Fu;
        uint32_t ipm = (ssts >> 8) & 0x0Fu;
        serial_write("ahci: port ");
        serial_write_dec((uint64_t)p);
        serial_write(" ssts=0x");
        serial_write_hex(ssts);
        serial_write(" sig=0x");
        serial_write_hex(sig);
        serial_write("\n");
        if (det == 3 && ipm == 1 && sig == SATA_SIG_ATA) {
            if (port_init(p) == 0) {
                found_port = p;
                break;
            }
        }
    }
    if (found_port < 0) {
        serial_write("ahci: controller present but no SATA disk port active\n");
        return;
    }
    port = found_port;

    uint8_t ident[512];
    if (ahci_exec(port, CMD_IDENTIFY, 0, 1, 0, ident, 512) != 0) {
        serial_write("ahci: IDENTIFY failed on port ");
        serial_write_dec((uint64_t)port);
        serial_write("\n");
        port = -1;
        return;
    }
    uint16_t *id = (uint16_t *)ident;
    for (int i = 0; i < 20; i++) {
        uint16_t w = id[27 + i];
        char a = (char)(w >> 8);
        char b = (char)(w & 0xFF);
        model[i * 2] = (a >= 0x20 && a < 0x7F) ? a : ' ';
        model[i * 2 + 1] = (b >= 0x20 && b < 0x7F) ? b : ' ';
    }
    model[40] = '\0';
    int end = 39;
    while (end > 0 && model[end] == ' ')
        model[end--] = '\0';
    uint64_t lba28 = (uint64_t)id[60] | ((uint64_t)id[61] << 16);
    uint64_t lba48 = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                     ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    int supports48 = (id[83] & (1u << 10)) != 0;
    sectors = (supports48 && lba48) ? lba48 : lba28;
    if (sectors == 0) {
        serial_write("ahci: disk reported 0 sectors\n");
        port = -1;
        return;
    }
    present = 1;
    serial_write("ahci: SATA disk on port ");
    serial_write_dec((uint64_t)port);
    serial_write(" model \"");
    serial_write(model);
    serial_write("\" sectors=");
    serial_write_dec(sectors);
    serial_write(" lba48=");
    serial_write_dec((uint64_t)(supports48 && lba48 ? 1 : 0));
    serial_write(" - registered as ata slot 4\n");
    klog("ahci: SATA disk \"%s\" sectors %u on port %u (slot 4)",
         model, (unsigned)sectors, (unsigned)port);
}

void ahci_get_info(struct ata_dev_info *out)
{
    if (out == NULL)
        return;
    memset(out, 0, sizeof *out);
    if (!present)
        return;
    out->present = 1;
    out->lba48 = 1;
    out->sectors = sectors;
    for (int i = 0; i < 40 && model[i]; i++)
        out->model[i] = model[i];
    out->model[40] = '\0';
}

int ahci_present(void) { return present; }
uint64_t ahci_sectors(void) { return present ? sectors : 0; }

int ahci_read(uint64_t lba, uint32_t count, void *buf)
{
    if (!present || port < 0 || count > sectors || lba > sectors - count ||
        (buf == NULL && count))
        return -1;
    uint8_t *p = (uint8_t *)buf;
    while (count > 0) {
        uint32_t n = count > 8 ? 8 : count;
        if (ahci_exec(port, CMD_READ_DMA_EXT, lba, (uint16_t)n, 0,
                      p, n * 512u) != 0)
            return -1;
        lba += n;
        count -= n;
        p += n * 512u;
    }
    return 0;
}

int ahci_write(uint64_t lba, uint32_t count, const void *buf)
{
    if (!present || port < 0 || count > sectors || lba > sectors - count ||
        (buf == NULL && count))
        return -1;
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t start = lba;
    uint32_t total = count;
    while (count > 0) {
        uint32_t n = count > 8 ? 8 : count;
        if (ahci_exec(port, CMD_WRITE_DMA_EXT, lba, (uint16_t)n, 1,
                      (void *)p, n * 512u) != 0)
            return -1;
        lba += n;
        count -= n;
        p += n * 512u;
    }
    serial_write("ahci: wrote ");
    serial_write_dec(total);
    serial_write(" sector(s) at lba ");
    serial_write_dec(start);
    serial_write("\n");
    return 0;
}

int ahci_flush(void)
{
    if (!present || port < 0)
        return -1;
    if (ahci_exec(port, CMD_FLUSH_EXT, 0, 0, 0, NULL, 0) != 0)
        return -1;
    serial_write("ahci: flush cache ok\n");
    return 0;
}
