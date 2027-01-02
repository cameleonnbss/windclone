/* WindClone — the network card seam. See netnic.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>

#include "netnic.h"
#include "e1000.h"
#include "rtl8139.h"
#include "serial.h"

enum { NIC_NONE, NIC_E1000, NIC_RTL8139 };

static int active = NIC_NONE;

int netnic_init(void)
{
    active = NIC_NONE;
    if (e1000_init() == 0) {
        active = NIC_E1000;
        return 0;
    }
    if (rtl8139_init() == 0) {
        active = NIC_RTL8139;
        serial_write("netnic: using rtl8139\n");
        return 0;
    }
    return -1;
}

int netnic_present(void)
{
    if (active == NIC_E1000)
        return e1000_present();
    if (active == NIC_RTL8139)
        return rtl8139_present();
    return -1;
}

int netnic_link_up(void)
{
    if (active == NIC_E1000)
        return e1000_link_up();
    if (active == NIC_RTL8139)
        return rtl8139_link_up();
    return 0;
}

void netnic_mac(uint8_t out[6])
{
    if (active == NIC_E1000) {
        e1000_mac(out);
        return;
    }
    if (active == NIC_RTL8139) {
        rtl8139_mac(out);
        return;
    }
    for (int i = 0; i < 6; i++)
        out[i] = 0;
}

int netnic_tx(const uint8_t *frame, int len)
{
    if (active == NIC_E1000)
        return e1000_tx(frame, len);
    if (active == NIC_RTL8139)
        return rtl8139_tx(frame, len);
    return -1;
}

int netnic_rx(uint8_t *out, int maxlen)
{
    if (active == NIC_E1000)
        return e1000_rx(out, maxlen);
    if (active == NIC_RTL8139)
        return rtl8139_rx(out, maxlen);
    return 0;
}

const char *netnic_name(void)
{
    if (active == NIC_E1000)
        return "e1000";
    if (active == NIC_RTL8139)
        return "rtl8139";
    return "none";
}

int netnic_irq_armed(void)
{
    if (active == NIC_RTL8139)
        return rtl8139_irq_armed();
    if (active == NIC_E1000)
        return e1000_irq_armed();
    return 0;
}

int netnic_irq_ack(void)
{
    if (active == NIC_RTL8139)
        return rtl8139_irq_ack();
    if (active == NIC_E1000)
        return e1000_irq_ack();
    return 0;
}

int netnic_irq_take(void)
{
    if (active == NIC_RTL8139)
        return rtl8139_irq_take();
    if (active == NIC_E1000)
        return e1000_irq_take();
    return 0;
}
