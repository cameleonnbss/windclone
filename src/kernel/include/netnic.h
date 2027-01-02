/* WindClone — the network card under the IP stack.
 *
 * One small seam between "a frame goes out / comes in" and whichever PCI NIC
 * the machine happens to have. At boot netnic_init() tries the Intel 82540EM
 * (e1000) first and falls back to the Realtek RTL8139; every protocol above
 * (ARP, ICMP, DHCP, DNS, UDP, TCP) calls these five functions and never names
 * a driver. That is what lets the same ISO run on
 *   -device e1000,netdev=n0 -netdev user,id=n0
 * and
 *   -device rtl8139,netdev=n0 -netdev user,id=n0
 * without a second copy of the stack.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NETNIC_H
#define WINDCLONE_NETNIC_H

#include <stdint.h>

/* Probe e1000 then rtl8139 and bring the first one found up. 0 on success,
 * -1 when no supported card is on the bus. */
int netnic_init(void);

/* 0 when a card is present and ready, negative otherwise. */
int netnic_present(void);

/* 1 when the active card reports a live link on the wire. */
int netnic_link_up(void);

/* The active card's MAC address, valid once present() is 0. */
void netnic_mac(uint8_t out[6]);

/* Send one Ethernet frame. Returns the length sent, or -1. */
int netnic_tx(const uint8_t *frame, int len);

/* Receive one Ethernet frame. Returns its length, or 0 when nothing waits. */
int netnic_rx(uint8_t *out, int maxlen);

/* "e1000" or "rtl8139" once a card is up, "none" before that. */
const char *netnic_name(void);

/* 1 when the active card wakes the CPU through a hardware IRQ on RX. */
int netnic_irq_armed(void);

/* Clear the card interrupt source from IRQ context. 1 when the active card
 * owns this interrupt line. */
int netnic_irq_ack(void);

/* 1 if a receive IRQ arrived since the last call; clears the latch. */
int netnic_irq_take(void);

#endif
