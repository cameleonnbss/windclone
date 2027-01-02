/* WindClone — tmpfs implementation. See tmpfs.h for the contract and for what
 * is and is not real about a RAM file store.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "tmpfs.h"
#include "wcabi.h"
#include "string.h"
#include "rtc.h"
#include "mount.h"
#include "pipes.h"
#include "timer.h"
#include "kmalloc.h"

static uint32_t mtime_sub_now(void);
static uint32_t mtime_seq_next(void);

struct tfile {
    int      used;
    int      isdir;      /* a name other names use as a prefix; no bytes */
    int      isfifo;     /* named FIFO marker entry                     */
    int      issock;     /* AF_UNIX socket marker entry                 */
    int      fifo_id;    /* pipe object backing the FIFO, -1 if none   */
    uint32_t gen;        /* bumped on every create; 0 means this slot is free */
    char     name[TMPFS_NAME_MAX];
    char     owner[32];  /* user that owns this entry; "" = shared/system */
    uint64_t size;
    uint64_t mtime;      /* Unix seconds: source date kept across a copy */
    uint32_t mtime_sub;  /* sub-second stamp from the 100 Hz timer (0..990000 us) */
    uint32_t mtime_seq;  /* monotonic order for writes inside one timer tick */
    uint64_t ctime;      /* Unix seconds: creation date, kept across a copy */
    uint64_t atime;      /* Unix seconds: last read                         */
    uint8_t  hidden;     /* set by ATTRIB +H */
    uint8_t  readonly;   /* attributes dialog: refuse writes */
    uint8_t  system;     /* set by ATTRIB +S */
    uint8_t  archive;    /* set by ATTRIB +A */
    uint16_t mode;       /* Unix mode: type + permission bits      */
    uint16_t pad_mode;
    uint32_t uid;        /* numeric owner and group (chown)        */
    uint32_t gid;
    uint16_t store;      /* store id: one namespace per mount point */
    uint16_t pad_store;
    /* Data blocks (4 KiB each) from the shared pool, in file order. Each
     * file can hold at most TMPFS_BLOCKS_PER_FILE (1024 = 4 MiB) of them, and
     * consumes only as many blocks as its current size needs. 0xFFFF = hole. */
    uint16_t blocks[TMPFS_BLOCKS_PER_FILE];
};

struct tstore {
    int      used;
    int      detached;
    int      lazy;
    uint32_t open_refs;
    uint64_t quota_bytes;
    uint64_t used_bytes;
    uint32_t quota_slots;
    uint32_t used_slots;
};
static struct tstore stores[TMPFS_STORES_MAX];
static int store_of_name(const char *name);

/* Metadata pool in .bss: 256 entries (was 64) with no inline data. */
static struct tfile pool[TMPFS_MAX_FILES];
/* File bytes live in one shared pool of 4 KiB blocks: a small file costs one
 * block, a 512 KiB file costs 128, a 4 MiB file costs 1024. The pool is
 * 64 MiB (16384 blocks) for every store together. */
static uint8_t data_pool[TMPFS_POOL_BLOCKS][TMPFS_BLOCK];
/* Last ENOSPC cause, for tmpfs_full_reason(). */
static int full_why;
static int enospc(int why)
{
    full_why = why;
    return WC_ENOSPC;
}
/* A quota failure on the root store (quota == pool) means the shared 64 MiB
 * pool is full; other stores have their own smaller quota. */
static int quota_enospc(const struct tstore *st)
{
    return enospc(st->quota_bytes == TMPFS_POOL_BYTES ? 2 : 3);
}
const char *tmpfs_full_reason(void)
{
    switch (full_why) {
    case 1: return "tmpfs full: all 256 file entries are in use";
    case 2: return "tmpfs full: the 64 MiB data pool is exhausted";
    case 3: return "tmpfs full: the mount quota is exhausted";
    case 4: return "tmpfs full: the 4 MiB per-file limit is reached";
    case 5: return "tmpfs full: no usable mount store";
    default: return "";
    }
}
static uint8_t block_used[TMPFS_POOL_BLOCKS / 8];
static unsigned block_hint;
/* Full fetched pages live in their own buffer so a page larger than the
 * per-file cap still fits. Allocated on first use (0.1.953): the 8 Mio buffer
 * is no longer paid at boot when no fetched page exists. */
static uint8_t *net_big;
static int net_big_ensure(void)
{
    if (net_big == NULL)
        net_big = (uint8_t *)kmalloc(TMPFS_NET_MAX);
    return net_big != NULL;
}
static int is_net_file(const struct tfile *f)
{
    return f && strcmp(f->name, "net/fetched") == 0;
}
static uint64_t file_cap(const struct tfile *f)
{
    return is_net_file(f) ? TMPFS_NET_MAX : TMPFS_FILE_MAX;
}
static uint16_t block_alloc(void)
{
    for (unsigned pass = 0; pass < 2; pass++) {
        unsigned start = pass == 0 ? block_hint : 0;
        unsigned end = pass == 0 ? TMPFS_POOL_BLOCKS : block_hint;
        for (unsigned k = start; k < end; k++) {
            if (block_used[k >> 3] & (1u << (k & 7)))
                continue;
            block_used[k >> 3] |= (uint8_t)(1u << (k & 7));
            block_hint = k + 1 < TMPFS_POOL_BLOCKS ? k + 1 : 0;
            memset(data_pool[k], 0, TMPFS_BLOCK);
            return (uint16_t)k;
        }
    }
    return 0xFFFFu;
}
static void block_free(uint16_t k)
{
    if (k >= TMPFS_POOL_BLOCKS)
        return;
    block_used[k >> 3] &= (uint8_t)~(1u << (k & 7));
    if (k < block_hint)
        block_hint = k;
}
static void file_clear_blocks(struct tfile *f)
{
    if (is_net_file(f))
        return;
    for (unsigned bi = 0; bi < TMPFS_BLOCKS_PER_FILE; bi++) {
        if (f->blocks[bi] != 0xFFFFu)
            block_free(f->blocks[bi]);
        f->blocks[bi] = 0xFFFFu;
    }
}
static uint16_t file_block(struct tfile *f, unsigned bi, int create)
{
    if (is_net_file(f) || bi >= TMPFS_BLOCKS_PER_FILE)
        return 0xFFFFu;
    if (f->blocks[bi] != 0xFFFFu)
        return f->blocks[bi];
    if (!create)
        return 0xFFFFu;
    uint16_t b = block_alloc();
    if (b != 0xFFFFu)
        f->blocks[bi] = b;
    return b;
}
/* Zero [from,to) inside a regular file, allocating blocks as needed.
 * Returns 1 on success, 0 when the block pool is full. */
static int file_zero_range(struct tfile *f, uint64_t from, uint64_t to)
{
    if (is_net_file(f)) {
        if (to > TMPFS_NET_MAX)
            to = TMPFS_NET_MAX;
        if (from < to) {
            if (!net_big_ensure())
                return 0;
            memset(net_big + from, 0, (size_t)(to - from));
        }
        return 1;
    }
    while (from < to) {
        unsigned bi = (unsigned)(from / TMPFS_BLOCK);
        unsigned bo = (unsigned)(from % TMPFS_BLOCK);
        uint64_t chunk = TMPFS_BLOCK - bo;
        if (chunk > to - from)
            chunk = to - from;
        uint16_t b = file_block(f, bi, 1);
        if (b == 0xFFFFu)
            return 0;
        memset(data_pool[b] + bo, 0, (size_t)chunk);
        from += chunk;
    }
    return 1;
}
static unsigned live;
static char current_user[32] = "";
static int tmpfs_migrated = 0;

static int store_of_name(const char *name)
{
    int sid = mount_store_of_name(name);
    if (sid < 0 || sid >= TMPFS_STORES_MAX)
        return 0;
    return sid;
}

static void store_reset(int sid)
{
    if (sid < 0 || sid >= TMPFS_STORES_MAX)
        return;
    memset(&stores[sid], 0, sizeof stores[sid]);
}

void tmpfs_init(void)
{
    memset(pool, 0, sizeof pool);
    for (int i = 0; i < TMPFS_MAX_FILES; i++)
        for (unsigned bi = 0; bi < TMPFS_BLOCKS_PER_FILE; bi++)
            pool[i].blocks[bi] = 0xFFFFu;
    memset(block_used, 0, sizeof block_used);
    block_hint = 0;
    memset(stores, 0, sizeof stores);
    full_why = 0;
    live = 0;
    current_user[0] = '\0';
    tmpfs_migrated = 0;
    stores[0].used = 1;
    stores[0].quota_bytes = TMPFS_DEFAULT_BYTES;
    stores[0].quota_slots = TMPFS_DEFAULT_SLOTS;
    stores[1].used = 1;
    stores[1].quota_bytes = 16u * 1024u * 1024u;
    stores[1].quota_slots = TMPFS_DEFAULT_SLOTS;
}

int tmpfs_store_new(uint64_t quota_bytes, uint32_t quota_slots)
{
    for (int sid = 2; sid < TMPFS_STORES_MAX; sid++) {
        if (stores[sid].used)
            continue;
        memset(&stores[sid], 0, sizeof stores[sid]);
        stores[sid].used = 1;
        stores[sid].quota_bytes = quota_bytes ? quota_bytes
                                              : TMPFS_MOUNT_DEFAULT_BYTES;
        stores[sid].quota_slots = quota_slots ? quota_slots
                                              : TMPFS_MOUNT_DEFAULT_SLOTS;
        return sid;
    }
    return enospc(5);
}

static void store_purge(int sid)
{
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || pool[i].store != (uint16_t)sid)
            continue;
        file_clear_blocks(&pool[i]);
        pool[i].used = 0;
        pool[i].isdir = 0;
        if (pool[i].isfifo && pool[i].fifo_id >= 0)
            pipe_destroy(pool[i].fifo_id);
        pool[i].isfifo = 0;
        pool[i].issock = 0;
        pool[i].fifo_id = -1;
        pool[i].name[0] = '\0';
        pool[i].owner[0] = '\0';
        pool[i].size = 0;
        if (live > 0) live--;
    }
    store_reset(sid);
}

int tmpfs_store_detach(int store, int lazy)
{
    if (store < 2 || store >= TMPFS_STORES_MAX || !stores[store].used)
        return WC_EINVAL;
    if (stores[store].open_refs > 0) {
        if (!lazy)
            return WC_EBUSY;
        stores[store].detached = 1;
        stores[store].lazy = 1;
        return 0;
    }
    store_purge(store);
    return 0;
}

void tmpfs_store_ref(int store)
{
    if (store >= 0 && store < TMPFS_STORES_MAX && stores[store].used)
        stores[store].open_refs++;
}

void tmpfs_store_unref(int store)
{
    if (store < 0 || store >= TMPFS_STORES_MAX || !stores[store].used)
        return;
    if (stores[store].open_refs > 0)
        stores[store].open_refs--;
    if (stores[store].detached && stores[store].open_refs == 0)
        store_purge(store);
}

void tmpfs_store_info(int store, uint64_t *used_bytes, unsigned *used_slots,
                      uint64_t *quota_bytes, unsigned *quota_slots)
{
    if (store < 0 || store >= TMPFS_STORES_MAX || !stores[store].used) {
        if (used_bytes) *used_bytes = 0;
        if (used_slots) *used_slots = 0;
        if (quota_bytes) *quota_bytes = 0;
        if (quota_slots) *quota_slots = 0;
        return;
    }
    if (used_bytes) *used_bytes = stores[store].used_bytes;
    if (used_slots) *used_slots = stores[store].used_slots;
    if (quota_bytes) *quota_bytes = stores[store].quota_bytes;
    if (quota_slots) *quota_slots = stores[store].quota_slots;
}

int tmpfs_store_of(const char *name)
{
    return store_of_name(name);
}

void tmpfs_set_user(const char *name)
{
    int i = 0;
    if (name) while (name[i] && i < 31) { current_user[i] = name[i]; i++; }
    current_user[i] = '\0';
    /* Migration: the first time user logs in, tag any shared user-folder
     * entries (docs/tmp/src/$Recycle.Bin and their children) as his. */
    if (current_user[0] != '\0' && strcmp(current_user, "user") == 0 && !tmpfs_migrated) {
        for (int j = 0; j < TMPFS_MAX_FILES; j++) {
            if (!pool[j].used) continue;
            if (pool[j].owner[0] != '\0') continue; /* already owned */
            /* check if name starts with a user folder */
            if ((strncmp(pool[j].name, "docs", 4) == 0 && (pool[j].name[4] == '\0' || pool[j].name[4] == '/')) ||
                (strncmp(pool[j].name, "tmp", 3) == 0 && (pool[j].name[3] == '\0' || pool[j].name[3] == '/')) ||
                (strncmp(pool[j].name, "src", 3) == 0 && (pool[j].name[3] == '\0' || pool[j].name[3] == '/')) ||
                (strncmp(pool[j].name, "$Recycle.Bin", 12) == 0 && (pool[j].name[12] == '\0' || pool[j].name[12] == '/'))) {
                int k = 0;
                while (current_user[k] && k < 31) { pool[j].owner[k] = current_user[k]; k++; }
                pool[j].owner[k] = '\0';
            }
        }
        tmpfs_migrated = 1;
    }
}

const char *tmpfs_current_user(void)
{
    return current_user;
}

int tmpfs_norm(const char *path, char *out, size_t outsz)
{
    if (path == NULL || out == NULL || outsz == 0)
        return WC_EINVAL;
    if (path[0] == '/')
        path++;                       /* the store keeps names without a slash */

    size_t i = 0;
    for (; path[i] != '\0'; i++) {
        /* One byte of slack for the NUL. A name that exactly fills the buffer
         * is ENAMETOOLONG, not silently truncated: a truncated name would
         * create a *different* file from the one the program asked for, and a
         * save that lands under the wrong name is data loss with a smile on. */
        if (i + 1 >= outsz)
            return WC_ENAMETOOLONG;
        out[i] = path[i];
    }
    out[i] = '\0';
    if (i == 0)
        return WC_EINVAL;             /* "/" or "" is not a file */
    return 0;
}

static int visible(const struct tfile *f)
{
    if (!f->used) return 0;
    if (f->owner[0] == '\0') return 1; /* shared */
    if (current_user[0] == '\0') return 0; /* no user: only shared */
    return strcmp(f->owner, current_user) == 0;
}

static int find_by_name(const char *name)
{
    int sid = store_of_name(name);
    for (int i = 0; i < TMPFS_MAX_FILES; i++)
        if (pool[i].used && pool[i].store == (uint16_t)sid &&
            visible(&pool[i]) && strcmp(pool[i].name, name) == 0)
            return i;
    return -1;
}

int tmpfs_lookup(const char *name)
{
    if (name == NULL)
        return -1;
    return find_by_name(name);
}

int tmpfs_create(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return WC_EINVAL;
    int already = find_by_name(name);
    if (already >= 0)
        return WC_EEXIST;
    int sid = store_of_name(name);
    if (!stores[sid].used || stores[sid].detached)
        return enospc(5);
    if (stores[sid].used_slots >= stores[sid].quota_slots)
        return enospc(1);

    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (pool[i].used)
            continue;
        pool[i].used = 1;
        pool[i].store = (uint16_t)sid;
        /* A fresh generation: a descriptor that has been open on this slot
         * since before the file was removed must not get to read *this* file's
         * bytes. The counter never goes backwards, and it is never 0 for a live
         * file — see tmpfs_gen(). */
        pool[i].gen++;
        pool[i].isdir = 0;
        pool[i].isfifo = 0;
        pool[i].issock = 0;
        pool[i].fifo_id = -1;
        for (unsigned bi = 0; bi < TMPFS_BLOCKS_PER_FILE; bi++)
            pool[i].blocks[bi] = 0xFFFFu;
        size_t l = strlen(name);
        if (l >= TMPFS_NAME_MAX)          /* refused in norm(); belt and braces */
            l = TMPFS_NAME_MAX - 1;
        memcpy(pool[i].name, name, l);
        pool[i].name[l] = '\0';
        /* owner */
        int k = 0;
        while (current_user[k] && k < 31) { pool[i].owner[k] = current_user[k]; k++; }
        pool[i].owner[k] = '\0';
        pool[i].size = 0;
        pool[i].hidden = 0;
        pool[i].readonly = 0;
        pool[i].system = 0;
        pool[i].archive = 0;
        pool[i].mode = 0100644;
        /* New entries belong to the session account: the normal desktop
         * session maps to uid/gid 1000, root/boot stays 0.  vfs_open_flags()
         * overwrites this with the creating process's real ids. */
        int normal_user = current_user[0] != '\0' && strcmp(current_user, "root") != 0;
        pool[i].uid = normal_user ? 1000u : 0u;
        pool[i].gid = normal_user ? 1000u : 0u;
        pool[i].mtime = rtc_unix_now();
        pool[i].mtime_sub = mtime_sub_now();
        pool[i].mtime_seq = mtime_seq_next();
        pool[i].ctime = pool[i].mtime;
        pool[i].atime = pool[i].mtime;
        stores[sid].used_slots++;
        live++;
        return i;
    }
    return enospc(1);
}

int tmpfs_mkdir(const char *name)
{
    int idx = tmpfs_create(name);
    if (idx >= 0) {
        pool[idx].isdir = 1;
        pool[idx].mode = 0040755;
    }
    return idx;
}

int tmpfs_isdir(const char *name)
{
    int idx = find_by_name(name);
    if (idx < 0)
        return -1;
    return pool[idx].isdir ? 1 : 0;
}

int tmpfs_mkfifo(const char *name)
{
    int idx = tmpfs_create(name);
    if (idx >= 0) {
        pool[idx].isfifo = 1;
        pool[idx].issock = 0;
        pool[idx].fifo_id = -1;
        pool[idx].mode = 0010644;
    }
    return idx;
}

int tmpfs_mksock(const char *name)
{
    int idx = tmpfs_create(name);
    if (idx >= 0) {
        pool[idx].isfifo = 0;
        pool[idx].issock = 1;
        pool[idx].fifo_id = -1;
        pool[idx].mode = 0140644;
    }
    return idx;
}

int tmpfs_issock(const char *name)
{
    int idx = find_by_name(name);
    if (idx < 0)
        return 0;
    return pool[idx].issock ? 1 : 0;
}

int tmpfs_isfifo(const char *name)
{
    int idx = find_by_name(name);
    if (idx < 0)
        return 0;
    return pool[idx].isfifo ? 1 : 0;
}

int tmpfs_fifo_id(const char *name)
{
    int idx = find_by_name(name);
    if (idx < 0 || !pool[idx].isfifo)
        return -1;
    return pool[idx].fifo_id;
}

int tmpfs_set_fifo_id(const char *name, int id)
{
    int idx = find_by_name(name);
    if (idx < 0 || !pool[idx].isfifo)
        return WC_ENOENT;
    pool[idx].fifo_id = id;
    return 0;
}

int tmpfs_has_children(const char *name)
{
    size_t l = strlen(name);
    int sid = store_of_name(name);
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || pool[i].store != (uint16_t)sid || !visible(&pool[i]))
            continue;
        if (strncmp(pool[i].name, name, l) == 0 && pool[i].name[l] == '/' &&
            pool[i].name[l + 1] != '\0')
            return 1;
    }
    return 0;
}

int tmpfs_remove(const char *name)
{
    int idx = find_by_name(name);
    if (idx < 0)
        return WC_ENOENT;
    {
        int sid = pool[idx].store;
        if (sid >= 0 && sid < TMPFS_STORES_MAX && stores[sid].used) {
            if (stores[sid].used_slots > 0)
                stores[sid].used_slots--;
            if (!pool[idx].isdir && stores[sid].used_bytes >= pool[idx].size)
                stores[sid].used_bytes -= pool[idx].size;
        }
    }
    file_clear_blocks(&pool[idx]);
    if (pool[idx].isfifo && pool[idx].fifo_id >= 0)
        pipe_destroy(pool[idx].fifo_id);
    pool[idx].used = 0;
    pool[idx].isdir = 0;
    pool[idx].isfifo = 0;
    pool[idx].issock = 0;
    pool[idx].fifo_id = -1;
    pool[idx].name[0] = '\0';
    pool[idx].owner[0] = '\0';
    pool[idx].size = 0;
    pool[idx].hidden = 0;
    pool[idx].readonly = 0;
    pool[idx].system = 0;
    pool[idx].archive = 0;
    /* gen is deliberately left alone: it is the slot's history, not the file's,
     * and forgetting it here is what would let the next create hand a recycled
     * slot the same generation an old descriptor is still holding. */
    live--;
    return 0;
}

unsigned tmpfs_count(void)
{
    unsigned c = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!visible(&pool[i]))
            continue;
        if (pool[i].store == (uint16_t)store_of_name(pool[i].name))
            c++;
    }
    return c;
}

void tmpfs_stats(uint64_t *used_bytes, unsigned *used_slots)
{
    uint64_t bytes = 0;
    unsigned slots = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || !visible(&pool[i]) || pool[i].store != 0)
            continue;
        slots++;
        if (!pool[i].isdir)
            bytes += (pool[i].size + 4095u) & ~4095ULL;
    }
    if (used_bytes)
        *used_bytes = bytes;
    if (used_slots)
        *used_slots = slots;
}

/* Move a name, not the bytes. A real `ren` keeps the file exactly where it is
 * and changes only its label, so the slot, the data and the generation all stay
 * put; the descriptor rule in the header (an open fd must survive a rename of
 * its file) is satisfied for free, because `gen` is never touched here. */
int tmpfs_rename(const char *name, const char *newname)
{
    int idx = find_by_name(name);
    if (idx < 0)
        return WC_ENOENT;
    if (newname == NULL || newname[0] == '\0')
        return WC_EINVAL;
    if (strcmp(newname, name) == 0)
        return 0;
    if (store_of_name(newname) != pool[idx].store)
        return WC_EINVAL;

    /* An exact length check, not the truncating one create() uses: two files
     * cannot share a name, and a rename that silently shortened the new name
     * could collide with an existing file or land on the wrong one. */
    size_t l = strlen(newname);
    if (l >= TMPFS_NAME_MAX)
        return WC_ENAMETOOLONG;
    if (find_by_name(newname) >= 0)
        return WC_EEXIST;
    memcpy(pool[idx].name, newname, l);
    pool[idx].name[l] = '\0';
    return 0;
}

int tmpfs_rename_dir(const char *name, const char *newname)
{
    int idx = find_by_name(name);
    if (idx < 0 || !pool[idx].isdir)
        return WC_ENOENT;
    if (newname == NULL || newname[0] == '\0')
        return WC_EINVAL;
    if (strcmp(newname, name) == 0)
        return 0;
    /* A directory move across two stores is a copy, not a rename: accepting
     * it here would leave the slot in its old store while its name points at
     * the new one, hiding the folder from vfs_dirent (and from the Recycle
     * Bin). Refuse so the caller copies, verifies and removes the source. */
    if (store_of_name(newname) != pool[idx].store)
        return WC_EINVAL;

    size_t nl = strlen(newname), ol = strlen(name);
    if (nl >= TMPFS_NAME_MAX)
        return WC_ENAMETOOLONG;
    /* A directory cannot become its own child: every prefix would chase it. */
    if (strncmp(newname, name, ol) == 0 && newname[ol] == '/')
        return WC_EINVAL;
    if (find_by_name(newname) >= 0)
        return WC_EEXIST;

    /* Check every child's target before touching a single name, so a collision
     * deep in the tree leaves the whole directory exactly where it was. */
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || i == idx || !visible(&pool[i]) ||
            pool[i].store != pool[idx].store)
            continue;
        if (strncmp(pool[i].name, name, ol) != 0 || pool[i].name[ol] != '/')
            continue;
        const char *suffix = pool[i].name + ol;
        char target[TMPFS_NAME_MAX];
        if (nl + strlen(suffix) >= TMPFS_NAME_MAX)
            return WC_ENAMETOOLONG;
        memcpy(target, newname, nl);
        memcpy(target + nl, suffix, strlen(suffix) + 1);
        if (find_by_name(target) >= 0)
            return WC_EEXIST;
    }

    memcpy(pool[idx].name, newname, nl);
    pool[idx].name[nl] = '\0';
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || i == idx || !visible(&pool[i]) ||
            pool[i].store != pool[idx].store)
            continue;
        if (strncmp(pool[i].name, name, ol) != 0 || pool[i].name[ol] != '/')
            continue;
        const char *suffix = pool[i].name + ol;
        char target[TMPFS_NAME_MAX];
        memcpy(target, newname, nl);
        memcpy(target + nl, suffix, strlen(suffix) + 1);
        memcpy(pool[i].name, target, strlen(target) + 1);
    }
    return 0;
}

/* Every accessor checks the slot rather than trusting the caller's index: a
 * descriptor is a number that outlives the gesture that made it, and a stale one
 * must not be able to read or write whichever file happens to sit there now. */
static struct tfile *slot(int idx)
{
    if (idx < 0 || idx >= TMPFS_MAX_FILES || !pool[idx].used)
        return NULL;
    return &pool[idx];
}

const char *tmpfs_name(int idx)
{
    struct tfile *f = slot(idx);
    return f ? f->name : NULL;
}

int64_t tmpfs_read(int idx, uint64_t off, void *buf, uint64_t len)
{
    struct tfile *f = slot(idx);
    if (f == NULL)
        return WC_ENOENT;
    if (f->isdir)
        return WC_EISDIR;
    if (buf == NULL)
        return WC_EFAULT;
    if (off >= f->size)
        return 0;
    uint64_t n = f->size - off;
    if (len < n)
        n = len;
    if (is_net_file(f)) {
        if (n > 0) {
            if (net_big == NULL || off + n > TMPFS_NET_MAX)
                return 0;
            memcpy(buf, net_big + off, (size_t)n);
        }
        return (int64_t)n;
    }
    uint8_t *out = (uint8_t *)buf;
    uint64_t done = 0;
    while (done < n) {
        uint64_t pos = off + done;
        unsigned bi = (unsigned)(pos / TMPFS_BLOCK);
        unsigned bo = (unsigned)(pos % TMPFS_BLOCK);
        uint64_t chunk = TMPFS_BLOCK - bo;
        if (chunk > n - done)
            chunk = n - done;
        uint16_t b = file_block(f, bi, 0);
        if (b == 0xFFFFu)
            memset(out + done, 0, (size_t)chunk);
        else
            memcpy(out + done, data_pool[b] + bo, (size_t)chunk);
        done += chunk;
    }
    return (int64_t)n;
}

uint64_t tmpfs_size(int idx)
{
    struct tfile *f = slot(idx);
    return f ? f->size : 0;
}

uint64_t tmpfs_capacity(int idx)
{
    struct tfile *f = slot(idx);
    return f ? file_cap(f) : 0;
}

uint32_t tmpfs_gen(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->gen : 0;      /* 0 = nobody holds that slot any more */
}

void tmpfs_truncate(int idx)
{
    struct tfile *f = slot(idx);
    if (!f)
        return;
    if (!f->isdir && f->store < TMPFS_STORES_MAX &&
        stores[f->store].used_bytes >= f->size)
        stores[f->store].used_bytes -= f->size;
    file_clear_blocks(f);
    f->size = 0;
}

/* Shared body: `check_mode` is 1 for truncate() by path (the mode bits are
 * checked there and in vfs_truncate), 0 for ftruncate() on a descriptor that
 * was already opened for writing (POSIX does not recheck the mode bits). */
static int64_t resize_common(int idx, uint64_t len, int check_mode)
{
    struct tfile *f = slot(idx);
    if (f == NULL)
        return WC_ENOENT;
    if (f->isdir)
        return WC_EISDIR;
    if (f->readonly || (check_mode && f->mode && (f->mode & 0222u) == 0))
        return WC_EPERM;
    uint64_t cap = file_cap(f);
    if (len > cap)
        return enospc(4);
    struct tstore *st = &stores[f->store < TMPFS_STORES_MAX ? f->store : 0];
    uint64_t base_used = st->used_bytes >= f->size ? st->used_bytes - f->size : 0;
    if (len > st->quota_bytes || base_used + len > st->quota_bytes)
        return quota_enospc(st);
    uint64_t old_size = f->size;
    if (is_net_file(f)) {
        /* The network buffer is contiguous and not block-backed. */
        if (len > 0 && !net_big_ensure())
            return WC_ENOMEM;
        if (len > old_size)
            memset(net_big + old_size, 0, (size_t)(len - old_size));
        else if (len < old_size)
            memset(net_big + len, 0, (size_t)(old_size - len));
        st->used_bytes = base_used + len;
        f->size = len;
        f->mtime = rtc_unix_now();
        f->mtime_sub = mtime_sub_now();
        f->mtime_seq = mtime_seq_next();
        f->atime = f->mtime;
        return 0;
    }
    if (len > old_size) {
        /* Allocate every block the new size needs first, so a full pool
         * leaves the file at its old size instead of half-grown. */
        unsigned old_blocks = (unsigned)((old_size + TMPFS_BLOCK - 1) / TMPFS_BLOCK);
        unsigned new_blocks = (unsigned)((len + TMPFS_BLOCK - 1) / TMPFS_BLOCK);
        for (unsigned bi = old_blocks; bi < new_blocks; bi++) {
            if (file_block(f, bi, 1) == 0xFFFFu) {
                for (unsigned j = old_blocks; j < bi; j++) {
                    if (f->blocks[j] != 0xFFFFu) {
                        block_free(f->blocks[j]);
                        f->blocks[j] = 0xFFFFu;
                    }
                }
                return enospc(2);
            }
        }
        if (!file_zero_range(f, old_size, len))
            return enospc(2);
    } else if (len < old_size) {
        (void)file_zero_range(f, len, old_size);
        unsigned keep = (unsigned)((len + TMPFS_BLOCK - 1) / TMPFS_BLOCK);
        for (unsigned bi = keep; bi < TMPFS_BLOCKS_PER_FILE; bi++) {
            if (f->blocks[bi] != 0xFFFFu) {
                block_free(f->blocks[bi]);
                f->blocks[bi] = 0xFFFFu;
            }
        }
    }
    st->used_bytes = base_used + len;
    f->size = len;
    f->mtime = rtc_unix_now();
        f->mtime_sub = mtime_sub_now();
        f->mtime_seq = mtime_seq_next();
    f->atime = f->mtime;
    return 0;
}

int64_t tmpfs_resize(int idx, uint64_t len)
{
    return resize_common(idx, len, 1);
}

int64_t tmpfs_resize_fd(int idx, uint64_t len)
{
    return resize_common(idx, len, 0);
}

const char *tmpfs_owner(int idx)
{
    struct tfile *f = slot(idx);
    return f ? f->owner : NULL;
}

void tmpfs_set_owner(int idx, const char *owner)
{
    struct tfile *f = slot(idx);
    if (!f)
        return;
    int k = 0;
    if (owner) while (owner[k] && k < 31) { f->owner[k] = owner[k]; k++; }
    f->owner[k] = '\0';
}

static uint32_t mtime_sub_now(void)
{
    return (uint32_t)((timer_ticks() % 100u) * 10000u);
}
static uint32_t mtime_seq_next(void)
{
    static uint32_t serial;
    serial++;
    if (serial == 0) serial = 1;
    return serial;
}

uint64_t tmpfs_mtime(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->mtime : 0;
}

void tmpfs_set_mtime(int idx, uint64_t mtime)
{
    struct tfile *f = slot(idx);
    if (f) {
        f->mtime = mtime;
        f->mtime_sub = 0;
        f->mtime_seq = 0;
    }
}

uint32_t tmpfs_mtime_sub(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->mtime_sub : 0;
}

uint32_t tmpfs_mtime_seq(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->mtime_seq : 0;
}

uint64_t tmpfs_ctime(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->ctime : 0;
}

void tmpfs_set_ctime(int idx, uint64_t ctime)
{
    struct tfile *f = slot(idx);
    if (f)
        f->ctime = ctime;
}

uint64_t tmpfs_atime(int idx)
{
    const struct tfile *f = slot(idx);
    return f ? f->atime : 0;
}

void tmpfs_set_atime(int idx, uint64_t atime)
{
    struct tfile *f = slot(idx);
    if (f)
        f->atime = atime;
}

void tmpfs_touch_atime(int idx)
{
    struct tfile *f = slot(idx);
    if (f)
        f->atime = rtc_unix_now();
}

void tmpfs_set_hidden(int idx, int hidden)
{
    struct tfile *f = slot(idx);
    if (f)
        f->hidden = hidden ? 1 : 0;
}

int tmpfs_hidden(int idx)
{
    struct tfile *f = slot(idx);
    return f ? (int)f->hidden : 0;
}

void tmpfs_set_readonly(int idx, int readonly)
{
    struct tfile *f = slot(idx);
    if (f)
        f->readonly = readonly ? 1 : 0;
}

int tmpfs_readonly(int idx)
{
    struct tfile *f = slot(idx);
    return f ? (int)f->readonly : 0;
}

void tmpfs_set_system(int idx, int system)
{
    struct tfile *f = slot(idx);
    if (f)
        f->system = system ? 1 : 0;
}

int tmpfs_system(int idx)
{
    struct tfile *f = slot(idx);
    return f ? (int)f->system : 0;
}

void tmpfs_set_archive(int idx, int archive)
{
    struct tfile *f = slot(idx);
    if (f)
        f->archive = archive ? 1 : 0;
}

int tmpfs_archive(int idx)
{
    struct tfile *f = slot(idx);
    return f ? (int)f->archive : 0;
}

uint32_t tmpfs_mode(int idx)
{
    const struct tfile *f = slot(idx);
    if (f == NULL)
        return 0;
    return (uint32_t)f->mode;
}

void tmpfs_set_mode(int idx, uint32_t mode)
{
    struct tfile *f = slot(idx);
    if (f)
        f->mode = (uint16_t)mode;
}

uint32_t tmpfs_uid(int idx)
{
    struct tfile *f = slot(idx);
    return f ? f->uid : 0;
}

uint32_t tmpfs_gid(int idx)
{
    struct tfile *f = slot(idx);
    return f ? f->gid : 0;
}

void tmpfs_set_uidgid(int idx, uint32_t uid, uint32_t gid)
{
    struct tfile *f = slot(idx);
    if (!f)
        return;
    if (uid != 0xFFFFFFFFu)
        f->uid = uid;
    if (gid != 0xFFFFFFFFu)
        f->gid = gid;
}

int64_t tmpfs_write(int idx, uint64_t off, const void *buf, uint64_t len)
{
    struct tfile *f = slot(idx);
    if (f == NULL)
        return WC_ENOENT;
    if (f->readonly)
        return WC_EPERM;
    /* File permission bits are enforced at open/truncate time, where the
     * caller's uid/gid are known; root may write a 0400 file it opened. */
    if (buf == NULL)
        return WC_EFAULT;
    if (len == 0)
        return 0;
    if (f->isdir)
        return WC_EISDIR;

    /* Clip to capacity, then compute again from the clipped length: writing 9
     * KiB into a 4 KiB file stores 4 KiB and says so, instead of failing the
     * whole call and leaving the program guessing how much landed. */
    uint64_t cap = file_cap(f);
    if (off >= cap) {
        full_why = 4;
        return 0;
    }
    uint64_t room = cap - off;
    if (len < room) room = len;
    struct tstore *st = &stores[f->store < TMPFS_STORES_MAX ? f->store : 0];
    uint64_t other = st->used_bytes >= f->size ? st->used_bytes - f->size : 0;
    if (st->quota_bytes <= other)
        return quota_enospc(st);
    uint64_t qlimit = st->quota_bytes - other;   /* max end offset */
    if (off >= qlimit)
        return quota_enospc(st);
    if (off + room > qlimit)
        room = qlimit - off;
    uint64_t n = room;

    uint64_t old_size = f->size;
    if (is_net_file(f)) {
        if (!net_big_ensure())
            return WC_ENOMEM;
        if (off > f->size)
            memset(net_big + f->size, 0, (size_t)(off - f->size));
        memcpy(net_big + off, buf, (size_t)n);
        uint64_t end = off + n;
        if (end > f->size)
            f->size = end;
        if (st->used_bytes >= old_size)
            st->used_bytes = st->used_bytes - old_size + f->size;
        if (n > 0)
            f->mtime = rtc_unix_now();
        f->mtime_sub = mtime_sub_now();
        f->mtime_seq = mtime_seq_next();
        f->atime = f->mtime;
        return (int64_t)n;
    }

    /* A write past end-of-file leaves a zero-filled gap (POSIX). */
    if (off > f->size) {
        if (!file_zero_range(f, f->size, off))
            return enospc(2);
        f->size = off;
    }
    uint64_t written = 0;
    const uint8_t *in = (const uint8_t *)buf;
    while (written < n) {
        uint64_t pos = off + written;
        unsigned bi = (unsigned)(pos / TMPFS_BLOCK);
        unsigned bo = (unsigned)(pos % TMPFS_BLOCK);
        uint64_t chunk = TMPFS_BLOCK - bo;
        if (chunk > n - written)
            chunk = n - written;
        uint16_t b = file_block(f, bi, 1);
        if (b == 0xFFFFu) {
            if (written == 0)
                return enospc(2);
            full_why = 2;
            break;                          /* block pool full: short write */
        }
        memcpy(data_pool[b] + bo, in + written, (size_t)chunk);
        written += chunk;
    }
    uint64_t end = off + written;
    if (end > f->size)
        f->size = end;
    if (st->used_bytes >= old_size)
        st->used_bytes = st->used_bytes - old_size + f->size;
    if (written > 0) {
        f->mtime = rtc_unix_now();
        f->mtime_sub = mtime_sub_now();
        f->mtime_seq = mtime_seq_next();
    }
    f->atime = f->mtime;
    return (int64_t)written;
}

int64_t tmpfs_dirent(uint64_t index, struct wc_dirent *out)
{
    if (out == NULL)
        return WC_EINVAL;

    /* Walk the pool counting live slots, so the enumeration has no holes: index
     * 2 is the third *file*, not pool[2], which may be free. */
    unsigned seen = 0;
    for (int i = 0; i < TMPFS_MAX_FILES; i++) {
        if (!pool[i].used || !visible(&pool[i]))
            continue;
        if (pool[i].store != (uint16_t)store_of_name(pool[i].name))
            continue;
        if (seen++ != (unsigned)index)
            continue;

        memset(out, 0, sizeof *out);
        size_t l = strlen(pool[i].name);
        if (l > WC_NAME_MAX - 1)
            l = WC_NAME_MAX - 1;            /* same rule as the archive's dirent */
        memcpy(out->name, pool[i].name, l);
        out->name[l] = '\0';
        out->namelen = l;
        out->size = pool[i].isdir ? 0 : pool[i].size;
        out->flags = (pool[i].isdir ? WC_ENTRY_DIR : 0) | (pool[i].isfifo ? WC_ENTRY_FIFO : 0) | (pool[i].issock ? WC_ENTRY_SOCK : 0) | (pool[i].hidden ? WC_ENTRY_HIDDEN : 0);
        return 0;
    }
    return WC_ENOENT;
}
