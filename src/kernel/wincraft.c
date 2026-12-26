/* WindClone — WinCraft: voxel world, 3D renderer, player, mobs, sounds.
 *
 * The world is a fixed 128 x 64 x 128 block grid generated from a seed: hills,
 * trees, water, sand, ores and underground caves. Rendering is a fixed-point
 * (Q16.16, no FPU) 3D DDA ray caster into a 256-column internal buffer that is
 * nearest-neighbour scaled to the window, with a depth buffer for the block
 * highlight outline and the mob billboards. Textures are 16x16 procedural
 * tiles (original artwork, no Mojang files), as are the mob sprites, the item
 * icons, the sounds and the soft background music.
 *
 * Menus, inventory, recipes, chest and HUD are in wincraft_ui.cpp (C++).
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "wincraft.h"
#include "wincraft_survival.h"
#include "wincraft_biomes.h"
#include "wincraft_caves.h"
#include "wincraft_items.h"
#include "gfx.h"
#include "mouse.h"
#include "keyboard.h"
#include "serial.h"
#include "timer.h"
#include "string.h"
#include "state.h"
#include "vfs.h"
#include "audio.h"

/* ---- C++ interface hooks (wincraft_ui.cpp) ----------------------------- */
extern void wcui_init(void);
extern void wcui_reset_kit(void);
extern void wcui_set_mouse(int mx, int my);
extern int  wcui_screen(void);
extern void wcui_set_screen(int s);
extern void wcui_draw_screen(int screen, int x, int y, int w, int h,
                             int health, int hunger, int night);
extern void wcui_draw_hud(int x, int y, int w, int h, int health, int hunger,
                          int night, int show_cross);
extern int  wcui_click(int mx, int my, int button, int x, int y, int w, int h);
extern int  wcui_action_arg(void);
extern int  wcui_try_craft(int idx);
extern int  wcui_inv_count(int id);
extern void wcui_inv_add(int id, int n);
extern int  wcui_inv_take(int id, int n);
extern int  wcui_hotbar_item(int i);
extern int  wcui_hotbar_sel(void);
extern void wcui_select_slot(int i);
extern void wcui_wheel(int d);
extern int  wcui_selected_item(void);
extern void wcui_select_item_for_slot(int item);
extern int  wcui_eat_selected(void);
extern const char *wcui_item_name(int id);
extern int  wcui_chest_count(int id);
extern void wcui_chest_clear(void);
extern int  wcui_furnace_tick(int steps);
extern void wcui_furnace_clear(void);
extern int  wcui_mine_ticks(int hard);
extern int  wcui_mine_tool(void);
extern int  wcui_opt_distance(void);
extern int  wcui_opt_sound(void);
extern int  wcui_opt_sensitivity(void);
extern int  wcui_opt_fov(void);
extern void wcui_opt_set(int dist, int sound, int sens, int fov);
extern void wcui_opt_set_sound(int on);
extern int  wcui_export(int *dst, int cap);
extern int  wcui_import(const int *src, int n);
extern int  wcui_export_size(void);
extern void wcui_set_biome(const char *name);
extern int  wcui_inv_total(void);
extern int  wcui_chest_total(void);
extern int  wcui_furnace_smelted(void);

/* ---- logging helpers --------------------------------------------------- */
void wincraft_log(const char *msg)
{
    serial_write("wincraft: ");
    serial_write(msg);
    serial_write("\n");
}

static void log_str(const char *a, const char *b)
{
    serial_write("wincraft: ");
    serial_write(a);
    serial_write(b);
    serial_write("\n");
}


/* ---- fixed point ------------------------------------------------------- */
#define FQ 65536
typedef int32_t fix;
static inline fix fmul(fix a, fix b) { return (fix)(((int64_t)a * b) >> 16); }
static inline fix fdiv(fix a, fix b) { return b ? (fix)(((int64_t)a << 16) / b) : 0; }

static int qsin(int a)
{
    int x = (a & 1023) * 64;             /* -32768..32767 after wrap */
    if (x > 32767) x -= 65536;
    int ax = x < 0 ? -x : x;
    int y = 8 * x - (int)(((int64_t)x * ax) / 4096);
    if (y > 65536) y = 65536;
    if (y < -65536) y = -65536;
    return y;
}
static int qcos(int a) { return qsin(a + 256); }

static uint64_t isqrt64(uint64_t n)
{
    uint64_t r = 0, bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= r + bit) { n -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

/* ---- world ------------------------------------------------------------- */
#define WX 128
#define WZ 128
#define WY 64
#define SEA_LEVEL 22
static uint8_t world[WX * WY * WZ];
static uint8_t biome_map[WX * WZ];       /* biome id per column (step 13) */
static int biome_counts[WC_BIOME_COUNT];
static int cave_air_count, cave_lava_count;   /* step 14 generation stats */
static int ore_counts[WC_ORE_KINDS];
static inline int widx(int x, int y, int z) { return (y * WZ + z) * WX + x; }

/* tile ids in the procedural 16x16 atlas */
enum {
    T_GRASS_TOP, T_GRASS_SIDE, T_DIRT, T_STONE, T_COBBLE, T_SAND,
    T_SANDSTONE_TOP, T_SANDSTONE_SIDE, T_GRAVEL, T_LOG_TOP, T_LOG_SIDE,
    T_LEAVES, T_PLANKS, T_WATER, T_LAVA, T_BEDROCK, T_COAL_ORE, T_IRON_ORE,
    T_GOLD_ORE, T_DIAMOND_ORE, T_REDSTONE_ORE, T_CRAFT_TOP, T_CRAFT_SIDE,
    T_FURNACE_FRONT, T_FURNACE_SIDE, T_FURNACE_TOP, T_CHEST_FRONT,
    T_CHEST_SIDE, T_CHEST_TOP, T_TORCH, T_GLASS, T_BRICK, T_MOSSY, T_SNOW,
    T_ICE, T_CACTUS_TOP, T_CACTUS_SIDE, T_TALL_GRASS, T_FLOWER, T_WOOL,
    T_BOOKSHELF, T_TNT_SIDE, T_TNT_TOP, T_PUMPKIN_SIDE, T_PUMPKIN_TOP,
    /* step 15: wood variants */
    T_BIRCH_LOG_SIDE, T_BIRCH_LOG_TOP, T_BIRCH_LEAVES,
    T_SPRUCE_LOG_SIDE, T_SPRUCE_LOG_TOP, T_SPRUCE_LEAVES,
    T_ACACIA_LOG_SIDE, T_ACACIA_LOG_TOP, T_ACACIA_LEAVES,
    TEX_COUNT
};

struct blockdef {
    uint8_t top, side, bottom;
    uint8_t solid;
    int8_t hard;        /* -1 = unbreakable */
};
static const struct blockdef bdef[WC_BLOCK_COUNT] = {
    /* AIR */            { T_DIRT, T_DIRT, T_DIRT, 0, 0 },
    /* GRASS */          { T_GRASS_TOP, T_GRASS_SIDE, T_DIRT, 1, 6 },
    /* DIRT */           { T_DIRT, T_DIRT, T_DIRT, 1, 5 },
    /* STONE */          { T_STONE, T_STONE, T_STONE, 1, 15 },
    /* COBBLESTONE */    { T_COBBLE, T_COBBLE, T_COBBLE, 1, 15 },
    /* SAND */           { T_SAND, T_SAND, T_SAND, 1, 4 },
    /* SANDSTONE */      { T_SANDSTONE_TOP, T_SANDSTONE_SIDE, T_SANDSTONE_TOP, 1, 8 },
    /* GRAVEL */         { T_GRAVEL, T_GRAVEL, T_GRAVEL, 1, 5 },
    /* OAK_LOG */        { T_LOG_TOP, T_LOG_SIDE, T_LOG_TOP, 1, 7 },
    /* OAK_LEAVES */     { T_LEAVES, T_LEAVES, T_LEAVES, 1, 3 },
    /* PLANKS */         { T_PLANKS, T_PLANKS, T_PLANKS, 1, 6 },
    /* WATER */          { T_WATER, T_WATER, T_WATER, 0, 0 },
    /* LAVA */           { T_LAVA, T_LAVA, T_LAVA, 0, 0 },
    /* BEDROCK */        { T_BEDROCK, T_BEDROCK, T_BEDROCK, 1, -1 },
    /* COAL_ORE */       { T_COAL_ORE, T_COAL_ORE, T_COAL_ORE, 1, 20 },
    /* IRON_ORE */       { T_IRON_ORE, T_IRON_ORE, T_IRON_ORE, 1, 25 },
    /* GOLD_ORE */       { T_GOLD_ORE, T_GOLD_ORE, T_GOLD_ORE, 1, 25 },
    /* DIAMOND_ORE */    { T_DIAMOND_ORE, T_DIAMOND_ORE, T_DIAMOND_ORE, 1, 30 },
    /* REDSTONE_ORE */   { T_REDSTONE_ORE, T_REDSTONE_ORE, T_REDSTONE_ORE, 1, 25 },
    /* CRAFTING_TABLE */ { T_CRAFT_TOP, T_CRAFT_SIDE, T_PLANKS, 1, 8 },
    /* FURNACE */        { T_FURNACE_TOP, T_FURNACE_FRONT, T_FURNACE_SIDE, 1, 10 },
    /* CHEST */          { T_CHEST_TOP, T_CHEST_FRONT, T_CHEST_SIDE, 1, 8 },
    /* TORCH */          { T_TORCH, T_TORCH, T_TORCH, 0, 1 },
    /* GLASS */          { T_GLASS, T_GLASS, T_GLASS, 1, 2 },
    /* BRICK */          { T_BRICK, T_BRICK, T_BRICK, 1, 10 },
    /* MOSSY_COBBLE */   { T_MOSSY, T_MOSSY, T_MOSSY, 1, 15 },
    /* SNOW */           { T_SNOW, T_SNOW, T_SNOW, 1, 3 },
    /* ICE */            { T_ICE, T_ICE, T_ICE, 1, 3 },
    /* CACTUS */         { T_CACTUS_TOP, T_CACTUS_SIDE, T_CACTUS_TOP, 1, 3 },
    /* TALL_GRASS */     { T_TALL_GRASS, T_TALL_GRASS, T_TALL_GRASS, 0, 1 },
    /* FLOWER */         { T_FLOWER, T_FLOWER, T_FLOWER, 1, 1 },
    /* WHITE_WOOL */     { T_WOOL, T_WOOL, T_WOOL, 1, 3 },
    /* BOOKSHELF */      { T_PLANKS, T_BOOKSHELF, T_PLANKS, 1, 6 },
    /* TNT */            { T_TNT_TOP, T_TNT_SIDE, T_TNT_SIDE, 1, 3 },
    /* PUMPKIN */        { T_PUMPKIN_TOP, T_PUMPKIN_SIDE, T_PUMPKIN_SIDE, 1, 5 },
    /* BIRCH_LOG */      { T_BIRCH_LOG_TOP, T_BIRCH_LOG_SIDE, T_BIRCH_LOG_TOP, 1, 5 },
    /* BIRCH_LEAVES */   { T_BIRCH_LEAVES, T_BIRCH_LEAVES, T_BIRCH_LEAVES, 1, 1 },
    /* SPRUCE_LOG */     { T_SPRUCE_LOG_TOP, T_SPRUCE_LOG_SIDE, T_SPRUCE_LOG_TOP, 1, 5 },
    /* SPRUCE_LEAVES */  { T_SPRUCE_LEAVES, T_SPRUCE_LEAVES, T_SPRUCE_LEAVES, 1, 1 },
    /* ACACIA_LOG */     { T_ACACIA_LOG_TOP, T_ACACIA_LOG_SIDE, T_ACACIA_LOG_TOP, 1, 5 },
    /* ACACIA_LEAVES */  { T_ACACIA_LEAVES, T_ACACIA_LEAVES, T_ACACIA_LEAVES, 1, 1 }
};

static uint32_t hash_u32(uint32_t x, uint32_t y, uint32_t z, uint32_t s)
{
    uint32_t h = x * 374761393u + y * 668265263u + z * 1274126177u + s * 2246822519u;
    h ^= h >> 15; h *= 2246822519u;
    h ^= h >> 13; h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

static int noise2(int x, int z, int scale, uint32_t seed)
{
    int fx = (x * 256) / scale, fz = (z * 256) / scale;
    int gx = fx >> 8, gz = fz >> 8;
    int tx = fx & 255, tz = fz & 255;
    uint32_t h;
    h = hash_u32((uint32_t)gx, (uint32_t)gz, 0, seed);
    int v00 = (int)(h >> 24);
    h = hash_u32((uint32_t)(gx + 1), (uint32_t)gz, 0, seed);
    int v10 = (int)(h >> 24);
    h = hash_u32((uint32_t)gx, (uint32_t)(gz + 1), 0, seed);
    int v01 = (int)(h >> 24);
    h = hash_u32((uint32_t)(gx + 1), (uint32_t)(gz + 1), 0, seed);
    int v11 = (int)(h >> 24);
    int wx = (tx * tx * (768 - 2 * tx)) >> 16;
    int wz = (tz * tz * (768 - 2 * tz)) >> 16;
    int a = v00 + (((v10 - v00) * wx) >> 8);
    int b = v01 + (((v11 - v01) * wx) >> 8);
    int v = a + (((b - a) * wz) >> 8);
    return v - 128;
}

static int noise3(int x, int y, int z, int scale, uint32_t seed)
{
    int fx = (x * 256) / scale, fy = (y * 256) / scale, fz = (z * 256) / scale;
    int gx = fx >> 8, gy = fy >> 8, gz = fz >> 8;
    int tx = fx & 255, ty = fy & 255, tz = fz & 255;
    int v[8];
    for (int i = 0; i < 8; i++) {
        int dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
        v[i] = (int)(hash_u32((uint32_t)(gx + dx), (uint32_t)(gy + dy),
                              (uint32_t)(gz + dz), seed) >> 24);
    }
    int wx = (tx * tx * (768 - 2 * tx)) >> 16;
    int wy = (ty * ty * (768 - 2 * ty)) >> 16;
    int wz = (tz * tz * (768 - 2 * tz)) >> 16;
    int x00 = v[0] + (((v[1] - v[0]) * wx) >> 8);
    int x10 = v[2] + (((v[3] - v[2]) * wx) >> 8);
    int x01 = v[4] + (((v[5] - v[4]) * wx) >> 8);
    int x11 = v[6] + (((v[7] - v[6]) * wx) >> 8);
    int y0 = x00 + (((x10 - x00) * wy) >> 8);
    int y1 = x01 + (((x11 - x01) * wy) >> 8);
    int val = y0 + (((y1 - y0) * wz) >> 8);
    return val - 128;
}

static int terrain_height(int x, int z, uint32_t seed)
{
    int h = 26 + (noise2(x, z, 64, seed) * 8) / 64
              + (noise2(x, z, 24, seed + 17) * 3) / 64;
    int dx = x - WX / 2, dz = z - WZ / 2;
    int d = dx * dx + dz * dz;
    if (d < 64) h += (8 - (d >> 3));      /* spawn area stays dry land */
    if (h < 6) h = 6;
    if (h > WY - 12) h = WY - 12;
    return h;
}

static int top_solid(int x, int z)
{
    if (x < 0) x = 0;
    if (x >= WX) x = WX - 1;
    if (z < 0) z = 0;
    if (z >= WZ) z = WZ - 1;
    for (int y = WY - 1; y >= 0; y--) {
        uint8_t b = world[widx(x, y, z)];
        if (b != WC_B_AIR && bdef[b].solid) return y;
    }
    return 0;
}

static int tree_counts[WC_WOOD_COUNT];
static void put_leaf(int x, int y, int z, uint8_t leaf)
{
    if (x < 0 || x >= WX || z < 0 || z >= WZ || y < 0 || y >= WY) return;
    if (world[widx(x, y, z)] == WC_B_AIR) world[widx(x, y, z)] = leaf;
}
/* step 15: one tree shape per wood kind. */
static void put_tree(int x, int top, int z, uint32_t seed, int wood)
{
    uint8_t logb = WC_B_OAK_LOG, leafb = WC_B_OAK_LEAVES;
    int h = 4 + (int)(hash_u32((uint32_t)x, (uint32_t)z, 7, seed) & 1);
    if (wood == WC_WOOD_BIRCH) {
        logb = WC_B_BIRCH_LOG; leafb = WC_B_BIRCH_LEAVES;
        h = 5 + (int)(hash_u32((uint32_t)x, (uint32_t)z, 7, seed) & 1);
    } else if (wood == WC_WOOD_SPRUCE) {
        logb = WC_B_SPRUCE_LOG; leafb = WC_B_SPRUCE_LEAVES;
        h = 6 + (int)(hash_u32((uint32_t)x, (uint32_t)z, 7, seed) & 1);
    } else if (wood == WC_WOOD_ACACIA) {
        logb = WC_B_ACACIA_LOG; leafb = WC_B_ACACIA_LEAVES;
        h = 3 + (int)(hash_u32((uint32_t)x, (uint32_t)z, 7, seed) & 1);
    }
    for (int i = 1; i <= h && top + i < WY; i++)
        world[widx(x, top + i, z)] = logb;
    int cy = top + h;
    if (wood == WC_WOOD_ACACIA) {
        /* flat savanna crown: 5x5 slab under a 3x3 top */
        for (int dy = 0; dy <= 1; dy++) {
            int r = dy == 0 ? 2 : 1;
            for (int dx = -r; dx <= r; dx++)
                for (int dz = -r; dz <= r; dz++) {
                    if (dx == 0 && dz == 0 && dy == 0) continue;
                    if ((dx == r || dx == -r) && (dz == r || dz == -r) &&
                        (dy > 0 || (hash_u32((uint32_t)(x + dx), (uint32_t)(z + dz),
                                             14, seed) & 1))) continue;
                    put_leaf(x + dx, cy + dy, z + dz, leafb);
                }
        }
        return;
    }
    if (wood == WC_WOOD_SPRUCE) {
        /* cone: narrow at the top, wider at the bottom */
        for (int dy = 2; dy >= -1; dy--) {
            int r = dy == 2 ? 0 : (dy == 1 ? 1 : 2);
            for (int dx = -r; dx <= r; dx++)
                for (int dz = -r; dz <= r; dz++) {
                    if (dx == 0 && dz == 0 && dy <= 0) continue;
                    if (r == 2 && (dx == r || dx == -r) && (dz == r || dz == -r)) continue;
                    put_leaf(x + dx, cy + dy, z + dz, leafb);
                }
        }
        return;
    }
    /* oak / birch: rounded crown (birch is a little sparser) */
    for (int dy = -1; dy <= 2; dy++) {
        int r = (dy <= 0) ? 2 : (dy == 1 ? 2 : 1);
        for (int dx = -r; dx <= r; dx++) {
            for (int dz = -r; dz <= r; dz++) {
                if (dx == 0 && dz == 0 && dy < 2) continue;
                if ((dx == r || dx == -r) && (dz == r || dz == -r)) {
                    uint32_t hh = hash_u32((uint32_t)(x + dx), (uint32_t)(z + dz),
                                           (uint32_t)(dy + 8), seed);
                    if ((hh & 3) == 0 || (wood == WC_WOOD_BIRCH && (hh & 4))) continue;
                }
                put_leaf(x + dx, cy + dy, z + dz, leafb);
            }
        }
    }
}

static void gen_world(uint32_t seed)
{
    memset(world, 0, sizeof world);
    memset(biome_counts, 0, sizeof biome_counts);
    memset(ore_counts, 0, sizeof ore_counts);
    cave_air_count = 0; cave_lava_count = 0;
    memset(tree_counts, 0, sizeof tree_counts);
    for (int z = 0; z < WZ; z++) {
        for (int x = 0; x < WX; x++) {
            /* step 13: climate from temperature and humidity noise. The
             * climate shapes the height (snowy ridges, desert dunes), then
             * the final height picks the biome (water and shore first). */
            int th = terrain_height(x, z, seed);
            int temp = noise2(x, z, 48, seed + 31);
            int humid = noise2(x, z, 56, seed + 47);
            int climate = wc_biome_climate(temp, humid);
            int hmod = th;
            if (climate == WC_BIOME_SNOW)
                hmod += 2 + (noise2(x, z, 20, seed + 61) * 4) / 128;
            else if (climate == WC_BIOME_DESERT)
                hmod += (noise2(x, z, 16, seed + 71) * 3) / 128;
            else if (climate == WC_BIOME_FOREST)
                hmod += 1;
            if (hmod < 6) hmod = 6;
            if (hmod > WY - 12) hmod = WY - 12;
            int h = hmod;
            int biome = wc_biome_classify(h, temp, humid, SEA_LEVEL);
            const struct wc_biome_info *bi = &wc_biomes[biome];
            biome_map[z * WX + x] = (uint8_t)biome;
            biome_counts[biome]++;
            for (int y = 0; y <= h; y++) {
                uint8_t b;
                if (y == 0) b = WC_B_BEDROCK;
                else if (y < h - bi->filler_depth) b = WC_B_STONE;
                else if (y < h) b = (uint8_t)bi->filler;
                else b = (uint8_t)bi->surface;
                world[widx(x, y, z)] = b;
            }
            /* step 14: caves from two crossing tunnel noise fields and a
             * deep cavern field; lava lakes below Y 7, closed roof, see
             * wincraft_caves.h. */
            for (int y = 2; y <= h - 2; y++) {
                int ch = noise3(x, y, z, 12, seed + 99);
                int t1 = noise3(x, y, z, 26, seed + 123);
                int t2 = (wc_cave_abs(t1) < 8) ? noise3(x, y, z, 26, seed + 157) : 100;
                int cv = wc_cave_carve(ch, t1, t2, y, h);
                if (cv == WC_CAVE_NONE) continue;
                if (cv == WC_CAVE_LAVA) {
                    world[widx(x, y, z)] = WC_B_LAVA;
                    cave_lava_count++;
                } else {
                    world[widx(x, y, z)] = WC_B_AIR;
                    cave_air_count++;
                }
            }
            /* ores by depth in what is still stone (wincraft_caves.h) */
            for (int y = 1; y < h - 4 && y < 40; y++) {
                if (world[widx(x, y, z)] != WC_B_STONE) continue;
                int ob = wc_ore_at(x, y, z, seed + 5);
                if (!ob) continue;
                world[widx(x, y, z)] = (uint8_t)ob;
                for (int k = 0; k < WC_ORE_KINDS; k++)
                    if (wc_ores[k].block == ob) ore_counts[k]++;
            }
            /* water up to sea level; frozen in the snowy climate */
            if (h < SEA_LEVEL) {
                for (int y = h + 1; y <= SEA_LEVEL; y++)
                    world[widx(x, y, z)] = WC_B_WATER;
                if (climate == WC_BIOME_SNOW)
                    world[widx(x, SEA_LEVEL, z)] = WC_B_ICE;
                if (world[widx(x, h, z)] == WC_B_SAND &&
                    (hash_u32((uint32_t)x, (uint32_t)z, 3, seed) & 7) == 0)
                    world[widx(x, h, z)] = WC_B_GRAVEL;
            }
        }
    }
    /* trees and plants on top of the terrain, density from the biome */
    for (int z = 4; z < WZ - 4; z += 3) {
        for (int x = 4; x < WX - 4; x += 3) {
            int biome = biome_map[z * WX + x];
            const struct wc_biome_info *bi = &wc_biomes[biome];
            uint32_t r = hash_u32((uint32_t)x, (uint32_t)z, 11, seed);
            int top = top_solid(x, z);
            uint8_t tb = world[widx(x, top, z)];
            int can_tree = (biome == WC_BIOME_PLAINS || biome == WC_BIOME_FOREST ||
                            biome == WC_BIOME_SNOW || biome == WC_BIOME_DESERT);
            if (can_tree && (int)(r % 100) < bi->tree_pct && tb == bi->surface &&
                top > SEA_LEVEL + 1 && top < WY - 12) {
                int dx = x - WX / 2, dz = z - WZ / 2;
                if (dx * dx + dz * dz > 25) {
                    int wood = wc_wood_for_biome(biome, (int)((r >> 20) & 127));
                    put_tree(x, top, z, seed, wood);
                    tree_counts[wood]++;
                }
            } else if (tb == WC_B_GRASS && (int)((r >> 8) % 100) < bi->plant_pct) {
                uint8_t p = (int)((r >> 16) % 100) < bi->flower_pct
                                ? WC_B_FLOWER : WC_B_TALL_GRASS;
                if (top + 1 < WY && world[widx(x, top + 1, z)] == WC_B_AIR)
                    world[widx(x, top + 1, z)] = p;
            } else if (tb == WC_B_SAND && (int)((r >> 8) % 100) < bi->cactus_pct &&
                       top > SEA_LEVEL) {
                int ch = 2 + (int)((r >> 20) & 1);
                for (int i = 1; i <= ch && top + i < WY; i++)
                    if (world[widx(x, top + i, z)] == WC_B_AIR)
                        world[widx(x, top + i, z)] = WC_B_CACTUS;
            }
        }
    }
}

/* Serial evidence of the caves and ores of a generated world. */
static void log_caves_ores(void)
{
    serial_write("wincraft: caves air=");
    serial_write_dec((uint64_t)cave_air_count);
    serial_write(" lava=");
    serial_write_dec((uint64_t)cave_lava_count);
    serial_write("\n");
    serial_write("wincraft: ores");
    for (int i = 0; i < WC_ORE_KINDS; i++) {
        serial_write(" ");
        serial_write(wc_ores[i].name);
        serial_write("=");
        serial_write_dec((uint64_t)ore_counts[i]);
    }
    serial_write("\n");
}

/* Serial evidence of the trees of a generated world, one count per wood. */
static void log_trees(void)
{
    static const char *names[WC_WOOD_COUNT] = { "oak", "birch", "spruce", "acacia" };
    serial_write("wincraft: trees");
    for (int i = 0; i < WC_WOOD_COUNT; i++) {
        serial_write(" ");
        serial_write(names[i]);
        serial_write("=");
        serial_write_dec((uint64_t)tree_counts[i]);
    }
    serial_write("\n");
}

/* Serial evidence of the biome map: one count per biome of the world. */
static void log_biomes(void)
{
    serial_write("wincraft: biomes");
    for (int i = 0; i < WC_BIOME_COUNT; i++) {
        serial_write(" ");
        serial_write(wc_biomes[i].name);
        serial_write("=");
        serial_write_dec((uint64_t)biome_counts[i]);
    }
    serial_write("\n");
}

static inline uint8_t get_block(int x, int y, int z)
{
    if (x < 0 || x >= WX || y < 0 || y >= WY || z < 0 || z >= WZ) return WC_B_AIR;
    return world[widx(x, y, z)];
}
static inline void set_block_raw(int x, int y, int z, uint8_t b)
{
    if (x < 0 || x >= WX || y < 0 || y >= WY || z < 0 || z >= WZ) return;
    world[widx(x, y, z)] = b;
}

struct editrec { int16_t x, y, z; uint8_t b; };
#define MAX_EDITS 2048
static struct editrec edits[MAX_EDITS];
static int edit_count;
static uint32_t world_seed = 12345;

static void record_edit(int x, int y, int z, uint8_t b)
{
    for (int i = 0; i < edit_count; i++)
        if (edits[i].x == x && edits[i].y == y && edits[i].z == z) { edits[i].b = b; return; }
    if (edit_count >= MAX_EDITS) edit_count = MAX_EDITS - 1;
    edits[edit_count].x = (int16_t)x; edits[edit_count].y = (int16_t)y;
    edits[edit_count].z = (int16_t)z; edits[edit_count].b = b;
    edit_count++;
}

/* ---- block light (step 14) --------------------------------------------- */
/* sky_light: light from the open sky, 15 straight from the sky and -1 per
 * block sideways/up, 15 straight down through open air (Minecraft rule).
 * block_light: light of torches (14) and lava (15), -1 per block.
 * Both propagate by breadth-first search inside the rebuilt box and stop
 * at opaque blocks (rays sample the cell in front of the face they hit). */
static uint8_t sky_light[WX * WY * WZ];
static uint8_t block_light[WX * WY * WZ];
static uint16_t sky_top[WX * WZ];
static fix day_light;            /* 0..255 in Q16 (set by compute_sky) */
#define LIGHT_MAX_TOP 15
#define LQ_SIZE (1 << 19)
static int32_t light_q[LQ_SIZE];

static int light_opaque(uint8_t b)
{
    return b != WC_B_AIR && bdef[b].solid && b != WC_B_GLASS;
}

static void light_compute_sky_top(int x, int z)
{
    int top = 0;
    for (int y = WY - 1; y >= 0; y--)
        if (light_opaque(world[widx(x, y, z)])) { top = y; break; }
    sky_top[z * WX + x] = (uint16_t)top;
}

static void light_region(int x0, int x1, int y0, int y1, int z0, int z1)
{
    if (x0 < 0) x0 = 0;
    if (x1 > WX - 1) x1 = WX - 1;
    if (y0 < 0) y0 = 0;
    if (y1 > WY - 1) y1 = WY - 1;
    if (z0 < 0) z0 = 0;
    if (z1 > WZ - 1) z1 = WZ - 1;
    int head = 0, tail = 0;
    for (int z = z0; z <= z1; z++)
        for (int x = x0; x <= x1; x++) {
            int top = sky_top[z * WX + x];
            for (int y = y0; y <= y1; y++) {
                int i = widx(x, y, z);
                block_light[i] = 0;
                sky_light[i] = 0;
                uint8_t b = world[i];
                int emit = wc_light_emit(b);
                if (emit) {
                    block_light[i] = (uint8_t)emit;
                    light_q[tail] = (int32_t)((x & 127) | (z << 7) | (y << 14));
                    tail = (tail + 1) & (LQ_SIZE - 1);
                } else if (!light_opaque(b) && y > top) {
                    sky_light[i] = LIGHT_MAX_TOP;
                }
            }
        }
    /* seed sky light into covered cells touching an open-sky cell */
    for (int z = z0; z <= z1; z++)
        for (int x = x0; x <= x1; x++) {
            for (int y = y0; y <= y1; y++) {
                int i = widx(x, y, z);
                if (!light_opaque(world[i]) && sky_light[i] == 0) {
                    /* open sky neighbour? */
                    int open = 0;
                    if (x > 0 && sky_light[widx(x - 1, y, z)] == LIGHT_MAX_TOP) open = 1;
                    if (x < WX - 1 && sky_light[widx(x + 1, y, z)] == LIGHT_MAX_TOP) open = 1;
                    if (z > 0 && sky_light[widx(x, y, z - 1)] == LIGHT_MAX_TOP) open = 1;
                    if (z < WZ - 1 && sky_light[widx(x, y, z + 1)] == LIGHT_MAX_TOP) open = 1;
                    if (open) {
                        sky_light[i] = LIGHT_MAX_TOP - 1;
                        light_q[tail] = (int32_t)((x & 127) | (z << 7) | (y << 14));
                        tail = (tail + 1) & (LQ_SIZE - 1);
                    }
                }
            }
        }
    static const int dx6[6] = { 1, -1, 0, 0, 0, 0 };
    static const int dy6[6] = { 0, 0, 1, -1, 0, 0 };
    static const int dz6[6] = { 0, 0, 0, 0, 1, -1 };
    while (head != tail) {
        int32_t p = light_q[head];
        head = (head + 1) & (LQ_SIZE - 1);
        int x = p & 127, z = (p >> 7) & 127, y = (p >> 14) & 63;
        int i = widx(x, y, z);
        int bl = block_light[i], sl = sky_light[i];
        if (bl <= 1 && sl == 0) continue;
        for (int d = 0; d < 6; d++) {
            int nx = x + dx6[d], ny = y + dy6[d], nz = z + dz6[d];
            if (nx < x0 || nx > x1 || ny < y0 || ny > y1 || nz < z0 || nz > z1) continue;
            int ni = widx(nx, ny, nz);
            if (light_opaque(world[ni])) continue;
            int changed = 0;
            if (bl > 1 && block_light[ni] < bl - 1) {
                block_light[ni] = (uint8_t)(bl - 1);
                changed = 1;
            }
            if (sl > 0) {
                int ns = (dy6[d] == -1 && sl == LIGHT_MAX_TOP) ? LIGHT_MAX_TOP : sl - 1;
                if (ns > sky_light[ni]) {
                    sky_light[ni] = (uint8_t)ns;
                    changed = 1;
                }
            }
            if (changed) {
                light_q[tail] = (int32_t)((nx & 127) | (nz << 7) | (ny << 14));
                tail = (tail + 1) & (LQ_SIZE - 1);
            }
        }
    }
}

/* Full rebuild, once per world creation or load. */
static void light_rebuild_all(void)
{
    for (int z = 0; z < WZ; z++)
        for (int x = 0; x < WX; x++)
            light_compute_sky_top(x, z);
    light_region(0, WX - 1, 0, WY - 1, 0, WZ - 1);
}

/* Local rebuild after one block edit: a light source reaches 15 blocks at
 * most, so a 16 block margin around the edit is exact at the edit cell. */
static void light_update_at(int x, int z)
{
    if (x < 0 || x >= WX || z < 0 || z >= WZ) return;
    light_compute_sky_top(x, z);
    light_region(x - 16, x + 16, 0, WY - 1, z - 16, z + 16);
}

/* Light colour (0..255 per channel) at a cell: cool sky light scaled by the
 * time of day, warm torch/lava light, never fully black. */
static void light_sample(int x, int y, int z, int *lr, int *lg, int *lb)
{
    int sky = 0, blk = 0;
    if (x >= 0 && x < WX && y >= 0 && y < WY && z >= 0 && z < WZ) {
        int i = widx(x, y, z);
        if (!light_opaque(world[i])) {
            sky = sky_light[i];
            blk = block_light[i];
        }
    }
    int dayl = (int)(day_light >> 16);
    int s = (sky * dayl) / LIGHT_MAX_TOP;
    int br = blk * 17, bg = blk * 15, bb = blk * 10;
    if (br > 255) br = 255;
    if (bg > 255) bg = 255;
    if (bb > 255) bb = 255;
    int r = s > 6 ? s : 6, g = s > 6 ? s : 6, b = (s + 8) > 6 ? (s + 8) : 6;
    if (br > r) r = br;
    if (bg > g) g = bg;
    if (bb > b) b = bb;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    *lr = r; *lg = g; *lb = b;
}

/* ---- procedural textures ---------------------------------------------- */
static uint32_t tex_atlas[TEX_COUNT][256];
static uint32_t item_tex[8][256];      /* 0 = transparent */
static uint32_t title_bg[256 * 256];
#define PANO_W 512
#define PANO_H 256
static uint32_t pano_bg[PANO_W * PANO_H];
static void build_pano(void);
static void build_cloud_map(void);

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static void tset(int t, int x, int y, int r, int g, int b)
{
    if (x < 0 || x >= 16 || y < 0 || y >= 16) return;
    tex_atlas[t][y * 16 + x] = ((uint32_t)clamp255(r) << 16) |
                                ((uint32_t)clamp255(g) << 8) | (uint32_t)clamp255(b);
}
static int thash(int x, int y, int s) { return (int)(hash_u32((uint32_t)x, (uint32_t)y, (uint32_t)s, 0x51ed270b) >> 24); }

static void tfill(int t, int r, int g, int b, int var, int seed)
{
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = ((thash(x, y, seed) - 128) * var) >> 7;
            tset(t, x, y, r + v, g + v, b + v);
        }
}

static void tcopy(int t, int src)
{
    for (int i = 0; i < 256; i++) tex_atlas[t][i] = tex_atlas[src][i];
}

static void tdark(int t, int x, int y, int amount)
{
    uint32_t c = tex_atlas[t][y * 16 + x];
    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
    tset(t, x, y, r - amount, g - amount, b - amount);
}

static void tlight(int t, int x, int y, int amount)
{
    uint32_t c = tex_atlas[t][y * 16 + x];
    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
    tset(t, x, y, r + amount, g + amount, b + amount);
}

static void tex_ore(int t, int r, int g, int b)
{
    tcopy(t, T_STONE);
    for (int y = 1; y < 15; y++)
        for (int x = 1; x < 15; x++)
            if (thash(x / 2, y / 2, t * 13) > 200 && thash(x, y, t) > 90)
                tset(t, x, y, r + thash(x, y, 3) / 8, g + thash(x, y, 5) / 8, b + thash(x, y, 7) / 8);
}

static void gen_textures(void)
{
    /* grass / dirt / stone family */
    tfill(T_GRASS_TOP, 86, 148, 60, 44, 1);
    for (int i = 0; i < 26; i++) {
        int x = thash(i, 1, 2) & 15, y = thash(i, 2, 3) & 15;
        tdark(T_GRASS_TOP, x, y, 28);
    }
    tfill(T_DIRT, 134, 96, 67, 38, 4);
    for (int i = 0; i < 18; i++) {
        int x = thash(i, 5, 6) & 15, y = thash(i, 7, 8) & 15;
        tdark(T_DIRT, x, y, 30);
    }
    tcopy(T_GRASS_SIDE, T_DIRT);
    for (int x = 0; x < 16; x++) {
        int edge = 3 + (thash(x, 9, 11) & 1);
        for (int y = 0; y < edge; y++) {
            int v = (thash(x, y, 12) - 128) / 4;
            tset(T_GRASS_SIDE, x, y, 86 + v, 148 + v, 60 + v);
        }
    }
    tfill(T_STONE, 128, 128, 128, 30, 13);
    for (int i = 0; i < 14; i++) {
        int x = thash(i, 14, 15) & 15, y = thash(i, 16, 17) & 15;
        tdark(T_STONE, x, y, 26);
    }
    tcopy(T_COBBLE, T_STONE);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if (((x + (y / 4) * 2) % 5) == 0 || (y % 4) == 0) tdark(T_COBBLE, x, y, 52);
            else if ((y % 4) == 1 || ((x + (y / 4) * 2) % 5) == 1) tlight(T_COBBLE, x, y, 26);
        }
    tfill(T_SAND, 222, 210, 158, 22, 21);
    tcopy(T_SANDSTONE_TOP, T_SAND);
    tfill(T_SANDSTONE_SIDE, 214, 198, 144, 18, 22);
    for (int y = 0; y < 16; y += 5)
        for (int x = 0; x < 16; x++) tdark(T_SANDSTONE_SIDE, x, y, 34);
    tfill(T_GRAVEL, 132, 126, 122, 54, 23);
    for (int i = 0; i < 30; i++) {
        int x = thash(i, 24, 25) & 15, y = thash(i, 26, 27) & 15;
        int d = (thash(i, 28, 29) & 1) ? 34 : -30;
        if (d > 0) tdark(T_GRAVEL, x, y, d); else tlight(T_GRAVEL, x, y, -d);
    }
    /* wood */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = x - 8, dy = y - 8;
            int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            int ring = ((d / 2) & 1) ? 20 : -18;
            int v = (thash(x, y, 31) - 128) / 6 + ring;
            tset(T_LOG_TOP, x, y, 158 + v, 122 + v, 74 + v);
        }
    tfill(T_LOG_SIDE, 106, 78, 46, 26, 32);
    for (int x = 0; x < 16; x++)
        for (int y = 0; y < 16; y++) {
            int s = (thash(x, y / 3, 33) - 128) / 3;
            if ((x % 4) == 0) tdark(T_LOG_SIDE, x, y, 26);
            else if (s > 20) tlight(T_LOG_SIDE, x, y, 16);
            else if (s < -20) tdark(T_LOG_SIDE, x, y, 18);
        }
    tfill(T_LEAVES, 58, 122, 44, 60, 34);
    for (int i = 0; i < 40; i++) {
        int x = thash(i, 35, 36) & 15, y = thash(i, 37, 38) & 15;
        if (thash(i, 39, 40) > 170) tset(T_LEAVES, x, y, 22, 48, 18);
        else tdark(T_LEAVES, x, y, 30);
    }
    tfill(T_PLANKS, 178, 140, 86, 20, 41);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if ((y % 4) == 0) tdark(T_PLANKS, x, y, 46);
            else if (((x + (y / 4) * 5) % 16) == 0) tdark(T_PLANKS, x, y, 32);
            else if ((y % 4) == 1) tlight(T_PLANKS, x, y, 10);
        }
    /* step 15: birch (white bark with dark marks, pale leaves) */
    tfill(T_BIRCH_LOG_SIDE, 214, 210, 198, 16, 71);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if ((x == 0 || x == 15)) tdark(T_BIRCH_LOG_SIDE, x, y, 34);
            else if ((thash(x / 2, y / 3, 72) & 15) < 4)
                tset(T_BIRCH_LOG_SIDE, x, y, 58 + (thash(x, y, 73) & 15), 50, 40);
            else if ((thash(x, y, 74) & 31) == 0) tdark(T_BIRCH_LOG_SIDE, x, y, 20);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = x - 8, dy = y - 8;
            int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            int v = (thash(x, y, 75) - 128) / 7 + (((d / 2) & 1) ? 14 : -12);
            tset(T_BIRCH_LOG_TOP, x, y, 206 + v, 190 + v, 150 + v);
        }
    tfill(T_BIRCH_LEAVES, 104, 152, 72, 50, 76);
    for (int i = 0; i < 44; i++) {
        int x = thash(i, 77, 78) & 15, y = thash(i, 79, 80) & 15;
        if (thash(i, 81, 82) > 168) tset(T_BIRCH_LEAVES, x, y, 44, 70, 32);
        else tdark(T_BIRCH_LEAVES, x, y, 28);
    }
    /* step 15: spruce (dark bark, dark blue-green needles) */
    tfill(T_SPRUCE_LOG_SIDE, 68, 48, 28, 20, 83);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if ((x % 3) == 0) tdark(T_SPRUCE_LOG_SIDE, x, y, 24);
            else if ((thash(x, y / 4, 84) & 7) == 0) tlight(T_SPRUCE_LOG_SIDE, x, y, 16);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = x - 8, dy = y - 8;
            int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            int v = (thash(x, y, 85) - 128) / 7 + (((d / 2) & 1) ? 16 : -12);
            tset(T_SPRUCE_LOG_TOP, x, y, 122 + v, 92 + v, 54 + v);
        }
    tfill(T_SPRUCE_LEAVES, 42, 84, 52, 44, 86);
    for (int i = 0; i < 48; i++) {
        int x = thash(i, 87, 88) & 15, y = thash(i, 89, 90) & 15;
        if (thash(i, 91, 92) > 160) tset(T_SPRUCE_LEAVES, x, y, 20, 40, 28);
        else tdark(T_SPRUCE_LEAVES, x, y, 26);
    }
    /* step 15: acacia (grey bark, orange wood, olive leaves) */
    tfill(T_ACACIA_LOG_SIDE, 112, 110, 96, 24, 93);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            if ((thash(x / 2, y / 2, 94) & 7) == 0) tdark(T_ACACIA_LOG_SIDE, x, y, 30);
            else if ((thash(x, y / 3, 95) & 15) == 0) tlight(T_ACACIA_LOG_SIDE, x, y, 20);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = x - 8, dy = y - 8;
            int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            int v = (thash(x, y, 96) - 128) / 7 + (((d / 2) & 1) ? 16 : -14);
            tset(T_ACACIA_LOG_TOP, x, y, 170 + v, 116 + v, 68 + v);
        }
    tfill(T_ACACIA_LEAVES, 108, 126, 54, 46, 97);
    for (int i = 0; i < 44; i++) {
        int x = thash(i, 98, 99) & 15, y = thash(i, 100, 101) & 15;
        if (thash(i, 102, 103) > 164) tset(T_ACACIA_LEAVES, x, y, 52, 66, 28);
        else tdark(T_ACACIA_LEAVES, x, y, 26);
    }
    /* water / ice / snow */
    tfill(T_WATER, 46, 96, 204, 20, 51);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            if (((x + y * 2) % 9) < 2) tlight(T_WATER, x, y, 28);
    /* lava: hot orange with darker crust plates and bright cracks */
    tfill(T_LAVA, 206, 78, 14, 46, 55);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int n = thash(x, y, 56) & 31;
            if (n < 6) tdark(T_LAVA, x, y, 56);
            else if (n > 25) tset(T_LAVA, x, y, 255, 214, 70);
        }
    tfill(T_ICE, 150, 200, 240, 14, 52);
    for (int y = 0; y < 16; y += 4)
        for (int x = 0; x < 16; x++) tlight(T_ICE, x, (y + x) & 15, 22);
    tfill(T_SNOW, 240, 244, 250, 10, 53);
    tfill(T_BEDROCK, 66, 66, 66, 80, 54);
    /* ores */
    tex_ore(T_COAL_ORE, 28, 28, 28);
    tex_ore(T_IRON_ORE, 196, 160, 128);
    tex_ore(T_GOLD_ORE, 240, 204, 60);
    tex_ore(T_DIAMOND_ORE, 70, 220, 216);
    tex_ore(T_REDSTONE_ORE, 208, 40, 36);
    /* crafting table / furnace / chest */
    tcopy(T_CRAFT_TOP, T_PLANKS);
    for (int i = 0; i < 16; i++) {
        tdark(T_CRAFT_TOP, i, 0, 60); tdark(T_CRAFT_TOP, i, 15, 60);
        tdark(T_CRAFT_TOP, 0, i, 60); tdark(T_CRAFT_TOP, 15, i, 60);
        tdark(T_CRAFT_TOP, i, 5, 46); tdark(T_CRAFT_TOP, i, 10, 46);
        tdark(T_CRAFT_TOP, 5, i, 46); tdark(T_CRAFT_TOP, 10, i, 46);
    }
    tcopy(T_CRAFT_SIDE, T_PLANKS);
    for (int i = 0; i < 16; i++) {
        tdark(T_CRAFT_SIDE, i, 0, 60); tdark(T_CRAFT_SIDE, i, 15, 60);
        tdark(T_CRAFT_SIDE, 0, i, 60); tdark(T_CRAFT_SIDE, 15, i, 60);
    }
    for (int y = 4; y < 12; y++)
        for (int x = 4; x < 12; x++)
            if (thash(x, y, 77) > 170) tset(T_CRAFT_SIDE, x, y, 90, 90, 96);
    tfill(T_FURNACE_TOP, 120, 120, 120, 20, 61);
    tfill(T_FURNACE_SIDE, 116, 116, 116, 22, 62);
    for (int i = 0; i < 16; i += 5)
        for (int j = 0; j < 16; j++) tdark(T_FURNACE_SIDE, i, j, 40);
    tcopy(T_FURNACE_FRONT, T_FURNACE_SIDE);
    for (int y = 5; y < 9; y++)
        for (int x = 3; x < 13; x++) tset(T_FURNACE_FRONT, x, y, 32, 30, 30);
    for (int y = 10; y < 13; y++)
        for (int x = 5; x < 11; x++) tset(T_FURNACE_FRONT, x, y, 230, 140 + (y - 10) * 20, 40);
    tfill(T_CHEST_TOP, 156, 110, 54, 18, 63);
    tfill(T_CHEST_SIDE, 150, 104, 50, 20, 64);
    for (int i = 0; i < 16; i++) {
        tdark(T_CHEST_SIDE, i, 0, 56); tdark(T_CHEST_SIDE, i, 15, 56);
        tdark(T_CHEST_SIDE, 0, i, 56); tdark(T_CHEST_SIDE, 15, i, 56);
        tdark(T_CHEST_TOP, i, 0, 56); tdark(T_CHEST_TOP, i, 15, 56);
        tdark(T_CHEST_TOP, 0, i, 56); tdark(T_CHEST_TOP, 15, i, 56);
    }
    tcopy(T_CHEST_FRONT, T_CHEST_SIDE);
    for (int y = 6; y < 10; y++)
        for (int x = 6; x < 10; x++) tset(T_CHEST_FRONT, x, y, 216, 196, 120);
    /* torch / glass / brick / mossy / cactus / plants */
    tfill(T_TORCH, 62, 42, 22, 22, 65);
    for (int y = 6; y < 16; y++)
        for (int x = 6; x < 10; x++) tset(T_TORCH, x, y, 150, 108, 56);
    for (int y = 1; y < 6; y++)
        for (int x = 5; x < 11; x++) {
            int dx = x - 8, dy = y - 3;
            if (dx * dx + dy * dy < 12) tset(T_TORCH, x, y, 255, 190 + dy * 18, 40);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int border = (x == 0 || y == 0 || x == 15 || y == 15);
            int glint = ((x + y) == 5 || (x + y) == 6 || (x + y) == 21);
            if (border) tset(T_GLASS, x, y, 190, 214, 230);
            else if (glint) tset(T_GLASS, x, y, 240, 250, 255);
            else tset(T_GLASS, x, y, 150, 190, 215 + (thash(x, y, 66) & 15));
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int mortar = ((y % 4) == 0) || (((x + ((y / 4) & 1) * 4) % 8) == 0);
            if (mortar) tset(T_BRICK, x, y, 188, 180, 168);
            else {
                int v = (thash(x, y, 67) - 128) / 6;
                tset(T_BRICK, x, y, 164 + v, 74 + v, 58 + v);
            }
        }
    tcopy(T_MOSSY, T_COBBLE);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            if (thash(x, y, 68) > 150) {
                uint32_t c = tex_atlas[T_MOSSY][y * 16 + x];
                int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
                tset(T_MOSSY, x, y, (r + 60) / 2, (g + 120) / 2, (b + 40) / 2);
            }
    tfill(T_CACTUS_TOP, 72, 140, 52, 22, 69);
    for (int i = 0; i < 16; i++) {
        tdark(T_CACTUS_TOP, 8 + (i % 3), 8, 20);
        tset(T_CACTUS_TOP, 8, 8, 110, 170, 70);
    }
    tfill(T_CACTUS_SIDE, 66, 132, 48, 24, 70);
    for (int y = 0; y < 16; y += 4)
        for (int x = 0; x < 16; x++) tdark(T_CACTUS_SIDE, x, y, 34);
    for (int i = 0; i < 12; i++) tset(T_CACTUS_SIDE, (i * 5) & 15, (i * 7) & 15, 220, 230, 170);
    tfill(T_TALL_GRASS, 78, 136, 52, 30, 71);
    for (int i = 0; i < 16; i += 3)
        for (int y = 2; y < 16; y++) tdark(T_TALL_GRASS, i + (y & 1), y, 26);
    tfill(T_FLOWER, 76, 134, 50, 26, 72);
    for (int y = 5; y < 13; y++) tset(T_FLOWER, 8, y, 40, 120, 40);
    for (int y = 3; y < 8; y++)
        for (int x = 5; x < 12; x++) {
            int dx = x - 8, dy = y - 5;
            if (dx * dx + dy * dy < 10) tset(T_FLOWER, x, y, 224, 70 + dy * 10, 70);
        }
    tset(T_FLOWER, 8, 5, 250, 220, 60);
    tfill(T_WOOL, 238, 238, 238, 16, 73);
    tcopy(T_BOOKSHELF, T_PLANKS);
    for (int y = 2; y < 14; y++) {
        if (y < 4 || y > 11) continue;
        for (int x = 1; x < 15; x++) {
            int book = x / 3;
            int col = thash(book, y / 6, 74) & 3;
            int r = col == 0 ? 170 : (col == 1 ? 50 : (col == 2 ? 60 : 180));
            int g = col == 0 ? 46 : (col == 1 ? 110 : (col == 2 ? 150 : 150));
            int b = col == 0 ? 42 : (col == 1 ? 180 : (col == 2 ? 64 : 50));
            if ((x % 3) == 0) { r /= 2; g /= 2; b /= 2; }
            tset(T_BOOKSHELF, x, y, r, g, b);
        }
    }
    tfill(T_TNT_SIDE, 196, 52, 44, 18, 75);
    for (int y = 5; y < 11; y++)
        for (int x = 0; x < 16; x++) tset(T_TNT_SIDE, x, y, 238, 232, 220);
    for (int x = 2; x < 14; x += 4)
        for (int y = 6; y < 10; y++) tset(T_TNT_SIDE, x + (y > 7 ? 1 : 0), y, 30, 30, 30);
    tfill(T_TNT_TOP, 188, 48, 40, 16, 76);
    for (int y = 6; y < 10; y++)
        for (int x = 6; x < 10; x++) tset(T_TNT_TOP, x, y, 50, 44, 38);
    tset(T_TNT_TOP, 8, 5, 250, 210, 80);
    tfill(T_PUMPKIN_SIDE, 224, 132, 30, 20, 77);
    for (int x = 1; x < 16; x += 4)
        for (int y = 0; y < 16; y++) tdark(T_PUMPKIN_SIDE, x, y, 42);
    for (int y = 2; y < 7; y++) {
        tset(T_PUMPKIN_SIDE, 4, y, 40, 30, 10);
        tset(T_PUMPKIN_SIDE, 11, y, 40, 30, 10);
    }
    tfill(T_PUMPKIN_TOP, 212, 124, 28, 18, 78);
    for (int y = 6; y < 10; y++)
        for (int x = 6; x < 10; x++) tset(T_PUMPKIN_TOP, x, y, 80, 120, 44);

    /* item icons on a transparent background (0 = transparent) */
    for (int i = 0; i < 8; i++) for (int j = 0; j < 256; j++) item_tex[i][j] = 0;
    #define ISET(it, x, y, r, g, b) do { if ((x) >= 0 && (x) < 16 && (y) >= 0 && (y) < 16) item_tex[it][(y) * 16 + (x)] = ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b); } while (0)
    for (int i = 0; i < 9; i++) {          /* stick */
        ISET(0, 4 + i, 12 - i, 150, 108, 58);
        ISET(0, 5 + i, 12 - i, 120, 84, 44);
        ISET(0, 4 + i, 11 - i, 120, 84, 44);
    }
    for (int i = 0; i < 8; i++) {          /* pickaxe handle */
        ISET(1, 4 + i, 13 - i, 150, 108, 58);
        ISET(1, 5 + i, 13 - i, 120, 84, 44);
    }
    for (int x = 5; x < 13; x++) { ISET(1, x, 3 + (x - 5) / 3, 190, 170, 120); ISET(1, x, 4 + (x - 5) / 3, 150, 128, 84); }
    for (int y = 0; y < 6; y++) { ISET(1, 5 + y / 2, 3 + y, 190, 170, 120); ISET(1, 12 - y / 2, 3 + y, 190, 170, 120); }
    for (int i = 0; i < 5; i++) {          /* sword */
        ISET(2, 4 + i, 12 - i, 150, 108, 58); ISET(2, 5 + i, 12 - i, 110, 78, 40);
    }
    for (int i = 0; i < 6; i++) { ISET(2, 8 + i, 8 - i, 214, 220, 228); ISET(2, 9 + i, 8 - i, 150, 158, 170); }
    for (int i = 0; i < 5; i++) { ISET(2, 5 + i, 9, 160, 130, 80); ISET(2, 6, 8 + i, 160, 130, 80); }
    for (int y = 5; y < 12; y++)           /* bread */
        for (int x = 3; x < 13; x++) {
            int dx = (x - 8) * 2, dy = y - 8;
            int d = dx * dx / 4 + dy * dy;
            if (d < 14) {
                int crust = d > 9;
                ISET(3, x, y, crust ? 190 : 224, crust ? 132 : 170, crust ? 54 : 82);
            }
        }
    for (int it = 0; it < 2; it++) {       /* ingots: iron, then gold */
        for (int y = 6; y < 11; y++) {
            int inset = 3 - (y - 6) / 2;
            for (int x = inset; x < 16 - inset; x++) {
                int hi = (y == 6) || (x == inset + 1);
                int lo = (y == 10) || (x == 15 - inset);
                int r = it ? 236 : 206, g = it ? 190 : 212, b = it ? 60 : 222;
                if (hi) { r += 30; g += 30; b += 20; }
                if (lo) { r -= 60; g -= 60; b -= 50; }
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                ISET(5 + it, x, y, r, g, b);
            }
        }
    }
    for (int y = 5; y < 11; y++)           /* coal */
        for (int x = 4; x < 12; x++) {
            int dx = x - 8, dy = y - 8;
            if (dx * dx + dy * dy < 15) {
                int v = (thash(x, y, 99) & 31);
                ISET(4, x, y, 28 + v, 28 + v, 34 + v);
            }
        }
    #undef ISET

    /* title background: 16x16 tiles of dirt, slightly dark, cached 256x256 */
    for (int ty = 0; ty < 16; ty++)
        for (int tx = 0; tx < 16; tx++)
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++) {
                    uint32_t c = tex_atlas[T_DIRT][y * 16 + x];
                    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
                    int sh = 70 + (ty * 6);
                    if (sh > 160) sh = 160;
                    r = r * sh / 255; g = g * sh / 255; b = b * sh / 255;
                    title_bg[(ty * 16 + y) * 256 + tx * 16 + x] =
                        ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
    build_cloud_map();
    build_pano();
}

/* A 512x256 hand-made panorama that scrolls behind the title screen: sky,
 * sun, clouds, far hills, near hills with trees. It repeats horizontally. */
static void build_pano(void)
{
    for (int y = 0; y < PANO_H; y++) {
        for (int x = 0; x < PANO_W; x++) {
            int r, g, b;
            int a2 = (x * 2) & 1023;            /* one full turn over 512 px */
            int a3 = (x * 3) & 1023;
            int a5 = (x * 5) & 1023;
            /* sky gradient */
            int t = y * 256 / 170;
            if (t > 256) t = 256;
            r = 62 + (176 - 62) * t / 256;
            g = 124 + (220 - 124) * t / 256;
            b = 222 + (250 - 222) * t / 256;
            /* sun */
            int sdx = x - 392, sdy = y - 52;
            int sd = sdx * sdx + sdy * sdy;
            if (sd < 30 * 30) { r = 255; g = 242; b = 170; }
            else if (sd < 42 * 42) { r = (r + 255) / 2; g = (g + 236) / 2; b = (b + 170) / 2; }
            /* clouds: two slow waves */
            int cy = (y + 18 * qsin(a2 + 40) / 65536 + 9 * qsin(a3 + 200) / 65536) * 2;
            int cl = (y - 26) * 12 + 26 * (qsin(a5 + (y / 6) * 23) / 65536) - 40;
            if (y > 14 && y < 96 && cl < 40 && cl > -60) {
                int al = 150 + 80 * (cl + 60) / 100;
                r = r + (245 - r) * al / 256;
                g = g + (248 - g) * al / 256;
                b = b + (255 - b) * al / 256;
            }
            (void)cy;
            /* far hills (blue-green) */
            int far_y = 122 + 14 * qsin(a2 + 90) / 65536 + 8 * qsin(a3 + 300) / 65536;
            if (y >= far_y) { r = 72; g = 114; b = 122; }
            /* near hills (grass) */
            int near_y = 158 + 16 * qsin(a3 + 30) / 65536 + 10 * qsin(a5 + 180) / 65536;
            if (y >= near_y) {
                int v = (int)(hash_u32((uint32_t)x, (uint32_t)y, 7u, 0x70A1u) & 15) - 8;
                r = 62 + v; g = 138 + v; b = 54 + v;
            }
            /* trees on the near hills */
            for (int k = 0; k < 14; k++) {
                int tx = (k * 39 + 11) & 511;
                int ty = 158 + 16 * qsin(((tx * 3) & 1023) + 30) / 65536 + 10 * qsin(((tx * 5) & 1023) + 180) / 65536;
                int dx = x - tx;
                if (dx > 256) dx -= 512;
                if (dx < -256) dx += 512;
                int top = ty - 34 - (k & 3) * 3;
                if (y >= top + 22 && y < ty + 4 && dx >= -2 && dx <= 2) { r = 96; g = 68; b = 40; }          /* trunk */
                else if (y >= top && y < top + 26) {
                    int rr = 13 + (k & 1) * 2;
                    if (dx * dx + (y - (top + 13)) * (y - (top + 13)) < rr * rr) {
                        int v = (int)(hash_u32((uint32_t)(x & 15), (uint32_t)(y & 15), (uint32_t)k, 0x7EE5u) & 15) - 8;
                        r = 46 + v; g = 112 + v; b = 40 + v;
                    }
                }
            }
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;
            pano_bg[y * PANO_W + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
}

void wincraft_draw_title_bg(int x, int y, int w, int h)
{
    int scroll = (int)((timer_ticks() / 3) % PANO_W);
    for (int yy = 0; yy < 256; yy++) {
        const uint32_t *src = &pano_bg[yy * PANO_W];
        uint32_t *dst = &title_bg[yy * 256];
        int sx = scroll;
        for (int xx = 0; xx < 256; xx++) {
            dst[xx] = src[sx];
            sx++;
            if (sx >= PANO_W) sx = 0;
        }
    }
    gfx_blit_surface_scaled(title_bg, 256, 256, x, y, w, h);
}

static void draw_scaled_tex(const uint32_t *tex, int x, int y, int sz, int transparent_zero)
{
    if (sz < 1) sz = 1;
    for (int dy = 0; dy < sz; dy++) {
        int sy = dy * 16 / sz;
        for (int dx = 0; dx < sz; dx++) {
            uint32_t c = tex[sy * 16 + dx * 16 / sz];
            if (transparent_zero && c == 0) continue;
            gfx_pixel(x + dx, y + dy, c);
        }
    }
}

void wincraft_draw_item_icon(int item, int x, int y, int sz)
{
    if (item <= 0 || item >= WC_ITEM_COUNT) return;
    if (item < WC_BLOCK_COUNT) {
        int t = bdef[item].side;
        draw_scaled_tex(tex_atlas[t], x, y, sz, 0);
        /* thin darker outline so a block reads as an item in a slot */
        for (int i = 0; i < sz; i++) {
            uint32_t c = tex_atlas[t][(i * 16 / sz) * 16];
            gfx_pixel(x, y + i, c & 0xFEFEFE);
        }
    } else {
        draw_scaled_tex(item_tex[item - WC_I_STICK], x, y, sz, 1);
    }
}

/* ---- mob sprites (24x32 pixel art, original) -------------------------- */
#define MW 24
#define MH 32
#define MOB_TYPES 9
static uint32_t mob_tex[MOB_TYPES][MW * MH];

static void mrect(int t, int x0, int y0, int x1, int y1, int r, int g, int b)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > MW) x1 = MW;
    if (y1 > MH) y1 = MH;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int v = (thash(x, y, 200 + t) - 128) / 10;
            mob_tex[t][y * MW + x] = ((uint32_t)clamp255(r + v) << 16) |
                                     ((uint32_t)clamp255(g + v) << 8) |
                                     (uint32_t)clamp255(b + v);
        }
}
static void mpx(int t, int x, int y, int r, int g, int b)
{
    if (x < 0 || x >= MW || y < 0 || y >= MH) return;
    mob_tex[t][y * MW + x] = ((uint32_t)clamp255(r) << 16) |
                             ((uint32_t)clamp255(g) << 8) | (uint32_t)clamp255(b);
}

static void gen_mob_sprites(void)
{
    for (int t = 0; t < MOB_TYPES; t++) for (int i = 0; i < MW * MH; i++) mob_tex[t][i] = 0;
    /* creeper: green with dark creeper face */
    mrect(0, 6, 2, 18, 12, 86, 168, 62);
    mrect(0, 5, 12, 19, 29, 70, 152, 52);
    mrect(0, 5, 27, 10, 32, 70, 152, 52);
    mrect(0, 14, 27, 19, 32, 70, 152, 52);
    mrect(0, 8, 5, 10, 8, 16, 22, 16); mrect(0, 14, 5, 16, 8, 16, 22, 16);
    mrect(0, 10, 8, 14, 11, 16, 22, 16);
    mrect(0, 8, 9, 10, 12, 16, 22, 16); mrect(0, 14, 9, 16, 12, 16, 22, 16);
    /* zombie: green head, teal shirt, blue trousers */
    mrect(1, 7, 1, 17, 10, 92, 150, 82);
    mrect(1, 9, 4, 11, 6, 20, 26, 20); mrect(1, 13, 4, 15, 6, 20, 26, 20);
    mrect(1, 10, 8, 14, 9, 30, 40, 30);
    mrect(1, 5, 10, 19, 21, 40, 140, 150);
    mrect(1, 1, 11, 5, 18, 92, 150, 82); mrect(1, 19, 11, 23, 18, 92, 150, 82);
    mrect(1, 6, 21, 11, 32, 52, 66, 148); mrect(1, 13, 21, 18, 32, 52, 66, 148);
    mrect(1, 6, 31, 11, 32, 60, 60, 60); mrect(1, 13, 31, 18, 32, 60, 60, 60);
    /* skeleton: white bones, thin */
    mrect(2, 8, 1, 16, 10, 220, 220, 214);
    mrect(2, 10, 4, 11, 6, 20, 20, 20); mrect(2, 13, 4, 14, 6, 20, 20, 20);
    mrect(2, 10, 8, 14, 9, 40, 40, 40);
    mrect(2, 10, 10, 14, 20, 210, 210, 204);
    for (int y = 12; y < 20; y += 1) { mpx(2, 9, y, 180, 180, 176); mpx(2, 15, y, 180, 180, 176); }
    mrect(2, 6, 12, 10, 14, 210, 210, 204); mrect(2, 14, 12, 18, 14, 210, 210, 204);
    mrect(2, 9, 20, 11, 32, 210, 210, 204); mrect(2, 13, 20, 15, 32, 210, 210, 204);
    mrect(2, 17, 12, 22, 22, 120, 84, 40);  /* bow */
    for (int i = 0; i < 8; i++) mpx(2, 22, 14 + i, 200, 200, 200);
    /* spider: dark body, legs, red eyes */
    mrect(3, 8, 12, 16, 22, 44, 34, 28);
    mrect(3, 9, 9, 15, 13, 56, 42, 34);
    mrect(3, 10, 11, 11, 12, 230, 30, 30); mrect(3, 13, 11, 14, 12, 230, 30, 30);
    for (int s = 0; s < 3; s++) {
        mrect(3, 1, 13 + s * 3, 8, 15 + s * 3, 36, 28, 24);
        mrect(3, 16, 13 + s * 3, 23, 15 + s * 3, 36, 28, 24);
        mrect(3, 1, 14 + s * 3, 3, 19 + s * 3, 36, 28, 24);
        mrect(3, 21, 14 + s * 3, 23, 19 + s * 3, 36, 28, 24);
    }
    /* cow: brown with white patches */
    mrect(4, 5, 12, 19, 24, 112, 74, 44);
    mrect(4, 7, 13, 11, 18, 236, 232, 222); mrect(4, 14, 18, 19, 23, 236, 232, 222);
    mrect(4, 7, 5, 17, 13, 108, 70, 42);
    mrect(4, 8, 9, 16, 13, 214, 164, 150);
    mpx(4, 9, 7, 20, 20, 20); mpx(4, 14, 7, 20, 20, 20);
    mrect(4, 4, 6, 7, 9, 200, 196, 186); mrect(4, 17, 6, 20, 9, 200, 196, 186);
    mrect(4, 6, 24, 9, 32, 92, 60, 36); mrect(4, 15, 24, 18, 32, 92, 60, 36);
    /* pig: pink */
    mrect(5, 5, 13, 19, 24, 236, 158, 164);
    mrect(5, 7, 8, 17, 16, 240, 168, 172);
    mrect(5, 9, 11, 15, 15, 214, 128, 136);
    mpx(5, 10, 12, 80, 40, 44); mpx(5, 14, 12, 80, 40, 44);
    mpx(5, 9, 9, 20, 20, 20); mpx(5, 15, 9, 20, 20, 20);
    mrect(5, 6, 24, 9, 31, 224, 140, 148); mrect(5, 15, 24, 18, 31, 224, 140, 148);
    /* chicken: white */
    mrect(6, 8, 10, 16, 24, 240, 240, 236);
    mrect(6, 9, 4, 16, 12, 248, 248, 244);
    mrect(6, 7, 8, 9, 10, 240, 190, 50); mrect(6, 16, 8, 18, 10, 240, 190, 50);
    mrect(6, 10, 8, 11, 9, 20, 20, 20); mrect(6, 14, 8, 15, 9, 20, 20, 20);
    mrect(6, 11, 10, 14, 13, 236, 170, 50);
    mrect(6, 11, 12, 13, 15, 210, 40, 40);
    mrect(6, 10, 24, 11, 32, 236, 180, 50); mrect(6, 14, 24, 15, 32, 236, 180, 50);
    /* sheep: wool body, dark face */
    mrect(7, 4, 12, 20, 25, 238, 236, 228);
    mrect(7, 7, 9, 17, 18, 236, 234, 226);
    mrect(7, 8, 5, 16, 14, 96, 82, 70);
    mpx(7, 10, 8, 230, 230, 230); mpx(7, 14, 8, 230, 230, 230);
    mrect(7, 11, 11, 13, 13, 60, 50, 44);
    mrect(7, 6, 25, 9, 32, 90, 76, 64); mrect(7, 15, 25, 18, 32, 90, 76, 64);
    /* villager: brown robe, big nose, green eyes */
    mrect(8, 5, 11, 19, 30, 128, 88, 54);
    mrect(8, 8, 3, 16, 12, 176, 128, 104);
    mrect(8, 10, 6, 14, 11, 150, 104, 84);
    mpx(8, 9, 6, 40, 120, 50); mpx(8, 15, 6, 40, 120, 50);
    mrect(8, 3, 13, 7, 22, 176, 128, 104); mrect(8, 17, 13, 21, 22, 176, 128, 104);
    mrect(8, 7, 30, 10, 32, 90, 70, 44); mrect(8, 14, 30, 17, 32, 90, 70, 44);
}

/* ---- mobs -------------------------------------------------------------- */
#define MAX_MOBS 24
#define MAX_ARROWS 12
struct mob {
    int alive, type, hp, hurt, cd, on_ground, fuse, ai_timer, tx, tz, state;
    fix x, y, z, vx, vy, vz;
};
struct arrow { int alive, life; fix x, y, z, vx, vy, vz; };
static struct mob mobs[MAX_MOBS];
static struct arrow arrows[MAX_ARROWS];

struct mobdef { const char *name; int hostile; int hp; int speed_q; int height_q; int dmg; };
static const struct mobdef mobdefs[MOB_TYPES] = {
    { "creeper",  1, 20, 900,  111411, 0 },
    { "zombie",   1, 20, 1000, 124518, 3 },
    { "skeleton", 1, 20, 800,  124518, 2 },
    { "spider",   1, 16, 1250, 58982,  2 },
    { "cow",      0, 10, 520,  91750,  0 },
    { "pig",      0, 10, 550,  58982,  0 },
    { "chicken",  0, 4,  600,  45875,  0 },
    { "sheep",    0, 8,  520,  85196,  0 },
    { "villager", 0, 20, 600,  127795, 0 },
};

/* ---- player / game state ---------------------------------------------- */
#define EYE_HEIGHT 106168       /* 1.62 blocks in Q16 */
#define PLAYER_HW  19661        /* 0.3 */
#define PLAYER_H   117965       /* 1.8 */
#define DAY_CYCLE  24000        /* ticks in a full day (240 s at 100 Hz) */

static int active;
static int g_state = WC_SC_TITLE;
static int g_prev_screen = WC_SC_TITLE;
static int mine_prog, mine_need, mine_x, mine_y, mine_z;   /* held left button */
static int g_focused;
static int need_recenter;
static int g_quit;
static fix px, py, pz, pvx, pvy, pvz;
static int yaw, pitch;
static int on_ground;
static fix fall_peak;
static int health = 20, hunger = 20;
static int hunger_timer, regen_timer, hurt_flash;
static int day_time = 4800;      /* 0.20 of the cycle: morning */
static int was_night;
static int spawn_timer;
static int mob_target_valid;
static int mob_target;           /* index of the mob in the crosshair */
static int target_valid;
static int tx_b, ty_b, tz_b, tnx, tny, tnz;
static fix target_dist;
static int view_valid, view_w, view_h;

#define MAX_RW 320
#define MAX_RH 240
static uint32_t view_fb[MAX_RW * MAX_RH];
static uint16_t view_zb[MAX_RW * MAX_RH];

static fix sky_r, sky_g, sky_b, horizon_r, horizon_g, horizon_b;
static int is_night_now;
static fix sun_dx, sun_dy, sun_dz;

static int textures_ready;
static uint64_t last_frame_tick, fps_start_tick;
static int fps_frames;
static void start_solo(void);

static int solid_at(int x, int y, int z)
{
    if (y < 0) return 1;
    if (y >= WY) return 0;
    if (x < 0 || x >= WX || z < 0 || z >= WZ) return 1;   /* world border */
    return bdef[world[widx(x, y, z)]].solid;
}

static int box_solid(fix x, fix y, fix z, fix hw, fix h)
{
    int x0 = (x - hw) >> 16, x1 = (x + hw) >> 16;
    int y0 = y >> 16, y1 = (y + h - 1) >> 16;
    int z0 = (z - hw) >> 16, z1 = (z + hw) >> 16;
    if (x0 < 0 || z0 < 0 || x1 >= WX || z1 >= WZ) return 1;
    for (int yy = y0; yy <= y1; yy++)
        for (int zz = z0; zz <= z1; zz++)
            for (int xx = x0; xx <= x1; xx++)
                if (solid_at(xx, yy, zz)) return 1;
    return 0;
}

static void move_entity(fix *x, fix *y, fix *z, fix *vx, fix *vy, fix *vz,
                        fix dt, fix hw, fix h, int *ground)
{
    fix nx = *x + fmul(*vx, dt);
    if (!box_solid(nx, *y, *z, hw, h)) *x = nx; else *vx = 0;
    fix nz = *z + fmul(*vz, dt);
    if (!box_solid(*x, *y, nz, hw, h)) *z = nz; else *vz = 0;
    fix ny = *y + fmul(*vy, dt);
    if (!box_solid(*x, ny, *z, hw, h)) {
        *y = ny;
        if (ground) *ground = 0;
    } else {
        if (*vy < 0) { if (ground) *ground = 1; }
        *vy = 0;
    }
}

/* DDA ray cast in the block grid. Returns 1 on a hit. */
static int raycast(fix ox, fix oy, fix oz, fix dx, fix dy, fix dz,
                   fix max_t, int skip_fluids, int *bx, int *by, int *bz,
                   int *nx, int *ny, int *nz, fix *out_t)
{
    int mx = ox >> 16, my = oy >> 16, mz = oz >> 16;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1, sz = dz > 0 ? 1 : -1;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy, adz = dz < 0 ? -dz : dz;
    fix dtx = adx ? (fix)((int64_t)0x100000000LL / adx) : 0x7fffffff;
    fix dty = ady ? (fix)((int64_t)0x100000000LL / ady) : 0x7fffffff;
    fix dtz = adz ? (fix)((int64_t)0x100000000LL / adz) : 0x7fffffff;
    fix tmx, tmy, tmz;
    if (dx > 0) tmx = (fix)(((int64_t)(((mx + 1) << 16) - ox) << 16) / dx);
    else if (dx < 0) tmx = (fix)(((int64_t)(ox - (mx << 16)) << 16) / (-dx));
    else tmx = 0x7fffffff;
    if (dy > 0) tmy = (fix)(((int64_t)(((my + 1) << 16) - oy) << 16) / dy);
    else if (dy < 0) tmy = (fix)(((int64_t)(oy - (my << 16)) << 16) / (-dy));
    else tmy = 0x7fffffff;
    if (dz > 0) tmz = (fix)(((int64_t)(((mz + 1) << 16) - oz) << 16) / dz);
    else if (dz < 0) tmz = (fix)(((int64_t)(oz - (mz << 16)) << 16) / (-dz));
    else tmz = 0x7fffffff;
    fix t = 0;
    int face = 0, sign = 1;
    for (int step = 0; step < 96; step++) {
        if (my >= 0 && my < WY && mx >= 0 && mx < WX && mz >= 0 && mz < WZ) {
            uint8_t b = world[widx(mx, my, mz)];
            if (b != WC_B_AIR) {
                if (!(skip_fluids && !bdef[b].solid)) {
                    *bx = mx; *by = my; *bz = mz;
                    if (nx) {
                        *nx = face == 0 ? -sign : 0;
                        *ny = face == 1 ? -sign : 0;
                        *nz = face == 2 ? -sign : 0;
                    }
                    if (out_t) *out_t = t;
                    return 1;
                }
            }
        } else if ((my < 0 && sy < 0) || (my >= WY && sy > 0)) {
            break;
        }
        if (tmx < tmy && tmx < tmz) { t = tmx; tmx += dtx; mx += sx; face = 0; sign = sx; }
        else if (tmy < tmz) { t = tmy; tmy += dty; my += sy; face = 1; sign = sy; }
        else { t = tmz; tmz += dtz; mz += sz; face = 2; sign = sz; }
        if (t > max_t) break;
    }
    return 0;
}

static void look_vectors(int *fx, int *fy, int *fz, int *rx, int *rz,
                         int *ux, int *uy, int *uz)
{
    int sy = qsin(yaw), cy = qcos(yaw), sp = qsin(pitch), cp = qcos(pitch);
    *fx = fmul(sy, cp); *fy = sp; *fz = -fmul(cy, cp);
    *rx = cy; *rz = sy;
    *ux = -fmul(sp, sy); *uy = cp; *uz = fmul(sp, cy);
}

static int tan_half_q16(void)
{
    int f = wcui_opt_fov();
    if (f <= 60) return 37837;
    if (f <= 65) return 41754;
    if (f <= 70) return 45891;
    if (f <= 75) return 50286;
    if (f <= 80) return 54989;
    if (f <= 85) return 60048;
    return 65536;
}

static uint32_t pack_rgb(int r, int g, int b)
{
    return ((uint32_t)clamp255(r) << 16) | ((uint32_t)clamp255(g) << 8) | (uint32_t)clamp255(b);
}

#define CLOUDS_ON 1
static fix cloud_x, cloud_z;
static fix cloud_cr, cloud_cg, cloud_cb;
static uint8_t cloud_map[64 * 64];
static void build_cloud_map(void)
{
    for (int j = 0; j < 64; j++)
        for (int i = 0; i < 64; i++) {
            /* two scales: 4-block puffs inside 8-block banks */
            int big = (int)(hash_u32((uint32_t)(i >> 2), (uint32_t)(j >> 2), 3u, 0xC10Du) & 255);
            int mid = (int)(hash_u32((uint32_t)(i >> 1), (uint32_t)(j >> 1), 5u, 0xC10Du) & 127);
            int small = (int)(hash_u32((uint32_t)i, (uint32_t)j, 9u, 0xC10Du) & 31);
            int d = big + mid / 2 + small / 4 - 40;
            if (d < 0) d = 0;
            if (d > 255) d = 255;
            cloud_map[(j << 6) | i] = (uint8_t)d;
        }
}
static void compute_sky(void)
{
    cloud_x = (fix)((int64_t)day_time * 540);
    cloud_z = (fix)((int64_t)day_time * 300);
    /* elevation = sin(2*pi*phase); phase 0 = sunrise, 0.25 = noon */
    int phase = (int)(((int64_t)day_time * 1024) / DAY_CYCLE) & 1023;
    int elev = qsin(phase);                       /* Q16 -1..1 */
    is_night_now = elev < 0;
    sun_dx = fmul(qsin(phase), 28000);
    sun_dy = qcos(phase);
    sun_dz = -fmul(qsin(phase + 90), 18000);
    int l = 18 + (int)(((int64_t)(elev > 0 ? elev : 0) * 237) / 65536);
    if (l > 255) l = 255;
    day_light = l << 16;
    int night[3] = { 8, 10, 28 }, day[3] = { 112, 170, 255 };
    int dusk = 0;
    if (elev > -18000 && elev < 18000) dusk = 1;
    for (int i = 0; i < 3; i++) {
        int v = night[i] + ((day[i] - night[i]) * l) / 255;
        int hv = v + (dusk ? 50 : 0) - (dusk && i == 2 ? 60 : 0);
        if (i == 0) { sky_r = v << 16; horizon_r = hv << 16; }
        if (i == 1) { sky_g = v << 16; horizon_g = hv << 16; }
        if (i == 2) { sky_b = v << 16; horizon_b = hv << 16; }
    }
}

static int find_spawn_y(int x, int z)
{
    int top = top_solid(x, z);
    uint8_t b = world[widx(x, top, z)];
    if (b == WC_B_WATER || b == WC_B_LAVA || b == WC_B_TALL_GRASS || b == WC_B_FLOWER) return top + 1;
    return top + 1;
}

static int dry_ground(int x, int z, int *top_out)
{
    if (x < 2 || x >= WX - 2 || z < 2 || z >= WZ - 2) return 0;
    int t = top_solid(x, z);
    if (t < 1 || t >= WY - 3) return 0;
    uint8_t b = world[widx(x, t, z)];
    /* open ground only: no tree top, no cactus, no water, no leaves */
    if (!(b == WC_B_GRASS || b == WC_B_SAND || b == WC_B_DIRT || b == WC_B_GRAVEL ||
          b == WC_B_STONE || b == WC_B_SNOW))
        return 0;
    if (world[widx(x, t + 1, z)] != WC_B_AIR || world[widx(x, t + 2, z)] != WC_B_AIR)
        return 0;
    if (top_out) *top_out = t;
    return 1;
}

static int good_spawn_column(int x, int z)
{
    int t;
    if (!dry_ground(x, z, &t)) return 0;
    /* a flat 3x3 dry patch: no shoreline, no cliff right beside the spawn */
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            int nt;
            if (!dry_ground(x + dx, z + dz, &nt)) return 0;
            if (nt < t - 1 || nt > t + 1) return 0;
        }
    return 1;
}

static void respawn_player(void)
{
    int cx = WX / 2, cz = WZ / 2, x = cx, z = cz, found = 0;
    for (int r = 0; r < 56 && !found; r++) {
        for (int dx = -r; dx <= r && !found; dx++) {
            for (int dz = -r; dz <= r && !found; dz++) {
                if (dx != -r && dx != r && dz != -r && dz != r) continue;
                if (good_spawn_column(cx + dx, cz + dz)) { x = cx + dx; z = cz + dz; found = 1; }
            }
        }
    }
    int y = find_spawn_y(x, z);
    px = (x << 16) + FQ / 2; py = y << 16; pz = (z << 16) + FQ / 2;
    pvx = pvy = pvz = 0; yaw = 0; pitch = -25;
    on_ground = 1; fall_peak = py;
    health = 20; hunger = 20; hunger_timer = 0; regen_timer = 0; hurt_flash = 0;
}

/* ---- save / load ------------------------------------------------------- */
#define SAVE_DIR  "/Users/user/WinCraft"
#define SAVE_PATH "/Users/user/WinCraft/world.wcd"
#define OPTS_PATH "/Users/user/WinCraft/options.ini"

static int32_t save_words[2600];

static void save_options(void)
{
    vfs_mkdir(SAVE_DIR);
    char b[160]; int n = 0;
    const char *s = "distance="; while (*s) b[n++] = *s++;
    int v = wcui_opt_distance();
    b[n++] = (char)('0' + (v / 10) / 10); b[n++] = (char)('0' + (v / 10) % 10); b[n++] = '\n';
    s = "sound="; while (*s) b[n++] = *s++;
    b[n++] = wcui_opt_sound() ? '1' : '0'; b[n++] = '\n';
    s = "sensitivity="; while (*s) b[n++] = *s++;
    b[n++] = (char)('0' + wcui_opt_sensitivity()); b[n++] = '\n';
    s = "fov="; while (*s) b[n++] = *s++;
    v = wcui_opt_fov();
    b[n++] = (char)('0' + v / 10); b[n++] = (char)('0' + v % 10); b[n++] = '\n';
    state_save(OPTS_PATH, b, n);
}

static int parse_num_after(const char *txt, const char *key)
{
    int kl = 0; while (key[kl]) kl++;
    for (int i = 0; txt[i]; i++) {
        int j = 0;
        while (key[j] && txt[i + j] == key[j]) j++;
        if (j == kl) {
            i += kl;
            while (txt[i] == ' ') i++;
            int neg = 0;
            if (txt[i] == '-') { neg = 1; i++; }
            int v = 0;
            while (txt[i] >= '0' && txt[i] <= '9') { v = v * 10 + (txt[i] - '0'); i++; }
            return neg ? -v : v;
        }
    }
    return -1;
}

static void load_options(void)
{
    char buf[200];
    int n = state_load(OPTS_PATH, buf, sizeof buf);
    if (n <= 0) return;
    int dist = parse_num_after(buf, "distance=");
    int sound = parse_num_after(buf, "sound=");
    int sens = parse_num_after(buf, "sensitivity=");
    int fov = parse_num_after(buf, "fov=");
    if (dist < 0) dist = wcui_opt_distance();
    if (sound < 0) sound = wcui_opt_sound();
    if (sens < 0) sens = wcui_opt_sensitivity();
    if (fov < 0) fov = wcui_opt_fov();
    wcui_opt_set(dist, sound, sens, fov);
}

static void save_world(void)
{
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS) return;
    vfs_mkdir(SAVE_DIR);
    int k = 0;
    save_words[k++] = 0x32574357;         /* "WCW2"; version 3 since step 16 */
    save_words[k++] = 3;
    save_words[k++] = (int32_t)world_seed;
    save_words[k++] = day_time;
    save_words[k++] = px; save_words[k++] = py; save_words[k++] = pz;
    save_words[k++] = yaw; save_words[k++] = pitch;
    save_words[k++] = health; save_words[k++] = hunger;
    save_words[k++] = edit_count;
    for (int i = 0; i < edit_count; i++) {
        int packed = (edits[i].x & 127) | ((edits[i].z & 127) << 7) |
                     ((edits[i].y & 63) << 14) | ((int)edits[i].b << 20);
        save_words[k++] = packed;
    }
    int uiblob_at = k + 1;
    int uiblob_len = wcui_export(save_words + uiblob_at, 2500 - uiblob_at);
    save_words[k++] = uiblob_len;
    k += uiblob_len;
    if (state_save(SAVE_PATH, (const char *)save_words, k * 4) == 0) {
        serial_write("wincraft: saved " SAVE_PATH " edits=");
        serial_write_dec((uint64_t)edit_count);
        serial_write(" inv=");
        serial_write_dec((uint64_t)wcui_inv_total());
        serial_write(" chest=");
        serial_write_dec((uint64_t)wcui_chest_total());
        serial_write(" smelted=");
        serial_write_dec((uint64_t)wcui_furnace_smelted());
        serial_write("\n");
    } else {
        wincraft_log("save failed");
    }
    save_options();
}

static int load_world(void)
{
    int n = state_load(SAVE_PATH, (char *)save_words, (int)sizeof save_words);
    if (n < 12 * 4) return 0;
    int words = n / 4;
    if (save_words[0] != 0x32574357) return 0;
    int sver = save_words[1];
    if (sver < 2) return 0;
    int k = 2;
    world_seed = (uint32_t)save_words[k++];
    day_time = save_words[k++];
    px = save_words[k++]; py = save_words[k++]; pz = save_words[k++];
    yaw = save_words[k++]; pitch = save_words[k++];
    health = save_words[k++]; hunger = save_words[k++];
    edit_count = save_words[k++];
    if (edit_count < 0) edit_count = 0;
    if (edit_count > MAX_EDITS) edit_count = MAX_EDITS;
    gen_world(world_seed);
    for (int i = 0; i < edit_count && k < words; i++) {
        int p = save_words[k++];
        int x = p & 127, z = (p >> 7) & 127, y = (p >> 14) & 63, b = (p >> 20) & 255;
        edits[i].x = (int16_t)x; edits[i].y = (int16_t)y;
        edits[i].z = (int16_t)z; edits[i].b = (uint8_t)b;
        set_block_raw(x, y, z, (uint8_t)b);
    }
    if (k < words) {
        int blob = save_words[k++];
        if (blob > 0 && k + blob <= words) wcui_import(save_words + k, blob);
    }
    if (health <= 0) health = 20;
    if (hunger < 0 || hunger > 20) hunger = 20;
    on_ground = 0; fall_peak = py; pvx = pvy = pvz = 0;
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    view_valid = 0;
    serial_write("wincraft: loaded " SAVE_PATH " edits=");
    serial_write_dec((uint64_t)edit_count);
    serial_write(" inv=");
    serial_write_dec((uint64_t)wcui_inv_total());
    serial_write(" chest=");
    serial_write_dec((uint64_t)wcui_chest_total());
    serial_write(" smelted=");
    serial_write_dec((uint64_t)wcui_furnace_smelted());
    serial_write(" seed=");
    serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
    serial_write("\n");
    return 1;
}

/* ---- sounds / music ---------------------------------------------------- */
#define MUSIC_RATE 11025
#define MUSIC_SEC 12
#define MUSIC_LEN (MUSIC_RATE * MUSIC_SEC)
static uint8_t music_buf[MUSIC_LEN];
static int music_tried, music_playing, music_resume_tick, music_announced;

static void gen_music(void)
{
    /* gentle pentatonic melody over a slow pad, triangle waves, original */
    static const int notes[24] = {
        262, 330, 392, 440, 392, 330, 294, 330, 262, 294, 330, 392,
        330, 294, 262, 220, 262, 294, 330, 294, 262, 220, 196, 220
    };
    int half = MUSIC_RATE / 2;   /* one note every 0.5 s */
    for (int i = 0; i < MUSIC_LEN; i++) {
        int ni = (i / half) % 24;
        int t = i % half;
        int f = notes[ni];
        int period = MUSIC_RATE / f; if (period < 2) period = 2;
        int ph = t % period;
        int tri = ph < period / 2 ? (ph * 4 * 50 / period - 50) : (200 - ph * 4 * 50 / period - 50);
        /* soft attack / release */
        int env = 110;
        if (t < 900) env = t * 110 / 900;
        if (t > half - 1400) env = (half - t) * 110 / 1400;
        int padf = notes[(ni / 4) * 4] / 2;
        int pperiod = MUSIC_RATE / padf; if (pperiod < 2) pperiod = 2;
        int pph = i % pperiod;
        int pad = pph < pperiod / 2 ? 22 : -22;
        int v = 128 + (tri * env / 110) * 2 / 3 + pad;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        music_buf[i] = (uint8_t)v;
    }
}

enum { SFX_BREAK, SFX_PLACE, SFX_HURT, SFX_EXPLODE, SFX_CRAFT, SFX_CLICK, SFX_MOB, SFX_EAT, SFX_ARROW };
static const char *const sfx_names[] = { "break", "place", "hurt", "explode", "craft", "click", "mob", "eat", "arrow" };
static const unsigned short sfx_hz[] = { 190, 280, 110, 62, 660, 440, 210, 340, 540 };
static const unsigned short sfx_ms[] = { 70, 55, 130, 240, 70, 30, 90, 80, 35 };

static void sfx(int kind)
{
    if (!active || !wcui_opt_sound()) return;
    if (wcui_screen() == WC_SC_TITLE) return;
    serial_write("wincraft: sfx ");
    serial_write(sfx_names[kind]);
    serial_write("\n");
    music_playing = 0;
    music_resume_tick = (int)timer_ticks() + (sfx_ms[kind] / 10) + 8;
    if (audio_present()) audio_queue_beep(sfx_hz[kind], sfx_ms[kind]);
}

/* one voice per mob type: pitch and length differ so each mob reads apart */
static const char *const mob_sfx_names[] = { "mob_creeper", "mob_zombie", "mob_skeleton",
    "mob_spider", "mob_cow", "mob_pig", "mob_chicken", "mob_sheep", "mob_villager" };
static const unsigned short mob_sfx_hz[] = { 420, 128, 880, 520, 150, 260, 700, 330, 210 };
static const unsigned short mob_sfx_ms[] = { 180, 220, 50, 140, 300, 150, 70, 260, 200 };
static void sfx_mob(int type)
{
    if (type < 0 || type >= MOB_TYPES) return;
    if (!active || !wcui_opt_sound()) return;
    if (wcui_screen() == WC_SC_TITLE) return;
    serial_write("wincraft: sfx ");
    serial_write(mob_sfx_names[type]);
    serial_write("\n");
    music_playing = 0;
    music_resume_tick = (int)timer_ticks() + (mob_sfx_ms[type] / 10) + 8;
    if (audio_present()) audio_queue_beep(mob_sfx_hz[type], mob_sfx_ms[type]);
}

static void music_update(void)
{
    if (!active || !wcui_opt_sound() || wcui_screen() == WC_SC_TITLE) return;
    int now = (int)timer_ticks();
    if (music_playing) {
        if (audio_present() && audio_pcm16_poll() == 0) music_playing = 0;
        return;
    }
    if (now < music_resume_tick) return;
    if (audio_present() && audio_queue_pcm(music_buf, MUSIC_LEN, MUSIC_RATE) == 0) {
        music_playing = 1;
        if (!music_announced) { music_announced = 1; wincraft_log("music playing"); }
    } else {
        music_playing = 0;
        music_resume_tick = now + 100;
        if (!music_announced) { music_announced = 1; wincraft_log("music enabled (SB16 absent)"); }
    }
    music_tried++;
}

/* ---- mobs -------------------------------------------------------------- */
static const char *mob_name(int t) { return mobdefs[t].name; }

static void log_mob(const char *what, int type)
{
    serial_write("wincraft: ");
    serial_write(what);
    serial_write(" ");
    serial_write(mob_name(type));
    serial_write("\n");
}

static void spawn_mob(int type, int dist)
{
    int slot = -1;
    for (int i = 0; i < MAX_MOBS; i++) if (!mobs[i].alive) { slot = i; break; }
    if (slot < 0) return;
    uint32_t r = hash_u32((uint32_t)day_time, (uint32_t)(timer_ticks() & 0xffff), (uint32_t)type, world_seed);
    int ang = (int)(r & 1023);
    int dx = fmul(qsin(ang), dist << 16) >> 16;
    int dz = fmul(qcos(ang), dist << 16) >> 16;
    int x = (px >> 16) + dx, z = (pz >> 16) + dz;
    if (x < 4) x = 4;
    if (x >= WX - 4) x = WX - 5;
    if (z < 4) z = 4;
    if (z >= WZ - 4) z = WZ - 5;
    int y = find_spawn_y(x, z);
    if (get_block(x, y, z) == WC_B_WATER || get_block(x, y, z) == WC_B_LAVA || get_block(x, y, z) == WC_B_AIR) {
        /* ensure we are on a real floor */
        if (get_block(x, y - 1, z) == WC_B_WATER) return;
    }
    struct mob *m = &mobs[slot];
    m->alive = 1; m->type = type; m->hp = mobdefs[type].hp; m->hurt = 0; m->cd = 0;
    m->on_ground = 0; m->fuse = 0; m->ai_timer = 0; m->state = 0;
    m->x = x << 16; m->y = (y + 1) << 16; m->z = z << 16;
    m->vx = m->vy = m->vz = 0;
    serial_write("wincraft: mob spawn ");
    serial_write(mob_name(type));
    serial_write(" dist=");
    serial_write_dec((uint64_t)dist);
    serial_write("\n");
    sfx_mob(type);
}

static int mob_count(int hostile)
{
    int n = 0;
    for (int i = 0; i < MAX_MOBS; i++)
        if (mobs[i].alive && (mobdefs[mobs[i].type].hostile == hostile)) n++;
    return n;
}

static void hurt_player(int dmg, const char *why)
{
    if (g_state != WC_SC_PLAY) return;
    if (dmg > health) dmg = health;
    health = wc_surv_hurt(health, dmg);
    hurt_flash = 18;
    serial_write("wincraft: hurt ");
    serial_write(why);
    serial_write(" health=");
    serial_write_dec((uint64_t)(health > 0 ? health : 0));
    serial_write("\n");
    sfx(SFX_HURT);
    if (health <= 0) {
        g_state = WC_SC_DEAD;
        wcui_set_screen(WC_SC_DEAD);
        wincraft_log("player died");
    }
}

static void explode_at(fix ex, fix ey, fix ez)
{
    wincraft_log("creeper explodes");
    sfx(SFX_EXPLODE);
    int cx = ex >> 16, cy = ey >> 16, cz = ez >> 16;
    for (int dy = -2; dy <= 2; dy++)
        for (int dz = -2; dz <= 2; dz++)
            for (int dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy + dz * dz > 6) continue;
                int x = cx + dx, y = cy + dy, z = cz + dz;
                if (y <= 0) continue;
                uint8_t b = get_block(x, y, z);
                if (b == WC_B_AIR || b == WC_B_BEDROCK || b == WC_B_WATER || b == WC_B_LAVA) continue;
                set_block_raw(x, y, z, WC_B_AIR);
                record_edit(x, y, z, WC_B_AIR);
            }
    fix ddx = px - ex, ddz = pz - ez;
    fix dist = (fix)isqrt64((uint64_t)((int64_t)ddx * ddx + (int64_t)ddz * ddz));
    if (dist < 4 * FQ) hurt_player(8, "explosion");
    light_update_at(cx, cz);
    view_valid = 0;
}

static void shoot_arrow(struct mob *m)
{
    int slot = -1;
    for (int i = 0; i < MAX_ARROWS; i++) if (!arrows[i].alive) { slot = i; break; }
    if (slot < 0) return;
    fix ex = m->x, ey = m->y + 117965, ez = m->z;
    fix tx = px, ty = py + 98304, tz = pz;
    fix dx = tx - ex, dy = ty - ey, dz = tz - ez;
    fix dist = (fix)isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz));
    if (dist < FQ) return;
    fix speed = 12 * FQ;
    struct arrow *a = &arrows[slot];
    a->alive = 1; a->life = 300;
    a->x = ex; a->y = ey; a->z = ez;
    a->vx = fdiv(fmul(dx, speed), dist);
    a->vy = fdiv(fmul(dy, speed), dist) + 2 * FQ;
    a->vz = fdiv(fmul(dz, speed), dist);
    log_mob("skeleton arrow at", 2);
}

static int player_hit_mob(void)
{
    /* nearest mob within 3.6 blocks and inside a 20 degree cone of the look */
    int fx, fy, fz, rx, rz, ux, uy, uz;
    look_vectors(&fx, &fy, &fz, &rx, &rz, &ux, &uy, &uz);
    int best = -1; fix bestd = 0;
    fix ex = px, ey = py + EYE_HEIGHT, ez = pz;
    for (int i = 0; i < MAX_MOBS; i++) {
        struct mob *m = &mobs[i];
        if (!m->alive) continue;
        fix dx = m->x - ex, dy = (m->y + (mobdefs[m->type].height_q / 2)) - ey, dz = m->z - ez;
        fix d = (fix)isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz));
        if (d > 0 && d < 58 * FQ / 10) {
            fix dot = fmul(dx, fx) + fmul(dy, fy) + fmul(dz, fz);
            if (dot > 0 && fdiv(dot, d) > 56000) {
                if (best < 0 || d < bestd) { best = i; bestd = d; }
            }
        }
    }
    return best;
}

static int damage_mob(int i, int dmg)
{
    struct mob *m = &mobs[i];
    if (!m->alive) return 0;
    m->hp -= dmg;
    m->hurt = 15;
    sfx_mob(m->type);
    if (m->hp <= 0) {
        m->alive = 0;
        wincraft_log("mob killed");
        log_mob("mob killed", m->type);
        return 1;
    }
    return 0;
}

/* ---- world drawing ----------------------------------------------------- */
/* per-row precomputed sky values (filled by render_world): the gradient
 * depends on dy only, and the sun dot product and the cloud plane
 * coordinates vary linearly with x, so the per-pixel work is one shift,
 * one table read and one blend at most. */
static fix sky_row_r, sky_row_g, sky_row_b;
static fix sky_row_sun0, sky_row_dsun;
static fix sky_row_cx0, sky_row_dcx, sky_row_cz0, sky_row_dcz;
static int sky_row_fade;           /* 0 = no cloud band in this row */

static fix sky_pixel_color(fix dx, fix dy, fix dz, int x)
{
    fix r = sky_row_r, g = sky_row_g, b = sky_row_b;
    /* sun and moon discs along a tilted arc (no sqrt: the ray is close to unit) */
    fix dot = sky_row_sun0 + ((x * sky_row_dsun) >> 7);
    if (dot > 51200) {
        if (sun_dy > 0) { r = 255 << 16; g = 240 << 16; b = 170 << 16; }
        else { r = 220 << 16; g = 226 << 16; b = 240 << 16; }
    }
    /* flat cloud layer: 64x64 tiling map, 1-block cells */
    if (CLOUDS_ON && sky_row_fade) {
        int ix = ((sky_row_cx0 + ((x * sky_row_dcx) >> 7)) >> 16) & 63;
        int iz = ((sky_row_cz0 + ((x * sky_row_dcz) >> 7)) >> 16) & 63;
        int d = cloud_map[(iz << 6) | ix];
        if (d > 132) {
            int al = (d - 132) * 4;
            if (al > 150) al = 150;
            al = (al * sky_row_fade) >> 8;
            r += ((cloud_cr - r) >> 8) * al;
            g += ((cloud_cg - g) >> 8) * al;
            b += ((cloud_cb - b) >> 8) * al;
        }
    }
    /* stars at night on the upper hemisphere */
    if (is_night_now && dy > 0) {
        uint32_t h = hash_u32((uint32_t)(dx >> 9) + 77u, (uint32_t)(dz >> 9) + 13u,
                              (uint32_t)(dy >> 9), 0x57a25u);
        if ((h & 511) == 0) { r = 230 << 16; g = 230 << 16; b = 240 << 16; }
    }
    return pack_rgb(r >> 16, g >> 16, b >> 16);
}

static void render_world(int ww, int wh)
{
    if (ww < 64) ww = 64;
    if (wh < 64) wh = 64;
    (void)ww; (void)wh;
    int rw = 96, rh = 72;        /* fixed 4:3 internal buffer, cheap under TCG */
    view_w = rw; view_h = rh;

    compute_sky();
    {
        int l = (int)(day_light >> 16);
        if (l > 235) l = 235;
        int cr = l + 18, cg = l + 18, cb = l + 24;
        if (cr > 255) cr = 255;
        if (cg > 255) cg = 255;
        if (cb > 255) cb = 255;
        cloud_cr = cr << 16; cloud_cg = cg << 16; cloud_cb = cb << 16;
    }
    int fx, fy, fz, rx, rz, ux, uy, uz;
    look_vectors(&fx, &fy, &fz, &rx, &rz, &ux, &uy, &uz);
    fix aspect = (fix)(((int64_t)rw << 16) / rh);
    fix tanh = tan_half_q16();
    fix denom = fmul(aspect, tanh);
    int maxdist = wcui_opt_distance();
    fix max_t = maxdist << 16;
    fix ox = px, oy = py + EYE_HEIGHT, oz = pz;

    for (int y = 0; y < rh; y++) {
        fix v = (fix)(((int64_t)(rh - 2 * y - 1) * tanh) / rh);
        fix upv_x = fmul(ux, v), upv_y = fmul(uy, v), upv_z = fmul(uz, v);
        fix row_dy = fy + upv_y;
        fix row_inv_dy = row_dy > 0 ? fdiv(FQ, row_dy) : 0;
        {
            fix t = row_dy < 0 ? 0 : row_dy;
            sky_row_r = horizon_r + fmul(t, sky_r - horizon_r);
            sky_row_g = horizon_g + fmul(t, sky_g - horizon_g);
            sky_row_b = horizon_b + fmul(t, sky_b - horizon_b);
            fix u0 = (fix)(((int64_t)(1 - rw) * denom) / rw);
            fix u1 = (fix)(((int64_t)(rw - 1) * denom) / rw);
            fix dx0 = fx + fmul(rx, u0) + upv_x, dx1 = fx + fmul(rx, u1) + upv_x;
            fix dz0 = fz + fmul(rz, u0) + upv_z, dz1 = fz + fmul(rz, u1) + upv_z;
            fix sdy = fmul(row_dy, sun_dy);
            fix s0 = fmul(dx0, sun_dx) + sdy + fmul(dz0, sun_dz);
            fix s1 = fmul(dx1, sun_dx) + sdy + fmul(dz1, sun_dz);
            sky_row_sun0 = s0;
            sky_row_dsun = (s1 - s0) / rw * 128;
            if (CLOUDS_ON && row_dy > 4500 && row_inv_dy > 0) {
                fix cx0 = fmul(dx0, row_inv_dy) + cloud_x, cx1 = fmul(dx1, row_inv_dy) + cloud_x;
                fix cz0 = fmul(dz0, row_inv_dy) + cloud_z, cz1 = fmul(dz1, row_inv_dy) + cloud_z;
                int fade = ((row_dy - 4500) * 150) >> 12;
                if (fade > 150) fade = 150;
                sky_row_cx0 = cx0; sky_row_dcx = (cx1 - cx0) / rw * 128;
                sky_row_cz0 = cz0; sky_row_dcz = (cz1 - cz0) / rw * 128;
                sky_row_fade = fade;
            } else {
                sky_row_fade = 0;
            }
        }
        for (int x = 0; x < rw; x++) {
            fix u = (fix)(((int64_t)(2 * x + 1 - rw) * denom) / rw);
            fix dx = fx + fmul(rx, u) + upv_x;
            fix dy = row_dy;
            fix dz = fz + fmul(rz, u) + upv_z;
            int bx, by, bz, nx = 0, ny = 0, nz = 0;
            fix t;
            uint32_t col;
            if (!raycast(ox, oy, oz, dx, dy, dz, max_t, 0, &bx, &by, &bz, &nx, &ny, &nz, &t)) {
                col = sky_pixel_color(dx, dy, dz, x);
                view_zb[y * rw + x] = 0xFFFF;
            } else {
                uint8_t b = world[widx(bx, by, bz)];
                int axis = nx != 0 ? 0 : (ny != 0 ? 1 : 2);
                int tile;
                if (axis == 1) tile = ny > 0 ? bdef[b].top : bdef[b].bottom;
                else if (axis == 0) tile = bdef[b].side;
                else tile = bdef[b].side;
                fix hx = ox + fmul(dx, t), hy = oy + fmul(dy, t), hz = oz + fmul(dz, t);
                int tu, tv;
                if (axis == 0) {
                    tu = ((hz >> 12) & 15);
                    tv = 15 - ((hy >> 12) & 15);
                    if (nx < 0) tu = 15 - tu;
                } else if (axis == 1) {
                    tu = ((hx >> 12) & 15);
                    tv = ((hz >> 12) & 15);
                } else {
                    tu = ((hx >> 12) & 15);
                    tv = 15 - ((hy >> 12) & 15);
                    if (nz > 0) tu = 15 - tu;
                }
                uint32_t tc = tex_atlas[tile][tv * 16 + tu];
                if (mine_prog > 0 && bx == mine_x && by == mine_y && bz == mine_z) {
                    /* crack overlay: the block darkens as the hold goes on */
                    int crack = mine_need > 0 ? mine_prog * 160 / mine_need : 0;
                    int f = 256 - crack;
                    if (f < 0) f = 0;
                    tc = (((tc >> 16) & 255) * f >> 8) << 16 |
                         (((tc >> 8) & 255) * f >> 8) << 8 |
                         ((tc & 255) * f >> 8);
                }
                int shade = axis == 1 ? (ny > 0 ? 256 : 128) : (axis == 0 ? 200 : 160);
                int lr, lg, lb;
                if (b == WC_B_TORCH || b == WC_B_LAVA) {
                    shade = 256; lr = lg = lb = 255;
                } else {
                    /* step 14: light of the cell in front of the hit face */
                    light_sample(bx + nx, by + ny, bz + nz, &lr, &lg, &lb);
                }
                int rr = (int)(((tc >> 16) & 255) * shade / 256) * lr / 255;
                int gg = (int)(((tc >> 8) & 255) * shade / 256) * lg / 255;
                int bb = (int)((tc & 255) * shade / 256) * lb / 255;
                /* distance fog into the sky colour */
                int fogstart = maxdist * 1000 / 65536 * 65536 * 6 / 10; /* 60% */
                fix fq = 0;
                if (t > fogstart && max_t > fogstart)
                    fq = (fix)(((int64_t)(t - fogstart) << 16) / (max_t - fogstart));
                if (fq > 0) {
                    int f = fq >> 16;
                    int sr = (int)(horizon_r >> 16), sg = (int)(horizon_g >> 16), sb = (int)(horizon_b >> 16);
                    rr = rr + (sr - rr) * f / 256;
                    gg = gg + (sg - gg) * f / 256;
                    bb = bb + (sb - bb) * f / 256;
                }
                col = pack_rgb(rr, gg, bb);
                int zq = t >> 8;
                if (zq > 65000) zq = 65000;
                view_zb[y * rw + x] = (uint16_t)zq;
            }
            view_fb[y * rw + x] = col;
        }
    }

    /* crosshair target outline: project the 8 corners of the targeted block */
    if (target_valid) {
        fix focalX = (fix)(((int64_t)(rw / 2) << 16) / denom);
        fix focalY = (fix)(((int64_t)(rh / 2) << 16) / tanh);
        int sx[8], sy[8], ok[8];
        for (int i = 0; i < 8; i++) {
            fix wx = (tx_b + ((i & 1) ? 1 : 0)) << 16;
            fix wy = (ty_b + ((i & 2) ? 1 : 0)) << 16;
            fix wz = (tz_b + ((i & 4) ? 1 : 0)) << 16;
            fix vx = wx - ox, vy = wy - oy, vz = wz - oz;
            fix camx = fmul(vx, rx) + fmul(vz, rz);
            fix camy = fmul(vx, ux) + fmul(vy, uy) + fmul(vz, uz);
            fix camz = fmul(vx, fx) + fmul(vy, fy) + fmul(vz, fz);
            if (camz < 2000) { ok[i] = 0; continue; }
            sx[i] = rw / 2 + (int)(((int64_t)fmul(camx, focalX) / camz));
            sy[i] = rh / 2 - (int)(((int64_t)fmul(camy, focalY) / camz));
            ok[i] = 1;
        }
        static const int edges[12][2] = {
            {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}
        };
        for (int e = 0; e < 12; e++) {
            int a = edges[e][0], b = edges[e][1];
            if (!ok[a] || !ok[b]) continue;
            int x0 = sx[a], y0 = sy[a], x1 = sx[b], y1 = sy[b];
            int steps = (x1 - x0 < 0 ? x0 - x1 : x1 - x0) + (y1 - y0 < 0 ? y0 - y1 : y1 - y0);
            if (steps < 1) continue;
            for (int s = 0; s <= steps; s++) {
                int xx = x0 + (x1 - x0) * s / steps;
                int yy = y0 + (y1 - y0) * s / steps;
                if (xx < 1 || yy < 1 || xx >= rw - 1 || yy >= rh - 1) continue;
                if (view_zb[yy * rw + xx] < 65000) {
                    int zq = view_zb[yy * rw + xx];
                    if ((fix)(zq << 8) + 12 * FQ < target_dist) continue;
                }
                view_fb[yy * rw + xx] = 0x141414;
                view_fb[yy * rw + xx - 1] = 0xF4F4F4;
                view_fb[yy * rw + xx + 1] = 0xF4F4F4;
                view_fb[yy * rw + xx - rw] = 0xF4F4F4;
                view_fb[yy * rw + xx + rw] = 0xF4F4F4;
            }
        }
    }

    /* mob billboards, back to front */
    fix focalXs = (fix)(((int64_t)(rw / 2) << 16) / denom);
    fix focalYs = (fix)(((int64_t)(rh / 2) << 16) / tanh);
    int order[MAX_MOBS]; fix dzs[MAX_MOBS]; int count = 0;
    for (int i = 0; i < MAX_MOBS; i++) if (mobs[i].alive) {
        struct mob *m = &mobs[i];
        fix vx = m->x - ox, vy = (m->y + (mobdefs[m->type].height_q / 2)) - oy, vz = m->z - oz;
        fix camz = fmul(vx, fx) + fmul(vy, fy) + fmul(vz, fz);
        if (camz < 0) continue;
        order[count] = i; dzs[count] = camz; count++;
    }
    for (int a = 0; a < count; a++)
        for (int b = a + 1; b < count; b++)
            if (dzs[b] > dzs[a]) { fix t = dzs[a]; dzs[a] = dzs[b]; dzs[b] = t; int q = order[a]; order[a] = order[b]; order[b] = q; }
    for (int k = 0; k < count; k++) {
        struct mob *m = &mobs[order[k]];
        fix vx = m->x - ox, vy = (m->y + (mobdefs[m->type].height_q / 2)) - oy, vz = m->z - oz;
        fix camx = fmul(vx, rx) + fmul(vz, rz);
        fix camy = fmul(vx, ux) + fmul(vy, uy) + fmul(vz, uz);
        fix camz = fmul(vx, fx) + fmul(vy, fy) + fmul(vz, fz);
        if (camz < 1 * FQ) continue;
        if (camz > max_t) continue;
        fix sxq = (fix)(((int64_t)fmul(camx, focalXs) << 16) / camz);
        fix syq = (fix)(((int64_t)fmul(camy, focalYs) << 16) / camz);
        int cx = rw / 2 + (sxq >> 16);
        int cy = rh / 2 - (syq >> 16);
        fix hw = mobdefs[m->type].height_q;
        int hp = (int)(((int64_t)hw * focalYs / camz) >> 16);
        if (hp < 4 || hp > rh * 3) continue;
        int wp = hp * MW / MH;
        int left = cx - wp / 2, top = cy - hp / 2;
        uint16_t zq = (uint16_t)(camz >> 8);
        for (int yy = 0; yy < hp; yy++) {
            int py2 = top + yy;
            if (py2 < 0 || py2 >= rh) continue;
            int ty2 = yy * MH / hp;
            for (int xx = 0; xx < wp; xx++) {
                int px2 = left + xx;
                if (px2 < 0 || px2 >= rw) continue;
                uint32_t c = mob_tex[m->type][ty2 * MW + (xx * MW / wp)];
                if (!c) continue;
                if (view_zb[py2 * rw + px2] < zq) continue;
                int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
                int mlr, mlg, mlb;
                light_sample((int)(m->x >> 16), (int)(m->y >> 16), (int)(m->z >> 16), &mlr, &mlg, &mlb);
                r = r * mlr / 255; g = g * mlg / 255; b = b * mlb / 255;
                if (m->hurt > 0) { r = (r + 255) / 2; g = g / 2; b = b / 2; }
                view_fb[py2 * rw + px2] = pack_rgb(r, g, b);
            }
        }
    }
    /* arrows */
    for (int i = 0; i < MAX_ARROWS; i++) {
        if (!arrows[i].alive) continue;
        struct arrow *a = &arrows[i];
        fix vx = a->x - ox, vy = a->y - oy, vz = a->z - oz;
        fix camx = fmul(vx, rx) + fmul(vz, rz);
        fix camy = fmul(vx, ux) + fmul(vy, uy) + fmul(vz, uz);
        fix camz = fmul(vx, fx) + fmul(vy, fy) + fmul(vz, fz);
        if (camz < FQ) continue;
        int cx = rw / 2 + (int)(((int64_t)fmul(camx, focalXs) / camz) >> 16);
        int cy = rh / 2 - (int)(((int64_t)fmul(camy, focalYs) / camz) >> 16);
        uint16_t zq = (uint16_t)(camz >> 8);
        for (int yy = -3; yy <= 3; yy++)
            for (int xx = -1; xx <= 1; xx++) {
                int x2 = cx + xx, y2 = cy + yy;
                if (x2 < 0 || y2 < 0 || x2 >= rw || y2 >= rh) continue;
                if (view_zb[y2 * rw + x2] < zq) continue;
                view_fb[y2 * rw + x2] = 0xD8D0B8;
            }
    }
    view_valid = 1;
}

/* ---- game logic -------------------------------------------------------- */
static void compute_target(void)
{
    int fx, fy, fz, rx, rz, ux, uy, uz;
    look_vectors(&fx, &fy, &fz, &rx, &rz, &ux, &uy, &uz);
    target_valid = 0;
    mob_target_valid = 0;
    if (g_state != WC_SC_PLAY) return;
    mob_target = player_hit_mob();
    mob_target_valid = mob_target >= 0;
    int bx, by, bz;
    int hit = raycast(px, py + EYE_HEIGHT, pz, fx, fy, fz, 5 * FQ + FQ / 2, 1,
                &bx, &by, &bz, &tnx, &tny, &tnz, &target_dist);
    if (hit) {
        target_valid = 1; tx_b = bx; ty_b = by; tz_b = bz;
    }
}

static uint8_t drop_of(uint8_t b)
{
    switch (b) {
    case WC_B_GRASS: return WC_B_DIRT;
    case WC_B_STONE: return WC_B_COBBLESTONE;
    case WC_B_COAL_ORE: return WC_I_COAL;
    case WC_B_WATER: return WC_B_AIR;
    case WC_B_LAVA: return WC_B_AIR;
    case WC_B_BEDROCK: return WC_B_AIR;
    default: return b;
    }
}

static void break_target(int bx, int by, int bz)
{
    uint8_t b = get_block(bx, by, bz);
    if (b == WC_B_AIR || bdef[b].hard < 0) return;
    set_block_raw(bx, by, bz, WC_B_AIR);
    record_edit(bx, by, bz, WC_B_AIR);
    uint8_t drop = drop_of(b);
    if (drop != WC_B_AIR) wcui_inv_add(drop, 1);
    serial_write("wincraft: block broken ");
    serial_write_dec((uint64_t)b);
    serial_write(" at ");
    serial_write_dec((uint64_t)bx); serial_write(",");
    serial_write_dec((uint64_t)by); serial_write(",");
    serial_write_dec((uint64_t)bz);
    serial_write("\n");
    sfx(SFX_BREAK);
    light_update_at(bx, bz);
    mine_prog = 0;
    view_valid = 0;
    compute_target();
}

/* Hold the left button: the targeted block breaks after its hardness time
 * (mine_ticks in wincraft_logic.hpp, faster with the wood pickaxe). */
static void update_mining(int left, int steps)
{
    if (!left) { mine_prog = 0; return; }
    if (!target_valid || mob_target_valid) { mine_prog = 0; return; }
    uint8_t b = get_block(tx_b, ty_b, tz_b);
    int need = wcui_mine_ticks((int)bdef[b].hard);
    if (need <= 0) { mine_prog = 0; return; }
    if (mine_prog > 0 && mine_x == tx_b && mine_y == ty_b && mine_z == tz_b) {
        mine_prog += steps;
    } else {
        mine_prog = steps; mine_need = need;
        mine_x = tx_b; mine_y = ty_b; mine_z = tz_b;
        serial_write("wincraft: mining block ");
        serial_write_dec((uint64_t)b);
        serial_write(" need=");
        serial_write_dec((uint64_t)need);
        serial_write(" tool=");
        serial_write_dec((uint64_t)wcui_mine_tool());
        serial_write("\n");
    }
    mine_need = need;
    if (mine_prog >= need) break_target(tx_b, ty_b, tz_b);
}

static void key_place_or_use(void)
{
    int sel = wcui_selected_item();
    if (sel == WC_I_BREAD) {
        if (wcui_eat_selected()) {
            hunger = wc_surv_eat(hunger, 5);
            wincraft_log("ate bread");
            sfx(SFX_EAT);
        }
        return;
    }
    if (target_valid) {
        uint8_t tb = get_block(tx_b, ty_b, tz_b);
        if (tb == WC_B_CRAFTING_TABLE) {
            g_state = WC_SC_CRAFT; wcui_set_screen(WC_SC_CRAFT);
            wincraft_log("crafting table opened");
            sfx(SFX_CLICK);
            return;
        }
        if (tb == WC_B_CHEST) {
            g_state = WC_SC_CHEST; wcui_set_screen(WC_SC_CHEST);
            wincraft_log("chest opened");
            sfx(SFX_CLICK);
            return;
        }
        if (tb == WC_B_FURNACE) {
            g_state = WC_SC_FURNACE; wcui_set_screen(WC_SC_FURNACE);
            wincraft_log("furnace opened");
            sfx(SFX_CLICK);
            return;
        }
    }
    if (sel < 1 || sel >= WC_BLOCK_COUNT) return;
    if (!target_valid) return;
    if (wcui_inv_count(sel) <= 0) return;
    int nx = tx_b + tnx, ny = ty_b + tny, nz = tz_b + tnz;
    if (nx < 0 || nx >= WX || ny < 0 || ny >= WY || nz < 0 || nz >= WZ) return;
    uint8_t cur = get_block(nx, ny, nz);
    if (cur != WC_B_AIR && cur != WC_B_WATER && cur != WC_B_LAVA) return;
    /* do not place a solid block inside the player */
    int px0 = (px - PLAYER_HW) >> 16, px1 = (px + PLAYER_HW) >> 16;
    int py0 = py >> 16, py1 = (py + PLAYER_H) >> 16;
    int pz0 = (pz - PLAYER_HW) >> 16, pz1 = (pz + PLAYER_HW) >> 16;
    if (bdef[sel].solid && nx >= px0 && nx <= px1 && ny >= py0 && ny <= py1 && nz >= pz0 && nz <= pz1)
        return;
    set_block_raw(nx, ny, nz, (uint8_t)sel);
    record_edit(nx, ny, nz, (uint8_t)sel);
    wcui_inv_take(sel, 1);
    serial_write("wincraft: block placed ");
    serial_write_dec((uint64_t)sel);
    serial_write(" at ");
    serial_write_dec((uint64_t)nx); serial_write(",");
    serial_write_dec((uint64_t)ny); serial_write(",");
    serial_write_dec((uint64_t)nz);
    serial_write("\n");
    sfx(SFX_PLACE);
    light_update_at(nx, nz);
    if (sel == WC_B_TORCH) {
        serial_write("wincraft: torch light 14 at ");
        serial_write_dec((uint64_t)nx); serial_write(",");
        serial_write_dec((uint64_t)ny); serial_write(",");
        serial_write_dec((uint64_t)nz);
        serial_write("\n");
    }
    view_valid = 0;
    compute_target();
}

static void update_player(fix dt)
{
    int fwd_key = keyboard_scancode_down(0x11) || keyboard_scancode_down(0x2C); /* W / Z */
    int back_key = keyboard_scancode_down(0x1F);                               /* S */
    int left_key = keyboard_scancode_down(0x1E) || keyboard_scancode_down(0x10); /* A / Q */
    int right_key = keyboard_scancode_down(0x20);                              /* D */
    int jump_key = keyboard_scancode_down(0x39);
    int run = keyboard_scancode_down(0x2A) || keyboard_scancode_down(0x36);
    int f = (fwd_key ? 1 : 0) - (back_key ? 1 : 0);
    int s = (right_key ? 1 : 0) - (left_key ? 1 : 0);
    int sy = qsin(yaw), cy = qcos(yaw);
    fix spd = run ? (int)(5.6 * FQ) : (int)(4.3 * FQ);
    fix want_x = 0, want_z = 0;
    if (f || s) {
        /* forward = (sin yaw, -cos yaw), right = (cos yaw, sin yaw) */
        fix dx = f * sy + s * cy;
        fix dz = -f * cy + s * sy;
        fix len = (fix)isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dz * dz));
        if (len > 0) { want_x = fdiv(fmul(dx, spd), len); want_z = fdiv(fmul(dz, spd), len); }
    }
    pvx = want_x; pvz = want_z;
    pvy -= fmul(28 * FQ, dt);
    if (jump_key && on_ground) { pvy = 9 * FQ; on_ground = 0; }
    fix before_y = py;
    int was_ground = on_ground;
    move_entity(&px, &py, &pz, &pvx, &pvy, &pvz, dt, PLAYER_HW, PLAYER_H, &on_ground);
    /* fall damage */
    if (!on_ground) {
        if (py > fall_peak) fall_peak = py;
    } else {
        if (!was_ground) {
            fix drop = fall_peak - py;
            int dmg = wc_surv_fall_damage((int)(drop >> 16));
            if (dmg > 0) hurt_player(dmg, "fall");
        }
        fall_peak = py;
    }
    if (py < 0) { py = 0; pvy = 0; }
    (void)before_y;
    /* hunger, natural regeneration, starvation: see wincraft_survival.h */
    {
        int regen = 0;
        int starve = wc_surv_step(&health, &hunger, &hunger_timer, &regen_timer, &regen);
        if (starve) hurt_player(starve, "hunger");
    }
    if (hurt_flash > 0) hurt_flash--;
}

static void update_day(int ticks)
{
    day_time += ticks;
    if (day_time >= DAY_CYCLE) day_time %= DAY_CYCLE;
    compute_sky();
    if (is_night_now != was_night) {
        was_night = is_night_now;
        wincraft_log(is_night_now ? "night" : "day");
        spawn_timer = 0;
    }
}

static void update_arrows(fix dt)
{
    for (int i = 0; i < MAX_ARROWS; i++) {
        struct arrow *a = &arrows[i];
        if (!a->alive) continue;
        a->life--;
        if (a->life <= 0) { a->alive = 0; continue; }
        a->vy -= fmul(6 * FQ, dt);
        a->x += fmul(a->vx, dt); a->y += fmul(a->vy, dt); a->z += fmul(a->vz, dt);
        int bx = a->x >> 16, by = a->y >> 16, bz = a->z >> 16;
        if (solid_at(bx, by, bz)) { a->alive = 0; continue; }
        fix dx = px - a->x, dy = (py + 1 * FQ) - a->y, dz = pz - a->z;
        if ((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz < (int64_t)(FQ) * FQ) {
            a->alive = 0;
            wincraft_log("arrow hit");
            hurt_player(2, "arrow");
        }
    }
}

static void update_mobs(fix dt)
{
    for (int i = 0; i < MAX_MOBS; i++) {
        struct mob *m = &mobs[i];
        if (!m->alive) continue;
        const struct mobdef *d = &mobdefs[m->type];
        if (m->hurt > 0) m->hurt--;
        if (m->cd > 0) m->cd--;
        fix dx = px - m->x, dz = pz - m->z;
        fix dist2 = (fix)((int64_t)dx * dx + (int64_t)dz * dz);
        fix dist = (fix)isqrt64((uint64_t)dist2);
        fix distb = dist >> 16;
        if (distb > 64) {  /* outside the loaded area: despawn */
            m->alive = 0;
            log_mob("mob despawn", m->type);
            continue;
        }
        if (d->hostile && !is_night_now && dist > 32 * FQ) {
            m->alive = 0;
            log_mob("mob despawn", m->type);
            continue;
        }
        if (d->hostile) {
            fix dirx = dist > 0 ? fdiv(dx, dist) : 0;
            fix dirz = dist > 0 ? fdiv(dz, dist) : 0;
            if (m->type == 0) { /* creeper: approach, fuse, explode */
                m->vx = fmul(dirx, d->speed_q);
                m->vz = fmul(dirz, d->speed_q);
                if (dist < 2 * FQ + FQ / 2) {
                    m->fuse++;
                    m->vx = m->vz = 0;
                } else if (m->fuse > 0) m->fuse--;
                if (m->fuse >= 90) {
                    m->alive = 0;
                    explode_at(m->x, m->y, m->z);
                    continue;
                }
            } else if (m->type == 1) { /* zombie: chase and hit */
                m->vx = fmul(dirx, d->speed_q);
                m->vz = fmul(dirz, d->speed_q);
                if (dist < 2 * FQ && m->cd == 0) {
                    m->cd = 100;
                    wincraft_log("zombie hit");
                    hurt_player(d->dmg, "zombie");
                }
            } else if (m->type == 2) { /* skeleton: keep distance and shoot */
                if (dist > 9 * FQ) { m->vx = fmul(dirx, d->speed_q); m->vz = fmul(dirz, d->speed_q); }
                else if (dist < 4 * FQ) { m->vx = -fmul(dirx, d->speed_q); m->vz = -fmul(dirz, d->speed_q); }
                else { m->vx = -fmul(dirz, d->speed_q / 2); m->vz = fmul(dirx, d->speed_q / 2); }
                if (m->cd == 0 && dist < 16 * FQ) {
                    m->cd = 180;
                    shoot_arrow(m);
                }
            } else { /* spider: chase, jump, climb walls */
                m->vx = fmul(dirx, d->speed_q);
                m->vz = fmul(dirz, d->speed_q);
                if (m->on_ground && m->cd == 0 && dist < 7 * FQ) {
                    m->vy = 5 * FQ; m->on_ground = 0; m->cd = 70;
                    wincraft_log("spider jumps");
                }
                if (dist < 2 * FQ && m->cd == 0) {
                    m->cd = 90;
                    wincraft_log("spider hit");
                    hurt_player(d->dmg, "spider");
                }
            }
        } else {
            /* passive wandering */
            if (m->ai_timer <= 0) {
                uint32_t r = hash_u32((uint32_t)(timer_ticks() & 0xffff), (uint32_t)i, 99, world_seed);
                m->ai_timer = 150 + (int)(r & 255);
                m->tx = (int)((r >> 8) & 1023);
                m->state = ((r >> 20) & 3) == 0 ? 0 : 1;
            } else m->ai_timer--;
            if (m->state) {
                m->vx = fmul(qsin(m->tx), d->speed_q);
                m->vz = fmul(qcos(m->tx), -d->speed_q);
            } else { m->vx = m->vz = 0; }
        }
        m->vy -= fmul(28 * FQ, dt);
        fix pvx_before = m->vx, pvz_before = m->vz;
        move_entity(&m->x, &m->y, &m->z, &m->vx, &m->vy, &m->vz, dt, 20000, d->height_q, &m->on_ground);
        /* spider climbs when its horizontal move gets blocked */
        if (m->type == 3 && (pvx_before != 0 || pvz_before != 0) && m->vx == 0 && m->vz == 0)
            m->vy = 3 * FQ;
        /* passive mobs hop over a one-block step when blocked */
        if (!d->hostile && (pvx_before != 0 || pvz_before != 0) && m->vx == 0 && m->vz == 0 && m->on_ground)
            m->vy = 5 * FQ;
        if (m->y < 0) { m->y = 0; m->vy = 0; }
        /* mobs drown/fall out of the world or stand in water: despawn slowly */
    }
    update_arrows(dt);

    /* spawning pass every 2 seconds */
    if (spawn_timer > 0) spawn_timer--;
    else {
        spawn_timer = 200;
        if (is_night_now && mob_count(1) < 6) {
            int type = (int)(hash_u32((uint32_t)timer_ticks(), 3, world_seed, 1) % 4);
            spawn_mob(type, 12 + (int)(hash_u32((uint32_t)timer_ticks(), 5, world_seed, 2) % 17));
        }
        if (!is_night_now && mob_count(0) < 6) {
            int type = 4 + (int)(hash_u32((uint32_t)timer_ticks(), 7, world_seed, 3) % 5);
            spawn_mob(type, 16 + (int)(hash_u32((uint32_t)timer_ticks(), 9, world_seed, 4) % 21));
        }
    }
}

/* step 15: HUD biome label of the column under the player. */
static const char *const biome_hud_name[WC_BIOME_COUNT] = {
    "Ocean", "Plage", "Plaines", "Foret", "Desert", "Neige"
};
static int hud_biome = -1;
static void update_biome_hud(void)
{
    int bx = px >> 16, bz = pz >> 16;
    if (bx < 0) bx = 0;
    if (bx >= WX) bx = WX - 1;
    if (bz < 0) bz = 0;
    if (bz >= WZ) bz = WZ - 1;
    int b = biome_map[bz * WX + bx];
    if (b == hud_biome) return;
    hud_biome = b;
    wcui_set_biome(biome_hud_name[b]);
    serial_write("wincraft: hud biome ");
    serial_write(wc_biomes[b].name);
    serial_write("\n");
}

static void start_solo(void)
{
    wcui_set_screen(WC_SC_PLAY);
    g_state = WC_SC_PLAY; need_recenter = 1;
    if (load_world()) {
        wcui_set_screen(WC_SC_PLAY);
        wincraft_log("world loaded");
    } else {
        world_seed = (uint32_t)timer_ticks() * 2654435761u + 0x2545F491u;
        edit_count = 0;
        day_time = 4800;
        gen_world(world_seed);
        wcui_reset_kit();
        wcui_chest_clear();
        wcui_furnace_clear();
        respawn_player();
        was_night = 0;
        compute_sky();
        serial_write("wincraft: world created seed=");
        serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
        serial_write("\n");
        log_biomes();
        log_caves_ores();
        log_trees();
    }
    light_rebuild_all();
    compute_sky();
    was_night = is_night_now;
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    spawn_timer = 50;
    view_valid = 0;
    last_frame_tick = timer_ticks();
    fps_start_tick = last_frame_tick;
    fps_frames = 0;
    compute_target();
    hud_biome = -1;
    update_biome_hud();
    music_resume_tick = (int)timer_ticks() + 10;
}

/* ---- public API -------------------------------------------------------- */
void wincraft_open(void)
{
    wcui_init();
    if (!textures_ready) {
        gen_textures();
        gen_mob_sprites();
        gen_music();
        textures_ready = 1;
    }
    load_options();
    active = 1;
    g_quit = 0;
    g_focused = 0;
    g_state = WC_SC_TITLE;
    wcui_set_screen(WC_SC_TITLE);
    view_valid = 0;
    serial_write("wincraft: opened\n");
    serial_write("wincraft: title ready\n");
}

int wincraft_active(void) { return active; }
int wincraft_captures_mouse(void) { return active && g_focused && g_state == WC_SC_PLAY; }
int wincraft_take_quit(void) { int q = g_quit; g_quit = 0; return q; }
int wincraft_wants_frame(void) { return active && g_focused && (g_state == WC_SC_PLAY || g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS); }

void wincraft_close(void)
{
    if (!active) return;
    if (g_state != WC_SC_TITLE && g_state != WC_SC_OPTIONS) save_world();
    active = 0;
    g_focused = 0;
    wincraft_log("closed");
}

void wincraft_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS) {
        if (!view_valid) { /* nothing */ }
        wcui_draw_screen(g_state, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
        return;
    }
    if (!view_valid) render_world(w, h);
    if (view_valid && g_state != WC_SC_TITLE)
        gfx_blit_surface_scaled(view_fb, view_w, view_h, x, y, w, h);
    int show_cross = (g_state == WC_SC_PLAY);
    wcui_draw_hud(x, y, w, h, health, hunger, is_night_now ? 1 : 0, show_cross);
    if (g_state == WC_SC_PAUSE) wcui_draw_screen(WC_SC_PAUSE, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_DEAD) wcui_draw_screen(WC_SC_DEAD, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_INV) wcui_draw_screen(WC_SC_INV, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_CRAFT) wcui_draw_screen(WC_SC_CRAFT, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_CHEST) wcui_draw_screen(WC_SC_CHEST, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_FURNACE) wcui_draw_screen(WC_SC_FURNACE, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    if (hurt_flash > 0) gfx_blend_rect(x, y, w, h, gfx_rgb(0xD0, 0x20, 0x20), hurt_flash * 4);
}

void wincraft_wheel(int delta)
{
    if (!active || g_state != WC_SC_PLAY) return;
    if (delta > 0) wcui_wheel(-1);
    else if (delta < 0) wcui_wheel(1);
}

void wincraft_key(int ch)
{
    if (!active) return;
    if (g_state == WC_SC_PLAY) {
        if (ch == 'e' || ch == 'E') {
            g_state = WC_SC_INV; wcui_set_screen(WC_SC_INV);
            wincraft_log("inventory opened");
        } else if (ch == 27) {
            g_state = WC_SC_PAUSE; wcui_set_screen(WC_SC_PAUSE);
            wincraft_log("pause");
        } else if (ch >= '1' && ch <= '9') {
            wcui_select_slot(ch - '1');
        }
        return;
    }
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST || g_state == WC_SC_FURNACE) {
        if (ch == 'e' || ch == 'E' || ch == 27) {
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
            wincraft_log("inventory closed");
        }
        return;
    }
    if (g_state == WC_SC_PAUSE) {
        if (ch == 27) { g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY); wincraft_log("resume"); }
        return;
    }
    if (g_state == WC_SC_OPTIONS) {
        if (ch == 27) { g_state = g_prev_screen; wcui_set_screen(g_prev_screen); save_options(); }
        return;
    }
    if (g_state == WC_SC_TITLE) {
        if (ch == '\n') wincraft_click(0, 0, 1, 0, 0, 1, 1);
    }
}

void wincraft_click(int mx, int my, int button, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    wcui_set_mouse(mx - wx, my - wy);
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_PAUSE ||
        g_state == WC_SC_DEAD || g_state == WC_SC_INV || g_state == WC_SC_CRAFT ||
        g_state == WC_SC_CHEST || g_state == WC_SC_FURNACE) {
        int prev = g_state;
        int act = wcui_click(mx - wx, my - wy, button, 0, 0, ww, wh);
        int arg = wcui_action_arg();
        switch (act) {
        case WC_ACT_TITLE_SOLO:
            sfx(SFX_CLICK);
            start_solo();
            break;
        case WC_ACT_TITLE_OPTIONS:
            g_prev_screen = WC_SC_TITLE;
            g_state = WC_SC_OPTIONS; wcui_set_screen(WC_SC_OPTIONS);
            wincraft_log("options opened");
            break;
        case WC_ACT_TITLE_QUIT:
            g_quit = 1;
            wincraft_log("quit");
            break;
        case WC_ACT_OPT_BACK:
            g_state = g_prev_screen; wcui_set_screen(g_prev_screen);
            save_options();
            wincraft_log("options saved");
            break;
        case WC_ACT_OPT_DIST_DEC: case WC_ACT_OPT_DIST_INC:
            serial_write("wincraft: option distance="); serial_write_dec((uint64_t)wcui_opt_distance()); serial_write("\n");
            save_options(); view_valid = 0; break;
        case WC_ACT_OPT_SENS_DEC: case WC_ACT_OPT_SENS_INC:
            serial_write("wincraft: option sensitivity="); serial_write_dec((uint64_t)wcui_opt_sensitivity()); serial_write("\n");
            save_options(); break;
        case WC_ACT_OPT_SOUND:
            wcui_opt_set_sound(wcui_opt_sound() ? 0 : 1);
            serial_write(wcui_opt_sound() ? "wincraft: option sound=on\n" : "wincraft: option sound=off\n");
            save_options(); break;
        case WC_ACT_OPT_FOV_DEC: case WC_ACT_OPT_FOV_INC:
            serial_write("wincraft: option fov="); serial_write_dec((uint64_t)wcui_opt_fov()); serial_write("\n");
            save_options(); view_valid = 0; break;
        case WC_ACT_PAUSE_RESUME:
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY); wincraft_log("resume"); break;
        case WC_ACT_PAUSE_SAVE:
            save_world(); wincraft_log("paused save"); break;
        case WC_ACT_PAUSE_OPTIONS:
            g_prev_screen = WC_SC_PAUSE;
            g_state = WC_SC_OPTIONS; wcui_set_screen(WC_SC_OPTIONS);
            wincraft_log("options opened");
            break;
        case WC_ACT_PAUSE_TITLE:
            save_world();
            g_state = WC_SC_TITLE; wcui_set_screen(WC_SC_TITLE);
            wincraft_log("title");
            break;
        case WC_ACT_DEAD_RESPAWN:
            respawn_player();
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
            wincraft_log("respawn");
            break;
        case WC_ACT_DEAD_TITLE:
            g_state = WC_SC_TITLE; wcui_set_screen(WC_SC_TITLE);
            wincraft_log("title");
            break;
        case WC_ACT_HOTBAR:
            wcui_select_slot(arg);
            break;
        case WC_ACT_INV_ITEM:
            wcui_select_item_for_slot(arg);
            log_str("hotbar selected ", wcui_item_name(arg));
            break;
        case WC_ACT_CRAFT_RECIPE:
            wcui_try_craft(arg);
            if (prev == WC_SC_INV || prev == WC_SC_CRAFT) view_valid = view_valid;
            sfx(SFX_CRAFT);
            break;
        default:
            break;
        }
        return;
    }
    if (g_state == WC_SC_PLAY) {
        if (button == 2) {
            /* right click: target a mob? no; interact / eat / place */
            key_place_or_use();
        } else if (button == 1) {
            compute_target();
            if (mob_target_valid) {
                int dmg = (wcui_selected_item() == WC_I_WOOD_SWORD) ? 6 : 4;
                damage_mob(mob_target, dmg);
            }
            /* blocks are broken by holding the button: see update_mining() */
        }
    }
}

int wincraft_frame(int mx, int my, int left, int right, int focused,
                   int wx, int wy, int ww, int wh)
{
    (void)right;
    if (!active) return 0;
    g_focused = focused;
    wcui_set_mouse(mx - wx, my - wy);
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS) {
        return 1;               /* scrolling panorama behind the menu */
    }
    if (g_state != WC_SC_PLAY) {
        return 0;
    }
    uint64_t now = timer_ticks();
    if (now == last_frame_tick) return 0;
    int steps = (int)(now - last_frame_tick);
    last_frame_tick = now;
    if (steps > 5) steps = 5;
    fix dt = (fix)(steps * 655);   /* 0.01 s per tick of the 100 Hz PIT */

    if (focused && ww > 10 && wh > 10) {
        int cx = wx + ww / 2, cy = wy + wh / 2;
        int dx = 0, dy = 0;
        if (need_recenter) {
            /* Coming back from a menu: put the pointer back at the window
             * centre without turning the view. */
            need_recenter = 0;
            mouse_warp(cx, cy);
        } else {
            dx = mx - cx; dy = my - cy;
        }
        if (dx || dy) {
            int sens = wcui_opt_sensitivity();
            yaw = (yaw + dx * sens / 5) & 1023;
            pitch -= dy * sens / 5;
            if (pitch > 185) pitch = 185;
            if (pitch < -185) pitch = -185;
            mouse_warp(cx, cy);
            compute_target();
        }
    }
    update_day(steps);
    if (g_state == WC_SC_PLAY) {
        update_player(dt);
        update_mobs(dt);
        wcui_furnace_tick(steps);
        update_biome_hud();
    }
    if (g_state == WC_SC_PLAY) compute_target();
    if (g_state == WC_SC_PLAY) update_mining(focused ? left : 0, steps);
    else mine_prog = 0;
    render_world(ww, wh);
    music_update();
    /* frame rate witness: one line per second */
    fps_frames++;
    if (now - fps_start_tick >= 100) {
        int fps = (int)((uint64_t)fps_frames * 100 / (now - fps_start_tick));
        serial_write("wincraft: fps ");
        serial_write_dec((uint64_t)fps);
        serial_write("\n");
        fps_start_tick = now;
        fps_frames = 0;
    }
    return 1;
}
