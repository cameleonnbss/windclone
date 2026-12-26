/* WindClone — création et extraction d'archives ZIP.
 * Le VFS du noyau est plat : un dossier est un préfixe de noms. On collecte
 * donc les enfants par préfixe, on écrit un ZIP valide, et on recrée les
 * dossiers parents avec vfs_mkdir() à l'extraction. Les données sont stockées
 * en blocs DEFLATE « stored » (méthode 8) relus par inflate_decode(..., 2). */
#include <stdint.h>
#include <stddef.h>
#include "ziptools.h"
#include "vfs.h"
#include "wcabi.h"
#include "string.h"
#include "serial.h"
#include "inflate.h"

#define ZT_MAX_ENTRIES 128
#define ZT_MAX_FILE    65536
#define ZT_MAX_ZIP     (320 * 1024)
#define ZT_PATH_MAX    128
#define ZT_NAME_MAX    112

struct zt_entry {
    char full[ZT_PATH_MAX];
    char name[ZT_NAME_MAX];
    unsigned size;
};

static struct zt_entry zt_ent[ZT_MAX_ENTRIES];
static int zt_n;
static uint8_t zt_file[ZT_MAX_FILE + 16];
static uint8_t zt_comp[ZT_MAX_FILE + 64];
static uint8_t zt_zip[ZT_MAX_ZIP];
static uint8_t zt_out[ZT_MAX_FILE + 16];
static char zt_zip_path[ZT_PATH_MAX];
static char zt_dest[ZT_PATH_MAX];

static void zt_copy(char *d, int cap, const char *s)
{
    int i = 0;
    if (!s) s = "";
    while (s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int zt_len(const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

/* Normalise un chemin VFS : slash initial retiré, '\' -> '/', slash final retiré. */
static void zt_norm(const char *in, char *out, int cap)
{
    int o = 0, i = 0;
    if (!in) { out[0] = '\0'; return; }
    while (in[i] == '/' || in[i] == '\\') i++;
    /* Préfixe C: éventuel -> on l'ignore, le VFS est sans lettre. */
    if (((in[i] >= 'A' && in[i] <= 'Z') || (in[i] >= 'a' && in[i] <= 'z')) &&
        in[i + 1] == ':' && (in[i + 2] == '/' || in[i + 2] == '\\'))
        i += 3;
    while (in[i] && o < cap - 1) {
        char c = in[i++];
        if (c == '\\') c = '/';
        if (c == '/' && o > 0 && out[o - 1] == '/') continue;
        out[o++] = c;
    }
    while (o > 1 && out[o - 1] == '/') o--;
    out[o] = '\0';
}

static const char *zt_base(const char *p)
{
    const char *b = p;
    for (const char *q = p; *q; q++) if (*q == '/') b = q + 1;
    return b;
}

static uint32_t zt_crc32(const uint8_t *d, unsigned n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1)));
    }
    return ~c;
}

static void zt_w16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void zt_w32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t zt_r32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static unsigned zt_r16(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int zt_read_file(const char *path, uint8_t *buf, unsigned *outn)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    unsigned n = 0;
    for (;;) {
        if (n > ZT_MAX_FILE) { vfs_close((int)fd); return -1; }
        if (n == ZT_MAX_FILE) break;
        int64_t r = vfs_read((int)fd, buf + n, (uint64_t)(ZT_MAX_FILE - n));
        if (r < 0) { vfs_close((int)fd); return -1; }
        if (r == 0) break;
        n += (unsigned)r;
    }
    vfs_close((int)fd);
    *outn = n;
    return 0;
}

/* Déflate brut avec blocs stockés (RFC 1951) : un bloc final de 0 à 65535
 * octets, ou plusieurs blocs de 65535 octets. */
static int zt_deflate_stored(const uint8_t *in, unsigned n, uint8_t *out, int cap)
{
    int o = 0;
    unsigned off = 0;
    do {
        unsigned chunk = n - off;
        if (chunk > 65535u) chunk = 65535u;
        int final = (off + chunk >= n);
        if (o + (int)chunk + 5 > cap) return -1;
        out[o++] = final ? 0x01 : 0x00;   /* BFINAL + BTYPE=00 */
        zt_w16(out + o, chunk); o += 2;
        zt_w16(out + o, (unsigned)(~chunk & 0xFFFF)); o += 2;
        for (unsigned i = 0; i < chunk; i++) out[o++] = in[off + i];
        off += chunk;
    } while (off < n);
    return o;
}

static int zt_is_dir(const char *path)
{
    if (vfs_isdir(path) == 1) return 1;
    int pl = zt_len(path);
    if (pl == 0) return 1;
    for (uint64_t i = 0;; i++) {
        struct wc_dirent de;
        if (vfs_dirent(i, &de) < 0) break;
        if (de.namelen > (uint64_t)pl && strncmp(de.name, path, (size_t)pl) == 0 &&
            de.name[pl] == '/')
            return 1;
    }
    return 0;
}

int ziptools_compress(const char *src_path, const char *zip_path)
{
    char src[ZT_PATH_MAX], dst[ZT_PATH_MAX];
    zt_norm(src_path, src, (int)sizeof src);
    zt_norm(zip_path, dst, (int)sizeof dst);
    if (src[0] == '\0' || dst[0] == '\0') return -1;

    zt_n = 0;
    unsigned total = 0;
    if (zt_is_dir(src)) {
        int sl = zt_len(src);
        const char *base = zt_base(src);
        int bl = zt_len(base);
        for (uint64_t i = 0;; i++) {
            struct wc_dirent de;
            if (vfs_dirent(i, &de) < 0) break;
            if (de.namelen <= (uint64_t)sl + 1) continue;
            if (strncmp(de.name, src, (size_t)sl) != 0) continue;
            if (de.name[sl] != '/') continue;
            if (de.flags & WC_ENTRY_DIR) continue;
            if (de.size == 0 && vfs_isdir(de.name) == 1) continue;
            if (zt_n >= ZT_MAX_ENTRIES) {
                serial_write("explorer: zip too many entries\n");
                return -1;
            }
            struct zt_entry *e = &zt_ent[zt_n];
            zt_copy(e->full, (int)sizeof e->full, de.name);
            int o = 0;
            for (int k = 0; k < bl && o < ZT_NAME_MAX - 1; k++) e->name[o++] = base[k];
            if (o < ZT_NAME_MAX - 1) e->name[o++] = '/';
            const char *sub = de.name + sl + 1;
            for (int k = 0; sub[k] && o < ZT_NAME_MAX - 1; k++) {
                char c = sub[k];
                e->name[o++] = (c == '\\') ? '/' : c;
            }
            e->name[o] = '\0';
            e->size = (unsigned)de.size;
            total += e->size;
            zt_n++;
        }
    } else {
        if (zt_n < ZT_MAX_ENTRIES) {
            struct zt_entry *e = &zt_ent[zt_n];
            zt_copy(e->full, (int)sizeof e->full, src);
            zt_copy(e->name, (int)sizeof e->name, zt_base(src));
            int64_t fd = vfs_open(src);
            if (fd < 0) {
                serial_write("explorer: zip cannot open ");
                serial_write(src);
                serial_write("\n");
                return -1;
            }
            e->size = (unsigned)vfs_size((int)fd);
            vfs_close((int)fd);
            total += e->size;
            zt_n++;
        }
    }
    if (zt_n == 0) {
        serial_write("explorer: zip nothing to compress ");
        serial_write(src);
        serial_write("\n");
        return -1;
    }

    serial_write("explorer: zip compress ");
    serial_write(src);
    serial_write(" -> ");
    serial_write(dst);
    serial_write(" files=");
    serial_write_dec((uint64_t)zt_n);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)total);
    serial_write("\n");

    static uint32_t crcs[ZT_MAX_ENTRIES];
    static uint32_t coffs[ZT_MAX_ENTRIES];
    static uint32_t csizes[ZT_MAX_ENTRIES];
    static uint32_t usize[ZT_MAX_ENTRIES];
    int zo = 0;
    unsigned done_bytes = 0;
    for (int i = 0; i < zt_n; i++) {
        unsigned n = 0;
        if (zt_read_file(zt_ent[i].full, zt_file, &n) != 0) {
            serial_write("explorer: zip read failed ");
            serial_write(zt_ent[i].full);
            serial_write("\n");
            return -1;
        }
        uint32_t crc = zt_crc32(zt_file, n);
        int cl = zt_deflate_stored(zt_file, n, zt_comp, (int)sizeof zt_comp);
        if (cl < 0) return -1;
        int nl = zt_len(zt_ent[i].name);
        if (zo + 30 + nl + cl > ZT_MAX_ZIP) {
            serial_write("explorer: zip too big\n");
            return -1;
        }
        coffs[i] = (uint32_t)zo;
        csizes[i] = (uint32_t)cl;
        usize[i] = (uint32_t)n;
        crcs[i] = crc;
        uint8_t *h = zt_zip + zo;
        zt_w32(h + 0, 0x04034b50u);
        zt_w16(h + 4, 20);
        zt_w16(h + 6, 0);
        zt_w16(h + 8, 8);
        zt_w16(h + 10, 0);
        zt_w16(h + 12, 0);
        zt_w32(h + 14, crc);
        zt_w32(h + 18, (uint32_t)cl);
        zt_w32(h + 22, (uint32_t)n);
        zt_w16(h + 26, (unsigned)nl);
        zt_w16(h + 28, 0);
        zo += 30;
        for (int k = 0; k < nl; k++) zt_zip[zo++] = (uint8_t)zt_ent[i].name[k];
        for (int k = 0; k < cl; k++) zt_zip[zo++] = zt_comp[k];
        done_bytes += n;
        serial_write("explorer: zip progress ");
        serial_write_dec((uint64_t)(i + 1));
        serial_write("/");
        serial_write_dec((uint64_t)zt_n);
        serial_write(" ");
        serial_write(zt_ent[i].name);
        serial_write("\n");
    }
    uint32_t cd_off = (uint32_t)zo;
    for (int i = 0; i < zt_n; i++) {
        int nl = zt_len(zt_ent[i].name);
        if (zo + 46 + nl + 22 > ZT_MAX_ZIP) {
            serial_write("explorer: zip too big\n");
            return -1;
        }
        uint8_t *h = zt_zip + zo;
        zt_w32(h + 0, 0x02014b50u);
        zt_w16(h + 4, 20);
        zt_w16(h + 6, 20);
        zt_w16(h + 8, 0);
        zt_w16(h + 10, 8);
        zt_w16(h + 12, 0);
        zt_w16(h + 14, 0);
        zt_w32(h + 16, crcs[i]);
        zt_w32(h + 20, csizes[i]);
        zt_w32(h + 24, usize[i]);
        zt_w16(h + 28, (unsigned)nl);
        zt_w16(h + 30, 0);
        zt_w16(h + 32, 0);
        zt_w16(h + 34, 0);
        zt_w16(h + 36, 0);
        zt_w32(h + 38, 0);
        zt_w32(h + 42, coffs[i]);
        zo += 46;
        for (int k = 0; k < nl; k++) zt_zip[zo++] = (uint8_t)zt_ent[i].name[k];
    }
    uint32_t cd_size = (uint32_t)zo - cd_off;
    uint8_t *e = zt_zip + zo;
    zt_w32(e + 0, 0x06054b50u);
    zt_w16(e + 4, 0);
    zt_w16(e + 6, 0);
    zt_w16(e + 8, (unsigned)zt_n);
    zt_w16(e + 10, (unsigned)zt_n);
    zt_w32(e + 12, cd_size);
    zt_w32(e + 16, cd_off);
    zt_w16(e + 20, 0);
    zo += 22;

    int64_t fd = vfs_open_flags(dst, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        serial_write("explorer: zip cannot write ");
        serial_write(dst);
        serial_write("\n");
        return -1;
    }
    int64_t wr = 0;
    while (wr < zo) {
        int64_t r = vfs_write((int)fd, zt_zip + wr, (uint64_t)(zo - wr));
        if (r <= 0) break;
        wr += r;
    }
    vfs_close((int)fd);
    if (wr != zo) {
        serial_write("explorer: zip write failed ");
        serial_write(dst);
        serial_write("\n");
        return -1;
    }
    serial_write("explorer: compressed ");
    serial_write(dst);
    serial_write(" files=");
    serial_write_dec((uint64_t)zt_n);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)done_bytes);
    serial_write("\n");
    return 0;
}

static int zt_name_safe(const char *name, int nlen)
{
    if (nlen <= 0 || nlen >= ZT_NAME_MAX) return 0;
    if (name[0] == '/' || name[0] == '\\') return 0;
    if (nlen >= 2 && name[1] == ':') return 0;
    int i = 0;
    while (i < nlen) {
        int j = i;
        while (j < nlen && name[j] != '/' && name[j] != '\\') j++;
        if (j - i == 0) return 0;
        if (j - i == 2 && name[i] == '.' && name[i + 1] == '.') return 0;
        i = j + 1;
    }
    return 1;
}

static int zt_load_zip(const char *zip_path, int *outlen)
{
    char zp[ZT_PATH_MAX];
    zt_norm(zip_path, zp, (int)sizeof zp);
    zt_copy(zt_zip_path, (int)sizeof zt_zip_path, zp);
    int64_t fd = vfs_open(zp);
    if (fd < 0) return -1;
    int n = 0;
    for (;;) {
        if (n >= ZT_MAX_ZIP) { vfs_close((int)fd); return -1; }
        int64_t r = vfs_read((int)fd, zt_zip + n, (uint64_t)(ZT_MAX_ZIP - n));
        if (r < 0) { vfs_close((int)fd); return -1; }
        if (r == 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    if (n < 22 || zt_r32(zt_zip) != 0x04034b50u) return -1;
    *outlen = n;
    return 0;
}

/* Parcourt les entrées locales et remplit le chemin de sortie. Retourne 1 si
 * l'entrée est un fichier valide, 0 si dossier/fin, -1 si corrupt/refusé. */
struct zt_parse {
    int off;
    int n;
    int method;
    unsigned comp;
    unsigned uncomp;
    uint32_t crc;
    const uint8_t *data;
    char name[ZT_NAME_MAX];
    int nlen;
};

static int zt_next(struct zt_parse *p)
{
    if (p->off + 30 > p->n) return 0;
    const uint8_t *h = zt_zip + p->off;
    if (zt_r32(h) != 0x04034b50u) return 0;
    unsigned flags = zt_r16(h + 6);
    p->method = (int)zt_r16(h + 8);
    p->crc = zt_r32(h + 14);
    p->comp = zt_r32(h + 18);
    p->uncomp = zt_r32(h + 22);
    int nl = (int)zt_r16(h + 26);
    int el = (int)zt_r16(h + 28);
    if (flags & 0x08) return -1;
    if (nl <= 0 || nl >= ZT_NAME_MAX) return -1;
    if (p->off + 30 + nl + el + (int)p->comp > p->n) return -1;
    if (p->off + 30 + nl > p->n) return -1;
    for (int i = 0; i < nl; i++) {
        char c = (char)h[30 + i];
        p->name[i] = (c == '\\') ? '/' : c;
    }
    p->name[nl] = '\0';
    p->nlen = nl;
    p->data = h + 30 + nl + el;
    if (p->method != 0 && p->method != 8) return -1;
    if (p->uncomp > ZT_MAX_FILE) return -1;
    return 1;
}

/* Avance après l'entrée courante en relisant les tailles depuis l'en-tête. */
static void zt_skip(struct zt_parse *p)
{
    const uint8_t *h = zt_zip + p->off;
    int nl = (int)zt_r16(h + 26);
    int el = (int)zt_r16(h + 28);
    unsigned comp = zt_r32(h + 18);
    p->off += 30 + nl + el + (int)comp;
}

static void zt_mkdirs(const char *path)
{
    char tmp[ZT_PATH_MAX];
    zt_copy(tmp, (int)sizeof tmp, path);
    for (int i = 1; tmp[i]; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            if (tmp[0] && vfs_isdir(tmp) != 1) vfs_mkdir(tmp);
            tmp[i] = '/';
        }
    }
    if (tmp[0] && vfs_isdir(tmp) != 1) vfs_mkdir(tmp);
}

int ziptools_conflict(const char *zip_path, const char *dest_dir,
                      char *out, int outcap)
{
    int zlen = 0;
    if (zt_load_zip(zip_path, &zlen) != 0) return 0;
    char dest[ZT_PATH_MAX];
    zt_norm(dest_dir, dest, (int)sizeof dest);
    struct zt_parse p;
    memset(&p, 0, sizeof p);
    p.off = 0; p.n = zlen;
    for (;;) {
        int r = zt_next(&p);
        if (r <= 0) break;
        if (!zt_name_safe(p.name, p.nlen)) break;
        if (p.name[p.nlen - 1] != '/') {
            char path[ZT_PATH_MAX * 2];
            int o = 0;
            for (int i = 0; dest[i] && o < (int)sizeof path - 2; i++) path[o++] = dest[i];
            if (o > 0) path[o++] = '/';
            for (int i = 0; i < p.nlen && o < (int)sizeof path - 1; i++) path[o++] = p.name[i];
            path[o] = '\0';
            for (int i = 0; i < o; i++) if (path[i] == '\\') path[i] = '/';
            if (vfs_exists(path)) {
                if (out && outcap > 0) zt_copy(out, outcap, path);
                return 1;
            }
        }
        zt_skip(&p);
    }
    return 0;
}

int ziptools_extract(const char *zip_path, const char *dest_dir,
                     int conflict_policy, int *out_cancelled)
{
    if (out_cancelled) *out_cancelled = 0;
    int zlen = 0;
    if (zt_load_zip(zip_path, &zlen) != 0) {
        serial_write("explorer: zip bad archive ");
        serial_write(zip_path);
        serial_write("\n");
        return -1;
    }
    char dest[ZT_PATH_MAX];
    zt_norm(dest_dir, dest, (int)sizeof dest);
    if (dest[0] == '\0') return -1;
    if (vfs_isdir(dest) != 1) vfs_mkdir(dest);
    zt_copy(zt_dest, (int)sizeof zt_dest, dest);

    struct zt_parse p;
    memset(&p, 0, sizeof p);
    p.off = 0; p.n = zlen;
    unsigned files = 0, bytes = 0;
    int cancel = 0;
    for (;;) {
        int r = zt_next(&p);
        if (r == 0) break;
        if (r < 0) {
            serial_write("explorer: zip corrupt entry\n");
            return -1;
        }
        if (!zt_name_safe(p.name, p.nlen)) {
            serial_write("explorer: zip refused entry ");
            serial_write(p.name);
            serial_write("\n");
            zt_skip(&p);
            continue;
        }
        if (p.name[p.nlen - 1] == '/') {
            char dpath[ZT_PATH_MAX * 2];
            int o = 0;
            for (int i = 0; dest[i] && o < (int)sizeof dpath - 2; i++) dpath[o++] = dest[i];
            dpath[o++] = '/';
            for (int i = 0; i < p.nlen && o < (int)sizeof dpath - 1; i++) dpath[o++] = p.name[i];
            dpath[o] = '\0';
            zt_mkdirs(dpath);
            zt_skip(&p);
            continue;
        }
        char path[ZT_PATH_MAX * 2];
        int o = 0;
        for (int i = 0; dest[i] && o < (int)sizeof path - 2; i++) path[o++] = dest[i];
        if (o > 0) path[o++] = '/';
        for (int i = 0; i < p.nlen && o < (int)sizeof path - 1; i++) path[o++] = p.name[i];
        path[o] = '\0';
        for (int i = 0; i < o; i++) if (path[i] == '\\') path[i] = '/';
        /* Crée les dossiers parents. */
        {
            char dirs[ZT_PATH_MAX * 2];
            zt_copy(dirs, (int)sizeof dirs, path);
            for (int i = 1; dirs[i]; i++) {
                if (dirs[i] == '/') {
                    dirs[i] = '\0';
                    if (dirs[0] && vfs_isdir(dirs) != 1) vfs_mkdir(dirs);
                    dirs[i] = '/';
                }
            }
        }
        if (vfs_exists(path)) {
            serial_write("explorer: zip conflict ");
            serial_write(path);
            serial_write("\n");
            if (conflict_policy == 2) {
                serial_write("explorer: zip conflict cancel\n");
                if (out_cancelled) *out_cancelled = 1;
                cancel = 1;
                break;
            }
            if (conflict_policy == 1) {
                serial_write("explorer: zip conflict keep\n");
                zt_skip(&p);
                continue;
            }
            serial_write("explorer: zip conflict replace\n");
        }
        unsigned outn = 0;
        if (p.method == 0) {
            if (p.comp > ZT_MAX_FILE) return -1;
            for (unsigned i = 0; i < p.comp; i++) zt_out[i] = p.data[i];
            outn = p.comp;
        } else if (p.comp == 0) {
            outn = 0;
        } else {
            int got = 0;
            int ir = inflate_decode(p.data, (int)p.comp, 2, zt_out, ZT_MAX_FILE, &got);
            if (ir != 0) {
                serial_write("explorer: zip inflate failed ");
                serial_write(p.name);
                serial_write("\n");
                return -1;
            }
            outn = (unsigned)got;
        }
        if (outn > ZT_MAX_FILE || zt_crc32(zt_out, outn) != p.crc) {
            serial_write("explorer: zip crc failed ");
            serial_write(p.name);
            serial_write("\n");
            return -1;
        }
        int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
        if (fd < 0) {
            serial_write("explorer: zip cannot write ");
            serial_write(path);
            serial_write("\n");
            return -1;
        }
        int64_t wr = 0;
        while (wr < outn) {
            int64_t w = vfs_write((int)fd, zt_out + wr, (uint64_t)(outn - wr));
            if (w <= 0) break;
            wr += w;
        }
        vfs_close((int)fd);
        if (wr != outn) return -1;
        serial_write("explorer: zip entry ");
        serial_write(p.name);
        serial_write(" ");
        serial_write_dec((uint64_t)outn);
        serial_write("\n");
        files++;
        bytes += outn;
        zt_skip(&p);
    }
    if (cancel) return 0;
    serial_write("explorer: extracted ");
    serial_write(zip_path);
    serial_write(" -> ");
    serial_write(dest);
    serial_write(" files=");
    serial_write_dec((uint64_t)files);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)bytes);
    serial_write("\n");
    return 0;
}
