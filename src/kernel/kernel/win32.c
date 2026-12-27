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
#include "syscall.h"
#include "usermode.h"
#include "paging.h"
#include "pmm.h"
#include "vfs.h"
#include "serial.h"
#include "string.h"
#include "kmalloc.h"
#include "shell.h"
#include "font8.h"
#include "timer.h"

#define INVALID_HANDLE_VALUE ((uint64_t)-1)
#define STD_INPUT_HANDLE     ((uint64_t)(int64_t)-10)
#define STD_OUTPUT_HANDLE    ((uint64_t)(int64_t)-11)
#define STD_ERROR_HANDLE     ((uint64_t)(int64_t)-12)

#define WIN32_MAX_W 320
#define WIN32_MAX_H 200
#define WIN32_MAX_FILE_HANDLES 16
#define WIN32_MAX_CLASSES 4
#define WIN32_MAX_WINDOWS 4

#define WM_DESTROY 0x0002
#define WM_PAINT   0x000F
#define WM_CLOSE   0x0010
#define WM_QUIT    0x0012

struct win32_class {
    int used;
    char name[64];
    uint64_t proc;
    uint32_t brush;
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
};

struct win32_file {
    int used;
    int fd;
};

struct win32_state {
    int active;
    uint64_t exe_base, dll_base, cmdline, ret_stub;
    uint64_t heap_next, heap_end;
    struct win32_file files[WIN32_MAX_FILE_HANDLES];
    struct win32_class classes[WIN32_MAX_CLASSES];
    struct win32_window wins[WIN32_MAX_WINDOWS];
    uint32_t raster[WIN32_MAX_W * WIN32_MAX_H];
    int quit_posted;
    int paint_posted;
    int last_win;          /* most recently created window, for GetMessage */
    uint32_t last_error;   /* GetLastError / SetLastError (v0.1.588) */
    /* upcall state */
    int cb_active;
    int cb_kind;
    uint64_t cb_module;    /* DLL base for a DllMain upcall */
    uint64_t cb_ret;       /* value LoadLibraryA returns after DllMain  */
    struct syscall_frame cb_saved;
};

#define CB_DISPATCH   1
#define CB_UPDATE     2
#define CB_DLL_ATTACH 3
#define CB_DLL_DETACH 4

#define DLL_PROCESS_DETACH 0
#define DLL_PROCESS_ATTACH 1

static struct win32_state st;

static int u_ok(uint64_t addr, uint64_t len, int write);
static int u_read(uint64_t addr, void *dst, uint64_t len);
static int u_write(uint64_t addr, const void *src, uint64_t len);
static uint64_t wt_create_thread(uint64_t start, uint64_t param,
                                 uint64_t lp_tid);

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
};

static struct wthread threads[PE_MAX_WTHREADS];
static int th_cur = -1;
static int th_next_tid = 2;
static int th_started;         /* 1 once CreateThread has run */
static uint8_t th_fx_default[512] __attribute__((aligned(16)));
static int th_thunk_mapped;
static void wt_ready(struct wthread *t, uint64_t ret);

/* Sync objects (v0.1.561): mutex, event, semaphore. Handles start at 0x3000
 * so they never collide with thread handles (the small tid). */
#define WS_MUTEX 1
#define WS_EVENT 2
#define WS_SEM   3
#define WS_MAX   16
struct wsync {
    int used, type, manual, set, count, max, rec;
    uint32_t owner;
    uint64_t handle;
};
static struct wsync wsyncs[WS_MAX];
static uint64_t ws_next_handle = 0x3000;

static struct wsync *ws_find(uint64_t h)
{
    for (unsigned i = 0; i < WS_MAX; i++)
        if (wsyncs[i].used && wsyncs[i].handle == h)
            return &wsyncs[i];
    return NULL;
}

static uint64_t ws_create(int type, int manual, int count, int max,
                          uint32_t owner)
{
    for (unsigned i = 0; i < WS_MAX; i++) {
        if (!wsyncs[i].used) {
            struct wsync *s = &wsyncs[i];
            memset(s, 0, sizeof *s);
            s->used = 1;
            s->type = type;
            s->manual = manual;
            s->count = count;
            s->max = max;
            s->owner = owner;
            s->rec = owner ? 1 : 0;
            s->handle = ws_next_handle++;
            return s->handle;
        }
    }
    return 0;
}

/* Take the object `h` for thread `tid` if it is free/signalled. */
static int ws_try(uint64_t h, uint32_t tid)
{
    struct wsync *s = ws_find(h);
    if (s == NULL)
        return 0;
    if (s->type == WS_MUTEX) {
        if (s->owner == 0) { s->owner = tid; s->rec = 1; return 1; }
        if (s->owner == tid) { s->rec++; return 1; }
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

/* Wake every thread blocked on `h` that can now take the object. */
static void ws_wake(uint64_t h)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
        struct wthread *t = &threads[i];
        if (t->used && t->state == WT_BLOCKED && t->wait_kind == WT_WAIT_SYNC &&
            t->wait_arg == h) {
            if (ws_try(h, (uint32_t)t->tid))
                wt_ready(t, WAIT_OBJECT_0);
        }
    }
}

/* Pages mapped for threads inside the Win32 runtime (thunk page, stacks, TEB
 * and TLS pages). Freed in win32_end(); the PE loader never sees them. */
#define WT_MAX_PAGES (PE_MAX_WTHREADS * (PE_WTHREAD_STACK_PAGES + 4) + 2)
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

/* Wake every thread blocked on `handle` (its target has exited). */
static void wt_wake_waiters(uint64_t handle)
{
    for (unsigned i = 0; i < PE_MAX_WTHREADS; i++) {
        struct wthread *t = &threads[i];
        if (t->used && t->state == WT_BLOCKED && t->wait_kind == WT_WAIT_THREAD &&
            t->wait_arg == handle)
            wt_ready(t, WAIT_OBJECT_0);
    }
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
static int u_ok(uint64_t addr, uint64_t len, int write)
{
    if (len == 0)
        return 1;
    if (!user_range_ok(addr, len))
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
 * drive letter is dropped and relative paths get a leading slash. */
static int win32_normalize_path(const char *raw, char *path, unsigned cap)
{
    unsigned o = 0;
    if (raw[0] != '\0' && raw[1] == ':')
        raw += 2;
    for (unsigned i = 0; raw[i] && o + 2 < cap; i++)
        path[o++] = raw[i] == '\\' ? '/' : raw[i];
    path[o] = '\0';
    if (path[0] != '/') {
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

/* Does a VFS file exist? Used to find a bare DLL name under /apps first. */
static int vfs_file_exists(const char *path)
{
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return 0;
    vfs_close((int)fd);
    return 1;
}

static uint64_t api_create_file(uint64_t upath, uint64_t access, uint64_t disp)
{
    char raw[128], path[128];
    if (u_cstr(upath, raw, sizeof raw) < 0)
        return INVALID_HANDLE_VALUE;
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
            st.raster[y * w->w + x] = rgb;
}

static void raster_text(struct win32_window *w, int x, int y, const char *s,
                        uint32_t rgb)
{
    for (; *s; s++, x += 8) {
        const uint8_t *rows = wc_font8[(unsigned char)*s];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = rows[row];
            int py = y + row;
            if (py < 0 || py >= w->h)
                continue;
            for (int col = 0; col < 8; col++) {
                int px = x + col;
                if (px < 0 || px >= w->w)
                    continue;
                if (bits & (1u << col))
                    st.raster[py * w->w + px] = rgb;
            }
        }
    }
}

static void present_window(struct win32_window *w)
{
    if (w->slot >= 0)
        shell_win32_surface_put(w->slot, st.raster, w->w, w->h);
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
static int win32_system_dll(const char *raw)
{
    const char *base = raw;
    for (const char *p = raw; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    static const char *names[] = { "kernel32.dll", "user32.dll", "gdi32.dll", "win32.dll" };
    for (unsigned n = 0; n < 4; n++) {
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

/* --- Win32 API implementations --------------------------------------- */
static int64_t api_call(struct syscall_frame *f, unsigned id, int *upcalled)
{
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    *upcalled = 0;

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
        uint64_t p = (st.heap_next + 15) & ~15ULL;
        if (p < st.heap_next || p + bytes > st.heap_end || p + bytes < p)
            return 0;
        if (a2 & 8)                    /* HEAP_ZERO_MEMORY */
            memset((void *)(uintptr_t)p, 0, (size_t)bytes);
        st.heap_next = p + bytes;
        return (int64_t)p;
    }
    case WIN32_API_HeapFree:
        return 1;
    case WIN32_API_CreateFileA: {
        int64_t fh = (int64_t)api_create_file(a1, a2, arg_on_stack(f, 5));
        if (fh == -1)
            st.last_error = 2;              /* ERROR_FILE_NOT_FOUND */
        return fh;
    }
    case WIN32_API_ReadFile: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) {
            st.last_error = 6;              /* ERROR_INVALID_HANDLE */
            return 0;
        }
        uint64_t n = a3;
        if (n > 65536)
            n = 65536;
        uint8_t *tmp = kmalloc((size_t)(n ? n : 1));
        if (tmp == NULL)
            return 0;
        int64_t got = vfs_read(fh->fd, tmp, n);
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
        return 1;
    }
    case WIN32_API_WriteFile: {
        if ((int64_t)a1 == (int64_t)STD_OUTPUT_HANDLE ||
            (int64_t)a1 == (int64_t)STD_ERROR_HANDLE)
            return console_emit(a1, a2, a3, a4) ? 1 : 0;
        struct win32_file *fh = file_for(a1);
        if (fh == NULL) {
            st.last_error = 6;              /* ERROR_INVALID_HANDLE */
            return 0;
        }
        uint64_t len = a3;
        if (len > 65536)
            return 0;
        uint8_t *tmp = kmalloc((size_t)(len ? len : 1));
        if (tmp == NULL)
            return 0;
        if (!u_read(a2, tmp, len)) {
            kfree(tmp);
            return 0;
        }
        int64_t w = vfs_write(fh->fd, tmp, len);
        kfree(tmp);
        if (w < 0)
            return 0;
        if (a4 != 0) {
            uint32_t w32 = (uint32_t)w;
            if (!u_write(a4, &w32, 4))
                return 0;
        }
        return 1;
    }
    case WIN32_API_CloseHandle: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL)
            return 0;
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
        return (int64_t)(uint32_t)(timer_ticks() * 10);
    case WIN32_API_GetLastError:
        return (int64_t)st.last_error;
    case WIN32_API_SetLastError:
        st.last_error = (uint32_t)a1;
        return 0;

    /* --- kernel32: dynamic DLL loading (v0.1.547) ---------------------- */
    case WIN32_API_LoadLibraryA: {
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
            /* Windows searches the program's directory first: /apps here. */
            unsigned n = 0;
            const char *dir = "/apps/";
            while (dir[n] && n + 1 < sizeof apps) { apps[n] = dir[n]; n++; }
            for (unsigned i = 0; raw[i] && n + 1 < sizeof apps; i++)
                apps[n++] = raw[i] == '\\' ? '/' : raw[i];
            apps[n] = '\0';
            if (vfs_file_exists(apps))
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
        if (a1 == st.dll_base && a1 != 0) {
            /* v0.1.588: the system DLL handle is not unloaded. */
            serial_write("win32: FreeLibrary system ");
            serial_write_hex(a1);
            serial_write(" ignored\n");
            return 1;
        }
        if (!pe_find_dll(a1, &entry)) {
            serial_write("win32: FreeLibrary unknown handle ");
            serial_write_hex(a1);
            serial_write("\n");
            return 0;
        }
        serial_write("win32: FreeLibrary ");
        serial_write_hex(a1);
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
                copy_str(st.classes[i].name, sizeof st.classes[i].name, name);
                serial_write("win32: RegisterClassA ");
                serial_write(name);
                serial_write("\n");
                return 0xC001 + (int64_t)i;
            }
        }
        return 0;
    }
    case WIN32_API_CreateWindowExA: {
        char clsname[64];
        struct win32_class *cl = NULL;
        if (a2 != 0 && a2 < 0x10000) {
            cl = class_for(a2);
        } else {
            if (u_cstr(a2, clsname, sizeof clsname) < 0)
                return 0;
            for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++)
                if (st.classes[i].used && strcmp(st.classes[i].name, clsname) == 0)
                    cl = &st.classes[i];
        }
        if (cl == NULL)
            return 0;
        char title[64];
        if (u_cstr(a3, title, sizeof title) < 0)
            title[0] = '\0';
        int64_t x = (int32_t)arg_on_stack(f, 5);
        int64_t y = (int32_t)arg_on_stack(f, 6);
        int64_t w = (int32_t)arg_on_stack(f, 7);
        int64_t h = (int32_t)arg_on_stack(f, 8);
        (void)x; (void)y;
        if (w <= 0 || w > WIN32_MAX_W) w = WIN32_MAX_W;
        if (h <= 0 || h > WIN32_MAX_H) h = WIN32_MAX_H;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
            if (st.wins[i].used)
                continue;
            struct win32_window *win = &st.wins[i];
            memset(win, 0, sizeof *win);
            win->used = 1;
            win->hwnd = i + 1;
            win->proc = cl->proc;
            win->w = (int)w;
            win->h = (int)h;
            win->slot = -1;
            win->bg = (cl->brush & 0xFF000000ULL) == 0x01000000ULL
                          ? colorref_to_rgb(cl->brush) : 0x0B1220u;
            copy_str(win->title, sizeof win->title, title);
            win->slot = shell_win32_surface_open(title);
            present_window(win);
            st.last_win = (int)i;
            serial_write("win32: CreateWindowExA hwnd ");
            serial_write_hex(win->hwnd);
            serial_write(" ");
            serial_write_dec((uint64_t)win->w);
            serial_write("x");
            serial_write_dec((uint64_t)win->h);
            serial_write(" title '");
            serial_write(title);
            serial_write("'\n");
            return (int64_t)win->hwnd;
        }
        return 0;
    }
    case WIN32_API_DefWindowProcA: {
        if ((uint32_t)a2 == WM_CLOSE) {
            struct win32_window *w = win_for(a1);
            if (w != NULL)
                w->used = 0;
        }
        return 0;
    }
    case WIN32_API_ShowWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        int prev = w->visible;
        w->visible = 1;
        raster_fill(w, 0, 0, w->w, w->h, w->bg);
        present_window(w);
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
    case WIN32_API_GetMessageA: {
        uint8_t msg[48];
        memset(msg, 0, sizeof msg);
        if (a1 == 0 || !u_ok(a1, sizeof msg, 1))
            return -1;
        uint32_t message;
        uint64_t hwnd = 0;
        if (!st.quit_posted && !st.paint_posted && st.last_win >= 0 &&
            st.wins[st.last_win].used) {
            st.paint_posted = 1;
            message = WM_PAINT;
            hwnd = st.wins[st.last_win].hwnd;
            memcpy(msg, &hwnd, 8);
            memcpy(msg + 8, &message, 4);
            uint32_t t = (uint32_t)(timer_ticks() * 10);
            memcpy(msg + 32, &t, 4);
            if (!u_write(a1, msg, sizeof msg))
                return -1;
            return 1;
        }
        message = WM_QUIT;
        memcpy(msg + 8, &message, 4);
        if (!u_write(a1, msg, sizeof msg))
            return -1;
        return 0;
    }
    case WIN32_API_DispatchMessageA: {
        uint8_t msg[48];
        if (!u_read(a1, msg, sizeof msg))
            return 0;
        uint64_t hwnd = 0, wparam = 0, lparam = 0;
        uint32_t message = 0;
        memcpy(&hwnd, msg, 8);
        memcpy(&message, msg + 8, 4);
        memcpy(&wparam, msg + 16, 8);
        memcpy(&lparam, msg + 24, 8);
        struct win32_window *w = win_for(hwnd);
        if (w == NULL)
            return 0;
        if (start_upcall(f, w, message, wparam, lparam, CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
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
        int32_t r[4] = { 0, 0, w->w, w->h };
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
        int32_t r[4] = { 0, 0, w->w, w->h };
        if (!u_write(a2, r, 16))
            return 0;
        return 1;
    }
    case WIN32_API_InvalidateRect:
        return 1;
    case WIN32_API_DestroyWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL)
            return 0;
        if (w->slot >= 0)
            shell_win32_surface_close(w->slot);
        w->used = 0;
        serial_write("win32: DestroyWindow hwnd ");
        serial_write_hex(a1);
        serial_write("\n");
        return 1;
    }

    /* --- gdi32 --------------------------------------------------------- */
    case WIN32_API_CreateSolidBrush:
        return (int64_t)(0x01000000ULL | (a1 & 0xFFFFFFULL));
    case WIN32_API_FillRect: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL)
            return 0;
        int32_t r[4];
        if (!u_read(a2, r, 16))
            return 0;
        uint32_t rgb = (a3 & 0xFF000000ULL) == 0x01000000ULL
                           ? colorref_to_rgb(a3) : 0xFFFFFFu;
        raster_fill(w, r[0], r[1], r[2], r[3], rgb);
        return 1;
    }
    case WIN32_API_TextOutA: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL)
            return 0;
        char text[256];
        if (u_cstr(a4, text, sizeof text) < 0)
            return 0;
        raster_text(w, (int)(int32_t)a2, (int)(int32_t)a3, text, 0xFFFFFFu);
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
        int code = (int)(uint32_t)a1;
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
            return 0;
        }
        if (!wt_switch(f)) {
            serial_write("win32: last thread exited\n");
            usermode_exit(code);
        }
        *upcalled = 1;
        return 0;
    }
    case WIN32_API_WaitForSingleObject: {
        uint64_t h = a1;
        uint64_t ms = a2;
        struct wthread *t = wt_find_handle(h);
        if (t == NULL) {
            if (ws_find(h) == NULL)
                return (int64_t)WAIT_FAILED;
            if (ws_try(h, wt_tid())) {
                serial_write("win32: WaitForSingleObject sync acquired\n");
                return (int64_t)WAIT_OBJECT_0;
            }
            if (ms == 0)
                return (int64_t)WAIT_TIMEOUT;
            uint64_t ds = 0;
            if (ms != WAIT_INFINITE) {
                uint64_t ts = (ms + 9) / 10;
                ds = timer_ticks() + (ts ? ts : 1);
            }
            serial_write("win32: WaitForSingleObject sync blocks tid ");
            serial_write_dec((uint64_t)wt_tid());
            serial_write("\n");
            wt_block_and_switch(f, WT_WAIT_SYNC, h, ds, WAIT_TIMEOUT);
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
        uint32_t owner = (a2 != 0) ? (uint32_t)wt_tid() : 0;
        uint64_t h = ws_create(WS_MUTEX, 0, 0, 0, owner);
        if (h != 0) {
            serial_write("win32: CreateMutexA -> handle ");
            serial_write_hex(h);
            serial_write("\n");
        }
        return (int64_t)h;
    }
    case WIN32_API_ReleaseMutex: {
        struct wsync *s = ws_find(a1);
        if (s == NULL || s->type != WS_MUTEX || s->owner != (uint32_t)wt_tid())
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
        uint64_t h = ws_create(WS_EVENT, a2 != 0, 0, 0, 0);
        if (h != 0) {
            struct wsync *s = ws_find(h);
            s->set = (a3 != 0);
            serial_write("win32: CreateEventA -> handle ");
            serial_write_hex(h);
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
    case WIN32_API_CreateSemaphoreA: {
        int init = (int)(int32_t)a2, max = (int)(int32_t)a3;
        if (init < 0 || max <= 0 || init > max)
            return 0;
        uint64_t h = ws_create(WS_SEM, 0, init, max, 0);
        if (h != 0) {
            serial_write("win32: CreateSemaphoreA -> handle ");
            serial_write_hex(h);
            serial_write("\n");
        }
        return (int64_t)h;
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

/* --- entry points ---------------------------------------------------- */
void win32_begin(const struct win32_run_info *info)
{
    memset(&st, 0, sizeof st);
    memset(threads, 0, sizeof threads);
    memset(wsyncs, 0, sizeof wsyncs);
    ws_next_handle = 0x3000;
    wt_fx_save(th_fx_default);
    th_cur = 0;
    th_next_tid = 2;
    th_started = 0;
    th_thunk_mapped = 0;
    wt_npages = 0;
    threads[0].used = 1;
    threads[0].state = WT_RUNNING;
    threads[0].tid = 1;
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
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        st.wins[i].used = 0;
        st.wins[i].slot = -1;
    }
}

void win32_end(void)
{
    for (unsigned i = 0; i < WIN32_MAX_FILE_HANDLES; i++) {
        if (st.files[i].used) {
            vfs_close(st.files[i].fd);
            st.files[i].used = 0;
        }
    }
    memset(threads, 0, sizeof threads);
    wt_free_pages();
    th_cur = -1;
    th_started = 0;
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
    uint64_t result = f->rax;
    int kind = st.cb_kind;
    uint64_t module = st.cb_module;
    uint64_t cb_ret = st.cb_ret;
    struct syscall_frame saved = st.cb_saved;
    st.cb_active = 0;
    st.cb_module = 0;
    *f = saved;
    int64_t ret = 1;
    if (kind == CB_DISPATCH) {
        ret = (int64_t)result;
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
