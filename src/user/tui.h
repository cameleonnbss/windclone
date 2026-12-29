/* WindClone — keyboard input shared by the full-screen text tools (/bin/less,
 * /bin/vi).  Freestanding C on the wcabi: fd 0 is the keyboard in the
 * terminal window, and the driver already puts the VT100 sequences
 * ESC [ A/B/C/D/H/F and ESC [ 1~/3~/4~/5~/6~/7~/8~ on the wire.  A sequence
 * can be split across reads, so a small parser collects it here.
 *
 * A bare ESC (leaving insert mode, or less's cancel) must not wait for a key
 * that never comes: after ESC we poll read_nb for a few milliseconds.  On the
 * host build (tests) read_nb is not implemented, so the parser falls back to
 * the next byte of the scripted stdin stream.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TUI_H
#define WINDCLONE_TUI_H

#include "wcstr.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#define TUI_ESC    27
#define TUI_UP     0x101
#define TUI_DOWN   0x102
#define TUI_RIGHT  0x103
#define TUI_LEFT   0x104
#define TUI_HOME   0x105
#define TUI_END    0x106
#define TUI_PGUP   0x107
#define TUI_PGDN   0x108
#define TUI_DEL    0x109
#define TUI_BS     127

static int tui_pending = -1;

/* Next raw byte from the keyboard, blocking.  In the kernel the console read
 * is non-blocking first (so the scheduler can run other windows), then a
 * short sleep between polls; on the host read_nb returns -ENOSYS and the
 * blocking wc_read of the scripted stdin takes over. */
static inline int tui_raw(void)
{
    unsigned char c;

    for (;;) {
        long r = wc_read_nb(0, &c, 1);
        if (r == 1)
            return (int)c;
        if (r < 0) {
            long q = wc_read(0, &c, 1);
            return q == 1 ? (int)c : -1;
        }
        wc_sleep(3);
    }
}

/* Decode one key, expanding CSI sequences into TUI_* codes.  Returns -1 at
 * end of input (host script exhausted). */
static inline int tui_getc(void)
{
    if (tui_pending >= 0) {
        int c = tui_pending;
        tui_pending = -1;
        return c;
    }
    int c = tui_raw();
    if (c < 0)
        return -1;
    if (c != TUI_ESC)
        return c;

    /* ESC: give a split CSI a short window to arrive, then decide. */
    int nxt = -1;
    unsigned long t0 = wc_ticks();
    for (;;) {
        unsigned char b;
        long r = wc_read_nb(0, &b, 1);
        if (r == 1) {
            nxt = (int)b;
            break;
        }
        if (r < 0) {
            long q = wc_read(0, &b, 1);
            if (q == 1)
                nxt = (int)b;
            break;
        }
        if (wc_ticks() - t0 >= 6)
            break;
        wc_sleep(3);
    }
    if (nxt < 0)
        return TUI_ESC;
    if (nxt != '[') {
        tui_pending = nxt;       /* ESC followed by an ordinary key */
        return TUI_ESC;
    }
    int num = 0, has = 0, fin = -1;
    for (;;) {
        int x = tui_raw();
        if (x < 0)
            break;
        if (x >= '0' && x <= '9') {
            if (num < 1000)
                num = num * 10 + (x - '0');
            has = 1;
            continue;
        }
        if (x == ';')
            continue;            /* modifiers ignored */
        fin = x;
        break;
    }
    if (fin == '~' && has) {
        if (num == 1 || num == 7)
            return TUI_HOME;
        if (num == 4 || num == 8)
            return TUI_END;
        if (num == 3)
            return TUI_DEL;
        if (num == 5)
            return TUI_PGUP;
        if (num == 6)
            return TUI_PGDN;
        return TUI_ESC;
    }
    if (fin == 'A') return TUI_UP;
    if (fin == 'B') return TUI_DOWN;
    if (fin == 'C') return TUI_RIGHT;
    if (fin == 'D') return TUI_LEFT;
    if (fin == 'H') return TUI_HOME;
    if (fin == 'F') return TUI_END;
    return TUI_ESC;
}

/* Read an unsigned decimal env value if present and in range. */
static inline int tui_env_int(const char *name, int def, int lo, int hi)
{
    char b[24];
    if (wc_getenv(name, b, sizeof b) != 0 || b[0] == '\0')
        return def;
    int v = 0, any = 0;
    for (int i = 0; b[i] != '\0'; i++) {
        if (b[i] < '0' || b[i] > '9')
            return def;
        any = 1;
        if (v < 100000)
            v = v * 10 + (b[i] - '0');
    }
    if (!any || v < lo || v > hi)
        return def;
    return v;
}

#endif
