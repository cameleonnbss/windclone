/* WindClone — Snipping Tool: capture the current screen to a PNG file. */
#include <stdint.h>
#include <stddef.h>

#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "tmpfs.h"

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
