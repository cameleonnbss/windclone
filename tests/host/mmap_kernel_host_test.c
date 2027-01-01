/* WindClone — hôte: noyau mmap (src/kernel/mm/mmap.c) avec stubs PMM,
 * pagination et VFS. Vérifie mmap anonyme et fichier (lecture seule, copie
 * privée), adresses alignées et distinctes, munmap qui libère les frames et
 * fait refuser la relecture, mprotect partiel et refus d'écriture en lecture
 * seule, et fork qui garde les droits des zones.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "mmap.h"
#include "paging.h"
#include "pmm.h"
#include "vfs.h"
#include "proc.h"
#include "wcabi.h"

/* --- PMM factice: 256 frames de 4 KiB, comptées --- */
#define FAKE_FRAMES 256
#define FAKE_BASE   0x100000ULL
static unsigned char fake_mem[FAKE_FRAMES][4096];
static int fake_used[FAKE_FRAMES];
static int fake_freed;

uint64_t pmm_alloc_frame(void)
{
    for (int i = 0; i < FAKE_FRAMES; i++) {
        if (!fake_used[i]) {
            fake_used[i] = 1;
            memset(fake_mem[i], 0, 4096);
            return FAKE_BASE + (uint64_t)i * 4096ULL;
        }
    }
    return 0;
}

void pmm_free_frame(uint64_t phys)
{
    if (phys < FAKE_BASE)
        return;
    uint64_t i = (phys - FAKE_BASE) / 4096ULL;
    if (i >= FAKE_FRAMES || !fake_used[i])
        return;
    fake_used[i] = 0;
    fake_freed++;
}

void *pmm_phys_to_virt(uint64_t phys)
{
    uint64_t i = (phys - FAKE_BASE) / 4096ULL;
    return fake_mem[i];
}

/* --- pagination factice: 1024 pages VA -> phys + flags --- */
#define FAKE_PT 1024
struct fake_pte { int present; uint64_t va; uint64_t phys; uint64_t flags; };
static struct fake_pte fake_pt[FAKE_PT];

int paging_map_page(uint64_t virt, uint64_t phys, uint64_t flags)
{
    virt &= ~0xFFFULL;
    for (int i = 0; i < FAKE_PT; i++) {
        if (fake_pt[i].present && fake_pt[i].va == virt) {
            fake_pt[i].phys = phys;
            fake_pt[i].flags = flags | PTE_PRESENT;
            return 0;
        }
    }
    for (int i = 0; i < FAKE_PT; i++) {
        if (!fake_pt[i].present) {
            fake_pt[i].present = 1;
            fake_pt[i].va = virt;
            fake_pt[i].phys = phys;
            fake_pt[i].flags = flags | PTE_PRESENT;
            return 0;
        }
    }
    return -1;
}

void paging_unmap_page(uint64_t virt)
{
    virt &= ~0xFFFULL;
    for (int i = 0; i < FAKE_PT; i++)
        if (fake_pt[i].present && fake_pt[i].va == virt)
            fake_pt[i].present = 0;
}

uint64_t paging_translate(uint64_t virt)
{
    virt &= ~0xFFFULL;
    for (int i = 0; i < FAKE_PT; i++)
        if (fake_pt[i].present && fake_pt[i].va == virt)
            return fake_pt[i].phys;
    return 0;
}

uint64_t paging_flags(uint64_t virt)
{
    virt &= ~0xFFFULL;
    for (int i = 0; i < FAKE_PT; i++)
        if (fake_pt[i].present && fake_pt[i].va == virt)
            return fake_pt[i].flags;
    return 0;
}

static uint64_t fake_p4;
uint64_t *paging_get_working(void) { return &fake_p4; }
void paging_set_working(uint64_t *virt_p4) { (void)virt_p4; }
void paging_set_table_sink(uint64_t *sink, unsigned *count, unsigned cap)
{ (void)sink; (void)count; (void)cap; }

/* --- VFS factice: un fichier (fd 7) en mémoire --- */
static unsigned char fake_file[16384];
static int fake_file_len;
static int64_t fake_pos = -1;

int vfs_ref(int fd) { return fd == 7 ? 0 : -WC_EBADF; }
int64_t vfs_close(int fd) { (void)fd; return 0; }
int vfs_file_key(int fd, uint64_t *key)
{
    if (fd != 7) return -WC_EBADF;
    *key = 0x12345678ULL;
    return 0;
}
int64_t vfs_seek(int fd, int64_t off, int whence)
{
    if (fd != 7) return -WC_EBADF;
    int64_t p = whence == WC_SEEK_CUR ? fake_pos : 0;
    if (whence == WC_SEEK_SET) p = 0;
    p += off;
    if (p < 0) return -WC_EINVAL;
    fake_pos = p;
    return p;
}
int64_t vfs_read(int fd, void *buf, uint64_t len)
{
    if (fd != 7) return -WC_EBADF;
    if (fake_pos < 0) fake_pos = 0;
    uint64_t avail = fake_pos < fake_file_len ?
        (uint64_t)(fake_file_len - fake_pos) : 0;
    if (len > avail) len = avail;
    if (len > 0) memcpy(buf, fake_file + fake_pos, len);
    fake_pos += (int64_t)len;
    return (int64_t)len;
}
int64_t vfs_write(int fd, const void *buf, uint64_t len)
{
    if (fd != 7) return -WC_EBADF;
    if (fake_pos < 0) fake_pos = 0;
    if ((uint64_t)fake_pos + len > sizeof fake_file) return -WC_ENOMEM;
    memcpy(fake_file + fake_pos, buf, len);
    fake_pos += (int64_t)len;
    if (fake_pos > fake_file_len) fake_file_len = (int)fake_pos;
    return (int64_t)len;
}

/* --- processus et sérial factices --- */
static struct proc *cur;
struct proc *proc_current_proc(void) { return cur; }
uint64_t proc_mem_used_bytes(const struct proc *p)
{ return (uint64_t)p->npages + p->ntables; }
int proc_mem_within_limit(const struct proc *p, uint64_t extra)
{ (void)extra; return p->mem_limit == 0 || 1; }
void serial_write(const char *s) { (void)s; }
void serial_write_dec(uint64_t v) { (void)v; }
void serial_write_hex(uint64_t v) { (void)v; }

static int checks, fails;
static void chk(int cond, const char *what)
{
    checks++;
    if (!cond) {
        fails++;
        printf("mmap_host_test: FAIL %s\n", what);
    }
}

static void reset_state(void)
{
    memset(fake_used, 0, sizeof fake_used);
    fake_freed = 0;
    memset(fake_pt, 0, sizeof fake_pt);
    memset(fake_file, 0, sizeof fake_file);
    fake_file_len = 0;
    fake_pos = -1;
}

int main(void)
{
    reset_state();
    static struct proc p, c;
    memset(&p, 0, sizeof p);
    cur = &p;

    /* 1. Adresses anonymes alignées, distinctes et non chevauchantes. */
    uint64_t a = (uint64_t)proc_mmap_region(&p, 0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    uint64_t b = (uint64_t)proc_mmap_region(&p, 0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    uint64_t d = (uint64_t)proc_mmap_region(&p, 0, 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    chk(a >= PROC_MMAP_BASE && b >= PROC_MMAP_BASE && d >= PROC_MMAP_BASE,
        "anon base in mmap window");
    chk((a & 0xFFF) == 0 && (b & 0xFFF) == 0 && (d & 0xFFF) == 0,
        "addresses page aligned");
    chk(a != b && b != d && a != d, "addresses distinct");
    chk(a + 4096 <= b && b + 8192 <= d, "ranges do not overlap");

    /* 2. Écriture -> relecture, page physique réelle. */
    chk(proc_page_fault_demand(a, 1) == 1, "anon write demand fault");
    uint64_t pa = paging_translate(a);
    chk(pa != 0, "anon page present after write fault");
    chk((paging_flags(a) & PTE_WRITE) != 0, "anon page writable");
    *(volatile unsigned char *)pmm_phys_to_virt(pa) = 0x5A;
    chk(*(unsigned char *)pmm_phys_to_virt(pa) == 0x5A, "value reread");

    /* 3. mprotect lecture seule: PTE_WRITE effacé, écriture refusée. */
    chk(proc_mprotect_region(&p, a, 4096, WC_PROT_READ) == 0,
        "mprotect read-only returns 0");
    chk((paging_flags(a) & PTE_WRITE) == 0, "mprotect clears PTE_WRITE");
    chk(proc_page_fault_cow(a) == 0,
        "write fault on read-only page is not handled (signal)");
    chk(*(unsigned char *)pmm_phys_to_virt(pa) == 0x5A,
        "read-only value unchanged after refused write");

    /* 4. mprotect partiel sur un VMA de 2 pages: seule la page visée change. */
    chk(proc_page_fault_demand(b, 1) == 1, "two-page VMA first page");
    chk(proc_page_fault_demand(b + 4096, 1) == 1, "two-page VMA second page");
    chk(proc_mprotect_region(&p, b, 4096, WC_PROT_READ) == 0,
        "partial mprotect returns 0");
    chk((paging_flags(b) & PTE_WRITE) == 0, "partial mprotect page 0 RO");
    chk((paging_flags(b + 4096) & PTE_WRITE) != 0, "partial mprotect page 1 RW");
    struct proc_vma *v0 = proc_find_vma(&p, b);
    struct proc_vma *v1 = proc_find_vma(&p, b + 4096);
    chk(v0 != NULL && v0 != v1 && v0->prot == WC_PROT_READ &&
        v1->prot == (WC_PROT_READ | WC_PROT_WRITE),
        "partial mprotect splits VMA protections");

    /* 5. munmap: frame rendue au PMM, VMA retirée, relecture refusée. */
    int freed0 = fake_freed;
    chk(proc_munmap_region(&p, b, 8192) == 0, "munmap 2 pages returns 0");
    chk(fake_freed - freed0 == 2, "munmap frees 2 physical frames");
    chk(paging_flags(b) == 0 && paging_flags(b + 4096) == 0,
        "munmap clears page-table entries");
    chk(proc_find_vma(&p, b) == NULL, "munmap removes VMA");
    chk(proc_page_fault_demand(b, 0) == 0 && paging_flags(b) == 0,
        "read after munmap is not handled (signal)");

    /* 6. Fichier en lecture seule: données lues, écriture refusée. */
    memcpy(fake_file, "readonly-copy-data", 18);
    fake_file_len = 18;
    uint64_t fr = (uint64_t)proc_mmap_region(&p, 0, 4096, WC_PROT_READ,
        WC_MAP_PRIVATE, 7, 0);
    chk(fr != (uint64_t)-WC_EBADF && fr >= PROC_MMAP_BASE,
        "file read-only mmap succeeds");
    chk(proc_page_fault_demand(fr, 0) == 1, "file read demand fault");
    unsigned char *fp = pmm_phys_to_virt(paging_translate(fr));
    chk(fp[0] == 'r' && fp[9] == 'c' && fp[17] == 'a',
        "file read-only content matches file");
    chk(proc_page_fault_demand(fr, 1) == 0,
        "file read-only write is refused (signal)");
    chk(fp[0] == 'r', "file read-only page unchanged");

    /* 7. Copie privée d'un fichier: écriture visible en mémoire seulement. */
    uint64_t pc = (uint64_t)proc_mmap_region(&p, 0, 4096,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_PRIVATE, 7, 0);
    chk((int64_t)pc >= 0, "file private mmap succeeds");
    chk(proc_page_fault_demand(pc, 1) == 1, "file private demand fault");
    unsigned char *pp = pmm_phys_to_virt(paging_translate(pc));
    chk(pp[0] == 'r', "file private initial bytes loaded");
    pp[0] = 'Z';
    chk(pp[0] == 'Z', "file private write visible in mapping");
    chk(proc_munmap_region(&p, pc, 4096) == 0, "file private munmap");
    chk(fake_file[0] == 'r', "private copy never changes the file");

    /* 8. Fichier MAP_SHARED: la modification revient au fichier. */
    uint64_t ps = (uint64_t)proc_mmap_region(&p, 0, 4096,
        WC_PROT_READ | WC_PROT_WRITE, WC_MAP_SHARED, 7, 0);
    chk((int64_t)ps >= 0, "file shared mmap succeeds");
    chk(proc_page_fault_demand(ps, 1) == 1, "file shared demand fault");
    unsigned char *sp = pmm_phys_to_virt(paging_translate(ps));
    sp[0] = 'S';
    chk(proc_munmap_region(&p, ps, 4096) == 0, "file shared munmap");
    chk(fake_file[0] == 'S', "shared mapping writes back on munmap");

    /* 9. fork: la copie des VMAs garde les droits lecture seule. */
    memset(&c, 0, sizeof c);
    uint64_t fk = (uint64_t)proc_mmap_region(&p, 0, 8192,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    chk((int64_t)fk >= 0, "fork test mmap succeeds");
    chk(proc_page_fault_demand(fk, 1) == 1, "fork test first page materialised");
    unsigned char *kp = pmm_phys_to_virt(paging_translate(fk));
    kp[0] = 0x5A;
    chk(proc_mprotect_region(&p, fk, 8192, WC_PROT_READ) == 0,
        "fork test mprotect RO");
    proc_mmap_fork_copy(&c, &p);
    chk(proc_find_vma(&c, fk) != NULL &&
        proc_find_vma(&c, fk)->prot == WC_PROT_READ,
        "fork copy keeps VMA protection");
    chk(proc_find_vma(&c, fk + 4096)->prot == WC_PROT_READ,
        "fork copy keeps whole VMA protection");
    cur = &c;
    chk(proc_page_fault_demand(fk + 4096, 1) == 0,
        "child write on inherited read-only VMA is refused");
    chk(proc_page_fault_demand(fk + 4096, 0) == 1,
        "child can read inherited read-only page");
    chk((paging_flags(fk + 4096) & PTE_WRITE) == 0,
        "child inherited page mapped read-only");
    cur = &p;
    chk(proc_page_fault_demand(fk + 4096, 1) == 0,
        "parent write on read-only VMA is refused");
    chk(proc_mprotect_region(&p, fk, 8192, WC_PROT_READ | WC_PROT_WRITE) == 0,
        "mprotect back to RW returns 0");
    chk((paging_flags(fk) & PTE_WRITE) != 0,
        "write works again after mprotect RW");
    chk(proc_find_vma(&p, fk)->prot == (WC_PROT_READ | WC_PROT_WRITE),
        "mprotect RW updates VMA protection");

    /* 10. Pages libérées: 8 pages mappées, touchées, détuées -> 8 frames. */
    uint64_t q = (uint64_t)proc_mmap_region(&p, 0, 8 * 4096,
        WC_PROT_READ | WC_PROT_WRITE,
        WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    chk((int64_t)q >= 0, "8-page probe mmap succeeds");
    for (int i = 0; i < 8; i++)
        chk(proc_page_fault_demand(q + (uint64_t)i * 4096, 1) == 1,
            "probe page touched");
    int before = fake_freed;
    chk(proc_munmap_region(&p, q, 8 * 4096) == 0, "8-page probe munmap");
    chk(fake_freed - before == 8, "munmap frees exactly 8 frames");

    printf("mmap_host_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
