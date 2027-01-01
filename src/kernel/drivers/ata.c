/* WindClone — ATA PIO driver. See ata.h. */
#include "ata.h"
#include "ahci.h"
#include "nvme.h"
#include "serial.h"
#include "io.h"
#include "string.h"

#define ATA_REG_DATA      0
#define ATA_REG_ERROR     1
#define ATA_REG_SECCNT    2
#define ATA_REG_LBA0      3
#define ATA_REG_LBA1      4
#define ATA_REG_LBA2      5
#define ATA_REG_DRIVE     6
#define ATA_REG_STATUS    7
#define ATA_REG_COMMAND   7
#define ATA_REG_ALTSTATUS 0

#define ATA_SR_BSY   0x80
#define ATA_SR_DRDY  0x40
#define ATA_SR_DF    0x20
#define ATA_SR_DRQ   0x08
#define ATA_SR_ERR   0x01

#define ATA_CMD_READ        0x20
#define ATA_CMD_WRITE       0x30
#define ATA_CMD_READ_EXT    0x24
#define ATA_CMD_WRITE_EXT   0x34
#define ATA_CMD_FLUSH       0xE7
#define ATA_CMD_FLUSH_EXT   0xEA
#define ATA_CMD_IDENTIFY    0xEC

struct ata_slot {
    uint16_t io;
    uint16_t ctrl;
    int channel;
    int slave;
    struct ata_dev_info info;
};
static struct ata_slot slots[ATA_MAX_DEV];
static int ata_quiet;

static const uint16_t chan_io[2]   = { 0x1F0, 0x170 };
static const uint16_t chan_ctrl[2] = { 0x3F6, 0x376 };

static void ata_delay(const struct ata_slot *d)
{
    /* Four alternate-status reads on the control port = about 400 ns.
     * Never read the data port here: it would consume IDENTIFY/sector data. */
    (void)inb(d->ctrl + ATA_REG_ALTSTATUS);
    (void)inb(d->ctrl + ATA_REG_ALTSTATUS);
    (void)inb(d->ctrl + ATA_REG_ALTSTATUS);
    (void)inb(d->ctrl + ATA_REG_ALTSTATUS);
}

static int ata_wait_not_busy(const struct ata_slot *d, uint8_t *status_out)
{
    for (int i = 0; i < 50000000; i++) {
        uint8_t s = inb(d->io + ATA_REG_STATUS);
        if (s == 0xFF)
            return -1;              /* floating bus: no controller/device */
        if (!(s & ATA_SR_BSY)) {
            if (status_out)
                *status_out = s;
            return 0;
        }
    }
    return -1;
}

static int ata_wait_drq(const struct ata_slot *d, uint8_t *status_out)
{
    for (int i = 0; i < 50000000; i++) {
        uint8_t s = inb(d->io + ATA_REG_STATUS);
        if (s & (ATA_SR_ERR | ATA_SR_DF)) {
            if (status_out)
                *status_out = s;
            return -1;
        }
        if (!(s & ATA_SR_BSY) && (s & ATA_SR_DRQ)) {
            if (status_out)
                *status_out = s;
            return 0;
        }
    }
    return -1;
}

static void ata_select(struct ata_slot *d, uint64_t lba, int lba48)
{
    uint8_t head;
    if (lba48)
        head = 0x40 | (uint8_t)(d->slave << 4);
    else
        head = 0xE0 | (uint8_t)(d->slave << 4) | (uint8_t)((lba >> 24) & 0x0F);
    outb(d->io + ATA_REG_DRIVE, head);
    ata_delay(d);
}

static void ata_print_u64(uint64_t v)
{
    char buf[24];
    int n = 0;
    if (v == 0)
        buf[n++] = '0';
    else {
        char t[24];
        int ti = 0;
        while (v > 0) { t[ti++] = (char)('0' + (v % 10)); v /= 10; }
        while (ti > 0) buf[n++] = t[--ti];
    }
    buf[n] = '\0';
    serial_write(buf);
}

static int ata_identify(struct ata_slot *d)
{
    memset(&d->info, 0, sizeof d->info);
    d->info.channel = d->channel;
    d->info.slave = d->slave;

    /* nIEN: disable IDE interrupts; this driver polls. */
    outb(d->ctrl, 0x02);
    ata_select(d, 0, 0);

    outb(d->io + ATA_REG_SECCNT, 0);
    outb(d->io + ATA_REG_LBA0, 0);
    outb(d->io + ATA_REG_LBA1, 0);
    outb(d->io + ATA_REG_LBA2, 0);
    outb(d->io + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_delay(d);

    uint8_t st = inb(d->io + ATA_REG_STATUS);
    if (st == 0 || st == 0xFF) {
        if (!ata_quiet) {
            serial_write("[ata] slot ");
            serial_write(d->slave ? "slave" : "master");
            serial_write(": no device\n");
        }
        return -1;
    }
    if (ata_wait_not_busy(d, &st) != 0)
        return -1;

    /* ATAPI/SATA signature is in LBA1/LBA2 after IDENTIFY. */
    uint8_t l1 = inb(d->io + ATA_REG_LBA1);
    uint8_t l2 = inb(d->io + ATA_REG_LBA2);
    if ((l1 == 0x14 && l2 == 0xEB) || (l1 == 0x3C && l2 == 0xC3) ||
        (l1 == 0x69 && l2 == 0x96)) {
        if (!ata_quiet) {
            serial_write("[ata] slot ");
            serial_write(d->channel ? "secondary " : "primary ");
            serial_write(d->slave ? "slave" : "master");
            serial_write(": ATAPI device, not a disk\n");
        }
        return -1;
    }
    if (ata_wait_drq(d, &st) != 0 || (st & ATA_SR_ERR))
        return -1;

    uint16_t id[256];
    for (int i = 0; i < 256; i++)
        id[i] = inw(d->io + ATA_REG_DATA);

    /* Model string: words 27..46, byte-swapped. */
    int mi = 0;
    for (int w = 27; w <= 46 && mi < 40; w++) {
        char hi = (char)(id[w] >> 8);
        char lo = (char)(id[w] & 0xFF);
        /* ATA strings are byte-swapped inside each word: high byte first. */
        if (mi < 40) d->info.model[mi++] = hi;
        if (mi < 40) d->info.model[mi++] = lo;
    }
    d->info.model[mi] = '\0';
    /* Trim trailing spaces. */
    while (mi > 0 && (d->info.model[mi - 1] == ' ' || d->info.model[mi - 1] == '\0'))
        d->info.model[--mi] = '\0';

    uint32_t lba28 = ((uint32_t)id[61] << 16) | id[60];
    uint32_t lba48_lo = ((uint32_t)id[101] << 16) | id[100];
    uint32_t lba48_hi = ((uint32_t)id[103] << 16) | id[102];
    uint64_t lba48 = ((uint64_t)lba48_hi << 32) | lba48_lo;
    int supports48 = (id[83] & (1u << 10)) != 0;

    if (supports48 && lba48 > 0)
        d->info.sectors = lba48;
    else
        d->info.sectors = lba28;
    d->info.lba48 = supports48 && d->info.sectors > 0x0FFFFFFFULL;
    if (d->info.sectors == 0)
        return -1;
    d->info.present = 1;
    return 0;
}

void ata_init(void)
{
    memset(slots, 0, sizeof slots);
    static const char *const names[ATA_MAX_DEV] = {
        "primary master", "primary slave",
        "secondary master", "secondary slave", "ahci0", "nvme0"
    };

    for (int s = 0; s < 4; s++) {
        struct ata_slot *d = &slots[s];
        d->channel = s / 2;
        d->slave = s % 2;
        d->io = chan_io[d->channel];
        d->ctrl = chan_ctrl[d->channel];
        if (ata_identify(d) == 0) {
            serial_write("[ata] slot ");
            serial_write(names[s]);
            serial_write(": ");
            serial_write(d->info.model[0] ? d->info.model : "ATA disk");
            serial_write(", sectors=");
            ata_print_u64(d->info.sectors);
            serial_write(d->info.lba48 ? " (LBA48)\n" : " (LBA28)\n");
        } else {
            serial_write("[ata] ");
            serial_write(names[s]);
            serial_write(": absent\n");
        }
    }

    /* Slot 4 is the AHCI/SATA disk when the machine has one. The driver fills
     * the same ata_dev_info shape, so disk.c and FAT treat it like any disk. */
    ahci_init();
    if (ahci_present()) {
        ahci_get_info(&slots[4].info);
        serial_write("[ata] slot ahci0: ");
        serial_write(slots[4].info.model[0] ? slots[4].info.model : "SATA disk");
        serial_write(", sectors=");
        ata_print_u64(slots[4].info.sectors);
        serial_write(" (AHCI)\n");
    } else {
        serial_write("[ata] ahci0: absent\n");
    }

    /* Slot 5 is the NVMe namespace when the machine has an NVMe controller.
     * Same ata_dev_info shape, so disk.c and FAT treat it like any disk. */
    nvme_init();
    if (nvme_present()) {
        nvme_get_info(&slots[5].info);
        serial_write("[ata] slot nvme0: ");
        serial_write(slots[5].info.model[0] ? slots[5].info.model : "NVMe disk");
        serial_write(", sectors=");
        ata_print_u64(slots[5].info.sectors);
        serial_write(" (NVMe)\n");
    } else {
        serial_write("[ata] nvme0: absent\n");
    }
}

void ata_rescan(void)
{
    ata_quiet = 1;
    for (int s = 0; s < 4; s++) {
        if (slots[s].info.present)
            continue;
        struct ata_slot *d = &slots[s];
        d->channel = s / 2;
        d->slave = s % 2;
        d->io = chan_io[d->channel];
        d->ctrl = chan_ctrl[d->channel];
        (void)ata_identify(d);
    }
    if (!ahci_present()) {
        ahci_init();
        if (ahci_present())
            ahci_get_info(&slots[4].info);
    }
    if (!nvme_present()) {
        nvme_init();
        if (nvme_present())
            nvme_get_info(&slots[5].info);
    }
    ata_quiet = 0;
}

int ata_dev_present(int slot)
{
    if (slot < 0 || slot >= ATA_MAX_DEV)
        return 0;
    if (slot == 4)
        return ahci_present();
    if (slot == 5)
        return nvme_present();
    return slots[slot].info.present;
}

const struct ata_dev_info *ata_dev(int slot)
{
    if (slot < 0 || slot >= ATA_MAX_DEV)
        return NULL;
    if (slot == 4)
        return ahci_present() ? &slots[4].info : NULL;
    if (slot == 5)
        return nvme_present() ? &slots[5].info : NULL;
    return &slots[slot].info;
}

uint64_t ata_dev_sectors(int slot)
{
    if (slot < 0 || slot >= ATA_MAX_DEV)
        return 0;
    if (slot == 4)
        return ahci_sectors();
    if (slot == 5)
        return nvme_sectors();
    return slots[slot].info.sectors;
}

const char *ata_dev_slot_name(int slot)
{
    static const char *const names[ATA_MAX_DEV] = {
        "primary master", "primary slave",
        "secondary master", "secondary slave", "ahci0", "nvme0"
    };
    if (slot < 0 || slot >= ATA_MAX_DEV)
        return "none";
    return names[slot];
}

int ata_disk_count(void)
{
    int n = 0;
    for (int i = 0; i < ATA_MAX_DEV; i++)
        if (slots[i].info.present)
            n++;
    return n;
}

int ata_first_slot(void)
{
    for (int i = 0; i < ATA_MAX_DEV; i++)
        if (slots[i].info.present)
            return i;
    return -1;
}

static void ata_rw_fail(struct ata_slot *d, uint64_t lba, uint32_t count,
                        int write, int stage, uint8_t st)
{
    serial_write("[ata] ");
    serial_write(ata_dev_slot_name((int)(d - slots)));
    serial_write(write ? " write lba " : " read lba ");
    ata_print_u64(lba);
    serial_write(" count ");
    ata_print_u64(count);
    serial_write(" failed stage ");
    ata_print_u64((uint64_t)stage);
    serial_write(" status 0x");
    static const char hex[] = "0123456789ABCDEF";
    char h[3] = { hex[(st >> 4) & 15], hex[st & 15], 0 };
    serial_write(h);
    serial_write("\n");
}

static int ata_rw_chunk(struct ata_slot *d, uint64_t lba, uint32_t count,
                        void *buf, int write)
{
    uint8_t st = 0;
    int lba48 = (d->info.lba48 && (lba + count > 0x0FFFFFFFULL || lba > 0x0FFFFFFFULL));
    if (!lba48 && lba + count > 0x10000000ULL)
        return -1;

    ata_select(d, lba, lba48);
    if (ata_wait_not_busy(d, &st) != 0) {
        ata_rw_fail(d, lba, count, write, 1, st);
        return -1;
    }

    if (lba48) {
        outb(d->io + ATA_REG_SECCNT, (uint8_t)((count >> 8) & 0xFF));
        outb(d->io + ATA_REG_LBA0, (uint8_t)((lba >> 24) & 0xFF));
        outb(d->io + ATA_REG_LBA1, (uint8_t)((lba >> 32) & 0xFF));
        outb(d->io + ATA_REG_LBA2, (uint8_t)((lba >> 40) & 0xFF));
        outb(d->io + ATA_REG_SECCNT, (uint8_t)(count & 0xFF));
        outb(d->io + ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
        outb(d->io + ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
        outb(d->io + ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
        outb(d->io + ATA_REG_COMMAND, write ? ATA_CMD_WRITE_EXT : ATA_CMD_READ_EXT);
    } else {
        outb(d->io + ATA_REG_SECCNT, (uint8_t)(count & 0xFF));
        outb(d->io + ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
        outb(d->io + ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
        outb(d->io + ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
        outb(d->io + ATA_REG_COMMAND, write ? ATA_CMD_WRITE : ATA_CMD_READ);
    }
    ata_delay(d);

    uint8_t *p = (uint8_t *)buf;
    for (uint32_t s = 0; s < count; s++) {
        if (ata_wait_drq(d, &st) != 0) {
            ata_rw_fail(d, lba + s, count, write, 2, st);
            return -1;
        }
        if (write) {
            for (int i = 0; i < 256; i++) {
                uint16_t w = (uint16_t)p[s * 512 + i * 2] |
                             ((uint16_t)p[s * 512 + i * 2 + 1] << 8);
                outw(d->io + ATA_REG_DATA, w);
            }
            ata_delay(d);
        } else {
            for (int i = 0; i < 256; i++) {
                uint16_t w = inw(d->io + ATA_REG_DATA);
                p[s * 512 + i * 2] = (uint8_t)(w & 0xFF);
                p[s * 512 + i * 2 + 1] = (uint8_t)(w >> 8);
            }
        }
    }
    if (ata_wait_not_busy(d, &st) != 0) {
        ata_rw_fail(d, lba, count, write, 3, st);
        return -1;
    }
    if (st & (ATA_SR_ERR | ATA_SR_DF)) {
        ata_rw_fail(d, lba, count, write, 4, st);
        return -1;
    }
    return 0;
}

int ata_dev_flush(int slot)
{
    if (slot == 4)
        return ahci_flush();
    if (slot == 5)
        return nvme_flush();
    if (slot < 0 || slot >= ATA_MAX_DEV || !slots[slot].info.present)
        return -1;
    struct ata_slot *d = &slots[slot];
    uint8_t st;
    ata_select(d, 0, 0);
    if (ata_wait_not_busy(d, &st) != 0)
        return -1;
    outb(d->io + ATA_REG_COMMAND, d->info.lba48 ? ATA_CMD_FLUSH_EXT : ATA_CMD_FLUSH);
    ata_delay(d);
    if (ata_wait_not_busy(d, &st) != 0)
        return -1;
    return (st & (ATA_SR_ERR | ATA_SR_DF)) ? -1 : 0;
}

static int ata_rw_dev(int slot, uint64_t lba, uint32_t count, void *buf, int write)
{
    if (slot == 4) {
        if (write)
            return ahci_write(lba, count, buf);
        return ahci_read(lba, count, buf);
    }
    if (slot == 5) {
        if (write)
            return nvme_write(lba, count, buf);
        return nvme_read(lba, count, buf);
    }
    if (slot < 0 || slot >= ATA_MAX_DEV || !slots[slot].info.present)
        return -1;
    struct ata_slot *d = &slots[slot];
    if (buf == NULL || count == 0)
        return -1;
    if (lba + count > d->info.sectors)
        return -1;

    uint8_t *p = (uint8_t *)buf;
    uint32_t done = 0;
    while (done < count) {
        uint32_t n = count - done;
        if (n > 128)
            n = 128;
        int ok = 0;
        for (int attempt = 0; attempt < 2; attempt++) {
            if (ata_rw_chunk(d, lba + done, n, p + (uint64_t)done * 512, write) == 0) {
                ok = 1;
                break;
            }
            ata_delay(d);
        }
        if (!ok)
            return -1;
        done += n;
    }
    if (write) {
        if (ata_dev_flush(slot) != 0 && ata_dev_flush(slot) != 0) {
            ata_rw_fail(d, lba, count, write, 5, 0);
            return -1;
        }
    }
    return 0;
}

int ata_dev_read(int slot, uint64_t lba, uint32_t count, void *buf)
{
    return ata_rw_dev(slot, lba, count, buf, 0);
}

int ata_dev_write(int slot, uint64_t lba, uint32_t count, const void *buf)
{
    return ata_rw_dev(slot, lba, count, (void *)buf, 1);
}

int ata_present(void) { return ata_first_slot() >= 0; }
uint64_t ata_sectors(void) { return ata_dev_sectors(ata_first_slot()); }
int ata_read(uint64_t lba, uint32_t count, void *buf)
{
    return ata_dev_read(ata_first_slot(), lba, count, buf);
}
int ata_write(uint64_t lba, uint32_t count, const void *buf)
{
    return ata_dev_write(ata_first_slot(), lba, count, buf);
}
