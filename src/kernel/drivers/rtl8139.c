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
#include "string.h"
#include "idt.h"

/* Register offsets from the I/O BAR base (RTL8139 programming guide, and the
 * QEMU model in hw/net/rtl8139.c this driver is tested against). */
#define R_MAC0     0x00u   /* IDR0..IDR5, the six MAC bytes              */
#define R_TSD0     0x10u   /* four 32-bit transmit status registers      */
#define R_TSAD0    0x20u   /* four 32-bit transmit buffer addresses      */
#define R_RBSTART  0x30u   /* receive buffer physical base               */
#define R_CMD      0x37u   /* command: reset, receive enable, TX enable  */
#define R_CAPR     0x38u   /* receive read pointer, off by 16            */
#define R_CBR      0x3Au   /* current receive write address (no offset)  */
#define R_IMR      0x3Cu   /* interrupt mask (ROK only: RX wake-up)      */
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
#define CMD_BUF_EMPTY 0x01u  /* read-only: receive ring has no frame   */

#define RX_RING     65536u   /* RCR RBLEN=3: 64 KiB ring (fenetre TCP 32 Kio) */
#define RX_ALLOC_ORDER 4u    /* 16 pages contigues = 64 KiB, aligne 64 KiB */
#define TX_SLOTS    4u
#define TX_SLOT     2048u    /* one page half: 1518-byte frame fits        */

static uint16_t io;
static uint8_t  bdf[3];
static int      ready;
static int      irq_line = -1;
static int      irq_armed;
static volatile int irq_flag;
static uint8_t  mac[6];

static uint8_t *rxbuf;            /* 64 KiB contiguous, HHDM pointer      */
static uint64_t rxphys;
static uint8_t *txbuf;            /* 16 KiB contiguous, four 2 KiB slots  */
static uint64_t txphys;
static unsigned rx_off;           /* next unconsumed ring offset          */
static unsigned tx_cur;           /* next descriptor, same order as card  */
static uint8_t  tx_pending[TX_SLOTS]; /* slot handed to the card, not yet done */

static int tx_wait_done(int slot);

/* x86 DMA is cache-coherent (the PCI bus snoops the CPU cache): only ordering
 * between our stores/loads and the MMIO doorbell is needed. wbinvd flushed and
 * invalidated the whole cache on every TX and every RX poll, costing far more
 * than the frame copy itself under emulation. */
static inline void cache_sync(void)
{
    __asm__ volatile("mfence" ::: "memory");
}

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

    /* One order-4 block (64 KiB, 64 KiB aligned) holds the 64 KiB ring;
     * one order-2 block (16 KiB) holds the four 2 KiB transmit buffers. Both
     * are physically contiguous because the card DMAs by physical address. */
    rxphys = pmm_alloc_order(RX_ALLOC_ORDER);
    txphys = pmm_alloc_order(2);
    if (!rxphys || !txphys || rxphys >= 0x100000000ULL || txphys >= 0x100000000ULL) {
        serial_write("rtl8139: out of contiguous DMA memory\n");
        return -1;
    }
    rxbuf = (uint8_t *)pmm_phys_to_virt(rxphys);
    txbuf = (uint8_t *)pmm_phys_to_virt(txphys);
    for (uint64_t i = 0; i < RX_RING; i++)
        rxbuf[i] = 0;
    for (uint64_t i = 0; i < 16384; i++)
        txbuf[i] = 0;

    /* Mask interrupts while the rings are set up, then arm ROK (receive OK)
     * so a packet wakes the idle loop from hlt instead of waiting for the
     * 10 ms PIT tick (0.1.883). */
    outw((uint16_t)(io + R_IMR), 0);
    outw((uint16_t)(io + R_ISR), 0xFFFF);

    /* 64 KiB ring (RBLEN=3), accept broadcast, multicast, our MAC and
     * promiscuous (QEMU SLIRP answers broadcast ARP/DHCP; WRAP=0). */
    outl((uint16_t)(io + R_RCR), 0x0000180Fu);
    outl((uint16_t)(io + R_TCR), 0x03000700u);
    outl((uint16_t)(io + R_RBSTART), (uint32_t)rxphys);
    outw((uint16_t)(io + R_CAPR), (uint16_t)(0u - 16u));
    rx_off = 0;
    tx_cur = 0;

    outb((uint16_t)(io + R_CMD), CMD_RE | CMD_TE);

    cache_sync();
    ready = 1;

    /* Enable the receive interrupt and unmask its PCI line. The interrupt
     * handler only reads/clears ISR; the actual RX/TCP pump stays in the idle
     * loop, so no network code ever runs in IRQ context. */
    uint8_t line = pci_cfg_read8(bdf[0], bdf[1], bdf[2], 0x3C);
    if (line < 16) {
        irq_line = line;
        outw((uint16_t)(io + R_ISR), 0xFFFF);
        outw((uint16_t)(io + R_IMR), 0x0001u);   /* ROK */
        pic_unmask((uint8_t)line);
        irq_armed = 1;
        klog("rtl8139: rx irq line %u armed", (unsigned)line);
    } else {
        klog("rtl8139: no PCI IRQ line (%u), staying polled", (unsigned)line);
    }
    klog("rtl8139: link up, mac %s", s);
    klog("rtl8139: rx ring 65536 bytes @0x%x, tx 4 desc @0x%x",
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
        int last = (int)((tx_cur + TX_SLOTS - 1u) % TX_SLOTS);
        if (r > 0 && tx_wait_done(last) > 0) {
            tx_pending[last] = 0;
            klog("rtl8139: tx probe %d bytes, descriptor done", r);
        } else {
            serial_write("rtl8139: tx probe FAILED - card never took the frame\n");
        }
    }
    return 0;
}

int rtl8139_present(void) { return ready ? 0 : -1; }

int rtl8139_link_up(void) { return ready ? 1 : 0; }

int rtl8139_irq_armed(void) { return irq_armed; }

int rtl8139_irq_ack(void)
{
    if (!ready || !irq_armed)
        return 0;
    uint16_t isr = inw((uint16_t)(io + R_ISR));
    if (isr)
        outw((uint16_t)(io + R_ISR), isr);
    irq_flag = 1;
    return 1;
}

int rtl8139_irq_take(void)
{
    return __atomic_exchange_n(&irq_flag, 0, __ATOMIC_SEQ_CST);
}

void rtl8139_mac(uint8_t out[6])
{
    for (int i = 0; i < 6; i++)
        out[i] = mac[i];
}

static int tx_wait_done(int slot)
{
    uint16_t reg = (uint16_t)(io + R_TSD0 + (unsigned)slot * 4u);
    for (int guard = 0; guard < 2000000; guard++) {
        uint32_t st = inl(reg);
        if ((st & TSD_OWN) && (st & TSD_OK))
            return 1;
        if (st & TSD_ABT)
            return -1;
    }
    return -1;
}

int rtl8139_tx(const uint8_t *frame, int len)
{
    if (!ready || frame == 0 || len <= 0 || len > 1514)
        return -1;

    /* Le slot va etre reutilise : si la carte n'a pas encore fini le precedent
     * envoi, attendre sa fin avant d'ecraser le tampon DMA. Le cas courant
     * (4 slots, 3 segments par rafale TCP) ne bloque pas : on n'attend qu'a
     * partir du 5e segment, et le precedent est deja termine. */
    if (tx_pending[tx_cur]) {
        if (tx_wait_done((int)tx_cur) < 0)
            return -1;
        tx_pending[tx_cur] = 0;
    }

    /* Ethernet frames are at least 60 bytes without FCS; pad in our buffer so
     * the card never puts a runt on the wire. */
    int flen = len < 60 ? 60 : len;
    uint8_t *slot = txbuf + tx_cur * TX_SLOT;
    memcpy(slot, frame, (size_t)len);
    if (len < flen)
        memset(slot + len, 0, (size_t)(flen - len));
    cache_sync();

    uint64_t phys = txphys + (uint64_t)tx_cur * TX_SLOT;
    outl((uint16_t)(io + R_TSAD0 + tx_cur * 4u), (uint32_t)phys);
    /* Bits 0..12 carry the size; the card takes ownership and sets OWN|OK
     * when the frame is out. */
    outl((uint16_t)(io + R_TSD0 + tx_cur * 4u), (uint32_t)flen);
    tx_pending[tx_cur] = 1;
    tx_cur = (tx_cur + 1u) % TX_SLOTS;
    return flen;
}

int rtl8139_rx(uint8_t *out, int maxlen)
{
    if (!ready || out == 0 || maxlen <= 0)
        return 0;
    /* Ne jamais se fier au seul bit ROK du slot courant : apres un tour de
     * l'anneau, un octet de charge utile perime peut avoir le bit 0 a 1 et
     * passer pour un en-tete valide. La carte expose CMD.BUFE (bit 0, lecture
     * seule, calcule sur RxBufAddr/RxBufPtr) qui dit exactement s'il reste une
     * trame non lue. Sans ce test, le 9e lot d'echo de netbench tombait sur
     * des octets de payload, declarait l'en-tete corrompu et remettait
     * l'anneau a zero, perdant toutes les trames suivantes. */
    cache_sync();
    volatile uint16_t *hdr = (volatile uint16_t *)(rxbuf + rx_off);
    uint16_t status = hdr[0];
    if (!(status & 0x0001u))              /* cas courant a vide : aucun I/O   */
        return 0;
    if (inb((uint16_t)(io + R_CMD)) & CMD_BUF_EMPTY)
        return 0;                         /* slot perime, pas une vraie trame */
    uint16_t total = hdr[1];              /* frame bytes + 4-byte CRC         */
    int len = (int)total - 4;
    if (!(status & 0x0001u) || len < 0 || len > 1600) {
        /* En-tete invalide : repartir du pointeur d'ecriture materiel CBR
         * plutot que de remettre l'anneau a 0 (QEMU ou le materiel a pu
         * avancer depuis). */
        uint16_t cbr = inw((uint16_t)(io + R_CBR)) & (RX_RING - 1u);
        rx_off = cbr;
        outw((uint16_t)(io + R_CAPR), (uint16_t)(cbr - 16u));
        return 0;
    }
    if (len > maxlen)
        len = maxlen;
    unsigned start = (rx_off + 4u) & (RX_RING - 1u);
    int first = (int)(RX_RING - start);
    if (first > len)
        first = len;
    memcpy(out, rxbuf + start, (size_t)first);
    if (len > first)
        memcpy(out + first, rxbuf, (size_t)(len - first));

    int adv = (4 + (int)total + 3) & ~3;
    hdr[0] = 0;                           /* consumed: do not read it again   */
    rx_off = (rx_off + (unsigned)adv) & (RX_RING - 1u);
    cache_sync();
    outw((uint16_t)(io + R_CAPR), (uint16_t)(rx_off - 16u));
    return len;
}
