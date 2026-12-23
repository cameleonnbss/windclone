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

/* Capture the given screen rectangle into /Images/Captures/Capture_<date>-
 * <time>.png. Returns 1 and fills out with the VFS path on success. */
int snip_save_region(int rx, int ry, int rw, int rh, char *out, int outcap)
{
    if (!gfx_ready() || rw < 1 || rh < 1) return 0;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > gfx_width()) rw = gfx_width() - rx;
    if (ry + rh > gfx_height()) rh = gfx_height() - ry;
    if (rw < 1 || rh < 1) return 0;

    size_t rawlen = (size_t)rh * ((size_t)rw * 3 + 1);
    size_t zcap = rawlen + (rawlen / 65535 + 2) * 5 + 16;
    uint8_t *raw = (uint8_t *)kmalloc(rawlen);
    uint8_t *zbuf = (uint8_t *)kmalloc(zcap);
    if (!raw || !zbuf) {
        if (raw) kfree(raw);
        if (zbuf) kfree(zbuf);
        serial_write("snipping: out of memory\n");
        return 0;
    }
    size_t rp = 0;
    for (int y = 0; y < rh; y++) {
        raw[rp++] = 0;
        for (int x = 0; x < rw; x++) {
            uint32_t p = gfx_read_pixel(rx + x, ry + y);
            raw[rp++] = (uint8_t)((p >> 16) & 0xFF);
            raw[rp++] = (uint8_t)((p >> 8) & 0xFF);
            raw[rp++] = (uint8_t)(p & 0xFF);
        }
    }
    size_t zp = 0;
    zbuf[zp++] = 0x78; zbuf[zp++] = 0x01;
    size_t remaining = rawlen, roff = 0;
    while (remaining > 0) {
        int chunk = remaining > 65535 ? 65535 : (int)remaining;
        int last = (remaining == (size_t)chunk) ? 1 : 0;
        zbuf[zp++] = (uint8_t)last;
        zbuf[zp++] = (uint8_t)(chunk & 0xFF);
        zbuf[zp++] = (uint8_t)((chunk >> 8) & 0xFF);
        zbuf[zp++] = (uint8_t)((~chunk) & 0xFF);
        zbuf[zp++] = (uint8_t)(((~chunk) >> 8) & 0xFF);
        for (int i = 0; i < chunk; i++) zbuf[zp++] = raw[roff + (size_t)i];
        roff += (size_t)chunk;
        remaining -= (size_t)chunk;
    }
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < rawlen; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = (b << 16) | a;
    zbuf[zp++] = (uint8_t)(adler >> 24); zbuf[zp++] = (uint8_t)(adler >> 16);
    zbuf[zp++] = (uint8_t)(adler >> 8); zbuf[zp++] = (uint8_t)adler;
    kfree(raw);

    vfs_mkdir("/Images/Captures");
    int dd = 1, mo = 1, yy2 = 2026, hh = 0, mm = 0, ss = 0;
    rtc_today(&dd, &mo, &yy2);
    rtc_now(&hh, &mm, &ss);
    char path[128];
    for (int attempt = 1; attempt < 100; attempt++) {
        int n = 0;
        const char *pre = "/Images/Captures/Capture_";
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
    ihdr[0] = (uint8_t)(rw >> 24); ihdr[1] = (uint8_t)(rw >> 16);
    ihdr[2] = (uint8_t)(rw >> 8); ihdr[3] = (uint8_t)rw;
    ihdr[4] = (uint8_t)(rh >> 24); ihdr[5] = (uint8_t)(rh >> 16);
    ihdr[6] = (uint8_t)(rh >> 8); ihdr[7] = (uint8_t)rh;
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
        serial_write("snipping: save failed write\n");
        return 0;
    }
    disk_save();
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
