/* WindClone — Notes autocollantes.
 *
 * Small floating coloured notes. They live on top of ordinary windows, can be
 * cascaded and raised by clicking, are edited with the keyboard and are saved
 * to /sticky.ini as hex-encoded text so a reboot brings back the exact notes
 * and their wording. */
#include <stdint.h>
#include "sticky.h"
#include "gfx.h"
#include "state.h"
#include "serial.h"

#define ST_MAX       8
#define ST_W         240
#define ST_H         170
#define ST_TEXT_MAX  199
#define ST_BAR_H     24

struct sticky_note {
    int id;
    int x;
    int y;
    int color;
    int len;
    char text[ST_TEXT_MAX + 1];
};

static struct sticky_note notes[ST_MAX];
static int nnotes;
static int zorder[ST_MAX];
static int focus_idx = -1;
static int next_id = 1;
static int loaded;

static const char *const color_names[4] = { "yellow", "green", "pink", "blue" };
static uint32_t color_body(int c)
{
    switch (c & 3) {
    case 0: return gfx_rgb(0xFF, 0xF2, 0xA0);
    case 1: return gfx_rgb(0xC8, 0xF0, 0xC0);
    case 2: return gfx_rgb(0xFF, 0xCF, 0xDB);
    default: return gfx_rgb(0xCE, 0xE4, 0xFF);
    }
}
static uint32_t color_bar(int c)
{
    switch (c & 3) {
    case 0: return gfx_rgb(0xF2, 0xDE, 0x6A);
    case 1: return gfx_rgb(0x9F, 0xDC, 0x94);
    case 2: return gfx_rgb(0xF2, 0xA8, 0xBD);
    default: return gfx_rgb(0xA4, 0xCA, 0xF2);
    }
}
static uint32_t color_edge(int c)
{
    switch (c & 3) {
    case 0: return gfx_rgb(0xC9, 0xB5, 0x3E);
    case 1: return gfx_rgb(0x67, 0xAD, 0x5C);
    case 2: return gfx_rgb(0xC9, 0x76, 0x8E);
    default: return gfx_rgb(0x6F, 0x9B, 0xCD);
    }
}

static void strip_log(char *out, int cap, const char *in)
{
    int i = 0;
    while (in && in[i] && i < cap - 1) {
        char c = in[i];
        if (c == '\n' || c == '\r' || c == '"') c = ' ';
        out[i] = c;
        i++;
    }
    out[i] = '\0';
}

static int zpos(int idx)
{
    for (int i = 0; i < nnotes; i++)
        if (zorder[i] == idx) return i;
    return -1;
}

static void bring_front(int idx)
{
    int p = zpos(idx);
    if (p < 0 || p == nnotes - 1) return;
    for (int i = p; i < nnotes - 1; i++)
        zorder[i] = zorder[i + 1];
    zorder[nnotes - 1] = idx;
}

static void log_text(int idx)
{
    struct sticky_note *n = &notes[idx];
    char clean[ST_TEXT_MAX + 1];
    strip_log(clean, (int)sizeof clean, n->text);
    serial_write("wm: sticky text ");
    serial_write_dec((uint64_t)n->id);
    serial_write(" \"");
    serial_write(clean);
    serial_write("\"\n");
}

static void sticky_save(void)
{
    static const char hex[] = "0123456789abcdef";
    char buf[4096];
    int o = 0;
    for (int i = 0; i < nnotes && o < 3900; i++) {
        struct sticky_note *n = &notes[i];
        char num[12];
        int ni;
        /* id */
        ni = 0;
        int v = n->id;
        if (v == 0) num[ni++] = '0';
        else { char t[12]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
        for (int k = 0; k < ni && o < 4090; k++) buf[o++] = num[k];
        if (o < 4090) buf[o++] = '|';
        /* x */
        ni = 0; v = n->x;
        if (v == 0) num[ni++] = '0';
        else { char t[12]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
        for (int k = 0; k < ni && o < 4090; k++) buf[o++] = num[k];
        if (o < 4090) buf[o++] = '|';
        /* y */
        ni = 0; v = n->y;
        if (v == 0) num[ni++] = '0';
        else { char t[12]; int ti = 0; while (v > 0) { t[ti++] = (char)('0' + v % 10); v /= 10; } while (ti > 0) num[ni++] = t[--ti]; }
        for (int k = 0; k < ni && o < 4090; k++) buf[o++] = num[k];
        if (o < 4090) buf[o++] = '|';
        /* color */
        if (o < 4090) buf[o++] = (char)('0' + (n->color & 3));
        if (o < 4090) buf[o++] = '|';
        for (int k = 0; k < n->len && o < 4088; k++) {
            unsigned char c = (unsigned char)n->text[k];
            buf[o++] = hex[c >> 4];
            buf[o++] = hex[c & 15];
        }
        if (o < 4090) buf[o++] = '\n';
    }
    buf[o] = '\0';
    state_save("/sticky.ini", buf, o);
    serial_write("wm: sticky saved ");
    serial_write_dec((uint64_t)nnotes);
    serial_write("\n");
}

static int hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void sticky_load(void)
{
    if (loaded) return;
    loaded = 1;
    nnotes = 0;
    focus_idx = -1;
    next_id = 1;
    char buf[4096];
    int len = state_load("/sticky.ini", buf, (int)sizeof buf);
    if (len > 0) {
        int p = 0;
        while (buf[p] && nnotes < ST_MAX) {
            while (buf[p] == '\r' || buf[p] == '\n') p++;
            if (!buf[p]) break;
            int end = p;
            while (buf[end] && buf[end] != '\n') end++;
            char line[1024];
            int ll = 0;
            for (int i = p; i < end && ll < (int)sizeof line - 1; i++) line[ll++] = buf[i];
            line[ll] = '\0';
            p = buf[end] ? end + 1 : end;
            /* id|x|y|color|hex */
            int f[5];
            int fi = 0;
            f[0] = 0;
            for (int i = 0; i <= ll; i++) {
                if (line[i] == '|' || line[i] == '\0') {
                    line[i] = '\0';
                    if (fi < 4) { fi++; f[fi] = i + 1; }
                    else break;
                }
            }
            if (fi < 4) continue;
            struct sticky_note *n = &notes[nnotes];
            int id = 0, x = 0, y = 0, col = 0;
            for (const char *q = line + f[0]; *q; q++) if (*q >= '0' && *q <= '9') id = id * 10 + (*q - '0');
            for (const char *q = line + f[1]; *q; q++) if (*q >= '0' && *q <= '9') x = x * 10 + (*q - '0');
            for (const char *q = line + f[2]; *q; q++) if (*q >= '0' && *q <= '9') y = y * 10 + (*q - '0');
            for (const char *q = line + f[3]; *q; q++) if (*q >= '0' && *q <= '9') col = (*q - '0') & 3;
            n->id = id > 0 ? id : next_id;
            if (n->id >= next_id) next_id = n->id + 1;
            n->x = x; n->y = y; n->color = col;
            n->len = 0;
            const char *h = line + f[4];
            while (h[0] && h[1] && n->len < ST_TEXT_MAX) {
                int a = hexv(h[0]), b = hexv(h[1]);
                if (a < 0 || b < 0) break;
                n->text[n->len++] = (char)((a << 4) | b);
                h += 2;
            }
            n->text[n->len] = '\0';
            zorder[nnotes] = nnotes;
            nnotes++;
        }
    }
    serial_write("wm: sticky loaded ");
    serial_write_dec((uint64_t)nnotes);
    serial_write("\n");
    for (int i = 0; i < nnotes; i++) {
        struct sticky_note *n = &notes[i];
        char clean[ST_TEXT_MAX + 1];
        strip_log(clean, (int)sizeof clean, n->text);
        serial_write("wm: sticky load ");
        serial_write_dec((uint64_t)n->id);
        serial_write(" color ");
        serial_write(color_names[n->color & 3]);
        serial_write(" text \"");
        serial_write(clean);
        serial_write("\"\n");
    }
}

void sticky_open(void)
{
    if (nnotes >= ST_MAX) {
        /* Replace the oldest note rather than refuse the command. */
        focus_idx = zorder[0];
        serial_write("wm: sticky full ");
        serial_write_dec((uint64_t)nnotes);
        serial_write("\n");
        return;
    }
    int idx = nnotes++;
    struct sticky_note *n = &notes[idx];
    n->id = next_id++;
    n->color = idx & 3;
    n->len = 0;
    n->text[0] = '\0';
    n->x = 80 + (idx % 5) * 30;
    n->y = 100 + (idx % 5) * 26;
    zorder[idx] = idx;
    focus_idx = idx;
    serial_write("wm: sticky new ");
    serial_write_dec((uint64_t)n->id);
    serial_write(" color ");
    serial_write(color_names[n->color & 3]);
    serial_write(" x ");
    serial_write_dec((uint64_t)n->x);
    serial_write(" y ");
    serial_write_dec((uint64_t)n->y);
    serial_write("\n");
    sticky_save();
}

int sticky_typing(void)
{
    return focus_idx >= 0 && focus_idx < nnotes;
}

void sticky_blur(void)
{
    focus_idx = -1;
}

static void sticky_close_idx(int idx)
{
    if (idx < 0 || idx >= nnotes) return;
    int id = notes[idx].id;
    int zp = zpos(idx);
    if (zp >= 0) {
        for (int i = zp; i < nnotes - 1; i++) zorder[i] = zorder[i + 1];
    }
    for (int i = idx; i < nnotes - 1; i++) notes[i] = notes[i + 1];
    nnotes--;
    for (int i = 0; i < nnotes; i++) {
        if (zorder[i] > idx) zorder[i]--;
        else if (zorder[i] == idx) zorder[i] = idx;
    }
    if (focus_idx == idx) focus_idx = -1;
    else if (focus_idx > idx) focus_idx--;
    serial_write("wm: sticky closed ");
    serial_write_dec((uint64_t)id);
    serial_write("\n");
    sticky_save();
}

int sticky_click(int mx, int my, int W, int H)
{
    (void)W; (void)H;
    for (int zi = nnotes - 1; zi >= 0; zi--) {
        int idx = zorder[zi];
        struct sticky_note *n = &notes[idx];
        if (mx < n->x || mx >= n->x + ST_W || my < n->y || my >= n->y + ST_H)
            continue;
        int bx = n->x + ST_W;
        /* close */
        if (mx >= bx - 30 && mx < bx - 6 && my >= n->y + 3 && my < n->y + 21) {
            sticky_close_idx(idx);
            return 1;
        }
        /* colour */
        if (mx >= bx - 58 && mx < bx - 34 && my >= n->y + 3 && my < n->y + 21) {
            n->color = (n->color + 1) & 3;
            bring_front(idx);
            focus_idx = idx;
            serial_write("wm: sticky color ");
            serial_write_dec((uint64_t)n->id);
            serial_write(" ");
            serial_write(color_names[n->color]);
            serial_write("\n");
            sticky_save();
            return 1;
        }
        /* new note */
        if (mx >= bx - 84 && mx < bx - 60 && my >= n->y + 3 && my < n->y + 21) {
            bring_front(idx);
            sticky_open();
            return 1;
        }
        bring_front(idx);
        focus_idx = idx;
        serial_write("wm: sticky raised ");
        serial_write_dec((uint64_t)n->id);
        serial_write("\n");
        return 1;
    }
    return 0;
}

int sticky_key(int ch)
{
    if (!sticky_typing()) return 0;
    struct sticky_note *n = &notes[focus_idx];
    if (ch == 27) {
        serial_write("wm: sticky blur ");
        serial_write_dec((uint64_t)n->id);
        serial_write("\n");
        focus_idx = -1;
        return 1;
    }
    if (ch == '\n' || ch == '\r') {
        if (n->len < ST_TEXT_MAX) {
            n->text[n->len++] = '\n';
            n->text[n->len] = '\0';
            log_text(focus_idx);
            sticky_save();
        }
        return 1;
    }
    if (ch == '\b' || ch == 127) {
        if (n->len > 0) {
            n->len--;
            n->text[n->len] = '\0';
            log_text(focus_idx);
            sticky_save();
        }
        return 1;
    }
    if (ch >= 32 && ch < 127 && n->len < ST_TEXT_MAX) {
        n->text[n->len++] = (char)ch;
        n->text[n->len] = '\0';
        log_text(focus_idx);
        sticky_save();
        return 1;
    }
    return 1;
}

void sticky_draw(int mx, int my, int W, int H)
{
    (void)mx; (void)my; (void)W; (void)H;
    for (int zi = 0; zi < nnotes; zi++) {
        int idx = zorder[zi];
        struct sticky_note *n = &notes[idx];
        int x = n->x, y = n->y;
        uint32_t body = color_body(n->color);
        uint32_t bar = color_bar(n->color);
        uint32_t edge = color_edge(n->color);
        int focused = (idx == focus_idx);
        gfx_blend_rect(x + 5, y + 7, ST_W, ST_H, gfx_rgb(0, 0, 0), 55);
        gfx_fill(x, y, ST_W, ST_H, body);
        gfx_fill(x, y, ST_W, ST_BAR_H, bar);
        gfx_frame(x, y, ST_W, ST_H, edge);
        if (focused) gfx_frame(x + 1, y + 1, ST_W - 2, ST_H - 2, edge);
        gfx_text_ui_bold(x + 8, y + 6, "Note autocollante", gfx_rgb(0x20, 0x20, 0x20));
        /* new note "+" */
        gfx_round_rect(x + ST_W - 84, y + 3, 24, 18, 3, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_frame(x + ST_W - 84, y + 3, 24, 18, edge);
        gfx_text_ui(x + ST_W - 79, y + 6, "+", gfx_rgb(0x20, 0x20, 0x20));
        /* colour swatch */
        gfx_round_rect(x + ST_W - 58, y + 3, 24, 18, 3, body);
        gfx_frame(x + ST_W - 58, y + 3, 24, 18, edge);
        gfx_text_ui(x + ST_W - 53, y + 6, "C", gfx_rgb(0x20, 0x20, 0x20));
        /* close */
        gfx_round_rect(x + ST_W - 30, y + 6, 24, 18, 3, gfx_rgb(0xC4, 0x2B, 0x1C));
        gfx_text_ui(x + ST_W - 25, y + 6, "x", gfx_rgb(0xFF, 0xFF, 0xFF));

        int ty = y + ST_BAR_H + 8;
        int line = 0;
        int cx = x + 8;
        int last_w = 0;
        for (int i = 0; i <= n->len; i++) {
            char c = n->text[i];
            if (c == '\n' || c == '\0') {
                char seg[ST_TEXT_MAX + 2];
                int si = 0, start = i;
                while (start > 0 && n->text[start - 1] != '\n') start--;
                while (start < i && si < (int)sizeof seg - 1) { seg[si++] = n->text[start++]; }
                seg[si] = '\0';
                if (ty + 14 < y + ST_H - 4) {
                    gfx_text_ui_ellipsis(x + 8, ty, seg, ST_W - 16, gfx_rgb(0x20, 0x20, 0x20));
                    last_w = gfx_text_ui_width(seg);
                    if (last_w > ST_W - 16) last_w = ST_W - 16;
                }
                ty += 16;
                line++;
                if (line > 12) break;
            }
        }
        if (focused && ty > y + ST_BAR_H + 8) {
            int yy = ty - 16;
            gfx_fill(cx + last_w + 1, yy + 1, 2, 11, gfx_rgb(0x20, 0x20, 0x20));
        }
    }
}
