/* WindClone — pilote virtio-rng legacy (PCI 1af4:1005).
 *
 * Modele : virtio 0.9.5 (PCI legacy, BAR0 en espace d'E/S). La file 0 recoit
 * un descriptor pointeur vers un tampon de 32 octets cote peripherique
 * (VRING_DESC_F_WRITE). Le peripherique remplit le tampon et avance l'index
 * "used" ; le pilote sonde ce compteur (pas d'interruption).
 *
 * Le vring occupe deux pages physiques contigues allouees par le buddy
 * (pmm_alloc_order(1)) : table des descriptors + anneau available dans la
 * premiere page, anneau used a l'offset 4096 (deuxieme page), tampon de
 * reponse au-dela. QEMU expose une taille de file de 8 entrees ; au-dela de
 * 200 le used ring ne tiendrait plus dans la premiere page et init echoue
 * proprement.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "virtio_rng.h"
#include "pci.h"
#include "pmm.h"
#include "io.h"
#include "string.h"
#include "serial.h"
#include "log.h"

#define VRNG_VENDOR     0x1af4u
#define VRNG_LEGACY_ID  0x1005u

/* Registres PCI legacy virtio (offset depuis la base d'E/S BAR0). */
#define VREG_HOST_FEAT  0x00    /* u32 */
#define VREG_GUEST_FEAT 0x04    /* u32 */
#define VREG_QUEUE_PFN  0x08    /* u32 */
#define VREG_QUEUE_NUM  0x0c    /* u16, taille de la file selectionnee */
#define VREG_QUEUE_SEL  0x0e    /* u16 */
#define VREG_QUEUE_NOTIFY 0x10  /* u16 */
#define VREG_STATUS     0x12    /* u8  */
#define VREG_ISR        0x13    /* u8  */

#define VRNG_BUF_LEN    32
#define VRNG_MAX_Q      200     /* tient dans une page avec used a +4096 */

struct vring_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} __attribute__((packed));

struct vring_used_elem {
    uint32_t id;
    uint32_t len;
} __attribute__((packed));

static int      vrng_ready;
static uint16_t io_base;
static int      qsize;
static volatile uint8_t *vring;      /* HHDM */
static uint64_t vring_phys;
static volatile struct vring_desc *desc;
static volatile uint16_t *avail_flags;
static volatile uint16_t *avail_idx;
static volatile uint16_t *avail_ring;
static volatile uint16_t *used_flags;
static volatile uint16_t *used_idx;
static volatile struct vring_used_elem *used_ring;
static uint8_t *resp_buf;
static uint64_t resp_phys;
static uint16_t last_used;

static void cache_sync(void) { __asm__ volatile("wbinvd" ::: "memory"); }

int virtio_rng_init(void)
{
    uint8_t bdf[3];

    if (vrng_ready)
        return 1;
    if (!pci_find(VRNG_VENDOR, VRNG_LEGACY_ID, bdf))
        return 0;

    pci_cfg_write16(bdf[0], bdf[1], bdf[2], 0x04,
                    (uint16_t)(pci_cfg_read16(bdf[0], bdf[1], bdf[2], 0x04) |
                               0x01 | 0x02 | 0x04));
    uint64_t bar = pci_bar(bdf[0], bdf[1], bdf[2], 0);
    if (bar == 0 || bar > 0xFFFF)
        return 0;
    io_base = (uint16_t)bar;

    uint64_t phys = pmm_alloc_order(1);
    if (phys == 0) {
        serial_write("virtio-rng: no contiguous frames for the vring\n");
        return 0;
    }
    vring_phys = phys;
    vring = (volatile uint8_t *)(uintptr_t)pmm_phys_to_virt(phys);
    memset((void *)(uintptr_t)vring, 0, 2 * 4096);

    outb(io_base + VREG_STATUS, 0);
    io_wait();
    outb(io_base + VREG_STATUS, 3);          /* ACKNOWLEDGE | DRIVER */
    outw(io_base + VREG_QUEUE_SEL, 0);
    uint16_t qs = inw(io_base + VREG_QUEUE_NUM);
    if (qs == 0 || qs > VRNG_MAX_Q) {
        serial_write("virtio-rng: unsupported queue size\n");
        outb(io_base + VREG_STATUS, 0);
        return 0;
    }
    qsize = qs;

    (void)inl(io_base + VREG_HOST_FEAT);
    outl(io_base + VREG_GUEST_FEAT, 0);      /* aucune fonctionnalite requise */

    avail_flags = (volatile uint16_t *)(vring + 16 * qsize);
    avail_idx   = (volatile uint16_t *)(vring + 16 * qsize + 2);
    avail_ring  = (volatile uint16_t *)(vring + 16 * qsize + 4);
    used_flags  = (volatile uint16_t *)(vring + 4096);
    used_idx    = (volatile uint16_t *)(vring + 4096 + 2);
    used_ring   = (volatile struct vring_used_elem *)(vring + 4096 + 4);
    resp_buf    = (uint8_t *)(uintptr_t)(vring + 4096 + 512);
    resp_phys   = vring_phys + 4096 + 512;
    desc        = (volatile struct vring_desc *)(vring);

    desc[0].addr = resp_phys;
    desc[0].len  = VRNG_BUF_LEN;
    desc[0].flags = 2;                        /* VRING_DESC_F_WRITE */
    desc[0].next = 0;
    *avail_flags = 0;
    *avail_idx = 0;
    *used_flags = 0;
    *used_idx = 0;
    last_used = 0;

    outl(io_base + VREG_QUEUE_PFN, (uint32_t)(vring_phys >> 12));
    outb(io_base + VREG_STATUS, 7);          /* ACKNOWLEDGE|DRIVER|DRIVER_OK */
    (void)inb(io_base + VREG_ISR);
    cache_sync();
    vrng_ready = 1;
    klog("virtio-rng: device 1af4:1005 ready at io 0x%04x, queue %d",
         (unsigned)io_base, qsize);
    return 1;
}

int virtio_rng_present(void) { return vrng_ready; }

static int one_request(int want)
{
    desc[0].addr = resp_phys;
    desc[0].len = (uint32_t)want;
    desc[0].flags = 2;
    desc[0].next = 0;

    uint16_t idx = *avail_idx;
    avail_ring[idx % qsize] = 0;
    cache_sync();
    *avail_idx = (uint16_t)(idx + 1);
    __sync_synchronize();
    cache_sync();
    outw(io_base + VREG_QUEUE_NOTIFY, 0);

    for (unsigned long spin = 0; spin < 5000000ul; spin++) {
        if (*used_idx != last_used)
            break;
        __asm__ volatile("pause");
    }
    if (*used_idx == last_used)
        return -1;
    cache_sync();
    uint32_t ulen = used_ring[last_used % qsize].len;
    last_used = (uint16_t)(last_used + 1);
    if (ulen > (uint32_t)want)
        ulen = (uint32_t)want;
    return (int)ulen;
}

int virtio_rng_bytes(uint8_t *out, int len)
{
    int done = 0;

    if (!vrng_ready || out == 0 || len <= 0)
        return 0;
    while (done < len) {
        int want = len - done > VRNG_BUF_LEN ? VRNG_BUF_LEN : len - done;
        int got = one_request(want);
        if (got <= 0) {
            vrng_ready = 0;
            serial_write("virtio-rng: device stopped answering\n");
            return -1;
        }
        memcpy(out + done, resp_buf, (size_t)got);
        done += got;
    }
    return done;
}
