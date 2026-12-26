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
    case WIN32_API_CreateFileA:
        return (int64_t)api_create_file(a1, a2, arg_on_stack(f, 5));
    case WIN32_API_ReadFile: {
        struct win32_file *fh = file_for(a1);
        if (fh == NULL)
            return 0;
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
        if (fh == NULL)
            return 0;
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
    case WIN32_API_GetTickCount:
        return (int64_t)(uint32_t)(timer_ticks() * 10);

    /* --- kernel32: dynamic DLL loading (v0.1.547) ---------------------- */
    case WIN32_API_LoadLibraryA: {
        char raw[128], norm[128], apps[160];
        if (u_cstr(a1, raw, sizeof raw) < 0 || raw[0] == '\0')
            return 0;
        if (win32_normalize_path(raw, norm, sizeof norm) != 0)
            return 0;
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
            return 0;
        }
        serial_write(" -> ");
        if (addr != 0) {
            serial_write_hex(addr);
            serial_write("\n");
            return (int64_t)addr;
        }
        serial_write("failed\n");
        return 0;
    }
    case WIN32_API_FreeLibrary: {
        uint64_t entry = 0;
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
    default:
        serial_write("win32: unknown api ");
        serial_write_dec(id);
        serial_write("\n");
        return 0;
    }
}

/* --- entry points ---------------------------------------------------- */
void win32_begin(const struct win32_run_info *info)
{
    memset(&st, 0, sizeof st);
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
    st.active = 0;
}

int64_t win32_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    int upcalled = 0;
    int64_t r = api_call(f, id, &upcalled);
    if (upcalled)
        return 0;              /* f is rewritten: iretq enters the procedure */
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
