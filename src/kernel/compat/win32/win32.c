/* WindClone — the minimal Win32 runtime (v0.1.508). See win32.h.
 *
 * Every function here is reached through SYS_WIN32 from a stub in WIN32.DLL.
 * The Windows x64 calling convention puts the first four arguments in rcx,
 * rdx, r8 and r9 and the rest on the user stack starting 0x28 bytes above the
 * return address (32 bytes of shadow space sit in between), so the handler
 * reads the frame's saved registers and, for the rare fifth argument, the
 * user stack. All user pointers are checked page by page against the user
 * window before the kernel touches them.
 *
 * A window procedure is user code the kernel must call for WM_PAINT: that
 * upcall reuses the syscall frame. The outer frame is saved, `f` is rewritten
 * to enter the procedure with a user return stub on the stack, and the stub's
 * SYS_WIN32_RET restores the outer frame — the program resumes right after
 * the Win32 call it made, with the result the API promises.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "win32.h"
#include "win32_api.h"
#include "win32_seh.h"
#include "syscall.h"
#include "usermode.h"
#include "paging.h"
#include "pmm.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "kmalloc.h"
#include "shell.h"
#include "desktop.h"
#include "gfx.h"
#include "font8.h"
#include "timer.h"
#include "keyboard.h"
#include "mouse.h"
#include "disk.h"
#include "proc.h"
#include "uhci.h"
#include "audio.h"
#include "utime_core.h"

#define INVALID_HANDLE_VALUE ((uint64_t)-1)
#define STD_INPUT_HANDLE     ((uint64_t)(int64_t)-10)
#define STD_OUTPUT_HANDLE    ((uint64_t)(int64_t)-11)
#define STD_ERROR_HANDLE     ((uint64_t)(int64_t)-12)

#define WIN32_MAX_W 1024
#define WIN32_MAX_H 768
#define WIN32_MAX_FILE_HANDLES 16
#define WIN32_MAX_CLASSES 16
#define WIN32_MAX_WINDOWS 48
#define WIN32_MAX_EDITS 8
#define WIN32_EDIT_MAX 8192
#define WIN32_MAX_MENUS 16
#define WIN32_MAX_MENU_ITEMS 32

#define WM_CREATE  0x0001
#define WM_DESTROY 0x0002
#define WM_PAINT   0x000F
#define WM_CLOSE   0x0010
#define WM_QUIT    0x0012
#define WM_SIZE    0x0005
#define WM_MOVE    0x0003
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_ENABLE  0x000A
#define WM_SETTEXT 0x000C
#define WM_GETTEXT 0x000D
#define WM_GETTEXTLENGTH 0x000E
#define WM_CLOSE   0x0010
#define WM_COMMAND 0x0111
#define WM_SYSCOMMAND 0x0112
#define WM_TIMER   0x0113
#define WM_KEYDOWN 0x0100
#define WM_KEYUP   0x0101
#define WM_CHAR    0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_MOUSEWHEEL 0x020A
#define WM_NOTIFY  0x004E
#define WM_SETFONT  0x0030
#define WM_ERASEBKGND 0x0014

struct win32_class {
    int used;
    char name[64];
    uint64_t proc;
    uint32_t brush;
    int is_wide;
};

struct win32_edit {
    int used;
    uint64_t hwnd;
    uint16_t *text;
    int len, cap, sel, sel_end, limit;
};

struct win32_menu_item {
    int sep;
    int popup;             /* popup menu handle when MF_POPUP */
    int id;
    char label[48];
};

struct win32_menu {
    int used;
    int is_popup;
    int n;
    struct win32_menu_item items[WIN32_MAX_MENU_ITEMS];
};

struct win32_window {
    int used;
    uint64_t hwnd;
    uint64_t proc;
    int x, y, w, h;
    int visible;
    int slot;              /* shell_win32_surface_open() result, or -1 */
    uint32_t bg;           /* 0xRRGGBB */
    char title[64];
    /* GDI state of the window DC (v0.1.604) */
    uint32_t gdi_brush, gdi_pen, gdi_text, gdi_bk;
    int gdi_bkmode;
    int cur_x, cur_y;
    int enabled;
    /* lot GUI 0.1.782 : fenetres enfants, controles, menus */
    int is_child;
    uint64_t parent;
    uint64_t ctrl_id;
    uint32_t style, exstyle;
    int ctrl;              /* 0 fenetre, 1 BUTTON, 2 STATIC, 3 EDIT, 4 TAB, 5 STATUS, 6 controle utilisateur */
    uint16_t wtext[256];
    uint16_t wtext2[128];
    uint64_t menu;
    int client_dy;         /* hauteur de la barre de menu */
    int pressed;
    int tab_sel;
    int tab_n;
    int edit;              /* index dans st.edits, ou -1 */
    int gdi_font_h;
    uint64_t userdata;
    /* lot 0.1.890 : LISTBOX, LISTVIEW, barres de defilement, etat GDI sauve */
    int lb;                /* index dans st.listboxes, ou -1 */
    int lv;                /* index dans st.listviews, ou -1 */
    int sb_min, sb_max, sb_page, sb_pos, sb_show, sb_enabled;
    uint32_t sv_brush, sv_pen, sv_text, sv_bk;
    int sv_bkmode, sv_font_h, sv_n;
};

struct win32_file {
    int used;
    int fd;
    int overlapped;        /* opened with FILE_FLAG_OVERLAPPED */
    uint32_t notify_flags;
    char path[128];
};

static void copy_str(char *dst, unsigned cap, const char *src);

#define WIN32_MAX_FINDS 8
#define WIN32_MAX_TIMERS 8
#define WIN32_MAX_MSGS 256
#define WIN32_MAX_DIBS 8
#define WIN32_MAX_MEMDC 4
#define WIN32_MAX_LBOXES 4
#define WIN32_MAX_LVIEWS 2
#define WIN32_TLS_SLOTS 64

/* lot 0.1.890 : donnees reelles des controles LISTBOX (32 entrees) et
 * LISTVIEW (4 colonnes, 32 lignes) allouees a la creation du controle. */
struct win32_lbox {
    int used;
    int n, sel, top;
    char items[32][128];
};

struct win32_lview {
    int used;
    int ncols, nrows, sel;
    char cols[4][32];
    int colw[4];
    char cells[32][4][48];
};

struct win32_find {
    int used;
    char dir[128];
    char pat[64];
    uint64_t idx;
};

struct win32_timer {
    int used;
    uint64_t hwnd, id, proc;
    uint32_t interval;
    uint64_t due;
};

struct win32_pmsg {
    uint64_t hwnd, wparam, lparam;
    uint32_t msg;
};

struct win32_dib {
    int used;
    uint64_t handle, bits;
    int w, h, bpp, stride;
    int topdown;
};

struct win32_memdc {
    int used;
    int dib;               /* index into dibs, or -1 */
    /* GDI state of the memory DC when it draws into its selected DIB (lot 0.1.764). */
    uint32_t brush, pen, text, bk;
    int bkmode;
    int cur_x, cur_y;
    int font_h;
    /* lot 0.1.890 : pile SaveDC/RestoreDC (4 niveaux) */
    uint32_t sv_brush[4], sv_pen[4], sv_text[4], sv_bk[4];
    int sv_bkmode[4], sv_font_h[4], sv_dib[4], nsave;
};

/* v0.1.764: a named (or anonymous) shared section mapped into a PE process.
 * Pages are real physical frames: two processes that open the same name get
 * the same frames mapped into their user address spaces. */
struct win32_view { int used; uint64_t va; int sec; uint32_t npages; };

/* Lot 0.1.854: pending asynchronous file I/O, cooperative locks and IOCP. */
#define WIN32_MAX_AIO 8
#define WIN32_MAX_LOCKS 16
#define WIN32_IOCP_HANDLE 0x7100ULL
struct win32_aio {
    int used, kind;         /* kind 1 = ReadFile, 2 = WriteFile */
    uint64_t fh, ov, buf, len, deadline;
};
struct win32_lock { int used; uint64_t fh, off, len; };
struct win32_iocp_entry { uint64_t key, ov; uint32_t bytes; };

struct seh_veh {
    uint32_t id;
    uint64_t fn;
};

struct win32_state {
    int active;
    uint64_t exe_base, dll_base, cmdline, cmdline_w, ret_stub;
    uint64_t heap_next, heap_end;
    struct win32_file files[WIN32_MAX_FILE_HANDLES];
    struct win32_class classes[WIN32_MAX_CLASSES];
    struct win32_window wins[WIN32_MAX_WINDOWS];
    uint32_t *raster;      /* 1024x768 surface, allocated on first GUI paint */
    int quit_posted;
    int paint_posted;
    int last_win;          /* most recently created window, for GetMessage */
    uint32_t last_error;   /* GetLastError / SetLastError (v0.1.588) */
    /* v0.1.604: extended Win32 state */
    struct win32_find finds[WIN32_MAX_FINDS];
    struct win32_timer timers[WIN32_MAX_TIMERS];
    struct win32_pmsg msgs[WIN32_MAX_MSGS];
    int msg_count;
    struct win32_dib dibs[WIN32_MAX_DIBS];
    struct win32_memdc memdcs[WIN32_MAX_MEMDC];
    uint64_t tls[WIN32_TLS_SLOTS];
    uint32_t tls_used;
    uint64_t fls[WIN32_TLS_SLOTS];      /* lot 0.1.873 : FLS du thread principal */
    uint32_t fls_used;
    uint64_t env_block;
    uint64_t env_block_a;      /* v0.1.764: GetEnvironmentStringsA block */
    int env_a_count;
    struct win32_view views[8]; /* v0.1.764: MapViewOfFile mappings */
    uint64_t ws_list[32];      /* v0.1.813: sync handles owned by this process */
    int ws_n;
    uint64_t sec_list[16];     /* v0.1.830: section handles owned by this process */
    int sec_n;
    /* lot 0.1.854: async I/O, locks, IOCP, DLL directories */
    struct win32_aio aio[WIN32_MAX_AIO];
    struct win32_lock locks[WIN32_MAX_LOCKS];
    struct win32_iocp_entry iocp_q[16];
    int iocp_n;
    int iocp_used;
    char dll_dirs[4][128];
    int dll_dir_n;
    struct seh_veh vch[4];
    unsigned nvch;
    int thread_priority;   /* v0.1.801: Get/SetThreadPriority per process */
    int cursor_show;
    char cwd[128];          /* v0.1.781: per-process Win32 current directory */
    uint64_t capture_hwnd;
    uint64_t focus_hwnd;
    uint32_t last_vk_poll;
    int last_vk_state;
    /* basic SEH (v0.1.692): unhandled filter, vectored handlers */
    uint64_t uef;
    struct seh_veh veh[4];
    unsigned nveh;
    uint32_t veh_next_id;
    /* upcall state */
    int cb_active;
    int cb_kind;
    uint64_t cb_module;    /* DLL base for a DllMain upcall */
    uint64_t cb_ret;       /* value LoadLibraryA returns after DllMain  */
    uint64_t init_cur, init_end; /* _initterm initializers (v0.1.662) */
    /* v0.1.709: DirectInput8 devices (1 = keyboard, 2 = mouse, 3 = USB HID gamepad) */
    struct dinput_dev { uint64_t obj; int kind; int acquired; int refs;
                        uint32_t prev_btn; uint8_t prev_kbd[256];
                        int pad_idx; int prev_pad[6]; int prev_pov;
                        int pad_lost; } dinput[4];
    unsigned ndinput;
    uint32_t dinput_seq;
    /* v0.1.716: IDirectInput8::EnumDevices callback iteration */
    uint64_t enum_cb, enum_ref;
    int enum_idx;
    struct syscall_frame cb_saved;
    /* lot GUI 0.1.782 */
    int interactive;
    int kbd_shift;
    struct win32_edit edits[WIN32_MAX_EDITS];
    struct win32_menu menus[WIN32_MAX_MENUS];
    struct win32_lbox lboxes[WIN32_MAX_LBOXES];
    struct win32_lview lviews[WIN32_MAX_LVIEWS];
    int dlg_hwnd, dlg_done;
    int64_t dlg_result;
    int dlg_prev_last;
    int mouse_valid, mouse_x, mouse_y, mouse_left, mouse_rleft;
    uint64_t mouse_down_hwnd, mouse_hover;
    int open_menu;         /* index d'entree du menu deroulant ouvert, -1 */
    int popup_x, popup_y, popup_w, popup_h, popup_menu, popup_item_h;
    int menu_title_x[16], menu_title_w[16], menu_title_idx[16], menu_n;
};

#define CB_DISPATCH   1
#define CB_UPDATE     2
#define CB_DLL_ATTACH 3
#define CB_DLL_DETACH 4
#define CB_INITTERM 5
#define CB_SEH_VEH    6
#define CB_SEH_FILTER 7
#define CB_SEH_UEF    8
#define CB_SEH_FINALLY 9
#define CB_ENUM_DEV  10
#define CB_CREATE    11
#define CB_SEH_VCH   13
#define CB_DIALOG    14

#define DLL_PROCESS_DETACH 0
#define DLL_PROCESS_ATTACH 1

static struct win32_state st;

/* Allocate the 3 MiB Win32 window raster only when a GUI program paints:
 * keeping it in .bss cost physical frames at boot on the 512 MiB VM. */
static uint32_t *wraster(void)
{
    if (st.raster == NULL && st.active)
        st.raster = (uint32_t *)kmalloc((size_t)WIN32_MAX_W * WIN32_MAX_H * 4u);
    return st.raster;
}

/* lot 0.1.801: track Win32 heap block sizes for HeapSize/HeapReAlloc. */
#define WIN32_HEAP_SLOTS 8192
static struct { uint64_t ptr, size; } wheap[WIN32_HEAP_SLOTS];
static void wheap_clear(void) { memset(wheap, 0, sizeof wheap); }
static void wheap_record(uint64_t p, uint64_t sz) {
    if (p == 0) return;
    for (unsigned i = 0; i < WIN32_HEAP_SLOTS; i++) {
        if (wheap[i].ptr == p) { wheap[i].size = sz; return; }
    }
    for (unsigned i = 0; i < WIN32_HEAP_SLOTS; i++) {
        if (wheap[i].ptr == 0) { wheap[i].ptr = p; wheap[i].size = sz; return; }
    }
}
static uint64_t wheap_size(uint64_t p) {
    for (unsigned i = 0; i < WIN32_HEAP_SLOTS; i++)
        if (wheap[i].ptr == p) return wheap[i].size;
    return 0;
}
static void wheap_forget(uint64_t p) {
    for (unsigned i = 0; i < WIN32_HEAP_SLOTS; i++)
        if (wheap[i].ptr == p) { wheap[i].ptr = 0; wheap[i].size = 0; return; }
}

static int u_ok(uint64_t addr, uint64_t len, int write);
static int u_read(uint64_t addr, void *dst, uint64_t len);
static int u_cstr(uint64_t addr, char *out, unsigned cap);
static int u_write(uint64_t addr, const void *src, uint64_t len);
static uint64_t wt_create_thread(uint64_t start, uint64_t param,
                                 uint64_t lp_tid);
static void seh_reset(void);
static int64_t seh_raise(struct syscall_frame *f, uint32_t code, uint32_t flags,
                         uint32_t nargs, uint64_t pargs, int *upcalled);
static int64_t seh_rtl_unwind(struct syscall_frame *f, uint64_t target_frame,
                              uint64_t target_ip, uint64_t exc_rec,
                              uint64_t retval, int is_ex, int *upcalled);
static int64_t dinput_call(struct syscall_frame *f, unsigned id,
                           uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                           int *upcalled);
/* Lot 10 (0.1.801): CreateProcess and real child programs. */
static int64_t win32_proc_call(struct syscall_frame *f, unsigned id,
                               uint64_t a1, uint64_t a2, uint64_t a3);
static int win32_proc_find(uint64_t h);
static int win32_proc_close(uint64_t h);
static int win32_proc_wait(uint64_t h, uint64_t ms, int64_t *result);
static int win32_proc_signaled(uint64_t h);
static int g_wh_pending;   /* Lot 11: wheel routed by desktop to a Win32 window */
static int win32_run_pending_child(void);
static int win32_wait_try_set(const uint64_t *hs, unsigned n, int wait_all,
                              uint64_t oid, unsigned *which);
static uint64_t wt_oid(void);
static int dll_bare_candidate(const char *dir, const char *raw, char *out,
                              unsigned cap);

/* --- Win32 threads (v0.1.554) ---------------------------------------- */
/* A thread is a ring-3 context saved exactly like a syscall frame (the
 * syscall stub's iretq resumes it), its own user stack, TEB/TLS pair and
 * 64-byte entry thunk. The runtime switches threads inside Win32 calls
 * (Sleep, WaitForSingleObject, critical sections, ExitThread) and from the
 * timer tick (win32_timer_preempt) so a busy loop cannot starve the others. */
#define WT_FREE     0
#define WT_READY    1
#define WT_RUNNING  2
#define WT_BLOCKED  3
#define WT_EXITED   4

#define WT_WAIT_NONE   0
#define WT_WAIT_SLEEP  1
#define WT_WAIT_THREAD 2
#define WT_WAIT_CS     3
#define WT_WAIT_SYNC   4

#define WAIT_OBJECT_0  0x00000000ULL
#define WAIT_TIMEOUT   0x00000102ULL
#define WAIT_FAILED    0xFFFFFFFFULL
#define WAIT_INFINITE  0xFFFFFFFFULL

struct wthread {
    int used;
    int state;
    int tid;
    uint64_t handle;           /* equal to tid */
    uint64_t entry, param;
    uint64_t stack_base, stack_top;
    uint64_t teb, tls_block, tls_array;
    struct syscall_frame ctx;
    uint8_t fx[512] __attribute__((aligned(16)));
    int fx_valid;
    int exit_code;
    int wait_kind;
    uint64_t wait_arg;         /* handle waited on, or CRITICAL_SECTION address */
    uint64_t deadline;         /* tick deadline, 0 = none */
    uint64_t oid;              /* v0.1.813: process-wide unique owner id */
    int wait_n;                /* WT_WAIT_SYNC: handles in wait_h */
    int wait_all;
    uint64_t wait_h[16];
    uint64_t tls_dyn[WIN32_TLS_SLOTS];  /* lot 0.1.873 : TlsGet/SetValue par thread */
    uint64_t fls_dyn[WIN32_TLS_SLOTS];  /* lot 0.1.873 : FlsGet/SetValue par thread */
};
static uint64_t wt_next_oid = 1;

static struct wthread threads[PE_MAX_WTHREADS];
static int th_cur = -1;
static int th_next_tid = 2;
static int th_started;         /* 1 once CreateThread has run */
static uint8_t th_fx_default[512] __attribute__((aligned(16)));
static int th_thunk_mapped;
static void wt_ready(struct wthread *t, uint64_t ret);
static int wt_switch(struct syscall_frame *f);

/* Sync objects (v0.1.561, v0.1.813): mutex, event, semaphore. Handles start
 * at 0x3000 so they never collide with thread handles (the small tid).
 * The table is a kernel-wide registry, not part of a process snapshot:
 * named objects stay alive after their creator exits so another Win32
 * process can OpenEventA/OpenMutexA/OpenSemaphoreA them. */
#define WS_MUTEX 1
#define WS_EVENT 2
#define WS_SEM   3
#define WS_MAX   32
#define WS_NAME_MAX 64
struct wsync {
    int used, type, manual, set, count, max, rec;
    uint64_t owner;
    uint64_t handle;
    int refs, named;
    char name[WS_NAME_MAX];
};
static struct wsync wsyncs[WS_MAX];

static struct wsync *ws_find(uint64_t h)
{
    for (unsigned i = 0; i < WS_MAX; i++)
        if (wsyncs[i].used && wsyncs[i].handle == h)
            return &wsyncs[i];
    return NULL;
}

static void ws_track(uint64_t h)
{
    if (st.ws_n < (int)(sizeof st.ws_list / sizeof st.ws_list[0]))
        st.ws_list[st.ws_n++] = h;
}

static void ws_untrack(uint64_t h)
{
    for (int i = 0; i < st.ws_n; i++) {
        if (st.ws_list[i] == h) {
            for (int k = i; k + 1 < st.ws_n; k++)
                st.ws_list[k] = st.ws_list[k + 1];
            st.ws_n--;
            return;
        }
    }
}

/* Drop one reference; an unnamed object with no reference left is freed,
 * a named one stays in the registry for later Open* calls. */
static int ws_release(uint64_t h)
{
    struct wsync *s = ws_find(h);
    if (s == NULL)
        return 0;
    if (s->refs > 0)
        s->refs--;
    if (s->refs == 0 && !s->named)
        memset(s, 0, sizeof *s);
    return 1;
}

static uint64_t ws_create(int type, int manual, int initial, int max,
                          uint64_t owner, const char *name)
{
    if (name != NULL && name[0] != '\0') {
        for (unsigned i = 0; i < WS_MAX; i++) {
            struct wsync *s = &wsyncs[i];
            if (s->used && s->named && s->type == type &&
                strcmp(s->name, name) == 0) {
                s->refs++;
                ws_track(s->handle);
                return s->handle;
            }
        }
    }
    for (unsigned i = 0; i < WS_MAX; i++) {
        if (!wsyncs[i].used) {
            struct wsync *s = &wsyncs[i];
            memset(s, 0, sizeof *s);
            s->used = 1;
            s->type = type;
            s->manual = manual;
            s->max = max;
            s->refs = 1;
            s->handle = 0x3000 + i;
            if (type == WS_MUTEX) {
                s->owner = owner;
                s->rec = owner ? 1 : 0;
            } else if (type == WS_EVENT) {
                s->set = initial != 0;
            } else {
                s->count = initial;
            }
            if (name != NULL && name[0] != '\0') {
                s->named = 1;
                unsigned k = 0;
                for (; name[k] != '\0' && k < WS_NAME_MAX - 1; k++)
                    s->name[k] = name[k];
                s->name[k] = '\0';
            }
            ws_track(s->handle);
            return s->handle;
        }
    }
    return 0;
}

/* Take the object `h` for owner `oid` if it is free/signalled. */
static int ws_try(uint64_t h, uint64_t oid)
{
    struct wsync *s = ws_find(h);
    if (s == NULL)
        return 0;
    if (s->type == WS_MUTEX) {
        if (s->owner == 0) { s->owner = oid; s->rec = 1; return 1; }
        if (s->owner == oid) { s->rec++; return 1; }
        return 0;
    }
    if (s->type == WS_EVENT) {
        if (!s->set)
            return 0;
        if (!s->manual)
            s->set = 0;
        return 1;
    }
    if (s->count > 0) {
        s->count--;
        return 1;
    }
    return 0;
}

/* OpenEventA / OpenMutexA / OpenSemaphoreA (API 737-739). They sit above
 * the compat threshold, so the dispatcher calls this helper explicitly. */
static int64_t win32_open_sync(unsigned id, uint64_t a2, uint64_t a3)
{
    int type = id == WIN32_API_OpenEventA ? WS_EVENT
             : id == WIN32_API_OpenMutexA ? WS_MUTEX : WS_SEM;
    char name[WS_NAME_MAX];
    (void)a2;
    if (a3 == 0 || u_cstr(a3, name, sizeof name) < 0 || name[0] == '\0') {
        st.last_error = 87;
        return 0;
    }
    for (unsigned i = 0; i < WS_MAX; i++) {
        struct wsync *s = &wsyncs[i];
        if (s->used && s->named && s->type == type &&
            strcmp(s->name, name) == 0) {
            s->refs++;
            ws_track(s->handle);
            serial_write(id == WIN32_API_OpenEventA ? "win32: OpenEventA '" :
                         id == WIN32_API_OpenMutexA ? "win32: OpenMutexA '" :
                                                      "win32: OpenSemaphoreA '");
            serial_write(name);
            serial_write("' -> handle ");
            serial_write_hex(s->handle);
            serial_write("\n");
            return (int64_t)s->handle;
        }
    }
    st.last_error = 2;
    serial_write("win32: Open sync object not found '");
    serial_write(name);
    serial_write("'\n");
    return 0;
}

/* Wake every thread blocked on `h` that can now satisfy its wait set. */
static void ws_wake(uint64_t h)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
        struct wthread *t = &threads[i];
        if (!t->used || t->state != WT_BLOCKED || t->wait_kind != WT_WAIT_SYNC)
            continue;
        if (t->wait_n > 0) {
            unsigned which = 0;
            if (win32_wait_try_set(t->wait_h, (unsigned)t->wait_n,
                                   t->wait_all, t->oid, &which))
                wt_ready(t, t->wait_all ? WAIT_OBJECT_0
                                        : WAIT_OBJECT_0 + which);
        } else if (t->wait_arg == h) {
            if (ws_try(h, t->oid))
                wt_ready(t, WAIT_OBJECT_0);
        }
    }
}

/* Pages mapped for threads inside the Win32 runtime (thunk page, stacks, TEB
 * and TLS pages). Freed in win32_end(); the PE loader never sees them. */
#define WT_MAX_PAGES (PE_MAX_WTHREADS * (PE_WTHREAD_STACK_PAGES + 5) + 2)
struct wt_page { uint64_t va, phys; };
static struct wt_page wt_pages[WT_MAX_PAGES];
static unsigned wt_npages;

static int wt_map_frames(uint64_t va, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        if (wt_npages >= WT_MAX_PAGES)
            return -1;
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            return -1;
        memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 4096);
        paging_map_page(va + (uint64_t)i * 4096, phys, PTE_WRITE | PTE_USER);
        wt_pages[wt_npages].va = va + (uint64_t)i * 4096;
        wt_pages[wt_npages].phys = phys;
        wt_npages++;
    }
    return 0;
}

static void wt_free_pages(void)
{
    for (unsigned i = 0; i < wt_npages; i++) {
        paging_unmap_page(wt_pages[i].va);
        pmm_free_frame(wt_pages[i].phys);
    }
    wt_npages = 0;
}

static inline void wt_fx_save(void *p)
{
    __asm__ volatile("fxsave64 (%0)" : : "r"(p) : "memory");
}

static inline void wt_fx_load(const void *p)
{
    __asm__ volatile("fxrstor64 (%0)" : : "r"(p) : "memory");
}

static void wt_wrmsr(uint32_t msr, uint64_t v)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

static uint32_t wt_tid(void)
{
    if (th_cur < 0 || !threads[th_cur].used)
        return 0;
    return (uint32_t)threads[th_cur].tid;
}

static uint64_t wt_oid(void)
{
    if (th_cur < 0 || !threads[th_cur].used)
        return 0;
    return threads[th_cur].oid;
}

/* Lot 0.1.873 : dynamic TLS and FLS slots are per thread. The main thread
 * (th_cur < 0) uses the state arrays, a Win32 thread its own arrays. */
static uint64_t *wt_tls_arr(void)
{
    if (th_cur >= 0 && threads[th_cur].used)
        return threads[th_cur].tls_dyn;
    return st.tls;
}
static uint64_t *wt_fls_arr(void)
{
    if (th_cur >= 0 && threads[th_cur].used)
        return threads[th_cur].fls_dyn;
    return st.fls;
}

static struct wthread *wt_find_handle(uint64_t h)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++)
        if (threads[i].used && threads[i].handle == h)
            return &threads[i];
    return NULL;
}

/* Make `t` runnable. Its saved frame resumes right after the syscall stub's
 * int 0x80, so the value put in ctx.rax becomes the API's return value. */
static void wt_ready(struct wthread *t, uint64_t ret)
{
    t->state = WT_READY;
    t->wait_kind = WT_WAIT_NONE;
    t->wait_n = 0;
    t->wait_all = 0;
    t->wait_arg = 0;
    t->deadline = 0;
    t->ctx.rax = ret;
}

static void wt_wake_deadlines(uint64_t now)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
        struct wthread *t = &threads[i];
        if (!t->used || t->state != WT_BLOCKED || t->deadline == 0 || now < t->deadline)
            continue;
        if (t->wait_kind == WT_WAIT_SLEEP)
            wt_ready(t, 0);
        else if (t->wait_kind == WT_WAIT_THREAD)
            wt_ready(t, WAIT_TIMEOUT);
        else if (t->wait_kind == WT_WAIT_SYNC)
            wt_ready(t, WAIT_TIMEOUT);
    }
}

/* Wake every thread blocked on `handle` (its target has exited). A thread
 * blocked in WaitForMultipleObjects (WT_WAIT_SYNC) wakes too when its mixed
 * wait set (threads + events/mutexes/semaphores) is now satisfied. */
static void wt_wake_waiters(uint64_t handle)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
        struct wthread *t = &threads[i];
        if (!t->used || t->state != WT_BLOCKED)
            continue;
        if (t->wait_kind == WT_WAIT_THREAD && t->wait_arg == handle) {
            wt_ready(t, WAIT_OBJECT_0);
        } else if (t->wait_kind == WT_WAIT_SYNC && t->wait_n > 0) {
            unsigned which = 0;
            if (win32_wait_try_set(t->wait_h, (unsigned)t->wait_n,
                                   t->wait_all, t->oid, &which))
                wt_ready(t, t->wait_all ? WAIT_OBJECT_0
                                        : WAIT_OBJECT_0 + which);
        }
    }
}

/* Terminate the current thread alone and switch to the next runnable one.
 * Shared by ExitThread and the UCRT _endthreadex. */
static void wt_exit_current(struct syscall_frame *f, int code, int *upcalled)
{
    int c = th_cur;
    serial_write("win32: ExitThread tid ");
    serial_write_dec((uint64_t)threads[c].tid);
    serial_write(" code ");
    serial_write_signed(code);
    serial_write("\n");
    threads[c].exit_code = code;
    threads[c].state = WT_EXITED;
    threads[c].wait_kind = WT_WAIT_NONE;
    threads[c].deadline = 0;
    wt_wake_waiters(threads[c].handle);
    if (c == 0) {
        /* The main thread leaving ends the process, as on Windows. */
        usermode_exit(code);
    }
    if (!wt_switch(f)) {
        serial_write("win32: last thread exited\n");
        usermode_exit(code);
    }
    *upcalled = 1;
}

/* Try to take a CRITICAL_SECTION on behalf of thread `t`. The Windows x64
 * layout is DebugInfo at +0, LockCount at +8, RecursionCount at +12,
 * OwningThread at +16. A free section or one this thread already owns is
 * taken; the fields are read/written as 32-bit words through u_read/u_write
 * so the checks apply. */
static int wt_cs_try_acquire(uint64_t addr, uint32_t tid)
{
    uint32_t lock = 0, rec = 0;
    uint64_t owner = 0;
    if (!u_ok(addr, 40, 1))
        return 0;
    if (!u_read(addr + 8, &lock, 4) || !u_read(addr + 12, &rec, 4) ||
        !u_read(addr + 16, &owner, 8))
        return 0;
    if (owner != 0 && owner != (uint64_t)tid)
        return 0;
    owner = tid;
    rec = rec + 1;
    lock = 0;
    if (!u_write(addr + 8, &lock, 4) || !u_write(addr + 12, &rec, 4) ||
        !u_write(addr + 16, &owner, 8))
        return 0;
    return 1;
}

/* Round-robin pick of the next READY thread after `from`. */
static int wt_pick(int from)
{
    for (int k = 1; k <= PE_MAX_WTHREADS; k++) {
        int i = (from + k) % PE_MAX_WTHREADS;
        if (threads[i].used && threads[i].state == WT_READY)
            return i;
    }
    return -1;
}

/* Switch the saved frame `f` to the next READY thread. The caller has already
 * set the current thread's state (BLOCKED, READY, EXITED) and, when it should
 * be resumed later, saved its context. If nothing is READY the kernel waits
 * for the nearest deadline with interrupts enabled. Returns 1 when `f` now
 * resumes another thread; returns 0 on deadlock (nothing can ever wake). */
static int wt_switch(struct syscall_frame *f)
{
    int c = th_cur;
    for (;;) {
        uint64_t now = timer_ticks();
        wt_wake_deadlines(now);
        int n = wt_pick(c);
        if (n >= 0) {
            th_cur = n;
            threads[n].state = WT_RUNNING;
            wt_wrmsr(0xC0000101u, threads[n].teb);
            wt_fx_load(threads[n].fx_valid ? threads[n].fx : th_fx_default);
            *f = threads[n].ctx;
            return 1;
        }
        uint64_t next = 0;
        for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
            struct wthread *t = &threads[i];
            if (t->used && t->state == WT_BLOCKED && t->deadline != 0 &&
                (next == 0 || t->deadline < next))
                next = t->deadline;
        }
        if (next == 0)
            return 0;
        unsigned long flags;
        __asm__ volatile("pushfq; pop %0" : "=r"(flags));
        __asm__ volatile("sti");
        while (timer_ticks() < next)
            __asm__ volatile("pause");
        if (!(flags & 0x200))
            __asm__ volatile("cli");
    }
}

static void wt_save_current(struct syscall_frame *f)
{
    int c = th_cur;
    threads[c].ctx = *f;
    wt_fx_save(threads[c].fx);
    threads[c].fx_valid = 1;
}

static void wt_block_and_switch(struct syscall_frame *f, int kind,
                                uint64_t arg, uint64_t deadline, uint64_t ret)
{
    int c = th_cur;
    wt_save_current(f);
    threads[c].ctx.rax = ret;
    threads[c].state = WT_BLOCKED;
    threads[c].wait_kind = kind;
    threads[c].wait_arg = arg;
    threads[c].wait_n = 0;
    threads[c].wait_all = 0;
    threads[c].deadline = deadline;
    if (!wt_switch(f)) {
        serial_write("win32: thread deadlock, ending process\n");
        usermode_exit(1);
    }
}

/* Block on a WaitForSingleObject/WaitForMultipleObjects handle set. */
static void wt_block_wait_set(struct syscall_frame *f, const uint64_t *hs,
                              unsigned n, int wait_all, uint64_t deadline,
                              uint64_t ret_timeout)
{
    int c = th_cur;
    wt_save_current(f);
    threads[c].ctx.rax = ret_timeout;
    threads[c].state = WT_BLOCKED;
    threads[c].wait_kind = WT_WAIT_SYNC;
    threads[c].wait_n = (int)(n <= 16 ? n : 16);
    threads[c].wait_all = wait_all;
    for (unsigned i = 0; i < (unsigned)threads[c].wait_n; i++)
        threads[c].wait_h[i] = hs[i];
    threads[c].wait_arg = threads[c].wait_n > 0 ? hs[0] : 0;
    threads[c].deadline = deadline;
    if (!wt_switch(f)) {
        serial_write("win32: thread deadlock, ending process\n");
        usermode_exit(1);
    }
}

static void wt_emit32(uint8_t *b, unsigned *n, uint32_t v)
{
    b[(*n)++] = (uint8_t)v; b[(*n)++] = (uint8_t)(v >> 8);
    b[(*n)++] = (uint8_t)(v >> 16); b[(*n)++] = (uint8_t)(v >> 24);
}
static void wt_emit64(uint8_t *b, unsigned *n, uint64_t v)
{
    wt_emit32(b, n, (uint32_t)v); wt_emit32(b, n, (uint32_t)(v >> 32));
}


/* --- user memory checks ---------------------------------------------- */
/* Win32 programs may use high user addresses (Go's runtime reserves heap
 * arenas around 0xc000000000 and above). The ELF loader keeps the 2 GiB
 * fence; Win32 gets the lower half up to 16 TiB, far below the kernel's
 * high-half mappings. */
#define WIN32_ADDR_LIMIT 0x0000100000000000ULL
static int win32_range_ok(uint64_t addr, uint64_t len)
{
    if (addr < USER_BASE || addr >= WIN32_ADDR_LIMIT)
        return 0;
    if (len > WIN32_ADDR_LIMIT - addr)
        return 0;
    return 1;
}

static int u_ok(uint64_t addr, uint64_t len, int write)
{
    if (len == 0)
        return 1;
    if (!win32_range_ok(addr, len))
        return 0;
    uint64_t end = addr + len;
    for (uint64_t a = addr; a < end; ) {
        uint64_t fl = paging_flags(a);
        if (!(fl & PTE_PRESENT) || !(fl & PTE_USER))
            return 0;
        if (write && !(fl & PTE_WRITE))
            return 0;
        a = (a & ~0xFFFULL) + 4096;
    }
    return 1;
}

static int u_read(uint64_t addr, void *dst, uint64_t len)
{
    if (!u_ok(addr, len, 0))
        return 0;
    memcpy(dst, (const void *)(uintptr_t)addr, (size_t)len);
    return 1;
}

static int u_write(uint64_t addr, const void *src, uint64_t len)
{
    if (!u_ok(addr, len, 1))
        return 0;
    memcpy((void *)(uintptr_t)addr, src, (size_t)len);
    return 1;
}

/* v0.1.733: in-memory RIFF/WAVE (PCM mono 8/16-bit) -> SB16 queue.
 * Returns 1 when queued, 0 when the audio card is absent, -1 when the
 * WAV is invalid (PlaySoundA then returns FALSE). */
static uint8_t psnd_buf[20000];

static int win32_playsound_mem(uint64_t ptr)
{
    uint8_t hdr[12];
    if (ptr == 0 || !u_read(ptr, hdr, 12) ||
        memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0)
        return -1;
    unsigned fmt = 0, ch = 0, rate = 0, bits = 0;
    uint64_t dptr = 0;
    unsigned dlen = 0;
    uint64_t pos = 12;
    for (unsigned guard = 0; guard < 16; guard++) {
        uint8_t ch8[8];
        if (!u_read(ptr + pos, ch8, 8))
            return -1;
        uint32_t sz = (uint32_t)ch8[4] | ((uint32_t)ch8[5] << 8) |
                      ((uint32_t)ch8[6] << 16) | ((uint32_t)ch8[7] << 24);
        if (memcmp(ch8, "fmt ", 4) == 0) {
            uint8_t fb[16];
            if (sz < 16 || !u_read(ptr + pos + 8, fb, 16))
                return -1;
            fmt = (unsigned)fb[0] | ((unsigned)fb[1] << 8);
            ch = (unsigned)fb[2] | ((unsigned)fb[3] << 8);
            rate = (unsigned)fb[4] | ((unsigned)fb[5] << 8) |
                   ((unsigned)fb[6] << 16) | ((unsigned)fb[7] << 24);
            bits = (unsigned)fb[14] | ((unsigned)fb[15] << 8);
        } else if (memcmp(ch8, "data", 4) == 0) {
            dptr = ptr + pos + 8;
            dlen = sz;
            break;
        }
        pos += 8 + (uint64_t)sz + (uint64_t)(sz & 1u);
    }
    if (dptr == 0 || fmt != 1 || ch != 1 ||
        (bits != 8 && bits != 16) ||
        rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    unsigned maxsamples = (rate * 9u) / 10u;      /* at most 0.9 s */
    if (maxsamples > sizeof psnd_buf)
        maxsamples = (unsigned)sizeof psnd_buf;
    unsigned n = 0;
    if (bits == 8) {
        n = dlen < maxsamples ? dlen : maxsamples;
        if (n == 0 || !u_read(dptr, psnd_buf, n))
            return -1;
    } else {
        uint8_t tmp[1024];
        unsigned samples = dlen / 2u;
        if (samples > maxsamples)
            samples = maxsamples;
        unsigned have = 0;
        while (have < samples) {
            unsigned chunk = samples - have;
            if (chunk > sizeof tmp / 2)
                chunk = (unsigned)(sizeof tmp / 2);
            if (!u_read(dptr + (uint64_t)have * 2u, tmp, chunk * 2u))
                return -1;
            for (unsigned i = 0; i < chunk; i++) {
                int s = ((int16_t)((uint16_t)tmp[i * 2] |
                                   ((uint16_t)tmp[i * 2 + 1] << 8))) >> 8;
                s += 128;
                if (s < 0) s = 0;
                if (s > 255) s = 255;
                psnd_buf[have + i] = (uint8_t)s;
            }
            have += chunk;
        }
        n = samples;
    }
    if (n == 0)
        return -1;
    serial_write("win32: PlaySoundA memory wav=");
    serial_write_dec((uint64_t)n);
    serial_write(" rate=");
    serial_write_dec((uint64_t)rate);
    if (!audio_present()) {
        serial_write(" -> absent\n");
        return 0;
    }
    if (audio_mix_pcm(psnd_buf, n, rate) != 0) {
        serial_write(" -> bad\n");
        return -1;
    }
    serial_write(" -> ok\n");
    return 1;
}

static int u_cstr(uint64_t addr, char *out, unsigned cap)
{
    unsigned i = 0;
    if (addr == 0)
        return -1;
    for (; i + 1 < cap; i++) {
        char c;
        if (!u_read(addr + i, &c, 1))
            return -1;
        out[i] = c;
        if (c == '\0')
            return (int)i;
    }
    out[cap - 1] = '\0';
    return -1;
}


/* UTF-16 C string to narrow ASCII (non-ASCII replaced by '?'). Used by
 * LoadLibraryW: DLL paths are ASCII in this system. */
static int u_wcstr(uint64_t addr, char *out, unsigned cap)
{
    unsigned i = 0;
    if (addr == 0)
        return -1;
    for (; i + 1 < cap; i++) {
        uint16_t c = 0;
        if (!u_read(addr + (uint64_t)i * 2, &c, 2))
            return -1;
        if (c == 0) { out[i] = '\0'; return (int)i; }
        out[i] = (c < 0x80) ? (char)c : '?';
    }
    out[cap - 1] = '\0';
    return -1;
}

/* Wide-string helpers for resources and Go's file APIs (0.1.769). */
static int u_wstr_ascii(uint64_t addr, char *out, unsigned cap)
{
    return u_wcstr(addr, out, cap);
}

static void ascii_to_wtext(const char *src, uint16_t *out, unsigned cap)
{
    unsigned i = 0;
    for (; src[i] && i + 1 < cap; i++)
        out[i] = (uint8_t)src[i];
    out[i] = 0;
}

static void wtext_to_ascii(const uint16_t *src, char *out, unsigned cap)
{
    unsigned i = 0;
    for (; src[i] && i + 1 < cap; i++) {
        uint16_t ch = src[i];
        if (ch < 0x80) out[i] = (char)ch;
        else if (ch == 0x2190) out[i] = '<';
        else if (ch == 0x2192) out[i] = '>';
        else if (ch == 0x00D7) out[i] = 'x';
        else out[i] = '?';
    }
    out[i] = '\0';
}

/* Exact wide-string read (no truncation) for resource names and lookup. */
static int u_wstr_exact(uint64_t addr, uint16_t *out, unsigned cap)
{
    if (addr == 0)
        return -1;
    for (unsigned i = 0; i < cap; i++) {
        uint16_t ch = 0;
        if (!u_read(addr + (uint64_t)i * 2, &ch, 2))
            return -1;
        out[i] = ch;
        if (ch == 0)
            return (int)i;
    }
    out[cap - 1] = 0;
    return -1;
}

/* Win64 stack arguments: [user_rsp] is the return address, then 32 bytes of
 * shadow space, then the fifth argument at +0x28. */
static uint64_t arg_on_stack(const struct syscall_frame *f, unsigned n)
{
    uint64_t v = 0;
    if (n < 5)
        return 0;
    uint64_t off = 0x28 + (uint64_t)(n - 5) * 8;
    if (!u_read(f->user_rsp + off, &v, 8))
        return 0;
    return v;
}

/* --- console / files ------------------------------------------------- */
static int console_emit(uint64_t handle, uint64_t ubuf, uint64_t len,
                        uint64_t written_ptr)
{
    static uint8_t bounce[512];
    unsigned fd = ((int64_t)handle == (int64_t)STD_ERROR_HANDLE) ? 2 : 1;
    uint64_t total = 0;
    while (total < len) {
        uint64_t chunk = len - total;
        if (chunk > sizeof bounce)
            chunk = sizeof bounce;
        if (!u_read(ubuf + total, bounce, chunk))
            return 0;
        vfs_write((int)fd, bounce, chunk);
        total += chunk;
    }
    if (written_ptr != 0) {
        uint32_t w32 = (uint32_t)total;
        if (!u_write(written_ptr, &w32, 4))
            return 0;
    }
    return 1;
}

static struct win32_file *file_for(uint64_t handle)
{
    if (handle < 0x100)
        return NULL;
    uint64_t idx = handle - 0x100;
    if (idx >= WIN32_MAX_FILE_HANDLES || !st.files[idx].used)
        return NULL;
    return &st.files[idx];
}

/* Windows path -> WindClone VFS path: backslashes become slashes, a leading
 * C: (the flat store) is dropped, other drive letters stay as X:/ so the VFS
 * routes them to the mounted FAT volume, and relative paths get a slash. */
static int win32_normalize_path(const char *raw, char *path, unsigned cap)
{
    unsigned o = 0;
    int drive = 0;
    if (raw[0] != '\0' && raw[1] == ':') {
        if (raw[0] == 'C' || raw[0] == 'c') {
            raw += 2;
        } else if ((raw[0] >= 'A' && raw[0] <= 'Z') ||
                   (raw[0] >= 'a' && raw[0] <= 'z')) {
            if (cap < 5)
                return -1;
            drive = 1;
            path[o++] = (raw[0] >= 'a' && raw[0] <= 'z') ?
                        (char)(raw[0] - 'a' + 'A') : raw[0];
            path[o++] = ':';
            path[o++] = '/';
            raw += 2;
            while (*raw == '/' || *raw == '\\')
                raw++;
        }
    }
    for (unsigned i = 0; raw[i] && o + 2 < cap; i++)
        path[o++] = raw[i] == '\\' ? '/' : raw[i];
    path[o] = '\0';
    /* v0.1.778: "/Program Files/..." is the Windows name of /bin (Program
     * Files in Explorer); Setup.exe installs there with that path. */
    if (!drive) {
        const char *pf = path;
        if (*pf == '/') pf++;
        static const char pfx[] = "program files";
        int k = 0;
        while (k < 13 && pf[k]) {
            char c = pf[k];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != pfx[k]) break;
            k++;
        }
        if (k == 13 && pf[13] == '/' && pf[14] != '\0' && (unsigned)(o + 6) < cap) {
            char alias[128];
            unsigned an = 0;
            alias[an++] = '/'; alias[an++] = 'b'; alias[an++] = 'i'; alias[an++] = 'n'; alias[an++] = '/';
            for (const char *q = pf + 14; *q && an + 1 < sizeof alias; q++)
                alias[an++] = *q;
            alias[an] = '\0';
            memcpy(path, alias, an + 1);
            o = an;
        }
    }
    if (!drive && path[0] != '/') {
        char tmp[128];
        if (cap > sizeof tmp)
            cap = sizeof tmp;
        unsigned n = 0;
        tmp[n++] = '/';
        for (unsigned i = 0; path[i] && n + 1 < cap; i++)
            tmp[n++] = path[i];
        tmp[n] = '\0';
        memcpy(path, tmp, n + 1);
    }
    return o > 0 ? 0 : -1;
}

static const char *win32_cwd(void)
{
    return st.cwd[0] ? st.cwd : "/";
}

/* Does a VFS file exist? Used to find a bare DLL name under /apps first. */
static int vfs_file_exists(const char *path)
{
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return 0;
    vfs_close((int)fd);
    return 1;
}

static uint64_t api_create_file(uint64_t upath, uint64_t access, uint64_t disp,
                                uint64_t attrs, int wide)
{
    char raw[128], path[128];
    if (wide) {
        if (u_wstr_ascii(upath, raw, sizeof raw) < 0)
            return INVALID_HANDLE_VALUE;
    } else if (u_cstr(upath, raw, sizeof raw) < 0) {
        return INVALID_HANDLE_VALUE;
    }
    {
        /* Console pseudo-files, mapped to the standard handles. */
        char up[16];
        unsigned k = 0;
        for (; raw[k] && k + 1 < sizeof up; k++) {
            char c = raw[k];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            up[k] = c;
        }
        up[k] = '\0';
        if (strcmp(up, "CONOUT$") == 0) return STD_OUTPUT_HANDLE;
        if (strcmp(up, "CONIN$") == 0) return STD_INPUT_HANDLE;
        if (strcmp(up, "CONERR$") == 0) return STD_ERROR_HANDLE;
    }
    if (win32_normalize_path(raw, path, sizeof path) != 0)
        return INVALID_HANDLE_VALUE;

    int want_read = (access & 0x80000000ULL) != 0;
    int want_write = (access & 0x40000000ULL) != 0;
    uint64_t flags = WC_O_RDONLY;
    if (want_write)
        flags = want_read ? WC_O_RDWR : WC_O_WRONLY;
    if (disp == 1)                     /* CREATE_NEW */
        flags |= WC_O_CREAT | WC_O_EXCL;
    else if (disp == 2)                /* CREATE_ALWAYS */
        flags |= WC_O_CREAT | WC_O_TRUNC;
    else if (disp == 4)                /* OPEN_ALWAYS */
        flags |= WC_O_CREAT;
    else if (disp == 5)                /* TRUNCATE_EXISTING */
        flags |= WC_O_TRUNC;

    int64_t fd = vfs_open_flags(path, flags);
    if (fd < 0)
        return INVALID_HANDLE_VALUE;
    for (unsigned i = 0; i < WIN32_MAX_FILE_HANDLES; i++) {
        if (!st.files[i].used) {
            st.files[i].used = 1;
            st.files[i].fd = (int)fd;
            st.files[i].overlapped = (attrs & 0x40000000ULL) ? 1 : 0;
            st.files[i].notify_flags = 0;
            copy_str(st.files[i].path, sizeof st.files[i].path, path);
            /* v0.1.778: a new file in /Bureau (a .lnk shortcut made by an
             * installer) shows on the desktop at once. */
            if (path[0] == '/' && path[1] == 'B' && path[2] == 'u' &&
                path[3] == 'r' && path[4] == 'e' && path[5] == 'a' &&
                path[6] == 'u' && path[7] == '/')
                desktop_files_changed();
            return 0x100 + i;
        }
    }
    vfs_close((int)fd);
    return INVALID_HANDLE_VALUE;
}

/* --- window helpers -------------------------------------------------- */
static struct win32_window *win_for(uint64_t hwnd)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used && st.wins[i].hwnd == hwnd)
            return &st.wins[i];
        /* a DC is a window handle with bit 15 set */
        if (st.wins[i].used && (hwnd & 0x7FFF) == st.wins[i].hwnd)
            return &st.wins[i];
    }
    return NULL;
}

static struct win32_window *win_for_dc(uint64_t dc)
{
    /* v0.1.662: un DC memoire (CreateCompatibleDC) dessine sur la surface de
     * la derniere fenetre : snake (GDI double-buffer) reste ainsi visible. */
    if ((dc & 0xFFFF0000ULL) == 0x90000000ULL) {
        unsigned mi = (unsigned)(dc & 0xFFFF);
        if (mi < WIN32_MAX_MEMDC && st.memdcs[mi].used &&
            st.last_win >= 0 && st.wins[st.last_win].used)
            return &st.wins[st.last_win];
        return NULL;
    }
    uint64_t h = dc & 0x7FFF;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
        if (st.wins[i].used && st.wins[i].hwnd == h)
            return &st.wins[i];
    return NULL;
}

static uint32_t colorref_to_rgb(uint64_t cr)
{
    uint32_t c = (uint32_t)cr;
    return ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
}

static void raster_fill(struct win32_window *w, int x0, int y0, int x1, int y1,
                        uint32_t rgb)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w->w) x1 = w->w;
    if (y1 > w->h) y1 = w->h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            wraster()[y * w->w + x] = rgb;
}

static void gui_render_overlays(struct win32_window *w);
static void present_window(struct win32_window *w)
{
    if (w->slot >= 0) {
        if (!w->is_child)
            gui_render_overlays(w);
        shell_win32_surface_put(w->slot, wraster(), w->w, w->h);
    }
}

/* A synchronous perun program never returns to the kernel idle loop while it
 * runs, so a game looping on PeekMessageA would never let the compositor draw
 * its window, its open animation or the new frame. Paint one desktop frame
 * from the Win32 call path when the surface or an animation asks for it. */
static void win32_pump_desktop(void)
{
    if (!gfx_ready())
        return;
    int wants = desktop_wants_frame();
    int dirty = shell_dirty() || shell_program_dirty_any();
    if (!wants && !dirty)
        return;
    /* A transition needs a motion frame, and output_dirty vetoes motion. The
     * full motion frame paints the current surface anyway, so forget the
     * damage flag for that one frame and let the animation advance. */
    if (wants && dirty) {
        shell_clear_dirty();
        shell_program_clear_dirty_all();
    }
    desktop_frame();
    shell_clear_dirty();
    shell_program_clear_dirty_all();
}

static void copy_str(char *dst, unsigned cap, const char *src)
{
    unsigned i = 0;
    for (; src[i] && i + 1 < cap; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

/* v0.1.588: LoadLibraryA("kernel32.dll"|"user32.dll"|"gdi32.dll"|"win32.dll")
 * returns the WIN32.DLL handle, as Windows returns a handle to its own system
 * DLL. The comparison ignores case and any directory prefix. */
int win32_system_dll(const char *raw)
{
    const char *base = raw;
    for (const char *p = raw; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    static const char *names[] = { "kernel32.dll", "user32.dll", "gdi32.dll", "winmm.dll", "advapi32.dll", "ntdll.dll", "ws2_32.dll", "win32.dll", "bcryptprimitives.dll", "bcrypt.dll", "shlwapi.dll", "ucrtbase.dll", "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "dinput8.dll", "shell32.dll", "comdlg32.dll", "comctl32.dll", "ole32.dll", "oleaut32.dll", "windowscodecs.dll", "msimg32.dll", "dwmapi.dll", "msvcrt.dll", "gdiplus.dll", "uuid.dll", "shcore.dll", "version.dll" };
    for (unsigned n = 0; n < sizeof names / sizeof names[0]; n++) {
        const char *a = base, *b = names[n];
        while (*a && *b) {
            char ca = *a, cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
            if (ca != cb) break;
            a++; b++;
        }
        if (*a == '\0' && *b == '\0')
            return 1;
    }
    /* api-ms-win-crt-*.dll : toutes les DLL UCRT pointent vers WIN32.DLL. */
    {
        const char *a = base;
        const char *pfx = "api-ms-win-crt-";
        while (*pfx) {
            char ca = *a;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
            if (ca != *pfx) break;
            a++; pfx++;
        }
        if (*pfx == '\0')
            return 1;
    }
    /* "kernel32", "user32", ... without the .dll suffix (Go's lazy DLL). */
    for (unsigned n = 0; n < sizeof names / sizeof names[0]; n++) {
        const char *a = base, *b = names[n];
        while (*a && *b && *b != '.') {
            char ca = *a, cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
            if (ca != cb) break;
            a++; b++;
        }
        if (*a == '\0' && *b == '.')
            return 1;
    }
    return 0;
}

static struct win32_class *class_for(uint64_t id)
{
    for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++)
        if (st.classes[i].used && st.classes[i].proc != 0) {
            if (id == 0xC001 + i || id == (uint64_t)(uintptr_t)&st.classes[i])
                return &st.classes[i];
        }
    return NULL;
}

/* --- upcall into ring 3 (window procedure or DllMain) ---------------- */
/* Save the syscall frame, push a return address (the SYS_WIN32_RET stub) and
 * the shadow space on the user stack, and rewrite the frame to enter `proc`
 * with the four Win64 register arguments a1..a4. */
static int prepare_upcall(struct syscall_frame *f, uint64_t proc,
                          uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                          int kind)
{
    if (proc == 0)
        return 0;
    uint64_t rsp = (f->user_rsp - 0x100) & ~0xFULL;
    rsp -= 8;                          /* entry rsp % 16 == 8, as after a call */
    if (!u_ok(rsp, 0x30, 1))
        return 0;
    uint64_t ret = st.ret_stub;
    if (!u_write(rsp, &ret, 8))
        return 0;
    uint64_t zero = 0;
    for (int i = 0; i < 4; i++)
        if (!u_write(rsp + 8 + (uint64_t)i * 8, &zero, 8))
            return 0;

    st.cb_saved = *f;
    st.cb_kind = kind;
    st.cb_active = 1;
    f->rip = proc;
    f->user_rsp = rsp;
    f->rcx = a1;
    f->rdx = a2;
    f->r8 = a3;
    f->r9 = a4;
    f->rax = 0;
    return 1;
}

static int start_upcall(struct syscall_frame *f, struct win32_window *w,
                        uint32_t msg, uint64_t wparam, uint64_t lparam, int kind)
{
    if (w == NULL)
        return 0;
    return prepare_upcall(f, w->proc, w->hwnd, msg, wparam, lparam, kind);
}

/* Return 1 when the frame was rewritten for an upcall (caller must not touch
 * f->rax after that). */
static int send_paint(struct syscall_frame *f, struct win32_window *w, int kind)
{
    serial_write("win32: WM_PAINT hwnd ");
    serial_write_hex(w->hwnd);
    serial_write("\n");
    if (!start_upcall(f, w, WM_PAINT, 0, 0, kind)) {
        serial_write("win32: upcall refused\n");
        return 0;
    }
    return 1;
}


/* --- v0.1.604: extended Win32 helpers --------------------------------- */
static int lcase_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}


static uint64_t heap_alloc_user(uint64_t bytes, int zero)
{
    if (bytes == 0)
        bytes = 16;
    bytes = (bytes + 15) & ~15ULL;
    uint64_t p = (st.heap_next + 15) & ~15ULL;
    if (p < st.heap_next || p + bytes > st.heap_end || p + bytes < p)
        return 0;
    if (zero)
        memset((void *)(uintptr_t)p, 0, (size_t)bytes);
    st.heap_next = p + bytes;
    wheap_record(p, bytes);
    return p;
}

static void raster_px(struct win32_window *w, int x, int y, uint32_t rgb)
{
    if (x >= 0 && y >= 0 && x < w->w && y < w->h)
        wraster()[y * w->w + x] = rgb;
}

static void raster_line(struct win32_window *w, int x0, int y0, int x1, int y1,
                        uint32_t rgb)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int err = dx - dy;
    for (int guard = 0; guard < 4096; guard++) {
        raster_px(w, x0, y0, rgb);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void raster_rect(struct win32_window *w, int l, int t, int r, int b,
                        uint32_t rgb)
{
    raster_line(w, l, t, r, t, rgb);
    raster_line(w, r, t, r, b, rgb);
    raster_line(w, r, b, l, b, rgb);
    raster_line(w, l, b, l, t, rgb);
}

static void raster_ellipse(struct win32_window *w, int l, int t, int r, int b,
                           uint32_t pen, uint32_t brush)
{
    int cx = (l + r) / 2, cy = (t + b) / 2;
    int rx = (r - l) / 2, ry = (b - t) / 2;
    if (rx <= 0) rx = 1;
    if (ry <= 0) ry = 1;
    for (int y = t; y <= b; y++) {
        for (int x = l; x <= r; x++) {
            long long dx = x - cx, dy = y - cy;
            long long d = dx * dx * ry * ry + dy * dy * rx * rx;
            long long rr = (long long)rx * rx * ry * ry;
            if (d <= rr)
                raster_px(w, x, y, brush);
            else if (d <= rr + (long long)(rx + ry) * (rx + ry))
                raster_px(w, x, y, pen);
        }
    }
}

static uint32_t dib_pixel(const uint8_t *row, int x, int bpp)
{
    if (bpp == 32)
        return (uint32_t)row[x * 4] | ((uint32_t)row[x * 4 + 1] << 8) |
               ((uint32_t)row[x * 4 + 2] << 16);
    if (bpp == 24)
        return (uint32_t)row[x * 3] | ((uint32_t)row[x * 3 + 1] << 8) |
               ((uint32_t)row[x * 3 + 2] << 16);
    if (bpp == 16) {
        uint16_t v = (uint16_t)(row[x * 2] | (row[x * 2 + 1] << 8));
        uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
        return ((r * 8) << 16) | ((g * 4) << 8) | (b * 8);
    }
    if (bpp == 8) {
        uint32_t v = row[x];
        return (v << 16) | (v << 8) | v;
    }
    return 0;
}

/* Draw a rectangle of a DIB into a window raster with nearest-neighbour
 * stretching. `sw/sh` is the source rectangle size, `dw/dh` the destination. */
static int dib_draw(struct win32_window *w, int dx, int dy, int dw, int dh,
                    const uint8_t *bits, int bw, int bh, int bpp, int topdown,
                    int sx, int sy, int sw, int sh)
{
    if (w == NULL || bits == NULL || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
        return 0;
    int stride = ((bw * bpp + 31) / 32) * 4;
    for (int y = 0; y < dh; y++) {
        int py = dy + y;
        if (py < 0 || py >= w->h)
            continue;
        int syy = sy + (int)((long long)y * sh / dh);
        if (syy < 0) syy = 0;
        if (syy >= bh) syy = bh - 1;
        int row = topdown ? syy : (bh - 1 - syy);
        const uint8_t *rp = bits + (size_t)row * (size_t)stride;
        for (int x = 0; x < dw; x++) {
            int px = dx + x;
            if (px < 0 || px >= w->w)
                continue;
            int sxx = sx + (int)((long long)x * sw / dw);
            if (sxx < 0 || sxx >= bw)
                continue;
            wraster()[py * w->w + px] = dib_pixel(rp, sxx, bpp);
        }
    }
    return 1;
}

static int win32_vk_scancode(uint32_t vk)
{
    if (vk >= 'A' && vk <= 'Z') {
        static const uint8_t map[26] = {
            0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25,
            0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F,
            0x11, 0x2D, 0x15, 0x2C };
        return map[vk - 'A'];
    }
    if (vk >= '0' && vk <= '9') {
        static const uint8_t map[10] = { 0x0B, 0x02, 0x03, 0x04, 0x05,
                                         0x06, 0x07, 0x08, 0x09, 0x0A };
        return map[vk - '0'];
    }
    if (vk >= 0x70 && vk <= 0x7B)
        return vk <= 0x79 ? (int)(0x3B + (vk - 0x70)) : (vk == 0x7A ? 0x57 : 0x58);
    switch (vk) {
    case 0x08: return 0x0E;   /* backspace */
    case 0x09: return 0x0F;   /* tab       */
    case 0x0D: return 0x1C;   /* enter     */
    case 0x1B: return 0x01;   /* escape    */
    case 0x20: return 0x39;   /* space     */
    case 0x25: return 0x4B;   /* left      */
    case 0x26: return 0x48;   /* up        */
    case 0x27: return 0x4D;   /* right     */
    case 0x28: return 0x50;   /* down      */
    case 0x10: return 0x2A;   /* shift     */
    case 0x11: return 0x1D;   /* control   */
    case 0x12: return 0x38;   /* alt       */
    }
    return -1;
}

static int win32_vk_down(uint32_t vk, int async)
{
    if (vk == 0x01) return async && mouse_left();
    if (vk == 0x02) return async && mouse_right();
    if (vk == 0x04) return async && mouse_middle();
    if (vk == 0x10) return keyboard_shift_down();
    if (vk == 0x11) return keyboard_ctrl_down();
    int sc = win32_vk_scancode(vk);
    return sc >= 0 ? keyboard_scancode_down(sc) : 0;
}

static struct win32_memdc *memdc_for(uint64_t h)
{
    if ((h & 0xFFFF0000ULL) != 0x90000000ULL)
        return NULL;
    unsigned i = (unsigned)(h & 0xFFFF);
    if (i >= WIN32_MAX_MEMDC || !st.memdcs[i].used)
        return NULL;
    return &st.memdcs[i];
}

static struct win32_dib *dib_for(uint64_t h)
{
    for (unsigned i = 0; i < WIN32_MAX_DIBS; i++)
        if (st.dibs[i].used && st.dibs[i].handle == h)
            return &st.dibs[i];
    return NULL;
}
/* --- lot jeux/exe 0.1.764 : surface GDI (fenetre ou DIB en memoire) ------- */
struct gdi_t {
    struct win32_window *w;   /* window raster target, NULL when a DIB */
    uint8_t *bits;            /* DIB bits when w == NULL */
    int wpx, hpx, bpp, stride, topdown;
    uint32_t pen, brush, text, bk;
    int bkmode;
    struct win32_memdc *md;
    int oy, font_h;
};

static int gdi_begin_dc(uint64_t dc, struct gdi_t *t)
{
    memset(t, 0, sizeof *t);
    struct win32_memdc *md = memdc_for(dc);
    if (md != NULL) {
        t->md = md;
        t->pen = md->pen;
        t->brush = md->brush;
        t->text = md->text;
        t->bk = md->bk;
        t->bkmode = md->bkmode;
        t->font_h = md->font_h;
        if (md->dib >= 0) {
            struct win32_dib *d = &st.dibs[md->dib];
            t->w = NULL;
            t->bits = (uint8_t *)(uintptr_t)d->bits;
            t->wpx = d->w;
            t->hpx = d->h;
            t->bpp = d->bpp;
            t->stride = d->stride;
            t->topdown = d->topdown;
            return 1;
        }
        if (st.last_win >= 0 && st.wins[st.last_win].used) {
            struct win32_window *w = &st.wins[st.last_win];
            t->w = w;
            t->wpx = w->w;
            t->hpx = w->h;
            t->bpp = 32;
            t->stride = w->w * 4;
            t->topdown = 1;
            t->oy = w->client_dy;
            t->hpx = w->h - w->client_dy;
            t->font_h = w->gdi_font_h;
            return 1;
        }
        return 0;
    }
    struct win32_window *w = win_for_dc(dc);
    if (w == NULL)
        return 0;
    t->w = w;
    t->wpx = w->w;
    t->hpx = w->h - (w->is_child ? 0 : w->client_dy);
    t->oy = w->is_child ? 0 : w->client_dy;
    t->font_h = w->gdi_font_h;
    t->bpp = 32;
    t->stride = w->w * 4;
    t->topdown = 1;
    t->pen = w->gdi_pen;
    t->brush = w->gdi_brush;
    t->text = w->gdi_text;
    t->bk = w->gdi_bk;
    t->bkmode = w->gdi_bkmode;
    return 1;
}

static void gt_px(struct gdi_t *t, int x, int y, uint32_t rgb)
{
    y += t->oy;
    if (x < 0 || y < 0 || x >= t->wpx || y >= t->hpx)
        return;
    if (t->w != NULL) {
        wraster()[y * t->wpx + x] = rgb;
        return;
    }
    if (t->bits == NULL || (t->bpp != 24 && t->bpp != 32))
        return;
    int row = t->topdown ? y : (t->hpx - 1 - y);
    uint8_t *p = t->bits + (size_t)row * (size_t)t->stride +
                 (size_t)x * (size_t)(t->bpp / 8);
    p[0] = (uint8_t)(rgb & 0xFF);
    p[1] = (uint8_t)((rgb >> 8) & 0xFF);
    p[2] = (uint8_t)((rgb >> 16) & 0xFF);
    if (t->bpp == 32)
        p[3] = 0;
}

static uint32_t gt_get(struct gdi_t *t, int x, int y)
{
    y += t->oy;
    if (x < 0 || y < 0 || x >= t->wpx || y >= t->hpx)
        return 0xFFFFFFFFu;
    if (t->w != NULL)
        return wraster()[y * t->wpx + x];
    if (t->bits == NULL || (t->bpp != 24 && t->bpp != 32))
        return 0;
    int row = t->topdown ? y : (t->hpx - 1 - y);
    uint8_t *p = t->bits + (size_t)row * (size_t)t->stride +
                 (size_t)x * (size_t)(t->bpp / 8);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static void gt_fill(struct gdi_t *t, int x0, int y0, int x1, int y1, uint32_t rgb)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > t->wpx) x1 = t->wpx;
    if (y1 > t->hpx) y1 = t->hpx;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            gt_px(t, x, y, rgb);
}

static void gt_line(struct gdi_t *t, int x0, int y0, int x1, int y1, uint32_t rgb)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int err = dx - dy;
    for (int guard = 0; guard < 4096; guard++) {
        gt_px(t, x0, y0, rgb);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void gt_rect(struct gdi_t *t, int l, int tp, int r, int b, uint32_t rgb)
{
    gt_line(t, l, tp, r, tp, rgb);
    gt_line(t, r, tp, r, b, rgb);
    gt_line(t, r, b, l, b, rgb);
    gt_line(t, l, b, l, tp, rgb);
}

static void gt_ellipse(struct gdi_t *t, int l, int tp, int r, int b,
                       uint32_t pen, uint32_t brush)
{
    int cx = (l + r) / 2, cy = (tp + b) / 2;
    int rx = (r - l) / 2, ry = (b - tp) / 2;
    if (rx <= 0) rx = 1;
    if (ry <= 0) ry = 1;
    for (int y = tp; y <= b; y++) {
        for (int x = l; x <= r; x++) {
            long long dx = x - cx, dy = y - cy;
            long long d = dx * dx * ry * ry + dy * dy * rx * rx;
            long long rr = (long long)rx * rx * ry * ry;
            if (d <= rr)
                gt_px(t, x, y, brush);
            else if (d <= rr + (long long)(rx + ry) * (rx + ry))
                gt_px(t, x, y, pen);
        }
    }
}

static void gt_text(struct gdi_t *t, int x, int y, const char *s, uint32_t rgb)
{
    int sc = t->font_h >= 16 ? 2 : 1;
    for (; *s; s++, x += 8 * sc) {
        const uint8_t *rows = wc_font8[(unsigned char)*s];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = rows[row];
            for (int col = 0; col < 8; col++)
                if (bits & (1u << col))
                    for (int sy = 0; sy < sc; sy++)
                        for (int sx = 0; sx < sc; sx++)
                            gt_px(t, x + col * sc + sx, y + row * sc + sy, rgb);
        }
    }
}


/* PS/2 set-1 scancode (0x80|n for E0 keys) -> Windows virtual-key code. */
static uint32_t win32_vk_from_scancode(uint8_t base)
{
    if (base >= 0x3B && base <= 0x44) return 0x70 + (uint32_t)(base - 0x3B); /* F1..F10 */
    switch (base) {
    case 0x02: return '1';
    case 0x03: return '2';
    case 0x04: return '3';
    case 0x05: return '4';
    case 0x06: return '5';
    case 0x07: return '6';
    case 0x08: return '7';
    case 0x09: return '8';
    case 0x0A: return '9';
    case 0x0B: return '0';
    case 0x01: return 0x1B;   /* escape */
    case 0x0E: return 0x08;   /* backspace */
    case 0x0F: return 0x09;   /* tab */
    case 0x10: return 0x51;   /* Q */
    case 0x11: return 0x57;   /* W */
    case 0x12: return 0x45;   /* E */
    case 0x13: return 0x52;   /* R */
    case 0x14: return 0x54;   /* T */
    case 0x15: return 0x59;   /* Y */
    case 0x16: return 0x55;   /* U */
    case 0x17: return 0x49;   /* I */
    case 0x18: return 0x4F;   /* O */
    case 0x19: return 0x50;   /* P */
    case 0x1C: return 0x0D;   /* enter */
    case 0x1E: return 0x41;   /* A */
    case 0x1F: return 0x53;   /* S */
    case 0x20: return 0x44;   /* D */
    case 0x21: return 0x46;   /* F */
    case 0x22: return 0x47;   /* G */
    case 0x23: return 0x48;   /* H */
    case 0x24: return 0x4A;   /* J */
    case 0x25: return 0x4B;   /* K */
    case 0x26: return 0x4C;   /* L */
    case 0x2C: return 0x5A;   /* Z */
    case 0x2D: return 0x58;   /* X */
    case 0x2E: return 0x43;   /* C */
    case 0x2F: return 0x56;   /* V */
    case 0x30: return 0x42;   /* B */
    case 0x31: return 0x4E;   /* N */
    case 0x32: return 0x4D;   /* M */
    case 0x39: return 0x20;   /* space */
    case 0x0C: return 0xBD;   /* - */
    case 0x0D: return 0xBB;   /* = / + */
    case 0x1A: return 0xDB;   /* [ */
    case 0x1B: return 0xDD;   /* ] */
    case 0x27: return 0xBA;   /* ; */
    case 0x28: return 0xDE;   /* ' */
    case 0x29: return 0xC0;   /* ` */
    case 0x2B: return 0xDC;   /* \ */
    case 0x33: return 0xBC;   /* , */
    case 0x34: return 0xBE;   /* . */
    case 0x35: return 0xBF;   /* / */
    case 0x37: return 0x6A;   /* keypad * */
    case 0x4A: return 0x6D;   /* keypad - */
    case 0x4E: return 0x6B;   /* keypad + */
    case 0x80 | 0x48: return 0x26; /* up */
    case 0x80 | 0x50: return 0x28; /* down */
    case 0x80 | 0x4B: return 0x25; /* left */
    case 0x80 | 0x4D: return 0x27; /* right */
    case 0x80 | 0x47: return 0x24; /* home */
    case 0x80 | 0x4F: return 0x23; /* end */
    case 0x80 | 0x53: return 0x2E; /* delete */
    }
    return 0;
}

/* Drain the PS/2 raw ring into WM_KEYDOWN messages for the most recent
 * Win32 window, the same way the message queue already carries WM_TIMER,
 * WM_PAINT and PostMessageA messages. */
static void win32_pump_keys(void)
{
    struct win32_window *focus = NULL;
    if (st.focus_hwnd != 0)
        focus = win_for(st.focus_hwnd);
    if (focus == NULL && st.last_win >= 0 && st.wins[st.last_win].used)
        focus = &st.wins[st.last_win];
    if (focus == NULL || !focus->used)
        return;
    struct win32_window *top = focus;
    while (top != NULL && top->is_child)
        top = win_for(top->parent);
    if (top == NULL || !top->visible)
        return;
    int ev;
    while ((ev = keyboard_take_raw()) >= 0) {
        int down = (ev & 0x100) != 0;
        uint8_t sc = (uint8_t)(ev & 0xFF);
        if (sc == 0x2A || sc == 0x36) {
            st.kbd_shift = down;
            continue;
        }
        uint32_t vk = win32_vk_from_scancode(sc);
        if (vk == 0 || st.msg_count >= WIN32_MAX_MSGS)
            continue;
        struct win32_pmsg *m = &st.msgs[st.msg_count++];
        m->hwnd = focus->hwnd;
        m->msg = down ? 0x0100 : 0x0101;   /* WM_KEYDOWN / WM_KEYUP */
        m->wparam = vk;
        m->lparam = down ? (1ULL | (st.kbd_shift ? (1ULL << 29) : 0))
                         : (0xC0000001ULL | (st.kbd_shift ? (1ULL << 29) : 0));
        serial_write(down ? "win32: WM_KEYDOWN " : "win32: WM_KEYUP ");
        serial_write_dec(vk);
        serial_write("\n");
    }
}

static int win32_pop_msg(struct win32_pmsg *out, int remove)
{
    if (st.msg_count > 0) {
        *out = st.msgs[0];
        if (remove) {
            for (int i = 1; i < st.msg_count; i++)
                st.msgs[i - 1] = st.msgs[i];
            st.msg_count--;
        }
        return 1;
    }
    uint64_t now = timer_ticks();
    for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++) {
        struct win32_timer *t = &st.timers[i];
        if (t->used && t->interval > 0 && now >= t->due) {
            out->msg = 0x0113;          /* WM_TIMER */
            out->hwnd = t->hwnd;
            out->wparam = t->id;
            out->lparam = t->proc;
            if (remove)
                t->due = now + (t->interval + 9) / 10;
            return 1;
        }
    }
    if (remove && !st.quit_posted && !st.paint_posted && st.last_win >= 0 &&
        st.wins[st.last_win].used) {
        st.paint_posted = 1;
        out->msg = WM_PAINT;
        out->hwnd = st.wins[st.last_win].hwnd;
        out->wparam = 0;
        out->lparam = 0;
        return 1;
    }
    return 0;
}

static void msg_to_user(uint8_t *msg, const struct win32_pmsg *m)
{
    memset(msg, 0, 48);
    uint32_t message = m->msg;
    memcpy(msg, &m->hwnd, 8);
    memcpy(msg + 8, &message, 4);
    memcpy(msg + 16, &m->wparam, 8);
    memcpy(msg + 24, &m->lparam, 8);
    uint32_t t = (uint32_t)(timer_ticks() * 10);
    memcpy(msg + 32, &t, 4);
}

static int console_emit_w(uint64_t ubuf, uint64_t chars, uint64_t written_ptr)
{
    if (chars > 2048)
        chars = 2048;
    char out[4096];
    unsigned o = 0;
    for (uint64_t i = 0; i < chars && o + 4 < sizeof out; i++) {
        uint16_t ch = 0;
        if (!u_read(ubuf + i * 2, &ch, 2))
            return 0;
        if (ch < 0x80) {
            out[o++] = (char)ch;
        } else if (ch < 0x800) {
            out[o++] = (char)(0xC0 | (ch >> 6));
            out[o++] = (char)(0x80 | (ch & 0x3F));
        } else {
            out[o++] = (char)(0xE0 | (ch >> 12));
            out[o++] = (char)(0x80 | ((ch >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (ch & 0x3F));
        }
    }
    vfs_write(1, out, o);
    if (written_ptr != 0) {
        uint32_t n = (uint32_t)chars;
        if (!u_write(written_ptr, &n, 4))
            return 0;
    }
    return 1;
}

/* --- Win32 API implementations --------------------------------------- */
/* --- VirtualAlloc arena (v0.1.605, protections/libération 0.1.898) ----
 * Go's runtime reserves large address ranges and commits pages on demand.
 * The arena sits between the thread stacks and the end of the 2 GiB user
 * window; reserved pages cost nothing until committed.  Committed pages own
 * a real physical frame, carry the requested PAGE_* protection in their PTE,
 * and are unmapped and returned to the PMM by MEM_DECOMMIT, MEM_RELEASE and
 * win32_end(). */
#define VALLOC_BASE      0x71000000ULL   /* small reserves, below the kernel fence */
#define VALLOC_END       0x80000000ULL
#define VALLOC_BIG_BASE  0x20000000ULL   /* 512 MiB gap: Go page summary reserve */
#define VALLOC_BIG_END   0x40000000ULL
#define VALLOC_MAX_PAGES 8192
#define VALLOC_MAX_ALLOC 512
#define VALLOC_PAGE_NOACCESS       0x01u
#define VALLOC_PAGE_READONLY       0x02u
#define VALLOC_PAGE_READWRITE      0x04u
#define VALLOC_PAGE_WRITECOPY      0x08u
#define VALLOC_PAGE_EXECUTE        0x10u
#define VALLOC_PAGE_EXECUTE_READ   0x20u
#define VALLOC_PAGE_EXECUTE_READWRITE 0x40u
#define VALLOC_PAGE_EXECUTE_WRITECOPY 0x80u
struct valloc_page { uint64_t va, phys; uint32_t prot; };
static struct valloc_page vpages[VALLOC_MAX_PAGES];
static unsigned nvpages;
struct valloc_alloc { uint64_t base, size; };
static struct valloc_alloc vallas[VALLOC_MAX_ALLOC];
static unsigned nvallas;
static uint64_t valloc_next = VALLOC_BASE;
static uint64_t valloc_big_next = VALLOC_BIG_BASE;

static int valloc_addr_ok(uint64_t addr)
{
    return (addr >= VALLOC_BASE && addr < VALLOC_END) ||
           (addr >= VALLOC_BIG_BASE && addr < VALLOC_BIG_END) ||
           (addr >= 0x100000000ULL && addr < WIN32_ADDR_LIMIT);
}

static int valloc_find_page(uint64_t va)
{
    for (unsigned i = 0; i < nvpages; i++)
        if (vpages[i].va == va)
            return (int)i;
    return -1;
}

static int valloc_alloc_index(uint64_t va)
{
    for (unsigned i = 0; i < nvallas; i++)
        if (va >= vallas[i].base && va < vallas[i].base + vallas[i].size)
            return (int)i;
    return -1;
}

static int valloc_alloc_exact(uint64_t base)
{
    for (unsigned i = 0; i < nvallas; i++)
        if (vallas[i].base == base)
            return (int)i;
    return -1;
}

static int valloc_record_alloc(uint64_t base, uint64_t size)
{
    if (size == 0 || base + size < base)
        return 0;
    if (valloc_alloc_exact(base) >= 0)
        return 1;
    if (nvallas >= VALLOC_MAX_ALLOC)
        return 0;
    vallas[nvallas].base = base;
    vallas[nvallas].size = size;
    nvallas++;
    return 1;
}

static int valloc_prot_ok(uint32_t prot)
{
    if (prot & ~0x7FFu)
        return 0;
    switch (prot & 0xFFu) {
    case VALLOC_PAGE_NOACCESS:
    case VALLOC_PAGE_READONLY:
    case VALLOC_PAGE_READWRITE:
    case VALLOC_PAGE_WRITECOPY:
    case VALLOC_PAGE_EXECUTE:
    case VALLOC_PAGE_EXECUTE_READ:
    case VALLOC_PAGE_EXECUTE_READWRITE:
    case VALLOC_PAGE_EXECUTE_WRITECOPY:
        return 1;
    default:
        return 0;
    }
}

static uint64_t valloc_pte(uint32_t prot)
{
    uint32_t b = prot & 0xFFu;
    int wr = b == VALLOC_PAGE_READWRITE || b == VALLOC_PAGE_WRITECOPY ||
             b == VALLOC_PAGE_EXECUTE_READWRITE ||
             b == VALLOC_PAGE_EXECUTE_WRITECOPY;
    int ex = b == VALLOC_PAGE_EXECUTE || b == VALLOC_PAGE_EXECUTE_READ ||
             b == VALLOC_PAGE_EXECUTE_READWRITE ||
             b == VALLOC_PAGE_EXECUTE_WRITECOPY;
    return PTE_USER | (wr ? PTE_WRITE : 0) | (ex ? 0 : PTE_NX);
}

static int valloc_apply_page(unsigned i)
{
    if ((vpages[i].prot & 0xFFu) == VALLOC_PAGE_NOACCESS) {
        paging_unmap_page(vpages[i].va);
        return 1;
    }
    return paging_map_page(vpages[i].va, vpages[i].phys,
                           valloc_pte(vpages[i].prot)) == 0;
}

static int valloc_commit(uint64_t start, uint64_t end, uint32_t prot)
{
    start &= ~0xFFFULL;
    end = (end + 0xFFFULL) & ~0xFFFULL;
    if (end <= start) return 0;
    unsigned mark = nvpages;
    for (uint64_t va = start; va < end; va += 0x1000) {
        if (valloc_find_page(va) >= 0)
            continue;
        if (nvpages >= VALLOC_MAX_PAGES)
            goto fail;
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            goto fail;
        memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 0x1000);
        if ((prot & 0xFFu) != VALLOC_PAGE_NOACCESS &&
            paging_map_page(va, phys, valloc_pte(prot)) != 0) {
            pmm_free_frame(phys);
            goto fail;
        }
        vpages[nvpages].va = va;
        vpages[nvpages].phys = phys;
        vpages[nvpages].prot = prot;
        nvpages++;
    }
    return 1;
fail:
    while (nvpages > mark) {
        nvpages--;
        paging_unmap_page(vpages[nvpages].va);
        pmm_free_frame(vpages[nvpages].phys);
    }
    return 0;
}

static int valloc_free_range(uint64_t base, uint64_t size)
{
    if (size == 0) return 0;
    uint64_t start = base & ~0xFFFULL;
    uint64_t end = base + size;
    if (end < base) return 0;
    end = (end + 0xFFFULL) & ~0xFFFULL;
    unsigned w = 0;
    for (unsigned i = 0; i < nvpages; i++) {
        if (vpages[i].va >= start && vpages[i].va < end) {
            paging_unmap_page(vpages[i].va);
            pmm_free_frame(vpages[i].phys);
        } else {
            vpages[w++] = vpages[i];
        }
    }
    nvpages = w;
    return 1;
}

static void valloc_query(uint64_t addr, uint64_t arena_end,
                         uint64_t *allocbase, uint64_t *region,
                         uint32_t *protect, uint32_t *state, uint32_t *type)
{
    uint64_t base = addr & ~0xFFFULL;
    int pi = valloc_find_page(base);
    if (pi >= 0) {
        int ai = valloc_alloc_index(base);
        *allocbase = ai >= 0 ? vallas[ai].base : 0;
        *region = 0x1000;
        *protect = vpages[pi].prot;
        *state = 0x1000u;          /* MEM_COMMIT */
        *type = 0x20000u;          /* MEM_PRIVATE */
        return;
    }
    int ai = valloc_alloc_index(base);
    if (ai >= 0) {
        *allocbase = vallas[ai].base;
        *region = vallas[ai].base + vallas[ai].size - base;
        *protect = VALLOC_PAGE_NOACCESS;
        *state = 0x2000u;          /* MEM_RESERVE */
        *type = 0;
        return;
    }
    *allocbase = 0;
    *region = arena_end > base ? arena_end - base : 0;
    *protect = VALLOC_PAGE_NOACCESS;
    *state = 0x10000u;             /* MEM_FREE */
    *type = 0;
}

static void valloc_reset(void)
{
    for (unsigned i = 0; i < nvpages; i++) {
        paging_unmap_page(vpages[i].va);
        pmm_free_frame(vpages[i].phys);
    }
    nvpages = 0;
    nvallas = 0;
    valloc_next = VALLOC_BASE;
    valloc_big_next = VALLOC_BIG_BASE;
}

/* --- lot jeux/exe 0.1.764 : tri, tubes, sections, environnement, _popen ---
 * Everything below is reached through win32_compat_call() from api_call().
 * The UCRT qsort comparator and qsort/bsearch loops are implemented in the
 * kernel runtime with real upcalls into the program's comparator. */

/* ---- qsort / bsearch via upcalls into the user comparator ---- */
#define WSORT_QSORT   1
#define WSORT_BSEARCH 2
#define CB_SORT       12
struct wsort_state {
    int active, kind;
    uint64_t base, n, width, cmp, key;
    uint64_t i, j, mid;
    uint64_t result;
};
static struct wsort_state wsort;

static void sort_elem_addr(uint64_t idx, uint64_t *out)
{
    *out = wsort.base + idx * wsort.width;
}

/* Rewrite `f` to call the comparator for the next comparison. Returns 1 when
 * an upcall was prepared, 0 when the sort is complete (wsort.result is set). */
static int sort_launch(struct syscall_frame *f)
{
    if (wsort.kind == WSORT_QSORT) {
        while (wsort.i < wsort.n) {
            if (wsort.j == 0) {
                wsort.i++;
                wsort.j = wsort.i;
                continue;
            }
            uint64_t a = 0, b = 0;
            sort_elem_addr(wsort.j - 1, &a);
            sort_elem_addr(wsort.j, &b);
            serial_write("ucrt: qsort compare ");
            serial_write_dec(wsort.j);
            serial_write("\n");
            if (prepare_upcall(f, wsort.cmp, a, b, 0, 0, CB_SORT))
                return 1;
            wsort.i = wsort.n;
            break;
        }
        wsort.result = 0;
        wsort.active = 0;
        return 0;
    }
    /* bsearch: lo = i, hi = j */
    if (wsort.i < wsort.j) {
        wsort.mid = (wsort.i + wsort.j) / 2;
        uint64_t e = 0;
        sort_elem_addr(wsort.mid, &e);
        serial_write("ucrt: bsearch compare mid ");
        serial_write_dec(wsort.mid);
        serial_write("\n");
        if (prepare_upcall(f, wsort.cmp, wsort.key, e, 0, 0, CB_SORT))
            return 1;
    }
    /* result is 0 for "not found" or the element address set by sort_apply */
    wsort.active = 0;
    return 0;
}

static void sort_apply(int32_t r)
{
    if (wsort.kind == WSORT_QSORT) {
        if (r > 0) {
            uint64_t a = 0, b = 0;
            sort_elem_addr(wsort.j - 1, &a);
            sort_elem_addr(wsort.j, &b);
            uint8_t *ta = (uint8_t *)kmalloc((size_t)wsort.width);
            uint8_t *tb = (uint8_t *)kmalloc((size_t)wsort.width);
            if (ta != NULL && tb != NULL &&
                u_read(a, ta, wsort.width) && u_read(b, tb, wsort.width) &&
                u_write(a, tb, wsort.width) && u_write(b, ta, wsort.width)) {
                /* swapped */
            }
            if (ta != NULL) kfree(ta);
            if (tb != NULL) kfree(tb);
            wsort.j--;
        } else {
            wsort.i++;
            wsort.j = wsort.i;
        }
        return;
    }
    if (r == 0) {
        wsort.result = wsort.base + wsort.mid * wsort.width;
        wsort.i = wsort.j;
    } else if (r < 0) {
        wsort.j = wsort.mid;
    } else {
        wsort.i = wsort.mid + 1;
    }
}

int64_t win32_qsort_call(struct syscall_frame *f, uint64_t base, uint64_t num,
                         uint64_t width, uint64_t cmp, int *upcalled)
{
    if (base == 0 || width == 0 || cmp == 0 || num <= 1)
        return 0;
    if (width > 4096 || num > 65536 || !u_ok(base, num * width, 1))
        return 0;
    memset(&wsort, 0, sizeof wsort);
    wsort.active = 1;
    wsort.kind = WSORT_QSORT;
    wsort.base = base;
    wsort.n = num;
    wsort.width = width;
    wsort.cmp = cmp;
    wsort.i = 1;
    wsort.j = 1;
    if (sort_launch(f))
        *upcalled = 1;
    return 0;
}

static int64_t win32_bsearch_call(struct syscall_frame *f, uint64_t key,
                                  uint64_t base, uint64_t num, uint64_t width,
                                  uint64_t cmp, int *upcalled)
{
    if (base == 0 || width == 0 || cmp == 0 || num == 0)
        return 0;
    if (width > 4096 || num > 65536 || !u_ok(base, num * width, 0))
        return 0;
    memset(&wsort, 0, sizeof wsort);
    wsort.active = 1;
    wsort.kind = WSORT_BSEARCH;
    wsort.base = base;
    wsort.n = num;
    wsort.width = width;
    wsort.cmp = cmp;
    wsort.key = key;
    wsort.i = 0;
    wsort.j = num;
    if (sort_launch(f)) {
        *upcalled = 1;
        return 0;
    }
    return (int64_t)wsort.result;
}

/* ---- Win32 anonymous pipes (CreatePipe, _popen) ---- */
#define WIN32_MAX_PIPES 8
#define WIN32_PIPE_CAP  65536
struct win32_pipe {
    int used;
    int rref, wref;
    uint8_t *buf;
    uint32_t len;
};
static struct win32_pipe wpipes[WIN32_MAX_PIPES];
static char wpopen_cmd[WIN32_MAX_PIPES][256];
static int  wpopen_mode[WIN32_MAX_PIPES];
static int  wpopen_exit[WIN32_MAX_PIPES];

static int wpipe_alloc(void)
{
    for (unsigned i = 0; i < WIN32_MAX_PIPES; i++) {
        if (wpipes[i].used)
            continue;
        uint8_t *b = (uint8_t *)kmalloc(WIN32_PIPE_CAP);
        if (b == NULL)
            return -1;
        memset(&wpipes[i], 0, sizeof wpipes[i]);
        wpipes[i].used = 1;
        wpipes[i].rref = 1;
        wpipes[i].wref = 1;
        wpipes[i].buf = b;
        wpipes[i].len = 0;
        return (int)i;
    }
    return -1;
}

static void wpipe_free(int idx)
{
    if (idx < 0 || idx >= WIN32_MAX_PIPES || !wpipes[idx].used)
        return;
    if (wpipes[idx].buf != NULL)
        kfree(wpipes[idx].buf);
    memset(&wpipes[idx], 0, sizeof wpipes[idx]);
}

static int wpipe_decode(uint64_t h, uint64_t base, int *idx, int *is_write)
{
    if (h < base)
        return 0;
    uint64_t v = h - base;
    if (v >= WIN32_MAX_PIPES * 2)
        return 0;
    *idx = (int)(v >> 1);
    *is_write = (int)(v & 1);
    return wpipes[*idx].used;
}

void win32_pipe_feed(int id, const char *data, uint64_t len)
{
    if (id < 0 || id >= WIN32_MAX_PIPES || !wpipes[id].used || data == NULL)
        return;
    struct win32_pipe *p = &wpipes[id];
    if (p->len >= WIN32_PIPE_CAP)
        return;
    uint64_t room = (uint64_t)WIN32_PIPE_CAP - p->len;
    if (len > room)
        len = room;
    memcpy(p->buf + p->len, data, (size_t)len);
    p->len += (uint32_t)len;
}

static int64_t wpipe_read_idx(int idx, void *dst, uint64_t len)
{
    struct win32_pipe *p = &wpipes[idx];
    if (len > p->len)
        len = p->len;
    if (len > 0) {
        memcpy(dst, p->buf, (size_t)len);
        memmove(p->buf, p->buf + len, (size_t)(p->len - len));
        p->len -= (uint32_t)len;
    }
    return (int64_t)len;
}

static int64_t wpipe_write_idx(int idx, const void *src, uint64_t len)
{
    struct win32_pipe *p = &wpipes[idx];
    uint64_t room = (uint64_t)WIN32_PIPE_CAP - p->len;
    if (len > room)
        len = room;
    if (len > 0) {
        memcpy(p->buf + p->len, src, (size_t)len);
        p->len += (uint32_t)len;
    }
    return (int64_t)len;
}

int64_t win32_pipe_fd_read(int fd, void *dst, uint64_t len)
{
    int idx = 0, wr = 0;
    if (!wpipe_decode((uint64_t)(uint32_t)fd, WIN32_PIPE_FD_BASE, &idx, &wr) || wr)
        return -1;
    return wpipe_read_idx(idx, dst, len);
}

int64_t win32_pipe_fd_write(int fd, const void *src, uint64_t len)
{
    int idx = 0, wr = 0;
    if (!wpipe_decode((uint64_t)(uint32_t)fd, WIN32_PIPE_FD_BASE, &idx, &wr) || !wr)
        return -1;
    return wpipe_write_idx(idx, src, len);
}

int win32_pipe_fd_close(int fd)
{
    int idx = 0, wr = 0;
    if (!wpipe_decode((uint64_t)(uint32_t)fd, WIN32_PIPE_FD_BASE, &idx, &wr))
        return -1;
    struct win32_pipe *p = &wpipes[idx];
    if (wr) { if (p->wref > 0) p->wref--; }
    else    { if (p->rref > 0) p->rref--; }
    if (p->rref <= 0 && p->wref <= 0)
        wpipe_free(idx);
    return 0;
}

/* ---- CreateFileMappingA / MapViewOfFile : shared sections ---- */
#define WIN32_MAX_SECTIONS 6
#define WIN32_SECTION_PAGES 256
#define WIN32_VIEW_BASE   0x68000000ULL
#define WIN32_VIEW_STRIDE 0x00200000ULL
struct win32_section {
    int used, named, handles, views;
    int file_backed;
    char name[64];
    char path[128];
    uint64_t file_size;
    uint32_t npages;
    uint64_t frames[WIN32_SECTION_PAGES];
};
static struct win32_section wsecs[WIN32_MAX_SECTIONS];

static const char *wsec_label(const struct win32_section *s)
{
    if (s->name[0])
        return s->name;
    if (s->file_backed)
        return s->path;
    return "";
}

static void wsec_flush_file(struct win32_section *s)
{
    if (!s->used || !s->file_backed || s->path[0] == '\0')
        return;
    int64_t fd = vfs_open_flags(s->path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return;
    uint64_t remaining = s->file_size;
    for (uint32_t i = 0; i < s->npages && remaining > 0; i++) {
        uint64_t chunk = remaining > 4096 ? 4096 : remaining;
        vfs_write((int)fd, (const void *)(uintptr_t)pmm_phys_to_virt(s->frames[i]), chunk);
        remaining -= chunk;
    }
    vfs_close((int)fd);
    serial_write("win32: flushed file mapping '");
    serial_write(s->path);
    serial_write("' ");
    serial_write_dec(s->file_size);
    serial_write(" bytes\n");
}


static struct win32_section *wsec_for_handle(uint64_t h)
{
    if (h < 0x6B000000ULL)
        return NULL;
    uint64_t i = h - 0x6B000000ULL;
    if (i >= WIN32_MAX_SECTIONS || !wsecs[i].used)
        return NULL;
    return &wsecs[i];
}

static void wsec_free_frames(struct win32_section *s)
{
    for (uint32_t i = 0; i < s->npages && i < WIN32_SECTION_PAGES; i++) {
        if (s->frames[i] != 0) {
            pmm_free_frame(s->frames[i]);
            s->frames[i] = 0;
        }
    }
}

/* v0.1.830: per-process section handles. The section registry itself is
 * kernel-wide (not part of a process snapshot), so a cooperative child can
 * open a named section by name and map the same physical frames. */
static void wsec_track(uint64_t h)
{
    if (st.sec_n < (int)(sizeof st.sec_list / sizeof st.sec_list[0]))
        st.sec_list[st.sec_n++] = h;
}

static void wsec_untrack(uint64_t h)
{
    for (int i = 0; i < st.sec_n; i++) {
        if (st.sec_list[i] == h) {
            for (int k = i; k + 1 < st.sec_n; k++)
                st.sec_list[k] = st.sec_list[k + 1];
            st.sec_n--;
            return;
        }
    }
}

/* The object lives while a handle or a view exists. The last release (close
 * of the last handle or unmap of the last view) frees the frames and the name,
 * as on Windows. File-backed sections are flushed before they are freed. */
static void wsec_free_if_idle(struct win32_section *s)
{
    if (!s->used || s->handles > 0 || s->views > 0)
        return;
    if (s->file_backed)
        wsec_flush_file(s);
    wsec_free_frames(s);
    memset(s, 0, sizeof *s);
}

/* ---- GetEnvironmentStringsA : the real shell-session environment ---- */
static int64_t win32_env_strings_a(void)
{
    if (st.env_block_a == 0) {
        char tmp[256];
        uint64_t size = 0;
        int count = 0;
        int n = shell_env_count();
        for (int i = 0; i < n; i++) {
            int l = shell_env_at(i, tmp, (int)sizeof tmp);
            if (l > 0) {
                size += (uint64_t)l + 1;
                count++;
            }
        }
        if (size == 0)
            size = 1;
        uint64_t p = heap_alloc_user(size + 1, 1);
        if (p == 0) { st.last_error = 8; return 0; }
        uint64_t off = 0;
        for (int i = 0; i < n; i++) {
            int l = shell_env_at(i, tmp, (int)sizeof tmp);
            if (l <= 0)
                continue;
            u_write(p + off, tmp, (uint64_t)l + 1);
            off += (uint64_t)l + 1;
        }
        st.env_block_a = p;
        st.env_a_count = count;
        serial_write("win32: GetEnvironmentStringsA ");
        serial_write_dec((uint64_t)count);
        serial_write(" entries\n");
    }
    return (int64_t)st.env_block_a;
}

/* ---- _popen / _pclose ---- */
static int64_t win32_popen_call(uint64_t ucmd, uint64_t umode)
{
    char cmd[256], mode[8];
    if (u_cstr(ucmd, cmd, sizeof cmd) < 0 || u_cstr(umode, mode, sizeof mode) < 0)
        return 0;
    if (mode[0] != 'r' && mode[0] != 'w')
        return 0;
    int idx = wpipe_alloc();
    if (idx < 0)
        return 0;
    int n = 0;
    for (; cmd[n] && n < 255; n++)
        wpopen_cmd[idx][n] = cmd[n];
    wpopen_cmd[idx][n] = '\0';
    wpopen_mode[idx] = mode[0];
    wpopen_exit[idx] = -1;

    int wrmode = (mode[0] == 'w');
    int fd = (int)(WIN32_PIPE_FD_BASE + (uint64_t)idx * 2 + (wrmode ? 1 : 0));
    uint64_t stream = heap_alloc_user(64, 1);
    if (stream == 0) { wpipe_free(idx); return 0; }
    int32_t f32 = fd, owned = 1, code32 = -1;
    u_write(stream, &f32, 4);
    u_write(stream + 12, &owned, 4);
    u_write(stream + 16, &code32, 4);

    if (!wrmode) {
        int code = -1;
        if (shell_popen_run(cmd, NULL, 0, idx, &code) != 0) {
            wpipe_free(idx);
            return 0;
        }
        wpopen_exit[idx] = code;
        code32 = code;
        u_write(stream + 16, &code32, 4);
        serial_write("ucrt: _popen '");
        serial_write(cmd);
        serial_write("' mode 'r' exit ");
        serial_write_signed(code);
        serial_write(" bytes ");
        serial_write_dec((uint64_t)wpipes[idx].len);
        serial_write("\n");
    } else {
        serial_write("ucrt: _popen '");
        serial_write(cmd);
        serial_write("' mode 'w'\n");
    }
    return (int64_t)stream;
}

static int64_t win32_pclose_call(uint64_t stream)
{
    if (stream == 0)
        return -1;
    int32_t fd = -1, code = -1;
    if (!u_read(stream, &fd, 4))
        return -1;
    u_read(stream + 16, &code, 4);
    int idx = 0, wr = 0;
    if (!wpipe_decode((uint64_t)(uint32_t)fd, WIN32_PIPE_FD_BASE, &idx, &wr)) {
        int32_t dead = -1;
        u_write(stream, &dead, 4);
        return -1;
    }
    if (wpopen_mode[idx] == 'w') {
        struct win32_pipe *p = &wpipes[idx];
        int rc = -1;
        if (shell_popen_run(wpopen_cmd[idx], (const char *)p->buf, (int)p->len,
                            -1, &rc) != 0)
            rc = -1;
        wpopen_exit[idx] = rc;
        code = rc;
        serial_write("ucrt: _pclose '");
        serial_write(wpopen_cmd[idx]);
        serial_write("' mode 'w' exit ");
        serial_write_signed(code);
        serial_write("\n");
    }
    wpipe_free(idx);
    int32_t dead = -1;
    u_write(stream, &dead, 4);
    serial_write("ucrt: _pclose exit ");
    serial_write_signed(code);
    serial_write("\n");
    return (int64_t)code;
}

/* ---- dispatch for the nine new APIs of lot 0.1.764 ---- */
/* ---- lot 0.1.768 : helpers for file dates, search, temp files and GDI ---- */
static uint64_t win32_unix_to_filetime(uint64_t sec)
{
    return (sec + 11644473600ULL) * 10000000ULL;
}

static int win32_wild_match(const char *p, const char *n)
{
    while (*p) {
        if (*p == '*') {
            while (*p == '*')
                p++;
            if (*p == '\0')
                return 1;
            for (; *n; n++)
                if (win32_wild_match(p, n))
                    return 1;
            return 0;
        }
        if (*p == '?') {
            if (*n == '\0')
                return 0;
            p++;
            n++;
            continue;
        }
        char a = *p, b = *n;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return 0;
        p++;
        n++;
    }
    return *n == '\0';
}

static void win32_find_fill(const char *full, const char *name,
                            const struct wc_dirent *de, uint8_t *fd)
{
    memset(fd, 0, 320);
    uint32_t attr = (de->flags & WC_ENTRY_DIR) ? 0x10u : 0xA0u;
    struct wc_stat stt;
    int have = vfs_stat(full, &stt) == 0;
    if (full[0] && vfs_is_readonly(full))
        attr |= 1u;
    if ((de->flags & WC_ENTRY_HIDDEN) || (full[0] && vfs_is_hidden(full)))
        attr |= 2u;
    if (full[0] && vfs_is_system(full))
        attr |= 4u;
    uint64_t size = have ? stt.size : de->size;
    uint64_t ct = have ? win32_unix_to_filetime(stt.ctime ? stt.ctime : stt.mtime) : 0;
    uint64_t at = have ? win32_unix_to_filetime(stt.atime ? stt.atime : stt.mtime) : 0;
    uint64_t wt = have ? win32_unix_to_filetime(stt.mtime) : 0;
    uint32_t hi = (uint32_t)(size >> 32), lo = (uint32_t)size;
    memcpy(fd, &attr, 4);
    memcpy(fd + 4, &ct, 8);
    memcpy(fd + 12, &at, 8);
    memcpy(fd + 20, &wt, 8);
    memcpy(fd + 28, &hi, 4);
    memcpy(fd + 32, &lo, 4);
    copy_str((char *)fd + 44, 260, name);
}

static int win32_resolve_full(const char *raw, char *out, unsigned cap)
{
    char joined[256], norm[256];
    if (raw[0] == '/' || (raw[0] && raw[1] == ':')) {
        copy_str(joined, sizeof joined, raw);
    } else {
        const char *cwd = proc_getcwd();
        if (cwd == NULL)
            cwd = "/";
        unsigned n = 0;
        while (cwd[n] && n + 2 < sizeof joined) {
            joined[n] = cwd[n];
            n++;
        }
        if (n == 0 || joined[n - 1] != '/')
            joined[n++] = '/';
        for (unsigned i = 0; raw[i] && n + 1 < sizeof joined; i++)
            joined[n++] = raw[i];
        joined[n] = '\0';
    }
    if (win32_normalize_path(joined, norm, sizeof norm) != 0)
        return -1;
    unsigned o = 0;
    unsigned i = 0;
    if (norm[1] == ':') {
        out[o++] = norm[0];
        out[o++] = ':';
        i = 2;
    }
    while (norm[i] == '/')
        i++;
    while (norm[i] && o + 2 < cap) {
        unsigned start = i;
        while (norm[i] && norm[i] != '/')
            i++;
        unsigned len = i - start;
        if (len == 1 && norm[start] == '.')
            ;
        else if (len == 2 && norm[start] == '.' && norm[start + 1] == '.') {
            while (o > 0 && out[o - 1] != '/')
                o--;
            if (o > 0 && !(o == 3 && out[1] == ':'))
                o--;
            if (o == 0 && out[0] != '\0' && out[1] != ':')
                o = 0;
        } else {
            out[o++] = '/';
            for (unsigned k = 0; k < len && o + 1 < cap; k++)
                out[o++] = norm[start + k];
        }
        while (norm[i] == '/')
            i++;
    }
    if (o == 0 || (o == 2 && out[1] == ':'))
        out[o++] = '/';
    out[o] = '\0';
    return (int)o;
}

static uint32_t win32_syscolor(uint64_t idx)
{
    switch ((int)idx) {
    case 0: return 0xC0C0C0u;
    case 1: return 0x00C0C0C0u;
    case 2: return 0x00804000u;
    case 3: return 0x00808080u;
    case 4: return 0x00F0F0F0u;
    case 5: return 0x00FFFFFFu;
    case 6: return 0x00000000u;
    case 7: return 0x00000000u;
    case 8: return 0x00000000u;
    case 9: return 0x00FFFFFFu;
    case 10: return 0x00F0F0F0u;
    case 11: return 0x00F0F0F0u;
    case 12: return 0x00C0C0C0u;
    case 13: return 0x00CC6600u;
    case 14: return 0x00FFFFFFu;
    case 15: return 0x00F0F0F0u;
    case 16: return 0x00A0A0A0u;
    case 17: return 0x00808080u;
    case 18: return 0x00000000u;
    case 19: return 0x00C0C0C0u;
    case 20: return 0x00FFFFFFu;
    case 21: return 0x00696969u;
    case 22: return 0x00E3E3E3u;
    case 23: return 0x00000000u;
    case 24: return 0x00E1FFFFu;
    default: return 0x00F0F0F0u;
    }
}

/* --- v0.1.781 : conversions SYSTEMTIME <-> FILETIME (Howard Hinnant) --- */
static int64_t w32_days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (m + (m > 2 ? (unsigned)-3 : 9u)) + 2u) / 5u + d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

static void w32_civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    z += 719468LL;
    int era = (z >= 0 ? (int)(z / 146097LL) : (int)((z - 146096LL) / 146097LL));
    unsigned doe = (unsigned)(z - (int64_t)era * 146097LL);
    unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int yy = (int)yoe + era * 400;
    unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    unsigned mp = (5u * doy + 2u) / 153u;
    *d = doy - (153u * mp + 2u) / 5u + 1u;
    *m = mp < 10u ? mp + 3u : mp - 9u;
    *y = yy + (*m <= 2u);
}

#include "win32_gui.inc"

static int64_t win32_compat_call(struct syscall_frame *f, unsigned id,
                                 uint64_t a1, uint64_t a2, uint64_t a3,
                                 uint64_t a4, int *upcalled)
{
    if (id >= WIN32_API_RegisterClassW && id != WIN32_API_OpenFileMappingA)
        return win32_gui_call(f, id, a1, a2, a3, a4, upcalled);
    switch (id) {
    case WIN32_API_bsearch:
        return win32_bsearch_call(f, a1, a2, a3, a4, arg_on_stack(f, 5), upcalled);
    case WIN32_API__popen:
        return win32_popen_call(a1, a2);
    case WIN32_API__pclose:
        return win32_pclose_call(a1);
    case WIN32_API_CreatePipe: {
        uint64_t phr = a1, phw = a2;
        (void)a3; (void)a4;
        int idx = wpipe_alloc();
        if (idx < 0) { st.last_error = 8; return 0; }
        uint64_t hr = WIN32_PIPE_HANDLE_BASE + (uint64_t)idx * 2;
        uint64_t hw = hr + 1;
        if (!u_write(phr, &hr, 8) || !u_write(phw, &hw, 8)) {
            wpipe_free(idx);
            st.last_error = 6;
            return 0;
        }
        serial_write("win32: CreatePipe read ");
        serial_write_hex(hr);
        serial_write(" write ");
        serial_write_hex(hw);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_CreateFileMappingA: {
        uint64_t hfile = a1;
        (void)a2;
        uint32_t hi = (uint32_t)a4;
        uint32_t lo = (uint32_t)arg_on_stack(f, 5);
        uint64_t upname = arg_on_stack(f, 6);
        int file_backed = 0;
        char fpath[128];
        uint64_t fsize = 0;
        struct win32_file *fh = NULL;
        fpath[0] = '\0';
        if ((int64_t)hfile != -1) {
            fh = file_for(hfile);
            if (fh == NULL) {
                serial_write("win32: CreateFileMappingA bad file handle\n");
                st.last_error = 6;
                return 0;
            }
            int64_t fsz = vfs_size(fh->fd);
            if (fsz < 0) {
                serial_write("win32: CreateFileMappingA empty or invalid file\n");
                st.last_error = 87;
                return 0;
            }
            uint64_t want = ((uint64_t)hi << 32) | lo;
            if (hi != 0) {
                st.last_error = 87;
                return 0;
            }
            if (want == 0) {
                if (fsz <= 0) {
                    serial_write("win32: CreateFileMappingA empty file, no size\n");
                    st.last_error = 87;
                    return 0;
                }
                want = (uint64_t)fsz;
            }
            if (want > (uint64_t)fsz) {
                /* v0.1.813: grow the file to the requested mapping size. */
                int64_t gfd = vfs_open_flags(fh->path, WC_O_RDWR);
                if (gfd < 0 || vfs_ftruncate((int)gfd, want) != 0) {
                    if (gfd >= 0) vfs_close((int)gfd);
                    serial_write("win32: CreateFileMappingA cannot grow file\n");
                    st.last_error = 87;
                    return 0;
                }
                vfs_close((int)gfd);
                serial_write("win32: CreateFileMappingA grows file to ");
                serial_write_dec(want);
                serial_write(" bytes\n");
            }
            file_backed = 1;
            fsize = want;
            copy_str(fpath, sizeof fpath, fh->path);
        }
        char name[64];
        name[0] = '\0';
        if (upname != 0 && u_cstr(upname, name, sizeof name) < 0) {
            st.last_error = 87;
            return 0;
        }
        if (name[0] != '\0') {
            for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++) {
                if (wsecs[i].used && wsecs[i].named &&
                    strcmp(wsecs[i].name, name) == 0) {
                    wsecs[i].handles++;
                    uint64_t h = 0x6B000000ULL + i;
                    wsec_track(h);
                    serial_write("win32: CreateFileMappingA reopen '");
                    serial_write(name);
                    serial_write("' pages ");
                    serial_write_dec((uint64_t)wsecs[i].npages);
                    serial_write("\n");
                    return (int64_t)h;
                }
            }
        }
        uint32_t size = file_backed ? (uint32_t)fsize : lo;
        if (!file_backed && (hi != 0 || size == 0)) { st.last_error = 87; return 0; }
        uint32_t pages = (size + 4095u) / 4096u;
        if (pages == 0) pages = 1;
        if (pages > WIN32_SECTION_PAGES) { st.last_error = 8; return 0; }
        int slot = -1;
        for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++)
            if (!wsecs[i].used) { slot = (int)i; break; }
        if (slot < 0) { st.last_error = 8; return 0; }
        struct win32_section *sec = &wsecs[slot];
        memset(sec, 0, sizeof *sec);
        sec->used = 1;
        sec->named = name[0] != '\0';
        sec->name[0] = '\0';
        if (sec->named)
            memcpy(sec->name, name, sizeof sec->name);
        sec->npages = pages;
        sec->handles = 1;
        for (uint32_t i = 0; i < pages; i++) {
            uint64_t phys = pmm_alloc_frame();
            if (phys == 0) {
                sec->npages = i;
                wsec_free_frames(sec);
                memset(sec, 0, sizeof *sec);
                st.last_error = 8;
                return 0;
            }
            memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 4096);
            sec->frames[i] = phys;
        }
        if (file_backed) {
            sec->file_backed = 1;
            sec->file_size = fsize;
            copy_str(sec->path, sizeof sec->path, fpath);
            int64_t oldpos = vfs_seek(fh->fd, 0, 1);
            if (oldpos < 0) oldpos = 0;
            vfs_seek(fh->fd, 0, 0);
            uint64_t remaining = fsize;
            for (uint32_t i = 0; i < pages && remaining > 0; i++) {
                uint64_t chunk = remaining > 4096 ? 4096 : remaining;
                int64_t got = vfs_read(fh->fd, (void *)(uintptr_t)pmm_phys_to_virt(sec->frames[i]), chunk);
                if (got < (int64_t)chunk && got >= 0) {
                    /* fill any short tail with the bytes actually read */
                }
                remaining -= (uint64_t)chunk;
            }
            vfs_seek(fh->fd, oldpos, 0);
        }
        uint64_t h = 0x6B000000ULL + (uint64_t)slot;
        wsec_track(h);
        serial_write("win32: CreateFileMappingA '");
        serial_write(wsec_label(sec));
        serial_write("' pages ");
        serial_write_dec((uint64_t)pages);
        if (file_backed) {
            serial_write(" file size ");
            serial_write_dec(fsize);
        }
        serial_write(" handle ");
        serial_write_hex(h);
        serial_write("\n");
        return (int64_t)h;
    }
    case WIN32_API_MapViewOfFile: {
        struct win32_section *sec = wsec_for_handle(a1);
        (void)a2;
        uint32_t hi = (uint32_t)a3, lo = (uint32_t)a4;
        uint64_t nbytes = arg_on_stack(f, 5);
        uint64_t offset = ((uint64_t)hi << 32) | lo;
        if (sec == NULL || (offset & 4095ULL) != 0) {
            st.last_error = 87;
            return 0;
        }
        uint64_t page_off = offset >> 12;
        if (page_off >= sec->npages) {
            st.last_error = 87;
            return 0;
        }
        uint32_t pages = sec->npages - (uint32_t)page_off;
        if (nbytes > 0) {
            uint64_t want = (nbytes + 4095ULL) / 4096ULL;
            if (want > pages) { st.last_error = 87; return 0; }
            pages = (uint32_t)want;
        }
        int slot = -1;
        for (unsigned i = 0; i < 8; i++)
            if (!st.views[i].used) { slot = (int)i; break; }
        if (slot < 0) { st.last_error = 8; return 0; }
        uint64_t va = WIN32_VIEW_BASE + (uint64_t)slot * WIN32_VIEW_STRIDE;
        for (uint32_t i = 0; i < pages; i++)
            paging_map_page(va + (uint64_t)i * 4096,
                            sec->frames[page_off + i],
                            PTE_WRITE | PTE_USER);
        st.views[slot].used = 1;
        st.views[slot].va = va;
        st.views[slot].sec = (int)(sec - wsecs);
        st.views[slot].npages = pages;
        sec->views++;
        serial_write("win32: MapViewOfFile '");
        serial_write(wsec_label(sec));
        serial_write("' va ");
        serial_write_hex(va);
        serial_write(" offset ");
        serial_write_dec(offset);
        serial_write(" pages ");
        serial_write_dec((uint64_t)pages);
        serial_write("\n");
        return (int64_t)va;
    }
    case WIN32_API_UnmapViewOfFile: {
        for (unsigned i = 0; i < 8; i++) {
            if (!st.views[i].used || st.views[i].va != a1)
                continue;
            struct win32_section *sec = &wsecs[st.views[i].sec];
            for (uint32_t k = 0; k < st.views[i].npages; k++)
                paging_unmap_page(st.views[i].va + (uint64_t)k * 4096);
            if (sec->views > 0)
                sec->views--;
            st.views[i].used = 0;
            if (sec->file_backed)
                wsec_flush_file(sec);
            wsec_free_if_idle(sec);
            serial_write("win32: UnmapViewOfFile va ");
            serial_write_hex(a1);
            serial_write("\n");
            return 1;
        }
        return 0;
    }
    case WIN32_API_OpenFileMappingA: {
        /* OpenFileMappingA(dwDesiredAccess, bInheritHandle, lpName). */
        char name[64];
        if (a3 == 0 || u_cstr(a3, name, sizeof name) < 0 || name[0] == '\0') {
            st.last_error = 87;
            return 0;
        }
        for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++) {
            if (wsecs[i].used && wsecs[i].named &&
                strcmp(wsecs[i].name, name) == 0) {
                wsecs[i].handles++;
                uint64_t h = 0x6B000000ULL + i;
                wsec_track(h);
                serial_write("win32: OpenFileMappingA '");
                serial_write(name);
                serial_write("' -> handle ");
                serial_write_hex(h);
                serial_write("\n");
                return (int64_t)h;
            }
        }
        st.last_error = 2;              /* ERROR_FILE_NOT_FOUND */
        serial_write("win32: OpenFileMappingA not found '");
        serial_write(name);
        serial_write("'\n");
        return 0;
    }
    /* --- lot 0.1.769 : PE resources, forwarders, Go 1.20 -------------- */
    case WIN32_API_FindResourceA:
    case WIN32_API_FindResourceW:
    case WIN32_API_FindResourceExA:
    case WIN32_API_FindResourceExW: {
        int wide = (id == WIN32_API_FindResourceW ||
                    id == WIN32_API_FindResourceExW);
        int ex = (id == WIN32_API_FindResourceExA ||
                  id == WIN32_API_FindResourceExW);
        uint16_t nbuf[128], tbuf[128];
        uint32_t nid = 0, tid = 0;
        const uint16_t *nstr = NULL, *tstr = NULL;
        if ((a2 >> 16) == 0)
            nid = (uint32_t)a2;
        else if (wide) {
            if (u_wstr_exact(a2, nbuf, 128) < 0) nbuf[0] = 0;
            nstr = nbuf;
        } else {
            char tmp[128];
            if (u_cstr(a2, tmp, sizeof tmp) < 0) tmp[0] = '\0';
            ascii_to_wtext(tmp, nbuf, 128);
            nstr = nbuf;
        }
        if ((a3 >> 16) == 0)
            tid = (uint32_t)a3;
        else if (wide) {
            if (u_wstr_exact(a3, tbuf, 128) < 0) tbuf[0] = 0;
            tstr = tbuf;
        } else {
            char tmp[128];
            if (u_cstr(a3, tmp, sizeof tmp) < 0) tmp[0] = '\0';
            ascii_to_wtext(tmp, tbuf, 128);
            tstr = tbuf;
        }
        uint32_t lang = ex ? (uint32_t)a4 : 0;
        uint64_t hrsrc = 0;
        int rc = pe_find_resource(a1, tid, tstr, nid, nstr, lang,
                                  &hrsrc, NULL, NULL);
        if (rc != 0) {
            st.last_error = (uint32_t)(rc == -1 ? 1813 : rc == -2 ? 1814 :
                                       rc == -3 ? 1815 : 1812);
            return 0;
        }
        return (int64_t)hrsrc;
    }
    case WIN32_API_LoadResource: {
        uint64_t data = 0;
        uint32_t size = 0;
        if (pe_resource_info(a1, a2, &data, &size) != 0)
            return 0;
        return (int64_t)data;
    }
    case WIN32_API_LockResource:
        return (int64_t)a1;
    case WIN32_API_SizeofResource: {
        uint64_t data = 0;
        uint32_t size = 0;
        if (pe_resource_info(a1, a2, &data, &size) != 0)
            return 0;
        return (int64_t)size;
    }
    case WIN32_API_FreeResource:
        return 0;
    case WIN32_API_LoadStringA:
    case WIN32_API_LoadStringW: {
        int wide = (id == WIN32_API_LoadStringW);
        if (a3 == 0 || a4 == 0)
            return 0;
        uint32_t sid = (uint32_t)a2;
        uint64_t hrsrc = 0, data = 0;
        uint32_t size = 0;
        if (pe_find_resource(a1, 6, NULL, (sid >> 4) + 1, NULL, 0,
                             &hrsrc, &data, &size) != 0)
            return 0;
        const uint8_t *p = (const uint8_t *)(uintptr_t)data;
        uint32_t off = 0;
        unsigned want = sid & 15;
        for (unsigned i = 0; i <= want; i++) {
            if (off + 2 > size)
                return 0;
            uint16_t len = 0;
            memcpy(&len, p + off, 2);
            off += 2;
            if (off + (uint32_t)len * 2 > size)
                return 0;
            if (i == want) {
                uint16_t wbuf[512];
                unsigned n = len < 511 ? len : 511;
                for (unsigned k = 0; k < n; k++) {
                    uint16_t ch = 0;
                    memcpy(&ch, p + off + k * 2, 2);
                    wbuf[k] = ch;
                }
                wbuf[n] = 0;
                if (wide) {
                    unsigned cap = (unsigned)a4;
                    if (n > cap - 1) n = cap - 1;
                    if (!u_write(a3, wbuf, (uint64_t)(n + 1) * 2))
                        return 0;
                    return (int64_t)n;
                }
                char abuf[512];
                wtext_to_ascii(wbuf, abuf, sizeof abuf);
                unsigned n2 = 0;
                while (abuf[n2] && n2 + 1 < (unsigned)a4) n2++;
                if (!u_write(a3, abuf, n2 + 1))
                    return 0;
                return (int64_t)n2;
            }
            off += (uint32_t)len * 2;
        }
        return 0;
    }
    case WIN32_API_CreateWaitableTimerA: {
        uint64_t h = ws_create(WS_EVENT, 1, 0, 0, 0, NULL);
        return (int64_t)h;
    }
    case WIN32_API_GetFileAttributesExA:
    case WIN32_API_GetFileAttributesExW: {
        char raw[128], path[128];
        int wide = (id == WIN32_API_GetFileAttributesExW);
        if (wide) {
            if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0) {
                st.last_error = 3; return 0;
            }
        } else if (u_cstr(a1, raw, sizeof raw) < 0) {
            st.last_error = 3; return 0;
        }
        if (win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3; return 0;
        }
        struct wc_stat stt;
        if (vfs_stat(path, &stt) != 0) { st.last_error = 2; return 0; }
        if (a3 == 0 || !u_ok(a3, 36, 1)) { st.last_error = 87; return 0; }
        uint32_t attr = stt.type == WC_ENTRY_DIR ? 0x10u : 0xA0u;
        if (vfs_is_readonly(path)) attr |= 1u;
        if (vfs_is_hidden(path)) attr |= 2u;
        if (vfs_is_system(path)) attr |= 4u;
        uint64_t ct = win32_unix_to_filetime(stt.ctime ? stt.ctime : stt.mtime);
        uint64_t at = win32_unix_to_filetime(stt.atime ? stt.atime : stt.mtime);
        uint64_t wt = win32_unix_to_filetime(stt.mtime);
        uint32_t hi = (uint32_t)(stt.size >> 32), lo = (uint32_t)stt.size;
        uint8_t buf[36];
        for (int i = 0; i < 4; i++) buf[i] = (uint8_t)(attr >> (8 * i));
        uint64_t ft[3];
        ft[0] = ct; ft[1] = at; ft[2] = wt;
        for (int k = 0; k < 3; k++)
            for (int i = 0; i < 8; i++)
                buf[4 + k * 8 + i] = (uint8_t)(ft[k] >> (8 * i));
        for (int i = 0; i < 4; i++) buf[28 + i] = (uint8_t)(hi >> (8 * i));
        for (int i = 0; i < 4; i++) buf[32 + i] = (uint8_t)(lo >> (8 * i));
        if (!u_write(a3, buf, 36)) { st.last_error = 87; return 0; }
        if (!wide) {
            serial_write("win32: GetFileAttributesExA '");
            serial_write(path);
            serial_write("' attr ");
            serial_write_hex(attr);
            serial_write(" size ");
            serial_write_dec(stt.size);
            serial_write("\n");
        }
        return 1;
    }
    case WIN32_API_GetFullPathNameA:
    case WIN32_API_GetFullPathNameW: {
        char raw[128], full[256];
        int wide = (id == WIN32_API_GetFullPathNameW);
        if (wide) {
            if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0) {
                st.last_error = 3; return 0;
            }
        } else if (u_cstr(a1, raw, sizeof raw) < 0) {
            st.last_error = 3; return 0;
        }
        int n = win32_resolve_full(raw, full, sizeof full);
        if (n < 0) { st.last_error = 2; return 0; }
        unsigned len = (unsigned)n;
        unsigned last = 0;
        for (unsigned i = 0; i < len; i++)
            if (full[i] == '/' || full[i] == '\\') last = i + 1;
        if (a2 == 0 || a3 == 0 || a2 < len + 1) return (int64_t)(len + 1);
        if (wide) {
            uint16_t wbuf[256];
            ascii_to_wtext(full, wbuf, 256);
            if (!u_write(a3, wbuf, (len + 1) * 2)) return 0;
            if (a4 != 0) {
                uint64_t part = a3 + (uint64_t)last * 2;
                u_write(a4, &part, 8);
            }
        } else {
            if (!u_write(a3, full, len + 1)) return 0;
            if (a4 != 0) {
                uint64_t part = a3 + last;
                u_write(a4, &part, 8);
            }
            serial_write("win32: GetFullPathNameA '");
            serial_write(full);
            serial_write("'\n");
        }
        return (int64_t)len;
    }
    case WIN32_API_CreateFileW: {
        int64_t fh = (int64_t)api_create_file(a1, a2, arg_on_stack(f, 5),
                                              arg_on_stack(f, 6), 1);
        if (fh == -1)
            st.last_error = 2;
        return fh;
    }
    case WIN32_API_ReadConsoleW: {
        uint32_t zero = 0;
        if (a4 != 0) u_write(a4, &zero, 4);
        return 1;
    }
    case WIN32_API_GetFileInformationByHandle: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        if (a2 == 0 || !u_ok(a2, 52, 1)) { st.last_error = 87; return 0; }
        uint8_t b[52];
        for (int i = 0; i < 52; i++) b[i] = 0;
        uint32_t attr = 0x80u;
        uint64_t sz = (uint64_t)vfs_size(fh->fd);
        uint64_t key = 0;
        vfs_file_key(fh->fd, &key);
        for (int i = 0; i < 4; i++) b[i] = (uint8_t)(attr >> (8 * i));
        uint32_t vol = 0x57494E44u;
        for (int i = 0; i < 4; i++) b[28 + i] = (uint8_t)(vol >> (8 * i));
        uint32_t hi = (uint32_t)(sz >> 32), lo = (uint32_t)sz;
        for (int i = 0; i < 4; i++) b[32 + i] = (uint8_t)(hi >> (8 * i));
        for (int i = 0; i < 4; i++) b[36 + i] = (uint8_t)(lo >> (8 * i));
        uint32_t links = 1;
        for (int i = 0; i < 4; i++) b[40 + i] = (uint8_t)(links >> (8 * i));
        uint32_t khi = (uint32_t)(key >> 32), klo = (uint32_t)key;
        for (int i = 0; i < 4; i++) b[44 + i] = (uint8_t)(khi >> (8 * i));
        for (int i = 0; i < 4; i++) b[48 + i] = (uint8_t)(klo >> (8 * i));
        if (!u_write(a2, b, 52)) { st.last_error = 87; return 0; }
        return 1;
    }
    case WIN32_API_GetEnvironmentStringsA:
        return win32_env_strings_a();
    case WIN32_API_FreeEnvironmentStringsA:
        return 1;
    case WIN32_API_CreateWindowA:
        return gui_create_window(f, 0, a1, a2, (uint32_t)a3,
                                 (int32_t)a4,
                                 (int32_t)arg_on_stack(f, 5),
                                 (int32_t)arg_on_stack(f, 6),
                                 (int32_t)arg_on_stack(f, 7),
                                 arg_on_stack(f, 8), arg_on_stack(f, 9),
                                 0, 0, "CreateWindowA", upcalled);
    case WIN32_API_GetFileTime: {
        struct win32_file *fh = file_for(a1);
        struct wc_stat stt;
        if (fh == NULL || vfs_fstat(fh->fd, &stt) != 0) {
            st.last_error = 6;
            return 0;
        }
        uint64_t ct = win32_unix_to_filetime(stt.ctime ? stt.ctime : stt.mtime);
        uint64_t at = win32_unix_to_filetime(stt.atime ? stt.atime : stt.mtime);
        uint64_t wt = win32_unix_to_filetime(stt.mtime);
        if (a2 != 0 && !u_write(a2, &ct, 8)) return 0;
        if (a3 != 0 && !u_write(a3, &at, 8)) return 0;
        if (a4 != 0 && !u_write(a4, &wt, 8)) return 0;
        serial_write("win32: GetFileTime write ");
        serial_write_dec(stt.mtime);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_SetFileTime: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        struct wc_utime_resolved res;
        memset(&res, 0, sizeof res);
        res.explicit_time = 1;
        if (a3 != 0) {
            uint64_t ft;
            if (!u_read(a3, &ft, 8)) return 0;
            res.set_atime = 1;
            res.atime = ft / 10000000ULL > 11644473600ULL
                            ? ft / 10000000ULL - 11644473600ULL : 0;
        }
        if (a4 != 0) {
            uint64_t ft;
            if (!u_read(a4, &ft, 8)) return 0;
            res.set_mtime = 1;
            res.mtime = ft / 10000000ULL > 11644473600ULL
                            ? ft / 10000000ULL - 11644473600ULL : 0;
        }
        if (!res.set_atime && !res.set_mtime)
            return 1;
        if (vfs_utimes_fd(fh->fd, &res) != 0) {
            st.last_error = 5;
            return 0;
        }
        serial_write("win32: SetFileTime mtime ");
        serial_write_signed((int)res.mtime);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_SetFileAttributesA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 2;
            return 0;
        }
        struct wc_stat stt;
        if (vfs_stat(path, &stt) != 0) { st.last_error = 2; return 0; }
        if (vfs_set_readonly(path, (a2 & 1u) ? 1 : 0) != 0 ||
            vfs_set_hidden(path, (a2 & 2u) ? 1 : 0) != 0 ||
            vfs_set_system(path, (a2 & 4u) ? 1 : 0) != 0) {
            st.last_error = 5;
            return 0;
        }
        serial_write("win32: SetFileAttributesA '");
        serial_write(path);
        serial_write("' attr ");
        serial_write_hex(a2);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_CopyFileA: {
        char rawa[128], rawb[128], pa[128], pb[128];
        if (u_cstr(a1, rawa, sizeof rawa) < 0 ||
            u_cstr(a2, rawb, sizeof rawb) < 0 ||
            win32_normalize_path(rawa, pa, sizeof pa) != 0 ||
            win32_normalize_path(rawb, pb, sizeof pb) != 0) {
            st.last_error = 2;
            return 0;
        }
        if (a3 && vfs_exists(pb)) { st.last_error = 80; return 0; }
        if (vfs_copy_path(pa, pb, NULL, NULL) != 0) {
            st.last_error = 2;
            return 0;
        }
        serial_write("win32: CopyFileA '");
        serial_write(pa);
        serial_write("' -> '");
        serial_write(pb);
        serial_write("'\n");
        return 1;
    }
    case WIN32_API_MoveFileExA: {
        char rawa[128], rawb[128], pa[128], pb[128];
        if (u_cstr(a1, rawa, sizeof rawa) < 0 ||
            u_cstr(a2, rawb, sizeof rawb) < 0 ||
            win32_normalize_path(rawa, pa, sizeof pa) != 0 ||
            win32_normalize_path(rawb, pb, sizeof pb) != 0) {
            st.last_error = 2;
            return 0;
        }
        if ((a3 & 1u) && vfs_exists(pb) && vfs_remove(pb) != 0) {
            st.last_error = 5;
            return 0;
        }
        if (vfs_rename(pa, pb) != 0) {
            st.last_error = 2;
            return 0;
        }
        serial_write("win32: MoveFileExA '");
        serial_write(pa);
        serial_write("' -> '");
        serial_write(pb);
        serial_write("' flags ");
        serial_write_hex(a3);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_RemoveDirectoryA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0;
        }
        if (vfs_rmdir(path) != 0) {
            st.last_error = vfs_exists(path) ? 145 : 3;
            return 0;
        }
        serial_write("win32: RemoveDirectoryA '");
        serial_write(path);
        serial_write("'\n");
        return 1;
    }
    case WIN32_API_GetTempFileNameA: {
        char raw[128], dir[128];
        if (a1 != 0 && u_cstr(a1, raw, sizeof raw) == 0 && raw[0] != '\0') {
            if (win32_normalize_path(raw, dir, sizeof dir) != 0)
                copy_str(dir, sizeof dir, "/tmp");
        } else {
            copy_str(dir, sizeof dir, "/tmp");
        }
        unsigned dl = 0;
        while (dir[dl]) dl++;
        while (dl > 1 && dir[dl - 1] == '/')
            dir[--dl] = '\0';
        char pre[8];
        char rawpre[16];
        rawpre[0] = '\0';
        if (a2 != 0)
            u_cstr(a2, rawpre, sizeof rawpre);
        int pn = 0;
        for (int i = 0; rawpre[i] && pn < 3; i++) {
            char c = rawpre[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_')
                pre[pn++] = c;
        }
        if (pn == 0) { pre[0] = 't'; pre[1] = 'm'; pre[2] = 'p'; pn = 3; }
        pre[pn] = '\0';
        uint32_t start = (uint32_t)a3;
        if (start == 0)
            start = (uint32_t)(timer_ticks() & 0xFFFFu);
        static const char hex[] = "0123456789ABCDEF";
        for (uint32_t attempt = 0; attempt < 256; attempt++) {
            uint32_t v = (start + attempt) & 0xFFFFu;
            char path[256];
            unsigned o = 0;
            for (unsigned i = 0; i < dl && o + 10 < sizeof path; i++)
                path[o++] = dir[i];
            path[o++] = '/';
            for (int i = 0; i < pn && o + 10 < sizeof path; i++)
                path[o++] = pre[i];
            path[o++] = hex[(v >> 12) & 15];
            path[o++] = hex[(v >> 8) & 15];
            path[o++] = hex[(v >> 4) & 15];
            path[o++] = hex[v & 15];
            path[o++] = '.';
            path[o++] = 't';
            path[o++] = 'm';
            path[o++] = 'p';
            path[o] = '\0';
            int64_t fd = vfs_open_flags(path, WC_O_RDWR | WC_O_CREAT | WC_O_EXCL);
            if (fd >= 0) {
                vfs_close((int)fd);
                if (a4 != 0 && !u_write(a4, path, o + 1)) return 0;
                serial_write("win32: GetTempFileNameA '");
                serial_write(path);
                serial_write("'\n");
                return (int64_t)v;
            }
        }
        st.last_error = 80;
        return 0;
    }
    case WIN32_API_DrawEdge: {
        int32_t r[4];
        if (!u_read(a2, r, 4 * 4)) return 0;
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        uint32_t edge = (uint32_t)a3, flags = (uint32_t)a4;
        if (flags == 0) flags = 15;
        uint32_t light = 0x00FFFFFFu, shadow = 0x00808080u, dark = 0x00404040u;
        int outer_raised = (edge & 1u) != 0;
        int inner_raised = (edge & 4u) != 0;
        if (!outer_raised && !(edge & 2u)) outer_raised = 1;
        if (!inner_raised && !(edge & 8u)) inner_raised = 1;
        uint32_t out_tl = outer_raised ? light : shadow;
        uint32_t out_br = outer_raised ? dark : light;
        uint32_t in_tl = inner_raised ? light : dark;
        uint32_t in_br = inner_raised ? shadow : light;
        int l = r[0], tp = r[1], rt = r[2] - 1, bt = r[3] - 1;
        if (rt < l) { int tmp = l; l = rt; rt = tmp; }
        if (bt < tp) { int tmp = tp; tp = bt; bt = tmp; }
        if (flags & 1u) gt_line(&t, l, tp, l, bt, out_tl);
        if (flags & 2u) gt_line(&t, l, tp, rt, tp, out_tl);
        if (flags & 4u) gt_line(&t, rt, tp, rt, bt, out_br);
        if (flags & 8u) gt_line(&t, l, bt, rt, bt, out_br);
        if (flags & 1u) gt_line(&t, l + 1, tp + 1, l + 1, bt - 1, in_tl);
        if (flags & 2u) gt_line(&t, l + 1, tp + 1, rt - 1, tp + 1, in_tl);
        if (flags & 4u) gt_line(&t, rt - 1, tp + 1, rt - 1, bt - 1, in_br);
        if (flags & 8u) gt_line(&t, l + 1, bt - 1, rt - 1, bt - 1, in_br);
        serial_write("win32: DrawEdge edge ");
        serial_write_hex(edge);
        serial_write(" flags ");
        serial_write_hex(flags);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_GetSysColor:
        return (int64_t)win32_syscolor(a1);
    case WIN32_API_GetSysColorBrush:
        return (int64_t)(0x01000000ULL | win32_syscolor(a1));
    case WIN32_API_SetConsoleTextAttribute:
        return 1;
    case WIN32_API_GetConsoleScreenBufferInfo: {
        if (a2 == 0 || !u_ok(a2, 22, 1)) { st.last_error = 87; return 0; }
        int16_t info[11];
        info[0] = 80; info[1] = 25;      /* dwSize */
        info[2] = 0; info[3] = 0;        /* dwCursorPosition */
        info[4] = 7;                     /* wAttributes */
        info[5] = 0; info[6] = 0;        /* srWindow.Left/Top */
        info[7] = 79; info[8] = 24;      /* srWindow.Right/Bottom */
        info[9] = 80; info[10] = 25;     /* dwMaximumWindowSize */
        if (!u_write(a2, info, sizeof info)) { st.last_error = 87; return 0; }
        return 1;
    }
    case WIN32_API_GetModuleFileNameW: {
        char path[128];
        const char *pp = (a1 != 0 && a1 != st.exe_base && a1 != st.dll_base)
                             ? pe_module_path(a1) : NULL;
        if (pp != NULL) {
            copy_str(path, sizeof path, pp);
        } else if (a1 != 0 && a1 == st.dll_base) {
            copy_str(path, sizeof path, "C:\\Windows\\System32\\win32.dll");
        } else if (a1 != 0 && a1 != st.exe_base) {
            st.last_error = 126;
            return 0;
        } else {
            unsigned i = 0;
            char c = 0;
            while (i + 1 < sizeof path && u_read(st.cmdline + i, &c, 1) && c && c != ' ') {
                path[i++] = c;
            }
            path[i] = '\0';
        }
        uint16_t wbuf[256];
        ascii_to_wtext(path, wbuf, 256);
        uint64_t n = 0;
        while (path[n]) n++;
        if (a3 == 0 || !u_ok(a2, (n + 1) * 2, 1)) return 0;
        if (!u_write(a2, wbuf, (n + 1) * 2)) return 0;
        if (a3 > n) return (int64_t)n;
        return (int64_t)(a3 - 1);
    }
    case WIN32_API_GetCurrentDirectoryW: {
        const char *cwd = win32_cwd();
        uint64_t n = 0;
        while (cwd[n]) n++;
        uint16_t wbuf[256];
        ascii_to_wtext(cwd, wbuf, 256);
        if (a1 == 0 || a2 == 0) return (int64_t)(n + 1);
        uint64_t w = a1 > n + 1 ? n + 1 : a1;
        if (!u_ok(a2, w * 2, 1)) return 0;
        if (!u_write(a2, wbuf, w * 2)) return 0;
        return (int64_t)n;
    }
    case WIN32_API_SetCurrentDirectoryA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0;
        }
        copy_str(st.cwd, sizeof st.cwd, path);
        serial_write("win32: SetCurrentDirectoryA '");
        serial_write(st.cwd);
        serial_write("'\n");
        return 1;
    }
    case WIN32_API_SetCurrentDirectoryW: {
        char raw[128], path[128];
        if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0;
        }
        copy_str(st.cwd, sizeof st.cwd, path);
        serial_write("win32: SetCurrentDirectoryW '");
        serial_write(st.cwd);
        serial_write("'\n");
        return 1;
    }
    case WIN32_API_GetTempPathW: {
        const char *tmp = "/tmp/";
        uint16_t wbuf[8];
        ascii_to_wtext(tmp, wbuf, 8);
        if (a1 > 5) {
            if (!u_ok(a2, 12, 1) || !u_write(a2, wbuf, 6 * 2)) return 0;
        }
        return 5;
    }
    case WIN32_API_GetFileAttributesW: {
        char raw[128], path[128];
        if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0xFFFFFFFFu;
        }
        struct wc_stat stt;
        if (vfs_stat(path, &stt) != 0) {
            st.last_error = 2;
            return 0xFFFFFFFFu;
        }
        uint32_t attr = stt.type == WC_ENTRY_DIR ? 0x10u : 0xA0u;
        if (vfs_is_readonly(path)) attr |= 1u;
        if (vfs_is_hidden(path)) attr |= 2u;
        if (vfs_is_system(path)) attr |= 4u;
        return (int64_t)attr;
    }
    case WIN32_API_DeleteFileW: {
        char raw[128], path[128];
        if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0;
        }
        if (vfs_remove(path) != 0) { st.last_error = 2; return 0; }
        return 1;
    }
    case WIN32_API_CreateDirectoryW: {
        char raw[128], path[128];
        if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3;
            return 0;
        }
        if (vfs_mkdir(path) != 0) { st.last_error = 5; return 0; }
        return 1;
    }
    case WIN32_API_GetSystemTimePreciseAsFileTime: {
        uint64_t v = 134416000000000000ULL + timer_us() * 10ULL;
        if (!u_write(a1, &v, 8)) return 0;
        return 0;
    }
    case WIN32_API_SystemTimeToFileTime: {
        uint16_t stime[8];
        if (a1 == 0 || a2 == 0 || !u_read(a1, stime, 16)) {
            st.last_error = 87;
            return 0;
        }
        unsigned y = stime[0], mo = stime[1], d = stime[3];
        unsigned hh = stime[4], mm = stime[5], ss = stime[6], ms = stime[7];
        if (y < 1601 || mo < 1 || mo > 12 || d < 1 || d > 31 ||
            hh > 23 || mm > 59 || ss > 59 || ms > 999) {
            st.last_error = 87;
            return 0;
        }
        int64_t days = w32_days_from_civil((int)y, mo, d);
        int64_t secs = days * 86400LL + (int64_t)hh * 3600LL +
                       (int64_t)mm * 60LL + (int64_t)ss;
        uint64_t ft = (uint64_t)(secs + 11644473600LL) * 10000000ULL +
                      (uint64_t)ms * 10000ULL;
        if (!u_write(a2, &ft, 8)) return 0;
        return 1;
    }
    case WIN32_API_FileTimeToSystemTime: {
        uint64_t ft = 0;
        if (a1 == 0 || a2 == 0 || !u_read(a1, &ft, 8)) {
            st.last_error = 87;
            return 0;
        }
        int64_t secs = (int64_t)(ft / 10000000ULL) - 11644473600LL;
        uint32_t ms = (uint32_t)((ft % 10000000ULL) / 10000ULL);
        int64_t days = secs / 86400LL;
        int64_t rem = secs % 86400LL;
        if (rem < 0) { rem += 86400LL; days--; }
        int y = 0;
        unsigned mo = 0, d = 0;
        w32_civil_from_days(days, &y, &mo, &d);
        int dow = (int)((days + 4) % 7);
        if (dow < 0) dow += 7;
        uint16_t stime[8];
        stime[0] = (uint16_t)y;
        stime[1] = (uint16_t)mo;
        stime[2] = (uint16_t)dow;
        stime[3] = (uint16_t)d;
        stime[4] = (uint16_t)(rem / 3600);
        stime[5] = (uint16_t)((rem / 60) % 60);
        stime[6] = (uint16_t)(rem % 60);
        stime[7] = (uint16_t)ms;
        if (!u_write(a2, stime, 16)) return 0;
        return 1;
    }
    default:
        return 0;
    }
}

#include "win32_ucrt.h"

/* Win64 OVERLAPPED: Offset (DWORD at +16), OffsetHigh (DWORD at +20),
 * Internal/InternalHigh at +0/+8.  Read the 64-bit offset from the two
 * 32-bit fields explicitly and report completion in InternalHigh, never by
 * overwriting the caller's Offset field. */
static int win32_ov_offset(uint64_t ov, uint64_t *off)
{
    uint32_t lo = 0, hi = 0;
    if (ov == 0) return 0;
    if (!u_read(ov + 16, &lo, 4) || !u_read(ov + 20, &hi, 4)) return 0;
    *off = ((uint64_t)hi << 32) | lo;
    return 1;
}

static void win32_ov_complete(uint64_t ov, uint64_t done)
{
    uint64_t status = 0;
    if (ov == 0) return;
    u_write(ov, &status, 8);
    u_write(ov + 8, &done, 8);
}

/* Lot 0.1.854: OVERLAPPED termination. A handle opened with
 * FILE_FLAG_OVERLAPPED returns FALSE/ERROR_IO_PENDING (997) and the transfer
 * finishes later: Internal becomes 0, InternalHigh the byte count and
 * OVERLAPPED.hEvent is signalled. GetOverlappedResult waits for or reports
 * that completion. Positioned synchronous I/O (ov on a normal handle) keeps
 * the handle's current file position. */
#define WIN32_OV_MAX_OFFSET 0x3FFFFFULL

static int win32_aio_find(uint64_t ov)
{
    for (unsigned i = 0; i < WIN32_MAX_AIO; i++)
        if (st.aio[i].used && st.aio[i].ov == ov)
            return (int)i;
    return -1;
}

static int win32_aio_pending(void)
{
    for (unsigned i = 0; i < WIN32_MAX_AIO; i++)
        if (st.aio[i].used)
            return 1;
    return 0;
}

static void win32_ov_signal(uint64_t ov)
{
    uint64_t ev = 0;
    if (!u_read(ov + 24, &ev, 8) || ev == 0)
        return;
    struct wsync *s = ws_find(ev);
    if (s != NULL && s->type == WS_EVENT) {
        s->set = 1;
        ws_wake(ev);
    }
}

static int win32_aio_start(uint64_t fh, int kind, uint64_t ov, uint64_t buf,
                           uint64_t len)
{
    if (len > 65536)
        len = 65536;
    if (kind == 1 && !u_ok(buf, len, 1))
        return 0;
    if (kind == 2 && len > 0 && !u_ok(buf, len, 0))
        return 0;
    for (unsigned i = 0; i < WIN32_MAX_AIO; i++) {
        if (st.aio[i].used)
            continue;
        uint64_t pending = 0x103;       /* STATUS_PENDING */
        uint64_t zero = 0;
        uint64_t off = 0;
        win32_ov_offset(ov, &off);
        u_write(ov, &pending, 8);
        u_write(ov + 8, &zero, 8);
        struct win32_aio *e = &st.aio[i];
        e->used = 1;
        e->kind = kind;
        e->fh = fh;
        e->ov = ov;
        e->buf = buf;
        e->len = len;
        e->deadline = timer_ticks() + 4;
        serial_write(kind == 1 ? "win32: ReadFile async pending ov " :
                                 "win32: WriteFile async pending ov ");
        serial_write_hex(ov);
        serial_write(" offset ");
        serial_write_dec(off);
        serial_write(" len ");
        serial_write_dec(len);
        serial_write("\n");
        return 1;
    }
    return 0;
}

static void win32_aio_finish(struct win32_aio *e)
{
    struct win32_file *fh = file_for(e->fh);
    int64_t done = -1;
    uint64_t off = 0;
    if (fh != NULL && win32_ov_offset(e->ov, &off) &&
        off <= WIN32_OV_MAX_OFFSET) {
        int64_t save = vfs_seek(fh->fd, 0, 1);
        if (vfs_seek(fh->fd, (int64_t)off, 0) >= 0) {
            uint64_t n = e->len > 65536 ? 65536 : e->len;
            uint8_t *tmp = (uint8_t *)kmalloc((size_t)(n ? n : 1));
            if (tmp != NULL) {
                if (e->kind == 1) {
                    int64_t got = vfs_read(fh->fd, tmp, n);
                    if (got >= 0 && u_write(e->buf, tmp, (uint64_t)got))
                        done = got;
                } else if (n == 0) {
                    done = 0;
                } else if (u_read(e->buf, tmp, n)) {
                    int64_t w = vfs_write(fh->fd, tmp, n);
                    if (w >= 0)
                        done = w;
                }
                kfree(tmp);
            }
        }
        if (save >= 0)
            vfs_seek(fh->fd, save, 0);
    }
    uint64_t status = done < 0 ? 5 : 0;
    uint64_t hi = done < 0 ? 0 : (uint64_t)done;
    u_write(e->ov, &status, 8);
    u_write(e->ov + 8, &hi, 8);
    serial_write("win32: async IO complete ov ");
    serial_write_hex(e->ov);
    serial_write(" bytes ");
    serial_write_dec(hi);
    serial_write(" status ");
    serial_write_dec(status);
    serial_write("\n");
    win32_ov_signal(e->ov);
    e->used = 0;
}

/* Busy wait with timer interrupts enabled while inside a syscall. */
static void win32_pause_irq(void)
{
    unsigned long flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags));
    __asm__ volatile("sti; pause");
    if (!(flags & 0x200))
        __asm__ volatile("cli");
}

static void win32_aio_poll(void)
{
    uint64_t now = timer_ticks();
    for (unsigned i = 0; i < WIN32_MAX_AIO; i++)
        if (st.aio[i].used && now >= st.aio[i].deadline)
            win32_aio_finish(&st.aio[i]);
}

static int64_t api_call(struct syscall_frame *f, unsigned id, int *upcalled)
{
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    *upcalled = 0;

    /* v0.1.692: number 430 sits above the UCRT threshold, so it is answered
     * here before the redirect. The __C_specific_handler stub is recognised
     * by the SEH dispatcher, never called: return 0 if a program does. */
    if (id == WIN32_API_RemoveVectoredExceptionHandler) {
        uint32_t h = (uint32_t)a1;
        for (unsigned i = 0; i < st.nveh; i++) {
            if (st.veh[i].id == h) {
                for (unsigned j = i; j + 1 < st.nveh; j++)
                    st.veh[j] = st.veh[j + 1];
                st.nveh--;
                serial_write("win32: RemoveVectoredExceptionHandler ");
                serial_write_dec(h);
                serial_write("\n");
                return 1;
            }
        }
        for (unsigned i = 0; i < st.nvch; i++) {
            if (st.vch[i].id == h) {
                for (unsigned j = i; j + 1 < st.nvch; j++)
                    st.vch[j] = st.vch[j + 1];
                st.nvch--;
                serial_write("win32: RemoveVectoredContinueHandler ");
                serial_write_dec(h);
                serial_write("\n");
                return 1;
            }
        }
        return 0;
    }
    if (id == WIN32_API___C_specific_handler)
        return 0;
    /* Lot 10: CreateProcessA/W and GetExitCodeProcess live above the GUI
     * threshold but belong to kernel32 and to this table. */
    if (id == WIN32_API_CreateProcessA || id == WIN32_API_CreateProcessW ||
        id == WIN32_API_GetExitCodeProcess)
        return win32_proc_call(f, id, a1, a2, arg_on_stack(f, 10));
    if (id == WIN32_API_OpenEventA || id == WIN32_API_OpenMutexA ||
        id == WIN32_API_OpenSemaphoreA)
        return win32_open_sync(id, a2, a3);
    if (id == WIN32_API_OpenFileMappingA ||
        (id >= WIN32_API_bsearch && id <= WIN32_API_GlobalUnlock))
        return win32_compat_call(f, id, a1, a2, a3, a4, upcalled);
    if (id >= WIN32_API_AreFileApisANSI && id < WIN32_API_AcquireSRWLockExclusive)
        return ucrt_dispatch(f, id, a1, a2, a3, a4, upcalled);
    if (id >= WIN32_API__chsize_s && id <= WIN32_API_ungetc)
        return ucrt_dispatch(f, id, a1, a2, a3, a4, upcalled);
    /* Lot jeux/compat 0.1.890 : dialogues communs, barres de defilement et
     * controles LISTBOX/LISTVIEW (ids 822..836) routent vers win32_gui_call. */
    if (id >= WIN32_API_ChooseColorA && id < WIN32_API_COUNT)
        return win32_compat_call(f, id, a1, a2, a3, a4, upcalled);

    switch (id) {
    case WIN32_API_GetStdHandle: {
        int32_t n = (int32_t)a1;
        if (n == -10) return (int64_t)STD_INPUT_HANDLE;
        if (n == -11) return (int64_t)STD_OUTPUT_HANDLE;
        if (n == -12) return (int64_t)STD_ERROR_HANDLE;
        return -1;
    }
    case WIN32_API_WriteConsoleA: {
        uint64_t n = a3;
        if (n > 65536)
            return 0;
        return console_emit(a1, a2, n, a4) ? 1 : 0;
    }
    case WIN32_API_ExitProcess: {
        int code = (int)(uint32_t)a1;
        serial_write("win32: ExitProcess code ");
        serial_write_signed(code);
        serial_write("\n");
        usermode_exit(code);
        return 0;
    }
    case WIN32_API_HeapAlloc: {
        uint64_t bytes = a3;
        if (bytes == 0)
            bytes = 16;
        bytes = (bytes + 15) & ~15ULL;
        uint64_t p = (st.heap_next + 15) & ~15ULL;
        if (p < st.heap_next || p + bytes > st.heap_end || p + bytes < p)
            return 0;
        if (a2 & 8)                    /* HEAP_ZERO_MEMORY */
            memset((void *)(uintptr_t)p, 0, (size_t)bytes);
        st.heap_next = p + bytes;
        wheap_record(p, bytes);
        return (int64_t)p;
    }
    case WIN32_API_HeapFree:
        wheap_forget(a3);
        return 1;
    case WIN32_API_CreateFileA: {
        int64_t fh = (int64_t)api_create_file(a1, a2, arg_on_stack(f, 5),
                                              arg_on_stack(f, 6), 0);
        if (fh == -1)
            st.last_error = 2;              /* ERROR_FILE_NOT_FOUND */
        return fh;
    }
    case WIN32_API_ReadFile: {
        if ((int64_t)a1 == (int64_t)STD_INPUT_HANDLE) {
            uint64_t n = a3;
            if (n > 65536) n = 65536;
            uint8_t *tmp = (uint8_t *)kmalloc((size_t)(n ? n : 1));
            if (tmp == NULL) return 0;
            int64_t got = 0;
            if (shell_pipe_bound())
                got = (int64_t)shell_pipe_read(tmp, n);
            else if (shell_input_bound())
                got = (int64_t)shell_input_read(tmp, n);
            else
                got = 0;
            if (got < 0 || !u_write(a2, tmp, (uint64_t)got)) {
                kfree(tmp);
                return 0;
            }
            kfree(tmp);
            if (a4 != 0) {
                uint32_t r32 = (uint32_t)got;
                if (!u_write(a4, &r32, 4)) return 0;
            }
            return 1;
        }
        int pidx = 0, pwr = 0;
        if (wpipe_decode(a1, WIN32_PIPE_HANDLE_BASE, &pidx, &pwr)) {
            if (pwr) { st.last_error = 6; return 0; }
            uint64_t n = a3;
            if (n > 65536) n = 65536;
            uint8_t *tmp = (uint8_t *)kmalloc((size_t)(n ? n : 1));
            if (tmp == NULL) return 0;
            int64_t got = wpipe_read_idx(pidx, tmp, n);
            if (got < 0 || !u_write(a2, tmp, (uint64_t)got)) {
                kfree(tmp);
                return 0;
            }
            kfree(tmp);
            if (a4 != 0) {
                uint32_t r32 = (uint32_t)got;
                if (!u_write(a4, &r32, 4)) return 0;
            }
            return 1;
        }
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) {
            st.last_error = 6;              /* ERROR_INVALID_HANDLE */
            return 0;
        }
        uint64_t ov = arg_on_stack(f, 5);
        uint64_t ovoff = 0;
        if (ov != 0 && (!win32_ov_offset(ov, &ovoff) ||
                        ovoff > WIN32_OV_MAX_OFFSET)) {
            if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
            st.last_error = 87;
            return 0;
        }
        if (fh->overlapped) {
            if (ov == 0 || !win32_aio_start(a1, 1, ov, a2, a3)) {
                if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
                st.last_error = 87;
                return 0;
            }
            if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
            st.last_error = 997;            /* ERROR_IO_PENDING */
            return 0;
        }
        int64_t savepos = -1;
        if (ov != 0) {
            savepos = vfs_seek(fh->fd, 0, 1);
            if (vfs_seek(fh->fd, (int64_t)ovoff, 0) < 0) {
                if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
                st.last_error = 87;
                return 0;
            }
        }
        uint64_t n = a3;
        if (n > 65536)
            n = 65536;
        uint8_t *tmp = kmalloc((size_t)(n ? n : 1));
        if (tmp == NULL) {
            if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
            return 0;
        }
        int64_t got = vfs_read(fh->fd, tmp, n);
        if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
        if (got < 0) {
            kfree(tmp);
            return 0;
        }
        int ok = u_write(a2, tmp, (uint64_t)got);
        kfree(tmp);
        if (!ok)
            return 0;
        if (a4 != 0) {
            uint32_t r32 = (uint32_t)got;
            if (!u_write(a4, &r32, 4))
                return 0;
        }
        if (ov != 0) {
            win32_ov_complete(ov, (uint64_t)got);
            win32_ov_signal(ov);
        }
        return 1;
    }
    case WIN32_API_WriteFile: {
        if ((int64_t)a1 == (int64_t)STD_OUTPUT_HANDLE ||
            (int64_t)a1 == (int64_t)STD_ERROR_HANDLE)
            return console_emit(a1, a2, a3, a4) ? 1 : 0;
        int pidx = 0, pwr = 0;
        if (wpipe_decode(a1, WIN32_PIPE_HANDLE_BASE, &pidx, &pwr)) {
            if (!pwr) { st.last_error = 6; return 0; }
            uint64_t len = a3;
            if (len > 65536) len = 65536;
            uint8_t *tmp = (uint8_t *)kmalloc((size_t)(len ? len : 1));
            if (tmp == NULL) return 0;
            if (!u_read(a2, tmp, len)) { kfree(tmp); return 0; }
            int64_t w = wpipe_write_idx(pidx, tmp, len);
            kfree(tmp);
            if (a4 != 0) {
                uint32_t w32 = (uint32_t)w;
                if (!u_write(a4, &w32, 4)) return 0;
            }
            return 1;
        }
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) {
            st.last_error = 6;              /* ERROR_INVALID_HANDLE */
            return 0;
        }
        uint64_t ov = arg_on_stack(f, 5);
        uint64_t ovoff = 0;
        if (ov != 0 && (!win32_ov_offset(ov, &ovoff) ||
                        ovoff > WIN32_OV_MAX_OFFSET)) {
            if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
            st.last_error = 87;
            return 0;
        }
        if (fh->overlapped) {
            if (ov == 0 || !win32_aio_start(a1, 2, ov, a2, a3)) {
                if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
                st.last_error = 87;
                return 0;
            }
            if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
            st.last_error = 997;            /* ERROR_IO_PENDING */
            return 0;
        }
        int64_t savepos = -1;
        if (ov != 0) {
            savepos = vfs_seek(fh->fd, 0, 1);
            if (vfs_seek(fh->fd, (int64_t)ovoff, 0) < 0) {
                if (a4 != 0) { uint32_t z = 0; u_write(a4, &z, 4); }
                st.last_error = 87;
                return 0;
            }
        }
        uint64_t len = a3;
        if (len > 65536) {
            if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
            return 0;
        }
        uint8_t *tmp = kmalloc((size_t)(len ? len : 1));
        if (tmp == NULL) {
            if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
            return 0;
        }
        if (!u_read(a2, tmp, len)) {
            kfree(tmp);
            if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
            return 0;
        }
        int64_t w = vfs_write(fh->fd, tmp, len);
        kfree(tmp);
        if (savepos >= 0) vfs_seek(fh->fd, savepos, 0);
        if (w < 0)
            return 0;
        if (a4 != 0) {
            uint32_t w32 = (uint32_t)w;
            if (!u_write(a4, &w32, 4))
                return 0;
        }
        if (ov != 0) {
            win32_ov_complete(ov, (uint64_t)w);
            win32_ov_signal(ov);
        }
        return 1;
    }
    case WIN32_API_CloseHandle: {
        if (win32_proc_find(a1) >= 0) {
            serial_write("win32: CloseHandle process ");
            serial_write_hex(a1);
            serial_write("\n");
            return (int64_t)(uint64_t)win32_proc_close(a1);
        }
        int pidx = 0, pwr = 0;
        if (wpipe_decode(a1, WIN32_PIPE_HANDLE_BASE, &pidx, &pwr)) {
            struct win32_pipe *p = &wpipes[pidx];
            if (pwr) { if (p->wref > 0) p->wref--; }
            else    { if (p->rref > 0) p->rref--; }
            if (p->rref <= 0 && p->wref <= 0)
                wpipe_free(pidx);
            return 1;
        }
        if (a1 == WIN32_IOCP_HANDLE && st.iocp_used) {
            st.iocp_used = 0;
            st.iocp_n = 0;
            serial_write("win32: CloseHandle iocp\n");
            return 1;
        }
        struct win32_section *sec = wsec_for_handle(a1);
        if (sec != NULL) {
            serial_write("win32: CloseHandle mapping ");
            serial_write_hex(a1);
            serial_write("\n");
            wsec_untrack(a1);
            if (sec->handles > 0)
                sec->handles--;
            wsec_free_if_idle(sec);
            return 1;
        }
        if (ws_find(a1) != NULL) {
            ws_untrack(a1);
            ws_release(a1);
            serial_write("win32: CloseHandle sync ");
            serial_write_hex(a1);
            serial_write("\n");
            return 1;
        }
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) {
            if (wt_find_handle(a1) != NULL || a1 == 0x7100)
                return 1;
            return 0;
        }
        for (unsigned i = 0; i < WIN32_MAX_LOCKS; i++)
            if (st.locks[i].used && st.locks[i].fh == a1)
                st.locks[i].used = 0;
        for (unsigned i = 0; i < WIN32_MAX_AIO; i++)
            if (st.aio[i].used && st.aio[i].fh == a1)
                st.aio[i].used = 0;
        vfs_close(fh->fd);
        fh->used = 0;
        return 1;
    }
    case WIN32_API_GetCommandLineA:
        return (int64_t)st.cmdline;
    case WIN32_API_Sleep: {
        uint64_t ms = a1;
        if (ms > 10000)
            ms = 10000;
        if (!th_started || th_cur < 0) {
            /* single-thread program: keep the old busy wait */
            uint64_t ticks = (ms + 9) / 10;
            if (ms > 0 && ticks == 0)
                ticks = 1;
            if (ticks == 0)
                return 0;
            uint64_t end = timer_ticks() + ticks;
            unsigned long flags;
            __asm__ volatile("pushfq; pop %0" : "=r"(flags));
            __asm__ volatile("sti");
            while (timer_ticks() < end)
                __asm__ volatile("pause");
            if (!(flags & 0x200))
                __asm__ volatile("cli");
            return 0;
        }
        if (ms == 0) {
            /* Sleep(0) yields the rest of the quantum if someone can run. */
            int c = th_cur;
            if (wt_pick(c) < 0)
                return 0;
            wt_save_current(f);
            threads[c].ctx.rax = 0;
            threads[c].state = WT_READY;
            if (wt_switch(f)) {
                *upcalled = 1;
                return 0;
            }
            return 0;
        }
        uint64_t ticks = (ms + 9) / 10;
        if (ticks == 0)
            ticks = 1;
        wt_block_and_switch(f, WT_WAIT_SLEEP, 0, timer_ticks() + ticks, 0);
        *upcalled = 1;
        return 0;
    }
    case WIN32_API_GetTickCount:
        return (int64_t)(uint32_t)timer_ms();
    case WIN32_API_GetLastError:
        return (int64_t)st.last_error;
    case WIN32_API_SetLastError:
        st.last_error = (uint32_t)a1;
        return 0;

    /* --- kernel32: dynamic DLL loading (v0.1.547) ---------------------- */
    case WIN32_API_LoadLibraryA:
    case WIN32_API_LoadLibraryExA: {
        char raw[128], norm[128], apps[160];
        if (u_cstr(a1, raw, sizeof raw) < 0 || raw[0] == '\0') {
            st.last_error = 87;             /* ERROR_INVALID_PARAMETER */
            return 0;
        }
        if (win32_system_dll(raw)) {
            serial_write("win32: LoadLibraryA system '");
            serial_write(raw);
            serial_write("' -> ");
            serial_write_hex(st.dll_base);
            serial_write("\n");
            return (int64_t)st.dll_base;
        }
        if (win32_normalize_path(raw, norm, sizeof norm) != 0) {
            st.last_error = 123;            /* ERROR_INVALID_NAME */
            return 0;
        }
        const char *path = norm;
        int bare = 1;
        for (unsigned i = 0; raw[i]; i++)
            if (raw[i] == '/' || raw[i] == '\\' || raw[i] == ':')
                bare = 0;
        if (bare) {
            /* Lot 10: Windows searches the directory of the running exe first,
             * then the system directory (/apps here), then the current one. */
            char exedir[200];
            exedir[0] = '\0';
            const char *ep = pe_exe_path();
            if (ep != NULL && ep[0] != '\0') {
                const char *sl = NULL;
                for (const char *q = ep; *q; q++)
                    if (*q == '/' || *q == '\\')
                        sl = q;
                if (sl != NULL) {
                    unsigned n = 0;
                    for (const char *q = ep; q <= sl && n + 1 < sizeof exedir; q++)
                        exedir[n++] = *q == '\\' ? '/' : *q;
                    exedir[n] = '\0';
                }
            }
            if (exedir[0] != '\0' &&
                dll_bare_candidate(exedir, raw, apps, sizeof apps) &&
                vfs_file_exists(apps))
                path = apps;
            for (int di = 0; di < st.dll_dir_n && path == norm; di++) {
                if (dll_bare_candidate(st.dll_dirs[di], raw, apps, sizeof apps) &&
                    vfs_file_exists(apps))
                    path = apps;
            }
            if (path == norm &&
                dll_bare_candidate("/apps/", raw, apps, sizeof apps) &&
                vfs_file_exists(apps))
                path = apps;
        }
        uint64_t base = 0, entry = 0;
        uint32_t exports = 0;
        base = pe_load_dll(path, &entry, &exports);
        if (base == 0 && path != norm && vfs_file_exists(norm))
            base = pe_load_dll(norm, &entry, &exports);
        if (base == 0) {
            serial_write("win32: LoadLibraryA failed '");
            serial_write(raw);
            serial_write("'\n");
            st.last_error = 126;            /* ERROR_MOD_NOT_FOUND */
            return 0;
        }
        serial_write("win32: LoadLibraryA '");
        serial_write(raw);
        serial_write("' -> ");
        serial_write_hex(base);
        serial_write("\n");
        if (entry != 0) {
            st.cb_module = base;
            st.cb_ret = base;
            if (!prepare_upcall(f, entry, base, DLL_PROCESS_ATTACH, 0, 0,
                                CB_DLL_ATTACH)) {
                pe_forget_dll(base);
                return 0;
            }
            *upcalled = 1;
            return 0;
        }
        return (int64_t)base;
    }
    case WIN32_API_GetProcAddress: {
        uint64_t addr = 0;
        char name[128];
        if (a2 < 0x10000) {
            addr = pe_get_proc(a1, NULL, (unsigned)a2);
            serial_write("win32: GetProcAddress ordinal ");
            serial_write_dec((uint64_t)a2);
        } else if (u_cstr(a2, name, sizeof name) >= 0) {
            addr = pe_get_proc(a1, name, 0);
            serial_write("win32: GetProcAddress ");
            serial_write(name);
        } else {
            st.last_error = 87;             /* ERROR_INVALID_PARAMETER */
            return 0;
        }
        serial_write(" -> ");
        if (addr != 0) {
            serial_write_hex(addr);
            serial_write("\n");
            return (int64_t)addr;
        }
        serial_write("failed\n");
        st.last_error = 127;                /* ERROR_PROC_NOT_FOUND */
        return 0;
    }
    case WIN32_API_FreeLibrary: {
        uint64_t entry = 0;
        int remaining = 0;
        if (a1 == st.dll_base && a1 != 0) {
            /* v0.1.588: the system DLL handle is not unloaded. */
            serial_write("win32: FreeLibrary system ");
            serial_write_hex(a1);
            serial_write(" ignored\n");
            return 1;
        }
        if (!pe_release_dll(a1, &entry, &remaining)) {
            serial_write("win32: FreeLibrary unknown handle ");
            serial_write_hex(a1);
            serial_write("\n");
            return 0;
        }
        serial_write("win32: FreeLibrary ");
        serial_write_hex(a1);
        if (remaining > 0) {
            serial_write(" refs left ");
            serial_write_dec((uint64_t)remaining);
            serial_write("\n");
            return 1;
        }
        serial_write("\n");
        if (entry != 0) {
            st.cb_module = a1;
            st.cb_ret = 1;
            if (prepare_upcall(f, entry, a1, DLL_PROCESS_DETACH, 0, 0,
                               CB_DLL_DETACH)) {
                *upcalled = 1;
                return 0;
            }
            /* no stack room for DllMain: still unload, as Windows would on
             * a broken entry point rather than keep the module forever. */
        }
        pe_forget_dll(a1);
        return 1;
    }

    /* --- user32 -------------------------------------------------------- */
    case WIN32_API_RegisterClassA: {
        uint8_t wc[72];
        if (!u_read(a1, wc, sizeof wc))
            return 0;
        uint64_t proc;
        memcpy(&proc, wc + 8, 8);
        uint32_t brush;
        memcpy(&brush, wc + 48, 4);
        uint64_t nameptr;
        memcpy(&nameptr, wc + 64, 8);
        char name[64];
        if (u_cstr(nameptr, name, sizeof name) < 0)
            return 0;
        for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++) {
            if (!st.classes[i].used) {
                st.classes[i].used = 1;
                st.classes[i].proc = proc;
                st.classes[i].brush = brush;
                st.classes[i].is_wide = 0;
                copy_str(st.classes[i].name, sizeof st.classes[i].name, name);
                serial_write("win32: RegisterClassA ");
                serial_write(name);
                serial_write("\n");
                return 0xC001 + (int64_t)i;
            }
        }
        return 0;
    }
    case WIN32_API_CreateWindowExA:
        return gui_create_window(f, a1, a2, a3, (uint32_t)a4,
                                 (int32_t)arg_on_stack(f, 5),
                                 (int32_t)arg_on_stack(f, 6),
                                 (int32_t)arg_on_stack(f, 7),
                                 (int32_t)arg_on_stack(f, 8),
                                 arg_on_stack(f, 9), arg_on_stack(f, 10),
                                 0, 0, "CreateWindowExA", upcalled);
    case WIN32_API_DefWindowProcA: {
        struct win32_window *w = win_for(a1);
        return gui_def_window_proc(w, (uint32_t)a2, a3, a4);
    }
    case WIN32_API_ShowWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        int prev = w->visible;
        gui_show_window(w, (int)a2);
        serial_write("win32: ShowWindow hwnd ");
        serial_write_hex(w->hwnd);
        serial_write("\n");
        return prev;
    }
    case WIN32_API_UpdateWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        if (send_paint(f, w, CB_UPDATE)) {
            *upcalled = 1;
            return 0;
        }
        return 1;
    }
    case WIN32_API_GetMessageA:
        return gui_get_message(f, a1, 0);
    case WIN32_API_DispatchMessageA:
        return gui_dispatch_message(f, a1, 0, upcalled);
    case WIN32_API_MessageBoxA: {
        char text[128], caption[64];
        if (u_cstr(a2, text, sizeof text) < 0)
            text[0] = '\0';
        if (u_cstr(a3, caption, sizeof caption) < 0)
            caption[0] = '\0';
        serial_write("win32: MessageBoxA '");
        serial_write(text);
        serial_write("' caption '");
        serial_write(caption);
        serial_write("'\n");
        return 1;                      /* IDOK */
    }
    case WIN32_API_PostQuitMessage:
        st.quit_posted = 1;
        return 0;
    case WIN32_API_BeginPaint: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        uint8_t ps[72];
        memset(ps, 0, sizeof ps);
        uint64_t hdc = 0x8000 | w->hwnd;
        memcpy(ps, &hdc, 8);
        int32_t r[4] = { 0, 0, w->w, w->h - (w->is_child ? 0 : w->client_dy) };
        memcpy(ps + 12, r, 16);
        if (!u_write(a2, ps, sizeof ps))
            return 0;
        return (int64_t)hdc;
    }
    case WIN32_API_EndPaint: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        present_window(w);
        return 1;
    }
    case WIN32_API_GetClientRect: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        int32_t r[4] = { 0, 0, w->w, w->h - (w->is_child ? 0 : w->client_dy) };
        if (!u_write(a2, r, 16))
            return 0;
        return 1;
    }
    case WIN32_API_InvalidateRect:
        st.paint_posted = 0;
        return 1;
    case WIN32_API_DestroyWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        if (!w->is_child && w->proc != 0) {
            /* WM_DESTROY runs from the message loop; the window stays valid
             * until the application posts WM_QUIT and exits. */
            gui_post_message(w->hwnd, WM_DESTROY, 0, 0);
            gui_show_window(w, 0);
        } else {
            gui_destroy_window(w);
        }
        serial_write("win32: DestroyWindow hwnd ");
        serial_write_hex(a1);
        serial_write("\n");
        return 1;
    }

    /* --- gdi32 --------------------------------------------------------- */
    case WIN32_API_CreateSolidBrush:
        return (int64_t)(0x01000000ULL | (a1 & 0xFFFFFFULL));
    case WIN32_API_FillRect: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t))
            return 0;
        int32_t r[4];
        if (!u_read(a2, r, 16))
            return 0;
        uint32_t rgb = (a3 & 0xFF000000ULL) == 0x01000000ULL
                           ? colorref_to_rgb(a3) : 0xFFFFFFu;
        gt_fill(&t, r[0], r[1], r[2], r[3], rgb);
        return 1;
    }
    case WIN32_API_TextOutA: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t))
            return 0;
        char text[256];
        if (u_cstr(a4, text, sizeof text) < 0)
            return 0;
        gt_text(&t, (int)(int32_t)a2, (int)(int32_t)a3, text,
                t.text ? t.text : 0xFFFFFFu);
        return 1;
    }

    /* --- kernel32: threads and synchronization (v0.1.554) --------------- */
    case WIN32_API_CreateThread: {
        uint64_t lp_tid = arg_on_stack(f, 6);
        uint64_t h = wt_create_thread(a3, a4, lp_tid);
        if (h == 0)
            return 0;
        serial_write("win32: CreateThread start ");
        serial_write_hex(a3);
        serial_write(" param ");
        serial_write_hex(a4);
        serial_write(" -> handle ");
        serial_write_hex(h);
        serial_write("\n");
        return (int64_t)h;
    }
    case WIN32_API_ExitThread: {
        wt_exit_current(f, (int)(uint32_t)a1, upcalled);
        return 0;
    }
    case WIN32_API_WaitForSingleObject: {
        uint64_t h = a1;
        uint64_t ms = a2;
        {
            int64_t wres = 0;
            if (win32_proc_wait(h, ms, &wres) != 0)
                return wres;
        }
        struct wthread *t = wt_find_handle(h);
        if (t == NULL) {
            if (ws_find(h) == NULL)
                return (int64_t)WAIT_FAILED;
            uint64_t ds = 0;
            if (ms != WAIT_INFINITE) {
                uint64_t ts = (ms + 9) / 10;
                ds = timer_ticks() + (ts ? ts : 1);
            }
            for (;;) {
                win32_aio_poll();
                if (ws_try(h, wt_oid())) {
                    serial_write("win32: WaitForSingleObject sync acquired\n");
                    return (int64_t)WAIT_OBJECT_0;
                }
                if (ms == 0)
                    return (int64_t)WAIT_TIMEOUT;
                /* Pending async file I/O: wait for its completion deadline. */
                if (win32_aio_pending() && ws_find(h) != NULL) {
                    if (ds != 0 && timer_ticks() >= ds)
                        return (int64_t)WAIT_TIMEOUT;
                    win32_pause_irq();
                    continue;
                }
                /* Cooperative child still queued: run it, then recheck. */
                if (win32_run_pending_child())
                    continue;
                break;
            }
            if (ds != 0 && timer_ticks() >= ds)
                return (int64_t)WAIT_TIMEOUT;
            serial_write("win32: WaitForSingleObject sync blocks tid ");
            serial_write_dec((uint64_t)wt_tid());
            serial_write("\n");
            wt_block_wait_set(f, &h, 1, 0, ds, WAIT_TIMEOUT);
            *upcalled = 1;
            return 0;
        }
        if (t->state == WT_EXITED) {
            serial_write("win32: WaitForSingleObject ");
            serial_write_hex(h);
            serial_write(" signalled\n");
            return (int64_t)WAIT_OBJECT_0;
        }
        if (ms == 0)
            return (int64_t)WAIT_TIMEOUT;
        uint64_t deadline = 0;
        if (ms != WAIT_INFINITE) {
            uint64_t ticks = (ms + 9) / 10;
            deadline = timer_ticks() + (ticks ? ticks : 1);
        }
        serial_write("win32: WaitForSingleObject ");
        serial_write_hex(h);
        serial_write(" blocks tid ");
        serial_write_dec((uint64_t)wt_tid());
        serial_write("\n");
        wt_block_and_switch(f, WT_WAIT_THREAD, h, deadline, WAIT_TIMEOUT);
        *upcalled = 1;
        return 0;
    }
    case WIN32_API_InitializeCriticalSection: {
        uint32_t init[10];
        memset(init, 0, sizeof init);
        init[2] = 0xFFFFFFFFu;          /* LockCount = -1, RecursionCount = 0 */
        init[4] = 0; init[5] = 0;       /* OwningThread = 0 */
        if (!u_write(a1, init, sizeof init))
            return 0;
        return 1;
    }
    case WIN32_API_EnterCriticalSection: {
        uint32_t tid = wt_tid();
        if (!wt_cs_try_acquire(a1, tid)) {
            serial_write("win32: EnterCriticalSection blocks tid ");
            serial_write_dec((uint64_t)tid);
            serial_write("\n");
            wt_block_and_switch(f, WT_WAIT_CS, a1, 0, 0);
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    case WIN32_API_LeaveCriticalSection: {
        uint32_t tid = wt_tid();
        uint32_t lock = 0, rec = 0;
        uint64_t owner = 0;
        if (!u_read(a1 + 8, &lock, 4) || !u_read(a1 + 12, &rec, 4) ||
            !u_read(a1 + 16, &owner, 8) || owner != (uint64_t)tid)
            return 0;
        if (rec > 0)
            rec--;
        if (rec == 0) {
            owner = 0;
            lock = 0xFFFFFFFFu;
            u_write(a1 + 8, &lock, 4);
            u_write(a1 + 12, &rec, 4);
            u_write(a1 + 16, &owner, 8);
            serial_write("win32: LeaveCriticalSection wakes waiters\n");
            /* Hand the section to the first waiter that can take it. */
            for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
                struct wthread *t = &threads[i];
                if (t->used && t->state == WT_BLOCKED &&
                    t->wait_kind == WT_WAIT_CS && t->wait_arg == a1) {
                    if (wt_cs_try_acquire(a1, (uint32_t)t->tid))
                        wt_ready(t, 0);
                }
            }
        } else {
            u_write(a1 + 12, &rec, 4);
        }
        return 0;
    }
    case WIN32_API_DeleteCriticalSection:
        return 0;
    case WIN32_API_GetCurrentThreadId:
        return (int64_t)wt_tid();

    /* --- kernel32: mutex, event, semaphore, thread exit code (v0.1.561) - */
    case WIN32_API_CreateMutexA: {
        char name[WS_NAME_MAX];
        name[0] = '\0';
        if (a3 != 0 && u_cstr(a3, name, sizeof name) < 0) {
            st.last_error = 87;
            return 0;
        }
        uint64_t owner = (a2 != 0) ? wt_oid() : 0;
        uint64_t h = ws_create(WS_MUTEX, 0, 0, 0, owner, name);
        if (h != 0) {
            serial_write("win32: CreateMutexA -> handle ");
            serial_write_hex(h);
            if (name[0] != '\0') {
                serial_write(" name '");
                serial_write(name);
                serial_write("'");
            }
            serial_write("\n");
        }
        return (int64_t)h;
    }
    case WIN32_API_ReleaseMutex: {
        struct wsync *s = ws_find(a1);
        if (s == NULL || s->type != WS_MUTEX || s->owner != wt_oid())
            return 0;
        if (--s->rec <= 0) {
            s->owner = 0;
            s->rec = 0;
            serial_write("win32: ReleaseMutex wakes waiters\n");
            ws_wake(a1);
        }
        return 1;
    }
    case WIN32_API_CreateEventA: {
        char name[WS_NAME_MAX];
        name[0] = '\0';
        if (a4 != 0 && u_cstr(a4, name, sizeof name) < 0) {
            st.last_error = 87;
            return 0;
        }
        uint64_t h = ws_create(WS_EVENT, a2 != 0, a3 != 0, 0, 0, name);
        if (h != 0) {
            serial_write("win32: CreateEventA -> handle ");
            serial_write_hex(h);
            if (name[0] != '\0') {
                serial_write(" name '");
                serial_write(name);
                serial_write("'");
            }
            serial_write("\n");
        }
        return (int64_t)h;
    }
    case WIN32_API_CreateSemaphoreA: {
        int init = (int)(int32_t)a2, max = (int)(int32_t)a3;
        if (init < 0 || max <= 0 || init > max)
            return 0;
        char name[WS_NAME_MAX];
        name[0] = '\0';
        if (a4 != 0 && u_cstr(a4, name, sizeof name) < 0) {
            st.last_error = 87;
            return 0;
        }
        uint64_t h = ws_create(WS_SEM, 0, init, max, 0, name);
        if (h != 0) {
            serial_write("win32: CreateSemaphoreA -> handle ");
            serial_write_hex(h);
            if (name[0] != '\0') {
                serial_write(" name '");
                serial_write(name);
                serial_write("'");
            }
            serial_write("\n");
        }
        return (int64_t)h;
    }
    case WIN32_API_SetEvent: {
        struct wsync *s = ws_find(a1);
        if (s == NULL || s->type != WS_EVENT)
            return 0;
        s->set = 1;
        serial_write("win32: SetEvent wakes waiters\n");
        ws_wake(a1);
        return 1;
    }
    case WIN32_API_ResetEvent: {
        struct wsync *s = ws_find(a1);
        if (s == NULL || s->type != WS_EVENT)
            return 0;
        s->set = 0;
        return 1;
    }
    case WIN32_API_ReleaseSemaphore: {
        struct wsync *s = ws_find(a1);
        int rel = (int)(int32_t)a2;
        if (s == NULL || s->type != WS_SEM || rel <= 0 || s->count + rel > s->max)
            return 0;
        int prev = s->count;
        s->count += rel;
        if (a3 != 0) {
            int32_t p32 = prev;
            if (!u_write(a3, &p32, 4))
                return 0;
        }
        serial_write("win32: ReleaseSemaphore wakes waiters\n");
        ws_wake(a1);
        return 1;
    }
    case WIN32_API_GetExitCodeThread: {
        struct wthread *t = wt_find_handle(a1);
        if (t == NULL)
            return 0;
        uint32_t c = (uint32_t)t->exit_code;
        if (a2 != 0 && !u_write(a2, &c, 4))
            return 0;
        return 1;
    }
    /* --- v0.1.604: kernel32 files -------------------------------------- */
    case WIN32_API_GetFileSize: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0xFFFFFFFFu; }
        uint64_t sz = (uint64_t)vfs_size(fh->fd);
        if (a2 != 0) {
            uint32_t hi = (uint32_t)(sz >> 32);
            if (!u_write(a2, &hi, 4)) return 0xFFFFFFFFu;
        }
        return (int64_t)(uint32_t)sz;
    }
    case WIN32_API_SetFilePointer: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return -1; }
        int64_t dist = (int32_t)(uint32_t)a2;
        uint64_t high = 0;
        if (a3 != 0 && !u_read(a3, &high, 4)) return -1;
        dist += (int64_t)(uint32_t)high << 32;
        int whence = (int)a4 == 1 ? 1 : ((int)a4 == 2 ? 2 : 0);
        int64_t r = vfs_seek(fh->fd, dist, whence);
        if (r < 0) { st.last_error = 131; return -1; }
        return (int64_t)(uint32_t)r;
    }
    case WIN32_API_GetFileAttributesA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 || win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 3; return 0xFFFFFFFFu;
        }
        struct wc_stat stt;
        if (vfs_stat(path, &stt) != 0) { st.last_error = 2; return 0xFFFFFFFFu; }
        uint32_t attr = stt.type == WC_ENTRY_DIR ? 0x10u : 0xA0u;
        if (vfs_is_readonly(path)) attr |= 1u;
        if (vfs_is_hidden(path)) attr |= 2u;
        if (vfs_is_system(path)) attr |= 4u;
        return (int64_t)attr;
    }
    case WIN32_API_DeleteFileA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 || win32_normalize_path(raw, path, sizeof path) != 0)
            return 0;
        if (vfs_remove(path) != 0) { st.last_error = 2; return 0; }
        return 1;
    }
    case WIN32_API_MoveFileA: {
        char r1[128], p1[128], r2[128], p2[128];
        if (u_cstr(a1, r1, sizeof r1) < 0 || u_cstr(a2, r2, sizeof r2) < 0 ||
            win32_normalize_path(r1, p1, sizeof p1) != 0 ||
            win32_normalize_path(r2, p2, sizeof p2) != 0)
            return 0;
        return vfs_rename(p1, p2) == 0 ? 1 : 0;
    }
    case WIN32_API_CreateDirectoryA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 || win32_normalize_path(raw, path, sizeof path) != 0)
            return 0;
        return vfs_mkdir(path) == 0 ? 1 : 0;
    }
    case WIN32_API_GetCurrentDirectoryA: {
        const char *cwd = win32_cwd();
        uint64_t n = 0;
        while (cwd[n]) n++;
        if (a1 == 0 || !u_ok(a2, n + 1, 1)) return 0;
        if (!u_write(a2, cwd, n + 1)) return 0;
        return (int64_t)n;
    }
    case WIN32_API_GetTempPathA: {
        const char *tmp = "/tmp/";
        uint64_t n = 5;
        if (a1 > n) {
            if (!u_write(a2, tmp, n + 1)) return 0;
        }
        return (int64_t)n;
    }
    case WIN32_API_GetFileType: {
        if ((int64_t)a1 == (int64_t)STD_INPUT_HANDLE &&
            (shell_pipe_bound() || shell_input_bound()))
            return 3;              /* FILE_TYPE_PIPE */
        {
            int pidx = 0, pwr = 0;
            if (wpipe_decode(a1, WIN32_PIPE_HANDLE_BASE, &pidx, &pwr))
                return 3;              /* FILE_TYPE_PIPE */
        }
        if ((int64_t)a1 == (int64_t)STD_INPUT_HANDLE ||
            (int64_t)a1 == (int64_t)STD_OUTPUT_HANDLE ||
            (int64_t)a1 == (int64_t)STD_ERROR_HANDLE)
            return 2;                  /* FILE_TYPE_CHAR */
        struct win32_file *fh = file_for(a1);
        if (fh != NULL)
            return 1;                  /* FILE_TYPE_DISK */
        return 0;                      /* FILE_TYPE_UNKNOWN */
    }
    case WIN32_API_FlushFileBuffers:
        /* Flush the writable store to the data disk (or the FAT volumes when
         * the machine boots without one): Setup.exe calls this after copying
         * an application and writing its uninstall entry so they persist. */
        disk_save();
        return 1;
    case WIN32_API_SetEndOfFile: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        int64_t end = vfs_seek(fh->fd, 0, 1);
        if (end < 0) { st.last_error = 5; return 0; }
        int64_t r = vfs_ftruncate(fh->fd, (uint64_t)end);
        if (r != 0) { st.last_error = 5; return 0; }
        serial_write("win32: SetEndOfFile size ");
        serial_write_dec((uint64_t)end);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_FindFirstFileA: {
        char raw[128], path[128];
        if (u_cstr(a1, raw, sizeof raw) < 0 || win32_normalize_path(raw, path, sizeof path) != 0)
            return INVALID_HANDLE_VALUE;
        char dir[128], pat[64];
        int last = -1;
        for (int i = 0; path[i]; i++) if (path[i] == '/') last = i;
        if (last < 0) { copy_str(dir, sizeof dir, "/"); copy_str(pat, sizeof pat, path); }
        else {
            copy_str(dir, sizeof dir, path);
            dir[last > 0 ? last : 1] = '\0';
            copy_str(pat, sizeof pat, path + last + 1);
        }
        if (pat[0] == '\0') copy_str(pat, sizeof pat, "*");
        for (unsigned i = 0; i < WIN32_MAX_FINDS; i++) {
            if (st.finds[i].used) continue;
            st.finds[i].used = 1;
            copy_str(st.finds[i].dir, sizeof st.finds[i].dir, dir);
            copy_str(st.finds[i].pat, sizeof st.finds[i].pat, pat);
            st.finds[i].idx = 0;
            uint64_t h = 0x400 + i;
            struct win32_find *fnd = &st.finds[i];
            for (;;) {
                struct wc_dirent de;
                memset(&de, 0, sizeof de);
                if (vfs_readdir(fnd->dir, fnd->idx, &de) != 0) {
                    fnd->used = 0;
                    st.last_error = 2;
                    return INVALID_HANDLE_VALUE;
                }
                fnd->idx++;
                if (de.name[0] == '\0') {
                    fnd->used = 0; st.last_error = 2; return INVALID_HANDLE_VALUE;
                }
                if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
                    continue;
                if (!win32_wild_match(fnd->pat, de.name))
                    continue;
                char full[256];
                unsigned o = 0;
                for (unsigned k = 0; fnd->dir[k] && o + 80 < sizeof full; k++)
                    full[o++] = fnd->dir[k];
                if (o == 0 || full[o - 1] != '/')
                    full[o++] = '/';
                for (unsigned k = 0; de.name[k] && o + 65 < sizeof full; k++)
                    full[o++] = de.name[k];
                full[o] = '\0';
                uint8_t fd[320];
                win32_find_fill(full, de.name, &de, fd);
                if (!u_write(a2, fd, sizeof fd)) return INVALID_HANDLE_VALUE;
                return (int64_t)h;
            }
        }
        st.last_error = 8;
        return INVALID_HANDLE_VALUE;
    }
    case WIN32_API_FindNextFileA: {
        if (a1 < 0x400 || a1 >= 0x400 + WIN32_MAX_FINDS) return 0;
        struct win32_find *fnd = &st.finds[a1 - 0x400];
        if (!fnd->used) return 0;
        for (;;) {
            struct wc_dirent de;
            memset(&de, 0, sizeof de);
            if (vfs_readdir(fnd->dir, fnd->idx, &de) != 0) return 0;
            fnd->idx++;
            if (de.name[0] == '\0') return 0;
            if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0)
                continue;
            if (!win32_wild_match(fnd->pat, de.name))
                continue;
            char full[256];
            unsigned o = 0;
            for (unsigned k = 0; fnd->dir[k] && o + 80 < sizeof full; k++)
                full[o++] = fnd->dir[k];
            if (o == 0 || full[o - 1] != '/')
                full[o++] = '/';
            for (unsigned k = 0; de.name[k] && o + 65 < sizeof full; k++)
                full[o++] = de.name[k];
            full[o] = '\0';
            uint8_t fd[320];
            win32_find_fill(full, de.name, &de, fd);
            if (!u_write(a2, fd, sizeof fd)) return 0;
            return 1;
        }
    }
    case WIN32_API_FindClose:
        if (a1 >= 0x400 && a1 < 0x400 + WIN32_MAX_FINDS)
            st.finds[a1 - 0x400].used = 0;
        return 1;

    /* --- v0.1.604: virtual memory and heaps ---------------------------- */
    case WIN32_API_VirtualAlloc: {
        uint64_t addr = a1, size = a2;
        uint32_t type = (uint32_t)a3, prot = (uint32_t)a4;
        if (size == 0 || !(type & (0x1000u | 0x2000u))) {
            st.last_error = 87;
            return 0;
        }
        if ((type & 0x1000u) && !valloc_prot_ok(prot)) {
            st.last_error = 87;
            return 0;
        }
        uint64_t rounded = (size + 0xFFFULL) & ~0xFFFULL;
        if (rounded == 0 || rounded < size) {
            st.last_error = 8;
            return 0;
        }
        if (addr == 0) {
            uint64_t gran = (size + 0xFFFFULL) & ~0xFFFFULL;
            if (gran < size) { st.last_error = 8; return 0; }
            int big = gran >= 0x10000000ULL;
            uint64_t *nxt = big ? &valloc_big_next : &valloc_next;
            uint64_t end = big ? VALLOC_BIG_END : VALLOC_END;
            if (gran == 0 || *nxt + gran > end || *nxt + gran < *nxt) {
                st.last_error = 8;      /* ERROR_NOT_ENOUGH_MEMORY */
                return 0;
            }
            addr = *nxt;
            *nxt += gran;
            if (!valloc_record_alloc(addr, gran)) {
                *nxt -= gran;
                st.last_error = 8;
                return 0;
            }
        } else {
            if ((addr & 0xFFFULL) != 0) {
                st.last_error = 487;
                return 0;
            }
            uint64_t end = addr + size;
            if (end < addr || !valloc_addr_ok(addr) || !valloc_addr_ok(end - 1)) {
                st.last_error = 487;    /* ERROR_INVALID_ADDRESS */
                return 0;
            }
            if (valloc_alloc_index(addr) < 0) {
                uint64_t span = rounded;
                if (type & 0x2000u)
                    span = (size + 0xFFFFULL) & ~0xFFFFULL;
                if (span < size || !valloc_record_alloc(addr, span)) {
                    st.last_error = 8;
                    return 0;
                }
            }
        }
        if ((type & 0x1000u) && !valloc_commit(addr, addr + size, prot)) {
            st.last_error = 8;
            return 0;
        }
        return (int64_t)addr;
    }
    case WIN32_API_VirtualFree: {
        uint64_t addr = a1, size = a2;
        uint32_t type = (uint32_t)a3;
        if (addr == 0) { st.last_error = 487; return 0; }
        if (!valloc_addr_ok(addr))
            return 1;
        if (type & 0x8000u) {             /* MEM_RELEASE */
            if (size != 0) { st.last_error = 87; return 0; }
            int ai = valloc_alloc_exact(addr);
            if (ai < 0)
                ai = valloc_alloc_index(addr);
            if (ai < 0) { st.last_error = 487; return 0; }
            uint64_t base = vallas[ai].base, span = vallas[ai].size;
            valloc_free_range(base, span);
            for (unsigned i = (unsigned)ai; i + 1 < nvallas; i++)
                vallas[i] = vallas[i + 1];
            nvallas--;
            serial_write("win32: VirtualFree release va ");
            serial_write_hex(base);
            serial_write(" size ");
            serial_write_dec(span);
            serial_write("\n");
            return 1;
        }
        if ((type & 0x4000u) && size != 0) { /* MEM_DECOMMIT */
            uint64_t end = addr + size;
            if (end < addr || !valloc_addr_ok(end - 1)) {
                st.last_error = 487;
                return 0;
            }
            valloc_free_range(addr, size);
            serial_write("win32: VirtualFree decommit va ");
            serial_write_hex(addr);
            serial_write(" size ");
            serial_write_dec(size);
            serial_write("\n");
            return 1;
        }
        st.last_error = 87;
        return 0;
    }
    case WIN32_API_VirtualProtect: {
        uint64_t addr = a1, size = a2;
        uint32_t prot = (uint32_t)a3;
        if (size == 0 || (addr & 0xFFFULL) != 0 || !valloc_prot_ok(prot)) {
            st.last_error = 87;
            return 0;
        }
        uint64_t end = addr + size;
        if (end < addr || ((end + 0xFFFULL) & ~0xFFFULL) < end) {
            st.last_error = 487;
            return 0;
        }
        end = (end + 0xFFFULL) & ~0xFFFULL;
        uint32_t old = 0;
        int have_old = 0;
        for (uint64_t va = addr; va < end; va += 0x1000) {
            int pi = valloc_find_page(va);
            if (pi < 0) { st.last_error = 487; return 0; }
            if (!have_old) { old = vpages[pi].prot; have_old = 1; }
        }
        for (uint64_t va = addr; va < end; va += 0x1000) {
            int pi = valloc_find_page(va);
            vpages[pi].prot = prot;
            if (!valloc_apply_page((unsigned)pi)) {
                st.last_error = 8;
                return 0;
            }
        }
        if (a4 != 0 && !u_write(a4, &old, 4))
            return 0;
        serial_write("win32: VirtualProtect va ");
        serial_write_hex(addr);
        serial_write(" size ");
        serial_write_dec(size);
        serial_write(" old ");
        serial_write_hex(old);
        serial_write(" new ");
        serial_write_hex(prot);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_LocalAlloc:
    case WIN32_API_GlobalAlloc: {
        int zero = (a1 & 0x40) != 0;
        return (int64_t)heap_alloc_user(a2, zero);
    }
    case WIN32_API_LocalFree:
    case WIN32_API_GlobalFree:
        return 0;
    case WIN32_API_GetProcessHeap:
        return (int64_t)PE_HEAP_BASE;
    case WIN32_API_HeapReAlloc: {
        uint64_t old = a3 != 0 ? wheap_size(a3) : 0;
        uint64_t np = heap_alloc_user(a4, 0);
        if (np == 0) return 0;
        if (a3 != 0) {
            uint64_t n = old < a4 ? old : a4;
            if (n != 0 && u_ok(a3, n, 0) && u_ok(np, n, 1))
                u_read(a3, (void *)(uintptr_t)np, n);
            wheap_forget(a3);
        }
        return (int64_t)np;
    }
    case WIN32_API_HeapSize:
        return (int64_t)wheap_size(a3);

    /* --- v0.1.604: module, process, strings, time ---------------------- */
    case WIN32_API_GetModuleHandleA: {
        if (a1 == 0) return (int64_t)st.exe_base;
        char raw[128];
        if (u_cstr(a1, raw, sizeof raw) < 0) { st.last_error = 87; return 0; }
        uint64_t m = pe_lookup_module(raw, st.exe_base);
        if (m != 0) return (int64_t)m;
        st.last_error = 126;
        return 0;
    }
    case WIN32_API_GetModuleFileNameA: {
        char path[128];
        const char *pp = (a1 != 0 && a1 != st.exe_base && a1 != 0 && a1 != st.dll_base)
                             ? pe_module_path(a1) : NULL;
        if (pp != NULL) {
            copy_str(path, sizeof path, pp);
        } else if (a1 != 0 && a1 == st.dll_base) {
            copy_str(path, sizeof path, "C:\\Windows\\System32\\win32.dll");
        } else if (a1 != 0 && a1 != st.exe_base) {
            st.last_error = 126;
            return 0;
        } else {
            unsigned i = 0;
            char c = 0;
            while (i + 1 < sizeof path && u_read(st.cmdline + i, &c, 1) && c && c != ' ') {
                path[i++] = c;
            }
            path[i] = '\0';
        }
        uint64_t n = 0;
        while (path[n]) n++;
        if (a3 == 0 || !u_ok(a2, n + 1, 1)) return 0;
        if (!u_write(a2, path, n + 1)) return 0;
        if (a3 > n) return (int64_t)n;
        return (int64_t)(a3 - 1);
    }
    case WIN32_API_GetCurrentProcess: return (int64_t)(uint64_t)-1;
    case WIN32_API_GetCurrentProcessId: return 100;
    case WIN32_API_GetCurrentThread: return (int64_t)(uint64_t)-2;
    case WIN32_API_GetEnvironmentVariableA: {
        char name[64];
        if (u_cstr(a1, name, sizeof name) < 0 || name[0] == '\0') return 0;
        char envbuf[160];
        const char *val = NULL;
        if (shell_env_get(name, envbuf, (int)sizeof envbuf) >= 0) val = envbuf;
        else if (lcase_eq(name, "PATH")) val = "C:\\Windows\\System32;C:\\Windows";
        else if (lcase_eq(name, "TEMP") || lcase_eq(name, "TMP")) val = "C:\\tmp";
        else if (lcase_eq(name, "SYSTEMROOT") || lcase_eq(name, "WINDIR")) val = "C:\\Windows";
        if (val == NULL) { st.last_error = 203; return 0; }
        uint64_t n = 0;
        while (val[n]) n++;
        if (a2 == 0 || a3 == 0) return (int64_t)(n + 1);
        uint64_t w = n < a3 - 1 ? n : a3 - 1;
        for (uint64_t i = 0; i <= w; i++) {
            char c = i < w ? val[i] : '\0';
            if (!u_write(a2 + i, &c, 1)) return 0;
        }
        return (int64_t)w;
    }
    case WIN32_API_lstrlenA: {
        uint64_t n = 0;
        for (; n < 65536; n++) {
            char c = 0;
            if (!u_read(a1 + n, &c, 1) || c == '\0') break;
        }
        return (int64_t)n;
    }
    case WIN32_API_lstrcpyA: {
        char c = 0;
        uint64_t i = 0;
        do {
            if (!u_read(a2 + i, &c, 1)) return (int64_t)a1;
            if (!u_write(a1 + i, &c, 1)) return (int64_t)a1;
            i++;
        } while (c != '\0' && i < 4096);
        return (int64_t)a1;
    }
    case WIN32_API_lstrcmpA:
    case WIN32_API_lstrcmpiA: {
        int fold = id == WIN32_API_lstrcmpiA;
        for (uint64_t i = 0; i < 4096; i++) {
            char c1 = 0, c2 = 0;
            if (!u_read(a1 + i, &c1, 1)) c1 = 0;
            if (!u_read(a2 + i, &c2, 1)) c2 = 0;
            if (fold) {
                if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 + 32);
                if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 + 32);
            }
            if (c1 != c2) return (int64_t)((int)(unsigned char)c1 - (int)(unsigned char)c2);
            if (c1 == '\0') return 0;
        }
        return 0;
    }
    case WIN32_API_GetVersion:
        return 0x00060002;             /* Windows 8-era 6.2, as many shims report */
    case WIN32_API_GetTickCount64:
        return (int64_t)timer_ms();       /* v0.1.709: PIT-latched ms */
    case WIN32_API_QueryPerformanceCounter: {
        uint64_t v = timer_us() * 10ULL;  /* 10 MHz clock, sub-tick */
        if (!u_write(a1, &v, 8)) return 0;
        return 1;
    }
    case WIN32_API_QueryPerformanceFrequency: {
        uint64_t v = 10000000ULL;
        if (!u_write(a1, &v, 8)) return 0;
        return 1;
    }
    case WIN32_API_GetSystemTimeAsFileTime: {
        uint64_t v = 134416000000000000ULL + timer_us() * 10ULL;
        if (!u_write(a1, &v, 8)) return 0;
        return 0;
    }
    case WIN32_API_GetSystemTime:
    case WIN32_API_GetLocalTime: {
        uint16_t stime[8];
        uint64_t sec = timer_ticks() / 100;
        stime[0] = 2026; stime[1] = 12; stime[2] = 0; stime[3] = 27;
        stime[4] = (uint16_t)((8 + (sec / 3600)) % 24);
        stime[5] = (uint16_t)((sec / 60) % 60);
        stime[6] = (uint16_t)(sec % 60);
        stime[7] = (uint16_t)((timer_ticks() * 10) % 1000);
        if (!u_write(a1, stime, sizeof stime)) return 0;
        return 0;
    }
    case WIN32_API_MultiByteToWideChar: {
        uint64_t src = a3;
        int cb = (int32_t)a4;
        uint64_t dst = arg_on_stack(f, 5);
        int cc = (int32_t)arg_on_stack(f, 6);
        uint16_t *out = (uint16_t *)kmalloc(2048);
        if (out == NULL) return 0;
        int n = 0;
        for (int i = 0; i < 1024 && (cb < 0 || i < cb); i++) {
            uint8_t c = 0;
            if (!u_read(src + (uint64_t)i, &c, 1)) { kfree(out); return 0; }
            if (c == 0) { out[n++] = 0; if (cb < 0) break; if (cb == i + 1) break; continue; }
            if (c < 0x80) { out[n++] = c; }
            else if ((c & 0xE0) == 0xC0) {
                uint8_t c2 = 0;
                if (!u_read(src + (uint64_t)i + 1, &c2, 1)) { kfree(out); return 0; }
                out[n++] = (uint16_t)(((c & 0x1F) << 6) | (c2 & 0x3F));
                i++;
            } else {
                uint8_t c2 = 0, c3 = 0;
                if (!u_read(src + (uint64_t)i + 1, &c2, 1) ||
                    !u_read(src + (uint64_t)i + 2, &c3, 1)) { kfree(out); return 0; }
                out[n++] = (uint16_t)(((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F));
                i += 2;
            }
        }
        if (dst == 0 || cc <= 0) { kfree(out); return n; }
        int w = n < cc ? n : cc;
        int okw = u_write(dst, out, (uint64_t)w * 2);
        kfree(out);
        if (!okw) return 0;
        return w;
    }
    case WIN32_API_WideCharToMultiByte: {
        uint64_t src = a3;
        int cch = (int32_t)a4;
        uint64_t dst = arg_on_stack(f, 5);
        int cb = (int32_t)arg_on_stack(f, 6);
        char *out = (char *)kmalloc(4096);
        if (out == NULL) return 0;
        int n = 0;
        for (int i = 0; i < 1024 && (cch < 0 || i < cch); i++) {
            uint16_t ch = 0;
            if (!u_read(src + (uint64_t)i * 2, &ch, 2)) return 0;
            if (ch == 0) { out[n++] = 0; if (cch < 0) break; if (cch == i + 1) break; continue; }
            if (ch < 0x80) out[n++] = (char)ch;
            else if (ch < 0x800) {
                out[n++] = (char)(0xC0 | (ch >> 6));
                out[n++] = (char)(0x80 | (ch & 0x3F));
            } else {
                out[n++] = (char)(0xE0 | (ch >> 12));
                out[n++] = (char)(0x80 | ((ch >> 6) & 0x3F));
                out[n++] = (char)(0x80 | (ch & 0x3F));
            }
            if (n > 2030) break;
        }
        if (dst == 0 || cb == 0) { kfree(out); return n; }
        int w = n < cb ? n : cb;
        int okw = u_write(dst, out, (uint64_t)w);
        kfree(out);
        if (!okw) return 0;
        return w;
    }
    case WIN32_API_TlsAlloc: {
        for (unsigned i = 0; i < WIN32_TLS_SLOTS; i++) {
            if (!(st.tls_used & (1u << i))) {
                st.tls_used |= (1u << i);
                for (unsigned k = 0; k < PE_MAX_WTHREADS; k++)
                    threads[k].tls_dyn[i] = 0;
                st.tls[i] = 0;
                return (int64_t)i;
            }
        }
        return 0xFFFFFFFFu;
    }
    case WIN32_API_TlsFree:
        if (a1 < WIN32_TLS_SLOTS) {
            st.tls_used &= ~(1u << a1);
            st.tls[a1] = 0;
            for (unsigned k = 0; k < PE_MAX_WTHREADS; k++)
                threads[k].tls_dyn[a1] = 0;
            return 1;
        }
        return 0;
    case WIN32_API_TlsGetValue: {
        uint64_t *arr = wt_tls_arr();
        return a1 < WIN32_TLS_SLOTS ? (int64_t)arr[a1] : 0;
    }
    case WIN32_API_TlsSetValue: {
        if (a1 >= WIN32_TLS_SLOTS) return 0;
        uint64_t *arr = wt_tls_arr();
        arr[a1] = a2;
        return 1;
    }
    case WIN32_API_SwitchToThread:
        return 0;
    case WIN32_API_WaitForMultipleObjects: {
        unsigned count = (unsigned)a1;
        uint64_t handles = a2;
        int wait_all = (int)a3;
        uint64_t timeout = (uint32_t)a4;
        uint64_t hs[16];
        if (count == 0 || count > 16)
            return (int64_t)WAIT_FAILED;
        for (unsigned i = 0; i < count; i++) {
            if (!u_read(handles + (uint64_t)i * 8, &hs[i], 8))
                return (int64_t)WAIT_FAILED;
            if (ws_find(hs[i]) == NULL && wt_find_handle(hs[i]) == NULL &&
                win32_proc_find(hs[i]) < 0)
                return (int64_t)WAIT_FAILED;
        }
        uint64_t ds = 0;
        if (timeout != WAIT_INFINITE) {
            uint64_t ts = (timeout + 9) / 10;
            ds = timer_ticks() + (ts ? ts : 1);
        }
        for (;;) {
            unsigned which = 0;
            if (win32_wait_try_set(hs, count, wait_all, wt_oid(), &which)) {
                serial_write("win32: WaitForMultipleObjects -> ");
                serial_write_dec(wait_all ? 0 : (uint64_t)which);
                serial_write("\n");
                return (int64_t)(wait_all ? WAIT_OBJECT_0 : WAIT_OBJECT_0 + which);
            }
            if (timeout == 0)
                return (int64_t)WAIT_TIMEOUT;
            /* Run one queued cooperative child, then recheck the handles. */
            if (win32_run_pending_child())
                continue;
            if (ds != 0 && timer_ticks() >= ds)
                return (int64_t)WAIT_TIMEOUT;
            serial_write("win32: WaitForMultipleObjects blocks tid ");
            serial_write_dec((uint64_t)wt_tid());
            serial_write("\n");
            wt_block_wait_set(f, hs, count, wait_all, ds, WAIT_TIMEOUT);
            *upcalled = 1;
            return 0;
        }
    }
    case WIN32_API_GetSystemInfo: {
        uint8_t si[48];
        memset(si, 0, sizeof si);
        uint16_t arch = 9;          /* PROCESSOR_ARCHITECTURE_AMD64 */
        uint32_t page = 4096;
        uint64_t lo = 0x10000, hi = 0x7FFFFFFEFFFFULL;
        uint64_t mask = 1;
        uint32_t nproc = 1, ptype = 8664, gran = 0x10000;
        uint16_t level = 6, rev = 0;
        memcpy(si + 0, &arch, 2);
        memcpy(si + 4, &page, 4);
        memcpy(si + 8, &lo, 8);
        memcpy(si + 16, &hi, 8);
        memcpy(si + 24, &mask, 8);
        memcpy(si + 32, &nproc, 4);
        memcpy(si + 36, &ptype, 4);
        memcpy(si + 40, &gran, 4);
        memcpy(si + 44, &level, 2);
        memcpy(si + 46, &rev, 2);
        if (!u_write(a1, si, sizeof si)) return 0;
        return 0;
    }
    case WIN32_API_GetSystemDirectoryA: {
        const char *sdir = "C:\\Windows\\System32";
        uint64_t n = 19;
        if (a1 == 0 || a2 < n + 1 || !u_ok(a1, n + 1, 1)) return 0;
        if (!u_write(a1, sdir, n + 1)) return 0;
        return (int64_t)n;
    }
    case WIN32_API_GetEnvironmentStringsW: {
        if (st.env_block == 0) {
            static const char env[] = "PATH=C:\\Windows\\System32;C:\\Windows";
            uint64_t p = heap_alloc_user((sizeof env) * 2 + 4, 1);
            for (unsigned i = 0; i < sizeof env; i++) {
                uint16_t ch = (uint16_t)(unsigned char)env[i];
                memcpy((void *)(uintptr_t)(p + (uint64_t)i * 2), &ch, 2);
            }
            st.env_block = p;
        }
        return (int64_t)st.env_block;
    }
    case WIN32_API_FreeEnvironmentStringsW:
        return 1;
    case WIN32_API_GetConsoleMode: {
        int32_t h32 = (int32_t)a1;
        if (h32 == -10 && (shell_pipe_bound() || shell_input_bound())) {
            st.last_error = 6;
            return 0;
        }
        uint32_t mode = 7;
        if (h32 != -10 && h32 != -11 && h32 != -12) {
            st.last_error = 6;          /* ERROR_INVALID_HANDLE */
            return 0;
        }
        if (!u_write(a2, &mode, 4)) return 0;
        return 1;
    }
    case WIN32_API_SetConsoleCtrlHandler:
        return 1;
    case WIN32_API_SetErrorMode:
        return 0;
    case WIN32_API_DuplicateHandle: {
        if (a4 != 0 && !u_write(a4, &a2, 8)) return 0;
        return 1;
    }
    case WIN32_API_GetThreadContext: {
        if (a2 != 0 && u_ok(a2, 1232, 1)) {
            memset((void *)(uintptr_t)a2, 0, 1232);
        }
        return 1;
    }
    case WIN32_API_SetThreadContext:
        return 1;
    case WIN32_API_SuspendThread:
    case WIN32_API_ResumeThread:
        return 0;
    case WIN32_API_SetUnhandledExceptionFilter: {
        uint64_t prev = st.uef;
        st.uef = a1;
        serial_write("win32: SetUnhandledExceptionFilter ");
        serial_write_hex(a1);
        serial_write("\n");
        return (int64_t)prev;
    }
    case WIN32_API_SetProcessPriorityBoost:
        return 1;
    case WIN32_API_GetProcessAffinityMask: {
        uint64_t mask = 1;
        if (a2 != 0 && !u_write(a2, &mask, 8)) return 0;
        if (a3 != 0 && !u_write(a3, &mask, 8)) return 0;
        return 1;
    }
    case WIN32_API_WriteConsoleW:
        return console_emit_w(a2, a3, a4) ? 1 : 0;
    case WIN32_API_IsDebuggerPresent:
        return 0;

    /* --- v0.1.604: user32 window, cursor, input, timers ---------------- */
    case WIN32_API_GetDesktopWindow:
        return 1;
    case WIN32_API_GetDC: {
        if (a1 != 0 && win_for(a1) != NULL)
            return (int64_t)(0x8000 | win_for(a1)->hwnd);
        if (st.last_win >= 0 && st.wins[st.last_win].used)
            return (int64_t)(0x8000 | st.wins[st.last_win].hwnd);
        return 0x8000;
    }
    case WIN32_API_ReleaseDC:
        return 1;
    case WIN32_API_GetWindowRect: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        int32_t r[4] = { w->x, w->y, w->x + w->w, w->y + w->h };
        return u_write(a2, r, 16);
    }
    case WIN32_API_SetWindowTextA: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        gui_set_window_text(w, a2, 0);
        return 1;
    }
    case WIN32_API_GetWindowTextA: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        return gui_get_window_text(w, a2, a3, 0);
    }
    case WIN32_API_EnableWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        int prev = w->enabled;
        w->enabled = a2 ? 1 : 0;
        return prev;
    }
    case WIN32_API_MoveWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        gui_move_window(w, (int32_t)a2, (int32_t)a3, (int32_t)a4,
                        (int32_t)arg_on_stack(f, 5), 1);
        return 1;
    }
    case WIN32_API_SetWindowPos: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        gui_move_window(w, (int32_t)a3, (int32_t)a4,
                        (int32_t)arg_on_stack(f, 5),
                        (int32_t)arg_on_stack(f, 6), 1);
        return 1;
    }
    case WIN32_API_ShowCursor: {
        st.cursor_show += (int)(int32_t)a1;
        return (int64_t)st.cursor_show;
    }
    case WIN32_API_SetCapture: {
        uint64_t old = st.capture_hwnd;
        st.capture_hwnd = a1;
        if (a1 != 0)
            mouse_capture(1);
        serial_write("win32: SetCapture hwnd ");
        serial_write_hex(a1);
        serial_write("\n");
        return (int64_t)old;
    }
    case WIN32_API_ReleaseCapture:
        if (st.capture_hwnd != 0)
            serial_write("win32: ReleaseCapture\n");
        st.capture_hwnd = 0;
        mouse_capture(0);
        return 1;
    case WIN32_API_GetCursorPos: {
        int32_t pt[2] = { mouse_x(), mouse_y() };
        return u_write(a1, pt, 8);
    }
    case WIN32_API_SetCursorPos:
        mouse_warp((int)(int32_t)a1, (int)(int32_t)a2);
        return 1;
    case WIN32_API_GetAsyncKeyState:
        return (win32_vk_down((uint32_t)a1, 1) ? 0x8000 : 0);
    case WIN32_API_GetKeyState:
        return (win32_vk_down((uint32_t)a1, 0) ? 0x8000 : 0);
    case WIN32_API_MessageBeep:
        if (audio_present()) {
            (void)audio_queue_beep(880, 60);
            serial_write("win32: MessageBeep queued\n");
        } else {
            serial_write("win32: MessageBeep absent\n");
        }
        return 1;
    case WIN32_API_PeekMessageA:
        return gui_peek_message(f, a1, (int)arg_on_stack(f, 5) == 1, 0);
    case WIN32_API_TranslateMessage:
        return gui_translate_message(a1);
    case WIN32_API_PostMessageA:
        return gui_post_message(a1, (uint32_t)a2, a3, a4);
    case WIN32_API_SendMessageA:
        return gui_send_message(f, a1, (uint32_t)a2, a3, a4, 0, upcalled);
    case WIN32_API_LoadCursorA:
    case WIN32_API_SetCursor:
        return 1;
    case WIN32_API_SetTimer: {
        unsigned slot = WIN32_MAX_TIMERS;
        for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
            if (!st.timers[i].used) { slot = i; break; }
        if (slot == WIN32_MAX_TIMERS) return 0;
        uint32_t id = (uint32_t)a2;
        if (id == 0) {
            id = 1;
            while (id < 100) {
                int used = 0;
                for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
                    if (st.timers[i].used && st.timers[i].id == id) used = 1;
                if (!used) break;
                id++;
            }
        }
        struct win32_timer *t = &st.timers[slot];
        t->used = 1;
        t->hwnd = a1;
        t->id = id;
        t->interval = (uint32_t)a3;
        t->proc = a4;
        t->due = timer_ticks() + (t->interval + 9) / 10;
        if (t->due == timer_ticks()) t->due++;
        serial_write("win32: SetTimer id ");
        serial_write_dec(id);
        serial_write(" every ");
        serial_write_dec(t->interval);
        serial_write(" ms\n");
        return (int64_t)id;
    }
    case WIN32_API_KillTimer: {
        for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
            if (st.timers[i].used && st.timers[i].hwnd == a1 && st.timers[i].id == a2) {
                st.timers[i].used = 0;
                return 1;
            }
        return 0;
    }
    case WIN32_API_GetSystemMetrics:
        if (a1 == 0) return 1024;
        if (a1 == 1) return 768;
        if (a1 == 4) return 24;
        return 0;
    case WIN32_API_GetForegroundWindow: {
        if (st.focus_hwnd != 0) return (int64_t)st.focus_hwnd;
        if (st.last_win >= 0 && st.wins[st.last_win].used)
            return (int64_t)st.wins[st.last_win].hwnd;
        return 0;
    }
    case WIN32_API_SetForegroundWindow: {
        uint64_t old = st.focus_hwnd;
        st.focus_hwnd = a1;
        return old != a1 ? 1 : 0;
    }
    case WIN32_API_GetFocus: {
        if (st.focus_hwnd != 0) return (int64_t)st.focus_hwnd;
        if (st.last_win >= 0 && st.wins[st.last_win].used)
            return (int64_t)st.wins[st.last_win].hwnd;
        return 0;
    }
    case WIN32_API_SetFocus: {
        uint64_t old = st.focus_hwnd;
        st.focus_hwnd = a1;
        return (int64_t)old;
    }

    /* --- v0.1.604: gdi32 shapes, pens, bitmaps, DIB -------------------- */
    case WIN32_API_Rectangle: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int l = (int32_t)a2, tp = (int32_t)a3, r = (int32_t)a4, b = (int32_t)arg_on_stack(f, 5);
        if (r < l) { int tmp = l; l = r; r = tmp; }
        if (b < tp) { int tmp = tp; tp = b; b = tmp; }
        if (r - l > 1 && b - tp > 1)
            gt_fill(&t, l + 1, tp + 1, r, b, t.brush);
        gt_rect(&t, l, tp, r, b, t.pen);
        return 1;
    }
    case WIN32_API_Ellipse: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int l = (int32_t)a2, tp = (int32_t)a3, r = (int32_t)a4, b = (int32_t)arg_on_stack(f, 5);
        if (r < l) { int tmp = l; l = r; r = tmp; }
        if (b < tp) { int tmp = tp; tp = b; b = tmp; }
        gt_ellipse(&t, l, tp, r, b, t.pen, t.brush);
        return 1;
    }
    case WIN32_API_Polygon: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int n = (int)a3;
        if (n < 2 || n > 64) return 0;
        int32_t pts[64][2];
        if (!u_read(a2, pts, (uint64_t)n * 8)) return 0;
        int minx = pts[0][0], maxx = pts[0][0], miny = pts[0][1], maxy = pts[0][1];
        for (int i = 0; i < n; i++) {
            if (pts[i][0] < minx) minx = pts[i][0];
            if (pts[i][0] > maxx) maxx = pts[i][0];
            if (pts[i][1] < miny) miny = pts[i][1];
            if (pts[i][1] > maxy) maxy = pts[i][1];
        }
        for (int y = miny; y <= maxy; y++) {
            for (int x = minx; x <= maxx; x++) {
                int inside = 0;
                for (int i = 0, j = n - 1; i < n; j = i++) {
                    long long yi = pts[i][1], yj = pts[j][1];
                    if ((yi > y) != (yj > y)) {
                        long long lhs = (long long)(x - pts[i][0]) * (yj - yi);
                        long long rhs = (long long)(pts[j][0] - pts[i][0]) * (y - yi);
                        if ((yj - yi) > 0 ? lhs < rhs : lhs > rhs)
                            inside = !inside;
                    }
                }
                if (inside)
                    gt_px(&t, x, y, t.brush);
            }
        }
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            gt_line(&t, pts[i][0], pts[i][1], pts[j][0], pts[j][1], t.pen);
        }
        return 1;
    }
    case WIN32_API_MoveToEx: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int *cx = t.md ? &t.md->cur_x : &t.w->cur_x;
        int *cy = t.md ? &t.md->cur_y : &t.w->cur_y;
        if (a4 != 0) {
            int32_t old[2] = { *cx, *cy };
            if (!u_write(a4, old, 8)) return 0;
        }
        *cx = (int32_t)a2;
        *cy = (int32_t)a3;
        return 1;
    }
    case WIN32_API_LineTo: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int *cx = t.md ? &t.md->cur_x : &t.w->cur_x;
        int *cy = t.md ? &t.md->cur_y : &t.w->cur_y;
        int nx = (int32_t)a2, ny = (int32_t)a3;
        gt_line(&t, *cx, *cy, nx, ny, t.pen);
        *cx = nx;
        *cy = ny;
        return 1;
    }
    case WIN32_API_SetPixel: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0xFFFFFFFFu;
        int x = (int32_t)a2, y = (int32_t)a3;
        uint32_t old = 0xFFFFFFFFu;
        if (x >= 0 && y >= 0 && x < t.wpx && y < t.hpx) {
            old = gt_get(&t, x, y);
            gt_px(&t, x, y, colorref_to_rgb(a4));
        }
        return (int64_t)old;
    }
    case WIN32_API_GetPixel: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0xFFFFFFFFu;
        int x = (int32_t)a2, y = (int32_t)a3;
        if (x < 0 || y < 0 || x >= t.wpx || y >= t.hpx) return 0xFFFFFFFFu;
        uint32_t rgb = gt_get(&t, x, y);
        return (int64_t)(((rgb >> 16) & 0xFF) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16));
    }
    case WIN32_API_CreatePen:
        return (int64_t)(0x02000000ULL | (a3 & 0xFFFFFFULL));
    case WIN32_API_SelectObject: {
        uint32_t col = (uint32_t)(a2 & 0xFFFFFFULL);
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            if ((a2 & 0xFF000000ULL) == 0x03000000ULL) {
                struct win32_dib *d = dib_for(a2);
                if (d == NULL) return 0;
                int old = md->dib;
                md->dib = (int)(d - st.dibs);
                return (int64_t)(old >= 0 ? st.dibs[old].handle : 0);
            }
            if ((a2 & 0xFF000000ULL) == 0x04000000ULL) {
                md->font_h = (int)((a2 >> 8) & 0xFF);
                return 1;
            }
            if ((a2 & 0xFF000000ULL) == 0x01000000ULL) {
                uint32_t old = md->brush;
                md->brush = colorref_to_rgb(col);
                return (int64_t)(0x01000000ULL | old);
            }
            if ((a2 & 0xFF000000ULL) == 0x02000000ULL) {
                uint32_t old = md->pen;
                md->pen = colorref_to_rgb(col);
                return (int64_t)(0x02000000ULL | old);
            }
            return 0;
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        if ((a2 & 0xFF000000ULL) == 0x04000000ULL) {
            w->gdi_font_h = (int)((a2 >> 8) & 0xFF);
            return 1;                  /* police GDI (CreateFontA) */
        }
        if ((a2 & 0xFF000000ULL) == 0x01000000ULL) {
            uint32_t old = w->gdi_brush;
            w->gdi_brush = colorref_to_rgb(col);
            return (int64_t)(0x01000000ULL | old);
        }
        if ((a2 & 0xFF000000ULL) == 0x02000000ULL) {
            uint32_t old = w->gdi_pen;
            w->gdi_pen = colorref_to_rgb(col);
            return (int64_t)(0x02000000ULL | old);
        }
        return 0;
    }
    case WIN32_API_DeleteObject:
        return 1;
    case WIN32_API_CreateCompatibleDC: {
        for (unsigned i = 0; i < WIN32_MAX_MEMDC; i++) {
            if (!st.memdcs[i].used) {
                memset(&st.memdcs[i], 0, sizeof st.memdcs[i]);
                st.memdcs[i].used = 1;
                st.memdcs[i].dib = -1;
                st.memdcs[i].brush = 0xFFFFFFu;
                st.memdcs[i].pen = 0;
                st.memdcs[i].text = 0xFFFFFFu;
                st.memdcs[i].bkmode = 2;
                return (int64_t)(0x90000000ULL | i);
            }
        }
        return 0;
    }
    case WIN32_API_CreateCompatibleBitmap: {
        int bw = (int32_t)a2, bh = (int32_t)a3;
        if (bw <= 0 || bh <= 0 || bw > WIN32_MAX_W || bh > WIN32_MAX_H) {
            st.last_error = 87;
            return 0;
        }
        for (unsigned i = 0; i < WIN32_MAX_DIBS; i++) {
            if (st.dibs[i].used) continue;
            int stride = bw * 4;
            uint64_t bytes = (uint64_t)stride * (uint64_t)bh;
            uint64_t p = heap_alloc_user(bytes, 1);
            if (p == 0) return 0;
            struct win32_dib *d = &st.dibs[i];
            d->used = 1;
            d->bits = p;
            d->w = bw;
            d->h = bh;
            d->bpp = 32;
            d->stride = stride;
            d->topdown = 1;
            d->handle = 0x03000000ULL | i;
            serial_write("win32: CreateCompatibleBitmap ");
            serial_write_dec((uint64_t)bw);
            serial_write("x");
            serial_write_dec((uint64_t)bh);
            serial_write(" 32 bpp handle ");
            serial_write_hex(d->handle);
            serial_write("\n");
            return (int64_t)d->handle;
        }
        return 0;
    }
    case WIN32_API_DeleteDC: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) { md->used = 0; md->dib = -1; return 1; }
        return 0;
    }
    case WIN32_API_BitBlt: {
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        uint64_t src = arg_on_stack(f, 6);
        int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
        struct win32_window *dw = win_for_dc(a1);
        struct win32_memdc *sm = memdc_for(src);
        if (sm != NULL && sm->dib >= 0) {
            struct gdi_t dt;
            if (!gdi_begin_dc(a1, &dt)) return 0;
            struct win32_dib *d = &st.dibs[sm->dib];
            const uint8_t *bits = (const uint8_t *)(uintptr_t)d->bits;
            for (int y = 0; y < hd; y++) {
                for (int x = 0; x < wd; x++) {
                    int sxx = xs + x, syy = ys + y;
                    if (sxx < 0 || syy < 0 || sxx >= d->w || syy >= d->h)
                        continue;
                    int row = d->topdown ? syy : (d->h - 1 - syy);
                    uint32_t rgb = dib_pixel(bits + (size_t)row * (size_t)d->stride,
                                             sxx, d->bpp);
                    gt_px(&dt, xd + x, yd + y, rgb);
                }
            }
            return 1;
        }
        struct win32_window *sw = win_for_dc(src);
        if (dw != NULL && sw != NULL && dw == sw) {
            if (wd <= 0 || hd <= 0 || wd > WIN32_MAX_W || hd > WIN32_MAX_H)
                return 0;
            uint32_t *tmp = (uint32_t *)kmalloc((size_t)wd * (size_t)hd * 4);
            if (tmp == NULL) return 0;
            for (int y = 0; y < hd; y++) {
                int yy = ys + y;
                for (int x = 0; x < wd; x++) {
                    int xx = xs + x;
                    tmp[y * wd + x] = (xx >= 0 && yy >= 0 && xx < sw->w && yy < sw->h)
                                          ? wraster()[yy * sw->w + xx] : 0;
                }
            }
            for (int y = 0; y < hd; y++)
                for (int x = 0; x < wd; x++) {
                    int dx = xd + x, dy = yd + y;
                    if (dx >= 0 && dy >= 0 && dx < dw->w && dy < dw->h)
                        wraster()[dy * dw->w + dx] = tmp[y * wd + x];
                }
            kfree(tmp);
            return 1;
        }
        return 0;
    }
    case WIN32_API_StretchDIBits: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        int xs = (int32_t)arg_on_stack(f, 6), ys = (int32_t)arg_on_stack(f, 7);
        int ws = (int32_t)arg_on_stack(f, 8), hs = (int32_t)arg_on_stack(f, 9);
        uint64_t bits = arg_on_stack(f, 10);
        uint64_t pbmi = arg_on_stack(f, 11);
        uint32_t hdr[10];
        if (!u_read(pbmi, hdr, sizeof hdr)) return 0;
        int bw = (int32_t)hdr[1], bh = (int32_t)hdr[2];
        /* BITMAPINFOHEADER: biSize@0 biWidth@4 biHeight@8 biPlanes@12 biBitCount@14 */
        uint16_t bc = 0;
        if (!u_read(pbmi + 14, &bc, 2)) return 0;
        int topdown = bh < 0;
        if (bh < 0) bh = -bh;
        int stride = ((bw * bc + 31) / 32) * 4;
        if (ws <= 0) ws = bw;
        if (hs <= 0) hs = bh;
        if (bits == 0 || bw <= 0 || bh <= 0) return 0;
        if (!u_ok(bits, (uint64_t)stride * (uint64_t)bh, 0)) return 0;
        const uint8_t *bp = (const uint8_t *)(uintptr_t)bits;
        if (xs < 0) { ws += xs; xs = 0; }
        if (ys < 0) { hs += ys; ys = 0; }
        if (xs + ws > bw) ws = bw - xs;
        if (ys + hs > bh) hs = bh - ys;
        if (ws <= 0 || hs <= 0) return 0;
        dib_draw(w, xd, yd, wd, hd, bp, bw, bh, bc, topdown, xs, ys, ws, hs);
        present_window(w);
        return (int64_t)hs;
    }
    case WIN32_API_SetDIBitsToDevice: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int xd = (int32_t)a2, yd = (int32_t)a3, wd = (int32_t)a4;
        int hd = (int32_t)arg_on_stack(f, 5);
        int xs = (int32_t)arg_on_stack(f, 6), ys = (int32_t)arg_on_stack(f, 7);
        (void)arg_on_stack(f, 8);
        int lines = (int32_t)arg_on_stack(f, 9);
        uint64_t bits = arg_on_stack(f, 10);
        uint64_t pbmi = arg_on_stack(f, 11);
        uint32_t bih[3];
        if (!u_read(pbmi, bih, 12)) return 0;
        int bw = (int32_t)bih[1], bh = (int32_t)bih[2];
        uint16_t bc = 0;
        if (!u_read(pbmi + 14, &bc, 2)) return 0;
        int topdown = bh < 0;
        if (bh < 0) bh = -bh;
        int stride = ((bw * bc + 31) / 32) * 4;
        if (bits == 0 || bw <= 0 || bh <= 0) return 0;
        if (!u_ok(bits, (uint64_t)stride * (uint64_t)bh, 0)) return 0;
        const uint8_t *bp = (const uint8_t *)(uintptr_t)bits;
        (void)lines;
        dib_draw(w, xd, yd, wd, hd, bp, bw, bh, bc, topdown, xs, ys, wd, hd);
        present_window(w);
        return (int64_t)hd;
    }
    case WIN32_API_CreateDIBSection: {
        uint32_t bih[4];
        if (!u_read(a2, bih, 16)) return 0;
        uint16_t bc = 0;
        if (!u_read(a2 + 14, &bc, 2)) return 0;
        int bw = (int32_t)bih[1], bh = (int32_t)bih[2];
        int topdown = bh < 0;
        if (bh < 0) bh = -bh;
        for (unsigned i = 0; i < WIN32_MAX_DIBS; i++) {
            if (st.dibs[i].used) continue;
            if (bw <= 0 || bh <= 0 || (bc != 24 && bc != 32)) { st.last_error = 87; return 0; }
            int stride = ((bw * bc + 31) / 32) * 4;
            uint64_t bytes = (uint64_t)stride * (uint64_t)bh;
            uint64_t p = heap_alloc_user(bytes, 1);
            if (p == 0) return 0;
            struct win32_dib *d = &st.dibs[i];
            d->used = 1;
            d->bits = p;
            d->w = bw;
            d->h = bh;
            d->bpp = bc;
            d->stride = stride;
            d->topdown = topdown;
            d->handle = 0x03000000ULL | i;
            if (a4 != 0 && !u_write(a4, &p, 8)) { d->used = 0; return 0; }
            serial_write("win32: CreateDIBSection ");
            serial_write_dec((uint64_t)bw);
            serial_write("x");
            serial_write_dec((uint64_t)bh);
            serial_write(" ");
            serial_write_dec(bc);
            serial_write(" bpp\n");
            return (int64_t)d->handle;
        }
        return 0;
    }
    case WIN32_API_GetStockObject: {
        static const uint32_t cols[9] = { 0xFFFFFF, 0xC0C0C0, 0x808080, 0x404040,
                                          0x000000, 0x000000, 0xFFFFFF, 0x000000,
                                          0x000000 };
        if ((int)a1 == 5) return 0;
        if ((int)a1 == 13) return 0x02000000ULL;
        if ((unsigned)a1 < 9)
            return (a1 < 6 ? (int64_t)(0x01000000ULL | cols[a1])
                           : (int64_t)(0x02000000ULL | cols[a1]));
        return 0;
    }
    case WIN32_API_FrameRect: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int32_t r[4];
        if (!u_read(a2, r, 16)) return 0;
        raster_rect(w, r[0], r[1], r[2] - 1, r[3] - 1, (uint32_t)(a3 & 0xFFFFFF));
        return 1;
    }
    case WIN32_API_InvertRect: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int32_t r[4];
        if (!u_read(a2, r, 16)) return 0;
        int x0 = r[0] < 0 ? 0 : r[0], y0 = r[1] < 0 ? 0 : r[1];
        int x1 = r[2] > w->w ? w->w : r[2], y1 = r[3] > w->h ? w->h : r[3];
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                wraster()[y * w->w + x] ^= 0xFFFFFFu;
        return 1;
    }
    case WIN32_API_SetBkColor: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            uint32_t old = md->bk;
            md->bk = colorref_to_rgb(a2);
            return (int64_t)(((old >> 16) & 0xFF) | (old & 0xFF00) | ((old & 0xFF) << 16));
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0xFFFFFFFFu;
        uint32_t old = w->gdi_bk;
        w->gdi_bk = colorref_to_rgb(a2);
        return (int64_t)(((old >> 16) & 0xFF) | (old & 0xFF00) | ((old & 0xFF) << 16));
    }
    case WIN32_API_SetTextColor: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            uint32_t old = md->text;
            md->text = colorref_to_rgb(a2);
            return (int64_t)(((old >> 16) & 0xFF) | (old & 0xFF00) | ((old & 0xFF) << 16));
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0xFFFFFFFFu;
        uint32_t old = w->gdi_text;
        w->gdi_text = colorref_to_rgb(a2);
        return (int64_t)(((old >> 16) & 0xFF) | (old & 0xFF00) | ((old & 0xFF) << 16));
    }
    case WIN32_API_SetBkMode: {
        struct win32_memdc *md = memdc_for(a1);
        if (md != NULL) {
            int old = md->bkmode;
            md->bkmode = (int)a2;
            return old;
        }
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int old = w->gdi_bkmode;
        w->gdi_bkmode = (int)a2;
        return old;
    }
    case WIN32_API_DrawTextA: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t)) return 0;
        int len = (int)a3;
        int32_t rc[4];
        if (!u_read(a4, rc, 16)) return 0;
        uint32_t flags = (uint32_t)arg_on_stack(f, 5);
        char text[256];
        if (len < 0) { if (u_cstr(a2, text, sizeof text) < 0) return 0; len = (int)(unsigned)0; }
        else {
            if (len > (int)sizeof text - 1) len = (int)sizeof text - 1;
            if (len > 0 && !u_read(a2, text, (uint64_t)len)) return 0;
            text[len] = '\0';
        }
        int sc = t.font_h >= 16 ? 2 : 1;
        int cw = 8 * sc, lh = 8 * sc;
        int tw = 0;
        for (const char *p = text; *p; p++) tw += cw;
        int x = rc[0], y = rc[1];
        if (flags & 1) x = (rc[0] + rc[2] - tw) / 2;       /* DT_CENTER */
        if (flags & 2) x = rc[2] - tw;                     /* DT_RIGHT  */
        if (flags & 4) y = (rc[1] + rc[3] - lh) / 2;       /* DT_VCENTER */
        if (flags & 0x20) {                                /* DT_SINGLELINE */
            gt_text(&t, x, y, text, t.text ? t.text : 0xFFFFFFu);
        } else {
            gt_text(&t, x, y, text, t.text ? t.text : 0xFFFFFFu);
        }
        return 8;
    }
    case WIN32_API_FloodFill: {
        struct gdi_t t;
        if (!gdi_begin_dc(a1, &t) || t.wpx <= 0 || t.hpx <= 0)
            return 0;
        int sx = (int32_t)a2, sy = (int32_t)a3;
        if (sx < 0 || sy < 0 || sx >= t.wpx || sy >= t.hpx)
            return 0;
        uint32_t rgb = colorref_to_rgb(a4);
        uint32_t target = gt_get(&t, sx, sy);
        if (target == rgb)
            return 1;
        int32_t *segs = (int32_t *)kmalloc(8192 * 12);
        if (segs == NULL)
            return 0;
        int top = 0;
        segs[0] = 0; segs[1] = t.wpx - 1; segs[2] = sy;
        top = 1;
        int filled = 0;
        while (top > 0 && filled < 200000) {
            top--;
            int y = segs[top * 3 + 2];
            int x1 = segs[top * 3], x2 = segs[top * 3 + 1];
            if (x1 < 0) x1 = 0;
            if (x2 >= t.wpx) x2 = t.wpx - 1;
            while (x1 <= x2 && gt_get(&t, x1, y) != target) x1++;
            while (x2 >= x1 && gt_get(&t, x2, y) != target) x2--;
            if (x1 > x2)
                continue;
            for (int x = x1; x <= x2; x++) {
                gt_px(&t, x, y, rgb);
                filled++;
            }
            for (int dy = -1; dy <= 1; dy += 2) {
                int ny = y + dy;
                if (ny < 0 || ny >= t.hpx || top >= 8192)
                    continue;
                int x = x1;
                while (x <= x2) {
                    while (x <= x2 && gt_get(&t, x, ny) != target) x++;
                    if (x > x2) break;
                    int a = x;
                    while (x <= x2 && gt_get(&t, x, ny) == target) x++;
                    segs[top * 3] = a; segs[top * 3 + 1] = x - 1; segs[top * 3 + 2] = ny;
                    top++;
                    if (top >= 8192) break;
                }
            }
        }
        kfree(segs);
        serial_write("win32: FloodFill ");
        serial_write_dec((uint64_t)filled);
        serial_write(" pixels\n");
        return 1;
    }
    case WIN32_API_GetDeviceCaps: {
        struct win32_window *w = win_for_dc(a1);
        int idx = (int)a2;
        if (idx == 8) return w ? w->w : 0;      /* HORZRES   */
        if (idx == 10) return w ? w->h : 0;     /* VERTRES   */
        if (idx == 12) return 32;               /* BITSPIXEL */
        if (idx == 14) return 1;                /* PLANES    */
        return 0;
    }

    /* --- v0.1.604: winmm time, joystick, sound ------------------------- */
    case WIN32_API_timeGetTime:
        return (int64_t)(uint32_t)timer_ms();  /* v0.1.709: PIT-latched ms */
    case WIN32_API_timeBeginPeriod:
    case WIN32_API_timeEndPeriod:
        return 0;
    case WIN32_API_joyGetNumDevs:
        return 0;
    case WIN32_API_joyGetPos:
    case WIN32_API_joyGetPosEx:
        if (a2 != 0 && a1 == 0) {
            uint32_t off = 0;   /* JOYERR_UNPLUGGED */
            if (id == WIN32_API_joyGetPos) u_write(a2, &off, 4);
        }
        return 167;             /* JOYERR_UNPLUGGED: no HID driver in WindClone */
    case WIN32_API_PlaySoundA: {
        /* v0.1.733: SND_MEMORY in-memory WAV -> SB16 queue (async). */
        unsigned flags = (unsigned)a3;
        if (a1 == 0)
            return 1;
        if (flags & 0x0004u) {
            int r = win32_playsound_mem(a1);
            return r >= 0 ? 1 : 0;
        }
        serial_write("win32: PlaySoundA ignored\n");
        return 1;
    }

    /* --- v0.1.605: APIs pour outils réels (fzf) ----------------------- */
    case WIN32_API_VirtualQuery: {
        uint64_t addr = a1;
        uint64_t base = addr & ~0xFFFULL;
        uint64_t allocbase = 0, region = 0;
        uint32_t protect = 1, state = 0x10000u, type = 0;
        if (addr >= PE_LOAD_BASE && addr < PE_LOAD_BASE + 0x01000000ULL) {
            allocbase = PE_LOAD_BASE;
            region = PE_LOAD_BASE + 0x01000000ULL - base;
            protect = 0x40; state = 0x1000u; type = 0x1000000u;
        } else if (addr >= PE_HEAP_BASE && addr < PE_HEAP_BASE + PE_HEAP_SIZE) {
            allocbase = PE_HEAP_BASE;
            region = PE_HEAP_BASE + PE_HEAP_SIZE - base;
            protect = 4; state = 0x1000u; type = 0x20000u;
        } else if (addr >= VALLOC_BASE && addr < VALLOC_END) {
            valloc_query(addr, VALLOC_END, &allocbase, &region,
                         &protect, &state, &type);
        } else if (addr >= VALLOC_BIG_BASE && addr < VALLOC_BIG_END) {
            valloc_query(addr, VALLOC_BIG_END, &allocbase, &region,
                         &protect, &state, &type);
        } else if (addr >= 0x100000000ULL && addr < WIN32_ADDR_LIMIT) {
            valloc_query(addr, WIN32_ADDR_LIMIT, &allocbase, &region,
                         &protect, &state, &type);
        } else if (addr >= USER_STACK_BOTTOM && addr < USER_STACK_TOP) {
            allocbase = USER_STACK_BOTTOM;
            region = USER_STACK_TOP - base;
            protect = 4; state = 0x1000u; type = 0x20000u;
        } else if (addr >= PE_WTHREAD_STACK_START &&
                   addr < PE_WTHREAD_STACK_START +
                              (uint64_t)PE_MAX_WTHREADS * PE_WTHREAD_STACK_STRIDE) {
            uint64_t off = addr - PE_WTHREAD_STACK_START;
            uint64_t slotbase = PE_WTHREAD_STACK_START +
                                (off / PE_WTHREAD_STACK_STRIDE) * PE_WTHREAD_STACK_STRIDE;
            allocbase = slotbase;
            region = PE_WTHREAD_STACK_STRIDE;
            protect = 4; state = 0x1000u; type = 0x20000u;
        } else if (addr >= USER_BASE && addr < USER_ADDR_LIMIT) {
            allocbase = 0;
            region = USER_ADDR_LIMIT - base;
            protect = 1; state = 0x10000u; type = 0;
        } else {
            allocbase = 0; region = 0x100000; protect = 1;
            state = 0x10000u; type = 0;
        }
        if (a2 == 0 || a3 < 48) return 0;
        uint8_t mbi[48];
        memset(mbi, 0, sizeof mbi);
        memcpy(mbi + 0, &base, 8);
        memcpy(mbi + 8, &allocbase, 8);
        memcpy(mbi + 16, &protect, 4);
        memcpy(mbi + 24, &region, 8);
        memcpy(mbi + 32, &state, 4);
        memcpy(mbi + 36, &protect, 4);
        memcpy(mbi + 40, &type, 4);
        if (!u_write(a2, mbi, sizeof mbi)) return 0;
        return 48;
    }
    case WIN32_API_LoadLibraryW:
    case WIN32_API_LoadLibraryExW: {
        char raw[128], norm[128], apps[160];
        if (u_wcstr(a1, raw, sizeof raw) < 0 || raw[0] == '\0') {
            st.last_error = 87;
            return 0;
        }
        if (win32_system_dll(raw)) {
            serial_write("win32: LoadLibraryW system '");
            serial_write(raw);
            serial_write("' -> ");
            serial_write_hex(st.dll_base);
            serial_write("\n");
            return (int64_t)st.dll_base;
        }
        if (win32_normalize_path(raw, norm, sizeof norm) != 0) {
            st.last_error = 123;
            return 0;
        }
        const char *path = norm;
        int bare = 1;
        for (unsigned i = 0; raw[i]; i++)
            if (raw[i] == '/' || raw[i] == '\\' || raw[i] == ':')
                bare = 0;
        if (bare) {
            char exedir[200];
            exedir[0] = '\0';
            const char *ep = pe_exe_path();
            if (ep != NULL && ep[0] != '\0') {
                const char *sl = NULL;
                for (const char *q = ep; *q; q++)
                    if (*q == '/' || *q == '\\')
                        sl = q;
                if (sl != NULL) {
                    unsigned n = 0;
                    for (const char *q = ep; q <= sl && n + 1 < sizeof exedir; q++)
                        exedir[n++] = *q == '\\' ? '/' : *q;
                    exedir[n] = '\0';
                }
            }
            if (exedir[0] != '\0' &&
                dll_bare_candidate(exedir, raw, apps, sizeof apps) &&
                vfs_file_exists(apps))
                path = apps;
            for (int di = 0; di < st.dll_dir_n && path == norm; di++) {
                if (dll_bare_candidate(st.dll_dirs[di], raw, apps, sizeof apps) &&
                    vfs_file_exists(apps))
                    path = apps;
            }
            if (path == norm &&
                dll_bare_candidate("/apps/", raw, apps, sizeof apps) &&
                vfs_file_exists(apps))
                path = apps;
        }
        uint64_t base = 0, entry = 0;
        uint32_t exports = 0;
        base = pe_load_dll(path, &entry, &exports);
        if (base == 0 && path != norm && vfs_file_exists(norm))
            base = pe_load_dll(norm, &entry, &exports);
        if (base == 0) {
            serial_write("win32: LoadLibraryW failed '");
            serial_write(raw);
            serial_write("'\n");
            st.last_error = 126;
            return 0;
        }
        serial_write("win32: LoadLibraryW '");
        serial_write(raw);
        serial_write("' -> ");
        serial_write_hex(base);
        serial_write("\n");
        if (entry != 0) {
            st.cb_module = base;
            st.cb_ret = base;
            if (!prepare_upcall(f, entry, base, DLL_PROCESS_ATTACH, 0, 0,
                                CB_DLL_ATTACH)) {
                pe_forget_dll(base);
                return 0;
            }
            *upcalled = 1;
            return 0;
        }
        return (int64_t)base;
    }
    case WIN32_API_CreateWaitableTimerExW: {
        uint64_t h = ws_create(WS_EVENT, 1, 0, 0, 0, NULL);
        return (int64_t)h;
    }
    case WIN32_API_SetWaitableTimer: {
        struct wsync *s = ws_find(a1);
        if (s == NULL) return 0;
        s->set = 1;
        ws_wake(a1);
        return 1;
    }
    case WIN32_API_CreateIoCompletionPort: {
        /* If an existing port is given, associate the file with it. */
        if (a2 != 0) {
            st.iocp_used = 1;
            serial_write("win32: CreateIoCompletionPort associate file ");
            serial_write_hex(a1);
            serial_write(" key ");
            serial_write_dec(a3);
            serial_write("\n");
            return (int64_t)a2;
        }
        if (a1 != (uint64_t)-1 && a1 != 0) {
            serial_write("win32: CreateIoCompletionPort existing port\n");
            return (int64_t)WIN32_IOCP_HANDLE;
        }
        st.iocp_used = 1;
        st.iocp_n = 0;
        serial_write("win32: CreateIoCompletionPort -> ");
        serial_write_hex(WIN32_IOCP_HANDLE);
        serial_write("\n");
        return (int64_t)WIN32_IOCP_HANDLE;
    }
    case WIN32_API_PostQueuedCompletionStatus: {
        if (!st.iocp_used || a1 != WIN32_IOCP_HANDLE) {
            st.last_error = 6;
            return 0;
        }
        if (st.iocp_n >= 16) {
            st.last_error = 8;
            return 0;
        }
        struct win32_iocp_entry *e = &st.iocp_q[st.iocp_n++];
        e->bytes = (uint32_t)a2;
        e->key = a3;
        e->ov = a4;
        serial_write("win32: PostQueuedCompletionStatus port ");
        serial_write_hex(a1);
        serial_write(" bytes ");
        serial_write_dec(a2);
        serial_write(" key ");
        serial_write_dec(a3);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_GetQueuedCompletionStatusEx: {
        /* BOOL GetQueuedCompletionStatusEx(hPort, lpEntries, ulCount,
         *     pulNumEntries, dwMilliseconds, fAlertable) */
        uint64_t entries = a2;
        uint64_t maxn = a3;
        uint64_t nump = a4;
        uint64_t ms = arg_on_stack(f, 5);
        if (!st.iocp_used || a1 != WIN32_IOCP_HANDLE || entries == 0) {
            st.last_error = 6;
            return 0;
        }
        if (nump != 0) { uint32_t z = 0; u_write(nump, &z, 4); }
        uint64_t deadline = 0;
        if (ms != WAIT_INFINITE && ms != 0)
            deadline = timer_ticks() + (ms + 9) / 10;
        while (st.iocp_n == 0 && ms != 0) {
            if (deadline != 0 && timer_ticks() >= deadline)
                break;
            win32_pause_irq();
        }
        if (st.iocp_n == 0) {
            st.last_error = 258;        /* WAIT_TIMEOUT */
            return 0;
        }
        uint32_t n = 0;
        while (n < maxn && st.iocp_n > 0) {
            struct win32_iocp_entry *e = &st.iocp_q[0];
            uint8_t b[32];
            memset(b, 0, sizeof b);
            uint64_t internal = 0;
            memcpy(b + 0, &e->key, 8);
            memcpy(b + 8, &e->ov, 8);
            memcpy(b + 16, &internal, 8);
            memcpy(b + 24, &e->bytes, 4);
            if (!u_write(entries + (uint64_t)n * 32, b, sizeof b)) {
                st.last_error = 87;
                return 0;
            }
            n++;
            for (int i = 0; i + 1 < st.iocp_n; i++)
                st.iocp_q[i] = st.iocp_q[i + 1];
            st.iocp_n--;
        }
        if (nump != 0) u_write(nump, &n, 4);
        serial_write("win32: GetQueuedCompletionStatusEx port ");
        serial_write_hex(a1);
        serial_write(" entries ");
        serial_write_dec(n);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_AddVectoredExceptionHandler: {
        if (a2 == 0 || st.nveh >= 4)
            return 0;
        unsigned pos = st.nveh;
        if (a1 != 0)
            pos = 0;
        for (unsigned i = st.nveh; i > pos; i--)
            st.veh[i] = st.veh[i - 1];
        st.veh[pos].id = st.veh_next_id++;
        st.veh[pos].fn = a2;
        st.nveh++;
        serial_write("win32: AddVectoredExceptionHandler first=");
        serial_write_dec(a1 != 0 ? 1 : 0);
        serial_write(" handler=");
        serial_write_hex(a2);
        serial_write("\n");
        return (int64_t)st.veh[pos].id;
    }
    case WIN32_API_SystemFunction036: {
        /* RtlGenRandom: fill the user buffer with pseudo-random bytes.
         * Seed unfolds xorshift64* from the timer and the TSC; this is not a
         * cryptographic generator, but it gives Go a non-zero seed. */
        uint64_t len = a2;
        if (len == 0) return 1;
        uint64_t x = (timer_ticks() << 13) ^ (uint64_t)(uintptr_t)&st;
        if (x == 0) x = 0x9E3779B97F4A7C15ULL;
        uint8_t buf[256];
        while (len > 0) {
            uint64_t chunk = len > sizeof buf ? sizeof buf : len;
            for (uint64_t i = 0; i < chunk; i++) {
                x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
                buf[i] = (uint8_t)((x * 0x2545F4914F6CDD1DULL) >> 56);
            }
            if (!u_write(a1, buf, chunk)) return 0;
            a1 += chunk; len -= chunk;
        }
        return 1;
    }

    /* --- v0.1.605: ws2_32 (sockets) ------------------------------------ */
    case WIN32_API_WSAGetOverlappedResult:
        st.last_error = 10045;          /* WSAEOPNOTSUPP: pas de pile réseau */
        return 0;
    case WIN32_API_WSAStartup: {
        if (a2 != 0) {
            uint8_t wsa[32];
            memset(wsa, 0, sizeof wsa);
            uint16_t ver = (uint16_t)a1;
            memcpy(wsa, &ver, 2);
            uint32_t maxsock = 0, maxudp = 0;
            memcpy(wsa + 16, &maxsock, 4);
            memcpy(wsa + 20, &maxudp, 4);
            u_write(a2, wsa, sizeof wsa);
        }
        return 0;
    }
    case WIN32_API_WSACleanup:
        return 0;
    case WIN32_API_WSAGetLastError:
        return (int64_t)st.last_error;
    case WIN32_API_WSASocketW:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSASend:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSARecv:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSARecvFrom:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSASendTo:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAIoctl:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAEventSelect:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAEnumNetworkEvents:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAWaitForMultipleEvents:
        return 0x102;                   /* WAIT_TIMEOUT */
    case WIN32_API_WSACreateEvent:
        return (int64_t)ws_create(WS_EVENT, 1, 0, 0, 0, NULL);
    case WIN32_API_WSACloseEvent: {
        ws_untrack(a1);
        ws_release(a1);
        return 1;
    }
    case WIN32_API_WSAResetEvent: {
        struct wsync *ws = ws_find(a1);
        if (ws != NULL) ws->set = 0;
        return 1;
    }
    case WIN32_API_WSASetEvent: {
        struct wsync *ws = ws_find(a1);
        if (ws != NULL) { ws->set = 1; ws_wake(a1); }
        return 1;
    }
    case WIN32_API_closesocket:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAConnect:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAAccept:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAPoll:
        st.last_error = 10045;
        return -1;
    case WIN32_API_getsockopt:
        st.last_error = 10045;
        return -1;
    case WIN32_API_setsockopt:
        st.last_error = 10045;
        return -1;
    case WIN32_API_ioctlsocket:
        st.last_error = 10045;
        return -1;
    case WIN32_API_bind:
        st.last_error = 10045;
        return -1;
    case WIN32_API_listen:
        st.last_error = 10045;
        return -1;
    case WIN32_API_accept:
        st.last_error = 10045;
        return -1;
    case WIN32_API_connect:
        st.last_error = 10045;
        return -1;
    case WIN32_API_getpeername:
        st.last_error = 10045;
        return -1;
    case WIN32_API_getsockname:
        st.last_error = 10045;
        return -1;
    case WIN32_API_select:
        st.last_error = 10045;
        return -1;
    case WIN32_API_htons:
        return (int64_t)(uint16_t)(((a1 & 0xff) << 8) | ((a1 >> 8) & 0xff));
    case WIN32_API_ntohs:
        return (int64_t)(uint16_t)(((a1 & 0xff) << 8) | ((a1 >> 8) & 0xff));
    case WIN32_API_htonl:
        return (int64_t)(uint32_t)(((a1 & 0xff) << 24) | ((a1 & 0xff00) << 8) |
                                   ((a1 >> 8) & 0xff00) | ((a1 >> 24) & 0xff));
    case WIN32_API_ntohl:
        return (int64_t)(uint32_t)(((a1 & 0xff) << 24) | ((a1 & 0xff00) << 8) |
                                   ((a1 >> 8) & 0xff00) | ((a1 >> 24) & 0xff));
    case WIN32_API_GetAddrInfoW:
        return 11001;                   /* WSAHOST_NOT_FOUND / EAI */
    case WIN32_API_FreeAddrInfoW:
        return 0;
    case WIN32_API_GetAddrInfoExW:
        return 11001;                   /* WSAHOST_NOT_FOUND / EAI */
    case WIN32_API_getaddrinfo:
        return 11001;                   /* WSAHOST_NOT_FOUND / EAI */
    case WIN32_API_freeaddrinfo:
        return 0;
    case WIN32_API_inet_addr:
        return 0xFFFFFFFFu;             /* INADDR_NONE */
    case WIN32_API_inet_ntoa:
        return 0;
    case WIN32_API_gethostname: {
        if (a1 != 0 && a2 >= 10) u_write(a1, "windclone", 10);
        return 0;
    }
    case WIN32_API_WSAStringToAddressW:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAAddressToStringW:
        st.last_error = 10045;
        return -1;
    case WIN32_API_WSAEnumProtocolsW:
        st.last_error = 10045;
        return -1;
    /* --- v0.1.605: optionnelles kernel32/ntdll demandées par Go ------- */
    case WIN32_API_AddDllDirectory: {
        char raw[128], path[128];
        /* AddDllDirectory takes a PCWSTR (wide string). */
        if (u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 87;
            return 0;
        }
        unsigned n = 0;
        while (path[n] && n + 2 < sizeof path) n++;
        if (n == 0 || path[n - 1] != '/')
            path[n++] = '/';
        path[n] = '\0';
        if (st.dll_dir_n >= 4) { st.last_error = 8; return 0; }
        int idx = st.dll_dir_n++;
        copy_str(st.dll_dirs[idx], sizeof st.dll_dirs[idx], path);
        serial_write("win32: AddDllDirectory '");
        serial_write(path);
        serial_write("'\n");
        return (int64_t)(0x7D00ULL + (uint64_t)idx + 1);
    }
    case WIN32_API_AddVectoredContinueHandler: {
        if (a2 == 0 || st.nvch >= 4)
            return 0;
        unsigned pos = st.nvch;
        if (a1 != 0)
            pos = 0;
        for (unsigned i = st.nvch; i > pos; i--)
            st.vch[i] = st.vch[i - 1];
        st.vch[pos].id = st.veh_next_id++;
        st.vch[pos].fn = a2;
        st.nvch++;
        serial_write("win32: AddVectoredContinueHandler first=");
        serial_write_dec(a1 != 0 ? 1 : 0);
        serial_write(" handler=");
        serial_write_hex(a2);
        serial_write("\n");
        return (int64_t)st.vch[pos].id;
    }
    case WIN32_API_NtWaitForSingleObject:
        return 0;                       /* STATUS_SUCCESS */
    case WIN32_API_RtlGetCurrentPeb:
        return (int64_t)PE_PEB_BASE;
    case WIN32_API_RtlGetNtVersionNumbers: {
        if (a1 != 0) { uint32_t v = 10; u_write(a1, &v, 4); }
        if (a2 != 0) { uint32_t v = 0; u_write(a2, &v, 4); }
        if (a3 != 0) { uint32_t v = 19045 | 0xF0000000u; u_write(a3, &v, 4); }
        return 0;
    }

    case WIN32_API_GetSystemDirectoryW: {
        const char *sdir = "C:\\Windows\\System32";
        uint16_t w[64];
        unsigned n = 0;
        while (sdir[n] && n < 63) { w[n] = (uint16_t)(unsigned char)sdir[n]; n++; }
        w[n] = 0;
        if (a1 == 0 || a2 < n + 1) return 0;
        if (!u_write(a1, w, (uint64_t)(n + 1) * 2)) return 0;
        return (int64_t)n;
    }

    case WIN32_API_GetCommandLineW: {
        if (st.cmdline_w == 0) {
            char raw[1024];
            if (u_cstr(st.cmdline, raw, sizeof raw) < 0) return 0;
            unsigned n = 0;
            while (raw[n] && n < 511) n++;
            uint64_t p = heap_alloc_user((uint64_t)(n + 1) * 2, 1);
            if (p == 0) return 0;
            for (unsigned i = 0; i < n; i++) {
                uint16_t ch = (uint16_t)(unsigned char)raw[i];
                u_write(p + (uint64_t)i * 2, &ch, 2);
            }
            st.cmdline_w = p;
        }
        return (int64_t)st.cmdline_w;
    }
    case WIN32_API_SetFileCompletionNotificationModes: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        fh->notify_flags = (uint32_t)a2;
        serial_write("win32: SetFileCompletionNotificationModes flags ");
        serial_write_dec((uint64_t)fh->notify_flags);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_WerSetFlags:
        return 0;
    case WIN32_API_WerGetFlags:
        if (a2 != 0) { uint32_t z = 0; u_write(a2, &z, 4); }
        return 0;
    case WIN32_API_RtlVirtualUnwind:
        return 0;
    case WIN32_API_RtlLookupFunctionEntry:
        if (a2 != 0) { uint64_t z = 0; u_write(a2, &z, 8); }
        return 0;
    case WIN32_API_RaiseFailFastException:
        return 0;
    case WIN32_API_GetErrorMode:
        return 0;
    case WIN32_API_ProcessPrng: {
        if (a1 == 0 || a2 == 0 || a2 > 65536) return 0;
        uint8_t buf[65536];
        uint64_t x = (uint64_t)timer_ticks() * 0x9E3779B97F4A7C15ULL ^ 0xA24BAED4963EE407ULL;
        for (uint64_t i = 0; i < a2; i++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;
            buf[i] = (uint8_t)(x >> 24);
        }
        return u_write(a1, buf, a2) ? 1 : 0;
    }
    case WIN32_API_RtlGetVersion: {
        if (a1 == 0) return (int64_t)0xC000000Du;
        uint32_t sz = 0, maj = 10, min = 0, build = 19045, plat = 2;
        if (!u_read(a1, &sz, 4)) return (int64_t)0xC000000Du;
        if (sz < 20) return (int64_t)0xC000000Du;
        u_write(a1 + 4, &maj, 4); u_write(a1 + 8, &min, 4);
        u_write(a1 + 12, &build, 4); u_write(a1 + 16, &plat, 4);
        return 0;
    }
    case WIN32_API_BCryptGenRandom: {
        if (a2 == 0 || a3 == 0) return (int64_t)0xC000000Du; /* INVALID_PARAMETER */
        if (a3 > 65536) return (int64_t)0xC000000Du;
        uint8_t buf[65536];
        uint64_t x = (uint64_t)timer_ticks() * 0x9E3779B97F4A7C15ULL ^ 0xD1B54A32D192ED03ULL;
        for (uint64_t i = 0; i < a3; i++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;
            buf[i] = (uint8_t)(x >> 24);
        }
        if (!u_write(a2, buf, a3)) return (int64_t)0xC000000Du;
        return 0;
    }

    case WIN32_API_GetEnvironmentVariableW: {
        char name[128];
        if (u_wcstr(a1, name, sizeof name) < 0) { st.last_error = 87; return 0; }
        static const char *keys[] = { "PATH", "TEMP", "TMP", "SystemRoot", "windir",
                                      "ComSpec", "PATHEXT", "OS", "HOME",
                                      "USERPROFILE" };
        static const char *vals[] = { "C:\\Windows\\System32;C:\\Windows",
                                      "C:\\tmp", "C:\\tmp", "C:\\Windows",
                                      "C:\\Windows",
                                      "C:\\Windows\\System32\\cmd.exe",
                                      ".COM;.EXE;.BAT;.CMD", "Windows_NT",
                                      "C:\\Users\\user", "C:\\Users\\user" };
        char envbuf[256];
        const char *val = NULL;
        if (shell_env_get(name, envbuf, (int)sizeof envbuf) >= 0)
            val = envbuf;
        for (unsigned k = 0; val == NULL && k < sizeof keys / sizeof keys[0]; k++) {
            const char *x = name, *y = keys[k];
            while (*x && *y) {
                char cx = *x, cy = *y;
                if (cx >= 'A' && cx <= 'Z') cx = (char)(cx + 32);
                if (cy >= 'A' && cy <= 'Z') cy = (char)(cy + 32);
                if (cx != cy) break;
                x++; y++;
            }
            if (*x == 0 && *y == 0) { val = vals[k]; break; }
        }
        if (val == NULL) { st.last_error = 203; return 0; }
        unsigned n = 0;
        while (val[n]) n++;
        if (a2 == 0 || a1 == 0) return (int64_t)(n + 1);
        if (a2 < n + 1) { st.last_error = 122; return (int64_t)(n + 1); }
        uint16_t w[256];
        if (n + 1 > 256) n = 255;
        for (unsigned i = 0; i < n; i++) w[i] = (uint16_t)(unsigned char)val[i];
        w[n] = 0;
        if (!u_write(a1, w, (uint64_t)(n + 1) * 2)) return 0;
        return (int64_t)n;
    }
    case WIN32_API_GetFileInformationByHandleEx: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        struct wc_stat ws;
        memset(&ws, 0, sizeof ws);
        if (vfs_stat(fh->path, &ws) != 0)
            vfs_fstat(fh->fd, &ws);
        uint64_t out = a3, cap = a4;
        uint64_t at = ws.atime, mt = ws.mtime, ct = ws.ctime;
        uint64_t ft_at = (at + 11644473600ULL) * 10000000ULL;
        uint64_t ft_mt = (mt + 11644473600ULL) * 10000000ULL;
        uint64_t ft_ct = (ct + 11644473600ULL) * 10000000ULL;
        int cls = (int)a2;
        if (cls == 0) {                 /* FileBasicInfo (40 bytes) */
            if (out == 0 || cap < 40) { st.last_error = 24; return 0; }
            uint8_t b[40];
            memset(b, 0, sizeof b);
            memcpy(b + 0, &ft_ct, 8);
            memcpy(b + 8, &ft_at, 8);
            memcpy(b + 16, &ft_mt, 8);
            memcpy(b + 24, &ft_mt, 8);
            uint32_t fa = (ws.type == WC_ENTRY_DIR) ? 0x10u : 0x80u;
            memcpy(b + 32, &fa, 4);
            if (!u_write(out, b, sizeof b)) { st.last_error = 87; return 0; }
            serial_write("win32: GetFileInformationByHandleEx basic size ");
            serial_write_dec(ws.size);
            serial_write("\n");
            return 1;
        }
        if (cls == 1) {                 /* FileStandardInfo (24 bytes) */
            if (out == 0 || cap < 24) { st.last_error = 24; return 0; }
            uint8_t b[24];
            memset(b, 0, sizeof b);
            uint64_t alloc = (ws.size + 4095ULL) & ~4095ULL;
            uint64_t eof = ws.size;
            uint32_t links = 1;
            memcpy(b + 0, &alloc, 8);
            memcpy(b + 8, &eof, 8);
            memcpy(b + 16, &links, 4);
            if (ws.type == WC_ENTRY_DIR) b[21] = 1;
            if (!u_write(out, b, sizeof b)) { st.last_error = 87; return 0; }
            return 1;
        }
        if (cls == 2) {                 /* FileNameInfo: ULONG length + UTF-16 */
            char name[128];
            copy_str(name, sizeof name, fh->path);
            unsigned n = 0;
            while (name[n]) n++;
            uint64_t need = 4 + (uint64_t)n * 2;
            if (out == 0 || cap < need) { st.last_error = 24; return 0; }
            uint32_t len = (uint32_t)(n * 2);
            if (!u_write(out, &len, 4)) { st.last_error = 87; return 0; }
            for (unsigned i = 0; i < n; i++) {
                uint16_t w = (uint16_t)(uint8_t)name[i];
                u_write(out + 4 + (uint64_t)i * 2, &w, 2);
            }
            return 1;
        }
        st.last_error = 87;             /* unsupported class */
        return 0;
    }

    case WIN32_API_GetConsoleOutputCP:
    case WIN32_API_GetConsoleCP:
        return 65001;
    case WIN32_API_SetConsoleOutputCP:
        return 1;

    /* --- lot 0.1.801 : imports used by sqlite3.exe -------------------- */
    case WIN32_API_AcquireSRWLockExclusive:
    case WIN32_API_ReleaseSRWLockExclusive:
    case WIN32_API_InitializeSRWLock:
    case WIN32_API_InitializeSListHead:
        if (id == WIN32_API_InitializeSListHead && a1 != 0) {
            uint64_t z = 0;
            u_write(a1, &z, 8); u_write(a1 + 8, &z, 8);
        } else if (id == WIN32_API_InitializeSRWLock && a1 != 0) {
            uint64_t z = 0; u_write(a1, &z, 8);
        }
        return 0;
    case WIN32_API_TryAcquireSRWLockExclusive:
        return 1;
    case WIN32_API_InterlockedPushEntrySList:
        if (a1 != 0) {
            uint64_t old = 0;
            u_read(a1, &old, 8);
            u_write(a1, &a1, 0);      /* placeholder to keep bounds clear */
            uint64_t np = a2;
            u_write(a1, &np, 8);
        }
        return 0;
    case WIN32_API_InterlockedFlushSList:
        if (a1 != 0) { uint64_t z = 0; u_write(a1, &z, 8); }
        return 0;
    case WIN32_API_EncodePointer:
        return (int64_t)a1;
    case WIN32_API_IsThreadAFiber:
        return 0;
    case WIN32_API_DebugBreak:
    case WIN32_API_UnhandledExceptionFilter:
        return 1;
    case WIN32_API_CompareStringW: {
        char x[256], y[256];
        if (u_wstr_ascii(a3, x, sizeof x) < 0 || u_wstr_ascii(arg_on_stack(f, 5), y, sizeof y) < 0)
            return 0;
        int fold = (a2 & 1) != 0;
        int c = 0;
        if (fold) {
            for (int i = 0; x[i]; i++) if (x[i] >= 'A' && x[i] <= 'Z') x[i] = (char)(x[i] + 32);
            for (int i = 0; y[i]; i++) if (y[i] >= 'A' && y[i] <= 'Z') y[i] = (char)(y[i] + 32);
        }
        for (int i = 0; ; i++) {
            unsigned char cx = (unsigned char)x[i], cy = (unsigned char)y[i];
            if (cx != cy) { c = cx < cy ? 1 : 3; break; }
            if (cx == 0) { c = 2; break; }
        }
        return (int64_t)c;
    }
    case WIN32_API_LCMapStringW: {
        uint16_t src[256], dst[256];
        uint32_t n = (uint32_t)a4;
        if (a3 == 0 || n == 0) return 0;
        if (n == 0xFFFFFFFFu) {
            n = 0;
            while (n < 255 && u_read(a3 + (uint64_t)n * 2, &src[n], 2) && src[n]) n++;
        } else {
            if (n > 255) n = 255;
            for (uint32_t i = 0; i < n; i++)
                if (!u_read(a3 + (uint64_t)i * 2, &src[i], 2)) return 0;
        }
        int lower = ((uint32_t)a2 & 0x100u) != 0;
        int upper = ((uint32_t)a2 & 0x200u) != 0;
        for (uint32_t i = 0; i < n; i++) {
            uint16_t c = src[i];
            if (c < 128) {
                if (lower && c >= 'A' && c <= 'Z') c = (uint16_t)(c + 32);
                if (upper && c >= 'a' && c <= 'z') c = (uint16_t)(c - 32);
            }
            dst[i] = c;
        }
        uint64_t out = arg_on_stack(f, 5);
        uint64_t cap = arg_on_stack(f, 6);
        if (out == 0 || cap == 0) return (int64_t)n;
        if (cap < n + 1) return 0;
        dst[n] = 0;
        if (!u_write(out, dst, (n + 1) * 2)) return 0;
        return (int64_t)n;
    }
    case WIN32_API_GetStringTypeW: {
        uint32_t n = (uint32_t)a3;
        uint64_t dst = a4;
        for (uint32_t i = 0; i < n; i++) {
            uint16_t ch = 0, ty = 0;
            if (!u_read(a2 + (uint64_t)i * 2, &ch, 2)) return 0;
            if (ch >= 'A' && ch <= 'Z') ty |= 0x101;       /* UPPER|ALPHA */
            else if (ch >= 'a' && ch <= 'z') ty |= 0x102;  /* LOWER|ALPHA */
            else if (ch >= '0' && ch <= '9') ty |= 0x4;    /* DIGIT */
            else if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') ty |= 0x8;
            else if (ch < 32) ty |= 0x20;
            else if (ch < 128) ty |= 0x10;
            if (ch == ' ' || ch == '\t') ty |= 0x40;
            if ((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f')) ty |= 0x80;
            u_write(dst + (uint64_t)i * 2, &ty, 2);
        }
        return 1;
    }
    case WIN32_API_GetLocaleInfoW: {
        const char *val = "en-US";
        switch ((uint32_t)a2) {
        case 0x0E: val = "."; break;
        case 0x0F: val = ","; break;
        case 0x1D: val = "/"; break;
        case 0x1E: val = ":"; break;
        case 0x59: val = "en"; break;
        case 0x5A: val = "US"; break;
        case 0x1004: val = "1252"; break;
        case 0x1005: val = "437"; break;
        default: break;
        }
        uint16_t w[64];
        unsigned n = 0;
        while (val[n] && n < 63) { w[n] = (uint16_t)(unsigned char)val[n]; n++; }
        w[n] = 0;
        if (a3 != 0 && a4 >= n + 1) u_write(a3, w, (n + 1) * 2);
        return (int64_t)(n + 1);
    }
    case WIN32_API_GetACP: return 1252;
    case WIN32_API_GetOEMCP: return 437;
    case WIN32_API_IsValidCodePage: return 1;
    case WIN32_API_GetCPInfo: {
        if (a2 != 0) {
            uint8_t z[20];
            memset(z, 0, sizeof z);
            uint32_t max = 1;
            memcpy(z, &max, 4);
            z[4] = '?';
            u_write(a2, z, sizeof z);
        }
        return 1;
    }
    case WIN32_API_IsValidLocale: return 1;
    case WIN32_API_EnumSystemLocalesW: return 1;
    case WIN32_API_GetUserDefaultLCID: return 0x0409;
    case WIN32_API_SystemTimeToTzSpecificLocalTime: {
        if (a2 != 0 && a3 != 0) {
            uint8_t st[16];
            if (!u_read(a2, st, 16)) return 0;
            u_write(a3, st, 16);
        }
        return 1;
    }
    case WIN32_API_GetDriveTypeW: {
        char raw[128];
        if (a1 != 0) u_wstr_ascii(a1, raw, sizeof raw);
        return 3; /* DRIVE_FIXED */
    }
    case WIN32_API_FormatMessageW: return 0;
    case WIN32_API_OutputDebugStringW: {
        char s[256];
        if (a1 != 0 && u_wstr_ascii(a1, s, sizeof s) >= 0) {
            serial_write("win32: OutputDebugString ");
            serial_write(s);
            serial_write("\n");
        }
        return 0;
    }
    case WIN32_API_SetStdHandle: return 1;
    case WIN32_API_SetEnvironmentVariableW: return 1;
    case WIN32_API_CreateProcessW: st.last_error = 1; return 0;
    case WIN32_API_GetExitCodeProcess: {
        if (a2 != 0) { uint32_t c = 0; u_write(a2, &c, 4); }
        return 1;
    }
    case WIN32_API_GetModuleHandleExW: {
        uint64_t m = 0;
        if ((a1 & 4) != 0) {                 /* GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS */
            uint64_t mb = 0;
            uint32_t ms = 0;
            if (pe_module_for_addr(a2, &mb, &ms)) m = mb;
        } else if (a2 == 0) {
            m = st.exe_base;
        } else {
            char raw[128];
            if (u_wcstr(a2, raw, sizeof raw) < 0) { st.last_error = 87; return 0; }
            uint64_t mb = 0;
            uint32_t ms = 0;
            if (pe_module_for_addr((uint64_t)(uintptr_t)st.exe_base, &mb, &ms) &&
                (strcmp(raw, "exe") == 0)) m = st.exe_base;
            else
                m = pe_lookup_module(raw, st.exe_base);
        }
        if (m == 0) { st.last_error = 126; return 0; }
        if (a3 != 0 && !u_write(a3, &m, 8)) { st.last_error = 87; return 0; }
        return 1;
    }
    case WIN32_API_PeekNamedPipe: {
        /* BOOL PeekNamedPipe(h, lpBuffer, nBufferSize, lpBytesRead,
         *                   lpTotalBytesAvail, lpBytesLeftThisMessage)
         * v0.1.868: peeks the bytes buffered in an anonymous Win32 pipe
         * (CreatePipe / _popen) without consuming them. A write end or a
         * non-pipe handle fails with ERROR_INVALID_HANDLE (6). The buffer
         * receives at most nBufferSize bytes, lpBytesRead their count,
         * lpTotalBytesAvail the whole buffered count and
         * lpBytesLeftThisMessage is 0 (byte stream). */
        int pidx = 0, pwr = 0;
        if (!wpipe_decode(a1, WIN32_PIPE_HANDLE_BASE, &pidx, &pwr) || pwr) {
            st.last_error = 6;
            return 0;
        }
        struct win32_pipe *p = &wpipes[pidx];
        uint64_t avail = p->len;
        uint64_t n = a2 == 0 ? 0 : a3;
        if (n > avail)
            n = avail;
        if (n > 0) {
            if (!u_ok(a2, n, 1)) { st.last_error = 87; return 0; }
            if (!u_write(a2, p->buf, n)) { st.last_error = 87; return 0; }
        }
        if (a4 != 0) {
            uint32_t r = (uint32_t)n;
            if (!u_write(a4, &r, 4)) { st.last_error = 87; return 0; }
        }
        uint64_t p5 = arg_on_stack(f, 5);
        if (p5 != 0) {
            uint32_t tot = (uint32_t)avail;
            if (!u_write(p5, &tot, 4)) { st.last_error = 87; return 0; }
        }
        uint64_t p6 = arg_on_stack(f, 6);
        if (p6 != 0) {
            uint32_t rest = 0;
            if (!u_write(p6, &rest, 4)) { st.last_error = 87; return 0; }
        }
        serial_write("win32: PeekNamedPipe avail ");
        serial_write_dec(avail);
        serial_write(" read ");
        serial_write_dec(n);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_HeapCreate: return (int64_t)PE_HEAP_BASE;
    case WIN32_API_HeapDestroy: return 1;
    case WIN32_API_HeapCompact: return 0;
    case WIN32_API_HeapValidate: return 1;
    case WIN32_API_InitializeCriticalSectionEx:
    case WIN32_API_InitializeCriticalSectionAndSpinCount: {
        if (a1 != 0) {
            uint64_t z = 0;
            uint32_t lockcount = 0xFFFFFFFFu;
            u_write(a1, &z, 8);            /* DebugInfo = NULL */
            u_write(a1 + 8, &lockcount, 4); /* LockCount = -1 */
            uint32_t rec = 0;
            u_write(a1 + 12, &rec, 4);      /* RecursionCount = 0 */
            u_write(a1 + 16, &z, 8);        /* OwningThread = NULL */
            u_write(a1 + 24, &z, 8);        /* LockSemaphore = NULL */
            uint64_t spin = a2;
            if (spin > 0x7FFFFFFFu) spin = 0x7FFFFFFFu;
            u_write(a1 + 32, &spin, 8);     /* SpinCount */
        }
        return 1;
    }
    case WIN32_API_SetCriticalSectionSpinCount: {
        uint64_t prev = 0;
        if (a1 != 0) {
            u_read(a1 + 32, &prev, 8);
            uint64_t spin = a2 > 0x7FFFFFFFu ? 0x7FFFFFFFu : a2;
            u_write(a1 + 32, &spin, 8);
        }
        return (int64_t)prev;
    }
    case WIN32_API_GetThreadId: {
        if (a1 == (uint64_t)-2) return (int64_t)wt_tid();
        struct wthread *t = wt_find_handle(a1);
        return t != NULL ? (int64_t)t->tid : 0;
    }
    case WIN32_API_OpenThread: {
        uint32_t tid = (uint32_t)a3;
        if (tid == 0) { st.last_error = 87; return 0; }
        if (tid == wt_tid() || wt_find_handle((uint64_t)tid) != NULL)
            return (int64_t)tid;
        st.last_error = 87;
        return 0;
    }
    case WIN32_API_FlsAlloc: {
        for (unsigned i = 0; i < WIN32_TLS_SLOTS; i++) {
            if (!(st.fls_used & (1u << i))) {
                st.fls_used |= 1u << i;
                st.fls[i] = 0;
                for (unsigned k = 0; k < PE_MAX_WTHREADS; k++)
                    threads[k].fls_dyn[i] = 0;
                return (int64_t)i;
            }
        }
        return 0xFFFFFFFFu;
    }
    case WIN32_API_FlsFree: {
        if (a1 < WIN32_TLS_SLOTS) {
            st.fls_used &= ~(1u << a1);
            st.fls[a1] = 0;
            for (unsigned k = 0; k < PE_MAX_WTHREADS; k++)
                threads[k].fls_dyn[a1] = 0;
        }
        return 1;
    }
    case WIN32_API_FlsGetValue: {
        uint64_t *arr = wt_fls_arr();
        return a1 < WIN32_TLS_SLOTS ? (int64_t)arr[a1] : 0;
    }
    case WIN32_API_FlsSetValue: {
        if (a1 >= WIN32_TLS_SLOTS) return 0;
        uint64_t *arr = wt_fls_arr();
        arr[a1] = a2;
        return 1;
    }
    case WIN32_API_LockFileEx: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        uint64_t ov = arg_on_stack(f, 6);
        uint64_t off = 0;
        if (ov == 0 || !win32_ov_offset(ov, &off)) { st.last_error = 87; return 0; }
        uint64_t hi = (uint32_t)arg_on_stack(f, 5);
        uint64_t len = ((hi << 32) | (uint32_t)a4);
        if (len == 0)
            len = 0x7FFFFFFFULL;
        uint64_t end = off + len;
        if (end < off) end = 0xFFFFFFFFFFFFFFFFULL;
        for (unsigned i = 0; i < WIN32_MAX_LOCKS; i++) {
            struct win32_lock *l = &st.locks[i];
            if (!l->used)
                continue;
            uint64_t lend = l->off + l->len;
            if (lend < l->off) lend = 0xFFFFFFFFFFFFFFFFULL;
            if (l->fh != a1 && off < lend && l->off < end) {
                st.last_error = 33;     /* ERROR_LOCK_VIOLATION */
                return 0;
            }
        }
        for (unsigned i = 0; i < WIN32_MAX_LOCKS; i++) {
            if (st.locks[i].used)
                continue;
            st.locks[i].used = 1;
            st.locks[i].fh = a1;
            st.locks[i].off = off;
            st.locks[i].len = len;
            serial_write("win32: LockFileEx offset ");
            serial_write_dec(off);
            serial_write(" len ");
            serial_write_dec(len);
            serial_write("\n");
            return 1;
        }
        st.last_error = 8;
        return 0;
    }
    case WIN32_API_UnlockFileEx: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        uint64_t ov = arg_on_stack(f, 5);
        uint64_t off = 0;
        if (ov == 0 || !win32_ov_offset(ov, &off)) { st.last_error = 87; return 0; }
        uint64_t hi = (uint32_t)a4;
        uint64_t len = ((hi << 32) | (uint32_t)a3);
        int found = 0;
        for (unsigned i = 0; i < WIN32_MAX_LOCKS; i++) {
            struct win32_lock *l = &st.locks[i];
            if (l->used && l->fh == a1 && l->off == off &&
                (len == 0 || l->len == len)) {
                l->used = 0;
                found = 1;
                break;
            }
        }
        if (!found) { st.last_error = 158; /* ERROR_NOT_LOCKED */ return 0; }
        serial_write("win32: UnlockFileEx offset ");
        serial_write_dec(off);
        serial_write("\n");
        return 1;
    }
    case WIN32_API_FlushViewOfFile: {
        for (unsigned i = 0; i < 8; i++) {
            if (!st.views[i].used || st.views[i].va != a1)
                continue;
            struct win32_section *sec = &wsecs[st.views[i].sec];
            if (sec->file_backed)
                wsec_flush_file(sec);
            serial_write("win32: FlushViewOfFile va ");
            serial_write_hex(a1);
            serial_write(" bytes ");
            serial_write_dec(a2);
            serial_write("\n");
            return 1;
        }
        st.last_error = 87;
        return 0;
    }
    case WIN32_API_GetOverlappedResult: {
        /* BOOL GetOverlappedResult(hFile, lpOverlapped, lpBytes, bWait) */
        if (a2 == 0 || a3 == 0) { st.last_error = 87; return 0; }
        win32_aio_poll();
        if (win32_aio_find(a2) >= 0) {
            if (a4 != 0) {
                uint64_t start = timer_ticks();
                while (win32_aio_find(a2) >= 0 &&
                       timer_ticks() - start < 500) {
                    win32_aio_poll();
                    if (win32_aio_find(a2) >= 0)
                        win32_pause_irq();
                }
            }
            if (win32_aio_find(a2) >= 0) {
                st.last_error = 996;    /* ERROR_IO_INCOMPLETE */
                return 0;
            }
        }
        uint64_t done = 0;
        u_read(a2 + 8, &done, 8);
        uint32_t n = (uint32_t)done;
        if (!u_write(a3, &n, 4)) { st.last_error = 87; return 0; }
        st.last_error = 0;
        return 1;
    }
    case WIN32_API_GetFileSizeEx: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        int64_t sz = vfs_size(fh->fd);
        if (sz < 0) sz = 0;
        if (a2 == 0 || !u_write(a2, &sz, 8)) { st.last_error = 87; return 0; }
        return 1;
    }
    case WIN32_API_SetFilePointerEx: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) { st.last_error = 6; return 0; }
        int64_t dist = (int64_t)a2;
        int whence = (int)a4 == 1 ? 1 : ((int)a4 == 2 ? 2 : 0);
        int64_t r = vfs_seek(fh->fd, dist, whence);
        if (r < 0) { st.last_error = 131; return 0; }
        if (a3 != 0 && !u_write(a3, &r, 8)) return 0;
        return 1;
    }
    case WIN32_API_SetFileAttributesW: {
        char raw[128], path[128];
        if (u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0) {
            st.last_error = 2; return 0;
        }
        struct wc_stat stt;
        if (vfs_stat(path, &stt) != 0) { st.last_error = 2; return 0; }
        if (vfs_set_readonly(path, (a2 & 1u) ? 1 : 0) != 0 ||
            vfs_set_hidden(path, (a2 & 2u) ? 1 : 0) != 0 ||
            vfs_set_system(path, (a2 & 4u) ? 1 : 0) != 0) {
            st.last_error = 5; return 0;
        }
        return 1;
    }
    case WIN32_API_CreateFileMappingW: {
        uint64_t hfile = a1;
        uint32_t hi = (uint32_t)a4;
        uint32_t lo = (uint32_t)arg_on_stack(f, 5);
        uint64_t upname = arg_on_stack(f, 6);
        int file_backed = 0;
        char fpath[128];
        uint64_t fsize = 0;
        struct win32_file *fh = NULL;
        fpath[0] = '\0';
        if ((int64_t)hfile != -1) {
            fh = file_for(hfile);
            if (fh == NULL) { st.last_error = 6; return 0; }
            int64_t fsz = vfs_size(fh->fd);
            if (fsz <= 0) { st.last_error = 87; return 0; }
            uint64_t want = ((uint64_t)hi << 32) | lo;
            if (hi != 0 || want > (uint64_t)fsz) { st.last_error = 87; return 0; }
            if (want == 0) want = (uint64_t)fsz;
            file_backed = 1; fsize = want;
            copy_str(fpath, sizeof fpath, fh->path);
        }
        char name[64]; name[0] = '\0';
        if (upname != 0 && u_wstr_ascii(upname, name, sizeof name) < 0) {
            st.last_error = 87; return 0;
        }
        if (name[0] != '\0') {
            for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++) {
                if (wsecs[i].used && wsecs[i].named && strcmp(wsecs[i].name, name) == 0) {
                    wsecs[i].handles++;
                    return (int64_t)(0x6B000000ULL + i);
                }
            }
        }
        uint32_t size = file_backed ? (uint32_t)fsize : lo;
        if (!file_backed && (hi != 0 || size == 0)) { st.last_error = 87; return 0; }
        uint32_t pages = (size + 4095u) / 4096u;
        if (pages == 0) pages = 1;
        if (pages > WIN32_SECTION_PAGES) { st.last_error = 8; return 0; }
        int slot = -1;
        for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++)
            if (!wsecs[i].used) { slot = (int)i; break; }
        if (slot < 0) { st.last_error = 8; return 0; }
        struct win32_section *sec = &wsecs[slot];
        memset(sec, 0, sizeof *sec);
        sec->used = 1;
        sec->named = name[0] != '\0';
        if (sec->named) memcpy(sec->name, name, sizeof sec->name);
        sec->npages = pages;
        sec->handles = 1;
        for (uint32_t i = 0; i < pages; i++) {
            uint64_t phys = pmm_alloc_frame();
            if (phys == 0) {
                sec->npages = i; wsec_free_frames(sec);
                memset(sec, 0, sizeof *sec); st.last_error = 8; return 0;
            }
            memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 4096);
            sec->frames[i] = phys;
        }
        if (file_backed) {
            sec->file_backed = 1;
            sec->file_size = fsize;
            copy_str(sec->path, sizeof sec->path, fpath);
            int64_t oldpos = vfs_seek(fh->fd, 0, 1);
            if (oldpos < 0) oldpos = 0;
            vfs_seek(fh->fd, 0, 0);
            uint64_t remaining = fsize;
            for (uint32_t i = 0; i < pages && remaining > 0; i++) {
                uint64_t chunk = remaining > 4096 ? 4096 : remaining;
                vfs_read(fh->fd, (void *)(uintptr_t)pmm_phys_to_virt(sec->frames[i]), chunk);
                remaining -= chunk;
            }
            vfs_seek(fh->fd, oldpos, 0);
        }
        return (int64_t)(0x6B000000ULL + (uint64_t)slot);
    }
    case WIN32_API_FindFirstFileW:
    case WIN32_API_FindFirstFileExW: {
        char raw[128], path[128], pat[64], dir[128];
        if (a1 == 0 || u_wstr_ascii(a1, raw, sizeof raw) < 0 ||
            win32_normalize_path(raw, path, sizeof path) != 0)
            return INVALID_HANDLE_VALUE;
        int last = -1;
        for (int i = 0; path[i]; i++) if (path[i] == '/') last = i;
        if (last < 0) { copy_str(dir, sizeof dir, "/"); copy_str(pat, sizeof pat, path); }
        else {
            copy_str(dir, sizeof dir, path);
            dir[last > 0 ? last : 1] = '\0';
            copy_str(pat, sizeof pat, path + last + 1);
        }
        if (pat[0] == '\0') copy_str(pat, sizeof pat, "*");
        for (unsigned i = 0; i < WIN32_MAX_FINDS; i++) {
            if (st.finds[i].used) continue;
            st.finds[i].used = 1;
            copy_str(st.finds[i].dir, sizeof st.finds[i].dir, dir);
            copy_str(st.finds[i].pat, sizeof st.finds[i].pat, pat);
            st.finds[i].idx = 0;
            struct win32_find *fnd = &st.finds[i];
            for (;;) {
                struct wc_dirent de;
                memset(&de, 0, sizeof de);
                if (vfs_readdir(fnd->dir, fnd->idx, &de) != 0) {
                    fnd->used = 0; st.last_error = 2; return INVALID_HANDLE_VALUE;
                }
                fnd->idx++;
                if (de.name[0] == '\0') { fnd->used = 0; st.last_error = 2; return INVALID_HANDLE_VALUE; }
                if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) continue;
                if (!win32_wild_match(fnd->pat, de.name)) continue;
                char full[256]; unsigned o = 0;
                for (unsigned k = 0; fnd->dir[k] && o + 80 < sizeof full; k++) full[o++] = fnd->dir[k];
                if (o == 0 || full[o - 1] != '/') full[o++] = '/';
                for (unsigned k = 0; de.name[k] && o + 65 < sizeof full; k++) full[o++] = de.name[k];
                full[o] = '\0';
                uint8_t fa[320], fw[592];
                win32_find_fill(full, de.name, &de, fa);
                memset(fw, 0, sizeof fw);
                memcpy(fw, fa, 44);
                for (int k = 0; k < 260; k++) { fw[44 + k * 2] = fa[44 + k]; fw[45 + k * 2] = 0; }
                uint64_t data = (id == WIN32_API_FindFirstFileExW) ? a3 : a2;
                if (!u_write(data, fw, sizeof fw)) return INVALID_HANDLE_VALUE;
                return (int64_t)(0x400 + i);
            }
        }
        st.last_error = 8;
        return INVALID_HANDLE_VALUE;
    }
    case WIN32_API_FindNextFileW: {
        if (a1 < 0x400 || a1 >= 0x400 + WIN32_MAX_FINDS) return 0;
        struct win32_find *fnd = &st.finds[a1 - 0x400];
        if (!fnd->used) return 0;
        for (;;) {
            struct wc_dirent de;
            memset(&de, 0, sizeof de);
            if (vfs_readdir(fnd->dir, fnd->idx, &de) != 0) return 0;
            fnd->idx++;
            if (de.name[0] == '\0') return 0;
            if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) continue;
            if (!win32_wild_match(fnd->pat, de.name)) continue;
            char full[256]; unsigned o = 0;
            for (unsigned k = 0; fnd->dir[k] && o + 80 < sizeof full; k++) full[o++] = fnd->dir[k];
            if (o == 0 || full[o - 1] != '/') full[o++] = '/';
            for (unsigned k = 0; de.name[k] && o + 65 < sizeof full; k++) full[o++] = de.name[k];
            full[o] = '\0';
            uint8_t fa[320], fw[592];
            win32_find_fill(full, de.name, &de, fa);
            memset(fw, 0, sizeof fw);
            memcpy(fw, fa, 44);
            for (int k = 0; k < 260; k++) { fw[44 + k * 2] = fa[44 + k]; fw[45 + k * 2] = 0; }
            if (!u_write(a2, fw, sizeof fw)) return 0;
            return 1;
        }
    }
    case WIN32_API_WaitForSingleObjectEx:
        return win32_compat_call(f, WIN32_API_WaitForSingleObject, a1, a2, 0, 0, upcalled);
    case WIN32_API_FreeLibraryAndExitThread:
        return 0;
    case WIN32_API_RtlPcToFileHeader: {
        if (a2 != 0) { uint64_t b = st.exe_base; u_write(a2, &b, 8); }
        return (int64_t)st.exe_base;
    }
    case WIN32_API_RtlCaptureContext: {
        if (a1 != 0) {
            uint8_t z[1232];
            memset(z, 0, sizeof z);
            u_write(a1, z, sizeof z);
            uint64_t rsp = f->user_rsp;
            u_write(a1 + 152, &rsp, 8);   /* CONTEXT.Rsp */
        }
        return 0;
    }

    default:
        serial_write("win32: unknown api ");
        serial_write_dec(id);
        serial_write("\n");
        return 0;
    }
}

/* CreateThread: map the stack and TEB/TLS pages, emit the 64-byte entry
 * thunk that calls the thread function with the Win64 ABI and then raises
 * ExitThread with its return value, and fill the initial ring-3 frame. */
static void wt_put64(uint8_t *p, uint64_t v)
{
    memcpy(p, &v, 8);
}
static void wt_put32(uint8_t *p, uint32_t v)
{
    memcpy(p, &v, 4);
}

static uint64_t wt_create_thread(uint64_t start, uint64_t param,
                                 uint64_t lp_tid)
{
    if (start < USER_BASE || start >= USER_ADDR_LIMIT) {
        serial_write("win32: CreateThread refused bad start address\n");
        return 0;
    }
    int slot = -1;
    for (int i = 1; i < PE_MAX_WTHREADS; i++) {
        if (!threads[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        /* v0.1.561: an exited thread's slot is reusable (its pages stay
         * mapped and are zeroed below). */
        for (int i = 1; i < PE_MAX_WTHREADS; i++) {
            if (threads[i].used && threads[i].state == WT_EXITED) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        serial_write("win32: CreateThread refused - thread table full\n");
        return 0;
    }
    int reuse = threads[slot].used != 0;
    if (!th_thunk_mapped) {
        if (wt_map_frames(PE_WTHREAD_THUNK_BASE, 1) != 0)
            return 0;
        th_thunk_mapped = 1;
    }
    uint64_t stack_base = PE_WTHREAD_STACK_START +
                          (uint64_t)slot * PE_WTHREAD_STACK_STRIDE;
    uint64_t meta = PE_WTHREAD_META_BASE +
                    (uint64_t)slot * PE_WTHREAD_META_STRIDE;
    if (reuse) {
        memset((void *)(uintptr_t)stack_base, 0,
               (uint64_t)PE_WTHREAD_STACK_PAGES * 4096);
        memset((void *)(uintptr_t)meta, 0, 3 * 4096);
    } else {
        if (wt_map_frames(stack_base, PE_WTHREAD_STACK_PAGES) != 0)
            return 0;
        if (wt_map_frames(meta, 3) != 0)
            return 0;
    }

    struct wthread *t = &threads[slot];
    memset(t, 0, sizeof *t);
    t->used = 1;
    t->state = WT_READY;
    t->tid = th_next_tid++;
    t->oid = wt_next_oid++;
    t->handle = (uint64_t)t->tid;
    t->entry = start;
    t->param = param;
    t->stack_base = stack_base;
    t->stack_top = stack_base + (uint64_t)PE_WTHREAD_STACK_PAGES * 4096;
    t->teb = meta;
    t->tls_block = meta + 0x1000;
    t->tls_array = meta + 0x2000;

    /* Private TLS block copied from the main thread's template when the
     * program has a TLS directory; otherwise it stays zeroed. */
    if (paging_translate(PE_TLS_BLOCK) != 0)
        memcpy((void *)(uintptr_t)t->tls_block,
               (const void *)(uintptr_t)PE_TLS_BLOCK, 4096);
    wt_put64((uint8_t *)(uintptr_t)t->tls_array, t->tls_block);
    uint8_t *teb = (uint8_t *)(uintptr_t)t->teb;
    wt_put64(teb + 0x08, t->stack_top);          /* StackBase             */
    wt_put64(teb + 0x10, t->stack_base);          /* StackLimit            */
    wt_put64(teb + 0x30, t->teb);                 /* Self                  */
    wt_put32(teb + 0x40, 1);                      /* UniqueProcess         */
    wt_put32(teb + 0x48, (uint32_t)t->tid);       /* UniqueThread          */
    wt_put64(teb + 0x58, t->tls_array);           /* TLS pointer array     */
    wt_put64(teb + 0x60, PE_PEB_BASE);            /* PEB                   */

    uint64_t thunk = PE_WTHREAD_THUNK_BASE + (uint64_t)slot * 64;
    uint8_t *b = (uint8_t *)(uintptr_t)thunk;
    unsigned n = 0;
    b[n++] = 0x48; b[n++] = 0xB9; wt_emit64(b, &n, param);   /* mov rcx, param */
    b[n++] = 0x48; b[n++] = 0x83; b[n++] = 0xEC; b[n++] = 0x28; /* sub rsp, 0x28 */
    b[n++] = 0x48; b[n++] = 0xB8; wt_emit64(b, &n, start);   /* mov rax, start */
    b[n++] = 0xFF; b[n++] = 0xD0;                            /* call rax       */
    b[n++] = 0x89; b[n++] = 0xC1;                            /* mov ecx, eax   */
    b[n++] = 0x41; b[n++] = 0xBA;
    wt_emit32(b, &n, WIN32_API_ExitThread);                   /* mov r10d, id   */
    b[n++] = 0xB8; wt_emit32(b, &n, 97);                     /* mov eax, 97    */
    b[n++] = 0xCD; b[n++] = 0x80;                            /* int 0x80       */
    b[n++] = 0xF4;                                           /* hlt            */

    uint64_t rsp = t->stack_top - 8;
    wt_put64((uint8_t *)(uintptr_t)rsp, 0);
    memset(&t->ctx, 0, sizeof t->ctx);
    t->ctx.rip = thunk;
    t->ctx.cs = 0x23ULL;
    t->ctx.rflags = 0x202ULL;
    t->ctx.user_rsp = rsp;
    t->ctx.user_ss = 0x1BULL;
    memcpy(t->fx, th_fx_default, 512);
    t->fx_valid = 1;

    if (lp_tid != 0) {
        uint32_t id = (uint32_t)t->tid;
        if (u_ok(lp_tid, 4, 1))
            u_write(lp_tid, &id, 4);
    }
    th_started = 1;
    serial_write("win32: thread tid ");
    serial_write_dec((uint64_t)t->tid);
    serial_write(" stack ");
    serial_write_hex(stack_base);
    serial_write(" teb ");
    serial_write_hex(t->teb);
    serial_write("\n");
    return t->handle;
}

/* --- v0.1.709: DirectInput8 (clavier + souris) ------------------------- */
/* COM objects live in the user heap; each vtable slot points to a thunk on
 * the shared user thunk page (offset 0x800, away from the thread thunks).
 * The thunk loads the API id and enters SYS_WIN32 like any import stub. */
#define DINPUT_GUID_KBD_DATA1   0x6F1D2B61u
#define DINPUT_GUID_MOUSE_DATA1 0x6F1D2B60u
#define DINPUT_GUID_JOY_DATA1   0x6F1D2B70u

static const uint8_t dinput_guid_joy[16] = {
    0x70, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11,
    0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00
};

/* Write an ASCII name as UTF-16 into a DIDEVICEINSTANCEA field. */
static void dinput_put_wname(uint8_t *dst, const char *s, unsigned cap)
{
    unsigned i = 0;
    for (; s[i] && i + 1 < cap; i++) {
        dst[i * 2] = (uint8_t)s[i];
        dst[i * 2 + 1] = 0;
    }
    dst[i * 2] = 0;
    dst[i * 2 + 1] = 0;
}

/* v0.1.716: one EnumDevices callback for the next USB HID gamepad.
 * Returns 1 when `f` was rewritten to enter the application callback. */
static int dinput_enum_next(struct syscall_frame *f)
{
    for (;;) {
        int idx = st.enum_idx;
        uint16_t vid = 0, pid = 0;
        int kind = 0, nbtn = 0, naxes = 0;
        if (usbhid_device_info(idx, &vid, &pid, &kind, &nbtn, &naxes) != 0)
            return 0;
        st.enum_idx = idx + 1;
        if (kind != USBHID_GAMEPAD)
            continue;
        uint64_t inst = heap_alloc_user(560, 1);
        if (inst == 0)
            continue;
        uint8_t di[560];
        memset(di, 0, sizeof di);
        uint32_t sz = 560, dtype = 0x14u;   /* DI8DEVTYPE_GAMEPAD */
        memcpy(di, &sz, 4);
        memcpy(di + 4, dinput_guid_joy, 16);
        memcpy(di + 20, dinput_guid_joy, 16);
        memcpy(di + 36, &dtype, 4);
        dinput_put_wname(di + 40, "Manette USB HID", 260);
        dinput_put_wname(di + 300, "Manette USB HID (UHCI)", 260);
        u_write(inst, di, sizeof di);
        serial_write("win32: dinput EnumDevices gamepad idx=");
        serial_write_dec((uint64_t)idx);
        serial_write(" vid=");
        serial_write_hex(vid);
        serial_write(" pid=");
        serial_write_hex(pid);
        serial_write(" obj=");
        serial_write_hex(inst);
        serial_write("\n");
        if (prepare_upcall(f, st.enum_cb, inst, st.enum_ref, 0, 0, CB_ENUM_DEV))
            return 1;
        return 0;
    }
}
#define DINPUT_THUNK_OFF        0x800u

static uint64_t dinput_thunk(unsigned api_id)
{
    if (!th_thunk_mapped) {
        if (wt_map_frames(PE_WTHREAD_THUNK_BASE, 1) != 0)
            return 0;
        th_thunk_mapped = 1;
    }
    unsigned slot = api_id - WIN32_API_DirectInput8Create;
    if (slot > 40)
        slot = 0;
    uint64_t va = PE_WTHREAD_THUNK_BASE + DINPUT_THUNK_OFF + (uint64_t)slot * 16;
    uint8_t *b = (uint8_t *)(uintptr_t)va;
    unsigned n = 0;
    b[n++] = 0x41; b[n++] = 0xBA; wt_emit32(b, &n, api_id); /* mov r10d, id */
    b[n++] = 0xB8; wt_emit32(b, &n, 97);                    /* mov eax, 97  */
    b[n++] = 0xCD; b[n++] = 0x80;                           /* int 0x80     */
    b[n++] = 0xC3;                                          /* ret          */
    return va;
}

static const unsigned dinput8_methods[8] = {
    WIN32_API_DInput8_QueryInterface, WIN32_API_DInput8_AddRef,
    WIN32_API_DInput8_Release, WIN32_API_DInput8_CreateDevice,
    WIN32_API_DInput8_EnumDevices, WIN32_API_DInput8_EnumDevices,
    WIN32_API_DInput8_EnumDevices, WIN32_API_DInput8_EnumDevices
};

static const unsigned dinput_dev_methods[32] = {
    WIN32_API_DInputDevice_QueryInterface, WIN32_API_DInputDevice_AddRef,
    WIN32_API_DInputDevice_Release, WIN32_API_DInputDevice_GetCapabilities,
    WIN32_API_DInputDevice_EnumObjects, WIN32_API_DInputDevice_GetProperty,
    WIN32_API_DInputDevice_SetProperty, WIN32_API_DInputDevice_Acquire,
    WIN32_API_DInputDevice_Unacquire, WIN32_API_DInputDevice_GetDeviceState,
    WIN32_API_DInputDevice_GetDeviceData, WIN32_API_DInputDevice_SetDataFormat,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_SetCooperativeLevel,
    WIN32_API_DInputDevice_GetObjectInfo, WIN32_API_DInputDevice_GetDeviceInfo,
    WIN32_API_DInputDevice_EnumObjects, WIN32_API_DInputDevice_SetCooperativeLevel,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_EnumObjects,
    WIN32_API_DInputDevice_GetObjectInfo, WIN32_API_DInputDevice_Poll,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_Poll,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_Poll,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_Poll,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_Poll,
    WIN32_API_DInputDevice_Poll, WIN32_API_DInputDevice_Poll
};

static uint64_t dinput_new_obj(const unsigned *methods, unsigned n)
{
    uint64_t obj = heap_alloc_user(0x40 + 32 * 8, 1);
    if (obj == 0)
        return 0;
    uint64_t vt = obj + 0x40;
    if (!u_write(obj, &vt, 8))
        return 0;
    for (unsigned i = 0; i < 32; i++) {
        unsigned api = i < n ? methods[i] : WIN32_API_DInputDevice_Release;
        uint64_t th = dinput_thunk(api);
        if (th == 0 || !u_write(vt + (uint64_t)i * 8, &th, 8))
            return 0;
    }
    return obj;
}

static struct dinput_dev *dinput_dev_for(uint64_t obj)
{
    for (unsigned i = 0; i < st.ndinput; i++)
        if (st.dinput[i].obj == obj)
            return &st.dinput[i];
    return NULL;
}

static int64_t dinput_call(struct syscall_frame *f, unsigned id,
                           uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                           int *upcalled)
{
    (void)f;
    (void)upcalled;
    switch (id) {
    case WIN32_API_DirectInput8Create: {
        if (a4 == 0)
            return 0x80070057u;                 /* E_INVALIDARG */
        uint64_t obj = dinput_new_obj(dinput8_methods, 8);
        if (obj == 0)
            return 0x8007000Eu;                 /* E_OUTOFMEMORY */
        u_write(a4, &obj, 8);
        serial_write("win32: DirectInput8Create version=");
        serial_write_hex(a2);
        serial_write(" obj=");
        serial_write_hex(obj);
        serial_write("\n");
        return 0;
    }
    case WIN32_API_DInput8_QueryInterface:
    case WIN32_API_DInputDevice_QueryInterface:
        if (a3 != 0) {
            uint64_t p = a1;
            u_write(a3, &p, 8);
        }
        return 0;
    case WIN32_API_DInput8_AddRef:
        return 2;
    case WIN32_API_DInput8_Release:
        return 0;
    case WIN32_API_DInput8_EnumDevices: {
        /* v0.1.716: real callback for every USB HID gamepad. a3 is the
         * callback, a4 the user reference; the callback returns BOOL to
         * continue (nonzero) or stop (0). */
        uint64_t cb = a3, ref = a4;
        if (cb == 0 || usbhid_gamepad_count() <= 0)
            return 0;
        st.enum_cb = cb;
        st.enum_ref = ref;
        st.enum_idx = 0;
        (void)f;
        if (dinput_enum_next(f)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    case WIN32_API_DInput8_CreateDevice: {
        uint8_t g[16];
        if (a3 == 0 || !u_read(a2, g, 16))
            return 0x80070057u;
        uint32_t d1 = seh_le32(g);
        int kind = d1 == DINPUT_GUID_KBD_DATA1 ? 1 :
                   d1 == DINPUT_GUID_MOUSE_DATA1 ? 2 :
                   d1 == DINPUT_GUID_JOY_DATA1 ? 3 : 0;
        if (kind == 0) {
            serial_write("win32: dinput CreateDevice unsupported guid\n");
            return 0x80070057u;
        }
        if (kind == 3 && usbhid_gamepad_count() <= 0) {
            serial_write("win32: dinput CreateDevice gamepad absent\n");
            return 0x80070037u;                 /* DIERR_DEVICENOTREG */
        }
        if (st.ndinput >= 4)
            return 0x8007000Eu;
        uint64_t obj = dinput_new_obj(dinput_dev_methods, 32);
        if (obj == 0)
            return 0x8007000Eu;
        struct dinput_dev *d = &st.dinput[st.ndinput++];
        memset(d, 0, sizeof *d);
        d->obj = obj;
        d->kind = kind;
        d->refs = 1;
        if (kind == 3) {
            for (int a = 0; a < 6; a++)
                d->prev_pad[a] = 128;
            d->prev_pov = -1;
        }
        u_write(a3, &obj, 8);
        serial_write("win32: dinput CreateDevice ");
        serial_write(kind == 1 ? "kbd" : kind == 2 ? "mouse" : "gamepad");
        serial_write(" obj=");
        serial_write_hex(obj);
        serial_write("\n");
        return 0;
    }
    case WIN32_API_DInputDevice_AddRef: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL)
            return 0x80070057u;
        d->refs++;
        return d->refs;
    }
    case WIN32_API_DInputDevice_Release: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL)
            return 0;
        d->refs--;
        if (d->refs > 0)
            return d->refs;
        if (d->kind == 2 && d->acquired)
            mouse_capture(0);
        serial_write("win32: dinput release ");
        serial_write(d->kind == 1 ? "kbd\n" : d->kind == 2 ? "mouse\n" : "gamepad\n");
        unsigned idx = (unsigned)(d - st.dinput);
        for (unsigned i = idx + 1; i < st.ndinput; i++)
            st.dinput[i - 1] = st.dinput[i];
        st.ndinput--;
        return 0;
    }
    case WIN32_API_DInputDevice_GetCapabilities: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL || a2 == 0 || a3 < 4)
            return 0x80070057u;
        uint8_t caps[44];
        memset(caps, 0, sizeof caps);
        uint32_t sz = 0;
        u_read(a2, &sz, 4);
        memcpy(caps, &sz, 4);
        uint32_t flags = 1, dtype = d->kind == 1 ? 0x11u :
                                 d->kind == 2 ? 0x12u : 0x14u;
        uint32_t axes = d->kind == 1 ? 0 : (d->kind == 2 ? 3 : 6);
        uint32_t buttons = d->kind == 1 ? 256 : (d->kind == 2 ? 8 : 12);
        uint32_t povs = d->kind == 3 ? 1 : 0;
        memcpy(caps + 4, &flags, 4);
        memcpy(caps + 8, &dtype, 4);
        memcpy(caps + 12, &axes, 4);
        memcpy(caps + 16, &buttons, 4);
        memcpy(caps + 20, &povs, 4);
        if (d->kind == 3) {
            serial_write("win32: dinput caps gamepad axes=");
            serial_write_dec((uint64_t)axes);
            serial_write(" buttons=");
            serial_write_dec((uint64_t)buttons);
            serial_write(" povs=");
            serial_write_dec((uint64_t)povs);
            serial_write("\n");
        }
        uint32_t cb = a3 > 44 ? 44 : (uint32_t)a3;
        u_write(a2, caps, cb);
        return 0;
    }
    case WIN32_API_DInputDevice_GetDeviceState: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL || a3 == 0)
            return 0x80070057u;
        uint32_t cb = (uint32_t)a2;
        if (d->kind == 1) {
            uint8_t ks[256];
            int down = 0, first = 0;
            for (unsigned i = 0; i < 256; i++) {
                /* v0.1.732: DIK 0x80|base are the E0-prefixed keys (arrows). */
                int dn = (i & 0x80) ? keyboard_ext_down((int)(i & 0x7F))
                                    : keyboard_scancode_down((int)(i & 0x7F));
                ks[i] = dn ? 0x80 : 0;
                if (dn) {
                    if (!down)
                        first = (int)i;
                    down++;
                }
            }
            u_write(a3, ks, cb > 256 ? 256 : cb);
            if (memcmp(ks, d->prev_kbd, 256) != 0) {
                memcpy(d->prev_kbd, ks, 256);
                if (down) {
                    serial_write("win32: dinput kbd state down=");
                    serial_write_dec((uint64_t)down);
                    serial_write(" first=");
                    serial_write_hex((uint64_t)first);
                    serial_write("\n");
                }
            }
            return 0;
        }
        if (d->kind == 3) {
            /* v0.1.716: DIJOYSTATE (80 bytes) from the USB HID gamepad input
             * report: 6 axes 0..255 scaled to 0..65535, 12 buttons, POV.
             * v0.1.732: POV hat in rgdwPOV[0] (0..31500 or -1), hotplug:
             * DIERR_INPUTLOST while the pad is unplugged. */
            usbhid_poll();
            int axes[6];
            uint32_t btns = 0;
            int kpov = -1;
            for (int a = 0; a < 6; a++)
                axes[a] = 128;
            if (usbhid_gamepad_state(d->pad_idx, axes, &btns) != 0) {
                if (d->acquired && !d->pad_lost) {
                    d->pad_lost = 1;
                    serial_write("win32: dinput gamepad lost\n");
                }
                return 0x8007001Eu;
            }
            if (d->pad_lost) {
                d->pad_lost = 0;
                serial_write("win32: dinput gamepad back\n");
            }
            extern int usbhid_gamepad_pov(int idx, int *pov);
            if (usbhid_gamepad_pov(d->pad_idx, &kpov) != 0)
                kpov = -1;
            uint8_t js[80];
            memset(js, 0, sizeof js);
            for (int a = 0; a < 6; a++) {
                int32_t v = axes[a] * 257;
                memcpy(js + a * 4, &v, 4);
            }
            static const int32_t pov_angle[8] = {
                0, 4500, 9000, 13500, 18000, 22500, 27000, 31500
            };
            int32_t pov = (kpov >= 0 && kpov < 8) ? pov_angle[kpov] : -1;
            for (int i = 0; i < 4; i++)
                memcpy(js + 32 + i * 4, &pov, 4);
            for (int i = 0; i < 12; i++)
                js[48 + i] = ((btns >> i) & 1u) ? 0x80 : 0;
            u_write(a3, js, cb > 80 ? 80 : cb);
            int changed = (btns != d->prev_btn) || (pov != d->prev_pov);
            for (int a = 0; a < 6; a++)
                if (axes[a] != d->prev_pad[a])
                    changed = 1;
            if (changed) {
                serial_write("win32: dinput gamepad state x=");
                serial_write_dec((uint64_t)axes[0]);
                serial_write(" y=");
                serial_write_dec((uint64_t)axes[1]);
                serial_write(" z=");
                serial_write_dec((uint64_t)axes[2]);
                serial_write(" rx=");
                serial_write_dec((uint64_t)axes[3]);
                serial_write(" ry=");
                serial_write_dec((uint64_t)axes[4]);
                serial_write(" rz=");
                serial_write_dec((uint64_t)axes[5]);
                serial_write(" buttons=");
                serial_write_hex(btns);
                serial_write(" pov=");
                serial_write_signed((int64_t)pov);
                serial_write("\n");
                for (int a = 0; a < 6; a++)
                    d->prev_pad[a] = axes[a];
                d->prev_btn = btns;
                d->prev_pov = pov;
            }
            return 0;
        }
        int dx = 0, dy = 0;
        mouse_take_delta(&dx, &dy);
        /* Lot 11: the desktop routes the wheel of a Win32 program window to
         * its pid; take it here when the global wheel queue is empty. */
        int wh = mouse_take_wheel();
        if (wh == 0)
            wh = desktop_wheel_take((int)proc_current_pid());
        if (wh == 0) {
            wh = g_wh_pending;
            g_wh_pending = 0;
        }
        unsigned btn = (mouse_left() ? 1u : 0u) | (mouse_right() ? 2u : 0u) |
                       (mouse_middle() ? 4u : 0u);
        uint8_t ms[20];
        memset(ms, 0, sizeof ms);
        int32_t lx = dx, ly = dy, lz = wh * 120;
        memcpy(ms, &lx, 4);
        memcpy(ms + 4, &ly, 4);
        memcpy(ms + 8, &lz, 4);
        ms[12] = (btn & 1) ? 0x80 : 0;
        ms[13] = (btn & 2) ? 0x80 : 0;
        ms[14] = (btn & 4) ? 0x80 : 0;
        u_write(a3, ms, cb > 20 ? 20 : cb);
        if (dx || dy || wh || btn != d->prev_btn) {
            serial_write("win32: dinput mouse state dx=");
            serial_write_signed((int64_t)dx);
            serial_write(" dy=");
            serial_write_signed((int64_t)dy);
            serial_write(" wheel=");
            serial_write_signed((int64_t)wh);
            serial_write(" btn=");
            serial_write_dec((uint64_t)btn);
            serial_write("\n");
        }
        d->prev_btn = btn;
        return 0;
    }
    case WIN32_API_DInputDevice_GetDeviceData: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL || a4 == 0)
            return 0x80070057u;
        if (d->kind == 1) {
            uint32_t z = 0;
            u_write(a4, &z, 4);
            return 0;
        }
        if (d->kind == 3) {
            /* v0.1.716: buffered axis/button transitions of the gamepad. */
            if (a3 == 0)
                return 0x80070057u;
            uint32_t cap = 0;
            u_read(a4, &cap, 4);
            usbhid_poll();
            int axes[6];
            uint32_t btns = 0;
            int kpov = -1;
            for (int a = 0; a < 6; a++)
                axes[a] = 128;
            if (usbhid_gamepad_state(d->pad_idx, axes, &btns) != 0) {
                for (int a = 0; a < 6; a++)
                    axes[a] = d->prev_pad[a];
                btns = d->prev_btn;
            }
            extern int usbhid_gamepad_pov(int idx, int *pov);
            if (usbhid_gamepad_pov(d->pad_idx, &kpov) != 0)
                kpov = -1;
            static const int32_t pov_angle_d[8] = {
                0, 4500, 9000, 13500, 18000, 22500, 27000, 31500
            };
            int32_t pov = (kpov >= 0 && kpov < 8 &&
                           usbhid_gamepad_count() > 0)
                          ? pov_angle_d[kpov] : -1;
            struct { uint32_t ofs; int32_t data; } ev[24];
            unsigned ne = 0;
            for (int a = 0; a < 6 && ne < 24; a++) {
                if (axes[a] != d->prev_pad[a]) {
                    ev[ne].ofs = (uint32_t)(a * 4);
                    ev[ne].data = axes[a] * 257;
                    ne++;
                    d->prev_pad[a] = axes[a];
                }
            }
            for (int b = 0; b < 12 && ne < 24; b++) {
                unsigned was = (d->prev_btn >> b) & 1u;
                unsigned now = (btns >> b) & 1u;
                if (was != now) {
                    ev[ne].ofs = (uint32_t)(48 + b);
                    ev[ne].data = now ? 0x80 : 0;
                    ne++;
                }
            }
            if (pov != d->prev_pov && ne < 24) {
                ev[ne].ofs = 32;
                ev[ne].data = pov;
                ne++;
            }
            d->prev_btn = btns;
            d->prev_pov = pov;
            uint32_t ts32 = (uint32_t)timer_ms();
            uint32_t stride = (uint32_t)a2 ? (uint32_t)a2 : 16;
            if (stride > 16)
                stride = 16;
            unsigned n = ne < cap ? ne : cap;
            for (unsigned i = 0; i < n; i++) {
                uint8_t e[16];
                memset(e, 0, sizeof e);
                memcpy(e, &ev[i].ofs, 4);
                memcpy(e + 4, &ev[i].data, 4);
                memcpy(e + 8, &ts32, 4);
                uint32_t seq = ++st.dinput_seq;
                memcpy(e + 12, &seq, 4);
                u_write(a3 + (uint64_t)i * stride, e, stride);
            }
            u_write(a4, &n, 4);
            if (ne) {
                serial_write("win32: dinput gamepad data n=");
                serial_write_dec((uint64_t)ne);
                serial_write(" buttons=");
                serial_write_hex(btns);
                serial_write(" pov=");
                serial_write_signed((int64_t)pov);
                serial_write("\n");
            }
            return 0;
        }
        if (a3 == 0)
            return 0x80070057u;
        uint32_t cap = 0;
        u_read(a4, &cap, 4);
        int dx = 0, dy = 0;
        mouse_take_delta(&dx, &dy);
        /* Lot 11: the desktop routes the wheel of a Win32 program window to
         * its pid; take it here when the global wheel queue is empty. */
        int wh = mouse_take_wheel();
        if (wh == 0)
            wh = desktop_wheel_take((int)proc_current_pid());
        if (wh == 0) {
            wh = g_wh_pending;
            g_wh_pending = 0;
        }
        unsigned btn = (mouse_left() ? 1u : 0u) | (mouse_right() ? 2u : 0u) |
                       (mouse_middle() ? 4u : 0u);
        struct { uint32_t ofs; int32_t data; } ev[8];
        unsigned ne = 0;
        if (dx) { ev[ne].ofs = 0; ev[ne].data = dx; ne++; }
        if (dy) { ev[ne].ofs = 4; ev[ne].data = dy; ne++; }
        if (wh) { ev[ne].ofs = 8; ev[ne].data = wh * 120; ne++; }
        for (unsigned b = 0; b < 3; b++) {
            unsigned was = (d->prev_btn >> b) & 1, now = (btn >> b) & 1;
            if (was != now) {
                ev[ne].ofs = 12 + b;
                ev[ne].data = now ? 0x80 : 0;
                ne++;
            }
        }
        d->prev_btn = btn;
        uint32_t ts32 = (uint32_t)timer_ms();
        uint32_t stride = (uint32_t)a2 ? (uint32_t)a2 : 16;
        if (stride > 16)
            stride = 16;
        unsigned n = ne < cap ? ne : cap;
        for (unsigned i = 0; i < n; i++) {
            uint8_t e[16];
            memset(e, 0, sizeof e);
            memcpy(e, &ev[i].ofs, 4);
            memcpy(e + 4, &ev[i].data, 4);
            memcpy(e + 8, &ts32, 4);
            uint32_t seq = ++st.dinput_seq;
            memcpy(e + 12, &seq, 4);
            u_write(a3 + (uint64_t)i * stride, e, stride);
        }
        u_write(a4, &n, 4);
        if (ne) {
            serial_write("win32: dinput mouse data n=");
            serial_write_dec((uint64_t)ne);
            serial_write(" dx=");
            serial_write_signed((int64_t)dx);
            serial_write(" dy=");
            serial_write_signed((int64_t)dy);
            serial_write(" wheel=");
            serial_write_signed((int64_t)wh);
            serial_write(" btn=");
            serial_write_dec((uint64_t)btn);
            serial_write("\n");
        }
        return 0;
    }
    case WIN32_API_DInputDevice_GetDeviceInfo: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL || a2 == 0)
            return 0x80070057u;
        uint32_t cb = 0;
        u_read(a2, &cb, 4);
        uint8_t di[560];
        memset(di, 0, sizeof di);
        memcpy(di, &cb, 4);
        static const uint8_t gk[16] = { 0x61, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5,
            0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 };
        static const uint8_t gm[16] = { 0x60, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5,
            0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 };
        const uint8_t *gsel = d->kind == 1 ? gk :
                              d->kind == 2 ? gm : dinput_guid_joy;
        memcpy(di + 4, gsel, 16);
        memcpy(di + 20, gsel, 16);
        uint32_t dtype = d->kind == 1 ? 0x11u :
                         d->kind == 2 ? 0x12u : 0x14u;
        memcpy(di + 36, &dtype, 4);
        const char *nm = d->kind == 1 ? "Clavier" :
                         d->kind == 2 ? "Souris" : "Manette USB HID";
        dinput_put_wname(di + 40, nm, 260);
        dinput_put_wname(di + 300, nm, 260);
        if (cb > 560)
            cb = 560;
        if (cb >= 4)
            u_write(a2, di, cb);
        return 0;
    }
    case WIN32_API_DInputDevice_GetProperty:
        if (a3 != 0) {
            uint32_t sz = 0;
            if (u_read(a3, &sz, 4) && sz >= 20) {
                int32_t lo = 0, hi = 65535;
                u_write(a3 + 12, &lo, 4);
                u_write(a3 + 16, &hi, 4);
            }
        }
        return 0;
    case WIN32_API_DInputDevice_Acquire: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL)
            return 0x80070057u;
        d->acquired = 1;
        if (d->kind == 2)
            mouse_capture(1);
        serial_write("win32: dinput acquire ");
        serial_write(d->kind == 1 ? "kbd\n" : d->kind == 2 ? "mouse\n" :
                     "gamepad\n");
        return 0;
    }
    case WIN32_API_DInputDevice_Unacquire: {
        struct dinput_dev *d = dinput_dev_for(a1);
        if (d == NULL)
            return 0x80070057u;
        d->acquired = 0;
        if (d->kind == 2)
            mouse_capture(0);
        return 0;
    }
    case WIN32_API_DInputDevice_Poll:
        usbhid_poll();
        return 0;
    case WIN32_API_DInputDevice_SetDataFormat:
    case WIN32_API_DInputDevice_SetCooperativeLevel:
    case WIN32_API_DInputDevice_SetProperty:
    case WIN32_API_DInputDevice_EnumObjects:
    case WIN32_API_DInputDevice_GetObjectInfo:
        return 0;
    default:
        return 0;
    }
}

/* --- entry points ---------------------------------------------------- */
void win32_begin(const struct win32_run_info *info)
{
    if (st.raster != NULL) {
        kfree(st.raster);
        st.raster = NULL;
    }
    memset(&st, 0, sizeof st);
    wheap_clear();
    {
        const char *icwd = proc_getcwd();
        copy_str(st.cwd, sizeof st.cwd, icwd != NULL && icwd[0] != '\0' ? icwd : "/");
    }
    memset(threads, 0, sizeof threads);
    memset(&wsort, 0, sizeof wsort);
    ucrt_reset();
    ucrt_tm_out = 0;
    wt_fx_save(th_fx_default);
    th_cur = 0;
    th_next_tid = 2;
    th_started = 0;
    th_thunk_mapped = 0;
    wt_npages = 0;
    threads[0].used = 1;
    threads[0].state = WT_RUNNING;
    threads[0].tid = 1;
    threads[0].oid = wt_next_oid++;
    threads[0].handle = 1;
    threads[0].teb = PE_TEB_BASE;
    threads[0].tls_block = PE_TLS_BLOCK;
    threads[0].tls_array = PE_TLS_ARRAY;
    threads[0].stack_base = USER_STACK_TOP - USER_STACK_SIZE;
    threads[0].stack_top = USER_STACK_TOP;
    memcpy(threads[0].fx, th_fx_default, 512);
    threads[0].fx_valid = 1;
    st.active = 1;
    st.exe_base = info->exe_base;
    st.dll_base = info->dll_base;
    st.cmdline = info->cmdline;
    st.ret_stub = info->ret_stub;
    st.heap_next = PE_HEAP_BASE;
    st.heap_end = PE_HEAP_BASE + PE_HEAP_SIZE;
    st.last_win = -1;
    g_wh_pending = 0;
    valloc_reset();
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        st.wins[i].used = 0;
        st.wins[i].slot = -1;
    }
    st.uef = 0;
    st.nveh = 0;
    st.veh_next_id = 1;
}

static void gui_end(void);
void win32_end(void)
{
    gui_end();
    if (st.raster != NULL) {
        kfree(st.raster);
        st.raster = NULL;
    }
    for (unsigned i = 0; i < WIN32_MAX_FILE_HANDLES; i++) {
        if (st.files[i].used) {
            vfs_close(st.files[i].fd);
            st.files[i].used = 0;
        }
    }
    valloc_reset();
    for (unsigned i = 0; i < st.ndinput; i++)
        if (st.dinput[i].kind == 2 && st.dinput[i].acquired)
            mouse_capture(0);
    memset(threads, 0, sizeof threads);
    wt_free_pages();
    th_cur = -1;
    th_started = 0;
    st.cb_active = 0;
    seh_reset();
    /* v0.1.830: release this process's views, section handles and pipes.
     * The section registry is kernel-wide; an object is freed when its last
     * handle and last view are gone (named or anonymous). */
    for (int i = 0; i < st.sec_n; i++) {
        struct win32_section *sec = wsec_for_handle(st.sec_list[i]);
        if (sec != NULL && sec->handles > 0)
            sec->handles--;
    }
    st.sec_n = 0;
    for (unsigned i = 0; i < 8; i++) {
        if (!st.views[i].used)
            continue;
        struct win32_section *sec = &wsecs[st.views[i].sec];
        for (uint32_t k = 0; k < st.views[i].npages; k++)
            paging_unmap_page(st.views[i].va + (uint64_t)k * 4096);
        if (sec->views > 0)
            sec->views--;
        st.views[i].used = 0;
        if (sec->file_backed)
            wsec_flush_file(sec);
    }
    for (unsigned i = 0; i < WIN32_MAX_SECTIONS; i++)
        if (wsecs[i].used)
            wsec_free_if_idle(&wsecs[i]);
    for (unsigned i = 0; i < WIN32_MAX_PIPES; i++)
        if (wpipes[i].used)
            wpipe_free((int)i);
    /* v0.1.813: drop this process's references to sync objects. Unnamed
     * objects are freed; named ones stay for other processes. */
    for (int i = 0; i < st.ws_n; i++)
        ws_release(st.ws_list[i]);
    st.ws_n = 0;
    st.active = 0;
}

/* Timer tick: while several threads are alive, round-robin preempts the
 * running one so a compute loop cannot starve the others (v0.1.554). */
int win32_timer_preempt(struct syscall_frame *f)
{
    if (!st.active || !th_started || th_cur < 0 || (f->cs & 3) != 3)
        return 0;
    wt_wake_deadlines(timer_ticks());
    int c = th_cur;
    if (threads[c].state != WT_RUNNING)
        return 0;
    int n = wt_pick(c);
    if (n < 0)
        return 0;
    threads[c].ctx = *f;
    wt_fx_save(threads[c].fx);
    threads[c].fx_valid = 1;
    threads[c].state = WT_READY;
    th_cur = n;
    threads[n].state = WT_RUNNING;
    wt_wrmsr(0xC0000101u, threads[n].teb);
    wt_fx_load(threads[n].fx_valid ? threads[n].fx : th_fx_default);
    *f = threads[n].ctx;
    return 1;
}

/* --- basic SEH (v0.1.692) -------------------------------------------- */
/* The exception page at PE_EXC_BASE (mapped by pe_run.c) holds the x64
 * structures a Windows exception handler expects:
 *   0x000  EXCEPTION_RECORD   (0x98)
 *   0x100  CONTEXT            (0x4D0)
 *   0x600  EXCEPTION_POINTERS { ExceptionRecord*, ContextRecord* }
 *
 * Dispatch order is the Windows one: vectored handlers first, then the
 * language handler named by the faulting function's UNWIND_INFO (only
 * __C_specific_handler is understood: its scope table is walked here), then
 * the unhandled exception filter. Each handler runs in ring 3 as an upcall
 * whose return lands in win32_syscall_ret, which decides the next step. */
#define SEH_PAGE_EXR   (PE_EXC_BASE + 0x000ULL)
#define SEH_PAGE_CTX   (PE_EXC_BASE + 0x100ULL)
#define SEH_PAGE_PTRS  (PE_EXC_BASE + 0x600ULL)

struct seh_state {
    int active;
    struct syscall_frame frame;   /* the faulting frame, restored to resume */
    uint32_t vector;
    uint32_t code;
    uint64_t cr2, error_code;
    int sig;
    uint32_t exflags;             /* 1 = EXCEPTION_NONCONTINUABLE */
    uint32_t nparams;
    uint64_t info[15];
    unsigned veh_idx;
    /* frame-based __try/__except */
    int frame_done;
    int have_scopes;
    const uint8_t *scope_tbl;
    uint32_t scope_len;
    uint32_t scope_idx;
    uint32_t control_rva;
    uint64_t scope_base;          /* v0.1.873: module owning the scope table */
    uint64_t catch_base;          /* v0.1.873: module of the catching frame */
    uint32_t pending_target;
    uint32_t pending_begin, pending_end;
    uint64_t establisher;
    int uef_done;
    /* v0.1.702: __finally runs and RtlUnwind/RtlUnwindEx chain walking */
    int unw_kind;                 /* 0 = none, 1 = RtlUnwind chain, 2 = finallys before __except */
    uint64_t unw_frame, unw_ip;   /* target: establisher frame and resume IP */
    uint64_t unw_val;             /* RAX on resume (RtlUnwindEx ReturnValue) */
    uint64_t unw_rip;             /* current frame: control PC and registers */
    uint64_t unw_rsp;
    uint64_t unw_regs[16];
    uint64_t unw_fin[16];         /* finally targets of the current frame */
    unsigned unw_nfin, unw_fin_i;
    int unw_fin_ready;
    uint32_t ex_begin, ex_end;    /* catching __except scope range (kind 2) */
    /* v0.1.709: search in caller frames and catch there */
    uint64_t disp_rip;            /* frame currently searched */
    uint64_t disp_regs[16];       /* its register set (RSP at [4]) */
    int disp_depth;               /* how many callers were climbed */
    int filter_outer;             /* scope table belongs to a caller frame */
    int catch_pending;            /* kind 1 job lands in an outer __except */
    int catch_fin_ready;
    uint64_t catch_fin[16];
    unsigned catch_nfin, catch_fin_i;
    uint32_t catch_control, catch_begin, catch_end;
    const uint8_t *catch_tbl;
    uint32_t catch_len;
    /* v0.1.716: RtlUnwindEx called from inside a filter upcall. The walk
     * runs the __finally of the frames left behind, writes the landing
     * context into the CONTEXT page, and gives control back to the filter
     * (RtlUnwindEx returns 0 there); the filter then answers
     * CONTINUE_EXECUTION and that staged context is applied. */
    int filter_unwind;            /* kind 1 job owned by a filter upcall */
    int filter_unwound;           /* walk done, CONTEXT staged for the filter */
    struct syscall_frame filter_saved;  /* fault frame saved by filter upcall */
    struct syscall_frame filter_api;    /* the filter's RtlUnwindEx call frame */
    /* v0.1.868: vectored continue handlers (AddVectoredContinueHandler) */
    unsigned vch_idx;
};
static struct seh_state seh;

static void seh_reset(void)
{
    memset(&seh, 0, sizeof seh);
}

static uint64_t seh_get64(const uint8_t *p, uint32_t off)
{
    uint64_t v;
    memcpy(&v, p + off, 8);
    return v;
}

static void seh_put64(uint8_t *p, uint32_t off, uint64_t v)
{
    memcpy(p + off, &v, 8);
}

static void seh_wr32(uint64_t va, uint32_t v)
{
    u_write(va, &v, 4);
}

static uint64_t seh_frame_reg(const struct syscall_frame *f, unsigned reg)
{
    switch (reg) {
    case 0:  return f->rax;
    case 1:  return f->rcx;
    case 2:  return f->rdx;
    case 3:  return f->rbx;
    case 4:  return f->user_rsp;
    case 5:  return f->rbp;
    case 6:  return f->rsi;
    case 7:  return f->rdi;
    case 8:  return f->r8;
    case 9:  return f->r9;
    case 10: return f->r10;
    case 11: return f->r11;
    case 12: return f->r12;
    case 13: return f->r13;
    case 14: return f->r14;
    case 15: return f->r15;
    default: return 0;
    }
}

/* Fill the user page with EXCEPTION_RECORD, CONTEXT and EXCEPTION_POINTERS. */
static void seh_build_page(const struct syscall_frame *f)
{
    uint8_t exr[SEH_EXR_SIZE];
    uint8_t ctx[SEH_CTX_SIZE];
    memset(exr, 0, sizeof exr);
    memset(ctx, 0, sizeof ctx);

    uint32_t code = seh.code;
    uint32_t exflags = seh.exflags;
    uint64_t addr = f->rip;
    uint32_t nparams = seh.nparams;
    if (nparams > 15)
        nparams = 15;
    memcpy(exr + SEH_EXR_CODE, &code, 4);
    memcpy(exr + SEH_EXR_FLAGS, &exflags, 4);
    seh_put64(exr, SEH_EXR_ADDR, addr);
    memcpy(exr + SEH_EXR_NPARAMS, &nparams, 4);
    for (unsigned i = 0; i < nparams; i++)
        seh_put64(exr, SEH_EXR_INFO + 8 * i, seh.info[i]);

    uint32_t flags = SEH_CTX_ALL;
    uint32_t mxcsr = 0x1F80;
    uint32_t eflags = (uint32_t)(f->rflags | 0x202);
    uint16_t cs = (uint16_t)f->cs;
    memcpy(ctx + SEH_CTX_FLAGS, &flags, 4);
    memcpy(ctx + SEH_CTX_MXCSR, &mxcsr, 4);
    memcpy(ctx + SEH_CTX_SEGCS, &cs, 2);
    memcpy(ctx + SEH_CTX_EFLAFS, &eflags, 4);
    seh_put64(ctx, SEH_CTX_RAX, f->rax);
    seh_put64(ctx, SEH_CTX_RCX, f->rcx);
    seh_put64(ctx, SEH_CTX_RDX, f->rdx);
    seh_put64(ctx, SEH_CTX_RBX, f->rbx);
    seh_put64(ctx, SEH_CTX_RSP, f->user_rsp);
    seh_put64(ctx, SEH_CTX_RBP, f->rbp);
    seh_put64(ctx, SEH_CTX_RSI, f->rsi);
    seh_put64(ctx, SEH_CTX_RDI, f->rdi);
    seh_put64(ctx, SEH_CTX_R8,  f->r8);
    seh_put64(ctx, SEH_CTX_R9,  f->r9);
    seh_put64(ctx, SEH_CTX_R10, f->r10);
    seh_put64(ctx, SEH_CTX_R11, f->r11);
    seh_put64(ctx, SEH_CTX_R12, f->r12);
    seh_put64(ctx, SEH_CTX_R13, f->r13);
    seh_put64(ctx, SEH_CTX_R14, f->r14);
    seh_put64(ctx, SEH_CTX_R15, f->r15);
    seh_put64(ctx, SEH_CTX_RIP, f->rip);

    u_write(SEH_PAGE_EXR, exr, sizeof exr);
    u_write(SEH_PAGE_CTX, ctx, sizeof ctx);
    uint8_t ptrs[SEH_PTRS_SIZE];
    seh_put64(ptrs, 0, SEH_PAGE_EXR);
    seh_put64(ptrs, 8, SEH_PAGE_CTX);
    u_write(SEH_PAGE_PTRS, ptrs, sizeof ptrs);
}

/* Copy the (possibly handler-modified) CONTEXT back into the syscall frame the
 * stub's iretq resumes. Returns 0 when the handler left an unusable RIP/RSP. */
static int seh_apply_context(struct syscall_frame *f)
{
    uint8_t ctx[SEH_CTX_SIZE];
    if (!u_read(SEH_PAGE_CTX, ctx, sizeof ctx))
        return 0;
    uint64_t rip = seh_get64(ctx, SEH_CTX_RIP);
    uint64_t rsp = seh_get64(ctx, SEH_CTX_RSP);
    if (rip < USER_BASE || rip >= USER_ADDR_LIMIT)
        return 0;
    if (rsp < USER_BASE || rsp >= USER_ADDR_LIMIT)
        return 0;
    uint32_t eflags = 0;
    memcpy(&eflags, ctx + SEH_CTX_EFLAFS, 4);
    f->rip = rip;
    f->user_rsp = rsp;
    f->rflags = (uint64_t)(eflags | 0x202);
    f->rax = seh_get64(ctx, SEH_CTX_RAX);
    f->rcx = seh_get64(ctx, SEH_CTX_RCX);
    f->rdx = seh_get64(ctx, SEH_CTX_RDX);
    f->rbx = seh_get64(ctx, SEH_CTX_RBX);
    f->rbp = seh_get64(ctx, SEH_CTX_RBP);
    f->rsi = seh_get64(ctx, SEH_CTX_RSI);
    f->rdi = seh_get64(ctx, SEH_CTX_RDI);
    f->r8  = seh_get64(ctx, SEH_CTX_R8);
    f->r9  = seh_get64(ctx, SEH_CTX_R9);
    f->r10 = seh_get64(ctx, SEH_CTX_R10);
    f->r11 = seh_get64(ctx, SEH_CTX_R11);
    f->r12 = seh_get64(ctx, SEH_CTX_R12);
    f->r13 = seh_get64(ctx, SEH_CTX_R13);
    f->r14 = seh_get64(ctx, SEH_CTX_R14);
    f->r15 = seh_get64(ctx, SEH_CTX_R15);
    return 1;
}

/* Write a register set + landing RIP/RSP/RAX into the CONTEXT page the
 * filter sees (v0.1.716, RtlUnwindEx from a filter). */
static void seh_stage_ctx(const uint64_t r[16], uint64_t rip, uint64_t rsp,
                          uint64_t rax)
{
    static const uint32_t off[16] = {
        SEH_CTX_RAX, SEH_CTX_RCX, SEH_CTX_RDX, SEH_CTX_RBX,
        SEH_CTX_RSP, SEH_CTX_RBP, SEH_CTX_RSI, SEH_CTX_RDI,
        SEH_CTX_R8, SEH_CTX_R9, SEH_CTX_R10, SEH_CTX_R11,
        SEH_CTX_R12, SEH_CTX_R13, SEH_CTX_R14, SEH_CTX_R15
    };
    uint8_t ctx[SEH_CTX_SIZE];
    if (!u_read(SEH_PAGE_CTX, ctx, sizeof ctx))
        return;
    for (unsigned i = 0; i < 16; i++)
        seh_put64(ctx, off[i], r[i]);
    seh_put64(ctx, SEH_CTX_RSP, rsp);
    seh_put64(ctx, SEH_CTX_RAX, rax);
    seh_put64(ctx, SEH_CTX_RIP, rip);
    u_write(SEH_PAGE_CTX, ctx, sizeof ctx);
}

/* Is the function's language handler our __C_specific_handler stub? Real
 * compilers reach it either directly or through a jmp [rip+disp] thunk whose
 * slot the loader filled with the WIN32.DLL stub address. */
static int seh_handler_is_cspecific(uint64_t href, uint64_t cstub,
                                    uint64_t base, uint32_t image_size)
{
    if (href == cstub)
        return 1;
    if (href < base || href + 6 > base + image_size)
        return 0;
    const uint8_t *p = (const uint8_t *)(uintptr_t)href;
    if (p[0] == 0xFF && p[1] == 0x25) {
        int32_t d = (int32_t)seh_le32(p + 2);
        uint64_t slot = href + 6 + (uint64_t)(int64_t)d;
        uint64_t target = 0;
        if (!u_read(slot, &target, 8))
            return 0;
        return target == cstub;
    }
    if (p[0] == 0xE9) {
        int32_t d = (int32_t)seh_le32(p + 1);
        return href + 5 + (uint64_t)(int64_t)d == cstub;
    }
    if (p[0] == 0x48 && p[1] == 0xB8 && href + 12 <= base + image_size) {
        uint64_t imm = seh_get64(p, 2);
        return imm == cstub;
    }
    return 0;
}

/* Parse the exe's .pdata/.xdata for an image address. Fills the control RVA,
 * the RUNTIME_FUNCTION start, the image size and the decoded UNWIND_INFO.
 * Returns 1 when the address has a well-formed entry. */
static int seh_image_lookup(uint64_t rip, uint32_t *control_rva, uint32_t *begin_rva,
                            struct seh_unwind_info *ui_out, uint32_t *image_size_out,
                            uint64_t *base_out)
{
    if (rip < USER_BASE || rip >= USER_ADDR_LIMIT)
        return 0;
    uint64_t mbase = 0;
    uint32_t msize = 0;
    if (!pe_module_for_addr(rip, &mbase, &msize))
        return 0;
    if (rip - mbase < 0x1000)
        return 0;
    uint32_t control = (uint32_t)(rip - mbase);
    uint8_t *img = (uint8_t *)(uintptr_t)mbase;
    uint32_t lfanew = seh_le32(img + 0x3C);
    if (lfanew < 0x40 || lfanew > 0x1000)
        return 0;
    uint32_t opt = lfanew + 24;
    uint32_t nrva = seh_le32(img + opt + 108);
    uint32_t image_size = seh_le32(img + opt + 56);
    if (nrva <= 3 || image_size < 0x1000 || image_size > msize + 0x10000)
        return 0;
    uint32_t pd_rva = seh_le32(img + opt + 112 + 3 * 8);
    uint32_t pd_size = seh_le32(img + opt + 112 + 3 * 8 + 4);
    if (pd_rva == 0 || pd_size < 12 || (uint64_t)pd_rva + pd_size > image_size)
        return 0;
    uint32_t begin = 0, end = 0, unw = 0;
    if (!seh_find_runtime(img + pd_rva, pd_size, control, &begin, &end, &unw))
        return 0;
    (void)end;
    if (unw == 0 || unw >= image_size)
        return 0;
    if (!seh_parse_unwind(img + unw, image_size - unw, ui_out))
        return 0;
    if (control_rva) *control_rva = control;
    if (begin_rva) *begin_rva = begin;
    if (image_size_out) *image_size_out = image_size;
    if (base_out) *base_out = mbase;
    return 1;
}

/* Is this function's language handler our __C_specific_handler stub? */
static int seh_ui_cspecific(const struct seh_unwind_info *ui, uint32_t image_size,
                            uint64_t module_base)
{
    if (!(ui->flags & SEH_UNW_EHANDLER) || ui->handler_rva == 0)
        return 0;
    uint64_t cstub = pe_get_proc(st.dll_base, "__C_specific_handler", 0);
    if (cstub == 0)
        return 0;
    return seh_handler_is_cspecific(module_base + ui->handler_rva, cstub,
                                    module_base, image_size);
}

/* Parse the exe's .pdata/.xdata for the faulting RIP. Only an EHANDLER entry
 * whose handler is __C_specific_handler is usable: its scope table gives the
 * filters and jump targets. */
static void seh_lookup_frame(void)
{
    uint32_t begin = 0, control = 0, image_size = 0;
    uint64_t mbase = 0;
    struct seh_unwind_info ui_val;
    if (!seh_image_lookup(seh.frame.rip, &control, &begin, &ui_val, &image_size,
                          &mbase))
        return;
    seh.control_rva = control;
    if (!seh_ui_cspecific(&ui_val, image_size, mbase))
        return;
    seh.scope_base = mbase;
    uint64_t freereg = seh_frame_reg(&seh.frame, ui_val.frame_reg);
    uint64_t establisher = 0;
    if (!seh_establisher(&ui_val, seh.control_rva, begin, seh.frame.user_rsp,
                         freereg, &establisher)) {
        serial_write("win32: seh unwind unsupported rip=");
        serial_write_hex(seh.frame.rip);
        serial_write("\n");
        return;
    }
    seh.establisher = establisher;
    seh.scope_tbl = ui_val.handler_data;
    seh.scope_len = ui_val.handler_data_size;
    seh.have_scopes = 1;
    serial_write("win32: seh pdata hit rip=");
    serial_write_hex(seh.frame.rip);
    serial_write(" establisher=");
    serial_write_hex(establisher);
    serial_write("\n");
}

/* --- v0.1.702: frame unwinding, __finally and RtlUnwind ---------------- */
/* Frame register file indexed by x64 register number (same order as
 * seh_frame_reg); index 4 is RSP. */
static void seh_regs_load(const struct syscall_frame *f, uint64_t r[16])
{
    r[0] = f->rax;  r[1] = f->rcx;  r[2] = f->rdx;  r[3] = f->rbx;
    r[4] = f->user_rsp; r[5] = f->rbp; r[6] = f->rsi; r[7] = f->rdi;
    r[8] = f->r8;   r[9] = f->r9;   r[10] = f->r10; r[11] = f->r11;
    r[12] = f->r12; r[13] = f->r13; r[14] = f->r14; r[15] = f->r15;
}

static void seh_regs_store(struct syscall_frame *f, const uint64_t r[16])
{
    f->rax = r[0];  f->rcx = r[1];  f->rdx = r[2];  f->rbx = r[3];
    f->user_rsp = r[4]; f->rbp = r[5]; f->rsi = r[6]; f->rdi = r[7];
    f->r8 = r[8];   f->r9 = r[9];   f->r10 = r[10]; f->r11 = r[11];
    f->r12 = r[12]; f->r13 = r[13]; f->r14 = r[14]; f->r15 = r[15];
}

/* Establisher frame of a frame described by its UNWIND_INFO and register set. */
static int seh_frame_establisher(const struct seh_unwind_info *ui,
                                 uint32_t control_rva, uint32_t begin_rva,
                                 const uint64_t regs[16], uint64_t *est)
{
    uint64_t fr = (ui->frame_reg != 0 && ui->frame_reg <= 15)
                  ? regs[ui->frame_reg] : 0;
    return seh_establisher(ui, control_rva, begin_rva, regs[4], fr, est);
}

/* Virtual unwind of one frame: undo the prologue in `regs` (RSP, nonvolatile
 * registers restored from their save slots), read the return address and set
 * *caller_rip; regs[4] becomes the caller's RSP. Returns 0 on an op this
 * runtime does not decode or an unreadable stack slot. */
static int seh_frame_step(const struct seh_unwind_info *ui, uint64_t regs[16],
                          uint64_t *caller_rip)
{
    uint64_t rsp = regs[4];
    unsigned i = 0;
    while (i < ui->ncodes) {
        const uint8_t *c = ui->codes + i * 2;
        uint8_t op = (uint8_t)(c[1] & 0xF);
        uint8_t info = (uint8_t)(c[1] >> 4);
        unsigned slots = 1;
        switch (op) {
        case SEH_UWOP_PUSH_NONVOL: {
            uint64_t v = 0;
            if (info > 15 || !u_read(rsp, &v, 8))
                return 0;
            regs[info] = v;
            rsp += 8;
            break;
        }
        case SEH_UWOP_ALLOC_LARGE:
            if (info == 0) {
                slots = 2;
                if (i + slots > ui->ncodes) return 0;
                rsp += (uint64_t)seh_le16(c + 2) * 8u;
            } else if (info == 1) {
                slots = 3;
                if (i + slots > ui->ncodes) return 0;
                rsp += (uint64_t)seh_le16(c + 2) |
                       ((uint64_t)seh_le16(c + 4) << 16);
            } else {
                return 0;
            }
            break;
        case SEH_UWOP_ALLOC_SMALL:
            rsp += (uint64_t)info * 8u + 8u;
            break;
        case SEH_UWOP_SET_FPREG:
            if (ui->frame_reg == 0 || ui->frame_reg > 15)
                return 0;
            rsp = regs[ui->frame_reg] - (uint64_t)ui->frame_off * 16u;
            break;
        case SEH_UWOP_SAVE_NONVOL: {
            slots = 2;
            if (i + slots > ui->ncodes) return 0;
            uint64_t v = 0;
            uint32_t off = (uint32_t)seh_le16(c + 2) * 8u;
            if (info > 15 || !u_read(rsp + off, &v, 8)) return 0;
            regs[info] = v;
            break;
        }
        case SEH_UWOP_SAVE_NONVOL_FAR: {
            slots = 3;
            if (i + slots > ui->ncodes) return 0;
            uint64_t v = 0;
            uint32_t off = (uint32_t)seh_le16(c + 2) |
                           ((uint32_t)seh_le16(c + 4) << 16);
            if (info > 15 || !u_read(rsp + off, &v, 8)) return 0;
            regs[info] = v;
            break;
        }
        case SEH_UWOP_SAVE_XMM128:
            slots = 2;
            if (i + slots > ui->ncodes) return 0;
            break;
        case SEH_UWOP_SAVE_XMM128_FAR:
            slots = 3;
            if (i + slots > ui->ncodes) return 0;
            break;
        default:
            return 0;               /* EPILOG, SPARE, MACHFRAME, unknown */
        }
        i += slots;
    }
    uint64_t ret = 0;
    if (!u_read(rsp, &ret, 8) || ret < USER_BASE || ret >= USER_ADDR_LIMIT)
        return 0;
    regs[4] = rsp + 8;
    *caller_rip = ret;
    return 1;
}

/* Collect the __finally targets (Filter == 0) of a scope table that cover
 * `control_rva`; with use_outer, only the records strictly inside
 * [outer_begin, outer_end). Sorted innermost first (smallest range first). */
static unsigned seh_collect_finally(const uint8_t *tbl, uint32_t len,
                                    uint32_t control_rva,
                                    uint32_t outer_begin, uint32_t outer_end,
                                    int use_outer, uint64_t module_base,
                                    uint64_t out[16])
{
    uint64_t sz[16];
    unsigned n = 0;
    for (unsigned idx = 0; idx < 64 && n < 16; idx++) {
        uint32_t f_rva = 0, t_rva = 0, b = 0, e = 0;
        if (!seh_scope_record(tbl, len, control_rva, idx, &f_rva, &t_rva, &b, &e))
            break;
        if (f_rva != 0 || t_rva == 0)
            continue;
        if (use_outer && !seh_range_inside(b, e, outer_begin, outer_end))
            continue;
        out[n] = module_base + t_rva;
        sz[n] = (uint64_t)(e - b);
        n++;
    }
    for (unsigned i = 1; i < n; i++) {
        uint64_t t = out[i], s = sz[i];
        unsigned j = i;
        while (j > 0 && sz[j - 1] > s) {
            out[j] = out[j - 1];
            sz[j] = sz[j - 1];
            j--;
        }
        out[j] = t;
        sz[j] = s;
    }
    return n;
}

/* An unwind walk hit a frame or record this runtime cannot follow: report it
 * like an unhandled exception (STATUS_UNWIND) so the program ends cleanly. */
static void seh_unwind_fail(uint64_t rip)
{
    serial_write("win32: seh unwind failed rip=");
    serial_write_hex(rip);
    serial_write("\n");
    seh_regs_store(&seh.frame, seh.unw_regs);
    seh.frame.rip = rip;
    seh.code = 0xC0000027u;         /* STATUS_UNWIND */
    seh.sig = SEH_SIGSEGV;
    seh.vector = 0;
    seh.cr2 = 0;
    seh.unw_kind = 0;
    seh.active = 0;
    st.cb_active = 0;
    proc_fault_exit(&seh.frame, seh.sig, seh.cr2, (int)seh.vector);
}

/* Run the active unwind job. Returns 1 when `f` was rewritten for a __finally
 * upcall (CB_SEH_FINALLY); 0 when the job is over and `f` holds the frame to
 * resume. */
static int seh_unwind_step(struct syscall_frame *f)
{
    for (;;) {
        if (seh.unw_kind == 1) {
            uint32_t control = 0, begin = 0, image_size = 0;
            uint64_t mbase = 0;
            struct seh_unwind_info ui;
            if (!seh_image_lookup(seh.unw_rip, &control, &begin, &ui, &image_size,
                                  &mbase)) {
                seh_unwind_fail(seh.unw_rip);
                return 0;
            }
            uint64_t est = 0;
            if (!seh_frame_establisher(&ui, control, begin, seh.unw_regs, &est)) {
                seh_unwind_fail(seh.unw_rip);
                return 0;
            }
            if (est == seh.unw_frame) {
                if (seh.filter_unwind) {
                    /* v0.1.716: RtlUnwindEx called from a filter. Stage the
                     * landing context for the filter, then give control back
                     * to it (RtlUnwindEx returns 0). The finallys of the
                     * frames left behind ran once, before this point. */
                    seh_stage_ctx(seh.unw_regs, seh.unw_ip, seh.unw_frame,
                                  seh.unw_val);
                    uint64_t done_frame = seh.unw_frame, done_ip = seh.unw_ip;
                    *f = seh.filter_api;
                    f->rax = 0;
                    st.cb_saved = seh.filter_saved;
                    st.cb_kind = CB_SEH_FILTER;
                    st.cb_active = 1;
                    seh.filter_unwind = 0;
                    seh.filter_unwound = 1;
                    seh.unw_kind = 0;
                    serial_write("win32: RtlUnwindEx filter done frame=");
                    serial_write_hex(done_frame);
                    serial_write(" ip=");
                    serial_write_hex(done_ip);
                    serial_write("\n");
                    return 0;
                }
                if (seh.catch_pending) {
                    /* v0.1.709: caught in this caller frame. Run the
                     * __finally scopes nested inside the catching __except
                     * scope, then jump to its JumpTarget with the catching
                     * frame's registers and RSP = its establisher. */
                    if (!seh.catch_fin_ready) {
                        seh.catch_fin_ready = 1;
                        seh.catch_fin_i = 0;
                        seh.catch_nfin = seh_collect_finally(seh.catch_tbl,
                                                             seh.catch_len,
                                                             seh.catch_control,
                                                             seh.catch_begin,
                                                             seh.catch_end, 1,
                                                             seh.catch_base,
                                                             seh.catch_fin);
                    }
                    if (seh.catch_fin_i < seh.catch_nfin) {
                        uint64_t ft = seh.catch_fin[seh.catch_fin_i++];
                        if (prepare_upcall(f, ft, 0, 0, 0, 0, CB_SEH_FINALLY)) {
                            serial_write("win32: seh finally call ");
                            serial_write_hex(ft);
                            serial_write("\n");
                            return 1;
                        }
                    }
                    seh_regs_store(f, seh.unw_regs);
                    f->rip = seh.unw_ip;
                    f->user_rsp = seh.unw_frame;
                    f->rflags |= 0x202;
                    f->rax = seh.unw_val;
                    seh.active = 0;
                    seh.unw_kind = 0;
                    seh.catch_pending = 0;
                    serial_write("win32: seh except outer rip=");
                    serial_write_hex(seh.frame.rip);
                    serial_write(" -> ");
                    serial_write_hex(f->rip);
                    serial_write(" rsp=");
                    serial_write_hex(f->user_rsp);
                    serial_write("\n");
                    return 0;
                }
                /* Target frame reached: resume at TargetIp in it. Its own
                 * __finally scopes are not run by the walk: the target code
                 * is in charge of them, like a compiler-generated except
                 * funclet. */
                seh_regs_store(f, seh.unw_regs);
                f->rip = seh.unw_ip;
                f->user_rsp = seh.unw_frame;
                f->rflags |= 0x202;
                f->rax = seh.unw_val;
                seh.active = 0;
                seh.unw_kind = 0;
                serial_write("win32: seh unwind done rip=");
                serial_write_hex(f->rip);
                serial_write(" rsp=");
                serial_write_hex(f->user_rsp);
                serial_write(" rax=");
                serial_write_hex(f->rax);
                serial_write("\n");
                return 0;
            }
            if (!seh.unw_fin_ready) {
                seh.unw_nfin = 0;
                seh.unw_fin_i = 0;
                if (seh_ui_cspecific(&ui, image_size, mbase))
                    seh.unw_nfin = seh_collect_finally(ui.handler_data,
                                                       ui.handler_data_size,
                                                       control, 0, 0, 0, mbase,
                                                       seh.unw_fin);
                seh.unw_fin_ready = 1;
                serial_write("win32: seh unwind frame rip=");
                serial_write_hex(seh.unw_rip);
                serial_write(" est=");
                serial_write_hex(est);
                serial_write(" finallys=");
                serial_write_dec(seh.unw_nfin);
                serial_write("\n");
            }
            if (seh.unw_fin_i < seh.unw_nfin) {
                uint64_t target = seh.unw_fin[seh.unw_fin_i++];
                if (prepare_upcall(f, target, 0, 0, 0, 0, CB_SEH_FINALLY)) {
                    serial_write("win32: seh finally call ");
                    serial_write_hex(target);
                    serial_write("\n");
                    return 1;
                }
            }
            /* Leave this frame: restore its caller context. */
            uint64_t caller = 0;
            if (!seh_frame_step(&ui, seh.unw_regs, &caller)) {
                seh_unwind_fail(seh.unw_rip);
                return 0;
            }
            seh.unw_rip = caller;
            seh.unw_fin_ready = 0;
            continue;
        }
        if (seh.unw_kind == 2) {
            /* EXCEPTION_EXECUTE_HANDLER: run the __finally scopes nested in
             * the catching __except scope, then jump to its target. */
            if (!seh.unw_fin_ready) {
                seh.unw_fin_ready = 1;
                seh.unw_fin_i = 0;
                seh.unw_nfin = seh_collect_finally(seh.scope_tbl, seh.scope_len,
                                                   seh.control_rva,
                                                   seh.ex_begin, seh.ex_end, 1,
                                                   seh.scope_base,
                                                   seh.unw_fin);
            }
            if (seh.unw_fin_i < seh.unw_nfin) {
                uint64_t target = seh.unw_fin[seh.unw_fin_i++];
                if (prepare_upcall(f, target, 0, 0, 0, 0, CB_SEH_FINALLY)) {
                    serial_write("win32: seh finally call ");
                    serial_write_hex(target);
                    serial_write("\n");
                    return 1;
                }
            }
            uint64_t target = seh.scope_base + seh.pending_target;
            seh_wr32(SEH_PAGE_CTX + SEH_CTX_RIP, (uint32_t)target);
            seh_wr32(SEH_PAGE_CTX + SEH_CTX_RIP + 4, (uint32_t)(target >> 32));
            seh_wr32(SEH_PAGE_CTX + SEH_CTX_RSP, (uint32_t)seh.establisher);
            seh_wr32(SEH_PAGE_CTX + SEH_CTX_RSP + 4,
                     (uint32_t)(seh.establisher >> 32));
            if (seh_apply_context(f)) {
                serial_write("win32: seh except rip=");
                serial_write_hex(seh.frame.rip);
                serial_write(" -> ");
                serial_write_hex(f->rip);
                serial_write(" rsp=");
                serial_write_hex(f->user_rsp);
                serial_write("\n");
                seh.active = 0;
                seh.unw_kind = 0;
                seh.unw_fin_ready = 0;
                return 0;
            }
            serial_write("win32: seh except target refused\n");
            seh.active = 0;
            seh.unw_kind = 0;
            seh.unw_fin_ready = 0;
            return 0;
        }
        return 0;
    }
}

/* RtlUnwind(TargetFrame, TargetIp, ExceptionRecord, ReturnValue) and
 * RtlUnwindEx(..., ContextRecord, HistoryTable): walk the frames from the
 * caller of the API up to TargetFrame, run every __finally scope of the
 * frames left behind, then resume at TargetIp with RSP = TargetFrame and
 * RAX = ReturnValue. ContextRecord and the exception record are accepted but
 * not interpreted. Return 0 when the request is refused (bad target); a
 * successful unwind never returns to the caller. */
static int64_t seh_rtl_unwind(struct syscall_frame *f, uint64_t target_frame,
                              uint64_t target_ip, uint64_t exc_rec,
                              uint64_t retval, int is_ex, int *upcalled)
{
    (void)exc_rec;
    if (!st.active || f == 0 || (f->cs & 3) != 3) {
        serial_write("win32: RtlUnwind ignored\n");
        return 0;
    }
    if (st.cb_active) {
        /* v0.1.716: RtlUnwindEx called from a filter upcall. The walk starts
         * at the faulting frame, runs the __finally of every frame left
         * behind, and stages the landing context into the CONTEXT page;
         * RtlUnwindEx then returns 0 to the filter, which answers
         * CONTINUE_EXECUTION to resume on that context. */
        if (st.cb_kind == CB_SEH_FILTER && is_ex && seh.active &&
            !seh.filter_unwind && !seh.filter_unwound && !seh.catch_pending &&
            seh.unw_kind == 0 && target_frame >= USER_BASE &&
            target_frame < USER_ADDR_LIMIT && target_ip >= USER_BASE &&
            target_ip < USER_ADDR_LIMIT) {
            seh.filter_saved = st.cb_saved;
            seh.filter_api = *f;
            seh.filter_unwind = 1;
            seh.unw_kind = 1;
            seh.unw_frame = target_frame;
            seh.unw_ip = target_ip;
            seh.unw_val = retval;
            seh.unw_rip = seh.frame.rip;
            seh_regs_load(&seh.frame, seh.unw_regs);
            seh.unw_rsp = seh.frame.user_rsp;
            seh.unw_regs[4] = seh.unw_rsp;
            seh.unw_fin_ready = 0;
            seh.unw_nfin = 0;
            seh.unw_fin_i = 0;
            serial_write("win32: RtlUnwindEx in filter frame=");
            serial_write_hex(target_frame);
            serial_write(" ip=");
            serial_write_hex(target_ip);
            serial_write(" val=");
            serial_write_hex(retval);
            serial_write("\n");
            if (seh_unwind_step(f)) {
                *upcalled = 1;
                return (int64_t)f->rax;
            }
            return 0;
        }
        serial_write("win32: RtlUnwind ignored\n");
        return 0;
    }
    uint64_t ret = 0;
    if (!u_read(f->user_rsp, &ret, 8) || ret < USER_BASE || ret >= USER_ADDR_LIMIT ||
        target_frame < USER_BASE || target_frame >= USER_ADDR_LIMIT ||
        target_ip < USER_BASE || target_ip >= USER_ADDR_LIMIT) {
        serial_write("win32: RtlUnwind bad frame=0x");
        serial_write_hex(target_frame);
        serial_write(" ip=0x");
        serial_write_hex(target_ip);
        serial_write("\n");
        return 0;
    }
    seh_reset();
    seh.active = 1;
    seh.frame = *f;
    seh.code = 0xC0000027u;         /* STATUS_UNWIND if the walk fails */
    seh.sig = SEH_SIGSEGV;
    seh.unw_kind = 1;
    seh.unw_frame = target_frame;
    seh.unw_ip = target_ip;
    seh.unw_val = retval;
    seh.unw_rip = ret;
    seh.unw_rsp = f->user_rsp + 8;
    seh_regs_load(f, seh.unw_regs);
    seh.unw_regs[4] = seh.unw_rsp;
    seh.unw_regs[0] = retval;
    serial_write(is_ex ? "win32: RtlUnwindEx frame=" : "win32: RtlUnwind frame=");
    serial_write_hex(target_frame);
    serial_write(" ip=");
    serial_write_hex(target_ip);
    serial_write(" val=");
    serial_write_hex(retval);
    serial_write("\n");
    if (seh_unwind_step(f)) {
        *upcalled = 1;
        return (int64_t)f->rax;
    }
    return (int64_t)f->rax;
}

/* v0.1.709: leave the frame being searched by virtually unwinding one
 * level (the same RtlLookupFunctionEntry + .pdata/.xdata decoding the
 * unwinder uses), then open the caller's __C_specific_handler scope table
 * for the next round. Returns 0 when no caller can be examined any more. */
static int seh_walk_outer(void)
{
    uint32_t control = 0, begin = 0, image_size = 0;
    uint64_t mbase = 0;
    struct seh_unwind_info ui;
    if (!seh_image_lookup(seh.disp_rip, &control, &begin, &ui, &image_size,
                          &mbase)) {
        serial_write("win32: seh walk stop rip=");
        serial_write_hex(seh.disp_rip);
        serial_write("\n");
        return 0;
    }
    uint64_t caller = 0;
    if (!seh_frame_step(&ui, seh.disp_regs, &caller)) {
        serial_write("win32: seh walk stop unsupported rip=");
        serial_write_hex(seh.disp_rip);
        serial_write("\n");
        return 0;
    }
    seh.disp_rip = caller;
    seh.disp_depth++;
    seh.have_scopes = 0;
    seh.scope_idx = 0;
    serial_write("win32: seh walk caller rip=");
    serial_write_hex(caller);
    serial_write(" rsp=");
    serial_write_hex(seh.disp_regs[4]);
    serial_write("\n");
    if (!seh_image_lookup(caller, &control, &begin, &ui, &image_size, &mbase)) {
        serial_write("win32: seh walk stop no pdata rip=");
        serial_write_hex(caller);
        serial_write("\n");
        return 0;
    }
    if (!seh_ui_cspecific(&ui, image_size, mbase)) {
        serial_write("win32: seh walk no handler rip=");
        serial_write_hex(caller);
        serial_write("\n");
        return 1;
    }
    uint64_t est = 0;
    if (!seh_frame_establisher(&ui, control, begin, seh.disp_regs, &est)) {
        serial_write("win32: seh walk unsupported rip=");
        serial_write_hex(caller);
        serial_write("\n");
        return 1;
    }
    seh.control_rva = control;
    seh.establisher = est;
    seh.scope_tbl = ui.handler_data;
    seh.scope_len = ui.handler_data_size;
    seh.scope_base = mbase;
    seh.have_scopes = 1;
    serial_write("win32: seh pdata outer rip=");
    serial_write_hex(caller);
    serial_write(" establisher=");
    serial_write_hex(est);
    serial_write("\n");
    return 1;
}

/* Prepared upcall for the next SEH candidate. Returns 1 when `f` now enters a
 * handler in ring 3, 0 when no candidate is left. */
static int seh_next(struct syscall_frame *f)
{
    uint64_t excp = SEH_PAGE_PTRS;
    while (seh.veh_idx < st.nveh) {
        uint64_t fn = st.veh[seh.veh_idx].fn;
        if (fn != 0 && prepare_upcall(f, fn, excp, 0, 0, 0, CB_SEH_VEH)) {
            serial_write("win32: seh veh call ");
            serial_write_hex(fn);
            serial_write("\n");
            return 1;
        }
        seh.veh_idx++;
    }
    if (!seh.frame_done) {
        seh.frame_done = 1;
        seh_regs_load(&seh.frame, seh.disp_regs);
        seh.disp_rip = seh.frame.rip;
        seh.disp_depth = 0;
        seh.filter_outer = 0;
        seh_lookup_frame();
    }
    for (;;) {
        if (seh.have_scopes) {
            for (;;) {
                uint32_t filter_rva = 0, target_rva = 0, tb = 0, te = 0;
                if (!seh_scope_record(seh.scope_tbl, seh.scope_len, seh.control_rva,
                                      seh.scope_idx, &filter_rva, &target_rva, &tb, &te))
                    break;
                if (filter_rva != 0) {
                    seh.pending_target = target_rva;
                    seh.pending_begin = tb;
                    seh.pending_end = te;
                    uint64_t filt = seh.scope_base + filter_rva;
                    if (prepare_upcall(f, filt, excp, seh.establisher, 0, 0,
                                       CB_SEH_FILTER)) {
                        seh.filter_outer = seh.disp_depth > 0;
                        serial_write("win32: seh filter call ");
                        serial_write_hex(filt);
                        serial_write("\n");
                        return 1;
                    }
                }
                seh.scope_idx++;
            }
        }
        if (!seh_walk_outer())
            break;
    }
    if (!seh.uef_done) {
        seh.uef_done = 1;
        if (st.uef != 0 &&
            prepare_upcall(f, st.uef, excp, 0, 0, 0, CB_SEH_UEF)) {
            serial_write("win32: seh uef call ");
            serial_write_hex(st.uef);
            serial_write("\n");
            return 1;
        }
    }
    return 0;
}

/* v0.1.868: run registered vectored continue handlers after a handler
 * answered CONTINUE_EXECUTION and before execution resumes. Each handler is
 * called in ring 3 with EXCEPTION_POINTERS*; returns 1 when an upcall was
 * prepared, 0 when the list is exhausted. */
static int seh_continue_run(struct syscall_frame *f)
{
    while (seh.vch_idx < st.nvch) {
        uint64_t fn = st.vch[seh.vch_idx].fn;
        seh.vch_idx++;
        if (fn != 0 && prepare_upcall(f, fn, SEH_PAGE_PTRS, 0, 0, 0, CB_SEH_VCH)) {
            serial_write("win32: seh vch call ");
            serial_write_hex(fn);
            serial_write("\n");
            return 1;
        }
    }
    return 0;
}

/* Resume with the context the handlers produced, running the vectored
 * continue handlers first when at least one is registered. */
static int64_t seh_resume_continue(struct syscall_frame *f)
{
    if (st.nvch > 0) {
        if (seh_continue_run(f))
            return (int64_t)f->rax;
        serial_write("win32: seh continue resumed rip=");
        serial_write_hex(f->rip);
        serial_write("\n");
    }
    seh.active = 0;
    return (int64_t)f->rax;
}

/* The exception stays unowned: log one clear line and end the program through
 * the ordinary fault arm, leaving the machine alive. */
static void seh_terminate(void)
{
    serial_write("pe: exception unhandled code=");
    serial_write_hex(seh.code);
    serial_write(" rip=");
    serial_write_hex(seh.frame.rip);
    serial_write("\n");
    seh.active = 0;
    st.cb_active = 0;
    proc_fault_exit(&seh.frame, seh.sig, seh.cr2, (int)seh.vector);
}

/* Resume after a filter returned CONTINUE_EXECUTION: apply the CONTEXT the
 * filter edited (the faulting RIP/RSP, or a new RIP it chose) to the frame.
 * This is the same context transfer RtlUnwindEx does when its walk ends, and
 * it lets the filter resume at the faulting instruction itself. */
static int seh_resume_filter(struct syscall_frame *f)
{
    return seh_apply_context(f);
}

/* Decides what follows a handler's return. `f` already holds the faulting
 * frame; the return value becomes the program's RAX. */
static int64_t seh_after_handler(struct syscall_frame *f, int kind,
                                 int64_t result)
{
    /* Handlers return a 32-bit LONG; the Win64 ABI zero-extends EAX, so
     * EXCEPTION_CONTINUE_EXECUTION comes back as 0x00000000FFFFFFFF. A
     * __finally funclet returns void, so its RAX means nothing. */
    int32_t code = (int32_t)result;
    /* A non-continuable exception cannot be resumed by a handler: a
     * CONTINUE_EXECUTION answer is refused and the search goes on. */
    if (kind != CB_SEH_FINALLY && code == SEH_CONTINUE_EXECUTION &&
        (seh.exflags & 1)) {
        serial_write("win32: seh noncontinuable continue refused\n");
        code = SEH_CONTINUE_SEARCH;
    }
    if (kind == CB_SEH_FINALLY) {
        /* A __finally block just returned: run the next one, leave the frame
         * or land on the target. */
        seh_unwind_step(f);
        return (int64_t)f->rax;
    }
    if (kind == CB_SEH_FILTER && seh.filter_unwound) {
        /* A RtlUnwindEx run inside this filter already walked the frames
         * and staged CONTEXT; the filter's answer decides what is next. */
        seh.filter_unwound = 0;
        seh.unw_kind = 0;
    }
    if (kind == CB_SEH_VCH) {
        /* A vectored continue handler returned. CONTINUE_EXECUTION resumes
         * with the CONTEXT it may have edited; CONTINUE_SEARCH runs the next
         * continue handler and then resumes anyway. */
        if (code == SEH_CONTINUE_EXECUTION && seh_apply_context(f)) {
            serial_write("win32: seh vch continued rip=");
            serial_write_hex(f->rip);
            serial_write("\n");
            seh.active = 0;
            return (int64_t)f->rax;
        }
        if (seh_continue_run(f))
            return (int64_t)f->rax;
        serial_write("win32: seh continue resumed rip=");
        serial_write_hex(f->rip);
        serial_write("\n");
        seh.active = 0;
        return (int64_t)f->rax;
    }
    if (kind == CB_SEH_VEH) {
        if (code == SEH_CONTINUE_EXECUTION && seh_apply_context(f)) {
            serial_write("win32: seh veh continued rip=");
            serial_write_hex(f->rip);
            serial_write("\n");
            seh.vch_idx = 0;
            return seh_resume_continue(f);
        }
        seh.veh_idx++;
    } else if (kind == CB_SEH_FILTER) {
        if (code == SEH_EXECUTE_HANDLER && seh.filter_outer) {
            /* v0.1.709: caught in a caller frame. Unwind from the faulting
             * frame up to the catching establisher with the kind 1 walk (it
             * runs the __finally of every frame left behind), then land on
             * the catching scope's JumpTarget in that frame. */
            seh.unw_kind = 1;
            seh.unw_frame = seh.establisher;
            seh.unw_ip = seh.scope_base + seh.pending_target;
            seh.catch_base = seh.scope_base;
            seh.unw_val = 0;
            seh.unw_rip = seh.frame.rip;
            seh_regs_load(&seh.frame, seh.unw_regs);
            seh.unw_rsp = seh.frame.user_rsp;
            seh.unw_fin_ready = 0;
            seh.unw_nfin = 0;
            seh.unw_fin_i = 0;
            seh.catch_pending = 1;
            seh.catch_fin_ready = 0;
            seh.catch_fin_i = 0;
            seh.catch_nfin = 0;
            seh.catch_control = seh.control_rva;
            seh.catch_begin = seh.pending_begin;
            seh.catch_end = seh.pending_end;
            seh.catch_tbl = seh.scope_tbl;
            seh.catch_len = seh.scope_len;
            serial_write("win32: seh catch outer frame=");
            serial_write_hex(seh.unw_frame);
            serial_write(" target=");
            serial_write_hex(seh.unw_ip);
            serial_write("\n");
            seh_unwind_step(f);
            return (int64_t)f->rax;
        }
        if (code == SEH_EXECUTE_HANDLER) {
            /* Nested __finally scopes inside the catching __except scope run
             * before its JumpTarget (v0.1.702). */
            seh.unw_kind = 2;
            seh.unw_fin_ready = 0;
            seh.unw_nfin = 0;
            seh.unw_fin_i = 0;
            seh.ex_begin = seh.pending_begin;
            seh.ex_end = seh.pending_end;
            seh_unwind_step(f);
            return (int64_t)f->rax;
        } else if (code == SEH_CONTINUE_EXECUTION &&
                   seh_resume_filter(f)) {
            serial_write("win32: seh filter continued rip=");
            serial_write_hex(f->rip);
            serial_write("\n");
            seh.unw_kind = 0;
            seh.vch_idx = 0;
            return seh_resume_continue(f);
        }
        seh.scope_idx++;
    } else if (kind == CB_SEH_UEF) {
        if (code == SEH_CONTINUE_EXECUTION && seh_apply_context(f)) {
            serial_write("win32: seh uef continued rip=");
            serial_write_hex(f->rip);
            serial_write("\n");
            seh.vch_idx = 0;
            return seh_resume_continue(f);
        }
        seh.uef_done = 1;
    }
    if (seh_next(f))
        return 0;
    seh_terminate();
    return 0;
}

/* Software exception raised by RaiseException(code, flags, nargs, args).
 * The exception address is the caller's return address: the stub found it
 * at [user_rsp], and the caller's frame is the ordinary call-site frame
 * with RSP = user_rsp + 8 (as if the call itself had faulted). */
static int64_t seh_raise(struct syscall_frame *f, uint32_t code, uint32_t flags,
                         uint32_t nargs, uint64_t pargs, int *upcalled)
{
    if (!st.active || f == 0 || (f->cs & 3) != 3 || st.cb_active) {
        serial_write("win32: RaiseException code ");
        serial_write_hex(code);
        serial_write(" ignored\n");
        return 0;
    }
    uint64_t ret = 0;
    if (!u_read(f->user_rsp, &ret, 8) || ret < USER_BASE || ret >= USER_ADDR_LIMIT) {
        serial_write("win32: RaiseException code ");
        serial_write_hex(code);
        serial_write(" bad caller\n");
        return 0;
    }
    seh_reset();
    seh.active = 1;
    seh.frame = *f;
    seh.frame.rip = ret;
    seh.frame.user_rsp = f->user_rsp + 8;
    seh.vector = 0xFFFFFFFFu;   /* software exception, no CPU vector */
    seh.cr2 = 0;
    seh.error_code = 0;
    seh.code = code;
    seh.sig = SEH_SIGSEGV;
    seh.exflags = flags;
    if (nargs > 15)
        nargs = 15;
    for (uint32_t i = 0; i < nargs; i++) {
        uint64_t v = 0;
        if (!u_read(pargs + 8 * (uint64_t)i, &v, 8)) {
            nargs = i;
            break;
        }
        seh.info[i] = v;
    }
    seh.nparams = nargs;
    seh_build_page(&seh.frame);
    serial_write("win32: RaiseException code=");
    serial_write_hex(code);
    serial_write(" flags=");
    serial_write_dec(flags);
    serial_write(" nargs=");
    serial_write_dec(seh.nparams);
    serial_write(" rip=");
    serial_write_hex(ret);
    serial_write("\n");
    if (!seh_next(f)) {
        seh.active = 0;
        return 0;
    }
    *upcalled = 1;
    return 0;
}

int win32_exception(struct syscall_frame *f, uint32_t vector, uint64_t cr2,
                    uint64_t error_code)
{
    if (!st.active || f == 0 || (f->cs & 3) != 3 || st.cb_active)
        return 0;
    seh_reset();
    seh.active = 1;
    seh.frame = *f;
    seh.vector = vector;
    seh.cr2 = cr2;
    seh.error_code = error_code;
    seh.code = seh_code_for_vector(vector, &seh.sig);
    seh.exflags = 0;
    if (seh.code == SEH_EXC_ACCESS_VIOLATION) {
        seh.nparams = 2;
        seh.info[0] = (seh.error_code & 2) ? 1 : ((seh.error_code & 16) ? 8 : 0);
        seh.info[1] = seh.cr2;
    }
    seh_build_page(f);
    serial_write("win32: exception code=");
    serial_write_hex(seh.code);
    serial_write(" vector=");
    serial_write_dec(vector);
    serial_write(" rip=");
    serial_write_hex(f->rip);
    serial_write(" cr2=");
    serial_write_hex(cr2);
    serial_write("\n");
    if (!seh_next(f)) {
        seh.active = 0;
        return 0;
    }
    return 1;
}

int64_t win32_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    int upcalled = 0;
    int64_t r = api_call(f, id, &upcalled);
    if (upcalled)
        return (int64_t)f->rax;   /* f rewritten: resume the new frame as is */
    return r;
}

int64_t win32_syscall_ret(struct syscall_frame *f)
{
    if (!st.cb_active) {
        *f = st.cb_saved;
        return 0;
    }
    uint64_t result = f->r11;   /* ret stub: mov r11, rax before the syscall number */
    int kind = st.cb_kind;
    uint64_t module = st.cb_module;
    uint64_t cb_ret = st.cb_ret;
    struct syscall_frame saved = st.cb_saved;
    if (kind == CB_SORT) {
        /* Comparator returned in rax (saved by the ret stub in r11). */
        sort_apply((int32_t)result);
        struct syscall_frame nf = saved;
        if (sort_launch(&nf)) {
            *f = nf;
            return 0;
        }
        uint64_t done = wsort.result;
        st.cb_active = 0;
        *f = saved;
        return (int64_t)done;
    }
    if (kind == CB_INITTERM) {
        while (st.init_cur + 8 <= st.init_end) {
            uint64_t fn = 0;
            if (!u_read(st.init_cur, &fn, 8)) break;
            st.init_cur += 8;
            if (fn == 0)
                continue;
            struct syscall_frame nf = saved;
            if (!prepare_upcall(&nf, fn, 0, 0, 0, 0, CB_INITTERM)) {
                st.cb_active = 0;
                *f = saved;
                return 0;
            }
            *f = nf;
            return 0;
        }
        serial_write("ucrt: _initterm done\n");
    }
    if (kind == CB_ENUM_DEV) {
        /* v0.1.716: EnumDevices callback returned; nonzero continues with the
         * next USB HID gamepad, zero stops the enumeration. */
        st.cb_active = 0;
        st.cb_module = 0;
        *f = saved;
        if (result != 0 && dinput_enum_next(f))
            return (int64_t)f->rax;
        return 0;
    }
    if ((kind >= CB_SEH_VEH && kind <= CB_SEH_FINALLY) || kind == CB_SEH_VCH) {
        st.cb_active = 0;
        st.cb_module = 0;
        *f = saved;
        return seh_after_handler(f, kind, (int64_t)result);
    }
    if (kind == CB_DIALOG) {
        /* 0.1.890 : boucle modale du dialogue (DialogBoxIndirectParam). Apres
         * chaque retour de la procedure, pomper les messages et rappeler la
         * procedure jusqu'a EndDialog. */
        struct syscall_frame nf = saved;
        for (;;) {
            if (st.dlg_done)
                break;
            if (gui_dialog_step(&nf)) {
                *f = nf;
                return 0;
            }
            if (st.dlg_done)
                break;
            gui_modal_tick();
        }
        int64_t dr = st.dlg_result;
        gui_dialog_cleanup();
        st.cb_active = 0;
        st.cb_module = 0;
        *f = saved;
        return dr;
    }
    st.cb_active = 0;
    st.cb_module = 0;
    *f = saved;
    int64_t ret = 1;
    if (kind == CB_DISPATCH) {
        ret = (int64_t)result;
    } else if (kind == CB_CREATE) {
        ret = (int64_t)cb_ret;
    } else if (kind == CB_DLL_ATTACH) {
        if (result == 0) {
            /* DllMain returned FALSE: LoadLibraryA fails and unloads it. */
            serial_write("win32: DllMain attach returned FALSE, unloading\n");
            pe_forget_dll(module);
            ret = 0;
        } else {
            ret = (int64_t)cb_ret;
        }
    } else if (kind == CB_DLL_DETACH) {
        pe_forget_dll(module);
        ret = (int64_t)cb_ret;
    }
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
        if (st.wins[i].used && st.wins[i].visible)
            present_window(&st.wins[i]);
    return ret;
}

/* --- Lot 10 (0.1.801): CreateProcess, DLL voisine, enfants reels ------- */
/* A Win32 child is cooperative: CreateProcess queues it and returns at once
 * with a process handle; the child runs when its parent waits on that handle
 * (WaitForSingleObject, nested run in its own address space) or, if nobody
 * waits, from the kernel idle loop once the parent has left ring 3. Two
 * Win32 programs never run at the same instant: the machine has one ring-3
 * context, and this runtime keeps that honesty explicit. */
/* Lot 11: the process table holds 8 queued children (handles 0x4000..0x4007) */
#define WP_MAX 8
#define WP_FREE 0
#define WP_READY 1
#define WP_RUNNING 2
#define WP_DONE 3
#define WP_HANDLE_BASE 0x4000ULL
struct wproc {
    int state;
    uint64_t handle, pid;
    int exit_code;
    char path[160];
    int argc;
    char args[USER_ARG_MAX][160];
};
static struct wproc wprocs[WP_MAX];
static uint64_t wp_next_pid = 1000;

/* Lot 11: wheel notch routed by the desktop to a Win32 program window. */
void win32_wheel_push(int dz)
{
    g_wh_pending += dz;
}

/* Build "dir/name" with forward slashes (dir keeps its trailing slash). */
static int dll_bare_candidate(const char *dir, const char *raw, char *out,
                              unsigned cap)
{
    unsigned n = 0;
    for (; *dir && n + 1 < cap; dir++)
        out[n++] = *dir;
    for (; *raw && n + 1 < cap; raw++)
        out[n++] = *raw == '\\' ? '/' : *raw;
    out[n] = '\0';
    return n > 0;
}

static int split_cmdline(const char *cmd, char out[][160], int max, int *count)
{
    int n = 0;
    const char *p = cmd;
    while (*p && n < max) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0')
            break;
        int q = 0, k = 0;
        while (*p) {
            if (*p == '"') {
                q = !q;
                p++;
                continue;
            }
            if (!q && (*p == ' ' || *p == '\t'))
                break;
            if (k + 1 < 160)
                out[n][k++] = *p;
            p++;
        }
        out[n][k] = '\0';
        if (k > 0)
            n++;
    }
    *count = n;
    return n;
}

static void copy_cap(char *dst, unsigned cap, const char *src)
{
    unsigned n = 0;
    for (; src != NULL && src[n] && n + 1 < cap; n++)
        dst[n] = src[n];
    dst[n] = '\0';
}

static int resolve_prog_path(const char *app, char *out, unsigned cap)
{
    char raw[200], norm[256], with[300];
    copy_cap(raw, sizeof raw, app);
    unsigned n = 0;
    while (raw[n])
        n++;
    if (n >= 2 && raw[0] == '"' && raw[n - 1] == '"') {
        memmove(raw, raw + 1, n - 2);
        raw[n - 2] = '\0';
    }
    if (raw[0] == '\0')
        return -1;
    if (win32_normalize_path(raw, norm, sizeof norm) != 0)
        return -1;
    /* Append .exe when the basename carries no extension. */
    copy_cap(with, sizeof with, norm);
    n = 0;
    while (with[n])
        n++;
    int dot = 0;
    for (unsigned i = 0; i < n; i++) {
        if (with[i] == '/')
            dot = 0;
        else if (with[i] == '.')
            dot = 1;
    }
    if (!dot && n + 5 < sizeof with) {
        with[n++] = '.';
        with[n++] = 'e';
        with[n++] = 'x';
        with[n++] = 'e';
        with[n] = '\0';
    }
    int has_sep = 0;
    for (const char *p = raw; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            has_sep = 1;
    char cand[320];
    if (!has_sep) {
        const char *ep = pe_exe_path();
        if (ep != NULL && ep[0] != '\0') {
            char dir[200];
            const char *sl = NULL;
            for (const char *q = ep; *q; q++)
                if (*q == '/' || *q == '\\')
                    sl = q;
            if (sl != NULL) {
                unsigned k = 0;
                for (const char *q = ep; q <= sl && k + 1 < sizeof dir; q++)
                    dir[k++] = *q == '\\' ? '/' : *q;
                dir[k] = '\0';
                if (dll_bare_candidate(dir, with, cand, sizeof cand) &&
                    vfs_file_exists(cand)) {
                    copy_cap(out, cap, cand);
                    return 0;
                }
            }
        }
        if (dll_bare_candidate("/apps/", with[0] == '/' ? with + 1 : with,
                               cand, sizeof cand) &&
            vfs_file_exists(cand)) {
            copy_cap(out, cap, cand);
            return 0;
        }
        if (vfs_file_exists(with)) {
            copy_cap(out, cap, with);
            return 0;
        }
        return -1;
    }
    if (vfs_file_exists(with)) {
        copy_cap(out, cap, with);
        return 0;
    }
    if (vfs_file_exists(norm)) {
        copy_cap(out, cap, norm);
        return 0;
    }
    return -1;
}

static int win32_proc_start(const char *path, int argc,
                            const char *const *argv, uint64_t *handle,
                            uint32_t *pid)
{
    for (unsigned i = 0; i < WP_MAX; i++) {
        struct wproc *p = &wprocs[i];
        if (p->state != WP_FREE)
            continue;
        memset(p, 0, sizeof *p);
        copy_cap(p->path, sizeof p->path, path);
        p->argc = 0;
        for (int a = 0; a < argc && p->argc < USER_ARG_MAX; a++) {
            const char *s = (argv != NULL && argv[a] != NULL) ? argv[a] : path;
            copy_cap(p->args[p->argc], sizeof p->args[0], s);
            p->argc++;
        }
        if (p->argc == 0) {
            copy_cap(p->args[0], sizeof p->args[0], path);
            p->argc = 1;
        }
        p->state = WP_READY;
        p->pid = wp_next_pid++;
        p->handle = WP_HANDLE_BASE + i;
        p->exit_code = -1;
        if (handle != NULL)
            *handle = p->handle;
        if (pid != NULL)
            *pid = (uint32_t)p->pid;
        return 1;
    }
    return 0;
}

static int win32_proc_slot_run(int idx)
{
    struct wproc *p = &wprocs[idx];
    if (p->state != WP_READY)
        return 0;
    p->state = WP_RUNNING;
    const char *argv[USER_ARG_MAX];
    for (int i = 0; i < p->argc; i++)
        argv[i] = p->args[i];
    int code = -1;
    serial_write("win32: child run '");
    serial_write(p->path);
    serial_write("' args ");
    serial_write_dec((uint64_t)p->argc);
    serial_write("\n");
    if (pe_win32_run_child(p->path, &code, p->argc, argv) != 0) {
        serial_write("win32: child failed '");
        serial_write(p->path);
        serial_write("'\n");
        code = -1;
    }
    p->exit_code = code;
    p->state = WP_DONE;
    serial_write("win32: child done '");
    serial_write(p->path);
    serial_write("' exit ");
    serial_write_signed(code);
    serial_write("\n");
    return 1;
}

static int win32_proc_find(uint64_t h)
{
    if (h < WP_HANDLE_BASE || h >= WP_HANDLE_BASE + WP_MAX)
        return -1;
    int idx = (int)(h - WP_HANDLE_BASE);
    if (wprocs[idx].state == WP_FREE || wprocs[idx].handle != h)
        return -1;
    return idx;
}

static int win32_proc_close(uint64_t h)
{
    int idx = win32_proc_find(h);
    if (idx < 0)
        return 0;
    /* A queued child still owns its job slot: closing the handle only
     * forgets the handle, the program still runs from the idle loop. */
    if (wprocs[idx].state == WP_DONE) {
        wprocs[idx].state = WP_FREE;
        wprocs[idx].handle = 0;
    }
    return 1;
}

/* Returns 1 when `h` is a process handle and `*result` is the wait result. */
static int win32_proc_wait(uint64_t h, uint64_t ms, int64_t *result)
{
    int idx = win32_proc_find(h);
    if (idx < 0)
        return 0;
    struct wproc *p = &wprocs[idx];
    /* Heard (WaitForSingleObject): a zero timeout only polls and never runs
     * the child, so a queued child answers WAIT_TIMEOUT at once. With a
     * non-zero timeout the cooperative child runs to completion and the
     * wait answers WAIT_OBJECT_0 (or WAIT_TIMEOUT if it still did not end). */
    if (p->state == WP_READY && ms != 0)
        win32_proc_slot_run(idx);
    if (p->state == WP_DONE) {
        serial_write("win32: WaitForSingleObject process ");
        serial_write_hex(h);
        serial_write(" signalled exit ");
        serial_write_signed(p->exit_code);
        serial_write("\n");
        *result = (int64_t)WAIT_OBJECT_0;
    } else {
        serial_write("win32: WaitForSingleObject process ");
        serial_write_hex(h);
        serial_write(" timeout ms ");
        serial_write_dec(ms);
        serial_write("\n");
        *result = (int64_t)WAIT_TIMEOUT;
    }
    return 1;
}

static int win32_proc_signaled(uint64_t h)
{
    int idx = win32_proc_find(h);
    return idx >= 0 && wprocs[idx].state == WP_DONE;
}

/* Run one queued cooperative child (oldest READY slot), if any. */
static int win32_run_pending_child(void)
{
    for (unsigned i = 0; i < WP_MAX; i++) {
        if (wprocs[i].state == WP_READY &&
            wprocs[i].handle == WP_HANDLE_BASE + i) {
            win32_proc_slot_run((int)i);
            return 1;
        }
    }
    return 0;
}

/* Test a wait set and acquire the signalled object(s). *which gets the index
 * that woke a wait-any. */
static int win32_wait_try_set(const uint64_t *hs, unsigned n, int wait_all,
                              uint64_t oid, unsigned *which)
{
    if (n == 0)
        return 0;
    if (wait_all) {
        for (unsigned i = 0; i < n; i++) {
            struct wsync *s = ws_find(hs[i]);
            int sig = 0;
            if (s != NULL) {
                if (s->type == WS_EVENT) sig = s->set;
                else if (s->type == WS_SEM) sig = s->count > 0;
                else if (s->type == WS_MUTEX)
                    sig = s->owner == 0 || s->owner == oid;
            } else {
                struct wthread *t = wt_find_handle(hs[i]);
                if (t != NULL) sig = t->state == WT_EXITED;
                else sig = win32_proc_signaled(hs[i]);
            }
            if (!sig)
                return 0;
        }
        for (unsigned i = 0; i < n; i++) {
            if (ws_find(hs[i]) != NULL && !ws_try(hs[i], oid))
                return 0;
        }
        *which = 0;
        return 1;
    }
    for (unsigned i = 0; i < n; i++) {
        struct wsync *s = ws_find(hs[i]);
        if (s != NULL) {
            if (ws_try(hs[i], oid)) {
                *which = i;
                return 1;
            }
            continue;
        }
        struct wthread *t = wt_find_handle(hs[i]);
        if (t != NULL) {
            if (t->state == WT_EXITED) {
                *which = i;
                return 1;
            }
            continue;
        }
        if (win32_proc_signaled(hs[i])) {
            *which = i;
            return 1;
        }
    }
    return 0;
}

static int64_t win32_create_process(uint64_t uapp, uint64_t ucmd, uint64_t upi,
                                    int wide)
{
    char app[200], cmd[512];
    app[0] = '\0';
    cmd[0] = '\0';
    if (uapp != 0) {
        int rc = wide ? u_wcstr(uapp, app, sizeof app)
                      : u_cstr(uapp, app, sizeof app);
        if (rc < 0) {
            st.last_error = 87;         /* ERROR_INVALID_PARAMETER */
            return 0;
        }
    }
    if (ucmd != 0) {
        int rc = wide ? u_wcstr(ucmd, cmd, sizeof cmd)
                      : u_cstr(ucmd, cmd, sizeof cmd);
        if (rc < 0) {
            st.last_error = 87;
            return 0;
        }
    }
    if (app[0] == '\0' && cmd[0] == '\0') {
        st.last_error = 87;
        return 0;
    }
    char toks[USER_ARG_MAX][160];
    int nt = 0;
    if (cmd[0] != '\0')
        split_cmdline(cmd, toks, USER_ARG_MAX, &nt);
    if (app[0] == '\0') {
        if (nt == 0) {
            st.last_error = 87;
            return 0;
        }
        copy_cap(app, sizeof app, toks[0]);
    }
    char path[256];
    if (resolve_prog_path(app, path, sizeof path) != 0) {
        serial_write("win32: CreateProcess not found '");
        serial_write(app);
        serial_write("'\n");
        st.last_error = 2;              /* ERROR_FILE_NOT_FOUND */
        return 0;
    }
    const char *argv[USER_ARG_MAX];
    int argc = 0;
    if (nt == 0)
        argv[argc++] = path;
    else
        for (int i = 0; i < nt && argc < USER_ARG_MAX; i++)
            argv[argc++] = toks[i];
    uint64_t ph = 0;
    uint32_t pid = 0;
    if (!win32_proc_start(path, argc, argv, &ph, &pid)) {
        st.last_error = 8;              /* ERROR_NOT_ENOUGH_MEMORY */
        return 0;
    }
    if (upi != 0) {
        uint64_t pi[3];
        pi[0] = ph;                     /* hProcess */
        pi[1] = ph;                     /* hThread (cooperative stand-in) */
        pi[2] = ((uint64_t)pid << 32) | (uint64_t)pid;
        if (!u_write(upi, pi, sizeof pi)) {
            st.last_error = 87;
            return 0;
        }
    }
    serial_write("win32: CreateProcess '");
    serial_write(path);
    serial_write("' args ");
    serial_write_dec((uint64_t)argc);
    serial_write(" -> handle ");
    serial_write_hex(ph);
    serial_write(" pid ");
    serial_write_dec(pid);
    serial_write("\n");
    return 1;
}

static int64_t win32_proc_call(struct syscall_frame *f, unsigned id,
                               uint64_t a1, uint64_t a2, uint64_t a3)
{
    (void)f;
    switch (id) {
    case WIN32_API_CreateProcessA:
        return win32_create_process(a1, a2, a3, 0);
    case WIN32_API_CreateProcessW:
        return win32_create_process(a1, a2, a3, 1);
    case WIN32_API_GetExitCodeProcess: {
        int idx = win32_proc_find(a1);
        if (idx < 0) {
            st.last_error = 6;          /* ERROR_INVALID_HANDLE */
            return 0;
        }
        uint32_t code = wprocs[idx].state == WP_DONE
                            ? (uint32_t)wprocs[idx].exit_code : 259u;
        if (a2 != 0 && !u_write(a2, &code, 4)) {
            st.last_error = 87;
            return 0;
        }
        serial_write("win32: GetExitCodeProcess ");
        serial_write_hex(a1);
        serial_write(" -> ");
        serial_write_dec(code);
        serial_write("\n");
        return 1;
    }
    default:
        return 0;
    }
}

/* Queue a detached Win32 program (shell `start`, Explorer, address bar). */
int win32_spawn(const char *path, int argc, const char *const *argv)
{
    uint64_t h = 0;
    uint32_t pid = 0;
    if (path == NULL || !win32_proc_start(path, argc, argv, &h, &pid))
        return -1;
    serial_write("win32: spawn '");
    serial_write(path);
    serial_write("' pid ");
    serial_write_dec(pid);
    serial_write("\n");
    return (int)pid;
}

/* Run the oldest queued program. Called from the kernel idle loop. */
int win32_pending_run_one(void)
{
    for (unsigned i = 0; i < WP_MAX; i++) {
        if (wprocs[i].state == WP_READY && wprocs[i].handle == WP_HANDLE_BASE + i) {
            win32_proc_slot_run((int)i);
            return 1;
        }
    }
    return 0;
}

/* Save/clear and restore every piece of Win32 state a nested run touches. */
struct win32_snap {
    struct win32_state st;
    struct wthread threads[PE_MAX_WTHREADS];
    int th_cur, th_next_tid, th_started, th_thunk_mapped;
    uint8_t th_fx_default[512];
    struct wt_page wt_pages[WT_MAX_PAGES];
    unsigned wt_npages;
    struct wsort_state wsort;
    struct valloc_page vpages[VALLOC_MAX_PAGES];
    unsigned nvpages;
    uint64_t valloc_next, valloc_big_next;
    struct win32_pipe wpipes[WIN32_MAX_PIPES];
    char wpopen_cmd[WIN32_MAX_PIPES][256];
    int wpopen_mode[WIN32_MAX_PIPES];
    int wpopen_exit[WIN32_MAX_PIPES];
    struct seh_state seh;
    int gui_wide, gui_wave_rate;
    uint64_t ucrt_argc_ptr, ucrt_argv_ptr, ucrt_wargv_ptr;
    int ucrt_args_built;
    uint64_t ucrt_iob_handles[3];
    uint64_t ucrt_errno_cell, ucrt_strerror_buf, ucrt_tm_out;
};
#define WP_SNAP_MAX 4
static struct win32_snap *ws_snaps[WP_SNAP_MAX];
static int ws_depth;

int win32_child_begin(void)
{
    if (ws_depth >= WP_SNAP_MAX)
        return -1;
    if (ws_snaps[ws_depth] == NULL) {
        ws_snaps[ws_depth] = (struct win32_snap *)kmalloc(sizeof(struct win32_snap));
        if (ws_snaps[ws_depth] == NULL)
            return -1;
    }
    struct win32_snap *s = ws_snaps[ws_depth];
    s->st = st;
    st.raster = NULL;             /* parent surface stays owned by s->st */
    memcpy(s->threads, threads, sizeof threads);
    s->th_cur = th_cur;
    s->th_next_tid = th_next_tid;
    s->th_started = th_started;
    s->th_thunk_mapped = th_thunk_mapped;
    memcpy(s->th_fx_default, th_fx_default, sizeof th_fx_default);
    memcpy(s->wt_pages, wt_pages, sizeof wt_pages);
    s->wt_npages = wt_npages;
    s->wsort = wsort;
    memcpy(s->vpages, vpages, sizeof vpages);
    s->nvpages = nvpages;
    s->valloc_next = valloc_next;
    s->valloc_big_next = valloc_big_next;
    memcpy(s->wpipes, wpipes, sizeof wpipes);
    memcpy(s->wpopen_cmd, wpopen_cmd, sizeof wpopen_cmd);
    memcpy(s->wpopen_mode, wpopen_mode, sizeof wpopen_mode);
    memcpy(s->wpopen_exit, wpopen_exit, sizeof wpopen_exit);
    s->seh = seh;
    s->gui_wide = gui_wide;
    s->gui_wave_rate = gui_wave_rate;
    s->ucrt_argc_ptr = ucrt_argc_ptr;
    s->ucrt_argv_ptr = ucrt_argv_ptr;
    s->ucrt_wargv_ptr = ucrt_wargv_ptr;
    s->ucrt_args_built = ucrt_args_built;
    memcpy(s->ucrt_iob_handles, ucrt_iob_handles, sizeof ucrt_iob_handles);
    s->ucrt_errno_cell = ucrt_errno_cell;
    s->ucrt_strerror_buf = ucrt_strerror_buf;
    s->ucrt_tm_out = ucrt_tm_out;
    ws_depth++;

    /* The child starts with its own process state. The kernel-wide sync and
     * section registries (wsyncs, wsecs) are deliberately kept: that is how a
     * child opens the named objects its parent created. */
    memset(wpipes, 0, sizeof wpipes);
    memset(wpopen_cmd, 0, sizeof wpopen_cmd);
    memset(wpopen_mode, 0, sizeof wpopen_mode);
    memset(wpopen_exit, 0, sizeof wpopen_exit);
    memset(&wsort, 0, sizeof wsort);
    memset(vpages, 0, sizeof vpages);
    nvpages = 0;
    valloc_next = VALLOC_BASE;
    valloc_big_next = VALLOC_BIG_BASE;
    seh_reset();
    gui_wide = 0;
    gui_wave_rate = 22050;
    return 0;
}

void win32_child_end(void)
{
    if (ws_depth <= 0)
        return;
    ws_depth--;
    struct win32_snap *s = ws_snaps[ws_depth];
    if (s == NULL)
        return;
    if (st.raster != NULL) {
        kfree(st.raster);
        st.raster = NULL;
    }
    st = s->st;
    memcpy(threads, s->threads, sizeof threads);
    th_cur = s->th_cur;
    th_next_tid = s->th_next_tid;
    th_started = s->th_started;
    th_thunk_mapped = s->th_thunk_mapped;
    memcpy(th_fx_default, s->th_fx_default, sizeof th_fx_default);
    memcpy(wt_pages, s->wt_pages, sizeof wt_pages);
    wt_npages = s->wt_npages;
    wsort = s->wsort;
    memcpy(vpages, s->vpages, sizeof vpages);
    nvpages = s->nvpages;
    valloc_next = s->valloc_next;
    valloc_big_next = s->valloc_big_next;
    memcpy(wpipes, s->wpipes, sizeof wpipes);
    memcpy(wpopen_cmd, s->wpopen_cmd, sizeof wpopen_cmd);
    memcpy(wpopen_mode, s->wpopen_mode, sizeof wpopen_mode);
    memcpy(wpopen_exit, s->wpopen_exit, sizeof wpopen_exit);
    seh = s->seh;
    gui_wide = s->gui_wide;
    gui_wave_rate = s->gui_wave_rate;
    ucrt_argc_ptr = s->ucrt_argc_ptr;
    ucrt_argv_ptr = s->ucrt_argv_ptr;
    ucrt_wargv_ptr = s->ucrt_wargv_ptr;
    ucrt_args_built = s->ucrt_args_built;
    memcpy(ucrt_iob_handles, s->ucrt_iob_handles, sizeof ucrt_iob_handles);
    ucrt_errno_cell = s->ucrt_errno_cell;
    ucrt_strerror_buf = s->ucrt_strerror_buf;
    ucrt_tm_out = s->ucrt_tm_out;
    kfree(s);
    ws_snaps[ws_depth] = NULL;
}
