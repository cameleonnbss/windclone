/* WindClone — the PE32+ loader that actually runs a Windows program (v0.1.508).
 *
 * pe.c read a PE header and said what the file was. This file maps it:
 *
 *   1. parse the headers (PE32+, AMD64, executable or DLL);
 *   2. map the image with fresh user pages at PE_LOAD_BASE (0x40000000), copy the headers
 *      and every section, zero the .bss tail by mapping zeroed frames;
 *   3. apply base relocations (DIR64 and HIGHLOW) when the image does not land
 *      at its preferred ImageBase — a real Windows exe prefers 0x140000000,
 *      which is outside the 2 GiB user window, so the relocation path is the
 *      one that actually runs;
 *   4. map /win32/win32.dll (a real PE32+ DLL built from win32_api.h), parse
 *      its export directory and bind every import of the program by name (or
 *      ordinal) into the program's IAT;
 *   5. set up basic TLS: copy the template into a fresh block, point the TLS
 *      index at it, build a minimal TEB/PEB, set IA32_GS_BASE, and arrange
 *      for the TLS callbacks to run before the entry point;
 *   6. map a zeroed stack, a heap window, the command-line page and a thunk
 *      page that calls the callbacks and the entry point in the Windows x64
 *      ABI (16-byte stack alignment, return address on the stack), then enter
 *      ring 3 with usermode_enter().
 *
 * Section protections are applied after imports and relocations: a section
 * without IMAGE_SCN_MEM_WRITE gets PTE_USER without PTE_WRITE. Every page the
 * run claimed is unmapped and freed when the program exits or when loading
 * fails, so the next program starts with a clean user window — the same
 * discipline the ELF loader follows.
 *
 * The loader refuses what it cannot do honestly: 32-bit or ARM images, DLLs
 * as programs, unknown DLL names, missing exports, unsupported relocation
 * types, forwarder exports and images larger than PE_MAX_IMAGE.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "win32.h"
#include "win32_api.h"
#include "usermode.h"
#include "vfs.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"
#include "kmalloc.h"
#include "pe.h"
#include "timer.h"
#include "gdt.h"
#include "proc.h"

#define PE_MAX_IMAGE     (16 * 1024 * 1024)
#define PE_MAX_FILE      (16 * 1024 * 1024)
#define PE_MAX_PAGES     4096
#define PE_MAX_SECTIONS  32
#define PE_MAX_IMPORT_FUNCS 256
#define PE_MAX_TLS_CB    8

#define DIR_EXPORT   0
#define DIR_IMPORT   1
#define DIR_RESOURCE 2
#define DIR_BASEREL  5
#define DIR_TLS      9
#define DIR_DELAY    13

#define IMAGE_FILE_DLL            0x2000
#define IMAGE_SCN_MEM_EXECUTE     0x20000000u
#define IMAGE_SCN_MEM_WRITE       0x80000000u
#define IMAGE_REL_BASED_ABSOLUTE  0
#define IMAGE_REL_BASED_HIGHLOW   3
#define IMAGE_REL_BASED_DIR64     10

extern void usermode_enter(uint64_t entry, uint64_t user_rsp,
                           uint64_t argc, uint64_t argv, uint64_t auxv);

/* --- page bookkeeping ------------------------------------------------ */
struct pe_page {
    uint64_t va;
    uint64_t phys;
};

static struct pe_page pe_pages[PE_MAX_PAGES];
static unsigned pe_npages;

static void pe_dyn_reset(void);

/* Unmap and free every page in [base, base + size). Used by FreeLibrary and
 * by a failed dynamic DLL load; the exe's own pages are never in that range. */
static void pe_unmap_range(uint64_t base, uint64_t size)
{
    uint64_t end = base + size;
    unsigned w = 0;
    for (unsigned i = 0; i < pe_npages; i++) {
        if (pe_pages[i].va >= base && pe_pages[i].va < end) {
            paging_unmap_page(pe_pages[i].va);
            pmm_free_frame(pe_pages[i].phys);
        } else {
            pe_pages[w++] = pe_pages[i];
        }
    }
    pe_npages = w;
}

/* Base and size of the running exe: resource lookups use them (0.1.769). */
static uint64_t g_exe_base;
static uint32_t g_exe_size;
/* Lot 10: path of the exe currently running, for LoadLibrary next to the exe. */
static char g_exe_path[256];

const char *pe_exe_path(void)
{
    return g_exe_path;
}

static void pe_unmap_all(void)
{
    for (unsigned i = 0; i < pe_npages; i++) {
        paging_unmap_page(pe_pages[i].va);
        pmm_free_frame(pe_pages[i].phys);
    }
    pe_npages = 0;
    pe_dyn_reset();
}

/* Claim `count` fresh zeroed pages at `va`, writable by ring 3 and by the
 * kernel while the image is being built. Returns 0 or -1. */
static int pe_map_frames(uint64_t va, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        if (pe_npages >= PE_MAX_PAGES)
            return -1;
        uint64_t phys = pmm_alloc_frame();
        if (phys == 0)
            return -1;
        memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 4096);
        paging_map_page(va + (uint64_t)i * 4096, phys, PTE_WRITE | PTE_USER);
        pe_pages[pe_npages].va = va + (uint64_t)i * 4096;
        pe_pages[pe_npages].phys = phys;
        pe_npages++;
    }
    return 0;
}

/* --- little-endian field reads on the mapped image ------------------- */
static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t g32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t g64(const uint8_t *p)
{
    return (uint64_t)g32(p) | ((uint64_t)g32(p + 4) << 32);
}
static void p32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void p64(uint8_t *p, uint64_t v)
{
    p32(p, (uint32_t)v); p32(p + 4, (uint32_t)(v >> 32));
}

static int ci_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
        if (ca == '\0')
            return 1;
    }
}

static void reject(const char *path, const char *why)
{
    serial_write("pe: refused ");
    serial_write(path);
    serial_write(" - ");
    serial_write(why);
    serial_write("\n");
}

/* --- file reading ---------------------------------------------------- */
static uint8_t *read_file(const char *path, unsigned *len_out)
{
    int64_t fd = vfs_open(path);
    if (fd < 0)
        return NULL;
    int64_t sz = vfs_size((int)fd);
    if (sz <= 0 || sz > PE_MAX_FILE) {
        vfs_close((int)fd);
        return NULL;
    }
    uint8_t *buf = kmalloc((size_t)sz);
    if (buf == NULL) {
        vfs_close((int)fd);
        return NULL;
    }
    int64_t got = vfs_read((int)fd, buf, (uint64_t)sz);
    vfs_close((int)fd);
    if (got != sz) {
        kfree(buf);
        return NULL;
    }
    *len_out = (unsigned)sz;
    return buf;
}

/* --- PE header ------------------------------------------------------- */
struct pe_hdr {
    uint16_t machine, nsec, characteristics;
    uint32_t entry, image_size, headers_size, subsystem;
    uint64_t preferred;
    uint32_t nrva;
    uint32_t dd[16][2];        /* rva, size */
    uint32_t sec_off;          /* file offset of the section table */
};

static int parse_hdr(const uint8_t *d, unsigned len, struct pe_hdr *h)
{
    if (len < 0x40 || d[0] != 'M' || d[1] != 'Z')
        return -1;
    uint32_t lfanew = g32(d + 0x3C);
    if (lfanew < 0x40 || lfanew + 24 > len)
        return -1;
    if (d[lfanew] != 'P' || d[lfanew + 1] != 'E' || d[lfanew + 2] || d[lfanew + 3])
        return -1;
    h->machine = g16(d + lfanew + 4);
    h->nsec = g16(d + lfanew + 6);
    h->characteristics = g16(d + lfanew + 22);
    uint16_t optsize = g16(d + lfanew + 20);
    unsigned opt = lfanew + 24;
    if (optsize < 240 || opt + optsize > len)
        return -1;
    if (g16(d + opt) != 0x20B)
        return -1;
    h->entry = g32(d + opt + 16);
    h->preferred = g64(d + opt + 24);
    h->image_size = g32(d + opt + 56);
    h->headers_size = g32(d + opt + 60);
    h->subsystem = g16(d + opt + 68);
    h->nrva = g32(d + opt + 108);
    if (h->nrva > 16)
        h->nrva = 16;
    for (unsigned i = 0; i < 16; i++) {
        if (i < h->nrva) {
            h->dd[i][0] = g32(d + opt + 112 + i * 8);
            h->dd[i][1] = g32(d + opt + 112 + i * 8 + 4);
        } else {
            h->dd[i][0] = 0;
            h->dd[i][1] = 0;
        }
    }
    h->sec_off = opt + optsize;
    if (h->machine != 0x8664 || h->nsec == 0 || h->nsec > PE_MAX_SECTIONS)
        return -1;
    if (h->image_size == 0 || h->image_size > PE_MAX_IMAGE)
        return -1;
    if (h->headers_size == 0 || h->headers_size > h->image_size)
        return -1;
    if (h->entry >= h->image_size)
        return -1;
    if ((uint64_t)h->sec_off + (uint64_t)h->nsec * 40 > len)
        return -1;
    return 0;
}

struct pe_module {
    uint64_t base;
    uint64_t preferred;
    uint32_t image_size, entry;
    uint32_t nreloc;
    struct pe_hdr h;
};

/* Copy headers + sections into freshly mapped pages at `base`. */
static int map_image(const uint8_t *data, unsigned len, uint64_t base,
                     struct pe_module *m)
{
    if (parse_hdr(data, len, &m->h) != 0)
        return -1;
    m->base = base;
    m->preferred = m->h.preferred;
    m->image_size = m->h.image_size;
    m->entry = m->h.entry;
    m->nreloc = 0;

    unsigned pages = (m->image_size + 4095u) / 4096u;
    if (pe_map_frames(base, pages) != 0)
        return -1;

    uint8_t *img = (uint8_t *)(uintptr_t)base;
    unsigned hcopy = m->h.headers_size < len ? m->h.headers_size : len;
    memcpy(img, data, hcopy);

    for (unsigned i = 0; i < m->h.nsec; i++) {
        unsigned sh = m->h.sec_off + i * 40;
        uint32_t vsize = g32(data + sh + 8);
        uint32_t va = g32(data + sh + 12);
        uint32_t rawsize = g32(data + sh + 16);
        uint32_t rawptr = g32(data + sh + 20);
        uint32_t copy = rawsize;
        if (vsize != 0 && vsize < copy)
            copy = vsize;
        if (copy == 0)
            continue;
        if ((uint64_t)va + copy > m->image_size)
            return -1;
        if ((uint64_t)rawptr + copy > len)
            return -1;
        memcpy(img + va, data + rawptr, copy);
    }
    return 0;
}

/* Apply base relocations. delta is base - preferred. Returns 0 or -1. */
static int relocate_image(struct pe_module *m, int *bad)
{
    uint64_t delta = m->base - m->preferred;
    *bad = 0;
    if (delta == 0)
        return 0;
    uint32_t rel_rva = m->h.dd[DIR_BASEREL][0];
    uint32_t rel_size = m->h.dd[DIR_BASEREL][1];
    if (rel_rva == 0 || rel_size < 8) {
        *bad = 1;
        return -1;
    }
    if ((uint64_t)rel_rva + rel_size > m->image_size)
        return -1;
    uint8_t *img = (uint8_t *)(uintptr_t)m->base;
    uint32_t pos = 0;
    while (pos + 8 <= rel_size) {
        const uint8_t *blk = img + rel_rva + pos;
        uint32_t page = g32(blk);
        uint32_t size = g32(blk + 4);
        if (size < 8 || pos + size > rel_size || size > 0x10000)
            return -1;
        unsigned n = (size - 8) / 2;
        for (unsigned k = 0; k < n; k++) {
            uint16_t e = g16(blk + 8 + k * 2);
            uint32_t type = e >> 12;
            uint32_t rva = page + (e & 0xFFF);
            if (type == IMAGE_REL_BASED_ABSOLUTE)
                continue;
            if (type == IMAGE_REL_BASED_DIR64) {
                if ((uint64_t)rva + 8 > m->image_size)
                    return -1;
                p64(img + rva, g64(img + rva) + delta);
            } else if (type == IMAGE_REL_BASED_HIGHLOW) {
                if ((uint64_t)rva + 4 > m->image_size)
                    return -1;
                p32(img + rva, g32(img + rva) + (uint32_t)(int32_t)delta);
            } else {
                return -1;
            }
            m->nreloc++;
        }
        pos += size;
    }
    return 0;
}

/* Apply final protections from the section flags (v0.1.591):
 *   MEM_WRITE  -> RW (PTE_WRITE)
 *   MEM_EXECUTE -> executable (no PTE_NX); every other page gets PTE_NX.
 * A page shared by two sections takes the union of both flags; the PE headers
 * page and holes between sections stay read-only and no-execute. */
static void protect_image(const uint8_t *data, const struct pe_module *m)
{
    unsigned pages = (m->image_size + 4095u) / 4096u;
    unsigned n_rx = 0, n_rw = 0, n_ro = 0;
    for (unsigned p = 0; p < pages; p++) {
        uint64_t start = m->base + (uint64_t)p * 4096;
        int writable = 0, exec = 0;
        for (unsigned i = 0; i < m->h.nsec; i++) {
            unsigned sh = m->h.sec_off + i * 40;
            uint32_t vsize = g32(data + sh + 8);
            uint32_t va = g32(data + sh + 12);
            uint32_t rawsize = g32(data + sh + 16);
            uint32_t chars = g32(data + sh + 36);
            uint32_t span = vsize > rawsize ? vsize : rawsize;
            if (span == 0)
                continue;
            uint64_t s0 = m->base + va;
            uint64_t s1 = s0 + span;
            if (start + 4096 <= s0 || start >= s1)
                continue;
            if (chars & IMAGE_SCN_MEM_WRITE)
                writable = 1;
            if (chars & IMAGE_SCN_MEM_EXECUTE)
                exec = 1;
        }
        uint64_t phys = paging_translate(start);
        if (phys == 0)
            continue;
        uint64_t flags = PTE_USER | (writable ? PTE_WRITE : 0) |
                         (exec ? 0 : PTE_NX);
        paging_map_page(start, phys & PTE_ADDR_MASK, flags);
        if (exec && !writable)
            n_rx++;
        else if (writable && !exec)
            n_rw++;
        else
            n_ro++;
    }
    serial_write("pe: memory protections rx=");
    serial_write_dec(n_rx);
    serial_write(" rw=");
    serial_write_dec(n_rw);
    serial_write(" ro=" );
    serial_write_dec(n_ro);
    serial_write(" (nx=1)\n");
}

static int pe_dll_known(const char *dll);

/* --- export table of WIN32.DLL --------------------------------------- */
struct pe_exports {
    uint64_t base;
    uint32_t image_size;
    uint32_t exp_rva, exp_size;
    uint32_t nfuncs, nnames, base_ord;
    uint32_t funcs, names, ords;
};

static int read_exports(const struct pe_module *dll, struct pe_exports *ex)
{
    uint32_t rva = dll->h.dd[DIR_EXPORT][0];
    uint32_t size = dll->h.dd[DIR_EXPORT][1];
    if (rva == 0 || size < 40 || (uint64_t)rva + 40 > dll->image_size)
        return -1;
    const uint8_t *ed = (const uint8_t *)(uintptr_t)(dll->base + rva);
    ex->base = dll->base;
    ex->image_size = dll->image_size;
    ex->exp_rva = rva;
    ex->exp_size = size;
    ex->base_ord = g32(ed + 16);
    ex->nfuncs = g32(ed + 20);
    ex->nnames = g32(ed + 24);
    ex->funcs = g32(ed + 28);
    ex->names = g32(ed + 32);
    ex->ords = g32(ed + 36);
    if (ex->nfuncs == 0 || ex->nnames == 0 || ex->nnames > 4096)
        return -1;
    if ((uint64_t)ex->funcs + (uint64_t)ex->nfuncs * 4 > dll->image_size)
        return -1;
    if ((uint64_t)ex->names + (uint64_t)ex->nnames * 4 > dll->image_size)
        return -1;
    if ((uint64_t)ex->ords + (uint64_t)ex->nnames * 2 > dll->image_size)
        return -1;
    return 0;
}

static uint32_t export_rva(const struct pe_exports *ex, unsigned idx)
{
    const uint8_t *p = (const uint8_t *)(uintptr_t)(ex->base + ex->funcs + idx * 4);
    return g32(p);
}

/* Forward declaration of the dynamic DLL table for forwarded exports. */
struct pe_dyn_dll {
    int used;
    int refs;                   /* LoadLibrary count (v0.1.873) */
    char name[64];              /* basename, for forwarded exports */
    char path[256];             /* VFS path it was loaded from */
    struct pe_module m;
    struct pe_exports ex;
};
static struct pe_dyn_dll pe_dyn[PE_MAX_DYNDLLS];
static struct pe_exports g_win_ex;      /* exports of WIN32.DLL, for imports */
static int g_win_ex_ok;

static uint64_t export_resolve_name(const struct pe_exports *ex,
                                    const char *name, int depth);
static uint64_t export_resolve_ord(const struct pe_exports *ex, unsigned ord,
                                   int depth);

static uint64_t export_by_name(const struct pe_exports *ex, const char *name)
{
    return export_resolve_name(ex, name, 0);
}

static uint64_t export_by_ordinal(const struct pe_exports *ex, unsigned ord)
{
    return export_resolve_ord(ex, ord, 0);
}

/* Compare two module names without the directory and without a trailing
 * ".dll", case-insensitively (KERNEL32 = kernel32.dll). */
static int dll_name_same(const char *a, const char *b)
{
    while (*a == '.' || *a == '/' || *a == '\\') a++;
    while (*b == '.' || *b == '/' || *b == '\\') b++;
    unsigned la = 0, lb = 0;
    while (a[la]) la++;
    while (b[lb]) lb++;
    if (la > 4) {
        const char *e = a + la - 4;
        if ((e[0] == '.') && (e[1] == 'd' || e[1] == 'D') &&
            (e[2] == 'l' || e[2] == 'L') && (e[3] == 'l' || e[3] == 'L'))
            la -= 4;
    }
    if (lb > 4) {
        const char *e = b + lb - 4;
        if ((e[0] == '.') && (e[1] == 'd' || e[1] == 'D') &&
            (e[2] == 'l' || e[2] == 'L') && (e[3] == 'l' || e[3] == 'L'))
            lb -= 4;
    }
    if (la != lb)
        return 0;
    for (unsigned i = 0; i < la; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb)
            return 0;
    }
    return 1;
}

/* Forwarded export ("KERNEL32.Sleep" or "OTHER.#12"). The algorithm follows
 * Wine's find_forwarded_export() (dlls/ntdll/loader.c, LGPL-2.1), adapted to
 * this loader: every known system DLL is an alias of WIN32.DLL and home DLLs
 * live in the pe_dyn slots. */
static uint64_t export_forward(const struct pe_exports *ex, uint32_t frva,
                               int depth)
{
    if (depth >= 8 || frva < ex->exp_rva ||
        frva >= ex->exp_rva + ex->exp_size || frva >= ex->image_size)
        return 0;
    const char *fwd = (const char *)(uintptr_t)(ex->base + frva);
    uint32_t limit = ex->exp_size - (frva - ex->exp_rva);
    uint32_t end = 0;
    while (end < limit && fwd[end] != '\0')
        end++;
    if (end == 0 || end >= limit)
        return 0;
    int dot = -1;
    for (int i = (int)end - 1; i > 0; i--)
        if (fwd[i] == '.') { dot = i; break; }
    if (dot <= 0 || dot + 1 >= (int)end)
        return 0;
    char mod[64], sym[160];
    unsigned ml = (unsigned)dot;
    if (ml >= sizeof mod) return 0;
    for (unsigned i = 0; i < ml; i++)
        mod[i] = fwd[i];
    mod[ml] = '\0';
    unsigned sl = end - (unsigned)dot - 1;
    if (sl == 0 || sl >= sizeof sym) return 0;
    for (unsigned i = 0; i < sl; i++)
        sym[i] = fwd[dot + 1 + (int)i];
    sym[sl] = '\0';

    const struct pe_exports *target = NULL;
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && pe_dyn[i].name[0] &&
            dll_name_same(pe_dyn[i].name, mod)) {
            target = &pe_dyn[i].ex;
            break;
        }
    }
    if (target == NULL && g_win_ex_ok) {
        /* Forwarders name the target without ".dll" (KERNEL32.Sleep). */
        char moddll[80];
        unsigned ml2 = 0;
        while (mod[ml2] && ml2 + 5 < sizeof moddll) {
            moddll[ml2] = mod[ml2];
            ml2++;
        }
        moddll[ml2] = '\0';
        int has_dot = 0;
        for (unsigned i = 0; i < ml2; i++)
            if (moddll[i] == '.') has_dot = 1;
        if (!has_dot) {
            moddll[ml2++] = '.';
            moddll[ml2++] = 'd';
            moddll[ml2++] = 'l';
            moddll[ml2++] = 'l';
            moddll[ml2] = '\0';
        }
        if (pe_dll_known(moddll) || dll_name_same(mod, "win32.dll"))
            target = &g_win_ex;
    }
    if (target == NULL || target == ex)
        return 0;
    if (sym[0] == '#') {
        unsigned ord = 0;
        if (sym[1] == '\0') return 0;
        for (unsigned i = 1; sym[i]; i++) {
            if (sym[i] < '0' || sym[i] > '9') return 0;
            ord = ord * 10 + (unsigned)(sym[i] - '0');
            if (ord > 65535) return 0;
        }
        return export_resolve_ord(target, ord, depth + 1);
    }
    return export_resolve_name(target, sym, depth + 1);
}

static uint64_t export_resolve_name(const struct pe_exports *ex,
                                    const char *name, int depth)
{
    for (unsigned i = 0; i < ex->nnames; i++) {
        const uint8_t *np = (const uint8_t *)(uintptr_t)(ex->base + ex->names + i * 4);
        uint32_t nrva = g32(np);
        if (nrva == 0 || nrva >= ex->image_size)
            continue;
        const char *fn = (const char *)(uintptr_t)(ex->base + nrva);
        if (!ci_eq(fn, name))
            continue;
        const uint8_t *op = (const uint8_t *)(uintptr_t)(ex->base + ex->ords + i * 2);
        unsigned idx = g16(op);
        if (idx >= ex->nfuncs)
            return 0;
        uint32_t frva = export_rva(ex, idx);
        if (frva == 0)
            return 0;
        if (frva >= ex->exp_rva && frva < ex->exp_rva + ex->exp_size)
            return export_forward(ex, frva, depth);
        return ex->base + frva;
    }
    return 0;
}

static uint64_t export_resolve_ord(const struct pe_exports *ex, unsigned ord,
                                   int depth)
{
    if (ord < ex->base_ord)
        return 0;
    unsigned idx = ord - ex->base_ord;
    if (idx >= ex->nfuncs)
        return 0;
    uint32_t frva = export_rva(ex, idx);
    if (frva == 0)
        return 0;
    if (frva >= ex->exp_rva && frva < ex->exp_rva + ex->exp_size)
        return export_forward(ex, frva, depth);
    return ex->base + frva;
}

/* --- dynamically loaded DLLs (v0.1.547) ------------------------------ */
/* v0.1.662: noms de DLL systeme acceptes, dont la famille UCRT. */
static int pe_dll_known(const char *dll)
{
    static const char *names[] = { "kernel32.dll", "user32.dll", "gdi32.dll",
        "winmm.dll", "advapi32.dll", "ntdll.dll", "ws2_32.dll", "win32.dll",
        "bcryptprimitives.dll", "bcrypt.dll", "shlwapi.dll", "ucrtbase.dll",
        "dinput8.dll", "shell32.dll", "comdlg32.dll", "comctl32.dll",
        "ole32.dll", "oleaut32.dll", "windowscodecs.dll", "msimg32.dll",
        "dwmapi.dll", "msvcrt.dll", "vcruntime140.dll", "vcruntime140_1.dll",
        "msvcp140.dll", "gdiplus.dll", "uuid.dll", "shcore.dll", "version.dll" };
    for (unsigned n = 0; n < sizeof names / sizeof names[0]; n++)
        if (ci_eq(dll, names[n]))
            return 1;
    const char *pfx = "api-ms-win-crt-";
    const char *p = dll;
    while (*pfx) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != *pfx) return 0;
        p++; pfx++;
    }
    return 1;
}

static void pe_dyn_reset(void)
{
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++)
        pe_dyn[i].used = 0;
    g_win_ex_ok = 0;
    g_exe_base = 0;
    g_exe_size = 0;
}

/* --- imports --------------------------------------------------------- */
/* Resolve one import thunk (name or ordinal) against `ex`. Shared by normal
 * imports, delay imports (0.1.591) and every DLL, so ordinal handling exists
 * in one place. `img` is the mapped image being patched. */
static int resolve_import(struct pe_module *mod, const struct pe_exports *ex,
                          const char *dll, uint64_t val, uint64_t *addr)
{
    if (val & 0x8000000000000000ULL) {
        unsigned ord = (unsigned)(val & 0xFFFF);
        *addr = export_by_ordinal(ex, ord);
        if (*addr == 0) {
            serial_write("pe: unresolved import ordinal ");
            serial_write(dll);
            serial_write("#");
            serial_write_dec(ord);
            serial_write("\n");
            return -1;
        }
        return 0;
    }
    uint32_t nr = (uint32_t)(val & 0x7FFFFFFFULL);
    if ((uint64_t)nr + 2 >= mod->image_size)
        return -1;
    const char *fn = (const char *)(uintptr_t)(mod->base + nr + 2);
    *addr = export_by_name(ex, fn);
    if (*addr == 0) {
        serial_write("pe: unresolved import ");
        serial_write(dll);
        serial_write("!");
        serial_write(fn);
        serial_write("\n");
        return -1;
    }
    return 0;
}

static int bind_imports(const struct pe_module *mod, const struct pe_exports *ex,
                        const char *who)
{
    const struct pe_module *exe = mod;
    uint32_t imp_rva = exe->h.dd[DIR_IMPORT][0];
    if (imp_rva == 0)
        return 0;
    if (imp_rva >= exe->image_size)
        return -1;
    uint8_t *img = (uint8_t *)(uintptr_t)exe->base;
    unsigned total = 0;
    for (unsigned d = 0; d < 64; d++) {
        uint64_t at = (uint64_t)imp_rva + d * 20;
        if (at + 20 > exe->image_size)
            return -1;
        uint32_t oft = g32(img + at);
        uint32_t name_rva = g32(img + at + 12);
        uint32_t ft = g32(img + at + 16);
        if (name_rva == 0 && ft == 0)
            break;
        if (name_rva == 0 || name_rva >= exe->image_size || ft == 0)
            return -1;
        const char *dll = (const char *)(uintptr_t)(exe->base + name_rva);
        int known = pe_dll_known(dll);
        const struct pe_exports *dex = ex;
        int dyn_import = 0;
        if (!known) {
            /* v0.1.873: an import from another loaded home DLL resolves
             * against that module's export table (by name or by ordinal). */
            for (unsigned k = 0; k < PE_MAX_DYNDLLS; k++) {
                if (pe_dyn[k].used && pe_dyn[k].name[0] &&
                    dll_name_same(pe_dyn[k].name, dll)) {
                    dex = &pe_dyn[k].ex;
                    dyn_import = 1;
                    break;
                }
            }
            if (!dyn_import) {
                serial_write("pe: unsupported DLL ");
                serial_write(dll);
                serial_write("\n");
                return -1;
            }
        }
        uint32_t thunk_rva = oft != 0 ? oft : ft;
        unsigned dyn_count = 0;
        for (unsigned j = 0; j < 512; j++) {
            uint64_t t = (uint64_t)thunk_rva + j * 8;
            if (t + 8 > exe->image_size)
                return -1;
            uint64_t val = g64(img + t);
            if (val == 0)
                break;
            uint64_t addr;
            if (resolve_import((struct pe_module *)mod, dex, dll, val, &addr) != 0)
                return -1;
            uint64_t slot = (uint64_t)ft + j * 8;
            if (slot + 8 > exe->image_size)
                return -1;
            p64(img + slot, addr);
            total++;
            dyn_count++;
            if (total > PE_MAX_IMPORT_FUNCS)
                return -1;
        }
        if (dyn_import) {
            serial_write("pe: resolved ");
            serial_write_dec(dyn_count);
            serial_write(" imports");
            if (who != NULL) {
                serial_write(" for ");
                serial_write(who);
            }
            serial_write(" from ");
            serial_write(dll);
            serial_write(" at ");
            serial_write_hex(dex->base);
            serial_write("\n");
        }
    }
    serial_write("pe: resolved ");
    serial_write_dec(total);
    serial_write(" imports");
    if (who != NULL) {
        serial_write(" for ");
        serial_write(who);
    }
    serial_write(" from win32.dll at ");
    serial_write_hex(ex->base);
    serial_write("\n");
    return 0;
}

/* --- delay-load imports (v0.1.591) ----------------------------------- */
/* Data directory 13: an array of IMAGE_DELAYLOAD_DESCRIPTOR (32 bytes each).
 * The fields are RVAs when Attributes bit 0 is set (the modern linker form,
 * PE32+ included); old VA-based descriptors are refused explicitly. The
 * loader binds the delay INT against WIN32.DLL right away and fills the delay
 * IAT with the resolved addresses, so a genuine delay-import table (including
 * ordinal entries) runs without needing a __delayLoadHelper2 stub. The
 * module-handle slot, when present, receives the WIN32.DLL handle. */
static int bind_delay_imports(struct pe_module *mod, const struct pe_exports *ex,
                              const char *who)
{
    uint32_t drva = mod->h.dd[DIR_DELAY][0];
    if (drva == 0)
        return 0;
    if (drva >= mod->image_size)
        return -1;
    uint8_t *img = (uint8_t *)(uintptr_t)mod->base;
    unsigned total = 0, ndesc = 0;
    for (unsigned d = 0; d < 64; d++) {
        uint64_t at = (uint64_t)drva + d * 32;
        if (at + 32 > mod->image_size)
            return -1;
        uint32_t attrs = g32(img + at);
        uint32_t name_rva = g32(img + at + 4);
        uint32_t modh_rva = g32(img + at + 8);
        uint32_t iat_rva = g32(img + at + 12);
        uint32_t int_rva = g32(img + at + 16);
        if (attrs == 0 && name_rva == 0 && iat_rva == 0 && int_rva == 0)
            break;
        if (!(attrs & 1)) {
            serial_write("pe: delay descriptor without RVA attributes\n");
            return -1;
        }
        if (name_rva == 0 || name_rva >= mod->image_size ||
            iat_rva == 0 || int_rva == 0)
            return -1;
        const char *dll = (const char *)(uintptr_t)(mod->base + name_rva);
        int known = pe_dll_known(dll);
        if (!known) {
            serial_write("pe: unsupported delay DLL ");
            serial_write(dll);
            serial_write("\n");
            return -1;
        }
        for (unsigned j = 0; j < 512; j++) {
            uint64_t t = (uint64_t)int_rva + j * 8;
            if (t + 8 > mod->image_size)
                return -1;
            uint64_t val = g64(img + t);
            if (val == 0)
                break;
            uint64_t addr;
            if (resolve_import(mod, ex, dll, val, &addr) != 0)
                return -1;
            uint64_t slot = (uint64_t)iat_rva + j * 8;
            if (slot + 8 > mod->image_size)
                return -1;
            p64(img + slot, addr);
            total++;
            if (total > PE_MAX_IMPORT_FUNCS)
                return -1;
        }
        if (modh_rva != 0) {
            if ((uint64_t)modh_rva + 8 > mod->image_size)
                return -1;
            p64(img + modh_rva, ex->base);
        }
        ndesc++;
    }
    serial_write("pe: delay imports ");
    serial_write_dec(total);
    serial_write(" from win32.dll");
    if (who != NULL) {
        serial_write(" for ");
        serial_write(who);
    }
    serial_write(" at ");
    serial_write_hex(ex->base);
    serial_write(" (");
    serial_write_dec(ndesc);
    serial_write(" descriptor");
    if (ndesc != 1)
        serial_write("s");
    serial_write(")\n");
    return 0;
}

/* Map a DLL at runtime. The caller (LoadLibraryA) invokes its entry point and
 * keeps the returned handle; on failure every page of the slot is released
 * and the running exe is left untouched. */
uint64_t pe_load_dll(const char *path, uint64_t *entry_out,
                     uint32_t *exports_out)
{
    if (entry_out != NULL)
        *entry_out = 0;
    if (exports_out != NULL)
        *exports_out = 0;
    if (!g_win_ex_ok)
        return 0;

    /* v0.1.873: loading a DLL that is already mapped returns the same
     * module and bumps its reference count; DllMain runs only once. */
    const char *bn0 = path;
    for (const char *q0 = path; *q0; q0++)
        if (*q0 == '/' || *q0 == '\\') bn0 = q0 + 1;
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used &&
            (strcmp(pe_dyn[i].path, path) == 0 ||
             dll_name_same(pe_dyn[i].name, bn0))) {
            pe_dyn[i].refs++;
            serial_write("pe: dll already loaded ");
            serial_write(path);
            serial_write(" refs ");
            serial_write_dec((uint64_t)pe_dyn[i].refs);
            serial_write("\n");
            return pe_dyn[i].m.base;
        }
    }
    unsigned slot = PE_MAX_DYNDLLS;
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (!pe_dyn[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == PE_MAX_DYNDLLS) {
        reject(path, "too many dynamic DLLs");
        return 0;
    }

    unsigned len = 0;
    uint8_t *file = read_file(path, &len);
    if (file == NULL) {
        reject(path, "cannot read file");
        return 0;
    }
    uint64_t base = PE_DLL_DYN_BASE + (uint64_t)slot * PE_DLL_DYN_STRIDE;
    struct pe_module m;
    struct pe_exports exp;
    if (map_image(file, len, base, &m) != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "not a PE32+ AMD64 image");
        return 0;
    }
    if (!(m.h.characteristics & IMAGE_FILE_DLL)) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "not a DLL");
        return 0;
    }
    if (m.h.dd[DIR_TLS][0] != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "DLL TLS is not supported");
        return 0;
    }
    int bad_reloc = 0;
    if (relocate_image(&m, &bad_reloc) != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, bad_reloc ? "needs relocation but has none"
                               : "bad base relocations");
        return 0;
    }
    if (bind_imports(&m, &g_win_ex, path) != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "unresolved or unsupported import");
        return 0;
    }
    if (bind_delay_imports(&m, &g_win_ex, path) != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "unresolved or unsupported delay import");
        return 0;
    }
    if (read_exports(&m, &exp) != 0) {
        kfree(file);
        pe_unmap_range(base, PE_DLL_DYN_STRIDE);
        reject(path, "DLL has no export table");
        return 0;
    }
    protect_image(file, &m);
    kfree(file);

    struct pe_dyn_dll *d = &pe_dyn[slot];
    memset(d, 0, sizeof *d);
    d->used = 1;
    d->refs = 1;
    const char *bn = bn0;
    unsigned bl = 0;
    while (bn[bl] && bl + 1 < sizeof d->name) {
        d->name[bl] = bn[bl];
        bl++;
    }
    d->name[bl] = '\0';
    unsigned pl = 0;
    while (path[pl] && pl + 1 < sizeof d->path) {
        d->path[pl] = path[pl];
        pl++;
    }
    d->path[pl] = '\0';
    d->m = m;
    d->ex = exp;

    serial_write("pe: dll ");
    serial_write(path);
    serial_write(" PE32+ DLL image ");
    serial_write_dec(m.image_size);
    serial_write(" bytes, ");
    serial_write_dec(m.h.nsec);
    serial_write(" sections, base ");
    serial_write_hex(base);
    serial_write(", relocations ");
    serial_write_dec(m.nreloc);
    serial_write(", exports ");
    serial_write_dec(exp.nnames);
    serial_write("\n");

    if (entry_out != NULL)
        *entry_out = m.entry ? base + m.entry : 0;
    if (exports_out != NULL)
        *exports_out = exp.nnames;
    return base;
}

uint64_t pe_get_proc(uint64_t module, const char *name, unsigned ordinal)
{
    /* v0.1.588: the WIN32.DLL handle returned by LoadLibraryA("kernel32.dll")
     * and friends resolves against WIN32.DLL's own export table. */
    if (g_win_ex_ok && module == g_win_ex.base) {
        if (name != NULL)
            return export_by_name(&g_win_ex, name);
        return export_by_ordinal(&g_win_ex, ordinal);
    }
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (!pe_dyn[i].used || pe_dyn[i].m.base != module)
            continue;
        if (name != NULL)
            return export_by_name(&pe_dyn[i].ex, name);
        return export_by_ordinal(&pe_dyn[i].ex, ordinal);
    }
    return 0;
}

int pe_find_dll(uint64_t module, uint64_t *entry_out)
{
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && pe_dyn[i].m.base == module) {
            if (entry_out != NULL)
                *entry_out = pe_dyn[i].m.entry
                                 ? module + pe_dyn[i].m.entry : 0;
            return 1;
        }
    }
    return 0;
}

int pe_forget_dll(uint64_t module)
{
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && pe_dyn[i].m.base == module) {
            pe_unmap_range(module, PE_DLL_DYN_STRIDE);
            pe_dyn[i].used = 0;
            return 1;
        }
    }
    return 0;
}

/* v0.1.873: FreeLibrary drops one reference. When references remain the
 * module stays mapped and the caller must not run DllMain detach; when the
 * count reaches zero the entry point (if any) is returned for the detach
 * upcall, after which pe_forget_dll unmaps it. */
int pe_release_dll(uint64_t module, uint64_t *entry_out, int *remaining)
{
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && pe_dyn[i].m.base == module) {
            if (pe_dyn[i].refs > 1) {
                pe_dyn[i].refs--;
                *remaining = pe_dyn[i].refs;
                *entry_out = 0;
                return 1;
            }
            *remaining = 0;
            *entry_out = pe_dyn[i].m.entry ? module + pe_dyn[i].m.entry : 0;
            return 1;
        }
    }
    return 0;
}

/* v0.1.873: address -> owning module (exe, WIN32.DLL or a loaded DLL).
 * SEH uses it to find .pdata/.xdata for frames that live in a DLL. */
int pe_module_for_addr(uint64_t addr, uint64_t *base_out, uint32_t *size_out)
{
    if (g_exe_base != 0 && addr >= g_exe_base &&
        addr < g_exe_base + (uint64_t)g_exe_size) {
        *base_out = g_exe_base;
        *size_out = g_exe_size;
        return 1;
    }
    if (g_win_ex_ok && addr >= g_win_ex.base &&
        addr < g_win_ex.base + (uint64_t)g_win_ex.image_size) {
        *base_out = g_win_ex.base;
        *size_out = g_win_ex.image_size;
        return 1;
    }
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && addr >= pe_dyn[i].m.base &&
            addr < pe_dyn[i].m.base + (uint64_t)pe_dyn[i].m.image_size) {
            *base_out = pe_dyn[i].m.base;
            *size_out = pe_dyn[i].m.image_size;
            return 1;
        }
    }
    return 0;
}

/* v0.1.873: GetModuleHandleA/W by name: loaded dynamic DLLs, exe, or system. */
uint64_t pe_lookup_module(const char *name, uint64_t exe_base)
{
    if (name == NULL || name[0] == '\0')
        return exe_base;
    for (int s = g_win_ex_ok ? 1 : 0; s; s = 0) {
        /* System DLL names are aliases of WIN32.DLL (win32_system_dll handles
         * the UCRT family, the bare names and the .dll suffix). */
        extern int win32_system_dll(const char *raw);
        if (win32_system_dll(name))
            return g_win_ex.base;
    }
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++)
        if (pe_dyn[i].used && dll_name_same(pe_dyn[i].name, name))
            return pe_dyn[i].m.base;
    if (exe_base != 0 && g_exe_path[0] != '\0') {
        const char *bn = g_exe_path;
        for (const char *q = g_exe_path; *q; q++)
            if (*q == '/' || *q == '\\') bn = q + 1;
        if (ci_eq(bn, name))
            return exe_base;
    }
    return 0;
}

/* v0.1.873: real VFS path of a loaded module for GetModuleFileNameA/W. */
const char *pe_module_path(uint64_t module)
{
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++)
        if (pe_dyn[i].used && pe_dyn[i].m.base == module)
            return pe_dyn[i].path;
    return NULL;
}

/* --- PE resources (0.1.769) ------------------------------------------- */
/* Resource directory walk adapted from ReactOS sdk/lib/rtl/res.c and Wine
 * dlls/ntdll/resource.c (LGPL-2.1-or-later; authors Thomas Sandford, Martin
 * von Loewis, Alexandre Julliard, Robert J. Amstadt, Marcus Meissner and
 * ReactOS contributors). The lookup uses the sorted named/id arrays and the
 * three-level type -> name -> language walk of those loaders, implemented
 * here for WindClone's kernel. */
static int pe_module_bounds(uint64_t module, uint64_t *base, uint32_t *size)
{
    if (module == 0 || module == g_exe_base) {
        if (g_exe_base == 0)
            return -1;
        *base = g_exe_base;
        *size = g_exe_size;
        return 0;
    }
    if (g_win_ex_ok && module == g_win_ex.base) {
        *base = g_win_ex.base;
        *size = g_win_ex.image_size;
        return 0;
    }
    for (unsigned i = 0; i < PE_MAX_DYNDLLS; i++) {
        if (pe_dyn[i].used && pe_dyn[i].m.base == module) {
            *base = pe_dyn[i].m.base;
            *size = pe_dyn[i].m.image_size;
            return 0;
        }
    }
    return -1;
}

static int rsrc_match_name(const uint8_t *root, uint32_t rsize,
                           uint32_t entry_off, const uint16_t *str)
{
    uint32_t noff = g32(root + entry_off) & 0x7FFFFFFFu;
    if (noff + 2 > rsize)
        return 0;
    uint16_t len = g16(root + noff);
    if (noff + 2u + (uint32_t)len * 2u > rsize)
        return 0;
    unsigned i = 0;
    for (; i < len; i++) {
        uint16_t rc = g16(root + noff + 2 + i * 2);
        uint16_t sc = str[i];
        if (sc == 0)
            return 0;
        if (rc >= 'a' && rc <= 'z') rc = (uint16_t)(rc - 32);
        if (sc >= 'a' && sc <= 'z') sc = (uint16_t)(sc - 32);
        if (rc != sc)
            return 0;
    }
    return str[i] == 0;
}

/* Find an entry in the resource directory at `dir_off` (relative to root).
 * `want_dir` selects a subdirectory (1) or a data entry (0). */
static int rsrc_find(const uint8_t *root, uint32_t rsize, uint32_t dir_off,
                     uint32_t id, const uint16_t *str, int want_dir,
                     uint32_t *out_off)
{
    if (dir_off + 16 > rsize)
        return 0;
    uint16_t named = g16(root + dir_off + 12);
    uint16_t ids = g16(root + dir_off + 14);
    uint32_t total = (uint32_t)named + (uint32_t)ids;
    if (total > 4096 || dir_off + 16 + total * 8 > rsize)
        return 0;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t e = dir_off + 16 + i * 8;
        uint32_t nf = g32(root + e);
        int by_str = (nf >> 31) & 1;
        int match = 0;
        if (str != NULL) {
            if (by_str)
                match = rsrc_match_name(root, rsize, e, str);
        } else if (!by_str) {
            match = ((nf & 0xFFFF) == (id & 0xFFFF));
        }
        if (!match)
            continue;
        uint32_t df = g32(root + e + 4);
        int is_dir = (df >> 31) & 1;
        if (is_dir != want_dir)
            continue;
        uint32_t off = df & 0x7FFFFFFFu;
        if (off >= rsize)
            return 0;
        *out_off = off;
        return 1;
    }
    return 0;
}

int pe_find_resource(uint64_t module, uint32_t type_id, const uint16_t *type_str,
                     uint32_t name_id, const uint16_t *name_str, uint32_t lang,
                     uint64_t *hrsrc_out, uint64_t *data_out, uint32_t *size_out)
{
    uint64_t base = 0;
    uint32_t image_size = 0, rsize = 0, rsrc_rva = 2;
    if (pe_module_bounds(module, &base, &image_size) != 0)
        return -4;
    /* Directory entry 2 in the PE32+ optional header data directories. */
    uint32_t lfanew = g32((const uint8_t *)(uintptr_t)base + 0x3c);
    if (lfanew + 24 + 112 + 24 > image_size)
        return -4;
    uint32_t magic = g16((const uint8_t *)(uintptr_t)base + lfanew + 24);
    if (magic != 0x20b)
        return -4;
    uint32_t dd = lfanew + 24 + 112 + 2 * 8;
    rsrc_rva = g32((const uint8_t *)(uintptr_t)base + dd);
    rsize = g32((const uint8_t *)(uintptr_t)base + dd + 4);
    if (rsrc_rva == 0 || rsize < 16 || (uint64_t)rsrc_rva + rsize > image_size)
        return -4;
    const uint8_t *root = (const uint8_t *)(uintptr_t)(base + rsrc_rva);
    uint32_t type_off = 0, name_off = 0, lang_off = 0;
    if (!rsrc_find(root, rsize, 0, type_id, type_str, 1, &type_off))
        return -1;
    if (!rsrc_find(root, rsize, type_off, name_id, name_str, 1, &name_off))
        return -2;
    if (lang != 0) {
        if (!rsrc_find(root, rsize, name_off, lang, NULL, 0, &lang_off))
            return -3;
    } else {
        /* First language entry of the name directory. */
        if (name_off + 16 > rsize)
            return -3;
        uint32_t total = (uint32_t)g16(root + name_off + 12) +
                         (uint32_t)g16(root + name_off + 14);
        if (total == 0 || name_off + 16 + total * 8 > rsize)
            return -3;
        uint32_t df = g32(root + name_off + 16 + 4);
        if (((df >> 31) & 1) != 0)
            return -3;
        lang_off = df & 0x7FFFFFFFu;
        if (lang_off >= rsize)
            return -3;
    }
    if (lang_off + 16 > rsize)
        return -3;
    uint32_t data_rva = g32(root + lang_off);
    uint32_t data_size = g32(root + lang_off + 4);
    if ((uint64_t)data_rva + data_size > image_size)
        return -4;
    if (hrsrc_out != NULL)
        *hrsrc_out = base + rsrc_rva + lang_off;
    if (data_out != NULL)
        *data_out = base + data_rva;
    if (size_out != NULL)
        *size_out = data_size;
    return 0;
}

int pe_resource_info(uint64_t module, uint64_t hrsrc, uint64_t *data_out,
                     uint32_t *size_out)
{
    uint64_t base = 0;
    uint32_t image_size = 0;
    if (pe_module_bounds(module, &base, &image_size) != 0)
        return -1;
    if (hrsrc < base || hrsrc + 16 > base + image_size || hrsrc + 16 < hrsrc)
        return -1;
    const uint8_t *e = (const uint8_t *)(uintptr_t)hrsrc;
    uint32_t rva = g32(e);
    uint32_t size = g32(e + 4);
    if ((uint64_t)rva + size > image_size)
        return -1;
    if (data_out != NULL)
        *data_out = base + rva;
    if (size_out != NULL)
        *size_out = size;
    return 0;
}

/* --- TLS + TEB + thunk ----------------------------------------------- */
static void emit8(uint8_t *b, unsigned *n, uint8_t v) { b[(*n)++] = v; }
static void emit32(uint8_t *b, unsigned *n, uint32_t v)
{
    b[(*n)++] = (uint8_t)v; b[(*n)++] = (uint8_t)(v >> 8);
    b[(*n)++] = (uint8_t)(v >> 16); b[(*n)++] = (uint8_t)(v >> 24);
}
static void emit64(uint8_t *b, unsigned *n, uint64_t v)
{
    emit32(b, n, (uint32_t)v); emit32(b, n, (uint32_t)(v >> 32));
}

static int setup_tls(const struct pe_module *exe, uint64_t *callbacks,
                     unsigned *ncallbacks, unsigned *template_len)
{
    *ncallbacks = 0;
    *template_len = 0;

    /* The TEB and PEB exist for every PE program, even without a TLS
     * directory: Go's runtime writes g to the TEB TlsSlots at gs:[0x1480].
     * Two pages cover the TlsSlots area (offset 0x1480) of the x64 TEB. */
    if (pe_map_frames(PE_TEB_BASE, 2) != 0)
        return -1;
    if (pe_map_frames(PE_PEB_BASE, 1) != 0)
        return -1;
    uint8_t *teb = (uint8_t *)(uintptr_t)PE_TEB_BASE;
    p64(teb + 0x08, USER_STACK_TOP);                  /* StackBase       */
    p64(teb + 0x10, USER_STACK_TOP - USER_STACK_SIZE);/* StackLimit      */
    p64(teb + 0x30, PE_TEB_BASE);                     /* Self            */
    p64(teb + 0x60, PE_PEB_BASE);                     /* PEB             */
    uint8_t *peb = (uint8_t *)(uintptr_t)PE_PEB_BASE;
    p64(peb + 0x10, exe->base);                       /* ImageBaseAddress */
    p64(peb + 0x30, PE_HEAP_BASE);                    /* ProcessHeap */
    p32((uint8_t *)peb + 0x118, 10);                  /* OSMajorVersion */
    p32((uint8_t *)peb + 0x11C, 0);                   /* OSMinorVersion */
    {
        uint16_t build = 19045, csd = 0;
        memcpy(peb + 0x120, &build, 2);
        memcpy(peb + 0x122, &csd, 2);
    }
    p32((uint8_t *)peb + 0x124, 2);                   /* OSPlatformId */
    p32((uint8_t *)peb + 0x128, exe->h.subsystem == 2 ? 2 : 3);
    p64((uint8_t *)peb + 0x18, PE_PEB_BASE + 0x200);  /* Ldr */
    {
        uint8_t *ldr = (uint8_t *)(uintptr_t)(PE_PEB_BASE + 0x200);
        p32(ldr, 0x58);
        ldr[4] = 1;
        uint64_t l1 = PE_PEB_BASE + 0x200 + 0x10;
        uint64_t l2 = PE_PEB_BASE + 0x200 + 0x20;
        uint64_t l3 = PE_PEB_BASE + 0x200 + 0x30;
        uint64_t lists[3] = { l1, l2, l3 };
        for (unsigned k = 0; k < 3; k++) {
            p64((uint8_t *)(uintptr_t)lists[k], lists[k]);
            p64((uint8_t *)(uintptr_t)lists[k] + 8, lists[k]);
        }
    }

    /* KUSER_SHARED_DATA at 0x7FFE0000: Go's runtime reads InterruptTime
     * (0x008) and SystemTime (0x014) directly, plus version fields. The page
     * is filled with the current tick and a fixed wall clock, then mapped
     * read-only as on Windows. */
    if (pe_map_frames(PE_KUSER_BASE, 1) != 0)
        return -1;
    uint8_t *ku = (uint8_t *)(uintptr_t)PE_KUSER_BASE;
    uint32_t tickmult = 0x0FA00000u;
    memcpy(ku + 0x004, &tickmult, 4);
    p64(ku + 0x008, (uint64_t)timer_ticks() * 100000ULL);
    p64(ku + 0x010, 0);
    p64(ku + 0x014, 0x01DD959537370000ULL);   /* 2026-12-27 00:00 UTC, FILETIME */
    p64(ku + 0x01C, 0);
    uint32_t imagen = 0x8664;
    memcpy(ku + 0x02C, &imagen, 4);
    const char *sysroot = "C:\\Windows";
    for (unsigned i = 0; sysroot[i] && i < 259; i++) {
        uint16_t ch = (uint16_t)(unsigned char)sysroot[i];
        memcpy(ku + 0x030 + i * 2, &ch, 2);
    }
    uint32_t maxstack = 0, cryptexp = 0, largepage = 0x200000u;
    memcpy(ku + 0x238, &maxstack, 4);
    memcpy(ku + 0x23C, &cryptexp, 4);
    memcpy(ku + 0x244, &largepage, 4);
    uint32_t build = 19045, prod = 1, arch = 9, major = 10, minor = 0;
    uint8_t prod_valid = 1;
    memcpy(ku + 0x260, &build, 4);
    memcpy(ku + 0x264, &prod, 4);
    ku[0x268] = prod_valid;
    memcpy(ku + 0x270, &arch, 4);
    memcpy(ku + 0x274, &major, 4);
    memcpy(ku + 0x278, &minor, 4);
    p64(ku + 0x320, (uint64_t)timer_ticks() * 10);
    uint64_t kuphys = paging_translate(PE_KUSER_BASE);
    paging_map_page(PE_KUSER_BASE, kuphys, PTE_USER);

    uint32_t rva = exe->h.dd[DIR_TLS][0];
    if (rva == 0)
        return 0;
    if ((uint64_t)rva + 40 > exe->image_size)
        return -1;
    const uint8_t *td = (const uint8_t *)(uintptr_t)(exe->base + rva);
    uint64_t raw_start = g64(td + 0);
    uint64_t raw_end = g64(td + 8);
    uint64_t addr_index = g64(td + 16);
    uint64_t addr_cb = g64(td + 24);
    uint64_t zero_fill = g64(td + 32);
    if (raw_start < exe->base || raw_end < raw_start ||
        raw_end > exe->base + exe->image_size)
        return -1;
    uint64_t tlen = raw_end - raw_start;
    if (tlen > 4096 || zero_fill > 4096)
        return -1;
    if (addr_index < exe->base || addr_index + 4 > exe->base + exe->image_size)
        return -1;

    if (pe_map_frames(PE_TLS_BLOCK, 1) != 0)
        return -1;
    if (pe_map_frames(PE_TLS_ARRAY, 1) != 0)
        return -1;

    if (tlen > 0)
        memcpy((void *)(uintptr_t)PE_TLS_BLOCK,
               (const void *)(uintptr_t)raw_start, (size_t)tlen);
    p32((uint8_t *)(uintptr_t)addr_index, 0);        /* _tls_index = 0 */
    p64((uint8_t *)(uintptr_t)PE_TLS_ARRAY, PE_TLS_BLOCK);
    p64(teb + 0x58, PE_TLS_ARRAY);                    /* TLS pointer array */

    if (addr_cb >= exe->base && addr_cb + 8 <= exe->base + exe->image_size) {
        const uint8_t *cb = (const uint8_t *)(uintptr_t)addr_cb;
        for (unsigned i = 0; i < PE_MAX_TLS_CB; i++) {
            uint64_t fn = g64(cb + i * 8);
            if (fn == 0)
                break;
            if (fn < exe->base || fn >= exe->base + exe->image_size)
                return -1;
            callbacks[(*ncallbacks)++] = fn;
        }
    }
    *template_len = (unsigned)tlen;
    return 0;
}

/* Build the user page at PE_STUB_BASE: TLS callbacks, then the entry point,
 * then exit(entry_return_value); and at +0x100 the syscall-return stub a
 * window procedure returns into. */
static int build_thunk(uint64_t entry, const uint64_t *callbacks, unsigned ncb)
{
    if (pe_map_frames(PE_STUB_BASE, 1) != 0)
        return -1;
    uint8_t *b = (uint8_t *)(uintptr_t)PE_STUB_BASE;
    unsigned n = 0;
    for (unsigned i = 0; i < ncb; i++) {
        emit8(b, &n, 0x48); emit8(b, &n, 0xB9);
        emit64(b, &n, PE_LOAD_BASE);              /* mov rcx, module base */
        emit8(b, &n, 0xBA); emit32(b, &n, 1);     /* mov edx, DLL_PROCESS_ATTACH */
        emit8(b, &n, 0x45); emit8(b, &n, 0x31); emit8(b, &n, 0xC0); /* xor r8d,r8d */
        emit8(b, &n, 0x48); emit8(b, &n, 0xB8);
        emit64(b, &n, callbacks[i]);              /* mov rax, callback */
        emit8(b, &n, 0xFF); emit8(b, &n, 0xD0);   /* call rax */
    }
    emit8(b, &n, 0x48); emit8(b, &n, 0xB8);
    emit64(b, &n, entry);                         /* mov rax, entry */
    emit8(b, &n, 0xFF); emit8(b, &n, 0xD0);       /* call rax */
    emit8(b, &n, 0x89); emit8(b, &n, 0xC7);       /* mov edi, eax */
    emit8(b, &n, 0xB8); emit32(b, &n, 2);         /* mov eax, SYS_EXIT */
    emit8(b, &n, 0xCD); emit8(b, &n, 0x80);       /* int 0x80 */
    emit8(b, &n, 0xF4);                           /* hlt */
    if (n >= 0x100)
        return -1;
    b += 0x100;
    n = 0;
    /* Keep the upcall's return value (RAX) across the syscall number load:
     * the handler's LONG result travels in R11 to win32_syscall_ret. */
    emit8(b, &n, 0x49); emit8(b, &n, 0x89); emit8(b, &n, 0xC3); /* mov r11, rax */
    emit8(b, &n, 0xB8); emit32(b, &n, SYS_WIN32_RET); /* mov eax, SYS_WIN32_RET */
    emit8(b, &n, 0xCD); emit8(b, &n, 0x80);
    emit8(b, &n, 0xF4);
    return 0;
}

/* --- reading/writing IA32_GS_BASE ------------------------------------ */
static uint64_t rdmsr64(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}
static void wrmsr64(uint32_t msr, uint64_t v)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

int pe_win32_run(const char *path, int *exit_code, int argc,
                 const char *const *argv)
{
    static char cmdline[USER_ARGV_BYTES];
    const char *self[1];
    if (argv == NULL || argc <= 0) {
        self[0] = path;
        argv = self;
        argc = 1;
    }
    if (argc > USER_ARG_MAX) {
        reject(path, "too many arguments");
        return -1;
    }

    {
        unsigned n = 0;
        while (path != NULL && path[n] && n + 1 < sizeof g_exe_path) {
            g_exe_path[n] = path[n];
            n++;
        }
        g_exe_path[n] = '\0';
    }
    pe_unmap_all();
    unsigned len = 0;
    uint8_t *file = read_file(path, &len);
    if (file == NULL) {
        reject(path, "cannot read file");
        return -1;
    }

    struct pe_module exe;
    if (map_image(file, len, PE_LOAD_BASE, &exe) != 0) {
        kfree(file);
        pe_unmap_all();
        reject(path, "not a PE32+ AMD64 image");
        return -1;
    }
    if (exe.h.characteristics & IMAGE_FILE_DLL) {
        kfree(file);
        pe_unmap_all();
        reject(path, "a DLL is not a program");
        return -1;
    }
    if (exe.h.subsystem != 2 && exe.h.subsystem != 3) {
        kfree(file);
        pe_unmap_all();
        reject(path, "unsupported subsystem");
        return -1;
    }
    if (exe.h.entry == 0) {
        kfree(file);
        pe_unmap_all();
        reject(path, "no entry point");
        return -1;
    }

    int bad_reloc = 0;
    if (relocate_image(&exe, &bad_reloc) != 0) {
        kfree(file);
        pe_unmap_all();
        reject(path, bad_reloc ? "needs relocation but has none"
                               : "bad base relocations");
        return -1;
    }

    /* WIN32.DLL: the runtime every program imports from. */
    unsigned dll_len = 0;
    uint8_t *dll_file = read_file("/win32/win32.dll", &dll_len);
    if (dll_file == NULL) {
        kfree(file);
        pe_unmap_all();
        reject(path, "missing /win32/win32.dll");
        return -1;
    }
    struct pe_module dll;
    if (map_image(dll_file, dll_len, PE_DLL_BASE, &dll) != 0 ||
        !(dll.h.characteristics & IMAGE_FILE_DLL)) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "win32.dll is not a PE32+ DLL");
        return -1;
    }
    int dll_bad = 0;
    if (relocate_image(&dll, &dll_bad) != 0) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "win32.dll cannot be relocated");
        return -1;
    }
    struct pe_exports ex;
    if (read_exports(&dll, &ex) != 0) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "win32.dll has no export table");
        return -1;
    }

    g_win_ex = ex;
    g_win_ex_ok = 1;
    if (bind_imports(&exe, &ex, NULL) != 0) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "unresolved or unsupported import");
        return -1;
    }
    if (bind_delay_imports(&exe, &ex, path) != 0) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "unresolved or unsupported delay import");
        return -1;
    }

    uint64_t callbacks[PE_MAX_TLS_CB];
    unsigned ncb = 0, tlen = 0;
    if (setup_tls(&exe, callbacks, &ncb, &tlen) != 0) {
        kfree(dll_file);
        kfree(file);
        pe_unmap_all();
        reject(path, "invalid TLS directory");
        return -1;
    }

    /* SEH page (v0.1.665): EXCEPTION_RECORD, CONTEXT and EXCEPTION_POINTERS
     * written by win32.c and read by the program's exception handlers. */
    if (pe_map_frames(PE_EXC_BASE, 1) != 0) {
        kfree(dll_file); kfree(file); pe_unmap_all();
        reject(path, "cannot map exception page");
        return -1;
    }

    /* Command line page. */
    if (pe_map_frames(PE_PARAM_BASE, 1) != 0) {
        kfree(dll_file); kfree(file); pe_unmap_all();
        return -1;
    }
    {
        unsigned n = 0;
        for (int i = 0; i < argc && n + 1 < sizeof cmdline; i++) {
            if (i > 0 && n + 1 < sizeof cmdline)
                cmdline[n++] = ' ';
            const char *s = argv[i];
            for (unsigned k = 0; s[k] != '\0' && n + 1 < sizeof cmdline; k++)
                cmdline[n++] = s[k];
        }
        cmdline[n] = '\0';
        memcpy((void *)(uintptr_t)PE_PARAM_BASE, cmdline, n + 1);
        /* Minimal RTL_USER_PROCESS_PARAMETERS for PEB.ProcessParameters. */
        uint8_t *pp = (uint8_t *)(uintptr_t)(PE_PARAM_BASE + 0x800);
        memset(pp, 0, 0x800);
        p32(pp + 0x00, 0x7F0);
        p32(pp + 0x04, 0x100);
        p32(pp + 0x08, 0);
        p64(pp + 0x10, (uint64_t)(int64_t)-11);       /* ConsoleHandle */
        p64(pp + 0x20, (uint64_t)(int64_t)-10);       /* StandardInput */
        p64(pp + 0x28, (uint64_t)(int64_t)-11);       /* StandardOutput */
        p64(pp + 0x30, (uint64_t)(int64_t)-12);       /* StandardError */
        uint16_t *cw = (uint16_t *)(uintptr_t)(PE_PARAM_BASE + 0xC00);
        unsigned wn = 0;
        for (unsigned k = 0; k < n && wn + 1 < 255; k++) cw[wn++] = (uint16_t)(unsigned char)cmdline[k];
        cw[wn] = 0;
        uint16_t *iw = (uint16_t *)(uintptr_t)(PE_PARAM_BASE + 0xE00);
        unsigned in = 0;
        for (unsigned k = 0; path[k] && in + 1 < 63; k++) iw[in++] = (uint16_t)(unsigned char)path[k];
        iw[in] = 0;
        uint16_t *ew = (uint16_t *)(uintptr_t)(PE_PARAM_BASE + 0xE80);
        const char *env = "PATH=C:\\Windows\\System32;C:\\Windows";
        unsigned en = 0;
        while (env[en] && en + 2 < 95) { ew[en] = (uint16_t)(unsigned char)env[en]; en++; }
        ew[en] = 0; ew[en + 1] = 0;
        /* CURDIR.DosPath at 0x38, DllPath 0x50, ImagePathName 0x60, CommandLine 0x70 */
        uint8_t *us;
        us = pp + 0x38; uint16_t ln = 6; memcpy(us, &ln, 2); ln = 8; memcpy(us + 2, &ln, 2);
        uint64_t cur = PE_PARAM_BASE + 0xE60;
        p64(us + 8, cur);
        uint16_t *curw = (uint16_t *)(uintptr_t)cur;
        const char *cwd = "C:\\"; for (unsigned k = 0; k < 4; k++) curw[k] = (uint16_t)(unsigned char)cwd[k];
        us = pp + 0x50; ln = 0; memcpy(us, &ln, 2); ln = 2; memcpy(us + 2, &ln, 2);
        p64(us + 8, PE_PARAM_BASE + 0xE70);
        us = pp + 0x60; ln = (uint16_t)(in * 2); memcpy(us, &ln, 2); ln = (uint16_t)((in + 1) * 2); memcpy(us + 2, &ln, 2);
        p64(us + 8, (uint64_t)(uintptr_t)iw);
        us = pp + 0x70; ln = (uint16_t)(wn * 2); memcpy(us, &ln, 2); ln = (uint16_t)((wn + 1) * 2); memcpy(us + 2, &ln, 2);
        p64(us + 8, (uint64_t)(uintptr_t)cw);
        p64(pp + 0x80, (uint64_t)(uintptr_t)ew);
        p64((uint8_t *)(uintptr_t)PE_PEB_BASE + 0x20, PE_PARAM_BASE + 0x800);
    }

    /* Heap window: 1 MiB of user-writable pages; HeapAlloc bumps inside it. */
    if (pe_map_frames(PE_HEAP_BASE, (unsigned)(PE_HEAP_SIZE / 4096)) != 0) {
        kfree(dll_file); kfree(file); pe_unmap_all();
        return -1;
    }

    /* User stack, zeroed so no old bytes leak into the new program. */
    unsigned stack_pages = (unsigned)(USER_STACK_SIZE / 4096);
    if (pe_map_frames(USER_STACK_TOP - USER_STACK_SIZE, stack_pages) != 0) {
        kfree(dll_file); kfree(file); pe_unmap_all();
        return -1;
    }

    if (build_thunk(exe.base + exe.entry, callbacks, ncb) != 0) {
        kfree(dll_file); kfree(file); pe_unmap_all();
        reject(path, "entry thunk does not fit");
        return -1;
    }

    /* Imports and TLS are in place: now take write permission back from the
     * pages whose sections did not ask for it. */
    protect_image(file, &exe);
    protect_image(dll_file, &dll);

    serial_write("pe: ");
    serial_write(path);
    serial_write(" PE32+ ");
    serial_write(exe.h.subsystem == 2 ? "GUI" : "console");
    serial_write(" image ");
    serial_write_dec(exe.image_size);
    serial_write(" bytes, ");
    serial_write_dec(exe.h.nsec);
    serial_write(" sections, base ");
    serial_write_hex(exe.base);
    serial_write(", relocations ");
    serial_write_dec(exe.nreloc);
    serial_write("\n");
    if (tlen != 0 || ncb != 0) {
        serial_write("pe: tls template ");
        serial_write_dec(tlen);
        serial_write(" bytes, callbacks ");
        serial_write_dec(ncb);
        serial_write("\n");
    }

    kfree(dll_file);
    kfree(file);

    g_exe_base = exe.base;
    g_exe_size = exe.image_size;
    struct win32_run_info wi;
    wi.exe_base = exe.base;
    wi.dll_base = dll.base;
    wi.cmdline = PE_PARAM_BASE;
    wi.ret_stub = PE_STUB_BASE + 0x100;
    win32_begin(&wi);

    serial_write("user: ");
    serial_write(path);
    serial_write(" pe32+, entry ");
    serial_write_hex(exe.base + exe.entry);
    serial_write(", entering ring 3 with its own pages\n");

    usermode_set_last_exit(-1);
    uint64_t old_gs = rdmsr64(0xC0000101u);
    wrmsr64(0xC0000101u, PE_TEB_BASE);
    /* Leave room for the 32-byte Win64 shadow space above the entry call. */
    usermode_enter(PE_STUB_BASE, USER_STACK_TOP - 0x100, 0, 0, 0);
    wrmsr64(0xC0000101u, old_gs);

    int code = usermode_last_exit();
    win32_end();
    pe_unmap_all();
    if (exit_code != NULL)
        *exit_code = code;
    return 0;
}

/* --- Lot 10: nested run of a child program --------------------------- */
/* A Win32 parent that waits on a child does so inside WaitForSingleObject:
 * the parent's ring-3 frame sits in kernel memory and its address space must
 * stay untouched. The child therefore runs in its own cloned page table with
 * its own kernel interrupt stack, while the loader bookkeeping and the Win32
 * runtime state are saved and restored around it. */
struct pe_snap {
    struct pe_page pages[PE_MAX_PAGES];
    unsigned npages;
    struct pe_dyn_dll dyn[PE_MAX_DYNDLLS];
    struct pe_exports win_ex;
    int win_ex_ok;
    uint64_t exe_base;
    uint32_t exe_size;
    char exe_path[256];
};
#define PE_SNAP_MAX 4
static struct pe_snap pe_snaps[PE_SNAP_MAX];
static int pe_snap_depth;
static uint64_t pe_child_tables[PE_SNAP_MAX][PROC_TABLES_MAX];
static unsigned pe_child_ntables[PE_SNAP_MAX];
static uint8_t pe_child_kstack[PE_SNAP_MAX][16384] __attribute__((aligned(16)));

extern uint64_t user_kernel_rsp, user_kernel_rbp, user_saved_rbx;
extern uint64_t user_saved_r12, user_saved_r13, user_saved_r14, user_saved_r15;

int pe_win32_run_child(const char *path, int *exit_code, int argc,
                       const char *const *argv)
{
    if (pe_snap_depth >= PE_SNAP_MAX)
        return -1;
    int d = pe_snap_depth;
    struct pe_snap *s = &pe_snaps[d];
    memcpy(s->pages, pe_pages, sizeof pe_pages);
    s->npages = pe_npages;
    memcpy(s->dyn, pe_dyn, sizeof pe_dyn);
    s->win_ex = g_win_ex;
    s->win_ex_ok = g_win_ex_ok;
    s->exe_base = g_exe_base;
    s->exe_size = g_exe_size;
    memcpy(s->exe_path, g_exe_path, sizeof g_exe_path);

    if (win32_child_begin() != 0)
        return -1;
    pe_snap_depth++;
    /* The child starts with empty loader bookkeeping; the parent's mapped
     * frames stay in its own page table, which the child does not share. */
    pe_npages = 0;
    memset(pe_dyn, 0, sizeof pe_dyn);
    memset(&g_win_ex, 0, sizeof g_win_ex);
    g_win_ex_ok = 0;
    g_exe_base = 0;
    g_exe_size = 0;
    g_exe_path[0] = '\0';

    uint64_t *old_working = paging_get_working();
    pe_child_ntables[d] = 0;
    /* Lot 11: keep the sink armed while the child runs, so every private
     * page table allocated for its image, 8 MiB heap, stack and win32.dll is
     * tracked and freed on return. Without this each nested child leaked its
     * tables and the 8-child queue ran out of frames (OOM) after 4 children. */
    paging_set_table_sink(pe_child_tables[d], &pe_child_ntables[d],
                          PROC_TABLES_MAX);
    uint64_t cr3 = paging_clone_address_space();
    if (cr3 == 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_free_table_frames(pe_child_tables[d], pe_child_ntables[d]);
        goto fail;
    }
    paging_set_working((uint64_t *)(uintptr_t)pmm_phys_to_virt(cr3));
    paging_switch(cr3);
    uint64_t old_rsp0 = gdt_irq_stack_top();
    gdt_set_irq_stack_top((uint64_t)(uintptr_t)(pe_child_kstack[d] +
                                                sizeof pe_child_kstack[d]));
    uint64_t a_rsp = user_kernel_rsp, a_rbp = user_kernel_rbp;
    uint64_t a_rbx = user_saved_rbx, a_r12 = user_saved_r12;
    uint64_t a_r13 = user_saved_r13, a_r14 = user_saved_r14;
    uint64_t a_r15 = user_saved_r15;

    int rc = pe_win32_run(path, exit_code, argc, argv);
    paging_set_table_sink(NULL, NULL, 0);

    user_kernel_rsp = a_rsp;
    user_kernel_rbp = a_rbp;
    user_saved_rbx = a_rbx;
    user_saved_r12 = a_r12;
    user_saved_r13 = a_r13;
    user_saved_r14 = a_r14;
    user_saved_r15 = a_r15;
    gdt_set_irq_stack_top(old_rsp0);
    paging_set_working(old_working);
    paging_switch(paging_kernel_cr3());
    paging_free_table_frames(pe_child_tables[d], pe_child_ntables[d]);

    pe_snap_depth--;
    memcpy(pe_pages, s->pages, sizeof pe_pages);
    pe_npages = s->npages;
    memcpy(pe_dyn, s->dyn, sizeof pe_dyn);
    g_win_ex = s->win_ex;
    g_win_ex_ok = s->win_ex_ok;
    g_exe_base = s->exe_base;
    g_exe_size = s->exe_size;
    memcpy(g_exe_path, s->exe_path, sizeof g_exe_path);
    win32_child_end();
    return rc;

fail:
    pe_snap_depth--;
    memcpy(pe_pages, s->pages, sizeof pe_pages);
    pe_npages = s->npages;
    memcpy(pe_dyn, s->dyn, sizeof pe_dyn);
    g_win_ex = s->win_ex;
    g_win_ex_ok = s->win_ex_ok;
    g_exe_base = s->exe_base;
    g_exe_size = s->exe_size;
    memcpy(g_exe_path, s->exe_path, sizeof g_exe_path);
    win32_child_end();
    return -1;
}
