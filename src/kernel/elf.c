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
#define DT_NULL      0
#define DT_RELA      7
#define DT_RELASZ    8
#define DT_RELAENT   9
#define R_X86_64_NONE     0
#define R_X86_64_RELATIVE 8

struct elf64_dyn {
    int64_t  d_tag;
    uint64_t d_val;
};

struct elf64_rela {
    uint64_t r_offset;
    uint64_t r_info;
    int64_t  r_addend;
};

static int apply_pie_relocs(uint64_t dyn_va, uint64_t dyn_sz, uint64_t bias,
                            const struct elf_page *pages, unsigned count)
{
    if (dyn_va == 0 || dyn_sz == 0)
        return 0;
    uint64_t rela_va = 0, rela_sz = 0, rela_ent = sizeof(struct elf64_rela);
    for (uint64_t off = 0; off + sizeof(struct elf64_dyn) <= dyn_sz;
         off += sizeof(struct elf64_dyn)) {
        struct elf64_dyn d;
        if (image_read(pages, count, dyn_va + off, &d, sizeof d) != 0) {
            reject("dynamic segment is outside the image", dyn_va + off);
            return -1;
        }
        if (d.d_tag == DT_NULL)
            break;
        if (d.d_tag == DT_RELA)
            rela_va = d.d_val;
        else if (d.d_tag == DT_RELASZ)
            rela_sz = d.d_val;
        else if (d.d_tag == DT_RELAENT)
            rela_ent = d.d_val;
    }
    if (rela_va == 0 || rela_sz == 0)
        return 0;
    if (rela_ent != sizeof(struct elf64_rela) ||
        rela_sz % sizeof(struct elf64_rela) != 0) {
        reject("unsupported RELA table shape", rela_sz);
        return -1;
    }
    for (uint64_t off = 0; off < rela_sz; off += sizeof(struct elf64_rela)) {
        struct elf64_rela r;
        if (image_read(pages, count, rela_va + bias + off, &r, sizeof r) != 0) {
            reject("relocation entry is outside the image", rela_va + off);
            return -1;
        }
        uint32_t type = (uint32_t)(r.r_info & 0xFFFFFFFFULL);
        if (type == R_X86_64_NONE)
            continue;
        if (type != R_X86_64_RELATIVE) {
            reject("unsupported PIE relocation type", type);
            return -1;
        }
        uint64_t target = r.r_offset + bias;
        uint64_t value = (uint64_t)r.r_addend + bias;
        if (image_write_u64(pages, count, target, value) != 0) {
            reject("relocation target is outside the image", target);
            return -1;
        }
    }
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
    struct elf64_ehdr eh;

    memset(rep, 0, sizeof *rep);
    *count = 0;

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

    if (eh.e_type == ET_DYN &&
        apply_pie_relocs(dyn_va, dyn_sz, bias, pages, *count) != 0)
        return -1;

    uint64_t entry = eh.e_entry + bias;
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
