/* WindClone — facade du pilote souris charge comme module .wcm.
 *
 * Le code PS/2 vit dans src/modules/mouse.c et part dans /modules/mouse.wcm.
 * Ce fichier garde les symboles mouse_* attendus par idt.c et le bureau, et
 * les relie aux fonctions du module apres module_load(). Sans module, les
 * fonctions repondent par des valeurs neutres au lieu de planter.
 *
 * SPDX-License-Identifier: MIT
 */
#include "mouse.h"
#include "module.h"
#include "serial.h"

static struct {
    int (*init)(void);
    void (*irq)(void);
    int (*take_dirty)(void);
    int (*take_press)(void);
    int (*take_right)(void);
    int (*take_middle)(void);
    int (*take_wheel)(void);
    int (*x)(void);
    int (*y)(void);
    void (*warp)(int, int);
    int (*take_delta)(int *, int *);
    void (*capture)(int);
    int (*captured)(void);
    int (*left)(void);
    int (*right)(void);
    int (*middle)(void);
} ops;
static int bound;

static void mouse_bind(void)
{
    if (bound)
        return;
    bound = 1;
    ops.init = module_find_symbol("ps2mouse", "mouse_init");
    ops.irq = module_find_symbol("ps2mouse", "mouse_irq");
    ops.take_dirty = module_find_symbol("ps2mouse", "mouse_take_dirty");
    ops.take_press = module_find_symbol("ps2mouse", "mouse_take_press");
    ops.take_right = module_find_symbol("ps2mouse", "mouse_take_right_press");
    ops.take_middle = module_find_symbol("ps2mouse", "mouse_take_middle_press");
    ops.take_wheel = module_find_symbol("ps2mouse", "mouse_take_wheel");
    ops.x = module_find_symbol("ps2mouse", "mouse_x");
    ops.y = module_find_symbol("ps2mouse", "mouse_y");
    ops.warp = module_find_symbol("ps2mouse", "mouse_warp");
    ops.take_delta = module_find_symbol("ps2mouse", "mouse_take_delta");
    ops.capture = module_find_symbol("ps2mouse", "mouse_capture");
    ops.captured = module_find_symbol("ps2mouse", "mouse_captured");
    ops.left = module_find_symbol("ps2mouse", "mouse_left");
    ops.right = module_find_symbol("ps2mouse", "mouse_right");
    ops.middle = module_find_symbol("ps2mouse", "mouse_middle");
}

int mouse_init(void)
{
    mouse_bind();
    if (ops.init == NULL) {
        serial_write("mouse: module ps2mouse absent\n");
        return -1;
    }
    serial_write("mouse: pilote du module ps2mouse\n");
    return ops.init();
}

void mouse_irq(void) { mouse_bind(); if (ops.irq) ops.irq(); }
int mouse_take_dirty(void) { mouse_bind(); return ops.take_dirty ? ops.take_dirty() : 0; }
int mouse_take_press(void) { mouse_bind(); return ops.take_press ? ops.take_press() : 0; }
int mouse_take_right_press(void) { mouse_bind(); return ops.take_right ? ops.take_right() : 0; }
int mouse_take_middle_press(void) { mouse_bind(); return ops.take_middle ? ops.take_middle() : 0; }
int mouse_take_wheel(void) { mouse_bind(); return ops.take_wheel ? ops.take_wheel() : 0; }
int mouse_x(void) { mouse_bind(); return ops.x ? ops.x() : 0; }
int mouse_y(void) { mouse_bind(); return ops.y ? ops.y() : 0; }
void mouse_warp(int x, int y) { mouse_bind(); if (ops.warp) ops.warp(x, y); }
int mouse_take_delta(int *dx, int *dy)
{
    mouse_bind();
    if (ops.take_delta)
        return ops.take_delta(dx, dy);
    if (dx) *dx = 0;
    if (dy) *dy = 0;
    return 0;
}
void mouse_capture(int on) { mouse_bind(); if (ops.capture) ops.capture(on); }
int mouse_captured(void) { mouse_bind(); return ops.captured ? ops.captured() : 0; }
int mouse_left(void) { mouse_bind(); return ops.left ? ops.left() : 0; }
int mouse_right(void) { mouse_bind(); return ops.right ? ops.right() : 0; }
int mouse_middle(void) { mouse_bind(); return ops.middle ? ops.middle() : 0; }
