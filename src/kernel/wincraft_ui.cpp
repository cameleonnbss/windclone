/* WindClone — WinCraft interface (C++17, freestanding).
 *
 * Draws and hit-tests every screen that is not the 3D world: the Minecraft-like
 * title screen (Solo / Options / Quitter, yellow splash), options (render
 * distance, sound, mouse sensitivity, FOV), pause, death, the inventory with
 * the 2x2 recipes, the crafting table's 3x3 recipes, the chest screen and the
 * survival HUD (hearts, hunger, hotbar with item icons, crosshair).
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
void wincraft_draw_logo(int cx, int top, int sc);
void wincraft_log(const char *msg);
}

using namespace wc;

/* ---- pixel font (tools/mkwcfont.py, glyphs from tools/fonts/Minecraft.otf) --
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

static int wct_w(const char *s, int sc)
{
    int pen = 0;
    for (; *s; s++) {
        const struct wc_glyph *g = wct_glyph((unsigned char)*s);
        if (g) pen += g->adv;
    }
    return pen ? pen * sc - sc : 0;
}

static void wct_px(int x, int y, const char *s, uint32_t rgb, int sc)
{
    int pen = x;
    for (; *s; s++) {
        const struct wc_glyph *g = wct_glyph((unsigned char)*s);
        if (!g) continue;
        for (int r = 0; r < WC_FONT_LINE_HEIGHT; r++) {
            unsigned bits = g->rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 8) {
                while (c < 8 && !(bits & (0x80u >> c))) c++;
                int c0 = c;
                while (c < 8 && (bits & (0x80u >> c))) c++;
                if (c > c0)
                    gfx_fill(pen + (g->xoff + c0) * sc, y + r * sc, (c - c0) * sc, sc, rgb);
            }
        }
        pen += g->adv * sc;
    }
}

static uint32_t wct_shadow(uint32_t rgb)
{
    return gfx_rgb((uint8_t)(((rgb >> 16) & 255) >> 2), (uint8_t)(((rgb >> 8) & 255) >> 2),
                   (uint8_t)((rgb & 255) >> 2));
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
    for (; *s && n < 90; s++) {
        const struct wc_glyph *g = wct_glyph((unsigned char)*s);
        int adv = g ? g->adv * 2 : 0;
        if (pen + adv > maxw - 12) break;
        b[n++] = *s; pen += adv;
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
    case WC_B_SAND: return "Sable"; case WC_B_SANDSTONE: return "Gres";
    case WC_B_GRAVEL: return "Gravier"; case WC_B_OAK_LOG: return "Buche de chene";
    case WC_B_OAK_LEAVES: return "Feuilles"; case WC_B_PLANKS: return "Planches";
    case WC_B_WATER: return "Eau"; case WC_B_LAVA: return "Lave"; case WC_B_BEDROCK: return "Bedrock";
    case WC_B_COAL_ORE: return "Minerai de charbon"; case WC_B_IRON_ORE: return "Minerai de fer";
    case WC_B_GOLD_ORE: return "Minerai d'or"; case WC_B_DIAMOND_ORE: return "Minerai de diamant";
    case WC_B_REDSTONE_ORE: return "Minerai de redstone"; case WC_B_CRAFTING_TABLE: return "Table de craft";
    case WC_B_FURNACE: return "Four"; case WC_B_CHEST: return "Coffre";
    case WC_B_TORCH: return "Torche"; case WC_B_GLASS: return "Verre";
    case WC_B_BRICK: return "Briques"; case WC_B_MOSSY_COBBLE: return "Cobblestone mousseux";
    case WC_B_SNOW: return "Neige"; case WC_B_ICE: return "Glace";
    case WC_B_CACTUS: return "Cactus"; case WC_B_TALL_GRASS: return "Grandes herbes";
    case WC_B_FLOWER: return "Fleur"; case WC_B_WHITE_WOOL: return "Laine blanche";
    case WC_B_BOOKSHELF: return "Bibliotheque"; case WC_B_TNT: return "TNT";
    case WC_B_PUMPKIN: return "Citrouille";
    case WC_I_STICK: return "Batons"; case WC_I_WOOD_PICKAXE: return "Pioche en bois";
    case WC_I_WOOD_SWORD: return "Epee en bois"; case WC_I_BREAD: return "Pain";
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

/* Minecraft-style button: black outline, grey face, light top/left bevel,
 * dark bottom/right bevel, white label with a dark drop shadow. */
static void button(int x, int y, int w, int h, const char *label, int hot)
{
    uint32_t hi  = hot ? gfx_rgb(0xB8, 0xC2, 0xD6) : gfx_rgb(0xA0, 0xA0, 0xA0);
    uint32_t lo  = hot ? gfx_rgb(0x58, 0x60, 0x74) : gfx_rgb(0x48, 0x48, 0x48);
    uint32_t face = hot ? gfx_rgb(0x8A, 0x94, 0xA8) : gfx_rgb(0x6E, 0x6E, 0x6E);
    gfx_fill(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10));
    gfx_fill(x + 1, y + 1, w - 2, h - 2, face);
    gfx_fill(x + 1, y + 1, w - 2, 3, hi);
    gfx_fill(x + 1, y + 1, 3, h - 2, hi);
    gfx_fill(x + 2, y + 4, 1, h - 7, face);
    gfx_fill(x + 4, y + 2, w - 7, 1, face);
    gfx_fill(x + 1, y + h - 4, w - 2, 3, lo);
    gfx_fill(x + w - 4, y + 1, 3, h - 2, lo);
    gfx_fill(x + w - 3, y + 4, 1, h - 7, face);
    gfx_fill(x + 4, y + h - 3, w - 7, 1, face);
    int tw = wct_tw(label);
    int tx = x + (w - tw) / 2, ty = y + (h - 14) / 2;
    wct(tx, ty, label, gfx_rgb(0xFF, 0xFF, 0xFF));
}

static void panel(int x, int y, int w, int h, const char *title)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 120);
    gfx_round_rect(x, y, w, h, 8, gfx_rgb(0x1E, 0x1E, 0x1E));
    gfx_frame(x, y, w, h, gfx_rgb(0x55, 0x55, 0x55));
    if (title && title[0]) {
        int tw = wct_bigw(title);
        wct_big(x + (w - tw) / 2, y + 12, title, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
}

/* Step 16: Minecraft-style light grey panel and bevelled slots. */
static void mc_panel(int x, int y, int w, int h, const char *title)
{
    gfx_blend_rect(0, 0, 4096, 4096, gfx_rgb(0x00, 0x00, 0x00), 120);
    gfx_fill(x, y, w, h, gfx_rgb(0xC6, 0xC6, 0xC6));
    gfx_frame(x, y, w, h, gfx_rgb(0x00, 0x00, 0x00));
    gfx_fill(x + 2, y + 2, w - 4, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + 2, y + 2, 2, h - 4, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + 2, y + h - 4, w - 4, 2, gfx_rgb(0x55, 0x55, 0x55));
    gfx_fill(x + w - 4, y + 2, 2, h - 4, gfx_rgb(0x55, 0x55, 0x55));
    if (title && title[0]) {
        int tw = wct_bigw(title);
        wct_big(x + (w - tw) / 2, y + 12, title, gfx_rgb(0x40, 0x40, 0x40));
    }
}

/* ---- item grid cell ---------------------------------------------------- */
static void item_cell(int x, int y, int sz, int id, int count, int hot)
{
    uint32_t bg = hot ? gfx_rgb(0xA8, 0xB8, 0xD8) : gfx_rgb(0x8B, 0x8B, 0x8B);
    gfx_fill(x, y, sz, sz, bg);
    /* inset bevel: dark top/left, light bottom/right */
    gfx_fill(x, y, sz, 2, hot ? gfx_rgb(0x40, 0x50, 0x70) : gfx_rgb(0x37, 0x37, 0x37));
    gfx_fill(x, y, 2, sz, hot ? gfx_rgb(0x40, 0x50, 0x70) : gfx_rgb(0x37, 0x37, 0x37));
    gfx_fill(x, y + sz - 2, sz, 2, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(x + sz - 2, y, 2, sz, gfx_rgb(0xFF, 0xFF, 0xFF));
    if (id > 0) wincraft_draw_item_icon(id, x + 5, y + 5, sz - 10);
    if (count > 1) {
        char num[8]; int n = 0; int v = count;
        char t[8]; int tn = 0;
        while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
        while (tn > 0) num[n++] = t[--tn];
        num[n] = 0;
        int w = wct_tw(num);
        wct(x + sz - w - 4, y + sz - 16, num, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
}

/* ---- title ------------------------------------------------------------- */
static void draw_title(int x, int y, int w, int h)
{
    wincraft_draw_title_bg(x, y, w, h);
    /* stone-textured WINCRAFT logo with black outline and extrusion */
    int lsc = w >= 720 ? 10 : 7;
    int ltop = y + h / 6;
    wincraft_draw_logo(x + w / 2, ltop, lsc);
    /* yellow splash, a little tilted feel by offsetting its rows */
    const char *splash = "100% voxels maisons !";
    int sw = wct_tw(splash);
    int sx = x + w / 2 + (8 * 6 - 1) * lsc / 2 - sw / 3;
    int sy = ltop + 7 * lsc - 6;
    wct(sx, sy, splash, gfx_rgb(0xFF, 0xE0, 0x30));

    int bw = 300, bh = 44, gap = 12;
    int bx = x + (w - bw) / 2;
    int by = y + h / 2 + 10;
    const char *labels[3] = { "Solo", "Options", "Quitter" };
    for (int i = 0; i < 3; i++) {
        int yy = by + i * (bh + gap);
        button(bx, yy, bw, bh, labels[i], hit(g_mx, g_my, bx, yy, bw, bh));
    }
    const char *foot = "ZQSD/WASD : bouger  Espace : sauter  Maj : courir  Clic gauche : casser  Clic droit : placer";
    wct(x + (w - wct_tw(foot)) / 2, y + h - 24, foot, gfx_rgb(0xD0, 0xD0, 0xD0));
}

/* ---- options ----------------------------------------------------------- */
static void draw_options(int x, int y, int w, int h)
{
    wincraft_draw_title_bg(x, y, w, h);
    gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 130);
    int pw = w - 120; if (pw > 520) pw = 520; if (pw < 300) pw = w - 20;
    int ph = h - 100; if (ph > 380) ph = 380; if (ph < 240) ph = h - 20;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    panel(px, py, pw, ph, "Options");
    int row = py + 52, rh = 40;
    const char *names[4] = { "Distance d'affichage", "Sensibilite souris", "Sons", "Champ de vision" };
    char vals[4][16];
    int n = 0; vals[0][n++] = (char)('0' + (g_opt.render_distance / 8) / 10);
    vals[0][n++] = (char)('0' + (g_opt.render_distance / 8) % 10); vals[0][n++] = ' '; vals[0][n++] = 'c'; vals[0][n++] = 0;
    n = 0; vals[1][n++] = (char)('0' + g_opt.sensitivity); vals[1][n++] = 0;
    n = 0; scat(vals[2], 16, &n, g_opt.sound ? "Oui" : "Non");
    n = 0; vals[3][n++] = (char)('0' + g_opt.fov / 10); vals[3][n++] = (char)('0' + g_opt.fov % 10); vals[3][n++] = 0;
    for (int i = 0; i < 4; i++) {
        int yy = row + i * rh;
        wct(px + 24, yy + 8, names[i], gfx_rgb(0xE8, 0xE8, 0xE8));
        int bx = px + pw - 200;
        if (i == 2) {
            button(bx + 40, yy, 120, 30, vals[i], hit(g_mx, g_my, bx + 40, yy, 120, 30));
        } else {
            button(bx, yy, 34, 30, "-", hit(g_mx, g_my, bx, yy, 34, 30));
            wct(bx + 78, yy + 8, vals[i], gfx_rgb(0xFF, 0xFF, 0xFF));
            button(bx + 122, yy, 34, 30, "+", hit(g_mx, g_my, bx + 122, yy, 34, 30));
        }
    }
    int bw = 180, bh = 36;
    int bx = px + (pw - bw) / 2, by = py + ph - 48;
    button(bx, by, bw, bh, "Retour", hit(g_mx, g_my, bx, by, bw, bh));
}

/* ---- pause / dead ------------------------------------------------------ */
static void draw_pause(int x, int y, int w, int h)
{
    gfx_blend_rect(x, y, w, h, gfx_rgb(0, 0, 0), 150);
    int bw = 300, bh = 40, gap = 10;
    int bh_total = 4 * bh + 3 * gap;
    int by = y + (h - bh_total) / 2 + 10;
    int bx = x + (w - bw) / 2;
    const char *title = "Pause";
    wct_big(x + (w - wct_bigw(title)) / 2, by - 46, title, gfx_rgb(0xFF, 0xFF, 0xFF));
    const char *labels[4] = { "Reprendre", "Sauvegarder", "Options", "Retour au titre" };
    for (int i = 0; i < 4; i++) {
        int yy = by + i * (bh + gap);
        button(bx, yy, bw, bh, labels[i], hit(g_mx, g_my, bx, yy, bw, bh));
    }
}

static void draw_dead(int x, int y, int w, int h)
{
    gfx_blend_rect(x, y, w, h, gfx_rgb(0x60, 0x00, 0x00), 140);
    const char *title = "VOUS ETES MORT";
    wct_big(x + (w - wct_bigw(title)) / 2, y + h / 2 - 80, title, gfx_rgb(0xFF, 0x60, 0x60));
    int bw = 260, bh = 40, gap = 12;
    int bx = x + (w - bw) / 2;
    int by = y + h / 2 - 20;
    button(bx, by, bw, bh, "Reapparaitre", hit(g_mx, g_my, bx, by, bw, bh));
    button(bx, by + bh + gap, bw, bh, "Retour au titre", hit(g_mx, g_my, bx, by + bh + gap, bw, bh));
}

/* ---- inventory / crafting / chest ------------------------------------- */
static void recipe_list(int x, int y, int w, int maxrows, int table)
{
    int row = 0;
    for (int i = 0; i < g_craft.n && row < maxrows; i++) {
        if (!table && g_craft.r[i].table_only) continue;
        int yy = y + row * 28;
        int ok = g_craft.can(g_inv, i);
        int hot = hit(g_mx, g_my, x, yy, w, 26);
        gfx_fill(x, yy, w, 26, hot ? gfx_rgb(0xD8, 0xD8, 0xB8) : gfx_rgb(0xB4, 0xB4, 0xB4));
        gfx_fill(x, yy, w, 2, gfx_rgb(0x86, 0x86, 0x86));
        wincraft_draw_item_icon(g_craft.r[i].out_id, x + 3, yy + 3, 20);
        /* name + available marker */
        wct_ell(x + 28, yy + 6, g_craft.r[i].name, w - 96,
                             ok ? gfx_rgb(0x1E, 0x5A, 0x1E) : gfx_rgb(0x6A, 0x6A, 0x6A));
        char cnt[16]; int n = 0; scat(cnt, 16, &n, "x");
        int v = g_craft.r[i].out_count;
        if (v >= 10) cnt[n++] = (char)('0' + v / 10);
        cnt[n++] = (char)('0' + v % 10); cnt[n] = 0;
        wct(x + w - 30, yy + 6, cnt, gfx_rgb(0x40, 0x40, 0x40));
        if (hot && ok) {
            /* hover highlight frame only; click crafts */
            gfx_frame(x, yy, w, 26, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
        row++;
    }
}

static void draw_inventory(int x, int y, int w, int h)
{
    int pw = w - 80; if (pw > 620) pw = 620; if (pw < 360) pw = w - 20;
    int ph = h - 70; if (ph > 440) ph = 440; if (ph < 280) ph = h - 20;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    mc_panel(px, py, pw, ph, "Inventaire");
    /* owned items grid (5 x 4) */
    int gx = px + 24, gy = py + 54, cell = 46, gap = 4;
    int cols = 5, rows = 4;
    wct(gx, gy - 8, "Objets", gfx_rgb(0x40, 0x40, 0x40));
    gy += 10;
    for (int i = 0; i < cols * rows; i++) {
        int id = g_inv.owned_nth(i);
        int cx = gx + (i % cols) * (cell + gap);
        int cy = gy + (i / cols) * (cell + gap);
        int hov = hit(g_mx, g_my, cx, cy, cell, cell);
        if (id > 0) item_cell(cx, cy, cell, id, g_inv.count(id), id == g_inv.selected_item());
        else gfx_frame(cx, cy, cell, cell, gfx_rgb(0x8B, 0x8B, 0x8B));
        if (hov && id > 0) gfx_frame(cx, cy, cell, cell, gfx_rgb(0xFF, 0xFF, 0x80));
    }
    int left_w = cols * (cell + gap) + 8;
    /* recipes column (2x2 recipes) */
    int rx = px + 24 + left_w + 14;
    int rw = px + pw - 20 - rx;
    if (rw > 180) {
        wct(rx, gy - 10, "Fabrication (2x2)", gfx_rgb(0x40, 0x40, 0x40));
        recipe_list(rx, gy + 8, rw, 7, 0);
    }
    int hb = py + ph - 62;
    wct(gx, hb - 8, "Barre rapide", gfx_rgb(0x40, 0x40, 0x40));
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int cx = gx + i * (44 + 2);
        int hov = hit(g_mx, g_my, cx, hb + 8, 44, 44);
        int id = g_inv.hotbar[i];
        gfx_fill(cx, hb + 8, 44, 44, i == g_inv.sel ? gfx_rgb(0xA8, 0xB8, 0xD8) : gfx_rgb(0x8B, 0x8B, 0x8B));
        gfx_frame(cx, hb + 8, 44, 44, i == g_inv.sel ? gfx_rgb(0x40, 0x40, 0x40) : (hov ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x37, 0x37, 0x37)));
        if (id > 0) wincraft_draw_item_icon(id, cx + 6, hb + 14, 32);
    }
    wct(px + 24, py + ph - 18, "Clic : choisir l'objet ou fabriquer   E / Echap : fermer", gfx_rgb(0x55, 0x55, 0x55));
}

static void draw_crafting(int x, int y, int w, int h)
{
    int pw = w - 80; if (pw > 560) pw = 560; if (pw < 360) pw = w - 20;
    int ph = h - 70; if (ph > 440) ph = 440; if (ph < 280) ph = h - 20;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    mc_panel(px, py, pw, ph, "Etabli (3x3)");
    recipe_list(px + 24, py + 58, pw - 48, 12, 1);
    /* materials summary on the right side of each row is already the icon; add own counts footer */
    char line[160]; int n = 0;
    scat(line, sizeof line, &n, "Planches ");
    int v = g_inv.count(WC_B_PLANKS);
    if (v >= 10) line[n++] = (char)('0' + (v / 10) % 10);
    line[n++] = (char)('0' + v % 10);
    scat(line, sizeof line, &n, "   Batons ");
    v = g_inv.count(WC_I_STICK);
    if (v >= 10) line[n++] = (char)('0' + (v / 10) % 10);
    line[n++] = (char)('0' + v % 10);
    scat(line, sizeof line, &n, "   Cobblestone ");
    v = g_inv.count(WC_B_COBBLESTONE);
    if (v >= 100) line[n++] = (char)('0' + (v / 100) % 10);
    if (v >= 10) line[n++] = (char)('0' + (v / 10) % 10);
    line[n++] = (char)('0' + v % 10);
    line[n] = 0;
    wct(px + 24, py + ph - 20, line, gfx_rgb(0x55, 0x55, 0x55));
    wct(px + pw - 160, py + 18, "Clic : fabriquer", gfx_rgb(0x55, 0x55, 0x55));
}

static void draw_chest(int x, int y, int w, int h)
{
    int pw = w - 80; if (pw > 560) pw = 560; if (pw < 380) pw = w - 20;
    int ph = h - 80; if (ph > 420) ph = 420; if (ph < 280) ph = h - 20;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    mc_panel(px, py, pw, ph, "Coffre");
    int colw = (pw - 56) / 2;
    int gx = px + 20, gy = py + 64;
    wct(gx, gy - 10, "Coffre (clic : prendre)", gfx_rgb(0x40, 0x40, 0x40));
    wct(gx + colw + 16, gy - 10, "Inventaire (clic : ranger)", gfx_rgb(0x40, 0x40, 0x40));
    for (int pass = 0; pass < 2; pass++) {
        int bx = pass ? gx + colw + 16 : gx;
        for (int i = 0; i < 12; i++) {
            int id = pass ? g_inv.owned_nth(i) : 0;
            if (!pass) {
                /* chest: nth owned in chest */
                int k = i;
                for (int t = 1; t < WC_ITEM_COUNT; t++) {
                    if (g_chest.count(t) > 0) {
                        if (k == 0) { id = t; break; }
                        k--;
                    }
                }
            }
            int cx = bx + (i % 4) * 48;
            int cy = gy + 8 + (i / 4) * 48;
            int hov = hit(g_mx, g_my, cx, cy, 44, 44);
            if (id > 0) {
                item_cell(cx, cy, 44, id, pass ? g_inv.count(id) : g_chest.count(id), 0);
                if (hov) gfx_frame(cx, cy, 44, 44, gfx_rgb(0xFF, 0xFF, 0x80));
            } else gfx_frame(cx, cy, 44, 44, gfx_rgb(0x8B, 0x8B, 0x8B));
        }
    }
    wct(px + 20, py + ph - 20, "E / Echap : fermer le coffre", gfx_rgb(0x55, 0x55, 0x55));
}

static void draw_furnace(int x, int y, int w, int h)
{
    int pw = w - 80; if (pw > 560) pw = 560; if (pw < 380) pw = w - 20;
    int ph = h - 80; if (ph > 420) ph = 420; if (ph < 280) ph = h - 20;
    int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
    mc_panel(px, py, pw, ph, "Four");
    int colw = (pw - 56) / 2;
    int gx = px + 20, gy = py + 64;
    /* left column: input stack, result icon, progress bar, coal count */
    wct(gx, gy - 10, "A cuire (clic : ranger)", gfx_rgb(0x40, 0x40, 0x40));
    int cx = gx, cy = gy + 8;
    if (g_furnace.in_n > 0) item_cell(cx, cy, 44, g_furnace.in_id, g_furnace.in_n, 0);
    else gfx_frame(cx, cy, 44, 44, gfx_rgb(0x8B, 0x8B, 0x8B));
    int res = Furnace::result_of(g_furnace.in_id);
    int ox = cx + 84;
    if (res) item_cell(ox, cy, 44, res, g_furnace.smelted > 99 ? 99 : g_furnace.smelted, 0);
    else gfx_frame(ox, cy, 44, 44, gfx_rgb(0x8B, 0x8B, 0x8B));
    /* arrow between input and result */
    gfx_fill(cx + 50, cy + 21, 26, 2, gfx_rgb(0xA8, 0xA8, 0xA8));
    gfx_fill(cx + 70, cy + 17, 2, 10, gfx_rgb(0xA8, 0xA8, 0xA8));
    gfx_fill(cx + 68, cy + 19, 2, 6, gfx_rgb(0xA8, 0xA8, 0xA8));
    gfx_fill(cx + 66, cy + 21, 2, 2, gfx_rgb(0xA8, 0xA8, 0xA8));
    /* cooking progress */
    int barx = cx, bary = cy + 58, barw = 128;
    gfx_round_rect(barx, bary, barw, 10, 3, gfx_rgb(0x22, 0x22, 0x22));
    int pr = g_furnace.progress * (barw - 4) / WC_COOK_TICKS;
    if (pr > 0) gfx_fill(barx + 2, bary + 2, pr, 6, gfx_rgb(0xE8, 0xA0, 0x30));
    char fl[48]; int n = 0;
    scat(fl, sizeof fl, &n, "Charbon : ");
    int v = g_inv.count(WC_I_COAL);
    if (v >= 10) fl[n++] = (char)('0' + (v / 10) % 10);
    fl[n++] = (char)('0' + v % 10);
    scat(fl, sizeof fl, &n, "   Feux : ");
    v = g_furnace.fuel;
    if (v >= 10) fl[n++] = (char)('0' + (v / 10) % 10);
    fl[n++] = (char)('0' + v % 10);
    wct(barx, bary + 16, fl, gfx_rgb(0x40, 0x40, 0x40));
    /* right column: inventory (15 cells) */
    int bx = gx + colw + 16;
    wct(bx, gy - 10, "Inventaire (clic : cuire / charbon)", gfx_rgb(0x40, 0x40, 0x40));
    for (int i = 0; i < 15; i++) {
        int id = g_inv.owned_nth(i);
        int cxx = bx + (i % 5) * 48, cyy = gy + 8 + (i / 5) * 48;
        int hov = hit(g_mx, g_my, cxx, cyy, 44, 44);
        if (id > 0) {
            item_cell(cxx, cyy, 44, id, g_inv.count(id), 0);
            if (hov && (Furnace::result_of(id) || id == WC_I_COAL)) gfx_frame(cxx, cyy, 44, 44, gfx_rgb(0xFF, 0xFF, 0x80));
        } else gfx_frame(cxx, cyy, 44, 44, gfx_rgb(0x8B, 0x8B, 0x8B));
    }
    wct(px + 20, py + ph - 20, "Minerai, sable, cobblestone : clic pour cuire   Charbon : carburant   E : fermer", gfx_rgb(0x55, 0x55, 0x55));
}

/* ---- HUD --------------------------------------------------------------- */
/* Minecraft-style HUD: 9-slot hotbar with item icons and counts, white
 * frame on the selected slot, 10 hearts on the left and 10 drumsticks on the
 * right just above it. */
static const char *heart_px9[9] = {
    ".##...##.",
    "#########",
    "#########",
    "#########",
    "#########",
    ".#######.",
    "..#####..",
    "...###...",
    "....#...."
};
static const char *drum_px9[9] = {
    "....####.",
    "...######",
    "..###bbb#",
    "..##bbbb#",
    "..##bbb##",
    ".#######.",
    ".####....",
    "##.......",
    "#........"
};

static void hud_blit9(const char *const *pat, int x, int y, int scale,
                      uint32_t full, uint32_t empty, uint32_t hi, int state)
{
    /* state: 2 = full, 1 = half (left half filled, hearts) or (right half for
     * drumsticks), 0 = empty */
    for (int r = 0; r < 9; r++)
        for (int c = 0; c < 9; c++) {
            char ch = pat[r][c];
            if (ch == '.') continue;
            int on = state == 2;
            if (state == 1) on = (c >= 5 - 1) ? 0 : 1;   /* left half */
            uint32_t col = on ? full : empty;
            if (on && ch == 'b') col = hi;                /* bone of the drumstick */
            if (on && state == 2 && hi && ch == '#' && r < 3 && c >= 2 && c <= 4 && (!(r == 2 && c == 4)))
                col = gfx_rgb(0xFF, 0x86, 0x86);         /* heart shine */
            gfx_fill(x + c * scale, y + r * scale, scale, scale, col);
        }
}

static void draw_hud(int x, int y, int w, int h, int health, int hunger, int night)
{
    (void)night;
    int slot = 48, gap = 2;
    int total = WC_HOTBAR_N * (slot + gap) - gap;
    int hx = x + (w - total) / 2;
    int hy = y + h - slot - 14;
    /* hearts (left) and drumsticks (right) above the hotbar */
    for (int i = 0; i < 10; i++) {
        int v = health - i * 2;
        int st = v >= 2 ? 2 : (v == 1 ? 1 : 0);
        hud_blit9(heart_px9, hx + i * 20, hy - 24, 2, gfx_rgb(0xE0, 0x1C, 0x1C),
                  gfx_rgb(0x30, 0x0C, 0x0C), gfx_rgb(0xFF, 0xFF, 0xFF), st);
        int hv = hunger - (9 - i) * 2;
        int hs = hv >= 2 ? 2 : (hv == 1 ? 1 : 0);
        hud_blit9(drum_px9, hx + total - 18 - (9 - i) * 20, hy - 24, 2,
                  gfx_rgb(0xB4, 0x6A, 0x2A), gfx_rgb(0x2A, 0x18, 0x0E),
                  gfx_rgb(0xEE, 0xE2, 0xC8), hs);
    }
    /* translucent strip under the hotbar, then the 9 slots */
    gfx_blend_rect(hx - 3, hy - 3, total + 6, slot + 6, gfx_rgb(0x00, 0x00, 0x00), 120);
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int sx = hx + i * (slot + gap);
        gfx_fill(sx, hy, slot, slot, gfx_rgb(0x1C, 0x1C, 0x1C));
        gfx_fill(sx + 1, hy + 1, slot - 2, slot - 2, gfx_rgb(0x7C, 0x7C, 0x7C));
        gfx_fill(sx + 1, hy + 1, slot - 2, 3, gfx_rgb(0x52, 0x52, 0x52));
        gfx_fill(sx + 1, hy + 1, 3, slot - 2, gfx_rgb(0x52, 0x52, 0x52));
        gfx_fill(sx + 1, hy + slot - 4, slot - 2, 3, gfx_rgb(0xB4, 0xB4, 0xB4));
        gfx_fill(sx + slot - 4, hy + 1, 3, slot - 2, gfx_rgb(0xB4, 0xB4, 0xB4));
        int id = g_inv.hotbar[i];
        if (id > 0) wincraft_draw_item_icon(id, sx + 6, hy + 6, slot - 12);
        int cnt = id > 0 ? g_inv.count(id) : 0;
        if (cnt > 1) {
            char num[8]; int n = 0; int v = cnt; char t[8]; int tn = 0;
            while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
            while (tn > 0) num[n++] = t[--tn];
            num[n] = 0;
            int nw = wct_tw(num);
            wct(sx + slot - nw - 5, hy + slot - 17, num, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
        if (i == g_inv.sel) {
            /* white frame on the selected slot */
            gfx_frame(sx - 3, hy - 3, slot + 6, slot + 6, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(sx - 2, hy - 2, slot + 4, slot + 4, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(sx - 1, hy - 1, slot + 2, slot + 2, gfx_rgb(0xFF, 0xFF, 0xFF));
            gfx_frame(sx, hy, slot, slot, gfx_rgb(0xD8, 0xD8, 0xD8));
        }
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
void wcui_draw_hud(int x, int y, int w, int h, int health, int hunger, int night, int show_cross)
{
    draw_hud(x, y, w, h, health, hunger, night);
    if (show_cross) {
        int cx = x + w / 2, cy = y + h / 2;
        gfx_fill(cx - 8, cy - 1, 16, 2, gfx_rgb(0xE8, 0xE8, 0xE8));
        gfx_fill(cx - 1, cy - 8, 2, 16, gfx_rgb(0xE8, 0xE8, 0xE8));
        gfx_fill(cx - 7, cy - 1, 14, 1, gfx_rgb(0x20, 0x20, 0x20));
        gfx_fill(cx - 1, cy - 7, 1, 14, gfx_rgb(0x20, 0x20, 0x20));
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
        int bw = 300, bh = 44, gap = 12;
        int bx = x + (w - bw) / 2;
        int by = y + h / 2 + 10;
        for (int i = 0; i < 3; i++)
            if (hit(mx, my, bx, by + i * (bh + gap), bw, bh))
                return i == 0 ? WC_ACT_TITLE_SOLO : (i == 1 ? WC_ACT_TITLE_OPTIONS : WC_ACT_TITLE_QUIT);
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_OPTIONS) {
        int pw = w - 120; if (pw > 520) pw = 520; if (pw < 300) pw = w - 20;
        int ph = h - 100; if (ph > 380) ph = 380; if (ph < 240) ph = h - 20;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        int row = py + 52, rh = 40;
        for (int i = 0; i < 4; i++) {
            int yy = row + i * rh;
            int bx = px + pw - 200;
            if (i == 2) {
                if (hit(mx, my, bx + 40, yy, 120, 30)) return WC_ACT_OPT_SOUND;
            } else {
                if (hit(mx, my, bx, yy, 34, 30)) {
                    if (i == 0) { if (g_opt.render_distance > 16) g_opt.render_distance -= 8; return WC_ACT_OPT_DIST_DEC; }
                    if (i == 1) { if (g_opt.sensitivity > 1) g_opt.sensitivity--; return WC_ACT_OPT_SENS_DEC; }
                    if (i == 3) { if (g_opt.fov > 60) g_opt.fov -= 5; return WC_ACT_OPT_FOV_DEC; }
                }
                if (hit(mx, my, bx + 122, yy, 34, 30)) {
                    if (i == 0) { if (g_opt.render_distance < 48) g_opt.render_distance += 8; return WC_ACT_OPT_DIST_INC; }
                    if (i == 1) { if (g_opt.sensitivity < 10) g_opt.sensitivity++; return WC_ACT_OPT_SENS_INC; }
                    if (i == 3) { if (g_opt.fov < 90) g_opt.fov += 5; return WC_ACT_OPT_FOV_INC; }
                }
            }
        }
        int bw = 180, bh = 36;
        int bx = px + (pw - bw) / 2, by = py + ph - 48;
        if (hit(mx, my, bx, by, bw, bh)) return WC_ACT_OPT_BACK;
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_PAUSE) {
        int bw = 300, bh = 40, gap = 10;
        int by = y + (h - (4 * bh + 3 * gap)) / 2 + 10;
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
        int bw = 260, bh = 40, gap = 12;
        int bx = x + (w - bw) / 2, by = y + h / 2 - 20;
        if (hit(mx, my, bx, by, bw, bh)) return WC_ACT_DEAD_RESPAWN;
        if (hit(mx, my, bx, by + bh + gap, bw, bh)) return WC_ACT_DEAD_TITLE;
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_INV) {
        int pw = w - 80; if (pw > 620) pw = 620; if (pw < 360) pw = w - 20;
        int ph = h - 70; if (ph > 440) ph = 440; if (ph < 280) ph = h - 20;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        int gx = px + 24, gy = py + 54 + 10, cell = 46, gap = 4;
        for (int i = 0; i < 20; i++) {
            int id = g_inv.owned_nth(i);
            int cx = gx + (i % 5) * (cell + gap);
            int cy = gy + (i / 5) * (cell + gap);
            if (id > 0 && hit(mx, my, cx, cy, cell, cell)) {
                g_act_arg = id;
                return WC_ACT_INV_ITEM;
            }
        }
        int rx = px + 24 + 5 * (cell + gap) + 8 + 14;
        int rw = px + pw - 20 - rx;
        if (rw > 180) {
            int row = 0;
            for (int i = 0; i < g_craft.n; i++) {
                if (g_craft.r[i].table_only) continue;
                int yy = gy + 8 + row * 28;
                if (hit(mx, my, rx, yy, rw, 26)) {
                    g_act_arg = i;
                    return WC_ACT_CRAFT_RECIPE;
                }
                row++;
            }
        }
        int hb = py + ph - 62 + 8;
        for (int i = 0; i < WC_HOTBAR_N; i++) {
            int cx = gx + i * 46;
            if (hit(mx, my, cx, hb, 44, 44)) { g_act_arg = i; return WC_ACT_HOTBAR; }
        }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_CRAFT) {
        int pw = w - 80; if (pw > 560) pw = 560; if (pw < 360) pw = w - 20;
        int ph = h - 70; if (ph > 440) ph = 440; if (ph < 280) ph = h - 20;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        for (int i = 0; i < g_craft.n; i++) {
            int yy = py + 58 + i * 28;
            if (hit(mx, my, px + 24, yy, pw - 48, 26)) { g_act_arg = i; return WC_ACT_CRAFT_RECIPE; }
        }
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_CHEST) {
        int pw = w - 80; if (pw > 560) pw = 560; if (pw < 380) pw = w - 20;
        int ph = h - 80; if (ph > 420) ph = 420; if (ph < 280) ph = h - 20;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        int colw = (pw - 56) / 2;
        int gx = px + 20, gy = py + 64 + 8;
        for (int pass = 0; pass < 2; pass++) {
            int bx = pass ? gx + colw + 16 : gx;
            for (int i = 0; i < 12; i++) {
                int id = 0;
                if (!pass) {
                    int k = i;
                    for (int t = 1; t < WC_ITEM_COUNT; t++)
                        if (g_chest.count(t) > 0) { if (k == 0) { id = t; break; } k--; }
                } else id = g_inv.owned_nth(i);
                int cx = bx + (i % 4) * 48;
                int cy = gy + (i / 4) * 48;
                if (id > 0 && hit(mx, my, cx, cy, 44, 44)) {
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
        int pw = w - 80; if (pw > 560) pw = 560; if (pw < 380) pw = w - 20;
        int ph = h - 80; if (ph > 420) ph = 420; if (ph < 280) ph = h - 20;
        int px = x + (w - pw) / 2, py = y + (h - ph) / 2;
        int colw = (pw - 56) / 2;
        int gx = px + 20, gy = py + 64;
        int bx = gx + colw + 16;
        for (int i = 0; i < 15; i++) {
            int id = g_inv.owned_nth(i);
            if (id <= 0) continue;
            int cxx = bx + (i % 5) * 48, cyy = gy + 8 + (i / 5) * 48;
            if (!hit(mx, my, cxx, cyy, 44, 44)) continue;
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

} /* extern "C" */
