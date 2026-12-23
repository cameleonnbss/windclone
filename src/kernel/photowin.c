/* WindClone — Photos: a real image viewer in a window.
 *
 * Decodes BMP (24/32-bit), PNG (8-bit gray/RGB/palette/alpha through the
 * shared inflate.h) and baseline JPEG (through the shared jpeg.h decoder),
 * lists the images of the opened folder, and offers previous/next navigation,
 * zoom, 90 degree rotation, a slideshow and a real file information panel.
 */
#include <stdint.h>
#include <stddef.h>
#include "photowin.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "timer.h"
#include "disk.h"

#include "../user/inflate.h"
#include "../user/jpeg.h"

#define P_MAX      40
#define P_NAME     64
#define P_PATH     96
#define P_MAXW     640
#define P_MAXH     480
#define P_FILE_MAX 1000000
#define P_RAW_MAX  (P_MAXH * (1 + P_MAXW * 4) + 4096)

struct p_item {
    char name[P_NAME];
    char path[P_PATH];
    uint32_t size;
    int fmt;                    /* 0 bmp 1 png 2 jpg */
    uint64_t mtime;             /* real ustar modification time, 0 unknown */
};

static int active;
static struct p_item items[P_MAX];
static int count;
static int sel;
static char dir[P_PATH];
static char info_path[P_PATH];

static uint8_t filedata[P_FILE_MAX];
static uint8_t savebuf[54 + ((P_MAXW * 3 + 3) & ~3) * P_MAXH];
static uint8_t rgb[P_MAXW * P_MAXH * 3];
static uint32_t view[P_MAXW * P_MAXH];
static uint8_t idat[P_FILE_MAX];
static uint8_t raw[P_RAW_MAX];
static uint8_t plte[256 * 3];
static int plte_n;

static int img_w, img_h, img_fmt;
static int have_image;
static int zoom_idx = 2;
static int rot = 0;
static int view_w, view_h, view_dirty = 1;
static int info_open;
static int slideshow;
static int fullscreen;
static int slide_paused;
static uint64_t slide_next;
static int scrolled;
static char status[192];
static const int zooms[] = { 50, 75, 100, 150, 200 };
static int sort_mode;          /* 0 name, 1 date (newest first) */
static int slide_idx = 0;
static const int slide_secs[] = { 3, 5, 10 };
static char meta_desc[128];
static char meta_date[32];
static unsigned bmp_bpp, bmp_dib, bmp_comp;
static unsigned png_depth, png_ctype;
static unsigned jpg_bits, jpg_comp;

static void pcopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void pappend(const char *s)
{
    int n = (int)strlen(status);
    while (s && *s && n < (int)sizeof status - 1) status[n++] = *s++;
    status[n] = '\0';
}

static void pnum(unsigned v)
{
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 11) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) { char c[2] = { t[--n], '\0' }; pappend(c); }
}

static int ends_ci(const char *s, const char *suf)
{
    int ls = (int)strlen(s), lu = (int)strlen(suf);
    if (lu > ls) return 0;
    for (int i = 0; i < lu; i++) {
        char a = s[ls - lu + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static const char *fmt_name(int f)
{
    return f == 0 ? "BMP" : f == 1 ? "PNG" : "JPEG";
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static int read_file(const char *path, uint8_t *buf, int cap, int *out)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return -1;
    int n = 0;
    for (;;) {
        if (n >= cap) { vfs_close((int)fd); return -1; }
        int64_t r = vfs_read((int)fd, buf + n, (uint64_t)(cap - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    *out = n;
    return 0;
}

/* --- BMP ---------------------------------------------------------------- */
static int decode_bmp(const uint8_t *d, int len)
{
    if (len < 54 || d[0] != 'B' || d[1] != 'M') return 0;
    int off = (int)rd_le32(d + 10);
    int w = (int)rd_le32(d + 18);
    int h = (int)rd_le32(d + 22);
    int bpp = d[28] | (d[29] << 8);
    bmp_bpp = (unsigned)bpp;
    bmp_dib = rd_le32(d + 14);
    bmp_comp = rd_le32(d + 30);
    int topdown = h < 0;
    if (topdown) h = -h;
    if (w < 1 || h < 1 || w > P_MAXW || h > P_MAXH) return 0;
    if (bpp != 24 && bpp != 32) return 0;
    int row = ((w * (bpp / 8) + 3) / 4) * 4;
    if (off < 0 || off + row * h > len) return 0;
    for (int y = 0; y < h; y++) {
        int sy = topdown ? y : (h - 1 - y);
        const uint8_t *s = d + off + sy * row;
        for (int x = 0; x < w; x++) {
            const uint8_t *p = s + x * (bpp / 8);
            uint8_t *o = &rgb[((size_t)y * w + x) * 3];
            o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
        }
    }
    return w * 65536 + h;
}

/* --- PNG ---------------------------------------------------------------- */
static uint8_t paeth(uint8_t a, uint8_t b, uint8_t c)
{
    int p = (int)a + (int)b - (int)c;
    int pa = p >= a ? p - a : a - p;
    int pb = p >= b ? p - b : b - p;
    int pc = p >= c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static int decode_png(const uint8_t *d, int len)
{
    uint32_t pos = 8;
    int w = 0, h = 0, depth = 0, ctype = -1, interlace = 0, have = 0;
    int idn = 0;
    plte_n = 0;
    while (pos + 12 <= (uint32_t)len) {
        uint32_t clen = rd_be32(d + pos);
        const uint8_t *type = d + pos + 4;
        const uint8_t *data = d + pos + 8;
        if (clen > (uint32_t)(len - (int)pos - 12)) return 0;
        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (clen < 13) return 0;
            w = (int)rd_be32(data);
            h = (int)rd_be32(data + 4);
            depth = data[8];
            ctype = data[9];
            interlace = data[12];
            png_depth = (unsigned)depth;
            png_ctype = (unsigned)ctype;
            have = 1;
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            plte_n = (int)clen / 3;
            if (plte_n > 256) plte_n = 256;
            for (int i = 0; i < plte_n * 3; i++) plte[i] = data[i];
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            for (uint32_t i = 0; i < clen && idn < (int)sizeof idat; i++)
                idat[idn++] = data[i];
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            break;
        }
        pos += 12 + clen;
    }
    if (!have || w < 1 || h < 1 || w > P_MAXW || h > P_MAXH || interlace != 0 || idn == 0)
        return 0;
    if (depth != 8) return 0;
    if (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6) return 0;
    int channels = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : 4;
    unsigned stride = (unsigned)w * (unsigned)channels;
    unsigned need = (unsigned)h * (stride + 1u);
    if (need > sizeof raw) return 0;
    if (idn < 6 || (idat[0] & 0x0F) != 8 || (((unsigned)idat[0] << 8) | idat[1]) % 31 != 0)
        return 0;
    unsigned long produced = 0;
    int err = inflate_bytes(idat + 2, (unsigned long)(idn - 6), raw, sizeof raw, &produced);
    if (err != INFLATE_OK || produced < need) return 0;
    uint8_t *prev = 0;
    unsigned long rp = 0;
    int bpp = channels;
    for (int y = 0; y < h; y++) {
        unsigned ft = raw[rp++];
        uint8_t *cur = &raw[rp];
        rp += stride;
        for (unsigned i = 0; i < stride; i++) {
            uint8_t a = i >= (unsigned)bpp ? cur[i - bpp] : 0;
            uint8_t b = prev ? prev[i] : 0;
            uint8_t c = (prev && i >= (unsigned)bpp) ? prev[i - bpp] : 0;
            switch (ft) {
            case 0: break;
            case 1: cur[i] = (uint8_t)(cur[i] + a); break;
            case 2: cur[i] = (uint8_t)(cur[i] + b); break;
            case 3: cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1)); break;
            case 4: cur[i] = (uint8_t)(cur[i] + paeth(a, b, c)); break;
            default: return 0;
            }
        }
        for (int x = 0; x < w; x++) {
            const uint8_t *p = &cur[x * channels];
            uint8_t r = 0, g = 0, bl = 0;
            if (ctype == 0 || ctype == 4) r = g = bl = p[0];
            else if (ctype == 2 || ctype == 6) { r = p[0]; g = p[1]; bl = p[2]; }
            else {
                int idx = p[0];
                if (idx < plte_n) { r = plte[idx * 3]; g = plte[idx * 3 + 1]; bl = plte[idx * 3 + 2]; }
            }
            uint8_t *o = &rgb[((size_t)y * w + x) * 3];
            o[0] = r; o[1] = g; o[2] = bl;
        }
        prev = cur;
    }
    return w * 65536 + h;
}

/* --- JPEG --------------------------------------------------------------- */
static int decode_jpg(const uint8_t *d, int len)
{
    int w = 0, h = 0;
    int r = jpeg_decode(d, len, rgb, (int)sizeof rgb, &w, &h);
    if (r != JPEG_OK || w < 1 || h < 1) return 0;
    return w * 65536 + h;
}

static void jpeg_meta_parse(const uint8_t *d, int len)
{
    jpg_bits = 0; jpg_comp = 0;
    if (len < 4 || d[0] != 0xFF || d[1] != 0xD8) return;
    int i = 2;
    while (i + 4 < len) {
        if (d[i] != 0xFF) { i++; continue; }
        uint8_t m = d[i + 1];
        if (m == 0xFF) { i++; continue; }
        if (m == 0xD9 || m == 0xDA) break;
        int seg = (d[i + 2] << 8) | d[i + 3];
        if (seg < 2) break;
        if ((m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) ||
            (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF)) {
            if (i + 9 < len) {
                jpg_bits = d[i + 4];
                jpg_comp = d[i + 9];
            }
            break;
        }
        i += 2 + seg;
    }
}

const uint8_t *photowin_decode_file(const char *path, int *w, int *h)
{
    if (w) *w = 0;
    if (h) *h = 0;
    if (!path || !path[0]) return 0;
    int len = 0;
    if (read_file(path, filedata, P_FILE_MAX, &len) != 0 || len < 2) return 0;
    int dims = 0;
    if (filedata[0] == 'B' && filedata[1] == 'M') {
        dims = decode_bmp(filedata, len);
    } else if (len >= 8 && filedata[0] == 137 && filedata[1] == 'P') {
        dims = decode_png(filedata, len);
    } else if (filedata[0] == 0xFF && filedata[1] == 0xD8) {
        jpeg_meta_parse(filedata, len);
        dims = decode_jpg(filedata, len);
    }
    if (dims <= 0) return 0;
    if (w) *w = dims / 65536;
    if (h) *h = dims % 65536;
    return rgb;
}

static void fmt_date(uint64_t t, char *out, int cap)
{
    if (t == 0) { pcopy(out, cap, "date inconnue"); return; }
    uint64_t days = t / 86400ULL;
    int z = (int)days + 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = yoe + era * 400;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    int dd = doy - (153 * mp + 2) / 5 + 1;
    int mm = mp + (mp < 10 ? 3 : -9);
    y += (mm <= 2);
    char buf[24]; int n = 0;
    buf[n++] = (char)('0' + (y / 1000) % 10);
    buf[n++] = (char)('0' + (y / 100) % 10);
    buf[n++] = (char)('0' + (y / 10) % 10);
    buf[n++] = (char)('0' + y % 10);
    buf[n++] = '-';
    buf[n++] = (char)('0' + (mm / 10) % 10);
    buf[n++] = (char)('0' + mm % 10);
    buf[n++] = '-';
    buf[n++] = (char)('0' + (dd / 10) % 10);
    buf[n++] = (char)('0' + dd % 10);
    buf[n] = '\0';
    pcopy(out, cap, buf);
}

/* --- list and load ------------------------------------------------------ */
static int cmp_item(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int item_before(const struct p_item *a, const struct p_item *b)
{
    if (sort_mode == 1) {
        if (a->mtime != b->mtime) return a->mtime > b->mtime;
    }
    return cmp_item(a->name, b->name) < 0;
}

static void sort_items(void)
{
    for (int i = 0; i < count; i++)
        for (int j = i + 1; j < count; j++)
            if (item_before(&items[j], &items[i])) {
                struct p_item t = items[i]; items[i] = items[j]; items[j] = t;
            }
}

static void log_sort(const char *why)
{
    serial_write("photo: sort ");
    serial_write(why);
    serial_write(" ");
    for (int i = 0; i < count; i++) {
        if (i) serial_write(",");
        serial_write(items[i].name);
    }
    serial_write("\n");
}

static void split_dir(const char *path, char *out, int cap, char *base, int bcap)
{
    const char *slash = 0;
    for (const char *p = path; *p; p++) if (*p == '/') slash = p;
    if (slash) {
        int n = (int)(slash - path);
        if (n >= cap) n = cap - 1;
        for (int i = 0; i < n; i++) out[i] = path[i];
        out[n] = '\0';
        pcopy(base, bcap, slash + 1);
    } else {
        out[0] = '\0';
        pcopy(base, bcap, path);
    }
}

static void scan_dir(void)
{
    count = 0;
    char prefix[P_PATH];
    int pl = (int)strlen(dir);
    if (pl > 0) {
        for (int i = 0; i < pl; i++) prefix[i] = dir[i];
        prefix[pl] = '/';
        prefix[pl + 1] = '\0';
        pl++;
    } else prefix[0] = '\0';
    struct wc_dirent de;
    for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && count < P_MAX; i++) {
        if ((de.flags & WC_ENTRY_DIR) != 0) continue;
        const char *n = de.name;
        if (pl > 0) {
            int ok = 1;
            for (int k = 0; k < pl; k++) if (n[k] != prefix[k]) { ok = 0; break; }
            if (!ok) continue;
        }
        const char *rest = n + pl;
        if (!*rest) continue;
        int nested = 0;
        for (const char *p = rest; *p; p++) if (*p == '/') nested = 1;
        if (nested) continue;
        int fmt = -1;
        if (ends_ci(rest, ".bmp")) fmt = 0;
        else if (ends_ci(rest, ".png")) fmt = 1;
        else if (ends_ci(rest, ".jpg") || ends_ci(rest, ".jpeg")) fmt = 2;
        if (fmt < 0) continue;
        struct p_item *it = &items[count];
        memset(it, 0, sizeof *it);
        pcopy(it->name, P_NAME, rest);
        pcopy(it->path, P_PATH, n);
        it->size = (uint32_t)de.size;
        it->fmt = fmt;
        it->mtime = vfs_mtime(n);
        count++;
    }
    sort_items();
}

static void build_status(void)
{
    status[0] = '\0';
    if (sel < 0 || sel >= count) { pappend(tr("photos_empty")); return; }
    struct p_item *it = &items[sel];
    pappend(it->name);
    pappend("  ");
    pnum((unsigned)img_w); pappend("x"); pnum((unsigned)img_h);
    pappend("  "); pappend(fmt_name(img_fmt));
    pappend("  "); pnum(it->size); pappend(" "); pappend(tr("photos_bytes"));
    pappend("  "); pnum((unsigned)(sel + 1)); pappend("/"); pnum((unsigned)count);
    pappend("  "); pappend(tr("photos_zoom")); pappend(" "); pnum((unsigned)zooms[zoom_idx]);
    pappend("%  "); pappend(tr("photos_rot")); pappend(" "); pnum((unsigned)rot);
    pappend("  "); pappend(sort_mode ? "Tri date" : "Tri nom");
    pappend("  Int "); pnum((unsigned)slide_secs[slide_idx]); pappend("s");
    if (slideshow && slide_paused) pappend("  Pause");
}

static int load_current(void);
static void toggle_sort(void)
{
    if (count <= 1) { serial_write("photo: sort single\n"); return; }
    char keep[P_PATH]; keep[0] = '\0';
    if (sel >= 0 && sel < count) pcopy(keep, sizeof keep, items[sel].path);
    sort_mode = !sort_mode;
    sort_items();
    if (keep[0]) {
        for (int i = 0; i < count; i++)
            if (strcmp(items[i].path, keep) == 0) { sel = i; break; }
    }
    load_current();
    build_status();
    log_sort(sort_mode ? "date" : "name");
}

static void interval_set(int idx)
{
    if (idx < 0) idx = 0;
    if (idx > 2) idx = 2;
    slide_idx = idx;
    if (slideshow && !slide_paused)
        slide_next = timer_ticks() + (uint64_t)slide_secs[slide_idx] * 100ULL;
    serial_write("photo: interval ");
    serial_write_dec((uint64_t)slide_secs[slide_idx]);
    serial_write("s\n");
    build_status();
}

static void interval_step(int d)
{
    interval_set(slide_idx + d);
}

static void interval_cycle(void)
{
    interval_set((slide_idx + 1) % 3);
}

static int load_current(void)
{
    have_image = 0;
    img_w = img_h = 0;
    img_fmt = 0;
    if (sel < 0 || sel >= count) { build_status(); view_dirty = 1; return 0; }
    struct p_item *it = &items[sel];
    int len = 0;
    if (read_file(it->path, filedata, P_FILE_MAX, &len) != 0) {
        serial_write("photo: cannot read "); serial_write(it->path); serial_write("\n");
        build_status();
        return 0;
    }
    int dims = 0;
    /* Detect the real container from its signature: a rotated PNG/JPEG saved
     * back as BMP must reopen correctly even when the name keeps its suffix. */
    if (len >= 2 && filedata[0] == 'B' && filedata[1] == 'M') it->fmt = 0;
    else if (len >= 8 && filedata[0] == 0x89 && filedata[1] == 'P' &&
             filedata[2] == 'N' && filedata[3] == 'G') it->fmt = 1;
    else if (len >= 2 && filedata[0] == 0xFF && filedata[1] == 0xD8) it->fmt = 2;
    if (it->fmt == 0) dims = decode_bmp(filedata, len);
    else if (it->fmt == 1) dims = decode_png(filedata, len);
    else { jpeg_meta_parse(filedata, len); dims = decode_jpg(filedata, len); }
    if (dims > 0) {
        img_w = dims / 65536;
        img_h = dims % 65536;
        img_fmt = it->fmt;
        have_image = 1;
    } else {
        serial_write("photo: decode failed "); serial_write(it->path); serial_write("\n");
    }
    meta_desc[0] = '\0';
    if (have_image) {
        char b[112]; int n = 0;
        if (it->fmt == 0) {
            const char *pre = "BMP ";
            while (*pre) b[n++] = *pre++;
            char t[12]; int tl = 0; unsigned v = bmp_bpp;
            if (v == 0) t[tl++] = '0';
            while (v > 0) { t[tl++] = (char)('0' + v % 10); v /= 10; }
            while (tl > 0) b[n++] = t[--tl];
            const char *rest = " bits, DIB ";
            while (*rest) b[n++] = *rest++;
            tl = 0; v = bmp_dib;
            if (v == 0) t[tl++] = '0';
            while (v > 0 && tl < 11) { t[tl++] = (char)('0' + v % 10); v /= 10; }
            while (tl > 0) b[n++] = t[--tl];
            const char *rc = ", compression ";
            while (*rc) b[n++] = *rc++;
            tl = 0; v = bmp_comp;
            if (v == 0) t[tl++] = '0';
            while (v > 0 && tl < 11) { t[tl++] = (char)('0' + v % 10); v /= 10; }
            while (tl > 0) b[n++] = t[--tl];
        } else if (it->fmt == 1) {
            const char *pre = "PNG ";
            while (*pre) b[n++] = *pre++;
            if (png_depth >= 10) b[n++] = (char)('0' + (png_depth / 10) % 10);
            b[n++] = (char)('0' + png_depth % 10);
            const char *rest = " bits, type ";
            while (*rest) b[n++] = *rest++;
            if (png_ctype >= 10) b[n++] = (char)('0' + (png_ctype / 10) % 10);
            b[n++] = (char)('0' + png_ctype % 10);
            const char *pal = ", palette ";
            while (*pal) b[n++] = *pal++;
            char tmp[12]; int ti = 0; unsigned v = (unsigned)plte_n;
            if (v == 0) tmp[ti++] = '0';
            while (v > 0 && ti < 11) { tmp[ti++] = (char)('0' + v % 10); v /= 10; }
            while (ti > 0) b[n++] = tmp[--ti];
        } else {
            const char *pre = "JPEG ";
            while (*pre) b[n++] = *pre++;
            char t[12]; int tl = 0; unsigned v = jpg_bits ? jpg_bits : 8;
            while (v > 0) { t[tl++] = (char)('0' + v % 10); v /= 10; }
            while (tl > 0) b[n++] = t[--tl];
            const char *rest = " bits, ";
            while (*rest) b[n++] = *rest++;
            tl = 0; v = jpg_comp ? jpg_comp : 3;
            while (v > 0) { t[tl++] = (char)('0' + v % 10); v /= 10; }
            while (tl > 0) b[n++] = t[--tl];
            const char *co = " composantes";
            while (*co) b[n++] = *co++;
        }
        b[n] = '\0';
        pcopy(meta_desc, (int)sizeof meta_desc, b);
    }
    fmt_date(it->mtime, meta_date, (int)sizeof meta_date);
    pcopy(info_path, P_PATH, it->path);
    view_dirty = 1;
    build_status();
    serial_write("photo: show ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec((uint64_t)img_w);
    serial_write("x");
    serial_write_dec((uint64_t)img_h);
    serial_write(" ");
    serial_write(fmt_name(img_fmt));
    serial_write(" ");
    serial_write_dec(it->size);
    serial_write(" bytes zoom ");
    serial_write_dec((uint64_t)zooms[zoom_idx]);
    serial_write("% rot ");
    serial_write_dec((uint64_t)rot);
    serial_write(have_image ? "\n" : " failed\n");
    serial_write("photo: meta ");
    serial_write(it->path);
    serial_write(" ");
    serial_write(meta_desc[0] ? meta_desc : fmt_name(img_fmt));
    serial_write(" size=");
    serial_write_dec(it->size);
        serial_write("date=");
    serial_write(meta_date);
    serial_write(" mtime=");
    serial_write_dec(it->mtime);
    serial_write("\n");
    serial_write("photo: status ");
    serial_write(it->name);
    serial_write(" ");
    serial_write_dec((uint64_t)(sel + 1));
    serial_write("/");
    serial_write_dec((uint64_t)count);
    serial_write(" zoom ");
    serial_write_dec((uint64_t)zooms[zoom_idx]);
    serial_write("%\n");
    return have_image;
}

static void rebuild_view(void)
{
    view_dirty = 0;
    if (!have_image) { view_w = view_h = 0; return; }
    int quarter = (rot == 90 || rot == 270);
    int bw = quarter ? img_h : img_w;
    int bh = quarter ? img_w : img_h;
    int sw = bw * zooms[zoom_idx] / 100;
    int sh = bh * zooms[zoom_idx] / 100;
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;
    if (sw > P_MAXW) sw = P_MAXW;
    if (sh > P_MAXH) sh = P_MAXH;
    view_w = sw;
    view_h = sh;
    for (int y = 0; y < sh; y++) {
        int sy = y * bh / sh;
        for (int x = 0; x < sw; x++) {
            int sx = x * bw / sw;
            int ox, oy;
            if (rot == 0) { ox = sx; oy = sy; }
            else if (rot == 90) { ox = sy; oy = img_h - 1 - sx; }
            else if (rot == 180) { ox = img_w - 1 - sx; oy = img_h - 1 - sy; }
            else { ox = img_w - 1 - sy; oy = sx; }
            const uint8_t *p = &rgb[((size_t)oy * img_w + ox) * 3];
            view[y * sw + x] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
}

static void show_index(int i, const char *why)
{
    if (count == 0) return;
    if (i < 0) i = count - 1;
    if (i >= count) i = 0;
    sel = i;
    serial_write("photo: ");
    serial_write(why);
    serial_write(" ");
    serial_write_dec((uint64_t)sel);
    serial_write("\n");
    load_current();
    if (slideshow) slide_next = timer_ticks() + (uint64_t)slide_secs[slide_idx] * 100ULL;
}

static int savebuf_put32(int o, uint32_t v)
{
    savebuf[o] = (uint8_t)(v & 0xFF);
    savebuf[o + 1] = (uint8_t)((v >> 8) & 0xFF);
    savebuf[o + 2] = (uint8_t)((v >> 16) & 0xFF);
    savebuf[o + 3] = (uint8_t)((v >> 24) & 0xFF);
    return o + 4;
}

/* Write the currently rotated picture back to its own file as a 24-bit BMP.
 * The rotation angle is baked into the pixels, then the file is reloaded with
 * rot = 0: closing and reopening (or rebooting) therefore keeps the turn. */
static int save_current(void)
{
    if (!active || !have_image || sel < 0 || sel >= count) return 0;
    int quarter = (rot == 90 || rot == 270);
    int ow = quarter ? img_h : img_w;
    int oh = quarter ? img_w : img_h;
    int row_bytes = ((ow * 3 + 3) / 4) * 4;
    int img_size = row_bytes * oh;
    int total = 54 + img_size;
    if (ow < 1 || oh < 1 || total > (int)sizeof savebuf) {
        serial_write("photo: save failed size\n");
        return 0;
    }
    memset(savebuf, 0, 54);
    savebuf[0] = 'B'; savebuf[1] = 'M';
    savebuf_put32(2, (uint32_t)total);
    savebuf_put32(10, 54);
    savebuf_put32(14, 40);
    savebuf_put32(18, (uint32_t)ow);
    savebuf_put32(22, (uint32_t)oh);
    savebuf[26] = 1;
    savebuf[28] = 24;
    savebuf_put32(34, (uint32_t)img_size);
    int off = 54;
    for (int y = oh - 1; y >= 0; y--) {
        uint8_t *r = savebuf + off;
        int bi = 0;
        for (int x = 0; x < ow; x++) {
            int ox, oy;
            if (rot == 0) { ox = x; oy = y; }
            else if (rot == 90) { ox = y; oy = img_h - 1 - x; }
            else if (rot == 180) { ox = img_w - 1 - x; oy = img_h - 1 - y; }
            else { ox = img_w - 1 - y; oy = x; }
            const uint8_t *p = &rgb[((size_t)oy * img_w + ox) * 3];
            r[bi++] = p[2]; r[bi++] = p[1]; r[bi++] = p[0];
        }
        while (bi < row_bytes) r[bi++] = 0;
        off += row_bytes;
    }
    struct p_item *it = &items[sel];
    int64_t fd = vfs_open_flags(it->path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) { serial_write("photo: save failed open\n"); return 0; }
    int64_t w = vfs_write((int)fd, savebuf, (uint64_t)total);
    vfs_close((int)fd);
    if (w != total) { serial_write("photo: save failed write\n"); return 0; }
    int oldrot = rot;
    it->size = (uint32_t)total;
    it->fmt = 0;
    rot = 0;
    disk_save();
    load_current();
    serial_write("photo: saved ");
    serial_write(it->path);
    serial_write(" rot ");
    serial_write_dec((uint64_t)oldrot);
    serial_write("\n");
    return 1;
}

void photowin_open(const char *path)
{
    active = 1;
    fullscreen = 0;
    count = 0;
    sel = 0;
    have_image = 0;
    info_open = 0;
    slideshow = 0;
    rot = 0;
    zoom_idx = 2;
    sort_mode = 0;
    slide_idx = 0;
    slide_paused = 0;
    meta_desc[0] = '\0';
    meta_date[0] = '\0';
    view_dirty = 1;
    scrolled = 0;
    pcopy(dir, sizeof dir, "src");
    char want[P_NAME];
    want[0] = '\0';
    if (path && path[0]) {
        char clean[P_PATH];
        const char *p = path;
        if (p[0] == '/' || p[0] == '\\') p++;
        pcopy(clean, sizeof clean, p);
        split_dir(clean, dir, sizeof dir, want, sizeof want);
        if (dir[0] == '\0') pcopy(dir, sizeof dir, "");
    }
    scan_dir();
    if (want[0]) {
        int found = -1;
        for (int i = 0; i < count; i++)
            if (strcmp(items[i].name, want) == 0) { found = i; break; }
        if (found >= 0) sel = found;
    }
    serial_write("photo: opened ");
    serial_write(dir[0] ? dir : "(racine)");
    serial_write(" ");
    serial_write_dec((uint64_t)count);
    serial_write(" images\n");
    load_current();
}

int photowin_active(void) { return active; }
void photowin_set_fullscreen(int on)
{
    fullscreen = on ? 1 : 0;
    view_dirty = 1;
}
int photowin_wants_frame(void) { return active && slideshow; }
void photowin_close(void)
{
    if (!active) return;
    active = 0;
    slideshow = 0;
    serial_write("photo: closed\n");
}

int photowin_tick(void)
{
    if (!active || !slideshow || slide_paused || count <= 1) return 0;
    uint64_t now = timer_ticks();
    if (now < slide_next) return 0;
    slide_next = now + (uint64_t)slide_secs[slide_idx] * 100ULL;
    show_index(sel + 1, "slideshow next");
    return 1;
}

static void toggle_slideshow(void)
{
    slideshow = !slideshow;
    slide_paused = 0;
    if (slideshow) {
        slide_next = timer_ticks() + (uint64_t)slide_secs[slide_idx] * 100ULL;
        serial_write("photo: slideshow on\n");
    } else {
        serial_write("photo: slideshow off\n");
    }
    build_status();
}

static void toggle_pause(void)
{
    if (!slideshow) {
        serial_write("photo: pause ignored\n");
        return;
    }
    slide_paused = !slide_paused;
    if (slide_paused) {
        serial_write("photo: slideshow paused\n");
    } else {
        slide_next = timer_ticks() + (uint64_t)slide_secs[slide_idx] * 100ULL;
        serial_write("photo: slideshow resumed\n");
    }
    build_status();
}

void photowin_wheel(int delta)
{
    if (!active || count == 0 || delta == 0) return;
    int old = zoom_idx;
    if (delta > 0) { if (zoom_idx < 4) zoom_idx++; }
    else { if (zoom_idx > 0) zoom_idx--; }
    if (zoom_idx == old) return;
    view_dirty = 1;
    build_status();
    serial_write("photo: wheel delta=");
    serial_write_dec((uint64_t)(delta > 0 ? delta : -delta));
    serial_write(delta > 0 ? " up" : " down");
    serial_write(" zoom ");
    serial_write_dec((uint64_t)zooms[zoom_idx]);
    serial_write("\n");
    serial_write("photo: zoom ");
    serial_write_dec((uint64_t)zooms[zoom_idx]);
    serial_write("\n");
}

void photowin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) { photowin_close(); return; }
    if (count == 0) return;
    if (ch == '\t' || ch == 's' || ch == 'S') { show_index(sel + 1, "next"); return; }
    if (ch == '\b' || ch == 'z' || ch == 'Z') { show_index(sel - 1, "prev"); return; }
    if (ch == '+' || ch == '=') {
        if (zoom_idx < 4) zoom_idx++;
        view_dirty = 1; build_status();
        serial_write("photo: zoom "); serial_write_dec((uint64_t)zooms[zoom_idx]); serial_write("\n");
        return;
    }
    if (ch == '-' || ch == '_') {
        if (zoom_idx > 0) zoom_idx--;
        view_dirty = 1; build_status();
        serial_write("photo: zoom "); serial_write_dec((uint64_t)zooms[zoom_idx]); serial_write("\n");
        return;
    }
    if (ch == 'r' || ch == 'R') {
        rot = (rot + 90) % 360;
        view_dirty = 1; build_status();
        serial_write("photo: rotate "); serial_write_dec((uint64_t)rot); serial_write("\n");
        return;
    }
    if (ch == 19) { save_current(); return; }
    if (ch == ' ' || ch == 'd' || ch == 'D') { toggle_slideshow(); return; }
    if (ch == 'p' || ch == 'P') { toggle_pause(); return; }
    if (ch == 'i' || ch == 'I') {
        info_open = !info_open;
        serial_write("photo: info "); serial_write(info_path); serial_write("\n");
        return;
    }
    if (ch == 'o' || ch == 'O') { toggle_sort(); return; }
    if (ch == '[' || ch == ',') { interval_step(-1); return; }
    if (ch == ']' || ch == '.') { interval_step(1); return; }
    if (ch == 'c' || ch == 'C') { interval_cycle(); return; }
}

void photowin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)wh;
    (void)ww;
    if (!active) return;
    if (my >= wy + 8 && my < wy + 34) {
        if (mx >= wx + 12 && mx < wx + 104) { if (count) show_index(sel - 1, "prev"); return; }
        if (mx >= wx + 110 && mx < wx + 202) { if (count) show_index(sel + 1, "next"); return; }
        if (mx >= wx + 208 && mx < wx + 300) {
            rot = (rot + 270) % 360;
            view_dirty = 1; build_status();
            serial_write("photo: rotate left "); serial_write_dec((uint64_t)rot); serial_write("\n");
            return;
        }
        if (mx >= wx + 306 && mx < wx + 398) {
            rot = (rot + 90) % 360;
            view_dirty = 1; build_status();
            serial_write("photo: rotate right "); serial_write_dec((uint64_t)rot); serial_write("\n");
            return;
        }
        if (mx >= wx + 404 && mx < wx + 506) { save_current(); return; }
    }
    if (my >= wy + 42 && my < wy + 68) {
        if (mx >= wx + 12 && mx < wx + 56) {
            if (zoom_idx > 0) zoom_idx--;
            view_dirty = 1; build_status();
            serial_write("photo: zoom "); serial_write_dec((uint64_t)zooms[zoom_idx]); serial_write("\n");
            return;
        }
        if (mx >= wx + 62 && mx < wx + 106) {
            if (zoom_idx < 4) zoom_idx++;
            view_dirty = 1; build_status();
            serial_write("photo: zoom "); serial_write_dec((uint64_t)zooms[zoom_idx]); serial_write("\n");
            return;
        }
        if (mx >= wx + 112 && mx < wx + 206) { toggle_slideshow(); return; }
        if (mx >= wx + 212 && mx < wx + 312) { toggle_pause(); return; }
        if (mx >= wx + 318 && mx < wx + 362) { interval_set(0); return; }
        if (mx >= wx + 366 && mx < wx + 410) { interval_set(1); return; }
        if (mx >= wx + 414 && mx < wx + 466) { interval_set(2); return; }
        if (mx >= wx + 474 && mx < wx + 530) {
            info_open = !info_open;
            serial_write("photo: info "); serial_write(info_path); serial_write("\n");
            return;
        }
        if (mx >= wx + 538 && mx < wx + 616) { toggle_sort(); return; }
    }
    /* Click the bottom image thumbnails? Click lower area scrolls to next. */
    if (my >= wy + 82 && my < wy + 82 + 28 && mx >= wx + 12 && mx < wx + ww - 12) {
        scrolled = !scrolled;
    }
}

void photowin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0x20, 0x24, 0x2A));
    if (fullscreen) {
        int ax = x, ay = y, aw = w, ah = h;
        if (aw < 1) aw = 1;
        if (ah < 1) ah = 1;
        gfx_fill(ax, ay, aw, ah, gfx_rgb(0x08, 0x0A, 0x0D));
        if (view_dirty) rebuild_view();
        if (have_image && view_w > 0 && view_h > 0) {
            int dw = view_w, dh = view_h;
            if (dw > aw) { dh = dh * aw / dw; dw = aw; }
            if (dh > ah) { dw = dw * ah / dh; dh = ah; }
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            int dx = ax + (aw - dw) / 2;
            int dy = ay + (ah - dh) / 2;
            if (dw == view_w && dh == view_h)
                gfx_blit_surface(view, dx, dy, view_w, view_h, view_w);
            else
                gfx_blit_surface_scaled(view, view_w, view_h, dx, dy, dw, dh);
        }
        /* Fullscreen caption: file name and picture number stay visible. */
        gfx_fill(x, y + h - 36, w, 36, gfx_rgb(0x12, 0x15, 0x1B));
        if (sel >= 0 && sel < count) {
            char cap[160]; int cn = 0;
            const char *nm = items[sel].name;
            for (int i = 0; nm[i] && cn < 70; i++) cap[cn++] = nm[i];
            cap[cn++] = ' '; cap[cn++] = ' ';
            cap[cn++] = '(';
            char nb[12]; int nl = 0; unsigned v = (unsigned)(sel + 1);
            if (v == 0) nb[nl++] = '0';
            while (v > 0 && nl < 11) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
            while (nl > 0 && cn < 100) cap[cn++] = nb[--nl];
            cap[cn++] = '/'; nl = 0; v = (unsigned)count;
            if (v == 0) nb[nl++] = '0';
            while (v > 0 && nl < 11) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
            while (nl > 0 && cn < 120) cap[cn++] = nb[--nl];
            cap[cn++] = ')'; cap[cn++] = ' '; cap[cn++] = ' ';
            const char *z = "Zoom ";
            while (*z && cn < 140) cap[cn++] = *z++;
            nl = 0; v = (unsigned)zooms[zoom_idx];
            if (v == 0) nb[nl++] = '0';
            while (v > 0 && nl < 11) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
            while (nl > 0 && cn < 150) cap[cn++] = nb[--nl];
            cap[cn++] = '%'; cap[cn] = '\0';
            gfx_text_ui_ellipsis(x + 14, y + h - 24, cap, w - 28, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_text_ui(x + w - 14 - gfx_text_ui_width("F11 quitter"), y + h - 24, "F11 quitter", gfx_rgb(0xB8, 0xC0, 0xCC));
        }
        return;
    }
    /* Two-row toolbar: browse, rotate left/right and save first; zoom,
     * slideshow, info, sort and interval second. */
    gfx_fill(x, y, w, 76, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 75, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    struct { int bx, bw, row; const char *label; } btns[] = {
        { 12, 92, 0, tr("photos_prev") },
        { 110, 92, 0, tr("photos_next") },
        { 208, 92, 0, tr("photos_rotate_left") },
        { 306, 92, 0, tr("photos_rotate_right") },
        { 404, 102, 0, tr("photos_save") },
        { 12, 44, 1, "-" },
        { 62, 44, 1, "+" },
        { 112, 94, 1, tr("photos_slideshow") },
        { 212, 100, 1, slide_paused ? tr("photos_resume") : tr("photos_pause") },
        { 318, 44, 1, "3 s" },
        { 366, 44, 1, "5 s" },
        { 414, 52, 1, "10 s" },
        { 474, 56, 1, tr("photos_info") },
        { 538, 78, 1, sort_mode ? "Tri: Date" : "Tri: Nom" },
    };
    for (int i = 0; i < 14; i++) {
        if (btns[i].bx >= w) break;
        int bw = btns[i].bw;
        if (btns[i].bx + bw > w - 10) bw = w - 10 - btns[i].bx;
        if (bw < 20) continue;
        int by = y + (btns[i].row ? 42 : 8);
        gfx_fill(x + btns[i].bx, by, bw, 28, gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + btns[i].bx, by, bw, 28, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui_ellipsis(x + btns[i].bx + 8, by + 7, btns[i].label,
                             bw - 14, gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (slideshow)
        gfx_text_ui(x + w - 126, y + 49,
                    slide_paused ? tr("photos_paused") : tr("photos_on"),
                    slide_paused ? gfx_rgb(0xB0, 0x5A, 0x00) : gfx_rgb(0x10, 0x7C, 0x10));

    /* Picture area */
    int ax = x + 12, ay = y + 84, aw = w - 24, ah = h - 84 - 38;
    if (aw < 1) aw = 1;
    if (ah < 1) ah = 1;
    gfx_fill(ax, ay, aw, ah, gfx_rgb(0x14, 0x17, 0x1C));
    if (view_dirty) rebuild_view();
    if (have_image && view_w > 0 && view_h > 0) {
        int dw = view_w, dh = view_h;
        if (dw > aw) { dh = dh * aw / dw; dw = aw; }
        if (dh > ah) { dw = dw * ah / dh; dh = ah; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int dx = ax + (aw - dw) / 2;
        int dy = ay + (ah - dh) / 2;
        if (dw == view_w && dh == view_h)
            gfx_blit_surface(view, dx, dy, view_w, view_h, view_w);
        else
            gfx_blit_surface_scaled(view, view_w, view_h, dx, dy, dw, dh);
    } else {
        gfx_text_ui(ax + 16, ay + 16, tr("photos_empty"), gfx_rgb(0xC0, 0xC0, 0xC0));
    }

    /* Info overlay */
    if (info_open) {
        int ix = ax + 12, iy = ay + 12, iw = w - 60 < 420 ? w - 60 : 420, ih = 168;
        if (iw < 180) iw = 180;
        gfx_fill(ix, iy, iw, ih, gfx_rgb(0xF6, 0xF7, 0xF9));
        gfx_frame(ix, iy, iw, ih, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui_bold(ix + 12, iy + 10, tr("photos_info_title"), gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui_ellipsis(ix + 12, iy + 34, info_path, iw - 24, gfx_rgb(0x1A, 0x1A, 0x1A));
        char line[64]; int n = 0;
        const char *lab = tr("photos_dims");
        for (int i = 0; lab[i] && n < 30; i++) line[n++] = lab[i];
        line[n++] = ' ';
        char tbuf[12];
        int tl = 0, v = img_w;
        if (v == 0) tbuf[tl++] = '0';
        while (v > 0) { tbuf[tl++] = (char)('0' + v % 10); v /= 10; }
        while (tl > 0) line[n++] = tbuf[--tl];
        line[n++] = 'x';
        tl = 0; v = img_h;
        if (v == 0) tbuf[tl++] = '0';
        while (v > 0) { tbuf[tl++] = (char)('0' + v % 10); v /= 10; }
        while (tl > 0) line[n++] = tbuf[--tl];
        line[n] = '\0';
        gfx_text_ui(ix + 12, iy + 56, line, gfx_rgb(0x1A, 0x1A, 0x1A));
        n = 0;
        const char *fl = tr("photos_format");
        for (int i = 0; fl[i] && n < 24; i++) line[n++] = fl[i];
        line[n++] = ' ';
        for (const char *p = fmt_name(img_fmt); *p && n < 50; p++) line[n++] = *p;
        line[n] = '\0';
        gfx_text_ui(ix + 12, iy + 76, line, gfx_rgb(0x5C, 0x5C, 0x5C));
        if (sel >= 0 && sel < count) {
            n = 0;
            const char *sl = tr("photos_size");
            for (int i = 0; sl[i] && n < 24; i++) line[n++] = sl[i];
            line[n++] = ' ';
            unsigned v = items[sel].size;
            char tmp[12]; int t = 0;
            if (v == 0) tmp[t++] = '0';
            while (v > 0 && t < 11) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
            while (t > 0 && n < 52) line[n++] = tmp[--t];
            line[n++] = ' '; line[n++] = 'o'; line[n++] = 'c'; line[n++] = 't';
            line[n++] = 's'; line[n] = '\0';
            gfx_text_ui(ix + 12, iy + 96, line, gfx_rgb(0x5C, 0x5C, 0x5C));
        }
        if (meta_desc[0])
            gfx_text_ui_ellipsis(ix + 12, iy + 116, meta_desc, iw - 24, gfx_rgb(0x1A, 0x1A, 0x1A));
        char dl[64]; int dn = 0;
        const char *dpre = "Date : ";
        while (*dpre) dl[dn++] = *dpre++;
        for (int i = 0; meta_date[i] && dn < 60; i++) dl[dn++] = meta_date[i];
        dl[dn] = '\0';
        gfx_text_ui(ix + 12, iy + 136, dl, gfx_rgb(0x5C, 0x5C, 0x5C));
    }

    /* Status bar */
    gfx_fill(x, y + h - 38, w, 38, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 38, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_text_ui_ellipsis(x + 12, y + h - 28, status, w - 24, gfx_rgb(0x1A, 0x1A, 0x1A));
    (void)scrolled;
}
