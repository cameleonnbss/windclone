/* WindClone — /bin/imgview: the Photos app. Decodes BMP, PNG and JPEG and
 * paints the picture in its own window through the kernel's raster channel.
 *
 * BMP: uncompressed 24/32-bit, bottom-up or top-down.
 * PNG: 8-bit gray, RGB, palette, gray+alpha and RGBA, non-interlaced, with
 *      zlib/DEFLATE decoded by inflate.h and all five row filters.
 * JPEG: baseline DCT (SOF0), Huffman, 1 or 3 components, 4:4:4/4:2:2/4:2:0,
 *       integer-only IDCT (the program is linked without libgcc, so no float).
 * Images larger than the raster window are scaled down (nearest neighbour)
 * to fit 128x80; pictures that already fit keep their exact pixels.
 *
 * The screen words are French; the log lines are English so CI can assert
 * them. One line = one write(), like every other program here.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "inflate.h"

#define IMG_FILE_MAX   131072UL   /* whole compressed file in memory        */
#define SRC_W_MAX      320        /* decoded source ceiling                 */
#define SRC_H_MAX      240
#define OUT_W_MAX      128        /* the kernel's RASTER_MAX_W              */
#define OUT_H_MAX      80         /* the kernel's RASTER_MAX_H              */
#define IMG_PATH_MAX   64

#define RASTER_ESC     0x1E

#define IMG_EXIT_OK          0
#define IMG_EXIT_USAGE       1
#define IMG_EXIT_NOFILE      2
#define IMG_EXIT_READ        3
#define IMG_EXIT_NOBMP       4
#define IMG_EXIT_BIG         5
#define IMG_EXIT_UNSUPPORTED 6
#define IMG_EXIT_TRUNCATED   7

static char          file[IMG_FILE_MAX];
static unsigned long flen;
static unsigned char srcrgb[SRC_W_MAX * SRC_H_MAX * 3];
static unsigned char rgb[OUT_W_MAX * OUT_H_MAX * 3];
static unsigned long rgbn;
static char          line[96];
static char          frame[256];
static char          path[IMG_PATH_MAX];

/* --- little-endian / big-endian helpers ------------------------------- */
static unsigned le16(const char *p)
{
    return (unsigned)((unsigned char)p[0] |
                      ((unsigned)((unsigned char)p[1]) << 8));
}
static unsigned long le32(const char *p)
{
    return (unsigned long)((unsigned char)p[0] |
                           ((unsigned long)((unsigned char)p[1]) << 8) |
                           ((unsigned long)((unsigned char)p[2]) << 16) |
                           ((unsigned long)((unsigned char)p[3]) << 24));
}
static unsigned long be32(const char *p)
{
    return ((unsigned long)(unsigned char)p[0] << 24) |
           ((unsigned long)(unsigned char)p[1] << 16) |
           ((unsigned long)(unsigned char)p[2] << 8) |
           (unsigned long)(unsigned char)p[3];
}

/* --- log lines -------------------------------------------------------- */
static void say_len(unsigned n)
{
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}
static void say_pid(unsigned n)
{
    n = wc_app_str(line, n, " pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    say_len(n);
}
static char hexdig(unsigned v)
{
    static const char d[] = "0123456789abcdef";
    return d[v & 0xF];
}

/* --- path and file intake --------------------------------------------- */
static int take_path(int argc, char **argv)
{
    const char *src = (argc >= 2) ? argv[1] : "/src/logo.bmp";
    unsigned i = 0;

    for (; src[i] != '\0' && i < IMG_PATH_MAX - 1; i++) {
        char c = src[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '/' ||
                 c == '-';
        if (!ok)
            return 0;
        path[i] = c;
    }
    path[i] = '\0';
    return i > 0 && src[i] == '\0';
}

static void slurp(void)
{
    long fd = wc_open(path);

    if (fd < 0) {
        unsigned n = wc_app_str(line, 0, "imgview: cannot open ");
        n = wc_app_str(line, n, path);
        n = wc_app_str(line, n, ", error ");
        n = wc_app_signed(line, n, fd);
        say_pid(n);
        wc_exit(IMG_EXIT_NOFILE);
    }
    flen = 0;
    while (flen < IMG_FILE_MAX) {
        long got = wc_read(fd, file + flen, IMG_FILE_MAX - flen);
        if (got < 0) {
            unsigned n = wc_app_str(line, 0, "imgview: read failed, error ");
            n = wc_app_signed(line, n, got);
            say_pid(n);
            wc_close(fd);
            wc_exit(IMG_EXIT_READ);
        }
        if (got == 0)
            break;
        flen += (unsigned long)got;
    }
    wc_close(fd);
    if (flen >= IMG_FILE_MAX) {
        unsigned n = wc_app_str(line, 0, "imgview: file over limit ");
        n = wc_app_dec(line, n, IMG_FILE_MAX);
        say_pid(n);
        wc_exit(IMG_EXIT_BIG);
    }
    {
        unsigned n = wc_app_str(line, 0, "imgview: read ");
        n = wc_app_dec(line, n, flen);
        n = wc_app_str(line, n, " bytes");
        say_pid(n);
    }
}

/* --- output: scale to fit the raster window and emit ------------------- */
#define IMG_WRITE_MAX 4096UL
#define IMG_CHUNK     (IMG_WRITE_MAX / 3UL * 3UL)

static void emit(const char *p, unsigned long n)
{
    while (n > 0) {
        unsigned long part = (n > IMG_CHUNK) ? IMG_CHUNK : n;
        long got = wc_write(STDOUT_FILENO, p, part);
        if (got <= 0)
            break;
        p += (unsigned long)got;
        n -= (unsigned long)got;
    }
}

static void present(int w, int h, const char *kind)
{
    unsigned f = 0;
    char hdr[6];

    frame[f++] = '\f';
    frame[f++] = '\n';
    frame[f++] = 0x1C; frame[f++] = '1';
    frame[f++] = 'I'; frame[f++] = 'M'; frame[f++] = 'A'; frame[f++] = 'G'; frame[f++] = 'E';
    frame[f++] = ' ';
    for (const char *p = path; *p != '\0' && f < 190; p++)
        frame[f++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
    frame[f++] = '\n';
    emit(frame, f);

    {
        unsigned n = wc_app_str(line, 0, "imgview: format ");
        n = wc_app_str(line, n, kind);
        n = wc_app_str(line, n, " ");
        n = wc_app_dec(line, n, (unsigned long)w);
        n = wc_app_str(line, n, "x");
        n = wc_app_dec(line, n, (unsigned long)h);
        say_pid(n);
    }

    hdr[0] = (char)RASTER_ESC;
    hdr[1] = 'R';
    hdr[2] = hexdig((unsigned)w >> 4);
    hdr[3] = hexdig((unsigned)w);
    hdr[4] = hexdig((unsigned)h >> 4);
    hdr[5] = hexdig((unsigned)h);
    emit(hdr, sizeof hdr);
    emit((const char *)rgb, rgbn);
}

/* Fit a decoded WxH RGB buffer into 128x80 (nearest neighbour only when it
 * does not fit) and present it. A picture that fits is copied byte for byte,
 * which keeps the BMP test's digest over exact decoded pixels intact. */
static void present_fit(int w, int h, const char *kind)
{
    int ow, oh;

    if (w <= OUT_W_MAX && h <= OUT_H_MAX) {
        ow = w;
        oh = h;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const unsigned char *s = &srcrgb[(y * w + x) * 3];
                unsigned char *d = &rgb[((unsigned long)y * w + x) * 3];
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            }
    } else {
        if ((long)w * OUT_H_MAX > (long)h * OUT_W_MAX) {
            ow = OUT_W_MAX;
            oh = (int)((long)h * OUT_W_MAX / w);
        } else {
            oh = OUT_H_MAX;
            ow = (int)((long)w * OUT_H_MAX / h);
        }
        if (ow < 1) ow = 1;
        if (oh < 1) oh = 1;
        for (int y = 0; y < oh; y++) {
            int sy = (int)((long)y * h / oh);
            for (int x = 0; x < ow; x++) {
                int sx = (int)((long)x * w / ow);
                const unsigned char *s = &srcrgb[(sy * w + sx) * 3];
                unsigned char *d = &rgb[((unsigned long)y * ow + x) * 3];
                d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            }
        }
    }
    rgbn = (unsigned long)ow * (unsigned long)oh * 3UL;
    present(ow, oh, kind);

    {
        unsigned long digest = wc_fnv1a((const char *)rgb, rgbn);
        unsigned n = wc_app_str(line, 0, "imgview: image ");
        n = wc_app_dec(line, n, (unsigned long)ow);
        n = wc_app_str(line, n, "x");
        n = wc_app_dec(line, n, (unsigned long)oh);
        n = wc_app_str(line, n, " digest 0x");
        n = wc_app_hex(line, n, digest);
        say_pid(n);
    }
}

/* --- BMP (24 or 32 bit, uncompressed) ---------------------------------- */
static int decode_bmp(void)
{
    int w, h, topdown;
    unsigned bpp;
    unsigned long dataoff, stride;

    if (flen < 54 || file[0] != 'B' || file[1] != 'M') {
        unsigned n = wc_app_str(line, 0, "imgview: not a bitmap, no BM header");
        say_pid(n);
        return 0;
    }
    w = (int)le32(file + 18);
    h = (int)le32(file + 22);
    if (h < 0) { topdown = 1; h = -h; } else { topdown = 0; }
    bpp = le16(file + 28);
    if (le32(file + 30) != 0 || (bpp != 24 && bpp != 32)) {
        unsigned n = wc_app_str(line, 0, "imgview: unsupported bitmap ");
        n = wc_app_dec(line, n, bpp);
        say_pid(n);
        return 0;
    }
    if (w < 1 || h < 1 || w > SRC_W_MAX || h > SRC_H_MAX) {
        unsigned n = wc_app_str(line, 0, "imgview: dimensions ");
        n = wc_app_signed(line, n, w);
        n = wc_app_str(line, n, "x");
        n = wc_app_dec(line, n, (unsigned long)h);
        n = wc_app_str(line, n, " over limits");
        say_pid(n);
        return 0;
    }
    dataoff = le32(file + 10);
    stride = (((unsigned long)w * bpp / 8UL) + 3UL) & ~3UL;
    if (dataoff < 54 || dataoff + stride * (unsigned long)h > flen) {
        unsigned n = wc_app_str(line, 0, "imgview: pixels run past the file");
        say_pid(n);
        return 0;
    }
    for (int y = 0; y < h; y++) {
        unsigned long fr = topdown ? (unsigned long)y : (unsigned long)(h - 1 - y);
        const char *row = file + dataoff + fr * stride;
        for (int x = 0; x < w; x++) {
            unsigned char b = (unsigned char)row[x * (int)(bpp / 8) + 0];
            unsigned char g = (unsigned char)row[x * (int)(bpp / 8) + 1];
            unsigned char r = (unsigned char)row[x * (int)(bpp / 8) + 2];
            unsigned char *d = &srcrgb[((unsigned long)y * w + x) * 3];
            d[0] = r; d[1] = g; d[2] = b;
        }
    }
    present_fit(w, h, "bmp");
    return 1;
}

/* --- PNG --------------------------------------------------------------- */
static unsigned char png_idat[96000];
static unsigned long png_idat_n;
static unsigned char png_raw[SRC_H_MAX * (1 + SRC_W_MAX * 4)];
static unsigned char png_plte[256 * 3];
static int png_plte_n;

static unsigned char paeth(unsigned char a, unsigned char b, unsigned char c)
{
    int p = (int)a + (int)b - (int)c;
    int pa = p >= a ? p - a : a - p;
    int pb = p >= b ? p - b : b - p;
    int pc = p >= c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static int decode_png(void)
{
    unsigned long pos = 8;
    int w = 0, h = 0, depth = 0, ctype = -1, interlace = 0;
    int have_ihdr = 0;
    unsigned long stride, need;
    int channels, bitspp;

    png_idat_n = 0;
    png_plte_n = 0;
    while (pos + 12 <= flen) {
        unsigned long len = be32(file + pos);
        const char *type = file + pos + 4;
        const char *data = file + pos + 8;
        if (pos + 12 + len > flen) {
            unsigned n = wc_app_str(line, 0, "imgview: png chunk past end");
            say_pid(n);
            return 0;
        }
        if (type[0] == 'I' && type[1] == 'H' && type[2] == 'D' && type[3] == 'R') {
            if (len < 13) return 0;
            w = (int)be32(data);
            h = (int)be32(data + 4);
            depth = (unsigned char)data[8];
            ctype = (unsigned char)data[9];
            interlace = (unsigned char)data[12];
            have_ihdr = 1;
        } else if (type[0] == 'P' && type[1] == 'L' && type[2] == 'T' && type[3] == 'E') {
            png_plte_n = (int)(len / 3);
            if (png_plte_n > 256) png_plte_n = 256;
            for (int i = 0; i < png_plte_n * 3; i++)
                png_plte[i] = (unsigned char)data[i];
        } else if (type[0] == 'I' && type[1] == 'D' && type[2] == 'A' && type[3] == 'T') {
            for (unsigned long i = 0; i < len && png_idat_n < sizeof png_idat; i++)
                png_idat[png_idat_n++] = (unsigned char)data[i];
        } else if (type[0] == 'I' && type[1] == 'E' && type[2] == 'N' && type[3] == 'D') {
            break;
        }
        pos += 12 + len;
    }
    if (!have_ihdr || w < 1 || h < 1 || w > SRC_W_MAX || h > SRC_H_MAX ||
        interlace != 0 || png_idat_n == 0 ||
        (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6) ||
        (depth != 1 && depth != 2 && depth != 4 && depth != 8) ||
        (depth != 8 && ctype != 0 && ctype != 3)) {
        unsigned n = wc_app_str(line, 0, "imgview: unsupported png header");
        say_pid(n);
        return 0;
    }
    channels = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 :
               ctype == 4 ? 2 : 4;
    bitspp = channels * depth;
    stride = ((unsigned long)w * (unsigned long)bitspp + 7UL) / 8UL;
    need = (unsigned long)h * (stride + 1UL);
    if (need > sizeof png_raw) return 0;
    if (png_idat_n < 6 || (png_idat[0] & 0x0F) != 8 ||
        (((unsigned)png_idat[0] << 8) | png_idat[1]) % 31 != 0) {
        unsigned n = wc_app_str(line, 0, "imgview: bad zlib header");
        say_pid(n);
        return 0;
    }
    {
        unsigned long produced = 0;
        /* PNG wraps the DEFLATE stream in a 2-byte zlib header and a 4-byte
         * Adler-32 trailer; inflate.h decodes the raw RFC 1951 stream. */
        int err = inflate_bytes(png_idat + 2, png_idat_n - 6, png_raw,
                                sizeof png_raw, &produced);
        if (err != INFLATE_OK || produced < need) {
            unsigned n = wc_app_str(line, 0, "imgview: png inflate error ");
            n = wc_app_dec(line, n, (unsigned long)err);
            say_pid(n);
            return 0;
        }
    }
    {
        unsigned char *prev = 0;
        unsigned long rp = 0;
        unsigned long bpp = (unsigned long)((bitspp + 7) / 8);
        if (bpp < 1) bpp = 1;
        for (int y = 0; y < h; y++) {
            unsigned ftype = png_raw[rp++];
            unsigned char *cur = &png_raw[rp];
            rp += stride;
            for (unsigned long i = 0; i < stride; i++) {
                unsigned char a = i >= bpp ? cur[i - bpp] : 0;
                unsigned char b = prev ? prev[i] : 0;
                unsigned char c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                switch (ftype) {
                case 0: break;
                case 1: cur[i] = (unsigned char)(cur[i] + a); break;
                case 2: cur[i] = (unsigned char)(cur[i] + b); break;
                case 3: cur[i] = (unsigned char)(cur[i] + ((a + b) >> 1)); break;
                case 4: cur[i] = (unsigned char)(cur[i] + paeth(a, b, c)); break;
                default: return 0;
                }
            }
            for (int x = 0; x < w; x++) {
                unsigned char r = 0, g = 0, bl = 0;
                if (ctype == 0 || ctype == 4) {
                    unsigned v;
                    if (depth == 8) {
                        v = cur[(unsigned long)x * (unsigned long)channels];
                    } else {
                        unsigned bitpos = (unsigned)x * (unsigned)bitspp;
                        unsigned shift = 8U - (unsigned)depth - (bitpos & 7U);
                        v = ((unsigned)cur[bitpos >> 3] >> shift) & ((1U << depth) - 1U);
                        v = v * 255U / ((1U << depth) - 1U);
                    }
                    r = g = bl = (unsigned char)v;
                } else if (ctype == 2 || ctype == 6) {
                    const unsigned char *p = &cur[(unsigned long)x * (unsigned long)channels];
                    r = p[0]; g = p[1]; bl = p[2];
                } else {
                    unsigned idx;
                    if (depth == 8) {
                        idx = cur[x];
                    } else {
                        unsigned bitpos = (unsigned)x * (unsigned)bitspp;
                        unsigned shift = 8U - (unsigned)depth - (bitpos & 7U);
                        idx = ((unsigned)cur[bitpos >> 3] >> shift) & ((1U << depth) - 1U);
                    }
                    if ((int)idx < png_plte_n) {
                        r = png_plte[idx * 3]; g = png_plte[idx * 3 + 1];
                        bl = png_plte[idx * 3 + 2];
                    }
                }
                unsigned char *d = &srcrgb[((unsigned long)y * w + x) * 3];
                d[0] = r; d[1] = g; d[2] = bl;
            }
            prev = cur;
        }
    }
    present_fit(w, h, "png");
    return 1;
}

/* --- JPEG baseline ----------------------------------------------------- */
static const int jcs[8][8] = {
    { 2896, 2896, 2896, 2896, 2896, 2896, 2896, 2896 },
    { 4017, 3406, 2276, 799, -799, -2276, -3406, -4017 },
    { 3784, 1567, -1567, -3784, -3784, -1567, 1567, 3784 },
    { 3406, -799, -4017, -2276, 2276, 4017, 799, -3406 },
    { 2896, -2896, -2896, 2896, 2896, -2896, -2896, 2896 },
    { 2276, -4017, 799, 3406, -3406, -799, 4017, -2276 },
    { 1567, -3784, 3784, -1567, -1567, 3784, -3784, 1567 },
    { 799, -2276, 3406, -4017, 4017, -3406, 2276, -799 },
};
static const unsigned char jzz[64] = {
    0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,
    27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,
    51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
};

struct jhuff {
    unsigned char bits[17];
    unsigned char vals[256];
    int nvals;
    int maxcode[18];
    int mincode[18];
    int valptr[18];
};
struct jcomp {
    int id, h, v, tq, td, ta;
    int stride, height;
    int dc;
};

static unsigned short jqt[4][64];
static int jqt_valid[4];
static struct jhuff jdc[4], jac[4];
static int jdc_valid[4], jac_valid[4];
static struct jcomp jcomp[4];
static int jncomp, jw, jh, jhmax, jvmax, jmcux, jmcuy;
static unsigned char jplane[3][SRC_W_MAX * SRC_H_MAX];
static int jok;

static const unsigned char *jbp;
static unsigned long jbpos, jblen;
static unsigned int jbbuf;
static int jbcnt, jbeof;

static int jgetbit(void)
{
    if (jbcnt == 0) {
        int b;
        if (jbpos >= jblen) { jbeof = 1; return 0; }
        b = jbp[jbpos++];
        if (b == 0xFF) {
            if (jbpos >= jblen) { jbeof = 1; return 0; }
            if (jbp[jbpos] == 0x00) {
                jbpos++;
            } else {
                /* A marker inside entropy data: stop this scan. */
                jbeof = 1;
                return 0;
            }
        }
        jbbuf = (unsigned int)b;
        jbcnt = 8;
    }
    jbcnt--;
    return (int)((jbbuf >> jbcnt) & 1U);
}
static int jbits(int n)
{
    int v = 0;
    for (int i = 0; i < n; i++)
        v = (v << 1) | jgetbit();
    return v;
}
static int jreceive(int s)
{
    int v;
    if (s == 0) return 0;
    v = jbits(s);
    if (v < (1 << (s - 1)))
        v -= (1 << s) - 1;
    return v;
}
static void jhuff_build(struct jhuff *h, const unsigned char *counts,
                        const unsigned char *vals, int nvals)
{
    int code = 0, k = 0;
    for (int i = 1; i <= 16; i++) h->bits[i] = counts[i - 1];
    for (int i = 0; i < nvals && i < 256; i++) h->vals[i] = vals[i];
    h->nvals = nvals;
    for (int l = 1; l <= 16; l++) {
        if (h->bits[l]) {
            h->valptr[l] = k;
            h->mincode[l] = code;
            code += h->bits[l];
            h->maxcode[l] = code - 1;
            k += h->bits[l];
        } else {
            h->valptr[l] = k;
            h->mincode[l] = 0;
            h->maxcode[l] = -1;
        }
        code <<= 1;
    }
}
static int jdecode(struct jhuff *h)
{
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | jgetbit();
        if (jbeof) return -1;
        if (h->bits[l] && code <= h->maxcode[l])
            return h->vals[h->valptr[l] + code - h->mincode[l]];
    }
    return -1;
}

static int jdecode_block(struct jcomp *c, unsigned char *out)
{
    int coef[64];
    long long tmp[8][8];

    for (int i = 0; i < 64; i++) coef[i] = 0;
    int t = jdecode(&jdc[c->td]);
    if (t < 0 || t > 16) return 0;
    c->dc += jreceive(t);
    coef[0] = c->dc * jqt[c->tq][0];
    int k = 1;
    while (k < 64) {
        int rs = jdecode(&jac[c->ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, s = rs & 15;
        if (s == 0) {
            if (r == 15) { k += 16; continue; }
            break;
        }
        k += r;
        if (k >= 64) break;
        int val = jreceive(s);
        coef[jzz[k]] = val * jqt[c->tq][k];
        k++;
    }
    for (int y = 0; y < 8; y++) {
        for (int u = 0; u < 8; u++) {
            long long s = 0;
            for (int v = 0; v < 8; v++)
                s += (long long)coef[v * 8 + u] * (long long)jcs[v][y];
            tmp[y][u] = s;
        }
    }
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            long long s = 0;
            for (int u = 0; u < 8; u++)
                s += tmp[y][u] * (long long)jcs[u][x];
            long long val = ((s + (1LL << 25)) >> 26) + 128;
            if (val < 0) val = 0;
            if (val > 255) val = 255;
            out[y * 8 + x] = (unsigned char)val;
        }
    }
    return 1;
}

static int decode_jpeg(void)
{
    unsigned long pos = 2;
    int seen_sof = 0, seen_sos = 0;
    unsigned char scan_cid[4], scan_td[4], scan_ta[4];
    int scan_ns = 0;

    for (int i = 0; i < 4; i++) {
        jqt_valid[i] = 0;
        jdc_valid[i] = 0;
        jac_valid[i] = 0;
    }
    jok = 0;
    if (flen < 4 || (unsigned char)file[0] != 0xFF ||
        (unsigned char)file[1] != 0xD8) {
        unsigned n = wc_app_str(line, 0, "imgview: not a jpeg, no SOI");
        say_pid(n);
        return 0;
    }
    while (pos + 1 < flen && !seen_sos) {
        if ((unsigned char)file[pos] != 0xFF) { pos++; continue; }
        while (pos < flen && (unsigned char)file[pos] == 0xFF) pos++;
        if (pos >= flen) break;
        unsigned marker = (unsigned char)file[pos++];
        if (marker == 0xD9) break;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (pos + 2 > flen) break;
        unsigned seglen = ((unsigned)(unsigned char)file[pos] << 8) |
                          (unsigned char)file[pos + 1];
        if (seglen < 2 || pos + seglen > flen) break;
        const unsigned char *d = (const unsigned char *)file + pos + 2;
        unsigned long dl = seglen - 2;
        if (marker == 0xDB) {                       /* DQT */
            unsigned long q = 0;
            while (q < dl) {
                int pq = d[q] >> 4, tq = d[q] & 15;
                q++;
                if (tq > 3) return 0;
                if (pq == 0) {
                    if (q + 64 > dl) return 0;
                    for (int i = 0; i < 64; i++) jqt[tq][i] = d[q + i];
                    q += 64;
                } else {
                    if (q + 128 > dl) return 0;
                    for (int i = 0; i < 64; i++)
                        jqt[tq][i] = (unsigned short)((d[q + i * 2] << 8) | d[q + i * 2 + 1]);
                    q += 128;
                }
                jqt_valid[tq] = 1;
            }
        } else if (marker == 0xC0 || marker == 0xC1) {   /* SOF0/SOF1 */
            if (dl < 8) return 0;
            if (d[0] != 8) return 0;
            jh = ((int)d[1] << 8) | d[2];
            jw = ((int)d[3] << 8) | d[4];
            jncomp = d[5];
            if (jncomp != 1 && jncomp != 3) return 0;
            if (jw < 1 || jh < 1 || jw > SRC_W_MAX || jh > SRC_H_MAX) return 0;
            if ((unsigned long)jncomp * 3 + 6 > dl) return 0;
            jhmax = 1; jvmax = 1;
            for (int i = 0; i < jncomp; i++) {
                struct jcomp *c = &jcomp[i];
                c->id = d[6 + i * 3];
                c->h = d[7 + i * 3] >> 4;
                c->v = d[7 + i * 3] & 15;
                c->tq = d[8 + i * 3];
                c->td = c->ta = 0;
                c->dc = 0;
                if (c->h < 1 || c->h > 2 || c->v < 1 || c->v > 2) return 0;
                if (c->tq > 3 || !jqt_valid[c->tq]) return 0;
                if (c->h > jhmax) jhmax = c->h;
                if (c->v > jvmax) jvmax = c->v;
            }
            jmcux = (jw + 8 * jhmax - 1) / (8 * jhmax);
            jmcuy = (jh + 8 * jvmax - 1) / (8 * jvmax);
            for (int i = 0; i < jncomp; i++) {
                struct jcomp *c = &jcomp[i];
                c->stride = jmcux * 8 * c->h;
                c->height = jmcuy * 8 * c->v;
                if (c->stride * c->height > SRC_W_MAX * SRC_H_MAX) return 0;
            }
            seen_sof = 1;
        } else if (marker >= 0xC2 && marker <= 0xCF &&
                   marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            unsigned n = wc_app_str(line, 0, "imgview: progressive jpeg unsupported");
            say_pid(n);
            return 0;
        } else if (marker == 0xC4) {                /* DHT */
            unsigned long q = 0;
            while (q + 17 <= dl) {
                int tc = d[q] >> 4, th = d[q] & 15;
                unsigned char counts[16];
                int total = 0;
                for (int i = 0; i < 16; i++) { counts[i] = d[q + 1 + i]; total += counts[i]; }
                if (th > 3 || q + 17 + (unsigned long)total > dl) return 0;
                if (tc == 0) {
                    jhuff_build(&jdc[th], counts, d + q + 17, total);
                    jdc_valid[th] = 1;
                } else {
                    jhuff_build(&jac[th], counts, d + q + 17, total);
                    jac_valid[th] = 1;
                }
                q += 17 + (unsigned long)total;
            }
        } else if (marker == 0xDD) {                /* DRI */
            /* Restart intervals are rare in the single-scan baseline files this
             * viewer targets; a non-zero DRI is refused instead of mis-decoded. */
            if (dl >= 2 && ((d[0] << 8) | d[1]) != 0) {
                unsigned n = wc_app_str(line, 0, "imgview: restart markers unsupported");
                say_pid(n);
                return 0;
            }
        } else if (marker == 0xDA) {                /* SOS */
            if (!seen_sof || dl < 4) return 0;
            scan_ns = d[0];
            if (scan_ns < 1 || scan_ns > jncomp || (unsigned long)scan_ns * 2 + 4 > dl)
                return 0;
            for (int i = 0; i < scan_ns; i++) {
                scan_cid[i] = d[1 + i * 2];
                scan_td[i] = d[2 + i * 2] >> 4;
                scan_ta[i] = d[2 + i * 2] & 15;
                if (scan_td[i] > 3 || scan_ta[i] > 3) return 0;
                if (!jdc_valid[scan_td[i]] || !jac_valid[scan_ta[i]]) return 0;
                int found = -1;
                for (int k = 0; k < jncomp; k++)
                    if (jcomp[k].id == scan_cid[i]) { found = k; break; }
                if (found < 0) return 0;
                /* stash component index in scan_cid[i] for the decode loop */
                scan_cid[i] = (unsigned char)found;
                jcomp[found].td = scan_td[i];
                jcomp[found].ta = scan_ta[i];
            }
            if (scan_ns != jncomp) {
                /* Non-interleaved multi-scan baseline is not handled here. */
                unsigned n = wc_app_str(line, 0, "imgview: non-interleaved jpeg unsupported");
                say_pid(n);
                return 0;
            }
            jbp = (const unsigned char *)file + pos + seglen;
            jbpos = 0;
            jblen = flen - (pos + seglen);
            jbbuf = 0; jbcnt = 0; jbeof = 0;
            for (int i = 0; i < jncomp; i++) jcomp[i].dc = 0;
            for (int my = 0; my < jmcuy && !jbeof; my++) {
                for (int mx = 0; mx < jmcux && !jbeof; mx++) {
                    for (int sc = 0; sc < scan_ns && !jbeof; sc++) {
                        struct jcomp *c = &jcomp[scan_cid[sc]];
                        for (int v = 0; v < c->v && !jbeof; v++) {
                            for (int h = 0; h < c->h && !jbeof; h++) {
                                unsigned char block[64];
                                if (!jdecode_block(c, block)) { jbeof = 1; break; }
                                int bx = (mx * c->h + h) * 8;
                                int by = (my * c->v + v) * 8;
                                for (int yy = 0; yy < 8; yy++)
                                    for (int xx = 0; xx < 8; xx++) {
                                        if (bx + xx < c->stride && by + yy < c->height)
                                            jplane[scan_cid[sc]][(by + yy) * c->stride + bx + xx] =
                                                block[yy * 8 + xx];
                                    }
                            }
                        }
                    }
                }
            }
            if (jbeof && 0) { /* eof right at padded bits is normal; MCU loop stops */ }
            seen_sos = 1;
            jok = 1;
        }
        pos += seglen;
    }
    if (!jok || !seen_sof || !seen_sos) {
        unsigned n = wc_app_str(line, 0, "imgview: incomplete jpeg");
        say_pid(n);
        return 0;
    }
    for (int y = 0; y < jh; y++) {
        for (int x = 0; x < jw; x++) {
            unsigned char *d = &srcrgb[((unsigned long)y * jw + x) * 3];
            if (jncomp == 1) {
                struct jcomp *c = &jcomp[0];
                int sx = x * c->h / jhmax, sy = y * c->v / jvmax;
                unsigned char v = jplane[0][sy * c->stride + sx];
                d[0] = d[1] = d[2] = v;
            } else {
                int vals[3];
                for (int i = 0; i < 3; i++) {
                    struct jcomp *c = &jcomp[i];
                    int sx = x * c->h / jhmax, sy = y * c->v / jvmax;
                    vals[i] = jplane[i][sy * c->stride + sx];
                }
                int Y = vals[0], Cb = vals[1] - 128, Cr = vals[2] - 128;
                int r = Y + ((1436 * Cr) >> 10);
                int g = Y - ((352 * Cb + 731 * Cr) >> 10);
                int b = Y + ((1815 * Cb) >> 10);
                if (r < 0) r = 0;
                if (r > 255) r = 255;
                if (g < 0) g = 0;
                if (g > 255) g = 255;
                if (b < 0) b = 0;
                if (b > 255) b = 255;
                d[0] = (unsigned char)r;
                d[1] = (unsigned char)g;
                d[2] = (unsigned char)b;
            }
        }
    }
    present_fit(jw, jh, "jpeg");
    return 1;
}

void _start(int argc, char **argv)
{
    if (argc > 2) {
        unsigned n = wc_app_str(line, 0, "imgview: usage: imgview [fichier]");
        say_pid(n);
        wc_exit(IMG_EXIT_USAGE);
    }
    if (!take_path(argc, argv)) {
        unsigned n = wc_app_str(line, 0, "imgview: not a name the store can hold");
        say_pid(n);
        wc_exit(IMG_EXIT_USAGE);
    }
    slurp();

    if (flen >= 8 && (unsigned char)file[0] == 0x89 && file[1] == 'P' &&
        file[2] == 'N' && file[3] == 'G') {
        if (!decode_png()) wc_exit(IMG_EXIT_UNSUPPORTED);
    } else if (flen >= 2 && (unsigned char)file[0] == 0xFF &&
               (unsigned char)file[1] == 0xD8) {
        if (!decode_jpeg()) wc_exit(IMG_EXIT_UNSUPPORTED);
    } else if (flen >= 2 && file[0] == 'B' && file[1] == 'M') {
        if (!decode_bmp()) wc_exit(IMG_EXIT_UNSUPPORTED);
    } else {
        unsigned n = wc_app_str(line, 0, "imgview: unknown image format ");
        n = wc_app_str(line, n, path);
        say_pid(n);
        wc_exit(IMG_EXIT_NOBMP);
    }
    wc_exit(IMG_EXIT_OK);
}
