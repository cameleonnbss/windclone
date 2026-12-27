/* WindClone — PS/2 mouse implementation.
 *
 * Same 8042 controller as the keyboard, second channel. The bring-up order
 * matters and is the whole trick:
 *
 *   0xA8        enable the aux (mouse) port in the controller
 *   0x20/0x60   read-modify-write the config byte: aux IRQ on, aux clock on
 *   0xD4 0xF6   set the device to defaults (100 Hz, 3-byte packets)
 *   0xD4 0xF4   enable data reporting
 *   pic_unmask(2) + pic_unmask(12)   cascade, then the mouse line
 *
 * Forget the cascade and IRQ12 never arrives, even though the mouse is
 * happily sending packets into the controller's output buffer.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "mouse.h"
#include "idt.h"
#include "io.h"
#include "serial.h"
#include "gfx.h"

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64

#define STATUS_INPUT_FULL  0x02   /* don't write yet */
#define STATUS_OUTPUT_FULL 0x01   /* a byte is waiting to be read */

static int      cursor_x;
static int      cursor_y;
static int      left_down;
static int      right_down;
static int      middle_down;
static volatile int dirty;
/* A press that happened since the last frame. The desktop used to infer a
 * click from "left is down now and was not last frame", which is correct only
 * while a frame is guaranteed between the press and the release. With motion
 * frames in the mix a short QEMU click can be delivered entirely between two
 * composites, and then the button is already up by the time anyone looks: the
 * click is real, the edge is gone. Latching it here, in the IRQ that saw it,
 * makes the click survive however long the frame takes. */
/* Count of left presses not yet consumed by the desktop. Two presses can
 * arrive between two frames (a fast double-click, or a loaded vCPU); a
 * single flag would merge them into one click, so keep the edges queued. */
static volatile int press_pending;
/* The right button gets the same latch, for the same reason: a context menu
 * that opened only if a frame happened to sample the button down would lose a
 * quick right-click. */
static volatile int right_press_pending;
static volatile int middle_press_pending;

static uint8_t  packet[4];
static int      packet_len;
static int      initialised;
static int      wheel_mode;
static int      wheel_delta;
/* Relative motion for a captured game (v0.1.590): every packet adds its raw
 * signed dx/dy before the screen clamp, so recentring the pointer cannot lose
 * a slow turn. Screen y is down-positive; PS/2 y is up-positive. */
static volatile int rel_dx, rel_dy;
static int      captured;

/* A byte the firmware (or the keyboard) left in the output buffer looks
 * exactly like the answer to our next command, so drain before asking. */
static void ps2_flush_input(void)
{
    for (int i = 0; i < 64; i++) {
        if ((inb(PS2_STATUS) & STATUS_OUTPUT_FULL) == 0)
            return;
        (void)inb(PS2_DATA);
    }
}

static void wait_input_clear(void)
{
    for (int i = 0; i < 1000000; i++)
        if ((inb(PS2_STATUS) & STATUS_INPUT_FULL) == 0)
            return;
}

static int wait_output_full(void)
{
    for (int i = 0; i < 1000000; i++)
        if (inb(PS2_STATUS) & STATUS_OUTPUT_FULL)
            return 0;
    return -1;
}

static void aux_write(uint8_t byte)
{
    wait_input_clear();
    outb(PS2_CMD, 0xD4);        /* "the next data byte is for the aux port" */
    wait_input_clear();
    outb(PS2_DATA, byte);
}

static int aux_read_byte(void)
{
    if (wait_output_full() == 0)
        return inb(PS2_DATA);
    return -1;
}

static void aux_read_ack(void)
{
    (void)aux_read_byte();      /* 0xFA, or the 0xAA self-test on some hosts */
}

static void aux_write_arg(uint8_t cmd, uint8_t arg)
{
    aux_write(cmd);
    aux_read_ack();
    aux_write(arg);
    aux_read_ack();
}

int mouse_init(void)
{
    cursor_x = gfx_ready() ? gfx_width() / 2 : 0;
    cursor_y = gfx_ready() ? gfx_height() / 2 : 0;
    packet_len = 0;

    /* The whole handshake runs with interrupts off. A command answer is
     * just a byte in port 0x60: if IRQ1 fires mid-sequence, the keyboard
     * handler reads it and our wait for "the config byte" hangs until it
     * times out — which is exactly how this failed the first time. */
    __asm__ volatile("cli");

    ps2_flush_input();
    wait_input_clear();
    outb(PS2_CMD, 0xA8);        /* enable aux port */

    /* Read the live config byte and only add what we need: the same rule
     * the keyboard driver follows, for the same reason (bit layouts differ
     * between the QEMU model and real 8042s). */
    ps2_flush_input();
    wait_input_clear();
    outb(PS2_CMD, 0x20);
    if (wait_output_full() != 0) {
        serial_write("mouse: controller did not answer 0x20 (status ");
        serial_write_hex(inb(PS2_STATUS));
        serial_write(")\n");
        __asm__ volatile("sti");
        return -1;
    }
    uint8_t config = inb(PS2_DATA);
    config |= 0x02;             /* aux interrupt enabled */
    config &= (uint8_t)~0x20;   /* aux clock enabled    */

    wait_input_clear();
    outb(PS2_CMD, 0x60);
    wait_input_clear();
    outb(PS2_DATA, config);

    aux_write(0xF6);            /* set defaults: 100 Hz, 3-byte packets */
    aux_read_ack();

    /* IntelliMouse probe: the 200/100/80 sample-rate magic switches a wheel
     * mouse to 4-byte packets and makes GET ID answer 3 (or 4). Without the
     * probe a PS/2 wheel is invisible: QEMU still emits button 4/5 events but
     * the guest only sees a plain 3-byte mouse and no scroll is possible. */
    aux_write_arg(0xF3, 200);
    aux_write_arg(0xF3, 100);
    aux_write_arg(0xF3, 80);
    aux_write(0xF2);
    int id = aux_read_byte();
    if (id == 0xFA)
        id = aux_read_byte();
    if (id == 3 || id == 4) {
        wheel_mode = 1;
        aux_write_arg(0xF3, 100);
        serial_write("mouse: IntelliMouse wheel live (4-byte packets)\n");
    } else {
        wheel_mode = 0;
        aux_write(0xF6);
        aux_read_ack();
        serial_write("mouse: 3-byte packets (no wheel reported)\n");
    }
    aux_write(0xF4);            /* enable data reporting */
    aux_read_ack();

    pic_unmask(2);              /* cascade: slave IRQs never arrive without it */
    pic_unmask(12);             /* the mouse's own line */

    initialised = 1;
    serial_write("mouse: 8042 aux channel live (irq12 armed)\n");

    __asm__ volatile("sti");
    return 0;
}

void mouse_irq(void)
{
    if (!initialised)
        return;

    uint8_t status = inb(PS2_STATUS);
    if ((status & STATUS_OUTPUT_FULL) == 0)
        return;
    /* Bit 5 set means the byte in the buffer belongs to the aux channel.
     * A keyboard byte that slipped in here would desynchronise every
     * packet from then on, so it is dropped, not guessed at. */
    if ((status & 0x20) == 0)
        return;

    uint8_t byte = inb(PS2_DATA);
    packet[packet_len++] = byte;
    if (packet_len < (wheel_mode ? 4 : 3))
        return;
    packet_len = 0;

    uint8_t flags = packet[0];

    /* The first byte of a packet always has bit 3 set; if it does not, we
     * are mid-stream and must resynchronise on the next one. */
    if ((flags & 0x08) == 0)
        return;

    if (wheel_mode) {
        int w = packet[3] & 0x0F;      /* 4-bit signed wheel delta */
        if (w & 0x08) w -= 16;
        wheel_delta += w;
    }

    int dx = (int)packet[1];
    int dy = (int)packet[2];

    /* Sign bits live in the flags byte, not in the data bytes. */
    if (flags & 0x10)
        dx |= ~0xFF;
    if (flags & 0x20)
        dy |= ~0xFF;

    /* Overflow means the delta is a lie, not a huge jump. */
    if (flags & 0x40) dx = 0;
    if (flags & 0x80) dy = 0;

    rel_dx += dx;
    rel_dy -= dy;

    cursor_x += dx;
    cursor_y -= dy;             /* PS/2 y is up-positive */

    if (gfx_ready()) {
        if (cursor_x < 0) cursor_x = 0;
        if (cursor_y < 0) cursor_y = 0;
        if (cursor_x >= gfx_width())  cursor_x = gfx_width() - 1;
        if (cursor_y >= gfx_height()) cursor_y = gfx_height() - 1;
    }

    int was_down = left_down;
    left_down = flags & 0x01;
    if (left_down && !was_down)
        press_pending++;
    int was_mid = middle_down;
    middle_down = (flags & 0x04) != 0;
    if (middle_down && !was_mid) {
        middle_press_pending = 1;
        serial_write("mouse: middle button down\n");
    }
    int was_right = right_down;
    right_down = (flags & 0x02) != 0;
    if (right_down && !was_right) {
        right_press_pending = 1;
        /* One line per right press: the desktop's context menu is the only
         * consumer, and a test that never sees the menu has to be able to tell
         * "the button packet never arrived" from "the menu refused the click". */
        serial_write("mouse: right button down\n");
    }
    dirty = 1;

    static int announced;
    if (!announced) {
        announced = 1;
        serial_write("mouse: first packet decoded (dx/dy sign bits ok)\n");
    }
}

int mouse_take_dirty(void)
{
    if (!dirty)
        return 0;
    dirty = 0;
    return 1;
}

/* Consume a press edge seen by the IRQ, even if the button came back up before
 * the next frame. See press_pending above for why sampling cannot do this. */
int mouse_take_press(void)
{
    /* The IRQ may increment between the test and the decrement: mask it for
     * these two instructions, then restore the caller's interrupt state. */
    unsigned long flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags));
    __asm__ volatile("cli" ::: "memory");
    int got = press_pending > 0;
    if (got)
        press_pending--;
    if (flags & 0x200)
        __asm__ volatile("sti" ::: "memory");
    return got;
}

int mouse_take_right_press(void)
{
    if (!right_press_pending)
        return 0;
    right_press_pending = 0;
    return 1;
}

int mouse_take_middle_press(void)
{
    if (!middle_press_pending)
        return 0;
    middle_press_pending = 0;
    return 1;
}

int mouse_take_wheel(void)
{
    int d = wheel_delta;
    wheel_delta = 0;
    return d;
}

int mouse_x(void) { return cursor_x; }
int mouse_y(void) { return cursor_y; }

int mouse_take_delta(int *dx, int *dy)
{
    unsigned long flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags));
    __asm__ volatile("cli" ::: "memory");
    int x = rel_dx, y = rel_dy;
    rel_dx = 0;
    rel_dy = 0;
    if (flags & 0x200)
        __asm__ volatile("sti" ::: "memory");
    if (dx) *dx = x;
    if (dy) *dy = y;
    return (x != 0 || y != 0) ? 1 : 0;
}

void mouse_capture(int on)
{
    if (on) {
        rel_dx = 0;
        rel_dy = 0;
    }
    if (captured != on) {
        captured = on ? 1 : 0;
        serial_write(captured ? "mouse: relative capture on\n"
                              : "mouse: relative capture off\n");
    }
}

int mouse_captured(void) { return captured; }

void mouse_warp(int x, int y)
{
    int w = gfx_ready() ? gfx_width() : 0;
    int h = gfx_ready() ? gfx_height() : 0;
    if (w > 0 && x >= w) x = w - 1;
    if (h > 0 && y >= h) y = h - 1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    cursor_x = x;
    cursor_y = y;
}
int mouse_left(void) { return left_down; }
int mouse_right(void) { return right_down; }
int mouse_middle(void) { return middle_down; }

/* --- en-tete de module .wcm ------------------------------------------- */
#include "module.h"

static int mouse_module_init(void)
{
    serial_write("mouse: module ps2mouse init ok\n");
    return 0;
}

static const struct wcm_meta wcm_meta __attribute__((used, aligned(8),
                                                      section(".wcm_meta"))) = {
    .magic = WCM_MAGIC,
    .abi = 1,
    .version = 1,
    .name = "ps2mouse",
    .license = "MIT",
    .init = mouse_module_init,
    .exit = 0,
};
