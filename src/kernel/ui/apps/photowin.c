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
#include "mouse.h"
#include "settings.h"
#include "win11.h"

#include "user/inflate.h"
#include "user/jpeg.h"

#define P_MAX      40
#define P_NAME     64
#define P_PATH     96
#define P_MAXW     640
#define P_MAXH     480
#define P_FILE_MAX 1000000
#define P_RAW_MAX  (P_MAXH * (1 + P_MAXW * 4) + 4096)
#define PHOTO_BAR  110          /* three command rows: navigation, view, edits */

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

/* Lot 33: flip, crop and the mouse crop tool. Flips and an applied crop are
 * baked into the raw rgb buffer at once, so save_current only has to bake the
 * rotation as before; the file then holds every transform. */
static int flip_h_state;
static int flip_v_state;
static int crop_mode;
static int crop_active;
static int crop_drag;          /* 0 none, 1 move, 2 new, 3..10 handles */
static int crop_anchor_x, crop_anchor_y;
static int crop_orig_x0, crop_orig_y0, crop_orig_x1, crop_orig_y1;
static int crop_x0, crop_y0, crop_x1, crop_y1;
static int ptr_down;
static int last_img_x, last_img_y, last_img_w, last_img_h;
static int last_img_bw, last_img_bh;
static const int zooms[] = { 50, 75, 100, 150, 200 };
/* Lot applis 0.1.641: colour effects (undoable before saving), real resize
 * and "set as desktop background". The effect snapshot lets the Normal button
 * restore the pixels; crop, flip, resize and a new file drop it. */
static int effect_mode;         /* 0 normal, 1 black and white, 2 sepia */
static int backup_valid;
static uint8_t rgb_backup[P_MAXW * P_MAXH * 3];
/* Lot 0.1.862 : effets non destructifs sur toute transformation (le fond
 * sans effet est garde dans rgb_backup), redimensionnement libre en pixels
 * et recadrage a ratio fixe. */
static int resize_mode;         /* boite de dimension libre en pixels */
static int resize_focus;        /* 0 largeur, 1 hauteur */
static int resize_w, resize_h;
static int resize_fresh;        /* premier chiffre remplace la valeur */
static int crop_ratio;          /* 0 libre, 1 1:1, 2 4:3, 3 16:9 */
static const char *crop_ratio_names[4] = { "libre", "1:1", "4:3", "16:9" };
static const int crop_ratio_w[4] = { 0, 1, 4, 16 };
static const int crop_ratio_h[4] = { 0, 1, 3, 9 };
static void photo_effect_pixels(int mode);
static void photo_resize_wh(int nw, int nh);
static void build_status(void);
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

static char exif_make[32];
static char exif_model[32];
static char exif_date[24];

static uint16_t exif_rd16(const uint8_t *p, int le)
{
    return le ? (uint16_t)(p[0] | ((uint16_t)p[1] << 8))
              : (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t exif_rd32(const uint8_t *p, int le)
{
    return le ? ((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24))
              : (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]);
}

static void exif_copy_ascii(const uint8_t *t, int tlen, uint32_t off, uint32_t cnt, char *out, int cap)
{
    if (off >= (uint32_t)tlen || cap < 2) return;
    int n = 0;
    for (uint32_t i = 0; i < cnt && off + i < (uint32_t)tlen && n < cap - 1; i++) {
        uint8_t c = t[off + i];
        if (c == 0) break;
        if (c < 32 || c > 126) c = ' ';
        out[n++] = (char)c;
    }
    out[n] = '\0';
}

static void exif_parse_ifd(const uint8_t *t, int tlen, uint32_t off, int le, int is_exif)
{
    if (off == 0 || off + 2 > (uint32_t)tlen) return;
    uint16_t n = exif_rd16(t + off, le);
    uint32_t p = off + 2;
    for (uint16_t i = 0; i < n; i++, p += 12) {
        if (p + 12 > (uint32_t)tlen) break;
        uint16_t tag = exif_rd16(t + p, le);
        uint16_t type = exif_rd16(t + p + 2, le);
        uint32_t cnt = exif_rd32(t + p + 4, le);
        if (is_exif) {
            if (tag == 0x9003 && type == 2) {
                uint32_t o = cnt <= 4 ? p + 8 : exif_rd32(t + p + 8, le);
                exif_copy_ascii(t, tlen, o, cnt, exif_date, (int)sizeof exif_date);
            }
        } else {
            if (tag == 0x010F && type == 2) {
                uint32_t o = cnt <= 4 ? p + 8 : exif_rd32(t + p + 8, le);
                exif_copy_ascii(t, tlen, o, cnt, exif_make, (int)sizeof exif_make);
            } else if (tag == 0x0110 && type == 2) {
                uint32_t o = cnt <= 4 ? p + 8 : exif_rd32(t + p + 8, le);
                exif_copy_ascii(t, tlen, o, cnt, exif_model, (int)sizeof exif_model);
            } else if (tag == 0x0132 && type == 2 && !exif_date[0]) {
                uint32_t o = cnt <= 4 ? p + 8 : exif_rd32(t + p + 8, le);
                exif_copy_ascii(t, tlen, o, cnt, exif_date, (int)sizeof exif_date);
            } else if (tag == 0x8769 && type == 4) {
                exif_parse_ifd(t, tlen, exif_rd32(t + p + 8, le), le, 1);
            }
        }
    }
}

static void exif_parse_app1(const uint8_t *d, int len)
{
    if (len < 20 || d[0] != 'E' || d[1] != 'x' || d[2] != 'i' || d[3] != 'f') return;
    const uint8_t *t = d + 6;
    int tlen = len - 6;
    int le;
    if (t[0] == 'I' && t[1] == 'I') le = 1;
    else if (t[0] == 'M' && t[1] == 'M') le = 0;
    else return;
    if (exif_rd16(t + 2, le) != 42) return;
    uint32_t ifd0 = exif_rd32(t + 4, le);
    exif_parse_ifd(t, tlen, ifd0, le, 0);
}

static void jpeg_meta_parse(const uint8_t *d, int len)
{
    jpg_bits = 0; jpg_comp = 0;
    exif_make[0] = '\0'; exif_model[0] = '\0'; exif_date[0] = '\0';
    if (len < 4 || d[0] != 0xFF || d[1] != 0xD8) return;
    int i = 2;
    int got_sof = 0;
    while (i + 4 < len) {
        if (d[i] != 0xFF) { i++; continue; }
        uint8_t m = d[i + 1];
        if (m == 0xFF) { i++; continue; }
        if (m == 0xD9 || m == 0xDA) break;
        int seg = (d[i + 2] << 8) | d[i + 3];
        if (seg < 2) break;
        if (m == 0xE1 && i + 4 + seg <= len) {
            exif_parse_app1(d + i + 4, seg - 2);
        }
        if (!got_sof && ((m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) ||
            (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF))) {
            if (i + 9 < len) {
                jpg_bits = d[i + 4];
                jpg_comp = d[i + 9];
            }
            got_sof = 1;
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
    if (effect_mode == 1) pappend("  Effet N&B");
    else if (effect_mode == 2) pappend("  Effet Sepia");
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
    crop_mode = 0; crop_active = 0; crop_drag = 0; ptr_down = 0;
    flip_h_state = 0; flip_v_state = 0;
    effect_mode = 0; backup_valid = 0; resize_mode = 0; crop_ratio = 0;
    last_img_x = last_img_y = last_img_w = last_img_h = 0;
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
        memcpy(rgb_backup, rgb, (size_t)img_w * img_h * 3);
        backup_valid = 1;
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
    serial_write("photo: exif ");
    serial_write(it->path);
    serial_write(" make=");
    serial_write(exif_make[0] ? exif_make : "inconnu");
    serial_write(" model=");
    serial_write(exif_model[0] ? exif_model : "inconnu");
    serial_write(" date=");
    serial_write(exif_date[0] ? exif_date : "inconnue");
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

static void view_dims(int *bw, int *bh)
{
    int quarter = (rot == 90 || rot == 270);
    *bw = quarter ? img_h : img_w;
    *bh = quarter ? img_w : img_h;
}

static void oriented_to_raw(int sx, int sy, int *ox, int *oy)
{
    if (rot == 0) { *ox = sx; *oy = sy; }
    else if (rot == 90) { *ox = sy; *oy = img_h - 1 - sx; }
    else if (rot == 180) { *ox = img_w - 1 - sx; *oy = img_h - 1 - sy; }
    else { *ox = img_w - 1 - sy; *oy = sx; }
}

static void raw_to_oriented(int ox, int oy, int *sx, int *sy)
{
    if (rot == 0) { *sx = ox; *sy = oy; }
    else if (rot == 90) { *sx = img_h - 1 - oy; *sy = ox; }
    else if (rot == 180) { *sx = img_w - 1 - ox; *sy = img_h - 1 - oy; }
    else { *sx = oy; *sy = img_w - 1 - ox; }
}

static void photo_flip(int horizontal)
{
    if (!active || !have_image) return;
    size_t bn = (size_t)img_w * img_h * 3;
    if (backup_valid) memcpy(rgb, rgb_backup, bn);
    int bw, bh;
    view_dims(&bw, &bh);
    for (int oy = 0; oy < img_h; oy++) {
        for (int ox = 0; ox < img_w; ox++) {
            int sx, sy;
            raw_to_oriented(ox, oy, &sx, &sy);
            int tsx = horizontal ? bw - 1 - sx : sx;
            int tsy = horizontal ? sy : bh - 1 - sy;
            int tx, ty;
            oriented_to_raw(tsx, tsy, &tx, &ty);
            int di = (oy * img_w + ox) * 3;
            int si = (ty * img_w + tx) * 3;
            if (di < si) {
                uint8_t t0 = rgb[di], t1 = rgb[di + 1], t2 = rgb[di + 2];
                rgb[di] = rgb[si]; rgb[di + 1] = rgb[si + 1]; rgb[di + 2] = rgb[si + 2];
                rgb[si] = t0; rgb[si + 1] = t1; rgb[si + 2] = t2;
            }
        }
    }
    if (horizontal) flip_h_state = !flip_h_state;
    else flip_v_state = !flip_v_state;
    memcpy(rgb_backup, rgb, bn);
    backup_valid = 1;
    if (effect_mode) {
        photo_effect_pixels(effect_mode);
        serial_write(effect_mode == 1 ? "photo: effect kept bw\n" : "photo: effect kept sepia\n");
    }
    view_dirty = 1;
    build_status();
    if (horizontal) {
        serial_write("photo: flip horizontal ");
        serial_write_dec((uint64_t)flip_h_state);
        serial_write("\n");
    } else {
        serial_write("photo: flip vertical ");
        serial_write_dec((uint64_t)flip_v_state);
        serial_write("\n");
    }
}

static uint8_t photo_clamp8(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Applique un effet depuis rgb_backup (pixels sans effet) vers rgb. */
static void photo_effect_pixels(int mode)
{
    size_t n = (size_t)img_w * img_h;
    if (mode == 0) {
        memcpy(rgb, rgb_backup, n * 3);
        return;
    }
    for (size_t i = 0; i < n; i++) {
        int r = rgb_backup[i * 3], g = rgb_backup[i * 3 + 1], b = rgb_backup[i * 3 + 2];
        if (mode == 1) {
            int y = (77 * r + 150 * g + 29 * b) >> 8;
            rgb[i * 3] = rgb[i * 3 + 1] = rgb[i * 3 + 2] = (uint8_t)y;
        } else {
            rgb[i * 3]     = photo_clamp8((393 * r + 769 * g + 189 * b) >> 10);
            rgb[i * 3 + 1] = photo_clamp8((349 * r + 686 * g + 168 * b) >> 10);
            rgb[i * 3 + 2] = photo_clamp8((272 * r + 534 * g + 131 * b) >> 10);
        }
    }
}

static void photo_effect_toggle(int mode)
{
    if (!active || !have_image) { serial_write("photo: effect ignored\n"); return; }
    int next = (effect_mode == mode) ? 0 : mode;
    size_t n = (size_t)img_w * img_h * 3;
    if (!backup_valid) {
        memcpy(rgb_backup, rgb, n);
        backup_valid = 1;
    }
    /* Toujours recalcule depuis l'image sans effet : les effets restent non
     * destructifs, y compris apres recadrage, retournement ou redimensionnement. */
    memcpy(rgb, rgb_backup, n);
    if (next != 0) photo_effect_pixels(next);
    effect_mode = next;
    view_dirty = 1;
    build_status();
    serial_write(next == 0 ? "photo: effect normal\n" :
                 next == 1 ? "photo: effect bw\n" : "photo: effect sepia\n");
}

static void photo_resize_open(void)
{
    if (!active || !have_image) { serial_write("photo: resize ignored\n"); return; }
    int bw, bh;
    view_dims(&bw, &bh);
    resize_w = bw;
    resize_h = bh;
    resize_focus = 0;
    resize_fresh = 1;
    resize_mode = 1;
    serial_write("photo: resize dialog open\n");
    build_status();
}

static void photo_i2s(int v, char *out)
{
    char t[12]; int tn = 0;
    if (v == 0) t[tn++] = '0';
    while (v > 0 && tn < 11) { t[tn++] = (char)('0' + v % 10); v /= 10; }
    int n = 0;
    while (tn > 0) out[n++] = t[--tn];
    out[n] = '\0';
}

static void photo_resize_wh(int nw, int nh)
{
    if (!active || !have_image) { serial_write("photo: resize ignored\n"); return; }
    int bw, bh;
    view_dims(&bw, &bh);
    if (nw < 8 || nh < 8 || nw > P_MAXW || nh > P_MAXH ||
        (size_t)nw * (size_t)nh * 3 > sizeof raw) {
        serial_write("photo: resize refused\n");
        return;
    }
    size_t bn = (size_t)img_w * img_h * 3;
    if (backup_valid) memcpy(rgb, rgb_backup, bn);
    int ow = img_w, oh = img_h;
    for (int dy = 0; dy < nh; dy++) {
        int sy = dy * bh / nh;
        for (int dx = 0; dx < nw; dx++) {
            int sx = dx * bw / nw;
            int ox, oy;
            if (rot == 0) { ox = sx; oy = sy; }
            else if (rot == 90) { ox = sy; oy = img_h - 1 - sx; }
            else if (rot == 180) { ox = img_w - 1 - sx; oy = img_h - 1 - sy; }
            else { ox = img_w - 1 - sy; oy = sx; }
            const uint8_t *p = &rgb[((size_t)oy * img_w + ox) * 3];
            uint8_t *d = &raw[((size_t)dy * nw + dx) * 3];
            d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
        }
    }
    memcpy(rgb, raw, (size_t)nw * (size_t)nh * 3);
    img_w = nw;
    img_h = nh;
    rot = 0;
    memcpy(rgb_backup, rgb, (size_t)nw * nh * 3);
    backup_valid = 1;
    if (effect_mode) {
        photo_effect_pixels(effect_mode);
        serial_write(effect_mode == 1 ? "photo: effect kept bw\n" : "photo: effect kept sepia\n");
    }
    view_dirty = 1;
    build_status();
    serial_write("photo: resize ");
    serial_write_dec((uint64_t)ow);
    serial_write("x");
    serial_write_dec((uint64_t)oh);
    serial_write(" -> ");
    serial_write_dec((uint64_t)nw);
    serial_write("x");
    serial_write_dec((uint64_t)nh);
    serial_write("\n");
}

static void photo_resize(int pct)
{
    if (!active || !have_image) { serial_write("photo: resize ignored\n"); return; }
    int bw, bh;
    view_dims(&bw, &bh);
    photo_resize_wh(bw * pct / 100, bh * pct / 100);
}

static void photo_wallpaper(void)
{
    if (!active || !have_image || sel < 0 || sel >= count) {
        serial_write("photo: wallpaper ignored\n");
        return;
    }
    const char *p = items[sel].path;
    settings_wall_image_set(p);
    serial_write("photo: wallpaper ");
    serial_write(p);
    serial_write("\n");
}

static void crop_enter(void)
{
    if (!have_image) return;
    crop_mode = 1;
    crop_active = 0;
    crop_drag = 0;
    ptr_down = 0;
    serial_write("photo: crop mode on\n");
    build_status();
}

static void crop_apply(void)
{
    if (!have_image) { serial_write("photo: crop ignored\n"); return; }
    int bw, bh;
    view_dims(&bw, &bh);
    int x0 = crop_x0, y0 = crop_y0, x1 = crop_x1, y1 = crop_y1;
    if (!crop_active || x1 <= x0 || y1 <= y0) {
        serial_write("photo: crop ignored\n");
        return;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > bw) x1 = bw;
    if (y1 > bh) y1 = bh;
    int cw = x1 - x0, ch = y1 - y0;
    if (cw < 1 || ch < 1) { serial_write("photo: crop ignored\n"); return; }
    if (crop_ratio != 0) {
        int rw = crop_ratio_w[crop_ratio], rh = crop_ratio_h[crop_ratio];
        int cw2 = cw, ch2 = (int)(((long long)cw * rh) / rw);
        if (ch2 > bh) { ch2 = bh; cw2 = (int)(((long long)ch2 * rw) / rh); }
        if (cw2 > bw) { cw2 = bw; ch2 = (int)(((long long)cw2 * rh) / rw); }
        if (ch2 > bh) ch2 = bh;
        if (cw2 < 1) cw2 = 1;
        if (ch2 < 1) ch2 = 1;
        x1 = x0 + cw2;
        if (x1 > bw) { x1 = bw; x0 = bw - cw2; if (x0 < 0) x0 = 0; }
        y1 = y0 + ch2;
        if (y1 > bh) { y1 = bh; y0 = bh - ch2; if (y0 < 0) y0 = 0; }
        cw = x1 - x0; ch = y1 - y0;
        serial_write("photo: crop ratio ");
        serial_write(crop_ratio_names[crop_ratio]);
        serial_write("\n");
    }
    size_t bcn = (size_t)img_w * img_h * 3;
    if (backup_valid) memcpy(rgb, rgb_backup, bcn);
    /* raw[] is free between decodes and is larger than the rgb plane. */
    for (int cy = 0; cy < ch; cy++) {
        for (int cx = 0; cx < cw; cx++) {
            int ox, oy;
            oriented_to_raw(x0 + cx, y0 + cy, &ox, &oy);
            if (ox < 0) ox = 0;
            if (oy < 0) oy = 0;
            if (ox >= img_w) ox = img_w - 1;
            if (oy >= img_h) oy = img_h - 1;
            const uint8_t *p = &rgb[((size_t)oy * img_w + ox) * 3];
            uint8_t *d = &raw[((size_t)cy * cw + cx) * 3];
            d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
        }
    }
    memcpy(rgb, raw, (size_t)cw * ch * 3);
    img_w = cw;
    img_h = ch;
    rot = 0;
    memcpy(rgb_backup, rgb, (size_t)cw * ch * 3);
    backup_valid = 1;
    if (effect_mode) {
        photo_effect_pixels(effect_mode);
        serial_write(effect_mode == 1 ? "photo: effect kept bw\n" : "photo: effect kept sepia\n");
    }
    crop_active = 0;
    crop_mode = 0;
    crop_drag = 0;
    ptr_down = 0;
    view_dirty = 1;
    build_status();
    serial_write("photo: crop applied x0=");
    serial_write_dec((uint64_t)x0);
    serial_write(" y0=");
    serial_write_dec((uint64_t)y0);
    serial_write(" x1=");
    serial_write_dec((uint64_t)x1);
    serial_write(" y1=");
    serial_write_dec((uint64_t)y1);
    serial_write(" size=");
    serial_write_dec((uint64_t)cw);
    serial_write("x");
    serial_write_dec((uint64_t)ch);
    serial_write("\n");
}

static void crop_cancel(void)
{
    crop_mode = 0;
    crop_active = 0;
    crop_drag = 0;
    ptr_down = 0;
    serial_write("photo: crop canceled\n");
    build_status();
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
    int oldfh = flip_h_state;
    int oldfv = flip_v_state;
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
    serial_write("photo: saved transforms rot=");
    serial_write_dec((uint64_t)oldrot);
    serial_write(" flipH=");
    serial_write_dec((uint64_t)oldfh);
    serial_write(" flipV=");
    serial_write_dec((uint64_t)oldfv);
    serial_write(" size=");
    serial_write_dec((uint64_t)ow);
    serial_write("x");
    serial_write_dec((uint64_t)oh);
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
    if (resize_mode) {
        if (ch == 27) {
            resize_mode = 0;
            serial_write("photo: resize cancel\n");
            build_status();
            return;
        }
        if (ch == '\t') { resize_focus = resize_focus ? 0 : 1; resize_fresh = 1; return; }
        if (ch == '\n' || ch == '\r') {
            resize_mode = 0;
            photo_resize_wh(resize_w, resize_h);
            return;
        }
        if (ch == '\b' || ch == 127) {
            int *v = resize_focus ? &resize_h : &resize_w;
            *v /= 10;
            if (*v < 1) *v = 1;
            resize_fresh = 1;
            return;
        }
        if (ch >= '0' && ch <= '9') {
            int *v = resize_focus ? &resize_h : &resize_w;
            int mx = resize_focus ? P_MAXH : P_MAXW;
            if (resize_fresh) { *v = 0; resize_fresh = 0; }
            int nv = *v * 10 + (ch - '0');
            if (nv > mx) nv = mx;
            *v = nv;
            return;
        }
        return;
    }
    if (ch == 27) {
        if (crop_mode) { crop_cancel(); return; }
        photowin_close();
        return;
    }
    if (ch == 'q' || ch == 'Q') { photowin_close(); return; }
    if (count == 0) return;
    if (ch == '\n' || ch == '\r') {
        if (crop_mode) crop_apply();
        return;
    }
    if (ch == 'h' || ch == 'H') { photo_flip(1); return; }
    if (ch == 'v' || ch == 'V') { photo_flip(0); return; }
    if (ch == 'b' || ch == 'B') { photo_effect_toggle(1); return; }
    if (ch == 'e' || ch == 'E') { photo_effect_toggle(2); return; }
    if (ch == '9') { photo_resize(50); return; }
    if (ch == '0') { photo_resize(200); return; }
    if (ch == 'w' || ch == 'W') { photo_wallpaper(); return; }
    if (ch == 0x1D) { show_index(sel + 1, "next"); return; }   /* fleche droite */
    if (ch == 0x1C) { show_index(sel - 1, "prev"); return; }   /* fleche gauche */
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

static int crop_map_point(int mx, int my, int *bx, int *by)
{
    if (last_img_w <= 0 || last_img_h <= 0) return 0;
    int bw, bh;
    view_dims(&bw, &bh);
    int x = (mx - last_img_x) * bw / last_img_w;
    int y = (my - last_img_y) * bh / last_img_h;
    if (x < 0) x = 0;
    if (x > bw) x = bw;
    if (y < 0) y = 0;
    if (y > bh) y = bh;
    *bx = x;
    *by = y;
    return 1;
}

static int crop_screen_rect(int *sx0, int *sy0, int *sx1, int *sy1)
{
    if (!crop_active || last_img_w <= 0 || last_img_h <= 0) return 0;
    int bw, bh;
    view_dims(&bw, &bh);
    if (bw <= 0 || bh <= 0) return 0;
    *sx0 = last_img_x + crop_x0 * last_img_w / bw;
    *sy0 = last_img_y + crop_y0 * last_img_h / bh;
    *sx1 = last_img_x + crop_x1 * last_img_w / bw;
    *sy1 = last_img_y + crop_y1 * last_img_h / bh;
    return 1;
}

static void crop_handle_pos(int h, int*x, int*y)
{
    int x0, y0, x1, y1;
    if (!crop_screen_rect(&x0, &y0, &x1, &y1)) { *x = -1000; *y = -1000; return; }
    int mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
    switch (h) {
    case 0: *x = x0; *y = y0; break;
    case 1: *x = mx; *y = y0; break;
    case 2: *x = x1; *y = y0; break;
    case 3: *x = x1; *y = my; break;
    case 4: *x = x1; *y = y1; break;
    case 5: *x = mx; *y = y1; break;
    case 6: *x = x0; *y = y1; break;
    default: *x = x0; *y = my; break;
    }
}

void photowin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)wh;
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
        if (mx >= wx + 512 && mx < wx + 604) {
            if (crop_mode) crop_apply(); else crop_enter();
            return;
        }
        if (mx >= wx + 610 && mx < wx + 680) { photo_flip(1); return; }
        if (mx >= wx + 686 && mx < wx + 756) { photo_flip(0); return; }
    }
    if (my >= wy + 76 && my < wy + 102) {
        if (mx >= wx + 12 && mx < wx + 96) { photo_effect_toggle(1); return; }
        if (mx >= wx + 102 && mx < wx + 186) { photo_effect_toggle(2); return; }
        if (mx >= wx + 192 && mx < wx + 252) { photo_resize(50); return; }
        if (mx >= wx + 258 && mx < wx + 318) { photo_resize(200); return; }
        if (mx >= wx + 324 && mx < wx + 464) { photo_wallpaper(); return; }
        if (mx >= wx + 470 && mx < wx + 554) { photo_resize_open(); return; }
        if (mx >= wx + 560 && mx < wx + 664) {
            crop_ratio = (crop_ratio + 1) & 3;
            serial_write("photo: crop ratio select ");
            serial_write(crop_ratio_names[crop_ratio]);
            serial_write("\n");
            return;
        }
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
    if (crop_mode) {
        if (last_img_w > 0 && my >= wy + PHOTO_BAR + 6 &&
            mx >= last_img_x - 10 && mx <= last_img_x + last_img_w + 10 &&
            my >= last_img_y - 10 && my <= last_img_y + last_img_h + 10) {
            int bx, by;
            if (!crop_map_point(mx, my, &bx, &by)) return;
            int srx0 = 0, sry0 = 0, srx1 = 0, sry1 = 0;
            int valid = crop_screen_rect(&srx0, &sry0, &srx1, &sry1) &&
                        crop_x1 > crop_x0 && crop_y1 > crop_y0;
            int handle = -1;
            if (valid) {
                for (int h = 0; h < 8; h++) {
                    int hx, hy;
                    crop_handle_pos(h, &hx, &hy);
                    int dx = mx - hx, dy = my - hy;
                    if (dx < 0) dx = -dx;
                    if (dy < 0) dy = -dy;
                    if (dx <= 8 && dy <= 8) { handle = h; break; }
                }
            }
            crop_orig_x0 = crop_x0;
            crop_orig_y0 = crop_y0;
            crop_orig_x1 = crop_x1;
            crop_orig_y1 = crop_y1;
            crop_anchor_x = bx;
            crop_anchor_y = by;
            if (handle >= 0) {
                crop_drag = 3 + handle;
            } else if (valid && mx > srx0 + 2 && mx < srx1 - 2 &&
                       my > sry0 + 2 && my < sry1 - 2) {
                crop_drag = 1;
            } else {
                crop_drag = 2;
                crop_x0 = crop_x1 = bx;
                crop_y0 = crop_y1 = by;
                crop_active = 1;
            }
            ptr_down = 1;
        }
        return;
    }
    /* Click the bottom image thumbnails? Click lower area scrolls to next. */
    if (my >= wy + PHOTO_BAR + 6 && my < wy + PHOTO_BAR + 34 && mx >= wx + 12 && mx < wx + ww - 12) {
        scrolled = !scrolled;
    }
}

void photowin_drag(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)wx; (void)wy; (void)ww; (void)wh;
    if (!active || !crop_mode || !ptr_down || crop_drag == 0) return;
    int bx, by;
    if (!crop_map_point(mx, my, &bx, &by)) return;
    int bw, bh;
    view_dims(&bw, &bh);
    if (crop_drag == 2) {
        int x0 = crop_anchor_x < bx ? crop_anchor_x : bx;
        int x1 = crop_anchor_x > bx ? crop_anchor_x : bx;
        int y0 = crop_anchor_y < by ? crop_anchor_y : by;
        int y1 = crop_anchor_y > by ? crop_anchor_y : by;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > bw) x1 = bw;
        if (y1 > bh) y1 = bh;
        crop_x0 = x0; crop_x1 = x1;
        crop_y0 = y0; crop_y1 = y1;
        crop_active = 1;
    } else if (crop_drag == 1) {
        int w = crop_orig_x1 - crop_orig_x0;
        int h = crop_orig_y1 - crop_orig_y0;
        int x0 = crop_orig_x0 + (bx - crop_anchor_x);
        int y0 = crop_orig_y0 + (by - crop_anchor_y);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x0 + w > bw) x0 = bw - w;
        if (y0 + h > bh) y0 = bh - h;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        crop_x0 = x0; crop_x1 = x0 + w;
        crop_y0 = y0; crop_y1 = y0 + h;
    } else {
        int h = crop_drag - 3;
        int x0 = crop_orig_x0, y0 = crop_orig_y0;
        int x1 = crop_orig_x1, y1 = crop_orig_y1;
        if (h == 0 || h == 6 || h == 7) {
            x0 = bx;
        }
        if (h == 2 || h == 3 || h == 4) {
            x1 = bx;
        }
        if (h == 0 || h == 1 || h == 2) {
            y0 = by;
        }
        if (h == 4 || h == 5 || h == 6) {
            y1 = by;
        }
        if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
        if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > bw) x1 = bw;
        if (y1 > bh) y1 = bh;
        crop_x0 = x0; crop_y0 = y0;
        crop_x1 = x1; crop_y1 = y1;
    }
}

void photowin_release(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)mx; (void)my; (void)wx; (void)wy; (void)ww; (void)wh;
    if (!active) return;
    int was = crop_drag;
    ptr_down = 0;
    crop_drag = 0;
    if (crop_mode && was != 0) {
        if (crop_active && crop_x1 > crop_x0 && crop_y1 > crop_y0) {
            serial_write("photo: crop rect x0=");
            serial_write_dec((uint64_t)crop_x0);
            serial_write(" y0=");
            serial_write_dec((uint64_t)crop_y0);
            serial_write(" x1=");
            serial_write_dec((uint64_t)crop_x1);
            serial_write(" y1=");
            serial_write_dec((uint64_t)crop_y1);
            serial_write(" size=");
            serial_write_dec((uint64_t)(crop_x1 - crop_x0));
            serial_write("x");
            serial_write_dec((uint64_t)(crop_y1 - crop_y0));
            serial_write("\n");
        } else {
            crop_active = 0;
            serial_write("photo: crop rect ignored\n");
        }
    }
}

void photowin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, w11_bg());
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
    /* Barre de commandes Fluent en deux rangees : navigation et edition en
     * haut, zoom, diaporama, informations et tri en bas. Les zones de clic
     * gardent exactement les memes coordonnees. */
    gfx_fill(x, y, w, PHOTO_BAR, w11_layer());
    w11_separator(x, y + PHOTO_BAR - 1, w);
    gfx_fill(x + 204, y + 10, 1, 56, w11_border());
    gfx_fill(x + 508, y + 10, 1, 56, w11_border());
    gfx_fill(x + 108, y + 10, 1, 56, w11_border());
    gfx_fill(x + 468, y + 10, 1, 56, w11_border());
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
        { 512, 92, 0, crop_mode ? "Appliquer" : "Recadrer" },
        { 610, 70, 0, "Flip H" },
        { 686, 70, 0, "Flip V" },
        { 12, 84, 2, "N&B" },
        { 102, 84, 2, "Sepia" },
        { 192, 60, 2, "x0.5" },
        { 258, 60, 2, "x2" },
        { 324, 140, 2, "Arriere-plan" },
        { 470, 84, 2, "Pixels" },
    };
    for (int i = 0; i < (int)(sizeof btns / sizeof btns[0]); i++) {
        if (btns[i].bx >= w) break;
        int bw = btns[i].bw;
        if (btns[i].bx + bw > w - 10) bw = w - 10 - btns[i].bx;
        if (bw < 20) continue;
        int by = y + (btns[i].row == 2 ? 76 : btns[i].row ? 42 : 8);
        int on = (i == 14 && crop_mode) || (i == 15 && flip_h_state) ||
                 (i == 16 && flip_v_state) || (i == 17 && effect_mode == 1) ||
                 (i == 18 && effect_mode == 2) || (i == 22 && resize_mode);
        int hot = mouse_x() >= x + btns[i].bx && mouse_x() < x + btns[i].bx + bw &&
                  mouse_y() >= by && mouse_y() < by + 28;
        int prim = (i < 2) || on || (i == 7 && slideshow) ||
                   (i == 8 && slideshow && slide_paused);
        w11_button(x + btns[i].bx, by, bw, 28, btns[i].label, hot, prim, 1);
    }
    if (w >= 674) {
        char rlab[32]; int rn = 0;
        const char *rp = "Ratio: ";
        while (*rp) rlab[rn++] = *rp++;
        for (const char *q = crop_ratio_names[crop_ratio]; *q; q++) rlab[rn++] = *q;
        rlab[rn] = '\0';
        int hotr = mouse_x() >= x + 560 && mouse_x() < x + 664 &&
                   mouse_y() >= y + 76 && mouse_y() < y + 104;
        w11_button(x + 560, y + 76, 104, 28, rlab, hotr, crop_ratio != 0, 1);
    }


    /* Picture area */
    int ax = x + 12, ay = y + PHOTO_BAR + 8, aw = w - 24, ah = h - (PHOTO_BAR + 8) - 38;
    if (aw < 1) aw = 1;
    if (ah < 1) ah = 1;
    gfx_round_rect(ax, ay, aw, ah, 8, gfx_rgb(0x14, 0x17, 0x1C));
    if (view_dirty) rebuild_view();
    last_img_x = last_img_y = last_img_w = last_img_h = 0;
    if (have_image && view_w > 0 && view_h > 0) {
        int dw = view_w, dh = view_h;
        if (dw > aw) { dh = dh * aw / dw; dw = aw; }
        if (dh > ah) { dw = dw * ah / dh; dh = ah; }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int dx = ax + (aw - dw) / 2;
        int dy = ay + (ah - dh) / 2;
        last_img_x = dx; last_img_y = dy; last_img_w = dw; last_img_h = dh;
        view_dims(&last_img_bw, &last_img_bh);
        if (dw == view_w && dh == view_h)
            gfx_blit_surface(view, dx, dy, view_w, view_h, view_w);
        else
            gfx_blit_surface_scaled(view, view_w, view_h, dx, dy, dw, dh);
    } else {
        gfx_text_ui(ax + 16, ay + 16, tr("photos_empty"), gfx_rgb(0xC0, 0xC0, 0xC0));
    }
    /* Bandeau de diaporama : nom du fichier et position dans la collection. */
    if (slideshow && have_image && sel >= 0 && sel < count) {
        char cap[140]; int cn = 0;
        const char *p = "Diaporama  ";
        while (*p && cn < 30) cap[cn++] = *p++;
        char nb[12]; int nl = 0; unsigned v = (unsigned)(sel + 1);
        if (v == 0) nb[nl++] = '0';
        while (v > 0 && nl < 11) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
        while (nl > 0 && cn < 50) cap[cn++] = nb[--nl];
        cap[cn++] = '/'; nl = 0; v = (unsigned)count;
        if (v == 0) nb[nl++] = '0';
        while (v > 0 && nl < 11) { nb[nl++] = (char)('0' + v % 10); v /= 10; }
        while (nl > 0 && cn < 70) cap[cn++] = nb[--nl];
        cap[cn++] = ' '; cap[cn++] = ' '; cap[cn++] = '-'; cap[cn++] = ' '; cap[cn++] = ' ';
        for (const char *q = items[sel].name; *q && cn < 132; q++) cap[cn++] = *q;
        cap[cn] = '\0';
        int tw = gfx_text_ui_width(cap);
        if (tw > aw - 32) tw = aw - 32;
        w11_box(ax + 12, ay + 12, tw + 24, 26, 13, gfx_rgb(0x18, 0x1C, 0x24), gfx_rgb(0x3A, 0x44, 0x54));
        gfx_text_ui_ellipsis(ax + 24, ay + 18, cap, tw, gfx_rgb(0xFF, 0xFF, 0xFF));
        const char *hint = slide_paused ? "Pause - Espace reprendre, Echap quitter"
                                        : "Espace pause, F11 plein ecran, Echap quitter";
        int hw = gfx_text_ui_width(hint);
        if (hw > aw - 32) hw = aw - 32;
        w11_box(ax + (aw - hw - 24) / 2, ay + ah - 38, hw + 24, 24, 12,
                gfx_rgb(0x18, 0x1C, 0x24), gfx_rgb(0x3A, 0x44, 0x54));
        gfx_text_ui_ellipsis(ax + (aw - hw - 24) / 2 + 12, ay + ah - 32, hint, hw, gfx_rgb(0xE8, 0xEC, 0xF2));
    }

    /* Boite de redimensionnement libre en pixels (largeur / hauteur). */
    if (resize_mode && have_image) {
        int dx = ax + (aw - 300) / 2, dy = ay + 48;
        if (dx < ax + 4) dx = ax + 4;
        if (dy < ay + 4) dy = ay + 4;
        w11_panel(dx, dy, 300, 150, 8);
        gfx_text_ui_bold(dx + 14, dy + 12, "Redimensionner (pixels)", w11_ink());
        for (int f = 0; f < 2; f++) {
            int fx = dx + 14 + f * 142, fy = dy + 46;
            gfx_text_ui(fx, fy, f ? "Hauteur" : "Largeur", w11_muted());
            w11_box(fx, fy + 18, 128, 30, 5, w11_field(),
                    f == resize_focus ? w11_accent() : w11_border());
            char vb[12];
            photo_i2s(f ? resize_h : resize_w, vb);
            gfx_text_ui(fx + 8, fy + 26, vb, w11_ink());
        }
        gfx_text_ui(dx + 14, dy + 104, "Tab: champ suivant - Entree: appliquer", w11_muted());
        gfx_text_ui(dx + 14, dy + 122, "Echap: annuler - 8 a 640 x 480 px", w11_muted());
    }

    /* Crop overlay: dim outside the box, draw border and 8 handles. */
    if (crop_mode && have_image && last_img_w > 0) {
        int x0, y0, x1, y1;
        if (crop_screen_rect(&x0, &y0, &x1, &y1) && x1 > x0 && y1 > y0) {
            uint32_t dim = gfx_rgb(0x00, 0x00, 0x00);
            if (y0 > last_img_y) gfx_blend_rect(last_img_x, last_img_y, last_img_w, y0 - last_img_y, dim, 130);
            if (y1 < last_img_y + last_img_h) gfx_blend_rect(last_img_x, y1, last_img_w, last_img_y + last_img_h - y1, dim, 130);
            if (x0 > last_img_x) gfx_blend_rect(last_img_x, y0, x0 - last_img_x, y1 - y0, dim, 130);
            if (x1 < last_img_x + last_img_w) gfx_blend_rect(x1, y0, last_img_x + last_img_w - x1, y1 - y0, dim, 130);
            gfx_frame(x0, y0, x1 - x0, y1 - y0, gfx_rgb(0xFF, 0xFF, 0xFF));
            for (int h = 0; h < 8; h++) {
                int hx, hy;
                crop_handle_pos(h, &hx, &hy);
                gfx_fill(hx - 4, hy - 4, 9, 9, gfx_rgb(0xFF, 0xFF, 0xFF));
                gfx_frame(hx - 4, hy - 4, 9, 9, gfx_rgb(0x00, 0x67, 0xC0));
            }
        } else {
            gfx_frame(last_img_x, last_img_y, last_img_w, last_img_h, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
        gfx_fill(ax + 8, ay + ah - 26, 420, 22, gfx_rgb(0x10, 0x14, 0x1A));
        {
            char chint[80]; int hn = 0;
            const char *hp = "Glissez pour recadrer - Entree appliquer - Echap annuler - Ratio ";
            while (*hp) chint[hn++] = *hp++;
            for (const char *q = crop_ratio_names[crop_ratio]; *q; q++) chint[hn++] = *q;
            chint[hn] = '\0';
            gfx_text_ui(ax + 14, ay + ah - 21, chint, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
    }

    /* Info overlay */
    if (info_open) {
        int ix = ax + 12, iy = ay + 12, iw = w - 60 < 420 ? w - 60 : 420, ih = 228;
        if (iw < 180) iw = 180;
        w11_panel(ix, iy, iw, ih, 8);
        gfx_text_ui_bold(ix + 12, iy + 10, tr("photos_info_title"), w11_ink());
        gfx_text_ui_ellipsis(ix + 12, iy + 34, info_path, iw - 24, w11_muted());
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
        gfx_text_ui(ix + 12, iy + 56, line, w11_ink());
        n = 0;
        const char *fl = tr("photos_format");
        for (int i = 0; fl[i] && n < 24; i++) line[n++] = fl[i];
        line[n++] = ' ';
        for (const char *p = fmt_name(img_fmt); *p && n < 50; p++) line[n++] = *p;
        line[n] = '\0';
        gfx_text_ui(ix + 12, iy + 76, line, w11_muted());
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
            gfx_text_ui(ix + 12, iy + 96, line, w11_muted());
        }
        if (meta_desc[0])
            gfx_text_ui_ellipsis(ix + 12, iy + 116, meta_desc, iw - 24, w11_ink());
        char dl[64]; int dn = 0;
        const char *dpre = "Date : ";
        while (*dpre) dl[dn++] = *dpre++;
        for (int i = 0; meta_date[i] && dn < 60; i++) dl[dn++] = meta_date[i];
        dl[dn] = '\0';
        gfx_text_ui(ix + 12, iy + 136, dl, w11_muted());
        char el[128]; int en = 0;
        const char *ep = "Appareil : ";
        while (*ep && en < 60) el[en++] = *ep++;
        const char *mk = exif_make[0] ? exif_make : "inconnu";
        while (*mk && en < 90) el[en++] = *mk++;
        if (exif_model[0]) { el[en++] = ' '; const char *mo = exif_model; while (*mo && en < 110) el[en++] = *mo++; }
        el[en] = '\0';
        gfx_text_ui_ellipsis(ix + 12, iy + 158, el, iw - 24, w11_ink());
        el[0] = '\0'; en = 0;
        ep = "Prise : ";
        while (*ep && en < 40) el[en++] = *ep++;
        const char *ed = exif_date[0] ? exif_date : "inconnue";
        while (*ed && en < 100) el[en++] = *ed++;
        el[en] = '\0';
        gfx_text_ui_ellipsis(ix + 12, iy + 178, el, iw - 24, w11_muted());
        gfx_text_ui_ellipsis(ix + 12, iy + 198, meta_desc[0] ? meta_desc : fmt_name(img_fmt), iw - 24, w11_muted());
    }

    /* Status bar */
    gfx_fill(x, y + h - 38, w, 38, w11_layer());
    w11_separator(x, y + h - 38, w);
    gfx_text_ui_ellipsis(x + 12, y + h - 27, status, w - 24, w11_muted());
    (void)scrolled;
}
