/* WindClone — WinCraft interface (C++17, freestanding).
 *
 * Draws and hit-tests every screen that is not the 3D world: the Minecraft-like
 * title screen (Solo / Options / Quitter, yellow splash), options (render
 * distance, sound, mouse sensitivity, FOV), pause, death, the inventory with
 * the 2x2 recipes, the crafting table's 3x3 recipes, the chest screen and the
 * survival HUD (hearts, hunger, air bubbles, experience bar, hotbar with item
 * icons, crosshair).
 *
 * The world, textures and item icon drawing stay in wincraft.c (C); this file
 * only calls back into them through the C prototypes declared below.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "wincraft_logic.hpp"
#include "wincraft_items.h"
#include "wcfont.h"
#include "version.h"
#include "wchud_data.h"

extern "C" {
uint32_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);
void gfx_fill(int x, int y, int w, int h, uint32_t rgb);
void gfx_frame(int x, int y, int w, int h, uint32_t rgb);
void gfx_round_rect(int x, int y, int w, int h, int r, uint32_t rgb);
void gfx_blend_rect(int x, int y, int w, int h, uint32_t rgb, int alpha);
void gfx_text(int x, int y, const char *s, uint32_t rgb, int scale);
int  gfx_text_width(const char *s, int scale);
void wincraft_draw_item_icon(int item, int x, int y, int sz);
void wincraft_draw_title_bg(int x, int y, int w, int h);
void wincraft_draw_logo(int cx, int top, int lw);
int  wincraft_logo_h(int lw);
void wincraft_log(const char *msg);
}

using namespace wc;

/* ---- pixel font (tools/assets/mkwcfont.py, glyphs from resources/fonts/Minecraft.otf) --
 * Text is drawn on the 8 px grid of the font, scaled by whole numbers only:
 * one glyph pixel is an N x N square, never a filtered pixel. */
static const struct wc_glyph *wct_glyph(unsigned cp)
{
    int lo = 0, hi = wcfont_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (wcfont_glyphs[mid].cp == cp) return &wcfont_glyphs[mid];
        if (wcfont_glyphs[mid].cp < cp) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

/* UI strings are UTF-8: return the code point at *pp and step past it. */
static unsigned wct_next(const char **pp)
{
    const unsigned char *p = (const unsigned char *)*pp;
    unsigned cp = *p++;
    if (cp >= 0xC0 && (p[0] & 0xC0) == 0x80) {
        cp = ((cp & 0x1F) << 6) | (p[0] & 0x3F);
        p++;
        if (cp >= 0x800 && (p[0] & 0xC0) == 0x80) { cp = (cp << 6) | (p[0] & 0x3F); p++; }
    }
    *pp = (const char *)p;
    return cp;
}

static int wct_w(const char *s, int sc)
{
    int pen = 0;
    for (; *s;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&s));
        if (g) pen += g->adv;
    }
    return pen ? pen * sc - sc : 0;
}

static uint32_t wct_shadow(uint32_t rgb)
{
    return gfx_rgb((uint8_t)(((rgb >> 16) & 255) >> 2), (uint8_t)(((rgb >> 8) & 255) >> 2),
                   (uint8_t)((rgb & 255) >> 2));
}

static void wct_px(int x, int y, const char *s, uint32_t rgb, int sc)
{
    int pen = x;
    for (; *s;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&s));
        if (!g) continue;
        for (int r = 0; r < WC_FONT_ROWS; r++) {
            unsigned bits = g->rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 8) {
                while (c < 8 && !(bits & (0x80u >> c))) c++;
                int c0 = c;
                while (c < 8 && (bits & (0x80u >> c))) c++;
                if (c > c0)
                    gfx_fill(pen + (g->xoff + c0) * sc, y + (r - WC_FONT_TOP) * sc, (c - c0) * sc, sc, rgb);
            }
        }
        pen += g->adv * sc;
    }
}

/* Stack counts: same 2x pixel font, plus 1 gui px (2 px) after a digit '1'
 * that is followed by another digit. The '1' has a narrow body; without the
 * extra gap its serif foot comes up against the next digit. The width helper
 * counts the gap so the count stays right-aligned on the vanilla anchor. */
static int wct_cnt_w(const char *s)
{
    int pen = 0;
    for (const char *p = s; *p;) {
        const char *q = p;
        const struct wc_glyph *g = wct_glyph(wct_next(&p));
        if (!g) continue;
        pen += g->adv * 2;
        if (*q == '1' && q[1] >= '0' && q[1] <= '9') pen += 2;
    }
    return pen ? pen - 2 : 0;
}

static void wct_cnt_px(int x, int y, const char *s, uint32_t rgb)
{
    int pen = x;
    for (const char *p = s; *p;) {
        const char *q = p;
        const struct wc_glyph *g = wct_glyph(wct_next(&p));
        if (!g) continue;
        for (int r = 0; r < WC_FONT_ROWS; r++) {
            unsigned bits = g->rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 8) {
                while (c < 8 && !(bits & (0x80u >> c))) c++;
                int c0 = c;
                while (c < 8 && (bits & (0x80u >> c))) c++;
                if (c > c0)
                    gfx_fill(pen + (g->xoff + c0) * 2, y + (r - WC_FONT_TOP) * 2, (c - c0) * 2, 2, rgb);
            }
        }
        pen += g->adv * 2;
        if (*q == '1' && q[1] >= '0' && q[1] <= '9') pen += 2;
    }
}

static void wct_cnt(int x, int y, const char *s, uint32_t rgb)
{
    wct_cnt_px(x + 2, y + 2, s, wct_shadow(rgb));
    wct_cnt_px(x, y, s, rgb);
}

/* UI text: GUI scale 2 (18 px line), white style drop shadow */
static void wct(int x, int y, const char *s, uint32_t rgb)
{
    wct_px(x + 2, y + 2, s, wct_shadow(rgb), 2);
    wct_px(x, y, s, rgb, 2);
}

static int wct_tw(const char *s) { return wct_w(s, 2); }

/* headings: GUI scale 3 */
static void wct_big(int x, int y, const char *s, uint32_t rgb)
{
    wct_px(x + 3, y + 3, s, wct_shadow(rgb), 3);
    wct_px(x, y, s, rgb, 3);
}

static int wct_bigw(const char *s) { return wct_w(s, 3); }

/* single line cut to maxw pixels with "..." */
static void wct_ell(int x, int y, const char *s, int maxw, uint32_t rgb)
{
    char b[96]; int n = 0;
    int pen = 0;
    for (; *s && n < 87;) {
        const char *q = s;
        const struct wc_glyph *g = wct_glyph(wct_next(&s));
        int adv = g ? g->adv * 2 : 0;
        if (pen + adv > maxw - 12) break;
        while (q < s) b[n++] = *q++;
        pen += adv;
    }
    if (s && *s) { b[n++] = '.'; b[n++] = '.'; b[n++] = '.'; }
    b[n] = 0;
    wct(x, y, b, rgb);
}

static Inventory g_inv;
static Crafting  g_craft;
static ChestStore g_chest;
static Furnace   g_furnace;
static Options   g_opt;
static int g_screen = WC_SC_TITLE;
static int g_return_screen = WC_SC_TITLE;
static int g_inited = 0;
static int g_mx = 0, g_my = 0;
static int g_act_arg = 0;
static char g_biome[16] = "Plaines";


static const char *item_name(int id)
{
    switch (id) {
    case WC_B_GRASS: return "Herbe"; case WC_B_DIRT: return "Terre";
    case WC_B_STONE: return "Pierre"; case WC_B_COBBLESTONE: return "Cobblestone";
    case WC_B_SAND: return "Sable"; case WC_B_SANDSTONE: return "Grès";
    case WC_B_GRAVEL: return "Gravier"; case WC_B_OAK_LOG: return "Bûche de chêne";
    case WC_B_OAK_LEAVES: return "Feuilles"; case WC_B_PLANKS: return "Planches";
    case WC_B_WATER: return "Eau"; case WC_B_LAVA: return "Lave"; case WC_B_BEDROCK: return "Bedrock";
    case WC_B_COAL_ORE: return "Minerai de charbon"; case WC_B_IRON_ORE: return "Minerai de fer";
    case WC_B_GOLD_ORE: return "Minerai d'or"; case WC_B_DIAMOND_ORE: return "Minerai de diamant";
    case WC_B_REDSTONE_ORE: return "Minerai de redstone"; case WC_B_CRAFTING_TABLE: return "Table de craft";
    case WC_B_FURNACE: return "Four"; case WC_B_CHEST: return "Coffre";
    case WC_B_TORCH: case WC_B_TORCH_PX: case WC_B_TORCH_NX: case WC_B_TORCH_PZ:
    case WC_B_TORCH_NZ: case WC_B_TORCH_CEIL: return "Torche"; case WC_B_GLASS: return "Verre";
    case WC_B_BRICK: return "Briques"; case WC_B_MOSSY_COBBLE: return "Cobblestone mousseux";
    case WC_B_SNOW: return "Neige"; case WC_B_ICE: return "Glace";
    case WC_B_CACTUS: return "Cactus"; case WC_B_TALL_GRASS: return "Grandes herbes";
    case WC_B_FLOWER: return "Fleur"; case WC_B_WHITE_WOOL: return "Laine blanche";
    case WC_B_BOOKSHELF: return "Bibliothèque"; case WC_B_TNT: return "TNT";
    case WC_B_PUMPKIN: return "Citrouille";
    case WC_B_BIRCH_LOG: return "Bûche de bouleau"; case WC_B_BIRCH_LEAVES: return "Feuilles de bouleau";
    case WC_B_SPRUCE_LOG: return "Bûche de sapin"; case WC_B_SPRUCE_LEAVES: return "Feuilles de sapin";
    case WC_B_ACACIA_LOG: return "Bûche d'acacia"; case WC_B_ACACIA_LEAVES: return "Feuilles d'acacia";
    case WC_B_DOOR: case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN: return "Porte";
    case WC_I_STICK: return "Bâtons"; case WC_I_WOOD_PICKAXE: return "Pioche en bois";
    case WC_I_WOOD_SWORD: return "Épée en bois"; case WC_I_BREAD: return "Pain";
    case WC_I_COAL: return "Charbon";
    case WC_I_IRON_INGOT: return "Lingot de fer"; case WC_I_GOLD_INGOT: return "Lingot d'or";
    default: return "Objet";
    }
}

static void scat(char *dst, int cap, int *n, const char *s)
{
    while (s && *s && *n < cap - 1) dst[(*n)++] = *s++;
    if (dst) dst[*n] = 0;
}

static void slog_item(const char *prefix, int id)
{
    char b[96]; int n = 0;
    scat(b, sizeof b, &n, prefix);
    scat(b, sizeof b, &n, item_name(id));
    wincraft_log(b);
}

static int hit(int mx, int my, int x, int y, int w, int h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

/* ---- Minecraft look helpers (GUI scale 2: 1 gui px = 2 screen px) ------ */

static void frame2(int x, int y, int w, int h, uint32_t c)
{
    gfx_fill(x, y, w, 2, c);
    gfx_fill(x, y + h - 2, w, 2, c);
    gfx_fill(x, y, 2, h, c);
    gfx_fill(x + w - 2, y, 2, h, c);
}

/* light grey panel: black outline, white top/left highlight, dark grey
 * bottom/right shadow (the vanilla container panel) */
static void mc_bevel(int x, int y, int w, int h)
{
    gfx_fill(x, y, w, h, gfx_rgb(0xC6, 0xC6, 0xC6));
    gfx_fill(x, y, w, 2, gfx_rgb(0x00, 0x00, 0x00));
    gfx_fill(x, y + h - 2, w, 2, gfx_rgb(0x00, 0x00, 0x00));
    gfx_fill(x, y, 2, h, gfx_rgb(0x00, 0x00, 0x00));
    gfx_fill(x + w - 2, y, 2, h, gfx_rgb(0x00, 0x00, 0x00));
    gfx_fill(x + 2, y + 2, w - 4, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + 2, y + 2, 2, h - 4, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + 2, y + h - 4, w - 4, 2, gfx_rgb(0x55, 0x55, 0x55));
    gfx_fill(x + w - 4, y + 2, 2, h - 4, gfx_rgb(0x55, 0x55, 0x55));
}

/* inset slot: grey floor, dark top/left wall, white bottom/right lip */
static void mc_slot(int x, int y, int sz)
{
    gfx_fill(x, y, sz, sz, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(x, y, sz, 2, gfx_rgb(0x37, 0x37, 0x37));
    gfx_fill(x, y, 2, sz, gfx_rgb(0x37, 0x37, 0x37));
    gfx_fill(x, y + sz - 2, sz, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + sz - 2, y, 2, sz - 2, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* stone-grey button face: hash noise per 2x2 texel block, black outline,
 * light bevel top/left, dark bevel bottom/right; hovered buttons take the
 * pale blue tint of the game. Original texture, same construction. */
static uint32_t btn_hash(int bx, int by)
{
    uint32_t h = (uint32_t)bx * 374761393u + (uint32_t)by * 668265263u + 0x9E3779B9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void mc_button_face(int x, int y, int w, int h, int hot)
{
    gfx_fill(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00));
    int cols = w / 2 - 2, rows = h / 2 - 2;
    for (int by = 0; by < rows; by++)
        for (int bx = 0; bx < cols; bx++) {
            int n = (int)(btn_hash(bx, by) % 9) - 4;
            int r = (hot ? 0x84 : 0x6E) + n, g = (hot ? 0x90 : 0x6E) + n, b = (hot ? 0xBC : 0x6E) + n;
            gfx_fill(x + 2 + bx * 2, y + 2 + by * 2, 2, 2, gfx_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    uint32_t li = hot ? gfx_rgb(0xC4, 0xCC, 0xEC) : gfx_rgb(0xA8, 0xA8, 0xA8);
    uint32_t da = hot ? gfx_rgb(0x56, 0x5E, 0x7C) : gfx_rgb(0x48, 0x48, 0x48);
    gfx_fill(x + 2, y + 2, w - 4, 2, li);
    gfx_fill(x + 2, y + 2, 2, h - 4, li);
    gfx_fill(x + 2, y + h - 4, w - 4, 2, da);
    gfx_fill(x + w - 4, y + 2, 2, h - 4, da);
}

static void button(int x, int y, int w, int h, const char *label, int hot)
{
    mc_button_face(x, y, w, h, hot);
    int tw = wct_tw(label);
    wct(x + (w - tw) / 2, y + (h - 18) / 2, label, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* ---- slot content ------------------------------------------------------ */
static void item_cell(int x, int y, int sz, int id, int count, int hot)
{
    mc_slot(x, y, sz);
    if (hot) gfx_fill(x + 2, y + 2, sz - 4, sz - 4, gfx_rgb(0xB8, 0xC4, 0xE0));
    if (id > 0) wincraft_draw_item_icon(id, x + 2, y + 2, sz - 4);
    if (count > 1) {
        char num[8]; int n = 0; int v = count; char t[8]; int tn = 0;
        while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
        while (tn > 0) num[n++] = t[--tn];
        num[n] = 0;
        /* vanilla anchor: right edge 17 gui px from the item corner, top 9
         * gui px below it (the 16x16 item sits at +2, +2 in the 18 gui slot) */
        int tw = wct_cnt_w(num);
        wct_cnt(x + 36 - tw, y + 20, num, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
}

/* ---- title ------------------------------------------------------------- */
/* yellow splash text tilted 20 degrees counter-clockwise (it rises to the
 * right, like the game): 1-bit glyph rows rotated by inverse mapping, each
 * font pixel drawn as a 2x2 square, dark drop shadow first */
static void wct_rot(const char *s, int cx, int cy, uint32_t rgb)
{
    enum { RBW = 80, RBH = WC_FONT_ROWS };
    uint8_t bits[RBH * RBW];
    int tw = wct_w(s, 1);
    if (tw > RBW - 1) tw = RBW - 1;
    for (int i = 0; i < RBH * RBW; i++) bits[i] = 0;
    int pen = 0;
    for (const char *p = s; *p;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&p));
        if (!g) continue;
        for (int r = 0; r < RBH; r++) {
            unsigned b = g->rows[r];
            for (int c = 0; c < 8; c++) {
                int px = pen + g->xoff + c;
                if ((b & (0x80u >> c)) && px >= 0 && px < RBW) bits[r * RBW + px] = 1;
            }
        }
        pen += g->adv;
    }
    const int CO = 61637, SI = 22413;          /* cos 20, sin 20 in Q16 */
    int ex = tw / 2 + 8, ey = 46;
    for (int pass = 0; pass < 2; pass++) {
        int ox = pass ? 0 : 2, oy = pass ? 0 : 2;
        uint32_t col = pass ? rgb : wct_shadow(rgb);
        for (int dy = -ey; dy <= ey; dy++)
            for (int dx = -ex; dx <= ex; dx++) {
                int sx = ((dx * CO - dy * SI) >> 16) + tw / 2;
                int sy = ((dx * SI + dy * CO) >> 16) + 4 + WC_FONT_TOP;
                if (sx < 0 || sx >= RBW || sy < 0 || sy >= RBH) continue;
                if (!bits[sy * RBW + sx]) continue;
                gfx_fill(cx + dx * 2 + ox, cy + dy * 2 + oy, 2, 2, col);
            }
    }
}

/* Minecraft title screen: panorama, logo centred at the top, tilted yellow
 * splash on the logo's lower right corner, three 400x40 grey textured
 * buttons 8 px apart (200x20 gui px), version bottom-left. */
static void draw_title(int x, int y, int w, int h)
{
    wincraft_draw_title_bg(x, y, w, h);
    int lsc = 10;
    if (47 * lsc > w - 80) lsc = (w - 80) / 47;
    if (lsc < 4) lsc = 4;
    int lw = 47 * lsc;
    int ltop = y + 44;
    wincraft_draw_logo(x + w / 2, ltop, lw);
    wct_rot("100% voxels maisons !", x + w / 2 + lw / 4, ltop + wincraft_logo_h(lw) - 20, gfx_rgb(0xFF, 0xFF, 0x00));

    int bw = 400, bh = 40, gap = 8;
    int bx = x + (w - bw) / 2;
    int by = y + h / 4 + 96;
    const char *labels[3] = { "Solo", "Options", "Quitter" };
    for (int i = 0; i < 3; i++) {
        int yy = by + i * (bh + gap);
        button(bx, yy, bw, bh, labels[i], hit(g_mx, g_my, bx, yy, bw, bh));
    }
    const char *foot = "ZQSD : bouger  Espace : sauter  Maj : courir  Clic G : casser  Clic D : placer";
    wct(x + (w - wct_tw(foot)) / 2, y + h - 56, foot, gfx_rgb(0xE0, 0xE0, 0xE0));
    wct(x + 10, y + h - 26, "WinCraft " WC_VERSION, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* ---- options ----------------------------------------------------------- */
/* rows at y+100 + i*54: label left, [-] 40x40, value, [+] 40x40 (sound is a
 * single 140x40 toggle); Retour 400x40 at y+h-147 */
static void draw_options(int x, int y, int w, int h)
{
    wincraft_draw_title_bg(x, y, w, h);
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 110);
    const char *title = "Options";
    wct_big(x + (w - wct_bigw(title)) / 2, y + 20, title, gfx_rgb(0xFF, 0xFF, 0xFF));
    const char *names[4] = { "Distance d'affichage", "Sensibilité souris", "Sons", "Champ de vision" };
    char vals[4][16];
    int n = 0; vals[0][n++] = (char)('0' + (g_opt.render_distance / 8) / 10);
    vals[0][n++] = (char)('0' + (g_opt.render_distance / 8) % 10); vals[0][n++] = ' '; vals[0][n++] = 'c'; vals[0][n++] = 0;
    n = 0; vals[1][n++] = (char)('0' + g_opt.sensitivity); vals[1][n++] = 0;
    n = 0; scat(vals[2], 16, &n, g_opt.sound ? "Oui" : "Non");
    n = 0; vals[3][n++] = (char)('0' + g_opt.fov / 10); vals[3][n++] = (char)('0' + g_opt.fov % 10); vals[3][n++] = 0;
    int yy0 = y + 100, rh = 54;
    for (int i = 0; i < 4; i++) {
        int yy = yy0 + i * rh;
        wct(x + 64, yy + 11, names[i], gfx_rgb(0xFF, 0xFF, 0xFF));
        if (i == 2) {
            button(x + 560, yy, 140, 40, vals[i], hit(g_mx, g_my, x + 560, yy, 140, 40));
        } else {
            button(x + 560, yy, 40, 40, "-", hit(g_mx, g_my, x + 560, yy, 40, 40));
            wct(x + 652 - wct_tw(vals[i]) / 2, yy + 11, vals[i], gfx_rgb(0xFF, 0xFF, 0xFF));
            button(x + 704, yy, 40, 40, "+", hit(g_mx, g_my, x + 704, yy, 40, 40));
        }
    }
    int bw = 400, bh = 40;
    int bx = x + (w - bw) / 2, by = y + h - 172;
    button(bx, by, bw, bh, "Retour", hit(g_mx, g_my, bx, by, bw, bh));
}

/* ---- pause / dead ------------------------------------------------------ */
static void draw_pause(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 150);
    const char *title = "Partie en pause";
    wct_big(x + (w - wct_bigw(title)) / 2, y + h / 2 - 150, title, gfx_rgb(0xFF, 0xFF, 0xFF));
    int bw = 400, bh = 40, gap = 8;
    int bx = x + (w - bw) / 2;
    int by = y + h / 2 - 90;
    const char *labels[4] = { "Reprendre", "Sauvegarder", "Options", "Retour au titre" };
    for (int i = 0; i < 4; i++) {
        int yy = by + i * (bh + gap);
        button(bx, yy, bw, bh, labels[i], hit(g_mx, g_my, bx, yy, bw, bh));
    }
}

static void draw_dead(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x60, 0x00, 0x00), 150);
    const char *title = "VOUS ÊTES MORT";
    wct_big(x + (w - wct_bigw(title)) / 2, y + h / 2 - 110, title, gfx_rgb(0xFF, 0x55, 0x55));
    int bw = 400, bh = 40, gap = 8;
    int bx = x + (w - bw) / 2, by = y + h / 2 - 30;
    button(bx, by, bw, bh, "Réapparaître", hit(g_mx, g_my, bx, by, bw, bh));
    button(bx, by + bh + gap, bw, bh, "Retour au titre", hit(g_mx, g_my, bx, by + bh + gap, bw, bh));
}

/* ---- recipe rows (36 px pitch, 32 px icon at exact 2x) ----------------- */
static void recipe_list(int x, int y, int w, int maxrows, int table)
{
    int row = 0;
    for (int i = 0; i < g_craft.n && row < maxrows; i++) {
        if (!table && g_craft.r[i].table_only) continue;
        int yy = y + row * 36;
        int ok = g_craft.can(g_inv, i);
        int hot = hit(g_mx, g_my, x, yy, w, 36);
        gfx_fill(x, yy, w, 36, hot ? gfx_rgb(0xB8, 0xC4, 0xE0) : gfx_rgb(0x8B, 0x8B, 0x8B));
        gfx_fill(x, yy, w, 2, gfx_rgb(0x37, 0x37, 0x37));
        gfx_fill(x, yy, 2, 36, gfx_rgb(0x37, 0x37, 0x37));
        gfx_fill(x, yy + 34, w, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_fill(x + w - 2, yy, 2, 36, gfx_rgb(0xFF, 0xFF, 0xFF));
        wincraft_draw_item_icon(g_craft.r[i].out_id, x + 6, yy + 2, 32);
        wct_ell(x + 44, yy + 9, g_craft.r[i].name, w - 116,
                ok ? gfx_rgb(0x1E, 0x5A, 0x1E) : gfx_rgb(0x4A, 0x4A, 0x4A));
        char cnt[16]; int n = 0; scat(cnt, 16, &n, "x");
        int v = g_craft.r[i].out_count;
        if (v >= 10) cnt[n++] = (char)('0' + v / 10);
        cnt[n++] = (char)('0' + v % 10); cnt[n] = 0;
        wct(x + w - 12 - wct_tw(cnt), yy + 9, cnt, gfx_rgb(0x30, 0x30, 0x30));
        row++;
    }
}

/* ---- inventory (176x166 gui px = 352x332 px) + recipe panel 294 px ---- */
static void inv_geom(int x, int y, int w, int h, int *rx, int *ix, int *iy)
{
    int rx0 = x + (w - (294 + 12 + 352)) / 2;
    if (rx0 < x + 6) rx0 = x + 6;
    *rx = rx0;
    *ix = rx0 + 294 + 12;
    *iy = y + (h - 332) / 2;
    if (*iy < y + 6) *iy = y + 6;
}

static void draw_inventory(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 150);
    int rx, ix, iy;
    inv_geom(x, y, w, h, &rx, &ix, &iy);
    mc_bevel(rx, iy, 294, 332);
    wct(rx + 16, iy + 12, "Fabrication", gfx_rgb(0x40, 0x40, 0x40));
    recipe_list(rx + 12, iy + 44, 270, 7, 0);
    mc_bevel(ix, iy, 352, 332);
    wct(ix + 16, iy + 12, "Inventaire", gfx_rgb(0x40, 0x40, 0x40));
    /* storage: 3 rows of 9 slots, then the hotbar row, like the game */
    for (int i = 0; i < 27; i++) {
        int cx = ix + 16 + (i % 9) * 36, cy = iy + 170 + (i / 9) * 36;
        int id = g_inv.owned_nth(i);
        int hov = hit(g_mx, g_my, cx, cy, 36, 36);
        if (id > 0) item_cell(cx, cy, 36, id, g_inv.count(id), hov);
        else { mc_slot(cx, cy, 36); if (hov) frame2(cx, cy, 36, 36, gfx_rgb(0xFF, 0xFF, 0xFF)); }
    }
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int cx = ix + 16 + i * 36, cy = iy + 286;
        int id = g_inv.hotbar[i];
        int hov = hit(g_mx, g_my, cx, cy, 36, 36);
        if (id > 0) item_cell(cx, cy, 36, id, g_inv.count(id), hov);
        else { mc_slot(cx, cy, 36); if (hov) frame2(cx, cy, 36, 36, gfx_rgb(0xFF, 0xFF, 0xFF)); }
        if (i == g_inv.sel) frame2(cx - 2, cy - 2, 40, 40, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
    const char *foot = "Clic : choisir l'objet ou fabriquer   E / Echap : fermer";
    wct(x + (w - wct_tw(foot)) / 2, iy + 338, foot, gfx_rgb(0xE8, 0xE8, 0xE8));
}

/* ---- crafting table: one 420x492 panel, 12 recipe rows of 36 px ------ */
static void draw_crafting(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 150);
    int pw = 420, ph = 492;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    mc_bevel(px, py, pw, ph);
    wct(px + 16, py + 12, "Établi (3x3)", gfx_rgb(0x40, 0x40, 0x40));
    wct(px + pw - 16 - wct_tw("Clic : fabriquer"), py + 12, "Clic : fabriquer", gfx_rgb(0x58, 0x58, 0x58));
    recipe_list(px + 16, py + 42, pw - 32, 12, 1);
}

/* ---- chest: 380x310 panel, 4x3 slots per side ------------------------- */
static void chest_geom(int x, int y, int w, int h, int *px, int *py)
{
    int pw = 380, ph = 310;
    *px = x + (w - pw) / 2;
    *py = y + (h - ph) / 2;
}

static void draw_chest(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 150);
    int px, py;
    chest_geom(x, y, w, h, &px, &py);
    mc_bevel(px, py, 380, 310);
    int colw = 166;
    int gx = px + 16, gy = py + 72;
    wct(gx, py + 12, "Coffre", gfx_rgb(0x40, 0x40, 0x40));
    wct(gx + colw + 16, py + 12, "Inventaire", gfx_rgb(0x40, 0x40, 0x40));
    for (int pass = 0; pass < 2; pass++) {
        int bx = pass ? gx + colw + 16 : gx;
        for (int i = 0; i < 12; i++) {
            int id = 0;
            if (!pass) {
                int k = i;
                for (int t = 1; t < WC_ITEM_COUNT; t++)
                    if (g_chest.count(t) > 0) { if (k == 0) { id = t; break; } k--; }
            } else id = g_inv.owned_nth(i);
            int cx = bx + (i % 4) * 40;
            int cy = gy + (i / 4) * 40;
            int hov = hit(g_mx, g_my, cx, cy, 36, 36);
            if (id > 0) item_cell(cx, cy, 36, id, pass ? g_inv.count(id) : g_chest.count(id), hov);
            else { mc_slot(cx, cy, 36); if (hov) frame2(cx, cy, 36, 36, gfx_rgb(0xFF, 0xFF, 0xFF)); }
        }
    }
    wct(px + 16, py + 310 - 30, "E / Échap : fermer le coffre", gfx_rgb(0x50, 0x50, 0x50));
}

/* ---- furnace: 460x330 panel, input + flame/arrow + output, 5x3 slots - */
static void furnace_geom(int x, int y, int w, int h, int *px, int *py)
{
    int pw = 460, ph = 330;
    *px = x + (w - pw) / 2;
    *py = y + (h - ph) / 2;
}

static void draw_furnace(int x, int y, int w, int h)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 150);
    int px, py;
    furnace_geom(x, y, w, h, &px, &py);
    mc_bevel(px, py, 460, 330);
    wct(px + 16, py + 12, "Four", gfx_rgb(0x40, 0x40, 0x40));
    int gx = px + 16, gy = py + 72;
    int bx = gx + 222;
    wct(gx, gy - 24, "À cuire", gfx_rgb(0x40, 0x40, 0x40));
    wct(bx, gy - 24, "Inventaire", gfx_rgb(0x40, 0x40, 0x40));
    int cx = gx, cy = gy;
    if (g_furnace.in_n > 0) item_cell(cx, cy, 36, g_furnace.in_id, g_furnace.in_n, 0);
    else mc_slot(cx, cy, 36);
    int ox = cx + 120;
    int res = Furnace::result_of(g_furnace.in_id);
    if (res) item_cell(ox, cy, 36, res, g_furnace.smelted > 99 ? 99 : g_furnace.smelted, 0);
    else mc_slot(ox, cy, 36);
    /* arrow between input and result */
    gfx_fill(cx + 46, cy + 17, 66, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 11, 8, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 13, 6, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 15, 4, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 17, 8, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 19, 4, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 21, 6, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(cx + 104, cy + 23, 8, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    /* cooking progress: inset bar, orange fill from the left */
    int barx = cx, bary = cy + 52, barw = 156;
    mc_slot(barx, bary, 14);
    gfx_fill(barx + 2, bary + 2, barw - 4, 10, gfx_rgb(0x3A, 0x3A, 0x3A));
    int pr = g_furnace.progress * (barw - 4) / WC_COOK_TICKS;
    if (pr > 0) gfx_fill(barx + 2, bary + 2, pr, 10, gfx_rgb(0xF0, 0x9A, 0x28));
    char fl[32]; int n = 0;
    scat(fl, sizeof fl, &n, "Charbon : ");
    int v = g_inv.count(WC_I_COAL);
    if (v >= 10) fl[n++] = (char)('0' + (v / 10) % 10);
    fl[n++] = (char)('0' + v % 10);
    fl[n] = 0;
    wct(gx, bary + 24, fl, gfx_rgb(0x40, 0x40, 0x40));
    n = 0;
    scat(fl, sizeof fl, &n, "Feux : ");
    v = g_furnace.fuel;
    if (v >= 10) fl[n++] = (char)('0' + (v / 10) % 10);
    fl[n++] = (char)('0' + v % 10);
    fl[n] = 0;
    wct(gx, bary + 44, fl, gfx_rgb(0x40, 0x40, 0x40));
    /* right column: 15 inventory slots, 5 x 3 */
    for (int i = 0; i < 15; i++) {
        int id = g_inv.owned_nth(i);
        int cxx = bx + (i % 5) * 40, cyy = gy + (i / 5) * 40;
        int hov = hit(g_mx, g_my, cxx, cyy, 36, 36);
        if (id > 0) item_cell(cxx, cyy, 36, id, g_inv.count(id), hov);
        else { mc_slot(cxx, cyy, 36); if (hov) frame2(cxx, cyy, 36, 36, gfx_rgb(0xFF, 0xFF, 0xFF)); }
    }
    wct(px + 16, py + 330 - 30, "Clic : cuire  Charbon : feu  E : fermer", gfx_rgb(0x50, 0x50, 0x50));
}

/* ---- HUD --------------------------------------------------------------- */
/* Real icons from the Rosources pack (gui/icons.png and gui/bars.png, CC0
 * 1.0), baked by tools/assets/mkwchud.py into wchud_data.h: 9x9 hearts and
 * drumsticks (empty, half, full), a 9x9 air bubble and the 182x5 green
 * experience bar (background and fill). Drawn at 2x: one texel is a 2x2 px
 * square (GUI scale 2), 10 icons per row, 16 px apart, above the 364x44
 * hotbar. */
static void hud_icon9(const uint32_t *tex, int x, int y)
{
    for (int r = 0; r < WCHUD_ICON_H; r++)
        for (int c = 0; c < WCHUD_ICON_W; c++) {
            uint32_t col = tex[r * WCHUD_ICON_W + c];
            if (!col) continue;
            gfx_fill(x + c * 2, y + r * 2, 2, 2, col);
        }
}

/* Experience bar: 182x5 texels at 2x = 364x10 px, directly above the hotbar.
 * `fill` is the filled width in texels (0..182); WinCraft has no experience
 * points yet, so the bar is drawn empty (background row of bars.png). */
static void draw_xp_bar(int x, int y, int fill)
{
    if (fill < 0) fill = 0;
    if (fill > WCHUD_XP_W) fill = WCHUD_XP_W;
    for (int ty = 0; ty < WCHUD_XP_H; ty++) {
        const uint32_t *bg = &wchud_xp[0][ty * WCHUD_XP_W];
        const uint32_t *fg = &wchud_xp[1][ty * WCHUD_XP_W];
        int tx = 0;
        while (tx < WCHUD_XP_W) {
            uint32_t c = tx < fill ? fg[tx] : bg[tx];
            int t2 = tx + 1;
            while (t2 < WCHUD_XP_W && (t2 < fill ? fg[t2] : bg[t2]) == c) t2++;
            if (c) gfx_fill(x + tx * 2, y + ty * 2, (t2 - tx) * 2, 2, c);
            tx = t2;
        }
    }
}

static void draw_hud(int x, int y, int w, int h, int health, int hunger, int night, int air)
{
    (void)night;
    int barW = 364, barH = 44;
    int hx = x + (w - barW) / 2, hy = y + h - barH;
    int yh = y + h - 78;
    for (int i = 0; i < 10; i++) {
        int v = health - i * 2;
        int st = v >= 2 ? 2 : (v == 1 ? 1 : 0);
        hud_icon9(wchud_heart[st], hx + i * 16, yh);
        int hv = hunger - (9 - i) * 2;
        int hs = hv >= 2 ? 2 : (hv == 1 ? 1 : 0);
        hud_icon9(wchud_food[hs], hx + barW - 18 - (9 - i) * 16, yh);
    }
    /* air bubbles: one row above the hunger icons, shown while the eyes are
     * under water (no drowning damage in WinCraft yet) */
    if (air > 0) {
        if (air > 10) air = 10;
        for (int i = 0; i < air && i < 10; i++)
            hud_icon9(wchud_bubble, hx + barW - 18 - (9 - i) * 16, yh - 20);
    }
    draw_xp_bar(hx, hy - 14, 0);
    gfx_blend_rect(hx, hy, barW, barH, gfx_rgb(0x00, 0x00, 0x00), 130);
    /* vanilla 182x22 gui px bar: 1 gui px (2 px) outer frame, light on the
     * top and left, dark on the bottom and right */
    gfx_fill(hx, hy, barW, 2, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(hx, hy, 2, barH, gfx_rgb(0x8B, 0x8B, 0x8B));
    gfx_fill(hx, hy + barH - 2, barW, 2, gfx_rgb(0x2E, 0x2E, 0x2E));
    gfx_fill(hx + barW - 2, hy, 2, barH, gfx_rgb(0x2E, 0x2E, 0x2E));
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int sx = hx + 2 + i * 40, sy = hy + 2;
        /* one dark 1 gui px (2 px) separator on the right and bottom edge of
         * each 20x20 gui px cell, inside the cell: the 9 cells fill the 360 px
         * interior (9 x 40) exactly, with no double line between two slots */
        gfx_fill(sx + 38, sy, 2, 40, gfx_rgb(0x2E, 0x2E, 0x2E));
        gfx_fill(sx, sy + 38, 40, 2, gfx_rgb(0x2E, 0x2E, 0x2E));
        int id = g_inv.hotbar[i];
        if (id > 0) wincraft_draw_item_icon(id, sx + 4, sy + 4, 32);
        int cnt = id > 0 ? g_inv.count(id) : 0;
        if (cnt > 1) {
            char num[8]; int n = 0; int v = cnt; char t[8]; int tn = 0;
            while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
            while (tn > 0) num[n++] = t[--tn];
            num[n] = 0;
            int nw = wct_cnt_w(num);
            wct_cnt(sx + 38 - nw, sy + 22, num, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
    }
    /* selected slot: 24x24 gui px frame (48 px) over the 20x20 cell, black
     * outer line, white inner line, drawn last so it covers the neighbours */
    {
        int sx = hx + 2 + g_inv.sel * 40, sy = hy + 2;
        frame2(sx - 4, sy - 4, 48, 48, gfx_rgb(0x18, 0x18, 0x18));
        frame2(sx - 2, sy - 2, 44, 44, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
}

/* ---- public C surface -------------------------------------------------- */
extern "C" {

void wcui_init(void)
{
    if (g_inited) return;
    g_inited = 1;
    g_inv.clear();
    g_craft.init();
    g_chest.clear();
    g_furnace.clear();
    g_opt.defaults();
    g_screen = WC_SC_TITLE;
    g_return_screen = WC_SC_TITLE;
}

void wcui_reset_kit(void) { g_inv.give_kit(); }
int wcui_inv_total(void)
{
    int t = 0;
    for (int i = 1; i < WC_ITEM_COUNT; i++) t += g_inv.counts[i];
    return t;
}
int wcui_chest_total(void)
{
    int t = 0;
    for (int i = 1; i < WC_ITEM_COUNT; i++) t += g_chest.counts[i];
    return t;
}
int wcui_furnace_smelted(void) { return g_furnace.smelted; }
void wcui_set_biome(const char *name)
{
    int n = 0;
    if (name) while (name[n] && n < 15) { g_biome[n] = name[n]; n++; }
    g_biome[n] = 0;
}

void wcui_set_mouse(int mx, int my) { g_mx = mx; g_my = my; }
int  wcui_screen(void) { return g_screen; }
void wcui_set_screen(int s) { g_screen = s; }

void wcui_draw_screen(int screen, int x, int y, int w, int h, int health, int hunger, int night)
{
    (void)health; (void)hunger; (void)night;
    switch (screen) {
    case WC_SC_TITLE: draw_title(x, y, w, h); break;
    case WC_SC_OPTIONS: draw_options(x, y, w, h); break;
    case WC_SC_PAUSE: draw_pause(x, y, w, h); break;
    case WC_SC_DEAD: draw_dead(x, y, w, h); break;
    case WC_SC_INV: draw_inventory(x, y, w, h); break;
    case WC_SC_CRAFT: draw_crafting(x, y, w, h); break;
    case WC_SC_CHEST: draw_chest(x, y, w, h); break;
    case WC_SC_FURNACE: draw_furnace(x, y, w, h); break;
    default: break;
    }
}

/* HUD is drawn by the C renderer after the 3D frame; this helper paints the
 * overlay widgets and crosshair. */
void wcui_draw_hud(int x, int y, int w, int h, int health, int hunger, int night, int show_cross, int air)
{
    draw_hud(x, y, w, h, health, hunger, night, air);
    if (show_cross) {
        int cx = x + w / 2, cy = y + h / 2;
        /* 18 px plus with 2 px arms (9 gui px), like the game */
        gfx_fill(cx - 9, cy - 1, 18, 2, gfx_rgb(0xE8, 0xE8, 0xE8));
        gfx_fill(cx - 1, cy - 9, 2, 18, gfx_rgb(0xE8, 0xE8, 0xE8));
        gfx_fill(cx - 9, cy + 1, 18, 1, gfx_rgb(0x18, 0x18, 0x18));
        gfx_fill(cx + 1, cy - 9, 1, 18, gfx_rgb(0x18, 0x18, 0x18));
    }
}

/* Click on the current screen. Returns a WC_ACT_* value; arguments land in
 * wcui_action_arg()/wcui_action_arg2(). */
int wcui_click(int mx, int my, int button, int x, int y, int w, int h)
{
    (void)button;
    g_mx = mx; g_my = my;
    g_act_arg = 0;
    if (g_screen == WC_SC_TITLE) {
        int bw = 400, bh = 40, gap = 8;
        int bx = x + (w - bw) / 2;
        int by = y + h / 4 + 96;
        for (int i = 0; i < 3; i++)
            if (hit(mx, my, bx, by + i * (bh + gap), bw, bh))
                return i == 0 ? WC_ACT_TITLE_SOLO : (i == 1 ? WC_ACT_TITLE_OPTIONS : WC_ACT_TITLE_QUIT);
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_OPTIONS) {
        int yy0 = y + 100, rh = 54;
        for (int i = 0; i < 4; i++) {
            int yy = yy0 + i * rh;
            if (i == 2) {
                if (hit(mx, my, x + 560, yy, 140, 40)) return WC_ACT_OPT_SOUND;
            } else {
                if (hit(mx, my, x + 560, yy, 40, 40)) {
                    if (i == 0) { if (g_opt.render_distance > 16) g_opt.render_distance -= 8; return WC_ACT_OPT_DIST_DEC; }
                    if (i == 1) { if (g_opt.sensitivity > 1) g_opt.sensitivity--; return WC_ACT_OPT_SENS_DEC; }
                    if (i == 3) { if (g_opt.fov > 60) g_opt.fov -= 5; return WC_ACT_OPT_FOV_DEC; }
                }
                if (hit(mx, my, x + 704, yy, 40, 40)) {
                    if (i == 0) { if (g_opt.render_distance < 48) g_opt.render_distance += 8; return WC_ACT_OPT_DIST_INC; }
                    if (i == 1) { if (g_opt.sensitivity < 10) g_opt.sensitivity++; return WC_ACT_OPT_SENS_INC; }
                    if (i == 3) { if (g_opt.fov < 90) g_opt.fov += 5; return WC_ACT_OPT_FOV_INC; }
                }
            }
        }
        int bw = 400, bh = 40;
        int bx = x + (w - bw) / 2, by = y + h - 172;
        if (hit(mx, my, bx, by, bw, bh)) return WC_ACT_OPT_BACK;
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_PAUSE) {
        int bw = 400, bh = 40, gap = 8;
        int by = y + h / 2 - 90;
        int bx = x + (w - bw) / 2;
        for (int i = 0; i < 4; i++)
            if (hit(mx, my, bx, by + i * (bh + gap), bw, bh)) {
                static const int acts[4] = { WC_ACT_PAUSE_RESUME, WC_ACT_PAUSE_SAVE,
                                             WC_ACT_PAUSE_OPTIONS, WC_ACT_PAUSE_TITLE };
                return acts[i];
            }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_DEAD) {
        int bw = 400, bh = 40, gap = 8;
        int bx = x + (w - bw) / 2, by = y + h / 2 - 30;
        if (hit(mx, my, bx, by, bw, bh)) return WC_ACT_DEAD_RESPAWN;
        if (hit(mx, my, bx, by + bh + gap, bw, bh)) return WC_ACT_DEAD_TITLE;
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_INV) {
        int rx, ix, iy;
        inv_geom(x, y, w, h, &rx, &ix, &iy);
        for (int i = 0; i < 27; i++) {
            int id = g_inv.owned_nth(i);
            int cx = ix + 16 + (i % 9) * 36, cy = iy + 170 + (i / 9) * 36;
            if (id > 0 && hit(mx, my, cx, cy, 36, 36)) {
                g_act_arg = id;
                return WC_ACT_INV_ITEM;
            }
        }
        int row = 0;
        for (int i = 0; i < g_craft.n && row < 7; i++) {
            if (g_craft.r[i].table_only) continue;
            int yy = iy + 44 + row * 36;
            if (hit(mx, my, rx + 12, yy, 270, 36)) {
                g_act_arg = i;
                return WC_ACT_CRAFT_RECIPE;
            }
            row++;
        }
        for (int i = 0; i < WC_HOTBAR_N; i++) {
            int cx = ix + 16 + i * 36;
            if (hit(mx, my, cx, iy + 286, 36, 36)) { g_act_arg = i; return WC_ACT_HOTBAR; }
        }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_CRAFT) {
        int pw = 420, ph = 492;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        for (int i = 0; i < g_craft.n && i < 12; i++) {
            int yy = py + 42 + i * 36;
            if (hit(mx, my, px + 16, yy, pw - 32, 36)) { g_act_arg = i; return WC_ACT_CRAFT_RECIPE; }
        }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_CHEST) {
        int px, py;
        chest_geom(x, y, w, h, &px, &py);
        int colw = 166;
        int gx = px + 16, gy = py + 72;
        for (int pass = 0; pass < 2; pass++) {
            int bx = pass ? gx + colw + 16 : gx;
            for (int i = 0; i < 12; i++) {
                int id = 0;
                if (!pass) {
                    int k = i;
                    for (int t = 1; t < WC_ITEM_COUNT; t++)
                        if (g_chest.count(t) > 0) { if (k == 0) { id = t; break; } k--; }
                } else id = g_inv.owned_nth(i);
                int cx = bx + (i % 4) * 40;
                int cy = gy + (i / 4) * 40;
                if (id > 0 && hit(mx, my, cx, cy, 36, 36)) {
                    if (pass == 0) {
                        int moved = g_chest.withdraw(g_inv, id, 16);
                        slog_item("chest withdraw ", id);
                        (void)moved;
                    } else {
                        g_chest.deposit(g_inv, id, 16);
                        slog_item("chest deposit ", id);
                    }
                    return WC_ACT_NONE;
                }
            }
        }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_FURNACE) {
        int px, py;
        furnace_geom(x, y, w, h, &px, &py);
        int gx = px + 16, gy = py + 72;
        int bx = gx + 222;
        for (int i = 0; i < 15; i++) {
            int id = g_inv.owned_nth(i);
            if (id <= 0) continue;
            int cxx = bx + (i % 5) * 40, cyy = gy + (i / 5) * 40;
            if (!hit(mx, my, cxx, cyy, 36, 36)) continue;
            if (Furnace::result_of(id)) {
                if (g_furnace.deposit(g_inv, id, 16) > 0) slog_item("furnace deposit ", id);
            } else if (Furnace::fuel_of(id)) {
                if (g_furnace.add_fuel(g_inv, 8) > 0) slog_item("furnace fuel ", id);
            }
            return WC_ACT_NONE;
        }
        return WC_ACT_NONE;
    }
    return WC_ACT_NONE;
}

int wcui_action_arg(void) { return g_act_arg; }

int wcui_try_craft(int idx)
{
    int oid = 0, on = 0;
    if (!g_craft.craft(g_inv, idx, &oid, &on)) {
        char b[96]; int n = 0;
        scat(b, sizeof b, &n, "craft refused ");
        scat(b, sizeof b, &n, (idx >= 0 && idx < g_craft.n) ? g_craft.r[idx].name : "?");
        wincraft_log(b);
        return 0;
    }
    char b[96]; int n = 0;
    scat(b, sizeof b, &n, "crafted ");
    scat(b, sizeof b, &n, g_craft.r[idx].name);
    wincraft_log(b);
    return 1;
}

int wcui_can_craft(int idx) { return g_craft.can(g_inv, idx) ? 1 : 0; }
int wcui_recipe_count(void) { return g_craft.n; }
const char *wcui_recipe_name(int idx) { return (idx >= 0 && idx < g_craft.n) ? g_craft.r[idx].name : ""; }

int  wcui_inv_count(int id) { return g_inv.count(id); }
void wcui_inv_add(int id, int n) { g_inv.give(id, n); }
int  wcui_inv_take(int id, int n) { return g_inv.take(id, n) ? 1 : 0; }
int  wcui_hotbar_item(int i) { return (i >= 0 && i < WC_HOTBAR_N) ? g_inv.hotbar[i] : 0; }
int  wcui_hotbar_sel(void) { return g_inv.sel; }
void wcui_select_slot(int i) { g_inv.select(i); }
void wcui_wheel(int d) { g_inv.wheel(d); }
int  wcui_selected_item(void) { return g_inv.selected_item(); }
void wcui_select_item_for_slot(int item)
{
    int old = g_inv.hotbar[g_inv.sel];
    if (item <= 0 || g_inv.count(item) <= 0) return;
    /* swap with the slot that already holds it, if any */
    for (int i = 0; i < WC_HOTBAR_N; i++)
        if (g_inv.hotbar[i] == item) { g_inv.hotbar[i] = old; g_inv.hotbar[g_inv.sel] = item; return; }
    g_inv.hotbar[g_inv.sel] = item;
}
int wcui_eat_selected(void)
{
    int id = g_inv.selected_item();
    if (id != WC_I_BREAD || g_inv.count(id) <= 0) return 0;
    g_inv.take(id, 1);
    return 1;
}
const char *wcui_item_name(int id) { return item_name(id); }
int wcui_chest_count(int id) { return g_chest.count(id); }
void wcui_chest_clear(void) { g_chest.clear(); }
int wcui_furnace_tick(int steps)
{
    int id = g_furnace.in_id;
    int made = g_furnace.tick(g_inv, steps);
    for (int i = 0; i < made; i++) {
        int out = Furnace::result_of(id);
        slog_item("furnace smelted ", out ? out : id);
    }
    return made;
}
void wcui_furnace_clear(void) { g_furnace.clear(); }
int wcui_furnace_progress(void) { return g_furnace.progress; }
int wcui_mine_ticks(int hard) { return mine_ticks(hard, mine_tool_of(g_inv.selected_item())); }
int wcui_mine_tool(void) { return mine_tool_of(g_inv.selected_item()); }

int  wcui_opt_distance(void) { return g_opt.render_distance; }
int  wcui_opt_sound(void) { return g_opt.sound; }
int  wcui_opt_sensitivity(void) { return g_opt.sensitivity; }
int  wcui_opt_fov(void) { return g_opt.fov; }
void wcui_opt_set(int dist, int sound, int sens, int fov)
{
    if (dist >= 16 && dist <= 48) g_opt.render_distance = dist;
    g_opt.sound = sound ? 1 : 0;
    if (sens >= 1 && sens <= 10) g_opt.sensitivity = sens;
    if (fov >= 60 && fov <= 90) g_opt.fov = fov;
}
void wcui_opt_set_sound(int on) { g_opt.sound = on ? 1 : 0; }

/* Export/import the persistent UI state (inventory, hotbar, chest, options)
 * as a flat int32 blob so wincraft.c can append it to the world file. */
int wcui_export(int *dst, int cap)
{
    int need = WC_ITEM_COUNT + WC_HOTBAR_N + 1 + WC_ITEM_COUNT + 4 + 5;
    if (cap < need || !dst) return 0;
    int k = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) dst[k++] = g_inv.counts[i];
    for (int i = 0; i < WC_HOTBAR_N; i++) dst[k++] = g_inv.hotbar[i];
    dst[k++] = g_inv.sel;
    for (int i = 0; i < WC_ITEM_COUNT; i++) dst[k++] = g_chest.counts[i];
    dst[k++] = g_opt.render_distance;
    dst[k++] = g_opt.sound;
    dst[k++] = g_opt.sensitivity;
    dst[k++] = g_opt.fov;
    dst[k++] = g_furnace.in_id;
    dst[k++] = g_furnace.in_n;
    dst[k++] = g_furnace.fuel;
    dst[k++] = g_furnace.progress;
    dst[k++] = g_furnace.smelted;
    return k;
}
int wcui_import(const int *src, int n)
{
    int need = WC_ITEM_COUNT + WC_HOTBAR_N + 1 + WC_ITEM_COUNT + 4 + 5;
    if (n < need || !src) return 0;
    int k = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) g_inv.counts[i] = src[k++];
    for (int i = 0; i < WC_HOTBAR_N; i++) g_inv.hotbar[i] = src[k++];
    g_inv.sel = src[k++];
    if (g_inv.sel < 0 || g_inv.sel >= WC_HOTBAR_N) g_inv.sel = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) g_chest.counts[i] = src[k++];
    int d = src[k++], s = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, s, se, f);
    g_furnace.in_id = src[k++];
    g_furnace.in_n = src[k++];
    g_furnace.fuel = src[k++];
    g_furnace.progress = src[k++];
    g_furnace.smelted = src[k++];
    if (g_furnace.in_id < 0 || g_furnace.in_id >= WC_ITEM_COUNT) g_furnace.in_id = 0;
    if (g_furnace.in_n < 0 || g_furnace.in_n > 16) g_furnace.in_n = 0;
    if (g_furnace.fuel < 0 || g_furnace.fuel > 64) g_furnace.fuel = 0;
    if (g_furnace.progress < 0 || g_furnace.progress >= WC_COOK_TICKS) g_furnace.progress = 0;
    if (g_furnace.smelted < 0) g_furnace.smelted = 0;
    return need;
}
int wcui_export_size(void) { return WC_ITEM_COUNT + WC_HOTBAR_N + 1 + WC_ITEM_COUNT + 4 + 5; }

/* Save version 3 blob: 45 blocks then the seven non-block items, so every
 * item id from 45 up is four lower than version 4 (four wall torch blocks
 * were added after the blocks), then one lower again in version 5 (the
 * ceiling torch block). Convert it into the current layout. */
static int wcui_old_item(int id)
{
    if (id >= 45 && id < 52) id += 4;
    if (id >= 49 && id < 56) id += 1;
    return id;
}

/* Save version 4 blob: 49 blocks then the seven non-block items; version 5
 * added the ceiling torch block after them, so item ids from 49 shift by 1. */
static int wcui_v4_item(int id)
{
    return (id >= 49 && id < 56) ? id + 1 : id;
}
int wcui_import_v4(const int *src, int n)
{
    enum { V4_ITEMS = 56 };
    int need = V4_ITEMS + WC_HOTBAR_N + 1 + V4_ITEMS + 4 + 5;
    if (n < need || !src) return 0;
    int k = 0;
    for (int i = 0; i < V4_ITEMS; i++) {
        int id = wcui_v4_item(i);
        if (id < WC_ITEM_COUNT) g_inv.counts[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int id = wcui_v4_item(src[k++]);
        g_inv.hotbar[i] = (id >= 0 && id < WC_ITEM_COUNT) ? id : 0;
    }
    g_inv.sel = src[k++];
    if (g_inv.sel < 0 || g_inv.sel >= WC_HOTBAR_N) g_inv.sel = 0;
    for (int i = 0; i < V4_ITEMS; i++) {
        int id = wcui_v4_item(i);
        if (id < WC_ITEM_COUNT) g_chest.counts[id] = src[k];
        k++;
    }
    int d = src[k++], s = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, s, se, f);
    g_furnace.in_id = wcui_v4_item(src[k++]);
    g_furnace.in_n = src[k++];
    g_furnace.fuel = src[k++];
    g_furnace.progress = src[k++];
    g_furnace.smelted = src[k++];
    if (g_furnace.in_id < 0 || g_furnace.in_id >= WC_ITEM_COUNT) g_furnace.in_id = 0;
    if (g_furnace.in_n < 0 || g_furnace.in_n > 16) g_furnace.in_n = 0;
    if (g_furnace.fuel < 0 || g_furnace.fuel > 64) g_furnace.fuel = 0;
    if (g_furnace.progress < 0 || g_furnace.progress >= WC_COOK_TICKS) g_furnace.progress = 0;
    if (g_furnace.smelted < 0) g_furnace.smelted = 0;
    return need;
}
int wcui_import_old(const int *src, int n)
{
    enum { OLD_ITEMS = 52 };
    int need = OLD_ITEMS + WC_HOTBAR_N + 1 + OLD_ITEMS + 4 + 5;
    if (n < need || !src) return 0;
    int k = 0;
    for (int i = 0; i < OLD_ITEMS; i++) {
        int id = wcui_old_item(i);
        if (id < WC_ITEM_COUNT) g_inv.counts[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int id = wcui_old_item(src[k++]);
        g_inv.hotbar[i] = (id >= 0 && id < WC_ITEM_COUNT) ? id : 0;
    }
    g_inv.sel = src[k++];
    if (g_inv.sel < 0 || g_inv.sel >= WC_HOTBAR_N) g_inv.sel = 0;
    for (int i = 0; i < OLD_ITEMS; i++) {
        int id = wcui_old_item(i);
        if (id < WC_ITEM_COUNT) g_chest.counts[id] = src[k];
        k++;
    }
    int d = src[k++], s = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, s, se, f);
    g_furnace.in_id = wcui_old_item(src[k++]);
    g_furnace.in_n = src[k++];
    g_furnace.fuel = src[k++];
    g_furnace.progress = src[k++];
    g_furnace.smelted = src[k++];
    if (g_furnace.in_id < 0 || g_furnace.in_id >= WC_ITEM_COUNT) g_furnace.in_id = 0;
    if (g_furnace.in_n < 0 || g_furnace.in_n > 16) g_furnace.in_n = 0;
    if (g_furnace.fuel < 0 || g_furnace.fuel > 64) g_furnace.fuel = 0;
    if (g_furnace.progress < 0 || g_furnace.progress >= WC_COOK_TICKS) g_furnace.progress = 0;
    if (g_furnace.smelted < 0) g_furnace.smelted = 0;
    return need;
}

} /* extern "C" */
