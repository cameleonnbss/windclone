/* WindClone — NVMe (PCIe SSD) driver. See nvme.h. */
#include <stdint.h>
#include <stddef.h>

#include "nvme.h"
#include "pci.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"
#include "log.h"

/* Above the 2 GiB user window (384 GiB), beside the AHCI window, in the
 * shared kernel branch of P4[0]: every process page table keeps this MMIO
 * mapping, so FAT reads and writes issued from a ring-3 syscall reach BAR0. */
#define NVME_VIRT       0x6000200000ULL
#define NVME_MAP_PAGES  4u

/* Controller registers (offsets from BAR0). */
#define REG_CAP         0x00
#define REG_VS          0x08
#define REG_INTMS       0x0C
#define REG_INTMC       0x10
#define REG_CC          0x14
#define REG_CSTS        0x1C
#define REG_AQA         0x24
#define REG_ASQ         0x28
#define REG_ACQ         0x30

#define CAP_MQES_MASK   0xFFFFu
#define CC_EN           (1u << 0)
#define CC_CSS_NVM      (0u << 4)
#define CC_MPS_4K       (0u << 7)
#define CC_AMS_RR       (0u << 11)
#define CC_IOSQES_64    (6u << 16)
#define CC_IOCQES_16    (4u << 20)
#define CSTS_RDY        (1u << 0)

#define ADMIN_QID       0
#define IO_QID          1
#define QUEUE_DEPTH     32u
#define PRP_SECTORS     8u      /* 8 x 512 bytes fit one 4 KiB bounce page */

/* Admin commands. */
#define ADM_DELETE_SQ   0x00
#define ADM_CREATE_SQ   0x01
#define ADM_CREATE_CQ   0x05
#define ADM_IDENTIFY    0x06

/* NVM commands. */
#define NVM_FLUSH       0x00
#define NVM_WRITE       0x01
#define NVM_READ        0x02

struct nvme_sqe {
    uint32_t cdw0;     /* opcode bits 7:0, CID bits 31:16 */
    uint32_t nsid;
    uint32_t rsv1;
    uint32_t rsv2;
    uint64_t mptr;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} __attribute__((packed));

struct nvme_cqe {
    uint32_t result;
    uint32_t rsv;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;   /* bit 0 phase, bits 15:1 status field */
} __attribute__((packed));

struct nvme_queue {
    volatile struct nvme_sqe *sq;
    volatile struct nvme_cqe *cq;
    uint64_t sq_phys;
    uint64_t cq_phys;
    uint16_t qid;
    uint16_t qsize;
    uint16_t tail;
    uint16_t head;
    uint8_t  phase;
};

static volatile uint32_t *mmio;
static int present;
static uint64_t sectors;
static char model[41];
static uint8_t bdf[3];
static uint16_t pci_vendor, pci_device;
static uint32_t doorbell_stride = 4;
static uint16_t next_cid = 1;

static struct nvme_queue adminq, iovq;
static uint64_t asq_phys, acq_phys, iosq_phys, iocq_phys, idbuf_phys, data_phys;
static uint8_t *idbuf_virt, *data_virt;

static inline uint32_t r32(uint32_t off) { return mmio[off / 4]; }
static inline void w32(uint32_t off, uint32_t v) { mmio[off / 4] = v; }
static inline uint64_t r64(uint32_t off)
{
    return (uint64_t)r32(off) | ((uint64_t)r32(off + 4) << 32);
}
static inline void w64(uint32_t off, uint64_t v)
{
    w32(off, (uint32_t)(v & 0xFFFFFFFFu));
    w32(off + 4, (uint32_t)(v >> 32));
}

static void nvme_doorbell(uint16_t qid, uint16_t tail)
{
    w32(0x1000u + (uint32_t)(2u * qid) * doorbell_stride, tail);
}

static void nvme_cq_doorbell(uint16_t qid, uint16_t head)
{
    w32(0x1000u + (uint32_t)(2u * qid + 1u) * doorbell_stride, head);
}

/* Wait for the next completion of a queue, advancing its head and ringing the
 * CQ doorbell. Returns 0 when the command completed with status field 0, -1
 * on timeout or a non-zero status field (NVMe status code in the low byte). */
static int nvme_wait(struct nvme_queue *q)
{
    for (unsigned long i = 0; i < 20000000UL; i++) {
        volatile struct nvme_cqe *e = &q->cq[q->head];
        uint16_t st = e->status;
        if ((st & 1u) == q->phase) {
            uint16_t code = (uint16_t)(st >> 1);
            uint16_t sq_head = e->sq_head;
            (void)sq_head;
            q->head++;
            if (q->head >= q->qsize) {
                q->head = 0;
                q->phase ^= 1u;
            }
            nvme_cq_doorbell(q->qid, q->head);
            if (code != 0) {
                serial_write("nvme: completion status 0x");
                serial_write_hex(code);
                serial_write("\n");
            }
            return code == 0 ? 0 : -(int)(code & 0xFFu ? (code & 0xFFu) : 1);
        }
        /* An MMIO read makes the vCPU exit to QEMU's device model, so the
         * completion written by the controller becomes visible even under
         * single-threaded TCG. */
        (void)r32(REG_CSTS);
        __asm__ volatile("pause");
    }
    serial_write("nvme: completion timeout\n");
    return -1;
}

static int nvme_submit(struct nvme_queue *q, struct nvme_sqe *cmd)
{
    uint16_t cid = next_cid++;
    if (next_cid == 0)
        next_cid = 1;
    cmd->cdw0 = (cmd->cdw0 & 0xFFu) | ((uint32_t)cid << 16);
    volatile struct nvme_sqe *slot = &q->sq[q->tail];
    uint8_t *dst = (uint8_t *)(uintptr_t)slot;
    const uint8_t *src = (const uint8_t *)cmd;
    for (unsigned i = 0; i < sizeof *cmd; i++)
        dst[i] = src[i];
    __asm__ volatile("mfence" ::: "memory");
    q->tail++;
    if (q->tail >= q->qsize)
        q->tail = 0;
    nvme_doorbell(q->qid, q->tail);
    return nvme_wait(q);
}

static int nvme_admin(struct nvme_sqe *cmd)
{
    return nvme_submit(&adminq, cmd);
}

static int find_controller(uint8_t out[3])
{
    for (uint32_t bus = 0; bus < 256; bus++)
        for (uint32_t dev = 0; dev < 32; dev++)
            for (uint32_t func = 0; func < 8; func++) {
                uint32_t vd = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                             (uint8_t)func, 0x00);
                if (vd == 0xFFFFFFFFu || vd == 0) {
                    if (func == 0)
                        break;
                    continue;
                }
                uint32_t ccrev = pci_cfg_read32((uint8_t)bus, (uint8_t)dev,
                                                (uint8_t)func, 0x08);
                if (((ccrev >> 8) & 0xFFFFFFu) == 0x010802u) {
                    out[0] = (uint8_t)bus;
                    out[1] = (uint8_t)dev;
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

static void copy_ascii(char *dst, const uint8_t *src, int n, int cap)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) {
        uint8_t c = src[i];
        dst[o++] = (c >= 0x20 && c < 0x7F) ? (char)c : ' ';
    }
    dst[o] = '\0';
    while (o > 0 && dst[o - 1] == ' ')
        dst[--o] = '\0';
}

static int wait_ready(int want)
{
    for (unsigned long i = 0; i < 5000000UL; i++) {
        if (((r32(REG_CSTS) & CSTS_RDY) != 0) == (want != 0))
            return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

void nvme_init(void)
{
    present = 0;
    sectors = 0;
    model[0] = '\0';
    mmio = NULL;

    if (!find_controller(bdf)) {
        serial_write("nvme: no PCI NVMe controller (class 0x010802)\n");
        return;
    }
    uint32_t vd = pci_cfg_read32(bdf[0], bdf[1], bdf[2], 0x00);
    pci_vendor = (uint16_t)(vd & 0xFFFFu);
    pci_device = (uint16_t)(vd >> 16);
    serial_write("nvme: controller ");
    serial_write_hex(pci_vendor);
    serial_write(":");
    serial_write_hex(pci_device);
    serial_write(" at ");
    serial_write_dec(bdf[0]);
    serial_write(":");
    serial_write_dec(bdf[1]);
    serial_write(".");
    serial_write_dec(bdf[2]);
    serial_write("\n");

    pci_enable_mmio_and_bus_master(bdf[0], bdf[1], bdf[2]);
    uint64_t bar = pci_bar(bdf[0], bdf[1], bdf[2], 0);
    if (bar == 0) {
        serial_write("nvme: BAR0 is not assigned\n");
        return;
    }
    for (uint32_t i = 0; i < NVME_MAP_PAGES; i++)
        paging_map_page(NVME_VIRT + (uint64_t)i * 4096, bar + (uint64_t)i * 4096,
                        PTE_WRITE | PTE_PCD);
    mmio = (volatile uint32_t *)(uintptr_t)NVME_VIRT;
    uint64_t cap = r64(REG_CAP);
    if (cap == 0xFFFFFFFFFFFFFFFFULL || cap == 0) {
        serial_write("nvme: BAR0 reads all-ones - bad BAR mapping\n");
        mmio = NULL;
        return;
    }
    uint32_t vs = r32(REG_VS);
    uint32_t mqes = (uint32_t)(cap & CAP_MQES_MASK) + 1u;
    uint32_t dstrd = (uint32_t)((cap >> 32) & 0xFu);
    doorbell_stride = 4u << dstrd;
    serial_write("nvme: BAR0=");
    serial_write_hex(bar);
    serial_write(" CAP=");
    serial_write_hex(cap);
    serial_write(" VS=");
    serial_write_dec((vs >> 16) & 0xFFFFu);
    serial_write(".");
    serial_write_dec((vs >> 8) & 0xFFu);
    serial_write(".");
    serial_write_dec(vs & 0xFFu);
    serial_write(" mqes=");
    serial_write_dec(mqes);
    serial_write(" dstrd=");
    serial_write_dec(dstrd);
    serial_write("\n");

    /* Mask all interrupt sources: the driver polls the completion queues. */
    w32(REG_INTMS, 0xFFFFFFFFu);

    /* Reset the controller and wait for CSTS.RDY to drop. */
    w32(REG_CC, r32(REG_CC) & ~CC_EN);
    if (wait_ready(0) != 0) {
        serial_write("nvme: controller did not reset (CSTS.RDY stuck)\n");
        return;
    }

    uint32_t qsize = QUEUE_DEPTH;
    if (mqes < qsize)
        qsize = mqes < 2u ? 2u : mqes;

    asq_phys = pmm_alloc_frame();
    acq_phys = pmm_alloc_frame();
    iosq_phys = pmm_alloc_frame();
    iocq_phys = pmm_alloc_frame();
    idbuf_phys = pmm_alloc_frame();
    data_phys = pmm_alloc_frame();
    if (!asq_phys || !acq_phys || !iosq_phys || !iocq_phys || !idbuf_phys || !data_phys) {
        serial_write("nvme: out of DMA frames\n");
        return;
    }
    memset(pmm_phys_to_virt(asq_phys), 0, 4096);
    memset(pmm_phys_to_virt(acq_phys), 0, 4096);
    memset(pmm_phys_to_virt(iosq_phys), 0, 4096);
    memset(pmm_phys_to_virt(iocq_phys), 0, 4096);
    memset(pmm_phys_to_virt(idbuf_phys), 0, 4096);
    memset(pmm_phys_to_virt(data_phys), 0, 4096);
    idbuf_virt = (uint8_t *)pmm_phys_to_virt(idbuf_phys);
    data_virt = (uint8_t *)pmm_phys_to_virt(data_phys);

    memset(&adminq, 0, sizeof adminq);
    adminq.sq = (volatile struct nvme_sqe *)pmm_phys_to_virt(asq_phys);
    adminq.cq = (volatile struct nvme_cqe *)pmm_phys_to_virt(acq_phys);
    adminq.sq_phys = asq_phys;
    adminq.cq_phys = acq_phys;
    adminq.qid = ADMIN_QID;
    adminq.qsize = (uint16_t)qsize;
    adminq.phase = 1;

    memset(&iovq, 0, sizeof iovq);
    iovq.sq = (volatile struct nvme_sqe *)pmm_phys_to_virt(iosq_phys);
    iovq.cq = (volatile struct nvme_cqe *)pmm_phys_to_virt(iocq_phys);
    iovq.sq_phys = iosq_phys;
    iovq.cq_phys = iocq_phys;
    iovq.qid = IO_QID;
    iovq.qsize = (uint16_t)qsize;
    iovq.phase = 1;

    w32(REG_AQA, ((qsize - 1u) << 16) | (qsize - 1u));
    w64(REG_ASQ, asq_phys);
    w64(REG_ACQ, acq_phys);
    __asm__ volatile("mfence" ::: "memory");

    w32(REG_CC, CC_EN | CC_CSS_NVM | CC_MPS_4K | CC_AMS_RR |
                CC_IOSQES_64 | CC_IOCQES_16);
    if (wait_ready(1) != 0) {
        serial_write("nvme: controller did not become ready\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }
    serial_write("nvme: admin queue ready depth=");
    serial_write_dec(qsize);
    serial_write("\n");

    /* Identify controller (CNS 1). */
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = ADM_IDENTIFY;
    cmd.prp1 = idbuf_phys;
    cmd.cdw10 = 1u;   /* CNS = 1: Identify controller */
    if (nvme_admin(&cmd) != 0) {
        serial_write("nvme: Identify controller failed\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }
    char serial[21];
    copy_ascii(serial, idbuf_virt + 4, 20, (int)sizeof serial);
    copy_ascii(model, idbuf_virt + 24, 40, (int)sizeof model);

    /* Identify namespace 1 (CNS 0). */
    memset(idbuf_virt, 0, 4096);
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = ADM_IDENTIFY;
    cmd.nsid = 1;
    cmd.prp1 = idbuf_phys;
    cmd.cdw10 = 0;
    if (nvme_admin(&cmd) != 0) {
        serial_write("nvme: Identify namespace 1 failed\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }
    uint64_t nsze = (uint64_t)idbuf_virt[0] | ((uint64_t)idbuf_virt[1] << 8) |
                    ((uint64_t)idbuf_virt[2] << 16) | ((uint64_t)idbuf_virt[3] << 24) |
                    ((uint64_t)idbuf_virt[4] << 32) | ((uint64_t)idbuf_virt[5] << 40) |
                    ((uint64_t)idbuf_virt[6] << 48) | ((uint64_t)idbuf_virt[7] << 56);
    uint8_t flbas = idbuf_virt[26] & 0x0Fu;
    uint32_t lbaf = 128u + (uint32_t)flbas * 4u;
    uint32_t lbaf_val = (uint32_t)idbuf_virt[lbaf] |
                        ((uint32_t)idbuf_virt[lbaf + 1] << 8) |
                        ((uint32_t)idbuf_virt[lbaf + 2] << 16) |
                        ((uint32_t)idbuf_virt[lbaf + 3] << 24);
    uint8_t shift = (uint8_t)((lbaf_val >> 16) & 0xFFu);
    if (nsze == 0 || shift != 9) {
        serial_write("nvme: namespace 1 unusable (nsze=");
        serial_write_dec(nsze);
        serial_write(" lbads=");
        serial_write_dec(shift);
        serial_write(")\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }

    /* Create the I/O completion queue, then the paired submission queue. */
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = ADM_CREATE_CQ;
    cmd.prp1 = iocq_phys;
    cmd.cdw10 = IO_QID | ((qsize - 1u) << 16);
    cmd.cdw11 = 1u;   /* PC = 1, interrupts disabled */
    if (nvme_admin(&cmd) != 0) {
        serial_write("nvme: Create I/O completion queue failed\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = ADM_CREATE_SQ;
    cmd.prp1 = iosq_phys;
    cmd.cdw10 = IO_QID | ((qsize - 1u) << 16);
    cmd.cdw11 = 1u | ((uint32_t)IO_QID << 16);   /* PC = 1, CQID = 1 */
    if (nvme_admin(&cmd) != 0) {
        serial_write("nvme: Create I/O submission queue failed\n");
        w32(REG_CC, r32(REG_CC) & ~CC_EN);
        return;
    }

    sectors = nsze;
    present = 1;
    serial_write("nvme: model \"");
    serial_write(model);
    serial_write("\" serial \"");
    serial_write(serial);
    serial_write("\" namespace 1 sectors=");
    serial_write_dec(sectors);
    serial_write(" lba=512 - registered as ata slot 5\n");
    klog("nvme: %s %04x:%04x namespace 1 sectors %u (slot 5)",
         model, (unsigned)pci_vendor, (unsigned)pci_device, (unsigned)sectors);
}

void nvme_get_info(struct ata_dev_info *out)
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

int nvme_present(void) { return present; }
uint64_t nvme_sectors(void) { return present ? sectors : 0; }

static int nvme_rw_cmd(uint64_t lba, uint32_t count, void *buf, int write)
{
    memset(data_virt, 0, 4096);
    if (write)
        memcpy(data_virt, buf, count * 512u);
    __asm__ volatile("mfence" ::: "memory");

    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = write ? NVM_WRITE : NVM_READ;
    cmd.nsid = 1;
    cmd.prp1 = data_phys;
    cmd.cdw10 = (uint32_t)(lba & 0xFFFFFFFFu);
    cmd.cdw11 = (uint32_t)(lba >> 32);
    cmd.cdw12 = (count - 1u) & 0xFFFFu;
    int rc = nvme_submit(&iovq, &cmd);
    if (rc != 0)
        return -1;
    __asm__ volatile("mfence" ::: "memory");
    if (!write)
        memcpy(buf, data_virt, count * 512u);
    return 0;
}

int nvme_read(uint64_t lba, uint32_t count, void *buf)
{
    if (!present || (lba + count > sectors) || (buf == NULL && count))
        return -1;
    uint8_t *p = (uint8_t *)buf;
    while (count > 0) {
        uint32_t n = count > PRP_SECTORS ? PRP_SECTORS : count;
        if (nvme_rw_cmd(lba, n, p, 0) != 0)
            return -1;
        lba += n;
        count -= n;
        p += n * 512u;
    }
    return 0;
}

int nvme_write(uint64_t lba, uint32_t count, const void *buf)
{
    if (!present || (lba + count > sectors) || (buf == NULL && count))
        return -1;
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t start = lba;
    uint32_t total = count;
    while (count > 0) {
        uint32_t n = count > PRP_SECTORS ? PRP_SECTORS : count;
        if (nvme_rw_cmd(lba, n, (void *)p, 1) != 0)
            return -1;
        lba += n;
        count -= n;
        p += n * 512u;
    }
    serial_write("nvme: wrote ");
    serial_write_dec(total);
    serial_write(" sector(s) at lba ");
    serial_write_dec(start);
    serial_write("\n");
    return 0;
}

int nvme_flush(void)
{
    if (!present)
        return -1;
    struct nvme_sqe cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.cdw0 = NVM_FLUSH;
    cmd.nsid = 1;
    cmd.cdw10 = 1;   /* NSID in CDW10 */
    if (nvme_submit(&iovq, &cmd) != 0)
        return -1;
    serial_write("nvme: flush ok\n");
    return 0;
}
