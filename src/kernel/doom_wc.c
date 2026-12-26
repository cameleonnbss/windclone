/* WindClone — DOOM: platform glue for doomgeneric (vendor/doom, GPL-2.0).
 *
 * The engine is pulled by the desktop: doom_frame() runs one game tick per
 * desktop frame (doomgeneric_Tick: tics + display), the window draw calls
 * doom_draw() and the keyboard is sampled from the kernel scancodes here.
 * The Freedoom IWAD ships in the initrd as /games/freedoom1.wad and is read
 * through the small stdio backend in doom_libc.c.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "../vendor/doom/doomgeneric.h"
#include "../vendor/doom/doomkeys.h"
#include "gfx.h"
#include "keyboard.h"
#include "serial.h"
#include "timer.h"

extern void *doom_jmp_buf[8];
extern int doom_jmp_armed;

static int doom_running;
static int doom_want_quit;

void doomgeneric_Create(int argc, char **argv);
void doomgeneric_Tick(void);

/* ---- key queue ---------------------------------------------------------- */
#define KEYQ_N 32
static struct { unsigned char pressed, key; } keyq[KEYQ_N];
static int keyq_head, keyq_tail;

static void key_push(int pressed, unsigned char key)
{
    int next = (keyq_head + 1) % KEYQ_N;
    if (next == keyq_tail) return;
    keyq[keyq_head].pressed = (unsigned char)pressed;
    keyq[keyq_head].key = key;
    keyq_head = next;
}

/* E0-prefixed scancode (arrows, keypad Enter, right Ctrl) -> DOOM key */
static unsigned char scan_to_doom_ext(int base)
{
    switch (base) {
    case 0x1c: return KEY_ENTER;             /* keypad Enter */
    case 0x1d: return KEY_FIRE;              /* right Ctrl */
    case 0x35: return '/';
    case 0x38: return KEY_LALT;
    case 0x47: return KEY_HOME;
    case 0x48: return KEY_UPARROW;
    case 0x49: return KEY_PGUP;
    case 0x4b: return KEY_LEFTARROW;
    case 0x4d: return KEY_RIGHTARROW;
    case 0x4f: return KEY_END;
    case 0x50: return KEY_DOWNARROW;
    case 0x51: return KEY_PGDN;
    case 0x53: return KEY_DEL;
    default: return 0;
    }
}

/* scancode (set 1) -> DOOM key, 0 = not forwarded */
static unsigned char scan_to_doom(int sc)
{
    switch (sc) {
    case 0x01: return KEY_ESCAPE;
    case 0x02: return '1'; case 0x03: return '2'; case 0x04: return '3';
    case 0x05: return '4'; case 0x06: return '5'; case 0x07: return '6';
    case 0x08: return '7'; case 0x09: return '8'; case 0x0a: return '9';
    case 0x0b: return '0'; case 0x0c: return '-'; case 0x0d: return '=';
    case 0x0e: return KEY_BACKSPACE;
    case 0x0f: return KEY_TAB;
    case 0x10: return 'q'; case 0x11: return 'w'; case 0x12: return 'e';
    case 0x13: return 'r'; case 0x14: return 't'; case 0x15: return 'y';
    case 0x16: return 'u'; case 0x17: return 'i'; case 0x18: return 'o';
    case 0x19: return 'p';
    case 0x1c: return KEY_ENTER;
    case 0x1d: return KEY_FIRE;              /* Ctrl: fire / confirm */
    case 0x1e: return 'a'; case 0x1f: return 's'; case 0x20: return 'd';
    case 0x21: return 'f'; case 0x22: return 'g'; case 0x23: return 'h';
    case 0x24: return 'j'; case 0x25: return 'k'; case 0x26: return 'l';
    case 0x27: return ';'; case 0x28: return '\'';
    case 0x2a: return KEY_RSHIFT;            /* Shift: run */
    case 0x2b: return '\\';
    case 0x2c: return 'z'; case 0x2d: return 'x'; case 0x2e: return 'c';
    case 0x2f: return 'v'; case 0x30: return 'b'; case 0x31: return 'n';
    case 0x32: return 'm'; case 0x33: return ','; case 0x34: return '.';
    case 0x35: return '/';
    case 0x36: return KEY_RSHIFT;
    case 0x38: return KEY_LALT;
    case 0x39: return KEY_USE;               /* Space: open doors / use */
    case 0x3b: return KEY_F1; case 0x3c: return KEY_F2; case 0x3d: return KEY_F3;
    case 0x3e: return KEY_F4; case 0x3f: return KEY_F5; case 0x40: return KEY_F6;
    case 0x41: return KEY_F7; case 0x42: return KEY_F8; case 0x43: return KEY_F9;
    case 0x44: return KEY_F10; case 0x57: return KEY_F11; case 0x58: return KEY_F12;
    case 0x47: return KEY_HOME;
    case 0x48: return KEY_UPARROW;
    case 0x49: return KEY_PGUP;
    case 0x4b: return KEY_LEFTARROW;
    case 0x4d: return KEY_RIGHTARROW;
    case 0x4f: return KEY_END;
    case 0x50: return KEY_DOWNARROW;
    case 0x51: return KEY_PGDN;
    case 0x1a: return '['; case 0x1b: return ']';
    default: return 0;
    }
}

void doom_poll_keys(void)
{
    /* Every make/break the 8042 sent since the last frame: the desktop polls
     * at ~17 fps and a 10 ms tap would be lost by sampling key_down alone. */
    int ev;
    while ((ev = keyboard_take_raw()) >= 0) {
        int sc = ev & 0xFF;
        int down = (ev >> 8) & 1;
        unsigned char k = (sc & 0x80) ? scan_to_doom_ext(sc & 0x7F)
                                      : scan_to_doom(sc);
        if (k) key_push(down, k);
    }
}

/* ---- doomgeneric platform hooks ----------------------------------------- */
void DG_Init(void) { }

static unsigned doom_frames;
static int doom_last_state = -1;
static int doom_last_level = -1;
extern int gamestate;                    /* gamestate_t: 0 = GS_LEVEL */
extern int gameepisode, gamemap;

void DG_DrawFrame(void)
{
    /* DG_ScreenBuffer already holds the 640x400 frame; the desktop blits it */
    doom_frames++;
    if (doom_frames % 60 == 0) {
        serial_write("doom: frames ");
        serial_write_dec(doom_frames);
        serial_write("\n");
    }
    if (gamestate != doom_last_state) {
        doom_last_state = gamestate;
        serial_write("doom: state ");
        serial_write_dec((uint64_t)gamestate);
        serial_write("\n");
    }
    if (gamestate == 0) {
        int lv = gameepisode * 10 + gamemap;
        if (lv != doom_last_level) {
            doom_last_level = lv;
            serial_write("doom: level ");
            serial_write_dec((uint64_t)gameepisode);
            serial_write(" ");
            serial_write_dec((uint64_t)gamemap);
            serial_write("\n");
        }
    }
}

/* The PIT runs at 100 Hz (10 ms): halt until the next tick, no busy spin. */
void DG_SleepMs(uint32_t ms)
{
    uint32_t t0 = DG_GetTicksMs();
    if (ms == 0) return;
    while (DG_GetTicksMs() - t0 < ms)
        __asm__ volatile("hlt");
}

uint32_t DG_GetTicksMs(void)
{
    return (uint32_t)timer_ticks() * 10;
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (keyq_tail == keyq_head) return 0;
    *pressed = keyq[keyq_tail].pressed;
    *key = keyq[keyq_tail].key;
    if (*pressed) {
        serial_write("doom: key ");
        serial_write_dec((uint64_t)*key);
        serial_write("\n");
    }
    keyq_tail = (keyq_tail + 1) % KEYQ_N;
    return 1;
}

void DG_SetWindowTitle(const char *title) { (void)title; }

/* ---- public surface used by desktop.c ----------------------------------- */
static void doom_log(const char *msg)
{
    serial_write("doom: ");
    serial_write(msg);
    serial_write("\n");
}

void doom_open(void)
{
    if (doom_running) return;
    doom_want_quit = 0;
    keyq_head = keyq_tail = 0;
    while (keyboard_take_raw() >= 0) { }   /* drop keys typed before DOOM */
    doom_frames = 0;
    doom_last_state = -1;
    doom_last_level = -1;
    static char a0[] = "doom", a1[] = "-iwad", a2[] = "freedoom1.wad";
    static char *argv[] = { a0, a1, a2, 0 };
    serial_write("doom: opened\n");
    doom_jmp_armed = 1;
    if (__builtin_setjmp(doom_jmp_buf) == 0) {
        doomgeneric_Create(3, argv);
        doom_running = 1;
        doom_log("started (doomgeneric, Freedoom phase 1)");
    } else {
        /* exit() during startup: the engine could not load its IWAD */
        doom_log("startup failed");
        doom_running = 0;
        doom_want_quit = 1;
    }
}

int doom_active(void) { return doom_running; }

int doom_take_quit(void)
{
    int q = doom_want_quit;
    doom_want_quit = 0;
    return q;
}

void doom_close(void)
{
    if (!doom_running) return;
    doom_running = 0;
    doom_log("closed");
}

/* One game tick per desktop frame. exit() (I_Quit / I_Error) jumps back
 * here and asks the desktop to close the window. */
int doom_frame(void)
{
    if (!doom_running) return 0;
    doom_poll_keys();
    doom_jmp_armed = 1;
    if (__builtin_setjmp(doom_jmp_buf) == 0) {
        doomgeneric_Tick();
    } else {
        doom_want_quit = 1;
    }
    return 1;
}

void doom_draw(int x, int y, int w, int h)
{
    if (!doom_running || !DG_ScreenBuffer) return;
    gfx_blit_surface_scaled(DG_ScreenBuffer, DOOMGENERIC_RESX, DOOMGENERIC_RESY, x, y, w, h);
}
