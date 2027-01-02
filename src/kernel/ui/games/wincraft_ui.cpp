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
#include "wcgui_data.h"

extern "C" {
uint32_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);
uint32_t gfx_read_pixel(int x, int y);
void gfx_fill(int x, int y, int w, int h, uint32_t rgb);
void gfx_blit_surface(const uint32_t *src, int x, int y, int w, int h, int stride);
void gfx_blit_surface_key(const uint32_t *src, int x, int y, int w, int h, int stride);
void gfx_frame(int x, int y, int w, int h, uint32_t rgb);
void gfx_round_rect(int x, int y, int w, int h, int r, uint32_t rgb);
void gfx_blend_rect(int x, int y, int w, int h, uint32_t rgb, int alpha);
void gfx_text(int x, int y, const char *s, uint32_t rgb, int scale);
int  gfx_text_width(const char *s, int scale);
void wincraft_draw_item_icon(int item, int x, int y, int sz);
void wincraft_draw_title_bg(int x, int y, int w, int h);
void wincraft_draw_gui_bg(int x, int y, int w, int h);
void wincraft_draw_logo(int cx, int top, int lw);
int  wincraft_logo_h(int lw);
void wincraft_log(const char *msg);
/* lot 0.1.801: world list and world name entry (wincraft.c) */
int  wc_world_count(void);
const char *wc_world_name_at(int i);
const char *wc_world_edit_name(void);
const char *wc_world_edit_seed(void);
int  wc_world_edit_focus(void);
void wc_world_edit_focus_set(int f);
}

using namespace wc;

/* ---- pixel font (tools/assets/mkwcfont.py, glyphs from resources/fonts/Minecraft.otf) --
 * The font's native grid is 16 px: one glyph pixel is one screen pixel at
 * the normal GUI scale (1x) and an N x N square at N x, never a filtered
 * pixel. Text is crisp at the native size instead of the crushed 8 px
 * rasterisation that made letters run into each other. */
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

/* Glyph pixels are 16-column bit rows (bit 31 = leftmost), row r = line row r. */
static void wct_px(int x, int y, const char *s, uint32_t rgb, int sc)
{
    int pen = x;
    for (; *s;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&s));
        if (!g) continue;
        for (int r = 0; r < WC_FONT_ROWS; r++) {
            uint32_t bits = g->rows[r];
            if (!bits) continue;
            int c = 0;
            while (c < 20) {
                while (c < 20 && !(bits & (0x80000000u >> c))) c++;
                int c0 = c;
                while (c < 20 && (bits & (0x80000000u >> c))) c++;
                if (c > c0)
                    gfx_fill(pen + (g->xoff + c0) * sc, y + r * sc, (c - c0) * sc, sc, rgb);
            }
        }
        pen += g->adv * sc;
    }
}

static int wct_cnt_w(const char *s)
{
    int pen = 0;
    for (const char *p = s; *p;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&p));
        if (g) pen += g->adv;
    }
    return pen ? pen - 1 : 0;
}

static void wct_cnt_px(int x, int y, const char *s, uint32_t rgb)
{
    wct_px(x, y, s, rgb, 1);
}

static void wct_cnt(int x, int y, const char *s, uint32_t rgb)
{
    wct_cnt_px(x + 1, y + 1, s, wct_shadow(rgb));
    wct_cnt_px(x, y, s, rgb);
}

/* UI text: native 16 px grid at 1x (19 px line), dark drop shadow 1 px */
static void wct(int x, int y, const char *s, uint32_t rgb)
{
    wct_px(x + 1, y + 1, s, wct_shadow(rgb), 1);
    wct_px(x, y, s, rgb, 1);
}

static int wct_tw(const char *s) { return wct_w(s, 1); }

/* headings: native grid at 2x (38 px line) */
static void wct_big(int x, int y, const char *s, uint32_t rgb)
{
    wct_px(x + 2, y + 2, s, wct_shadow(rgb), 2);
    wct_px(x, y, s, rgb, 2);
}

static int wct_bigw(const char *s) { return wct_w(s, 2); }

/* single line cut to maxw pixels with "..." */
static void wct_ell(int x, int y, const char *s, int maxw, uint32_t rgb)
{
    char b[96]; int n = 0;
    int pen = 0;
    for (; *s && n < 87;) {
        const char *q = s;
        const struct wc_glyph *g = wct_glyph(wct_next(&s));
        int adv = g ? g->adv : 0;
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
    /* lot 0.1.669: slabs, stairs, bed, doors and planks per wood, buckets */
    if (id >= WC_B_SLAB_BASE && id < WC_B_SLAB_END) {
        static const char *const sn[8] = { "Dalle en pierre", "Dalle en cobblestone", "Dalle en grès",
            "Dalle en briques", "Dalle en chêne", "Dalle en bouleau", "Dalle en sapin", "Dalle en acacia" };
        return sn[(id - WC_B_SLAB_BASE) / 2];
    }
    if (id >= WC_B_STAIRS_BASE && id < WC_B_STAIRS_END) {
        static const char *const sn[7] = { "Escalier en pierre", "Escalier en cobblestone", "Escalier en briques",
            "Escalier en chêne", "Escalier en bouleau", "Escalier en sapin", "Escalier en acacia" };
        return sn[(id - WC_B_STAIRS_BASE) / 8];
    }
    if (id >= WC_B_BED_BASE && id < WC_B_BED_END) return "Lit";
    if (id == WC_B_FARMLAND) return "Terre labourée";
    if (id >= WC_B_WHEAT_0 && id <= WC_B_WHEAT_3) return "Blé";
    if (id == WC_B_OBSIDIAN) return "Obsidienne";
    if (id == WC_B_NETHERRACK) return "Netherrack";
    if (id == WC_B_SOUL_SAND) return "Sable des âmes";
    if (id == WC_B_GLOWSTONE) return "Glowstone";
    if (id == WC_B_NETHER_QUARTZ_ORE) return "Minerai de quartz du Nether";
    if (id == WC_B_NETHER_PORTAL) return "Portail du Nether";
    if (id == WC_B_NETHER_BRICKS) return "Briques du Nether";
    if (id == WC_B_NETHER_BRICK_FENCE) return "Barrière en briques du Nether";
    if (id >= WC_B_IRON_DOOR && id <= WC_B_IRON_DOOR_UP_OPEN) return "Porte en fer";
    if (id == WC_B_REDSTONE_TORCH || id == WC_B_REDSTONE_TORCH_OFF) return "Torche de redstone";
    if (id == WC_B_LEVER_OFF || id == WC_B_LEVER_ON) return "Levier";
    if (id >= WC_B_BIRCH_DOOR && id <= WC_B_SPRUCE_DOOR_UP_OPEN)
        return id < WC_B_SPRUCE_DOOR ? "Porte en bouleau" : "Porte en sapin";
    if (id >= WC_B_ACACIA_DOOR && id <= WC_B_ACACIA_DOOR_UP_OPEN) return "Porte en acacia";
    switch (id) {
    case WC_B_PLANKS_BIRCH: return "Planches de bouleau";
    case WC_B_PLANKS_SPRUCE: return "Planches de sapin";
    case WC_B_PLANKS_ACACIA: return "Planches d'acacia";
    case WC_I_BUCKET: return "Seau";
    case WC_I_WATER_BUCKET: return "Seau d'eau";
    case WC_I_LAVA_BUCKET: return "Seau de lave";
    case WC_I_FLINT: return "Silex";
    case WC_I_FLINT_AND_STEEL: return "Briquet";
    case WC_I_QUARTZ: return "Quartz du Nether";
    case WC_I_BOW: return "Arc";
    case WC_I_ARROW: return "Flèche";
    case WC_I_STRING: return "Ficelle";
    case WC_I_FEATHER: return "Plume";
    case WC_I_LEATHER: return "Cuir";
    case WC_I_SHEARS: return "Cisailles";
    case WC_I_BLAZE_ROD: return "Bâton de Blaze";
    case WC_I_BLAZE_POWDER: return "Poudre de Blaze";
    case WC_I_LAPIS: return "Lapis-lazuli";
    case WC_I_BOOK: return "Livre";
    case WC_I_SHIELD: return "Bouclier";
    case WC_I_LEATHER_HELMET: return "Casque en cuir";
    case WC_I_LEATHER_CHESTPLATE: return "Tunique en cuir";
    case WC_I_LEATHER_LEGGINGS: return "Pantalon en cuir";
    case WC_I_LEATHER_BOOTS: return "Bottes en cuir";
    case WC_I_IRON_HELMET: return "Casque en fer";
    case WC_I_IRON_CHESTPLATE: return "Plastron en fer";
    case WC_I_IRON_LEGGINGS: return "Jambières en fer";
    case WC_I_IRON_BOOTS: return "Bottes en fer";
    case WC_I_DIAMOND_HELMET: return "Casque en diamant";
    case WC_I_DIAMOND_CHESTPLATE: return "Plastron en diamant";
    case WC_I_DIAMOND_LEGGINGS: return "Jambières en diamant";
    case WC_I_DIAMOND_BOOTS: return "Bottes en diamant";
    /* lot 0.1.963: gold armor and the dungeon monster spawner */
    case WC_I_GOLD_HELMET: return "Casque en or";
    case WC_I_GOLD_CHESTPLATE: return "Plastron en or";
    case WC_I_GOLD_LEGGINGS: return "Jambières en or";
    case WC_I_GOLD_BOOTS: return "Bottes en or";
    case WC_B_SPAWNER: return "Spawner de monstres";
    case WC_B_ENCHANTING_TABLE: return "Table d'enchantement";
    case WC_B_LAPIS_ORE: return "Minerai de lapis";
    case WC_B_NETHER_WART: return "Verrue du Nether";
    case WC_I_NETHER_WART: return "Verrue du Nether";
    case WC_B_BREWING_STAND: return "Alambic";
    case WC_I_GLASS_BOTTLE: return "Fiole en verre";
    case WC_I_POTION_WATER: return "Potion d'eau";
    case WC_I_POTION_AWKWARD: return "Potion étrange";
    case WC_I_POTION_HEALING: return "Potion de soin";
    case WC_I_POTION_STRENGTH: return "Potion de force";
    case WC_I_POTION_STRENGTH_LONG: return "Potion de force allongée";
    case WC_I_POTION_SPEED: return "Potion de vitesse";
    case WC_I_POTION_SPEED_LONG: return "Potion de vitesse allongée";
    case WC_I_SUGAR: return "Sucre";
    case WC_I_GHAST_TEAR: return "Larme de Ghast";
    case WC_I_REDSTONE_DUST: return "Poudre de redstone";
    case WC_I_EMERALD: return "Émeraude";
    /* lot 0.1.951: village chest loot and hostile mob drops */
    case WC_I_APPLE: return "Pomme";
    case WC_I_CARROT: return "Carotte";
    case WC_I_POTATO: return "Pomme de terre";
    case WC_I_ROTTEN_FLESH: return "Chair pourrie";
    case WC_I_BONE: return "Os";
    case WC_I_GUNPOWDER: return "Poudre à canon";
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
    case WC_I_STONE_PICKAXE: return "Pioche en pierre";
    case WC_I_IRON_PICKAXE: return "Pioche en fer";
    case WC_I_DIAMOND_PICKAXE: return "Pioche en diamant";
    case WC_I_DIAMOND: return "Diamant";
    case WC_I_WOOD_SWORD: return "Épée en bois"; case WC_I_BREAD: return "Pain";
    case WC_I_GOLD_PICKAXE: return "Pioche en or";
    case WC_I_STONE_SWORD: return "Épée en pierre";
    case WC_I_IRON_SWORD: return "Épée en fer";
    case WC_I_GOLD_SWORD: return "Épée en or";
    case WC_I_DIAMOND_SWORD: return "Épée en diamant";
    case WC_I_WOOD_AXE: return "Hache en bois";
    case WC_I_STONE_AXE: return "Hache en pierre";
    case WC_I_IRON_AXE: return "Hache en fer";
    case WC_I_GOLD_AXE: return "Hache en or";
    case WC_I_DIAMOND_AXE: return "Hache en diamant";
    case WC_I_WOOD_SHOVEL: return "Pelle en bois";
    case WC_I_STONE_SHOVEL: return "Pelle en pierre";
    case WC_I_IRON_SHOVEL: return "Pelle en fer";
    case WC_I_GOLD_SHOVEL: return "Pelle en or";
    case WC_I_DIAMOND_SHOVEL: return "Pelle en diamant";
    case WC_I_WOOD_HOE: return "Houe en bois";
    case WC_I_STONE_HOE: return "Houe en pierre";
    case WC_I_IRON_HOE: return "Houe en fer";
    case WC_I_GOLD_HOE: return "Houe en or";
    case WC_I_DIAMOND_HOE: return "Houe en diamant";
    case WC_I_WHEAT: return "Blé";
    case WC_I_WHEAT_SEEDS: return "Graines de blé";
    case WC_I_RAW_BEEF: return "Bœuf cru";
    case WC_I_COOKED_BEEF: return "Steak";
    case WC_I_RAW_PORK: return "Porc cru";
    case WC_I_COOKED_PORK: return "Porc cuit";
    case WC_I_RAW_CHICKEN: return "Poulet cru";
    case WC_I_COOKED_CHICKEN: return "Poulet cuit";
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

/* Minecraft screen veil: a vertical gradient, 0xC0 alpha at the top to 0xD0
 * at the bottom over colour 0x101010, laid over the world (container screens,
 * pause, options from the pause) or over the dirt backdrop (options from the
 * title). One blend per row, exact integers, no dithering. */
static void veil_v(int x, int y, int w, int h, uint32_t rgb, int a_top, int a_bot)
{
    if (w <= 0 || h <= 0) return;
    for (int row = 0; row < h; row++) {
        int a = a_top + (a_bot - a_top) * row / (h > 1 ? h - 1 : 1);
        gfx_blend_rect(x, y + row, w, 1, rgb, a);
    }
}

/* ---- real GUI images (tools/assets/mkwcgui.py, Rosources CC0 1.0) -------
 * One texture texel is a 2x2 px square (GUI scale 2), like the HUD icons.
 * Table pixels are 0xAARRGGBB, 0 = transparent. */
static uint32_t img_rgb(uint32_t v)
{
    return gfx_rgb((uint8_t)((v >> 16) & 255), (uint8_t)((v >> 8) & 255), (uint8_t)(v & 255));
}

static int img_alpha(uint32_t v) { return (int)((v >> 24) & 255); }

/* Opaque image (alpha < 128 = transparent) at whole scale: one gfx_fill per
 * horizontal run of one colour, never filtered. clip_w limits the number of
 * source texels drawn (used to clip the furnace arrow to its progress). */
static void img_opaque(const uint32_t *src, int sw, int sh, int x, int y, int sc, int clip_w)
{
    if (clip_w > sw) clip_w = sw;
    for (int r = 0; r < sh; r++) {
        int c = 0;
        while (c < clip_w) {
            uint32_t v = src[r * sw + c];
            if (!v || img_alpha(v) < 128) { c++; continue; }
            int c2 = c + 1;
            while (c2 < clip_w) {
                uint32_t v2 = src[r * sw + c2];
                if (!v2 || img_alpha(v2) < 128 || (v2 & 0xFFFFFFu) != (v & 0xFFFFFFu)) break;
                c2++;
            }
            gfx_fill(x + c * sc, y + r * sc, (c2 - c) * sc, sc, img_rgb(v));
            c = c2;
        }
    }
}

/* Image with its own alpha: semi-transparent texels are blended. */
static void img_alpha(const uint32_t *src, int sw, int sh, int x, int y, int sc)
{
    for (int r = 0; r < sh; r++) {
        int c = 0;
        while (c < sw) {
            uint32_t v = src[r * sw + c];
            int a = img_alpha(v);
            int c2 = c + 1;
            while (c2 < sw && src[r * sw + c2] == v) c2++;
            if (a > 0) gfx_blend_rect(x + c * sc, y + r * sc, (c2 - c) * sc, sc, img_rgb(v), a);
            c = c2;
        }
    }
}

/* Real 200x20 button from gui/widgets.png at 2x (40 px high): the 8 left and
 * 8 right gui px are copied texel for texel, the middle is stretched, so the
 * 1-texel bevel stays sharp at 400x40, 140x40 and 40x40. The normal face is
 * row 66, the hovered blue face row 86. */
static void button(int x, int y, int w, int h, const char *label, int hot)
{
    (void)h;
    if (w < 32) w = 32;
    if (w > 400) w = 400;
    const uint32_t *src = wcgui_button[hot ? WCGUI_BTN_HOVER : WCGUI_BTN_NORMAL];
    static uint32_t cache[400 * 40];
    int dt = w / 2, mid = dt - 16, smid = WCGUI_BTN_W - 16;
    for (int r = 0; r < WCGUI_BTN_H; r++) {
        for (int c = 0; c < dt; c++) {
            int sc;
            if (c < 8) sc = c;
            else if (c >= dt - 8) sc = WCGUI_BTN_W - (dt - c);
            else sc = 8 + ((mid > 0 ? (c - 8) * smid / mid : 0));
            if (sc >= WCGUI_BTN_W) sc = WCGUI_BTN_W - 1;
            uint32_t col = img_rgb(src[r * WCGUI_BTN_W + sc]);
            cache[(r * 2) * w + c * 2] = col;
            cache[(r * 2) * w + c * 2 + 1] = col;
            cache[(r * 2 + 1) * w + c * 2] = col;
            cache[(r * 2 + 1) * w + c * 2 + 1] = col;
        }
    }
    gfx_blit_surface(cache, x, y, w, 40, w);
    int tw = wct_tw(label);
    wct(x + (w - tw) / 2, y + (40 - 18) / 2, label, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* ---- slot content ------------------------------------------------------ */
static void item_cell(int x, int y, int sz, int id, int count)
{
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
 * font pixel drawn 1:1, dark drop shadow first */
static void wct_rot(const char *s, int cx, int cy, uint32_t rgb)
{
    enum { RBW = 200, RBH = WC_FONT_ROWS };
    uint8_t bits[RBH * RBW];
    int tw = wct_w(s, 1);
    if (tw > RBW - 1) tw = RBW - 1;
    for (int i = 0; i < RBH * RBW; i++) bits[i] = 0;
    int pen = 0;
    for (const char *p = s; *p;) {
        const struct wc_glyph *g = wct_glyph(wct_next(&p));
        if (!g) continue;
        for (int r = 0; r < RBH; r++) {
            uint32_t b = g->rows[r];
            for (int c = 0; c < 16; c++) {
                int px = pen + g->xoff + c;
                if ((b & (0x80000000u >> c)) && px >= 0 && px < RBW) bits[r * RBW + px] = 1;
            }
        }
        pen += g->adv;
    }
    const int CO = 61637, SI = 22413;          /* cos 20, sin 20 in Q16 */
    int ex = tw / 2 + 16, ey = 52;
    for (int pass = 0; pass < 2; pass++) {
        int ox = pass ? 0 : 2, oy = pass ? 0 : 2;
        uint32_t col = pass ? rgb : wct_shadow(rgb);
        for (int dy = -ey; dy <= ey; dy++)
            for (int dx = -ex; dx <= ex; dx++) {
                int sx = ((dx * CO - dy * SI) >> 16) + tw / 2;
                int sy = ((dx * SI + dy * CO) >> 16) + 6;
                if (sx < 0 || sx >= RBW || sy < 0 || sy >= RBH) continue;
                if (!bits[sy * RBW + sx]) continue;
                gfx_fill(cx + dx + ox, cy + dy + oy, 1, 1, col);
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
    /* lot 0.1.807: real Minecraft title order. "Multijoueur" opens the saved
     * world list (the name + seed form); the panorama scrolls behind. */
    const char *labels[4] = { "Solo", "Multijoueur", "Options", "Quitter" };
    for (int i = 0; i < 4; i++) {
        int yy = by + i * (bh + gap);
        button(bx, yy, bw, bh, labels[i], hit(g_mx, g_my, bx, yy, bw, bh));
    }
    const char *foot = "ZQSD : bouger  Espace : sauter  Maj : courir  Clic G : casser  Clic D : placer";
    wct(x + (w - wct_tw(foot)) / 2, y + h - 56, foot, gfx_rgb(0xE0, 0xE0, 0xE0));
    wct(x + 10, y + h - 26, "WinCraft " WC_VERSION, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* ---- world selection (lot 0.1.801) ------------------------------------ */
/* "Mondes": the saved worlds listed with a Supprimer button each, a name field
 * for a new world and the Creer button, Retour at the bottom. Same 400x40
 * buttons as the other menus; the typed name goes into the field. */
static void draw_worlds(int x, int y, int w, int h)
{
    wincraft_draw_title_bg(x, y, w, h);
    veil_v(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10), 150, 190);
    const char *title = "Mondes";
    wct_big(x + (w - wct_bigw(title)) / 2, y + 24, title, gfx_rgb(0xFF, 0xFF, 0xFF));
    int n = wc_world_count();
    int bw = 400, dbw = 140, gap = 8, bh = 40, pitch = 52;
    int total = bw + gap + dbw;
    int bx = x + (w - total) / 2;
    int by = y + 110;
    int maxn = 5;
    if (n > maxn) n = maxn;
    for (int i = 0; i < n; i++) {
        int yy = by + i * pitch;
        button(bx, yy, bw, bh, wc_world_name_at(i), hit(g_mx, g_my, bx, yy, bw, bh));
        button(bx + bw + gap, yy, dbw, bh, "Supprimer", hit(g_mx, g_my, bx + bw + gap, yy, dbw, bh));
    }
    if (n == 0) {
        const char *empty = "Aucun monde sauvegardé";
        wct(x + (w - wct_tw(empty)) / 2, by + 8, empty, gfx_rgb(0xC0, 0xC0, 0xC0));
    }
    int ey = by + maxn * pitch + 14;
    int lx = x + (w - 600) / 2;
    int fx = lx + 188, fw = 260, fh = 40;
    /* lot 0.1.807: two fields, the world name then the seed. The focused
     * field has a white frame; an empty seed shows "Aléatoire". */
    wct(lx, ey + 11, "Nouveau monde :", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(fx, ey, fw, fh, gfx_rgb(0x20, 0x20, 0x20));
    gfx_frame(fx, ey, fw, fh, wc_world_edit_focus() == 0 ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0xA0, 0xA0, 0xA0));
    wct(fx + 10, ey + 11, wc_world_edit_name(), gfx_rgb(0xFF, 0xFF, 0xFF));
    int sy = ey + 50;
    wct(lx, sy + 11, "Graine :", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_fill(fx, sy, fw, fh, gfx_rgb(0x20, 0x20, 0x20));
    gfx_frame(fx, sy, fw, fh, wc_world_edit_focus() == 1 ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0xA0, 0xA0, 0xA0));
    if (wc_world_edit_seed()[0]) wct(fx + 10, sy + 11, wc_world_edit_seed(), gfx_rgb(0xFF, 0xFF, 0xFF));
    else wct(fx + 10, sy + 11, "Aléatoire", gfx_rgb(0x80, 0x80, 0x80));
    button(fx + fw + 12, sy, 140, 40, "Créer", hit(g_mx, g_my, fx + fw + 12, sy, 140, 40));
    int rx = x + (w - 400) / 2, ry = y + h - 96;
    button(rx, ry, 400, 40, "Retour", hit(g_mx, g_my, rx, ry, 400, 40));
}

/* ---- options ----------------------------------------------------------- */
/* rows at y+100 + i*54: label left, [-] 40x40, value, [+] 40x40 (sound is a
 * single 140x40 toggle); Retour 400x40 at y+h-147 */
static void draw_options(int x, int y, int w, int h)
{
    if (g_return_screen == WC_SC_TITLE) {
        /* outside a world: the real dirt tile of the pack, then the veil */
        wincraft_draw_gui_bg(x, y, w, h);
        veil_v(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10), 96, 150);
    } else {
        /* in a world: gradient veil over the rendered frame */
        veil_v(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10), 192, 208);
    }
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
    veil_v(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10), 192, 208);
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
    veil_v(x, y, w, h, gfx_rgb(0x60, 0x10, 0x10), 150, 200);
    const char *title = "VOUS ÊTES MORT";
    wct_big(x + (w - wct_bigw(title)) / 2, y + h / 2 - 110, title, gfx_rgb(0xFF, 0x55, 0x55));
    int bw = 400, bh = 40, gap = 8;
    int bx = x + (w - bw) / 2, by = y + h / 2 - 30;
    button(bx, by, bw, bh, "Réapparaître", hit(g_mx, g_my, bx, by, bw, bh));
    button(bx, by + bh + gap, bw, bh, "Retour au titre", hit(g_mx, g_my, bx, by + bh + gap, bw, bh));
}

/* lot 0.1.807: the end-of-level screen is removed (no levels: the game is
 * one endless world by seed, as in Minecraft). */

/* ---- recipe rows (36 px pitch, 32 px icon at exact 2x) ----------------- */
/* ---- container screens: real slots, cursor stack, drag and drop -------- */
enum { SK_INV = 0, SK_GRID, SK_OUT, SK_CHEST, SK_FIN, SK_FFUEL, SK_FOUT, SK_ARMOR, SK_ENCH };
struct UiSlot { int kind, idx, x, y, sz; };
#define MAX_UI_SLOTS 64
static UiSlot g_slots[MAX_UI_SLOTS];
static int g_nslots;
static int g_grid_id[9], g_grid_n[9];
static int g_cur_id = 0, g_cur_n = 0;   /* stack held by the mouse */
static int g_cur_dur = 0;               /* durability of a durable item held by the mouse */
static int g_cur_ench = 0;              /* its enchant level (0 = none) */
static int g_xp_total = 0;              /* player experience points (lot 0.1.883) */
static int xp_level_of(int total) {
    int L = 0;
    while (L < 100 && total >= (L + 1) * (L + 1) + 6 * (L + 1)) L++;
    return L;
}
static int xp_level_start(int L) { return L * L + 6 * L; }
static int xp_fill_val(void) {
    int L = xp_level_of(g_xp_total);
    int start = xp_level_start(L), need = 2 * L + 7;
    int p = g_xp_total - start;
    if (p < 0) p = 0;
    return p * 182 / need;
}
/* lot 0.1.893: enchanting table. The item in the table slot is enchanted with
 * one of three offers; each offer is drawn from a hash of the world seed, the
 * table position, the item (id and current enchantments) and a roll counter,
 * so the same table, seed and item always give the same three offers. */
static void scat_num(char *dst, int cap, int *n, int v);
struct EnchOffer { int e; int lvl; int cost_levels; int cost_lapis; };
static int g_ench_item = 0, g_ench_n = 0, g_ench_dur = 0, g_ench_packed = 0;
static uint32_t g_ench_seed = 0;
static int g_ench_x = 0, g_ench_y = 0, g_ench_z = 0, g_ench_roll = 0;
static EnchOffer g_ench_offers[3];
static int g_ench_bought = 0;
static uint32_t ench_hash(uint32_t a)
{
    a ^= a >> 16; a *= 0x7feb352du;
    a ^= a >> 15; a *= 0x846ca68bu;
    a ^= a >> 16;
    return a;
}
static const char *const ench_roman[6] = { "", "I", "II", "III", "IV", "V" };
static void ench_recompute(void)
{
    for (int i = 0; i < 3; i++) { g_ench_offers[i].e = -1; g_ench_offers[i].lvl = 0;
        g_ench_offers[i].cost_levels = 0; g_ench_offers[i].cost_lapis = 0; }
    if (g_ench_item <= 0) return;
    int valid[WC_ENCH_N], nv = 0;
    for (int e = 0; e < WC_ENCH_N; e++) {
        const struct wc_ench_def *d = wc_ench_def_of(e);
        if (!wc_ench_accepts(g_ench_item, e)) continue;
        if (wc_ench_get(g_ench_packed, e) >= d->max_level) continue;
        valid[nv++] = e;
    }
    if (!nv) return;
    uint32_t base = g_ench_seed ^ (uint32_t)g_ench_x * 73856093u ^ (uint32_t)g_ench_y * 196613u ^
                    (uint32_t)g_ench_z * 83492791u ^ (uint32_t)g_ench_item * 2654435761u ^
                    (uint32_t)g_ench_packed * 977u ^ (uint32_t)g_ench_roll * 40503u;
    int used[3] = { -1, -1, -1 };
    for (int row = 0; row < 3; row++) {
        uint32_t h = ench_hash(base + (uint32_t)row * 7919u + 17u);
        int pick = (int)(h % (uint32_t)nv);
        for (int t = 0; t < nv; t++) {
            int e = valid[(pick + t) % nv], dup = 0;
            for (int r = 0; r < row; r++) if (used[r] == e) dup = 1;
            if (!dup || t == nv - 1) { pick = (pick + t) % nv; break; }
        }
        int e = valid[pick];
        const struct wc_ench_def *d = wc_ench_def_of(e);
        int cur = wc_ench_get(g_ench_packed, e);
        int span = d->max_level - cur;
        /* the three rows climb: row 0 offers a low level, row 2 up to max */
        int cap = span - (2 - row);
        if (cap < 1) cap = 1;
        if (cap > span) cap = span;
        uint32_t h2 = ench_hash(base + (uint32_t)row * 104729u + 31u);
        int add = 1 + (int)(h2 % (uint32_t)cap);
        int lvl = cur + add;
        if (lvl > d->max_level) lvl = d->max_level;
        EnchOffer *o = &g_ench_offers[row];
        o->e = e; o->lvl = lvl;
        o->cost_levels = 2 * lvl - 1;       /* same scale as lot 0.1.883 */
        o->cost_lapis = (lvl + 1) / 2;
        used[row] = e;
    }
}
extern "C" void wcui_enchant_open(unsigned seed, int x, int y, int z)
{
    g_ench_seed = seed; g_ench_x = x; g_ench_y = y; g_ench_z = z; g_ench_roll = 0;
    g_ench_bought = 0;
    ench_recompute();
}
extern "C" int wcui_enchant_offer(int row, int *e, int *lvl, int *cl, int *clap)
{
    if (row < 0 || row > 2 || g_ench_offers[row].e < 0) return 0;
    if (e) *e = g_ench_offers[row].e;
    if (lvl) *lvl = g_ench_offers[row].lvl;
    if (cl) *cl = g_ench_offers[row].cost_levels;
    if (clap) *clap = g_ench_offers[row].cost_lapis;
    return 1;
}
static void ench_log_buy(const EnchOffer *o)
{
    char b[160]; int k = 0;
    scat(b, sizeof b, &k, "enchant ");
    scat(b, sizeof b, &k, wc_ench_def_of(o->e)->name);
    scat(b, sizeof b, &k, " ");
    scat(b, sizeof b, &k, item_name(g_ench_item));
    scat(b, sizeof b, &k, " level="); scat_num(b, sizeof b, &k, o->lvl);
    scat(b, sizeof b, &k, " cost_levels="); scat_num(b, sizeof b, &k, o->cost_levels);
    scat(b, sizeof b, &k, " cost_lapis="); scat_num(b, sizeof b, &k, o->cost_lapis);
    scat(b, sizeof b, &k, " xp_level="); scat_num(b, sizeof b, &k, xp_level_of(g_xp_total));
    wincraft_log(b);
}
static int ench_try_buy(int row)
{
    if (!g_ench_item || row < 0 || row > 2) return 0;
    EnchOffer o = g_ench_offers[row];
    if (o.e < 0) return 0;
    int L = xp_level_of(g_xp_total);
    if (L < o.cost_levels) return 0;
    if (g_inv.count(WC_I_LAPIS) < o.cost_lapis) return 0;
    if (!g_inv.take(WC_I_LAPIS, o.cost_lapis)) return 0;
    g_xp_total = xp_level_start(L - o.cost_levels);
    g_ench_packed = wc_ench_set(g_ench_packed, o.e, o.lvl);
    g_ench_roll++;
    g_ench_bought = 1;
    ench_log_buy(&o);
    ench_recompute();
    return 1;
}
static void g_ench_offer_rect(int row, int px, int py, int *ox, int *oy, int *ow, int *oh)
{
    *ox = px + 92; *oy = py + 24 + row * 44; *ow = 244; *oh = 40;
}
static int g_drag_on = 0, g_drag_from = -1, g_drag_right = 0;
static int g_drag_moved = 0;   /* pointer seen over another slot with the button down */
static int g_px = 0, g_py = 0;          /* panel origin, filled by the layout */
static int g_kb = -1;                   /* slot under the keyboard cursor */

static void add_slot(int kind, int idx, int x, int y)
{
    if (g_nslots >= MAX_UI_SLOTS) return;
    UiSlot &s = g_slots[g_nslots++];
    s.kind = kind; s.idx = idx; s.x = x; s.y = y; s.sz = 36;
}

static int grid_size(void) { return g_screen == WC_SC_CRAFT ? 3 : 2; }

/* Lay the current container screen out as the real 176x166 gui panel at
 * scale 2 (352x332 px). The slot floors of the pack's panel images sit at
 * these gui coordinates; a cell starts one gui px before the floor so the
 * 16x16 item icon (drawn at cell+2) lands on the floor. */
static void add_cell(int kind, int idx, int px, int py, int fx, int fy)
{
    add_slot(kind, idx, px + (fx - 1) * 2, py + (fy - 1) * 2);
}

/* Output slot of crafting_table.png / furnace.png / inventory.png: the icon
 * is centred on the slot floor at (cx, cy) gui px. */
static void add_centered(int kind, int idx, int px, int py, int cx, int cy)
{
    add_slot(kind, idx, px + cx * 2 - 18, py + cy * 2 - 18);
}

static void container_layout(int x, int y, int w, int h)
{
    g_nslots = 0;
    /* slots are always stored in client-relative coordinates so hit tests
     * do not depend on where the last draw pass put the window */
    (void)x; (void)y;
    int px = (w - 352) / 2, py = (h - 332) / 2;
    if (px < 4) px = 4;
    if (py < 4) py = 4;
    g_px = px; g_py = py;
    int i;
    if (g_screen == WC_SC_INV || g_screen == WC_SC_CRAFT) {
        if (g_screen == WC_SC_INV) {
            /* inventory.png: 2x2 grid floors (98,18) (116,18) (98,36) (116,36),
             * output floor (154,28); armor slots at (8,8) (8,26) (8,44) (8,62) */
            for (i = 0; i < 4; i++)
                add_cell(SK_GRID, (i / 2) * 3 + (i % 2), px, py, 98 + (i % 2) * 18, 18 + (i / 2) * 18);
            add_centered(SK_OUT, 0, px, py, 162, 36);
            for (i = 0; i < 4; i++)
                add_cell(SK_ARMOR, i, px, py, 8, 8 + i * 18);
        } else {
            /* crafting_table.png: 3x3 grid floors (30,17) (48,17) (66,17)...,
             * output floor (120,31) 24x24 */
            for (i = 0; i < 9; i++)
                add_cell(SK_GRID, i, px, py, 30 + (i % 3) * 18, 17 + (i / 3) * 18);
            add_centered(SK_OUT, 0, px, py, 132, 43);
        }
    } else if (g_screen == WC_SC_CHEST) {
        /* generic_54.png chest rows: floors (8,18) (26,18)... */
        for (i = 0; i < 27; i++)
            add_cell(SK_CHEST, i, px, py, 8 + (i % 9) * 18, 18 + (i / 9) * 18);
    } else if (g_screen == WC_SC_FURNACE) {
        /* furnace.png: input (56,17), fuel (56,53), output (112,31) 24x24 */
        add_cell(SK_FIN, 0, px, py, 56, 17);
        add_cell(SK_FFUEL, 0, px, py, 56, 53);
        add_centered(SK_FOUT, 0, px, py, 124, 43);
    } else if (g_screen == WC_SC_ENCHANT) {
        /* Lot 0.1.893: the item slot sits at (12,32) gui, left of the three
         * offer buttons (their own hit test, see g_ench_offer_rect) */
        add_cell(SK_ENCH, 0, px, py, 14, 36);
    }
    /* player inventory and hotbar shared by all four panels: floors
     * (8,84)..(152,84), rows every 18, hotbar at y=142 */
    for (i = 0; i < 27; i++)
        add_cell(SK_INV, i, px, py, 8 + (i % 9) * 18, 84 + (i / 9) * 18);
    for (i = 0; i < 9; i++)
        add_cell(SK_INV, 27 + i, px, py, 8 + i * 18, 142);
}

static int slot_at(int mx, int my)
{
    for (int i = 0; i < g_nslots; i++)
        if (hit(mx, my, g_slots[i].x, g_slots[i].y, g_slots[i].sz, g_slots[i].sz)) return i;
    return -1;
}
static const UiSlot *slot_find(int kind, int idx)
{
    for (int i = 0; i < g_nslots; i++)
        if (g_slots[i].kind == kind && g_slots[i].idx == idx) return &g_slots[i];
    return 0;
}
static void slot_get(const UiSlot *s, int *id, int *n)
{
    *id = 0; *n = 0;
    if (!s) return;
    switch (s->kind) {
    case SK_INV: *id = g_inv.sid[s->idx]; *n = g_inv.sn[s->idx]; break;
    case SK_ARMOR: *id = g_inv.aid[s->idx]; *n = g_inv.aid[s->idx] > 0 ? 1 : 0; break;
    case SK_GRID: *id = g_grid_id[s->idx]; *n = g_grid_n[s->idx]; break;
    case SK_CHEST: *id = g_chest.sid[s->idx]; *n = g_chest.sn[s->idx]; break;
    case SK_FIN: *id = g_furnace.in_id; *n = g_furnace.in_n; break;
    case SK_FFUEL: *id = g_furnace.fuel > 0 ? WC_I_COAL : 0; *n = g_furnace.fuel > 0 ? 1 : 0; break;
    case SK_FOUT: *id = g_furnace.out_id; *n = g_furnace.out_n; break;
    case SK_ENCH: *id = g_ench_item; *n = g_ench_item > 0 ? g_ench_n : 0; break;
    default: break;
    }
}
static void slot_set(const UiSlot *s, int id, int n)
{
    if (!s) return;
    if (id <= 0 || n <= 0) { id = 0; n = 0; }
    switch (s->kind) {
    case SK_INV: {
        int old = g_inv.sid[s->idx], od = g_inv.sdur[s->idx], oe = g_inv.sench[s->idx];
        g_inv.sid[s->idx] = id; g_inv.sn[s->idx] = n;
        if (!is_durable(id)) { g_inv.sdur[s->idx] = 0; g_inv.sench[s->idx] = 0; }
        else if (id == old && od > 0) { g_inv.sdur[s->idx] = od; g_inv.sench[s->idx] = oe; }
        else {
            g_inv.sdur[s->idx] = g_cur_dur > 0 ? g_cur_dur : item_max_dur(id);
            g_inv.sench[s->idx] = g_cur_ench;
        }
        g_cur_dur = 0; g_cur_ench = 0;
        break;
    }
    case SK_ARMOR: {
        int ai = s->idx;
        if (ai < 0 || ai >= 4 || id <= 0 || n <= 0 || armor_slot_of(id) != ai) break;
        g_inv.aid[ai] = id; g_inv.adur[ai] = item_max_dur(id); g_inv.aench[ai] = 0;
        break;
    }
    case SK_GRID: g_grid_id[s->idx] = id; g_grid_n[s->idx] = n; break;
    case SK_CHEST: {
        /* lot 0.1.951: chest tools keep their durability (worn iron tools
         * from the village chest loot) */
        int old = g_chest.sid[s->idx], od = g_chest.sdur[s->idx];
        g_chest.sid[s->idx] = id; g_chest.sn[s->idx] = n;
        if (id <= 0) g_chest.sdur[s->idx] = 0;
        else if (!is_durable(id)) g_chest.sdur[s->idx] = 0;
        else if (id == old && od > 0) g_chest.sdur[s->idx] = od;
        else g_chest.sdur[s->idx] = g_cur_dur > 0 ? g_cur_dur : item_max_dur(id);
        g_cur_dur = 0;
        break;
    }
    case SK_FIN: g_furnace.in_id = id; g_furnace.in_n = n; break;
    case SK_FOUT: g_furnace.out_id = id; g_furnace.out_n = n; break;
    case SK_ENCH:
        g_ench_item = id; g_ench_n = id > 0 ? n : 0;
        if (id <= 0) { g_ench_dur = 0; g_ench_packed = 0; }
        ench_recompute();
        break;
    default: break;
    }
}
static void take_from_stack(int *idp, int *np, int right)
{
    if (*np <= 0 || *idp <= 0) return;
    int have = *np;
    int take = right ? (have + 1) / 2 : have;
    g_cur_id = *idp; g_cur_n = take;
    *np -= take;
    if (*np <= 0) { *np = 0; *idp = 0; }
}
static void put_one_or_all(int *id, int *n, int right)
{
    int want = right ? 1 : g_cur_n, cap = stack_max(g_cur_id);
    if (*id == 0 || *n <= 0) {
        int put = want > cap ? cap : want;
        *id = g_cur_id; *n = put;
        g_cur_n -= put;
    } else if (*id == g_cur_id) {
        int room = cap - *n;
        int put = want > room ? room : want;
        *n += put; g_cur_n -= put;
    } else {
        /* different item: swap the cursor stack with the slot stack */
        int sid = *id, sn = *n;
        if (*n > stack_max(sid) || *n < 0) sn = *n;
        *id = g_cur_id; *n = g_cur_n;
        g_cur_id = sid; g_cur_n = sn;
        return;
    }
    if (g_cur_n <= 0) { g_cur_n = 0; g_cur_id = 0; }
}

/* One click on a slot: returns 1 when the click crafted something. */
static int act_slot(const UiSlot *s, int right)
{
    if (!s) return 0;
    if (s->kind == SK_OUT) {
        int size = grid_size();
        int oid = 0, on = 0, ri = -1;
        if (!g_craft.match_grid(g_grid_id, g_grid_n, size, &oid, &on, &ri)) return 0;
        if (g_cur_id == 0) { g_cur_id = oid; g_cur_n = on; }
        else if (g_cur_id == oid && g_cur_n + on <= stack_max(oid)) g_cur_n += on;
        else return 0;
        g_craft.take_grid(g_grid_id, g_grid_n, size, ri, 0, 0);
        slog_item("crafted ", oid);
        return 1;
    }
    if (s->kind == SK_FFUEL) {
        if (g_cur_id == 0) return 0;   /* fuel slot only accepts coal */
        int put = right ? 1 : g_cur_n;
        int moved = g_furnace.add_fuel_items(g_cur_id, put);
        if (moved > 0) {
            slog_item("furnace fuel ", g_cur_id);
            g_cur_n -= moved;
            if (g_cur_n <= 0) { g_cur_n = 0; g_cur_id = 0; }
        }
        return 0;
    }
    if (s->kind == SK_FIN) {
        if (g_cur_id == 0) {
            if (g_furnace.in_n <= 0) return 0;
            take_from_stack(&g_furnace.in_id, &g_furnace.in_n, right);
            if (g_cur_id > 0) slog_item("picked ", g_cur_id);
            return 0;
        }
        if (g_furnace.in_n > 0 && g_furnace.in_id != g_cur_id) return 0;
        int put = right ? 1 : g_cur_n;
        int moved = g_furnace.deposit_stack(g_cur_id, put);
        if (moved > 0) {
            slog_item("furnace deposit ", g_cur_id);
            g_cur_n -= moved;
            if (g_cur_n <= 0) { g_cur_n = 0; g_cur_id = 0; }
        }
        return 0;
    }
    if (s->kind == SK_FOUT) {
        if (g_cur_id != 0 || g_furnace.out_n <= 0) return 0;
        take_from_stack(&g_furnace.out_id, &g_furnace.out_n, right);
        if (g_cur_id > 0) slog_item("furnace take ", g_cur_id);
        return 0;
    }
    if (s->kind == SK_ENCH) {
        /* the table slot accepts one enchantable item; click with an empty
         * hand takes it back with its durability and enchantments */
        if (g_cur_id == 0) {
            if (g_ench_item <= 0) return 0;
            g_cur_id = g_ench_item; g_cur_n = g_ench_n;
            g_cur_dur = g_ench_dur; g_cur_ench = g_ench_packed;
            g_ench_item = 0; g_ench_n = 0; g_ench_dur = 0; g_ench_packed = 0;
            g_ench_roll = 0; ench_recompute();
            slog_item("enchant table take ", g_cur_id);
            return 0;
        }
        if (!wc_ench_class(g_cur_id)) return 0;
        if (g_ench_item > 0) return 0;
        g_ench_item = g_cur_id; g_ench_n = g_cur_n;
        g_ench_dur = g_cur_dur > 0 ? g_cur_dur : item_max_dur(g_cur_id);
        g_ench_packed = wc_ench_valid_packed(g_cur_id, g_cur_ench);
        g_cur_id = 0; g_cur_n = 0; g_cur_dur = 0; g_cur_ench = 0;
        g_ench_roll = 0; ench_recompute();
        slog_item("enchant table put ", g_ench_item);
        return 0;
    }
    if (s->kind == SK_ARMOR) {
        /* armor slots only accept the matching piece; click with an empty
         * hand takes the worn piece back, a matching piece swaps */
        if (g_cur_id == 0) {
            if (g_inv.aid[s->idx] <= 0) return 0;
            g_cur_id = g_inv.aid[s->idx]; g_cur_n = 1;
            g_cur_dur = g_inv.adur[s->idx]; g_cur_ench = g_inv.aench[s->idx];
            g_inv.aid[s->idx] = 0; g_inv.adur[s->idx] = 0; g_inv.aench[s->idx] = 0;
            slog_item("armor off ", g_cur_id);
            return 0;
        }
        if (armor_slot_of(g_cur_id) != s->idx) return 0;
        int old = g_inv.aid[s->idx], od = g_inv.adur[s->idx], oe = g_inv.aench[s->idx];
        int put = g_cur_id;
        g_inv.aid[s->idx] = put;
        g_inv.adur[s->idx] = g_cur_dur > 0 ? g_cur_dur : item_max_dur(put);
        g_inv.aench[s->idx] = g_cur_ench;
        if (old > 0) { g_cur_id = old; g_cur_n = 1; g_cur_dur = od; g_cur_ench = oe; }
        else { g_cur_id = 0; g_cur_n = 0; g_cur_dur = 0; g_cur_ench = 0; }
        slog_item("armor on ", put);
        return 0;
    }
    int id, n;
    slot_get(s, &id, &n);
    if (g_cur_id == 0) {
        if (id <= 0 || n <= 0) return 0;
        g_cur_dur = (s->kind == SK_INV && is_durable(id)) ? g_inv.sdur[s->idx] :
                    (s->kind == SK_CHEST && is_durable(id)) ? g_chest.sdur[s->idx] : 0;
        g_cur_ench = (s->kind == SK_INV) ? g_inv.sench[s->idx] : 0;
        take_from_stack(&id, &n, right);
        slot_set(s, id, n);
        if (s->kind == SK_CHEST) slog_item("chest withdraw ", g_cur_id);
        else if (g_cur_id > 0) slog_item("picked ", g_cur_id);
        return 0;
    }
    /* cursor holds a stack: place it, merge it or swap */
    put_one_or_all(&id, &n, right);
    slot_set(s, id, n);
    if (s->kind == SK_CHEST && id > 0) slog_item("chest deposit ", id);
    return 0;
}

static const char *slot_kind_name(int kind)
{
    switch (kind) {
    case SK_INV: return "inv";
    case SK_GRID: return "grid";
    case SK_OUT: return "out";
    case SK_CHEST: return "chest";
    case SK_FIN: return "fin";
    case SK_FFUEL: return "ffuel";
    case SK_FOUT: return "fout";
    case SK_ARMOR: return "armor";
    case SK_ENCH: return "ench";
    default: return "slot";
    }
}

static void scat_num(char *dst, int cap, int *n, int v)
{
    char num[12]; int tn = 0;
    if (v < 0) v = 0;
    do { num[tn++] = (char)('0' + v % 10); v /= 10; } while (v > 0);
    while (tn > 0 && *n < cap - 1) dst[(*n)++] = num[--tn];
    if (dst) dst[*n] = 0;
}

static void slog_key_slot(void)
{
    if (g_kb < 0 || g_kb >= g_nslots) return;
    const UiSlot *s = &g_slots[g_kb];
    int id, n;
    slot_get(s, &id, &n);
    char b[96]; int k = 0;
    scat(b, sizeof b, &k, "key slot ");
    scat(b, sizeof b, &k, slot_kind_name(s->kind));
    scat(b, sizeof b, &k, " ");
    scat_num(b, sizeof b, &k, s->idx);
    scat(b, sizeof b, &k, " n=");
    scat_num(b, sizeof b, &k, n);
    scat(b, sizeof b, &k, " ");
    scat(b, sizeof b, &k, id > 0 ? item_name(id) : "-");
    wincraft_log(b);
}

static void draw_slot_cell(const UiSlot *s, int id, int n, int selected)
{
    if (!s) return;
    int hov = hit(g_mx, g_my, s->x, s->y, s->sz, s->sz);
    /* hover / selected highlight: a light translucent veil over the real
     * slot (the slot itself is part of the panel image) */
    if (hov || selected)
        gfx_blend_rect(s->x + 2, s->y + 2, s->sz - 4, s->sz - 4, gfx_rgb(0xFF, 0xFF, 0xFF), 80);
    if (id > 0) item_cell(s->x, s->y, s->sz, id, n);
}

/* Real 176x166 panel image (inventory/crafting/chest/furnace) at 2x.
 * img_opaque skips the transparent round corners and draws pure black
 * texels (the player preview box of inventory.png) opaque. */
static void draw_panel(const uint32_t *tex, int px, int py)
{
    img_opaque(tex, WCGUI_PANEL_W, WCGUI_PANEL_H, px, py, 2, WCGUI_PANEL_W);
}

static void draw_container(int x, int y, int w, int h)
{
    veil_v(x, y, w, h, gfx_rgb(0x10, 0x10, 0x10), 192, 208);
    container_layout(0, 0, w, h);
    {   /* translate the local layout to the window position for drawing */
        int k;
        g_px += x; g_py += y;
        for (k = 0; k < g_nslots; k++) { g_slots[k].x += x; g_slots[k].y += y; }
    }
    int px = g_px, py = g_py;
    if (g_screen == WC_SC_ENCHANT) {
        /* lot 0.1.893: own stone-grey panel (352x332 px) with the table slot
         * at the left and the three enchantment offers on the right */
        gfx_fill(px, py, 352, 332, gfx_rgb(0x38, 0x38, 0x3E));
        gfx_fill(px, py, 352, 2, gfx_rgb(0x6A, 0x6A, 0x74));
        gfx_fill(px, py + 330, 352, 2, gfx_rgb(0x20, 0x20, 0x24));
        gfx_fill(px, py, 2, 332, gfx_rgb(0x6A, 0x6A, 0x74));
        gfx_fill(px + 350, py, 2, 332, gfx_rgb(0x20, 0x20, 0x24));
        const UiSlot *es = slot_find(SK_ENCH, 0);
        if (es) {
            gfx_fill(es->x, es->y, es->sz, es->sz, gfx_rgb(0x1E, 0x1E, 0x22));
        }
        wct(px + 14, py + 8, "Table d'enchantement", gfx_rgb(0xFF, 0xFF, 0xFF));
        for (int row = 0; row < 3; row++) {
            int ox, oy, ow, oh;
            g_ench_offer_rect(row, px, py, &ox, &oy, &ow, &oh);
            const EnchOffer *o = &g_ench_offers[row];
            int hov = hit(g_mx, g_my, ox, oy, ow, oh);
            if (!g_ench_item) {
                gfx_fill(ox, oy, ow, oh, gfx_rgb(0x2A, 0x2A, 0x30));
                if (row == 1) wct(ox + 12, oy + 12, "Placez un objet a enchanter", gfx_rgb(0x9A, 0x9A, 0xA4));
                continue;
            }
            if (o->e < 0) {
                gfx_fill(ox, oy, ow, oh, gfx_rgb(0x2A, 0x2A, 0x30));
                if (row == 1) wct(ox + 12, oy + 12, "Aucun enchantement possible", gfx_rgb(0x9A, 0x9A, 0xA4));
                continue;
            }
            int L = xp_level_of(g_xp_total);
            int can = L >= o->cost_levels && g_inv.count(WC_I_LAPIS) >= o->cost_lapis;
            uint32_t bg = can ? (hov ? gfx_rgb(0x3A, 0x7A, 0x3A) : gfx_rgb(0x2C, 0x5E, 0x2C))
                              : gfx_rgb(0x30, 0x30, 0x34);
            gfx_fill(ox, oy, ow, oh, bg);
            gfx_fill(ox, oy, ow, 1, can ? gfx_rgb(0x7A, 0xC8, 0x7A) : gfx_rgb(0x4A, 0x4A, 0x50));
            char txt[80]; int k = 0;
            scat(txt, sizeof txt, &k, wc_ench_def_of(o->e)->name);
            scat(txt, sizeof txt, &k, " ");
            scat(txt, sizeof txt, &k, ench_roman[o->lvl > 5 ? 5 : o->lvl]);
            wct(ox + 10, oy + 3, txt, can ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x90, 0x90, 0x98));
            char cost[64]; k = 0;
            scat_num(cost, sizeof cost, &k, o->cost_levels);
            scat(cost, sizeof cost, &k, o->cost_levels > 1 ? " niveaux, " : " niveau, ");
            scat_num(cost, sizeof cost, &k, o->cost_lapis);
            scat(cost, sizeof cost, &k, " lapis");
            wct(ox + 10, oy + 20, cost, can ? gfx_rgb(0xE0, 0xFF, 0xE0) : gfx_rgb(0x80, 0x80, 0x88));
            /* lapis gem next to the cost, the real CC0 item icon */
            wincraft_draw_item_icon(WC_I_LAPIS, ox + ow - 26, oy + 19, 18);
        }
    } else {
        const uint32_t *panel = g_screen == WC_SC_INV ? wcgui_inventory :
                                g_screen == WC_SC_CRAFT ? wcgui_crafting :
                                g_screen == WC_SC_CHEST ? wcgui_chest : wcgui_furnace;
        draw_panel(panel, px, py);
    }
    const char *title = g_screen == WC_SC_INV ? "Inventaire" :
                        g_screen == WC_SC_CRAFT ? "Établi" :
                        g_screen == WC_SC_CHEST ? "Coffre" :
                        g_screen == WC_SC_FURNACE ? "Four" : "";
    /* inventory.png has armor slots in its top-left corner, so the title of
     * the inventory sits above the 2x2 grid (gui x=86): the other three
     * panels have a free label area at the top left. */
    if (title[0]) wct(px + (g_screen == WC_SC_INV ? 172 : 16), py + 12, title, gfx_rgb(0x40, 0x40, 0x40));
    int i;
    if (g_screen == WC_SC_INV || g_screen == WC_SC_CRAFT) {
        int n = grid_size();
        const UiSlot *so = slot_find(SK_OUT, 0);
        int oid = 0, on = 0, ri = -1;
        if (g_craft.match_grid(g_grid_id, g_grid_n, n, &oid, &on, &ri))
            draw_slot_cell(so, oid, on, 0);
        else draw_slot_cell(so, 0, 0, 0);
    }
    if (g_screen == WC_SC_CHEST) {
        /* the player inventory label sits just above the 3 inventory rows
         * (gui y=73), as in generic_54.png */
        wct(px + 16, py + 146, "Inventaire", gfx_rgb(0x40, 0x40, 0x40));
    }
    if (g_screen == WC_SC_FURNACE) {
        /* real lit flame (176,0 14x14) over the empty flame at (56,36) and
         * the full arrow (176,14 24x17) at (79,34) clipped to the cooking
         * progress, both from furnace.png */
        if (g_furnace.fuel > 0)
            img_opaque(wcgui_flame_lit, WCGUI_FLAME_W, WCGUI_FLAME_H, px + 112, py + 72, 2, WCGUI_FLAME_W);
        int pr = g_furnace.progress * WCGUI_ARROW_W / WC_COOK_TICKS;
        if (pr > 0)
            img_opaque(wcgui_arrow_full, WCGUI_ARROW_W, WCGUI_ARROW_H, px + 158, py + 68, 2, pr);
    }
    for (i = 0; i < g_nslots; i++) {
        const UiSlot *s = &g_slots[i];
        int id, n;
        slot_get(s, &id, &n);
        int sel = 0;
        if (s->kind == SK_INV && s->idx >= 27 && s->idx - 27 == g_inv.sel) sel = 1;
        if (i == g_kb) sel = 1;
        draw_slot_cell(s, id, n, sel);
    }
    /* stack held by the mouse */
    if (g_cur_id > 0) {
        int sz = 36;
        item_cell(g_mx - sz / 2, g_my - sz / 2, sz, g_cur_id, g_cur_n);
    }
    /* two lines: at the native 16 px grid the old single line no longer fits
     * the 352 px panel width */
    wct_ell(px + 8, py + 338, "Clic G : prendre   Clic D : 1", 336, gfx_rgb(0xE8, 0xE8, 0xE8));
    wct_ell(px + 8, py + 360, "Fleches/ZQSD : case  Espace/X : clic  E : fermer", 336, gfx_rgb(0xE8, 0xE8, 0xE8));
    {   /* back to client-relative coordinates for hit tests */
        int k;
        g_px -= x; g_py -= y;
        for (k = 0; k < g_nslots; k++) { g_slots[k].x -= x; g_slots[k].y -= y; }
    }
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

/* Real 182x22 hotbar from gui/widgets.png at 2x (364x44 px). The slot floors
 * are semi-transparent in the PNG (alpha 186), so every texel is composited
 * over the frame already in the framebuffer (gfx_read_pixel) into a cache
 * and blitted in one call. */
static void draw_hotbar_bg(int hx, int hy)
{
    static uint32_t cache[WCGUI_HOTBAR_W * 2 * WCGUI_HOTBAR_H * 2];
    int w = WCGUI_HOTBAR_W * 2, h = WCGUI_HOTBAR_H * 2;
    for (int r = 0; r < h; r++) {
        int tr = r >> 1;
        for (int c = 0; c < w; c++) {
            uint32_t v = wcgui_hotbar[tr * WCGUI_HOTBAR_W + (c >> 1)];
            int a = img_alpha(v);
            uint32_t out;
            if (a == 0) out = gfx_read_pixel(hx + c, hy + r);
            else if (a >= 255) out = img_rgb(v);
            else {
                uint32_t d = gfx_read_pixel(hx + c, hy + r);
                int sr = (int)((v >> 16) & 255), sg = (int)((v >> 8) & 255), sb = (int)(v & 255);
                int dr = (int)((d >> 16) & 255), dg = (int)((d >> 8) & 255), db = (int)(d & 255);
                out = gfx_rgb((uint8_t)((dr * (255 - a) + sr * a + 127) / 255),
                              (uint8_t)((dg * (255 - a) + sg * a + 127) / 255),
                              (uint8_t)((db * (255 - a) + sb * a + 127) / 255));
            }
            cache[r * w + c] = out;
        }
    }
    gfx_blit_surface(cache, hx, hy, w, h, w);
}

/* lot 0.1.944: active potion effects shown in the HUD (game ticks) */
static int g_fx_strength, g_fx_speed;
extern "C" void wcui_set_effects(int strength_ticks, int speed_ticks)
{
    g_fx_strength = strength_ticks;
    g_fx_speed = speed_ticks;
}
static void hud_fx_label(int x, int y, int ticks)
{
    int sec = (ticks + 19) / 20;
    if (sec < 0) sec = 0;
    char b[12]; int n = 0;
    int m = sec / 60; sec %= 60;
    if (m >= 10) b[n++] = (char)('0' + m / 10);
    b[n++] = (char)('0' + m % 10);
    b[n++] = ':';
    b[n++] = (char)('0' + sec / 10);
    b[n++] = (char)('0' + sec % 10);
    b[n] = 0;
    wct_cnt(x, y, b, gfx_rgb(0xFF, 0xFF, 0xFF));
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
    /* lot 0.1.944: potion effect icons (bottle + remaining time) at the top
     * right of the view, like the Minecraft effect row */
    if (g_fx_strength > 0) {
        int ex = x + w - 86, ey = y + 10;
        gfx_fill(ex, ey, 78, 32, gfx_rgb(0x20, 0x20, 0x28));
        wincraft_draw_item_icon(WC_I_POTION_STRENGTH, ex + 4, ey, 32);
        hud_fx_label(ex + 40, ey + 8, g_fx_strength);
    }
    if (g_fx_speed > 0) {
        int ex = x + w - 86, ey = y + 44;
        gfx_fill(ex, ey, 78, 32, gfx_rgb(0x20, 0x20, 0x28));
        wincraft_draw_item_icon(WC_I_POTION_SPEED, ex + 4, ey, 32);
        hud_fx_label(ex + 40, ey + 8, g_fx_speed);
    }
    draw_xp_bar(hx, hy - 14, xp_fill_val());
    {
        int lv = xp_level_of(g_xp_total);
        if (lv > 0) {
            char num[8]; int tn = 0; int v = lv;
            while (v > 0 && tn < 7) { num[tn++] = (char)('0' + v % 10); v /= 10; }
            char out[8]; int n = 0;
            while (tn > 0) out[n++] = num[--tn];
            out[n] = 0;
            wct_cnt(hx + (barW - wct_cnt_w(out)) / 2, hy - 30, out, gfx_rgb(0x80, 0xFF, 0x20));
        }
    }
    draw_hotbar_bg(hx, hy);
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int sx = hx + 2 + i * 40, sy = hy + 2;
        int id = g_inv.hotbar_item(i);
        if (id > 0) wincraft_draw_item_icon(id, sx + 4, sy + 4, 32);
        int cnt = id > 0 ? g_inv.hotbar_count(i) : 0;
        if (cnt > 1) {
            char num[8]; int n = 0; int v = cnt; char t[8]; int tn = 0;
            while (v > 0 && tn < 7) { t[tn++] = (char)('0' + v % 10); v /= 10; }
            while (tn > 0) num[n++] = t[--tn];
            num[n] = 0;
            int nw = wct_cnt_w(num);
            wct_cnt(sx + 38 - nw, sy + 22, num, gfx_rgb(0xFF, 0xFF, 0xFF));
        }
    }
    /* selected slot: the real 24x24 frame from gui/widgets.png (0,22), drawn
     * at 2x over the 20x20 cell (transparent centre, blended edge). */
    img_alpha(wcgui_sel, WCGUI_SEL_W, WCGUI_SEL_H, hx + g_inv.sel * 40 - 2, hy - 2, 2);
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

void wcui_reset_kit(void)
{
    g_inv.give_kit();
    g_chest.clear();
    g_furnace.clear();
    for (int i = 0; i < 9; i++) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
    g_cur_id = 0; g_cur_n = 0;
    g_drag_on = 0; g_drag_from = -1; g_drag_moved = 0;
}
int wcui_inv_total(void)
{
    int t = 0;
    for (int i = 1; i < WC_ITEM_COUNT; i++) t += g_inv.count(i);
    return t;
}
/* Death: the whole inventory (36 slots, hotbar included) and the crafting
 * grid with the stack held by the mouse are lost. Chest and furnace stay. */
void wcui_inv_clear(void)
{
    g_inv.clear();
    for (int i = 0; i < 9; i++) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
    g_cur_id = 0; g_cur_n = 0;
    g_drag_on = 0; g_drag_from = -1; g_drag_moved = 0;
}
int wcui_chest_total(void) { return g_chest.total(); }
int wcui_furnace_smelted(void) { return g_furnace.smelted; }
void wcui_set_biome(const char *name)
{
    int n = 0;
    if (name) while (name[n] && n < 15) { g_biome[n] = name[n]; n++; }
    g_biome[n] = 0;
}

void wcui_set_mouse(int mx, int my) { g_mx = mx; g_my = my; }
int  wcui_screen(void) { return g_screen; }
void wcui_set_screen(int s) { if (s != g_screen) g_kb = -1; g_screen = s; }

/* Dedicated cursor of the container screens (0.1.778): the pointer belongs to
 * the game there (wincraft_captures_mouse() is true, the desktop draws no
 * cursor) and WinCraft paints this arrow at the pointer position, confined to
 * the client area. White arrow with a black outline. */
static void wcui_draw_cursor(int x, int y, int w, int h)
{
    static const char *const arrow[14] = {
        "W.......", "WW......", "W#W.....", "W##W....", "W###W...",
        "W####W..", "W#####W.", "W######W", "W#######", "W####W..",
        "W#W#W...", "WW.W#W..", "W...W#W.", ".....WW.",
    };
    int cx = g_mx, cy = g_my;
    if (cx < 0) cx = 0;
    if (cx > w - 9) cx = w - 9;
    if (cy < 0) cy = 0;
    if (cy > h - 15) cy = h - 15;
    uint32_t black = gfx_rgb(0x00, 0x00, 0x00), white = gfx_rgb(0xFF, 0xFF, 0xFF);
    for (int row = 0; row < 14; row++)
        for (int col = 0; arrow[row][col]; col++) {
            char c = arrow[row][col];
            if (c == '#') gfx_fill(x + cx + col, y + cy + row, 1, 1, black);
            else if (c == 'W') gfx_fill(x + cx + col, y + cy + row, 1, 1, white);
        }
}

/* ---- lot 0.1.948: villager trade screen -------------------------------- */
/* Three fixed offers (same table as wc_trade_offer in wincraft_logic.hpp):
 * 20 wheat -> 1 emerald, 1 emerald -> 3 bread, 3 emeralds -> 1 iron
 * pickaxe. Click a row to select it, click "Echanger" (or Space/Enter) to
 * trade: the input is taken from the inventory and the output is added. */
static int g_trade_sel = 0;
static void trade_panel_rect(int x, int y, int w, int h, int *px, int *py)
{
    *px = x + (w - 440) / 2;
    *py = y + (h - 320) / 2;
    if (*px < x + 4) *px = x + 4;
    if (*py < y + 4) *py = y + 4;
}
static void trade_row_rect(int x, int y, int w, int h, int row, int *ox, int *oy, int *ow, int *oh)
{
    int px, py;
    trade_panel_rect(x, y, w, h, &px, &py);
    if (row < 0) { *ox = px + 150; *oy = py + 246; *ow = 140; *oh = 34; }
    else { *ox = px + 16; *oy = py + 54 + row * 62; *ow = 408; *oh = 54; }
}
static int trade_hit(int mx, int my, int ox, int oy, int ow, int oh)
{
    return mx >= ox && mx < ox + ow && my >= oy && my < oy + oh;
}
static int trade_afford(int row)
{
    const WcTradeOffer *o = wc_trade_offer(row);
    return o && g_inv.count(o->in_id) >= o->in_n;
}
extern "C" void wcui_trade_open(void) { g_trade_sel = 0; }
extern "C" int wcui_trade_selected(void) { return g_trade_sel; }
extern "C" int wcui_trade_offer_info(int i, int *in_id, int *in_n, int *out_id, int *out_n)
{
    const WcTradeOffer *o = wc_trade_offer(i);
    if (!o) return 0;
    if (in_id) *in_id = o->in_id;
    if (in_n) *in_n = o->in_n;
    if (out_id) *out_id = o->out_id;
    if (out_n) *out_n = o->out_n;
    return 1;
}
static int trade_do(void)
{
    const WcTradeOffer *o = wc_trade_offer(g_trade_sel);
    if (!o) return 0;
    if (g_inv.count(o->in_id) < o->in_n) return 2;
    if (!g_inv.take(o->in_id, o->in_n)) return 2;
    g_inv.give(o->out_id, o->out_n);
    return 1;
}
extern "C" int wcui_trade_key(int ch)
{
    if (ch == 'w' || ch == 'W' || ch == 'z' || ch == 'Z' || ch == 'a' || ch == 'A' || ch == 'q' || ch == 'Q') {
        int old = g_trade_sel;
        g_trade_sel = (g_trade_sel + 2) % 3;
        return g_trade_sel != old ? 3 : 0;
    }
    if (ch == 's' || ch == 'S' || ch == 'd' || ch == 'D') {
        int old = g_trade_sel;
        g_trade_sel = (g_trade_sel + 1) % 3;
        return g_trade_sel != old ? 3 : 0;
    }
    if (ch == ' ' || ch == '\n' || ch == '\r') return trade_do();
    return 0;
}
extern "C" int wcui_trade_click(int mx, int my, int button, int x, int y, int w, int h)
{
    (void)button;
    for (int row = 0; row < 3; row++) {
        int ox, oy, ow, oh;
        trade_row_rect(x, y, w, h, row, &ox, &oy, &ow, &oh);
        if (trade_hit(mx, my, ox, oy, ow, oh)) {
            if (g_trade_sel != row) { g_trade_sel = row; return 3; }
            return 0;
        }
    }
    int ox, oy, ow, oh;
    trade_row_rect(x, y, w, h, -1, &ox, &oy, &ow, &oh);
    if (trade_hit(mx, my, ox, oy, ow, oh)) return trade_do();
    return 0;
}
static void draw_trade(int x, int y, int w, int h)
{
    int px, py;
    trade_panel_rect(x, y, w, h, &px, &py);
    gfx_fill(px - 2, py - 2, 444, 324, gfx_rgb(0x16, 0x16, 0x1A));
    gfx_fill(px, py, 440, 320, gfx_rgb(0x38, 0x38, 0x3E));
    gfx_fill(px, py, 440, 2, gfx_rgb(0x6A, 0x6A, 0x74));
    gfx_fill(px, py + 318, 440, 2, gfx_rgb(0x20, 0x20, 0x24));
    gfx_fill(px, py, 2, 320, gfx_rgb(0x6A, 0x6A, 0x74));
    gfx_fill(px + 438, py, 2, 320, gfx_rgb(0x20, 0x20, 0x24));
    wct(px + 14, py + 10, "Villageois", gfx_rgb(0xFF, 0xFF, 0xFF));
    wct(px + 14, py + 30, "Echanges", gfx_rgb(0xC8, 0xC8, 0xD0));
    /* emerald stock at the top right of the panel */
    wincraft_draw_item_icon(WC_I_EMERALD, px + 392, py + 8, 32);
    {
        char num[8]; int k = 0;
        scat_num(num, sizeof num, &k, g_inv.count(WC_I_EMERALD));
        wct_cnt(px + 384 - wct_cnt_w(num), py + 16, num, gfx_rgb(0xFF, 0xFF, 0xFF));
    }
    for (int row = 0; row < 3; row++) {
        int ox, oy, ow, oh;
        trade_row_rect(x, y, w, h, row, &ox, &oy, &ow, &oh);
        const WcTradeOffer *o = wc_trade_offer(row);
        if (!o) continue;
        int sel = row == g_trade_sel, can = trade_afford(row);
        uint32_t bg = sel ? (can ? gfx_rgb(0x2C, 0x5E, 0x2C) : gfx_rgb(0x44, 0x3A, 0x2A))
                          : gfx_rgb(0x2A, 0x2A, 0x30);
        gfx_fill(ox, oy, ow, oh, bg);
        gfx_fill(ox, oy, ow, 1, sel ? gfx_rgb(0x7A, 0xC8, 0x7A) : gfx_rgb(0x4A, 0x4A, 0x50));
        if (sel) gfx_fill(ox, oy, 3, oh, gfx_rgb(0xFF, 0xD8, 0x40));
        wincraft_draw_item_icon(o->in_id, ox + 10, oy + 11, 32);
        wincraft_draw_item_icon(o->out_id, ox + 206, oy + 11, 32);
        char b[96]; int k = 0;
        scat_num(b, sizeof b, &k, o->in_n);
        scat(b, sizeof b, &k, " ");
        scat(b, sizeof b, &k, item_name(o->in_id));
        wct(ox + 50, oy + 18, b, can ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x9A, 0x9A, 0xA4));
        wct(ox + 172, oy + 18, "->", gfx_rgb(0xC8, 0xC8, 0xD0));
        k = 0;
        scat_num(b, sizeof b, &k, o->out_n);
        scat(b, sizeof b, &k, " ");
        scat(b, sizeof b, &k, item_name(o->out_id));
        wct(ox + 246, oy + 18, b, can ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x9A, 0x9A, 0xA4));
    }
    {
        int bx, by, bw, bh;
        trade_row_rect(x, y, w, h, -1, &bx, &by, &bw, &bh);
        int can = trade_afford(g_trade_sel);
        gfx_fill(bx, by, bw, bh, can ? gfx_rgb(0x2C, 0x6E, 0x2C) : gfx_rgb(0x3A, 0x3A, 0x40));
        gfx_fill(bx, by, bw, 1, can ? gfx_rgb(0x8A, 0xE0, 0x8A) : gfx_rgb(0x5A, 0x5A, 0x60));
        const char *msg = "Echanger";
        wct(bx + (bw - wct_tw(msg)) / 2, by + 8, msg,
            can ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x90, 0x90, 0x98));
    }
    wct(px + 16, py + 292, "W/S offre  Entree echanger  E fermer", gfx_rgb(0x9A, 0x9A, 0xA4));
}

void wcui_draw_screen(int screen, int x, int y, int w, int h, int health, int hunger, int night)
{
    (void)health; (void)hunger; (void)night;
    /* g_mx/g_my are client-relative, while the widgets below are drawn (and
     * their hit boxes laid out) at the window's absolute position (x, y):
     * shift the mouse for the hover tests, then restore it for the clicks. */
    int lmx = g_mx, lmy = g_my;
    g_mx += x; g_my += y;
    switch (screen) {
    case WC_SC_TITLE: draw_title(x, y, w, h); break;
    case WC_SC_WORLDS: draw_worlds(x, y, w, h); break;
    case WC_SC_OPTIONS: draw_options(x, y, w, h); break;
    case WC_SC_PAUSE: draw_pause(x, y, w, h); break;
    case WC_SC_DEAD: draw_dead(x, y, w, h); break;
    case WC_SC_INV: g_screen = WC_SC_INV; draw_container(x, y, w, h); break;
    case WC_SC_CRAFT: g_screen = WC_SC_CRAFT; draw_container(x, y, w, h); break;
    case WC_SC_CHEST: g_screen = WC_SC_CHEST; draw_container(x, y, w, h); break;
    case WC_SC_FURNACE: g_screen = WC_SC_FURNACE; draw_container(x, y, w, h); break;
    case WC_SC_ENCHANT: g_screen = WC_SC_ENCHANT; draw_container(x, y, w, h); break;
    case WC_SC_TRADE: g_screen = WC_SC_TRADE; draw_trade(x, y, w, h); break;
    default: break;
    }
    g_mx = lmx; g_my = lmy;
    if (screen == WC_SC_INV || screen == WC_SC_CRAFT || screen == WC_SC_CHEST ||
        screen == WC_SC_FURNACE || screen == WC_SC_ENCHANT || screen == WC_SC_TRADE)
        wcui_draw_cursor(x, y, w, h);
}

/* HUD is drawn by the C renderer after the 3D frame; this helper paints the
 * overlay widgets and crosshair. */
void wcui_draw_hud(int x, int y, int w, int h, int health, int hunger, int night, int show_cross, int air)
{
    draw_hud(x, y, w, h, health, hunger, night, air);
    if (show_cross) {
        int cx = x + w / 2, cy = y + h / 2;
        /* real 9x9 white plus from gui/widgets.png (243,3) at 2x: 18x18 px */
        img_opaque(wcgui_cross, WCGUI_CROSS_W, WCGUI_CROSS_H, cx - 9, cy - 9, 2, WCGUI_CROSS_W);
    }
}

/* Pointer lock hint: shown in the 3D view while the pointer is free (0.1.775). */
void wcui_pointer_hint(int x, int y, int w, int h)
{
    const char *s = "Clic : capturer la souris   Echap : liberer";
    int tw = wct_w(s, 1);
    int px0 = x + (w - tw) / 2;
    int py0 = y + h / 2 + 26;
    if (px0 < x + 4) px0 = x + 4;
    wct_ell(px0, py0, s, w - 8, gfx_rgb(0xFF, 0xFF, 0xFF));
}

/* Hurt flash: the red tile gui/redstone_block.png (Rosources CC0 1.0) tiled
 * in 16 px squares over the client area and blended with `strength` alpha
 * (0..255). The caller passes hurt_flash * 4 (max 120; the flash lasts
 * 0.3 s of real time and fades with the 100 Hz tick). */
void wcui_damage_flash(int x, int y, int w, int h, int strength)
{
    if (strength <= 0) return;
    if (strength > 255) strength = 255;
    for (int by = 0; by < h; by += 16)
        for (int bx = 0; bx < w; bx += 16) {
            uint32_t v = wcgui_flash[((by >> 4) & (WCGUI_FLASH_H - 1)) * WCGUI_FLASH_W +
                                      ((bx >> 4) & (WCGUI_FLASH_W - 1))];
            int rw = w - bx < 16 ? w - bx : 16;
            int rh = h - by < 16 ? h - by : 16;
            gfx_blend_rect(x + bx, y + by, rw, rh, img_rgb(v), strength);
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
        for (int i = 0; i < 4; i++)
            if (hit(mx, my, bx, by + i * (bh + gap), bw, bh))
                return i == 0 ? WC_ACT_TITLE_SOLO : i == 1 ? WC_ACT_TITLE_WORLDS :
                       i == 2 ? WC_ACT_TITLE_OPTIONS : WC_ACT_TITLE_QUIT;
        return WC_ACT_NONE;
    }
    if (g_screen == WC_SC_WORLDS) {
        int n = wc_world_count();
        int bw = 400, dbw = 140, gap = 8, bh = 40, pitch = 52;
        int total = bw + gap + dbw;
        int bx = x + (w - total) / 2;
        int by = y + 110;
        if (n > 5) n = 5;
        for (int i = 0; i < n; i++) {
            int yy = by + i * pitch;
            if (hit(mx, my, bx, yy, bw, bh)) { g_act_arg = i; return WC_ACT_WORLDS_LOAD; }
            if (hit(mx, my, bx + bw + gap, yy, dbw, bh)) { g_act_arg = i; return WC_ACT_WORLDS_DELETE; }
        }
        int ey = by + 5 * pitch + 14;
        int lx = x + (w - 600) / 2;
        int fx = lx + 188, fw = 260;
        if (hit(mx, my, fx, ey, fw, 40)) { wc_world_edit_focus_set(0); return WC_ACT_NONE; }
        if (hit(mx, my, fx, ey + 50, fw, 40)) { wc_world_edit_focus_set(1); return WC_ACT_NONE; }
        if (hit(mx, my, fx + fw + 12, ey + 50, 140, 40)) return WC_ACT_WORLDS_CREATE;
        if (hit(mx, my, x + (w - 400) / 2, y + h - 96, 400, 40)) return WC_ACT_WORLDS_BACK;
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
    if (g_screen == WC_SC_INV || g_screen == WC_SC_CRAFT || g_screen == WC_SC_CHEST ||
        g_screen == WC_SC_FURNACE) {
        container_layout(x, y, w, h);
        int idx = slot_at(mx, my);
        if (idx < 0) return WC_ACT_NONE;
        int crafted = act_slot(&g_slots[idx], button == 2);
        if (!crafted && g_cur_id != 0 && g_slots[idx].kind != SK_OUT) {
            /* a press that picked up a stack may start a drag-and-drop */
            g_drag_on = 1; g_drag_from = idx; g_drag_right = button == 2; g_drag_moved = 0;
        } else {
            g_drag_on = 0; g_drag_from = -1; g_drag_moved = 0;
        }
        return crafted ? WC_ACT_CRAFT_RECIPE : WC_ACT_NONE;
    }
    return WC_ACT_NONE;
}

int wcui_action_arg(void) { return g_act_arg; }

int wcui_try_craft(int idx)
{
    (void)idx;
    return 0;
}

int wcui_can_craft(int idx) { (void)idx; return 0; }
int wcui_recipe_count(void) { return g_craft.n; }
const char *wcui_recipe_name(int idx) { return (idx >= 0 && idx < g_craft.n) ? g_craft.r[idx].name : ""; }

int  wcui_inv_count(int id) { return g_inv.count(id); }
void wcui_inv_add(int id, int n) { g_inv.give(id, n); }
int  wcui_inv_room(int id) { return g_inv.room_for(id); }
/* Q drop: one item leaves the selected hotbar stack, 0 when it is empty */
int  wcui_take_selected_one(void)
{
    int i = 27 + g_inv.sel;
    if (g_inv.sn[i] <= 0 || g_inv.sid[i] <= 0) return 0;
    int id = g_inv.sid[i];
    g_inv.sn[i]--;
    if (g_inv.sn[i] <= 0) { g_inv.sn[i] = 0; g_inv.sid[i] = 0; }
    return id;
}
/* Closing a container screen (E, Echap): the items left in the crafting
 * grid and a stack still held by the mouse go back to the inventory (merged
 * into their stack or the first free slot) instead of staying hidden in the
 * grid or on the cursor for the next screen, like Minecraft. */
void wcui_close_screen(void)
{
    g_drag_on = 0; g_drag_from = -1; g_drag_moved = 0;
    for (int i = 0; i < 9; i++) {
        int gid = g_grid_id[i], gn = g_grid_n[i];
        g_grid_id[i] = 0; g_grid_n[i] = 0;
        if (gid <= 0 || gn <= 0) continue;
        int left = g_inv.give(gid, gn);
        if (left > 0) slog_item("grid stack lost ", gid);
        else slog_item("grid returned ", gid);
    }
    if (g_ench_item > 0) {
        int left = g_inv.give_kept(g_ench_item, g_ench_n, g_ench_dur, g_ench_packed);
        if (left > 0) slog_item("enchant stack lost ", g_ench_item);
        else slog_item("enchant table return ", g_ench_item);
        g_ench_item = 0; g_ench_n = 0; g_ench_dur = 0; g_ench_packed = 0;
        g_ench_roll = 0;
        ench_recompute();
    }
    if (g_cur_id <= 0 || g_cur_n <= 0) { g_cur_id = 0; g_cur_n = 0; return; }
    int id = g_cur_id, n = g_cur_n;
    g_cur_id = 0; g_cur_n = 0;
    if (g_inv.give(id, n) > 0) slog_item("cursor stack lost ", id);
    else slog_item("cursor returned ", id);
}
/* bucket use: one item `from` leaves the selected hotbar slot (or the
 * inventory when the slot holds something else) and `to` takes its place */
void wcui_bucket_swap(int from, int to)
{
    int s = 27 + g_inv.sel;
    if (g_inv.sid[s] == from && g_inv.sn[s] > 0) {
        g_inv.sn[s]--;
        if (g_inv.sn[s] <= 0) { g_inv.sid[s] = 0; g_inv.sn[s] = 0; }
    } else if (!g_inv.take(from, 1)) return;
    g_inv.give(to, 1);
    /* keep the bucket in hand: put the returned bucket in the selected slot
     * when the slot is empty (or already holds it) */
    if (g_inv.sid[s] == 0 || g_inv.sid[s] == to) {
        for (int i = 0; i < WC_INV_SLOTS; i++)
            if (g_inv.sid[i] == to && g_inv.sn[i] > 0 && i != s) {
                if (g_inv.sid[s] == 0) {
                    g_inv.sid[s] = to; g_inv.sn[s] = 1;
                    g_inv.sn[i]--;
                    if (g_inv.sn[i] <= 0) { g_inv.sid[i] = 0; g_inv.sn[i] = 0; }
                }
                break;
            }
    }
}
int  wcui_inv_take(int id, int n) { return g_inv.take(id, n) ? 1 : 0; }
int  wcui_hotbar_item(int i) { return g_inv.hotbar_item(i); }
int  wcui_hotbar_sel(void) { return g_inv.sel; }
void wcui_select_slot(int i) { g_inv.select(i); }
void wcui_wheel(int d) { g_inv.wheel(d); }
int  wcui_selected_item(void) { return g_inv.selected_item(); }
void wcui_select_item_for_slot(int item)
{
    if (item <= 0 || g_inv.count(item) <= 0) return;
    int dst = 27 + g_inv.sel;
    if (g_inv.sid[dst] == item) return;
    for (int i = 0; i < WC_INV_SLOTS; i++)
        if (g_inv.sid[i] == item) {
            int ti = g_inv.sid[dst], tn = g_inv.sn[dst], td = g_inv.sdur[dst], te = g_inv.sench[dst];
            g_inv.sid[dst] = g_inv.sid[i]; g_inv.sn[dst] = g_inv.sn[i];
            g_inv.sdur[dst] = g_inv.sdur[i]; g_inv.sench[dst] = g_inv.sench[i];
            g_inv.sid[i] = ti; g_inv.sn[i] = tn; g_inv.sdur[i] = td; g_inv.sench[i] = te;
            if (is_durable(g_inv.sid[dst]) && g_inv.sdur[dst] <= 0)
                g_inv.sdur[dst] = item_max_dur(g_inv.sid[dst]);
            if (is_durable(g_inv.sid[i]) && g_inv.sdur[i] <= 0 && g_inv.sn[i] > 0)
                g_inv.sdur[i] = item_max_dur(g_inv.sid[i]);
            return;
        }
}
/* Eat one item of the selected hotbar stack when it is food; returns the
 * hunger it restores (0 = not food, nothing taken). */
int wcui_eat_selected(void)
{
    int id = g_inv.selected_item();
    int fv = food_value(id);
    if (fv <= 0 || g_inv.count(id) <= 0) return 0;
    g_inv.take(id, 1);
    return fv;
}
int wcui_attack_damage(void)
{
    int id = g_inv.selected_item();
    int d = tool_damage(id);
    /* lot 0.1.893: Sharpness adds (L+1)/2 to a sword's melee damage */
    if (tool_kind(id) == 4)
        d += wc_sharpness_bonus(wc_ench_get(g_inv.sench[27 + g_inv.sel], WC_ENCH_SHARPNESS));
    return d;
}
/* lot 0.1.893: enchantment level on the item in hand (0 = none) */
int wcui_selected_ench(int e)
{
    int id = g_inv.selected_item();
    if (!is_durable(id)) return 0;
    return wc_ench_get(g_inv.sench[27 + g_inv.sel], e);
}
int wcui_armor_tier(int slot)
{
    if (slot < 0 || slot > 3) return 0;
    if (g_inv.aid[slot] <= 0 || g_inv.adur[slot] == 0) return 0;
    return armor_tier_of(g_inv.aid[slot]);
}
/* One use of the held tool: wear its durability, break it at zero. Returns
 * 1 when the tool broke. */
int wcui_tool_use(void)
{
    int id = g_inv.selected_item();
    if (!is_durable(id)) return 0;
    if (g_inv.wear_selected(1)) {
        slog_item("tool broke ", id);
        return 1;
    }
    return 0;
}
int wcui_selected_durability(void)
{
    int id = g_inv.selected_item();
    return is_durable(id) ? g_inv.sdur[27 + g_inv.sel] : 0;
}
/* lot 0.1.883: armor, enchant and experience surface for the C engine */
int wcui_armor_points(void) { return g_inv.armor_points(); }
int wcui_armor_epf(void) { return g_inv.armor_epf(); }
int wcui_armor_wear(int n) { return g_inv.wear_armor(n); }
int wcui_enchant_kind(int id) { return wc_ench_class(id); }
int wcui_selected_enchant_kind(void) { return wc_ench_class(g_inv.selected_item()); }
int wcui_set_selected_enchant(int lvl) {
    int i = 27 + g_inv.sel;
    if (g_inv.sid[i] <= 0) return 0;
    g_inv.sench[i] = wc_ench_valid_packed(g_inv.sid[i], lvl);
    return 1;
}
int wcui_armor_equip_set(int tier) {
    static const int ids[5][4] = {
        { 0, 0, 0, 0 },
        { WC_I_LEATHER_HELMET, WC_I_LEATHER_CHESTPLATE, WC_I_LEATHER_LEGGINGS, WC_I_LEATHER_BOOTS },
        { WC_I_IRON_HELMET, WC_I_IRON_CHESTPLATE, WC_I_IRON_LEGGINGS, WC_I_IRON_BOOTS },
        { WC_I_DIAMOND_HELMET, WC_I_DIAMOND_CHESTPLATE, WC_I_DIAMOND_LEGGINGS, WC_I_DIAMOND_BOOTS },
        { WC_I_GOLD_HELMET, WC_I_GOLD_CHESTPLATE, WC_I_GOLD_LEGGINGS, WC_I_GOLD_BOOTS },
    };
    if (tier < 0 || tier > 4) return 0;
    for (int i = 0; i < 4; i++) {
        int id = ids[tier][i];
        g_inv.aid[i] = id;
        g_inv.adur[i] = id ? item_max_dur(id) : 0;
        g_inv.aench[i] = 0;
    }
    return g_inv.armor_points();
}
int wcui_xp_level(void) { return xp_level_of(g_xp_total); }
int wcui_xp_fill(void) { return xp_fill_val(); }
int wcui_xp_add(int points) {
    if (points <= 0) return g_xp_total;
    g_xp_total += points;
    return g_xp_total;
}
int wcui_xp_add_levels(int levels) {
    if (levels < 1) return g_xp_total;
    int L = xp_level_of(g_xp_total) + levels;
    if (L > 100) L = 100;
    g_xp_total = xp_level_start(L);
    return g_xp_total;
}
int wcui_xp_spend_levels(int levels) {
    int L = xp_level_of(g_xp_total) - levels;
    if (L < 0) L = 0;
    g_xp_total = xp_level_start(L);
    return g_xp_total;
}
int wcui_xp_last_level(void) { return xp_level_of(g_xp_total); }
int wcui_selected_tool_kind(void) { return tool_kind(g_inv.selected_item()); }
int wcui_is_tool(int id) { return is_tool(id); }
int wcui_is_food(int id) { return food_value(id); }
const char *wcui_item_name(int id) { return item_name(id); }
int wcui_chest_count(int id) { return g_chest.count(id); }
void wcui_chest_clear(void) { g_chest.clear(); }
/* lot 0.1.951: per-position chest storage in the C engine (village chests
 * keep their loot and the player's deposits during the session) */
void wcui_chest_save(int *sid, int *sn, int *sdur)
{
    for (int i = 0; i < WC_CHEST_N; i++) {
        sid[i] = g_chest.sid[i]; sn[i] = g_chest.sn[i];
        if (sdur) sdur[i] = g_chest.sdur[i];
    }
}
void wcui_chest_load(const int *sid, const int *sn, const int *sdur)
{
    for (int i = 0; i < WC_CHEST_N; i++) {
        int id = sid[i], n = sn[i];
        g_chest.sid[i] = id; g_chest.sn[i] = n;
        g_chest.sdur[i] = (id > 0 && n > 0 && sdur && is_durable(id)) ? sdur[i] : 0;
    }
}
int wcui_furnace_tick(int steps)
{
    int id = g_furnace.in_id;
    int made = g_furnace.tick_to_out(steps);
    for (int i = 0; i < made; i++) {
        int out = Furnace::result_of(id);
        slog_item("furnace smelted ", out ? out : id);
    }
    return made;
}
void wcui_furnace_clear(void) { g_furnace.clear(); }
int wcui_furnace_progress(void) { return g_furnace.progress; }
int wcui_mine_ticks(int block, int hard)
{
    int t = mine_ticks_item(block, hard, g_inv.selected_item());
    /* lot 0.1.893: Efficiency speeds the tool up by (1 + L*L) */
    return wc_efficiency_ticks(t, wc_ench_get(g_inv.sench[27 + g_inv.sel], WC_ENCH_EFFICIENCY));
}
int wcui_mine_tool(void) { return mine_tool_of(g_inv.selected_item()); }
int wcui_mine_require(int block) { return mine_require(block); }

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

/* Export/import the persistent UI state as a flat int32 blob:
 * version, 36 inventory slots (id,count), selected hotbar slot, 9 grid slots
 * (id,count), cursor stack (id,count), 27 chest slots (id,count), furnace
 * (in_id,in_n,fuel,progress,smelted,out_id,out_n), options (4). */
int wcui_export_size(void);
static int ui_blob_write(int *dst, int k)
{
    /* version 8 (lot 0.1.893): packed enchantments (3 bits per enchantment)
     * in the same per-slot fields as version 7 (which held one level) */
    dst[k++] = 8;
    for (int i = 0; i < WC_INV_SLOTS; i++) {
        dst[k++] = g_inv.sid[i]; dst[k++] = g_inv.sn[i]; dst[k++] = g_inv.sdur[i];
        dst[k++] = g_inv.sench[i];
    }
    dst[k++] = g_inv.sel;
    for (int i = 0; i < 9; i++) { dst[k++] = g_grid_id[i]; dst[k++] = g_grid_n[i]; }
    dst[k++] = g_cur_id; dst[k++] = g_cur_n;
    for (int i = 0; i < WC_CHEST_N; i++) { dst[k++] = g_chest.sid[i]; dst[k++] = g_chest.sn[i]; }
    dst[k++] = g_furnace.in_id; dst[k++] = g_furnace.in_n;
    dst[k++] = g_furnace.fuel; dst[k++] = g_furnace.progress; dst[k++] = g_furnace.smelted;
    dst[k++] = g_furnace.out_id; dst[k++] = g_furnace.out_n;
    dst[k++] = g_opt.render_distance; dst[k++] = g_opt.sound;
    dst[k++] = g_opt.sensitivity; dst[k++] = g_opt.fov;
    for (int i = 0; i < 4; i++) {
        dst[k++] = g_inv.aid[i]; dst[k++] = g_inv.adur[i]; dst[k++] = g_inv.aench[i];
    }
    dst[k++] = g_xp_total;
    return k;
}
static int ui_valid_item(int id) { return id > 0 && id < WC_ITEM_COUNT; }
int wcui_export(int *dst, int cap)
{
    int need = wcui_export_size();
    if (cap < need || !dst) return 0;
    return ui_blob_write(dst, 0);
}
static void ui_fix_state(void)
{
    if (g_inv.sel < 0 || g_inv.sel >= WC_HOTBAR_N) g_inv.sel = 0;
    for (int i = 0; i < WC_INV_SLOTS; i++) {
        if (!ui_valid_item(g_inv.sid[i]) || g_inv.sn[i] <= 0) { g_inv.sid[i] = 0; g_inv.sn[i] = 0; g_inv.sdur[i] = 0; g_inv.sench[i] = 0; }
        if (g_inv.sid[i] > 0 && g_inv.sn[i] > stack_max(g_inv.sid[i])) g_inv.sn[i] = stack_max(g_inv.sid[i]);
        if (is_durable(g_inv.sid[i])) {
            int mx = item_max_dur(g_inv.sid[i]);
            if (g_inv.sdur[i] <= 0 || g_inv.sdur[i] > mx) g_inv.sdur[i] = mx;
            g_inv.sench[i] = wc_ench_valid_packed(g_inv.sid[i], g_inv.sench[i]);
        } else { g_inv.sdur[i] = 0; g_inv.sench[i] = 0; }
    }
    for (int i = 0; i < 4; i++) {
        if (g_inv.aid[i] <= 0 || !ui_valid_item(g_inv.aid[i]) || armor_slot_of(g_inv.aid[i]) != i) {
            g_inv.aid[i] = 0; g_inv.adur[i] = 0; g_inv.aench[i] = 0;
        } else {
            int mx = item_max_dur(g_inv.aid[i]);
            if (g_inv.adur[i] <= 0 || g_inv.adur[i] > mx) g_inv.adur[i] = mx;
            g_inv.aench[i] = wc_ench_valid_packed(g_inv.aid[i], g_inv.aench[i]);
        }
    }
    if (g_xp_total < 0) g_xp_total = 0;
    for (int i = 0; i < 9; i++) {
        if (g_grid_id[i] <= 0 || g_grid_n[i] <= 0) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
        if (g_grid_n[i] > stack_max(g_grid_id[i])) g_grid_n[i] = stack_max(g_grid_id[i]);
    }
    if (!ui_valid_item(g_cur_id) || g_cur_n <= 0) { g_cur_id = 0; g_cur_n = 0; }
    for (int i = 0; i < WC_CHEST_N; i++) {
        if (!ui_valid_item(g_chest.sid[i]) || g_chest.sn[i] <= 0) { g_chest.sid[i] = 0; g_chest.sn[i] = 0; }
        if (g_chest.sn[i] > stack_max(g_chest.sid[i])) g_chest.sn[i] = stack_max(g_chest.sid[i]);
    }
    if (!ui_valid_item(g_furnace.in_id) || g_furnace.in_n <= 0) { g_furnace.in_id = 0; g_furnace.in_n = 0; }
    if (g_furnace.fuel < 0 || g_furnace.fuel > 64) g_furnace.fuel = 0;
    if (g_furnace.progress < 0 || g_furnace.progress >= WC_COOK_TICKS) g_furnace.progress = 0;
    if (g_furnace.smelted < 0) g_furnace.smelted = 0;
    if (!ui_valid_item(g_furnace.out_id) || g_furnace.out_n <= 0) { g_furnace.out_id = 0; g_furnace.out_n = 0; }
}
static void ui_fix_furnace_tail(int in_id, int in_n, int fuel, int progress, int smelted)
{
    g_furnace.in_id = in_id; g_furnace.in_n = in_n;
    g_furnace.fuel = fuel; g_furnace.progress = progress; g_furnace.smelted = smelted;
    g_furnace.out_id = 0; g_furnace.out_n = 0;
    if (g_furnace.in_id < 0 || g_furnace.in_id >= WC_ITEM_COUNT) g_furnace.in_id = 0;
    if (g_furnace.in_n < 0 || g_furnace.in_n > WC_STACK_MAX) g_furnace.in_n = 0;
}
/* convert the old aggregate counts + hotbar ids into real slots */
static void ui_from_counts(const int *cnt, int cntn, const int *hot, int sel,
                           int (*map)(int), int oldchest_off_ok)
{
    (void)oldchest_off_ok;
    int counts[WC_ITEM_COUNT];
    for (int i = 0; i < WC_ITEM_COUNT; i++) counts[i] = i < cntn ? cnt[i] : 0;
    g_inv.clear();
    g_inv.sel = (sel >= 0 && sel < WC_HOTBAR_N) ? sel : 0;
    for (int i = 0; i < 9; i++) {
        int id = hot ? hot[i] : 0;
        if (map) id = map(id);
        if (!ui_valid_item(id)) continue;
        int n = counts[id], cap = stack_max(id);
        if (n > cap) n = cap;
        if (n > 0) { g_inv.sid[27 + i] = id; g_inv.sn[27 + i] = n; counts[id] -= n; }
    }
    for (int id = 1; id < WC_ITEM_COUNT; id++) {
        int n = counts[id], cap = stack_max(id);
        if (n <= 0) continue;
        while (n > 0) {
            int put = n > cap ? cap : n;
            if (g_inv.give(id, put) > 0) break;
            n -= put;
        }
    }
}
int wcui_import(const int *src, int n)
{
    if (!src) return 0;
    int old_need = WC_ITEM_COUNT + WC_HOTBAR_N + 1 + WC_ITEM_COUNT + 4 + 5;
    int need7 = wcui_export_size();
    int need6 = need7 - WC_INV_SLOTS - 12 - 1;   /* version 6: no enchant, armor, xp */
    int need5 = 1 + WC_INV_SLOTS * 2 + 1 + 18 + 2 + WC_CHEST_N * 2 + 7 + 4;
    if (n >= need7 && (src[0] == 8 || src[0] == 7)) {
        int k = 1, ver = src[0];
        for (int i = 0; i < WC_INV_SLOTS; i++) {
            g_inv.sid[i] = src[k++]; g_inv.sn[i] = src[k++]; g_inv.sdur[i] = src[k++];
            g_inv.sench[i] = src[k++];
        }
        g_inv.sel = src[k++];
        for (int i = 0; i < 9; i++) { g_grid_id[i] = src[k++]; g_grid_n[i] = src[k++]; }
        g_cur_id = src[k++]; g_cur_n = src[k++];
        for (int i = 0; i < WC_CHEST_N; i++) { g_chest.sid[i] = src[k++]; g_chest.sn[i] = src[k++]; }
        for (int i = 0; i < WC_CHEST_N; i++) g_chest.sdur[i] = 0;
        g_furnace.in_id = src[k++]; g_furnace.in_n = src[k++];
        g_furnace.fuel = src[k++]; g_furnace.progress = src[k++]; g_furnace.smelted = src[k++];
        g_furnace.out_id = src[k++]; g_furnace.out_n = src[k++];
        int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
        wcui_opt_set(d, so, se, f);
        for (int i = 0; i < 4; i++) {
            g_inv.aid[i] = src[k++]; g_inv.adur[i] = src[k++]; g_inv.aench[i] = src[k++];
        }
        g_xp_total = src[k++];
        if (ver == 7) {
            /* version 7: one level per item (Power on a bow, Protection on
             * armor); convert to the packed version 8 layout */
            for (int i = 0; i < WC_INV_SLOTS; i++) {
                int lv = g_inv.sench[i];
                g_inv.sench[i] = 0;
                if (lv > 0 && g_inv.sid[i] == WC_I_BOW)
                    g_inv.sench[i] = wc_ench_set(0, WC_ENCH_POWER, lv);
                else if (lv > 0 && armor_slot_of(g_inv.sid[i]) >= 0)
                    g_inv.sench[i] = wc_ench_set(0, WC_ENCH_PROTECTION, lv);
            }
            for (int i = 0; i < 4; i++) {
                int lv = g_inv.aench[i];
                g_inv.aench[i] = lv > 0 ? wc_ench_set(0, WC_ENCH_PROTECTION, lv) : 0;
            }
        }
        ui_fix_state();
        return need7;
    }
    if (n >= need6 && src[0] == 6) {
        int k = 1;
        for (int i = 0; i < WC_INV_SLOTS; i++) {
            g_inv.sid[i] = src[k++]; g_inv.sn[i] = src[k++]; g_inv.sdur[i] = src[k++];
            g_inv.sench[i] = 0;
        }
        g_inv.sel = src[k++];
        for (int i = 0; i < 9; i++) { g_grid_id[i] = src[k++]; g_grid_n[i] = src[k++]; }
        g_cur_id = src[k++]; g_cur_n = src[k++];
        for (int i = 0; i < WC_CHEST_N; i++) { g_chest.sid[i] = src[k++]; g_chest.sn[i] = src[k++]; }
        for (int i = 0; i < WC_CHEST_N; i++) g_chest.sdur[i] = 0;
        g_furnace.in_id = src[k++]; g_furnace.in_n = src[k++];
        g_furnace.fuel = src[k++]; g_furnace.progress = src[k++]; g_furnace.smelted = src[k++];
        g_furnace.out_id = src[k++]; g_furnace.out_n = src[k++];
        int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
        wcui_opt_set(d, so, se, f);
        for (int i = 0; i < 4; i++) { g_inv.aid[i] = 0; g_inv.adur[i] = 0; g_inv.aench[i] = 0; }
        g_xp_total = 0;
        ui_fix_state();
        return need6;
    }
    if (n >= need5 && src[0] == 5) {
        int k = 1;
        for (int i = 0; i < WC_INV_SLOTS; i++) {
            g_inv.sid[i] = src[k++]; g_inv.sn[i] = src[k++];
            g_inv.sdur[i] = is_durable(g_inv.sid[i]) ? item_max_dur(g_inv.sid[i]) : 0;
            g_inv.sench[i] = 0;
        }
        g_inv.sel = src[k++];
        for (int i = 0; i < 9; i++) { g_grid_id[i] = src[k++]; g_grid_n[i] = src[k++]; }
        g_cur_id = src[k++]; g_cur_n = src[k++];
        for (int i = 0; i < WC_CHEST_N; i++) { g_chest.sid[i] = src[k++]; g_chest.sn[i] = src[k++]; }
        for (int i = 0; i < WC_CHEST_N; i++) g_chest.sdur[i] = 0;
        g_furnace.in_id = src[k++]; g_furnace.in_n = src[k++];
        g_furnace.fuel = src[k++]; g_furnace.progress = src[k++]; g_furnace.smelted = src[k++];
        g_furnace.out_id = src[k++]; g_furnace.out_n = src[k++];
        int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
        wcui_opt_set(d, so, se, f);
        ui_fix_state();
        return need5;
    }
    if (n < old_need) return 0;
    /* legacy aggregate blob (save version 4) */
    int k = 0;
    int cnt[WC_ITEM_COUNT], hot[WC_HOTBAR_N], chest[WC_ITEM_COUNT];
    for (int i = 0; i < WC_ITEM_COUNT; i++) cnt[i] = src[k++];
    for (int i = 0; i < WC_HOTBAR_N; i++) hot[i] = src[k++];
    int sel = src[k++];
    for (int i = 0; i < WC_ITEM_COUNT; i++) chest[i] = src[k++];
    int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, so, se, f);
    int fi = src[k++], fn = src[k++], fu = src[k++], fp = src[k++], fs = src[k++];
    ui_from_counts(cnt, WC_ITEM_COUNT, hot, sel, 0, 0);
    g_chest.clear();
    for (int id = 1; id < WC_ITEM_COUNT; id++) {
        int left = chest[id], cap = stack_max(id);
        while (left > 0) {
            int put = left > cap ? cap : left;
            int placed = 0;
            for (int s = 0; s < WC_CHEST_N && put > 0; s++)
                if (g_chest.sid[s] == 0 || g_chest.sn[s] == 0) {
                    int q = put > cap ? cap : put;
                    g_chest.sid[s] = id; g_chest.sn[s] = q; put -= q; placed += q;
                }
            if (!placed) break;
            left -= placed;
        }
    }
    for (int i = 0; i < 9; i++) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
    g_cur_id = 0; g_cur_n = 0;
    ui_fix_furnace_tail(fi, fn, fu, fp, fs);
    ui_fix_state();
    return old_need;
}
int wcui_export_size(void) { return 1 + WC_INV_SLOTS * 4 + 1 + 18 + 2 + WC_CHEST_N * 2 + 7 + 4 + 12 + 1; }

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
    int cnt[WC_ITEM_COUNT], hot[WC_HOTBAR_N], chest[WC_ITEM_COUNT];
    for (int i = 0; i < WC_ITEM_COUNT; i++) cnt[i] = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) chest[i] = 0;
    for (int i = 0; i < V4_ITEMS; i++) {
        int id = wcui_v4_item(i);
        if (id < WC_ITEM_COUNT) cnt[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int id = wcui_v4_item(src[k++]);
        hot[i] = (id >= 0 && id < WC_ITEM_COUNT) ? id : 0;
    }
    int sel = src[k++];
    for (int i = 0; i < V4_ITEMS; i++) {
        int id = wcui_v4_item(i);
        if (id < WC_ITEM_COUNT) chest[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_ITEM_COUNT; i++) if (chest[i] < 0) chest[i] = 0;
    int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, so, se, f);
    int fi = wcui_v4_item(src[k++]), fn = src[k++], fu = src[k++], fp = src[k++], fs = src[k++];
    ui_from_counts(cnt, WC_ITEM_COUNT, hot, sel, 0, 0);
    g_chest.clear();
    for (int id = 1; id < WC_ITEM_COUNT; id++) {
        int left = chest[id], cap = stack_max(id);
        while (left > 0) {
            int put = left > cap ? cap : left;
            int placed = 0;
            for (int s = 0; s < WC_CHEST_N && put > 0; s++)
                if (g_chest.sid[s] == 0 || g_chest.sn[s] == 0) {
                    int q = put > cap ? cap : put;
                    g_chest.sid[s] = id; g_chest.sn[s] = q; put -= q; placed += q;
                }
            if (!placed) break;
            left -= placed;
        }
    }
    for (int i = 0; i < 9; i++) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
    g_cur_id = 0; g_cur_n = 0;
    ui_fix_furnace_tail(fi, fn, fu, fp, fs);
    ui_fix_state();
    return need;
}
int wcui_import_old(const int *src, int n)
{
    enum { OLD_ITEMS = 52 };
    int need = OLD_ITEMS + WC_HOTBAR_N + 1 + OLD_ITEMS + 4 + 5;
    if (n < need || !src) return 0;
    int k = 0;
    int cnt[WC_ITEM_COUNT], hot[WC_HOTBAR_N], chest[WC_ITEM_COUNT];
    for (int i = 0; i < WC_ITEM_COUNT; i++) cnt[i] = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) chest[i] = 0;
    for (int i = 0; i < OLD_ITEMS; i++) {
        int id = wcui_old_item(i);
        if (id < WC_ITEM_COUNT) cnt[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        int id = wcui_old_item(src[k++]);
        hot[i] = (id >= 0 && id < WC_ITEM_COUNT) ? id : 0;
    }
    int sel = src[k++];
    for (int i = 0; i < OLD_ITEMS; i++) {
        int id = wcui_old_item(i);
        if (id < WC_ITEM_COUNT) chest[id] = src[k];
        k++;
    }
    for (int i = 0; i < WC_ITEM_COUNT; i++) if (chest[i] < 0) chest[i] = 0;
    int d = src[k++], so = src[k++], se = src[k++], f = src[k++];
    wcui_opt_set(d, so, se, f);
    int fi = wcui_old_item(src[k++]), fn = src[k++], fu = src[k++], fp = src[k++], fs = src[k++];
    ui_from_counts(cnt, WC_ITEM_COUNT, hot, sel, 0, 0);
    g_chest.clear();
    for (int id = 1; id < WC_ITEM_COUNT; id++) {
        int left = chest[id], cap = stack_max(id);
        while (left > 0) {
            int put = left > cap ? cap : left;
            int placed = 0;
            for (int s = 0; s < WC_CHEST_N && put > 0; s++)
                if (g_chest.sid[s] == 0 || g_chest.sn[s] == 0) {
                    int q = put > cap ? cap : put;
                    g_chest.sid[s] = id; g_chest.sn[s] = q; put -= q; placed += q;
                }
            if (!placed) break;
            left -= placed;
        }
    }
    for (int i = 0; i < 9; i++) { g_grid_id[i] = 0; g_grid_n[i] = 0; }
    g_cur_id = 0; g_cur_n = 0;
    ui_fix_furnace_tail(fi, fn, fu, fp, fs);
    ui_fix_state();
    return need;
}

/* Mouse press inside a container screen: pick / place / craft / start drag.
 * Returns WC_ACT_CRAFT_RECIPE when the click took a crafting result. */
int wcui_container_click(int mx, int my, int button, int x, int y, int w, int h)
{
    int right = (button == 2);
    g_mx = mx; g_my = my;
    container_layout(x, y, w, h);
    if (g_screen == WC_SC_ENCHANT) {
        /* click on one of the three offer buttons: buy it when affordable */
        for (int row = 0; row < 3; row++) {
            int ox, oy, ow, oh;
            g_ench_offer_rect(row, g_px, g_py, &ox, &oy, &ow, &oh);
            if (hit(mx, my, ox, oy, ow, oh)) {
                if (ench_try_buy(row)) return WC_ACT_ENCHANT;
                return WC_ACT_NONE;
            }
        }
    }
    int idx = slot_at(mx, my);
    if (idx < 0) return WC_ACT_NONE;
    g_ench_bought = 0;
    int crafted = act_slot(&g_slots[idx], right);
    if (g_ench_bought) return WC_ACT_ENCHANT;
    if (!crafted && g_slots[idx].kind != SK_OUT && g_slots[idx].kind != SK_FFUEL &&
        g_slots[idx].kind != SK_FIN && g_slots[idx].kind != SK_FOUT) {
        g_drag_on = 1; g_drag_from = idx; g_drag_right = right; g_drag_moved = 0;
    } else {
        g_drag_on = 0; g_drag_from = -1; g_drag_moved = 0;
    }
    return crafted ? WC_ACT_CRAFT_RECIPE : WC_ACT_NONE;
}

/* Called from the kernel frame loop while a container screen is open.
 * A drag only drops when the pointer was seen over another slot while the
 * button was held down. The release alone is not enough: a fast click can
 * be released and moved away between two frames, and the button state alone
 * would then drop the stack on the next slot the pointer reached (the grid
 * was filled with phantom stacks that way). */
void wcui_mouse_frame(int mx, int my, int left, int right)
{
    g_mx = mx; g_my = my;
    if (!g_drag_on) return;
    if (left || right) {
        int idx = slot_at(mx, my);
        if (idx != g_drag_from) g_drag_moved = 1;
        return;
    }
    g_drag_on = 0;
    int idx = slot_at(mx, my);
    if (g_drag_moved && idx >= 0 && idx != g_drag_from && g_cur_id != 0) {
        int before_id = g_cur_id, before_n = g_cur_n;
        act_slot(&g_slots[idx], g_drag_right);
        if (g_cur_n != before_n || g_cur_id != before_id) slog_item("drag drop ", before_id);
    }
    g_drag_from = -1;
    g_drag_moved = 0;
}

/* Keyboard inside a container screen: 1-9 send the held stack to the hotbar
 * (or select the hotbar slot when the cursor is empty); W/A/S/D move a slot
 * cursor through the grid, Space/Entree act like a left click on that slot
 * (pick, place, craft) and X like a right click (place one). Returns 1 when
 * the key crafted a recipe result. */
int wcui_key(int ch)
{
    if (g_screen != WC_SC_INV && g_screen != WC_SC_CRAFT && g_screen != WC_SC_CHEST &&
        g_screen != WC_SC_FURNACE && g_screen != WC_SC_ENCHANT) return 0;
    if (ch >= '1' && ch <= '9') {
        int i = ch - '1';
        if (g_cur_id > 0) {
            int dst = 27 + i;
            int tid = g_inv.sid[dst], tn = g_inv.sn[dst];
            g_inv.sid[dst] = g_cur_id; g_inv.sn[dst] = g_cur_n;
            g_cur_id = tid; g_cur_n = tn;
            if (g_cur_n <= 0) { g_cur_n = 0; g_cur_id = 0; }
            slog_item("hotbar slot ", g_inv.sid[dst]);
        } else {
            g_inv.select(i);
        }
        return 0;
    }
    container_layout(0, 0, 352, 332);
    /* previous slot: W/A on a US keyboard, Z/Q on an AZERTY one; next slot:
     * S/D. Panel order is grid, result, storage, hotbar, and the reverse key
     * always comes back to the same slot. */
    int dir = (ch == 'w' || ch == 'z' || ch == 'a' || ch == 'q') ? -1 :
              (ch == 's' || ch == 'd') ? 1 : 0;
    if (dir) {
        if (g_kb < 0 || g_kb >= g_nslots) {
            g_kb = 0;
            for (int i = 0; i < g_nslots; i++)
                if (g_slots[i].kind == SK_INV && g_slots[i].idx == 27 + g_inv.sel) { g_kb = i; break; }
        } else {
            g_kb += dir;
            if (g_kb < 0) g_kb = g_nslots - 1;
            if (g_kb >= g_nslots) g_kb = 0;
        }
        slog_key_slot();
        return 0;
    }
    if (g_kb >= 0 && g_kb < g_nslots &&
        (ch == ' ' || ch == '\n' || ch == '\r' || ch == 'x' || ch == 'X')) {
        int crafted = act_slot(&g_slots[g_kb], ch == 'x' || ch == 'X');
        slog_key_slot();
        return crafted;
    }
    return 0;
}

} /* extern "C" */
