/* WindClone — ATA PIO driver. See ata.h. */
#include "ata.h"
#include "serial.h"
#include "io.h"

/* Primary ATA channel ports. */
#define ATA_DATA     0x1F0
#define ATA_ERROR    0x1F1
#define ATA_SECCNT   0x1F2
#define ATA_LBA0     0x1F3
#define ATA_LBA1     0x1F4
#define ATA_LBA2     0x1F5
#define ATA_DRIVE    0x1F6
#define ATA_STATUS   0x1F7
#define ATA_COMMAND  0x1F7
#define ATA_ALTSTATUS 0x3F6

#define ATA_SR_BSY   0x80
#define ATA_SR_DRDY  0x40
#define ATA_SR_DRQ   0x08
#define ATA_SR_ERR   0x01

#define ATA_CMD_IDENTIFY  0xEC
#define ATA_CMD_READ      0x20
#define ATA_CMD_WRITE     0x30
#define ATA_CMD_FLUSH     0xE7

static int ata_ok = 0;
static uint64_t ata_total = 0;

static void ata_wait_bsy(void)
{
    for (int i = 0; i < 100000; i++) {
        if (!(inb(ATA_STATUS) & ATA_SR_BSY))
            return;
    }
}

static void ata_wait_drq(void)
{
    for (int i = 0; i < 100000; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (s & ATA_SR_ERR) return;
        if (s & ATA_SR_DRQ) return;
    }
}

/* Need inb/outb helpers. Check if io.h exists. */
#ifndef inb
/* fallback declarations if no io.h */
#endif

void ata_init(void)
{
    ata_ok = 0;
    ata_total = 0;

    /* Select master device. */
    outb(ATA_DRIVE, 0xA0);
    /* 400ns delay. */
    for (int i = 0; i < 4; i++) inb(ATA_ALTSTATUS);

    /* IDENTIFY */
    outb(ATA_SECCNT, 0);
    outb(ATA_LBA0, 0);
    outb(ATA_LBA1, 0);
    outb(ATA_LBA2, 0);
    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);

    uint8_t st = inb(ATA_STATUS);
    if (st == 0) {
        serial_write("[disk] no ata device on primary master\n");
        return; /* no device */
    }
    ata_wait_bsy();
    /* Check for ATAPI (non-ATA): if LBA1/LBA2 != 0, it's ATAPI. */
    if (inb(ATA_LBA1) != 0 || inb(ATA_LBA2) != 0) {
        serial_write("[disk] atapi device, not supported\n");
        return;
    }
    ata_wait_drq();
    if (inb(ATA_STATUS) & ATA_SR_ERR) {
        serial_write("[disk] identify error\n");
        return;
    }

    uint16_t id[256];
    for (int i = 0; i < 256; i++)
        id[i] = inw(ATA_DATA);

    /* Total sectors LBA28 at words 60-61. */
    uint32_t sectors = (uint32_t)id[61] << 16 | id[60];
    if (sectors == 0) {
        /* LBA48 at words 100-103. */
        sectors = (uint32_t)id[103] << 16 | id[102]; /* approximate */
    }
    ata_total = sectors;
    ata_ok = 1;
    serial_write("[disk] ata present, sectors=");
    /* print number */
    char buf[16]; int bi = 0;
    if (sectors == 0) buf[bi++] = '0';
    else {
        uint32_t v = sectors;
        char tmp[16]; int ti = 0;
        while (v > 0) { tmp[ti++] = '0' + (v % 10); v /= 10; }
        while (ti > 0) buf[bi++] = tmp[--ti];
    }
    buf[bi] = '\0';
    serial_write(buf);
    serial_write("\n");
}

int ata_present(void) { return ata_ok; }
uint64_t ata_sectors(void) { return ata_total; }

int ata_read(uint64_t lba, uint32_t count, void *buf)
{
    if (!ata_ok || buf == NULL || count == 0) return -1;
    if (lba + count > ata_total) return -1;

    uint8_t *p = (uint8_t *)buf;
    for (uint32_t c = 0; c < count; c++) {
        ata_wait_bsy();
        outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
        outb(ATA_SECCNT, 1);
        outb(ATA_LBA0, (uint8_t)(lba & 0xFF));
        outb(ATA_LBA1, (uint8_t)((lba >> 8) & 0xFF));
        outb(ATA_LBA2, (uint8_t)((lba >> 16) & 0xFF));
        outb(ATA_COMMAND, ATA_CMD_READ);
        ata_wait_bsy();
        ata_wait_drq();
        if (inb(ATA_STATUS) & ATA_SR_ERR) return -1;
        /* read 256 words */
        for (int i = 0; i < 256; i++) {
            uint16_t w = inw(ATA_DATA);
            p[c*512 + i*2] = (uint8_t)(w & 0xFF);
            p[c*512 + i*2 + 1] = (uint8_t)(w >> 8);
        }
        lba++;
    }
    return 0;
}

int ata_write(uint64_t lba, uint32_t count, const void *buf)
{
    if (!ata_ok || buf == NULL || count == 0) return -1;
    if (lba + count > ata_total) return -1;

    const uint8_t *p = (const uint8_t *)buf;
    for (uint32_t c = 0; c < count; c++) {
        ata_wait_bsy();
        outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
        outb(ATA_SECCNT, 1);
        outb(ATA_LBA0, (uint8_t)(lba & 0xFF));
        outb(ATA_LBA1, (uint8_t)((lba >> 8) & 0xFF));
        outb(ATA_LBA2, (uint8_t)((lba >> 16) & 0xFF));
        outb(ATA_COMMAND, ATA_CMD_WRITE);
        ata_wait_bsy();
        ata_wait_drq();
        if (inb(ATA_STATUS) & ATA_SR_ERR) return -1;
        for (int i = 0; i < 256; i++) {
            uint16_t w = p[c*512 + i*2] | ((uint16_t)p[c*512 + i*2 + 1] << 8);
            outw(ATA_DATA, w);
        }
        /* flush */
        outb(ATA_COMMAND, ATA_CMD_FLUSH);
        ata_wait_bsy();
        /* Give QEMU time to complete the host-side fsync. */
        for (volatile int _d = 0; _d < 1000000; _d++) __asm__ volatile("");
        lba++;
    }
    return 0;
}
