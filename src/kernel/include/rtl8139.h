/* WindClone — Realtek RTL8139 (PCI 10ec:8139) Ethernet driver.
 *
 * QEMU emulates the RTL8139 with `-device rtl8139,netdev=n0 -netdev user,id=n0`
 * (also `-nic user,model=rtl8139`), a much smaller register set than the e1000
 * and the card people most often mean by "the simple QEMU NIC". This is a
 * polled driver on the card's I/O BAR: an 8 KiB receive ring the card fills
 * through DMA (4-byte header, frame, CRC) and four transmit descriptors.
 * Frames are byte-for-byte the same Ethernet frames the e1000 driver moves, so
 * the IPv4/ARP/ICMP/UDP/TCP code above does not know which card is under it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RTL8139_H
#define WINDCLONE_RTL8139_H

#include <stdint.h>

/* Find the card, reset it and stand up the rings. 0 on success. */
int rtl8139_init(void);

/* 0 when the card is ready to send and receive, negative otherwise. */
int rtl8139_present(void);

/* 1 when the card is up; the RTL8139 has no standard link status bit. */
int rtl8139_link_up(void);

/* The card's MAC address, valid once present(). */
void rtl8139_mac(uint8_t out[6]);

/* Put one Ethernet frame on the wire. Returns the length transmitted, or -1. */
int rtl8139_tx(const uint8_t *frame, int len);

/* Take one received frame into `out`. Returns its length, or 0 when empty. */
int rtl8139_rx(uint8_t *out, int maxlen);

int rtl8139_irq_armed(void);
int rtl8139_irq_ack(void);
int rtl8139_irq_take(void);

#endif
