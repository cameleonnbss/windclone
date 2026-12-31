/* WindClone — Realtek RTL8139 Ethernet driver. See rtl8139.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "rtl8139.h"
#include "pci.h"
#include "pmm.h"
#include "io.h"
#include "log.h"
#include "serial.h"

/* Register offsets from the I/O BAR base (RTL8139 programming guide, and the
 * QEMU model in hw/net/rtl8139.c this driver is tested against). */
#define R_MAC0     0x00u   /* IDR0..IDR5, the six MAC bytes              */
#define R_TSD0     0x10u   /* four 32-bit transmit status registers      */
#define R_TSAD0    0x20u   /* four 32-bit transmit buffer addresses      */
#define R_RBSTART  0x30u   /* receive buffer physical base               */
#define R_CMD      0x37u   /* command: reset, receive enable, TX enable  */
#define R_CAPR     0x38u   /* receive read pointer, off by 16            */
#define R_IMR      0x3Cu   /* interrupt mask (kept at zero: polled)      */
#define R_ISR      0x3Eu   /* interrupt status (write 1 to clear)        */
#define R_TCR      0x40u   /* transmit configuration                     */
#define R_RCR      0x44u   /* receive configuration                      */
#define R_CFG9346  0x50u   /* config write protect (0 = normal)          */
#define R_CONFIG1  0x52u   /* power state (0 = awake)                    */

#define CMD_RESET  0x10u
#define CMD_RE     0x08u   /* receiver enable                            */
#define CMD_TE     0x04u   /* transmitter enable                         */

#define TSD_OWN    0x00002000u   /* host owns the descriptor after TX      */
#define TSD_OK     0x00008000u   /* transmitted without error              */
#define TSD_ABT    0x40000000u   /* transmit aborted                       */

#define RX_RING     8192u    /* RCR RBLEN=0: 8 KiB ring                    */
#define TX_SLOTS    4u
#define TX_SLOT     2048u    /* one page half: 1518-byte frame fits        */

static uint16_t io;
static uint8_t  bdf[3];
static int      ready;
static uint8_t  mac[6];

static uint8_t *rxbuf;            /* 16 KiB contiguous, HHDM pointer      */
static uint64_t rxphys;
static uint8_t *txbuf;            /* 16 KiB contiguous, four 2 KiB slots  */
static uint64_t txphys;
static unsigned rx_off;           /* next unconsumed ring offset          */
static unsigned tx_cur;           /* next descriptor, same order as card  */

static inline void cache_sync(void) { __asm__ volatile("wbinvd"); }

static void mac_str(const uint8_t m[6], char out[18])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 6; i++) {
        out[i * 3]     = hex[m[i] >> 4];
        out[i * 3 + 1] = hex[m[i] & 0xF];
        out[i * 3 + 2] = (i == 5) ? '\0' : ':';
    }
}

int rtl8139_init(void)
{
    if (!pci_find(0x10ec, 0x8139, bdf)) {
        serial_write("rtl8139: no Realtek RTL8139 (10ec:8139) on the PCI bus\n");
        return -1;
    }
    klog("rtl8139: found RTL8139 at %02x:%02x.%x", bdf[0], bdf[1], bdf[2]);

    /* I/O decoding (bit 0) and bus mastering (bit 2). The card's registers
     * live on the I/O BAR; without decoding the in/out reads all return 0xFF. */
    uint16_t cmd = pci_cfg_read16(bdf[0], bdf[1], bdf[2], 0x04);
    cmd |= 0x01 | 0x04;
    pci_cfg_write16(bdf[0], bdf[1], bdf[2], 0x04, cmd);

    uint32_t bar = (uint32_t)pci_bar(bdf[0], bdf[1], bdf[2], 0);
    io = (uint16_t)(bar & 0xFFFCu);
    if (io == 0) {
        serial_write("rtl8139: I/O BAR is not assigned - cannot reach registers\n");
        return -1;
    }

    /* Wake the card and software-reset it. The reset clears the command
     * register and the ring pointers. */
    outb((uint16_t)(io + R_CFG9346), 0x00);
    outb((uint16_t)(io + R_CMD), CMD_RESET);
    for (int i = 0; i < 1000 && (inb((uint16_t)(io + R_CMD)) & CMD_RESET); i++)
        io_wait();

    for (int i = 0; i < 6; i++)
        mac[i] = inb((uint16_t)(io + R_MAC0 + i));
    char s[18];
    mac_str(mac, s);

    /* One order-2 block (16 KiB, 16 KiB aligned) holds the 8 KiB ring with
     * room to spare; one more holds the four 2 KiB transmit buffers. Both are
     * physically contiguous because the card DMAs by physical address. */
    rxphys = pmm_alloc_order(2);
    txphys = pmm_alloc_order(2);
    if (!rxphys || !txphys || rxphys >= 0x100000000ULL || txphys >= 0x100000000ULL) {
        serial_write("rtl8139: out of contiguous DMA memory\n");
        return -1;
    }
    rxbuf = (uint8_t *)pmm_phys_to_virt(rxphys);
    txbuf = (uint8_t *)pmm_phys_to_virt(txphys);
    for (uint64_t i = 0; i < 16384; i++) {
        rxbuf[i] = 0;
        txbuf[i] = 0;
    }

    /* Polled driver: mask every interrupt and clear any stale status. */
    outw((uint16_t)(io + R_IMR), 0);
    outw((uint16_t)(io + R_ISR), 0xFFFF);

    /* 8 KiB ring, accept broadcast, multicast, our MAC and promiscuous (QEMU
     * SLIRP answers broadcast ARP/DHCP; the ring wraps inside 8 KiB, WRAP=0). */
    outl((uint16_t)(io + R_RCR), 0x0000000Fu);
    outl((uint16_t)(io + R_TCR), 0x03000700u);
    outl((uint16_t)(io + R_RBSTART), (uint32_t)rxphys);
    outw((uint16_t)(io + R_CAPR), (uint16_t)(0u - 16u));
    rx_off = 0;
    tx_cur = 0;

    outb((uint16_t)(io + R_CMD), CMD_RE | CMD_TE);

    cache_sync();
    ready = 1;
    klog("rtl8139: link up, mac %s", s);
    klog("rtl8139: rx ring 8192 bytes @0x%x, tx 4 desc @0x%x",
         (unsigned)rxphys, (unsigned)txphys);

    /* One broadcast frame through the real DMA path: the card reports TxOK
     * back in the descriptor, which proves it read our memory. */
    {
        uint8_t frame[60];
        for (int i = 0; i < 6; i++) frame[i] = 0xFF;
        for (int i = 0; i < 6; i++) frame[6 + i] = mac[i];
        frame[12] = 0x08; frame[13] = 0x00;
        for (int i = 14; i < 60; i++) frame[i] = (uint8_t)i;
        int r = rtl8139_tx(frame, 60);
        if (r > 0)
            klog("rtl8139: tx probe %d bytes, descriptor done", r);
        else
            serial_write("rtl8139: tx probe FAILED - card never took the frame\n");
    }
    return 0;
}

int rtl8139_present(void) { return ready ? 0 : -1; }

void rtl8139_mac(uint8_t out[6])
{
    for (int i = 0; i < 6; i++)
        out[i] = mac[i];
}

int rtl8139_tx(const uint8_t *frame, int len)
{
    if (!ready || frame == 0 || len <= 0 || len > 1514)
        return -1;

    /* Ethernet frames are at least 60 bytes without FCS; pad in our buffer so
     * the card never puts a runt on the wire. */
    int flen = len < 60 ? 60 : len;
    uint8_t *slot = txbuf + tx_cur * TX_SLOT;
    for (int i = 0; i < len; i++)
        slot[i] = frame[i];
    for (int i = len; i < flen; i++)
        slot[i] = 0;
    cache_sync();

    uint64_t phys = txphys + (uint64_t)tx_cur * TX_SLOT;
    outl((uint16_t)(io + R_TSAD0 + tx_cur * 4u), (uint32_t)phys);
    /* Bits 0..12 carry the size; the card takes ownership and sets OWN|OK
     * when the frame is out. */
    outl((uint16_t)(io + R_TSD0 + tx_cur * 4u), (uint32_t)flen);

    int ok = 0;
    for (int guard = 0; guard < 2000000; guard++) {
        uint32_t st = inl((uint16_t)(io + R_TSD0 + tx_cur * 4u));
        if ((st & TSD_OWN) && (st & TSD_OK)) {
            ok = 1;
            break;
        }
        if (st & TSD_ABT)
            break;
    }
    tx_cur = (tx_cur + 1u) % TX_SLOTS;
    return ok ? flen : -1;
}

int rtl8139_rx(uint8_t *out, int maxlen)
{
    if (!ready || out == 0 || maxlen <= 0)
        return 0;
    cache_sync();

    volatile uint16_t *hdr = (volatile uint16_t *)(rxbuf + rx_off);
    uint16_t status = hdr[0];
    if (!(status & 0x0001u))              /* RxStatusOK: no frame waiting     */
        return 0;

    uint16_t total = hdr[1];              /* frame bytes + 4-byte CRC         */
    int len = (int)total - 4;
    if (len < 0 || len > 1600) {
        /* Corrupt header: drop the ring contents and resynchronise rather
         * than looping on the same slot forever. */
        rx_off = 0;
        outw((uint16_t)(io + R_CAPR), (uint16_t)(0u - 16u));
        return 0;
    }
    if (len > maxlen)
        len = maxlen;
    for (int i = 0; i < len; i++)
        out[i] = rxbuf[(rx_off + 4u + (unsigned)i) & (RX_RING - 1u)];

    int adv = (4 + (int)total + 3) & ~3;
    hdr[0] = 0;                           /* consumed: do not read it again   */
    rx_off = (rx_off + (unsigned)adv) & (RX_RING - 1u);
    cache_sync();
    outw((uint16_t)(io + R_CAPR), (uint16_t)(rx_off - 16u));
    return len;
}
