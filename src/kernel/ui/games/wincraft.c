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
extern int  wcui_container_click(int mx, int my, int button, int x, int y, int w, int h);
extern void wcui_mouse_frame(int mx, int my, int left, int right);
extern void wcui_key(int ch);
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
extern int  wcui_import_v4(const int *src, int n);
extern int  wcui_import_old(const int *src, int n);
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
/* door facing per column: direction the player looked when placing the door
 * (0 +x, 1 -x, 2 +z, 3 -z); the two halves of a door share the column */
static uint8_t door_dir[WX * WZ];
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
    /* step 4: door halves */
    T_DOOR_LOW, T_DOOR_UP,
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
    /* ACACIA_LEAVES */  { T_ACACIA_LEAVES, T_ACACIA_LEAVES, T_ACACIA_LEAVES, 1, 1 },
    /* DOOR / DOOR_UP closed: solid; DOOR_OPEN / DOOR_UP_OPEN: passable */
    /* DOOR */          { T_DOOR_LOW, T_DOOR_LOW, T_DOOR_LOW, 1, 6 },
    /* DOOR_UP */       { T_DOOR_UP, T_DOOR_UP, T_DOOR_UP, 1, 6 },
    /* DOOR_OPEN */     { T_DOOR_LOW, T_DOOR_LOW, T_DOOR_LOW, 0, 6 },
    /* DOOR_UP_OPEN */  { T_DOOR_UP, T_DOOR_UP, T_DOOR_UP, 0, 6 },
    /* wall torches: same sprite as the floor torch, no cube face */
    /* TORCH_PX */     { T_TORCH, T_TORCH, T_TORCH, 0, 1 },
    /* TORCH_NX */     { T_TORCH, T_TORCH, T_TORCH, 0, 1 },
    /* TORCH_PZ */     { T_TORCH, T_TORCH, T_TORCH, 0, 1 },
    /* TORCH_NZ */     { T_TORCH, T_TORCH, T_TORCH, 0, 1 },
    /* ceiling torch: hangs from the block above, no cube face */
    /* TORCH_CEIL */   { T_TORCH, T_TORCH, T_TORCH, 0, 1 }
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
    int h = 27 + (noise2(x, z, 64, seed) * 10) / 64
              + (noise2(x, z, 24, seed + 17) * 4) / 64
              + (noise2(x, z, 96, seed + 41) * 9) / 64;   /* wide rolling hills */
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

static void rebuild_all_faces(void);
static void rebuild_faces_around(int x, int z);
static void start_panorama(void);
#define PANO_SEED 0x51F0C0DEu

static void gen_world(uint32_t seed)
{
    memset(world, 0, sizeof world);
    memset(door_dir, 0, sizeof door_dir);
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
    rebuild_all_faces();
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
static uint32_t torch_anim[4][256];    /* torch sprite, 4 flame frames (0 = transparent) */
static uint32_t water_anim[8][256];    /* water tiles, 8 scrolling frames */
static uint32_t lava_anim[8][256];     /* lava tiles, 8 flowing frames */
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

/* Ore: the stone tile with small blobs of metal/coal. Each 3x3 cell may hold
 * one blob built like a little plus/cluster, so the specks read as Minecraft
 * ore instead of evenly spread noise. */
static void tex_ore(int t, int r, int g, int b)
{
    tcopy(t, T_STONE);
    for (int y = 1; y < 15; y++)
        for (int x = 1; x < 15; x++) {
            int cx = x / 3, cy = y / 3;
            int h = thash(cx + 1, cy + 1, 100 + t * 7);
            if (h < 86) continue;
            int lx = x % 3, ly = y % 3;
            int blob = (lx == 1 && ly == 1);
            if (lx == 1 && ly == 2 && h > 150) blob = 1;
            if (lx == 2 && ly == 1 && h > 170) blob = 1;
            if (lx == 0 && ly == 1 && h > 190) blob = 1;
            if (lx == 1 && ly == 0 && h > 120) blob = 1;
            if (!blob) continue;
            int v = (thash(x, y, t) & 31) - 16;
            tset(t, x, y, r + v, g + v, b + v);
            if (ly == 0) tlight(t, x, y, 24);
            if (ly == 2) tdark(t, x, y, 22);
        }
}

static void gen_textures(void)
{
    /* grass / dirt / stone family */
    /* --- 16x16 tiles in the classic Minecraft style (own artwork) --- */
    #define TN(x, y, s) ((thash((x), (y), (s)) - 128))
    /* grass block: green top, dirt with a ragged green fringe on the sides */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = TN(x, y, 1) / 5 + (TN(x / 2, y / 2, 2) / 6);
            int r = 122 + v, g = 184 + v + TN(x, y, 3) / 14, b = 76 + v / 2;
            tset(T_GRASS_TOP, x, y, r, g, b);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = TN(x, y, 4) / 4 + TN(x / 2, y / 3, 5) / 8;
            tset(T_DIRT, x, y, 134 + v, 97 + v * 3 / 4, 68 + v * 3 / 5);
            if (TN(x, y, 6) > 96) tset(T_DIRT, x, y, 112, 80, 56);
            else if (TN(x, y, 7) > 100) tset(T_DIRT, x, y, 150, 110, 78);
        }
    for (int x = 0; x < 16; x++) {
        int fringe = 3 + (TN(x, 0, 8) / 40);           /* ragged bottom edge of the turf */
        if (fringe < 2) fringe = 2;
        if (fringe > 5) fringe = 5;
        for (int y = 0; y < 16; y++) {
            if (y < fringe) {
                int v = TN(x, y, 9) / 5 + TN(x / 2, y / 2, 10) / 6;
                tset(T_GRASS_SIDE, x, y, 116 + v, 176 + v, 72 + v / 2);
            } else {
                uint32_t c = tex_atlas[T_DIRT][y * 16 + x];
                tset(T_GRASS_SIDE, x, y, (int)((c >> 16) & 255) - 8, (int)((c >> 8) & 255) - 8, (int)(c & 255) - 8);
            }
        }
    }
    /* stone: grey with darker cracks and lighter flecks */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = TN(x, y, 11) / 4 + TN(x / 3, y / 2, 12) / 6;
            int c = 127 + v;
            if (((x + y * 3 + TN(x / 4, y / 4, 13) / 30) & 15) == 0) c -= 22;
            tset(T_STONE, x, y, c, c, c);
        }
    /* cobblestone: rounded stones with dark mortar between them */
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
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int cy = y / 4, cx = (x + (cy & 1) * 4) / 4;
            int lx = (x + (cy & 1) * 4) & 3, ly = y & 3;
            int edge = (lx == 0 || ly == 0);
            int v = TN(x, y, 14) / 5 + (TN(cx, cy, 15) / 12);
            int c = edge ? 76 + v / 2 : 134 + v + (ly == 1 ? 14 : 0) - (lx == 3 ? 10 : 0);
            tset(T_COBBLE, x, y, c, c, c);
        }
    /* sand and sandstone */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = TN(x, y, 16) / 7 + TN(x / 2, y / 2, 17) / 10;
            tset(T_SAND, x, y, 222 + v, 210 + v, 160 + v);
            tset(T_SANDSTONE_TOP, x, y, 220 + v - 4, 206 + v - 4, 152 + v - 4);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = TN(x, y, 18) / 7;
            int band = (y == 0) ? 1 : ((y == 3 || y == 12) ? -1 : 0);
            tset(T_SANDSTONE_SIDE, x, y, 214 + v + band * 18, 198 + v + band * 20, 144 + v + band * 22);
        }
    /* gravel: mixed grey and brown pebbles */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int h = TN(x / 2, y / 2, 19);
            int v = TN(x, y, 20) / 6;
            int r = 132 + h / 5 + v, g = 126 + h / 5 + v, b = 122 + h / 5 + v;
            if (h > 70) { r += 24; g += 22; b += 20; }
            else if (h < -70) { r -= 34; g -= 34; b -= 32; }
            tset(T_GRAVEL, x, y, r, g, b);
        }
    /* oak log: rings on the ends, bark streaks on the sides */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = x * 2 - 15, dy = y * 2 - 15;
            int d = (dx * dx + dy * dy);
            int ring = ((d >> 5) & 1) ? -16 : 10;
            int v = TN(x, y, 21) / 8 + ring;
            int bark = (x == 0 || y == 0 || x == 15 || y == 15);
            if (bark) tset(T_LOG_TOP, x, y, 104 + v, 80 + v, 50 + v);
            else tset(T_LOG_TOP, x, y, 164 + v, 128 + v, 80 + v);
        }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int col = x / 3;
            int v = TN(col, y / 5, 22) / 5 + TN(x, y, 23) / 10;
            int streak = (TN(col, y / 6, 24) > 40) ? -18 : 0;
            if (x == 0 || x == 8 || x == 15) streak -= 24;
            tset(T_LOG_SIDE, x, y, 104 + v + streak, 82 + v + streak, 52 + v + streak);
        }
    /* oak leaves: dense dark green clusters with a few gaps (cut-out) */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int h = TN(x, y, 25), k = TN(x / 2, y / 2, 26);
            if (k < -30 || h > 112) { tex_atlas[T_LEAVES][y * 16 + x] = 0; continue; }
            int v = h / 5 + k / 6;
            tset(T_LEAVES, x, y, 52 + v, 112 + v, 40 + v / 2);
            if (h > 70) tlight(T_LEAVES, x, y, 22);
            else if (h < -78) tdark(T_LEAVES, x, y, 24);
        }
    /* planks: four boards, dark seams, staggered joints */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int row = y / 4, ly = y & 3;
            int joint = (x == ((row & 1) ? 3 : 11));
            int v = TN(x / 2, y, 27) / 7 + TN(x, row, 28) / 12;
            int r = 178 + v, g = 142 + v, b = 86 + v;
            if (ly == 0) { r -= 52; g -= 48; b -= 40; }
            else if (joint) { r -= 40; g -= 38; b -= 32; }
            else if (ly == 1) { r += 12; g += 12; b += 10; }
            tset(T_PLANKS, x, y, r, g, b);
        }
    /* water and lava: 8 animation frames each, coded in the texture so the
     * renderer only has to pick a frame (render_world copies it into
     * tex_atlas[T_WATER] / tex_atlas[T_LAVA]). Water: diagonal wave lines
     * sliding one full period over the 8 frames; lava: bright cells drifting
     * sideways with a slower second octave. */
    for (int f = 0; f < 8; f++) {
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                int w = qsin((x * 40 + y * 70 + f * 128) & 1023) / 65536;
                int v = w * 10 + TN(x, y, 29) / 14;
                int r = clamp255(44 + v), g = clamp255(92 + v), b = clamp255(206 + v);
                if (w > 6) { r += 12; g += 12; b += 14; }
                water_anim[f][y * 16 + x] = ((uint32_t)clamp255(r) << 16) |
                                            ((uint32_t)clamp255(g) << 8) | (uint32_t)clamp255(b);
            }
    }
    for (int f = 0; f < 8; f++) {
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                int xs = (x + f * 2) & 15, ys = (y + f / 2) & 15;
                int h = TN(xs, y, 30) / 4 + TN(x / 2, (y + f) & 15, 31) / 6;
                uint32_t c;
                if (h > 26) c = ((uint32_t)255 << 16) | ((uint32_t)clamp255(206 + TN(x, y, 32) / 9) << 8) | 64u;
                else if (h > 0) c = ((uint32_t)232 << 16) | ((uint32_t)clamp255(110 + h) << 8) | 20u;
                else if (h > -24) c = ((uint32_t)198 << 16) | ((uint32_t)70 << 8) | 14u;
                else c = ((uint32_t)126 << 16) | ((uint32_t)34 << 8) | 8u;
                lava_anim[f][y * 16 + x] = c;
                (void)ys;
            }
    }
    for (int i = 0; i < 256; i++) {
        tex_atlas[T_WATER][i] = water_anim[0][i];
        tex_atlas[T_LAVA][i] = lava_anim[0][i];
    }
    /* ores: stone with a cluster of coloured specks */
    tex_ore(T_COAL_ORE, 26, 26, 28);
    tex_ore(T_IRON_ORE, 202, 168, 132);
    tex_ore(T_GOLD_ORE, 248, 208, 62);
    tex_ore(T_DIAMOND_ORE, 74, 222, 214);
    tex_ore(T_REDSTONE_ORE, 206, 40, 36);
    tfill(T_ICE, 148, 198, 240, 14, 52);
    for (int y = 0; y < 16; y += 4)
        for (int x = 0; x < 16; x++) tlight(T_ICE, x, (y + x) & 15, 22);
    tfill(T_SNOW, 242, 246, 252, 9, 53);
    tfill(T_BEDROCK, 66, 66, 66, 70, 54);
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
    /* torch: cut-out sprite used by the camera-facing billboard in the 3D
     * view (see draw_torch): transparent around a 2 px wooden stick and a
     * flame head that flickers through the 4 baked frames. From top to
     * bottom: rows 1..5 flame, row 6 flame base, rows 7..15 stick. */
    for (int f = 0; f < 4; f++) {
        uint32_t *tt = torch_anim[f];
        for (int i = 0; i < 256; i++) tt[i] = 0;
        for (int y = 7; y < 16; y++)
            for (int x = 7; x < 9; x++) {
                int v = thash(x, y, 65) / 16 - 8;
                tt[y * 16 + x] = ((uint32_t)clamp255(142 + v) << 16) |
                                 ((uint32_t)clamp255(100 + v) << 8) | (uint32_t)clamp255(54 + v);
            }
        for (int x = 6; x < 10; x++) tt[6 * 16 + x] = (uint32_t)0x5E4A2A;
        tt[6 * 16 + 7] = (uint32_t)0x8A6A3A; tt[6 * 16 + 8] = (uint32_t)0x76582E;
        static const int fox[4] = { 0, 1, -1, 1 };
        static const int foy[4] = { 0, -1, 0, 1 };
        for (int y = 1; y < 6; y++)
            for (int x = 5; x < 11; x++) {
                int dx2 = (2 * x - 15) - fox[f] * 2;
                int dy2 = (2 * y - 7) - foy[f] * 2;
                int d2 = dx2 * dx2 * 9 + dy2 * dy2 * 4;
                if (d2 > 150) continue;
                if (d2 > 56 && ((thash(x, y, 71 + f) >> 3) & 7) == 0) continue;   /* rim holes */
                uint32_t c;
                if (d2 < 24) c = 0xFFF7C4u;
                else if (d2 < 56) c = 0xFFD23Cu;
                else if (d2 < 100) c = 0xFF9A1Eu;
                else c = 0xE85C10u;
                tt[y * 16 + x] = c;
            }
    }
    for (int i = 0; i < 256; i++) tex_atlas[T_TORCH][i] = torch_anim[0][i];
    /* door tiles (own artwork): plank boards, dark frame and divider, two
     * inset panels; the upper tile has a barred window, the lower tile a
     * handle on the right. */
    tcopy(T_DOOR_LOW, T_PLANKS);
    tcopy(T_DOOR_UP, T_PLANKS);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int frame = (x == 0 || x == 15 || y == 0 || y == 15);
            int div = (x == 7 || x == 8);
            int panel = ((x >= 2 && x <= 5) || (x >= 10 && x <= 13)) && y >= 2 && y <= 13;
            if (frame || div) { tdark(T_DOOR_LOW, x, y, 52); tdark(T_DOOR_UP, x, y, 52); }
            else if (panel) { tdark(T_DOOR_LOW, x, y, 22); tdark(T_DOOR_UP, x, y, 22); }
        }
    for (int y = 2; y <= 6; y++)
        for (int x = 2; x <= 13; x++) {
            if (x == 7 || x == 8) continue;
            tset(T_DOOR_UP, x, y, 168, 204, 214);
            if (y == 2 || y == 6 || x == 2 || x == 13) tset(T_DOOR_UP, x, y, 92, 116, 126);
        }
    tset(T_DOOR_LOW, 12, 8, 216, 198, 122); tset(T_DOOR_LOW, 12, 9, 176, 154, 84);
    tset(T_DOOR_LOW, 13, 8, 176, 154, 84);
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
    /* tall grass and flower: cut-out textures on crossed quads */
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) tex_atlas[T_TALL_GRASS][y * 16 + x] = 0;
    for (int i = 0; i < 9; i++) {
        int bx = 1 + i * 7 / 4;
        int top = 3 + (thash(i, 1, 71) & 7);
        for (int y = top; y < 16; y++) {
            int x = bx + ((y > 10) ? ((thash(i, y, 72) & 1)) : 0);
            int v = (thash(i, y, 73) & 31) - 16;
            tset(T_TALL_GRASS, x & 15, y, 78 + v, 140 + v, 54 + v / 2);
            if ((y & 3) == 1) tset(T_TALL_GRASS, (x + 1) & 15, y, 60 + v, 118 + v, 44 + v / 2);
        }
    }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) tex_atlas[T_FLOWER][y * 16 + x] = 0;
    for (int y = 7; y < 16; y++) tset(T_FLOWER, 8, y, 48, 128, 44);
    tset(T_FLOWER, 7, 11, 48, 128, 44); tset(T_FLOWER, 9, 13, 48, 128, 44);
    for (int y = 2; y < 8; y++)
        for (int x = 5; x < 12; x++) {
            int dx = x - 8, dy = y - 5;
            if (dx * dx + dy * dy < 11) tset(T_FLOWER, x, y, 226, 72 + dy * 8, 76);
        }
    tset(T_FLOWER, 8, 5, 250, 220, 60);
    tset(T_FLOWER, 7, 4, 250, 220, 60);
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

/* rendered frame (see wincraft_draw.inc) */
#define MAX_RW 1024
#define MAX_RH 768
static uint32_t view_fb[MAX_RW * MAX_RH];
static uint32_t view_zb[MAX_RW * MAX_RH];   /* 1/z in Q16 (0 = sky) */
static uint32_t view_lzb[MAX_RW * MAX_RH];  /* z of the nearest blended liquid (0 = none) */
static int view_w, view_h;
static int view_valid;
/* sun / moon frame and per-row sky helpers (computed by compute_sky) */
static fix sun_ax, sun_ay, sun_az, sun_bx, sun_by, sun_bz;
static fix sky_row_dy, sky_row_r, sky_row_g, sky_row_b;
static fix sky_row_sun0, sky_row_dsun;
static fix sky_row_cx0, sky_row_dcx, sky_row_cz0, sky_row_dcz;
static int sky_row_fade;

void wincraft_draw_title_bg(int x, int y, int w, int h)
{
    if (!view_valid) { gfx_fill(x, y, w, h, gfx_rgb(0x70, 0x92, 0xC8)); return; }
    gfx_blit_surface(view_fb, x, y, view_w, view_h, view_w);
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

/* Item icons at the inventory scale (32 px = 16 texels of 2x2 px, exact
 * integer scale) are built once into a 32x32 cache with colour 0 where the
 * texel is transparent, then blitted with gfx_blit_surface_key(). Drawing
 * them pixel by pixel with gfx_pixel cost about 1000 calls per icon and
 * dropped the frame rate to 17 fps with the HUD alone. */
static uint32_t icon32[WC_ITEM_COUNT][32 * 32];
static uint8_t icon32_ok[WC_ITEM_COUNT];

static void build_icon32(int item)
{
    uint32_t *dst = icon32[item];
    const uint32_t *tex = item < WC_BLOCK_COUNT ? tex_atlas[bdef[item].side]
                                                : item_tex[item - WC_I_STICK];
    for (int i = 0; i < 32 * 32; i++) dst[i] = 0;
    for (int ty = 0; ty < 16; ty++)
        for (int tx = 0; tx < 16; tx++) {
            uint32_t c = tex[ty * 16 + tx];
            if (c == 0) continue;
            dst[(ty * 2) * 32 + tx * 2] = c;
            dst[(ty * 2) * 32 + tx * 2 + 1] = c;
            dst[(ty * 2 + 1) * 32 + tx * 2] = c;
            dst[(ty * 2 + 1) * 32 + tx * 2 + 1] = c;
        }
    if (item < WC_BLOCK_COUNT) {
        /* thin darker left edge so a block reads as an item in a slot */
        for (int i = 0; i < 32; i++) {
            uint32_t c = tex[(i / 2) * 16];
            if (c) dst[i * 32] = c & 0xFEFEFE;
        }
    }
    icon32_ok[item] = 1;
}

void wincraft_draw_item_icon(int item, int x, int y, int sz)
{
    if (item <= 0 || item >= WC_ITEM_COUNT) return;
    if (sz == 32) {
        if (!icon32_ok[item]) build_icon32(item);
        gfx_blit_surface_key(icon32[item], x, y, 32, 32, 32);
        return;
    }
    if (item < WC_BLOCK_COUNT) {
        int t = bdef[item].side;
        draw_scaled_tex(tex_atlas[t], x, y, sz, 1);
        for (int i = 0; i < sz; i++) {
            uint32_t c = tex_atlas[t][(i * 16 / sz) * 16];
            gfx_pixel(x, y + i, c & 0xFEFEFE);
        }
    } else {
        draw_scaled_tex(item_tex[item - WC_I_STICK], x, y, sz, 1);
    }
}

/* ---- mob sprites (16x16 pixel art, original) -------------------------- */
#define MW 16
#define MH 16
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

/* every mob texture is exactly 16x16 texels, like the block and item textures */
static void gen_mob_sprites(void)
{
    for (int t = 0; t < MOB_TYPES; t++) for (int i = 0; i < MW * MH; i++) mob_tex[t][i] = 0;
    /* creeper: green with dark creeper face */
    mrect(0, 3, 1, 13, 7, 86, 168, 62);
    mrect(0, 3, 7, 13, 13, 70, 152, 52);
    mrect(0, 3, 13, 6, 16, 70, 152, 52);
    mrect(0, 10, 13, 13, 16, 70, 152, 52);
    mrect(0, 5, 3, 6, 5, 16, 22, 16); mrect(0, 10, 3, 11, 5, 16, 22, 16);
    mrect(0, 6, 5, 10, 7, 16, 22, 16);
    mrect(0, 5, 6, 6, 8, 16, 22, 16); mrect(0, 10, 6, 11, 8, 16, 22, 16);
    /* zombie: green head, teal shirt, blue trousers */
    mrect(1, 4, 0, 12, 6, 92, 150, 82);
    mrect(1, 5, 2, 7, 4, 20, 26, 20); mrect(1, 9, 2, 11, 4, 20, 26, 20);
    mrect(1, 6, 4, 10, 5, 30, 40, 30);
    mrect(1, 4, 6, 12, 12, 40, 140, 150);
    mrect(1, 1, 7, 4, 11, 92, 150, 82); mrect(1, 12, 7, 15, 11, 92, 150, 82);
    mrect(1, 4, 12, 7, 16, 52, 66, 148); mrect(1, 9, 12, 12, 16, 52, 66, 148);
    mrect(1, 4, 15, 7, 16, 60, 60, 60); mrect(1, 9, 15, 12, 16, 60, 60, 60);
    /* skeleton: white bones, thin, bow on the right */
    mrect(2, 4, 0, 12, 6, 220, 220, 214);
    mrect(2, 5, 2, 7, 4, 20, 20, 20); mrect(2, 9, 2, 11, 4, 20, 20, 20);
    mrect(2, 7, 4, 9, 5, 40, 40, 40);
    mrect(2, 6, 6, 10, 11, 210, 210, 204);
    for (int y = 7; y < 11; y++) { mpx(2, 5, y, 180, 180, 176); mpx(2, 11, y, 180, 180, 176); }
    mrect(2, 2, 7, 6, 9, 210, 210, 204); mrect(2, 10, 7, 14, 9, 210, 210, 204);
    mrect(2, 5, 11, 7, 16, 210, 210, 204); mrect(2, 9, 11, 11, 16, 210, 210, 204);
    mrect(2, 13, 7, 15, 13, 120, 84, 40);
    for (int i = 0; i < 6; i++) mpx(2, 15, 8 + i, 200, 200, 200);
    /* spider: dark body, legs both sides, red eyes */
    mrect(3, 5, 6, 11, 11, 44, 34, 28);
    mrect(3, 6, 4, 10, 7, 56, 42, 34);
    mrect(3, 7, 5, 8, 6, 230, 30, 30); mrect(3, 9, 5, 10, 6, 230, 30, 30);
    for (int s = 0; s < 3; s++) {
        mrect(3, 0, 7 + s * 2, 5, 8 + s * 2, 36, 28, 24);
        mrect(3, 11, 7 + s * 2, 16, 8 + s * 2, 36, 28, 24);
        mrect(3, 0, 8 + s * 2, 2, 10 + s * 2, 36, 28, 24);
        mrect(3, 14, 8 + s * 2, 16, 10 + s * 2, 36, 28, 24);
    }
    /* cow: brown with white patches, pink muzzle, horns */
    mrect(4, 2, 7, 14, 13, 112, 74, 44);
    mrect(4, 3, 8, 6, 10, 236, 232, 222); mrect(4, 9, 10, 13, 12, 236, 232, 222);
    mrect(4, 4, 3, 12, 8, 108, 70, 42);
    mrect(4, 6, 6, 10, 8, 214, 164, 150);
    mpx(4, 6, 4, 20, 20, 20); mpx(4, 10, 4, 20, 20, 20);
    mrect(4, 2, 3, 4, 5, 200, 196, 186); mrect(4, 12, 3, 14, 5, 200, 196, 186);
    mrect(4, 3, 13, 5, 16, 92, 60, 36); mrect(4, 11, 13, 13, 16, 92, 60, 36);
    /* pig: pink with a darker snout */
    mrect(5, 2, 7, 14, 13, 236, 158, 164);
    mrect(5, 4, 4, 12, 9, 240, 168, 172);
    mrect(5, 6, 6, 10, 8, 214, 128, 136);
    mpx(5, 7, 7, 80, 40, 44); mpx(5, 9, 7, 80, 40, 44);
    mpx(5, 6, 5, 20, 20, 20); mpx(5, 10, 5, 20, 20, 20);
    mrect(5, 3, 13, 5, 16, 224, 140, 148); mrect(5, 11, 13, 13, 16, 224, 140, 148);
    /* chicken: white with yellow beak and red wattle */
    mrect(6, 4, 6, 12, 12, 240, 240, 236);
    mrect(6, 5, 2, 11, 7, 248, 248, 244);
    mrect(6, 4, 4, 5, 5, 240, 190, 50); mrect(6, 11, 4, 12, 5, 240, 190, 50);
    mrect(6, 6, 4, 7, 5, 20, 20, 20); mrect(6, 9, 4, 10, 5, 20, 20, 20);
    mrect(6, 7, 5, 9, 7, 236, 170, 50);
    mrect(6, 7, 7, 9, 9, 210, 40, 40);
    mrect(6, 5, 12, 6, 16, 236, 180, 50); mrect(6, 10, 12, 11, 16, 236, 180, 50);
    /* sheep: white wool, dark face */
    mrect(7, 2, 6, 14, 13, 238, 236, 228);
    mrect(7, 5, 3, 11, 8, 96, 82, 70);
    mrect(7, 5, 2, 11, 4, 238, 236, 228);
    mpx(7, 6, 4, 230, 230, 230); mpx(7, 10, 4, 230, 230, 230);
    mrect(7, 7, 6, 9, 7, 60, 50, 44);
    mrect(7, 3, 13, 5, 16, 90, 76, 64); mrect(7, 11, 13, 13, 16, 90, 76, 64);
    /* villager: brown robe, big nose, green eyes */
    mrect(8, 3, 6, 13, 16, 128, 88, 54);
    mrect(8, 4, 1, 12, 7, 176, 128, 104);
    mrect(8, 7, 3, 9, 7, 150, 104, 84);
    mpx(8, 5, 3, 40, 120, 50); mpx(8, 10, 3, 40, 120, 50);
    mrect(8, 1, 7, 3, 12, 176, 128, 104); mrect(8, 13, 7, 15, 12, 176, 128, 104);
    mrect(8, 4, 14, 6, 16, 90, 70, 44); mrect(8, 10, 14, 12, 16, 90, 70, 44);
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

static void log_mob_defs(void)
{
    for (int t = 0; t < MOB_TYPES; t++) {
        serial_write("wincraft: mobdef ");
        serial_write(mobdefs[t].name);
        serial_write(" hp=");
        serial_write_dec((uint64_t)mobdefs[t].hp);
        serial_write(" hostile=");
        serial_write_dec((uint64_t)mobdefs[t].hostile);
        serial_write(" sprite=16x16\n");
    }
}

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
static int layout_logged;   /* container screen whose layout was last logged */
static fix fall_peak;
static fix step_x, step_z, step_acc;
static int step_init;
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

static fix sky_r, sky_g, sky_b, horizon_r, horizon_g, horizon_b;
static int is_night_now;
static fix sun_dx, sun_dy, sun_dz;

static int textures_ready;
static uint64_t last_frame_tick, fps_start_tick;
static int fps_frames;
static void start_solo(void);
static int atan2_1024(int s, int c);

static inline int is_door(int b)
{
    return b == WC_B_DOOR || b == WC_B_DOOR_UP || b == WC_B_DOOR_OPEN || b == WC_B_DOOR_UP_OPEN;
}

/* torches: the floor torch and the four wall torches (see draw_torch) */
static inline int is_torch(int b)
{
    return b == WC_B_TORCH || (b >= WC_B_TORCH_PX && b <= WC_B_TORCH_CEIL);
}

/* door facing (see draw_door): the door turns to face the player, so its
 * closed plane is perpendicular to the look direction */
static int door_facing(int yaw_a)
{
    int fx = qsin(yaw_a), fz = -qcos(yaw_a);
    if (fx < 0) fx = -fx;
    if (fz < 0) fz = -fz;
    if (fx >= fz) return qsin(yaw_a) >= 0 ? 0 : 1;
    return (-qcos(yaw_a)) >= 0 ? 2 : 3;
}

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
                if (!(skip_fluids && !bdef[b].solid) || is_door(b)) {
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
    {
        /* sun direction: rises in -X, noon straight up, sets in +X */
        fix ce = qcos(phase), se = elev;
        fix sxv = -fmul(ce, 64000), syv = se, szv = 15000;
        fix len = (fix)isqrt64((uint64_t)((int64_t)sxv * sxv + (int64_t)syv * syv + (int64_t)szv * szv));
        if (len > 0) {
            sun_dx = (fix)(((int64_t)sxv << 16) / len);
            sun_dy = (fix)(((int64_t)syv << 16) / len);
            sun_dz = (fix)(((int64_t)szv << 16) / len);
        }
        fix hl = (fix)isqrt64((uint64_t)((int64_t)sun_dx * sun_dx + (int64_t)sun_dz * sun_dz));
        if (hl > 0) {
            sun_ax = (fix)(((int64_t)sun_dz << 16) / hl);
            sun_ay = 0;
            sun_az = (fix)(-((int64_t)sun_dx << 16) / hl);
        } else { sun_ax = FQ; sun_ay = 0; sun_az = 0; }
        sun_bx = fmul(sun_dy, sun_az);
        sun_by = fmul(sun_dz, sun_ax) - fmul(sun_dx, sun_az);
        sun_bz = -fmul(sun_dy, sun_ax);
    }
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
    {
        uint8_t tb = world[widx(x, t, z)];
        if (tb == WC_B_SNOW || tb == WC_B_ICE) return 0;   /* no spawn on the ice cap */
    }
    /* a flat 3x3 dry patch: no shoreline, no cliff right beside the spawn */
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            int nt;
            if (!dry_ground(x + dx, z + dz, &nt)) return 0;
            if (nt < t - 1 || nt > t + 1) return 0;
        }
    return 1;
}

/* How much land lies ahead in the view cone: 0 = all water, 1 = all land. */
static int spawn_forward_land(int x, int z, int yaw_a)
{
    int sy = qsin(yaw_a), cy = qcos(yaw_a);
    int land = 0, total = 0;
    for (int d = 3; d <= 22; d += 2) {
        for (int o = -7; o <= 7; o += 3) {
            int fx = x + (int)(((int64_t)sy * d + (int64_t)cy * o) >> 16);
            int fz = z + (int)((-(int64_t)cy * d + (int64_t)sy * o) >> 16);
            if (fx < 0 || fx >= WX || fz < 0 || fz >= WZ) continue;
            total++;
            int t = top_solid(fx, fz);
            uint8_t tb = world[widx(fx, t, fz)];
            if (tb == WC_B_WATER || t < SEA_LEVEL + 3) continue;
            if (tb == WC_B_SAND || tb == WC_B_GRAVEL || tb == WC_B_SANDSTONE) continue;   /* beaches and shallows */
            if (t > 42) continue;                   /* no bare rock wall */
            land++;
        }
    }
    return total ? (land * 100) / total : 0;
}

static void respawn_player(void)
{
    int cx = WX / 2, cz = WZ / 2, x = cx, z = cz, found = 0;
    /* first choice: a flat spot 10..30 blocks from the middle, a few blocks
     * above the sea, whose view toward the middle shows mostly land (hill,
     * trees, a bit of shore) rather than open water */
    int best = -1, bx = cx, bz = cz;
    for (int r = 10; r <= 30; r++) {
        for (int dx = -r; dx <= r; dx++) {
            for (int dz = -r; dz <= r; dz++) {
                if (dx != -r && dx != r && dz != -r && dz != r) continue;
                if (!good_spawn_column(cx + dx, cz + dz)) continue;
                int t = top_solid(cx + dx, cz + dz);
                if (t < SEA_LEVEL + 2 || t > SEA_LEVEL + 12) continue;
                int a = atan2_1024(-dx, dz);          /* look toward the middle */
                int sc = spawn_forward_land(cx + dx, cz + dz, a);
                if (sc > best) { best = sc; bx = cx + dx; bz = cz + dz; }
            }
        }
        if (best >= 80) break;
    }
    if (best >= 0) { x = bx; z = bz; found = 1; }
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
    pvx = pvy = pvz = 0;
    yaw = atan2_1024(cx - x, -(cz - z));    /* face the middle of the map */
    pitch = -78;                            /* about 14 degrees down: ground and horizon */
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
    save_words[k++] = 0x32574357;         /* "WCW2"; version 6 = ceiling torch, door_dir, inventory blob v5 */
    save_words[k++] = 6;
    save_words[k++] = (int32_t)world_seed;
    save_words[k++] = day_time;
    save_words[k++] = px; save_words[k++] = py; save_words[k++] = pz;
    save_words[k++] = yaw; save_words[k++] = pitch;
    save_words[k++] = health; save_words[k++] = hunger;
    save_words[k++] = edit_count;
    for (int i = 0; i < edit_count; i++) {
        int packed = (edits[i].x & 127) | ((edits[i].z & 127) << 7) |
                     ((edits[i].y & 63) << 14) | ((int)edits[i].b << 20);
        if (is_door(edits[i].b))
            packed |= (int)(door_dir[edits[i].x + edits[i].z * WX] & 3) << 28;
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
        if (is_door(b)) door_dir[x + z * WX] = (uint8_t)((p >> 28) & 3);
        set_block_raw(x, y, z, (uint8_t)b);
    }
    rebuild_all_faces();
    if (k < words) {
        int blob = save_words[k++];
        if (blob > 0 && k + blob <= words) {
            /* older saves hold item ids before the wall torches (v3) or the
             * ceiling torch (v4/v5) were added; the importers convert them */
            if (sver >= 6) wcui_import(save_words + k, blob);
            else if (sver >= 4) wcui_import_v4(save_words + k, blob);
            else wcui_import_old(save_words + k, blob);
        }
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

/* Sound effects: short 8-bit PCM waves synthesized here (own creation, no
 * sample files). wave: 0 square tone, 1 filtered noise burst, 2 falling
 * groan (hurt), 3 rumble (explosion), 4 creak (door / chest opening),
 * 5 thump (door / chest closing, wood block). hz = pitch or noise
 * brightness, ms = length. */
enum {
    SFX_BREAK, SFX_PLACE, SFX_HURT, SFX_EXPLODE, SFX_CRAFT, SFX_CLICK, SFX_MOB, SFX_EAT, SFX_ARROW,
    SFX_DOOR_OPEN, SFX_DOOR_CLOSE, SFX_CHEST_OPEN, SFX_CHEST_CLOSE,
    SFX_STEP_GRASS, SFX_STEP_STONE, SFX_STEP_SAND, SFX_STEP_GRAVEL, SFX_STEP_WOOD,
    SFX_STEP_SNOW, SFX_STEP_WOOL,
    SFX_STEP_PLANKS, SFX_STEP_BRICK, SFX_STEP_GLASS, SFX_STEP_DIRT,
    SFX_KIND_COUNT
};
struct sfxdef { const char *name; uint16_t hz; uint16_t ms; uint8_t wave; };
static const struct sfxdef sfx_defs[SFX_KIND_COUNT] = {
    { "break", 420, 70, 1 },
    { "place", 520, 55, 1 },
    { "hurt", 190, 140, 2 },
    { "explode", 70, 240, 3 },
    { "craft", 660, 70, 0 },
    { "click", 440, 30, 0 },
    { "mob", 210, 90, 0 },
    { "eat", 340, 80, 1 },
    { "arrow", 540, 35, 0 },
    { "door_open", 230, 260, 4 },
    { "door_close", 95, 160, 5 },
    { "chest_open", 180, 220, 4 },
    { "chest_close", 80, 150, 5 },
    { "step_grass", 420, 110, 1 },
    { "step_stone", 900, 60, 1 },
    { "step_sand", 320, 120, 1 },
    { "step_gravel", 560, 90, 1 },
    { "step_wood", 260, 80, 5 },
    { "step_snow", 380, 110, 1 },
    { "step_wool", 200, 100, 1 },
    { "step_planks", 330, 70, 5 },    /* hollow wooden knock, higher than logs */
    { "step_brick", 1350, 45, 1 },   /* short dry clack on stone bricks */
    { "step_glass", 1750, 28, 0 },   /* bright short clink */
    { "step_dirt", 170, 100, 1 }     /* soft dull thud */
};
static uint8_t sfx_buf[2048];
static uint16_t sfx_buf_len;

static void sfx_synth(int kind, int wave, int hz, int ms)
{
    const int rate = 8000;
    int n = rate * ms / 1000;
    if (n > (int)sizeof(sfx_buf)) n = (int)sizeof(sfx_buf);
    uint32_t rnd = 0x9E3779B9u ^ ((uint32_t)kind * 2654435761u);
    int lp = 0, ph = 0;
    int shift = 1 + hz / 180;
    if (shift > 6) shift = 6;
    for (int i = 0; i < n; i++) {
        int t = i * 1000 / rate;
        int left = ms - t;
        if (left < 0) left = 0;
        rnd = rnd * 1664525u + 1013904223u;
        int nz = (int)((rnd >> 16) & 255) - 128;
        lp += (nz - lp) / (1 << shift);
        int v = 0;
        if (wave == 0) {                          /* square tone */
            ph += hz * 64; if (ph >= rate * 64) ph -= rate * 64;
            v = (ph < rate * 32 ? 1 : -1) * (left * 46 / ms);
        } else if (wave == 1) {                   /* noise burst, decaying */
            v = lp * 2 * left / ms;
        } else if (wave == 2) {                   /* falling groan */
            int f = hz - (hz / 2) * t / ms;
            ph += f * 64; if (ph >= rate * 64) ph -= rate * 64;
            int sq = ph < rate * 32 ? 1 : -1;
            v = sq * (left * 40 / ms) + lp / 3;
        } else if (wave == 3) {                   /* low rumble */
            ph += 50 * 64; if (ph >= rate * 64) ph -= rate * 64;
            v = lp * 2 * left / ms + (ph < rate * 32 ? 30 : -30) * left / ms;
        } else if (wave == 4) {                   /* creak: wobbling tone + noise */
            int wob = ((i / 240) & 1) ? 1 : 2;
            int f = hz + (hz / 2) * wob;
            ph += f * 64; if (ph >= rate * 64) ph -= rate * 64;
            int env = t < ms / 4 ? t * 100 / (ms / 4 + 1) : left * 100 / (ms * 3 / 4 + 1);
            int sq = ph < rate * 32 ? 1 : -1;
            v = (sq * 26 + lp / 3) * env / 100;
        } else {                                  /* thump: low square, quick click */
            ph += hz * 64; if (ph >= rate * 64) ph -= rate * 64;
            int sq = ph < rate * 32 ? 1 : -1;
            v = sq * (left * left * 100 / (ms * ms + 1)) / 2 + (t < 12 ? lp : 0);
        }
        v += 128;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        sfx_buf[i] = (uint8_t)v;
    }
    sfx_buf_len = (uint16_t)n;
}

static void sfx(int kind)
{
    if (kind < 0 || kind >= SFX_KIND_COUNT) return;
    if (!active || !wcui_opt_sound()) return;
    if (wcui_screen() == WC_SC_TITLE) return;
    serial_write("wincraft: sfx ");
    serial_write(sfx_defs[kind].name);
    serial_write("\n");
    int hz = sfx_defs[kind].hz, ms = sfx_defs[kind].ms;
    if (kind >= SFX_STEP_GRASS) {
        /* footsteps never stop the music: the short step just takes over the
         * single audio voice, the music restarts on the next frame */
        if (audio_present()) {
            sfx_synth(kind, sfx_defs[kind].wave, hz, ms);
            if (audio_queue_pcm(sfx_buf, sfx_buf_len, 8000) != 0) audio_queue_beep(hz, ms);
        }
        return;
    }
    music_playing = 0;
    music_resume_tick = (int)timer_ticks() + (ms / 10) + 8;
    if (audio_present()) {
        sfx_synth(kind, sfx_defs[kind].wave, hz, ms);
        if (audio_queue_pcm(sfx_buf, sfx_buf_len, 8000) != 0) audio_queue_beep(hz, ms);
    }
}

/* Material of the block under the feet -> footstep sound. */
static int step_sound(uint8_t b)
{
    switch (b) {
    case WC_B_GRASS: case WC_B_TALL_GRASS: case WC_B_FLOWER:
    case WC_B_OAK_LEAVES: case WC_B_BIRCH_LEAVES: case WC_B_SPRUCE_LEAVES: case WC_B_ACACIA_LEAVES:
        return SFX_STEP_GRASS;
    case WC_B_STONE: case WC_B_COBBLESTONE: case WC_B_BEDROCK: case WC_B_COAL_ORE:
    case WC_B_IRON_ORE: case WC_B_GOLD_ORE: case WC_B_DIAMOND_ORE: case WC_B_REDSTONE_ORE:
    case WC_B_MOSSY_COBBLE: case WC_B_FURNACE:
        return SFX_STEP_STONE;
    case WC_B_BRICK: case WC_B_SANDSTONE: return SFX_STEP_BRICK;
    case WC_B_GLASS: case WC_B_ICE: return SFX_STEP_GLASS;
    case WC_B_SAND: return SFX_STEP_SAND;
    case WC_B_DIRT: return SFX_STEP_DIRT;
    case WC_B_GRAVEL: return SFX_STEP_GRAVEL;
    case WC_B_SNOW: return SFX_STEP_SNOW;
    case WC_B_WHITE_WOOL: case WC_B_CACTUS: return SFX_STEP_WOOL;
    case WC_B_PLANKS: return SFX_STEP_PLANKS;
    case WC_B_OAK_LOG: case WC_B_CRAFTING_TABLE: case WC_B_CHEST:
    case WC_B_BOOKSHELF: case WC_B_TNT: case WC_B_PUMPKIN:
    case WC_B_BIRCH_LOG: case WC_B_SPRUCE_LOG: case WC_B_ACACIA_LOG:
    case WC_B_DOOR: case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN:
        return SFX_STEP_WOOD;
    default: return SFX_STEP_GRASS;
    }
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

/* ---- world drawing: voxel rasterizer (see wincraft_draw.inc) -------- */
#include "wincraft_draw.inc"

/* Angle in the 1024-unit circle whose (sin, cos) points along (s, c). */
static int atan2_1024(int s, int c)
{
    fix len = (fix)isqrt64((uint64_t)((int64_t)s * s + (int64_t)c * c));
    if (len <= 0) return 0;
    fix ns = (fix)(((int64_t)s << 16) / len), nc = (fix)(((int64_t)c << 16) / len);
    int best = 0; fix bd = -0x7fffffff;
    for (int a = 0; a < 1024; a += 32) {
        fix d = fmul(qsin(a), ns) + fmul(qcos(a), nc);
        if (d > bd) { bd = d; best = a; }
    }
    for (int step = 16; step >= 1; step >>= 1) {
        for (int dir = -1; dir <= 1; dir += 2) {
            int a = (best + dir * step) & 1023;
            fix d = fmul(qsin(a), ns) + fmul(qcos(a), nc);
            if (d > bd) { bd = d; best = a; }
        }
    }
    return best;
}

/* Title-screen panorama: a fixed world seen from a hill near its middle, the
 * camera turning slowly (the sky, sun and clouds move with it). */
static void start_panorama(void)
{
    world_seed = PANO_SEED;
    edit_count = 0;
    day_time = 4200;
    gen_world(PANO_SEED);
    /* highest grassy hill whose surroundings are green (trees, meadow, a
     * little shore) and not the snow or desert biome */
    int bx = 64, bz = 64, bt = SEA_LEVEL, best = -0x7fffffff;
    for (int z = 16; z < WZ - 16; z += 4)
        for (int x = 16; x < WX - 16; x += 4) {
            int t = top_solid(x, z);
            uint8_t tb = world[widx(x, t, z)];
            if (tb == WC_B_WATER || tb == WC_B_LAVA || tb == WC_B_SNOW || tb == WC_B_ICE) continue;
            if (t < SEA_LEVEL + 2) continue;
            if (t + 1 < WY && world[widx(x, t + 1, z)] == WC_B_WATER) continue;   /* sea bed */
            int sc = t * 2 - (tb == WC_B_SAND ? 60 : 0);
            for (int dz = -24; dz <= 24; dz += 6)
                for (int dx = -24; dx <= 24; dx += 6) {
                    int sx = x + dx, sz = z + dz;
                    if (sx < 0 || sx >= WX || sz < 0 || sz >= WZ) continue;
                    int st = top_solid(sx, sz);
                    uint8_t sb = world[widx(sx, st, sz)];
                    if (st + 1 < WY && world[widx(sx, st + 1, sz)] == WC_B_WATER) sb = WC_B_WATER;
                    if (sb == WC_B_GRASS || sb == WC_B_OAK_LEAVES || sb == WC_B_BIRCH_LEAVES ||
                        sb == WC_B_SPRUCE_LEAVES || sb == WC_B_ACACIA_LEAVES) sc += 8;
                    else if (sb == WC_B_WATER) sc -= 12;
                    else if (sb == WC_B_SNOW || sb == WC_B_ICE) sc -= 80;
                    else if (sb == WC_B_SAND) sc -= 4;
                }
            if (sc > best) { best = sc; bx = x; bz = z; bt = t; }
        }
    /* light the panorama world: faces take their brightness from sky and torch light */
    light_rebuild_all();
    pano_x = (fix)((bx << 16) + 32768);
    pano_z = (fix)((bz << 16) + 32768);
    pano_y = (fix)((bt + 9) << 16);
    pano_yaw = atan2_1024(64 - bx, -(64 - bz));     /* look at the middle of the map */
    pano_pitch = -150;
    pano_mode = 1;
    view_valid = 0;
    compute_sky();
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
    case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN: return WC_B_DOOR;
    case WC_B_TORCH_PX: case WC_B_TORCH_NX: case WC_B_TORCH_PZ: case WC_B_TORCH_NZ:
    case WC_B_TORCH_CEIL:
        return WC_B_TORCH;
    default: return b;
    }
}

static void break_target(int bx, int by, int bz)
{
    uint8_t b = get_block(bx, by, bz);
    if (b == WC_B_AIR || bdef[b].hard < 0) return;
    if (is_door(b)) {
        /* breaking either half removes the whole door, one door item drops */
        int lower_y = (b == WC_B_DOOR || b == WC_B_DOOR_OPEN) ? by : by - 1;
        uint8_t lo = lower_y >= 0 ? get_block(bx, lower_y, bz) : WC_B_AIR;
        uint8_t up = lower_y + 1 < WY ? get_block(bx, lower_y + 1, bz) : WC_B_AIR;
        if (is_door(lo)) { set_block_raw(bx, lower_y, bz, WC_B_AIR); record_edit(bx, lower_y, bz, WC_B_AIR); }
        if (is_door(up)) { set_block_raw(bx, lower_y + 1, bz, WC_B_AIR); record_edit(bx, lower_y + 1, bz, WC_B_AIR); }
        b = WC_B_DOOR;
    } else {
        set_block_raw(bx, by, bz, WC_B_AIR);
        record_edit(bx, by, bz, WC_B_AIR);
    }
    rebuild_faces_around(bx, bz);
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

/* does the unit cell (cx, cy, cz) overlap the player's box?  Real box
 * overlap, not the range of touched cells: a cell that only meets the
 * corner of the 0.6 wide player box is free to build in. */
static int cell_hits_player(int cx, int cy, int cz)
{
    fix x0 = (fix)(cx << 16), y0 = (fix)(cy << 16), z0 = (fix)(cz << 16);
    return x0 < px + PLAYER_HW && x0 + FQ > px - PLAYER_HW &&
           y0 < py + PLAYER_H && y0 + FQ > py &&
           z0 < pz + PLAYER_HW && z0 + FQ > pz - PLAYER_HW;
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
        if (is_door(tb)) {
            /* right click on a door: opens or closes both halves */
            int lower_y = (tb == WC_B_DOOR || tb == WC_B_DOOR_OPEN) ? ty_b : ty_b - 1;
            if (lower_y < 0 || lower_y + 1 >= WY) return;
            uint8_t lo = get_block(tx_b, lower_y, tz_b), up = get_block(tx_b, lower_y + 1, tz_b);
            if (!is_door(lo) || !is_door(up)) return;
            int open = (tb == WC_B_DOOR || tb == WC_B_DOOR_UP);
            if (!open) {
                /* never close a door on the player */
                if (cell_hits_player(tx_b, lower_y, tz_b) || cell_hits_player(tx_b, lower_y + 1, tz_b)) return;
            }
            uint8_t nlo = open ? WC_B_DOOR_OPEN : WC_B_DOOR;
            uint8_t nup = open ? WC_B_DOOR_UP_OPEN : WC_B_DOOR_UP;
            set_block_raw(tx_b, lower_y, tz_b, nlo);
            record_edit(tx_b, lower_y, tz_b, nlo);
            set_block_raw(tx_b, lower_y + 1, tz_b, nup);
            record_edit(tx_b, lower_y + 1, tz_b, nup);
            rebuild_faces_around(tx_b, tz_b);
            serial_write(open ? "wincraft: door opened\n" : "wincraft: door closed\n");
            sfx(open ? SFX_DOOR_OPEN : SFX_DOOR_CLOSE);
            light_update_at(tx_b, tz_b);
            view_valid = 0;
            compute_target();
            return;
        }
        if (tb == WC_B_CRAFTING_TABLE) {
            g_state = WC_SC_CRAFT; wcui_set_screen(WC_SC_CRAFT);
            wincraft_log("crafting table opened");
            sfx(SFX_CLICK);
            return;
        }
        if (tb == WC_B_CHEST) {
            g_state = WC_SC_CHEST; wcui_set_screen(WC_SC_CHEST);
            wincraft_log("chest opened");
            sfx(SFX_CHEST_OPEN);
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
    if (cur != WC_B_AIR && cur != WC_B_WATER && cur != WC_B_LAVA &&
        cur != WC_B_TALL_GRASS && cur != WC_B_FLOWER) return;   /* plants are replaced */
    /* do not place a solid block inside the player */
    if (bdef[sel].solid && cell_hits_player(nx, ny, nz)) return;
    if (sel == WC_B_DOOR) {
        /* a door takes two cells: the lower half here, the upper half above */
        if (ny + 1 >= WY) return;
        uint8_t above = get_block(nx, ny + 1, nz);
        if (above != WC_B_AIR && above != WC_B_TALL_GRASS && above != WC_B_FLOWER) return;
        if (cell_hits_player(nx, ny, nz) || cell_hits_player(nx, ny + 1, nz)) return;
        int df = door_facing(yaw);
        door_dir[nx + nz * WX] = (uint8_t)df;
        serial_write("wincraft: door facing ");
        serial_write_dec((uint64_t)df);
        serial_write("\n");
        set_block_raw(nx, ny, nz, WC_B_DOOR);
        record_edit(nx, ny, nz, WC_B_DOOR);
        set_block_raw(nx, ny + 1, nz, WC_B_DOOR_UP);
        record_edit(nx, ny + 1, nz, WC_B_DOOR_UP);
        rebuild_faces_around(nx, nz);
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
        view_valid = 0;
        compute_target();
        return;
    }
    /* a torch clicked on a side face leans on that wall: the placed block
     * records which neighbour holds it. The face normal points from the wall
     * toward the new cell, so the wall is in the -normal direction. Clicked
     * on the floor it stands upright; clicked on a ceiling (normal down) it
     * hangs head down. */
    uint8_t place = (uint8_t)sel;
    if (sel == WC_B_TORCH && tny == 0) {
        if (tnx == -1) place = WC_B_TORCH_PX;
        else if (tnx == 1) place = WC_B_TORCH_NX;
        else if (tnz == -1) place = WC_B_TORCH_PZ;
        else if (tnz == 1) place = WC_B_TORCH_NZ;
    } else if (sel == WC_B_TORCH && tny == -1) {
        place = WC_B_TORCH_CEIL;
    }
    set_block_raw(nx, ny, nz, place);
    record_edit(nx, ny, nz, place);
    rebuild_faces_around(nx, nz);
    wcui_inv_take(sel, 1);
    serial_write("wincraft: block placed ");
    serial_write_dec((uint64_t)place);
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
    /* footsteps: one per 1.75 blocks walked on the ground, sound chosen from
     * the block under the feet (step_sound) */
    if (on_ground) {
        if (!step_init) { step_x = px; step_z = pz; step_init = 1; }
        fix sdx = px - step_x, sdz = pz - step_z;
        if (sdx < 0) sdx = -sdx;
        if (sdz < 0) sdz = -sdz;
        step_acc += sdx + sdz;
        step_x = px; step_z = pz;
        if (step_acc > (fix)(FQ * 7 / 4)) {
            step_acc = 0;
            sfx(step_sound(get_block(px >> 16, (py >> 16) - 1, pz >> 16)));
        }
    } else {
        step_x = px; step_z = pz; step_init = 1;
    }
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
    pano_mode = 0;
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
        log_mob_defs();
        gen_music();
        textures_ready = 1;
    }
    load_options();
    active = 1;
    g_quit = 0;
    g_focused = 0;
    g_state = WC_SC_TITLE;
    wcui_set_screen(WC_SC_TITLE);
    start_panorama();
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

/* ---- first-person hand and held item (drawn over the 3D view) ---------- */
static const char *logo_glyphs[8][7] = {
    { "10001", "10001", "10001", "10101", "10101", "10101", "01010" },   /* W */
    { "11111", "00100", "00100", "00100", "00100", "00100", "11111" },   /* I */
    { "10001", "11001", "11001", "10101", "10011", "10011", "10001" },   /* N */
    { "01110", "10001", "10000", "10000", "10000", "10001", "01110" },   /* C */
    { "11110", "10001", "10001", "11110", "10100", "10010", "10001" },   /* R */
    { "01110", "10001", "10001", "11111", "10001", "10001", "10001" },   /* A */
    { "11111", "10000", "10000", "11110", "10000", "10000", "10000" },   /* F */
    { "11111", "00100", "00100", "00100", "00100", "00100", "00100" },   /* T */
};

/* Stone-textured "WINCRAFT" logo: black outline, dark extrusion, stone face. */
void wincraft_draw_logo(int cx, int top, int sc)
{
    int cols = 8 * 6 - 1;                    /* 47 columns of 5x7 glyphs */
    int lw = cols * sc;
    int ox = cx - lw / 2, oy = top;
    int ext = sc / 2 + 1;
    for (int pass = 0; pass < 3; pass++) {
        for (int g = 0; g < 8; g++) {
            for (int r = 0; r < 7; r++) {
                for (int c = 0; c < 5; c++) {
                    if (logo_glyphs[g][r][c] != '1') continue;
                    int gx = ox + (g * 6 + c) * sc, gy = oy + r * sc;
                    if (pass == 0) {
                        /* extrusion: stacked copies down-right, darker with depth */
                        for (int k = ext; k >= 1; k--) {
                            int v2 = 0x30 + (ext - k) * 5;
                            gfx_fill(gx + k, gy + k, sc, sc, gfx_rgb((uint8_t)v2, (uint8_t)v2, (uint8_t)v2));
                        }
                    } else if (pass == 1) {
                        int o = sc / 8 + 2;
                        gfx_fill(gx - o, gy - o, sc + 2 * o, sc + 2 * o, gfx_rgb(0x0C, 0x0C, 0x0C));
                    } else {
                        /* stone face sampled from the stone tile (2x zoom) */
                        for (int py = 0; py < sc; py++)
                            for (int px = 0; px < sc; px++) {
                                int tx = ((gx + px) >> 1) & 15, ty = ((gy + py) >> 1) & 15;
                                uint32_t t = tex_atlas[T_STONE][ty * 16 + tx];
                                int rr = (int)((t >> 16) & 255), gg = (int)((t >> 8) & 255), bb = (int)(t & 255);
                                rr = rr * 268 >> 8; gg = gg * 268 >> 8; bb = bb * 268 >> 8;
                                if (py == 0) { rr += 30; gg += 30; bb += 30; }
                                if (py == sc - 1) { rr -= 26; gg -= 26; bb -= 26; }
                                if (rr > 255) rr = 255;
                                if (gg > 255) gg = 255;
                                if (bb > 255) bb = 255;
                                gfx_fill(gx + px, gy + py, 1, 1, gfx_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb));
                            }
                    }
                }
            }
        }
    }
}

/* Textured isometric cube for the block held in the hand. cx is the horizontal
 * centre, cy the top vertex; s the half width (the cube is 2s wide, 3s tall).
 * Drawn face by face in horizontal runs; u and v are texel coordinates in
 * 1/256 texel units, one run is one gfx_fill call. */
static void cube_face_runs(int cx, const uint32_t *tex, int y, int xa, int xb,
                           int u, int v, int du, int dv, int shade)
{
    int runx = 0, runw = 0; uint32_t runc = 0;
    for (int X = xa; X <= xb; X++, u += du, v += dv) {
        int tu = u >> 16, tv = v >> 16;      /* u,v are Q8 of 1/256 texel */
        if (tu < 0) tu = 0;
        if (tu > 15) tu = 15;
        if (tv < 0) tv = 0;
        if (tv > 15) tv = 15;
        uint32_t t = tex[tv * 16 + tu];
        int r = (int)(((t >> 16) & 255) * shade) >> 8;
        int g = (int)(((t >> 8) & 255) * shade) >> 8;
        int b = (int)((t & 255) * shade) >> 8;
        uint32_t c = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        if (runw && c == runc) { runw++; continue; }
        if (runw) gfx_fill(cx + runx, y, runw, 1, gfx_rgb((uint8_t)(runc >> 16), (uint8_t)((runc >> 8) & 255), (uint8_t)(runc & 255)));
        runx = X; runw = 1; runc = c;
    }
    if (runw) gfx_fill(cx + runx, y, runw, 1, gfx_rgb((uint8_t)(runc >> 16), (uint8_t)((runc >> 8) & 255), (uint8_t)(runc & 255)));
}

static void draw_held_cube(int cx, int cy, int s, int tile_top, int tile_side)
{
    const uint32_t *tt = tex_atlas[tile_top];
    const uint32_t *ts = tex_atlas[tile_side];
    /* 16 texels across s pixels = 4096/s per pixel; Q8 keeps the steps exact */
    int q = (4096 << 8) / s;
    int half = q / 2;
    /* top face: a = (2Y+X)/(2s), b = (2Y-X)/(2s) */
    for (int Y = 0; Y <= s; Y++) {
        int xa = -2 * Y, xb = 2 * (s - Y);
        if (xa < -2 * (s - Y)) xa = -2 * (s - Y);
        if (xb > 2 * Y) xb = 2 * Y;
        if (xa > xb) continue;
        int u = (2 * Y + xa) * half, v = (2 * Y - xa) * half;
        cube_face_runs(cx, tt, cy + Y, xa, xb, u, v, half, -half, 256);
    }
    /* left face: X in [-s, 0], a = (X+s)/s, d = (Y - s - X/2)/s */
    for (int Y = 0; Y <= 2 * s; Y++) {
        int xa = -s, xb = 0;
        int t1 = 2 * (Y - 2 * s), t2 = 2 * (Y - s);
        if (t1 > xa) xa = t1;
        if (t2 < xb) xb = t2;
        if (xa > xb) continue;
        int u = (xa + s) * q, v = (Y - s) * q + (-xa / 2) * half;
        cube_face_runs(cx, ts, cy + Y, xa, xb, u, v, q, -half, 196);
    }
    /* right face: X in [0, s], b = (s-X)/s, d = (Y - s + X/2)/s */
    for (int Y = 0; Y <= 2 * s; Y++) {
        int xa = 0, xb = s;
        int t1 = 2 * (Y - s), t2 = 2 * Y;
        if (t1 > xa) xa = t1;
        if (t2 < xb) xb = t2;
        if (xa > xb) continue;
        int u = (s - xa) * q, v = (Y - s) * q + (xa / 2) * half;
        cube_face_runs(cx, ts, cy + Y, xa, xb, u, v, -q, half, 150);
    }
}

/* Blocky arm coming in from the bottom-right corner, plus the held item. */
void wincraft_draw_hand(int x, int y, int w, int h, int item)
{
    int len = 150, thick = 118, sleeve = 58;
    int right = x + w - 1, bot = y + h - 1;
    for (int dx = 0; dx < len; dx++) {
        int top = bot - 16 - (dx * 170) / len;
        int px = right - dx;
        int r = 198, g = 152, b = 116;
        if (dx > len - thick) {                 /* left, shaded side of the arm */
            int k = len - dx;
            r -= k / 2; g -= k / 2; b -= k / 2;
        }
        if (dx <= 3) { r -= 60; g -= 48; b -= 38; }
        if (dx == len - 1) { r = 96; g = 70; b = 52; }
        gfx_fill(px, top, 1, bot - top + 1, gfx_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
        /* shirt sleeve over the lower part of the arm, near the body */
        if (dx < thick) {
            int yy = bot - sleeve;
            int sr = 58, sg = 116, sb = 160;
            if (dx > thick - 10) { sr -= 20; sg -= 24; sb -= 24; }
            if (dx <= 3) { sr -= 26; sg -= 22; sb -= 20; }
            gfx_fill(px, yy, 1, bot - yy + 1, gfx_rgb((uint8_t)sr, (uint8_t)sg, (uint8_t)sb));
        }
    }
    if (item <= 0) return;
    if (item < WC_BLOCK_COUNT && bdef[item].solid && item != WC_B_TALL_GRASS &&
        item != WC_B_FLOWER && item != WC_B_TORCH && item != WC_B_WATER &&
        item != WC_B_LAVA) {
        draw_held_cube(right - 150, bot - 172, 42, bdef[item].top, bdef[item].side);
    } else {
        wincraft_draw_item_icon(item, right - 190, bot - 190, 92);
    }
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
        gfx_blit_surface(view_fb, x, y, view_w, view_h, view_w);
    int show_cross = (g_state == WC_SC_PLAY);
    if (g_state == WC_SC_PLAY || g_state == WC_SC_PAUSE || g_state == WC_SC_DEAD)
        wincraft_draw_hand(x, y, w, h, wcui_selected_item());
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
            if (g_state == WC_SC_CHEST) sfx(SFX_CHEST_CLOSE);
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
            wincraft_log("inventory closed");
        } else {
            wcui_key(ch);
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
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST ||
        g_state == WC_SC_FURNACE) {
        int act = wcui_container_click(mx - wx, my - wy, button, 0, 0, ww, wh);
        if (act == WC_ACT_CRAFT_RECIPE) { sfx(SFX_CRAFT); view_valid = view_valid; }
        return;
    }
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_PAUSE ||
        g_state == WC_SC_DEAD) {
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
            start_panorama();
            wincraft_log("title");
            break;
        case WC_ACT_DEAD_RESPAWN:
            respawn_player();
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
            wincraft_log("respawn");
            break;
        case WC_ACT_DEAD_TITLE:
            save_world();
            g_state = WC_SC_TITLE; wcui_set_screen(WC_SC_TITLE);
            start_panorama();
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
        /* the real world turning behind the menu */
        pano_yaw = (int)((timer_ticks() / 6) & 1023);
        render_world(ww, wh);
        return 1;
    }
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST || g_state == WC_SC_FURNACE) {
        if (layout_logged != g_state) {
            layout_logged = g_state;
            serial_write("wincraft: layout ");
            serial_write_dec((uint64_t)g_state);
            serial_write(" x=");
            serial_write_dec((uint64_t)wx);
            serial_write(" y=");
            serial_write_dec((uint64_t)wy);
            serial_write(" w=");
            serial_write_dec((uint64_t)ww);
            serial_write(" h=");
            serial_write_dec((uint64_t)wh);
            serial_write("\n");
        }
        wcui_mouse_frame(mx - wx, my - wy, left, right);
        return 0;
    }
    layout_logged = 0;                  /* log the layout again on the next open */
    if (g_state != WC_SC_PLAY) {
        return 0;
    }
    uint64_t now = timer_ticks();
    if (now == last_frame_tick) return 0;
    int steps = (int)(now - last_frame_tick);
    last_frame_tick = now;
    if (steps > 10) steps = 10;     /* keep real time down to 10 fps (slow VM host) */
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
        fps_start_tick = now;
        fps_frames = 0;
    }
    return 1;
}
