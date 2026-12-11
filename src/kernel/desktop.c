/* WindClone — the desktop shell (Phase 8).
 *
 * This is a window manager, not a drawing demo: three windows, a z-order
 * you can change with the mouse, and title-bar buttons that actually do
 * something. What a window needs to be a window:
 *
 *   - focus    clicking anywhere on a window raises it (focus is the
 *              position in `order[]`, so raising is an array rotation)
 *   - minimize hidden but still open; the taskbar button brings it back
 *   - maximize fill the desktop above the taskbar; geometry is saved so
 *              restoring gives the exact window back
 *   - close    gone until a desktop icon opens it again
 *
 * Hit testing runs front to back and stops at the first window that owns
 * the click — that single rule is what makes overlapping windows behave
 * the way people expect. The scene is composed into a RAM back buffer and
 * pushed in one flip, and only the damaged rectangles are recomputed: the
 * band the cursor swept, a title strip it hovered, the terminal body, and
 * each program window whose own output changed. A full-screen repaint is
 * left for the genuinely structural moments - the first frame, a click, a
 * drag, or the start menu opening or closing.
 *
 * The DEMARRER button is a start menu, and the menu is a launcher: its rows
 * are the /bin entries of the initrd, read back through the VFS every time
 * the panel opens, and clicking one starts that program as a *child of the
 * shell's own process slot* — so a click has a pid, a parent that reaps it and
 * an exit code, exactly like the same word typed at the prompt. Nothing in this
 * file knows a program's name.
 *
 * The font is uppercase A-Z 0-9 plus the punctuation the interface really
 * uses (":-,.!/'+()"), and glyph_for() answers an unknown character with a
 * space, so interface strings must stay inside that set: a missing glyph is not
 * a box, it is a blank nobody notices.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "desktop.h"
#include "font8.h"
#include "gfx.h"
#include "keyboard.h"
#include "log.h"
#include "mouse.h"
#include "proc.h"
#include "rtc.h"
#include "serial.h"
#include "shell.h"
#include "timer.h"
#include "vfs.h"
#include "version.h"

/* --- palette -----------------------------------------------------------
 * The colours are not decoration: they are the difference between a desktop
 * that reads as "a windowing system" and one that reads as Windows. The accent
 * is the blue the operating system people use actually ships with, the close
 * button is the red it shows on hover, and the glass is the wallpaper showing
 * through a panel rather than a flat grey hiding it.
 *
 * One rule this palette keeps: nothing here is a colour copied out of somebody
 * else's screenshot. Every pixel on this desktop is computed by these lines
 * from these numbers, which is the only way the result can be shipped in a
 * release and called yours. */
/* v0.1.74: the default Windows 11 look is light chrome over a blue bloom.
 * The accent is a pair of variables rather than two constants because
 * PARAMETRES lets the user choose it; every use still reads the same C_ACCENT
 * spelling, so one assignment repaints the indicator, the menu highlight and
 * the lit title edge together. */
static uint32_t accent_main = 0x4CC2FF;
static uint32_t accent_deep = 0x0078D4;

#define C_WALL_TOP    gfx_rgb(0x2E, 0x6F, 0xD6)
#define C_WALL_BOTTOM gfx_rgb(0x0A, 0x27, 0x5E)
#define C_TASKBAR     gfx_rgb(0xF3, 0xF3, 0xF3)
#define C_ACCENT      accent_main                  /* the indicator blue       */
#define C_ACCENT_DEEP accent_deep                  /* a link, a lit edge       */
#define C_CLOSE       gfx_rgb(0xC4, 0x2B, 0x1C)   /* close on hover, as it is */
#define C_TITLE       gfx_rgb(0xF3, 0xF5, 0xF9)
#define C_TITLE_HOT   gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_CAP_GLYPH   gfx_rgb(0x2B, 0x33, 0x40)   /* caption marks, unlit     */
#define C_BODY        gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_CONSOLE     gfx_rgb(0x0B, 0x12, 0x1B)
#define C_INK         gfx_rgb(0x1B, 0x1B, 0x1B)
#define C_MUTED       gfx_rgb(0x5F, 0x6B, 0x7A)
#define C_CHROME_EDGE gfx_rgb(0xD6, 0xDE, 0xE8)   /* window and panel borders */
#define C_HOVER       gfx_rgb(0xE6, 0xEF, 0xFA)   /* a lit row or button      */
#define C_FIELD       gfx_rgb(0xFF, 0xFF, 0xFF)   /* an input box             */
#define C_WHITE       gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_BLACK       gfx_rgb(0x00, 0x00, 0x00)

/* How translucent each glass panel is: 0 is a window into the wallpaper, 255 is
 * a flat colour. These are the two numbers that decide whether the desktop looks
 * like it has acrylic in it, so they are named rather than buried in a call. */
#define A_TASKBAR     218
#define A_PANEL       232
#define A_SHADOW      96      /* the soft drop under a window, blended in     */
#define WIN_RADIUS    8       /* corner radius of a window and of every panel */

#define TASKBAR_H   44
#define TITLE_H     34
#define BTN_W       26
#define BTN_H       18
#define BTN_DY      8          /* buttons inside the title bar */
#define START_X     12
#define START_W     110
#define TASK_X      132        /* first taskbar window button */
#define TASK_W      168
#define TASK_GAP    6
#define RESIZE_EDGE 5          /* px band that counts as a border grab */
#define MIN_W       200        /* floors: keep console/program text usable */
#define MIN_H       120
#define SNAP_MARGIN 24         /* drag the title this close to an edge to snap */
/* A double-click is two presses on the same title bar, close in time and in
 * place. 60 ticks is 600 ms - Windows' default is 500 ms and a person with a
 * slow hand can raise it, so the small extra room is deliberate. Four pixels
 * of slop is the same tolerance the desktop this one copies uses. */
#define DBL_CLICK_TICKS 60
#define DBL_SLOP        4

/* Transitions, measured in PIT ticks (100 Hz). Short enough not to delay a
 * click, long enough to read as motion; the wallpaper's own drift is separate
 * and keeps running underneath. */
#define ANIM_OPEN_TICKS 18     /* a program window slides up over 180 ms */
#define ANIM_MENU_TICKS 12     /* the start menu slides in over 120 ms      */
#define ANIM_STEPS      32     /* progress resolution, 0..32                */
#define ANIM_TRAVEL     26     /* pixels of travel at the start             */

enum { WIN_STATUS, WIN_TRASH, WIN_TERM, WIN_EXPLORER, WIN_SETTINGS,
       WIN_PROGRAM };
enum { BTN_MIN, BTN_MAX, BTN_CLOSE, BTN_NONE };
/* Which borders a press grabbed, as a bitmask: a corner sets two bits. The
 * body pass never produces RS_TOP (the title bar owns that edge this release). */
enum { RS_NONE = 0, RS_LEFT = 1, RS_RIGHT = 2, RS_TOP = 4, RS_BOTTOM = 8 };
/* Which cursor glyph draw_cursor() paints for a border mask (cursor_shape_id). */
enum { CUR_ARROW, CUR_NS, CUR_EW, CUR_NWSE, CUR_NESW };
/* Where a dragged window snapped to, and what it restores from. 0 is floating;
 * 1/2 are the left/right halves, 3..6 the four corners (top-left, top-right,
 * bottom-left, bottom-right). The pre-snap rect lives in rx/ry/rw/rh. */
enum { SNAP_NONE, SNAP_LEFT, SNAP_RIGHT, SNAP_TL, SNAP_TR, SNAP_BL, SNAP_BR };

/* Three windows are fixed (status, trash, terminal) and live at indices 0..2,
 * their kind equalling their index. Beyond them is a pool of program windows —
 * one per launched program, at indices WIN_FIXED.. — that reuse every piece of
 * chrome below (drag, minimise, maximise, close, taskbar) because they live in
 * the very same wins[]/order[] arrays the hit-test and compositing loops walk.
 * WC_PROG_WIN_MAX matches SHELL_PROG_MAX in shell.c: the shell hands out one
 * text slot at a time, and this is where the window that shows it lives. */
#define WIN_FIXED        5
#define WC_PROG_WIN_MAX  6
#define WIN_TOTAL        (WIN_FIXED + WC_PROG_WIN_MAX)

struct window {
    int x, y, w, h;            /* current geometry                     */
    int rx, ry, rw, rh;        /* geometry to restore when un-maximising */
    const char *title;         /* title bar                            */
    const char *task;          /* taskbar button                       */
    int kind;                  /* WIN_STATUS/TRASH/TERM/PROGRAM        */
    int open;                  /* closed windows leave until an icon reopens them */
    int min;                   /* minimised: open, hidden, taskbar only */
    int max;                   /* maximised: fills the desktop          */
    int snap;                  /* SNAP_*: tiled by a drag to a screen edge */
    int slot;                  /* program surface id, or -1 for a fixed window */
    int pid;                   /* the launched program's pid (window marker) */
    uint64_t anim_open;        /* tick the open transition began, 0 = settled  */
    int paint_slide;           /* last slide a motion frame painted (px down)  */
    uint64_t anim_min;         /* tick the minimise slide began, 0 = settled   */
    int paint_close;           /* last minimise offset a frame painted        */
};

static struct window wins[WIN_TOTAL];

/* The two shell windows added in v0.1.74; their bodies are drawn with the same
 * primitives as every other window, further down this file. */
static void draw_explorer_content(const struct window *w);
static void draw_settings_content(const struct window *w);
static int order[WIN_TOTAL] = { WIN_STATUS, WIN_TERM, WIN_TRASH,
                                WIN_EXPLORER, WIN_SETTINGS,
                                5, 6, 7, 8, 9, 10 };  /* back -> front */
static int dragging, grab_dx, grab_dy, drag_win;
static int resizing, resize_win, resize_mask, resize_changed;
static int prev_left;
/* The last title-bar press, kept only to recognise the second press of a
 * double-click: which window, which tick, and where. -1 means no candidate,
 * and a click that is not a double-click always replaces it, so a slow second
 * click starts a fresh pair instead of completing an old one. */
static int dbl_id = -1;
static uint64_t dbl_tick;
static int dbl_x, dbl_y;

/* Defined with the input code below; the system-key handler lives above it and
 * Win+D is the same action as the start menu's "show desktop" row. */
static void toggle_show_desktop(void);
/* Defined with the context menu below; the menu's own row actions and the
 * title-bar close button both go through it. */
static void close_window(int id);
/* Which snap zone the drag preview is showing, 0 for none. Only a change is
 * logged, so a drag along an edge says it once instead of once per mouse
 * packet - and the release that snaps is still the existing `wm: snapped`
 * line, not a second kind of evidence for the same gesture. */
static int prev_snap_preview;
static int prev_cursor_mask;   /* last border mask the cursor showed (for the edge) */
static int laid_out;

/* The cursor's previous position, so the box it is leaving is always part of
 * the damage (that is what stops a cursor trail), plus whether a frame has ever
 * been composited (the very first one has no back buffer to update, so it is
 * whole-screen). `prev_menu_open` catches the panel appearing or vanishing. */
static int prev_mx = -1, prev_my = -1;
static int prev_menu_open;
static int painted_once;
static int menu_paint_slide;   /* last slide a motion frame painted (px left) */

#define CURSOR_W 12
#define CURSOR_H 16

/* A frame's damage: a handful of rectangles and the bounding box they union
 * into. The recompose clips to the union (so it redraws only that band), then
 * each rectangle is blitted to the screen. The room is one per window plus the
 * cursor's two boxes and a title strip or two; if a frame ever wants more than
 * fits, dmg_add keeps growing the union but flags the overflow, and the flip
 * then pushes the whole union box as one rect (correct, just blits more). */
struct drect { int x, y, w, h; };
static struct drect dmg[WIN_TOTAL + 4];
static int dmg_n, dmg_overflow, dmg_x0, dmg_y0, dmg_x1, dmg_y1;

static void dmg_add(int W, int H, int x, int y, int w, int h)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w;
    int y1 = y + h > H ? H : y + h;
    if (x1 <= x0 || y1 <= y0)
        return;
    if (dmg_n < (int)(sizeof dmg / sizeof dmg[0])) {
        dmg[dmg_n].x = x0; dmg[dmg_n].y = y0;
        dmg[dmg_n].w = x1 - x0; dmg[dmg_n].h = y1 - y0;
        dmg_n++;
    } else {
        /* No room to record it, but the union still has to cover it: the
         * recompose is clipped to the union, so a dropped rect that widened
         * the box is recomposed - the overflow flag makes the flip push the
         * whole box, so it is never left unblitted. */
        dmg_overflow = 1;
    }
    if (x0 < dmg_x0) dmg_x0 = x0;
    if (y0 < dmg_y0) dmg_y0 = y0;
    if (x1 > dmg_x1) dmg_x1 = x1;
    if (y1 > dmg_y1) dmg_y1 = y1;
}


static const char *const cursor_shape[] = {
    "#...........",
    "##..........",
    "#W#.........",
    "#WW#........",
    "#WWW#.......",
    "#WWWW#......",
    "#WWWWW#.....",
    "#WWWWWW#....",
    "#WWWWWWW#...",
    "#WWWWWWWW#..",
    "#WWWWW#####.",
    "#WW#W#......",
    "#W#.#W#.....",
    "##..#W#.....",
    "#....#W#....",
    "......##....",
};

/* --- window bookkeeping ------------------------------------------------ */

/* Raising is a rotation: the focused window is always the last one drawn. */
static void raise_window(int id)
{
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (order[i] != id)
            continue;
        for (int j = i; j < WIN_TOTAL - 1; j++)
            order[j] = order[j + 1];
        order[WIN_TOTAL - 1] = id;
        return;
    }
}

/* The topmost window that is actually on screen. Closed and minimised windows
 * are skipped, so with a pool of program windows — some of them closed — the
 * "front" highlight and the taskbar's toggle still mean what a user sees. -1
 * when nothing is open at all. */
static int focused(void)
{
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        struct window *w = &wins[order[i]];
        if (w->open && !w->min)
            return order[i];
    }
    return -1;
}

/* Who should the keyboard go to, in the window manager's opinion: the pid of the
 * program whose window is on top, or 0 for the console.
 *
 * This is half of one rule — *a program keeps the keys only while its window is
 * on top* — and it lives here rather than in the kernel's idle loop because the
 * answer is pure window state: z-order, open, minimised. The other half, that a
 * program must have asked for the keyboard by calling read(0), is the
 * scheduler's business (see keyboard_own()); this function never grants a claim,
 * it only says who is in front, so the idle loop can take the keyboard away from
 * a program the user has simply looked past.
 *
 * A dead program still owns its window until the user closes it — that is how
 * this desktop reports an exit code — so proc_pid_live() is what keeps typing
 * from vanishing into a window whose process is gone. A minimised window is not
 * "on top" in any sense a user would accept, and the fixed windows (status,
 * trash, terminal) have no process to type to: every one of those answers 0,
 * which is the console, which is the prompt. */
int desktop_key_pid(void)
{
    int id = focused();
    if (id < 0)
        return 0;
    struct window *w = &wins[id];
    if (w->kind != WIN_PROGRAM)
        return 0;
    if (!proc_pid_live(w->pid))
        return 0;
    return w->pid;
}

static void clamp_to_desktop(struct window *w, int W, int H)
{
    if (w->x < 0) w->x = 0;
    if (w->y < 0) w->y = 0;
    if (w->x + w->w > W) w->x = W - w->w;
    if (w->y + w->h > H - TASKBAR_H) w->y = H - TASKBAR_H - w->h;
}

static void set_maximised(struct window *w, int on, int W, int H)
{
    if (on == w->max)
        return;
    if (on) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        w->x = 0; w->y = 0; w->w = W; w->h = H - TASKBAR_H;
        w->max = 1;
        klog("wm: window maximised");
    } else {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
        w->max = 0;
        w->snap = SNAP_NONE;
        klog("wm: window restored");
    }
}

/* Which tile a pointer in (mx,my) means: left/right edge for a half, and a top
 * or bottom end of that edge for a quarter. 0 when the pointer is in open
 * space. This is the one place the edge and corner rules live; the drop and
 * the ghost both ask it, so a preview cannot promise a different zone. */
static int zone_at(int mx, int my, int W, int H)
{
    int work = H - TASKBAR_H;
    int left  = mx <= SNAP_MARGIN;
    int right = mx >= W - SNAP_MARGIN;
    if (!left && !right)
        return 0;
    int top = my <= SNAP_MARGIN;
    int bot = my >= work - SNAP_MARGIN;

    if (top) return left ? SNAP_TL : SNAP_TR;
    if (bot) return left ? SNAP_BL : SNAP_BR;
    return left ? SNAP_LEFT : SNAP_RIGHT;
}

/* The rectangle a SNAP_* zone covers. One rule, three consumers: the drop that
 * tiles a dragged window, the ghost a user sees while it is still dragging, and
 * the Win+arrow shortcuts added in v0.1.71. They cannot disagree about where a
 * half or a quarter is, because they do not each do the arithmetic. */
static void snap_rect(int zone, int W, int H, int *x, int *y, int *w, int *h)
{
    int work = H - TASKBAR_H;
    int left = (zone == SNAP_LEFT || zone == SNAP_TL || zone == SNAP_BL);
    int top  = (zone == SNAP_TL || zone == SNAP_TR);
    int bot  = (zone == SNAP_BL || zone == SNAP_BR);

    *x = left ? 0 : W / 2;
    *w = W / 2;
    if (top)      { *y = 0;      *h = work / 2; }
    else if (bot) { *y = work/2; *h = work / 2; }
    else          { *y = 0;      *h = work; }
}

/* Aero Snap: drop a dragged window's title bar near a screen edge and it tiles.
 * The cursor's release point picks the zone — left/right edge for a half, and a
 * top or bottom corner of that edge for a quarter. The pre-snap rect is already
 * in rx/ry/rw/rh (captured when the drag began), so grabbing the title again
 * floats it back. A maximised window is never dragged here. Returns 1 when it
 * re-tiled, which the caller uses to force a full repaint. */
static int try_snap(int id, int mx, int my, int W, int H)
{
    struct window *w = &wins[id];
    int zone = zone_at(mx, my, W, H);
    if (w->max || zone == 0) {
        w->snap = SNAP_NONE;          /* dropped in open space: it floats */
        return 0;
    }

    snap_rect(zone, W, H, &w->x, &w->y, &w->w, &w->h);
    w->snap = zone;

    klog("wm: snapped %d %dx%d at %d,%d", w->snap, w->w, w->h, w->x, w->y);
    return 1;
}

/* The rectangle a release would snap to. One geometry rule shared with
 * try_snap(): the ghost a user sees while dragging and the tiling that lands
 * when the button comes up read the same zone and the same snap_rect(), so a
 * preview that disagreed with the drop is impossible rather than unlikely.
 * Returns the SNAP_* zone, or 0 when the pointer is in open space. */
static int snap_preview(int mx, int my, int W, int H,
                        int *rx, int *ry, int *rw, int *rh)
{
    int zone = zone_at(mx, my, W, H);
    if (zone == 0)
        return 0;
    snap_rect(zone, W, H, rx, ry, rw, rh);
    return zone;
}

/* --- painting ---------------------------------------------------------- */

/* Resize cursors. Windows changes the pointer to a double-headed arrow over a
 * draggable border; these are the four directions. A border grab (see
 * resize_edge_at / hover_resize_edge) picks one, so what the cursor shows is
 * exactly what a click there would do. '#' is the dark outline, 'W' the fill,
 * '.' transparent — same encoding as the arrow above. */
static const char *const cursor_ns[] = {
    ".....##.....",
    "....####....",
    "...######...",
    "....####....",
    ".....##.....",
    ".....##.....",
    ".....##.....",
    ".....##.....",
    ".....##.....",
    ".....##.....",
    "....####....",
    "...######...",
    "....####....",
    ".....##.....",
    "............",
    "............",
};

static const char *const cursor_ew[] = {
    "............",
    "............",
    "............",
    "............",
    "............",
    "..#......#..",
    ".#........#.",
    "############",
    ".#........#.",
    "..#......#..",
    "............",
    "............",
    "............",
    "............",
    "............",
    "............",
};

static const char *const cursor_nwse[] = {   /* "\" — top-left / bottom-right  */
    "##..........",
    ".##.........",
    "..##........",
    "...##.......",
    "....##......",
    ".....##.....",
    "......##....",
    ".......##...",
    "........##..",
    ".........##.",
    "..........##",
    "...........#",
    "............",
    "............",
    "............",
    "............",
};

static const char *const cursor_nesw[] = {   /* "/" — top-right / bottom-left  */
    "..........##",
    ".........##.",
    "........##..",
    ".......##...",
    "......##....",
    ".....##.....",
    "....##......",
    "...##.......",
    "..##........",
    ".##.........",
    "##..........",
    "#...........",
    "............",
    "............",
    "............",
    "............",
};

static void draw_cursor(int x, int y, int shape)
{
    const char *const *glyph = cursor_shape;
    if (shape == CUR_NS)        glyph = cursor_ns;
    else if (shape == CUR_EW)   glyph = cursor_ew;
    else if (shape == CUR_NWSE) glyph = cursor_nwse;
    else if (shape == CUR_NESW) glyph = cursor_nesw;

    for (int row = 0; row < CURSOR_H; row++) {
        const char *line = glyph[row];
        for (int col = 0; line[col] != '\0'; col++) {
            if (line[col] == '#')
                gfx_pixel(x + col, y + row, gfx_rgb(0x00, 0x00, 0x00));
            else if (line[col] == 'W')
                gfx_pixel(x + col, y + row, C_WHITE);
        }
    }
}

/* Map a border mask to one of the cursors. A single edge is an axis arrow; a
 * corner is the diagonal it drags along (top-left/bottom-right follow "\",
 * top-right/bottom-left follow "/"). RS_NONE (and any odd combination) is the
 * plain arrow, so the pointer only changes where a click really resizes. */
static int cursor_shape_id(int mask)
{
    switch (mask) {
    case RS_TOP:      case RS_BOTTOM:      case (RS_TOP | RS_BOTTOM):
        return CUR_NS;
    case RS_LEFT:     case RS_RIGHT:       case (RS_LEFT | RS_RIGHT):
        return CUR_EW;
    case (RS_TOP | RS_LEFT):   case (RS_BOTTOM | RS_RIGHT):
        return CUR_NWSE;
    case (RS_TOP | RS_RIGHT):  case (RS_BOTTOM | RS_LEFT):
        return CUR_NESW;
    default:
        return CUR_ARROW;
    }
}

/* One title-bar button, painted from its index. BTN_CLOSE lights the same red
 * the operating system people run shows on hover; the other two are neutral
 * chrome that only lifts a shade when the pointer is over them. */
static void draw_title_button(const struct window *w, int btn, int hover)
{
    int bx = w->x + w->w - 4 - BTN_W * (BTN_CLOSE - btn + 1);
    int by = w->y + BTN_DY;

    /* Windows 11 draws no button until the pointer arrives: the caption is a
     * clean strip, and hovering lights one small rounded rectangle (red for
     * close). The old dark capsules made every window look like a control
     * panel; this is the single biggest difference in the chrome. */
    int console = (w->kind == WIN_TERM || w->kind == WIN_PROGRAM);
    if (hover)
        gfx_fill(bx, by, BTN_W, BTN_H,
                 btn == BTN_CLOSE ? C_CLOSE
                 : console ? gfx_rgb(0x33, 0x3B, 0x48) : gfx_rgb(0xE2, 0xE8, 0xF0));
    uint32_t fg = (hover && btn == BTN_CLOSE) ? C_WHITE
                 : console ? gfx_rgb(0xD8, 0xDF, 0xE8) : C_CAP_GLYPH;

    int cx = bx + BTN_W / 2;
    int cy = by + BTN_H / 2;
    if (btn == BTN_MIN) {
        gfx_fill(cx - 5, cy + 4, 10, 1, fg);
    } else if (btn == BTN_MAX) {
        gfx_frame(cx - 5, cy - 5, 10, 10, fg);
    } else {
        for (int i = 0; i < 8; i++) {
            gfx_pixel(cx - 4 + i, cy - 4 + i, fg);
            gfx_pixel(cx + 4 - i, cy - 4 + i, fg);
        }
    }
}

/* Which button of this window's title bar is under (mx,my), BTN_NONE if
 * none. Layout is close, max, min packed to the right edge. */
static int title_button_at(const struct window *w, int mx, int my)
{
    if (my < w->y + BTN_DY || my >= w->y + BTN_DY + BTN_H)
        return BTN_NONE;
    for (int btn = BTN_MIN; btn <= BTN_CLOSE; btn++) {
        int bx = w->x + w->w - 4 - BTN_W * (BTN_CLOSE - btn + 1);
        if (mx >= bx && mx < bx + BTN_W)
            return btn;
    }
    return BTN_NONE;
}

/* Is (mx,my) inside window w and within RESIZE_EDGE pixels of one of its
 * borders? Returns the edge bitmask (a corner sets two bits). The window-body
 * pass never sees RS_TOP (by the time it runs the title bar already owned that
 * row), and the title-bar pass only consults the top band above the buttons, so
 * a grab never clashes with minimise / maximise / close. */
static int resize_edge_at(const struct window *w, int mx, int my)
{
    if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h)
        return RS_NONE;
    int m = RS_NONE;
    if (mx < w->x + RESIZE_EDGE)         m |= RS_LEFT;
    if (mx >= w->x + w->w - RESIZE_EDGE) m |= RS_RIGHT;
    if (my < w->y + RESIZE_EDGE)         m |= RS_TOP;
    if (my >= w->y + w->h - RESIZE_EDGE) m |= RS_BOTTOM;
    return m;
}

/* Which border, if any, is the pointer hovering? Walk front to back and let the
 * frontmost *visible* window that contains the point decide — the same window a
 * click would act on, so the cursor promises exactly what the click delivers. A
 * maximised window fills the desktop and cannot be resized, so it (and only it)
 * yields the arrow even though it is under the pointer. The title bar offers the
 * top edge only in the thin strip above its buttons; the body offers any border. */
static int hover_resize_edge(int mx, int my)
{
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        struct window *w = &wins[order[i]];
        if (!w->open || w->min)
            continue;
        if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h)
            continue;
        if (w->max)
            return RS_NONE;
        if (my < w->y + TITLE_H) {
            if (my < w->y + RESIZE_EDGE) {
                int m = RS_TOP;
                if (mx < w->x + RESIZE_EDGE)         m |= RS_LEFT;
                if (mx >= w->x + w->w - RESIZE_EDGE) m |= RS_RIGHT;
                return m;
            }
            return RS_NONE;
        }
        return resize_edge_at(w, mx, my);
    }
    return RS_NONE;
}

/* --- the wallpaper -----------------------------------------------------
 * Painted once into a RAM surface and copied from there on every frame.
 *
 * Both halves matter. The surface is what lets the wallpaper be a *picture*
 * rather than one flat gradient: a few million blended pixels at boot costs
 * nothing per frame afterwards, because a frame blits the damage box out of the
 * cache. And the fallback is what makes it safe: a machine whose heap cannot
 * give up width*height*4 bytes paints the gradient again, exactly as it did
 * before this existed, and the desktop does not care which one it got.
 *
 * The design is a bloom: a light source, petals laid across it as translucent
 * ellipses at two angles, and edges that fall away into dark water. It is drawn
 * from these numbers by these loops. It is not anybody's screenshot, which is
 * the only reason it can be in a release. */

static uint32_t *wall;
static int wall_w, wall_h;

/* The wallpaper moves. Not for decoration's own sake: a desktop whose only
 * motion is the pointer is a screenshot with a cursor on it, and the bloom is
 * already cached, so drift costs one clipped copy per frame instead of a new
 * drawing. The clock is the PIT's, integer-only, and one pixel of travel per
 * WALL_DRIFT_TICKS ticks: at 100 Hz that is 5 px/s, slow enough to read as a
 * living background rather than a scrolling marquee. The phase is what makes a
 * frame worth painting; it wraps at the surface width, and since both ends of
 * the bloom are darkened the seam is dark against dark. */
#define WALL_DRIFT_TICKS 20
static uint64_t wall_painted_phase;   /* phase the last frame actually drew */

/* Digit-by-digit square root in base 2. There is no libm in a freestanding
 * kernel and no FPU state saved for ring 0, and every curve in a wallpaper needs
 * a square root per row — thirty-two shifts, integers only, and exact enough for
 * a pixel. */
static unsigned long long isqrt64(unsigned long long v)
{
    unsigned long long bit = 1ULL << 62;
    unsigned long long r = 0;

    if (v == 0)
        return 0;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else              { r >>= 1; }
        bit >>= 2;
    }
    return r;
}

/* Division that rounds outward instead of toward zero. C's `/` truncates, which
 * is the wrong direction for the two ends of a span: the left root has to go down
 * and the right one up, or a shape loses the pixel whose centre the curve passed
 * through and the edge of every petal comes out one row ragged. */
static long long fdiv(long long num, long long den)
{
    long long q = num / den;                 /* C truncates toward zero */
    if ((num % den) != 0 && ((num < 0) != (den < 0)))
        q--;
    return q;
}

static long long cdiv(long long num, long long den)
{
    return -fdiv(-num, den);
}

static void petal(int cx, int cy, int a, int b, int rot45, uint32_t color, int alpha)
{
    if (a <= 0 || b <= 0)
        return;

    long long aa = (long long)a * a;
    long long bb = (long long)b * b;

    int reach = rot45 ? a + b : b;

    for (int dy = -reach; dy <= reach; dy++) {
        long long x0, x1;

        if (!rot45) {
            long long inner = bb - (long long)dy * dy;
            if (inner < 0)
                continue;
            long long hw = (long long)isqrt64((unsigned long long)((aa * inner) / bb));
            x0 = -hw; x1 = hw;
        } else {
            long long A = aa + bb;
            long long B = 2 * (long long)dy * (bb - aa);
            long long C = (long long)dy * dy * A - 2 * aa * bb;
            long long D = B * B - 4 * A * C;
            if (D < 0)
                continue;
            long long s = (long long)isqrt64((unsigned long long)D);
            /* Outward on both sides: the left root is floored and the right one
             * ceiled, so a row never loses the pixel the real curve passed
             * through the middle of. */
            x0 = fdiv(-B - s, 2 * A);
            x1 = cdiv(-B + s, 2 * A);
        }

        if (x1 < -reach - 1 || x0 > reach + 1)
            continue;
        gfx_blend_rect(cx + (int)x0, cy + dy, (int)(x1 - x0) + 1, 1, color, alpha);
    }
}

/* A glow: the same ellipse again and again, each one a little smaller and a
 * little brighter. Layering low alphas is how a soft light is made out of a
 * primitive that only knows flat rectangles, and at a step of six it reads as a
 * gradient while costing a fraction of a per-pixel distance field. */
static void glow(int cx, int cy, int rx, int ry, uint32_t color, int alpha)
{
    for (int r = rx; r > 0; r -= 6) {
        int rr = (int)((long long)r * ry / rx);
        petal(cx, cy, r, rr > 0 ? rr : 1, 0, color, alpha);
    }
}

/* Two wallpapers, because a desktop with one background is a screenshot of a
 * desktop. Style 1 is the blue bloom the machine has booted with since the
 * framebuffer came up; style 2 is a cooler aurora built from the same
 * primitives (soft glows and translucent ribbons) with a teal/violet palette,
 * so switching is a repaint of the cache, not a second renderer. Ctrl+Alt+W
 * cycles them and the tray stays out of it - the background is a taste, and a
 * shortcut is a better place for a taste than a menu row that would take one
 * away from the launcher. */
static int wall_style = 1;

/* Repaint the cached surface in the current style. Separate from wall_paint()
 * so a switch reuses the same allocation: the only allocation in the boot path
 * stays a single one, and toggling the background does not grow the heap by a
 * screen per press. */
static void wall_render(int W, int H)
{
    if (wall == NULL)
        return;

    gfx_set_target(wall, W, H);

    if (wall_style == 3) {
        /* NUIT: the same picture at the other end of the day. A near-black
         * wash with one cool light above the centre - the dark desktop a user
         * picks when the blue is too much at 2 a.m. */
        gfx_gradient_v(0, 0, W, H, gfx_rgb(0x0A, 0x14, 0x28),
                       gfx_rgb(0x01, 0x03, 0x08));
        glow(W * 50 / 100, H * 42 / 100, W * 34 / 100, H * 30 / 100,
             gfx_rgb(0x1B, 0x4F, 0x96), 5);
        glow(W * 50 / 100, H * 42 / 100, W * 9 / 100, H * 9 / 100,
             gfx_rgb(0x6F, 0xA8, 0xE8), 3);
    } else if (wall_style == 1) {
        /* Bloom lives on a dark navy, the way the real one does: the petals are
         * the light, and a bright base would make them disappear. */
        gfx_gradient_v(0, 0, W, H, gfx_rgb(0x18, 0x4E, 0x94),
                       gfx_rgb(0x06, 0x14, 0x2C));
    } else {
        gfx_gradient_v(0, 0, W, H, C_WALL_TOP, C_WALL_BOTTOM);
    }

    if (wall_style == 2) {
        /* Aurora: two broad lights (teal left, violet right) with two ribbons
         * crossing the frame at a shallow angle, then a soft core where they
         * meet. Different centres from style 1 on purpose: a switch has to be
         * visible in one glance, not found by comparing two screenshots. */
        glow(W * 27 / 100, H * 33 / 100, W * 36 / 100, H * 32 / 100,
             gfx_rgb(0x18, 0xC8, 0xB4), 6);
        glow(W * 76 / 100, H * 64 / 100, W * 32 / 100, H * 28 / 100,
             gfx_rgb(0x8A, 0x5C, 0xF0), 5);
        petal(W * 50 / 100, H * 76 / 100, W * 62 / 100, H * 7 / 100, 1,
              gfx_rgb(0x5C, 0xE6, 0xD0), 32);
        petal(W * 50 / 100, H * 24 / 100, W * 56 / 100, H * 6 / 100, 1,
              gfx_rgb(0x9C, 0x7C, 0xFF), 26);
        glow(W * 50 / 100, H * 50 / 100, W * 12 / 100, H * 12 / 100,
             gfx_rgb(0xE8, 0xFF, 0xFB), 4);
    } else if (wall_style == 1) {
        /* BLOOM, centred and bright: this is the first thing the screen shows
         * and it has one job - to look like a modern blue desktop, not like a
         * gradient a test wrote. The light sits in the middle, the petals are
         * wider than they are tall, and every one gets a pale core. */
        int cx = W / 2;
        int cy = H * 46 / 100;
        /* A deep halo first, so the ribbons have something dark to sit on. The
         * first cut drew bright blue on bright blue and read as a gradient;
         * contrast, not more alpha, is what makes a flower visible. */
        glow(cx, cy, W * 50 / 100, H * 48 / 100, gfx_rgb(0x14, 0x50, 0xA8), 7);
        glow(cx, cy, W * 32 / 100, H * 32 / 100, gfx_rgb(0x3E, 0x9B, 0xF0), 6);
        glow(cx, cy, W * 12 / 100, H * 12 / 100, gfx_rgb(0xE0, 0xF4, 0xFF), 8);

        petal(cx, cy, W * 46 / 100, H * 14 / 100, 1, gfx_rgb(0x0B, 0x3C, 0x86), 120);
        petal(cx, cy, W * 44 / 100, H * 13 / 100, 1, gfx_rgb(0x4D, 0xB3, 0xFF), 150);
        petal(cx, cy, W * 38 / 100, H * 11 / 100, 1, gfx_rgb(0xB4, 0xE6, 0xFF), 100);
        petal(cx, cy, W * 14 / 100, H * 42 / 100, 0, gfx_rgb(0x0B, 0x3C, 0x86), 120);
        petal(cx, cy, W * 11 / 100, H * 36 / 100, 0, gfx_rgb(0x3F, 0xA9, 0xFF), 150);
        petal(cx, cy, W * 9 / 100, H * 30 / 100, 0, gfx_rgb(0xA6, 0xE0, 0xFF), 90);
    }

    /* The corners go dark. Two passes of a linear alpha, one from each side of
     * every edge, and the eye is left where the light is. */
    for (int x = 0; x < W; x++) {
        int d = x < W - x ? x : W - x;
        int a = 55 - d * 55 / (W / 2);
        if (a > 0) {
            gfx_blend_rect(x, 0, 1, H, C_BLACK, a);
        }
    }
    for (int y = 0; y < H; y++) {
        int d = y < H - y ? y : H - y;
        int a = 50 - d * 50 / (H / 2);
        if (a > 0) {
            gfx_blend_rect(0, y, W, 1, C_BLACK, a);
        }
    }

    gfx_set_target(NULL, 0, 0);
}

/* One way to change the picture, for the shortcut, the desktop menu and the
 * Parametres tile alike: set the style, repaint the cache, force the next frame
 * to be whole-screen. Nothing else in the shell needs to know it happened. */
static void wall_set(int style, int W, int H)
{
    if (style < 1) style = 1;
    if (style > 3) style = 3;
    wall_style = style;
    wall_render(W, H);
    painted_once = 0;
    klog("wm: wallpaper style %d", style);
}

/* The runtime accent. Every C_ACCENT in the file is a macro over accent_main,
 * so one assignment repaints indicators, focus edges and tile rings on the next
 * frame; the wallpaper cache is untouched because the accent is not in it. */
static void accent_set(int idx)
{
    static const uint32_t main_col[4] = {
        0x0067C0, 0x107C10, 0x714CB0, 0xC24B0C
    };
    static const uint32_t deep_col[4] = {
        0x005A9E, 0x0B6A0B, 0x5B3A94, 0xA33E09
    };
    if (idx < 0 || idx > 3)
        return;
    accent_main = main_col[idx];
    accent_deep = deep_col[idx];
    painted_once = 0;
    klog("wm: accent %d", idx + 1);
}

static void wall_paint(int W, int H)
{
    wall = gfx_alloc_surface(W, H);
    if (wall == NULL) {
        klog("wm: wallpaper uncached (no surface), gradient only");
        return;
    }
    wall_w = W;
    wall_h = H;

    wall_render(W, H);

    klog("wm: wallpaper cached %dx%d", W, H);
    serial_write("wm: wallpaper animated, 5 px/s\n");
}

/* Where the picture is this instant. `wall_w` is the surface width, so the
 * phase is a pixel offset into it; zero means the untouched picture. There is no
 * phase without a cache: the gradient fallback is a solid wash and moving it
 * would only repaint the same pixels. */
static uint64_t wall_phase_now(void)
{
    if (wall == NULL || wall_w <= 0)
        return 0;
    /* A breathe, not a scroll: the phase crosses 0..20 and back, so the bloom
     * stays centred under the windows while the picture still moves enough for
     * the idle loop (and the motion test) to have a reason to paint. The old
     * full-width wrap walked the flower off the screen after a minute. */
    uint64_t p = (timer_ticks() / WALL_DRIFT_TICKS) % 40;
    return p > 20 ? 40 - p : p;
}

/* --- transitions -------------------------------------------------------
 * The wallpaper gave the desktop a clock; this is the second use of it. A
 * program window slides up into place and the start menu slides in from the
 * left, both driven by timer_ticks() and the same idle-loop redraw decision,
 * so neither needs a mouse packet or a timer callback of its own.
 *
 * Painting is the only thing that moves. The stored geometry, hit-testing,
 * dragging, snapping and the taskbar all keep using the final rect, so a click
 * during the 180 ms of a transition lands where the window is going to be
 * rather than where it happens to be painted - a control that dodges the
 * pointer for a fifth of a second is worse than no transition at all. */

/* Tick 0 is the "no transition" sentinel, and timer_ticks() is 0 for the first
 * 10 ms after boot; reporting 1 there keeps a transition started on the very
 * first tick distinguishable from one that never started. */
static uint64_t anim_clock(void)
{
    uint64_t t = timer_ticks();
    return t != 0 ? t : 1;
}

static int anim_steps(uint64_t start, int duration)
{
    if (start == 0)
        return ANIM_STEPS;
    uint64_t now = timer_ticks();
    if (now < start)
        return 0;
    uint64_t elapsed = now - start;
    if (elapsed >= (uint64_t)duration)
        return ANIM_STEPS;

    /* Ease-out: the first ticks cover most of the distance and the last few
     * settle, which is what makes a short slide read as arrival instead of a
     * jump that happens to be cut into frames. */
    int p = (int)(elapsed * ANIM_STEPS / (uint64_t)duration);
    int left = ANIM_STEPS - p;
    return ANIM_STEPS - (left * left) / ANIM_STEPS;
}

static uint64_t anim_menu_start;

/* Parametres' animation switch. It is read where the transitions are started,
 * not where a label is drawn: off means every slide function answers zero and
 * the idle loop has no animation to ask for a frame. */
static int ui_anim = 1;

static int menu_slide(void)
{
    if (!ui_anim || anim_menu_start == 0)
        return 0;
    int s = anim_steps(anim_menu_start, ANIM_MENU_TICKS);
    return (ANIM_STEPS - s) * ANIM_TRAVEL / ANIM_STEPS;
}

static int window_slide(const struct window *w)
{
    if (!ui_anim || w->anim_open == 0)
        return 0;
    int s = anim_steps(w->anim_open, ANIM_OPEN_TICKS);
    return (ANIM_STEPS - s) * ANIM_TRAVEL / ANIM_STEPS;
}

/* The same curve in the other direction: a window shrinking into the taskbar.
 * Minimise used to be a disappearance between two frames, which reads as a
 * crash even when the taskbar button lights up a moment later; 180 ms of the
 * window sliding down behind the bar is the whole difference. The travel is
 * shorter than TASKBAR_H on purpose, so the bar covers it before the end and
 * the last few frames are not "a window half under a bar". */
static int window_close_slide(const struct window *w)
{
    if (!ui_anim || w->anim_min == 0)
        return 0;
    int s = anim_steps(w->anim_min, ANIM_OPEN_TICKS);
    return s * ANIM_TRAVEL / ANIM_STEPS;
}

static int anim_live(void)
{
    if (!ui_anim)
        return 0;
    if (anim_menu_start != 0)
        return 1;
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (!wins[i].open)
            continue;
        if (!wins[i].min && wins[i].anim_open != 0)
            return 1;
        if (wins[i].min && wins[i].anim_min != 0)
            return 1;
    }
    return 0;
}

/* The idle loop asks this instead of guessing: a phase the last frame did not
 * draw, or a transition with ticks left to play, is a reason a desktop with no
 * input still needs a frame. */
int desktop_wants_frame(void)
{
    if (!gfx_ready() || !laid_out)
        return 0;
    if (anim_live())
        return 1;
    if (wall == NULL)
        return 0;
    return wall_phase_now() != wall_painted_phase;
}

/* What a frame costs for the wallpaper: one blit of the damage box out of the
 * cache, or two when the picture is shifted and the left edge has to wrap to the
 * far side. Both blits honour the clip, so a partial frame still copies only the
 * damaged band. The gradient fallback stays still: it is a wash, not a picture. */
static void draw_wallpaper(int W, int H, uint64_t phase)
{
    if (wall == NULL) {
        gfx_gradient_v(0, 0, W, H, C_WALL_TOP, C_WALL_BOTTOM);
        return;
    }

    int p = (int)phase;
    if (p == 0) {
        gfx_blit_surface(wall, 0, 0, wall_w, wall_h, wall_w);
    } else {
        /* Shifted left by p: the tail of the surface lands at the origin, and
         * the p pixels that fell off the left edge come back on the right. */
        gfx_blit_surface_rect(wall, wall_w, p, 0, wall_w - p, wall_h, 0, 0);
        gfx_blit_surface_rect(wall, wall_w, 0, 0, p, wall_h, wall_w - p, 0);
    }
}

static void draw_logo(int x, int y, int pane, int gap, uint32_t color)
{
    gfx_fill(x, y, pane, pane, color);
    gfx_fill(x + pane + gap, y, pane, pane, color);
    gfx_fill(x, y + pane + gap, pane, pane, color);
    gfx_fill(x + pane + gap, y + pane + gap, pane, pane, color);
}

/* --- icons, drawn rather than shipped -------------------------------
 * No image file and no Microsoft artwork: each tile below is a handful of
 * rectangles computed from the size it is asked for, so the same icon serves a
 * 30 px taskbar button and a 44 px desktop tile. They are deliberately simple
 * pictures of a thing - a monitor, a folder, three sliders - because that is
 * what a first-party icon set is, and because every pixel here is ours. */

static int name_is(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void icon_monitor(int x, int y, int s)
{
    gfx_round_rect(x + s / 8, y + s / 7, s * 3 / 4, s * 5 / 9, 3,
                   gfx_rgb(0x2F, 0x6F, 0xC4));
    gfx_fill(x + s / 5, y + s / 3, s * 3 / 5, s / 3, gfx_rgb(0xDF, 0xED, 0xFF));
    gfx_fill(x + s * 2 / 5, y + s * 5 / 7, s / 5, s / 10,
             gfx_rgb(0x2F, 0x6F, 0xC4));
    gfx_fill(x + s / 4, y + s * 19 / 24, s / 2, s / 12,
             gfx_rgb(0x2F, 0x6F, 0xC4));
}

static void icon_folder(int x, int y, int s)
{
    gfx_fill(x + s / 8, y + s / 4, s * 2 / 5, s / 8, gfx_rgb(0xE8, 0xA2, 0x00));
    gfx_fill(x + s / 8, y + s / 3, s * 3 / 4, s / 2, gfx_rgb(0xF5, 0xC2, 0x4A));
    gfx_fill(x + s / 8, y + s / 3, s * 3 / 4, 2, gfx_rgb(0xFF, 0xE0, 0x8A));
}

static void icon_sliders(int x, int y, int s)
{
    for (int i = 0; i < 3; i++) {
        int ly = y + s / 4 + i * s / 4;
        gfx_fill(x + s / 6, ly, s * 2 / 3, 3, gfx_rgb(0xB9, 0xC4, 0xD2));
        int kx = x + s / 5 + (i % 2) * (s / 3);
        gfx_round_rect(kx, ly - s / 8, s / 4, s / 4, 3, C_ACCENT_DEEP);
    }
}

static void icon_trash(int x, int y, int s)
{
    gfx_fill(x + s / 3, y + s / 7, s / 3, s / 10, gfx_rgb(0x66, 0x72, 0x7F));
    gfx_fill(x + s / 4, y + s / 4, s / 2, s / 9, gfx_rgb(0x66, 0x72, 0x7F));
    gfx_round_rect(x + s / 4, y + s / 3, s / 2, s / 2, 3,
                   gfx_rgb(0xD5, 0xDC, 0xE5));
    for (int i = 0; i < 3; i++)
        gfx_fill(x + s * 2 / 5 + i * s / 9, y + s * 2 / 5, 2, s / 4,
                 gfx_rgb(0x8A, 0x97, 0xA8));
}

static void icon_terminal(int x, int y, int s)
{
    gfx_round_rect(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, 4,
                   gfx_rgb(0x0B, 0x12, 0x20));
    gfx_text(x + s / 4, y + s / 2 - 7, ">_", gfx_rgb(0x3D, 0xDC, 0x84), 2);
}

static void icon_calc(int x, int y, int s)
{
    gfx_round_rect(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, 4,
                   gfx_rgb(0xEA, 0xF2, 0xFC));
    gfx_frame(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, C_CHROME_EDGE);
    gfx_fill(x + s / 5, y + s / 4, s * 3 / 5, s / 6, C_ACCENT_DEEP);
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 3; c++)
            gfx_fill(x + s / 4 + c * s / 4, y + s / 2 + r * s / 4,
                     s / 8, s / 8, gfx_rgb(0x44, 0x54, 0x68));
}

static void icon_page(int x, int y, int s)
{
    gfx_fill(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, C_WHITE);
    gfx_frame(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, C_CHROME_EDGE);
    for (int i = 0; i < 3; i++)
        gfx_fill(x + s / 4, y + s / 3 + i * s / 7, s / 2, 1, C_ACCENT_DEEP);
}

static void icon_globe(int x, int y, int s)
{
    gfx_round_rect(x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, s * 3 / 8,
                   gfx_rgb(0x2F, 0x6F, 0xC4));
    gfx_fill(x + s / 6, y + s / 2 - 1, s * 2 / 3, 2, C_WHITE);
    gfx_fill(x + s / 2 - 1, y + s / 6, 2, s * 2 / 3, C_WHITE);
}

static void icon_generic(const char *name, int x, int y, int s)
{
    gfx_round_rect(x, y, s, s, 6, C_ACCENT_DEEP);
    char up[2] = { '?', '\0' };
    if (name != NULL && name[0] != '\0') {
        up[0] = name[0];
        if (up[0] >= 'a' && up[0] <= 'z')
            up[0] = (char)(up[0] - 'a' + 'A');
    }
    gfx_text(x + (s - 12) / 2, y + (s - 14) / 2, up, C_WHITE, 2);
}

static void draw_window_icon(int id, int x, int y, int s)
{
    struct window *w = &wins[id];

    switch (w->kind) {
    case WIN_STATUS:   icon_monitor(x, y, s); return;
    case WIN_TRASH:    icon_trash(x, y, s);   return;
    case WIN_TERM:     icon_terminal(x, y, s); return;
    case WIN_EXPLORER: icon_folder(x, y, s);  return;
    case WIN_SETTINGS: icon_sliders(x, y, s); return;
    default: break;
    }

    const char *n = w->title;
    if (name_is(n, "calc"))         icon_calc(x, y, s);
    else if (name_is(n, "browser")) icon_globe(x, y, s);
    else if (name_is(n, "note") || name_is(n, "view") ||
             name_is(n, "imgview")) icon_page(x, y, s);
    else if (name_is(n, "explorer")) icon_folder(x, y, s);
    else                             icon_generic(n, x, y, s);
}

#define ICON_X   28
#define ICON_W   52
#define ICON_H   74            /* tile (44) + label underneath */
#define ICON_DY  80

static const struct {
    int y;
    const char *label;
    int win;
} icons[] = {
    { 28,  "Ordinateur",  WIN_STATUS   },
    { 108, "Explorateur", WIN_EXPLORER },
    { 188, "Paramètres",  WIN_SETTINGS },
    { 268, "Corbeille",   WIN_TRASH    },
};

static void draw_icon(const char *label, int win, int y)
{
    draw_window_icon(win, ICON_X + 4, y, 44);
    int tx = ICON_X + ICON_W / 2 - gfx_text_ui_width(label) / 2;
    gfx_text_ui(tx + 1, y + 51, label, gfx_rgb(0x00, 0x00, 0x00));
    gfx_text_ui(tx, y + 50, label, C_WHITE);
}

static void draw_status_content(const struct window *w)
{
    int tx = w->x + 24;
    int ty = w->y + TITLE_H + 18;

    gfx_text_ui(tx, ty, "WindClone " WC_VERSION, C_INK);
    ty += 20;
    gfx_text_ui(tx, ty, "Un système d'exploitation écrit de zéro.", C_MUTED);
    ty += 24;
    gfx_text_ui(tx, ty, "- Pagination, GDT/TSS, ring 3", C_INK);
    ty += 17;
    gfx_text_ui(tx, ty, "- Initrd tar et appels système", C_INK);
    ty += 17;
    gfx_text_ui(tx, ty, "- Fenêtres : réduire, agrandir, fermer", C_INK);
    ty += 17;
    gfx_text_ui(tx, ty, "- Explorateur et Paramètres réels", C_INK);
    ty += 26;
    gfx_text_ui(tx, ty, "Démarrer ouvre le lanceur.", C_MUTED);
    ty += 17;
    gfx_text_ui(tx, ty, "Chaque programme lancé a un pid.", C_MUTED);
    ty += 17;
    gfx_text_ui(tx, ty, "Le shell est pid 1.", C_MUTED);
}

static void draw_trash_content(const struct window *w)
{
    int tx = w->x + 24;
    int ty = w->y + TITLE_H + 22;

    gfx_text_ui(tx, ty, "Corbeille", C_INK);
    ty += 24;
    gfx_text_ui(tx, ty, "Elle est vide.", C_MUTED);
    ty += 24;
    gfx_text_ui(tx, ty, "- Rien à supprimer.", C_INK);
    ty += 17;
    gfx_text_ui(tx, ty, "- Rien à restaurer.", C_INK);
    ty += 17;
    gfx_text_ui(tx, ty, "- Ouverte depuis son icône.", C_INK);
}

/* `front` is passed in rather than derived from the pointer, because an
 * animating window is drawn from a shifted copy of itself: comparing that copy
 * against &wins[] would make the focused window paint as if it were behind. */
/* --- Explorateur -------------------------------------------------------
 * Five category tabs over the same VFS the shell and every ring-3 program
 * read. Nothing here knows a file name in advance: the tabs are prefixes and
 * the rows are whatever the archive and the tmpfs store answer today, so a
 * test file added to the initrd appears in the window without a line of code
 * changing. Opening a row runs the same shell command a person would type
 * (`view /docs/lisez-moi.txt`), which is why clicking a note really opens the
 * note's program and a .bmp really opens the image viewer. */
#define EXPL_TABS 5
#define EXPL_ROWS 12

static int expl_tab, expl_page, expl_count, expl_pages;
static const char *const expl_names[EXPL_TABS] = {
    "BIN", "ETC", "SRC", "DOCS", "TMP"
};
static const char *const expl_prefix[EXPL_TABS] = {
    "bin/", "etc/", "src/", "docs/", "tmp/"
};
#define EXPL_MAX 64
struct expl_row {
    char name[56];
    unsigned size;
};
static struct expl_row expl_rows[EXPL_ROWS];
static char expl_all[EXPL_MAX][56];
static unsigned expl_all_size[EXPL_MAX];

static int name_cmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int starts_with(const char *s, const char *p)
{
    while (*p != '\0') {
        if (*s++ != *p++)
            return 0;
    }
    return 1;
}

static int ends_with(const char *s, const char *suffix)
{
    int n = 0, m = 0;
    while (s[n] != '\0') n++;
    while (suffix[m] != '\0') m++;
    if (m > n)
        return 0;
    return starts_with(s + n - m, suffix);
}

static void copy_upper(char *dst, int cap, const char *src)
{
    int i = 0;
    while (i < cap - 1 && src[i] != '\0') {
        char c = src[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        dst[i++] = c;
    }
    dst[i] = '\0';
}

static void append_dec(char *out, int *o, unsigned v)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    while (n > 0)
        out[(*o)++] = tmp[--n];
}

static void fmt_size(unsigned v, char *out)
{
    int o = 0;
    if (v >= 1024) {
        append_dec(out, &o, v / 1024);
        out[o++] = ' '; out[o++] = 'K'; out[o++] = 'O';
    } else {
        append_dec(out, &o, v);
        out[o++] = ' '; out[o++] = 'O';
    }
    out[o] = '\0';
}

static int expl_visible_rows(const struct window *w)
{
    int rows = (w->h - 64 - 36) / 20;
    if (rows > EXPL_ROWS) rows = EXPL_ROWS;
    if (rows < 1) rows = 1;
    return rows;
}

/* Two passes: count, clamp the page, fill. The VFS has no count call, and one
 * extra walk of a hundred names costs nothing next to a repaint. */
static void expl_scan(void)
{
    const char *pre = expl_prefix[expl_tab];
    int pl = 0;
    while (pre[pl] != '\0') pl++;
    struct wc_dirent de;
    int total = 0;

    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if ((int)de.namelen <= pl || !starts_with(de.name, pre))
            continue;
        total++;
    }
    expl_pages = (total + EXPL_ROWS - 1) / EXPL_ROWS;
    if (expl_pages < 1)
        expl_pages = 1;
    if (expl_page >= expl_pages)
        expl_page = expl_pages - 1;
    if (expl_page < 0)
        expl_page = 0;

    /* Collect, then sort by name. The VFS enumerates in store order - tmpfs
     * first, then the tar exactly as it was written - which is a stable order
     * but not one a person can scan. Explorer sorts; so does this. */
    int n = 0;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
        if ((int)de.namelen <= pl || !starts_with(de.name, pre))
            continue;
        if (n < EXPL_MAX) {
            copy_upper(expl_all[n], 56, de.name + pl);
            expl_all_size[n] = (unsigned)de.size;
            n++;
        }
    }
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (name_cmp(expl_all[i], expl_all[j]) > 0) {
                char tmp[56];
                for (int k = 0; k < 56; k++) tmp[k] = expl_all[i][k];
                for (int k = 0; k < 56; k++) expl_all[i][k] = expl_all[j][k];
                for (int k = 0; k < 56; k++) expl_all[j][k] = tmp[k];
                unsigned ts = expl_all_size[i];
                expl_all_size[i] = expl_all_size[j];
                expl_all_size[j] = ts;
            }
        }
    }

    expl_count = 0;
    for (int i = expl_page * EXPL_ROWS; i < n && expl_count < EXPL_ROWS; i++) {
        struct expl_row *r = &expl_rows[expl_count++];
        for (int k = 0; k < 56; k++) r->name[k] = expl_all[i][k];
        r->size = expl_all_size[i];
    }
}

static void expl_open(const char *full)
{
    char cmd[96];
    int n = 0;

    if (starts_with(full, "bin/")) {
        shell_exec_line(full + 4);
        serial_write("wm: explorer run ");
        serial_write(full + 4);
        serial_write("\n");
        return;
    }

    if (ends_with(full, ".zip")) {
        const char *u = "unzip /";
        while (*u) cmd[n++] = *u++;
        while (*full) cmd[n++] = *full++;
        const char *t = " /tmp";
        while (*t) cmd[n++] = *t++;
    } else {
        const char *verb = ends_with(full, ".bmp") ? "imgview /" : "view /";
        while (*verb) cmd[n++] = *verb++;
        while (*full) cmd[n++] = *full++;
    }
    cmd[n] = '\0';
    shell_exec_line(cmd);
    serial_write("wm: explorer exec ");
    serial_write(cmd);
    serial_write("\n");
}

static void draw_explorer_content(const struct window *w)
{
    int x = w->x;
    int y = w->y + TITLE_H;
    int mx = mouse_x();
    int my = mouse_y();

    expl_scan();

    gfx_text_ui(x + 16, y + 12, "Explorateur de fichiers", C_INK);

    /* Tabs. The active one is ink on white with an accent underline; the rest
     * are muted and transparent, which is how a file browser's tab strip reads. */
    for (int i = 0; i < EXPL_TABS; i++) {
        int tx = x + 14 + i * 56;
        int ty = y + 26;
        int hot = (mx >= tx && mx < tx + 52 && my >= ty && my < ty + 20);
        if (i == expl_tab)
            gfx_fill(tx, ty, 52, 20, gfx_rgb(0xE8, 0xF1, 0xFB));
        else if (hot)
            gfx_fill(tx, ty, 52, 20, gfx_rgb(0xF2, 0xF4, 0xF8));
        gfx_text_ui(tx + 8, ty + 3, expl_names[i],
                    i == expl_tab ? C_ACCENT_DEEP : C_MUTED);
        if (i == expl_tab)
            gfx_fill(tx, ty + 19, 52, 2, C_ACCENT);
    }
    gfx_fill(x + 1, y + 46, w->w - 2, 1, C_CHROME_EDGE);

    /* Address bar: the breadcrumb a user reads before the list. */
    int bar_y = y + 52;
    gfx_round_rect(x + 14, bar_y, w->w - 28, 22, 4, gfx_rgb(0xF7, 0xF9, 0xFC));
    gfx_frame(x + 14, bar_y, w->w - 28, 22, C_CHROME_EDGE);
    gfx_text_ui(x + 24, bar_y + 4, "Ce PC >", C_MUTED);
    gfx_text_ui(x + 92, bar_y + 4, expl_names[expl_tab], C_INK);

    int ly = y + 82;
    int vis = expl_visible_rows(w);

    if (expl_count == 0) {
        gfx_text_ui(x + 24, ly + 6, "Ce dossier est vide", C_MUTED);
        gfx_text_ui(x + 24, ly + 26, "Déposez un fichier ici", C_MUTED);
    }

    for (int i = 0; i < expl_count && i < vis; i++) {
        int ry = ly + i * 20;
        if (ry + 20 > w->y + w->h - 34)
            break;
        int hot = (mx >= x + 8 && mx < x + w->w - 8 && my >= ry && my < ry + 20);
        if (hot)
            gfx_fill(x + 8, ry, w->w - 16, 20, gfx_rgb(0xE8, 0xF1, 0xFB));
        icon_page(x + 16, ry + 3, 14);
        gfx_text_ui(x + 38, ry + 3, expl_rows[i].name, C_INK);
        char sz[16];
        fmt_size(expl_rows[i].size, sz);
        gfx_text_ui(x + w->w - 18 - gfx_text_ui_width(sz), ry + 3, sz, C_MUTED);
    }

    /* Pager. Two real buttons, not decoration: the archive does not fit on one
     * page of twelve rows once the test documents are in it. */
    int py = w->y + w->h - 30;
    int prev_on = expl_page > 0;
    int next_on = expl_page < expl_pages - 1;
    gfx_text_ui(x + 18, py, "< Préc",
                prev_on ? C_ACCENT_DEEP : gfx_rgb(0xB4, 0xBD, 0xC8));
    gfx_text_ui(x + w->w - 18 - gfx_text_ui_width("Suiv >"), py, "Suiv >",
                next_on ? C_ACCENT_DEEP : gfx_rgb(0xB4, 0xBD, 0xC8));

    char pg[24];
    int o = 0;
    const char *pword = "PAGE ";
    while (*pword) pg[o++] = *pword++;
    append_dec(pg, &o, (unsigned)(expl_page + 1));
    pg[o++] = '/';
    append_dec(pg, &o, (unsigned)expl_pages);
    pg[o] = '\0';
    gfx_text_ui(x + w->w / 2 - gfx_text_ui_width(pg) / 2, py + 4, pg, C_MUTED);
}

/* 1 = the press was the Explorer's, 0 = not in its body. */
static int explorer_click(const struct window *w, int mx, int my)
{
    int x = w->x;
    int y = w->y + TITLE_H;

    for (int i = 0; i < EXPL_TABS; i++) {
        int tx = x + 14 + i * 56;
        if (mx >= tx && mx < tx + 52 && my >= y + 26 && my < y + 46) {
            expl_tab = i;
            expl_page = 0;
            klog("wm: explorer tab %s", expl_names[i]);
            return 1;
        }
    }

    int ly = y + 82;
    int vis = expl_visible_rows(w);
    if (mx >= x + 8 && mx < x + w->w - 8 && my >= ly && my < ly + vis * 20) {
        int row = (my - ly) / 20;
        if (row >= 0 && row < expl_count) {
            char full[56];
            int n = 0;
            const char *pre = expl_prefix[expl_tab];
            while (*pre) full[n++] = *pre++;
            /* The row name is upper-cased for the font; the filesystem is
             * lower-case, so map back. Archive names are lower case by rule. */
            for (int i = 0; expl_rows[row].name[i] != '\0' && n < (int)sizeof full - 1; i++) {
                char c = expl_rows[row].name[i];
                if (c >= 'A' && c <= 'Z')
                    c = (char)(c - 'A' + 'a');
                full[n++] = c;
            }
            full[n] = '\0';
            expl_open(full);
            return 1;
        }
    }

    int py = w->y + w->h - 30;
    if (my >= py - 4 && my < py + 16) {
        if (mx < x + 90 && expl_page > 0) {
            expl_page--;
            klog("wm: explorer page %d", expl_page + 1);
            return 1;
        }
        if (mx > x + w->w - 90 && expl_page < expl_pages - 1) {
            expl_page++;
            klog("wm: explorer page %d", expl_page + 1);
            return 1;
        }
    }
    return 0;
}

/* --- Parametres --------------------------------------------------------
 * Not a fake panel: each row changes state the compositor reads on the next
 * frame. A wallpaper tile calls the same wall_set() the shortcut calls, an
 * accent dot writes the runtime palette every window draws with, and the
 * animation switch is the idle loop's own redraw condition - so the setting is
 * the behaviour, not a label about it. */
static int settings_click(const struct window *w, int mx, int my, int W, int H);

static void draw_settings_content(const struct window *w)
{
    int x = w->x;
    int y = w->y + TITLE_H;

    gfx_text_ui(x + 22, y + 14, "Personnalisation", C_INK);
    gfx_text_ui(x + 22, y + 36, "Apparence", C_MUTED);

    gfx_text_ui(x + 22, y + 66, "Fond d'écran", C_INK);

    int gx = x + 22, gy = y + 88, tw = 122, th = 62, gap = 10;
    for (int i = 1; i <= 3; i++) {
        int tx = gx + (i - 1) * (tw + gap);
        if (i == wall_style)
            gfx_round_rect(tx - 2, gy - 2, tw + 4, th + 4, 6, C_ACCENT);
        else
            gfx_round_rect(tx - 2, gy - 2, tw + 4, th + 4, 6, C_CHROME_EDGE);

        gfx_round_rect(tx, gy, tw, th, 4, gfx_rgb(0x0A, 0x2A, 0x55));
        if (i == 1) {
            gfx_fill(tx + tw / 2 - 18, gy + th / 2 - 18, 36, 36,
                     gfx_rgb(0x5F, 0xB4, 0xFF));
            gfx_fill(tx + tw / 2 - 8, gy + th / 2 - 8, 16, 16,
                     gfx_rgb(0xE6, 0xF6, 0xFF));
        } else if (i == 2) {
            gfx_fill(tx, gy + th / 2, tw, th / 2, gfx_rgb(0x10, 0x50, 0x60));
            gfx_fill(tx + tw / 3, gy + 12, tw / 3, th - 24,
                     gfx_rgb(0x30, 0xC8, 0xB4));
        } else {
            gfx_fill(tx + 8, gy + 8, tw - 16, th - 16, gfx_rgb(0x16, 0x24, 0x44));
            gfx_fill(tx + tw / 2 - 6, gy + th / 2 - 6, 12, 12,
                     gfx_rgb(0x9F, 0xC4, 0xFF));
        }
        gfx_text_ui(tx + 6, gy + th + 4, i == 1 ? "Bloom" : i == 2 ? "Aurore" : "Nuit",
                    i == wall_style ? C_ACCENT_DEEP : C_MUTED);
    }

    int ay = gy + th + 30;
    gfx_text_ui(x + 22, ay, "Couleur d'accent", C_INK);
    for (int i = 0; i < 4; i++) {
        int cx = x + 30 + i * 32, cy = ay + 32;
        uint32_t col = i == 0 ? gfx_rgb(0x00, 0x67, 0xC0)
                     : i == 1 ? gfx_rgb(0x10, 0x7C, 0x10)
                     : i == 2 ? gfx_rgb(0x71, 0x4C, 0xB0)
                              : gfx_rgb(0xC2, 0x4B, 0x0C);
        gfx_fill(cx - 9, cy - 9, 18, 18, col);
        if (accent_main == col)
            gfx_frame(cx - 11, cy - 11, 22, 22, C_INK);
    }

    int ty = ay + 72;
    gfx_text_ui(x + 22, ty, "Animations", C_INK);
    gfx_round_rect(x + w->w - 70, ty - 4, 44, 22, 11,
                   ui_anim ? C_ACCENT : gfx_rgb(0x9A, 0xA5, 0xB4));
    gfx_fill(x + w->w - 66 + (ui_anim ? 22 : 0), ty, 14, 14, C_WHITE);

    gfx_fill(x + 22, y + w->h - 46, w->w - 44, 1, C_CHROME_EDGE);
    gfx_text_ui(x + 22, y + w->h - 34, "WINDCLONE " WC_VERSION, C_MUTED);
    gfx_text_ui(x + w->w - 22 - gfx_text_ui_width("Noyau x86_64"), y + w->h - 34,
             "Noyau x86_64", C_MUTED);
}

static int settings_click(const struct window *w, int mx, int my, int W, int H)
{
    int x = w->x;
    int y = w->y + TITLE_H;
    int gx = x + 22, gy = y + 76, tw = 122, th = 62, gap = 10;

    for (int i = 1; i <= 3; i++) {
        int tx = gx + (i - 1) * (tw + gap);
        if (mx >= tx && mx < tx + tw && my >= gy && my < gy + th) {
            wall_set(i, W, H);
            return 1;
        }
    }

    int ay = gy + th + 28;
    for (int i = 0; i < 4; i++) {
        int cx = x + 30 + i * 32, cy = ay + 20;
        int dx = mx - cx, dy = my - cy;
        if (dx * dx + dy * dy <= 144) {
            accent_set(i);
            return 1;
        }
    }

    int ty = ay + 52;
    if (mx >= x + w->w - 76 && mx < x + w->w - 20 &&
        my >= ty - 8 && my < ty + 22) {
        ui_anim = !ui_anim;
        klog("wm: animations %s", ui_anim ? "on" : "off");
        return 1;
    }
    return 0;
}

static void draw_window(const struct window *w, int front)
{
    int mx = mouse_x();
    int my = mouse_y();
    int console = (w->kind == WIN_TERM || w->kind == WIN_PROGRAM);
    uint32_t border = console ? gfx_rgb(0x2B, 0x36, 0x48) : C_CHROME_EDGE;

    /* Shadow only when there is room behind the window: a maximised one
     * has no behind, and the extra pixels would poke into the taskbar. It is a
     * blend, not a navy slab, so it reads as a soft drop over the wallpaper the
     * way an overlapping window does on the desktop people actually use. */
    if (!w->max)
        gfx_blend_rect(w->x + 5, w->y + 6, w->w, w->h, C_BLACK, A_SHADOW);

    /* Windows 11 corners: a rounded body with a one-pixel edge that follows the
     * round, and a title strip whose top corners match. A maximised window gets
     * r = 0, which every one of these primitives already treats as a plain fill,
     * so a full-screen window keeps its square edges without a single special
     * case in the drawing code. */
    int r = w->max ? 0 : WIN_RADIUS;
    gfx_round_rect(w->x, w->y, w->w, w->h, r, border);
    gfx_round_rect(w->x + 1, w->y + 1, w->w - 2, w->h - 2, r ? r - 1 : 0,
                   console ? C_CONSOLE : C_BODY);
    uint32_t cap_bg = console ? gfx_rgb(0x1B, 0x20, 0x28)
                     : front ? C_TITLE_HOT : C_TITLE;
    gfx_round_top(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, r ? r - 1 : 0,
                  cap_bg);
    gfx_fill(w->x + 1, w->y + r + 1, 3, TITLE_H - r - 2,
             front ? C_ACCENT : gfx_rgb(0x47, 0x55, 0x69));

    /* Caption in the 8x8 cut at 100%: the size Windows draws a title at, and
     * the one where a 5x7 doubled stops being legible against a dark strip. */
    gfx_text_ui(w->x + 16, w->y + 9, w->title, console ? C_WHITE : C_INK);
    for (int btn = BTN_MIN; btn <= BTN_CLOSE; btn++)
        draw_title_button(w, btn,
                          title_button_at(w, mx, my) == btn && front);

    /* The body is clipped to the window, not just to the frame's damage box.
     * A program's surface is a 62-column grid and a window can be resized to
     * 200 px wide: without this the text ran out of its own window and landed
     * on whatever was beside it. The clip is the compositor's, narrowed for
     * the body and put back afterwards, so a partial repaint still works. */
    int qx, qy, qw, qh;
    gfx_get_clip(&qx, &qy, &qw, &qh);
    int bx0 = w->x + 1, by0 = w->y + TITLE_H;
    int bx1 = w->x + w->w - 1, by1 = w->y + w->h - 1;
    if (bx0 < qx) bx0 = qx;
    if (by0 < qy) by0 = qy;
    if (bx1 > qx + qw) bx1 = qx + qw;
    if (by1 > qy + qh) by1 = qy + qh;
    gfx_set_clip(bx0, by0, bx1 - bx0, by1 - by0);

    if (w->kind == WIN_STATUS)
        draw_status_content(w);
    else if (w->kind == WIN_TRASH)
        draw_trash_content(w);
    else if (w->kind == WIN_EXPLORER)
        draw_explorer_content(w);
    else if (w->kind == WIN_SETTINGS)
        draw_settings_content(w);
    else if (w->kind == WIN_PROGRAM)
        shell_program_draw(w->slot, w->x + 14, w->y + TITLE_H + 12, w->w - 28);
    else
        shell_draw(w->x + 14, w->y + TITLE_H + 12, w->w - 28);

    gfx_set_clip(qx, qy, qw, qh);
}

/* --- start menu -------------------------------------------------------- */

#define MENU_W        460        /* Windows 11 opens a wide panel, not a strip */
#define MENU_HEADER_H 44
#define MENU_ITEM_H   19
#define MENU_FOOTER_H 24
#define MENU_GAP      6          /* air between the panel and the taskbar */
#define MENU_TILE_W   140
#define MENU_TILE_H   74
#define MENU_GRID_GAP 10
#define MENU_PINS     5          /* apps in the pinned grid */
#define MENU_BTN_H    28
#define MENU_MAX      40         /* rows the array can hold; menu_scan() also
                                  * caps that by what the screen has room for.
                                  * It has to stay above the number of programs
                                  * in /bin: tools/local-test.sh requires a row
                                  * for every USER_BINS entry and `hidden 0`, so
                                  * a menu that quietly drops a program is a
                                  * failing test rather than a silent one.
                                  * v0.1.68 added /bin/fault (33 programs), so
                                  * the row height went from 20 to 19 px: at 768
                                  * lines that is 34 reachable rows instead of
                                  * 32, and the array ceiling stays well above
                                  * both. menu_scan() still never draws more than
                                  * the screen can reach, and this bound only
                                  * sizes the array. */
#define MENU_NAME_MAX 24

/* Not a list written in this file: every row is a /bin entry of the initrd,
 * read back through the VFS each time the panel opens. Add a program to the
 * archive and it is launchable with the mouse without a line of desktop code
 * changing — which is the only honest meaning of "a launcher for programs
 * from the initrd". A hardcoded menu would be a screenshot of one. */
static char menu_names[MENU_MAX][MENU_NAME_MAX];
static int menu_count;    /* rows that hold a program */
static int menu_hidden;   /* entries /bin has no row for */
static int menu_open;
static int menu_all;      /* 0 = pinned apps, 1 = the /bin list in two columns */

/* The pinned grid. Each tile is an action, not a program name: four windows
 * the desktop already owns and the calculator, which runs in the terminal. */
static const struct {
    const char *label;
    int win;
    const char *program;   /* NULL for a desktop window */
} menu_pins[MENU_PINS] = {
    { "Calculatrice", WIN_PROGRAM, "calc" },
    { "Explorateur",  WIN_EXPLORER, NULL },
    { "Paramètres",   WIN_SETTINGS, NULL },
    { "Corbeille",    WIN_TRASH,    NULL },
    { "Terminal",     WIN_TERM,     NULL },
};

/* Archive names come from initrd.c with no leading slash: "bin/hello",
 * "etc/motd". Only files under bin/ are programs. */
static int menu_is_program(const char *name)
{
    const char *p = "bin/";
    for (int i = 0; p[i] != '\0'; i++)
        if (name[i] != p[i])
            return 0;
    return name[4] != '\0';
}

static void menu_scan(int H)
{
    /* Rows the screen can actually hold, the header, the action row, the
     * footer and the taskbar subtracted. A menu that overflowed the desktop
     * would put its last programs where no click can reach them, and a
     * launcher that quietly loses programs is worse than one that says so in
     * the footer. */
    /* Two columns in the all-apps view, so the screen holds twice the rows -
     * still capped by what a click can reach, never by what is convenient. */
    int room = (H - TASKBAR_H - MENU_GAP - MENU_HEADER_H - MENU_FOOTER_H
                - MENU_BTN_H - 8) / MENU_ITEM_H;
    room *= 2;
    if (room > MENU_MAX)
        room = MENU_MAX;
    if (room < 0)
        room = 0;

    menu_count = 0;
    menu_hidden = 0;

    for (uint64_t i = 0; ; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0)
            break;                     /* past the last entry: that is the end */
        if (!menu_is_program(de.name))
            continue;

        const char *base = de.name + 4;
        int l = 0;
        while (base[l] != '\0')
            l++;
        /* A name with no room in a row stays out rather than being truncated
         * into a name that does not exist: a menu that lies about what it
         * will launch is worse than one that admits it is missing something. */
        if (l >= MENU_NAME_MAX || menu_count >= room) {
            menu_hidden++;
            continue;
        }
        for (int k = 0; k <= l; k++)
            menu_names[menu_count][k] = base[k];
        menu_count++;
    }

    /* Alphabetical, like every start menu: the archive order is real but it
     * is not a reading order, and a launcher is read. */
    for (int i = 0; i < menu_count; i++) {
        for (int j = i + 1; j < menu_count; j++) {
            if (name_cmp(menu_names[i], menu_names[j]) > 0) {
                char tmp[MENU_NAME_MAX];
                for (int k = 0; k < MENU_NAME_MAX; k++) tmp[k] = menu_names[i][k];
                for (int k = 0; k < MENU_NAME_MAX; k++) menu_names[i][k] = menu_names[j][k];
                for (int k = 0; k < MENU_NAME_MAX; k++) menu_names[j][k] = tmp[k];
            }
        }
    }

    /* One line per program, now that the order is final: the log's row
     * index has to be the row a click will hit. Emitted before the sort, it
     * named a different program than the one at that y - the menu test
     * clicked hello's old index and launched whatever had moved there. */
    for (int i = 0; i < menu_count; i++) {
        serial_write("wm: menu row ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(menu_names[i]);
        serial_write("\n");
    }

    /* Both halves of the number, so a test can prove the panel showed the
     * whole of /bin rather than the part that was convenient to draw. */
    serial_write("wm: menu rows ");
    serial_write_dec((uint64_t)menu_count);
    serial_write(", hidden ");
    serial_write_dec((uint64_t)menu_hidden);
    serial_write("\n");
}

/* The panel grows upward from the button it came from. Drawing and hit
 * testing both go through these two helpers, so a row can never be clickable
 * somewhere other than where it is painted. */
static int menu_rows_per_col(void)
{
    return (menu_count + 1) / 2;
}

static int menu_height(void)
{
    if (menu_all)
        return MENU_HEADER_H + menu_rows_per_col() * MENU_ITEM_H + 8
               + MENU_BTN_H + MENU_FOOTER_H;
    return MENU_HEADER_H + 2 * MENU_TILE_H + MENU_GRID_GAP + 10
           + 2 * MENU_BTN_H + MENU_FOOTER_H;
}

static int menu_top(int H)
{
    return H - TASKBAR_H - menu_height() - MENU_GAP;
}

/* The panel hangs centred over the centred icon group, the way the Windows 11
 * menu hangs over its Start button. One helper, because drawing and hit
 * testing must not be two opinions about where the panel is. */
static int menu_left(int W)
{
    int x = (W - MENU_W) / 2;
    return x < 8 ? 8 : x;
}

/* What the pointer is over: -2 outside the panel, -1 chrome, 100 the all-apps
 * button, 101 back, 102 show desktop, 200+i a pinned tile, 300+i a /bin row.
 * Drawing and hit testing share this one function, so a tile can never be
 * clickable somewhere other than where it is painted. */
enum { MH_OUT = -2, MH_IN = -1, MH_ALL = 100, MH_BACK, MH_SHOW,
       MH_PIN = 200, MH_ROW = 300 };

static int menu_pin_x(int left, int i)
{
    return left + 10 + (i % 3) * (MENU_TILE_W + MENU_GRID_GAP);
}

static int menu_pin_y(int top, int i)
{
    return top + MENU_HEADER_H + (i / 3) * (MENU_TILE_H + MENU_GRID_GAP);
}

static int menu_btn_y(int top)
{
    return top + MENU_HEADER_H + 2 * MENU_TILE_H + MENU_GRID_GAP + 10;
}

static int menu_hit(int mx, int my, int W, int H)
{
    int top = menu_top(H);
    int left = menu_left(W);
    if (mx < left || mx >= left + MENU_W ||
        my < top || my >= top + menu_height())
        return MH_OUT;

    if (menu_all) {
        if (my < top + MENU_HEADER_H)
            return mx < left + 110 ? MH_BACK : MH_IN;
        int per = menu_rows_per_col();
        int col = mx < left + MENU_W / 2 ? 0 : 1;
        int ry = my - (top + MENU_HEADER_H);
        int row = ry / MENU_ITEM_H;
        if (ry >= 0 && row < per) {
            int idx = col * per + row;
            if (idx < menu_count)
                return MH_ROW + idx;
        }
        int sy = top + MENU_HEADER_H + per * MENU_ITEM_H + 8;
        if (my >= sy && my < sy + MENU_BTN_H)
            return MH_SHOW;
        return MH_IN;
    }

    for (int i = 0; i < MENU_PINS; i++) {
        int tx = menu_pin_x(left, i), ty = menu_pin_y(top, i);
        if (mx >= tx && mx < tx + MENU_TILE_W &&
            my >= ty && my < ty + MENU_TILE_H)
            return MH_PIN + i;
    }
    int by = menu_btn_y(top);
    if (my >= by && my < by + MENU_BTN_H)
        return MH_ALL;
    if (my >= by + MENU_BTN_H && my < by + 2 * MENU_BTN_H)
        return MH_SHOW;
    return MH_IN;
}

/* The 5x7 font takes strings, not numbers, so a count has to be spelled into
 * a buffer before it can be drawn. Returns the new length. */
static int append_num(char *line, int n, int cap, int v)
{
    char digits[8];
    int d = 0;
    do {
        digits[d++] = (char)('0' + (v % 10));
        v /= 10;
    } while (v != 0 && d < (int)sizeof digits);
    while (d > 0 && n < cap - 1)
        line[n++] = digits[--d];
    return n;
}

static int append_text(char *line, int n, int cap, const char *s)
{
    for (int i = 0; s[i] != '\0' && n < cap - 1; i++)
        line[n++] = s[i];
    return n;
}

static void menu_capitalise(const char *src, char *dst, int cap)
{
    int k = 0;
    while (src[k] != '\0' && k < cap - 1) {
        dst[k] = src[k];
        k++;
    }
    dst[k] = '\0';
    if (dst[0] >= 'a' && dst[0] <= 'z')
        dst[0] = (char)(dst[0] - 'a' + 'A');
}

static void draw_menu(int W, int H)
{
    int top = menu_top(H);
    int hot = menu_hit(mouse_x(), mouse_y(), W, H);
    /* Slid in from above/left: the panel is drawn `menu_paint_slide` px left of
     * its settled position and the clip takes care of the rest; hit testing
     * keeps using menu_left()/menu_top(), the settled place. */
    int x = menu_left(W) - menu_paint_slide;
    int h = menu_height();

    gfx_blend_rect(x + 8, top + 10, MENU_W, h, C_BLACK, 40);
    gfx_round_rect(x, top, MENU_W, h, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, top + 1, MENU_W - 2, h - 2,
                   WIN_RADIUS - 1, gfx_rgb(0xF2, 0xF4, 0xF8));

    draw_logo(x + 16, top + 14, 8, 3, C_ACCENT_DEEP);

    /* The logo is 24 px wide; the title starts clear of it, not under it. */

    if (menu_all) {
        gfx_text_ui(x + 48, top + 14, "< Retour",
                    hot == MH_BACK ? C_ACCENT_DEEP : C_INK);
        gfx_text_ui(x + MENU_W - 16 - gfx_text_ui_width("Applications"),
                    top + 14, "Applications", C_MUTED);

        int per = menu_rows_per_col();
        for (int i = 0; i < menu_count; i++) {
            int col = i / per, row = i % per;
            int rx = x + 10 + col * (MENU_W / 2 + 4);
            int ry = top + MENU_HEADER_H + row * MENU_ITEM_H;
            if (hot == MH_ROW + i)
                gfx_round_rect(rx - 4, ry, MENU_W / 2 - 4, MENU_ITEM_H - 1, 4,
                               C_HOVER);
            char label[MENU_NAME_MAX];
            menu_capitalise(menu_names[i], label, MENU_NAME_MAX);
            gfx_text_ui(rx + 4, ry + 3, label, C_INK);
        }

        int sy = top + MENU_HEADER_H + per * MENU_ITEM_H + 8;
        gfx_fill(x + 10, sy - 4, MENU_W - 20, 1, C_CHROME_EDGE);
        if (hot == MH_SHOW)
            gfx_round_rect(x + 6, sy, MENU_W - 12, MENU_BTN_H, 4, C_HOVER);
        gfx_text_ui(x + 16, sy + 6, "Afficher le bureau", C_INK);

        char line[48];
        int n = append_num(line, 0, (int)sizeof line, menu_count);
        n = append_text(line, n, (int)sizeof line, " programmes");
        if (menu_hidden > 0) {
            n = append_text(line, n, (int)sizeof line, "  +");
            n = append_num(line, n, (int)sizeof line, menu_hidden);
            n = append_text(line, n, (int)sizeof line, " cachés");
        }
        line[n] = '\0';
        gfx_text_ui(x + 16, top + h - MENU_FOOTER_H + 4, line, C_MUTED);
        return;
    }

    gfx_text_ui(x + 48, top + 14, "Épinglé", C_INK);

    for (int i = 0; i < MENU_PINS; i++) {
        int tx = menu_pin_x(x, i), ty = menu_pin_y(top, i);
        if (hot == MH_PIN + i)
            gfx_round_rect(tx, ty, MENU_TILE_W, MENU_TILE_H, 6, C_HOVER);
        int id = menu_pins[i].win;
        if (menu_pins[i].program != NULL) {
            /* A calculator, not the generic program square: a rounded body,
             * a pale display and a 3x3 keypad. */
            int ix = tx + MENU_TILE_W / 2 - 18, iy = ty + 12;
            gfx_round_rect(ix, iy, 36, 36, 7, C_ACCENT_DEEP);
            gfx_round_rect(ix + 6, iy + 5, 24, 9, 2, gfx_rgb(0xE8, 0xF6, 0xFF));
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    gfx_round_rect(ix + 7 + c * 8, iy + 18 + r * 6, 5, 4, 1,
                                   C_WHITE);
        } else {
            draw_window_icon(id, tx + MENU_TILE_W / 2 - 18, ty + 12, 36);
        }
        const char *lab = menu_pins[i].label;
        gfx_text_ui(tx + (MENU_TILE_W - gfx_text_ui_width(lab)) / 2,
                    ty + 54, lab, C_INK);
    }

    int by = menu_btn_y(top);
    gfx_fill(x + 10, by - 6, MENU_W - 20, 1, C_CHROME_EDGE);
    if (hot == MH_ALL)
        gfx_round_rect(x + 6, by, MENU_W - 12, MENU_BTN_H, 4, C_HOVER);
    gfx_text_ui(x + 16, by + 6, "Toutes les applications", C_INK);
    gfx_text_ui(x + MENU_W - 26, by + 6, ">", C_MUTED);

    if (hot == MH_SHOW)
        gfx_round_rect(x + 6, by + MENU_BTN_H, MENU_W - 12, MENU_BTN_H, 4,
                       C_HOVER);
    gfx_text_ui(x + 16, by + MENU_BTN_H + 6, "Afficher le bureau", C_INK);

    gfx_text_ui(x + 16, top + h - MENU_FOOTER_H + 4,
                "WindClone " WC_VERSION, C_MUTED);
}

/* --- the window switcher (Alt+Tab) -------------------------------------
 * A held Alt and a Tab are the second thing every user of the desktop this one
 * follows tries, after clicking a window. The overlay is part of the answer,
 * not decoration: with two windows a blind toggle would do, and with five a
 * user needs to see which one is about to take the keyboard before letting go
 * of Alt. The list is frozen on the first Tab (the z-order at that moment) so
 * repeated Tabs walk a stable ring instead of chasing windows that re-order
 * themselves as they are chosen.
 */
static int sw_open;
static int sw_sel;
static int sw_n;
static int sw_ids[WIN_TOTAL];
static int prev_sw_open;

#define SW_W     360
#define SW_ROW   30
#define SW_PAD   12
#define SW_HEAD  24
#define SW_ROWS  6      /* more windows than this scroll around the choice */

static void draw_switcher(int W, int H)
{
    if (!sw_open || sw_n < 2)
        return;

    int rows = sw_n > SW_ROWS ? SW_ROWS : sw_n;
    int first = sw_sel >= rows ? sw_sel - rows + 1 : 0;
    int ph = SW_PAD + SW_HEAD + rows * SW_ROW + SW_PAD;
    int x = (W - SW_W) / 2;
    int y = (H - TASKBAR_H - ph) / 2;

    gfx_blend_rect(x + 8, y + 10, SW_W, ph, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, SW_W, ph, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, SW_W - 2, ph - 2,
                   WIN_RADIUS - 1, C_BODY);

    gfx_text_ui(x + 16, y + SW_PAD - 3, "Fenêtres", C_MUTED);

    for (int i = first; i < first + rows; i++) {
        struct window *w = &wins[sw_ids[i]];
        int ry = y + SW_PAD + SW_HEAD + (i - first) * SW_ROW;
        int sel = (i == sw_sel);

        if (sel) {
            gfx_round_rect(x + 8, ry, SW_W - 16, SW_ROW - 4, 4, C_ACCENT_DEEP);
            gfx_round_rect(x + 9, ry + 1, SW_W - 18, SW_ROW - 6, 3, C_ACCENT);
        }
        /* A small tile stands in for the window's own icon: every window kind
         * this desktop has is a panel, and a white square on the accent is
         * enough to tell rows apart at a glance without inventing per-program
         * artwork for programs the kernel has never heard of. */
        gfx_fill(x + 20, ry + 7, 12, 12, sel ? C_WHITE : C_ACCENT_DEEP);
        gfx_text_ui(x + 42, ry + 4, w->title, sel ? C_WHITE : C_INK);
    }

}

#define TB_BTN 44
#define TB_GAP 2

/* v0.1.74: Windows 11 centres its icons. The Start button is part of the same
 * centred group, so opening a window shifts the group by half a button - the
 * behaviour the real bar has - and the hit test asks the same helper for the
 * geometry the drawing used, never a second copy of the arithmetic. */
static int taskbar_open_count(void)
{
    int n = 0;
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open)
            n++;
    return n;
}

static int taskbar_group_x(int W)
{
    int n = taskbar_open_count();
    int group = TB_BTN * (n + 1) + TB_GAP * n;
    int x = (W - group) / 2;
    if (x < 8) x = 8;

    /* The group moves whenever a window opens or closes. One line on the
     * change lets the QEMU harness click the Start button where it is instead
     * of where a 2-window desktop put it - a test that hardcodes a centred
     * bar's pixel is a test that fails the first time a window opens. */
    static int logged_x = -1;
    if (x != logged_x) {
        logged_x = x;
        serial_write("wm: start x ");
        serial_write_dec((uint64_t)x);
        serial_write("\n");
    }
    return x;
}

static void draw_taskbar(int W, int H)
{
    int y = H - TASKBAR_H;
    int mx = mouse_x();
    int my = mouse_y();

    /* Windows 11 light bar: nearly opaque, one hairline on top, no accent
     * stripe across the whole width. The wallpaper still reaches it through
     * the acrylic alpha, which is the difference between a bar and a slab. */
    gfx_blend_rect(0, y, W, TASKBAR_H, C_TASKBAR, 238);
    gfx_fill(0, y, W, 1, C_CHROME_EDGE);

    int x = taskbar_group_x(W);

    int start_hot = (mx >= x && mx < x + TB_BTN && my >= y && my < H);
    if (menu_open || start_hot)
        gfx_round_rect(x + 4, y + 4, TB_BTN - 8, TB_BTN - 6, 6, C_HOVER);
    draw_logo(x + 11, y + 11, 10, 2, C_ACCENT_DEEP);
    x += TB_BTN + TB_GAP;

    for (int id = 0; id < WIN_TOTAL; id++) {
        struct window *w = &wins[id];
        if (!w->open)
            continue;

        int hot = (mx >= x && mx < x + TB_BTN && my >= y && my < H);
        if (hot)
            gfx_round_rect(x + 2, y + 4, TB_BTN - 4, TB_BTN - 6, 6, C_HOVER);

        draw_window_icon(id, x + 7, y + 6, 30);

        /* A running window gets a short grey dash; the focused one gets the
         * accent and a longer dash - Windows 11's own running indicator. */
        int cx = x + TB_BTN / 2;
        int active = !w->min && id == focused();
        if (active)
            gfx_round_rect(cx - 8, y + 39, 16, 3, 2, C_ACCENT);
        else
            gfx_fill(cx - 3, y + 39, 6, 3, gfx_rgb(0x8A, 0x97, 0xA8));

        x += TB_BTN + TB_GAP;
    }

    /* The tray clock is the CMOS time, read fresh, not a string that was true
     * the day the desktop was written. When the chip does not answer the tray
     * shows dashes - a clock with nothing behind it is not allowed to invent
     * 12:00 and wear it as if it were the hour. */
    int hh, mm;
    rtc_now(&hh, &mm, 0);
    char clk[6];
    if (hh >= 0 && mm >= 0) {
        clk[0] = (char)('0' + hh / 10); clk[1] = (char)('0' + hh % 10);
        clk[2] = ':';
        clk[3] = (char)('0' + mm / 10); clk[4] = (char)('0' + mm % 10);
    } else {
        clk[0] = clk[1] = clk[3] = clk[4] = '-'; clk[2] = ':';
    }
    clk[5] = '\0';
    gfx_text_ui(W - 14 - gfx_text_ui_width(clk), y + 6, clk, C_INK);

    int dd, mo, yy;
    rtc_date(&dd, &mo, &yy);
    if (dd > 0 && mo > 0) {
        char date[12];
        int n = 0;
        date[n++] = (char)('0' + dd / 10); date[n++] = (char)('0' + dd % 10);
        date[n++] = '/';
        date[n++] = (char)('0' + mo / 10); date[n++] = (char)('0' + mo % 10);
        date[n++] = '/';
        date[n++] = (char)('0' + yy / 1000); date[n++] = (char)('0' + (yy / 100) % 10);
        date[n++] = (char)('0' + (yy / 10) % 10); date[n++] = (char)('0' + yy % 10);
        date[n] = '\0';
        gfx_text_ui(W - 14 - gfx_text_ui_width(date), y + 23, date, C_MUTED);
    }
}

/* --- the taskbar calendar (v0.1.72) ------------------------------------
 *
 * The tray has shown the chip's time since v0.1.24; this is what a click on it
 * opens. Windows puts a month grid there, and so does this: the month the clock
 * reports, a Monday-first week like the French calendar, the day numbers of
 * that exact month, and today filled in. Everything is read from the RTC at
 * paint time - there is no stored copy of a date that could be yesterday's -
 * and the grid's shape comes from rtc_month_days(), so February 2027 cannot be
 * drawn with thirty days.
 *
 * The flyout follows the start menu's rule: it owns the press while it is open,
 * a click outside dismisses it and stops there, and it never coexists with
 * another panel. The two differences are deliberate: a click on the clock
 * closes it (the same click that opened it), and a system key dismisses it,
 * because a shortcut acts somewhere else on the desktop.
 */
#define CAL_W     224        /* seven 26 px cells plus 21 px of air either side */
#define CAL_H     224
#define CAL_GAP   2          /* air between the panel and the taskbar        */
#define CAL_CELL  26
#define CAL_ROW   23

static int cal_open;
static int prev_cal_open;    /* last frame's state, for the structural repaint */
static int cal_minute = -1;  /* the minute the panel last painted, -1 = none   */

/* French month names, because the messages on this desktop are French. The
 * font is uppercase-only, which is not a shortcut here: a calendar header in
 * capitals is how a calendar header looks. */
static const char *const cal_months[12] = {
    "JANVIER", "FEVRIER", "MARS", "AVRIL", "MAI", "JUIN",
    "JUILLET", "AOUT", "septembre", "octobre", "novembre", "DECEMBRE"
};
/* Two letters each, Monday first: L(undi) M(ardi) M(ercredi) J(eudi) V(endredi)
 * S(amedi) D(imanche). The repeated M is the French calendar's own ambiguity,
 * not a mistake, and a full word would not fit a 26 px cell. */
static const char *const cal_days[7] = {
    "LU", "MA", "ME", "JE", "VE", "SA", "DI"
};

/* Drawing and hit-testing both use the settled rectangle, so a panel cannot be
 * clickable somewhere other than where it is painted. It hangs from the right
 * edge, above the clock that owns it, clear of the taskbar. */
static void cal_rect(int W, int H, int *x, int *y)
{
    *x = W - CAL_W - 12;
    *y = H - TASKBAR_H - CAL_H - CAL_GAP;
}

static int cal_at(int mx, int my, int W, int H)
{
    int x, y;
    cal_rect(W, H, &x, &y);
    return mx >= x && mx < x + CAL_W && my >= y && my < y + CAL_H;
}

/* The clock's own hotspot in the taskbar. It starts clear of the version string
 * (which ends 82 px from the right edge) and stops 8 px short of the screen, so
 * the last thing in the tray is clickable and nothing else is. */
static int cal_clock_at(int mx, int my, int W, int H)
{
    return mx >= W - 118 && mx < W - 8 && my >= H - TASKBAR_H && my < H;
}

/* Which column a day falls in, 0 = Monday. The chip counts Sunday first and
 * the panel draws Monday first, and this is the only place that converts, so
 * the drawing, the log line and the test's own arithmetic speak one column. */
static int cal_col(int year, int month, int day)
{
    int wd = rtc_weekday(year, month, day);
    return wd < 0 ? -1 : (wd + 6) % 7;
}

static void cal_open_panel(void)
{
    int d, mo, year;

    cal_open = 1;
    cal_minute = -1;             /* the first frame has every pixel to draw */

    if (!rtc_today(&d, &mo, &year)) {
        /* A dead clock is not a date. Say so once and draw the panel without a
         * grid rather than inventing a month and a weekday to fill it. */
        klog("wm: calendar opened without a clock");
        return;
    }

    /* One line with every number the panel is about to draw. The test computes
     * the day count and the first column itself and requires them to match, so
     * "the calendar is right" is a claim about the grid, not about a title. */
    serial_write("wm: calendar opened ");
    serial_write_dec((uint64_t)mo);
    serial_write("/");
    serial_write_dec((uint64_t)year);
    serial_write(", ");
    serial_write_dec((uint64_t)rtc_month_days(year, mo));
    serial_write(" days, column ");
    serial_write_dec((uint64_t)cal_col(year, mo, 1));
    serial_write(", today ");
    serial_write_dec((uint64_t)d);
    serial_write("\n");
}

/* Closing is idempotent: a shortcut that dismisses a panel which is not open
 * must not write a line pretending it was. */
static void cal_close_panel(void)
{
    if (!cal_open)
        return;
    cal_open = 0;
    klog("wm: calendar closed");
}

static void draw_calendar(int W, int H)
{
    int x, y;
    cal_rect(W, H, &x, &y);

    int d = -1, mo = -1, year = 0;
    int has_date = rtc_today(&d, &mo, &year);

    /* The same glass, corners and shadow as every other panel on this desktop:
     * a flyout that did not read as the same system would be a second design
     * language on one screen. */
    gfx_blend_rect(x + 8, y + 10, CAL_W, CAL_H, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, CAL_W, CAL_H, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, CAL_W - 2, CAL_H - 2, WIN_RADIUS - 1, C_BODY);

    char line[40];
    int n = 0;
    if (has_date) {
        for (const char *p = cal_months[mo - 1]; *p != '\0' && n < 20; p++)
            line[n++] = *p;
        line[n++] = ' ';
        n = append_num(line, n, (int)sizeof line, year);
    } else {
        n = append_text(line, 0, (int)sizeof line, "PAS D'HORLOGE");
    }
    line[n] = '\0';
    gfx_text_ui(x + (CAL_W - gfx_text_ui_width(line)) / 2, y + 8, line, C_INK);

    /* The time, fresh from the chip, large enough to be the thing a user
     * glanced at the tray for. Seconds move, so the panel is damaged on a
     * minute change (see the frame's damage pass) rather than left frozen at
     * the minute it opened. */
    int hh, mm, ss;
    rtc_now(&hh, &mm, &ss);
    char tm[10];
    if (hh >= 0 && mm >= 0 && ss >= 0) {
        tm[0] = (char)('0' + hh / 10); tm[1] = (char)('0' + hh % 10); tm[2] = ':';
        tm[3] = (char)('0' + mm / 10); tm[4] = (char)('0' + mm % 10); tm[5] = ':';
        tm[6] = (char)('0' + ss / 10); tm[7] = (char)('0' + ss % 10); tm[8] = '\0';
        cal_minute = hh * 60 + mm;
    } else {
        for (int i = 0; i < 8; i++)
            tm[i] = '-';
        tm[2] = tm[5] = ':';
        tm[8] = '\0';
        cal_minute = -1;
    }
    gfx_text(x + (CAL_W - gfx_text_width(tm, 2)) / 2, y + 28, tm, C_INK, 2);

    /* The full date under the time: the weekday the month grid implies, spelled
     * out, and the dd/mm/yyyy a French user reads. */
    if (has_date) {
        static const char *const shortdays[7] = {
            "DIM", "LUN", "MAR", "MER", "JEU", "VEN", "SAM"
        };
        int wd = rtc_weekday(year, mo, d);
        n = 0;
        if (wd >= 0) {
            n = append_text(line, 0, (int)sizeof line, shortdays[wd]);
            line[n++] = ' ';
        }
        /* dd/mm/yyyy, the order the messages and the person reading them are
         * in. The chip's fields are day, month, year and so is this line; a
         * US-shaped 08/21/2026 would be the one American spelling on the
         * desktop. */
        line[n++] = (char)('0' + d / 10);  line[n++] = (char)('0' + d % 10);
        line[n++] = '/';
        line[n++] = (char)('0' + mo / 10); line[n++] = (char)('0' + mo % 10);
        line[n++] = '/';
        line[n++] = (char)('0' + year / 1000);
        line[n++] = (char)('0' + (year / 100) % 10);
        line[n++] = (char)('0' + (year / 10) % 10);
        line[n++] = (char)('0' + year % 10);
        line[n] = '\0';
        gfx_text_ui(x + (CAL_W - gfx_text_ui_width(line)) / 2, y + 44, line,
                 C_MUTED);
    }

    gfx_fill(x + 12, y + 64, CAL_W - 24, 1, C_CHROME_EDGE);

    int gx = x + (CAL_W - 7 * CAL_CELL) / 2;
    for (int c = 0; c < 7; c++)
        gfx_text_ui(gx + c * CAL_CELL +
                     (CAL_CELL - gfx_text_ui_width(cal_days[c])) / 2,
                 y + 68, cal_days[c], C_MUTED);

    if (!has_date)
        return;

    int days = rtc_month_days(year, mo);
    int col = cal_col(year, mo, 1);
    for (int day = 1; day <= days; day++) {
        int idx = col + day - 1;
        int cx = gx + (idx % 7) * CAL_CELL;
        int cy = y + 84 + (idx / 7) * CAL_ROW;

        if (day == d) {
            gfx_round_rect(cx + 2, cy + 1, CAL_CELL - 4, 20, 4, C_ACCENT_DEEP);
            gfx_round_rect(cx + 3, cy + 2, CAL_CELL - 6, 18, 3, C_ACCENT);
        }

        char num[3];
        int nn = append_num(num, 0, (int)sizeof num, day);
        num[nn] = '\0';
        gfx_text_ui(cx + (CAL_CELL - gfx_text_ui_width(num)) / 2, cy + 4, num,
                 day == d ? C_WHITE : C_INK);
    }
}

/* --- the parts a right click reaches (v0.1.73) -------------------------
 *
 * Windows puts two gestures on the second button: a desktop menu for the
 * things that act on the screen itself, and a window menu that is the title
 * bar's buttons in words. Both are one small panel here, because they differ
 * only in their rows and the action a row runs - the painting, the hit test
 * and the dismissal are the same code. */

#define CTX_W      200
#define CTX_ROW    22
#define CTX_PAD    4

enum { CTX_DESKTOP, CTX_TITLE };

static int ctx_open, prev_ctx_open;
static int ctx_kind, ctx_win;
static int ctx_x, ctx_y;

/* Closing is idempotent, for the same reason the calendar's is: a shortcut
 * that dismisses a menu which is not open must not invent a log line. */
static void ctx_close(void)
{
    if (!ctx_open)
        return;
    ctx_open = 0;
    klog("wm: context menu closed");
}

static int ctx_rows(void)
{
    return ctx_kind == CTX_TITLE ? 3 : 4;
}

static int ctx_height(void)
{
    return ctx_rows() * CTX_ROW + CTX_PAD * 2;
}

static const char *ctx_label(int row)
{
    if (ctx_kind == CTX_TITLE) {
        if (row == 0)
            return (wins[ctx_win].max || wins[ctx_win].snap)
                   ? "Restaurer" : "AGRANDIR";
        if (row == 1)
            return "Réduire";
        return "FERMER";
    }

    switch (row) {
    case 0:  return "Rafraîchir";
    case 1:  return "CHANGER LE FOND";
    case 2:  return "Afficher le bureau";
    default: return "A PROPOS";
    }
}

/* The row under the pointer, or -1 for the frame and the space outside. */
static int ctx_row_at(int mx, int my)
{
    if (mx < ctx_x || mx >= ctx_x + CTX_W ||
        my < ctx_y || my >= ctx_y + ctx_height())
        return -1;
    int row = (my - ctx_y - CTX_PAD) / CTX_ROW;
    if (my < ctx_y + CTX_PAD || row < 0 || row >= ctx_rows())
        return -1;
    return row;
}

/* Keep the panel on the work area. A right click near the bottom edge must
 * open the menu upward, or its last row would sit under the taskbar where no
 * click can reach it. */
static void ctx_place(int mx, int my, int W, int H)
{
    int h = ctx_height();

    ctx_x = mx;
    ctx_y = my;
    if (ctx_x + CTX_W > W - 4)
        ctx_x = W - 4 - CTX_W;
    if (ctx_y + h > H - TASKBAR_H - 4)
        ctx_y = H - TASKBAR_H - 4 - h;
    if (ctx_x < 4)
        ctx_x = 4;
    if (ctx_y < 4)
        ctx_y = 4;
}

/* One wallpaper rule, two entry points (Ctrl+Alt+W and the desktop menu), so
 * the picture a shortcut shows and the picture a click shows cannot differ. */
static void cycle_wallpaper(int W, int H)
{
    wall_set(wall_style == 3 ? 1 : wall_style + 1, W, H);
}

static void ctx_act(int row, int W, int H)
{
    int kind = ctx_kind;
    int id = ctx_win;

    ctx_close();

    if (kind == CTX_DESKTOP) {
        if (row == 0) {
            painted_once = 0;
            serial_write("wm: desktop refreshed\n");
        } else if (row == 1) {
            cycle_wallpaper(W, H);
        } else if (row == 2) {
            toggle_show_desktop();
        } else {
            wins[WIN_STATUS].open = 1;
            wins[WIN_STATUS].min = 0;
            wins[WIN_STATUS].anim_open = anim_clock();
            wins[WIN_STATUS].paint_slide = ANIM_TRAVEL;
            raise_window(WIN_STATUS);
            klog("wm: window opened from the menu");
        }
        return;
    }

    struct window *w = &wins[id];
    if (row == 0) {
        if (w->max) {
            set_maximised(w, 0, W, H);
        } else if (w->snap) {
            w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
            w->snap = SNAP_NONE;
            klog("wm: window restored");
        } else {
            set_maximised(w, 1, W, H);
        }
    } else if (row == 1) {
        w->min = 1;
        w->anim_min = anim_clock();
        w->paint_close = 0;
        klog("wm: window minimised");
    } else {
        close_window(id);
    }
}

static void draw_ctx(void)
{
    int h = ctx_height();
    int hot = ctx_row_at(mouse_x(), mouse_y());

    gfx_blend_rect(ctx_x + 6, ctx_y + 8, CTX_W, h, C_BLACK, A_SHADOW);
    gfx_round_rect(ctx_x, ctx_y, CTX_W, h, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(ctx_x + 1, ctx_y + 1, CTX_W - 2, h - 2,
                   WIN_RADIUS - 1, C_BODY);

    for (int i = 0; i < ctx_rows(); i++) {
        int ry = ctx_y + CTX_PAD + i * CTX_ROW;
        if (i == hot)
            gfx_round_rect(ctx_x + 4, ry, CTX_W - 8, CTX_ROW - 2, 4, C_HOVER);
        gfx_text_ui(ctx_x + 16, ry + 8, ctx_label(i), C_INK);
    }
}

/* A right click, resolved the same way a left one is: the frontmost visible
 * window owns it. On a title bar it opens the window menu; on a window body
 * there is no programme menu to show, so it does nothing rather than opening
 * a desktop menu that would act on something the user did not point at. */
static void handle_right_press(int mx, int my, int W, int H)
{
    if (!gfx_ready() || desktop_typing())
        return;
    if (ctx_open) {
        ctx_close();
        return;
    }
    if (menu_open) {
        menu_open = 0;
        anim_menu_start = 0;
        klog("wm: start menu closed");
    }
    cal_close_panel();

    int id = -1;
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        struct window *w = &wins[order[i]];
        if (!w->open || w->min)
            continue;
        if (mx < w->x || mx >= w->x + w->w ||
            my < w->y || my >= w->y + w->h)
            continue;
        if (my < w->y + TITLE_H)
            id = order[i];
        return;
    }

    ctx_kind = id >= 0 ? CTX_TITLE : CTX_DESKTOP;
    ctx_win = id;
    ctx_open = 1;
    ctx_place(mx, my, W, H);
    klog("wm: context menu %s", id >= 0 ? "window" : "desktop");
}

/* --- the Run dialog (v0.1.73) ------------------------------------------
 * Win+R is the one keyboard surface the desktop itself owns. It is a single
 * line, run through the shell's own command path, so `calc`, `set x=1` and
 * `hello` all mean exactly what they mean at the prompt - this box is not a
 * second command language.
 */

#define RUN_W       420
#define RUN_H       148
#define RUN_TEXT_MAX 60

static int run_open, prev_run_open, run_dirty;
static char run_text[RUN_TEXT_MAX];
static int run_len;

static void run_rect(int W, int H, int *x, int *y)
{
    *x = (W - RUN_W) / 2;
    *y = (H - TASKBAR_H - RUN_H) / 2;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

static void run_close(void)
{
    if (!run_open)
        return;
    run_open = 0;
    run_dirty = 0;
    klog("wm: run dialog closed");
}

static void run_open_box(void)
{
    if (menu_open) {
        menu_open = 0;
        anim_menu_start = 0;
        klog("wm: start menu closed");
    }
    cal_close_panel();
    ctx_close();

    run_open = 1;
    run_len = 0;
    run_text[0] = '\0';
    run_dirty = 1;
    klog("wm: run dialog opened");
}

static void draw_run(int W, int H)
{
    int x, y;
    run_rect(W, H, &x, &y);

    gfx_blend_rect(x + 8, y + 10, RUN_W, RUN_H, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, RUN_W, RUN_H, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, RUN_W - 2, RUN_H - 2,
                   WIN_RADIUS - 1, C_BODY);

    gfx_text_ui(x + 18, y + 10, "Exécuter", C_INK);
    gfx_text_ui(x + 18, y + 42, "Ouvrir :", C_MUTED);

    gfx_fill(x + 18, y + 56, RUN_W - 36, 22, C_WHITE);
    gfx_frame(x + 18, y + 56, RUN_W - 36, 22, C_ACCENT_DEEP);
    gfx_text_ui(x + 24, y + 60, run_text, C_INK);
    gfx_fill(x + 24 + gfx_text_ui_width(run_text), y + 60, 2, 10, C_INK);

    gfx_text_ui(x + 18, y + 92, "ENTREE LANCE - ECHAP FERME", C_MUTED);
    gfx_text_ui(x + 18, y + 110, "UN PROGRAMME DE /BIN OU UNE COMMANDE.", C_MUTED);
}

int desktop_typing(void)
{
    return gfx_ready() && run_open;
}

int desktop_key_char(int ch)
{
    if (!run_open)
        return 0;

    if (ch == 27) {
        run_close();
        return 1;
    }

    if (ch == '\n') {
        char line[RUN_TEXT_MAX + 1];
        int n = 0;

        while (n < run_len && n < RUN_TEXT_MAX)
            line[n] = run_text[n], n++;
        line[n] = '\0';
        run_close();
        if (n > 0) {
            serial_write("wm: run '");
            serial_write(line);
            serial_write("'\n");
            shell_exec_line(line);
        }
        return 1;
    }

    if (ch == '\b') {
        if (run_len > 0) {
            run_len--;
            run_text[run_len] = '\0';
            run_dirty = 1;
        }
        return 1;
    }

    if (ch >= 32 && ch < 127 && run_len < RUN_TEXT_MAX - 1) {
        run_text[run_len++] = (char)ch;
        run_text[run_len] = '\0';
        run_dirty = 1;
    }
    return 1;
}

/* --- closing a window, from wherever the command came -----------------
 * The title-bar button, Alt+F4 and the window menu all mean the same thing,
 * so they run the same function. A program window still gives its text slot
 * back and leaves the process alone: dismissing a window is not a signal. */
static void close_window(int id)
{
    struct window *w = &wins[id];

    dbl_id = -1;
    if (w->kind == WIN_PROGRAM) {
        serial_write("wm: program window closed '");
        serial_write(w->title);
        serial_write("' pid ");
        serial_write_dec((uint64_t)w->pid);
        serial_write("\n");
        shell_program_close(w->slot);
        w->slot = -1;
        w->pid = 0;
    }
    w->open = 0; w->min = 0; w->max = 0; w->snap = SNAP_NONE;
    w->anim_open = 0; w->anim_min = 0;
    klog("wm: window closed");
}

/* --- keyboard tiling (Win+arrow, v0.1.71) ------------------------------ */

/* Which of the four shortcuts arrived. They are not SNAP_* zones because Up and
 * Down are not tiles: Up maximises, Down restores or minimises, and only Left
 * and Right ask snap_rect() for a half. */
enum { KEY_SNAP_LEFT, KEY_SNAP_RIGHT, KEY_SNAP_UP, KEY_SNAP_DOWN };

/* Aero Snap from the keyboard, with the same geometry and the same transitions
 * the mouse already uses. Win+Left/Right tile the focused window like a drag to
 * that edge; Win+Up maximises it through set_maximised(); Win+Down restores a
 * maximised or tiled window and, when there is nothing to restore, minimises it
 * through the same slide the title-bar button and the taskbar use.
 *
 * The floating rect is saved on the first tile only. Tiling left and then right
 * must not overwrite it, or Win+Down would restore to the left half instead of
 * the spot the user actually had. That is the same rule the drag keeps: grabbing
 * a tiled title leaves rx/ry/rw/rh alone. */
static void snap_key_window(int id, int key, int W, int H)
{
    struct window *w = &wins[id];

    if (key == KEY_SNAP_UP) {
        set_maximised(w, 1, W, H);
        return;
    }

    if (key == KEY_SNAP_DOWN) {
        if (w->max) {
            set_maximised(w, 0, W, H);
        } else if (w->snap) {
            w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
            w->snap = SNAP_NONE;
            klog("wm: window restored");
        } else {
            w->min = 1;
            w->anim_min = anim_clock();
            w->paint_close = 0;
            klog("wm: window minimised");
        }
        return;
    }

    int zone = (key == KEY_SNAP_LEFT) ? SNAP_LEFT : SNAP_RIGHT;
    /* A maximised window comes back to its floating rect first, so the half it
     * lands in is computed from the rectangle the user had, not from the
     * maximised one. The restore already wrote rx/ry/rw/rh, so the save below
     * keeps that spot rather than the work area. */
    if (w->max)
        set_maximised(w, 0, W, H);
    if (!w->snap) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
    }

    snap_rect(zone, W, H, &w->x, &w->y, &w->w, &w->h);
    w->snap = zone;
    klog("wm: snapped %d %dx%d at %d,%d", w->snap, w->w, w->h, w->x, w->y);
}

/* --- system keys ------------------------------------------------------- */

/* One shortcut, resolved by the window manager.
 *
 * The keyboard driver owns the *chord* - it is the only layer that knows Alt
 * was held when Tab arrived, and the only one that can stop the Tab byte from
 * reaching a line editor. What the chord *means* is desktop policy, and it
 * lives here, next to the z-order it rotates and the menu it opens. That split
 * is also why these take no mouse state: a shortcut is valid wherever the
 * pointer happens to be, which is the point of a shortcut.
 */
void desktop_key(int ev)
{
    if (!gfx_ready())
        return;

    int W = gfx_width();
    int H = gfx_height();

    /* A shortcut acts somewhere else on the desktop, so the calendar flyout -
     * the only panel that can sit in front of the work area here - closes
     * first. The Alt release is exempt: it ends the switcher, and a panel
     * dismissed by letting go of a modifier a user pressed minutes earlier
     * would be surprising. */
    if (ev != WC_SYS_ALT_UP)
        cal_close_panel();

    switch (ev) {
    case WC_SYS_ALT_TAB:
        if (!sw_open) {
            /* Freeze the ring: front to back, visible windows only. Minimised
             * ones are in the taskbar and closed ones do not exist; a switcher
             * that offered either would be listing something a user cannot
             * have. Fewer than two is not a switch, it is a no-op, and saying
             * so once is better than an overlay with one row in it. */
            sw_n = 0;
            for (int i = WIN_TOTAL - 1; i >= 0; i--) {
                struct window *w = &wins[order[i]];
                if (w->open && !w->min)
                    sw_ids[sw_n++] = order[i];
            }
            if (sw_n < 2) {
                klog("wm: alt-tab needs two windows");
                return;
            }
            sw_open = 1;
            sw_sel = 1;          /* the one behind the front, as Windows does */
        } else {
            sw_sel = (sw_sel + 1) % sw_n;
        }
        serial_write("wm: switcher '");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("'\n");
        break;

    case WC_SYS_ALT_UP:
        /* Only a release that ends an open switcher does anything: Alt on its
         * own is a modifier, not a command, and must stay silent. */
        if (!sw_open)
            return;
        sw_open = 0;
        raise_window(sw_ids[sw_sel]);
        serial_write("wm: switched to '");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("'\n");
        break;

    case WC_SYS_WIN:
        /* The taskbar button and this key do the same thing on purpose: two
         * ways to the same panel, one code path, so a program added to /bin
         * appears under both without a second scan. A panel that is already
         * open is dismissed first: the desktop has room for one flyout at a
         * time, and two overlapping panels would be a design nobody asked for. */
        run_close();
        ctx_close();
        if (menu_open) {
            menu_open = 0;
            anim_menu_start = 0;
            klog("wm: start menu closed");
            break;
        }
        menu_scan(H);
        menu_all = 0;
        menu_open = 1;
        anim_menu_start = anim_clock();
        menu_paint_slide = ANIM_TRAVEL;
        serial_write("wm: anim menu start tick ");
        serial_write_dec(anim_menu_start);
        serial_write("\n");
        klog("wm: start menu opened, %d programs", menu_count);
        break;

    case WC_SYS_DESKTOP:
        /* Win+D: the same action row the start menu offers, reached from the
         * keyboard. One function, so the two entry points cannot disagree
         * about what "show desktop" means or which windows come back. The
         * panel, if it was open, goes away first: a shortcut that acts on the
         * desktop must not leave a modal-looking menu in front of the result. */
        if (menu_open) {
            menu_open = 0;
            anim_menu_start = 0;
            klog("wm: start menu closed");
        }
        serial_write("wm: shortcut Win+D\n");
        toggle_show_desktop();
        break;

    case WC_SYS_SNAP_LEFT:
    case WC_SYS_SNAP_RIGHT:
    case WC_SYS_SNAP_UP:
    case WC_SYS_SNAP_DOWN: {
        /* Win+arrow: the mouse's Aero Snap, reached from the keyboard. The
         * target is the focused window, which is the window a user sees as
         * active; with no window on screen there is nothing to tile and the
         * log says so instead of moving something invisible. */
        static const char *const names[] = { "Left", "Right", "Up", "Down" };
        int key = ev == WC_SYS_SNAP_LEFT  ? KEY_SNAP_LEFT
                : ev == WC_SYS_SNAP_RIGHT ? KEY_SNAP_RIGHT
                : ev == WC_SYS_SNAP_UP    ? KEY_SNAP_UP
                                          : KEY_SNAP_DOWN;
        if (menu_open) {
            menu_open = 0;
            anim_menu_start = 0;
            klog("wm: start menu closed");
        }
        serial_write("wm: shortcut Win+");
        serial_write(names[key]);
        serial_write("\n");

        int id = focused();
        if (id < 0) {
            klog("wm: snap key with no window");
            break;
        }
        snap_key_window(id, key, W, H);
        break;
    }

    case WC_SYS_RUN:
        serial_write("wm: shortcut Win+R\n");
        if (run_open)
            run_close();
        else
            run_open_box();
        break;

    case WC_SYS_CLOSE:
        if (run_open) {
            serial_write("wm: shortcut Alt+F4 run\n");
            run_close();
            break;
        }
        if (ctx_open) {
            serial_write("wm: shortcut Alt+F4 menu\n");
            ctx_close();
            break;
        }
        {
            int id = focused();
            if (id < 0) {
                klog("wm: alt-f4 with no window");
                break;
            }
            serial_write("wm: shortcut Alt+F4 '");
            serial_write(wins[id].title);
            serial_write("'\n");
            close_window(id);
        }
        break;

    case WC_SYS_WALLPAPER:
        cycle_wallpaper(W, H);
        break;

    default:
        break;
    }
}

/* --- input ------------------------------------------------------------- */

/* -1 = the Start button, 0.. = a window button, -2 = the bar but not a button. */
static int task_button_at(int mx, int my, int W, int H)
{
    if (my < H - TASKBAR_H || my >= H)
        return -2;
    int x = taskbar_group_x(W);
    if (mx >= x && mx < x + TB_BTN)
        return -1;
    x += TB_BTN + TB_GAP;
    for (int id = 0; id < WIN_TOTAL; id++) {
        if (!wins[id].open)
            continue;
        if (mx >= x && mx < x + TB_BTN)
            return id;
        x += TB_BTN + TB_GAP;
    }
    return -2;               /* on the bar, but not on a button */
}

/* Show desktop: hide every window, or bring them all back. Reached from the
 * start menu's action row — the DEMARRER button itself opens the menu. */
static void toggle_show_desktop(void)
{
    int anything_shown = 0;
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open && !wins[i].min)
            anything_shown = 1;

    for (int i = 0; i < WIN_TOTAL; i++) {
        if (!wins[i].open)
            continue;
        wins[i].min = anything_shown;
        if (anything_shown) {
            wins[i].anim_min = anim_clock();
            wins[i].paint_close = 0;
        } else {
            wins[i].anim_min = 0;
            wins[i].anim_open = anim_clock();
            wins[i].paint_slide = ANIM_TRAVEL;
        }
    }

    klog(anything_shown ? "wm: show desktop" : "wm: windows restored");
}

/* One mouse press, resolved in the order a desktop user means it: an open
 * menu first, then the taskbar, then title bars, then window bodies, then
 * icons. */
static void handle_press(int mx, int my, int W, int H)
{
    /* The Run dialog is modal in the one sense that matters: a click outside
     * it dismisses it and goes no further, so a half-typed command cannot be
     * lost to the window that happened to be underneath. */
    if (run_open) {
        int rx, ry;
        run_rect(W, H, &rx, &ry);
        if (mx < rx || mx >= rx + RUN_W || my < ry || my >= ry + RUN_H)
            run_close();
        return;
    }

    /* A context menu owns the press while it is open, exactly as the start
     * menu does: a row runs its action, anywhere else dismisses the panel and
     * stops there. */
    if (ctx_open) {
        int row = ctx_row_at(mx, my);
        if (row >= 0)
            ctx_act(row, W, H);
        else
            ctx_close();
        return;
    }

    /* The calendar is a flyout with the same rule as the menu: while it is
     * open it owns the press. A click outside dismisses it and goes no further,
     * which is what makes clicking away safe. A click on the tray clock is the
     * one exception - it closes the panel it opened, because a second click
     * there means "never mind". */
    if (cal_open) {
        if (cal_clock_at(mx, my, W, H) || !cal_at(mx, my, W, H))
            cal_close_panel();
        return;                        /* inside the panel: nothing to choose */
    }

    /* The menu owns the screen while it is open. A row runs its action; a
     * click anywhere else closes the panel and stops there — the click that
     * dismisses a menu does not fall through to whatever is underneath it,
     * which is what makes a menu safe to click away from. */
    if (menu_open) {
        int hit = menu_hit(mx, my, W, H);
        if (hit == MH_OUT) {
            menu_open = 0;
            anim_menu_start = 0;        /* closing is instant, by design */
            klog("wm: start menu closed");
            /* The tray clock is not "somewhere else": a click there while the
             * menu is open asks for the other panel, not for nothing. */
            if (cal_clock_at(mx, my, W, H))
                cal_open_panel();
            return;
        }
        if (hit == MH_IN)
            return;                        /* frame, header, footer */
        if (hit == MH_BACK) {
            menu_all = 0;
            klog("wm: menu view pinned");
            return;
        }
        if (hit == MH_ALL) {
            menu_all = 1;
            klog("wm: menu view all");
            return;
        }
        if (hit == MH_SHOW) {
            menu_open = 0;
            anim_menu_start = 0;
            toggle_show_desktop();
            return;
        }
        if (hit >= MH_PIN && hit < MH_PIN + MENU_PINS) {
            int pin = hit - MH_PIN;
            menu_open = 0;
            anim_menu_start = 0;
            if (menu_pins[pin].program != NULL) {
                wins[WIN_TERM].open = 1;
                wins[WIN_TERM].min = 0;
                raise_window(WIN_TERM);
                shell_launch(menu_pins[pin].program);
                klog("wm: start launched %s", menu_pins[pin].program);
            } else {
                int id = menu_pins[pin].win;
                struct window *w = &wins[id];
                w->open = 1;
                w->min = 0;
                w->anim_min = 0;
                w->anim_open = anim_clock();
                w->paint_slide = ANIM_TRAVEL;
                raise_window(id);
                klog("wm: start opened %s", menu_pins[pin].label);
            }
            return;
        }
        if (hit >= MH_ROW) {
            int row = hit - MH_ROW;
            if (row >= menu_count)
                return;

            /* Copy the name before launching. shell_launch() is now asynchronous —
             * it places the process in the table and returns while it still runs —
             * so the panel is dismissed here rather than waiting on a program that
             * may not be finished for a while. */
            char name[MENU_NAME_MAX];
            for (int i = 0; i < MENU_NAME_MAX; i++) {
                name[i] = menu_names[row][i];
                if (name[i] == '\0')
                    break;
            }
            menu_open = 0;
            anim_menu_start = 0;

            /* The program's stdout is the terminal window. Showing it is the
             * difference between a launch a user can see and a launch the log
             * alone remembers. */
            wins[WIN_TERM].open = 1;
            wins[WIN_TERM].min = 0;
            raise_window(WIN_TERM);

            shell_launch(name);
            return;
        }
        return;
    }

    if (my >= H - TASKBAR_H) {
        /* The tray clock opens the month calendar. It is checked before the
         * start button and the task buttons, which do not reach this far
         * right, so the tray has one meaning and nothing else claims it. */
        if (cal_clock_at(mx, my, W, H)) {
            cal_open_panel();
            return;
        }
        int id = task_button_at(mx, my, W, H);
        if (id == -1) {
            /* Scanned on the way in, not cached from boot: the menu is the
             * archive as it is now, so a program added to the initrd appears
             * in the panel without anything here changing. */
            menu_scan(H);
            menu_all = 0;
            menu_open = 1;
            anim_menu_start = anim_clock();
            menu_paint_slide = ANIM_TRAVEL;   /* the click frame shows it moving */
            serial_write("wm: anim menu start tick ");
            serial_write_dec(anim_menu_start);
            serial_write("\n");
            klog("wm: start menu opened, %d programs", menu_count);
            return;
        }
        if (id < 0)
            return;
        if (wins[id].min) {
            wins[id].min = 0;
            wins[id].anim_min = 0;
            wins[id].anim_open = anim_clock();   /* slides back into place */
            wins[id].paint_slide = ANIM_TRAVEL;
            raise_window(id);
            klog("wm: window restored from taskbar");
        } else if (focused() == id) {
            wins[id].min = 1;
            wins[id].anim_min = anim_clock();
            wins[id].paint_close = 0;
            klog("wm: window minimised");
        } else {
            raise_window(id);
        }
        return;
    }

    /* Title bars, front to back: the first one under the pointer owns the
     * press, buttons included. That is the whole hit test. */
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *w = &wins[id];
        if (!w->open || w->min)
            continue;
        if (mx < w->x || mx >= w->x + w->w ||
            my < w->y || my >= w->y + TITLE_H)
            continue;

        /* A title strip only owns the press if nothing in front of it covers
         * that pixel. Without this, the title loop runs before the body loop
         * and a background window's caption steals clicks that visibly land
         * on the body of the window in front - which is also how a click near
         * a lower window's title started dragging the wrong one. */
        int covered = 0;
        for (int j = i + 1; j < WIN_TOTAL; j++) {
            struct window *t = &wins[order[j]];
            if (t->open && !t->min &&
                mx >= t->x && mx < t->x + t->w &&
                my >= t->y && my < t->y + t->h) {
                covered = 1;
                break;
            }
        }
        if (covered)
            continue;

        raise_window(id);
        /* The thin strip at the very top of the title bar resizes the window's
         * height (or a top corner, adding the horizontal bit). It sits above
         * BTN_DY, so it never overlaps the minimise / maximise / close buttons;
         * below it the title bar still drags, and the buttons still act. */
        if (!w->max && my < w->y + RESIZE_EDGE) {
            int m = RS_TOP;
            if (mx < w->x + RESIZE_EDGE)         m |= RS_LEFT;
            if (mx >= w->x + w->w - RESIZE_EDGE) m |= RS_RIGHT;
            resizing = 1;
            resize_win = id;
            resize_mask = m;
            resize_changed = 0;
            return;
        }
        switch (title_button_at(w, mx, my)) {
        case BTN_CLOSE:
            close_window(id);
            return;
        case BTN_MIN:
            /* The slide starts on the click, not on the next frame: the frame
             * that paints the click is already the first frame of the motion,
             * so a 180 ms animation is all visible instead of 160 ms of it. */
            w->min = 1;
            w->anim_min = anim_clock();
            w->paint_close = 0;
            klog("wm: window minimised");
            return;
        case BTN_MAX:
            set_maximised(w, !w->max, W, H);
            return;
        default:
            break;
        }
        /* Double-click the title bar: maximise a floating window, restore a
         * maximised one - the gesture every Windows user brings with them. A
         * second press inside the double-click time and within a few pixels of
         * the first counts; the first press has already armed a drag, and a
         * click that does not move never changes geometry, so nothing has to be
         * undone. The branch returns before the drag arms again, which is what
         * stops the restoring click from also grabbing the restored window. */
        uint64_t click_tick = anim_clock();
        if (dbl_id == id && click_tick - dbl_tick <= DBL_CLICK_TICKS &&
            mx >= dbl_x - DBL_SLOP && mx <= dbl_x + DBL_SLOP &&
            my >= dbl_y - DBL_SLOP && my <= dbl_y + DBL_SLOP) {
            int was_max = w->max;
            dbl_id = -1;
            set_maximised(w, !was_max, W, H);
            serial_write("wm: title double-click ");
            serial_write(was_max ? "restored" : "maximised");
            serial_write(" '");
            serial_write(w->title);
            serial_write("'\n");
            /* The rect is the claim a test can compare to its own geometry:
             * the maximise fills the work area, the restore gives the exact
             * window back. Without it a log reader only knows a flag moved. */
            serial_write("wm: title rect ");
            serial_write_dec((uint64_t)w->x);
            serial_write(",");
            serial_write_dec((uint64_t)w->y);
            serial_write(",");
            serial_write_dec((uint64_t)w->w);
            serial_write(",");
            serial_write_dec((uint64_t)w->h);
            serial_write("\n");
            return;
        }
        dbl_id = id;
        dbl_tick = click_tick;
        dbl_x = mx;
        dbl_y = my;
        if (w->max)
            return;                     /* a maximised window does not drag */
        /* Remember where to restore if this drag ends in a snap — but keep the
         * existing rect when the window is already snapped, so grabbing a tiled
         * title detaches it and a later snap still restores to the original
         * floating spot, not to the tiled size. */
        if (!w->snap) {
            w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        }
        w->snap = SNAP_NONE;
        dragging = 1;
        drag_win = id;
        grab_dx = mx - w->x;
        grab_dy = my - w->y;
        return;
    }

    /* Window bodies: clicking one raises it. Focus without a drag, which
     * is what makes two overlapping windows usable at all. A press within
     * RESIZE_EDGE pixels of a border instead starts a resize - the grab raises
     * the window too, then the frame loop tracks the cursor. The title-bar
     * loop above already owns everything inside TITLE_H, so the left/right/
     * bottom bands that reach here never clash with a drag or a button. */
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *w = &wins[id];
        if (!w->open || w->min)
            continue;
        if (mx < w->x || mx >= w->x + w->w ||
            my < w->y || my >= w->y + w->h)
            continue;
        raise_window(id);
        int edge = w->max ? RS_NONE : resize_edge_at(w, mx, my);
        if (edge) {
            resizing = 1;
            resize_win = id;
            resize_mask = edge;
            resize_changed = 0;
            return;
        }
        /* A click inside the body belongs to the app before it belongs to the
         * window manager: a tab, a row, a wallpaper tile. Only when the app
         * says it did not want the press does the plain raise above stand. */
        if (w->kind == WIN_EXPLORER)
            explorer_click(w, mx, my);
        else if (w->kind == WIN_SETTINGS)
            settings_click(w, mx, my, W, H);
        return;
    }

    /* Desktop icons: reopen a window that was closed or minimise it back. */
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
        if (mx < ICON_X || mx >= ICON_X + ICON_W ||
            my < icons[i].y || my >= icons[i].y + ICON_H)
            continue;
        struct window *w = &wins[icons[i].win];
        w->open = 1;
        w->min = 0;
        if (w->kind == WIN_EXPLORER || w->kind == WIN_SETTINGS)
            serial_write(w->kind == WIN_EXPLORER ? "wm: explorer opened\n"
                                                : "wm: settings opened\n");
        klog("wm: %s opened from icon", icons[i].label);
        w->anim_min = 0;
        w->anim_open = anim_clock();
        w->paint_slide = ANIM_TRAVEL;
        raise_window(icons[i].win);
        klog("wm: window opened from icon");
        return;
    }
}

/* --- frame ------------------------------------------------------------- */

static void layout(void)
{
    int W = gfx_width();
    int H = gfx_height();

    /* Clear of the icon column: windows overlapping icons looks like a
     * bug, windows overlapping each other looks like a desktop. */
    wins[WIN_STATUS].x = 116;  wins[WIN_STATUS].y = 88;
    wins[WIN_STATUS].w = 400;  wins[WIN_STATUS].h = 300;
    wins[WIN_STATUS].title = "À propos de WindClone";
    wins[WIN_STATUS].task  = "WindClone";
    wins[WIN_STATUS].kind  = WIN_STATUS;
    wins[WIN_STATUS].open  = 1;

    wins[WIN_TERM].w = 600;  wins[WIN_TERM].h = 380;
    if (wins[WIN_TERM].w > W - 40) wins[WIN_TERM].w = W - 40;
    wins[WIN_TERM].x = W - wins[WIN_TERM].w - 48;
    wins[WIN_TERM].y = H - TASKBAR_H - wins[WIN_TERM].h - 60;
    wins[WIN_TERM].title = "Invite de commandes";
    wins[WIN_TERM].task  = "Invite de commandes";
    wins[WIN_TERM].kind  = WIN_TERM;
    wins[WIN_TERM].open  = 1;

    /* Closed by default: it exists to prove a desktop icon can open a
     * window, which is how a window comes back after being closed. */
    wins[WIN_TRASH].w = 360;  wins[WIN_TRASH].h = 230;
    wins[WIN_TRASH].x = (W - wins[WIN_TRASH].w) / 2;
    wins[WIN_TRASH].y = H - TASKBAR_H - wins[WIN_TRASH].h - 90;
    wins[WIN_TRASH].title = "Corbeille";
    wins[WIN_TRASH].task  = "Corbeille";
    wins[WIN_TRASH].kind  = WIN_TRASH;
    wins[WIN_TRASH].open  = 0;

    /* The two shell apps. Both start closed: the desktop icon and the taskbar
     * are how a user opens them, exactly as on the system this one follows. */
    wins[WIN_EXPLORER].w = 580;  wins[WIN_EXPLORER].h = 380;
    wins[WIN_EXPLORER].x = 120;  wins[WIN_EXPLORER].y = 84;
    wins[WIN_EXPLORER].title = "Explorateur de fichiers";
    wins[WIN_EXPLORER].task  = "Explorateur de fichiers";
    wins[WIN_EXPLORER].kind  = WIN_EXPLORER;
    wins[WIN_EXPLORER].open  = 0;

    wins[WIN_SETTINGS].w = 470;  wins[WIN_SETTINGS].h = 330;
    wins[WIN_SETTINGS].x = 280;  wins[WIN_SETTINGS].y = 150;
    wins[WIN_SETTINGS].title = "Paramètres";
    wins[WIN_SETTINGS].task  = "Paramètres";
    wins[WIN_SETTINGS].kind  = WIN_SETTINGS;
    wins[WIN_SETTINGS].open  = 0;

    /* The program-window pool starts empty. `slot = -1` marks an unused entry
     * (0 is a real surface id, so it cannot be the default of a zeroed array);
     * they are closed until wm_open_program() gives one a geometry, a name and a
     * pid. Being closed, they are skipped by every hit-test and paint loop. */
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
        wins[i].kind  = WIN_PROGRAM;
        wins[i].open  = 0;
        wins[i].slot  = -1;
        wins[i].pid   = 0;
        wins[i].anim_open = 0;
        wins[i].paint_slide = 0;
        wins[i].anim_min = 0;
        wins[i].paint_close = 0;
        wins[i].title = "";
        wins[i].task  = "";
    }

    for (int i = 0; i < WIN_TOTAL; i++) {
        wins[i].rx = wins[i].x;  wins[i].ry = wins[i].y;
        wins[i].rw = wins[i].w;  wins[i].rh = wins[i].h;
        wins[i].snap = SNAP_NONE;
        wins[i].anim_min = 0;
        wins[i].paint_close = 0;
    }

    /* Paint the wallpaper once into its own surface, now that the screen size
     * is known. Every frame from here blits a rectangle out of that cache
     * instead of redrawing a few million blended pixels, which is the only
     * reason a desktop this decorated is also a desktop cheap enough to repaint
     * on every mouse packet. layout() runs a single time, so this costs the boot
     * one pass and the running system nothing extra per frame. */
    wall_paint(W, H);

    laid_out = 1;
}

/* A program window's body is a 62-column scrollback (see SHELL_COLS), so it
 * needs that much width plus margins; short enough to leave room to cascade. */
#define PROG_W 500
#define PROG_H 240

/* Open a window for a program the shell just launched: claim an unused entry in
 * the pool, cascade it so several are tellable apart, bind it to the shell's
 * text slot and the program's pid, and raise it. From here the compositor does
 * the rest — this window is drawn, dragged, minimised, maximised and closed
 * exactly like a fixed one, because it lives in the same arrays. It also
 * *outlives* the process: shell_program_pump() finalises it (exit code, the
 * "finished" line) when the program stops, and only its close button removes it. */
void wm_open_program(int slot, int pid)
{
    if (!gfx_ready() || slot < 0)
        return;

    int id = -1;
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++)
        if (wins[i].slot == -1) { id = i; break; }
    if (id < 0)
        return;                    /* pool full; shell.c already logged the fallback */

    int W = gfx_width();
    int H = gfx_height();
    int n = id - WIN_FIXED;
    struct window *w = &wins[id];

    w->w = PROG_W;  w->h = PROG_H;
    if (w->w > W - 40) w->w = W - 40;
    w->x = 150 + n * 24;
    w->y = 56 + n * 22;
    clamp_to_desktop(w, W, H);
    w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
    w->title = shell_program_name(slot);
    w->task  = shell_program_name(slot);
    w->kind  = WIN_PROGRAM;
    w->slot  = slot;
    w->pid   = pid;
    w->open  = 1;
    w->min   = 0;
    w->max   = 0;
    w->snap  = SNAP_NONE;
    w->anim_open = anim_clock();
    w->paint_slide = ANIM_TRAVEL;   /* the first frame already shows motion */
    raise_window(id);

    serial_write("wm: anim open ");
    serial_write_dec((uint64_t)pid);
    serial_write(" start tick ");
    serial_write_dec(w->anim_open);
    serial_write("\n");
}

void desktop_frame(void)
{
    if (!gfx_ready())
        return;

    int W = gfx_width();
    int H = gfx_height();

    if (!laid_out)
        layout();

    /* The phase this frame could draw. It only advances on a motion frame: an
     * event frame freezes it (see `motion` below), because a whole-picture move
     * needs whole-picture damage, and mixing that with a program's output would
     * make the frame's cost unattributable - the damage tests measure exactly
     * that. The wallpaper catches up on the next idle tick. */
    uint64_t phase_now = wall_phase_now();
    uint64_t phase = phase_now;
    int ambient = 0;
    int motion = 0;

    int mx = mouse_x();
    int my = mouse_y();
    int left = mouse_left();
    /* A click is an edge, not a level, and the edge is latched by the mouse IRQ:
     * the compositor now paints on its own clock (wallpaper and transitions), so
     * a short click can be pressed and released entirely between two frames, and
     * sampling the live button would then see it as never having happened. The
     * raw edge stays as a fallback for the first packet after boot. */
    int press = mouse_take_press() || (left && !prev_left);
    int right_press = mouse_take_right_press();
    prev_left = left;

    /* Release closes whichever gesture was live. A resize logs its final
     * geometry once - and only if the size actually changed, so a stray grab
     * with no move is silent. A drag that ends on a screen edge snaps. */
    int snap_now = 0;
    if (!left && (dragging || resizing)) {
        if (resizing && resize_changed)
            klog("wm: window resized %dx%d",
                 wins[resize_win].w, wins[resize_win].h);
        if (dragging && !resizing)
            snap_now = try_snap(drag_win, mx, my, W, H);
        dragging = 0;
        resizing = 0;
        resize_mask = 0;
        resize_changed = 0;
    }

    if (dragging) {
        struct window *w = &wins[drag_win];
        w->x = mx - grab_dx;
        w->y = my - grab_dy;
        clamp_to_desktop(w, W, H);
    }

    /* Where the coming release would tile, while the drag is still live. The
     * ghost is what makes Aero Snap discoverable: without it a user has to
     * drop a window to learn that an edge does anything. A maximised window is
     * never snapped by try_snap(), so it is not previewed either - the two must
     * agree or the preview lies. */
    int zid = 0, zx = 0, zy = 0, zw = 0, zh = 0;
    if (dragging && !wins[drag_win].max)
        zid = snap_preview(mx, my, W, H, &zx, &zy, &zw, &zh);
    if (zid != prev_snap_preview) {
        serial_write("wm: snap preview ");
        serial_write_dec((uint64_t)zid);
        serial_write("\n");
        prev_snap_preview = zid;
    }

    /* Resize: the grabbed edges follow the cursor, the opposite edges stay put.
     * A left/top grab moves x/y and keeps the right/bottom fixed; right/bottom
     * keep x/y. Floors stop the window shrinking past usable, and the desktop
     * clamp keeps it on screen. A maximised window never reaches here. */
    if (resizing) {
        struct window *w = &wins[resize_win];
        int right = w->x + w->w;    /* fixed edge a left-drag preserves */
        int bottom = w->y + w->h;   /* fixed edge a top-drag preserves  */
        int nx = w->x, ny = w->y, nw = w->w, nh = w->h;
        if (resize_mask & RS_LEFT)   { nx = mx; nw = right - mx; }
        if (resize_mask & RS_RIGHT)  { nw = mx - w->x; }
        if (resize_mask & RS_TOP)    { ny = my; nh = bottom - my; }
        if (resize_mask & RS_BOTTOM) { nh = my - w->y; }
        /* floors: a left/top drag holds its fixed edge when it hits MIN */
        if (nw < MIN_W) { if (resize_mask & RS_LEFT) nx = right - MIN_W; nw = MIN_W; }
        if (nh < MIN_H) { if (resize_mask & RS_TOP)  ny = bottom - MIN_H; nh = MIN_H; }
        /* the grabbed top/left edge cannot pass the screen origin */
        if (nx < 0) nx = 0;
        if (ny < 0) ny = 0;
        if (resize_mask & RS_LEFT)  nw = right - nx;   /* recompute vs fixed edge */
        if (resize_mask & RS_TOP)   nh = bottom - ny;
        /* clamp to the desktop, then re-assert the floor */
        if (nx + nw > W)                nw = W - nx;
        if (ny + nh > H - TASKBAR_H)    nh = H - TASKBAR_H - ny;
        if (nw < MIN_W) nw = MIN_W;
        if (nh < MIN_H) nh = MIN_H;
        if (nx != w->x || ny != w->y || nw != w->w || nh != w->h) {
            w->x = nx; w->y = ny; w->w = nw; w->h = nh;
            resize_changed = 1;
        }
    }

    if (press)
        handle_press(mx, my, W, H);
    if (right_press)
        handle_right_press(mx, my, W, H);

    /* After the press, because the click is what starts a menu or a window
     * transition: this frame must already know it is structural. */
    int anim = anim_live();

    /* Two kinds of structural frame, kept apart on purpose. An event frame is
     * a click, a drag, the menu opening, the terminal or a program writing:
     * those are the frames the damage tests measure. A motion frame is the
     * wallpaper drifting or a transition playing, and it is only painted when
     * no event asked for the frame, so its full-screen cost can never be
     * credited to - or hidden behind - a program's output. When both are due,
     * the event wins this tick and the motion is painted on the next one. */
    int structural = press || right_press || dragging || resizing || snap_now
                  || (menu_open != prev_menu_open)
                  || (cal_open != prev_cal_open)
                  || (run_open != prev_run_open)
                  || (ctx_open != prev_ctx_open)
                  || sw_open || prev_sw_open
                  || !gfx_has_backbuffer();
    /* Output is partial damage, not structure: a program or the terminal
     * writing must keep repainting only its own rect. It still stops motion
     * from turning that frame into a whole-screen one, so the next idle tick
     * paints the drift or the transition instead. */
    int output_dirty = shell_dirty() || shell_program_dirty_any();
    motion = (phase_now != wall_painted_phase || anim)
          && !structural && !output_dirty && painted_once;
    if (!motion)
        phase = wall_painted_phase;    /* draw the picture where it already is */
    ambient = motion && phase_now != wall_painted_phase && !anim;
    int anim_frame = motion && anim;

    /* Border under the pointer now that drag/resize/press may have moved a
     * window's edges. Say so only on a change, so hovering a border does not
     * spam the log, and keep the arrow while the start menu covers the click. */
    int cur_mask = (menu_open || cal_open || run_open || ctx_open) ? RS_NONE
                                           : hover_resize_edge(mx, my);
    if (cur_mask != prev_cursor_mask) {
        klog("wm: cursor resize %d", cur_mask);
        prev_cursor_mask = cur_mask;
    }

    /* Decide what changed since the last flip. A structural change - the first
     * frame, a click, a drag, the menu opening or closing, or a machine with no
     * back buffer to update - repaints the whole desktop. Everything else is a
     * small set of damage rectangles: the band the cursor swept, any title strip
     * it hovered, the terminal body if its text moved, and each program window
     * whose own output changed. A running program used to force a full-screen
     * flip; now it dirties only its window's rect. */
    int full = !painted_once || structural || motion;

    dmg_n = 0;
    dmg_overflow = 0;
    if (!full) {
        dmg_x0 = dmg_y0 = 1 << 30;
        dmg_x1 = dmg_y1 = 0;
        dmg_add(W, H, mx, my, CURSOR_W, CURSOR_H);
        if (prev_mx >= 0)
            dmg_add(W, H, prev_mx, prev_my, CURSOR_W, CURSOR_H);

        /* A title-bar button lights on hover, so when the pointer is in (or has
         * just left) a window's title strip, that strip is damaged too - the
         * hover highlight would otherwise paint over a stale button. */
        for (int i = 0; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (!w->open || w->min)
                continue;
            int over_new = mx >= w->x && mx < w->x + w->w &&
                           my >= w->y && my < w->y + TITLE_H;
            int over_prev = prev_mx >= w->x && prev_mx < w->x + w->w &&
                            prev_my >= w->y && prev_my < w->y + TITLE_H;
            if (over_new || over_prev)
                dmg_add(W, H, w->x, w->y, w->w, TITLE_H);
        }

        /* Buttons in the taskbar light on hover, so the bar is damage while the
         * pointer is in it (or was in the last frame, for the one it left). */
        if (my >= H - TASKBAR_H || prev_my >= H - TASKBAR_H)
            dmg_add(W, H, 0, H - TASKBAR_H, W, TASKBAR_H);

        /* The calendar draws the chip's time, so a minute turning over is
         * damage inside the panel. Without this the clock would stay at the
         * minute the flyout opened until something else repainted it. */
        if (cal_open) {
            int ch, cm;
            rtc_now(&ch, &cm, NULL);
            if (ch >= 0 && cm >= 0 && ch * 60 + cm != cal_minute) {
                int cx, cy;
                cal_rect(W, H, &cx, &cy);
                dmg_add(W, H, cx, cy, CAL_W, CAL_H);
            }
        }

        /* The terminal's text changed: its body is the damage. */
        if (shell_dirty())
            dmg_add(W, H, wins[WIN_TERM].x, wins[WIN_TERM].y,
                    wins[WIN_TERM].w, wins[WIN_TERM].h);

        /* The Run dialog's field changed: the panel is the damage, not the
         * screen. It is a small list of pixels per keystroke. */
        if (run_open && run_dirty) {
            int rx, ry;
            run_rect(W, H, &rx, &ry);
            dmg_add(W, H, rx, ry, RUN_W, RUN_H);
        }
        /* A context menu's hover follows the pointer, so while it is open its
         * own rect is damage on every frame that repaints. */
        if (ctx_open)
            dmg_add(W, H, ctx_x, ctx_y, CTX_W, ctx_height());

        /* Each program window whose own surface gained output since the last
         * paint. This is the whole point of the release: a running program used
         * to force a full-screen flip, and now it dirties only its window's rect
         * - the clipped recompose redraws the layer stack over that box, so a
         * window partly hidden behind another is still composited correctly. A
         * minimized window is skipped (nothing visible changed; its restore is a
         * click, which repaints full), and a maximized one damages the desktop. */
        for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (w->open && !w->min && w->kind == WIN_PROGRAM &&
                shell_program_dirty_slot(w->slot))
                dmg_add(W, H, w->x, w->y, w->w, w->h);
        }

        gfx_set_clip(dmg_x0, dmg_y0, dmg_x1 - dmg_x0, dmg_y1 - dmg_y0);
    } else {
        gfx_reset_clip();
    }

    /* Recompose the whole layer stack, but clipped: the primitives only write
     * pixels inside the box above, so this is cheap for a cursor move and exact
     * for a full repaint, and it recomputes the scene *over* wherever the cursor
     * used to be, so no trail survives. */
    draw_wallpaper(W, H, phase);
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++)
        draw_icon(icons[i].label, icons[i].win, icons[i].y);

    /* The snap ghost goes under the dragged window, so it reads as a place the
     * window would fill rather than as a tint on top of it. */
    if (prev_snap_preview) {
        gfx_blend_rect(zx, zy, zw, zh, C_ACCENT, 34);
        gfx_frame(zx, zy, zw, zh, C_ACCENT);
    }

    int focus = focused();
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *w = &wins[order[i]];
        if (!w->open)
            continue;
        if (w->min) {
            /* A minimised window is still painted while its slide is running:
             * that is the difference between a window going to the taskbar and
             * a window blinking out. Once the travel is spent it is skipped, as
             * it always was. */
            if (motion)
                w->paint_close = window_close_slide(w);
            if (w->anim_min == 0 || w->paint_close >= ANIM_TRAVEL)
                continue;
            struct window shown = *w;
            shown.y += w->paint_close;
            draw_window(&shown, 0);
            continue;
        }
        /* Only a motion frame advances the slide; an event frame reuses the
         * last painted offset, so a program writing during its own window's
         * entrance cannot make a partial repaint disagree with the geometry
         * the rest of the frame was composed at. Hit-testing keeps the final
         * rect either way. */
        if (motion)
            w->paint_slide = window_slide(w);
        struct window shown = *w;
        shown.y += w->paint_slide;
        draw_window(&shown, focus >= 0 && &wins[focus] == w);
    }

    draw_taskbar(W, H);
    if (cal_open)
        draw_calendar(W, H);           /* the flyout hangs above the bar    */
    if (motion)
        menu_paint_slide = menu_slide();
    if (menu_open)
        draw_menu(W, H);               /* above the windows: it asked for them */
    if (run_open)
        draw_run(W, H);                /* Win+R, above the windows and panels */
    if (ctx_open)
        draw_ctx();                    /* the second button's menu              */
    draw_switcher(W, H);               /* and the switcher above everything */
    draw_cursor(mx, my, cursor_shape_id(cur_mask));

    /* Retire the transitions that have played their last tick, after the frame
     * that shows their final position has been composed. Only a motion frame
     * may do it: an event frame froze the animation, so "done" must not be
     * claimed before the settled position was actually painted. The done row
     * carries the same tick the start row did, so a test can prove the
     * transition actually spanned time rather than started and finished at
     * once. */
    if (motion && anim_menu_start != 0 &&
        anim_steps(anim_menu_start, ANIM_MENU_TICKS) == ANIM_STEPS) {
        serial_write("wm: anim menu done tick ");
        serial_write_dec(timer_ticks());
        serial_write("\n");
        anim_menu_start = 0;
    }
    for (int i = 0; motion && i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (w->anim_open == 0 ||
            anim_steps(w->anim_open, ANIM_OPEN_TICKS) != ANIM_STEPS)
            continue;
        serial_write("wm: anim open ");
        serial_write_dec((uint64_t)w->pid);
        serial_write(" done tick ");
        serial_write_dec(timer_ticks());
        serial_write("\n");
        w->anim_open = 0;
    }
    for (int i = 0; motion && i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (!w->min || w->anim_min == 0 ||
            anim_steps(w->anim_min, ANIM_OPEN_TICKS) != ANIM_STEPS)
            continue;
        serial_write("wm: min done tick ");
        serial_write_dec(timer_ticks());
        serial_write("\n");
        w->anim_min = 0;
    }

    /* Push the recomputed region to the display in one pass, and say how big
     * that region was - the honest number the tests read. A structural frame
     * flips the whole screen; otherwise each damage rect is blitted, and a frame
     * that wanted more rects than fit pushes the whole union box instead (the
     * recompose already covered it, and bb outside the box is last frame's
     * unchanged content, so one big rect is correct - just blits more). */
    uint64_t area;
    int n;
    if (full) {
        area = gfx_flip();
        n = 1;
    } else if (dmg_overflow) {
        area = gfx_flip_rect(dmg_x0, dmg_y0, dmg_x1 - dmg_x0, dmg_y1 - dmg_y0);
        n = 1;
    } else {
        area = 0;
        n = dmg_n;
        for (int i = 0; i < dmg_n; i++)
            area += gfx_flip_rect(dmg[i].x, dmg[i].y, dmg[i].w, dmg[i].h);
    }
    gfx_reset_clip();

    serial_write("gfx: flip ");
    serial_write_dec((uint64_t)n);
    serial_write(" rects, ");
    serial_write_dec(area);
    serial_write(" px");
    /* The ambient suffix is how a test tells background motion from the frame
     * it caused: damage assertions exclude these lines, the motion test wants
     * them. A phase row is written only when the picture actually moved. */
    if (ambient)
        serial_write(" [ambient]");
    else if (anim_frame)
        serial_write(" [anim]");
    serial_write("\n");
    if (phase != wall_painted_phase) {
        serial_write("wm: wallpaper phase ");
        serial_write_dec(phase);
        serial_write("\n");
    }

    prev_mx = mx;
    prev_my = my;
    prev_menu_open = menu_open;
    prev_cal_open = cal_open;
    prev_run_open = run_open;
    prev_ctx_open = ctx_open;
    run_dirty = 0;
    prev_sw_open = sw_open;
    painted_once = 1;
    wall_painted_phase = phase;
}

