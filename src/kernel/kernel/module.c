/* WindClone — chargeur de modules .wcm (ELF64 ET_REL, x86_64).
 * SPDX-License-Identifier: MIT
 */
#include "module.h"
#include "kmalloc.h"
#include "initrd.h"
#include "serial.h"
#include "string.h"
#include "e1000.h"
#include "gfx.h"
#include "idt.h"
#include "pmm.h"
#include "paging.h"
#include "mm.h"
#include "buddy.h"

/* --- table des symboles exportes par le noyau ------------------------- */

struct wc_ksym {
    const char *name;
    uint64_t    addr;
};

extern int  gfx_ready(void);
extern int  gfx_width(void);
extern int  gfx_height(void);


#define KSYM(sym) { #sym, (uint64_t)(uintptr_t)&sym }

static const struct wc_ksym ksyms[] = {
    KSYM(serial_write),
    KSYM(serial_write_hex),
    KSYM(gfx_ready),
    KSYM(gfx_width),
    KSYM(gfx_height),
    KSYM(pic_unmask),
    KSYM(kmalloc),
    KSYM(kfree),
    KSYM(pmm_alloc_frame),
    KSYM(pmm_free_frame),
    KSYM(paging_map_page),
};
#define NK_SYMS ((int)(sizeof ksyms / sizeof ksyms[0]))

static uint64_t ksym_lookup(const char *name)
{
    for (int i = 0; i < NK_SYMS; i++)
        if (strcmp(ksyms[i].name, name) == 0)
            return ksyms[i].addr;
    return 0;
}

/* --- structures ELF minimales ----------------------------------------- */

#define EI_NIDENT 16
#define ET_REL 1
#define EM_X86_64 62
#define SHT_SYMTAB 2
#define SHT_RELA 4
#define SHT_NOBITS 8
#define SHF_ALLOC 0x2
#define SHN_UNDEF 0
#define STB_LOCAL 0

struct elf64_ehdr {
    unsigned char e_ident[EI_NIDENT];
    uint16_t e_type, e_machine;
    uint32_t e_version;
    uint64_t e_entry, e_phoff, e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
};
struct elf64_shdr {
    uint32_t sh_name, sh_type;
    uint64_t sh_flags, sh_addr, sh_offset, sh_size;
    uint32_t sh_link, sh_info;
    uint64_t sh_addralign, sh_entsize;
};
struct elf64_sym {
    uint32_t st_name;
    uint8_t  st_info, st_other;
    uint16_t st_shndx;
    uint64_t st_value, st_size;
};
struct elf64_rela {
    uint64_t r_offset, r_info;
    int64_t  r_addend;
};
#define R_SYM(i) ((uint32_t)((i) >> 32))
#define R_TYPE(i) ((uint32_t)((i) & 0xffffffffu))

#define R_X86_64_64    1
#define R_X86_64_PC32  2
#define R_X86_64_PLT32 4
#define R_X86_64_32    10
#define R_X86_64_32S   11
#define R_X86_64_PC64  24
#define R_X86_64_PC32_BND 19

static struct wcm_module mods[WCM_MAX];
static int n_mods;

/* Bounded string check on untrusted ELF tables: the offset must be inside
 * [0, size) and a NUL must appear before the end. Used before any strcmp or
 * copy from a section that comes from a .wcm file. */
static int str_in_bounds(const char *base, uint64_t size, uint64_t off)
{
    if (base == NULL || off >= size)
        return 0;
    for (uint64_t i = off; i < size; i++)
        if (base[i] == '\0')
            return 1;
    return 0;
}

int module_count(void) { return n_mods; }
const struct wcm_module *module_at(int i)
{
    if (i < 0 || i >= n_mods) return NULL;
    return &mods[i];
}

void *module_find_symbol(const char *module, const char *name)
{
    for (int i = 0; i < n_mods; i++) {
        if (!mods[i].used)
            continue;
        if (module != NULL && strcmp(mods[i].name, module) != 0)
            continue;
        for (int s = 0; s < mods[i].nsyms; s++)
            if (strcmp(mods[i].syms[s].name, name) == 0)
                return (void *)(uintptr_t)mods[i].syms[s].addr;
    }
    return NULL;
}

/* Un module porte un nom unique dans .wcm_meta. Un second module_load() du
 * meme nom ne recharge pas l'image : il valide le fichier, libere ses tampons
 * temporaires et incremente le compteur de references du module deja charge.
 * Le module n'est libere (exit, image, table) qu'au dernier module_unload(). */
static int module_index(const char *name)
{
    for (int i = 0; i < n_mods; i++) {
        if (mods[i].used && strcmp(mods[i].name, name) == 0)
            return i;
    }
    return -1;
}

int module_refs(const char *name)
{
    if (name == NULL)
        return 0;
    int i = module_index(name);
    return i < 0 ? 0 : mods[i].refs;
}

int module_load(const char *path)
{
    const struct initrd_file *f = initrd_find(path);
    if (f == NULL || f->size < sizeof(struct elf64_ehdr)) {
        serial_write("module: missing ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    if (n_mods >= WCM_MAX)
        return -1;
    const uint8_t *img = f->data;
    const struct elf64_ehdr *eh = (const struct elf64_ehdr *)img;
    if (eh->e_ident[0] != 0x7f || eh->e_ident[1] != 'E' ||
        eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F' ||
        eh->e_ident[4] != 2 || eh->e_ident[5] != 1 ||
        eh->e_type != ET_REL || eh->e_machine != EM_X86_64 ||
        eh->e_shentsize != sizeof(struct elf64_shdr)) {
        serial_write("module: bad ELF header ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    if (eh->e_shnum == 0 || eh->e_shnum > 4096 ||
        eh->e_shoff < sizeof(struct elf64_ehdr) ||
        eh->e_shoff > f->size ||
        (uint64_t)eh->e_shnum * sizeof(struct elf64_shdr) >
            f->size - eh->e_shoff ||
        eh->e_shstrndx >= eh->e_shnum) {
        serial_write("module: bad section table in ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    const struct elf64_shdr *sh = (const struct elf64_shdr *)(img + eh->e_shoff);
    uint32_t shnum = eh->e_shnum;

    /* Every section that lives in the file must fit inside it, and every
     * declared alignment must be a small power of two (the layout below
     * rounds with a mask that only works for powers of two). */
    for (uint32_t i = 0; i < shnum; i++) {
        uint64_t align = sh[i].sh_addralign ? sh[i].sh_addralign : 16;
        if (align > 4096 || (align & (align - 1)) != 0) {
            serial_write("module: bad section alignment in ");
            serial_write(path);
            serial_write("\n");
            return -1;
        }
        if (sh[i].sh_type == SHT_NOBITS)
            continue;
        if (sh[i].sh_offset > f->size ||
            sh[i].sh_size > f->size - sh[i].sh_offset) {
            serial_write("module: section outside the file in ");
            serial_write(path);
            serial_write("\n");
            return -1;
        }
        if ((sh[i].sh_type == SHT_SYMTAB &&
             sh[i].sh_entsize != sizeof(struct elf64_sym)) ||
            (sh[i].sh_type == SHT_SYMTAB &&
             sh[i].sh_size % sizeof(struct elf64_sym) != 0) ||
            (sh[i].sh_type == SHT_RELA &&
             sh[i].sh_entsize != sizeof(struct elf64_rela)) ||
            (sh[i].sh_type == SHT_RELA &&
             sh[i].sh_size % sizeof(struct elf64_rela) != 0)) {
            serial_write("module: bad section entry size in ");
            serial_write(path);
            serial_write("\n");
            return -1;
        }
    }

    /* Taille totale des sections allouees. */
    uint64_t total = 0;
    for (uint32_t i = 0; i < shnum; i++) {
        if (!(sh[i].sh_flags & SHF_ALLOC))
            continue;
        uint64_t align = sh[i].sh_addralign ? sh[i].sh_addralign : 16;
        total = (total + align - 1) & ~(align - 1);
        if (sh[i].sh_size > 512 * 1024 - total) {
            total = 513 * 1024;
            break;
        }
        total += sh[i].sh_size;
    }
    if (total == 0 || total > 512 * 1024) {
        serial_write("module: bad size ");
        serial_write_dec(total);
        serial_write("\n");
        return -1;
    }
    uint8_t *mem = (uint8_t *)kmalloc((size_t)total + 64);
    if (mem == NULL) {
        serial_write("module: out of memory for ");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    memset(mem, 0, (size_t)total + 64);

    uint64_t *sec_base = (uint64_t *)kmalloc(shnum * sizeof(uint64_t));
    if (sec_base == NULL) {
        serial_write("module: out of memory for section table\n");
        kfree(mem);
        return -1;
    }
    uint64_t off = 0;
    for (uint32_t i = 0; i < shnum; i++) {
        sec_base[i] = 0;
        if (!(sh[i].sh_flags & SHF_ALLOC))
            continue;
        uint64_t align = sh[i].sh_addralign ? sh[i].sh_addralign : 16;
        off = (off + align - 1) & ~(align - 1);
        if (off + sh[i].sh_size > total) {
            serial_write("module: section layout overflow in ");
            serial_write(path);
            serial_write("\n");
            kfree(sec_base);
            kfree(mem);
            return -1;
        }
        sec_base[i] = (uint64_t)(uintptr_t)(mem + off);
        if (sh[i].sh_type != SHT_NOBITS)
            memcpy(mem + off, img + sh[i].sh_offset, (size_t)sh[i].sh_size);
        off += sh[i].sh_size;
    }

    int mod_idx = n_mods;
    struct wcm_module *m = &mods[mod_idx];
    memset(m, 0, sizeof *m);
    m->used = 1;
    m->image = mem;
    m->size = total;

    /* Table des symboles du module. */
    const struct elf64_sym *symtab = NULL;
    const char *strtab = NULL;
    uint64_t strtab_size = 0;
    uint32_t nsym = 0;
    for (uint32_t i = 0; i < shnum; i++) {
        if (sh[i].sh_type == SHT_SYMTAB) {
            symtab = (const struct elf64_sym *)(img + sh[i].sh_offset);
            nsym = (uint32_t)(sh[i].sh_size / sizeof(struct elf64_sym));
            if (sh[i].sh_link < shnum &&
                sh[sh[i].sh_link].sh_type != SHT_NOBITS) {
                strtab = (const char *)(img + sh[sh[i].sh_link].sh_offset);
                strtab_size = sh[sh[i].sh_link].sh_size;
            }
            break;
        }
    }
    if (symtab == NULL || strtab == NULL) {
        serial_write("module: missing symbol table in ");
        serial_write(path);
        serial_write("\n");
        goto fail;
    }

    /* Symboles globaux definis par le module (pour module_find_symbol). */
    for (uint32_t i = 1; i < nsym && m->nsyms < WCM_SYMS; i++) {
        if (!str_in_bounds(strtab, strtab_size, symtab[i].st_name))
            continue;
        const char *name = strtab + symtab[i].st_name;
        if (name[0] == '\0' || symtab[i].st_shndx == SHN_UNDEF ||
            symtab[i].st_shndx >= shnum)
            continue;
        if ((symtab[i].st_info >> 4) == STB_LOCAL)
            continue;
        uint32_t sec = symtab[i].st_shndx;
        if (!(sh[sec].sh_flags & SHF_ALLOC))
            continue;
        if (symtab[i].st_value > sh[sec].sh_size)
            continue;
        uint64_t addr = sec_base[sec] + symtab[i].st_value;
        size_t nl = strlen(name);
        if (nl >= sizeof m->syms[0].name)
            nl = sizeof m->syms[0].name - 1;
        memcpy(m->syms[m->nsyms].name, name, nl);
        m->syms[m->nsyms].name[nl] = '\0';
        m->syms[m->nsyms].addr = addr;
        m->nsyms++;
    }

    /* Appliquer les relocations de chaque section .rela.*. */
    for (uint32_t i = 0; i < shnum; i++) {
        if (sh[i].sh_type != SHT_RELA)
            continue;
        uint32_t target = sh[i].sh_info;
        if (target >= shnum || !(sh[target].sh_flags & SHF_ALLOC))
            continue;
        const struct elf64_rela *rel = (const struct elf64_rela *)(img + sh[i].sh_offset);
        uint32_t nrel = (uint32_t)(sh[i].sh_size / sizeof(struct elf64_rela));
        for (uint32_t r = 0; r < nrel; r++) {
            uint32_t si = R_SYM(rel[r].r_info);
            uint32_t type = R_TYPE(rel[r].r_info);
            if (si >= nsym) {
                serial_write("module: bad relocation symbol index in ");
                serial_write(path);
                serial_write("\n");
                goto fail;
            }
            /* The relocation must fit inside the section it patches. */
            uint64_t width = (type == R_X86_64_64 || type == R_X86_64_PC64) ? 8 : 4;
            if (rel[r].r_offset > sh[target].sh_size ||
                width > sh[target].sh_size - rel[r].r_offset) {
                serial_write("module: relocation outside its section in ");
                serial_write(path);
                serial_write("\n");
                goto fail;
            }
            uint64_t S = 0;
            if (symtab[si].st_shndx != SHN_UNDEF && symtab[si].st_shndx < shnum) {
                uint32_t ssec = symtab[si].st_shndx;
                if (!(sh[ssec].sh_flags & SHF_ALLOC) ||
                    symtab[si].st_value > sh[ssec].sh_size) {
                    serial_write("module: symbol outside its section in ");
                    serial_write(path);
                    serial_write("\n");
                    goto fail;
                }
                S = sec_base[ssec] + symtab[si].st_value;
            } else {
                if (!str_in_bounds(strtab, strtab_size, symtab[si].st_name)) {
                    serial_write("module: bad symbol name in ");
                    serial_write(path);
                    serial_write("\n");
                    goto fail;
                }
                const char *name = strtab + symtab[si].st_name;
                S = ksym_lookup(name);
                if (S == 0) {
                    serial_write("module: unresolved symbol ");
                    serial_write(name);
                    serial_write("\n");
                    goto fail;
                }
            }
            uint64_t P = sec_base[target] + rel[r].r_offset;
            uint64_t A = (uint64_t)rel[r].r_addend;
            uint8_t *loc = (uint8_t *)(uintptr_t)P;
            switch (type) {
            case R_X86_64_64:
                *(uint64_t *)loc = S + A;
                break;
            case R_X86_64_PC64:
                *(uint64_t *)loc = S + A - P;
                break;
            case R_X86_64_PC32:
            case R_X86_64_PLT32:
            case R_X86_64_PC32_BND:
                *(int32_t *)loc = (int32_t)((int64_t)(S + A) - (int64_t)P);
                break;
            case R_X86_64_32:
                *(uint32_t *)loc = (uint32_t)(S + A);
                break;
            case R_X86_64_32S:
                *(int32_t *)loc = (int32_t)(S + A);
                break;
            default:
                serial_write("module: unsupported relocation ");
                serial_write_dec(type);
                serial_write("\n");
                goto fail;
            }
        }
    }
    /* Metadonnees .wcm_meta : repere par son nom dans shstrtab. */
    const struct wcm_meta *meta = NULL;
    uint64_t meta_size = 0;
    const char *shstr = NULL;
    uint64_t shstr_size = 0;
    if (eh->e_shstrndx < shnum && sh[eh->e_shstrndx].sh_type != SHT_NOBITS) {
        shstr = (const char *)(img + sh[eh->e_shstrndx].sh_offset);
        shstr_size = sh[eh->e_shstrndx].sh_size;
    }
    for (uint32_t i = 0; i < shnum && shstr != NULL; i++) {
        if (!str_in_bounds(shstr, shstr_size, sh[i].sh_name))
            continue;
        const char *sn = shstr + sh[i].sh_name;
        if (strcmp(sn, ".wcm_meta") == 0 && (sh[i].sh_flags & SHF_ALLOC)) {
            meta = (const struct wcm_meta *)(uintptr_t)sec_base[i];
            meta_size = sh[i].sh_size;
            break;
        }
    }
    if (meta != NULL && meta_size >= sizeof(struct wcm_meta) &&
        meta->magic == WCM_MAGIC) {
        uint64_t lo = (uint64_t)(uintptr_t)mem;
        uint64_t hi = lo + total;
        const char *mname = (const char *)(uintptr_t)meta->name;
        const char *mlic = (const char *)(uintptr_t)meta->license;
        if (!str_in_bounds((const char *)mem, total,
                           (uint64_t)(uintptr_t)meta->name - lo) ||
            !str_in_bounds((const char *)mem, total,
                           (uint64_t)(uintptr_t)meta->license - lo)) {
            (void)mname; (void)mlic;
            serial_write("module: bad metadata strings in ");
            serial_write(path);
            serial_write("\n");
            goto fail;
        }
        /* init/exit must point inside the module image, never to an arbitrary
         * kernel symbol a malformed .wcm could name. */
        if ((meta->init != NULL &&
             ((uint64_t)(uintptr_t)meta->init < lo ||
              (uint64_t)(uintptr_t)meta->init >= hi)) ||
            (meta->exit != NULL &&
             ((uint64_t)(uintptr_t)meta->exit < lo ||
              (uint64_t)(uintptr_t)meta->exit >= hi))) {
            serial_write("module: bad init/exit pointer in ");
            serial_write(path);
            serial_write("\n");
            goto fail;
        }
        size_t nl = strlen(meta->name);
        if (nl >= sizeof m->name) nl = sizeof m->name - 1;
        memcpy(m->name, meta->name, nl);
        m->name[nl] = '\0';
        nl = strlen(meta->license);
        if (nl >= sizeof m->license) nl = sizeof m->license - 1;
        memcpy(m->license, meta->license, nl);
        m->license[nl] = '\0';
    } else {
        serial_write("module: missing .wcm_meta in ");
        serial_write(path);
        serial_write("\n");
        goto fail;
    }

    int existing = module_index(m->name);
    if (existing >= 0) {
        struct wcm_module *ex = &mods[existing];
        ex->refs++;
        serial_write("module: already loaded ");
        serial_write(m->name);
        serial_write(" path=");
        serial_write(path);
        serial_write(" refs=");
        serial_write_dec((uint64_t)ex->refs);
        serial_write("\n");
        kfree(sec_base);
        kfree(mem);
        memset(m, 0, sizeof *m);
        return 0;
    }

    m->refs = 1;
    m->exit = meta->exit;
    serial_write("module: loaded ");
    serial_write(path);
    serial_write(" name=");
    serial_write(m->name);
    serial_write(" license=");
    serial_write(m->license);
    serial_write(" size=");
    serial_write_dec(m->size);
    serial_write(" symbols=");
    serial_write_dec((uint64_t)m->nsyms);
    serial_write("\n");

    if (meta->init != NULL) {
        int rc = meta->init();
        m->initialized = (rc == 0);
        serial_write("module: ");
        serial_write(m->name);
        serial_write(" init=");
        serial_write(rc == 0 ? "ok" : "fail");
        serial_write("\n");
    }
    kfree(sec_base);
    n_mods = mod_idx + 1;
    return 0;

fail:
    kfree(sec_base);
    kfree(mem);
    memset(m, 0, sizeof *m);
    return -1;
}

int module_unload(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return -1;
    int idx = -1;
    for (int i = 0; i < n_mods; i++) {
        if (mods[i].used && strcmp(mods[i].name, name) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return -1;
    struct wcm_module *m = &mods[idx];
    if (m->refs > 1) {
        m->refs--;
        serial_write("module: released ");
        serial_write(m->name);
        serial_write(" refs=");
        serial_write_dec((uint64_t)m->refs);
        serial_write("\n");
        return 0;
    }
    if (m->initialized && m->exit != NULL)
        m->exit();
    serial_write("module: unloaded ");
    serial_write(m->name);
    serial_write(" size=");
    serial_write_dec(m->size);
    serial_write("\n");
    kfree(m->image);
    for (int i = idx; i + 1 < n_mods; i++)
        mods[i] = mods[i + 1];
    n_mods--;
    memset(&mods[n_mods], 0, sizeof mods[n_mods]);
    return 0;
}

/* Kernel self-test for the module loader (shell command `modtest`).
 *
 * 1. Load /modules/wctest.wcm and unload it 30 times. Every cycle also asks
 *    for the same module a second time: the duplicate name must be refused
 *    with module_count, the exported symbol and the free-frame count
 *    unchanged, and init must not run again. The first cycle warms the heap
 *    (kmalloc may keep its page), then every later cycle must return the exact
 *    same free-frame count after unload.
 * 2. Offer five malformed ELF files to module_load: bad header, bad section
 *    table, relocation outside its section, bad relocation symbol index and
 *    bad metadata pointer. Every one must return -1, leave module_count
 *    unchanged, keep the free-frame count unchanged, and leave the kernel
 *    running.
 */
/* Snapshot of the memory arenas used to prove that repeated module
 * load/unload cycles leave both the heap and the PMM zones exactly as they
 * were, with the same fragmentation shape. */
struct mod_arena {
    struct heap_stats hs;
    uint64_t zones[MM_ZONE_COUNT];
    uint64_t buddy[BUDDY_MAX_ORDER + 1];
};

static int arena_same(const struct mod_arena *a, const struct mod_arena *b)
{
    if (a->hs.live_bytes != b->hs.live_bytes ||
        a->hs.mapped != b->hs.mapped ||
        a->hs.blocks != b->hs.blocks ||
        a->hs.free_blocks != b->hs.free_blocks ||
        a->hs.free_bytes != b->hs.free_bytes ||
        a->hs.largest_free != b->hs.largest_free)
        return 0;
    for (int i = 0; i < MM_ZONE_COUNT; i++)
        if (a->zones[i] != b->zones[i])
            return 0;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        if (a->buddy[o] != b->buddy[o])
            return 0;
    return 1;
}

static void arena_snap(struct mod_arena *out)
{
    memset(out, 0, sizeof *out);
    heap_get_stats(&out->hs);
    struct mm_zone_stats z[MM_ZONE_COUNT];
    zones_stats(z);
    for (int i = 0; i < MM_ZONE_COUNT; i++)
        out->zones[i] = z[i].free_frames;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        out->buddy[o] = buddy_free_blocks(o);
}

static void mod_mismatch(const char *what, int c, const struct mod_arena *a,
                         const struct mod_arena *b)
{
    serial_write("modtest: FAIL ");
    serial_write(what);
    serial_write(" cycle ");
    serial_write_dec((uint64_t)c);
    serial_write(" free_frames=");
    serial_write_dec(pmm_free_frames());
    serial_write(" heap_live ");
    serial_write_dec(b->hs.live_bytes);
    serial_write(" want ");
    serial_write_dec(a->hs.live_bytes);
    serial_write(" heap_blocks ");
    serial_write_dec(b->hs.blocks);
    serial_write(" want ");
    serial_write_dec(a->hs.blocks);
    serial_write(" free_blocks ");
    serial_write_dec(b->hs.free_blocks);
    serial_write(" want ");
    serial_write_dec(a->hs.free_blocks);
    serial_write(" free_bytes ");
    serial_write_dec(b->hs.free_bytes);
    serial_write(" want ");
    serial_write_dec(a->hs.free_bytes);
    serial_write(" largest_free ");
    serial_write_dec(b->hs.largest_free);
    serial_write(" want ");
    serial_write_dec(a->hs.largest_free);
    serial_write("\n");
}

int module_selftest(void)
{
    const char *good = "/modules/wctest.wcm";
    const int cycles = 30;
    int base = module_count();
    struct mod_arena start, warm, after_load;
    memset(&warm, 0, sizeof warm);
    memset(&after_load, 0, sizeof after_load);
    arena_snap(&start);
    uint64_t free_start = pmm_free_frames();
    uint64_t warm_free = 0;
    int dup_refs = 0;
    int fail = 0;

    for (int c = 0; c < cycles && !fail; c++) {
        if (module_load(good) != 0) {
            serial_write("modtest: FAIL load cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
            break;
        }
        if (module_count() != base + 1 ||
            module_refs("wctest") != 1 ||
            module_find_symbol("wctest", "wctest_ping") == NULL) {
            serial_write("modtest: FAIL symbols cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
        }
        if (!fail) {
            arena_snap(&after_load);
            uint64_t dup_free = pmm_free_frames();
            int drc = module_load(good);
            if (drc != 0 || module_count() != base + 1 ||
                module_refs("wctest") != 2 ||
                module_find_symbol("wctest", "wctest_ping") == NULL ||
                pmm_free_frames() != dup_free) {
                serial_write("modtest: FAIL duplicate cycle ");
                serial_write_dec((uint64_t)c);
                serial_write(" rc=");
                serial_write_signed((int64_t)drc);
                serial_write(" refs=");
                serial_write_dec((uint64_t)module_refs("wctest"));
                serial_write(" free=");
                serial_write_dec(pmm_free_frames());
                serial_write(" want=");
                serial_write_dec(dup_free);
                serial_write("\n");
                fail = 1;
            } else {
                /* The duplicate load validated and freed its temporary
                 * image: the arena must hold only the first instance. */
                struct mod_arena dup_now;
                arena_snap(&dup_now);
                if (!arena_same(&after_load, &dup_now)) {
                    mod_mismatch("duplicate", c, &after_load, &dup_now);
                    fail = 1;
                } else {
                    dup_refs++;
                }
            }
        }
        if (!fail && module_unload("wctest") != 0) {
            serial_write("modtest: FAIL unload cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
        }
        if (!fail && (module_count() != base + 1 ||
                      module_refs("wctest") != 1 ||
                      module_find_symbol("wctest", "wctest_ping") == NULL)) {
            serial_write("modtest: FAIL refcount cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
        }
        if (!fail && module_unload("wctest") != 0) {
            serial_write("modtest: FAIL unload2 cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
        }
        if (!fail && (module_count() != base ||
                      module_refs("wctest") != 0 ||
                      module_find_symbol("wctest", "wctest_ping") != NULL)) {
            serial_write("modtest: FAIL after unload cycle ");
            serial_write_dec((uint64_t)c);
            serial_write("\n");
            fail = 1;
        }
        if (!fail) {
            struct mod_arena now;
            arena_snap(&now);
            uint64_t fr = pmm_free_frames();
            if (c == 0) {
                warm = now;
                warm_free = fr;
            } else if (fr != warm_free || !arena_same(&warm, &now)) {
                mod_mismatch("leak", c, &warm, &now);
                fail = 1;
            }
        }
    }

    const char *bad[] = {
        "/modules/bad_header.wcm",
        "/modules/bad_sections.wcm",
        "/modules/bad_reloc.wcm",
        "/modules/bad_sym.wcm",
        "/modules/bad_meta.wcm",
    };
    int bad_n = (int)(sizeof bad / sizeof bad[0]);
    int bad_rejected = 0;
    struct mod_arena before_bad;
    arena_snap(&before_bad);
    uint64_t free_before_bad = pmm_free_frames();
    for (int i = 0; i < bad_n && !fail; i++) {
        serial_write("modtest: try malformed ");
        serial_write(bad[i]);
        serial_write("\n");
        int rc = module_load(bad[i]);
        if (rc == 0) {
            serial_write("modtest: FAIL malformed accepted ");
            serial_write(bad[i]);
            serial_write("\n");
            fail = 1;
            break;
        }
        if (module_count() != base) {
            serial_write("modtest: FAIL malformed changed count\n");
            fail = 1;
            break;
        }
        struct mod_arena after_bad;
        arena_snap(&after_bad);
        uint64_t fr = pmm_free_frames();
        if (fr != free_before_bad || !arena_same(&before_bad, &after_bad)) {
            mod_mismatch("malformed leak", i, &before_bad, &after_bad);
            fail = 1;
            break;
        }
        bad_rejected++;
    }
    if (!fail && !arena_same(&start, &warm)) {
        mod_mismatch("heap changed before/after cycles", cycles, &start, &warm);
        fail = 1;
    }
    if (!fail) {
        /* Fragmentation du tas : part des octets mappes qui ne portent pas
         * de charge utile (creux des slabs et arrondi aux pages). Les pages
         * des slabs vides et des blocs liberes sont rendues au buddy et ne
         * sont plus mappees par le tas. */
        uint64_t frag = 0;
        if (warm.hs.mapped > 0) {
            uint64_t waste = warm.hs.mapped > warm.hs.live_bytes
                ? warm.hs.mapped - warm.hs.live_bytes : 0;
            frag = waste * 100ULL / warm.hs.mapped;
        }
        /* Fragmentation physique du buddy : pages libres totales et somme
         * des plus grands blocs libres de chaque zone (DMA + NORMAL). */
        uint64_t bfree_before = 0, bfree = 0, blarge = 0;
        for (int o = 0; o <= BUDDY_MAX_ORDER; o++) {
            bfree_before += start.buddy[o] << o;
            uint64_t n = warm.buddy[o];
            bfree += n << o;
            if (n != 0)
                blarge = 1ULL << o;
        }
        uint64_t zlarge = buddy_largest_free_pages(0) +
                          buddy_largest_free_pages(1);
        if (zlarge <= bfree)
            blarge = zlarge;
        uint64_t bfrag = (bfree > 0 && blarge <= bfree)
            ? (bfree - blarge) * 100ULL / bfree : 0;
        serial_write("modtest: frag blocks=");
        serial_write_dec(warm.hs.blocks);
        serial_write(" free_blocks=");
        serial_write_dec(warm.hs.free_blocks);
        serial_write(" free_bytes=");
        serial_write_dec(warm.hs.free_bytes);
        serial_write(" largest_free=");
        serial_write_dec(warm.hs.largest_free);
        serial_write(" frag_pct=");
        serial_write_dec(frag);
        serial_write(" dma_free=");
        serial_write_dec(warm.zones[0]);
        serial_write(" normal_free=");
        serial_write_dec(warm.zones[1]);
        serial_write(" buddy_o0=");
        serial_write_dec(warm.buddy[0]);
        for (int o = 1; o <= BUDDY_MAX_ORDER; o++) {
            serial_write(" o");
            serial_write_dec((uint64_t)o);
            serial_write("=");
            serial_write_dec(warm.buddy[o]);
        }
        serial_write(" buddy_free=");
        serial_write_dec(bfree);
        serial_write(" buddy_largest=");
        serial_write_dec(blarge);
        serial_write(" buddy_frag_pct=");
        serial_write_dec(bfrag);
        serial_write("\n");
        serial_write("modtest: PASS cycles=");
        serial_write_dec((uint64_t)cycles);
        serial_write(" dup_refs=");
        serial_write_dec((uint64_t)dup_refs);
        serial_write(" bad_rejected=");
        serial_write_dec((uint64_t)bad_rejected);
        serial_write(" free_frames_before=");
        serial_write_dec(free_start);
        serial_write(" free_frames=");
        serial_write_dec(warm_free);
        serial_write(" heap_before=");
        serial_write_dec(start.hs.live_bytes);
        serial_write(" heap_live=");
        serial_write_dec(warm.hs.live_bytes);
        serial_write(" blocks_before=");
        serial_write_dec(start.hs.blocks);
        serial_write(" heap_blocks=");
        serial_write_dec(warm.hs.blocks);
        serial_write(" free_blocks_before=");
        serial_write_dec(start.hs.free_blocks);
        serial_write(" free_blocks=");
        serial_write_dec(warm.hs.free_blocks);
        serial_write(" free_bytes_before=");
        serial_write_dec(start.hs.free_bytes);
        serial_write(" free_bytes=");
        serial_write_dec(warm.hs.free_bytes);
        serial_write(" largest_before=");
        serial_write_dec(start.hs.largest_free);
        serial_write(" largest=");
        serial_write_dec(warm.hs.largest_free);
        serial_write(" dma_before=");
        serial_write_dec(start.zones[0]);
        serial_write(" dma=");
        serial_write_dec(warm.zones[0]);
        serial_write(" normal_before=");
        serial_write_dec(start.zones[1]);
        serial_write(" normal=");
        serial_write_dec(warm.zones[1]);
        serial_write(" modules=");
        serial_write_dec((uint64_t)module_count());
        serial_write(" buddy_before=");
        serial_write_dec(bfree_before);
        serial_write(" buddy_free=");
        serial_write_dec(bfree);
        serial_write(" buddy_largest=");
        serial_write_dec(blarge);
        serial_write(" buddy_frag=");
        serial_write_dec(bfrag);
        serial_write("\n");
    }
    return fail ? -1 : 0;
}

void modules_init(void)
{
    n_mods = 0;
    memset(mods, 0, sizeof mods);
    module_load("/modules/mouse.wcm");
    if (module_count() == 0)
        serial_write("module: no .wcm modules loaded\n");
}

void modules_list(void)
{
    for (int i = 0; i < n_mods; i++) {
        const struct wcm_module *m = &mods[i];
        serial_write("modules: ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(m->name);
        serial_write(" license=");
        serial_write(m->license);
        serial_write(" size=");
        serial_write_dec(m->size);
        serial_write(" symbols=");
        serial_write_dec((uint64_t)m->nsyms);
        serial_write(" refs=");
        serial_write_dec((uint64_t)m->refs);
        serial_write(m->initialized ? " state=live" : " state=loaded");
        serial_write("\n");
    }
}

void module_driver_bind(void)
{
    /* Le pilote souris du module est relie par drivers/mouse_stub.c au
     * premier appel de mouse_init(). */
}
