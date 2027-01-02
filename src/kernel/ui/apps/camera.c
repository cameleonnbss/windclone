/* WindClone — Caméra.
 *
 * Périphérique vidéo virtuel : aucun capteur physique n'est exposé par le
 * noyau, donc l'application expose deux caméras virtuelles propres dont le
 * flux est généré à la volée (paysage animé, mire animée), avec changement
 * de périphérique dans l'interface. Sélecteur Photo / Vidéo, déclencheur et
 * galerie des prises. Chaque photo est aussi écrite en PNG réel (RGB 8 bits,
 * 160x120, deflate stocké et CRC32) dans /Images/CameraN.png sur le disque
 * de données.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "camera.h"
#include "win11.h"
#include "gfx.h"
#include "serial.h"
#include "timer.h"
#include "vfs.h"
#include "disk.h"

#define CAM_MAX 10
#define CAM_DEV_N 2
struct cam_shot {
    int kind;              /* 0 photo, 1 vidéo */
    int duration;          /* centièmes de seconde pour une vidéo */
};
static struct cam_shot shots[CAM_MAX];
static int shot_count;
static int active;
static int mode_video;
static int recording;
static uint64_t rec_start;
static int selected = -1;
static int photo_n, video_n;
static int dev_idx;
static uint64_t last_frame, last_log;
static uint32_t frame_no;

#define CAM_BMP_W 160
#define CAM_BMP_H 120
#define CAM_BMP_BYTES (54 + CAM_BMP_W * CAM_BMP_H * 3)
#define CAM_RAW_BYTES (CAM_BMP_H * (1 + CAM_BMP_W * 3))
#define CAM_PNG_BYTES (8 + 25 + 12 + 5 + CAM_RAW_BYTES + 4 + 12)
static uint8_t cam_bmp[CAM_PNG_BYTES];

static const char *dev_name(int d)
{
    return d == 1 ? "Mire virtuelle 2" : "Caméra virtuelle 1";
}
static const char *dev_slug(int d)
{
    return d == 1 ? "virtual-2" : "virtual-1";
}
static const char *dev_mode(int d)
{
    return d == 1 ? "animated test pattern" : "animated landscape";
}


/* One pixel of the virtual video stream, generated from the device and the
 * current 100 Hz tick so the picture moves every frame. Used both on screen
 * (preview and gallery) and by the BMP writer. */
static uint32_t frame_pixel(int dev, int x, int y, int w, int h, uint64_t tick)
{
    int sec = (int)(tick / 100);
    int cs = (int)(tick % 100);
    if (w <= 0 || h <= 0) return 0;
    if (dev == 1) {
        /* Mire animée : barres verticales, balayage horizontal et carré
         * rebondissant, ce qui rend le flux visiblement vivant. */
        static const uint32_t cols[8] = {
            0xFFFFFF, 0xE8E81C, 0x1CE8E8, 0x1CE81C, 0xE81CE8, 0xE81C1C, 0x1C1CE8, 0x303030
        };
        int bi = x * 8 / w;
        uint32_t c = cols[bi & 7];
        if (y > h * 3 / 4) {
            int g = 255 - ((x + y) & 31);
            if (x < w / 2) c = ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
            else {
                int v = (x * 255) / w;
                c = ((uint32_t)(v) << 16) | ((uint32_t)(v) << 8) | (uint32_t)(v);
            }
        }
        int sweep = (sec * 37 + cs / 4) % w;
        int d = x - sweep;
        if (d >= -3 && d <= 3) c = 0xFFFFFF;
        int bx = (int)((long)(sec * 23 + cs / 4) % (long)(w - 20));
        int by = (int)((long)(sec * 17 + 20) % (long)(h / 2));
        by = h / 2 - by;
        if (x >= bx && x < bx + 18 && y >= by && y < by + 18) c = 0xFF4000;
        return c;
    }
    /* Paysage animé : dégradé de ciel, soleil qui monte et descend, nuages qui
     * défilent, collines et bandes d'herbe qui ondulent. */
    int sh = h * 58 / 100;
    if (y < sh) {
        static const uint32_t sky[6] = {
            0x2F6CB5, 0x3D7FC8, 0x4E8FD4, 0x629FDC, 0x7CB1E3, 0x9EC6EA
        };
        int band = y * 6 / sh;
        if (band < 0) band = 0;
        if (band > 5) band = 5;
        uint32_t c = sky[band];
        int sun = w / 7;
        if (sun < 26) sun = 26;
        if (sun > 54) sun = 54;
        int sx = w - sun - w / 8;
        int sy = sh / 6 + ((sec / 2) % 9) - 4;
        int dx = x - (sx + sun / 2), dy = y - (sy + sun / 2);
        if (dx * dx + dy * dy < (sun / 2 + 3) * (sun / 2 + 3)) c = 0xF6C353;
        if (dx * dx + dy * dy < (sun / 2) * (sun / 2)) c = 0xFFE28A;
        /* Nuages : trois amas arrondis qui défilent à des vitesses différentes. */
        for (int k = 0; k < 3; k++) {
            int cw = w / 5 + k * 12;
            int cx = (int)((long)(sec * (9 + k * 5) + k * 97) % (long)(w + cw + 40)) - cw - 20;
            int cy = sh / 5 + k * sh / 8;
            int ex = cw / 2;
            int qx = x - (cx + cw / 2), qy = y - cy;
            if (qx * qx * 9 + qy * qy * 25 < ex * ex * 9) c = 0xFFFFFF;
        }
        return c;
    }
    int ground = y - sh;
    int wave = (x * 14 / w + (sec / 2) + (dev * 7)) % 26;
    if (ground < 16 + wave) return 0x3F7A55;
    if (ground < 28 + wave / 2) return 0x2E6347;
    if (y >= h - 8) {
        static const uint32_t bars[4] = { 0xE74C3C, 0xF1C40F, 0x2ECC71, 0x3498DB };
        return bars[((x * 4 / w) + (sec / 3)) & 3];
    }
    return 0x1F4A38;
}

static uint32_t cam_crc(uint32_t crc, const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return crc;
}

static int cam_put_crc(int p, int from)
{
    uint32_t crc = cam_crc(0xFFFFFFFFu, cam_bmp + from, p - from) ^ 0xFFFFFFFFu;
    cam_bmp[p++] = (uint8_t)(crc >> 24);
    cam_bmp[p++] = (uint8_t)(crc >> 16);
    cam_bmp[p++] = (uint8_t)(crc >> 8);
    cam_bmp[p++] = (uint8_t)crc;
    return p;
}

/* Write the current virtual frame as a real PNG (RGB 8 bits, 160x120), with
 * one stored deflate block, CRC32 per chunk and Adler32, so Photos, Explorer
 * and any PNG reader open it and it survives a reboot like a user file. */
static void camera_save_png(int n)
{
    int p = 0;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    for (int i = 0; i < 8; i++) cam_bmp[p++] = sig[i];
    int h = p;
    cam_bmp[p++] = 0; cam_bmp[p++] = 0; cam_bmp[p++] = 0; cam_bmp[p++] = 13;
    cam_bmp[p++] = 'I'; cam_bmp[p++] = 'H'; cam_bmp[p++] = 'D'; cam_bmp[p++] = 'R';
    int hd = p;
    cam_bmp[p++] = 0; cam_bmp[p++] = 0;
    cam_bmp[p++] = (uint8_t)(CAM_BMP_W >> 8); cam_bmp[p++] = (uint8_t)CAM_BMP_W;
    cam_bmp[p++] = 0; cam_bmp[p++] = 0;
    cam_bmp[p++] = (uint8_t)(CAM_BMP_H >> 8); cam_bmp[p++] = (uint8_t)CAM_BMP_H;
    cam_bmp[p++] = 8; cam_bmp[p++] = 2; cam_bmp[p++] = 0; cam_bmp[p++] = 0; cam_bmp[p++] = 0;
    p = cam_put_crc(p, h + 4);
    (void)hd;
    int d = p;
    uint32_t zlen = 5u + (uint32_t)CAM_RAW_BYTES + 4u;
    cam_bmp[p++] = (uint8_t)(zlen >> 24); cam_bmp[p++] = (uint8_t)(zlen >> 16);
    cam_bmp[p++] = (uint8_t)(zlen >> 8); cam_bmp[p++] = (uint8_t)zlen;
    cam_bmp[p++] = 'I'; cam_bmp[p++] = 'D'; cam_bmp[p++] = 'A'; cam_bmp[p++] = 'T';
    cam_bmp[p++] = 0x01;                /* BFINAL=1, BTYPE=00 (stocke) */
    cam_bmp[p++] = (uint8_t)(CAM_RAW_BYTES & 255);
    cam_bmp[p++] = (uint8_t)((CAM_RAW_BYTES >> 8) & 255);
    cam_bmp[p++] = (uint8_t)(~CAM_RAW_BYTES & 255);
    cam_bmp[p++] = (uint8_t)(((~CAM_RAW_BYTES) >> 8) & 255);
    uint64_t tick = timer_ticks() + (uint64_t)n * 7;
    uint32_t a = 1, b = 0;
    for (int row = 0; row < CAM_BMP_H; row++) {
        cam_bmp[p++] = 0;               /* filtre None */
        for (int col = 0; col < CAM_BMP_W; col++) {
            uint32_t c = frame_pixel(dev_idx, col, row, CAM_BMP_W, CAM_BMP_H, tick);
            uint8_t r = (uint8_t)((c >> 16) & 255);
            uint8_t g = (uint8_t)((c >> 8) & 255);
            uint8_t bl = (uint8_t)(c & 255);
            cam_bmp[p++] = r; cam_bmp[p++] = g; cam_bmp[p++] = bl;
            a = (a + r) % 65521u; b = (b + a) % 65521u;
            a = (a + g) % 65521u; b = (b + a) % 65521u;
            a = (a + bl) % 65521u; b = (b + a) % 65521u;
        }
    }
    uint32_t adler = (b << 16) | a;
    cam_bmp[p++] = (uint8_t)(adler >> 24); cam_bmp[p++] = (uint8_t)(adler >> 16);
    cam_bmp[p++] = (uint8_t)(adler >> 8); cam_bmp[p++] = (uint8_t)adler;
    p = cam_put_crc(p, d + 4);
    int e = p;
    cam_bmp[p++] = 0; cam_bmp[p++] = 0; cam_bmp[p++] = 0; cam_bmp[p++] = 0;
    cam_bmp[p++] = 'I'; cam_bmp[p++] = 'E'; cam_bmp[p++] = 'N'; cam_bmp[p++] = 'D';
    p = cam_put_crc(p, e + 4);
    vfs_mkdir("/Images");
    char path[40];
    int pi = 0;
    const char *pre = "/Images/Camera";
    while (*pre && pi < 30) path[pi++] = *pre++;
    char num[16]; int ni = 0; int v = n < 0 ? 0 : n;
    if (v == 0) num[ni++] = '0';
    while (v > 0) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 35) path[pi++] = num[--ni];
    const char *ext = ".png";
    while (*ext && pi < 39) path[pi++] = *ext++;
    path[pi] = '\0';
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        vfs_write(fd, cam_bmp, (uint64_t)p);
        vfs_close(fd);
        disk_save();
        serial_write("camera: wrote ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)p);
        serial_write("\n");
        int64_t rfd = vfs_open(path);
        if (rfd >= 0) {
            int64_t got = vfs_read(rfd, cam_bmp, (uint64_t)p);
            vfs_close(rfd);
            int sigok = got == (int64_t)p && cam_bmp[0] == 0x89 && cam_bmp[1] == 'P' &&
                        cam_bmp[2] == 'N' && cam_bmp[3] == 'G';
            int ihdrok = sigok && cam_bmp[12] == 'I' && cam_bmp[13] == 'H' &&
                         cam_bmp[14] == 'D' && cam_bmp[15] == 'R';
            int iendok = sigok && cam_bmp[p - 8] == 'I' && cam_bmp[p - 7] == 'E' &&
                         cam_bmp[p - 6] == 'N' && cam_bmp[p - 5] == 'D' &&
                         cam_bmp[p - 4] == 0xAE && cam_bmp[p - 3] == 0x42 &&
                         cam_bmp[p - 2] == 0x60 && cam_bmp[p - 1] == 0x82;
            int wchk = ihdrok && cam_bmp[16] == 0 && cam_bmp[17] == 0 &&
                       cam_bmp[18] == 0 && cam_bmp[19] == CAM_BMP_W;
            int hchk = ihdrok && cam_bmp[20] == 0 && cam_bmp[21] == 0 &&
                       cam_bmp[22] == 0 && cam_bmp[23] == CAM_BMP_H;
            serial_write("camera: png check signature=");
            serial_write_dec((uint64_t)sigok);
            serial_write(" ihdr=");
            serial_write_dec((uint64_t)ihdrok);
            serial_write(" iend=");
            serial_write_dec((uint64_t)iendok);
            serial_write(" size=");
            serial_write_dec((uint64_t)wchk);
            serial_write("x");
            serial_write_dec((uint64_t)hchk);
            serial_write(" read=");
            serial_write_dec((uint64_t)got);
            serial_write("\n");
        }
    } else {
        serial_write("camera: write failed ");
        serial_write(path);
        serial_write("\n");
    }
}

static void txt(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static void bold(int x, int y, const char *s, uint32_t c) { gfx_text_ui_bold(x, y, s, c); }

static void fmt_secs(char *out, int cs)
{
    int s = cs / 100;
    if (s < 0) s = 0;
    int m = s / 60;
    s %= 60;
    out[0] = (char)('0' + (m / 10) % 10);
    out[1] = (char)('0' + m % 10);
    out[2] = ':';
    out[3] = (char)('0' + s / 10);
    out[4] = (char)('0' + s % 10);
    out[5] = '\0';
}

static void camera_log_stream(const char *why)
{
    serial_write("camera: virtual stream ");
    serial_write(why);
    serial_write(" device=");
    serial_write(dev_slug(dev_idx));
    serial_write(" mode=");
    serial_write(dev_mode(dev_idx));
    serial_write(" frame=");
    serial_write_dec((uint64_t)frame_no);
    serial_write("\n");
}

static void camera_select_device(int d)
{
    if (d < 0) d = 0;
    d %= CAM_DEV_N;
    if (recording) {
        recording = 0;
        serial_write("camera: video cancelled\n");
    }
    dev_idx = d;
    selected = -1;
    serial_write("camera: device ");
    serial_write(dev_slug(dev_idx));
    serial_write(" name=");
    serial_write(dev_name(dev_idx));
    serial_write(" mode=");
    serial_write(dev_mode(dev_idx));
    serial_write("\n");
    camera_log_stream("generated on the fly");
}

void camerawin_open(void)
{
    active = 1;
    recording = 0;
    selected = -1;
    dev_idx = 0;
    frame_no = 0;
    last_frame = 0;
    last_log = 0;
    serial_write("camera: opened\n");
    serial_write("camera: no physical camera detected, virtual device active\n");
    serial_write("camera: device ");
    serial_write(dev_slug(dev_idx));
    serial_write(" name=");
    serial_write(dev_name(dev_idx));
    serial_write(" mode=");
    serial_write(dev_mode(dev_idx));
    serial_write("\n");
    camera_log_stream("generated on the fly");
}

int camerawin_active(void) { return active; }

void camerawin_close(void)
{
    if (!active) return;
    if (recording) {
        recording = 0;
        serial_write("camera: video cancelled\n");
    }
    active = 0;
    serial_write("camera: closed\n");
}

int camerawin_tick(void)
{
    if (!active) return 0;
    uint64_t tk = timer_ticks();
    uint64_t fr = tk / 20;              /* flux virtuel a 5 images/s */
    if (fr == last_frame) return 0;
    last_frame = fr;
    frame_no++;
    if (tk - last_log >= 100 || last_log == 0) {
        last_log = tk;
        camera_log_stream("frame");
    }
    return 1;
}

/* Aperçu du flux virtuel courant, dessiné à la volée (pas d'image fixe). */
static void draw_virtual_frame(int x, int y, int w, int h, int dev, uint64_t tick)
{
    if (w <= 0 || h <= 0) return;
    int step = 2;
    if (w > 480) step = 4;
    for (int py = 0; py < h; py += step) {
        for (int px = 0; px < w; px += step) {
            uint32_t c = frame_pixel(dev, px, py, w, h, tick);
            gfx_fill(x + px, y + py, (px + step <= w) ? step : w - px,
                     (py + step <= h) ? step : h - py, c);
        }
    }
    /* Repère central, comme un viseur de caméra. */
    int cx = x + w / 2, cy = y + h / 2;
    uint32_t mark = 0xFFFFFF;
    if ((tick / 50) % 2 == 0) {
        gfx_fill(cx - 18, cy, 12, 1, mark);
        gfx_fill(cx + 6, cy, 12, 1, mark);
        gfx_fill(cx, cy - 18, 1, 12, mark);
        gfx_fill(cx, cy + 6, 1, 12, mark);
    }
    /* Horodatage et numéro de flux, générés à la volée. */
    char ov[32];
    int o = 0;
    const char *p = "LIVE ";
    while (*p) ov[o++] = *p++;
    ov[o++] = (char)('0' + ((tick / 100) % 10));
    ov[o++] = '.';
    ov[o++] = (char)('0' + ((tick / 10) % 10));
    ov[o++] = 's';
    ov[o] = '\0';
    gfx_round_rect(x + 8, y + h - 28, 100, 20, 5, 0x10141A);
    txt(x + 14, y + h - 24, ov, 0xFFFFFF);
}

/* Aperçu d'une prise de la galerie : motif coloré avec repère. */
static void draw_shot_frame(int x, int y, int w, int h, int idx)
{
    static const uint32_t bases[5] = { 0x2B5D8A, 0x6A4C93, 0x1B7F5A, 0x9C4A3C, 0x3A6B7C };
    uint32_t b = bases[idx % 5];
    uint32_t r = (b >> 16) & 255, g = (b >> 8) & 255, bl = b & 255;
    gfx_fill(x, y, w, h, gfx_rgb((int)(r / 2), (int)(g / 2), (int)(bl / 2)));
    for (int i = 0; i < 5; i++) {
        uint32_t c = gfx_rgb((int)((r + i * 24) & 255), (int)((g + i * 18) & 255), (int)((bl + i * 28) & 255));
        gfx_fill(x + (i * w) / 5, y, w / 5 + 1, h, c);
    }
    int cx = x + w / 2, cy = y + h / 2;
    gfx_round_rect(cx - 20, cy - 20, 40, 40, 20, gfx_rgb(0x10, 0x14, 0x1A));
    gfx_round_rect(cx - 16, cy - 16, 32, 32, 16, gfx_rgb(0xF2, 0xF2, 0xF2));
    gfx_round_rect(cx - 9, cy - 9, 18, 18, 9, gfx_rgb(0x20, 0x20, 0x20));
}

static int px_of(int x, int w) { (void)w; return x + 18; }
static int pw_of(int w) { return w - 252; }
static int py_of(int y) { return y + 60; }
static int ph_of(int h) { return h - 132; }
static int gx_of(int x, int w) { return x + w - 222; }
static int gw_of(void) { return 204; }
static int shutter_x(int x, int w) { return px_of(x, w) + (pw_of(w) - 190) / 2; }
static int shutter_y(int y, int h) { return y + h - 54; }
static int dev_btn_x(int x) { return x + 96; }
static int dev_btn_w(int x, int w) { return (x + w - 252) - (x + 96) - 10; }

void camerawin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (dev_btn_w(x, w) < 120) { /* small windows: keep the device button usable */ }
    gfx_fill(x, y, w, h, w11_bg());
    /* Barre supérieure */
    gfx_fill(x, y, w, 46, w11_layer());
    w11_separator(x, y + 45, w);
    bold(x + 18, y + 14, "Caméra", w11_ink());
    int dbx = dev_btn_x(x), dbw = dev_btn_w(x, w);
    if (dbw < 150) dbw = 150;
    w11_box(dbx, y + 8, dbw, 30, 6, w11_control(), w11_border_strong());
    txt(dbx + 10, y + 15, dev_name(dev_idx), w11_ink());
    int mx = x + w - 252;
    w11_pivot(mx, y + 8, 112, 30, "Photo", mode_video == 0, 0);
    w11_pivot(mx + 116, y + 8, 112, 30, "Vidéo", mode_video != 0, 0);

    /* Aperçu du flux virtuel généré à la volée */
    int px = px_of(x, w), py = py_of(y), pw = pw_of(w), ph = ph_of(h);
    w11_panel(px, py, pw, ph, 10);
    int ix = px + 8, iy = py + 8, iw = pw - 16, ih = ph - 16;
    if (selected >= 0 && selected < shot_count)
        draw_shot_frame(ix, iy, iw, ih, selected);
    else
        draw_virtual_frame(ix, iy, iw, ih, dev_idx, timer_ticks());
    /* Bandeau d'information dans l'aperçu */
    gfx_round_rect(ix + 8, iy + 8, 238, 22, 6, gfx_rgb(0x10, 0x14, 0x1A));
    {
        char hdr[64];
        int o = 0;
        const char *p = "Flux virtuel · ";
        while (*p && o < 40) hdr[o++] = *p++;
        const char *nm = dev_name(dev_idx);
        while (*nm && o < 60) hdr[o++] = *nm++;
        hdr[o] = '\0';
        txt(ix + 16, iy + 12, hdr, w11_white());
    }
    if (recording) {
        gfx_round_rect(ix + iw - 132, iy + 8, 124, 22, 6, gfx_rgb(0xB4, 0x24, 0x1E));
        gfx_round_rect(ix + iw - 124, iy + 15, 8, 8, 4, w11_white());
        int cs = (int)((timer_ticks() - rec_start) * 100 / 100);
        char tb[8];
        fmt_secs(tb, cs);
        txt(ix + iw - 110, iy + 12, "REC ", w11_white());
        txt(ix + iw - 78, iy + 12, tb, w11_white());
    } else if (selected >= 0 && selected < shot_count) {
        char lb[32];
        int n = 0;
        const char *p = shots[selected].kind ? "Vidéo " : "Photo ";
        while (*p && n < 20) lb[n++] = *p++;
        lb[n++] = (char)('1' + selected);
        lb[n] = '\0';
        gfx_round_rect(ix + iw - 100, iy + 8, 92, 22, 6, gfx_rgb(0x10, 0x14, 0x1A));
        txt(ix + iw - 90, iy + 12, lb, w11_white());
    }

    /* Galerie */
    int gx = gx_of(x, w), gy = py, gw = gw_of(), gh = ph;
    w11_panel(gx, gy, gw, gh, 10);
    bold(gx + 12, gy + 12, "Galerie", w11_ink());
    char gb[24];
    int gn = 0;
    const char *gp = "Prises : ";
    while (*gp) gb[gn++] = *gp++;
    gb[gn++] = (char)('0' + (shot_count / 10) % 10);
    gb[gn++] = (char)('0' + shot_count % 10);
    gb[gn] = '\0';
    txt(gx + gw - 12 - gfx_text_ui_width(gb), gy + 12, gb, w11_muted());
    w11_separator(gx + 12, gy + 32, gw - 24);
    if (shot_count == 0) {
        txt(gx + 12, gy + 48, "Aucune prise", w11_muted());
        txt(gx + 12, gy + 68, "Le déclencheur ajoute", w11_muted());
        txt(gx + 12, gy + 84, "une prise ici.", w11_muted());
    }
    int row = 42;
    int maxrows = (gh - 44) / row;
    int first = shot_count > maxrows ? shot_count - maxrows : 0;
    for (int k = 0; k < maxrows && first + k < shot_count; k++) {
        int i = first + k;
        int ry = gy + 40 + k * row;
        if (i == selected)
            w11_box(gx + 6, ry - 2, gw - 12, row - 4, 6, w11_accent_soft(), w11_accent());
        else if (i == shot_count - 1 && selected < 0)
            w11_box(gx + 6, ry - 2, gw - 12, row - 4, 6, w11_layer(), w11_border());
        int tx = gx + 12, ty = ry + 2, tw = 54, th = 32;
        w11_box(tx, ty, tw, th, 5, w11_bg(), w11_border());
        draw_shot_frame(tx + 2, ty + 2, tw - 4, th - 4, i);
        char lb[24];
        int n = 0;
        const char *p = shots[i].kind ? "Vidéo " : "Photo ";
        while (*p && n < 18) lb[n++] = *p++;
        lb[n++] = (char)('1' + i);
        lb[n] = '\0';
        txt(tx + tw + 8, ty + 3, lb, w11_ink());
        if (shots[i].kind) {
            char db[16];
            fmt_secs(db, shots[i].duration);
            txt(tx + tw + 8, ty + 18, db, w11_muted());
        } else {
            txt(tx + tw + 8, ty + 18, "Photo", w11_muted());
        }
    }

    /* Barre inférieure */
    int by = y + h - 62;
    gfx_fill(x, by, w, 62, w11_layer());
    w11_separator(x, by, w);
    txt(x + 22, by + 12, mode_video ? "Mode vidéo" : "Mode photo", w11_ink());
    txt(x + 22, by + 30, recording ? "Enregistrement en cours…" : "Périphérique virtuel - flux généré à la volée",
        w11_muted());
    int sx = shutter_x(x, w), sy = shutter_y(y, h);
    if (mode_video && recording) {
        w11_box(sx, sy, 190, 36, 6, gfx_rgb(0xC4, 0x2B, 0x1C), gfx_rgb(0xC4, 0x2B, 0x1C));
        int lw = gfx_text_ui_width("Arrêter la vidéo");
        txt(sx + (190 - lw) / 2, sy + 11, "Arrêter la vidéo", w11_white());
    } else {
        w11_button(sx, sy, 190, 36, mode_video ? "Enregistrer la vidéo" : "Prendre la photo", 0, 1, 1);
    }
    txt(x + w - 250, by + 23, "Espace : déclencher  M : mode  D : périphérique", w11_muted());
}

static void camera_capture_photo(void)
{
    if (shot_count >= CAM_MAX) {
        serial_write("camera: gallery full\n");
        return;
    }
    shots[shot_count].kind = 0;
    shots[shot_count].duration = 0;
    shot_count++;
    photo_n++;
    selected = shot_count - 1;
    serial_write("camera: photo saved #");
    serial_write_dec((uint64_t)photo_n);
    serial_write(" device=");
    serial_write(dev_slug(dev_idx));
    serial_write("\n");
    serial_write("camera: gallery ");
    serial_write_dec((uint64_t)shot_count);
    serial_write(" shots\n");
    camera_save_png(photo_n);
}

void camerawin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    /* Bouton de changement de peripherique virtuel. */
    int dbx = dev_btn_x(x), dbw = dev_btn_w(x, w);
    if (dbw < 150) dbw = 150;
    if (mx >= dbx && mx < dbx + dbw && my >= y + 8 && my < y + 38) {
        camera_select_device(dev_idx + 1);
        return;
    }
    /* Onglets de mode */
    int mtx = x + w - 252;
    if (my >= y + 8 && my < y + 38) {
        if (mx >= mtx && mx < mtx + 112) {
            if (mode_video && recording) { recording = 0; serial_write("camera: video cancelled\n"); }
            mode_video = 0;
            serial_write("camera: mode photo\n");
            return;
        }
        if (mx >= mtx + 116 && mx < mtx + 228) {
            mode_video = 1;
            serial_write("camera: mode video\n");
            return;
        }
    }
    /* Déclencheur */
    int sx = shutter_x(x, w), sy = shutter_y(y, h);
    if (mx >= sx && mx < sx + 190 && my >= sy && my < sy + 36) {
        if (!mode_video) {
            camera_capture_photo();
        } else if (!recording) {
            recording = 1;
            rec_start = timer_ticks();
            selected = -1;
            serial_write("camera: video started\n");
        } else {
            int cs = (int)((timer_ticks() - rec_start) * 100 / 100);
            if (cs < 1) cs = 1;
            recording = 0;
            if (shot_count >= CAM_MAX) {
                serial_write("camera: gallery full\n");
                return;
            }
            shots[shot_count].kind = 1;
            shots[shot_count].duration = cs;
            shot_count++;
            video_n++;
            selected = shot_count - 1;
            serial_write("camera: video saved #");
            serial_write_dec((uint64_t)video_n);
            serial_write("\n");
            serial_write("camera: gallery ");
            serial_write_dec((uint64_t)shot_count);
            serial_write(" shots\n");
        }
        return;
    }
    /* Galerie : sélection d'une vignette */
    int gx = gx_of(x, w), gy = py_of(y);
    int gw = gw_of(), gh = ph_of(h);
    if (mx >= gx && mx < gx + gw && my >= gy + 38 && my < gy + gh) {
        int row = 42;
        int maxrows = (gh - 44) / row;
        int first = shot_count > maxrows ? shot_count - maxrows : 0;
        int k = (my - (gy + 40)) / row;
        if (k >= 0 && k < maxrows && first + k < shot_count) {
            int i = first + k;
            selected = i;
            serial_write("camera: gallery select #");
            serial_write_dec((uint64_t)(i + 1));
            serial_write("\n");
        }
    }
    (void)photo_n; (void)video_n;
}

void camerawin_key(int ch)
{
    if (!active) return;
    if (ch == ' ') {
        if (!mode_video) {
            camera_capture_photo();
        } else if (!recording) {
            recording = 1;
            rec_start = timer_ticks();
            selected = -1;
            serial_write("camera: video started\n");
        } else {
            int cs = (int)((timer_ticks() - rec_start) * 100 / 100);
            if (cs < 1) cs = 1;
            recording = 0;
            if (shot_count < CAM_MAX) {
                shots[shot_count].kind = 1;
                shots[shot_count].duration = cs;
                shot_count++;
                video_n++;
                selected = shot_count - 1;
                serial_write("camera: video saved #");
                serial_write_dec((uint64_t)video_n);
                serial_write("\n");
                serial_write("camera: gallery ");
                serial_write_dec((uint64_t)shot_count);
                serial_write(" shots\n");
            }
        }
    } else if (ch == 'd' || ch == 'D') {
        camera_select_device(dev_idx + 1);
    } else if (ch == 'm' || ch == 'M') {
        if (mode_video && recording) { recording = 0; serial_write("camera: video cancelled\n"); }
        mode_video = !mode_video;
        serial_write(mode_video ? "camera: mode video\n" : "camera: mode photo\n");
    } else if (ch == 'p' || ch == 'P') {
        if (mode_video && recording) { recording = 0; serial_write("camera: video cancelled\n"); }
        mode_video = 0;
        serial_write("camera: mode photo\n");
    } else if (ch == 'v' || ch == 'V') {
        mode_video = 1;
        serial_write("camera: mode video\n");
    } else if (ch == 'g' || ch == 'G') {
        if (shot_count > 0) {
            selected = selected < 0 ? 0 : (selected + 1) % shot_count;
            serial_write("camera: gallery select #");
            serial_write_dec((uint64_t)(selected + 1));
            serial_write("\n");
        }
    }
}
