/* WindClone — USB Mass Storage (BOT + SCSI transparent) driver v0.1.925.
 * See usbmsc.h. */
#include "usbmsc.h"
#include "uhci.h"
#include "serial.h"
#include "string.h"
#include <stdint.h>

#define CBW_SIG 0x43425355u
#define CSW_SIG 0x53425355u

static int present;
static uint8_t dev_addr, dev_ep_in, dev_ep_out;
static uint16_t dev_mps_in, dev_mps_out;
static uint64_t dev_sectors;
static uint32_t dev_block;
static char dev_model[41];
static uint32_t next_tag = 1;

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void print_u64(uint64_t v)
{
    char b[24];
    int n = 0;
    if (v == 0)
        b[n++] = '0';
    while (v > 0 && n < 23) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    char out[24];
    int k = 0;
    while (n > 0)
        out[k++] = b[--n];
    out[k] = '\0';
    serial_write(out);
}

static void print_hex4(uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    char b[5];
    b[0] = hx[(v >> 12) & 15];
    b[1] = hx[(v >> 8) & 15];
    b[2] = hx[(v >> 4) & 15];
    b[3] = hx[v & 15];
    b[4] = '\0';
    serial_write(b);
}

/* One BOT transaction: CBW, optional data phase, CSW. */
static int bot_cmd(const uint8_t *cdb, int cdblen, int dir_in,
                   void *data, uint32_t dlen)
{
    uint8_t cbw[31];
    uint8_t csw[13];
    uint32_t act = 0;
    uint32_t tag = next_tag++;

    memset(cbw, 0, sizeof cbw);
    put_le32(cbw, CBW_SIG);
    put_le32(cbw + 4, tag);
    put_le32(cbw + 8, dlen);
    cbw[12] = dir_in ? 0x80 : 0x00;     /* bmCBWFlags */
    cbw[13] = 0;                        /* LUN 0 */
    cbw[14] = (uint8_t)cdblen;
    for (int i = 0; i < cdblen && i < 16; i++)
        cbw[15 + i] = cdb[i];

    if (uhci_bulk_xfer(dev_addr, dev_ep_out, dev_mps_out, 0, cbw,
                       sizeof cbw, 0, &act) != 0 || act != sizeof cbw)
        return -1;

    if (dlen != 0 && data != NULL) {
        uint8_t ep = dir_in ? dev_ep_in : dev_ep_out;
        uint16_t mps = dir_in ? dev_mps_in : dev_mps_out;
        if (uhci_bulk_xfer(dev_addr, ep, mps, dir_in, data, dlen, 1,
                           &act) != 0 || act != dlen)
            return -1;
    }

    memset(csw, 0, sizeof csw);
    if (uhci_bulk_xfer(dev_addr, dev_ep_in, dev_mps_in, 1, csw,
                       sizeof csw, 1, &act) != 0 || act != sizeof csw)
        return -1;
    if (get_le32(csw) != CSW_SIG || get_le32(csw + 4) != tag ||
        csw[12] != 0)
        return -1;
    return 0;
}

static int scsi_tur(void)
{
    uint8_t cdb[6];
    memset(cdb, 0, sizeof cdb);
    cdb[0] = 0x00;                      /* TEST UNIT READY */
    return bot_cmd(cdb, 6, 1, NULL, 0);
}

static int scsi_inquiry(uint8_t *out, int len)
{
    uint8_t cdb[6];
    memset(cdb, 0, sizeof cdb);
    cdb[0] = 0x12;                      /* INQUIRY */
    cdb[4] = (uint8_t)len;
    memset(out, 0, (size_t)len);
    return bot_cmd(cdb, 6, 1, out, (uint32_t)len);
}

static int scsi_read_capacity(uint64_t *sectors, uint32_t *block)
{
    uint8_t cdb[10];
    uint8_t data[8];
    memset(cdb, 0, sizeof cdb);
    cdb[0] = 0x25;                      /* READ CAPACITY (10) */
    memset(data, 0, sizeof data);
    if (bot_cmd(cdb, 10, 1, data, sizeof data) != 0)
        return -1;
    uint32_t last = get_be32(data);
    uint32_t blk = get_be32(data + 4);
    if (blk == 0)
        return -1;
    *sectors = (uint64_t)last + 1;
    *block = blk;
    return 0;
}

static int scsi_rw10(uint64_t lba, uint32_t count, void *buf, int write)
{
    uint8_t cdb[10];
    memset(cdb, 0, sizeof cdb);
    cdb[0] = write ? 0x2A : 0x28;       /* WRITE (10) / READ (10) */
    put_be32(cdb + 2, (uint32_t)lba);
    cdb[7] = (uint8_t)(count >> 8);
    cdb[8] = (uint8_t)count;
    return bot_cmd(cdb, 10, write ? 0 : 1, buf, count * 512u);
}

static int scsi_sync_cache(void)
{
    uint8_t cdb[10];
    memset(cdb, 0, sizeof cdb);
    cdb[0] = 0x35;                      /* SYNCHRONIZE CACHE (10) */
    return bot_cmd(cdb, 10, 1, NULL, 0);
}

static void trim_copy(char *dst, int cap, const uint8_t *src, int len)
{
    int i = 0;
    while (i < len && (src[i] == ' ' || src[i] == '\0'))
        i++;
    int e = len;
    while (e > i && (src[e - 1] == ' ' || src[e - 1] == '\0'))
        e--;
    int n = 0;
    while (i < e && n < cap - 1)
        dst[n++] = (char)src[i++];
    dst[n] = '\0';
}

int usbmsc_probe(uint8_t addr, uint8_t ep_in, uint8_t ep_out,
                 uint16_t mps_in, uint16_t mps_out,
                 uint16_t vid, uint16_t pid)
{
    present = 0;
    dev_addr = addr;
    dev_ep_in = ep_in;
    dev_ep_out = ep_out;
    dev_mps_in = mps_in ? mps_in : 64;
    dev_mps_out = mps_out ? mps_out : 64;
    dev_sectors = 0;
    dev_block = 0;
    dev_model[0] = '\0';

    serial_write("usb: MSC addr=");
    print_u64(addr);
    serial_write(" vid=0x");
    print_hex4(vid);
    serial_write(" pid=0x");
    print_hex4(pid);
    serial_write(" ep_in=0x");
    print_hex4(ep_in);
    serial_write(" ep_out=0x");
    print_hex4(ep_out);
    serial_write(" mps=");
    print_u64(dev_mps_in);
    serial_write("/");
    print_u64(dev_mps_out);
    serial_write("\n");

    uint16_t got = 0;
    /* Bulk-Only Mass Storage Reset, then GET_MAX_LUN (optional). */
    (void)uhci_ctrl(addr, 0x21, 0xFF, 0, 0, NULL, NULL, 0, &got);
    uint8_t maxlun = 0;
    (void)uhci_ctrl(addr, 0xA1, 0xFE, 0, 0, NULL, &maxlun, 1, &got);

    int ready = 0;
    for (int i = 0; i < 8; i++) {
        if (scsi_tur() == 0) {
            ready = 1;
            break;
        }
    }
    if (!ready) {
        serial_write("usb: MSC TEST UNIT READY failed\n");
        return -1;
    }

    uint8_t inq[36];
    if (scsi_inquiry(inq, 36) != 0) {
        serial_write("usb: MSC INQUIRY failed\n");
        return -1;
    }
    char vend[9], prod[17], rev[5];
    trim_copy(vend, (int)sizeof vend, inq + 8, 8);
    trim_copy(prod, (int)sizeof prod, inq + 16, 16);
    trim_copy(rev, (int)sizeof rev, inq + 32, 4);
    int m = 0;
    for (int i = 0; vend[i] && m < 40; i++)
        dev_model[m++] = vend[i];
    if (m > 0 && m < 40 && prod[0])
        dev_model[m++] = ' ';
    for (int i = 0; prod[i] && m < 40; i++)
        dev_model[m++] = prod[i];
    dev_model[m] = '\0';
    if (dev_model[0] == '\0') {
        const char *fb = "USB mass storage";
        int fi = 0;
        for (int i = 0; fb[i] && i < 40; i++)
            dev_model[fi++] = fb[i];
        dev_model[fi] = '\0';
    }

    if (scsi_read_capacity(&dev_sectors, &dev_block) != 0 ||
        dev_sectors == 0) {
        serial_write("usb: MSC READ CAPACITY failed\n");
        return -1;
    }
    serial_write("usb: MSC INQUIRY vendor=\"");
    serial_write(vend);
    serial_write("\" product=\"");
    serial_write(prod);
    serial_write("\" rev=\"");
    serial_write(rev);
    serial_write("\"\n");
    if (dev_block != 512) {
        serial_write("usb: MSC unsupported sector size=");
        print_u64(dev_block);
        serial_write("\n");
        return -1;
    }
    serial_write("usb: MSC model \"");
    serial_write(dev_model);
    serial_write("\" sectors=");
    print_u64(dev_sectors);
    serial_write(" lba=512 - registered as ata slot 5\n");
    present = 1;
    return 0;
}

int usbmsc_detach(uint8_t addr)
{
    if (!present || addr != dev_addr)
        return 0;
    present = 0;
    serial_write("usb: MSC detached\n");
    return 1;
}

int usbmsc_present(void) { return present; }
uint64_t usbmsc_sectors(void) { return present ? dev_sectors : 0; }

void usbmsc_get_info(struct ata_dev_info *out)
{
    if (out == NULL)
        return;
    memset(out, 0, sizeof *out);
    if (!present)
        return;
    out->present = 1;
    out->channel = 2;
    out->slave = 1;
    out->lba48 = dev_sectors > 0x0FFFFFFFULL;
    out->sectors = dev_sectors;
    for (int i = 0; i < 40 && dev_model[i]; i++)
        out->model[i] = dev_model[i];
    out->model[40] = '\0';
}

int usbmsc_read(uint64_t lba, uint32_t count, void *buf)
{
    if (!present || buf == NULL || count == 0)
        return -1;
    if (lba + count > dev_sectors)
        return -1;
    uint8_t *p = (uint8_t *)buf;
    while (count > 0) {
        uint32_t n = count > 8 ? 8 : count;
        if (scsi_rw10(lba, n, p, 0) != 0)
            return -1;
        p += (uint64_t)n * 512;
        lba += n;
        count -= n;
    }
    return 0;
}

int usbmsc_write(uint64_t lba, uint32_t count, const void *buf)
{
    if (!present || buf == NULL || count == 0)
        return -1;
    if (lba + count > dev_sectors)
        return -1;
    const uint8_t *p = (const uint8_t *)buf;
    while (count > 0) {
        uint32_t n = count > 8 ? 8 : count;
        if (scsi_rw10(lba, n, (void *)p, 1) != 0)
            return -1;
        p += (uint64_t)n * 512;
        lba += n;
        count -= n;
    }
    return scsi_sync_cache();
}

int usbmsc_flush(void)
{
    if (!present)
        return -1;
    return scsi_sync_cache();
}
