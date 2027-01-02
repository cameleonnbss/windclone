/* WindClone — Intel PIIX3 UHCI host controller + USB HID driver (v0.1.716).
 *
 * See src/kernel/include/uhci.h for the overview. The controller is driven by
 * polling: a 1024-entry frame list points to one control queue head (used for
 * every control transfer, three TDs: SETUP, DATA, STATUS) chained to one
 * interrupt queue head per HID device (one IN TD, re-armed after each report).
 * No UHCI interrupt is used; the transfer descriptors live in frames obtained
 * from the physical frame allocator and are read/written through
 * pmm_phys_to_virt().
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "uhci.h"
#include "usbmsc.h"
#include "pci.h"
#include "pmm.h"
#include "io.h"
#include "log.h"
#include "serial.h"

/* UHCI register offsets (I/O space, BAR4). */
#define UHCI_USBCMD   0x00
#define UHCI_USBSTS   0x02
#define UHCI_USBINTR  0x04
#define UHCI_FRNUM    0x06
#define UHCI_FLBASE   0x08
#define UHCI_SOFMOD   0x0C
#define UHCI_PORTSC1  0x10

#define UHCI_CMD_RS       (1u << 0)
#define UHCI_CMD_HCRESET  (1u << 1)
#define UHCI_STS_HCHALTED (1u << 5)

#define PORT_CCS          (1u << 0)
#define PORT_CSC          (1u << 1)
#define PORT_EN           (1u << 2)
#define PORT_ENC          (1u << 3)
#define PORT_RESET        (1u << 9)

#define PID_IN     0x69u
#define PID_OUT    0xE1u
#define PID_SETUP  0x2Du

#define TD_ACTIVE  (1u << 23)
#define TD_STALL   (1u << 22)
#define TD_BABBLE  (1u << 20)
#define TD_TIMEOUT (1u << 18)
#define TD_ERRS    (TD_STALL | TD_BABBLE | TD_TIMEOUT)
#define TD_ERRCNT  (3u << 27)

#define LINK_TERM  1u
#define LINK_QH    2u
#define LINK_DEPTH 4u

#define MAX_HID 4
#define DATA_MAX 1024

struct hid_dev {
    int used;
    uint8_t addr;
    uint8_t ep_in;
    uint16_t maxpkt;
    uint16_t vid, pid;
    int kind;                    /* 0 other, 1 keyboard, 2 mouse, 3 gamepad */
    int nbtn, naxes;
    uint8_t btn_bit[16];
    uint8_t ax_usage[8];
    uint8_t ax_bit[8];
    uint8_t ax_size[8];
    uint8_t ax_sign[8];
    int report_len;
    uint8_t last[64];
    uint8_t have_report;
    uint32_t seq;
    int axes[6];
    uint32_t buttons;
    int pov;                     /* -1 centered, 0..7 hat switch (N, NE, E, ...) */
    int npov;
    uint8_t pov_bit, pov_size;
    /* interrupt transfer objects (one frame) */
    uint64_t qh_phys, td_phys, buf_phys;
};

static struct hid_dev hid[MAX_HID];
static int usb_ready;
static int usb_ports;
/* Hotplug bookkeeping per root port: which USB address the port holds (0 =
 * empty), the CCS level already handled, and whether an enumeration attempt
 * failed while the device stayed attached (wait for a disconnect). */
static uint8_t port_addr[4];
static uint8_t port_ccs_last[4];
static uint8_t port_tried[4];
static uint16_t io_base;
static uint64_t fl_phys;          /* 1024-entry frame list (4 KiB) */
static uint64_t ctrl_phys;        /* control QH + 3 TDs + setup/data buffers */
static uint64_t bulk_desc_phys;   /* bulk QH + TD chain (one frame) */
static uint64_t bulk_buf_phys;    /* bulk bounce buffer, 4 KiB */
static uint64_t bulk_qh_phys;
static unsigned qh_count;         /* control QH + interrupt QHs */
static uint64_t qh_phys[MAX_HID + 1];

static volatile uint8_t *kv(uint64_t phys)
{
    return (volatile uint8_t *)(uintptr_t)pmm_phys_to_virt(phys);
}

static uint32_t rd32(volatile uint8_t *p, uint32_t off)
{
    return (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) |
           ((uint32_t)p[off + 2] << 16) | ((uint32_t)p[off + 3] << 24);
}

static void wr32(volatile uint8_t *p, uint32_t off, uint32_t v)
{
    p[off] = (uint8_t)v;
    p[off + 1] = (uint8_t)(v >> 8);
    p[off + 2] = (uint8_t)(v >> 16);
    p[off + 3] = (uint8_t)(v >> 24);
}

static inline void barrier(void)
{
    __asm__ volatile("" ::: "memory");
}

static void serial_hex32(uint32_t v);
static void serial_dec32(uint32_t v);

static uint16_t ur16(uint16_t off) { return inw((uint16_t)(io_base + off)); }
static void uw16(uint16_t off, uint16_t v) { outw((uint16_t)(io_base + off), v); }
static void uw32(uint16_t off, uint32_t v) { outl((uint16_t)(io_base + off), v); }

static void delay_us(uint32_t us)
{
    for (uint32_t i = 0; i < us; i++)
        io_wait();
}

static void delay_ms(uint32_t ms)
{
    delay_us(ms * 1000u);
}

/* Rebuild the schedule: frame list -> control QH -> interrupt QHs. */
static void rebuild_schedule(void)
{
    volatile uint8_t *fl = kv(fl_phys);
    for (unsigned i = 0; i < 1024; i++)
        wr32(fl, i * 4, (uint32_t)qh_phys[0] | LINK_QH);
    for (unsigned i = 0; i < qh_count; i++) {
        volatile uint8_t *q = kv(qh_phys[i]);
        uint32_t next = (i + 1 < qh_count)
                        ? ((uint32_t)qh_phys[i + 1] | LINK_QH) : LINK_TERM;
        wr32(q, 0, next);
    }
    barrier();
}

/* One control transfer on endpoint 0. `wlen` is the number of data-stage
 * bytes (<= DATA_MAX); `in` selects an IN data stage. Returns 0 on success
 * and stores the actual data length in *actual. */
int uhci_ctrl(uint8_t addr, uint8_t rtype, uint8_t req, uint16_t value,
                     uint16_t index, const uint8_t *out, uint8_t *in,
                     uint16_t wlen, uint16_t *actual)
{
    if (wlen > DATA_MAX)
        return -1;
    volatile uint8_t *c = kv(ctrl_phys);
    /* QH 0x00, SETUP TD 0x10, DATA TD 0x20, STATUS TD 0x30,
     * SETUP buffer 0x40, DATA buffer 0x80. */
    uint32_t setup_buf = (uint32_t)(ctrl_phys + 0x40);
    uint32_t data_buf = (uint32_t)(ctrl_phys + 0x80);
    volatile uint8_t *sb = kv(ctrl_phys + 0x40);
    sb[0] = rtype;
    sb[1] = req;
    sb[2] = (uint8_t)value;
    sb[3] = (uint8_t)(value >> 8);
    sb[4] = (uint8_t)index;
    sb[5] = (uint8_t)(index >> 8);
    sb[6] = (uint8_t)wlen;
    sb[7] = (uint8_t)(wlen >> 8);
    uint8_t *db = (uint8_t *)(uintptr_t)pmm_phys_to_virt(ctrl_phys + 0x80);
    if (wlen && out != NULL) {
        for (uint16_t i = 0; i < wlen; i++)
            db[i] = out[i];
    } else if (wlen && in != NULL) {
        for (uint16_t i = 0; i < wlen; i++)
            db[i] = 0;
    }
    barrier();

    uint32_t setup_td = (uint32_t)(ctrl_phys + 0x10);
    uint32_t data_td = (uint32_t)(ctrl_phys + 0x20);
    uint32_t status_td = (uint32_t)(ctrl_phys + 0x30);
    uint32_t dev = (uint32_t)addr << 8;
    /* SETUP: 8 bytes, DATA0 */
    wr32(c, 0x10, (wlen ? (data_td | LINK_DEPTH) : (status_td | LINK_DEPTH)));
    wr32(c, 0x14, TD_ACTIVE | TD_ERRCNT);
    wr32(c, 0x18, PID_SETUP | dev | ((8u - 1u) << 21));
    wr32(c, 0x1C, setup_buf);
    /* DATA */
    if (wlen) {
        uint32_t dtok = (in ? PID_IN : PID_OUT) | dev | (((uint32_t)wlen - 1u) << 21);
        wr32(c, 0x20, status_td | LINK_DEPTH);
        wr32(c, 0x24, TD_ACTIVE | TD_ERRCNT);
        wr32(c, 0x28, dtok);
        wr32(c, 0x2C, data_buf);
    } else {
        wr32(c, 0x20, LINK_TERM);
        wr32(c, 0x24, 0);
        wr32(c, 0x28, 0);
        wr32(c, 0x2C, 0);
    }
    /* STATUS: opposite direction, zero length (maxlen field 0x7FF => 0). */
    wr32(c, 0x30, LINK_TERM);
    wr32(c, 0x34, TD_ACTIVE | TD_ERRCNT);
    wr32(c, 0x38, ((wlen && in) ? PID_OUT : PID_IN) | dev | (0x7FFu << 21));
    wr32(c, 0x3C, data_buf);
    /* Arm the control QH. */
    wr32(c, 0x04, setup_td);
    barrier();

    int ok = 0;
    uint16_t got = 0;
    for (uint32_t spin = 0; spin < 1000000u; spin++) {
        if ((spin & 7u) == 0)
            io_wait();
        uint32_t su = rd32(c, 0x14);
        uint32_t dc = wlen ? rd32(c, 0x24) : 0;
        uint32_t st = rd32(c, 0x34);
        if ((su & TD_ERRS) || (wlen && (dc & TD_ERRS)) || (st & TD_ERRS))
            break;
        if ((su & TD_ACTIVE) || (wlen && (dc & TD_ACTIVE)) || (st & TD_ACTIVE))
            continue;
        if (wlen) {
            got = (uint16_t)(((dc & 0x7FFu) + 1u) & 0x7FFu);
            if (got > wlen)
                got = wlen;
            if (in != NULL) {
                for (uint16_t i = 0; i < got; i++)
                    in[i] = db[i];
            }
        }
        ok = 1;
        break;
    }
    /* Disarm QH and clear the TD status words. */
    wr32(c, 0x04, LINK_TERM);
    wr32(c, 0x14, 0);
    wr32(c, 0x24, 0);
    wr32(c, 0x34, 0);
    barrier();
    if (actual != NULL)
        *actual = ok ? got : 0;
    return ok ? 0 : -1;
}

/* One bulk transfer on `ep` (used by usbmsc.c). Each transfer descriptor
 * carries at most one packet of `mps` bytes; the TD chain and the bounce
 * buffer live in the two bulk frames allocated by usbhid_init(). */
int uhci_bulk_xfer(uint8_t addr, uint8_t ep, uint16_t mps, int in,
                   void *buf, uint32_t len, int toggle, uint32_t *actual)
{
    if (bulk_desc_phys == 0 || bulk_buf_phys == 0 || len > 4096)
        return -1;
    if (len == 0) {
        if (actual != NULL)
            *actual = 0;
        return 0;
    }
    if (mps == 0 || mps > 512)
        mps = 64;
    uint32_t ntd = (len + mps - 1u) / mps;
    if (ntd > 250)
        return -1;

    uint8_t *db = (uint8_t *)(uintptr_t)pmm_phys_to_virt(bulk_buf_phys);
    if (!in && buf != NULL) {
        const uint8_t *sb = (const uint8_t *)buf;
        for (uint32_t i = 0; i < len; i++)
            db[i] = sb[i];
    } else if (in && buf != NULL) {
        for (uint32_t i = 0; i < len; i++)
            db[i] = 0;
    }

    volatile uint8_t *bq = kv(bulk_desc_phys);
    volatile uint8_t *tds = kv(bulk_desc_phys + 0x10);
    uint32_t td_base = (uint32_t)(bulk_desc_phys + 0x10);
    uint32_t off = 0;
    uint32_t dev = (uint32_t)addr << 8;
    for (uint32_t i = 0; i < ntd; i++) {
        uint32_t chunk = len - off;
        if (chunk > mps)
            chunk = mps;
        uint32_t td_off = i * 16;
        uint32_t next = (i + 1 < ntd)
                        ? ((td_base + (i + 1) * 16) | LINK_DEPTH)
                        : LINK_TERM;
        wr32(tds, td_off + 0x00, next);
        wr32(tds, td_off + 0x04, TD_ACTIVE | TD_ERRCNT);
        uint32_t tok = (in ? PID_IN : PID_OUT) | dev |
                       ((uint32_t)(ep & 0x0F) << 15) |
                       ((toggle & 1) ? (1u << 19) : 0) |
                       ((chunk - 1u) << 21);
        wr32(tds, td_off + 0x08, tok);
        wr32(tds, td_off + 0x0C, (uint32_t)(bulk_buf_phys + off));
        toggle ^= 1;
        off += chunk;
    }
    /* Bulk QH: horizontal link terminated, element points to the TD chain. */
    wr32(bq, 0x00, LINK_TERM);
    wr32(bq, 0x04, td_base | LINK_DEPTH);
    barrier();
    /* Temporarily chain the bulk QH after the last scheduled QH. */
    volatile uint8_t *last = kv(qh_phys[qh_count - 1]);
    uint32_t saved = rd32(last, 0);
    wr32(last, 0, (uint32_t)bulk_desc_phys | LINK_QH);
    barrier();

    int ok = 0;
    for (uint32_t spin = 0; spin < 5000000u; spin++) {
        if ((spin & 7u) == 0)
            io_wait();
        int busy = 0, err = 0;
        for (uint32_t i = 0; i < ntd; i++) {
            uint32_t ctrl = rd32(tds, i * 16 + 0x04);
            if (ctrl & TD_ERRS) {
                err = 1;
                break;
            }
            if (ctrl & TD_ACTIVE)
                busy = 1;
        }
        if (err)
            break;
        if (!busy) {
            ok = 1;
            break;
        }
    }
    uint32_t got_total = 0;
    if (ok) {
        if (in && buf != NULL) {
            uint8_t *dst = (uint8_t *)buf;
            uint32_t pos = 0;
            for (uint32_t i = 0; i < ntd; i++) {
                uint32_t chunk = len - pos;
                if (chunk > mps)
                    chunk = mps;
                uint32_t ctrl = rd32(tds, i * 16 + 0x04);
                uint32_t l = ((ctrl & 0x7FFu) + 1u) & 0x7FFu;
                if (l > chunk)
                    l = chunk;
                for (uint32_t k = 0; k < l; k++)
                    dst[pos + k] = db[pos + k];
                got_total += l;
                if (l < chunk)
                    break;
                pos += chunk;
            }
        } else {
            got_total = len;
        }
    }
    wr32(last, 0, saved);
    wr32(bq, 0x04, LINK_TERM);
    for (uint32_t i = 0; i < ntd; i++)
        wr32(tds, i * 16 + 0x04, 0);
    barrier();
    if (actual != NULL)
        *actual = ok ? got_total : 0;
    return ok ? 0 : -1;
}

/* --- HID report descriptor parser --------------------------------------- */
struct hid_layout {
    int kind;
    int report_bits;
    int nbtn;
    uint8_t btn_bit[16];
    int naxes;
    uint8_t ax_usage[8];
    uint8_t ax_bit[8];
    uint8_t ax_size[8];
    uint8_t ax_sign[8];
    int npov;
    uint8_t pov_bit, pov_size;
};

static void hid_parse(const uint8_t *d, int len, struct hid_layout *out)
{
    uint32_t usage_page = 0;
    uint32_t rep_size = 0, rep_count = 0;
    int32_t log_min = 0;
    uint32_t lusage[16];
    int nlocal = 0;
    int has_min = 0, has_max = 0;
    uint32_t umin = 0, umax = 0;
    int depth = 0;
    int bits = 0;
    int kind = 0;
    int nbtn = 0, naxes = 0;
    int npov = 0;
    uint8_t pov_bit = 0, pov_size = 0;

    for (int i = 0; i < len; ) {
        uint8_t b = d[i++];
        int size = b & 3;
        if (size == 3)
            size = 4;
        int type = (b >> 2) & 3;
        int tag = b >> 4;
        uint32_t u = 0;
        for (int k = 0; k < size && i + k < len; k++)
            u |= (uint32_t)d[i + k] << (8 * k);
        i += size;
        if (type == 1) {                 /* global */
            switch (tag) {
            case 0: usage_page = u; break;
            case 1: log_min = (size == 1) ? (int8_t)u :
                              (size == 2) ? (int16_t)u : (int32_t)u; break;
            case 2: break;          /* logical max: not needed */
            case 7: rep_size = u; break;
            case 8: /* report id: not handled, treated as 0 */ break;
            case 9: rep_count = u; break;
            default: break;
            }
        } else if (type == 2) {          /* local */
            switch (tag) {
            case 0:
                if (nlocal < 16) {
                    lusage[nlocal++] = (size == 4) ? u
                                       : ((usage_page << 16) | (u & 0xFFFFu));
                }
                break;
            case 1:
                has_min = 1;
                umin = (size == 4) ? u : ((usage_page << 16) | (u & 0xFFFFu));
                break;
            case 2:
                has_max = 1;
                umax = (size == 4) ? u : ((usage_page << 16) | (u & 0xFFFFu));
                break;
            default: break;
            }
        } else if (type == 0) {          /* main */
            if (tag == 0xA) {            /* Collection */
                if (depth == 0 && nlocal > 0) {
                    uint32_t page = lusage[0] >> 16;
                    uint32_t use = lusage[0] & 0xFFFFu;
                    if (page == 0x01 && (use == 0x04 || use == 0x05))
                        kind = USBHID_GAMEPAD;
                    else if (page == 0x01 && use == 0x02)
                        kind = 2;
                    else if (page == 0x01 && use == 0x06)
                        kind = 1;
                }
                depth++;
            } else if (tag == 0xC) {     /* End Collection */
                if (depth > 0)
                    depth--;
            } else if (tag == 0x8) {     /* Input */
                uint32_t flags = u;
                int n = (int)rep_count;
                if (n < 0)
                    n = 0;
                if (depth == 1 && !(flags & 1u) && (flags & 2u)) {
                    for (int j = 0; j < n; j++) {
                        uint32_t use = 0;
                        if (j < nlocal) {
                            use = lusage[j];
                        } else if (has_min) {
                            uint32_t page = umin >> 16;
                            uint32_t base = umin & 0xFFFFu;
                            if (!page)
                                page = usage_page;
                            use = (page << 16) | ((base + (uint32_t)j) & 0xFFFFu);
                        }
                        uint32_t page = use >> 16;
                        uint32_t code = use & 0xFFFFu;
                        int a = -1;
                        if (page == 0x09) {
                            if (nbtn < 16)
                                out->btn_bit[nbtn++] = (uint8_t)bits;
                            (void)code;
                        } else if (page == 0x01 && code == 0x39) {
                            if (npov < 1) {
                                pov_bit = (uint8_t)bits;
                                pov_size = (uint8_t)rep_size;
                                npov = 1;
                            }
                        } else if (page == 0x01 && code >= 0x30 && code <= 0x35) {
                            a = (int)(code - 0x30);
                            if (naxes < 8) {
                                out->ax_usage[naxes] = (uint8_t)a;
                                out->ax_bit[naxes] = (uint8_t)bits;
                                out->ax_size[naxes] = (uint8_t)rep_size;
                                out->ax_sign[naxes] = (uint8_t)(log_min < 0);
                                naxes++;
                            }
                        }
                        bits += (int)rep_size;
                    }
                } else {
                    bits += (int)rep_size * n;
                }
                (void)has_max;
                (void)umax;
            }
            if (tag != 0xC) {
                nlocal = 0;
                has_min = 0;
                has_max = 0;
            }
        }
    }
    out->kind = kind;
    out->report_bits = bits;
    out->nbtn = nbtn;
    out->naxes = naxes;
    out->npov = npov;
    out->pov_bit = pov_bit;
    out->pov_size = pov_size;
}

static uint32_t report_bits_get(const uint8_t *rep, int len, int bit, int size)
{
    uint32_t v = 0;
    for (int k = 0; k < size && k < 32; k++) {
        int pos = bit + k;
        if (pos / 8 >= len)
            break;
        if (rep[pos / 8] & (1u << (pos & 7)))
            v |= 1u << k;
    }
    return v;
}

static void hid_apply_report(struct hid_dev *h)
{
    int len = h->report_len;
    if (len > (int)sizeof h->last)
        len = (int)sizeof h->last;
    uint32_t buttons = 0;
    uint32_t was_btn = h->buttons;
    int was_pov = h->pov;
    int was_ax[6];
    for (int a = 0; a < 6; a++)
        was_ax[a] = h->axes[a];
    /* Hat switch (usage 0x39): raw 0..7 = N, NE, E, SE, S, SW, W, NW;
     * 8..15 is the null state, reported as centered (-1). */
    int pov = -1;
    if (h->npov && h->pov_size > 0 && h->pov_size <= 8) {
        uint32_t raw = report_bits_get(h->last, len, h->pov_bit, h->pov_size);
        if (raw <= 7u)
            pov = (int)raw;
    }
    h->pov = pov;
    for (int i = 0; i < h->nbtn && i < 16; i++) {
        int bit = h->btn_bit[i];
        if (bit / 8 < len && (h->last[bit / 8] & (1u << (bit & 7))))
            buttons |= 1u << i;
    }
    h->buttons = buttons & 0xFFFu;
    for (int a = 0; a < 6; a++)
        h->axes[a] = 128;
    for (int i = 0; i < h->naxes && i < 8; i++) {
        int u = h->ax_usage[i];
        int size = h->ax_size[i];
        if (size <= 0 || size > 32 || u < 0 || u > 5)
            continue;
        uint32_t raw = report_bits_get(h->last, len, h->ax_bit[i], size);
        int32_t val;
        if (h->ax_sign[i] && size < 32) {
            /* sign-extend */
            uint32_t signbit = 1u << (size - 1);
            if (raw & signbit) {
                int32_t s = (int32_t)(raw | ~(signbit - 1u));
                /* signed axis: map [-2^(n-1), 2^(n-1)-1] to 0..255 */
                int32_t lo = -(int32_t)signbit;
                int32_t hi = (int32_t)signbit - 1;
                int64_t span = (int64_t)hi - lo;
                int64_t scaled = ((int64_t)s - lo) * 255 / (span ? span : 1);
                val = (int32_t)scaled;
            } else {
                int32_t lo = -(int32_t)signbit;
                int32_t hi = (int32_t)signbit - 1;
                int64_t span = (int64_t)hi - lo;
                val = (int32_t)(((int64_t)raw - lo) * 255 / (span ? span : 1));
            }
        } else if (size > 8) {
            val = (int32_t)(raw >> (size - 8));
        } else if (size < 8) {
            uint32_t max = (1u << size) - 1u;
            val = (int32_t)(raw * 255u / (max ? max : 1u));
        } else {
            val = (int32_t)raw;
        }
        if (val < 0)
            val = 0;
        if (val > 255)
            val = 255;
        h->axes[u] = (int)val;
    }
    if (buttons != was_btn || pov != was_pov || h->axes[0] != was_ax[0] ||
        h->axes[1] != was_ax[1] || h->axes[2] != was_ax[2] ||
        h->axes[3] != was_ax[3] || h->axes[4] != was_ax[4] ||
        h->axes[5] != was_ax[5]) {
        uint32_t tmp = h->buttons;
        serial_write("usb: gamepad report x=");
        serial_dec32((uint32_t)h->axes[0]);
        serial_write(" y=");
        serial_dec32((uint32_t)h->axes[1]);
        serial_write(" z=");
        serial_dec32((uint32_t)h->axes[2]);
        serial_write(" rx=");
        serial_dec32((uint32_t)h->axes[3]);
        serial_write(" ry=");
        serial_dec32((uint32_t)h->axes[4]);
        serial_write(" rz=");
        serial_dec32((uint32_t)h->axes[5]);
        serial_write(" buttons=0x");
        serial_hex32(tmp);
        serial_write(" pov=");
        if (pov < 0)
            serial_write("-1");
        else
            serial_dec32((uint32_t)pov);
        serial_write("\n");
    }
}

/* --- enumeration --------------------------------------------------------- */
static int usb_str_desc(uint8_t addr, uint8_t idx, char *out, int cap)
{
    uint8_t d[128];
    uint16_t got = 0;
    if (idx == 0 || cap < 2)
        return -1;
    for (int i = 0; i < (int)sizeof d; i++)
        d[i] = 0;
    if (uhci_ctrl(addr, 0x80, 6, (uint16_t)(0x0300 | idx), 0, NULL, d,
                  sizeof d, &got) != 0)
        return -1;
    if (got < 2 || d[1] != 3)
        return -1;
    int n = 0;
    for (int i = 2; i + 1 < got && n + 1 < cap; i += 2) {
        uint16_t ch = (uint16_t)(d[i] | ((uint16_t)d[i + 1] << 8));
        out[n++] = (ch >= 32 && ch < 127) ? (char)ch : '?';
    }
    out[n] = '\0';
    return n;
}

static void serial_hex32(uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    char b[9];
    for (int i = 0; i < 8; i++)
        b[i] = hx[(v >> (28 - 4 * i)) & 0xF];
    b[8] = '\0';
    serial_write(b);
}

static void serial_dec32(uint32_t v)
{
    char b[12];
    int n = 0;
    if (v == 0)
        b[n++] = '0';
    while (v > 0 && n < 11) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0)
        serial_write((char[]){ b[--n], 0 });
}

/* Enumerate one device on `port` (0-based) at USB address 0 after a reset.
 * Returns 0 when a HID interface was registered. */
static int usb_enumerate_port(unsigned port, uint8_t addr)
{
    uint16_t psc = (uint16_t)(UHCI_PORTSC1 + port * 2);
    uint16_t st = ur16(psc);
    if (!(st & PORT_CCS))
        return -1;
    serial_write("usb: port ");
    serial_dec32(port + 1);
    serial_write(" connected\n");
    /* Reset the port (>= 10 ms), then enable it. */
    uw16(psc, PORT_RESET);
    delay_ms(20);
    uw16(psc, 0);
    delay_ms(5);
    uw16(psc, PORT_EN | PORT_CSC);
    delay_ms(5);
    st = ur16(psc);
    if (!(st & PORT_EN)) {
        serial_write("usb: port enable failed\n");
        return -1;
    }

    uint8_t desc[64];
    uint16_t got = 0;
    for (int i = 0; i < (int)sizeof desc; i++)
        desc[i] = 0;
    if (uhci_ctrl(0, 0x80, 6, 0x0100, 0, NULL, desc, 18, &got) != 0 ||
        got < 18 || desc[1] != 1) {
        serial_write("usb: device descriptor failed\n");
        return -1;
    }
    uint16_t vid = (uint16_t)(desc[8] | ((uint16_t)desc[9] << 8));
    uint16_t pid = (uint16_t)(desc[10] | ((uint16_t)desc[11] << 8));
    uint8_t mps0 = desc[7];
    (void)mps0;
    uint8_t i_man = desc[14], i_prod = desc[15];

    if (uhci_ctrl(0, 0x00, 5, addr, 0, NULL, NULL, 0, &got) != 0) {
        serial_write("usb: SET_ADDRESS failed\n");
        return -1;
    }
    delay_ms(2);
    serial_write("usb: device vid=");
    serial_hex32(vid);
    serial_write(" pid=");
    serial_hex32(pid);
    serial_write(" addr=");
    serial_dec32(addr);
    serial_write("\n");

    /* Configuration descriptor: interface HID + interrupt IN endpoint. */
    for (int i = 0; i < (int)sizeof desc; i++)
        desc[i] = 0;
    if (uhci_ctrl(addr, 0x80, 6, 0x0200, 0, NULL, desc, 64, &got) != 0 ||
        got < 9 || desc[1] != 2) {
        serial_write("usb: config descriptor failed\n");
        return -1;
    }
    int total = desc[2] | (desc[3] << 8);
    if (total > 64)
        total = 64;
    int pos = 0;
    int is_hid = 0, ifnum = 0, ep_in = 0, mps = 0, report_len = 0, interval = 0;
    int iface_hid_class = 0;
    int is_msc = 0, msc_ep_in = 0, msc_ep_out = 0;
    int msc_mps_in = 0, msc_mps_out = 0;
    while (pos + 2 <= got && pos + desc[pos] <= got && desc[pos] >= 2) {
        uint8_t blen = desc[pos], dtype = desc[pos + 1];
        if (dtype == 4 && blen >= 9) {
            ifnum = desc[pos + 2];
            if (desc[pos + 5] == 3)
                iface_hid_class = 1;
            if (desc[pos + 5] == 8 && desc[pos + 6] == 6 &&
                desc[pos + 7] == 0x50)
                is_msc = 1;
        } else if (dtype == 5 && blen >= 7) {
            uint8_t epa = desc[pos + 2];
            uint8_t attr = (uint8_t)(desc[pos + 3] & 3u);
            uint16_t epmps = (uint16_t)(desc[pos + 4] | (desc[pos + 5] << 8));
            if ((epa & 0x80) && attr == 3) {
                ep_in = epa;
                mps = epmps;
                interval = desc[pos + 6];
            }
            if (attr == 2) {
                if (epa & 0x80) {
                    msc_ep_in = epa;
                    msc_mps_in = epmps;
                } else {
                    msc_ep_out = epa;
                    msc_mps_out = epmps;
                }
            }
        } else if (dtype == 0x21 && blen >= 9) {
            report_len = desc[pos + 7] | (desc[pos + 8] << 8);
            is_hid = 1;
        }
        pos += blen;
    }
    if (is_msc && msc_ep_in && msc_ep_out) {
        if (uhci_ctrl(addr, 0x00, 9, 1, 0, NULL, NULL, 0, &got) != 0) {
            serial_write("usb: SET_CONFIGURATION failed\n");
            return -1;
        }
        if (usbmsc_probe(addr, (uint8_t)msc_ep_in, (uint8_t)msc_ep_out,
                         (uint16_t)msc_mps_in, (uint16_t)msc_mps_out,
                         vid, pid) == 0)
            return 0;
        serial_write("usb: mass storage probe failed\n");
        return -1;
    }
    if (!is_hid || !iface_hid_class || !ep_in || mps == 0 || report_len <= 0) {
        serial_write("usb: not a HID device with an interrupt IN endpoint\n");
        return -1;
    }
    if (mps > 64)
        mps = 64;

    /* Select configuration 1. */
    if (uhci_ctrl(addr, 0x00, 9, 1, 0, NULL, NULL, 0, &got) != 0) {
        serial_write("usb: SET_CONFIGURATION failed\n");
        return -1;
    }
    /* HID class SET_IDLE(0) is optional: ignore a failure. */
    (void)uhci_ctrl(addr, 0x21, 0x0A, 0, (uint16_t)ifnum, NULL, NULL, 0, &got);

    /* HID report descriptor. */
    uint8_t rdesc[128];
    int rlen = report_len > (int)sizeof rdesc ? (int)sizeof rdesc : report_len;
    for (int i = 0; i < rlen; i++)
        rdesc[i] = 0;
    uint16_t rgot = 0;
    if (uhci_ctrl(addr, 0x81, 6, 0x2200, (uint16_t)ifnum, NULL, rdesc,
                  (uint16_t)rlen, &rgot) != 0 || rgot == 0) {
        serial_write("usb: report descriptor failed\n");
        return -1;
    }
    struct hid_layout lay;
    for (int i = 0; i < 16; i++) {
        lay.btn_bit[i] = 0;
    }
    for (int i = 0; i < 8; i++) {
        lay.ax_usage[i] = 0; lay.ax_bit[i] = 0;
        lay.ax_size[i] = 0; lay.ax_sign[i] = 0;
    }
    lay.npov = 0; lay.pov_bit = 0; lay.pov_size = 0;
    hid_parse(rdesc, (int)rgot, &lay);

    unsigned slot = MAX_HID;
    for (unsigned i = 0; i < MAX_HID; i++) {
        if (!hid[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == MAX_HID) {
        serial_write("usb: no free HID slot\n");
        return -1;
    }
    uint64_t frame = pmm_alloc_frame();
    if (frame == 0) {
        serial_write("usb: out of frames\n");
        return -1;
    }
    for (unsigned i = 0; i < 4096; i++)
        kv(frame)[i] = 0;
    struct hid_dev *h = &hid[slot];
    for (unsigned i = 0; i < sizeof *h; i++)
        ((uint8_t *)h)[i] = 0;
    h->used = 1;
    h->addr = addr;
    h->ep_in = (uint8_t)ep_in;
    h->maxpkt = (uint16_t)mps;
    h->vid = vid;
    h->pid = pid;
    h->kind = lay.kind;
    h->nbtn = lay.nbtn;
    h->naxes = lay.naxes;
    for (int i = 0; i < 16; i++)
        h->btn_bit[i] = lay.btn_bit[i];
    for (int i = 0; i < 8; i++) {
        h->ax_usage[i] = lay.ax_usage[i];
        h->ax_bit[i] = lay.ax_bit[i];
        h->ax_size[i] = lay.ax_size[i];
        h->ax_sign[i] = lay.ax_sign[i];
    }
    h->npov = lay.npov;
    h->pov_bit = lay.pov_bit;
    h->pov_size = lay.pov_size;
    h->pov = -1;
    h->report_len = (lay.report_bits + 7) / 8;
    if (h->report_len <= 0 || h->report_len > 64)
        h->report_len = 8;
    h->qh_phys = frame + 0x00;
    h->td_phys = frame + 0x10;
    h->buf_phys = frame + 0x20;
    h->axes[0] = 128; h->axes[1] = 128; h->axes[2] = 128;
    h->axes[3] = 128; h->axes[4] = 128; h->axes[5] = 128;
    /* Interrupt IN TD: 8-byte report (or report_len) per transfer. */
    volatile uint8_t *td = kv(h->td_phys);
    wr32(td, 0x00, LINK_TERM);
    wr32(td, 0x04, TD_ACTIVE | TD_ERRCNT);
    wr32(td, 0x08, PID_IN | ((uint32_t)addr << 8) |
                   ((uint32_t)h->ep_in << 15) |
                   (((uint32_t)h->maxpkt - 1u) << 21));
    wr32(td, 0x0C, (uint32_t)h->buf_phys);
    volatile uint8_t *qh = kv(h->qh_phys);
    wr32(qh, 0x00, LINK_TERM);
    wr32(qh, 0x04, (uint32_t)h->td_phys);
    qh_phys[qh_count++] = h->qh_phys;
    barrier();
    rebuild_schedule();

    char name[32];
    name[0] = '\0';
    if (i_prod != 0)
        (void)usb_str_desc(addr, i_prod, name, (int)sizeof name);
    serial_write("usb: HID ");
    serial_write(h->kind == USBHID_GAMEPAD ? "gamepad" : h->kind == 2 ? "mouse" :
                 h->kind == 1 ? "keyboard" : "other");
    serial_write(" ep_in=0x");
    serial_hex32(h->ep_in);
    serial_write(" mps=");
    serial_dec32(h->maxpkt);
    serial_write(" report=");
    serial_dec32((uint32_t)h->report_len);
    serial_write(" bytes=");
    serial_dec32((uint32_t)rgot);
    serial_write(" buttons=");
    serial_dec32((uint32_t)h->nbtn);
    serial_write(" axes=");
    serial_dec32((uint32_t)h->naxes);
    serial_write(" interval=");
    serial_dec32((uint32_t)interval);
    serial_write(" product='");
    serial_write(name);
    serial_write("' povs=");
    serial_dec32((uint32_t)(h->npov ? 1 : 0));
    serial_write("\n");
    (void)i_man;
    return 0;
}

/* Unplug: free the hid slot of USB address `addr` and unlink its interrupt
 * queue head from the schedule. */
static void usb_remove_device(uint8_t addr)
{
    if (usbmsc_detach(addr))
        return;
    for (unsigned i = 0; i < MAX_HID; i++) {
        struct hid_dev *h = &hid[i];
        if (!h->used || h->addr != addr)
            continue;
        for (unsigned q = 1; q < qh_count; q++) {
            if (qh_phys[q] != h->qh_phys)
                continue;
            for (unsigned k = q + 1; k < qh_count; k++)
                qh_phys[k - 1] = qh_phys[k];
            qh_count--;
            break;
        }
        for (unsigned k = 0; k < sizeof *h; k++)
            ((uint8_t *)h)[k] = 0;
        rebuild_schedule();
        return;
    }
}

/* Poll the root ports for attach/detach transitions. Called from
 * usbhid_poll() (DirectInput Poll/GetDeviceState) so a game notices a pad
 * unplugged and plugged back while it runs. */
static void usb_poll_ports(void)
{
    for (unsigned p = 0; p < (unsigned)usb_ports && p < 4; p++) {
        uint16_t psc = (uint16_t)(UHCI_PORTSC1 + p * 2);
        uint16_t st = ur16(psc);
        int ccs = (st & PORT_CCS) != 0;
        if (port_addr[p] != 0) {
            if (ccs)
                continue;
            uint8_t addr = port_addr[p];
            serial_write("usb: disconnect port ");
            serial_dec32(p + 1);
            serial_write(" addr=");
            serial_dec32(addr);
            serial_write("\n");
            usb_remove_device(addr);
            port_addr[p] = 0;
            port_ccs_last[p] = 0;
            port_tried[p] = 0;
            uw16(psc, PORT_CSC);
            continue;
        }
        if (!ccs) {
            port_ccs_last[p] = 0;
            port_tried[p] = 0;
            continue;
        }
        if (port_ccs_last[p] || port_tried[p])
            continue;
        port_ccs_last[p] = 1;
        uint8_t addr = (uint8_t)(1 + p);
        if (usb_enumerate_port(p, addr) == 0)
            port_addr[p] = addr;
        else
            port_tried[p] = 1;
    }
}

int usbhid_init(void)
{
    if (usb_ready)
        return 1;
    uint8_t bdf[3];
    if (!pci_find(0x8086, 0x7020, bdf)) {
        serial_write("usb: no UHCI controller (8086:7020)\n");
        return 0;
    }
    /* I/O space + bus master. */
    uint16_t cmd = pci_cfg_read16(bdf[0], bdf[1], bdf[2], 0x04);
    cmd |= 0x0001u | 0x0004u;
    pci_cfg_write16(bdf[0], bdf[1], bdf[2], 0x04, cmd);
    uint64_t io = pci_bar(bdf[0], bdf[1], bdf[2], 4);
    if (io == 0) {
        serial_write("usb: UHCI BAR4 missing\n");
        return 0;
    }
    io_base = (uint16_t)(io & 0xFFFCu);
    fl_phys = pmm_alloc_frame();
    ctrl_phys = pmm_alloc_frame();
    bulk_desc_phys = pmm_alloc_frame();
    bulk_buf_phys = pmm_alloc_frame();
    if (fl_phys == 0 || ctrl_phys == 0 || bulk_desc_phys == 0 ||
        bulk_buf_phys == 0) {
        serial_write("usb: out of frames for UHCI\n");
        return 0;
    }
    for (unsigned i = 0; i < 4096; i++) {
        kv(fl_phys)[i] = 0;
        kv(ctrl_phys)[i] = 0;
        kv(bulk_desc_phys)[i] = 0;
        kv(bulk_buf_phys)[i] = 0;
    }
    bulk_qh_phys = bulk_desc_phys;
    qh_phys[0] = ctrl_phys + 0x00;
    qh_count = 1;
    for (unsigned i = 0; i < MAX_HID; i++)
        hid[i].used = 0;
    rebuild_schedule();

    /* Controller reset and start. */
    uw16(UHCI_USBCMD, 0);
    delay_ms(5);
    uw16(UHCI_USBCMD, UHCI_CMD_HCRESET);
    delay_ms(10);
    uw16(UHCI_USBCMD, 0);
    for (int i = 0; i < 4; i++)
        uw16((uint16_t)(UHCI_USBSTS + 2 * i), 0);
    uw32(UHCI_FLBASE, (uint32_t)fl_phys);
    uw16(UHCI_SOFMOD, 64);
    uw16(UHCI_USBINTR, 0);
    uw16(UHCI_USBCMD, UHCI_CMD_RS);
    delay_ms(5);
    uint16_t sts = ur16(UHCI_USBSTS);
    if (sts & UHCI_STS_HCHALTED) {
        serial_write("usb: UHCI did not start\n");
        return 0;
    }
    serial_write("usb: uhci 8086:7020 io=0x");
    serial_hex32(io_base);
    serial_write(" fl=0x");
    serial_hex32((uint32_t)fl_phys);
    serial_write("\n");
    usb_ports = 2;
    for (unsigned p = 0; p < 4; p++) {
        port_addr[p] = 0;
        port_ccs_last[p] = 0;
        port_tried[p] = 0;
    }
    usb_poll_ports();
    usb_ready = 1;
    serial_write("usb: ready gamepads=");
    serial_dec32((uint32_t)usbhid_gamepad_count());
    serial_write("\n");
    return 1;
}

void usbhid_poll(void)
{
    if (!usb_ready)
        return;
    usb_poll_ports();
    for (unsigned i = 0; i < MAX_HID; i++) {
        struct hid_dev *h = &hid[i];
        if (!h->used)
            continue;
        volatile uint8_t *td = kv(h->td_phys);
        volatile uint8_t *qh = kv(h->qh_phys);
        uint32_t ctrl = rd32(td, 0x04);
        if (ctrl & TD_ACTIVE) {
            /* QEMU clears the QH element link when it completes a TD; if
             * the guest re-armed the TD in the same window the QH can be
             * left empty with the TD still active, so re-link it. */
            if (rd32(qh, 0x04) != (uint32_t)h->td_phys)
                wr32(qh, 0x04, (uint32_t)h->td_phys);
            continue;
        }
        /* Completed (or failed): take the report. */
        if (!(ctrl & TD_ERRS)) {
            uint16_t len = (uint16_t)(((ctrl & 0x7FFu) + 1u) & 0x7FFu);
            if (len > 64)
                len = 64;
            volatile uint8_t *buf = kv(h->buf_phys);
            for (uint16_t k = 0; k < len; k++)
                h->last[k] = buf[k];
            if (len == 0)
                h->last[0] = 0;
            h->have_report = 1;
            h->seq++;
            if (h->kind == USBHID_GAMEPAD)
                hid_apply_report(h);
        } else {
            serial_write("usb: gamepad interrupt error ctrl=0x");
            serial_hex32(ctrl);
            serial_write("\n");
        }
        /* Re-arm the interrupt IN TD on the same QH. */
        wr32(td, 0x00, LINK_TERM);
        wr32(td, 0x04, TD_ACTIVE | TD_ERRCNT);
        wr32(td, 0x08, PID_IN | ((uint32_t)h->addr << 8) |
                       ((uint32_t)h->ep_in << 15) |
                       (((uint32_t)h->maxpkt - 1u) << 21));
        wr32(td, 0x0C, (uint32_t)h->buf_phys);
        wr32(qh, 0x04, (uint32_t)h->td_phys);
        barrier();
    }
}

int usbhid_gamepad_count(void)
{
    usbhid_poll();
    int n = 0;
    for (unsigned i = 0; i < MAX_HID; i++)
        if (hid[i].used && hid[i].kind == USBHID_GAMEPAD)
            n++;
    return n;
}

int usbhid_device_info(int idx, uint16_t *vid, uint16_t *pid, int *kind,
                       int *nbtn, int *naxes)
{
    usbhid_poll();
    int n = 0;
    for (unsigned i = 0; i < MAX_HID; i++) {
        if (!hid[i].used)
            continue;
        if (n++ != idx)
            continue;
        if (vid) *vid = hid[i].vid;
        if (pid) *pid = hid[i].pid;
        if (kind) *kind = hid[i].kind;
        if (nbtn) *nbtn = hid[i].nbtn;
        if (naxes) *naxes = hid[i].naxes;
        return 0;
    }
    return -1;
}

int usbhid_gamepad_pov(int idx, int *pov)
{
    usbhid_poll();
    int n = 0;
    for (unsigned i = 0; i < MAX_HID; i++) {
        if (!hid[i].used || hid[i].kind != USBHID_GAMEPAD)
            continue;
        if (n++ != idx)
            continue;
        if (pov) *pov = hid[i].pov;
        return 0;
    }
    return -1;
}

int usbhid_gamepad_state(int idx, int axes[6], uint32_t *buttons)
{
    usbhid_poll();
    int n = 0;
    for (unsigned i = 0; i < MAX_HID; i++) {
        if (!hid[i].used || hid[i].kind != USBHID_GAMEPAD)
            continue;
        if (n++ != idx)
            continue;
        for (int a = 0; a < 6; a++)
            axes[a] = hid[i].axes[a];
        if (buttons) *buttons = hid[i].buttons;
        return 0;
    }
    return -1;
}
