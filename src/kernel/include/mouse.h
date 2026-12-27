/* WindClone — PS/2 mouse (Phase 8 input).
 *
 * The mouse hangs off the *second* channel of the same 8042 controller the
 * keyboard uses: commands go out with a 0xD4 prefix ("next byte is for the
 * aux device"), data comes back on IRQ12, and the slave PIC line it arrives
 * on only works while the cascade (IRQ2) is unmasked. Those three details
 * are where most PS/2 mouse drivers die.
 *
 * Packets are three bytes: flags, dx, dy. dx/dy are 8 bits plus a sign bit
 * carried in the flags byte, and y points *up*, so screen coordinates need
 * y -= dy. This file only decodes and accumulates; drawing belongs to the
 * desktop.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MOUSE_H
#define WINDCLONE_MOUSE_H

int  mouse_init(void);      /* 0 = aux channel answered; arms IRQ12 */

void mouse_irq(void);       /* called from the IRQ12 dispatch */

/* Consume the "something moved/changed" flag; 1 = redraw worth doing. */
int  mouse_take_dirty(void);

/* Consume a press edge the IRQ saw. The compositor used to derive a click from
 * the live button state, which loses a click whose press and release both land
 * between two frames - possible as soon as the desktop paints on its own clock.
 * Latched here so a click is never dropped. 1 = a press happened, 0 = none. */
int  mouse_take_press(void);

/* The same latched edge for the right button, which opens a context menu.
 * Kept separate from the left edge so a right-click can never start a drag or
 * a resize, and so the desktop can tell the two gestures apart by source. */
int  mouse_take_right_press(void);

/* Latched middle-button edge, used by taskbar thumbnail click-to-close. */
int  mouse_take_middle_press(void);

/* Consume the wheel delta accumulated since the last frame (positive = up). */
int  mouse_take_wheel(void);

int  mouse_x(void);
int  mouse_y(void);

/* Move the pointer in software (clamped to the screen). Games use it to
 * recentre the cursor after reading a relative look delta. */
void mouse_warp(int x, int y);

/* Relative deltas accumulated by the IRQ since the last call (v0.1.590).
 * The desktop drains them for a captured game (DOOM) and then recentres the
 * pointer with mouse_warp(); 1 when at least one axis moved. */
int  mouse_take_delta(int *dx, int *dy);
void mouse_capture(int on); /* 1 = relative capture mode (game has the mouse) */
int  mouse_captured(void);
int  mouse_left(void);      /* left button currently down */
int  mouse_right(void);     /* right button currently down */
int  mouse_middle(void);    /* middle button currently down */

#endif
