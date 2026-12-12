/* WindClone — Paint: full-screen drawing canvas, mouse-driven. */
#include <stdint.h>
#include <stddef.h>
#include "paint.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "tmpfs.h"
#include "disk.h"
#include "keyboard.h"

#define CW 320
#define CH 240
#define TOOLBAR 40

static int active = 0;
static uint32_t canvas[CW * CH];
static int color_idx = 0;
static int brush = 2;
static int eraser = 0;
static int prev_x = -1, prev_y = -1;
static int was_left = 0;
static int stroke_pixels = 0;
static int total_pixels = 0;

static const uint32_t COLORS[8] = {
    0x000000, 0xFF0000, 0x00AA00, 0x0000FF,
    0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFFFFFF
};

static void canvas_clear(void) {
    for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
    total_pixels = 0;
}

void paint_open(void) {
    active = 1;
    canvas_clear();
    color_idx = 0;
    brush = 2;
    eraser = 0;
    prev_x = -1; prev_y = -1;
    was_left = 0;
    stroke_pixels = 0;
    serial_write("paint: opened\n");
}

int paint_active(void) { return active; }

void paint_close(void) { active = 0; serial_write("paint: closed\n"); }

void paint_key(int ch) {
    if (!active) return;
    if (ch == 27) { paint_close(); return; }
    if (ch == 'c' || ch == 'C') { color_idx = (color_idx + 1) % 8; return; }
    if (ch == '+' || ch == '=') { if (brush < 8) brush++; return; }
    if (ch == '-' || ch == '_') { if (brush > 1) brush--; return; }
    if (ch == 'e' || ch == 'E') { eraser = !eraser; return; }
    if (ch == 'x' || ch == 'X') { canvas_clear(); serial_write("paint: cleared\n"); return; }
    if (ch == 's' || ch == 'S') {
        /* save as PPM P6 */
        int idx = tmpfs_lookup("tmp/paint.ppm");
        if (idx < 0) idx = tmpfs_create("tmp/paint.ppm");
        if (idx < 0) { serial_write("paint: save failed (create)\n"); return; }
        tmpfs_truncate(idx);
        /* header */
        char hdr[64];
        int hi = 0;
        const char *h = "P6\n320 240\n255\n";
        while (h[hi]) { hdr[hi] = h[hi]; hi++; }
        tmpfs_write(idx, 0, hdr, hi);
        /* pixel data */
        /* write row by row to avoid huge buffer */
        uint8_t rowbuf[CW * 3];
        uint64_t off = hi;
        for (int y = 0; y < CH; y++) {
            for (int x = 0; x < CW; x++) {
                uint32_t p = canvas[y * CW + x];
                rowbuf[x*3+0] = (p >> 16) & 0xFF;
                rowbuf[x*3+1] = (p >> 8) & 0xFF;
                rowbuf[x*3+2] = p & 0xFF;
            }
            tmpfs_write(idx, off, rowbuf, CW * 3);
            off += CW * 3;
        }
        disk_save();
        /* count non-white */
        int painted = 0;
        for (int i = 0; i < CW * CH; i++) if (canvas[i] != 0xFFFFFF) painted++;
        char msg[64];
        int mi = 0;
        const char *m = "paint: saved /tmp/paint.ppm (";
        while (m[mi]) { msg[mi] = m[mi]; mi++; }
        /* append number */
        char num[12]; int ni = 0;
        int v = painted;
        if (v == 0) num[ni++] = '0';
        else { char t[12]; int ti=0; while(v>0){t[ti++]='0'+v%10;v/=10;} while(ti>0) num[ni++]=t[--ti]; }
        num[ni]='\0';
        int j=0; while(num[j]){msg[mi+j]=num[j];j++;} mi+=j;
        const char *suf = " painted pixels)\n";
        j=0; while(suf[j]){msg[mi+j]=suf[j];j++;} msg[mi+j]='\0';
        serial_write(msg);
        return;
    }
}

static void stamp(int x, int y) {
    uint32_t col = eraser ? 0xFFFFFF : COLORS[color_idx];
    int r = brush;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int px = x + dx, py = y + dy;
            if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
            if (dx*dx + dy*dy > r*r + r) continue;
            if (canvas[py*CW+px] != col) { canvas[py*CW+px] = col; stroke_pixels++; }
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1) {
    int dx = (x1 > x0) ? x1 - x0 : x0 - x1;
    int dy = (y1 > y0) ? y1 - y0 : y0 - y1;
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    while (1) {
        stamp(x0, y0);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

void paint_frame(int mx, int my, int left) {
    if (!active) return;
    /* map screen coords to canvas coords */
    int cx = mx; /* canvas at top-left? we'll place canvas at (0, TOOLBAR) */
    int cy = my - TOOLBAR;
    /* clamp */
    if (cx < 0) cx = 0;
    if (cx >= CW) cx = CW - 1;
    if (cy < 0) cy = 0;
    if (cy >= CH) cy = CH - 1;

    if (left) {
        if (!was_left) {
            /* press: start stroke */
            stroke_pixels = 0;
            prev_x = cx; prev_y = cy;
            stamp(cx, cy);
        } else {
            if (prev_x >= 0) {
                draw_line(prev_x, prev_y, cx, cy);
            }
            prev_x = cx; prev_y = cy;
        }
    } else {
        if (was_left) {
            /* release: end stroke */
            serial_write("paint: stroke ");
            /* print stroke_pixels */
            char buf[32]; int bi = 0;
            int v = stroke_pixels;
            char t[12]; int ti = 0;
            if (v == 0) t[ti++] = '0';
            else { while (v > 0) { t[ti++] = '0' + v % 10; v /= 10; } }
            while (ti > 0) buf[bi++] = t[--ti];
            buf[bi] = '\0';
            /* append " pixels\n" */
            /* write to serial manually */
            serial_write(buf);
            serial_write(" pixels\n");
            prev_x = -1; prev_y = -1;
        }
    }
    was_left = left;
}

void paint_draw(int W, int H) {
    if (!active) return;
    /* toolbar */
    gfx_fill(0, 0, W, TOOLBAR, gfx_rgb(0xDD,0xDD,0xDD));
    /* color swatches */
    for (int i = 0; i < 8; i++) {
        int x = 8 + i * 32;
        gfx_fill(x, 4, 28, 28, COLORS[i]);
        if (i == color_idx && !eraser)
            gfx_frame(x-1, 3, 30, 30, gfx_rgb(0x00,0x00,0x00));
    }
    /* eraser indicator */
    if (eraser) {
        gfx_text_ui(8 + 8*32, 12, "GOMME", gfx_rgb(0x80,0x00,0x00));
    }
    /* brush size */
    char bbuf[16]; bbuf[0]='B'; bbuf[1]=':'; bbuf[2]='0'+brush; bbuf[3]='\0';
    gfx_text_ui(W - 80, 12, bbuf, gfx_rgb(0x00,0x00,0x00));
    /* canvas */
    int ox = (W - CW) / 2;
    int oy = TOOLBAR + (H - TOOLBAR - CH) / 2;
    if (ox < 0) ox = 0;
    if (oy < TOOLBAR) oy = TOOLBAR;
    gfx_blit_surface(canvas, ox, oy, CW, CH, CW);
    /* frame */
    gfx_frame(ox-1, oy-1, CW+2, CH+2, gfx_rgb(0x00,0x00,0x00));
}
