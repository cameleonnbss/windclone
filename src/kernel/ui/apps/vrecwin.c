/* vrecwin.c — Outil Capture video Windows 11.
 *
 * Enregistre une zone fixe de l'ecran (100,100 160x120) en une suite d'images
 * RGB24 capturees par gfx_read_pixel() toutes les 100 ms dans le fichier
 * /Videos/capture.wcap du stockage tmpfs. Debut et fin au clavier : R demarre,
 * S arrete, Q ferme la fenetre. La duree et le nombre d'images sont affiches
 * en direct. A l'arret, le fichier est relu (en-tete WCV1, premiere et
 * derniere image FRM1) pour prouver qu'il est valide.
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
#include "tmpfs.h"

#define VR_X 100
#define VR_Y 100
#define VR_W 160
#define VR_H 120
#define VR_BPP 3
#define VR_PAYLOAD (VR_W * VR_H * VR_BPP)
#define VR_FRAME_BYTES (8 + VR_PAYLOAD)
#define VR_HDR_BYTES 16
#define VR_MAX_FRAMES 60
#define VR_INTERVAL_TICKS 10   /* 100 ms a 100 Hz */
#define VR_PATH "/Videos/capture.wcap"

static int vr_active;
static int vr_recording;
static int vr_file = -1;
static int vr_frames;
static int vr_last_frames;
static uint64_t vr_start_tick;
static uint64_t vr_last_cap;
static uint64_t vr_last_draw;
static uint64_t vr_bytes;
static uint64_t vr_duration_ms;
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

static void vr_header(uint8_t *h, int frames)
{
    h[0] = 'W'; h[1] = 'C'; h[2] = 'V'; h[3] = '1';
    vr_put16(h + 4, VR_W);
    vr_put16(h + 6, VR_H);
    vr_put16(h + 8, VR_BPP);
    vr_put16(h + 10, (uint16_t)frames);
    vr_put16(h + 12, (uint16_t)(VR_INTERVAL_TICKS * 10));
    vr_put16(h + 14, 0);
}

static void vr_capture_frame(void)
{
    if (!vr_recording || vr_file < 0) return;
    if (vr_frames >= VR_MAX_FRAMES) return;
    for (int y = 0; y < VR_H; y++) {
        for (int x = 0; x < VR_W; x++) {
            uint32_t p = gfx_read_pixel(VR_X + x, VR_Y + y);
            uint8_t *d = &vr_payload[(y * VR_W + x) * VR_BPP];
            d[0] = (uint8_t)((p >> 16) & 0xFF);
            d[1] = (uint8_t)((p >> 8) & 0xFF);
            d[2] = (uint8_t)(p & 0xFF);
        }
    }
    uint64_t off = (uint64_t)VR_HDR_BYTES + (uint64_t)vr_frames * VR_FRAME_BYTES;
    uint8_t fh[8];
    fh[0] = 'F'; fh[1] = 'R'; fh[2] = 'M'; fh[3] = '1';
    vr_put32(fh + 4, (uint32_t)vr_frames);
    if (tmpfs_write(vr_file, off, fh, 8) < 0 ||
        tmpfs_write(vr_file, off + 8, vr_payload, VR_PAYLOAD) < 0) {
        serial_write("vrec: write failed\n");
        return;
    }
    vr_frames++;
    vr_bytes = (uint64_t)VR_HDR_BYTES + (uint64_t)vr_frames * VR_FRAME_BYTES;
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
        uint64_t bb = (uint64_t)VR_FRAME_BYTES;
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
    uint8_t h[16];
    for (int i = 0; i < 16; i++) h[i] = 0;
    int idx = tmpfs_lookup(VR_PATH);
    int rn = 0;
    if (idx >= 0) rn = (int)tmpfs_read(idx, 0, h, 16);
    int magic_ok = (rn == 16 && h[0] == 'W' && h[1] == 'C' && h[2] == 'V' && h[3] == '1');
    int w = magic_ok ? (int)vr_get16(h + 4) : 0;
    int hh = magic_ok ? (int)vr_get16(h + 6) : 0;
    int bpp = magic_ok ? (int)vr_get16(h + 8) : 0;
    int frames = magic_ok ? (int)vr_get16(h + 10) : 0;
    uint64_t size = (idx >= 0) ? tmpfs_size(idx) : 0;
    serial_write("vrec: verify magic=");
    serial_write(magic_ok ? "WCV1" : "BAD");
    vr_putnum(" width=", (uint64_t)w);
    vr_putnum(" height=", (uint64_t)hh);
    vr_putnum(" bpp=", (uint64_t)bpp);
    vr_putnum(" frames=", (uint64_t)frames);
    vr_putnum(" bytes=", size);
    serial_write("\n");
    if (frames > 0) {
        uint8_t f0[8], fl[8];
        for (int i = 0; i < 8; i++) { f0[i] = 0; fl[i] = 0; }
        if (idx >= 0) {
            tmpfs_read(idx, VR_HDR_BYTES, f0, 8);
            tmpfs_read(idx, (uint64_t)VR_HDR_BYTES + (uint64_t)(frames - 1) * VR_FRAME_BYTES, fl, 8);
        }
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
}

static void vr_stop(const char *reason)
{
    if (!vr_recording) return;
    vr_recording = 0;
    vr_duration_ms = (uint64_t)(timer_ticks() - vr_start_tick) * 10ULL;
    if (vr_file >= 0) {
        uint8_t h[16];
        vr_header(h, vr_frames);
        tmpfs_write(vr_file, 0, h, 16);
    }
    vr_last_frames = vr_frames;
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
}

static void vr_start(void)
{
    if (vr_recording) {
        serial_write("vrec: already recording\n");
        return;
    }
    if (tmpfs_lookup("/Videos") < 0) tmpfs_mkdir("/Videos");
    int idx = tmpfs_lookup(VR_PATH);
    if (idx < 0) idx = tmpfs_create(VR_PATH);
    if (idx < 0) {
        serial_write("vrec: cannot create file\n");
        return;
    }
    tmpfs_truncate(idx);
    vr_file = idx;
    uint8_t h[16];
    vr_header(h, 0);
    if (tmpfs_write(vr_file, 0, h, 16) < 0) {
        serial_write("vrec: header write failed\n");
        return;
    }
    vr_recording = 1;
    vr_frames = 0;
    vr_bytes = VR_HDR_BYTES;
    vr_start_tick = timer_ticks();
    vr_last_cap = vr_start_tick;
    vr_duration_ms = 0;
    serial_write("vrec: start zone=100,100 160x120 format=WCV1 interval_ms=100 file=/Videos/capture.wcap\n");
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
    vr_last_draw = timer_ticks();
    serial_write("vrec: opened zone=100,100 160x120 keys=R start S stop Q close\n");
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
    } else if (ch == 'q' || ch == 'Q') {
        vrec_close();
    }
}

void vrec_click(int mx, int my, int x, int y, int w, int h)
{
    (void)mx; (void)my; (void)x; (void)y; (void)w; (void)h;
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
    uint32_t stc = vr_recording ? REC : INK;
    gfx_text_ui_bold(px + 12, py + 10, vr_recording ? "Enregistrement en cours" : "Pret", stc);
    vr_text_num(px + 12, py + 32, "Zone : 100,100  160x120", 0, MUTED);
    vr_text_num(px + 12, py + 52, "Images : ", (uint64_t)(vr_recording ? vr_frames : vr_last_frames), INK);
    vr_text_num(px + 140, py + 52, "Duree : ", dur / 1000ULL, INK);
    {
        char b[32]; int n = 0;
        const char *u = "s";
        for (int i = 0; i < 1; i++) b[n++] = u[i];
        b[n] = '\0';
        gfx_text_ui(px + 236, py + 52, b, INK);
    }
    vr_text_num(px + 12, py + 72, "Octets : ", vr_recording ? vr_bytes : (uint64_t)(VR_HDR_BYTES + (uint64_t)vr_last_frames * VR_FRAME_BYTES), INK);
    vr_text_num(px + 160, py + 72, "Octets/image : ", VR_FRAME_BYTES, INK);
    gfx_text_ui(px + 12, py + 96, "Fichier : /Videos/capture.wcap  (WCV1, RGB24)", MUTED);
    gfx_text_ui(px + 12, py + 116, "R : demarrer   S : arreter   Q : fermer", ACC);
    gfx_text_ui(px + 12, py + 136, "Le fichier est relu a l'arret pour verification.", MUTED);
    gfx_text_ui(x + 10, y + h - 46, "Debut et fin au clavier (R / S).", MUTED);
    gfx_text_ui(x + 10, y + h - 28, "Zone fixe capturee toutes les 100 ms.", MUTED);
}
