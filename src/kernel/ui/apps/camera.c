/* WindClone — Caméra.
 *
 * Aperçu de test (aucune webcam n'est exposée par le noyau), sélecteur
 * Photo / Vidéo, déclencheur et galerie des prises. Chaque photo est aussi
 * écrite en BMP réel dans /Images/CameraN.bmp sur le disque de données.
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

#define CAM_BMP_W 160
#define CAM_BMP_H 120
#define CAM_BMP_BYTES (54 + CAM_BMP_W * CAM_BMP_H * 3)
static uint8_t cam_bmp[CAM_BMP_BYTES];

static void cam_put16(uint8_t *p, int v)
{
    p[0] = (uint8_t)(v & 255);
    p[1] = (uint8_t)((v >> 8) & 255);
}
static void cam_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 255);
    p[1] = (uint8_t)((v >> 8) & 255);
    p[2] = (uint8_t)((v >> 16) & 255);
    p[3] = (uint8_t)((v >> 24) & 255);
}

/* Write the current test frame as a real 24-bit BMP, bottom-up, so Photos and
 * Explorer open it and it survives a reboot like any other user file. */
static void camera_save_bmp(int n)
{
    static const uint32_t skies[3] = { 0x2F6CB5, 0x4E8FD4, 0x8FBEE8 };
    uint32_t sky = skies[(n < 0 ? 0 : n) % 3];
    int sr = (int)((sky >> 16) & 255), sg = (int)((sky >> 8) & 255), sb = (int)(sky & 255);
    cam_bmp[0] = 'B'; cam_bmp[1] = 'M';
    cam_put32(cam_bmp + 2, (uint32_t)CAM_BMP_BYTES);
    cam_put32(cam_bmp + 6, 0);
    cam_put32(cam_bmp + 10, 54);
    cam_put32(cam_bmp + 14, 40);
    cam_put32(cam_bmp + 18, CAM_BMP_W);
    cam_put32(cam_bmp + 22, CAM_BMP_H);
    cam_put16(cam_bmp + 26, 1);
    cam_put16(cam_bmp + 28, 24);
    cam_put32(cam_bmp + 30, 0);
    cam_put32(cam_bmp + 34, CAM_BMP_W * CAM_BMP_H * 3);
    cam_put32(cam_bmp + 38, 2835);
    cam_put32(cam_bmp + 42, 2835);
    cam_put32(cam_bmp + 46, 0);
    cam_put32(cam_bmp + 50, 0);
    uint8_t *px = cam_bmp + 54;
    for (int row = 0; row < CAM_BMP_H; row++) {
        int sy = CAM_BMP_H - 1 - row;       /* BMP rows are bottom-up */
        for (int col = 0; col < CAM_BMP_W; col++) {
            int r, g, b;
            int horizon = CAM_BMP_H * 58 / 100;
            if (sy < horizon) {
                int t = sy * 100 / horizon;
                r = sr + (190 - sr) * t / 100;
                g = sg + (220 - sg) * t / 100;
                b = sb + (240 - sb) * t / 100;
                int dx = col - (CAM_BMP_W - 34), dy = sy - 22;
                if (dx * dx + dy * dy < 14 * 14) { r = 0xFF; g = 0xE2; b = 0x8A; }
            } else {
                int ridge = (col * 14 / CAM_BMP_W + (n % 3) * 7) % 26;
                if (sy < horizon + 16 + ridge) { r = 0x3F; g = 0x7A; b = 0x55; }
                else { r = 0x1F; g = 0x4A; b = 0x38; }
                if (sy >= CAM_BMP_H - 8) {
                    static const uint32_t bars[4] = { 0xE74C3C, 0xF1C40F, 0x2ECC71, 0x3498DB };
                    int bi = (col * 4 / CAM_BMP_W + n) % 4;
                    r = (int)((bars[bi] >> 16) & 255);
                    g = (int)((bars[bi] >> 8) & 255);
                    b = (int)(bars[bi] & 255);
                }
            }
            *px++ = (uint8_t)b; *px++ = (uint8_t)g; *px++ = (uint8_t)r;
        }
    }
    vfs_mkdir("/Images");
    char path[40];
    int pi = 0;
    const char *pre = "/Images/Camera";
    while (*pre && pi < 30) path[pi++] = *pre++;
    char num[16]; int ni = 0; int v = n < 0 ? 0 : n;
    if (v == 0) num[ni++] = '0';
    while (v > 0) { num[ni++] = (char)('0' + v % 10); v /= 10; }
    while (ni > 0 && pi < 35) path[pi++] = num[--ni];
    const char *ext = ".bmp";
    while (*ext && pi < 39) path[pi++] = *ext++;
    path[pi] = '\0';
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd >= 0) {
        vfs_write(fd, cam_bmp, (uint64_t)CAM_BMP_BYTES);
        vfs_close(fd);
        disk_save();
        serial_write("camera: wrote ");
        serial_write(path);
        serial_write(" bytes=");
        serial_write_dec((uint64_t)CAM_BMP_BYTES);
        serial_write("\n");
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

void camerawin_open(void)
{
    active = 1;
    recording = 0;
    selected = -1;
    serial_write("camera: opened\n");
    serial_write("camera: no camera device detected, test frame fallback\n");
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
    return active && recording;
}

/* Image de test : ciel dégradé, soleil, collines et repère de cadrage. */
static void draw_test_frame(int x, int y, int w, int h, int variant)
{
    static const uint32_t skies[3] = {
        0x4A90D9, 0x6FA8DC, 0x8FBEE8
    };
    int sky = skies[(variant < 0 ? 0 : variant) % 3];
    gfx_fill(x, y, w, h, gfx_rgb(0x10, 0x14, 0x1A));
    int sh = h * 58 / 100;
    for (int i = 0; i < 6; i++) {
        int yy = y + i * sh / 6;
        int hh = sh / 6 + 1;
        uint32_t c = sky;
        if (i == 0) c = gfx_rgb(0x2F, 0x6C, 0xB5);
        else if (i == 1) c = gfx_rgb(0x3D, 0x7F, 0xC8);
        else if (i == 2) c = gfx_rgb(0x4E, 0x8F, 0xD4);
        else if (i == 3) c = gfx_rgb(0x62, 0x9F, 0xDC);
        else if (i == 4) c = gfx_rgb(0x7C, 0xB1, 0xE3);
        else c = gfx_rgb(0x9E, 0xC6, 0xEA);
        gfx_fill(x, yy, w, hh, c);
    }
    /* Soleil */
    int sun = w / 7;
    if (sun < 26) sun = 26;
    if (sun > 54) sun = 54;
    int sx = x + w - sun - w / 8;
    int sy = y + sh / 6;
    gfx_round_rect(sx - 4, sy - 4, sun + 8, sun + 8, (sun + 8) / 2, gfx_rgb(0xF6, 0xC3, 0x53));
    gfx_round_rect(sx, sy, sun, sun, sun / 2, gfx_rgb(0xFF, 0xE2, 0x8A));
    /* Collines */
    gfx_round_rect(x - w / 8, y + sh - h / 10, w / 2 + w / 8, h / 2, h / 4, gfx_rgb(0x3F, 0x7A, 0x55));
    gfx_round_rect(x + w / 2 - w / 12, y + sh - h / 8, w / 2 + w / 6, h / 2, h / 4, gfx_rgb(0x2E, 0x63, 0x47));
    gfx_fill(x, y + sh + h / 8, w, h - sh - h / 8, gfx_rgb(0x1F, 0x4A, 0x38));
    /* Repère central */
    int cx = x + w / 2, cy = y + h / 2;
    uint32_t mark = gfx_rgb(0xFF, 0xFF, 0xFF);
    gfx_fill(cx - 18, cy, 12, 1, mark);
    gfx_fill(cx + 6, cy, 12, 1, mark);
    gfx_fill(cx, cy - 18, 1, 12, mark);
    gfx_fill(cx, cy + 6, 1, 12, mark);
    /* Variante de prise : bandes colorées discrètes en bas */
    if (variant > 0) {
        static const uint32_t cols[4] = { 0xE74C3C, 0xF1C40F, 0x2ECC71, 0x3498DB };
        int bw = w / 8;
        for (int i = 0; i < 4; i++)
            gfx_fill(x + (i + (variant % 4)) * bw % (w - bw), y + h - 8, bw, 8,
                     gfx_rgb((cols[(i + variant) % 4] >> 16) & 255,
                             (cols[(i + variant) % 4] >> 8) & 255,
                             cols[(i + variant) % 4] & 255));
    }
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

void camerawin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, w11_bg());
    /* Barre supérieure */
    gfx_fill(x, y, w, 46, w11_layer());
    w11_separator(x, y + 45, w);
    bold(x + 18, y + 14, "Caméra", w11_ink());
    int mx = x + w - 252;
    w11_pivot(mx, y + 8, 112, 30, "Photo", mode_video == 0, 0);
    w11_pivot(mx + 116, y + 8, 112, 30, "Vidéo", mode_video != 0, 0);

    /* Aperçu */
    int px = px_of(x, w), py = py_of(y), pw = pw_of(w), ph = ph_of(h);
    w11_panel(px, py, pw, ph, 10);
    int ix = px + 8, iy = py + 8, iw = pw - 16, ih = ph - 16;
    if (selected >= 0 && selected < shot_count)
        draw_shot_frame(ix, iy, iw, ih, selected);
    else
        draw_test_frame(ix, iy, iw, ih, shot_count);
    /* Bandeau d'information dans l'aperçu */
    gfx_round_rect(ix + 8, iy + 8, 178, 22, 6, gfx_rgb(0x10, 0x14, 0x1A));
    txt(ix + 16, iy + 12, "Aucune caméra · image de test", w11_white());
    /* Message clair, comme Windows Camera quand aucun périphérique n'est
     * présent ; l'image de test reste affichée derrière en repli. */
    {
        int cw = iw - 32;
        if (cw > 430) cw = 430;
        int chh = 54;
        int cx2 = ix + (iw - cw) / 2;
        int cy2 = iy + ih - chh - 12;
        if (cy2 < iy + 36) cy2 = iy + 36;
        gfx_round_rect(cx2, cy2, cw, chh, 8, gfx_rgb(0x10, 0x14, 0x1A));
        gfx_text_ui_bold(cx2 + 14, cy2 + 10, "Aucune caméra détectée", w11_white());
        txt(cx2 + 14, cy2 + 31,
            "Branchez une webcam puis rouvrez Caméra. Image de test affichée.",
            gfx_rgb(0xD0, 0xD7, 0xE0));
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
    txt(x + 22, by + 30, recording ? "Enregistrement en cours…" : "Aucune caméra détectée - image de test",
        w11_muted());
    int sx = shutter_x(x, w), sy = shutter_y(y, h);
    if (mode_video && recording) {
        w11_box(sx, sy, 190, 36, 6, gfx_rgb(0xC4, 0x2B, 0x1C), gfx_rgb(0xC4, 0x2B, 0x1C));
        int lw = gfx_text_ui_width("Arrêter la vidéo");
        txt(sx + (190 - lw) / 2, sy + 11, "Arrêter la vidéo", w11_white());
    } else {
        w11_button(sx, sy, 190, 36, mode_video ? "Enregistrer la vidéo" : "Prendre la photo", 0, 1, 1);
    }
    txt(x + w - 190, by + 23, "Espace : déclencher  M : mode", w11_muted());
}

void camerawin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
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
            serial_write("\n");
            serial_write("camera: gallery ");
            serial_write_dec((uint64_t)shot_count);
            serial_write(" shots\n");
            camera_save_bmp(photo_n);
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
            if (shot_count >= CAM_MAX) return;
            shots[shot_count].kind = 0;
            shots[shot_count].duration = 0;
            shot_count++;
            photo_n++;
            selected = shot_count - 1;
            serial_write("camera: photo saved #");
            serial_write_dec((uint64_t)photo_n);
            serial_write("\n");
            serial_write("camera: gallery ");
            serial_write_dec((uint64_t)shot_count);
            serial_write(" shots\n");
            camera_save_bmp(photo_n);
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
