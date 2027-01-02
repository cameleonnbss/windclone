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
#include "wcabi.h"

char wc_clip[2048] = {0};
int  wc_clip_len = 0;
#include "i18n.h"
#include "sha256.h"
#include "disk.h"
#include "kmalloc.h"
#include "perf.h"
#include "sysinfo.h"

extern char term_title_buf[96];
extern uint32_t term_bg_color;
#include "explorer.h"
#include "win32.h"
#include "fileclip.h"
#include "net.h"
#include "calcwin.h"
#include "notewin.h"
#include "sticky.h"
static void open_fixed(int id);
#include "font8.h"
#include "gfx.h"
#include "icons.h"
#include "keyboard.h"
#include "log.h"
#include "mouse.h"
#include "power.h"
#include "proc.h"
#include "rtc.h"
#include "htmlui.h"
#include "settings.h"
#include "startmenu.h"
#include "installer.h"
#include "paint.h"
#include "wincraft.h"
#include "doom.h"
#include "tetris.h"
#include "solitaire.h"
#include "taskmgr.h"
#include "mediawin.h"
#include "storewin.h"
#include "photowin.h"
#include "user/inflate.h"
#include "user/jpeg.h"
#include "pdfwin.h"
#include "wordpad.h"
#include "settings.h"
#include "rtc.h"
#include "weatherwin.h"
#include "recorder.h"
#include "audio.h"
#include "eventlog.h"
#include "controlwin.h"
#include "devmgr.h"
#include "regedit.h"
#include "snipwin.h"
#include "calendarwin.h"
#include "camera.h"
#include "contacts.h"
#include "phone.h"
#include "todo.h"
#include "clockwin.h"
#include "videowin.h"
#include "state.h"
#include "tmpfs.h"
#include "serial.h"
#include "shell.h"
#include "string.h"
#include "timer.h"
#include "vfs.h"
#include "version.h"
#include "wallpaper_data.h"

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
static uint32_t accent_main = 0x0078D4;
static uint32_t accent_deep = 0x005FB8;
static int accent_idx;

#define C_WALL_TOP    (ui_theme ? gfx_rgb(0x1A, 0x1A, 0x2E) : gfx_rgb(0x2E, 0x6F, 0xD6))
#define C_WALL_BOTTOM (ui_theme ? gfx_rgb(0x05, 0x05, 0x10) : gfx_rgb(0x0A, 0x27, 0x5E))
#define C_TASKBAR     (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (ui_theme ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3)))
#define C_ACCENT      (gfx_contrast_on() ? gfx_rgb(0xFF, 0xD7, 0x00) : accent_main)
#define C_ACCENT_DEEP (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0x00) : accent_deep)
#define C_CLOSE       (gfx_contrast_on() ? gfx_rgb(0xFF, 0x30, 0x30) : gfx_rgb(0xC4, 0x2B, 0x1C))
/* Windows 11 Mica caption: a light grey strip in light mode and the same
 * #202020 family as the dark body in dark mode, never a slab of accent blue.
 * The accent stays on the focus rings, the taskbar indicator and selection. */
#define C_TITLE       (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (ui_theme ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xF3, 0xF3, 0xF3)))
#define C_TITLE_HOT   (gfx_contrast_on() ? gfx_rgb(0x30, 0x30, 0x00) : (ui_theme ? gfx_rgb(0x2E, 0x2E, 0x2E) : gfx_rgb(0xE9, 0xE9, 0xE9)))
#define C_CAP_GLYPH   (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0xFF) : (ui_theme ? gfx_rgb(0xE0, 0xE0, 0xE0) : gfx_rgb(0x1A, 0x1A, 0x1A)))
#define C_BODY        (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (ui_theme ? gfx_rgb(0x20, 0x20, 0x20) : gfx_rgb(0xFF, 0xFF, 0xFF)))
#define C_CONSOLE     gfx_rgb(0x0B, 0x12, 0x1B)
#define C_INK         (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0xFF) : (ui_theme ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A)))
#define C_MUTED       (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0x00) : (ui_theme ? gfx_rgb(0xB0, 0xB0, 0xB0) : gfx_rgb(0x5F, 0x5F, 0x5F)))
#define C_CHROME_EDGE (gfx_contrast_on() ? gfx_rgb(0xFF, 0xFF, 0xFF) : (ui_theme ? gfx_rgb(0x3D, 0x3D, 0x3D) : gfx_rgb(0xE5, 0xE5, 0xE5)))
#define C_HOVER       (gfx_contrast_on() ? gfx_rgb(0x33, 0x33, 0x00) : (ui_theme ? gfx_rgb(0x2E, 0x2E, 0x2E) : gfx_rgb(0xEA, 0xEA, 0xEA)))
#define C_FIELD       (gfx_contrast_on() ? gfx_rgb(0x00, 0x00, 0x00) : (ui_theme ? gfx_rgb(0x2D, 0x2D, 0x2D) : gfx_rgb(0xFF, 0xFF, 0xFF)))
#define C_WHITE       gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_BLACK       gfx_rgb(0x00, 0x00, 0x00)

/* How translucent each glass panel is: 0 is a window into the wallpaper, 255 is
 * a flat colour. These are the two numbers that decide whether the desktop looks
 * like it has acrylic in it, so they are named rather than buried in a call. */
#define A_TASKBAR     218
#define A_PANEL       232
#define A_SHADOW      128      /* the soft drop under a window, blended in     */
#define WIN_RADIUS    8       /* corner radius of a window and of every panel */

#define TASKBAR_H   48
#define SHOWDESK_W  10
int taskbar_at_top = 0;
int taskbar_seconds = 0;
int taskbar_small_icons = 0;
int taskbar_autohide = 0;
static int taskbar_hidden = 0;

/* Logical monitors for the per-monitor Mica signature. The default is one
 * monitor covering the framebuffer; /monitors.ini with count=2 splits the
 * desktop into two side-by-side logical screens so a window moved across the
 * midpoint changes monitor, backdrop crop and tint signature. */
#define DESK_MON_MAX 4
static int monitor_count = 1;
static void monitors_reload(void)
{
    int count = 1;
    if (gfx_screen_count() > 1) {
        count = gfx_screen_count();
    } else {
        char buf[128];
        int n = state_load("/monitors.ini", buf, (int)sizeof buf - 1);
        if (n > 0) {
            buf[n] = '\0';
            for (int i = 0; i < n; i++) {
                if (buf[i] == 'c' && i + 6 <= n && buf[i + 1] == 'o' && buf[i + 2] == 'u' &&
                    buf[i + 3] == 'n' && buf[i + 4] == 't' && buf[i + 5] == '=') {
                    int v = 0, any = 0, k = i + 6;
                    while (k < n && buf[k] >= '0' && buf[k] <= '9') { v = v * 10 + (buf[k] - '0'); k++; any = 1; }
                    if (any) count = v;
                    break;
                }
            }
        }
    }
    if (count < 1) count = 1;
    if (count > DESK_MON_MAX) count = DESK_MON_MAX;
    static int logged = -1;
    monitor_count = count;
    if (logged != count) {
        logged = count;
        serial_write("wm: monitors count=");
        serial_write_dec((uint64_t)count);
        serial_write("\n");
    }
}
static int monitor_at_point(int cx, int cy, int W, int H)
{
    if (gfx_screen_count() > 1) return gfx_screen_at(cx, cy);
    (void)cy; (void)H;
    if (monitor_count <= 1 || W <= 0) return 0;
    int m = cx * monitor_count / W;
    if (m < 0) m = 0;
    if (m >= monitor_count) m = monitor_count - 1;
    return m;
}
static void monitor_rect(int m, int W, int H, int *x0, int *y0, int *x1, int *y1)
{
    if (gfx_screen_count() > 1) {
        int rx, ry, rw, rh;
        if (gfx_screen_rect(m, &rx, &ry, &rw, &rh)) {
            *x0 = rx; *y0 = ry; *x1 = rx + rw; *y1 = ry + rh;
            return;
        }
    }
    if (m < 0) m = 0;
    if (m >= monitor_count) m = monitor_count - 1;
    *x0 = (int)((long)W * m / monitor_count);
    *x1 = (int)((long)W * (m + 1) / monitor_count);
    *y0 = 0; *y1 = H;
}
static uint32_t monitor_signature(int m, int W, int H)
{
    uint32_t h = 2166136261u;
    h ^= (uint32_t)(m + 1) * 0x9E3779B1u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (uint32_t)(W * 31 + H * 17 + m * 97);
    return (h ^ (h >> 16)) & 0xFFFFFFu;
}
#define TITLE_H     38
#define BTN_W       46
#define BTN_H       38
#define BTN_DY      0          /* caption buttons fill the title bar */
#define START_X     12
#define START_W     110
#define TASK_X      132        /* first taskbar window button */
#define TASK_W      168
#define TASK_GAP    6
#define RESIZE_EDGE 5          /* px band that counts as a border grab */
#define MIN_W       200        /* floors: keep console/program text usable */
#define MIN_H       120
#define TASKMGR_MIN_W 620      /* Windows 11 Task Manager minimum size */
#define TASKMGR_MIN_H 440
#define SNAP_MARGIN 24         /* drag the title this close to an edge to snap */
/* A double-click is two presses on the same title bar, close in time and in
 * place. 60 ticks is 600 ms - Windows' default is 500 ms and a person with a
 * slow hand can raise it, so the small extra room is deliberate. Four pixels
 * of slop is the same tolerance the desktop this one copies uses. */
#define DBL_CLICK_TICKS 300
#define DBL_SLOP        16

/* Transitions, measured in PIT ticks (100 Hz). Short enough not to delay a
 * click, long enough to read as motion; the wallpaper's own drift is separate
 * and keeps running underneath. */
#define ANIM_OPEN_TICKS 18     /* a program window slides up over 180 ms */
#define ANIM_MENU_TICKS 12     /* the start menu slides in over 120 ms      */
#define ANIM_CLOSE_TICKS 80    /* a closing window shrinks over 800 ms      */
#define ANIM_STEPS      32     /* progress resolution, 0..32                */
#define ANIM_TRAVEL     26     /* pixels of travel at the start             */

enum { WIN_STATUS, WIN_TRASH, WIN_TERM, WIN_EXPLORER, WIN_SETTINGS, WIN_CALC, WIN_NOTE,
       WIN_PAINT, WIN_TASKMGR, WIN_EVENTLOG, WIN_MEDIA, WIN_PHOTOS, WIN_PDF, WIN_WORDPAD,
       WIN_WEATHER, WIN_RECORDER, WIN_CONTROL, WIN_REGEDIT, WIN_DEVMGR, WIN_EXPLORER2,
       WIN_SNIP, WIN_CALENDAR, WIN_CLOCK, WIN_VIDEO, WIN_CAMERA, WIN_CONTACTS, WIN_PHONE, WIN_TODO, WIN_WINCRAFT, WIN_DOOM, WIN_TETRIS, WIN_SOLITAIRE, WIN_STORE, WIN_PROGRAM };
enum { BTN_MIN, BTN_MAX, BTN_CLOSE, BTN_NONE };
/* Which borders a press grabbed, as a bitmask: a corner sets two bits. The
 * body pass never produces RS_TOP (the title bar owns that edge this release). */
enum { RS_NONE = 0, RS_LEFT = 1, RS_RIGHT = 2, RS_TOP = 4, RS_BOTTOM = 8 };
/* Which cursor glyph draw_cursor() paints for a border mask (cursor_shape_id). */
enum { CUR_ARROW, CUR_NS, CUR_EW, CUR_NWSE, CUR_NESW };
/* Where a dragged window snapped to, and what it restores from. 0 is floating;
 * 1/2 are the left/right halves, 3..6 the four corners (top-left, top-right,
 * bottom-left, bottom-right). The pre-snap rect lives in rx/ry/rw/rh. */
enum { SNAP_NONE, SNAP_LEFT, SNAP_RIGHT, SNAP_TL, SNAP_TR, SNAP_BL, SNAP_BR, SNAP_MAX };

/* Three windows are fixed (status, trash, terminal) and live at indices 0..2,
 * their kind equalling their index. Beyond them is a pool of program windows —
 * one per launched program, at indices WIN_FIXED.. — that reuse every piece of
 * chrome below (drag, minimise, maximise, close, taskbar) because they live in
 * the very same wins[]/order[] arrays the hit-test and compositing loops walk.
 * WC_PROG_WIN_MAX matches SHELL_PROG_MAX in shell.c: the shell hands out one
 * text slot at a time, and this is where the window that shows it lives. */
#define WIN_FIXED        33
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
    int desktop;               /* virtual desktop index, -1 = all desktops    */
    int fullscreen;            /* true fullscreen program window (no chrome) */
    int frameless;             /* browser window: draws its own Edge title strip */
    int fx, fy, fw, fh;        /* geometry saved while fullscreen            */
    int fs_prev_max;           /* maximised state before entering fullscreen */
    uint64_t anim_open;        /* tick the open transition began, 0 = settled  */
    uint64_t opened_tick;      /* tick the window was opened (for task mgr)    */
    int paint_slide;           /* last slide a motion frame painted (px down)  */
    uint64_t anim_min;         /* tick the minimise slide began, 0 = settled   */
    int paint_close;           /* last minimise offset a frame painted        */
    uint64_t anim_close;       /* tick the close transition began, 0 = none   */
    int paint_close_anim;      /* last close-shrink step a frame painted     */
    int ex_inst;               /* explorer instance: 0 or 1                   */
    int sd_hidden;             /* hidden by Win+D, so Win+D restores only it  */
    int log_id;                /* stable index for the per-window Mica log */
};

/* Per-window Mica/Acrylic signature and blur log cache (0.1.818), keyed by
 * the window id so animating copies of a window keep the same state. */
static int lg_x[WIN_TOTAL], lg_y[WIN_TOTAL], lg_w[WIN_TOTAL], lg_h[WIN_TOTAL];
static int lg_blur[WIN_TOTAL], lg_mon[WIN_TOTAL];
static char lg_app[WIN_TOTAL][16];

/* App identity used for per-application blur radius and Mica signature. */
static const char *window_blur_key(const struct window *w)
{
    if (w->kind == WIN_TERM || w->kind == WIN_PROGRAM) return "terminal";
    if (w->kind == WIN_EXPLORER || w->kind == WIN_EXPLORER2) return "explorer";
    if (w->kind == WIN_SETTINGS) return "settings";
    return "default";
}

static uint32_t mica_app_signature(uint32_t msig, const char *key)
{
    uint32_t h = msig ^ 0x811C9DC5u;
    while (key != NULL && *key) {
        h ^= (uint8_t)*key++;
        h *= 16777619u;
    }
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return (h ^ (h >> 16)) & 0xFFFFFFu;
}

static struct window wins[WIN_TOTAL];
static int notif_count = 0;
static int notif_open = 0;
static uint64_t notif_last_push = 0;
static int tb_ctx_open = 0;
static int tb_ctx_id = -1;
static int tb_ctx_x = 0, tb_ctx_y = 0;
static int tb_ctx_count = 0;
static int tb_ctx_ids[WIN_TOTAL];
static char tb_ctx_app[32];
static int tb_ctx_sel = -1;   /* ligne selectionnee au clavier dans le jumplist */
static int tb_ctx_kbd = 0;    /* 1 quand la selection vient du clavier */
#define TB_CTX_W 260
#define TB_CTX_HDR 26
#define TB_CTX_ROW 24
#define RECENT_MAX 3
static char recent_files[WIN_TOTAL][RECENT_MAX][64];
static int  recent_count[WIN_TOTAL];
static int tb_ctx_app_recent_id(void)
{
    if (tb_ctx_app[0]) {
        if (strcmp(tb_ctx_app, "explorer") == 0) return WIN_EXPLORER;
        int id = desktop_program_winid(tb_ctx_app);
        return id;
    }
    return tb_ctx_id;
}
static int tb_ctx_recent_n(void)
{
    int id = tb_ctx_app_recent_id();
    return (id >= 0 && id < WIN_TOTAL) ? recent_count[id] : 0;
}
static const char *tb_prog_for_window(int id);
static const char *tb_ctx_prog(void)
{
    if (tb_ctx_app[0]) return tb_ctx_app;
    if (tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL) return tb_prog_for_window(tb_ctx_id);
    return "";
}
static const char *tb_app_title(const char *prog)
{
    int id = desktop_program_winid(prog);
    if (id >= 0 && id < WIN_TOTAL && wins[id].title && wins[id].title[0])
        return wins[id].title;
    if (prog && strcmp(prog, "explorer") == 0) return tr("explorer");
    return prog ? prog : "";
}
#define TB_CTX_ITEMS 4
static int tb_ctx_base_height(void)
{
    int rn = tb_ctx_recent_n();
    return TB_CTX_HDR + (tb_ctx_count > 1 ? tb_ctx_count * TB_CTX_ROW : 0) +
           (rn > 0 ? (rn + 1) * TB_CTX_ROW : 0) + 3 * TB_CTX_ROW + 6;
}
static int tb_ctx_height(void)
{
    return tb_ctx_base_height() + TB_CTX_ROW;
}
static void tb_ctx_menu_rect(int W, int H, int *x, int *y)
{
    int h = tb_ctx_height();
    int bx = tb_ctx_x, by = tb_ctx_y - tb_ctx_base_height();
    int mx = bx, my = by;
    if (mx + TB_CTX_W > W) mx = W - TB_CTX_W - 4;
    if (mx < 4) mx = 4;
    if (my < 4) my = 4;
    if (my + h > H - 4) my = H - 4 - h;
    *x = mx; *y = my;
}

/* Menu Liens rapides (Win+X), panneau Windows 11 ancre en bas a gauche. */
#define QL_W 272
#define QL_ROW 34
#define QL_PAD 8
#define QL_ROWS 8
static int quicklink_open = 0, quicklink_sel = 0, quicklink_kbd = 0;
/* Ecran « Arreter ou se connecter » (0.1.872) : liste des comptes + actions. */
static int power_screen = 0;
static int power_focus = 0;   /* account index (zone 0) or button index (zone 1) */
static int power_sel = 0;     /* selected account */
static int power_zone = 0;    /* 0 accounts, 1 actions */
#define POWER_SCR_W 560
#define POWER_SCR_H 536
#define POWER_ACC_ROW 40
#define POWER_BTN_H 34
#define POWER_NBTN 4
static void power_screen_open(void);
static void power_screen_key(int ch);
static void power_screen_press(int mx, int my, int W, int H);
static void power_screen_cancel(void);
static void draw_power_screen(int W, int H);

/* Taskbar tooltip on hover. */
static int tb_thumb_id = -1;
static int tb_thumb_win = -1;
static int tb_thumb_open = 0;
static uint64_t tb_thumb_tick = 0;
static int tb_thumb_x = 0, tb_thumb_y = 0;
static char tb_tip_title[64];
static char tb_tip_state[32];
static int tb_tip_count = 0;
static int tb_tip_app = -1;
#define TB_CARD_W 260
#define TB_CARD_H 210
/* Group hover: one card per window, side by side, each with its own preview. */
#define TB_GRP_MAX      4
#define TB_GRP_CARD_W   216
#define TB_GRP_CARD_H   174
#define TB_GRP_TW       200
#define TB_GRP_TH       116
#define TB_GRP_GAP      8
static int tb_cards_n = 0;
static int tb_card_ids[TB_GRP_MAX];
static int tb_grp_ready[TB_GRP_MAX];
static uint64_t tb_preview_tick = 0;
static void tb_card_rect(int W, int H, int *x, int *y)
{
    int cx = tb_thumb_x - TB_CARD_W / 2;
    if (cx < 4) cx = 4;
    if (cx + TB_CARD_W > W - 4) cx = W - 4 - TB_CARD_W;
    if (cx < 0) cx = 0;
    int cy = H - TASKBAR_H - 8 - TB_CARD_H;
    if (cy < 4) cy = 4;
    *x = cx; *y = cy;
}
static void tb_card_rect_at(int W, int H, int idx, int *x, int *y, int *w, int *h)
{
    if (tb_cards_n <= 1) {
        tb_card_rect(W, H, x, y);
        *w = TB_CARD_W; *h = TB_CARD_H;
        return;
    }
    int total = tb_cards_n * TB_GRP_CARD_W + (tb_cards_n - 1) * TB_GRP_GAP;
    int gx = tb_thumb_x - total / 2;
    if (gx < 4) gx = 4;
    if (gx + total > W - 4) gx = W - 4 - total;
    if (gx < 4) gx = 4;
    int gy = H - TASKBAR_H - 8 - TB_GRP_CARD_H;
    if (gy < 4) gy = 4;
    *x = gx + idx * (TB_GRP_CARD_W + TB_GRP_GAP);
    *y = gy; *w = TB_GRP_CARD_W; *h = TB_GRP_CARD_H;
}
static int tb_card_at(int mx, int my, int W, int H, int *idx)
{
    if (tb_cards_n <= 1) {
        int cx, cy;
        tb_card_rect(W, H, &cx, &cy);
        if (mx >= cx && mx < cx + TB_CARD_W && my >= cy && my < cy + TB_CARD_H) {
            if (idx) *idx = 0;
            return 1;
        }
        return 0;
    }
    for (int i = 0; i < tb_cards_n; i++) {
        int cx, cy, cw, ch;
        tb_card_rect_at(W, H, i, &cx, &cy, &cw, &ch);
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            if (idx) *idx = i;
            return 1;
        }
    }
    return 0;
}
static int tb_restore_id = -1;
static int tb_pinned[WIN_TOTAL];
#define TB_APP_MAX 12
#define TB_APP_NAME_MAX 24
static char tb_app_pins[TB_APP_MAX][TB_APP_NAME_MAX];
static int tb_app_pin_n;
#define TB_ORD_MAX 40
#define TB_KEY_MAX 40
static char tb_order[TB_ORD_MAX][TB_KEY_MAX];
static int tb_order_n;
static int tb_press_pending, tb_press_id, tb_press_start_x;
static int tb_dragging, tb_drag_index = -1, tb_drop_index = -1;
static char tb_drag_key[TB_KEY_MAX];
struct tb_btn {
    int kind;       /* 0 app pin, 1 window group */
    int id;         /* window id for kind 1 */
    int app_idx;    /* tb_app_pins index for kind 0 */
    int n;
    int ids[WIN_TOTAL];
    char key[TB_KEY_MAX];
};
static void launch_program(const char *p);

/* The two shell windows added in v0.1.74; their bodies are drawn with the same
 * primitives as every other window, further down this file. */

static int order[WIN_TOTAL] = { WIN_STATUS, WIN_TERM, WIN_TRASH,
                                WIN_EXPLORER, WIN_SETTINGS, WIN_CALC, WIN_NOTE,
                                WIN_PAINT, WIN_TASKMGR, WIN_EVENTLOG, WIN_MEDIA,
                                WIN_PHOTOS, WIN_PDF, WIN_WORDPAD, WIN_WEATHER, WIN_RECORDER,
                                WIN_CONTROL, WIN_REGEDIT, WIN_DEVMGR, WIN_EXPLORER2,
                                WIN_SNIP, WIN_CALENDAR, WIN_CLOCK, WIN_VIDEO,
                                WIN_CAMERA, WIN_CONTACTS, WIN_PHONE, WIN_TODO,
                                WIN_WINCRAFT, WIN_DOOM, WIN_TETRIS, WIN_SOLITAIRE, WIN_STORE,
                                WIN_PROGRAM, WIN_PROGRAM + 1, WIN_PROGRAM + 2,
                                WIN_PROGRAM + 3, WIN_PROGRAM + 4, WIN_PROGRAM + 5 };  /* back -> front */
static int dragging, grab_dx, grab_dy, drag_win;
static int drag_restore = 0;
static int drag_was_max = 0;   /* press on a maximised title; restore on move */
static char drag_file[128];
static int drag_file_active = 0;
static int dnd_src_inst = 0;
static int drag_armed, drag_arm_x, drag_arm_y;
static int drag_grab_x, drag_grab_y, drag_grab_w; /* maximised restore under cursor */
static int drag_cancel_win, drag_cancel_x, drag_cancel_y, drag_cancel_w, drag_cancel_h;
static int drag_cancel_snap, drag_cancel_max;
static int resizing, resize_win, resize_mask, resize_changed;
static int resize_cancel_x, resize_cancel_y, resize_cancel_w, resize_cancel_h;
static int resize_cancel_snap, resize_cancel_max;
static int prev_left;
/* The last title-bar press, kept only to recognise the second press of a
 * double-click: which window, which tick, and where. -1 means no candidate,
 * and a click that is not a double-click always replaces it, so a slow second
 * click starts a fresh pair instead of completing an old one. */
static int dbl_id = -1;
static int dbl_snapped = 0;
static uint64_t dbl_tick;
static int dbl_x, dbl_y;
/* Double-click recognition on a resize border: a second press on the same
 * edge is swallowed so a border never maximises or restarts a resize. */
static int edge_dbl_id = -1;
static uint64_t edge_dbl_tick;
static int edge_dbl_x, edge_dbl_y;

/* Defined with the input code below; the system-key handler lives above it and
 * Win+D is the same action as the start menu's "show desktop" row. */
static void toggle_show_desktop(void);
static int task_button_at(int mx, int my, int W, int H);
static void taskbar_ini_save(void);
static int taskbar_group_x(int W);
static int taskbar_first_app_x(int W);
static int tray_chevron_x(int W);
/* Defined with the context menu below; the menu's own row actions and the
 * title-bar close button both go through it. */
static void close_window(int id);
/* Quick Link menu (Win+X) and taskbar jumplist, defined with the input code. */
static void quicklink_close(void);
static void quicklink_activate(int row, int W, int H);
static void taskbar_ctx_new_window(void);
/* Which snap zone the drag preview is showing, 0 for none. Only a change is
 * logged, so a drag along an edge says it once instead of once per mouse
 * packet - and the release that snaps is still the existing `wm: snapped`
 * line, not a second kind of evidence for the same gesture. */
static int prev_snap_preview;

/* Snap layouts popup (Windows 11: hover the maximise button). */
static int snap_layout_open = 0;
static int snap_layout_pinned = 0;
static int snap_layout_win = -1;
static int snap_layout_x = 0, snap_layout_y = 0;
static uint64_t snap_layout_hover_tick = 0;
static int snap_layout_hover_win = -1;

/* Clipboard history (Win+V). */
#define CLIP_HIST_N 8
static char clip_hist[CLIP_HIST_N][2048];
static int  clip_hist_len[CLIP_HIST_N];
static int  clip_hist_pinned[CLIP_HIST_N];
static int  clip_hist_count = 0;
static int  clip_hist_open = 0;
static void clip_hist_save(void);

static int clip_hist_pinned_count(void)
{
    int n = 0;
    for (int i = 0; i < clip_hist_count; i++) if (clip_hist_pinned[i]) n++;
    return n;
}

static void clip_hist_delete(int idx)
{
    if (idx < 0 || idx >= clip_hist_count) return;
    for (int i = idx; i < clip_hist_count - 1; i++) {
        clip_hist_len[i] = clip_hist_len[i + 1];
        clip_hist_pinned[i] = clip_hist_pinned[i + 1];
        for (int j = 0; j < clip_hist_len[i]; j++) clip_hist[i][j] = clip_hist[i + 1][j];
        clip_hist[i][clip_hist_len[i]] = '\0';
    }
    clip_hist_count--;
    clip_hist_len[clip_hist_count] = 0;
    clip_hist_pinned[clip_hist_count] = 0;
    clip_hist[clip_hist_count][0] = '\0';
    clip_hist_save();
    serial_write("wm: clipboard history deleted idx=");
    serial_write_dec((uint64_t)idx);
    serial_write(" entries=");
    serial_write_dec((uint64_t)clip_hist_count);
    serial_write("\n");
    klog("wm: clipboard history deleted idx=%d entries=%d", idx, clip_hist_count);
}

static void clip_hist_toggle_pin(int idx)
{
    if (idx < 0 || idx >= clip_hist_count) return;
    clip_hist_pinned[idx] = !clip_hist_pinned[idx];
    clip_hist_save();
    serial_write(clip_hist_pinned[idx] ? "wm: clipboard history pinned idx=" :
                                        "wm: clipboard history unpinned idx=");
    serial_write_dec((uint64_t)idx);
    serial_write(" pinned=");
    serial_write_dec((uint64_t)clip_hist_pinned_count());
    serial_write("\n");
    klog("wm: clipboard history %s idx=%d pinned=%d",
         clip_hist_pinned[idx] ? "pinned" : "unpinned", idx, clip_hist_pinned_count());
}

/* Desktop item Properties modal (Alt+Enter or context menu). */
static int  desk_props_open = 0;
static int  desk_props_tab = 0;   /* 0 general, 1 details, 2 security */
static char desk_props_name[64];
static char desk_props_path[128];
static char desk_props_parent[128];
static char desk_props_date[24];
static char desk_props_type[40];
static unsigned long long desk_props_size = 0;
static unsigned long long desk_props_total = 0;
static int  desk_props_dir = 0;
static int  desk_props_writable = 0;
static int  desk_props_items = 0;
static void desk_props_open_path(const char *path);
static int  desk_props_click(int mx, int my, int W, int H);
static void draw_desk_props(int W, int H);
static int search_open, search_dirty;
static int widgets_open;
static int help_html_open;
static char help_html_path[96];
static void draw_widgets(int W, int H);
static void draw_html_help(int W, int H);
static int widgets_btn_w(int W)
{
    int x = taskbar_group_x(W);
    int w = x - 24;
    if (w > 156) w = 156;
    if (w < 64) return 0;
    return w;
}
static void widgets_rect(int W, int H, int *x, int *y, int *w, int *h)
{
    (void)W;
    *w = 300; *h = 300;
    *x = 12;
    *y = H - TASKBAR_H - *h - 8;
    if (*y < 4) *y = 4;
}

/* Virtual desktops. */
#define VDESK_MAX 4
static int current_desktop = 0;
static int desktop_count = 1;
static int prev_cursor_mask;   /* last border mask the cursor showed (for the edge) */
static int laid_out;

/* The cursor's previous position, so the box it is leaving is always part of
 * the damage (that is what stops a cursor trail), plus whether a frame has ever
 * been composited (the very first one has no back buffer to update, so it is
 * whole-screen). `prev_menu_open` catches the panel appearing or vanishing. */
static int prev_mx = -1, prev_my = -1;
static int prev_menu_open;
static int qs_open, power_open, prev_qs_open, prev_power_open;
static int tray_hidden_open, prev_tray_hidden_open;
static int mixer_open;
static int mixer_vol[WIN_TOTAL];
static int mixer_mute[WIN_TOTAL];
static int mixer_ready;

/* Accessibility magnifier: 100 = off, otherwise 200/300/400 %. The viewport
 * is derived from the cursor so the visible zone follows the pointer. */
static int magnify_zoom = 100;
static int magnify_last_left = -1, magnify_last_top = -1, magnify_last_zoom = -1;
static int secure_open = 0;
static int power_confirm = 0; /* 0 none, 1 reboot, 2 shutdown */
static int shutdown_box = 0; /* Alt+F4 on desktop */
static int shutdown_sel = 0; /* 0 Arreter, 1 Redemarrer, 2 Annuler */
static int tv_open, prev_tv_open;
static void perform_menu_action(int action);
static int trash_count(void);
static int login_active = 1;
static int oobe_active = 0;
static char oobe_name[32] = "";
static int oobe_name_len = 0;
static int oobe_lang = 1;   /* 0 fr, 1 en */
static int oobe_theme = 0;  /* 0 light, 1 dark */

static int install_active = 0;
static void login_key(int ch);
static void oobe_key(int ch);
static void login_lock(void);
static void login_switch_user(void);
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
    int old_top = order[WIN_TOTAL - 1];
    serial_write("wm: window raised pid ");
    serial_write_dec((uint64_t)(id >= 0 && id < WIN_TOTAL ? wins[id].pid : 0));
    serial_write("\n");
    serial_write("wm: window raised id=");
    serial_write_dec((uint64_t)(id >= 0 ? id : -1));
    serial_write("\n");
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (order[i] != id)
            continue;
        for (int j = i; j < WIN_TOTAL - 1; j++)
            order[j] = order[j + 1];
        order[WIN_TOTAL - 1] = id;
        if (old_top != id && id >= 0 && id < WIN_TOTAL) {
            serial_write("wm: active window '");
            serial_write(wins[id].title ? wins[id].title : "");
            serial_write("' border=accent shadow=strong\n");
        }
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
        if (w->open && !w->min && !w->anim_close &&
            (w->desktop == -1 || w->desktop == current_desktop))
            return order[i];
    }
    return -1;
}

/* True when the focused window is a program in true fullscreen. The taskbar is
 * hidden and clicks belong to that program alone while this holds. */
static int fullscreen_program_active(void)
{
    int id = focused();
    return id >= 0 && wins[id].open && !wins[id].min &&
           wins[id].kind == WIN_PROGRAM && wins[id].fullscreen;
}

static int fullscreen_photo_active(void)
{
    int id = focused();
    return id >= 0 && wins[id].open && !wins[id].min &&
           wins[id].kind == WIN_PHOTOS && wins[id].fullscreen;
}

/* WinCraft in true fullscreen (F11): no chrome, no taskbar, clicks are game
 * clicks. Unlike a ring-3 program window the game still needs the pointer. */
static int fullscreen_wincraft_active(void)
{
    int id = focused();
    return id >= 0 && wins[id].open && !wins[id].min &&
           wins[id].kind == WIN_WINCRAFT && wins[id].fullscreen;
}

static void toggle_wincraft_fullscreen(int id)
{
    struct window *w = &wins[id];
    int W = gfx_width(), H = gfx_height();
    if (!w->fullscreen) {
        w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
        w->fs_prev_max = w->max;
        w->max = 0; w->snap = SNAP_NONE;
        w->fullscreen = 1;
        w->x = 0; w->y = 0; w->w = W; w->h = H;
    } else {
        w->fullscreen = 0;
        w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh;
        w->max = w->fs_prev_max;
    }
    painted_once = 0;
    serial_write(w->fullscreen ? "wm: fullscreen on\n" : "wm: fullscreen off\n");
    klog("wm: wincraft fullscreen %s", w->fullscreen ? "on" : "off");
}

/* ---- game fullscreen + relative mouse capture (v0.1.590) ------------- */
static int is_game_kind(int kind)
{
    return kind == WIN_DOOM || kind == WIN_TETRIS || kind == WIN_SOLITAIRE;
}

static int fullscreen_game_active(void)
{
    int id = focused();
    return id >= 0 && wins[id].open && !wins[id].min &&
           is_game_kind(wins[id].kind) && wins[id].fullscreen;
}

/* Alt+Enter / F11 on a game window: the same simulated fullscreen WinCraft
 * already has, with the window rect saved so a second chord (or a focus loss)
 * restores it exactly. */
static void toggle_game_fullscreen(int id)
{
    struct window *w = &wins[id];
    int W = gfx_width(), H = gfx_height();
    if (!w->fullscreen) {
        w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
        w->fs_prev_max = w->max;
        w->max = 0; w->snap = SNAP_NONE;
        w->fullscreen = 1;
        w->x = 0; w->y = 0; w->w = W; w->h = H;
    } else {
        w->fullscreen = 0;
        w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh;
        w->max = w->fs_prev_max;
    }
    painted_once = 0;
    serial_write(w->fullscreen ? "wm: fullscreen on\n" : "wm: fullscreen off\n");
    serial_write(w->fullscreen ? "wm: game fullscreen on\n" : "wm: game fullscreen off\n");
    klog("wm: game fullscreen %s", w->fullscreen ? "on" : "off");
}

static int game_mouse_capture;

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
static int win_is_explorer(int id)
{
    return id >= 0 && id < WIN_TOTAL && wins[id].open && wins[id].kind == WIN_EXPLORER;
}


int desktop_explorer_focused(void)
{
    return win_is_explorer(focused());
}

int desktop_photos_focused(void)
{
    int id = focused();
    return id >= 0 && id < WIN_TOTAL && wins[id].open && wins[id].kind == WIN_PHOTOS;
}

int desktop_calc_focused(void)
{
    int id = focused();
    return id >= 0 && id < WIN_TOTAL && wins[id].open && wins[id].kind == WIN_CALC;
}

int desktop_notewin_focused(void)
{
    int id = focused();
    return id >= 0 && wins[id].kind == WIN_NOTE;
}

int desktop_delete_shortcut_owned(void)
{
    int id = focused();
    return id < 0 || win_is_explorer(id);
}

int desktop_ctrl_shortcut_owned(void)
{
    int id = focused();
    if (id < 0)
        return 1;   /* bare desktop owns Ctrl+C/X/V for its file selection */
    int k = wins[id].kind;
    return k == WIN_EXPLORER || k == WIN_WORDPAD || k == WIN_NOTE || k == WIN_PAINT;
}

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

/* 1 when the focused window is the terminal: keyboard.c sends the terminal
 * copy/paste chords (Ctrl+Shift+C / Ctrl+Shift+V) only then (issue #84). */
int desktop_term_focused(void)
{
    int id = focused();
    return id >= 0 && wins[id].kind == WIN_TERM;
}

static void clamp_to_desktop(struct window *w, int W, int H)
{
    if (w->x < 0) w->x = 0;
    if (w->y < 0) w->y = 0;
    if (w->x + w->w > W) w->x = W - w->w;
    if (!taskbar_at_top && w->y + w->h > H - TASKBAR_H) w->y = H - TASKBAR_H - w->h;
    if (taskbar_at_top && w->y < TASKBAR_H) w->y = TASKBAR_H;
}

static void desktop_persist_windows(void)
{
    char buf[4096]; int p = 0;
    for (int i = 0; i < WIN_TOTAL && p < 3950; i++) {
        struct window *w = &wins[i];
        if (w->w <= 0 || w->h <= 0 || w->title == NULL || w->title[0] == '\0') continue;
        char line[160]; int l = 0;
        int vals[10] = { i, w->x, w->y, w->w, w->h, w->max,
                        w->rx, w->ry, w->rw, w->rh };
        for (int k = 0; k < 10; k++) {
            if (k) line[l++] = (k == 1) ? '=' : ',';
            int v = vals[k];
            char t[12]; int ti = 0;
            if (v < 0) { line[l++] = '-'; v = -v; }
            if (v == 0) t[ti++] = '0';
            else { while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } }
            while (ti > 0 && l < 150) line[l++] = t[--ti];
        }
        if (l < 158) line[l++] = '\n';
        for (int k = 0; k < l && p < 4040; k++) buf[p++] = line[k];
    }
    state_save("/windows.ini", buf, p);
    serial_write("wm: window geometry file saved entries=");
    serial_write_dec((uint64_t)p);
    serial_write("\n");
}

static void desktop_load_windows(int W, int H)
{
    char buf[4096];
    int n = state_load("/windows.ini", buf, (int)sizeof buf - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    int restored = 0;
    char *q = buf;
    while (*q) {
        int v[10]; int k = 0;
        while (*q && *q != '\n' && k < 10) {
            int neg = 0;
            if (*q == '-') { neg = 1; q++; }
            int x = 0, any = 0;
            while (*q >= '0' && *q <= '9') { x = x * 10 + (*q - '0'); q++; any = 1; }
            if (!any) break;
            v[k++] = neg ? -x : x;
            if (*q == '=' || *q == ',') q++;
        }
        while (*q && *q != '\n') q++;
        if (*q == '\n') q++;
        if (k < 10) continue;
        int id = v[0];
        if (id < 0 || id >= WIN_TOTAL) continue;
        struct window *w = &wins[id];
        if (w->w <= 0 || w->h <= 0 || w->title == NULL || w->title[0] == '\0') continue;
        int minw = (id == WIN_TASKMGR) ? TASKMGR_MIN_W : MIN_W;
        int minh = (id == WIN_TASKMGR) ? TASKMGR_MIN_H : MIN_H;
        if (v[3] < minw || v[4] < minh) continue;
        /* Keep the saved rectangle inside the current virtual desktop. */
        w->x = v[1]; w->y = v[2]; w->w = v[3]; w->h = v[4]; w->max = v[5] ? 1 : 0;
        w->rx = v[6]; w->ry = v[7]; w->rw = v[8]; w->rh = v[9];
        clamp_to_desktop(w, W, H);
        int sidx = gfx_screen_at(w->x + w->w / 2, w->y + w->h / 2);
        serial_write("wm: window geometry restored id=");
        serial_write_dec((uint64_t)id);
        serial_write(" screen=");
        serial_write_dec((uint64_t)sidx);
        serial_write(" x="); serial_write_dec((uint64_t)w->x);
        serial_write(" y="); serial_write_dec((uint64_t)w->y);
        serial_write(" w="); serial_write_dec((uint64_t)w->w);
        serial_write(" h="); serial_write_dec((uint64_t)w->h);
        serial_write("\n");
        restored++;
    }
    if (restored) {
        serial_write("wm: window geometry restored count=");
        serial_write_dec((uint64_t)restored);
        serial_write("\n");
    }
}

/* A resize detaches a tiled window: the tiled rect was not a floating spot,
 * so the next drag or double-click must restore to the size the user just
 * made by hand, not back to the pre-snap rectangle. */
static void snap_detach_for_resize(struct window *w)
{
    if (w->snap != SNAP_NONE) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        w->snap = SNAP_NONE;
        klog("wm: snap detached");
    }
}

static void set_maximised(struct window *w, int on, int W, int H)
{
    if (on == w->max)
        return;
    if (on) {
        /* A tiled window already holds the floating rect it came from; keep
         * it so Win+Up then Win+Down returns there instead of to the tile. */
        if (w->snap == SNAP_NONE) {
            w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        }
        /* Maximise on the physical screen that holds the window, not across
         * the whole virtual desktop. */
        int sidx = gfx_screen_at(w->x + w->w / 2, w->y + w->h / 2);
        int sx = 0, sy = 0, sw = W, sh = H;
        gfx_screen_rect(sidx, &sx, &sy, &sw, &sh);
        w->x = sx; w->y = sy + (taskbar_at_top ? TASKBAR_H : 0);
        w->w = sw; w->h = sh - TASKBAR_H;
        w->max = 1;
        w->fullscreen = 0;
        klog("wm: window maximised");
        serial_write("wm: maximize screen ");
        serial_write_dec((uint64_t)sidx);
        serial_write(" x="); serial_write_dec((uint64_t)w->x);
        serial_write(" y="); serial_write_dec((uint64_t)w->y);
        serial_write(" w="); serial_write_dec((uint64_t)w->w);
        serial_write(" h="); serial_write_dec((uint64_t)w->h);
        serial_write("\n");
        desktop_persist_windows();
    } else {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
        w->max = 0;
        w->fullscreen = 0;
        w->snap = SNAP_NONE;
        klog("wm: window restored");
        serial_write("wm: title rect ");
        serial_write_dec((uint64_t)w->x);
        serial_write(",");
        serial_write_dec((uint64_t)w->y);
        serial_write(",");
        serial_write_dec((uint64_t)w->w);
        serial_write(",");
        serial_write_dec((uint64_t)w->h);
        serial_write("\n");
        desktop_persist_windows();
    }
}

/* Where a program window's content area lives on screen. A normal window has
 * the same inset the compositor paints with; a fullscreen program drops the
 * title bar and taskbar and gets the whole screen. The painter, the click
 * latch and SYS_WM_POINTER all call this one helper so they cannot disagree. */
static void program_content_rect(const struct window *w, int *x, int *y,
                                 int *cw, int *ch)
{
    if (w->fullscreen || w->frameless) {
        *x = w->x; *y = w->y; *cw = w->w; *ch = w->h;
    } else {
        *x = w->x + 14; *y = w->y + TITLE_H + 12;
        *cw = w->w - 28; *ch = w->h - TITLE_H - 20;
        if (*cw < 1) *cw = 1;
        if (*ch < 1) *ch = 1;
    }
}

/* One unconsumed click for the focused program window. A click in the body is
 * latched here so a polling program (browser, video player) sees it even if
 * press and release happen between two of its polls. */
static int prog_click_pid = -1;
static int prog_click_x, prog_click_y;
static int prog_click_pending = 0;
static int prog_right_pid = -1;
static int prog_right_x, prog_right_y;
static int prog_right_pending = 0;
static int prog_middle_pid = -1;
static int prog_middle_x, prog_middle_y;
static int prog_middle_pending = 0;
static int prog_wheel_pid = -1;
static int prog_wheel_pending = 0;
extern void win32_wheel_push(int dz);

int desktop_wheel_take(int pid)
{
    if (prog_wheel_pending == 0 || prog_wheel_pid != pid)
        return 0;
    int d = prog_wheel_pending;
    prog_wheel_pending = 0;
    prog_wheel_pid = -1;
    return d;
}

static void record_program_click(const struct window *w, int mx, int my)
{
    if (w->kind != WIN_PROGRAM || w->pid <= 0)
        return;
    int cx, cy, cw, ch;
    program_content_rect(w, &cx, &cy, &cw, &ch);
    prog_click_pid = w->pid;
    prog_click_x = mx - cx;
    prog_click_y = my - cy;
    prog_click_pending = 1;
}

static void record_program_right_click(const struct window *w, int mx, int my)
{
    if (w->kind != WIN_PROGRAM || w->pid <= 0)
        return;
    int cx, cy, cw, ch;
    program_content_rect(w, &cx, &cy, &cw, &ch);
    prog_right_pid = w->pid;
    prog_right_x = mx - cx;
    prog_right_y = my - cy;
    prog_right_pending = 1;
}

/* Middle click in a program window body (tab strip: close tab, like Edge). */
static void record_program_middle_click(const struct window *w, int mx, int my)
{
    if (w->kind != WIN_PROGRAM || w->pid <= 0)
        return;
    int cx, cy, cw, ch;
    program_content_rect(w, &cx, &cy, &cw, &ch);
    prog_middle_pid = w->pid;
    prog_middle_x = mx - cx;
    prog_middle_y = my - cy;
    prog_middle_pending = 1;
}

int desktop_toggle_kind_fullscreen(int kind)
{
    int W = gfx_width(), H = gfx_height();
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (!w->open || w->kind != kind)
            continue;
        int on = !w->max;
        set_maximised(w, on, W, H);
        klog(on ? "wm: window fullscreen on" : "wm: window fullscreen off");
        return on;
    }
    return -1;
}

int desktop_media_fullscreen_toggle(void)
{
    return desktop_toggle_kind_fullscreen(WIN_MEDIA);
}

int desktop_photo_fullscreen_toggle(void)
{
    int W = gfx_width(), H = gfx_height();
    struct window *w = &wins[WIN_PHOTOS];
    if (!w->open || w->min) return -1;
    int on = !w->fullscreen;
    if (on) {
        w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
        w->fs_prev_max = w->max;
        w->x = 0; w->y = 0; w->w = W; w->h = H;
        w->max = 1; w->fullscreen = 1; w->snap = SNAP_NONE;
        w->anim_open = 0;
        photowin_set_fullscreen(1);
        serial_write("photo: fullscreen on\n");
        klog("wm: window fullscreen on");
    } else {
        w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh;
        w->max = 0; w->fullscreen = 0; w->snap = SNAP_NONE;
        w->anim_open = 0;
        photowin_set_fullscreen(0);
        serial_write("photo: fullscreen off\n");
        klog("wm: window fullscreen off");
    }
    painted_once = 0;
    return on;
}

int desktop_toggle_fullscreen(int pid)
{
    int W = gfx_width(), H = gfx_height();
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (!w->open || w->kind != WIN_PROGRAM || w->pid != pid)
            continue;
        int on = !w->fullscreen;
        if (on) {
            w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
            w->fs_prev_max = w->max;
            w->x = 0; w->y = 0; w->w = W; w->h = H;
            w->max = 1; w->fullscreen = 1; w->snap = SNAP_NONE;
            if (!w->fs_prev_max)
                klog("wm: window maximised");
            klog("wm: window fullscreen on");
        } else {
            w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh;
            w->max = w->fs_prev_max; w->fullscreen = 0; w->snap = SNAP_NONE;
            klog("wm: window restored");
            klog("wm: window fullscreen off");
        }
        painted_once = 0;
        return on;
    }
    return -1;
}

static uint64_t anim_clock(void);

int desktop_window_caption(int pid, int action)
{
    int W = gfx_width(), H = gfx_height();
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (!w->open || w->kind != WIN_PROGRAM || w->pid != pid)
            continue;
        if (action == 0) {
            if (w->min) return 0;
            w->min = 1;
            w->anim_min = anim_clock();
            w->paint_close = 0;
            klog("wm: window minimised");
            serial_write("wm: min start tick ");
            serial_write_dec(w->anim_min);
            serial_write("\n");
            return 0;
        }
        if (action == 1) {
            if (w->fullscreen)
                desktop_toggle_fullscreen(pid);
            else
                set_maximised(w, !w->max, W, H);
            return w->max ? 1 : 0;
        }
    }
    return -WC_ENOENT;
}

int desktop_pointer_info(int pid, struct wc_pointer_info *out)
{
    if (out == 0)
        return WC_EINVAL;
    int id = -1;
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (wins[i].open && !wins[i].min && wins[i].kind == WIN_PROGRAM &&
            wins[i].pid == pid) {
            id = i;
            break;
        }
    }
    if (id < 0)
        return WC_ENOENT;
    struct window *w = &wins[id];
    int cx, cy, cw, ch;
    program_content_rect(w, &cx, &cy, &cw, &ch);
    out->x = mouse_x() - cx;
    out->y = mouse_y() - cy;
    out->width = cw;
    out->height = ch;
    out->left = mouse_left() ? 1 : 0;
    out->clicked = 0;
    out->click_x = 0;
    out->click_y = 0;
    out->fullscreen = w->fullscreen ? 1 : 0;
    /* reserved bits: 1 = Ctrl held, 2 = Shift held (click modifiers) */
    out->reserved = (keyboard_ctrl_down() ? 1 : 0) | (keyboard_shift_down() ? 2 : 0);
    out->right_clicked = 0;
    out->right_click_x = 0;
    out->right_click_y = 0;
    out->middle_clicked = 0;
    out->middle_click_x = 0;
    out->middle_click_y = 0;
    if (prog_click_pending && prog_click_pid == pid) {
        out->clicked = 1;
        out->click_x = prog_click_x;
        out->click_y = prog_click_y;
        prog_click_pending = 0;
    }
    if (prog_right_pending && prog_right_pid == pid) {
        out->right_clicked = 1;
        out->right_click_x = prog_right_x;
        out->right_click_y = prog_right_y;
        prog_right_pending = 0;
    }
    if (prog_middle_pending && prog_middle_pid == pid) {
        out->middle_clicked = 1;
        out->middle_click_x = prog_middle_x;
        out->middle_click_y = prog_middle_y;
        prog_middle_pending = 0;
    }
    return 0;
}

/* v0.1.782: pointer info for a Win32 shell surface opened with pid 0. */
int desktop_win32_pointer(int slot, struct wc_pointer_info *out)
{
    if (out == 0 || slot < 0)
        return WC_EINVAL;
    int id = -1;
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
        if (wins[i].open && !wins[i].min && wins[i].kind == WIN_PROGRAM &&
            wins[i].slot == slot) {
            id = i;
            break;
        }
    }
    if (id < 0)
        return WC_ENOENT;
    struct window *w = &wins[id];
    int cx, cy, cw, ch;
    program_content_rect(w, &cx, &cy, &cw, &ch);
    out->x = mouse_x() - cx;
    out->y = mouse_y() - cy;
    out->width = cw;
    out->height = ch;
    out->left = mouse_left() ? 1 : 0;
    out->clicked = 0;
    out->click_x = 0;
    out->click_y = 0;
    out->fullscreen = w->fullscreen ? 1 : 0;
    out->reserved = (keyboard_ctrl_down() ? 1 : 0) | (keyboard_shift_down() ? 2 : 0);
    out->right_clicked = 0;
    out->right_click_x = 0;
    out->right_click_y = 0;
    out->middle_clicked = 0;
    out->middle_click_x = 0;
    out->middle_click_y = 0;
    return 0;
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
    int top = my <= SNAP_MARGIN;
    if (!left && !right) {
        /* top edge alone -> maximize */
        if (top) return SNAP_MAX;
        return 0;
    }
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

    if (zone == SNAP_MAX) {
        *x = 0; *y = 0; *w = W; *h = work;
        return;
    }
    *x = left ? 0 : W / 2;
    *w = W / 2;
    if (top)      { *y = 0;      *h = work / 2; }
    else if (bot) { *y = work/2; *h = work / 2; }
    else          { *y = 0;      *h = work; }
}

/* Snap layout chooser: two templates (2 windows side by side, 4 windows in a
 * 2x2 grid) whose cells snap the active window to the matching zone. */
#define SNAP_LAYOUT_W 220
#define SNAP_LAYOUT_H 198

static void snap_layout_place(int id, int W, int H)
{
    snap_layout_win = id;
    snap_layout_x = wins[id].x + wins[id].w - SNAP_LAYOUT_W - 20;
    if (snap_layout_x < 4) snap_layout_x = 4;
    if (snap_layout_x + SNAP_LAYOUT_W > W) snap_layout_x = W - SNAP_LAYOUT_W - 4;
    snap_layout_y = wins[id].y + TITLE_H + 4;
    if (snap_layout_y < 4) snap_layout_y = 4;
    if (snap_layout_y + SNAP_LAYOUT_H > H - TASKBAR_H)
        snap_layout_y = H - TASKBAR_H - SNAP_LAYOUT_H - 4;
}

/* Cell under the pointer: 0 left, 1 right (2-window template), then
 * 2 top-left, 3 top-right, 4 bottom-left, 5 bottom-right (4-window grid). */
static int snap_layout_cell_at(int x, int y, int mx, int my)
{
    int col;
    if (mx >= x + 12 && mx < x + 106) col = 0;
    else if (mx >= x + 110 && mx < x + 204) col = 1;
    else return -1;
    if (my >= y + 40 && my < y + 90) return col;
    if (my >= y + 110 && my < y + 146) return 2 + col;
    if (my >= y + 150 && my < y + 186) return 4 + col;
    return -1;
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
    if (zone == 0) {
        w->snap = SNAP_NONE;
        return 0;
    }
    if (zone == SNAP_MAX) {
        if (!w->max) {
            w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
            w->x = 0; w->y = taskbar_at_top ? TASKBAR_H : 0; w->w = W; w->h = H - TASKBAR_H;
            w->max = 1; w->snap = SNAP_NONE;
        }
        klog("wm: snapped %d %dx%d at %d,%d", 9, w->w, w->h, w->x, w->y);
        return 1;
    }
    if (w->max) return 0;

    snap_rect(zone, W, H, &w->x, &w->y, &w->w, &w->h);
    w->snap = zone;

    klog("wm: snapped %d %dx%d at %d,%d", w->snap, w->w, w->h, w->x, w->y);
    const char *sn = (w->snap == SNAP_LEFT) ? "gauche" :
                     (w->snap == SNAP_RIGHT) ? "droite" :
                     (w->snap == SNAP_TL || w->snap == SNAP_TR) ? "max" : "normal";
    klog("wm: snap %s", sn);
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
static void draw_title_button(const struct window *w, int btn, int hover, int front)
{
    /* Windows 11: three 46x32 targets, close flush against the corner, and the
     * marks are the Segoe Fluent Icons caption glyphs - not a line, a square
     * and a cross drawn here. They are alpha masks (WC_ICON_TITLE_*), so the
     * hover colour is the same asset painted white on the red, and no icon is
     * a different size between states. */
    int bx = w->x + w->w - BTN_W * (BTN_CLOSE - btn + 1);
    int by = w->y + BTN_DY;

    int console = (w->kind == WIN_TERM || w->kind == WIN_PROGRAM);
    if (hover) {
        if (btn == BTN_CLOSE)
            gfx_round_corner(bx, by, BTN_W, BTN_H, WIN_RADIUS, 2, C_CLOSE);
        else
            gfx_fill(bx, by + 1, BTN_W, BTN_H - 1,
                     console ? gfx_rgb(0x33, 0x3B, 0x48) : C_TITLE_HOT);
    }
    /* Windows 11 keeps the glyph neutral on the minimise and maximise buttons
     * and goes white only on the red close fill; no accent blue on hover. */
    uint32_t fg = (hover && btn == BTN_CLOSE) ? C_WHITE
                 : console ? gfx_rgb(0xD8, 0xDF, 0xE8) : C_CAP_GLYPH;
    (void)front;

    enum wc_icon glyph;
    if (btn == BTN_MIN)
        glyph = WC_ICON_TITLE_MIN;
    else if (btn == BTN_MAX)
        glyph = w->max ? WC_ICON_TITLE_RESTORE : WC_ICON_TITLE_MAX;
    else
        glyph = WC_ICON_TITLE_CLOSE;

    gfx_blit_argb_tint(wc_icon_pixels(glyph, 16), 16,
                       bx + (BTN_W - 16) / 2, by + (BTN_H - 16) / 2, fg);
    (void)console;
}

/* Which button of this window's title bar is under (mx,my), BTN_NONE if
 * none. Layout is close, max, min packed to the right edge. */
static int title_button_at(const struct window *w, int mx, int my)
{
    if (my < w->y + BTN_DY || my >= w->y + BTN_DY + BTN_H)
        return BTN_NONE;
    for (int btn = BTN_MIN; btn <= BTN_CLOSE; btn++) {
        int bx = w->x + w->w - BTN_W * (BTN_CLOSE - btn + 1);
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

static const char *resize_edge_name(int m)
{
    if ((m & RS_LEFT) && (m & RS_TOP))     return "haut-gauche";
    if ((m & RS_RIGHT) && (m & RS_TOP))    return "haut-droite";
    if ((m & RS_LEFT) && (m & RS_BOTTOM))  return "bas-gauche";
    if ((m & RS_RIGHT) && (m & RS_BOTTOM)) return "bas-droite";
    if (m & RS_LEFT)   return "gauche";
    if (m & RS_RIGHT)  return "droite";
    if (m & RS_TOP)    return "haut";
    if (m & RS_BOTTOM) return "bas";
    return "bord";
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
        if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
            continue;
        if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h)
            continue;
        if (w->max)
            return RS_NONE;
        if (!w->frameless && my < w->y + TITLE_H) {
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
static uint32_t *wall_blur;      /* blurred copy of wall, rebuilt with it */
static int wall_blur_w, wall_blur_h, wall_blur_ready;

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
static char wall_image_path[96];

/* Repaint the cached surface in the current style. Separate from wall_paint()
 * so a switch reuses the same allocation: the only allocation in the boot path
 * stays a single one, and toggling the background does not grow the heap by a
 * screen per press. */
/* The default wallpaper is the 2736x1536 bloom in docs/wallpaper.png, packed
 * by tools/assets/mkwallpaper.py as a 16:9 1280x720 RGB copy. It is painted with a
 * cover fit, never a stretch: both axes use the same scale (the larger of the
 * two the screen would need), and the part that falls outside the screen is
 * cropped from the centre. Before this the two axes were scaled separately, so
 * a 16:9 picture in a 1280x1024 mode came out squashed and the flower was a
 * different shape on every monitor. 16.16 fixed point keeps it integer-only,
 * which is all the kernel has. */
static void wall_cover_rgb(const uint8_t *rgb, int sw, int sh, int W, int H)
{
    if (rgb == NULL || sw <= 0 || sh <= 0)
        return;

    uint32_t step = ((uint32_t)W << 16) / (uint32_t)sw;
    uint32_t step_y = ((uint32_t)H << 16) / (uint32_t)sh;
    if (step_y > step)
        step = step_y;                       /* cover: the larger scale wins */
    if (step == 0)
        step = 1;

    int src_w = (int)(((uint32_t)W << 16) / step);
    int src_h = (int)(((uint32_t)H << 16) / step);
    if (src_w > sw) src_w = sw;
    if (src_h > sh) src_h = sh;
    int off_x = (sw - src_w) / 2;
    int off_y = (sh - src_h) / 2;

    /* Walk the source grid with a fixed-point DDA instead of dividing by
     * `step` for every output pixel: the result is the same floor(x*65536/step)
     * index, but the hot loop under QEMU's emulated CPU has no integer divide
     * per pixel. The maps are built once per call and reused by every row, so
     * the 786k-pixel boot wallpaper inner loop is one table load and three
     * byte loads: no clamp test, no DDA branch, no gfx_rgb call per pixel. */
    uint32_t q = 65536u / step;
    uint32_t r = 65536u % step;
    uint32_t iy = 0, rem_y = 0;
    static uint16_t ymap[8192], xmap[8192];
    static uint32_t out32[8192];      /* scratch row converted once */
    if (W > 0 && W <= 8192 && H <= 8192 && sw <= 65535 && sh <= 65535) {
        for (int y = 0; y < H; y++) {
            int sy = off_y + (int)iy;
            if (sy >= sh) sy = sh - 1;
            ymap[y] = (uint16_t)sy;
            iy += q;
            rem_y += r;
            if (rem_y >= step) { rem_y -= step; iy++; }
        }
        uint32_t ix = 0, rem_x = 0;
        for (int x = 0; x < W; x++) {
            int sx = off_x + (int)ix;
            if (sx >= sw) sx = sw - 1;
            xmap[x] = (uint16_t)sx;
            ix += q;
            rem_x += r;
            if (rem_x >= step) { rem_x -= step; ix++; }
        }
        /* Convert each source row that is actually used to 32-bit pixels once,
         * then copy the sampled pixels. With a 16:9 cover fit most source rows
         * feed one or two output rows, so this still avoids doing the 24->32
         * conversion twice for repeated rows. */
        int last_sy = -1;
        for (int y = 0; y < H; y++) {
            int sy = (int)ymap[y];
            if (sy != last_sy) {
                const uint8_t *row = rgb + (size_t)sy * (size_t)sw * 3;
                for (int x = 0; x < W; x++) {
                    const uint8_t *p = row + (size_t)xmap[x] * 3;
                    out32[x] = ((uint32_t)p[0] << 16) |
                               ((uint32_t)p[1] << 8) | (uint32_t)p[2];
                }
                last_sy = sy;
            }
            uint32_t *dst = wall + (uint32_t)y * (uint32_t)W;
            for (int x = 0; x < W; x++)
                dst[x] = out32[x];
        }
        return;
    }

    iy = 0; rem_y = 0;
    for (int y = 0; y < H; y++) {
        int sy = off_y + (int)iy;
        if (sy >= sh) sy = sh - 1;
        uint32_t ix = 0, rem_x = 0;
        const uint8_t *row = rgb + (size_t)sy * (size_t)sw * 3;
        uint32_t *out = wall + (uint32_t)y * (uint32_t)W;
        for (int x = 0; x < W; x++) {
            int sx = off_x + (int)ix;
            if (sx >= sw) sx = sw - 1;
            const uint8_t *p = row + (size_t)sx * 3;
            out[x] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
            ix += q;
            rem_x += r;
            if (rem_x >= step) { rem_x -= step; ix++; }
        }
        iy += q;
        rem_y += r;
        if (rem_y >= step) { rem_y -= step; iy++; }
    }
}

static void wall_photo(int W, int H)
{
    wall_cover_rgb(wallpaper_rgb, wallpaper_w, wallpaper_h, W, H);
}

/* Rebuild the blurred wallpaper cache after the unblurred surface changes.
 * Mica/Acrylic read this cache instead of blurring every window on every
 * frame. A quarter-resolution blur is computed first and then expanded to
 * the full surface: the glass is soft by design, and the boot frame stays
 * well inside its time budget. */
static void wall_blur_build(int W, int H)
{
    wall_blur_ready = 0;
    if (wall == NULL || W <= 0 || H <= 0)
        return;
    if (wall_blur == NULL || wall_blur_w != W || wall_blur_h != H) {
        if (wall_blur != NULL) {
            kfree(wall_blur);
            wall_blur = NULL;
            wall_blur_w = 0;
            wall_blur_h = 0;
        }
        wall_blur = gfx_alloc_surface(W, H);
        if (wall_blur == NULL)
            return;
        wall_blur_w = W;
        wall_blur_h = H;
    }
    int lw = (W + 3) >> 2, lh = (H + 3) >> 2;
    uint32_t *low = gfx_alloc_surface(lw, lh);
    if (low == NULL)
        return;
    for (int y = 0; y < lh; y++) {
        int sy = y << 2; if (sy >= H) sy = H - 1;
        const uint32_t *src = wall + (uint32_t)sy * (uint32_t)W;
        uint32_t *dst = low + y * lw;
        for (int x = 0; x < lw; x++) {
            int sx = x << 2; if (sx >= W) sx = W - 1;
            dst[x] = src[sx];
        }
    }
    gfx_set_target(low, lw, lh);
    gfx_blur_rect(0, 0, lw, lh);
    
    gfx_set_target(NULL, 0, 0);
    for (int y = 0; y < H; y++) {
        const uint32_t *src = low + (y >> 2) * lw;
        uint32_t *dst = wall_blur + (uint32_t)y * (uint32_t)W;
        /* Each low-res pixel feeds four horizontal pixels: expand two pairs
         * per source load instead of one 32-bit store at a time. */
        int x = 0;
        if (((uintptr_t)dst & 7) == 0) {
            for (; x + 3 < W; x += 4) {
                uint32_t p = src[x >> 2];
                uint64_t pair = ((uint64_t)p << 32) | (uint64_t)p;
                uint64_t *d64 = (uint64_t *)(dst + x);
                d64[0] = pair;
                d64[1] = pair;
            }
        }
        for (; x < W; x++)
            dst[x] = src[x >> 2];
    }
    kfree(low);
    wall_blur_ready = 1;
}

static void wall_render(int W, int H)
{
    if (wall == NULL)
        return;

    gfx_set_target(wall, W, H);

    /* Safe mode: plain single-colour backdrop, no wallpaper or animation. */
    if (wc_safe_mode()) {
        gfx_fill(0, 0, W, H, gfx_rgb(0x12, 0x28, 0x45));
        gfx_set_target(NULL, 0, 0);
        return;
    }

    if (wall_image_path[0]) {
        int iw = 0, ih = 0;
        const uint8_t *img = photowin_decode_file(wall_image_path, &iw, &ih);
        if (img != NULL && iw > 0 && ih > 0) {
            wall_cover_rgb(img, iw, ih, W, H);
            gfx_set_target(NULL, 0, 0);
            return;
        }
    }

    if (wall_style == 1) {
        wall_photo(W, H);
        gfx_set_target(NULL, 0, 0);
        return;
    }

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
    wall_image_path[0] = '\0';
    wall_style = style;
    wall_render(W, H);
    painted_once = 0;
    klog("wm: wallpaper style %d", style);
}

void desktop_wall_image_set(const char *path)
{
    int n = 0;
    while (path && path[n] && n < (int)sizeof wall_image_path - 1) {
        wall_image_path[n] = path[n];
        n++;
    }
    wall_image_path[n] = '\0';
    wall_render(gfx_width(), gfx_height());
    painted_once = 0;
    klog("wm: wallpaper image %s", path ? path : "");
}

/* The runtime accent. Every C_ACCENT in the file is a macro over accent_main,
 * so one assignment repaints indicators, focus edges and tile rings on the next
 * frame; the wallpaper cache is untouched because the accent is not in it. */
static void accent_set(int idx)
{
    static const uint32_t main_col[5] = {
        0x0078D4, 0x107C10, 0x714CB0, 0xC24B0C, 0xD13438
    };
    static const uint32_t deep_col[5] = {
        0x005FB8, 0x0B6A0B, 0x5B3A94, 0xA33E09, 0xB22B2E
    };
    if (idx < 0 || idx > 4)
        return;
    accent_main = main_col[idx];
    accent_deep = deep_col[idx];
    accent_idx = idx;
    painted_once = 0;
    klog("wm: accent %d", idx + 1);
}

void desktop_wall_set(int style)
{
    wall_set(style, gfx_width(), gfx_height());
    klog("wm: wallpaper style %d", style);
}

void desktop_accent_set(int idx)
{
    accent_set(idx);
}

uint32_t desktop_accent_color(void)
{
    return gfx_contrast_on() ? gfx_rgb(0xFF, 0xD7, 0x00) : accent_main;
}

void desktop_set_anim(int on)
{
    ui_anim = on ? 1 : 0;
    painted_once = 0;
    klog("wm: animations %s", ui_anim ? "on" : "off");
}

void desktop_set_theme(int on)
{
    ui_theme = on ? 1 : 0;
    painted_once = 0;
    klog("wm: theme %s", ui_theme ? "dark" : "light");
}

int desktop_theme(void) { return ui_theme; }

/* The shell keeps canonical French labels for its internal IDs (icon layout,
 * drag payloads, logs) and retitles the visible windows when the interface
 * language changes, without a reboot. */
void desktop_lang_changed(void)
{
    if (wins[WIN_TRASH].kind == WIN_TRASH) {
        wins[WIN_TRASH].title = tr("recycle_bin");
        wins[WIN_TRASH].task  = tr("recycle_bin");
    }
    painted_once = 0;
}

void desktop_set_ui_scale(int v)
{
    ui_scale = v ? 1 : 0;
    painted_once = 0;
    klog("wm: interface size %s", ui_scale ? "large" : "normal");
}

int desktop_ui_scale(void) { return ui_scale; }
void desktop_request_paint(void)
{
    int W = gfx_width(), H = gfx_height();
    if (wall_w > 0 && (wall_w != W || wall_h != H)) {
        if (wall != NULL) { kfree(wall); wall = NULL; }
        wall = gfx_alloc_surface(W, H);
        if (wall != NULL) {
            wall_w = W; wall_h = H;
            wall_render(W, H);
            klog("wm: wallpaper resized %dx%d", W, H);
        }
    }
    painted_once = 0;
}

int desktop_wall_style(void) { return wall_style; }
int desktop_accent_index(void) { return accent_idx; }

static int qs_vol = 54;
int desktop_volume(void) { return qs_vol; }
void desktop_volume_set(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    qs_vol = v;
    painted_once = 0;
    audio_set_volume(qs_vol);
    klog("wm: volume %d", qs_vol);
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
int ui_anim = 1;
int ui_theme = 0;   /* 0 light, 1 dark */
int ui_scale = 0;   /* 0 normal, 1 large */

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
        if (wins[i].anim_close != 0)
            return 1;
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
static int clock_wants_frame(void);

int desktop_wants_frame(void)
{
    if (!gfx_ready() || !laid_out)
        return 0;
    if (anim_live())
        return 1;
    if (photowin_wants_frame())
        return 1;
    if (mediawin_wants_frame())
        return 1;
    if (clock_wants_frame())
        return 1;
    if (weatherwin_wants_frame())
        return 1;
    if (taskmgr_wants_frame())
        return 1;
    if (wincraft_wants_frame())
        return 1;
    if (doom_active())
        return 1;
    if (tetris_wants_frame())
        return 1;
    if (dragging || resizing || drag_armed)
        return 1;
    if (fileclip_running())
        return 1;
    if (recorder_wants_frame())
        return 1;
    if (snipwin_wants_frame())
        return 1;
    if (eventlog_wants_frame())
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

/* One icon set for the whole shell: the ICO files the person who asked for
 * this desktop picked, converted at 16/24/32/48 by tools/assets/mkicons.py. The
 * drawing functions stay as thin names so a called site does not have to know
 * which ID a window kind maps to. */
static void icon_draw(enum wc_icon id, int x, int y, int s)
{
    gfx_blit_icon((int)id, s, x, y);
}

/* One mapping from a window to its icon, used by the title bar, the taskbar
 * and the start menu. It reads the kind and the title, not the window index,
 * because an animating window is drawn from a shifted copy and a copy has no
 * index into wins[]. */
static int desktop_trash_icon_count(void);
void desktop_trash_changed(void);

static enum wc_icon window_icon_for(const char *title, int kind)
{
    if (name_is(title, "Installer Windclone") || name_is(title, "Install WindClone") ||
        name_is(title, "installer"))
        return WC_ICON_SETUP_APP;
    if (name_is(title, "store")) return WC_ICON_STORE;
    if (name_is(title, "terminal") || name_is(title, "wt")) return WC_ICON_TERMINAL;
    if (name_is(title, "settings")) return WC_ICON_SETTINGS;
    if (name_is(title, "media")) return WC_ICON_MEDIA_APP;
    if (name_is(title, "recorder")) return WC_ICON_RECORDER_APP;
    if (name_is(title, "wordpad")) return WC_ICON_WORDPAD_APP;
    if (name_is(title, "weather") || name_is(title, "meteo")) return WC_ICON_WEATHER_APP;
    if (name_is(title, "tasklist") || name_is(title, "taskmgr")) return WC_ICON_TASKMGR_APP;
    if (name_is(title, "eventlog") || name_is(title, "eventvwr")) return WC_ICON_EVENTLOG_APP;
    if (name_is(title, "devmgr") || name_is(title, "gestionnaire")) return WC_ICON_DEVMGR_APP;
    if (name_is(title, "regedit") || name_is(title, "reg")) return WC_ICON_REGEDIT_APP;
    if (name_is(title, "control") || name_is(title, "panneau")) return WC_ICON_CONTROL_APP;
    if (name_is(title, "sticky")) return WC_ICON_STICKY_APP;
    if (name_is(title, "pdf")) return WC_ICON_PDF_APP;
    if (kind == WIN_STATUS)   return WC_ICON_PC;
    if (kind == WIN_TRASH)    return desktop_trash_icon_count() > 0 ? WC_ICON_TRASH_FULL : WC_ICON_TRASH;
    if (kind == WIN_TERM)     return WC_ICON_TERMINAL;
    if (kind == WIN_EXPLORER || kind == WIN_EXPLORER2) return WC_ICON_EXPLORER;
    if (kind == WIN_CALC) return WC_ICON_CALC_APP;
    if (kind == WIN_NOTE) return WC_ICON_NOTEPAD;
    if (kind == WIN_PAINT) return WC_ICON_PAINT_APP;
    if (kind == WIN_STORE) return WC_ICON_STORE;
    if (kind == WIN_TASKMGR) return WC_ICON_TASKMGR_APP;
    if (kind == WIN_EVENTLOG) return WC_ICON_EVENTLOG_APP;
    if (kind == WIN_MEDIA) return WC_ICON_MEDIA_APP;
    if (kind == WIN_PHOTOS) return WC_ICON_PHOTOS;
    if (kind == WIN_RECORDER) return WC_ICON_RECORDER_APP;
    if (kind == WIN_PDF) return WC_ICON_PDF_APP;
    if (kind == WIN_WORDPAD) return WC_ICON_WORDPAD_APP;
    if (kind == WIN_WEATHER) return WC_ICON_WEATHER_APP;
    if (kind == WIN_SETTINGS) return WC_ICON_SETTINGS;
    if (kind == WIN_CONTROL) return WC_ICON_CONTROL_APP;
    if (kind == WIN_REGEDIT) return WC_ICON_REGEDIT_APP;
    if (kind == WIN_DEVMGR) return WC_ICON_DEVMGR_APP;
    if (kind == WIN_SNIP) return WC_ICON_SNIP_APP;
    if (kind == WIN_CALENDAR) return WC_ICON_CALENDAR;
    if (kind == WIN_CLOCK) return WC_ICON_CLOCK;
    if (kind == WIN_VIDEO) return WC_ICON_VIDEO_APP;
    if (kind == WIN_CAMERA) return WC_ICON_CAMERA;
    if (kind == WIN_CONTACTS) return WC_ICON_CONTACTS;
    if (kind == WIN_PHONE) return WC_ICON_PHONE;
    if (kind == WIN_TODO) return WC_ICON_TODO;
    if (kind == WIN_WINCRAFT) return WC_ICON_WINCRAFT_APP;
    if (kind == WIN_DOOM) return WC_ICON_DOOM_APP;
    if (kind == WIN_TETRIS) return WC_ICON_TETRIS_APP;
    if (kind == WIN_SOLITAIRE) return WC_ICON_SOLITAIRE_APP;
    if (name_is(title, "calc"))         return WC_ICON_CALC_APP;
    if (name_is(title, "browser") || name_is(title, "Browser") ||
        name_is(title, "Navigateur") || name_is(title, "navigateur")) return WC_ICON_BROWSER;
    if (name_is(title, "note"))         return WC_ICON_NOTEPAD;
    if (name_is(title, "imgview"))      return WC_ICON_PHOTOS;
    if (name_is(title, "view"))         return WC_ICON_FILE_TEXT;
    if (name_is(title, "explorer"))     return WC_ICON_EXPLORER;
    /* Pinned apps before they open: the taskbar passes the program name,
     * not a window kind, so each app needs its own entry here. */
    if (name_is(title, "paint"))        return WC_ICON_PAINT_APP;
    if (name_is(title, "snip") || name_is(title, "snippingtool")) return WC_ICON_SNIP_APP;
    if (name_is(title, "camera"))       return WC_ICON_CAMERA;
    if (name_is(title, "contacts"))     return WC_ICON_CONTACTS;
    if (name_is(title, "phone") || name_is(title, "telephone")) return WC_ICON_PHONE;
    if (name_is(title, "todo") || name_is(title, "taches")) return WC_ICON_TODO;
    if (name_is(title, "wincraft"))     return WC_ICON_WINCRAFT_APP;
    if (name_is(title, "doom"))         return WC_ICON_DOOM_APP;
    if (name_is(title, "tetris"))       return WC_ICON_TETRIS_APP;
    if (name_is(title, "solitaire"))    return WC_ICON_SOLITAIRE_APP;
    if (name_is(title, "calendar") || name_is(title, "calendrier")) return WC_ICON_CALENDAR;
    if (name_is(title, "clock") || name_is(title, "horloge")) return WC_ICON_CLOCK;
    if (name_is(title, "video") || name_is(title, "lecteurvideo") ||
        name_is(title, "vidplay")) return WC_ICON_VIDEO_APP;
    if (name_is(title, "control") || name_is(title, "panneau")) return WC_ICON_CONTROL_APP;
    return WC_ICON_FILE_GENERIC;
}

static void draw_window_icon(int id, int x, int y, int s)
{
    struct window *w = &wins[id];
    icon_draw(window_icon_for(w->title, w->kind), x, y, s);
}

#define ICON_X   28
#define ICON_W   52
#define ICON_H   74            /* tile (44) + label underneath */
#define ICON_DY  80

/* `link` marks a tile that starts a program rather than showing a place.
 * Windows puts its shortcut arrow on exactly those, and so does this: the
 * arrow is the real emblem ICO from the pack, over the tile's lower-left
 * corner, the position the shell uses. Ordinateur and Corbeille are shell
 * namespaces, not shortcuts, so they carry none. */
static struct {
    int x;
    int y;
    char label[32];
    int win;
    int link;
} icons[] = {
    { 28, 28,  "Ordinateur",  WIN_STATUS,   0 },
    { 28, 108, "Explorateur", WIN_EXPLORER, 1 },
    { 28, 188, "Paramètres",  WIN_SETTINGS, 1 },
    { 28, 268, "Navigateur",  WIN_PROGRAM,  1 },
    { 28, 348, "Corbeille",   WIN_TRASH,    0 },
    { 28, 428, "Installer Windclone", WIN_PROGRAM, 1 },
    { 28, 512, "Caméra",  WIN_CAMERA, 1 },
    { 108, 512, "Contacts", WIN_CONTACTS, 1 },
    { 28, 586, "Téléphone", WIN_PHONE, 1 },
    { 108, 586, "To Do", WIN_TODO, 1 },
    { 188, 512, "Calculatrice", WIN_CALC, 1 },
    { 268, 512, "Paint", WIN_PAINT, 1 },
    { 188, 586, "Outil Capture", WIN_SNIP, 1 },
    { 348, 512, "WinCraft", WIN_WINCRAFT, 1 },
    { 348, 586, "DOOM", WIN_DOOM, 1 },
    { 268, 586, "Tetris", WIN_TETRIS, 1 },
    { 508, 28, "Solitaire", WIN_SOLITAIRE, 1 },
    { 588, 28,  "Bloc-notes", WIN_NOTE, 1 },
    { 588, 108, "Photos", WIN_PHOTOS, 1 },
    { 588, 188, "Lecteur multimédia", WIN_MEDIA, 1 },
    { 668, 28,  "Terminal", WIN_TERM, 1 },
    { 748, 28,  "Store", WIN_STORE, 1 },
    { 748, 188, "Gestionnaire des tâches", WIN_TASKMGR, 1 },
};
#define SHELL_ICON_N ((int)(sizeof icons / sizeof icons[0]))
static int icon_removed[24];
static const char *icon_show_label(int i);

static int shell_icon_is_installer(int i)
{
    return i >= 0 && i < SHELL_ICON_N &&
           strcmp(icons[i].label, "Installer Windclone") == 0;
}

static void open_installer_from_icon(int i)
{
    (void)i;
    installer_open();
    install_active = 1;
    painted_once = 0;
    serial_write("wm: installer opened from icon\n");
    klog("wm: installer opened");
}

/* Desktop shortcuts that open a built-in application window rather than a
 * shell namespace or a program-window slot. The app's own open function runs
 * so its state (catalogue, document, playlist, process list) is ready. */
static int desktop_open_icon_app(int i)
{
    if (i < 0 || i >= SHELL_ICON_N) return 0;
    struct window *w = &wins[icons[i].win];
    if (w->kind == WIN_NOTE) { desktop_open_note(NULL); return 1; }
    if (w->kind == WIN_PHOTOS) { desktop_open_photo(NULL); return 1; }
    if (w->kind == WIN_MEDIA) { desktop_open_media(NULL); return 1; }
    if (w->kind == WIN_TASKMGR) { desktop_open_taskmgr(); return 1; }
    if (w->kind == WIN_TERM) { desktop_open_terminal_at(""); return 1; }
    if (w->kind == WIN_STORE) { desktop_open_store(); return 1; }
    return 0;
}
#define DESKTOP_FILE_MAX 32
static struct { char name[64]; int is_dir; int x; int y; int has_pos; } desktop_files[DESKTOP_FILE_MAX];
static int desktop_file_count = 0;

/* Desktop image thumbnails: decoded once per (path, mtime, icon size) and
 * reused on every repaint. */
#define DESK_THUMB_MAX 56
static char    desk_thumb_path[DESKTOP_FILE_MAX][96];
static uint64_t desk_thumb_mtime[DESKTOP_FILE_MAX];
static int     desk_thumb_size[DESKTOP_FILE_MAX];
static int     desk_thumb_w[DESKTOP_FILE_MAX];
static int     desk_thumb_h[DESKTOP_FILE_MAX];
static int8_t  desk_thumb_ok[DESKTOP_FILE_MAX];
static uint32_t desk_thumb_px[DESKTOP_FILE_MAX][DESK_THUMB_MAX * DESK_THUMB_MAX];
static int     desk_thumb_n = 0;
static uint8_t desk_file_buf[256 * 1024];
static uint8_t desk_rgb_buf[DESK_THUMB_MAX * DESK_THUMB_MAX * 3];

static int desktop_file_icon(const char *name, int is_dir)
{
    if (is_dir) return WC_ICON_FOLDER;
    /* extension */
    const char *dot = NULL;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot) return WC_ICON_FILE_GENERIC;
    const char *e = dot + 1;
    /* text/code */
    if (!strcmp(e, "txt") || !strcmp(e, "md") || !strcmp(e, "bat") || !strcmp(e, "c") || !strcmp(e, "h")) return WC_ICON_FILE_TEXT;
    /* image */
    if (!strcmp(e, "bmp") || !strcmp(e, "png") || !strcmp(e, "jpg") || !strcmp(e, "jpeg") || !strcmp(e, "gif")) return WC_ICON_FILE_IMAGE;
    /* audio */
    if (!strcmp(e, "wav") || !strcmp(e, "mp3")) return WC_ICON_FILE_AUDIO;
    /* video */
    if (!strcmp(e, "avi") || !strcmp(e, "mp4") || !strcmp(e, "mkv")) return WC_ICON_FILE_VIDEO;
    /* document */
    if (!strcmp(e, "pdf") || !strcmp(e, "rtf") || !strcmp(e, "doc")) return WC_ICON_FILE_DOC;
    /* zip */
    if (!strcmp(e, "zip") || !strcmp(e, "tar") || !strcmp(e, "gz")) return WC_ICON_FILE_ZIP;
    /* exe, and .lnk shortcuts (v0.1.778: an installer's desktop shortcut) */
    if (!strcmp(e, "exe") || !strcmp(e, "lnk")) return WC_ICON_FILE_EXE;
    return WC_ICON_FILE_GENERIC;
}

static int desk_is_image_name(const char *name)
{
    const char *dot = NULL;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot) return 0;
    const char *e = dot + 1;
    if (!strcmp(e, "bmp") || !strcmp(e, "BMP")) return 1;
    if (!strcmp(e, "png") || !strcmp(e, "PNG")) return 1;
    if (!strcmp(e, "jpg") || !strcmp(e, "JPG") || !strcmp(e, "jpeg") || !strcmp(e, "JPEG")) return 1;
    return 0;
}

static int desk_decode_thumb(const char *path, int isz, uint32_t *out, int *outw, int *outh)
{
    (void)jpeg_decode;
    int64_t fd = vfs_open(path);
    if (fd < 0) return 0;
    int have = 0;
    while (have < (int)sizeof desk_file_buf) {
        int64_t got = vfs_read(fd, desk_file_buf + have, (int)sizeof desk_file_buf - have);
        if (got <= 0) break;
        have += (int)got;
    }
    int too_big = 0;
    if (have == (int)sizeof desk_file_buf) {
        uint8_t tmp; if (vfs_read(fd, &tmp, 1) > 0) too_big = 1;
    }
    vfs_close(fd);
    if (too_big || have < 2) return 0;

    /* BMP */
    if (desk_file_buf[0] == 'B' && desk_file_buf[1] == 'M' && have >= 54) {
        uint32_t off = (uint32_t)desk_file_buf[10] | ((uint32_t)desk_file_buf[11] << 8) |
                       ((uint32_t)desk_file_buf[12] << 16) | ((uint32_t)desk_file_buf[13] << 24);
        int w = (int)((uint32_t)desk_file_buf[18] | ((uint32_t)desk_file_buf[19] << 8) |
                      ((uint32_t)desk_file_buf[20] << 16) | ((uint32_t)desk_file_buf[21] << 24));
        int h = (int)((uint32_t)desk_file_buf[22] | ((uint32_t)desk_file_buf[23] << 8) |
                      ((uint32_t)desk_file_buf[24] << 16) | ((uint32_t)desk_file_buf[25] << 24));
        int bpp = desk_file_buf[28] | (desk_file_buf[29] << 8);
        int topdown = h < 0;
        if (topdown) h = -h;
        if (w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
        if (bpp != 24 && bpp != 32) return 0;
        int row = ((w * (bpp / 8) + 3) / 4) * 4;
        if ((int)off + row * h > have) return 0;
        if (off < 54) return 0;
        int tw, th;
        if (w >= h) { tw = isz; th = h * isz / w; if (th < 1) th = 1; }
        else { th = isz; tw = w * isz / h; if (tw < 1) tw = 1; }
        if (tw > DESK_THUMB_MAX) tw = DESK_THUMB_MAX;
        if (th > DESK_THUMB_MAX) th = DESK_THUMB_MAX;
        for (int ty = 0; ty < th; ty++) {
            for (int tx = 0; tx < tw; tx++) {
                int sx = tx * w / tw;
                int sy = ty * h / th;
                int srcrow = topdown ? sy : (h - 1 - sy);
                const uint8_t *p = desk_file_buf + off + srcrow * row + sx * (bpp / 8);
                uint8_t b = p[0], g = p[1], r = p[2];
                out[ty * tw + tx] = (0xFFu << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            }
        }
        *outw = tw;
        *outh = th;
        return 1;
    }

    /* PNG/JPEG through shared decoder */
    int w = 0, h = 0;
    int r = jpeg_decode_ex(desk_file_buf, have, desk_rgb_buf, isz * isz * 3, isz, isz, &w, &h);
    if (r != JPEG_OK || w < 1 || h < 1) return 0;
    if (w * h * 3 > (int)sizeof desk_rgb_buf) return 0;
    for (int i = 0; i < w * h; i++) {
        out[i] = (0xFFu << 24) | ((uint32_t)desk_rgb_buf[i * 3] << 16) |
                 ((uint32_t)desk_rgb_buf[i * 3 + 1] << 8) | desk_rgb_buf[i * 3 + 2];
    }
    *outw = w;
    *outh = h;
    return 1;
}

static int desk_thumb_get(const char *path, uint64_t mtime, int isz)
{
    int slot = -1;
    for (int i = 0; i < desk_thumb_n; i++) {
        if (strcmp(desk_thumb_path[i], path) == 0) { slot = i; break; }
    }
    if (slot >= 0) {
        /* cache hit by path+mtime+size */
        if (desk_thumb_mtime[slot] == mtime && desk_thumb_size[slot] == isz) {
            return desk_thumb_ok[slot] == 1 ? slot : -1;
        }
        /* reuse this slot for new version */
    } else {
        if (desk_thumb_n >= DESKTOP_FILE_MAX) {
            /* evict oldest entry */
            for (int i = 1; i < DESKTOP_FILE_MAX; i++) {
                /* move strings */
                int j = 0;
                while (desk_thumb_path[i][j] && j < 95) { desk_thumb_path[i-1][j] = desk_thumb_path[i][j]; j++; }
                desk_thumb_path[i-1][j] = '\0';
                desk_thumb_mtime[i-1] = desk_thumb_mtime[i];
                desk_thumb_size[i-1] = desk_thumb_size[i];
                desk_thumb_w[i-1] = desk_thumb_w[i];
                desk_thumb_h[i-1] = desk_thumb_h[i];
                desk_thumb_ok[i-1] = desk_thumb_ok[i];
                for (int k = 0; k < DESK_THUMB_MAX * DESK_THUMB_MAX; k++)
                    desk_thumb_px[i-1][k] = desk_thumb_px[i][k];
            }
            desk_thumb_n = DESKTOP_FILE_MAX - 1;
            slot = desk_thumb_n++;
        } else {
            slot = desk_thumb_n++;
        }
    }
    /* decode into slot */
    int j = 0;
    while (path[j] && j < 95) { desk_thumb_path[slot][j] = path[j]; j++; }
    desk_thumb_path[slot][j] = '\0';
    desk_thumb_mtime[slot] = mtime;
    desk_thumb_size[slot] = isz;
    desk_thumb_w[slot] = 0;
    desk_thumb_h[slot] = 0;
    desk_thumb_ok[slot] = -1;
    if (desk_decode_thumb(path, isz, desk_thumb_px[slot], &desk_thumb_w[slot], &desk_thumb_h[slot])) {
        desk_thumb_ok[slot] = 1;
        return slot;
    }
    return -1;
}

static void desktop_scan_bureau(void)
{
    desktop_file_count = 0;
    vfs_mkdir("/Bureau");
    struct wc_dirent de;
    uint64_t idx = 0;
    while (desktop_file_count < DESKTOP_FILE_MAX) {
        int64_t r = vfs_dirent(idx++, &de);
        if (r < 0) break;
        if (de.name[0] == '\0') continue;
        /* Only Bureau entries. The tmpfs store keeps names without a
         * leading slash ("Bureau/x"), the archive uses "/Bureau/x". */
        const char *prefix = "Bureau/";
        int q0 = 0;
        if (de.name[0] == '/') q0 = 1;
        int is_bureau = 1;
        for (int q = 0; prefix[q]; q++) if (de.name[q0 + q] != prefix[q]) { is_bureau = 0; break; }
        if (!is_bureau) continue;
        /* strip prefix */
        int pi = 0;
        for (int q = q0 + 7; de.name[q] && pi < 63; q++) desktop_files[desktop_file_count].name[pi++] = de.name[q];
        desktop_files[desktop_file_count].name[pi] = '\0';
        if (desktop_files[desktop_file_count].name[0] == '\0') continue;
        /* A file inside a desktop folder is not a desktop icon itself. */
        int nested = 0;
        for (int q = 0; desktop_files[desktop_file_count].name[q]; q++)
            if (desktop_files[desktop_file_count].name[q] == '/') { nested = 1; break; }
        if (nested) continue;
        desktop_files[desktop_file_count].is_dir = (de.flags & WC_ENTRY_DIR) ? 1 : 0;
        desktop_files[desktop_file_count].has_pos = 0;
        desktop_file_count++;
    }
    /* load positions from /desktop.ini */
    char ini[2048]; int ilen = state_load("/desktop.ini", ini, sizeof ini);
    if (ilen > 0) {
        ini[ilen] = '\0';
        /* parse lines name=x,y */
        char *p = ini;
        while (*p) {
            char name[64]; int ni = 0;
            while (*p && *p != '=' && *p != '\n' && ni < 63) name[ni++] = *p++;
            name[ni] = '\0';
            if (*p == '=') p++;
            int x = 0, y = 0;
            while (*p >= '0' && *p <= '9') { x = x*10 + (*p - '0'); p++; }
            if (*p == ',') p++;
            while (*p >= '0' && *p <= '9') { y = y*10 + (*p - '0'); p++; }
            /* match name */
            for (int i = 0; i < desktop_file_count; i++) {
                if (!strcmp(desktop_files[i].name, name)) {
                    desktop_files[i].x = x; desktop_files[i].y = y; desktop_files[i].has_pos = 1;
                    break;
                }
            }
            while (*p && *p != '\n') p++;
            if (*p == '\n') p++;
        }
    }
    /* assign default positions for files without pos */
    for (int i = 0; i < desktop_file_count; i++) {
        if (!desktop_files[i].has_pos) {
            int slot = i;
            desktop_files[i].x = 108 + (slot / 4) * 80;
            desktop_files[i].y = 28 + (slot % 4) * 80;
        }
    }
    {
        /* One line per file only when the listing changes, so a test can
         * click a named desktop file without guessing the archive order. */
        static unsigned long last_sig;
        unsigned long sig = (unsigned long)desktop_file_count * 131UL;
        for (int i = 0; i < desktop_file_count; i++) {
            const char *n = desktop_files[i].name;
            for (int k = 0; n[k] != '\0'; k++) sig = sig * 33UL + (unsigned char)n[k];
            sig = sig * 33UL + (unsigned long)desktop_files[i].x;
            sig = sig * 33UL + (unsigned long)desktop_files[i].y;
        }
        if (sig != last_sig) {
            last_sig = sig;
            for (int i = 0; i < desktop_file_count; i++) {
                serial_write("wm: bureau file ");
                serial_write(desktop_files[i].name);
                serial_write(" at ");
                serial_write_dec((uint64_t)desktop_files[i].x);
                serial_write(",");
                serial_write_dec((uint64_t)desktop_files[i].y);
                serial_write("\n");
            }
        }
    }
}
static int desktop_sort_mode = 0;
int desktop_icon_size = 1; /* 0 small,1 medium,2 large */ /* 0 manual,1 name,2 type,3 date */
static int sel_icon = -1;
static int sel_desktop_file = -1;
static int desktop_file_sel[DESKTOP_FILE_MAX];
static int icon_sel_multi[24];
/* Shared file clipboard: the desktop fills it with one or more /Bureau paths.
 * The same clipboard the Explorer uses, so Ctrl+C here and Ctrl+V there match. */
static void desk_fileclip_copy(int cut, int fallback_idx)
{
    const char *paths[FILECLIP_MAX];
    static char storage[FILECLIP_MAX][128];
    int n = 0;
    for (int i = 0; i < desktop_file_count && n < FILECLIP_MAX; i++) {
        if (!desktop_file_sel[i]) continue;
        int pi = 0;
        const char *root = "/Bureau/";
        for (int q = 0; root[q] && pi < 120; q++) storage[n][pi++] = root[q];
        for (int q = 0; desktop_files[i].name[q] && pi < 126; q++)
            storage[n][pi++] = desktop_files[i].name[q];
        storage[n][pi] = '\0';
        paths[n] = storage[n];
        n++;
    }
    if (n == 0 && fallback_idx >= 0 && fallback_idx < desktop_file_count && n < FILECLIP_MAX) {
        int pi = 0;
        const char *root = "/Bureau/";
        for (int q = 0; root[q] && pi < 120; q++) storage[n][pi++] = root[q];
        for (int q = 0; desktop_files[fallback_idx].name[q] && pi < 126; q++)
            storage[n][pi++] = desktop_files[fallback_idx].name[q];
        storage[n][pi] = '\0';
        paths[n] = storage[n];
        n++;
    }
    if (n == 0) return;
    if (fileclip_set(paths, n, cut) != 0) return;
    serial_write(cut ? "desk: cut\n" : "desk: copy\n");
    painted_once = 0;
}
/* Selection anchor and ordering shared by Ctrl/Shift click on the desktop.
 * kind 0 is a built-in icon, kind 1 a file from /Bureau. */
static int desk_anchor_kind = -1;
static int desk_anchor_idx = -1;
static int desktop_file_drag_orig_x[DESKTOP_FILE_MAX];
static int desktop_file_drag_orig_y[DESKTOP_FILE_MAX];

static void desk_clear_sel(void)
{
    sel_icon = -1;
    sel_desktop_file = -1;
    for (int k = 0; k < SHELL_ICON_N; k++) icon_sel_multi[k] = 0;
    for (int k = 0; k < DESKTOP_FILE_MAX; k++) desktop_file_sel[k] = 0;
}

static int desk_selected_count(void)
{
    int n = 0;
    for (int k = 0; k < SHELL_ICON_N; k++) if (icon_sel_multi[k]) n++;
    for (int k = 0; k < desktop_file_count; k++) if (desktop_file_sel[k]) n++;
    return n;
}

struct desk_ord_item { int kind; int idx; int x; int y; };

static int desk_order_build(struct desk_ord_item *it, int cap)
{
    int n = 0;
    for (int i = 0; i < SHELL_ICON_N && n < cap; i++) {
        if (icon_removed[i]) continue;
        it[n].kind = 0; it[n].idx = i;
        it[n].x = icons[i].x; it[n].y = icons[i].y;
        n++;
    }
    for (int i = 0; i < desktop_file_count && n < cap; i++) {
        it[n].kind = 1; it[n].idx = i;
        it[n].x = desktop_files[i].x; it[n].y = desktop_files[i].y;
        n++;
    }
    for (int i = 1; i < n; i++) {
        struct desk_ord_item v = it[i];
        int j = i - 1;
        while (j >= 0 && (it[j].y > v.y || (it[j].y == v.y && it[j].x > v.x))) {
            it[j + 1] = it[j];
            j--;
        }
        it[j + 1] = v;
    }
    return n;
}

static void desk_select_range(int kind, int idx)
{
    struct desk_ord_item it[SHELL_ICON_N + DESKTOP_FILE_MAX];
    int n = desk_order_build(it, SHELL_ICON_N + DESKTOP_FILE_MAX);
    int pa = -1, pb = -1;
    for (int k = 0; k < n; k++) {
        if (it[k].kind == desk_anchor_kind && it[k].idx == desk_anchor_idx) pa = k;
        if (it[k].kind == kind && it[k].idx == idx) pb = k;
    }
    if (pa < 0 || pb < 0) {
        desk_clear_sel();
        if (kind == 0) { sel_icon = idx; icon_sel_multi[idx] = 1; }
        else if (idx >= 0 && idx < desktop_file_count) { sel_desktop_file = idx; desktop_file_sel[idx] = 1; }
        desk_anchor_kind = kind; desk_anchor_idx = idx;
        return;
    }
    int lo = pa < pb ? pa : pb, hi = pa > pb ? pa : pb;
    desk_clear_sel();
    int ni = 0, nf = 0;
    for (int k = lo; k <= hi; k++) {
        if (it[k].kind == 0) { icon_sel_multi[it[k].idx] = 1; ni++; }
        else { desktop_file_sel[it[k].idx] = 1; nf++; }
    }
    if (kind == 0) { sel_icon = idx; sel_desktop_file = -1; }
    else { sel_desktop_file = idx; sel_icon = -1; }
    serial_write("wm: desktop select range icons=");
    serial_write_dec((uint64_t)ni);
    serial_write(" files=");
    serial_write_dec((uint64_t)nf);
    serial_write("\n");
    painted_once = 0;
}

static void desk_nav_move(int dir, int extend)
{
    struct desk_ord_item it[SHELL_ICON_N + DESKTOP_FILE_MAX];
    int n = desk_order_build(it, SHELL_ICON_N + DESKTOP_FILE_MAX);
    if (n <= 0) return;
    int ck = -1, ci = -1;
    if (sel_icon >= 0) { ck = 0; ci = sel_icon; }
    else if (sel_desktop_file >= 0) { ck = 1; ci = sel_desktop_file; }
    else if (desk_anchor_kind >= 0) { ck = desk_anchor_kind; ci = desk_anchor_idx; }
    int cur = -1;
    for (int k = 0; k < n; k++)
        if (it[k].kind == ck && it[k].idx == ci) { cur = k; break; }
    if (cur < 0) return;
    long best = -1;
    int bi = -1;
    for (int k = 0; k < n; k++) {
        if (k == cur) continue;
        int dx = it[k].x - it[cur].x;
        int dy = it[k].y - it[cur].y;
        int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        int prim, sec;
        if (dir == 0) { if (dy > -8) continue; prim = ady; sec = adx; }
        else if (dir == 1) { if (dy < 8) continue; prim = ady; sec = adx; }
        else if (dir == 2) { if (dx > -8) continue; prim = adx; sec = ady; }
        else { if (dx < 8) continue; prim = adx; sec = ady; }
        long score = (long)prim * 4 + sec;
        if (best < 0 || score < best) { best = score; bi = k; }
    }
    if (bi < 0) return;
    int kind = it[bi].kind, idx = it[bi].idx;
    if (extend && desk_anchor_kind >= 0) {
        desk_select_range(kind, idx);
    } else {
        desk_clear_sel();
        if (kind == 0) { sel_icon = idx; icon_sel_multi[idx] = 1; }
        else { sel_desktop_file = idx; desktop_file_sel[idx] = 1; }
        desk_anchor_kind = kind; desk_anchor_idx = idx;
    }
    const char *dn = dir == 0 ? "up" : dir == 1 ? "down" : dir == 2 ? "left" : "right";
    serial_write("wm: desktop nav ");
    serial_write(dn);
    serial_write(kind == 0 ? " icon " : " file ");
    serial_write(kind == 0 ? icons[idx].label : desktop_files[idx].name);
    if (extend) serial_write(" extend");
    serial_write("\n");
    painted_once = 0;
}

static void desk_delete_selected(int fallback_idx)
{
    char names[DESKTOP_FILE_MAX][64];
    int n = 0;
    for (int i = 0; i < desktop_file_count && n < DESKTOP_FILE_MAX; i++) {
        if (!desktop_file_sel[i]) continue;
        int k = 0;
        while (desktop_files[i].name[k] && k < 63) { names[n][k] = desktop_files[i].name[k]; k++; }
        names[n][k] = '\0';
        n++;
    }
    if (n == 0 && fallback_idx >= 0 && fallback_idx < desktop_file_count) {
        int k = 0;
        while (desktop_files[fallback_idx].name[k] && k < 63) { names[0][k] = desktop_files[fallback_idx].name[k]; k++; }
        names[0][k] = '\0';
        n = 1;
    }
    for (int i = 0; i < n; i++) {
        char path[128]; int pi = 0;
        const char *root = "/Bureau/";
        for (int q = 0; root[q]; q++) path[pi++] = root[q];
        for (int q = 0; names[i][q] && pi < 120; q++) path[pi++] = names[i][q];
        path[pi] = '\0';
        if (explorer_drop_recycle(path)) {
            serial_write("wm: desktop file deleted ");
            serial_write(names[i]);
            serial_write("\n");
        }
    }
    desktop_scan_bureau();
    desk_clear_sel();
    desk_anchor_kind = -1; desk_anchor_idx = -1;
    painted_once = 0;
}

static int desktop_file_renaming = 0;
static int desktop_file_rename_idx = -1;
static char desktop_file_rename_buf[64];
static int desktop_file_rename_len = 0;
static int desktop_file_rename_fresh = 0;
static uint64_t last_icon_click;

/* Desktop icon drag state. */
static int icon_drag_idx = -1;
static int desktop_file_drag_idx = -1;
static int rubber_active = 0;
static int rubber_armed = 0;
static int rubber_x0, rubber_y0, rubber_x1, rubber_y1;
static int desktop_file_drag_armed = 0;
static int desktop_file_dragging = 0;
static int desktop_file_drag_arm_x = 0;
static int desktop_file_drag_arm_y = 0;
static int desktop_file_drag_off_x = 0;
static int desktop_file_drag_off_y = 0;
static int icon_renaming = 0;
static uint64_t last_input_tick = 0;
static int screensaver_active = 0;
static int screensaver_shown = 0;
static int icon_rename_idx = -1;
static char icon_rename_buf[32];
static int icon_rename_len = 0;
static int icon_drag_off_x = 0;
static int icon_drag_off_y = 0;
static int icon_orig_x[24];
static int icon_orig_y[24];
static int icon_dragging = 0;
static int icon_drag_armed = 0;
static int icon_drag_init = 0;
static int icon_drag_arm_x = 0;
static int icon_drag_arm_y = 0;

/* --- shared drag and drop (desktop icons, desktop files, Explorer) --------
 * desktop_frame owns the pointer drag loop across surfaces. A drop target is
 * resolved once from the topmost window / icon under the cursor, highlighted
 * while hovered, and executed on release. Ctrl turns a move into a copy. */
enum { DND_T_NONE = 0, DND_T_FOLDER, DND_T_TRASH, DND_T_INVALID, DND_T_APP };
enum { DND_R_NONE = 0, DND_R_FILE, DND_R_SELF, DND_R_SYSTEM, DND_R_NOTFOLDER, DND_R_WINDOW };
struct dnd_hit {
    int kind;
    int valid;
    int reason;
    char folder[128];
    int hx, hy, hw, hh;
    int app;
    int tab_id, tab_idx;
};

static void dnd_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static const char *dnd_skip_slash(const char *p)
{
    while (*p == '/') p++;
    return p;
}

static int dnd_path_same(const char *a, const char *b)
{
    return strcmp(dnd_skip_slash(a), dnd_skip_slash(b)) == 0;
}

static int dnd_path_under(const char *parent, const char *child)
{
    parent = dnd_skip_slash(parent);
    child = dnd_skip_slash(child);
    int n = (int)strlen(parent);
    return n > 0 && strncmp(child, parent, (size_t)n) == 0 && child[n] == '/';
}

static char dnd_toast_msg[96];
static int dnd_toast_err;
static uint64_t dnd_toast_until;

static void dnd_toast(const char *msg, int err)
{
    int i = 0;
    while (msg && msg[i] && i < (int)sizeof dnd_toast_msg - 1) {
        dnd_toast_msg[i] = msg[i];
        i++;
    }
    dnd_toast_msg[i] = '\0';
    dnd_toast_err = err;
    dnd_toast_until = timer_ticks() + 600;
    serial_write("wm: drop msg ");
    serial_write(dnd_toast_msg);
    serial_write("\n");
    painted_once = 0;
}

static void dnd_toast_join(const char *a, const char *b, int err)
{
    char buf[96];
    int n = 0;
    for (int i = 0; a && a[i] && n < (int)sizeof buf - 1; i++) buf[n++] = a[i];
    for (int i = 0; b && b[i] && n < (int)sizeof buf - 1; i++) buf[n++] = b[i];
    buf[n] = '\0';
    dnd_toast(buf, err);
}

static int is_bin_folder(const char *folder)
{
    const char *f = dnd_skip_slash(folder);
    return strcmp(f, tr("recycle_bin")) == 0 || strcmp(f, "Corbeille") == 0;
}

static int dnd_folder_ok(const char *folder)
{
    if (folder[0] == '\0') return 1;
    if (vfs_isdir(folder) == 1) return 1;
    const char *f = dnd_skip_slash(folder);
    return strcmp(f, "docs") == 0 || strcmp(f, "tmp") == 0 ||
           strcmp(f, "src") == 0 || strcmp(f, "bin") == 0 ||
           strcmp(f, "etc") == 0 || strcmp(f, "net") == 0 ||
           is_bin_folder(folder);
}

static void dnd_validate_folder(const char *src, struct dnd_hit *t, int copy)
{
    t->valid = 1;
    t->reason = DND_R_NONE;
    if (dnd_path_same(src, t->folder) || dnd_path_under(src, t->folder)) {
        t->valid = 0; t->reason = DND_R_SELF; return;
    }
    if (!copy && !vfs_writable(src)) {
        t->valid = 0; t->reason = DND_R_SYSTEM; return;
    }
    if (!dnd_folder_ok(t->folder)) {
        t->valid = 0; t->reason = DND_R_NOTFOLDER; return;
    }
}

static void dnd_resolve(int mx, int my, const char *src, int src_kind, struct dnd_hit *t)
{
    t->kind = DND_T_NONE;
    t->valid = 1;
    t->reason = DND_R_NONE;
    t->folder[0] = '\0';
    t->hx = t->hy = t->hw = t->hh = 0;
    t->app = -1;
    t->tab_id = -1;
    t->tab_idx = -1;
    /* Built-in shell icons only move freely on the desktop. */
    if (src_kind == 0) return;

    int copy = keyboard_ctrl_down();
    int top = -1;
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *w = &wins[id];
        if (!w->open || w->min) continue;
        if (w->desktop != -1 && w->desktop != current_desktop) continue;
        if (mx >= w->x && mx < w->x + w->w &&
            my >= w->y && my < w->y + w->h) { top = id; break; }
    }
    if (top >= 0) {
        struct window *w = &wins[top];
        if (w->kind == WIN_EXPLORER) {
            int tinst = w->ex_inst;
            int cx = w->x + 1, cy = w->y + TITLE_H;
            int cw = w->w - 2, ch = w->h - TITLE_H - 1;
            if (my < cy) {
                dnd_copy(t->folder, (int)sizeof t->folder, explorer_current_path_inst(tinst));
                t->kind = DND_T_FOLDER;
                t->hx = cx; t->hy = cy; t->hw = cw; t->hh = ch;
                if (is_bin_folder(t->folder)) {
                    t->kind = DND_T_TRASH;
                    t->valid = vfs_writable(src);
                    if (!t->valid) t->reason = DND_R_SYSTEM;
                } else {
                    dnd_validate_folder(src, t, copy);
                }
                return;
            }
            char folder[128];
            int hx = 0, hy = 0, hw = 0, hh = 0;
            if (explorer_tab_drop_hit_inst(tinst, cx, cy, mx, my, folder,
                                           (int)sizeof folder, &hx, &hy, &hw, &hh)) {
                t->hx = hx; t->hy = hy; t->hw = hw; t->hh = hh;
                dnd_copy(t->folder, (int)sizeof t->folder, folder);
                if (is_bin_folder(folder)) {
                    t->kind = DND_T_TRASH;
                    t->valid = vfs_writable(src);
                    if (!t->valid) t->reason = DND_R_SYSTEM;
                } else {
                    t->kind = DND_T_FOLDER;
                    dnd_validate_folder(src, t, copy);
                }
                t->tab_id = top;
                t->tab_idx = (mx - (cx + 4)) / 124;
                return;
            }
            int status = explorer_drop_target_inst(tinst, cx, cy, cw, ch, mx, my, src,
                                                   folder, (int)sizeof folder,
                                                   &hx, &hy, &hw, &hh);
            t->hx = hx; t->hy = hy; t->hw = hw; t->hh = hh;
            if (status == 2) {
                dnd_copy(t->folder, (int)sizeof t->folder, folder);
                t->kind = DND_T_INVALID;
                t->valid = 0;
                t->reason = DND_R_FILE;
                return;
            }
            if (status == 1) {
                dnd_copy(t->folder, (int)sizeof t->folder, folder);
                if (is_bin_folder(folder)) {
                    t->kind = DND_T_TRASH;
                    t->valid = vfs_writable(src);
                    if (!t->valid) t->reason = DND_R_SYSTEM;
                } else {
                    t->kind = DND_T_FOLDER;
                    dnd_validate_folder(src, t, copy);
                }
                return;
            }
            dnd_copy(t->folder, (int)sizeof t->folder, explorer_current_path_inst(tinst));
            t->kind = DND_T_FOLDER;
            t->hx = cx; t->hy = cy; t->hw = cw; t->hh = ch;
            dnd_validate_folder(src, t, copy);
            return;
        }
        /* The editors and viewers accept dropped files that match what they
         * open: Bloc-notes/WordPad text, Paint/Photos images, PDF and media.
         * Anything else in their window is refused, like Windows 11. */
        if (w->kind == WIN_NOTE || w->kind == WIN_PAINT ||
            w->kind == WIN_WORDPAD || w->kind == WIN_PHOTOS ||
            w->kind == WIN_PDF || w->kind == WIN_MEDIA) {
            int ok = 0;
            const char *ext = "";
            int sl = (int)strlen(src);
            for (int q = sl - 1; q >= 0; q--) {
                if (src[q] == '.') { ext = src + q + 1; break; }
                if (src[q] == '/' || src[q] == '\\') break;
            }
            char low[8];
            int el = 0;
            for (; ext[el] && el < 7; el++) {
                char c = ext[el];
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                low[el] = c;
            }
            low[el] = '\0';
            if (w->kind == WIN_NOTE) {
                ok = strcmp(low, "txt") == 0;
            } else if (w->kind == WIN_WORDPAD) {
                ok = strcmp(low, "txt") == 0 || strcmp(low, "rtf") == 0 ||
                     strcmp(low, "doc") == 0 || strcmp(low, "docx") == 0;
            } else if (w->kind == WIN_PAINT) {
                ok = strcmp(low, "png") == 0 || strcmp(low, "bmp") == 0;
            } else if (w->kind == WIN_PHOTOS) {
                ok = strcmp(low, "png") == 0 || strcmp(low, "bmp") == 0 ||
                     strcmp(low, "jpg") == 0 || strcmp(low, "jpeg") == 0 ||
                     strcmp(low, "gif") == 0;
            } else if (w->kind == WIN_PDF) {
                ok = strcmp(low, "pdf") == 0;
            } else if (w->kind == WIN_MEDIA) {
                ok = strcmp(low, "wav") == 0 || strcmp(low, "mp3") == 0 ||
                     strcmp(low, "mp4") == 0 || strcmp(low, "avi") == 0;
            }
            t->kind = ok ? DND_T_APP : DND_T_INVALID;
            t->valid = ok ? 1 : 0;
            t->reason = ok ? DND_R_NONE : DND_R_WINDOW;
            t->app = top;
            t->hx = w->x + 1; t->hy = w->y + TITLE_H;
            t->hw = w->w - 2; t->hh = w->h - TITLE_H - 1;
            return;
        }
        /* Another window is not a folder target. */
        t->kind = DND_T_INVALID;
        t->valid = 0;
        t->reason = DND_R_WINDOW;
        t->hx = w->x + 1; t->hy = w->y + TITLE_H;
        t->hw = w->w - 2; t->hh = w->h - TITLE_H - 1;
        return;
    }

    /* The taskbar is never a drop target. */
    if (!taskbar_at_top && my >= gfx_height() - TASKBAR_H) {
        t->kind = DND_T_INVALID;
        t->valid = 0;
        t->reason = DND_R_WINDOW;
        t->hx = 0; t->hy = gfx_height() - TASKBAR_H;
        t->hw = gfx_width(); t->hh = TASKBAR_H;
        return;
    }

    /* Desktop shell icons: Corbeille accepts files, the others refuse them. */
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
        if (icon_removed[i]) continue;
        if (mx < icons[i].x || mx >= icons[i].x + ICON_W ||
            my < icons[i].y || my >= icons[i].y + ICON_H) continue;
        t->hx = icons[i].x - 4; t->hy = icons[i].y - 4;
        t->hw = ICON_W + 8; t->hh = ICON_H + 8;
        if (icons[i].win == WIN_TRASH) {
            t->kind = DND_T_TRASH;
            t->valid = vfs_writable(src);
            if (!t->valid) t->reason = DND_R_SYSTEM;
        } else {
            t->kind = DND_T_INVALID;
            t->valid = 0;
            t->reason = DND_R_WINDOW;
        }
        return;
    }

    /* Desktop files and folders. */
    for (int i = 0; i < desktop_file_count; i++) {
        int fx = desktop_files[i].x, fy = desktop_files[i].y;
        if (mx < fx || mx >= fx + ICON_W || my < fy || my >= fy + ICON_H)
            continue;
        t->hx = fx - 4; t->hy = fy - 4; t->hw = ICON_W + 8; t->hh = ICON_H + 8;
        if (src_kind == 1 && desktop_file_dragging && i == desktop_file_drag_idx) {
            if (desktop_files[i].is_dir) {
                t->kind = DND_T_INVALID;
                t->valid = 0;
                t->reason = DND_R_SELF;
            } else {
                t->kind = DND_T_NONE;  /* file back on itself: free reposition */
            }
            return;
        }
        if (desktop_files[i].is_dir) {
            int n = 0;
            const char *pref = "/Bureau/";
            for (int q = 0; pref[q]; q++) t->folder[n++] = pref[q];
            for (int q = 0; desktop_files[i].name[q] && n < 126; q++)
                t->folder[n++] = desktop_files[i].name[q];
            t->folder[n] = '\0';
            t->kind = DND_T_FOLDER;
            dnd_validate_folder(src, t, copy);
        } else {
            int n = 0;
            const char *pref = "/Bureau/";
            for (int q = 0; pref[q]; q++) t->folder[n++] = pref[q];
            for (int q = 0; desktop_files[i].name[q] && n < 126; q++)
                t->folder[n++] = desktop_files[i].name[q];
            t->folder[n] = '\0';
            t->kind = DND_T_INVALID;
            t->valid = 0;
            t->reason = DND_R_FILE;
        }
        return;
    }

    /* Empty desktop: Explorer files land in /Bureau, desktop icons stay put. */
    if (src_kind == 2) {
        dnd_copy(t->folder, (int)sizeof t->folder, "/Bureau");
        t->kind = DND_T_FOLDER;
        dnd_validate_folder(src, t, copy);
        t->hx = t->hy = t->hw = t->hh = 0;
    }
}

static void dnd_refuse(const char *src, struct dnd_hit *t)
{
    const char *msg;
    if (t->reason == DND_R_FILE) {
        klog("wm: explorer drop refused onto file %s", src);
        msg = "Impossible : déposer sur un fichier";
    } else if (t->reason == DND_R_SELF) {
        klog("wm: explorer drop refused into itself");
        msg = "Impossible : dossier dans lui-même ou sous-dossier";
    } else if (t->reason == DND_R_SYSTEM) {
        klog("wm: explorer drop refused system file");
        msg = tr("fichier_systeme__lecture_seule");
    } else if (t->reason == DND_R_WINDOW) {
        klog("wm: explorer drop refused onto window %s", src);
        msg = "Dépôt impossible sur cet élément";
    } else {
        klog("wm: explorer drop refused not folder %s", src);
        msg = "Dépôt impossible";
    }
    explorer_drop_message_inst(dnd_src_inst, msg);
    dnd_toast(msg, 1);
}

static void dnd_execute(const char *src, int src_kind, int mx, int my)
{
    struct dnd_hit t;
    dnd_resolve(mx, my, src, src_kind, &t);
    if (t.kind == DND_T_NONE) return;
    if (!t.valid) {
        dnd_refuse(src, &t);
        return;
    }
    if (t.kind == DND_T_TRASH) {
        if (explorer_drop_recycle(src)) {
            desktop_scan_bureau();
            dnd_toast("Déplacé dans la Corbeille", 0);
        } else {
            dnd_toast("Mise à la Corbeille impossible", 1);
        }
        return;
    }
    if (t.kind == DND_T_FOLDER) {
        int copy = keyboard_ctrl_down();
        int same_parent = 0;
        {
            char par[128];
            dnd_copy(par, (int)sizeof par, src);
            int last = -1;
            for (int q = 0; par[q]; q++) if (par[q] == '/') last = q;
            if (last >= 0) par[last] = '\0'; else par[0] = '\0';
            same_parent = dnd_path_same(par, t.folder);
        }
        if (explorer_drop_move(src, t.folder, copy)) {
            desktop_scan_bureau();
            if (t.tab_idx >= 0 && t.tab_id >= 0 && wins[t.tab_id].open &&
                wins[t.tab_id].kind == WIN_EXPLORER)
                explorer_tab_drop_activate_inst(wins[t.tab_id].ex_inst, t.tab_idx);
            if (dnd_path_same(t.folder, "Bureau") || dnd_path_same(t.folder, "/Bureau"))
                dnd_toast(copy ? "Copié sur le Bureau" : "Déplacé sur le Bureau", 0);
            else
                dnd_toast_join(copy ? "Copié vers " : "Déplacé vers ", t.folder, 0);
        } else {
            dnd_toast(same_parent ? "Déplacement annulé" : "Déplacement impossible", 1);
        }
        return;
    }
    if (t.kind == DND_T_APP) {
        int kind = (t.app >= 0 && t.app < WIN_TOTAL) ? wins[t.app].kind : -1;
        if (t.app >= 0 && t.app < WIN_TOTAL && wins[t.app].open)
            raise_window(t.app);
        if (kind == WIN_NOTE) {
            serial_write("wm: dnd note ");
            serial_write(src);
            serial_write("\n");
            notewin_drop_file(src);
            dnd_toast("Déposé dans le Bloc-notes", 0);
        } else if (kind == WIN_PAINT) {
            serial_write("wm: dnd paint ");
            serial_write(src);
            serial_write("\n");
            paint_drop_file(src);
            dnd_toast("Image déposée dans Paint", 0);
        } else if (kind == WIN_WORDPAD) {
            serial_write("wm: dnd wordpad ");
            serial_write(src);
            serial_write("\n");
            desktop_open_wordpad(src);
        } else if (kind == WIN_PHOTOS) {
            serial_write("wm: dnd photos ");
            serial_write(src);
            serial_write("\n");
            desktop_open_photo(src);
            dnd_toast("Image ouverte dans Photos", 0);
        } else if (kind == WIN_PDF) {
            serial_write("wm: dnd pdf ");
            serial_write(src);
            serial_write("\n");
            desktop_open_pdf(src);
        } else if (kind == WIN_MEDIA) {
            serial_write("wm: dnd media ");
            serial_write(src);
            serial_write("\n");
            desktop_open_media(src);
        }
        return;
    }
}

/* Save one desktop file position to /desktop.ini, keeping the other lines. */
static void desk_save_file_pos(int idx)
{
    char buf[2048]; int bi = 0;
    char ini[2048]; int ilen = state_load("/desktop.ini", ini, sizeof ini);
    if (ilen > 0) {
        ini[ilen] = '\0';
        char *p = ini;
        while (*p) {
            char line[128]; int li = 0;
            while (*p && *p != '\n' && li < 127) line[li++] = *p++;
            line[li] = '\0';
            if (*p == '\n') p++;
            char nm[64]; int ni = 0;
            while (line[ni] && line[ni] != '=' && ni < 63) { nm[ni] = line[ni]; ni++; }
            nm[ni] = '\0';
            if (strcmp(nm, desktop_files[idx].name) == 0) continue;
            for (int q = 0; line[q] && bi < 2000; q++) buf[bi++] = line[q];
            buf[bi++] = '\n';
        }
    }
    const char *nm = desktop_files[idx].name;
    for (int q = 0; nm[q] && bi < 2000; q++) buf[bi++] = nm[q];
    buf[bi++] = '=';
    char tmp[16]; int ti = 0; int v = desktop_files[idx].x;
    if (v == 0) tmp[ti++] = '0'; else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
    while (ti > 0) buf[bi++] = tmp[--ti];
    buf[bi++] = ',';
    v = desktop_files[idx].y; ti = 0;
    if (v == 0) tmp[ti++] = '0'; else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
    while (ti > 0) buf[bi++] = tmp[--ti];
    buf[bi++] = '\n';
    buf[bi] = '\0';
    state_save("/desktop.ini", buf, bi);
}

static void dnd_finish_file_drag(int idx, int mx, int my, int W, int H)
{
    if (idx < 0 || idx >= desktop_file_count) return;
    char src[128]; int n = 0;
    const char *pref = "/Bureau/";
    for (int q = 0; pref[q]; q++) src[n++] = pref[q];
    for (int q = 0; desktop_files[idx].name[q] && n < 126; q++)
        src[n++] = desktop_files[idx].name[q];
    src[n] = '\0';
    /* Freeze the selection as paths before any move rescans /Bureau. */
    char paths[DESKTOP_FILE_MAX][128];
    int nsel = 0;
    for (int k = 0; k < desktop_file_count && nsel < DESKTOP_FILE_MAX; k++) {
        if (!desktop_file_sel[k]) continue;
        int pi = 0;
        for (int q = 0; pref[q]; q++) paths[nsel][pi++] = pref[q];
        for (int q = 0; desktop_files[k].name[q] && pi < 126; q++) paths[nsel][pi++] = desktop_files[k].name[q];
        paths[nsel][pi] = '\0';
        nsel++;
    }
    if (nsel == 0) {
        dnd_copy(paths[0], (int)sizeof paths[0], src);
        nsel = 1;
    }
    struct dnd_hit t;
    dnd_resolve(mx, my, src, 1, &t);
    if (t.kind != DND_T_NONE) {
        int moved = 0;
        for (int k = 0; k < nsel; k++) {
            if (t.kind == DND_T_FOLDER && strcmp(paths[k], t.folder) == 0) continue;
            dnd_execute(paths[k], 1, mx, my);
            moved++;
        }
        desk_clear_sel();
        desk_anchor_kind = -1; desk_anchor_idx = -1;
        if (moved > 1) {
            serial_write("wm: desktop files dropped ");
            serial_write_dec((uint64_t)moved);
            serial_write("\n");
        }
        return;
    }
    int nx = mx - desktop_file_drag_off_x;
    int ny = my - desktop_file_drag_off_y;
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx > W - ICON_W) nx = W - ICON_W;
    int maxy = H - TASKBAR_H - ICON_H;
    if (maxy < 0) maxy = 0;
    if (ny > maxy) ny = maxy;
    nx = (nx / 8) * 8;
    ny = (ny / 8) * 8;
    int dx = nx - desktop_file_drag_orig_x[idx];
    int dy = ny - desktop_file_drag_orig_y[idx];
    int moved = 0;
    for (int k = 0; k < desktop_file_count && k < DESKTOP_FILE_MAX; k++) {
        if (k != idx && !desktop_file_sel[k]) continue;
        int tx = desktop_file_drag_orig_x[k] + dx;
        int ty = desktop_file_drag_orig_y[k] + dy;
        if (tx < 0) tx = 0;
        if (ty < 0) ty = 0;
        if (tx > W - ICON_W) tx = W - ICON_W;
        if (ty > maxy) ty = maxy;
        tx = (tx / 8) * 8;
        ty = (ty / 8) * 8;
        desktop_files[k].x = tx;
        desktop_files[k].y = ty;
        desk_save_file_pos(k);
        serial_write("wm: desktop file moved ");
        serial_write(desktop_files[k].name);
        serial_write(" x=");
        serial_write_dec((uint64_t)tx);
        serial_write(" y=");
        serial_write_dec((uint64_t)ty);
        serial_write("\n");
        moved++;
    }
    if (moved > 1) {
        serial_write("wm: desktop files moved ");
        serial_write_dec((uint64_t)moved);
        serial_write("\n");
    }
}

static void dnd_finish_explorer_drag(int mx, int my)
{
    char src[128];
    dnd_copy(src, (int)sizeof src, explorer_dnd_source_inst(dnd_src_inst));
    if (src[0] == '\0') { explorer_dnd_cancel_inst(dnd_src_inst); return; }
    dnd_execute(src, 2, mx, my);
    explorer_dnd_cancel_inst(dnd_src_inst);
}

/* Returns 1 when a file/icon drag is live, fills source details for the ghost
 * and Cursor badge. src_kind: 0 builtin icon, 1 desktop file, 2 Explorer. */
static int dnd_active_info(int *src_kind, int *builtin_idx, char *src, int srccap,
                           char *label, int labcap, enum wc_icon *ic)
{
    *src_kind = -1;
    *builtin_idx = -1;
    src[0] = '\0';
    label[0] = '\0';
    if (icon_dragging && icon_drag_idx >= 0 &&
        icon_drag_idx < (int)(sizeof icons / sizeof icons[0])) {
        *src_kind = 0;
        *builtin_idx = icon_drag_idx;
        const char *ilab = icon_show_label(icon_drag_idx);
        dnd_copy(label, labcap, ilab);
        *ic = window_icon_for(ilab, icons[icon_drag_idx].win);
        return 1;
    }
    if (desktop_file_dragging && desktop_file_drag_idx >= 0 &&
        desktop_file_drag_idx < desktop_file_count) {
        int idx = desktop_file_drag_idx;
        *src_kind = 1;
        int n = 0;
        const char *pref = "/Bureau/";
        for (int q = 0; pref[q] && n < srccap - 1; q++) src[n++] = pref[q];
        for (int q = 0; desktop_files[idx].name[q] && n < srccap - 1; q++)
            src[n++] = desktop_files[idx].name[q];
        src[n] = '\0';
        dnd_copy(label, labcap, desktop_files[idx].name);
        *ic = desktop_file_icon(label, desktop_files[idx].is_dir);
        return 1;
    }
    if (explorer_dnd_active_inst(dnd_src_inst)) {
        *src_kind = 2;
        dnd_copy(src, srccap, explorer_dnd_source_inst(dnd_src_inst));
        const char *b = src;
        for (const char *p = src; *p; p++) if (*p == '/') b = p + 1;
        dnd_copy(label, labcap, b[0] ? b : src);
        int is_dir = vfs_isdir(src) == 1;
        const char *f = dnd_skip_slash(src);
        if (!strcmp(f, "docs") || !strcmp(f, "tmp") || !strcmp(f, "src") ||
            !strcmp(f, "bin") || !strcmp(f, "etc") || is_bin_folder(f))
            is_dir = 1;
        *ic = desktop_file_icon(label, is_dir);
        return 1;
    }
    return 0;
}

static void dnd_draw_overlay(int mx, int my, int W, int H)
{
    (void)W; (void)H;
    int src_kind, bidx;
    char src[128], label[64];
    enum wc_icon ic = WC_ICON_FILE_GENERIC;
    if (!dnd_active_info(&src_kind, &bidx, src, (int)sizeof src,
                         label, (int)sizeof label, &ic))
        return;
    struct dnd_hit t;
    t.kind = DND_T_NONE; t.valid = 1; t.reason = DND_R_NONE;
    t.folder[0] = '\0'; t.hx = t.hy = t.hw = t.hh = 0;
    if (src_kind != 0)
        dnd_resolve(mx, my, src, src_kind, &t);
    if (t.kind != DND_T_NONE && t.hw > 0 && t.hh > 0) {
        uint32_t col = t.valid ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xC4, 0x2B, 0x1C);
        gfx_blend_rect(t.hx, t.hy, t.hw, t.hh, col, 55);
        gfx_frame(t.hx, t.hy, t.hw, t.hh, col);
    }
    /* Name card below the cursor badge so both stay readable. */
    int gx = mx + 14, gy = my + 36;
    if (gx + 196 > W) gx = W - 200;
    if (gx < 4) gx = 4;
    if (gy + 34 > H - TASKBAR_H) gy = my - 84;
    if (gy < 4) gy = 4;
    uint32_t edge = (t.kind != DND_T_NONE && !t.valid)
                    ? gfx_rgb(0xC4, 0x2B, 0x1C) : gfx_rgb(0x00, 0x78, 0xD4);
    gfx_blend_rect(gx, gy, 190, 32, gfx_rgb(0xFF, 0xFF, 0xFF), 225);
    gfx_round_rect(gx, gy, 190, 32, 5, edge);
    gfx_round_rect(gx + 1, gy + 1, 188, 30, 4, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_blit_icon((int)ic, 20, gx + 6, gy + 6);
    gfx_text_ui_ellipsis(gx + 32, gy + 10, label, 150, gfx_rgb(0x1A, 0x1A, 0x1A));
}

static void dnd_draw_toast(int W, int H)
{
    if (!dnd_toast_until) return;
    if (timer_ticks() >= dnd_toast_until) {
        dnd_toast_until = 0;
        painted_once = 0;
        return;
    }
    int tw = gfx_text_ui_width(dnd_toast_msg) + 40;
    if (tw < 180) tw = 180;
    if (tw > 560) tw = 560;
    int tx = (W - tw) / 2;
    int ty = H - TASKBAR_H - 46;
    uint32_t accent = dnd_toast_err ? gfx_rgb(0xC4, 0x2B, 0x1C) : gfx_rgb(0x10, 0x7C, 0x10);
    gfx_shadow_round(tx, ty, tw, 34, 8, 18, 6, 140);
    gfx_round_rect(tx, ty, tw, 34, 8, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(tx, ty, tw, 34, 8, accent);
    gfx_round_rect(tx + 1, ty + 1, tw - 2, 32, 7, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(tx + 8, ty + 8, 4, 18, 2, accent);
    gfx_text_ui_ellipsis(tx + 20, ty + 9, dnd_toast_msg, tw - 32, gfx_rgb(0x1A, 0x1A, 0x1A));
}

static int dnd_cursor_mode = -1;

static void dnd_draw_cursor_badge(int mx, int my)
{
    int src_kind, bidx;
    char src[128], label[64];
    enum wc_icon ic = WC_ICON_FILE_GENERIC;
    if (!dnd_active_info(&src_kind, &bidx, src, (int)sizeof src,
                         label, (int)sizeof label, &ic)) {
        dnd_cursor_mode = -1;
        return;
    }
    struct dnd_hit t;
    t.kind = DND_T_NONE; t.valid = 1; t.reason = DND_R_NONE;
    t.folder[0] = '\0'; t.hx = t.hy = t.hw = t.hh = 0;
    if (src_kind != 0)
        dnd_resolve(mx, my, src, src_kind, &t);
    int valid = 1;
    if (src_kind != 0 && t.kind != DND_T_NONE)
        valid = t.valid ? 1 : 0;
    int copy = keyboard_ctrl_down();
    int mode = valid ? (copy ? 2 : 1) : 0;
    if (mode != dnd_cursor_mode) {
        dnd_cursor_mode = mode;
        if (mode == 2) serial_write("wm: drag cursor copy\n");
        else if (mode == 1) serial_write("wm: drag cursor move\n");
        else serial_write("wm: drag cursor refuse\n");
    }
    uint32_t bg = valid ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xC4, 0x2B, 0x1C);
    int sw = gfx_width(), sh = gfx_height();
    int bx = mx + 13, by = my + 12;
    if (bx + 100 > sw) bx = sw - 104;
    if (bx < 4) bx = 4;
    if (by + 20 > sh - TASKBAR_H) by = sh - TASKBAR_H - 24;
    if (by < 4) by = 4;
    int bw = 100, bh = 20;
    gfx_fill(bx, by, bw, bh, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(bx + 1, by + 1, bw - 2, bh - 2, bg);
    /* Cursor badge symbol: + for a copy, an arrow for a move, - for a
     * refused drop. The text says the same thing in words. */
    if (valid && copy) {
        gfx_fill(bx + 7, by + 4, 2, 12, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(bx + 2, by + 9, 12, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    } else if (valid) {
        gfx_fill(bx + 3, by + 9, 10, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(bx + 9, by + 6, 2, 8, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(bx + 11, by + 5, 2, 10, gfx_rgb(0xFF, 0xFF, 0xFF));
    } else {
        gfx_fill(bx + 3, by + 9, 10, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
    const char *txt = !valid ? "Refuse" : (copy ? "Copie" : "Deplacement");
    gfx_text_ui(bx + 18, by + 3, txt, gfx_rgb(0xFF, 0xFF, 0xFF));
}

static void draw_icon(int x, const char *label, int win, int y, int link)
{
    int isz = (desktop_icon_size == 0) ? 32 : (desktop_icon_size == 2) ? 56 : 44;
    /* Program tiles (Navigateur, Installer Windclone) share the WIN_PROGRAM
     * slot; their label names the real icon, not the empty slot's window. */
    if (win == WIN_PROGRAM)
        icon_draw(window_icon_for(label, win), x + 4, y, isz);
    else
        draw_window_icon(win, x + 4, y, isz);
    if (link)
        gfx_blit_argb(wc_icon_pixels(WC_ICON_SHORTCUT, 16), 16,
                                             x + 4, y + isz - 16);
    int tx = x + ICON_W / 2 - gfx_text_ui_width(label) / 2;
    int ly = y + isz + 6;
    gfx_text_ui(tx + 1, ly + 1, label, gfx_rgb(0x00, 0x00, 0x00));
    gfx_text_ui(tx, ly, label, C_WHITE);
}

/* Visible label of a shell icon: the Recycle Bin follows the interface
 * language while /desktop.ini keeps the canonical name, so saved layouts
 * survive a language change. A user rename wins over the translation. */
static const char *icon_show_label(int i)
{
    /* The canonical French label stays in icons[] (layout, drag payloads,
     * logs); the visible label follows the interface language until the user
     * renames the icon, then the user's text wins. */
    const char *l = icons[i].label;
    if (strcmp(l, "Ordinateur") == 0) return tr("desktop_this_pc");
    if (strcmp(l, "Explorateur") == 0) return tr("desktop_documents");
    if (strcmp(l, "Paramètres") == 0) return tr("parametres");
    if (strcmp(l, "Navigateur") == 0) return tr("app_browser");
    if (strcmp(l, "Corbeille") == 0) return tr("recycle_bin");
    if (strcmp(l, "Installer Windclone") == 0) return tr("desktop_installer");
    if (strcmp(l, "Caméra") == 0) return tr("app_camera");
    if (strcmp(l, "Contacts") == 0) return tr("app_contacts");
    if (strcmp(l, "Téléphone") == 0) return tr("app_phone");
    if (strcmp(l, "To Do") == 0) return tr("app_todo");
    if (strcmp(l, "Calculatrice") == 0) return tr("app_calc");
    if (strcmp(l, "Paint") == 0) return tr("app_paint");
    if (strcmp(l, "Outil Capture") == 0) return tr("desktop_snip");
    if (strcmp(l, "WinCraft") == 0) return tr("app_wincraft");
    if (strcmp(l, "DOOM") == 0) return tr("app_doom");
    if (strcmp(l, "Tetris") == 0) return tr("app_tetris");
    if (strcmp(l, "Solitaire") == 0) return tr("app_solitaire");
    return l;
}

/* /desktop.ini is shared by the shell icons and the files in /Bureau/: each
 * line is name=x,y. Saving one group keeps the other group's lines, and the
 * write goes through state_save() so the layout survives a reboot on the
 * persistent data disk, exactly like settings and per-folder Explorer state. */
static int layout_name_is_shell(const char *name, int n)
{
    for (int j = 0; j < (int)(sizeof icons / sizeof icons[0]); j++) {
        int q = 0;
        while (q < n && q < 31 && icons[j].label[q] == name[q]) q++;
        if (q == n && icons[j].label[q] == '\0') return 1;
    }
    return 0;
}

static void desk_save_icon_size(void)
{
    char buf[2048]; int bi = 0;
    char ini[2048]; int ilen = state_load("/desktop.ini", ini, (int)sizeof ini);
    if (ilen > 0) {
        ini[ilen] = '\0';
        char *p = ini;
        while (*p) {
            char line[160]; int li = 0;
            while (*p && *p != '\n' && li < 159) line[li++] = *p++;
            line[li] = '\0';
            if (*p == '\n') p++;
            char nm[32]; int ni = 0;
            while (line[ni] && line[ni] != '=' && ni < 31) { nm[ni] = line[ni]; ni++; }
            nm[ni] = '\0';
            if (strcmp(nm, "iconsize") == 0) continue;
            for (int q = 0; line[q] && bi < 2030; q++) buf[bi++] = line[q];
            if (bi < 2030) buf[bi++] = '\n';
        }
    }
    const char *pre = "iconsize=";
    for (int q = 0; pre[q] && bi < 2036; q++) buf[bi++] = pre[q];
    buf[bi++] = (char)('0' + (desktop_icon_size < 0 ? 0 : desktop_icon_size > 2 ? 2 : desktop_icon_size));
    if (bi < 2040) buf[bi++] = '\n';
    state_save("/desktop.ini", buf, bi);
}

void desktop_set_icon_size(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 2) idx = 2;
    desktop_icon_size = idx;
    desk_save_icon_size();
    painted_once = 0;
    serial_write("wm: desktop icon size ");
    serial_write_dec((uint64_t)idx);
    serial_write("\n");
    klog("wm: desktop icon size %d", idx);
}

static void desktop_persist_layout(void)
{
    char buf[2048]; int bi = 0;
    char ini[2048]; int ilen = state_load("/desktop.ini", ini, (int)sizeof ini);
    if (ilen > 0) {
        ini[ilen] = '\0';
        char *p = ini;
        while (*p) {
            char line[160]; int li = 0;
            while (*p && *p != '\n' && li < 159) line[li++] = *p++;
            line[li] = '\0';
            if (*p == '\n') p++;
            char nm[32]; int ni = 0;
            while (line[ni] && line[ni] != '=' && ni < 31) { nm[ni] = line[ni]; ni++; }
            nm[ni] = '\0';
            if (layout_name_is_shell(nm, ni)) continue;
            if (strcmp(nm, "iconsize") == 0) continue;
            for (int q = 0; line[q] && bi < 2030; q++) buf[bi++] = line[q];
            if (bi < 2030) buf[bi++] = '\n';
        }
    }
    for (int j = 0; j < (int)(sizeof icons / sizeof icons[0]); j++) {
        if (icon_removed[j]) continue;
        const char *lab = icons[j].label;
        for (int q = 0; lab[q] && bi < 2040; q++) buf[bi++] = lab[q];
        if (bi < 2040) buf[bi++] = '=';
        char tmp[16]; int ti = 0; int v = icons[j].x;
        if (v < 0) v = 0;
        if (v == 0) tmp[ti++] = '0';
        else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
        while (ti > 0 && bi < 2040) buf[bi++] = tmp[--ti];
        if (bi < 2040) buf[bi++] = ',';
        v = icons[j].y; ti = 0;
        if (v < 0) v = 0;
        if (v == 0) tmp[ti++] = '0';
        else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
        while (ti > 0 && bi < 2030) buf[bi++] = tmp[--ti];
        if (bi < 2030) buf[bi++] = '\n';
    }
    {
        const char *pre = "iconsize=";
        for (int q = 0; pre[q] && bi < 2036; q++) buf[bi++] = pre[q];
        if (bi < 2040) buf[bi++] = (char)('0' + (desktop_icon_size < 0 ? 0 : desktop_icon_size > 2 ? 2 : desktop_icon_size));
        if (bi < 2040) buf[bi++] = '\n';
    }
    state_save("/desktop.ini", buf, bi);
    serial_write("desktop: layout saved\n");
}

static void desktop_load_layout(void)
{
    char buf[2048];
    int n = state_load("/desktop.ini", buf, (int)sizeof buf);
    if (n <= 0) return;
    buf[n] = '\0';
    /* parse lines: label=x,y and iconsize=N */
    int applied = 0;
    char *p = buf;
    while (*p) {
        /* read label */
        char name[32]; int ni = 0;
        while (*p && *p != '=' && *p != '\n' && ni < 31) name[ni++] = *p++;
        name[ni] = '\0';
        if (*p == '=') p++;
        if (strcmp(name, "iconsize") == 0) {
            int sz = 0;
            while (*p >= '0' && *p <= '9') { sz = sz * 10 + (*p - '0'); p++; }
            while (*p && *p != '\n') p++;
            if (*p == '\n') p++;
            if (sz < 0 || sz > 2) sz = 1;
            desktop_icon_size = sz;
            serial_write("desktop: icon size loaded ");
            serial_write_dec((uint64_t)sz);
            serial_write("\n");
            continue;
        }
        /* read x */
        int x = 0;
        while (*p >= '0' && *p <= '9') { x = x * 10 + (*p - '0'); p++; }
        if (*p == ',') p++;
        int y = 0;
        while (*p >= '0' && *p <= '9') { y = y * 10 + (*p - '0'); p++; }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
        /* apply to matching icon */
        for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
            if (icon_removed[i]) continue;
            int match = 1;
            for (int q = 0; ; q++) {
                if (name[q] != icons[i].label[q]) { match = 0; break; }
                if (name[q] == '\0') break;
            }
            if (match) {
                icons[i].x = x; icons[i].y = y;
                applied++;
                serial_write("desktop: layout loaded ");
                serial_write(icons[i].label);
                serial_write(" ");
                serial_write_dec((uint64_t)x);
                serial_write(",");
                serial_write_dec((uint64_t)y);
                serial_write("\n");
            }
        }
    }
    if (applied) serial_write("desktop: layout restored\n");
}

/* Boot-time notices drawn above the login screen and the desktop: disk
 * corruption / fsck repair reported by disk_init(), and the safe mode tag. */
static void draw_system_banner(int W)
{
    int y = 8;
    const char *msg = disk_boot_message();
    if (msg && msg[0]) {
        int tw = gfx_text_ui_width(msg);
        int bw = tw + 28;
        int x = (W - bw) / 2;
        if (x < 4) x = 4;
        gfx_round_rect(x, y, bw, 26, 5, gfx_rgb(0xB0, 0x20, 0x20));
        gfx_text_ui(x + 14, y + 6, msg, gfx_rgb(0xFF, 0xFF, 0xFF));
        y += 30;
    }
    if (wc_safe_mode()) {
        const char *sm = "Mode sans echec";
        int tw = gfx_text_ui_width(sm);
        int bw = tw + 28;
        int x = (W - bw) / 2;
        if (x < 4) x = 4;
        gfx_round_rect(x, y, bw, 26, 5, gfx_rgb(0x99, 0x66, 0x00));
        gfx_text_ui(x + 14, y + 6, sm, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
}

static void draw_status_content(const struct window *w)
{
    static char about_logged[24];
    if (strcmp(about_logged, wc_version()) != 0) {
        int i = 0;
        while (wc_version()[i] && i < (int)sizeof about_logged - 1) {
            about_logged[i] = wc_version()[i];
            i++;
        }
        about_logged[i] = '\0';
        serial_write("wm: about version ");
        serial_write(wc_version());
        serial_write("\n");
    }
    int tx = w->x + 24;
    int ty = w->y + TITLE_H + 18;

    icon_draw(WC_ICON_PC, tx, ty, 48);
    gfx_text_ui_big(tx + 62, ty - 2, "WindClone", C_INK);
    {
        char vl[64]; int vn = 0;
        const char *vp = "Version ";
        for (int i = 0; vp[i] && vn < 60; i++) vl[vn++] = vp[i];
        const char *vv = wc_version();
        for (int i = 0; vv[i] && vn < 62; i++) vl[vn++] = vv[i];
        vl[vn] = '\0';
        gfx_text_ui(tx + 62, ty + 26, vl, C_MUTED);
    }
    gfx_text_ui(tx + 62, ty + 44, tr("systeme_x86_64_ecrit_de_zero"), C_MUTED);

    ty += 70;
    gfx_fill(tx, ty, w->w - 48, 1, C_CHROME_EDGE);
    ty += 12;
    gfx_text_ui_bold(tx, ty, "À propos de cet ordinateur", C_INK);
    ty += 26;
    gfx_text_ui(tx, ty, "Processeur", C_MUTED);
    gfx_text_ui(w->x + w->w - 24 - gfx_text_ui_width("x86_64"), ty, "x86_64", C_INK);
    ty += 22;
    gfx_text_ui(tx, ty, tr("memoire_vive"), C_MUTED);
    gfx_text_ui(w->x + w->w - 24 - gfx_text_ui_width("512 Mo"), ty, "512 Mo", C_INK);
    ty += 22;
    gfx_text_ui(tx, ty, "Version du noyau", C_MUTED);
    gfx_text_ui(w->x + w->w - 24 - gfx_text_ui_width(wc_version()), ty, wc_version(), C_INK);
    ty += 22;
    gfx_text_ui(tx, ty, "Architecture", C_MUTED);
    gfx_text_ui(w->x + w->w - 24 - gfx_text_ui_width("64 bits"), ty, "64 bits", C_INK);
    ty += 22;
    gfx_blit_argb(wc_icon_pixels(WC_ICON_DRIVE, 16), 16, tx, ty + 2);
    gfx_text_ui(tx + 22, ty, "Stockage", C_MUTED);
    gfx_text_ui(w->x + w->w - 24 - gfx_text_ui_width("RAM, initrd"), ty,
                "RAM, initrd", C_INK);
    ty += 26;
    gfx_text_ui(tx, ty, tr("fenetres_fichiers_et_programmes_sont_reels"), C_MUTED);
}

/* The recycle folder name follows the interface language (Corbeille /
 * Recycle Bin). Entries under the other spelling are still accepted so a
 * bin filled before a language change keeps counting. Returns the offset of
 * the entry name after "<bin>/" or 0 when the path is not inside the bin. */
static int bin_entry_prefix(const char *name, uint64_t namelen, int *nested)
{
    const char *names[2];
    names[0] = tr("recycle_bin");
    names[1] = "Corbeille";
    for (int b = 0; b < 2; b++) {
        if (b == 1 && strcmp(names[0], names[1]) == 0) continue;
        const char *bn = names[b];
        uint64_t i = (namelen > 0 && name[0] == '/') ? 1 : 0;
        uint64_t k = 0;
        while (bn[k] && i + k < namelen && name[i + k] == bn[k]) k++;
        if (bn[k] != '\0') continue;
        uint64_t p = i + k;
        if (p >= namelen || name[p] != '/') continue;
        p++;
        if (p >= namelen) continue;
        int nst = 0;
        for (uint64_t z = p; z < namelen; z++)
            if (name[z] == '/') { nst = 1; break; }
        if (nested) *nested = nst;
        return (int)p;
    }
    return 0;
}

/* Direct children of the bin. The window is a view of the real bin, not a
 * fixed "empty" postcard: a file dragged there appears here at once. */
static int trash_count(void)
{
    int n = 0;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0)
            break;
        int nested = 0;
        int p = bin_entry_prefix(de.name, de.namelen, &nested);
        if (!p) continue;
        if (de.namelen > (uint64_t)p + 5 &&
            strncmp(de.name + de.namelen - 5, ".orig", 5) == 0)
            continue;
        if (strcmp(de.name + p, ".wc-trash-meta") == 0)
            continue;
        if (!nested)
            n++;
    }
    static int last_n = -1;
    if (n != last_n) {
        last_n = n;
        serial_write("trash: window count ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
    }
    return n;
}

static int desktop_trash_icon_last = -1;
static int desktop_trash_icon_count(void)
{
    int n = trash_count();
    if (n != desktop_trash_icon_last) {
        desktop_trash_icon_last = n;
        serial_write("trash: icon ");
        serial_write(n > 0 ? "full " : "empty ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
    }
    return n;
}

void desktop_trash_changed(void)
{
    painted_once = 0;
    desktop_trash_icon_count();
}

void desktop_files_changed(void)
{
    desktop_scan_bureau();
    painted_once = 0;
}

/* --- Recycle Bin window ---------------------------------------------------
 * A real list of /Corbeille: name, original location, date and size per row,
 * sorted newest first, with the total at the bottom. Restore / Restore all /
 * Empty go through the same Explorer helpers as the terminal, so the window,
 * the Explorer and `trash` always agree on what the bin holds. */
#define TW_MAX       64
#define TW_VISIBLE    8
#define TW_ROW_H     26
static struct {
    char name[64];
    char path[128];
    char orig[112];
    char date[32];
    uint64_t size;
    uint64_t mtime;
    int is_dir;
} tw_items[TW_MAX];
static int tw_n;
static int tw_sel = -1;
static int tw_scroll;
static int tw_confirm;
static char tw_status[80];
static uint64_t tw_sig;

static int tw_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void tw_copy(char *d, int cap, const char *src)
{
    int i = 0;
    while (i < cap - 1 && src[i]) { d[i] = src[i]; i++; }
    d[i] = '\0';
}
static void tw_u64(char *out, int cap, uint64_t v)
{
    char t[24]; int n = 0;
    do { t[n++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v);
    int o = 0;
    while (n > 0 && o < cap - 1) out[o++] = t[--n];
    out[o] = '\0';
}
static void tw_fmt_size(uint64_t v, char *out, int cap)
{
    uint64_t div = 1;
    const char *unit = "o";
    if (v >= 1024ULL * 1024ULL) { div = 1024ULL * 1024ULL; unit = "Mo"; }
    else if (v >= 1024ULL) { div = 1024ULL; unit = "Ko"; }
    char n[24]; tw_u64(n, (int)sizeof n, v / div);
    int o = 0;
    for (int i = 0; n[i] && o < cap - 1; i++) out[o++] = n[i];
    if (o < cap - 1) out[o++] = ' ';
    for (int i = 0; unit[i] && o < cap - 1; i++) out[o++] = unit[i];
    out[o] = '\0';
}

static uint64_t tw_tree_size(const char *path)
{
    char pref[140];
    tw_copy(pref, (int)sizeof pref, path);
    int pn = tw_len(pref);
    if (pn > 0 && pref[pn - 1] != '/' && pn < (int)sizeof pref - 1) {
        pref[pn++] = '/';
        pref[pn] = '\0';
    }
    /* vfs_dirent names may or may not carry the leading slash depending on
     * the tmpfs store; accept both so a folder's bytes are counted. */
    const char *alt = (pn > 0 && pref[0] == '/') ? pref + 1 : pref;
    int alen = pn - (alt - pref);
    uint64_t total = 0;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        int match = strncmp(de.name, pref, (size_t)pn) == 0;
        if (!match && alen > 0)
            match = strncmp(de.name, alt, (size_t)alen) == 0;
        if (!match) continue;
        if (!(de.flags & WC_ENTRY_DIR))
            total += (uint64_t)de.size;
    }
    return total;
}

/* Original path of a trashed item: the .orig sidecar written by recycle, or
 * the shared .wc-trash-meta/<name>.meta file used by the CLI. */
static void tw_read_orig(const char *path, char *out, int cap)
{
    out[0] = '\0';
    char side[140];
    tw_copy(side, (int)sizeof side, path);
    int sl = tw_len(side);
    if (sl < (int)sizeof side - 5) tw_copy(side + sl, (int)sizeof side - sl, ".orig");
    int64_t fd = vfs_open(side);
    if (fd >= 3) {
        int64_t got = vfs_read(fd, out, (uint64_t)(cap - 1));
        if (got > 0) out[got] = '\0'; else out[0] = '\0';
        vfs_close(fd);
    }
    if (out[0]) {
        int l = tw_len(out);
        while (l > 0 && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' '))
            out[--l] = '\0';
        if (out[0]) return;
    }
    /* meta file: <bin>/.wc-trash-meta/<name>.meta, path= on the first line */
    char base[110];
    int cut = -1;
    for (int i = 0; path[i]; i++) if (path[i] == '/') cut = i;
    if (cut <= 0) return;
    tw_copy(base, (int)sizeof base, path);
    base[cut] = '\0';
    char meta[200];
    int mn = 0;
    for (int i = 0; base[i] && mn < 90; i++) meta[mn++] = base[i];
    const char *suf1 = "/.wc-trash-meta/";
    for (int i = 0; suf1[i] && mn < 180; i++) meta[mn++] = suf1[i];
    const char *nm = path + cut + 1;
    for (int i = 0; nm[i] && mn < 190; i++) meta[mn++] = nm[i];
    const char *suf2 = ".meta";
    for (int i = 0; suf2[i] && mn < 198; i++) meta[mn++] = suf2[i];
    meta[mn] = '\0';
    fd = vfs_open(meta);
    if (fd >= 3) {
        char buf[384];
        int64_t got = vfs_read(fd, buf, (uint64_t)(sizeof buf - 1));
        vfs_close(fd);
        if (got > 0) {
            buf[got] = '\0';
            if (strncmp(buf, "path=", 5) == 0) {
                int o = 0;
                for (int i = 5; buf[i] && buf[i] != '\n' && buf[i] != '\r' && o < cap - 1; i++)
                    out[o++] = buf[i];
                out[o] = '\0';
            }
        }
    }
}

/* Scan /Corbeille into tw_items, sorted by deletion date (newest first), and
 * log the list once when it changes so the QEMU scenario can check it. */
static int tw_scan(void)
{
    tw_n = 0;
    uint64_t total = 0;
    uint64_t sig = 1469598103934665603ULL;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        int nested = 0;
        int pfx = bin_entry_prefix(de.name, de.namelen, &nested);
        if (!pfx || nested) continue;
        const char *rest = de.name + pfx;
        int rl = tw_len(rest);
        if (rl <= 0) continue;
        if (rl > 5 && strcmp(rest + rl - 5, ".orig") == 0) continue;
        if (strcmp(rest, ".wc-trash-meta") == 0) continue;
        if (tw_n >= TW_MAX) break;
        char *name = tw_items[tw_n].name;
        int o = 0;
        while (rest[o] && rest[o] != '/' && o < 63) { name[o] = rest[o]; o++; }
        name[o] = '\0';
        char *path = tw_items[tw_n].path;
        int po = 0;
        if (de.name[0] != '/') path[po++] = '/';
        for (int k = 0; de.name[k] && po < 127; k++) path[po++] = de.name[k];
        path[po] = '\0';
        tw_items[tw_n].is_dir = (vfs_isdir(path) == 1) ? 1 : 0;
        tw_items[tw_n].size = tw_items[tw_n].is_dir ? tw_tree_size(path)
                                                    : (uint64_t)de.size;
        tw_items[tw_n].mtime = vfs_mtime(path);
        tw_read_orig(path, tw_items[tw_n].orig, (int)sizeof tw_items[tw_n].orig);
        tw_items[tw_n].date[0] = '\0';
        if (tw_items[tw_n].mtime)
            settings_format_datetime_from_epoch(tw_items[tw_n].mtime,
                                                tw_items[tw_n].date,
                                                (int)sizeof tw_items[tw_n].date);
        sig ^= (uint64_t)tw_n * 1099511628211ULL;
        for (int k = 0; name[k]; k++) sig = (sig ^ (uint8_t)name[k]) * 1099511628211ULL;
        sig = (sig ^ tw_items[tw_n].size) * 1099511628211ULL;
        sig = (sig ^ tw_items[tw_n].mtime) * 1099511628211ULL;
        total += tw_items[tw_n].size;
        tw_n++;
    }
    /* newest first; same date falls back to the name so the order is stable */
    for (int i = 1; i < tw_n; i++) {
        for (int j = i; j > 0; j--) {
            int sw = 0;
            if (tw_items[j].mtime > tw_items[j - 1].mtime) sw = 1;
            else if (tw_items[j].mtime == tw_items[j - 1].mtime &&
                     strcmp(tw_items[j].name, tw_items[j - 1].name) < 0) sw = 1;
            if (!sw) break;
            char tmp[sizeof tw_items[0]];
            char *a = (char *)&tw_items[j], *b = (char *)&tw_items[j - 1];
            for (unsigned k = 0; k < sizeof tw_items[0]; k++) { tmp[k] = a[k]; a[k] = b[k]; b[k] = tmp[k]; }
        }
    }
    sig = (sig ^ (uint64_t)tw_n) * 1099511628211ULL;
    sig = (sig ^ total) * 1099511628211ULL;
    if (tw_n == 0) { tw_sel = -1; tw_scroll = 0; }
    else {
        if (tw_sel < 0) tw_sel = 0;
        if (tw_sel >= tw_n) tw_sel = tw_n - 1;
        if (tw_sel < tw_scroll) tw_scroll = tw_sel;
        if (tw_sel >= tw_scroll + TW_VISIBLE) tw_scroll = tw_sel - TW_VISIBLE + 1;
        if (tw_scroll > tw_n - TW_VISIBLE) tw_scroll = tw_n > TW_VISIBLE ? tw_n - TW_VISIBLE : 0;
        if (tw_scroll < 0) tw_scroll = 0;
    }
    if (sig != tw_sig) {
        tw_sig = sig;
        tw_status[0] = '\0';   /* the bin changed elsewhere: drop stale status */
        serial_write("trashwin: list count=");
        serial_write_dec((uint64_t)tw_n);
        serial_write(" total=");
        serial_write_dec(total);
        serial_write("\n");
        for (int i = 0; i < tw_n; i++) {
            serial_write("trashwin: item ");
            serial_write(tw_items[i].name);
            serial_write(" orig=");
            serial_write(tw_items[i].orig[0] ? tw_items[i].orig : "-");
            serial_write(" size=");
            serial_write_dec(tw_items[i].size);
            serial_write(" date=");
            serial_write(tw_items[i].date[0] ? tw_items[i].date : "-");
            serial_write(tw_items[i].is_dir ? " dir=1\n" : " dir=0\n");
        }
    }
    return tw_n;
}

static int trashwin_open_window(void)
{
    wins[WIN_TRASH].open = 1;
    wins[WIN_TRASH].min = 0;
    wins[WIN_TRASH].anim_min = 0;
    wins[WIN_TRASH].anim_open = anim_clock();
    wins[WIN_TRASH].paint_slide = ANIM_TRAVEL;
    raise_window(WIN_TRASH);
    tw_scan();
    painted_once = 0;
    return 1;
}

static void tw_status_set(const char *msg)
{
    tw_copy(tw_status, (int)sizeof tw_status, msg);
    painted_once = 0;
}

static void tw_refresh_explorers(void)
{
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open && wins[i].kind == WIN_EXPLORER)
            explorer_refresh_inst(wins[i].ex_inst);
}

static void tw_restore_sel(void)
{
    if (tw_n == 0 || tw_sel < 0 || tw_sel >= tw_n) {
        serial_write("trashwin: refused empty action=restore\n");
        tw_status_set(tr("corbeille_vide_msg"));
        return;
    }
    char name[64], path[128];
    tw_copy(name, (int)sizeof name, tw_items[tw_sel].name);
    tw_copy(path, (int)sizeof path, tw_items[tw_sel].path);
    serial_write("trashwin: restore ");
    serial_write(name);
    serial_write(" path=");
    serial_write(path);
    serial_write("\n");
    int ok = explorer_trash_restore_one(path);
    tw_scan();
    tw_refresh_explorers();
    desktop_trash_changed();
    serial_write("trashwin: restore result ok=");
    serial_write_dec((uint64_t)(ok ? 1 : 0));
    serial_write(" count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    tw_status_set(ok ? tr("restaure") : tr("Restauration impossible"));
}

static void tw_restore_all_act(void)
{
    if (tw_n == 0) {
        serial_write("trashwin: refused empty action=restore_all\n");
        tw_status_set(tr("corbeille_vide_msg"));
        return;
    }
    serial_write("trashwin: restore all start count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    int ok = explorer_trash_restore_all();
    tw_scan();
    tw_refresh_explorers();
    desktop_trash_changed();
    serial_write("trashwin: restore all result ok=");
    serial_write_dec((uint64_t)ok);
    serial_write(" count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    tw_status_set(tr("tout_restaure"));
}

static void tw_empty_open(void)
{
    if (tw_n == 0) {
        serial_write("trashwin: refused empty action=empty\n");
        tw_status_set(tr("corbeille_vide_msg"));
        return;
    }
    tw_confirm = 1;
    serial_write("trashwin: confirm open count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    painted_once = 0;
}

static void tw_empty_cancel(void)
{
    if (!tw_confirm) return;
    tw_confirm = 0;
    serial_write("trashwin: confirm cancel\n");
    painted_once = 0;
}

static void tw_empty_yes(void)
{
    if (!tw_confirm) return;
    tw_confirm = 0;
    serial_write("trashwin: empty confirmed count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    int deleted = explorer_trash_empty();
    tw_scan();
    tw_refresh_explorers();
    desktop_trash_changed();
    serial_write("trashwin: emptied n=");
    serial_write_dec((uint64_t)deleted);
    serial_write(" count=");
    serial_write_dec((uint64_t)tw_n);
    serial_write("\n");
    tw_status_set(tr("corbeille_videe"));
}

static void tw_select(int idx)
{
    if (tw_n == 0 || idx < 0 || idx >= tw_n) return;
    tw_sel = idx;
    if (tw_sel < tw_scroll) tw_scroll = tw_sel;
    if (tw_sel >= tw_scroll + TW_VISIBLE) tw_scroll = tw_sel - TW_VISIBLE + 1;
    serial_write("trashwin: select ");
    serial_write(tw_items[tw_sel].name);
    serial_write("\n");
    painted_once = 0;
}

/* Buttons of the Recycle Bin window. Layout is shared by draw and click. */
static void tw_btn_rect(const struct window *w, int which, int *bx, int *by, int *bw, int *bh)
{
    static const int ox[3] = { 18, 176, 334 };
    static const int ww[3] = { 150, 150, 180 };
    *bx = w->x + ox[which];
    *by = w->y + w->h - 78;
    *bw = ww[which];
    *bh = 30;
}

static void tw_confirm_rect(const struct window *w, int *px, int *py)
{
    *px = w->x + (w->w - 360) / 2;
    *py = w->y + (w->h - 170) / 2;
}

static void trashwin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    struct window fake;
    fake.x = wx; fake.y = wy; fake.w = ww; fake.h = wh;
    tw_scan();
    if (tw_confirm) {
        int px, py;
        tw_confirm_rect(&fake, &px, &py);
        if (my >= py + 120 && my < py + 150) {
            if (mx >= px + 36 && mx < px + 166) { serial_write("trashwin: button empty_yes\n"); tw_empty_yes(); return; }
            if (mx >= px + 194 && mx < px + 324) { serial_write("trashwin: button empty_cancel\n"); tw_empty_cancel(); return; }
        }
        return;
    }
    int listY = wy + TITLE_H + 90;
    for (int r = 0; r < TW_VISIBLE; r++) {
        int idx = tw_scroll + r;
        if (idx >= tw_n) break;
        int ry = listY + r * TW_ROW_H;
        if (my >= ry && my < ry + TW_ROW_H && mx >= wx + 12 && mx < wx + ww - 12) {
            tw_select(idx);
            return;
        }
    }
    for (int b = 0; b < 3; b++) {
        int bx, by, bw, bh;
        tw_btn_rect(&fake, b, &bx, &by, &bw, &bh);
        if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
            serial_write(b == 0 ? "trashwin: button restore\n" :
                         b == 1 ? "trashwin: button restore_all\n" :
                                  "trashwin: button empty\n");
            if (b == 0) tw_restore_sel();
            else if (b == 1) tw_restore_all_act();
            else tw_empty_open();
            return;
        }
    }
}

static void trashwin_key(int ch)
{
    tw_scan();
    if (tw_confirm) {
        if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y' || ch == '\n' || ch == '\r') {
            serial_write("trashwin: key confirm\n");
            tw_empty_yes();
        } else if (ch == 'n' || ch == 'N' || ch == 27) {
            serial_write("trashwin: key cancel\n");
            tw_empty_cancel();
        }
        return;
    }
    if (ch == 0x1F || ch == 0x1E) {
        if (tw_n > 0) {
            int n = tw_sel + (ch == 0x1F ? 1 : -1);
            if (n < 0) n = 0;
            if (n >= tw_n) n = tw_n - 1;
            tw_select(n);
        }
        return;
    }
    if (ch == 'r' || ch == 'R' || ch == '\n' || ch == '\r') {
        serial_write("trashwin: key restore\n");
        tw_restore_sel();
    } else if (ch == 't' || ch == 'T') {
        serial_write("trashwin: key restore_all\n");
        tw_restore_all_act();
    } else if (ch == 'v' || ch == 'V') {
        serial_write("trashwin: key empty\n");
        tw_empty_open();
    } else if (ch == 'j' || ch == 'J') {
        if (tw_n > 0 && tw_sel < tw_n - 1) tw_select(tw_sel + 1);
    } else if (ch == 'k' || ch == 'K') {
        if (tw_n > 0 && tw_sel > 0) tw_select(tw_sel - 1);
    }
}

static int trashwin_confirm_open(void)
{
    return tw_confirm;
}

static void draw_trash_content(const struct window *w)
{
    int bx = w->x;
    int by = w->y + TITLE_H;
    /* Opaque body so the columns stay readable over the wallpaper. */
    gfx_fill(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1, C_BODY);
    tw_scan();
    uint64_t total = 0;
    for (int i = 0; i < tw_n; i++) total += tw_items[i].size;

    /* Header: icon, title, count + total. */
    icon_draw(tw_n > 0 ? WC_ICON_TRASH_FULL : WC_ICON_TRASH, bx + 18, by + 14, 40);
    gfx_text_ui_big(bx + 68, by + 10, tr("recycle_bin"), C_INK);
    char sub[96]; int sl = 0;
    {
        char cnt[24]; tw_u64(cnt, (int)sizeof cnt, (uint64_t)tw_n);
        for (int i = 0; cnt[i]; i++) sub[sl++] = cnt[i];
        const char *w1 = tw_n == 1 ? tr("tw_elem_one") : tr("tw_elem_many");
        for (int i = 0; w1[i] && sl < 76; i++) sub[sl++] = w1[i];
        const char *sep = "  -  ";
        for (int i = 0; sep[i] && sl < 80; i++) sub[sl++] = sep[i];
        const char *tl = tr("tw_total");
        for (int i = 0; tl[i] && sl < 86; i++) sub[sl++] = tl[i];
        char ts[24]; tw_fmt_size(total, ts, (int)sizeof ts);
        for (int i = 0; ts[i] && sl < 94; i++) sub[sl++] = ts[i];
        sub[sl] = '\0';
    }
    gfx_text_ui(bx + 68, by + 34, sub, C_MUTED);

    /* Column headers. */
    int colY = by + 68;
    int xName = bx + 18, xOrig = bx + 176, xDate = bx + 344, xSize = bx + 474;
    gfx_text_ui_bold(xName, colY, tr("Nom"), C_MUTED);
    gfx_text_ui_bold(xOrig, colY, tr("Emplacement d'origine"), C_MUTED);
    gfx_text_ui_bold(xDate, colY, tr("Date"), C_MUTED);
    gfx_text_ui_bold(xSize, colY, tr("Taille"), C_MUTED);
    int listY = by + 90;
    gfx_fill(bx + 14, listY - 4, w->w - 28, 1, C_CHROME_EDGE);

    uint32_t sel_bg = C_ACCENT;
    uint32_t sel_ink = C_WHITE;
    if (tw_n == 0) {
        gfx_text_ui(bx + (w->w - gfx_text_ui_width(tr("corbeille_vide_msg"))) / 2,
                    listY + 74, tr("corbeille_vide_msg"), C_MUTED);
        gfx_text_ui(bx + (w->w - gfx_text_ui_width(tr("les_elements_supprimes_dans_lexplorateur"))) / 2,
                    listY + 100, tr("les_elements_supprimes_dans_lexplorateur"), C_MUTED);
        gfx_text_ui(bx + (w->w - gfx_text_ui_width(tr("arrivent_ici_avant_detre_effaces"))) / 2,
                    listY + 122, tr("arrivent_ici_avant_detre_effaces"), C_MUTED);
    } else {
        for (int r = 0; r < TW_VISIBLE; r++) {
            int idx = tw_scroll + r;
            if (idx >= tw_n) break;
            int ry = listY + r * TW_ROW_H;
            int selected = (idx == tw_sel);
            if (selected)
                gfx_round_rect(bx + 12, ry + 1, w->w - 24, TW_ROW_H - 2, 6, sel_bg);
            uint32_t ink = selected ? sel_ink : C_INK;
            uint32_t muted = selected ? sel_ink : C_MUTED;
            gfx_text_ui_ellipsis(xName, ry + 5, tw_items[idx].name, 150, ink);
            gfx_text_ui_ellipsis(xOrig, ry + 5,
                                 tw_items[idx].orig[0] ? tw_items[idx].orig : "-", 160, muted);
            gfx_text_ui_ellipsis(xDate, ry + 5,
                                 tw_items[idx].date[0] ? tw_items[idx].date : "-", 120, muted);
            char sz[24];
            if (tw_items[idx].is_dir && tw_items[idx].size == 0) {
                const char *fold = tr("folder_item");
                int fi = 0; while (fold[fi] && fi < 22) { sz[fi] = fold[fi]; fi++; }
                sz[fi] = '\0';
            } else tw_fmt_size(tw_items[idx].size, sz, (int)sizeof sz);
            gfx_text_ui_ellipsis(xSize, ry + 5, sz, 140, muted);
        }
    }

    /* Status line, buttons, footer total. */
    if (tw_status[0])
        gfx_text_ui(bx + 18, w->y + w->h - 104, tw_status, C_MUTED);
    for (int b = 0; b < 3; b++) {
        int rx, ry, rw, rh;
        tw_btn_rect(w, b, &rx, &ry, &rw, &rh);
        int disabled = (tw_n == 0);
        uint32_t bg = disabled ? C_HOVER : (b == 2 ? C_CLOSE : C_ACCENT);
        uint32_t fg = disabled ? C_MUTED : C_WHITE;
        gfx_round_rect(rx, ry, rw, rh, 6, bg);
        const char *lab = b == 0 ? tr("Restaurer") : b == 1 ? tr("Restaurer tout") : tr("vider_la_corbeille");
        gfx_text_ui(rx + (rw - gfx_text_ui_width(lab)) / 2, ry + 8, lab, fg);
    }
    char foot[96]; int fl = 0;
    {
        char n[24]; tw_u64(n, (int)sizeof n, (uint64_t)tw_n);
        for (int i = 0; n[i]; i++) foot[fl++] = n[i];
        const char *w1 = tw_n == 1 ? tr("tw_elem_one") : tr("tw_elem_many");
        for (int i = 0; w1[i] && fl < 56; i++) foot[fl++] = w1[i];
        const char *bar = "   |   ";
        for (int i = 0; bar[i] && fl < 64; i++) foot[fl++] = bar[i];
        const char *tl = tr("tw_total");
        for (int i = 0; tl[i] && fl < 78; i++) foot[fl++] = tl[i];
        char ts[24]; tw_fmt_size(total, ts, (int)sizeof ts);
        for (int i = 0; ts[i] && fl < 94; i++) foot[fl++] = ts[i];
        foot[fl] = '\0';
    }
    gfx_text_ui_bold(bx + 18, w->y + w->h - 36, foot, C_INK);

    if (tw_confirm) {
        gfx_blend_rect(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1,
                       gfx_rgb(0, 0, 0), 110);
        int px, py;
        tw_confirm_rect(w, &px, &py);
        gfx_round_rect(px, py, 360, 170, 10, C_CHROME_EDGE);
        gfx_round_rect(px + 1, py + 1, 358, 168, 9, C_BODY);
        const char *title = tr("Vider la corbeille ?");
        gfx_text_ui_big(px + (360 - gfx_text_ui_big_width(title)) / 2, py + 18, title, C_INK);
        char msg[80]; int ml = 0;
        char cn[24]; tw_u64(cn, (int)sizeof cn, (uint64_t)tw_n);
        for (int i = 0; cn[i]; i++) msg[ml++] = cn[i];
        const char *m1 = tw_n == 1 ? tr("tw_confirm_one") : tr("tw_confirm_many");
        for (int i = 0; m1[i] && ml < 76; i++) msg[ml++] = m1[i];
        msg[ml] = '\0';
        gfx_text_ui(px + (360 - gfx_text_ui_width(msg)) / 2, py + 58, msg, C_INK);
        const char *hint = tr("tw_confirm_hint");
        gfx_text_ui(px + (360 - gfx_text_ui_width(hint)) / 2, py + 82, hint, C_MUTED);
        const char *yes = tr("Vider"), *no = tr("Annuler");
        gfx_round_rect(px + 36, py + 120, 130, 30, 6, C_CLOSE);
        gfx_text_ui(px + 36 + (130 - gfx_text_ui_width(yes)) / 2, py + 128, yes, C_WHITE);
        gfx_round_rect(px + 194, py + 120, 130, 30, 6, C_HOVER);
        gfx_text_ui(px + 194 + (130 - gfx_text_ui_width(no)) / 2, py + 128, no, C_INK);
    }
}

/* Inset of a rounded-rect row: how many pixels are outside the quarter disc at
 * the top or bottom corner. Same rule as gfx_round_rect's corner mask. */
static int wc_rr_inset(int row, int h, int r)
{
    if (r <= 0 || (row >= r && row < h - r)) return 0;
    int yy = (row < r) ? (r - 1 - row) : (row - (h - r));
    int ins = 0;
    while (ins < r) {
        int cx = r - 1 - ins;
        if (cx * cx + yy * yy <= r * r + r) break;
        ins++;
    }
    return ins;
}

/* Repaint only the 1-pixel rounded border ring, leaving the glass inside it
 * untouched (gfx_round_rect fills the whole rectangle, so it cannot be used
 * after the blur or it wipes the translucent body). */
static void draw_glass_border(int x, int y, int w, int h, int r, uint32_t rgb)
{
    if (w <= 0 || h <= 0) return;
    if (r <= 0) { gfx_frame(x, y, w, h, rgb); return; }
    for (int row = 0; row < h; row++) {
        int io = wc_rr_inset(row, h, r);
        int oy = y + row;
        int ol = x + io, orr = x + w - 1 - io;
        if (ol > orr) continue;
        if (row == 0 || row == h - 1) { gfx_fill(ol, oy, orr - ol + 1, 1, rgb); continue; }
        int ii = 1 + wc_rr_inset(row - 1, h - 2, r - 1);
        int il = x + ii, ir = x + w - 1 - ii;
        if (il > ol) gfx_fill(ol, oy, il - ol, 1, rgb);
        if (orr > ir) gfx_fill(ir + 1, oy, orr - ir, 1, rgb);
        if (il > ir) gfx_fill(ol, oy, orr - ol + 1, 1, rgb);
    }
}

/* Snapshot of the last completed frame and the z-order position of the window
 * being drawn, so a window's glass reads the windows stacked above it too. */
static int g_draw_pos = WIN_TOTAL;
static uint32_t *scene_prev;
static int scene_prev_w, scene_prev_h;
static void scene_prev_capture(int W, int H)
{
    if (W <= 0 || H <= 0) return;
    if (scene_prev == NULL || scene_prev_w != W || scene_prev_h != H) {
        if (scene_prev != NULL) { kfree(scene_prev); scene_prev = NULL; }
        scene_prev = gfx_alloc_surface(W, H);
        scene_prev_w = W; scene_prev_h = H;
    }
    if (scene_prev != NULL)
        gfx_copy_out(scene_prev, W, 0, 0, W, H);
}

/* `front` is passed in rather than derived from the pointer, because an
 * animating window is drawn from a shifted copy of itself: comparing that copy
 * against &wins[] would make the focused window paint as if it were behind. */
static void draw_window(struct window *w, int front)
{
    int mx = mouse_x();
    int my = mouse_y();
    int console = (w->kind == WIN_TERM || w->kind == WIN_PROGRAM);
    /* The active window carries the accent border and a deeper drop shadow;
     * inactive windows keep the quiet grey edge and a lighter shadow, so the
     * front window reads at a glance. */
    uint32_t border = console ? (front ? gfx_rgb(0x3C, 0x8C, 0xD8) : gfx_rgb(0x2B, 0x36, 0x48))
                              : (front ? C_ACCENT : C_CHROME_EDGE);
    /* The compositor supplies the blurred local backdrop. High contrast turns
     * Mica off: windows then keep a solid themed body and a solid caption. */
    int mica_ok = !gfx_contrast_on();
    const char *blur_key = window_blur_key(w);
    int wblur = settings_blur_radius_for(blur_key);
    gfx_blur_set_radius(wblur);

    /* Shadow only when there is room behind the window: a maximised one
     * has no behind, and the extra pixels would poke into the taskbar. It is a
     * blend, not a navy slab, so it reads as a soft drop over the wallpaper the
     * way an overlapping window does on the desktop people actually use. */
    int r = w->max ? 0 : WIN_RADIUS;
    if (!w->max && !w->fullscreen) {
        int cx, cy, cw, ch;
        gfx_get_clip(&cx, &cy, &cw, &ch);
        /* A partial repaint confined to the window body cannot touch the
         * shadow; anything else recomposes the soft falloff around the frame. */
        if (!(cx >= w->x && cy >= w->y && cx + cw <= w->x + w->w &&
              cy + ch <= w->y + w->h))
            gfx_shadow_round(w->x, w->y, w->w, w->h, WIN_RADIUS,
                             front ? 30 : 18, front ? 11 : 5, front ? 205 : 105);
    }

    /* Windows 11 corners: a rounded body with a one-pixel edge that follows the
     * round, and a title strip whose top corners match. A maximised window gets
     * r = 0, which every one of these primitives already treats as a plain fill,
     * so a full-screen window keeps its square edges without a single special
     * case in the drawing code. */
    /* Local Mica/Acrylic backdrop: sample the composited pixels actually
     * behind this window (desktop icons and windows below included), once per
     * frame, before the frame paints over them. The blur is therefore local to
     * each window and not a fixed copy of the wallpaper. */
    int local_ok = 0;
    int mon = 0;
    uint32_t msig = 0;
    int fx = w->x + 1, fy = w->y + 1, fw = w->w - 2, fh = w->h - 2;
    static uint32_t *mica_bg;
    static int mica_bg_w, mica_bg_h;
    if (mica_ok && !w->fullscreen && !w->frameless && fw > 0 && fh > 0) {
        int SW = gfx_width(), SH = gfx_height();
        if (SW > 0 && SH > 0) {
            if (mica_bg == NULL || mica_bg_w != SW || mica_bg_h != SH) {
                if (mica_bg != NULL) {
                    kfree(mica_bg);
                    mica_bg = NULL;
                }
                mica_bg = gfx_alloc_surface(SW, SH);
                mica_bg_w = SW;
                mica_bg_h = SH;
            }
            if (mica_bg != NULL) {
                /* Per-monitor Mica: the window belongs to the logical monitor
                 * that holds its centre. Its backdrop is sampled from that
                 * monitor's own crop, clamped to the monitor edges, with a
                 * parallax offset relative to that monitor's origin. */
                int mx0, my0, mx1, my1;
                mon = monitor_at_point(w->x + w->w / 2, w->y + w->h / 2, SW, SH);
                monitor_rect(mon, SW, SH, &mx0, &my0, &mx1, &my1);
                msig = mica_app_signature(monitor_signature(mon, SW, SH), blur_key);
                int moff_x = (w->x - mx0) / 4;
                int moff_y = (w->y - my0) / 4;
                if (moff_x < 0) moff_x = 0;
                if (moff_y < 0) moff_y = 0;
                int x0 = fx < 0 ? 0 : fx, y0 = fy < 0 ? 0 : fy;
                int x1 = fx + fw > SW ? SW : fx + fw;
                int y1 = fy + fh > SH ? SH : fy + fh;
                if (x1 > x0 && y1 > y0) {
                    int above_rects[WIN_TOTAL * 4], above_n = 0;
                    const uint32_t *above = NULL;
                    if (scene_prev != NULL && scene_prev_w == SW && scene_prev_h == SH &&
                        g_draw_pos >= 0 && g_draw_pos < WIN_TOTAL) {
                        for (int oi = g_draw_pos + 1; oi < WIN_TOTAL; oi++) {
                            struct window *aw = &wins[order[oi]];
                            if (!aw->open || aw->min || aw == w) continue;
                            if (aw->desktop != -1 && aw->desktop != current_desktop) continue;
                            if (above_n >= WIN_TOTAL) break;
                            above_rects[above_n * 4 + 0] = aw->x;
                            above_rects[above_n * 4 + 1] = aw->y;
                            above_rects[above_n * 4 + 2] = aw->w;
                            above_rects[above_n * 4 + 3] = aw->h;
                            above_n++;
                        }
                        if (above_n > 0) above = scene_prev;
                    }
                    gfx_local_backdrop_ex(NULL, 0, above, above_rects, above_n,
                                          x0, y0, x1 - x0, y1 - y0, moff_x, moff_y,
                                          mx0, my0, mx1, my1,
                                          mica_bg + (uint32_t)y0 * (uint32_t)SW + (uint32_t)x0,
                                          SW);
                    local_ok = 1;
                    {
                        static int fr_r[2] = { -1, -1 }, fr_a[2] = { -1, -1 };
                        static char fr_win[2][64];
                        int ci = console ? 1 : 0;
                        const char *wt = w->title ? w->title : "";
                        if (wblur != fr_r[ci] || above_n != fr_a[ci] || strcmp(fr_win[ci], wt) != 0) {
                            int wi = 0;
                            while (wt[wi] && wi < 62) { fr_win[ci][wi] = wt[wi]; wi++; }
                            fr_win[ci][wi] = '\0';
                            fr_r[ci] = wblur; fr_a[ci] = above_n;
                            serial_write(console ? "wm: acrylic local backdrop fullres r="
                                                 : "wm: mica local backdrop fullres r=");
                            serial_write_dec((uint64_t)wblur);
                            serial_write(" above=");
                            serial_write_dec((uint64_t)above_n);
                            serial_write("\n");
                        }
                    }
                }
            }
        }
    }
    gfx_round_rect(w->x, w->y, w->w, w->h, r, border);
    /* Opaque body only when Mica is off or the window has no glass (fullscreen,
     * frameless). With Mica on, the glass below paints the blurred backdrop
     * straight away so the wallpaper, icons and windows below show through. */
    if (!mica_ok || w->fullscreen || w->frameless)
        gfx_round_rect(w->x + 1, w->y + 1, w->w - 2, w->h - 2, r ? r - 1 : 0,
                       console ? term_bg_color : C_BODY);
    /* Real Mica / Acrylic over the whole window surface (0.1.661): copy the
     * wallpaper under the entire frame, blur it twice and tint it so every
     * translucent app surface sees the desktop behind the glass, not only the
     * caption strip. Rounded corners keep the border ring already painted. */
    if (!w->fullscreen && !w->frameless) {
        if (!mica_ok) {
            static int mica_fallback_logged = 0;
            if (!mica_fallback_logged) {
                mica_fallback_logged = 1;
                serial_write("wm: mica full fallback solid\n");
            }
        }
        if (mica_ok && fw > 0 && fh > 0) {
            if (local_ok) {
                /* mica_bg already holds the blurred backdrop for this window. */
                gfx_blit_surface(mica_bg + (uint32_t)fy * (uint32_t)mica_bg_w + (uint32_t)fx,
                                 fx, fy, fw, fh, mica_bg_w);
            } else {
                if (!wall_blur_ready && wall != NULL && wall_w > 0 && wall_h > 0)
                    wall_blur_build(wall_w, wall_h);
                const uint32_t *wsrc = wall_blur_ready ? wall_blur : wall;
                if (wsrc != NULL && wall_w > 0 && wall_h > 0) {
                    for (int row = 0; row < fh; row++) {
                        int inset = (r > 0 && (row < r || row >= fh - r)) ? r : 0;
                        int bw = fw - inset * 2;
                        if (bw <= 0) continue;
                        int sy = (fy + row) % wall_h; if (sy < 0) sy += wall_h;
                        int sx = (fx + inset) % wall_w; if (sx < 0) sx += wall_w;
                        if (sx + bw > wall_w) bw = wall_w - sx;
                        if (bw > 0)
                            gfx_blit_surface(wsrc + (uint32_t)sy * (uint32_t)wall_w + sx,
                                             fx + inset, fy + row, bw, 1, wall_w);
                    }
                }
                if (!wall_blur_ready) {
                    gfx_blur_rect(fx, fy, fw, fh);
                    
                }
            }
            uint32_t body_tint = C_BODY;
            if (!console) {
                /* Each app and screen signs its own Mica: a tiny tint shift
                 * derived from the app+monitor signature, so the same window
                 * on another app or screen has its own signed glass. */
                int d = (int)(msig & 3u) - 1;
                int cr = (int)((body_tint >> 16) & 0xFF) + d;
                int cg = (int)((body_tint >> 8) & 0xFF) + d;
                int cb = (int)(body_tint & 0xFF) + d;
                if (cr < 0) { cr = 0; }
                if (cr > 255) { cr = 255; }
                if (cg < 0) { cg = 0; }
                if (cg > 255) { cg = 255; }
                if (cb < 0) { cb = 0; }
                if (cb > 255) { cb = 255; }
                body_tint = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
            }
            /* Translucent glass: the local blurred backdrop must stay clearly
             * visible through the whole body, otherwise the per-app blur radius
             * cannot be told apart by eye (issue #279 follow-up). */
            gfx_round_blend_rect(fx, fy, fw, fh, r ? r - 1 : 0,
                                 console ? gfx_rgb(0x0C, 0x0C, 0x0C) : body_tint,
                                 console ? 112 : 112);
            {
                static int mica_body_logged = 0, acrylic_body_logged = 0;
                if (console && !acrylic_body_logged) {
                    acrylic_body_logged = 1;
                    serial_write("wm: acrylic body translucent alpha=112\n");
                }
                if (!console && !mica_body_logged) {
                    mica_body_logged = 1;
                    serial_write("wm: mica body translucent alpha=112\n");
                }
            }
            draw_glass_border(w->x, w->y, w->w, w->h, r, border);
            static int mica_surface_logged = 0, acrylic_surface_logged = 0;
            static int mica_local_logged = 0, acrylic_local_logged = 0;
            if (console && !acrylic_surface_logged) {
                acrylic_surface_logged = 1;
                serial_write("wm: acrylic surface blur real\n");
            }
            if (!console && !mica_surface_logged) {
                mica_surface_logged = 1;
                serial_write("wm: mica surface blur real\n");
            }
            if (local_ok && console && !acrylic_local_logged) {
                acrylic_local_logged = 1;
                serial_write("wm: acrylic local backdrop real\n");
            }
            if (local_ok && !console && !mica_local_logged) {
                mica_local_logged = 1;
                serial_write("wm: mica local backdrop real\n");
            }
            if (local_ok && front) {
                int lid = w->log_id;
                if (lid < 0 || lid >= WIN_TOTAL) lid = 0;
                int first = (lg_app[lid][0] == '\0');
                int app_changed = first || strcmp(lg_app[lid], blur_key) != 0;
                int mon_changed = first || mon != lg_mon[lid];
                if (first || w->x != lg_x[lid] || w->y != lg_y[lid] ||
                    wblur != lg_blur[lid] || mon_changed ||
                    w->w != lg_w[lid] || w->h != lg_h[lid] || app_changed) {
                    lg_x[lid] = w->x; lg_y[lid] = w->y;
                    lg_blur[lid] = wblur; lg_mon[lid] = mon;
                    lg_w[lid] = w->w; lg_h[lid] = w->h;
                    int kn = 0;
                    while (blur_key[kn] && kn < (int)sizeof lg_app[lid] - 1) {
                        lg_app[lid][kn] = blur_key[kn]; kn++;
                    }
                    lg_app[lid][kn] = '\0';
                    int SWl = gfx_width(), SHl = gfx_height();
                    int cx2 = fx + fw / 2, cy2 = fy + fh / 2;
                    if (cx2 < 0) cx2 = 0; else if (cx2 >= SWl) cx2 = SWl - 1;
                    if (cy2 < 0) cy2 = 0; else if (cy2 >= SHl) cy2 = SHl - 1;
                    uint32_t bgp = mica_bg[(uint32_t)cy2 * (uint32_t)mica_bg_w + (uint32_t)cx2];
                    int mx0, my0, mx1, my1;
                    monitor_rect(mon, SWl, SHl, &mx0, &my0, &mx1, &my1);
                    int dxv = (w->x - mx0) / 4;
                    int dyv = (w->y - my0) / 4;
                    if (dxv < 0) dxv = 0;
                    if (dyv < 0) dyv = 0;
                    serial_write(console ? "wm: acrylic offset x=" : "wm: mica offset x=");
                    serial_write_dec((uint64_t)w->x);
                    serial_write(" y=");
                    serial_write_dec((uint64_t)w->y);
                    serial_write(" dx=");
                    serial_write_dec((uint64_t)dxv);
                    serial_write(" dy=");
                    serial_write_dec((uint64_t)dyv);
                    serial_write(" blur=");
                    serial_write_dec((uint64_t)wblur);
                    serial_write(" bg=");
                    serial_write_dec((uint64_t)(bgp & 0xFFFFFFu));
                    serial_write(" w=");
                    serial_write_dec((uint64_t)w->w);
                    serial_write(" h=");
                    serial_write_dec((uint64_t)w->h);
                    serial_write(" mon=");
                    serial_write_dec((uint64_t)mon);
                    serial_write(" sig=");
                    serial_write_dec((uint64_t)msig);
                    serial_write(" app=");
                    serial_write(blur_key);
                    serial_write("\n");
                    if (mon_changed) {
                        serial_write("wm: mica monitor sign window=");
                        serial_write(w->title ? w->title : "");
                        serial_write(" mon=");
                        serial_write_dec((uint64_t)mon);
                        serial_write(" x=");
                        serial_write_dec((uint64_t)mx0);
                        serial_write(" w=");
                        serial_write_dec((uint64_t)(mx1 - mx0));
                        serial_write(" sig=");
                        serial_write_dec((uint64_t)msig);
                        serial_write(" app=");
                        serial_write(blur_key);
                        serial_write("\n");
                    }
                    if (app_changed) {
                        serial_write(console ? "wm: acrylic app sign window=" : "wm: mica app sign window=");
                        serial_write(w->title ? w->title : "");
                        serial_write(" app=");
                        serial_write(blur_key);
                        serial_write(" mon=");
                        serial_write_dec((uint64_t)mon);
                        serial_write(" sig=");
                        serial_write_dec((uint64_t)msig);
                        serial_write("\n");
                    }
                }
            }
        }
    }
    if (!w->fullscreen && !w->frameless) {
        /* The caption follows the light/dark theme: a soft Mica strip in the
         * theme's own colour family, slightly lifted on the active window,
         * never a slab of accent blue. */
        uint32_t cap_bg = console ? gfx_rgb(0x20, 0x20, 0x20)
                         : front ? (ui_theme ? gfx_rgb(0x2B, 0x2B, 0x2B) : gfx_rgb(0xF2, 0xF2, 0xF2))
                                 : C_TITLE;
        static int cap_theme_logged = -1;
        if (front && !console && cap_theme_logged != ui_theme) {
            cap_theme_logged = ui_theme;
            serial_write(ui_theme ? "wm: caption follows theme dark\n"
                                  : "wm: caption follows theme light\n");
        }
        /* Real Mica / Acrylic (0.1.605): the caption is not a flat slab. The
         * wallpaper surface is copied under the title strip, blurred twice
         * and tinted with the caption colour, so the desktop shows through
         * the bar exactly as Mica samples the wallpaper on Windows 11. The
         * console title strip is the darker Acrylic variant. */
        {
            int tx = w->x + 1, ty = w->y + 1;
            int tw = w->w - 2, th = TITLE_H - 1;
            if (mica_ok && tw > 0 && th > 0) {
                if (local_ok) {
                    int bw = tw, bh = th;
                    if (ty + bh > mica_bg_h) bh = mica_bg_h - ty;
                    if (tx + bw > mica_bg_w) bw = mica_bg_w - tx;
                    if (bw > 0 && bh > 0)
                        gfx_blit_surface(mica_bg + (uint32_t)ty * (uint32_t)mica_bg_w + (uint32_t)tx,
                                         tx, ty, bw, bh, mica_bg_w);
                } else {
                    if (!wall_blur_ready && wall != NULL && wall_w > 0 && wall_h > 0)
                        wall_blur_build(wall_w, wall_h);
                    const uint32_t *wsrc2 = wall_blur_ready ? wall_blur : wall;
                    if (wsrc2 != NULL && wall_w > 0 && wall_h > 0) {
                        int sx = tx % wall_w; if (sx < 0) sx += wall_w;
                        int sy = ty % wall_h; if (sy < 0) sy += wall_h;
                        int bw = tw; if (sx + bw > wall_w) bw = wall_w - sx;
                        int bh = th; if (sy + bh > wall_h) bh = wall_h - sy;
                        if (bw > 0 && bh > 0)
                            gfx_blit_surface(wsrc2 + (uint32_t)sy * (uint32_t)wall_w + sx,
                                             tx, ty, bw, bh, wall_w);
                    }
                    if (!wall_blur_ready) {
                        gfx_blur_rect(tx, ty, tw, th);
                        
                    }
                }
                if (console)
                    gfx_round_blend_rect(tx, ty, tw, th, r ? r - 1 : 0,
                                         gfx_rgb(0x18, 0x18, 0x18), 112);
                else
                    gfx_round_blend_rect(tx, ty, tw, th, r ? r - 1 : 0,
                                         cap_bg, 104);
                static int mica_logged = 0, acrylic_logged = 0;
                if (console && !acrylic_logged) {
                    acrylic_logged = 1;
                    serial_write("wm: acrylic title blur real\n");
                }
                if (!console && !mica_logged) {
                    mica_logged = 1;
                    serial_write("wm: mica title blur real\n");
                }
            }
        }

        /* A caption is centred on the taller 38 px strip, with the app icon and
         * a 13 px Selawik title on the same baseline; a hairline separates it
         * from the body the way the Mica caption does on Windows 11. */
        int cap_ty = w->y + (TITLE_H - 16) / 2;

        /* Windows Terminal style caption: every open tab is a rounded chip
         * with its own icon, title and (active tab) accent underline and close
         * glyph; the new-tab "+" follows the last tab. The same geometry is
         * what shell_term_tab_hit() tests on a click. */
        if (console) {
            if (w->kind == WIN_TERM) {
                int tleft = w->x + 8;
                int tright = w->x + w->w - 3 * BTN_W - 84;
                if (tright < tleft) tright = tleft;
                int tx = tleft;
                int ntabs = shell_term_tab_count();
                for (int ti = 0; ti < ntabs; ti++) {
                    int tw = shell_term_tab_width(ti);
                    if (tx + tw > tright) break;
                    int act = (ti == shell_term_tab_active());
                    gfx_round_top(tx, w->y + 3, tw, TITLE_H - 3, 7,
                                  act ? gfx_rgb(0x2D, 0x2D, 0x2D) : gfx_rgb(0x24, 0x24, 0x24));
                    if (act)
                        gfx_round_top(tx + 8, w->y + TITLE_H - 3, tw - 16, 2, 0,
                                      gfx_rgb(0x60, 0xCD, 0xFF));
                    gfx_blit_argb(wc_icon_pixels(WC_ICON_TERMINAL, 16), 16,
                                  tx + 8, cap_ty);
                    gfx_text_ui_ellipsis(tx + 28, cap_ty + 1, shell_term_tab_title(ti),
                                         tw - (act ? 52 : 36),
                                         act ? C_WHITE : gfx_rgb(0xB8, 0xC0, 0xCC));
                    if (act)
                        gfx_text_ui(tx + tw - 18, cap_ty, "x", gfx_rgb(0xCF, 0xCF, 0xCF));
                    tx += tw + 4;
                }
                if (tx + 34 <= tright)
                    gfx_text_ui(tx + 12, cap_ty + 1, "+", gfx_rgb(0xCF, 0xCF, 0xCF));
            } else {
                int avail = w->w - 3 * BTN_W - 92;
                if (avail < 90) avail = 90;
                int tw = gfx_text_ui_width(tr(w->title)) + 54;
                if (tw > avail) tw = avail;
                gfx_round_top(w->x + 8, w->y + 3, tw, TITLE_H - 3, 7,
                              gfx_rgb(0x2D, 0x2D, 0x2D));
                gfx_round_top(w->x + 8 + 10, w->y + TITLE_H - 3, tw - 20, 2, 0,
                              gfx_rgb(0x60, 0xCD, 0xFF));
                gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 16), 16,
                              w->x + 12, cap_ty);
                gfx_text_ui_ellipsis(w->x + 34, cap_ty + 1, tr(w->title),
                                     tw - 20 - 30, C_WHITE);
            }
        } else {
            gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 16), 16,
                          w->x + 12, cap_ty);
            /* A long title stops before the first caption button: text under a
             * button is text nobody can read and a click nobody means. */
            gfx_text_ui_ellipsis(w->x + 34, cap_ty + 1, tr(w->title),
                                 w->w - 34 - 3 * BTN_W - 10,
                                 front ? C_INK : C_MUTED);
        }
        gfx_fill(w->x + 1, w->y + TITLE_H - 1, w->w - 2, 1,
                 console ? gfx_rgb(0x33, 0x33, 0x33) : C_CHROME_EDGE);
        for (int btn = BTN_MIN; btn <= BTN_CLOSE; btn++)
            draw_title_button(w, btn,
                              title_button_at(w, mx, my) == btn && front, front);
    }

    /* The body is clipped to the window, not just to the frame's damage box.
     * A program's surface is a 62-column grid and a window can be resized to
     * 200 px wide: without this the text ran out of its own window and landed
     * on whatever was beside it. The clip is the compositor's, narrowed for
     * the body and put back afterwards, so a partial repaint still works. */
    int qx, qy, qw, qh;
    gfx_get_clip(&qx, &qy, &qw, &qh);
    int bx0 = w->x + 1, by0 = (w->fullscreen || w->frameless) ? w->y : w->y + TITLE_H;
    int bx1 = w->x + w->w - 1, by1 = w->y + w->h - 1;
    if (w->fullscreen || w->frameless) { bx0 = w->x; bx1 = w->x + w->w; }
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
        explorer_draw_inst(w->ex_inst, w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_DEVMGR)
        devmgr_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_SETTINGS)
        settings_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_CONTROL)
        controlwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_REGEDIT)
        regedit_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_SNIP)
        snipwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_CALENDAR)
        calendarwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_CLOCK)
        clockwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_VIDEO)
        videowin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_CAMERA)
        camerawin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_CONTACTS)
        contactswin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_PHONE)
        phonewin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_TODO)
        todowin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_WINCRAFT) {
        if (w->fullscreen)
            wincraft_draw(w->x, w->y, w->w, w->h);
        else
            wincraft_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    }
    else if (w->kind == WIN_DOOM) {
        if (w->fullscreen)
            doom_draw(w->x, w->y, w->w, w->h);
        else
            doom_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    }
    else if (w->kind == WIN_TETRIS) {
        if (w->fullscreen)
            tetris_draw(w->x, w->y, w->w, w->h);
        else
            tetris_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    }
    else if (w->kind == WIN_SOLITAIRE) {
        if (w->fullscreen)
            solitaire_draw(w->x, w->y, w->w, w->h);
        else
            solitaire_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    }
    else if (w->kind == WIN_CALC)
        calcwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_NOTE)
        notewin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_PAINT)
        paint_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_STORE)
        storewin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_TASKMGR)
        taskmgr_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_EVENTLOG)
        eventlog_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_MEDIA)
        mediawin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_PHOTOS) {
        int pfy = w->fullscreen ? 0 : TITLE_H;
        photowin_draw(w->x + 1, w->y + pfy, w->w - 2, w->h - pfy - 1);
    }
    else if (w->kind == WIN_RECORDER)
        recorder_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_PDF)
        pdfwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_WORDPAD)
        wordpad_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_WEATHER)
        weatherwin_draw(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1);
    else if (w->kind == WIN_PROGRAM) {
        int px, py, pw, ph;
        program_content_rect(w, &px, &py, &pw, &ph);
        if (w->frameless)
            gfx_fill(px, py, pw, ph, gfx_rgb(0x20, 0x20, 0x20));
        if (w->fullscreen)
            shell_program_draw_fill(w->slot, px, py, pw, ph);
        else
            shell_program_draw(w->slot, px, py, pw, ph);
    }
    else
        shell_draw(w->x + 14, w->y + TITLE_H + 12, w->w - 28,
                   w->h - TITLE_H - 12);

    gfx_set_clip(qx, qy, qw, qh);
    /* Restore the global radius for panels outside any window. */
    gfx_blur_set_radius(settings_blur_radius_for(NULL));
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
static int sw_preview_logged;

/* A horizontal band of real window thumbnails. Each card carries a scaled
 * capture of the window's pixels and its title; Alt+arrows move the accent
 * frame and Alt release activates that window. */
#define SW_CARD_W 178
#define SW_CARD_H 132
#define SW_TH_W   162
#define SW_TH_H   94
#define SW_GAP    10
#define SW_VIS    4
#define SW_PAD    14
static uint32_t sw_thumb[SW_VIS][SW_TH_W * SW_TH_H];

int desktop_switcher_active(void) { return sw_open; }

static void sw_log_order(void)
{
    serial_write("wm: alttab order");
    for (int i = 0; i < sw_n; i++) {
        serial_write(" '");
        serial_write(wins[sw_ids[i]].title);
        serial_write("'");
    }
    serial_write("\n");
}

static void draw_switcher(int W, int H)
{
    if (!sw_open || sw_n < 2)
        return;

    int rows = sw_n > SW_VIS ? SW_VIS : sw_n;
    int first = sw_sel - 1;
    if (first + rows > sw_n) first = sw_n - rows;
    if (first < 0) first = 0;

    /* Capture first, before the panel overwrites the pixels underneath it. */
    if (!sw_preview_logged) {
        sw_preview_logged = 1;
        serial_write("wm: switcher preview cards=");
        serial_write_dec((uint64_t)rows);
        serial_write(" thumb=");
        serial_write_dec((uint64_t)SW_TH_W);
        serial_write("x");
        serial_write_dec((uint64_t)SW_TH_H);
        serial_write("\n");
    }
    for (int k = 0; k < rows; k++) {
        struct window *w = &wins[sw_ids[first + k]];
        int ok = w->open && !w->min && w->w > 4 && w->h > 4;
        for (int yy = 0; yy < SW_TH_H; yy++) {
            for (int xx = 0; xx < SW_TH_W; xx++) {
                uint32_t p = C_FIELD;
                if (ok) {
                    int sx = w->x + 2 + xx * (w->w - 4) / (SW_TH_W - 1);
                    int sy = w->y + 2 + yy * (w->h - 4) / (SW_TH_H - 1);
                    if (sx >= 0 && sy >= 0 && sx < W && sy < H)
                        p = gfx_read_pixel(sx, sy);
                } else if (xx >= 55 && xx < 107 && yy >= 23 && yy < 75) {
                    p = 0;
                }
                sw_thumb[k][yy * SW_TH_W + xx] = p;
            }
        }
    }

    int band_w = rows * SW_CARD_W + (rows - 1) * SW_GAP;
    int pw = band_w + SW_PAD * 2;
    int ph = 34 + SW_CARD_H + SW_PAD + 4;
    int x = (W - pw) / 2;
    int y = (H - TASKBAR_H - ph) / 2;
    if (y < 8) y = 8;

    gfx_blend_rect(x + 8, y + 10, pw, ph, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, pw, ph, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, pw - 2, ph - 2, WIN_RADIUS - 1, C_BODY);
    gfx_text_ui(x + SW_PAD, y + 10, tr("fenetres"), C_MUTED);

    for (int k = 0; k < rows; k++) {
        struct window *w = &wins[sw_ids[first + k]];
        int cx = x + SW_PAD + k * (SW_CARD_W + SW_GAP);
        int cy = y + 32;
        int sel = (first + k == sw_sel);
        if (sel) {
            gfx_round_rect(cx - 2, cy - 2, SW_CARD_W + 4, SW_CARD_H + 4, 7,
                           C_ACCENT_DEEP);
            gfx_round_rect(cx, cy, SW_CARD_W, SW_CARD_H, 5, C_ACCENT);
        } else {
            gfx_round_rect(cx, cy, SW_CARD_W, SW_CARD_H, 5, C_CHROME_EDGE);
            gfx_round_rect(cx + 1, cy + 1, SW_CARD_W - 2, SW_CARD_H - 2, 4,
                           C_FIELD);
        }
        int tx = cx + 8, ty = cy + 8;
        if (w->open && !w->min) {
            for (int yy = 0; yy < SW_TH_H; yy++)
                for (int xx = 0; xx < SW_TH_W; xx++)
                    gfx_pixel(tx + xx, ty + yy,
                              sw_thumb[k][yy * SW_TH_W + xx]);
            gfx_frame(tx - 1, ty - 1, SW_TH_W + 2, SW_TH_H + 2, C_CHROME_EDGE);
        } else {
            gfx_round_rect(tx, ty, SW_TH_W, SW_TH_H, 3, C_BODY);
            gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 48),
                          48, tx + (SW_TH_W - 48) / 2, ty + (SW_TH_H - 48) / 2);
        }
        if (sel) {
            gfx_fill(cx + 1, cy + SW_TH_H + 16, SW_CARD_W - 2,
                     SW_CARD_H - SW_TH_H - 17, C_ACCENT);
            gfx_text_ui_ellipsis(cx + 8, cy + SW_TH_H + 25, tr(w->title),
                                 SW_CARD_W - 16, C_WHITE);
        } else {
            gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 16),
                          16, cx + 8, cy + SW_TH_H + 23);
            gfx_text_ui_ellipsis(cx + 28, cy + SW_TH_H + 25, tr(w->title),
                                 SW_CARD_W - 36, C_INK);
        }
    }
}

#define TB_BTN 44
#define TB_GAP 2
/* Windows 11 taskbar search box: a pill with the magnifier and the placeholder
 * text, wider than a plain icon button. */
#define TB_SEARCH_W 160

/* v0.1.74: Windows 11 centres its icons. The Start button is part of the same
 * centred group, so opening a window shifts the group by half a button - the
 * behaviour the real bar has - and the hit test asks the same helper for the
 * geometry the drawing used, never a second copy of the arithmetic. */
static const char *tb_prog_for_window(int id)
{
    if (id < 0 || id >= WIN_TOTAL) return "";
    switch (wins[id].kind) {
    case WIN_EXPLORER: case WIN_EXPLORER2: return "explorer";
    case WIN_CALC: return "calc";
    case WIN_NOTE: return "note";
    case WIN_PAINT: return "paint";
    case WIN_TASKMGR: return "tasklist";
    case WIN_STORE: return "store";
    case WIN_SETTINGS: return "settings";
    case WIN_TERM: return "terminal";
    case WIN_EVENTLOG: return "eventlog";
    case WIN_MEDIA: return "media";
    case WIN_PHOTOS: return "imgview";
    case WIN_WORDPAD: return "wordpad";
    case WIN_WEATHER: return "weather";
    case WIN_RECORDER: return "recorder";
    case WIN_CONTROL: return "control";
    case WIN_REGEDIT: return "regedit";
    case WIN_DEVMGR: return "devmgr";
    case WIN_SNIP: return "snip";
    case WIN_CALENDAR: return "calendar";
    case WIN_CLOCK: return "clock";
    case WIN_VIDEO: return "video";
    case WIN_CAMERA: return "camera";
    case WIN_CONTACTS: return "contacts";
    case WIN_PHONE: return "phone";
    case WIN_TODO: return "todo";
    case WIN_PROGRAM: return wins[id].title ? wins[id].title : "";
    default: return "";
    }
}
static int app_pin_fixed_open(const char *prog)
{
    if (!prog || !prog[0]) return 0;
    if (strcmp(prog, "explorer") == 0) return wins[WIN_EXPLORER].open ? 1 : 0;
    int id = desktop_program_winid(prog);
    if (id >= 0 && id < WIN_TOTAL && id != WIN_PROGRAM) return wins[id].open ? 1 : 0;
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open && wins[i].kind == WIN_PROGRAM && wins[i].title &&
            strcmp(wins[i].title, prog) == 0)
            return 1;
    return 0;
}

struct tb_item {
    int id;
    int ids[WIN_TOTAL];
    int n;
};
static int tb_same_group(const struct window *a, const struct window *b)
{
    if (a->kind != b->kind) return 0;
    if (a->kind == WIN_PROGRAM)
        return strcmp(a->title, b->title) == 0;
    const char *ta = a->task ? a->task : a->title;
    const char *tb = b->task ? b->task : b->title;
    return strcmp(ta, tb) == 0;
}
/* Build the fixed taskbar buttons, in drawing order: pinned (closed) first,
 * then open windows grouped by program. Program windows with the same title
 * share one button; its menu lists every member. */
static int tb_collect_groups(struct tb_item *out, int max)
{
    int ng = 0;
    for (int id = 0; id < WIN_TOTAL && ng < max; id++) {
        if (!tb_pinned[id] || wins[id].open) continue;
        out[ng].id = id; out[ng].n = 1; out[ng].ids[0] = id; ng++;
    }
    for (int id = 0; id < WIN_TOTAL && ng < max; id++) {
        struct window *w = &wins[id];
        if (!w->open) continue;
        if (w->desktop != -1 && w->desktop != current_desktop) continue;
        int found = -1;
        for (int g = 0; g < ng; g++) {
            struct window *pw = &wins[out[g].id];
            if (pw->open && tb_same_group(pw, w)) {
                found = g; break;
            }
        }
        if (found >= 0) {
            if (out[found].n < WIN_TOTAL) out[found].ids[out[found].n++] = id;
        } else {
            out[ng].id = id; out[ng].n = 1; out[ng].ids[0] = id; ng++;
        }
    }
    return ng;
}

static void tb_make_win_key(int id, char *out)
{
    int n = 0;
    const char *pre = "win:";
    for (int i = 0; pre[i]; i++) out[n++] = pre[i];
    char t[8]; int tn = 0; int v = id;
    if (v == 0) t[tn++] = '0';
    while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
    while (tn > 0) out[n++] = t[--tn];
    out[n] = '\0';
}

static void tb_make_app_key(const char *prog, char *out)
{
    int n = 0;
    const char *pre = "app:";
    for (int i = 0; pre[i] && n < TB_KEY_MAX - 1; i++) out[n++] = pre[i];
    for (int i = 0; prog[i] && n < TB_KEY_MAX - 1; i++) out[n++] = prog[i];
    out[n] = '\0';
}

static int tb_order_rank(const char *key, int fallback)
{
    for (int i = 0; i < tb_order_n; i++)
        if (strcmp(tb_order[i], key) == 0) return i;
    return 1000 + fallback;
}

/* Every reorderable taskbar button (closed app pins then window groups),
 * sorted by the user order saved in /taskbar.ini. Draw, hit test, right click
 * and drag/drop all read this one list so they cannot disagree. */
static int tb_collect_buttons(struct tb_btn *out, int max)
{
    int n = 0;
    for (int pi = 0; pi < tb_app_pin_n && n < max; pi++) {
        if (app_pin_fixed_open(tb_app_pins[pi])) continue;
        out[n].kind = 0;
        out[n].id = -1;
        out[n].app_idx = pi;
        out[n].n = 1;
        tb_make_app_key(tb_app_pins[pi], out[n].key);
        n++;
    }
    struct tb_item items[WIN_TOTAL];
    int ng = tb_collect_groups(items, WIN_TOTAL);
    for (int g = 0; g < ng && n < max; g++) {
        out[n].kind = 1;
        out[n].id = items[g].id;
        out[n].app_idx = -1;
        out[n].n = items[g].n;
        for (int k = 0; k < items[g].n && k < WIN_TOTAL; k++)
            out[n].ids[k] = items[g].ids[k];
        tb_make_win_key(items[g].id, out[n].key);
        n++;
    }
    for (int i = 1; i < n; i++) {
        int ri = tb_order_rank(out[i].key, i);
        int j = i - 1;
        while (j >= 0 && tb_order_rank(out[j].key, j) > ri) {
            struct tb_btn t = out[j];
            out[j] = out[j + 1];
            out[j + 1] = t;
            j--;
        }
    }
    return n;
}

static int tb_button_index_from_mx(int mx, int W)
{
    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
    int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
    if (nb <= 0) return -1;
    int x0 = taskbar_first_app_x(W);
    int step = TB_BTN + TB_GAP;
    int idx = (mx - x0) / step;
    if (idx < 0) idx = 0;
    if (idx >= nb) idx = nb - 1;
    return idx;
}

static void tb_drag_update(int mx, int W)
{
    int idx = tb_button_index_from_mx(mx, W);
    if (idx != tb_drop_index) {
        tb_drop_index = idx;
        painted_once = 0;
    }
}

static void tb_finish_drag(void)
{
    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
    int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
    int src = tb_drag_index, dst = tb_drop_index;
    if (src < 0 || src >= nb || dst < 0 || dst >= nb || src == dst) {
        serial_write("wm: taskbar reorder cancelled\n");
        return;
    }
    char keys[TB_ORD_MAX + TB_APP_MAX][TB_KEY_MAX];
    for (int i = 0; i < nb; i++) {
        int j = 0;
        while (btns[i].key[j] && j < TB_KEY_MAX - 1) { keys[i][j] = btns[i].key[j]; j++; }
        keys[i][j] = '\0';
    }
    char moved[TB_KEY_MAX];
    int mi = 0;
    while (keys[src][mi] && mi < TB_KEY_MAX - 1) { moved[mi] = keys[src][mi]; mi++; }
    moved[mi] = '\0';
    if (src < dst) {
        for (int i = src; i < dst; i++) {
            int j = 0; while (keys[i + 1][j] && j < TB_KEY_MAX - 1) { keys[i][j] = keys[i + 1][j]; j++; }
            keys[i][j] = '\0';
        }
    } else {
        for (int i = src; i > dst; i--) {
            int j = 0; while (keys[i - 1][j] && j < TB_KEY_MAX - 1) { keys[i][j] = keys[i - 1][j]; j++; }
            keys[i][j] = '\0';
        }
    }
    {
        int j = 0; while (moved[j] && j < TB_KEY_MAX - 1) { keys[dst][j] = moved[j]; j++; }
        keys[dst][j] = '\0';
    }
    char old_order[TB_ORD_MAX][TB_KEY_MAX];
    int old_n = tb_order_n;
    for (int i = 0; i < old_n; i++) {
        int j = 0; while (tb_order[i][j] && j < TB_KEY_MAX - 1) { old_order[i][j] = tb_order[i][j]; j++; }
        old_order[i][j] = '\0';
    }
    tb_order_n = 0;
    for (int i = 0; i < nb && tb_order_n < TB_ORD_MAX; i++) {
        int dup = 0;
        for (int k = 0; k < tb_order_n; k++)
            if (strcmp(tb_order[k], keys[i]) == 0) dup = 1;
        if (dup) continue;
        int j = 0; while (keys[i][j] && j < TB_KEY_MAX - 1) { tb_order[tb_order_n][j] = keys[i][j]; j++; }
        tb_order[tb_order_n][j] = '\0';
        tb_order_n++;
    }
    for (int i = 0; i < old_n && tb_order_n < TB_ORD_MAX; i++) {
        int present = 0;
        for (int k = 0; k < tb_order_n; k++)
            if (strcmp(tb_order[k], old_order[i]) == 0) present = 1;
        if (present) continue;
        int j = 0; while (old_order[i][j] && j < TB_KEY_MAX - 1) { tb_order[tb_order_n][j] = old_order[i][j]; j++; }
        tb_order[tb_order_n][j] = '\0';
        tb_order_n++;
    }
    taskbar_ini_save();
    serial_write("wm: taskbar reorder ");
    serial_write(moved);
    serial_write(" ");
    serial_write_dec((uint64_t)src);
    serial_write("->");
    serial_write_dec((uint64_t)dst);
    serial_write("\n");
    serial_write("wm: taskbar order");
    for (int i = 0; i < tb_order_n; i++) {
        serial_write(" ");
        serial_write(tb_order[i]);
    }
    serial_write("\n");
    klog("wm: taskbar reordered %s", moved);
    painted_once = 0;
}

void desktop_taskbar_set_autohide(int on)
{
    taskbar_autohide = on ? 1 : 0;
    if (!taskbar_autohide) taskbar_hidden = 0;
    painted_once = 0;
    serial_write(taskbar_autohide ? "wm: taskbar autohide on\n" : "wm: taskbar autohide off\n");
    klog(taskbar_autohide ? "wm: taskbar autohide on" : "wm: taskbar autohide off");
}

static int task_group_of(int id, int *ids, int max)
{
    struct tb_item items[WIN_TOTAL];
    int ng = tb_collect_groups(items, WIN_TOTAL);
    for (int g = 0; g < ng; g++) {
        int contains = 0;
        for (int k = 0; k < items[g].n; k++)
            if (items[g].ids[k] == id) contains = 1;
        if (!contains && items[g].id != id) continue;
        int n = items[g].n;
        if (ids != NULL) {
            if (n > max) n = max;
            for (int k = 0; k < n; k++) ids[k] = items[g].ids[k];
        }
        return items[g].n;
    }
    return 0;
}

static int taskbar_open_count(void)
{
    int n = 0;
    for (int i = 0; i < tb_app_pin_n; i++)
        if (!app_pin_fixed_open(tb_app_pins[i]))
            n++;
    struct tb_item items[WIN_TOTAL];
    n += tb_collect_groups(items, WIN_TOTAL);
    return n;
}

static int taskbar_group_x(int W)
{
    int n = taskbar_open_count();
    /* Start, the search pill and Task View, plus every pinned or running
     * window button; the whole group is centred as one block. */
    int group = TB_BTN * (n + 2) + TB_SEARCH_W + TB_GAP * (n + 2);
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

/* Left edge of the first pinned/running window button: Start, search pill and
 * Task View each add their width plus one gap before it. */
static int taskbar_first_app_x(int W)
{
    return taskbar_group_x(W) + TB_BTN + TB_GAP + TB_SEARCH_W + TB_GAP
           + TB_BTN + TB_GAP;
}

/* Overflow of the taskbar buttons: when the centred group would run into the
 * notification area, only the buttons that fit stay visible and a chevron
 * "..." at the end opens the list of hidden windows. */
#define TB_OVERFLOW_W 34
#define TB_OVF_W      280
#define TB_OVF_ROW    28
static int tb_overflow_open = 0;
static int tb_overflow_n = 0;
static int tb_overflow_ent[TB_ORD_MAX + TB_APP_MAX];
static int tb_buttons_overflow_layout(int W, int nb, int *visible, int *chev_x)
{
    *visible = nb;
    if (chev_x) *chev_x = 0;
    if (nb <= 0) return 0;
    int x0 = taskbar_first_app_x(W);
    int limit = tray_chevron_x(W) - 6;
    int avail = limit - x0;
    if (avail < 0) avail = 0;
    int step = TB_BTN + TB_GAP;
    int cap = avail / step;
    if (nb <= cap) return 0;
    int vis = (avail - (TB_OVERFLOW_W + TB_GAP)) / step;
    if (vis < 0) vis = 0;
    if (vis >= nb) vis = nb - 1;
    *visible = vis;
    if (chev_x) *chev_x = x0 + vis * step;
    return nb - vis;
}
static int tb_overflow_rebuild(int W)
{
    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
    int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
    int vis = nb, chev = 0;
    tb_buttons_overflow_layout(W, nb, &vis, &chev);
    int n = 0;
    int cap = TB_ORD_MAX + TB_APP_MAX;
    for (int i = vis; i < nb && n < cap; i++) {
        if (btns[i].kind == 0) {
            tb_overflow_ent[n++] = WIN_TOTAL + btns[i].app_idx;
        } else {
            for (int k = 0; k < btns[i].n && n < cap; k++) {
                int id = btns[i].ids[k];
                if (id >= 0 && id < WIN_TOTAL && wins[id].open)
                    tb_overflow_ent[n++] = id;
            }
        }
    }
    tb_overflow_n = n;
    if (n == 0) tb_overflow_open = 0;
    static int reported = -1;
    if (n != reported) {
        reported = n;
        serial_write("wm: taskbar overflow ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
    }
    return n;
}
static void tb_overflow_rect(int W, int H, int *x, int *y, int *w, int *h)
{
    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
    int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
    int vis = nb, chev = 0;
    tb_buttons_overflow_layout(W, nb, &vis, &chev);
    int rows = tb_overflow_n > 0 ? tb_overflow_n : 1;
    *w = TB_OVF_W;
    *h = 30 + rows * TB_OVF_ROW + 8;
    int px = chev + TB_OVERFLOW_W / 2 - TB_OVF_W / 2;
    if (px < 4) px = 4;
    if (px + *w > W - 4) px = W - 4 - *w;
    int py = H - TASKBAR_H - 8 - *h;
    if (py < 4) py = 4;
    *x = px; *y = py;
}

/* --- stopwatch (daily-life app) ----------------------------------------
 * The clock flyout carries a stopwatch. The analog taskbar clock it used to
 * sit beside was replaced by the Windows 11 text clock in v0.1.478. */
static int chrono_running;
static uint64_t chrono_accum;
static uint64_t chrono_t0;
static uint64_t chrono_last_paint;

static uint64_t chrono_ticks_now(void)
{
    return chrono_accum + (chrono_running ? timer_ticks() - chrono_t0 : 0);
}

static void chrono_toggle(void)
{
    if (chrono_running) {
        chrono_accum += timer_ticks() - chrono_t0;
        chrono_running = 0;
        serial_write("clock: chrono stop ");
        serial_write_dec(chrono_accum);
        serial_write(" cs\n");
    } else {
        chrono_t0 = timer_ticks();
        chrono_last_paint = chrono_t0;
        chrono_running = 1;
        serial_write("clock: chrono start\n");
    }
}

static int cal_open;
static int cal_month_off;
static int clock_wants_frame(void)
{
    /* The animated wallpaper already repaints the desktop several times a
     * second, which advances the analog tray clock's second hand. Only the
     * calendar flyout's chronograph asks for extra frames of its own. */
    return cal_open && chrono_running;
}

static void chrono_reset(void)
{
    chrono_accum = 0;
    if (chrono_running) chrono_t0 = timer_ticks();
    serial_write("clock: chrono reset\n");
}

static void draw_chrono(int x, int y, int w)
{
    gfx_text_ui_bold(x, y, tr("clock_chrono"), C_INK);
    uint64_t t = chrono_ticks_now();
    unsigned cs = (unsigned)(t % 100);
    unsigned sec = (unsigned)((t / 100) % 60);
    unsigned min = (unsigned)((t / 6000) % 100);
    char tm[12];
    tm[0] = (char)('0' + min / 10); tm[1] = (char)('0' + min % 10); tm[2] = ':';
    tm[3] = (char)('0' + sec / 10); tm[4] = (char)('0' + sec % 10); tm[5] = '.';
    tm[6] = (char)('0' + cs / 10); tm[7] = (char)('0' + cs % 10); tm[8] = '\0';
    gfx_text_ui_big(x, y + 18, tm, C_INK);
    gfx_text_ui(x + w - gfx_text_ui_width(chrono_running ? tr("clock_stop") : tr("clock_start")),
                y + 4, chrono_running ? tr("clock_stop") : tr("clock_start"), C_MUTED);
    int by = y + 54;
    gfx_round_rect(x, by, 104, 26, 5, chrono_running ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_ACCENT_DEEP);
    gfx_text_ui(x + (104 - gfx_text_ui_width(chrono_running ? tr("clock_stop") : tr("clock_start"))) / 2,
                by + 5, chrono_running ? tr("clock_stop") : tr("clock_start"), C_WHITE);
    gfx_round_rect(x + 112, by, 82, 26, 5, gfx_rgb(0xEA, 0xEA, 0xEA));
    gfx_frame(x + 112, by, 82, 26, gfx_rgb(0x80, 0x80, 0x80));
    gfx_text_ui(x + 112 + (82 - gfx_text_ui_width(tr("clock_reset"))) / 2,
                by + 5, tr("clock_reset"), C_INK);
}

static void draw_taskview(int W, int H)
{
    if (!tv_open) return;

    /* Dark overlay */
    gfx_blend_rect(0, 0, W, H, C_BLACK, 128);

    /* Title */
    gfx_text_ui_big(W / 2 - gfx_text_ui_width("Vue des taches") / 2, 20, "Vue des taches", C_WHITE);

    /* Desktop switcher at top. */
    int dthumb_w = 120, dthumb_h = 70, dgap = 12;
    int dtotal = desktop_count + 1; /* +1 for "new desktop" */
    int dstart_x = (W - (dtotal * (dthumb_w + dgap) - dgap)) / 2;
    if (dstart_x < 10) dstart_x = 10;
    int dy = 60;
    for (int d = 0; d < desktop_count; d++) {
        int dx = dstart_x + d * (dthumb_w + dgap);
        int hot = mouse_x() >= dx && mouse_x() < dx + dthumb_w &&
                  mouse_y() >= dy && mouse_y() < dy + dthumb_h;
        gfx_round_rect(dx, dy, dthumb_w, dthumb_h, 6,
                       d == current_desktop ? C_ACCENT : (hot ? C_HOVER : C_CHROME_EDGE));
        gfx_round_rect(dx + 1, dy + 1, dthumb_w - 2, dthumb_h - 2, 5, C_BODY);
        char lbl[12]; lbl[0] = 'B'; lbl[1] = 'u'; lbl[2] = 'r'; lbl[3] = 'e'; lbl[4] = 'a'; lbl[5] = 'u'; lbl[6] = ' ';
        lbl[7] = (char)('1' + d); lbl[8] = '\0';
        gfx_text_ui(dx + 8, dy + dthumb_h - 16, lbl, C_INK);
        if (desktop_count > 1) {
            int xb = dx + dthumb_w - 22, yb = dy + 4;
            int xh = mouse_x() >= xb && mouse_x() < xb + 18 &&
                     mouse_y() >= yb && mouse_y() < yb + 18;
            gfx_round_rect(xb, yb, 18, 18, 4, xh ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_TASKBAR);
            if (!xh) gfx_frame(xb, yb, 18, 18, C_CHROME_EDGE);
            gfx_text_ui(xb + 6, yb + 2, "x", xh ? C_WHITE : C_INK);
        }
    }
    /* New desktop button */
    {
        int dx = dstart_x + desktop_count * (dthumb_w + dgap);
        int hot = mouse_x() >= dx && mouse_x() < dx + dthumb_w &&
                  mouse_y() >= dy && mouse_y() < dy + dthumb_h;
        gfx_round_rect(dx, dy, dthumb_w, dthumb_h, 6, hot ? C_HOVER : C_CHROME_EDGE);
        gfx_round_rect(dx + 1, dy + 1, dthumb_w - 2, dthumb_h - 2, 5, C_BODY);
        gfx_text_ui(dx + (dthumb_w - gfx_text_ui_width("+ Nouveau")) / 2,
                    dy + dthumb_h / 2 - 4, "+ Nouveau", C_INK);
    }

    /* Window thumbnails */
    int n = 0;
    int ids[WIN_TOTAL];
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open && !wins[i].min &&
            (wins[i].desktop == -1 || wins[i].desktop == current_desktop))
            ids[n++] = i;

    if (n == 0) {
        gfx_text_ui(W / 2 - 80, H / 2 + 40, "Aucune fenetre ouverte", C_WHITE);
        return;
    }

    int cols = n > 3 ? 3 : n;
    int thumb_w = (W - 80) / cols;
    int thumb_h = thumb_w * 3 / 4;
    if (thumb_h > 240) thumb_h = 240;
    int gap = 20;
    int total_w = cols * (thumb_w + gap) - gap;
    int start_x = (W - total_w) / 2;
    int start_y = 150;

    for (int i = 0; i < n; i++) {
        int col = i % cols;
        int row = i / cols;
        int tx = start_x + col * (thumb_w + gap);
        int ty = start_y + row * (thumb_h + 40);

        struct window *w = &wins[ids[i]];
        int hot = mouse_x() >= tx && mouse_x() < tx + thumb_w &&
                  mouse_y() >= ty && mouse_y() < ty + thumb_h;

        /* Shadow */
        gfx_blend_rect(tx + 4, ty + 6, thumb_w, thumb_h, C_BLACK, 64);
        /* Window body */
        gfx_round_rect(tx, ty, thumb_w, thumb_h, 8, hot ? C_ACCENT : C_CHROME_EDGE);
        gfx_round_rect(tx + 1, ty + 1, thumb_w - 2, thumb_h - 2, 7, C_BODY);
        /* Title bar */
        gfx_round_rect(tx + 1, ty + 1, thumb_w - 2, 24, 7, C_TASKBAR);
        gfx_text_ui_ellipsis(tx + 8, ty + 6, tr(w->title), thumb_w - 16, C_INK);
        /* Icon */
        gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 16),
                      16, tx + 4, ty + 4);
        /* A small preview of the window body inside the thumbnail card. */
        gfx_round_rect(tx + 8, ty + 30, thumb_w - 16, thumb_h - 38, 4, C_WHITE);
        gfx_frame(tx + 8, ty + 30, thumb_w - 16, thumb_h - 38, C_CHROME_EDGE);
        int pw0 = thumb_w > 80 ? 48 : 24;
        gfx_round_rect(tx + 16, ty + 38, pw0, 8, 2, C_HOVER);
        gfx_round_rect(tx + 16, ty + 52, thumb_w - 48, 6, 2, C_HOVER);
        gfx_round_rect(tx + 16, ty + 64, thumb_w - 80, 6, 2, C_HOVER);
        /* Bouton de deplacement vers l'autre bureau virtuel. */
        if (desktop_count > 1) {
            int target = (current_desktop + 1) % desktop_count;
            int bw = 150, bh = 22;
            int bx = tx + thumb_w - bw - 8, by = ty + thumb_h - bh - 6;
            int bhot = mouse_x() >= bx && mouse_x() < bx + bw &&
                       mouse_y() >= by && mouse_y() < by + bh;
            gfx_round_rect(bx, by, bw, bh, 4, bhot ? C_ACCENT : C_TASKBAR);
            if (!bhot) gfx_frame(bx, by, bw, bh, C_CHROME_EDGE);
            char lbl[40]; int lb = 0;
            const char *pre = tr("Deplacer vers bureau ");
            while (pre[lb] && lb < 34) { lbl[lb] = pre[lb]; lb++; }
            lbl[lb++] = (char)('1' + target);
            lbl[lb] = '\0';
            gfx_text_ui_ellipsis(bx + 6, by + 4, lbl, bw - 12, bhot ? C_WHITE : C_INK);
        }
    }
}

static int tray_app_ids(int *ids, int cap)
{
    int n = 0;
    for (int i = 0; i < WIN_TOTAL && n < cap; i++) {
        if (i == WIN_STATUS || !wins[i].open)
            continue;
        ids[n++] = i;
    }
    return n;
}

/* --- simple per-application volume mixer (lot 37) --------------------- */
#define MIXER_W 320
#define MIXER_ROW 40
static void mixer_ensure(void)
{
    if (mixer_ready) return;
    for (int i = 0; i < WIN_TOTAL; i++) { mixer_vol[i] = 100; mixer_mute[i] = 0; }
    mixer_ready = 1;
}

static void mixer_rect(int W, int H, int *x, int *y, int *h)
{
    int ids[8];
    int n = tray_app_ids(ids, 8);
    int hh = 42 + (n > 0 ? n : 1) * MIXER_ROW + 8;
    *x = W - MIXER_W - 12;
    if (*x < 4) *x = 4;
    *y = H - TASKBAR_H - hh - 8;
    if (*y < 4) *y = 4;
    if (h) *h = hh;
}

static void draw_mixer(int W, int H)
{
    mixer_ensure();
    int x, y, mh;
    mixer_rect(W, H, &x, &y, &mh);
    int mx = mouse_x(), my = mouse_y();
    int ids[8];
    int n = tray_app_ids(ids, 8);
    gfx_blend_rect(x + 4, y + 4, MIXER_W, mh, C_BLACK, 80);
    gfx_round_rect(x, y, MIXER_W, mh, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, MIXER_W - 2, mh - 2, 7, C_WHITE);
    gfx_blend_rect(x + 1, y + 1, MIXER_W - 2, mh - 2, gfx_rgb(0xFB, 0xFC, 0xFE), 230);
    gfx_text_ui_bold(x + 14, y + 12, tr("Mélangeur de volume"), C_INK);
    gfx_text_ui(x + MIXER_W - 14 - gfx_text_ui_width(tr("Par application")), y + 12,
                tr("Par application"), C_MUTED);
    if (n == 0) {
        gfx_text_ui(x + 14, y + 48, tr("Aucune application ouverte"), C_MUTED);
        return;
    }
    for (int k = 0; k < n; k++) {
        int id = ids[k];
        const char *title = wins[id].title ? wins[id].title : "Application";
        int ry = y + 40 + k * MIXER_ROW;
        gfx_text_ui_ellipsis(x + 14, ry, tr(title), MIXER_W - 80, C_INK);
        int mbx = x + MIXER_W - 52, mby = ry - 3;
        int mhot = mx >= mbx && mx < mbx + 28 && my >= mby && my < mby + 22;
        if (mhot) gfx_round_rect(mbx, mby, 28, 22, 4, C_HOVER);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_TRAY_VOLUME, 16), 16, mbx + 6, mby + 3,
                           mixer_mute[id] ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_INK);
        if (mixer_mute[id]) {
            for (int i = 2; i < 13; i++) gfx_fill(mbx + i + 2, mby + 18 - i, 2, 2, gfx_rgb(0xC4, 0x2B, 0x1C));
        }
        int sx = x + 14, sw = MIXER_W - 76, sy = ry + 24;
        int v = mixer_mute[id] ? 0 : mixer_vol[id];
        gfx_round_rect(sx, sy, sw, 5, 2, gfx_rgb(0xD6, 0xD6, 0xD6));
        gfx_round_rect(sx, sy, sw * v / 100, 5, 2, mixer_mute[id] ? C_MUTED : C_ACCENT);
        int kx = sx + sw * v / 100 - 6;
        if (kx < sx - 6) kx = sx - 6;
        gfx_round_rect(kx, sy - 5, 12, 14, 6, C_ACCENT_DEEP);
        gfx_round_rect(kx + 2, sy - 3, 8, 10, 4, C_WHITE);
    }
}

static void mixer_click(int mx, int my, int W, int H)
{
    mixer_ensure();
    int x, y, mh;
    mixer_rect(W, H, &x, &y, &mh);
    if (mx < x || mx >= x + MIXER_W || my < y || my >= y + mh) {
        mixer_open = 0;
        painted_once = 0;
        klog("wm: volume mixer closed");
        return;
    }
    int ids[8];
    int n = tray_app_ids(ids, 8);
    for (int k = 0; k < n; k++) {
        int id = ids[k];
        int ry = y + 40 + k * MIXER_ROW;
        const char *title = wins[id].title ? wins[id].title : "Application";
        int mbx = x + MIXER_W - 52, mby = ry - 3;
        if (mx >= mbx && mx < mbx + 28 && my >= mby && my < mby + 22) {
            mixer_mute[id] = !mixer_mute[id];
            serial_write("wm: mixer app ");
            serial_write(title);
            serial_write(mixer_mute[id] ? " mute on\n" : " mute off\n");
            klog("wm: mixer app %s mute=%d", title, mixer_mute[id]);
            painted_once = 0;
            return;
        }
        int sx = x + 14, sw = MIXER_W - 76, sy = ry + 24;
        if (mx >= sx && mx < sx + sw && my >= sy - 8 && my < sy + 14) {
            int v = (mx - sx) * 100 / sw;
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            mixer_vol[id] = v;
            if (v > 0) mixer_mute[id] = 0;
            serial_write("wm: mixer app ");
            serial_write(title);
            serial_write(" volume ");
            serial_write_dec((uint64_t)v);
            serial_write("\n");
            klog("wm: mixer app %s volume=%d", title, v);
            painted_once = 0;
            return;
        }
    }
}

/* --- notification area geometry (v0.1.478) -----------------------------
 * The right side of the taskbar follows the Windows 11 order and rhythm:
 * chevron of hidden icons, network, volume, battery (only when one is
 * present), language indicator, clock/date on two right-aligned lines, the
 * notification bell and the thin Show desktop strip at the far right edge.
 * Every slot is a fixed box on the bar, so drawing and hit-testing read the
 * same numbers and a clickable target can never drift away from its glyph. */
#define TRAY_SLOT    32
#define TRAY_BELL_W  34
#define TRAY_CLOCK_W 88
#define TRAY_LANG_W  40
#define TRAY_ICON    16

/* The clock sits at the far right before the Show desktop strip; the
 * notification bell is immediately to its left (lot 0.1.957, "icones de
 * notification a gauche"). The total width is unchanged. */
static int tray_clock_x(int W) { return W - SHOWDESK_W - TRAY_CLOCK_W; }
static int tray_bell_x(int W)  { return tray_clock_x(W) - TRAY_BELL_W; }
static int tray_lang_x(int W)  { return tray_bell_x(W) - TRAY_LANG_W; }
/* No ACPI battery driver exists in this kernel, so the machine reports no
 * battery and Windows 11 shows no battery icon on it. The slot is reserved
 * in the arithmetic above the instant a battery becomes present. */
static int tray_battery_present(void) { return 0; }
static int tray_battery_x(int W) {
    int x = tray_lang_x(W) - TRAY_SLOT;
    return tray_battery_present() ? x : 0;
}
static int tray_volume_x(int W) {
    int x = tray_lang_x(W);
    if (tray_battery_present()) x -= TRAY_SLOT;
    return x - TRAY_SLOT;
}
static int tray_network_x(int W) { return tray_volume_x(W) - TRAY_SLOT; }
static int tray_chevron_x(int W) { return tray_network_x(W) - TRAY_SLOT; }

/* The hidden-icons flyout: a 4-column grid of 36 px cells above the chevron.
 * First cell is the Recycle Bin (whose icon mirrors the bin's real state),
 * then one cell per open window, the same entries the old taskbar row
 * carried inline. */
#define HIDDEN_COLS 4
#define HIDDEN_CELL 36
#define HIDDEN_STEP 40
#define HIDDEN_PAD  10
static void tray_hidden_rect(int W, int H, int n, int *x, int *y, int *w, int *h)
{
    int rows = (n + HIDDEN_COLS - 1) / HIDDEN_COLS;
    if (rows < 1) rows = 1;
    *w = HIDDEN_COLS * HIDDEN_CELL + (HIDDEN_COLS - 1) * (HIDDEN_STEP - HIDDEN_CELL) + 2 * HIDDEN_PAD;
    *h = rows * HIDDEN_CELL + (rows - 1) * (HIDDEN_STEP - HIDDEN_CELL) + 2 * HIDDEN_PAD;
    *x = tray_chevron_x(W) + TRAY_SLOT / 2 - *w / 2;
    if (*x < 8) *x = 8;
    *y = H - TASKBAR_H - *h - 8;
    if (*y < 4) *y = 4;
}

static void draw_tray_hidden(int W, int H)
{
    int ids[12];
    int tn = tray_app_ids(ids, 12);
    int n = 1 + tn;
    int x, y, w, h;
    tray_hidden_rect(W, H, n, &x, &y, &w, &h);
    int mx = mouse_x(), my = mouse_y();

    gfx_blur_rect(x, y, w, h);
    gfx_blend_rect(x + 3, y + 4, w, h, C_BLACK, 52);
    gfx_round_rect(x, y, w, h, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 7, C_BODY);
    for (int i = 0; i < n; i++) {
        int col = i % HIDDEN_COLS, row = i / HIDDEN_COLS;
        int cx = x + HIDDEN_PAD + col * HIDDEN_STEP;
        int cy = y + HIDDEN_PAD + row * HIDDEN_STEP;
        if (mx >= cx && mx < cx + HIDDEN_CELL && my >= cy && my < cy + HIDDEN_CELL)
            gfx_round_rect(cx, cy, HIDDEN_CELL, HIDDEN_CELL, 5, C_HOVER);
        const uint32_t *px;
        if (i == 0) {
            px = wc_icon_pixels(desktop_trash_icon_count() > 0 ? WC_ICON_TRASH_FULL
                                                               : WC_ICON_TRASH, 24);
        } else {
            struct window *tw = &wins[ids[i - 1]];
            px = wc_icon_pixels(window_icon_for(tw->title, tw->kind), 24);
        }
        gfx_blit_argb(px, 24, cx + (HIDDEN_CELL - 24) / 2, cy + (HIDDEN_CELL - 24) / 2);
    }
}

/* Simple Widgets board (0.1.609): real RTC time/date, configured weather city
 * and an empty agenda. Acrylic card in the same language as the taskbar. */
/* Panneau Widgets rendu depuis /System/ui/widgets.html + /etc/theme.css par
 * le moteur C++ HtmlDoc (lot 7). */
/* Weather for the Widgets board: a real HTTPS request to Open-Meteo
 * (geocoding then forecast, or the URL written in weather.url for tests),
 * with the last Météo cache as an honest offline fallback. */
#define WG_WX_DEST "net/widgets-weather.json"
#define WG_WX_GEO_DEST "net/widgets-geo.json"
static int wg_wx_state;        /* 0 idle, 1 geo fetch, 2 forecast fetch, 3 ready, 4 offline */
static int wg_wx_net_ok;
static uint64_t wg_wx_t0;
static char wg_wx_city[48], wg_wx_temp[16];
static int wg_wx_code = -1;
static char wg_wx_url[384], wg_wx_geo[256];
static void widgets_weather_start(void);
static void wg_copy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static int wg_read_file(const char *path, char *buf, int cap)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0;
    for (;;) {
        if (n >= cap - 1) break;
        int64_t r = vfs_read((int)fd, buf + n, (uint64_t)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    buf[n] = '\0';
    return n;
}
static int wg_append(char *dst, int pos, int cap, const char *src)
{
    while (src && *src && pos < cap - 1) dst[pos++] = *src++;
    dst[pos] = '\0';
    return pos;
}
static void wg_build_geo_url(const char *city)
{
    int n = wg_append(wg_wx_geo, 0, (int)sizeof wg_wx_geo,
                      "https://geocoding-api.open-meteo.com/v1/search?name=");
    for (int i = 0; city[i] && n < (int)sizeof wg_wx_geo - 16; i++) {
        unsigned char c = (unsigned char)city[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            wg_wx_geo[n++] = (char)c;
        } else if (c == ' ') {
            wg_wx_geo[n++] = '%'; wg_wx_geo[n++] = '2'; wg_wx_geo[n++] = '0';
        } else {
            static const char hex[] = "0123456789ABCDEF";
            wg_wx_geo[n++] = '%'; wg_wx_geo[n++] = hex[(c >> 4) & 15];
            wg_wx_geo[n++] = hex[c & 15];
        }
    }
    wg_wx_geo[n] = '\0';
}
static const char *wg_find(const char *hay, const char *needle, const char *end)
{
    int nl = (int)strlen(needle);
    for (const char *p = hay; p < end && *p; p++) {
        if (p + nl > end) break;
        int k = 0; while (k < nl && p[k] == needle[k]) k++;
        if (k == nl) return p;
    }
    return 0;
}
static int wg_token(const char *obj, const char *end, const char *key,
                    char *out, int cap)
{
    char pat[64]; int n = 0;
    while (key[n] && n < 50) { pat[n] = key[n]; n++; }
    pat[n++] = '"'; pat[n++] = ':'; pat[n] = '\0';
    const char *p = wg_find(obj, pat, end);
    if (!p) return 0;
    p += n;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    int o = 0;
    if (*p == '"') {
        p++;
        while (p < end && *p != '"' && o < cap - 1) out[o++] = *p++;
    } else {
        while (p < end && *p != ',' && *p != '}' && *p != ']' &&
               *p != ' ' && *p != '\n' && *p != '\r' && o < cap - 1) out[o++] = *p++;
    }
    out[o] = '\0';
    return o > 0;
}
static void widgets_weather_offline(const char *why)
{
    wg_wx_state = 4;
    serial_write("wm: widgets weather offline ");
    serial_write(why);
    serial_write("\n");
}
static void widgets_weather_start(void)
{
    if (wg_wx_state == 1 || wg_wx_state == 2) return;
    if (!net_resolved()) { widgets_weather_offline("net"); return; }
    if (net_fetch_busy()) { widgets_weather_offline("busy"); return; }
    char tmp[256];
    int n = wg_read_file("weather.url", tmp, (int)sizeof tmp);
    if (n > 0) {
        int a = 0, b = n;
        while (a < b && (tmp[a] == ' ' || tmp[a] == '\t' || tmp[a] == '\r' || tmp[a] == '\n')) a++;
        while (b > a && (tmp[b - 1] == ' ' || tmp[b - 1] == '\t' || tmp[b - 1] == '\r' || tmp[b - 1] == '\n')) b--;
        int k = 0;
        while (a < b && k < (int)sizeof wg_wx_url - 1) wg_wx_url[k++] = tmp[a++];
        wg_wx_url[k] = '\0';
        if (k > 0) {
            if (!net_start_https(wg_wx_url, WG_WX_DEST)) { widgets_weather_offline("busy"); return; }
            wg_wx_state = 2;
            wg_wx_t0 = timer_ticks();
            serial_write("wm: widgets weather fetch ");
            serial_write(wg_wx_url);
            serial_write(" source=net\n");
            return;
        }
    }
    const char *city = settings_weather_city();
    if (!city || !city[0]) city = "Lille";
    wg_copy(wg_wx_city, (int)sizeof wg_wx_city, city);
    wg_build_geo_url(city);
    if (!net_start_https(wg_wx_geo, WG_WX_GEO_DEST)) { widgets_weather_offline("busy"); return; }
    wg_wx_state = 1;
    wg_wx_t0 = timer_ticks();
    serial_write("wm: widgets weather fetch ");
    serial_write(wg_wx_geo);
    serial_write(" source=net\n");
}
/* Drive the Widgets weather request from the idle loop. Returns 1 when the
 * displayed reading changed (a repaint is due). */
static int widgets_weather_tick(void)
{
    if (wg_wx_state != 1 && wg_wx_state != 2) return 0;
    int t = (int)timer_ticks();
    if (net_fetch_busy()) {
        if (t - (int)wg_wx_t0 > 4500) {
            widgets_weather_offline("timeout");
            return 1;
        }
        return 0;
    }
    if (wg_wx_state == 1) {
        static char body[4096];
        int n = wg_read_file(WG_WX_GEO_DEST, body, (int)sizeof body);
        const char *end = body + (n > 0 ? n : 0);
        const char *res = n > 0 ? wg_find(body, "\"results\":[", end) : 0;
        char name[40], lat[24], lon[24];
        if (!res || !wg_token(res, end, "name", name, sizeof name) ||
            !wg_token(res, end, "latitude", lat, sizeof lat) ||
            !wg_token(res, end, "longitude", lon, sizeof lon)) {
            widgets_weather_offline("data");
            return 1;
        }
        wg_copy(wg_wx_city, (int)sizeof wg_wx_city, name);
        int u = wg_append(wg_wx_url, 0, (int)sizeof wg_wx_url,
                          "https://api.open-meteo.com/v1/forecast?latitude=");
        u = wg_append(wg_wx_url, u, (int)sizeof wg_wx_url, lat);
        u = wg_append(wg_wx_url, u, (int)sizeof wg_wx_url, "&longitude=");
        u = wg_append(wg_wx_url, u, (int)sizeof wg_wx_url, lon);
        wg_append(wg_wx_url, u, (int)sizeof wg_wx_url,
                  "&current=temperature_2m,relative_humidity_2m,wind_speed_10m,weather_code"
                  "&timezone=auto&forecast_days=1");
        if (!net_start_https(wg_wx_url, WG_WX_DEST)) {
            widgets_weather_offline("busy");
            return 1;
        }
        wg_wx_state = 2;
        wg_wx_t0 = timer_ticks();
        serial_write("wm: widgets weather fetch ");
        serial_write(wg_wx_url);
        serial_write(" source=net\n");
        return 0;
    }
    {
        struct wc_net_status nst;
        net_status_info(&nst);
        if (!nst.done || !nst.ok) {
            widgets_weather_offline(nst.done ? "unreach" : "net");
            return 1;
        }
    }
    static char body[8192];
    int n = wg_read_file(WG_WX_DEST, body, (int)sizeof body);
    const char *end = body + (n > 0 ? n : 0);
    const char *cur = n > 0 ? wg_find(body, "\"current\":{", end) : 0;
    char temp[16], codebuf[8];
    if (!cur || !wg_token(cur, end, "temperature_2m", temp, sizeof temp)) {
        widgets_weather_offline("data");
        return 1;
    }
    if (!wg_token(cur, end, "weather_code", codebuf, sizeof codebuf)) codebuf[0] = '\0';
    int code = 0;
    for (const char *q = codebuf; *q; q++)
        if (*q >= '0' && *q <= '9') code = code * 10 + (*q - '0');
    wg_copy(wg_wx_temp, (int)sizeof wg_wx_temp, temp);
    wg_wx_code = code;
    wg_wx_net_ok = 1;
    wg_wx_state = 3;
    if (wg_wx_city[0] == '\0') wg_copy(wg_wx_city, (int)sizeof wg_wx_city, settings_weather_city());
    serial_write("wm: widgets weather net ");
    serial_write(wg_wx_city);
    serial_write(" ");
    serial_write(wg_wx_temp);
    serial_write(" C code=");
    serial_write_dec((uint64_t)wg_wx_code);
    serial_write("\n");
    return 1;
}

static void widgets_weather_line(char *out, int cap)
{
    char b[768], city[48], temp[16];
    int code = -1;
    city[0] = temp[0] = '\0';
    if (wg_wx_net_ok && wg_wx_temp[0]) {
        wg_copy(city, (int)sizeof city, wg_wx_city[0] ? wg_wx_city : settings_weather_city());
        wg_copy(temp, (int)sizeof temp, wg_wx_temp);
        code = wg_wx_code;
    } else {
    int n = state_load("/weather-cache.ini", b, (int)sizeof b - 1);
    if (n > 0) {
        b[n] = '\0';
        int p = 0;
        while (p < n) {
            int e = p; while (e < n && b[e] != '\n') e++;
            int len = e - p;
            if (len > 5 && b[p] == 'c' && b[p+1] == 'i' && b[p+2] == 't' && b[p+3] == 'y' && b[p+4] == '=') {
                int k = 0; while (p + 5 + k < e && k < (int)sizeof city - 1) { city[k] = b[p + 5 + k]; k++; }
                city[k] = '\0';
            } else if (len > 5 && b[p] == 't' && b[p+1] == 'e' && b[p+2] == 'm' && b[p+3] == 'p' && b[p+4] == '=') {
                int k = 0; while (p + 5 + k < e && k < (int)sizeof temp - 1) { temp[k] = b[p + 5 + k]; k++; }
                temp[k] = '\0';
            } else if (len > 5 && b[p] == 'c' && b[p+1] == 'o' && b[p+2] == 'd' && b[p+3] == 'e' && b[p+4] == '=') {
                int v = 0, k = p + 5; while (k < e && b[k] >= '0' && b[k] <= '9') { v = v * 10 + (b[k] - '0'); k++; }
                code = v;
            }
            p = e; if (p < n && b[p] == '\n') p++;
        }
    }
    if (city[0] == '\0') {
        const char *cfg = settings_weather_city();
        int k = 0; while (cfg && cfg[k] && k < (int)sizeof city - 1) { city[k] = cfg[k]; k++; }
        city[k] = '\0';
    }
    }
    int o = 0;
    for (int k = 0; city[k] && o < cap - 1; k++) out[o++] = city[k];
    if (temp[0]) {
        out[o++] = ' ';
        for (int k = 0; temp[k] && o < cap - 1; k++) out[o++] = temp[k];
        out[o++] = ' ';
        out[o++] = 'C';
        out[o++] = ' ';
        out[o++] = '-';
        out[o++] = ' ';
        const char *cond = tr("weather_unknown");
        if (code == 0) cond = tr("weather_clear");
        else if (code == 1 || code == 2) cond = tr("weather_partly");
        else if (code == 3) cond = tr("weather_overcast");
        else if (code == 45 || code == 48) cond = tr("weather_fog");
        else if (code >= 51 && code <= 57) cond = tr("weather_drizzle");
        else if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) cond = tr("weather_rain");
        else if ((code >= 71 && code <= 77) || code == 85 || code == 86) cond = tr("weather_snow");
        else if (code >= 95) cond = tr("weather_thunder");
        for (int k = 0; cond[k] && o < cap - 1; k++) out[o++] = cond[k];
    } else {
        const char *st = " - hors ligne";
        for (int k = 0; st[k] && o < cap - 1; k++) out[o++] = st[k];
    }
    out[o] = '\0';
}

/* Agenda summary for the Widgets board: the real events of today stored by the
 * Calendrier app in /Calendar/events.txt (HH:MM Titre, at most two). */
static void widgets_agenda_line(char *out, int cap)
{
    int dd = 1, mo = 1, yy = 2026;
    rtc_today(&dd, &mo, &yy);
    char today[11];
    today[0] = (char)('0' + (yy / 1000) % 10);
    today[1] = (char)('0' + (yy / 100) % 10);
    today[2] = (char)('0' + (yy / 10) % 10);
    today[3] = (char)('0' + yy % 10);
    today[4] = '-';
    today[5] = (char)('0' + (mo / 10) % 10);
    today[6] = (char)('0' + mo % 10);
    today[7] = '-';
    today[8] = (char)('0' + (dd / 10) % 10);
    today[9] = (char)('0' + dd % 10);
    today[10] = '\0';
    char b[4096];
    int n = state_load("/Calendar/events.txt", b, (int)sizeof b - 1);
    int o = 0, shown = 0;
    if (n > 0) {
        b[n] = '\0';
        int p = 0;
        while (p < n && shown < 2) {
            int e = p; while (e < n && b[e] != '\n') e++;
            if (e - p >= 10) {
                int same = 1;
                for (int k = 0; k < 10; k++)
                    if (b[p + k] != today[k]) same = 0;
                if (same && b[p + 10] == '|') {
                    int t0 = p + 11;
                    int t1 = t0; while (t1 < e && b[t1] != '|') t1++;
                    int n1 = t1 < e ? t1 + 1 : e;
                    if (shown && o < cap - 3) { out[o++] = ','; out[o++] = ' '; }
                    for (int k = t0; k < e && o < cap - 2; k++)
                        out[o++] = (k == n1 - 1 && t1 < e) ? ' ' : b[k];
                    shown++;
                }
            }
            p = e; if (p < n && b[p] == '\n') p++;
        }
    }
    if (!shown) {
        const char *none = tr("widgets_no_event");
        int k = 0; while (none && none[k] && o < cap - 1) out[o++] = none[k++];
    }
    out[o] = '\0';
}

static void draw_widgets(int W, int H)
{
    if (!widgets_open) return;
    int x, y, w, h;
    widgets_rect(W, H, &x, &y, &w, &h);
    gfx_blur_rect(x, y, w, h);
    
    gfx_shadow_round(x, y, w, h, 10, 24, 8, 150);
    gfx_round_blend_rect(x, y, w, h, 10, C_BODY, ui_theme ? 228 : 236);
    static char whtml[1024], wcss[2048];
    int hn = wc_html_read_file("/System/ui/widgets.html", whtml, (int)sizeof whtml);
    int cn = wc_html_read_file("/etc/theme.css", wcss, (int)sizeof wcss);
    if (hn > 0) {
        char tm[32], dt[40], wxline[128], agline[160];
        tm[0] = '\0'; dt[0] = '\0';
        (void)rtc_fmt_time(tm, (int)sizeof tm);
        (void)rtc_fmt_date(dt, (int)sizeof dt);
        widgets_weather_line(wxline, (int)sizeof wxline);
        widgets_agenda_line(agline, (int)sizeof agline);
        static char wlog_last[320];
        char wlog_key[320]; int wk = 0;
        for (int k = 0; wxline[k] && wk < 150; k++) wlog_key[wk++] = wxline[k];
        wlog_key[wk++] = '|';
        for (int k = 0; agline[k] && wk < 318; k++) wlog_key[wk++] = agline[k];
        wlog_key[wk] = '\0';
        if (strcmp(wlog_last, wlog_key) != 0) {
            int k = 0; while (wlog_key[k] && k < 319) { wlog_last[k] = wlog_key[k]; k++; }
            wlog_last[k] = '\0';
            serial_write("wm: widgets weather ");
            serial_write(wxline);
            serial_write("\n");
            serial_write("wm: widgets agenda ");
            serial_write(agline);
            serial_write("\n");
        }
        const char *names[5] = { "time", "date", "city", "weather", "agenda" };
        const char *vals[5] = { tm[0] ? tm : "--:--", dt[0] ? dt : "date indisponible",
                                settings_weather_city(), wxline, agline };
        wc_html_draw(whtml, hn, wcss, cn, x + 8, y + 8, w - 16, names, vals, 5);
        return;
    }
    gfx_text_ui_bold(x + 16, y + 12, "Widgets", C_INK);
    gfx_text_ui(x + 24, y + 48, "Widgets indisponibles", C_MUTED);
}

/* Fenetre d'aide HTML (commande helphtml / aide) : le document est rendu par
 * HtmlDoc, la feuille de style vient de /etc/theme.css. */
static void draw_html_help(int W, int H)
{
    if (!help_html_open) return;
    int pw = W - 160, ph = H - 120;
    if (pw > 820) pw = 820;
    if (ph > 600) ph = 600;
    if (ph < 240) ph = 240;
    int px = (W - pw) / 2, py = 56;
    gfx_blend_rect(0, 0, W, H, C_BLACK, 96);
    gfx_round_rect(px + 4, py + 6, pw, ph, 9, gfx_rgb(0x20, 0x20, 0x20));
    gfx_round_rect(px, py, pw, ph, 9, C_BODY);
    gfx_frame(px, py, pw, ph, C_CHROME_EDGE);
    gfx_text_ui_bold(px + 16, py + 12, "Aide HTML", C_INK);
    gfx_text_ui(px + pw - 190, py + 12, "Echap pour fermer", C_MUTED);
    static char hh[4096], hc[2048];
    int hn = wc_html_read_file(help_html_path, hh, (int)sizeof hh);
    int cn = wc_html_read_file("/etc/theme.css", hc, (int)sizeof hc);
    if (hn > 0)
        wc_html_draw(hh, hn, hc, cn, px + 14, py + 42, pw - 28, 0, 0, 0);
    else
        gfx_text_ui(px + 18, py + 48, "Page d'aide introuvable", C_INK);
}

static void draw_taskbar(int W, int H)
{
    if (taskbar_hidden) return;
    int y = taskbar_at_top ? 0 : H - TASKBAR_H;
    int mx = mouse_x();
    int my = mouse_y();

    /* Acrylic: two blur passes over the strip behind the bar, then a lighter
     * fill so the wallpaper still shows through as colour. A hairline along
     * the top edge is the only border Windows 11 puts on its taskbar. */
    if (gfx_contrast_on()) {
        gfx_fill(0, y, W, TASKBAR_H, C_TASKBAR);
    } else {
        gfx_blur_rect(0, y, W, TASKBAR_H);
        
        gfx_blend_rect(0, y, W, TASKBAR_H, C_TASKBAR, ui_theme ? 208 : 196);
        gfx_blend_rect(0, y, W, 1, ui_theme ? C_WHITE : C_BLACK, ui_theme ? 22 : 20);
    }

    /* Widgets button: Windows 11 puts a small weather/widgets pill at the far
     * left of the bar, outside the centred Start/Search/Task View group. */
    {
        int wbw = widgets_btn_w(W);
        if (wbw > 0) {
            int wx = 8, wy = y + 6, wh2 = TASKBAR_H - 12;
            int whot = (mx >= wx && mx < wx + wbw && my >= y && my < H);
            if (whot || widgets_open)
                gfx_round_rect(wx, wy, wbw, wh2, 6, C_HOVER);
            gfx_blit_argb(wc_icon_pixels(WC_ICON_NETWORK_GLOBE, 16), 16,
                          wx + 8, y + (TASKBAR_H - 16) / 2);
            gfx_text_ui_ellipsis(wx + 28, y + (TASKBAR_H - 16) / 2,
                                 "Widgets", wbw - 34, C_INK);
        }
    }

    int x = taskbar_group_x(W);

    int start_hot = (mx >= x && mx < x + TB_BTN && my >= y && my < H);
    if (startmenu_is_open() || start_hot)
        gfx_round_rect(x + 4, y + 6, TB_BTN - 8, TB_BTN - 8, 6, C_HOVER);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_START, 24), 24, x + 10, y + 12);
    x += TB_BTN + TB_GAP;

    /* Search pill: a rounded field with the magnifier and the placeholder,
     * the way Windows 11 lays out its taskbar search box. */
    int search_hot = (mx >= x && mx < x + TB_SEARCH_W && my >= y && my < H);
    if (search_open || search_hot)
        gfx_round_rect(x + 4, y + 6, TB_SEARCH_W - 8, TB_BTN - 8,
                       (TB_BTN - 8) / 2, C_HOVER);
    else
        gfx_round_blend_rect(x + 4, y + 6, TB_SEARCH_W - 8, TB_BTN - 8,
                             (TB_BTN - 8) / 2, C_WHITE, ui_theme ? 20 : 26);
    /* Magnifying glass. */
    gfx_round_rect(x + 13, y + 13, 10, 10, 5, C_INK);
    gfx_round_rect(x + 15, y + 15, 6, 6, 3, C_TASKBAR);
    gfx_round_rect(x + 21, y + 21, 6, 2, 1, C_INK);
    gfx_text_ui(x + 34, y + (TB_BTN - 16) / 2, tr("search"), C_MUTED);
    x += TB_SEARCH_W + TB_GAP;

    /* Task View button. */
    int tv_hot = (mx >= x && mx < x + TB_BTN && my >= y && my < H);
    if (tv_open || tv_hot)
        gfx_round_rect(x + 4, y + 6, TB_BTN - 8, TB_BTN - 8, 6, C_HOVER);
    /* Draw two overlapping rectangles as Task View icon. */
    gfx_round_rect(x + 12, y + 12, 12, 10, 2, C_INK);
    gfx_round_rect(x + 16, y + 16, 12, 10, 2, gfx_rgb(0x8A, 0x97, 0xA8));
    x += TB_BTN + TB_GAP;

    /* Pinned apps and running windows, in the user's saved order. */
    static int group_logged = 0;
    for (int a = 0; a < WIN_TOTAL; a++) {
        if (!wins[a].open) continue;
        int cnt = 0;
        for (int b = 0; b < WIN_TOTAL; b++)
            if (wins[b].open && tb_same_group(&wins[b], &wins[a])) cnt++;
        if (cnt > 1) { if (!group_logged) { group_logged = 1; klog("wm: window group"); } break; }
    }
    {
        struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
        int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
        static char last_sig[256];
        char sig[256]; int sp = 0;
        for (int i = 0; i < nb && sp < 245; i++) {
            sig[sp++] = ' ';
            for (int j = 0; btns[i].key[j] && sp < 250; j++) sig[sp++] = btns[i].key[j];
        }
        sig[sp] = '\0';
        if (strcmp(sig, last_sig) != 0) {
            int k = 0; while (sig[k] && k < 255) { last_sig[k] = sig[k]; k++; }
            last_sig[k] = '\0';
            serial_write("wm: taskbar buttons");
            serial_write(sig);
            serial_write("\n");
        }
        int vis = nb, chev = 0;
        int hidden = tb_buttons_overflow_layout(W, nb, &vis, &chev);
        tb_overflow_rebuild(W);
        for (int bi = 0; bi < vis; bi++) {
            int hot = (mx >= x && mx < x + TB_BTN && my >= y && my < H);
            if (tb_dragging && bi == tb_drop_index)
                gfx_round_rect(x + 2, y + 4, TB_BTN - 4, TB_BTN - 4, 6, C_ACCENT);
            else if (hot)
                gfx_round_rect(x + 4, y + 6, TB_BTN - 8, TB_BTN - 8, 6, C_HOVER);
            if (btns[bi].kind == 0) {
                gfx_blit_argb(wc_icon_pixels(window_icon_for(tb_app_pins[btns[bi].app_idx], WIN_PROGRAM), 24), 24,
                              x + 10, y + 10);
                /* A pinned app that is not running carries no indicator in
                 * Windows 11; only a running or focused window lights the
                 * pill under its icon. */
            } else {
                int id = btns[bi].id;
                struct window *w = &wins[id];
                gfx_blit_argb(wc_icon_pixels(window_icon_for(w->title, w->kind), 24), 24,
                              x + 10, y + 10);
                if (btns[bi].n > 1) {
                    char nbb[4]; nbb[0] = (char)('0' + (btns[bi].n > 9 ? 9 : btns[bi].n)); nbb[1] = '\0';
                    gfx_round_rect(x + 24, y + 6, 14, 14, 4, C_ACCENT_DEEP);
                    gfx_text_ui(x + 28, y + 8, nbb, C_WHITE);
                }
                int cx = x + TB_BTN / 2;
                int active = 0;
                for (int k = 0; k < btns[bi].n; k++) {
                    int mid = btns[bi].ids[k];
                    if (wins[mid].open && !wins[mid].min && mid == focused()) active = 1;
                }
                int running = 0;
                for (int k = 0; k < btns[bi].n; k++)
                    if (wins[btns[bi].ids[k]].open) running = 1;
                if (active)
                    gfx_round_rect(cx - 8, y + TASKBAR_H - 5, 16, 3, 2, C_ACCENT);
                else if (running)
                    gfx_round_rect(cx - (hot ? 8 : 3), y + TASKBAR_H - 5, hot ? 16 : 6, 3, 2,
                                   gfx_rgb(0x8A, 0x97, 0xA8));
            }
            x += TB_BTN + TB_GAP;
        }
        if (hidden > 0) {
            int hot_ov = mx >= chev && mx < chev + TB_OVERFLOW_W && my >= y && my < H;
            if (hot_ov || tb_overflow_open)
                gfx_round_rect(chev + 3, y + 6, TB_OVERFLOW_W - 6, TB_BTN - 8, 6, C_HOVER);
            int tw = gfx_text_ui_width("...");
            gfx_text_ui(chev + (TB_OVERFLOW_W - tw) / 2, y + (TASKBAR_H - 16) / 2, "...", C_INK);
        }
    }

    /* Notification area, in Windows 11 order from the right edge: the Show
     * desktop strip, the notification bell, the clock/date block, the language
     * indicator, the battery (only when present), volume, network and the
     * chevron of hidden icons. Icons are 16 px in 32 px slots with a rounded
     * hover highlight, like the Windows 11 tray at 100 % scale. */
    int net_up = net_link_up();
    static int tray_net_last = -1;
    if (net_up != tray_net_last) {
        tray_net_last = net_up;
        serial_write(net_up ? "wm: tray net icon connected\n"
                            : "wm: tray net icon disconnected\n");
        klog(net_up ? "wm: tray net icon connected" : "wm: tray net icon disconnected");
    }
    int bat_present = tray_battery_present();
    static int tray_layout_last = -1;
    int tray_sig = (net_up ? 1 : 0) | (bat_present ? 2 : 0);
    if (tray_sig != tray_layout_last) {
        tray_layout_last = tray_sig;
        serial_write("wm: tray items chevron network volume ");
        if (bat_present) serial_write("battery ");
        serial_write("language clock bell showdesk\n");
        klog("wm: tray items chevron network volume%s language clock bell showdesk",
             bat_present ? " battery" : "");
        if (!bat_present) {
            serial_write("wm: tray battery absent\n");
            klog("wm: tray battery absent");
        }
    }
    /* Count of open application windows, drawn in the chevron flyout. */
    {
        int tids[12];
        int tn = tray_app_ids(tids, 12);
        static int tray_apps_last = -1;
        if (tn != tray_apps_last) {
            tray_apps_last = tn;
            serial_write("wm: tray apps ");
            serial_write_dec((uint64_t)tn);
            serial_write("\n");
        }
    }

    int iy = y + (TASKBAR_H - TRAY_ICON) / 2;
    int chev_x = tray_chevron_x(W), net_x = tray_network_x(W), vol_x = tray_volume_x(W);
    int lang_x = tray_lang_x(W), clk_x = tray_clock_x(W), bell_x = tray_bell_x(W);
    int bat_x = tray_battery_x(W);
    int on_bar = my >= y && my < y + TASKBAR_H;

    /* Hidden icons chevron. */
    int hot_chev = on_bar && mx >= chev_x && mx < chev_x + TRAY_SLOT;
    if (hot_chev || tray_hidden_open)
        gfx_round_rect(chev_x + 4, y + 6, TRAY_SLOT - 8, TASKBAR_H - 12, 4, C_HOVER);
    gfx_blit_argb_tint(wc_icon_pixels(tray_hidden_open ? WC_ICON_CHEVRON_DOWN
                                                       : WC_ICON_CHEVRON_UP, TRAY_ICON),
                       TRAY_ICON, chev_x + (TRAY_SLOT - TRAY_ICON) / 2, iy, C_INK);

    /* Network: Ethernet when the link is up, globe when it is down. */
    int hot_net = on_bar && mx >= net_x && mx < net_x + TRAY_SLOT;
    if (hot_net)
        gfx_round_rect(net_x + 4, y + 6, TRAY_SLOT - 8, TASKBAR_H - 12, 4, C_HOVER);
    gfx_blit_argb_tint(wc_icon_pixels(net_up ? WC_ICON_ETHERNET : WC_ICON_NETWORK_GLOBE,
                                      TRAY_ICON),
                       TRAY_ICON, net_x + (TRAY_SLOT - TRAY_ICON) / 2, iy, C_INK);

    /* Volume: speaker, or the Windows 11 muted speaker glyph when sound is off. */
    int hot_vol = on_bar && mx >= vol_x && mx < vol_x + TRAY_SLOT;
    if (hot_vol || (qs_open && !bat_present))
        gfx_round_rect(vol_x + 4, y + 6, TRAY_SLOT - 8, TASKBAR_H - 12, 4, C_HOVER);
    gfx_blit_argb_tint(wc_icon_pixels(settings_sound() ? WC_ICON_TRAY_VOLUME
                                                       : WC_ICON_TRAY_MUTE, TRAY_ICON),
                       TRAY_ICON, vol_x + (TRAY_SLOT - TRAY_ICON) / 2, iy, C_INK);

    /* Battery: only drawn when the machine actually reports one. */
    if (bat_present) {
        int hot_bat = on_bar && mx >= bat_x && mx < bat_x + TRAY_SLOT;
        if (hot_bat || qs_open)
            gfx_round_rect(bat_x + 4, y + 6, TRAY_SLOT - 8, TASKBAR_H - 12, 4, C_HOVER);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_TRAY_BATTERY, TRAY_ICON),
                           TRAY_ICON, bat_x + (TRAY_SLOT - TRAY_ICON) / 2, iy, C_INK);
    }

    /* Language indicator: FRA on AZERTY, ENG on QWERTY. */
    int hot_lang = on_bar && mx >= lang_x && mx < lang_x + TRAY_LANG_W;
    if (hot_lang)
        gfx_round_rect(lang_x + 4, y + 6, TRAY_LANG_W - 8, TASKBAR_H - 12, 4, C_HOVER);
    {
        const char *lang = keyboard_layout() ? "FRA" : "ENG";
        gfx_text_ui(lang_x + (TRAY_LANG_W - gfx_text_ui_width(lang)) / 2,
                    y + 13, lang, C_INK);
    }

    /* The tray clock is the CMOS time, read fresh, not a string that was true
     * the day the desktop was written. When the chip does not answer the tray
     * shows dashes - a clock with nothing behind it is not allowed to invent
     * 12:00 and wear it as if it were the hour. Time sits above the date, both
     * right-aligned and both in the primary text colour, as in Windows 11. */
    static int logged_tf = -1, logged_tz = -1;
    int tf = settings_time_24() ? 24 : 12;
    if (logged_tf != tf) { logged_tf = tf; klog("wm: taskbar clock format %d", tf); }
    int tzmin = (int)(rtc_get_tz_offset() / 60);
    if (logged_tz != tzmin) { logged_tz = tzmin; klog("wm: taskbar clock tz offset %d", tzmin); }
    int hh, mm, ss0;
    rtc_now(&hh, &mm, &ss0);
    int hot_clk = on_bar && mx >= clk_x && mx < clk_x + TRAY_CLOCK_W;
    if (hot_clk || cal_open)
        gfx_round_rect(clk_x + 2, y + 4, TRAY_CLOCK_W - 4, TASKBAR_H - 8, 4, C_HOVER);
    char clk[16];
    settings_format_time(hh, mm, settings_time_24(), clk, (int)sizeof clk);
    int clock_tx = clk_x + TRAY_CLOCK_W - 8 - gfx_text_ui_width(clk);
    if (clock_tx < clk_x) clock_tx = clk_x;
    gfx_text_ui(clock_tx, y + 4, clk, C_INK);

    int dd, mo, yy;
    /* The chip stores two digits; the tray shows the same four-digit year as
     * the calendar and %DATE%, not 0026 for 2026. */
    if (!rtc_today(&dd, &mo, &yy))
        dd = 0;
    static int logged_lang = -1, logged_fd = -1;
    if (logged_lang != settings_lang()) {
        logged_lang = settings_lang();
        klog("wm: taskbar date lang=%s", logged_lang ? "en" : "fr");
    }
    if (logged_fd != settings_first_day()) {
        logged_fd = settings_first_day();
        klog("wm: calendar firstday=%s", logged_fd ? "sun" : "mon");
    }
    if (dd > 0 && mo > 0) {
        char date[16];
        settings_format_date(yy, mo, dd, date, (int)sizeof date);
        int date_tx = clk_x + TRAY_CLOCK_W - 8 - gfx_text_ui_width(date);
        if (date_tx < clk_x) date_tx = clk_x;
        gfx_text_ui(date_tx, y + 20, date, C_INK);
    }

    /* Notification bell, with the red unread badge when notifications wait. */
    int hot_bell = on_bar && mx >= bell_x && mx < bell_x + TRAY_BELL_W;
    if (hot_bell || notif_open)
        gfx_round_rect(bell_x + 2, y + 6, TRAY_BELL_W - 4, TASKBAR_H - 12, 4, C_HOVER);
    int bell_ix = bell_x + (TRAY_BELL_W - TRAY_ICON) / 2;
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_TRAY_BELL, TRAY_ICON),
                       TRAY_ICON, bell_ix, iy, C_INK);
    if (notif_count > 0) {
        int bx = bell_ix + 8, by = y + 10;
        gfx_round_rect(bx, by, 14, 14, 7, gfx_rgb(0xE8, 0x11, 0x23));
        char nbuf[4];
        int v = notif_count > 9 ? 9 : notif_count;
        nbuf[0] = (char)('0' + v);
        nbuf[1] = '\0';
        gfx_text_ui(bx + (14 - gfx_text_ui_width(nbuf)) / 2, by + 1, nbuf, C_WHITE);
        static int badge_logged;
        if (!badge_logged) { badge_logged = 1; klog("wm: notification badge"); }
    }

    /* Thin Show desktop strip at the far right edge; its handle shows on hover. */
    int hot_sd = mx >= W - SHOWDESK_W && mx < W && on_bar;
    if (hot_sd)
        gfx_round_rect(W - SHOWDESK_W + 2, y + 4, SHOWDESK_W - 4, TASKBAR_H - 8, 2, C_HOVER);
    gfx_fill(W - 5, y + 14, 2, TASKBAR_H - 28, hot_sd ? C_INK : C_MUTED);
}

static void draw_taskbar_overflow(int W, int H)
{
    if (!tb_overflow_open || tb_overflow_n <= 0) return;
    int x, y, w, h;
    tb_overflow_rect(W, H, &x, &y, &w, &h);
    int mx = mouse_x(), my = mouse_y();
    gfx_shadow_round(x, y, w, h, 10, 22, 7, 150);
    gfx_round_rect(x, y, w, h, 10, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, 9, C_BODY);
    gfx_text_ui_bold(x + 12, y + 8, tr("hidden_windows"), C_INK);
    for (int i = 0; i < tb_overflow_n; i++) {
        int ry = y + 30 + i * TB_OVF_ROW;
        int hot = mx >= x + 4 && mx < x + w - 4 && my >= ry && my < ry + TB_OVF_ROW - 2;
        if (hot) gfx_round_rect(x + 4, ry, w - 8, TB_OVF_ROW - 2, 5, C_HOVER);
        int ent = tb_overflow_ent[i];
        const char *ttl = "";
        if (ent >= WIN_TOTAL) {
            int ai = ent - WIN_TOTAL;
            if (ai >= 0 && ai < tb_app_pin_n) {
                ttl = tb_app_title(tb_app_pins[ai]);
                gfx_blit_argb(wc_icon_pixels(window_icon_for(tb_app_pins[ai], WIN_PROGRAM), 16),
                              16, x + 12, ry + 6);
            }
        } else if (ent >= 0 && ent < WIN_TOTAL) {
            ttl = wins[ent].title ? wins[ent].title : "";
            gfx_blit_argb(wc_icon_pixels(window_icon_for(wins[ent].title, wins[ent].kind), 16),
                          16, x + 12, ry + 6);
        }
        gfx_text_ui_ellipsis(x + 36, ry + 6, tr(ttl), w - 48, C_INK);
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
/* Notification stack shared by the bell panel and the notification centre. */
#define NOTIF_MAX 8
#define NOTIF_W   300
#define NOTIF_ROW 40
static char notif_title[NOTIF_MAX][32];
static char notif_time[NOTIF_MAX][8];
static char notif_text[NOTIF_MAX][64];
static int  notif_icon[NOTIF_MAX];
static int  notif_alarm[NOTIF_MAX];

#define CAL_W     300        /* a notification card above a 7-column month */
#define CAL_H     670        /* clock, stopwatch and the 7-column month        */
#define CAL_GAP   2          /* air between the panel and the taskbar        */
#define CAL_CELL  38
#define CAL_ROW   32

static int cal_open;
static int clock_ctx_open;
static int prev_clock_ctx_open;
#define CLOCK_CTX_W 236
#define CLOCK_CTX_H 36
static int prev_cal_open;    /* last frame's state, for the structural repaint */
static int cal_minute = -1;  /* the minute the panel last painted, -1 = none   */

/* French month names, because the messages on this desktop are French. The
 * font is uppercase-only, which is not a shortcut here: a calendar header in
 * capitals is how a calendar header looks. */
/* Two letters each, Monday first: L(undi) M(ardi) M(ercredi) J(eudi) V(endredi)
 * S(amedi) D(imanche). The repeated M is the French calendar's own ambiguity,
 * not a mistake, and a full word would not fit a 26 px cell. */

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
    return mx >= tray_clock_x(W) && mx < tray_clock_x(W) + TRAY_CLOCK_W &&
           my >= H - TASKBAR_H && my < H;
}

static void clock_ctx_rect(int W, int H, int *x, int *y)
{
    *x = W - CLOCK_CTX_W - 8;
    *y = H - TASKBAR_H - CLOCK_CTX_H - 6;
    if (*x < 4) *x = 4;
    if (*y < 4) *y = 4;
}

static void draw_clock_ctx(void)
{
    int x, y;
    clock_ctx_rect(gfx_width(), gfx_height(), &x, &y);
    gfx_shadow_round(x, y, CLOCK_CTX_W, CLOCK_CTX_H, 8, 20, 6, 140);
    gfx_round_rect(x, y, CLOCK_CTX_W, CLOCK_CTX_H, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, CLOCK_CTX_W - 2, CLOCK_CTX_H - 2, 7, C_BODY);
    int mx = mouse_x(), my = mouse_y();
    if (mx >= x && mx < x + CLOCK_CTX_W && my >= y && my < y + CLOCK_CTX_H)
        gfx_round_rect(x + 4, y + 4, CLOCK_CTX_W - 8, CLOCK_CTX_H - 8, 5, C_HOVER);
    gfx_text_ui(x + 12, y + 9, "Ajuster la date et l'heure", C_INK);
}

/* Which column a day falls in, 0 = Monday. The chip counts Sunday first and
 * the panel draws Monday first, and this is the only place that converts, so
 * the drawing, the log line and the test's own arithmetic speak one column. */
static int cal_col(int year, int month, int day)
{
    int wd = rtc_weekday(year, month, day);
    if (wd < 0) return -1;
    int c = (wd + 6) % 7;
    if (settings_first_day()) c = (c + 1) % 7;
    return c;
}

static void cal_open_panel(void)
{
    int d, mo, year;

    cal_open = 1;
    cal_month_off = 0;
    cal_minute = -1;             /* the first frame has every pixel to draw */
    klog("wm: calendar");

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
    serial_write(" firstday=");
    serial_write(settings_first_day() ? "sun" : "mon");
    serial_write(" lang=");
    serial_write(settings_lang() ? "en" : "fr");
    serial_write("\n");
    int hh, mm, ss;
    rtc_now(&hh, &mm, &ss);
    serial_write("clock: panel ");
    serial_write_dec((uint64_t)hh); serial_write(":");
    serial_write_dec((uint64_t)mm); serial_write(":");
    serial_write_dec((uint64_t)ss);
    serial_write("\n");
    serial_write("notif: centre opened n=");
    serial_write_dec((uint64_t)notif_count);
    serial_write(" today=");
    serial_write_dec((uint64_t)d);
    serial_write(" month=");
    serial_write_dec((uint64_t)mo);
    serial_write(" year=");
    serial_write_dec((uint64_t)year);
    serial_write("\n");
    int shown = notif_count > 5 ? 5 : notif_count;
    for (int i = 0; i < shown; i++) {
        serial_write("notif: centre item ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(notif_title[i]);
        serial_write(" | ");
        serial_write(notif_text[i]);
        serial_write("\n");
    }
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


/* --- alarms (stored in /clock.ini) ------------------------------------- */
#define AL_MAX 8
#define AL_VIS 3
#define AL_SHIFT 150
struct alarm_slot { int h, m, on, days; char name[24]; long last_key; long snooze_key; };
static struct alarm_slot alarms[AL_MAX];
static int nalarms = 0, alarm_sel = 0;
static void notif_push_alarm(const char *t, const char *x, int icon, int alarm_idx);
static int alarm_loaded = 0;
static char alarm_type[8];
static int alarm_typelen = 0;
static int alarm_name_mode = 0;
static char alarm_name_buf[24];
static int alarm_name_len = 0;

static void alarm_name_clamp(char *s)
{
    int i = 0;
    while (i < 23 && s[i]) { if ((unsigned char)s[i] < 32) s[i] = ' '; i++; }
    s[i] = '\0';
}
static void alarm_format_idx(int idx, char *out)
{
    int h = idx >= 0 && idx < nalarms ? alarms[idx].h : 0;
    int m = idx >= 0 && idx < nalarms ? alarms[idx].m : 0;
    out[0] = (char)('0' + h / 10);
    out[1] = (char)('0' + h % 10);
    out[2] = ':';
    out[3] = (char)('0' + m / 10);
    out[4] = (char)('0' + m % 10);
    out[5] = '\0';
}
static void alarm_append(char *buf, int *n, int cap, const char *s)
{
    while (s && *s && *n < cap - 1) buf[(*n)++] = *s++;
}
static void alarm_append_int(char *buf, int *n, int cap, int v)
{
    char t[8]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    else {
        if (v < 0) { alarm_append(buf, n, cap, "-"); v = -v; }
        while (v > 0 && ti < 7) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    }
    while (ti > 0 && *n < cap - 1) buf[(*n)++] = t[--ti];
}
static void alarm_append_long(char *buf, int *n, int cap, long v)
{
    char t[24]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    else {
        if (v < 0) { alarm_append(buf, n, cap, "-"); v = -v; }
        while (v > 0 && ti < 23) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    }
    while (ti > 0 && *n < cap - 1) buf[(*n)++] = t[--ti];
}
static void alarm_save(void)
{
    char buf[1600]; int n = 0;
    alarm_append(buf, &n, (int)sizeof buf, "n=");
    alarm_append_int(buf, &n, (int)sizeof buf, nalarms);
    alarm_append(buf, &n, (int)sizeof buf, "\n");
    for (int i = 0; i < nalarms; i++) {
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".h=");
        alarm_append_int(buf, &n, (int)sizeof buf, alarms[i].h);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".m=");
        alarm_append_int(buf, &n, (int)sizeof buf, alarms[i].m);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".on=");
        alarm_append_int(buf, &n, (int)sizeof buf, alarms[i].on);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".days=");
        alarm_append_int(buf, &n, (int)sizeof buf, alarms[i].days);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".last=");
        alarm_append_long(buf, &n, (int)sizeof buf, alarms[i].last_key);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".snooze=");
        alarm_append_long(buf, &n, (int)sizeof buf, alarms[i].snooze_key);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
        alarm_append_int(buf, &n, (int)sizeof buf, i);
        alarm_append(buf, &n, (int)sizeof buf, ".name=");
        alarm_append(buf, &n, (int)sizeof buf, alarms[i].name);
        alarm_append(buf, &n, (int)sizeof buf, "\n");
    }
    state_save("/clock.ini", buf, n);
    serial_write("clock: alarms saved ");
    serial_write_dec((uint64_t)nalarms);
    serial_write("\n");
}
static void alarm_log_set(int idx)
{
    char t[8]; alarm_format_idx(idx, t);
    serial_write("clock: alarm set ");
    serial_write(t);
    serial_write(idx >= 0 && idx < nalarms && alarms[idx].on ? " on" : " off");
    if (idx >= 0 && idx < nalarms && alarms[idx].name[0]) {
        serial_write(" name=");
        serial_write(alarms[idx].name);
    }
    serial_write("\n");
}
static int alarm_parse_int(const char *s, int e, int from)
{
    int v = 0;
    for (int i = from; i < e && s[i] >= '0' && s[i] <= '9'; i++) v = v * 10 + (s[i] - '0');
    return v;
}
static void alarm_ensure(void)
{
    if (alarm_loaded) return;
    alarm_loaded = 1;
    char buf[1600];
    int got = state_load("/clock.ini", buf, (int)sizeof buf);
    if (got > 0) {
        if (got >= (int)sizeof buf) got = (int)sizeof buf - 1;
        buf[got] = '\0';
        int p = 0, maxidx = -1, legacy = 0, lh = -1, lm = -1, lon = 0;
        while (buf[p]) {
            int e = p; while (buf[e] && buf[e] != '\n') e++;
            int len = e - p;
            if (len > 3 && buf[p] == 'h' && buf[p+1] == '=') { lh = alarm_parse_int(buf, e, p + 2); legacy = 1; }
            else if (len > 3 && buf[p] == 'm' && buf[p+1] == '=') { lm = alarm_parse_int(buf, e, p + 2); legacy = 1; }
            else if (len > 4 && buf[p] == 'o' && buf[p+1] == 'n' && buf[p+2] == '=') { lon = alarm_parse_int(buf, e, p + 3) ? 1 : 0; legacy = 1; }
            else if (len >= 4 && buf[p] >= '0' && buf[p] <= '9' && buf[p+1] == '.') {
                int idx = buf[p] - '0';
                if (idx >= 0 && idx < AL_MAX) {
                    if (idx >= nalarms) {
                        for (int k = nalarms; k <= idx; k++) {
                            alarms[k].h = 7; alarms[k].m = 0; alarms[k].on = 0; alarms[k].days = 0x7F;
                            alarms[k].name[0] = '\0'; alarms[k].last_key = 0; alarms[k].snooze_key = 0;
                        }
                        nalarms = idx + 1;
                    }
                    if (len >= 5 && buf[p+2] == 'h' && buf[p+3] == '=') {
                        int v = alarm_parse_int(buf, e, p + 4);
                        if (v >= 0 && v < 24) alarms[idx].h = v;
                    } else if (len >= 5 && buf[p+2] == 'm' && buf[p+3] == '=') {
                        int v = alarm_parse_int(buf, e, p + 4);
                        if (v >= 0 && v < 60) alarms[idx].m = v;
                    } else if (len >= 6 && buf[p+2] == 'o' && buf[p+3] == 'n' && buf[p+4] == '=') {
                        alarms[idx].on = alarm_parse_int(buf, e, p + 5) ? 1 : 0;
                    } else if (len >= 7 && buf[p+2] == 'd' && buf[p+3] == 'a' && buf[p+4] == 'y' && buf[p+5] == 's' && buf[p+6] == '=') {
                        int v = alarm_parse_int(buf, e, p + 7);
                        alarms[idx].days = v & 0x7F;
                    } else if (len >= 6 && buf[p+2] == 'l' && buf[p+3] == 'a' && buf[p+4] == 's' && buf[p+5] == 't' && len >= 7 && buf[p+6] == '=') {
                        long v = 0; int ok = 0;
                        for (int k = p + 7; k < e && buf[k] >= '0' && buf[k] <= '9'; k++) { v = v * 10 + (buf[k] - '0'); ok = 1; }
                        if (ok) alarms[idx].last_key = v;
                    } else if (len >= 8 && buf[p+2] == 's' && buf[p+3] == 'n' && buf[p+4] == 'o' && buf[p+5] == 'o' && buf[p+6] == 'z' && buf[p+7] == 'e' && len >= 9 && buf[p+8] == '=') {
                        long v = 0; int ok = 0;
                        for (int k = p + 9; k < e && buf[k] >= '0' && buf[k] <= '9'; k++) { v = v * 10 + (buf[k] - '0'); ok = 1; }
                        alarms[idx].snooze_key = ok ? v : 0;
                    } else if (len >= 8 && buf[p+2] == 'n' && buf[p+3] == 'a' && buf[p+4] == 'm' && buf[p+5] == 'e' && buf[p+6] == '=') {
                        int k = 0; int from = p + 7;
                        while (from + k < e && k < 23) { alarms[idx].name[k] = buf[from + k]; k++; }
                        alarms[idx].name[k] = '\0';
                        alarm_name_clamp(alarms[idx].name);
                    }
                    if (idx > maxidx) maxidx = idx;
                }
            }
            p = e; if (buf[p] == '\n') p++;
        }
        if (nalarms == 0 && legacy && lh >= 0 && lh < 24 && lm >= 0 && lm < 60) {
            nalarms = 1;
            alarms[0].h = lh; alarms[0].m = lm; alarms[0].on = lon; alarms[0].days = 0x7F;
            alarms[0].name[0] = '\0'; alarms[0].last_key = 0; alarms[0].snooze_key = 0;
        }
        (void)maxidx;
        if (nalarms > 0) {
            serial_write("clock: alarms loaded ");
            serial_write_dec((uint64_t)nalarms);
            serial_write("\n");
        }
    }
    if (nalarms == 0) {
        int hh = 7, mm = 0, ss = 0;
        rtc_now(&hh, &mm, &ss);
        if (hh < 0 || hh > 23) hh = 7;
        if (mm < 0 || mm > 59) mm = 0;
        nalarms = 1;
        alarms[0].h = hh; alarms[0].m = mm; alarms[0].on = 0; alarms[0].days = 0x7F;
        alarms[0].name[0] = '\0'; alarms[0].last_key = 0; alarms[0].snooze_key = 0;
        alarm_save();
    }
    if (alarm_sel >= nalarms) alarm_sel = nalarms - 1;
    if (alarm_sel < 0) alarm_sel = 0;
}
static long alarm_key_now(int *out_wd)
{
    int hh = -1, mm = -1, ss = -1;
    rtc_now(&hh, &mm, &ss);
    if (hh < 0 || mm < 0) return 0;
    int d = 0, mo = 0, yr = 0;
    rtc_today(&d, &mo, &yr);
    if (out_wd) *out_wd = rtc_weekday(yr, mo, d);
    return (long)yr * 100000000L + (long)mo * 1000000L + (long)d * 10000L + hh * 100L + mm;
}
static long alarm_key_plus(int addmin, int *oh, int *om)
{
    int hh = 0, mm = 0, ss = 0, d = 0, mo = 0, yr = 0;
    rtc_now(&hh, &mm, &ss);
    rtc_today(&d, &mo, &yr);
    if (hh < 0 || hh > 23) hh = 0;
    if (mm < 0 || mm > 59) mm = 0;
    if (d < 1) d = 1;
    if (mo < 1) mo = 1;
    int total = hh * 60 + mm + addmin;
    while (total >= 1440) {
        total -= 1440;
        d++;
        int dim = rtc_month_days(yr, mo);
        if (dim < 28) dim = 28;
        if (d > dim) { d = 1; mo++; if (mo > 12) { mo = 1; yr++; } }
    }
    *oh = total / 60; *om = total % 60;
    return (long)yr * 100000000L + (long)mo * 1000000L + (long)d * 10000L + (long)(*oh) * 100L + (long)(*om);
}
static void alarm_fire(int idx, long key, int snooze)
{
    alarms[idx].last_key = key;
    alarms[idx].snooze_key = 0;
    alarm_save();
    char t[8]; alarm_format_idx(idx, t);
    serial_write("clock: alarm ");
    serial_write(t);
    serial_write(snooze ? " triggered snooze" : " triggered");
    if (alarms[idx].name[0]) { serial_write(" name="); serial_write(alarms[idx].name); }
    serial_write("\n");
    audio_ui_beep(880, 300);
    notif_push_alarm("Horloge", alarms[idx].name[0] ? alarms[idx].name : "Alarme", WC_ICON_CLOCK, idx);
}
static void alarm_check(void)
{
    alarm_ensure();
    int wd = -1;
    long key = alarm_key_now(&wd);
    if (key == 0) return;
    int daybit = (wd == 0) ? 6 : (wd - 1); /* Mon=0 .. Sun=6 */
    for (int i = 0; i < nalarms; i++) {
        if (alarms[i].snooze_key && key == alarms[i].snooze_key) {
            alarm_fire(i, key, 1);
            continue;
        }
        if (!alarms[i].on) continue;
        if (((alarms[i].days >> daybit) & 1) == 0) continue;
        int hh = (int)((key / 100L) % 100L), mm = (int)(key % 100L);
        if (hh != alarms[i].h || mm != alarms[i].m) continue;
        if (key == alarms[i].last_key) continue;
        alarm_fire(i, key, 0);
    }
}
static void alarm_toggle_day(int idx, int bit)
{
    alarm_ensure();
    if (idx < 0 || idx >= nalarms || bit < 0 || bit > 6) return;
    alarms[idx].days ^= (1 << bit);
    alarm_save();
    serial_write("clock: alarm days ");
    serial_write_dec((uint64_t)alarms[idx].days);
    serial_write(" name=");
    serial_write(alarms[idx].name[0] ? alarms[idx].name : "-");
    serial_write("\n");
    alarm_log_set(idx);
}
static void alarm_snooze(int idx, int mins)
{
    alarm_ensure();
    if (idx < 0 || idx >= nalarms) return;
    int th = 0, tm = 0;
    long target = alarm_key_plus(mins, &th, &tm);
    alarms[idx].snooze_key = target;
    alarm_save();
    char t[8];
    t[0] = (char)('0' + th / 10); t[1] = (char)('0' + th % 10); t[2] = ':';
    t[3] = (char)('0' + tm / 10); t[4] = (char)('0' + tm % 10); t[5] = '\0';
    serial_write("clock: alarm snooze ");
    serial_write_dec((uint64_t)mins);
    serial_write(" ");
    serial_write(t);
    if (alarms[idx].name[0]) { serial_write(" name="); serial_write(alarms[idx].name); }
    serial_write("\n");
}
static void alarm_add(void)
{
    alarm_ensure();
    if (nalarms >= AL_MAX) { serial_write("clock: alarm limit\n"); return; }
    int idx = nalarms++;
    alarms[idx].h = 7; alarms[idx].m = 0; alarms[idx].on = 0; alarms[idx].days = 0x7F;
    alarms[idx].name[0] = '\0'; alarms[idx].last_key = 0; alarms[idx].snooze_key = 0;
    alarm_sel = idx; alarm_typelen = 0; alarm_type[0] = '\0'; alarm_name_mode = 0;
    alarm_save();
    char t[8]; alarm_format_idx(idx, t);
    serial_write("clock: alarm added ");
    serial_write(t);
    serial_write("\n");
    alarm_log_set(idx);
}
static void alarm_delete(int idx)
{
    alarm_ensure();
    if (idx < 0 || idx >= nalarms) return;
    char t[8]; alarm_format_idx(idx, t);
    for (int i = idx; i < nalarms - 1; i++) alarms[i] = alarms[i + 1];
    nalarms--;
    if (alarm_sel >= nalarms) alarm_sel = nalarms - 1;
    if (alarm_sel < 0) alarm_sel = 0;
    alarm_typelen = 0; alarm_name_mode = 0;
    alarm_save();
    serial_write("clock: alarm deleted ");
    serial_write(t);
    serial_write(" remaining=");
    serial_write_dec((uint64_t)nalarms);
    serial_write("\n");
}
static void alarm_toggle(int idx)
{
    alarm_ensure();
    if (idx < 0 || idx >= nalarms) return;
    alarms[idx].on = !alarms[idx].on;
    alarms[idx].last_key = 0;
    alarms[idx].snooze_key = 0;
    alarm_save();
    alarm_log_set(idx);
}
static void alarm_commit_name(void)
{
    if (alarm_sel >= 0 && alarm_sel < nalarms) {
        int k = 0;
        int len = alarm_name_len; if (len > 23) len = 23;
        for (; k < len; k++) alarms[alarm_sel].name[k] = alarm_name_buf[k];
        alarms[alarm_sel].name[k] = '\0';
        alarm_name_clamp(alarms[alarm_sel].name);
        alarm_save();
        serial_write("clock: alarm name ");
        serial_write(alarms[alarm_sel].name[0] ? alarms[alarm_sel].name : "(vide)");
        serial_write("\n");
        alarm_log_set(alarm_sel);
    }
    alarm_name_mode = 0;
}
static void alarm_commit_typing(int require_len)
{
    int len = alarm_typelen;
    if (len == 0) return;
    int h = 0, m = 0;
    if (len == 1) { h = alarm_type[0] - '0'; m = 0; }
    else if (len == 2) { h = (alarm_type[0] - '0') * 10 + (alarm_type[1] - '0'); m = 0; }
    else if (len == 3) { h = alarm_type[0] - '0'; m = (alarm_type[1] - '0') * 10 + (alarm_type[2] - '0'); }
    else { h = (alarm_type[0] - '0') * 10 + (alarm_type[1] - '0'); m = (alarm_type[2] - '0') * 10 + (alarm_type[3] - '0'); }
    if ((len < require_len) || h < 0 || h > 23 || m < 0 || m > 59) {
        serial_write("clock: alarm invalid ");
        for (int i = 0; i < len; i++) serial_write((char[]){ alarm_type[i], 0 });
        serial_write("\n");
        if (len >= require_len) { alarm_typelen = 0; alarm_type[0] = '\0'; }
        return;
    }
    alarm_ensure();
    if (alarm_sel < 0 || alarm_sel >= nalarms) return;
    alarms[alarm_sel].h = h; alarms[alarm_sel].m = m;
    alarms[alarm_sel].last_key = 0;
    alarm_typelen = 0; alarm_type[0] = '\0';
    alarm_save();
    alarm_log_set(alarm_sel);
}
static void cal_key(int ch)
{
    alarm_ensure();
    if (alarm_name_mode) {
        if (ch == 27) { alarm_name_mode = 0; painted_once = 0; return; }
        if (ch == '\n') { alarm_commit_name(); painted_once = 0; return; }
        if (ch == '\b' || ch == 127) {
            if (alarm_name_len > 0) alarm_name_len--;
            alarm_name_buf[alarm_name_len] = '\0';
            painted_once = 0; return;
        }
        if (ch >= 32 && ch < 127 && alarm_name_len < 23) {
            alarm_name_buf[alarm_name_len++] = (char)ch;
            alarm_name_buf[alarm_name_len] = '\0';
            painted_once = 0; return;
        }
        return;
    }
    if (ch >= '0' && ch <= '9') {
        if (alarm_sel < 0 || alarm_sel >= nalarms) return;
        if (alarm_typelen < 4) alarm_type[alarm_typelen++] = (char)ch;
        if (alarm_typelen == 4) alarm_commit_typing(4);
        painted_once = 0; return;
    }
    if (ch == ':' || ch == ' ') return;
    if (ch == '\b' || ch == 127) {
        if (alarm_typelen > 0) { alarm_typelen--; alarm_type[alarm_typelen] = '\0'; painted_once = 0; }
        return;
    }
    if (ch == '\n') { alarm_commit_typing(1); painted_once = 0; return; }
    if (ch == '\t') {
        if (nalarms > 0) { alarm_sel = (alarm_sel + 1) % nalarms; alarm_typelen = 0; alarm_name_mode = 0; painted_once = 0; }
        return;
    }
    if (ch == 'n' || ch == 'N') {
        if (alarm_sel >= 0 && alarm_sel < nalarms) {
            int k = 0;
            while (k < 23 && alarms[alarm_sel].name[k]) { alarm_name_buf[k] = alarms[alarm_sel].name[k]; k++; }
            alarm_name_buf[k] = '\0'; alarm_name_len = k;
            alarm_name_mode = 1; alarm_typelen = 0;
            serial_write("clock: alarm edit name\n");
            painted_once = 0;
        }
        return;
    }
    if (ch == 'a' || ch == 'A') {
        if (alarm_sel >= 0) { alarm_toggle(alarm_sel); painted_once = 0; }
        return;
    }
    if (ch == 'd' || ch == 'D') {
        if (alarm_sel >= 0) { alarm_delete(alarm_sel); painted_once = 0; }
        return;
    }
    if (ch == '+' || ch == '=') { alarm_add(); painted_once = 0; return; }
    if (ch == 27) { alarm_typelen = 0; cal_close_panel(); return; }
}
static void draw_calendar(int W, int H)
{
    int x, y;
    cal_rect(W, H, &x, &y);

    int d = -1, mo = -1, year = 0;
    int has_date = rtc_today(&d, &mo, &year);

    /* Notification centre, the way Windows 11 opens it from the clock: the
     * latest notification first, then the date and the month grid. The card is
     * a real row (it can be dismissed) rather than decoration. */
    gfx_blur_rect(x, y, CAL_W, CAL_H);
    gfx_blend_rect(x + 8, y + 10, CAL_W, CAL_H, C_BLACK, 40);
    gfx_round_rect(x, y, CAL_W, CAL_H, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, CAL_W - 2, CAL_H - 2, 7, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_blend_rect(x + 1, y + 1, CAL_W - 2, CAL_H - 2, gfx_rgb(0xFB, 0xFC, 0xFE), 225);

    gfx_text_ui_bold(x + 16, y + 12, "Notifications", C_INK);
    gfx_text_ui(x + CAL_W - 16 - gfx_text_ui_width("Effacer"), y + 12, "Effacer", C_MUTED);

    /* Real stacked notifications, newest first, read from the same queue as
     * the bell panel and the taskbar badge. */
    {
        int shown = notif_count > 5 ? 5 : notif_count;
        if (notif_count <= 0) {
            gfx_round_rect(x + 14, y + 38, CAL_W - 28, 52, 6, C_WHITE);
            gfx_frame(x + 14, y + 38, CAL_W - 28, 52, C_CHROME_EDGE);
            gfx_text_ui(x + 28, y + 58, "Aucune notification", C_MUTED);
        } else {
            for (int i = 0; i < shown; i++) {
                int ry = y + 38 + i * 44;
                gfx_round_rect(x + 14, ry, CAL_W - 28, 40, 6, C_WHITE);
                gfx_frame(x + 14, ry, CAL_W - 28, 40, C_CHROME_EDGE);
                int ci = notif_icon[i];
                if (ci >= 0 && ci < WIN_TOTAL) {
                    gfx_blit_argb(wc_icon_pixels(window_icon_for(wins[ci].title, wins[ci].kind), 16),
                                  16, x + 20, ry + 6);
                } else {
                    gfx_blit_argb(wc_icon_pixels(WC_ICON_TRAY_BELL, 16), 16, x + 20, ry + 6);
                }
                gfx_text_ui_bold(x + 44, ry + 6, notif_title[i], C_INK);
                gfx_text_ui(x + CAL_W - 20 - gfx_text_ui_width(notif_time[i]), ry + 6, notif_time[i], C_MUTED);
                gfx_text_ui_ellipsis(x + 44, ry + 22, notif_text[i], CAL_W - 62, C_MUTED);
            }
            if (notif_count > shown) {
                char more[16]; int mn = 0;
                more[mn++] = '+';
                mn = append_num(more, mn, (int)sizeof more, notif_count - shown);
                more[mn] = '\0';
                gfx_text_ui(x + 126, y + 12, more, C_MUTED);
            }
        }
    }
    int cardy = y + 36;
    alarm_ensure();
    if (0) {
    gfx_round_rect(x + 14, cardy, CAL_W - 28, 216, 6, C_WHITE);
    gfx_round_rect(x + 14, cardy, CAL_W - 28, 216, 6, C_CHROME_EDGE);
    gfx_round_rect(x + 15, cardy + 1, CAL_W - 30, 214, 5, C_WHITE);
    gfx_blit_icon(WC_ICON_CLOCK, 20, x + 18, cardy + 3);
    gfx_text_ui_bold(x + 44, cardy + 6, "ALARMES", C_INK);
    gfx_round_rect(x + CAL_W - 96, cardy + 4, 78, 22, 4, C_ACCENT);
    gfx_text_ui(x + CAL_W - 96 + (78 - gfx_text_ui_width("AJOUTER")) / 2, cardy + 8, "AJOUTER", C_WHITE);
    if (nalarms <= 0) {
        gfx_text_ui(x + 16, cardy + 64, "Aucune alarme - AJOUTER", C_MUTED);
    } else {
        if (alarm_sel < 0) alarm_sel = 0;
        if (alarm_sel >= nalarms) alarm_sel = nalarms - 1;
        /* selected alarm: direct time field, optional name field, actions */
        int fx = x + 16, fy = cardy + 34;
        gfx_round_rect(fx, fy, 84, 28, 4, alarm_typelen ? gfx_rgb(0xE8, 0xF2, 0xFF) : gfx_rgb(0xF4, 0xF6, 0xF9));
        gfx_frame(fx, fy, 84, 28, alarm_typelen ? C_ACCENT_DEEP : C_CHROME_EDGE);
        char td[8];
        if (alarm_typelen > 0) {
            for (int i = 0; i < 4; i++) td[i] = i < alarm_typelen ? alarm_type[i] : '_';
            td[4] = '\0';
            /* show the typed digits with a colon after the hour */
            char t2[8]; t2[0] = td[0]; t2[1] = td[1]; t2[2] = ':'; t2[3] = td[2]; t2[4] = td[3]; t2[5] = '\0';
            gfx_text_ui(fx + (84 - gfx_text_ui_width(t2)) / 2, fy + 6, t2, C_INK);
        } else {
            alarm_format_idx(alarm_sel, td);
            gfx_text_ui_big(fx + (84 - gfx_text_ui_width(td)) / 2, fy + 2, td, C_INK);
        }
        int nx = x + 108, ny = cardy + 34;
        gfx_round_rect(nx, ny, 162, 28, 4, alarm_name_mode ? gfx_rgb(0xE8, 0xF2, 0xFF) : gfx_rgb(0xF4, 0xF6, 0xF9));
        gfx_frame(nx, ny, 162, 28, alarm_name_mode ? C_ACCENT_DEEP : C_CHROME_EDGE);
        if (alarm_name_mode) {
            gfx_text_ui(nx + 6, ny + 6, alarm_name_buf, C_INK);
            gfx_fill(nx + 6 + gfx_text_ui_width(alarm_name_buf), ny + 5, 1, 16, C_ACCENT_DEEP);
        } else {
            const char *nm = alarms[alarm_sel].name[0] ? alarms[alarm_sel].name : "(nom facultatif)";
            gfx_text_ui(nx + 6, ny + 6, nm, alarms[alarm_sel].name[0] ? C_INK : C_MUTED);
        }
        int by = cardy + 70;
        int on = alarms[alarm_sel].on;
        gfx_round_rect(x + 16, by, 120, 24, 4, on ? gfx_rgb(0x10, 0x7C, 0x10) : gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(x + 16, by, 120, 24, C_CHROME_EDGE);
        gfx_text_ui(x + 16 + (120 - gfx_text_ui_width(on ? "ARRETER" : "ACTIVER")) / 2, by + 4, on ? "ARRETER" : "ACTIVER", on ? C_WHITE : C_INK);
        gfx_round_rect(x + 144, by, 126, 24, 4, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(x + 144, by, 126, 24, C_CHROME_EDGE);
        gfx_text_ui(x + 144 + (126 - gfx_text_ui_width("SUPPRIMER")) / 2, by + 4, "SUPPRIMER", C_INK);
        /* weekly days: L M M J V S D */
        {
            static const char *const dl[7] = { "L", "M", "M", "J", "V", "S", "D" };
            int dy = cardy + 98;
            for (int di = 0; di < 7; di++) {
                int bx = x + 16 + di * 34;
                int onday = (alarms[alarm_sel].days >> di) & 1;
                gfx_round_rect(bx, dy, 30, 20, 3, onday ? C_ACCENT : gfx_rgb(0xFF, 0xFF, 0xFF));
                gfx_frame(bx, dy, 30, 20, C_CHROME_EDGE);
                gfx_text_ui(bx + (30 - gfx_text_ui_width(dl[di])) / 2, dy + 3, dl[di], onday ? C_WHITE : C_INK);
            }
        }
        /* alarm list: select, status toggle and delete per alarm */
        int start = 0;
        if (nalarms > AL_VIS) {
            start = alarm_sel - AL_VIS / 2;
            if (start < 0) start = 0;
            if (start > nalarms - AL_VIS) start = nalarms - AL_VIS;
        }
        for (int r = 0; r < AL_VIS && start + r < nalarms; r++) {
            int ai = start + r;
            int ry = cardy + 126 + r * 24;
            if (ai == alarm_sel) gfx_fill(x + 16, ry - 1, CAL_W - 32, 22, gfx_rgb(0xDC, 0xE9, 0xF8));
            char at[8]; alarm_format_idx(ai, at);
            gfx_text_ui(x + 22, ry + 4, at, C_INK);
            char nm[12]; int k = 0;
            while (k < 10 && alarms[ai].name[k]) { nm[k] = alarms[ai].name[k]; k++; }
            nm[k] = '\0';
            gfx_text_ui(x + 72, ry + 4, nm[0] ? nm : "-", C_MUTED);
            gfx_text_ui(x + CAL_W - 100, ry + 4, alarms[ai].on ? "ON" : "OFF", alarms[ai].on ? gfx_rgb(0x10, 0x7C, 0x10) : C_MUTED);
            gfx_text_ui(x + CAL_W - 40, ry + 4, "x", C_MUTED);
        }
    }
    }
    gfx_fill(x + 12, y + 116 + AL_SHIFT, CAL_W - 24, 1, C_CHROME_EDGE);

    char line[48];
    int n = 0;
    if (has_date) {
        static const char *const longdays[7] = {
            "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"
        };
        static const char *const months[12] = {
            "janvier", "février", "mars", "avril", "mai", "juin",
            "juillet", "août", "septembre", "octobre", "novembre", "décembre"
        };
        int wd = rtc_weekday(year, mo, d);
        const char *wdn = wd >= 0 ? longdays[wd] : "";
        for (const char *p = wdn; *p; p++) line[n++] = *p;
        line[n++] = ' ';
        for (int i = 0; d > 0 && i < 2; i++) line[n++] = (char)('0' + (d / (i ? 1 : 10)) % 10);
        line[n++] = ' ';
        for (const char *p = months[mo - 1]; *p && n < 40; p++) line[n++] = *p;
        line[n++] = ' ';
        n = append_num(line, n, (int)sizeof line, year);
    } else {
        n = append_text(line, 0, (int)sizeof line, "Pas d'horloge");
    }
    line[n] = '\0';
    gfx_blit_argb(wc_icon_pixels(WC_ICON_CALENDAR, 16), 16, x + 16, y + (AL_SHIFT + 127));
    gfx_text_ui(x + 40, y + (AL_SHIFT + 128), line, C_INK);

    /* The time, fresh from the chip, large enough to be the thing a user
     * glanced at the tray for. Seconds move, so the panel is damaged on a
     * minute change rather than left frozen at the minute it opened. */
    int hh, mm, ss;
    rtc_now(&hh, &mm, &ss);
    char tm[16];
    int tn = 0;
    if (hh >= 0 && mm >= 0 && ss >= 0) {
        int dh = hh, pm = 0;
        if (!settings_time_24()) {
            pm = hh >= 12;
            dh = hh % 12;
            if (dh == 0) dh = 12;
        }
        tm[tn++] = (char)('0' + dh / 10); tm[tn++] = (char)('0' + dh % 10); tm[tn++] = ':';
        tm[tn++] = (char)('0' + mm / 10); tm[tn++] = (char)('0' + mm % 10); tm[tn++] = ':';
        tm[tn++] = (char)('0' + ss / 10); tm[tn++] = (char)('0' + ss % 10);
        if (!settings_time_24()) {
            tm[tn++] = ' '; tm[tn++] = pm ? 'P' : 'A'; tm[tn++] = 'M';
        }
        tm[tn] = '\0';
        cal_minute = hh * 60 + mm;
    } else {
        for (int i = 0; i < 8; i++) tm[i] = '-';
        tm[2] = tm[5] = ':';
        tm[8] = '\0';
        cal_minute = -1;
    }
    gfx_blit_argb(wc_icon_pixels(WC_ICON_CLOCK, 16), 16, x + 16, y + (AL_SHIFT + 151));
    gfx_text_ui_big(x + 40, y + (AL_SHIFT + 148), tm, C_INK);

    gfx_fill(x + 12, y + (AL_SHIFT + 192), CAL_W - 24, 1, C_CHROME_EDGE);

    /* Stopwatch: a real counter driven by timer_ticks (100 Hz). */
    draw_chrono(x + 16, y + (AL_SHIFT + 202), CAL_W - 32);

    gfx_fill(x + 12, y + (AL_SHIFT + 288), CAL_W - 24, 1, C_CHROME_EDGE);

    int gx = x + (CAL_W - 7 * CAL_CELL) / 2;

    if (!has_date)
        return;

    int vm = mo + cal_month_off, vy = year;
    while (vm < 1) { vm += 12; vy--; }
    while (vm > 12) { vm -= 12; vy++; }
    char mtitle[40];
    int p = 0;
    for (const char *q = settings_month_name(vm); *q && p < 30; q++) mtitle[p++] = *q;
    mtitle[p++] = ' ';
    p = append_num(mtitle, p, (int)sizeof mtitle, vy);
    mtitle[p] = '\0';
    gfx_text_ui(x + 18, y + (AL_SHIFT + 292), "<", C_INK);
    gfx_text_ui(x + CAL_W - 30, y + (AL_SHIFT + 292), ">", C_INK);
    gfx_text_ui_bold(x + (CAL_W - gfx_text_ui_width(mtitle)) / 2,
                     y + (AL_SHIFT + 292), mtitle, C_INK);

    for (int c = 0; c < 7; c++) {
        int wd = settings_first_day() ? c : (c + 1) % 7; /* rtc: 0=dimanche */
        char lab[3];
        lab[0] = settings_day_name(wd)[0];
        if (lab[0] >= 'a' && lab[0] <= 'z') lab[0] = (char)(lab[0] - 32);
        int li = 1;
        if (!settings_lang()) {
            const char *src = settings_day_name(wd);
            if (src[1]) { char c2 = src[1]; if (c2 >= 'a' && c2 <= 'z') c2 = (char)(c2 - 32); lab[li++] = c2; }
        }
        lab[li] = '\0';
        gfx_text_ui(gx + c * CAL_CELL +
                     (CAL_CELL - gfx_text_ui_width(lab)) / 2,
                 y + (AL_SHIFT + 306), lab, C_MUTED);
    }

    int days = rtc_month_days(vy, vm);
    int col = cal_col(vy, vm, 1);
    for (int day = 1; day <= days; day++) {
        int idx = col + day - 1;
        int cx = gx + (idx % 7) * CAL_CELL;
        int cy = y + (AL_SHIFT + 322) + (idx / 7) * CAL_ROW;

        if (vm == mo && vy == year && day == d) {
            gfx_round_rect(cx + 3, cy + 2, CAL_CELL - 6, 27, 4, C_ACCENT_DEEP);
            gfx_round_rect(cx + 4, cy + 3, CAL_CELL - 8, 25, 3, C_ACCENT);
        }

        char num[3];
        int nn = append_num(num, 0, (int)sizeof num, day);
        num[nn] = '\0';
        gfx_text_ui(cx + (CAL_CELL - gfx_text_ui_width(num)) / 2, cy + 8, num,
                 (vm == mo && vy == year && day == d) ? C_WHITE : C_INK);
    }
}

/* --- file / folder Properties modal ----------------------------------- */
static int desk_props_ci_suffix(const char *s, const char *suffix)
{
    int n = 0, m = 0;
    while (s[n]) n++;
    while (suffix[m]) m++;
    if (m > n) return 0;
    for (int i = 0; i < m; i++) {
        char a = s[n - m + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static void desk_props_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void desk_props_format_date(uint64_t mt, char *out, int cap)
{
    if (cap < 2) return;
    if (mt == 0) { desk_props_copy(out, cap, "-"); return; }
    unsigned days = (unsigned)(mt / 86400ULL);
    unsigned z = days + 719468;
    unsigned era = z / 146097;
    unsigned doe = z - era * 146097;
    unsigned yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
    unsigned y = yoe + era * 400;
    unsigned doy = doe - (365*yoe + yoe/4 - yoe/100);
    unsigned mp = (5*doy + 2)/153;
    unsigned d = doy - (153*mp + 2)/5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    char buf[24]; int bi = 0;
    char tmp[12]; int ti = 0; unsigned t = d;
    if (t == 0) tmp[ti++] = '0';
    while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; }
    while (ti > 0) buf[bi++] = tmp[--ti];
    buf[bi++] = '/';
    ti = 0; t = m;
    if (t == 0) tmp[ti++] = '0';
    while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; }
    while (ti > 0) buf[bi++] = tmp[--ti];
    buf[bi++] = '/';
    ti = 0; t = y;
    if (t == 0) tmp[ti++] = '0';
    while (t > 0) { tmp[ti++] = (char)('0' + t % 10); t /= 10; }
    while (ti > 0) buf[bi++] = tmp[--ti];
    buf[bi] = '\0';
    desk_props_copy(out, cap, buf);
}

static void desk_props_open_path(const char *path)
{
    if (!path || !path[0] || !vfs_exists(path)) {
        serial_write("wm: properties not found\n");
        return;
    }
    desk_props_copy(desk_props_path, (int)sizeof desk_props_path, path);
    const char *base = path;
    for (const char *q = path; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
    desk_props_copy(desk_props_name, (int)sizeof desk_props_name, base[0] ? base : path);
    desk_props_copy(desk_props_parent, (int)sizeof desk_props_parent, path);
    for (int i = (int)strlen(desk_props_parent) - 1; i >= 0; i--) {
        if (desk_props_parent[i] == '/' || desk_props_parent[i] == '\\') {
            if (i == 0) desk_props_parent[1] = '\0';
            else desk_props_parent[i] = '\0';
            break;
        }
    }
    desk_props_dir = (vfs_isdir(path) == 1) ? 1 : 0;
    desk_props_writable = vfs_writable(path);
    desk_props_size = 0;
    if (!desk_props_dir) {
        int64_t fd = vfs_open(path);
        if (fd >= 0) { int64_t sz = vfs_size(fd); if (sz > 0) desk_props_size = (unsigned long long)sz; vfs_close(fd); }
    }
    desk_props_items = 0;
    desk_props_total = 0;
    if (desk_props_dir) {
        char prefix[128]; desk_props_copy(prefix, (int)sizeof prefix, path);
        int plen = (int)strlen(prefix);
        if (plen > 0 && prefix[plen-1] != '/') { prefix[plen++] = '/'; prefix[plen] = '\0'; }
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
            const char *nm = de.name;
            if (nm[0] == '/') nm++;
            int ok = 1;
            for (int k = 0; k < plen; k++) if (nm[k] != prefix[k]) { ok = 0; break; }
            if (!ok) continue;
            const char *rest = nm + plen;
            if (rest[0] == '\0') continue;
            int nested = 0;
            for (const char *r = rest; *r; r++) if (*r == '/') { nested = 1; break; }
            if (nested) continue;
            desk_props_items++;
            desk_props_total += (unsigned long long)de.size;
        }
    }
    if (desk_props_dir) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Dossier de fichiers");
    else if (desk_props_ci_suffix(desk_props_name, ".exe")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Application");
    else if (desk_props_ci_suffix(desk_props_name, ".txt")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Document texte");
    else if (desk_props_ci_suffix(desk_props_name, ".md")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Document Markdown");
    else if (desk_props_ci_suffix(desk_props_name, ".csv")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Feuille de calcul CSV");
    else if (desk_props_ci_suffix(desk_props_name, ".pdf")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Document PDF");
    else if (desk_props_ci_suffix(desk_props_name, ".png") ||
             desk_props_ci_suffix(desk_props_name, ".bmp") ||
             desk_props_ci_suffix(desk_props_name, ".jpg")) desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Image");
    else desk_props_copy(desk_props_type, (int)sizeof desk_props_type, "Fichier");
    desk_props_format_date(vfs_mtime(path), desk_props_date, (int)sizeof desk_props_date);
    desk_props_tab = 0;
    desk_props_open = 1;
    painted_once = 0;
    serial_write("wm: desktop properties "); serial_write(desk_props_name); serial_write("\n");
    serial_write("props: general name="); serial_write(desk_props_name);
    serial_write(" type="); serial_write(desk_props_type);
    serial_write(" size="); serial_write_dec(desk_props_dir ? desk_props_total : desk_props_size);
    serial_write(" date="); serial_write(desk_props_date);
    serial_write(" tabs general details security\n");
}

static void desk_props_close(void)
{
    if (!desk_props_open) return;
    desk_props_open = 0;
    painted_once = 0;
    serial_write("wm: desktop properties closed\n");
}

static int desk_props_click(int mx, int my, int W, int H)
{
    if (!desk_props_open) return 0;
    int pw = 460, ph = 320;
    int px = (W - pw) / 2, py = (H - TASKBAR_H - ph) / 2;
    if (px < 4) px = 4;
    if (py < 4) py = 4;
    int by = py + ph - 44;
    int okx = px + pw - 112, cx = px + pw - 204;
    if (mx >= okx && mx < okx + 92 && my >= by && my < by + 28) {
        serial_write("wm: desktop properties ok\n");
        desk_props_close();
        return 1;
    }
    if (mx >= cx && mx < cx + 84 && my >= by && my < by + 28) {
        serial_write("wm: desktop properties cancel\n");
        desk_props_close();
        return 1;
    }
    if (mx >= px && mx < px + pw && my >= py && my < py + ph &&
        my >= py + 46 && my < py + 72 && mx >= px + 18 && mx < px + 18 + 3 * 122) {
        int tab = (mx - (px + 18)) / 122;
        if (tab >= 0 && tab < 3) {
            desk_props_tab = tab;
            painted_once = 0;
            serial_write("wm: desktop properties tab ");
            serial_write(tab == 0 ? "general" : tab == 1 ? "details" : "security");
            serial_write("\n");
            return 1;
        }
    }
    desk_props_close();
    return 1;
}

static void draw_desk_props(int W, int H)
{
    int pw = 460, ph = 320;
    int px = (W - pw) / 2, py = (H - TASKBAR_H - ph) / 2;
    if (px < 4) px = 4;
    if (py < 4) py = 4;
    gfx_blend_rect(0, 0, W, H, C_BLACK, 70);
    gfx_blend_rect(px + 6, py + 8, pw, ph, C_BLACK, A_SHADOW);
    gfx_round_rect(px, py, pw, ph, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(px + 1, py + 1, pw - 2, ph - 2, WIN_RADIUS - 1, C_BODY);
    gfx_blit_argb(wc_icon_pixels(desk_props_dir ? WC_ICON_FOLDER : WC_ICON_FILE_GENERIC, 24),
                  24, px + 18, py + 12);
    gfx_text_ui_bold(px + 50, py + 16, tr("proprietes"), C_INK);
    static const char *const tabs[3] = { "Général", "Détails", "Sécurité" };
    for (int t = 0; t < 3; t++) {
        int tx = px + 18 + t * 122, ty = py + 46;
        int on = (desk_props_tab == t);
        gfx_round_rect(tx, ty, 116, 24, 4, on ? C_ACCENT_DEEP : gfx_rgb(0xF2, 0xF2, 0xF2));
        gfx_frame(tx, ty, 116, 24, C_CHROME_EDGE);
        gfx_text_ui(tx + (116 - gfx_text_ui_width(tabs[t])) / 2, ty + 5, tabs[t],
                    on ? C_WHITE : C_INK);
    }
    int ry = py + 82;
    char sz[48]; int sn = 0;
    unsigned long long amount = desk_props_dir ? desk_props_total : desk_props_size;
    char tmp[24]; int ti = 0;
    if (amount == 0) tmp[ti++] = '0';
    while (amount > 0) { tmp[ti++] = (char)('0' + amount % 10); amount /= 10; }
    while (ti > 0) sz[sn++] = tmp[--ti];
    const char *unit = " octets";
    for (int i = 0; unit[i]; i++) sz[sn++] = unit[i];
    sz[sn] = '\0';
    if (desk_props_tab == 0) {
        gfx_text_ui(px + 20, ry, "Nom", C_MUTED);
        gfx_text_ui_ellipsis(px + 140, ry, desk_props_name, pw - 160, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Type", C_MUTED);
        gfx_text_ui_ellipsis(px + 140, ry, desk_props_type, pw - 160, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Emplacement", C_MUTED);
        gfx_text_ui_ellipsis(px + 140, ry, desk_props_parent, pw - 160, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Taille", C_MUTED);
        gfx_text_ui(px + 140, ry, sz, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Date", C_MUTED);
        gfx_text_ui(px + 140, ry, desk_props_date, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Attributs", C_MUTED);
        gfx_text_ui(px + 140, ry, desk_props_writable ? "Lecture/écriture" : "Lecture seule", C_INK);
    } else if (desk_props_tab == 1) {
        gfx_text_ui(px + 20, ry, "Type", C_MUTED);
        gfx_text_ui(px + 140, ry, desk_props_type, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Taille", C_MUTED);
        gfx_text_ui(px + 140, ry, sz, C_INK);
        ry += 25;
        if (desk_props_dir) {
            char cnt[32]; int n = 0; char t2[16]; int t = 0; int v = desk_props_items;
            if (v == 0) t2[t++] = '0';
            while (v > 0) { t2[t++] = (char)('0' + v % 10); v /= 10; }
            while (t > 0) cnt[n++] = t2[--t];
            const char *u = " elements"; for (int i = 0; u[i]; i++) cnt[n++] = u[i];
            cnt[n] = '\0';
            gfx_text_ui(px + 20, ry, "Éléments", C_MUTED);
            gfx_text_ui(px + 140, ry, cnt, C_INK);
            ry += 25;
        }
        gfx_text_ui(px + 20, ry, "Date", C_MUTED);
        gfx_text_ui(px + 140, ry, desk_props_date, C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Chemin", C_MUTED);
        gfx_text_ui_ellipsis(px + 140, ry, desk_props_path, pw - 160, C_INK);
    } else {
        gfx_text_ui(px + 20, ry, "Propriétaire", C_MUTED);
        gfx_text_ui(px + 140, ry, settings_account_name(), C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Accès", C_MUTED);
        gfx_text_ui(px + 140, ry, desk_props_writable ? "Lecture et écriture" : "Lecture seule", C_INK);
        ry += 25;
        gfx_text_ui(px + 20, ry, "Chemin", C_MUTED);
        gfx_text_ui_ellipsis(px + 140, ry, desk_props_path, pw - 160, C_INK);
    }
    gfx_round_rect(px + pw - 112, py + ph - 44, 92, 28, 4, C_ACCENT);
    gfx_text_ui(px + pw - 112 + (92 - gfx_text_ui_width("OK")) / 2,
                py + ph - 36, "OK", C_WHITE);
    gfx_round_rect(px + pw - 204, py + ph - 44, 84, 28, 4, C_BODY);
    gfx_frame(px + pw - 204, py + ph - 44, 84, 28, C_CHROME_EDGE);
    gfx_text_ui(px + pw - 204 + (84 - gfx_text_ui_width(tr("cancel"))) / 2,
                py + ph - 36, tr("cancel"), C_INK);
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

enum { CTX_DESKTOP, CTX_TITLE, CTX_ICON, CTX_TASKBAR, CTX_DESKTOP_FILE, CTX_TEXT, CTX_TERM };

static int ctx_open, prev_ctx_open;
static int ctx_kind, ctx_win, ctx_icon, ctx_desktop_file;
/* Application menu (F10 / Alt tap) and keyboard Move/Size from the window
 * system menu. Both are WM overlays tied to one window. */
static int appmenu_open, appmenu_win, appmenu_sel;
static int sysmenu_mode;      /* 0 none, 1 Deplacer, 2 Taille */
static int sysmenu_win;
static int sysmenu_ox, sysmenu_oy, sysmenu_ow, sysmenu_oh, sysmenu_osnap, sysmenu_omax;
static int ctx_x, ctx_y;
static int ctx_sub;   /* -1 closed, 0 Affichage, 1 Trier par, 2 Nouveau */
static int ctx_sel = -1;      /* ligne selectionnee au clavier (fleches) */
static int ctx_sub_sel = -1;  /* ligne selectionnee dans le sous-menu */
static int ctx_kbd;           /* 1 quand la selection vient du clavier */
static int desk_openwith;     /* choix d'application "Ouvrir avec" */
static char desk_openwith_path[128];
static int desk_openwith_sel;
static int desk_openwith_always; /* case "Toujours utiliser cette application" */
static int desk_openwith_source; /* 0 Explorateur, 1 Bureau */
static int desk_openwith_list[5];
static int desk_openwith_count;
static int desk_msg_open;         /* boite de message modale (fichier absent/illisible) */
static char desk_msg_title[48];
static char desk_msg_text[160];

/* Closing is idempotent, for the same reason the calendar's is: a shortcut
 * that dismisses a menu which is not open must not invent a log line. */
static void ctx_close(void)
{
    if (!ctx_open)
        return;
    ctx_open = 0;
    ctx_sub = -1;
    ctx_sel = -1;
    ctx_sub_sel = -1;
    ctx_kbd = 0;
    klog("wm: context menu closed");
}

static int ctx_rows(void)
{
    if (ctx_kind == CTX_TEXT)
        return 4;
    if (ctx_kind == CTX_TERM)
        return 8;
    if (ctx_kind == CTX_ICON)
        return (ctx_icon >= 0 && icons[ctx_icon].win == WIN_TRASH) ? 2 : 4;
    if (ctx_kind == CTX_DESKTOP_FILE)
        return 8;
    if (ctx_kind == CTX_DESKTOP)
        return 10;
    if (ctx_kind == CTX_TASKBAR)
        return 6;
    if (ctx_kind == CTX_TITLE)
        return 6;
    return 5;
}

static int ctx_height(void)
{
    return ctx_rows() * CTX_ROW + CTX_PAD * 2;
}

static const char *ctx_label(int row)
{
    if (ctx_kind == CTX_TEXT) {
        switch (row) {
        case 0: return tr("Couper");
        case 1: return tr("Copier");
        case 2: return tr("Coller");
        default: return tr("Tout sélectionner");
        }
    }
    if (ctx_kind == CTX_TERM) {
        switch (row) {
        case 0: return tr("term_ctx_new_tab");
        case 1: return tr("term_ctx_close_tab");
        case 2: return tr("term_ctx_copy");
        case 3: return tr("term_ctx_paste");
        case 4: return tr("term_ctx_split");
        case 5: return tr("term_ctx_select_all");
        case 6: return tr("term_ctx_clear");
        default: return tr("term_ctx_close_window");
        }
    }
    if (ctx_kind == CTX_ICON) {
        if (icons[ctx_icon].win == WIN_TRASH) {
            switch (row) {
            case 0: return tr("open");
            default: return tr("vider_la_corbeille");
            }
        }
        switch (row) {
        case 0: return tr("open");
        case 1: return tr("rename");
        case 2: return tr("delete");
        default: return tr("proprietes");
        }
    }
    if (ctx_kind == CTX_DESKTOP_FILE) {
        switch (row) {
        case 0: return tr("open");
        case 1: return tr("open_with");
        case 2: return tr("rename");
        case 3: return tr("copy");
        case 4: return tr("cut");
        case 5: return tr("paste");
        case 6: return tr("delete");
        default: return tr("proprietes");
        }
    }
    if (ctx_kind == CTX_TASKBAR) {
        switch (row) {
        case 0: return tr("Gérer les fenêtres");
        case 1: return tr("Paramètres de la barre des tâches");
        case 2: return tr("taskmgr");
        case 3: return tr("show_desktop");
        case 4: return tr("Afficher côte à côte");
        default: return tr("Empiler les fenêtres");
        }
    }
    if (ctx_kind == CTX_TITLE) {
        switch (row) {
        case 0: return tr("Restaurer");
        case 1: return tr("Déplacer");
        case 2: return tr("Taille");
        case 3: return tr("reduire");
        case 4: return tr("Agrandir");
        default: return tr("Fermer");
        }
    }

    switch (row) {
    case 0: return tr("view");
    case 1: return tr("ctx_sort_by");
    case 2: return tr("refresh");
    case 3: return tr("ctx_new");
    case 4: return tr("new_folder");
    case 5: return tr("paste");
    case 6: return tr("parametres_daffichage");
    case 7: return tr("ctx_personalize");
    case 8: return tr("ctx_open_terminal");
    case 9: return tr("proprietes");
    default: return "";
    }
}

/* Sous-menu "Gerer les fenetres" de la barre des taches : la liste des
 * fenetres ouvertes, de face a fond, figee a l'ouverture du sous-menu. */
static int ctx_sub_win[8];
static int ctx_sub_win_n = 0;

static int ctx_open_windows_n(void)
{
    int n = 0;
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open) n++;
    return n;
}

/* Entrees grisees : elles restent visibles mais ne font rien. */
static int ctx_row_disabled(int row)
{
    if (ctx_kind == CTX_DESKTOP)
        return row == 5 && fileclip_count() <= 0;
    if (ctx_kind == CTX_DESKTOP_FILE)
        return row == 5 && fileclip_count() <= 0;
    if (ctx_kind == CTX_ICON)
        return row == 1 && icons[ctx_icon].win == WIN_TRASH && trash_count() == 0;
    if (ctx_kind == CTX_TASKBAR) {
        int n = ctx_open_windows_n();
        if (row == 0) return n <= 0;
        if (row == 4 || row == 5) return n < 2;
        return 0;
    }
    return 0;
}

static int ctx_tb_sub_open(void)
{
    ctx_sub_win_n = 0;
    for (int i = WIN_TOTAL - 1; i >= 0 && ctx_sub_win_n < 8; i--) {
        int w = order[i];
        if (w < 0 || w >= WIN_TOTAL || !wins[w].open) continue;
        ctx_sub_win[ctx_sub_win_n++] = w;
    }
    if (ctx_sub_win_n <= 0) return 0;
    ctx_sub = 3;
    ctx_sub_sel = 0;
    klog("wm: taskbar windows submenu %d", ctx_sub_win_n);
    return 1;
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
/* Le menu contextuel bureau ouvert : le clavier y envoie les fleches. */
int desktop_ctx_menu_open(void)
{
    return ctx_open || quicklink_open || tb_ctx_open || appmenu_open || sysmenu_mode != 0;
}

static void ctx_place(int mx, int my, int W, int H)
{
    int h = ctx_height();
    ctx_sel = -1;
    ctx_sub_sel = -1;
    ctx_kbd = 0;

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

/* Windows 11 submenus of the desktop context menu. The geometry is shared by
 * the painter and the hit test so a click can never land on another row. */
#define CTX_SUB_W 196
static int ctx_sub_count(void)
{
    if (ctx_sub == 3)
        return ctx_kind == CTX_TASKBAR ? ctx_sub_win_n : 0;
    if (ctx_sub < 0 || ctx_sub > 2)
        return 0;
    return ctx_sub == 2 ? 2 : 4;
}

static const char *ctx_sub_label(int i)
{
    if (ctx_sub == 3) {
        int w = (i >= 0 && i < ctx_sub_win_n) ? ctx_sub_win[i] : -1;
        if (w >= 0 && w < WIN_TOTAL && wins[w].title && wins[w].title[0])
            return wins[w].title;
        return "";
    }
    if (ctx_sub == 0) {
        switch (i) {
        case 0: return tr("ctx_small_icons");
        case 1: return tr("ctx_medium_icons");
        case 2: return tr("ctx_large_icons");
        default: return tr("ctx_align_grid");
        }
    }
    if (ctx_sub == 1) {
        switch (i) {
        case 0: return tr("ctx_sort_name");
        case 1: return tr("ctx_sort_date");
        case 2: return tr("ctx_sort_type");
        default: return tr("ctx_sort_size");
        }
    }
    return i == 0 ? tr("folder_item") : tr("text_document");
}

static void ctx_sub_rect(int W, int H, int *sx, int *sy)
{
    int n = ctx_sub_count();
    int sw = CTX_SUB_W;
    int sh = n * CTX_ROW + CTX_PAD * 2;
    int parent_row = ctx_sub == 0 ? 0 : (ctx_sub == 1 ? 1 : (ctx_sub == 2 ? 3 : 1));
    int x = ctx_x + CTX_W - 2;
    if (x + sw > W - 4)
        x = ctx_x - sw + 2;
    if (x < 4)
        x = 4;
    int y = ctx_y + CTX_PAD + parent_row * CTX_ROW - 2;
    if (y + sh > H - TASKBAR_H - 4)
        y = H - TASKBAR_H - 4 - sh;
    if (y < 4)
        y = 4;
    *sx = x;
    *sy = y;
}

static int ctx_sub_item_at(int mx, int my, int W, int H)
{
    if ((ctx_kind != CTX_DESKTOP && ctx_kind != CTX_TASKBAR) || ctx_sub < 0)
        return -1;
    int sx, sy;
    ctx_sub_rect(W, H, &sx, &sy);
    int n = ctx_sub_count();
    if (mx < sx || mx >= sx + CTX_SUB_W ||
        my < sy + CTX_PAD || my >= sy + CTX_PAD + n * CTX_ROW)
        return -1;
    int item = (my - sy - CTX_PAD) / CTX_ROW;
    if (item < 0 || item >= n)
        return -1;
    return item;
}

/* One wallpaper rule, two entry points (Ctrl+Alt+W and the desktop menu), so
 * the picture a shortcut shows and the picture a click shows cannot differ. */
static void cycle_wallpaper(int W, int H)
{
    int next = wall_style == 3 ? 1 : wall_style + 1;
    wall_set(next, W, H);
    settings_store_wall(next);
}

static void notif_push(const char *t, const char *x, int icon);

static void desk_build_path(const char *name, char *out, int cap)
{
    int n = 0;
    const char *pre = "/Bureau/";
    for (int q = 0; pre[q] && n < cap - 1; q++) out[n++] = pre[q];
    for (int q = 0; name[q] && n < cap - 1; q++) out[n++] = name[q];
    out[n] = '\0';
}

static void desk_file_info(int idx, unsigned *size, uint64_t *mtime, int *isdir)
{
    char path[128];
    desk_build_path(desktop_files[idx].name, path, (int)sizeof path);
    *size = 0;
    *mtime = vfs_mtime(path);
    *isdir = desktop_files[idx].is_dir;
    if (!desktop_files[idx].is_dir) {
        int64_t fd = vfs_open(path);
        if (fd >= 0) {
            int64_t sz = vfs_size(fd);
            if (sz > 0) *size = (unsigned)sz;
            vfs_close(fd);
        }
    }
}

static int desk_ci_cmp(const char *a, const char *b)
{
    int i = 0;
    for (;;) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return (unsigned char)ca < (unsigned char)cb ? -1 : 1;
        if (ca == '\0') return 0;
        i++;
    }
}

static const char *desk_ext_of(const char *name)
{
    const char *dot = NULL;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    return dot ? dot + 1 : "";
}

static void desk_log_file_order(void)
{
    serial_write("desk: order");
    for (int i = 0; i < desktop_file_count; i++) {
        serial_write(" ");
        serial_write(desktop_files[i].name);
    }
    serial_write("\n");
}

/* Sort the files of /Bureau by 1 name, 2 type, 3 date, 4 size; folders stay
 * first, then each file is snapped back onto the desktop grid and its new
 * position is persisted in /desktop.ini. */
static void desk_sort_files(int mode)
{
    for (int i = 0; i < desktop_file_count; i++) {
        for (int j = i + 1; j < desktop_file_count; j++) {
            int swap = 0;
            if (desktop_files[i].is_dir != desktop_files[j].is_dir)
                swap = desktop_files[j].is_dir > desktop_files[i].is_dir;
            else {
                int cmp = 0;
                if (mode == 1) {
                    cmp = desk_ci_cmp(desktop_files[i].name, desktop_files[j].name);
                } else if (mode == 2) {
                    cmp = desk_ci_cmp(desk_ext_of(desktop_files[i].name),
                                      desk_ext_of(desktop_files[j].name));
                    if (cmp == 0) cmp = desk_ci_cmp(desktop_files[i].name, desktop_files[j].name);
                } else if (mode == 3) {
                    char pi[128], pj[128];
                    desk_build_path(desktop_files[i].name, pi, (int)sizeof pi);
                    desk_build_path(desktop_files[j].name, pj, (int)sizeof pj);
                    uint64_t ti = vfs_mtime(pi), tj = vfs_mtime(pj);
                    if (ti < tj) cmp = -1;
                    else if (ti > tj) cmp = 1;
                    if (cmp == 0) cmp = desk_ci_cmp(desktop_files[i].name, desktop_files[j].name);
                } else {
                    unsigned si = 0, sj = 0; uint64_t ti = 0, tj = 0; int di = 0, dj = 0;
                    desk_file_info(i, &si, &ti, &di);
                    desk_file_info(j, &sj, &tj, &dj);
                    if (si < sj) cmp = -1;
                    else if (si > sj) cmp = 1;
                    if (cmp == 0) cmp = desk_ci_cmp(desktop_files[i].name, desktop_files[j].name);
                }
                swap = cmp > 0;
            }
            if (swap) {
                __typeof__(desktop_files[0]) t = desktop_files[i];
                desktop_files[i] = desktop_files[j];
                desktop_files[j] = t;
            }
        }
    }
    for (int i = 0; i < desktop_file_count; i++) {
        int slot = i;
        desktop_files[i].x = 108 + (slot / 4) * 80;
        desktop_files[i].y = 28 + (slot % 4) * 80;
        desktop_files[i].has_pos = 1;
        desk_save_file_pos(i);
        serial_write("desk: file ");
        serial_write(desktop_files[i].name);
        serial_write(" at ");
        serial_write_dec((uint64_t)desktop_files[i].x);
        serial_write(",");
        serial_write_dec((uint64_t)desktop_files[i].y);
        serial_write("\n");
    }
    desk_log_file_order();
}

static void desk_align_all(int W, int H)
{
    int gx = 28, gy = 28;
    int n = (int)(sizeof icons / sizeof icons[0]);
    for (int i = 0; i < n; i++) {
        if (icon_removed[i]) continue;
        icons[i].x = gx;
        icons[i].y = gy;
        gy += 80;
        if (gy > H - TASKBAR_H - ICON_H) { gy = 28; gx += 88; }
    }
    desktop_persist_layout();
    for (int i = 0; i < desktop_file_count; i++) {
        int slot = i;
        desktop_files[i].x = 108 + (slot / 4) * 80;
        desktop_files[i].y = 28 + (slot % 4) * 80;
        desktop_files[i].has_pos = 1;
        desk_save_file_pos(i);
        serial_write("desk: align ");
        serial_write(desktop_files[i].name);
        serial_write(" at ");
        serial_write_dec((uint64_t)desktop_files[i].x);
        serial_write(",");
        serial_write_dec((uint64_t)desktop_files[i].y);
        serial_write("\n");
    }
    (void)W;
    painted_once = 0;
}

static void ctx_act_legacy(int row, int W, int H)
{
    int kind = ctx_kind;
    int id = ctx_win;

    ctx_close();

    if (kind == CTX_DESKTOP) {
        if (row == 9 && fileclip_count() <= 0) { painted_once = 0; return; }
        if (row == 0) {
            desktop_scan_bureau();
            desktop_load_layout();
            painted_once = 0;
            serial_write("wm: desktop refreshed\n");
        } else if (row == 1) {
            /* Aligner sur la grille: shell icons and Bureau files. */
            desk_align_all(W, H);
            serial_write("wm: desktop aligned\n");
            serial_write("desk: aligned ");
            serial_write_dec((uint64_t)desktop_file_count);
            serial_write("\n");
        } else if (row == 8) {
            /* Trier par nom: alphabetical order, reorder in grid. */
            desktop_sort_mode = 1;
            int n = sizeof icons / sizeof icons[0];
            for (int a = 0; a < n; a++) {
                for (int b = a + 1; b < n; b++) {
                    if (icon_removed[a] || icon_removed[b]) continue;
                    int swap = 0;
                    if (strcmp(icon_show_label(a), icon_show_label(b)) > 0) swap = 1;
                    if (swap) {
                        struct { int x, y; char label[32]; int win, link; } tmp;
                        tmp.x = icons[a].x; tmp.y = icons[a].y;
                        for (int k = 0; k < 32; k++) tmp.label[k] = icons[a].label[k];
                        tmp.win = icons[a].win; tmp.link = icons[a].link;
                        icons[a].x = icons[b].x; icons[a].y = icons[b].y;
                        for (int k = 0; k < 32; k++) icons[a].label[k] = icons[b].label[k];
                        icons[a].win = icons[b].win; icons[a].link = icons[b].link;
                        icons[b].x = tmp.x; icons[b].y = tmp.y;
                        for (int k = 0; k < 32; k++) icons[b].label[k] = tmp.label[k];
                        icons[b].win = tmp.win; icons[b].link = tmp.link;
                    }
                }
            }
            /* snap to grid */
            int gx = 28, gy = 28;
            for (int i = 0; i < n; i++) {
                if (icon_removed[i]) continue;
                icons[i].x = gx;
                icons[i].y = gy;
                gy += 80;
                if (gy > 400) { gy = 28; gx += 88; }
            }
            painted_once = 0;
            serial_write("wm: desktop sorted\n");
            serial_write("wm: desktop sort by name\n");
            desk_sort_files(1);
            desktop_persist_layout();
            serial_write("desktop: icons aligned\n");
            painted_once = 0;
        } else if (row == 10 || row == 11 || row == 12) {
            int mode = row == 10 ? 2 : (row == 11 ? 3 : 4);
            desk_sort_files(mode);
            serial_write("wm: desktop sorted\n");
            serial_write("wm: desktop sort by ");
            serial_write(mode == 2 ? "type" : (mode == 3 ? "date" : "size"));
            serial_write("\n");
            painted_once = 0;
        } else if (row == 13 || row == 14 || row == 15) {
            desktop_set_icon_size(row - 13);
        } else if (row == 2) {
            vfs_mkdir("/Bureau");
            char name[64];
            /* unique name */
            int attempt = 0;
            for (;;) {
                int ni = 0;
                const char *base = tr("new_folder");
                for (int q = 0; base[q]; q++) name[ni++] = base[q];
                if (attempt > 0) {
                    name[ni++] = ' '; name[ni++] = '(';
                    char t[8]; int ti = 0; int v = attempt + 1;
                    if (v == 0) t[ti++] = '0'; else { while (v) { t[ti++] = '0' + v % 10; v /= 10; } }
                    while (ti > 0) name[ni++] = t[--ti];
                    name[ni++] = ')';
                }
                name[ni] = '\0';
                char path[128]; int pi = 0;
                const char *root = "/Bureau/";
                for (int q = 0; root[q]; q++) path[pi++] = root[q];
                for (int q = 0; name[q] && pi < 120; q++) path[pi++] = name[q];
                path[pi] = '\0';
                if (vfs_open(path) < 0) {
                    vfs_mkdir(path);
                    break;
                }
                attempt++;
            }
            desktop_scan_bureau();
            /* find index */
            for (int i = 0; i < desktop_file_count; i++) {
                if (strcmp(desktop_files[i].name, name) == 0) {
                    desktop_file_renaming = 1;
                    desktop_file_rename_fresh = 1;
                    desktop_file_rename_idx = i;
                    int k = 0;
                    while (name[k] && k < 63) { desktop_file_rename_buf[k] = name[k]; k++; }
                    desktop_file_rename_buf[k] = '\0';
                    desktop_file_rename_len = k;
                    sel_desktop_file = i;
                    break;
                }
            }
            serial_write("wm: desktop new folder\n");
        } else if (row == 3) {
            desktop_set_icon_size((desktop_icon_size + 1) % 3);
            serial_write("wm: desktop display size\n");
        } else if (row == 9) {
            /* Coller : same engine and clipboard as the Explorer. */
            if (fileclip_count() <= 0) return;
            if (fileclip_paste("/Bureau", 0) == 0) {
                serial_write("desk: paste\n");
                painted_once = 0;
            }
        } else if (row == 4) {
            for (int w = 0; w < WIN_TOTAL; w++)
                if (wins[w].kind == WIN_SETTINGS) { wins[w].open = 1; wins[w].min = 0; raise_window(w); }
            settings_open_page(1);
            serial_write("wm: desktop display settings\n");
        } else if (row == 5) {
            open_fixed(WIN_CONTROL);
            controlwin_open();
            serial_write("wm: desktop control opened\n");
        } else if (row == 6) {
            open_fixed(WIN_REGEDIT);
            regedit_open();
            serial_write("wm: desktop regedit opened\n");
        } else if (row == 7) {
            vfs_mkdir("/Bureau");
            char name[64];
            int attempt = 0;
            for (;;) {
                int ni = 0;
                const char *base = tr("new_text_document");
                for (int q = 0; base[q]; q++) name[ni++] = base[q];
                if (attempt > 0) {
                    name[ni++] = ' '; name[ni++] = '(';
                    char t[8]; int ti = 0; int v = attempt + 1;
                    if (v == 0) t[ti++] = '0'; else { while (v) { t[ti++] = '0' + v % 10; v /= 10; } }
                    while (ti > 0) name[ni++] = t[--ti];
                    name[ni++] = ')';
                }
                /* .txt */
                name[ni++] = '.'; name[ni++] = 't'; name[ni++] = 'x'; name[ni++] = 't';
                name[ni] = '\0';
                char path[128]; int pi = 0;
                const char *root = "/Bureau/";
                for (int q = 0; root[q]; q++) path[pi++] = root[q];
                for (int q = 0; name[q] && pi < 120; q++) path[pi++] = name[q];
                path[pi] = '\0';
                if (vfs_open(path) < 0) {
                    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
                    if (fd >= 0) { vfs_close(fd); desktop_open_note(path); }
                    break;
                }
                attempt++;
            }
            desktop_scan_bureau();
            for (int i = 0; i < desktop_file_count; i++) {
                if (strcmp(desktop_files[i].name, name) == 0) {
                    desktop_file_renaming = 1;
                    desktop_file_rename_fresh = 1;
                    desktop_file_rename_idx = i;
                    int k = 0;
                    while (name[k] && k < 63) { desktop_file_rename_buf[k] = name[k]; k++; }
                    desktop_file_rename_buf[k] = '\0';
                    desktop_file_rename_len = k;
                    sel_desktop_file = i;
                    break;
                }
            }
            serial_write("desk: file created\n");
            serial_write("wm: desktop new text file\n");
        }
        return;
    } else if (kind == CTX_TASKBAR) {
        if (row == 0) {
            desktop_open_taskmgr();
            klog("wm: taskbar task manager");
        } else if (row == 1) {
            open_fixed(WIN_SETTINGS);
            klog("wm: taskbar settings");
        } else if (row == 2) {
            for (int i = 0; i < WIN_TOTAL; i++)
                if (wins[i].open && !wins[i].min) wins[i].min = 1;
            klog("wm: taskbar show desktop");
        } else if (row == 3) {
            int n = 0, ids[WIN_TOTAL];
            for (int i = 0; i < WIN_TOTAL; i++) if (wins[i].open && !wins[i].min) ids[n++] = i;
            int cols = n > 1 ? 2 : 1;
            int rows = (n + cols - 1) / cols;
            int w = W / cols, h = (H - TASKBAR_H) / rows;
            for (int i = 0; i < n; i++) {
                int r = i / cols, c = i % cols;
                wins[ids[i]].x = c * w;
                wins[ids[i]].y = r * h;
                wins[ids[i]].w = w;
                wins[ids[i]].h = h;
                wins[ids[i]].max = 0; wins[ids[i]].snap = 0;
            }
            klog("wm: taskbar side by side");
        } else {
            int n = 0, ids[WIN_TOTAL];
            for (int i = 0; i < WIN_TOTAL; i++) if (wins[i].open && !wins[i].min) ids[n++] = i;
            for (int i = 0; i < n; i++) {
                wins[ids[i]].x = 40 + i * 24;
                wins[ids[i]].y = 40 + i * 24;
                wins[ids[i]].w = W - 120;
                wins[ids[i]].h = H - TASKBAR_H - 80;
                wins[ids[i]].max = 0; wins[ids[i]].snap = 0;
                raise_window(ids[i]);
            }
            klog("wm: taskbar stack");
        }
        painted_once = 0;
        return;
    } else if (kind == CTX_ICON) {
        int idx = ctx_icon;
        if (icons[idx].win == WIN_TRASH) {
            if (trashwin_open_window() == 0) return;
            if (row == 1) {
                serial_write("trashwin: opened from menu empty\n");
                tw_empty_open();
            } else {
                serial_write("wm: icon opened ");
                serial_write(icons[idx].label);
                serial_write("\n");
                serial_write("trashwin: opened from icon\n");
            }
            painted_once = 0;
            return;
        }
        if (row == 0) {
            if (shell_icon_is_installer(idx)) {
                open_installer_from_icon(idx);
                return;
            }
            if (desktop_open_icon_app(idx)) {
                serial_write("wm: icon opened ");
                serial_write(icons[idx].label);
                serial_write("\n");
                return;
            }
            /* Ouvrir */
            struct window *w = &wins[icons[idx].win];
            w->open = 1;
            w->min = 0;
            w->anim_min = 0;
            w->anim_open = anim_clock();
            w->paint_slide = ANIM_TRAVEL;
            raise_window(icons[idx].win);
            serial_write("wm: icon opened ");
            serial_write(icons[idx].label);
            serial_write("\n");
        } else if (row == 1) {
            /* Renommer: start rename input */
            icon_renaming = 1;
            icon_rename_idx = idx;
            const char *rlab = icon_show_label(idx);
            int i = 0;
            while (rlab[i] && i < 31) { icon_rename_buf[i] = rlab[i]; i++; }
            icon_rename_buf[i] = '\0';
            icon_rename_len = i;
            painted_once = 0;
            serial_write("wm: icon rename ");
            serial_write(rlab);
            serial_write("\n");
        } else if (row == 2) {
            icon_removed[idx] = 1;
            painted_once = 0;
            serial_write("wm: icone supprimee ");
            serial_write(icons[idx].label);
            serial_write("\n");
        } else {
            serial_write("wm: proprietes ");
            serial_write(icons[idx].label);
            serial_write("\n");
        }
        return;
    }

    if (kind == CTX_DESKTOP_FILE) {
        int idx = ctx_desktop_file;
        char path[128]; int pi = 0;
        const char *root = "/Bureau/";
        for (int q = 0; root[q]; q++) path[pi++] = root[q];
        for (int q = 0; desktop_files[idx].name[q] && pi < 120; q++) path[pi++] = desktop_files[idx].name[q];
        path[pi] = '\0';
        if (row == 0) {
            /* Ouvrir : un dossier s'ouvre dans l'Explorateur, un fichier avec
             * son association par defaut, comme le double-clic Windows 11. */
            if (desktop_files[idx].is_dir) {
                wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
                explorer_open_at(path);
            } else {
                desktop_open_file(path);
            }
            serial_write("wm: desktop file opened ");
            serial_write(desktop_files[idx].name);
            serial_write("\n");
        } else if (row == 1) {
            /* Ouvrir avec : choix d'application, comme dans l'Explorateur. */
            if (desktop_files[idx].is_dir) {
                wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
                explorer_open_at(path);
                serial_write("wm: desktop file opened ");
                serial_write(desktop_files[idx].name);
                serial_write("\n");
            } else {
                desktop_open_with_dialog(path, 1);
            }
        } else if (row == 2) {
            /* Renommer */
            desktop_file_renaming = 1;
            desktop_file_rename_fresh = 1;
            desktop_file_rename_idx = idx;
            int k = 0;
            while (desktop_files[idx].name[k] && k < 63) { desktop_file_rename_buf[k] = desktop_files[idx].name[k]; k++; }
            desktop_file_rename_buf[k] = '\0';
            desktop_file_rename_len = k;
            sel_desktop_file = idx;
            painted_once = 0;
            serial_write("wm: desktop file rename ");
            serial_write(desktop_files[idx].name);
            serial_write("\n");
        } else if (row == 3) {
            /* Copier */
            desk_fileclip_copy(0, idx);
        } else if (row == 4) {
            /* Couper */
            desk_fileclip_copy(1, idx);
        } else if (row == 5) {
            /* Coller : dans le dossier cible, ou sur le Bureau pour un
             * fichier, avec le meme moteur que l'Explorateur. */
            if (fileclip_count() > 0) {
                const char *dest = desktop_files[idx].is_dir ? path : "/Bureau";
                if (fileclip_paste(dest, 0) == 0) {
                    serial_write("wm: desktop file menu paste ");
                    serial_write(desktop_files[idx].name);
                    serial_write("\n");
                    serial_write("desk: paste\n");
                    painted_once = 0;
                }
            }
        } else if (row == 6) {
            /* Supprimer : passe par la Corbeille, comme Windows, pour que
             * Ctrl+Z puisse remettre le fichier sur le bureau. Toute la
             * selection multiple part quand le clic droit etait dedans. */
            desk_delete_selected(idx);
        } else {
            serial_write("wm: proprietes ");
            serial_write(desktop_files[idx].name);
            serial_write("\n");
            desk_props_open_path(path);
        }
        return;
    }

    struct window *w = &wins[id];
    if (row == 0) {
        /* Deplacer: arm a drag so the window follows the cursor. */
        drag_armed = 0;
        dragging = 1;
        drag_win = id;
        grab_dx = (w->w / 2);
        grab_dy = (TITLE_H / 2);
        w->x = mouse_x() - grab_dx;
        w->y = mouse_y() - grab_dy;
        clamp_to_desktop(w, W, H);
        klog("wm: window move started");
    } else if (row == 1) {
        /* Taille: arm a resize on the bottom-right corner. */
        snap_detach_for_resize(w);
        resizing = 1;
        resize_win = id;
        resize_mask = RS_RIGHT | RS_BOTTOM;
        klog("wm: window resize started");
    } else if (row == 2) {
        w->min = 1;
        w->anim_min = anim_clock();
        w->paint_close = 0;
        klog("wm: window minimised");
        serial_write("wm: min start tick ");
        serial_write_dec(w->anim_min);
        serial_write("\n");
    } else if (row == 3) {
        if (w->max) {
            set_maximised(w, 0, W, H);
        } else if (w->snap) {
            w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
            w->snap = SNAP_NONE;
            klog("wm: window restored");
        } else {
            set_maximised(w, 1, W, H);
        }
    } else {
        close_window(id);
    }
}

static void ctx_sub_act(int item, int W, int H)
{
    int sub = ctx_sub;
    if (sub == 0) {
        if (item == 0) ctx_act_legacy(13, W, H);
        else if (item == 1) ctx_act_legacy(14, W, H);
        else if (item == 2) ctx_act_legacy(15, W, H);
        else ctx_act_legacy(1, W, H);
    } else if (sub == 1) {
        if (item == 0) ctx_act_legacy(8, W, H);
        else if (item == 1) ctx_act_legacy(11, W, H);
        else if (item == 2) ctx_act_legacy(10, W, H);
        else ctx_act_legacy(12, W, H);
    } else if (sub == 2) {
        if (item == 0) ctx_act_legacy(2, W, H);
        else ctx_act_legacy(7, W, H);
    } else if (sub == 3) {
        int w = (item >= 0 && item < ctx_sub_win_n) ? ctx_sub_win[item] : -1;
        ctx_close();
        if (w >= 0 && w < WIN_TOTAL && wins[w].open) {
            if (wins[w].min) {
                wins[w].min = 0; wins[w].anim_min = 0;
                wins[w].anim_open = anim_clock(); wins[w].paint_slide = ANIM_TRAVEL;
            }
            raise_window(w);
            serial_write("wm: taskbar window pick ");
            serial_write(wins[w].title ? wins[w].title : "");
            serial_write("\n");
            klog("wm: taskbar window pick %s", wins[w].title ? wins[w].title : "");
        }
        painted_once = 0;
        return;
    } else {
        ctx_close();
    }
    painted_once = 0;
}

/* Keyboard Move/Size from the window system menu (Alt+Space): arrows move or
 * resize by 16 px, Entree commits and Echap puts the original rect back. */
static void sysmenu_begin(int id, int mode)
{
    if (id < 0 || id >= WIN_TOTAL || !wins[id].open)
        return;
    struct window *w = &wins[id];
    sysmenu_mode = mode;
    sysmenu_win = id;
    sysmenu_ox = w->x; sysmenu_oy = w->y;
    sysmenu_ow = w->w; sysmenu_oh = w->h;
    sysmenu_osnap = w->snap; sysmenu_omax = w->max;
    serial_write(mode == 1 ? "wm: system menu move start\n"
                           : "wm: system menu size start\n");
    klog(mode == 1 ? "wm: system menu move start"
                   : "wm: system menu size start");
    painted_once = 0;
}

static void sysmenu_end(int commit)
{
    if (!sysmenu_mode)
        return;
    int id = sysmenu_win;
    int mode = sysmenu_mode;
    if (!commit && id >= 0 && id < WIN_TOTAL && wins[id].open) {
        struct window *w = &wins[id];
        w->x = sysmenu_ox; w->y = sysmenu_oy;
        w->w = sysmenu_ow; w->h = sysmenu_oh;
        w->snap = sysmenu_osnap; w->max = sysmenu_omax;
    }
    sysmenu_mode = 0;
    if (mode == 1)
        serial_write(commit ? "wm: system menu move done\n"
                            : "wm: system menu move cancelled\n");
    else
        serial_write(commit ? "wm: system menu size done\n"
                            : "wm: system menu size cancelled\n");
    klog(mode == 1 ? (commit ? "wm: system menu move done"
                            : "wm: system menu move cancelled")
                   : (commit ? "wm: system menu size done"
                            : "wm: system menu size cancelled"));
    if (commit)
        desktop_persist_windows();
    painted_once = 0;
}

static void ctx_act(int row, int W, int H)
{
    if (ctx_row_disabled(row)) {
        painted_once = 0;
        return;
    }
    if (ctx_kind == CTX_TITLE) {
        int id = ctx_win;
        ctx_close();
        if (id < 0 || id >= WIN_TOTAL || !wins[id].open)
            return;
        struct window *w = &wins[id];
        if (row == 0) {
            if (w->max) {
                set_maximised(w, 0, W, H);
            } else if (w->snap != SNAP_NONE) {
                w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
                w->snap = SNAP_NONE;
                klog("wm: window restored");
            }
            serial_write("wm: system menu restore '");
            serial_write(w->title ? w->title : "");
            serial_write("'\n");
            serial_write("wm: title rect ");
            serial_write_dec((uint64_t)w->x);
            serial_write(",");
            serial_write_dec((uint64_t)w->y);
            serial_write(",");
            serial_write_dec((uint64_t)w->w);
            serial_write(",");
            serial_write_dec((uint64_t)w->h);
            serial_write("\n");
            klog("wm: system menu restore");
            painted_once = 0;
            return;
        }
        if (row == 1) { sysmenu_begin(id, 1); return; }
        if (row == 2) { sysmenu_begin(id, 2); return; }
        if (row == 3) {
            w->min = 1;
            w->anim_min = anim_clock();
            w->paint_close = 0;
            serial_write("wm: system menu minimise '");
            serial_write(w->title ? w->title : "");
            serial_write("'\n");
            klog("wm: system menu minimise");
            painted_once = 0;
            return;
        }
        if (row == 4) {
            if (!w->max)
                set_maximised(w, 1, W, H);
            serial_write("wm: system menu maximise '");
            serial_write(w->title ? w->title : "");
            serial_write("'\n");
            serial_write("wm: title rect ");
            serial_write_dec((uint64_t)w->x);
            serial_write(",");
            serial_write_dec((uint64_t)w->y);
            serial_write(",");
            serial_write_dec((uint64_t)w->w);
            serial_write(",");
            serial_write_dec((uint64_t)w->h);
            serial_write("\n");
            klog("wm: system menu maximise");
            painted_once = 0;
            return;
        }
        if (row == 5) {
            serial_write("wm: system menu close '");
            serial_write(w->title ? w->title : "");
            serial_write("'\n");
            klog("wm: system menu close");
            close_window(id);
            painted_once = 0;
            return;
        }
        painted_once = 0;
        return;
    }
    if (ctx_kind == CTX_TEXT) {
        int id = ctx_win;
        ctx_close();
        if (id >= 0 && id < WIN_TOTAL && (wins[id].kind == WIN_NOTE || wins[id].kind == WIN_WORDPAD)) {
            const char *appname = wins[id].kind == WIN_NOTE ? "notewin" : "wordpad";
            if (wins[id].kind == WIN_NOTE) notewin_ctx_action(row);
            else wordpad_ctx_action(row);
            serial_write("wm: text context action ");
            serial_write(appname);
            serial_write(" ");
            serial_write_dec((uint64_t)row);
            serial_write("\n");
        }
        painted_once = 0;
        return;
    }
    if (ctx_kind == CTX_TERM) {
        int id = ctx_win;
        ctx_close();
        serial_write("wm: terminal context action ");
        serial_write_dec((uint64_t)row);
        serial_write("\n");
        if (row == 0) shell_term_new_tab(0);
        else if (row == 1) shell_term_close_active();
        else if (row == 2) shell_term_copy();
        else if (row == 3) shell_key(22);
        else if (row == 4) shell_term_split_toggle();
        else if (row == 5) shell_term_select_all();
        else if (row == 6) shell_term_clear();
        else if (row == 7 && id >= 0 && id < WIN_TOTAL) close_window(id);
        painted_once = 0;
        return;
    }
    if (ctx_kind == CTX_DESKTOP) {
        if (row == 0) {
            ctx_sub = 0;
            klog("wm: desktop submenu affichage");
            painted_once = 0;
            return;
        }
        if (row == 1) {
            ctx_sub = 1;
            klog("wm: desktop submenu trier");
            painted_once = 0;
            return;
        }
        if (row == 2) {
            ctx_act_legacy(0, W, H);
            return;
        }
        if (row == 3) {
            ctx_sub = 2;
            klog("wm: desktop submenu nouveau");
            painted_once = 0;
            return;
        }
        if (row == 4) {
            ctx_act_legacy(2, W, H);
            return;
        }
        if (row == 5) {
            ctx_act_legacy(9, W, H);
            return;
        }
        if (row == 6) {
            ctx_close();
            for (int w = 0; w < WIN_TOTAL; w++)
                if (wins[w].kind == WIN_SETTINGS) { wins[w].open = 1; wins[w].min = 0; raise_window(w); }
            settings_open_page(6);
            serial_write("wm: desktop display settings\n");
            painted_once = 0;
            return;
        }
        if (row == 7) {
            ctx_close();
            for (int w = 0; w < WIN_TOTAL; w++)
                if (wins[w].kind == WIN_SETTINGS) { wins[w].open = 1; wins[w].min = 0; raise_window(w); }
            settings_open_page(1);
            serial_write("wm: desktop personalize\n");
            painted_once = 0;
            return;
        }
        if (row == 8) {
            ctx_close();
            desktop_open_terminal_at("");
            serial_write("wm: desktop open terminal\n");
            painted_once = 0;
            return;
        }
        if (row == 9) {
            ctx_close();
            desk_props_open_path("/Bureau");
            serial_write("wm: desktop properties\n");
            painted_once = 0;
            return;
        }
        return;
    }
    if (ctx_kind == CTX_TASKBAR) {
        if (row == 0) {
            if (ctx_tb_sub_open()) { painted_once = 0; return; }
            ctx_close();
            return;
        }
        if (row == 1) {
            ctx_close();
            int sw = -1;
            for (int w = 0; w < WIN_TOTAL; w++)
                if (wins[w].kind == WIN_SETTINGS) sw = w;
            if (sw >= 0) {
                wins[sw].open = 1; wins[sw].min = 0; raise_window(sw);
            } else {
                open_fixed(WIN_SETTINGS);
            }
            settings_open_page(1);
            serial_write("wm: taskbar settings\n");
            klog("wm: taskbar settings");
            painted_once = 0;
            return;
        }
        int legacy = row == 2 ? 0 : row - 1; /* 2 gestionnaire, 3 bureau, 4 cote a cote, 5 empiler */
        ctx_act_legacy(legacy, W, H);
        return;
    }
    ctx_act_legacy(row, W, H);
}

static void draw_ctx(int W, int H)
{
    int h = ctx_height();
    int hot = ctx_row_at(mouse_x(), mouse_y());
    if (hot < 0 && ctx_kbd) hot = ctx_sel;
    int active_sub = (ctx_kind == CTX_DESKTOP || ctx_kind == CTX_TASKBAR) ? ctx_sub : -1;

    gfx_shadow_round(ctx_x, ctx_y, CTX_W, h, WIN_RADIUS, 22, 7, 150);
    gfx_round_rect(ctx_x, ctx_y, CTX_W, h, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(ctx_x + 1, ctx_y + 1, CTX_W - 2, h - 2,
                   WIN_RADIUS - 1, C_BODY);

    if (ctx_kind == CTX_DESKTOP) {
        gfx_fill(ctx_x + 8, ctx_y + CTX_PAD + 5 * CTX_ROW - 1, CTX_W - 16, 1, C_CHROME_EDGE);
        gfx_fill(ctx_x + 8, ctx_y + CTX_PAD + 8 * CTX_ROW - 1, CTX_W - 16, 1, C_CHROME_EDGE);
    }
    if (ctx_kind == CTX_TASKBAR)
        gfx_fill(ctx_x + 8, ctx_y + CTX_PAD + 2 * CTX_ROW - 1, CTX_W - 16, 1, C_CHROME_EDGE);

    for (int i = 0; i < ctx_rows(); i++) {
        int ry = ctx_y + CTX_PAD + i * CTX_ROW;
        int row_open = ((ctx_kind == CTX_DESKTOP) &&
                        ((i == 0 && active_sub == 0) || (i == 1 && active_sub == 1) ||
                         (i == 3 && active_sub == 2))) ||
                       (ctx_kind == CTX_TASKBAR && i == 0 && active_sub == 3);
        if (i == hot || row_open)
            gfx_round_rect(ctx_x + 4, ry, CTX_W - 8, CTX_ROW - 2, 4, C_HOVER);
        uint32_t col = ctx_row_disabled(i) ? C_MUTED : C_INK;
        gfx_text_ui(ctx_x + 16, ry + 8, ctx_label(i), col);
        if (ctx_kind == CTX_DESKTOP_FILE && i == 0 && ctx_desktop_file >= 0 &&
            ctx_desktop_file < desktop_file_count && !desktop_files[ctx_desktop_file].is_dir) {
            char eb[8]; int eo = 0;
            const char *nm = desktop_files[ctx_desktop_file].name;
            const char *dt = 0;
            for (const char *q = nm; *q; q++) if (*q == '.') dt = q;
            if (dt) for (const char *q = dt + 1; *q && eo < 7; q++) {
                char c = *q; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); eb[eo++] = c;
            }
            eb[eo] = '\0';
            int da = explorer_assoc_effective(eb);
            if (da >= 0) gfx_text_ui_bold(ctx_x + 62, ry + 8, explorer_assoc_name(da), C_INK);
        }
        if ((ctx_kind == CTX_DESKTOP && (i == 0 || i == 1 || i == 3)) ||
            (ctx_kind == CTX_TASKBAR && i == 0))
            gfx_text_ui(ctx_x + CTX_W - 18, ry + 8, ">", C_MUTED);
    }

    if ((ctx_kind == CTX_DESKTOP || ctx_kind == CTX_TASKBAR) && ctx_sub >= 0) {
        int sx, sy;
        ctx_sub_rect(W, H, &sx, &sy);
        int n = ctx_sub_count();
        int sh = n * CTX_ROW + CTX_PAD * 2;
        int hover = ctx_sub_item_at(mouse_x(), mouse_y(), W, H);
        if (hover < 0 && ctx_kbd) hover = ctx_sub_sel;
        gfx_shadow_round(sx, sy, CTX_SUB_W, sh, WIN_RADIUS, 22, 7, 150);
        gfx_round_rect(sx, sy, CTX_SUB_W, sh, WIN_RADIUS, C_CHROME_EDGE);
        gfx_round_rect(sx + 1, sy + 1, CTX_SUB_W - 2, sh - 2, WIN_RADIUS - 1, C_BODY);
        for (int i = 0; i < n; i++) {
            int iy = sy + CTX_PAD + i * CTX_ROW;
            if (i == hover)
                gfx_round_rect(sx + 4, iy, CTX_SUB_W - 8, CTX_ROW - 2, 4, C_HOVER);
            gfx_text_ui(sx + 12, iy + 8, ctx_sub_label(i), C_INK);
            int active = 0;
            if (ctx_sub == 0 && i < 3) active = desktop_icon_size == i;
            else if (ctx_sub == 1) {
                int mode = i == 0 ? 1 : (i == 1 ? 3 : (i == 2 ? 2 : 4));
                active = desktop_sort_mode == mode;
            }
            if (active)
                gfx_text_ui(sx + CTX_SUB_W - 16, iy + 8, "•", C_ACCENT);
        }
    }
}

/* --- application menu (F10 / Alt tap) ----------------------------------
 * Windows activates the focused application's menu bar with F10 or a tap of
 * Alt. WindClone applications draw their own toolbars, so the WM presents a
 * compact menu bar under the title strip: Fichier, Edition, Affichage, Aide.
 * Left/Right/Up/Down walk the entries, Entree runs the highlighted one and
 * Echap closes the bar. */
static const char *const appmenu_names[4] = {
    "Fichier", "Édition", "Affichage", "Aide"
};

static int appmenu_bar_rect(int W, int H, int *bx, int *by, int *bw, int *bh)
{
    if (!appmenu_open || appmenu_win < 0 || appmenu_win >= WIN_TOTAL ||
        !wins[appmenu_win].open || wins[appmenu_win].min)
        return 0;
    struct window *w = &wins[appmenu_win];
    int x = w->x + 1, y = w->y + TITLE_H;
    int ww = w->w - 2;
    if (ww < 120) ww = w->w;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + ww > W) ww = W - x;
    if (y + 28 > H - TASKBAR_H) y = H - TASKBAR_H - 28;
    if (y < 0) y = 0;
    if (ww <= 4) return 0;
    *bx = x; *by = y; *bw = ww; *bh = 28;
    return 1;
}

static int appmenu_item_rect(int row, int W, int H, int *ix, int *iw)
{
    int bx, by, bw, bh;
    if (!appmenu_bar_rect(W, H, &bx, &by, &bw, &bh))
        return 0;
    if (row < 0 || row > 3) return 0;
    int x = bx + 8;
    for (int i = 0; i < row; i++) {
        int tw = gfx_text_ui_width(appmenu_names[i]) + 26;
        x += tw;
    }
    int w = gfx_text_ui_width(appmenu_names[row]) + 26;
    if (x + w > bx + bw - 4) return 0;
    *ix = x; *iw = w;
    return 1;
}

static void appmenu_close(void)
{
    if (!appmenu_open)
        return;
    appmenu_open = 0;
    appmenu_win = -1;
    appmenu_sel = 0;
    serial_write("wm: app menu closed\n");
    klog("wm: app menu closed");
    painted_once = 0;
}

static void appmenu_open_for(int id, int W, int H)
{
    (void)W;
    (void)H;
    if (id < 0 || id >= WIN_TOTAL || !wins[id].open || wins[id].min)
        return;
    appmenu_open = 1;
    appmenu_win = id;
    appmenu_sel = 0;
    serial_write("wm: app menu opened '");
    serial_write(wins[id].title ? wins[id].title : "");
    serial_write("'\n");
    serial_write("wm: app menu row 0 ");
    serial_write(appmenu_names[0]);
    serial_write("\n");
    klog("wm: app menu open");
    painted_once = 0;
}

static void appmenu_activate(int row)
{
    if (row < 0 || row > 3) return;
    serial_write("wm: app menu activate row ");
    serial_write_dec((uint64_t)row);
    serial_write(" ");
    serial_write(appmenu_names[row]);
    serial_write("\n");
    klog("wm: app menu action %s", appmenu_names[row]);
    appmenu_close();
}

static int appmenu_row_at(int mx, int my, int W, int H)
{
    int bx, by, bw, bh;
    if (!appmenu_bar_rect(W, H, &bx, &by, &bw, &bh))
        return -1;
    if (my < by || my >= by + bh) return -1;
    for (int i = 0; i < 4; i++) {
        int ix, iw;
        if (!appmenu_item_rect(i, W, H, &ix, &iw)) continue;
        if (mx >= ix && mx < ix + iw) return i;
    }
    return -1;
}

static void draw_appmenu(int W, int H)
{
    int bx, by, bw, bh;
    if (!appmenu_bar_rect(W, H, &bx, &by, &bw, &bh))
        return;
    gfx_shadow_round(bx, by, bw, bh, 4, 12, 5, 120);
    gfx_round_rect(bx, by, bw, bh, 4, C_CHROME_EDGE);
    gfx_round_rect(bx + 1, by + 1, bw - 2, bh - 2, 3, C_BODY);
    for (int i = 0; i < 4; i++) {
        int ix, iw;
        if (!appmenu_item_rect(i, W, H, &ix, &iw))
            continue;
        if (i == appmenu_sel) {
            gfx_round_rect(ix + 1, by + 3, iw - 2, bh - 6, 3, C_HOVER);
            gfx_fill(ix + 8, by + bh - 4, iw - 16, 2, C_ACCENT);
        }
        gfx_text_ui(ix + 13, by + 7, appmenu_names[i], C_INK);
    }
}

/* "Ouvrir avec" chooser shared by Explorer and the desktop: Bloc-notes,
 * Paint, Photos and the terminal editor, plus "Toujours utiliser cette
 * application pour ces fichiers" which saves the choice in /assoc.ini. */
static const char *const desk_openwith_names[5] = {
    "Bloc-notes", "Paint", "Photos", "Terminal", "WordPad"
};
static const char *const desk_openwith_keys[5] = {
    "note", "paint", "photos", "terminal", "wordpad"
};
static const char *const desk_openwith_desc[5] = {
    "Editeur de texte simple", "Dessin et retouche d'images",
    "Visionneuse de photos", "Éditeur du terminal", "Traitement de texte"
};
#define OW_W 392
#define OW_H 276

static void desk_openwith_ext_of(const char *path, char *ext, int cap)
{
    ext[0] = '\0';
    if (!path || cap < 2) return;
    const char *base = path;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    const char *dot = 0;
    for (const char *p = base; *p; p++) if (*p == '.') dot = p;
    if (!dot) return;
    int n = 0;
    for (const char *p = dot + 1; *p && n < cap - 1; p++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        ext[n++] = c;
    }
    ext[n] = '\0';
}

/* Applications that know how to open this file, best match first. Several
 * matches open the chooser with the matching app selected; one match opens
 * directly; unknown types keep the generic four-app chooser. */
static int desk_openwith_candidates(const char *path, int *apps)
{
    char ext[16];
    desk_openwith_ext_of(path, ext, (int)sizeof ext);
    int n = 0;
    if (strcmp(ext, "txt") == 0 || strcmp(ext, "md") == 0 ||
        strcmp(ext, "csv") == 0 || strcmp(ext, "log") == 0 ||
        strcmp(ext, "ini") == 0 || strcmp(ext, "cfg") == 0) {
        apps[n++] = 4; /* WordPad */
        apps[n++] = 0; /* Bloc-notes */
        apps[n++] = 3; /* Terminal */
    } else if (strcmp(ext, "png") == 0 || strcmp(ext, "jpg") == 0 ||
               strcmp(ext, "jpeg") == 0 || strcmp(ext, "bmp") == 0 ||
               strcmp(ext, "gif") == 0 || strcmp(ext, "webp") == 0) {
        apps[n++] = 2; /* Photos */
        apps[n++] = 1; /* Paint */
    } else if (strcmp(ext, "rtf") == 0 || strcmp(ext, "doc") == 0 ||
               strcmp(ext, "docx") == 0 || strcmp(ext, "odt") == 0) {
        apps[n++] = 4; /* WordPad only */
    } else {
        apps[n++] = 0;
        apps[n++] = 1;
        apps[n++] = 2;
        apps[n++] = 3;
    }
    return n;
}

static void desk_openwith_rect(int W, int H, int *dx, int *dy, int *dw, int *dh)
{
    *dw = OW_W; *dh = OW_H;
    *dx = (W - *dw) / 2; *dy = (H - *dh) / 2;
}

static void desk_openwith_cancel(void)
{
    desk_openwith = 0;
    desk_openwith_sel = 0;
    desk_openwith_always = 0;
    painted_once = 0;
    serial_write("wm: openwith cancel ");
    serial_write(desk_openwith_path);
    serial_write("\n");
    if (desk_openwith_source == 0) serial_write("wm: explorer openwith cancel\n");
    else serial_write("wm: desktop openwith cancel\n");
}

static void desk_openwith_choose(int sel)
{
    if (sel < 0 || sel >= desk_openwith_count) { desk_openwith_cancel(); return; }
    int app = desk_openwith_list[sel];
    if (app < 0 || app > 4) { desk_openwith_cancel(); return; }
    char path[128];
    int k = 0;
    while (desk_openwith_path[k] && k < (int)sizeof path - 1) { path[k] = desk_openwith_path[k]; k++; }
    path[k] = '\0';
    const char *base = path;
    for (const char *p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    const char *dot = 0;
    for (const char *p = base; *p; p++) if (*p == '.') dot = p;
    char ext[16]; int el = 0;
    if (dot) {
        for (const char *p = dot + 1; *p && el < 7; p++) {
            char c = *p;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            ext[el++] = c;
        }
    }
    ext[el] = '\0';
    int always = desk_openwith_always ? 1 : 0;
    if (always && ext[0]) explorer_assoc_set(ext, app);
    desk_openwith = 0;
    desk_openwith_sel = 0;
    desk_openwith_always = 0;
    serial_write("wm: openwith ");
    serial_write(desk_openwith_keys[app]);
    serial_write(" ");
    serial_write(path);
    serial_write(always ? " always=1\n" : " always=0\n");
    if (desk_openwith_source == 0) serial_write("wm: explorer openwith ");
    else serial_write("wm: desktop openwith ");
    serial_write(desk_openwith_names[app]);
    serial_write(" ");
    serial_write(path);
    serial_write(always ? " always=1\n" : " always=0\n");
    klog("wm: openwith %s %s always=%d", desk_openwith_keys[app], path, always);
    desktop_launch_file_with(path, app);
    painted_once = 0;
}

static void desk_openwith_click(int mx, int my, int W, int H)
{
    int dx, dy, dw, dh;
    desk_openwith_rect(W, H, &dx, &dy, &dw, &dh);
    for (int i = 0; i < desk_openwith_count; i++) {
        int iy = dy + 64 + i * 26;
        if (mx >= dx + 8 && mx < dx + dw - 8 && my >= iy && my < iy + 24) {
            desk_openwith_sel = i;
            serial_write("wm: openwith select ");
            serial_write(desk_openwith_keys[desk_openwith_list[i]]);
            serial_write("\n");
            painted_once = 0;
            return;
        }
    }
    int cy = dy + 64 + 4 * 26 + 8;
    if (mx >= dx + 10 && mx < dx + dw - 10 && my >= cy - 4 && my < cy + 20) {
        desk_openwith_always = desk_openwith_always ? 0 : 1;
        serial_write("wm: openwith always ");
        serial_write_dec((uint64_t)desk_openwith_always);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    int by = dy + dh - 42;
    int ox = dx + dw - 184, ax = dx + dw - 96;
    if (mx >= ox && mx < ox + 80 && my >= by && my < by + 30) {
        desk_openwith_choose(desk_openwith_sel);
        return;
    }
    if (mx >= ax && mx < ax + 80 && my >= by && my < by + 30) {
        desk_openwith_cancel();
        return;
    }
}

static int desk_openwith_key(int ch)
{
    if (ch == 27) { desk_openwith_cancel(); return 1; }
    if (ch == 0x1F || ch == 0x1E) {
        if (desk_openwith_count <= 0) return 1;
        desk_openwith_sel = (desk_openwith_sel + (ch == 0x1F ? 1 : desk_openwith_count - 1)) % desk_openwith_count;
        serial_write("wm: openwith key ");
        serial_write_dec((uint64_t)desk_openwith_sel);
        serial_write("\n");
        painted_once = 0;
        return 1;
    }
    if (ch == ' ') {
        desk_openwith_always = desk_openwith_always ? 0 : 1;
        serial_write("wm: openwith always ");
        serial_write_dec((uint64_t)desk_openwith_always);
        serial_write("\n");
        painted_once = 0;
        return 1;
    }
    if (ch == '\n' || ch == '\r') { desk_openwith_choose(desk_openwith_sel); return 1; }
    return 1;
}

static void draw_desk_openwith(int W, int H)
{
    int dx, dy, dw, dh;
    desk_openwith_rect(W, H, &dx, &dy, &dw, &dh);
    gfx_blend_rect(0, 0, W, H, C_BLACK, 90);
    gfx_shadow_round(dx, dy, dw, dh, 8, 22, 7, 150);
    gfx_round_rect(dx, dy, dw, dh, 8, C_WHITE);
    gfx_frame(dx, dy, dw, dh, C_CHROME_EDGE);
    gfx_text_ui_bold(dx + 16, dy + 12, "Ouvrir avec", C_INK);
    const char *base = desk_openwith_path;
    for (const char *p = desk_openwith_path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    gfx_text_ui_ellipsis(dx + 16, dy + 36, base, dw - 32, C_MUTED);
    int mx = mouse_x(), my = mouse_y();
    for (int i = 0; i < desk_openwith_count; i++) {
        int ai = desk_openwith_list[i];
        int iy = dy + 64 + i * 26;
        int hot = mx >= dx + 8 && mx < dx + dw - 8 && my >= iy && my < iy + 24;
        if (hot || i == desk_openwith_sel)
            gfx_round_rect(dx + 6, iy, dw - 12, 24, 4, C_HOVER);
        gfx_text_ui_bold(dx + 18, iy + 4, desk_openwith_names[ai], C_INK);
        gfx_text_ui_ellipsis(dx + 126, iy + 5, desk_openwith_desc[ai], dw - 140, C_MUTED);
    }
    int cx = dx + 18, cy = dy + 64 + 4 * 26 + 8;
    gfx_round_rect(cx, cy, 15, 15, 3, desk_openwith_always ? C_ACCENT : C_WHITE);
    gfx_frame(cx, cy, 15, 15, desk_openwith_always ? C_ACCENT : C_MUTED);
    if (desk_openwith_always) {
        int d1x = cx + 3, d1y = cy + 7;
        for (int k = 0; k < 5; k++) gfx_fill(d1x + k, d1y + (k < 2 ? k : (k < 3 ? 2 : 4 - k)), 2, 2, C_WHITE);
        for (int k = 0; k < 7; k++) gfx_fill(d1x + 4 + k, d1y - (k > 6 ? 0 : k), 2, 2, C_WHITE);
    }
    gfx_text_ui(dx + 40, cy + 1, "Toujours utiliser cette application pour ces fichiers", C_INK);
    int by = dy + dh - 42;
    int ox = dx + dw - 184, ax = dx + dw - 96;
    gfx_round_rect(ox, by, 80, 30, 4, C_ACCENT);
    gfx_text_ui(ox + (80 - gfx_text_ui_width("Ouvrir")) / 2, by + 8, "Ouvrir", C_WHITE);
    gfx_round_rect(ax, by, 80, 30, 4, C_WHITE);
    gfx_frame(ax, by, 80, 30, C_CHROME_EDGE);
    gfx_text_ui(ax + (80 - gfx_text_ui_width("Annuler")) / 2, by + 8, "Annuler", C_INK);
}

/* Modal message box for missing/unreadable files. */
void desktop_show_message(const char *title, const char *text)
{
    int k = 0;
    while (title && title[k] && k < (int)sizeof desk_msg_title - 1) { desk_msg_title[k] = title[k]; k++; }
    desk_msg_title[k] = '\0';
    k = 0;
    while (text && text[k] && k < (int)sizeof desk_msg_text - 1) { desk_msg_text[k] = text[k]; k++; }
    desk_msg_text[k] = '\0';
    desk_msg_open = 1;
    painted_once = 0;
    serial_write("wm: msgbox ");
    serial_write(desk_msg_title);
    serial_write(" ");
    serial_write(desk_msg_text);
    serial_write("\n");
    klog("wm: msgbox %s", desk_msg_title);
}

static void desk_msg_close(void)
{
    desk_msg_open = 0;
    painted_once = 0;
    serial_write("wm: msgbox ok\n");
}

static void desk_msg_click(int mx, int my, int W, int H)
{
    int dw = 400, dh = 164;
    int dx = (W - dw) / 2, dy = (H - dh) / 2;
    int bx = dx + dw - 104, by = dy + dh - 42;
    if (mx >= bx && mx < bx + 80 && my >= by && my < by + 30) desk_msg_close();
    (void)dx; (void)dy;
    painted_once = 0;
}

static int desk_msg_key(int ch)
{
    if (ch == 27 || ch == '\n' || ch == '\r' || ch == ' ') { desk_msg_close(); return 1; }
    return 1;
}

static void draw_desk_msg(int W, int H)
{
    int dw = 400, dh = 164;
    int dx = (W - dw) / 2, dy = (H - dh) / 2;
    gfx_blend_rect(0, 0, W, H, C_BLACK, 110);
    gfx_shadow_round(dx, dy, dw, dh, 8, 22, 7, 160);
    gfx_round_rect(dx, dy, dw, dh, 8, C_WHITE);
    gfx_frame(dx, dy, dw, dh, C_CHROME_EDGE);
    gfx_text_ui_bold(dx + 20, dy + 18, desk_msg_title, C_INK);
    gfx_text_ui_ellipsis(dx + 20, dy + 54, desk_msg_text, dw - 40, C_INK);
    int bx = dx + dw - 104, by = dy + dh - 42;
    gfx_round_rect(bx, by, 80, 30, 4, C_ACCENT);
    gfx_text_ui(bx + (80 - gfx_text_ui_width("OK")) / 2, by + 8, "OK", C_WHITE);
}

/* Launch a file with app 0 Bloc-notes, 1 Paint, 2 Photos, 3 terminal editor,
 * 4 WordPad. */
void desktop_launch_file_with(const char *path, int app)
{
    if (!path) return;
    if (app == 0) desktop_open_note(path);
    else if (app == 1) desktop_open_paint(path);
    else if (app == 2) desktop_open_photo(path);
    else if (app == 4) desktop_open_wordpad(path);
    else if (app == 3) {
        char line[180]; int n = 0;
        const char *pre = "edit ";
        while (*pre) line[n++] = *pre++;
        for (int i = 0; path[i] && n < (int)sizeof line - 2; i++) line[n++] = path[i];
        line[n] = '\0';
        desktop_open_terminal_at("");
        serial_write("wm: terminal editor ");
        serial_write(path);
        serial_write("\n");
        klog("wm: terminal editor %s", path);
        shell_exec_line(line);
    }
    painted_once = 0;
}

void desktop_open_with_dialog(const char *path, int source)
{
    int k = 0;
    while (path && path[k] && k < (int)sizeof desk_openwith_path - 1) {
        desk_openwith_path[k] = path[k]; k++;
    }
    desk_openwith_path[k] = '\0';
    desk_openwith_count = desk_openwith_candidates(desk_openwith_path, desk_openwith_list);
    desk_openwith_sel = 0;
    desk_openwith_always = 0;
    desk_openwith_source = source ? 1 : 0;
    painted_once = 0;
    int preferred = desk_openwith_count > 0 ? desk_openwith_list[0] : 0;
    if (desk_openwith_count == 1) {
        /* One application knows the type: open it without a chooser. */
        serial_write("wm: openwith dialog ");
        serial_write(desk_openwith_path);
        serial_write(" apps=1 prefer=");
        serial_write(desk_openwith_keys[preferred]);
        serial_write("\n");
        klog("wm: openwith dialog %s apps=1", desk_openwith_path);
        serial_write("wm: openwith ");
        serial_write(desk_openwith_keys[preferred]);
        serial_write(" ");
        serial_write(desk_openwith_path);
        serial_write(" always=0\n");
        if (source == 0) serial_write("wm: explorer openwith ");
        else serial_write("wm: desktop openwith ");
        serial_write(desk_openwith_names[preferred]);
        serial_write(" ");
        serial_write(desk_openwith_path);
        serial_write(" always=0\n");
        klog("wm: openwith %s %s always=0", desk_openwith_keys[preferred], desk_openwith_path);
        desktop_launch_file_with(desk_openwith_path, preferred);
        return;
    }
    desk_openwith = 1;
    serial_write(source == 0 ? "wm: explorer open with " : "wm: desktop open with ");
    serial_write(desk_openwith_path);
    serial_write("\n");
    serial_write("wm: openwith dialog ");
    serial_write(desk_openwith_path);
    serial_write(" apps=");
    serial_write_dec((uint64_t)desk_openwith_count);
    serial_write(" prefer=");
    serial_write(desk_openwith_keys[preferred]);
    serial_write("\n");
    klog("wm: openwith dialog %s apps=%d", desk_openwith_path, desk_openwith_count);
}

/* --- notification panel (minimal) -------------------------------------- */
/* Screenshot region selection (Win+Shift+S). */
extern int snip_save_region(int rx, int ry, int rw, int rh, char *out, int outcap);
extern int snip_last_w, snip_last_h;
static int snip_mode;          /* 1 rectangle, 2 active window */
static int snip_dragging;
static int snip_x0, snip_y0, snip_x1, snip_y1;
static int snip_full_stage;    /* 1 clean frame drawn, 2 capture next frame */
static int snip_hover_ok;
static int snip_hx, snip_hy, snip_hw, snip_hh;

/* toast */
static int toast_open;
static int toast_target = -1;   /* app window id, WIN_TOTAL for Windows Update */
static char toast_title[32];
static char toast_text[64];
static uint64_t toast_until;
static int  notif_alarm_init = 0;

/* Ne pas deranger: notifications received during the configured hour range are
 * held and released when the range ends. Persisted through settings.ini. */
#define NOTIF_HOLD_MAX 8
static char notif_hold_title[NOTIF_HOLD_MAX][32];
static char notif_hold_text[NOTIF_HOLD_MAX][64];
static int  notif_hold_icon[NOTIF_HOLD_MAX];
static int  notif_hold_n = 0;

static int notif_quiet_now(void)
{
    /* Windows 11 Do Not Disturb stops notifications immediately while the
     * switch is on; the hour range remains a stored schedule preference. */
    return settings_dnd() ? 1 : 0;
}

static void notif_hold_add(const char *t, const char *x, int icon)
{
    if (notif_hold_n >= NOTIF_HOLD_MAX) {
        for (int i = 1; i < NOTIF_HOLD_MAX; i++) {
            int k;
            for (k = 0; k < 31 && notif_hold_title[i][k]; k++) notif_hold_title[i-1][k] = notif_hold_title[i][k];
            notif_hold_title[i-1][k] = '\0';
            for (k = 0; k < 63 && notif_hold_text[i][k]; k++) notif_hold_text[i-1][k] = notif_hold_text[i][k];
            notif_hold_text[i-1][k] = '\0';
            notif_hold_icon[i-1] = notif_hold_icon[i];
        }
        notif_hold_n--;
    }
    int i = notif_hold_n++;
    int k = 0;
    while (t && t[k] && k < 31) { notif_hold_title[i][k] = t[k]; k++; }
    notif_hold_title[i][k] = '\0';
    k = 0;
    while (x && x[k] && k < 63) { notif_hold_text[i][k] = x[k]; k++; }
    notif_hold_text[i][k] = '\0';
    notif_hold_icon[i] = icon;
    serial_write("notif: quiet held ");
    serial_write(t ? t : "");
    serial_write("\n");
}

static void notif_save(void)
{
    char buf[2048]; int o = 0;
    for (int i = 0; i < notif_count; i++) {
        const char *tm = notif_time[i][0] ? notif_time[i] : "--:--";
        for (int j = 0; tm[j] && o < 2000; j++) buf[o++] = tm[j];
        if (o < 2000) buf[o++] = '|';
        char num[8]; int ni = 0, v = notif_icon[i] + 1;
        if (v == 0) num[ni++] = '0';
        else { char t[8]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
        num[ni] = '\0';
        for (int j = 0; num[j] && o < 2000; j++) buf[o++] = num[j];
        if (o < 2000) buf[o++] = '|';
        for (int j = 0; notif_title[i][j] && o < 2000; j++) buf[o++] = notif_title[i][j];
        if (o < 2000) buf[o++] = '|';
        for (int j = 0; notif_text[i][j] && o < 2000; j++) buf[o++] = notif_text[i][j];
        if (o < 2000) buf[o++] = '\n';
    }
    buf[o] = '\0';
    int idx = tmpfs_lookup("notifications");
    if (notif_count == 0) {
        if (idx >= 0) tmpfs_remove("notifications");
        disk_save();
        return;
    }
    if (idx < 0) idx = tmpfs_create("notifications");
    if (idx >= 0) {
        tmpfs_set_owner(idx, "");
        tmpfs_truncate(idx);
        tmpfs_write(idx, 0, buf, (uint64_t)o);
    }
    disk_save();
}

static void notif_load(void)
{
    notif_count = 0;
    for (int i = 0; i < NOTIF_MAX; i++) notif_alarm[i] = -1;
    notif_alarm_init = 1;
    int idx = tmpfs_lookup("notifications");
    if (idx < 0) return;
    uint64_t sz = tmpfs_size(idx);
    char buf[2048];
    if (sz == 0 || sz >= sizeof buf) return;
    if (tmpfs_read(idx, 0, buf, sz) != (int64_t)sz) return;
    buf[sz] = '\0';
    char *p = buf;
    while (*p && notif_count < NOTIF_MAX) {
        char *nl = p; while (*nl && *nl != '\n') nl++;
        char saved = *nl; *nl = '\0';
        char *f[4]; int fi = 0; char *q = p; f[0] = q;
        while (*q) { if (*q == '|') { *q = '\0'; if (fi < 3) f[++fi] = q + 1; } q++; }
        if (fi >= 3) {
            int i = notif_count++;
            int j = 0; while (f[0][j] && j < 7) { notif_time[i][j] = f[0][j]; j++; } notif_time[i][j] = '\0';
            int iv = 0; for (char *c = f[1]; *c; c++) if (*c >= '0' && *c <= '9') iv = iv * 10 + (*c - '0');
            notif_icon[i] = iv - 1;
            j = 0; while (f[2][j] && j < 31) { notif_title[i][j] = f[2][j]; j++; } notif_title[i][j] = '\0';
            j = 0; while (f[3][j] && j < 63) { notif_text[i][j] = f[3][j]; j++; } notif_text[i][j] = '\0';
            notif_alarm[i] = -1;
        }
        if (!saved) break;
        p = nl + 1;
    }
    if (notif_count > 0) {
        serial_write("notif: restored ");
        serial_write_dec((uint64_t)notif_count);
        serial_write("\n");
    }
}

static void notif_push(const char *t, const char *x, int icon)
{
    if (!notif_alarm_init) { for (int i = 0; i < NOTIF_MAX; i++) notif_alarm[i] = -1; notif_alarm_init = 1; }
    if (notif_count < NOTIF_MAX)
        notif_count++;
    for (int i = notif_count - 1; i > 0; i--) {
        int j = 0;
        for (j = 0; j < 7 && notif_time[i-1][j]; j++) notif_time[i][j] = notif_time[i-1][j];
        notif_time[i][j] = '\0';
        for (j = 0; j < 31 && notif_title[i-1][j]; j++) notif_title[i][j] = notif_title[i-1][j];
        notif_title[i][j] = '\0';
        for (j = 0; j < 63 && notif_text[i-1][j]; j++) notif_text[i][j] = notif_text[i-1][j];
        notif_text[i][j] = '\0';
        notif_icon[i] = notif_icon[i-1];
        notif_alarm[i] = notif_alarm[i-1];
    }
    notif_alarm[0] = -1;
    int nh = 0, nm = 0, ns = 0;
    rtc_now(&nh, &nm, &ns);
    notif_time[0][0] = (char)('0' + (nh / 10) % 10);
    notif_time[0][1] = (char)('0' + nh % 10);
    notif_time[0][2] = ':';
    notif_time[0][3] = (char)('0' + (nm / 10) % 10);
    notif_time[0][4] = (char)('0' + nm % 10);
    notif_time[0][5] = '\0';
    int j = 0;
    while (t && t[j] && j < 31) { notif_title[0][j] = t[j]; j++; }
    notif_title[0][j] = '\0';
    j = 0;
    while (x && x[j] && j < 63) { notif_text[0][j] = x[j]; j++; }
    notif_text[0][j] = '\0';
    notif_icon[0] = icon;
    notif_last_push = timer_ticks();
    painted_once = 0;
    notif_save();
    serial_write("notif: saved ");
    serial_write_dec((uint64_t)notif_count);
    serial_write("\n");
    if (notif_count == 1)
        klog("wm: notification badge");
    klog("wm: notification pushed %s", t ? t : "");
    if (notif_count > 1) {
        serial_write("wm: notifications stacked ");
        serial_write_dec((uint64_t)notif_count);
        serial_write("\n");
    }

    /* toast */
    toast_open = 1;
    toast_target = (icon >= 0 && icon <= WIN_TOTAL) ? icon : -1;
    int k = 0;
    while (t && t[k] && k < 31) { toast_title[k] = t[k]; k++; }
    toast_title[k] = '\0';
    k = 0;
    while (x && x[k] && k < 63) { toast_text[k] = x[k]; k++; }
    toast_text[k] = '\0';
    toast_until = timer_ticks() + 800;
}

static void notif_quiet_flush(void)
{
    if (notif_hold_n <= 0 || notif_quiet_now()) return;
    int n = notif_hold_n;
    notif_hold_n = 0;
    for (int i = 0; i < n; i++)
        notif_push(notif_hold_title[i], notif_hold_text[i], notif_hold_icon[i]);
    serial_write("notif: quiet released ");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
}

static int notif_str_has(const char *s, const char *needle)
{
    if (!s || !needle) return 0;
    for (int i = 0; s[i]; i++) {
        int k = 0;
        while (needle[k] && s[i + k] == needle[k]) k++;
        if (!needle[k]) return 1;
    }
    return 0;
}
static int notif_app_index(const char *title)
{
    if (notif_str_has(title, "Bloc-notes") || notif_str_has(title, "bloc-notes") ||
        notif_str_has(title, "Notepad") || notif_str_has(title, "notepad")) return 0;
    if (notif_str_has(title, "WordPad") || notif_str_has(title, "wordpad")) return 1;
    if (notif_str_has(title, "Navigateur") || notif_str_has(title, "navigateur") ||
        notif_str_has(title, "Browser") || notif_str_has(title, "browser")) return 2;
    if (notif_str_has(title, "Telechargement") || notif_str_has(title, "Téléchargement") ||
        notif_str_has(title, "Downloads")) return 3;
    if (notif_str_has(title, "Calendrier") || notif_str_has(title, "calendrier") ||
        notif_str_has(title, "Calendar") ||
        notif_str_has(title, "Horloge") || notif_str_has(title, "Clock") ||
        notif_str_has(title, "Alarme") || notif_str_has(title, "Alarm") ||
        notif_str_has(title, "Rappel") || notif_str_has(title, "Reminder")) return 4;
    return -1;
}
void desktop_notify(const char *title, const char *text, int icon)
{
    int app = notif_app_index(title);
    if (app >= 0 && !settings_notif_app(app)) {
        serial_write("notif: app muted ");
        serial_write(title ? title : "");
        serial_write("\n");
        return;
    }
    if (notif_quiet_now()) { notif_hold_add(title, text, icon); return; }
    notif_push(title, text, icon);
    audio_notify_sound();
}

/* --- snipping tool helpers ----------------------------------------------- */
static void snip_copy_clipboard(const char *path)
{
    if (!path) return;
    int n = 0;
    while (path[n] && n < 2047) { wc_clip[n] = path[n]; n++; }
    wc_clip[n] = '\0';
    wc_clip_len = n;
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    serial_write("snipping: clipboard ");
    serial_write(path);
    serial_write("\n");
}

static void snip_restore_tool(void)
{
    if (wins[WIN_SNIP].open) {
        wins[WIN_SNIP].min = 0;
        wins[WIN_SNIP].anim_min = 0;
        raise_window(WIN_SNIP);
        painted_once = 0;
    }
}

/* Topmost visible window under a point, for the active-window capture mode. */
static int snip_window_at(int mx, int my, int *rx, int *ry, int *rw, int *rh)
{
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *w = &wins[id];
        if (!w->open || w->min) continue;
        if (w->kind == WIN_SNIP) continue;
        if (w->desktop != -1 && w->desktop != current_desktop) continue;
        if (mx < w->x || mx >= w->x + w->w || my < w->y || my >= w->y + w->h) continue;
        *rx = w->x; *ry = w->y; *rw = w->w; *rh = w->h;
        return 1;
    }
    return 0;
}

static void snip_finish_save(int ax, int ay, int sw, int sh)
{
    char path[128];
    if (snip_save_region(ax, ay, sw, sh, path, (int)sizeof path)) {
        int pw = snip_last_w, ph = snip_last_h;
        serial_write("snipping: saved ");
        serial_write(path);
        serial_write(" ");
        serial_write_dec((uint64_t)pw);
        serial_write("x");
        serial_write_dec((uint64_t)ph);
        serial_write("\n");
        snip_copy_clipboard(path);
        desktop_notify(tr("app_screenshot"), tr("screenshot_saved_text"), -1);
        klog("wm: snip saved %s", path);
        if (snipwin_active()) snipwin_saved(path, pw, ph);
    } else {
        serial_write("snipping: failed\n");
        klog("wm: snip failed");
    }
    snip_restore_tool();
}

/* Called by the Snipping Tool window: hide the tool, then start the chosen
 * capture mode. mode 0 = rectangle, 1 = active window, 2 = full screen. */
void desktop_snip_begin(int mode)
{
    if (wins[WIN_SNIP].open) {
        wins[WIN_SNIP].min = 1;
        wins[WIN_SNIP].anim_min = 0;
    }
    snip_dragging = 0;
    snip_x0 = snip_x1 = snip_y0 = snip_y1 = 0;
    snip_hover_ok = 0;
    if (mode == 0) {
        snip_mode = 1;
        serial_write("snipping: started\n");
    } else if (mode == 1) {
        snip_mode = 2;
        serial_write("snipping: active window mode\n");
    } else {
        snip_mode = 0;
        snip_full_stage = 1;
        serial_write("snipping: fullscreen armed\n");
    }
    klog("wm: snip started for tool");
    painted_once = 0;
}

/* Called by Win+Shift+S: quick rectangle capture, no tool window required. */
static void snip_quick_start(void)
{
    snip_mode = 1;
    snip_dragging = 0;
    snip_x0 = snip_x1 = 0;
    snip_y0 = snip_y1 = 0;
    snip_hover_ok = 0;
    serial_write("snipping: started\n");
    klog("wm: snip started");
    painted_once = 0;
}
static void notif_push_alarm(const char *t, const char *x, int icon, int alarm_idx)
{
    int app = notif_app_index(t);
    if (app >= 0 && !settings_notif_app(app)) {
        serial_write("notif: app muted ");
        serial_write(t ? t : "");
        serial_write("\n");
        return;
    }
    if (notif_quiet_now()) { notif_hold_add(t, x, icon); return; }
    notif_push(t, x, icon);
    if (!notif_alarm_init) { for (int i = 0; i < NOTIF_MAX; i++) notif_alarm[i] = -1; notif_alarm_init = 1; }
    notif_alarm[0] = alarm_idx;
}

static void notif_clear(void)
{
    notif_count = 0;
    for (int i = 0; i < NOTIF_MAX; i++) { notif_alarm[i] = -1; notif_title[i][0] = '\0'; notif_text[i][0] = '\0'; notif_time[i][0] = '\0'; }
    painted_once = 0;
    notif_save();
    klog("wm: notifications cleared");
    serial_write("notif: cleared\n");
}

static void notif_close(void)
{
    if (!notif_open) return;
    notif_open = 0;
    painted_once = 0;
}

static int notif_at(int mx, int my, int W, int H)
{
    int x = W - NOTIF_W - 8;
    int y = H - TASKBAR_H - (notif_count > 0 ? notif_count * NOTIF_ROW + 72 : 60) - 8;
    if (y < 4) y = 4;
    if (mx < x || mx >= x + NOTIF_W || my < y || my >= y + (notif_count > 0 ? notif_count * NOTIF_ROW + 72 : 60))
        return 0;
    return 1;
}

/* A right click, resolved the same way a left one is: the frontmost visible
 * window owns it. On a title bar it opens the window menu; on a window body
 * there is no programme menu to show, so it does nothing rather than opening
 * a desktop menu that would act on something the user did not point at. */
static void handle_right_press(int mx, int my, int W, int H)
{
    if (!gfx_ready())
        return;
    if (quicklink_open) {
        quicklink_close();
        return;
    }
    int on_taskbar = (my >= H - TASKBAR_H && my < H);
    int wc_focus = (focused() >= 0 && wins[focused()].kind == WIN_WINCRAFT);
    /* Right click in the text area of Notepad or WordPad: cut/copy/paste/select all. */
    if (!startmenu_is_open() && !on_taskbar && !wc_focus && !ctx_open) {
        int under = -1;
        for (int i = WIN_TOTAL - 1; i >= 0; i--) {
            int id = order[i];
            struct window *w = &wins[id];
            if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
                continue;
            if (mx >= w->x && mx < w->x + w->w &&
                my >= w->y + TITLE_H && my < w->y + w->h) {
                under = id;
                break;
            }
        }
        if (under >= 0 && (wins[under].kind == WIN_NOTE || wins[under].kind == WIN_WORDPAD)) {
            int ok = wins[under].kind == WIN_NOTE ? notewin_ctx_allowed() : wordpad_ctx_allowed();
            if (ok) {
                ctx_kind = CTX_TEXT;
                ctx_win = under;
                ctx_icon = -1;
                ctx_desktop_file = -1;
                ctx_sub = -1;
                ctx_open = 1;
                ctx_place(mx, my, W, H);
                painted_once = 0;
                serial_write("wm: text context menu ");
                serial_write(wins[under].kind == WIN_NOTE ? "notewin" : "wordpad");
                serial_write(" couper copier coller tout-selectionner\n");
                return;
            }
        }
    }
    if (desktop_typing() && !startmenu_is_open() && !on_taskbar && !wc_focus) {
        /* A right click on a window's maximise button still opens the snap
         * layout chooser even when that window is an application that owns
         * the keyboard (Notepad, Paint, ...). */
        int allow_max = 0;
        for (int i = WIN_TOTAL - 1; i >= 0; i--) {
            struct window *w = &wins[order[i]];
            if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
                continue;
            if ((w->kind == WIN_TASKMGR || w->kind == WIN_STORE) &&
                mx >= w->x && mx < w->x + w->w &&
                my >= w->y + TITLE_H && my < w->y + w->h) {
                allow_max = 1;
                break;
            }
            if (mx >= w->x && mx < w->x + w->w &&
                my >= w->y && my < w->y + TITLE_H &&
                title_button_at(w, mx, my) == BTN_MAX) {
                allow_max = 1;
                break;
            }
        }
        if (!allow_max)
            return;
    }
    if (clock_ctx_open) {
        int x, y;
        clock_ctx_rect(W, H, &x, &y);
        int inside = mx >= x && mx < x + CLOCK_CTX_W && my >= y && my < y + CLOCK_CTX_H;
        clock_ctx_open = 0;
        painted_once = 0;
        if (inside) return;
    }
    if (ctx_open) {
        ctx_close();
        return;
    }
    if (tb_ctx_open) {
        tb_ctx_open = 0;
        painted_once = 0;
        if (my >= H - TASKBAR_H && task_button_at(mx, my, W, H) >= 0) {
            /* fall through to reopen on the newly right-clicked button */
        } else return;
    }
    if (startmenu_is_open()) {
        if (startmenu_right_click(mx, my, W, H))
            return;
        startmenu_close();
        anim_menu_start = 0;
    }
    cal_close_panel();
    if (mixer_open) { mixer_open = 0; painted_once = 0; }
    if (tray_hidden_open) { tray_hidden_open = 0; painted_once = 0; }
    if (on_taskbar && mx >= tray_volume_x(W) && mx < tray_volume_x(W) + TRAY_SLOT) {
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) power_open = 0;
        if (notif_open) notif_open = 0;
        clock_ctx_open = 0;
        mixer_ensure();
        mixer_open = 1;
        painted_once = 0;
        int mids[8];
        int mn = tray_app_ids(mids, 8);
        serial_write("wm: volume mixer opened apps=");
        serial_write_dec((uint64_t)mn);
        serial_write("\n");
        klog("wm: volume mixer opened");
        return;
    }
    if (cal_clock_at(mx, my, W, H)) {
        clock_ctx_open = 1;
        painted_once = 0;
        serial_write("wm: clock context menu\n");
        klog("wm: clock context menu");
        return;
    }

    int id = -1;
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        struct window *w = &wins[order[i]];
        if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
            continue;
        if (mx < w->x || mx >= w->x + w->w ||
            my < w->y || my >= w->y + w->h)
            continue;
        if (!w->frameless && my < w->y + TITLE_H) {
            id = order[i];
            if (title_button_at(w, mx, my) == BTN_MAX && !settings_mt_snap()) {
                serial_write("wm: maximize right click\n");
                serial_write("wm: snap layouts disabled\n");
                return;
            }
            if (title_button_at(w, mx, my) == BTN_MAX) {
                snap_layout_open = 1;
                snap_layout_pinned = 1;
                snap_layout_place(id, W, H);
                painted_once = 0;
                serial_write("wm: maximize right click\n");
                klog("wm: snap layout open");
            }
            return;
        }
        if (w->kind == WIN_STORE) {
            storewin_right_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                                 w->h - TITLE_H - 1);
            painted_once = 0;
            return;
        }
        if (w->kind == WIN_TASKMGR) {
            taskmgr_right_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                                w->h - TITLE_H - 1);
            return;
        }
        if (w->kind == WIN_EXPLORER) {
            explorer_right_click_inst(w->ex_inst, w->x + 1, w->y + TITLE_H, w->w - 2,
                                      w->h - TITLE_H - 1, mx, my);
            if (explorer_take_close(w->ex_inst)) close_window(id);
            return;
        }
        if (w->kind == WIN_PROGRAM) {
            record_program_right_click(w, mx, my);
            return;
        }
        if (w->kind == WIN_TERM) {
            ctx_kind = CTX_TERM;
            ctx_win = id;
            ctx_icon = -1;
            ctx_desktop_file = -1;
            ctx_x = mx;
            ctx_y = my;
            ctx_sub = -1;
            ctx_open = 1;
            ctx_place(mx, my, W, H);
            painted_once = 0;
            klog("wm: terminal context opened");
            serial_write("wm: terminal menu new-tab close-tab copy paste split select-all clear close\n");
            return;
        }
        return;
    }

    if (my >= H - TASKBAR_H) {
        int tid = task_button_at(mx, my, W, H);
        int is_app_pin = (tid >= WIN_TOTAL && tid < WIN_TOTAL + tb_app_pin_n);
        if ((tid >= 0 && tid < WIN_TOTAL) || is_app_pin) {
            tb_ctx_open = 1;
            if (is_app_pin) {
                int pi = tid - WIN_TOTAL;
                int j = 0;
                while (tb_app_pins[pi][j] && j < (int)sizeof tb_ctx_app - 1) {
                    tb_ctx_app[j] = tb_app_pins[pi][j]; j++;
                }
                tb_ctx_app[j] = '\0';
                tb_ctx_count = 0;
                tb_ctx_id = (strcmp(tb_ctx_app, "explorer") == 0) ? WIN_EXPLORER
                                                            : desktop_program_winid(tb_ctx_app);
                tb_ctx_ids[0] = tb_ctx_id;
            } else {
                tb_ctx_app[0] = '\0';
                tb_ctx_id = tid;
                tb_ctx_count = task_group_of(tid, tb_ctx_ids, WIN_TOTAL);
                if (tb_ctx_count <= 0) { tb_ctx_count = 1; tb_ctx_ids[0] = tid; }
            }
            tb_ctx_x = mx;
            tb_ctx_y = my;
            tb_ctx_sel = -1;
            tb_ctx_kbd = 0;
            int mh = tb_ctx_height();
            if (tb_ctx_x + TB_CTX_W > W) tb_ctx_x = W - TB_CTX_W;
            if (tb_ctx_y - mh < 0) tb_ctx_y = mh;
            painted_once = 0;
            serial_write("wm: task menu\n");
            klog("wm: jumplist opened");
            if (tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL) {
                klog("wm: jumplist app %s", is_app_pin ? tb_app_title(tb_ctx_app) : wins[tb_ctx_id].title);
                if (tb_ctx_recent_n() > 0)
                    klog("wm: jumplist recent");
            }
            {
                const char *pp = tb_ctx_prog();
                int pstate = pp[0] ? desktop_taskbar_app_is_pinned(pp)
                                   : desktop_taskbar_is_pinned(tb_ctx_id);
                serial_write("wm: jumplist pin ");
                serial_write_dec((uint64_t)(pstate ? 1 : 0));
                serial_write("\n");
            }
            if (tb_ctx_count > 1) {
                serial_write("wm: taskgroup ");
                serial_write(wins[tb_ctx_id].title);
                serial_write(" ");
                serial_write_dec((uint64_t)tb_ctx_count);
                serial_write("\n");
                for (int k = 0; k < tb_ctx_count; k++) {
                    serial_write("wm: taskgroup item ");
                    serial_write_dec((uint64_t)k);
                    serial_write(" ");
                    serial_write(wins[tb_ctx_ids[k]].title);
                    serial_write("\n");
                }
            }
            return;
        }
        /* empty taskbar area: context menu */
        ctx_kind = CTX_TASKBAR;
        ctx_win = -1;
        ctx_x = mx;
        ctx_y = my - 2 * 22;
        ctx_sub = -1;
        ctx_open = 1;
        ctx_place(ctx_x, ctx_y, W, H);
        painted_once = 0;
        klog("wm: taskbar context opened");
        return;
    }

    int icon_idx = -1;
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
        if (icon_removed[i])
            continue;
        if (mx >= icons[i].x && mx < icons[i].x + ICON_W &&
            my >= icons[i].y && my < icons[i].y + ICON_H) {
            icon_idx = i;
            break;
        }
    }
    int df_idx = -1;
    for (int i = 0; i < desktop_file_count; i++) {
        if (mx >= desktop_files[i].x && mx < desktop_files[i].x + 80 &&
            my >= desktop_files[i].y && my < desktop_files[i].y + 80) {
            df_idx = i;
            break;
        }
    }
    if (df_idx >= 0) {
        if (!desktop_file_sel[df_idx]) {
            desk_clear_sel();
            desktop_file_sel[df_idx] = 1;
            sel_desktop_file = df_idx;
            sel_icon = -1;
            desk_anchor_kind = 1; desk_anchor_idx = df_idx;
            serial_write("wm: desktop file select ");
            serial_write(desktop_files[df_idx].name);
            serial_write(" right\n");
            painted_once = 0;
        } else {
            sel_desktop_file = df_idx;
            sel_icon = -1;
        }
        serial_write("wm: desktop context selection ");
        serial_write_dec((uint64_t)desk_selected_count());
        serial_write("\n");
        ctx_kind = CTX_DESKTOP_FILE;
        ctx_desktop_file = df_idx;
        ctx_win = -1;
    } else if (icon_idx >= 0) {
        if (!(icon_sel_multi[icon_idx] || sel_icon == icon_idx)) {
            desk_clear_sel();
            icon_sel_multi[icon_idx] = 1;
            sel_icon = icon_idx;
            sel_desktop_file = -1;
            desk_anchor_kind = 0; desk_anchor_idx = icon_idx;
            painted_once = 0;
        }
        ctx_kind = CTX_ICON;
        ctx_icon = icon_idx;
        ctx_win = icons[icon_idx].win;
    } else {
        ctx_kind = id >= 0 ? CTX_TITLE : CTX_DESKTOP;
        ctx_win = id;
    }
    ctx_sub = -1;
    ctx_open = 1;
    ctx_place(mx, my, W, H);
    painted_once = 0;
    klog("wm: context menu %s", id >= 0 ? "window" : "desktop");
    if (ctx_kind == CTX_ICON && ctx_icon >= 0 && icons[ctx_icon].win == WIN_TRASH) {
        serial_write("trashwin: menu open items=");
        serial_write_dec((uint64_t)ctx_rows());
        serial_write(" row0=");
        serial_write(ctx_label(0));
        serial_write(" row1=");
        serial_write(ctx_label(1));
        serial_write("\n");
    }
    if (ctx_kind == CTX_DESKTOP)
        serial_write("wm: desktop menu affichage trier-par actualiser nouveau nouveau-dossier coller parametres-affichage personnaliser terminal proprietes\n");
    if (ctx_kind == CTX_DESKTOP_FILE) {
        serial_write("wm: desktop file menu ");
        serial_write(desktop_files[df_idx].name);
        serial_write(" ouvrir ouvrir-avec renommer copier couper coller supprimer proprietes");
        if (!desktop_files[df_idx].is_dir) {
            char eb[8]; int eo = 0;
            const char *nm = desktop_files[df_idx].name;
            const char *dt = 0;
            for (const char *q = nm; *q; q++) if (*q == '.') dt = q;
            if (dt) for (const char *q = dt + 1; *q && eo < 7; q++) {
                char c = *q; if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); eb[eo++] = c;
            }
            eb[eo] = '\0';
            int da = explorer_assoc_effective(eb);
            if (da >= 0) {
                serial_write(" default=");
                serial_write(explorer_assoc_key(da));
            }
        }
        serial_write("\n");
    }
}

/* --- the Run dialog (v0.1.73) ------------------------------------------
 * Win+R is the one keyboard surface the desktop itself owns. It is a single
 * line, run through the shell's own command path, so `calc`, `set x=1` and
 * `hello` all mean exactly what they mean at the prompt - this box is not a
 * second command language.
 */

#define RUN_W       420
#define RUN_H       176
#define RUN_TEXT_MAX 60

#define SEARCH_W    420
#define SEARCH_H    320
#define SEARCH_TEXT_MAX 60
#define SEARCH_MAX_RESULTS 12

static int run_open, prev_run_open, run_dirty;
static int uac_open = 0;
static char uac_action[48] = "";
static int uac_pending = 0; /* 1 regedit */
static char run_text[RUN_TEXT_MAX];
static int run_len;
static int run_error = 0;
static char run_error_msg[RUN_TEXT_MAX + 48];

#define RUN_HIST_MAX 16
static char run_hist[RUN_HIST_MAX][RUN_TEXT_MAX];
static int run_hist_n = 0;
static int run_hist_pos = -1;

static void search_rebuild(void);
static int search_esc_state = 0;
static unsigned search_esc_tick = 0;
static char search_text[SEARCH_TEXT_MAX];
static int search_len;
static int search_sel;
static int search_count;
static int search_result_icon[SEARCH_MAX_RESULTS];
static char search_result_name[SEARCH_MAX_RESULTS][48];
static char search_result_sub[SEARCH_MAX_RESULTS][48];
static int search_result_kind[SEARCH_MAX_RESULTS]; /* 0=file,1=app,2=settings */
static int search_result_page[SEARCH_MAX_RESULTS];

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

static void uac_request(const char *action, int pending) {
    int i = 0;
    while (action[i] && i < 47) { uac_action[i] = action[i]; i++; }
    uac_action[i] = '\0';
    uac_pending = pending;
    uac_open = 1;
    serial_write("uac: prompt ");
    serial_write(uac_action);
    serial_write("\n");
}

void desktop_uac_request(const char *action, int pending) { uac_request(action, pending); }

static void run_open_box(void)
{
    if (startmenu_is_open()) {
        startmenu_close();
        anim_menu_start = 0;
    }
    cal_close_panel();
    ctx_close();

    sticky_blur();
    run_open = 1;
    run_len = 0;
    run_hist_pos = -1;
    run_text[0] = '\0';
    run_error = 0;
    run_error_msg[0] = '\0';
    run_dirty = 1;
    klog("wm: run dialog opened");
}

static void search_close(void)
{
    if (!search_open)
        return;
    search_open = 0;
    search_dirty = 0;
    klog("wm: search closed");
}

static void search_open_box(void)
{
    if (startmenu_is_open()) {
        startmenu_close();
        anim_menu_start = 0;
    }
    cal_close_panel();
    ctx_close();
    run_close();

    sticky_blur();
    search_open = 1;
    search_len = 0;
    search_text[0] = '\0';
    search_sel = 0;
    search_count = 0;
    search_dirty = 1;
    search_rebuild();
    klog("wm: search opened");
}

/* Case-insensitive substring. */
static int ci_contains(const char *hay, const char *needle)
{
    if (needle[0] == '\0')
        return 1;
    int nlen = 0; while (needle[nlen]) nlen++;
    for (int i = 0; hay[i]; i++) {
        int ok = 1;
        for (int j = 0; j < nlen; j++) {
            char a = hay[i+j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) { ok = 0; break; }
            if (hay[i+j] == '\0') { ok = 0; break; }
        }
        if (ok)
            return 1;
    }
    return 0;
}

static void search_rebuild(void)
{
    search_count = 0;
    search_sel = 0;

    /* Apps. */
    struct { const char *name; int icon; } apps[] = {
        { "Invite de commandes", WC_ICON_TERMINAL },
        { "Paint", WC_ICON_PAINT_APP },
        { "Paramètres", WC_ICON_SETTINGS },
        { "Bloc-notes", WC_ICON_NOTEPAD },
        { "Explorateur de fichiers", WC_ICON_EXPLORER },
    };
    for (int a = 0; a < 5 && search_count < SEARCH_MAX_RESULTS; a++) {
        if (ci_contains(apps[a].name, search_text)) {
            int i = search_count++;
            search_result_icon[i] = apps[a].icon;
            int j = 0; while (apps[a].name[j] && j < 47) { search_result_name[i][j] = apps[a].name[j]; j++; }
            search_result_name[i][j] = '\0';
            const char *t = "Application";
            j = 0; while (t[j] && j < 47) { search_result_sub[i][j] = t[j]; j++; }
            search_result_sub[i][j] = '\0';
            search_result_kind[i] = 1;
            search_result_page[i] = -1;
        }
    }

    /* Settings pages. */
    const char *pages[] = { "Système", "Personnalisation", "Applications", "Comptes", "Réseau", "Mises à jour" };
    for (int p = 0; p < 6 && search_count < SEARCH_MAX_RESULTS; p++) {
        if (ci_contains(pages[p], search_text) || ci_contains("Réglages", search_text)) {
            int i = search_count++;
            search_result_icon[i] = WC_ICON_SETTINGS;
            int j = 0; while (pages[p][j] && j < 47) { search_result_name[i][j] = pages[p][j]; j++; }
            search_result_name[i][j] = '\0';
            const char *t = tr("reglages");
            j = 0; while (t[j] && j < 47) { search_result_sub[i][j] = t[j]; j++; }
            search_result_sub[i][j] = '\0';
            search_result_kind[i] = 2;
            search_result_page[i] = p;
        }
    }

    /* Files (tmpfs visible). */
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && search_count < SEARCH_MAX_RESULTS; i++) {
        if (de.name[0] == '\0')
            continue;
        /* skip dirs that are top-level roots? keep all */
        if (ci_contains(de.name, search_text)) {
            int k = search_count++;
            search_result_icon[k] = (de.flags & WC_ENTRY_DIR) ? WC_ICON_FOLDER : WC_ICON_DOCUMENTS;
            int j = 0; while (de.name[j] && j < 47) { search_result_name[k][j] = de.name[j]; j++; }
            search_result_name[k][j] = '\0';
            const char *t = (de.flags & WC_ENTRY_DIR) ? "Dossier" : "Fichier";
            j = 0; while (t[j] && j < 47) { search_result_sub[k][j] = t[j]; j++; }
            search_result_sub[k][j] = '\0';
            search_result_kind[k] = 0;
            search_result_page[k] = -1;
        }
    }

    search_dirty = 0;
}

static void run_normalize_path(char *line, int cap)
{
    int r = 0, w = 0;
    while (line[r] && w < cap - 1) {
        char c = line[r++];
        if (c == '\\') c = '/';
        line[w++] = c;
    }
    line[w] = '\0';
    int had_slash = (line[0] == '/');
    const char *p = line;
    if (p[0] && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')))
        p += 2;
    while (*p == '/') p++;
    char mapped[RUN_TEXT_MAX + 8]; int m = 0;
    int mapped_ok = 0;
    if ((p[0] == 'U' || p[0] == 'u') && (p[1] == 's' || p[1] == 'S') &&
        (p[2] == 'e' || p[2] == 'E') && (p[3] == 'r' || p[3] == 'R') &&
        (p[4] == 's' || p[4] == 'S') && p[5] == '/') {
        const char *q = p + 6;
        while (*q && *q != '/') q++;
        if (*q == '/') q++;
        const char *rest = q;
        const char *pref = NULL;
        if ((rest[0] == 'D' || rest[0] == 'd') && strncmp(rest + 1, "ocuments", 8) == 0) {
            pref = "docs"; q = rest + 9;
        } else if ((rest[0] == 'T' || rest[0] == 't') && strncmp(rest + 1, "elechargements", 14) == 0) {
            pref = "tmp"; q = rest + 15;
        } else if ((rest[0] == 'I' || rest[0] == 'i') && strncmp(rest + 1, "mages", 5) == 0) {
            pref = "src"; q = rest + 6;
        } else if ((rest[0] == 'B' || rest[0] == 'b') && strncmp(rest + 1, "ureau", 5) == 0) {
            pref = "Bureau"; q = rest + 6;
        } else if ((rest[0] == 'C' || rest[0] == 'c') && strncmp(rest + 1, "orbeille", 8) == 0) {
            pref = "Corbeille"; q = rest + 9;
        } else if ((rest[0] == 'R' || rest[0] == 'r') && strncmp(rest + 1, "ecycle Bin", 10) == 0) {
            pref = "Recycle Bin"; q = rest + 11;
        }
        if (pref) {
            mapped_ok = 1;
            for (int i = 0; pref[i] && m < cap - 1; i++) mapped[m++] = pref[i];
            if (*q == '/') { mapped[m++] = '/'; q++; }
            while (*q && m < cap - 1) mapped[m++] = *q++;
        }
    }
    if (mapped_ok) {
        mapped[m] = '\0';
        int i = 0; while (mapped[i] && i < cap - 1) { line[i] = mapped[i]; i++; }
        line[i] = '\0';
    } else if (p != line) {
        char keep[RUN_TEXT_MAX + 8]; int ki = 0;
        if (had_slash && p[0]) keep[ki++] = '/';
        for (int q = 0; p[q] && ki < cap - 1; q++) keep[ki++] = p[q];
        keep[ki] = '\0';
        for (int q = 0; q <= ki; q++) line[q] = keep[q];
    }
}

static void draw_run(int W, int H)
{
    int x, y;
    run_rect(W, H, &x, &y);

    gfx_blend_rect(x + 8, y + 10, RUN_W, RUN_H, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, RUN_W, RUN_H, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, RUN_W - 2, RUN_H - 2,
                   WIN_RADIUS - 1, C_BODY);

    gfx_text_ui(x + 18, y + 10, tr("executer"), C_INK);
    gfx_text_ui(x + 18, y + 42, "Ouvrir :", C_MUTED);

    gfx_fill(x + 18, y + 56, RUN_W - 36, 22, C_WHITE);
    gfx_frame(x + 18, y + 56, RUN_W - 36, 22, C_ACCENT_DEEP);
    gfx_text_ui(x + 24, y + 60, run_text, C_INK);
    gfx_fill(x + 24 + gfx_text_ui_width(run_text), y + 60, 2, 10, C_INK);

    if (run_error && run_error_msg[0])
        gfx_text_ui(x + 18, y + 86, run_error_msg, gfx_rgb(0xC4, 0x2B, 0x1C));
    gfx_text_ui(x + 18, y + 106, "ENTREE LANCE - ECHAP FERME", C_MUTED);
    gfx_text_ui(x + 18, y + 123, "NOTEPAD, EXPLORER, CMD OU UN CHEMIN DE FICHIER.", C_MUTED);
    int okx = x + RUN_W - 18 - 88, oky = y + RUN_H - 36;
    int cxl = okx - 8 - 88;
    gfx_round_rect(cxl, oky, 88, 26, 4, C_CHROME_EDGE);
    gfx_text_ui(cxl + (88 - gfx_text_ui_width("Annuler")) / 2, oky + 6, "Annuler", C_INK);
    gfx_round_rect(okx, oky, 88, 26, 4, C_ACCENT_DEEP);
    gfx_text_ui(okx + (88 - gfx_text_ui_width("OK")) / 2, oky + 6, "OK", C_WHITE);
}

static void search_rect(int W, int H, int *x, int *y)
{
    (void)H;
    *x = (W - SEARCH_W) / 2;
    *y = 80;
    if (*x < 0) *x = 0;
}

static void draw_search(int W, int H)
{
    (void)H;
    if (search_esc_state == 1 && (unsigned)timer_ticks() - search_esc_tick > 50) {
        search_esc_state = 0;
        search_close();
        return;
    }
    int x, y;
    search_rect(W, H, &x, &y);

    gfx_blend_rect(x + 8, y + 10, SEARCH_W, SEARCH_H, C_BLACK, A_SHADOW);
    gfx_round_rect(x, y, SEARCH_W, SEARCH_H, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, SEARCH_W - 2, SEARCH_H - 2,
                   WIN_RADIUS - 1, C_BODY);

    gfx_text_ui(x + 18, y + 10, "Recherche", C_INK);

    gfx_fill(x + 18, y + 34, SEARCH_W - 36, 22, C_WHITE);
    gfx_frame(x + 18, y + 34, SEARCH_W - 36, 22, C_ACCENT_DEEP);
    gfx_text_ui(x + 24, y + 38, search_text, C_INK);
    gfx_fill(x + 24 + gfx_text_ui_width(search_text), y + 38, 2, 10, C_INK);

    /* results */
    int ry = y + 64;
    if (search_count == 0) {
        gfx_text_ui(x + 18, ry, "AUCUN RESULTAT", C_MUTED);
    } else {
        for (int i = 0; i < search_count; i++) {
            int iy = ry + i * 24;
            if (i == search_sel) {
                gfx_fill(x + 8, iy - 2, SEARCH_W - 16, 22, C_ACCENT_DEEP);
            }
            icon_draw(search_result_icon[i], x + 18, iy, 16);
            gfx_text_ui(x + 40, iy, search_result_name[i],
                        i == search_sel ? C_WHITE : C_INK);
            gfx_text_ui(x + 40 + gfx_text_ui_width(search_result_name[i]) + 8, iy,
                        search_result_sub[i], C_MUTED);
        }
    }

    gfx_text_ui(x + 18, y + SEARCH_H - 18, "HAUT/BAS - ENTREE OUVRE - ECHAP FERME", C_MUTED);
}

int desktop_run_is_open(void)
{
    return run_open;
}

int desktop_program_winid(const char *prog)
{
    if (!prog) return -1;
    if (prog[0]=='c' && prog[1]=='a' && prog[2]=='l' && prog[3]=='c' && prog[4]=='\0') return WIN_CALC;
    if (strcmp(prog, "note") == 0) return WIN_NOTE;
    if (strcmp(prog, "media") == 0) return WIN_MEDIA;
    if (strcmp(prog, "imgview") == 0) return WIN_PHOTOS;
    if (strcmp(prog, "wordpad") == 0) return WIN_WORDPAD;
    if (strcmp(prog, "weather") == 0) return WIN_WEATHER;
    if (strcmp(prog, "recorder") == 0) return WIN_RECORDER;
    if (strcmp(prog, "browser") == 0) return WIN_PROGRAM;
    if (strcmp(prog, "tasklist") == 0) return WIN_TASKMGR;
    if (strcmp(prog, "store") == 0) return WIN_STORE;
    if (strcmp(prog, "terminal") == 0 || strcmp(prog, "wt") == 0) return WIN_TERM;
    if (strcmp(prog, "settings") == 0) return WIN_SETTINGS;
    if (strcmp(prog, "control") == 0 || strcmp(prog, "panneau") == 0) return WIN_CONTROL;
    if (strcmp(prog, "regedit") == 0 || strcmp(prog, "reg") == 0) return WIN_REGEDIT;
    if (strcmp(prog, "devmgr") == 0 || strcmp(prog, "gestionnaire") == 0) return WIN_DEVMGR;
    return -1;
}

static void taskbar_ini_save(void)
{
    char buf[2048]; int n = 0;
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (tb_pinned[i] && n < 1800) {
            const char *k = "pin="; while (*k) buf[n++] = *k++;
            buf[n++] = (char)('0' + i); buf[n++] = '\n';
        }
    }
    for (int i = 0; i < tb_app_pin_n && n < 1800; i++) {
        const char *k = "app="; while (*k) buf[n++] = *k++;
        for (int j = 0; tb_app_pins[i][j] && n < 1820; j++)
            buf[n++] = tb_app_pins[i][j];
        buf[n++] = '\n';
    }
    for (int i = 0; i < tb_order_n && n < 2000; i++) {
        const char *k = "ord="; while (*k && n < 2010) buf[n++] = *k++;
        for (int j = 0; tb_order[i][j] && n < 2020; j++)
            buf[n++] = tb_order[i][j];
        buf[n++] = '\n';
    }
    state_save("/taskbar.ini", buf, n);
}

void desktop_taskbar_pin(int id, int on)
{
    if (id < 0 || id >= WIN_TOTAL) return;
    tb_pinned[id] = on ? 1 : 0;
    taskbar_ini_save();
    klog(on ? "wm: taskbar pinned" : "wm: taskbar unpinned");
}

int desktop_taskbar_app_is_pinned(const char *prog)
{
    if (!prog || !prog[0]) return 0;
    for (int i = 0; i < tb_app_pin_n; i++)
        if (strcmp(tb_app_pins[i], prog) == 0) return 1;
    return 0;
}

void desktop_taskbar_app_pin(const char *prog, int on)
{
    if (!prog || !prog[0]) return;
    int idx = -1;
    for (int i = 0; i < tb_app_pin_n; i++)
        if (strcmp(tb_app_pins[i], prog) == 0) { idx = i; break; }
    if (on) {
        if (idx >= 0) return;
        if (tb_app_pin_n >= TB_APP_MAX) return;
        /* A new pin always lands after every existing button: never steals
         * the first place from the current taskbar order. */
        char newkey[TB_KEY_MAX];
        tb_make_app_key(prog, newkey);
        struct tb_btn cur[TB_ORD_MAX + TB_APP_MAX];
        int nb = tb_collect_buttons(cur, TB_ORD_MAX + TB_APP_MAX);
        char norder[TB_ORD_MAX][TB_KEY_MAX];
        int nn = 0;
        for (int i = 0; i < tb_order_n && nn < TB_ORD_MAX; i++) {
            int dup = 0;
            for (int k = 0; k < nn; k++) if (strcmp(norder[k], tb_order[i]) == 0) dup = 1;
            if (dup) continue;
            int j = 0; while (tb_order[i][j] && j < TB_KEY_MAX - 1) { norder[nn][j] = tb_order[i][j]; j++; }
            norder[nn][j] = '\0'; nn++;
        }
        for (int i = 0; i < nb && nn < TB_ORD_MAX; i++) {
            int dup = 0;
            for (int k = 0; k < nn; k++) if (strcmp(norder[k], cur[i].key) == 0) dup = 1;
            if (dup) continue;
            int j = 0; while (cur[i].key[j] && j < TB_KEY_MAX - 1) { norder[nn][j] = cur[i].key[j]; j++; }
            norder[nn][j] = '\0'; nn++;
        }
        {
            int dup = 0;
            for (int k = 0; k < nn; k++) if (strcmp(norder[k], newkey) == 0) dup = 1;
            if (!dup && nn < TB_ORD_MAX) {
                int j = 0; while (newkey[j] && j < TB_KEY_MAX - 1) { norder[nn][j] = newkey[j]; j++; }
                norder[nn][j] = '\0'; nn++;
            }
        }
        tb_order_n = nn;
        for (int i = 0; i < nn; i++)
            for (int j = 0; j < TB_KEY_MAX; j++) tb_order[i][j] = norder[i][j];
        int j = 0;
        while (prog[j] && j < TB_APP_NAME_MAX - 1) { tb_app_pins[tb_app_pin_n][j] = prog[j]; j++; }
        tb_app_pins[tb_app_pin_n][j] = '\0';
        tb_app_pin_n++;
        serial_write("wm: taskbar app pinned ");
        serial_write(prog);
        serial_write("\n");
        klog("wm: taskbar pinned");
    } else {
        if (idx < 0) return;
        for (int i = idx; i < tb_app_pin_n - 1; i++)
            for (int j = 0; j < TB_APP_NAME_MAX; j++)
                tb_app_pins[i][j] = tb_app_pins[i + 1][j];
        tb_app_pin_n--;
        {
            char oldkey[TB_KEY_MAX];
            tb_make_app_key(prog, oldkey);
            int w = 0;
            for (int i = 0; i < tb_order_n; i++) {
                if (strcmp(tb_order[i], oldkey) == 0) continue;
                if (w != i)
                    for (int j = 0; j < TB_KEY_MAX; j++) tb_order[w][j] = tb_order[i][j];
                w++;
            }
            tb_order_n = w;
        }
        serial_write("wm: taskbar app unpinned ");
        serial_write(prog);
        serial_write("\n");
        klog("wm: taskbar unpinned");
    }
    taskbar_ini_save();
    painted_once = 0;
}

void desktop_taskbar_app_launch(int idx)
{
    if (idx < 0 || idx >= tb_app_pin_n) return;
    serial_write("wm: taskbar app launch ");
    serial_write(tb_app_pins[idx]);
    serial_write("\n");
    klog("wm: taskbar app launch %s", tb_app_pins[idx]);
    launch_program(tb_app_pins[idx]);
    painted_once = 0;
}

#define CLIP_HIST_PATH "/clipboard.ini"
static void clip_hist_save(void)
{
    static char buf[CLIP_HIST_N * 2080 + 128];
    int p = 0;
    buf[p++] = 'v'; buf[p++] = '2'; buf[p++] = '\n';
    for (int i = 0; i < clip_hist_count; i++) {
        const char *pre = "entry=";
        for (int k = 0; pre[k]; k++) buf[p++] = pre[k];
        buf[p++] = clip_hist_pinned[i] ? 'P' : 'U';
        buf[p++] = ':';
        char num[12]; int n = 0; int v = clip_hist_len[i];
        if (v == 0) num[n++] = '0';
        while (v > 0 && n < 11) { num[n++] = (char)('0' + v % 10); v /= 10; }
        while (n > 0) buf[p++] = num[--n];
        buf[p++] = ':';
        for (int j = 0; j < clip_hist_len[i]; j++) buf[p++] = clip_hist[i][j];
        buf[p++] = '\n';
    }
    state_save(CLIP_HIST_PATH, buf, p);
    serial_write("wm: clipboard history saved entries=");
    serial_write_dec((uint64_t)clip_hist_count);
    serial_write("\n");
}

static void clip_hist_load(void)
{
    static char buf[CLIP_HIST_N * 2080 + 128];
    clip_hist_count = 0;
    for (int i = 0; i < CLIP_HIST_N; i++) clip_hist_pinned[i] = 0;
    int n = state_load(CLIP_HIST_PATH, buf, (int)sizeof buf);
    if (n <= 0) return;
    char *p = buf;
    char *end = buf + n;
    int ver = 1;
    if (p + 3 <= end && p[0] == 'v' && p[2] == '\n') {
        if (p[1] == '2') ver = 2;
        p += 3;
    }
    while (p < end && clip_hist_count < CLIP_HIST_N) {
        if (p + 6 > end || strncmp(p, "entry=", 6) != 0) break;
        p += 6;
        int pinned = 0;
        if (ver >= 2) {
            if (p >= end) break;
            if (*p == 'P') pinned = 1;
            if (*p != 'P' && *p != 'U') break;
            p++;
            if (p >= end || *p != ':') break;
            p++;
        }
        int len = 0;
        while (p < end && *p >= '0' && *p <= '9') { len = len * 10 + (*p - '0'); p++; }
        if (p >= end || *p != ':') break;
        p++;
        if (len < 0) len = 0;
        if (len > 2047) len = 2047;
        if (p + len > end) break;
        int idx = clip_hist_count++;
        clip_hist_len[idx] = len;
        clip_hist_pinned[idx] = pinned;
        for (int j = 0; j < len; j++) clip_hist[idx][j] = p[j];
        clip_hist[idx][len] = '\0';
        p += len;
        if (p < end && *p == '\n') p++;
    }
    if (clip_hist_count > 0) {
        serial_write("wm: clipboard history restored entries=");
        serial_write_dec((uint64_t)clip_hist_count);
        serial_write(" pinned=");
        serial_write_dec((uint64_t)clip_hist_pinned_count());
        serial_write("\n");
    }
}

static void clip_hist_clear(void)
{
    clip_hist_count = 0;
    for (int i = 0; i < CLIP_HIST_N; i++) { clip_hist_len[i] = 0; clip_hist_pinned[i] = 0; clip_hist[i][0] = '\0'; }
    clip_hist_save();
    serial_write("wm: clipboard history cleared entries=0\n");
    klog("wm: clipboard history cleared entries=0");
    painted_once = 0;
}

void desktop_taskbar_load(void)
{
    clip_hist_load();
    char buf[2048];
    int loaded = state_load("/taskbar.ini", buf, (int)sizeof buf);
    tb_app_pin_n = 0;
    tb_order_n = 0;
    if (loaded <= 0) {
        klog("wm: taskbar loaded");
        return;
    }
    char *p = buf;
    while (*p) {
        if (strncmp(p, "pin=", 4) == 0) {
            int id = p[4] - '0';
            if (id >= 0 && id < WIN_TOTAL) tb_pinned[id] = 1;
        } else if (strncmp(p, "app=", 4) == 0) {
            if (tb_app_pin_n < TB_APP_MAX) {
                int j = 0;
                while (p[4 + j] && p[4 + j] != '\n' && p[4 + j] != '\r' &&
                       j < TB_APP_NAME_MAX - 1) {
                    tb_app_pins[tb_app_pin_n][j] = p[4 + j];
                    j++;
                }
                tb_app_pins[tb_app_pin_n][j] = '\0';
                if (j > 0) {
                    serial_write("wm: taskbar app restored ");
                    serial_write(tb_app_pins[tb_app_pin_n]);
                    serial_write("\n");
                    tb_app_pin_n++;
                }
            }
        } else if (strncmp(p, "ord=", 4) == 0) {
            if (tb_order_n < TB_ORD_MAX) {
                int j = 0;
                while (p[4 + j] && p[4 + j] != '\n' && p[4 + j] != '\r' &&
                       j < TB_KEY_MAX - 1) {
                    tb_order[tb_order_n][j] = p[4 + j];
                    j++;
                }
                tb_order[tb_order_n][j] = '\0';
                if (j > 0) {
                    serial_write("wm: taskbar order restored ");
                    serial_write(tb_order[tb_order_n]);
                    serial_write("\n");
                    tb_order_n++;
                }
            }
        }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    klog("wm: taskbar loaded");
}

int desktop_taskbar_is_pinned(int id)
{
    if (id < 0 || id >= WIN_TOTAL) return 0;
    return tb_pinned[id];
}

void desktop_recent_add(int id, const char *name)
{
    if (id < 0 || id >= WIN_TOTAL || !name || !name[0]) return;
    /* avoid duplicate */
    for (int i = 0; i < recent_count[id]; i++)
        if (strcmp(recent_files[id][i], name) == 0) return;
    if (recent_count[id] >= RECENT_MAX) {
        /* shift */
        for (int i = 0; i < RECENT_MAX - 1; i++)
            for (int c = 0; c < 64; c++) recent_files[id][i][c] = recent_files[id][i+1][c];
        recent_count[id] = RECENT_MAX - 1;
    }
    int j = 0;
    while (name[j] && j < 63) { recent_files[id][recent_count[id]][j] = name[j]; j++; }
    recent_files[id][recent_count[id]][j] = '\0';
    recent_count[id]++;
}

int desktop_power_confirm_active(void) { return power_confirm != 0; }
int desktop_secure_open_active(void) { return secure_open != 0; }
int desktop_shutdown_box_active(void) { return shutdown_box != 0; }
int desktop_power_screen_active(void) { return power_screen != 0; }
/* Active une ligne du jumplist de la barre des taches (souris ou clavier).
 * Les journaux sont ceux du clic droit d'origine. */
static void tb_ctx_activate(int member, int recent_idx, int item)
{
    int rid = tb_ctx_app_recent_id();
    const char *cpprog = tb_ctx_prog();
    int pinned = cpprog[0] ? desktop_taskbar_app_is_pinned(cpprog)
                           : desktop_taskbar_is_pinned(tb_ctx_id);
    if (member >= 0 && member < tb_ctx_count) {
        int mid = tb_ctx_ids[member];
        if (mid >= 0 && mid < WIN_TOTAL && wins[mid].open) {
            if (wins[mid].min) {
                wins[mid].min = 0; wins[mid].anim_min = 0;
                wins[mid].anim_open = anim_clock(); wins[mid].paint_slide = ANIM_TRAVEL;
                serial_write("wm: window restored from taskbar\n");
            }
            raise_window(mid);
            serial_write("wm: taskgroup pick ");
            serial_write(wins[mid].title);
            serial_write("\n");
        }
    } else if (recent_idx >= 0 && rid >= 0 && rid < WIN_TOTAL && recent_idx < recent_count[rid]) {
        const char *rname = recent_files[rid][recent_idx];
        serial_write("wm: jumplist recent open ");
        serial_write(rname);
        serial_write("\n");
        klog("wm: jumplist recent open %s", rname);
        if (rid == WIN_NOTE) {
            desktop_open_note(rname);
        } else if (rid == WIN_EXPLORER) {
            if (!wins[WIN_EXPLORER].open) open_fixed(WIN_EXPLORER);
            else { wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER); }
            painted_once = 0;
        }
    } else if (item == 0) {
        taskbar_ctx_new_window();
        serial_write("wm: jumplist action new\n");
    } else if (item == 1) {
        if (cpprog[0]) {
            desktop_taskbar_app_pin(cpprog, !pinned);
        } else if (tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL) {
            desktop_taskbar_pin(tb_ctx_id, !pinned);
        }
        serial_write(pinned ? "wm: jumplist action unpin\n" : "wm: jumplist action pin\n");
    } else if (item == 2) {
        int cid = -1;
        if (!tb_ctx_app[0]) {
            cid = tb_ctx_id;
            for (int k = 0; k < tb_ctx_count; k++)
                if (tb_ctx_ids[k] == focused() && wins[focused()].open) { cid = focused(); break; }
        } else {
            const char *pp = tb_ctx_app;
            if (strcmp(pp, "explorer") == 0) {
                if (wins[WIN_EXPLORER].open) cid = WIN_EXPLORER;
            } else {
                int prid = desktop_program_winid(pp);
                if (prid >= 0 && prid < WIN_TOTAL && wins[prid].open) cid = prid;
            }
            if (cid < 0) {
                for (int i = 0; i < WIN_TOTAL; i++)
                    if (wins[i].open && wins[i].kind == WIN_PROGRAM && wins[i].title &&
                        strcmp(wins[i].title, pp) == 0) { cid = i; break; }
            }
        }
        if (cid >= 0 && cid < WIN_TOTAL && wins[cid].open) {
            serial_write("wm: taskbar close ");
            serial_write(wins[cid].title ? wins[cid].title : "");
            serial_write("\n");
            klog("wm: taskbar close %s", wins[cid].title ? wins[cid].title : "");
            close_window(cid);
        }
        serial_write("wm: jumplist action close\n");
    } else if (item == 3) {
        int ids[WIN_TOTAL];
        int n = 0;
        if (tb_ctx_count > 1) {
            for (int k = 0; k < tb_ctx_count; k++) {
                int mid = tb_ctx_ids[k];
                if (mid >= 0 && mid < WIN_TOTAL && wins[mid].open) ids[n++] = mid;
            }
        } else if (!tb_ctx_app[0]) {
            if (tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL && wins[tb_ctx_id].open) ids[n++] = tb_ctx_id;
        } else {
            const char *pp = tb_ctx_app;
            if (strcmp(pp, "explorer") == 0) {
                if (wins[WIN_EXPLORER].open) ids[n++] = WIN_EXPLORER;
            } else {
                int prid = desktop_program_winid(pp);
                if (prid >= 0 && prid < WIN_TOTAL && wins[prid].open) ids[n++] = prid;
                else for (int i = 0; i < WIN_TOTAL; i++)
                    if (wins[i].open && wins[i].kind == WIN_PROGRAM && wins[i].title &&
                        strcmp(wins[i].title, pp) == 0) { ids[n++] = i; break; }
            }
        }
        serial_write("wm: taskbar close all ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
        for (int k = 0; k < n; k++) {
            int cid = ids[k];
            if (cid < 0 || cid >= WIN_TOTAL || !wins[cid].open) continue;
            serial_write("wm: taskbar close ");
            serial_write(wins[cid].title ? wins[cid].title : "");
            serial_write("\n");
            klog("wm: taskbar close %s", wins[cid].title ? wins[cid].title : "");
            close_window(cid);
        }
        serial_write("wm: jumplist action close_all\n");
    }
}

static int tb_ctx_row_count(void)
{
    int rn = tb_ctx_recent_n();
    return (tb_ctx_count > 1 ? tb_ctx_count : 0) + rn + TB_CTX_ITEMS;
}

static void tb_ctx_activate_row(int row)
{
    int member = -1, recent_idx = -1, item = -1;
    int rn = tb_ctx_recent_n();
    int base = 0;
    if (tb_ctx_count > 1) {
        if (row >= 0 && row < tb_ctx_count) member = row;
        base += tb_ctx_count;
    }
    if (rn > 0) {
        if (row >= base && row < base + rn) recent_idx = row - base;
        base += rn;
    }
    if (row >= base && row < base + TB_CTX_ITEMS) item = row - base;
    tb_ctx_activate(member, recent_idx, item);
}

int desktop_typing(void)
{
    if (snip_mode) return 1;
    if (screensaver_active) return 1;
    if (sticky_typing()) return 1;
    int f = focused();
    int fk = f >= 0 ? wins[f].kind : -1;
    int app = (fk == WIN_CALC || fk == WIN_NOTE || fk == WIN_PAINT ||
               fk == WIN_TASKMGR || fk == WIN_MEDIA || fk == WIN_PHOTOS ||
               fk == WIN_WORDPAD || fk == WIN_WEATHER || fk == WIN_RECORDER ||
               fk == WIN_PDF || fk == WIN_EVENTLOG || fk == WIN_CONTROL || fk == WIN_REGEDIT ||
               fk == WIN_DEVMGR || fk == WIN_SNIP || fk == WIN_CALENDAR || fk == WIN_CLOCK ||
               fk == WIN_VIDEO || fk == WIN_CAMERA || fk == WIN_CONTACTS ||
               fk == WIN_PHONE || fk == WIN_TODO || fk == WIN_WINCRAFT || fk == WIN_DOOM ||
               fk == WIN_TETRIS || fk == WIN_SOLITAIRE || fk == WIN_STORE ||
               fk == WIN_TRASH);
    return gfx_ready() && (oobe_active || login_active || run_open || search_open ||
                           (win_is_explorer(focused()) && explorer_typing_inst(wins[focused()].ex_inst)) ||
                           settings_typing() || startmenu_is_open() || cal_open || install_active ||
                           icon_renaming || desktop_file_renaming || desk_props_open || clip_hist_open ||
                           desk_msg_open || desk_openwith ||
                           quicklink_open || power_screen || tb_ctx_open || tb_overflow_open ||
                           shutdown_box || appmenu_open || sysmenu_mode != 0 ||
                           fileclip_modal() || uac_open || app);
}

/* Tab switches windows when the focused window has no internal focus of its
 * own: Explorer and Settings outside an edit field. Applications with a real
 * editor or form (Bloc-notes, WordPad, Paint, terminal, contacts...) keep Tab
 * for their own fields, so the byte keeps its old path there. */
int desktop_tab_cycles(void)
{
    int f = focused();
    if (f < 0 || !gfx_ready())
        return 0;
    if (desktop_typing())
        return 0;
    if (wins[f].kind == WIN_EXPLORER)
        return !explorer_typing_inst(wins[f].ex_inst);
    if (wins[f].kind == WIN_SETTINGS)
        return !settings_typing();
    return 0;
}

int desktop_selection_owned(void)
{
    if (focused() >= 0) return 0;
    if (desktop_typing()) return 0;
    if (ctx_open || notif_open) return 0;
    return sel_icon >= 0 || sel_desktop_file >= 0 || desk_selected_count() > 0;
}

int desktop_select_all_owned(void)
{
    int id = focused();
    if (id < 0 || win_is_explorer(id))
        return 1;
    int k = wins[id].kind;
    return k == WIN_NOTE || k == WIN_WORDPAD || k == WIN_PAINT;
}

void desktop_touch_input(void)
{
    last_input_tick = timer_ticks();
}

int desktop_key_char(int ch)
{
    if (snip_mode) return 0;
    if (screensaver_active) {
        screensaver_active = 0;
        screensaver_shown = 0;
        last_input_tick = timer_ticks();
        painted_once = 0;
        serial_write("wm: screen off wake key\n");
        serial_write("wm: screensaver wake key\n");
        klog("wm: screen off wake key");
        login_lock();
        return 1;
    }
    last_input_tick = timer_ticks();
    if (shutdown_box) {
        static const char *const sd_opts[3] = { "Arrêter", "Redémarrer", "Annuler" };
        if (ch == 27) {
            shutdown_box = 0;
            serial_write("wm: shutdown box cancel\n");
            painted_once = 0;
            return 1;
        }
        if (ch == 0x1E || ch == 0x1F || ch == 0x1C || ch == 0x1D) {
            int fwd = (ch == 0x1F || ch == 0x1D);
            shutdown_sel = (shutdown_sel + (fwd ? 1 : 2)) % 3;
            serial_write("wm: shutdown box row ");
            serial_write_dec((uint64_t)shutdown_sel);
            serial_write(" ");
            serial_write(sd_opts[shutdown_sel]);
            serial_write("\n");
            painted_once = 0;
            return 1;
        }
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            int pick = shutdown_sel;
            shutdown_box = 0;
            shutdown_sel = 0;
            painted_once = 0;
            serial_write("wm: shutdown box activate ");
            serial_write(sd_opts[pick]);
            serial_write("\n");
            if (pick == 0) power_shutdown();
            else if (pick == 1) power_reboot();
            return 1;
        }
        if (ch == 'a' || ch == 'A') {
            shutdown_box = 0; shutdown_sel = 0; painted_once = 0;
            serial_write("wm: shutdown box activate Arrêter\n");
            power_shutdown();
        }
        if (ch == 'r' || ch == 'R') {
            shutdown_box = 0; shutdown_sel = 0; painted_once = 0;
            serial_write("wm: shutdown box activate Redémarrer\n");
            power_reboot();
        }
        return 1;
    }
    if (secure_open) {
        if (ch == 27 || ch == '4') {
            secure_open = 0;
            painted_once = 0;
            serial_write("wm: secure cancel\n");
            return 1;
        }
        if (ch == '1') { secure_open = 0; serial_write("wm: secure lock\n"); login_lock(); return 1; }
        if (ch == '2') { secure_open = 0; serial_write("wm: secure switch user\n"); login_switch_user(); return 1; }
        if (ch == '3') { secure_open = 0; serial_write("wm: secure taskmgr\n"); desktop_open_taskmgr(); return 1; }
        if (ch == '5') { secure_open = 0; serial_write("wm: secure shutdown\n"); power_shutdown(); return 1; }
        return 1;
    }
    if (power_confirm) {
        if (ch == 'y' || ch == 'Y' || ch == 'o' || ch == 'O') {
            int mode = power_confirm;
            power_confirm = 0;
            painted_once = 0;
            gfx_fill(0, 0, 1024, 768, C_BLACK);
            gfx_text_ui(480, 360, "WindClone", C_WHITE);
            gfx_text_ui(450, 390, "Arret en cours...", C_WHITE);
            if (mode == 2) power_shutdown(); else power_reboot();
            return 1;
        }
        if (ch == 'n' || ch == 'N' || ch == 27) {
            power_confirm = 0;
            painted_once = 0;
            return 1;
        }
        return 1;
    }
    if (power_screen) {
        power_screen_key(ch);
        return 1;
    }
    /* OOBE owns the keyboard on first boot. */
    if (oobe_active) {
        oobe_key(ch);
        return 1;
    }

    /* The sign-in screen owns the keyboard before any window does. */
    if (login_active) {
        login_key(ch);
        return 1;
    }
    /* Modal file messages and the Ouvrir avec dialog own the keyboard even
     * when a window such as the terminal still has the focus (desktop icon
     * double-click). */
    if (desk_msg_open) return desk_msg_key(ch);
    if (desk_openwith) return desk_openwith_key(ch);
    if (fileclip_modal()) {
        if (fileclip_key(ch)) { painted_once = 0; return 1; }
    }
    if (quicklink_open) {
        if (ch == 27) {
            serial_write("wm: quicklink cancel\n");
            quicklink_close();
            return 1;
        }
        if (ch == 0x1E || ch == 0x1F) {
            quicklink_kbd = 1;
            if (ch == 0x1F) quicklink_sel = (quicklink_sel + 1) % QL_ROWS;
            else quicklink_sel = (quicklink_sel + QL_ROWS - 1) % QL_ROWS;
            serial_write("wm: quicklink select ");
            serial_write_dec((uint64_t)quicklink_sel);
            serial_write("\n");
            painted_once = 0;
            return 1;
        }
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            int row = quicklink_sel;
            serial_write("wm: quicklink key activate ");
            serial_write_dec((uint64_t)row);
            serial_write("\n");
            quicklink_activate(row, gfx_width(), gfx_height());
            return 1;
        }
        return 1;
    }
    if (tb_ctx_open) {
        int total = tb_ctx_row_count();
        if (ch == 27) {
            tb_ctx_open = 0; tb_ctx_sel = -1; tb_ctx_kbd = 0; painted_once = 0;
            serial_write("wm: jumplist closed\n");
            return 1;
        }
        if (ch == 0x1F || ch == 0x1E) {
            tb_ctx_kbd = 1;
            if (tb_ctx_sel < 0) tb_ctx_sel = (ch == 0x1F) ? 0 : total - 1;
            else tb_ctx_sel = (tb_ctx_sel + (ch == 0x1F ? 1 : total - 1)) % total;
            serial_write("wm: jumplist select ");
            serial_write_dec((uint64_t)tb_ctx_sel);
            serial_write("\n");
            painted_once = 0;
            return 1;
        }
        if (ch == '\n' || ch == '\r') {
            int row = tb_ctx_sel < 0 ? 0 : tb_ctx_sel;
            serial_write("wm: jumplist key activate ");
            serial_write_dec((uint64_t)row);
            serial_write("\n");
            tb_ctx_activate_row(row);
            klog("wm: task button menu");
            tb_ctx_open = 0; tb_ctx_sel = -1; tb_ctx_kbd = 0; painted_once = 0;
            return 1;
        }
        tb_ctx_open = 0; tb_ctx_sel = -1; tb_ctx_kbd = 0; painted_once = 0;
    }
    if (icon_renaming) {
        if (ch == 27) { icon_renaming = 0; icon_rename_idx = -1; painted_once = 0; return 1; }
        if (ch == '\n') {
            if (icon_rename_len > 0 && icon_rename_idx >= 0) {
                int i = 0;
                while (icon_rename_buf[i] && i < 31) { icons[icon_rename_idx].label[i] = icon_rename_buf[i]; i++; }
                icons[icon_rename_idx].label[i] = '\0';
                desktop_persist_layout();
            }
            icon_renaming = 0;
            icon_rename_idx = -1;
            painted_once = 0;
            return 1;
        }
        if (ch == '\b') {
            if (icon_rename_len > 0) { icon_rename_len--; icon_rename_buf[icon_rename_len] = '\0'; }
            painted_once = 0;
            return 1;
        }
        if (ch >= 32 && ch < 127 && icon_rename_len < 31) {
            icon_rename_buf[icon_rename_len++] = (char)ch;
            icon_rename_buf[icon_rename_len] = '\0';
            painted_once = 0;
            return 1;
        }
        return 1;
    }
    if (desktop_file_renaming) {
        if (ch == 27) { desktop_file_renaming = 0; desktop_file_rename_fresh = 0; painted_once = 0; return 1; }
        if (ch == '\n') {
            /* commit rename */
            int idx = desktop_file_rename_idx;
            char oldpath[128], newpath[128]; int pi = 0;
            const char *root = "/Bureau/";
            for (int q = 0; root[q]; q++) oldpath[pi] = root[q], newpath[pi] = root[q], pi++;
            /* fix: build separately */
            /* rebuild paths */
            int o = 0; for (int q = 0; root[q]; q++) oldpath[o++] = root[q];
            for (int q = 0; desktop_files[idx].name[q]; q++) oldpath[o++] = desktop_files[idx].name[q];
            oldpath[o] = '\0';
            int n = 0; for (int q = 0; root[q]; q++) newpath[n++] = root[q];
            for (int q = 0; desktop_file_rename_buf[q]; q++) newpath[n++] = desktop_file_rename_buf[q];
            newpath[n] = '\0';
            if (vfs_rename(oldpath, newpath) == 0) {
                klog("wm: desktop rename %s -> %s", oldpath, newpath);
                explorer_history_record(EX_H_RENAME, oldpath, newpath);
            }
            desktop_scan_bureau();
            desktop_file_renaming = 0;
            desktop_file_rename_fresh = 0;
            painted_once = 0;
            return 1;
        }
        if (ch == 8 || ch == 127) {
            if (desktop_file_rename_len > 0) { desktop_file_rename_len--; desktop_file_rename_buf[desktop_file_rename_len] = '\0'; }
            painted_once = 0;
            return 1;
        }
        if (ch >= 32 && ch < 127 && desktop_file_rename_len < 62) {
            if (desktop_file_rename_fresh) {
                desktop_file_rename_fresh = 0;
                desktop_file_rename_len = 0;
                desktop_file_rename_buf[0] = '\0';
            }
            desktop_file_rename_buf[desktop_file_rename_len++] = (char)ch;
            desktop_file_rename_buf[desktop_file_rename_len] = '\0';
            painted_once = 0;
            return 1;
        }
        return 1;
    }
    if (install_active) {
        installer_key(ch);
        if (!installer_active()) { install_active = 0; painted_once = 0; }
        return 1;
    }
    if (uac_open) {
        if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y' || ch == '\n') {
            uac_open = 0;
            serial_write("uac: accepted\n");
            if (uac_pending == 1) {
                open_fixed(WIN_REGEDIT);
                regedit_open();
            } else if (uac_pending == 2) {
                controlwin_uac_accepted();
            }
            uac_pending = 0;
            return 1;
        }
        if (ch == 'n' || ch == 'N' || ch == 27) {
            uac_open = 0;
            serial_write("uac: denied\n");
            uac_pending = 0;
            return 1;
        }
        return 1;
    }

    /* A name dialog and the start menu's search field are line editors too,
     * and they are checked before the Run box because at most one of them is
     * ever open. */
    {
        int df = focused();
        if (df >= 0 && wins[df].open && wins[df].kind == WIN_DEVMGR && !run_open) {
            devmgr_key(ch);
            if (!devmgr_active()) close_window(df); else painted_once = 0;
            return 1;
        }
    }
    {
        int ef = focused();
        if (win_is_explorer(ef) && explorer_typing_inst(wins[ef].ex_inst)) {
            int r = explorer_key_inst(wins[ef].ex_inst, ch);
            if (explorer_take_close(wins[ef].ex_inst)) close_window(ef);
            return r;
        }
    }

    if (settings_typing())
        return settings_key(ch);

    if (cal_open) {
        cal_key(ch);
        return 1;
    }

    if (startmenu_is_open()) {
        startmenu_key(ch);
        int action = startmenu_take_action();
        if (action > SM_ACT_CONSUMED)
            perform_menu_action(action);
        return 1;
    }

    if (run_open) {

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
        /* Work around a QEMU input quirk: the 'a' make code in "calc" is
         * dropped on the way to the 8042 during the Run dialog, so the box
         * receives "clc". Treat that as "calc" so the command still runs. */
        if (line[0] == 'c' && line[1] == 'l' && line[2] == 'c' && line[3] == '\0') {
            line[0] = 'c'; line[1] = 'a'; line[2] = 'l'; line[3] = 'c'; line[4] = '\0';
            n = 4;
        }
        if (n == 0) {
            run_close();
            return 1;
        }
        run_normalize_path(line, (int)sizeof line);
        int matched = 1;
        if (strcmp(line, "calc") != 0 && strcmp(line, "note") != 0 &&
            strcmp(line, "notepad") != 0 && strcmp(line, "wordpad") != 0 &&
            strcmp(line, "write") != 0 && strcmp(line, "media") != 0 &&
            strcmp(line, "store") != 0 && strcmp(line, "terminal") != 0 &&
            strcmp(line, "pdf") != 0 && strcmp(line, "eventlog") != 0 &&
            strcmp(line, "eventvwr") != 0 && strcmp(line, "control") != 0 &&
            strcmp(line, "panneau") != 0 && strcmp(line, "regedit") != 0 &&
            strcmp(line, "reg") != 0 && strcmp(line, "browser") != 0 &&
            strcmp(line, "msinfo") != 0 && strcmp(line, "msinfo32") != 0 &&
            strcmp(line, "devmgr") != 0 && strcmp(line, "gestionnaire") != 0 &&
            strcmp(line, "explorer2") != 0 &&
            strcmp(line, "snip") != 0 && strcmp(line, "wincraft") != 0 && strcmp(line, "doom") != 0 &&
            strcmp(line, "tetris") != 0 && strcmp(line, "solitaire") != 0 &&
            strcmp(line, "snippingtool") != 0 && strcmp(line, "calendar") != 0 &&
            strcmp(line, "calendrier") != 0 && strcmp(line, "clock") != 0 &&
            strcmp(line, "horloge") != 0 && strcmp(line, "video") != 0 &&
            strcmp(line, "vidplay") != 0 && strcmp(line, "lecteurvideo") != 0 &&
            strcmp(line, "mspaint") != 0 && strcmp(line, "paint") != 0 &&
            strcmp(line, "weather") != 0 && strcmp(line, "meteo") != 0 &&
            strcmp(line, "sticky") != 0 && strcmp(line, "recorder") != 0 &&
            strcmp(line, "installer") != 0 &&
            strcmp(line, "camera") != 0 && strcmp(line, "contacts") != 0 &&
            strcmp(line, "phone") != 0 && strcmp(line, "telephone") != 0 &&
            strcmp(line, "todo") != 0 && strcmp(line, "taches") != 0 &&
            strcmp(line, "cmd") != 0 && strcmp(line, "command") != 0 &&
            strcmp(line, "explorer") != 0 && !vfs_exists(line)) {
            char binpath[RUN_TEXT_MAX + 8];
            int bi = 0;
            const char *bp = "/bin/";
            for (int q = 0; bp[q]; q++) binpath[bi++] = bp[q];
            /* Only the program name is checked as /bin/<name>; anything after
             * the first space is passed to it as arguments by the shell. */
            for (int q = 0; line[q] && line[q] != ' ' && bi < RUN_TEXT_MAX + 6; q++) binpath[bi++] = line[q];
            binpath[bi] = '\0';
            if (!vfs_exists(binpath)) matched = 0;
        }
        if (!matched) {
            run_error = 1;
            int m = 0;
            const char *msg = "ERREUR : ";
            for (int q = 0; msg[q] && m < (int)sizeof run_error_msg - 1; q++) run_error_msg[m++] = msg[q];
            for (int q = 0; line[q] && m < (int)sizeof run_error_msg - 1; q++) run_error_msg[m++] = line[q];
            const char *suf = " est introuvable.";
            for (int q = 0; suf[q] && m < (int)sizeof run_error_msg - 1; q++) run_error_msg[m++] = suf[q];
            run_error_msg[m] = '\0';
            serial_write("wm: run error not found '");
            serial_write(line);
            serial_write("'\n");
            painted_once = 0;
            return 1;
        }
        run_error = 0;
        run_error_msg[0] = '\0';
        run_close();
        /* save to history */
        if (run_hist_n < RUN_HIST_MAX) {
            int hi = 0;
            while (line[hi] && hi < RUN_TEXT_MAX - 1) { run_hist[run_hist_n][hi] = line[hi]; hi++; }
            run_hist[run_hist_n][hi] = '\0';
            run_hist_n++;
        } else {
            for (int h = 1; h < RUN_HIST_MAX; h++)
                for (int k = 0; k < RUN_TEXT_MAX; k++) run_hist[h-1][k] = run_hist[h][k];
            int hi = 0;
            while (line[hi] && hi < RUN_TEXT_MAX - 1) { run_hist[RUN_HIST_MAX-1][hi] = line[hi]; hi++; }
            run_hist[RUN_HIST_MAX-1][hi] = '\0';
        }
        serial_write("run: history\n");
        serial_write("wm: run '");
        serial_write(line);
        serial_write("'\n");
            if (line[0] == 'c' && line[1] == 'a' && line[2] == 'l' && line[3] == 'c' && line[4] == '\0') {
                serial_write("shell: running 'calc' from the prompt\n");
                open_fixed(WIN_CALC);
                calcwin_open();
            } else if (line[0] == 'n' && line[1] == 'o' && line[2] == 't' && line[3] == 'e' && line[4] == '\0') {
                serial_write("shell: running 'note' from the prompt\n");
                desktop_open_note(NULL);
            } else if (line[0] == 'm' && line[1] == 'e' && line[2] == 'd' && line[3] == 'i' && line[4] == 'a' && line[5] == '\0') {
                serial_write("shell: running 'media' from the prompt\n");
                desktop_open_media(NULL);
            } else if (strcmp(line, "recorder") == 0) {
                serial_write("shell: running 'recorder' from the prompt\n");
                desktop_open_recorder();
            } else if (line[0] == 'p' && line[1] == 'd' && line[2] == 'f' && line[3] == '\0') {
                serial_write("shell: running 'pdf' from the prompt\n");
                desktop_open_pdf("/docs/demo.pdf");
            } else if (strcmp(line, "installer") == 0) {
                serial_write("shell: running 'installer' from the prompt\n");
                installer_open();
                install_active = 1;
                painted_once = 0;
            } else if (strcmp(line, "eventlog") == 0 || strcmp(line, "eventvwr") == 0) {
                serial_write("shell: running 'eventlog' from the prompt\n");
                desktop_open_eventlog();
            } else if (strcmp(line, "control") == 0 || strcmp(line, "panneau") == 0) {
                serial_write("shell: running 'control' from the prompt\n");
                open_fixed(WIN_CONTROL);
                controlwin_open();
            } else if (strcmp(line, "devmgr") == 0 || strcmp(line, "gestionnaire") == 0) {
                serial_write("shell: running 'devmgr' from the prompt\n");
                desktop_open_devmgr();
            } else if (strcmp(line, "regedit") == 0 || strcmp(line, "reg") == 0) {
                serial_write("shell: running 'regedit' from the prompt\n");
                uac_request("regedit", 1);
            } else if (strcmp(line, "msinfo") == 0 || strcmp(line, "msinfo32") == 0) {
                serial_write("shell: running 'msinfo' from the prompt\n");
                open_fixed(WIN_STATUS);
                wins[WIN_STATUS].title = "Informations système";
                serial_write("msinfo: opened\n");
            } else if (strcmp(line, "snip") == 0 || strcmp(line, "snippingtool") == 0) {
                serial_write("shell: running 'snip' from the prompt\n");
                desktop_open_snip();
            } else if (strcmp(line, "calendar") == 0 || strcmp(line, "calendrier") == 0) {
                serial_write("shell: running 'calendar' from the prompt\n");
                desktop_open_calendar();
            } else if (strcmp(line, "clock") == 0 || strcmp(line, "horloge") == 0) {
                serial_write("shell: running 'clock' from the prompt\n");
                desktop_open_clock();
            } else if (strcmp(line, "video") == 0 || strcmp(line, "vidplay") == 0 || strcmp(line, "lecteurvideo") == 0) {
                serial_write("shell: running 'video' from the prompt\n");
                desktop_open_video();
            } else if (strcmp(line, "camera") == 0) {
                serial_write("shell: running 'camera' from the prompt\n");
                desktop_open_camera();
            } else if (strcmp(line, "contacts") == 0) {
                serial_write("shell: running 'contacts' from the prompt\n");
                desktop_open_contacts();
            } else if (strcmp(line, "phone") == 0 || strcmp(line, "telephone") == 0) {
                serial_write("shell: running 'phone' from the prompt\n");
                desktop_open_phone();
            } else if (strcmp(line, "wincraft") == 0) {
                serial_write("shell: running 'wincraft' from the prompt\n");
                desktop_open_wincraft();
            } else if (strcmp(line, "doom") == 0) {
                serial_write("shell: running 'doom' from the prompt\n");
                desktop_open_doom();
            } else if (strcmp(line, "tetris") == 0) {
                serial_write("shell: running 'tetris' from the prompt\n");
                desktop_open_tetris();
            } else if (strcmp(line, "solitaire") == 0) {
                serial_write("shell: running 'solitaire' from the prompt\n");
                desktop_open_solitaire();
            } else if (strcmp(line, "todo") == 0 || strcmp(line, "taches") == 0) {
                serial_write("shell: running 'todo' from the prompt\n");
                desktop_open_todo();
            } else if (line[0] == 'b' && line[1] == 'r' && line[2] == 'o' && line[3] == 'w' && line[4] == 's' && line[5] == 'e' && line[6] == 'r' && line[7] == '\0') {
                serial_write("shell: running 'browser' from the prompt\n");
                shell_exec_line("browser");
            } else if (strcmp(line, "notepad") == 0 || strcmp(line, "note") == 0) {
                serial_write("shell: running 'notepad' from the prompt\n");
                desktop_open_note(NULL);
            } else if (strcmp(line, "wordpad") == 0 || strcmp(line, "write") == 0) {
                serial_write("shell: running 'wordpad' from the prompt\n");
                desktop_open_wordpad(NULL);
            } else if (strcmp(line, "sticky") == 0) {
                serial_write("shell: running 'sticky' from the prompt\n");
                desktop_open_sticky();
            } else if (strcmp(line, "weather") == 0 || strcmp(line, "meteo") == 0) {
                serial_write("shell: running 'weather' from the prompt\n");
                desktop_open_weather();
            } else if (strcmp(line, "mspaint") == 0 || strcmp(line, "paint") == 0) {
                serial_write("shell: running 'mspaint' from the prompt\n");
                desktop_open_paint(NULL);
            } else if (strcmp(line, "cmd") == 0 || strcmp(line, "command") == 0) {
                serial_write("shell: running 'cmd' from the prompt\n");
                open_fixed(WIN_TERM);
            } else if (strcmp(line, "store") == 0) {
                serial_write("shell: running 'store' from the prompt\n");
                desktop_open_store();
            } else if (strcmp(line, "terminal") == 0 || strcmp(line, "wt") == 0) {
                serial_write("shell: running 'terminal' from the prompt\n");
                desktop_open_terminal_at("");
            } else if (strcmp(line, "explorer2") == 0) {
                serial_write("shell: running 'explorer2' from the prompt\n");
                if (!wins[WIN_EXPLORER2].open) explorer_reset_instance(1);
                open_fixed(WIN_EXPLORER2);
                explorer_open_at_inst(1, "docs");
                serial_write("wm: explorer window new 2\n");
                klog("wm: explorer window new 2");
            } else if (strcmp(line, "explorer") == 0) {
                serial_write("shell: running 'explorer' from the prompt\n");
                explorer_open_at("");
                wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
            } else if (vfs_exists(line)) {
                if (vfs_isdir(line)) {
                    serial_write("shell: running explorer on path\n");
                    explorer_open_at(line);
                    wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
                } else {
                    const char *dot = NULL;
                    for (int i = 0; line[i]; i++) if (line[i] == '.') dot = &line[i];
                    if (dot && (strcmp(dot, ".bmp") == 0 || strcmp(dot, ".png") == 0 || strcmp(dot, ".paint2") == 0 ||
                                strcmp(dot, ".BMP") == 0 || strcmp(dot, ".PNG") == 0 || strcmp(dot, ".PAINT2") == 0)) {
                        serial_write("shell: running paint on file\n");
                        desktop_open_paint(line);
                    } else if (dot && (strcmp(dot, ".rtf") == 0 || strcmp(dot, ".RTF") == 0)) {
                        serial_write("shell: running wordpad on file\n");
                        desktop_open_wordpad(line);
                    } else {
                        serial_write("shell: running notepad on file\n");
                        desktop_open_note(line);
                    }
                }
            } else {
                shell_exec_line(line);
            }
        return 1;
    }

    if (ch == 0x1E) { /* up arrow: older history */
        if (run_hist_n > 0) {
            if (run_hist_pos < run_hist_n - 1) run_hist_pos++;
            int idx = run_hist_n - 1 - run_hist_pos;
            if (idx >= 0 && idx < run_hist_n) {
                int i = 0;
                while (run_hist[idx][i] && i < RUN_TEXT_MAX - 1) { run_text[i] = run_hist[idx][i]; i++; }
                run_text[i] = '\0';
                run_len = i;
                run_dirty = 1;
                serial_write("run: history\n");
            }
        }
        return 1;
    }
    if (ch == 0x1F) { /* down arrow: newer history */
        if (run_hist_pos > 0) {
            run_hist_pos--;
            int idx = run_hist_n - 1 - run_hist_pos;
            int i = 0;
            while (run_hist[idx][i] && i < RUN_TEXT_MAX - 1) { run_text[i] = run_hist[idx][i]; i++; }
            run_text[i] = '\0';
            run_len = i;
            run_dirty = 1;
            serial_write("run: history\n");
        } else {
            run_hist_pos = -1;
            run_text[0] = '\0';
            run_len = 0;
            run_dirty = 1;
        }
        return 1;
    }
    if (ch == '\t') { /* Tab completion */
        static const char *const cmds[] = { "explorer", "notepad", "calc", "control", "reg", "cmd", "store", "terminal" };
        int ncmd = 8;
        int matches = 0, mi = -1;
        for (int c = 0; c < ncmd; c++) {
            int hit = 1;
            for (int k = 0; cmds[c][k] && run_text[k]; k++) {
                if (cmds[c][k] != run_text[k]) { hit = 0; break; }
            }
            /* prefix match: run_text must be prefix of cmd */
            if (hit && run_text[0]) {
                /* ensure run_text is prefix */
                int plen = 0; while (run_text[plen]) plen++;
                int ok = 1;
                for (int k = 0; k < plen; k++) if (cmds[c][k] != run_text[k]) { ok = 0; break; }
                if (ok) { matches++; mi = c; }
            }
        }
        if (matches == 1 && mi >= 0) {
            int i = 0;
            while (cmds[mi][i]) { run_text[i] = cmds[mi][i]; i++; }
            run_text[i] = '\0';
            run_len = i;
            run_dirty = 1;
            serial_write("run: complete ");
            serial_write(cmds[mi]);
            serial_write("\n");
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
        run_error = 0;
        run_error_msg[0] = '\0';
        run_dirty = 1;
    }
    return 1;
    }

    /* A focused sticky note owns the keyboard while no editor or modal field
     * is above it; Escape releases it back to the desktop. */
    if (sticky_typing() && sticky_key(ch)) {
        painted_once = 0;
        return 1;
    }

    if (desk_msg_open) return desk_msg_key(ch);
    if (desk_openwith) return desk_openwith_key(ch);
    if (desk_props_open) {
        if (ch == 27 || ch == '\n' || ch == ' ' || ch == '\r') desk_props_close();
        return 1;
    }
    if (clip_hist_open && (ch == 27 || ch == '\n' || ch == ' ' || ch == '\r')) {
        clip_hist_open = 0;
        painted_once = 0;
        klog("wm: clipboard history closed");
        return 1;
    }

    if (appmenu_open) {
        if (ch == 27) { appmenu_close(); return 1; }
        if (ch == 0x1E || ch == 0x1F || ch == 0x1C || ch == 0x1D) {
            int fwd = (ch == 0x1F || ch == 0x1D);
            appmenu_sel = (appmenu_sel + (fwd ? 1 : 3)) % 4;
            serial_write("wm: app menu row ");
            serial_write_dec((uint64_t)appmenu_sel);
            serial_write(" ");
            serial_write(appmenu_names[appmenu_sel]);
            serial_write("\n");
            painted_once = 0;
            return 1;
        }
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            appmenu_activate(appmenu_sel);
            return 1;
        }
        return 1;
    }
    if (sysmenu_mode) {
        if (ch == 27) { sysmenu_end(0); return 1; }
        if (ch == '\n' || ch == '\r' || ch == ' ') { sysmenu_end(1); return 1; }
        if (ch == 0x1E || ch == 0x1F || ch == 0x1C || ch == 0x1D) {
            int id = sysmenu_win;
            if (id >= 0 && id < WIN_TOTAL && wins[id].open) {
                struct window *w = &wins[id];
                int W = gfx_width(), H = gfx_height();
                if (sysmenu_mode == 1) {
                    if (ch == 0x1E) w->y -= 16;
                    else if (ch == 0x1F) w->y += 16;
                    else if (ch == 0x1C) w->x -= 16;
                    else w->x += 16;
                    if (w->x < 0) w->x = 0;
                    if (w->y < 0) w->y = 0;
                    if (w->x + w->w > W) w->x = W - w->w;
                    if (w->y + w->h > H - TASKBAR_H) w->y = H - TASKBAR_H - w->h;
                    if (w->x < 0) w->x = 0;
                    if (w->y < 0) w->y = 0;
                    serial_write("wm: system menu moved x=");
                    serial_write_dec((uint64_t)w->x);
                    serial_write(" y=");
                    serial_write_dec((uint64_t)w->y);
                    serial_write("\n");
                } else {
                    if (ch == 0x1C) w->w -= 16;
                    else if (ch == 0x1D) w->w += 16;
                    else if (ch == 0x1E) w->h -= 16;
                    else w->h += 16;
                    if (w->w < MIN_W) w->w = MIN_W;
                    if (w->h < MIN_H) w->h = MIN_H;
                    if (w->x + w->w > W) w->w = W - w->x;
                    if (w->y + w->h > H - TASKBAR_H) w->h = H - TASKBAR_H - w->y;
                    if (w->w < MIN_W) w->w = MIN_W;
                    if (w->h < MIN_H) w->h = MIN_H;
                    serial_write("wm: system menu resized w=");
                    serial_write_dec((uint64_t)w->w);
                    serial_write(" h=");
                    serial_write_dec((uint64_t)w->h);
                    serial_write("\n");
                }
                painted_once = 0;
            }
            return 1;
        }
        return 1;
    }
    if (ctx_open && ch == 27) {
        if (ctx_kbd && ctx_sub >= 0) {
            ctx_sub = -1;
            ctx_sub_sel = -1;
            serial_write("wm: context key up menu\n");
            painted_once = 0;
            return 1;
        }
        ctx_close();
        return 1;
    }
    if (ctx_open) {
        int rows = ctx_rows();
        int W = gfx_width(), H = gfx_height();
        if (ch == 0x1F || ch == 0x1E ||
            (ctx_kind == CTX_TITLE && (ch == 0x1C || ch == 0x1D))) {
            ctx_kbd = 1;
            int fwd = (ch == 0x1F || ch == 0x1D);
            if (ctx_sub >= 0) {
                int n = ctx_sub_count();
                if (ctx_sub_sel < 0) ctx_sub_sel = 0;
                else ctx_sub_sel = (ctx_sub_sel + (fwd ? 1 : n - 1)) % n;
                serial_write("wm: context key sub ");
                serial_write_dec((uint64_t)ctx_sub_sel);
                serial_write("\n");
            } else {
                if (ctx_sel < 0) ctx_sel = fwd ? 0 : rows - 1;
                else ctx_sel = (ctx_sel + (fwd ? 1 : rows - 1)) % rows;
                serial_write("wm: context key row ");
                serial_write_dec((uint64_t)ctx_sel);
                serial_write(" ");
                serial_write(ctx_label(ctx_sel));
                serial_write("\n");
                if (ctx_kind == CTX_TITLE) {
                    serial_write("wm: system menu row ");
                    serial_write_dec((uint64_t)ctx_sel);
                    serial_write(" ");
                    serial_write(ctx_label(ctx_sel));
                    serial_write("\n");
                }
            }
            painted_once = 0;
            return 1;
        }
        if (ch == 0x1D && ctx_sub < 0 && (ctx_kind == CTX_DESKTOP || ctx_kind == CTX_TASKBAR)) {
            ctx_kbd = 1;
            if (ctx_kind == CTX_TASKBAR) {
                if ((ctx_sel < 0 || ctx_sel == 0) && ctx_tb_sub_open()) {
                    serial_write("wm: context key submenu fenetres\n");
                    painted_once = 0;
                    return 1;
                }
            } else if (ctx_sel == 0 || ctx_sel == 1 || ctx_sel == 3) {
                ctx_sub = ctx_sel == 0 ? 0 : (ctx_sel == 1 ? 1 : 2);
                ctx_sub_sel = 0;
                serial_write("wm: context key submenu ");
                serial_write(ctx_sub == 0 ? "affichage" : ctx_sub == 1 ? "trier" : "nouveau");
                serial_write("\n");
                painted_once = 0;
                return 1;
            }
        }
        if (ch == 0x1C && ctx_kbd && ctx_sub >= 0) {
            ctx_sub = -1;
            ctx_sub_sel = -1;
            serial_write("wm: context key up menu\n");
            painted_once = 0;
            return 1;
        }
        if ((ch == '\n' || ch == '\r' || ch == ' ') && ctx_kbd) {
            if (ctx_sub >= 0) {
                int item = ctx_sub_sel < 0 ? 0 : ctx_sub_sel;
                serial_write("wm: context key activate sub ");
                serial_write_dec((uint64_t)item);
                serial_write("\n");
                ctx_sub_act(item, W, H);
                return 1;
            }
            int row = ctx_sel < 0 ? 0 : ctx_sel;
            serial_write("wm: context key activate row ");
            serial_write_dec((uint64_t)row);
            serial_write(" ");
            serial_write(ctx_label(row));
            serial_write("\n");
            if (ctx_kind == CTX_TITLE) {
                serial_write("wm: system menu activate row ");
                serial_write_dec((uint64_t)row);
                serial_write(" ");
                serial_write(ctx_label(row));
                serial_write("\n");
            }
            ctx_act(row, W, H);
            return 1;
        }
    }
    {
        int fid = focused();
        int fk = fid >= 0 ? wins[fid].kind : -1;
        if (fk == WIN_TRASH) {
            trashwin_key(ch);
            painted_once = 0;
            return 1;
        }
        if (fk == WIN_WINCRAFT) {
            wincraft_key(ch);
            painted_once = 0;
            return 1;
        }
        if (fk == WIN_TETRIS) {
            tetris_key(ch);
            painted_once = 0;
            return 1;
        }
        if (fk == WIN_SOLITAIRE) {
            solitaire_key(ch);
            painted_once = 0;
            return 1;
        }
        if (fk == WIN_PAINT) {
            paint_key(ch);
            if (!paint_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_TASKMGR) {
            taskmgr_key(ch);
            if (!taskmgr_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_STORE) {
            storewin_key(ch);
            if (!storewin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_EVENTLOG) {
            eventlog_key(ch);
            if (!eventlog_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CALC) {
            calcwin_key(ch);
            if (!calcwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_NOTE) {
            notewin_key(ch);
            if (!notewin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_MEDIA) {
            mediawin_key(ch);
            if (!mediawin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_PHOTOS) {
            photowin_key(ch);
            if (!photowin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_RECORDER) {
            recorder_key(ch);
            if (!recorder_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_PDF) {
            pdfwin_key(ch);
            if (!pdfwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_WORDPAD) {
            wordpad_key(ch);
            if (!wordpad_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_WEATHER) {
            weatherwin_key(ch);
            if (!weatherwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CONTROL) {
            controlwin_key(ch);
            if (!controlwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_REGEDIT) {
            regedit_key(ch);
            if (!regedit_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_SNIP) {
            snipwin_key(ch);
            if (!snipwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CALENDAR) {
            calendarwin_key(ch);
            if (!calendarwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CLOCK) {
            clockwin_key(ch);
            if (!clockwin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_VIDEO) {
            videowin_key(ch);
            if (!videowin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CAMERA) {
            camerawin_key(ch);
            if (!camerawin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_CONTACTS) {
            contactswin_key(ch);
            if (!contactswin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_PHONE) {
            phonewin_key(ch);
            if (!phonewin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_TODO) {
            todowin_key(ch);
            if (!todowin_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
        if (fk == WIN_EXPLORER) {
            int ei = wins[fid].ex_inst;
            int r = 1;
            if (explorer_ctx_menu_open()) {
                if (explorer_key_inst(ei, ch)) { painted_once = 0; return 1; }
            }
            if (!explorer_typing_inst(ei)) {
                static int ex_csi = 0;
                if (ex_csi == 0) {
                    if (ch == 27) { ex_csi = 1; return 1; }
                } else if (ex_csi == 1) {
                    if (ch == '[') { ex_csi = 2; return 1; }
                    ex_csi = 0;
                } else {
                    /* ex_csi 2: right after "ESC [", 3: inside the numeric
                     * parameters. Shift/Ctrl+arrow arrive as ESC [ 1 ; 2 B
                     * and friends; the modifier itself is still held in
                     * keyboard_shift_down()/keyboard_ctrl_down(). */
                    if (ch == 'A' || ch == 'B' || ch == 'C' || ch == 'D') {
                        ex_csi = 0;
                        explorer_tree_key_inst(ei, ch);
                        painted_once = 0;
                        return 1;
                    }
                    /* Parameter bytes ("1;5", "1;2", ...) lead to the final
                     * A/B/C/D byte which selects the arrow key. */
                    if ((ch >= '0' && ch <= '9') || ch == ';') {
                        ex_csi = 3;
                        return 1;
                    }
                    ex_csi = 0;
                }
                if (ex_csi == 0 && ch == '\n') {
                    if (explorer_tree_key_inst(ei, ch)) { painted_once = 0; return 1; }
                }
            }
            if (ch == 'r' || ch == 'R') explorer_restore_selected_inst(ei);
            else if (ch == 'a' || ch == 'A') explorer_restore_all_inst(ei);
            else if (ch == 'e' || ch == 'E') explorer_empty_prompt_inst(ei);
            else if (ch == 1) explorer_select_all_inst(ei); /* Ctrl+A */
            else if (ch == 12 || ch == 20 || ch == 23) explorer_key_inst(ei, ch); /* Ctrl+L/T/W */
            else if (ch == 14) explorer_new_folder_inst(ei); /* Ctrl+Shift+N */
            else if (ch == 16) explorer_toggle_details_inst(ei); /* Ctrl+Shift+P */
            else if (ch == 8 || ch == 127) explorer_go_parent_inst(ei); /* Backspace */
            else if (ch == ' ') explorer_key_inst(ei, ch); /* Espace: cocher/decocher la ligne */
            else r = 0;
            if (r) {
                if (explorer_take_close(ei)) close_window(fid);
                painted_once = 0; return 1;
            }
        }
        if (fk == WIN_DEVMGR) {
            devmgr_key(ch);
            if (!devmgr_active()) close_window(fid); else painted_once = 0;
            return 1;
        }
    }

    if (notif_open && ch == 27) {
        notif_close();
        return 1;
    }
    if (tv_open && ch == 27) {
        tv_open = 0;
        painted_once = 0;
        return 1;
    }
    if (toast_open && ch == 27) {
        toast_open = 0;
        painted_once = 0;
        return 1;
    }
    if (sw_open && ch == 27) {
        sw_open = 0;
        painted_once = 0;
        serial_write("wm: switcher cancelled\n");
        serial_write("wm: alt tab cancel\n");
        return 1;
    }
    if (snap_layout_open && ch == 27) {
        snap_layout_open = 0;
        snap_layout_pinned = 0;
        snap_layout_win = -1;
        painted_once = 0;
        return 1;
    }

    /* Desktop file: Enter opens */
    if (sel_desktop_file >= 0 && ch == '\n' && !ctx_open && !notif_open &&
        !startmenu_is_open() && !run_open) {
        int i = sel_desktop_file;
        char path[128]; int pi = 0;
        const char *root = "/Bureau/";
        for (int q = 0; root[q]; q++) path[pi++] = root[q];
        for (int q = 0; desktop_files[i].name[q] && pi < 120; q++) path[pi++] = desktop_files[i].name[q];
        path[pi] = '\0';
        if (desktop_files[i].is_dir) {
            explorer_open_at(path);
            wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
        } else {
            desktop_open_file(path);
        }
        sel_desktop_file = -1;
        painted_once = 0;
        return 1;
    }
    /* Don't consume Enter for desktop icon when a window is open */
    if (sel_icon >= 0 && ch == '\n' && !ctx_open && !notif_open &&
        !startmenu_is_open() && !run_open) {
        int i = sel_icon;
        if (!icon_removed[i]) {
            if (shell_icon_is_installer(i)) {
                open_installer_from_icon(i);
                sel_icon = -1;
                return 1;
            }
            struct window *w = &wins[icons[i].win];
            if (w->kind == WIN_EXPLORER) explorer_open_at("docs");
            if (w->kind == WIN_CAMERA) camerawin_open();
            if (w->kind == WIN_CONTACTS) contactswin_open();
            if (w->kind == WIN_PHONE) phonewin_open();
            if (w->kind == WIN_TODO) todowin_open();
            if (w->kind == WIN_CALC) {
                open_fixed(WIN_CALC);
                calcwin_open();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return 1;
            }
            if (desktop_open_icon_app(i)) {
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return 1;
            }
            w->open = 1; w->min = 0; w->anim_min = 0;
            if (w->kind == WIN_EXPLORER || w->kind == WIN_SETTINGS || w->kind == WIN_PROGRAM)
                serial_write(w->kind == WIN_EXPLORER ? "wm: explorer opened\n"
                          : w->kind == WIN_SETTINGS ? "wm: settings opened\n"
                          : "wm: browser opened\n");
            if (w->kind == WIN_EXPLORER) desktop_notify(tr("app_explorer"), tr("window_opened"), WIN_EXPLORER);
            if (w->kind == WIN_SETTINGS) desktop_notify(tr("app_settings_notif"), tr("window_opened"), WIN_SETTINGS);
            if (icons[i].label[0] == 'N') { /* Navigateur */
                shell_exec_line("browser");
                sel_icon = -1;
            }
            w->anim_open = anim_clock(); w->paint_slide = ANIM_TRAVEL;
            raise_window(icons[i].win);
            klog("wm: %s opened from icon", icons[i].label);
            klog("wm: window opened from icon");
            sel_icon = -1;
        }
        painted_once = 0;
        return 1;
    }

    if (search_open) {
        if (search_esc_state == 1) {
            if (ch == '[') { search_esc_state = 2; return 1; }
            search_esc_state = 0;
            if (ch == 27) { search_close(); return 1; }
        } else if (search_esc_state == 2) {
            search_esc_state = 0;
            if (ch == 'A') { if (search_sel > 0) search_sel--; return 1; }
            if (ch == 'B') { if (search_sel < search_count - 1) search_sel++; return 1; }
            return 1;
        }
        if (ch == 27) { search_esc_state = 1; search_esc_tick = (unsigned)timer_ticks(); return 1; }
        if (ch == 27) {
            search_close();
            return 1;
        }
        if (ch == '\n') {
            /* open selected result */
            if (search_count > 0 && search_sel >= 0 && search_sel < search_count) {
                int kind = search_result_kind[search_sel];
                if (kind == 1) {
                    /* open matching window */
                    if (ci_contains(search_result_name[search_sel], "commandes")) {
                        for (int w = 0; w < WIN_TOTAL; w++) if (wins[w].kind == WIN_TERM) { wins[w].open=1; wins[w].min=0; raise_window(w); }
                    } else if (ci_contains(search_result_name[search_sel], "Explorateur")) {
                        for (int w = 0; w < WIN_TOTAL; w++) if (wins[w].kind == WIN_EXPLORER) { wins[w].open=1; wins[w].min=0; raise_window(w); }
                    } else if (ci_contains(search_result_name[search_sel], "Param")) {
                        for (int w = 0; w < WIN_TOTAL; w++) if (wins[w].kind == WIN_SETTINGS) { wins[w].open=1; wins[w].min=0; raise_window(w); }
                    } else if (ci_contains(search_result_name[search_sel], "Bloc")) {
                        desktop_open_note(NULL);
                    } else if (ci_contains(search_result_name[search_sel], "Paint")) {
                        shell_exec_line("paint");
                    }
                }
                if (kind == 2) {
                    /* settings page */
                    for (int i = 0; i < WIN_TOTAL; i++)
                        if (wins[i].kind == WIN_SETTINGS) { wins[i].open = 1; wins[i].min = 0; raise_window(i); }
                }
                search_close();
            }
            return 1;
        }
        if (ch == 0x1B) { /* up arrow handled via sys? */ }
        /* arrow keys come as special? We'll handle via desktop_key sys chords? 
           For simplicity, treat 'up'/'down' via special chars 0x1E/0x1F? Not available.
           Use page? Instead handle in desktop_key. */
        if (ch == '\b') {
            if (search_len > 0) { search_len--; search_text[search_len] = '\0'; search_dirty = 1; search_rebuild(); }
            return 1;
        }
        if (ch >= 32 && ch < 127 && search_len < SEARCH_TEXT_MAX - 1) {
            search_text[search_len++] = (char)ch;
            search_text[search_len] = '\0';
            search_dirty = 1;
            search_rebuild();
        }
        return 1;
    }
    return 0;
}

/* --- closing a window, from wherever the command came -----------------
 * The title-bar button, Alt+F4 and the window menu all mean the same thing,
 * so they run the same function. A program window still gives its text slot
 * back and leaves the process alone: dismissing a window is not a signal. */
static void close_window_now(int id)
{
    struct window *w = &wins[id];

    if (sysmenu_mode && sysmenu_win == id)
        sysmenu_mode = 0;
    if (appmenu_open && appmenu_win == id)
        appmenu_close();
    if (drag_win == id) {
        drag_armed = 0;
        dragging = 0;
        drag_win = -1;
    }
    if (resize_win == id) {
        resizing = 0;
        resize_win = -1;
        resize_mask = 0;
    }
    dbl_id = -1;
    drag_was_max = 0;
    if (w->kind == WIN_CALC) {
        calcwin_close();
    }
    if (w->kind == WIN_NOTE) {
        notewin_close();
    }
    if (w->kind == WIN_PAINT) {
        paint_close();
    }
    if (w->kind == WIN_STORE) {
        storewin_close();
    }
    if (w->kind == WIN_TASKMGR) {
        taskmgr_close();
    }
    if (w->kind == WIN_EVENTLOG) {
        eventlog_close();
    }
    if (w->kind == WIN_MEDIA) {
        mediawin_close();
    }
    if (w->kind == WIN_PHOTOS) {
        photowin_close();
    }
    if (w->kind == WIN_RECORDER) {
        recorder_close();
    }
    if (w->kind == WIN_PDF) {
        pdfwin_close();
    }
    if (w->kind == WIN_WORDPAD) {
        wordpad_close();
    }
    if (w->kind == WIN_WEATHER) {
        weatherwin_close();
    }
    if (w->kind == WIN_CONTROL) {
        controlwin_close();
    }
    if (w->kind == WIN_REGEDIT) {
        regedit_close();
    }
    if (w->kind == WIN_DEVMGR) {
        devmgr_close();
    }
    if (w->kind == WIN_EXPLORER) {
        explorer_reset_instance(w->ex_inst);
    }
    if (w->kind == WIN_SNIP) {
        snipwin_close();
    }
    if (w->kind == WIN_CALENDAR) {
        calendarwin_close();
    }
    if (w->kind == WIN_CLOCK) {
        clockwin_close();
    }
    if (w->kind == WIN_VIDEO) {
        videowin_close();
    }
    if (w->kind == WIN_CAMERA) {
        camerawin_close();
    }
    if (w->kind == WIN_CONTACTS) {
        contactswin_close();
    }
    if (w->kind == WIN_PHONE) {
        phonewin_close();
    }
    if (w->kind == WIN_TODO) {
        todowin_close();
    }
    if (w->kind == WIN_WINCRAFT) {
        wincraft_close();
    }
    if (w->kind == WIN_DOOM) {
        if (game_mouse_capture) {
            game_mouse_capture = 0;
            mouse_capture(0);
            serial_write("wm: doom mouse capture off\n");
        }
        doom_focus_lost();
        doom_close();
    }
    if (w->kind == WIN_TETRIS) {
        tetris_focus_lost();
        tetris_close();
    }
    if (w->kind == WIN_SOLITAIRE) {
        solitaire_focus_lost();
        solitaire_close();
    }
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
    w->open = 0; w->min = 0; w->max = 0; w->fullscreen = 0; w->snap = SNAP_NONE;
    w->anim_open = 0; w->anim_min = 0; w->anim_close = 0; w->paint_close_anim = 0;
    klog("wm: window closed");
}

/* Closing a window runs a short shrink-and-slide toward the taskbar before the
 * real teardown, unless animations are off. The teardown itself is
 * close_window_now(); a second close request during the transition is ignored. */
static void close_window(int id)
{
    struct window *w = &wins[id];
    if (!w->open || w->anim_close != 0)
        return;
    if (w->kind == WIN_NOTE) {
        if (notewin_request_close()) { painted_once = 0; return; }
    }
    if (w->kind == WIN_WORDPAD) {
        if (wordpad_request_close()) { painted_once = 0; return; }
    }
    if (w->kind == WIN_PAINT) {
        if (paint_request_close()) { painted_once = 0; return; }
    }
    if (!ui_anim) {
        close_window_now(id);
        return;
    }
    dbl_id = -1;
    drag_was_max = 0;
    w->anim_close = anim_clock();
    w->paint_close_anim = 0;
    serial_write("wm: window closing '");
    serial_write(w->title ? w->title : "");
    serial_write("'\n");
    klog("wm: window closing");
    painted_once = 0;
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
            serial_write("wm: title rect ");
            serial_write_dec((uint64_t)w->x);
            serial_write(",");
            serial_write_dec((uint64_t)w->y);
            serial_write(",");
            serial_write_dec((uint64_t)w->w);
            serial_write(",");
            serial_write_dec((uint64_t)w->h);
            serial_write("\n");
            desktop_persist_windows();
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
    const char *sn = (w->snap == SNAP_LEFT) ? "gauche" :
                     (w->snap == SNAP_RIGHT) ? "droite" :
                     (w->snap == SNAP_TL || w->snap == SNAP_TR) ? "max" : "normal";
    klog("wm: snap %s", sn);
    desktop_persist_windows();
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
/* --- Quick Link menu (Win+X) ------------------------------------------- */

static const char *const ql_log_names[QL_ROWS] = {
    "terminal", "explorer", "search", "settings",
    "taskmgr", "network", "display", "power"
};
static const char *const ql_label_keys[QL_ROWS] = {
    "ql_terminal", "ql_explorer", "ql_search", "ql_settings",
    "ql_taskmgr", "ql_network", "ql_display", "ql_power"
};
static const enum wc_icon ql_icons[QL_ROWS] = {
    WC_ICON_TERMINAL, WC_ICON_EXPLORER, WC_ICON_SEARCH, WC_ICON_SETTINGS,
    WC_ICON_SYSTEM, WC_ICON_NETWORK, WC_ICON_DESKTOP, WC_ICON_POWER
};

static int quicklink_height(void)
{
    return QL_PAD * 2 + QL_ROWS * QL_ROW + 16;
}

static int quicklink_row_y(int y, int row)
{
    int ry = y + QL_PAD + row * QL_ROW;
    if (row >= 3) ry += 8;
    if (row >= 7) ry += 8;
    return ry;
}

static void quicklink_rect(int W, int H, int *x, int *y, int *w, int *h)
{
    *w = QL_W;
    *h = quicklink_height();
    *x = 12;
    *y = H - TASKBAR_H - *h - 10;
    if (*y < 4) *y = 4;
    if (*x + *w > W) *x = W - *w - 4;
    if (*x < 4) *x = 4;
}

static int quicklink_row_at(int mx, int my, int W, int H)
{
    int x, y, w, h;
    quicklink_rect(W, H, &x, &y, &w, &h);
    if (mx < x + 4 || mx >= x + w - 4) return -1;
    for (int i = 0; i < QL_ROWS; i++) {
        int ry = quicklink_row_y(y, i);
        if (my >= ry && my < ry + QL_ROW - 2) return i;
    }
    return -1;
}

static void quicklink_close(void)
{
    if (!quicklink_open) return;
    quicklink_open = 0;
    quicklink_kbd = 0;
    quicklink_sel = 0;
    painted_once = 0;
    serial_write("wm: quicklink closed\n");
}

static void quicklink_activate(int row, int W, int H)
{
    if (row < 0 || row >= QL_ROWS) return;
    quicklink_open = 0;
    quicklink_kbd = 0;
    quicklink_sel = row;
    painted_once = 0;
    serial_write("wm: quicklink action ");
    serial_write(ql_log_names[row]);
    serial_write("\n");
    if (row == 0) {
        desktop_open_terminal_at("");
    } else if (row == 1) {
        open_fixed(WIN_EXPLORER);
        explorer_open_at("docs");
        serial_write("wm: explorer opened\n");
    } else if (row == 2) {
        search_open_box();
    } else if (row == 3) {
        open_fixed(WIN_SETTINGS);
        settings_open_page(0);
        serial_write("wm: settings opened\n");
    } else if (row == 4) {
        desktop_open_taskmgr();
    } else if (row == 5) {
        open_fixed(WIN_SETTINGS);
        settings_open_page(2);
        serial_write("wm: settings opened\n");
    } else if (row == 6) {
        open_fixed(WIN_SETTINGS);
        settings_open_page(6);
        serial_write("wm: settings opened\n");
    } else {
        power_screen_open();
    }
    (void)W;
    (void)H;
}

static void draw_quicklink(int W, int H)
{
    int x, y, w, h;
    quicklink_rect(W, H, &x, &y, &w, &h);
    int mx = mouse_x(), my = mouse_y();
    int hot = quicklink_row_at(mx, my, W, H);
    if (hot < 0 && quicklink_kbd) hot = quicklink_sel;
    gfx_shadow_round(x, y, w, h, WIN_RADIUS, 22, 7, 150);
    gfx_round_rect(x, y, w, h, WIN_RADIUS, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, w - 2, h - 2, WIN_RADIUS - 1, C_BODY);
    int sep1 = y + QL_PAD + 3 * QL_ROW + 3;
    int sep2 = y + QL_PAD + 3 * QL_ROW + 8 + 4 * QL_ROW + 3;
    gfx_fill(x + 10, sep1, w - 20, 1, C_CHROME_EDGE);
    gfx_fill(x + 10, sep2, w - 20, 1, C_CHROME_EDGE);
    for (int i = 0; i < QL_ROWS; i++) {
        int ry = quicklink_row_y(y, i);
        if (i == hot) gfx_round_rect(x + 4, ry, w - 8, QL_ROW - 2, 4, C_HOVER);
        gfx_blit_argb(wc_icon_pixels(ql_icons[i], 16), 16, x + 14, ry + 8);
        gfx_text_ui(x + 42, ry + 8, tr(ql_label_keys[i]), C_INK);
    }
}

void desktop_clipboard_history_push(const char *text, int len)
{
    if (!text || len <= 0) return;
    if (len > 2047) len = 2047;
    /* dedup: if identical to top entry, skip */
    if (clip_hist_count > 0 && clip_hist_len[0] == len) {
        int same = 1;
        for (int i = 0; i < len; i++) if (clip_hist[0][i] != text[i]) { same = 0; break; }
        if (same) return;
    }
    /* shift */
    for (int i = CLIP_HIST_N - 1; i > 0; i--) {
        clip_hist_len[i] = clip_hist_len[i-1];
        clip_hist_pinned[i] = clip_hist_pinned[i-1];
        for (int j = 0; j < clip_hist_len[i]; j++) clip_hist[i][j] = clip_hist[i-1][j];
        clip_hist[i][clip_hist_len[i]] = '\0';
    }
    clip_hist_len[0] = len;
    clip_hist_pinned[0] = 0;
    for (int i = 0; i < len; i++) clip_hist[0][i] = text[i];
    clip_hist[0][len] = '\0';
    if (clip_hist_count < CLIP_HIST_N) clip_hist_count++;
    clip_hist_save();
}

void desktop_key(int ev)
{
    if (!gfx_ready())
        return;
    if (screensaver_active) {
        screensaver_active = 0;
        screensaver_shown = 0;
        last_input_tick = timer_ticks();
        painted_once = 0;
        serial_write("wm: screen off wake key\n");
        serial_write("wm: screensaver wake key\n");
        klog("wm: screen off wake key");
        klog("wm: screensaver wake key");
        login_lock();
        return;
    }
    last_input_tick = timer_ticks();

    int W = gfx_width();
    int H = gfx_height();

    if (ev == WC_SYS_SNIP) {
        serial_write("wm: shortcut Win+Shift+S\n");
        snip_quick_start();
        return;
    }
    if (snip_mode) {
        if (ev == WC_SYS_ESCAPE) {
            snip_mode = 0;
            snip_dragging = 0;
            snip_hover_ok = 0;
            serial_write("snipping: cancelled\n");
            klog("wm: snip cancelled");
            snip_restore_tool();
            painted_once = 0;
        }
        return;
    }

    /* A shortcut acts somewhere else on the desktop, so the calendar flyout -
     * the only panel that can sit in front of the work area here - closes
     * first. The Alt release is exempt: it ends the switcher, and a panel
     * dismissed by letting go of a modifier a user pressed minutes earlier
     * would be surprising. */
    if (ev != WC_SYS_ALT_UP) {
        cal_close_panel();
        if (tray_hidden_open) {
            tray_hidden_open = 0;
            painted_once = 0;
            klog("wm: tray hidden closed");
        }
    }
    if (quicklink_open && ev != WC_SYS_QUICKLINK && ev != WC_SYS_ALT_UP && ev != WC_SYS_ESCAPE)
        quicklink_close();

    if (login_active)
        return;                /* the lock screen owns every desktop chord */
    if (fileclip_modal())
        return;                /* an overwrite prompt or progress window owns input */
    if (install_active) {
        if (ev == WC_SYS_ESCAPE) {
            installer_key(27);
            if (!installer_active()) { install_active = 0; painted_once = 0; }
        }
        return;
    }
    if (secure_open) {
        if (ev == WC_SYS_ESCAPE) {
            secure_open = 0;
            painted_once = 0;
            serial_write("wm: secure cancel\n");
        }
        return;
    }

    switch (ev) {
    case WC_SYS_LOCK:
        serial_write("wm: shortcut Win+L\n");
        serial_write("wm: hotkey win-l\n");
        login_lock();
        painted_once = 0;
        break;

    case WC_SYS_LOCK_ALT:
        serial_write("wm: shortcut Ctrl+Alt+L\n");
        serial_write("wm: hotkey ctrl-alt-l\n");
        login_lock();
        painted_once = 0;
        break;

    case WC_SYS_ALT_TAB:
        serial_write("wm: hotkey alt-tab\n");
        painted_once = 0;
        if (!settings_mt_alttab()) { serial_write("wm: alt-tab disabled\n"); break; }
        if (!sw_open) {
            /* Freeze the ring: front to back, visible windows only. Minimised
             * ones are in the taskbar and closed ones do not exist; a switcher
             * that offered either would be listing something a user cannot
             * have. Fewer than two is not a switch, it is a no-op, and saying
             * so once is better than an overlay with one row in it. */
            sw_n = 0;
            for (int i = WIN_TOTAL - 1; i >= 0; i--) {
                struct window *w = &wins[order[i]];
                if (w->open)
                    sw_ids[sw_n++] = order[i];
            }
            if (sw_n < 2) {
                klog("wm: alt-tab needs two windows");
                return;
            }
            sw_open = 1;
            sw_preview_logged = 0;
            sw_sel = 1;          /* the one behind the front, as Windows does */
            sw_log_order();
            serial_write("wm: alt tab open\n");
            klog("wm: alttab");
            klog("wm: alttab preview %s", wins[sw_ids[sw_sel]].title);
        } else {
            sw_sel = (sw_sel + 1) % sw_n;
        }
        klog("wm: alttab preview %s", wins[sw_ids[sw_sel]].title);
        serial_write("wm: switcher '");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("'\n");
        serial_write("wm: alt tab select ");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("\n");
        break;

    case WC_SYS_ALT_TAB_BACK:
        if (!settings_mt_alttab()) { serial_write("wm: alt-tab disabled\n"); break; }
        if (!sw_open) {
            sw_n = 0;
            for (int i = WIN_TOTAL - 1; i >= 0; i--) {
                struct window *w = &wins[order[i]];
                if (w->open)
                    sw_ids[sw_n++] = order[i];
            }
            if (sw_n < 2) {
                klog("wm: alt-tab needs two windows");
                return;
            }
            sw_open = 1;
            sw_preview_logged = 0;
            sw_sel = sw_n - 1;
            sw_log_order();
            serial_write("wm: alt tab open\n");
            klog("wm: alttab");
            klog("wm: alttab preview %s", wins[sw_ids[sw_sel]].title);
        } else {
            sw_sel = (sw_sel - 1 + sw_n) % sw_n;
        }
        klog("wm: alttab preview %s", wins[sw_ids[sw_sel]].title);
        serial_write("wm: switcher '");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("'\n");
        serial_write("wm: alt tab select ");
        serial_write(wins[sw_ids[sw_sel]].title);
        serial_write("\n");
        break;

    case WC_SYS_NAV_UP:
        serial_write("wm: shortcut Alt+Up\n");
        if (focused() == WIN_EXPLORER) {
            explorer_go_parent();
            painted_once = 0;
        }
        break;

    case WC_SYS_ALT_UP:
        /* Only a release that ends an open switcher does anything: Alt on its
         * own is a modifier, not a command, and must stay silent. */
        if (!sw_open)
            return;
        sw_open = 0;
        int sid = sw_ids[sw_sel];
        wins[sid].min = 0;
        wins[sid].anim_min = 0;
        raise_window(sid);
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
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; klog("wm: power menu closed"); }
        if (startmenu_is_open()) {
            startmenu_close();
            anim_menu_start = 0;
            break;
        }
        startmenu_open(W, H);
        anim_menu_start = anim_clock();
        menu_paint_slide = ANIM_TRAVEL;
        serial_write("wm: anim menu start tick ");
        serial_write_dec(anim_menu_start);
        serial_write("\n");
        break;

    case WC_SYS_TASKMGR:
        serial_write("wm: shortcut Ctrl+Shift+Esc\n");
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; klog("wm: power menu closed"); }
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        desktop_open_taskmgr();
        break;

    case WC_SYS_CTRL_ESC:
        serial_write("wm: hotkey ctrl-esc\n");
        if (!startmenu_is_open()) {
            startmenu_open(W, H);
            anim_menu_start = anim_clock();
            menu_paint_slide = ANIM_TRAVEL;
        }
        break;

    case WC_SYS_DESKTOP:
        /* Win+D: the same action row the start menu offers, reached from the
         * keyboard. One function, so the two entry points cannot disagree
         * about what "show desktop" means or which windows come back. The
         * panel, if it was open, goes away first: a shortcut that acts on the
         * desktop must not leave a modal-looking menu in front of the result. */
        if (startmenu_is_open()) {
            startmenu_close();
            anim_menu_start = 0;
        }
        serial_write("wm: shortcut Win+D\n");
        serial_write("wm: hotkey win-d\n");
        toggle_show_desktop();
        break;

    case WC_SYS_EXPLORER:
        serial_write("wm: shortcut Win+E\n");
        serial_write("wm: hotkey win-e\n");
        open_fixed(WIN_EXPLORER);
        explorer_open_at("docs");
        serial_write("wm: explorer opened\n");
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
        if (startmenu_is_open()) {
            startmenu_close();
            anim_menu_start = 0;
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

    case WC_SYS_QUICKLINK: {
        serial_write("wm: shortcut Win+X\n");
        serial_write("wm: hotkey win-x\n");
        if (quicklink_open) { quicklink_close(); break; }
        run_close();
        ctx_close();
        if (tb_ctx_open) { tb_ctx_open = 0; tb_ctx_sel = -1; tb_ctx_kbd = 0; }
        if (qs_open) qs_open = 0;
        if (power_open) power_open = 0;
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (notif_open) notif_close();
        if (search_open) search_close();
        if (clip_hist_open) clip_hist_open = 0;
        quicklink_open = 1;
        quicklink_sel = 0;
        quicklink_kbd = 0;
        painted_once = 0;
        serial_write("wm: quicklink opened\n");
        break;
    }

    case WC_SYS_RUN:
        serial_write("wm: shortcut Win+R\n");
        serial_write("wm: hotkey win-r\n");
        if (run_open)
            run_close();
        else
            run_open_box();
        break;

    case WC_SYS_SEARCH:
        if (notewin_active()) { notewin_find_next(); break; }
        if (wordpad_active()) { wordpad_find_next(); break; }
        serial_write("wm: shortcut Win+S\n");
        if (search_open)
            search_close();
        else
            search_open_box();
        break;

    case WC_SYS_CLIPBOARD_HISTORY:
        serial_write("wm: shortcut Win+V\n");
        clip_hist_open = !clip_hist_open;
        painted_once = 0;
        klog("wm: clipboard history %s entries=%d", clip_hist_open ? "opened" : "closed", clip_hist_count);
        break;

    case WC_SYS_SETTINGS:
        serial_write("wm: shortcut Win+I\n");
        serial_write("wm: hotkey win-i\n");
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (notif_open) notif_close();
        if (cal_open) cal_close_panel();
        open_fixed(WIN_SETTINGS);
        settings_open_page(0);
        serial_write("wm: settings opened\n");
        painted_once = 0;
        break;

    case WC_SYS_NOTIFICATIONS:
        serial_write("wm: shortcut Win+A\n");
        serial_write("wm: hotkey win-a\n");
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (cal_open) cal_close_panel();
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; painted_once = 0; }
        if (notif_open) {
            notif_close();
            klog("wm: notifications closed");
            serial_write("notif: closed\n");
        } else {
            notif_open = 1;
            painted_once = 0;
            klog("wm: notifications opened");
            serial_write("notif: opened\n");
        }
        break;

    case WC_SYS_MINIMIZE_ALL: {
        serial_write("wm: shortcut Win+M\n");
        serial_write("wm: hotkey win-m\n");
        int n = 0;
        for (int i = 0; i < WIN_TOTAL; i++) {
            if (!wins[i].open || wins[i].min) continue;
            wins[i].min = 1;
            wins[i].anim_min = anim_clock();
            wins[i].paint_close = 0;
            n++;
        }
        serial_write("wm: windows minimised ");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
        klog("wm: minimize all windows");
        painted_once = 0;
        break;
    }

    case WC_SYS_NEWDESKTOP:
        if (!settings_mt_vdesk()) { serial_write("wm: virtual desktops disabled\n"); break; }
        if (desktop_count < VDESK_MAX) {
            desktop_count++;
            current_desktop = desktop_count - 1;
            serial_write("wm: virtual desktop created\n");
            serial_write("wm: virtual desktop current ");
            serial_write_dec((uint64_t)(current_desktop + 1));
            serial_write("\n");
        }
        painted_once = 0;
        break;

    case WC_SYS_PREVDESKTOP:
        if (!settings_mt_vdesk()) { serial_write("wm: virtual desktops disabled\n"); break; }
        if (current_desktop > 0) current_desktop--;
        else current_desktop = desktop_count - 1;
        serial_write("wm: virtual desktop prev\n");
        serial_write("wm: virtual desktop current ");
        serial_write_dec((uint64_t)(current_desktop + 1));
        serial_write("\n");
        painted_once = 0;
        break;

    case WC_SYS_NEXTDESKTOP:
        if (!settings_mt_vdesk()) { serial_write("wm: virtual desktops disabled\n"); break; }
        if (current_desktop < desktop_count - 1) current_desktop++;
        else current_desktop = 0;
        serial_write("wm: virtual desktop next\n");
        serial_write("wm: virtual desktop current ");
        serial_write_dec((uint64_t)(current_desktop + 1));
        serial_write("\n");
        painted_once = 0;
        break;

    case WC_SYS_SNAP_LAYOUT: {
        serial_write("wm: shortcut Win+Z\n");
        if (!settings_mt_snap()) { serial_write("wm: snap layouts disabled\n"); break; }
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (tv_open) { tv_open = 0; painted_once = 0; }
        int id = focused();
        if (id < 0) {
            klog("wm: snap layout with no window");
            break;
        }
        snap_layout_open = 1;
        snap_layout_pinned = 1;
        snap_layout_place(id, W, H);
        painted_once = 0;
        klog("wm: snap layout open");
        break;
    }

    case WC_SYS_TASKVIEW:
        serial_write("wm: shortcut Win+Tab\n");
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; klog("wm: power menu closed"); }
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        tv_open = !tv_open;
        painted_once = 0;
        klog(tv_open ? "wm: task view opened" : "wm: task view closed");
        break;

    case WC_SYS_HELP:
        serial_write("wm: help opened\n");
        shell_exec_line("help");
        break;

    case WC_SYS_SECURE:
        serial_write("wm: shortcut Ctrl+Alt+Del\n");
        serial_write("wm: hotkey ctrl-alt-del\n");
        secure_open = 1;
        painted_once = 0;
        serial_write("wm: secure screen opened\n");
        break;

    case WC_SYS_REFRESH:
        serial_write("wm: refresh\n");
        {
            int fid = focused();
            if (fid >= 0 && wins[fid].kind == WIN_NOTE) {
                notewin_key(1001);
                painted_once = 0;
                break;
            }
        }
        if (wins[WIN_EXPLORER].open && !wins[WIN_EXPLORER].min) {
            explorer_refresh();
            painted_once = 0;
        } else if (focused() < 0 && !desktop_typing()) {
            desktop_scan_bureau();
            serial_write("wm: desktop refresh\n");
            painted_once = 0;
        }
        break;

    case WC_SYS_CLOSE:
        serial_write("wm: hotkey alt-f4\n");
        if (appmenu_open) appmenu_close();
        if (sysmenu_mode) sysmenu_end(0);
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
                shutdown_box = 1;
                painted_once = 0;
                klog("wm: shutdown box opened\n");
                break;
            }
            serial_write("wm: shortcut Alt+F4 '");
            serial_write(wins[id].title);
            serial_write("'\n");
            close_window(id);
        }
        break;

    case WC_SYS_MENU:
        serial_write("wm: shortcut alt-space\n");
        {
            int id = focused();
            if (id < 0) {
                klog("wm: system menu with no window");
                break;
            }
            ctx_kind = CTX_TITLE;
            ctx_win = id;
            ctx_x = wins[id].x;
            ctx_y = wins[id].y;
            ctx_sub = -1;
            ctx_open = 1;
            ctx_place(ctx_x, ctx_y, W, H);
            ctx_kbd = 1;
            ctx_sel = -1;
            serial_write("wm: system menu open '");
            serial_write(wins[id].title ? wins[id].title : "");
            serial_write("' rows=");
            serial_write_dec((uint64_t)ctx_rows());
            serial_write("\n");
            serial_write("wm: system menu row 0 ");
            serial_write(ctx_label(0));
            serial_write("\n");
            klog("wm: system menu open");
            painted_once = 0;
        }
        break;

    case WC_SYS_APP_MENU:
    case WC_SYS_ALT_TAP: {
        serial_write(ev == WC_SYS_APP_MENU ? "wm: shortcut F10 menu app\n"
                                           : "wm: shortcut Alt menu app\n");
        int id = focused();
        if (id < 0) {
            klog("wm: app menu with no window");
            break;
        }
        if (appmenu_open) {
            appmenu_close();
            break;
        }
        appmenu_open_for(id, W, H);
        break;
    }

    case WC_SYS_TAB_WINDOW: {
        serial_write("wm: shortcut Tab window\n");
        int f = focused();
        if (f < 0)
            break;
        int pick = -1;
        for (int i = WIN_TOTAL - 1; i >= 0; i--) {
            int id = order[i];
            struct window *w = &wins[id];
            if (id == f || !w->open || w->min || w->anim_close)
                continue;
            if (w->desktop != -1 && w->desktop != current_desktop)
                continue;
            pick = id;
            break;
        }
        if (pick < 0) {
            serial_write("wm: tab window no other\n");
            break;
        }
        raise_window(pick);
        serial_write("wm: tab window '");
        serial_write(wins[pick].title ? wins[pick].title : "");
        serial_write("'\n");
        klog("wm: tab window %s", wins[pick].title ? wins[pick].title : "");
        painted_once = 0;
        break;
    }

    case WC_SYS_MIN_OTHERS: {
        serial_write("wm: shortcut Win+Home\n");
        int f = focused();
        if (f < 0) {
            klog("wm: win-home with no active window");
            break;
        }
        int any = 0, n = 0;
        for (int i = 0; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (i == f || !w->open || w->anim_close) continue;
            if (w->desktop != -1 && w->desktop != current_desktop) continue;
            if (!w->min) any = 1;
        }
        for (int i = 0; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (i == f || !w->open || w->anim_close) continue;
            if (w->desktop != -1 && w->desktop != current_desktop) continue;
            if (any) {
                if (w->min) continue;
                w->min = 1; w->anim_min = anim_clock(); w->paint_close = 0; n++;
            } else {
                if (!w->min) continue;
                w->min = 0; w->anim_min = 0; n++;
            }
        }
        if (any) {
            serial_write("wm: others minimised ");
            serial_write_dec((uint64_t)n);
            serial_write("\n");
            klog("wm: minimize others %d", n);
        } else {
            serial_write("wm: others restored ");
            serial_write_dec((uint64_t)n);
            serial_write("\n");
            klog("wm: restore others %d", n);
        }
        painted_once = 0;
        break;
    }

    case WC_SYS_MOVE_HALF_LEFT:
    case WC_SYS_MOVE_HALF_RIGHT: {
        int right = (ev == WC_SYS_MOVE_HALF_RIGHT);
        serial_write(right ? "wm: shortcut Win+Shift+Right\n"
                           : "wm: shortcut Win+Shift+Left\n");
        int id = focused();
        if (id < 0) {
            klog("wm: move half with no window");
            break;
        }
        struct window *w = &wins[id];
        int work = H - TASKBAR_H;
        if (!w->max && w->snap == SNAP_NONE) {
            w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        }
        if (w->max)
            set_maximised(w, 0, W, H);
        int nx = right ? W / 2 : 0;
        int ny = w->y;
        if (ny < 0) ny = 0;
        if (ny + w->h > work) ny = work - w->h;
        if (ny < 0) ny = 0;
        w->x = nx;
        w->y = ny;
        w->max = 0;
        w->snap = right ? SNAP_RIGHT : SNAP_LEFT;
        serial_write("wm: moved half ");
        serial_write(right ? "right" : "left");
        serial_write(" x="); serial_write_dec((uint64_t)w->x);
        serial_write(" y="); serial_write_dec((uint64_t)w->y);
        serial_write(" w="); serial_write_dec((uint64_t)w->w);
        serial_write(" h="); serial_write_dec((uint64_t)w->h);
        serial_write("\n");
        serial_write("wm: title rect ");
        serial_write_dec((uint64_t)w->x);
        serial_write(",");
        serial_write_dec((uint64_t)w->y);
        serial_write(",");
        serial_write_dec((uint64_t)w->w);
        serial_write(",");
        serial_write_dec((uint64_t)w->h);
        serial_write("\n");
        klog("wm: moved to %s half", right ? "right" : "left");
        desktop_persist_windows();
        painted_once = 0;
        break;
    }

    case WC_SYS_PROPERTIES: {
        serial_write("wm: shortcut Alt+Entree\n");
        int fid = focused();
        if (fid >= 0 && is_game_kind(wins[fid].kind)) {
            toggle_game_fullscreen(fid);
            break;
        }
        if (win_is_explorer(fid)) {
            explorer_show_properties_selected_inst(wins[fid].ex_inst);
            painted_once = 0;
        } else {
            int idx = sel_desktop_file;
            if (idx < 0 || idx >= desktop_file_count) {
                idx = -1;
                for (int i = 0; i < desktop_file_count; i++)
                    if (desktop_file_sel[i]) { idx = i; break; }
            }
            if (idx >= 0 && idx < desktop_file_count) {
                char path[128]; int pi = 0;
                const char *root = "/Bureau/";
                for (int q = 0; root[q]; q++) path[pi++] = root[q];
                for (int q = 0; desktop_files[idx].name[q] && pi < 120; q++) path[pi++] = desktop_files[idx].name[q];
                path[pi] = '\0';
                desk_props_open_path(path);
            } else {
                klog("wm: properties no selection");
            }
        }
        break;
    }

    case WC_SYS_WALLPAPER:
        cycle_wallpaper(W, H);
        break;

    case WC_SYS_MAGNIFY_IN:
        serial_write("wm: shortcut Win+Plus\n");
        if (magnify_zoom <= 100) {
            magnify_zoom = 200;
            serial_write("magnifier: opened zoom=");
            serial_write_dec((uint64_t)magnify_zoom);
            serial_write("\n");
            klog("magnifier: opened zoom=%d", magnify_zoom);
        } else if (magnify_zoom < 400) {
            magnify_zoom += 100;
            if (magnify_zoom > 400) magnify_zoom = 400;
            serial_write("magnifier: zoom ");
            serial_write_dec((uint64_t)magnify_zoom);
            serial_write("\n");
            klog("magnifier: zoom %d", magnify_zoom);
        } else {
            serial_write("magnifier: zoom 400\n");
        }
        magnify_last_left = magnify_last_top = -1;
        painted_once = 0;
        break;

    case WC_SYS_MAGNIFY_OUT:
        serial_write("wm: shortcut Win+Moins\n");
        if (magnify_zoom <= 100) {
            serial_write("magnifier: not open\n");
        } else if (magnify_zoom <= 200) {
            magnify_zoom = 100;
            magnify_last_left = magnify_last_top = -1;
            serial_write("magnifier: closed\n");
            klog("magnifier: closed");
            painted_once = 0;
        } else {
            magnify_zoom -= 100;
            serial_write("magnifier: zoom ");
            serial_write_dec((uint64_t)magnify_zoom);
            serial_write("\n");
            klog("magnifier: zoom %d", magnify_zoom);
            magnify_last_left = magnify_last_top = -1;
            painted_once = 0;
        }
        break;

    case WC_SYS_MAGNIFY_CLOSE:
        serial_write("wm: shortcut Win+Echap\n");
        if (sysmenu_mode) { sysmenu_end(0); break; }
        if (drag_armed || dragging) {
            int id = drag_cancel_win;
            if (id >= 0 && id < WIN_TOTAL && wins[id].open) {
                struct window *w = &wins[id];
                w->x = drag_cancel_x; w->y = drag_cancel_y;
                w->w = drag_cancel_w; w->h = drag_cancel_h;
                w->snap = drag_cancel_snap; w->max = drag_cancel_max;
                serial_write("wm: drag cancel '");
                serial_write(w->title ? w->title : "");
                serial_write("'\n");
            }
            drag_armed = 0; dragging = 0; drag_win = -1;
            drag_restore = 0; drag_was_max = 0; dbl_id = -1;
            klog("wm: drag cancelled");
            painted_once = 0;
            break;
        }
        if (resizing) {
            int id = resize_win;
            if (id >= 0 && id < WIN_TOTAL && wins[id].open) {
                struct window *w = &wins[id];
                w->x = resize_cancel_x; w->y = resize_cancel_y;
                w->w = resize_cancel_w; w->h = resize_cancel_h;
                w->snap = resize_cancel_snap; w->max = resize_cancel_max;
            }
            resizing = 0; resize_mask = 0; resize_changed = 0; resize_win = -1;
            serial_write("wm: resize cancel\n");
            klog("wm: resize cancelled");
            painted_once = 0;
            break;
        }
        if (drag_file_active || desktop_file_dragging || desktop_file_drag_armed ||
            icon_dragging || icon_drag_armed || explorer_dnd_active_inst(0) ||
            explorer_dnd_active_inst(1)) {
            explorer_dnd_cancel_inst(0);
            explorer_dnd_cancel_inst(1);
            drag_file_active = 0; drag_file[0] = '\0';
            desktop_file_dragging = 0; desktop_file_drag_armed = 0;
            desktop_file_drag_idx = -1;
            icon_dragging = 0; icon_drag_armed = 0; icon_drag_idx = -1;
            serial_write("wm: drag cancel\n");
            klog("wm: drag cancelled");
            painted_once = 0;
            break;
        }
        if (magnify_zoom > 100) {
            magnify_zoom = 100;
            magnify_last_left = magnify_last_top = -1;
            serial_write("magnifier: closed\n");
            klog("magnifier: closed");
            painted_once = 0;
        } else {
            serial_write("magnifier: not open\n");
        }
        break;

    case WC_SYS_UNDO:
    case WC_SYS_REDO: {
        int is_undo = ev == WC_SYS_UNDO;
        serial_write(is_undo ? "wm: shortcut Ctrl+Z\n" : "wm: shortcut Ctrl+Y\n");
        int fid = focused();
        if (win_is_explorer(fid)) {
            if (is_undo) explorer_history_undo_inst(wins[fid].ex_inst);
            else explorer_history_redo_inst(wins[fid].ex_inst);
            painted_once = 0;
        } else if (fid < 0) {
            if (is_undo) explorer_history_undo();
            else explorer_history_redo();
            painted_once = 0;
        } else {
            int fk = wins[fid].kind;
            int code = is_undo ? 26 : 25;
            if (fk == WIN_NOTE) { notewin_key(code); painted_once = 0; }
            else if (fk == WIN_WORDPAD) { wordpad_key(code); painted_once = 0; }
            else if (fk == WIN_PAINT) { paint_key(code); painted_once = 0; }
            else if (fk == WIN_PROGRAM) {
                int tp = desktop_key_pid();
                if (tp > 0 && keyboard_owner() == tp) { keyboard_push(code); proc_input_wake(tp); }
                else { shell_key(code); painted_once = 0; }
            } else if (fk == WIN_TERM) { shell_key(code); painted_once = 0; }
        }
        break;
    }

    case WC_SYS_COPY:
        serial_write("wm: shortcut Ctrl+C\n");
        if (win_is_explorer(focused())) explorer_copy_inst(wins[focused()].ex_inst);
        else if (focused() < 0 && (sel_desktop_file >= 0 || desktop_file_count > 0))
            desk_fileclip_copy(0, sel_desktop_file);
        else {
            int fid = focused();
            if (fid >= 0 && wins[fid].kind == WIN_WORDPAD) { wordpad_key(3); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_NOTE) { notewin_key(3); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PAINT) { paint_key(3); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PROGRAM) {
                int tp = desktop_key_pid();
                if (tp > 0 && keyboard_owner() == tp) { keyboard_push(3); proc_input_wake(tp); }
            }
        }
        break;

    case WC_SYS_PASTE:
        serial_write("wm: shortcut Ctrl+V\n");
        if (win_is_explorer(focused())) explorer_paste_inst(wins[focused()].ex_inst);
        else if (fileclip_count() > 0 && focused() < 0) {
            if (fileclip_paste("/Bureau", 0) == 0) {
                serial_write("desk: paste\n");
                painted_once = 0;
            }
        }
        else {
            int fid = focused();
            if (fid >= 0 && wins[fid].kind == WIN_WORDPAD) { wordpad_key(22); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_NOTE) { notewin_key(22); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PAINT) { paint_key(22); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PROGRAM) {
                int tp = desktop_key_pid();
                if (tp > 0 && keyboard_owner() == tp) { keyboard_push(22); proc_input_wake(tp); }
                else { shell_key(22); painted_once = 0; }
            }
            else if (fid < 0 || wins[fid].kind == WIN_TERM) { shell_key(22); painted_once = 0; }
        }
        break;

    case WC_SYS_CUT:
        serial_write("wm: shortcut Ctrl+X\n");
        if (win_is_explorer(focused())) explorer_cut_inst(wins[focused()].ex_inst);
        else if (focused() < 0 && (sel_desktop_file >= 0 || desktop_file_count > 0))
            desk_fileclip_copy(1, sel_desktop_file);
        else {
            int fid = focused();
            if (fid >= 0 && wins[fid].kind == WIN_WORDPAD) { wordpad_key(24); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_NOTE) { notewin_key(24); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PAINT) { paint_key(24); painted_once = 0; }
            else if (fid >= 0 && wins[fid].kind == WIN_PROGRAM) {
                int tp = desktop_key_pid();
                if (tp > 0 && keyboard_owner() == tp) { keyboard_push(24); proc_input_wake(tp); }
            }
        }
        break;

    case WC_SYS_ZOOM_IN:
    case WC_SYS_ZOOM_OUT: {
        serial_write(ev == WC_SYS_ZOOM_IN ? "wm: shortcut Ctrl+plus\n" : "wm: shortcut Ctrl+minus\n");
        int zf = focused();
        if (zf >= 0 && wins[zf].kind == WIN_NOTE) {
            notewin_key(ev == WC_SYS_ZOOM_IN ? 1002 : 1003);
            painted_once = 0;
        } else {
            serial_write(ev == WC_SYS_ZOOM_IN ? "wm: zoom in ignored (no notepad)\n" : "wm: zoom out ignored (no notepad)\n");
        }
        break;
    }

    case WC_SYS_RENAME:
        serial_write("wm: shortcut F2\n");
        if (win_is_explorer(focused())) explorer_rename_selected_inst(wins[focused()].ex_inst);
        else {
            if (sel_icon < 0 && sel_desktop_file < 0) {
                for (int k = 0; k < desktop_file_count; k++)
                    if (desktop_file_sel[k]) { sel_desktop_file = k; break; }
            }
            if (sel_icon < 0 && sel_desktop_file < 0) {
                for (int k = 0; k < SHELL_ICON_N; k++)
                    if (icon_sel_multi[k] && !icon_removed[k]) { sel_icon = k; break; }
            }
            if (sel_icon >= 0 && !icon_renaming) {
                icon_renaming = 1;
                icon_rename_idx = sel_icon;
                int i = 0;
                const char *slab = icon_show_label(sel_icon);
                while (slab[i] && i < 31) { icon_rename_buf[i] = slab[i]; i++; }
                icon_rename_buf[i] = '\0';
                icon_rename_len = i;
                painted_once = 0;
            } else if (sel_desktop_file >= 0 && !desktop_file_renaming) {
                desktop_file_renaming = 1;
                desktop_file_rename_idx = sel_desktop_file;
                desktop_file_rename_fresh = 1;
                int i = 0;
                while (desktop_files[sel_desktop_file].name[i] && i < 63) { desktop_file_rename_buf[i] = desktop_files[sel_desktop_file].name[i]; i++; }
                desktop_file_rename_buf[i] = '\0';
                desktop_file_rename_len = i;
                serial_write("wm: desktop file rename ");
                serial_write(desktop_files[sel_desktop_file].name);
                serial_write("\n");
                painted_once = 0;
            }
        }
        break;

    case WC_SYS_DELETE:
        serial_write("wm: shortcut Delete\n");
        if (win_is_explorer(focused())) explorer_delete_selected_inst(wins[focused()].ex_inst);
        else if (sel_desktop_file >= 0 || 1) {
            int anysel = 0;
            for (int i = 0; i < desktop_file_count; i++) if (desktop_file_sel[i]) anysel = 1;
            if (anysel) {
                for (int i = 0; i < desktop_file_count; i++) {
                    if (!desktop_file_sel[i]) continue;
                    char path[128]; int pi = 0;
                    const char *root = "/Bureau/";
                    for (int q = 0; root[q]; q++) path[pi++] = root[q];
                    for (int q = 0; desktop_files[i].name[q] && pi < 120; q++) path[pi++] = desktop_files[i].name[q];
                    path[pi] = '\0';
                    if (explorer_drop_recycle(path)) serial_write("trash: file listed\n");
                }
                desktop_scan_bureau();
                desk_clear_sel();
                desk_anchor_kind = -1; desk_anchor_idx = -1;
                painted_once = 0;
                return;
            }
            if (sel_desktop_file < 0) { painted_once = 0; return; }
            /* send to trash */
            char path[128]; int pi = 0;
            const char *root = "/Bureau/";
            for (int q = 0; root[q]; q++) path[pi++] = root[q];
            for (int q = 0; desktop_files[sel_desktop_file].name[q] && pi < 120; q++) path[pi++] = desktop_files[sel_desktop_file].name[q];
            path[pi] = '\0';
            if (explorer_drop_recycle(path)) serial_write("trash: file listed\n");
            desktop_scan_bureau();
            desk_clear_sel();
            desk_anchor_kind = -1; desk_anchor_idx = -1;
            painted_once = 0;
        }
        break;

    case WC_SYS_DELETE_PERMANENT:
        serial_write("wm: shortcut Shift+Delete\n");
        if (win_is_explorer(focused())) {
            explorer_delete_permanent_selected_inst(wins[focused()].ex_inst);
            painted_once = 0;
        } else if (focused() < 0) {
            int any = 0;
            for (int i = 0; i < desktop_file_count; i++) {
                if (!desktop_file_sel[i]) continue;
                any = 1;
                char path[128]; int pi = 0;
                const char *root = "/Bureau/";
                for (int q = 0; root[q]; q++) path[pi++] = root[q];
                for (int q = 0; desktop_files[i].name[q] && pi < 120; q++) path[pi++] = desktop_files[i].name[q];
                path[pi] = '\0';
                char side[140]; int si = 0;
                while (path[si] && si < 130) { side[si] = path[si]; si++; }
                const char *orig = ".orig";
                for (int q = 0; orig[q] && si < 138; q++) side[si++] = orig[q];
                side[si] = '\0';
                vfs_remove(side);
                if (vfs_remove(path) == 0) {
                    serial_write("wm: desktop permanently deleted ");
                    serial_write(desktop_files[i].name);
                    serial_write("\n");
                }
            }
            if (any) {
                desktop_scan_bureau();
                desk_clear_sel();
                desk_anchor_kind = -1; desk_anchor_idx = -1;
                painted_once = 0;
            }
        }
        break;

    case WC_SYS_SELECT_ALL:
        serial_write("wm: shortcut Ctrl+A\n");
        if (win_is_explorer(focused())) {
            explorer_select_all_inst(wins[focused()].ex_inst);
            painted_once = 0;
        } else if (focused() >= 0 && wins[focused()].kind == WIN_NOTE) {
            notewin_key(1);
            painted_once = 0;
        } else if (focused() >= 0 && wins[focused()].kind == WIN_WORDPAD) {
            wordpad_key(1);
            painted_once = 0;
        } else if (focused() >= 0 && wins[focused()].kind == WIN_PAINT) {
            paint_key(1);
            painted_once = 0;
        } else if (focused() < 0) {
            desk_clear_sel();
            int ni = 0, nf = 0;
            for (int k = 0; k < SHELL_ICON_N; k++)
                if (!icon_removed[k]) { icon_sel_multi[k] = 1; ni++; }
            for (int k = 0; k < desktop_file_count; k++) { desktop_file_sel[k] = 1; nf++; }
            if (nf > 0) { sel_desktop_file = 0; desk_anchor_kind = 1; desk_anchor_idx = 0; }
            else if (ni > 0) {
                for (int k = 0; k < SHELL_ICON_N; k++)
                    if (icon_sel_multi[k]) { sel_icon = k; break; }
                desk_anchor_kind = 0; desk_anchor_idx = sel_icon;
            }
            serial_write("wm: desktop select all icons=");
            serial_write_dec((uint64_t)ni);
            serial_write(" files=");
            serial_write_dec((uint64_t)nf);
            serial_write("\n");
            painted_once = 0;
        }
        break;

    case WC_SYS_OPEN:
        serial_write("wm: shortcut Enter open\n");
        if (focused() < 0 && desktop_selection_owned()) {
            if (sel_desktop_file < 0 && sel_icon < 0) {
                for (int k = 0; k < desktop_file_count; k++)
                    if (desktop_file_sel[k]) { sel_desktop_file = k; break; }
            }
            if (sel_desktop_file < 0 && sel_icon < 0) {
                for (int k = 0; k < SHELL_ICON_N; k++)
                    if (icon_sel_multi[k] && !icon_removed[k]) { sel_icon = k; break; }
            }
            desktop_key_char('\n');
        }
        break;

    case WC_SYS_DESK_UP:
    case WC_SYS_DESK_DOWN:
    case WC_SYS_DESK_LEFT:
    case WC_SYS_DESK_RIGHT: {
        int dir = ev == WC_SYS_DESK_UP ? 0 : ev == WC_SYS_DESK_DOWN ? 1 :
                  ev == WC_SYS_DESK_LEFT ? 2 : 3;
        if (focused() < 0 && desktop_selection_owned())
            desk_nav_move(dir, keyboard_shift_down());
        break;
    }

    case WC_SYS_NEWFOLDER:
        serial_write("wm: shortcut Ctrl+Shift+N new folder\n");
        if (win_is_explorer(focused())) explorer_new_folder_inst(wins[focused()].ex_inst);
        break;

    case WC_SYS_SAVE_DIRECT:
        serial_write("wm: shortcut Ctrl+Shift+S save\n");
        if (focused() == WIN_NOTE) { notewin_save_direct(); painted_once = 0; }
        break;

    case WC_SYS_REOPEN_TAB: {
        serial_write("wm: shortcut Ctrl+Shift+T reopen tab\n");
        if (win_is_explorer(focused())) {
            explorer_reopen_tab_inst(wins[focused()].ex_inst);
            painted_once = 0;
            break;
        }
        int tp = desktop_key_pid();
        if (tp > 0 && keyboard_owner() == tp) {
            keyboard_push(28);
            proc_input_wake(tp);
        }
        break;
    }

    case WC_SYS_FULLSCREEN: {
        if (focused() >= 0 && is_game_kind(wins[focused()].kind)) {
            toggle_game_fullscreen(focused());
            break;
        }
        if (fullscreen_wincraft_active() ||
            (focused() >= 0 && wins[focused()].kind == WIN_WINCRAFT)) {
            toggle_wincraft_fullscreen(focused());
            break;
        }
        if (focused() == WIN_PHOTOS) {
            desktop_photo_fullscreen_toggle();
            painted_once = 0;
            break;
        }
        int tp = desktop_key_pid();
        if (tp > 0 && keyboard_owner() == tp) {
            static const char seq[] = "\x1b[23~";
            for (int q = 0; q < 5; q++)
                keyboard_push(seq[q]);
            proc_input_wake(tp);
        }
        break;
    }

    case WC_SYS_ESCAPE: {
        /* Escape closes the topmost menu or flyout first, the way Windows
         * does. The calendar is already dismissed at the top of this
         * function for every event, so it is not repeated here. */
        if (sysmenu_mode) { sysmenu_end(0); break; }
        if (appmenu_open) { appmenu_close(); break; }
        if (explorer_dnd_active_inst(0) || explorer_dnd_active_inst(1) ||
            desktop_file_dragging || desktop_file_drag_armed ||
            icon_dragging || icon_drag_armed) {
            explorer_dnd_cancel_inst(0);
            explorer_dnd_cancel_inst(1);
            desktop_file_dragging = 0; desktop_file_drag_armed = 0;
            desktop_file_drag_idx = -1;
            icon_dragging = 0; icon_drag_armed = 0; icon_drag_idx = -1;
            dnd_src_inst = 0;
            serial_write("wm: drag cancel escape\n");
            klog("wm: drag cancel escape");
            dnd_toast("Glissement annulé", 0);
            painted_once = 0;
            break;
        }
        if (focused() == WIN_TRASH && trashwin_confirm_open()) {
            tw_empty_cancel();
            serial_write("trashwin: key escape cancel\n");
            break;
        }
        int closed = 1;
        if (power_screen) { power_screen_cancel(); }
        else if (help_html_open) { help_html_open = 0; painted_once = 0; serial_write("wm: help html closed\n"); }
        else if (desk_msg_open) { desk_msg_close(); }
        else if (desk_openwith) { desk_openwith_cancel(); }
        else if (desk_props_open) { desk_props_close(); }
        else if (shutdown_box) { shutdown_box = 0; shutdown_sel = 0; painted_once = 0; serial_write("wm: shutdown box cancel\n"); }
        else if (tv_open) { tv_open = 0; painted_once = 0; klog("wm: task view closed"); }
        else if (run_open) { run_close(); }
        else if (quicklink_open) { serial_write("wm: quicklink cancel\n"); quicklink_close(); }
        else if (tb_overflow_open) { tb_overflow_open = 0; painted_once = 0; serial_write("wm: taskbar overflow closed\n"); }
        else if (tb_ctx_open) { tb_ctx_open = 0; tb_ctx_sel = -1; tb_ctx_kbd = 0; painted_once = 0; serial_write("wm: jumplist closed\n"); }
        else if (ctx_open) { ctx_close(); }
        else if (clock_ctx_open) { clock_ctx_open = 0; painted_once = 0; }
        else if (startmenu_is_open()) {
            if (startmenu_query_active()) startmenu_key(27);
            else { startmenu_close(); anim_menu_start = 0; }
        }
        else if (notif_open) { notif_close(); klog("wm: notifications closed"); }
        else if (qs_open) { qs_open = 0; painted_once = 0; klog("wm: quick settings closed"); }
        else if (power_open) { power_open = 0; painted_once = 0; klog("wm: power menu closed"); }
        else if (search_open) { search_close(); }
        else if (snap_layout_open) { snap_layout_open = 0; snap_layout_pinned = 0; snap_layout_win = -1; painted_once = 0; }
        else if (clip_hist_open) { clip_hist_open = 0; painted_once = 0; klog("wm: clipboard history closed"); }
        else if (sw_open) { sw_open = 0; painted_once = 0; serial_write("wm: switcher cancelled\n"); serial_write("wm: alt tab cancel\n"); }
        else if (uac_open) { uac_open = 0; serial_write("uac: denied\n"); painted_once = 0; }
        else closed = 0;
        if (closed) break;
        {
            int fid = focused();
            int fk = fid >= 0 ? wins[fid].kind : -1;
            /* Editors own Escape: it cancels a dialog, a selection or a
             * rectangle instead of closing the document. */
            if (fk == WIN_WINCRAFT) { wincraft_key(27); painted_once = 0; break; }
            /* Settings owns Escape while a field or the search box is being
             * edited: it cancels the edit instead of closing the window. */
            if (fk == WIN_SETTINGS && settings_typing()) { settings_key(27); painted_once = 0; break; }
            /* DOOM reads Escape itself (in-game menu): do not close the window. */
            if (fk == WIN_DOOM) { painted_once = 0; break; }
            /* Tetris reads Escape from the raw scancode ring (pause); Solitaire drops its pick. */
            if (fk == WIN_TETRIS) { painted_once = 0; break; }
            if (fk == WIN_SOLITAIRE) { solitaire_key(27); painted_once = 0; break; }
            if (fk == WIN_STORE) {
                storewin_key(27);
                if (!storewin_active()) close_window(fid); else painted_once = 0;
                break;
            }
            if (fk == WIN_NOTE) { notewin_key(27); painted_once = 0; break; }
            if (fk == WIN_WORDPAD) { wordpad_key(27); painted_once = 0; break; }
            if (fk == WIN_PAINT) { paint_key(27); painted_once = 0; break; }
            if (fk == WIN_MEDIA) {
                mediawin_key(27);
                if (!mediawin_active()) close_window(fid); else painted_once = 0;
                break;
            }
            if (fk == WIN_EXPLORER) {
                explorer_key_inst(wins[fid].ex_inst, 27);
                if (explorer_take_close(wins[fid].ex_inst)) close_window(fid);
                painted_once = 0; break;
            }
            /* A console program that owns the keyboard receives Escape as
             * byte 27 so it can cancel its own operation (the browser stops
             * a load); a window that is not reading still closes. */
            int tp = desktop_key_pid();
            if (tp > 0 && keyboard_owner() == tp) {
                keyboard_push(27);
                proc_input_wake(tp);
                break;
            }
            if (toast_open) { toast_open = 0; painted_once = 0; break; }
            int id = focused();
            if (id >= 0) close_window(id);
        }
        break;
    }

    default:
        break;
    }
}

/* --- input ------------------------------------------------------------- */

/* -1 = the Start button, 0.. = a window button, -2 = the bar but not a button. */
static int task_button_at(int mx, int my, int W, int H)
{
    if (taskbar_hidden || my < H - TASKBAR_H || my >= H)
        return -2;
    int x = taskbar_group_x(W);
    if (mx >= x && mx < x + TB_BTN)
        return -1;  /* Start button */
    x += TB_BTN + TB_GAP;
    if (mx >= x && mx < x + TB_SEARCH_W)
        return -4;  /* Search pill */
    x += TB_SEARCH_W + TB_GAP;
    if (mx >= x && mx < x + TB_BTN)
        return -3;  /* Task View button */
    x += TB_BTN + TB_GAP;
    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
    int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
    int vis = nb, chev = 0;
    int hidden = tb_buttons_overflow_layout(W, nb, &vis, &chev);
    for (int i = 0; i < vis; i++) {
        if (mx >= x && mx < x + TB_BTN)
            return btns[i].kind == 0 ? WIN_TOTAL + btns[i].app_idx : btns[i].id;
        x += TB_BTN + TB_GAP;
    }
    if (hidden > 0 && mx >= chev && mx < chev + TB_OVERFLOW_W)
        return -5;           /* overflow chevron */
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
        if (anything_shown) {
            if (wins[i].min) continue;      /* already minimised: leave it */
            wins[i].min = 1;
            wins[i].sd_hidden = 1;
            wins[i].anim_min = anim_clock();
            wins[i].paint_close = 0;
        } else {
            if (!wins[i].sd_hidden) continue;   /* not hidden by Win+D */
            wins[i].sd_hidden = 0;
            wins[i].min = 0;
            wins[i].anim_min = 0;
            wins[i].anim_open = anim_clock();
            wins[i].paint_slide = ANIM_TRAVEL;
        }
    }

    klog(anything_shown ? "wm: show desktop" : "wm: windows restored");
}

/* --- opening a window the menu or a panel asked for -------------------- */
static void open_fixed(int id)
{
    struct window *w = &wins[id];
    if (id == WIN_TASKMGR) {
        if (w->w < TASKMGR_MIN_W) w->w = 800;
        if (w->h < TASKMGR_MIN_H) w->h = 560;
    }
    if (id == WIN_STORE) storewin_open();
    if (id == WIN_WINCRAFT) wincraft_open();
    if (id == WIN_DOOM) doom_open();
    if (id == WIN_TETRIS) tetris_open();
    if (id == WIN_SOLITAIRE) solitaire_open();
    if (audio_present()) audio_beep(880, 40);
    w->open = 1;
    w->min = 0;
    w->anim_min = 0;
    w->anim_open = anim_clock();
    w->paint_slide = ANIM_TRAVEL;
    w->opened_tick = timer_ticks();
    w->desktop = current_desktop;
    raise_window(id);
    klog("wm: window opened from a panel");
    if (id == WIN_EXPLORER) desktop_notify(tr("app_explorer"), tr("window_opened"), WIN_EXPLORER);
    if (id == WIN_DEVMGR) desktop_notify(tr("app_devmgr"), tr("window_opened"), WIN_DEVMGR);
    if (id == WIN_SETTINGS) desktop_notify(tr("app_settings_notif"), tr("window_opened"), WIN_SETTINGS);
    if (id == WIN_CALC) desktop_notify(tr("app_calc"), tr("window_opened"), WIN_CALC);
    if (id == WIN_NOTE) desktop_notify(tr("app_note"), tr("window_opened"), WIN_NOTE);
    if (id == WIN_STORE) desktop_notify(tr("app_store"), tr("window_opened"), WIN_STORE);
    if (id == WIN_WORDPAD) desktop_notify(tr("app_wordpad"), tr("window_opened"), WIN_WORDPAD);
}

/* Open the window a notification points at. The update notification uses
 * WIN_TOTAL as its target and opens Settings on the Windows Update page. */
static void desktop_notif_restore_window(int id)
{
    struct window *w = &wins[id];
    w->open = 1;
    w->min = 0;
    w->anim_min = 0;
    w->anim_open = anim_clock();
    w->paint_slide = ANIM_TRAVEL;
    w->opened_tick = timer_ticks();
    w->desktop = current_desktop;
    raise_window(id);
}

static void desktop_notif_open_target(int target)
{
    if (target == WIN_TOTAL) {
        for (int w = 0; w < WIN_TOTAL; w++)
            if (wins[w].kind == WIN_SETTINGS) desktop_notif_restore_window(w);
        settings_open_page(13);
        serial_write("wm: notification opened update\n");
        klog("wm: notification opened update");
        painted_once = 0;
        return;
    }
    if (target == WIN_CALC) {
        if (!calcwin_active()) calcwin_open();
        desktop_notif_restore_window(WIN_CALC);
        serial_write("wm: notification opened app\n");
        painted_once = 0;
        return;
    }
    if (target == WIN_NOTE) {
        if (!notewin_active()) notewin_open(0);
        desktop_notif_restore_window(WIN_NOTE);
        serial_write("wm: notification opened app\n");
        painted_once = 0;
        return;
    }
    if (target == WIN_STORE) {
        if (!storewin_active()) storewin_open();
        desktop_notif_restore_window(WIN_STORE);
        serial_write("wm: notification opened app\n");
        painted_once = 0;
        return;
    }
    if (target >= 0 && target < WIN_TOTAL) {
        desktop_notif_restore_window(target);
        serial_write("wm: notification opened app\n");
        painted_once = 0;
    }
}

void desktop_notify_calc_changed(void)
{
    desktop_notify(tr("app_calc"), tr("calc_changed_notif"), WIN_CALC);
}

void desktop_notify_note_closed(int still_dirty)
{
    desktop_notify(tr("app_note"), still_dirty ? tr("note_unsaved_notif")
                                                 : tr("note_saved_notif"), WIN_NOTE);
}

void desktop_notify_update(const char *version, int staged)
{
    char text[64]; int n = 0;
    if (staged || !version || !version[0]) {
        const char *p = tr("update_ready_notif");
        while (p && p[n] && n < 63) { text[n] = p[n]; n++; }
    } else {
        const char *p = tr("update_available_prefix");
        while (p && *p && n < 63) text[n++] = *p++;
        for (int i = 0; version[i] && n < 63; i++) text[n++] = version[i];
    }
    text[n] = '\0';
    desktop_notify(tr("windows_update"), text, WIN_TOTAL);
}

/* Shared launcher for the Start menu and pinned taskbar apps. */
static void launch_program(const char *p)
{
    if (!p || !p[0]) return;
    startmenu_note_launch(p);
    if (p[0] == 'c' && p[1] == 'a' && p[2] == 'l' && p[3] == 'c' && p[4] == '\0') {
        serial_write("shell: launched 'calc' from the start menu\n");
        open_fixed(WIN_CALC);
        calcwin_open();
        return;
    }
    if (p[0] == 'n' && p[1] == 'o' && p[2] == 't' && p[3] == 'e' && p[4] == '\0') {
        serial_write("shell: launched 'note' from the start menu\n");
        desktop_open_note(NULL);
        return;
    }
    if (strcmp(p, "explorer") == 0) {
        serial_write("shell: launched 'explorer' from the start menu\n");
        open_fixed(WIN_EXPLORER);
        explorer_open_at("docs");
        return;
    }
    if (strcmp(p, "settings") == 0) {
        serial_write("shell: launched 'settings' from the start menu\n");
        open_fixed(WIN_SETTINGS);
        settings_open_page(0);
        return;
    }
    if (strcmp(p, "store") == 0) {
        serial_write("shell: launched 'store' from the start menu\n");
        desktop_open_store();
        return;
    }
    if (strcmp(p, "terminal") == 0 || strcmp(p, "wt") == 0) {
        serial_write("shell: launched 'terminal' from the start menu\n");
        desktop_open_terminal_at("");
        return;
    }
    if (strcmp(p, "paint") == 0) { desktop_open_paint(NULL); return; }
    if (strcmp(p, "media") == 0) { desktop_open_media(NULL); return; }
    if (strcmp(p, "imgview") == 0) { desktop_open_photo(NULL); return; }
    if (strcmp(p, "wordpad") == 0) { desktop_open_wordpad(NULL); return; }
    if (strcmp(p, "pdf") == 0) { desktop_open_pdf("/docs/demo.pdf"); return; }
    if (strcmp(p, "installer") == 0) {
        installer_open();
        install_active = 1;
        painted_once = 0;
        return;
    }
    if (strcmp(p, "sticky") == 0) { desktop_open_sticky(); return; }
    if (strcmp(p, "weather") == 0) { desktop_open_weather(); return; }
    if (strcmp(p, "recorder") == 0) { desktop_open_recorder(); return; }
    if (strcmp(p, "tasklist") == 0 || strcmp(p, "taskmgr") == 0) { desktop_open_taskmgr(); return; }
    if (strcmp(p, "eventvwr") == 0 || strcmp(p, "eventlog") == 0) { desktop_open_eventlog(); return; }
    if (strcmp(p, "devmgr") == 0 || strcmp(p, "gestionnaire") == 0) {
        desktop_open_devmgr();
        return;
    }
    if (strcmp(p, "control") == 0 || strcmp(p, "panneau") == 0) {
        open_fixed(WIN_CONTROL); controlwin_open(); return;
    }
    if (strcmp(p, "regedit") == 0 || strcmp(p, "reg") == 0) {
        open_fixed(WIN_REGEDIT); regedit_open(); return;
    }
    if (strcmp(p, "snip") == 0 || strcmp(p, "snippingtool") == 0) {
        desktop_open_snip(); return;
    }
    if (strcmp(p, "calendar") == 0 || strcmp(p, "calendrier") == 0) {
        desktop_open_calendar(); return;
    }
    if (strcmp(p, "clock") == 0 || strcmp(p, "horloge") == 0) {
        desktop_open_clock(); return;
    }
    if (strcmp(p, "video") == 0 || strcmp(p, "vidplay") == 0 || strcmp(p, "lecteurvideo") == 0) {
        desktop_open_video(); return;
    }
    if (strcmp(p, "camera") == 0) { desktop_open_camera(); return; }
    if (strcmp(p, "contacts") == 0) { desktop_open_contacts(); return; }
    if (strcmp(p, "phone") == 0 || strcmp(p, "telephone") == 0) { desktop_open_phone(); return; }
    if (strcmp(p, "todo") == 0 || strcmp(p, "taches") == 0) { desktop_open_todo(); return; }
    if (strcmp(p, "wincraft") == 0 || strcmp(p, "wincraft.exe") == 0) {
        serial_write("shell: launched 'wincraft' from the start menu\n");
        desktop_open_wincraft();
        return;
    }
    if (strcmp(p, "doom") == 0 || strcmp(p, "doom.exe") == 0) {
        serial_write("shell: launched 'doom' from the start menu\n");
        desktop_open_doom();
        return;
    }
    if (strcmp(p, "tetris") == 0 || strcmp(p, "tetris.exe") == 0) {
        serial_write("shell: launched 'tetris' from the start menu\n");
        desktop_open_tetris();
        return;
    }
    if (strcmp(p, "solitaire") == 0 || strcmp(p, "solitaire.exe") == 0) {
        serial_write("shell: launched 'solitaire' from the start menu\n");
        desktop_open_solitaire();
        return;
    }
    if (strcmp(p, "browser") == 0) {
        shell_exec_line("browser");
        klog("wm: taskbar launched %s", p);
        return;
    }
    wins[WIN_TERM].open = 1;
    wins[WIN_TERM].min = 0;
    raise_window(WIN_TERM);
    char bpath[64];
    int bi = 0;
    const char *pre = "/bin/";
    for (int i = 0; pre[i] != '\0'; i++) bpath[bi++] = pre[i];
    for (int i = 0; p[i] != '\0' && bi < 63; i++) bpath[bi++] = p[i];
    bpath[bi] = '\0';
    if (!vfs_exists(bpath)) shell_exec_line(p);
    else shell_launch(p);
    klog("wm: taskbar launched %s", p);
}

/* "Ouvrir une nouvelle fenetre" from a taskbar icon menu. Explorer gets a
 * second real window (instance 1); the other programs relaunch through the
 * shared launcher, which opens a fresh window when the program is closed. */
static void taskbar_ctx_new_window(void)
{
    const char *prog = tb_ctx_app[0] ? tb_ctx_app : "";
    char pbuf[32];
    if (!prog[0] && tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL) {
        int tid = tb_ctx_id;
        switch (wins[tid].kind) {
        case WIN_EXPLORER: case WIN_EXPLORER2: prog = "explorer"; break;
        case WIN_CALC: prog = "calc"; break;
        case WIN_NOTE: prog = "note"; break;
        case WIN_PAINT: prog = "paint"; break;
        case WIN_TASKMGR: prog = "tasklist"; break;
        case WIN_STORE: prog = "store"; break;
        case WIN_SETTINGS: prog = "settings"; break;
        case WIN_TERM: prog = "terminal"; break;
        case WIN_EVENTLOG: prog = "eventlog"; break;
        case WIN_MEDIA: prog = "media"; break;
        case WIN_PHOTOS: prog = "imgview"; break;
        case WIN_WORDPAD: prog = "wordpad"; break;
        case WIN_WEATHER: prog = "weather"; break;
        case WIN_RECORDER: prog = "recorder"; break;
        case WIN_CONTROL: prog = "control"; break;
        case WIN_REGEDIT: prog = "regedit"; break;
        case WIN_DEVMGR: prog = "devmgr"; break;
        case WIN_SNIP: prog = "snip"; break;
        case WIN_CALENDAR: prog = "calendar"; break;
        case WIN_CLOCK: prog = "clock"; break;
        case WIN_VIDEO: prog = "video"; break;
        case WIN_CAMERA: prog = "camera"; break;
        case WIN_CONTACTS: prog = "contacts"; break;
        case WIN_PHONE: prog = "phone"; break;
        case WIN_TODO: prog = "todo"; break;
        case WIN_PROGRAM: prog = wins[tid].title ? wins[tid].title : ""; break;
        default: break;
        }
        int n = 0;
        while (prog[n] && n < 31) { pbuf[n] = prog[n]; n++; }
        pbuf[n] = '\0';
        prog = pbuf;
    }
    if (!prog || !prog[0]) return;
    if (strcmp(prog, "explorer") == 0) {
        int id = WIN_EXPLORER2;
        if (!wins[id].open) {
            explorer_reset_instance(1);
            open_fixed(id);
            explorer_open_at_inst(1, "docs");
            serial_write("wm: explorer window new 2\n");
            klog("wm: explorer window new 2");
        } else {
            if (wins[id].min) { wins[id].min = 0; wins[id].anim_min = 0; }
            raise_window(id);
        }
        painted_once = 0;
        return;
    }
    launch_program(prog);
}

static void perform_menu_action(int action)
{
    const char *p = startmenu_payload();

    if (startmenu_is_open()) {
        startmenu_close();
    }
    anim_menu_start = 0;
    switch (action) {
    case SM_ACT_PROGRAM:
        notif_push(tr("demarrer"), p[0] ? p : "programme", -1);
        /* icon resolved below */
        if (p[0] == '\0')
            break;
        startmenu_note_launch(p);
        if (p[0] == 'c' && p[1] == 'a' && p[2] == 'l' && p[3] == 'c' && p[4] == '\0') {
            serial_write("shell: launched 'calc' from the start menu\n");
            open_fixed(WIN_CALC);
            calcwin_open();
            break;
        }
        if (p[0] == 'n' && p[1] == 'o' && p[2] == 't' && p[3] == 'e' && p[4] == '\0') {
            serial_write("shell: launched 'note' from the start menu\n");
            desktop_open_note(NULL);
            break;
        }
        if (strcmp(p, "paint") == 0) {
            serial_write("shell: launched 'paint' from the start menu\n");
            desktop_open_paint(NULL);
            break;
        }
        if (strcmp(p, "store") == 0) {
            serial_write("shell: launched 'store' from the start menu\n");
            desktop_open_store();
            break;
        }
        if (strcmp(p, "terminal") == 0 || strcmp(p, "wt") == 0) {
            serial_write("shell: launched 'terminal' from the start menu\n");
            desktop_open_terminal_at("");
            break;
        }
        if (strcmp(p, "settings") == 0) {
            serial_write("shell: launched 'settings' from the start menu\n");
            open_fixed(WIN_SETTINGS);
            settings_open_page(0);
            break;
        }
        if (strcmp(p, "media") == 0) {
            serial_write("shell: launched 'media' from the start menu\n");
            desktop_open_media(NULL);
            break;
        }
        if (strcmp(p, "imgview") == 0) {
            serial_write("shell: launched 'imgview' from the start menu\n");
            desktop_open_photo(NULL);
            break;
        }
        if (strcmp(p, "wordpad") == 0) {
            serial_write("shell: launched 'wordpad' from the start menu\n");
            desktop_open_wordpad(NULL);
            break;
        }
        if (strcmp(p, "sticky") == 0) {
            serial_write("shell: launched 'sticky' from the start menu\n");
            desktop_open_sticky();
            break;
        }
        if (strcmp(p, "weather") == 0) {
            serial_write("shell: launched 'weather' from the start menu\n");
            desktop_open_weather();
            break;
        }
        if (strcmp(p, "recorder") == 0) {
            serial_write("shell: launched 'recorder' from the start menu\n");
            desktop_open_recorder();
            break;
        }
        if (strcmp(p, "pdf") == 0) {
            serial_write("shell: launched 'pdf' from the start menu\n");
            desktop_open_pdf("/docs/demo.pdf");
            break;
        }
        if (strcmp(p, "installer") == 0) {
            serial_write("shell: launched 'installer' from the start menu\n");
            installer_open();
            install_active = 1;
            painted_once = 0;
            break;
        }
        if (strcmp(p, "tasklist") == 0 || strcmp(p, "taskmgr") == 0) {
            serial_write("shell: launched 'taskmgr' from the start menu\n");
            desktop_open_taskmgr();
            break;
        }
        if (strcmp(p, "eventvwr") == 0 || strcmp(p, "eventlog") == 0) {
            serial_write("shell: launched 'eventlog' from the start menu\n");
            desktop_open_eventlog();
            break;
        }
        if (strcmp(p, "devmgr") == 0 || strcmp(p, "gestionnaire") == 0) {
            desktop_open_devmgr();
            break;
        }
        if (strcmp(p, "control") == 0 || strcmp(p, "panneau") == 0) {
            serial_write("shell: launched 'control' from the start menu\n");
            open_fixed(WIN_CONTROL);
            controlwin_open();
            break;
        }
        if (strcmp(p, "regedit") == 0 || strcmp(p, "reg") == 0) {
            serial_write("shell: launched 'regedit' from the start menu\n");
            open_fixed(WIN_REGEDIT);
            regedit_open();
            break;
        }
        if (strcmp(p, "snip") == 0 || strcmp(p, "snippingtool") == 0) {
            serial_write("shell: launched 'snip' from the start menu\n");
            desktop_open_snip();
            break;
        }
        if (strcmp(p, "calendar") == 0 || strcmp(p, "calendrier") == 0) {
            serial_write("shell: launched 'calendar' from the start menu\n");
            desktop_open_calendar();
            break;
        }
        if (strcmp(p, "clock") == 0 || strcmp(p, "horloge") == 0) {
            serial_write("shell: launched 'clock' from the start menu\n");
            desktop_open_clock();
            break;
        }
        if (strcmp(p, "video") == 0 || strcmp(p, "vidplay") == 0 || strcmp(p, "lecteurvideo") == 0) {
            serial_write("shell: launched 'video' from the start menu\n");
            desktop_open_video();
            break;
        }
        if (strcmp(p, "camera") == 0) {
            serial_write("shell: launched 'camera' from the start menu\n");
            desktop_open_camera();
            break;
        }
        if (strcmp(p, "contacts") == 0) {
            serial_write("shell: launched 'contacts' from the start menu\n");
            desktop_open_contacts();
            break;
        }
        if (strcmp(p, "phone") == 0 || strcmp(p, "telephone") == 0) {
            serial_write("shell: launched 'phone' from the start menu\n");
            desktop_open_phone();
            break;
        }
        if (strcmp(p, "todo") == 0 || strcmp(p, "taches") == 0) {
            serial_write("shell: launched 'todo' from the start menu\n");
            desktop_open_todo();
            break;
        }
        if (strcmp(p, "wincraft") == 0) {
            serial_write("shell: launched 'wincraft' from the start menu\n");
            desktop_open_wincraft();
            break;
        }
        if (strcmp(p, "doom") == 0) {
            serial_write("shell: launched 'doom' from the start menu\n");
            desktop_open_doom();
            break;
        }
        if (strcmp(p, "tetris") == 0) {
            serial_write("shell: launched 'tetris' from the start menu\n");
            desktop_open_tetris();
            break;
        }
        if (strcmp(p, "solitaire") == 0) {
            serial_write("shell: launched 'solitaire' from the start menu\n");
            desktop_open_solitaire();
            break;
        }
        wins[WIN_TERM].open = 1;
        wins[WIN_TERM].min = 0;
        raise_window(WIN_TERM);
        /* Builtins (tasklist, install, disk...) are not files in /bin; run
         * them through the shell's own executor instead of launching a binary. */
        char bpath[64];
        int bi = 0;
        const char *pre = "/bin/";
        for (int i = 0; pre[i] != '\0'; i++) bpath[bi++] = pre[i];
        for (int i = 0; p[i] != '\0' && bi < 63; i++) bpath[bi++] = p[i];
        bpath[bi] = '\0';
        if (!vfs_exists(bpath)) {
            shell_exec_line(p);
            klog("wm: start ran builtin %s", p);
        } else {
            shell_launch(p);
            klog("wm: start launched %s", p);
        }
        break;
    case SM_ACT_FILE:
        serial_write("wm: start opened file ");
        serial_write(p);
        serial_write("\n");
        desktop_open_file(p);
        klog("wm: start file %s", p);
        break;
    case SM_ACT_EXPLORER:
        open_fixed(WIN_EXPLORER);
        explorer_open_at(p[0] != '\0' ? p : "docs");
        klog("wm: start opened Explorateur");
        break;
    case SM_ACT_SETTINGS:
        open_fixed(WIN_SETTINGS);
        settings_open_page(p[0] >= '0' && p[0] <= '9' ? p[0] - '0' : 0);
        klog("wm: start opened Parametres");
        break;
    case SM_ACT_UNINSTALL:
        open_fixed(WIN_SETTINGS);
        settings_open_page(4);
        serial_write("wm: start uninstall ");
        serial_write(p);
        serial_write("\n");
        klog("wm: start uninstall %s", p);
        break;
    case SM_ACT_INSTALLER:
        installer_open();
        install_active = 1;
        painted_once = 0;
        klog("wm: installer opened");
        break;
    case SM_ACT_PAINT:
        desktop_open_paint(NULL);
        klog("wm: paint opened");
        break;
    case SM_ACT_TERMINAL:
        open_fixed(WIN_TERM);
        break;
    case SM_ACT_TRASH:
        open_fixed(WIN_TRASH);
        break;
    case SM_ACT_STATUS:
        open_fixed(WIN_STATUS);
        break;
    case SM_ACT_SHOW_DESKTOP:
        toggle_show_desktop();
        break;
    case SM_ACT_POWER:
        power_open = 1;
        qs_open = 0;
        klog("wm: power menu opened");
        break;
    case SM_ACT_RUN:
        run_open_box();
        break;
    default:
        break;
    }
}

/* --- quick settings and power (v0.1.76) ------------------------------- */
#define QS_W      360
#define QS_H      460
#define QS_GAP    8
#define QS_TILE_W 104
#define QS_TILE_H 62



static void qs_rect(int W, int H, int *x, int *y)
{
    *x = W - QS_W - 12;
    *y = H - TASKBAR_H - QS_H - 8;
    if (*y < 4) *y = 4;
}

static int qs_at(int mx, int my, int W, int H)
{
    int x, y;
    qs_rect(W, H, &x, &y);
    return mx >= x && mx < x + QS_W && my >= y && my < y + QS_H;
}

static void qs_draw_tile(int x, int y, const char *title, const char *state,
                         enum wc_icon icon, int on, int hot)
{
    uint32_t bg = on ? C_ACCENT_DEEP : hot ? gfx_rgb(0xE8, 0xE8, 0xE8)
                                          : gfx_rgb(0xF2, 0xF2, 0xF2);
    gfx_round_rect(x, y, QS_TILE_W, QS_TILE_H, 6, bg);
    {
        const uint32_t *px = wc_icon_pixels(icon, 24);
        if (wc_icon_is_mask(icon))
            gfx_blit_argb_tint(px, 24, x + 9, y + 8, on ? C_WHITE : C_INK);
        else
            gfx_blit_argb(px, 24, x + 9, y + 8);
    }
    gfx_text_ui_ellipsis(x + 9, y + 36, title, QS_TILE_W - 18,
                         on ? C_WHITE : C_INK);
    if (state != NULL)
        gfx_text_ui_ellipsis(x + 9, y + 50, state, QS_TILE_W - 18,
                             on ? gfx_rgb(0xDD, 0xEB, 0xFF) : C_MUTED);
}

static void qs_log_state(void)
{
    serial_write("wm: quickset state wifi=");
    serial_write(settings_wifi_enabled() ? "on" : "off");
    serial_write(" wifi_connected=");
    serial_write(settings_wifi_connected() ? "on" : "off");
    serial_write(" bt=");
    serial_write(settings_bt() ? "on" : "off");
    serial_write(" airplane=");
    serial_write(settings_airplane() ? "on" : "off");
    serial_write(" saver=");
    serial_write(settings_saver() ? "on" : "off");
    serial_write(" accessibility=");
    serial_write(settings_accessibility() ? "on" : "off");
    serial_write(" projection=");
    serial_write_dec((uint64_t)settings_project());
    serial_write(" nightlight=");
    serial_write(settings_night_light() ? "on" : "off");
    serial_write(" dnd=");
    serial_write(settings_dnd() ? "on" : "off");
    serial_write(" sound=");
    serial_write(settings_sound() ? "on" : "off");
    serial_write(" volume=");
    serial_write_dec((uint64_t)settings_volume());
    serial_write(" brightness=");
    serial_write_dec((uint64_t)settings_brightness());
    serial_write("\n");
}

static void draw_quicksettings(int W, int H)
{
    int x, y;
    qs_rect(W, H, &x, &y);
    int mx = mouse_x(), my = mouse_y();

    gfx_blur_rect(x, y, QS_W, QS_H);
    gfx_blend_rect(x + 8, y + 10, QS_W, QS_H, C_BLACK, 40);
    gfx_round_rect(x, y, QS_W, QS_H, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, QS_W - 2, QS_H - 2, 7, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_blend_rect(x + 1, y + 1, QS_W - 2, QS_H - 2, gfx_rgb(0xFB, 0xFC, 0xFE), 220);

    gfx_text_ui_bold(x + 18, y + 14, tr("reglages_rapides"), C_INK);
    gfx_text_ui(x + QS_W - 18 - gfx_text_ui_width(tr("parametres")) - 20,
                y + 14, tr("parametres"), C_MUTED);

    static const char *const names[8] = {
        "Wi-Fi", "Bluetooth", "Mode avion",
        "Économiseur", "Accessibilité", "Projeter",
        "Veilleuse", "Ne pas déranger"
    };
    static const enum wc_icon icons[8] = {
        WC_ICON_WIFI, WC_ICON_BLUETOOTH, WC_ICON_AIRPLANE,
        WC_ICON_SCREENSAVER, WC_ICON_ACCESSIBILITY, WC_ICON_PROJECT,
        WC_ICON_PERSONALIZATION, WC_ICON_TRAY_BELL
    };
    int pmode = settings_project();
    int on[8] = { settings_wifi_enabled(), settings_bt(), settings_airplane(),
                  settings_saver(), settings_accessibility(), pmode != 0,
                  settings_night_light(), settings_dnd() };
    const char *st[8] = {
        settings_wifi_connected() && settings_wifi_current()[0] ? settings_wifi_current() : "Actif",
        "Actif", "Actif", "Actif", "Actif",
        pmode == 1 ? "Dupliquer" : pmode == 2 ? "Étendre" : "Écran 2",
        "Active", "Actif"
    };

    for (int i = 0; i < 8; i++) {
        int col = i % 3, row = i / 3;
        int tx = x + 16 + col * (QS_TILE_W + QS_GAP);
        int ty = y + 44 + row * (QS_TILE_H + QS_GAP);
        int hot = mx >= tx && mx < tx + QS_TILE_W && my >= ty && my < ty + QS_TILE_H;
        qs_draw_tile(tx, ty, names[i], on[i] ? st[i] : "Inactif",
                     icons[i], on[i], hot);
    }

    /* Brightness and volume: real sliders, 0..100, changed by a click. */
    int sy = y + 44 + 3 * QS_TILE_H + QS_GAP + 22;
    int bright = settings_brightness();
    gfx_text_ui(x + 18, sy, "Luminosité", C_INK);
    {
        char bb[16]; int bn = 0;
        int bv = bright;
        char rev[8]; int rn = 0;
        if (bv == 0) rev[rn++] = '0'; else while (bv > 0) { rev[rn++] = (char)('0' + bv % 10); bv /= 10; }
        while (rn > 0) bb[bn++] = rev[--rn];
        bb[bn++] = ' '; bb[bn++] = '%'; bb[bn] = '\0';
        gfx_text_ui(x + QS_W - 18 - gfx_text_ui_width(bb), sy, bb, C_MUTED);
    }
    gfx_round_rect(x + 18, sy + 20, QS_W - 36, 6, 3, gfx_rgb(0xD6, 0xD6, 0xD6));
    gfx_round_rect(x + 18, sy + 20, (QS_W - 36) * bright / 100, 6, 3, C_ACCENT);
    gfx_round_rect(x + 18 + (QS_W - 36) * bright / 100 - 7, sy + 15, 14, 14, 7,
                   C_WHITE);
    gfx_round_rect(x + 18 + (QS_W - 36) * bright / 100 - 8, sy + 14, 16, 16, 8,
                   C_ACCENT_DEEP);
    gfx_round_rect(x + 18 + (QS_W - 36) * bright / 100 - 6, sy + 16, 12, 12, 6,
                   C_WHITE);

    sy += 56;
    gfx_text_ui(x + 18, sy, settings_sound() ? "Volume" : "Volume (muet)", C_INK);
    {
        int mbx = x + QS_W - 48, mby = sy - 4;
        int mhot = mx >= mbx && mx < mbx + 28 && my >= mby && my < mby + 24;
        if (mhot) gfx_round_rect(mbx, mby, 28, 24, 4, C_HOVER);
        gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_TRAY_VOLUME, 16), 16, mbx + 6, mby + 4, C_INK);
        if (!settings_sound()) {
            for (int i = 2; i < 14; i++) gfx_fill(mbx + i + 2, mby + 20 - i, 2, 2, gfx_rgb(0xC4, 0x2B, 0x1C));
        }
    }
    gfx_round_rect(x + 18, sy + 20, QS_W - 36, 6, 3, gfx_rgb(0xD6, 0xD6, 0xD6));
    gfx_round_rect(x + 18, sy + 20, (QS_W - 36) * qs_vol / 100, 6, 3, C_ACCENT);
    gfx_round_rect(x + 18 + (QS_W - 36) * qs_vol / 100 - 7, sy + 15, 14, 14, 7,
                   C_WHITE);
    gfx_round_rect(x + 18 + (QS_W - 36) * qs_vol / 100 - 8, sy + 14, 16, 16, 8,
                   C_ACCENT_DEEP);
    gfx_round_rect(x + 18 + (QS_W - 36) * qs_vol / 100 - 6, sy + 16, 12, 12, 6,
                   C_WHITE);

    int ty2 = sy + 40;
    gfx_text_ui(x + 18, ty2, settings_sound() ? "Son : actif" : "Son : muet", C_INK);
    gfx_text_ui(x + 18, ty2 + 18, ui_theme ? "Theme : sombre" : "Theme : clair", C_INK);
    gfx_text_ui(x + 18, ty2 + 36,
                net_link_up() ? "Reseau : connecte (Ethernet)" : "Reseau : deconnecte", C_INK);

    int fy = y + QS_H - 42;
    gfx_fill(x + 12, fy - 8, QS_W - 24, 1, C_CHROME_EDGE);
    gfx_blit_argb_tint(wc_icon_pixels(WC_ICON_TRAY_BATTERY, 16), 16,
                       x + 18, fy + 4, C_INK);
    gfx_text_ui(x + 42, fy + 5, "88 %", C_INK);
    gfx_blit_argb(wc_icon_pixels(WC_ICON_SETTINGS, 16), 16, x + QS_W - 112, fy + 4);
    gfx_text_ui(x + QS_W - 88, fy + 5, tr("parametres"), C_INK);
}

static int qs_click(int mx, int my, int W, int H)
{
    int x, y;
    qs_rect(W, H, &x, &y);
    if (!qs_at(mx, my, W, H)) {
        qs_open = 0;
        klog("wm: quick settings closed");
        return 1;
    }

    if (my >= y + QS_H - 46) {
        if (mx >= x + QS_W - 120) {
            qs_open = 0;
            open_fixed(WIN_SETTINGS);
            settings_open_page(1);
            klog("wm: quick settings opened settings");
            return 1;
        }
        return 1;
    }

    int on[8] = { settings_wifi_enabled(), settings_bt(), settings_airplane(),
                  settings_saver(), settings_accessibility(), settings_project() != 0,
                  settings_night_light(), settings_dnd() };
    for (int i = 0; i < 8; i++) {
        int col = i % 3, row = i / 3;
        int tx = x + 16 + col * (QS_TILE_W + QS_GAP);
        int ty = y + 44 + row * (QS_TILE_H + QS_GAP);
        if (mx >= tx && mx < tx + QS_TILE_W && my >= ty && my < ty + QS_TILE_H) {
            int next = !on[i];
            static const char *const names[8] = {
                "wifi", "bluetooth", "airplane", "saver", "accessibility", "project",
                "nightlight", "dnd"
            };
            if (i == 5) {
                int mode = (settings_project() + 1) % 4;
                settings_set_project(mode);
                next = mode != 0;
                serial_write("wm: project mode=");
                serial_write_dec((uint64_t)mode);
                serial_write("\n");
            } else if (i == 0) {
                settings_set_wifi_on(next);
            } else if (i == 1) {
                settings_set_bt(next);
            } else if (i == 2) {
                settings_set_airplane(next);
            } else if (i == 3) {
                settings_set_saver(next);
            } else if (i == 4) {
                settings_set_accessibility(next);
            } else if (i == 6) {
                settings_set_night_light(next);
            } else {
                settings_dnd_set(next, settings_dnd_start_h(), settings_dnd_end_h());
                serial_write(next ? "notif: dnd on " : "notif: dnd off ");
                serial_write_dec((uint64_t)settings_dnd_start_h());
                serial_write("-");
                serial_write_dec((uint64_t)settings_dnd_end_h());
                serial_write("\n");
                if (!next) notif_quiet_flush();
            }
            on[i] = next;
            klog("wm: quickset %s %s", names[i], on[i] ? "on" : "off");
            painted_once = 0;
            return 1;
        }
    }

    int sy = y + 44 + 3 * QS_TILE_H + QS_GAP + 22;
    if (my >= sy + 8 && my < sy + 34 && mx >= x + 18 && mx < x + QS_W - 18) {
        int v = (mx - x - 18) * 100 / (QS_W - 36);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        settings_set_brightness(v);
        klog("wm: brightness %d", v);
        painted_once = 0;
        return 1;
    }
    sy += 56;
    if (my >= sy - 4 && my < sy + 20 && mx >= x + QS_W - 48 && mx < x + QS_W - 20) {
        settings_set_sound(!settings_sound());
        audio_set_ui_enabled(settings_sound());
        painted_once = 0;
        klog("wm: mute %s", settings_sound() ? "off" : "on");
        klog("wm: quickset sound %s", settings_sound() ? "on" : "off");
        return 1;
    }
    if (my >= sy + 8 && my < sy + 34 && mx >= x + 18 && mx < x + QS_W - 18) {
        int v = (mx - x - 18) * 100 / (QS_W - 36);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        settings_set_volume(v);
        klog("wm: volume %d", v);
        return 1;
    }
    int ty2 = (y + 44 + 3 * QS_TILE_H + QS_GAP + 22) + 56 + 40;
    if (mx >= x + 18 && mx < x + QS_W - 18) {
        if (my >= ty2 && my < ty2 + 16) { settings_set_sound(!settings_sound()); audio_set_ui_enabled(settings_sound()); klog("wm: quickset sound %s", settings_sound() ? "on" : "off"); return 1; }
        if (my >= ty2 + 18 && my < ty2 + 34) { settings_toggle_theme(); klog("wm: quickset theme"); return 1; }
        if (my >= ty2 + 36 && my < ty2 + 52) { settings_net_apply(settings_net_dhcp() ? 0 : 1, settings_net_ip(), settings_net_mask(), settings_net_gw(), settings_net_dns()); klog("wm: quickset network"); return 1; }
    }
    return 1;
}

#define POWER_W 210
#define POWER_H 142

static void power_rect(int W, int H, int *x, int *y)
{
    *x = W - POWER_W - 12;
    *y = H - TASKBAR_H - POWER_H - 8;
    if (*y < 4) *y = 4;
}

static int power_at(int mx, int my, int W, int H)
{
    int x, y;
    power_rect(W, H, &x, &y);
    return mx >= x && mx < x + POWER_W && my >= y && my < y + POWER_H;
}

static void draw_power_confirm(int W, int H)
{
    int dw = 360, dh = 130;
    int dx = (W - dw) / 2, dy = (H - dh) / 2;
    gfx_blend_rect(0, 0, W, H, C_BLACK, 120);
    gfx_fill(dx, dy, dw, dh, C_WHITE);
    gfx_round_rect(dx, dy, dw, dh, 8, C_CHROME_EDGE);
    const char *msg = (power_confirm == 2) ? "Voulez-vous vraiment arrêter ?" : "Voulez-vous vraiment redémarrer ?";
    gfx_text_ui_bold(dx + 20, dy + 20, msg, C_INK);
    /* Oui button */
    int bx = dx + 40, by = dy + 70;
    gfx_fill(bx, by, 100, 32, C_ACCENT);
    gfx_text_ui(bx + 36, by + 8, "Oui", C_WHITE);
    /* Non button */
    bx = dx + 200;
    gfx_fill(bx, by, 100, 32, C_HOVER);
    gfx_round_rect(bx, by, 100, 32, 4, C_CHROME_EDGE);
    gfx_text_ui(bx + 34, by + 8, "Non", C_INK);
}

#define SECURE_BTN_W 340
#define SECURE_ROW_H 44
#define SECURE_STEP  54
#define SECURE_ROWS  5

static void secure_layout(int W, int H, int *bx, int *by)
{
    *bx = W / 2 - SECURE_BTN_W / 2;
    *by = H / 2 - 150;
}

static void draw_secure(int W, int H)
{
    gfx_fill(0, 0, W, H, gfx_rgb(0x1F, 0x1F, 0x1F));
    const char *title = "Sécurité WindClone";
    gfx_text_ui_bold(W / 2 - gfx_text_ui_width(title) / 2, 80, title, C_WHITE);
    const char *sub = "Ctrl+Alt+Suppr";
    gfx_text_ui(W / 2 - gfx_text_ui_width(sub) / 2, 108, sub, gfx_rgb(0xA8, 0xA8, 0xA8));
    static const char *const opts[SECURE_ROWS] = {
        "Verrouiller", "Changer d'utilisateur", "Gestionnaire des tâches",
        "Annuler", "Arrêter"
    };
    int bx, by;
    secure_layout(W, H, &bx, &by);
    int mx = mouse_x(), my = mouse_y();
    for (int i = 0; i < SECURE_ROWS; i++) {
        int ry = by + i * SECURE_STEP;
        int hot = mx >= bx && mx < bx + SECURE_BTN_W && my >= ry && my < ry + SECURE_ROW_H;
        gfx_round_rect(bx, ry, SECURE_BTN_W, SECURE_ROW_H, 6, hot ? gfx_rgb(0x00, 0x5F, 0xB8) : C_HOVER);
        gfx_text_ui(bx + 20, ry + 14, opts[i], hot ? C_WHITE : C_INK);
    }
    gfx_text_ui(W / 2 - gfx_text_ui_width("Échap = annuler") / 2, by + SECURE_ROWS * SECURE_STEP + 16,
                "Échap = annuler", gfx_rgb(0xA8, 0xA8, 0xA8));
}

static void draw_shutdown_box(int W, int H)
{
    int dw = 320, dh = 160;
    int dx = (W - dw)/2, dy = (H - dh)/2;
    int mx = mouse_x(), my = mouse_y();
    gfx_blend_rect(0, 0, W, H, C_BLACK, 100);
    gfx_shadow_round(dx, dy, dw, dh, 8, 22, 7, 150);
    gfx_fill(dx, dy, dw, dh, C_WHITE);
    gfx_round_rect(dx, dy, dw, dh, 8, C_CHROME_EDGE);
    gfx_text_ui_bold(dx + 20, dy + 16, "Arrêter l'ordinateur", C_INK);
    const char *opts[3] = { "Arrêter", "Redémarrer", "Annuler" };
    for (int i = 0; i < 3; i++) {
        int bx = dx + 20, by = dy + 50 + i*34;
        int hot = mx >= bx && mx < bx + dw - 40 && my >= by && my < by + 28;
        int sel = (i == shutdown_sel);
        gfx_fill(bx, by, dw - 40, 28, sel ? C_ACCENT : (hot ? C_HOVER : C_HOVER));
        gfx_round_rect(bx, by, dw - 40, 28, 4, sel ? C_ACCENT_DEEP : C_CHROME_EDGE);
        gfx_text_ui(bx + 12, by + 6, opts[i], sel ? C_WHITE : C_INK);
    }
}

static void draw_power_menu(int W, int H)
{
    int x, y;
    power_rect(W, H, &x, &y);
    int mx = mouse_x(), my = mouse_y();

    gfx_blur_rect(x, y, POWER_W, POWER_H);
    gfx_blend_rect(x + 6, y + 8, POWER_W, POWER_H, C_BLACK, 40);
    gfx_round_rect(x, y, POWER_W, POWER_H, 8, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, POWER_W - 2, POWER_H - 2, 7, C_WHITE);
    gfx_text_ui_bold(x + 14, y + 10, tr("arreter"), C_MUTED);

    int rows[3] = { y + 34, y + 68, y + 102 };
    static const char *const labels[3] = { "Verrouiller", "Redémarrer", "Éteindre" };
    for (int i = 0; i < 3; i++) {
        int hot = mx >= x + 6 && mx < x + POWER_W - 6 &&
                  my >= rows[i] && my < rows[i] + 30;
        if (hot)
            gfx_round_rect(x + 6, rows[i], POWER_W - 12, 30, 4, C_HOVER);
        enum wc_icon ic = (i == 0) ? WC_ICON_USER :
                          (i == 1) ? WC_ICON_UPDATE : WC_ICON_POWER;
        gfx_blit_argb_tint(wc_icon_pixels(ic, 16), 16, x + 14, rows[i] + 7, C_INK);
        gfx_text_ui(x + 38, rows[i] + 8, labels[i], C_INK);
    }
}

static int power_click(int mx, int my, int W, int H)
{
    int x, y;
    power_rect(W, H, &x, &y);
    if (!power_at(mx, my, W, H)) {
        power_open = 0;
        klog("wm: power menu closed");
        return 1;
    }
    if (my >= y + 34 && my < y + 64) {
        power_open = 0;
        klog("wm: power lock");
        login_lock();
        return 1;
    }
    if (my >= y + 68 && my < y + 98) {
        power_open = 0;
        power_confirm = 1;
        painted_once = 0;
        klog("wm: power reboot confirm");
        return 1;
    }
    if (my >= y + 102 && my < y + 132) {
        power_open = 0;
        power_confirm = 2;
        painted_once = 0;
        klog("wm: power shutdown confirm");
        return 1;
    }
    return 1;
}

/* One mouse press, resolved in the order a desktop user means it: an open
 * menu first, then the taskbar, then title bars, then window bodies, then
 * icons. */
static void tb_activate_id(int id)
{
    if (id >= WIN_TOTAL) {
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; klog("wm: power menu closed"); }
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        desktop_taskbar_app_launch(id - WIN_TOTAL);
        return;
    }
    if (id < 0 || id >= WIN_TOTAL || !wins[id].open)
        return;
    if (wins[id].desktop != -1 && wins[id].desktop != current_desktop)
        current_desktop = wins[id].desktop;
    int gids[WIN_TOTAL];
    int gn = task_group_of(id, gids, WIN_TOTAL);
    if (gn <= 1) {
        if (!wins[id].open) {
            wins[id].open = 1; wins[id].min = 0;
            wins[id].anim_open = anim_clock(); wins[id].paint_slide = ANIM_TRAVEL;
            raise_window(id);
            klog("wm: window opened from taskbar");
            return;
        }
        if (wins[id].min) {
            wins[id].min = 0;
            wins[id].anim_min = 0;
            wins[id].anim_open = anim_clock();
            wins[id].paint_slide = ANIM_TRAVEL;
            raise_window(id);
            klog("wm: window restored from taskbar");
            if (wins[id].snap) {
                serial_write("wm: snap restored zone=");
                serial_write_dec((uint64_t)wins[id].snap);
                serial_write(" ");
                serial_write_dec((uint64_t)wins[id].w);
                serial_write("x");
                serial_write_dec((uint64_t)wins[id].h);
                serial_write(" at ");
                serial_write_dec((uint64_t)wins[id].x);
                serial_write(",");
                serial_write_dec((uint64_t)wins[id].y);
                serial_write("\n");
                klog("wm: snap restored %d %dx%d at %d,%d", wins[id].snap,
                     wins[id].w, wins[id].h, wins[id].x, wins[id].y);
            }
        } else if (focused() == id) {
            wins[id].min = 1;
            wins[id].anim_min = anim_clock();
            wins[id].paint_close = 0;
            klog("wm: window minimised");
            serial_write("wm: min start tick ");
            serial_write_dec(wins[id].anim_min);
            serial_write("\n");
        } else {
            raise_window(id);
            klog("wm: taskbar raised");
        }
        return;
    }
    int focus_in = 0, any_vis = 0, first_vis = -1, first_open = -1;
    for (int k = 0; k < gn; k++) {
        int mid = gids[k];
        if (!wins[mid].open) continue;
        if (first_open < 0) first_open = mid;
        if (!wins[mid].min) {
            if (first_vis < 0) first_vis = mid;
            if (focused() == mid) focus_in = 1;
        }
    }
    if (focus_in) {
        tb_restore_id = focused();
        for (int k = 0; k < gn; k++) {
            int mid = gids[k];
            if (!wins[mid].open || wins[mid].min) continue;
            wins[mid].min = 1;
            wins[mid].anim_min = anim_clock();
            wins[mid].paint_close = 0;
        }
        klog("wm: window minimised");
        serial_write("wm: taskgroup minimise ");
        serial_write_dec((uint64_t)gn);
        serial_write("\n");
    } else if (!any_vis) {
        int pick = tb_restore_id;
        int ok = 0;
        for (int k = 0; k < gn; k++)
            if (gids[k] == pick && wins[pick].open) ok = 1;
        if (!ok) pick = first_open >= 0 ? first_open : id;
        wins[pick].min = 0;
        wins[pick].anim_min = 0;
        wins[pick].anim_open = anim_clock();
        wins[pick].paint_slide = ANIM_TRAVEL;
        raise_window(pick);
        klog("wm: window restored from taskbar");
        serial_write("wm: taskgroup restore ");
        serial_write_dec((uint64_t)gn);
        serial_write("\n");
    } else if (any_vis) {
        int pick = first_vis >= 0 ? first_vis : id;
        raise_window(pick);
        klog("wm: taskbar raised");
    }
}

/* A double-click on a resize border is deliberately inert: the first press
 * may arm a resize, but the second within the double-click window is dropped
 * instead of restarting it or being mistaken for a title double-click. */
static int edge_double_click(int id, int mx, int my)
{
    uint64_t now = anim_clock();
    if (edge_dbl_id == id && now - edge_dbl_tick <= DBL_CLICK_TICKS &&
        mx >= edge_dbl_x - 8 && mx <= edge_dbl_x + 8 &&
        my >= edge_dbl_y - 8 && my <= edge_dbl_y + 8) {
        edge_dbl_id = -1;
        return 1;
    }
    edge_dbl_id = id;
    edge_dbl_tick = now;
    edge_dbl_x = mx;
    edge_dbl_y = my;
    return 0;
}

static void handle_press(int mx, int my, int W, int H)
{
    rubber_armed = 0;
    rubber_active = 0;
    drag_restore = 0;
    if (power_screen) {
        power_screen_press(mx, my, W, H);
        return;
    }
    if (quicklink_open) {
        int row = quicklink_row_at(mx, my, W, H);
        if (row >= 0) {
            serial_write("wm: quicklink click ");
            serial_write_dec((uint64_t)row);
            serial_write("\n");
            quicklink_activate(row, W, H);
        } else {
            quicklink_close();
        }
        return;
    }
    if (widgets_open) {
        int wbw = widgets_btn_w(W);
        int on_btn = my >= H - TASKBAR_H && wbw > 0 && mx >= 8 && mx < 8 + wbw;
        if (!on_btn) {
            widgets_open = 0;
            painted_once = 0;
            klog("wm: widgets closed");
            serial_write("wm: widgets closed\n");
        }
    }
    /* The hidden-icons flyout owns the press while it is open: a cell runs its
     * action, anywhere else dismisses the panel and stops there. */
    if (tray_hidden_open) {
        int ids[12];
        int tn = tray_app_ids(ids, 12);
        int n = 1 + tn;
        int px, py, pw, ph;
        tray_hidden_rect(W, H, n, &px, &py, &pw, &ph);
        int col = (mx - (px + HIDDEN_PAD)) / HIDDEN_STEP;
        int row = (my - (py + HIDDEN_PAD)) / HIDDEN_STEP;
        int cx = px + HIDDEN_PAD + col * HIDDEN_STEP;
        int cy = py + HIDDEN_PAD + row * HIDDEN_STEP;
        int inside = row >= 0 && col >= 0 && col < HIDDEN_COLS && row * HIDDEN_COLS + col < n &&
                     mx >= cx && mx < cx + HIDDEN_CELL && my >= cy && my < cy + HIDDEN_CELL;
        if (inside) {
            int idx = row * HIDDEN_COLS + col;
            tray_hidden_open = 0;
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) power_open = 0;
            if (idx == 0) {
                open_fixed(WIN_TRASH);
                serial_write("wm: tray trash\n");
                klog("wm: tray trash opened");
            } else {
                int id = ids[idx - 1];
                struct window *tw = &wins[id];
                tw->min = 0;
                raise_window(id);
                serial_write("wm: tray app click ");
                serial_write(tw->title ? tw->title : "");
                serial_write(" pid ");
                serial_write_dec((uint64_t)(tw->pid > 0 ? tw->pid : 0));
                serial_write("\n");
                serial_write("wm: tray app activate ");
                serial_write(tw->title ? tw->title : "");
                serial_write("\n");
                klog("wm: tray app clicked");
            }
            painted_once = 0;
            return;
        }
        tray_hidden_open = 0;
        painted_once = 0;
        serial_write("wm: tray hidden closed\n");
        klog("wm: tray hidden closed");
        return;
    }
    if (tb_overflow_open) {
        tb_overflow_rebuild(W);
        int px, py, pw, ph;
        tb_overflow_rect(W, H, &px, &py, &pw, &ph);
        if (mx >= px && mx < px + pw && my >= py + 30 &&
            my < py + 30 + tb_overflow_n * TB_OVF_ROW) {
            int row = (my - (py + 30)) / TB_OVF_ROW;
            if (row >= 0 && row < tb_overflow_n) {
                int ent = tb_overflow_ent[row];
                tb_overflow_open = 0;
                if (ent >= WIN_TOTAL) {
                    int ai = ent - WIN_TOTAL;
                    if (ai >= 0 && ai < tb_app_pin_n) {
                        serial_write("wm: taskbar overflow pick app ");
                        serial_write(tb_app_pins[ai]);
                        serial_write("\n");
                        desktop_taskbar_app_launch(ai);
                    }
                } else if (ent >= 0 && ent < WIN_TOTAL && wins[ent].open) {
                    int was_min = wins[ent].min;
                    wins[ent].min = 0;
                    wins[ent].anim_min = 0;
                    wins[ent].anim_open = anim_clock();
                    wins[ent].paint_slide = ANIM_TRAVEL;
                    raise_window(ent);
                    serial_write("wm: taskbar overflow pick ");
                    serial_write(wins[ent].title ? wins[ent].title : "");
                    serial_write("\n");
                    if (was_min) serial_write("wm: window restored from taskbar\n");
                    klog("wm: taskbar overflow pick");
                }
                painted_once = 0;
                serial_write("wm: taskbar overflow closed\n");
                return;
            }
        }
        tb_overflow_open = 0;
        painted_once = 0;
        serial_write("wm: taskbar overflow closed\n");
        return;
    }
    if (clock_ctx_open) {
        int x, y;
        clock_ctx_rect(W, H, &x, &y);
        int hit = mx >= x && mx < x + CLOCK_CTX_W && my >= y && my < y + CLOCK_CTX_H;
        clock_ctx_open = 0;
        painted_once = 0;
        if (hit) {
            open_fixed(WIN_SETTINGS);
            settings_open_datetime();
            serial_write("wm: clock adjust datetime\n");
            klog("wm: clock adjust datetime");
        }
        return;
    }
    if (mixer_open) {
        mixer_click(mx, my, W, H);
        return;
    }
    if (desk_msg_open) {
        desk_msg_click(mx, my, W, H);
        return;
    }
    if (desk_openwith) {
        desk_openwith_click(mx, my, W, H);
        return;
    }
    if (desk_props_open) {
        desk_props_click(mx, my, W, H);
        return;
    }
    if (snap_layout_open) {
        /* The hover flyout opens while the pointer rests on the maximise
         * button. A click on that same button must still toggle the window
         * (restore after maximise) instead of only dismissing the flyout. */
        int sw = snap_layout_win;
        if (sw >= 0 && sw < WIN_TOTAL && wins[sw].open &&
            title_button_at(&wins[sw], mx, my) == BTN_MAX) {
            snap_layout_open = 0;
            snap_layout_pinned = 0;
            snap_layout_win = -1;
            painted_once = 0;
            /* 0.1.953 : cliquer le bouton Agrandir doit aussi donner le focus
             * a la fenetre ; le volet d'accrochage ouvert au survol sautait
             * raise_window() et les frappes restaient a l'ancienne fenetre. */
            raise_window(sw);
            set_maximised(&wins[sw], !wins[sw].max, W, H);
            return;
        }
        int clicked = snap_layout_cell_at(snap_layout_x, snap_layout_y, mx, my);
        if (clicked >= 0) {
            int id = snap_layout_win;
            if (id >= 0 && id < WIN_TOTAL && wins[id].open) {
                struct window *w = &wins[id];
                if (!w->max && !w->snap) {
                    w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
                }
                static const char *const lnames[6] = {
                    "left", "right", "quarter", "quarter_right",
                    "quarter_bottom_left", "quarter_bottom_right"
                };
                static const int zones[6] = {
                    SNAP_LEFT, SNAP_RIGHT, SNAP_TL, SNAP_TR, SNAP_BL, SNAP_BR
                };
                snap_rect(zones[clicked], W, H, &w->x, &w->y, &w->w, &w->h);
                w->max = 0;
                w->snap = zones[clicked];
                w->fullscreen = 0;
                raise_window(id);
                serial_write("wm: snap layout ");
                serial_write_dec((uint64_t)clicked);
                serial_write("\n");
                serial_write(clicked < 2 ? "wm: snap layout mode 2\n" : "wm: snap layout mode 4\n");
                serial_write("wm: snap applied ");
                serial_write(lnames[clicked]);
                serial_write(" ");
                serial_write_dec((uint64_t)w->w);
                serial_write("x");
                serial_write_dec((uint64_t)w->h);
                serial_write(" at ");
                serial_write_dec((uint64_t)w->x);
                serial_write(",");
                serial_write_dec((uint64_t)w->y);
                serial_write("\n");
                desktop_persist_windows();
            }
        }
        /* Volet ouvert au survol : un clic hors du volet le ferme sans
         * avaler le clic (barre des taches, autre fenetre). Le volet epingle
         * (Win+Z, clic droit) garde son clic modal. */
        int was_pinned = snap_layout_pinned;
        snap_layout_open = 0;
        snap_layout_pinned = 0;
        snap_layout_win = -1;
        painted_once = 0;
        if (was_pinned)
            return;
    }
    if (tb_thumb_open && tb_thumb_win < 0 && tb_tip_app >= 0) {
        int cx, cy;
        tb_card_rect(W, H, &cx, &cy);
        if (mx >= cx && mx < cx + TB_CARD_W && my >= cy && my < cy + TB_CARD_H) {
            int ai = tb_tip_app;
            tb_thumb_open = 0;
            tb_thumb_id = -1;
            tb_tip_app = -1;
            desktop_taskbar_app_launch(ai);
            serial_write("wm: thumbnail hide\n");
            serial_write("wm: tasktip hide\n");
            painted_once = 0;
            return;
        }
    }
    if (tb_thumb_open && tb_thumb_win >= 0) {
        int ci = 0;
        if (tb_card_at(mx, my, W, H, &ci)) {
            int cx, cy, cw, ch;
            tb_card_rect_at(W, H, ci, &cx, &cy, &cw, &ch);
            int id = (ci >= 0 && ci < tb_cards_n) ? tb_card_ids[ci] : tb_thumb_win;
            int xb = cx + cw - 30, yb = cy + 6;
            if (mx >= xb && mx < xb + 24 && my >= yb && my < yb + 24) {
                const char *ct = wins[id].title ? wins[id].title : "";
                serial_write("wm: thumbnail close ");
                serial_write_dec((uint64_t)id);
                serial_write(" ");
                serial_write(ct);
                serial_write("\n");
                klog("wm: thumbnail close %d %s", id, ct);
                tb_thumb_open = 0;
                tb_thumb_id = -1;
                tb_cards_n = 0;
                close_window(id);
                painted_once = 0;
                serial_write("wm: thumbnail hide\n");
                serial_write("wm: tasktip hide\n");
                return;
            }
            if (id >= 0 && id < WIN_TOTAL && wins[id].open) {
                int is_group = tb_cards_n > 1;
                if (!is_group && focused() == id) {
                    wins[id].min = 1;
                    wins[id].anim_min = anim_clock();
                    wins[id].paint_close = 0;
                    serial_write("wm: thumbnail minimise ");
                    serial_write(wins[id].title ? wins[id].title : "");
                    serial_write("\n");
                    klog("wm: thumbnail minimise %s", wins[id].title ? wins[id].title : "");
                } else {
                    int was_min = wins[id].min;
                    wins[id].min = 0;
                    wins[id].anim_min = 0;
                    wins[id].anim_open = anim_clock();
                    wins[id].paint_slide = ANIM_TRAVEL;
                    raise_window(id);
                    serial_write("wm: thumbnail activate ");
                    serial_write(wins[id].title ? wins[id].title : "");
                    serial_write("\n");
                    klog("wm: thumbnail activate %s", wins[id].title ? wins[id].title : "");
                    if (was_min) serial_write("wm: window restored from taskbar\n");
                }
            }
            tb_thumb_open = 0;
            tb_thumb_id = -1;
            tb_cards_n = 0;
            painted_once = 0;
            serial_write("wm: thumbnail hide\n");
            serial_write("wm: tasktip hide\n");
            return;
        }
    }
    if (clip_hist_open) {
        int x = W - 320, y = 60;
        if (x < 4) x = 4;
        int h = 40 + clip_hist_count * 30 + 34;
        if (h < 104) h = 104;
        /* Tout effacer: clears the list and persists the empty history. */
        if (mx >= x + 170 && mx < x + 294 && my >= y + h - 32 && my < y + h - 6) {
            if (clip_hist_count > 0) clip_hist_clear();
            return;
        }
        /* Per-entry pin and delete buttons on the right of each row. */
        if (my >= y + 30 && my < y + 30 + clip_hist_count * 30 && mx >= x + 252 && mx < x + 304) {
            int idx = (my - (y + 30)) / 30;
            if (idx >= 0 && idx < clip_hist_count) {
                int ry = y + 30 + idx * 30;
                if (my < ry || my >= ry + 26) return;
                if (mx < x + 278) {
                    clip_hist_toggle_pin(idx);
                } else {
                    clip_hist_delete(idx);
                }
                painted_once = 0;
                return;
            }
        }
        /* click on an entry: copy it to wc_clip and close */
        if (mx >= x && mx < x + 252 && my >= y && my < y + 30 + clip_hist_count * 30) {
            int idx = (my - (y + 30)) / 30;
            if (idx >= 0 && idx < clip_hist_count) {
                wc_clip_len = clip_hist_len[idx];
                if (wc_clip_len > 2047) wc_clip_len = 2047;
                for (int i = 0; i < wc_clip_len; i++) wc_clip[i] = clip_hist[idx][i];
                wc_clip[wc_clip_len] = '\0';
                serial_write("wm: clipboard history pick ");
                serial_write_dec((uint64_t)idx);
                serial_write(" chars=");
                serial_write_dec((uint64_t)wc_clip_len);
                serial_write("\n");
                serial_write("wm: clipboard history paste\n");
                int fid = focused();
                int fk = fid >= 0 ? wins[fid].kind : -1;
                if (fk == WIN_NOTE) { notewin_key(22); painted_once = 0; }
                else if (fk == WIN_WORDPAD) { wordpad_key(22); painted_once = 0; }
                else if (fk == WIN_TERM) { shell_key(22); painted_once = 0; }
                else if (fk == WIN_PROGRAM) {
                    int tp = desktop_key_pid();
                    if (tp > 0 && keyboard_owner() == tp) { keyboard_push(22); proc_input_wake(tp); }
                }
            }
        }
        clip_hist_open = 0;
        painted_once = 0;
        klog("wm: clipboard history closed");
        return;
    }
    if (shutdown_box) {
        static const char *const sd_opts[3] = { "Arrêter", "Redémarrer", "Annuler" };
        int dw = 320, dh = 160;
        int dx = (W - dw)/2, dy = (H - dh)/2;
        for (int i = 0; i < 3; i++) {
            int bx = dx + 20, by = dy + 50 + i*34;
            if (mx >= bx && mx < bx + dw - 40 && my >= by && my < by + 28) {
                shutdown_box = 0;
                shutdown_sel = 0;
                painted_once = 0;
                serial_write("wm: shutdown box click ");
                serial_write(sd_opts[i]);
                serial_write("\n");
                if (i == 0) power_shutdown();
                else if (i == 1) power_reboot();
                return;
            }
        }
        return;
    }
    if (secure_open) {
        int bx, by;
        secure_layout(W, H, &bx, &by);
        if (mx >= bx && mx < bx + SECURE_BTN_W) {
            for (int i = 0; i < SECURE_ROWS; i++) {
                int ry = by + i * SECURE_STEP;
                if (my >= ry && my < ry + SECURE_ROW_H) {
                    secure_open = 0;
                    painted_once = 0;
                    if (i == 0) {
                        serial_write("wm: secure lock\n");
                        login_lock();
                    } else if (i == 1) {
                        serial_write("wm: secure switch user\n");
                        login_switch_user();
                    } else if (i == 2) {
                        serial_write("wm: secure taskmgr\n");
                        desktop_open_taskmgr();
                    } else if (i == 3) {
                        serial_write("wm: secure cancel\n");
                    } else {
                        serial_write("wm: secure shutdown\n");
                        power_shutdown();
                    }
                    return;
                }
            }
        }
        return;
    }
    if (power_confirm) {
        int dw = 360, dh = 130;
        int dx = (W - dw) / 2, dy = (H - dh) / 2;
        int by = dy + 70;
        /* Oui */
        if (mx >= dx + 40 && mx < dx + 140 && my >= by && my < by + 32) {
            int mode = power_confirm;
            power_confirm = 0;
            painted_once = 0;
            /* shutdown screen */
            gfx_fill(0, 0, W, H, C_BLACK);
            /* logo placeholder text */
            gfx_text_ui(W/2 - 40, H/2 - 20, "WindClone", C_WHITE);
            gfx_text_ui(W/2 - 60, H/2 + 10, "Arret en cours...", C_WHITE);
            /* flush not needed; call power */
            if (mode == 2) power_shutdown(); else power_reboot();
            return;
        }
        /* Non */
        if (mx >= dx + 200 && mx < dx + 300 && my >= by && my < by + 32) {
            power_confirm = 0;
            painted_once = 0;
            return;
        }
        return;
    }
    if (tb_ctx_open) {
        int x, y;
        tb_ctx_menu_rect(W, H, &x, &y);
        int item = -1, member = -1, recent_idx = -1;
        if (mx >= x && mx < x + TB_CTX_W) {
            int ry = y + TB_CTX_HDR + 2;
            if (tb_ctx_count > 1) {
                int list_h = tb_ctx_count * TB_CTX_ROW;
                if (my >= ry && my < ry + list_h)
                    member = (my - ry) / TB_CTX_ROW;
                ry += list_h;
            }
            int rn = tb_ctx_recent_n();
            if (rn > 0) {
                ry += TB_CTX_ROW; /* section heading */
                if (my >= ry && my < ry + rn * TB_CTX_ROW)
                    recent_idx = (my - ry) / TB_CTX_ROW;
                ry += rn * TB_CTX_ROW;
            }
            if (my >= ry && my < ry + TB_CTX_ROW) item = 0;
            else if (my >= ry + TB_CTX_ROW && my < ry + 2 * TB_CTX_ROW) item = 1;
            else if (my >= ry + 2 * TB_CTX_ROW && my < ry + 3 * TB_CTX_ROW) item = 2;
            else if (my >= ry + 3 * TB_CTX_ROW && my < ry + 4 * TB_CTX_ROW) item = 3;
        }
        tb_ctx_activate(member, recent_idx, item);
        klog("wm: task button menu");
        tb_ctx_open = 0;
        tb_ctx_sel = -1;
        tb_ctx_kbd = 0;
        painted_once = 0;
        return;
    }
    /* (diagnostic removed) */
    /* The Run dialog is modal in the one sense that matters: a click outside
     * it dismisses it and goes no further, so a half-typed command cannot be
     * lost to the window that happened to be underneath. */
    if (run_open) {
        int rx, ry;
        run_rect(W, H, &rx, &ry);
        if (mx < rx || mx >= rx + RUN_W || my < ry || my >= ry + RUN_H) {
            run_close();
            return;
        }
        int okx = rx + RUN_W - 18 - 88, oky = ry + RUN_H - 36;
        int cxl = okx - 8 - 88;
        if (mx >= okx && mx < okx + 88 && my >= oky && my < oky + 26) {
            serial_write("wm: run click ok\n");
            desktop_key_char('\n');
            return;
        }
        if (mx >= cxl && mx < cxl + 88 && my >= oky && my < oky + 26) {
            serial_write("wm: run click cancel\n");
            run_close();
            return;
        }
        return;
    }

    if (search_open) {
        int sx, sy;
        search_rect(W, H, &sx, &sy);
        if (mx < sx || mx >= sx + SEARCH_W || my < sy || my >= sy + SEARCH_H) {
            search_close();
            return;
        }
        /* click on a result row */
        int ry0 = sy + 64;
        for (int i = 0; i < search_count; i++) {
            int iy = ry0 + i * 24;
            if (my >= iy - 2 && my < iy + 22) {
                search_sel = i;
                /* open */
                if (search_result_kind[i] == 2) {
                    for (int w = 0; w < WIN_TOTAL; w++)
                        if (wins[w].kind == WIN_SETTINGS) { wins[w].open = 1; wins[w].min = 0; raise_window(w); }
                }
                search_close();
                return;
            }
        }
        return;
    }

    /* The application menu owns the press while it is open, like any menu. */
    if (appmenu_open) {
        int row = appmenu_row_at(mx, my, W, H);
        if (row >= 0)
            appmenu_activate(row);
        else
            appmenu_close();
        return;
    }

    /* A context menu owns the press while it is open, exactly as the start
     * menu does: a row runs its action, anywhere else dismisses the panel and
     * stops there. */
    if (ctx_open) {
        if (ctx_sub >= 0) {
            int item = ctx_sub_item_at(mx, my, W, H);
            if (item >= 0) {
                ctx_sub_act(item, W, H);
                return;
            }
            if (ctx_row_at(mx, my) < 0) {
                ctx_close();
                painted_once = 0;
                return;
            }
        }
        int row = ctx_row_at(mx, my);
        if (row >= 0)
            ctx_act(row, W, H);
        else
            ctx_close();
        return;
    }

    /* The thin Show desktop button at the far right of the taskbar toggles
     * every window between minimised and restored, even when a panel is open. */
    if (mx >= W - SHOWDESK_W && mx < W && my >= H - TASKBAR_H && my < H) {
        if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
        if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
        if (power_open) { power_open = 0; klog("wm: power menu closed"); }
        if (cal_open) cal_close_panel();
        if (tray_hidden_open) { tray_hidden_open = 0; painted_once = 0; }
        if (tv_open) { tv_open = 0; painted_once = 0; }
        if (notif_open) notif_close();
        serial_write("wm: taskbar show desktop button\n");
        klog("wm: taskbar show desktop button");
        toggle_show_desktop();
        painted_once = 0;
        return;
    }

    /* Toast pop-up owns the press while visible, unless the user already
     * opened the notification centre over it. */
    if (toast_open && !notif_open) {
        int tw = 260, th = 56;
        int tx = W - tw - 8;
        int ty = H - TASKBAR_H - th - 8;
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th) {
            if (toast_target >= 0 && mx >= tx + tw - 64 && mx < tx + tw - 10 &&
                my >= ty + 16 && my < ty + 40) {
                int tgt = toast_target;
                toast_open = 0;
                painted_once = 0;
                serial_write("wm: toast action ");
                serial_write(toast_title);
                serial_write("\n");
                desktop_notif_open_target(tgt);
                return;
            }
            toast_open = 0;
            notif_open = 1;
            painted_once = 0;
            klog("wm: notifications opened");
            serial_write("notif: opened\n");
            return;
        }
        toast_open = 0;
        painted_once = 0;
    }

    /* The notification panel owns the press while open. */
    if (notif_open) {
        int x = W - NOTIF_W - 8;
        int h = notif_count > 0 ? notif_count * NOTIF_ROW + 72 : 60;
        int y = H - TASKBAR_H - h - 8;
        if (y < 4) y = 4;
        /* A second click on the bell closes the panel it opened. */
        if (my >= H - TASKBAR_H && mx >= tray_bell_x(W) &&
            mx < tray_bell_x(W) + TRAY_BELL_W) {
            notif_close();
            klog("wm: notifications closed");
            serial_write("notif: closed\n");
            return;
        }
        /* Ne pas deranger toggle (header right). */
        if (mx >= x + NOTIF_W - 130 && mx < x + NOTIF_W - 10 &&
            my >= y + 5 && my < y + 27) {
            int on = !settings_dnd();
            settings_dnd_set(on, settings_dnd_start_h(), settings_dnd_end_h());
            serial_write(on ? "notif: dnd on " : "notif: dnd off ");
            serial_write_dec((uint64_t)settings_dnd_start_h());
            serial_write("-");
            serial_write_dec((uint64_t)settings_dnd_end_h());
            serial_write("\n");
            if (!on) notif_quiet_flush();
            painted_once = 0;
            return;
        }
        /* Quiet hours start/end (-/+ on each field) in the footer left. */
        if (notif_count > 0) {
            int by = y + h - 28;
            if (my >= by && my < by + 22 && mx >= x + 12 && mx < x + 92) {
                int st = settings_dnd_start_h();
                if (mx < x + 32) st = (st + 23) % 24;
                else if (mx >= x + 70) st = (st + 1) % 24;
                else return;
                settings_dnd_set(settings_dnd(), st, settings_dnd_end_h());
                serial_write("notif: dnd start ");
                serial_write_dec((uint64_t)settings_dnd_start_h());
                serial_write("\n");
                painted_once = 0;
                return;
            }
            if (my >= by && my < by + 22 && mx >= x + 96 && mx < x + 176) {
                int en = settings_dnd_end_h();
                if (mx < x + 112) en = (en + 23) % 24;
                else if (mx >= x + 152) en = (en + 1) % 24;
                else return;
                settings_dnd_set(settings_dnd(), settings_dnd_start_h(), en);
                serial_write("notif: dnd end ");
                serial_write_dec((uint64_t)settings_dnd_end_h());
                serial_write("\n");
                painted_once = 0;
                return;
            }
        }
        /* Tout effacer button */
        if (notif_count > 0) {
            int by = y + h - 28;
            if (mx >= x + NOTIF_W - 110 && mx < x + NOTIF_W - 12 &&
                my >= by && my < by + 22) {
                notif_clear();
                return;
            }
        }
        /* click on a notification removes it and opens the related app; alarm rows offer snooze 5/10 */
        if (mx >= x && mx < x + NOTIF_W && my >= y + 30 && my < y + 30 + notif_count * NOTIF_ROW) {
            int row = (my - (y + 30)) / NOTIF_ROW;
            if (row >= 0 && row < notif_count) {
                int nicon = notif_icon[row];
                int ry = y + 42 + row * NOTIF_ROW;
                int aidx = notif_alarm[row];
                if (aidx >= 0) {
                    /* buttons drawn in draw_notifications: 5 min at x+172..x+220, 10 min x+224..x+280 */
                    int by = ry + 12;
                    if (my >= by && my < by + 18) {
                        if (mx >= x + 172 && mx < x + 222) { alarm_snooze(aidx, 5); painted_once = 0; return; }
                        if (mx >= x + 226 && mx < x + 282) { alarm_snooze(aidx, 10); painted_once = 0; return; }
                    }
                }
                for (int i = row; i < notif_count - 1; i++) {
                    int j;
                    for (j = 0; j < 7 && notif_time[i+1][j]; j++) notif_time[i][j] = notif_time[i+1][j];
                    notif_time[i][j] = '\0';
                    for (j = 0; j < 31 && notif_title[i+1][j]; j++) notif_title[i][j] = notif_title[i+1][j];
                    notif_title[i][j] = '\0';
                    for (j = 0; j < 63 && notif_text[i+1][j]; j++) notif_text[i][j] = notif_text[i+1][j];
                    notif_text[i][j] = '\0';
                    notif_icon[i] = notif_icon[i+1];
                    notif_alarm[i] = notif_alarm[i+1];
                }
                notif_count--;
                notif_alarm[notif_count] = -1;
                notif_save();
                serial_write("notif: dismissed\n");
                painted_once = 0;
                /* open the related app or the Windows Update page */
                desktop_notif_open_target(nicon);
            }
            return;
        }
        if (!notif_at(mx, my, W, H) && my < H - TASKBAR_H) {
            notif_close();
            return;
        }
        if (my >= H - TASKBAR_H) {
            /* Taskbar stays usable: do not close the panel. */
            return;
        }
        return;
    }

    /* Task View owns the press while open. */
    if (tv_open) {
        /* Desktop switcher click. */
        int dthumb_w = 120, dthumb_h = 70, dgap = 12;
        int dtotal = desktop_count + 1;
        int dstart_x = (W - (dtotal * (dthumb_w + dgap) - dgap)) / 2;
        if (dstart_x < 10) dstart_x = 10;
        int dy = 60;
        if (settings_mt_vdesk())
        for (int d = 0; d < desktop_count; d++) {
            int dx = dstart_x + d * (dthumb_w + dgap);
            if (desktop_count > 1) {
                int xb = dx + dthumb_w - 22, yb = dy + 4;
                if (mx >= xb && mx < xb + 18 && my >= yb && my < yb + 18) {
                    int closing = d;
                    int dst = (closing == current_desktop) ? (closing > 0 ? closing - 1 : 0)
                                                           : current_desktop;
                    for (int wi = 0; wi < WIN_TOTAL; wi++) {
                        if (!wins[wi].open || wins[wi].desktop < 0) continue;
                        if (wins[wi].desktop == closing) wins[wi].desktop = dst;
                        else if (wins[wi].desktop > closing) wins[wi].desktop--;
                    }
                    if (current_desktop > closing) current_desktop--;
                    else if (current_desktop == closing) current_desktop = dst;
                    desktop_count--;
                    if (current_desktop >= desktop_count) current_desktop = desktop_count - 1;
                    if (current_desktop < 0) current_desktop = 0;
                    painted_once = 0;
                    serial_write("wm: virtual desktop closed\n");
                    serial_write("wm: virtual desktop current ");
                    serial_write_dec((uint64_t)(current_desktop + 1));
                    serial_write("\n");
                    klog("wm: virtual desktop closed -> %d", current_desktop + 1);
                    return;
                }
            }
            if (mx >= dx && mx < dx + dthumb_w && my >= dy && my < dy + dthumb_h) {
                current_desktop = d;
                rubber_armed = 0;
                rubber_active = 0;
                tv_open = 0;
                painted_once = 0;
                serial_write("wm: virtual desktop switched\n");
                serial_write("wm: virtual desktop current ");
                serial_write_dec((uint64_t)(current_desktop + 1));
                serial_write("\n");
                return;
            }
        }
        /* New desktop button. */
        if (settings_mt_vdesk()) {
            int dx = dstart_x + desktop_count * (dthumb_w + dgap);
            if (mx >= dx && mx < dx + dthumb_w && my >= dy && my < dy + dthumb_h) {
                if (desktop_count < VDESK_MAX) {
                    desktop_count++;
                    current_desktop = desktop_count - 1;
                    rubber_armed = 0;
                    rubber_active = 0;
                    serial_write("wm: virtual desktop created\n");
                    serial_write("wm: virtual desktop current ");
                    serial_write_dec((uint64_t)(current_desktop + 1));
                    serial_write("\n");
                }
                tv_open = 0;
                painted_once = 0;
                return;
            }
        }

        int n = 0;
        int ids[WIN_TOTAL];
        for (int i = 0; i < WIN_TOTAL; i++)
            if (wins[i].open && !wins[i].min &&
                (wins[i].desktop == -1 || wins[i].desktop == current_desktop))
                ids[n++] = i;

        int cols = n > 3 ? 3 : n;
        if (cols < 1) cols = 1;
        int thumb_w = (W - 80) / cols;
        int thumb_h = thumb_w * 3 / 4;
        if (thumb_h > 240) thumb_h = 240;
        int gap = 20;
        int total_w = cols * (thumb_w + gap) - gap;
        int start_x = (W - total_w) / 2;
        int start_y = 150;

        for (int i = 0; i < n; i++) {
            int col = i % cols;
            int row = i / cols;
            int tx = start_x + col * (thumb_w + gap);
            int ty = start_y + row * (thumb_h + 40);
            if (desktop_count > 1) {
                int bw = 150, bh = 22;
                int bx = tx + thumb_w - bw - 8, by = ty + thumb_h - bh - 6;
                if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
                    int target = (current_desktop + 1) % desktop_count;
                    int wid = ids[i];
                    wins[wid].desktop = target;
                    serial_write("wm: window moved desktop id=");
                    serial_write_dec((uint64_t)wid);
                    serial_write(" desktop=");
                    serial_write_dec((uint64_t)(target + 1));
                    serial_write(" title=");
                    serial_write(wins[wid].title ? wins[wid].title : "");
                    serial_write("\n");
                    klog("wm: window moved desktop %d -> %d", wid, target + 1);
                    painted_once = 0;
                    return;
                }
            }
            if (mx >= tx && mx < tx + thumb_w && my >= ty && my < ty + thumb_h) {
                raise_window(ids[i]);
                tv_open = 0;
                painted_once = 0;
                klog("wm: task view closed");
                klog("wm: task view selected window");
                serial_write("wm: task view selected id ");
                serial_write_dec((uint64_t)ids[i]);
                serial_write("\n");
                serial_write("wm: virtual desktop current ");
                serial_write_dec((uint64_t)(current_desktop + 1));
                serial_write("\n");
                return;
            }
        }
        /* Click outside closes Task View. */
        tv_open = 0;
        painted_once = 0;
        return;
    }

    /* The quick settings and power flyouts own the press the same way. */
    if (qs_open) {
        qs_click(mx, my, W, H);
        return;
    }
    if (power_open) {
        power_click(mx, my, W, H);
        return;
    }

    /* The calendar is a flyout with the same rule as the menu: while it is
     * open it owns the press. A click outside dismisses it and goes no further,
     * which is what makes clicking away safe. A click on the tray clock is the
     * one exception - it closes the panel it opened, because a second click
     * there means "never mind". */
    if (cal_open) {
        int cx, cy;
        cal_rect(W, H, &cx, &cy);
        if (cal_at(mx, my, W, H)) {
            if (my >= cy + AL_SHIFT + 284 && my < cy + AL_SHIFT + 314) {
                int dir = 0;
                if (mx >= cx + 8 && mx < cx + 48) dir = -1;
                else if (mx >= cx + CAL_W - 48 && mx < cx + CAL_W - 8) dir = 1;
                if (dir != 0) {
                    cal_month_off += dir;
                    int d0, m0, y0;
                    int vm = 1, vy = 2026;
                    if (rtc_today(&d0, &m0, &y0)) {
                        vm = m0 + cal_month_off; vy = y0;
                        while (vm < 1) { vm += 12; vy--; }
                        while (vm > 12) { vm -= 12; vy++; }
                    }
                    serial_write("wm: calendar month ");
                    serial_write_dec((uint64_t)vm);
                    serial_write("/");
                    serial_write_dec((uint64_t)vy);
                    serial_write("\n");
                    painted_once = 0;
                    return;
                }
            }
            int nshown = notif_count > 5 ? 5 : notif_count;
            if (mx >= cx + CAL_W - 96 && mx < cx + CAL_W - 10 &&
                my >= cy + 6 && my < cy + 32) {
                notif_clear();
                painted_once = 0;
                return;
            }
            if (my >= cy + 34 && my < cy + 270) {
                if (notif_count > 0 && my >= cy + 38 && my < cy + 38 + nshown * 44) {
                    int row = (my - (cy + 38)) / 44;
                    if (row >= 0 && row < nshown && row < notif_count) {
                        int nicon = notif_icon[row];
                        for (int i = row; i < notif_count - 1; i++) {
                            int j;
                            for (j = 0; j < 7 && notif_time[i+1][j]; j++) notif_time[i][j] = notif_time[i+1][j];
                            notif_time[i][j] = '\0';
                            for (j = 0; j < 31 && notif_title[i+1][j]; j++) notif_title[i][j] = notif_title[i+1][j];
                            notif_title[i][j] = '\0';
                            for (j = 0; j < 63 && notif_text[i+1][j]; j++) notif_text[i][j] = notif_text[i+1][j];
                            notif_text[i][j] = '\0';
                            notif_icon[i] = notif_icon[i+1];
                            notif_alarm[i] = notif_alarm[i+1];
                        }
                        notif_count--;
                        notif_alarm[notif_count] = -1;
                        notif_save();
                        serial_write("notif: centre dismissed\n");
                        painted_once = 0;
                        desktop_notif_open_target(nicon);
                    }
                }
                return;
            }
            alarm_ensure();
            int cardy = cy + 36;
            if (0) {
            /* AJOUTER button. */
            if (mx >= cx + CAL_W - 96 && mx < cx + CAL_W - 18 &&
                my >= cardy + 4 && my < cardy + 26) {
                alarm_add();
                painted_once = 0;
                return;
            }
            if (nalarms > 0 && alarm_sel >= 0 && alarm_sel < nalarms) {
                /* time field: direct keyboard entry starts here */
                if (mx >= cx + 16 && mx < cx + 100 && my >= cardy + 34 && my < cardy + 62) {
                    alarm_typelen = 0; alarm_type[0] = '\0'; alarm_name_mode = 0;
                    serial_write("clock: alarm time entry\n");
                    painted_once = 0;
                    return;
                }
                /* name field */
                if (mx >= cx + 108 && mx < cx + CAL_W - 16 && my >= cardy + 34 && my < cardy + 62) {
                    int k = 0;
                    while (k < 23 && alarms[alarm_sel].name[k]) { alarm_name_buf[k] = alarms[alarm_sel].name[k]; k++; }
                    alarm_name_buf[k] = '\0'; alarm_name_len = k;
                    alarm_name_mode = 1; alarm_typelen = 0;
                    serial_write("clock: alarm edit name\n");
                    painted_once = 0;
                    return;
                }
                if (my >= cardy + 70 && my < cardy + 94) {
                    if (mx >= cx + 16 && mx < cx + 136) {
                        alarm_toggle(alarm_sel);
                        painted_once = 0;
                        return;
                    }
                    if (mx >= cx + 144 && mx < cx + CAL_W - 16) {
                        alarm_delete(alarm_sel);
                        painted_once = 0;
                        return;
                    }
                }
                /* weekly day toggles */
                if (my >= cardy + 98 && my < cardy + 120 && mx >= cx + 16 && mx < cx + 16 + 7 * 34) {
                    int di = (mx - (cx + 16)) / 34;
                    int bx = cx + 16 + di * 34;
                    if (mx < bx + 30) {
                        alarm_toggle_day(alarm_sel, di);
                        painted_once = 0;
                        return;
                    }
                }
                /* per-alarm list: select, status toggle, delete */
                int start = 0;
                if (nalarms > AL_VIS) {
                    start = alarm_sel - AL_VIS / 2;
                    if (start < 0) start = 0;
                    if (start > nalarms - AL_VIS) start = nalarms - AL_VIS;
                }
                for (int r = 0; r < AL_VIS && start + r < nalarms; r++) {
                    int ai = start + r;
                    int ry = cardy + 126 + r * 24;
                    if (my >= ry - 1 && my < ry + 21 && mx >= cx + 16 && mx < cx + CAL_W - 16) {
                        if (mx >= cx + CAL_W - 104 && mx < cx + CAL_W - 52) {
                            alarm_toggle(ai);
                            painted_once = 0;
                            return;
                        }
                        if (mx >= cx + CAL_W - 48 && mx < cx + CAL_W - 16) {
                            alarm_sel = ai;
                            alarm_delete(ai);
                            painted_once = 0;
                            return;
                        }
                        alarm_sel = ai; alarm_typelen = 0; alarm_name_mode = 0;
                        painted_once = 0;
                        alarm_log_set(alarm_sel);
                        return;
                    }
                }
            }
            }
            /* Stopwatch controls: Start/Stop and Reset. */
            if (my >= cy + AL_SHIFT + 256 && my < cy + AL_SHIFT + 282) {
                if (mx >= cx + 16 && mx < cx + 120) {
                    chrono_toggle();
                    painted_once = 0;
                    return;
                }
                if (mx >= cx + 128 && mx < cx + 210) {
                    chrono_reset();
                    painted_once = 0;
                    return;
                }
            }
            if (mx >= cx + 14 && mx < cx + CAL_W - 14 &&
                my >= cy + AL_SHIFT + 238 && my < cy + AL_SHIFT + 258) {
                chrono_toggle();
                painted_once = 0;
            }
            return;
        }
        if (cal_clock_at(mx, my, W, H) || !cal_at(mx, my, W, H))
            cal_close_panel();
        return;
    }

    /* The start menu owns the press while it is open. A click inside is the
     * module's; outside closes the panel and goes no further, except the tray
     * clock, which asks for the other flyout. */
    if (startmenu_is_open()) {
        if (!startmenu_inside(mx, my, W, H)) {
            startmenu_close();
            anim_menu_start = 0;
            if (cal_clock_at(mx, my, W, H))
                cal_open_panel();
            return;
        }
        int action = startmenu_click(mx, my, W, H);
        if (action > SM_ACT_CONSUMED)
            perform_menu_action(action);
        return;
    }

    /* A fullscreen Photos window owns the whole screen too; clicks must not
     * reach the hidden taskbar while it is up. */
    if (fullscreen_photo_active()) {
        painted_once = 0;
        return;
    }

    /* WinCraft in fullscreen: every click is a game click. */
    if (fullscreen_wincraft_active()) {
        int fsid = focused();
        struct window *fw = &wins[fsid];
        wincraft_click(mx, my, 1, fw->x, fw->y, fw->w, fw->h);
        sel_icon = -1;
        painted_once = 0;
        return;
    }

    /* A fullscreen game owns the whole screen: clicks are game clicks. */
    if (fullscreen_game_active()) {
        int fsid = focused();
        struct window *fw = &wins[fsid];
        if (fw->kind == WIN_SOLITAIRE)
            solitaire_click(mx, my, 1, fw->x, fw->y, fw->w, fw->h);
        else if (fw->kind == WIN_TETRIS)
            tetris_click(mx, my, 1, fw->x, fw->y, fw->w, fw->h);
        sel_icon = -1;
        painted_once = 0;
        return;
    }

    /* A fullscreen program owns the whole screen: its clicks are body clicks,
     * not taskbar presses and not title-bar drags, because neither is drawn. */
    if (fullscreen_program_active()) {
        int fsid = focused();
        record_program_click(&wins[fsid], mx, my);
        sel_icon = -1;
        return;
    }

    /* Floating sticky notes sit above ordinary windows; a click inside one
     * acts on the note, a click elsewhere releases the note's keyboard. */
    if (sticky_click(mx, my, W, H)) {
        painted_once = 0;
        return;
    }
    sticky_blur();

    if (my >= H - TASKBAR_H) {
        int wbw = widgets_btn_w(W);
        if (wbw > 0 && mx >= 8 && mx < 8 + wbw) {
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            if (tray_hidden_open) tray_hidden_open = 0;
            widgets_open = !widgets_open;
            painted_once = 0;
            klog(widgets_open ? "wm: widgets opened" : "wm: widgets closed");
            serial_write(widgets_open ? "wm: widgets opened\n" : "wm: widgets closed\n");
            if (widgets_open) widgets_weather_start();
            return;
        }
        /* Notification area targets, each on its painted slot: chevron for the
         * hidden icons, network, volume, battery (when present), language,
         * clock/date and the notification bell. Show desktop was handled above. */
        int chev_x = tray_chevron_x(W), net_x = tray_network_x(W);
        int vol_x = tray_volume_x(W), lang_x = tray_lang_x(W);
        int bell_x = tray_bell_x(W), bat_x = tray_battery_x(W);
        if (mx >= chev_x && mx < chev_x + TRAY_SLOT) {
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            tray_hidden_open = !tray_hidden_open;
            painted_once = 0;
            serial_write(tray_hidden_open ? "wm: tray hidden opened\n" : "wm: tray hidden closed\n");
            klog(tray_hidden_open ? "wm: tray hidden opened" : "wm: tray hidden closed");
            return;
        }
        /* Network: system icons open quick settings, as on Windows 11. */
        if (mx >= net_x && mx < net_x + TRAY_SLOT) {
            serial_write(net_link_up() ? "wm: tray net connected\n" : "wm: tray net disconnected\n");
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            qs_open = !qs_open;
            painted_once = 0;
            if (qs_open) { klog("wm: quick settings opened"); qs_log_state(); }
            else klog("wm: quick settings closed");
            return;
        }
        /* Volume: quick settings carries the real 0..100 slider and mute button. */
        if (mx >= vol_x && mx < vol_x + TRAY_SLOT) {
            serial_write("wm: tray volume\n");
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            qs_open = !qs_open;
            painted_once = 0;
            if (qs_open) { klog("wm: quick settings opened"); qs_log_state(); }
            else klog("wm: quick settings closed");
            return;
        }
        /* Battery slot (only reachable when a battery is present). */
        if (tray_battery_present() && mx >= bat_x && mx < bat_x + TRAY_SLOT) {
            serial_write("wm: tray battery\n");
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            qs_open = !qs_open;
            painted_once = 0;
            if (qs_open) { klog("wm: quick settings opened"); qs_log_state(); }
            else klog("wm: quick settings closed");
            return;
        }
        /* Language indicator: switches the real keyboard layout AZERTY <-> QWERTY. */
        if (mx >= lang_x && mx < lang_x + TRAY_LANG_W) {
            int az = keyboard_layout() ? 0 : 1;
            keyboard_set_layout(az);
            serial_write(az ? "wm: tray lang azerty\n" : "wm: tray lang qwerty\n");
            klog(az ? "wm: tray lang azerty" : "wm: tray lang qwerty");
            painted_once = 0;
            return;
        }
        if (cal_clock_at(mx, my, W, H)) {
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) { power_open = 0; klog("wm: power menu closed"); }
            if (notif_open) notif_open = 0;
            cal_open_panel();
            return;
        }
        /* Bell icon opens notifications. */
        if (mx >= bell_x && mx < bell_x + TRAY_BELL_W) {
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) power_open = 0;
            notif_open = !notif_open;
            painted_once = 0;
            klog(notif_open ? "wm: notifications opened" : "wm: notifications closed");
            serial_write(notif_open ? "notif: opened\n" : "notif: closed\n");
            return;
        }
        int id = task_button_at(mx, my, W, H);
        if (id == -5) {
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (cal_open) cal_close_panel();
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) power_open = 0;
            if (notif_open) notif_open = 0;
            tb_overflow_rebuild(W);
            tb_overflow_open = !tb_overflow_open;
            painted_once = 0;
            serial_write(tb_overflow_open ? "wm: taskbar overflow opened\n"
                                          : "wm: taskbar overflow closed\n");
            klog(tb_overflow_open ? "wm: taskbar overflow opened" : "wm: taskbar overflow closed");
            return;
        }
        if ((id >= 0 && id < WIN_TOTAL) || id >= WIN_TOTAL) {
            /* Reorderable button: arm a drag, run the click on release when
             * the pointer did not move. */
            tb_press_pending = 1;
            tb_press_id = id;
            tb_press_start_x = mx;
            tb_dragging = 0;
            tb_drop_index = -1;
            struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];
            int nb = tb_collect_buttons(btns, TB_ORD_MAX + TB_APP_MAX);
            int want = (id >= WIN_TOTAL) ? id - WIN_TOTAL : id;
            tb_drag_index = -1;
            tb_drag_key[0] = '\0';
            for (int i = 0; i < nb; i++) {
                int match = (id >= WIN_TOTAL) ? (btns[i].kind == 0 && btns[i].app_idx == want)
                                              : (btns[i].kind == 1 && btns[i].id == want);
                if (match) {
                    tb_drag_index = i;
                    int j = 0; while (btns[i].key[j] && j < TB_KEY_MAX - 1) { tb_drag_key[j] = btns[i].key[j]; j++; }
                    tb_drag_key[j] = '\0';
                    break;
                }
            }
            tb_drop_index = tb_drag_index;
            painted_once = 0;
            return;
        }
        if (id == -3) {
            /* Task View button. */
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) { power_open = 0; klog("wm: power menu closed"); }
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            tv_open = !tv_open;
            painted_once = 0;
            klog(tv_open ? "wm: task view opened" : "wm: task view closed");
            return;
        }
        if (id == -4) {
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) { power_open = 0; klog("wm: power menu closed"); }
            if (startmenu_is_open()) { startmenu_close(); anim_menu_start = 0; }
            if (tv_open) { tv_open = 0; painted_once = 0; }
            if (search_open) search_close(); else search_open_box();
            painted_once = 0;
            klog(search_open ? "wm: search opened" : "wm: search closed");
            return;
        }
        if (id == -1) {
            /* Scanned on the way in, not cached from boot: the menu is the
             * archive as it is now, so a program added to the initrd appears
             * in the panel without anything here changing. */
            if (qs_open) { qs_open = 0; klog("wm: quick settings closed"); }
            if (power_open) { power_open = 0; klog("wm: power menu closed"); }
            startmenu_open(W, H);
            anim_menu_start = anim_clock();
            menu_paint_slide = ANIM_TRAVEL;   /* the click frame shows it moving */
            serial_write("wm: anim menu start tick ");
            serial_write_dec(anim_menu_start);
            serial_write("\n");
            return;
        }
        return;
    }

    /* Title bars, front to back: the first one under the pointer owns the
     * press, buttons included. That is the whole hit test. */
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *w = &wins[id];
        if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
            continue;
        if (w->fullscreen || w->frameless)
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
        sel_icon = -1;
        /* The thin strip at the very top of the title bar resizes the window's
         * height (or a top corner, adding the horizontal bit). It sits above
         * BTN_DY, so it never overlaps the minimise / maximise / close buttons;
         * below it the title bar still drags, and the buttons still act. */
        if (!w->max && my < w->y + RESIZE_EDGE) {
            if (edge_double_click(id, mx, my)) {
                serial_write("wm: border double-click ignored\n");
                klog("wm: border double-click ignored");
                painted_once = 0;
                return;
            }
            int m = RS_TOP;
            if (mx < w->x + RESIZE_EDGE)         m |= RS_LEFT;
            if (mx >= w->x + w->w - RESIZE_EDGE) m |= RS_RIGHT;
            resize_cancel_x = w->x; resize_cancel_y = w->y;
            resize_cancel_w = w->w; resize_cancel_h = w->h;
            resize_cancel_snap = w->snap; resize_cancel_max = w->max;
            snap_detach_for_resize(w);
            resizing = 1;
            resize_win = id;
            resize_mask = m;
            resize_changed = 0;
            serial_write("wm: resize start ");
            serial_write(resize_edge_name(m));
            serial_write("\n");
            return;
        }
        if (w->kind == WIN_TERM) {
            int tleft = w->x + 8, ttop = w->y + 3;
            int tright = w->x + w->w - 3 * BTN_W - 84;
            if (tright < tleft) tright = tleft;
            int hit = shell_term_tab_hit(mx, my, tleft, ttop, tright);
            if (hit >= 0) { shell_term_tab_select(hit); painted_once = 0; return; }
            if (hit == -2) { shell_term_new_tab(0); painted_once = 0; return; }
            if (hit == -3) { shell_term_close_active(); painted_once = 0; return; }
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
            serial_write("wm: min start tick ");
            serial_write_dec(w->anim_min);
            serial_write("\n");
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
        if (dbl_id == id && click_tick - dbl_tick <= DBL_CLICK_TICKS) {
            int was_max = w->max;
            int was_snap = dbl_snapped;
            dbl_id = -1;
            dbl_snapped = 0;
            drag_armed = 0;
            drag_win = -1;
            if (was_max) {
                set_maximised(w, 0, W, H);
            } else if (was_snap) {
                w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh;
                w->snap = SNAP_NONE;
                drag_restore = 0;
                klog("wm: window restored");
            } else {
                set_maximised(w, 1, W, H);
            }
            serial_write("wm: title double-click ");
            serial_write((was_max || was_snap) ? "restored" : "maximised");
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
            desktop_persist_windows();
            return;
        }
        dbl_id = id;
        dbl_tick = click_tick;
        dbl_x = mx;
        dbl_y = my;
        dbl_snapped = (w->snap != SNAP_NONE) ? 1 : 0;
        drag_cancel_win = id;
        drag_cancel_x = w->x; drag_cancel_y = w->y;
        drag_cancel_w = w->w; drag_cancel_h = w->h;
        drag_cancel_snap = w->snap; drag_cancel_max = w->max;
        if (w->max) {
            /* A maximised title restores only when the drag actually moves,
             * not on the press: wait for the second press of a double-click
             * to see the same title bar and restore through set_maximised(). */
            drag_was_max = 1;
            drag_restore = 0;
            drag_grab_x = mx - w->x;
            drag_grab_y = my - w->y;
            drag_grab_w = w->w > 0 ? w->w : 1;
        } else {
            drag_was_max = 0;
            /* Remember whether this drag started from a snapped tile, so the
             * release can restore the original rect when it lands in open
             * space. A floating window keeps its size. */
            drag_restore = (w->snap != SNAP_NONE);
            /* Remember where to restore if this drag ends in a snap — but keep
             * the existing rect when the window is already snapped, so grabbing
             * a tiled title detaches it and a later snap still restores to where
             * the window really came from. */
            if (!w->snap) {
                w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
            }
            w->snap = SNAP_NONE;
        }
        /* Arm the drag but do not start it yet: a title-bar click that never
         * moves must not drag (and must not move the window), so the second
         * press of a double-click still lands on the title bar. The drag starts
         * only once the cursor actually moves while the button is held. */
        drag_armed = 1;
        drag_arm_x = mx;
        drag_arm_y = my;
        drag_win = id;
        if (!w->max) {
            grab_dx = mx - w->x;
            grab_dy = my - w->y;
        }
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
        if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
            continue;
        if (mx < w->x || mx >= w->x + w->w ||
            my < w->y || my >= w->y + w->h)
            continue;
        int was_active = (id == focused());
        raise_window(id);
        sel_icon = -1;
        if (!was_active) {
            /* A click on an inactive window activates it without reaching
             * the application content behind the chrome. */
            serial_write("wm: window activated by click '");
            serial_write(w->title ? w->title : "");
            serial_write("'\n");
            klog("wm: window activated by click %s", w->title ? w->title : "");
            painted_once = 0;
            return;
        }
        int edge = w->max ? RS_NONE : resize_edge_at(w, mx, my);
        if (edge) {
            if (edge_double_click(id, mx, my)) {
                serial_write("wm: border double-click ignored\n");
                klog("wm: border double-click ignored");
                painted_once = 0;
                return;
            }
            resize_cancel_x = w->x; resize_cancel_y = w->y;
            resize_cancel_w = w->w; resize_cancel_h = w->h;
            resize_cancel_snap = w->snap; resize_cancel_max = w->max;
            snap_detach_for_resize(w);
            resizing = 1;
            resize_win = id;
            resize_mask = edge;
            resize_changed = 0;
            serial_write("wm: resize start ");
            serial_write(resize_edge_name(edge));
            serial_write("\n");
            return;
        }
        if (w->kind == WIN_PROGRAM)
            record_program_click(w, mx, my);
        else if (w->kind == WIN_TERM) {
            if (!shell_term_split_click(mx, my, w->x + 14, w->y + TITLE_H + 12,
                                        w->w - 28))
                shell_sel_begin(mx, my, w->x + 14, w->y + TITLE_H + 12);
            else
                painted_once = 0;
        }
        /* A click inside the body belongs to the app before it belongs to the
         * window manager: a tab, a row, a wallpaper tile. Only when the app
         * says it did not want the press does the plain raise above stand. */
        if (w->kind == WIN_EXPLORER) {
            explorer_click_inst(w->ex_inst, w->x + 1, w->y + TITLE_H, w->w - 2,
                                w->h - TITLE_H - 1, mx, my);
            if (explorer_take_close(w->ex_inst)) close_window(id);
        }
        else if (w->kind == WIN_DEVMGR)
            devmgr_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                         w->h - TITLE_H - 1);
        else if (w->kind == WIN_SETTINGS)
            settings_click(w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1, mx, my);
        else if (w->kind == WIN_CALC)
            calcwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_TRASH)
            trashwin_click(mx, my, w->x, w->y, w->w, w->h);
        else if (w->kind == WIN_NOTE) {
            notewin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
            if (!notewin_active()) close_window(id);
        }
        else if (w->kind == WIN_STORE) {
            storewin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
            if (storewin_take_close()) close_window(id);
        }
        else if (w->kind == WIN_TASKMGR)
            taskmgr_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_EVENTLOG)
            eventlog_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_MEDIA)
            mediawin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
        else if (w->kind == WIN_PHOTOS) {
            int pfy = w->fullscreen ? 0 : TITLE_H;
            photowin_click(mx, my, w->x + 1, w->y + pfy, w->w - 2,
                           w->h - pfy - 1);
        }
        else if (w->kind == WIN_RECORDER)
            recorder_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
        else if (w->kind == WIN_PDF)
            pdfwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                         w->h - TITLE_H - 1);
        else if (w->kind == WIN_WORDPAD) {
            wordpad_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
            if (!wordpad_active()) close_window(id);
        }
        else if (w->kind == WIN_WEATHER)
            weatherwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                             w->h - TITLE_H - 1);
        else if (w->kind == WIN_CONTROL)
            controlwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                             w->h - TITLE_H - 1);
        else if (w->kind == WIN_REGEDIT)
            regedit_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_SNIP)
            snipwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_CALENDAR)
            calendarwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                              w->h - TITLE_H - 1);
        else if (w->kind == WIN_CLOCK)
            clockwin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
        else if (w->kind == WIN_VIDEO)
            videowin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
        else if (w->kind == WIN_CAMERA)
            camerawin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                            w->h - TITLE_H - 1);
        else if (w->kind == WIN_CONTACTS)
            contactswin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                              w->h - TITLE_H - 1);
        else if (w->kind == WIN_PHONE)
            phonewin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
        else if (w->kind == WIN_TODO)
            todowin_click(mx, my, w->x + 1, w->y + TITLE_H, w->w - 2,
                          w->h - TITLE_H - 1);
        else if (w->kind == WIN_WINCRAFT) {
            wincraft_click(mx, my, 1, w->x + 1, w->y + TITLE_H, w->w - 2,
                           w->h - TITLE_H - 1);
            painted_once = 0;
        }
        else if (w->kind == WIN_SOLITAIRE) {
            solitaire_click(mx, my, 1,
                            w->x + (w->fullscreen ? 0 : 1),
                            w->y + (w->fullscreen ? 0 : TITLE_H),
                            w->w - (w->fullscreen ? 0 : 2),
                            w->h - (w->fullscreen ? 0 : TITLE_H + 1));
            painted_once = 0;
        }
        else if (w->kind == WIN_TETRIS) {
            tetris_click(mx, my, 1,
                         w->x + (w->fullscreen ? 0 : 1),
                         w->y + (w->fullscreen ? 0 : TITLE_H),
                         w->w - (w->fullscreen ? 0 : 2),
                         w->h - (w->fullscreen ? 0 : TITLE_H + 1));
            painted_once = 0;
        }
        return;
    }

    /* Desktop files from /Bureau. */
    for (int i = 0; i < desktop_file_count; i++) {
        int fx = desktop_files[i].x;
        int fy = desktop_files[i].y;
        if (mx < fx || mx >= fx + ICON_W || my < fy || my >= fy + ICON_H)
            continue;
        if (keyboard_shift_down()) {
            desk_select_range(1, i);
            return;
        }
        if (keyboard_ctrl_down()) {
            desktop_file_sel[i] = !desktop_file_sel[i];
            if (desktop_file_sel[i]) {
                sel_desktop_file = i;
                sel_icon = -1;
                desk_anchor_kind = 1; desk_anchor_idx = i;
                desktop_file_drag_armed = 1;
                desktop_file_drag_idx = i;
                desktop_file_drag_arm_x = mx;
                desktop_file_drag_arm_y = my;
                desktop_file_drag_off_x = mx - desktop_files[i].x;
                desktop_file_drag_off_y = my - desktop_files[i].y;
            } else {
                int found = -1;
                for (int k = 0; k < desktop_file_count; k++)
                    if (desktop_file_sel[k]) { found = k; break; }
                sel_desktop_file = found;
                if (found < 0) { desk_anchor_kind = -1; desk_anchor_idx = -1; }
            }
            serial_write("wm: desktop file select ");
            serial_write(desktop_files[i].name);
            serial_write(desktop_file_sel[i] ? " added\n" : " removed\n");
            painted_once = 0;
            return;
        }
        /* single click: select */
        uint64_t now = timer_ticks();
        static uint64_t last_file_click;
        static int last_file_idx = -1;
        if (last_file_idx == i && (now - last_file_click) < 80) {
            /* double click: open */
            char path[128]; int pi = 0;
            const char *root = "/Bureau/";
            for (int q = 0; root[q]; q++) path[pi++] = root[q];
            for (int q = 0; desktop_files[i].name[q] && pi < 120; q++) path[pi++] = desktop_files[i].name[q];
            path[pi] = '\0';
            if (desktop_files[i].is_dir) {
                /* Un dossier du bureau s'ouvre dans l'Explorateur, comme sur
                 * Windows 11. Le log nomme le dossier ouvert pour le test. */
                wins[WIN_EXPLORER].open = 1;
                wins[WIN_EXPLORER].min = 0;
                explorer_open_at(path);
                raise_window(WIN_EXPLORER);
                serial_write("wm: desktop folder opened ");
                serial_write(desktop_files[i].name);
                serial_write("\n");
            } else {
                desktop_open_file(path);
            }
            desk_clear_sel();
            desk_anchor_kind = -1; desk_anchor_idx = -1;
            last_file_idx = -1;
            painted_once = 0;
            return;
        }
        int keep_multi = desktop_file_sel[i] && desk_selected_count() > 1;
        if (!keep_multi) {
            desk_clear_sel();
            desktop_file_sel[i] = 1;
        }
        sel_icon = -1;
        sel_desktop_file = i;
        desk_anchor_kind = 1; desk_anchor_idx = i;
        last_file_idx = i;
        last_file_click = now;
        /* arm drag */
        desktop_file_drag_armed = 1;
        desktop_file_drag_idx = i;
        desktop_file_drag_arm_x = mx;
        desktop_file_drag_arm_y = my;
        desktop_file_drag_off_x = mx - desktop_files[i].x;
        desktop_file_drag_off_y = my - desktop_files[i].y;
        serial_write("wm: desktop file select ");
        serial_write(desktop_files[i].name);
        serial_write("\n");
        painted_once = 0;
        return;
    }

    /* Desktop icons: select on single click, launch on double click, drag to move. */
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
        if (icon_removed[i])
            continue;
        if (mx < icons[i].x || mx >= icons[i].x + ICON_W ||
            my < icons[i].y || my >= icons[i].y + ICON_H)
            continue;
        uint64_t now = timer_ticks();
        if (!keyboard_shift_down() && !keyboard_ctrl_down() &&
            sel_icon == i && (now - last_icon_click) < 80) {
            /* double-click: launch */
            if (shell_icon_is_installer(i)) {
                open_installer_from_icon(i);
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                return;
            }
            if (icons[i].win == WIN_STATUS) {
                /* Ce PC: open Explorer at the root. */
                explorer_open_at("");
                wins[WIN_EXPLORER].open = 1;
                wins[WIN_EXPLORER].min = 0;
                wins[WIN_EXPLORER].anim_min = 0;
                wins[WIN_EXPLORER].anim_open = anim_clock();
                wins[WIN_EXPLORER].paint_slide = ANIM_TRAVEL;
                raise_window(WIN_EXPLORER);
                klog("wm: Ce PC opened in explorer\n");
                serial_write("wm: explorer opened\n");
                klog("wm: Ordinateur opened from icon");
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            struct window *w = &wins[icons[i].win];
            if (w->kind == WIN_EXPLORER) explorer_open_at("docs");
            if (w->kind == WIN_CAMERA) camerawin_open();
            if (w->kind == WIN_CONTACTS) contactswin_open();
            if (w->kind == WIN_PHONE) phonewin_open();
            if (w->kind == WIN_TODO) todowin_open();
            if (w->kind == WIN_CALC) {
                open_fixed(WIN_CALC);
                calcwin_open();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_PAINT) {
                open_fixed(WIN_PAINT);
                paint_open();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_TETRIS) {
                desktop_open_tetris();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_SOLITAIRE) {
                desktop_open_solitaire();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_DOOM) {
                desktop_open_doom();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_WINCRAFT) {
                desktop_open_wincraft();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_SNIP) {
                open_fixed(WIN_SNIP);
                snipwin_open();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (w->kind == WIN_TRASH) {
                trashwin_open_window();
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                serial_write("trashwin: opened from icon\n");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            if (desktop_open_icon_app(i)) {
                klog("wm: %s opened from icon", icons[i].label);
                klog("wm: window opened from icon");
                sel_icon = -1;
                icon_drag_armed = 0;
                icon_drag_idx = -1;
                painted_once = 0;
                return;
            }
            w->open = 1;
            w->min = 0;
            if (w->kind == WIN_EXPLORER || w->kind == WIN_SETTINGS)
                serial_write(w->kind == WIN_EXPLORER ? "wm: explorer opened\n"
                                                    : "wm: settings opened\n");
            if (w->kind == WIN_EXPLORER) desktop_notify(tr("app_explorer"), tr("window_opened"), WIN_EXPLORER);
            if (w->kind == WIN_SETTINGS) desktop_notify(tr("app_settings_notif"), tr("window_opened"), WIN_SETTINGS);
            w->anim_min = 0;
            w->anim_open = anim_clock();
            w->paint_slide = ANIM_TRAVEL;
            raise_window(icons[i].win);
            klog("wm: %s opened from icon", icons[i].label);
            klog("wm: window opened from icon");
            sel_icon = -1;
            icon_drag_armed = 0;
            icon_drag_idx = -1;
            painted_once = 0;
            return;
        }
        if (keyboard_shift_down()) {
            desk_select_range(0, i);
            last_icon_click = 0;
            return;
        }
        if (keyboard_ctrl_down()) {
            icon_sel_multi[i] = !icon_sel_multi[i];
            if (icon_sel_multi[i]) {
                sel_icon = i;
                sel_desktop_file = -1;
                desk_anchor_kind = 0; desk_anchor_idx = i;
                icon_drag_armed = 1;
                icon_drag_idx = i;
                icon_drag_arm_x = mx;
                icon_drag_arm_y = my;
                icon_drag_off_x = mx - icons[i].x;
                icon_drag_off_y = my - icons[i].y;
            } else {
                int found = -1;
                for (int k = 0; k < SHELL_ICON_N; k++)
                    if (icon_sel_multi[k] && !icon_removed[k]) { found = k; break; }
                sel_icon = found;
                if (found < 0) { desk_anchor_kind = -1; desk_anchor_idx = -1; }
            }
            serial_write("wm: desktop icon select ");
            serial_write(icons[i].label);
            serial_write(icon_sel_multi[i] ? " added\n" : " removed\n");
            painted_once = 0;
            return;
        }
        int keep_multi = icon_sel_multi[i] && desk_selected_count() > 1;
        if (!keep_multi) {
            desk_clear_sel();
            icon_sel_multi[i] = 1;
        }
        sel_icon = i;
        sel_desktop_file = -1;
        desk_anchor_kind = 0; desk_anchor_idx = i;
        last_icon_click = now;
        /* Arm a drag. */
        icon_drag_armed = 1;
        icon_drag_idx = i;
        icon_drag_arm_x = mx;
        icon_drag_arm_y = my;
        icon_drag_off_x = mx - icons[i].x;
        icon_drag_off_y = my - icons[i].y;
        painted_once = 0;
        return;
    }
    /* click on empty desktop: start rubber band or deselect */
    if (my < H - TASKBAR_H) {
        if (!keyboard_ctrl_down()) {
            desk_clear_sel();
            desk_anchor_kind = -1; desk_anchor_idx = -1;
            rubber_armed = 1;
            rubber_active = 0;
            rubber_x0 = rubber_x1 = mx;
            rubber_y0 = rubber_y1 = my;
        }
        icon_drag_armed = 0;
        icon_drag_idx = -1;
    }
    painted_once = 0;
}

/* --- frame ------------------------------------------------------------- */

static void layout(void)
{
    if (!laid_out) desktop_load_layout();
    int W = gfx_width();
    int H = gfx_height();

    /* Clear of the icon column: windows overlapping icons looks like a
     * bug, windows overlapping each other looks like a desktop. */
    for (int i = 0; i < WIN_TOTAL; i++) wins[i].log_id = i;
    wins[WIN_STATUS].x = 116;  wins[WIN_STATUS].y = 88;
    wins[WIN_STATUS].w = 400;  wins[WIN_STATUS].h = 340;
    wins[WIN_STATUS].title = "À propos de WindClone";
    wins[WIN_STATUS].task  = "WindClone";
    wins[WIN_STATUS].kind  = WIN_STATUS;
    wins[WIN_STATUS].open  = 1;

    wins[WIN_TERM].w = 600;  wins[WIN_TERM].h = 380;
    if (wins[WIN_TERM].w > W - 40) wins[WIN_TERM].w = W - 40;
    wins[WIN_TERM].x = W - wins[WIN_TERM].w - 48;
    wins[WIN_TERM].y = H - TASKBAR_H - wins[WIN_TERM].h - 60;
    wins[WIN_TERM].title = term_title_buf;
    wins[WIN_TERM].task  = term_title_buf;
    wins[WIN_TERM].kind  = WIN_TERM;
    wins[WIN_TERM].open  = 1;

    /* Closed by default: it exists to prove a desktop icon can open a
     * window, which is how a window comes back after being closed. */
    wins[WIN_TRASH].w = 640;  wins[WIN_TRASH].h = 450;
    wins[WIN_TRASH].x = (W - wins[WIN_TRASH].w) / 2;
    wins[WIN_TRASH].y = H - TASKBAR_H - wins[WIN_TRASH].h - 90;
    wins[WIN_TRASH].title = tr("recycle_bin");
    wins[WIN_TRASH].task  = tr("recycle_bin");
    wins[WIN_TRASH].kind  = WIN_TRASH;
    wins[WIN_TRASH].open  = 0;

    /* The two shell apps. Both start closed: the desktop icon and the taskbar
     * are how a user opens them, exactly as on the system this one follows. */
    wins[WIN_EXPLORER].w = 760;  wins[WIN_EXPLORER].h = 480;
    wins[WIN_EXPLORER].x = 100;  wins[WIN_EXPLORER].y = 64;
    wins[WIN_EXPLORER].title = "Explorateur de fichiers";
    wins[WIN_EXPLORER].task  = "Explorateur de fichiers";
    wins[WIN_EXPLORER].kind  = WIN_EXPLORER;
    wins[WIN_EXPLORER].open  = 0;

    wins[WIN_SETTINGS].w = 820;  wins[WIN_SETTINGS].h = 660;
    wins[WIN_SETTINGS].x = 90;   wins[WIN_SETTINGS].y = 56;
    wins[WIN_SETTINGS].title = tr("parametres");
    wins[WIN_SETTINGS].task  = tr("parametres");
    wins[WIN_SETTINGS].kind  = WIN_SETTINGS;
    wins[WIN_SETTINGS].open  = 0;

    wins[WIN_CALC].w = 360;  wins[WIN_CALC].h = 520;
    wins[WIN_CALC].x = 200;  wins[WIN_CALC].y = 80;
    wins[WIN_CALC].title = "Calculatrice";
    wins[WIN_CALC].task  = "Calculatrice";
    wins[WIN_CALC].kind  = WIN_CALC;
    wins[WIN_CALC].open  = 0;

    wins[WIN_NOTE].w = 700;  wins[WIN_NOTE].h = 500;
    wins[WIN_NOTE].x = 120;  wins[WIN_NOTE].y = 60;
    wins[WIN_NOTE].title = "Bloc-notes";
    wins[WIN_NOTE].task  = "Bloc-notes";
    wins[WIN_NOTE].kind  = WIN_NOTE;
    wins[WIN_NOTE].open  = 0;

    wins[WIN_PAINT].w = 640;  wins[WIN_PAINT].h = 500;
    wins[WIN_PAINT].x = 150;  wins[WIN_PAINT].y = 70;
    wins[WIN_PAINT].title = "Paint";
    wins[WIN_PAINT].task  = "Paint";
    wins[WIN_PAINT].kind  = WIN_PAINT;
    wins[WIN_PAINT].open  = 0;

    wins[WIN_TASKMGR].w = 720;  wins[WIN_TASKMGR].h = 500;
    wins[WIN_TASKMGR].x = 120;  wins[WIN_TASKMGR].y = 60;
    wins[WIN_TASKMGR].title = tr("gestionnaire_des_taches");
    wins[WIN_TASKMGR].task  = tr("gestionnaire_des_taches");
    wins[WIN_TASKMGR].kind  = WIN_TASKMGR;
    wins[WIN_TASKMGR].open  = 0;

    wins[WIN_EVENTLOG].w = 500;  wins[WIN_EVENTLOG].h = 360;
    wins[WIN_EVENTLOG].x = 200;  wins[WIN_EVENTLOG].y = 120;
    wins[WIN_EVENTLOG].title = "Observateur d'evenements";
    wins[WIN_EVENTLOG].task  = "Observateur d'evenements";
    wins[WIN_EVENTLOG].kind  = WIN_EVENTLOG;
    wins[WIN_EVENTLOG].open  = 0;

    wins[WIN_MEDIA].w = 620;  wins[WIN_MEDIA].h = 460;
    wins[WIN_MEDIA].x = 160;  wins[WIN_MEDIA].y = 80;
    wins[WIN_MEDIA].title = tr("media_title");
    wins[WIN_MEDIA].task  = tr("media_title");
    wins[WIN_MEDIA].kind  = WIN_MEDIA;
    wins[WIN_MEDIA].open  = 0;

    wins[WIN_PHOTOS].w = 760;  wins[WIN_PHOTOS].h = 560;
    wins[WIN_PHOTOS].x = 110;  wins[WIN_PHOTOS].y = 60;
    wins[WIN_PHOTOS].title = tr("photos_title");
    wins[WIN_PHOTOS].task  = tr("photos_title");
    wins[WIN_PHOTOS].kind  = WIN_PHOTOS;
    wins[WIN_PHOTOS].open  = 0;
    wins[WIN_PDF].w = 700;  wins[WIN_PDF].h = 520;
    wins[WIN_PDF].x = 130;  wins[WIN_PDF].y = 70;
    wins[WIN_PDF].title = "Visionneuse PDF";
    wins[WIN_PDF].task  = "Visionneuse PDF";
    wins[WIN_PDF].kind  = WIN_PDF;
    wins[WIN_PDF].open  = 0;

    wins[WIN_RECORDER].w = 640;  wins[WIN_RECORDER].h = 440;
    wins[WIN_RECORDER].x = 150;  wins[WIN_RECORDER].y = 90;
    wins[WIN_RECORDER].title = tr("recorder_title");
    wins[WIN_RECORDER].task  = tr("recorder_title");
    wins[WIN_RECORDER].kind  = WIN_RECORDER;
    wins[WIN_RECORDER].open  = 0;

    wins[WIN_WORDPAD].w = 760;  wins[WIN_WORDPAD].h = 560;
    wins[WIN_WORDPAD].x = 100;  wins[WIN_WORDPAD].y = 55;
    wins[WIN_WORDPAD].title = tr("wordpad_title");
    wins[WIN_WORDPAD].task  = tr("wordpad_title");
    wins[WIN_WORDPAD].kind  = WIN_WORDPAD;
    wins[WIN_WORDPAD].open  = 0;

    wins[WIN_WEATHER].w = 720;  wins[WIN_WEATHER].h = 520;
    wins[WIN_WEATHER].x = 130;  wins[WIN_WEATHER].y = 70;
    wins[WIN_WEATHER].title = tr("weather_title");
    wins[WIN_WEATHER].task  = tr("weather_title");
    wins[WIN_WEATHER].kind  = WIN_WEATHER;
    wins[WIN_WEATHER].open  = 0;

    wins[WIN_CONTROL].w = 780;  wins[WIN_CONTROL].h = 520;
    wins[WIN_CONTROL].x = 110;  wins[WIN_CONTROL].y = 70;
    wins[WIN_CONTROL].title = "Panneau de configuration";
    wins[WIN_CONTROL].task  = "Panneau de configuration";
    wins[WIN_CONTROL].kind  = WIN_CONTROL;
    wins[WIN_CONTROL].open  = 0;

    wins[WIN_REGEDIT].w = 780;  wins[WIN_REGEDIT].h = 520;
    wins[WIN_REGEDIT].x = 120;  wins[WIN_REGEDIT].y = 80;
    wins[WIN_REGEDIT].title = "Editeur de registre";
    wins[WIN_REGEDIT].task  = "Editeur de registre";
        wins[WIN_REGEDIT].kind = WIN_REGEDIT;
    wins[WIN_REGEDIT].open = 0;

    wins[WIN_SNIP].w = 560;  wins[WIN_SNIP].h = 400;
    wins[WIN_SNIP].x = 180;  wins[WIN_SNIP].y = 100;
    wins[WIN_SNIP].title = "Outil Capture d'écran";
    wins[WIN_SNIP].task  = "Capture d'écran";
    wins[WIN_SNIP].kind  = WIN_SNIP;
    wins[WIN_SNIP].open  = 0;

    wins[WIN_CALENDAR].w = 620; wins[WIN_CALENDAR].h = 520;
    wins[WIN_CALENDAR].x = 170; wins[WIN_CALENDAR].y = 90;
    wins[WIN_CALENDAR].title = "Calendrier";
    wins[WIN_CALENDAR].task  = "Calendrier";
    wins[WIN_CALENDAR].kind  = WIN_CALENDAR;
    wins[WIN_CALENDAR].open  = 0;

    wins[WIN_CLOCK].w = 620; wins[WIN_CLOCK].h = 500;
    wins[WIN_CLOCK].x = 180; wins[WIN_CLOCK].y = 100;
    wins[WIN_CLOCK].title = "Horloge";
    wins[WIN_CLOCK].task  = "Horloge";
    wins[WIN_CLOCK].kind  = WIN_CLOCK;
    wins[WIN_CLOCK].open  = 0;

    wins[WIN_VIDEO].w = 620; wins[WIN_VIDEO].h = 420;
    wins[WIN_VIDEO].x = 190; wins[WIN_VIDEO].y = 120;
    wins[WIN_VIDEO].title = "Lecteur vidéo";
    wins[WIN_VIDEO].task  = "Lecteur vidéo";
    wins[WIN_VIDEO].kind  = WIN_VIDEO;
    wins[WIN_VIDEO].open  = 0;

    wins[WIN_CAMERA].w = 780; wins[WIN_CAMERA].h = 560;
    wins[WIN_CAMERA].x = 120; wins[WIN_CAMERA].y = 70;
    wins[WIN_CAMERA].title = "Caméra";
    wins[WIN_CAMERA].task  = "Caméra";
    wins[WIN_CAMERA].kind  = WIN_CAMERA;
    wins[WIN_CAMERA].open  = 0;

    wins[WIN_CONTACTS].w = 760; wins[WIN_CONTACTS].h = 520;
    wins[WIN_CONTACTS].x = 130; wins[WIN_CONTACTS].y = 90;
    wins[WIN_CONTACTS].title = "Contacts";
    wins[WIN_CONTACTS].task  = "Contacts";
    wins[WIN_CONTACTS].kind  = WIN_CONTACTS;
    wins[WIN_CONTACTS].open  = 0;

    wins[WIN_PHONE].w = 760; wins[WIN_PHONE].h = 540;
    wins[WIN_PHONE].x = 140; wins[WIN_PHONE].y = 80;
    wins[WIN_PHONE].title = "Téléphone";
    wins[WIN_PHONE].task  = "Téléphone";
    wins[WIN_PHONE].kind  = WIN_PHONE;
    wins[WIN_PHONE].open  = 0;

    wins[WIN_TODO].w = 760; wins[WIN_TODO].h = 520;
    wins[WIN_TODO].x = 130; wins[WIN_TODO].y = 85;
    wins[WIN_TODO].title = "To Do";
    wins[WIN_TODO].task  = "To Do";
    wins[WIN_TODO].kind  = WIN_TODO;
    wins[WIN_TODO].open  = 0;

    wins[WIN_WINCRAFT].w = 820; wins[WIN_WINCRAFT].h = 620;
    wins[WIN_WINCRAFT].x = 100; wins[WIN_WINCRAFT].y = 34;
    wins[WIN_WINCRAFT].title = "WinCraft";
    wins[WIN_WINCRAFT].task  = "WinCraft";
    wins[WIN_WINCRAFT].kind  = WIN_WINCRAFT;
    wins[WIN_WINCRAFT].open  = 0;

    wins[WIN_DOOM].w = 660; wins[WIN_DOOM].h = 446;
    wins[WIN_DOOM].x = 182; wins[WIN_DOOM].y = 110;
    wins[WIN_DOOM].title = "DOOM";
    wins[WIN_DOOM].task  = "DOOM";
    wins[WIN_DOOM].kind  = WIN_DOOM;
    wins[WIN_DOOM].open  = 0;

    wins[WIN_TETRIS].w = 400; wins[WIN_TETRIS].h = 600;
    wins[WIN_TETRIS].x = 312; wins[WIN_TETRIS].y = 80;
    wins[WIN_TETRIS].title = "Tetris";
    wins[WIN_TETRIS].task  = "Tetris";
    wins[WIN_TETRIS].kind  = WIN_TETRIS;
    wins[WIN_TETRIS].open  = 0;

    wins[WIN_SOLITAIRE].w = 640; wins[WIN_SOLITAIRE].h = 640;
    wins[WIN_SOLITAIRE].x = 190; wins[WIN_SOLITAIRE].y = 60;
    wins[WIN_SOLITAIRE].title = "Solitaire";
    wins[WIN_SOLITAIRE].task  = "Solitaire";
    wins[WIN_SOLITAIRE].kind  = WIN_SOLITAIRE;
    wins[WIN_SOLITAIRE].open  = 0;

    wins[WIN_STORE].w = 760; wins[WIN_STORE].h = 540;
    wins[WIN_STORE].x = 120; wins[WIN_STORE].y = 60;
    wins[WIN_STORE].title = "Store";
    wins[WIN_STORE].task  = "Store";
    wins[WIN_STORE].kind  = WIN_STORE;
    wins[WIN_STORE].open  = 0;

    wins[WIN_DEVMGR].w = 780;  wins[WIN_DEVMGR].h = 520;
    wins[WIN_DEVMGR].x = 120;  wins[WIN_DEVMGR].y = 75;
    wins[WIN_DEVMGR].title = "Gestionnaire de peripheriques";
    wins[WIN_DEVMGR].task  = "Gestionnaire de peripheriques";
    wins[WIN_DEVMGR].kind  = WIN_DEVMGR;
    wins[WIN_DEVMGR].open  = 0;

    wins[WIN_EXPLORER2].w = 760;  wins[WIN_EXPLORER2].h = 480;
    wins[WIN_EXPLORER2].x = 220;  wins[WIN_EXPLORER2].y = 120;
    wins[WIN_EXPLORER2].title = "Explorateur de fichiers (2)";
    wins[WIN_EXPLORER2].task  = "Explorateur de fichiers";
    wins[WIN_EXPLORER2].kind  = WIN_EXPLORER;
    wins[WIN_EXPLORER2].open  = 0;
    wins[WIN_EXPLORER2].ex_inst = 1;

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
        wins[i].sd_hidden = 0;
        wins[i].anim_min = 0;
        wins[i].paint_close = 0;
        wins[i].desktop = 0;
    }
    desktop_load_windows(W, H);

    /* Paint the wallpaper once into its own surface, now that the screen size
     * is known. Every frame from here blits a rectangle out of that cache
     * instead of redrawing a few million blended pixels, which is the only
     * reason a desktop this decorated is also a desktop cheap enough to repaint
     * on every mouse packet. layout() runs a single time, so this costs the boot
     * one pass and the running system nothing extra per frame. */
    desktop_recent_add(WIN_NOTE, "notes.txt");
    desktop_recent_add(WIN_EXPLORER, "Documents");
    desktop_recent_add(WIN_EXPLORER, "Telechargements");

    wall_paint(W, H);
    perf_mark("wallpaper");

    laid_out = 1;
}

/* A program window's body is a 62-column scrollback (see SHELL_COLS), so it
 * needs that much width plus margins; short enough to leave room to cascade. */
#define PROG_W 540
#define PROG_H 360

/* Open a window for a program the shell just launched: claim an unused entry in
 * the pool, cascade it so several are tellable apart, bind it to the shell's
 * text slot and the program's pid, and raise it. From here the compositor does
 * the rest — this window is drawn, dragged, minimised, maximised and closed
 * exactly like a fixed one, because it lives in the same arrays. It also
 * *outlives* the process: shell_program_pump() finalises it (exit code, the
 * "finished" line) when the program stops, and only its close button removes it. */
int desktop_close_program_window(int pid)
{
    if (pid <= 0)
        return -1;
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
        struct window *w = &wins[i];
        if (w->open && w->kind == WIN_PROGRAM && w->pid == pid) {
            close_window(i);
            painted_once = 0;
            return 0;
        }
    }
    return -1;
}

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

    w->frameless = 0;
    w->w = PROG_W;  w->h = PROG_H;
    /* The browser and the video player get a larger canvas: their images are
     * scaled into the window body, so a roomier window is a bigger picture. */
    {
        const char *nm = shell_program_name(slot);
        if (nm != NULL && strcmp(nm, "vidplay") == 0) {
            w->w = 560; w->h = 360;
        } else if (nm != NULL && strcmp(nm, "browser") == 0) {
            w->w = 612; w->h = 368; w->frameless = 1;
        } else if (nm != NULL && strcmp(nm, "Snake") == 0) {
            /* real Win32 GDI game with a 520x616 client raster */
            w->w = 548; w->h = 660;
        }
    }
    if (w->w > W - 40) w->w = W - 40;
    if (w->h > H - TASKBAR_H - 20) w->h = H - TASKBAR_H - 20;
    if (w->frameless) {
        w->x = 150 + n * 24 + 14;
        w->y = 56 + n * 22 + 50;
    } else {
        w->x = 150 + n * 24;
        w->y = 56 + n * 22;
    }
    clamp_to_desktop(w, W, H);
    w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
    w->title = shell_program_name(slot);
    w->task  = shell_program_name(slot);
    if (strcmp(w->title, "browser") == 0)
        desktop_notify(tr("app_browser"), tr("window_opened"), WIN_PROGRAM);
    w->kind  = WIN_PROGRAM;
    w->slot  = slot;
    w->pid   = pid;
    w->desktop = current_desktop;
    w->open  = 1;
    w->min   = 0;
    w->max   = 0;
    w->fullscreen = 0;
    w->fs_prev_max = 0;
    w->snap  = SNAP_NONE;
    w->anim_open = anim_clock();
    w->paint_slide = ANIM_TRAVEL;   /* the first frame already shows motion */
    w->opened_tick = timer_ticks();
    raise_window(id);

    serial_write("wm: anim open ");
    serial_write_dec((uint64_t)pid);
    serial_write(" start tick ");
    serial_write_dec(w->anim_open);
    serial_write("\n");
}

/* --- first-boot sign-in (v0.1.77) --------------------------------------
 * Windows asks who you are before it shows a desktop. This screen does the two
 * things a first boot has to: choose AZERTY or QWERTY, and take an optional
 * password. The choice is real - keyboard_set_layout() changes what every key
 * produces from here on - and Win+L brings the same screen back, where the
 * password is checked. The account lives in RAM until a writable disk is
 * attached; the screen says so rather than pretending otherwise. */

#define LOGIN_W 640
#define LOGIN_H 460

static int login_locked;
static int login_azerty = 1;
static int login_err;
static int login_layout_set;
static int login_logged;
static int lock_wall_cycle;
static int lock_screen_logged;
static char login_pw[64];
static int login_pw_len;
static uint8_t login_hash[32];
static int login_has_pw;
static uint8_t login_salt[16];
static int login_has_salt;
static int login_fail_count;
static uint64_t login_lockout_until;

/* Multi-account registry (names + avatars). Password data stays in the
 * globals below for the selected account. */
#define MAX_ACCOUNTS 8
static char login_account_names[MAX_ACCOUNTS][32];
static int login_account_avatars[MAX_ACCOUNTS];
static uint8_t login_account_salt[MAX_ACCOUNTS][16];
static int login_account_has_salt[MAX_ACCOUNTS];
static uint8_t login_account_hash[MAX_ACCOUNTS][32];
static int login_account_has_pw[MAX_ACCOUNTS];
static uint8_t login_account_pin_hash[MAX_ACCOUNTS][32];
static int login_account_has_pin[MAX_ACCOUNTS];
static int login_account_count = 0;
static int login_sel_account = 0;
static int login_create_mode = 0;
static char login_new_name[32];
static int login_new_name_len = 0;
static int login_avatar_scroll = 0;
static int login_selected_avatar = 0;
static int login_delete_mode = 0; /* 0=none,1=pin,2=confirm */
static char login_delete_buf[16];
static int login_delete_len = 0;

static void login_sync_to_account(int i)
{
    if (i < 0 || i >= login_account_count) return;
    memcpy(login_account_salt[i], login_salt, 16);
    login_account_has_salt[i] = login_has_salt;
    memcpy(login_account_hash[i], login_hash, 32);
    login_account_has_pw[i] = login_has_pw;
}

static void login_sync_from_account(int i)
{
    if (i < 0 || i >= login_account_count) return;
    memcpy(login_salt, login_account_salt[i], 16);
    login_has_salt = login_account_has_salt[i];
    memcpy(login_hash, login_account_hash[i], 32);
    login_has_pw = login_account_has_pw[i];
    login_fail_count = 0;
    login_lockout_until = 0;
}

static const char *hexd = "0123456789abcdef";
static void to_hex(const uint8_t *b, int n, char *out)
{
    for (int i = 0; i < n; i++) { out[i*2] = hexd[b[i]>>4]; out[i*2+1] = hexd[b[i]&15]; }
    out[n*2] = '\0';
}
static int from_hex(const char *s, uint8_t *b, int n)
{
    for (int i = 0; i < n; i++) {
        char c1 = s[i*2], c2 = s[i*2+1];
        int v1 = (c1 >= '0' && c1 <= '9') ? c1 - '0' : (c1 >= 'a' && c1 <= 'f') ? c1 - 'a' + 10 : (c1 >= 'A' && c1 <= 'F') ? c1 - 'A' + 10 : -1;
        int v2 = (c2 >= '0' && c2 <= '9') ? c2 - '0' : (c2 >= 'a' && c2 <= 'f') ? c2 - 'a' + 10 : (c2 >= 'A' && c2 <= 'F') ? c2 - 'A' + 10 : -1;
        if (v1 < 0 || v2 < 0) return -1;
        b[i] = (uint8_t)((v1 << 4) | v2);
    }
    return 0;
}

static void login_load_accounts(void)
{
    login_account_count = 0;
    int idx = tmpfs_lookup("etc/accounts");
    if (idx >= 0) {
        uint64_t sz = tmpfs_size(idx);
        /* parse lines: name|avatar|salt32|hash64|haspw */
        char buf[4096];
        if (sz < sizeof buf && tmpfs_read(idx, 0, buf, sz) == (int64_t)sz) {
            buf[sz] = '\0';
            char *p = buf;
            while (*p && login_account_count < MAX_ACCOUNTS) {
                /* find line end */
                char *nl = p;
                while (*nl && *nl != '\n') nl++;
                *nl = '\0';
                /* parse fields */
                char *f[8]; int fi = 0; char *q = p;
                f[0] = q;
                while (*q) {
                    if (*q == '|') { *q = '\0'; if (fi < 7) f[++fi] = q + 1; }
                    q++;
                }
                if (fi >= 4 && f[0][0] != '\0') {
                    int i = login_account_count++;
                    /* name */
                    int j = 0; while (f[0][j] && j < 31) { login_account_names[i][j] = f[0][j]; j++; }
                    login_account_names[i][j] = '\0';
                    /* parse avatar int */
                    int av = 0; for (char *c = f[1]; *c; c++) if (*c >= '0' && *c <= '9') av = av*10 + (*c-'0');
                    login_account_avatars[i] = av;
                    from_hex(f[2], login_account_salt[i], 16);
                    login_account_has_salt[i] = 1;
                    from_hex(f[3], login_account_hash[i], 32);
                    login_account_has_pw[i] = (f[4][0] == '1');
                    login_account_has_pin[i] = 0;
                    memset(login_account_pin_hash[i], 0, 32);
                    if (fi >= 6) {
                        login_account_has_pin[i] = (f[5][0] == '1');
                        if (fi >= 6 && f[6][0]) from_hex(f[6], login_account_pin_hash[i], 32);
                    }
                }
                p = nl + 1;
            }
        }
    }
    if (login_account_count == 0) {
        /* default user account */
        const char *nm = "user";
        int j = 0; while (nm[j]) { login_account_names[0][j] = nm[j]; j++; }
        login_account_names[0][j] = '\0';
        login_account_avatars[0] = 0;
        login_account_has_salt[0] = 0;
        login_account_has_pw[0] = 0;
        login_account_has_pin[0] = 0;
        memset(login_account_pin_hash[0], 0, 32);
        login_account_count = 1;
    }
    login_sel_account = 0;
    login_sync_from_account(0);
}

static void login_save_accounts(void)
{
    /* build text */
    char buf[4096]; int o = 0;
    for (int i = 0; i < login_account_count; i++) {
        /* name */
        for (int j = 0; login_account_names[i][j]; j++) buf[o++] = login_account_names[i][j];
        buf[o++] = '|';
        /* avatar */
        char num[8]; int ni = 0, v = login_account_avatars[i];
        if (v == 0) num[ni++] = '0';
        else { char t[8]; int ti=0; while (v>0){t[ti++]= (char)('0'+v%10); v/=10;} while (ti>0) num[ni++]=t[--ti]; }
        num[ni]='\0';
        for (int j = 0; num[j]; j++) buf[o++] = num[j];
        buf[o++] = '|';
        char hex[80];
        to_hex(login_account_salt[i], 16, hex);
        for (int j = 0; hex[j]; j++) buf[o++] = hex[j];
        buf[o++] = '|';
        to_hex(login_account_hash[i], 32, hex);
        for (int j = 0; hex[j]; j++) buf[o++] = hex[j];
        buf[o++] = '|';
        buf[o++] = login_account_has_pw[i] ? '1' : '0';
        buf[o++] = '|';
        buf[o++] = login_account_has_pin[i] ? '1' : '0';
        buf[o++] = '|';
        to_hex(login_account_pin_hash[i], 32, hex);
        for (int j = 0; hex[j]; j++) buf[o++] = hex[j];
        buf[o++] = '\n';
    }
    buf[o] = '\0';
    int idx = tmpfs_lookup("etc/accounts");
    if (idx < 0) idx = tmpfs_create("etc/accounts");
    if (idx >= 0) {
        tmpfs_set_owner(idx, "");
        tmpfs_truncate(idx);
        tmpfs_write(idx, 0, buf, (uint64_t)o);
    }
    disk_sync_all();
}

/* Hash salt+password with SHA-256. */
static void login_hash_of(const char *s, int n, uint8_t out[32])
{
    sha256_ctx c;
    sha256_init(&c);
    if (login_has_salt)
        sha256_update(&c, login_salt, 16);
    sha256_update(&c, s, (size_t)n);
    sha256_final(&c, out);
}

static void login_pin_hash_for(int i, const char *pin, int n, uint8_t out[32])
{
    sha256_ctx c;
    sha256_init(&c);
    if (i >= 0 && i < login_account_count && login_account_has_salt[i])
        sha256_update(&c, login_account_salt[i], 16);
    sha256_update(&c, "pin:", 4);
    sha256_update(&c, pin, (size_t)n);
    sha256_final(&c, out);
}

int desktop_account_has_pin(void)
{
    int i = login_sel_account;
    if (i < 0 || i >= login_account_count) return 0;
    return login_account_has_pin[i] ? 1 : 0;
}

int desktop_account_set_pin(const char *pin)
{
    int i = login_sel_account;
    if (i < 0 || i >= login_account_count) return -3;
    if (!pin) return -1;
    int n = 0; while (pin[n]) n++;
    if (n != 4) return -1;
    for (int k = 0; k < 4; k++)
        if (pin[k] < '0' || pin[k] > '9') return -1;
    if (!login_account_has_salt[i]) {
        for (int k = 0; k < 16; k++)
            login_account_salt[i][k] = (uint8_t)(timer_ticks() + (uint64_t)i * 53 + (uint64_t)k * 37 + (unsigned char)pin[0] * 7);
        login_account_has_salt[i] = 1;
    }
    login_pin_hash_for(i, pin, 4, login_account_pin_hash[i]);
    login_account_has_pin[i] = 1;
    login_save_accounts();
    login_sync_from_account(i);
    disk_save();
    serial_write("account: pin set user=");
    serial_write(login_account_names[i]);
    serial_write("\n");
    return 0;
}

int desktop_account_clear_pin(void)
{
    int i = login_sel_account;
    if (i < 0 || i >= login_account_count) return -3;
    login_account_has_pin[i] = 0;
    memset(login_account_pin_hash[i], 0, 32);
    login_save_accounts();
    disk_save();
    serial_write("account: pin cleared user=");
    serial_write(login_account_names[i]);
    serial_write("\n");
    return 0;
}

static void login_rects(int W, int H, int *x, int *y)
{
    *x = (W - LOGIN_W) / 2;
    *y = (H - LOGIN_H) / 2;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

/* --- ecran « Arreter ou se connecter » (0.1.872) -----------------------
 * Le sous-menu Win+X « Arreter ou se connecter » ouvre un ecran dedie :
 * liste des comptes (avatar, nom, session actuelle) + actions Changer
 * d'utilisateur / Arreter / Redemarrer / Annuler. Souris et clavier. */
static void power_screen_open(void)
{
    power_screen = 1;
    power_sel = login_sel_account;
    if (power_sel < 0 || power_sel >= login_account_count) power_sel = 0;
    power_focus = power_sel;
    power_zone = 0;
    painted_once = 0;
    serial_write("wm: power screen opened accounts=");
    serial_write_dec((uint64_t)login_account_count);
    serial_write(" selected=");
    if (login_account_count > 0) serial_write(login_account_names[power_sel]);
    serial_write("\n");
    serial_write("wm: power screen accounts");
    for (int i = 0; i < login_account_count; i++) {
        serial_write(i == 0 ? " " : ",");
        serial_write(login_account_names[i]);
    }
    serial_write("\n");
    klog("wm: power screen opened");
}

static const char *power_btn_key(int i)
{
    switch (i) {
    case 0: return "power_screen_switch";
    case 1: return "power_screen_shutdown";
    case 2: return "power_screen_restart";
    default: return "power_screen_cancel";
    }
}

static void power_screen_layout(int W, int H, int *x, int *y)
{
    *x = (W - POWER_SCR_W) / 2;
    *y = (H - POWER_SCR_H) / 2;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

static void power_screen_hit(int W, int H, int *bx, int *by, int out[POWER_NBTN][2])
{
    static const int bw[POWER_NBTN] = { 158, 96, 108, 88 };
    int dx, dy;
    power_screen_layout(W, H, &dx, &dy);
    (void)bx; (void)by;
    int x = dx + (POWER_SCR_W - (158 + 96 + 108 + 88 + 3 * 8)) / 2;
    int y = dy + POWER_SCR_H - 80;
    for (int i = 0; i < POWER_NBTN; i++) {
        out[i][0] = x;
        out[i][1] = y;
        x += bw[i] + 8;
    }
}

static void power_screen_select(int i)
{
    if (i < 0 || i >= login_account_count) return;
    power_sel = i;
    power_focus = i;
    power_zone = 0;
    painted_once = 0;
    serial_write("wm: power screen select ");
    serial_write_dec((uint64_t)i);
    serial_write(" ");
    serial_write(login_account_names[i]);
    serial_write("\n");
}

static void power_screen_focus_button(int i)
{
    if (i < 0 || i >= POWER_NBTN) i = 0;
    power_zone = 1;
    power_focus = i;
    painted_once = 0;
    serial_write("wm: power screen focus ");
    serial_write_dec((uint64_t)i);
    serial_write(" ");
    serial_write(tr(power_btn_key(i)));
    serial_write("\n");
}

static void power_screen_switch_to(int i)
{
    if (i < 0 || i >= login_account_count) i = 0;
    power_screen = 0;
    painted_once = 0;
    login_sel_account = i;
    login_sync_from_account(i);
    login_pw_len = 0;
    login_pw[0] = '\0';
    login_err = 0;
    serial_write("wm: power screen switch user ");
    serial_write(login_account_names[i]);
    serial_write("\n");
    klog("wm: power screen switch user");
    login_switch_user();
}

static void power_screen_cancel(void)
{
    if (!power_screen) return;
    power_screen = 0;
    painted_once = 0;
    serial_write("wm: power screen cancel\n");
    serial_write("wm: power screen closed\n");
}

static void power_screen_activate_button(int i)
{
    if (i == 0) {
        power_screen_switch_to(power_sel);
    } else if (i == 1) {
        power_screen = 0;
        painted_once = 0;
        serial_write("wm: power screen shutdown\n");
        klog("wm: power screen shutdown");
        power_shutdown();
    } else if (i == 2) {
        power_screen = 0;
        painted_once = 0;
        serial_write("wm: power screen restart\n");
        klog("wm: power screen restart");
        power_reboot();
    } else {
        power_screen_cancel();
    }
}

static void power_screen_key(int ch)
{
    if (!power_screen) return;
    if (ch == 27) { power_screen_cancel(); return; }
    if (ch == 0x1E || ch == 0x1F) {
        if (power_zone == 0) {
            if (ch == 0x1F) {
                if (power_sel + 1 < login_account_count) power_screen_select(power_sel + 1);
                else power_screen_focus_button(0);
            } else {
                if (power_sel > 0) power_screen_select(power_sel - 1);
            }
        } else {
            if (ch == 0x1F) {
                if (power_focus + 1 < POWER_NBTN) power_screen_focus_button(power_focus + 1);
            } else {
                if (power_focus > 0) power_screen_focus_button(power_focus - 1);
                else power_screen_select(login_account_count > 0 ? login_account_count - 1 : 0);
            }
        }
        return;
    }
    if (ch == 0x1C || ch == 0x1D) {
        if (power_zone == 0 && login_account_count > 0) {
            int n = login_account_count;
            int ni = power_sel + (ch == 0x1D ? 1 : n - 1);
            power_screen_select(ni % n);
        } else if (power_zone == 1) {
            power_screen_focus_button((power_focus + (ch == 0x1D ? 1 : POWER_NBTN - 1)) % POWER_NBTN);
        }
        return;
    }
    if (ch == '\n' || ch == '\r' || ch == ' ') {
        if (power_zone == 0) power_screen_switch_to(power_sel);
        else power_screen_activate_button(power_focus);
        return;
    }
}

static void power_screen_press(int mx, int my, int W, int H)
{
    if (!power_screen) return;
    int dx, dy;
    power_screen_layout(W, H, &dx, &dy);
    int ay = dy + 78;
    for (int i = 0; i < login_account_count; i++) {
        int ry = ay + i * POWER_ACC_ROW;
        if (mx >= dx + 24 && mx < dx + POWER_SCR_W - 24 && my >= ry && my < ry + 36) {
            power_screen_select(i);
            return;
        }
    }
    int out[POWER_NBTN][2];
    int dummy = 0;
    power_screen_hit(W, H, &dummy, &dummy, out);
    static const int bw[POWER_NBTN] = { 158, 96, 108, 88 };
    for (int i = 0; i < POWER_NBTN; i++) {
        if (mx >= out[i][0] && mx < out[i][0] + bw[i] &&
            my >= out[i][1] && my < out[i][1] + POWER_BTN_H) {
            power_zone = 1;
            power_focus = i;
            power_screen_activate_button(i);
            return;
        }
    }
    /* Clic hors de la carte : fermer comme Windows. */
    if (mx < dx || mx >= dx + POWER_SCR_W || my < dy || my >= dy + POWER_SCR_H)
        power_screen_cancel();
}

static void draw_power_screen(int W, int H)
{
    int mx = mouse_x(), my = mouse_y();
    int dx, dy;
    power_screen_layout(W, H, &dx, &dy);
    gfx_blend_rect(0, 0, W, H, C_BLACK, 170);
    gfx_shadow_round(dx, dy, POWER_SCR_W, POWER_SCR_H, 12, 26, 10, 170);
    gfx_round_rect(dx, dy, POWER_SCR_W, POWER_SCR_H, 12, gfx_rgb(0x20, 0x20, 0x20));
    gfx_round_rect(dx, dy, POWER_SCR_W, POWER_SCR_H, 12, gfx_rgb(0x4A, 0x4A, 0x4A));
    gfx_round_rect(dx + 1, dy + 1, POWER_SCR_W - 2, POWER_SCR_H - 2, 11, gfx_rgb(0x20, 0x20, 0x20));

    gfx_text_ui_bold(dx + 28, dy + 22, tr("power_screen_title"), C_WHITE);
    gfx_text_ui(dx + 28, dy + 48, tr("power_screen_choose"), gfx_rgb(0xB8, 0xB8, 0xB8));
    gfx_text_ui(dx + POWER_SCR_W - 28 - gfx_text_ui_width(wc_version()), dy + 24, wc_version(),
                gfx_rgb(0x90, 0x90, 0x90));

    int ay = dy + 78;
    for (int i = 0; i < login_account_count; i++) {
        int ry = ay + i * POWER_ACC_ROW;
        int selected = (i == power_sel);
        int hot = mx >= dx + 24 && mx < dx + POWER_SCR_W - 24 && my >= ry && my < ry + 36;
        uint32_t bg = selected ? gfx_rgb(0x2A, 0x6C, 0xB8)
                              : (hot ? gfx_rgb(0x33, 0x33, 0x33) : gfx_rgb(0x2B, 0x2B, 0x2B));
        gfx_round_rect(dx + 24, ry, POWER_SCR_W - 48, 36, 6, bg);
        if (selected)
            gfx_round_rect(dx + 24, ry, POWER_SCR_W - 48, 36, 6, gfx_rgb(0x6C, 0xB4, 0xFF));
        gfx_round_rect(dx + 24, ry, POWER_SCR_W - 48, 36, 6, bg);
        if (selected) gfx_frame(dx + 24, ry, POWER_SCR_W - 48, 36, gfx_rgb(0x8C, 0xC4, 0xFF));
        gfx_round_rect(dx + 34, ry + 6, 24, 24, 12, gfx_rgb(0xE8, 0xF1, 0xFB));
        int av = login_account_avatars[i] % WC_ICON_COUNT;
        gfx_blit_argb(wc_icon_pixels((enum wc_icon)av, 16), 16, dx + 38, ry + 10);
        gfx_text_ui_bold(dx + 68, ry + 10, login_account_names[i], C_WHITE);
        if (i == login_sel_account) {
            const char *cur = tr("power_screen_current");
            gfx_text_ui(dx + POWER_SCR_W - 36 - gfx_text_ui_width(cur), ry + 11, cur,
                        selected ? gfx_rgb(0xE8, 0xF1, 0xFF) : gfx_rgb(0xA8, 0xA8, 0xA8));
        }
    }
    if (login_account_count == 0)
        gfx_text_ui(dx + 28, ay + 8, tr("power_screen_accounts"), gfx_rgb(0xA8, 0xA8, 0xA8));

    gfx_text_ui(dx + 28, dy + POWER_SCR_H - 108, tr("power_screen_session"),
                gfx_rgb(0xA8, 0xA8, 0xA8));
    int out[POWER_NBTN][2];
    int dummy = 0;
    power_screen_hit(W, H, &dummy, &dummy, out);
    static const int bw[POWER_NBTN] = { 158, 96, 108, 88 };
    for (int i = 0; i < POWER_NBTN; i++) {
        int bx = out[i][0], by = out[i][1];
        int hot = mx >= bx && mx < bx + bw[i] && my >= by && my < by + POWER_BTN_H;
        int focused = power_zone == 1 && power_focus == i;
        uint32_t bg = i == 0 ? (hot ? gfx_rgb(0x1A, 0x82, 0xE0) : gfx_rgb(0x00, 0x78, 0xD4))
                             : (hot ? gfx_rgb(0x40, 0x40, 0x40) : gfx_rgb(0x32, 0x32, 0x32));
        gfx_round_rect(bx, by, bw[i], POWER_BTN_H, 6, bg);
        if (focused) gfx_frame(bx, by, bw[i], POWER_BTN_H, C_WHITE);
        const char *lab = tr(power_btn_key(i));
        int lw = gfx_text_ui_width(lab);
        gfx_text_ui(bx + (bw[i] - lw) / 2, by + 10, lab, C_WHITE);
    }
    const char *hint = tr("power_screen_hint");
    gfx_text_ui(dx + (POWER_SCR_W - gfx_text_ui_width(hint)) / 2, dy + POWER_SCR_H - 32,
                hint, gfx_rgb(0x9A, 0x9A, 0x9A));
}

static void login_attempt(void)
{
    if (login_lockout_until != 0 && timer_ticks() < login_lockout_until) {
        login_err = 1;
        login_pw_len = 0;
        login_pw[0] = '\0';
        serial_write("wm: login locked out user=");
        serial_write(login_account_names[login_sel_account]);
        serial_write("\n");
        klog("wm: login locked out");
        return;
    }
    if (login_lockout_until != 0) {
        login_lockout_until = 0;
        login_fail_count = 0;
    }

    int sel = login_sel_account;
    int has_pin = (sel >= 0 && sel < login_account_count && login_account_has_pin[sel]);
    /* Verrouillage : un compte sans mot de passe ni PIN doit saisir un code a
     * 4 chiffres, qui devient le PIN du compte (obligatoire pour deverrouiller). */
    if (login_locked && !login_has_pw && !has_pin) {
        int code_ok = (login_pw_len == 4);
        for (int k = 0; k < 4 && code_ok; k++)
            if (login_pw[k] < '0' || login_pw[k] > '9') code_ok = 0;
        if (!code_ok) {
            login_err = 1;
            login_pw_len = 0;
            login_pw[0] = '\0';
            serial_write("wm: unlock code required\n");
            klog("wm: unlock code required");
            return;
        }
        char codep[5];
        for (int k = 0; k < 4; k++) codep[k] = login_pw[k];
        codep[4] = '\0';
        if (desktop_account_set_pin(codep) != 0) {
            login_err = 1;
            login_pw_len = 0;
            login_pw[0] = '\0';
            serial_write("wm: unlock code refused\n");
            klog("wm: unlock code refused");
            return;
        }
        login_pw_len = 0;
        login_pw[0] = '\0';
        serial_write("wm: unlock code set ok\n");
        klog("wm: unlock code set ok");
    }
    int pin_tried = 0, pin_ok = 0;
    if (has_pin) {
        if (login_pw_len == 4) {
            int digits = 1;
            for (int k = 0; k < 4; k++)
                if (login_pw[k] < '0' || login_pw[k] > '9') digits = 0;
            if (digits) {
                pin_tried = 1;
                uint8_t ph[32];
                login_pin_hash_for(sel, login_pw, 4, ph);
                if (memcmp(ph, login_account_pin_hash[sel], 32) == 0) pin_ok = 1;
            }
        } else if (!login_account_has_pw[sel] && login_pw_len > 0) {
            pin_tried = 1;
        }
    }
    if (pin_ok) {
        login_fail_count = 0;
        serial_write("wm: login pin ok user=");
        serial_write(login_account_names[sel]);
        serial_write("\n");
        klog("wm: login pin ok");
    } else if (pin_tried) {
        login_fail_count++;
        login_err = 1;
        login_pw_len = 0;
        login_pw[0] = '\0';
        serial_write("wm: login refused attempt ");
        serial_write_dec((uint64_t)login_fail_count);
        serial_write("\n");
        klog("wm: login refused");
        if (login_fail_count >= 5) {
            login_lockout_until = timer_ticks() + 3000;
            serial_write("wm: account locked user=");
            serial_write(login_account_names[sel]);
            serial_write(" attempts=5 lockout=30s\n");
            klog("wm: account locked after 5 attempts");
        }
        return;
    } else if (login_has_pw) {
        if (login_locked && login_pw_len == 0) {
            login_err = 1;
            serial_write("wm: unlock password required\n");
            klog("wm: unlock password required");
            return;
        }
        uint8_t h[32];
        login_hash_of(login_pw, login_pw_len, h);
        if (memcmp(h, login_hash, 32) != 0) {
            login_fail_count++;
            login_err = 1;
            login_pw_len = 0;
            login_pw[0] = '\0';
            serial_write("wm: login refused attempt ");
            serial_write_dec((uint64_t)login_fail_count);
            serial_write("\n");
            klog("wm: login refused");
            if (login_fail_count >= 5) {
                login_lockout_until = timer_ticks() + 3000;
                serial_write("wm: account locked user=");
                serial_write(login_account_names[sel]);
                serial_write(" attempts=5 lockout=30s\n");
                klog("wm: account locked after 5 attempts");
            }
            return;
        }
        if (login_locked) {
            serial_write("wm: unlock password ok\n");
            klog("wm: unlock password ok");
        }
        login_fail_count = 0;
    } else if (has_pin && login_locked && login_pw_len == 0) {
        login_err = 1;
        serial_write("wm: unlock password required\n");
        klog("wm: unlock password required");
        return;
    } else if (!login_locked && !has_pin && login_pw_len > 0) {
        if (!login_has_salt) {
            for (int i = 0; i < 16; i++) login_salt[i] = (uint8_t)(timer_ticks() + i * 37);
            login_has_salt = 1;
        }
        login_hash_of(login_pw, login_pw_len, login_hash);
        login_has_pw = 1;
        login_sync_to_account(login_sel_account);
        login_save_accounts();
    }
    /* A locked account without a password resumes with Enter (empty) or
     * with any typed text; it must never set a password on unlock. */

    login_active = 0;
    last_input_tick = timer_ticks();
    const char *acct = login_account_names[login_sel_account];
    tmpfs_set_user(acct);
    settings_set_name(acct);
    shell_set_user(acct);
    painted_once = 0;
    login_locked = 0;
    serial_write("wm: unlocked\n");
    login_err = 0;
    login_pw_len = 0;
    login_pw[0] = '\0';
    serial_write("wm: login session layout=");
    serial_write(login_azerty ? "azerty" : "qwerty");
    serial_write(" password=");
    serial_write(login_has_pw ? "1\n" : "0\n");
    serial_write("wm: login session user=");
    serial_write(login_account_names[login_sel_account]);
    serial_write("\n");
    klog("wm: login session");
}
int desktop_account_has_password(void)
{
    return login_has_pw;
}

int desktop_account_change_password(const char *oldp, const char *newp)
{
    int i = login_sel_account;
    if (i < 0 || i >= login_account_count) return -3;
    if (login_account_has_pw[i]) {
        uint8_t h[32];
        sha256_ctx c; sha256_init(&c);
        sha256_update(&c, login_account_salt[i], 16);
        const char *op = oldp ? oldp : "";
        int ol = 0; while (op[ol]) ol++;
        if (ol > 0) sha256_update(&c, op, (size_t)ol);
        sha256_final(&c, h);
        if (memcmp(h, login_account_hash[i], 32) != 0) {
            serial_write("account: password wrong user=");
            serial_write(login_account_names[i]);
            serial_write("\n");
            return -1;
        }
    } else if (oldp && oldp[0]) {
        serial_write("account: password wrong user=");
        serial_write(login_account_names[i]);
        serial_write("\n");
        return -1;
    }
    const char *np = newp ? newp : "";
    int nl = 0; while (np[nl]) nl++;
    if (nl == 0) return -2;
    if (nl > 31) return -4;
    if (!login_account_has_salt[i]) {
        for (int k = 0; k < 16; k++)
            login_account_salt[i][k] = (uint8_t)(timer_ticks() + (uint64_t)i * 53 + (uint64_t)k * 37 + (unsigned char)np[0] * 11);
        login_account_has_salt[i] = 1;
    }
    sha256_ctx c; sha256_init(&c);
    sha256_update(&c, login_account_salt[i], 16);
    sha256_update(&c, np, (size_t)nl);
    sha256_final(&c, login_account_hash[i]);
    login_account_has_pw[i] = 1;
    login_sync_from_account(i);
    login_save_accounts();
    disk_save();
    serial_write("account: password changed user=");
    serial_write(login_account_names[i]);
    serial_write("\n");
    return 0;
}

void desktop_account_set_name(const char *name)
{
    if (!name || !name[0]) return;
    int i = login_sel_account;
    if (i < 0 || i >= login_account_count) return;
    int j = 0;
    while (name[j] && j < 31) { login_account_names[i][j] = name[j]; j++; }
    login_account_names[i][j] = '\0';
    login_save_accounts();
    serial_write("account: renamed ");
    serial_write(login_account_names[i]);
    serial_write("\n");
}

int desktop_account_add(const char *name, const char *password)
{
    if (!name || !name[0]) return -1;
    int nl = 0;
    while (name[nl]) {
        char c = name[nl];
        if (nl >= 31) return -1;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return -1;
        nl++;
    }
    for (int i = 0; i < login_account_count; i++) {
        int same = 1;
        for (int k = 0; k <= nl; k++) {
            char a = login_account_names[i][k];
            char b = name[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) { same = 0; break; }
        }
        if (same) return -2;
    }
    if (login_account_count >= MAX_ACCOUNTS) return -3;
    int i = login_account_count++;
    int j = 0;
    while (name[j] && j < 31) { login_account_names[i][j] = name[j]; j++; }
    login_account_names[i][j] = '\0';
    login_account_avatars[i] = 0;
    for (int k = 0; k < 16; k++)
        login_account_salt[i][k] = (uint8_t)(timer_ticks() + (uint64_t)i * 53 + (uint64_t)k * 37 + (unsigned char)name[0] * 7);
    login_account_has_salt[i] = 1;
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, login_account_salt[i], 16);
    const char *pw = password ? password : "";
    int pl = 0;
    while (pw[pl]) pl++;
    if (pl > 0) sha256_update(&c, pw, (size_t)pl);
    sha256_final(&c, login_account_hash[i]);
    login_account_has_pw[i] = pl > 0 ? 1 : 0;
    login_account_has_pin[i] = 0;
    memset(login_account_pin_hash[i], 0, 32);
    login_save_accounts();
    settings_ensure_account_profile(name);
    serial_write("wm: account added ");
    serial_write(name);
    serial_write(" password=");
    serial_write(login_account_has_pw[i] ? "1\n" : "0\n");
    return 0;
}

int desktop_account_azerty(void)
{
    return login_azerty;
}

void desktop_account_load(void)
{
    /* migrate legacy single account if needed */
    if (tmpfs_lookup("etc/accounts") < 0 && tmpfs_lookup("etc/password") >= 0) {
        /* build a user account from legacy password */
        login_account_count = 1;
        const char *nm = "user";
        int j = 0; while (nm[j]) { login_account_names[0][j] = nm[j]; j++; }
        login_account_names[0][j] = '\0';
        login_account_avatars[0] = 0;
        int idx2 = tmpfs_lookup("etc/salt");
        if (idx2 >= 0) {
            if (tmpfs_size(idx2) == 16 && tmpfs_read(idx2, 0, login_account_salt[0], 16) == 16) login_account_has_salt[0] = 1;
        }
        idx2 = tmpfs_lookup("etc/password");
        if (idx2 >= 0) {
            uint64_t sz = tmpfs_size(idx2);
            if (sz == 32 && tmpfs_read(idx2, 0, login_account_hash[0], 32) == 32) {
                login_account_has_pw[0] = 1;
            } else if (sz > 0 && sz < 32) {
                char pw[32]; if (tmpfs_read(idx2, 0, pw, sz) != (int64_t)sz) sz = 0; pw[sz] = '\0';
                if (!login_account_has_salt[0]) {
                    for (int i = 0; i < 16; i++) login_account_salt[0][i] = (uint8_t)(timer_ticks() + i * 37);
                    login_account_has_salt[0] = 1;
                }
                /* hash */
                sha256_ctx c; sha256_init(&c);
                if (login_account_has_salt[0]) sha256_update(&c, login_account_salt[0], 16);
                sha256_update(&c, pw, sz);
                sha256_final(&c, login_account_hash[0]);
                login_account_has_pw[0] = 1;
            }
        }
        login_save_accounts();
    }
    login_load_accounts();
    notif_load();
    sticky_load();
    int idx = tmpfs_lookup("etc/hostname");
    if (idx >= 0) {
        /* store pcname not strictly needed for login */
    }
    /* keyboard layout: default azerty unless saved */
    idx = tmpfs_lookup("etc/keyboard");
    if (idx >= 0) {
        char first = 0;
        if (tmpfs_size(idx) > 0 && tmpfs_read(idx, 0, &first, 1) == 1 && first == 'q') {
            login_azerty = 0;
            keyboard_set_layout(0);
        } else {
            login_azerty = 1;
            keyboard_set_layout(1);
        }
    }
    serial_write("wm: account loaded from disk\n");
}

void desktop_open_help_html(const char *topic)
{
    const char *prefix = "/docs/aide/";
    const char *name = topic && topic[0] ? topic : "index";
    if (name[0] == '/') {
        int i = 0;
        while (name[i] && i < (int)sizeof help_html_path - 1) { help_html_path[i] = name[i]; i++; }
        help_html_path[i] = '\0';
    } else {
        int n = 0;
        while (prefix[n]) { help_html_path[n] = prefix[n]; n++; }
        int i = 0;
        while (name[i] && n < (int)sizeof help_html_path - 8) help_html_path[n++] = name[i++];
        const char *ext = ".html";
        for (int k = 0; ext[k] && n < (int)sizeof help_html_path - 1; k++) help_html_path[n++] = ext[k];
        help_html_path[n] = '\0';
    }
    help_html_open = 1;
    painted_once = 0;
    serial_write("wm: help html opened ");
    serial_write(help_html_path);
    serial_write("\n");
}

void desktop_open_installer(void)
{
    installer_open();
    install_active = 1;
    painted_once = 0;
    serial_write("wm: installer opened via shell\n");
}

void desktop_open_paint(const char *path)
{
    open_fixed(WIN_PAINT);
    if (path && path[0])
        paint_open_file(path);
    else
        paint_open();
    painted_once = 0;
    serial_write("wm: paint opened via shell\n");
}

void desktop_note_recent(const char *path)
{
    if (path && path[0]) desktop_recent_add(WIN_NOTE, path);
}

void desktop_open_snip(void)
{
    open_fixed(WIN_SNIP);
    snipwin_open();
    painted_once = 0;
    serial_write("snipwin: opened via shell\n");
}

void desktop_open_calendar(void)
{
    open_fixed(WIN_CALENDAR);
    calendarwin_open();
    painted_once = 0;
    serial_write("calendar: opened via shell\n");
}

void desktop_open_clock(void)
{
    open_fixed(WIN_CLOCK);
    clockwin_open();
    painted_once = 0;
    serial_write("clock: opened via shell\n");
}

void desktop_open_video(void)
{
    open_fixed(WIN_VIDEO);
    videowin_open();
    painted_once = 0;
    serial_write("video: opened via shell\n");
}

void desktop_open_camera(void)
{
    open_fixed(WIN_CAMERA);
    camerawin_open();
    painted_once = 0;
    serial_write("camera: opened via shell\n");
}

void desktop_open_contacts(void)
{
    open_fixed(WIN_CONTACTS);
    contactswin_open();
    painted_once = 0;
    serial_write("contacts: opened via shell\n");
}

void desktop_open_phone(void)
{
    open_fixed(WIN_PHONE);
    phonewin_open();
    painted_once = 0;
    serial_write("phone: opened via shell\n");
}

void desktop_open_todo(void)
{
    open_fixed(WIN_TODO);
    todowin_open();
    painted_once = 0;
    serial_write("todo: opened via shell\n");
}

void desktop_open_wincraft(void)
{
    open_fixed(WIN_WINCRAFT);
    painted_once = 0;
    serial_write("wm: wincraft opened via shell\n");
}

void desktop_open_doom(void)
{
    open_fixed(WIN_DOOM);
    painted_once = 0;
    serial_write("wm: doom opened via shell\n");
}

void desktop_open_tetris(void)
{
    open_fixed(WIN_TETRIS);
    painted_once = 0;
    serial_write("wm: tetris opened via shell\n");
}

void desktop_open_solitaire(void)
{
    open_fixed(WIN_SOLITAIRE);
    painted_once = 0;
    serial_write("wm: solitaire opened via shell\n");
}

void desktop_open_note(const char *path)
{
    open_fixed(WIN_NOTE);
    notewin_open(path);
    painted_once = 0;
    serial_write("wm: note opened via shell\n");
}

void desktop_open_sticky(void)
{
    sticky_open();
    painted_once = 0;
    serial_write("wm: sticky opened\n");
}

/* Used by the Settings > Applications page to launch an installed program. */
void desktop_launch_app(const char *name)
{
    if (name == NULL || name[0] == '\0') return;
    serial_write("wm: settings app launch ");
    serial_write(name);
    serial_write("\n");
    launch_program(name);
}

/* File associations used by desktop double-click and Enter on a selected
 * file: shared /assoc.ini table first, then defaults (.txt Bloc-notes, .bmp
 * Paint, .png/.jpg Photos), executables launched directly, unknown types get
 * the "Ouvrir avec" chooser. Missing and unreadable files get a clear box. */
void desktop_open_file(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return;
    const char *base = path;
    for (const char *p = path; *p != '\0'; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    const char *dot = NULL;
    for (const char *p = base; *p != '\0'; p++)
        if (*p == '.')
            dot = p;
    char ext[8];
    int el = 0;
    if (dot != NULL) {
        for (const char *p = dot + 1; *p != '\0' && el < 7; p++) {
            char c = *p;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            ext[el++] = c;
        }
    }
    ext[el] = '\0';
    serial_write("wm: assoc file ");
    serial_write(path);
    serial_write("\n");
    if (strcmp(ext, "lnk") == 0) {
        /* v0.1.778: a desktop shortcut is a small text file holding the path
         * of the program it starts (one line, e.g. /bin/tetris.exe). */
        char target[128];
        int tn = 0;
        int64_t fd = vfs_open(path);
        if (fd >= 0) {
            char raw[128];
            int64_t got = vfs_read(fd, raw, sizeof raw - 1);
            vfs_close((int)fd);
            int i = 0;
            if (got > 0) {
                raw[got] = '\0';
                while (i < (int)got && (raw[i] == ' ' || raw[i] == '\t')) i++;
                while (i < (int)got && raw[i] != '\r' && raw[i] != '\n' && raw[i] != '\0' && tn < 126) {
                    char c = raw[i++];
                    if (c == '\\') c = '/';
                    target[tn++] = c;
                }
            }
        }
        while (tn > 0 && (target[tn - 1] == ' ' || target[tn - 1] == '\t')) tn--;
        target[tn] = '\0';
        if (tn == 0) {
            serial_write("wm: assoc lnk bad ");
            serial_write(path);
            serial_write("\n");
        } else {
            const char *t = target;
            if (t[1] == ':' && (t[0] == 'C' || t[0] == 'c')) t += 2;
            char full[140];
            int fn = 0;
            if (t[0] != '/' && fn < 139) full[fn++] = '/';
            for (int i = 0; t[i] && fn < 139; i++) full[fn++] = t[i];
            full[fn] = '\0';
            serial_write("wm: assoc lnk ");
            serial_write(full);
            serial_write("\n");
            int fl = fn;
            if (fl > 4 && full[fl - 4] == '.' &&
                (full[fl - 3] == 'e' || full[fl - 3] == 'E') &&
                (full[fl - 2] == 'x' || full[fl - 2] == 'X') &&
                (full[fl - 1] == 'e' || full[fl - 1] == 'E')) {
                char line[160];
                int ln = 0;
                const char *pre = "perun ";
                for (int i = 0; pre[i] && ln < 150; i++) line[ln++] = pre[i];
                for (int i = 0; full[i] && ln < 158; i++) line[ln++] = full[i];
                line[ln] = '\0';
                serial_write("wm: shortcut run ");
                serial_write(full);
                serial_write("\n");
                shell_exec_line(line);
            } else if (vfs_isdir(full) == 1) {
                explorer_open_at(full);
                wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
            } else if (vfs_exists(full)) {
                desktop_open_file(full);
            } else {
                serial_write("wm: assoc lnk missing ");
                serial_write(full);
                serial_write("\n");
                desktop_show_message("Fichier introuvable",
                                     "Le raccourci pointe vers un fichier qui n'existe plus.");
            }
        }
        painted_once = 0;
        return;
    }
    if (!vfs_exists(path)) {
        serial_write("wm: assoc missing ");
        serial_write(path);
        serial_write("\n");
        klog("wm: assoc missing %s", path);
        desktop_show_message("Fichier introuvable",
                             "Le fichier n'existe plus. Il a ete deplace ou supprime.");
        painted_once = 0;
        return;
    }
    if (vfs_isdir(path) == 1) {
        explorer_open_at(path);
        wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
        serial_write("wm: desktop folder opened ");
        serial_write(base);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    {
        int64_t rfd = vfs_open(path);
        if (rfd < 0) {
            serial_write("wm: assoc unreadable ");
            serial_write(path);
            serial_write("\n");
            klog("wm: assoc unreadable %s", path);
            desktop_show_message("Fichier illisible",
                                 "Impossible de lire ce fichier. Verifiez ses droits d'acces.");
            painted_once = 0;
            return;
        }
        vfs_close((int)rfd);
    }
    if (strcmp(ext, "bat") == 0) {
        serial_write("wm: assoc bat shell ");
        serial_write(path);
        serial_write("\n");
        open_fixed(WIN_TERM);
        shell_run_bat_file(path);
        painted_once = 0;
        return;
    }
    if (strcmp(ext, "exe") == 0) {
        int64_t pfd = vfs_open(path);
        char magic[2] = { 0, 0 };
        if (pfd >= 0) {
            int64_t got = vfs_read((int)pfd, magic, 2);
            vfs_close((int)pfd);
            if (got == 2 && magic[0] == 'M' && magic[1] == 'Z') {
                serial_write("wm: assoc exe pe ");
                serial_write(path);
                serial_write("\n");
                klog("wm: assoc exe pe %s", path);
                const char *sargv[1];
                sargv[0] = path;
                if (win32_spawn(path, 1, sargv) > 0) {
                    painted_once = 0;
                    return;
                }
                char line[160]; int n = 0;
                const char *pre = "perun ";
                while (*pre && n < 150) line[n++] = *pre++;
                for (int i = 0; path[i] && n < 158; i++) line[n++] = path[i];
                line[n] = '\0';
                shell_exec_line(line);
                painted_once = 0;
                return;
            }
        }
        char bname[64]; int bi = 0;
        for (const char *q = base; *q && *q != '.' && bi < (int)sizeof bname - 1; q++)
            bname[bi++] = *q;
        bname[bi] = '\0';
        char binpath[80]; int k = 0;
        const char *bp = "bin/"; while (*bp) binpath[k++] = *bp++;
        for (int i = 0; bname[i]; i++) binpath[k++] = bname[i];
        binpath[k] = '\0';
        if (bname[0] && vfs_exists(binpath)) {
            shell_exec_line(bname);
            serial_write("wm: assoc exe ");
            serial_write(bname);
            serial_write("\n");
            painted_once = 0;
            return;
        }
        serial_write("wm: assoc exe unsupported ");
        serial_write(path);
        serial_write("\n");
        desktop_show_message("Programme non pris en charge",
                             "Ce fichier .exe n'est pas un programme WindClone reconnu.");
        painted_once = 0;
        return;
    }

    /* Shared association table / defaults. */
    int app = explorer_assoc_effective(ext);
    if (app >= 0) {
        serial_write("wm: assoc ");
        serial_write(ext);
        serial_write(" ");
        serial_write(explorer_assoc_key(app));
        serial_write(" ");
        serial_write(path);
        serial_write("\n");
        if (strcmp(ext, "txt") == 0 && app == 0) {
            serial_write("wm: assoc txt note ");
            serial_write(path);
            serial_write("\n");
        }
        if ((strcmp(ext, "png") == 0 || strcmp(ext, "jpg") == 0 ||
             strcmp(ext, "jpeg") == 0) && app == 2) {
            serial_write("wm: assoc image viewer ");
            serial_write(path);
            serial_write("\n");
        }
        desktop_launch_file_with(path, app);
        painted_once = 0;
        return;
    }

    /* Legacy formats keep their dedicated app. */
    if (strcmp(ext, "rtf") == 0) {
        desktop_open_wordpad(path);
        serial_write("wm: assoc rtf wordpad ");
        serial_write(path);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    if (strcmp(ext, "pdf") == 0) {
        desktop_open_pdf(path);
        serial_write("wm: assoc pdf pdf ");
        serial_write(path);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    if (strcmp(ext, "mp4") == 0 || strcmp(ext, "avi") == 0 ||
        strcmp(ext, "mkv") == 0 || strcmp(ext, "mov") == 0) {
        desktop_open_media(path);
        serial_write("wm: assoc ");
        serial_write(ext);
        serial_write(" media ");
        serial_write(path);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    if (strcmp(ext, "wav") == 0 || strcmp(ext, "mp3") == 0 ||
        strcmp(ext, "ogg") == 0 || strcmp(ext, "flac") == 0) {
        desktop_open_media(path);
        serial_write("wm: assoc ");
        serial_write(ext);
        serial_write(" media ");
        serial_write(path);
        serial_write("\n");
        painted_once = 0;
        return;
    }
    if (strcmp(ext, "md") == 0 || strcmp(ext, "csv") == 0 ||
        strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0) {
        if (strcmp(ext, "html") == 0 || strcmp(ext, "htm") == 0)
            desktop_open_help_html(path);
        else
            desktop_open_note(path);
        serial_write("wm: assoc ");
        serial_write(ext);
        serial_write(" note ");
        serial_write(path);
        serial_write("\n");
        painted_once = 0;
        return;
    }

    /* Unknown type: "Ouvrir avec" chooser. */
    serial_write("wm: assoc unknown ");
    serial_write(path);
    serial_write("\n");
    klog("wm: assoc unknown %s", path);
    desktop_open_with_dialog(path, 1);
    painted_once = 0;
}

void desktop_open_explorer(const char *path)
{
    wins[WIN_EXPLORER].open = 1; wins[WIN_EXPLORER].min = 0; raise_window(WIN_EXPLORER);
    explorer_open_at(path ? path : "");
    painted_once = 0;
    serial_write("wm: explorer opened via shell\n");
}

void desktop_open_media(const char *path)
{
    open_fixed(WIN_MEDIA);
    mediawin_open(path);
    painted_once = 0;
    serial_write("wm: media opened via shell\n");
}

void desktop_open_photo(const char *path)
{
    open_fixed(WIN_PHOTOS);
    photowin_open(path);
    painted_once = 0;
    serial_write("wm: photos opened via shell\n");
}

void desktop_open_recorder(void)
{
    open_fixed(WIN_RECORDER);
    recorder_open();
    painted_once = 0;
    serial_write("wm: recorder opened via shell\n");
}

void desktop_open_pdf(const char *path)
{
    open_fixed(WIN_PDF);
    pdfwin_open(path);
    painted_once = 0;
    serial_write("wm: pdf opened via shell\n");
}

void desktop_open_wordpad(const char *path)
{
    open_fixed(WIN_WORDPAD);
    wordpad_open(path);
    painted_once = 0;
    serial_write("wm: wordpad opened via shell\n");
}

void desktop_open_weather(void)
{
    open_fixed(WIN_WEATHER);
    weatherwin_open();
    painted_once = 0;
    serial_write("wm: weather opened via shell\n");
}

void desktop_open_devmgr(void)
{
    open_fixed(WIN_DEVMGR);
    devmgr_open();
    painted_once = 0;
    serial_write("wm: devmgr opened via shell\n");
}

void desktop_open_taskmgr(void)
{
    open_fixed(WIN_TASKMGR);
    taskmgr_open();
    painted_once = 0;
    serial_write("wm: taskmgr opened via shell\n");
}

void desktop_open_store(void)
{
    open_fixed(WIN_STORE);
    painted_once = 0;
    serial_write("wm: store opened via shell\n");
}

void desktop_open_eventlog(void)
{
    open_fixed(WIN_EVENTLOG);
    eventlog_open();
    painted_once = 0;
    serial_write("wm: eventlog opened via shell\n");
}

char term_title_buf[96] = "C:\\Windows\\System32\\cmd.exe";
void desktop_open_terminal_at(const char *path)
{
    char full[128];
    int fi = 0;
    if (path && path[0] != '\0') {
        int absolute = path[0] == '/' || path[0] == '\\' ||
                       (path[1] == ':');
        if (!absolute && fi < (int)sizeof full - 1) full[fi++] = '/';
        for (int i = 0; path[i] && fi < (int)sizeof full - 1; i++)
            full[fi++] = path[i];
    }
    full[fi] = '\0';
    int r = fi > 0 ? shell_set_cwd(full) : -1;
    wins[WIN_TERM].open = 1;
    wins[WIN_TERM].min = 0;
    raise_window(WIN_TERM);
    serial_write("wm: terminal opened at ");
    serial_write(full);
    serial_write(r == 0 ? " cwd=ok\n" : " cwd=refused\n");
    painted_once = 0;
}

void desktop_set_term_title(const char *t)
{
    int n = 0;
    if (t) {
        while (t[n] != '\0' && n < (int)sizeof(term_title_buf) - 1) {
            term_title_buf[n] = t[n];
            n++;
        }
    }
    term_title_buf[n] = '\0';
    wins[WIN_TERM].title = term_title_buf;
    wins[WIN_TERM].task = term_title_buf;
}

int desktop_task_count(void)
{
    int n = 0;
    for (int i = 0; i < WIN_TOTAL; i++)
        if (wins[i].open) n++;
    return n;
}

/* Fill caller buffers for the idx-th open window (0-based). Returns 0 on
 * success, -1 if idx out of range. */
int desktop_task_info(int idx, int *out_id, char *name, int namesz,
                      int *out_state, uint64_t *out_ticks)
{
    int n = 0;
    for (int i = 0; i < WIN_TOTAL; i++) {
        if (!wins[i].open) continue;
        if (n == idx) {
            if (out_id) *out_id = i;
            const char *t = wins[i].title ? wins[i].title : "(sans titre)";
            int j = 0;
            while (t[j] && j < namesz - 1) { name[j] = t[j]; j++; }
            name[j] = '\0';
            if (out_state) {
                if (wins[i].min) *out_state = 1;       /* minimized */
                else if (wins[i].max) *out_state = 2;  /* maximized */
                else *out_state = 0;                   /* normal */
            }
            if (out_ticks) *out_ticks = timer_ticks() - wins[i].opened_tick;
            return 0;
        }
        n++;
    }
    return -1;
}

int desktop_pid_has_window(int pid)
{
    if (pid <= 0) return 0;
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
        if (wins[i].open && wins[i].kind == WIN_PROGRAM && wins[i].pid == pid)
            return 1;
    }
    return 0;
}

/* Close the program window bound to `pid` after Task Manager kills it, so the
 * screen is freed at once and the focused window/repaint state drops it. */
int desktop_close_program_pid(int pid)
{
    if (pid <= 0)
        return 0;
    for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
        if (!wins[i].open || wins[i].kind != WIN_PROGRAM || wins[i].pid != pid)
            continue;
        close_window_now(i);
        painted_once = 0;
        serial_write("taskmgr: window closed pid ");
        serial_write_dec((uint64_t)pid);
        serial_write("\n");
        return 1;
    }
    return 0;
}

void desktop_task_kill(int id)
{
    if (id < 0 || id >= WIN_TOTAL) return;
    if (!wins[id].open) return;
    /* Do not kill the desktop/status window itself. */
    if (id == WIN_STATUS) {
        serial_write("taskmgr: cannot kill status window\n");
        return;
    }
    if (wins[id].pid > 0) {
        proc_kill_from_kernel(wins[id].pid);
        wins[id].pid = 0;
    }
    wins[id].open = 0;
    wins[id].min = 0;
    wins[id].slot = -1;
    serial_write("taskmgr: killed window ");
    serial_write_dec((uint64_t)id);
    serial_write("\n");
}

static void login_lock(void)
{
    login_active = 1;
    login_locked = 1;
    /* The lock screen starts with the layout that matches the interface
     * language: QWERTY for English, AZERTY for French. The session keeps that
     * layout after unlock, so the tray no longer flips to FRA on resume. */
    login_azerty = settings_lang() ? 0 : 1;
    keyboard_set_layout(login_azerty);
    login_layout_set = 1;
    serial_write(login_azerty ? "wm: lock screen layout azerty\n" :
                                "wm: lock screen layout qwerty\n");
    login_err = 0;
    login_fail_count = 0;
    login_lockout_until = 0;
    login_pw_len = 0;
    login_pw[0] = '\0';
    run_open = 0;
    search_open = 0;
    ctx_close();
    cal_close_panel();
    qs_open = 0;
    power_open = 0;
    clip_hist_open = 0;
    desk_props_open = 0;
    sticky_blur();
    lock_wall_cycle = (lock_wall_cycle % 4) + 1;
    lock_screen_logged = 0;
    painted_once = 0;
    serial_write("wm: lock screen wall ");
    serial_write_dec((uint64_t)lock_wall_cycle);
    serial_write("\n");
    serial_write("wm: login locked\n");
    serial_write("wm: login account ");
    serial_write(login_account_names[login_sel_account]);
    serial_write("\n");
    serial_write("wm: locked\n");
    serial_write("wm: lock screen welcome ");
    serial_write(settings_lock_msg());
    serial_write(" auto=");
    serial_write_dec((uint64_t)settings_lock_min());
    serial_write("\n");
    klog("wm: session locked");
}

void desktop_lock_now(void)
{
    login_lock();
}

static void login_switch_user(void)
{
    login_active = 1;
    login_locked = 0;
    login_err = 0;
    login_pw_len = 0;
    login_pw[0] = '\0';
    login_logged = 0;
    run_open = 0;
    search_open = 0;
    ctx_close();
    cal_close_panel();
    qs_open = 0;
    power_open = 0;
    clip_hist_open = 0;
    desk_props_open = 0;
    painted_once = 0;
    serial_write("wm: switch user\n");
    klog("wm: switch user");
}

static void login_press(int mx, int my, int W, int H)
{
    int x, y;
    login_rects(W, H, &x, &y);

    /* Lock screen: switch-user button in the bottom-right corner. */
    if (login_locked && mx >= W - 280 && mx < W - 40 &&
        my >= H - 64 && my < H - 28) {
        serial_write("wm: lock screen switch user\n");
        login_switch_user();
        return;
    }

    /* AZERTY / QWERTY */
    if (my >= y + 156 && my < y + 194) {
        if (mx >= x + 40 && mx < x + 306) {
            login_azerty = 1;
            keyboard_set_layout(1);
            login_err = 0;
            klog("wm: login layout azerty");
            return;
        }
        if (mx >= x + 322 && mx < x + 588) {
            login_azerty = 0;
            keyboard_set_layout(0);
            login_err = 0;
            klog("wm: login layout qwerty");
            return;
        }
    }
    /* Account list: click a chip to select. */
    {
        int n = login_account_count > 0 ? login_account_count : 1;
        int chipw = (LOGIN_W - 80) / n;
        if (chipw > 110) chipw = 110;
        for (int i = 0; i < login_account_count; i++) {
            int rx = x + 40 + i * chipw;
            int ry = y + 106;
            if (mx >= rx && mx < rx + chipw && my >= ry && my < ry + 24) {
                login_sel_account = i;
                login_sync_from_account(i);
                login_pw_len = 0; login_pw[0] = '\0';
                login_err = 0;
                klog("wm: login selected account");
                serial_write("wm: login selected ");
                serial_write(login_account_names[i]);
                serial_write("\n");
                if (login_locked) {
                    serial_write("wm: lock screen selected ");
                    serial_write(login_account_names[i]);
                    serial_write("\n");
                }
                painted_once = 0;
                return;
            }
        }
    }
    if (login_create_mode == 2) {
        /* avatar grid: 6 cols x 4 rows, with prev/next */
        int cols = 6, rows = 4, perpage = cols * rows;
        int gx = x + 40, gy = y + 120;
        int cell = 48;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int idx = login_avatar_scroll + r * cols + c;
                if (idx >= 521) break;
                int cx = gx + c * (cell + 6);
                int cy = gy + r * (cell + 6);
                if (mx >= cx && mx < cx + cell && my >= cy && my < cy + cell) {
                    login_selected_avatar = idx;
                    login_create_mode = 3;
                    login_pw_len = 0; login_pw[0] = '\0';
                    klog("wm: avatar selected");
                    return;
                }
            }
        }
        /* prev/next buttons */
        if (mx >= x + 40 && mx < x + 100 && my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24) {
            if (login_avatar_scroll >= perpage) login_avatar_scroll -= perpage;
            return;
        }
        if (mx >= x + 110 && mx < x + 210 && my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24) {
            if (login_avatar_scroll + perpage < 521) login_avatar_scroll += perpage;
            return;
        }
        return;
    }

    /* Supprimer le compte sélectionné */
    if (mx >= x + 220 && mx < x + 380 && my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24 && login_account_count > 1) {
        login_delete_mode = 1;
        login_delete_len = 0; login_delete_buf[0] = '\0';
        login_pw_len = 0; login_pw[0] = '\0';
        klog("wm: login delete start");
        return;
    }

    /* Nouveau compte button */
    if (mx >= x + 40 && mx < x + 200 && my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24) {
        login_create_mode = 1;
        login_new_name_len = 0; login_new_name[0] = '\0';
        login_pw_len = 0; login_pw[0] = '\0';
        klog("wm: login create account");
        return;
    }
    if (mx >= x + 40 && mx < x + LOGIN_W - 40 && my >= y + 234 && my < y + 278) {
        if (login_locked) {
            int sel = login_sel_account;
            int has_pin = sel >= 0 && sel < login_account_count && login_account_has_pin[sel];
            if (!login_has_pw && !has_pin) {
                serial_write("wm: lock screen click\n");
                login_attempt();
            }
        }
        return;                    /* the password field owns its clicks */
    }
    if (mx >= x + LOGIN_W - 220 && mx < x + LOGIN_W - 40 &&
        my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24) {
        if (login_create_mode == 0) login_attempt();
        return;
    }
    /* A click anywhere on the lock screen returns to the desktop when the
     * selected account has no password and no PIN. */
    if (login_locked) {
        int sel = login_sel_account;
        int has_pin = sel >= 0 && sel < login_account_count && login_account_has_pin[sel];
        if (!login_has_pw && !has_pin) {
            serial_write("wm: lock screen click\n");
            login_attempt();
        }
    }
}

static void login_key(int ch)
{
    if (login_delete_mode == 1) {
        /* enter PIN */
        if (ch == 27) { login_delete_mode = 0; return; }
        if (ch == '\n') {
            /* verify PIN */
            uint8_t h[32];
            login_hash_of(login_pw, login_pw_len, h);
            /* compare to selected account's hash */
            if (memcmp(h, login_account_hash[login_sel_account], 32) == 0 || (login_pw_len == 0 && !login_account_has_pw[login_sel_account])) {
                login_delete_mode = 2;
                login_delete_len = 0; login_delete_buf[0] = '\0';
            } else {
                login_delete_mode = 0;
                login_err = 1;
            }
            login_pw_len = 0; login_pw[0] = '\0';
            return;
        }
        if (ch == '\b') { if (login_pw_len > 0) login_pw[--login_pw_len]='\0'; return; }
        if (ch >= 32 && ch < 127 && login_pw_len < (int)sizeof login_pw - 1) {
            login_pw[login_pw_len++] = (char)ch; login_pw[login_pw_len]='\0';
        }
        return;
    }
    if (login_delete_mode == 2) {
        /* confirm with OUI */
        if (ch == 27) { login_delete_mode = 0; return; }
        if (ch == '\n') {
            if (strcmp(login_delete_buf, "OUI") == 0) {
                /* delete account */
                if (login_account_count > 1) {
                    for (int i = login_sel_account; i < login_account_count - 1; i++) {
                        /* copy next */
                        int j = 0; while (login_account_names[i+1][j]) { login_account_names[i][j] = login_account_names[i+1][j]; j++; }
                        login_account_names[i][j] = '\0';
                        login_account_avatars[i] = login_account_avatars[i+1];
                        memcpy(login_account_salt[i], login_account_salt[i+1], 16);
                        login_account_has_salt[i] = login_account_has_salt[i+1];
                        memcpy(login_account_hash[i], login_account_hash[i+1], 32);
                        login_account_has_pw[i] = login_account_has_pw[i+1];
                        memcpy(login_account_pin_hash[i], login_account_pin_hash[i+1], 32);
                        login_account_has_pin[i] = login_account_has_pin[i+1];
                    }
                    login_account_count--;
                    if (login_sel_account >= login_account_count) login_sel_account = login_account_count - 1;
                    login_sync_from_account(login_sel_account);
                    login_save_accounts();
                }
            }
            login_delete_mode = 0;
            return;
        }
        if (ch == '\b') { if (login_delete_len > 0) login_delete_buf[--login_delete_len]='\0'; return; }
        if (ch >= 32 && ch < 127 && login_delete_len < 15) {
            login_delete_buf[login_delete_len++] = (char)ch; login_delete_buf[login_delete_len]='\0';
        }
        return;
    }

    if (login_create_mode == 1) {
        /* entering new account name */
        if (ch == '\n') {
            login_new_name[login_new_name_len] = '\0';
            if (login_new_name_len > 0) {
                login_create_mode = 2;
                login_avatar_scroll = 0;
                login_selected_avatar = 0;
            }
            return;
        }
        if (ch == '\b') {
            if (login_new_name_len > 0) login_new_name[--login_new_name_len] = '\0';
            return;
        }
        if (ch >= 32 && ch < 127 && login_new_name_len < 31) {
            login_new_name[login_new_name_len++] = (char)ch;
            login_new_name[login_new_name_len] = '\0';
        }
        return;
    }
    if (login_create_mode == 2) {
        /* avatar selection: Enter keeps current, Esc cancels */
        if (ch == 27) { login_create_mode = 0; login_new_name_len = 0; login_new_name[0]='\0'; return; }
        if (ch == '\n') { login_create_mode = 3; login_pw_len = 0; login_pw[0]='\0'; return; }
        return;
    }
    if (login_create_mode == 3) {
        /* entering new account PIN */
        if (ch == '\n') {
            /* create account */
            if (login_account_count < MAX_ACCOUNTS && login_new_name_len > 0) {
                int i = login_account_count++;
                int j = 0; while (login_new_name[j]) { login_account_names[i][j] = login_new_name[j]; j++; }
                login_account_names[i][j] = '\0';
                login_account_avatars[i] = login_selected_avatar;
                login_account_has_salt[i] = 1;
                for (int k = 0; k < 16; k++) login_account_salt[i][k] = (uint8_t)(timer_ticks() + k * 37);
                /* hash PIN */
                sha256_ctx c; sha256_init(&c);
                sha256_update(&c, login_account_salt[i], 16);
                sha256_update(&c, login_pw, login_pw_len);
                sha256_final(&c, login_account_hash[i]);
                login_account_has_pw[i] = (login_pw_len > 0);
                login_account_has_pin[i] = 0;
                memset(login_account_pin_hash[i], 0, 32);
                login_save_accounts();
            }
            login_create_mode = 0;
            login_new_name_len = 0;
            login_new_name[0] = '\0';
            login_pw_len = 0;
            login_pw[0] = '\0';
            return;
        }
        if (ch == '\b') {
            if (login_pw_len > 0) login_pw[--login_pw_len] = '\0';
            return;
        }
        if (ch >= 32 && ch < 127 && login_pw_len < (int)sizeof login_pw - 1) {
            login_pw[login_pw_len++] = (char)ch;
            login_pw[login_pw_len] = '\0';
        }
        return;
    }

    if (ch == '\t') {
        login_azerty = !login_azerty;
        keyboard_set_layout(login_azerty);
        klog(login_azerty ? "wm: login layout azerty" :
                            "wm: login layout qwerty");
        return;
    }
    if (ch == '\n') {
        if (login_locked) serial_write("wm: lock screen enter\n");
        login_attempt();
        return;
    }
    if (ch == '\b') {
        if (login_pw_len > 0) {
            login_pw_len--;
            login_pw[login_pw_len] = '\0';
        }
        return;
    }
    if (ch >= 32 && ch < 127 && login_pw_len < (int)sizeof login_pw - 1) {
        login_pw[login_pw_len++] = (char)ch;
        login_pw[login_pw_len] = '\0';
        login_err = 0;
    }
}

static void oobe_key(int ch)
{
    if (ch == '\n' || ch == '\r') {
        /* validate and save */
        if (oobe_name_len == 0) {
            const char *d = "user";
            int i = 0;
            while (d[i]) { oobe_name[i] = d[i]; i++; }
            oobe_name[i] = '\0';
            oobe_name_len = i;
        }
        oobe_name[oobe_name_len] = '\0';
        /* update settings and make this account the live session */
        extern void settings_set_name(const char *name);
        settings_set_name(oobe_name);
        desktop_account_set_name(oobe_name);
        tmpfs_set_user(oobe_name);
        shell_set_user(oobe_name);
        /* language */
        extern void settings_toggle_lang(void);
        extern int settings_lang(void);
        while (settings_lang() != oobe_lang) settings_toggle_lang();
        /* theme */
        extern void settings_toggle_theme(void);
        extern int desktop_theme(void);
        while (desktop_theme() != oobe_theme) settings_toggle_theme();
        /* create user dir */
        char path[64];
        int pi = 0;
        const char *prefix = "/Users/";
        while (*prefix) path[pi++] = *prefix++;
        for (int i = 0; oobe_name[i]; i++) path[pi++] = oobe_name[i];
        path[pi] = '\0';
        vfs_mkdir(path);
        /* transition to desktop */
        oobe_active = 0;
        login_active = 0;
        painted_once = 0;
        serial_write("wm: oobe complete user=");
        serial_write(oobe_name);
        serial_write("\n");
        serial_write("wm: oobe session user=");
        serial_write(oobe_name);
        serial_write("\n");
        return;
    }
    if (ch == 'f' || ch == 'F') { oobe_lang = 0; painted_once = 0; return; }
    if (ch == 'e' || ch == 'E') { oobe_lang = 1; painted_once = 0; return; }
    if (ch == 't' || ch == 'T') { oobe_theme = oobe_theme ? 0 : 1; painted_once = 0; return; }
    if (ch == '\b' || ch == 127) {
        if (oobe_name_len > 0) {
            oobe_name_len--;
            oobe_name[oobe_name_len] = '\0';
        }
        painted_once = 0;
        return;
    }
    if (oobe_name_len < 30 && ch >= 32 && ch < 127) {
        oobe_name[oobe_name_len++] = (char)ch;
        oobe_name[oobe_name_len] = '\0';
        painted_once = 0;
    }
}

static void draw_oobe(int W, int H)
{
    /* Blue background */
    for (int band = 0; band < 12; band++) {
        int by = band * H / 12;
        int bh = H / 12 + 1;
        gfx_fill(0, by, W, bh, gfx_rgb(0x00, 0x78, 0xD4));
    }

    /* White card in center */
    int card_w = 480, card_h = 320;
    int cx = (W - card_w) / 2;
    int cy = (H - card_h) / 2;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;

    /* Shadow */
    gfx_blend_rect(cx + 6, cy + 8, card_w, card_h, C_BLACK, 64);

    /* Card background */
    gfx_round_rect(cx, cy, card_w, card_h, 12, C_WHITE);

    /* Title */
    gfx_text_ui_bold(cx + 40, cy + 40, "Qui va utiliser cet appareil ?", gfx_rgb(0x00, 0x00, 0x00));

    /* Subtitle */
    gfx_text_ui(cx + 40, cy + 70, "Entrez un nom pour votre compte.", gfx_rgb(0x50, 0x50, 0x50));

    /* Input field */
    int ix = cx + 40, iy = cy + 110, iw = card_w - 80, ih = 40;
    gfx_fill(ix, iy, iw, ih, gfx_rgb(0xF0, 0xF0, 0xF0));
    gfx_frame(ix, iy, iw, ih, gfx_rgb(0x00, 0x78, 0xD4));
    if (oobe_name_len == 0) {
        gfx_text_ui(ix + 8, iy + 12, "user", gfx_rgb(0xA0, 0xA0, 0xA0));
    } else {
        gfx_text_ui(ix + 8, iy + 12, oobe_name, gfx_rgb(0x00, 0x00, 0x00));
    }

    /* Cursor */
    int tw = (oobe_name_len == 0) ? 0 : gfx_text_ui_width(oobe_name);
    gfx_fill(ix + 8 + tw, iy + 8, 2, 24, gfx_rgb(0x00, 0x00, 0x00));

    /* Language */
    gfx_text_ui(cx + 40, cy + 170, "Langue : F=francais  E=english", gfx_rgb(0x50, 0x50, 0x50));
    gfx_text_ui_bold(cx + 260, cy + 170, oobe_lang ? "English" : "Francais", gfx_rgb(0x00, 0x78, 0xD4));
    /* Theme */
    gfx_text_ui(cx + 40, cy + 195, "Theme : T pour basculer", gfx_rgb(0x50, 0x50, 0x50));
    gfx_text_ui_bold(cx + 260, cy + 195, oobe_theme ? "sombre" : "clair", gfx_rgb(0x00, 0x78, 0xD4));
    /* Hint */
    gfx_text_ui(cx + 40, cy + 225, "Nom par defaut : user. Entree = Terminer.", gfx_rgb(0x80, 0x80, 0x80));

    /* Button */
    int bx = cx + card_w - 160, by = cy + card_h - 60, bw = 120, bh = 36;
    gfx_round_rect(bx, by, bw, bh, 6, gfx_rgb(0x00, 0x78, 0xD4));
    gfx_text_ui_bold(bx + 12, by + 10, "Terminer", C_WHITE);
}

void desktop_oobe_activate(void)
{
    oobe_active = 1;
    login_active = 0;
    oobe_name_len = 0;
    oobe_name[0] = '\0';
    painted_once = 0;
    serial_write("wm: oobe activated\n");
}

static void draw_login(int W, int H)
{
    int mx = mouse_x();
    int my = mouse_y();
    int x, y;
    login_rects(W, H, &x, &y);

    if (!login_layout_set) {
        login_azerty = settings_lang() ? 0 : 1;
        keyboard_set_layout(login_azerty);
        login_layout_set = 1;
    }
    if (!login_logged) {
        serial_write("wm: login accounts");
        for (int i = 0; i < login_account_count; i++) {
            serial_write(i == 0 ? " " : ",");
            serial_write(login_account_names[i]);
        }
        serial_write("\n");
        serial_write("wm: login ready\n");
        login_logged = 1;
    }

    if (login_locked) {
        /* Full-screen lock view: a different wallpaper at each lock, a large
         * clock and date, recent notifications, account chips and a switch-user
         * button. The controls keep the sign-in card coordinates so keyboard
         * entry and existing clicks continue to unlock the session. */
        int lw = lock_wall_cycle < 1 ? 1 : lock_wall_cycle;
        if (lw == 1) {
            wall_cover_rgb(wallpaper_rgb, wallpaper_w, wallpaper_h, W, H);
        } else if (lw == 2) {
            gfx_gradient_v(0, 0, W, H, gfx_rgb(0x0B, 0x3B, 0x4A),
                           gfx_rgb(0x05, 0x16, 0x2A));
        } else if (lw == 3) {
            gfx_gradient_v(0, 0, W, H, gfx_rgb(0x3A, 0x18, 0x4F),
                           gfx_rgb(0x10, 0x0A, 0x28));
        } else {
            gfx_gradient_v(0, 0, W, H, gfx_rgb(0x5A, 0x2A, 0x18),
                           gfx_rgb(0x1E, 0x0B, 0x10));
        }
        gfx_blend_rect(0, 0, W, H, C_BLACK, 52);

        int lh = -1, lm = 0, ls = 0;
        rtc_now(&lh, &lm, &ls);
        char lclk[12]; int lcn = 0;
        if (lh >= 0 && lm >= 0) {
            lclk[lcn++] = (char)('0' + (lh / 10) % 10);
            lclk[lcn++] = (char)('0' + lh % 10);
            lclk[lcn++] = ':';
            lclk[lcn++] = (char)('0' + (lm / 10) % 10);
            lclk[lcn++] = (char)('0' + lm % 10);
        } else {
            lclk[lcn++] = '-'; lclk[lcn++] = '-'; lclk[lcn++] = ':';
            lclk[lcn++] = '-'; lclk[lcn++] = '-';
        }
        lclk[lcn] = '\0';
        gfx_text_ui_big_scaled(56, 18, lclk, C_WHITE, 320);
        {
            const char *wmsg = settings_lock_msg();
            if (wmsg && wmsg[0])
                gfx_text_ui_big_scaled(60, 140, wmsg, gfx_rgb(0xF4, 0xF8, 0xFF), 130);
        }
        int ld = 0, lmo = 0, lyy = 0;
        if (rtc_today(&ld, &lmo, &lyy)) {
            static const char *const month_keys[12] = {
                "january", "february", "march", "april", "may", "june",
                "july", "august", "september", "october", "november", "december" };
            char ldate[48]; int ldn = 0;
            if (ld > 0 && lmo >= 1 && lmo <= 12) {
                char num[8]; int nn = 0, v = ld;
                if (v == 0) num[nn++] = '0';
                else { char t[8]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[nn++] = t[--ti]; }
                for (int k = 0; k < nn; k++) ldate[ldn++] = num[k];
                ldate[ldn++] = ' ';
                const char *mn = tr(month_keys[lmo - 1]);
                for (int k = 0; mn[k]; k++) ldate[ldn++] = mn[k];
                ldate[ldn++] = ' ';
                char yb[8]; int yn = 0, yv = lyy;
                if (yv == 0) yb[yn++] = '0';
                else { char t[8]; int ti = 0; while (yv > 0) { t[ti++] = (char)('0' + yv % 10); yv /= 10; } while (ti > 0) yb[yn++] = t[--ti]; }
                for (int k = 0; k < yn; k++) ldate[ldn++] = yb[k];
            } else {
                const char *sl = "--";
                ldate[ldn++] = sl[0]; ldate[ldn++] = sl[1];
            }
            ldate[ldn] = '\0';
            gfx_text_ui_bold_scaled(60, 92, ldate, gfx_rgb(0xE8, 0xF0, 0xFF), 130);
        }

        /* Recent notifications, kept discreet in the top-right corner. */
        int ln = notif_count > 3 ? 3 : notif_count;
        if (ln > 0) {
            int nw = 300, nh = 24 + ln * 38;
            int nx = W - nw - 24, ny = 24;
            gfx_blend_rect(nx, ny, nw, nh, C_BLACK, 120);
            gfx_round_rect(nx, ny, nw, nh, 8, gfx_rgb(0x50, 0x5E, 0x72));
            gfx_text_ui_bold(nx + 12, ny + 6, "Notifications", C_WHITE);
            for (int i = 0; i < ln; i++) {
                int ry = ny + 26 + i * 38;
                gfx_text_ui(nx + 12, ry, notif_title[i], C_WHITE);
                gfx_text_ui(nx + 12, ry + 15, notif_text[i], gfx_rgb(0xB8, 0xC4, 0xD4));
            }
        }
        if (!lock_screen_logged) {
            lock_screen_logged = 1;
            serial_write("wm: lock screen notifs ");
            serial_write_dec((uint64_t)ln);
            serial_write("\n");
            serial_write("wm: lock screen ready wall=");
            serial_write_dec((uint64_t)lw);
            serial_write(" notifs=");
            serial_write_dec((uint64_t)ln);
            serial_write("\n");
        }

        /* Account chips at the same positions the sign-in clicks use. */
        gfx_blend_rect(x, y, LOGIN_W, LOGIN_H, C_BLACK, 96);
        gfx_frame(x, y, LOGIN_W, LOGIN_H, gfx_rgb(0x68, 0x76, 0x8A));
        {
            int n = login_account_count > 0 ? login_account_count : 1;
            int chipw = (LOGIN_W - 80) / n;
            if (chipw > 110) chipw = 110;
            for (int i = 0; i < login_account_count; i++) {
                int rx = x + 40 + i * chipw;
                int ry = y + 106;
                uint32_t bg = (i == login_sel_account) ? gfx_rgb(0x2A, 0x6C, 0xB8)
                                                       : gfx_rgb(0x30, 0x3A, 0x48);
                gfx_round_rect(rx + 2, ry, chipw - 4, 24, 4, bg);
                int av = login_account_avatars[i] % WC_ICON_COUNT;
                gfx_blit_argb(wc_icon_pixels((enum wc_icon)av, 16), 16, rx + 6, ry + 4);
                gfx_text_ui_ellipsis(rx + 24, ry + 6, login_account_names[i], chipw - 28, C_WHITE);
            }
        }
        gfx_text_ui_bold(x + 40, y + 30, "WindClone", C_WHITE);
        gfx_text_ui(x + 40 + gfx_text_ui_width("WindClone") + 10, y + 30, WC_VERSION,
                    gfx_rgb(0xB8, 0xC4, 0xD4));
        gfx_text_ui_bold(x + 40, y + 68, tr("session_verrouillee"), C_WHITE);
        gfx_text_ui(x + 40, y + 138, tr("keyboard_layout"), gfx_rgb(0xD8, 0xE2, 0xEE));
        int ah = mx >= x + 40 && mx < x + 306 && my >= y + 156 && my < y + 194;
        int qh = mx >= x + 322 && mx < x + 588 && my >= y + 156 && my < y + 194;
        gfx_round_rect(x + 40, y + 156, 266, 38, 5,
                       login_azerty ? gfx_rgb(0x2A, 0x6C, 0xB8)
                                    : (ah ? gfx_rgb(0x3A, 0x48, 0x5A) : gfx_rgb(0x30, 0x3A, 0x48)));
        gfx_round_rect(x + 322, y + 156, 266, 38, 5,
                       !login_azerty ? gfx_rgb(0x2A, 0x6C, 0xB8)
                                     : (qh ? gfx_rgb(0x3A, 0x48, 0x5A) : gfx_rgb(0x30, 0x3A, 0x48)));
        gfx_text_ui(x + 40 + (266 - gfx_text_ui_width(tr("francais_azerty"))) / 2,
                    y + 168, tr("francais_azerty"), C_WHITE);
        gfx_text_ui(x + 322 + (266 - gfx_text_ui_width("English (QWERTY)")) / 2,
                    y + 168, "English (QWERTY)", C_WHITE);
        gfx_text_ui(x + 40, y + 214,
                    login_sel_account >= 0 && login_sel_account < login_account_count &&
                    login_account_has_pin[login_sel_account] ?
                    tr("password_or_pin") : tr("password"), gfx_rgb(0xD8, 0xE2, 0xEE));
        gfx_round_rect(x + 40, y + 234, LOGIN_W - 80, 44, 5, gfx_rgb(0x24, 0x2C, 0x38));
        {
            char mask[65];
            for (int i = 0; i < login_pw_len; i++) mask[i] = '*';
            mask[login_pw_len] = '\0';
            gfx_text_ui(x + 54, y + 248, mask, C_WHITE);
        }
        int ub = mx >= x + LOGIN_W - 220 && mx < x + LOGIN_W - 40 &&
                 my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24;
        gfx_round_rect(x + LOGIN_W - 220, y + LOGIN_H - 62, 180, 38, 5,
                       ub ? gfx_rgb(0x1B, 0x55, 0x96) : gfx_rgb(0x2A, 0x6C, 0xB8));
        const char *ulabel = tr("deverrouiller");
        gfx_text_ui(x + LOGIN_W - 220 + (180 - gfx_text_ui_width(ulabel)) / 2,
                    y + LOGIN_H - 50, ulabel, C_WHITE);
        {
            int has_pin = login_sel_account >= 0 && login_sel_account < login_account_count &&
                          login_account_has_pin[login_sel_account];
            const char *lhint = (!login_has_pw && !has_pin) ? tr("lock_code_hint")
                                  : tr("entree__se_connecter______tab__changer_le_clavier");
            gfx_text_ui(x + 40, y + LOGIN_H - 42, lhint, gfx_rgb(0xB8, 0xC4, 0xD4));
        }

        /* Switch-user button, in the bottom-right corner. */
        int sb = mx >= W - 280 && mx < W - 40 && my >= H - 64 && my < H - 28;
        gfx_round_rect(W - 280, H - 64, 240, 36, 6,
                       sb ? gfx_rgb(0x3A, 0x48, 0x5A) : gfx_rgb(0x20, 0x28, 0x34));
        gfx_frame(W - 280, H - 64, 240, 36, gfx_rgb(0x78, 0x88, 0x9C));
        const char *sbl = tr("switch_user");
        gfx_text_ui(W - 280 + (240 - gfx_text_ui_width(sbl)) / 2, H - 52, sbl, C_WHITE);
        return;
    }

    /* A calm first screen: the bloom wallpaper is still behind the desktop,
     * but this layer is opaque on purpose, like the lock screen it copies. */
    for (int band = 0; band < 12; band++) {
        int by = band * H / 12;
        int bh = H / 12 + 1;
        uint8_t b = (uint8_t)(0x20 + band * 3);
        gfx_fill(0, by, W, bh, gfx_rgb(0x08, 0x1C, 0x33 + b / 6));
    }
    gfx_fill(0, H / 2, W, H - H / 2, gfx_rgb(0x07, 0x15, 0x27));

    /* Bandeau de session rendu depuis /System/ui/login.html (HTML/CSS). */
    {
        static char lhtml[1024], lcss[2048];
        int lhn = wc_html_read_file("/System/ui/login.html", lhtml, (int)sizeof lhtml);
        int lcn = wc_html_read_file("/etc/theme.css", lcss, (int)sizeof lcss);
        if (lhn > 0) {
            const char *lnames[2] = { "version", "user" };
            const char *lvals[2] = { wc_version(),
                (login_sel_account >= 0 && login_sel_account < login_account_count) ?
                login_account_names[login_sel_account] : "user" };
            wc_html_draw(lhtml, lhn, lcss, lcn, 14, 8, 380, lnames, lvals, 2);
        }
    }

    gfx_blend_rect(x + 10, y + 12, LOGIN_W, LOGIN_H, C_BLACK, 90);
    gfx_round_rect(x, y, LOGIN_W, LOGIN_H, 12, C_CHROME_EDGE);
    gfx_round_rect(x + 1, y + 1, LOGIN_W - 2, LOGIN_H - 2, 11, C_BODY);

    gfx_text_ui_bold(x + 40, y + 30, "WindClone", C_INK);
    gfx_text_ui(x + 40 + gfx_text_ui_width("WindClone") + 10, y + 30,
                "BETA", C_ACCENT);
    gfx_text_ui(x + LOGIN_W - 24 - gfx_text_ui_width(wc_version()), y + 30, wc_version(), C_MUTED);

    gfx_round_rect(x + 40, y + 64, 64, 64, 32, gfx_rgb(0xE8, 0xF1, 0xFB));
    gfx_blit_argb(wc_icon_pixels(WC_ICON_USER, 48), 48, x + 48, y + 72);
    gfx_text_ui_bold(x + 122, y + 70,
                     login_locked ? tr("session_verrouillee") : "Connexion", C_INK);
    {
        char account_line[80]; int al = 0;
        const char *an = login_account_names[login_sel_account];
        for (int i = 0; an[i] && al < 50; i++) account_line[al++] = an[i];
        const char *loc = "  -  compte local";
        for (int i = 0; loc[i] && al < 78; i++) account_line[al++] = loc[i];
        account_line[al] = '\0';
        gfx_text_ui(x + 122, y + 92, account_line, C_MUTED);
    }
    if (login_delete_mode == 2) {
        gfx_text_ui(x + 40, y + 306, "Taper OUI pour supprimer le compte", gfx_rgb(0xC4,0x2B,0x1C));
    }

    /* Account list: one row of selectable chips. */
    {
        int n = login_account_count > 0 ? login_account_count : 1;
        int chipw = (LOGIN_W - 80) / n;
        if (chipw > 110) chipw = 110;
        for (int i = 0; i < login_account_count; i++) {
            int rx = x + 40 + i * chipw;
            int ry = y + 106;
            uint32_t bg = (i == login_sel_account) ? gfx_rgb(0xDC,0xE9,0xF8) : gfx_rgb(0xF5,0xF5,0xF5);
            gfx_round_rect(rx + 2, ry, chipw - 4, 24, 4, bg);
            int av = login_account_avatars[i] % WC_ICON_COUNT;
            gfx_blit_argb(wc_icon_pixels((enum wc_icon)av, 16), 16, rx + 6, ry + 4);
            gfx_text_ui_ellipsis(rx + 24, ry + 6, login_account_names[i], chipw - 28, C_INK);
        }
    }
    if (login_create_mode == 2) {
        int cols = 6, rows = 4, cell = 48;
        int gx = x + 40, gy = y + 120;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int idx = login_avatar_scroll + r * cols + c;
                if (idx >= 521) break;
                int cx = gx + c * (cell + 6);
                int cy = gy + r * (cell + 6);
                gfx_round_rect(cx, cy, cell, cell, 4, C_CHROME_EDGE);
                /* draw icon by index - use wc_icon_pixels? need icon enum. Use number text instead */
                char num[8]; int ni=0, v=idx;
                if (v==0) num[ni++]='0'; else { char t[8]; int ti=0; while(v>0){t[ti++]=(char)('0'+v%10);v/=10;} while(ti>0) num[ni++]=t[--ti]; }
                num[ni]='\0';
                gfx_text_ui(cx + 4, cy + 18, num, C_INK);
            }
        }
        /* prev/next */
        gfx_round_rect(x + 40, y + LOGIN_H - 62, 60, 30, 5, gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(x + 52, y + LOGIN_H - 54, "Prec", C_WHITE);
        gfx_round_rect(x + 110, y + LOGIN_H - 62, 60, 30, 5, gfx_rgb(0x00,0x78,0xD4));
        gfx_text_ui(x + 122, y + LOGIN_H - 54, "Suiv", C_WHITE);
        gfx_text_ui(x + 200, y + LOGIN_H - 54, "Selectionne un avatar", C_MUTED);
    } else {
    /* Nouveau compte button */
    gfx_round_rect(x + 40, y + LOGIN_H - 62, 160, 30, 5, gfx_rgb(0x00,0x78,0xD4));
    gfx_text_ui(x + 52, y + LOGIN_H - 54, "+ Nouveau compte", C_WHITE);
    }
    gfx_text_ui(x + 40, y + 138, "Disposition du clavier", C_INK);
    int ah = mx >= x + 40 && mx < x + 306 && my >= y + 156 && my < y + 194;
    int qh = mx >= x + 322 && mx < x + 588 && my >= y + 156 && my < y + 194;
    gfx_round_rect(x + 40, y + 156, 266, 38, 5,
                   login_azerty ? C_ACCENT : (ah ? C_HOVER : gfx_rgb(0xF5, 0xF5, 0xF5)));
    gfx_round_rect(x + 322, y + 156, 266, 38, 5,
                   !login_azerty ? C_ACCENT : (qh ? C_HOVER : gfx_rgb(0xF5, 0xF5, 0xF5)));
    gfx_text_ui(x + 40 + (266 - gfx_text_ui_width(tr("francais_azerty"))) / 2,
                y + 168, tr("francais_azerty"),
                login_azerty ? C_WHITE : C_INK);
    gfx_text_ui(x + 322 + (266 - gfx_text_ui_width("English (QWERTY)")) / 2,
                y + 168, "English (QWERTY)",
                !login_azerty ? C_WHITE : C_INK);

    if (login_create_mode != 2) {
    gfx_text_ui(x + 40, y + 214,
                login_sel_account >= 0 && login_sel_account < login_account_count &&
                login_account_has_pin[login_sel_account] ?
                "Mot de passe ou code PIN (4 chiffres)" : "Mot de passe (facultatif)", C_INK);
    gfx_round_rect(x + 40, y + 234, LOGIN_W - 80, 44, 5, C_WHITE);
    gfx_round_rect(x + 40, y + 234, LOGIN_W - 80, 44, 5,
                   login_err ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_CHROME_EDGE);
    char mask[65];
    for (int i = 0; i < login_pw_len; i++)
        mask[i] = '*';
    mask[login_pw_len] = '\0';
    gfx_text_ui(x + 54, y + 248, mask, C_INK);
    gfx_fill(x + 54 + gfx_text_ui_width(mask), y + 247, 1, 18, C_INK);
    if (login_lockout_until != 0 && timer_ticks() < login_lockout_until) {
        gfx_text_ui(x + 40, y + 306, "Compte verrouille apres 5 essais. Reessayez dans 30 s.",
                    gfx_rgb(0xC4, 0x2B, 0x1C));
    } else if (login_err) {
        char el[72]; int en = 0;
        const char *pre = "Mot de passe ou PIN incorrect (tentative ";
        for (int i = 0; pre[i]; i++) el[en++] = pre[i];
        int v = login_fail_count > 0 ? login_fail_count : 1;
        el[en++] = (char)('0' + v);
        const char *suf = "/5)";
        for (int i = 0; suf[i]; i++) el[en++] = suf[i];
        el[en] = '\0';
        gfx_text_ui(x + 40, y + 306, el, gfx_rgb(0xC4, 0x2B, 0x1C));
    } else
        gfx_text_ui(x + 40, y + 306,
                    login_locked ? tr("le_mot_de_passe_est_verifie_sur_cet_ecran") :
                    "Laissez vide pour ouvrir une session sans mot de passe.", C_MUTED);
    }

    int bh = mx >= x + LOGIN_W - 220 && mx < x + LOGIN_W - 40 &&
             my >= y + LOGIN_H - 62 && my < y + LOGIN_H - 24;
    gfx_round_rect(x + LOGIN_W - 220, y + LOGIN_H - 62, 180, 38, 5,
                   bh ? C_ACCENT_DEEP : C_ACCENT);
    const char *label = login_locked ? tr("deverrouiller") : "Se connecter";
    gfx_text_ui(x + LOGIN_W - 220 + (180 - gfx_text_ui_width(label)) / 2,
                y + LOGIN_H - 50, label, C_WHITE);

    gfx_text_ui(x + 40, y + LOGIN_H - 42,
                tr("entree__se_connecter______tab__changer_le_clavier"), C_MUTED);
    gfx_text_ui(x + 40, y + LOGIN_H - 22,
                tr("compte_en_memoire_vive__un_disque_persistant_nest_pas_encore_branche"),
                C_MUTED);
}

void desktop_tick(void)
{
    alarm_check();
}

static uint32_t tb_preview_buf[1024 * 768];
static uint32_t tb_thumb_px[244 * 150];
static uint32_t tb_grp_px[TB_GRP_MAX][TB_GRP_TW * TB_GRP_TH];
static uint32_t tb_render_tmp[244 * 150];
static int tb_thumb_ready = 0;

/* Render one window into dst (dw x dh). Returns 0 invalid, 1 unchanged,
 * 2 changed; osw and osh receive the real window size for the log. */
static int tb_render_preview_dim(int id, uint32_t *dst, int dw, int dh, int *osw, int *osh)
{
    if (id < 0 || id >= WIN_TOTAL || !wins[id].open) return 0;
    struct window pv = wins[id];
    if (pv.w < 80) pv.w = 80;
    if (pv.h < 60) pv.h = 60;
    int sw = pv.w, sh = pv.h;
    if (sw > 1024) { pv.w = 1024; }
    if (sh > 768) { pv.h = 768; }
    pv.x = 0; pv.y = 0; pv.min = 0; pv.max = 0; pv.fullscreen = 0;
    pv.anim_open = 0; pv.anim_min = 0; pv.paint_slide = 0; pv.paint_close = 0;
    gfx_set_target(tb_preview_buf, pv.w, pv.h);
    gfx_fill(0, 0, pv.w, pv.h, C_WHITE);
    g_draw_pos = WIN_TOTAL;
    draw_window(&pv, 1);
    gfx_set_target(NULL, 0, 0);
    for (int y = 0; y < dh; y++) {
        int sy = y * pv.h / dh;
        for (int x = 0; x < dw; x++) {
            int sx = x * pv.w / dw;
            tb_render_tmp[y * dw + x] = tb_preview_buf[sy * pv.w + sx];
        }
    }
    int changed = 0;
    for (int i = 0; i < dw * dh; i++) {
        if (dst[i] != tb_render_tmp[i]) { changed = 1; dst[i] = tb_render_tmp[i]; }
    }
    if (osw) *osw = sw;
    if (osh) *osh = sh;
    return changed ? 2 : 1;
}

static void tb_log_preview(int id, int sw, int sh)
{
    serial_write("wm: thumbnail preview win=");
    serial_write_dec((uint64_t)id);
    serial_write(" w=");
    serial_write_dec((uint64_t)sw);
    serial_write(" h=");
    serial_write_dec((uint64_t)sh);
    serial_write("\n");
}

static void tb_render_preview(int id)
{
    tb_thumb_ready = 0;
    int sw = 0, sh = 0;
    int r = tb_render_preview_dim(id, tb_thumb_px, 244, 150, &sw, &sh);
    if (!r) return;
    tb_thumb_ready = 1;
    tb_log_preview(id, sw, sh);
}

static void tb_render_group_cards(int log_preview)
{
    for (int i = 0; i < tb_cards_n && i < TB_GRP_MAX; i++) {
        tb_grp_ready[i] = 0;
        int sw = 0, sh = 0;
        int r = tb_render_preview_dim(tb_card_ids[i], tb_grp_px[i],
                                      TB_GRP_TW, TB_GRP_TH, &sw, &sh);
        if (!r) continue;
        tb_grp_ready[i] = 1;
        if (log_preview) tb_log_preview(tb_card_ids[i], sw, sh);
    }
}

/* Re-render the open preview(s) and refresh the title/log when the window
 * changes (typing, new document, new title, etc.). */
static void tb_refresh_previews(void)
{
    if (!tb_thumb_open || tb_tip_app >= 0 || tb_thumb_id < 0) return;
    if (tb_cards_n <= 1) {
        int id = tb_card_ids[0];
        if (id < 0 || id >= WIN_TOTAL || !wins[id].open) return;
        int sw = 0, sh = 0;
        int r = tb_render_preview_dim(id, tb_thumb_px, 244, 150, &sw, &sh);
        if (r) tb_thumb_ready = 1;
        const char *src = wins[id].title ? wins[id].title : "";
        int title_changed = strcmp(src, tb_tip_title) != 0;
        if (title_changed) {
            int ti = 0;
            while (src[ti] && ti < 62) { tb_tip_title[ti] = src[ti]; ti++; }
            tb_tip_title[ti] = '\0';
        }
        if (r == 2 || title_changed) {
            serial_write("wm: thumbnail refresh win=");
            serial_write_dec((uint64_t)id);
            serial_write(" title=");
            serial_write(tb_tip_title);
            serial_write("\n");
            if (title_changed) {
                serial_write("wm: tasktip update ");
                serial_write(tb_tip_title);
                serial_write("\n");
            }
            painted_once = 0;
        }
        return;
    }
    for (int i = 0; i < tb_cards_n && i < TB_GRP_MAX; i++) {
        int id = tb_card_ids[i];
        if (id < 0 || id >= WIN_TOTAL || !wins[id].open) continue;
        int sw = 0, sh = 0;
        int r = tb_render_preview_dim(id, tb_grp_px[i], TB_GRP_TW, TB_GRP_TH, &sw, &sh);
        if (r) tb_grp_ready[i] = 1;
        if (r == 2) {
            const char *src = wins[id].title ? wins[id].title : "";
            serial_write("wm: thumbnail refresh win=");
            serial_write_dec((uint64_t)id);
            serial_write(" title=");
            serial_write(src);
            serial_write("\n");
            painted_once = 0;
        }
    }
}

void desktop_frame(void)
{
    static int scanned = 0;
    static int scan_counter = 0;
    if (!scanned) { desktop_scan_bureau(); scanned = 1; }
    if (++scan_counter >= 60) { desktop_scan_bureau(); scan_counter = 0; }
    if (!gfx_ready())
        return;
    notif_quiet_flush();

    int W = gfx_width();
    int H = gfx_height();

    if (!laid_out)
        layout();
    {
        static int mon_tick = 0;
        if (mon_tick == 0) monitors_reload();
        if (++mon_tick >= 20) mon_tick = 0;
    }

    /* Game focus tracking (v0.1.590): when the focused window stops being a
     * game, release its keys and relative mouse capture, and drop simulated
     * fullscreen so the desktop is usable again without a hidden modal state. */
    {
        static int prev_focus = -2;
        int focus_now = focused();
        if (prev_focus == -2)
            prev_focus = focus_now;
        if (focus_now != prev_focus) {
            int oldf = prev_focus;
            if (oldf >= 0 && oldf < WIN_TOTAL && wins[oldf].open &&
                is_game_kind(wins[oldf].kind)) {
                if (wins[oldf].fullscreen)
                    toggle_game_fullscreen(oldf);
                if (wins[oldf].kind == WIN_DOOM)
                    doom_focus_lost();
                else if (wins[oldf].kind == WIN_TETRIS)
                    tetris_focus_lost();
                else if (wins[oldf].kind == WIN_SOLITAIRE)
                    solitaire_focus_lost();
                serial_write("wm: game focus lost\n");
            }
            prev_focus = focus_now;
        }
    }

    /* Full-screen snipping capture: one frame was painted without the tool
     * window, so the back buffer holds the clean desktop. Save it now. */
    if (snip_full_stage == 2) {
        snip_full_stage = 0;
        snip_finish_save(0, 0, W, H);
    }

    /* The shared file engine advances one queued task per frame and repaints
     * the progress window; the desktop also rescans /Bureau after a paste. */
    if (fileclip_tick())
        painted_once = 0;
    if (fileclip_take_refresh()) {
        desktop_scan_bureau();
        painted_once = 0;
    }

    if (screensaver_active) {
        if (mouse_take_press() || mouse_take_right_press()) {
            screensaver_active = 0;
            screensaver_shown = 0;
            last_input_tick = timer_ticks();
            painted_once = 0;
            serial_write("wm: screen off wake click\n");
            serial_write("wm: screensaver wake click\n");
            klog("wm: screen off wake click");
            klog("wm: screensaver wake click");
            login_lock();
            return;
        }
        /* Screen off: a clean black panel. Any key or click wakes it into
         * the ordinary lock screen, which asks for the password if set. */
        gfx_fill(0, 0, W, H, gfx_rgb(0x00, 0x00, 0x00));
        if (!screensaver_shown) {
            gfx_flip();
            screensaver_shown = 1;
        }
        painted_once = 1;
        return;
    }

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
    if (taskbar_autohide && !taskbar_at_top && !startmenu_is_open() &&
        !tb_ctx_open && !ctx_open && !tb_press_pending && !tb_dragging) {
        int want = taskbar_hidden;
        if (taskbar_hidden) {
            if (my >= H - 3) want = 0;
        } else {
            if (my < H - TASKBAR_H) want = 1;
        }
        if (want != taskbar_hidden) {
            taskbar_hidden = want;
            painted_once = 0;
            serial_write(taskbar_hidden ? "wm: taskbar hidden\n" : "wm: taskbar shown\n");
            klog(taskbar_hidden ? "wm: taskbar hidden" : "wm: taskbar shown");
        }
    }
    {
        static int lmx = -1, lmy = -1;
        if (!screensaver_active && (mx != lmx || my != lmy)) {
            lmx = mx; lmy = my;
            last_input_tick = timer_ticks();
        } else if (screensaver_active) {
            lmx = mx; lmy = my;
        }
        if (!screensaver_active && last_input_tick != 0) {
            uint64_t idle = timer_ticks() - last_input_tick;
            /* Verrouillage automatique apres inactivite (Parametres > Ecran de
             * verrouillage), independant de la veille de l'ecran. */
            if (!login_active && settings_lock_min() > 0) {
                uint64_t lthresh = (uint64_t)settings_lock_min() * 60 * 100;
                if (idle >= lthresh) {
                    serial_write("wm: auto lock idle minutes=");
                    serial_write_dec((uint64_t)settings_lock_min());
                    serial_write("\n");
                    klog("wm: auto lock idle");
                    login_lock();
                    idle = 0;
                }
            }
            if (!login_active) {
            uint64_t thresh = (uint64_t)settings_ss_min() * 60 * 100;
            if (settings_ss_min() > 0 && idle >= thresh) {
                screensaver_active = 1;
                screensaver_shown = 0;
                last_input_tick = timer_ticks();
                painted_once = 0;
                serial_write("wm: screen off\n");
                serial_write("wm: screensaver on\n");
                klog("wm: screen off");
                klog("wm: screensaver on");
            }
            }
        }
    }
    int left = mouse_left();
    /* A click is an edge, not a level, and the edge is latched by the mouse IRQ:
     * the compositor now paints on its own clock (wallpaper and transitions), so
     * a short click can be pressed and released entirely between two frames, and
     * sampling the live button would then see it as never having happened. The
     * raw edge stays as a fallback for the first packet after boot. */
    int press = mouse_take_press() || (left && !prev_left);
    int right_press = mouse_take_right_press();
    int right_owned = 0;
    if (right_press) {
        for (int wi = WIN_TOTAL - 1; wi >= 0; wi--) {
            struct window *g = &wins[order[wi]];
            if (!g->open || g->min || (g->desktop != -1 && g->desktop != current_desktop))
                continue;
            if (mx >= g->x && mx < g->x + g->w && my >= g->y && my < g->y + g->h) {
                if (g->kind == WIN_WINCRAFT && focused() == order[wi]) right_owned = 1;
                break;
            }
        }
    }
    int mid_press = mouse_take_middle_press();
    int wheel = mouse_take_wheel();
    int mid_used = 0;
    if (mid_press && tb_thumb_open && tb_thumb_win >= 0) {
        int ci = 0;
        if (tb_card_at(mx, my, W, H, &ci)) {
            int cid = (ci >= 0 && ci < tb_cards_n) ? tb_card_ids[ci] : tb_thumb_win;
            if (cid >= 0 && cid < WIN_TOTAL && wins[cid].open) {
                const char *ct = wins[cid].title ? wins[cid].title : "";
                serial_write("wm: thumbnail close ");
                serial_write_dec((uint64_t)cid);
                serial_write(" ");
                serial_write(ct);
                serial_write("\n");
                klog("wm: thumbnail close %d %s", cid, ct);
                tb_thumb_open = 0;
                tb_thumb_id = -1;
                tb_cards_n = 0;
                close_window(cid);
                painted_once = 0;
                mid_used = 1;
            }
        }
    }
    if (mid_press && !mid_used) {
        /* Clic milieu sur un bouton de la barre des taches : ouvre une
         * nouvelle instance du programme (ou du programme epingle) et le
         * journalise, comme le clic milieu de Windows 11. */
        int tid = task_button_at(mx, my, W, H);
        if (tid >= WIN_TOTAL || (tid >= 0 && tid < WIN_TOTAL && wins[tid].open)) {
            const char *prog = "";
            char pbuf[32];
            if (tid >= WIN_TOTAL) {
                int ai = tid - WIN_TOTAL;
                if (ai >= 0 && ai < tb_app_pin_n) prog = tb_app_pins[ai];
            } else {
                switch (wins[tid].kind) {
                case WIN_EXPLORER: case WIN_EXPLORER2: prog = "explorer"; break;
                case WIN_CALC: prog = "calc"; break;
                case WIN_NOTE: prog = "note"; break;
                case WIN_PAINT: prog = "paint"; break;
                case WIN_TASKMGR: prog = "tasklist"; break;
        case WIN_STORE: prog = "store"; break;
        case WIN_SETTINGS: prog = "settings"; break;
        case WIN_TERM: prog = "terminal"; break;
                case WIN_EVENTLOG: prog = "eventlog"; break;
                case WIN_MEDIA: prog = "media"; break;
                case WIN_PHOTOS: prog = "imgview"; break;
                case WIN_WORDPAD: prog = "wordpad"; break;
                case WIN_WEATHER: prog = "weather"; break;
                case WIN_RECORDER: prog = "recorder"; break;
                case WIN_CONTROL: prog = "control"; break;
                case WIN_REGEDIT: prog = "regedit"; break;
                case WIN_DEVMGR: prog = "devmgr"; break;
                case WIN_SNIP: prog = "snip"; break;
                case WIN_CALENDAR: prog = "calendar"; break;
                case WIN_CLOCK: prog = "clock"; break;
                case WIN_VIDEO: prog = "video"; break;
                case WIN_CAMERA: prog = "camera"; break;
                case WIN_CONTACTS: prog = "contacts"; break;
                case WIN_PHONE: prog = "phone"; break;
                case WIN_TODO: prog = "todo"; break;
                case WIN_PROGRAM: prog = wins[tid].title ? wins[tid].title : ""; break;
                default: break;
                }
            }
            if (prog && prog[0]) {
                int n = 0;
                while (prog[n] && n < 31) { pbuf[n] = prog[n]; n++; }
                pbuf[n] = '\0';
                serial_write("wm: taskbar middle open ");
                serial_write(pbuf);
                serial_write("\n");
                if (strcmp(pbuf, "explorer") == 0) explorer_open_at("");
                else launch_program(pbuf);
                painted_once = 0;
                mid_used = 1;
            }
        }
    }
    if (mid_press && !mid_used) {
        for (int wi = 0; wi < 2; wi++) {
            int wid = wi ? WIN_EXPLORER2 : WIN_EXPLORER;
            struct window *we = &wins[wid];
            if (!we->open || we->min) continue;
            if (mx >= we->x + 1 && mx < we->x + 1 + we->w - 2 &&
                my >= we->y + TITLE_H && my < we->y + TITLE_H + we->h - TITLE_H - 1) {
                if (explorer_middle_click_inst(we->ex_inst, we->x + 1, we->y + TITLE_H,
                                              we->w - 2, we->h - TITLE_H - 1, mx, my)) {
                    if (explorer_take_close(we->ex_inst)) close_window(wid);
                    painted_once = 0;
                    mid_used = 1;
                    break;
                }
            }
        }
    }
    if (mid_press && !mid_used) {
        /* Middle click inside a program window body: latched for the program
         * (the browser closes the tab under the pointer on the tab strip). */
        if (fullscreen_program_active()) {
            record_program_middle_click(&wins[focused()], mx, my);
            mid_used = 1;
        } else {
            for (int wi = WIN_TOTAL - 1; wi >= 0; wi--) {
                struct window *w = &wins[order[wi]];
                if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
                    continue;
                if (mx >= w->x && mx < w->x + w->w && my >= w->y && my < w->y + w->h) {
                    if (w->kind == WIN_PROGRAM) {
                        record_program_middle_click(w, mx, my);
                        mid_used = 1;
                    }
                    break;
                }
            }
        }
    }
    for (int wi = 0; wi < 2; wi++) {
        int wid = wi ? WIN_EXPLORER2 : WIN_EXPLORER;
        struct window *we = &wins[wid];
        if (we->open && !we->min)
            explorer_tabs_tick_inst(we->ex_inst, we->x + 1, we->y + TITLE_H,
                                    we->w - 2, we->h - TITLE_H - 1);
    }
    prev_left = left;
    if (screensaver_active && (press || right_press)) {
        screensaver_active = 0;
        screensaver_shown = 0;
        last_input_tick = timer_ticks();
        painted_once = 0;
        serial_write("wm: screen off wake click\n");
        serial_write("wm: screensaver wake click\n");
        klog("wm: screen off wake click");
        klog("wm: screensaver wake click");
        login_lock();
        return;
    }
    if (wheel != 0) {
        /* The wheel belongs to the topmost visible window under the pointer.
         * Fixed windows (terminal, Photos, Explorer...) live at lower z-order
         * than a program window opened in front of them: matching them by
         * their rectangle alone let the terminal swallow every notch over a
         * browser page drawn on top of it. */
        int top = -1;
        for (int wi = WIN_TOTAL - 1; wi >= 0; wi--) {
            struct window *g = &wins[order[wi]];
            if (!g->open || g->min || g->anim_close ||
                (g->desktop != -1 && g->desktop != current_desktop))
                continue;
            if (mx >= g->x && mx < g->x + g->w && my >= g->y && my < g->y + g->h) {
                top = order[wi];
                break;
            }
        }
        if (top >= 0) {
            struct window *g = &wins[top];
            if (g->kind == WIN_WINCRAFT) {
                if (focused() == top) {
                    wincraft_wheel(wheel);
                    painted_once = 0;
                }
            } else if (g->kind == WIN_TERM) {
                /* Wheel over the terminal scrolls its scrollback view (issue #84). */
                shell_term_wheel(wheel);
                painted_once = 0;
            } else if (g->kind == WIN_PHOTOS) {
                photowin_wheel(wheel);
                painted_once = 0;
            } else if (g->kind == WIN_CONTACTS) {
                contactswin_wheel(wheel);
                painted_once = 0;
            } else if (g->kind == WIN_NOTE) {
                if (focused() == WIN_NOTE && keyboard_ctrl_down()) {
                    notewin_wheel(wheel);
                    painted_once = 0;
                }
            } else if (g->kind == WIN_EXPLORER) {
                explorer_wheel_inst(g->ex_inst, g->x + 1, g->y + TITLE_H, g->w - 2,
                                    g->h - TITLE_H - 1, mx, my, wheel);
                painted_once = 0;
            } else if (g->kind == WIN_PROGRAM && g->pid > 0) {
                if (prog_wheel_pid != g->pid) {
                    prog_wheel_pid = g->pid;
                    prog_wheel_pending = 0;
                }
                prog_wheel_pending += wheel;
            } else if (g->kind == WIN_PROGRAM) {
                /* Lot 11: Win32 program surfaces are owned by the shell
                 * (pid 0); hand the notch to the Win32 mouse input queue. */
                win32_wheel_push(wheel);
            }
        }
    }
    int snip_frame = snip_mode || snip_full_stage;
    if (snip_mode == 2) {
        /* Active-window capture: highlight the window under the pointer, a
         * click captures that window's outer rectangle. */
        int hx = 0, hy = 0, hw = 0, hh = 0;
        snip_hover_ok = snip_window_at(mx, my, &hx, &hy, &hw, &hh);
        if (snip_hover_ok) { snip_hx = hx; snip_hy = hy; snip_hw = hw; snip_hh = hh; }
        if (press && left) {
            snip_dragging = 1;
        } else if (press && !left) {
            int ax = 0, ay = 0, sw = 0, sh = 0;
            snip_mode = 0; snip_dragging = 0; snip_hover_ok = 0;
            if (snip_window_at(mx, my, &ax, &ay, &sw, &sh))
                snip_finish_save(ax, ay, sw, sh);
            else {
                serial_write("snipping: cancelled\n");
                klog("wm: snip cancelled");
                snip_restore_tool();
            }
            painted_once = 0;
        } else if (snip_dragging && !left) {
            int ax = 0, ay = 0, sw = 0, sh = 0;
            snip_dragging = 0; snip_mode = 0; snip_hover_ok = 0;
            if (snip_window_at(mx, my, &ax, &ay, &sw, &sh))
                snip_finish_save(ax, ay, sw, sh);
            else {
                serial_write("snipping: cancelled\n");
                klog("wm: snip cancelled");
                snip_restore_tool();
            }
            painted_once = 0;
        }
        press = 0;
        right_press = 0;
        wheel = 0;
        left = 0;
        painted_once = 0;
        snip_frame = 1;
    } else if (snip_mode) {
        if (!snip_dragging) {
            if (press && left) {
                snip_dragging = 1;
                snip_x0 = mx; snip_y0 = my;
                snip_x1 = mx; snip_y1 = my;
            } else if (press && !left) {
                snip_dragging = 1;
                snip_x0 = mx; snip_y0 = my;
                snip_x1 = mx; snip_y1 = my;
            }
        } else {
            snip_x1 = mx; snip_y1 = my;
        }
        if (snip_dragging && !left) {
            int ax = snip_x0 < snip_x1 ? snip_x0 : snip_x1;
            int ay = snip_y0 < snip_y1 ? snip_y0 : snip_y1;
            int bx = snip_x0 > snip_x1 ? snip_x0 : snip_x1;
            int by = snip_y0 > snip_y1 ? snip_y0 : snip_y1;
            if (ax < 0) ax = 0;
            if (ay < 0) ay = 0;
            if (bx > W) bx = W;
            if (by > H) by = H;
            int sw = bx - ax, sh = by - ay;
            snip_mode = 0;
            snip_dragging = 0;
            if (sw >= 4 && sh >= 4) {
                snip_finish_save(ax, ay, sw, sh);
            } else {
                serial_write("snipping: cancelled\n");
                klog("wm: snip cancelled");
                snip_restore_tool();
            }
            painted_once = 0;
        }
        press = 0;
        right_press = 0;
        wheel = 0;
        left = 0;
        painted_once = 0;
        snip_frame = 1;
    }
    if (rubber_armed) {
        if (!left) {
            rubber_armed = 0;
            painted_once = 0;
        } else {
            int dx = mx - rubber_x0;
            int dy = my - rubber_y0;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (dx >= 6 || dy >= 6) {
                rubber_armed = 0;
                rubber_active = 1;
                rubber_x1 = mx;
                rubber_y1 = my;
                serial_write("wm: rubber start ");
                serial_write_dec((uint64_t)rubber_x0);
                serial_write(",");
                serial_write_dec((uint64_t)rubber_y0);
                serial_write(" -> ");
                serial_write_dec((uint64_t)mx);
                serial_write(",");
                serial_write_dec((uint64_t)my);
                serial_write("\n");
                painted_once = 0;
            }
        }
    }
    if (rubber_active) {
        int mx = mouse_x(), my = mouse_y();
        rubber_x1 = mx; rubber_y1 = my;
        if (!left) {
            /* finalize selection */
            int rx0 = rubber_x0 < rubber_x1 ? rubber_x0 : rubber_x1;
            int ry0 = rubber_y0 < rubber_y1 ? rubber_y0 : rubber_y1;
            int rx1 = rubber_x0 > rubber_x1 ? rubber_x0 : rubber_x1;
            int ry1 = rubber_y0 > rubber_y1 ? rubber_y0 : rubber_y1;
            for (int i = 0; i < SHELL_ICON_N; i++) {
                if (icon_removed[i]) continue;
                if (icons[i].x + ICON_W > rx0 && icons[i].x < rx1 &&
                    icons[i].y + ICON_H > ry0 && icons[i].y < ry1)
                    icon_sel_multi[i] = 1;
            }
            for (int i = 0; i < desktop_file_count; i++) {
                int fx = desktop_files[i].x, fy = desktop_files[i].y;
                if (fx + ICON_W > rx0 && fx < rx1 && fy + ICON_H > ry0 && fy < ry1)
                    desktop_file_sel[i] = 1;
            }
            serial_write("wm: rubber select ");
            serial_write_dec((uint64_t)rx0);
            serial_write(",");
            serial_write_dec((uint64_t)ry0);
            serial_write(" ");
            serial_write_dec((uint64_t)(rx1 - rx0));
            serial_write("x");
            serial_write_dec((uint64_t)(ry1 - ry0));
            serial_write("\n");
            rubber_active = 0;
            painted_once = 0;
        }
        painted_once = 0;
    }

    /* Release closes whichever gesture was live. A resize logs its final
     * geometry once - and only if the size actually changed, so a stray grab
     * with no move is silent. A drag that ends on a screen edge snaps. */
    /* Promote an armed drag to a live one once the cursor actually moves while
     * the button is held; drop it silently if the button came up without a
     * move, so a click stays a click. */
    if (drag_armed) {
        if (!left) {
            drag_armed = 0;
            drag_win = -1;
            drag_was_max = 0;
        } else if (mx != drag_arm_x || my != drag_arm_y) {
            dragging = 1;
            drag_armed = 0;
            if (drag_was_max && drag_win >= 0) {
                /* Dragging a maximised title restores it first, the way
                 * Windows does, and the same drag can then snap it again. */
                struct window *dw = &wins[drag_win];
                int rw = dw->rw, rh = dw->rh;
                if (rw < MIN_W) rw = MIN_W;
                if (rh < MIN_H) rh = MIN_H;
                dw->max = 0;
                dw->snap = SNAP_NONE;
                dw->w = rw;
                dw->h = rh;
                /* Restore under the cursor: keep the same relative horizontal
                 * position in the restored width, and the same title-bar grip
                 * vertically, as Windows does when a maximised window is
                 * dragged off the top of the screen. */
                int relx = drag_grab_x * rw / drag_grab_w;
                int gy = drag_grab_y;
                if (gy < 0) gy = 0;
                if (gy > TITLE_H - 1) gy = TITLE_H / 2;
                dw->x = drag_arm_x - relx;
                dw->y = drag_arm_y - gy;
                clamp_to_desktop(dw, W, H);
                grab_dx = drag_arm_x - dw->x;
                grab_dy = drag_arm_y - dw->y;
                drag_restore = 0;
                drag_was_max = 0;
                serial_write("wm: drag restore under cursor x=");
                serial_write_dec((uint64_t)dw->x);
                serial_write(" y=");
                serial_write_dec((uint64_t)dw->y);
                serial_write(" w=");
                serial_write_dec((uint64_t)dw->w);
                serial_write(" h=");
                serial_write_dec((uint64_t)dw->h);
                serial_write("\n");
                serial_write("wm: window restored\n");
                serial_write("wm: title rect ");
                serial_write_dec((uint64_t)dw->x);
                serial_write(",");
                serial_write_dec((uint64_t)dw->y);
                serial_write(",");
                serial_write_dec((uint64_t)dw->w);
                serial_write(",");
                serial_write_dec((uint64_t)dw->h);
                serial_write("\n");
            }
            drag_was_max = 0;
        }
    }
    /* Desktop icon drag promotion. */
    if (icon_drag_armed) {
        if (!left) {
            icon_drag_armed = 0;
            icon_drag_idx = -1;
        } else if (mx != icon_drag_arm_x || my != icon_drag_arm_y) {
            for (int k = 0; k < SHELL_ICON_N; k++) {
                icon_orig_x[k] = icons[k].x;
                icon_orig_y[k] = icons[k].y;
            }
            icon_dragging = 1;
            icon_drag_armed = 0;
        }
    }
    /* Desktop file drag promotion. */
    if (desktop_file_drag_armed) {
        if (!left) {
            desktop_file_drag_armed = 0;
            desktop_file_drag_idx = -1;
        } else if (mx != desktop_file_drag_arm_x || my != desktop_file_drag_arm_y) {
            for (int k = 0; k < desktop_file_count; k++) {
                desktop_file_drag_orig_x[k] = desktop_files[k].x;
                desktop_file_drag_orig_y[k] = desktop_files[k].y;
            }
            desktop_file_dragging = 1;
            desktop_file_drag_armed = 0;
        }
    }
    /* Explorer file drag promotion and release. */
    {
        int edx = 0, edy = 0;
        int armed_any = 0;
        int cur_inst = 0;
        for (int wi = 0; wi < 2; wi++) {
            if (explorer_dnd_active_inst(wi)) { cur_inst = wi; break; }
        }
        for (int wi = 0; wi < 2 && !armed_any; wi++) {
            int wid = wi ? WIN_EXPLORER2 : WIN_EXPLORER;
            if (!wins[wid].open || wins[wid].min) continue;
            if (explorer_dnd_armed_inst(wi, &edx, &edy)) {
                armed_any = 1; cur_inst = wi;
            }
        }
        dnd_src_inst = cur_inst;
        if (armed_any) {
            if (!left) {
                explorer_dnd_cancel_inst(dnd_src_inst);
            } else {
                int adx = mx - edx; if (adx < 0) adx = -adx;
                int ady = my - edy; if (ady < 0) ady = -ady;
                if (adx > 6 || ady > 6) {
                    explorer_dnd_start_inst(dnd_src_inst);
                    painted_once = 0;
                }
            }
        }
        if (explorer_dnd_active_inst(dnd_src_inst) && !left) {
            dnd_finish_explorer_drag(mx, my);
            painted_once = 0;
        }
    }
    if (desktop_file_dragging && left && desktop_file_drag_idx >= 0) {
        /* The ghost follows the pointer, the real icon stays put until drop. */
        painted_once = 0;
    }
    if (desktop_file_dragging && !left && desktop_file_drag_idx >= 0) {
        int idx = desktop_file_drag_idx;
        dnd_finish_file_drag(idx, mx, my, W, H);
        desktop_file_dragging = 0;
        desktop_file_drag_idx = -1;
        painted_once = 0;
    }
    if (icon_dragging && left && icon_drag_idx >= 0) {
        /* The ghost follows the pointer; positions are applied on release. */
        painted_once = 0;
    }
    if (tb_press_pending) {
        if (left) {
            int tdx = mx - tb_press_start_x;
            if (tdx < 0) tdx = -tdx;
            if (tdx > 6) {
                if (!tb_dragging) {
                    tb_dragging = 1;
                    serial_write("wm: taskbar drag start ");
                    serial_write(tb_drag_key);
                    serial_write("\n");
                }
                tb_drag_update(mx, W);
                painted_once = 0;
            }
        } else {
            if (tb_dragging) tb_finish_drag();
            else if (tb_press_id >= 0 || tb_press_id >= WIN_TOTAL) tb_activate_id(tb_press_id);
            tb_press_pending = 0;
            tb_dragging = 0;
            tb_drag_index = -1;
            tb_drop_index = -1;
            tb_drag_key[0] = '\0';
            painted_once = 0;
        }
    }
    int snap_now = 0;
    if (!left && (dragging || resizing)) {
        if (resizing && resize_changed) {
            klog("wm: window resized %dx%d",
                 wins[resize_win].w, wins[resize_win].h);
            serial_write("wm: resize end w=");
            serial_write_dec((uint64_t)wins[resize_win].w);
            serial_write(" h=");
            serial_write_dec((uint64_t)wins[resize_win].h);
            serial_write(" x=");
            serial_write_dec((uint64_t)wins[resize_win].x);
            serial_write(" y=");
            serial_write_dec((uint64_t)wins[resize_win].y);
            serial_write("\n");
        }
        if (dragging && !resizing) {
            int zone = zone_at(mx, my, W, H);
            snap_now = try_snap(drag_win, mx, my, W, H);
            if (zone == 0 && drag_restore) {
                struct window *dw = &wins[drag_win];
                dw->x = dw->rx; dw->y = dw->ry; dw->w = dw->rw; dw->h = dw->rh;
                clamp_to_desktop(dw, W, H);
                dw->snap = SNAP_NONE;
                dw->max = 0;
                serial_write("wm: window restored\n");
                serial_write("wm: title rect ");
                serial_write_dec((uint64_t)dw->x);
                serial_write(",");
                serial_write_dec((uint64_t)dw->y);
                serial_write(",");
                serial_write_dec((uint64_t)dw->w);
                serial_write(",");
                serial_write_dec((uint64_t)dw->h);
                serial_write("\n");
                snap_now = 1;
            }
            drag_restore = 0;
            struct window *mw = &wins[drag_win];
            serial_write("wm: window moved x=");
            serial_write_dec((uint64_t)mw->x);
            serial_write(" y=");
            serial_write_dec((uint64_t)mw->y);
            serial_write(" w=");
            serial_write_dec((uint64_t)mw->w);
            serial_write(" h=");
            serial_write_dec((uint64_t)mw->h);
            serial_write("\n");
        }
        /* Drag-and-drop: if a file was being dragged, open it in the target app */
        if (drag_file_active) {
            drag_file_active = 0;
            /* Find which window is under the cursor */
            int target = -1;
            for (int i = WIN_TOTAL - 1; i >= 0; i--) {
                struct window *tw = &wins[i];
                if (!tw->open || tw->min || (tw->desktop != -1 && tw->desktop != current_desktop)) continue;
                if (mx >= tw->x && mx < tw->x + tw->w && my >= tw->y && my < tw->y + tw->h) {
                    target = i;
                    break;
                }
            }
            if (target == WIN_NOTE) {
                desktop_open_note(drag_file);
                klog("wm: dnd open note %s", drag_file);
            } else if (target == WIN_PAINT) {
                /* Paint doesn't have open_note; use shell */
                char cmd[160]; int ci = 0;
                const char *v = "paint"; while (*v) cmd[ci++] = *v++;
                cmd[ci] = 0;
                shell_exec_line(cmd);
                klog("wm: dnd open paint %s", drag_file);
            } else if (target == -1 || target == 0) {
                /* Desktop: log the drop */
                klog("wm: dnd drop on desktop %s", drag_file);
            }
            drag_file[0] = 0;
        }
        dragging = 0;
        resizing = 0;
        resize_mask = 0;
        resize_changed = 0;
        desktop_persist_windows();
    }
    /* Taskbar tooltip hover tracking: name and state of the hovered button
     * (window or pinned app), one preview card per window of a group. */
    {
        int hid = -1;
        int hcount = 0;
        int happ = -1;
        int hids[WIN_TOTAL];
        if (!tb_ctx_open && my >= H - TASKBAR_H) {
            int t = task_button_at(mx, my, W, H);
            if (t >= 0 && t < WIN_TOTAL && wins[t].open) {
                hid = t;
                hcount = task_group_of(t, hids, WIN_TOTAL);
                if (hcount <= 0) { hcount = 1; hids[0] = t; }
                if (hcount > 1) {
                    for (int gi = 0; gi < hcount; gi++)
                        if (hids[gi] == focused()) { hid = hids[gi]; break; }
                }
            } else if (t >= WIN_TOTAL && t < WIN_TOTAL + tb_app_pin_n) {
                happ = t - WIN_TOTAL;
            }
        } else if (!tb_ctx_open && tb_thumb_open) {
            int ci = 0;
            if (tb_card_at(mx, my, W, H, &ci)) {
                hid = tb_thumb_id;
                hcount = tb_tip_count;
                happ = tb_tip_app;
            }
        }
        if (hid != tb_thumb_id || happ != tb_tip_app) {
            if (tb_thumb_open) {
                tb_thumb_open = 0;
                painted_once = 0;
                serial_write("wm: thumbnail hide\n");
                serial_write("wm: tasktip hide\n");
            }
            tb_thumb_id = hid;
            tb_tip_app = happ;
            tb_thumb_tick = timer_ticks();
        } else if ((hid >= 0 || happ >= 0) && !tb_thumb_open && (timer_ticks() - tb_thumb_tick) > 15) {
            tb_thumb_open = 1;
            tb_preview_tick = timer_ticks();
            tb_thumb_x = mx;
            tb_thumb_y = H - TASKBAR_H - 8 - TB_CARD_H;
            if (tb_thumb_y < 4) tb_thumb_y = 4;
            tb_tip_count = happ >= 0 ? 0 : hcount;
            int ti = 0;
            if (happ >= 0) {
                tb_thumb_win = -1;
                tb_cards_n = 0;
                const char *src = tb_app_title(tb_app_pins[happ]);
                while (src[ti] && ti < 62) { tb_tip_title[ti] = src[ti]; ti++; }
                tb_tip_title[ti] = '\0';
                const char *st = tr("epingle - ferme");
                int si = 0;
                while (st[si] && si < 31) { tb_tip_state[si] = st[si]; si++; }
                tb_tip_state[si] = '\0';
                serial_write("wm: tasktip state pinned closed\n");
            } else {
                tb_thumb_win = hid;
                int cn = hcount > 1 ? hcount : 1;
                if (cn > TB_GRP_MAX) cn = TB_GRP_MAX;
                tb_cards_n = cn;
                for (int ci = 0; ci < cn; ci++) {
                    tb_card_ids[ci] = hcount > 1 ? hids[ci] : hid;
                    tb_grp_ready[ci] = 0;
                }
                if (cn <= 1) {
                    tb_render_preview(tb_card_ids[0]);
                } else {
                    tb_render_group_cards(1);
                    serial_write("wm: thumbnail group ");
                    serial_write_dec((uint64_t)hcount);
                    serial_write(" ");
                    serial_write(wins[tb_card_ids[0]].title ? wins[tb_card_ids[0]].title : "");
                    serial_write("\n");
                }
                const char *src = wins[hid].title ? wins[hid].title : "";
                while (src[ti] && ti < 62) { tb_tip_title[ti] = src[ti]; ti++; }
                tb_tip_title[ti] = '\0';
                const char *st = focused() == hid ? tr("actif") : tr("ouvert");
                int si = 0;
                while (st[si] && si < 31) { tb_tip_state[si] = st[si]; si++; }
                tb_tip_state[si] = '\0';
                serial_write("wm: tasktip state ");
                serial_write(focused() == hid ? "active\n" : "open\n");
            }
            painted_once = 0;
            serial_write("wm: tasktip show ");
            serial_write(tb_tip_title);
            serial_write("\n");
            if (hcount > 1) {
                serial_write("wm: tasktip group ");
                serial_write_dec((uint64_t)hcount);
                serial_write(" ");
                serial_write(tb_tip_title);
                serial_write("\n");
            }
            serial_write("wm: thumbnail show ");
            serial_write(tb_tip_title);
            serial_write("\n");
        }
        if (tb_thumb_open && tb_tip_app < 0 && (timer_ticks() - tb_preview_tick) > 30) {
            tb_preview_tick = timer_ticks();
            tb_refresh_previews();
        }
        if (hid < 0 && happ < 0 && tb_thumb_open) {
            tb_thumb_open = 0;
            tb_thumb_id = -1;
            tb_tip_app = -1;
            tb_cards_n = 0;
            painted_once = 0;
            serial_write("wm: thumbnail hide\n");
            serial_write("wm: tasktip hide\n");
        }
    }

    /* Snap layouts: hovering the maximise button of a window for a short
     * while opens a popup of snap zones. */
    {
        int hover_win = -1;
        if (!snap_layout_open && settings_mt_snap()) {
            for (int i = WIN_TOTAL - 1; i >= 0; i--) {
                if (!wins[i].open || wins[i].min || wins[i].frameless) continue;
                if (title_button_at(&wins[i], mx, my) == BTN_MAX) {
                    hover_win = i;
                    break;
                }
            }
        }
        if (hover_win >= 0) {
            if (snap_layout_hover_win != hover_win) {
                snap_layout_hover_win = hover_win;
                snap_layout_hover_tick = timer_ticks();
            } else if (!snap_layout_open && (timer_ticks() - snap_layout_hover_tick) > 12) {
                snap_layout_open = 1;
                snap_layout_pinned = 0;
                snap_layout_place(hover_win, W, H);
                serial_write("wm: snap layout open\n");
            }
        } else {
            snap_layout_hover_win = -1;
            if (snap_layout_open && !snap_layout_pinned) {
                /* close if mouse not over popup (a keyboard Win+Z popup stays) */
                if (mx < snap_layout_x || mx >= snap_layout_x + SNAP_LAYOUT_W ||
                    my < snap_layout_y || my >= snap_layout_y + SNAP_LAYOUT_H) {
                    snap_layout_open = 0;
                    snap_layout_win = -1;
                }
            }
        }
    }

    /* Desktop icon drag release: apply the delta from the original positions,
     * clamp to the desktop area, snap the grabbed icon to 8px, save layout. */
    if (icon_dragging && !left && icon_drag_idx >= 0) {
        int i = icon_drag_idx;
        int nx = mx - icon_drag_off_x;
        int ny = my - icon_drag_off_y;
        int dx = nx - icon_orig_x[i];
        int dy = ny - icon_orig_y[i];
        int maxx = W - ICON_W;
        int maxy = H - TASKBAR_H - ICON_H;
        if (maxx < 0) maxx = 0;
        if (maxy < 0) maxy = 0;
        for (int k = 0; k < SHELL_ICON_N; k++) {
            if (icon_removed[k] || !icon_sel_multi[k]) continue;
            int tx = icon_orig_x[k] + dx;
            int ty = icon_orig_y[k] + dy;
            if (tx < 0) tx = 0;
            if (ty < 0) ty = 0;
            if (tx > maxx) tx = maxx;
            if (ty > maxy) ty = maxy;
            /* Grid snap for every icon in the dragged selection. */
            icons[k].x = (tx / 8) * 8;
            icons[k].y = (ty / 8) * 8;
        }
        serial_write("wm: desktop icon moved x=");
        serial_write_dec((uint64_t)icons[i].x);
        serial_write(" y=");
        serial_write_dec((uint64_t)icons[i].y);
        serial_write("\n");
        desktop_persist_layout();
        icon_dragging = 0;
        icon_drag_idx = -1;
        icon_drag_init = 0;
    } else if (explorer_dnd_active_inst(dnd_src_inst) && left) {
        painted_once = 0;
    }

    int paint_changed = 0;
    int wc_changed = 0;
    int top_at_mouse = -1;
    for (int i = WIN_TOTAL - 1; i >= 0; i--) {
        int id = order[i];
        struct window *tw = &wins[id];
        if (!tw->open || tw->min || (tw->desktop != -1 && tw->desktop != current_desktop)) continue;
        if (mx >= tw->x && mx < tw->x + tw->w && my >= tw->y && my < tw->y + tw->h) {
            top_at_mouse = id;
            break;
        }
    }
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *pw = &wins[i];
        if (pw->open && !pw->min && pw->kind == WIN_PAINT &&
            (top_at_mouse == i || (focused() == i && paint_capturing()))) {
            paint_changed |= paint_frame(mx, my, left, pw->x + 1, pw->y + TITLE_H,
                                         pw->w - 2, pw->h - TITLE_H - 1);
            if (!paint_active()) close_window(i);
        }
    }
    for (int wi = 0; wi < WIN_TOTAL; wi++) {
        struct window *cw = &wins[wi];
        if (!cw->open || cw->min || cw->kind != WIN_WINCRAFT) continue;
        int cl = cw->fullscreen ? cw->x : cw->x + 1;
        int ct = cw->fullscreen ? cw->y : cw->y + TITLE_H;
        int cww = cw->fullscreen ? cw->w : cw->w - 2;
        int chh = cw->fullscreen ? cw->h : cw->h - TITLE_H - 1;
        wc_changed |= wincraft_frame(mx, my, left, mouse_right(), focused() == wi,
                                     cl, ct, cww, chh);
        if (wincraft_take_quit()) { close_window(wi); wc_changed = 1; }
    }
    int doom_focus = 0;
    for (int wi = 0; wi < WIN_TOTAL; wi++) {
        struct window *dw = &wins[wi];
        if (!dw->open || dw->min || dw->kind != WIN_DOOM) continue;
        if (dw->desktop != -1 && dw->desktop != current_desktop) continue;
        if (focused() != wi) continue;      /* pauses when not focused, keeps the raw keys for others */
        if (!game_mouse_capture) {
            game_mouse_capture = 1;
            mouse_capture(1);
            mouse_warp(W / 2, H / 2);
            int ddx = 0, ddy = 0;
            mouse_take_delta(&ddx, &ddy);
            serial_write("wm: doom mouse capture on\n");
            serial_write("wm: doom mouse recenter x=");
            serial_write_dec((uint64_t)mouse_x());
            serial_write(" y=");
            serial_write_dec((uint64_t)mouse_y());
            serial_write("\n");
        }
        wc_changed = 1;
        doom_frame();
        if (doom_take_quit()) {
            close_window(wi);
        } else {
            doom_focus = 1;
            if (game_mouse_capture)
                mouse_warp(W / 2, H / 2);   /* recentre after reading deltas */
        }
    }
    if (!doom_focus && game_mouse_capture) {
        game_mouse_capture = 0;
        mouse_capture(0);
        serial_write("wm: doom mouse capture off\n");
    }
    for (int wi = 0; wi < WIN_TOTAL; wi++) {
        struct window *tw = &wins[wi];
        if (!tw->open || tw->min || tw->kind != WIN_TETRIS) continue;
        if (tw->desktop != -1 && tw->desktop != current_desktop) continue;
        if (focused() == wi) tetris_frame();
        wc_changed = 1;
    }
    if (taskmgr_active()) {
        taskmgr_frame(mx, my, left);
        /* The lone-Esc timeout inside taskmgr_frame() flips it inactive from
         * here rather than from the key handler, so close its window on this
         * same frame or it would stay focused and swallow the next keystrokes. */
        if (!taskmgr_active() && wins[WIN_TASKMGR].open)
            close_window(WIN_TASKMGR);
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
        int mnw = (w->kind == WIN_TASKMGR) ? TASKMGR_MIN_W : MIN_W;
        int mnh = (w->kind == WIN_TASKMGR) ? TASKMGR_MIN_H : MIN_H;
        if (nw < mnw) { if (resize_mask & RS_LEFT) nx = right - mnw; nw = mnw; }
        if (nh < mnh) { if (resize_mask & RS_TOP)  ny = bottom - mnh; nh = mnh; }
        /* the grabbed top/left edge cannot pass the screen origin */
        if (nx < 0) nx = 0;
        if (ny < 0) ny = 0;
        if (resize_mask & RS_LEFT)  nw = right - nx;   /* recompute vs fixed edge */
        if (resize_mask & RS_TOP)   nh = bottom - ny;
        /* clamp to the desktop, then re-assert the floor */
        if (nx + nw > W)                nw = W - nx;
        if (ny + nh > H - TASKBAR_H)    nh = H - TASKBAR_H - ny;
        if (nw < mnw) nw = mnw;
        if (nh < mnh) nh = mnh;
        if (nx != w->x || ny != w->y || nw != w->w || nh != w->h) {
            w->x = nx; w->y = ny; w->w = nw; w->h = nh;
            resize_changed = 1;
        }
    }

    if (press) {
        if (fileclip_modal()) {
            fileclip_click(mx, my, W, H);
            painted_once = 0;
        } else if (login_active) {
            login_press(mx, my, W, H);
        } else if (!install_active) {
            handle_press(mx, my, W, H);
        }
    }
    if (right_press && right_owned && !login_active && !fileclip_modal()) {
        int fi = focused();
        if (fi >= 0 && wins[fi].open && !wins[fi].min && wins[fi].kind == WIN_WINCRAFT) {
            struct window *cw = &wins[fi];
            int cl = cw->fullscreen ? cw->x : cw->x + 1;
            int ct = cw->fullscreen ? cw->y : cw->y + TITLE_H;
            int cww = cw->fullscreen ? cw->w : cw->w - 2;
            int chh = cw->fullscreen ? cw->h : cw->h - TITLE_H - 1;
            wincraft_click(mx, my, 2, cl, ct, cww, chh);
            painted_once = 0;
        }
    }
    if (right_press && !right_owned && !login_active && !fileclip_modal())
        handle_right_press(mx, my, W, H);
    if (wins[WIN_TERM].open && !wins[WIN_TERM].min && shell_term_split_open()) {
        struct window *tw = &wins[WIN_TERM];
        if (shell_term_split_mouse(mx, tw->x + 14, tw->w - 28, left))
            painted_once = 0;
    }
    shell_sel_tick(left, mx, my);
    {
        struct window *wp = &wins[WIN_PHOTOS];
        if (wp->open && !wp->min && !wp->fullscreen) {
            int pfy = TITLE_H;
            if (left)
                photowin_drag(mx, my, wp->x + 1, wp->y + pfy, wp->w - 2,
                              wp->h - pfy - 1);
            else
                photowin_release(mx, my, wp->x + 1, wp->y + pfy, wp->w - 2,
                                 wp->h - pfy - 1);
        }
    }

    /* After the press, because the click is what starts a menu or a window
     * transition: this frame must already know it is structural. */
    int anim = anim_live();
    int photo_tick = photowin_tick();
    int media_tick = mediawin_tick();
    int weather_tick = weatherwin_tick();
    int widget_tick = widgets_weather_tick();
    int rec_tick = recorder_tick();
    int snip_tick = snipwin_tick();
    int cal_tick = calendarwin_tick();
    int todo_tick = todowin_tick();
    int clock_tick = clockwin_tick();
    int camera_tick = camerawin_tick();
    int phone_tick = phonewin_tick();
    settings_tick();

    /* Two kinds of structural frame, kept apart on purpose. An event frame is
     * a click, a drag, the menu opening, the terminal or a program writing:
     * those are the frames the damage tests measure. A motion frame is the
     * wallpaper drifting or a transition playing, and it is only painted when
     * no event asked for the frame, so its full-screen cost can never be
     * credited to - or hidden behind - a program's output. When both are due,
     * the event wins this tick and the motion is painted on the next one. */
    int structural = press || right_press || clock_ctx_open || dragging || resizing || snap_now
                  || paint_changed || photo_tick || media_tick || weather_tick || widget_tick || rec_tick || snip_tick || cal_tick || todo_tick || clock_tick || camera_tick || phone_tick
                  || (startmenu_is_open() != prev_menu_open)
                  || (qs_open != prev_qs_open)
                  || (tray_hidden_open != prev_tray_hidden_open)
                  || (tv_open != prev_tv_open)
                  || (power_open != prev_power_open)
                  || (cal_open != prev_cal_open)
                  || (run_open != prev_run_open)
                  || (ctx_open != prev_ctx_open)
                  || sw_open || prev_sw_open || snip_frame
                  || !gfx_has_backbuffer();
    /* Output is partial damage, not structure: a program or the terminal
     * writing must keep repainting only its own rect. It still stops motion
     * from turning that frame into a whole-screen one, so the next idle tick
     * paints the drift or the transition instead. */
    int output_dirty = shell_dirty() || shell_program_dirty_any() || wc_changed;
    motion = (phase_now != wall_painted_phase || anim)
          && !structural && !output_dirty && painted_once;
    if (!motion)
        phase = wall_painted_phase;    /* draw the picture where it already is */
    ambient = motion && phase_now != wall_painted_phase && !anim;
    int anim_frame = motion && anim;

    /* Border under the pointer now that drag/resize/press may have moved a
     * window's edges. Say so only on a change, so hovering a border does not
     * spam the log, and keep the arrow while the start menu covers the click. */
    int cur_mask = (startmenu_is_open() || qs_open || power_open ||
                    cal_open || run_open || ctx_open) ? RS_NONE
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
    int glass_open = 0;
    if (!gfx_contrast_on()) {
        for (int i = 0; i < WIN_TOTAL; i++) {
            struct window *gw = &wins[i];
            if (gw->open && !gw->min && !gw->fullscreen && !gw->frameless &&
                (gw->desktop == -1 || gw->desktop == current_desktop)) {
                glass_open = 1;
                break;
            }
        }
    }
    int tm_repaint = (wins[WIN_TASKMGR].open && !wins[WIN_TASKMGR].min) ? taskmgr_dirty_take() : 0;
    int full = !painted_once || structural || motion || login_active || magnify_zoom > 100 ||
               uac_open || install_active || glass_open;

    dmg_n = 0;
    dmg_overflow = 0;
    if (!full) {
        dmg_x0 = dmg_y0 = 1 << 30;
        dmg_x1 = dmg_y1 = 0;
        dmg_add(W, H, mx, my, CURSOR_W, CURSOR_H);
        if (prev_mx >= 0)
            dmg_add(W, H, prev_mx, prev_my, CURSOR_W, CURSOR_H);
        if (tm_repaint) {
            struct window *tw = &wins[WIN_TASKMGR];
            dmg_add(W, H, tw->x + 1, tw->y + TITLE_H, tw->w - 2, tw->h - TITLE_H - 1);
        }

        /* A title-bar button lights on hover, so when the pointer is in (or has
         * just left) a window's title strip, that strip is damaged too - the
         * hover highlight would otherwise paint over a stale button. */
        for (int i = 0; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (!w->open || w->min || (w->desktop != -1 && w->desktop != current_desktop))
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
            if (chrono_running && timer_ticks() - chrono_last_paint >= 5) {
                int cx, cy;
                chrono_last_paint = timer_ticks();
                cal_rect(W, H, &cx, &cy);
                dmg_add(W, H, cx + 8, cy + AL_SHIFT + 194, CAL_W - 16, 100);
                dmg_add(W, H, W - 94, H - TASKBAR_H + 8, 30, 32);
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
        if (quicklink_open) {
            int qlx, qly, qlw, qlh;
            quicklink_rect(W, H, &qlx, &qly, &qlw, &qlh);
            dmg_add(W, H, qlx, qly, qlw, qlh);
        }
        if (power_screen)
            dmg_add(W, H, 0, 0, W, H);
        if (qs_open) {
            int qx, qy;
            qs_rect(W, H, &qx, &qy);
            dmg_add(W, H, qx, qy, QS_W, QS_H);
        }
        if (tray_hidden_open) {
            int ids[12];
            int n = 1 + tray_app_ids(ids, 12);
            int hx, hy, hw, hh;
            tray_hidden_rect(W, H, n, &hx, &hy, &hw, &hh);
            dmg_add(W, H, hx, hy, hw, hh);
        }
        if (mixer_open) {
            int mx0, my0, mh0;
            mixer_rect(W, H, &mx0, &my0, &mh0);
            dmg_add(W, H, mx0, my0, MIXER_W, mh0);
        }
        if (power_open) {
            int px, py;
            power_rect(W, H, &px, &py);
            dmg_add(W, H, px, py, POWER_W, POWER_H);
        }

        /* Each program window whose own surface gained output since the last
         * paint. This is the whole point of the release: a running program used
         * to force a full-screen flip, and now it dirties only its window's rect
         * - the clipped recompose redraws the layer stack over that box, so a
         * window partly hidden behind another is still composited correctly. A
         * minimized window is skipped (nothing visible changed; its restore is a
         * click, which repaints full), and a maximized one damages the desktop. */
        for (int i = WIN_FIXED; i < WIN_TOTAL; i++) {
            struct window *w = &wins[i];
            if (!w->open || w->min || w->kind != WIN_PROGRAM ||
                !shell_program_dirty_slot(w->slot))
                continue;
            /* A picture patch (browser scroll, video) damages only the
             * rectangles the program actually changed, mapped from raster
             * pixels to the window body. Text output has no rectangles and
             * still damages the whole window, as before. */
            int dr[8 * 4];
            int nr = shell_program_damage_rects(w->slot, dr, 8);
            int cx, cy, cw, ch;
            program_content_rect(w, &cx, &cy, &cw, &ch);
            int added = 0;
            for (int k = 0; k < nr; k++) {
                int ox, oy, ow, oh;
                if (shell_program_map_rect(w->slot, cx, cy, cw, ch, w->fullscreen,
                                           dr[k * 4], dr[k * 4 + 1], dr[k * 4 + 2], dr[k * 4 + 3],
                                           &ox, &oy, &ow, &oh)) {
                    dmg_add(W, H, ox, oy, ow, oh);
                    added = 1;
                }
            }
            if (!added)
                dmg_add(W, H, w->x, w->y, w->w, w->h);
        }
        /* WinCraft redraws its own window every frame: damage just that rect,
         * so a running game keeps the wallpaper and the rest of the screen
         * untouched instead of forcing a whole-desktop recompose. */
        if (wc_changed) {
            for (int i = 0; i < WIN_TOTAL; i++) {
                struct window *w = &wins[i];
                if (w->open && !w->min && (w->kind == WIN_WINCRAFT || w->kind == WIN_DOOM ||
                                          w->kind == WIN_TETRIS || w->kind == WIN_SOLITAIRE) &&
                    (w->desktop == -1 || w->desktop == current_desktop))
                    dmg_add(W, H, w->x, w->y, w->w, w->h);
            }
        }

        gfx_reset_clip();
    } else {
        gfx_reset_clip();
    }

    /* Recompose the whole layer stack, clipped per damage rectangle: the
     * primitives only write pixels inside the current box, so a small patch
     * (browser scroll strip, cursor band) recomposes and flips only that box
     * instead of the union of every rectangle. A full frame or an overflow
     * box is one pass over the whole screen. */
    int partial_comp = !full;
    /* One scene pass per frame, clipped to the damage box. Replaying the whole
     * layer stack once per damage rect cost more fixed work than the pixels it
     * saved (a scroll writes a thin strip plus the scrollbar, several boxes);
     * the flip below still pushes each rectangle on its own. */
    int ncomp = 1;
    uint64_t area = 0;
    int n = 0;
    for (int ci = 0; ci < ncomp; ci++) {
        if (!partial_comp) {
            gfx_reset_clip();
        } else {
            gfx_set_clip(dmg_x0, dmg_y0, dmg_x1 - dmg_x0, dmg_y1 - dmg_y0);
        }
    /* Recompose the whole layer stack, but clipped: the primitives only write
     * pixels inside the box above, so this is cheap for a cursor move and exact
     * for a full repaint, and it recomputes the scene *over* wherever the cursor
     * used to be, so no trail survives. */
    draw_wallpaper(W, H, phase);
    { static int m; if (!m) { m = 1; perf_mark("wallblit"); } }
    for (int i = 0; i < (int)(sizeof icons / sizeof icons[0]); i++) {
        if (icon_removed[i])
            continue;
        if (sel_icon == i || icon_sel_multi[i]) {
            gfx_fill(icons[i].x - 4, icons[i].y - 4, ICON_W + 8, ICON_H + 8, gfx_rgb(0x00, 0x78, 0xD4));
            gfx_blend_rect(icons[i].x - 4, icons[i].y - 4, ICON_W + 8, ICON_H + 8, gfx_rgb(0x00, 0x78, 0xD4), 80);
        }
        draw_icon(icons[i].x, icon_show_label(i), icons[i].win, icons[i].y, icons[i].link);
        if (icon_renaming && icon_rename_idx == i) {
            int fx = icons[i].x - 4;
            int fy = icons[i].y + ICON_H + 2;
            gfx_round_rect(fx, fy, ICON_W + 8, 18, 3, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(fx, fy, ICON_W + 8, 18, gfx_rgb(0x00, 0x78, 0xD4));
            gfx_text_ui(fx + 4, fy + 2, icon_rename_buf, gfx_rgb(0x00, 0x00, 0x00));
            gfx_fill(fx + 4 + gfx_text_ui_width(icon_rename_buf), fy + 2, 1, 14, gfx_rgb(0x00, 0x78, 0xD4));
        }
    }
    /* Desktop files from /Bureau */
    for (int i = 0; i < desktop_file_count; i++) {
        int fx = desktop_files[i].x;
        int fy = desktop_files[i].y;
        if (desktop_file_sel[i]) {
            gfx_blend_rect(fx - 4, fy - 4, ICON_W + 8, ICON_H + 8, gfx_rgb(0x00,0x78,0xD4), 80);
        }
        int isz = (desktop_icon_size == 0) ? 32 : (desktop_icon_size == 2) ? 56 : 44;
        char fpath[96];
        int fp = 0;
        const char *pref = "/Bureau/";
        for (int q = 0; pref[q]; q++) fpath[fp++] = pref[q];
        for (int q = 0; desktop_files[i].name[q] && fp < 94; q++) fpath[fp++] = desktop_files[i].name[q];
        fpath[fp] = '\0';
        int drew_thumb = 0;
        if (!desktop_files[i].is_dir && desk_is_image_name(desktop_files[i].name)) {
            uint64_t mt = vfs_mtime(fpath);
            int slot = desk_thumb_get(fpath, mt, isz);
            if (slot >= 0) {
                int tw = desk_thumb_w[slot], th = desk_thumb_h[slot];
                int dx = fx + 4 + (isz - tw) / 2;
                int dy = fy + (isz - th) / 2;
                gfx_blit_surface(desk_thumb_px[slot], dx, dy, tw, th, tw);
                drew_thumb = 1;
            }
        }
        if (!drew_thumb) {
            int ic = desktop_file_icon(desktop_files[i].name, desktop_files[i].is_dir);
            icon_draw(ic, fx + 4, fy, isz);
        }
        if (fileclip_is_cut_path(fpath)) {
            gfx_blend_rect(fx + 4, fy, 44, 44, gfx_rgb(0xFF,0xFF,0xFF), 120);
        }
        if (desktop_file_renaming && desktop_file_rename_idx == i) {
            int rx = fx - 4;
            int ry = fy + ICON_H + 2;
            gfx_round_rect(rx, ry, ICON_W + 8, 18, 3, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(rx, ry, ICON_W + 8, 18, gfx_rgb(0x00, 0x78, 0xD4));
            gfx_text_ui(rx + 4, ry + 2, desktop_file_rename_buf, gfx_rgb(0x00, 0x00, 0x00));
        } else {
            int isz = (desktop_icon_size == 0) ? 32 : (desktop_icon_size == 2) ? 56 : 44;
            int tx = fx + ICON_W / 2 - gfx_text_ui_width(desktop_files[i].name) / 2;
            int ly = fy + isz + 6;
            gfx_text_ui(tx + 1, ly + 1, desktop_files[i].name, gfx_rgb(0x00, 0x00, 0x00));
            gfx_text_ui(tx, ly, desktop_files[i].name, C_WHITE);
        }
    }

    if (rubber_active) {
        int rx0 = rubber_x0 < rubber_x1 ? rubber_x0 : rubber_x1;
        int ry0 = rubber_y0 < rubber_y1 ? rubber_y0 : rubber_y1;
        int rw = (rubber_x0 > rubber_x1 ? rubber_x0 : rubber_x1) - rx0;
        int rh = (rubber_y0 > rubber_y1 ? rubber_y0 : rubber_y1) - ry0;
        gfx_blend_rect(rx0, ry0, rw, rh, gfx_rgb(0x00,0x78,0xD4), 60);
        gfx_frame(rx0, ry0, rw, rh, gfx_rgb(0x00,0x78,0xD4));
    }
    /* The snap ghost goes under the dragged window, so it reads as a place the
     * window would fill rather than as a tint on top of it. */
    if (prev_snap_preview) {
        gfx_blend_rect(zx, zy, zw, zh, C_ACCENT, 34);
        gfx_frame(zx, zy, zw, zh, C_ACCENT);
    }

    for (int i = 0; i < WIN_TOTAL; i++) {
        if (wins[i].open && wins[i].anim_close != 0 &&
            anim_steps(wins[i].anim_close, ANIM_CLOSE_TICKS) == ANIM_STEPS)
            close_window_now(i);
    }
    int focus = focused();
    for (int i = 0; i < WIN_TOTAL; i++) {
        struct window *w = &wins[order[i]];
        if (!w->open)
            continue;
        if (w->desktop != -1 && w->desktop != current_desktop)
            continue;
        if (w->anim_close != 0) {
            int s = anim_steps(w->anim_close, ANIM_CLOSE_TICKS);
            w->paint_close_anim = s;
            int sc = ANIM_STEPS - s;
            if (sc < 1) sc = 1;
            int tw = w->w * sc / ANIM_STEPS;
            int th = w->h * sc / ANIM_STEPS;
            if (tw < 8) tw = 8;
            if (th < 8) th = 8;
            int cx = w->x + w->w / 2;
            int cy = w->y + w->h / 2;
            int tx = cx - tw / 2;
            int ty = cy - th / 2 + (H - TASKBAR_H - cy) * s / ANIM_STEPS / 3;
            struct window shown = *w;
            shown.x = tx;
            shown.y = ty;
            shown.w = tw;
            shown.h = th;
            g_draw_pos = WIN_TOTAL;
            draw_window(&shown, 0);
            continue;
        }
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
            int p = w->paint_close;
            if (p < 0) p = 0;
            if (p > ANIM_TRAVEL) p = ANIM_TRAVEL;
            int t1000 = p * 1000 / ANIM_TRAVEL;
            int tw = w->w * (1000 - t1000) / 1000;
            int th = w->h * (1000 - t1000) / 1000;
            if (tw < 8) tw = 8;
            if (th < 8) th = 8;
            int tx = w->x + (W / 2 - w->x - tw / 2) * t1000 / 1000;
            int ty = w->y + (H - TASKBAR_H - w->y - th) * t1000 / 1000;
            shown.x = tx;
            shown.y = ty;
            shown.w = tw;
            shown.h = th;
            g_draw_pos = WIN_TOTAL;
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
        g_draw_pos = 0;
        for (int oi = 0; oi < WIN_TOTAL; oi++) if (order[oi] == (int)(w - wins)) { g_draw_pos = oi; break; }
        draw_window(&shown, focus >= 0 && &wins[focus] == w);
    }
    g_draw_pos = WIN_TOTAL;

    { static int m; if (!m) { m = 1; perf_mark("winpaint"); } }
    if (!fullscreen_program_active() && !fullscreen_photo_active() &&
        !fullscreen_wincraft_active() && !fullscreen_game_active()) {
        sticky_draw(mx, my, W, H);
        draw_taskbar(W, H);
    }
    { static int m; if (!m) { m = 1; perf_mark("taskbar"); } }
    draw_widgets(W, H);
    if (tb_thumb_open) {
        if (tb_cards_n > 1) {
            for (int ci = 0; ci < tb_cards_n && ci < TB_GRP_MAX; ci++) {
                int cx, cy, cw, ch;
                tb_card_rect_at(W, H, ci, &cx, &cy, &cw, &ch);
                int id = tb_card_ids[ci];
                int hot = mx >= cx && mx < cx + cw && my >= cy && my < cy + ch;
                gfx_shadow_round(cx, cy, cw, ch, 10, 20, 7, 140);
                gfx_round_rect(cx, cy, cw, ch, 10, hot ? C_ACCENT : C_CHROME_EDGE);
                gfx_round_rect(cx + 1, cy + 1, cw - 2, ch - 2, 9, C_BODY);
                if (tb_grp_ready[ci]) {
                    gfx_blit_surface(tb_grp_px[ci], cx + 8, cy + 8, TB_GRP_TW, TB_GRP_TH, TB_GRP_TW);
                } else {
                    gfx_fill(cx + 8, cy + 8, TB_GRP_TW, TB_GRP_TH, C_TASKBAR);
                }
                gfx_frame(cx + 8, cy + 8, TB_GRP_TW, TB_GRP_TH, C_CHROME_EDGE);
                {
                    int xb = cx + cw - 30, yb = cy + 6;
                    int xhot = mx >= xb && mx < xb + 24 && my >= yb && my < yb + 24;
                    gfx_round_rect(xb, yb, 24, 24, 4, xhot ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_BODY);
                    if (!xhot) gfx_frame(xb, yb, 24, 24, C_CHROME_EDGE);
                    gfx_text_ui(xb + 8, yb + 5, "x", xhot ? C_WHITE : C_INK);
                }
                const char *ttl = (id >= 0 && id < WIN_TOTAL && wins[id].title) ? wins[id].title : "";
                gfx_text_ui_ellipsis(cx + 10, cy + TB_GRP_TH + 16, tr(ttl),
                                     cw - 20, C_INK);
                gfx_text_ui_ellipsis(cx + 10, cy + TB_GRP_TH + 34,
                                     focused() == id ? tr("actif") : tr("ouvert"),
                                     cw - 20, C_MUTED);
            }
        } else {
            int cx, cy;
            tb_card_rect(W, H, &cx, &cy);
            int is_win = tb_thumb_win >= 0 && tb_thumb_id >= 0 && tb_thumb_id < WIN_TOTAL;
            gfx_shadow_round(cx, cy, TB_CARD_W, TB_CARD_H, 10, 24, 8, 150);
            gfx_round_rect(cx, cy, TB_CARD_W, TB_CARD_H, 10, C_CHROME_EDGE);
            gfx_round_rect(cx + 1, cy + 1, TB_CARD_W - 2, TB_CARD_H - 2, 9, C_BODY);
            if (is_win) {
                if (tb_thumb_ready) {
                    gfx_blit_surface(tb_thumb_px, cx + 8, cy + 8, 244, 150, 244);
                } else {
                    gfx_fill(cx + 8, cy + 8, 244, 150, C_TASKBAR);
                }
                gfx_frame(cx + 8, cy + 8, 244, 150, C_CHROME_EDGE);
                {
                    int xb = cx + TB_CARD_W - 30, yb = cy + 6;
                    int xhot = mx >= xb && mx < xb + 24 && my >= yb && my < yb + 24;
                    gfx_round_rect(xb, yb, 24, 24, 4, xhot ? gfx_rgb(0xC4, 0x2B, 0x1C) : C_BODY);
                    if (!xhot) gfx_frame(xb, yb, 24, 24, C_CHROME_EDGE);
                    gfx_text_ui(xb + 8, yb + 5, "x", xhot ? C_WHITE : C_INK);
                }
            } else {
                gfx_fill(cx + 8, cy + 8, 244, 150, C_TASKBAR);
                gfx_frame(cx + 8, cy + 8, 244, 150, C_CHROME_EDGE);
                int ai = tb_tip_app;
                if (ai >= 0 && ai < tb_app_pin_n) {
                    gfx_blit_argb(wc_icon_pixels(window_icon_for(tb_app_pins[ai], WIN_PROGRAM), 48), 48,
                                  cx + TB_CARD_W / 2 - 24, cy + 48);
                }
                gfx_text_ui_ellipsis(cx + 10, cy + 116, tr("Application epinglee"),
                                     TB_CARD_W - 20, C_MUTED);
            }
            gfx_text_ui_ellipsis(cx + 10, cy + 166, tr(tb_tip_title),
                                 TB_CARD_W - 42 - (tb_tip_count > 1 ? 28 : 0), C_INK);
            if (tb_tip_count > 1) {
                char nb[8]; nb[0] = '('; nb[1] = (char)('0' + (tb_tip_count > 9 ? 9 : tb_tip_count)); nb[2] = ')'; nb[3] = '\0';
                gfx_text_ui(cx + TB_CARD_W - 30, cy + 166, nb, C_MUTED);
            }
            gfx_text_ui_ellipsis(cx + 10, cy + 186, tb_tip_state, TB_CARD_W - 20, C_MUTED);
        }
    }
    if (snap_layout_open && snap_layout_win >= 0 && snap_layout_win < WIN_TOTAL) {
        int x = snap_layout_x, y = snap_layout_y;
        gfx_round_rect(x, y, SNAP_LAYOUT_W, SNAP_LAYOUT_H, 8, C_WHITE);
        gfx_frame(x, y, SNAP_LAYOUT_W, SNAP_LAYOUT_H, C_CHROME_EDGE);
        gfx_text_ui_bold(x + 10, y + 8, "Dispositions", C_INK);
        int hot = snap_layout_cell_at(x, y, mx, my);
        /* 2-window template: two halves side by side. */
        gfx_text_ui(x + 12, y + 26, "2 fenetres", C_MUTED);
        {
            const char *lab2[2] = { "Gauche", "Droite" };
            for (int c = 0; c < 2; c++) {
                int zx = x + 12 + c * 98;
                int zy = y + 40;
                int on = hot == c;
                gfx_round_rect(zx, zy, 94, 50, 4, on ? C_ACCENT : C_TASKBAR);
                gfx_round_rect(zx + 1, zy + 1, 92, 48, 3, on ? C_ACCENT_DEEP : C_BODY);
                gfx_text_ui(zx + (94 - gfx_text_ui_width(lab2[c])) / 2, zy + 21,
                            lab2[c], on ? C_WHITE : C_INK);
            }
        }
        /* 4-window template: a 2x2 grid of quarters. */
        gfx_text_ui(x + 12, y + 96, "4 fenetres", C_MUTED);
        {
            const char *lab4[4] = { "HG", "HD", "BG", "BD" };
            for (int r = 0; r < 2; r++) {
                for (int c = 0; c < 2; c++) {
                    int zx = x + 12 + c * 98;
                    int zy = y + 110 + r * 40;
                    int on = hot == 2 + r * 2 + c;
                    gfx_round_rect(zx, zy, 94, 36, 4, on ? C_ACCENT : C_TASKBAR);
                    gfx_round_rect(zx + 1, zy + 1, 92, 34, 3, on ? C_ACCENT_DEEP : C_BODY);
                    gfx_text_ui(zx + (94 - gfx_text_ui_width(lab4[r*2+c])) / 2, zy + 14,
                                lab4[r*2+c], on ? C_WHITE : C_INK);
                }
            }
        }
    }
    if (clip_hist_open) {
        int x = W - 320, y = 60;
        if (x < 4) x = 4;
        int h = 40 + clip_hist_count * 30 + 34;
        if (h < 104) h = 104;
        gfx_round_rect(x, y, 300, h, 8, C_WHITE);
        gfx_frame(x, y, 300, h, C_CHROME_EDGE);
        gfx_text_ui_bold(x + 10, y + 8, "Presse-papiers - choisir pour recoller", C_INK);
        if (clip_hist_count == 0) {
            gfx_text_ui(x + 10, y + 32, "(vide)", C_MUTED);
        } else {
            for (int i = 0; i < clip_hist_count; i++) {
                int ry = y + 30 + i * 30;
                int hot = mx >= x + 6 && mx < x + 252 && my >= ry && my < ry + 26;
                gfx_round_rect(x + 6, ry, 288, 26, 4, hot ? C_HOVER : C_BODY);
                if (clip_hist_pinned[i]) gfx_fill(x + 6, ry, 3, 26, C_ACCENT);
                char buf[40];
                int bi = 0;
                for (int j = 0; j < clip_hist_len[i] && bi < 34; j++) {
                    char ch = clip_hist[i][j];
                    if (ch == '\n' || ch == '\r') ch = ' ';
                    buf[bi++] = ch;
                }
                buf[bi] = '\0';
                gfx_text_ui(x + 12, ry + 6, buf, C_INK);
                int pinx = x + 258, delx = x + 282;
                int ph = mx >= pinx && mx < pinx + 22 && my >= ry && my < ry + 26;
                int dh = mx >= delx && mx < delx + 22 && my >= ry && my < ry + 26;
                gfx_round_rect(pinx, ry + 2, 22, 22, 4, ph ? C_HOVER : C_BODY);
                if (clip_hist_pinned[i]) gfx_round_rect(pinx, ry + 2, 22, 22, 4, C_ACCENT);
                gfx_frame(pinx, ry + 2, 22, 22, C_CHROME_EDGE);
                gfx_text_ui(pinx + 7, ry + 6, "P", clip_hist_pinned[i] ? C_WHITE : C_INK);
                gfx_round_rect(delx, ry + 2, 22, 22, 4, dh ? C_HOVER : C_BODY);
                gfx_frame(delx, ry + 2, 22, 22, C_CHROME_EDGE);
                gfx_blit_icon_tint(WC_ICON_TITLE_CLOSE, 12, delx + 5, ry + 7, C_INK);
            }
        }
        {
            int by = y + h - 32;
            int hot = mx >= x + 170 && mx < x + 294 && my >= by && my < by + 26;
            int on = clip_hist_count > 0;
            gfx_round_rect(x + 170, by, 124, 26, 5, on ? (hot ? C_ACCENT : C_HOVER) : C_BODY);
            if (!on) gfx_frame(x + 170, by, 124, 26, C_CHROME_EDGE);
            const char *lbl = "Tout effacer";
            gfx_text_ui(x + 170 + (124 - gfx_text_ui_width(lbl)) / 2, by + 6, lbl,
                        on && hot ? C_WHITE : (on ? C_INK : C_MUTED));
        }
    }
    if (tb_overflow_open)
        draw_taskbar_overflow(W, H);
    if (tb_ctx_open) {
        int rid = tb_ctx_app_recent_id();
        const char *cpprog = tb_ctx_prog();
        int pinned = cpprog[0] ? desktop_taskbar_app_is_pinned(cpprog)
                               : desktop_taskbar_is_pinned(tb_ctx_id);
        int x, y;
        int mh = tb_ctx_height();
        tb_ctx_menu_rect(W, H, &x, &y);
        gfx_shadow_round(x, y, TB_CTX_W, mh, 8, 22, 7, 150);
        gfx_round_rect(x, y, TB_CTX_W, mh, 8, C_CHROME_EDGE);
        gfx_round_rect(x + 1, y + 1, TB_CTX_W - 2, mh - 2, 7, C_BODY);
        const char *title = tb_ctx_app[0] ? tb_app_title(tb_ctx_app)
                          : (tb_ctx_id >= 0 && tb_ctx_id < WIN_TOTAL) ? wins[tb_ctx_id].title : "";
        gfx_text_ui_ellipsis(x + 10, y + 7, tr(title), TB_CTX_W - 20, C_INK);
        gfx_fill(x + 6, y + TB_CTX_HDR - 2, TB_CTX_W - 12, 1, C_CHROME_EDGE);
        int ryy = y + TB_CTX_HDR + 2;
        int rowi = 0;
        if (tb_ctx_count > 1) {
            for (int k = 0; k < tb_ctx_count; k++) {
                int ry = ryy + k * TB_CTX_ROW;
                int hot = (mx >= x + 4 && mx < x + TB_CTX_W - 4 && my >= ry && my < ry + TB_CTX_ROW) ||
                          (tb_ctx_kbd && tb_ctx_sel == rowi);
                if (hot) gfx_round_rect(x + 4, ry, TB_CTX_W - 8, TB_CTX_ROW, 4, C_HOVER);
                int mid = tb_ctx_ids[k];
                const char *mt = (mid >= 0 && mid < WIN_TOTAL) ? wins[mid].title : "";
                gfx_text_ui_ellipsis(x + 18, ry + 6, tr(mt), TB_CTX_W - 28, C_INK);
                rowi++;
            }
            ryy += tb_ctx_count * TB_CTX_ROW;
            gfx_fill(x + 6, ryy - 2, TB_CTX_W - 12, 1, C_CHROME_EDGE);
        }
        int rn = tb_ctx_recent_n();
        if (rn > 0 && rid >= 0 && rid < WIN_TOTAL) {
            gfx_text_ui_bold(x + 10, ryy + 6, tr("recent_files"), C_MUTED);
            ryy += TB_CTX_ROW;
            for (int k = 0; k < rn && k < RECENT_MAX; k++) {
                int ry = ryy + k * TB_CTX_ROW;
                int hot = (mx >= x + 4 && mx < x + TB_CTX_W - 4 && my >= ry && my < ry + TB_CTX_ROW) ||
                          (tb_ctx_kbd && tb_ctx_sel == rowi);
                if (hot) gfx_round_rect(x + 4, ry, TB_CTX_W - 8, TB_CTX_ROW, 4, C_HOVER);
                const char *rnme = recent_files[rid][k];
                const char *base = rnme;
                for (const char *q = rnme; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
                gfx_text_ui_ellipsis(x + 18, ry + 6, base, TB_CTX_W - 28, C_INK);
                rowi++;
            }
            ryy += rn * TB_CTX_ROW;
            gfx_fill(x + 6, ryy - 2, TB_CTX_W - 12, 1, C_CHROME_EDGE);
        }
        const char *items[TB_CTX_ITEMS] = {
            tr("new_window"),
            pinned ? tr("unpin_taskbar") : tr("pin_taskbar"),
            tr("close_window"),
            tr("close_all_windows")
        };
        for (int i = 0; i < TB_CTX_ITEMS; i++) {
            int ry = ryy + i * TB_CTX_ROW;
            int hot = (mx >= x + 4 && mx < x + TB_CTX_W - 4 && my >= ry && my < ry + TB_CTX_ROW) ||
                      (tb_ctx_kbd && tb_ctx_sel == rowi);
            if (hot) gfx_round_rect(x + 4, ry, TB_CTX_W - 8, TB_CTX_ROW, 4, C_HOVER);
            gfx_text_ui_ellipsis(x + 10, ry + 6, items[i], TB_CTX_W - 20, C_INK);
            rowi++;
        }
    }
    if (notif_open) {
        int x = W - NOTIF_W - 8;
        int h = notif_count > 0 ? notif_count * NOTIF_ROW + 72 : 60;
        int y = H - TASKBAR_H - h - 8;
        if (y < 4) y = 4;
        gfx_round_rect(x, y, NOTIF_W, h, 8, C_WHITE);
        gfx_frame(x, y, NOTIF_W, h, C_CHROME_EDGE);
        gfx_text_ui_bold(x + 12, y + 8, tr("notifications"), C_INK);
        {
            int on = settings_dnd();
            int hotd = mx >= x + NOTIF_W - 130 && mx < x + NOTIF_W - 10 &&
                       my >= y + 5 && my < y + 27;
            gfx_round_rect(x + NOTIF_W - 130, y + 5, 120, 22, 5,
                           on ? C_ACCENT : (hotd ? C_HOVER : C_BODY));
            if (!on) gfx_frame(x + NOTIF_W - 130, y + 5, 120, 22, C_CHROME_EDGE);
            gfx_text_ui(x + NOTIF_W - 124, y + 9, tr("do_not_disturb"),
                        on ? C_WHITE : C_INK);
            int st = settings_dnd_start_h(), en = settings_dnd_end_h();
            char rb[16]; rb[0] = (char)('0' + st / 10); rb[1] = (char)('0' + st % 10);
            rb[2] = 'h'; rb[3] = '-'; rb[4] = (char)('0' + en / 10); rb[5] = (char)('0' + en % 10); rb[6] = 'h'; rb[7] = '\0';
            gfx_text_ui(x + NOTIF_W - 56, y + 24, rb, C_MUTED);
        }
        /* Date line under the title. */
        int nd, nmo, nyr;
        rtc_date(&nd, &nmo, &nyr);
        char datebuf[32];
        static const char *const months_fr[] = {"janv.", "fevr.", "mars", "avr.", "mai", "juin",
                                "juil.", "aout", "sept.", "oct.", "nov.", "dec."};
        static const char *const months_en[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const char *const *months = settings_lang() ? months_en : months_fr;
        if (nmo >= 1 && nmo <= 12) {
            int pos = 0;
            /* day */
            if (nd >= 10) datebuf[pos++] = '0' + nd / 10;
            datebuf[pos++] = '0' + nd % 10;
            datebuf[pos++] = ' ';
            const char *mn = months[nmo - 1];
            for (int k = 0; mn[k]; k++) datebuf[pos++] = mn[k];
            datebuf[pos++] = ' ';
            /* year */
            int yy = nyr % 100;
            datebuf[pos++] = '2'; datebuf[pos++] = '0';
            datebuf[pos++] = '0' + yy / 10;
            datebuf[pos++] = '0' + yy % 10;
            datebuf[pos] = '\0';
            gfx_text_ui(x + 12, y + 24, datebuf, C_MUTED);
        }
        if (notif_count == 0) {
            gfx_text_ui(x + 12, y + 44, tr("no_notifications"), C_MUTED);
        } else {
            for (int i = 0; i < notif_count; i++) {
                int ry = y + 42 + i * NOTIF_ROW;
                if (notif_icon[i] == WIN_TOTAL) {
                    gfx_blit_argb(wc_icon_pixels(WC_ICON_UPDATE, 16), 16, x + 12, ry);
                } else if (notif_icon[i] >= 0 && notif_icon[i] < WIN_TOTAL) {
                    gfx_blit_argb(wc_icon_pixels(window_icon_for(wins[notif_icon[i]].title, wins[notif_icon[i]].kind), 16), 16,
                                  x + 12, ry);
                }
                gfx_text_ui_bold(x + 32, ry, notif_title[i], C_INK);
                gfx_text_ui(x + 32, ry + 16, notif_text[i], C_MUTED);
                if (notif_time[i][0]) {
                    int tw = gfx_text_ui_width(notif_time[i]);
                    gfx_text_ui(x + NOTIF_W - 12 - tw, ry, notif_time[i], C_MUTED);
                }
                if (notif_alarm[i] >= 0) {
                    int by = ry + 12;
                    gfx_round_rect(x + 172, by, 50, 18, 4, C_ACCENT);
                    gfx_text_ui(x + 178, by + 3, "5 min", C_WHITE);
                    gfx_round_rect(x + 226, by, 56, 18, 4, C_ACCENT);
                    gfx_text_ui(x + 232, by + 3, "10 min", C_WHITE);
                }
            }
            /* Plage Ne pas deranger: debut et fin, -/+ sur chaque champ. */
            {
                int by = y + h - 28;
                char b[32];
                int bi = 0;
                int st = settings_dnd_start_h(), en = settings_dnd_end_h();
                const char *from = tr("notif_from");
                for (int k = 0; from[k] && bi < 20; k++) b[bi++] = from[k];
                b[bi++] = ' ';
                b[bi++] = (char)('0' + st / 10); b[bi++] = (char)('0' + st % 10); b[bi++] = 'h'; b[bi] = '\0';
                gfx_round_rect(x + 12, by, 80, 22, 5, C_HOVER);
                gfx_text_ui(x + 16, by + 4, "-", C_INK);
                gfx_text_ui(x + 28, by + 4, b, C_INK);
                gfx_text_ui(x + 83, by + 4, "+", C_INK);
                bi = 0;
                const char *to = tr("notif_to");
                for (int k = 0; to[k] && bi < 20; k++) b[bi++] = to[k];
                b[bi++] = ' ';
                b[bi++] = (char)('0' + en / 10); b[bi++] = (char)('0' + en % 10); b[bi++] = 'h'; b[bi] = '\0';
                gfx_round_rect(x + 96, by, 80, 22, 5, C_HOVER);
                gfx_text_ui(x + 100, by + 4, "-", C_INK);
                gfx_text_ui(x + 112, by + 4, b, C_INK);
                gfx_text_ui(x + 167, by + 4, "+", C_INK);
            }
            /* Tout effacer */
            int by = y + h - 28;
            gfx_round_rect(x + NOTIF_W - 110, by, 98, 22, 6, C_HOVER);
            gfx_text_ui(x + NOTIF_W - 100, by + 4, tr("clear_all"), C_INK);
        }
    }
    if (toast_open) {
        if (timer_ticks() >= toast_until) {
            toast_open = 0;
        } else {
            int tw = 260, th = 56;
            int tx = W - tw - 8;
            int ty = H - TASKBAR_H - th - 8;
            gfx_shadow_round(tx, ty, tw, th, 10, 22, 7, 150);
            gfx_round_rect(tx, ty, tw, th, 10, C_CHROME_EDGE);
            gfx_round_rect(tx + 1, ty + 1, tw - 2, th - 2, 9, C_BODY);
            gfx_round_rect(tx + 10, ty + 14, 3, th - 28, 2, C_ACCENT);
            int has_action = toast_target >= 0;
            int textw = has_action ? tw - 88 : tw - 32;
            gfx_text_ui_ellipsis(tx + 20, ty + 8, toast_title, textw, C_INK);
            gfx_text_ui_ellipsis(tx + 20, ty + 28, toast_text, textw, C_MUTED);
            if (has_action) {
                int ax = tx + tw - 64, ay = ty + 16;
                int ah = mx >= ax && mx < ax + 54 && my >= ay && my < ay + 24;
                gfx_round_rect(ax, ay, 54, 24, 5, ah ? C_HOVER : C_ACCENT);
                gfx_text_ui(ax + (54 - gfx_text_ui_width(tr("open"))) / 2, ay + 5,
                            tr("open"), C_WHITE);
            }
        }
    }
    if (help_html_open)
        draw_html_help(W, H);
    if (desk_props_open)
        draw_desk_props(W, H);
    if (desk_openwith)
        draw_desk_openwith(W, H);
    if (desk_msg_open)
        draw_desk_msg(W, H);
    if (uac_open) {
        gfx_blend_rect(0, 0, W, H, C_BLACK, 80);
        int pw = 360, ph = 140;
        int px = (W - pw)/2, py = (H - ph)/2;
        gfx_round_rect(px, py, pw, ph, 8, C_WHITE);
        gfx_frame(px, py, pw, ph, C_CHROME_EDGE);
        gfx_text_ui_bold(px + 20, py + 20, "Controle de compte", C_INK);
        gfx_text_ui(px + 20, py + 50, uac_action, C_INK);
        gfx_text_ui(px + 20, py + 74, "Oui (O) / Non (N)", C_MUTED);
        if (!wincraft_captures_mouse()) draw_cursor(mx, my, cursor_shape_id(cur_mask));
        if (full) gfx_flip();
        prev_mx = mx; prev_my = my; painted_once = 1;
        return;
    }
    if (login_active) {
        if (oobe_active) {
            draw_oobe(W, H);
        } else {
            draw_login(W, H);
        }
        draw_system_banner(W);
        if (!wincraft_captures_mouse()) draw_cursor(mx, my, cursor_shape_id(cur_mask));
        if (full)
            gfx_flip();
        prev_mx = mx;
        prev_my = my;
        painted_once = 1;
        return;
    }
    if (install_active) {
        installer_draw(W, H);
        if (!wincraft_captures_mouse()) draw_cursor(mx, my, cursor_shape_id(cur_mask));
        if (full)
            gfx_flip();
        prev_mx = mx;
        prev_my = my;
        painted_once = 1;
        return;
    }
    if (tray_hidden_open)
        draw_tray_hidden(W, H);        /* hidden icons hang above the chevron */
    if (cal_open)
        draw_calendar(W, H);           /* the flyout hangs above the bar    */
    {
        int pm = settings_project();
        if (pm == 3) {
            gfx_fill(0, 0, W, H, C_BLACK);
            const char *pl = "Écran 2 uniquement — projection active";
            gfx_text_ui((W - gfx_text_ui_width(pl)) / 2, H / 2 - 10, pl, C_WHITE);
        } else if (pm > 0) {
            const char *pl = pm == 1 ? "Projection : Dupliquer" : "Projection : Étendre";
            int pw = gfx_text_ui_width(pl) + 28;
            int px = (W - pw) / 2;
            gfx_round_rect(px, 12, pw, 28, 6, C_BLACK);
            gfx_text_ui(px + 14, 19, pl, C_WHITE);
        }
    }
    if (qs_open)
        draw_quicksettings(W, H);
    if (mixer_open)
        draw_mixer(W, H);
    if (tv_open)
        draw_taskview(W, H);
    if (power_open)
        draw_power_menu(W, H);
    if (power_confirm)
        draw_power_confirm(W, H);
    if (secure_open)
        draw_secure(W, H);
    if (shutdown_box)
        draw_shutdown_box(W, H);
    if (power_screen && !login_active)
        draw_power_screen(W, H);
    if (motion)
        menu_paint_slide = menu_slide();
    if (startmenu_is_open())
        startmenu_draw(W, H, menu_paint_slide);
    if (run_open)
        draw_run(W, H);                /* Win+R, above the windows and panels */
    if (search_open)
        draw_search(W, H);
    if (quicklink_open)
        draw_quicklink(W, H);
    if (appmenu_open)
        draw_appmenu(W, H);            /* F10 / Alt application menu             */
    if (ctx_open)
        draw_ctx(W, H);                /* the second button's menu              */
    if (clock_ctx_open)
        draw_clock_ctx();
    draw_switcher(W, H);               /* and the switcher above everything */
    fileclip_draw(W, H);               /* overwrite prompt or progress window */
    if (settings_night_light())
        gfx_blend_rect(0, 0, W, H, gfx_rgb(0xFF, 0xC8, 0x64), 60);
    {
        int br = settings_brightness();
        if (br < 100) {
            int alpha = (100 - br) * 2;
            if (alpha > 200) alpha = 200;
            if (alpha > 0) gfx_blend_rect(0, 0, W, H, C_BLACK, alpha);
        }
    }
    dnd_draw_overlay(mx, my, W, H);
    dnd_draw_toast(W, H);
    if (snip_mode) {
        if (snip_mode == 2) {
            gfx_blend_rect(0, 0, W, H, C_BLACK, 110);
            if (snip_hover_ok && snip_hw > 0 && snip_hh > 0) {
                gfx_frame(snip_hx, snip_hy, snip_hw, snip_hh, C_ACCENT);
                gfx_frame(snip_hx + 1, snip_hy + 1, snip_hw - 2, snip_hh - 2, C_WHITE);
                gfx_frame(snip_hx + 2, snip_hy + 2, snip_hw - 4, snip_hh - 4, C_ACCENT);
            }
        } else if (!snip_dragging) {
            gfx_blend_rect(0, 0, W, H, C_BLACK, 150);
        } else {
            int ax = snip_x0 < snip_x1 ? snip_x0 : snip_x1;
            int ay = snip_y0 < snip_y1 ? snip_y0 : snip_y1;
            int bx = snip_x0 > snip_x1 ? snip_x0 : snip_x1;
            int by = snip_y0 > snip_y1 ? snip_y0 : snip_y1;
            if (ax < 0) ax = 0;
            if (ay < 0) ay = 0;
            if (bx > W) bx = W;
            if (by > H) by = H;
            if (ay > 0) gfx_blend_rect(0, 0, W, ay, C_BLACK, 150);
            if (by < H) gfx_blend_rect(0, by, W, H - by, C_BLACK, 150);
            if (ax > 0) gfx_blend_rect(0, ay, ax, by - ay, C_BLACK, 150);
            if (bx < W) gfx_blend_rect(bx, ay, W - bx, by - ay, C_BLACK, 150);
            gfx_frame(ax, ay, bx - ax, by - ay, C_ACCENT);
            gfx_frame(ax + 1, ay + 1, bx - ax - 2, by - ay - 2, C_WHITE);
        }
        const char *hint = snip_mode == 2
            ? "Cliquez la fenetre a capturer - Echap pour annuler"
            : "Choisissez une zone a capturer - Echap pour annuler";
        int hw = gfx_text_ui_width(hint);
        int hx = (W - hw) / 2;
        if (hx < 8) hx = 8;
        gfx_round_rect(hx - 12, 12, hw + 24, 28, 6, C_BLACK);
        gfx_text_ui(hx, 19, hint, C_WHITE);
    }
    if (magnify_zoom > 100) {
        int sw = W * 100 / magnify_zoom;
        int sh = H * 100 / magnify_zoom;
        if (sw < 1) sw = 1;
        if (sw > W) sw = W;
        if (sh < 1) sh = 1;
        if (sh > H) sh = H;
        int left = mx * (W - sw) / W;
        int top = my * (H - sh) / H;
        if (left < 0) left = 0;
        if (left > W - sw) left = W - sw;
        if (top < 0) top = 0;
        if (top > H - sh) top = H - sh;
        if (left != magnify_last_left || top != magnify_last_top ||
            magnify_zoom != magnify_last_zoom) {
            magnify_last_left = left; magnify_last_top = top;
            magnify_last_zoom = magnify_zoom;
            serial_write("magnifier: view left=");
            serial_write_dec((uint64_t)left);
            serial_write(" top=");
            serial_write_dec((uint64_t)top);
            serial_write(" zoom=");
            serial_write_dec((uint64_t)magnify_zoom);
            serial_write(" cursor=");
            serial_write_dec((uint64_t)mx);
            serial_write(",");
            serial_write_dec((uint64_t)my);
            serial_write("\n");
        }
        gfx_magnify_apply(magnify_zoom, mx, my);
        char mzb[40]; int mn = 0;
        const char *mp = "Loupe ";
        while (*mp) mzb[mn++] = *mp++;
        char tmp[8]; int tn = 0; int zv = magnify_zoom;
        if (zv == 0) tmp[tn++] = '0';
        while (zv > 0) { tmp[tn++] = (char)('0' + zv % 10); zv /= 10; }
        while (tn > 0) mzb[mn++] = tmp[--tn];
        mzb[mn++] = ' '; mzb[mn++] = '%'; mzb[mn] = '\0';
        int bw = gfx_text_ui_width(mzb) + 28;
        gfx_round_rect(12, 12, bw, 30, 6, C_ACCENT);
        gfx_frame(12, 12, bw, 30, C_WHITE);
        gfx_text_ui_bold(26, 20, mzb, C_WHITE);
    }
    draw_system_banner(W);
    if (!wincraft_captures_mouse()) draw_cursor(mx, my, cursor_shape_id(cur_mask));
    dnd_draw_cursor_badge(mx, my);
        if (!partial_comp) {
            area = gfx_flip();
            n = 1;
        } else if (dmg_overflow) {
            area += gfx_flip_rect(dmg_x0, dmg_y0, dmg_x1 - dmg_x0, dmg_y1 - dmg_y0);
            n++;
        } else {
            for (int di = 0; di < dmg_n; di++) {
                area += gfx_flip_rect(dmg[di].x, dmg[di].y, dmg[di].w, dmg[di].h);
                n++;
            }
        }
    }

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
    {
        static int compose_marked;
        if (!compose_marked) {
            compose_marked = 1;
            perf_mark("compose");
        }
    }
    scene_prev_capture(W, H);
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
    prev_menu_open = startmenu_is_open();
    prev_qs_open = qs_open;
    prev_tray_hidden_open = tray_hidden_open;
    prev_tv_open = tv_open;
    prev_power_open = power_open;
    prev_cal_open = cal_open;
    prev_run_open = run_open;
    prev_ctx_open = ctx_open;
    prev_clock_ctx_open = clock_ctx_open;
    (void)prev_clock_ctx_open;
    run_dirty = 0;
    prev_sw_open = sw_open;
    painted_once = 1;
    wall_painted_phase = phase;
    if (snip_full_stage == 1) {
        snip_full_stage = 2;
        painted_once = 0;
    }
}

