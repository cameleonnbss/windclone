/* WindClone — real vector font engine for the page renderer (included in
 * browser_gfx.c before the text section).
 *
 * Reads TrueType (glyf/loca/cmap format 4 and 12/hmtx) files, both the free
 * faces shipped in the initrd under /usr/share/fonts/windclone/ and the
 * TTF/WOFF files fetched for CSS @font-face (WOFF tables are inflated with
 * inflate.h into a plain sfnt image).  Glyphs are flattened to polygon edges
 * (integer 16.16 fixed point, no floating point) and filled with 4x vertical
 * supersampling and exact horizontal coverage, then cached in an mmap arena.
 * Bold/italic are real faces for Crimson Text (serif) and synthetic
 * double-strike/shear for the other families. */
#define GF_FONT_ARENA   (16u * 1024u * 1024u)
#define GF_CACHE_OFF    (9u * 1024u * 1024u)
#define GF_BITMAP_OFF   (GF_CACHE_OFF + 64u * 1024u)
#define GF_BITMAP_CAP   (GF_FONT_ARENA - GF_BITMAP_OFF)

#define GF_FAM_SANS     0
#define GF_FAM_SERIF    1
#define GF_FAM_MONO     2
#define GF_FAM_DYN      3     /* + @font-face slot 0..7 */
#define GF_DYN_MAX      8

#define GF_FACE_SANS    0
#define GF_FACE_SERIF   1
#define GF_FACE_SERIF_B 2
#define GF_FACE_SERIF_I 3
#define GF_FACE_MONO    4
#define GF_FACE_DYN     5     /* + slot */
#define GF_FACE_MAX     (GF_FACE_DYN + GF_DYN_MAX)

#define GF_FCODE_MAX    160
#define GF_GCACHE_N     2048
#define GF_PT_MAX       512
#define GF_CONT_MAX     64
#define GF_EDGE_MAX     1024
#define GF_CROSS_MAX    256
#define GF_BITMAP_WMAX  160

static const char *const gf_builtin_paths[5] = {
    "/usr/share/fonts/windclone/selawk.ttf",
    "/usr/share/fonts/windclone/CrimsonText-Regular.ttf",
    "/usr/share/fonts/windclone/CrimsonText-Bold.ttf",
    "/usr/share/fonts/windclone/CrimsonText-Italic.ttf",
    "/usr/share/fonts/windclone/JetBrainsMono-Regular.ttf",
};

struct gf_face {
    const uint8_t *data;
    uint32_t len;
    uint8_t loaded, bad;
    uint32_t units, nglyphs, asc, desc, locfmt, num_hmetrics;
    const uint8_t *cmap, *cmap_end;
    int cmap_fmt;
    const uint8_t *loca, *glyf, *hmtx;
    uint32_t loca_len, glyf_len, hmtx_len;
};
static struct gf_face gf_faces[GF_FACE_MAX];
static uint8_t gf_dyn_ready[GF_DYN_MAX];

static uint8_t *gf_farena;
static int gf_farena_tried, gf_farena_ok;
static uint32_t gf_fdata_used;

struct gf_fcode { uint8_t used, family, px; };
static struct gf_fcode gf_ftab[GF_FCODE_MAX];
static int gf_ftab_n;

struct gf_gcache {
    uint32_t cp, off;
    uint8_t face, px, w, h, used;
    int16_t ox, oy;
    uint16_t adv;
};
static struct gf_gcache *gf_gc;
static uint32_t gf_gc_pool;
static int gf_gc_used;

struct gf_tglyph {
    const uint8_t *alpha;
    int w, h, ox, oy, adv;
};

static uint32_t gf_rd16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}
static int32_t gf_rd16s(const uint8_t *p)
{
    return (int32_t)(int16_t)gf_rd16(p);
}
static uint32_t gf_rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void gf_bfill(uint8_t *p, uint32_t n, uint8_t v)
{
    for (uint32_t i = 0; i < n; i++) p[i] = v;
}
static int gf_floor16(int32_t v)
{
    return v >= 0 ? (int)(v >> 16) : -(int)(((-(int64_t)v) + 65535) >> 16);
}
static int gf_ceil16(int32_t v)
{
    return v >= 0 ? (int)(((int64_t)v + 65535) >> 16) : -(int)((-(int64_t)v) >> 16);
}
static int32_t gf_iabs(int32_t v) { return v < 0 ? -v : v; }

static void gf_log_line(const char *pre, const char *path)
{
    char b[200];
    int n = 0;
    while (pre && *pre && n < 120) b[n++] = *pre++;
    while (path && *path && n < 198) b[n++] = *path++;
    b[n++] = '\n';
    wc_write(STDOUT_FILENO, b, (unsigned)n);
}

static int gf_arena_init(void)
{
    if (gf_farena_tried) return gf_farena_ok;
    gf_farena_tried = 1;
    void *p = wc_mmap(0, GF_FONT_ARENA, WC_PROT_READ | WC_PROT_WRITE,
                      WC_MAP_PRIVATE | WC_MAP_ANONYMOUS, -1, 0);
    if (p == 0 || p == WC_MAP_FAILED || (long)p < 0) {
        gf_log_line("browser: police memoire mmap impossible", "");
        return 0;
    }
    gf_farena = (uint8_t *)p;
    gf_gc = (struct gf_gcache *)(void *)(gf_farena + GF_CACHE_OFF);
    gf_bfill((uint8_t *)gf_gc, (uint32_t)(GF_GCACHE_N * sizeof *gf_gc), 0);
    gf_gc_pool = 0;
    gf_farena_ok = 1;
    return 1;
}

static uint8_t *gf_fdata_take(uint32_t n)
{
    if (!gf_arena_init()) return 0;
    uint32_t off = (gf_fdata_used + 15u) & ~15u;
    if (n == 0 || off > GF_CACHE_OFF || n > GF_CACHE_OFF - off) return 0;
    gf_fdata_used = off + n;
    return gf_farena + off;
}

/* --- sfnt table lookup and header parsing ----------------------------- */
static const uint8_t *gf_sfnt_table(const uint8_t *d, uint32_t len,
                                    const char tag[4], uint32_t *tlen)
{
    if (len < 12) return 0;
    uint32_t n = gf_rd16(d + 4);
    if (n > 128) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *r = d + 12 + i * 16;
        if ((uint32_t)(r + 16 - d) > len) break;
        if (r[0] == (uint8_t)tag[0] && r[1] == (uint8_t)tag[1] &&
            r[2] == (uint8_t)tag[2] && r[3] == (uint8_t)tag[3]) {
            uint32_t off = gf_rd32(r + 8), l = gf_rd32(r + 12);
            if (off > len || l > len - off) return 0;
            if (tlen) *tlen = l;
            return d + off;
        }
    }
    return 0;
}

static int gf_face_parse(int fi, const uint8_t *d, uint32_t len)
{
    struct gf_face *f = &gf_faces[fi];
    f->data = d;
    f->len = len;
    f->loaded = 1;
    f->bad = 1;
    if (len < 12 || !d) return 0;
    uint32_t magic = gf_rd32(d);
    if (magic != 0x00010000u && magic != 0x74727565u) /* 1.0 or 'true' */
        return 0;
    uint32_t head_len = 0, maxp_len = 0, hhea_len = 0;
    const uint8_t *head = gf_sfnt_table(d, len, "head", &head_len);
    const uint8_t *maxp = gf_sfnt_table(d, len, "maxp", &maxp_len);
    const uint8_t *hhea = gf_sfnt_table(d, len, "hhea", &hhea_len);
    uint32_t cmap_len = 0;
    const uint8_t *cmap = gf_sfnt_table(d, len, "cmap", &cmap_len);
    uint32_t hmtx_len = 0, loca_len = 0, glyf_len = 0;
    f->hmtx = gf_sfnt_table(d, len, "hmtx", &hmtx_len);
    f->loca = gf_sfnt_table(d, len, "loca", &loca_len);
    f->glyf = gf_sfnt_table(d, len, "glyf", &glyf_len);
    if (!head || head_len < 54 || !maxp || maxp_len < 6 || !hhea || hhea_len < 36 ||
        !f->hmtx || !f->loca || !f->glyf || !cmap || cmap_len < 4)
        return 0;
    f->units = gf_rd16(head + 18);
    f->locfmt = gf_rd16(head + 50) ? 1u : 0u;
    if (f->locfmt > 1) return 0;
    f->asc = gf_rd16s(hhea + 4) > 0 ? (uint32_t)gf_rd16s(hhea + 4) : 760u;
    f->desc = gf_rd16s(hhea + 6) < 0 ? (uint32_t)(-gf_rd16s(hhea + 6)) : 240u;
    f->nglyphs = gf_rd16(maxp + 4);
    f->num_hmetrics = gf_rd16(hhea + 34);
    if (f->units < 16 || f->units > 16384 || f->nglyphs == 0 || f->nglyphs > 65535 ||
        f->num_hmetrics == 0 || f->num_hmetrics > f->nglyphs ||
        hmtx_len < f->num_hmetrics * 4u ||
        loca_len < (f->nglyphs + 1u) * (f->locfmt ? 4u : 2u))
        return 0;
    f->hmtx_len = hmtx_len;
    f->loca_len = loca_len;
    f->glyf_len = glyf_len;
    f->cmap_end = cmap + cmap_len;

    /* Pick a Unicode cmap: format 12 preferred, else format 4. */
    uint32_t nt = gf_rd16(cmap + 2);
    if (nt > 64) return 0;
    const uint8_t *best4 = 0, *best12 = 0;
    for (uint32_t i = 0; i < nt; i++) {
        const uint8_t *r = cmap + 4 + i * 8;
        if (r + 8 > f->cmap_end) break;
        uint32_t pid = gf_rd16(r), eid = gf_rd16(r + 2), off = gf_rd32(r + 4);
        if (off + 4 > cmap_len) continue;
        const uint8_t *sub = cmap + off;
        uint32_t fmt = gf_rd16(sub);
        int unicode = pid == 0 || (pid == 3 && (eid == 1 || eid == 10));
        if (!unicode) continue;
        if (fmt == 12) {
            if (sub + 16 <= f->cmap_end && gf_rd32(sub + 4) <= (uint32_t)(f->cmap_end - sub)) {
                if (!best12 || (pid == 3 && eid == 10)) best12 = sub;
            }
        } else if (fmt == 4) {
            if (sub + 14 <= f->cmap_end) {
                if (!best4 || (pid == 3 && eid == 1)) best4 = sub;
            }
        }
    }
    if (best12) { f->cmap = best12; f->cmap_fmt = 12; }
    else if (best4) { f->cmap = best4; f->cmap_fmt = 4; }
    else return 0;
    f->bad = 0;
    return 1;
}

static int gf_face_ensure(int fi)
{
    if (fi < 0 || fi >= GF_FACE_MAX) return 0;
    struct gf_face *f = &gf_faces[fi];
    if (f->loaded) return !f->bad;
    f->loaded = 1;
    f->bad = 1;
    if (fi >= GF_FACE_DYN) {
        /* Dynamic faces are filled by gf_dyn_register(). */
        return 0;
    }
    if (!gf_arena_init()) return 0;
    long fd = wc_open(gf_builtin_paths[fi]);
    if (fd < 0) { gf_log_line("browser: police illisible ", gf_builtin_paths[fi]); return 0; }
    uint32_t off = (gf_fdata_used + 15u) & ~15u;
    if (off >= GF_CACHE_OFF) { wc_close(fd); return 0; }
    uint8_t *dst = gf_farena + off;
    uint32_t cap = GF_CACHE_OFF - off;
    uint32_t n = 0;
    /* The kernel's read() checks that every page of the destination is
     * present (user_ptr_ok), and this arena is demand-paged: store a zero
     * into each 4 KiB chunk first so the page is mapped, then read (read()
     * moves at most one page per call). */
    while (n + 4096 <= cap) {
        for (uint32_t z = 0; z < 4096; z++) dst[n + z] = 0;
        long got = wc_read(fd, dst + n, 4096);
        if (got <= 0) break;
        n += (uint32_t)got;
        if (got < 4096) break;
    }
    wc_close(fd);
    if (n < 64) { gf_log_line("browser: police vide ", gf_builtin_paths[fi]); return 0; }
    gf_fdata_used = off + ((n + 15u) & ~15u);
    if (!gf_face_parse(fi, dst, n)) {
        gf_log_line("browser: police invalide ", gf_builtin_paths[fi]);
        return 0;
    }
    return 1;
}

/* Rebuild a WOFF 1.0 file as a plain sfnt image inside the font arena. */
static int gf_woff_to_sfnt(const uint8_t *w, uint32_t len, const uint8_t **out,
                           uint32_t *outlen)
{
    if (len < 44 || gf_rd32(w) != 0x774F4646u) return 0; /* 'wOFF' */
    uint32_t flavor = gf_rd32(w + 4);
    uint32_t nt = gf_rd16(w + 12);
    if (nt == 0 || nt > 128) return 0;
    if (flavor != 0x00010000u && flavor != 0x74727565u) return 0;
    if (44u + nt * 20u > len) return 0;
    uint32_t total = 12u + nt * 16u;
    for (uint32_t i = 0; i < nt; i++) {
        const uint8_t *r = w + 44 + i * 20;
        uint32_t orig = gf_rd32(r + 12);
        if (orig > 8u * 1024u * 1024u) return 0;
        total += (orig + 3u) & ~3u;
        if (total > GF_CACHE_OFF) return 0;
    }
    uint8_t *d = gf_fdata_take(total);
    if (!d) return 0;
    gf_bfill(d, total, 0);
    d[0] = (uint8_t)(flavor >> 24); d[1] = (uint8_t)(flavor >> 16);
    d[2] = (uint8_t)(flavor >> 8); d[3] = (uint8_t)flavor;
    d[4] = (uint8_t)(nt >> 8); d[5] = (uint8_t)nt;
    uint32_t pos = 12u + nt * 16u;
    for (uint32_t i = 0; i < nt; i++) {
        const uint8_t *r = w + 44 + i * 20;
        uint32_t comp = gf_rd32(r + 8), orig = gf_rd32(r + 12), off = gf_rd32(r + 4);
        if (off > len || comp > len - off || orig > 8u * 1024u * 1024u) return 0;
        if (orig == 0) continue;
        uint8_t *rec = d + 12 + i * 16;
        for (int k = 0; k < 4; k++) rec[k] = r[k];
        rec[8] = (uint8_t)(pos >> 24); rec[9] = (uint8_t)(pos >> 16);
        rec[10] = (uint8_t)(pos >> 8); rec[11] = (uint8_t)pos;
        rec[12] = (uint8_t)(orig >> 24); rec[13] = (uint8_t)(orig >> 16);
        rec[14] = (uint8_t)(orig >> 8); rec[15] = (uint8_t)orig;
        uint8_t *dst = d + pos;
        if (comp < orig) {
            /* WOFF tables are zlib streams; inflate_bytes() takes raw DEFLATE,
             * so skip the 2-byte zlib header and the 4-byte Adler-32. */
            if (comp < 6 || (w[off] & 0x0F) != 8) return 0;
            uint8_t *z = gf_fdata_take(comp);
            if (!z) return 0;
            for (uint32_t k = 0; k < comp; k++) z[k] = w[off + k];
            unsigned long produced = 0;
            int err = inflate_bytes(z + 2, comp - 6, dst, orig, &produced);
            if (err != 0 || produced != orig) return 0;
        } else {
            if (orig != comp) return 0;
            for (uint32_t k = 0; k < orig; k++) dst[k] = w[off + k];
        }
        pos += (orig + 3u) & ~3u;
    }
    *out = d;
    *outlen = total;
    return 1;
}

/* Register fetched @font-face data (kind: 1 ttf/otf, 2 otf, 3 woff, 4 woff2). */
static int gf_dyn_register(int slot, const uint8_t *data, unsigned long len, int kind)
{
    if (slot < 0 || slot >= GF_DYN_MAX || !data || len < 12) return 0;
    if (kind != 1 && kind != 3) return 0;   /* TTF and WOFF are decoded */
    if (!gf_arena_init()) return 0;
    int fi = GF_FACE_DYN + slot;
    struct gf_face *f = &gf_faces[fi];
    f->loaded = 1;
    f->bad = 1;
    const uint8_t *sfnt = 0;
    uint32_t slen = 0;
    if (kind == 1) {
        uint8_t *d = gf_fdata_take((uint32_t)len);
        if (!d) return 0;
        for (unsigned long k = 0; k < len; k++) d[k] = data[k];
        sfnt = d;
        slen = (uint32_t)len;
    } else {
        if (!gf_woff_to_sfnt(data, (uint32_t)len, &sfnt, &slen)) return 0;
    }
    int ok = gf_face_parse(fi, sfnt, slen);
    gf_dyn_ready[slot] = (uint8_t)(ok ? 1 : 0);
    return ok;
}

static int gf_family_available(int family)
{
    if (family == GF_FAM_SANS || family == GF_FAM_SERIF || family == GF_FAM_MONO)
        return gf_face_ensure(family == GF_FAM_SERIF ? GF_FACE_SERIF :
                              family == GF_FAM_MONO ? GF_FACE_MONO : GF_FACE_SANS);
    if (family >= GF_FAM_DYN && family < GF_FAM_DYN + GF_DYN_MAX) {
        int slot = family - GF_FAM_DYN;
        return gf_dyn_ready[slot] && gf_face_ensure(GF_FACE_DYN + slot);
    }
    return 0;
}

static void gf_ttf_pick_face(int family, int bold, int italic,
                             int *fi, int *embolden, int *shear)
{
    *embolden = 0;
    *shear = 0;
    if (family == GF_FAM_SERIF) {
        if (bold && italic) { *fi = GF_FACE_SERIF_B; *shear = 1; }
        else if (bold) *fi = GF_FACE_SERIF_B;
        else if (italic) *fi = GF_FACE_SERIF_I;
        else *fi = GF_FACE_SERIF;
        return;
    }
    *fi = family == GF_FAM_MONO ? GF_FACE_MONO :
          family == GF_FAM_SANS ? GF_FACE_SANS : GF_FACE_DYN + (family - GF_FAM_DYN);
    if (bold) *embolden = 1;
    if (italic) *shear = 1;
}

/* Map Unicode to a glyph id through cmap format 4 or 12. */
static unsigned gf_cmap_gid(const struct gf_face *f, unsigned cp)
{
    const uint8_t *t = f->cmap;
    if (!t) return 0;
    if (f->cmap_fmt == 12) {
        uint32_t ng = gf_rd32(t + 12);
        uint32_t lo = 0, hi = ng;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            const uint8_t *gr = t + 16 + mid * 12;
            if (gr + 12 > f->cmap_end) return 0;
            uint32_t sc = gf_rd32(gr), ec = gf_rd32(gr + 4), sg = gf_rd32(gr + 8);
            if (cp < sc) hi = mid;
            else if (cp > ec) lo = mid + 1;
            else {
                uint32_t g = sg + (cp - sc);
                return g < f->nglyphs ? g : 0;
            }
        }
        return 0;
    }
    if (t + 14 > f->cmap_end) return 0;
    uint32_t seg2 = gf_rd16(t + 6);
    if (seg2 == 0 || seg2 > 512 || (seg2 & 1)) return 0;
    uint32_t seg = seg2 / 2;
    const uint8_t *endb = t + 14;
    const uint8_t *startb = endb + seg2 + 2;
    const uint8_t *deltab = startb + seg2;
    const uint8_t *rangeb = deltab + seg2;
    if (rangeb + seg2 > f->cmap_end) return 0;
    for (uint32_t i = 0; i < seg; i++) {
        uint32_t ec = gf_rd16(endb + i * 2);
        if (cp > ec) continue;
        uint32_t sc = gf_rd16(startb + i * 2);
        if (cp < sc) return 0;
        uint32_t delta = gf_rd16(deltab + i * 2);
        uint32_t ro = gf_rd16(rangeb + i * 2);
        uint32_t gid;
        if (ro == 0) {
            gid = (cp + delta) & 0xffffu;
        } else {
            const uint8_t *p = rangeb + i * 2 + ro + 2 * (cp - sc);
            if (p + 2 > f->cmap_end) return 0;
            gid = gf_rd16(p);
            if (gid) gid = (gid + delta) & 0xffffu;
        }
        return gid < f->nglyphs ? gid : 0;
    }
    return 0;
}

static unsigned gf_glyph_adv(const struct gf_face *f, unsigned gid)
{
    if (f->num_hmetrics == 0) return 0;
    if (gid >= f->num_hmetrics) gid = f->num_hmetrics - 1;
    return gf_rd16(f->hmtx + gid * 4);
}

static int gf_glyph_loc(const struct gf_face *f, unsigned gid, uint32_t *off, uint32_t *len)
{
    if (gid >= f->nglyphs) return 0;
    uint32_t a, b;
    if (f->locfmt) {
        if ((gid + 2u) * 4u > f->loca_len) return 0;
        a = gf_rd32(f->loca + gid * 4);
        b = gf_rd32(f->loca + (gid + 1) * 4);
    } else {
        if ((gid + 2u) * 2u > f->loca_len) return 0;
        a = gf_rd16(f->loca + gid * 2) * 2u;
        b = gf_rd16(f->loca + (gid + 1) * 2) * 2u;
    }
    if (b < a || a > f->glyf_len || b > f->glyf_len) return 0;
    *off = a;
    *len = b - a;
    return 1;
}

/* --- glyph outline extraction (font units) ---------------------------- */
struct gf_xf { int32_t a, b, c, d, tx, ty; }; /* 16.16; output units = >>16 */

static int32_t gf_pts_x[GF_PT_MAX], gf_pts_y[GF_PT_MAX];
static uint8_t gf_pts_on[GF_PT_MAX];
static uint16_t gf_cont_end[GF_CONT_MAX];
static int gf_npts, gf_ncont;

struct gf_edge { int32_t x0, y0, x1, y1; }; /* 16.16 pixels, y down */
static struct gf_edge gf_edges[GF_EDGE_MAX];
static int gf_nedges;

static void gf_xf_compose(const struct gf_xf *o, const struct gf_xf *i, struct gf_xf *r)
{
    r->a = (int32_t)(((int64_t)o->a * i->a + (int64_t)o->b * i->c) >> 16);
    r->b = (int32_t)(((int64_t)o->a * i->b + (int64_t)o->b * i->d) >> 16);
    r->c = (int32_t)(((int64_t)o->c * i->a + (int64_t)o->d * i->c) >> 16);
    r->d = (int32_t)(((int64_t)o->c * i->b + (int64_t)o->d * i->d) >> 16);
    r->tx = (int32_t)((((int64_t)o->a * i->tx + (int64_t)o->b * i->ty) >> 16) + o->tx);
    r->ty = (int32_t)((((int64_t)o->c * i->tx + (int64_t)o->d * i->ty) >> 16) + o->ty);
}

static void gf_xf_apply(const struct gf_xf *x, int32_t px, int32_t py,
                        int32_t *ox, int32_t *oy)
{
    int64_t ux = (int64_t)x->a * px + (int64_t)x->b * py + x->tx;
    int64_t uy = (int64_t)x->c * px + (int64_t)x->d * py + x->ty;
    *ox = (int32_t)((ux + 32768) >> 16);
    *oy = (int32_t)((uy + 32768) >> 16);
}

static int gf_glyph_points(const struct gf_face *f, unsigned gid, const struct gf_xf *xf, int depth)
{
    if (depth > 4) return 0;
    uint32_t off = 0, len = 0;
    if (!gf_glyph_loc(f, gid, &off, &len)) return 1;  /* out of loca: empty */
    if (len < 10) return 1;
    const uint8_t *p = f->glyf + off;
    int32_t nc = gf_rd16s(p);
    if (nc >= 0) {
        if (nc == 0) return 1;
        if (nc > GF_CONT_MAX || gf_ncont + nc > GF_CONT_MAX) return 0;
        uint32_t base = 10u + (uint32_t)nc * 2u;
        if (base + 2u > len) return 0;
        int32_t n = 0;
        for (int32_t i = 0; i < nc; i++) {
            uint32_t ep = gf_rd16(p + 10 + i * 2);
            if (ep < (uint32_t)(n > 0 ? n - 1 : 0) && i > 0) return 0;
            n = (int32_t)ep + 1;
            if (n <= 0 || n > GF_PT_MAX - gf_npts) return 0;
            gf_cont_end[gf_ncont + i] = (uint16_t)(gf_npts + n - 1);
        }
        uint32_t pos = base;
        uint32_t ilen = gf_rd16(p + pos);
        pos += 2u + ilen;
        if (pos > len) return 0;
        static uint8_t fl[GF_PT_MAX];
        int32_t k = 0;
        while (k < n && pos < len) {
            uint8_t v = p[pos++];
            fl[k++] = v;
            if (v & 0x08) {
                if (pos >= len) return 0;
                uint32_t rep = p[pos++];
                while (rep-- && k < n) fl[k++] = v;
            }
        }
        if (k != n) return 0;
        int32_t x = 0;
        for (int32_t i = 0; i < n; i++) {
            uint8_t v = fl[i];
            if (v & 0x02) {
                if (pos >= len) return 0;
                int32_t dx = p[pos++];
                x += (v & 0x10) ? dx : -dx;
            } else if (!(v & 0x10)) {
                if (pos + 2 > len) return 0;
                x += gf_rd16s(p + pos);
                pos += 2;
            }
            gf_pts_x[gf_npts + i] = x;
        }
        int32_t y = 0;
        for (int32_t i = 0; i < n; i++) {
            uint8_t v = fl[i];
            if (v & 0x04) {
                if (pos >= len) return 0;
                int32_t dy = p[pos++];
                y += (v & 0x20) ? dy : -dy;
            } else if (!(v & 0x20)) {
                if (pos + 2 > len) return 0;
                y += gf_rd16s(p + pos);
                pos += 2;
            }
            int32_t ox, oy;
            gf_xf_apply(xf, gf_pts_x[gf_npts + i], y, &ox, &oy);
            gf_pts_x[gf_npts + i] = ox;
            gf_pts_y[gf_npts + i] = oy;
            gf_pts_on[gf_npts + i] = (uint8_t)(v & 1);
        }
        gf_npts += n;
        gf_ncont += nc;
        return 1;
    }

    /* Composite glyph: walk components with their affine transforms. */
    uint32_t pos = 10;
    for (;;) {
        if (pos + 4 > len) return 0;
        uint32_t flags = gf_rd16(p + pos);
        uint32_t cg = gf_rd16(p + pos + 2);
        pos += 4;
        int32_t dx = 0, dy = 0;
        if (flags & 0x0002) {
            if (flags & 0x0001) {
                if (pos + 4 > len) return 0;
                dx = gf_rd16s(p + pos);
                dy = gf_rd16s(p + pos + 2);
                pos += 4;
            } else {
                if (pos + 2 > len) return 0;
                dx = (int8_t)p[pos];
                dy = (int8_t)p[pos + 1];
                pos += 2;
            }
        } else {
            pos += (flags & 0x0001) ? 4u : 2u;
            if (pos > len) return 0;
        }
        struct gf_xf ci = {65536, 0, 0, 65536, (int32_t)((int64_t)dx << 16), (int32_t)((int64_t)dy << 16)};
        if (flags & 0x0008) {
            if (pos + 2 > len) return 0;
            int32_t sc = (int32_t)gf_rd16s(p + pos) * 4;
            pos += 2;
            ci.a = sc; ci.d = sc;
        } else if (flags & 0x0040) {
            if (pos + 4 > len) return 0;
            ci.a = (int32_t)gf_rd16s(p + pos) * 4;
            ci.d = (int32_t)gf_rd16s(p + pos + 2) * 4;
            pos += 4;
        } else if (flags & 0x0080) {
            if (pos + 8 > len) return 0;
            ci.a = (int32_t)gf_rd16s(p + pos) * 4;
            ci.b = (int32_t)gf_rd16s(p + pos + 2) * 4;
            ci.c = (int32_t)gf_rd16s(p + pos + 4) * 4;
            ci.d = (int32_t)gf_rd16s(p + pos + 6) * 4;
            pos += 8;
        }
        struct gf_xf cx;
        gf_xf_compose(xf, &ci, &cx);
        if (!gf_glyph_points(f, cg, &cx, depth + 1)) return 0;
        if (!(flags & 0x0020)) break;
    }
    return 1;
}

/* --- contour flattening to 16.16 pixel edges -------------------------- */
static void gf_add_edge(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (y0 == y1) return;
    if (gf_nedges >= GF_EDGE_MAX) return;
    struct gf_edge *e = &gf_edges[gf_nedges++];
    e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1;
}

static int32_t gf_ux(int32_t x, int px, uint32_t units)
{
    return (int32_t)((int64_t)x * px * 65536 / (int64_t)units);
}
static int32_t gf_uy(int32_t y, int px, uint32_t units)
{
    return -(int32_t)((int64_t)y * px * 65536 / (int64_t)units);
}

static void gf_add_quad(int32_t ax, int32_t ay, int32_t bx, int32_t by,
                        int32_t cx, int32_t cy, int px, uint32_t units)
{
    int32_t axp = gf_ux(ax, px, units), ayp = gf_uy(ay, px, units);
    int32_t bxp = gf_ux(bx, px, units), byp = gf_uy(by, px, units);
    int32_t cxp = gf_ux(cx, px, units), cyp = gf_uy(cy, px, units);
    int32_t sum = gf_iabs(bxp - axp) + gf_iabs(byp - ayp) +
                  gf_iabs(cxp - bxp) + gf_iabs(cyp - byp);
    int steps = (int)(sum >> 17);
    if (steps < 2) steps = 2;
    if (steps > 12) steps = 12;
    int32_t prevx = axp, prevy = ayp;
    int64_t d = (int64_t)steps * steps;
    for (int i = 1; i <= steps; i++) {
        int64_t t = i, u = steps - i;
        int64_t w0 = u * u, w1 = 2 * t * u, w2 = t * t;
        int32_t x = (int32_t)((w0 * axp + w1 * bxp + w2 * cxp) / d);
        int32_t y = (int32_t)((w0 * ayp + w1 * byp + w2 * cyp) / d);
        gf_add_edge(prevx, prevy, x, y);
        prevx = x; prevy = y;
    }
}

static void gf_flatten_contours(int px, uint32_t units)
{
    static int32_t qx[GF_PT_MAX + 2], qy[GF_PT_MAX + 2];
    static uint8_t qon[GF_PT_MAX + 2];
    int start = 0;
    for (int ci = 0; ci < gf_ncont; ci++) {
        int end = gf_cont_end[ci];
        int n = end - start + 1;
        if (n <= 0 || n > GF_PT_MAX || end >= gf_npts) { start = end + 1; continue; }
        int first_on = -1;
        for (int k = 0; k < n; k++)
            if (gf_pts_on[start + k]) { first_on = k; break; }
        int m = 0;
        if (first_on >= 0) {
            for (int k = 0; k < n; k++) {
                int idx = start + (first_on + k) % n;
                qx[m] = gf_pts_x[idx]; qy[m] = gf_pts_y[idx]; qon[m] = gf_pts_on[idx];
                m++;
            }
        } else {
            int ilast = start + n - 1, ifirst = start;
            qx[0] = (gf_pts_x[ilast] + gf_pts_x[ifirst]) / 2;
            qy[0] = (gf_pts_y[ilast] + gf_pts_y[ifirst]) / 2;
            qon[0] = 1;
            m = 1;
            for (int k = 0; k < n; k++) {
                qx[m] = gf_pts_x[start + k];
                qy[m] = gf_pts_y[start + k];
                qon[m] = 0;
                m++;
            }
        }
        if (m < 2) { start = end + 1; continue; }
        int32_t cx = qx[0], cy = qy[0];
        int k = 1;
        while (k < m) {
            if (qon[k]) {
                gf_add_edge(gf_ux(cx, px, units), gf_uy(cy, px, units),
                            gf_ux(qx[k], px, units), gf_uy(qy[k], px, units));
                cx = qx[k]; cy = qy[k];
                k++;
            } else {
                int next_on = (k + 1 < m) ? qon[k + 1] : 1;
                int32_t ex, ey;
                if (next_on) {
                    if (k + 1 < m) { ex = qx[k + 1]; ey = qy[k + 1]; }
                    else { ex = qx[0]; ey = qy[0]; }
                } else {
                    ex = (qx[k] + qx[k + 1]) / 2;
                    ey = (qy[k] + qy[k + 1]) / 2;
                }
                gf_add_quad(cx, cy, qx[k], qy[k], ex, ey, px, units);
                cx = ex; cy = ey;
                if (next_on) k += (k + 1 < m) ? 2 : 1;
                else k++;
            }
        }
        if (cx != qx[0] || cy != qy[0])
            gf_add_edge(gf_ux(cx, px, units), gf_uy(cy, px, units),
                        gf_ux(qx[0], px, units), gf_uy(qy[0], px, units));
        start = end + 1;
    }
}

/* --- rasterisation with a glyph cache ---------------------------------- */
static int32_t gf_cross_x[GF_CROSS_MAX];
static int8_t gf_cross_d[GF_CROSS_MAX];
static int32_t gf_acc[GF_BITMAP_WMAX + 4];

static void gf_gc_clear(void)
{
    for (int i = 0; i < GF_GCACHE_N; i++) gf_gc[i].used = 0;
    gf_gc_pool = 0;
    gf_gc_used = 0;
}

static int gf_rasterize(int fi, int px, unsigned gid, int bold, int italic,
                        const struct gf_face *f, struct gf_tglyph *out)
{
    (void)bold; (void)italic;
    gf_npts = 0;
    gf_ncont = 0;
    gf_nedges = 0;
    struct gf_xf id = {65536, 0, 0, 65536, 0, 0};
    if (!gf_glyph_points(f, gid, &id, 0)) return 0;
    out->w = 0; out->h = 0; out->ox = 0; out->oy = 0;
    if (gf_ncont == 0) return 1;
    gf_flatten_contours(px, f->units);
    if (gf_nedges == 0) return 1;
    int32_t minx = gf_edges[0].x0, maxx = minx, miny = gf_edges[0].y0, maxy = miny;
    for (int i = 0; i < gf_nedges; i++) {
        struct gf_edge *e = &gf_edges[i];
        if (e->x0 < minx) minx = e->x0;
        if (e->x0 > maxx) maxx = e->x0;
        if (e->x1 < minx) minx = e->x1;
        if (e->x1 > maxx) maxx = e->x1;
        if (e->y0 < miny) miny = e->y0;
        if (e->y0 > maxy) maxy = e->y0;
        if (e->y1 < miny) miny = e->y1;
        if (e->y1 > maxy) maxy = e->y1;
    }
    int left = gf_floor16(minx) - 1;
    int right = gf_ceil16(maxx) + 1;
    int top = gf_floor16(miny) - 1;
    int bot = gf_ceil16(maxy) + 1;
    int w = right - left, h = bot - top;
    if (w <= 0 || h <= 0 || w > GF_BITMAP_WMAX || h > GF_BITMAP_WMAX) return 0;
    uint32_t need = (uint32_t)(w * h);
    if (gf_gc_pool + need > GF_BITMAP_CAP) gf_gc_clear();
    if (gf_gc_pool + need > GF_BITMAP_CAP) return 0;
    uint32_t boff = gf_gc_pool;
    uint8_t *bits = gf_farena + GF_BITMAP_OFF + boff;
    for (int r = 0; r < h; r++) {
        for (int i = 0; i < w; i++) gf_acc[i] = 0;
        for (int s = 0; s < 4; s++) {
            int32_t ys = (int32_t)(((int64_t)(top + r) << 16) + ((int64_t)(2 * s + 1) << 13));
            int cn = 0;
            for (int ei = 0; ei < gf_nedges; ei++) {
                struct gf_edge *e = &gf_edges[ei];
                int32_t y0 = e->y0, y1 = e->y1;
                int32_t lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
                if (ys < lo || ys >= hi) continue;
                int64_t num = (int64_t)(e->x1 - e->x0) * (ys - y0);
                int32_t x = (int32_t)(e->x0 + num / (y1 - y0));
                if (cn < GF_CROSS_MAX) {
                    gf_cross_x[cn] = x;
                    gf_cross_d[cn] = (y1 > y0) ? 1 : -1;
                    cn++;
                }
            }
            for (int a = 1; a < cn; a++) {
                int32_t xv = gf_cross_x[a];
                int8_t dv = gf_cross_d[a];
                int b = a - 1;
                while (b >= 0 && gf_cross_x[b] > xv) {
                    gf_cross_x[b + 1] = gf_cross_x[b];
                    gf_cross_d[b + 1] = gf_cross_d[b];
                    b--;
                }
                gf_cross_x[b + 1] = xv;
                gf_cross_d[b + 1] = dv;
            }
            int wind = 0;
            int32_t sx = 0;
            int32_t colbase = (int32_t)left << 16;
            int32_t xmax = (int32_t)right << 16;
            for (int a = 0; a < cn; a++) {
                if (wind == 0) sx = gf_cross_x[a];
                wind += gf_cross_d[a];
                if (wind == 0) {
                    int32_t ex = gf_cross_x[a];
                    if (ex <= sx) continue;
                    int32_t xa = sx > colbase ? sx : colbase;
                    int32_t xb = ex < xmax ? ex : xmax;
                    if (xb <= xa) continue;
                    int32_t ra = xa - colbase, rb = xb - colbase;
                    int c0 = (int)(ra >> 16);
                    int c1 = (int)((rb - 1) >> 16);
                    if (c0 < 0) c0 = 0;
                    if (c1 >= w) c1 = w - 1;
                    for (int c = c0; c <= c1; c++) {
                        int32_t lo = (int32_t)c << 16, hi = lo + 65536;
                        int32_t a0 = ra > lo ? ra : lo;
                        int32_t a1 = rb < hi ? rb : hi;
                        if (a1 > a0) gf_acc[c] += a1 - a0;
                    }
                }
            }
        }
        for (int c = 0; c < w; c++) {
            int32_t a = (gf_acc[c] * 255) >> 18;
            if (a < 0) a = 0;
            if (a > 255) a = 255;
            bits[r * w + c] = (uint8_t)a;
        }
    }
    gf_gc_pool += need;
    out->alpha = bits;
    out->w = w; out->h = h;
    out->ox = left;
    out->oy = top;
    return 1;
}

static int gf_ttf_glyph(int code, int bold, int italic, unsigned cp, struct gf_tglyph *out)
{
    if (code < 7 || code >= 7 + GF_FCODE_MAX) return 0;
    int ti = code - 7;
    if (ti >= gf_ftab_n || !gf_ftab[ti].used) return 0;
    int family = gf_ftab[ti].family;
    int px = gf_ftab[ti].px;
    int fi, embolden, shear;
    gf_ttf_pick_face(family, bold, italic, &fi, &embolden, &shear);
    if (!gf_face_ensure(fi)) {
        int fj = family == GF_FAM_SERIF ? GF_FACE_SERIF :
                 family == GF_FAM_MONO ? GF_FACE_MONO :
                 family == GF_FAM_SANS ? GF_FACE_SANS : GF_FACE_DYN + (family - GF_FAM_DYN);
        if (!gf_face_ensure(fj)) return 0;
        fi = fj;
    }
    if (!gf_farena_ok || !gf_gc) return 0;
    struct gf_face *f = &gf_faces[fi];
    unsigned gid = gf_cmap_gid(f, cp == 0xA0 ? ' ' : cp);
    /* Advance always comes from the regular face so measure (no italic
     * argument) and draw advance by the same width. */
    struct gf_face *fr = &gf_faces[fi == GF_FACE_SERIF_B || fi == GF_FACE_SERIF_I ? GF_FACE_SERIF : fi];
    if (!gf_face_ensure(fi == GF_FACE_SERIF_B || fi == GF_FACE_SERIF_I ? GF_FACE_SERIF : fi)) fr = f;
    unsigned adv = gf_glyph_adv(fr, gf_cmap_gid(fr, cp == 0xA0 ? ' ' : cp));
    int adv_px = (int)(((int64_t)adv * px + fr->units / 2) / fr->units);
    if (adv_px < 1) adv_px = 1;
    if (bold && family != GF_FAM_SERIF) adv_px += 1;
    out->adv = adv_px;

    if (!gf_arena_init()) return 0;
    uint32_t hsh = (cp * 2654435761u + (uint32_t)fi * 977u + (uint32_t)px * 131u) & (GF_GCACHE_N - 1);
    for (int probe = 0; probe < GF_GCACHE_N; probe++) {
        struct gf_gcache *e = &gf_gc[(hsh + (uint32_t)probe) & (GF_GCACHE_N - 1)];
        if (!e->used) break;
        if (e->cp == cp && e->face == (uint8_t)fi && e->px == (uint8_t)px) {
            out->alpha = e->w ? gf_farena + GF_BITMAP_OFF + e->off : 0;
            out->w = e->w; out->h = e->h; out->ox = e->ox; out->oy = e->oy;
            return 1;
        }
    }
    if (gf_gc_used >= GF_GCACHE_N - 16) gf_gc_clear();
    struct gf_tglyph ng;
    if (!gf_rasterize(fi, px, gid, bold, italic, f, &ng)) return 0;
    ng.adv = adv_px;
    /* Insert (or refresh) the cache entry after rasterizing. */
    for (int probe = 0; probe < GF_GCACHE_N; probe++) {
        struct gf_gcache *e = &gf_gc[(hsh + (uint32_t)probe) & (GF_GCACHE_N - 1)];
        if (!e->used || (e->cp == cp && e->face == (uint8_t)fi && e->px == (uint8_t)px)) {
            if (!e->used) gf_gc_used++;
            e->used = 1;
            e->cp = cp;
            e->face = (uint8_t)fi;
            e->px = (uint8_t)px;
            e->w = (uint8_t)ng.w;
            e->h = (uint8_t)ng.h;
            e->ox = (int16_t)ng.ox;
            e->oy = (int16_t)ng.oy;
            e->adv = (uint16_t)ng.adv;
            e->off = ng.w ? (uint32_t)(ng.alpha - (gf_farena + GF_BITMAP_OFF)) : 0;
            break;
        }
    }
    *out = ng;
    return 1;
}

static int gf_ttf_loaded(int code)
{
    return code >= 7 && code < 7 + GF_FCODE_MAX && code - 7 < gf_ftab_n &&
           gf_ftab[code - 7].used;
}

static int gf_ttf_code(int family, int px)
{
    if (px < 6) px = 6;
    if (px > 72) px = 72;
    if (!gf_family_available(family)) return 0;
    for (int i = 0; i < gf_ftab_n; i++)
        if (gf_ftab[i].family == (uint8_t)family && gf_ftab[i].px == (uint8_t)px)
            return 7 + i;
    if (gf_ftab_n >= GF_FCODE_MAX) return 0;
    int i = gf_ftab_n++;
    gf_ftab[i].used = 1;
    gf_ftab[i].family = (uint8_t)family;
    gf_ftab[i].px = (uint8_t)px;
    return 7 + i;
}

static int gf_ttf_family(int code)
{
    return (code >= 7 && code - 7 < gf_ftab_n) ? gf_ftab[code - 7].family : 0;
}
static int gf_ttf_px(int code)
{
    return (code >= 7 && code - 7 < gf_ftab_n) ? gf_ftab[code - 7].px : 13;
}
static int gf_ttf_ascent(int code)
{
    int fam = gf_ttf_family(code);
    int fi = fam == GF_FAM_SERIF ? GF_FACE_SERIF :
             fam == GF_FAM_MONO ? GF_FACE_MONO :
             fam == GF_FAM_SANS ? GF_FACE_SANS : GF_FACE_DYN + (fam - GF_FAM_DYN);
    if (!gf_face_ensure(fi)) { fi = GF_FACE_SANS; if (!gf_face_ensure(fi)) return gf_ttf_px(code) * 3 / 4; }
    struct gf_face *f = &gf_faces[fi];
    int px = gf_ttf_px(code);
    int a = (int)(((int64_t)f->asc * px + f->units / 2) / f->units);
    if (a < 1) a = px * 3 / 4;
    return a;
}
static int gf_ttf_line_h(int code)
{
    int fam = gf_ttf_family(code);
    int fi = fam == GF_FAM_SERIF ? GF_FACE_SERIF :
             fam == GF_FAM_MONO ? GF_FACE_MONO :
             fam == GF_FAM_SANS ? GF_FACE_SANS : GF_FACE_DYN + (fam - GF_FAM_DYN);
    if (!gf_face_ensure(fi)) { fi = GF_FACE_SANS; if (!gf_face_ensure(fi)) return gf_ttf_px(code) + 3; }
    struct gf_face *f = &gf_faces[fi];
    int px = gf_ttf_px(code);
    int a = (int)(((int64_t)f->asc * px + f->units / 2) / f->units);
    int d = (int)(((int64_t)f->desc * px + f->units / 2) / f->units);
    if (a < 1) a = px;
    if (d < 1) d = px / 4;
    return a + d + 1;
}
static int gf_ttf_advance(int code, unsigned cp, int bold)
{
    if (code < 7 || code - 7 >= gf_ftab_n) return 0;
    int family = gf_ftab[code - 7].family;
    int px = gf_ftab[code - 7].px;
    int fi, embolden, shear;
    gf_ttf_pick_face(family, 0, 0, &fi, &embolden, &shear);
    if (!gf_face_ensure(fi)) return px / 2;
    struct gf_face *f = &gf_faces[fi];
    unsigned gid = gf_cmap_gid(f, cp == 0xA0 ? ' ' : cp);
    unsigned adv = gf_glyph_adv(f, gid);
    int adv_px = (int)(((int64_t)adv * px + f->units / 2) / f->units);
    if (adv_px < 1) adv_px = 1;
    if (bold && family != GF_FAM_SERIF) adv_px += 1;
    return adv_px;
}
