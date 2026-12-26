/* WindClone — ELF64 loader implementation. See elf.h for the rules.
 *
 * Two passes, because protection has to be decided after the whole image is
 * in: fill everything with the page writable (the kernel must be able to copy
 * into it), then lower the flags the file asked for. Doing it in one pass
 * would map .text read-only and then fault on the very memcpy that fills it.
 *
 * A page is a window into the file, not into the segment: p_vaddr and
 * p_offset are congruent modulo 4096, so the page that holds the start of a
 * segment begins *before* it, and those leading bytes are in the file too.
 * Copying the whole page is what Linux's mmap-based loader does; skipping the
 * pad would put the segment at the wrong distance from its own page start.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "elf.h"
#include "usermode.h"
#include "vfs.h"
#include "paging.h"
#include "pmm.h"
#include "serial.h"
#include "string.h"

#define PAGE_SIZE 4096ULL
#define PAGE_MASK (~0xFFFULL)

/* e_ident indices, spelled out because <elf.h> is a hosted header. */
#define EI_CLASS  4
#define EI_DATA   5
#define EI_VERSION 6
#define EI_OSABI   7

/* The shell path keeps its image frames in one static list and reclaims them
 * itself, because there is a single address space and only one program can be
 * resident at a time. A process gets its own list through elf_load_pages(). */
static struct elf_page shell_pages[ELF_MAX_PAGES];
static unsigned shell_page_count;

/* Put the previous shell program's image back. There is one address space and
 * one list of pages, so "start a second program" means "the first one's frames
 * come back first": without this, the second image would be copied into pages
 * the first left read-only — a kernel write into a read-only leaf, which
 * faults inside the kernel rather than returning an error. Freeing them is
 * also what stops running ten programs from costing ten images.
 *
 * A failed load leaves its partial pages here too, which is the point: they
 * come back on the next attempt instead of leaking. */
static void release_shell_pages(void)
{
    for (unsigned i = 0; i < shell_page_count; i++) {
        paging_unmap_page(shell_pages[i].va);
        if (shell_pages[i].phys != 0)
            pmm_free_frame(shell_pages[i].phys);
    }
    shell_page_count = 0;
}

static void reject(const char *why, uint64_t detail)
{
    serial_write("elf: ");
    serial_write(why);
    if (detail) {
        serial_write(" (");
        serial_write_hex(detail);
        serial_write(")");
    }
    serial_write("\n");
}

static int remember_page(struct elf_page *pages, unsigned *count, unsigned cap,
                         uint64_t va, uint64_t phys, int writable, int exec)
{
    for (unsigned i = 0; i < *count; i++) {
        if (pages[i].va == va) {
            /* Shared boundary page: if either segment wants it writable or
             * executable, it stays so. A leaf cannot be two things at once,
             * and refusing to load the program is worse than one permissive
             * bit on one page. */
            if (writable)
                pages[i].writable = 1;
            if (exec)
                pages[i].exec = 1;
            return 0;
        }
    }
    if (*count == cap)
        return -1;
    pages[*count].va = va;
    pages[*count].phys = phys;
    pages[*count].writable = writable;
    pages[*count].shared = 0;
    pages[*count].exec = exec;
    (*count)++;
    return 0;
}

/* Byte span of the segment measured from its first page, in memory. */
static uint64_t seg_first_page(const struct elf64_phdr *ph)
{
    return ph->p_vaddr & PAGE_MASK;
}

static int check_header(const struct elf64_ehdr *eh, uint64_t file_size)
{
    static const char want[] = { ELF_MAGIC0, 'E', 'L', 'F' };

    for (int i = 0; i < 4; i++)
        if (eh->e_ident[i] != (uint8_t)want[i]) {
            reject("not an ELF image: bad magic", 0);
            return -1;
        }
    if (eh->e_ident[EI_CLASS] != ELF_CLASS64) {
        reject("only ELFCLASS64 is loadable", eh->e_ident[EI_CLASS]);
        return -1;
    }
    if (eh->e_ident[EI_DATA] != ELF_DATA_LSB) {
        reject("only little-endian images are loadable", eh->e_ident[EI_DATA]);
        return -1;
    }
    if (eh->e_type != ET_EXEC && eh->e_type != ET_DYN) {
        /* ET_DYN (PIE) is accepted now: it gets a load base and its RELATIVE
         * relocations are applied. A .o or a core file has no entry contract
         * at all. */
        reject("image is neither ET_EXEC nor ET_DYN", eh->e_type);
        return -1;
    }
    if (eh->e_machine != EM_X86_64) {
        reject("image is not for x86-64", eh->e_machine);
        return -1;
    }
    if (eh->e_phentsize != sizeof(struct elf64_phdr)) {
        reject("program header entry size is not 56", eh->e_phentsize);
        return -1;
    }
    if (eh->e_phnum == 0 || eh->e_phnum > ELF_MAX_SEGMENTS) {
        reject("segment count out of range", eh->e_phnum);
        return -1;
    }

    /* The table has to be inside the file. Both products are checked for
     * wraparound, because a 64-bit e_phoff is exactly the field an edited
     * hex dump gets wrong. */
    uint64_t table_bytes = (uint64_t)eh->e_phnum * eh->e_phentsize;
    if (eh->e_phoff > file_size || table_bytes > file_size - eh->e_phoff) {
        reject("program header table runs past the file", eh->e_phoff);
        return -1;
    }
    return 0;
}

/* Validate one PT_LOAD before any mapping happens. */
static int check_segment(const struct elf64_phdr *ph, uint64_t file_size)
{
    if (ph->p_memsz < ph->p_filesz) {
        reject("p_memsz is smaller than p_filesz", ph->p_memsz);
        return -1;
    }

    /* The congruence rule, and the reason the leading pad can be read from
     * the file at all. */
    if (ph->p_align > 1 && (ph->p_align & (ph->p_align - 1)) != 0) {
        reject("p_align is not a power of two", ph->p_align);
        return -1;
    }
    uint64_t intra = ph->p_vaddr & ~PAGE_MASK;
    if (ph->p_align >= PAGE_SIZE &&
        ((ph->p_vaddr - ph->p_offset) & (ph->p_align - 1)) != 0) {
        reject("p_vaddr and p_offset disagree modulo p_align", ph->p_vaddr);
        return -1;
    }
    if (ph->p_offset < intra) {
        reject("segment starts before the file's page window", ph->p_offset);
        return -1;
    }

    uint64_t file_page = ph->p_offset - intra;
    uint64_t need = intra + ph->p_filesz;
    if (need > file_size - file_page) {
        reject("segment data is not entirely in the file", ph->p_offset);
        return -1;
    }

    /* The fence. A segment outside the user window would land on the kernel,
     * the stack we are about to build, or the NULL trap page. */
    if (ph->p_vaddr < USER_BASE) {
        reject("segment is below USER_BASE", ph->p_vaddr);
        return -1;
    }
    uint64_t last = ph->p_vaddr + ph->p_memsz - 1;
    if (last < ph->p_vaddr || last >= USER_ADDR_LIMIT) {
        reject("segment reaches outside the user window", ph->p_vaddr);
        return -1;
    }
    /* USER_TLS_ADDR is the anchor page just below the stack: an image that
     * reached it would overwrite the TLS mapping, so the fence starts there. */
    if (ph->p_vaddr < USER_STACK_TOP && last >= USER_TLS_ADDR) {
        reject("segment collides with the user stack", ph->p_vaddr);
        return -1;
    }
    return 0;
}

/* Copy the file bytes of one segment and zero its .bss tail. Fresh pages are
 * allocated and cleared; a page another segment already mapped is reused so
 * the shared boundary keeps the bytes both halves need.
 *
 * The copy goes through the higher-half direct map, not the page's user
 * virtual address: a process is built under its own table while the kernel
 * still runs on the boot CR3, so `va` may be absent from the live tables even
 * though `phys` is real. HHDM(phys) is always reachable and is the same RAM
 * the program will read at `va` once its own CR3 is loaded. */
static int fill_segment(int fd, const struct elf64_phdr *ph,
                        uint64_t *bytes_loaded, uint64_t *bytes_zeroed,
                        struct elf_page *pages, unsigned *count, unsigned cap)
{
    uint64_t intra     = ph->p_vaddr & ~PAGE_MASK;
    uint64_t seg_page  = seg_first_page(ph);
    uint64_t file_page = ph->p_offset - intra;
    uint64_t mem_end   = intra + ph->p_memsz;
    uint64_t data_end  = intra + ph->p_filesz;
    uint64_t npages     = (mem_end + PAGE_SIZE - 1) / PAGE_SIZE;

    for (uint64_t i = 0; i < npages; i++) {
        uint64_t va  = seg_page + i * PAGE_SIZE;
        uint64_t from = i * PAGE_SIZE;             /* page start, in segment terms */

        uint64_t phys = paging_translate(va);
        if (phys == 0) {
            /* Check the leaf budget BEFORE taking a frame: rejecting after the
             * allocation left an unrecorded mapped frame behind on a full image. */
            if (*count >= cap) {
                reject("image needs more pages than the loader allows", va);
                return -1;
            }
            phys = pmm_alloc_frame();
            if (phys == 0) {
                reject("out of physical frames while mapping the image", va);
                return -1;
            }
            paging_map_page(va, phys, PTE_WRITE | PTE_USER);
            memset(pmm_phys_to_virt(phys), 0, (size_t)PAGE_SIZE);
        }
        uint8_t *kv = pmm_phys_to_virt(phys);
        if (remember_page(pages, count, cap, va, phys,
                          (ph->p_flags & PF_W) != 0,
                          (ph->p_flags & PF_X) != 0) != 0) {
            reject("image needs more pages than the loader allows", va);
            return -1;
        }

        /* File bytes inside this page: [from, min(data_end, page end)).
         *
         * `from` is a *segment*-relative offset, and `kv` is already the page
         * this iteration belongs to, so the destination is the start of the
         * frame: `kv + from` would run off the end of a 4 KiB page by exactly
         * `from` bytes and overwrite whatever frame the allocator handed out
         * next — which was this process's own L1 page table. Every image built
         * before the text editor kept each of its segments inside one page, so
         * `from` was always 0 and the bug slept. The length is the same
         * arithmetic in the other direction: the bytes of this page that are
         * file data, not everything the segment still has to give. */
        if (from < data_end) {
            uint64_t page_end = from + PAGE_SIZE;
            uint64_t n = data_end < page_end ? data_end : page_end;
            n -= from;
            if (vfs_pread(fd, kv, n, file_page + from) != (int64_t)n) {
                reject("short read on segment data", va);
                return -1;
            }
            *bytes_loaded += n;
        }

        /* The .bss tail of this page, if the segment has one. Explicit even
         * though a fresh page is already zero: on a shared page it is not. */
        if (data_end < mem_end) {
            uint64_t zstart = data_end > from ? data_end : from;
            uint64_t zend = mem_end < from + PAGE_SIZE ? mem_end : from + PAGE_SIZE;
            if (zstart < zend) {
                memset(kv + (zstart - from), 0, (size_t)(zend - zstart));
                *bytes_zeroed += zend - zstart;
            }
        }
    }
    return 0;
}

/* Read bytes of the loaded image through its own page list (higher-half
 * direct map), for the dynamic table and relocation entries. */
static int image_read(const struct elf_page *pages, unsigned count,
                      uint64_t va, void *dst, uint64_t len)
{
    uint8_t *out = (uint8_t *)dst;
    while (len) {
        uint64_t page = va & PAGE_MASK;
        uint64_t off = va & ~PAGE_MASK;
        uint64_t n = PAGE_SIZE - off;
        if (n > len)
            n = len;
        const struct elf_page *pg = NULL;
        for (unsigned i = 0; i < count; i++)
            if (pages[i].va == page) { pg = &pages[i]; break; }
        if (pg == NULL || pg->phys == 0)
            return -1;
        memcpy(out, (const uint8_t *)(uintptr_t)pmm_phys_to_virt(pg->phys) + off,
               (size_t)n);
        out += n;
        va += n;
        len -= n;
    }
    return 0;
}

static int image_write_u64(const struct elf_page *pages, unsigned count,
                           uint64_t va, uint64_t val)
{
    uint64_t page = va & PAGE_MASK;
    uint64_t off = va & ~PAGE_MASK;
    if (off > PAGE_SIZE - sizeof(uint64_t))
        return -1;
    for (unsigned i = 0; i < count; i++) {
        if (pages[i].va != page || pages[i].phys == 0)
            continue;
        memcpy((uint8_t *)(uintptr_t)pmm_phys_to_virt(pages[i].phys) + off,
               &val, sizeof val);
        return 0;
    }
    return -1;
}

#define PT_DYNAMIC   2
#define PT_TLS       7
#define DT_NULL      0
#define DT_NEEDED    1
#define DT_PLTRELSZ  2
#define DT_PLTGOT    3
#define DT_HASH      4
#define DT_STRTAB    5
#define DT_SYMTAB    6
#define DT_RELA      7
#define DT_RELASZ    8
#define DT_RELAENT   9
#define DT_STRSZ     10
#define DT_SYMENT    11
#define DT_PLTREL    20
#define DT_JMPREL    23
#define DT_GNU_HASH  0x6ffffef5
#define PT_INTERP    3
#define R_X86_64_NONE      0
#define R_X86_64_64        1
#define R_X86_64_GLOB_DAT  6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE  8
#define R_X86_64_DTPMOD64  16
#define R_X86_64_DTPOFF64  17
#define R_X86_64_TPOFF64   18
#define R_X86_64_GOTTPOFF  22

struct elf64_dyn {
    int64_t  d_tag;
    uint64_t d_val;
};

struct elf64_rela {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
};

struct elf64_sym {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
};

_Static_assert(sizeof(struct elf64_sym) == 24, "ELF64 symbol is 24 bytes");

struct elf_dyn_info {
    uint64_t strtab, strsz, symtab, syment, hash, gnu_hash;
    uint64_t rela, relasz, relaent;
    uint64_t jmprel, jmprelsz, pltrel;
    uint64_t needed[8];
    int      nneeded;
};

struct elf_lib {
    int      used;
    char     name[32];
    uint64_t bias;
    uint64_t module;
    uint64_t tls_base;
    struct elf_dyn_info di;
};

/* Static TLS blocks are carved top-down below USER_TLS_ADDR. The anchor page
 * holds the module base table at FS:16 + 8*(module-1); the executable stub at
 * USER_TLS_STUB_ADDR implements the simple __tls_get_addr(tls_index *). */
struct elf_tls_result {
    int      present;
    uint64_t module;
    uint64_t block_base;
    uint64_t memsz;
    uint64_t align;
    uint64_t cursor;
};

static uint64_t align_up_u64(uint64_t v, uint64_t a)
{
    if (a <= 1)
        return v;
    return (v + a - 1) & ~(a - 1);
}

static uint64_t map_zero_leaf(struct elf_page *pages, unsigned *count,
                              unsigned cap, uint64_t va, int writable, int exec)
{
    uint64_t phys = paging_translate(va);
    if (phys == 0) {
        if (*count >= cap)
            return 0;
        phys = pmm_alloc_frame();
        if (phys == 0)
            return 0;
        memset(pmm_phys_to_virt(phys), 0, (size_t)PAGE_SIZE);
        paging_map_page(va, phys, PTE_WRITE | PTE_USER | (exec ? 0 : PTE_NX));
    }
    if (remember_page(pages, count, cap, va, phys, writable, exec) != 0)
        return 0;
    return phys;
}

static int va_write_bytes(const struct elf_page *pages, unsigned count,
                          uint64_t va, const void *src, uint64_t len)
{
    const uint8_t *s = (const uint8_t *)src;
    while (len) {
        uint64_t page = va & PAGE_MASK;
        uint64_t off = va & ~PAGE_MASK;
        uint64_t n = PAGE_SIZE - off;
        if (n > len)
            n = len;
        const struct elf_page *pg = NULL;
        for (unsigned i = 0; i < count; i++)
            if (pages[i].va == page) { pg = &pages[i]; break; }
        if (pg == NULL || pg->phys == 0)
            return -1;
        memcpy((uint8_t *)(uintptr_t)pmm_phys_to_virt(pg->phys) + off, s,
               (size_t)n);
        s += n;
        va += n;
        len -= n;
    }
    return 0;
}

static int va_write_u64(const struct elf_page *pages, unsigned count,
                        uint64_t va, uint64_t val)
{
    return va_write_bytes(pages, count, va, &val, sizeof val);
}

static int ensure_tls_stub(struct elf_page *pages, unsigned *count, unsigned cap)
{
    /* mov (%rdi),%rcx; mov 8(%rdi),%rax; mov %fs:8(,%rcx,8),%rdx;
     * add %rdx,%rax; ret  -- module table entry m is at FS:8+8*m. */
    static const uint8_t code[] = {
        0x48, 0x8b, 0x0f,
        0x48, 0x8b, 0x47, 0x08,
        0x64, 0x48, 0x8b, 0x14, 0xcd, 0x08, 0x00, 0x00, 0x00,
        0x48, 0x01, 0xd0,
        0xc3
    };
    if (map_zero_leaf(pages, count, cap, USER_TLS_STUB_ADDR, 0, 1) == 0)
        return -1;
    if (va_write_bytes(pages, *count, USER_TLS_STUB_ADDR, code,
                       sizeof code) != 0)
        return -1;
    return 0;
}

static int tls_prepare(int fd, const struct elf64_phdr *tls,
                       struct elf_page *pages, unsigned *count, unsigned cap,
                       struct elf_tls_result *tr)
{
    if (tls == NULL)
        return 0;
    if (!tr->present) {
        tr->present = 1;
        tr->cursor = USER_TLS_ADDR;
    }
    if (tls->p_filesz > tls->p_memsz) {
        reject("PT_TLS p_memsz is smaller than p_filesz", tls->p_memsz);
        return -1;
    }
    uint64_t align = tls->p_align ? tls->p_align : 1;
    if ((align & (align - 1)) != 0 || align > PAGE_SIZE) {
        reject("unsupported PT_TLS alignment", align);
        return -1;
    }
    if (tr->module >= 8) {
        reject("too many TLS modules", tr->module);
        return -1;
    }
    tr->module++;
    uint64_t module = tr->module;
    uint64_t misalign = tls->p_vaddr & (align - 1);
    uint64_t span = align_up_u64(misalign + tls->p_memsz, align);
    if (span > tr->cursor - USER_TLS_POOL_BASE) {
        reject("static TLS block does not fit in the TLS pool",
               tls->p_memsz);
        return -1;
    }
    uint64_t start = (tr->cursor - span) & ~(align - 1);
    if (start < USER_TLS_POOL_BASE || start + span > tr->cursor) {
        reject("static TLS block outside the TLS pool", start);
        return -1;
    }
    for (uint64_t va = start & PAGE_MASK; va < USER_TLS_ADDR;
         va += PAGE_SIZE) {
        if (map_zero_leaf(pages, count, cap, va, 1, 0) == 0) {
            reject("static TLS needs more pages than the loader allows", va);
            return -1;
        }
    }
    uint64_t dst = start + misalign;
    uint64_t done = 0;
    while (done < tls->p_filesz) {
        uint64_t page = dst & PAGE_MASK;
        uint64_t off = dst & ~PAGE_MASK;
        uint64_t n = PAGE_SIZE - off;
        if (n > tls->p_filesz - done)
            n = tls->p_filesz - done;
        uint64_t phys = paging_translate(page);
        if (phys == 0) {
            reject("static TLS data page vanished", page);
            return -1;
        }
        if (vfs_pread(fd, pmm_phys_to_virt(phys) + off, n,
                      tls->p_offset + done) != (int64_t)n) {
            reject("short read on static TLS image data", tls->p_offset);
            return -1;
        }
        done += n;
        dst += n;
    }
    if (map_zero_leaf(pages, count, cap, USER_TLS_ADDR, 1, 0) == 0) {
        reject("cannot map the TLS anchor page", USER_TLS_ADDR);
        return -1;
    }
    if (va_write_u64(pages, *count,
                     USER_TLS_ADDR + 16 + (module - 1) * 8, start) != 0) {
        reject("cannot write the TLS module table", module);
        return -1;
    }
    if (ensure_tls_stub(pages, count, cap) != 0) {
        reject("cannot map the __tls_get_addr stub", USER_TLS_STUB_ADDR);
        return -1;
    }
    tr->cursor = start;
    tr->block_base = start;
    tr->memsz = tls->p_memsz;
    tr->align = align;
    return 0;
}

static int parse_dynamic(const struct elf_page *pages, unsigned count,
                         uint64_t dyn_va, uint64_t dyn_sz,
                         struct elf_dyn_info *di)
{
    memset(di, 0, sizeof *di);
    di->relaent = sizeof(struct elf64_rela);
    di->syment = sizeof(struct elf64_sym);
    if (dyn_va == 0 || dyn_sz == 0)
        return 0;
    for (uint64_t off = 0; off + sizeof(struct elf64_dyn) <= dyn_sz;
         off += sizeof(struct elf64_dyn)) {
        struct elf64_dyn d;
        if (image_read(pages, count, dyn_va + off, &d, sizeof d) != 0) {
            reject("dynamic segment is outside the image", dyn_va + off);
            return -1;
        }
        if (d.d_tag == DT_NULL)
            break;
        if (d.d_tag == DT_STRTAB) di->strtab = d.d_val;
        else if (d.d_tag == DT_STRSZ) di->strsz = d.d_val;
        else if (d.d_tag == DT_SYMTAB) di->symtab = d.d_val;
        else if (d.d_tag == DT_SYMENT) di->syment = d.d_val;
        else if (d.d_tag == DT_HASH) di->hash = d.d_val;
        else if (d.d_tag == DT_GNU_HASH) di->gnu_hash = d.d_val;
        else if (d.d_tag == DT_RELA) di->rela = d.d_val;
        else if (d.d_tag == DT_RELASZ) di->relasz = d.d_val;
        else if (d.d_tag == DT_RELAENT) di->relaent = d.d_val;
        else if (d.d_tag == DT_JMPREL) di->jmprel = d.d_val;
        else if (d.d_tag == DT_PLTRELSZ) di->jmprelsz = d.d_val;
        else if (d.d_tag == DT_PLTREL) di->pltrel = d.d_val;
        else if (d.d_tag == DT_NEEDED && di->nneeded < 8)
            di->needed[di->nneeded++] = d.d_val;
    }
    return 0;
}

static int dyn_read_name(const struct elf_dyn_info *di, uint64_t bias,
                         const struct elf_page *pages, unsigned count,
                         uint32_t off, char *name, unsigned cap)
{
    if (name == NULL || cap == 0)
        return 0;
    name[0] = '\0';
    if (di->strtab == 0 || off >= di->strsz)
        return -1;
    uint64_t str_va = di->strtab + bias + off;
    for (unsigned i = 0; i + 1 < cap; i++) {
        char ch;
        if (image_read(pages, count, str_va + i, &ch, 1) != 0)
            return -1;
        name[i] = ch;
        if (ch == '\0')
            return 0;
    }
    name[cap - 1] = '\0';
    return 0;
}

static int dyn_symbol(const struct elf_dyn_info *di, uint64_t bias,
                      const struct elf_page *pages, unsigned count,
                      uint32_t index, struct elf64_sym *sym,
                      char *name, unsigned cap)
{
    if (di->symtab == 0 || di->strtab == 0 ||
        di->syment != sizeof(struct elf64_sym))
        return -1;
    uint64_t sym_va = di->symtab + bias + (uint64_t)index * di->syment;
    if (image_read(pages, count, sym_va, sym, sizeof *sym) != 0)
        return -1;
    if (name == NULL || cap == 0)
        return 0;
    return dyn_read_name(di, bias, pages, count, sym->st_name, name, cap);
}

static uint64_t lib_symbol_count(const struct elf_dyn_info *di,
                                 const struct elf_page *pages, unsigned count,
                                 uint64_t bias)
{
    if (di->hash != 0) {
        uint32_t hdr[2];
        if (image_read(pages, count, di->hash + bias, hdr, sizeof hdr) == 0 &&
            hdr[1] > 0 && hdr[1] < 2048)
            return hdr[1];
    }
    if (di->strtab > di->symtab && di->syment != 0)
        return (di->strtab - di->symtab) / di->syment;
    return 0;
}

static uint32_t gnu_hash_name(const char *s)
{
    uint32_t h = 5381;
    while (*s)
        h = h * 33 + (uint8_t)*s++;
    return h;
}

static int lib_find_symbol_gnu(const struct elf_lib *lib,
                               const struct elf_page *pages, unsigned count,
                               const char *want, uint64_t *out)
{
    const struct elf_dyn_info *di = &lib->di;
    if (di->gnu_hash == 0 || di->symtab == 0 || di->strtab == 0)
        return 0;
    uint32_t hdr[4];
    if (image_read(pages, count, di->gnu_hash + lib->bias, hdr, sizeof hdr) != 0)
        return 0;
    uint32_t nbuckets = hdr[0], symoffset = hdr[1], bloom_size = hdr[2];
    uint32_t bloom_shift = hdr[3];
    (void)bloom_shift;
    if (nbuckets == 0 || nbuckets > 4096 || bloom_size > 4096 || symoffset > 8192)
        return 0;
    uint64_t buckets_va = di->gnu_hash + lib->bias + 16 + (uint64_t)bloom_size * 8;
    uint64_t chains_va = buckets_va + (uint64_t)nbuckets * 4;
    uint32_t h = gnu_hash_name(want);
    uint32_t bucket = 0;
    if (image_read(pages, count, buckets_va + (uint64_t)(h % nbuckets) * 4,
                   &bucket, 4) != 0)
        return 0;
    if (bucket < symoffset)
        return 0;
    uint32_t idx = bucket;
    for (uint32_t guard = 0; guard < 4096 && idx < 8192; guard++, idx++) {
        uint32_t chain = 0;
        if (image_read(pages, count, chains_va + (uint64_t)(idx - symoffset) * 4,
                       &chain, 4) != 0)
            return 0;
        if ((chain | 1) == (h | 1)) {
            struct elf64_sym sym;
            char name[128];
            if (dyn_symbol(di, lib->bias, pages, count, idx, &sym,
                           name, sizeof name) == 0 &&
                sym.st_shndx != 0 && strcmp(name, want) == 0) {
                *out = sym.st_value + lib->bias;
                return 1;
            }
        }
        if (chain & 1)
            break;
    }
    return 0;
}

static int lib_find_symbol(const struct elf_lib *lib,
                           const struct elf_page *pages, unsigned count,
                           const char *want, uint64_t *out)
{
    if (!lib->used || lib->di.symtab == 0 || lib->di.strtab == 0)
        return 0;
    if (lib->di.gnu_hash != 0 &&
        lib_find_symbol_gnu(lib, pages, count, want, out))
        return 1;
    uint64_t n = lib_symbol_count(&lib->di, pages, count, lib->bias);
    if (n > 2048)
        n = 2048;
    for (uint64_t i = 1; i < n; i++) {
        struct elf64_sym sym;
        char name[128];
        if (dyn_symbol(&lib->di, lib->bias, pages, count, (uint32_t)i,
                       &sym, name, sizeof name) != 0)
            continue;
        if (sym.st_shndx == 0)
            continue;
        if (strcmp(name, want) == 0) {
            *out = sym.st_value + lib->bias;
            return 1;
        }
    }
    return 0;
}

static int resolve_dyn_symbol(const char *name, const struct elf64_sym *sym,
                              uint64_t bias, struct elf_page *pages,
                              unsigned *count, unsigned cap,
                              const struct elf_lib *libs, int nlibs,
                              uint64_t *out)
{
    if (strcmp(name, "__tls_get_addr") == 0) {
        if (ensure_tls_stub(pages, count, cap) != 0) {
            reject("cannot map the __tls_get_addr stub", USER_TLS_STUB_ADDR);
            return -1;
        }
        *out = USER_TLS_STUB_ADDR;
        return 0;
    }
    if (sym->st_shndx != 0) {
        *out = sym->st_value + bias;
        return 0;
    }
    for (int i = 0; i < nlibs; i++) {
        if (lib_find_symbol(&libs[i], pages, *count, name, out))
            return 0;
    }
    serial_write("elf: unresolved symbol ");
    serial_write(name[0] ? name : "?");
    serial_write("\n");
    return -1;
}

static int apply_rela_table(const struct elf64_rela *relas, uint64_t n,
                            uint64_t bias, const struct elf_dyn_info *di,
                            struct elf_page *pages, unsigned *count,
                            unsigned cap, uint64_t module,
                            uint64_t obj_tls_base,
                            const struct elf_lib *libs, int nlibs)
{
    for (uint64_t off = 0; off < n; off++) {
        const struct elf64_rela *r = &relas[off];
        uint32_t type = (uint32_t)(r->r_info & 0xFFFFFFFFULL);
        uint32_t symidx = (uint32_t)(r->r_info >> 32);
        if (type == R_X86_64_NONE)
            continue;
        uint64_t target = r->r_offset + bias;
        uint64_t value = 0;
        char name[128];
        struct elf64_sym sym;
        memset(&sym, 0, sizeof sym);
        name[0] = '\0';
        if (type == R_X86_64_RELATIVE) {
            value = (uint64_t)r->r_addend + bias;
        } else if (type == R_X86_64_DTPMOD64) {
            value = module;
        } else if (type == R_X86_64_DTPOFF64) {
            if (dyn_symbol(di, bias, pages, *count, symidx, &sym,
                           name, sizeof name) != 0) {
                reject("bad TLS symbol in DTPOFF64", symidx);
                return -1;
            }
            value = sym.st_value + (uint64_t)r->r_addend;
        } else if (type == R_X86_64_TPOFF64 || type == R_X86_64_GOTTPOFF) {
            if (dyn_symbol(di, bias, pages, *count, symidx, &sym,
                           name, sizeof name) != 0) {
                reject("bad TLS symbol in TPOFF relocation", symidx);
                return -1;
            }
            int64_t tpoff = (int64_t)(obj_tls_base - USER_TLS_ADDR) +
                            (int64_t)sym.st_value + r->r_addend;
            value = (uint64_t)tpoff;
        } else if (type == R_X86_64_64 || type == R_X86_64_GLOB_DAT ||
                   type == R_X86_64_JUMP_SLOT) {
            if (symidx == 0 && type == R_X86_64_64) {
                value = (uint64_t)r->r_addend + bias;
            } else {
                if (dyn_symbol(di, bias, pages, *count, symidx, &sym,
                               name, sizeof name) != 0) {
                    reject("bad symbol index in relocation", symidx);
                    return -1;
                }
                uint64_t addr = 0;
                if (resolve_dyn_symbol(name, &sym, bias, pages, count, cap,
                                       libs, nlibs, &addr) != 0)
                    return -1;
                value = addr + (uint64_t)r->r_addend;
                if (type == R_X86_64_GLOB_DAT || type == R_X86_64_JUMP_SLOT)
                    value = addr;
            }
        } else {
            reject("unsupported relocation type", type);
            return -1;
        }
        if (image_write_u64(pages, *count, target, value) != 0) {
            reject("relocation target is outside the image", target);
            return -1;
        }
    }
    return 0;
}

static int apply_dynamic_info(const struct elf_dyn_info *di, uint64_t bias,
                              struct elf_page *pages, unsigned *count,
                              unsigned cap, uint64_t module,
                              uint64_t obj_tls_base,
                              const struct elf_lib *libs, int nlibs)
{
    if (di->rela != 0 && di->relasz != 0) {
        if (di->relaent != sizeof(struct elf64_rela) ||
            di->relasz % sizeof(struct elf64_rela) != 0) {
            reject("unsupported RELA table shape", di->relasz);
            return -1;
        }
        uint64_t n = di->relasz / sizeof(struct elf64_rela);
        for (uint64_t i = 0; i < n; i++) {
            struct elf64_rela r;
            if (image_read(pages, *count,
                           di->rela + bias + i * sizeof r, &r, sizeof r) != 0) {
                reject("relocation entry is outside the image",
                       di->rela + i * sizeof r);
                return -1;
            }
            if (apply_rela_table(&r, 1, bias, di, pages, count, cap,
                                 module, obj_tls_base, libs, nlibs) != 0)
                return -1;
        }
    }
    if (di->jmprel != 0 && di->jmprelsz != 0) {
        if (di->pltrel != DT_RELA ||
            di->jmprelsz % sizeof(struct elf64_rela) != 0) {
            reject("unsupported PLT relocation table", di->jmprelsz);
            return -1;
        }
        uint64_t n = di->jmprelsz / sizeof(struct elf64_rela);
        for (uint64_t i = 0; i < n; i++) {
            struct elf64_rela r;
            if (image_read(pages, *count,
                           di->jmprel + bias + i * sizeof r, &r, sizeof r) != 0) {
                reject("PLT relocation entry is outside the image",
                       di->jmprel + i * sizeof r);
                return -1;
            }
            if (apply_rela_table(&r, 1, bias, di, pages, count, cap,
                                 module, obj_tls_base, libs, nlibs) != 0)
                return -1;
        }
    }
    return 0;
}

static int load_library(const char *name, struct elf_page *pages,
                        unsigned *count, unsigned cap,
                        struct elf_tls_result *tr, struct elf_lib *libs,
                        int *nlibs, int depth)
{
    if (name == NULL || name[0] == '\0' || strlen(name) >= 40) {
        reject("bad shared library name", 0);
        return -1;
    }
    for (const char *q = name; *q; q++)
        if (*q == '/' || *q == '\\') {
            reject("shared library name contains a path separator", 0);
            return -1;
        }
    for (int i = 0; i < *nlibs; i++)
        if (libs[i].used && strcmp(libs[i].name, name) == 0)
            return 0;
    if (*nlibs >= ELF_MAX_LIBS || depth > ELF_MAX_LIBS) {
        reject("too many shared libraries", (uint64_t)*nlibs);
        return -1;
    }
    char path[64];
    unsigned k = 0;
    const char *pre = "/lib/";
    while (pre[k]) { path[k] = pre[k]; k++; }
    for (unsigned i = 0; name[i] && k + 1 < sizeof path; i++)
        path[k++] = name[i];
    path[k] = '\0';

    int fd = (int)vfs_open(path);
    if (fd < 0) {
        serial_write("elf: cannot open shared library ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    int64_t size = vfs_size(fd);
    struct elf64_ehdr eh;
    if (size < (int64_t)sizeof eh ||
        vfs_pread(fd, &eh, sizeof eh, 0) != (int64_t)sizeof eh ||
        check_header(&eh, (uint64_t)size) != 0) {
        vfs_close(fd);
        return -1;
    }
    if (eh.e_type != ET_DYN) {
        reject("shared library is not ET_DYN", eh.e_type);
        vfs_close(fd);
        return -1;
    }
    struct elf64_phdr raw[ELF_MAX_SEGMENTS];
    struct elf64_phdr segs[ELF_MAX_SEGMENTS];
    unsigned nseg = 0;
    uint64_t dyn_off = 0, dyn_sz = 0;
    struct elf64_phdr tls_ph;
    int have_tls = 0;
    memset(&tls_ph, 0, sizeof tls_ph);
    for (unsigned i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph;
        uint64_t at = eh.e_phoff + (uint64_t)i * eh.e_phentsize;
        if (vfs_pread(fd, &ph, sizeof ph, at) != (int64_t)sizeof ph) {
            reject("cannot read shared library program header", i);
            vfs_close(fd);
            return -1;
        }
        if (ph.p_type == PT_DYNAMIC) {
            dyn_off = ph.p_vaddr;
            dyn_sz = ph.p_filesz;
        } else if (ph.p_type == PT_TLS) {
            tls_ph = ph;
            have_tls = 1;
        } else if (ph.p_type == PT_LOAD && !(ph.p_memsz == 0 && ph.p_filesz == 0)) {
            if (nseg >= ELF_MAX_SEGMENTS) {
                vfs_close(fd);
                reject("shared library has too many segments", nseg);
                return -1;
            }
            raw[nseg++] = ph;
        }
    }
    if (nseg == 0) {
        reject("shared library has no PT_LOAD", 0);
        vfs_close(fd);
        return -1;
    }
    uint64_t minva = raw[0].p_vaddr;
    for (unsigned i = 1; i < nseg; i++)
        if (raw[i].p_vaddr < minva)
            minva = raw[i].p_vaddr;
    uint64_t base = USER_LIB_BASE + (uint64_t)(*nlibs) * USER_LIB_STRIDE;
    uint64_t bias = base - (minva & PAGE_MASK);
    for (unsigned i = 0; i < nseg; i++) {
        segs[i] = raw[i];
        segs[i].p_vaddr += bias;
        if (check_segment(&segs[i], (uint64_t)size) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    uint64_t bl = 0, bz = 0;
    for (unsigned i = 0; i < nseg; i++) {
        if (fill_segment(fd, &segs[i], &bl, &bz, pages, count, cap) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    uint64_t lib_module = 0, lib_tls_base = 0;
    if (have_tls) {
        if (tls_prepare(fd, &tls_ph, pages, count, cap, tr) != 0) {
            vfs_close(fd);
            return -1;
        }
        lib_module = tr->module;
        lib_tls_base = tr->block_base;
    }
    if (dyn_off != 0)
        dyn_off += bias;
    int idx = *nlibs;
    struct elf_lib *slot = &libs[idx];
    memset(slot, 0, sizeof *slot);
    slot->used = 1;
    unsigned nl = 0;
    while (name[nl] && nl + 1 < sizeof slot->name) {
        slot->name[nl] = name[nl];
        nl++;
    }
    slot->name[nl] = '\0';
    slot->bias = bias;
    slot->module = lib_module;
    slot->tls_base = lib_tls_base;
    if (dyn_off != 0 && dyn_sz != 0 &&
        parse_dynamic(pages, *count, dyn_off, dyn_sz, &slot->di) != 0) {
        vfs_close(fd);
        return -1;
    }
    (*nlibs)++;
    for (int i = 0; i < slot->di.nneeded; i++) {
        char dep[48];
        if (dyn_read_name(&slot->di, bias, pages, *count,
                          (uint32_t)slot->di.needed[i], dep, sizeof dep) != 0) {
            reject("bad DT_NEEDED name in shared library", (uint64_t)i);
            vfs_close(fd);
            return -1;
        }
        if (load_library(dep, pages, count, cap, tr, libs, nlibs,
                         depth + 1) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    if (slot->di.rela != 0 || slot->di.jmprel != 0) {
        if (apply_dynamic_info(&slot->di, bias, pages, count, cap,
                               lib_module ? lib_module : 1, lib_tls_base,
                               libs, *nlibs) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    vfs_close(fd);
    serial_write("elf: shared library ");
    serial_write(name);
    serial_write(" at ");
    serial_write_hex(base);
    serial_write("\n");
    return 0;
}

static int entry_is_mapped(const struct elf_page *pages, unsigned count,
                           uint64_t entry);

static int load_interp(const char *name, struct elf_page *pages,
                       unsigned *count, unsigned cap, uint64_t *entry_out,
                       uint64_t *base_out)
{
    if (name == NULL || name[0] != '/' || strlen(name) >= 64) {
        reject("bad PT_INTERP path", 0);
        return -1;
    }
    int fd = (int)vfs_open(name);
    if (fd < 0) {
        serial_write("elf: cannot open interpreter ");
        serial_write(name);
        serial_write("\n");
        return -1;
    }
    int64_t size = vfs_size(fd);
    struct elf64_ehdr eh;
    if (size < (int64_t)sizeof eh ||
        vfs_pread(fd, &eh, sizeof eh, 0) != (int64_t)sizeof eh ||
        check_header(&eh, (uint64_t)size) != 0) {
        vfs_close(fd);
        return -1;
    }
    if (eh.e_type != ET_DYN) {
        reject("interpreter is not ET_DYN", eh.e_type);
        vfs_close(fd);
        return -1;
    }
    struct elf64_phdr raw[ELF_MAX_SEGMENTS];
    struct elf64_phdr segs[ELF_MAX_SEGMENTS];
    unsigned nseg = 0;
    uint64_t dyn_off = 0, dyn_sz = 0;
    for (unsigned i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph;
        uint64_t at = eh.e_phoff + (uint64_t)i * eh.e_phentsize;
        if (vfs_pread(fd, &ph, sizeof ph, at) != (int64_t)sizeof ph) {
            vfs_close(fd);
            return -1;
        }
        if (ph.p_type == PT_DYNAMIC) {
            dyn_off = ph.p_vaddr;
            dyn_sz = ph.p_filesz;
        } else if (ph.p_type == PT_LOAD && !(ph.p_memsz == 0 && ph.p_filesz == 0)) {
            if (nseg >= ELF_MAX_SEGMENTS) {
                vfs_close(fd);
                return -1;
            }
            raw[nseg++] = ph;
        }
    }
    if (nseg == 0) {
        vfs_close(fd);
        return -1;
    }
    uint64_t minva = raw[0].p_vaddr;
    for (unsigned i = 1; i < nseg; i++)
        if (raw[i].p_vaddr < minva)
            minva = raw[i].p_vaddr;
    uint64_t base = USER_INTERP_BASE;
    uint64_t bias = base - (minva & PAGE_MASK);
    for (unsigned i = 0; i < nseg; i++) {
        segs[i] = raw[i];
        segs[i].p_vaddr += bias;
        if (check_segment(&segs[i], (uint64_t)size) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    uint64_t bl = 0, bz = 0;
    for (unsigned i = 0; i < nseg; i++) {
        if (fill_segment(fd, &segs[i], &bl, &bz, pages, count, cap) != 0) {
            vfs_close(fd);
            return -1;
        }
    }
    if (dyn_off != 0 && dyn_sz != 0) {
        struct elf_dyn_info di;
        if (parse_dynamic(pages, *count, dyn_off + bias, dyn_sz, &di) != 0) {
            vfs_close(fd);
            return -1;
        }
        if ((di.rela != 0 && di.relasz != 0) || (di.jmprel != 0 && di.jmprelsz != 0)) {
            if (apply_dynamic_info(&di, bias, pages, count, cap, 1, 0,
                                   NULL, 0) != 0) {
                vfs_close(fd);
                return -1;
            }
        }
    }
    uint64_t entry = eh.e_entry + bias;
    vfs_close(fd);
    if (!entry_is_mapped(pages, *count, entry)) {
        reject("interpreter e_entry is outside its image", entry);
        return -1;
    }
    *entry_out = entry;
    *base_out = base;
    serial_write("elf: interpreter ");
    serial_write(name);
    serial_write(" at ");
    serial_write_hex(base);
    serial_write("\n");
    return 0;
}

static int entry_is_mapped(const struct elf_page *pages, unsigned count,
                           uint64_t entry)
{
    /* The entry must fall in a page we mapped — otherwise iretq takes a fetch
     * fault and the report says "general protection fault" where the truth is
     * "bad file". */
    for (unsigned i = 0; i < count; i++)
        if (pages[i].va == (entry & PAGE_MASK))
            return 1;
    return 0;
}

/* The shared body. `pages`/`count`/`cap` is the caller's leaf list, and the
 * image lands in whatever table paging_set_working() last selected — the boot
 * table for the shell, a freshly cloned one for a process. */
static int elf_load_core(int fd, struct elf_report *rep,
                         struct elf_page *pages, unsigned *count, unsigned cap)
{
    struct elf64_phdr raw_segs[ELF_MAX_SEGMENTS];
    struct elf64_phdr segs[ELF_MAX_SEGMENTS];
    unsigned seg_count = 0;
    uint64_t dyn_va = 0, dyn_sz = 0;
    struct elf64_phdr tls_ph;
    int have_tls = 0;
    struct elf64_ehdr eh;
    char interp_name[64];
    int have_interp = 0;
    memset(interp_name, 0, sizeof interp_name);

    memset(rep, 0, sizeof *rep);
    memset(&tls_ph, 0, sizeof tls_ph);

    int64_t size = vfs_size(fd);
    if (size < 0)
        return -1;
    if ((uint64_t)size < sizeof(eh)) {
        reject("file is smaller than an ELF64 header", (uint64_t)size);
        return -1;
    }
    if (vfs_pread(fd, &eh, sizeof eh, 0) != (int64_t)sizeof eh) {
        reject("cannot read the ELF header", 0);
        return -1;
    }
    if (check_header(&eh, (uint64_t)size) != 0)
        return -1;

    /* Read the program headers one at a time: 56 bytes each, and the table
     * never needs to live in the kernel at the same time as the image. */
    for (unsigned i = 0; i < eh.e_phnum; i++) {
        struct elf64_phdr ph;
        uint64_t at = eh.e_phoff + (uint64_t)i * eh.e_phentsize;
        if (vfs_pread(fd, &ph, sizeof ph, at) != (int64_t)sizeof ph) {
            reject("cannot read program header", i);
            return -1;
        }
        if (ph.p_type == PT_DYNAMIC) {
            dyn_va = ph.p_vaddr;
            dyn_sz = ph.p_filesz;
            continue;
        }
        if (ph.p_type == PT_TLS) {
            tls_ph = ph;
            have_tls = 1;
            continue;
        }
        if (ph.p_type == PT_INTERP) {
            if (ph.p_filesz == 0 || ph.p_filesz >= sizeof interp_name) {
                reject("bad PT_INTERP size", ph.p_filesz);
                return -1;
            }
            if (vfs_pread(fd, interp_name, ph.p_filesz, ph.p_offset) !=
                (int64_t)ph.p_filesz) {
                reject("cannot read PT_INTERP path", ph.p_offset);
                return -1;
            }
            interp_name[ph.p_filesz] = '\0';
            have_interp = 1;
            continue;
        }
        if (ph.p_type != PT_LOAD)
            continue;
        /* ld lists an empty .bss as a PT_LOAD that asks for no memory and
         * carries no bytes — the first program with nothing writable
         * (/bin/echo) is what found it. There is no page to map and no byte
         * to copy, so it is skipped rather than loaded; refusing it would
         * have refused a perfectly good image. A segment that HAS file bytes
         * but no room for them is still the error it looks like, and
         * p_memsz < p_filesz above is exactly that check. */
        if (ph.p_memsz == 0 && ph.p_filesz == 0)
            continue;
        if (seg_count >= ELF_MAX_SEGMENTS) {
            reject("too many PT_LOAD segments", seg_count);
            return -1;
        }
        raw_segs[seg_count++] = ph;
    }

    if (seg_count == 0) {
        reject("image has no PT_LOAD segment", 0);
        return -1;
    }

    /* ET_DYN has no fixed address: pick a page-aligned load bias so the lowest
     * segment starts at USER_BASE (or keep the link address if it is already
     * in the user window). ET_EXEC keeps bias 0. */
    uint64_t bias = 0;
    if (eh.e_type == ET_DYN) {
        uint64_t minva = raw_segs[0].p_vaddr;
        for (unsigned i = 1; i < seg_count; i++)
            if (raw_segs[i].p_vaddr < minva)
                minva = raw_segs[i].p_vaddr;
        uint64_t minpage = minva & PAGE_MASK;
        if (minpage < USER_BASE || minpage >= USER_ADDR_LIMIT)
            bias = USER_BASE - minpage;
    }
    if (dyn_va != 0)
        dyn_va += bias;
    uint64_t phdr_va = 0;
    for (unsigned i = 0; i < seg_count; i++) {
        if (eh.e_phoff >= raw_segs[i].p_offset &&
            eh.e_phoff + (uint64_t)eh.e_phnum * eh.e_phentsize <=
                raw_segs[i].p_offset + raw_segs[i].p_filesz) {
            phdr_va = raw_segs[i].p_vaddr + bias + (eh.e_phoff - raw_segs[i].p_offset);
            break;
        }
    }

    for (unsigned i = 0; i < seg_count; i++) {
        segs[i] = raw_segs[i];
        segs[i].p_vaddr += bias;
        if (check_segment(&segs[i], (uint64_t)size) != 0)
            return -1;
    }

    for (unsigned i = 0; i < seg_count; i++) {
        if (fill_segment(fd, &segs[i], &rep->bytes_loaded, &rep->bytes_zeroed,
                         pages, count, cap) != 0)
            return -1;
    }

    struct elf_tls_result tls;
    memset(&tls, 0, sizeof tls);
    if (tls_prepare(fd, have_tls ? &tls_ph : NULL, pages, count, cap,
                    &tls) != 0)
        return -1;
    struct elf_lib libs[ELF_MAX_LIBS];
    memset(libs, 0, sizeof libs);
    int nlibs = 0;
    struct elf_dyn_info main_di;
    memset(&main_di, 0, sizeof main_di);
    uint64_t main_module = tls.present ? tls.module : 1;
    uint64_t main_tls_base = tls.present ? tls.block_base : 0;
    if (dyn_va != 0 && dyn_sz != 0) {
        if (parse_dynamic(pages, *count, dyn_va, dyn_sz, &main_di) != 0)
            return -1;
        for (int i = 0; i < main_di.nneeded; i++) {
            char dep[48];
            if (dyn_read_name(&main_di, bias, pages, *count,
                              (uint32_t)main_di.needed[i], dep,
                              sizeof dep) != 0) {
                reject("bad DT_NEEDED name", (uint64_t)i);
                return -1;
            }
            if (load_library(dep, pages, count, cap, &tls, libs, &nlibs,
                             0) != 0)
                return -1;
        }
        if (apply_dynamic_info(&main_di, bias, pages, count, cap,
                               main_module, main_tls_base, libs,
                               nlibs) != 0)
            return -1;
    }

    uint64_t entry = eh.e_entry + bias;
    rep->main_entry = entry;
    rep->phdr = phdr_va;
    uint64_t interp_base = 0;
    if (have_interp) {
        uint64_t ientry = 0;
        if (load_interp(interp_name, pages, count, cap, &ientry,
                        &interp_base) != 0)
            return -1;
        entry = ientry;
    }
    rep->interp_base = interp_base;
    if (!entry_is_mapped(pages, *count, entry)) {
        reject("e_entry is outside every mapped segment", entry);
        return -1;
    }

    /* Pass 2: lower the flags the file asked for. Nothing writes to these
     * pages again, so read-only code stays read-only and non-PF_X pages get
     * NX (data, rodata, bss; the stack and mmap are NX too). */
    for (unsigned i = 0; i < *count; i++) {
        uint64_t flags = PTE_USER | (pages[i].writable ? PTE_WRITE : 0) |
                         (pages[i].exec ? 0 : PTE_NX);
        uint64_t phys = paging_translate(pages[i].va);
        if (phys == 0) {
            reject("page vanished between mapping and protection", pages[i].va);
            return -1;
        }
        paging_map_page(pages[i].va, phys, flags);
        if (!pages[i].writable)
            rep->ro_pages++;
    }

    rep->entry    = entry;
    rep->segments = seg_count;
    rep->pages    = *count;

    /* pages[] is filled in segment order, and a file may list its segments in
     * any order at all, so the extent is a min/max, not first/last. */
    rep->low  = pages[0].va;
    rep->high = pages[0].va + PAGE_SIZE;
    for (unsigned i = 1; i < *count; i++) {
        if (pages[i].va < rep->low)
            rep->low = pages[i].va;
        if (pages[i].va + PAGE_SIZE > rep->high)
            rep->high = pages[i].va + PAGE_SIZE;
    }
    return 0;
}

int elf_load(int fd, struct elf_report *rep)
{
    /* The shell has one address space: before a new image is copied in, the
     * previous one's read-only frames must come back, or the copy would be a
     * kernel write into a page the last program left unwritable. */
    release_shell_pages();
    return elf_load_core(fd, rep, shell_pages, &shell_page_count, ELF_MAX_PAGES);
}

int elf_load_pages(int fd, struct elf_report *rep,
                   struct elf_page *out, unsigned cap, unsigned *out_count)
{
    /* A process owns its frames: nothing here frees another image, because
     * each process has its own address space and its own leaf list. */
    return elf_load_core(fd, rep, out, out_count, cap);
}
