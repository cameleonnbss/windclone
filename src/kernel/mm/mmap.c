/* WindClone — mmap VMAs, demand paging and shared frames (v0.1.494).
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>

#include "mmap.h"
#include "proc.h"
#include "paging.h"
#include "pmm.h"
#include "vfs.h"
#include "string.h"
#include "serial.h"
#include "wcabi.h"
#include "spinlock.h"


/* --- copy-on-write frame pool (v0.1.785) --------------------------------
 * A fork shares every private frame between parent and child instead of
 * copying it. Shared frames are counted here; writable pages are mapped
 * read-only with PTE_COW in both address spaces. A write fault breaks the
 * sharing: one copy when refs > 1, or just clearing the software bit when the
 * frame is already private. The table is open-addressed with tombstones. */
#define COW_TAB_SIZE 16384u
#define COW_TOMBSTONE 1ULL
static spinlock_t cow_lock = SPINLOCK_INIT;
struct cow_slot { uint64_t phys; uint32_t refs; };
static struct cow_slot cow_tab[COW_TAB_SIZE];

static unsigned cow_hash(uint64_t phys)
{
    uint64_t x = (phys >> 12) * 0x9E3779B97F4A7C15ULL;
    return (unsigned)((x ^ (x >> 32)) & (COW_TAB_SIZE - 1));
}

static struct cow_slot *cow_find(uint64_t phys)
{
    unsigned i = cow_hash(phys);
    for (unsigned n = 0; n < COW_TAB_SIZE; n++, i = (i + 1) & (COW_TAB_SIZE - 1)) {
        if (cow_tab[i].phys == 0)
            return NULL;
        if (cow_tab[i].phys == phys)
            return &cow_tab[i];
    }
    return NULL;
}

static struct cow_slot *cow_slot_new(uint64_t phys)
{
    unsigned i = cow_hash(phys), first_tomb = COW_TAB_SIZE;
    for (unsigned n = 0; n < COW_TAB_SIZE; n++, i = (i + 1) & (COW_TAB_SIZE - 1)) {
        if (cow_tab[i].phys == phys)
            return &cow_tab[i];
        if (cow_tab[i].phys == COW_TOMBSTONE && first_tomb == COW_TAB_SIZE)
            first_tomb = i;
        if (cow_tab[i].phys == 0) {
            unsigned at = first_tomb != COW_TAB_SIZE ? first_tomb : i;
            cow_tab[at].phys = phys;
            cow_tab[at].refs = 0;
            return &cow_tab[at];
        }
    }
    return NULL;
}

/* Add one owner to `phys`. First share records both existing owner and the
 * newcomer (refs = 2); later forks just increment. */
int proc_cow_addref(uint64_t phys)
{
    if (phys == 0)
        return 0;
    uint64_t irqf;
    spin_lock_irqsave(&cow_lock, &irqf);
    struct cow_slot *s = cow_find(phys);
    if (s != NULL) {
        if (s->refs == 0xFFFFFFFFu) {
            spin_unlock_irqrestore(&cow_lock, irqf);
            return 0;
        }
        s->refs++;
        spin_unlock_irqrestore(&cow_lock, irqf);
        return 1;
    }
    s = cow_slot_new(phys);
    if (s == NULL) {
        spin_unlock_irqrestore(&cow_lock, irqf);
        return 0;
    }
    s->refs = 2;
    spin_unlock_irqrestore(&cow_lock, irqf);
    return 1;
}

static void cow_drop_slot(uint64_t phys)
{
    struct cow_slot *s = cow_find(phys);
    if (s != NULL) {
        s->phys = COW_TOMBSTONE;
        s->refs = 0;
    }
}

/* Drop one owner; the last owner returns the frame to the PMM. */
void proc_cow_release(uint64_t phys)
{
    if (phys == 0)
        return;
    uint64_t irqf;
    spin_lock_irqsave(&cow_lock, &irqf);
    struct cow_slot *s = cow_find(phys);
    if (s == NULL) {
        spin_unlock_irqrestore(&cow_lock, irqf);
        pmm_free_frame(phys);
        return;
    }
    if (s->refs > 1) {
        s->refs--;
        spin_unlock_irqrestore(&cow_lock, irqf);
        return;
    }
    s->phys = COW_TOMBSTONE;
    s->refs = 0;
    spin_unlock_irqrestore(&cow_lock, irqf);
    pmm_free_frame(phys);
}

/* Break COW for one tracked page. The working table must be p->p4. */
static int cow_break_page(struct proc *p, unsigned idx)
{
    uint64_t va = p->pages[idx].va;
    uint64_t phys = p->pages[idx].phys;
    uint64_t flags = PTE_USER | PTE_WRITE |
                     (p->pages[idx].exec ? 0 : PTE_NX);
    uint64_t irqf;
    spin_lock_irqsave(&cow_lock, &irqf);
    struct cow_slot *s = cow_find(phys);
    if (s != NULL && s->refs > 1) {
        uint64_t np = pmm_alloc_frame();
        if (np == 0) {
            spin_unlock_irqrestore(&cow_lock, irqf);
            return 0;
        }
        memcpy(pmm_phys_to_virt(np), pmm_phys_to_virt(phys), 0x1000);
        s = cow_find(phys);
        if (s != NULL && s->refs > 1)
            s->refs--;
        paging_map_page(va, np, flags);
        p->pages[idx].phys = np;
        p->pages[idx].cow = 0;
        spin_unlock_irqrestore(&cow_lock, irqf);
        serial_write("proc: cow copy pid ");
        serial_write_dec((uint64_t)p->pid);
        serial_write(" va ");
        serial_write_hex(va);
        serial_write(" old ");
        serial_write_hex(phys);
        serial_write(" new ");
        serial_write_hex(np);
        serial_write("\n");
    } else {
        cow_drop_slot(phys);
        spin_unlock_irqrestore(&cow_lock, irqf);
        paging_map_page(va, phys, flags);
        p->pages[idx].cow = 0;
    }
    return 1;
}

int proc_cow_break_addr(uint64_t addr)
{
    struct proc *p = proc_current_proc();
    if (p == NULL)
        return 0;
    uint64_t va = addr & ~0xFFFULL;
    unsigned idx = p->npages;
    for (unsigned i = 0; i < p->npages; i++)
        if (p->pages[i].va == va) { idx = i; break; }
    if (idx >= p->npages || !p->pages[idx].cow)
        return 0;
    uint64_t *old = paging_get_working();
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    uint64_t f = paging_flags(va);
    int ok = 0;
    if ((f & PTE_PRESENT) && (f & PTE_USER) && (f & PTE_COW))
        ok = cow_break_page(p, idx);
    paging_set_working(old);
    return ok;
}

int proc_page_fault_cow(uint64_t addr)
{
    struct proc *p = proc_current_proc();
    if (p == NULL)
        return 0;
    uint64_t va = addr & ~0xFFFULL;
    for (unsigned i = 0; i < p->npages; i++) {
        if (p->pages[i].va != va || !p->pages[i].cow)
            continue;
        return proc_cow_break_addr(va);
    }
    return 0;
}

#define MMAP_SHARED_MAX 8192
struct mmap_shared_slot {
    int      used;
    int      refs;
    uint64_t tag;
    uint64_t index;
    uint64_t phys;
};
static struct mmap_shared_slot mpool[MMAP_SHARED_MAX];
static uint64_t anon_seq;

static struct mmap_shared_slot *pool_find(uint64_t tag, uint64_t index)
{
    for (int i = 0; i < MMAP_SHARED_MAX; i++)
        if (mpool[i].used && mpool[i].tag == tag && mpool[i].index == index)
            return &mpool[i];
    return NULL;
}

static struct mmap_shared_slot *pool_find_phys(uint64_t phys)
{
    for (int i = 0; i < MMAP_SHARED_MAX; i++)
        if (mpool[i].used && mpool[i].phys == phys)
            return &mpool[i];
    return NULL;
}

struct proc_vma *proc_find_vma(struct proc *p, uint64_t va)
{
    if (p == NULL)
        return NULL;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t end = v->start + v->pages * 0x1000ULL;
        if (va >= v->start && va < end)
            return v;
    }
    return NULL;
}

static int mprot_ok(uint64_t prot)
{
    return (prot & ~(uint64_t)(WC_PROT_READ | WC_PROT_WRITE | WC_PROT_EXEC)) == 0;
}

/* Address-space budget (0.1.797): a process with an explicit mem_limit is
 * charged leaf frames + page-table frames (proc_mem_used_bytes) plus every
 * virtual page reserved by a VMA, whether materialised or not.  This is the
 * same quantity ulimit -v names, so a 64 MiB mmap under a small limit fails at
 * mmap() with -WC_ENOMEM instead of faulting later. */
static int proc_page_in_vma(const struct proc *p, uint64_t va)
{
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        const struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        if (va >= v->start && va < v->start + v->pages * 0x1000ULL)
            return 1;
    }
    return 0;
}

static int proc_mem_virtual_fits(const struct proc *p, uint64_t add_pages)
{
    if (p == NULL || p->mem_limit == 0)
        return 1;
    uint64_t vma_pages = 0;
    for (int i = 0; i < PROC_VMA_MAX; i++)
        if (p->vma[i].used)
            vma_pages += p->vma[i].pages;
    uint64_t resident_vma = 0;
    for (unsigned i = 0; i < p->npages; i++)
        if (proc_page_in_vma(p, p->pages[i].va))
            resident_vma++;
    uint64_t non_vma = p->npages > resident_vma ? (uint64_t)p->npages - resident_vma : 0;
    uint64_t used = vma_pages + non_vma + p->ntables;
    /* Upper bound for fresh 2 MiB page-table branches the new range needs. */
    uint64_t add = add_pages + (add_pages + 511) / 512 + 3;
    if (used > UINT64_MAX - add)
        return 0;
    return (used + add) <= p->mem_limit / 0x1000ULL;
}

void unix_mmap_release_frame(uint64_t phys, int shared)
{
    if (phys == 0)
        return;
    if (!shared) {
        pmm_free_frame(phys);
        return;
    }
    struct mmap_shared_slot *s = pool_find_phys(phys);
    if (s == NULL) {
        pmm_free_frame(phys);
        return;
    }
    if (--s->refs <= 0) {
        pmm_free_frame(s->phys);
        memset(s, 0, sizeof *s);
    }
}

int unix_mmap_shared_addref(uint64_t phys)
{
    struct mmap_shared_slot *s = pool_find_phys(phys);
    if (s == NULL)
        return 0;
    s->refs++;
    return 1;
}

static int read_file_page(int vfd, uint64_t off, uint64_t phys)
{
    uint8_t *kp = (uint8_t *)(uintptr_t)pmm_phys_to_virt(phys);
    memset(kp, 0, 0x1000);
    if (vfd < 0)
        return 0;
    int64_t saved = vfs_seek(vfd, 0, WC_SEEK_CUR);
    if (vfs_seek(vfd, (int64_t)off, WC_SEEK_SET) < 0) {
        if (saved >= 0)
            (void)vfs_seek(vfd, saved, WC_SEEK_SET);
        return -1;
    }
    uint64_t got = 0;
    while (got < 0x1000) {
        int64_t n = vfs_read(vfd, kp + got, 0x1000 - got);
        if (n <= 0)
            break;
        got += (uint64_t)n;
    }
    if (saved >= 0)
        (void)vfs_seek(vfd, saved, WC_SEEK_SET);
    return 0;
}

static void write_file_page(int vfd, uint64_t off, uint64_t phys)
{
    if (vfd < 0)
        return;
    uint8_t *kp = (uint8_t *)(uintptr_t)pmm_phys_to_virt(phys);
    int64_t saved = vfs_seek(vfd, 0, WC_SEEK_CUR);
    if (vfs_seek(vfd, (int64_t)off, WC_SEEK_SET) >= 0)
        (void)vfs_write(vfd, kp, 0x1000);
    if (saved >= 0)
        (void)vfs_seek(vfd, saved, WC_SEEK_SET);
}

static uint64_t shared_page_get(struct proc_vma *v, uint64_t page_idx)
{
    uint64_t pool_idx = v->page_index + page_idx;
    struct mmap_shared_slot *s = pool_find(v->tag, pool_idx);
    if (s != NULL) {
        s->refs++;
        return s->phys;
    }
    int slot = -1;
    for (int i = 0; i < MMAP_SHARED_MAX; i++)
        if (!mpool[i].used) { slot = i; break; }
    if (slot < 0)
        return 0;
    uint64_t phys = pmm_alloc_frame();
    if (phys == 0)
        return 0;
    if (v->is_file && v->vfd >= 0)
        (void)read_file_page(v->vfd, pool_idx * 0x1000ULL, phys);
    else
        memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 0x1000);
    s = &mpool[slot];
    s->used = 1;
    s->refs = 1;
    s->tag = v->tag;
    s->index = pool_idx;
    s->phys = phys;
    return phys;
}

int proc_page_fault_demand(uint64_t addr, int write)
{
    struct proc *p = proc_current_proc();
    if (p == NULL)
        return 0;
    uint64_t va = addr & ~0xFFFULL;
    struct proc_vma *v = proc_find_vma(p, va);
    if (v == NULL)
        return 0;
    if (write && !(v->prot & WC_PROT_WRITE))
        return 0;
    if (!(v->prot & (WC_PROT_READ | WC_PROT_WRITE | WC_PROT_EXEC)))
        return 0;
    if (p->npages >= PROC_PAGES_MAX)
        return 0;
    if (paging_flags(va) & PTE_PRESENT)
        return 0;
    /* One leaf frame plus one page-table frame for a fresh 2 MiB branch. */
    if (!proc_mem_within_limit(p, 2))
        return 0;

    uint64_t idx = (va - v->start) / 0x1000ULL;
    uint64_t phys = 0;
    int shared = v->shared ? 1 : 0;
    if (shared) {
        phys = shared_page_get(v, idx);
        if (phys == 0)
            return 0;
    } else {
        phys = pmm_alloc_frame();
        if (phys == 0)
            return 0;
        if (v->is_file && v->vfd >= 0)
            (void)read_file_page(v->vfd, v->file_off + idx * 0x1000ULL, phys);
        else
            memset((void *)(uintptr_t)pmm_phys_to_virt(phys), 0, 0x1000);
    }

    uint64_t *old = paging_get_working();
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    paging_set_table_sink(p->tables, &p->ntables, PROC_TABLES_MAX);
    uint64_t pte = PTE_USER | ((v->prot & WC_PROT_WRITE) ? PTE_WRITE : 0) |
                   ((v->prot & WC_PROT_EXEC) ? 0 : PTE_NX);
    if (paging_map_page(va, phys, pte) != 0) {
        paging_set_table_sink(NULL, NULL, 0);
        paging_set_working(old);
        if (shared)
            unix_mmap_release_frame(phys, 1);
        else
            pmm_free_frame(phys);
        return 0;
    }
    paging_set_table_sink(NULL, NULL, 0);
    paging_set_working(old);

    p->pages[p->npages].va = va;
    p->pages[p->npages].phys = phys;
    p->pages[p->npages].writable = (v->prot & WC_PROT_WRITE) ? 1 : 0;
    p->pages[p->npages].shared = shared;
    p->pages[p->npages].cow = 0;
    p->pages[p->npages].exec = (v->prot & WC_PROT_EXEC) ? 1 : 0;
    p->npages++;
    return 1;
}

int64_t proc_mmap_region(struct proc *p, uint64_t addr, uint64_t len,
                         uint64_t prot, uint64_t flags, int vfd, uint64_t off)
{
    if (p == NULL)
        return WC_ENOSYS;
    if (len == 0 || !mprot_ok(prot))
        return WC_EINVAL;
    if ((off & 0xFFFULL) != 0)
        return WC_EINVAL;
    uint64_t pages = (len + 0xFFFULL) / 0x1000ULL;
    if (pages == 0 || pages > (PROC_MMAP_LIMIT - PROC_MMAP_BASE) / 0x1000ULL)
        return WC_ENOMEM;
    if (!proc_mem_virtual_fits(p, pages))
        return WC_ENOMEM;

    int anon = (flags & WC_MAP_ANONYMOUS) != 0;
    int shared = (flags & WC_MAP_SHARED) != 0;
    if (!anon && (flags & WC_MAP_PRIVATE) && shared)
        return WC_EINVAL;
    if (!anon) {
        if (vfd < 0)
            return WC_EBADF;
        if (vfs_ref(vfd) < 0)
            return WC_EBADF;
    }

    uint64_t base;
    if (flags & WC_MAP_FIXED) {
        base = addr;
        if ((base & 0xFFFULL) != 0 || base < PROC_MMAP_BASE ||
            (base - PROC_MMAP_BASE) > (PROC_MMAP_LIMIT - PROC_MMAP_BASE) ||
            pages * 0x1000ULL > PROC_MMAP_LIMIT - base) {
            if (!anon) (void)vfs_close(vfd);
            return WC_EINVAL;
        }
    } else {
        base = p->mmap_next ? p->mmap_next : PROC_MMAP_BASE;
        base = (base + 0xFFFULL) & ~0xFFFULL;
        if (base < PROC_MMAP_BASE || base > PROC_MMAP_LIMIT ||
            pages * 0x1000ULL > PROC_MMAP_LIMIT - base) {
            if (!anon) (void)vfs_close(vfd);
            return WC_ENOMEM;
        }
    }
    uint64_t end = base + pages * 0x1000ULL;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t vend = v->start + v->pages * 0x1000ULL;
        if (base < vend && v->start < end) {
            if (!anon) (void)vfs_close(vfd);
            return WC_EINVAL;
        }
    }
    int slot = -1;
    for (int i = 0; i < PROC_VMA_MAX; i++)
        if (!p->vma[i].used) { slot = i; break; }
    if (slot < 0) {
        if (!anon) (void)vfs_close(vfd);
        return WC_ENOMEM;
    }
    struct proc_vma *v = &p->vma[slot];
    memset(v, 0, sizeof *v);
    v->used = 1;
    v->prot = (uint8_t)prot;
    v->shared = (uint8_t)shared;
    v->is_file = anon ? 0 : 1;
    v->vfd = anon ? -1 : vfd;
    v->start = base;
    v->pages = pages;
    v->file_off = anon ? 0 : off;
    if (shared) {
        if (anon) {
            if (anon_seq == 0)
                anon_seq = 1;
            v->tag = 0x8000000000000000ULL | (anon_seq++);
            v->page_index = 0;
        } else {
            uint64_t key = 0;
            int kr = vfs_file_key(vfd, &key);
            if (kr < 0) {
                vfs_close(vfd);
                v->used = 0;
                return kr;
            }
            v->tag = key;
            v->page_index = off / 0x1000ULL;
        }
    }
    if (end > p->mmap_next)
        p->mmap_next = end;
    return (int64_t)base;
}

/* Remove one tracked leaf from p->pages (order preserved). */
static int proc_page_remove(struct proc *p, uint64_t va)
{
    for (unsigned i = 0; i < p->npages; i++) {
        if (p->pages[i].va != va)
            continue;
        uint64_t phys = p->pages[i].phys;
        int shared = p->pages[i].shared;
        int cow = p->pages[i].cow;
        for (unsigned j = i + 1; j < p->npages; j++)
            p->pages[j - 1] = p->pages[j];
        p->npages--;
        if (phys != 0) {
            if (cow)
                proc_cow_release(phys);
            else
                unix_mmap_release_frame(phys, shared);
        }
        return 1;
    }
    return 0;
}

int64_t proc_munmap_region(struct proc *p, uint64_t addr, uint64_t len)
{
    if (p == NULL)
        return WC_ENOSYS;
    if ((addr & 0xFFFULL) != 0 || len == 0)
        return WC_EINVAL;
    uint64_t rlen = (len + 0xFFFULL) & ~0xFFFULL;
    if (rlen < len || addr + rlen < addr)
        return WC_EINVAL;
    uint64_t start = addr, end = addr + rlen;
    uint64_t *old = paging_get_working();
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);

    for (int vi = 0; vi < PROC_VMA_MAX; vi++) {
        struct proc_vma *v = &p->vma[vi];
        if (!v->used)
            continue;
        uint64_t vstart = v->start;
        uint64_t vend = vstart + v->pages * 0x1000ULL;
        if (vend <= start || vstart >= end)
            continue;
        uint64_t lo = start > vstart ? start : vstart;
        uint64_t hi = end < vend ? end : vend;
        uint64_t file_off0 = v->file_off;
        int is_file = v->is_file;
        int shared = v->shared;
        int vfd = v->vfd;
        for (uint64_t va = lo; va < hi; va += 0x1000ULL) {
            /* Locate the leaf before unmapping so a shared file page can be
             * written back while its VMA still describes the offset. */
            for (unsigned i = 0; i < p->npages; i++) {
                if (p->pages[i].va != va)
                    continue;
                if (shared && is_file && p->pages[i].phys != 0) {
                    uint64_t rel = va - vstart;
                    if (rel < (uint64_t)(hi - lo) + (lo - vstart))
                        write_file_page(vfd, file_off0 + rel, p->pages[i].phys);
                }
                break;
            }
            paging_unmap_page(va);
            (void)proc_page_remove(p, va);
        }
        uint64_t lo_pages = (lo - vstart) / 0x1000ULL;
        uint64_t hi_pages = (hi - vstart) / 0x1000ULL;
        if (lo == vstart && hi == vend) {
            if (v->vfd >= 0)
                (void)vfs_close(v->vfd);
            memset(v, 0, sizeof *v);
        } else if (hi == vend) {
            v->pages = lo_pages;
        } else if (lo == vstart) {
            uint64_t delta = hi_pages;
            v->start = hi;
            v->pages -= delta;
            v->page_index += delta;
            if (v->is_file)
                v->file_off += delta * 0x1000ULL;
        } else {
            int free_slot = -1;
            for (int j = 0; j < PROC_VMA_MAX; j++)
                if (!p->vma[j].used) { free_slot = j; break; }
            uint64_t left_pages = lo_pages;
            if (free_slot >= 0) {
                struct proc_vma *r = &p->vma[free_slot];
                *r = *v;
                r->start = hi;
                r->pages = (vend - hi) / 0x1000ULL;
                r->page_index = v->page_index + hi_pages;
                if (r->is_file)
                    r->file_off = v->file_off + hi_pages * 0x1000ULL;
                if (r->vfd >= 0)
                    (void)vfs_ref(r->vfd);
                v->pages = left_pages;
            } else {
                /* No room to split: keep the left part only. */
                v->pages = left_pages;
            }
        }
    }
    paging_set_working(old);
    return 0;
}

/* Split one VMA at a page-aligned address strictly inside it. The right half
 * takes a fresh slot; both halves share the same file descriptor reference
 * count. Returns 0 when no slot is free. */
static int vma_split_at(struct proc *p, struct proc_vma *v, uint64_t at)
{
    uint64_t vend = v->start + v->pages * 0x1000ULL;
    if (at <= v->start || at >= vend)
        return 1;
    int free_slot = -1;
    for (int j = 0; j < PROC_VMA_MAX; j++)
        if (!p->vma[j].used) { free_slot = j; break; }
    if (free_slot < 0)
        return 0;
    uint64_t delta = (at - v->start) / 0x1000ULL;
    struct proc_vma *r = &p->vma[free_slot];
    *r = *v;
    r->start = at;
    r->pages = (vend - at) / 0x1000ULL;
    r->page_index = v->page_index + delta;
    if (r->is_file)
        r->file_off = v->file_off + delta * 0x1000ULL;
    if (r->vfd >= 0)
        (void)vfs_ref(r->vfd);
    v->pages = delta;
    return 1;
}

/* Put a VMA boundary at `at` when a mapping spans it, so a partial mprotect
 * changes only the requested pages and leaves the rest of the VMA alone. */
static int vma_split_boundary(struct proc *p, uint64_t at)
{
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t vend = v->start + v->pages * 0x1000ULL;
        if (at > v->start && at < vend)
            return vma_split_at(p, v, at);
    }
    return 1;
}

int64_t proc_mprotect_region(struct proc *p, uint64_t addr, uint64_t len,
                             uint64_t prot)
{
    if (p == NULL)
        return WC_ENOSYS;
    if ((addr & 0xFFFULL) != 0 || len == 0 || !mprot_ok(prot))
        return WC_EINVAL;
    uint64_t rlen = (len + 0xFFFULL) & ~0xFFFULL;
    if (rlen < len || addr + rlen < addr)
        return WC_EINVAL;
    uint64_t end = addr + rlen;

    for (uint64_t va = addr; va < end; va += 0x1000ULL) {
        int known = proc_find_vma(p, va) != NULL;
        if (!known) {
            for (unsigned i = 0; i < p->npages; i++)
                if (p->pages[i].va == va) { known = 1; break; }
        }
        if (!known)
            return WC_ENOMEM;
    }
    if (!vma_split_boundary(p, addr) || !vma_split_boundary(p, end))
        return WC_ENOMEM;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t vend = v->start + v->pages * 0x1000ULL;
        if (v->start >= addr && vend <= end)
            v->prot = (uint8_t)prot;
    }

    uint64_t *old = paging_get_working();
    paging_set_working((uint64_t *)(uintptr_t)p->p4_virt);
    int changed = 0;
    for (unsigned i = 0; i < p->npages; i++) {
        uint64_t va = p->pages[i].va;
        if (va < addr || va >= end)
            continue;
        uint64_t phys = paging_translate(va);
        if (phys == 0) {
            paging_set_working(old);
            return WC_ENOMEM;
        }
        if (p->pages[i].cow) {
            if (prot & WC_PROT_WRITE) {
                if (!cow_break_page(p, i)) {
                    paging_set_working(old);
                    return WC_ENOMEM;
                }
                p->pages[i].writable = 1;
                p->pages[i].exec = (prot & WC_PROT_EXEC) ? 1 : 0;
                changed++;
                continue;
            }
            /* Remains shared read-only: clear PTE_WRITE and PTE_COW, keep the
             * refcount so the frame is freed once the last owner exits. */
            uint64_t ro = PTE_USER | ((prot & WC_PROT_EXEC) ? 0 : PTE_NX);
            paging_map_page(va, phys, ro);
            p->pages[i].writable = 0;
            p->pages[i].exec = (prot & WC_PROT_EXEC) ? 1 : 0;
            changed++;
            continue;
        }
        uint64_t pte = PTE_USER | ((prot & WC_PROT_WRITE) ? PTE_WRITE : 0) |
                       ((prot & WC_PROT_EXEC) ? 0 : PTE_NX);
        paging_map_page(va, phys, pte);
        p->pages[i].writable = (prot & WC_PROT_WRITE) ? 1 : 0;
        p->pages[i].exec = (prot & WC_PROT_EXEC) ? 1 : 0;
        changed++;
    }
    (void)changed;
    paging_set_working(old);
    return 0;
}

int64_t proc_msync_region(struct proc *p, uint64_t addr, uint64_t len,
                          uint64_t flags)
{
    if (p == NULL)
        return WC_ENOSYS;
    if ((addr & 0xFFFULL) != 0 || len == 0)
        return WC_EINVAL;
    if (flags & ~(uint64_t)(WC_MS_ASYNC | WC_MS_INVALIDATE | WC_MS_SYNC))
        return WC_EINVAL;
    if ((flags & WC_MS_ASYNC) && (flags & WC_MS_SYNC))
        return WC_EINVAL;
    uint64_t rlen = (len + 0xFFFULL) & ~0xFFFULL;
    if (rlen < len || addr + rlen < addr)
        return WC_EINVAL;
    uint64_t end = addr + rlen;
    int mapped = 0;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        uint64_t vstart = v->start;
        uint64_t vend = v->start + v->pages * 0x1000ULL;
        if (vstart >= end || vend <= addr)
            continue;
        mapped = 1;
        if (!(v->shared && v->is_file) || v->vfd < 0)
            continue;
        uint64_t lo = addr > vstart ? addr : vstart;
        uint64_t hi = end < vend ? end : vend;
        for (unsigned pi = 0; pi < p->npages; pi++) {
            struct elf_page *pg = &p->pages[pi];
            if (!pg->shared || pg->phys == 0)
                continue;
            if (pg->va < lo || pg->va >= hi)
                continue;
            uint64_t rel = pg->va - v->start;
            write_file_page(v->vfd, v->file_off + rel, pg->phys);
        }
    }
    return mapped ? 0 : WC_ENOMEM;
}

void proc_mmap_cleanup(struct proc *p)
{
    if (p == NULL)
        return;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (!v->used)
            continue;
        if (v->shared && v->is_file) {
            for (unsigned pi = 0; pi < p->npages; pi++) {
                struct elf_page *pg = &p->pages[pi];
                if (!pg->shared || pg->phys == 0)
                    continue;
                if (pg->va < v->start ||
                    pg->va >= v->start + v->pages * 0x1000ULL)
                    continue;
                uint64_t rel = pg->va - v->start;
                write_file_page(v->vfd, v->file_off + rel, pg->phys);
            }
        }
        if (v->vfd >= 0)
            (void)vfs_close(v->vfd);
        memset(v, 0, sizeof *v);
    }
}

void proc_mmap_fork_cleanup(struct proc *p)
{
    if (p == NULL)
        return;
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *v = &p->vma[i];
        if (v->used && v->vfd >= 0)
            (void)vfs_close(v->vfd);
        memset(v, 0, sizeof *v);
    }
}

void proc_mmap_fork_copy(struct proc *dst, struct proc *src)
{
    if (dst == NULL || src == NULL)
        return;
    memset(dst->vma, 0, sizeof dst->vma);
    for (int i = 0; i < PROC_VMA_MAX; i++) {
        struct proc_vma *s = &src->vma[i];
        if (!s->used)
            continue;
        dst->vma[i] = *s;
        if (dst->vma[i].vfd >= 0)
            (void)vfs_ref(dst->vma[i].vfd);
    }
}
