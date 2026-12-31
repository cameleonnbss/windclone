/* WindClone — initrd: parse the tar module the bootloader loaded.
 *
 * Why a tar and not our own format: tar is 512-byte block oriented, every
 * field is fixed-width ASCII, and the whole archive can be walked with an
 * offset and a length — no libc, no allocation per file, no seek API. The
 * kernel slices file data straight out of the module: zero copies.
 *
 * Layout of one entry:
 *   [ 512-byte header ][ data, padded up to a 512-byte multiple ]
 * A ustar header carries the name (100 B) + a prefix (155 B, used for
 * paths longer than 100 B), the size in *octal* ASCII, and a checksum of
 * the header itself (with the checksum field read as spaces). Two
 * all-zero blocks end the archive.
 *
 * What we skip on purpose: typeflags other than '0'/'\0' (directories,
 * symlinks), hard links, and multi-module "overlay" mounts.  Pax headers
 * (type 'x' local, 'g' global) and GNU long names ('L'/'K') are read and
 * applied to the next real entry (0.1.791): `path` overrides the header
 * name, `size` overrides the header size for the payload and the next
 * offset, `linkpath` overrides the header link name, and GNU base-256 size
 * fields cover archives above 8 GiB.  Phase 4 only needs "give me the bytes
 * of this path".
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include <limine.h>

#include "initrd.h"
#include "wc_pax.h"
#include "kmalloc.h"
#include "string.h"
#include "serial.h"

#define TAR_BLOCK        512u
/* 1024 entries: l'initrd 0.1.608 portait 277 fichiers reguliers ; en 0.1.848
 * les 512 entrees de 0.1.608 etaient toutes prises et les deux nouveaux
 * outils /bin/netfail et /bin/netbench poussaient /win32/win32.dll hors de
 * la table (PE refuses). La table est allouee dynamiquement par kcalloc(). */
#define INITRD_MAX_FILES 1024u

struct tar_header {
    char name[100];
    char mode[8];
    char uid[8];
    char gid[8];
    char size[12];      /* octal ASCII */
    char mtime[12];
    char chksum[8];     /* octal ASCII, header sum with this field as spaces */
    char typeflag;      /* '0' or '\0' = regular file, '5' = directory, ... */
    char linkname[100];
    char magic[6];      /* "ustar\0" (POSIX) or "ustar " (old GNU) */
    char version[2];
    char uname[32];
    char gname[32];
    char devmajor[8];
    char devminor[8];
    char prefix[155];
    char pad[12];
};

_Static_assert(sizeof(struct tar_header) == TAR_BLOCK,
               "a ustar header is exactly one 512-byte block");

/* The module request lives here, not in kernel.c, because this file owns
 * the concept. `used` keeps the compiler from dropping it before the
 * linker script KEEP()s the .limine_requests section. */
__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST,
    .revision = 0,
    .response = NULL,
};

static struct initrd_file *files;
static unsigned file_count;
static const char *module_path = "(none)";
static uint64_t module_bytes;

/* Small open-addressed index over the archive names: boot code (VFS checks,
 * module load, settings, desktop scan) looks up the same 400 paths many
 * times, and a linear strcmp walk of the whole tar cost a measurable slice of
 * the vfs milestone. Buckets hold index+1, 0 = empty. */
#define INITRD_HASH_SIZE 1024
static uint16_t initrd_hash[INITRD_HASH_SIZE];

static uint32_t path_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

static void initrd_index_build(void)
{
    for (unsigned i = 0; i < INITRD_HASH_SIZE; i++)
        initrd_hash[i] = 0;
    if (files == NULL)
        return;
    for (unsigned i = 0; i < file_count; i++) {
        uint32_t h = path_hash(files[i].name) & (INITRD_HASH_SIZE - 1);
        while (initrd_hash[h] != 0)
            h = (h + 1) & (INITRD_HASH_SIZE - 1);
        initrd_hash[h] = (uint16_t)(i + 1);
    }
}

/* Fixed-width ASCII field -> integer. Returns -1 if the field holds no
 * octal digit at all (which is how we detect garbage, not empty files:
 * a real size field is at least "00000000000"). */
static int parse_octal(const char *field, size_t len, uint64_t *out)
{
    uint64_t value = 0;
    size_t i = 0;
    int digits = 0;

    while (i < len && (field[i] == ' ' || field[i] == '\0'))
        i++;
    for (; i < len && field[i] >= '0' && field[i] <= '7'; i++) {
        value = (value << 3) + (uint64_t)(field[i] - '0');
        digits++;
    }
    if (digits == 0)
        return -1;
    *out = value;
    return 0;
}

static int block_is_zero(const uint8_t *block)
{
    for (size_t i = 0; i < TAR_BLOCK; i++)
        if (block[i] != 0)
            return 0;
    return 1;
}

/* Header checksum: sum every byte, but treat the checksum field itself as
 * spaces — it was written as spaces when the sum was computed. */
static int checksum_ok(const struct tar_header *h)
{
    const size_t sum_off = offsetof(struct tar_header, chksum);
    const size_t sum_len = sizeof h->chksum;
    const uint8_t *raw = (const uint8_t *)h;
    uint64_t want;

    if (parse_octal(h->chksum, sum_len, &want) != 0)
        return 0;

    uint64_t got = 0;
    for (size_t i = 0; i < TAR_BLOCK; i++)
        got += (i >= sum_off && i < sum_off + sum_len) ? ' ' : raw[i];

    return got == want;
}

/* prefix/name -> "etc/motd", stripping the leading "./" that
 * `tar -C rootfs -cf ... .` writes. Both source fields are fixed-width
 * and may fill their buffer without a NUL, so the copy is bounded. */
static void entry_name(const struct tar_header *h, char *out, size_t cap)
{
    size_t n = 0;
    size_t i = (h->name[0] == '.' && h->name[1] == '/') ? 2 : 0;

    if (h->prefix[0] != '\0') {
        for (size_t k = 0; k < sizeof h->prefix && h->prefix[k] && n + 1 < cap; k++)
            out[n++] = h->prefix[k];
        if (n + 1 < cap)
            out[n++] = '/';
    }
    for (; i < sizeof h->name && h->name[i] && n + 1 < cap; i++)
        out[n++] = h->name[i];

    out[n] = '\0';
}

/* Apply the same normalization to a pax path: no leading '/' or './'. */
static void normalize_entry_name(const char *in, char *out, size_t cap)
{
    size_t p = 0, n = 0;
    while (in[p] == '/') p++;
    while (in[p] == '.' && in[p + 1] == '/') { p += 2; while (in[p] == '/') p++; }
    while (in[p] != '\0' && n + 1 < cap)
        out[n++] = in[p++];
    out[n] = '\0';
}

int initrd_init(void)
{
    file_count = 0;
    module_bytes = 0;
    module_path = "(none)";
    files = NULL;
    for (unsigned i = 0; i < INITRD_HASH_SIZE; i++)
        initrd_hash[i] = 0;

    if (module_request.response == NULL ||
        module_request.response->module_count == 0)
        return -1;

    const struct limine_file *mod = module_request.response->modules[0];
    if (mod == NULL || mod->address == NULL || mod->size < TAR_BLOCK)
        return -1;

    module_path = (mod->path != NULL) ? mod->path : "(unnamed)";
    module_bytes = mod->size;

    files = kcalloc(INITRD_MAX_FILES, sizeof *files);
    if (files == NULL)
        return -1;

    const uint8_t *base = (const uint8_t *)mod->address;
    uint64_t off = 0;
    struct wc_pax_fields gpax, lpax;
    memset(&gpax, 0, sizeof gpax);
    memset(&lpax, 0, sizeof lpax);

    while (off + TAR_BLOCK <= module_bytes) {
        const struct tar_header *h =
            (const struct tar_header *)(const void *)(base + off);

        if (block_is_zero(base + off))
            break;                          /* end-of-archive marker */
        if (memcmp(h->magic, "ustar", 5) != 0) {
            serial_write("initrd: not a ustar header at offset ");
            serial_write_dec(off);
            serial_write(", stopping\n");
            break;
        }
        if (!checksum_ok(h)) {
            serial_write("initrd: header checksum mismatch at offset ");
            serial_write_dec(off);
            serial_write(", stopping\n");
            break;
        }

        unsigned long long hsize = 0;
        if (wc_tar_size_parse(h->size, (int)sizeof h->size, &hsize) != 0)
            break;

        const uint64_t data_off = off + TAR_BLOCK;
        if (hsize > module_bytes - data_off) {
            serial_write("initrd: entry runs past the module, stopping\n");
            break;
        }
        const uint64_t hpadded =
            (hsize + TAR_BLOCK - 1) & ~(uint64_t)(TAR_BLOCK - 1);
        if (hpadded > module_bytes - data_off)
            break;

        /* Extended metadata entries apply to the next real entry; the 'x'
         * local record is cleared after that entry, the 'g' global one stays. */
        if (h->typeflag == 'x' || h->typeflag == 'g') {
            if (hsize <= 0x7FFFFFFFULL) {
                struct wc_pax_fields tmp;
                wc_pax_parse((const char *)(base + data_off), (int)hsize,
                             &tmp);
                struct wc_pax_fields *dst = (h->typeflag == 'g') ? &gpax : &lpax;
                if (h->typeflag == 'x')
                    memset(&lpax, 0, sizeof lpax);
                if (tmp.has_path) {
                    size_t k = 0;
                    while (tmp.path[k] != '\0' && k + 1 < sizeof dst->path) {
                        dst->path[k] = tmp.path[k];
                        k++;
                    }
                    dst->path[k] = '\0';
                    dst->has_path = dst->path[0] != '\0';
                }
                if (tmp.has_linkpath) {
                    size_t k = 0;
                    while (tmp.linkpath[k] != '\0' &&
                           k + 1 < sizeof dst->linkpath) {
                        dst->linkpath[k] = tmp.linkpath[k];
                        k++;
                    }
                    dst->linkpath[k] = '\0';
                    dst->has_linkpath = 1;
                }
                if (tmp.has_size) {
                    dst->size = tmp.size;
                    dst->has_size = 1;
                }
                if (tmp.has_mtime) {
                    dst->mtime = tmp.mtime;
                    dst->has_mtime = 1;
                }
            }
            off = data_off + hpadded;
            continue;
        }
        if (h->typeflag == 'L' || h->typeflag == 'K') {
            size_t k = 0;
            const char *src = (const char *)(base + data_off);
            if (h->typeflag == 'L') {
                while (k < hsize && k + 1 < sizeof lpax.path) {
                    lpax.path[k] = src[k];
                    k++;
                }
                lpax.path[k] = '\0';
                lpax.has_path = lpax.path[0] != '\0';
            } else {
                while (k < hsize && k + 1 < sizeof lpax.linkpath) {
                    lpax.linkpath[k] = src[k];
                    k++;
                }
                lpax.linkpath[k] = '\0';
                lpax.has_linkpath = 1;
            }
            off = data_off + hpadded;
            continue;
        }

        /* Effective name, link target and size: local pax > global pax >
         * ustar header.  The real size drives both the bytes kept and the
         * offset of the next header. */
        char hdr_name[INITRD_NAME_MAX];
        char hdr_link[INITRD_NAME_MAX];
        entry_name(h, hdr_name, sizeof hdr_name);
        size_t hl = 0;
        while (hl < sizeof h->linkname && h->linkname[hl] &&
               hl + 1 < sizeof hdr_link) {
            hdr_link[hl] = h->linkname[hl];
            hl++;
        }
        hdr_link[hl] = '\0';
        char eff_name[WC_PAX_PATH_MAX];
        char eff_link[WC_PAX_LINK_MAX];
        unsigned long long size = wc_pax_resolve(&lpax, &gpax, hdr_name, hdr_link,
                                       eff_name, sizeof eff_name,
                                       eff_link, sizeof eff_link, hsize);
        char name[INITRD_NAME_MAX];
        normalize_entry_name(eff_name, name, sizeof name);

        if (size > module_bytes - data_off) {
            serial_write("initrd: entry runs past the module, stopping\n");
            break;
        }

        /* Only regular files are addressable; directories, symlinks and
         * other metadata entries still have to be stepped over to reach the
         * next one. */
        if (h->typeflag == '0' || h->typeflag == '\0') {
            if (file_count == INITRD_MAX_FILES) {
                serial_write("initrd: file table full, ignoring the rest\n");
                break;
            }
            struct initrd_file *f = &files[file_count];
            size_t n = 0;
            while (name[n] != '\0' && n + 1 < sizeof f->name) {
                f->name[n] = name[n];
                n++;
            }
            f->name[n] = '\0';
            if (f->name[0] != '\0') {
                f->data = base + data_off;
                f->size = size;
                uint64_t mt = 0;
                if (lpax.has_mtime)
                    mt = lpax.mtime;
                else if (gpax.has_mtime)
                    mt = gpax.mtime;
                else if (parse_octal(h->mtime, sizeof h->mtime, &mt) != 0)
                    mt = 0;
                f->mtime = mt;
                uint64_t md = 0, ud = 0, gd = 0;
                if (parse_octal(h->mode, sizeof h->mode, &md) != 0) md = 0;
                if (parse_octal(h->uid, sizeof h->uid, &ud) != 0) ud = 0;
                if (parse_octal(h->gid, sizeof h->gid, &gd) != 0) gd = 0;
                f->mode = (uint32_t)md;
                f->uid = (uint32_t)ud;
                f->gid = (uint32_t)gd;
                file_count++;
            }
        }
        (void)eff_link;
        memset(&lpax, 0, sizeof lpax);

        const uint64_t padded =
            (size + TAR_BLOCK - 1) & ~(uint64_t)(TAR_BLOCK - 1);
        if (padded > module_bytes - data_off)
            break;
        off = data_off + padded;
    }

    if (file_count == 0)
        return -1;

    initrd_index_build();
    return 0;
}

/* Fichiers de l'archive masques a chaud (desinstallation reelle d'une appli
 * /bin). La liste est vide au demarrage ; settings_load reapplique les entrees
 * de /uninstalled.ini, donc le masquage survit au redemarrage. */
#define INITRD_HIDDEN_MAX 64
static char hidden_names[INITRD_HIDDEN_MAX][64];
static unsigned hidden_count;

static const char *hidden_norm(const char *path)
{
    if (path == NULL) return NULL;
    while (path[0] == '/') path++;
    return path;
}

int initrd_hidden(const char *path)
{
    const char *p = hidden_norm(path);
    if (p == NULL) return 0;
    for (unsigned i = 0; i < hidden_count; i++)
        if (strcmp(hidden_names[i], p) == 0) return 1;
    return 0;
}

void initrd_hide(const char *path)
{
    const char *p = hidden_norm(path);
    if (p == NULL || p[0] == '\0' || initrd_hidden(p)) return;
    if (hidden_count >= INITRD_HIDDEN_MAX) return;
    unsigned i = 0;
    for (; p[i] && i < 63; i++) hidden_names[hidden_count][i] = p[i];
    hidden_names[hidden_count][i] = '\0';
    hidden_count++;
}

unsigned initrd_count(void)
{
    return file_count > hidden_count ? file_count - hidden_count : 0;
}

const struct initrd_file *initrd_at(unsigned index)
{
    for (unsigned i = 0; i < file_count; i++) {
        if (initrd_hidden(files[i].name)) continue;
        if (index == 0) return &files[i];
        index--;
    }
    return NULL;
}

const struct initrd_file *initrd_find(const char *path)
{
    if (path == NULL || files == NULL)
        return NULL;
    if (path[0] == '/')
        path++;
    if (initrd_hidden(path))
        return NULL;

    if (file_count > 0) {
        uint32_t h = path_hash(path) & (INITRD_HASH_SIZE - 1);
        for (unsigned probe = 0; probe < INITRD_HASH_SIZE; probe++) {
            uint16_t slot = initrd_hash[h];
            if (slot == 0)
                return NULL;
            unsigned i = (unsigned)slot - 1;
            if (strcmp(files[i].name, path) == 0)
                return &files[i];
            h = (h + 1) & (INITRD_HASH_SIZE - 1);
        }
        return NULL;
    }

    for (unsigned i = 0; i < file_count; i++)
        if (strcmp(files[i].name, path) == 0)
            return &files[i];

    return NULL;
}

/* Boot self-test for the kernel-side pax reader (0.1.791): path, linkpath,
 * size above 8 GiB, local-over-global-over-header precedence and a GNU
 * base-256 size field.  Returns 0 when every check passes. */
int initrd_pax_selftest(void)
{
    static const char payload[] =
        "9 path=x\n"
        "19 size=8589934593\n"
        "16 linkpath=tgt\n";
    struct wc_pax_fields f;
    int n = wc_pax_parse(payload, (int)sizeof payload - 1, &f);
    if (n != 3 || !f.has_path || f.path[0] != 'x' || f.path[1] != '\0')
        return 1;
    if (!f.has_size || f.size != 8589934593ULL)
        return 2;
    if (!f.has_linkpath || f.linkpath[0] != 't' ||
        f.linkpath[1] != 'g' || f.linkpath[2] != 't' || f.linkpath[3] != '\0')
        return 3;

    struct wc_pax_fields local, global;
    memset(&local, 0, sizeof local);
    memset(&global, 0, sizeof global);
    local.path[0] = 'l'; local.path[1] = '\0'; local.has_path = 1;
    global.path[0] = 'g'; global.path[1] = '\0'; global.has_path = 1;
    global.size = 4294967296ULL;
    global.has_size = 1;
    local.size = 8589934593ULL;
    local.has_size = 1;
    char name[16], link[16];
    unsigned long long sz = wc_pax_resolve(&local, &global, "h", "hl",
                                           name, sizeof name, link,
                                           sizeof link, 5);
    if (name[0] != 'l' || name[1] != '\0' || sz != 8589934593ULL)
        return 4;
    memset(&local, 0, sizeof local);
    sz = wc_pax_resolve(&local, &global, "h", "hl", name, sizeof name,
                        link, sizeof link, 5);
    if (name[0] != 'g' || name[1] != '\0' || sz != 4294967296ULL ||
        link[0] != 'h' || link[1] != 'l' || link[2] != '\0')
        return 5;
    sz = wc_pax_resolve(NULL, NULL, "hdr", "lnk", name, sizeof name,
                        link, sizeof link, 7);
    if (name[0] != 'h' || name[2] != 'r' || name[3] != '\0' ||
        link[0] != 'l' || link[2] != 'k' || link[3] != '\0' || sz != 7)
        return 6;

    char bin[12];
    memset(bin, 0, sizeof bin);
    bin[0] = (char)0x80;
    bin[7] = 0x02;
    bin[11] = 0x01;
    unsigned long long bv = 0;
    if (wc_tar_size_parse(bin, (int)sizeof bin, &bv) != 0 ||
        bv != 0x200000001ULL)
        return 7;
    if (wc_tar_size_parse("00000000123", 11, &bv) != 0 || bv != 0123ULL)
        return 8;
    return 0;
}

const char *initrd_module_path(void)
{
    return module_path;
}

uint64_t initrd_module_size(void)
{
    return module_bytes;
}

/* The installer payload is the extra Limine module boot():/boot/install.img.
 * Return its raw bytes and size; 0 / NULL when the live ISO has no payload
 * (for example when the installer runs from an installed disk). */
const uint8_t *initrd_install_image(uint64_t *size_out)
{
    if (size_out != NULL)
        *size_out = 0;
    if (module_request.response == NULL)
        return NULL;
    for (uint64_t i = 0; i < module_request.response->module_count; i++) {
        const struct limine_file *mod = module_request.response->modules[i];
        if (mod == NULL || mod->address == NULL || mod->path == NULL)
            continue;
        const char *p = mod->path;
        const char *tail = "install.img";
        size_t tl = 11;
        size_t pl = 0;
        while (p[pl] != '\0') pl++;
        if (pl < tl)
            continue;
        int same = 1;
        for (size_t k = 0; k < tl; k++)
            if (p[pl - tl + k] != tail[k]) { same = 0; break; }
        if (!same)
            continue;
        if (size_out != NULL)
            *size_out = mod->size;
        return (const uint8_t *)mod->address;
    }
    return NULL;
}

int initrd_has_module(const char *suffix)
{
    if (suffix == NULL || module_request.response == NULL)
        return 0;
    size_t tl = 0;
    while (suffix[tl] != '\0') tl++;
    for (uint64_t i = 0; i < module_request.response->module_count; i++) {
        const struct limine_file *mod = module_request.response->modules[i];
        if (mod == NULL || mod->path == NULL)
            continue;
        const char *p = mod->path;
        size_t pl = 0;
        while (p[pl] != '\0') pl++;
        if (pl < tl)
            continue;
        int same = 1;
        for (size_t k = 0; k < tl; k++)
            if (p[pl - tl + k] != suffix[k]) { same = 0; break; }
        if (same)
            return 1;
    }
    return 0;
}

const uint8_t *initrd_module_find(const char *suffix, uint64_t *size_out)
{
    if (size_out != NULL)
        *size_out = 0;
    if (module_request.response == NULL)
        return NULL;
    size_t tl = 0;
    while (suffix[tl] != '\0') tl++;
    for (uint64_t i = 0; i < module_request.response->module_count; i++) {
        const struct limine_file *mod = module_request.response->modules[i];
        if (mod == NULL || mod->address == NULL || mod->path == NULL)
            continue;
        const char *p = mod->path;
        size_t pl = 0;
        while (p[pl] != '\0') pl++;
        if (pl < tl)
            continue;
        int same = 1;
        for (size_t k = 0; k < tl; k++)
            if (p[pl - tl + k] != suffix[k]) { same = 0; break; }
        if (!same)
            continue;
        if (size_out != NULL)
            *size_out = mod->size;
        return (const uint8_t *)mod->address;
    }
    return NULL;
}
