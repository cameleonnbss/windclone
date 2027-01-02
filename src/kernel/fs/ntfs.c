/* WindClone — NTFS en lecture seule.
 *
 * Boot sector -> MFT ($DATA runs de record 0) -> enregistrements FILE avec
 * fixup USA, attributs $STANDARD_INFORMATION, $FILE_NAME, $DATA,
 * $INDEX_ROOT et $INDEX_ALLOCATION (blocs INDX des gros repertoires). Les
 * donnees resident et non resident (runlist) sont lues, les noms UTF-16 sont
 * convertis en UTF-8, les dates FILETIME en secondes Unix. Aucune ecriture
 * n'est acceptee.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "ntfs.h"
#include "ata.h"
#include "kmalloc.h"

#define NTFS_ATTR_SI      0x10u
#define NTFS_ATTR_NAME    0x30u
#define NTFS_ATTR_DATA    0x80u
#define NTFS_ATTR_IROOT   0x90u
#define NTFS_ATTR_IALLOC  0xA0u
#define NTFS_ATTR_END     0xFFFFFFFFu

struct nrun { uint64_t vcn; uint64_t len; uint64_t lcn; int sparse; };

struct ntfs_fs {
    int slot;
    uint32_t start;
    uint32_t sectors;
    uint32_t bps;
    uint32_t spc;
    uint32_t cluster;
    uint64_t total_clusters;
    uint64_t mft_lcn;
    uint32_t rec_size;
    struct nrun mft_runs[32];
    int mft_run_n;
    int used;
};

static struct ntfs_fs nfs[NTFS_DEV_MAX];

static int rec_lookup_child(struct ntfs_fs *fs, uint64_t dir_rec,
                            const char *name, uint64_t *child);

static uint16_t ld16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t ld32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t ld64(const uint8_t *p)
{
    return (uint64_t)ld32(p) | ((uint64_t)ld32(p + 4) << 32);
}

static int nread(struct ntfs_fs *fs, uint64_t off, uint32_t len, void *buf)
{
    if (off + len > (uint64_t)fs->sectors * 512ULL)
        return -1;
    uint8_t *dst = (uint8_t *)buf;
    uint64_t pos = (uint64_t)fs->start * 512ULL + off;
    uint32_t done = 0;
    uint8_t sec[512];
    while (done < len) {
        uint32_t insec = (uint32_t)(pos & 511u);
        if (insec == 0 && len - done >= 512) {
            uint32_t ns = (len - done) / 512u;
            if (ns > 8) ns = 8;
            if (ata_dev_read(fs->slot, (uint32_t)(pos / 512u), (uint8_t)ns,
                             dst + done) != 0)
                return -1;
            done += ns * 512u;
            pos += (uint64_t)ns * 512u;
            continue;
        }
        uint32_t chunk = 512u - insec;
        if (chunk > len - done) chunk = len - done;
        if (ata_dev_read(fs->slot, (uint32_t)(pos / 512u), 1, sec) != 0)
            return -1;
        for (uint32_t i = 0; i < chunk; i++)
            dst[done + i] = sec[insec + i];
        done += chunk;
        pos += chunk;
    }
    return 0;
}

static int decode_runs(struct nrun *out, int max, const uint8_t *runs,
                       uint32_t runs_len, uint32_t cluster)
{
    int n = 0;
    uint64_t vcn = 0;
    int64_t lcn = 0;
    uint32_t pos = 0;
    while (pos < runs_len && runs[pos] != 0 && n < max) {
        uint8_t hdr = runs[pos++];
        int lsz = hdr & 0x0F;
        int osz = (hdr >> 4) & 0x0F;
        if (lsz == 0 || lsz > 8 || osz > 8 || pos + lsz + osz > runs_len)
            break;
        uint64_t len = 0;
        for (int i = 0; i < lsz; i++)
            len |= (uint64_t)runs[pos + i] << (8 * i);
        pos += lsz;
        if (osz == 0) {
            out[n].vcn = vcn;
            out[n].len = len;
            out[n].lcn = 0;
            out[n].sparse = 1;
            n++;
            vcn += len;
            continue;
        }
        int64_t delta = 0;
        for (int i = 0; i < osz; i++)
            delta |= (int64_t)runs[pos + i] << (8 * i);
        if (osz < 8 && (runs[pos + osz - 1] & 0x80))
            delta |= ~((int64_t)1 << (8 * osz - 1));
        pos += osz;
        lcn += delta;
        if (lcn < 0) break;
        out[n].vcn = vcn;
        out[n].len = len;
        out[n].lcn = (uint64_t)lcn;
        out[n].sparse = 0;
        n++;
        vcn += len;
    }
    (void)cluster;
    return n;
}

static int attr_next(const uint8_t *rec, uint32_t rec_size, uint32_t *off,
                     uint32_t *type, uint32_t *len, const uint8_t **attr)
{
    uint32_t o = *off;
    if (o + 8 > rec_size) return 0;
    uint32_t t = ld32(rec + o);
    if (t == NTFS_ATTR_END) return 0;
    uint32_t l = ld32(rec + o + 4);
    if (l < 16 || o + l > rec_size) return 0;
    *type = t;
    *len = l;
    *attr = rec + o;
    *off = o + l;
    return 1;
}

static const uint8_t *attr_value(const uint8_t *rec, const uint8_t *a,
                                 uint32_t rec_size, uint32_t *vlen,
                                 int *non_res, const uint8_t **runs,
                                 uint32_t *runs_len, uint64_t *real_size)
{
    (void)rec;
    if (vlen) *vlen = 0;
    if (non_res) *non_res = 0;
    if (runs) *runs = 0;
    if (runs_len) *runs_len = 0;
    if (real_size) *real_size = 0;
    int nr = a[8] ? 1 : 0;
    if (non_res) *non_res = nr;
    if (!nr) {
        uint32_t vl = ld32(a + 16);
        uint16_t vo = ld16(a + 20);
        if ((uint32_t)vo + vl > rec_size) return 0;
        if (vlen) *vlen = vl;
        return a + vo;
    }
    uint16_t ro = ld16(a + 32);
    if (runs) *runs = a + ro;
    if (runs_len) *runs_len = ld32(a + 4) - ro;
    if (real_size) *real_size = ld64(a + 48);
    return 0;
}

static int mft_cluster(struct ntfs_fs *fs, uint64_t vcn, uint64_t *lcn,
                       int *sparse)
{
    if (fs->mft_run_n == 0) {
        *lcn = fs->mft_lcn + vcn;
        *sparse = 0;
        return 0;
    }
    for (int i = 0; i < fs->mft_run_n; i++) {
        if (vcn >= fs->mft_runs[i].vcn &&
            vcn < fs->mft_runs[i].vcn + fs->mft_runs[i].len) {
            if (fs->mft_runs[i].sparse) { *sparse = 1; *lcn = 0; }
            else {
                *sparse = 0;
                *lcn = fs->mft_runs[i].lcn + (vcn - fs->mft_runs[i].vcn);
            }
            return 0;
        }
    }
    return -1;
}

static int read_mft(struct ntfs_fs *fs, uint64_t recno, uint8_t *out)
{
    uint64_t byte_off = recno * fs->rec_size;
    uint32_t done = 0;
    while (done < fs->rec_size) {
        uint64_t pos = byte_off + done;
        uint64_t vcn = pos / fs->cluster;
        uint64_t in_cl = pos % fs->cluster;
        uint64_t lcn = 0;
        int sparse = 0;
        if (mft_cluster(fs, vcn, &lcn, &sparse) != 0) return -1;
        uint32_t chunk = fs->cluster - (uint32_t)in_cl;
        if (chunk > fs->rec_size - done) chunk = fs->rec_size - done;
        if (sparse) {
            for (uint32_t i = 0; i < chunk; i++) out[done + i] = 0;
        } else {
            if (nread(fs, lcn * fs->cluster + in_cl, chunk, out + done) != 0)
                return -1;
        }
        done += chunk;
    }
    if (out[0] != 'F' || out[1] != 'I' || out[2] != 'L' || out[3] != 'E')
        return -1;
    uint16_t usa_off = ld16(out + 4);
    uint16_t usa_cnt = ld16(out + 6);
    if ((uint32_t)usa_off + (uint32_t)usa_cnt * 2 > fs->rec_size || usa_cnt == 0)
        return -1;
    uint32_t sectors = fs->rec_size / 512;
    for (uint32_t i = 0; i < sectors && i + 1 < (uint32_t)usa_cnt; i++) {
        uint16_t fix = ld16(out + usa_off + (i + 1) * 2);
        out[(i + 1) * 512 - 2] = (uint8_t)(fix & 0xFF);
        out[(i + 1) * 512 - 1] = (uint8_t)(fix >> 8);
    }
    return 0;
}

static int load_mft_runs(struct ntfs_fs *fs)
{
    uint8_t rec[1024];
    if (fs->rec_size > sizeof rec) return -1;
    fs->mft_run_n = 0;
    if (nread(fs, fs->mft_lcn * fs->cluster, fs->rec_size, rec) != 0)
        return -1;
    if (rec[0] != 'F' || rec[1] != 'I' || rec[2] != 'L' || rec[3] != 'E')
        return -1;
    uint16_t usa_off = ld16(rec + 4), usa_cnt = ld16(rec + 6);
    if ((uint32_t)usa_off + (uint32_t)usa_cnt * 2 <= fs->rec_size) {
        for (uint32_t i = 0; i < fs->rec_size / 512 && i + 1 < (uint32_t)usa_cnt; i++) {
            uint16_t fix = ld16(rec + usa_off + (i + 1) * 2);
            rec[(i + 1) * 512 - 2] = (uint8_t)fix;
            rec[(i + 1) * 512 - 1] = (uint8_t)(fix >> 8);
        }
    }
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    while (attr_next(rec, fs->rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_DATA || a[9] != 0) continue;
        if (!a[8]) break;
        const uint8_t *runs; uint32_t runs_len;
        uint16_t ro = ld16(a + 32);
        if (ro < len) runs = a + ro; else break;
        runs_len = len - ro;
        fs->mft_run_n = decode_runs(fs->mft_runs, 32, runs, runs_len,
                                    fs->cluster);
        break;
    }
    return 0;
}

static uint32_t ftime_unix(uint64_t ft)
{
    uint64_t sec = ft / 10000000ULL;
    if (sec < 11644473600ULL) return 0;
    sec -= 11644473600ULL;
    if (sec > 0xFFFFFFFFULL) sec = 0xFFFFFFFFULL;
    return (uint32_t)sec;
}

static uint32_t utf16_to_utf8(const uint8_t *src, uint32_t chars, char *dst,
                              uint32_t cap)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < chars && n + 1 < cap; i++) {
        uint16_t c = ld16(src + i * 2);
        if (c < 0x80) {
            dst[n++] = (char)c;
        } else if (c < 0x800 && n + 2 < cap) {
            dst[n++] = (char)(0xC0 | (c >> 6));
            dst[n++] = (char)(0x80 | (c & 0x3F));
        } else if (n + 3 < cap) {
            dst[n++] = (char)(0xE0 | (c >> 12));
            dst[n++] = (char)(0x80 | ((c >> 6) & 0x3F));
            dst[n++] = (char)(0x80 | (c & 0x3F));
        }
    }
    dst[n] = '\0';
    return n;
}

/* Extrait le meilleur $FILE_NAME (namespace Win32/POSIX, pas le 8.3). */
static int rec_file_name(const uint8_t *rec, uint32_t rec_size, char *name,
                         uint32_t cap, uint64_t *parent, uint64_t *size,
                         int *is_dir, uint32_t *mtime, uint32_t *ctime,
                         uint32_t *atime, uint32_t *out_flags)
{
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    int best = -1, best_score = -1;
    const uint8_t *best_val = 0;
    uint32_t best_vlen = 0;
    while (attr_next(rec, rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_NAME) continue;
        uint32_t vlen = 0; int nr = 0;
        const uint8_t *val = attr_value(rec, a, rec_size, &vlen, &nr, 0, 0, 0);
        if (val == 0 || vlen < 66) continue;
        uint8_t nlen = val[64];
        uint8_t ns = val[65];
        if (66u + (uint32_t)nlen * 2u > vlen) continue;
        int score = nlen * 4;
        if (ns == 1 || ns == 3 || ns == 0) score += 1000;
        if (score > best_score) {
            best_score = score;
            best = 1;
            best_val = val;
            best_vlen = vlen;
        }
    }
    (void)best_vlen;
    if (!best) return -1;
    uint64_t p = ld64(best_val + 0) & 0x0000FFFFFFFFFFFFULL;
    if (parent) *parent = p;
    if (size) *size = ld64(best_val + 48);
    if (is_dir) *is_dir = (ld32(best_val + 56) & 0x10000000u) ? 1 : 0;
    if (mtime) *mtime = ftime_unix(ld64(best_val + 16));
    if (ctime) *ctime = ftime_unix(ld64(best_val + 8));
    if (atime) *atime = ftime_unix(ld64(best_val + 24));
    uint8_t nlen = best_val[64];
    utf16_to_utf8(best_val + 66, nlen, name, cap);
    if (out_flags) *out_flags = ld32(best_val + 56);
    return 0;
}

static int rec_std_info(const uint8_t *rec, uint32_t rec_size,
                        uint32_t *mtime, uint32_t *ctime, uint32_t *atime)
{
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    while (attr_next(rec, rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_SI) continue;
        uint32_t vlen = 0; int nr = 0;
        const uint8_t *val = attr_value(rec, a, rec_size, &vlen, &nr, 0, 0, 0);
        if (val == 0 || vlen < 40) return -1;
        if (ctime) *ctime = ftime_unix(ld64(val + 0));
        if (mtime) *mtime = ftime_unix(ld64(val + 8));
        if (atime) *atime = ftime_unix(ld64(val + 16));
        return 0;
    }
    return -1;
}

static int rec_data_info(const uint8_t *rec, uint32_t rec_size, int *non_res,
                         const uint8_t **runs, uint32_t *runs_len,
                         uint64_t *real_size, const uint8_t **resident,
                         uint32_t *resident_len)
{
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    int found = 0;
    while (attr_next(rec, rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_DATA || a[9] != 0) continue;
        int nr = 0;
        const uint8_t *val = attr_value(rec, a, rec_size, resident_len, &nr,
                                        runs, runs_len, real_size);
        if (non_res) *non_res = nr;
        if (resident) *resident = val;
        found = 1;
        break;
    }
    return found ? 0 : -1;
}

int ntfs_lookup(void *handle, const char *rel, uint64_t *rec_out)
{
    struct ntfs_fs *fs = (struct ntfs_fs *)handle;
    if (fs == 0 || !fs->used || rec_out == 0) return -1;
    uint64_t rec = 5;                     /* repertoire racine standard */
    const char *p = rel;
    while (*p == '/') p++;
    while (*p) {
        char tok[256];
        int n = 0;
        while (*p && *p != '/' && n < 255) tok[n++] = *p++;
        tok[n] = '\0';
        while (*p == '/') p++;
        if (n == 0) continue;
        uint64_t child = 0;
        if (rec_lookup_child(fs, rec, tok, &child) != 0) return -1;
        rec = child;
    }
    *rec_out = rec;
    return 0;
}

int ntfs_stat_rec(void *handle, uint64_t recno, struct ntfs_stat *st)
{
    struct ntfs_fs *fs = (struct ntfs_fs *)handle;
    uint8_t rec[1024];
    if (fs == 0 || !fs->used || st == 0) return -1;
    if (read_mft(fs, recno, rec) != 0) return -1;
    char name[256];
    uint64_t parent = 0, fsize = 0;
    int is_dir = 0;
    uint32_t mt = 0, ct = 0, at = 0, flags = 0;
    if (rec_file_name(rec, fs->rec_size, name, sizeof name, &parent, &fsize,
                      &is_dir, &mt, &ct, &at, &flags) != 0)
        return -1;
    uint32_t smt = mt, sct = ct, sat = at;
    if (rec_std_info(rec, fs->rec_size, &smt, &sct, &sat) == 0) {
        if (smt) mt = smt;
        if (sct) ct = sct;
        if (sat) at = sat;
    }
    int nr = 0; const uint8_t *runs = 0; uint32_t runs_len = 0;
    uint64_t rsize = 0; const uint8_t *resident = 0; uint32_t rlen = 0;
    uint64_t size = fsize;
    if (rec_data_info(rec, fs->rec_size, &nr, &runs, &runs_len, &rsize,
                      &resident, &rlen) == 0) {
        if (nr) size = rsize;
        else size = resident ? rlen : 0;
    }
    st->rec = recno;
    st->size = is_dir ? 0 : size;
    st->mtime = mt;
    st->ctime = ct;
    st->atime = at;
    st->is_dir = is_dir;
    return 0;
}

static int read_runs(struct ntfs_fs *fs, const struct nrun *runs, int n,
                     uint64_t off, uint8_t *dst, uint64_t len, uint64_t real)
{
    if (off >= real) return 0;
    if (len > real - off) len = real - off;
    uint64_t done = 0;
    while (done < len) {
        uint64_t pos = off + done;
        uint64_t vcn = pos / fs->cluster;
        uint32_t in_cl = (uint32_t)(pos % fs->cluster);
        uint64_t lcn = 0;
        int sparse = 1;
        for (int i = 0; i < n; i++) {
            if (vcn >= runs[i].vcn && vcn < runs[i].vcn + runs[i].len) {
                sparse = runs[i].sparse;
                lcn = runs[i].lcn + (vcn - runs[i].vcn);
                break;
            }
        }
        uint32_t take = fs->cluster - in_cl;
        if (take > len - done) take = (uint32_t)(len - done);
        if (sparse) {
            for (uint32_t i = 0; i < take; i++) dst[done + i] = 0;
        } else if (nread(fs, lcn * fs->cluster + in_cl, take, dst + done) != 0) {
            return -1;
        }
        done += take;
    }
    return (int)done;
}

struct ntfs_idx {
    struct ntfs_fs *fs;
    const uint8_t *runs;
    uint32_t runs_len;
    uint64_t rsize;
    uint32_t idx_size;
    uint64_t seen_vcn[32];
    int nseen;
};

typedef int (*idx_cb)(const uint8_t *key, uint64_t ref, void *arg);

static int idx_get_ialloc(struct ntfs_fs *fs, const uint8_t *rec,
                          const uint8_t **runs, uint32_t *runs_len,
                          uint64_t *rsize)
{
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    while (attr_next(rec, fs->rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_IALLOC) continue;
        int nr = 0;
        attr_value(rec, a, fs->rec_size, 0, &nr, runs, runs_len, rsize);
        return (nr && *runs) ? 0 : -1;
    }
    return -1;
}

static int idx_read_block(struct ntfs_idx *ix, uint64_t vcn, uint8_t *out)
{
    struct nrun rl[64];
    int n = decode_runs(rl, 64, ix->runs, ix->runs_len, ix->fs->cluster);
    uint64_t off = vcn * ix->fs->cluster;
    if (ix->idx_size < 512 || ix->idx_size > ix->fs->cluster) return -1;
    if (off >= ix->rsize) return -1;
    if (read_runs(ix->fs, rl, n, off, out, ix->idx_size, ix->rsize) < 0)
        return -1;
    if (out[0] != 'I' || out[1] != 'N' || out[2] != 'D' || out[3] != 'X')
        return -1;
    uint16_t usa_off = ld16(out + 4), usa_cnt = ld16(out + 6);
    if ((uint32_t)usa_off + (uint32_t)usa_cnt * 2 > ix->idx_size || usa_cnt == 0)
        return -1;
    uint32_t sectors = ix->idx_size / 512;
    for (uint32_t i = 0; i < sectors && i + 1 < (uint32_t)usa_cnt; i++) {
        uint16_t fix = ld16(out + usa_off + (i + 1) * 2);
        out[(i + 1) * 512 - 2] = (uint8_t)(fix & 0xFF);
        out[(i + 1) * 512 - 1] = (uint8_t)(fix >> 8);
    }
    return 0;
}

static int idx_walk_node(struct ntfs_idx *ix, const uint8_t *buf,
                         uint32_t node_off, uint32_t buf_len, int depth,
                         idx_cb cb, void *arg)
{
    uint32_t eoff = ld32(buf + node_off);
    uint32_t esize = ld32(buf + node_off + 4);
    uint32_t p = node_off + eoff;
    uint32_t end = p + esize;
    if (end > buf_len) end = buf_len;
    if (p < node_off) return 0;
    while (p + 16 <= end) {
        uint64_t ref = ld64(buf + p) & 0x0000FFFFFFFFFFFFULL;
        uint16_t elen = ld16(buf + p + 8);
        uint16_t klen = ld16(buf + p + 10);
        uint16_t flags = ld16(buf + p + 12);
        if (elen < 16 || p + elen > end) break;
        if ((flags & 1) && ix->runs && depth < 4 && elen >= 24) {
            uint64_t vcn = ld64(buf + p + elen - 8);
            int seen = 0;
            for (int i = 0; i < ix->nseen; i++)
                if (ix->seen_vcn[i] == vcn) seen = 1;
            if (!seen && ix->nseen < 32) {
                ix->seen_vcn[ix->nseen++] = vcn;
                uint8_t *blk = (uint8_t *)kmalloc(ix->idx_size);
                if (blk) {
                    int r = -1;
                    if (idx_read_block(ix, vcn, blk) == 0)
                        r = idx_walk_node(ix, blk, 24, ix->idx_size,
                                          depth + 1, cb, arg);
                    kfree(blk);
                    if (r != 0) return r;
                }
            }
        }
        if (flags & 2) break;
        if (klen >= 66 && p + 16 + 66 <= end) {
            const uint8_t *key = buf + p + 16;
            if (66u + (uint32_t)key[64] * 2u <= klen) {
                int r = cb(key, ref, arg);
                if (r != 0) return r;
            }
        }
        p += elen;
    }
    return 0;
}

static int idx_walk_dir(struct ntfs_fs *fs, uint64_t dir_rec, idx_cb cb,
                        void *arg)
{
    uint8_t rec[1024];
    if (read_mft(fs, dir_rec, rec) != 0) return -1;
    uint32_t off = ld16(rec + 20), type, len;
    const uint8_t *a;
    while (attr_next(rec, fs->rec_size, &off, &type, &len, &a)) {
        if (type != NTFS_ATTR_IROOT) continue;
        uint32_t vlen = 0; int nr = 0;
        const uint8_t *val = attr_value(rec, a, fs->rec_size, &vlen, &nr,
                                        0, 0, 0);
        if (val == 0 || vlen < 32) return -1;
        struct ntfs_idx ix;
        for (size_t i = 0; i < sizeof ix; i++) ((uint8_t *)&ix)[i] = 0;
        ix.fs = fs;
        ix.idx_size = ld32(val + 8);
        if (ix.idx_size < 512 || ix.idx_size > fs->cluster)
            ix.idx_size = fs->cluster;
        if (idx_get_ialloc(fs, rec, &ix.runs, &ix.runs_len, &ix.rsize) != 0)
            ix.runs = 0;
        idx_walk_node(&ix, val, 16, vlen, 0, cb, arg);
        return 0;
    }
    return -1;
}

struct name_match { const char *name; uint64_t child; int found; };

static int lookup_cb(const uint8_t *key, uint64_t ref, void *arg)
{
    struct name_match *m = (struct name_match *)arg;
    char nm[256];
    utf16_to_utf8(key + 66, key[64], nm, sizeof nm);
    for (uint32_t i = 0;; i++) {
        char ca = nm[i], cb = m->name[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        if (ca == '\0') break;
    }
    m->found = 1;
    m->child = ref;
    return 1;
}

static int rec_lookup_child(struct ntfs_fs *fs, uint64_t dir_rec,
                            const char *name, uint64_t *child)
{
    struct name_match m;
    m.name = name;
    m.child = 0;
    m.found = 0;
    if (idx_walk_dir(fs, dir_rec, lookup_cb, &m) != 0) return -1;
    if (!m.found) return -1;
    *child = m.child;
    return 0;
}

int64_t ntfs_read_rec(void *handle, uint64_t recno, uint64_t off, void *buf,
                      uint64_t len)
{
    struct ntfs_fs *fs = (struct ntfs_fs *)handle;
    uint8_t rec[1024];
    if (fs == 0 || !fs->used || buf == 0) return -1;
    if (read_mft(fs, recno, rec) != 0) return -1;
    int nr = 0; const uint8_t *runs = 0; uint32_t runs_len = 0;
    uint64_t rsize = 0; const uint8_t *resident = 0; uint32_t rlen = 0;
    if (rec_data_info(rec, fs->rec_size, &nr, &runs, &runs_len, &rsize,
                      &resident, &rlen) != 0)
        return 0;
    if (!nr) {
        if (off >= rlen) return 0;
        if (len > rlen - off) len = rlen - off;
        uint8_t *d = (uint8_t *)buf;
        for (uint64_t i = 0; i < len; i++) d[i] = resident[off + i];
        return (int64_t)len;
    }
    struct nrun rl[64];
    int n = decode_runs(rl, 64, runs, runs_len, fs->cluster);
    return read_runs(fs, rl, n, off, (uint8_t *)buf, len, rsize);
}

struct readdir_arg {
    uint32_t want;
    uint32_t seen;
    char *name;
    uint32_t cap;
    uint64_t child;
    int is_dir;
    uint64_t size;
    int found;
};

static int readdir_cb(const uint8_t *key, uint64_t ref, void *arg)
{
    struct readdir_arg *r = (struct readdir_arg *)arg;
    if (r->seen != r->want) {
        r->seen++;
        return 0;
    }
    r->child = ref;
    r->is_dir = (ld32(key + 56) & 0x10000000u) ? 1 : 0;
    r->size = ld64(key + 48);
    utf16_to_utf8(key + 66, key[64], r->name, r->cap);
    r->found = 1;
    return 1;
}

int ntfs_readdir_rec(void *handle, uint64_t dir_rec, uint32_t index,
                     char *name, uint32_t cap, uint64_t *child_rec,
                     int *is_dir, uint64_t *size)
{
    struct ntfs_fs *fs = (struct ntfs_fs *)handle;
    if (fs == 0 || !fs->used || name == 0) return -1;
    struct readdir_arg r;
    r.want = index;
    r.seen = 0;
    r.name = name;
    r.cap = cap;
    r.child = 0;
    r.is_dir = 0;
    r.size = 0;
    r.found = 0;
    if (idx_walk_dir(fs, dir_rec, readdir_cb, &r) != 0 || !r.found)
        return -1;
    if (child_rec) *child_rec = r.child;
    if (is_dir) *is_dir = r.is_dir;
    if (size) *size = r.size;
    return 0;
}

void *ntfsdev_mount(int slot, uint32_t start, uint32_t sectors)
{
    int h = -1;
    for (int i = 0; i < NTFS_DEV_MAX; i++)
        if (!nfs[i].used) { h = i; break; }
    if (h < 0) return 0;
    struct ntfs_fs *fs = &nfs[h];
    for (size_t i = 0; i < sizeof *fs; i++) ((uint8_t *)fs)[i] = 0;
    fs->slot = slot;
    fs->start = start;
    fs->sectors = sectors;
    uint8_t boot[512];
    if (nread(fs, 0, 512, boot) != 0) return 0;
    if (boot[3] != 'N' || boot[4] != 'T' || boot[5] != 'F' || boot[6] != 'S')
        return 0;
    fs->bps = ld16(boot + 11);
    fs->spc = boot[13];
    if (fs->bps != 512 || fs->spc == 0 || (fs->spc & (fs->spc - 1)) != 0)
        return 0;
    fs->cluster = fs->bps * fs->spc;
    fs->total_clusters = ld64(boot + 40) / fs->spc;
    fs->mft_lcn = ld64(boot + 48);
    int8_t cpr = (int8_t)boot[64];
    fs->rec_size = cpr < 0 ? (uint32_t)(1u << (-cpr)) : (uint32_t)cpr * fs->cluster;
    if (fs->rec_size < 512 || fs->rec_size > 1024)
        return 0;
    fs->used = 1;
    load_mft_runs(fs);
    return fs;
}

void ntfsdev_umount(void *handle)
{
    struct ntfs_fs *fs = (struct ntfs_fs *)handle;
    if (fs != 0) fs->used = 0;
}
