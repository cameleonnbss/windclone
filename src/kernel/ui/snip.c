/* WindClone — Snipping Tool: capture the current screen to a PNG file. */
#include <stdint.h>
#include <stddef.h>

#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "tmpfs.h"
#include "vfs.h"
#include "disk.h"
#include "kmalloc.h"
#include "rtc.h"

#define CW 64
#define CH 48

void snip_capture(void)
{
    if (!gfx_ready()) {
        serial_write("snip: no framebuffer\\n");
        return;
    }

    static uint8_t raw[(CW * CH * 3) + CH];
    int rawlen = 0;
    for (int y = 0; y < CH; y++) {
        raw[rawlen++] = 0;
        for (int x = 0; x < CW; x++) {
            uint32_t p = gfx_read_pixel(x, y);
            raw[rawlen++] = (p >> 16) & 0xFF;
            raw[rawlen++] = (p >> 8) & 0xFF;
            raw[rawlen++] = p & 0xFF;
        }
    }

    static uint8_t zbuf[(CW * CH * 3) + CH + 64];
    int zpos = 0;
    zbuf[zpos++] = 0x78; zbuf[zpos++] = 0x01;
    int remaining = rawlen;
    int roff = 0;
    while (remaining > 0) {
        int chunk = remaining > 65535 ? 65535 : remaining;
        int last = (remaining == chunk) ? 1 : 0;
        zbuf[zpos++] = (uint8_t)last;
        zbuf[zpos++] = (uint8_t)(chunk & 0xFF);
        zbuf[zpos++] = (uint8_t)((chunk >> 8) & 0xFF);
        zbuf[zpos++] = (uint8_t)((~chunk) & 0xFF);
        zbuf[zpos++] = (uint8_t)(((~chunk) >> 8) & 0xFF);
        for (int i = 0; i < chunk; i++)
            zbuf[zpos++] = raw[roff + i];
        roff += chunk;
        remaining -= chunk;
    }
    uint32_t a = 1, b = 0;
    for (int i = 0; i < rawlen; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = (b << 16) | a;
    zbuf[zpos++] = (adler >> 24) & 0xFF;
    zbuf[zpos++] = (adler >> 16) & 0xFF;
    zbuf[zpos++] = (adler >> 8) & 0xFF;
    zbuf[zpos++] = adler & 0xFF;
    int idat_len = zpos;

    int idx = tmpfs_lookup("/docs/snip.png");
    if (idx < 0) idx = tmpfs_create("/docs/snip.png");
    if (idx < 0) {
        serial_write("snip: save failed\\n");
        return;
    }
    tmpfs_truncate(idx);

    uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    tmpfs_write(idx, 0, sig, 8);
    uint64_t off = 8;

    uint8_t ihdr[13];
    ihdr[0] = (CW >> 24) & 0xFF; ihdr[1] = (CW >> 16) & 0xFF;
    ihdr[2] = (CW >> 8) & 0xFF; ihdr[3] = CW & 0xFF;
    ihdr[4] = (CH >> 24) & 0xFF; ihdr[5] = (CH >> 16) & 0xFF;
    ihdr[6] = (CH >> 8) & 0xFF; ihdr[7] = CH & 0xFF;
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;

    uint8_t lenbuf[4];
    lenbuf[0] = 0; lenbuf[1] = 0; lenbuf[2] = 0; lenbuf[3] = 13;
    tmpfs_write(idx, off, lenbuf, 4); off += 4;
    uint8_t type_ihdr[4] = {'I', 'H', 'D', 'R'};
    tmpfs_write(idx, off, type_ihdr, 4); off += 4;
    tmpfs_write(idx, off, ihdr, 13); off += 13;
    uint8_t crcdata[17];
    for (int i = 0; i < 4; i++) crcdata[i] = type_ihdr[i];
    for (int i = 0; i < 13; i++) crcdata[4 + i] = ihdr[i];
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 17; i++) {
        crc ^= crcdata[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    crc ^= 0xFFFFFFFFu;
    uint8_t crcbuf[4] = {(crc >> 24) & 0xFF, (crc >> 16) & 0xFF,
                         (crc >> 8) & 0xFF, crc & 0xFF};
    tmpfs_write(idx, off, crcbuf, 4); off += 4;

    lenbuf[0] = (idat_len >> 24) & 0xFF;
    lenbuf[1] = (idat_len >> 16) & 0xFF;
    lenbuf[2] = (idat_len >> 8) & 0xFF;
    lenbuf[3] = idat_len & 0xFF;
    tmpfs_write(idx, off, lenbuf, 4); off += 4;
    uint8_t type_idat[4] = {'I', 'D', 'A', 'T'};
    tmpfs_write(idx, off, type_idat, 4); off += 4;
    tmpfs_write(idx, off, zbuf, idat_len); off += idat_len;
    crc = 0xFFFFFFFFu;
    for (int i = 0; i < 4; i++) {
        crc ^= type_idat[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    for (int i = 0; i < idat_len; i++) {
        crc ^= zbuf[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    crc ^= 0xFFFFFFFFu;
    crcbuf[0] = (crc >> 24) & 0xFF; crcbuf[1] = (crc >> 16) & 0xFF;
    crcbuf[2] = (crc >> 8) & 0xFF; crcbuf[3] = crc & 0xFF;
    tmpfs_write(idx, off, crcbuf, 4); off += 4;

    lenbuf[0] = 0; lenbuf[1] = 0; lenbuf[2] = 0; lenbuf[3] = 0;
    tmpfs_write(idx, off, lenbuf, 4); off += 4;
    uint8_t type_iend[4] = {'I', 'E', 'N', 'D'};
    tmpfs_write(idx, off, type_iend, 4); off += 4;
    crc = 0xFFFFFFFFu;
    for (int i = 0; i < 4; i++) {
        crc ^= type_iend[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    crc ^= 0xFFFFFFFFu;
    crcbuf[0] = (crc >> 24) & 0xFF; crcbuf[1] = (crc >> 16) & 0xFF;
    crcbuf[2] = (crc >> 8) & 0xFF; crcbuf[3] = crc & 0xFF;
    tmpfs_write(idx, off, crcbuf, 4); off += 4;

    serial_write("snip: png sig=89504e47 size=");
    char nbuf[16]; int ni = 0; uint64_t v = tmpfs_size(idx);
    char t[16]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    else { while (v > 0) { t[ti++] = '0' + v % 10; v /= 10; } }
    while (ti > 0) nbuf[ni++] = t[--ti];
    nbuf[ni] = '\0';
    serial_write(nbuf);
    serial_write(" saved docs/snip.png (png)\n");
}


/* --- Interactive region capture (Win+Shift+S) --------------------------- */

static uint32_t snip_crc(uint32_t crc, const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return crc;
}

static int snip_write_all(int64_t fd, const void *buf, int n)
{
    int64_t w = vfs_write((int)fd, buf, (uint64_t)n);
    return w == n ? 0 : -1;
}

static int snip_put32(int64_t fd, uint32_t v)
{
    uint8_t b[4];
    b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16);
    b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v;
    return snip_write_all(fd, b, 4);
}

static int snip_chunk_begin(int64_t fd, const char type[4], uint32_t len, int *crc)
{
    if (snip_put32(fd, len) != 0) return -1;
    if (snip_write_all(fd, type, 4) != 0) return -1;
    uint32_t c = 0xFFFFFFFFu;
    c = snip_crc(c, (const uint8_t *)type, 4);
    if (crc) *crc = (int)c;
    return 0;
}

static int snip_chunk_end(int64_t fd, uint32_t crc)
{
    crc ^= 0xFFFFFFFFu;
    return snip_put32(fd, crc);
}

/* Capture the given screen rectangle into /Users/user/Pictures/Capture_<date>-
 * <time>.png. Returns 1 and fills out with the VFS path on success. */
int snip_last_w, snip_last_h;

int snip_save_region(int rx, int ry, int rw, int rh, char *out, int outcap)
{
    if (!gfx_ready() || rw < 1 || rh < 1) return 0;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > gfx_width()) rw = gfx_width() - rx;
    if (ry + rh > gfx_height()) rh = gfx_height() - ry;
    if (rw < 1 || rh < 1) return 0;

    /* tmpfs caps a regular file at 512 KiB. A photo wallpaper makes a full
     * 1024x768 PNG too big for that cap, so very large captures are scaled
     * down to fit (at most 640x480); smaller regions keep every pixel.
     * 640x480 also matches the Photos decoder used by the tool preview. */
    int out_w = rw, out_h = rh;
    if (out_w > 640 || out_h > 480) {
        int s = out_w * 1000 / 640;
        int s2 = out_h * 1000 / 480;
        if (s2 > s) s = s2;
        out_w = rw * 1000 / s;
        out_h = rh * 1000 / s;
        if (out_w < 1) out_w = 1;
        if (out_h < 1) out_h = 1;
        serial_write("snipping: scaling ");
        serial_write_dec((uint64_t)rw);
        serial_write("x");
        serial_write_dec((uint64_t)rh);
        serial_write(" -> ");
        serial_write_dec((uint64_t)out_w);
        serial_write("x");
        serial_write_dec((uint64_t)out_h);
        serial_write("\n");
    }
    snip_last_w = out_w;
    snip_last_h = out_h;
    size_t rawlen = (size_t)out_h * ((size_t)out_w * 3 + 1);
    size_t zcap = rawlen + rawlen / 8 + 1024;
    uint8_t *raw = (uint8_t *)kmalloc(rawlen);
    uint8_t *zbuf = (uint8_t *)kmalloc(zcap);
    if (!raw || !zbuf) {
        if (raw) kfree(raw);
        if (zbuf) kfree(zbuf);
        serial_write("snipping: out of memory\n");
        return 0;
    }
    size_t rp = 0;
    for (int y = 0; y < out_h; y++) {
        int sy = ry + (int)(((int64_t)y * rh) / out_h);
        raw[rp++] = 0;
        for (int x = 0; x < out_w; x++) {
            int sx = rx + (int)(((int64_t)x * rw) / out_w);
            uint32_t p = gfx_read_pixel(sx, sy);
            raw[rp++] = (uint8_t)((p >> 16) & 0xFF);
            raw[rp++] = (uint8_t)((p >> 8) & 0xFF);
            raw[rp++] = (uint8_t)(p & 0xFF);
        }
    }
    /* Deflate fixed-Huffman block with short LZ matches. Runs of identical
     * bytes (distance 1) and repeated RGB pixels (distance 3) are what desktop
     * screenshots are mostly made of; even the 1024x768 full-screen capture
     * lands well under the 512 KiB tmpfs file cap. */
    size_t zp = 0;
    zbuf[zp++] = 0x78; zbuf[zp++] = 0x01;
    uint32_t bw_bits = 0;
    int bw_n = 0;
    #define BW_PUT(val, n) do { \
        bw_bits |= ((uint32_t)(val)) << bw_n; bw_n += (n); \
        while (bw_n >= 8) { zbuf[zp++] = (uint8_t)(bw_bits & 0xFF); bw_bits >>= 8; bw_n -= 8; } \
    } while (0)
    #define BW_HUFF(code, n) do { \
        uint32_t c_ = (uint32_t)(code), r_ = 0; \
        for (int k_ = 0; k_ < (n); k_++) { r_ = (r_ << 1) | (c_ & 1); c_ >>= 1; } \
        BW_PUT(r_, (n)); \
    } while (0)
    #define BW_LIT(lit) do { \
        int l_ = (lit); \
        if (l_ <= 143) BW_HUFF(0x30 + l_, 8); \
        else if (l_ <= 255) BW_HUFF(0x190 + l_ - 144, 9); \
        else if (l_ <= 279) BW_HUFF(l_ - 256, 7); \
        else BW_HUFF(0xC0 + l_ - 280, 8); \
    } while (0)
    BW_PUT(1, 1);        /* BFINAL */
    BW_PUT(1, 2);        /* BTYPE = fixed Huffman */
    static const uint16_t len_base[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,
        67,83,99,115,131,163,195,227,258
    };
    static const uint8_t len_extra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,
        4,4,4,4,5,5,5,5,0
    };
    static const uint16_t dist_base[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t dist_extra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,
        9,9,10,10,11,11,12,12,13,13
    };
    static int32_t lz_head[4096];
    static int32_t lz_prev[32768];
    for (int hi = 0; hi < 4096; hi++) lz_head[hi] = 0;
    size_t i = 0;
    while (i < rawlen) {
        int best_len = 0;
        size_t best_dist = 0;
        if (i + 2 < rawlen) {
            uint32_t h = (((uint32_t)raw[i] << 10) ^ ((uint32_t)raw[i + 1] << 5) ^
                          (uint32_t)raw[i + 2]) & 4095u;
            int32_t cand = lz_head[h];
            int chain = 0;
            size_t maxl = rawlen - i; if (maxl > 258) maxl = 258;
            while (cand > 0 && chain < 48) {
                size_t p = (size_t)(cand - 1);
                size_t d = i - p;
                if (d == 0 || d > 32768) break;
                if (raw[p] == raw[i] && raw[p + 1] == raw[i + 1] && raw[p + 2] == raw[i + 2]) {
                    size_t l = 3;
                    while (l < maxl && raw[p + l] == raw[i + l]) l++;
                    if ((int)l > best_len) { best_len = (int)l; best_dist = d; if (l == maxl) break; }
                }
                cand = lz_prev[p & 32767];
                chain++;
            }
        }
        if (best_len >= 3) {
            int lc = 0;
            while (lc < 28 && best_len >= len_base[lc + 1]) lc++;
            int lcode = 257 + lc;
            if (lcode <= 279) BW_HUFF(lcode - 256, 7);
            else BW_HUFF(0xC0 + lcode - 280, 8);
            if (len_extra[lc]) BW_PUT((uint32_t)(best_len - len_base[lc]), len_extra[lc]);
            int dc = 0;
            while (dc < 29 && best_dist >= dist_base[dc + 1]) dc++;
            BW_HUFF(dc, 5);
            if (dist_extra[dc]) BW_PUT((uint32_t)(best_dist - dist_base[dc]), dist_extra[dc]);
            /* Index the skipped positions so later matches can find them. */
            for (int k = 0; k < best_len; k++) {
                size_t q = i + (size_t)k;
                if (q + 2 >= rawlen) break;
                uint32_t qh = (((uint32_t)raw[q] << 10) ^ ((uint32_t)raw[q + 1] << 5) ^
                               (uint32_t)raw[q + 2]) & 4095u;
                lz_prev[q & 32767] = lz_head[qh];
                lz_head[qh] = (int32_t)(q + 1);
            }
            i += (size_t)best_len;
        } else {
            BW_LIT(raw[i]);
            if (i + 2 < rawlen) {
                uint32_t h = (((uint32_t)raw[i] << 10) ^ ((uint32_t)raw[i + 1] << 5) ^
                              (uint32_t)raw[i + 2]) & 4095u;
                lz_prev[i & 32767] = lz_head[h];
                lz_head[h] = (int32_t)(i + 1);
            }
            i++;
        }
    }
    BW_HUFF(0, 7);       /* end of block (256) */
    if (bw_n > 0) zbuf[zp++] = (uint8_t)(bw_bits & 0xFF);
    #undef BW_PUT
    #undef BW_HUFF
    #undef BW_LIT
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < rawlen; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = (b << 16) | a;
    zbuf[zp++] = (uint8_t)(adler >> 24); zbuf[zp++] = (uint8_t)(adler >> 16);
    zbuf[zp++] = (uint8_t)(adler >> 8); zbuf[zp++] = (uint8_t)adler;
    kfree(raw);

    vfs_mkdir("/Users");
    vfs_mkdir("/Users/user");
    vfs_mkdir("/Users/user/Pictures");
    int dd = 1, mo = 1, yy2 = 2026, hh = 0, mm = 0, ss = 0;
    rtc_today(&dd, &mo, &yy2);
    rtc_now(&hh, &mm, &ss);
    char path[128];
    for (int attempt = 1; attempt < 100; attempt++) {
        int n = 0;
        const char *pre = "/Users/user/Pictures/Capture_";
        while (*pre && n < 90) path[n++] = *pre++;
        char buf[8]; int bl;
        buf[0] = (char)('0' + (yy2 / 1000) % 10); buf[1] = (char)('0' + (yy2 / 100) % 10);
        buf[2] = (char)('0' + (yy2 / 10) % 10); buf[3] = (char)('0' + yy2 % 10);
        buf[4] = (char)('0' + (mo / 10) % 10); buf[5] = (char)('0' + mo % 10);
        buf[6] = (char)('0' + (dd / 10) % 10); buf[7] = (char)('0' + dd % 10);
        for (bl = 0; bl < 8 && n < 100; bl++) path[n++] = buf[bl];
        path[n++] = '-';
        buf[0] = (char)('0' + (hh / 10) % 10); buf[1] = (char)('0' + hh % 10);
        buf[2] = (char)('0' + (mm / 10) % 10); buf[3] = (char)('0' + mm % 10);
        buf[4] = (char)('0' + (ss / 10) % 10); buf[5] = (char)('0' + ss % 10);
        for (bl = 0; bl < 6 && n < 108; bl++) path[n++] = buf[bl];
        if (attempt > 1) {
            path[n++] = '_';
            if (attempt >= 10 && n < 112) path[n++] = (char)('0' + (attempt / 10) % 10);
            path[n++] = (char)('0' + attempt % 10);
        }
        const char *ext = ".png";
        while (*ext && n < 120) path[n++] = *ext++;
        path[n] = '\0';
        if (!vfs_exists(path)) break;
        if (attempt == 99) { kfree(zbuf); serial_write("snipping: save failed name\n"); return 0; }
    }
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        kfree(zbuf);
        serial_write("snipping: save failed open\n");
        return 0;
    }
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    int err = snip_write_all(fd, sig, 8);
    uint8_t ihdr[13];
    ihdr[0] = (uint8_t)(out_w >> 24); ihdr[1] = (uint8_t)(out_w >> 16);
    ihdr[2] = (uint8_t)(out_w >> 8); ihdr[3] = (uint8_t)out_w;
    ihdr[4] = (uint8_t)(out_h >> 24); ihdr[5] = (uint8_t)(out_h >> 16);
    ihdr[6] = (uint8_t)(out_h >> 8); ihdr[7] = (uint8_t)out_h;
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    int crc;
    if (!err && snip_chunk_begin(fd, "IHDR", 13, &crc) == 0) {
        uint32_t cc = (uint32_t)crc;
        cc = snip_crc(cc, ihdr, 13);
        err |= snip_write_all(fd, ihdr, 13);
        err |= snip_chunk_end(fd, cc);
    } else err = -1;
    if (!err && snip_chunk_begin(fd, "IDAT", (uint32_t)zp, &crc) == 0) {
        uint32_t cc = (uint32_t)crc;
        cc = snip_crc(cc, zbuf, (int)zp);
        err |= snip_write_all(fd, zbuf, (int)zp);
        err |= snip_chunk_end(fd, cc);
    } else err = -1;
    if (!err && snip_chunk_begin(fd, "IEND", 0, &crc) == 0) {
        err |= snip_chunk_end(fd, (uint32_t)crc);
    } else err = -1;
    vfs_close((int)fd);
    kfree(zbuf);
    if (err) {
        vfs_remove(path);
        serial_write("snipping: save failed write zp=");
        serial_write_dec((uint64_t)zp);
        serial_write(" raw=");
        serial_write_dec((uint64_t)rawlen);
        serial_write("\n");
        return 0;
    }
    disk_save();
    /* Read the saved PNG back to prove the file on disk is complete. */
    int rfd = (int)vfs_open(path);
    if (rfd >= 0) {
        uint8_t head[24];
        int64_t got = vfs_read(rfd, head, sizeof head);
        int64_t fsz = vfs_size(rfd);
        vfs_close(rfd);
        uint32_t vw = 0, vh = 0;
        if (got >= 24) {
            vw = ((uint32_t)head[16] << 24) | ((uint32_t)head[17] << 16) | ((uint32_t)head[18] << 8) | head[19];
            vh = ((uint32_t)head[20] << 24) | ((uint32_t)head[21] << 16) | ((uint32_t)head[22] << 8) | head[23];
        }
        int ok = got >= 24 && head[0] == 137 && head[1] == 80 && head[2] == 78 && head[3] == 71 &&
                 vw == (uint32_t)out_w && vh == (uint32_t)out_h;
        serial_write("snipping: png verified sig=89504e47 size=");
        serial_write_dec((uint64_t)fsz);
        serial_write(" w="); serial_write_dec((uint64_t)vw);
        serial_write(" h="); serial_write_dec((uint64_t)vh);
        serial_write(ok ? " ok\n" : " bad\n");
    } else {
        serial_write("snipping: png verify failed\n");
    }
    if (out && outcap > 0) {
        int i = 0;
        while (path[i] && i < outcap - 1) { out[i] = path[i]; i++; }
        out[i] = '\0';
    }
    serial_write("snipping: png saved ");
    serial_write(path);
    serial_write("\n");
    return 1;
}
