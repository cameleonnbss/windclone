/* vrecwin.c — Outil Capture video Windows 11 (0.1.939).
 *
 * Enregistre une zone choisie par l'utilisateur a la souris (deux clics dans
 * le plan d'ecran de la fenetre) en une suite d'images RGB24 capturees par
 * gfx_read_pixel() toutes les 100 ms. Le fichier /Videos/capture.wcap est
 * ecrit sur le disque (VFS + disk_save) et relu apres redemarrage. Debut et
 * fin au clavier : R demarre, S arrete, Q ferme. La duree et le nombre
 * d'images sont affiches en direct. A l'arret, le fichier est relu (en-tete
 * WCV1, premiere et derniere image FRM1) pour prouver qu'il est valide.
 *
 * Format du fichier :
 *   0..3   "WCV1"
 *   4..5   largeur  (u16 LE)
 *   6..7   hauteur  (u16 LE)
 *   8..9   octets par pixel (u16 LE, 3)
 *   10..11 nombre d'images (u16 LE, mis a jour a l'arret)
 *   12..13 intervalle en ms (u16 LE, 100)
 *   14..15 reserve (0)
 *   puis, pour chaque image : "FRM1" + index (u32 LE) + w*h*3 octets RGB.
 */
#include <stdint.h>
#include <stddef.h>
#include "vrecwin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "vfs.h"
#include "disk.h"

#define VR_MAXW 640
#define VR_MAXH 480
#define VR_BPP 3
#define VR_PAYLOAD (VR_MAXW * VR_MAXH * VR_BPP)
#define VR_HDR_BYTES 16
#define VR_INTERVAL_TICKS 10   /* 100 ms a 100 Hz */
#define VR_MAX_FRAMES 65535
#define VR_PATH "/Videos/capture.wcap"
#define VR_MAP_W 220
#define VR_MAP_H 165
#define VR_MAP_LX 12
#define VR_MAP_LY 160

static int vr_active;
static int vr_recording;
static int vr_fd = -1;
static int vr_frames;
static int vr_last_frames;
static int vr_last_w, vr_last_h;
static uint64_t vr_start_tick;
static uint64_t vr_last_cap;
static uint64_t vr_last_draw;
static uint64_t vr_bytes;
static uint64_t vr_duration_ms;
static int vr_zx = 100, vr_zy = 100, vr_zw = 160, vr_zh = 120;
static int vr_anchor = 0;
static int vr_ax, vr_ay;
static int vr_origin_x, vr_origin_y, vr_origin_w, vr_origin_h;
static uint8_t vr_payload[VR_PAYLOAD];

static void vr_putnum(const char *label, uint64_t v)
{
    serial_write(label);
    serial_write_dec(v);
}

static void vr_put16(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
}

static uint16_t vr_get16(const uint8_t *b)
{
    return (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
}

static uint32_t vr_get32(const uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static void vr_put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
    b[2] = (uint8_t)((v >> 16) & 0xFF);
    b[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void vr_header(uint8_t *h, int w, int hh, int frames)
{
    h[0] = 'W'; h[1] = 'C'; h[2] = 'V'; h[3] = '1';
    vr_put16(h + 4, (uint16_t)w);
    vr_put16(h + 6, (uint16_t)hh);
    vr_put16(h + 8, VR_BPP);
    vr_put16(h + 10, (uint16_t)frames);
    vr_put16(h + 12, (uint16_t)(VR_INTERVAL_TICKS * 10));
    vr_put16(h + 14, 0);
}

static uint64_t vr_frame_size(void)
{
    return 8 + (uint64_t)vr_zw * (uint64_t)vr_zh * VR_BPP;
}

static void vr_log_zone(void)
{
    vr_putnum("vrec: zone x=", (uint64_t)vr_zx);
    vr_putnum(" y=", (uint64_t)vr_zy);
    vr_putnum(" w=", (uint64_t)vr_zw);
    vr_putnum(" h=", (uint64_t)vr_zh);
    serial_write("\n");
}

static void vr_capture_frame(void)
{
    if (!vr_recording || vr_fd < 0) return;
    if (vr_frames >= VR_MAX_FRAMES) return;
    int sw = gfx_width(), sh = gfx_height();
    for (int y = 0; y < vr_zh; y++) {
        for (int x = 0; x < vr_zw; x++) {
            int sx = vr_zx + x, sy = vr_zy + y;
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            if (sx >= sw) sx = sw - 1;
            if (sy >= sh) sy = sh - 1;
            uint32_t p = gfx_read_pixel(sx, sy);
            uint8_t *d = &vr_payload[(y * vr_zw + x) * VR_BPP];
            d[0] = (uint8_t)((p >> 16) & 0xFF);
            d[1] = (uint8_t)((p >> 8) & 0xFF);
            d[2] = (uint8_t)(p & 0xFF);
        }
    }
    uint8_t fh[8];
    fh[0] = 'F'; fh[1] = 'R'; fh[2] = 'M'; fh[3] = '1';
    vr_put32(fh + 4, (uint32_t)vr_frames);
    uint64_t payload_len = (uint64_t)vr_zw * (uint64_t)vr_zh * VR_BPP;
    if (vfs_write(vr_fd, fh, 8) != 8 || vfs_write(vr_fd, vr_payload, payload_len) != (int64_t)payload_len) {
        serial_write("vrec: write failed\n");
        return;
    }
    vr_frames++;
    vr_bytes = (uint64_t)VR_HDR_BYTES + (uint64_t)vr_frames * vr_frame_size();
    if (vr_frames == 1 || (vr_frames % 10) == 0) {
        char b[80]; int n = 0;
        const char *p = "vrec: frame ";
        for (int i = 0; p[i]; i++) b[n++] = p[i];
        char r[16]; int ri = 0; int v = vr_frames;
        if (v == 0) r[ri++] = '0';
        while (v > 0 && ri < 16) { r[ri++] = (char)('0' + (v % 10)); v /= 10; }
        while (ri > 0) b[n++] = r[--ri];
        const char *q = " bytes=";
        for (int i = 0; q[i]; i++) b[n++] = q[i];
        uint64_t bb = vr_frame_size();
        char r2[24]; int ri2 = 0;
        if (bb == 0) r2[ri2++] = '0';
        while (bb > 0 && ri2 < 24) { r2[ri2++] = (char)('0' + (int)(bb % 10)); bb /= 10; }
        while (ri2 > 0 && n < 70) b[n++] = r2[--ri2];
        b[n++] = '\n'; b[n] = '\0';
        serial_write(b);
    }
}

static void vr_verify(void)
{
    int idx = vfs_open(VR_PATH);
    uint8_t h[16];
    for (int i = 0; i < 16; i++) h[i] = 0;
    int rn = 0;
    uint64_t size = 0;
    if (idx >= 0) {
        size = (uint64_t)vfs_size(idx);
        rn = (int)vfs_read(idx, h, 16);
    }
    int magic_ok = (rn == 16 && h[0] == 'W' && h[1] == 'C' && h[2] == 'V' && h[3] == '1');
    int w = magic_ok ? (int)vr_get16(h + 4) : 0;
    int hh = magic_ok ? (int)vr_get16(h + 6) : 0;
    int bpp = magic_ok ? (int)vr_get16(h + 8) : 0;
    int frames = magic_ok ? (int)vr_get16(h + 10) : 0;
    serial_write("vrec: verify magic=");
    serial_write(magic_ok ? "WCV1" : "BAD");
    vr_putnum(" width=", (uint64_t)w);
    vr_putnum(" height=", (uint64_t)hh);
    vr_putnum(" bpp=", (uint64_t)bpp);
    vr_putnum(" frames=", (uint64_t)frames);
    vr_putnum(" bytes=", size);
    serial_write("\n");
    if (frames > 0 && idx >= 0) {
        uint8_t f0[8], fl[8];
        for (int i = 0; i < 8; i++) { f0[i] = 0; fl[i] = 0; }
        uint64_t fsz = 8 + (uint64_t)w * (uint64_t)hh * VR_BPP;
        vfs_seek(idx, VR_HDR_BYTES, 0);
        vfs_read(idx, f0, 8);
        vfs_seek(idx, (int64_t)(VR_HDR_BYTES + (uint64_t)(frames - 1) * fsz), 0);
        vfs_read(idx, fl, 8);
        int f0ok = (f0[0] == 'F' && f0[1] == 'R' && f0[2] == 'M' && f0[3] == '1' && vr_get32(f0 + 4) == 0);
        int flok = (fl[0] == 'F' && fl[1] == 'R' && fl[2] == 'M' && fl[3] == '1' &&
                    vr_get32(fl + 4) == (uint32_t)(frames - 1));
        serial_write("vrec: verify frame0=");
        serial_write(f0ok ? "FRM1" : "BAD");
        vr_putnum(" index=", f0ok ? 0 : 999);
        serial_write(" last=");
        serial_write(flok ? "FRM1" : "BAD");
        vr_putnum(" index=", flok ? (uint64_t)(frames - 1) : 999);
        serial_write("\n");
    }
    if (idx >= 0) vfs_close(idx);
}

static void vr_log_disk_file(void)
{
    int idx = vfs_open(VR_PATH);
    if (idx < 0) {
        serial_write("vrec: disk file absent\n");
        return;
    }
    uint8_t h[16];
    for (int i = 0; i < 16; i++) h[i] = 0;
    uint64_t size = (uint64_t)vfs_size(idx);
    int rn = (int)vfs_read(idx, h, 16);
    vfs_close(idx);
    int ok = (rn == 16 && h[0] == 'W' && h[1] == 'C' && h[2] == 'V' && h[3] == '1');
    serial_write("vrec: disk file bytes=");
    serial_write_dec(size);
    serial_write(" magic=");
    serial_write(ok ? "WCV1" : "BAD");
    vr_putnum(" width=", ok ? (uint64_t)vr_get16(h + 4) : 0);
    vr_putnum(" height=", ok ? (uint64_t)vr_get16(h + 6) : 0);
    vr_putnum(" bpp=", ok ? (uint64_t)vr_get16(h + 8) : 0);
    vr_putnum(" frames=", ok ? (uint64_t)vr_get16(h + 10) : 0);
    serial_write("\n");
}

static void vr_stop(const char *reason)
{
    if (!vr_recording) return;
    vr_recording = 0;
    vr_duration_ms = (uint64_t)(timer_ticks() - vr_start_tick) * 10ULL;
    if (vr_fd >= 0) {
        uint8_t h[16];
        vr_header(h, vr_zw, vr_zh, vr_frames);
        vfs_seek(vr_fd, 0, 0);
        vfs_write(vr_fd, h, 16);
        vfs_close(vr_fd);
        vr_fd = -1;
        disk_save();
    }
    vr_last_frames = vr_frames;
    vr_last_w = vr_zw;
    vr_last_h = vr_zh;
    serial_write("vrec: stop frames=");
    serial_write_dec((uint64_t)vr_frames);
    serial_write(" bytes=");
    serial_write_dec(vr_bytes);
    serial_write(" duration_ms=");
    serial_write_dec(vr_duration_ms);
    serial_write(" reason=");
    serial_write(reason);
    serial_write("\n");
    vr_verify();
    vr_log_disk_file();
}

static void vr_start(void)
{
    if (vr_recording) {
        serial_write("vrec: already recording\n");
        return;
    }
    vfs_mkdir("/Videos");
    int fd = vfs_open_flags(VR_PATH, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        serial_write("vrec: cannot open disk file\n");
        return;
    }
    uint8_t h[16];
    vr_header(h, vr_zw, vr_zh, 0);
    if (vfs_write(fd, h, 16) != 16) {
        vfs_close(fd);
        serial_write("vrec: header write failed\n");
        return;
    }
    vr_fd = fd;
    vr_recording = 1;
    vr_frames = 0;
    vr_bytes = VR_HDR_BYTES;
    vr_start_tick = timer_ticks();
    vr_last_cap = vr_start_tick;
    vr_duration_ms = 0;
    serial_write("vrec: start zone=");
    serial_write_dec((uint64_t)vr_zx);
    serial_write(",");
    serial_write_dec((uint64_t)vr_zy);
    serial_write(" size=");
    serial_write_dec((uint64_t)vr_zw);
    serial_write("x");
    serial_write_dec((uint64_t)vr_zh);
    serial_write(" format=WCV1 interval_ms=100 file=/Videos/capture.wcap disk=1\n");
    vr_capture_frame();
}

void vrec_open(void)
{
    vr_active = 1;
    vr_recording = 0;
    vr_frames = 0;
    vr_last_frames = 0;
    vr_bytes = 0;
    vr_duration_ms = 0;
    vr_anchor = 0;
    vr_last_draw = timer_ticks();
    serial_write("vrec: opened zone=");
    serial_write_dec((uint64_t)vr_zx);
    serial_write(",");
    serial_write_dec((uint64_t)vr_zy);
    serial_write(" size=");
    serial_write_dec((uint64_t)vr_zw);
    serial_write("x");
    serial_write_dec((uint64_t)vr_zh);
    serial_write(" keys=R start S stop Q close C clear zone\n");
    vr_log_zone();
    vr_log_disk_file();
}

void vrec_close(void)
{
    if (!vr_active) return;
    if (vr_recording) vr_stop("close");
    vr_active = 0;
    vr_recording = 0;
    serial_write("vrec: closed frames=");
    serial_write_dec((uint64_t)vr_last_frames);
    serial_write("\n");
}

int vrec_active(void) { return vr_active; }

static void vr_sample(void)
{
    uint64_t now = timer_ticks();
    if (vr_recording) {
        if (now - vr_last_cap >= VR_INTERVAL_TICKS) {
            vr_last_cap = now;
            vr_capture_frame();
            if (vr_frames >= VR_MAX_FRAMES) vr_stop("limit");
        }
    }
}

int vrec_wants_frame(void)
{
    if (!vr_active) return 0;
    uint64_t now = timer_ticks();
    if (vr_recording) return now - vr_last_cap >= VR_INTERVAL_TICKS;
    return now - vr_last_draw >= 10;
}

void vrec_key(int ch)
{
    if (!vr_active) return;
    if (ch == 'r' || ch == 'R') vr_start();
    else if (ch == 's' || ch == 'S') {
        if (vr_recording) vr_stop("key");
        else serial_write("vrec: stop ignored\n");
    } else if (ch == 'c' || ch == 'C') {
        vr_anchor = 0;
        vr_zx = 100; vr_zy = 100; vr_zw = 160; vr_zh = 120;
        vr_log_zone();
    } else if (ch == 'q' || ch == 'Q') {
        vrec_close();
    }
}

void vrec_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w; (void)h;
    if (!vr_active || vr_recording) return;
    int ox = x + 10 + VR_MAP_LX;
    int oy = y + 40 + VR_MAP_LY;
    if (mx < ox || mx >= ox + VR_MAP_W || my < oy || my >= oy + VR_MAP_H) return;
    int sw = gfx_width(), sh = gfx_height();
    int sx = (mx - ox) * sw / VR_MAP_W;
    int sy = (my - oy) * sh / VR_MAP_H;
    if (!vr_anchor) {
        vr_anchor = 1;
        vr_ax = sx; vr_ay = sy;
        serial_write("vrec: zone anchor x=");
        serial_write_dec((uint64_t)sx);
        serial_write(" y=");
        serial_write_dec((uint64_t)sy);
        serial_write("\n");
        return;
    }
    int x0 = vr_ax < sx ? vr_ax : sx;
    int y0 = vr_ay < sy ? vr_ay : sy;
    int x1 = vr_ax > sx ? vr_ax : sx;
    int y1 = vr_ay > sy ? vr_ay : sy;
    int zw = x1 - x0, zh = y1 - y0;
    if (zw < 16) zw = 16;
    if (zh < 16) zh = 16;
    if (zw > VR_MAXW) zw = VR_MAXW;
    if (zh > VR_MAXH) zh = VR_MAXH;
    if (x0 + zw > sw) x0 = sw - zw;
    if (y0 + zh > sh) y0 = sh - zh;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    vr_zx = x0; vr_zy = y0; vr_zw = zw; vr_zh = zh;
    vr_anchor = 0;
    vr_log_zone();
    vr_log_disk_file();
}

static void vr_text_num(int x, int y, const char *label, uint64_t v, uint32_t color)
{
    char b[80]; int n = 0;
    for (int i = 0; label[i] && n < 70; i++) b[n++] = label[i];
    char r[24]; int ri = 0;
    if (v == 0) r[ri++] = '0';
    while (v > 0 && ri < 24) { r[ri++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (ri > 0 && n < 78) b[n++] = r[--ri];
    b[n] = '\0';
    gfx_text_ui(x, y, b, color);
}

void vrec_draw(int x, int y, int w, int h)
{
    if (!vr_active) return;
    vr_sample();
    vr_last_draw = timer_ticks();
    vr_origin_x = x; vr_origin_y = y; vr_origin_w = w; vr_origin_h = h;
    const uint32_t BG = 0x00F3F3F3;
    const uint32_t BAR = 0x00E8E8E8;
    const uint32_t PANEL = 0x00FFFFFF;
    const uint32_t EDGE = 0x00C8CCD2;
    const uint32_t INK = 0x001A1A1A;
    const uint32_t MUTED = 0x00666666;
    const uint32_t ACC = 0x000078D4;
    const uint32_t REC = 0x00C42B1C;
    gfx_fill(x, y, w, h, BG);
    gfx_fill(x, y, w, 30, BAR);
    gfx_text_ui_bold(x + 10, y + 9, "Outil Capture video", INK);
    int px = x + 10, py = y + 40;
    gfx_fill(px, py, w - 20, h - 96, PANEL);
    gfx_frame(px, py, w - 20, h - 96, EDGE);
    uint64_t now = timer_ticks();
    uint64_t dur = vr_recording ? (uint64_t)(now - vr_start_tick) * 10ULL : vr_duration_ms;
    gfx_text_ui_bold(px + 12, py + 10, vr_recording ? "Enregistrement en cours" : "Pret", vr_recording ? REC : INK);
    vr_text_num(px + 12, py + 32, "Zone : x=", (uint64_t)vr_zx, MUTED);
    vr_text_num(px + 120, py + 32, "y=", (uint64_t)vr_zy, MUTED);
    vr_text_num(px + 180, py + 32, "w=", (uint64_t)vr_zw, MUTED);
    vr_text_num(px + 240, py + 32, "h=", (uint64_t)vr_zh, MUTED);
    vr_text_num(px + 12, py + 52, "Images : ", (uint64_t)(vr_recording ? vr_frames : vr_last_frames), INK);
    vr_text_num(px + 140, py + 52, "Duree : ", dur / 1000ULL, INK);
    gfx_text_ui(px + 236, py + 52, "s", INK);
    vr_text_num(px + 12, py + 72, "Octets : ", vr_recording ? vr_bytes : (uint64_t)(VR_HDR_BYTES + (uint64_t)vr_last_frames * (8 + (uint64_t)vr_last_w * (uint64_t)vr_last_h * VR_BPP)), INK);
    gfx_text_ui(px + 12, py + 94, "Fichier : /Videos/capture.wcap sur le disque (WCV1, RGB24)", MUTED);
    gfx_text_ui(px + 12, py + 114, "R : demarrer   S : arreter   Q : fermer   C : zone par defaut", ACC);
    gfx_text_ui(px + 12, py + 136, "Plan d'ecran : cliquez deux coins pour choisir la zone", MUTED);
    /* Plan d'ecran : la zone est choisie a la souris par deux clics. */
    int ox = px + VR_MAP_LX, oy = py + VR_MAP_LY;
    gfx_fill(ox, oy, VR_MAP_W, VR_MAP_H, 0x00DCE6F0);
    gfx_frame(ox, oy, VR_MAP_W, VR_MAP_H, EDGE);
    int sw = gfx_width(), sh = gfx_height();
    int rx = ox + vr_zx * VR_MAP_W / sw;
    int ry = oy + vr_zy * VR_MAP_H / sh;
    int rw = vr_zw * VR_MAP_W / sw;
    int rh = vr_zh * VR_MAP_H / sh;
    if (rw < 2) rw = 2;
    if (rh < 2) rh = 2;
    gfx_frame(rx, ry, rw, rh, REC);
    if (vr_anchor) {
        int ax = ox + vr_ax * VR_MAP_W / sw;
        int ay = oy + vr_ay * VR_MAP_H / sh;
        gfx_fill(ax - 2, ay - 2, 5, 5, ACC);
    }
    gfx_text_ui(x + 10, y + h - 46, "Le fichier est relu a l'arret et apres redemarrage.", MUTED);
    gfx_text_ui(x + 10, y + h - 28, "Images toutes les 100 ms, sans limite jusqu'a S.", MUTED);
}
