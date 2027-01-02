/* WindClone — UHCI host controller and USB HID gamepad (v0.1.716).
 *
 * The USB stack in WindClone is deliberately small:
 *   - `src/kernel/drivers/uhci.c` drives an Intel PIIX3 UHCI controller
 *     (PCI 8086:7020, the one QEMU's pc machine exposes with
 *     `-device piix3-usb-uhci`): frame list, queue heads, transfer
 *     descriptors, port reset and polling transfers (no IRQs);
 *   - on top of it, a USB HID class driver enumerates the device with
 *     standard control requests, parses the HID report descriptor and polls
 *     the interrupt IN endpoint. The latest input report gives the six axes,
 *     twelve buttons and POV hat switch of a gamepad to the Win32 DirectInput8
 *     layer. Root ports are polled for detach/attach so an unplugged and
 *     plugged-back gamepad is re-enumerated while a game runs.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_UHCI_H
#define WINDCLONE_UHCI_H

#include <stdint.h>

#define USBHID_GAMEPAD 3

/* Probe the UHCI controller, enumerate HID devices on its root ports and
 * start interrupt polling. Safe to call at boot even without a controller or
 * without any attached device (returns 1 when a controller was found). */
int  usbhid_init(void);

/* Refresh the interrupt IN state from completed transfer descriptors. Cheap;
 * called by the DirectInput gamepad calls (and safe at any time). */
void usbhid_poll(void);

/* Number of USB HID gamepads found (kind = USBHID_GAMEPAD). */
int  usbhid_gamepad_count(void);

/* Latest state of gamepad `idx`: six axes 0..255 (X, Y, Z, Rx, Ry, Rz) and a
 * 12-bit button mask. Returns 0 on success, -1 when idx is out of range. */
int  usbhid_gamepad_state(int idx, int axes[6], uint32_t *buttons);

/* Latest POV (hat switch) of gamepad `idx`: -1 when centered, or the HID hat
 * value 0..7 (0 = N, 1 = NE, 2 = E, 3 = SE, 4 = S, 5 = SW, 6 = W, 7 = NW).
 * Returns 0 on success, -1 when idx is out of range. */
int  usbhid_gamepad_pov(int idx, int *pov);

/* Identity of the idx-th HID device (any kind): vendor/product ids and the
 * class kind parsed from its report descriptor (0 other, 1 keyboard,
 * 2 mouse, 3 gamepad). Returns 0 on success. */
int  usbhid_device_info(int idx, uint16_t *vid, uint16_t *pid, int *kind,
                        int *nbtn, int *naxes);

/* One bulk transfer on a UHCI endpoint (used by the USB mass-storage driver
 * in usbmsc.c). `len` is at most 4096 bytes and `mps` the endpoint packet
 * size (one packet per transfer descriptor). `toggle` is the initial DATA
 * toggle. Returns 0 on success and stores the byte count in *actual. */
int  uhci_bulk_xfer(uint8_t addr, uint8_t ep, uint16_t mps, int in,
                    void *buf, uint32_t len, int toggle, uint32_t *actual);

/* One control transfer on endpoint 0 (class requests for usbmsc.c). */
int  uhci_ctrl(uint8_t addr, uint8_t rtype, uint8_t req, uint16_t value,
               uint16_t index, const uint8_t *out, uint8_t *in,
               uint16_t wlen, uint16_t *actual);

#endif
