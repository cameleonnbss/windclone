/* WindClone — WinCraft: voxel world, 3D renderer, player, mobs, sounds.
 *
 * The world is a fixed 128 x 64 x 128 block grid generated from a seed: hills,
 * trees, water, sand, ores and underground caves. Rendering is a fixed-point
 * (Q16.16, no FPU) 3D DDA ray caster into a 256-column internal buffer that is
 * nearest-neighbour scaled to the window, with a depth buffer for the block
 * highlight outline and the mob billboards. Block, item, mob, sky, cloud,
 * title and sound assets are the free CC0 files listed in
 * resources/games/wincraft/NOTICE.md (no Mojang files), baked into tables by
 * tools/assets/mkwc*.py.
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
#include "wincraft_cheats.h"
#include "gfx.h"
#include "mouse.h"
#include "keyboard.h"
#include "serial.h"
#include "timer.h"
#include "string.h"
#include "state.h"
#include "vfs.h"
#include "audio.h"
#include "kmalloc.h"

/* ---- C++ interface hooks (wincraft_ui.cpp) ----------------------------- */
extern void wcui_init(void);
extern void wcui_reset_kit(void);
extern void wcui_set_mouse(int mx, int my);
extern int  wcui_screen(void);
extern void wcui_set_screen(int s);
extern void wcui_draw_screen(int screen, int x, int y, int w, int h,
                             int health, int hunger, int night);
extern void wcui_draw_hud(int x, int y, int w, int h, int health, int hunger,
                         int night, int show_cross, int air);
extern void wcui_set_effects(int strength_ticks, int speed_ticks);
/* lot 0.1.948: villager trade screen */
extern void wcui_trade_open(void);
extern int  wcui_trade_selected(void);
extern int  wcui_trade_key(int ch);
extern int  wcui_trade_click(int mx, int my, int button, int x, int y, int w, int h);
extern int  wcui_trade_offer_info(int i, int *in_id, int *in_n, int *out_id, int *out_n);
extern void wcui_pointer_hint(int x, int y, int w, int h);
extern void wcui_damage_flash(int x, int y, int w, int h, int strength);
extern int  wcui_click(int mx, int my, int button, int x, int y, int w, int h);
extern int  wcui_action_arg(void);
extern int  wcui_container_click(int mx, int my, int button, int x, int y, int w, int h);
extern void wcui_mouse_frame(int mx, int my, int left, int right);
extern int  wcui_key(int ch);
extern int  wcui_try_craft(int idx);
extern int  wcui_inv_count(int id);
extern void wcui_inv_add(int id, int n);
extern int  wcui_inv_room(int id);
extern int  wcui_take_selected_one(void);
extern void wcui_close_screen(void);
extern void wcui_bucket_swap(int from, int to);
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
extern void wcui_chest_save(int *sid, int *sn, int *sdur);
extern void wcui_chest_load(const int *sid, const int *sn, const int *sdur);
extern int  wcui_furnace_tick(int steps);
extern void wcui_furnace_clear(void);
extern int  wcui_mine_ticks(int block, int hard);
extern int  wcui_mine_tool(void);
extern int  wcui_mine_require(int block);
extern int  wcui_attack_damage(void);
extern int  wcui_tool_use(void);
/* lot 0.1.883: armor, enchant and experience */
extern int  wcui_armor_points(void);
extern int  wcui_armor_epf(void);
extern int  wcui_armor_wear(int n);
extern int  wcui_selected_enchant(void);
extern int  wcui_selected_enchant_kind(void);
extern int  wcui_set_selected_enchant(int lvl);
/* lot 0.1.893: enchanting table screen, packed enchantments, arm armor */
extern void wcui_enchant_open(unsigned seed, int x, int y, int z);
extern int  wcui_enchant_offer(int row, int *e, int *lvl, int *cl, int *clap);
extern int  wcui_selected_ench(int e);
extern int  wcui_armor_tier(int slot);
extern int  wcui_armor_equip_set(int tier);
extern int  wcui_selected_durability(void);
extern int  wcui_xp_level(void);
extern int  wcui_xp_add(int points);
extern int  wcui_xp_add_levels(int levels);
extern int  wcui_xp_spend_levels(int levels);
extern int  wcui_selected_tool_kind(void);
extern int  wcui_is_food(int id);
extern int  wcui_is_tool(int id);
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
extern void wcui_inv_clear(void);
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
/* Infinite world by seed: the arrays below are a 128x64x128 window on an
 * endless world. org_x/org_z are the absolute world coordinates of the
 * window column (0,0), always multiples of SHIFT. When the player comes
 * close to an edge the window slides by SHIFT blocks: the far strip is
 * generated ahead of time in slices into the columns about to be dropped,
 * then copied to the new edge, and the edits are re-applied. The noise and
 * hashes use absolute coordinates, so a column is the same wherever the
 * window stands. */
#define SHIFT 16
#define EDGE_SHIFT_AT (WX - 40)    /* slide when the player is 40 blocks from the edge */
#define EDGE_PREP_AT (WX - 56)     /* start generating the next strip 56 blocks from it */
static int org_x, org_z;
/* lot 0.1.831: dimension state (0 Overworld, 1 Nether) and portal timer */
static int dim;                    /* 0 Overworld, 1 Nether */
static int gen_dim;                /* dimension generated by gen_box() */
static int edit_count_n;
static fix portal_timer, portal_cool;
static int world_ox = 64, world_oz = 64;   /* absolute centre of the spawn area */
/* 0.1.953 : monde et buffers de rendu alloues a l'ouverture du jeu. */
static uint8_t *world;
/* flowing water and lava: 0 for a source cell, n = steps from the source;
 * cells are created around the player by flow_tick() (lot 0.1.818:
 * Minecraft rule: water spreads 7 blocks, lava 3 blocks in the Overworld) */
static uint8_t *flow_lvl;
static uint32_t flow_acc_w, flow_acc_l;
/* player position at the previous frame: world_stream_tick() reads the motion
 * direction to prepare the strip of the edge the player is heading to */
static fix stream_px, stream_pz;
static uint8_t biome_map[WX * WZ];       /* biome id per column (step 13) */
/* door facing per column: direction the player looked when placing the door
 * (0 +x, 1 -x, 2 +z, 3 -z); the two halves of a door share the column */
static uint8_t door_dir[WX * WZ];
static int biome_counts[WC_BIOME_COUNT];
static int cave_air_count, cave_lava_count;   /* step 14 generation stats */
static int ravine_count;                      /* lot 0.1.707: carved ravine columns */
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
    /* lot 0.1.883: enchanting table tiles (CC0 Rosources blocks/ art) */
    T_ENCHANT_TOP, T_ENCHANT_SIDE,
    T_BAKED_END,                /* tiles 0..T_BAKED_END-1 are in wctex_data.h */
    /* lot 0.1.669: planks and doors of the other woods, bed tiles (derived
     * in gen_textures() from the baked CC0 tiles, see tex_tint below) */
    T_PLANKS_BIRCH, T_PLANKS_SPRUCE, T_PLANKS_ACACIA,
    T_DOOR_BIRCH_LOW, T_DOOR_BIRCH_UP, T_DOOR_SPRUCE_LOW, T_DOOR_SPRUCE_UP,
    T_DOOR_ACACIA_LOW, T_DOOR_ACACIA_UP,
    T_BED_TOP, T_BED_FOOT, T_BED_SIDE,
    /* lot 0.1.803: redstone tiles (iron door, lever, redstone torch) */
    T_IRON_DOOR_LOW, T_IRON_DOOR_UP, T_LEVER_OFF, T_LEVER_ON,
    T_RTORCH_ON, T_RTORCH_OFF,
    /* lot 0.1.810: agriculture tiles (derived from dirt and tall grass) */
    T_FARMLAND, T_WHEAT_0, T_WHEAT_1, T_WHEAT_2, T_WHEAT_3,
    /* lot 0.1.818: obsidian (dark tint of the CC0 cobblestone tile) */
    T_OBSIDIAN,
    /* lot 0.1.831: Nether tiles, all colour shifts of CC0 baked tiles */
    T_NETHERRACK, T_SOUL_SAND, T_GLOWSTONE, T_QUARTZ_ORE, T_NETHER_PORTAL,
    /* lot 0.1.844: Nether fortress tiles (tints of the CC0 brick and planks) */
    T_NETHER_BRICKS, T_NETHER_FENCE,
    /* lot 0.1.893: lapis ore and nether wart (tints of CC0 baked tiles) */
    T_LAPIS_ORE, T_NETHER_WART,
    /* lot 0.1.944: brewing stand tile (colour shift of the CC0 cobble) */
    T_BREWING_STAND,
    /* lot 0.1.962: monster spawner cage (dark iron tint of the CC0 iron door) */
    T_SPAWNER,
    TEX_COUNT
};

struct blockdef {
    uint8_t top, side, bottom;
    uint8_t solid;
    int8_t hard;        /* -1 = unbreakable */
};
static struct blockdef bdef[WC_BLOCK_COUNT] = {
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

/* Partial-shape blocks (slabs, stairs, bed) and the other woods: their
 * tiles, solidity and hardness are filled here once, from the same CC0
 * tiles as the full blocks. */
static const struct { uint8_t top, side, bot; int8_t hard; } wc_planks_mat[8] = {
    { T_STONE, T_STONE, T_STONE, 15 },
    { T_COBBLE, T_COBBLE, T_COBBLE, 15 },
    { T_SANDSTONE_TOP, T_SANDSTONE_SIDE, T_SANDSTONE_TOP, 8 },
    { T_BRICK, T_BRICK, T_BRICK, 10 },
    { T_PLANKS, T_PLANKS, T_PLANKS, 6 },
    { T_PLANKS_BIRCH, T_PLANKS_BIRCH, T_PLANKS_BIRCH, 6 },
    { T_PLANKS_SPRUCE, T_PLANKS_SPRUCE, T_PLANKS_SPRUCE, 6 },
    { T_PLANKS_ACACIA, T_PLANKS_ACACIA, T_PLANKS_ACACIA, 6 },
};
/* the full block two slabs of each material form */
static const uint8_t wc_slab_full[8] = {
    WC_B_STONE, WC_B_COBBLESTONE, WC_B_SANDSTONE, WC_B_BRICK,
    WC_B_PLANKS, WC_B_PLANKS_BIRCH, WC_B_PLANKS_SPRUCE, WC_B_PLANKS_ACACIA,
};
static void init_bdef(void)
{
    for (int m = 0; m < 8; m++)
        for (int h = 0; h < 2; h++)
            bdef[WC_B_SLAB_BASE + m * 2 + h] = (struct blockdef){
                wc_planks_mat[m].top, wc_planks_mat[m].side, wc_planks_mat[m].bot,
                1, wc_planks_mat[m].hard };
    static const uint8_t stair_mat[7] = { 0, 1, 3, 4, 5, 6, 7 };
    for (int m = 0; m < 7; m++)
        for (int k = 0; k < 8; k++)
            bdef[WC_B_STAIRS_BASE + m * 8 + k] = (struct blockdef){
                wc_planks_mat[stair_mat[m]].top, wc_planks_mat[stair_mat[m]].side,
                wc_planks_mat[stair_mat[m]].bot, 1, wc_planks_mat[stair_mat[m]].hard };
    for (int k = 0; k < 8; k++)
        bdef[WC_B_BED_BASE + k] = (struct blockdef){
            (uint8_t)((k & 1) ? T_BED_TOP : T_BED_FOOT), T_BED_SIDE, T_PLANKS, 1, 3 };
    static const uint8_t dlow[4] = { T_DOOR_LOW, T_DOOR_BIRCH_LOW, T_DOOR_SPRUCE_LOW, T_DOOR_ACACIA_LOW };
    static const uint8_t dup[4] = { T_DOOR_UP, T_DOOR_BIRCH_UP, T_DOOR_SPRUCE_UP, T_DOOR_ACACIA_UP };
    for (int w = 1; w < 4; w++) {
        int base = WC_B_BIRCH_DOOR + (w - 1) * 4;
        bdef[base + 0] = (struct blockdef){ dlow[w], dlow[w], dlow[w], 1, 6 };
        bdef[base + 1] = (struct blockdef){ dup[w], dup[w], dup[w], 1, 6 };
        bdef[base + 2] = (struct blockdef){ dlow[w], dlow[w], dlow[w], 0, 6 };
        bdef[base + 3] = (struct blockdef){ dup[w], dup[w], dup[w], 0, 6 };
    }
    bdef[WC_B_PLANKS_BIRCH] = (struct blockdef){ T_PLANKS_BIRCH, T_PLANKS_BIRCH, T_PLANKS_BIRCH, 1, 6 };
    bdef[WC_B_PLANKS_SPRUCE] = (struct blockdef){ T_PLANKS_SPRUCE, T_PLANKS_SPRUCE, T_PLANKS_SPRUCE, 1, 6 };
    bdef[WC_B_PLANKS_ACACIA] = (struct blockdef){ T_PLANKS_ACACIA, T_PLANKS_ACACIA, T_PLANKS_ACACIA, 1, 6 };
    /* lot 0.1.803: iron door (same four states as the wood doors), lever and
     * redstone torch. The torch is a sprite (is_torch, draw_torch), never a
     * cube face. */
    bdef[WC_B_IRON_DOOR]      = (struct blockdef){ T_IRON_DOOR_LOW, T_IRON_DOOR_LOW, T_IRON_DOOR_LOW, 1, 6 };
    bdef[WC_B_IRON_DOOR_UP]   = (struct blockdef){ T_IRON_DOOR_UP, T_IRON_DOOR_UP, T_IRON_DOOR_UP, 1, 6 };
    bdef[WC_B_IRON_DOOR_OPEN] = (struct blockdef){ T_IRON_DOOR_LOW, T_IRON_DOOR_LOW, T_IRON_DOOR_LOW, 0, 6 };
    bdef[WC_B_IRON_DOOR_UP_OPEN] = (struct blockdef){ T_IRON_DOOR_UP, T_IRON_DOOR_UP, T_IRON_DOOR_UP, 0, 6 };
    bdef[WC_B_REDSTONE_TORCH]     = (struct blockdef){ T_RTORCH_ON, T_RTORCH_ON, T_RTORCH_ON, 0, 1 };
    bdef[WC_B_REDSTONE_TORCH_OFF] = (struct blockdef){ T_RTORCH_OFF, T_RTORCH_OFF, T_RTORCH_OFF, 0, 1 };
    bdef[WC_B_LEVER_OFF] = (struct blockdef){ T_LEVER_OFF, T_LEVER_OFF, T_LEVER_OFF, 1, 2 };
    bdef[WC_B_LEVER_ON]  = (struct blockdef){ T_LEVER_ON, T_LEVER_ON, T_LEVER_ON, 1, 2 };
    /* lot 0.1.810: tilled soil (cube) and the four wheat plant stages
     * (non-solid crossed quads, like tall grass) */
    bdef[WC_B_FARMLAND] = (struct blockdef){ T_FARMLAND, T_FARMLAND, T_DIRT, 1, 5 };
    bdef[WC_B_WHEAT_0]  = (struct blockdef){ T_WHEAT_0, T_WHEAT_0, T_WHEAT_0, 0, 1 };
    bdef[WC_B_WHEAT_1]  = (struct blockdef){ T_WHEAT_1, T_WHEAT_1, T_WHEAT_1, 0, 1 };
    bdef[WC_B_WHEAT_2]  = (struct blockdef){ T_WHEAT_2, T_WHEAT_2, T_WHEAT_2, 0, 1 };
    bdef[WC_B_WHEAT_3]  = (struct blockdef){ T_WHEAT_3, T_WHEAT_3, T_WHEAT_3, 0, 1 };
    /* lot 0.1.818: obsidian, the block a lava source turns into when water
     * touches it (diamond pickaxe tier, very hard, like Minecraft) */
    bdef[WC_B_OBSIDIAN] = (struct blockdef){ T_OBSIDIAN, T_OBSIDIAN, T_OBSIDIAN, 1, 30 };
    /* lot 0.1.831: Nether blocks; the portal is not solid and cannot be mined
     * by hand (it disappears when its obsidian frame is broken) */
    bdef[WC_B_NETHERRACK] = (struct blockdef){ T_NETHERRACK, T_NETHERRACK, T_NETHERRACK, 1, 8 };
    bdef[WC_B_SOUL_SAND] = (struct blockdef){ T_SOUL_SAND, T_SOUL_SAND, T_SOUL_SAND, 1, 8 };
    bdef[WC_B_GLOWSTONE] = (struct blockdef){ T_GLOWSTONE, T_GLOWSTONE, T_GLOWSTONE, 1, 6 };
    bdef[WC_B_NETHER_QUARTZ_ORE] = (struct blockdef){ T_QUARTZ_ORE, T_QUARTZ_ORE, T_QUARTZ_ORE, 1, 15 };
    bdef[WC_B_NETHER_PORTAL] = (struct blockdef){ T_NETHER_PORTAL, T_NETHER_PORTAL, T_NETHER_PORTAL, 0, -1 };
    /* lot 0.1.844: Nether fortress blocks. The fence is a partial shape
     * (post and rails, draw_shape) and a solid obstacle, like Minecraft. */
    bdef[WC_B_NETHER_BRICKS] = (struct blockdef){ T_NETHER_BRICKS, T_NETHER_BRICKS, T_NETHER_BRICKS, 1, 15 };
    bdef[WC_B_NETHER_BRICK_FENCE] = (struct blockdef){ T_NETHER_FENCE, T_NETHER_FENCE, T_NETHER_FENCE, 1, 10 };
    /* lot 0.1.883: enchanting table (4 obsidian, 2 diamonds, 1 book) */
    bdef[WC_B_ENCHANTING_TABLE] = (struct blockdef){ T_ENCHANT_TOP, T_ENCHANT_SIDE, T_OBSIDIAN, 1, 8 };
    /* lot 0.1.893: lapis ore (stone pickaxe tier, like Minecraft) and the
     * nether wart plant (crossed quads, harvested with any tool) */
    bdef[WC_B_LAPIS_ORE] = (struct blockdef){ T_LAPIS_ORE, T_LAPIS_ORE, T_LAPIS_ORE, 1, 25 };
    bdef[WC_B_NETHER_WART] = (struct blockdef){ T_NETHER_WART, T_NETHER_WART, T_NETHER_WART, 0, 1 };
    /* lot 0.1.944: brewing stand (stone base, pickaxe speed) */
    bdef[WC_B_BREWING_STAND] = (struct blockdef){ T_BREWING_STAND, T_BREWING_STAND, T_BREWING_STAND, 1, 4 };
    /* lot 0.1.962: monster spawner cage (hard iron cage, pickaxe speed) */
    bdef[WC_B_SPAWNER] = (struct blockdef){ T_SPAWNER, T_SPAWNER, T_SPAWNER, 1, 12 };
}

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
    int dx = x - world_ox, dz = z - world_oz;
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
/* Generator coordinates: absolute world coordinates are gen_ox + local x
 * and gen_oz + local z. Equal to org_x/org_z for the live window; a strip
 * prepared ahead in the columns about to be dropped uses the origin of its
 * future place. clip_* is the box of the window the generator may write. */
static int gen_ox, gen_oz;
static int clip_x0 = 0, clip_x1 = WX, clip_z0 = 0, clip_z1 = WZ;
static void put_leaf(int x, int y, int z, uint8_t leaf)
{
    if (x < clip_x0 || x >= clip_x1 || z < clip_z0 || z >= clip_z1) return;
    if (y < 0 || y >= WY) return;
    if (world[widx(x, y, z)] == WC_B_AIR) world[widx(x, y, z)] = leaf;
}
/* step 15: one tree shape per wood kind. ax/az: absolute trunk column; the
 * hashes use the absolute coordinates so a tree is the same wherever the
 * window stands. */
static void put_tree(int ax, int top, int az, uint32_t seed, int wood)
{
    int x = ax - gen_ox, z = az - gen_oz;
    uint8_t logb = WC_B_OAK_LOG, leafb = WC_B_OAK_LEAVES;
    int h = 4 + (int)(hash_u32((uint32_t)ax, (uint32_t)az, 7, seed) & 1);
    if (wood == WC_WOOD_BIRCH) {
        logb = WC_B_BIRCH_LOG; leafb = WC_B_BIRCH_LEAVES;
        h = 5 + (int)(hash_u32((uint32_t)ax, (uint32_t)az, 7, seed) & 1);
    } else if (wood == WC_WOOD_SPRUCE) {
        logb = WC_B_SPRUCE_LOG; leafb = WC_B_SPRUCE_LEAVES;
        h = 6 + (int)(hash_u32((uint32_t)ax, (uint32_t)az, 7, seed) & 1);
    } else if (wood == WC_WOOD_ACACIA) {
        logb = WC_B_ACACIA_LOG; leafb = WC_B_ACACIA_LEAVES;
        h = 3 + (int)(hash_u32((uint32_t)ax, (uint32_t)az, 7, seed) & 1);
    }
    for (int i = 1; i <= h && top + i < WY; i++)
        if (x >= clip_x0 && x < clip_x1 && z >= clip_z0 && z < clip_z1)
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
                        (dy > 0 || (hash_u32((uint32_t)(ax + dx), (uint32_t)(az + dz),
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
                    uint32_t hh = hash_u32((uint32_t)(ax + dx), (uint32_t)(az + dz),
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
static int try_light_portal(int bx, int by, int bz);
static int nether_update(fix dt);
static void redstone_update_around(int cx, int cy, int cz);
static void start_panorama(void);
static void prep_reset(void);
#define PANO_SEED 0x51F0C0DEu

/* A valid spring cell: dry solid land above sea level, air above, not next
 * to the other liquid, and at least one side neighbour at the same ground
 * height so the liquid can spread on the next flow_tick(). */
static int spring_ok(int x, int z, int pass, int *ty)
{
    if (x < 2 || x >= WX - 2 || z < 2 || z >= WZ - 2) return 0;
    int top = top_solid(x, z);
    if (top <= SEA_LEVEL || top + 1 >= WY) return 0;
    uint8_t sb = world[widx(x, top, z)];
    if (sb != WC_B_GRASS && sb != WC_B_DIRT && sb != WC_B_SAND &&
        sb != WC_B_STONE && sb != WC_B_SNOW) return 0;
    if (world[widx(x, top + 1, z)] != WC_B_AIR) return 0;
    uint8_t other = pass ? WC_B_WATER : WC_B_LAVA;
    if (world[widx(x + 1, top + 1, z)] == other ||
        world[widx(x - 1, top + 1, z)] == other ||
        world[widx(x, top + 1, z + 1)] == other ||
        world[widx(x, top + 1, z - 1)] == other) return 0;
    static const int d4[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
    int flat = 0;
    for (int d = 0; d < 4 && !flat; d++) {
        int nx = x + d4[d][0], nz = z + d4[d][1];
        if (world[widx(nx, top + 1, nz)] != WC_B_AIR) continue;
        uint8_t under = world[widx(nx, top, nz)];
        if (under == WC_B_AIR || under == WC_B_WATER || under == WC_B_LAVA) continue;
        flat = 1;
    }
    if (!flat) return 0;
    *ty = top + 1;
    return 1;
}

static void record_edit(int x, int y, int z, uint8_t b);

/* Two springs (water then lava) on solid land, four to six blocks around
 * (sx, sz): water and lava each spread at most 3 cells (see flow_tick).
 * Each spring is an edit (absolute coordinates): it is saved with the
 * world and comes back when the window covers it again.
 * If every preferred offset is water, a slope or blocked, the nearest flat
 * valid column within 8 blocks of the spawn is used instead, so both
 * springs always exist near spawn whatever the world seed. */
static void put_springs(int sx, int sz)
{
    static const int woff[8][2] = { {4,0},{-4,0},{0,4},{0,-4},{5,3},{-5,3},{5,-3},{-5,-3} };
    static const int loff[8][2] = { {0,5},{5,4},{-5,4},{0,-5},{4,-5},{-4,5},{6,0},{-6,0} };
    for (int pass = 0; pass < 2; pass++) {
        const int (*off)[2] = pass ? loff : woff;
        uint8_t liq = pass ? WC_B_LAVA : WC_B_WATER;
        int placed = 0, top = 0;
        for (int i = 0; i < 8 && !placed; i++) {
            int x = sx + off[i][0], z = sz + off[i][1];
            if (spring_ok(x, z, pass, &top)) {
                world[widx(x, top, z)] = liq;
                record_edit(x, top, z, liq);
                placed = 1;
            }
        }
        for (int r = 2; r <= 8 && !placed; r++)
            for (int dz = -r; dz <= r && !placed; dz++)
                for (int dx = -r; dx <= r && !placed; dx++) {
                    if ((dx < 0 ? -dx : dx) != r && (dz < 0 ? -dz : dz) != r) continue;
                    int x = sx + dx, z = sz + dz;
                    if (spring_ok(x, z, pass, &top)) {
                        world[widx(x, top, z)] = liq;
                        record_edit(x, top, z, liq);
                        placed = 1;
                    }
                }
    }
}

struct colinfo { int h; int biome; int climate; };

/* One terrain column from the seed at absolute coordinates (ax, az): the
 * same result for the same column whatever the window position. */
static void column_info(int ax, int az, uint32_t seed, struct colinfo *ci)
{
    int th = terrain_height(ax, az, seed);
    int temp = noise2(ax, az, 48, seed + 31);
    int humid = noise2(ax, az, 56, seed + 47);
    int climate = wc_biome_climate(temp, humid);
    int hmod = th;
    if (climate == WC_BIOME_SNOW)
        hmod += 2 + (noise2(ax, az, 20, seed + 61) * 4) / 128;
    else if (climate == WC_BIOME_DESERT)
        hmod += (noise2(ax, az, 16, seed + 71) * 3) / 128;
    else if (climate == WC_BIOME_FOREST)
        hmod += 1;
    /* lot jeux suivant : mountain ranges. A low frequency ridge field lifts
     * inland land into peaks (up to the world ceiling); the highest columns
     * become snow capped mountains (see wc_biome_classify). */
    if (th > SEA_LEVEL + 2) {
        int m = noise2(ax, az, 46, seed + 83) + noise2(ax, az, 19, seed + 91) / 3;
        if (m > 46) {
            int lift = (m - 46) * 24 / 109;
            if (lift > 24) lift = 24;
            hmod += lift;
        }
    }
    if (hmod < 6) hmod = 6;
    if (hmod > WY - 12) hmod = WY - 12;
    ci->h = hmod;
    ci->climate = climate;
    ci->biome = wc_biome_classify(hmod, temp, humid, SEA_LEVEL);
}

/* Lot 0.1.707: ravines (new generation). A winding canyon runs along X across
 * the map in a few segments; narrow (1 to 3 blocks), up to about 12 blocks
 * deep, open to the sky, so the walls show the stone layers and the ores.
 * Pure function of the absolute column and the seed, like the caves. */
static int ravine_depth(int x, int z, uint32_t seed)
{
    int seg = (x + 4096) / 56;
    uint32_t hs = hash_u32((uint32_t)seg, (uint32_t)((x + 4096) >> 6), 17, seed);
    if ((hs & 3) == 0) return 0;                    /* a gap between segments */
    int base = world_oz + (int)(hash_u32(seed, 41u, 7u, 0x5A17u) % 81) - 40;
    int amp = 5 + (int)((hs >> 4) & 7);
    int ph = (int)((hs >> 8) & 1023);
    int zc = base + (int)(((int64_t)amp * qsin(ph + (x * 1024) / 31)) >> 16) +
             (int)((hs >> 20) % 7) - 3;
    int dx = z - zc;
    if (dx < 0) dx = -dx;
    int w = 1 + (int)((hs >> 13) & 1);              /* half width 1..2 */
    if (dx > w) return 0;
    int prof = (w + 1 - dx) * 4 + 2;                /* 2..14 blocks deep */
    int pos = (x + 4096) % 56;                      /* taper both ends */
    if (pos < 5) prof = prof * pos / 5;
    if (pos > 50) prof = prof * (55 - pos) / 5;
    return prof > 14 ? 14 : prof;
}


/* Simple villages (lot 0.1.764; lot 0.1.958: four houses around a gravel
 * crossroads, with one chest and one villager per house): deterministic on
 * a 64x64 absolute grid. */
static void serial_write_int(int v);
#define VILLAGE_CELL 64
#define VILLAGE_HOUSES 4
struct village_rec { int ax, ay, az; };
static int village_count, village_nrec;
static struct village_rec villages[64];
/* lot 0.1.951: absolute position of the chest of every recorded village
 * house (chest against the back wall, on the floor) */
struct vchest_rec { int ax, ay, az; };
static struct vchest_rec vchests[64];
static int vchest_n;
/* lot 0.1.952: absolute position of the chests of every Nether fortress in
 * the window (central room and the four end rooms), recorded at generation */
struct fchest_rec { int ax, ay, az; };
static struct fchest_rec fchests[64];
static int fchest_n;
/* lot 0.1.958 (0.1.962: real multi-room dungeon): buried dungeons on a
 * 128x128 absolute grid, with their chests, monster spawner, corridors and
 * entrance door, recorded at generation for the serial logs */
#define DUNGEON_CELL 128
#define DUNGEON_ROOMS 3
#define DUNGEON_CORRIDORS 2
#define DUNGEON_DOORS 1
struct dungeon_rec { int ax, ay, az, depth; };
static struct dungeon_rec dungeons[16];
static int dungeon_count, dungeon_nrec;
struct dchest_rec { int ax, ay, az; };
static struct dchest_rec dchests[96];
static int dchest_n;
struct spawner_rec { int ax, ay, az; };
static struct spawner_rec spawners[8];
static int spawner_n;
static int village_path_cells;
/* house origins relative to the village anchor (5x5 houses, north and south
 * rows around the crossroads at z = az) */
static const int8_t vhouse_dx[VILLAGE_HOUSES] = { -11, 7, -11, 7 };
static const int8_t vhouse_dz[VILLAGE_HOUSES] = { -11, -11, 3, 3 };
/* ---- villages (lot 0.1.764) ----------------------------------------- */
static int vfloor(int v) { return v >= 0 ? v / VILLAGE_CELL : -((-v + VILLAGE_CELL - 1) / VILLAGE_CELL); }
static void village_pos(int ci, int cj, uint32_t seed, int *ax, int *az)
{
    uint32_t hs = hash_u32((uint32_t)ci, (uint32_t)cj, 71, seed);
    *ax = ci * VILLAGE_CELL + 16 + (int)((hs >> 4) & 31);
    *az = cj * VILLAGE_CELL + 16 + (int)((hs >> 14) & 31);
}
static int village_anchor(int ci, int cj, uint32_t seed, int *ax, int *az)
{
    uint32_t hs = hash_u32((uint32_t)ci, (uint32_t)cj, 71, seed);
    if ((hs & 3) == 0) return 0;
    village_pos(ci, cj, seed, ax, az);
    return 1;
}
static int village_ok(int ax, int az, uint32_t seed, int *hout)
{
    int dx = ax - world_ox, dz = az - world_oz;
    if (dx * dx + dz * dz < 32 * 32) return 0;      /* keep the spawn plateau free */
    struct colinfo ci;
    column_info(ax, az, seed, &ci);
    if (ci.biome != WC_BIOME_PLAINS && ci.biome != WC_BIOME_FOREST) return 0;
    if (ci.h <= SEA_LEVEL + 2 || ci.h > WY - 14) return 0;
    if (hout) *hout = ci.h;
    return 1;
}
static int near_village(int ax, int az, uint32_t seed)
{
    int ci = vfloor(ax), cj = vfloor(az);
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int vx, vz;
            if (!village_anchor(ci + di, cj + dj, seed, &vx, &vz)) continue;
            if (ax >= vx - 17 && ax <= vx + 17 && az >= vz - 17 && az <= vz + 17) return 1;
        }
    return 0;
}
static void put_clip(int ax, int y, int az, uint8_t b)
{
    int lx = ax - gen_ox, lz = az - gen_oz;
    if (lx < clip_x0 || lx >= clip_x1 || lz < clip_z0 || lz >= clip_z1) return;
    if (y < 1 || y >= WY) return;
    world[widx(lx, y, lz)] = b;
    if (b == WC_B_AIR || b == WC_B_DOOR || b == WC_B_DOOR_UP) door_dir[lz * WX + lx] = 0;
    if (b == WC_B_DOOR || b == WC_B_DOOR_UP) door_dir[lz * WX + lx] = 2;   /* faces +z: front wall */
}
/* A gravel village path block: the ground cell becomes gravel and a plant
 * above it is cleared. Steps are left alone. */
static void put_path(int ax, int az, uint32_t seed, int stats)
{
    struct colinfo ci;
    column_info(ax, az, seed, &ci);
    if (ci.h <= SEA_LEVEL + 1 || ci.h >= WY - 6) return;
    int lx = ax - gen_ox, lz = az - gen_oz;
    if (lx < clip_x0 || lx >= clip_x1 || lz < clip_z0 || lz >= clip_z1) return;
    uint8_t top = world[widx(lx, ci.h, lz)];
    if (top == WC_B_WATER || top == WC_B_LAVA || top == WC_B_AIR || top == WC_B_BEDROCK) return;
    world[widx(lx, ci.h, lz)] = WC_B_GRAVEL;
    if (ci.h + 1 < WY) {
        uint8_t above = world[widx(lx, ci.h + 1, lz)];
        if (above == WC_B_TALL_GRASS || above == WC_B_FLOWER)
            world[widx(lx, ci.h + 1, lz)] = WC_B_AIR;
    }
    if (stats && ax >= org_x && ax < org_x + WX && az >= org_z && az < org_z + WZ)
        village_path_cells++;
}
/* Profession of the villager of a house, fixed by the seed: 0 farmer,
 * 1 armorer, 2 librarian, 3 cleric. */
static int village_prof(int hx, int hz, uint32_t seed)
{
    return (int)(hash_u32((uint32_t)hx, (uint32_t)hz, 53, seed) & 3);
}
/* One 5x5 house: cobble floor and corners, plank walls, glass windows on
 * the four sides, oak door in the middle of the front wall (front 0 = the
 * -z wall at dz 0, front 1 = the +z wall at dz 4), plank roof, a torch
 * inside. Terrain below the floor is filled with cobblestone. */
static void build_house(int ax, int h0, int az, uint32_t seed, int front)
{
    for (int dx = 0; dx < 5; dx++)
        for (int dz = 0; dz < 5; dz++) {
            int wx = ax + dx, wz = az + dz;
            for (int y = h0 + 1; y <= h0 + 8; y++) put_clip(wx, y, wz, WC_B_AIR);
            struct colinfo ci;
            column_info(wx, wz, seed, &ci);
            for (int y = ci.h + 1; y <= h0; y++) put_clip(wx, y, wz, WC_B_COBBLESTONE);
            put_clip(wx, h0, wz, WC_B_COBBLESTONE);
        }
    for (int dx = 0; dx < 5; dx++)
        for (int dz = 0; dz < 5; dz++) {
            int wx = ax + dx, wz = az + dz;
            int edge = dx == 0 || dx == 4 || dz == 0 || dz == 4;
            if (!edge) { put_clip(wx, h0 + 4, wz, WC_B_PLANKS); continue; }
            for (int y = h0 + 1; y <= h0 + 3; y++) {
                uint8_t b = ((dx == 0 || dx == 4) && (dz == 0 || dz == 4)) ? WC_B_COBBLESTONE : WC_B_PLANKS;
                if (y == h0 + 2 && ((dx == 2 && (dz == 0 || dz == 4)) || (dz == 2 && (dx == 0 || dx == 4))))
                    b = WC_B_GLASS;
                if (dx == 2 && dz == (front ? 4 : 0) && y <= h0 + 2) b = (y == h0 + 1) ? WC_B_DOOR : WC_B_DOOR_UP;
                put_clip(wx, y, wz, b);
            }
            put_clip(wx, h0 + 4, wz, WC_B_PLANKS);
        }
    /* lot 0.1.951: a chest against the back wall, on the floor */
    put_clip(ax + 1, h0 + 1, az + 3, WC_B_CHEST);
    /* lot 0.1.962: a bed for the villager of the house (foot at 1,1 and head
     * at 2,1, facing +x) and the profession work site at 3,1: farmer wheat
     * plot (farmland below), armorer furnace, librarian bookshelf, cleric
     * brewing stand. The torch moves to the free corner 3,3. */
    put_clip(ax + 1, h0 + 1, az + 1, WC_B_BED_BASE);
    put_clip(ax + 2, h0 + 1, az + 1, (uint8_t)(WC_B_BED_BASE + 1));
    int prof = village_prof(ax, az, seed);
    if (prof == 0) {
        put_clip(ax + 3, h0, az + 1, WC_B_FARMLAND);
        put_clip(ax + 3, h0 + 1, az + 1, WC_B_WHEAT_3);
    } else if (prof == 1) put_clip(ax + 3, h0 + 1, az + 1, WC_B_FURNACE);
    else if (prof == 2) put_clip(ax + 3, h0 + 1, az + 1, WC_B_BOOKSHELF);
    else put_clip(ax + 3, h0 + 1, az + 1, WC_B_BREWING_STAND);
    put_clip(ax + 3, h0 + 1, az + 3, WC_B_TORCH);
}
static const char *const village_prof_name[4] = { "farmer", "armorer", "librarian", "cleric" };
static void record_village(int ax, int h0, int az)
{
    village_count++;
    if (village_nrec < 64) {
        villages[village_nrec].ax = ax; villages[village_nrec].ay = h0; villages[village_nrec].az = az;
        village_nrec++;
    }
    if (vchest_n < 64) {
        vchests[vchest_n].ax = ax + 1; vchests[vchest_n].ay = h0 + 1; vchests[vchest_n].az = az + 3;
        vchest_n++;
    }
}
/* A whole village: gravel crossroads across the anchor, a branch path to
 * every door, four houses (north row front 1 = door toward the path, south
 * row front 0 = door toward the path). Writes are clipped to the box being
 * generated, so a strip prepared for a slide gets the same village. */
static void build_village(int ax, int h0, int az, uint32_t seed, int stats)
{
    for (int d = -16; d <= 16; d++)
        for (int e = -1; e <= 1; e++) {
            put_path(ax + d, az + e, seed, stats);
            put_path(ax + e, az + d, seed, stats);
        }
    for (int k = 0; k < VILLAGE_HOUSES; k++) {
        int hx = ax + vhouse_dx[k], hz = az + vhouse_dz[k];
        if (k < 2) for (int z = az - 6; z <= az - 2; z++) put_path(hx + 2, z, seed, stats);
        else put_path(hx + 2, az + 2, seed, stats);
        build_house(hx, h0, hz, seed, k < 2 ? 1 : 0);
    }
}
static void generate_villages(int lx0, int lx1, int lz0, int lz1, uint32_t seed, int stats)
{
    int ca0 = vfloor(gen_ox + lx0 - 18), ca1 = vfloor(gen_ox + lx1 + 18);
    int cb0 = vfloor(gen_oz + lz0 - 18), cb1 = vfloor(gen_oz + lz1 + 18);
    for (int cj = cb0; cj <= cb1; cj++)
        for (int ci = ca0; ci <= ca1; ci++) {
            int ax, az, h0;
            if (!village_anchor(ci, cj, seed, &ax, &az)) continue;
            if (!village_ok(ax, az, seed, &h0)) continue;
            build_village(ax, h0, az, seed, stats);
            if (stats)
                for (int k = 0; k < VILLAGE_HOUSES; k++) {
                    int hx = ax + vhouse_dx[k], hz = az + vhouse_dz[k];
                    if (hx >= gen_ox + lx0 && hx < gen_ox + lx1 &&
                        hz >= gen_oz + lz0 && hz < gen_oz + lz1)
                        record_village(hx, h0, hz);
                }
        }
}
static void force_village(uint32_t seed)
{
    if (village_count > 0) return;
    int ca0 = vfloor(gen_ox), ca1 = vfloor(gen_ox + WX - 1);
    int cb0 = vfloor(gen_oz), cb1 = vfloor(gen_oz + WZ - 1);
    for (int cj = cb0; cj <= cb1; cj++)
        for (int ci = ca0; ci <= ca1; ci++) {
            int ax, az, h0;
            village_pos(ci, cj, seed, &ax, &az);
            if (!village_ok(ax, az, seed, &h0)) continue;
            clip_x0 = 0; clip_x1 = WX; clip_z0 = 0; clip_z1 = WZ;
            build_village(ax, h0, az, seed, 1);
            for (int k = 0; k < VILLAGE_HOUSES; k++)
                record_village(ax + vhouse_dx[k], h0, az + vhouse_dz[k]);
            return;
        }
}

/* ---- buried dungeons (lot 0.1.958; real layout lot 0.1.962) ----------- */
static int dungeon_floor(int v)
{
    return v >= 0 ? v / DUNGEON_CELL : -((-v + DUNGEON_CELL - 1) / DUNGEON_CELL);
}
/* A dungeon anchor on the 128x128 grid: one cell in two, and cell (0,0)
 * always holds one at (44,44) near the origin. The dungeon is buried 9 to
 * 16 blocks under the ground, only on dry land. */
static int dungeon_anchor(int ci, int cj, uint32_t seed, int *ax, int *az, int *ay)
{
    uint32_t hs = hash_u32((uint32_t)ci, (uint32_t)cj, 211, seed);
    if (!(ci == 0 && cj == 0) && (hs & 1)) return 0;
    if (ci == 0 && cj == 0) { *ax = 44; *az = 44; }
    else {
        *ax = ci * DUNGEON_CELL + 24 + (int)((hs >> 2) & 79);
        *az = cj * DUNGEON_CELL + 24 + (int)((hs >> 12) & 79);
    }
    struct colinfo c;
    column_info(*ax, *az, seed, &c);
    if (c.h <= SEA_LEVEL + 2 || c.h > WY - 10) return 0;
    int y = c.h - 9 - (int)((hs >> 22) & 7);
    if (y < 6) y = 6;
    if (y > c.h - 8) y = c.h - 8;
    *ay = y;
    return 1;
}
/* Dungeon block: cobblestone, with a seeded share of mossy cobblestone. */
static uint8_t dg_wall(int x, int y, int z, uint32_t seed)
{
    uint32_t r = hash_u32((uint32_t)x, (uint32_t)z, (uint32_t)(y * 13 + 5), seed);
    return (r & 3) == 0 ? WC_B_MOSSY_COBBLE : WC_B_COBBLESTONE;
}
/* One empty room with floor, ceiling (3 blocks of air inside) and seeded
 * cobble/mossy walls. */
static void dg_room(int cx, int ay, int cz, int rx, int rz, uint32_t seed)
{
    for (int dx = -rx; dx <= rx; dx++)
        for (int dz = -rz; dz <= rz; dz++) {
            int x = cx + dx, z = cz + dz;
            int edge = dx == -rx || dx == rx || dz == -rz || dz == rz;
            uint8_t w = dg_wall(x, ay, z, seed);
            put_clip(x, ay, z, w);
            for (int y = ay + 1; y <= ay + 3; y++)
                put_clip(x, y, z, edge ? dg_wall(x, y, z, seed) : WC_B_AIR);
            put_clip(x, ay + 4, z, dg_wall(x, ay + 4, z, seed));
        }
}
/* Carve an air cell in a wall or the rock around the dungeon. */
static void dg_carve(int x, int y, int z)
{
    put_clip(x, y, z, WC_B_AIR);
}
/* A 3-wide, 3-high corridor between two rooms along one axis, with seeded
 * cobble side walls, floor and ceiling. axis 0: along z (x is the centre),
 * axis 1: along x (z is the centre). */
static void dg_corridor(int ax0, int ax1, int c0, int c1, int ay, int axis, uint32_t seed)
{
    (void)c1;
    for (int a = ax0; a <= ax1; a++)
        for (int e = -1; e <= 1; e++) {
            int x = axis == 0 ? c0 + e : a;
            int z = axis == 0 ? a : c0 + e;
            put_clip(x, ay, z, dg_wall(x, ay, z, seed));
            for (int y = ay + 1; y <= ay + 3; y++) put_clip(x, y, z, WC_B_AIR);
            put_clip(x, ay + 4, z, dg_wall(x, ay + 4, z, seed));
            int sx = axis == 0 ? c0 + (e == 0 ? 0 : (e < 0 ? -2 : 2)) : a;
            int sz = axis == 0 ? a : c0 + (e == 0 ? 0 : (e < 0 ? -2 : 2));
            if (e == -1 || e == 1)
                for (int y = ay + 1; y <= ay + 4; y++)
                    put_clip(sx, y, sz, dg_wall(sx, y, sz, seed));
        }
}
/* A real buried dungeon generated from the seed: an entry room reached by
 * a staircase under a surface door, a 3-wide corridor to a 9x9 monster
 * room (monster spawner in the middle, two chests), a second 3-wide
 * corridor to a 7x7 treasure room (two chests), one more chest in the
 * entry room. Writes are clipped to the box being generated, so a strip
 * prepared for a slide gets the same dungeon. */
static void build_dungeon(int cx, int cz, int ay, uint32_t seed)
{
    struct colinfo c0;
    column_info(cx, cz, seed, &c0);
    int depth = c0.h - ay;
    if (depth < 9) depth = 9;
    if (depth > 16) depth = 16;
    /* three rooms: entry (7x7), monster room (9x9), treasure room (7x7) */
    dg_room(cx, ay, cz, 3, 3, seed);
    dg_room(cx, ay, cz - 17, 4, 4, seed);
    dg_room(cx + 13, ay, cz, 3, 3, seed);
    /* corridor south: entry room -> monster room (along z) */
    dg_corridor(cz - 12, cz - 4, cx, 0, ay, 0, seed);
    for (int x = cx - 1; x <= cx + 1; x++) {
        for (int y = ay + 1; y <= ay + 3; y++) {
            dg_carve(x, y, cz - 3);      /* entry south wall */
            dg_carve(x, y, cz - 13);     /* monster room north wall */
        }
    }
    /* corridor east: entry room -> treasure room (along x) */
    dg_corridor(cx + 4, cx + 9, cz, 0, ay, 1, seed);
    for (int z = cz - 1; z <= cz + 1; z++)
        for (int y = ay + 1; y <= ay + 3; y++) {
            dg_carve(cx + 3, y, z);      /* entry east wall */
            dg_carve(cx + 10, y, z);     /* treasure room west wall */
        }
    /* staircase up toward the surface along +z, 3 wide, one block a step */
    for (int x = cx - 1; x <= cx + 1; x++)
        for (int y = ay + 1; y <= ay + 3; y++) dg_carve(x, y, cz + 3);
    for (int i = 0; i < depth; i++) {
        int z = cz + 4 + i, fy = ay + i;
        for (int x = cx - 1; x <= cx + 1; x++) {
            put_clip(x, fy, z, WC_B_COBBLESTONE);
            for (int y = fy + 1; y <= fy + 3; y++) put_clip(x, y, z, WC_B_AIR);
            put_clip(x, fy + 4, z, WC_B_COBBLESTONE);
        }
        for (int y = fy + 1; y <= fy + 3; y++) {
            put_clip(cx - 2, y, z, dg_wall(cx - 2, y, z, seed));
            put_clip(cx + 2, y, z, dg_wall(cx + 2, y, z, seed));
        }
    }
    /* surface landing with the entrance door under a cobble arch */
    int zt = cz + 4 + depth;
    int ly = ay + depth;
    struct colinfo ct;
    column_info(cx, zt, seed, &ct);
    if (ct.h > ly) ly = ct.h;
    for (int x = cx - 1; x <= cx + 1; x++) {
        for (int y = ly + 1; y <= WY - 2; y++) dg_carve(x, y, zt);
        put_clip(x, ly, zt, WC_B_COBBLESTONE);
    }
    put_clip(cx - 1, ly + 1, zt, WC_B_COBBLESTONE);
    put_clip(cx - 1, ly + 2, zt, WC_B_COBBLESTONE);
    put_clip(cx + 1, ly + 1, zt, WC_B_COBBLESTONE);
    put_clip(cx + 1, ly + 2, zt, WC_B_COBBLESTONE);
    put_clip(cx - 1, ly + 3, zt, WC_B_COBBLESTONE);
    put_clip(cx, ly + 3, zt, WC_B_COBBLESTONE);
    put_clip(cx + 1, ly + 3, zt, WC_B_COBBLESTONE);
    put_clip(cx, ly + 1, zt, WC_B_DOOR);
    put_clip(cx, ly + 2, zt, WC_B_DOOR_UP);
    /* the monster spawner in the middle of the 9x9 room, chests around */
    put_clip(cx, ay + 1, cz - 17, WC_B_SPAWNER);
    put_clip(cx - 3, ay + 1, cz - 20, WC_B_CHEST);
    put_clip(cx + 3, ay + 1, cz - 14, WC_B_CHEST);
    /* treasure room chests and an entry room chest */
    put_clip(cx + 11, ay + 1, cz - 2, WC_B_CHEST);
    put_clip(cx + 15, ay + 1, cz + 2, WC_B_CHEST);
    put_clip(cx - 2, ay + 1, cz + 2, WC_B_CHEST);
    /* torches in the entry and treasure rooms; the monster room stays dark */
    put_clip(cx - 2, ay + 1, cz - 2, WC_B_TORCH);
    put_clip(cx + 12, ay + 1, cz + 2, WC_B_TORCH);
}
static void record_dungeon(int cx, int ay, int cz, int depth)
{
    for (int i = 0; i < dungeon_nrec; i++)
        if (dungeons[i].ax == cx && dungeons[i].ay == ay && dungeons[i].az == cz) return;
    dungeon_count++;
    if (dungeon_nrec < 16) {
        dungeons[dungeon_nrec].ax = cx; dungeons[dungeon_nrec].ay = ay;
        dungeons[dungeon_nrec].az = cz; dungeons[dungeon_nrec].depth = depth;
        dungeon_nrec++;
    }
}
static void record_dchest(int ax, int ay, int az)
{
    for (int i = 0; i < dchest_n; i++)
        if (dchests[i].ax == ax && dchests[i].ay == ay && dchests[i].az == az) return;
    if (dchest_n < 96) {
        dchests[dchest_n].ax = ax; dchests[dchest_n].ay = ay; dchests[dchest_n].az = az;
        dchest_n++;
    }
}
static void record_spawner(int ax, int ay, int az)
{
    for (int i = 0; i < spawner_n; i++)
        if (spawners[i].ax == ax && spawners[i].ay == ay && spawners[i].az == az) return;
    if (spawner_n < 8) {
        spawners[spawner_n].ax = ax; spawners[spawner_n].ay = ay; spawners[spawner_n].az = az;
        spawner_n++;
    }
}
static void generate_dungeons(int lx0, int lx1, int lz0, int lz1, uint32_t seed, int stats)
{
    int X0 = gen_ox + lx0, X1 = gen_ox + lx1 - 1, Z0 = gen_oz + lz0, Z1 = gen_oz + lz1 - 1;
    int ca0 = dungeon_floor(X0 - 20), ca1 = dungeon_floor(X1 + 20);
    int cb0 = dungeon_floor(Z0 - 24), cb1 = dungeon_floor(Z1 + 24);
    for (int cj = cb0; cj <= cb1; cj++)
        for (int ci = ca0; ci <= ca1; ci++) {
            int cx, cz, ay;
            if (!dungeon_anchor(ci, cj, seed, &cx, &cz, &ay)) continue;
            struct colinfo c0;
            column_info(cx, cz, seed, &c0);
            int depth = c0.h - ay;
            if (depth < 9) depth = 9;
            if (depth > 16) depth = 16;
            if (cx + 16 < X0 || cx - 4 > X1 || cz - 21 > Z1 || cz + 4 + depth < Z0) continue;
            build_dungeon(cx, cz, ay, seed);
            if (stats && cx >= X0 && cx <= X1 && cz >= Z0 && cz <= Z1) {
                record_dungeon(cx, ay, cz, depth);
                /* treasure room chests first, then entry, then monster room */
                record_dchest(cx + 11, ay + 1, cz - 2);
                record_dchest(cx + 15, ay + 1, cz + 2);
                record_dchest(cx - 2, ay + 1, cz + 2);
                record_dchest(cx - 3, ay + 1, cz - 20);
                record_dchest(cx + 3, ay + 1, cz - 14);
                record_spawner(cx, ay + 1, cz - 17);
            }
        }
}

/* Generate columns [lx0,lx1) x [lz0,lz1) of the window from the seed, with
 * the trees and plants that reach into that box from trunks up to 3 blocks
 * outside it (so canopies cross the strip edges). Absolute coordinates are
 * gen_ox + lx and gen_oz + lz. stats=1 counts biomes, ores, caves and trees
 * for the first world log. */
/* lot 0.1.831: the Nether, a second dimension generated from the same seed:
 * a netherrack floor with a lava sea at NETHER_LAVA_Y, soul sand on the
 * shores, nether quartz ore in the rock, a closed netherrack ceiling with
 * glowstone clusters. Absolute coordinates and the sliding window work as
 * in the Overworld. */
#define NETHER_LAVA_Y 29
#define NETHER_CEIL_Y 51

/* lot 0.1.844: Nether fortresses. They sit on a deterministic 256x256
 * absolute grid; cell (0,0) always holds one near the origin. Each fortress
 * is built from nether bricks: a central 7x7 room (open on its four sides
 * along the corridors), four 3-wide bridges 80 blocks long with a nether
 * brick fence on both edges, a 7x7 room at the end of each bridge (3-wide
 * doorway toward the bridge, an arrow slit on the two other outer walls),
 * and 1x1 brick pillars under the bridges. The floor is at y 37..40, above
 * the lava sea and below the ceiling. Writes are clipped to the box being
 * generated, so a strip prepared for a slide gets the same fortress. */
#define FORT_CELL 256
#define FORT_ARM 40
static int fort_floor(int ci, int cj, uint32_t seed)
{
    if (ci == 0 && cj == 0) return 37;
    uint32_t hs = hash_u32((uint32_t)ci, (uint32_t)cj, 131, seed);
    return 37 + (int)((hs >> 22) & 3);
}
static int fort_anchor(int ci, int cj, uint32_t seed, int *ax, int *az, int *fy)
{
    uint32_t hs = hash_u32((uint32_t)ci, (uint32_t)cj, 137, seed);
    if (!(ci == 0 && cj == 0) && (hs & 3) == 0) return 0;   /* one cell in four */
    if (ci == 0 && cj == 0) { *ax = 96; *az = 96; }
    else {
        *ax = ci * FORT_CELL + 64 + (int)((hs >> 2) & 127);
        *az = cj * FORT_CELL + 64 + (int)((hs >> 12) & 127);
    }
    *fy = fort_floor(ci, cj, seed);
    return 1;
}
/* A 7x7 nether brick room, walls 4 high, roof at fy+5, interior air.
 * open_side: 0 = -x, 1 = +x, 2 = -z, 3 = +z, 4 = all four (central room). */
static void fort_room(int cx, int cz, int fy, int open_side)
{
    uint8_t nb = WC_B_NETHER_BRICKS;
    for (int dx = -3; dx <= 3; dx++)
        for (int dz = -3; dz <= 3; dz++) {
            int x = cx + dx, z = cz + dz;
            put_clip(x, fy, z, nb);
            int edge = dx == -3 || dx == 3 || dz == -3 || dz == 3;
            for (int y = fy + 1; y <= fy + 5; y++) {
                uint8_t b = WC_B_AIR;
                if (y == fy + 5) b = nb;
                else if (edge) {
                    int open = 0;
                    if ((open_side == 4 || open_side == 0) && dx == -3 && dz >= -1 && dz <= 1) open = 1;
                    if ((open_side == 4 || open_side == 1) && dx == 3 && dz >= -1 && dz <= 1) open = 1;
                    if ((open_side == 4 || open_side == 2) && dz == -3 && dx >= -1 && dx <= 1) open = 1;
                    if ((open_side == 4 || open_side == 3) && dz == 3 && dx >= -1 && dx <= 1) open = 1;
                    if (open && y <= fy + 3) b = WC_B_AIR;
                    else if (y == fy + 2 && ((dx == 0 && (dz == -3 || dz == 3)) ||
                                             (dz == 0 && (dx == -3 || dx == 3)))) b = WC_B_AIR;
                    else b = nb;
                }
                put_clip(x, y, z, b);
            }
        }
}
static void put_fort_pillar(int ax, int az, int fy)
{
    for (int y = fy - 1; y >= fy - 12 && y >= 1; y--) {
        int lx = ax - gen_ox, lz = az - gen_oz;
        if (lx < clip_x0 || lx >= clip_x1 || lz < clip_z0 || lz >= clip_z1) return;
        uint8_t b = world[widx(lx, y, lz)];
        if (y < fy - 1 && b != WC_B_AIR && b != WC_B_LAVA) break;   /* stops on terrain */
        put_clip(ax, y, az, WC_B_NETHER_BRICKS);
    }
}
static void build_fortress(int ax, int az, int fy)
{
    uint8_t nb = WC_B_NETHER_BRICKS, nf = WC_B_NETHER_BRICK_FENCE;
    fort_room(ax, az, fy, 4);
    /* lot 0.1.952: a chest against the wall of the central room, on the
     * floor (Minecraft nether fortress has chests in its rooms) */
    put_clip(ax + 2, fy + 1, az + 2, WC_B_CHEST);
    for (int s = -1; s <= 1; s += 2) {
        for (int d = -FORT_ARM; d <= FORT_ARM; d++) {
            if (d >= -3 && d <= 3) continue;            /* inside the central room */
            int x = ax + d, z = az + d;
            /* bridge along x at z = az, edges z = az +- 1 */
            for (int e = -1; e <= 1; e++) {
                put_clip(x, fy, az + e, nb);
                put_clip(x, fy + 1, az + e, e == 0 ? WC_B_AIR : nf);
                for (int y = fy + 2; y <= fy + 4; y++) put_clip(x, y, az + e, WC_B_AIR);
            }
            /* bridge along z at x = ax, edges x = ax +- 1 */
            for (int e = -1; e <= 1; e++) {
                put_clip(ax + e, fy, z, nb);
                put_clip(ax + e, fy + 1, z, e == 0 ? WC_B_AIR : nf);
                for (int y = fy + 2; y <= fy + 4; y++) put_clip(ax + e, y, z, WC_B_AIR);
            }
            if ((d & 7) == 0) {                          /* pillars under the bridges */
                put_fort_pillar(x, az, fy);
                put_fort_pillar(ax, z, fy);
            }
            (void)s;
        }
        /* end room of each arm: 7x7 centred 3 blocks inside the arm end */
        int end = FORT_ARM - 3;
        fort_room(ax + s * end, az, fy, s > 0 ? 0 : 1);
        fort_room(ax, az + s * end, fy, s > 0 ? 2 : 3);
        /* lot 0.1.952: one chest per end room, in a corner on the floor */
        put_clip(ax + s * end + 2, fy + 1, az + 2, WC_B_CHEST);
        put_clip(ax + 2, fy + 1, az + s * end + 2, WC_B_CHEST);
    }
}
static int fort_floor_div(int v) { return v >= 0 ? v / FORT_CELL : -((-v + FORT_CELL - 1) / FORT_CELL); }
static void record_fortress_chest(int ax, int ay, int az)
{
    if (ax < gen_ox || ax >= gen_ox + WX || az < gen_oz || az >= gen_oz + WZ) return;
    for (int i = 0; i < fchest_n; i++)
        if (fchests[i].ax == ax && fchests[i].ay == ay && fchests[i].az == az) return;
    if (fchest_n < 64) {
        fchests[fchest_n].ax = ax; fchests[fchest_n].ay = ay; fchests[fchest_n].az = az;
        fchest_n++;
    }
}
static void generate_fortresses(int lx0, int lx1, int lz0, int lz1, uint32_t seed)
{
    int X0 = gen_ox + lx0 - FORT_ARM - 4, X1 = gen_ox + lx1 + FORT_ARM + 4;
    int Z0 = gen_oz + lz0 - FORT_ARM - 4, Z1 = gen_oz + lz1 + FORT_ARM + 4;
    int ca0 = fort_floor_div(X0), ca1 = fort_floor_div(X1);
    int cb0 = fort_floor_div(Z0), cb1 = fort_floor_div(Z1);
    for (int cj = cb0; cj <= cb1; cj++)
        for (int ci = ca0; ci <= ca1; ci++) {
            int ax, az, fy;
            if (!fort_anchor(ci, cj, seed, &ax, &az, &fy)) continue;
            build_fortress(ax, az, fy);
            /* lot 0.1.952: record the fortress chests that fall in the
             * loaded window, wherever the strip being generated is */
            int end = FORT_ARM - 3;
            record_fortress_chest(ax + 2, fy + 1, az + 2);
            record_fortress_chest(ax + end + 2, fy + 1, az + 2);
            record_fortress_chest(ax - end + 2, fy + 1, az + 2);
            record_fortress_chest(ax + 2, fy + 1, az + end + 2);
            record_fortress_chest(ax + 2, fy + 1, az - end + 2);
        }
}

static void gen_nether_box(int lx0, int lx1, int lz0, int lz1, uint32_t seed)
{
    for (int lz = lz0; lz < lz1; lz++) {
        for (int lx = lx0; lx < lx1; lx++) {
            int x = gen_ox + lx, z = gen_oz + lz;
            biome_map[lz * WX + lx] = (uint8_t)WC_BIOME_PLAINS;
            door_dir[lz * WX + lx] = 0;
            for (int y = 0; y < WY; y++) {
                world[widx(lx, y, lz)] = WC_B_AIR;
                flow_lvl[widx(lx, y, lz)] = 0;
            }
            int h = 25 + noise2(x * 2, z * 2, 40, seed + 301) / 3
                      + noise2(x * 3, z * 3, 18, seed + 307) / 4;
            int ceil = NETHER_CEIL_Y + noise2(x * 2, z * 2, 32, seed + 311) / 5;
            if (h < NETHER_LAVA_Y - 3) h = NETHER_LAVA_Y - 3;
            if (h > NETHER_CEIL_Y - 10) h = NETHER_CEIL_Y - 10;
            if (ceil < h + 8) ceil = h + 8;
            if (ceil > WY - 6) ceil = WY - 6;
            world[widx(lx, 0, lz)] = WC_B_BEDROCK;
            for (int y = 1; y <= h; y++) {
                uint8_t b = WC_B_NETHERRACK;
                uint32_t r = hash_u32((uint32_t)x, (uint32_t)z, (uint32_t)(y * 7 + 3), seed);
                if (y < 42 && (r & 255) < 6) b = WC_B_NETHER_QUARTZ_ORE;
                world[widx(lx, y, lz)] = b;
            }
            if (h <= NETHER_LAVA_Y + 1 &&
                (hash_u32((uint32_t)x, (uint32_t)z, 41, seed) & 3) == 0)
                world[widx(lx, h, lz)] = WC_B_SOUL_SAND;
            for (int y = h + 1; y <= NETHER_LAVA_Y && y < WY; y++)
                world[widx(lx, y, lz)] = WC_B_LAVA;
            /* lot 0.1.897: nether wart grows on soul sand in the Nether
             * (one soul sand column in 32 carries the plant above it). It is
             * placed after the lava fill so the plant is not overwritten. */
            if (world[widx(lx, h, lz)] == WC_B_SOUL_SAND && h + 1 < WY &&
                (hash_u32((uint32_t)x, (uint32_t)z, 61, seed) & 31) == 0)
                world[widx(lx, h + 1, lz)] = WC_B_NETHER_WART;
            for (int y = ceil; y < WY - 1; y++)
                world[widx(lx, y, lz)] = WC_B_NETHERRACK;
            uint32_t rg = hash_u32((uint32_t)x, (uint32_t)z, 53, seed);
            if ((rg & 63) == 0) {
                for (int y = ceil; y < ceil + 2 && y < WY - 2; y++) {
                    if (lx >= lx0 && lx < lx1) world[widx(lx, y, lz)] = WC_B_GLOWSTONE;
                    if ((rg & 7) == 0 && lx + 1 < lx1) world[widx(lx + 1, y, lz)] = WC_B_GLOWSTONE;
                }
            }
        }
    }
    clip_x0 = lx0; clip_x1 = lx1; clip_z0 = lz0; clip_z1 = lz1;
    generate_fortresses(lx0, lx1, lz0, lz1, seed);
    clip_x0 = 0; clip_x1 = WX; clip_z0 = 0; clip_z1 = WZ;
}

static void gen_box(int lx0, int lx1, int lz0, int lz1, uint32_t seed, int stats)
{
    gen_dim = dim;
    if (gen_dim) { gen_nether_box(lx0, lx1, lz0, lz1, seed); return; }
    for (int lz = lz0; lz < lz1; lz++) {
        for (int lx = lx0; lx < lx1; lx++) {
            int x = gen_ox + lx, z = gen_oz + lz;
            struct colinfo ci;
            column_info(x, z, seed, &ci);
            int h = ci.h, biome = ci.biome;
            const struct wc_biome_info *bi = &wc_biomes[biome];
            biome_map[lz * WX + lx] = (uint8_t)biome;
            door_dir[lz * WX + lx] = 0;
            if (stats) biome_counts[biome]++;
            for (int y = 0; y < WY; y++) {
                world[widx(lx, y, lz)] = WC_B_AIR;
                flow_lvl[widx(lx, y, lz)] = 0;
            }
            for (int y = 0; y <= h; y++) {
                uint8_t b;
                if (y == 0) b = WC_B_BEDROCK;
                else if (y < h - bi->filler_depth) b = WC_B_STONE;
                else if (y < h) b = (uint8_t)bi->filler;
                else b = (uint8_t)bi->surface;
                world[widx(lx, y, lz)] = b;
            }
            /* caves from two crossing tunnel noise fields and a deep cavern
             * field; lava lakes below Y 7, closed roof, see wincraft_caves.h */
            for (int y = 2; y <= h - 2; y++) {
                int ch = noise3(x, y, z, 12, seed + 99);
                int t1 = noise3(x, y, z, 26, seed + 123);
                int t2 = (wc_cave_abs(t1) < 8) ? noise3(x, y, z, 26, seed + 157) : 100;
                int cv = wc_cave_carve(ch, t1, t2, y, h);
                if (cv == WC_CAVE_NONE) continue;
                if (cv == WC_CAVE_LAVA) {
                    world[widx(lx, y, lz)] = WC_B_LAVA;
                    if (stats) cave_lava_count++;
                } else {
                    world[widx(lx, y, lz)] = WC_B_AIR;
                    if (stats) cave_air_count++;
                }
            }
            for (int y = 1; y < h - 4 && y < 40; y++) {
                if (world[widx(lx, y, lz)] != WC_B_STONE) continue;
                int ob = wc_ore_at(x, y, z, seed + 5);
                if (!ob) continue;
                world[widx(lx, y, lz)] = (uint8_t)ob;
                if (stats)
                    for (int k = 0; k < WC_ORE_KINDS; k++)
                        if (wc_ores[k].block == ob) ore_counts[k]++;
            }
            if (h > SEA_LEVEL + 2) {
                int rd = ravine_depth(x, z, seed);
                if (rd > 0) {
                    if (rd > h - 1) rd = h - 1;
                    for (int y = h; y >= h - rd && y > 0; y--)
                        world[widx(lx, y, lz)] = WC_B_AIR;
                    ravine_count++;
                }
            }
            if (biome == WC_BIOME_MOUNTAINS && h >= SEA_LEVEL + WC_BIOME_MOUNTAIN_CAP)
                world[widx(lx, h, lz)] = WC_B_SNOW;    /* snow cap of the peaks */
            if (h < SEA_LEVEL) {
                for (int y = h + 1; y <= SEA_LEVEL; y++)
                    world[widx(lx, y, lz)] = WC_B_WATER;
                if (ci.climate == WC_BIOME_SNOW)
                    world[widx(lx, SEA_LEVEL, lz)] = WC_B_ICE;
                if (world[widx(lx, h, lz)] == WC_B_SAND &&
                    (hash_u32((uint32_t)x, (uint32_t)z, 3, seed) & 7) == 0)
                    world[widx(lx, h, lz)] = WC_B_GRAVEL;
            }
        }
    }
    /* trees and plants on the absolute grid (X = 4 mod 3), trunks up to 3
     * blocks outside the box included; writes are clipped to the box */
    clip_x0 = lx0; clip_x1 = lx1; clip_z0 = lz0; clip_z1 = lz1;
    int X0 = gen_ox + lx0 - 3, X1 = gen_ox + lx1 + 3;
    int Z0 = gen_oz + lz0 - 3, Z1 = gen_oz + lz1 + 3;
    int sx = X0 + (((4 - X0) % 3) + 3) % 3;
    int sz = Z0 + (((4 - Z0) % 3) + 3) % 3;
    for (int Z = sz; Z < Z1; Z += 3) {
        for (int X = sx; X < X1; X += 3) {
            struct colinfo ci;
            column_info(X, Z, seed, &ci);
            int biome = ci.biome, top = ci.h;
            const struct wc_biome_info *bi = &wc_biomes[biome];
            uint32_t r = hash_u32((uint32_t)X, (uint32_t)Z, 11, seed);
            uint8_t tb = (uint8_t)bi->surface;
            if (top < SEA_LEVEL && tb == WC_B_SAND &&
                (hash_u32((uint32_t)X, (uint32_t)Z, 3, seed) & 7) == 0)
                tb = WC_B_GRAVEL;
            int can_tree = (biome == WC_BIOME_PLAINS || biome == WC_BIOME_FOREST ||
                            biome == WC_BIOME_SNOW || biome == WC_BIOME_DESERT) &&
                           !near_village(X, Z, seed);
            int lx = X - gen_ox, lz = Z - gen_oz;
            int in_box = lx >= lx0 && lx < lx1 && lz >= lz0 && lz < lz1;
            if (can_tree && (int)(r % 100) < bi->tree_pct && tb == bi->surface &&
                top > SEA_LEVEL + 1 && top < WY - 12) {
                int dx = X - world_ox, dz = Z - world_oz;
                if (dx * dx + dz * dz > 25) {
                    int wood = wc_wood_for_biome(biome, (int)((r >> 20) & 127));
                    put_tree(X, top, Z, seed, wood);
                    if (stats && in_box) tree_counts[wood]++;
                }
            } else if (in_box && tb == WC_B_GRASS && (int)((r >> 8) % 100) < bi->plant_pct) {
                uint8_t p = (int)((r >> 16) % 100) < bi->flower_pct
                                ? WC_B_FLOWER : WC_B_TALL_GRASS;
                if (top + 1 < WY && world[widx(lx, top + 1, lz)] == WC_B_AIR)
                    world[widx(lx, top + 1, lz)] = p;
            } else if (in_box && tb == WC_B_SAND && (int)((r >> 8) % 100) < bi->cactus_pct &&
                       top > SEA_LEVEL) {
                int ch = 2 + (int)((r >> 20) & 1);
                for (int i = 1; i <= ch && top + i < WY; i++)
                    if (world[widx(lx, top + i, lz)] == WC_B_AIR)
                        world[widx(lx, top + i, lz)] = WC_B_CACTUS;
            }
        }
    }
    clip_x0 = 0; clip_x1 = WX; clip_z0 = 0; clip_z1 = WZ;
    /* villages are placed after the terrain and the trees so a house clears
     * everything inside its footprint */
    clip_x0 = lx0; clip_x1 = lx1; clip_z0 = lz0; clip_z1 = lz1;
    generate_villages(lx0, lx1, lz0, lz1, seed, stats);
    generate_dungeons(lx0, lx1, lz0, lz1, seed, stats);
    clip_x0 = 0; clip_x1 = WX; clip_z0 = 0; clip_z1 = WZ;
}

static void gen_world(uint32_t seed)
{
    memset(world, 0, sizeof world);
    memset(flow_lvl, 0, sizeof flow_lvl);
    memset(door_dir, 0, sizeof door_dir);
    memset(biome_counts, 0, sizeof biome_counts);
    memset(ore_counts, 0, sizeof ore_counts);
    cave_air_count = 0; cave_lava_count = 0;
    memset(tree_counts, 0, sizeof tree_counts);
    ravine_count = 0;
    village_count = 0; village_nrec = 0; vchest_n = 0; fchest_n = 0;
    dungeon_count = 0; dungeon_nrec = 0; dchest_n = 0; spawner_n = 0; village_path_cells = 0;
    gen_ox = org_x; gen_oz = org_z;
    gen_dim = dim;
    gen_box(0, WX, 0, WZ, seed, 1);
    if (!gen_dim && !village_count) force_village(seed);
    flow_acc_w = flow_acc_l = 0;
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

/* Serial evidence of the ravines of a generated world (lot 0.1.707). */
static void log_ravines(void)
{
    serial_write("wincraft: ravines count=");
    serial_write_dec((uint64_t)ravine_count);
    serial_write("\n");
}

/* Serial evidence of the biome map: one count per biome of the world. */
/* Serial evidence of the generated villages of the current window. */
static void log_structures(void)
{
    serial_write("wincraft: structures village count=");
    serial_write_dec((uint64_t)village_count);
    serial_write("\n");
    for (int i = 0; i < village_nrec; i++) {
        serial_write("wincraft: structure village x=");
        serial_write_int(villages[i].ax - org_x);
        serial_write(" y=");
        serial_write_int(villages[i].ay);
        serial_write(" z=");
        serial_write_int(villages[i].az - org_z);
        serial_write(" org x=" );
        serial_write_int(org_x);
        serial_write(" z=");
        serial_write_int(org_z);
        serial_write("\n");
    }
    for (int i = 0; i < vchest_n; i++) {
        serial_write("wincraft: village chest x=");
        serial_write_int(vchests[i].ax - org_x);
        serial_write(" y=");
        serial_write_int(vchests[i].ay);
        serial_write(" z=");
        serial_write_int(vchests[i].az - org_z);
        serial_write("\n");
    }
    serial_write("wincraft: structures paths count=");
    serial_write_dec((uint64_t)village_path_cells);
    serial_write("\n");
    serial_write("wincraft: structures dungeon count=");
    serial_write_dec((uint64_t)dungeon_count);
    serial_write("\n");
    for (int i = 0; i < dungeon_nrec; i++) {
        serial_write("wincraft: structure dungeon x=");
        serial_write_int(dungeons[i].ax - org_x);
        serial_write(" y=");
        serial_write_int(dungeons[i].ay);
        serial_write(" z=");
        serial_write_int(dungeons[i].az - org_z);
        serial_write(" rooms=");
        serial_write_dec((uint64_t)DUNGEON_ROOMS);
        serial_write(" corridors=");
        serial_write_dec((uint64_t)DUNGEON_CORRIDORS);
        serial_write(" doors=");
        serial_write_dec((uint64_t)DUNGEON_DOORS);
        serial_write(" depth=");
        serial_write_dec((uint64_t)dungeons[i].depth);
        serial_write("\n");
    }
    for (int i = 0; i < spawner_n; i++) {
        serial_write("wincraft: dungeon spawner x=");
        serial_write_int(spawners[i].ax - org_x);
        serial_write(" y=");
        serial_write_int(spawners[i].ay);
        serial_write(" z=");
        serial_write_int(spawners[i].az - org_z);
        serial_write("\n");
    }
    for (int i = 0; i < dchest_n; i++) {
        serial_write("wincraft: dungeon chest x=");
        serial_write_int(dchests[i].ax - org_x);
        serial_write(" y=");
        serial_write_int(dchests[i].ay);
        serial_write(" z=");
        serial_write_int(dchests[i].az - org_z);
        serial_write("\n");
    }
}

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

/* Edits are kept in absolute world coordinates so they follow the sliding
 * window and are re-applied wherever a strip is generated again; door holds
 * the door facing of the column at edit time. */
struct editrec { int32_t x, z; int16_t y; uint8_t b; uint8_t door; uint8_t lvl; };
/* Lot 0.1.855 : 4096 edits per dimension (was 2048) so a long survival
 * session does not drop blocks when the list is full; the save buffer below
 * holds two full lists plus the UI blob and the ground items. */
#define MAX_EDITS 4096
static struct editrec edits[MAX_EDITS];
static int edit_count;
/* lot 0.1.831: the Nether has its own edit list so the Overworld edits stay
 * untouched when the portal swaps the dimension */
static struct editrec edits_n[MAX_EDITS];
static struct editrec *edits_of_dim(void) { return dim ? edits_n : edits; }
static int *ecount_of_dim(void) { return dim ? &edit_count_n : &edit_count; }
static uint32_t world_seed = 12345;

static void record_edit(int x, int y, int z, uint8_t b)
{
    if (x >= 0 && x < WX && y >= 0 && y < WY && z >= 0 && z < WZ)
        flow_lvl[widx(x, y, z)] = 0;
    int ax = org_x + x, az = org_z + z;
    uint8_t dd = 0;
    if (x >= 0 && x < WX && z >= 0 && z < WZ) dd = door_dir[x + z * WX] & 3;
    struct editrec *ed = edits_of_dim();
    int *ec = ecount_of_dim();
    for (int i = 0; i < *ec; i++)
        if (ed[i].x == ax && ed[i].y == y && ed[i].z == az) {
            ed[i].b = b; ed[i].door = dd; ed[i].lvl = 0; return;
        }
    if (*ec >= MAX_EDITS) {
        static int full_logged;
        if (!full_logged) { full_logged = 1; wincraft_log("edits full"); }
        return;
    }
    ed[*ec].x = ax; ed[*ec].y = (int16_t)y;
    ed[*ec].z = az; ed[*ec].b = b; ed[*ec].door = dd;
    ed[*ec].lvl = 0;
    (*ec)++;
}

/* Flow level of a cell that is already an edit (water 0..2, lava 0..1): the
 * level is saved with the world so a flowing cell stays a flowing cell when
 * the world is loaded again, and does not turn into a source. */
static void edit_set_level(int x, int y, int z, int lv)
{
    int ax = org_x + x, az = org_z + z;
    struct editrec *ed = edits_of_dim();
    int ec = *ecount_of_dim();
    for (int i = 0; i < ec; i++)
        if (ed[i].x == ax && ed[i].y == y && ed[i].z == az) { ed[i].lvl = (uint8_t)lv; return; }
}

/* ---- block light (step 14) --------------------------------------------- */
/* sky_light: light from the open sky, 15 straight from the sky and -1 per
 * block sideways/up, 15 straight down through open air (Minecraft rule).
 * block_light: light of torches (14) and lava (15), -1 per block.
 * Both propagate by breadth-first search inside the rebuilt box and stop
 * at opaque blocks (rays sample the cell in front of the face they hit). */
static uint8_t *sky_light;
static uint8_t *block_light;
static uint16_t sky_top[WX * WZ];
static fix day_light;            /* 0..255 in Q16 (set by compute_sky) */
#define LIGHT_MAX_TOP 15
#define LQ_SIZE (1 << 19)
static int32_t *light_q;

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
    /* lot 0.1.886: sky light and block light add up instead of competing
     * (Minecraft rule): sky light is the cool daylight/moonlight term, block
     * light adds its own warm torch/lava colour on top, both clamped. */
    int s = (sky * dayl) / LIGHT_MAX_TOP;
    if (s > 240) s = 240;
    /* lot 0.1.934: the sky term is cool (blue slightly above red), the block
     * term is warm amber (torch/lava). Channels are kept up to 383 instead
     * of being clamped to 255 one by one, so a bright sky plus a torch keeps
     * its hue (the face brightness clamps later); the caller turns this into
     * a per-face RGB colour factor. */
    int sr = (s * 236) >> 8, sg = (s * 244) >> 8, sb = s;
    int br = blk * 18, bg = blk * 15, bb = blk * 9;
    int r = sr + br, g = sg + bg, b = sb + bb;
    if (r < 6) r = 6;
    if (g < 6) g = 6;
    if (b < 8) b = 8;
    if (r > 383) r = 383;
    if (g > 383) g = 383;
    if (b > 383) b = 383;
    *lr = r; *lg = g; *lb = b;
}

/* ---- textures (baked from the CC0 packs, see wctex_data.h) ------------- */
#define TEX_SIZE 16                    /* block tiles, water and lava: 16x16 like Minecraft */
#define TEX_TEXELS (TEX_SIZE * TEX_SIZE)
static uint32_t tex_atlas[TEX_COUNT][TEX_TEXELS];
static uint32_t torch_anim[4][256];    /* torch sprite 16x16, 4 flame frames (0 = transparent) */
static uint32_t rt_torch_tex[2][256];  /* redstone torch sprite 16x16: 0 lit, 1 unlit */
static uint32_t water_anim[8][TEX_TEXELS];    /* water tiles, 8 scrolling frames */
static uint32_t lava_anim[8][TEX_TEXELS];     /* lava tiles, 8 flowing frames */
static uint32_t item_tex[WC_ITEM_COUNT - WC_BLOCK_COUNT][256];     /* 16x16 item icons, 0 = transparent */
/* lot 0.1.883: bow pulling stages shown in the hand (CC0 Rosources art) */
static uint32_t extra_tex[3][256];
static uint32_t title_bg[256 * 256];
/* Title panorama: the four side faces of the Rosources panorama, joined into
 * a 1024x256 RGB565 strip by tools/assets/mkwcpano.py (wcpano_data.h). */
#include "wcpano_data.h"
#define PANO_W WCPANO_W
#define PANO_H WCPANO_H

/* Textures: 16x16 tiles from the Rosources texture pack (CC0 1.0, see
 * resources/games/wincraft/NOTICE.md), baked into wctex_data.h by
 * tools/assets/mkwctex.py. A texel is 0xRRGGBB, 0 = transparent. Water,
 * lava and the torch use the pack's frames; the dark title-screen backdrop
 * still tiles the pack's dirt. Mob sprites and the hand come from
 * wcmob_data.h, clouds, sun, moon, stars and the sky gradient from
 * wcenv_data.h, the title panorama from wcpano_data.h (tools/assets/
 * mkwcmobs.py, mkwcenv.py and mkwcpano.py). */
#include "wctex_data.h"
#include "wcenv_data.h"
#include "wcsel_data.h"
typedef char wc_tex_count_check[(WCTEX_TILE_COUNT == T_BAKED_END) ? 1 : -1];
typedef char wc_item_count_check[(WCTEX_ITEM_COUNT == WC_I_DIAMOND_BOOTS - WC_I_STICK + 1 &&
                                  WC_I_NETHER_WART == WC_I_DIAMOND_BOOTS + 1 &&
                                  WC_I_GLASS_BOTTLE == WC_I_NETHER_WART + 1 &&
                                  WC_I_EMERALD == WC_I_REDSTONE_DUST + 1 &&
                                  WC_I_APPLE == WC_I_EMERALD + 1 &&
                                  WC_I_CARROT == WC_I_APPLE + 1 &&
                                  WC_I_POTATO == WC_I_CARROT + 1 &&
                                  WC_I_ROTTEN_FLESH == WC_I_POTATO + 1 &&
                                  WC_I_BONE == WC_I_ROTTEN_FLESH + 1 &&
                                  WC_I_GUNPOWDER == WC_I_BONE + 1 &&
                                  WC_I_GOLD_HELMET == WC_I_GUNPOWDER + 1 &&
                                  WC_I_GOLD_BOOTS == WC_I_GOLD_HELMET + 3 &&
                                  WC_I_GOLD_BOOTS + 1 == WC_ITEM_COUNT &&
                                  WC_ITEM_COUNT - WC_BLOCK_COUNT == 91) ? 1 : -1];
static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

/* Mip chain of every 16x16 tile: level 1 is 8x8, level 2 4x4, level 3 2x2
 * and level 4 a single averaged texel, each texel the average of the 2x2
 * texels above it. Built once with the atlas, and rebuilt for water and lava
 * when their animation frame changes; the rasterizer picks the levels from
 * the screen-space texel footprint, filters bilinearly inside each level and
 * blends the two neighbouring levels (trilinear, see raster_tri). */
static uint32_t tex_m1[TEX_COUNT][TEX_TEXELS / 4];
static uint32_t tex_m2[TEX_COUNT][TEX_TEXELS / 16];
static uint32_t tex_m3[TEX_COUNT][TEX_TEXELS / 64];
static uint32_t tex_m4[TEX_COUNT][TEX_TEXELS / 256];
static uint32_t tex_avg2(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    int r = (((int)((a >> 16) & 255) + (int)((b >> 16) & 255) +
              (int)((c >> 16) & 255) + (int)((d >> 16) & 255)) >> 2);
    int g = (((int)((a >> 8) & 255) + (int)((b >> 8) & 255) +
              (int)((c >> 8) & 255) + (int)((d >> 8) & 255)) >> 2);
    int bl = (((int)(a & 255) + (int)(b & 255) +
               (int)(c & 255) + (int)(d & 255)) >> 2);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}
static void tex_half(const uint32_t *src, uint32_t *dst, int n)
{
    /* n = width of the source level; the destination is (n/2) x (n/2) */
    int h = n >> 1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < h; x++)
            dst[y * h + x] = tex_avg2(src[(y * 2) * n + x * 2], src[(y * 2) * n + x * 2 + 1],
                                      src[(y * 2 + 1) * n + x * 2], src[(y * 2 + 1) * n + x * 2 + 1]);
}
static void tex_mip_build(int t)
{
    tex_half(tex_atlas[t], tex_m1[t], 16);
    tex_half(tex_m1[t], tex_m2[t], 8);
    tex_half(tex_m2[t], tex_m3[t], 4);
    tex_half(tex_m3[t], tex_m4[t], 2);
}
static void tex_mips_build(void)
{
    for (int t = 0; t < TEX_COUNT; t++) tex_mip_build(t);
}

/* Anti-aliasing: aa_mode 0 = auto (2x SSAA, automatic fallback to the edge
 * filter when frames are slower than 4.5 fps), 1 = edge filter (FXAA-like),
 * 2 = 2x SSAA. aa_ssaa is the mode the renderer uses right now. */
static int aa_mode, aa_forced, aa_ssaa = 1, aa_probe, aa_slow, aa_half, aa_ssf = 2;
/* texture filter tier: SSAA 2x gets the full trilinear + 4x anisotropic
 * filter, the edge-filter path gets the fast tier (see wincraft_draw.inc) */
static void tex_log(int ssaa)
{
    serial_write(ssaa ? "wincraft: render tex 16x16 bilinear mips 5 trilinear aniso 4x\n"
                      : "wincraft: render tex 16x16 bilinear mips 5 fast trilinear\n");
}
static void aa_log(int ssaa)
{
    if (!ssaa) serial_write("wincraft: render aa fxaa aniso on\n");
    else if (aa_ssf >= 3) serial_write("wincraft: render aa ssaa3x aniso on\n");
    else serial_write("wincraft: render aa ssaa2x aniso on\n");
}
/* Lot 0.1.707: announce the on-screen lighting and colour pipeline. */
static void render_log(void)
{
    serial_write("wincraft: render lighting sun directional shadow blocks+mobs\n");
    serial_write("wincraft: render sky gradient fog distance\n");
    serial_write("wincraft: render water translucide reflect\n");
    serial_write("wincraft: render glass translucide cutout\n");
    serial_write("wincraft: render tonemap filmic saturate\n");
    serial_write("wincraft: render soft shadows 4tap\n");
    serial_write("wincraft: render fog distance height\n");
    serial_write("wincraft: render water glass edges foam frame\n");
    serial_write("wincraft: render particles smoke fire rain\n");
    /* 0.1.851: render quality lot (textures nettes, ciel nuages, brume) */
    serial_write("wincraft: render tex sharp 2x nearest mips 5\n");
    serial_write("wincraft: render sky smooth 128x96 bilinear clouds drifting\n");
    serial_write("wincraft: render fog smoothstep height horizon\n");
    /* 0.1.859: suite du rendu (eau/lave qui defilent, ombres douces, ciel du Nether) */
    serial_write("wincraft: render liquid scroll water 13tex/s lava 7tex/s frames 8\n");
    serial_write("wincraft: render shadow penumbra 4ray distance soft mob blob\n");
    serial_write("wincraft: render nether sky crimson haze smoke embers\n");
    serial_write("wincraft: render sky separable expand bilinear rows\n");
    serial_write("wincraft: render ssaa tier bilinear mip single-tap\n");
    /* 0.1.886: fidelity lot (smooth light, distance fog, texture sharpness) */
    serial_write("wincraft: render light smooth corners sky+block ao4\n");
    serial_write("wincraft: render tex ssaa bilinear mip0 sharp\n");
    serial_write("wincraft: render fog distance 64pct horizon\n");
    serial_write("wincraft: render light color face sky cool block warm\n");
    serial_write("wincraft: render prof sky clear blocks liquid entities resolve ticks10ms\n");
}

/* Derived tile: the CC0 baked tile `src` with its channels scaled by
 * r, g, b (256 = unchanged), clamped. Used for the planks and doors of the
 * other woods and for the bed blanket. */
static void tex_tint(int dst, int src, int r, int g, int b)
{
    for (int i = 0; i < TEX_TEXELS; i++) {
        uint32_t c = tex_atlas[src][i];
        int cr = (int)((c >> 16) & 255), cg = (int)((c >> 8) & 255), cb = (int)(c & 255);
        cr = clamp255(cr * r >> 8); cg = clamp255(cg * g >> 8); cb = clamp255(cb * b >> 8);
        tex_atlas[dst][i] = (c == 0) ? 0 : (((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb);
    }
}
static void gen_textures(void)
{
    for (int t = 0; t < T_BAKED_END; t++)
        for (int i = 0; i < TEX_TEXELS; i++) tex_atlas[t][i] = wctex_tiles[t][i];
    for (int f = 0; f < 8; f++)
        for (int i = 0; i < TEX_TEXELS; i++) {
            water_anim[f][i] = wctex_water[f][i];
            lava_anim[f][i] = wctex_lava[f][i];
        }
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < 256; i++) torch_anim[f][i] = wctex_torch[i];
    for (int i = 0; i < TEX_TEXELS; i++) {
        tex_atlas[T_WATER][i] = water_anim[0][i];
        tex_atlas[T_LAVA][i] = lava_anim[0][i];
    }
    for (int i = 0; i < 256; i++) tex_atlas[T_TORCH][i] = torch_anim[0][i];
    for (int it = 0; it < WC_ITEM_COUNT - WC_BLOCK_COUNT; it++)
        for (int i = 0; i < 256; i++)
            item_tex[it][i] = it < WCTEX_ITEM_COUNT ? wctex_items[it][i] : 0;
    for (int f = 0; f < 3; f++)
        for (int i = 0; i < 256; i++)
            extra_tex[f][i] = f < WCTEX_EXTRA_COUNT ? wctex_extra[f][i] : 0;
    /* lot 0.1.877: item textures of buckets, flint, quartz, bow, arrow,
     * string and feather come straight from the CC0 Rosources pack, like
     * every other icon (no icon drawn by program any more). */
    /* lot 0.1.810: farmland (dark tilled dirt) and the four wheat stages
     * tinted from the CC0 dirt and tall grass tiles: young green to ripe
     * golden. No new artwork, only colour shifts of existing CC0 tiles. */
    for (int i = 0; i < TEX_TEXELS; i++) {
        uint32_t c = tex_atlas[T_DIRT][i];
        int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
        tex_atlas[T_FARMLAND][i] = ((uint32_t)clamp255(r * 150 >> 8) << 16) |
                                   ((uint32_t)clamp255(g * 120 >> 8) << 8) |
                                   (uint32_t)clamp255(b * 95 >> 8);
    }
    /* lot 0.1.818: obsidian = dark purple-violet tint of the CC0 cobble tile */
    tex_tint(T_OBSIDIAN, T_COBBLE, 62, 48, 96);
    /* lot 0.1.831: Nether tiles tinted from CC0 baked tiles: netherrack from
     * dirt (red-brown), soul sand from sand (brown), glowstone from glass
     * (warm yellow), quartz ore from iron ore (pale) and the portal from the
     * water tile (violet swirl). */
    tex_tint(T_NETHERRACK, T_DIRT, 235, 105, 95);
    tex_tint(T_SOUL_SAND, T_SAND, 165, 125, 90);
    tex_tint(T_GLOWSTONE, T_GLASS, 330, 270, 130);
    tex_tint(T_QUARTZ_ORE, T_IRON_ORE, 285, 275, 250);
    tex_tint(T_NETHER_PORTAL, T_WATER, 190, 70, 235);
    /* lot 0.1.844: Nether fortress tiles, colour shifts of the CC0 brick
     * and planks tiles (dark maroon bricks), no new artwork */
    tex_tint(T_NETHER_BRICKS, T_BRICK, 150, 105, 105);
    tex_tint(T_NETHER_FENCE, T_PLANKS, 150, 105, 105);
    /* lot 0.1.893: lapis ore (blue shift of the CC0 iron ore tile) and the
     * nether wart crop (dark crimson shift of the tall grass tile); the wart
     * item icon is the same CC0-derived tile. No new artwork. */
    tex_tint(T_LAPIS_ORE, T_IRON_ORE, 80, 120, 320);
    tex_tint(T_NETHER_WART, T_TALL_GRASS, 300, 80, 110);
    for (int i = 0; i < 256; i++)
        item_tex[WC_I_NETHER_WART - WC_BLOCK_COUNT][i] = tex_atlas[T_NETHER_WART][i];
    /* lot 0.1.944: brewing stand (pale stone shift of the CC0 cobble tile)
     * and the potion icon set. The bottle, sugar, ghast tear and redstone
     * dust sprites are small procedural 16x16 icons written straight into
     * item_tex, like the lever and redstone torch sprites above; no new
     * artwork is added. */
    tex_tint(T_BREWING_STAND, T_COBBLE, 250, 248, 245);
    /* lot 0.1.962: monster spawner cage: dark blue-black iron tint of the
     * CC0 iron door tile with a lighter bar grid drawn over it, and the
     * gold armor icons: warm gold tint of the CC0 iron armor icons. No new
     * artwork is added. */
    tex_tint(T_SPAWNER, T_COBBLE, 48, 62, 96);
    for (int yy = 0; yy < 16; yy++)
        for (int xx = 0; xx < 16; xx++) {
            if ((xx & 3) == 1 || yy == 1 || yy == 7 || yy == 14) {
                uint32_t c = tex_atlas[T_SPAWNER][yy * 16 + xx];
                if (!c) continue;
                int cr = (int)((c >> 16) & 255), cg = (int)((c >> 8) & 255), cb = (int)(c & 255);
                tex_atlas[T_SPAWNER][yy * 16 + xx] = ((uint32_t)clamp255(cr * 170 / 100 + 20) << 16) |
                                                      ((uint32_t)clamp255(cg * 170 / 100 + 26) << 8) |
                                                      (uint32_t)clamp255(cb * 170 / 100 + 34);
            }
        }
    {
        static const int gold_src[4] = { WC_I_IRON_HELMET, WC_I_IRON_CHESTPLATE,
                                         WC_I_IRON_LEGGINGS, WC_I_IRON_BOOTS };
        static const int gold_dst[4] = { WC_I_GOLD_HELMET, WC_I_GOLD_CHESTPLATE,
                                         WC_I_GOLD_LEGGINGS, WC_I_GOLD_BOOTS };
        for (int g = 0; g < 4; g++) {
            const uint32_t *s = item_tex[gold_src[g] - WC_BLOCK_COUNT];
            uint32_t *d = item_tex[gold_dst[g] - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) {
                uint32_t c = s[i];
                if (!c) { d[i] = 0; continue; }
                int r = (int)((c >> 16) & 255), gg = (int)((c >> 8) & 255), b = (int)(c & 255);
                int l = (r * 77 + gg * 150 + b * 29) >> 8;
                d[i] = ((uint32_t)clamp255(l * 250 / 128) << 16) |
                       ((uint32_t)clamp255(l * 196 / 128) << 8) |
                       (uint32_t)clamp255(l * 64 / 128);
            }
        }
    }
    {
        static const uint32_t liquid[6] = { 0x000000, 0x3A6CE0, 0x8A4AC8, 0xE84A6A, 0x9A3030, 0x30B8E8 };
        static const int potion_item[6] = { WC_I_GLASS_BOTTLE, WC_I_POTION_WATER,
            WC_I_POTION_AWKWARD, WC_I_POTION_HEALING, WC_I_POTION_STRENGTH, WC_I_POTION_SPEED };
        for (int k = 0; k < 6; k++) {
            uint32_t *d = item_tex[potion_item[k] - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 1; y < 5; y++) for (int x = 6; x < 10; x++) d[y * 16 + x] = 0xC8DCE8;
            for (int x = 5; x < 11; x++) { d[5 * 16 + x] = 0xC8DCE8; d[6 * 16 + x] = 0xC8DCE8; }
            for (int y = 7; y < 15; y++) { d[y * 16 + 4] = 0xC8DCE8; d[y * 16 + 11] = 0xC8DCE8; }
            for (int x = 5; x < 11; x++) d[14 * 16 + x] = 0xC8DCE8;
            for (int y = 8; y < 14; y++) for (int x = 5; x < 11; x++)
                d[y * 16 + x] = liquid[k] ? liquid[k] : 0xE8F4FA;
            if (liquid[k]) for (int y = 9; y < 12; y++) d[y * 16 + 6] = 0xFFF0F0;
            if (potion_item[k] != WC_I_GLASS_BOTTLE && k > 0) d[7 * 16 + 8] = 0xFFD840;
        }
        static const int long_item[2] = { WC_I_POTION_STRENGTH_LONG, WC_I_POTION_SPEED_LONG };
        static const int src_item[2] = { WC_I_POTION_STRENGTH, WC_I_POTION_SPEED };
        for (int k = 0; k < 2; k++) {
            uint32_t *d = item_tex[long_item[k] - WC_BLOCK_COUNT];
            const uint32_t *q = item_tex[src_item[k] - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = q[i];
            d[2 * 16 + 7] = 0xFFD840; d[2 * 16 + 8] = 0xFFD840;
        }
        {
            uint32_t *d = item_tex[WC_I_SUGAR - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 8; y < 15; y++) for (int x = 4 + (14 - y) / 2; x < 12 - (14 - y) / 2; x++)
                d[y * 16 + x] = (y == 14 || x == 4 + (14 - y) / 2 || x == 11 - (14 - y) / 2) ? 0xC8C8D0 : 0xF8F8FF;
        }
        {
            uint32_t *d = item_tex[WC_I_GHAST_TEAR - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 2; y < 15; y++) {
                int w = y < 5 ? 1 : (y < 8 ? 3 : 4 - (y - 8) / 3);
                if (w < 1) w = 1;
                for (int x = 8 - w; x < 8 + w; x++)
                    d[y * 16 + x] = (x == 8 - w || x == 7 + w || y == 2 || y == 14) ? 0xB8D8D0 : 0xF4FFF8;
            }
        }
        {
            uint32_t *d = item_tex[WC_I_REDSTONE_DUST - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 9; y < 15; y++) for (int x = 3 + (14 - y); x < 12 - (14 - y) / 2; x++)
                d[y * 16 + x] = (y == 14 || x == 3 + (14 - y)) ? 0x901010 : 0xE02820;
        }
        {
            /* lot 0.1.948: emerald, a green gem with a light edge and a
             * bright highlight (procedural 16x16 sprite, like the bottle
             * icons) */
            uint32_t *d = item_tex[WC_I_EMERALD - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            static const int8_t gem_x0[12] = { 6, 5, 4, 3, 3, 3, 3, 3, 3, 3, 4, 5 };
            static const int8_t gem_x1[12] = { 9, 10, 11, 12, 12, 12, 12, 12, 12, 12, 11, 10 };
            for (int r = 0; r < 12; r++) {
                int y = r + 2;
                for (int x = gem_x0[r]; x <= gem_x1[r]; x++) {
                    int edge = x == gem_x0[r] || x == gem_x1[r] || r == 0 || r == 11;
                    uint32_t c = edge ? 0x0E7A3C : 0x2EE06A;
                    if (!edge && x == 6 && y >= 4 && y <= 6) c = 0xB8FFD0;
                    d[y * 16 + x] = c;
                }
            }
        }
        {
            /* lot 0.1.951: apple, carrot, potato (village chest loot) and
             * rotten flesh, bone, gunpowder (hostile mob drops): procedural
             * 16x16 sprites in the Minecraft colours */
            uint32_t *d = item_tex[WC_I_APPLE - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 4; y <= 13; y++)
                for (int x = 3; x <= 12; x++) {
                    int dx = x - 7, dy = y - 9;
                    if (dx * dx * 2 + dy * dy * 3 > 62) continue;
                    uint32_t c = 0xC81E1E;
                    if (dx + dy < -4) c = 0xE84A3A;
                    if (dx < -3 && dy < -1) c = 0xF09080;
                    if (dx * dx * 2 + dy * dy * 3 > 44) c = 0x8C1414;
                    d[y * 16 + x] = c;
                }
            for (int y = 1; y <= 4; y++) d[y * 16 + 7] = 0x6B4420;
            for (int x = 8; x <= 10; x++) d[3 * 16 + x] = 0x3E8C2A;
            d[2 * 16 + 8] = 0x3E8C2A; d[2 * 16 + 9] = 0x3E8C2A;

            d = item_tex[WC_I_CARROT - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 5; y <= 14; y++) {
                int cx = 11 - (y - 5) / 2, hw = 1 + (y - 5) / 5;
                for (int x = cx - hw; x <= cx + hw; x++) {
                    if (x < 2 || x > 13 || y > 14) continue;
                    d[y * 16 + x] = (x == cx - hw) ? 0xD86A10 : ((x == cx + hw) ? 0xF59030 : 0xE87A20);
                }
            }
            for (int k = 0; k < 5; k++) { d[(3 + k / 2) * 16 + (8 + k)] = 0x2E8C20; d[(4 - k / 2) * 16 + (8 + k)] = 0x3CA82A; }

            d = item_tex[WC_I_POTATO - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 4; y <= 12; y++)
                for (int x = 3; x <= 12; x++) {
                    int dx = x - 7, dy = y - 8;
                    if (dx * dx * 3 + dy * dy * 2 > 66) continue;
                    uint32_t c = 0xB89454;
                    if (dx + dy < -4) c = 0xD8B878;
                    if (dx * dx * 3 + dy * dy * 2 > 46) c = 0x8C6C3C;
                    d[y * 16 + x] = c;
                }
            d[6 * 16 + 6] = 0x5C4424; d[9 * 16 + 9] = 0x5C4424; d[8 * 16 + 5] = 0x6C5430;

            d = item_tex[WC_I_ROTTEN_FLESH - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 4; y <= 13; y++)
                for (int x = 3; x <= 12; x++) {
                    int dx = x - 7, dy = y - 8;
                    if (dx * dx + dy * dy > 26) continue;
                    if (((x + y) % 5) == 0 && (x + y) % 2 == 0) continue;
                    uint32_t c = 0x8C4A3A;
                    if (dx < 0 && dy < 0) c = 0xB0644A;
                    if ((x * 3 + y) % 7 == 0) c = 0x6A3228;
                    d[y * 16 + x] = c;
                }

            d = item_tex[WC_I_BONE - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int t = 2; t <= 13; t++) {
                int x = t, y = 14 - t;
                for (int o = 0; o < 2; o++) {
                    int xx = x - o, yy = y + o;
                    if (xx >= 0 && xx < 16 && yy >= 0 && yy < 16) d[yy * 16 + xx] = (o == 0 ? 0xE4E0D0 : 0xB8B4A4);
                }
            }
            for (int o = 0; o < 4; o++) {
                d[(13 - o) * 16 + (2 - (o < 2 ? o : 0)) + 1] = 0xEEEAE0;
                d[(2 + o) * 16 + (13 - (o < 2 ? o : 0)) - 1] = 0xEEEAE0;
            }
            d[13 * 16 + 2] = 0xF0ECE0; d[13 * 16 + 1] = 0xEAE6D8; d[12 * 16 + 2] = 0xEAE6D8;

            d = item_tex[WC_I_GUNPOWDER - WC_BLOCK_COUNT];
            for (int i = 0; i < 256; i++) d[i] = 0;
            for (int y = 8; y <= 14; y++) {
                int hw = (y - 7);
                for (int x = 8 - hw; x <= 7 + hw; x++) {
                    if (x < 2 || x > 13) continue;
                    if (((x * 5 + y * 3) % 11) == 0 && y < 13) continue;
                    uint32_t c = 0x4A4A4A;
                    if ((x * 7 + y * 5) % 5 == 0) c = 0x6E6E6E;
                    if (y == 14) c = 0x2E2E2E;
                    d[y * 16 + x] = c;
                }
            }
        }
    }
    /* four wheat stages: young green to ripe golden, tinted from the CC0
     * tall grass tile, no new artwork */
    for (int st = 0; st < 4; st++) {
        int tr = st == 3 ? 255 : 120 + st * 35;
        int tg = st == 3 ? 225 : 220;
        int tb = st == 3 ? 110 : 120;
        for (int i = 0; i < TEX_TEXELS; i++) {
            uint32_t c = tex_atlas[T_TALL_GRASS][i];
            if (c == 0) { tex_atlas[T_WHEAT_0 + st][i] = 0; continue; }
            int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
            tex_atlas[T_WHEAT_0 + st][i] = ((uint32_t)clamp255(r * tr >> 8) << 16) |
                                           ((uint32_t)clamp255(g * tg >> 8) << 8) |
                                           (uint32_t)clamp255(b * tb >> 8);
        }
    }

    /* lot 0.1.669: planks and doors of the other woods (tints of the CC0
     * planks and door tiles), bed blanket, pillow and side, bucket icons */
    tex_tint(T_PLANKS_BIRCH, T_PLANKS, 310, 285, 225);
    tex_tint(T_PLANKS_SPRUCE, T_PLANKS, 150, 116, 86);
    tex_tint(T_PLANKS_ACACIA, T_PLANKS, 300, 175, 100);
    tex_tint(T_DOOR_BIRCH_LOW, T_DOOR_LOW, 305, 275, 225);
    tex_tint(T_DOOR_BIRCH_UP, T_DOOR_UP, 305, 275, 225);
    tex_tint(T_DOOR_SPRUCE_LOW, T_DOOR_LOW, 150, 112, 82);
    tex_tint(T_DOOR_SPRUCE_UP, T_DOOR_UP, 150, 112, 82);
    tex_tint(T_DOOR_ACACIA_LOW, T_DOOR_LOW, 300, 172, 100);
    tex_tint(T_DOOR_ACACIA_UP, T_DOOR_UP, 300, 172, 100);
    /* lot 0.1.803: iron door (grey-blue tint of the CC0 door artwork), lever
     * (cobblestone tile with a wooden handle, red knob when on) and the
     * 16x16 redstone torch sprite (stick with a red lit head or a dark unlit
     * head). All procedural, no new asset. */
    /* iron door: desaturate the CC0 door artwork to a grey-blue metal (a
     * multiply tint would keep the orange wood colour) */
    for (int i = 0; i < TEX_TEXELS; i++) {
        int srcs[2] = { T_DOOR_LOW, T_DOOR_UP };
        int dsts[2] = { T_IRON_DOOR_LOW, T_IRON_DOOR_UP };
        for (int q = 0; q < 2; q++) {
            uint32_t c = tex_atlas[srcs[q]][i];
            if (c == 0) { tex_atlas[dsts[q]][i] = 0; continue; }
            int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
            int l = (r * 2 + g * 3 + b) / 6;
            tex_atlas[dsts[q]][i] = ((uint32_t)clamp255(l * 210 >> 8) << 16) |
                                    ((uint32_t)clamp255(l * 215 >> 8) << 8) |
                                    (uint32_t)clamp255(l * 232 >> 8);
        }
    }
    for (int i = 0; i < TEX_TEXELS; i++) {
        tex_atlas[T_LEVER_OFF][i] = tex_atlas[T_COBBLE][i];
        tex_atlas[T_LEVER_ON][i] = tex_atlas[T_COBBLE][i];
    }
    /* 16x16 lever: cobblestone base, wooden handle from (7,2) to (9,14),
     * grey knob when off and red knob when on */
    for (int y = 2; y < 15; y++) {
        int cx = 7 + (y * 2) / 16;
        for (int x = cx; x < cx + 2; x++) {
            uint32_t wood = ((uint32_t)138 << 16) | ((uint32_t)98 << 8) | 52;
            if (x >= 0 && x < TEX_SIZE) {
                tex_atlas[T_LEVER_OFF][y * TEX_SIZE + x] = wood;
                tex_atlas[T_LEVER_ON][y * TEX_SIZE + x] = wood;
            }
        }
    }
    for (int y = 0; y < 4; y++)
        for (int x = 6; x < 10; x++) {
            int hy = y;
            tex_atlas[T_LEVER_OFF][y * TEX_SIZE + x] = (hy < 2) ? 0x9C9C9C : (hy < 3 ? 0x8C8C8C : 0x5A5A5A);
            tex_atlas[T_LEVER_ON][y * TEX_SIZE + x] = (hy < 2) ? 0xF04838 : (hy < 3 ? 0xE03020 : 0x901810);
        }
    for (int i = 0; i < 256; i++) { rt_torch_tex[0][i] = 0; rt_torch_tex[1][i] = 0; }
    for (int y = 9; y < 16; y++)
        for (int x = 7; x < 9; x++) {
            rt_torch_tex[0][y * 16 + x] = 0x6E5030;
            rt_torch_tex[1][y * 16 + x] = 0x6E5030;
        }
    for (int y = 3; y < 9; y++)
        for (int x = 5; x < 11; x++) {
            int edge = (x == 5 || x == 10 || y == 3 || y == 8);
            rt_torch_tex[0][y * 16 + x] = edge ? 0xFF5030 : 0xD81C14;
            rt_torch_tex[1][y * 16 + x] = edge ? 0x5A2820 : 0x381410;
        }
    /* the 16x16 atlas tiles of the redstone torch (inventory icon, held item)
     * are the sprite itself */
    for (int i = 0; i < 256; i++) {
        tex_atlas[T_RTORCH_ON][i] = rt_torch_tex[0][i];
        tex_atlas[T_RTORCH_OFF][i] = rt_torch_tex[1][i];
    }
    for (int y = 0; y < TEX_SIZE; y++)
        for (int x = 0; x < TEX_SIZE; x++) {
            int i = y * TEX_SIZE + x;
            uint32_t w = tex_atlas[T_WOOL][i];
            int r = (int)((w >> 16) & 255), g = (int)((w >> 8) & 255), b = (int)(w & 255);
            /* blanket: red wool; pillow: plain wool with a fold at v = 1/4;
             * foot end: the same blanket with a dark band at the far end */
            uint32_t bl = (((uint32_t)clamp255(r * 190 >> 8) << 16) | ((uint32_t)clamp255(g * 40 >> 8) << 8) | (uint32_t)clamp255(b * 36 >> 8));
            int fold = (y == TEX_SIZE / 4) || (y == TEX_SIZE / 4 - 1);
            tex_atlas[T_BED_TOP][i] = y < TEX_SIZE / 4 ? (fold ? (w & 0xFEFEFE) - 0x181818 : w) : bl;
            tex_atlas[T_BED_FOOT][i] = y >= TEX_SIZE - TEX_SIZE / 8 ? (bl & 0xFEFEFE) - 0x181818 : bl;
            uint32_t p = tex_atlas[T_PLANKS][i];
            tex_atlas[T_BED_SIDE][i] = y < TEX_SIZE * 3 / 8 ? bl : p;
        }
    /* lot 0.1.877: bow, arrow, string and feather also come from the CC0
     * Rosources pack (wctex_items); the old program-drawn bucket icons and
     * flint/quartz sprites are gone. */

    /* title background: 16x16 tiles of dirt, slightly dark, cached 256x256 */
    for (int ty = 0; ty < 16; ty++)
        for (int tx = 0; tx < 16; tx++)
            for (int y = 0; y < TEX_SIZE; y++)
                for (int x = 0; x < TEX_SIZE; x++) {
                    uint32_t c = tex_atlas[T_DIRT][y * TEX_SIZE + x];
                    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
                    int sh = 80 + (ty * 8);
                    if (sh > 160) sh = 160;
                    r = r * sh / 255; g = g * sh / 255; b = b * sh / 255;
                    title_bg[(ty * TEX_SIZE + y) * 256 + tx * TEX_SIZE + x] =
                        ((uint32_t)r << 16) | ((uint32_t)g << 8) | ((uint32_t)b);
                }
    tex_mips_build();
    serial_write("wincraft: render tex 16x16 bilinear mips 5 trilinear aniso 4x\n");
    /* anti-aliasing: auto starts in 2x supersampling and drops to the edge
     * filter if the host cannot keep it fast (see wincraft_frame) */
    aa_ssaa = aa_forced != 1;
    aa_ssf = aa_forced == 3 ? 3 : 2;
    aa_probe = 0;
    aa_slow = 0;
    aa_half = 0;
    aa_log(aa_ssaa);
    render_log();
}

/* rendered frame (see wincraft_draw.inc) */
#define MAX_RW 2560                /* internal frame: up to 3x the output size */
#define MAX_RH 1792
#define MAX_OW 1024                /* output frame (blitted 1:1) */
#define MAX_OH 768
static uint32_t *view_fb;
static uint32_t *view_zb;   /* 1/z in Q16 (0 = sky) */
static uint32_t *view_lzb;  /* z of the nearest blended liquid (0 = none) */
static uint32_t *view_out;  /* anti-aliased frame that is blitted */
static int view_w, view_h;      /* output size (blitted 1:1) */
static int view_rw, view_rh;    /* rendered size (rasterizer bounds; 2x in SSAA) */
static int view_valid;
/* sun / moon frame and per-row sky helpers (computed by compute_sky) */
static fix sun_ax, sun_ay, sun_az, sun_bx, sun_by, sun_bz;
static fix sky_row_dy, sky_row_r, sky_row_g, sky_row_b;
static fix sky_row_sun0, sky_row_dsun;
static fix sky_row_cx0, sky_row_dcx, sky_row_cz0, sky_row_dcz;
static int sky_row_fade;

/* Title backdrop: the real Rosources panorama (wcpano, 1024x256 RGB565),
 * scaled to the window height at its 4:1 aspect and scrolled slowly to the
 * left, repeated horizontally (one full turn every 1024 px). */
void wincraft_draw_title_bg(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    int off = (int)((timer_ticks() / 6) % (uint64_t)PANO_W);
    for (int dy = 0; dy < h; dy++) {
        int sy = (int)((int64_t)dy * PANO_H / h);
        if (sy >= PANO_H) sy = PANO_H - 1;
        const uint16_t *src = &wcpano[sy * PANO_W];
        int runx = 0;
        uint32_t runc = 0;
        for (int dx = 0; dx <= w; dx++) {
            uint32_t c = runc;
            if (dx < w) {
                int sx = (int)((off + (int64_t)dx * PANO_H / h) % PANO_W);
                uint16_t t = src[sx];
                int r = ((t >> 11) & 31) * 255 / 31;
                int g = ((t >> 5) & 63) * 255 / 63;
                int b = (t & 31) * 255 / 31;
                c = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            }
            if (dx == 0) { runc = c; continue; }
            if (dx == w || c != runc) {
                gfx_fill(x + runx, y + dy, dx - runx, 1,
                         gfx_rgb((uint8_t)(runc >> 16), (uint8_t)((runc >> 8) & 255),
                                 (uint8_t)(runc & 255)));
                runx = dx;
                runc = c;
            }
        }
    }
}

/* Menu backdrop outside a world (options opened from the title screen):
 * the real texture-pack dirt tile repeated over the window. title_bg is the
 * cached 256x256 chip of 16x16 dirt tiles baked from the Rosources pack in
 * gen_textures(); the caller then lays the vertical gradient veil on top. */
void wincraft_draw_gui_bg(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    for (int dy = 0; dy < h; dy++) {
        const uint32_t *src = &title_bg[(dy & 255) * 256];
        int runx = 0;
        uint32_t runc = src[x & 255];
        for (int dx = 0; dx <= w; dx++) {
            uint32_t c = runc;
            if (dx < w) c = src[(x + dx) & 255];
            if (dx == 0) { runc = c; continue; }
            if (dx == w || c != runc) {
                gfx_fill(x + runx, y + dy, dx - runx, 1,
                         gfx_rgb((uint8_t)(runc >> 16), (uint8_t)((runc >> 8) & 255),
                                 (uint8_t)(runc & 255)));
                runx = dx;
                runc = c;
            }
        }
    }
}

static void draw_scaled_tex(const uint32_t *tex, int tw, int x, int y, int sz, int transparent_zero)
{
    if (sz < 1) sz = 1;
    for (int dy = 0; dy < sz; dy++) {
        int sy = dy * tw / sz;
        for (int dx = 0; dx < sz; dx++) {
            uint32_t c = tex[sy * tw + dx * tw / sz];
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
static uint32_t (*icon32)[32 * 32];
static uint8_t icon32_ok[WC_ITEM_COUNT];

/* A block icon is the block itself in isometric view, built from the real
 * 16x16 tiles of the Rosources pack (top = bdef.top, sides = bdef.side) in a
 * 32x32 cache, nearest-neighbour, with the game's face shading (top bright,
 * left side lighter than right). Cube vertices: top (16,0), right (31,8),
 * bottom (16,16), left (1,8), front-bottom (16,31), so the cube fills the
 * 32x32 cell. Non-cube blocks (torch, doors, plants, fluids) and items keep
 * their flat 16x16 sprite. */
static inline int is_door(int b);
static int block_is_cube(int item)
{
    if (item <= 0 || item >= WC_BLOCK_COUNT) return 0;
    if (item == WC_B_TORCH || item == WC_B_REDSTONE_TORCH || item == WC_B_REDSTONE_TORCH_OFF ||
        item == WC_B_TALL_GRASS || item == WC_B_FLOWER ||
        (item >= WC_B_WHEAT_0 && item <= WC_B_WHEAT_3) ||
        item == WC_B_WATER || item == WC_B_LAVA || is_door(item))
        return 0;
    return 1;
}

static void iso_texel(uint32_t *dst, int x, int y, const uint32_t *tex, int tx, int ty, int shade)
{
    uint32_t c = tex[ty * TEX_SIZE + tx];
    if (c == 0) return;
    int r = ((int)((c >> 16) & 255) * shade) >> 8;
    int g = ((int)((c >> 8) & 255) * shade) >> 8;
    int b = ((int)(c & 255) * shade) >> 8;
    dst[y * 32 + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void build_block_cube_icon(uint32_t *dst, int item)
{
    const uint32_t *tt = tex_atlas[bdef[item].top];
    const uint32_t *ts = tex_atlas[bdef[item].side];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            int cx2 = 2 * x + 1, cy2 = 2 * y + 1;
            /* top face: T(16,0) R(31,8) B(16,16) L(1,8); u,v over 480 */
            int dx2 = cx2 - 32, dy2 = cy2;
            int un = 15 * dy2 + 8 * dx2, vn = 15 * dy2 - 8 * dx2;
            if (un >= 0 && un <= 480 && vn >= 0 && vn <= 480) {
                int tx = un * TEX_SIZE / 482, ty = vn * TEX_SIZE / 482;
                if (tx > TEX_SIZE - 1) tx = TEX_SIZE - 1;
                if (ty > TEX_SIZE - 1) ty = TEX_SIZE - 1;
                iso_texel(dst, x, y, tt, tx, ty, 256);
                continue;
            }
            /* left face: L(1,8) B(16,16) B'(16,31) L'(1,23); u,v over 450 */
            dx2 = cx2 - 2; dy2 = cy2 - 16;
            un = 15 * dx2; vn = 15 * dy2 - 8 * dx2;
            if (un >= 0 && un <= 450 && vn >= 0 && vn <= 450) {
                int tx = un * TEX_SIZE / 452, ty = vn * TEX_SIZE / 452;
                if (tx > TEX_SIZE - 1) tx = TEX_SIZE - 1;
                if (ty > TEX_SIZE - 1) ty = TEX_SIZE - 1;
                iso_texel(dst, x, y, ts, tx, ty, 220);
                continue;
            }
            /* right face: B(16,16) R(31,8) R'(31,23) B'(16,31); u,v over 450 */
            dx2 = cx2 - 32; dy2 = cy2 - 32;
            un = 15 * dx2; vn = 15 * dy2 + 8 * dx2;
            if (un >= 0 && un <= 450 && vn >= 0 && vn <= 450) {
                int tx = un * TEX_SIZE / 452, ty = vn * TEX_SIZE / 452;
                if (tx > TEX_SIZE - 1) tx = TEX_SIZE - 1;
                if (ty > TEX_SIZE - 1) ty = TEX_SIZE - 1;
                iso_texel(dst, x, y, ts, tx, ty, 158);
            }
        }
}

static void build_icon32(int item)
{
    uint32_t *dst = icon32[item];
    for (int i = 0; i < 32 * 32; i++) dst[i] = 0;
    if (block_is_cube(item)) {
        build_block_cube_icon(dst, item);
        icon32_ok[item] = 1;
        return;
    }
    if (item < WC_BLOCK_COUNT) {
        const uint32_t *tex = tex_atlas[bdef[item].side];
        for (int ty = 0; ty < 16; ty++)
            for (int tx = 0; tx < 16; tx++) {
                uint32_t c = tex[(ty * TEX_SIZE / 16) * TEX_SIZE + tx * TEX_SIZE / 16];
                if (c == 0) continue;
                dst[(ty * 2) * 32 + tx * 2] = c;
                dst[(ty * 2) * 32 + tx * 2 + 1] = c;
                dst[(ty * 2 + 1) * 32 + tx * 2] = c;
                dst[(ty * 2 + 1) * 32 + tx * 2 + 1] = c;
            }
    } else {
        const uint32_t *tex = item_tex[item - WC_I_STICK];
        for (int ty = 0; ty < 16; ty++)
            for (int tx = 0; tx < 16; tx++) {
                uint32_t c = tex[ty * 16 + tx];
                if (c == 0) continue;
                dst[(ty * 2) * 32 + tx * 2] = c;
                dst[(ty * 2) * 32 + tx * 2 + 1] = c;
                dst[(ty * 2 + 1) * 32 + tx * 2] = c;
                dst[(ty * 2 + 1) * 32 + tx * 2 + 1] = c;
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
        draw_scaled_tex(tex_atlas[t], TEX_SIZE, x, y, sz, 1);
        for (int i = 0; i < sz; i++) {
            uint32_t c = tex_atlas[t][(i * TEX_SIZE / sz) * TEX_SIZE];
            gfx_pixel(x, y + i, c & 0xFEFEFE);
        }
    } else {
        draw_scaled_tex(item_tex[item - WC_I_STICK], 16, x, y, sz, 1);
    }
}

/* ---- mob face textures (16x16 per part, from the Rosources mob skins) --- */
#define MOB_TYPES 10
#include "wcmob_data.h"
typedef char wc_mob_count_check[(WCMOB_TEX_COUNT == MOB_TYPES + 1 &&
                                 WCMOB_PLAYER == MOB_TYPES &&
                                 WCMOB_PART_COUNT == 4 &&
                                 WCMOB_TEX_W == 16 && WCMOB_TEX_H == 16) ? 1 : -1];
static uint32_t mob_tex[WCMOB_TEX_COUNT][4][256];
static uint32_t player_back_tex[4][256];   /* back faces of the player skin */

/* The face textures are real faces of the pack's mob skins (head, body, leg,
 * arm) sampled by tools/assets/mkwcmobs.py; see wcmob_data.h. The mobs are
 * drawn as 3D boxes assembled from them (mob_models[] in wincraft_draw.inc). */
static void gen_mob_sprites(void)
{
    for (int t = 0; t < WCMOB_TEX_COUNT; t++)
        for (int p = 0; p < 4; p++)
            for (int i = 0; i < 256; i++)
                mob_tex[t][p][i] = wcmob_tex[t][p][i];
    for (int p = 0; p < 4; p++)
        for (int i = 0; i < 256; i++)
            player_back_tex[p][i] = wcmob_player_back[p][i];
}

/* ---- mobs -------------------------------------------------------------- */
#define MAX_MOBS 24
#define MAX_ARROWS 12
struct mob {
    int alive, type, hp, hurt, cd, on_ground, fuse, ai_timer, tx, tz, state;
    int burn;                       /* lot 0.1.951: next tick the undead burns in the sun */
    int weapon;                     /* lot 0.1.952: held item id (0 none, sword, shovel, bow) */
    /* lot 0.1.958: worn armor per slot (0 helmet, 1 chestplate, 2 leggings,
     * 3 boots): tier 0 none, 1 leather, 2 iron, 3 diamond, and the remaining
     * durability of each piece */
    int armor[4], adur[4];
    /* lot 0.1.962: village bond of a villager: house number (0 = none),
     * profession (0 farmer, 1 armorer, 2 librarian, 3 cleric), home cell
     * (house centre), bed cell and job site cell (window coordinates),
     * sleeping flag and routine state (0 none, 1 walking, 2 at work,
     * 3 sleeping, 4 awake) for the day/night logs */
    int house, prof, sleeping, routine, at_work;
    int home_x, home_y, home_z, bed_x, bed_y, bed_z, job_x, job_y, job_z;
    /* lot 0.1.883: arrows stuck in the mob (visible), melee knockback
     * (kb ticks of pushed velocity kvx/kvz), sheep sheared state and timer */
    int stuck, kb, sheared, shear_t;
    fix kvx, kvz;
    int yaw;                        /* facing: model boxes rotate by it */
    int moved;                      /* first displacement already logged */
    int steered;                    /* already logged an obstacle detour */
    int light;                      /* light level at the spawn cell */
    fix x, y, z, vx, vy, vz;
    fix sx, sz;                     /* spawn position, for the move log */
    fix fall_peak;                  /* highest y of the current fall */
};
struct arrow { int alive, life, dmg, kind; fix x, y, z, vx, vy, vz; };
/* dropped items: the Q key throws one item of the selected hotbar stack on
 * the ground; the item falls, rests there and goes back to the inventory
 * when the player comes within a block of it */
#define MAX_DROPS 32
struct drop { int alive, item, count, age, on_ground, rested; fix x, y, z, vx, vy, vz; uint32_t tex[256]; };
static void make_drop_tex(struct drop *d);
static void spawn_item_drop(int bx, int by, int bz, int id, int count);
static void spawn_item_drop_at(fix x, fix y, fix z, int item, int count, const char *what);
static struct mob mobs[MAX_MOBS];
static struct arrow arrows[MAX_ARROWS];
static struct drop drops[MAX_DROPS];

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
    { "blaze",    1, 20, 850,  117965, 5 },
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
        serial_write(" model=3d tex=16x16\n");
    }
}

/* ---- player / game state ---------------------------------------------- */
#define EYE_HEIGHT 106168       /* 1.62 blocks in Q16 */
#define PLAYER_HW  19661        /* 0.3 */
#define PLAYER_H   117965       /* 1.8 */
#define DAY_CYCLE  60000        /* ticks in a full day (600 s = 10 min at 100 Hz) */

static int active;
static int g_state = WC_SC_TITLE;
static int g_prev_screen = WC_SC_TITLE;
static int mine_prog, mine_need, mine_x, mine_y, mine_z;   /* held left button */
/* lot 0.1.877: bow draw state (right button held, charge in 100 Hz ticks,
 * full power at 100 ticks = 1 s like Minecraft) */
static int bow_drawing, bow_charge;
static int g_focused;
static int need_recenter;
/* Pointer lock in the 3D view (Minecraft style): the pointer is free when the
 * world starts and when Esc releases it; a click in the view captures it and
 * the mouse then turns the head until Esc, a container screen or the pause.
 * Resuming from pause, respawning and closing a container capture it again. */
static int pointer_locked;
static int pointer_swallow_left;   /* the click that captures the mouse does nothing else */
static int cursor_lock;            /* dedicated cursor of the container screens (0.1.778) */
static void pointer_capture(void)
{
    if (pointer_locked) return;
    pointer_locked = 1; need_recenter = 1;
    wincraft_log("pointer captured");
}
static void pointer_release(void)
{
    if (!pointer_locked) return;
    pointer_locked = 0; need_recenter = 0;
    wincraft_log("pointer released");
}
static int g_quit;
static fix px, py, pz, pvx, pvy, pvz;
static int yaw, pitch;
/* lot 0.1.814: camera view. 0 first person, 1 third person behind the
 * player, 2 third person facing the player (C cycles, cheat /view sets it) */
static int cam_mode;
static int on_ground;
static int creative;        /* 0 = survival, 1 = creative (G) */
static int fly_was_up;      /* creative ascend edge for the fly log */
static int layout_logged;   /* container screen whose layout was last logged */
static fix fall_peak;
static fix step_x, step_z, step_acc;
static int step_init;
static int health = 20, hunger = 20;
static int hunger_timer, regen_timer, hurt_flash, hurt_cool;
/* lot 0.1.944: potion effects, timers in hundredths of a second (100 Hz PIT);
 * the serial logs and the HUD show game ticks (20 per second, /5) */
static int fx_strength, fx_speed;
/* survival: air bubbles (drowning), fire ticks (lava/fire), world spawn */
static int air_meter = WC_SURV_AIR_MAX, air_timer, burn_ticks, burn_timer, was_in_water;
static fix spawn_px, spawn_py, spawn_pz;
static int spawn_yaw, spawn_set;
static int day_time = 12000;     /* 0.20 of the 600 s cycle: morning */
/* lot 0.1.807: no levels, no end-of-level screen. WinCraft is one endless
 * world by seed: the old level counter is gone, the save keeps its slot
 * (always 1) so version 10 and 11 saves are still read as they were. */
/* cheat commands (see wincraft_cheats.h); not saved in world.wcd */
static char cheat_buf[96];
static int cheat_len, cheat_open, cheat_god, cheat_fly, cheat_mode;
static int was_night;
static int spawn_timer;
static int mob_target_valid;
static int mob_target;           /* index of the mob in the crosshair */
static int target_valid;
static int tx_b, ty_b, tz_b, tnx, tny, tnz;
static fix target_dist;
static fix target_hy;           /* world y of the crosshair hit, Q16 */

static fix sky_r, sky_g, sky_b, horizon_r, horizon_g, horizon_b;
static int is_night_now;
static fix sun_dx, sun_dy, sun_dz;

/* Lot 0.1.764: weather (rain) and particles (torch smoke, lava embers, rain).
 * weather_rain is driven by the automatic shower window or by /weather. */
static int weather_rain, weather_auto = 1, weather_logged;
#define MAX_PARTICLES 192
enum { PART_SMOKE = 0, PART_FIRE = 1, PART_RAIN = 2 };
struct particle { fix x, y, z, vx, vy, vz; uint16_t life, maxlife; uint8_t kind, size; };
static struct particle parts[MAX_PARTICLES];
static int part_next, part_tick, log_smoke, log_fire, log_rain;


static int textures_ready;
static uint64_t last_frame_tick, fps_start_tick;
static int fps_frames;
static void start_solo(void);
static void worlds_create_from_edit(void);
static void worlds_load_index(int i);
static void worlds_delete_index(int i);
static void serial_write_int(int v);
static void prep_reset(void);
static int atan2_1024(int s, int c);

/* doors: four states per wood (closed low, closed up, open low, open up) and
 * four woods (oak = WC_B_DOOR..WC_B_DOOR_UP_OPEN, then birch, spruce, acacia) */
static inline int is_door(int b)
{
    return (b >= WC_B_DOOR && b <= WC_B_DOOR_UP_OPEN) ||
           (b >= WC_B_BIRCH_DOOR && b <= WC_B_IRON_DOOR_UP_OPEN);
}
static inline int door_wood(int b)
{
    /* 0 oak, 1 birch, 2 spruce, 3 acacia, 4 iron (lot 0.1.803) */
    if (b >= WC_B_IRON_DOOR && b <= WC_B_IRON_DOOR_UP_OPEN) return 4;
    return b < WC_B_BIRCH_DOOR ? 0 : 1 + (b - WC_B_BIRCH_DOOR) / 4;
}
static inline int door_state(int b)
{
    return (b < WC_B_BIRCH_DOOR ? (b - WC_B_DOOR) : (b - WC_B_BIRCH_DOOR)) & 3;
}
static inline int door_base(int wood)
{
    if (wood >= 4) return WC_B_IRON_DOOR;
    return wood ? WC_B_BIRCH_DOOR + (wood - 1) * 4 : WC_B_DOOR;
}
/* lot 0.1.803: redstone helpers */
static inline int is_redstone_torch(int b)
{
    return b == WC_B_REDSTONE_TORCH || b == WC_B_REDSTONE_TORCH_OFF;
}
static inline int is_lever(int b)
{
    return b == WC_B_LEVER_OFF || b == WC_B_LEVER_ON;
}
static inline int is_iron_door(int b)
{
    return b >= WC_B_IRON_DOOR && b <= WC_B_IRON_DOOR_UP_OPEN;
}
/* partial shapes: 0 full cube, 1 slab, 2 stairs, 3 bed */
static inline int is_slab(int b) { return b >= WC_B_SLAB_BASE && b < WC_B_SLAB_END; }
static inline int is_stairs(int b) { return b >= WC_B_STAIRS_BASE && b < WC_B_STAIRS_END; }
static inline int is_bed(int b) { return b >= WC_B_BED_BASE && b < WC_B_BED_END; }
/* lot 0.1.844: the Nether brick fence is a partial shape (post + rails) */
static inline int is_fence(int b) { return b == WC_B_NETHER_BRICK_FENCE; }
static inline int is_crop(int b) { return b >= WC_B_WHEAT_0 && b <= WC_B_WHEAT_3; }
static inline int wc_shape(int b) { return is_slab(b) ? 1 : is_stairs(b) ? 2 : is_bed(b) ? 3 : is_fence(b) ? 4 : 0; }
static inline int wc_partial(int b) { return wc_shape(b) != 0; }

/* torches: the floor torch and the four wall torches (see draw_torch) */
static inline int is_torch(int b)
{
    return b == WC_B_TORCH || (b >= WC_B_TORCH_PX && b <= WC_B_TORCH_CEIL) ||
           b == WC_B_REDSTONE_TORCH || b == WC_B_REDSTONE_TORCH_OFF;
}

/* Re-apply the saved edits whose absolute column falls in the local box
 * [lx0,lx1) x [lz0,lz1) of the window (whole window after a load or a
 * recentre, the new strip after a slide). */
static void apply_edits_box(int lx0, int lx1, int lz0, int lz1)
{
    struct editrec *ed = edits_of_dim();
    int ec = *ecount_of_dim();
    for (int i = 0; i < ec; i++) {
        int lx = ed[i].x - org_x, lz = ed[i].z - org_z;
        if (lx < lx0 || lx >= lx1 || lz < lz0 || lz >= lz1) continue;
        int y = ed[i].y;
        if (y < 0 || y >= WY) continue;
        world[widx(lx, y, lz)] = ed[i].b;
        flow_lvl[widx(lx, y, lz)] = ed[i].lvl;
        if (is_door(ed[i].b)) door_dir[lx + lz * WX] = ed[i].door & 3;
    }
}

/* World spawn column in absolute coordinates (-1 = not chosen yet); the
 * local spawn_px/py/pz follow the window slides. */
static int spawn_ax = -1, spawn_az, spawn_ay;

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

/* DDA ray cast in the block grid. Returns 1 on a hit.
 * skip_fluids: 1 = pass through every non-solid block (pickaxe, hand...),
 * 0 = a filled bucket: stop at any liquid (the source pours onto the free
 * cell on the near side), 2 = an empty bucket: pass through flowing cells and
 * stop at a source liquid. */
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
                int flowing = (b == WC_B_WATER || b == WC_B_LAVA) && flow_lvl[widx(mx, my, mz)] != 0;
                int skip = (skip_fluids == 1 && !bdef[b].solid) ||
                           (skip_fluids == 2 && flowing) ||
                           (skip_fluids == 3 && (flowing || (!bdef[b].solid &&
                               b != WC_B_WATER && b != WC_B_LAVA)));
                if (!skip || is_door(b)) {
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
/* Cloud density map: wcenv_clouds (64x64), baked from clouds.png. */
static void compute_sky(void)
{
    cloud_x = (fix)((int64_t)day_time * 216);
    cloud_z = (fix)((int64_t)day_time * 120);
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
    /* Sky colours: the 16 real colours of wcsky_grad (sky_gradient.png),
     * zenith first and horizon last, darkened by the daylight factor. Near
     * sunrise and sunset the horizon gets a warm tint (+50 red and green,
     * -60 blue). */
    int dusk = (elev > -18000 && elev < 18000);
    uint32_t top = wcsky_grad[0], hor = wcsky_grad[WCSKY_GRAD_COUNT - 1];
    for (int i = 0; i < 3; i++) {
        int sh = i == 0 ? 16 : (i == 1 ? 8 : 0);
        int tv = (int)(((top >> sh) & 255) * l / 255);
        int hv = (int)(((hor >> sh) & 255) * l / 255);
        if (dusk) hv += (i == 2) ? -60 : 50;
        if (hv < 0) hv = 0;
        if (hv > 255) hv = 255;
        if (i == 0) { sky_r = tv << 16; horizon_r = hv << 16; }
        if (i == 1) { sky_g = tv << 16; horizon_g = hv << 16; }
        if (i == 2) { sky_b = tv << 16; horizon_b = hv << 16; }
    }
    if (dim) {
        /* lot 0.1.841: the Nether has no sun or moon. Dark red sky and
         * crimson haze, fed to the distance fog by the renderer. */
        sky_r = 26 << 16; sky_g = 8 << 16; sky_b = 8 << 16;
        horizon_r = 96 << 16; horizon_g = 22 << 16; horizon_b = 14 << 16;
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
    /* a flat 3x3 dry patch at one height: no shoreline, no wall right in
     * front of the spawn (a one block step there hides the horizon and the
     * mobs spawned ahead) */
    for (int dx = -1; dx <= 1; dx++)
        for (int dz = -1; dz <= 1; dz++) {
            int nt;
            if (!dry_ground(x + dx, z + dz, &nt)) return 0;
            if (nt != t) return 0;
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

/* World spawn point: the flat dry spot chosen around the middle of the map
 * (see respawn_player). Computed once per world and reused by every respawn
 * after a death, so the player always comes back to the same place. */
static void compute_spawn(fix *ox, fix *oy, fix *oz, int *oyaw)
{
    int cx = WX / 2, cz = WZ / 2, x = cx, z = cz, found = 0;
    /* first choice: a flat spot 10..30 blocks from the middle, a few blocks
     * above the sea, whose view toward the middle shows mostly land (hill,
     * trees, a bit of shore) rather than open water */
    int best = -1, bx = cx, bz = cz;
    /* stay inside the 40-block sliding margin: the window never has to shift
     * at world creation (lot 0.1.707) */
    for (int r = 10; r <= 22; r++) {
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
    *ox = (x << 16) + FQ / 2; *oy = y << 16; *oz = (z << 16) + FQ / 2;
    *oyaw = atan2_1024(cx - x, -(cz - z));  /* face the middle of the map */
    spawn_ax = org_x + x; spawn_az = org_z + z; spawn_ay = y;
    (void)found;
}

/* Regenerate the whole window around the absolute world spawn (after a
 * death far from it): no springs here, the caller adds them at spawn. The
 * sliding strip preparation is dropped; it restarts on the next frame. */
static void recentre_window(int ax, int az)
{
    org_x = ax - WX / 2;
    org_z = az - WZ / 2;
    gen_ox = org_x; gen_oz = org_z;
    gen_world(world_seed);
    apply_edits_box(0, WX, 0, WZ);
    rebuild_all_faces();
    light_rebuild_all();
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    for (int i = 0; i < MAX_DROPS; i++) drops[i].alive = 0;
    view_valid = 0;
}

static void respawn_player(void)
{
    fx_strength = 0; fx_speed = 0;
    if (!spawn_set) {
        if (spawn_ax < 0) {
            compute_spawn(&spawn_px, &spawn_py, &spawn_pz, &spawn_yaw);
            int lx0 = spawn_px >> 16, lz0 = spawn_pz >> 16;
            if (lx0 >= EDGE_SHIFT_AT || lx0 <= WX - EDGE_SHIFT_AT ||
                lz0 >= EDGE_SHIFT_AT || lz0 <= WZ - EDGE_SHIFT_AT) {
                /* keep the new spawn away from the sliding border: the
                 * window never slides on the first frames (lot 0.1.707) */
                recentre_window(spawn_ax, spawn_az);
                lx0 = spawn_ax - org_x; lz0 = spawn_az - org_z;
                spawn_px = (fix)((lx0 << 16) + FQ / 2);
                spawn_pz = (fix)((lz0 << 16) + FQ / 2);
            }
            put_springs(spawn_px >> 16, spawn_pz >> 16);
            rebuild_all_faces();
            light_rebuild_all();
        } else {
            int lx = spawn_ax - org_x, lz = spawn_az - org_z;
            if (lx < 0 || lx >= WX || lz < 0 || lz >= WZ) {
                recentre_window(spawn_ax, spawn_az);
                lx = spawn_ax - org_x; lz = spawn_az - org_z;
                put_springs(lx, lz);
                rebuild_all_faces();
            }
            spawn_px = (fix)((lx << 16) + FQ / 2);
            spawn_py = (fix)(spawn_ay << 16);
            spawn_pz = (fix)((lz << 16) + FQ / 2);
        }
        spawn_set = 1;
    }
    px = spawn_px; py = spawn_py; pz = spawn_pz;
    pvx = pvy = pvz = 0;
    yaw = spawn_yaw;
    pitch = -78;                            /* about 14 degrees down: ground and horizon */
    cam_mode = 0;
    on_ground = 1; fall_peak = py;
    health = 20; hunger = 20; hunger_timer = 0; regen_timer = 0; hurt_flash = 0; hurt_cool = 0;
    air_meter = WC_SURV_AIR_MAX; air_timer = 0; burn_ticks = 0; burn_timer = 0; was_in_water = 0;
}

/* ---- save / load ------------------------------------------------------- */
/* lot 0.1.951/0.1.952: per-position chest stores (declared here because the
 * save and load code below writes and reads them; the chest functions live
 * in the chest section further down) */
#define WC_CHEST_SLOTS 27
#define MAX_CHEST_STORES 64
struct chest_store {
    int ax, ay, az, dim, filled, kind;   /* kind: 0 placed, 1 village, 2 fortress, 3 dungeon */
    int sid[WC_CHEST_SLOTS], sn[WC_CHEST_SLOTS], sdur[WC_CHEST_SLOTS];
};
static struct chest_store chest_stores[MAX_CHEST_STORES];
static int chest_store_n, chest_cur = -1;
/* lot 0.1.958: index of the opened chest stores by chunk (16x16 blocks) and
 * dimension, rebuilt from the saved stores on every load. The stores keep
 * their absolute position and are never tied to the loaded window: a chest
 * whose chunk was not loaded at save time is still indexed, and several
 * chests can share one chunk (each bucket is a linked list). */
#define CHEST_CHUNK 16
#define CHEST_INDEX_BUCKETS 128
static int chest_idx_head[CHEST_INDEX_BUCKETS];
static int chest_idx_next[MAX_CHEST_STORES];
static int chest_index_bucket(int ax, int az, int dm)
{
    int cx = ax >= 0 ? ax / CHEST_CHUNK : -((-ax + CHEST_CHUNK - 1) / CHEST_CHUNK);
    int cz = az >= 0 ? az / CHEST_CHUNK : -((-az + CHEST_CHUNK - 1) / CHEST_CHUNK);
    return (int)(hash_u32((uint32_t)cx, (uint32_t)cz, (uint32_t)dm, 0x43484553u) &
                 (CHEST_INDEX_BUCKETS - 1));
}
static void chest_index_clear(void)
{
    for (int i = 0; i < CHEST_INDEX_BUCKETS; i++) chest_idx_head[i] = -1;
    for (int i = 0; i < MAX_CHEST_STORES; i++) chest_idx_next[i] = -1;
}
static void chest_index_add(int idx)
{
    struct chest_store *c = &chest_stores[idx];
    int b = chest_index_bucket(c->ax, c->az, c->dim);
    chest_idx_next[idx] = chest_idx_head[b];
    chest_idx_head[b] = idx;
}
static void chest_index_rebuild(void)
{
    chest_index_clear();
    for (int i = 0; i < chest_store_n; i++) chest_index_add(i);
}
static int chest_index_find(int ax, int ay, int az, int dm)
{
    int b = chest_index_bucket(ax, az, dm);
    for (int i = chest_idx_head[b]; i >= 0; i = chest_idx_next[i]) {
        struct chest_store *c = &chest_stores[i];
        if (c->ax == ax && c->ay == ay && c->az == az && c->dim == dm) return i;
    }
    return -1;
}
static void chest_save_current(void);
#define SAVE_DIR  "/Users/user/WinCraft"
#define SAVE_PATH "/Users/user/WinCraft/world.wcd"
#define WORLDS_DIR "/Users/user/WinCraft/worlds"
#define OPTS_PATH "/Users/user/WinCraft/options.ini"
#define WC_SAVE_VER 14            /* lot 0.1.958: chest stores with kind and chunk index */
#define WORLD_LIST_N 8

#define SAVE_WORDS 40960   /* lot 0.1.855/0.1.952: two 4096-edit lists + UI blob + drops + chests */
static int32_t save_words[SAVE_WORDS];
/* lot 0.1.831/0.1.844: the Overworld state kept while the player is in the
 * Nether (position, window origin, view) and stored by a save made there */
static fix ow_px, ow_py, ow_pz;
static int ow_yaw, ow_pitch, ow_org_x, ow_org_z;
/* lot 0.1.803: world selection. Solo (quick play) continues cur_world_path;
 * the "Mondes" screen lists world.wcd ("Monde principal") plus every
 * worlds/<name>.wcd, creates a named world in worlds/, loads one, or deletes
 * one. The name is saved in the file (version 11) and kept as the file name. */
static char cur_world_path[96] = SAVE_PATH;
static char cur_world_name[24] = "Monde principal";
static char world_edit[24] = "Monde 1";
/* lot 0.1.807: the new-world form has a second field, the seed. Empty = a
 * random seed; digits = that number; any other text is hashed. focus 0 is
 * the name field, 1 the seed field. */
static char world_edit_seed[16];
static int world_edit_focus = 0;
static int pending_seed_set;
static uint32_t pending_seed;
static char wlist_name[WORLD_LIST_N][24];
static char wlist_path[WORLD_LIST_N][96];
static int wlist_n, worlds_dirty = 1;

static int wc_str_len(const char *s) { int n = 0; while (s && s[n]) n++; return n; }
static void wc_str_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!src) src = "";
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
static int wc_ends_wcd(const char *s)
{
    int n = wc_str_len(s);
    return n > 4 && s[n - 4] == '.' && s[n - 3] == 'w' && s[n - 2] == 'c' && s[n - 1] == 'd';
}
/* Read the world name stored at the head of a version 11 save file. */
static void wc_read_save_name(const char *path, char *out, int cap)
{
    int32_t hdr[8];
    out[0] = 0;
    int n = state_load(path, (char *)hdr, (int)sizeof hdr);
    if (n < (int)sizeof hdr) return;
    if (hdr[0] != 0x32574357 || hdr[1] < 11) return;
    int k = 0;
    for (int w = 2; w < 8; w++)
        for (int b = 0; b < 4 && k < cap - 1; b++) {
            int c = (hdr[w] >> (b * 8)) & 255;
            if (!c) { out[k] = 0; return; }
            out[k++] = (char)c;
        }
    out[k] = 0;
}
static void refresh_worlds(void)
{
    if (!worlds_dirty) return;
    worlds_dirty = 0;
    wlist_n = 0;
    vfs_mkdir(SAVE_DIR);
    vfs_mkdir(WORLDS_DIR);
    int32_t hdr[2];
    if (state_load(SAVE_PATH, (char *)hdr, (int)sizeof hdr) > 0) {
        wc_str_copy(wlist_path[0], 96, SAVE_PATH);
        wc_read_save_name(SAVE_PATH, wlist_name[0], 24);
        if (!wlist_name[0][0]) wc_str_copy(wlist_name[0], 24, "Monde principal");
        wlist_n = 1;
    }
    struct wc_dirent de;
    for (uint64_t i = 0; i < 64 && wlist_n < WORLD_LIST_N; i++) {
        if (vfs_readdir(WORLDS_DIR, i, &de) != 0) break;
        if (de.flags & WC_ENTRY_DIR) continue;
        if (!wc_ends_wcd(de.name)) continue;
        int n = 0;
        const char *p = WORLDS_DIR "/";
        while (*p && n < 90) wlist_path[wlist_n][n++] = *p++;
        for (int j = 0; de.name[j] && n < 95; j++) wlist_path[wlist_n][n++] = de.name[j];
        wlist_path[wlist_n][n] = 0;
        wc_read_save_name(wlist_path[wlist_n], wlist_name[wlist_n], 24);
        if (!wlist_name[wlist_n][0]) {
            int j = 0;
            while (de.name[j] && de.name[j] != '.' && j < 23) { wlist_name[wlist_n][j] = de.name[j]; j++; }
            wlist_name[wlist_n][j] = 0;
        }
        wlist_n++;
    }
}
int wc_world_count(void) { refresh_worlds(); return wlist_n; }
const char *wc_world_name_at(int i)
{
    refresh_worlds();
    return (i >= 0 && i < wlist_n) ? wlist_name[i] : "";
}
const char *wc_world_edit_name(void) { return world_edit; }
const char *wc_world_edit_seed(void) { return world_edit_seed; }
int wc_world_edit_focus(void) { return world_edit_focus; }
void wc_world_edit_focus_set(int f) { world_edit_focus = f ? 1 : 0; }
/* Seed text to a 32-bit seed: empty -> 0 (caller picks a random one), decimal
 * digits -> that number, any other text -> a stable FNV-1a hash of the text. */
static int parse_seed_text(const char *s, uint32_t *out)
{
    if (!s || !s[0]) return 0;
    int digits = 1, i = 0;
    for (; s[i]; i++) if (s[i] < '0' || s[i] > '9') { digits = 0; break; }
    if (digits && i <= 10) {
        uint64_t v = 0;
        for (i = 0; s[i]; i++) v = v * 10 + (uint64_t)(s[i] - '0');
        *out = (uint32_t)v;
        return 1;
    }
    uint32_t h = 2166136261u;
    for (i = 0; s[i]; i++) { h ^= (uint32_t)(unsigned char)s[i]; h *= 16777619u; }
    *out = h;
    return 1;
}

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
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_WORLDS) return;
    chest_save_current();
    vfs_mkdir(SAVE_DIR);
    vfs_mkdir(WORLDS_DIR);
    int k = 0;
    save_words[k++] = 0x32574357;         /* "WCW2"; version 11 = world name saved */
    save_words[k++] = WC_SAVE_VER;
    for (int w = 0; w < 6; w++) {
        int v = 0;
        for (int b = 0; b < 4; b++) {
            char c = cur_world_name[w * 4 + b];
            if (!c) break;
            v |= ((int)(unsigned char)c) << (b * 8);
        }
        save_words[k++] = v;
    }
    save_words[k++] = (int32_t)world_seed;
    save_words[k++] = day_time;
    save_words[k++] = 1;                     /* reserved: old level counter */
    /* lot 0.1.844: the save always opens in the Overworld, so a save made in
     * the Nether stores the Overworld position kept in ow_*; the Nether edits
     * are appended after the UI blob below */
    int sv_orgx = dim ? ow_org_x : org_x, sv_orgz = dim ? ow_org_z : org_z;
    fix sv_px = dim ? ow_px : px, sv_py = dim ? ow_py : py, sv_pz = dim ? ow_pz : pz;
    int sv_yaw = dim ? ow_yaw : yaw, sv_pitch = dim ? ow_pitch : pitch;
    save_words[k++] = sv_orgx; save_words[k++] = sv_orgz;
    save_words[k++] = sv_px; save_words[k++] = sv_py; save_words[k++] = sv_pz;
    save_words[k++] = sv_yaw; save_words[k++] = sv_pitch;
    save_words[k++] = health; save_words[k++] = hunger;
    save_words[k++] = spawn_ax; save_words[k++] = spawn_az; save_words[k++] = spawn_ay;
    save_words[k++] = edit_count;
    for (int i = 0; i < edit_count; i++) {
        /* three words per edit: absolute x and z (16 bits each), then y, block
         * and door facing, then the flow level */
        save_words[k++] = (int32_t)((edits[i].x & 0xffff) | ((edits[i].z & 0xffff) << 16));
        save_words[k++] = (int32_t)((edits[i].y & 0x3f) | ((int)edits[i].b << 6) |
                                    ((int)(edits[i].door & 3) << 14));
        save_words[k++] = (int32_t)(edits[i].lvl & 0xf);
    }
    /* version 9: items lying on the ground: x, y, z (Q16.16), item, count */
    int ndrops = 0;
    for (int i = 0; i < MAX_DROPS; i++)
        if (drops[i].alive && drops[i].count > 0) ndrops++;
    save_words[k++] = ndrops;
    for (int i = 0; i < MAX_DROPS; i++) {
        if (!drops[i].alive || drops[i].count <= 0) continue;
        save_words[k++] = (int32_t)drops[i].x;
        save_words[k++] = (int32_t)drops[i].y;
        save_words[k++] = (int32_t)drops[i].z;
        save_words[k++] = drops[i].item;
        save_words[k++] = drops[i].count;
    }
    int uiblob_at = k + 1;
    int uiblob_len = wcui_export(save_words + uiblob_at, 6000);
    if (uiblob_len < 0) uiblob_len = 0;
    if (k + 1 + uiblob_len + 10 > SAVE_WORDS) uiblob_len = SAVE_WORDS - k - 11;
    save_words[k++] = uiblob_len;
    k += uiblob_len;
    /* version 12: the Nether edits, same 3-word record as the Overworld */
    save_words[k++] = 0;
    int nsave = edit_count_n;
    while (nsave > 0 && k + nsave * 3 > SAVE_WORDS - 8) nsave--;
    save_words[k - 1] = nsave;
    for (int i = 0; i < nsave; i++) {
        save_words[k++] = (int32_t)((edits_n[i].x & 0xffff) | ((edits_n[i].z & 0xffff) << 16));
        save_words[k++] = (int32_t)((edits_n[i].y & 0x3f) | ((int)edits_n[i].b << 6) |
                                    ((int)(edits_n[i].door & 3) << 14));
        save_words[k++] = (int32_t)(edits_n[i].lvl & 0xf);
    }
    /* version 13 (lot 0.1.952): per-position chest stores (village and
     * fortress chests): position, dimension, filled flag and the 27 slots
     * with item, count and durability. A chest never opened is not stored
     * and gets its loot on its first open after the reload; an opened chest
     * keeps its exact content and is never refilled. */
    int chest_rec_w = 6 + WC_CHEST_SLOTS * 3;
    int ncsave = 0;
    while (ncsave < chest_store_n &&
           k + 1 + (ncsave + 1) * chest_rec_w <= SAVE_WORDS - 2) ncsave++;
    save_words[k++] = ncsave;
    for (int i = 0; i < ncsave; i++) {
        struct chest_store *c = &chest_stores[i];
        save_words[k++] = c->ax; save_words[k++] = c->ay; save_words[k++] = c->az;
        save_words[k++] = c->dim; save_words[k++] = c->filled; save_words[k++] = c->kind;
        for (int j = 0; j < WC_CHEST_SLOTS; j++) {
            save_words[k++] = c->sid[j];
            save_words[k++] = c->sn[j];
            save_words[k++] = c->sdur[j];
        }
    }
    if (state_save(cur_world_path, (const char *)save_words, k * 4) == 0) {
        worlds_dirty = 1;
        serial_write("wincraft: saved ");
        serial_write(cur_world_path);
        serial_write(" edits=");
        serial_write_dec((uint64_t)edit_count);
        serial_write(" inv=");
        serial_write_dec((uint64_t)wcui_inv_total());
        serial_write(" chest=");
        serial_write_dec((uint64_t)wcui_chest_total());
        serial_write(" smelted=");
        serial_write_dec((uint64_t)wcui_furnace_smelted());
        serial_write(" drops=");
        serial_write_dec((uint64_t)ndrops);
        serial_write(" pos=");
        serial_write_int(px >> 16); serial_write(",");
        serial_write_int(py >> 16); serial_write(",");
        serial_write_int(pz >> 16);
        serial_write(" name=");
        serial_write(cur_world_name);
        serial_write(" nether_edits=");
        serial_write_dec((uint64_t)nsave);
        serial_write(" cheststores=");
        serial_write_dec((uint64_t)ncsave);
        serial_write("\n");
    } else {
        wincraft_log("save failed");
    }
    save_options();
}

static int load_world(const char *path)
{
    int n = state_load(path, (char *)save_words, (int)sizeof save_words);
    if (n < 12 * 4) return 0;
    if (n > (int)sizeof save_words) n = (int)sizeof save_words;
    int words = n / 4;
    if (save_words[0] != 0x32574357) return 0;
    int sver = save_words[1];
    if (sver < 2) return 0;
    int k = 2;
    char lname[24]; lname[0] = 0;
    if (sver >= 11) {
        if (k + 6 > words) return 0;
        int p = 0;
        for (int w = 0; w < 6; w++) {
            int v = save_words[k++];
            for (int b = 0; b < 4 && p < 23; b++) {
                int c = (v >> (b * 8)) & 255;
                if (!c) break;
                lname[p++] = (char)c;
            }
        }
        lname[p] = 0;
    }
    world_seed = (uint32_t)save_words[k++];
    day_time = save_words[k++];
    if (sver >= 10) (void)save_words[k++];  /* reserved: old level counter */
    if (sver >= 7) {
        org_x = save_words[k++]; org_z = save_words[k++];
        /* keep the window origin a multiple of the slide step */
        org_x -= org_x % SHIFT; org_z -= org_z % SHIFT;
    } else {
        org_x = 0; org_z = 0;             /* older saves: fixed 128x128 map */
    }
    if (k + 6 > words) return 0;
    px = save_words[k++]; py = save_words[k++]; pz = save_words[k++];
    yaw = save_words[k++]; pitch = save_words[k++];
    health = save_words[k++]; hunger = save_words[k++];
    spawn_ax = -1;
    if (sver >= 7) {
        if (k + 4 > words) return 0;
        spawn_ax = save_words[k++]; spawn_az = save_words[k++]; spawn_ay = save_words[k++];
    }
    edit_count = save_words[k++];
    if (edit_count < 0) edit_count = 0;
    if (edit_count > MAX_EDITS) edit_count = MAX_EDITS;
    int per_edit = sver >= 8 ? 3 : 2;
    if (sver >= 7 && k + edit_count * per_edit > words) edit_count = (words - k) / per_edit;
    dim = 0; gen_dim = 0; edit_count_n = 0;
    gen_world(world_seed);
    for (int i = 0; i < edit_count && k < words; i++) {
        int x, y, z, b, door = 0, lvl = 0;
        if (sver >= 8) {
            int w1 = save_words[k++], w2 = save_words[k++], w3 = save_words[k++];
            x = (int)(int16_t)(w1 & 0xffff);
            z = (int)(int16_t)((w1 >> 16) & 0xffff);
            y = w2 & 0x3f; b = (w2 >> 6) & 255; door = (w2 >> 14) & 3;
            lvl = w3 & 0xf;
        } else if (sver >= 7) {
            int w1 = save_words[k++], w2 = save_words[k++];
            x = (int)(int16_t)(w1 & 0xffff);
            z = (int)(int16_t)((w1 >> 16) & 0xffff);
            y = w2 & 0x3f; b = (w2 >> 6) & 255; door = (w2 >> 14) & 3;
        } else {
            /* v2..v6: local cell on the fixed map, door facing in the word */
            int p = save_words[k++];
            x = org_x + (p & 127); z = org_z + ((p >> 7) & 127);
            y = (p >> 14) & 63; b = (p >> 20) & 255; door = (p >> 28) & 3;
        }
        edits[i].x = x; edits[i].y = (int16_t)y; edits[i].z = z;
        edits[i].b = (uint8_t)b; edits[i].door = (uint8_t)door; edits[i].lvl = (uint8_t)lvl;
    }
    apply_edits_box(0, WX, 0, WZ);
    rebuild_all_faces();
    /* lot 0.1.670: the shape states live in the 8-bit block id of each edit,
     * so a reload restores slabs, stairs, beds and doors of every wood; the
     * load logs how many of each came back */
    {
        int nslab = 0, nstair = 0, nbed = 0, ndoor4 = 0;
        for (int i = 0; i < edit_count; i++) {
            uint8_t eb = edits[i].b;
            if (is_slab(eb)) nslab++;
            else if (is_stairs(eb)) nstair++;
            else if (is_bed(eb)) nbed++;
            else if (is_door(eb) && door_wood(eb) > 0) ndoor4++;
        }
        serial_write("wincraft: loaded shapes slab=");
        serial_write_dec((uint64_t)nslab);
        serial_write(" stair=");
        serial_write_dec((uint64_t)nstair);
        serial_write(" bed=");
        serial_write_dec((uint64_t)nbed);
        serial_write(" door_wood=");
        serial_write_dec((uint64_t)ndoor4);
        serial_write("\n");
    }
    /* version 9: items lying on the ground, restored where they rested */
    for (int i = 0; i < MAX_DROPS; i++) drops[i].alive = 0;
    int ndrops = 0;
    if (sver >= 9 && k < words) {
        int nd = save_words[k++];
        if (nd < 0) nd = 0;
        if (nd > MAX_DROPS) nd = MAX_DROPS;
        for (int i = 0; i < nd && k + 5 <= words; i++) {
            struct drop *d = &drops[i];
            d->x = save_words[k++]; d->y = save_words[k++]; d->z = save_words[k++];
            d->item = save_words[k++]; d->count = save_words[k++];
            if (d->item <= 0 || d->item >= WC_ITEM_COUNT || d->count <= 0) continue;
            d->alive = 1; d->age = 25; d->on_ground = 1; d->rested = 1;
            d->vx = 0; d->vy = 0; d->vz = 0;
            make_drop_tex(d);
            ndrops++;
        }
    }
    if (k + 2 <= words) {
        int blob = save_words[k++];
        if (blob > 0 && k + blob <= words) {
            /* older saves hold item ids before the wall torches (v3) or the
             * ceiling torch (v4/v5) were added; the importers convert them */
            if (sver >= 6) wcui_import(save_words + k, blob);
            else if (sver >= 4) wcui_import_v4(save_words + k, blob);
            else wcui_import_old(save_words + k, blob);
            k += blob;      /* lot 0.1.844: skip the blob so v12 data is read next */
        }
    }
    /* version 12: the Nether edits; the world opens in the Overworld and
     * enter_nether() applies them again when the player travels there */
    if (sver >= 12 && k < words) {
        int nn = save_words[k++];
        if (nn < 0) nn = 0;
        if (nn > MAX_EDITS) nn = MAX_EDITS;
        if (k + nn * 3 > words) nn = (words - k) / 3;
        for (int i = 0; i < nn; i++) {
            int w1 = save_words[k++], w2 = save_words[k++], w3 = save_words[k++];
            edits_n[i].x = (int)(int16_t)(w1 & 0xffff);
            edits_n[i].z = (int)(int16_t)((w1 >> 16) & 0xffff);
            edits_n[i].y = (int16_t)(w2 & 0x3f);
            edits_n[i].b = (uint8_t)((w2 >> 6) & 255);
            edits_n[i].door = (uint8_t)((w2 >> 14) & 3);
            edits_n[i].lvl = (uint8_t)(w3 & 0xf);
        }
        edit_count_n = nn;
    }
    /* version 13 (lot 0.1.952): per-position chest stores restored from the
     * save; old saves have none (chests open empty) */
    chest_store_n = 0; chest_cur = -1;
    chest_index_clear();
    int ncload = 0;
    if (sver >= 13 && k < words) {
        int n = save_words[k++];
        if (n < 0) n = 0;
        if (n > MAX_CHEST_STORES) n = MAX_CHEST_STORES;
        int rec_w = (sver >= 14 ? 6 : 5) + WC_CHEST_SLOTS * 3;
        for (int i = 0; i < n && k + rec_w <= words; i++) {
            struct chest_store *c = &chest_stores[chest_store_n];
            c->ax = save_words[k++]; c->ay = save_words[k++]; c->az = save_words[k++];
            c->dim = save_words[k++]; c->filled = save_words[k++];
            c->kind = sver >= 14 ? save_words[k++] : 0;
            if (c->dim < 0 || c->dim > 1) c->dim = 0;
            if (c->kind < 0 || c->kind > 3) c->kind = 0;
            c->filled = c->filled ? 1 : 0;
            for (int j = 0; j < WC_CHEST_SLOTS; j++) {
                c->sid[j] = save_words[k++]; c->sn[j] = save_words[k++]; c->sdur[j] = save_words[k++];
                if (c->sid[j] < 0 || c->sid[j] >= WC_ITEM_COUNT || c->sn[j] <= 0) {
                    c->sid[j] = 0; c->sn[j] = 0; c->sdur[j] = 0;
                } else if (c->sdur[j] < 0) c->sdur[j] = 0;
            }
            chest_store_n++;
            ncload++;
        }
        chest_index_rebuild();
    }
    if (health <= 0) health = 20;
    if (hunger < 0 || hunger > 20) hunger = 20;
    on_ground = 0; fall_peak = py; pvx = pvy = pvz = 0; creative = 0; fly_was_up = 0;
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    view_valid = 0;
    wc_str_copy(cur_world_path, 96, path);
    if (lname[0]) wc_str_copy(cur_world_name, 24, lname);
    serial_write("wincraft: window org x="); serial_write_int(org_x);
    serial_write(" z="); serial_write_int(org_z);
    serial_write(" slides=0\n");
    serial_write("wincraft: loaded ");
    serial_write(path);
    serial_write(" edits=");
    serial_write_dec((uint64_t)edit_count);
    serial_write(" inv=");
    serial_write_dec((uint64_t)wcui_inv_total());
    serial_write(" chest=");
    serial_write_dec((uint64_t)wcui_chest_total());
    serial_write(" smelted=");
    serial_write_dec((uint64_t)wcui_furnace_smelted());
    serial_write(" drops=");
    serial_write_dec((uint64_t)ndrops);
    serial_write(" seed=");
    serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
    serial_write(" pos=");
    serial_write_int(px >> 16); serial_write(",");
    serial_write_int(py >> 16); serial_write(",");
    serial_write_int(pz >> 16);
    serial_write(" name=");
    serial_write(cur_world_name);
    serial_write(" nether_edits=");
    serial_write_dec((uint64_t)edit_count_n);
    serial_write(" cheststores=");
    serial_write_dec((uint64_t)ncload);
    serial_write("\n");
    return 1;
}

/* ---- sounds / music ---------------------------------------------------- */
/* Samples: CC0 1.0 recordings from OpenGameArt (see NOTICE.md), baked to
 * 8-bit PCM at 8 kHz in wcsfx_data.h by tools/assets/mkwcsfx.py. The
 * ambience loop (wcmusic_data) replays while no other sound is playing. */
#include "wcsfx_data.h"
static int music_tried, music_playing, music_resume_tick, music_announced;

/* Sound effects: each kind maps to a CC0 recording in wcsfx_table[]. hz and
 * ms are kept for the beep fallback (when the audio card refuses PCM) and
 * wave is no longer read. Names are logged as `wincraft: sfx <name>`. */
enum {
    SFX_BREAK, SFX_PLACE, SFX_HURT, SFX_EXPLODE, SFX_CRAFT, SFX_CLICK, SFX_MOB, SFX_EAT, SFX_ARROW,
    SFX_DOOR_OPEN, SFX_DOOR_CLOSE, SFX_CHEST_OPEN, SFX_CHEST_CLOSE,
    /* lot 0.1.810: per-material break and place sounds (wood, stone, dirt,
     * glass, sand, metal), all from the same CC0 banks as the footsteps */
    SFX_BREAK_WOOD, SFX_BREAK_STONE, SFX_BREAK_DIRT, SFX_BREAK_GLASS, SFX_BREAK_SAND, SFX_BREAK_METAL,
    SFX_PLACE_WOOD, SFX_PLACE_STONE, SFX_PLACE_DIRT, SFX_PLACE_GLASS, SFX_PLACE_SAND, SFX_PLACE_METAL,
    SFX_STEP_GRASS, SFX_STEP_STONE, SFX_STEP_SAND, SFX_STEP_GRAVEL, SFX_STEP_WOOD,
    SFX_STEP_SNOW, SFX_STEP_WOOL,
    SFX_STEP_PLANKS, SFX_STEP_BRICK, SFX_STEP_GLASS, SFX_STEP_DIRT,
    SFX_SPLASH,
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
    { "break_wood", 260, 90, 5 },
    { "break_stone", 900, 70, 1 },
    { "break_dirt", 170, 100, 1 },
    { "break_glass", 1750, 35, 0 },
    { "break_sand", 320, 100, 1 },
    { "break_metal", 520, 70, 1 },
    { "place_wood", 330, 60, 5 },
    { "place_stone", 900, 50, 1 },
    { "place_dirt", 200, 80, 1 },
    { "place_glass", 1600, 30, 0 },
    { "place_sand", 380, 80, 1 },
    { "place_metal", 660, 55, 1 },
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
    { "step_dirt", 170, 100, 1 },    /* soft dull thud */
    { "splash", 310, 160, 1 }        /* entering water: longer wet splash */
};
typedef char wc_sfx_count_check[(WCSFX_KIND_COUNT == SFX_KIND_COUNT) ? 1 : -1];
typedef char wc_mob_count_check[(WCSFX_MOB_COUNT == MOB_TYPES) ? 1 : -1];

static void sfx(int kind)
{
    if (kind < 0 || kind >= SFX_KIND_COUNT) return;
    if (!active || !wcui_opt_sound()) return;
    if (wcui_screen() == WC_SC_TITLE) return;
    serial_write("wincraft: sfx ");
    serial_write(sfx_defs[kind].name);
    serial_write("\n");
    const uint8_t *pcm = wcsfx_table[kind].pcm;
    int len = wcsfx_table[kind].len;
    int ms = len * 1000 / WCSFX_RATE;
    int hz = sfx_defs[kind].hz, bms = sfx_defs[kind].ms;
    if (kind >= SFX_STEP_GRASS) {
        /* footsteps never stop the ambience: the short step just takes over
         * the single audio voice, the ambience restarts on the next frame */
        if (audio_present()) {
            if (audio_queue_pcm((uint8_t *)pcm, len, WCSFX_RATE) != 0) audio_queue_beep(hz, bms);
        }
        return;
    }
    music_playing = 0;
    music_resume_tick = (int)timer_ticks() + (ms / 10) + 8;
    if (audio_present()) {
        if (audio_queue_pcm((uint8_t *)pcm, len, WCSFX_RATE) != 0) audio_queue_beep(hz, bms);
    }
}

/* Material of the block under the feet -> footstep sound. */
static int step_sound(uint8_t b)
{
    switch (b) {
    case WC_B_GRASS: case WC_B_TALL_GRASS: case WC_B_FLOWER:
    case WC_B_WHEAT_0: case WC_B_WHEAT_1: case WC_B_WHEAT_2: case WC_B_WHEAT_3:
    case WC_B_OAK_LEAVES: case WC_B_BIRCH_LEAVES: case WC_B_SPRUCE_LEAVES: case WC_B_ACACIA_LEAVES:
        return SFX_STEP_GRASS;
    case WC_B_STONE: case WC_B_COBBLESTONE: case WC_B_BEDROCK: case WC_B_COAL_ORE:
    case WC_B_IRON_ORE: case WC_B_GOLD_ORE: case WC_B_DIAMOND_ORE: case WC_B_REDSTONE_ORE:
    case WC_B_MOSSY_COBBLE: case WC_B_FURNACE:
        return SFX_STEP_STONE;
    case WC_B_BRICK: case WC_B_SANDSTONE: return SFX_STEP_BRICK;
    case WC_B_GLASS: case WC_B_ICE: return SFX_STEP_GLASS;
    case WC_B_SAND: return SFX_STEP_SAND;
    case WC_B_DIRT: case WC_B_FARMLAND: return SFX_STEP_DIRT;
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

/* Block material sound class: 0 wood, 1 stone, 2 dirt, 3 glass, 4 sand,
 * 5 metal. Drives the per-material break and place sounds. */
static int block_sound_mat(uint8_t b)
{
    switch (b) {
    case WC_B_OAK_LOG: case WC_B_BIRCH_LOG: case WC_B_SPRUCE_LOG: case WC_B_ACACIA_LOG:
    case WC_B_PLANKS: case WC_B_PLANKS_BIRCH: case WC_B_PLANKS_SPRUCE: case WC_B_PLANKS_ACACIA:
    case WC_B_CRAFTING_TABLE: case WC_B_CHEST: case WC_B_BOOKSHELF:
    case WC_B_TNT: case WC_B_PUMPKIN:
    case WC_B_DOOR: case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN:
    case WC_B_BIRCH_DOOR: case WC_B_BIRCH_DOOR_UP: case WC_B_BIRCH_DOOR_OPEN: case WC_B_BIRCH_DOOR_UP_OPEN:
    case WC_B_SPRUCE_DOOR: case WC_B_SPRUCE_DOOR_UP: case WC_B_SPRUCE_DOOR_OPEN: case WC_B_SPRUCE_DOOR_UP_OPEN:
    case WC_B_ACACIA_DOOR: case WC_B_ACACIA_DOOR_UP: case WC_B_ACACIA_DOOR_OPEN: case WC_B_ACACIA_DOOR_UP_OPEN:
    case WC_B_BED_BASE: case WC_B_BED_BASE + 1: case WC_B_BED_BASE + 2: case WC_B_BED_BASE + 3:
    case WC_B_BED_BASE + 4: case WC_B_BED_BASE + 5: case WC_B_BED_BASE + 6: case WC_B_BED_BASE + 7:
        return 0;
    case WC_B_GRASS: case WC_B_DIRT: case WC_B_FARMLAND: case WC_B_GRAVEL:
    case WC_B_OAK_LEAVES: case WC_B_BIRCH_LEAVES: case WC_B_SPRUCE_LEAVES: case WC_B_ACACIA_LEAVES:
    case WC_B_TALL_GRASS: case WC_B_FLOWER:
    case WC_B_WHEAT_0: case WC_B_WHEAT_1: case WC_B_WHEAT_2: case WC_B_WHEAT_3:
    case WC_B_WHITE_WOOL: case WC_B_CACTUS: case WC_B_SNOW:
        return 2;
    case WC_B_GLASS: case WC_B_ICE:
        return 3;
    case WC_B_SAND:
        return 4;
    case WC_B_IRON_DOOR: case WC_B_IRON_DOOR_UP: case WC_B_IRON_DOOR_OPEN: case WC_B_IRON_DOOR_UP_OPEN:
    case WC_B_LEVER_OFF: case WC_B_LEVER_ON: case WC_B_REDSTONE_TORCH: case WC_B_REDSTONE_TORCH_OFF:
        return 5;
    default:
        return 1;
    }
}
static void sfx_break(uint8_t b) { sfx(SFX_BREAK_WOOD + block_sound_mat(b)); }
static void sfx_place(uint8_t b) { sfx(SFX_PLACE_WOOD + block_sound_mat(b)); }

/* one voice per mob type: pitch and length differ so each mob reads apart */
static const char *const mob_sfx_names[] = { "mob_creeper", "mob_zombie", "mob_skeleton",
    "mob_spider", "mob_cow", "mob_pig", "mob_chicken", "mob_sheep", "mob_villager", "mob_blaze" };
static const unsigned short mob_sfx_hz[] = { 420, 128, 880, 520, 150, 260, 700, 330, 210, 640 };
static const unsigned short mob_sfx_ms[] = { 180, 220, 50, 140, 300, 150, 70, 260, 200, 160 };
static void sfx_mob(int type)
{
    if (type < 0 || type >= MOB_TYPES) return;
    if (!active || !wcui_opt_sound()) return;
    if (wcui_screen() == WC_SC_TITLE) return;
    serial_write("wincraft: sfx ");
    serial_write(mob_sfx_names[type]);
    serial_write("\n");
    int len = wcsfx_mobs[type].len;
    music_playing = 0;
    music_resume_tick = (int)timer_ticks() + (len * 1000 / WCSFX_RATE / 10) + 8;
    if (audio_present()) {
        if (audio_queue_pcm((uint8_t *)wcsfx_mobs[type].pcm, len, WCSFX_RATE) != 0)
            audio_queue_beep(mob_sfx_hz[type], mob_sfx_ms[type]);
    }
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
    if (audio_present() && audio_queue_pcm((uint8_t *)wcmusic_data, WCMUSIC_LEN, WCMUSIC_RATE) == 0) {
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
/* lot 0.1.952: name of the item a mob holds in its hand ("none" if bare) */
static const char *mob_weapon_name(int id)
{
    switch (id) {
    case WC_I_IRON_SWORD: return "iron_sword";
    case WC_I_IRON_SHOVEL: return "iron_shovel";
    case WC_I_BOW: return "bow";
    default: return "none";
    }
}
/* lot 0.1.952: >= 0 forces the weapon of the next spawn (the /weapontest
 * cheat); -1 lets the normal roll decide */
static int forced_weapon = -1;
/* lot 0.1.958: >= 1 forces a full armor set (leather/iron/diamond/gold) of
 * that tier on the next spawn (the /armortest cheat); -1 lets the roll
 * decide. Tiers: 1 leather, 2 iron, 3 diamond, 4 gold (gold appended so
 * the existing test logs and tiers keep their numbers). */
static int forced_armor = -1;
static const char *const mob_armor_piece[4] = { "helmet", "chestplate", "leggings", "boots" };
static const char *const mob_armor_tiername[5] = { "none", "leather", "iron", "diamond", "gold" };
/* armor item id of a piece: the 12 original armor items are contiguous by
 * tier (leather, iron, diamond) then slot (helmet .. boots); gold is the
 * separate block of 4 items appended at the end of the item list */
static int mob_armor_item(int tier, int slot)
{
    if (tier < 1 || tier > 4 || slot < 0 || slot > 3) return 0;
    if (tier == 4) return WC_I_GOLD_HELMET + slot;
    return WC_I_LEATHER_HELMET + (tier - 1) * 4 + slot;
}
static int mob_armor_def(int tier, int slot)
{
    static const int d[4][4] = { { 1, 3, 2, 1 }, { 2, 6, 5, 2 },
                                 { 3, 8, 6, 3 }, { 2, 5, 3, 1 } };
    if (tier < 1 || tier > 4 || slot < 0 || slot > 3) return 0;
    return d[tier - 1][slot];
}
static int mob_armor_maxdur(int tier, int slot)
{
    static const int d[4][4] = { { 55, 80, 75, 65 }, { 165, 240, 225, 195 },
                                  { 363, 528, 495, 429 }, { 77, 112, 105, 91 } };
    if (tier < 1 || tier > 4 || slot < 0 || slot > 3) return 0;
    return d[tier - 1][slot];
}
static int mob_armor_points(const struct mob *m)
{
    int p = 0;
    for (int i = 0; i < 4; i++) if (m->armor[i] > 0) p += mob_armor_def(m->armor[i], i);
    return p;
}
static void log_mob_armor(const char *what, int type, int tier, int slot, int dropped)
{
    serial_write("wincraft: mob armor ");
    serial_write(what);
    serial_write(" ");
    serial_write(mob_name(type));
    serial_write(" ");
    serial_write(mob_armor_tiername[tier]);
    serial_write("-");
    serial_write(mob_armor_piece[slot]);
    if (what[0] == 'd') serial_write(dropped ? " dropped=1\n" : " dropped=0\n");
    else serial_write("\n");
}

static void log_mob(const char *what, int type)
{
    serial_write("wincraft: ");
    serial_write(what);
    serial_write(" ");
    serial_write(mob_name(type));
    serial_write("\n");
}

static void serial_write_int(int v)
{
    if (v < 0) { serial_write("-"); serial_write_dec((uint64_t)(-(int64_t)v)); }
    else serial_write_dec((uint64_t)v);
}

/* Nearest deep water column to the player (top two cells under the surface
 * are water), logged at world start so a scenario can teleport there and
 * check the drowning rules. */
static void log_water_example(void)
{
    int bx = px >> 16, bz = pz >> 16;
    for (int r = 3; r <= 56; r++)
        for (int dz = -r; dz <= r; dz++)
            for (int dx = -r; dx <= r; dx++) {
                if (dx != -r && dx != r && dz != -r && dz != r) continue;
                int x = bx + dx, z = bz + dz;
                if (x < 2 || x >= WX - 2 || z < 2 || z >= WZ - 2) continue;
                int y = WY - 1;
                while (y > 0 && world[widx(x, y, z)] == WC_B_AIR) y--;
                if (world[widx(x, y, z)] != WC_B_WATER) continue;
                if (y < 3 || world[widx(x, y - 1, z)] != WC_B_WATER || world[widx(x, y - 2, z)] != WC_B_WATER) continue;
                serial_write("wincraft: test water x="); serial_write_dec((uint64_t)x);
                serial_write(" y="); serial_write_dec((uint64_t)y);
                serial_write(" z="); serial_write_dec((uint64_t)z);
                serial_write(" org x="); serial_write_int(org_x);
                serial_write(" z="); serial_write_int(org_z);
                serial_write("\n");
                goto find_lava;
            }
    serial_write("wincraft: test water none\n");
find_lava:
    /* nearest lava cell with air above it, at the player's height +-8 */
    {
        int by = (py >> 16);
        for (int r = 2; r <= 60; r++)
            for (int dz = -r; dz <= r; dz++)
                for (int dx = -r; dx <= r; dx++) {
                    if (dx != -r && dx != r && dz != -r && dz != r) continue;
                    int x = bx + dx, z = bz + dz;
                    if (x < 2 || x >= WX - 2 || z < 2 || z >= WZ - 2) continue;
                    for (int y = by - 8; y <= by + 6; y++) {
                        if (y < 2 || y >= WY - 2) continue;
                        if (world[widx(x, y, z)] != WC_B_LAVA) continue;
                        uint8_t ab = world[widx(x, y + 1, z)];
                        if (ab != WC_B_AIR) continue;
                        serial_write("wincraft: test lava x="); serial_write_dec((uint64_t)x);
                        serial_write(" y="); serial_write_dec((uint64_t)y);
                        serial_write(" z="); serial_write_dec((uint64_t)z);
                        serial_write(" org x="); serial_write_int(org_x);
                        serial_write(" z="); serial_write_int(org_z);
                        serial_write("\n");
                        return;
                    }
                }
        serial_write("wincraft: test lava none\n");
    }
}

/* Player cell, view direction (for capture scripts and bug reports). */
static void log_view(const char *tag)
{
    serial_write(tag);
    serial_write(" x="); serial_write_int(px >> 16);
    serial_write(" y="); serial_write_int(py >> 16);
    serial_write(" z="); serial_write_int(pz >> 16);
    serial_write(" yaw="); serial_write_int(yaw);
    serial_write(" pitch="); serial_write_int(pitch);
    serial_write("\n");
}

/* Light level (0..15) of a cell: the brighter of the sky light scaled by
 * the time of day (day_light 0..255) and the torch/lava block light. */
static int light_level_at(int x, int y, int z)
{
    if (x < 0 || x >= WX || y < 0 || y >= WY || z < 0 || z >= WZ) return 0;
    int i = widx(x, y, z);
    int dl = (int)(day_light >> 16);
    if (dl > 255) dl = 255;
    if (dl < 0) dl = 0;
    int sl = ((int)sky_light[i] * dl) / 255;
    int bl = block_light[i];
    return bl > sl ? bl : sl;
}

/* Spawn a mob at (type, dist, ang). natural=1 is the automatic pass: hostile
 * mobs need a dark cell (light <= 7) and passive mobs a lit cell (light >= 9),
 * like Minecraft; a blaze in the Nether ignores the light. The cheat /mob
 * passes natural=0. Returns 1 when the mob was created. */
static int spawn_mob_dir_ex(int type, int dist, int ang, int natural)
{
    int slot = -1;
    for (int i = 0; i < MAX_MOBS; i++) if (!mobs[i].alive) { slot = i; break; }
    if (slot < 0) return 0;
    uint32_t r = hash_u32((uint32_t)day_time, (uint32_t)(timer_ticks() & 0xffff), (uint32_t)type, world_seed);
    if (ang < 0) ang = (int)(r & 1023);
    /* same heading convention as the player: forward = (sin yaw, -cos yaw) */
    int dx = fmul(qsin(ang), dist << 16) >> 16;
    int dz = -(fmul(qcos(ang), dist << 16) >> 16);
    int x = (px >> 16) + dx, z = (pz >> 16) + dz;
    if (x < 4) x = 4;
    if (x >= WX - 4) x = WX - 5;
    if (z < 4) z = 4;
    if (z >= WZ - 4) z = WZ - 5;
    /* ground at the player's own level first (not on a tree top or a cliff
     * above): a solid floor with two free cells; try level, +1, -1, +2, ... */
    int y = -1, yh = py >> 16;
    for (int d = 0; d <= 10 && y < 0; d++) {
        for (int s = 0; s < 2 && y < 0; s++) {
            int yy = s ? yh - d : yh + d;
            if (d == 0 && s) break;
            if (yy < 2 || yy >= WY - 3) continue;
            uint8_t below = get_block(x, yy - 1, z);
            if (bdef[below].solid && below != WC_B_OAK_LOG && below != WC_B_BIRCH_LOG &&
                below != WC_B_SPRUCE_LOG && below != WC_B_ACACIA_LOG &&
                get_block(x, yy, z) == WC_B_AIR && get_block(x, yy + 1, z) == WC_B_AIR) y = yy;
        }
    }
    if (y < 0) y = find_spawn_y(x, z);
    /* the Nether spawn never lands on top of the netherrack ceiling */
    if (dim == 1 && y > NETHER_CEIL_Y + 2) return 0;
    if (get_block(x, y, z) == WC_B_WATER || get_block(x, y, z) == WC_B_LAVA || get_block(x, y, z) == WC_B_AIR) {
        /* ensure we are on a real floor */
        if (get_block(x, y - 1, z) == WC_B_WATER) return 0;
    }
    int light = light_level_at(x, y, z);
    if (natural && !(type == 9 && dim == 1)) {
        if (mobdefs[type].hostile && light > 7) return 0;
        if (!mobdefs[type].hostile && light < 9) return 0;
    }
    struct mob *m = &mobs[slot];
    m->alive = 1; m->type = type; m->hp = mobdefs[type].hp; m->hurt = 0; m->cd = 0;
    m->burn = 0;
    /* lot 0.1.962: not bound to a village house */
    m->house = 0; m->prof = 0; m->sleeping = 0; m->routine = 0; m->at_work = 0;
    m->home_x = m->home_y = m->home_z = 0;
    m->bed_x = m->bed_y = m->bed_z = 0;
    m->job_x = m->job_y = m->job_z = 0;
    /* lot 0.1.952: held item, like Minecraft: a skeleton always holds its
     * bow, a zombie sometimes spawns with an iron sword or an iron shovel
     * (1 in 16 each), a creeper holds nothing */
    m->weapon = 0;
    if (forced_weapon >= 0) m->weapon = forced_weapon;
    else if (type == 2) m->weapon = WC_I_BOW;
    else if (type == 1) {
        uint32_t wr = hash_u32((uint32_t)(x * 131 + z * 17 + y * 7), (uint32_t)timer_ticks(), 211, world_seed);
        if ((wr & 31) == 0) m->weapon = WC_I_IRON_SWORD;
        else if ((wr & 31) == 1) m->weapon = WC_I_IRON_SHOVEL;
    }
    /* lot 0.1.958: armor, like Minecraft: a natural zombie or skeleton
     * spawns with random armor pieces (about 15 % per slot, leather most
     * common, then iron, then diamond); a forced spawn (/armortest) wears a
     * full set of the given tier; other mobs and /summon have none */
    for (int i = 0; i < 4; i++) { m->armor[i] = 0; m->adur[i] = 0; }
    if (type == 1 || type == 2) {
        int ft = forced_armor;
        if (ft >= 1 && ft <= 4) {
            for (int i = 0; i < 4; i++) {
                m->armor[i] = ft;
                m->adur[i] = mob_armor_maxdur(ft, i);
            }
        } else if (natural) {
            uint32_t ar = hash_u32((uint32_t)(x * 131 + z * 17 + y * 7), (uint32_t)timer_ticks(), 223, world_seed);
            for (int i = 0; i < 4; i++) {
                if (((ar >> (i * 5)) & 31) >= 5) continue;
                int tr = (int)((ar >> (20 + i * 3)) % 10);
                int tier = tr < 6 ? 1 : tr < 9 ? 2 : 3;
                m->armor[i] = tier;
                m->adur[i] = mob_armor_maxdur(tier, i);
            }
        }
    }
    m->on_ground = 0; m->fuse = 0; m->ai_timer = 0; m->state = 0;
    m->steered = 0; m->light = light; m->fall_peak = 0;
    m->stuck = 0; m->kb = 0; m->sheared = 0; m->shear_t = 0; m->kvx = m->kvz = 0;
    m->x = x << 16; m->y = y << 16; m->z = z << 16;
    m->sx = m->x; m->sz = m->z; m->moved = 0;
    m->vx = m->vy = m->vz = 0;
    m->yaw = atan2_1024(px - m->x, -(pz - m->z));   /* face the player */
    serial_write("wincraft: mob spawn ");
    serial_write(mob_name(type));
    serial_write(" dist=");
    serial_write_dec((uint64_t)dist);
    serial_write(" x="); serial_write_int(x);
    serial_write(" y="); serial_write_int(y);
    serial_write(" z="); serial_write_int(z);
    serial_write(" px="); serial_write_int(px >> 16);
    serial_write(" py="); serial_write_int(py >> 16);
    serial_write(" pz="); serial_write_int(pz >> 16);
    serial_write(" yaw="); serial_write_int(yaw);
    serial_write(" pitch="); serial_write_int(pitch);
    serial_write(" light=");
    serial_write_dec((uint64_t)light);
    serial_write(" weapon=");
    serial_write(mob_weapon_name(m->weapon));
    serial_write(" armor=");
    int ap = mob_armor_points(m);
    if (ap == 0) serial_write("none");
    else {
        int first = 1;
        for (int i = 0; i < 4; i++) {
            if (!m->armor[i]) continue;
            if (!first) serial_write(",");
            first = 0;
            serial_write_dec((uint64_t)m->armor[i]);
        }
        serial_write(" points=");
        serial_write_dec((uint64_t)ap);
    }
    serial_write("\n");
    sfx_mob(type);
    return 1;
}

static void spawn_mob_dir(int type, int dist, int ang)
{
    spawn_mob_dir_ex(type, dist, ang, 0);
}

/* Automatic spawn: tries a few headings around the player until one cell
 * has the right light for the mob kind. Returns 1 when one mob appeared. */
static int spawn_mob_natural(int type, int dist, int vary)
{
    for (int attempt = 0; attempt < 6; attempt++) {
        int ang = (int)(hash_u32((uint32_t)timer_ticks(), (uint32_t)attempt, world_seed,
                                 (uint32_t)(type * 31 + 3)) & 1023);
        if (spawn_mob_dir_ex(type, dist + vary * attempt, ang, 1)) return 1;
    }
    return 0;
}

/* lot 0.1.948: villagers live in the villages (up to two per recorded
 * village house in the window). They are passive: speed 600 (slow walk),
 * no attack. Returns 1 when one villager appeared. */
static int spawn_village_villagers(void)
{
    if (dim != 0 || village_nrec <= 0) return 0;
    for (int vi = 0; vi < village_nrec; vi++) {
        int hx = villages[vi].ax, h0 = villages[vi].ay, hz = villages[vi].az;
        int vbase_x = hx - org_x, vbase_z = hz - org_z;
        /* lot 0.1.962: one villager bound to this house (house number is
         * its village record + 1); it is logged once at its spawn */
        int near = 0;
        for (int i = 0; i < MAX_MOBS; i++)
            if (mobs[i].alive && mobs[i].type == 8 && mobs[i].house == vi + 1) near++;
        if (near >= 1) continue;
        int lx = vbase_x + 1, lz = vbase_z + 2, y = h0 + 1, found = 0;
        /* first choice: a free cell of the house, one step west of the job
         * stand cell so the villager really walks to work in the morning */
        if (lx >= 4 && lx < WX - 4 && lz >= 4 && lz < WZ - 4 &&
            get_block(lx, y, lz) == WC_B_AIR && get_block(lx, y + 1, lz) == WC_B_AIR &&
            bdef[get_block(lx, y - 1, lz)].solid) found = 1;
        /* fallback (0.1.958): ring around the house, feet may stand in tall
         * grass or a flower like a natural mob spawn */
        for (int dz = -3; dz <= 8 && !found; dz++)
            for (int dx = 0; dx < 5 && !found; dx++) {
                int cx = vbase_x + dx, cz = vbase_z + dz;
                if (cx < 4 || cx >= WX - 4 || cz < 4 || cz >= WZ - 4) continue;
                int cy = find_spawn_y(cx, cz);
                if (cy < 2 || cy >= WY - 2) continue;
                if (!bdef[get_block(cx, cy - 1, cz)].solid) continue;
                uint8_t feet = get_block(cx, cy, cz);
                if ((feet != WC_B_AIR && feet != WC_B_TALL_GRASS && feet != WC_B_FLOWER) ||
                    get_block(cx, cy + 1, cz) != WC_B_AIR) continue;
                lx = cx; y = cy; lz = cz; found = 1;
            }
        if (!found) continue;
        int slot = -1;
        for (int i = 0; i < MAX_MOBS; i++) if (!mobs[i].alive) { slot = i; break; }
        if (slot < 0) return 0;
        uint8_t sfeet = get_block(lx, y, lz);
        if (sfeet != WC_B_AIR) world[widx(lx, y, lz)] = WC_B_AIR;
        struct mob *m = &mobs[slot];
        m->alive = 1; m->type = 8; m->hp = mobdefs[8].hp; m->hurt = 0; m->cd = 0;
        m->burn = 0; m->weapon = 0;
        for (int ai = 0; ai < 4; ai++) { m->armor[ai] = 0; m->adur[ai] = 0; }
        m->on_ground = 0; m->fuse = 0; m->ai_timer = 0; m->state = 0;
        m->steered = 0; m->light = light_level_at(lx, y, lz); m->fall_peak = 0;
        m->stuck = 0; m->kb = 0; m->sheared = 0; m->shear_t = 0; m->kvx = m->kvz = 0;
        m->house = vi + 1;
        m->prof = village_prof(hx, hz, world_seed);
        m->sleeping = 0; m->routine = 0; m->at_work = 0;
        m->home_x = vbase_x + 1; m->home_y = h0 + 1; m->home_z = vbase_z + 2;
        m->bed_x = vbase_x + 1; m->bed_y = h0 + 1; m->bed_z = vbase_z + 1;
        /* work stand cell in front of the profession block (free cell 3,2;
         * the block itself is at 3,1) */
        m->job_x = vbase_x + 3; m->job_y = h0 + 1; m->job_z = vbase_z + 2;
        /* centred in the cell: a corner position would overlap the bed */
        m->x = (lx << 16) + FQ / 2; m->y = y << 16; m->z = (lz << 16) + FQ / 2;
        m->sx = m->x; m->sz = m->z; m->moved = 0;
        m->vx = m->vy = m->vz = 0;
        m->yaw = atan2_1024(px - m->x, -(pz - m->z));
        serial_write("wincraft: village villager spawn x="); serial_write_int(lx);
        serial_write(" y="); serial_write_int(y);
        serial_write(" z="); serial_write_int(lz);
        serial_write(" village="); serial_write_dec((uint64_t)(vi + 1));
        serial_write(" house="); serial_write_dec((uint64_t)(vi + 1));
        serial_write(" prof="); serial_write(village_prof_name[m->prof]);
        serial_write(" bed="); serial_write_int(m->bed_x);
        serial_write(","); serial_write_int(m->bed_y);
        serial_write(","); serial_write_int(m->bed_z);
        serial_write(" job="); serial_write_int(m->job_x);
        serial_write(","); serial_write_int(m->job_y);
        serial_write(","); serial_write_int(m->job_z);
        serial_write("\n");
        return 1;
    }
    return 0;
}

static int mob_count(int hostile)
{
    int n = 0;
    for (int i = 0; i < MAX_MOBS; i++)
        if (mobs[i].alive && (mobdefs[mobs[i].type].hostile == hostile)) n++;
    return n;
}

/* ---- lot 0.1.951: per-position chests and village chest loot --------- */
/* Every chest block keeps its own 27 slots for the session. A village chest
 * (recorded in vchests by record_village) is filled with the weighted
 * Minecraft plains house table on the first open, once: closing and
 * reopening it keeps the loot and whatever the player deposited. Placed
 * chests use the same per-position storage, empty at first. */
static uint32_t chest_next(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return x;
}
struct chest_loot_ent { int id, w, lo, hi, tool; };
static void chest_fill_village_loot(int seed, int ax, int ay, int az, struct chest_store *c)
{
    static const struct chest_loot_ent tab[] = {
        { WC_I_BREAD, 8, 1, 4, 0 },
        { WC_I_WHEAT, 8, 1, 7, 0 },
        { WC_I_APPLE, 4, 1, 3, 0 },
        { WC_I_CARROT, 5, 1, 7, 0 },
        { WC_I_POTATO, 5, 1, 7, 0 },
        { WC_I_COAL, 5, 1, 4, 0 },
        { WC_I_IRON_INGOT, 5, 1, 5, 0 },
        { WC_I_IRON_PICKAXE, 1, 1, 1, 1 },
        { WC_I_IRON_SWORD, 1, 1, 1, 1 },
        { WC_I_IRON_AXE, 1, 1, 1, 1 },
        { WC_I_IRON_SHOVEL, 1, 1, 1, 1 },
        { WC_I_IRON_HOE, 1, 1, 1, 1 },
        { WC_I_EMERALD, 2, 1, 3, 0 },
        { WC_I_BUCKET, 4, 1, 1, 0 },
    };
    const int ntab = (int)(sizeof(tab) / sizeof(tab[0]));
    int wsum = 0;
    for (int i = 0; i < ntab; i++) wsum += tab[i].w;
    for (int i = 0; i < WC_CHEST_SLOTS; i++) { c->sid[i] = 0; c->sn[i] = 0; c->sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)ax * 0x9E3779B1u; st ^= (uint32_t)ay * 0x85EBCA77u; st ^= (uint32_t)az * 0xC2B2AE3Du;
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) chest_next(&st);
    int rolls = 3 + (int)(chest_next(&st) % 6);   /* 3..8 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(chest_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        int id = tab[ei].id, lo = tab[ei].lo, hi = tab[ei].hi, tool = tab[ei].tool;
        int cnt = lo + (int)(chest_next(&st) % (uint32_t)(hi - lo + 1));
        int slot = -1;
        if (!tool)
            for (int k = 0; k < used; k++) if (c->sid[k] == id) { slot = k; break; }
        if (slot < 0) {
            if (used >= WC_CHEST_SLOTS) continue;
            slot = used++;
            c->sid[slot] = id; c->sn[slot] = 0; c->sdur[slot] = 0;
        }
        c->sn[slot] += cnt;
        if (tool) {
            int wear = 20 + (int)(chest_next(&st) % 55);
            int left = 251 * (100 - wear) / 100;   /* iron tools last 251 uses */
            if (left < 1) left = 1;
            c->sdur[slot] = left;
        }
    }
}
static void chest_fill_fortress_loot(int seed, int ax, int ay, int az, struct chest_store *c)
{
    /* lot 0.1.952: Nether fortress chest table, near Minecraft Java:
     * gold ingot 15 (1-3), iron ingot 10 (1-5), nether wart 5 (3-7),
     * diamond 5 (1-3), flint and steel 5 (1), worn golden sword 5 (1) and
     * obsidian 2 (2-4). Saddle and golden horse armor do not exist in
     * WinCraft, so they are left out. 2 to 5 stacks, deterministic per seed
     * and chest position. */
    static const struct chest_loot_ent tab[] = {
        { WC_I_GOLD_INGOT, 15, 1, 3, 0 },
        { WC_I_IRON_INGOT, 10, 1, 5, 0 },
        { WC_I_NETHER_WART, 5, 3, 7, 0 },
        { WC_I_DIAMOND, 5, 1, 3, 0 },
        { WC_I_FLINT_AND_STEEL, 5, 1, 1, 0 },
        { WC_I_GOLD_SWORD, 5, 1, 1, 1 },
        { WC_B_OBSIDIAN, 2, 2, 4, 0 },
    };
    const int ntab = (int)(sizeof(tab) / sizeof(tab[0]));
    int wsum = 0;
    for (int i = 0; i < ntab; i++) wsum += tab[i].w;
    for (int i = 0; i < WC_CHEST_SLOTS; i++) { c->sid[i] = 0; c->sn[i] = 0; c->sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)ax * 0x9E3779B1u; st ^= (uint32_t)ay * 0x85EBCA77u; st ^= (uint32_t)az * 0xC2B2AE3Du;
    st ^= 0x464F5254u;   /* "FORT" domain tag: other loot than a village chest */
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) chest_next(&st);
    int rolls = 2 + (int)(chest_next(&st) % 4);   /* 2..5 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(chest_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        int id = tab[ei].id, lo = tab[ei].lo, hi = tab[ei].hi, tool = tab[ei].tool;
        int cnt = lo + (int)(chest_next(&st) % (uint32_t)(hi - lo + 1));
        int slot = -1;
        if (!tool)
            for (int k = 0; k < used; k++) if (c->sid[k] == id) { slot = k; break; }
        if (slot < 0) {
            if (used >= WC_CHEST_SLOTS) continue;
            slot = used++;
            c->sid[slot] = id; c->sn[slot] = 0; c->sdur[slot] = 0;
        }
        c->sn[slot] += cnt;
        if (tool) {
            int wear = 20 + (int)(chest_next(&st) % 55);
            int left = 33 * (100 - wear) / 100;   /* golden sword lasts 33 uses */
            if (left < 1) left = 1;
            c->sdur[slot] = left;
        }
    }
}
static void chest_fill_dungeon_loot(int seed, int ax, int ay, int az, struct chest_store *c)
{
    /* lot 0.1.958: buried dungeon chest table, near Minecraft Java (same
     * table as wc_dungeon_chest_loot): gunpowder, string, wheat, bread,
     * bucket, iron and gold ingots, redstone dust, diamond, coal, bone,
     * rotten flesh and worn iron tools. 1 to 3 stacks. */
    static const struct chest_loot_ent tab[] = {
        { WC_I_GUNPOWDER, 10, 1, 4, 0 },
        { WC_I_STRING, 10, 1, 4, 0 },
        { WC_I_WHEAT, 15, 1, 4, 0 },
        { WC_I_BREAD, 15, 1, 1, 0 },
        { WC_I_BUCKET, 10, 1, 1, 0 },
        { WC_I_IRON_INGOT, 10, 1, 4, 0 },
        { WC_I_GOLD_INGOT, 5, 1, 4, 0 },
        { WC_I_REDSTONE_DUST, 15, 1, 4, 0 },
        { WC_I_DIAMOND, 5, 1, 1, 0 },
        { WC_I_COAL, 15, 1, 4, 0 },
        { WC_I_BONE, 10, 1, 4, 0 },
        { WC_I_ROTTEN_FLESH, 10, 1, 4, 0 },
        { WC_I_IRON_PICKAXE, 5, 1, 1, 1 },
        { WC_I_IRON_SWORD, 5, 1, 1, 1 },
        { WC_I_IRON_AXE, 5, 1, 1, 1 },
        { WC_I_IRON_SHOVEL, 5, 1, 1, 1 },
        { WC_I_IRON_HOE, 5, 1, 1, 1 },
    };
    const int ntab = (int)(sizeof(tab) / sizeof(tab[0]));
    int wsum = 0;
    for (int i = 0; i < ntab; i++) wsum += tab[i].w;
    for (int i = 0; i < WC_CHEST_SLOTS; i++) { c->sid[i] = 0; c->sn[i] = 0; c->sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)ax * 0x9E3779B1u; st ^= (uint32_t)ay * 0x85EBCA77u; st ^= (uint32_t)az * 0xC2B2AE3Du;
    st ^= 0x44554E47u;   /* "DUNG" domain tag */
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) chest_next(&st);
    int rolls = 1 + (int)(chest_next(&st) % 3);   /* 1..3 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(chest_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        int id = tab[ei].id, lo = tab[ei].lo, hi = tab[ei].hi, tool = tab[ei].tool;
        int cnt = lo + (int)(chest_next(&st) % (uint32_t)(hi - lo + 1));
        int slot = -1;
        if (!tool)
            for (int k = 0; k < used; k++) if (c->sid[k] == id) { slot = k; break; }
        if (slot < 0) {
            if (used >= WC_CHEST_SLOTS) continue;
            slot = used++;
            c->sid[slot] = id; c->sn[slot] = 0; c->sdur[slot] = 0;
        }
        c->sn[slot] += cnt;
        if (tool) {
            int wear = 20 + (int)(chest_next(&st) % 55);
            int left = 251 * (100 - wear) / 100;
            if (left < 1) left = 1;
            c->sdur[slot] = left;
        }
    }
}
static int chest_is_village(int ax, int ay, int az)
{
    if (dim != 0) return 0;
    for (int i = 0; i < vchest_n; i++)
        if (vchests[i].ax == ax && vchests[i].ay == ay && vchests[i].az == az) return 1;
    return 0;
}
static int chest_is_fortress(int ax, int ay, int az)
{
    if (dim != 1) return 0;
    for (int i = 0; i < fchest_n; i++)
        if (fchests[i].ax == ax && fchests[i].ay == ay && fchests[i].az == az) return 1;
    return 0;
}
static int chest_is_dungeon(int ax, int ay, int az)
{
    if (dim != 0) return 0;
    for (int i = 0; i < dchest_n; i++)
        if (dchests[i].ax == ax && dchests[i].ay == ay && dchests[i].az == az) return 1;
    return 0;
}
/* lot 0.1.958: positional chest classification, a pure function of the seed
 * and the absolute chest position. It works even when the structure records
 * of the current window do not hold the chest (after a slide, a reload at
 * another place, or a strip prepared without stats): the chest keeps its
 * loot type and never depends on the loaded chunk list. */
static int chest_village_pos(int ax, int ay, int az)
{
    if (dim != 0) return 0;
    int ci0 = vfloor(ax - 18), ci1 = vfloor(ax + 18);
    int cj0 = vfloor(az - 18), cj1 = vfloor(az + 18);
    for (int cj = cj0; cj <= cj1; cj++)
        for (int ci = ci0; ci <= ci1; ci++) {
            int vx, vz, h0;
            if (!village_anchor(ci, cj, world_seed, &vx, &vz)) continue;
            if (!village_ok(vx, vz, world_seed, &h0)) continue;
            if (ay != h0 + 1) continue;
            for (int k = 0; k < VILLAGE_HOUSES; k++)
                if (ax == vx + vhouse_dx[k] + 1 && az == vz + vhouse_dz[k] + 3) return 1;
        }
    return 0;
}
static int chest_dungeon_pos(int ax, int ay, int az)
{
    if (dim != 0) return 0;
    int ci = dungeon_floor(ax), cj = dungeon_floor(az);
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int cx, cz, cy;
            if (!dungeon_anchor(ci + di, cj + dj, world_seed, &cx, &cz, &cy)) continue;
            if (ay != cy + 1) continue;
            if ((ax == cx - 2 && az == cz - 2) || (ax == cx + 2 && az == cz + 2)) return 1;
        }
    return 0;
}
static int chest_fortress_pos(int ax, int ay, int az)
{
    if (dim != 1) return 0;
    int ci = fort_floor_div(ax), cj = fort_floor_div(az);
    for (int dj = -1; dj <= 1; dj++)
        for (int di = -1; di <= 1; di++) {
            int fx, fz, fy;
            if (!fort_anchor(ci + di, cj + dj, world_seed, &fx, &fz, &fy)) continue;
            if (ay != fy + 1) continue;
            int end = FORT_ARM - 3;
            if (ax == fx + 2 && az == fz + 2) return 1;
            if (az == fz + 2 && (ax == fx + end + 2 || ax == fx - end + 2)) return 1;
            if (ax == fx + 2 && (az == fz + end + 2 || az == fz - end + 2)) return 1;
        }
    return 0;
}
static void chest_save_current(void)
{
    if (chest_cur < 0 || chest_cur >= chest_store_n) return;
    struct chest_store *c = &chest_stores[chest_cur];
    wcui_chest_save(c->sid, c->sn, c->sdur);
}
static int chest_items_total(const struct chest_store *c)
{
    int t = 0;
    for (int i = 0; i < WC_CHEST_SLOTS; i++) t += c->sn[i];
    return t;
}
static int chest_slots_used(const struct chest_store *c)
{
    int t = 0;
    for (int i = 0; i < WC_CHEST_SLOTS; i++) if (c->sn[i] > 0) t++;
    return t;
}
static void open_chest_at(int ax, int ay, int az)
{
    chest_save_current();
    int idx = chest_index_find(ax, ay, az, dim);
    if (idx < 0) {
        int full = chest_store_n >= MAX_CHEST_STORES;
        if (full) idx = MAX_CHEST_STORES - 1;
        else idx = chest_store_n++;
        struct chest_store *c = &chest_stores[idx];
        c->ax = ax; c->ay = ay; c->az = az; c->dim = dim; c->filled = 0; c->kind = 0;
        for (int i = 0; i < WC_CHEST_SLOTS; i++) { c->sid[i] = 0; c->sn[i] = 0; c->sdur[i] = 0; }
        if (full) chest_index_rebuild();
        else chest_index_add(idx);
    }
    struct chest_store *c = &chest_stores[idx];
    if (!c->filled) {
        c->filled = 1;
        int kind = c->kind;
        if (kind == 0) {
            int vil = chest_is_village(ax, ay, az) || chest_village_pos(ax, ay, az);
            int fort = !vil && (chest_is_fortress(ax, ay, az) || chest_fortress_pos(ax, ay, az));
            int dung = !vil && !fort && (chest_is_dungeon(ax, ay, az) || chest_dungeon_pos(ax, ay, az));
            kind = vil ? 1 : fort ? 2 : dung ? 3 : 0;
            c->kind = kind;
        }
        int vil = kind == 1, fort = kind == 2, dung = kind == 3;
        if (vil) chest_fill_village_loot(world_seed, ax, ay, az, c);
        else if (fort) chest_fill_fortress_loot(world_seed, ax, ay, az, c);
        else if (dung) chest_fill_dungeon_loot(world_seed, ax, ay, az, c);
        serial_write("wincraft: chest loot x="); serial_write_int(ax);
        serial_write(" y="); serial_write_int(ay);
        serial_write(" z="); serial_write_int(az);
        serial_write(" village="); serial_write_dec((uint64_t)vil);
        if (fort) serial_write(" fortress=1");
        if (dung) serial_write(" dungeon=1");
        serial_write(" slots="); serial_write_dec((uint64_t)chest_slots_used(c));
        serial_write(" items="); serial_write_dec((uint64_t)chest_items_total(c));
        if (vil || fort || dung) {
            serial_write(" ids=");
            int first = 1;
            for (int i = 0; i < WC_CHEST_SLOTS; i++) {
                if (c->sn[i] <= 0) continue;
                if (!first) serial_write(",");
                first = 0;
                serial_write_dec((uint64_t)c->sid[i]);
                serial_write("x"); serial_write_dec((uint64_t)c->sn[i]);
            }
        }
        serial_write("\n");
    } else {
        serial_write("wincraft: chest reopen x="); serial_write_int(ax);
        serial_write(" y="); serial_write_int(ay);
        serial_write(" z="); serial_write_int(az);
        serial_write(" slots="); serial_write_dec((uint64_t)chest_slots_used(c));
        serial_write(" items="); serial_write_dec((uint64_t)chest_items_total(c));
        serial_write("\n");
    }
    wcui_chest_load(c->sid, c->sn, c->sdur);
    chest_cur = idx;
    g_state = WC_SC_CHEST; wcui_set_screen(WC_SC_CHEST);
    wincraft_log("chest opened");
    sfx(SFX_CHEST_OPEN);
}

static void hurt_player(int dmg, const char *why)
{
    if (g_state != WC_SC_PLAY) return;
    if (cheat_god) { serial_write("wincraft: cheat god blocked "); serial_write(why); serial_write("\n"); return; }
    if (creative) return;           /* creative mode: no damage at all */
    if (hurt_cool > 0) {            /* lot 0.1.951: short invulnerability window */
        serial_write("wincraft: hurt blocked invulnerable\n");
        return;
    }
    /* lot 0.1.883: armor then Protection. Minecraft rule: each armor point
     * removes 4% of the damage (max 80%), each Protection level removes 4%
     * more (max 80%); worn pieces lose one durability point per hit. */
    int orig = dmg;
    int pts = wcui_armor_points();
    if (pts > 0 && dmg > 0) {
        int pct = pts * 4;
        if (pct > 80) pct = 80;
        int nd = (dmg * (100 - pct) + 50) / 100;
        if (nd < 1) nd = 1;
        serial_write("wincraft: armor reduced dmg=");
        serial_write_dec((uint64_t)orig);
        serial_write(" to ");
        serial_write_dec((uint64_t)nd);
        serial_write(" points=");
        serial_write_dec((uint64_t)pts);
        serial_write("\n");
        dmg = nd;
        int broke = wcui_armor_wear(1);
        if (broke) {
            serial_write("wincraft: armor broke count=");
            serial_write_dec((uint64_t)broke);
            serial_write("\n");
        }
    }
    int epf = wcui_armor_epf();
    if (epf > 0 && dmg > 0) {
        int pct = epf * 4;
        if (pct > 80) pct = 80;
        int before = dmg;
        int nd = (before * (100 - pct) + 50) / 100;
        if (nd < 0) nd = 0;
        serial_write("wincraft: protection reduced dmg=");
        serial_write_dec((uint64_t)before);
        serial_write(" to ");
        serial_write_dec((uint64_t)nd);
        serial_write(" epf=");
        serial_write_dec((uint64_t)epf);
        serial_write("\n");
        dmg = nd;
    }
    if (dmg <= 0) return;           /* fully absorbed by the armor */
    if (dmg > health) dmg = health;
    health = wc_surv_hurt(health, dmg);
    hurt_flash = 30;                    /* 30 ticks of the 100 Hz PIT = 0.3 s */
    hurt_cool = 20;                     /* 0.2 s where further hits are ignored */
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
    a->alive = 1; a->life = 300; a->dmg = 2; a->kind = 0;
    a->x = ex; a->y = ey; a->z = ez;
    a->vx = fdiv(fmul(dx, speed), dist);
    a->vy = fdiv(fmul(dy, speed), dist) + 2 * FQ;
    a->vz = fdiv(fmul(dz, speed), dist);
    log_mob("skeleton arrow at", 2);
}

/* Blaze fireball: a straight shot at the player that burns for 5 damage. */
static void shoot_fireball(struct mob *m)
{
    int slot = -1;
    for (int i = 0; i < MAX_ARROWS; i++) if (!arrows[i].alive) { slot = i; break; }
    if (slot < 0) return;
    fix ex = m->x, ey = m->y + 117965, ez = m->z;
    fix tx = px, ty = py + 98304, tz = pz;
    fix dx = tx - ex, dy = ty - ey, dz = tz - ez;
    fix dist = (fix)isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz));
    if (dist < FQ) return;
    fix speed = 10 * FQ;
    struct arrow *a = &arrows[slot];
    a->alive = 1; a->life = 300; a->dmg = 5; a->kind = 1;
    a->x = ex; a->y = ey; a->z = ez;
    a->vx = fdiv(fmul(dx, speed), dist);
    a->vy = fdiv(fmul(dy, speed), dist) + FQ;
    a->vz = fdiv(fmul(dz, speed), dist);
    log_mob("blaze shoots", 9);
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
    /* lot 0.1.958: mob armor reduces the damage like the player armor:
     * each armor point removes 4 % (max 80 %), and every worn piece loses
     * one durability point per hit; a piece that reaches 0 breaks */
    int orig_dmg = dmg;
    int mpts = mob_armor_points(m);
    if (mpts > 0 && dmg > 0) {
        int pct = mpts * 4;
        if (pct > 80) pct = 80;
        int nd = (dmg * (100 - pct) + 50) / 100;
        if (nd < 1) nd = 1;
        serial_write("wincraft: mob armor reduced dmg=");
        serial_write_dec((uint64_t)orig_dmg);
        serial_write(" to ");
        serial_write_dec((uint64_t)nd);
        serial_write(" points=");
        serial_write_dec((uint64_t)mpts);
        serial_write("\n");
        dmg = nd;
        for (int ai = 0; ai < 4; ai++) {
            if (!m->armor[ai]) continue;
            if (m->adur[ai] > 0) m->adur[ai]--;
            if (m->adur[ai] <= 0) {
                log_mob_armor("broke", m->type, m->armor[ai], ai, 0);
                m->armor[ai] = 0;
            }
        }
    }
    m->hp -= dmg;
    m->hurt = 15;
    sfx_mob(m->type);
    if (m->hp <= 0) {
        m->alive = 0;
        wincraft_log("mob killed");
        log_mob("mob killed", m->type);
        /* loot on the ground (lot 0.1.810): meat, wool and drops; lot
         * 0.1.951: creeper gunpowder, zombie rotten flesh, skeleton bone
         * and arrows (Minecraft drops) */
        int li = 0, ln = 0, li2 = 0, ln2 = 0;
        switch (m->type) {
        case 0: li = WC_I_GUNPOWDER; ln = 1; break;
        case 1: li = WC_I_ROTTEN_FLESH; ln = 1; break;
        case 2: li = WC_I_BONE; ln = 1; li2 = WC_I_ARROW; ln2 = 1; break;
        case 3: li = WC_I_STRING; ln = 2; break;
        case 4: li = WC_I_RAW_BEEF; ln = 2; break;
        case 5: li = WC_I_RAW_PORK; ln = 2; break;
        case 6: li = WC_I_RAW_CHICKEN; ln = 1; li2 = WC_I_FEATHER; ln2 = 1; break;
        case 7: li = WC_B_WHITE_WOOL; ln = 1; break;
        /* lot 0.1.883: cow leather, blaze rod (the Nether fortresses) */
        case 9: li = WC_I_BLAZE_ROD; ln = 1; break;
        default: break;
        }
        if (m->type == 4) { li = WC_I_RAW_BEEF; ln = 2; li2 = WC_I_LEATHER; ln2 = 1; }
        if (li) spawn_item_drop_at(m->x, m->y + FQ / 4, m->z, li, ln, "mob drop");
        if (li2) spawn_item_drop_at(m->x, m->y + FQ / 4, m->z, li2, ln2, "mob drop");
        /* lot 0.1.952: a mob holding a weapon sometimes drops it on death
         * (half the kills, decided by the tick, the mob and the seed) */
        if (m->weapon) {
            uint32_t wr = hash_u32((uint32_t)timer_ticks(), (uint32_t)(157 + m->type), world_seed, 0x5A17u);
            int wdrop = (wr & 1) == 0;
            if (wdrop) spawn_item_drop_at(m->x, m->y + FQ / 4, m->z, m->weapon, 1, "mob drop");
            serial_write("wincraft: mob weapon ");
            serial_write(mob_weapon_name(m->weapon));
            serial_write(wdrop ? " dropped=1\n" : " dropped=0\n");
        }
        /* lot 0.1.958: worn armor pieces drop on death with about the
         * Minecraft chance (8.5 % each, rolled 1 in 16 by the tick, slot,
         * mob and seed) */
        for (int ai = 0; ai < 4; ai++) {
            if (!m->armor[ai]) continue;
            uint32_t ar = hash_u32((uint32_t)timer_ticks(), (uint32_t)(211 + ai * 7 + m->type), world_seed, 0x5A17u);
            int adrop = (ar % 12) == 0;   /* 8.3 %, close to Minecraft 8.5 % */
            if (adrop) spawn_item_drop_at(m->x, m->y + FQ / 4, m->z, mob_armor_item(m->armor[ai], ai), 1, "mob drop");
            log_mob_armor("drop", m->type, m->armor[ai], ai, adrop);
        }
        /* lot 0.1.893: Looting, each level adds one extra roll of the drop
         * (half the rolls succeed, decided by the tick, mob and seed) */
        int loot = li ? wcui_selected_ench(WC_ENCH_LOOTING) : 0;
        if (loot > 0) {
            int extra = 0;
            for (int k = 1; k <= loot; k++)
                if ((hash_u32((uint32_t)timer_ticks(), (uint32_t)(71 + k), world_seed, (uint32_t)m->type) & 1) == 0)
                    extra += ln;
            if (extra > 0) {
                spawn_item_drop_at(m->x, m->y + FQ / 4, m->z, li, extra, "looting drop");
                serial_write("wincraft: looting bonus ");
                serial_write(mob_name(m->type));
                serial_write(" extra=");
                serial_write_dec((uint64_t)extra);
                serial_write("\n");
            }
        }
        /* experience: 5 points for a hostile mob, 1 to 3 for an animal */
        int xpgain = mobdefs[m->type].hostile ? 5 : 1 + (int)(hash_u32((uint32_t)timer_ticks(), 17, world_seed, (uint32_t)m->type) % 3);
        wcui_xp_add(xpgain);
        serial_write("wincraft: xp +");
        serial_write_dec((uint64_t)xpgain);
        serial_write(" level=");
        serial_write_dec((uint64_t)wcui_xp_level());
        serial_write("\n");
        return 1;
    }
    serial_write("wincraft: mob hurt ");
    serial_write(mob_name(m->type));
    serial_write(" hp=");
    serial_write_dec((uint64_t)m->hp);
    serial_write("\n");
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
    day_time = 10500;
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
    /* the three buckets aim at liquids: the empty bucket aims at a source
     * (it passes through flowing liquid and plants to reach the source, as
     * a ray through grass does in Minecraft), a filled bucket pours onto the
     * near side of the liquid it meets; every other item aims at solid
     * blocks only (rays pass through water) */
    int sel = wcui_selected_item();
    /* lot 0.1.944: an empty glass bottle aims at a water source like the
     * empty bucket, so it can be filled on a water block */
    int fluids = (sel == WC_I_BUCKET || sel == WC_I_GLASS_BOTTLE) ? 3 :
                 (sel == WC_I_WATER_BUCKET || sel == WC_I_LAVA_BUCKET) ? 0 : 1;
    int hit = raycast(px, py + EYE_HEIGHT, pz, fx, fy, fz, 5 * FQ + FQ / 2,
                fluids,
                &bx, &by, &bz, &tnx, &tny, &tnz, &target_dist);
    if (hit) {
        target_valid = 1; tx_b = bx; ty_b = by; tz_b = bz;
        target_hy = py + EYE_HEIGHT + fmul(fy, target_dist);
    }
}

/* Lot 0.1.894: same rules as wincraft_logic.hpp (Fortune multiplier and
 * Silk Touch block list), kept local because the engine is plain C. */
static int wc_fortune_mult_c(int lvl, uint32_t h)
{
    if (lvl <= 0) return 1;
    return 1 + (int)(h % (uint32_t)(lvl + 1));
}
static int wc_silk_touch_block_c(int block)
{
    switch (block) {
    case WC_B_STONE: case WC_B_GRASS: case WC_B_GLASS: case WC_B_ICE:
    case WC_B_BOOKSHELF: case WC_B_GLOWSTONE: case WC_B_SANDSTONE:
    case WC_B_COAL_ORE: case WC_B_IRON_ORE: case WC_B_GOLD_ORE:
    case WC_B_DIAMOND_ORE: case WC_B_REDSTONE_ORE: case WC_B_LAPIS_ORE:
    case WC_B_NETHER_QUARTZ_ORE:
        return 1;
    default:
        return 0;
    }
}
static int wc_can_plant_wart_c(int target) { return target == WC_B_SOUL_SAND; }

/* Lot 0.1.944: same potion rules as wincraft_logic.hpp, kept local because
 * the engine is plain C. */
enum { WC_FX_NONE_C = 0, WC_FX_HEAL_C, WC_FX_STRENGTH_C, WC_FX_SPEED_C };
static int wc_potion_effect_c(int id)
{
    switch (id) {
    case WC_I_POTION_HEALING: return WC_FX_HEAL_C;
    case WC_I_POTION_STRENGTH: case WC_I_POTION_STRENGTH_LONG: return WC_FX_STRENGTH_C;
    case WC_I_POTION_SPEED: case WC_I_POTION_SPEED_LONG: return WC_FX_SPEED_C;
    default: return WC_FX_NONE_C;
    }
}
static int wc_potion_is_drink_c(int id)
{
    return id == WC_I_POTION_WATER || id == WC_I_POTION_AWKWARD || wc_potion_effect_c(id) != WC_FX_NONE_C;
}
static int wc_potion_ticks_c(int id)
{
    if (id == WC_I_POTION_STRENGTH || id == WC_I_POTION_SPEED) return 3600;
    if (id == WC_I_POTION_STRENGTH_LONG || id == WC_I_POTION_SPEED_LONG) return 9600;
    return 0;
}
static int wc_brew_result_c(int base, int ing)
{
    if (base == WC_I_POTION_WATER && ing == WC_I_NETHER_WART) return WC_I_POTION_AWKWARD;
    if (base == WC_I_POTION_AWKWARD) {
        if (ing == WC_I_GHAST_TEAR) return WC_I_POTION_HEALING;
        if (ing == WC_I_BLAZE_POWDER) return WC_I_POTION_STRENGTH;
        if (ing == WC_I_SUGAR) return WC_I_POTION_SPEED;
        return 0;
    }
    if (ing == WC_I_REDSTONE_DUST) {
        if (base == WC_I_POTION_STRENGTH) return WC_I_POTION_STRENGTH_LONG;
        if (base == WC_I_POTION_SPEED) return WC_I_POTION_SPEED_LONG;
    }
    return 0;
}
static int wc_brew_pick_c(int base, int wart, int tear, int sugar, int blaze, int redstone)
{
    if (base == WC_I_POTION_WATER) return wart ? WC_I_NETHER_WART : 0;
    if (base == WC_I_POTION_AWKWARD) {
        if (tear) return WC_I_GHAST_TEAR;
        if (sugar) return WC_I_SUGAR;
        if (blaze) return WC_I_BLAZE_POWDER;
        return 0;
    }
    if (base == WC_I_POTION_STRENGTH || base == WC_I_POTION_SPEED)
        return redstone ? WC_I_REDSTONE_DUST : 0;
    return 0;
}
static int wc_redstone_drop_c(uint32_t h) { return 4 + (int)(h & 1); }

static uint8_t drop_of(uint8_t b)
{
    switch (b) {
    case WC_B_GRASS: return WC_B_DIRT;
    case WC_B_FARMLAND: return WC_B_DIRT;
    case WC_B_TALL_GRASS: return WC_I_WHEAT_SEEDS;
    case WC_B_WHEAT_0: case WC_B_WHEAT_1: case WC_B_WHEAT_2: return WC_I_WHEAT_SEEDS;
    case WC_B_STONE: return WC_B_COBBLESTONE;
    case WC_B_COAL_ORE: return WC_I_COAL;
    case WC_B_DIAMOND_ORE: return WC_I_DIAMOND;
    case WC_B_WATER: return WC_B_AIR;
    case WC_B_LAVA: return WC_B_AIR;
    case WC_B_NETHER_PORTAL: return WC_B_AIR;
    case WC_B_NETHER_QUARTZ_ORE: return WC_I_QUARTZ;
    case WC_B_LAPIS_ORE: return WC_I_LAPIS;
    case WC_B_NETHER_WART: return WC_I_NETHER_WART;
    case WC_B_BEDROCK: return WC_B_AIR;
    case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN: return WC_B_DOOR;
    case WC_B_BIRCH_DOOR_UP: case WC_B_BIRCH_DOOR_OPEN: case WC_B_BIRCH_DOOR_UP_OPEN: return WC_B_BIRCH_DOOR;
    case WC_B_SPRUCE_DOOR_UP: case WC_B_SPRUCE_DOOR_OPEN: case WC_B_SPRUCE_DOOR_UP_OPEN: return WC_B_SPRUCE_DOOR;
    case WC_B_ACACIA_DOOR_UP: case WC_B_ACACIA_DOOR_OPEN: case WC_B_ACACIA_DOOR_UP_OPEN: return WC_B_ACACIA_DOOR;
    case WC_B_IRON_DOOR_UP: case WC_B_IRON_DOOR_OPEN: case WC_B_IRON_DOOR_UP_OPEN: return WC_B_IRON_DOOR;
    case WC_B_REDSTONE_TORCH_OFF: return WC_B_REDSTONE_TORCH;
    case WC_B_LEVER_ON: return WC_B_LEVER_OFF;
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
        int lower_y = (door_state(b) & 1) ? by - 1 : by;
        uint8_t lo = lower_y >= 0 ? get_block(bx, lower_y, bz) : WC_B_AIR;
        uint8_t up = lower_y + 1 < WY ? get_block(bx, lower_y + 1, bz) : WC_B_AIR;
        if (is_door(lo)) { set_block_raw(bx, lower_y, bz, WC_B_AIR); record_edit(bx, lower_y, bz, WC_B_AIR); }
        if (is_door(up)) { set_block_raw(bx, lower_y + 1, bz, WC_B_AIR); record_edit(bx, lower_y + 1, bz, WC_B_AIR); }
        b = (uint8_t)door_base(door_wood(b));
    } else if (is_bed(b)) {
        /* breaking either part removes the whole bed, one bed item drops */
        static const int8_t bdx[4] = { 1, -1, 0, 0 }, bdz[4] = { 0, 0, 1, -1 };
        int facing = (b - WC_B_BED_BASE) >> 1, part = (b - WC_B_BED_BASE) & 1;
        int ox = part ? bx - bdx[facing] : bx + bdx[facing];
        int oz = part ? bz - bdz[facing] : bz + bdz[facing];
        uint8_t ob = (ox >= 0 && ox < WX && oz >= 0 && oz < WZ) ? get_block(ox, by, oz) : WC_B_AIR;
        set_block_raw(bx, by, bz, WC_B_AIR); record_edit(bx, by, bz, WC_B_AIR);
        if (is_bed(ob)) {
            set_block_raw(ox, by, oz, WC_B_AIR); record_edit(ox, by, oz, WC_B_AIR);
            rebuild_faces_around(ox, oz);
            light_update_at(ox, oz);
        }
        b = WC_B_BED_BASE;
    } else {
        set_block_raw(bx, by, bz, WC_B_AIR);
        record_edit(bx, by, bz, WC_B_AIR);
    }
    rebuild_faces_around(bx, bz);
    if (b == WC_B_OBSIDIAN) {
        /* breaking the obsidian frame closes the portal blocks next to it */
        static const int p6[6][3] = { {1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,1,0},{0,-1,0} };
        for (int d = 0; d < 6; d++) {
            int nx = bx + p6[d][0], ny = by + p6[d][1], nz = bz + p6[d][2];
            if (nx < 0 || nx >= WX || ny < 0 || ny >= WY || nz < 0 || nz >= WZ) continue;
            if (world[widx(nx, ny, nz)] != WC_B_NETHER_PORTAL) continue;
            set_block_raw(nx, ny, nz, WC_B_AIR);
            record_edit(nx, ny, nz, WC_B_AIR);
            flow_lvl[widx(nx, ny, nz)] = 0;
            rebuild_faces_around(nx, nz);
            light_update_at(nx, nz);
            serial_write("wincraft: nether portal closed\n");
        }
    }
    uint8_t drop = drop_of(b);
    int drop_n = 1;
    /* lot 0.1.831: gravel sometimes gives flint (like Minecraft), decided by
     * the absolute column so the same block always gives the same loot */
    if (b == WC_B_GRAVEL && drop == WC_B_GRAVEL &&
        (hash_u32((uint32_t)(org_x + bx), (uint32_t)(org_z + bz), 23, world_seed) & 3) == 0)
        drop = WC_I_FLINT;
    /* lot 0.1.807: Minecraft tool rule. A block that needs a pickaxe tier
     * (mine_require: stone, coal ore, iron/gold ore, diamond/redstone ore)
     * drops nothing when the held tool is weaker; the block still breaks. */
    int req = wcui_mine_require((int)b);
    if (req > 0 && wcui_mine_tool() < req) {
        drop = WC_B_AIR;
        serial_write("wincraft: block needs a stronger pickaxe ");
        serial_write_dec((uint64_t)b);
        serial_write(" need=");
        serial_write_dec((uint64_t)req);
        serial_write(" tool=");
        serial_write_dec((uint64_t)wcui_mine_tool());
        serial_write("\n");
    }
    /* lot 0.1.894: Silk Touch makes stone, ores, grass, glass, ice,
     * glowstone, bookshelf and sandstone drop themselves; Fortune multiplies
     * the ore item drops (coal, diamond, quartz, lapis) by 1..(level+1). */
    int silk = wcui_selected_ench(WC_ENCH_SILK_TOUCH);
    int fort = wcui_selected_ench(WC_ENCH_FORTUNE);
    int silk_drop = 0;
    if (silk > 0 && drop != WC_B_AIR && wc_silk_touch_block_c((int)b)) {
        drop = b; drop_n = 1; silk_drop = 1;
        serial_write("wincraft: silk touch block=");
        serial_write_dec((uint64_t)b);
        serial_write("\n");
    }
    if (!silk_drop) {
        if (b == WC_B_WHEAT_3) { drop = WC_I_WHEAT; drop_n = 1; }
        /* lot 0.1.883: a bookshelf drops its three books, like Minecraft */
        if (b == WC_B_BOOKSHELF) { drop = WC_I_BOOK; drop_n = 3; }
        /* lot 0.1.893: lapis ore gives 4 to 8 lapis, nether wart 1 to 2 */
        uint32_t fh = hash_u32((uint32_t)(org_x + bx), (uint32_t)(org_z + bz), 37, world_seed);
        int fm = wc_fortune_mult_c(fort, fh);
        if (b == WC_B_LAPIS_ORE) {
            drop = WC_I_LAPIS;
            drop_n = (4 + (int)(hash_u32((uint32_t)(org_x + bx), (uint32_t)(org_z + bz), 29, world_seed) % 5)) * fm;
        }
        if (b == WC_B_COAL_ORE || b == WC_B_DIAMOND_ORE || b == WC_B_NETHER_QUARTZ_ORE)
            drop_n = fm;
        if (b == WC_B_NETHER_WART) {
            drop = WC_I_NETHER_WART;
            drop_n = 1 + (int)(hash_u32((uint32_t)(org_x + bx), (uint32_t)(org_z + bz), 31, world_seed) & 1);
        }
        /* lot 0.1.944: redstone ore gives 4 or 5 redstone dust (Minecraft),
         * the duration ingredient, multiplied by Fortune */
        if (b == WC_B_REDSTONE_ORE) {
            drop = WC_I_REDSTONE_DUST;
            drop_n = wc_redstone_drop_c(fh) * fm;
        }
        if (fort > 0 && fm > 1 && (b == WC_B_LAPIS_ORE || b == WC_B_COAL_ORE ||
                                   b == WC_B_DIAMOND_ORE || b == WC_B_NETHER_QUARTZ_ORE ||
                                   b == WC_B_REDSTONE_ORE)) {
            serial_write("wincraft: fortune bonus block=");
            serial_write_dec((uint64_t)b);
            serial_write(" mult=");
            serial_write_dec((uint64_t)fm);
            serial_write(" drop=");
            serial_write_dec((uint64_t)drop_n);
            serial_write("\n");
        }
    }
    if (drop != WC_B_AIR && !creative) {
        spawn_item_drop(bx, by, bz, drop, drop_n);
        if (b == WC_B_WHEAT_3) spawn_item_drop(bx, by, bz, WC_I_WHEAT_SEEDS, 1);
    }
    if (!creative) wcui_tool_use();
    serial_write("wincraft: block broken ");
    serial_write_dec((uint64_t)b);
    serial_write(" at ");
    serial_write_dec((uint64_t)bx); serial_write(",");
    serial_write_dec((uint64_t)by); serial_write(",");
    serial_write_dec((uint64_t)bz);
    serial_write("\n");
    sfx_break(b);
    light_update_at(bx, bz);
    redstone_update_around(bx, by, bz);   /* a broken lever or torch releases its power */
    mine_prog = 0;
    view_valid = 0;
    compute_target();
}

/* Hold the left button: the targeted block breaks after its hardness time
 * (mine_ticks in wincraft_logic.hpp: faster with a better pickaxe). */
static void update_mining(int left, int steps)
{
    if (!left) { mine_prog = 0; return; }
    if (!target_valid || mob_target_valid) { mine_prog = 0; return; }
    uint8_t b = get_block(tx_b, ty_b, tz_b);
    int need = wcui_mine_ticks((int)b, (int)bdef[b].hard);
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

static void log_creative_place(int id)
{
    serial_write("wincraft: creative place ");
    serial_write_dec((uint64_t)id);
    serial_write(" count=");
    serial_write_dec((uint64_t)wcui_inv_count(id));
    serial_write("\n");
}

/* ---- redstone (lot 0.1.803) ------------------------------------------- */
/* Simple redstone rules, checked around any changed block:
 *  - a lit lever powers its six neighbours;
 *  - a redstone torch is lit by default and goes unlit when a lit lever
 *    touches it (it does not power while unlit);
 *  - an iron door opens while a lit lever or a lit redstone torch touches
 *    either of its two halves, and closes when the power goes away (never on
 *    the player). The door never opens by hand. Every change is logged as
 *    "wincraft: redstone lever on|off at x,y,z", "wincraft: redstone torch
 *    on|off at x,y,z" or "wincraft: redstone door open|close at x,y,z". */
static int redstone_lever_near(int x, int y, int z)
{
    static const int8_t d6[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    for (int d = 0; d < 6; d++) {
        int nx = x + d6[d][0], ny = y + d6[d][1], nz = z + d6[d][2];
        if (nx < 0 || nx >= WX || ny < 0 || ny >= WY || nz < 0 || nz >= WZ) continue;
        if (get_block(nx, ny, nz) == WC_B_LEVER_ON) return 1;
    }
    return 0;
}
static int redstone_power_near(int x, int y, int z)
{
    static const int8_t d6[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    for (int d = 0; d < 6; d++) {
        int nx = x + d6[d][0], ny = y + d6[d][1], nz = z + d6[d][2];
        if (nx < 0 || nx >= WX || ny < 0 || ny >= WY || nz < 0 || nz >= WZ) continue;
        uint8_t b = get_block(nx, ny, nz);
        if (b == WC_B_LEVER_ON || b == WC_B_REDSTONE_TORCH) return 1;
    }
    return 0;
}
static void redstone_update_around(int cx, int cy, int cz)
{
    int x0 = cx - 2, x1 = cx + 2, y0 = cy - 2, y1 = cy + 2, z0 = cz - 2, z1 = cz + 2;
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 > WX - 1) x1 = WX - 1;
    if (z1 > WZ - 1) z1 = WZ - 1;
    if (y0 < 0) y0 = 0;
    if (y1 > WY - 1) y1 = WY - 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
                for (int x = x0; x <= x1; x++) {
                    uint8_t b = world[widx(x, y, z)];
                    if (pass == 0) {
                        if (!is_redstone_torch(b)) continue;
                        uint8_t nb = redstone_lever_near(x, y, z) ?
                                     WC_B_REDSTONE_TORCH_OFF : WC_B_REDSTONE_TORCH;
                        if (nb == b) continue;
                        set_block_raw(x, y, z, nb);
                        record_edit(x, y, z, nb);
                        serial_write(nb == WC_B_REDSTONE_TORCH ?
                                     "wincraft: redstone torch on at " :
                                     "wincraft: redstone torch off at ");
                        serial_write_dec((uint64_t)x); serial_write(",");
                        serial_write_dec((uint64_t)y); serial_write(",");
                        serial_write_dec((uint64_t)z); serial_write("\n");
                        rebuild_faces_around(x, z);
                        light_update_at(x, z);
                    } else {
                        if (!is_iron_door(b)) continue;
                        int lower_y = (door_state(b) & 1) ? y - 1 : y;
                        if (lower_y < 0 || lower_y + 1 >= WY) continue;
                        uint8_t lo = world[widx(x, lower_y, z)];
                        if (!is_iron_door(lo)) continue;
                        int powered = redstone_power_near(x, lower_y, z) ||
                                      redstone_power_near(x, lower_y + 1, z);
                        int open = (door_state(lo) & 2) != 0;
                        if (powered == open) continue;
                        if (!powered && (cell_hits_player(x, lower_y, z) ||
                                         cell_hits_player(x, lower_y + 1, z))) continue;
                        uint8_t nlo = (uint8_t)(WC_B_IRON_DOOR + (powered ? 2 : 0));
                        uint8_t nup = (uint8_t)(nlo + 1);
                        set_block_raw(x, lower_y, z, nlo);
                        record_edit(x, lower_y, z, nlo);
                        set_block_raw(x, lower_y + 1, z, nup);
                        record_edit(x, lower_y + 1, z, nup);
                        serial_write(powered ? "wincraft: redstone door open at " :
                                               "wincraft: redstone door close at ");
                        serial_write_dec((uint64_t)x); serial_write(",");
                        serial_write_dec((uint64_t)lower_y); serial_write(",");
                        serial_write_dec((uint64_t)z); serial_write("\n");
                        rebuild_faces_around(x, z);
                        light_update_at(x, z);
                        sfx(powered ? SFX_DOOR_OPEN : SFX_DOOR_CLOSE);
                    }
                }
    }
}

/* lot 0.1.944: potions. Drinking a potion consumes it from the hand (right
 * click in play mode) and applies its effect: healing restores 2 hearts at
 * once, strength adds 3 attack damage, speed multiplies walking speed by 1.2
 * for 3:00 (8:00 with redstone). Water and awkward potions are drinkable
 * with no effect, like Minecraft. */
static void potion_effect_name(int eff, const char **nm)
{
    *nm = eff == WC_FX_HEAL_C ? "heal" : eff == WC_FX_STRENGTH_C ? "strength" :
          eff == WC_FX_SPEED_C ? "speed" : "none";
}
static void drink_potion(int id)
{
    if (wcui_inv_count(id) <= 0) return;
    if (!creative) wcui_inv_take(id, 1);
    int eff = wc_potion_effect_c(id);
    if (eff == WC_FX_HEAL_C) {
        health += 4;
        if (health > 20) health = 20;
    } else if (eff == WC_FX_STRENGTH_C) {
        int c = wc_potion_ticks_c(id) * 5;
        if (c > fx_strength) fx_strength = c;
    } else if (eff == WC_FX_SPEED_C) {
        int c = wc_potion_ticks_c(id) * 5;
        if (c > fx_speed) fx_speed = c;
    }
    const char *nm; potion_effect_name(eff, &nm);
    serial_write("wincraft: potion drank item=");
    serial_write_dec((uint64_t)id);
    serial_write(" effect=");
    serial_write(nm);
    serial_write(" health=");
    serial_write_dec((uint64_t)health);
    serial_write(" strength=");
    serial_write_dec((uint64_t)(fx_strength / 5));
    serial_write(" speed=");
    serial_write_dec((uint64_t)(fx_speed / 5));
    serial_write("\n");
    sfx(SFX_EAT);
}
/* Brewing stand (alambic). The stand takes one bottle from the hand and the
 * ingredient it needs from the inventory, burns one blaze powder as fuel (a
 * strength potion needs one more blaze powder as its ingredient) and gives
 * back the brewed potion. Recipes: water + nether wart = awkward; awkward +
 * ghast tear = healing; awkward + blaze powder = strength; awkward + sugar =
 * speed; strength or speed + redstone dust = extended duration. */
static void brew_stand_use(void)
{
    int sel = wcui_selected_item();
    int ing = wc_brew_pick_c(sel,
        wcui_inv_count(WC_I_NETHER_WART) > 0, wcui_inv_count(WC_I_GHAST_TEAR) > 0,
        wcui_inv_count(WC_I_SUGAR) > 0, wcui_inv_count(WC_I_BLAZE_POWDER) > 0,
        wcui_inv_count(WC_I_REDSTONE_DUST) > 0);
    int res = ing ? wc_brew_result_c(sel, ing) : 0;
    if (!res) {
        serial_write("wincraft: brewing stand no recipe item=");
        serial_write_dec((uint64_t)sel);
        serial_write("\n");
        wincraft_log("brewing stand needs a bottle and an ingredient");
        return;
    }
    int need_fuel = 1 + (ing == WC_I_BLAZE_POWDER ? 1 : 0);
    if (wcui_inv_count(WC_I_BLAZE_POWDER) < need_fuel) {
        serial_write("wincraft: brewing stand no blaze powder\n");
        wincraft_log("brewing stand has no blaze powder");
        return;
    }
    if (!creative) {
        if (ing == WC_I_BLAZE_POWDER) {
            if (!wcui_inv_take(WC_I_BLAZE_POWDER, 2)) return;
        } else if (!wcui_inv_take(ing, 1) || !wcui_inv_take(WC_I_BLAZE_POWDER, 1)) return;
        wcui_bucket_swap(sel, res);
    } else {
        wcui_inv_add(res, 1);
    }
    serial_write("wincraft: brewed potion ");
    serial_write_dec((uint64_t)res);
    serial_write(" from base=");
    serial_write_dec((uint64_t)sel);
    serial_write(" ingredient=");
    serial_write_dec((uint64_t)ing);
    serial_write(" fuel=blaze_powder\n");
    sfx(SFX_CRAFT);
}

/* lot 0.1.948: villager trade screen. Right click on a villager opens the
 * fixed offer list; the screen itself is drawn and clicked in
 * wincraft_ui.cpp (wcui_trade_*), the engine only logs the results. */
static void open_villager_trade(void)
{
    g_state = WC_SC_TRADE;
    wcui_set_screen(WC_SC_TRADE);
    wcui_trade_open();
    serial_write("wincraft: villager trade opened\n");
    sfx(SFX_CLICK);
}
static void log_trade_result(int res)
{
    int i = wcui_trade_selected();
    int in_id = 0, in_n = 0, out_id = 0, out_n = 0;
    if (!wcui_trade_offer_info(i, &in_id, &in_n, &out_id, &out_n)) return;
    if (res == 1) {
        serial_write("wincraft: villager trade offer=");
        serial_write_dec((uint64_t)(i + 1));
        serial_write(" in="); serial_write_dec((uint64_t)in_id);
        serial_write(" x"); serial_write_dec((uint64_t)in_n);
        serial_write(" out="); serial_write_dec((uint64_t)out_id);
        serial_write(" x"); serial_write_dec((uint64_t)out_n);
        serial_write(" emerald="); serial_write_dec((uint64_t)wcui_inv_count(WC_I_EMERALD));
        serial_write(" wheat="); serial_write_dec((uint64_t)wcui_inv_count(WC_I_WHEAT));
        serial_write(" bread="); serial_write_dec((uint64_t)wcui_inv_count(WC_I_BREAD));
        serial_write(" iron_pickaxe="); serial_write_dec((uint64_t)wcui_inv_count(WC_I_IRON_PICKAXE));
        serial_write("\n");
        wincraft_log("villager trade done");
        sfx(SFX_CLICK);
    } else if (res == 2) {
        serial_write("wincraft: villager trade missing offer=");
        serial_write_dec((uint64_t)(i + 1));
        serial_write("\n");
        wincraft_log("villager trade missing items");
    } else if (res == 3) {
        serial_write("wincraft: villager trade select offer=");
        serial_write_dec((uint64_t)(i + 1));
        serial_write("\n");
        sfx(SFX_CLICK);
    }
}

/* lot 0.1.893: the enchanting table opens its own 3-offer screen; the offers
 * are drawn from the world seed and the table position (wcui_enchant_open) */
static void open_enchant_table(int bx, int by, int bz)
{
    g_state = WC_SC_ENCHANT;
    wcui_set_screen(WC_SC_ENCHANT);
    wcui_enchant_open(world_seed, org_x + bx, by, org_z + bz);
    wincraft_log("enchanting table opened");
    sfx(SFX_CLICK);
}

static void key_place_or_use(void)
{
    int sel = wcui_selected_item();
    /* lot 0.1.877: the bow is drawn while the right button is held and
     * released in bow_frame(), not on the click edge */
    /* lot 0.1.883: right click on an enchanting table enchants the held bow
     * or armor piece even while a bow is selected (bow draw otherwise takes
     * every right click) */
    if (target_valid && get_block(tx_b, ty_b, tz_b) == WC_B_ENCHANTING_TABLE) {
        open_enchant_table(tx_b, ty_b, tz_b);
        return;
    }
    /* lot 0.1.944: brewing stand interaction (right click with a bottle) */
    if (target_valid && get_block(tx_b, ty_b, tz_b) == WC_B_BREWING_STAND) {
        brew_stand_use();
        return;
    }
    if (sel == WC_I_BOW) return;
    /* lot 0.1.948: right click on a villager opens the trade screen, like
     * Minecraft (the villager is passive, it never hits back). The bow
     * keeps its priority above so a shot aimed at a villager still fires. */
    if (mob_target_valid && mobs[mob_target].alive && mobs[mob_target].type == 8) {
        open_villager_trade();
        return;
    }
    /* lot 0.1.883: shears on a sheep: the wool (and one feather) drop, the
     * sheep stays sheared for 20 s and the shears wear by one point */
    if (sel == WC_I_SHEARS && mob_target_valid) {
        struct mob *sm = &mobs[mob_target];
        if (sm->type == 7) {
            if (sm->sheared) { wincraft_log("sheep already sheared"); return; }
            spawn_item_drop_at(sm->x, sm->y + FQ / 4, sm->z, WC_B_WHITE_WOOL, 1, "sheep wool");
            spawn_item_drop_at(sm->x, sm->y + FQ / 4, sm->z, WC_I_FEATHER, 1, "sheep feather");
            sm->sheared = 1; sm->shear_t = 2000;
            wincraft_log("sheared sheep drops wool=1 feather=1");
            sfx_mob(7);
            if (!creative) wcui_tool_use();
            return;
        }
    }
    /* lot 0.1.944: drinkable potions (water, awkward, healing, strength,
     * speed and the redstone-extended ones) are drunk with a right click */
    if (wc_potion_is_drink_c(sel)) { drink_potion(sel); return; }
    /* lot 0.1.944: an empty glass bottle fills on a water block */
    if (sel == WC_I_GLASS_BOTTLE) {
        if (!target_valid) return;
        if (get_block(tx_b, ty_b, tz_b) != WC_B_WATER) return;
        if (creative) wcui_inv_add(WC_I_POTION_WATER, 1);
        else wcui_bucket_swap(WC_I_GLASS_BOTTLE, WC_I_POTION_WATER);
        serial_write("wincraft: filled water bottle at ");
        serial_write_dec((uint64_t)tx_b); serial_write(",");
        serial_write_dec((uint64_t)ty_b); serial_write(",");
        serial_write_dec((uint64_t)tz_b);
        serial_write("\n");
        sfx(SFX_CLICK);
        return;
    }
    /* food: bread, cooked and raw meats (food_value in wincraft_logic.hpp) */
    if (wcui_is_food(sel) > 0) {
        char lb[64]; int n = 0;
        const char *s = "ate ";
        while (*s) lb[n++] = *s++;
        const char *nm = wcui_item_name(sel);
        while (nm && *nm && n < 56) lb[n++] = *nm++;
        lb[n] = 0;
        int fv = wcui_eat_selected();
        if (fv > 0) {
            hunger = wc_surv_eat(hunger, fv);
            wincraft_log(lb);
            sfx(SFX_EAT);
        }
        return;
    }
    /* lot 0.1.831: flint and steel lights an obsidian Nether portal frame */
    if (sel == WC_I_FLINT_AND_STEEL) {
        if (!target_valid) return;
        if (try_light_portal(tx_b, ty_b, tz_b)) {
            if (!creative) wcui_tool_use();
            view_valid = 0;
            compute_target();
        }
        return;
    }
    /* hoe: till grass or dirt into farmland (lot 0.1.810) */
    if (wcui_selected_tool_kind() == 5 && target_valid) {
        uint8_t hb = get_block(tx_b, ty_b, tz_b);
        if ((hb == WC_B_GRASS || hb == WC_B_DIRT) && get_block(tx_b, ty_b + 1, tz_b) == WC_B_AIR) {
            set_block_raw(tx_b, ty_b, tz_b, WC_B_FARMLAND);
            record_edit(tx_b, ty_b, tz_b, WC_B_FARMLAND);
            rebuild_faces_around(tx_b, tz_b);
            light_update_at(tx_b, tz_b);
            if (!creative) wcui_tool_use();
            sfx_place(WC_B_FARMLAND);
            serial_write("wincraft: farmland tilled at ");
            serial_write_dec((uint64_t)tx_b); serial_write(",");
            serial_write_dec((uint64_t)ty_b); serial_write(",");
            serial_write_dec((uint64_t)tz_b); serial_write("\n");
            view_valid = 0;
            compute_target();
            return;
        }
    }
    /* lot 0.1.894: nether wart is replanted on soul sand, like Minecraft */
    if (sel == WC_I_NETHER_WART) {
        if (!target_valid) return;
        int pxb = tx_b, pyb = ty_b, pzb = tz_b;
        if (get_block(pxb, pyb, pzb) == WC_B_SOUL_SAND) pyb++;
        if (!wc_can_plant_wart_c((int)get_block(pxb, pyb - 1, pzb))) return;
        if (pyb >= WY || get_block(pxb, pyb, pzb) != WC_B_AIR) return;
        set_block_raw(pxb, pyb, pzb, WC_B_NETHER_WART);
        record_edit(pxb, pyb, pzb, WC_B_NETHER_WART);
        rebuild_faces_around(pxb, pzb);
        light_update_at(pxb, pzb);
        if (!creative) wcui_inv_take(sel, 1);
        sfx_place(WC_B_SOUL_SAND);
        serial_write("wincraft: nether wart planted at ");
        serial_write_dec((uint64_t)pxb); serial_write(",");
        serial_write_dec((uint64_t)pyb); serial_write(",");
        serial_write_dec((uint64_t)pzb); serial_write("\n");
        view_valid = 0;
        compute_target();
        return;
    }
    /* wheat seeds: plant on farmland (the cell above the tilled soil) */
    if (sel == WC_I_WHEAT_SEEDS) {
        if (!target_valid) return;
        int pxb = tx_b, pyb = ty_b, pzb = tz_b;
        if (get_block(pxb, pyb, pzb) == WC_B_FARMLAND) pyb++;
        if (get_block(pxb, pyb - 1, pzb) != WC_B_FARMLAND) return;
        if (get_block(pxb, pyb, pzb) != WC_B_AIR) return;
        if (pyb >= WY) return;
        set_block_raw(pxb, pyb, pzb, WC_B_WHEAT_0);
        record_edit(pxb, pyb, pzb, WC_B_WHEAT_0);
        rebuild_faces_around(pxb, pzb);
        light_update_at(pxb, pzb);
        if (!creative) wcui_inv_take(sel, 1);
        sfx_place(WC_B_FARMLAND);
        serial_write("wincraft: wheat planted at ");
        serial_write_dec((uint64_t)pxb); serial_write(",");
        serial_write_dec((uint64_t)pyb); serial_write(",");
        serial_write_dec((uint64_t)pzb); serial_write("\n");
        view_valid = 0;
        compute_target();
        return;
    }
    /* buckets: an empty bucket takes a source cell (flow level 0) and gives
     * back the filled bucket; a filled bucket pours a source cell onto air or
     * a plant and gives back the empty bucket. Like Minecraft, only a source
     * can be taken, never a flowing cell. */
    if (sel == WC_I_BUCKET || sel == WC_I_WATER_BUCKET || sel == WC_I_LAVA_BUCKET) {
        if (!target_valid) return;
        int bx = tx_b + tnx, by = ty_b + tny, bz = tz_b + tnz;
        if (sel == WC_I_BUCKET) {
            uint8_t tb = get_block(tx_b, ty_b, tz_b);
            if (tb != WC_B_WATER && tb != WC_B_LAVA) return;
            if (flow_lvl[widx(tx_b, ty_b, tz_b)] != 0) return;
            int lava = tb == WC_B_LAVA;
            set_block_raw(tx_b, ty_b, tz_b, WC_B_AIR);
            record_edit(tx_b, ty_b, tz_b, WC_B_AIR);
            rebuild_faces_around(tx_b, tz_b);
            light_update_at(tx_b, tz_b);
            wcui_bucket_swap(sel, lava ? WC_I_LAVA_BUCKET : WC_I_WATER_BUCKET);
            serial_write(lava ? "wincraft: bucket filled lava at " : "wincraft: bucket filled water at ");
            serial_write_dec((uint64_t)tx_b); serial_write(",");
            serial_write_dec((uint64_t)ty_b); serial_write(",");
            serial_write_dec((uint64_t)tz_b); serial_write("\n");
            sfx(SFX_SPLASH);
            view_valid = 0;
            compute_target();
            return;
        }
        if (bx < 1 || bx >= WX - 1 || by < 1 || by >= WY - 1 || bz < 1 || bz >= WZ - 1) return;
        uint8_t cur = get_block(bx, by, bz);
        if (cur != WC_B_AIR && cur != WC_B_TALL_GRASS && cur != WC_B_FLOWER) return;
        if (cell_hits_player(bx, by, bz)) return;
        int lava = sel == WC_I_LAVA_BUCKET;
        /* lot 0.1.841: water evaporates at once in the Nether (the bucket
         * comes back empty, like Minecraft) */
        if (!lava && dim) {
            wcui_bucket_swap(sel, WC_I_BUCKET);
            serial_write("wincraft: water evaporates at ");
            serial_write_dec((uint64_t)bx); serial_write(",");
            serial_write_dec((uint64_t)by); serial_write(",");
            serial_write_dec((uint64_t)bz); serial_write("\n");
            sfx(SFX_SPLASH);
            view_valid = 0;
            compute_target();
            return;
        }
        uint8_t liq = lava ? WC_B_LAVA : WC_B_WATER;
        set_block_raw(bx, by, bz, liq);
        flow_lvl[widx(bx, by, bz)] = 0;
        record_edit(bx, by, bz, liq);
        rebuild_faces_around(bx, bz);
        light_update_at(bx, bz);
        wcui_bucket_swap(sel, WC_I_BUCKET);
        serial_write(lava ? "wincraft: bucket placed lava at " : "wincraft: bucket placed water at ");
        serial_write_dec((uint64_t)bx); serial_write(",");
        serial_write_dec((uint64_t)by); serial_write(",");
        serial_write_dec((uint64_t)bz); serial_write("\n");
        sfx(SFX_SPLASH);
        view_valid = 0;
        compute_target();
        return;
    }
    if (target_valid) {
        uint8_t tb = get_block(tx_b, ty_b, tz_b);
        if (is_lever(tb)) {
            /* right click on a lever toggles it and updates the redstone
             * around it (torches, iron doors) */
            uint8_t nb = tb == WC_B_LEVER_OFF ? WC_B_LEVER_ON : WC_B_LEVER_OFF;
            set_block_raw(tx_b, ty_b, tz_b, nb);
            record_edit(tx_b, ty_b, tz_b, nb);
            rebuild_faces_around(tx_b, tz_b);
            serial_write(nb == WC_B_LEVER_ON ? "wincraft: redstone lever on at " :
                                               "wincraft: redstone lever off at ");
            serial_write_dec((uint64_t)tx_b); serial_write(",");
            serial_write_dec((uint64_t)ty_b); serial_write(",");
            serial_write_dec((uint64_t)tz_b); serial_write("\n");
            sfx(SFX_CLICK);
            redstone_update_around(tx_b, ty_b, tz_b);
            view_valid = 0;
            compute_target();
            return;
        }
        if (is_door(tb)) {
            if (door_wood(tb) == 4) {
                /* iron door: no hand opening, only redstone power */
                serial_write("wincraft: iron door locked by hand\n");
                return;
            }
            /* right click on a door: opens or closes both halves, same wood */
            int base = door_base(door_wood(tb));
            int lower_y = (door_state(tb) & 1) ? ty_b - 1 : ty_b;   /* state 1 and 3 are the upper half */
            if (lower_y < 0 || lower_y + 1 >= WY) return;
            uint8_t lo = get_block(tx_b, lower_y, tz_b), up = get_block(tx_b, lower_y + 1, tz_b);
            if (!is_door(lo) || !is_door(up)) return;
            if (door_wood(lo) != door_wood(up)) return;
            int open = door_state(tb) < 2;                        /* state 0, 1: closed */
            if (!open) {
                /* never close a door on the player */
                if (cell_hits_player(tx_b, lower_y, tz_b) || cell_hits_player(tx_b, lower_y + 1, tz_b)) return;
            }
            uint8_t nlo = (uint8_t)(open ? base + 2 : base);
            uint8_t nup = (uint8_t)(open ? base + 3 : base + 1);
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
        /* a second slab of the same material in the opposite half of the
         * clicked cell makes the full block (like Minecraft) */
        if (is_slab(sel) && is_slab(tb) && wcui_inv_count(sel) > 0 &&
            (tb - WC_B_SLAB_BASE) / 2 == (sel - WC_B_SLAB_BASE) / 2 &&
            ((tb - WC_B_SLAB_BASE) & 1) != ((sel - WC_B_SLAB_BASE) & 1)) {
            int mat = (sel - WC_B_SLAB_BASE) / 2;
            if (cell_hits_player(tx_b, ty_b, tz_b)) return;
            uint8_t full = wc_slab_full[mat];
            set_block_raw(tx_b, ty_b, tz_b, full);
            record_edit(tx_b, ty_b, tz_b, full);
            rebuild_faces_around(tx_b, tz_b);
            light_update_at(tx_b, tz_b);
            if (creative) log_creative_place(sel);
            else wcui_inv_take(sel, 1);
            serial_write("wincraft: double slab ");
            serial_write_dec((uint64_t)full);
            serial_write(" at ");
            serial_write_dec((uint64_t)tx_b); serial_write(",");
            serial_write_dec((uint64_t)ty_b); serial_write(",");
            serial_write_dec((uint64_t)tz_b);
            serial_write("\n");
            sfx_place(full);
            view_valid = 0;
            compute_target();
            return;
        }
        /* a bed takes two cells along the look direction: the foot where a
         * block would go, the head one block further */
        if (is_bed(sel) && wcui_inv_count(sel) > 0) {
            static const int8_t bdx[4] = { 1, -1, 0, 0 }, bdz[4] = { 0, 0, 1, -1 };
            int facing = door_facing(yaw);
            int fx = tx_b + tnx, fy = ty_b + tny, fz = tz_b + tnz;
            int hx = fx + bdx[facing], hz = fz + bdz[facing];
            if (fx < 0 || fx >= WX || fz < 0 || fz >= WZ || fy < 0 || fy >= WY) return;
            if (hx < 0 || hx >= WX || hz < 0 || hz >= WZ) return;
            uint8_t fc = get_block(fx, fy, fz), hc = get_block(hx, fy, hz);
            if (fc != WC_B_AIR && fc != WC_B_WATER && fc != WC_B_TALL_GRASS && fc != WC_B_FLOWER) return;
            if (hc != WC_B_AIR && hc != WC_B_WATER && hc != WC_B_TALL_GRASS && hc != WC_B_FLOWER) return;
            if (cell_hits_player(fx, fy, fz) || cell_hits_player(hx, fy, hz)) return;
            uint8_t foot = (uint8_t)(WC_B_BED_BASE + facing * 2), head = (uint8_t)(foot + 1);
            set_block_raw(fx, fy, fz, foot);
            record_edit(fx, fy, fz, foot);
            set_block_raw(hx, fy, hz, head);
            record_edit(hx, fy, hz, head);
            rebuild_faces_around(fx, fz);
            rebuild_faces_around(hx, hz);
            light_update_at(fx, fz);
            light_update_at(hx, hz);
            if (creative) log_creative_place(sel);
            else wcui_inv_take(sel, 1);
            serial_write("wincraft: bed placed ");
            serial_write_dec((uint64_t)foot);
            serial_write(" at ");
            serial_write_dec((uint64_t)fx); serial_write(",");
            serial_write_dec((uint64_t)fy); serial_write(",");
            serial_write_dec((uint64_t)fz);
            serial_write(" head ");
            serial_write_dec((uint64_t)hx); serial_write(",");
            serial_write_dec((uint64_t)hz);
            serial_write("\n");
            sfx_place(WC_B_BED_BASE);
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
            open_chest_at(org_x + tx_b, ty_b, org_z + tz_b);
            return;
        }
        if (tb == WC_B_FURNACE) {
            g_state = WC_SC_FURNACE; wcui_set_screen(WC_SC_FURNACE);
            wincraft_log("furnace opened");
            sfx(SFX_CLICK);
            return;
        }
        if (tb == WC_B_ENCHANTING_TABLE) {
            open_enchant_table(tx_b, ty_b, tz_b);
            return;
        }
    }
    if (sel < 1 || sel >= WC_BLOCK_COUNT) return;
    if (!target_valid) return;
    if (wcui_inv_count(sel) <= 0) return;
    int nx = tx_b + tnx, ny = ty_b + tny, nz = tz_b + tnz;
    if (nx < 0 || nx >= WX || ny < 0 || ny >= WY || nz < 0 || nz >= WZ) return;
    /* lot 0.1.841: a water source placed in the Nether evaporates at once */
    if (sel == WC_B_WATER && dim) {
        serial_write("wincraft: water evaporates at ");
        serial_write_dec((uint64_t)nx); serial_write(",");
        serial_write_dec((uint64_t)ny); serial_write(",");
        serial_write_dec((uint64_t)nz); serial_write("\n");
        return;
    }
    uint8_t cur = get_block(nx, ny, nz);
    if (cur != WC_B_AIR && cur != WC_B_WATER && cur != WC_B_LAVA &&
        cur != WC_B_TALL_GRASS && cur != WC_B_FLOWER && !is_crop(cur)) return;   /* plants are replaced */
    /* do not place a solid block inside the player */
    if (bdef[sel].solid && cell_hits_player(nx, ny, nz)) return;
    if (sel == WC_B_REDSTONE_TORCH && tny != 1) return;   /* stands on a solid floor */
    if (sel == WC_B_REDSTONE_TORCH && !bdef[get_block(nx, ny - 1, nz)].solid) return;
    if (is_door(sel) && door_state(sel) == 0) {
        /* a door takes two cells: the lower half here, the upper half above */
        if (ny + 1 >= WY) return;
        uint8_t above = get_block(nx, ny + 1, nz);
        if (above != WC_B_AIR && above != WC_B_TALL_GRASS && above != WC_B_FLOWER && !is_crop(above)) return;
        if (cell_hits_player(nx, ny, nz) || cell_hits_player(nx, ny + 1, nz)) return;
        int df = door_facing(yaw);
        int db = door_base(door_wood(sel));
        door_dir[nx + nz * WX] = (uint8_t)df;
        serial_write("wincraft: door facing ");
        serial_write_dec((uint64_t)df);
        serial_write("\n");
        set_block_raw(nx, ny, nz, (uint8_t)db);
        record_edit(nx, ny, nz, (uint8_t)db);
        set_block_raw(nx, ny + 1, nz, (uint8_t)(db + 1));
        record_edit(nx, ny + 1, nz, (uint8_t)(db + 1));
        rebuild_faces_around(nx, nz);
        if (creative) log_creative_place(sel);
        else wcui_inv_take(sel, 1);
        serial_write("wincraft: block placed ");
        serial_write_dec((uint64_t)sel);
        serial_write(" at ");
        serial_write_dec((uint64_t)nx); serial_write(",");
        serial_write_dec((uint64_t)ny); serial_write(",");
        serial_write_dec((uint64_t)nz);
        serial_write("\n");
        sfx_place(sel);
        light_update_at(nx, nz);
        redstone_update_around(nx, ny, nz);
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
    /* slabs carry their half in the item (bottom or top slab), so the
     * generic placement puts them down as they are; stairs turn their high
     * quarter toward the look direction and take the top half when clicked
     * on an underside or on the upper half of a side face, like Minecraft */
    if (is_stairs(sel)) {
        int mat = (sel - WC_B_STAIRS_BASE) / 8;
        int frac16 = (int)((target_hy & 0xFFFF) >> 12);
        int half = wc_stairs_top_half(tny, frac16);
        place = (uint8_t)(WC_B_STAIRS_BASE + mat * 8 + half * 4 + door_facing(yaw));
    }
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
    if (creative) log_creative_place(sel);
    else wcui_inv_take(sel, 1);
    serial_write("wincraft: block placed ");
    serial_write_dec((uint64_t)place);
    serial_write(" at ");
    serial_write_dec((uint64_t)nx); serial_write(",");
    serial_write_dec((uint64_t)ny); serial_write(",");
    serial_write_dec((uint64_t)nz);
    serial_write("\n");
    sfx_place(place);
    light_update_at(nx, nz);
    redstone_update_around(nx, ny, nz);
    if (sel == WC_B_REDSTONE_TORCH) {
        serial_write("wincraft: redstone torch placed at ");
        serial_write_dec((uint64_t)nx); serial_write(",");
        serial_write_dec((uint64_t)ny); serial_write(",");
        serial_write_dec((uint64_t)nz); serial_write("\n");
    }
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

/* One flow step (Minecraft rules, lot 0.1.818): water spreads 7 blocks
 * from a source (levels 1..7) and lava 3 blocks in the Overworld (levels
 * 1..3). A liquid cell within 8 blocks of the player falls into the air
 * below it, otherwise spreads sideways onto solid ground while its level
 * is below the maximum. Water cells of level > 0 with two horizontal source
 * neighbours and a solid block (or a source) below become a new source
 * (infinite water source). A lava cell touching water turns into obsidian
 * when it is a source, cobblestone when it is flowing.
 * Every new cell is logged: "wincraft: water flow x,y,z lv=N" (or lava). */
#define FLOW_WATER_MAX 7          /* water: 7 blocks from the source */
#define FLOW_LAVA_MAX  3          /* Overworld lava: 3 blocks from the source */
#define FLOW_FALL     8           /* lot 0.1.844: falling cell (not a source) */
#define FLOW_WATER_TICKS 16384u   /* 5 game ticks = 0.25 s (dt is 1/65536 s) */
#define FLOW_LAVA_TICKS  98304u   /* 30 game ticks = 1.5 s */
static inline int flow_maxlv(uint8_t b)
{
    return b == WC_B_WATER ? FLOW_WATER_MAX : FLOW_LAVA_MAX;
}

/* Water + lava contact at one cell: a lava source becomes obsidian, a
 * flowing lava cell becomes cobblestone. Returns 1 when the cell turned. */
static int liquid_contact_at(int x, int y, int z)
{
    int idx = widx(x, y, z);
    if (world[idx] != WC_B_LAVA) return 0;
    static const int d6[6][3] = { {1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,1,0},{0,-1,0} };
    int touch = 0;
    for (int d = 0; d < 6 && !touch; d++) {
        int nx = x + d6[d][0], ny = y + d6[d][1], nz = z + d6[d][2];
        if (ny < 0 || ny >= WY) continue;
        if (get_block(nx, ny, nz) == WC_B_WATER) touch = 1;
    }
    if (!touch) return 0;
    uint8_t nb = flow_lvl[idx] == 0 ? WC_B_OBSIDIAN : WC_B_COBBLESTONE;
    world[idx] = nb;
    record_edit(x, y, z, nb);
    flow_lvl[idx] = 0;
    rebuild_faces_around(x, z);
    light_update_at(x, z);
    serial_write(nb == WC_B_OBSIDIAN ? "wincraft: water lava contact obsidian "
                                      : "wincraft: water lava contact cobblestone ");
    serial_write_dec((uint64_t)x); serial_write(",");
    serial_write_dec((uint64_t)y); serial_write(",");
    serial_write_dec((uint64_t)z); serial_write("\n");
    return 1;
}

/* A new liquid cell made by flow_tick (seam=0) or seam_flow (seam=1): the
 * block, its flow level (after record_edit, which clears the level of a
 * fresh edit) and the serial line. */
static void flow_place(uint8_t b, int x, int y, int z, int lv, int seam)
{
    world[widx(x, y, z)] = b;
    record_edit(x, y, z, b);
    edit_set_level(x, y, z, lv);
    flow_lvl[widx(x, y, z)] = (uint8_t)lv;
    serial_write(seam ? "wincraft: seam flow " : (b == WC_B_WATER ? "wincraft: water flow " : "wincraft: lava flow "));
    if (seam) serial_write(b == WC_B_WATER ? "water " : "lava ");
    serial_write_dec((uint64_t)x); serial_write(",");
    serial_write_dec((uint64_t)y); serial_write(",");
    serial_write_dec((uint64_t)z); serial_write(" lv=");
    serial_write_dec((uint64_t)lv); serial_write("\n");
}

/* A flowing cell changes level (a shorter path opens) without creating a
 * cell: same serial line as a new flow cell, with the new level. */
static void flow_set_level(uint8_t b, int x, int y, int z, int lv)
{
    flow_lvl[widx(x, y, z)] = (uint8_t)lv;
    edit_set_level(x, y, z, lv);
    serial_write(b == WC_B_WATER ? "wincraft: water flow " : "wincraft: lava flow ");
    serial_write_dec((uint64_t)x); serial_write(",");
    serial_write_dec((uint64_t)y); serial_write(",");
    serial_write_dec((uint64_t)z); serial_write(" lv=");
    serial_write_dec((uint64_t)lv); serial_write("\n");
}

/* A flowing cell with no liquid neighbour left ebbs away (back to air). */
static void flow_ebb(uint8_t b, int x, int y, int z)
{
    set_block_raw(x, y, z, WC_B_AIR);
    record_edit(x, y, z, WC_B_AIR);
    flow_lvl[widx(x, y, z)] = 0;
    rebuild_faces_around(x, z);
    light_update_at(x, z);
    serial_write(b == WC_B_WATER ? "wincraft: water ebb " : "wincraft: lava ebb ");
    serial_write_dec((uint64_t)x); serial_write(",");
    serial_write_dec((uint64_t)y); serial_write(",");
    serial_write_dec((uint64_t)z); serial_write("\n");
}

static void flow_tick(uint8_t liquid)
{
    int pcx = px >> 16, pcz = pz >> 16;
    int x0 = pcx - 8, x1 = pcx + 8, z0 = pcz - 8, z1 = pcz + 8;
    if (x0 < 1) x0 = 1;
    if (z0 < 1) z0 = 1;
    if (x1 > WX - 2) x1 = WX - 2;
    if (z1 > WZ - 2) z1 = WZ - 2;
    /* lot 0.1.841: water evaporates at once in the Nether. No water cell
     * flows there; any cell made by an edit (bucket, /liquid, seam) turns
     * back to air on the next tick and logs "water evaporates". */
    if (liquid == WC_B_WATER && dim) {
        int evap = 0;
        for (int y = 1; y < WY - 1 && evap < 8; y++)
            for (int z = z0; z <= z1 && evap < 8; z++)
                for (int x = x0; x <= x1 && evap < 8; x++) {
                    int idx = widx(x, y, z);
                    if (world[idx] != WC_B_WATER) continue;
                    set_block_raw(x, y, z, WC_B_AIR);
                    record_edit(x, y, z, WC_B_AIR);
                    flow_lvl[idx] = 0;
                    rebuild_faces_around(x, z);
                    light_update_at(x, z);
                    serial_write("wincraft: water evaporates at ");
                    serial_write_dec((uint64_t)x); serial_write(",");
                    serial_write_dec((uint64_t)y); serial_write(",");
                    serial_write_dec((uint64_t)z); serial_write("\n");
                    evap++;
                }
        return;
    }
    int changes = 0;
    int maxlv = flow_maxlv(liquid);
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };
    /* pass 1: contact water/lava and recession of the flowing cells. A
     * flowing cell (level > 0) takes its level from its neighbours again:
     * under the same liquid it keeps falling with the level of the cell
     * above; otherwise its level is one more than the lowest horizontal
     * neighbour, and with no liquid neighbour left it ebbs away. A source
     * (level 0) never changes here. When the source disappears the cells
     * lose their level step by step and return to air, like Minecraft. */
    for (int y = 1; y < WY - 1 && changes < 8; y++) {
        for (int z = z0; z <= z1 && changes < 8; z++) {
            for (int x = x0; x <= x1 && changes < 8; x++) {
                int idx = widx(x, y, z);
                if (world[idx] == WC_B_LAVA && liquid_contact_at(x, y, z)) { changes++; continue; }
                if (world[idx] != liquid) continue;
                int lv = flow_lvl[idx];
                if (lv == 0) continue;              /* source (or falling cell of a source) */
                int want = -1;
                uint8_t ab = world[widx(x, y + 1, z)];
                /* lot 0.1.844: a cell under any liquid is a falling cell
                 * (level FLOW_FALL), never a source; when the liquid above
                 * disappears it looks at its horizontal neighbours again
                 * and ebbs away with no neighbour left, like Minecraft */
                if (ab == liquid) want = FLOW_FALL;
                else {
                    int best = 1000;
                    for (int d = 0; d < 4; d++) {
                        int nx = x + dxs[d], nz = z + dzs[d];
                        if (nx < 1 || nx >= WX - 1 || nz < 1 || nz >= WZ - 1) continue;
                        int ni = widx(nx, y, nz);
                        if (world[ni] != liquid) continue;
                        int nl = flow_lvl[ni];
                        if (nl < best) best = nl;
                    }
                    if (best < maxlv) want = best + 1;
                }
                if (want < 0 || (want > maxlv && want != FLOW_FALL)) { flow_ebb(liquid, x, y, z); changes++; continue; }
                if (want != lv) { flow_set_level(liquid, x, y, z, want); changes++; }
            }
        }
    }
    /* pass 2: spread from every liquid cell (source or flowing) */
    for (int y = 1; y < WY - 1 && changes < 8; y++) {
        for (int z = z0; z <= z1 && changes < 8; z++) {
            for (int x = x0; x <= x1 && changes < 8; x++) {
                int idx = widx(x, y, z);
                uint8_t b = world[idx];
                if (b != liquid) continue;
                int lv = flow_lvl[idx];
                if (lv > maxlv && lv != FLOW_FALL) continue;
                uint8_t below = world[widx(x, y - 1, z)];
                if (below == WC_B_AIR) {
                    /* fall straight down: the cell below is a falling cell
                     * (FLOW_FALL), never a source */
                    if (cell_hits_player(x, y - 1, z)) continue;
                    flow_place(b, x, y - 1, z, FLOW_FALL, 0);
                    rebuild_faces_around(x, z);
                    light_update_at(x, z);
                    changes++;
                    continue;   /* falls first, spreads sideways only when supported */
                }
                if (lv != FLOW_FALL && lv >= maxlv) continue;
                for (int d = 0; d < 4 && changes < 8; d++) {
                    int nx = x + dxs[d], nz = z + dzs[d];
                    if (nx < 1 || nx >= WX - 1 || nz < 1 || nz >= WZ - 1) continue;
                    if (world[widx(nx, y, nz)] != WC_B_AIR) continue;
                    uint8_t under = world[widx(nx, y - 1, nz)];
                    if (under == WC_B_AIR || under == WC_B_WATER || under == WC_B_LAVA) continue;
                    if (cell_hits_player(nx, y, nz)) continue;
                    flow_place(b, nx, y, nz, lv == FLOW_FALL ? 1 : lv + 1, 0);
                    rebuild_faces_around(nx, nz);
                    light_update_at(nx, nz);
                    changes++;
                }
            }
        }
    }
    /* infinite water source: a flowing water cell with 2 horizontal source
     * neighbours (or a source below) and a solid block below becomes a
     * source, as in Minecraft */
    if (liquid == WC_B_WATER) {
        int made = 0;
        for (int y = 1; y < WY - 1 && made < 4; y++) {
            for (int z = z0; z <= z1 && made < 4; z++) {
                for (int x = x0; x <= x1 && made < 4; x++) {
                    int idx = widx(x, y, z);
                    uint8_t b = world[idx];
                    if (b != WC_B_WATER || flow_lvl[idx] == 0) continue;
                    int src = 0;
                    for (int d = 0; d < 4; d++) {
                        int nx = x + dxs[d], nz = z + dzs[d];
                        if (nx < 0 || nx >= WX || nz < 0 || nz >= WZ) continue;
                        int ni = widx(nx, y, nz);
                        if (world[ni] == WC_B_WATER && flow_lvl[ni] == 0) src++;
                    }
                    if (src < 2) continue;
                    uint8_t under = world[widx(x, y - 1, z)];
                    int solid_under = (under != WC_B_AIR && under != WC_B_WATER &&
                                       under != WC_B_LAVA && bdef[under].solid) ||
                                      (under == WC_B_WATER && flow_lvl[widx(x, y - 1, z)] == 0);
                    if (!solid_under) continue;
                    flow_lvl[idx] = 0;
                    edit_set_level(x, y, z, 0);
                    serial_write("wincraft: water source ");
                    serial_write_dec((uint64_t)x); serial_write(",");
                    serial_write_dec((uint64_t)y); serial_write(",");
                    serial_write_dec((uint64_t)z); serial_write("\n");
                    made++;
                }
            }
        }
    }
}

/* lot 0.1.944: potion effect timers; logs the remaining time every 2 s and
 * when an effect ends (remaining values are game ticks) */
static void potion_tick(int steps)
{
    if (fx_strength > 0) {
        int before = fx_strength;
        fx_strength -= steps;
        if (fx_strength <= 0) {
            fx_strength = 0;
            serial_write("wincraft: potion effect ended strength\n");
        } else if (before / 200 != fx_strength / 200) {
            serial_write("wincraft: potion strength remaining=");
            serial_write_dec((uint64_t)(fx_strength / 5));
            serial_write("\n");
        }
    }
    if (fx_speed > 0) {
        int before = fx_speed;
        fx_speed -= steps;
        if (fx_speed <= 0) {
            fx_speed = 0;
            serial_write("wincraft: potion effect ended speed\n");
        } else if (before / 200 != fx_speed / 200) {
            serial_write("wincraft: potion speed remaining=");
            serial_write_dec((uint64_t)(fx_speed / 5));
            serial_write("\n");
        }
    }
}

static void update_player(fix dt, int steps)
{
    if (cheat_open) { pvx = pvz = 0; pvy = 0; return; }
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
    /* lot 0.1.944: speed potion multiplies walking speed by 1.2 */
    if (fx_speed > 0) spd = (fix)((int64_t)spd * 307 / 256);
    fix want_x = 0, want_z = 0;
    if (f || s) {
        /* forward = (sin yaw, -cos yaw), right = (cos yaw, sin yaw) */
        fix dx = f * sy + s * cy;
        fix dz = -f * cy + s * sy;
        fix len = (fix)isqrt64((uint64_t)((int64_t)dx * dx + (int64_t)dz * dz));
        if (len > 0) { want_x = fdiv(fmul(dx, spd), len); want_z = fdiv(fmul(dz, spd), len); }
    }
    /* water and lava at the player's feet / waist */
    int pbx = px >> 16, pbz = pz >> 16;
    int feet_b = get_block(pbx, py >> 16, pbz);
    int waist_b = get_block(pbx, (py + FQ) >> 16, pbz);
    int in_water = feet_b == WC_B_WATER || waist_b == WC_B_WATER;
    int in_lava = feet_b == WC_B_LAVA || waist_b == WC_B_LAVA;
    if (in_water) {                 /* wading / swimming: slower, buoyant */
        /* Minecraft: half speed in water (about 2.15 blocks/s walking) */
        want_x = fmul(want_x, 32768);
        want_z = fmul(want_z, 32768);
    } else if (in_lava) {           /* lava: thick, much slower */
        want_x = fmul(want_x, 22938);
        want_z = fmul(want_z, 22938);
    }
    pvx = want_x; pvz = want_z;
    if (creative || cheat_fly) {
        /* creative / cheat flight: space climbs, shift descends, otherwise a
         * slow descent (creative) or hover (/fly) brings the player home */
        if (jump_key) pvy = (creative ? 5 : 6) * FQ;
        else if (run || keyboard_scancode_down(0x1D)) pvy = -6 * FQ;
        else pvy = cheat_fly ? 0 : -2 * FQ;
        if (creative && jump_key && !fly_was_up) { fly_was_up = 1; wincraft_log("creative fly up"); }
        if (!jump_key) fly_was_up = 0;
        if (cheat_fly) on_ground = 0;
    } else if (in_water) {
        /* swimming: light drag, space swims up, the body sinks slowly */
        pvy -= fmul(10 * FQ, dt);
        if (pvy < -2 * FQ) pvy = -2 * FQ;
        if (jump_key) pvy = 3 * FQ;
    } else if (in_lava) {
        /* lava: thick drag, space climbs slowly, the body sinks slowly */
        pvy -= fmul(12 * FQ, dt);
        if (pvy < -1 * FQ) pvy = -1 * FQ;
        if (jump_key) pvy = 2 * FQ;
    } else {
        pvy -= fmul(28 * FQ, dt);
        if (jump_key && on_ground) { pvy = 9 * FQ; on_ground = 0; }
    }
    fix before_y = py;
    int was_ground = on_ground;
    move_entity(&px, &py, &pz, &pvx, &pvy, &pvz, dt, PLAYER_HW, PLAYER_H, &on_ground);
    /* fall damage (disabled while flying). Creative tracks the peak so the
     * landing after a climb can still log that the fall was ignored. */
    if (cheat_fly) {
        fall_peak = py;
    } else if (!on_ground) {
        if (py > fall_peak) fall_peak = py;
    } else {
        if (!was_ground) {
            /* landing in water or lava cancels the fall damage (Minecraft) */
            int fx = px >> 16, fy = py >> 16, fz = pz >> 16;
            uint8_t fb = get_block(fx, fy, fz), wb = get_block(fx, fy + 1, fz);
            int into_liquid = fb == WC_B_WATER || wb == WC_B_WATER ||
                              fb == WC_B_LAVA || wb == WC_B_LAVA;
            fix drop = fall_peak - py;
            int dmg = into_liquid ? 0 : wc_surv_fall_damage((int)(drop >> 16));
            if (dmg > 0 && creative) wincraft_log("creative fall ignored");
            else if (dmg > 0) hurt_player(dmg, "fall");
            if (into_liquid && drop > 4 * FQ) wincraft_log("fall into liquid");
        }
        fall_peak = py;
    }
    if (py < 0) { py = 0; pvy = 0; }
    (void)before_y;
    /* Nether portal: standing in the portal for 2 s travels to the other
     * dimension (3 s cooldown after a trip) */
    if (nether_update(dt)) return;
    /* flowing water and lava: water every 0.25 s (5 game ticks), lava
     * every 1.5 s (30 game ticks), as in Minecraft */
    flow_acc_w += (uint32_t)dt;
    if (flow_acc_w >= FLOW_WATER_TICKS) { flow_acc_w = 0; flow_tick(WC_B_WATER); }
    flow_acc_l += (uint32_t)dt;
    if (flow_acc_l >= FLOW_LAVA_TICKS) { flow_acc_l = 0; flow_tick(WC_B_LAVA); }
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
    /* survival clocks, one step per 100 Hz tick (see wincraft_survival.h):
     * hunger, regeneration, starvation, air bubbles / drowning, burning */
    {
        int ex = px >> 16, ey = (py + EYE_HEIGHT) >> 16, ez = pz >> 16;
        int submerged = get_block(ex, ey, ez) == WC_B_WATER;
        int wet = in_water || submerged;
        if (in_water && !was_in_water) { sfx(SFX_SPLASH); wincraft_log("entered water"); }
        was_in_water = in_water;
        int drown_logged = 0, lava_logged = 0;
        if (steps < 1) steps = 1;
        if (steps > 10) steps = 10;
        /* effort: walking costs hunger faster, sprinting fastest */
        int effort = (f || s) ? (run ? 2 : 1) : 0;
        for (int t = 0; t < steps; t++) {
            int regen = 0;
            int starve = wc_surv_step_ex(&health, &hunger, &hunger_timer, &regen_timer, &regen, effort);
            if (starve) hurt_player(starve, "hunger");
            int dd = wc_surv_air_step(&air_meter, &air_timer, submerged);
            if (dd > 0) {
                if (!drown_logged) { wincraft_log("drowning"); drown_logged = 1; }
                hurt_player(dd, "drown");
            }
            if (in_lava && !lava_logged) { wincraft_log("in lava"); lava_logged = 1; }
            int bd = wc_surv_burn_step(&burn_ticks, &burn_timer, wet, in_lava);
            if (bd > 0) hurt_player(bd, "fire");
            if (g_state != WC_SC_PLAY) break;
        }
    }
    /* the red hurt flash fades in real time (100 Hz ticks), not in rendered
     * frames: a slow host must not stretch it over several seconds */
    if (hurt_flash > 0) {
        hurt_flash -= steps;
        if (hurt_flash < 0) hurt_flash = 0;
    }
    if (hurt_cool > 0) {
        hurt_cool -= steps;
        if (hurt_cool < 0) hurt_cool = 0;
    }
}

/* ---- particles (lot 0.1.764): torch smoke, lava embers, rain ----------- */
static uint32_t part_rng = 0x9E3779B9u;
static uint32_t part_rand(void)
{
    part_rng ^= part_rng << 13; part_rng ^= part_rng >> 17; part_rng ^= part_rng << 5;
    return part_rng;
}
static struct particle *part_new(int kind, uint16_t life)
{
    for (int i = 0; i < MAX_PARTICLES; i++) {
        int k = (part_next + i) % MAX_PARTICLES;
        if (parts[k].life) continue;
        part_next = k + 1;
        struct particle *p = &parts[k];
        p->kind = (uint8_t)kind; p->life = life; p->maxlife = life; p->size = 0;
        p->vx = p->vy = p->vz = 0;
        return p;
    }
    return 0;
}
static void update_particles(fix dt, int steps)
{
    /* advance every live particle, kill rain that reaches a solid block */
    for (int i = 0; i < MAX_PARTICLES; i++) {
        struct particle *p = &parts[i];
        if (!p->life) continue;
        if ((int)p->life <= steps) { p->life = 0; continue; }
        p->life = (uint16_t)(p->life - steps);
        p->x += fmul(p->vx, dt); p->y += fmul(p->vy, dt); p->z += fmul(p->vz, dt);
        if (p->kind == PART_RAIN) {
            int bx = p->x >> 16, by = p->y >> 16, bz = p->z >> 16;
            if (by < 1 || by >= WY) { p->life = 0; continue; }
            if (bx >= 0 && bx < WX && bz >= 0 && bz < WZ) {
                uint8_t b = world[widx(bx, by, bz)];
                if (b != WC_B_AIR && bdef[b].solid) p->life = 0;
            }
        } else if (p->kind == PART_SMOKE) {
            p->size = (uint8_t)((p->maxlife - p->life) >> 5);
        }
    }
    part_tick += steps;
    if (part_tick < 6) return;
    part_tick = 0;
    /* rain: streaks falling around the camera while the weather is rainy */
    if (weather_rain) {
        int live = 0;
        for (int i = 0; i < MAX_PARTICLES; i++) if (parts[i].life && parts[i].kind == PART_RAIN) live++;
        for (int n = 0; n < 3 && live < 120; n++) {
            struct particle *p = part_new(PART_RAIN, 60);
            if (!p) break;
            p->x = px + (fix)((int)(part_rand() % (16 << 16)) - (8 << 16));
            p->y = py + (fix)((int)(part_rand() % (8 << 16)) + (6 << 16));
            p->z = pz + (fix)((int)(part_rand() % (16 << 16)) - (8 << 16));
            p->vx = -FQ / 4;
            p->vy = -(FQ * 9);
            live++;
            if (!log_rain) { log_rain = 1; wincraft_log("particles rain on"); }
        }
    }
    /* smoke above torches and embers on lava, scanned in a small box around
     * the player (torches and lava worlds only, so nothing spawns in snow) */
    int cx = px >> 16, cy = py >> 16, cz = pz >> 16;
    int ns = 0, nf = 0;
    for (int dz = -4; dz <= 4 && (ns < 2 || nf < 2); dz++)
        for (int dx = -4; dx <= 4 && (ns < 2 || nf < 2); dx++) {
            int wx = cx + dx, wz = cz + dz;
            if (wx < 0 || wx >= WX || wz < 0 || wz >= WZ) continue;
            for (int y = cy - 3; y <= cy + 5; y++) {
                if (y < 1 || y >= WY - 1) continue;
                uint8_t b = world[widx(wx, y, wz)];
                if (is_torch(b) && ns < 2 && (part_rand() & 3) == 0) {
                    struct particle *p = part_new(PART_SMOKE, (uint16_t)(90 + (part_rand() & 31)));
                    if (p) {
                        p->x = (fix)((wx << 16) + 32768 + (int)(part_rand() % 12000) - 6000);
                        p->y = (fix)(((y + 1) << 16) - 4000);
                        p->z = (fix)((wz << 16) + 32768 + (int)(part_rand() % 12000) - 6000);
                        p->vx = (fix)((int)(part_rand() % 16000) - 8000);
                        p->vy = (fix)((int)(part_rand() % 30000) + 50000);
                        p->vz = (fix)((int)(part_rand() % 16000) - 8000);
                        ns++;
                        if (!log_smoke) { log_smoke = 1; wincraft_log("particles smoke on"); }
                    }
                } else if (b == WC_B_LAVA && world[widx(wx, y + 1, wz)] == WC_B_AIR &&
                           nf < 2 && (part_rand() & 3) == 0) {
                    struct particle *p = part_new(PART_FIRE, (uint16_t)(40 + (part_rand() & 31)));
                    if (p) {
                        p->x = (fix)((wx << 16) + 32768 + (int)(part_rand() % 20000) - 10000);
                        p->y = (fix)(((y + 1) << 16) + 3000);
                        p->z = (fix)((wz << 16) + 32768 + (int)(part_rand() % 20000) - 10000);
                        p->vx = (fix)((int)(part_rand() % 40000) - 20000);
                        p->vy = (fix)((int)(part_rand() % 50000) + 90000);
                        p->vz = (fix)((int)(part_rand() % 40000) - 20000);
                        nf++;
                        if (!log_fire) { log_fire = 1; wincraft_log("particles fire on"); }
                    }
                }
            }
        }
    /* standing in lava always announces its embers, once per contact, even
     * when another lava pool already set the one-shot flag earlier */
    {
        static int fire_touch;
        int fbx = px >> 16, fbz = pz >> 16;
        int touch = get_block(fbx, py >> 16, fbz) == WC_B_LAVA ||
                    get_block(fbx, (py + FQ) >> 16, fbz) == WC_B_LAVA;
        if (!touch) fire_touch = 0;
        else if (nf > 0 && !fire_touch) {
            fire_touch = 1;
            wincraft_log("particles fire on");
        }
    }
}

static void update_day(int ticks)
{
    day_time += ticks;
    if (day_time >= DAY_CYCLE) day_time %= DAY_CYCLE;
    if (weather_auto) {
        /* one short automatic shower near the end of each day cycle */
        weather_rain = day_time >= DAY_CYCLE * 9 / 10 && day_time < DAY_CYCLE * 9 / 10 + 2500;
    }
    compute_sky();
    if (weather_rain != weather_logged) {
        weather_logged = weather_rain;
        wincraft_log(weather_rain ? "weather rain" : "weather clear");
    }
    if (is_night_now != was_night) {
        was_night = is_night_now;
        wincraft_log(is_night_now ? "night" : "day");
        spawn_timer = 0;
    }
}

/* End of level screen removed in lot 0.1.807 (no levels: endless world). */

/* lot 0.1.877: the player's bow. Right button held with the bow in hand
 * charges (0..100 ticks, full power after 1 s); releasing fires one arrow
 * from the inventory along the look direction, like Minecraft: speed and
 * damage grow with the charge (1 to 9), no shot below 0.1 s or without an
 * arrow. The arrow is the same projectile as the skeleton's (kind 2 = the
 * player's) and is recovered when it sticks in a block. */
static void fire_player_arrow(int charge)
{
    int slot = -1;
    for (int i = 0; i < MAX_ARROWS; i++) if (!arrows[i].alive) { slot = i; break; }
    if (slot < 0) { wincraft_log("bow no room"); return; }
    if (!creative) {
        if (wcui_inv_count(WC_I_ARROW) <= 0 || !wcui_inv_take(WC_I_ARROW, 1)) {
            wincraft_log("bow no arrow");
            return;
        }
    }
    int fx, fy, fz, rx, rz, ux, uy, uz;
    look_vectors(&fx, &fy, &fz, &rx, &rz, &ux, &uy, &uz);
    int dmg = 2 + (charge * 7) / 100;
    /* lot 0.1.883: Power enchant (bow): +0.5 damage per level (rounded),
     * like Minecraft (Power I +1, Power V +3) */
    int pw = wcui_selected_ench(WC_ENCH_POWER);
    if (pw > 0) dmg += (pw + 1) / 2;
    fix speed = (fix)(12 * FQ + charge * (36 * FQ) / 100);
    struct arrow *a = &arrows[slot];
    a->alive = 1; a->life = 1200; a->dmg = dmg; a->kind = 2;
    a->x = px; a->y = py + EYE_HEIGHT - FQ / 16; a->z = pz;
    a->vx = fmul(fx, speed);
    a->vy = fmul(fy, speed);
    a->vz = fmul(fz, speed);
    serial_write("wincraft: bow shot charge=");
    serial_write_dec((uint64_t)charge);
    serial_write(" dmg=");
    serial_write_dec((uint64_t)dmg);
    serial_write("\n");
    sfx(SFX_ARROW);
    /* lot 0.1.883: every shot wears the bow by one point (384 uses, like
     * Minecraft); a creative shot never wears it */
    if (!creative) {
        int broke = wcui_tool_use();
        serial_write("wincraft: bow wear dura=");
        serial_write_dec((uint64_t)wcui_selected_durability());
        serial_write("\n");
        if (broke) wincraft_log("bow broke");
    }
}

static void bow_frame(int held, int can, int steps)
{
    int sel = wcui_selected_item();
    if (!can || sel != WC_I_BOW) { bow_drawing = 0; bow_charge = 0; return; }
    if (held) {
        if (!bow_drawing) {
            bow_drawing = 1; bow_charge = 0;
            wincraft_log("bow draw");
        }
        bow_charge += steps;
        if (bow_charge > 100) bow_charge = 100;
    } else if (bow_drawing) {
        int charge = bow_charge;
        bow_drawing = 0; bow_charge = 0;
        if (charge >= 10) fire_player_arrow(charge);
        else wincraft_log("bow released early");
    }
}

/* One arrow position: returns 1 when the arrow ended (hit a mob, the player
 * or a solid block). The projectile is tested at every substep so a fast
 * player arrow (up to 48 blocks/s, 4.8 blocks in a 100 ms frame) cannot
 * tunnel through a mob between two frames. */
static int arrow_collide(struct arrow *a)
{
    int bx = a->x >> 16, by = a->y >> 16, bz = a->z >> 16;
    if (a->kind == 2) {
        /* player arrow: hits a mob, then falls as a recoverable arrow */
        int hit = -1;
        for (int mi = 0; mi < MAX_MOBS; mi++) {
            struct mob *m = &mobs[mi];
            if (!m->alive) continue;
            fix ddx = a->x - m->x, ddz = a->z - m->z;
            if (ddx < 0) ddx = -ddx;
            if (ddz < 0) ddz = -ddz;
            if (ddx < 3 * FQ / 4 && ddz < 3 * FQ / 4 &&
                a->y >= m->y - FQ / 4 &&
                a->y <= m->y + mobdefs[m->type].height_q + FQ / 4) { hit = mi; break; }
        }
        if (hit >= 0) {
            a->alive = 0;
            serial_write("wincraft: player arrow hit ");
            serial_write(mob_name(mobs[hit].type));
            serial_write(" dmg=");
            serial_write_dec((uint64_t)a->dmg);
            serial_write("\n");
            /* the arrow stays stuck in the mob, visible, until it dies */
            if (mobs[hit].stuck < 4) mobs[hit].stuck++;
            damage_mob(hit, a->dmg);
            return 1;
        }
        if (solid_at(bx, by, bz)) {
            a->alive = 0;
            wincraft_log("arrow stuck");
            spawn_item_drop_at(a->x, a->y, a->z, WC_I_ARROW, 1, "arrow drop");
            return 1;
        }
        return 0;
    }
    if (solid_at(bx, by, bz)) { a->alive = 0; return 1; }
    /* lot 0.1.883: a shield held in the hand blocks an arrow that comes from
     * the front (within 90 degrees of the look direction) */
    if (a->kind == 0 && wcui_selected_item() == WC_I_SHIELD) {
        fix rx = a->x - px, rz = a->z - pz;
        fix dot = fmul(rx, qsin(yaw)) + fmul(rz, -qcos(yaw));
        if (dot > 0) {
            a->alive = 0;
            wincraft_log("shield blocked arrow");
            return 1;
        }
    }
    fix dx = px - a->x, dy = (py + 1 * FQ) - a->y, dz = pz - a->z;
    if ((int64_t)dx * dx + (int64_t)dy * dy + (int64_t)dz * dz < (int64_t)(FQ) * FQ) {
        a->alive = 0;
        if (a->kind == 1) {
            wincraft_log("fireball hit");
            hurt_player(a->dmg ? a->dmg : 5, "blaze fireball");
        } else {
            wincraft_log("arrow hit");
            hurt_player(a->dmg ? a->dmg : 2, "arrow");
        }
        return 1;
    }
    return 0;
}

static void update_arrows(fix dt)
{
    for (int i = 0; i < MAX_ARROWS; i++) {
        struct arrow *a = &arrows[i];
        if (!a->alive) continue;
        a->life--;
        if (a->life <= 0) { a->alive = 0; continue; }
        /* substeps of at most a quarter block of travel */
        fix mv = a->vx < 0 ? -a->vx : a->vx;
        if (a->vy < 0 ? -a->vy > mv : a->vy > mv) mv = a->vy < 0 ? -a->vy : a->vy;
        if (a->vz < 0 ? -a->vz > mv : a->vz > mv) mv = a->vz < 0 ? -a->vz : a->vz;
        fix travel = fmul(mv, dt);
        int n = (int)(travel / (FQ / 4)) + 1;
        if (n < 1) n = 1;
        if (n > 16) n = 16;
        fix sdt = (fix)(dt / n);
        for (int s = 0; s < n; s++) {
            a->vy -= fmul(6 * FQ, sdt);
            a->x += fmul(a->vx, sdt); a->y += fmul(a->vy, sdt); a->z += fmul(a->vz, sdt);
            if (arrow_collide(a)) break;
        }
    }
}

/* ---- dropped items (Q throws, walking close picks up) ------------------ */
static void make_drop_tex(struct drop *d)
{
    int id = d->item;
    for (int i = 0; i < 256; i++) d->tex[i] = 0;
    if (id <= 0 || id >= WC_ITEM_COUNT) return;
    if (id < WC_BLOCK_COUNT) {
        const uint32_t *src = tex_atlas[bdef[id].side];    /* native 16x16 */
        for (int i = 0; i < 256; i++) d->tex[i] = src[i];
    } else {
        int k = id - WC_I_STICK;
        if (k >= 0 && k < WC_ITEM_COUNT - WC_BLOCK_COUNT)
            for (int i = 0; i < 256; i++) d->tex[i] = item_tex[k][i];
    }
}

static void log_dropped(const char *what, struct drop *d, int n)
{
    serial_write("wincraft: ");
    serial_write(what);
    serial_write(" ");
    serial_write_dec((uint64_t)d->item);
    serial_write(" count=");
    serial_write_dec((uint64_t)n);
    serial_write(" at ");
    serial_write_int(d->x >> 16); serial_write(",");
    serial_write_int(d->y >> 16); serial_write(",");
    serial_write_int(d->z >> 16);
    serial_write("\n");
}

/* an item stack on the ground at world cell bx,by,bz; the player picks it up
 * by walking over it (no direct inventory add), so block loot and mob loot
 * behave the same */
static void spawn_item_drop_at(fix x, fix y, fix z, int item, int count, const char *what)
{
    if (item <= 0 || count <= 0) return;
    int slot = -1;
    for (int i = 0; i < MAX_DROPS; i++) if (!drops[i].alive) { slot = i; break; }
    if (slot < 0) { wcui_inv_add(item, count); return; }     /* no free drop: keep it */
    struct drop *d = &drops[slot];
    d->alive = 1; d->item = item; d->count = count; d->age = 0; d->on_ground = 0; d->rested = 0;
    d->x = x; d->y = y; d->z = z;
    uint32_t r = hash_u32((uint32_t)(x >> 16), (uint32_t)(z >> 16), (uint32_t)timer_ticks(), world_seed);
    d->vx = (fix)((int)(r & 0xffff) - 32768) * 3 / 8;
    d->vz = (fix)((int)((r >> 16) & 0xffff) - 32768) * 3 / 8;
    d->vy = 2 * FQ;
    make_drop_tex(d);
    log_dropped(what, d, count);
}
static void spawn_item_drop(int bx, int by, int bz, int id, int count)
{
    spawn_item_drop_at((fix)((bx << 16) + 32768), (fix)((by << 16) + FQ / 4),
                       (fix)((bz << 16) + 32768), id, count, "block drop");
}

/* Q in play mode: one item leaves the selected hotbar stack and lands in
 * front of the player. */
static void drop_selected(void)
{
    int id = wcui_take_selected_one();
    if (id <= 0) return;
    int slot = -1;
    for (int i = 0; i < MAX_DROPS; i++) if (!drops[i].alive) { slot = i; break; }
    if (slot < 0) { wcui_inv_add(id, 1); return; }     /* no free drop: keep it */
    int fx, fy, fz, rx, rz, ux, uy, uz;
    look_vectors(&fx, &fy, &fz, &rx, &rz, &ux, &uy, &uz);
    struct drop *d = &drops[slot];
    d->alive = 1; d->item = id; d->count = 1; d->age = 0; d->on_ground = 0; d->rested = 0;
    d->x = px + fmul(fx, 2 * FQ / 5);
    d->y = py + FQ - FQ / 4;
    d->z = pz + fmul(fz, 2 * FQ / 5);
    d->vx = fmul(fx, FQ); d->vy = 0; d->vz = fmul(fz, FQ);
    make_drop_tex(d);
    log_dropped("dropped", d, 1);
}

static void update_drops(fix dt, int steps)
{
    for (int i = 0; i < MAX_DROPS; i++) {
        struct drop *d = &drops[i];
        if (!d->alive) continue;
        d->age += steps;                  /* 0.01 s per step */
        if (!d->on_ground) d->vy -= fmul(28 * FQ, dt);
        move_entity(&d->x, &d->y, &d->z, &d->vx, &d->vy, &d->vz, dt,
                    FQ / 8, FQ / 4, &d->on_ground);
        if (d->on_ground) { d->vx = fmul(d->vx, 26214); d->vz = fmul(d->vz, 26214);
                            if (d->vx > -512 && d->vx < 512) d->vx = 0;
                            if (d->vz > -512 && d->vz < 512) d->vz = 0; }
        if (d->y < 0) { d->y = 0; d->vy = 0; d->on_ground = 1; }
        if (d->on_ground && !d->rested && d->vx == 0 && d->vz == 0) {  /* log where the item came to rest */
            d->rested = 1;
            log_dropped("rest", d, d->count);
        }
        if (d->age < 25) continue;        /* short delay like Minecraft */
        fix dx = d->x - px, dy = d->y - py, dz = d->z - pz;
        if (dx < 0) dx = -dx;
        if (dz < 0) dz = -dz;
        if (dy < 0) dy = -dy;
        if ((int64_t)dx * dx + (int64_t)dz * dz < (int64_t)FQ * FQ && dy < 2 * FQ) {
            int room = wcui_inv_room(d->item);
            if (room < 1) continue;
            int take = d->count < room ? d->count : room;
            wcui_inv_add(d->item, take);
            d->count -= take;
            log_dropped("picked up", d, take);
            if (d->count <= 0) d->alive = 0;
        }
    }
}

/* Agriculture tick (lot 0.1.810): every 100 ticks each wheat within 32
 * blocks of the player may climb one stage (hash roll, farmland below). The
 * edit record is updated so a save and reload keeps the growth. */
static void farm_tick(int steps)
{
    static int acc;
    if (steps < 1) steps = 1;
    acc += steps;
    if (acc < 100) return;
    acc -= 100;
    if (acc > 100) acc = 0;
    int pcx = px >> 16, pcz = pz >> 16;
    uint32_t t = (uint32_t)timer_ticks();
    struct editrec *ped = edits_of_dim();
    int pec = *ecount_of_dim();
    for (int i = 0; i < pec; i++) {
        uint8_t b = ped[i].b;
        if (b < WC_B_WHEAT_0 || b >= WC_B_WHEAT_3) continue;
        int lx = ped[i].x - org_x, lz = ped[i].z - org_z;
        int y = ped[i].y;
        if (lx < 1 || lx >= WX - 1 || lz < 1 || lz >= WZ - 1 || y < 1 || y >= WY - 1) continue;
        int dx = lx - pcx, dz = lz - pcz;
        if (dx < -32 || dx > 32 || dz < -32 || dz > 32) continue;
        if (world[widx(lx, y - 1, lz)] != WC_B_FARMLAND) continue;
        uint32_t r = hash_u32((uint32_t)lx, (uint32_t)y, (uint32_t)lz, t ^ world_seed);
        if ((r & 7) != 0) continue;
        uint8_t nb = (uint8_t)(b + 1);
        ped[i].b = nb;
        world[widx(lx, y, lz)] = nb;
        rebuild_faces_around(lx, lz);
        serial_write("wincraft: wheat grew stage=");
        serial_write_dec((uint64_t)(nb - WC_B_WHEAT_0));
        serial_write(" at ");
        serial_write_int(ped[i].x); serial_write(",");
        serial_write_int(y); serial_write(",");
        serial_write_int(ped[i].z);
        serial_write("\n");
    }
}

/* ---- mob pathfinding around obstacles --------------------------------- */
/* Can a mob of the given height enter cell (x, y, z)? The cell and the head
 * cell must be open, the step up may be one block high, the floor must be
 * within four blocks below (no walking into a void or a deep pit) and lava
 * or water are never entered. Used by the steering below. */
static int mob_can_enter(int x, int y, int z, int height_q)
{
    int tall = height_q > 65536;
    if (x < 1 || x >= WX - 1 || z < 1 || z >= WZ - 1) return 0;
    if (y < 1 || y >= WY - 1) return 0;
    uint8_t b0 = get_block(x, y, z);
    if (b0 == WC_B_LAVA || b0 == WC_B_WATER) return 0;
    if (bdef[b0].solid) {
        /* a one block step up: the space above it must be open */
        if (get_block(x, y + 1, z) == WC_B_LAVA) return 0;
        if (solid_at(x, y + 1, z)) return 0;
        if (tall && solid_at(x, y + 2, z)) return 0;
        return 1;
    }
    if (tall && solid_at(x, y + 1, z)) return 0;
    if (solid_at(x, y - 1, z)) return 1;
    for (int dy = 2; dy <= 4; dy++)
        if (solid_at(x, y - dy, z)) return 1;
    return 0;
}

/* Steering: keep the wanted velocity (vx, vz) if the cell one block ahead is
 * free; otherwise fan out through +-45, +-90, +-135 and 180 degrees and take
 * the first free heading (the mob walks around the obstacle). Returns the
 * chosen speed scale (0 when nothing is free: the mob waits). */
static void mob_steer(struct mob *m, const struct mobdef *d, fix vx, fix vz)
{
    int bx = m->x >> 16, by = m->y >> 16, bz = m->z >> 16;
    int sx = (vx > 0) - (vx < 0), sz = (vz > 0) - (vz < 0);
    if (sx == 0 && sz == 0) { m->vx = vx; m->vz = vz; return; }
    if (mob_can_enter(bx + sx, by, bz + sz, d->height_q)) { m->vx = vx; m->vz = vz; return; }
    int speed = vx < 0 ? -vx : vx;
    int spz = vz < 0 ? -vz : vz;
    if (spz > speed) speed = spz;
    int a0 = atan2_1024(vx, -vz);
    static const int fan[8] = { 128, -128, 256, -256, 384, -384, 512, 0 };
    for (int k = 0; k < 8; k++) {
        int a = (a0 + fan[k]) & 1023;
        fix nvx = fmul(qsin(a), speed), nvz = -fmul(qcos(a), speed);
        int nx = (nvx > 0) - (nvx < 0), nz = (nvz > 0) - (nvz < 0);
        if (nx == 0 && nz == 0) continue;
        if (mob_can_enter(bx + nx, by, bz + nz, d->height_q)) {
            m->vx = nvx; m->vz = nvz;
            if (!m->steered) {
                m->steered = 1;
                serial_write("wincraft: mob avoids obstacle ");
                serial_write(d->name);
                serial_write("\n");
            }
            return;
        }
    }
    m->vx = 0; m->vz = 0;
}

/* lot 0.1.962: monster spawner of the buried dungeons. While the player is
 * within 20 blocks of a recorded spawner, the spawner tries to spawn a
 * zombie or a skeleton on a free floor cell of its room (up to four
 * hostile mobs within 8 blocks of the spawner). */
static void spawner_tick(void)
{
    if (dim != 0 || spawner_n <= 0) return;
    int pxi = px >> 16, pzi = pz >> 16;
    for (int si = 0; si < spawner_n; si++) {
        int sx = spawners[si].ax - org_x, sy = spawners[si].ay, sz = spawners[si].az - org_z;
        int ddx = sx - pxi, ddz = sz - pzi;
        if (ddx < -20 || ddx > 20 || ddz < -20 || ddz > 20) continue;
        int near = 0;
        for (int i = 0; i < MAX_MOBS; i++)
            if (mobs[i].alive && mobdefs[mobs[i].type].hostile &&
                (mobs[i].x >> 16) >= sx - 8 && (mobs[i].x >> 16) <= sx + 8 &&
                (mobs[i].z >> 16) >= sz - 8 && (mobs[i].z >> 16) <= sz + 8) near++;
        if (near >= 4) continue;
        uint32_t h = hash_u32((uint32_t)(timer_ticks() & 0x7fff), (uint32_t)(si + 1), 227, world_seed);
        int type = (h & 1) ? 2 : 1;      /* zombie or skeleton */
        for (int a = 0; a < 16; a++) {
            uint32_t r = hash_u32((uint32_t)(si * 31 + a), (uint32_t)(timer_ticks() & 0x7fff), 229, world_seed);
            int ox = (int)((r >> 2) % 9) - 4, oz = (int)((r >> 10) % 9) - 4;
            if (ox == 0 && oz == 0) continue;
            int lx = sx + ox, lz = sz + oz;
            if (lx < 3 || lx >= WX - 3 || lz < 3 || lz >= WZ - 3) continue;
            if (get_block(lx, sy, lz) != WC_B_AIR || get_block(lx, sy + 1, lz) != WC_B_AIR) continue;
            if (!bdef[get_block(lx, sy - 1, lz)].solid) continue;
            int slot = -1;
            for (int i = 0; i < MAX_MOBS; i++) if (!mobs[i].alive) { slot = i; break; }
            if (slot < 0) return;
            struct mob *m = &mobs[slot];
            m->alive = 1; m->type = type; m->hp = mobdefs[type].hp; m->hurt = 0; m->cd = 0;
            m->burn = 0; m->weapon = type == 2 ? WC_I_BOW : 0;
            for (int ai = 0; ai < 4; ai++) { m->armor[ai] = 0; m->adur[ai] = 0; }
            m->house = 0; m->prof = 0; m->sleeping = 0; m->routine = 0; m->at_work = 0;
            m->home_x = m->home_y = m->home_z = 0;
            m->bed_x = m->bed_y = m->bed_z = 0;
            m->job_x = m->job_y = m->job_z = 0;
            m->on_ground = 0; m->fuse = 0; m->ai_timer = 0; m->state = 0;
            m->steered = 0; m->light = light_level_at(lx, sy, lz); m->fall_peak = 0;
            m->stuck = 0; m->kb = 0; m->sheared = 0; m->shear_t = 0; m->kvx = m->kvz = 0;
            m->x = lx << 16; m->y = sy << 16; m->z = lz << 16;
            m->sx = m->x; m->sz = m->z; m->moved = 0;
            m->vx = m->vy = m->vz = 0;
            m->yaw = atan2_1024(px - m->x, -(pz - m->z));
            serial_write("wincraft: dungeon spawner spawn ");
            serial_write(mob_name(type));
            serial_write(" x="); serial_write_int(lx);
            serial_write(" y="); serial_write_int(sy);
            serial_write(" z="); serial_write_int(lz);
            serial_write(" spawner="); serial_write_int(sx);
            serial_write(","); serial_write_int(sy);
            serial_write(","); serial_write_int(sz);
            serial_write("\n");
            break;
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
        /* 64-bit sum: a 32-bit fix square overflows above 0.7 block and
         * made hostile mobs "hit" from far away */
        int64_t dist2 = (int64_t)dx * dx + (int64_t)dz * dz;
        fix dist = (fix)isqrt64((uint64_t)dist2);
        fix distb = dist >> 16;
        /* the model boxes turn toward the player (hostile and near passive
         * mobs) or toward the walk direction */
        if (d->hostile || dist < 8 * FQ) m->yaw = atan2_1024(dx, -dz);
        else if (m->vx || m->vz) m->yaw = atan2_1024(m->vx, -m->vz);
        /* lot 0.1.951: undead (zombie, skeleton) burn in direct sunlight
         * during the day, one point every second, like Minecraft */
        if ((m->type == 1 || m->type == 2) && dim == 0) {
            int mxb = m->x >> 16, myb = (m->y >> 16) + 1, mzb = m->z >> 16;
            int sky = (mxb >= 0 && mxb < WX && myb >= 0 && myb < WY && mzb >= 0 && mzb < WZ)
                      ? sky_light[widx(mxb, myb, mzb)] : 0;
            if (!is_night_now && sky >= 12) {
                int now = (int)timer_ticks();
                if (m->burn == 0) m->burn = now + 100;
                if (now >= m->burn) {
                    m->burn = now + 100;
                    log_mob("mob burns", m->type);
                    if (damage_mob(i, 1)) continue;
                }
            } else m->burn = 0;
        }
        if (distb > 64) {  /* outside the loaded area: despawn */
            m->alive = 0;
            log_mob("mob despawn", m->type);
            continue;
        }
        if (d->hostile && dim == 0 && !is_night_now && dist > 32 * FQ &&
            light_level_at(m->x >> 16, (m->y >> 16) + 1, m->z >> 16) >= 12) {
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
                    if (m->weapon) {
                        serial_write("wincraft: mob strike zombie weapon=");
                        serial_write(mob_weapon_name(m->weapon));
                        serial_write("\n");
                    }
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
            } else if (m->type == 9) { /* blaze: floats, keeps its distance, shoots fireballs */
                m->vx = fmul(dirx, d->speed_q);
                m->vz = fmul(dirz, d->speed_q);
                if (dist < 5 * FQ) { m->vx = -m->vx; m->vz = -m->vz; }
                else if (dist < 10 * FQ) { m->vx = -fmul(dirz, d->speed_q / 2); m->vz = fmul(dirx, d->speed_q / 2); }
                if (m->cd == 0 && dist < 18 * FQ) {
                    m->cd = 150;
                    shoot_fireball(m);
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
        } else if (m->type == 8 && m->house > 0) {
            /* lot 0.1.962: a village villager bound to its house: it works
             * at its profession block during the day (farmer wheat plot,
             * armorer furnace, librarian bookshelf, cleric brewing stand)
             * and walks back to its own bed at night and sleeps there until
             * dawn. Routine transitions are logged once each. */
            int night = is_night_now;
            /* walking speed of a bound villager: 0.6 block/s (the generic
             * mob speed_q of 600 is a raw unit here, far too slow for a
             * routine that must reach the bed or the job within a day) */
            fix vspd = (fix)(FQ * 6 / 10);
            int txb = night ? m->bed_x : m->job_x;
            int tzb = night ? m->bed_z : m->job_z;
            fix ex = (fix)(txb << 16) + FQ / 2 - m->x;
            fix ez = (fix)(tzb << 16) + FQ / 2 - m->z;
            int64_t d2 = (int64_t)ex * ex + (int64_t)ez * ez;
            /* a bed is solid: the closest a mob can stand to the bed cell is
             * one block, so "at site" means within 1.25 block */
            int64_t sit = (int64_t)(FQ * 5 / 4);
            int at_site = d2 < sit * sit;
            if (night) {
                if (at_site) {
                    m->vx = m->vz = 0;
                    if (!m->sleeping) {
                        m->sleeping = 1; m->routine = 3; m->at_work = 0;
                        serial_write("wincraft: villager sleep x="); serial_write_int(m->x >> 16);
                        serial_write(" y="); serial_write_int(m->y >> 16);
                        serial_write(" z="); serial_write_int(m->z >> 16);
                        serial_write(" house="); serial_write_dec((uint64_t)m->house);
                        serial_write("\n");
                    }
                } else {
                    m->sleeping = 0; m->routine = 1;
                    fix dist = (fix)isqrt64((uint64_t)d2);
                    m->vx = fmul(fdiv(ex, dist), vspd);
                    m->vz = fmul(fdiv(ez, dist), vspd);
                    m->yaw = atan2_1024(ex, -ez);
                }
            } else {
                if (m->sleeping) {
                    m->sleeping = 0; m->routine = 4;
                    serial_write("wincraft: villager wake house=");
                    serial_write_dec((uint64_t)m->house);
                    serial_write("\n");
                }
                if (at_site) {
                    m->vx = m->vz = 0;
                    if (!m->at_work) {
                        m->at_work = 1; m->routine = 2;
                        serial_write("wincraft: villager work prof=");
                        serial_write(village_prof_name[m->prof]);
                        serial_write(" x="); serial_write_int(m->x >> 16);
                        serial_write(" z="); serial_write_int(m->z >> 16);
                        serial_write(" house="); serial_write_dec((uint64_t)m->house);
                        serial_write("\n");
                    }
                } else {
                    m->at_work = 0; m->routine = 1;
                    fix dist = (fix)isqrt64((uint64_t)d2);
                    m->vx = fmul(fdiv(ex, dist), vspd);
                    m->vz = fmul(fdiv(ez, dist), vspd);
                    m->yaw = atan2_1024(ex, -ez);
                }
            }
        } else {
            /* passive wandering */
            if (m->ai_timer <= 0) {
                uint32_t r = hash_u32((uint32_t)(timer_ticks() & 0x7fff), (uint32_t)i, 99, world_seed);
                m->ai_timer = 60 + (int)(r & 127);     /* 1 to 3 s per phase */
                m->tx = (int)((r >> 8) & 1023);
                m->state = ((r >> 20) & 7) == 0 ? 0 : 1;  /* resting 1 time in 8 */
                if (m->state) log_mob("mob move", m->type);   /* starts walking */
            } else m->ai_timer--;
            if (m->state) {
                m->vx = fmul(qsin(m->tx), d->speed_q);
                m->vz = fmul(qcos(m->tx), -d->speed_q);
            } else { m->vx = m->vz = 0; }
        }
        /* lot 0.1.883: melee knockback overrides the AI velocity for a few
         * ticks, pushing the mob away from the player; then the sheep wool
         * grows back after its timer */
        if (m->kb > 0) {
            m->kb--;
            m->vx = m->kvx; m->vz = m->kvz;
            m->kvx = fmul(m->kvx, 32768); m->kvz = fmul(m->kvz, 32768);
        } else if (m->vx || m->vz) mob_steer(m, d, m->vx, m->vz);
        if (m->sheared && --m->shear_t <= 0) { m->sheared = 0; log_mob("sheep wool regrown", m->type); }
        /* the blaze floats in the Nether: no gravity, keeps its height */
        if (m->type == 9 && dim == 1) { m->vy = 0; m->on_ground = 1; }
        else m->vy -= fmul(28 * FQ, dt);
        fix pvx_before = m->vx, pvz_before = m->vz;
        move_entity(&m->x, &m->y, &m->z, &m->vx, &m->vy, &m->vz, dt, 20000, d->height_q, &m->on_ground);
        /* fall damage: a fall of more than four blocks hurts a mob */
        if (m->type == 9 && dim == 1) m->fall_peak = 0;
        else if (m->on_ground) {
            if (m->fall_peak > m->y) {
                fix drop = m->fall_peak - m->y;
                if (drop > 4 * FQ) {
                    int dmg = (int)((drop >> 16) - 3);
                    if (dmg > 12) dmg = 12;
                    if (damage_mob(i, dmg)) continue;
                }
            }
            m->fall_peak = 0;
        } else if (m->fall_peak < m->y) m->fall_peak = m->y;
        /* lava hurts mobs (every quarter of a second at most) */
        if (get_block(m->x >> 16, m->y >> 16, m->z >> 16) == WC_B_LAVA &&
            (int)(timer_ticks() & 15) == 0 && m->hurt == 0) {
            if (damage_mob(i, 4)) continue;
        }
        if (!m->moved) {
            fix dx = m->x - m->sx, dz = m->z - m->sz;
            if (dx < 0) dx = -dx;
            if (dz < 0) dz = -dz;
            if (dx + dz >= 32768) {
                m->moved = 1;
                serial_write("wincraft: mob move ");
                serial_write(d->name);
                serial_write("\n");
            }
        }
        /* spider climbs when its horizontal move gets blocked */
        if (m->type == 3 && (pvx_before != 0 || pvz_before != 0) && m->vx == 0 && m->vz == 0)
            m->vy = 3 * FQ;
        /* passive mobs and zombies hop over a one-block step when blocked
         * (Minecraft: zombies climb a one-block ledge to reach the player) */
        if ((!d->hostile || m->type == 1) && (pvx_before != 0 || pvz_before != 0) && m->vx == 0 && m->vz == 0 && m->on_ground)
            m->vy = 5 * FQ;
        if (m->y < 0) { m->y = 0; m->vy = 0; }
        /* mobs drown/fall out of the world or stand in water: despawn slowly */
    }
    update_arrows(dt);

    /* spawning pass every 2 seconds */
    if (spawn_timer > 0) spawn_timer--;
    else {
        spawn_timer = 200;
        if (dim == 1) {
            /* the Nether: blazes appear in the dark around the player */
            if (mob_count(1) < 6)
                spawn_mob_natural(9, 10 + (int)(hash_u32((uint32_t)timer_ticks(), 5, world_seed, 8) % 13), 2);
        } else {
            if (mob_count(1) < 6) {
                int type = (int)(hash_u32((uint32_t)timer_ticks(), 3, world_seed, 1) % 4);
                spawn_mob_natural(type, 12 + (int)(hash_u32((uint32_t)timer_ticks(), 5, world_seed, 2) % 17), 3);
            }
            if (!is_night_now && mob_count(0) < 6) {
                int type = 4 + (int)(hash_u32((uint32_t)timer_ticks(), 7, world_seed, 3) % 5);
                spawn_mob_natural(type, 16 + (int)(hash_u32((uint32_t)timer_ticks(), 9, world_seed, 4) % 21), 3);
            }
            /* lot 0.1.962: monster spawners of the buried dungeons */
            spawner_tick();
            /* lot 0.1.948: villagers in the village houses; lot 0.1.958:
             * fill every house of the village in the same pass */
            for (int vsp = 0; vsp < VILLAGE_HOUSES; vsp++)
                if (!spawn_village_villagers()) break;
        }
    }
}

/* step 15: HUD biome label of the column under the player. */
static const char *const biome_hud_name[WC_BIOME_COUNT] = {
    "Ocean", "Plage", "Plaines", "Foret", "Desert", "Neige", "Montagnes"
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
    g_state = WC_SC_PLAY; need_recenter = 0; pointer_locked = 0;
    spawn_set = 0;
    prep_reset();
    if (load_world(cur_world_path)) {
        wcui_set_screen(WC_SC_PLAY);
        wincraft_log("world loaded");
    } else {
        if (pending_seed_set) world_seed = pending_seed;
        else world_seed = (uint32_t)timer_ticks() * 2654435761u + 0x2545F491u;
        pending_seed_set = 0;
        serial_write("wincraft: world new name=");
        serial_write(cur_world_name);
        serial_write(" path=");
        serial_write(cur_world_path);
        serial_write("\n");
        edit_count = 0;
        day_time = 12000;
        dim = 0; gen_dim = 0; edit_count_n = 0; portal_timer = 0; portal_cool = 0;
    org_x = 0; org_z = 0; spawn_ax = -1;
        for (int i = 0; i < MAX_DROPS; i++) drops[i].alive = 0;   /* new world: no old ground items */
        gen_world(world_seed);
        wcui_reset_kit();
        wcui_chest_clear();
        chest_store_n = 0; chest_cur = -1;
        chest_index_clear();
        wcui_furnace_clear();
        respawn_player();          /* chooses the spawn and places the springs */
        was_night = 0;
        compute_sky();
        serial_write("wincraft: world created seed=");
        serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
        serial_write("\n");
        log_biomes();
    log_caves_ores();
    log_trees();
    log_ravines();
    log_structures();
    log_view("wincraft: view");
}
    if (!spawn_set) {
        if (spawn_ax < 0) compute_spawn(&spawn_px, &spawn_py, &spawn_pz, &spawn_yaw);
        else {
            spawn_px = (fix)(((spawn_ax - org_x) << 16) + FQ / 2);
            spawn_py = (fix)(spawn_ay << 16);
            spawn_pz = (fix)(((spawn_az - org_z) << 16) + FQ / 2);
        }
        spawn_set = 1;
    }
    serial_write("wincraft: world spawn x="); serial_write_int(spawn_px >> 16);
    serial_write(" y="); serial_write_int(spawn_py >> 16);
    serial_write(" z="); serial_write_int(spawn_pz >> 16);
    serial_write(" yaw="); serial_write_int(spawn_yaw);
    serial_write(" org x="); serial_write_int(org_x);
    serial_write(" z="); serial_write_int(org_z);
    serial_write("\n");
    log_water_example();
    cheat_open = 0; cheat_len = 0; cheat_god = 0; cheat_fly = 0; cheat_mode = 0;
    light_rebuild_all();
    compute_sky();
    was_night = is_night_now;
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    /* the ground items are saved since v9: keep the ones load_world() has
     * just restored instead of wiping them here (only a new world clears
     * them, in the branch above) */
    for (int i = 0; i < MAX_PARTICLES; i++) parts[i].life = 0;
    weather_auto = 1;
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
/* 0.1.953 : environ 64 Mio de tableaux statiques (monde, lumiere, zbuffer,
 * frame, icones, faces) quittent le .bss du noyau et sont alloues seulement
 * quand le joueur ouvre WinCraft. Un echec laisse le jeu ferme sans toucher
 * au reste du systeme. */
static void wincraft_free_buffers(void)
{
    if (world != NULL) { kfree(world); world = NULL; }
    if (flow_lvl != NULL) { kfree(flow_lvl); flow_lvl = NULL; }
    if (sky_light != NULL) { kfree(sky_light); sky_light = NULL; }
    if (block_light != NULL) { kfree(block_light); block_light = NULL; }
    if (light_q != NULL) { kfree(light_q); light_q = NULL; }
    if (view_fb != NULL) { kfree(view_fb); view_fb = NULL; }
    if (view_zb != NULL) { kfree(view_zb); view_zb = NULL; }
    if (view_lzb != NULL) { kfree(view_lzb); view_lzb = NULL; }
    if (view_out != NULL) { kfree(view_out); view_out = NULL; }
    if (icon32 != NULL) { kfree(icon32); icon32 = NULL; }
    if (chunk_faces != NULL) { kfree(chunk_faces); chunk_faces = NULL; }
}

static int wincraft_alloc_buffers(void)
{
    if (view_fb != NULL)
        return 1;
    size_t wv = (size_t)WX * WY * WZ;
    size_t vpix = (size_t)MAX_RW * MAX_RH;
    size_t opix = (size_t)MAX_OW * MAX_OH;
    world = (uint8_t *)kmalloc(wv);
    flow_lvl = (uint8_t *)kmalloc(wv);
    sky_light = (uint8_t *)kmalloc(wv);
    block_light = (uint8_t *)kmalloc(wv);
    light_q = (int32_t *)kmalloc((size_t)LQ_SIZE * sizeof(int32_t));
    view_fb = (uint32_t *)kmalloc(vpix * sizeof(uint32_t));
    view_zb = (uint32_t *)kmalloc(vpix * sizeof(uint32_t));
    view_lzb = (uint32_t *)kmalloc(vpix * sizeof(uint32_t));
    view_out = (uint32_t *)kmalloc(opix * sizeof(uint32_t));
    icon32 = (uint32_t (*)[32 * 32])kmalloc((size_t)WC_ITEM_COUNT * 32 * 32 * sizeof(uint32_t));
    chunk_faces = (uint32_t (*)[FACES_PER_CHUNK])kmalloc((size_t)NCH * FACES_PER_CHUNK * sizeof(uint32_t));
    if (world == NULL || flow_lvl == NULL || sky_light == NULL || block_light == NULL ||
        light_q == NULL || view_fb == NULL || view_zb == NULL || view_lzb == NULL ||
        view_out == NULL || icon32 == NULL || chunk_faces == NULL) {
        serial_write("wincraft: memoire insuffisante pour le monde\n");
        wincraft_free_buffers();
        return 0;
    }
    memset(world, 0, wv);
    memset(flow_lvl, 0, wv);
    memset(sky_light, 0, wv);
    memset(block_light, 0, wv);
    memset(light_q, 0, (size_t)LQ_SIZE * sizeof(int32_t));
    memset(view_fb, 0, vpix * sizeof(uint32_t));
    memset(view_zb, 0, vpix * sizeof(uint32_t));
    memset(view_lzb, 0, vpix * sizeof(uint32_t));
    memset(view_out, 0, opix * sizeof(uint32_t));
    memset(icon32, 0, (size_t)WC_ITEM_COUNT * 32 * 32 * sizeof(uint32_t));
    memset(chunk_faces, 0, (size_t)NCH * FACES_PER_CHUNK * sizeof(uint32_t));
    return 1;
}

void wincraft_open(void)
{
    if (!wincraft_alloc_buffers())
        return;
    init_bdef();
    wcui_init();
    if (!textures_ready) {
        gen_textures();
        gen_mob_sprites();
        log_mob_defs();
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
int wincraft_captures_mouse(void)
{
    if (!active || !g_focused || cheat_open) return 0;
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST ||
        g_state == WC_SC_FURNACE || g_state == WC_SC_ENCHANT || g_state == WC_SC_TRADE)
        return 1;                      /* cursor lock of the slot screens (0.1.778) */
    return g_state == WC_SC_PLAY && pointer_locked;
}
int wincraft_take_quit(void) { int q = g_quit; g_quit = 0; return q; }
int wincraft_wants_frame(void) { return active && g_focused && (g_state == WC_SC_PLAY || g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_WORLDS); }

void wincraft_close(void)
{
    if (!active) return;
    if (g_state != WC_SC_TITLE && g_state != WC_SC_OPTIONS && g_state != WC_SC_WORLDS) save_world();
    active = 0;
    g_focused = 0;
    wincraft_log("closed");
}

/* ---- first-person hand and held item (drawn over the 3D view) ---------- */
#include "wclogo_data.h"

int wincraft_logo_h(int lw)
{
    if (lw < 1) lw = 1;
    return (lw * WCLOGO_H + WCLOGO_W / 2) / WCLOGO_W;
}

/* Title logo: the real image resources/games/wincraft/logo/wincraft_logo.png
 * (word WINCRAFT rendered with Minecraft-Font, stone fill from Rosources,
 * outline and extrusion baked in; see tools/assets/mkwclogo.py), stored as
 * RGB565 pixels in wclogo_data.h (0 = transparent outside the outline). `lw`
 * is the drawn width in pixels, centred on cx, top edge at `top`; scaled by
 * whole pixels (nearest neighbour) into a cache buffer and blitted with one
 * gfx_blit_surface_key call, so the title panorama shows around the logo. */
void wincraft_draw_logo(int cx, int top, int lw)
{
    if (lw < 1) lw = 1;
    if (lw > 520) lw = 520;
    int lh = wincraft_logo_h(lw);
    static uint32_t cache[520 * 120];
    static int cache_w = -1;
    if (lw != cache_w) {
        for (int py = 0; py < lh; py++) {
            int sy = py * WCLOGO_H / lh;
            for (int px = 0; px < lw; px++) {
                int sx = px * WCLOGO_W / lw;
                uint16_t c = wclogo_pixels[sy * WCLOGO_W + sx];
                if (!c) { cache[py * lw + px] = 0; continue; }   /* transparent */
                int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                cache[py * lw + px] = gfx_rgb((uint8_t)((r << 3) | (r >> 2)),
                                              (uint8_t)((g << 2) | (g >> 4)),
                                              (uint8_t)((b << 3) | (b >> 2)));
            }
        }
        cache_w = lw;
    }
    gfx_blit_surface_key(cache, cx - lw / 2, top, lw, lh, lw);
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
        if (tu > TEX_SIZE - 1) tu = TEX_SIZE - 1;
        if (tv < 0) tv = 0;
        if (tv > TEX_SIZE - 1) tv = TEX_SIZE - 1;
        uint32_t t = tex[tv * TEX_SIZE + tu];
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
    /* TEX_SIZE texels across s pixels; Q8 keeps the steps exact */
    int q = (TEX_SIZE * 256 << 8) / s;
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

/* The arm itself is drawn in 3D inside the view by draw_arm_view()
 * (wincraft_draw.inc): two textured quads using the 16x16 wchand_arm tile.
 * This function only draws the held item over the arm, from the gfx side. */
void wincraft_draw_hand(int x, int y, int w, int h, int item)
{
    int right = x + w - 1, bot = y + h - 1;
    if (item <= 0) return;
    if (item < WC_BLOCK_COUNT && bdef[item].solid && item != WC_B_TALL_GRASS &&
        item != WC_B_FLOWER && item != WC_B_TORCH && item != WC_B_WATER &&
        item != WC_B_LAVA) {
        draw_held_cube(right - 150, bot - 172, 42, bdef[item].top, bdef[item].side);
    } else if (item == WC_I_BOW && bow_drawing) {
        /* lot 0.1.883: the drawn bow shows its pulling stage (0..2) in the
         * hand, from the CC0 Rosources bow_pulling_* art */
        int stage = bow_charge < 25 ? 0 : bow_charge < 75 ? 1 : 2;
        draw_scaled_tex(extra_tex[stage], 16, right - 190, bot - 190, 92, 1);
    } else {
        wincraft_draw_item_icon(item, right - 190, bot - 190, 92);
    }
}

void wincraft_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_WORLDS) {
        if (!view_valid) { /* nothing */ }
        wcui_draw_screen(g_state, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
        return;
    }
    if (!view_valid) render_world(w, h);
    if (view_valid && g_state != WC_SC_TITLE)
        gfx_blit_surface(view_out, x, y, view_w, view_h, view_w);
    int show_cross = (g_state == WC_SC_PLAY);
    if ((g_state == WC_SC_PLAY || g_state == WC_SC_PAUSE || g_state == WC_SC_DEAD) && cam_mode == 0)
        wincraft_draw_hand(x, y, w, h, wcui_selected_item());
    int air = 0;
    if (g_state == WC_SC_PLAY) {
        int ex = px >> 16, ey = (py + EYE_HEIGHT) >> 16, ez = pz >> 16;
        if (get_block(ex, ey, ez) == WC_B_WATER) air = air_meter;   /* bubbles left */
    }
    wcui_set_effects(fx_strength / 5, fx_speed / 5);
    wcui_draw_hud(x, y, w, h, health, hunger, is_night_now ? 1 : 0, show_cross, air);
    if (g_state == WC_SC_PLAY && !pointer_locked) wcui_pointer_hint(x, y, w, h);
    if (g_state == WC_SC_PAUSE) wcui_draw_screen(WC_SC_PAUSE, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else     if (g_state == WC_SC_DEAD) wcui_draw_screen(WC_SC_DEAD, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_INV) wcui_draw_screen(WC_SC_INV, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_CRAFT) wcui_draw_screen(WC_SC_CRAFT, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_CHEST) wcui_draw_screen(WC_SC_CHEST, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_FURNACE) wcui_draw_screen(WC_SC_FURNACE, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_ENCHANT) wcui_draw_screen(WC_SC_ENCHANT, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    else if (g_state == WC_SC_TRADE) wcui_draw_screen(WC_SC_TRADE, x, y, w, h, health, hunger, is_night_now ? 1 : 0);
    if (hurt_flash > 0 && (g_state == WC_SC_PLAY || g_state == WC_SC_PAUSE))
        wcui_damage_flash(x, y, w, h, hurt_flash * 4);
}

void wincraft_wheel(int delta)
{
    if (!active || g_state != WC_SC_PLAY) return;
    if (delta > 0) wcui_wheel(-1);
    else if (delta < 0) wcui_wheel(1);
}

/* ---- cheat commands ---------------------------------------------------- */
/* New world from a chosen seed (cheat "/seed <n>"): the steps of the Solo
 * button in start_solo(), with the world logs printed again, so a scenario
 * can pick a known seed (dense trees, coast, ...) instead of the random one. */
static void start_fresh_world(uint32_t seed)
{
    world_seed = seed;
    edit_count = 0;
    day_time = 12000;
    dim = 0; gen_dim = 0; edit_count_n = 0; portal_timer = 0; portal_cool = 0;
    org_x = 0; org_z = 0; spawn_ax = -1;
    spawn_set = 0;
    prep_reset();
    gen_world(world_seed);
    wcui_reset_kit();
    wcui_chest_clear();
    chest_store_n = 0; chest_cur = -1;
    chest_index_clear();
    wcui_furnace_clear();
    respawn_player();
    was_night = 0;
    compute_sky();
    light_rebuild_all();
    serial_write("wincraft: world created seed=");
    serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
    serial_write("\n");
    log_biomes();
    log_caves_ores();
    log_trees();
    log_ravines();
    log_structures();
    log_view("wincraft: view");
    serial_write("wincraft: world spawn x="); serial_write_int(spawn_px >> 16);
    serial_write(" y="); serial_write_int(spawn_py >> 16);
    serial_write(" z="); serial_write_int(spawn_pz >> 16);
    serial_write(" yaw="); serial_write_int(spawn_yaw);
    serial_write(" org x="); serial_write_int(org_x);
    serial_write(" z="); serial_write_int(org_z);
    serial_write("\n");
    log_water_example();
    was_night = is_night_now;
    for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
    for (int i = 0; i < MAX_ARROWS; i++) arrows[i].alive = 0;
    for (int i = 0; i < MAX_DROPS; i++) drops[i].alive = 0;
    for (int i = 0; i < MAX_PARTICLES; i++) parts[i].life = 0;
    weather_auto = 1;
    spawn_timer = 50;
    view_valid = 0;
    compute_target();
}

static void regen_world_seed(uint32_t seed)
{
    start_fresh_world(seed);
}

/* Cheat "/liquid water|lava col|row <n>": a spring at every cell of the
 * column x=n (or of the row z=n) of the window, on the first air cell above
 * the ground (cells that are already water, ice or rock are skipped). The
 * scenario of the seam flow places such a curtain on the edge that is about
 * to be crossed. */
static void cheat_liquid(int kind, int col, int n)
{
    uint8_t liq = kind ? WC_B_LAVA : WC_B_WATER;
    int cells = 0;
    if (n < 0 || n >= (col ? WX : WZ)) return;
    for (int i = 0; i < (col ? WZ : WX); i++) {
        int x = col ? n : i, z = col ? i : n;
        int top = top_solid(x, z);
        int y = top + 1;
        if (dim) {
            /* the Nether ceiling hides the floor from top_solid: use the
             * first air cell standing on a solid floor below the ceiling */
            y = 0;
            for (int yy = 1; yy < NETHER_CEIL_Y && yy < WY - 1; yy++)
                if (world[widx(x, yy, z)] == WC_B_AIR &&
                    bdef[world[widx(x, yy - 1, z)]].solid) { y = yy; break; }
            if (!y) continue;
        }
        if (y < 1 || y >= WY - 1) continue;
        if (world[widx(x, y, z)] != WC_B_AIR) continue;
        world[widx(x, y, z)] = liq;
        flow_lvl[widx(x, y, z)] = 0;
        record_edit(x, y, z, liq);
        rebuild_faces_around(x, z);
        light_update_at(x, z);
        cells++;
    }
    serial_write(kind ? "wincraft: cheat liquid lava " : "wincraft: cheat liquid water ");
    serial_write(col ? "col=" : "row=");
    serial_write_dec((uint64_t)n);
    serial_write(" cells=");
    serial_write_dec((uint64_t)cells);
    serial_write("\n");
}

/* Cheat "/digest <x> <z>": FNV hash of the 16x16x64 block column at the
 * absolute coordinates (x, z), generated from the current seed with the real
 * generator (window moved far away, gen_world, hash, window rebuilt at its
 * original place). Same seed and coordinates give the same hash; another
 * seed gives another hash: the far chunk is a pure function of the seed. */
static void cheat_digest(int ax, int az)
{
    int sx = org_x, sz = org_z;
    uint32_t seed = world_seed;
    int ox = (ax & ~15) - ((WX / 2) & ~15);
    int oz = (az & ~15) - ((WZ / 2) & ~15);
    ox -= ox % SHIFT; oz -= oz % SHIFT;
    org_x = ox; org_z = oz;
    gen_world(seed);
    int lx0 = ax - org_x - 8, lz0 = az - org_z - 8;
    if (lx0 < 0) lx0 = 0;
    if (lz0 < 0) lz0 = 0;
    if (lx0 > WX - 16) lx0 = WX - 16;
    if (lz0 > WZ - 16) lz0 = WZ - 16;
    uint32_t h = 2166136261u, blocks = 0;
    for (int y = 0; y < WY; y++)
        for (int dz = 0; dz < 16; dz++)
            for (int dx = 0; dx < 16; dx++) {
                uint32_t v = world[widx(lx0 + dx, y, lz0 + dz)];
                if (v) blocks++;
                h ^= v + 0x9e37u + (uint32_t)(y * 131 + dz * 17 + dx);
                h *= 16777619u;
                h ^= h >> 13;
            }
    for (int dz = 0; dz < 16; dz++)
        for (int dx = 0; dx < 16; dx++) {
            h ^= biome_map[(lz0 + dz) * WX + lx0 + dx];
            h *= 16777619u;
            h ^= h >> 13;
        }
    serial_write("wincraft: seed digest seed=");
    serial_write_dec((uint64_t)(seed & 0x7fffffff));
    serial_write(" x="); serial_write_int(ax);
    serial_write(" z="); serial_write_int(az);
    serial_write(" hash="); serial_write_dec((uint64_t)h);
    serial_write(" blocks="); serial_write_dec((uint64_t)blocks);
    serial_write("\n");
    /* put the window back where it was (edits re-applied) */
    org_x = sx; org_z = sz;
    gen_world(seed);
    apply_edits_box(0, WX, 0, WZ);
    rebuild_all_faces();
    view_valid = 0;
}

/* lot 0.1.831: the Nether dimension and its portal. A flint and steel on
 * an obsidian frame (4 wide, 5 high, 2x3 interior) fills the interior with
 * portal blocks; standing in a portal for 2 s travels to the Nether, and
 * the return portal of the arrival shelf brings the player back. */


static int portal_frame_cells(int ix, int iy, int iz, int axis)
{
    if (iy < 2 || iy + 3 >= WY - 1) return 0;
    for (int k = -1; k <= 2; k++) {
        int xb = ix + (axis ? 0 : k), zb = iz + (axis ? k : 0);
        if (xb < 1 || xb >= WX - 1 || zb < 1 || zb >= WZ - 1) return 0;
        if (world[widx(xb, iy - 1, zb)] != WC_B_OBSIDIAN) return 0;
        if (world[widx(xb, iy + 3, zb)] != WC_B_OBSIDIAN) return 0;
    }
    for (int dy = 0; dy < 3; dy++) {
        int xa = ix + (axis ? 0 : -1), za = iz + (axis ? -1 : 0);
        int xb = ix + (axis ? 0 : 2), zb = iz + (axis ? 2 : 0);
        if (xa < 1 || xa >= WX - 1 || za < 1 || za >= WZ - 1) return 0;
        if (xb < 1 || xb >= WX - 1 || zb < 1 || zb >= WZ - 1) return 0;
        if (world[widx(xa, iy + dy, za)] != WC_B_OBSIDIAN) return 0;
        if (world[widx(xb, iy + dy, zb)] != WC_B_OBSIDIAN) return 0;
    }
    for (int dy = 0; dy < 3; dy++)
        for (int d = 0; d < 2; d++) {
            int x = ix + (axis ? 0 : d), z = iz + (axis ? d : 0);
            if (x < 1 || x >= WX - 1 || z < 1 || z >= WZ - 1) return 0;
            if (world[widx(x, iy + dy, z)] != WC_B_AIR) return 0;
        }
    return 1;
}

static int try_light_portal(int bx, int by, int bz)
{
    for (int axis = 0; axis < 2; axis++) {
        int ix0 = axis ? bx : bx - 2;
        int iz0 = axis ? bz - 2 : bz;
        for (int iy = by - 3; iy <= by + 1; iy++) {
            for (int k = 0; k < 4; k++) {
                int ix = ix0 + (axis ? 0 : k), iz = iz0 + (axis ? k : 0);
                if (!portal_frame_cells(ix, iy, iz, axis)) continue;
                for (int dy = 0; dy < 3; dy++)
                    for (int d = 0; d < 2; d++) {
                        int x = ix + (axis ? 0 : d), z = iz + (axis ? d : 0);
                        set_block_raw(x, iy + dy, z, WC_B_NETHER_PORTAL);
                        record_edit(x, iy + dy, z, WC_B_NETHER_PORTAL);
                        flow_lvl[widx(x, iy + dy, z)] = 0;
                        rebuild_faces_around(x, z);
                        light_update_at(x, z);
                    }
                serial_write("wincraft: nether portal lit x=");
                serial_write_dec((uint64_t)ix); serial_write(" y=");
                serial_write_dec((uint64_t)iy); serial_write(" z=");
                serial_write_dec((uint64_t)iz); serial_write(" axis=");
                serial_write(axis ? "z\n" : "x\n");
                return 1;
            }
        }
    }
    return 0;
}

static int nether_wart_count;
static void count_nether_stats(int *nr, int *ss, int *gl, int *qz, int *lv, int *nb, int *nf)
{
    int a = 0, b = 0, c = 0, d = 0, e = 0, f = 0, g = 0;
    nether_wart_count = 0;
    for (int y = 0; y < WY; y++)
        for (int z = 0; z < WZ; z++)
            for (int x = 0; x < WX; x++) {
                uint8_t q = world[widx(x, y, z)];
                if (q == WC_B_NETHERRACK) a++;
                else if (q == WC_B_SOUL_SAND) b++;
                else if (q == WC_B_GLOWSTONE) c++;
                else if (q == WC_B_NETHER_QUARTZ_ORE) d++;
                else if (q == WC_B_LAVA) e++;
                else if (q == WC_B_NETHER_BRICKS) f++;
                else if (q == WC_B_NETHER_BRICK_FENCE) g++;
                else if (q == WC_B_NETHER_WART) nether_wart_count++;
            }
    *nr = a; *ss = b; *gl = c; *qz = d; *lv = e; *nb = f; *nf = g;
}

static void enter_nether(void)
{
    int ex = px >> 16, ey = py >> 16, ez = pz >> 16;
    ow_px = px; ow_py = py; ow_pz = pz; ow_yaw = yaw; ow_pitch = pitch;
    ow_org_x = org_x; ow_org_z = org_z;
    serial_write("wincraft: nether enter x=");
    serial_write_dec((uint64_t)ex); serial_write(" y=");
    serial_write_dec((uint64_t)ey); serial_write(" z=");
    serial_write_dec((uint64_t)ez); serial_write("\n");
    dim = 1; gen_dim = 1;
    /* lot 0.1.855: the Nether has its own fixed window, anchored at (0,0):
     * the return portal, the arrival shelf, the fortress and the saved
     * Nether edits keep the same coordinates whatever the Overworld window
     * origin was when the portal was entered */
    org_x = 0; org_z = 0;
    prep_reset();
    gen_world(world_seed);
    apply_edits_box(0, WX, 0, WZ);
    /* arrival shelf: flat netherrack near the centre with a return portal */
    int cx = WX / 2, cz = WZ / 2;
    int h = 0;
    for (int y = WY - 1; y >= 1; y--) {
        uint8_t b = world[widx(cx, y, cz)];
        if (b != WC_B_AIR && b != WC_B_LAVA && bdef[b].solid) { h = y; break; }
    }
    if (h < 4) h = NETHER_LAVA_Y;
    if (h > NETHER_CEIL_Y - 10) h = NETHER_CEIL_Y - 10;
    int ix = cx + 3, iz = cz, iy = h + 1;
    for (int z = iz - 2; z <= iz + 2; z++)
        for (int x = ix - 3; x <= ix + 4; x++) {
            if (x < 1 || x >= WX - 1 || z < 1 || z >= WZ - 1) continue;
            for (int y = h + 1; y <= iy + 4 && y < WY - 1; y++) {
                if (world[widx(x, y, z)] != WC_B_AIR) {
                    set_block_raw(x, y, z, WC_B_AIR);
                    record_edit(x, y, z, WC_B_AIR);
                }
                flow_lvl[widx(x, y, z)] = 0;
            }
            if (world[widx(x, h, z)] == WC_B_AIR || world[widx(x, h, z)] == WC_B_LAVA) {
                set_block_raw(x, h, z, WC_B_NETHERRACK);
                record_edit(x, h, z, WC_B_NETHERRACK);
            }
            flow_lvl[widx(x, h, z)] = 0;
        }
    for (int k = -1; k <= 2; k++)
        for (int q = 0; q < 2; q++) {
            int yy = q ? iy + 3 : iy - 1;
            set_block_raw(ix + k, yy, iz, WC_B_OBSIDIAN);
            record_edit(ix + k, yy, iz, WC_B_OBSIDIAN);
            flow_lvl[widx(ix + k, yy, iz)] = 0;
        }
    for (int dy = 0; dy < 3; dy++) {
        for (int q = 0; q < 2; q++) {
            int xx = q ? ix + 2 : ix - 1;
            set_block_raw(xx, iy + dy, iz, WC_B_OBSIDIAN);
            record_edit(xx, iy + dy, iz, WC_B_OBSIDIAN);
            flow_lvl[widx(xx, iy + dy, iz)] = 0;
        }
        for (int d = 0; d < 2; d++) {
            set_block_raw(ix + d, iy + dy, iz, WC_B_NETHER_PORTAL);
            record_edit(ix + d, iy + dy, iz, WC_B_NETHER_PORTAL);
            flow_lvl[widx(ix + d, iy + dy, iz)] = 0;
        }
    }
    px = (fix)(((ix - 2) << 16) + 32768);
    py = (fix)((h + 1) << 16);
    pz = (fix)((iz << 16) + 32768);
    pvx = pvy = pvz = 0; on_ground = 1; fall_peak = py;
    portal_timer = 0; portal_cool = 3 * FQ;
    rebuild_all_faces();
    light_rebuild_all();
    view_valid = 0;
    compute_target();
    int nr, ss, gl, qz, lv, nb, nf;
    count_nether_stats(&nr, &ss, &gl, &qz, &lv, &nb, &nf);
    serial_write("wincraft: dimension nether netherrack=");
    serial_write_dec((uint64_t)nr);
    serial_write(" soul_sand="); serial_write_dec((uint64_t)ss);
    serial_write(" glowstone="); serial_write_dec((uint64_t)gl);
    serial_write(" quartz="); serial_write_dec((uint64_t)qz);
    serial_write(" lava="); serial_write_dec((uint64_t)lv);
    serial_write(" bricks="); serial_write_dec((uint64_t)nb);
    serial_write(" fence="); serial_write_dec((uint64_t)nf);
    serial_write(" wart="); serial_write_dec((uint64_t)nether_wart_count);
    serial_write("\n");
    /* lot 0.1.844: the Nether edits restored from the save, counted in the
     * window; the fortress anchor nearest to the window centre (local coords) */
    {
        int applied = 0;
        for (int i = 0; i < edit_count_n; i++) {
            int lx = edits_n[i].x - org_x, lz = edits_n[i].z - org_z;
            if (lx >= 0 && lx < WX && lz >= 0 && lz < WZ) applied++;
        }
        serial_write("wincraft: nether edits=");
        serial_write_dec((uint64_t)edit_count_n);
        serial_write(" applied="); serial_write_dec((uint64_t)applied);
        serial_write("\n");
    }
    {
        int ca0 = fort_floor_div(org_x - FORT_ARM), ca1 = fort_floor_div(org_x + WX + FORT_ARM);
        int cb0 = fort_floor_div(org_z - FORT_ARM), cb1 = fort_floor_div(org_z + WZ + FORT_ARM);
        int found = 0, fx = 0, fy = 0, fz = 0;
        for (int cj = cb0; cj <= cb1; cj++)
            for (int ci = ca0; ci <= ca1; ci++) {
                int ax, az, fyy;
                if (!fort_anchor(ci, cj, world_seed, &ax, &az, &fyy)) continue;
                /* nearest anchor to the window centre among those in reach */
                int lx = ax - org_x, lz = az - org_z;
                if (lx < -FORT_ARM || lx > WX + FORT_ARM || lz < -FORT_ARM || lz > WZ + FORT_ARM) continue;
                int d1 = lx > WX / 2 ? lx - WX / 2 : WX / 2 - lx;
                int d2 = lz > WZ / 2 ? lz - WZ / 2 : WZ / 2 - lz;
                int o1 = fx > WX / 2 ? fx - WX / 2 : WX / 2 - fx;
                int o2 = fz > WZ / 2 ? fz - WZ / 2 : WZ / 2 - fz;
                if (!found || d1 + d2 < o1 + o2) { fx = lx; fy = fyy; fz = lz; found = 1; }
            }
        if (found) {
            serial_write("wincraft: nether fortress x=");
            serial_write_int(fx);
            serial_write(" y="); serial_write_int(fy);
            serial_write(" z="); serial_write_int(fz);
            serial_write("\n");
        }
    }
    /* lot 0.1.952: the fortress chests of the window (one per room) */
    serial_write("wincraft: fortress chests count=");
    serial_write_dec((uint64_t)fchest_n);
    serial_write("\n");
    for (int i = 0; i < fchest_n; i++) {
        serial_write("wincraft: fortress chest x=");
        serial_write_int(fchests[i].ax - org_x);
        serial_write(" y="); serial_write_int(fchests[i].ay);
        serial_write(" z="); serial_write_int(fchests[i].az - org_z);
        serial_write("\n");
    }
    serial_write("wincraft: nether portal arrived x=");
    serial_write_dec((uint64_t)ix); serial_write(" y=");
    serial_write_dec((uint64_t)iy); serial_write(" z=");
    serial_write_dec((uint64_t)iz); serial_write("\n");
}

static void enter_overworld(void)
{
    int ex = (ow_px >> 16) + ow_org_x, ey = ow_py >> 16, ez = (ow_pz >> 16) + ow_org_z;
    dim = 0; gen_dim = 0;
    org_x = ow_org_x; org_z = ow_org_z;
    prep_reset();
    gen_world(world_seed);
    apply_edits_box(0, WX, 0, WZ);
    rebuild_all_faces();
    px = ow_px; py = ow_py; pz = ow_pz; yaw = ow_yaw; pitch = ow_pitch;
    pvx = pvy = pvz = 0; on_ground = 1;
    portal_timer = 0; portal_cool = 3 * FQ;
    view_valid = 0;
    compute_target();
    serial_write("wincraft: nether leave x=");
    serial_write_dec((uint64_t)ex); serial_write(" y=");
    serial_write_dec((uint64_t)ey); serial_write(" z=");
    serial_write_dec((uint64_t)ez); serial_write("\n");
    serial_write("wincraft: dimension overworld org x=");
    serial_write_int(org_x); serial_write(" z="); serial_write_int(org_z);
    serial_write("\n");
}

/* Called every step: a player inside portal blocks for 2 s travels to the
 * other dimension (3 s cooldown after a trip so the arrival does not bounce
 * back at once). Returns 1 when the dimension changed. */
static int nether_update(fix dt)
{
    if (portal_cool > 0) portal_cool -= dt;
    int fx = px >> 16, fy = py >> 16, fz = pz >> 16;
    int in_portal = 0;
    if (fx >= 0 && fx < WX && fz >= 0 && fz < WZ) {
        for (int dy = 0; dy < 2; dy++) {
            int yy = fy + dy;
            if (yy >= 0 && yy < WY && world[widx(fx, yy, fz)] == WC_B_NETHER_PORTAL) in_portal = 1;
        }
    }
    if (!in_portal) { portal_timer = 0; return 0; }
    if (portal_cool > 0) return 0;
    portal_timer += dt;
    if (portal_timer < 2 * FQ) return 0;
    portal_timer = 0;
    if (dim == 0) enter_nether(); else enter_overworld();
    portal_cool = 3 * FQ;
    return 1;
}

/* Cheat "/flowtest water|lava|source|contact|ebb|ebbdrain|ebbcheck": a flat
 * 19x19 stone platform at the player's feet level (air cleared above it)
 * with liquid rigs:
 *   water     one water source (spreads up to 7 blocks, no further)
 *   lava      one lava source (spreads up to 3 blocks, no further)
 *   source    two water sources with one free cell between them: the gap is
 *             filled by the flow and then becomes a source
 *   contact   water next to a lava source (becomes obsidian) and a lava
 *             source flowing toward a water source (becomes cobblestone)
 *   ebb       a water source and a lava source far apart, left to flow
 *   ebbdrain  removes the two ebb sources; the flowing cells must recede
 *   ebbcheck  counts the liquid cells left in the platform box
 */
static void cheat_flowtest(int test)
{
    int cx = px >> 16, cz = pz >> 16, fy = py >> 16;
    int R = 9;
    if (fy < 3 || fy + 4 >= WY) return;
    if (cx - R < 1) cx = R + 1;
    if (cx + R >= WX - 1) cx = WX - 2 - R;
    if (cz - R < 1) cz = R + 1;
    if (cz + R >= WZ - 1) cz = WZ - 2 - R;
    if (test == 5) {                /* remove the two ebb sources */
        int wx = cx + 2, wz = cz, lx = cx - 6, lz = cz + 4;
        set_block_raw(wx, fy, wz, WC_B_AIR); record_edit(wx, fy, wz, WC_B_AIR);
        set_block_raw(lx, fy, lz, WC_B_AIR); record_edit(lx, fy, lz, WC_B_AIR);
        flow_lvl[widx(wx, fy, wz)] = 0;
        flow_lvl[widx(lx, fy, lz)] = 0;
        rebuild_faces_around(wx, wz);
        rebuild_faces_around(lx, lz);
        light_update_at(wx, wz);
        light_update_at(lx, lz);
        serial_write("wincraft: flowtest ebbdrain ");
        serial_write_dec((uint64_t)wx); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)wz); serial_write(" ");
        serial_write_dec((uint64_t)lx); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)lz); serial_write("\n");
        view_valid = 0;
        compute_target();
        return;
    }
    if (test == 6) {                /* count the liquid cells left */
        int nw = 0, nl = 0;
        for (int y = fy; y <= fy + 4; y++)
            for (int z = cz - R; z <= cz + R; z++)
                for (int x = cx - R; x <= cx + R; x++) {
                    uint8_t qb = world[widx(x, y, z)];
                    if (qb == WC_B_WATER) nw++;
                    else if (qb == WC_B_LAVA) nl++;
                }
        serial_write("wincraft: flowtest ebbcheck water=");
        serial_write_dec((uint64_t)nw); serial_write(" lava=");
        serial_write_dec((uint64_t)nl); serial_write("\n");
        return;
    }
    for (int z = cz - R; z <= cz + R; z++)
        for (int x = cx - R; x <= cx + R; x++) {
            world[widx(x, fy - 1, z)] = WC_B_STONE;
            record_edit(x, fy - 1, z, WC_B_STONE);
            flow_lvl[widx(x, fy - 1, z)] = 0;
            for (int y = fy; y <= fy + 4; y++) {
                world[widx(x, y, z)] = WC_B_AIR;
                flow_lvl[widx(x, y, z)] = 0;
            }
        }
    /* a source placed by the test rig (recorded edit, level 0) */
    if (test == 0) {
        int x = cx + 2;
        world[widx(x, fy, cz)] = WC_B_WATER;
        record_edit(x, fy, cz, WC_B_WATER);
        serial_write("wincraft: flowtest water at ");
        serial_write_dec((uint64_t)x); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)cz); serial_write("\n");
    } else if (test == 1) {
        int x = cx + 2;
        world[widx(x, fy, cz)] = WC_B_LAVA;
        record_edit(x, fy, cz, WC_B_LAVA);
        serial_write("wincraft: flowtest lava at ");
        serial_write_dec((uint64_t)x); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)cz); serial_write("\n");
    } else if (test == 2) {
        world[widx(cx + 1, fy, cz)] = WC_B_WATER; record_edit(cx + 1, fy, cz, WC_B_WATER);
        world[widx(cx + 3, fy, cz)] = WC_B_WATER; record_edit(cx + 3, fy, cz, WC_B_WATER);
        serial_write("wincraft: flowtest source at ");
        serial_write_dec((uint64_t)(cx + 1)); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)cz); serial_write(",");
        serial_write_dec((uint64_t)(cx + 3)); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)cz); serial_write("\n");
    } else if (test == 3) {
        /* obsidian rig: water source at (cx+2, cz-4) next to lava source (cx+3, cz-4) */
        int ox = cx + 2, oz = cz - 4;
        world[widx(ox, fy, oz)] = WC_B_WATER; record_edit(ox, fy, oz, WC_B_WATER);
        world[widx(ox + 1, fy, oz)] = WC_B_LAVA; record_edit(ox + 1, fy, oz, WC_B_LAVA);
        /* cobblestone rig: lava source (cx-3, cz+4), gap (cx-2, cz+4), water (cx-1, cz+4) */
        int lx = cx - 3, lz = cz + 4;
        world[widx(lx, fy, lz)] = WC_B_LAVA; record_edit(lx, fy, lz, WC_B_LAVA);
        world[widx(lx + 2, fy, lz)] = WC_B_WATER; record_edit(lx + 2, fy, lz, WC_B_WATER);
        serial_write("wincraft: flowtest contact obsidian=");
        serial_write_dec((uint64_t)(ox + 1)); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)oz);
        serial_write(" cobble=");
        serial_write_dec((uint64_t)(lx + 1)); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)lz); serial_write("\n");
    } else if (test == 4) {
        /* ebb rig: water source at (cx+2, cz), lava source at (cx-6, cz+4); far enough apart never to touch */
        int wx = cx + 2, wz = cz, lx = cx - 6, lz = cz + 4;
        world[widx(wx, fy, wz)] = WC_B_WATER; record_edit(wx, fy, wz, WC_B_WATER);
        flow_lvl[widx(wx, fy, wz)] = 0;
        world[widx(lx, fy, lz)] = WC_B_LAVA; record_edit(lx, fy, lz, WC_B_LAVA);
        flow_lvl[widx(lx, fy, lz)] = 0;
        serial_write("wincraft: flowtest ebb water=");
        serial_write_dec((uint64_t)wx); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)wz); serial_write(" lava=");
        serial_write_dec((uint64_t)lx); serial_write(","); serial_write_dec((uint64_t)fy);
        serial_write(","); serial_write_dec((uint64_t)lz); serial_write("\n");
    }
    rebuild_all_faces();
    light_rebuild_all();
    flow_acc_w = flow_acc_l = 0;
    view_valid = 0;
    compute_target();
}

/* Cheat "/portaltest": builds an obsidian Nether portal frame (4x5, 2x3
 * interior) on a stone shelf in front of the player, at the player's feet
 * level: interior lower-left (ix, iy, iz), bottom frame target (ix, iy-1, iz),
 * axis x. Aim at the target with flint and steel to light it. */
static void cheat_portaltest(void)
{
    int fy = py >> 16;
    int cx = (px >> 16) + 5, cz = pz >> 16;
    if (fy < 3 || fy + 4 >= WY - 1) fy = 10;
    if (cx + 4 >= WX - 1) cx = WX - 8;
    if (cx - 3 < 1) cx = 4;
    if (cz < 2) cz = 2;
    if (cz >= WZ - 2) cz = WZ - 3;
    int ix = cx - 1, iy = fy, iz = cz;
    for (int z = iz - 1; z <= iz + 1; z++)
        for (int x = ix - 2; x <= ix + 3; x++) {
            set_block_raw(x, fy - 1, z, WC_B_STONE);
            record_edit(x, fy - 1, z, WC_B_STONE);
            flow_lvl[widx(x, fy - 1, z)] = 0;
            for (int y = fy; y <= fy + 4 && y < WY - 1; y++) {
                set_block_raw(x, y, z, WC_B_AIR);
                record_edit(x, y, z, WC_B_AIR);
                flow_lvl[widx(x, y, z)] = 0;
            }
        }
    for (int k = -1; k <= 2; k++)
        for (int q = 0; q < 2; q++) {
            int yy = q ? iy + 3 : iy - 1;
            set_block_raw(ix + k, yy, iz, WC_B_OBSIDIAN);
            record_edit(ix + k, yy, iz, WC_B_OBSIDIAN);
            flow_lvl[widx(ix + k, yy, iz)] = 0;
        }
    for (int dy = 0; dy < 3; dy++) {
        set_block_raw(ix - 1, iy + dy, iz, WC_B_OBSIDIAN);
        record_edit(ix - 1, iy + dy, iz, WC_B_OBSIDIAN);
        set_block_raw(ix + 2, iy + dy, iz, WC_B_OBSIDIAN);
        record_edit(ix + 2, iy + dy, iz, WC_B_OBSIDIAN);
        flow_lvl[widx(ix - 1, iy + dy, iz)] = 0;
        flow_lvl[widx(ix + 2, iy + dy, iz)] = 0;
    }
    rebuild_all_faces();
    light_rebuild_all();
    view_valid = 0;
    compute_target();
    serial_write("wincraft: portaltest frame ix=");
    serial_write_dec((uint64_t)ix); serial_write(" iy=");
    serial_write_dec((uint64_t)iy); serial_write(" iz=");
    serial_write_dec((uint64_t)iz); serial_write(" target=");
    serial_write_dec((uint64_t)ix); serial_write(",");
    serial_write_dec((uint64_t)(iy - 1)); serial_write(",");
    serial_write_dec((uint64_t)iz); serial_write("\n");
}

/* Cheat "/redstone": a redstone test rig built in front of the player on a
 * stone platform at feet level: a redstone torch, one cell to its right a
 * lever, then an iron door. The lever touches the torch and the door; the
 * torch does not touch the door. Initial state: lever off, torch lit, door
 * closed. Right-clicking the lever turns it on: the torch goes unlit and the
 * door opens; a second click restores everything. The rig is logged as
 * "wincraft: redstone rig torch=x,y,z lever=x,y,z door=x,y,z". */
static void cheat_redstone(void)
{
    int f = door_facing(yaw);
    /* real heading: forward = (sin yaw, -cos yaw), right = (cos yaw, sin yaw) */
    int sy = qsin(yaw), cy = qcos(yaw);
    int fx, fz;
    if ((sy < 0 ? -sy : sy) >= (cy < 0 ? -cy : cy)) {
        fx = sy >= 0 ? 1 : -1; fz = 0;
    } else {
        fx = 0; fz = cy >= 0 ? -1 : 1;
    }
    int rx = -fz, rz = fx;
    int fy = py >> 16;
    int bx = (px >> 16) + fx * 2, bz = (pz >> 16) + fz * 2;
    int lx = bx, lz = bz;                    /* lever straight ahead, easy to hit */
    int tx = bx - rx, tz = bz - rz;          /* torch to the left of the lever */
    int dx = bx + rx, dz = bz + rz;          /* iron door to the right of the lever */
    if (fy < 2 || fy + 1 >= WY - 1) return;
    if (tx < 1 || tx >= WX - 1 || lx < 1 || lx >= WX - 1 || dx < 1 || dx >= WX - 1) return;
    if (tz < 1 || tz >= WZ - 1 || lz < 1 || lz >= WZ - 1 || dz < 1 || dz >= WZ - 1) return;
    int cx3[3] = { tx, lx, dx }, cz3[3] = { tz, lz, dz };
    for (int i = 0; i < 3; i++) {
        int x = cx3[i], z = cz3[i];
        world[widx(x, fy - 1, z)] = WC_B_STONE;
        record_edit(x, fy - 1, z, WC_B_STONE);
        world[widx(x, fy, z)] = WC_B_AIR;
        record_edit(x, fy, z, WC_B_AIR);
        world[widx(x, fy + 1, z)] = WC_B_AIR;
        record_edit(x, fy + 1, z, WC_B_AIR);
        flow_lvl[widx(x, fy - 1, z)] = 0;
        flow_lvl[widx(x, fy, z)] = 0;
        flow_lvl[widx(x, fy + 1, z)] = 0;
    }
    world[widx(tx, fy, tz)] = WC_B_REDSTONE_TORCH;
    record_edit(tx, fy, tz, WC_B_REDSTONE_TORCH);
    world[widx(lx, fy, lz)] = WC_B_LEVER_OFF;
    record_edit(lx, fy, lz, WC_B_LEVER_OFF);
    door_dir[dx + dz * WX] = (uint8_t)f;
    world[widx(dx, fy, dz)] = WC_B_IRON_DOOR;
    record_edit(dx, fy, dz, WC_B_IRON_DOOR);
    world[widx(dx, fy + 1, dz)] = WC_B_IRON_DOOR_UP;
    record_edit(dx, fy + 1, dz, WC_B_IRON_DOOR_UP);
    rebuild_faces_around(tx, tz);
    rebuild_faces_around(lx, lz);
    rebuild_faces_around(dx, dz);
    light_update_at(tx, tz);
    light_update_at(lx, lz);
    light_update_at(dx, dz);
    serial_write("wincraft: redstone rig torch=");
    serial_write_dec((uint64_t)tx); serial_write(",");
    serial_write_dec((uint64_t)fy); serial_write(",");
    serial_write_dec((uint64_t)tz);
    serial_write(" lever=");
    serial_write_dec((uint64_t)lx); serial_write(",");
    serial_write_dec((uint64_t)fy); serial_write(",");
    serial_write_dec((uint64_t)lz);
    serial_write(" door=");
    serial_write_dec((uint64_t)dx); serial_write(",");
    serial_write_dec((uint64_t)fy); serial_write(",");
    serial_write_dec((uint64_t)dz);
    serial_write("\n");
    view_valid = 0;
    compute_target();
}

static void apply_cheat_line(const char *line)
{
    struct wc_cheat c;
    int rc = wc_cheat_parse_line(line, &c);
    if (rc == 1) { serial_write("wincraft: cheat unknown command\n"); return; }
    if (rc == 2) { serial_write("wincraft: cheat bad args\n"); return; }
    if (rc == 3) { serial_write("wincraft: cheat unknown item\n"); return; }
    switch (c.kind) {
    case WC_CHEAT_GIVE:
        wcui_inv_add(c.item, c.count);
        /* a given tool goes straight to the held hotbar slot (lot 0.1.810),
         * so a mining test can switch pickaxe with one /give */
        if (wcui_is_tool(c.item)) wcui_select_item_for_slot(c.item);
        serial_write("wincraft: cheat give ");
        serial_write_dec((uint64_t)c.item);
        serial_write(" ");
        serial_write_dec((uint64_t)c.count);
        serial_write("\n");
        break;
    case WC_CHEAT_TIME:
        /* the cheat parser works on a 24000-tick day: scale to DAY_CYCLE */
        day_time = (int)((int64_t)c.a * DAY_CYCLE / 24000);
        update_day(0);
        serial_write("wincraft: cheat time ");
        serial_write_dec((uint64_t)c.a);
        serial_write(" night=");
        serial_write_dec((uint64_t)(is_night_now ? 1 : 0));
        serial_write("\n");
        break;
    case WC_CHEAT_HEAL:
        health = 20; hunger = 20; hunger_timer = 0; regen_timer = 0; hurt_flash = 0; hurt_cool = 0;
        serial_write("wincraft: cheat heal health=20 hunger=20\n");
        break;
    case WC_CHEAT_TP:
        px = (fix)((c.a << 16) + FQ / 2);
        py = (fix)(c.b << 16);
        pz = (fix)((c.c << 16) + FQ / 2);
        stream_px = px; stream_pz = pz;     /* no motion from the jump */
        pvx = pvy = pvz = 0; fall_peak = py; on_ground = 0;
        view_valid = 0; compute_target();
        serial_write("wincraft: cheat tp ");
        serial_write_dec((uint64_t)c.a); serial_write(",");
        serial_write_dec((uint64_t)c.b); serial_write(",");
        serial_write_dec((uint64_t)c.c); serial_write("\n");
        break;
    case WC_CHEAT_SEED:
        if (c.a >= 0) {
            regen_world_seed((uint32_t)c.a);
            serial_write("wincraft: cheat seed set ");
            serial_write_dec((uint64_t)c.a);
            serial_write("\n");
        } else {
            serial_write("wincraft: cheat seed ");
            serial_write_dec((uint64_t)(world_seed & 0x7fffffff));
            serial_write("\n");
        }
        break;
    case WC_CHEAT_LIQUID:
        cheat_liquid(c.b, c.c, c.a);
        break;
    case WC_CHEAT_DIGEST:
        cheat_digest(c.a, c.b);
        break;
    case WC_CHEAT_FLOWTEST:
        cheat_flowtest(c.a);
        break;
    case WC_CHEAT_PORTALTEST:
        cheat_portaltest();
        break;
    case WC_CHEAT_GOD:
        cheat_god = !cheat_god;
        serial_write(cheat_god ? "wincraft: cheat god on\n" : "wincraft: cheat god off\n");
        break;
    case WC_CHEAT_FLY:
        cheat_fly = !cheat_fly;
        serial_write(cheat_fly ? "wincraft: cheat fly on\n" : "wincraft: cheat fly off\n");
        break;
    case WC_CHEAT_GAMEMODE:
        cheat_mode = c.a;
        cheat_god = cheat_fly = c.a ? 1 : 0;
        serial_write(cheat_mode ? "wincraft: cheat gamemode creative\n" : "wincraft: cheat gamemode survival\n");
        break;
    case WC_CHEAT_MOB:
        /* a mob right in front of the player, facing the camera */
        spawn_mob_dir(c.item, c.count, yaw);
        serial_write("wincraft: cheat mob ");
        serial_write(mob_name(c.item));
        serial_write(" dist=");
        serial_write_dec((uint64_t)c.count);
        serial_write("\n");
        break;
    case WC_CHEAT_AA:
        aa_mode = c.a;
        aa_ssaa = c.a != 1;
        aa_ssf = c.a == 3 ? 3 : 2;
        aa_probe = 0; aa_slow = 0; aa_half = 0;
        serial_write("wincraft: cheat aa ");
        serial_write(c.a == 0 ? "auto\n" : c.a == 1 ? "fxaa\n" : c.a == 3 ? "ssaa3\n" : "ssaa\n");
        aa_log(aa_ssaa);
        tex_log(aa_ssaa);
        render_log();
        view_valid = 0;
        break;
    case WC_CHEAT_WEATHER:
        weather_auto = 0;
        weather_rain = c.a;
        update_day(0);
        serial_write("wincraft: cheat weather ");
        serial_write(c.a ? "rain\n" : "clear\n");
        break;
    case WC_CHEAT_KILL:
        health = 0; hurt_flash = 0;
        g_state = WC_SC_DEAD; wcui_set_screen(WC_SC_DEAD);
        wincraft_log("player died");
        serial_write("wincraft: cheat kill\n");
        break;
    case WC_CHEAT_REDSTONE:
        cheat_redstone();
        serial_write("wincraft: cheat redstone\n");
        break;
    case WC_CHEAT_HOLD:
        /* give an item and put it in the held hotbar slot (test helper) */
        wcui_inv_add(c.item, c.count);
        wcui_select_item_for_slot(c.item);
        serial_write("wincraft: cheat hold ");
        serial_write_dec((uint64_t)c.item);
        serial_write(" ");
        serial_write_dec((uint64_t)c.count);
        serial_write("\n");
        break;
    case WC_CHEAT_ARMOR: {
        /* test helper: wear a full armor set (0 off, 1 leather, 2 iron, 3 diamond) */
        int pts = wcui_armor_equip_set(c.a);
        serial_write("wincraft: cheat armor tier=");
        serial_write_dec((uint64_t)c.a);
        serial_write(" points=");
        serial_write_dec((uint64_t)pts);
        serial_write("\n");
        break;
    }
    case WC_CHEAT_XP: {
        wcui_xp_add_levels(c.a);
        serial_write("wincraft: cheat xp level=");
        serial_write_dec((uint64_t)wcui_xp_level());
        serial_write("\n");
        break;
    }
    case WC_CHEAT_ENCHANTTEST: {
        /* test helper: 8 lapis, 20 experience levels and an enchanting table
         * two blocks ahead on a stone floor */
        wcui_inv_add(WC_I_LAPIS, 8);
        wcui_xp_spend_levels(wcui_xp_level());   /* reset to level 0 */
        wcui_xp_add_levels(20);
        int sy2 = qsin(yaw), cy2 = qcos(yaw);
        int fx2, fz2;
        if ((sy2 < 0 ? -sy2 : sy2) >= (cy2 < 0 ? -cy2 : cy2)) { fx2 = sy2 >= 0 ? 1 : -1; fz2 = 0; }
        else { fx2 = 0; fz2 = cy2 >= 0 ? -1 : 1; }
        int fy2 = py >> 16;
        int bx2 = (px >> 16) + fx2 * 2, bz2 = (pz >> 16) + fz2 * 2;
        if (fy2 >= 2 && fy2 + 1 < WY - 1 && bx2 > 0 && bx2 < WX - 1 && bz2 > 0 && bz2 < WZ - 1) {
            world[widx(bx2, fy2 - 1, bz2)] = WC_B_STONE;
            record_edit(bx2, fy2 - 1, bz2, WC_B_STONE);
            world[widx(bx2, fy2, bz2)] = WC_B_ENCHANTING_TABLE;
            record_edit(bx2, fy2, bz2, WC_B_ENCHANTING_TABLE);
            world[widx(bx2, fy2 + 1, bz2)] = WC_B_AIR;
            record_edit(bx2, fy2 + 1, bz2, WC_B_AIR);
            rebuild_faces_around(bx2, bz2);
            light_update_at(bx2, bz2);
            serial_write("wincraft: cheat enchanttest table=");
            serial_write_dec((uint64_t)bx2); serial_write(",");
            serial_write_dec((uint64_t)fy2); serial_write(",");
            serial_write_dec((uint64_t)bz2);
            serial_write(" xp=20 lapis=8\n");
            view_valid = 0;
            compute_target();
        } else serial_write("wincraft: cheat bad args\n");
        break;
    }
    case WC_CHEAT_BREWTEST: {
        /* test helper (lot 0.1.944): brewing stand two blocks ahead on a
         * stone floor, a water block one block ahead, glass bottles and the
         * potion ingredients in the inventory */
        wcui_inv_add(WC_I_GLASS_BOTTLE, 3);
        wcui_inv_add(WC_I_BLAZE_POWDER, 12);
        wcui_inv_add(WC_I_NETHER_WART, 4);
        int sy2 = qsin(yaw), cy2 = qcos(yaw);
        int fx2, fz2;
        if ((sy2 < 0 ? -sy2 : sy2) >= (cy2 < 0 ? -cy2 : cy2)) { fx2 = sy2 >= 0 ? 1 : -1; fz2 = 0; }
        else { fx2 = 0; fz2 = cy2 >= 0 ? -1 : 1; }
        int fy2 = py >> 16;
        int bx1 = (px >> 16) + fx2, bz1 = (pz >> 16) + fz2;
        int bx2 = (px >> 16) + fx2 * 2, bz2 = (pz >> 16) + fz2 * 2;
        if (fy2 >= 2 && fy2 + 1 < WY - 1 && bx2 > 0 && bx2 < WX - 1 && bz2 > 0 && bz2 < WZ - 1) {
            world[widx(bx1, fy2 - 1, bz1)] = WC_B_STONE;
            record_edit(bx1, fy2 - 1, bz1, WC_B_STONE);
            world[widx(bx1, fy2, bz1)] = WC_B_WATER;
            record_edit(bx1, fy2, bz1, WC_B_WATER);
            world[widx(bx1, fy2 + 1, bz1)] = WC_B_AIR;
            record_edit(bx1, fy2 + 1, bz1, WC_B_AIR);
            world[widx(bx2, fy2 - 1, bz2)] = WC_B_STONE;
            record_edit(bx2, fy2 - 1, bz2, WC_B_STONE);
            world[widx(bx2, fy2, bz2)] = WC_B_BREWING_STAND;
            record_edit(bx2, fy2, bz2, WC_B_BREWING_STAND);
            world[widx(bx2, fy2 + 1, bz2)] = WC_B_AIR;
            record_edit(bx2, fy2 + 1, bz2, WC_B_AIR);
            rebuild_faces_around(bx1, bz1);
            rebuild_faces_around(bx2, bz2);
            light_update_at(bx1, bz1);
            light_update_at(bx2, bz2);
            serial_write("wincraft: cheat brewtest stand=");
            serial_write_dec((uint64_t)bx2); serial_write(",");
            serial_write_dec((uint64_t)fy2); serial_write(",");
            serial_write_dec((uint64_t)bz2);
            serial_write(" water=");
            serial_write_dec((uint64_t)bx1); serial_write(",");
            serial_write_dec((uint64_t)fy2); serial_write(",");
            serial_write_dec((uint64_t)bz1);
            serial_write(" blaze=12\n");
            view_valid = 0;
            compute_target();
        } else serial_write("wincraft: cheat bad args\n");
        break;
    }
    case WC_CHEAT_ARENA: {
        /* test helper: flat 15x15 stone arena around the player, air cleared
         * above, so the mob/melee/enchanting checks never depend on the
         * random world terrain */
        int ax2 = px >> 16, az2 = pz >> 16, ay2 = py >> 16;
        int R2 = 7;
        if (ay2 >= 2 && ay2 + 6 < WY) {
            if (ax2 < R2 + 1) ax2 = R2 + 1;
            if (ax2 > WX - 2 - R2) ax2 = WX - 2 - R2;
            if (az2 < R2 + 1) az2 = R2 + 1;
            if (az2 > WZ - 2 - R2) az2 = WZ - 2 - R2;
            for (int z2 = az2 - R2; z2 <= az2 + R2; z2++)
                for (int x2 = ax2 - R2; x2 <= ax2 + R2; x2++) {
                    world[widx(x2, ay2 - 1, z2)] = WC_B_STONE;
                    record_edit(x2, ay2 - 1, z2, WC_B_STONE);
                    flow_lvl[widx(x2, ay2 - 1, z2)] = 0;
                    for (int y2 = ay2; y2 <= ay2 + 5; y2++) {
                        world[widx(x2, y2, z2)] = WC_B_AIR;
                        record_edit(x2, y2, z2, WC_B_AIR);
                        flow_lvl[widx(x2, y2, z2)] = 0;
                    }
                    rebuild_faces_around(x2, z2);
                    light_update_at(x2, z2);
                }
            px = (fix)ax2 << 16; pz = (fix)az2 << 16; py = (fix)ay2 << 16;
            pvx = pvy = pvz = 0; on_ground = 1;
            serial_write("wincraft: cheat arena x=");
            serial_write_dec((uint64_t)ax2); serial_write(" y=");
            serial_write_dec((uint64_t)ay2); serial_write(" z=");
            serial_write_dec((uint64_t)az2); serial_write(" r=7\n");
            view_valid = 0;
            compute_target();
        } else serial_write("wincraft: cheat bad args\n");
        break;
    }
    case WC_CHEAT_CHESTTEST: {
        /* lot 0.1.951: a village chest (with loot) two blocks in front of the
         * player, on the ground, for the chest test and its capture */
        int cdx = fmul(qsin(yaw), 2 << 16) >> 16;
        int cdz = -(fmul(qcos(yaw), 2 << 16) >> 16);
        int cx3 = (px >> 16) + cdx, cz3 = (pz >> 16) + cdz, cy3 = -1;
        int py3 = py >> 16;
        if (cx3 >= 1 && cx3 < WX - 1 && cz3 >= 1 && cz3 < WZ - 2) {
            for (int d = 0; d <= 8 && cy3 < 0; d++) {
                for (int k = 0; k < 2 && cy3 < 0; k++) {
                    int yy = k ? py3 - d : py3 + d;
                    if (d == 0 && k) break;
                    if (yy < 1 || yy >= WY - 2) continue;
                    if (bdef[get_block(cx3, yy - 1, cz3)].solid &&
                        get_block(cx3, yy, cz3) != WC_B_WATER && get_block(cx3, yy, cz3) != WC_B_LAVA &&
                        bdef[get_block(cx3, yy, cz3)].solid == 0) cy3 = yy;
                }
            }
        }
        if (cy3 < 0) { serial_write("wincraft: cheat bad args\n"); break; }
        if (get_block(cx3, cy3, cz3) != WC_B_AIR) set_block_raw(cx3, cy3, cz3, WC_B_AIR);
        if (get_block(cx3, cy3 + 1, cz3) != WC_B_AIR) set_block_raw(cx3, cy3 + 1, cz3, WC_B_AIR);
        set_block_raw(cx3, cy3, cz3, WC_B_CHEST);
        record_edit(cx3, cy3, cz3, WC_B_CHEST);
        rebuild_faces_around(cx3, cz3);
        light_update_at(cx3, cz3);
        int rx = org_x + cx3, rz = org_z + cz3;
        int dup = 0;
        for (int i = 0; i < vchest_n; i++)
            if (vchests[i].ax == rx && vchests[i].ay == cy3 && vchests[i].az == rz) dup = 1;
        if (!dup && vchest_n < 64) {
            vchests[vchest_n].ax = rx; vchests[vchest_n].ay = cy3; vchests[vchest_n].az = rz;
            vchest_n++;
        }
        serial_write("wincraft: cheat chesttest x="); serial_write_int(cx3);
        serial_write(" y="); serial_write_int(cy3);
        serial_write(" z="); serial_write_int(cz3);
        serial_write("\n");
        view_valid = 0;
        compute_target();
        break;
    }
    case WC_CHEAT_WEAPONTEST: {
        /* lot 0.1.952: a mob two blocks ahead with its weapon forced:
         * zombie iron sword, skeleton bow, creeper none (tests) */
        int w = 0;
        if (c.item == 1) w = WC_I_IRON_SWORD;
        else if (c.item == 2) w = WC_I_BOW;
        forced_weapon = w;
        spawn_mob_dir(c.item, 2, yaw);
        forced_weapon = -1;
        serial_write("wincraft: cheat weapontest ");
        serial_write(mob_name(c.item));
        serial_write(" weapon=");
        serial_write(mob_weapon_name(w));
        serial_write("\n");
        break;
    }
    case WC_CHEAT_ARMORTEST: {
        /* lot 0.1.958: a zombie or skeleton two blocks ahead with a full
         * forced armor set (1 leather, 2 iron, 3 diamond) (tests) */
        forced_armor = c.a;
        spawn_mob_dir(c.item, 2, yaw);
        forced_armor = -1;
        serial_write("wincraft: cheat armortest ");
        serial_write(mob_name(c.item));
        serial_write(" tier=");
        serial_write_dec((uint64_t)c.a);
        serial_write("\n");
        break;
    }
    case WC_CHEAT_CLEARMOBS:
        /* lot 0.1.958: remove every living mob so a test starts from an
         * empty arena (test isolation) */
        for (int i = 0; i < MAX_MOBS; i++) mobs[i].alive = 0;
        serial_write("wincraft: cheat clearmobs\n");
        break;
    case WC_CHEAT_HURTMOB: {
        /* lot 0.1.958: damage the nearest living mob through damage_mob so
         * the armor reduction, breakage and death drops are exercised by
         * the tests without relying on mouse aim on a slow VM */
        int best = -1;
        fix bd = 0;
        for (int i = 0; i < MAX_MOBS; i++) {
            if (!mobs[i].alive) continue;
            fix ddx = mobs[i].x - px, ddz = mobs[i].z - pz;
            fix d = (fix)isqrt64((uint64_t)((int64_t)ddx * ddx + (int64_t)ddz * ddz));
            if (best < 0 || d < bd) { best = i; bd = d; }
        }
        if (best >= 0) {
            serial_write("wincraft: cheat hurtmob ");
            serial_write(mob_name(mobs[best].type));
            serial_write("\n");
            damage_mob(best, c.a);
        } else serial_write("wincraft: cheat hurtmob none\n");
        break;
    }
    case WC_CHEAT_HELP:
        serial_write("wincraft: cheat help give|time|heal|tp|seed|liquid|god|fly|gamemode|mob|aa|kill|clearmobs|hurtmob|weather|redstone|digest|flowtest|portaltest|armor|xp|enchanttest|arena|brewtest|chesttest|weapontest|armortest\n");
        break;
    default:
        break;
    }
}

static void cheat_key(int ch)
{
    if (ch == '\n' || ch == '\r') {
        cheat_buf[cheat_len] = 0;
        cheat_open = 0;
        serial_write("wincraft: cheat cmd ");
        serial_write(cheat_buf);
        serial_write("\n");
        apply_cheat_line(cheat_buf);
        cheat_len = 0;
        need_recenter = 1;
    } else if (ch == 27) {
        cheat_open = 0; cheat_len = 0; need_recenter = 1;
        serial_write("wincraft: cheat cancel\n");
    } else if (ch == 8 || ch == 127) {
        if (cheat_len > 0) cheat_len--;
    } else if (ch >= 32 && ch < 127 && cheat_len < (int)sizeof(cheat_buf) - 1) {
        cheat_buf[cheat_len++] = (char)ch;
    }
}

/* Arrow keys arrive from keyboard.c as the three bytes ESC [ A (up), B (down),
 * C (right), D (left). In a container screen the ESC is held for a few ticks
 * to see whether a sequence follows; a lone Escape closes the screen. Up and
 * Left move the slot cursor to the previous slot, Down and Right to the next. */
static int wc_csi, wc_csi_tick;

static void container_close(void)
{
    if (g_state == WC_SC_CHEST) { chest_save_current(); chest_cur = -1; }
    if (g_state == WC_SC_CHEST) sfx(SFX_CHEST_CLOSE);
    wcui_close_screen();       /* a stack on the mouse goes back */
    pointer_capture();
    g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
    wc_csi = 0;
    wincraft_log("inventory closed");
}

void wincraft_key(int ch)
{
    if (!active) return;
    if (cheat_open) { cheat_key(ch); return; }
    if (g_state == WC_SC_PLAY) {
        if (ch == 'e' || ch == 'E') {
            wc_csi = 0;
            g_state = WC_SC_INV; wcui_set_screen(WC_SC_INV);
            wincraft_log("inventory opened");
        } else if (ch == 27) {
            pointer_release();                 /* Esc frees the pointer, then pauses */
            g_state = WC_SC_PAUSE; wcui_set_screen(WC_SC_PAUSE);
            wincraft_log("pause");
        } else if (ch == 'g' || ch == 'G') {
            creative = !creative;
            fly_was_up = 0;
            fall_peak = py;
            wincraft_log(creative ? "gamemode creative" : "gamemode survival");
        } else if (ch == 'c' || ch == 'C') {
            /* camera: first person -> third person behind -> third person
             * facing the player -> first person (Minecraft F5 cycle) */
            cam_mode = (cam_mode + 1) % 3;
            serial_write("wincraft: camera ");
            serial_write(cam_mode == 0 ? "first\n" : cam_mode == 1 ? "third\n" : "front\n");
        } else if (ch >= '1' && ch <= '9') {
            wcui_select_slot(ch - '1');
        } else if (ch == 'q' || ch == 'Q') {
            drop_selected();
        } else if (ch == 'v' || ch == 'V') {
            /* V: log the current view (position, yaw, pitch) for the harness */
            log_view("wincraft: view");
        } else if (ch == '/' || ch == 't' || ch == 'T') {
            cheat_open = 1; cheat_len = 0; cheat_buf[0] = 0;
            if (ch == '/') cheat_buf[cheat_len++] = '/';
            serial_write("wincraft: cheat open\n");
        }
        return;
    }
    if (g_state == WC_SC_TRADE) {
        if (ch == 'e' || ch == 'E' || ch == 27) {
            container_close();
            serial_write("wincraft: villager trade closed\n");
            return;
        }
        int r = wcui_trade_key(ch);
        if (r) log_trade_result(r);
        return;
    }
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST || g_state == WC_SC_FURNACE || g_state == WC_SC_ENCHANT) {
        if (wc_csi == 2) {                 /* final byte of ESC [ x */
            wc_csi = 0;
            if (ch == 'A' || ch == 'D') { if (wcui_key('w')) sfx(SFX_CRAFT); return; }
            if (ch == 'B' || ch == 'C') { if (wcui_key('s')) sfx(SFX_CRAFT); return; }
            return;                        /* another CSI key: swallowed */
        }
        if (ch == 27) { wc_csi = 1; wc_csi_tick = (int)timer_ticks(); return; }
        if (wc_csi == 1) {
            wc_csi = 0;
            if (ch == '[') { wc_csi = 2; wc_csi_tick = (int)timer_ticks(); return; }
            container_close();             /* a real Escape, then the next key */
            return;
        }
        if (ch == 'e' || ch == 'E') container_close();
        else if (wcui_key(ch)) sfx(SFX_CRAFT);
        return;
    }
    if (g_state == WC_SC_PAUSE) {
        if (ch == 27) { pointer_capture(); g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY); wincraft_log("resume"); }
        return;
    }
    if (g_state == WC_SC_OPTIONS) {
        if (ch == 27) { g_state = g_prev_screen; wcui_set_screen(g_prev_screen); save_options(); }
        return;
    }
    if (g_state == WC_SC_TITLE) {
        if (ch == '\n') wincraft_click(0, 0, 1, 0, 0, 1, 1);
    }
    if (g_state == WC_SC_WORLDS) {
        /* new-world form: the focused field (name or seed) takes printable
         * characters, backspace deletes, Enter creates, Escape goes back */
        char *buf = world_edit_focus ? world_edit_seed : world_edit;
        int cap = world_edit_focus ? 12 : 20;
        int len = wc_str_len(buf);
        if (ch == '\t') {
            world_edit_focus = !world_edit_focus;
        } else if (ch == '\n' || ch == '\r') {
            worlds_create_from_edit();
        } else if (ch == 27) {
            g_state = WC_SC_TITLE; wcui_set_screen(WC_SC_TITLE);
            start_panorama();
            wincraft_log("title");
        } else if (ch == 8 || ch == 127) {
            if (len > 0) buf[len - 1] = 0;
        } else if (ch >= 32 && ch < 127 && len < cap) {
            buf[len] = (char)ch; buf[len + 1] = 0;
        }
    }
}

/* Create the world named in world_edit under WORLDS_DIR (unique file name),
 * start it and save it at once so it shows in the list and its name is on
 * disk. */
static void worlds_create_from_edit(void)
{
    char slug[24]; int si = 0;
    for (int i = 0; world_edit[i] && si < 16; i++) {
        char c = world_edit[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') slug[si++] = c;
        else if (si > 0 && slug[si - 1] != '_') slug[si++] = '_';
    }
    slug[si] = 0;
    if (si == 0) { wc_str_copy(slug, 24, "monde"); si = wc_str_len(slug); }
    char path[96]; char probe[4];
    for (int k = 1; k < 10; k++) {
        int n = 0; const char *p = WORLDS_DIR "/";
        while (*p) path[n++] = *p++;
        for (int i = 0; i < si && n < 80; i++) path[n++] = slug[i];
        if (k > 1) { path[n++] = '-'; path[n++] = (char)('0' + k); }
        path[n++] = '.'; path[n++] = 'w'; path[n++] = 'c'; path[n++] = 'd'; path[n] = 0;
        if (state_load(path, probe, 4) <= 0) break;
    }
    wc_str_copy(cur_world_path, 96, path);
    wc_str_copy(cur_world_name, 24, world_edit[0] ? world_edit : "Monde");
    uint32_t sd = 0;
    pending_seed_set = parse_seed_text(world_edit_seed, &sd);
    pending_seed = sd;
    serial_write("wincraft: world create name=");
    serial_write(cur_world_name);
    serial_write(" path=");
    serial_write(cur_world_path);
    if (pending_seed_set) {
        serial_write(" seed=");
        serial_write_dec((uint64_t)(sd & 0x7fffffffu));
        serial_write(" seedtext=");
        serial_write(world_edit_seed);
    }
    serial_write("\n");
    start_solo();
    save_world();
    worlds_dirty = 1;
}

static void worlds_load_index(int i)
{
    refresh_worlds();
    if (i < 0 || i >= wlist_n) return;
    wc_str_copy(cur_world_path, 96, wlist_path[i]);
    wc_str_copy(cur_world_name, 24, wlist_name[i]);
    serial_write("wincraft: world load name=");
    serial_write(cur_world_name);
    serial_write(" path=");
    serial_write(cur_world_path);
    serial_write("\n");
    start_solo();
}

static void worlds_delete_index(int i)
{
    refresh_worlds();
    if (i < 0 || i >= wlist_n) return;
    serial_write("wincraft: world delete name=");
    serial_write(wlist_name[i]);
    serial_write(" path=");
    serial_write(wlist_path[i]);
    serial_write("\n");
    state_remove(wlist_path[i]);
    worlds_dirty = 1;
}

void wincraft_click(int mx, int my, int button, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    wcui_set_mouse(mx - wx, my - wy);
    if (g_state == WC_SC_TRADE) {
        int r = wcui_trade_click(mx - wx, my - wy, button, 0, 0, ww, wh);
        if (r) log_trade_result(r);
        return;
    }
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST ||
        g_state == WC_SC_FURNACE || g_state == WC_SC_ENCHANT) {
        int act = wcui_container_click(mx - wx, my - wy, button, 0, 0, ww, wh);
        if (act == WC_ACT_CRAFT_RECIPE) { sfx(SFX_CRAFT); view_valid = view_valid; }
        else if (act == WC_ACT_ENCHANT) sfx(SFX_CRAFT);
        return;
    }
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS || g_state == WC_SC_PAUSE ||
        g_state == WC_SC_DEAD || g_state == WC_SC_WORLDS) {
        int prev = g_state;
        int act = wcui_click(mx - wx, my - wy, button, 0, 0, ww, wh);
        int arg = wcui_action_arg();
        switch (act) {
        case WC_ACT_TITLE_SOLO:
            sfx(SFX_CLICK);
            start_solo();
            break;
        case WC_ACT_TITLE_WORLDS:
            g_state = WC_SC_WORLDS; wcui_set_screen(WC_SC_WORLDS);
            worlds_dirty = 1;
            wincraft_log("worlds opened");
            serial_write("wincraft: worlds list count=");
            serial_write_dec((uint64_t)wc_world_count());
            serial_write("\n");
            break;
        case WC_ACT_WORLDS_CREATE:
            sfx(SFX_CLICK);
            worlds_create_from_edit();
            break;
        case WC_ACT_WORLDS_LOAD:
            sfx(SFX_CLICK);
            worlds_load_index(arg);
            break;
        case WC_ACT_WORLDS_DELETE:
            worlds_delete_index(arg);
            serial_write("wincraft: worlds list count=");
            serial_write_dec((uint64_t)wc_world_count());
            serial_write("\n");
            break;
        case WC_ACT_WORLDS_BACK:
            g_state = WC_SC_TITLE; wcui_set_screen(WC_SC_TITLE);
            start_panorama();
            wincraft_log("title");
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
            pointer_capture();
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
        case WC_ACT_DEAD_RESPAWN: {
            /* Minecraft rule: the inventory (36 slots and the crafting grid,
             * cursor stack) is lost on death; chest and furnace keep theirs */
            int lost = wcui_inv_total();
            wcui_inv_clear();
            respawn_player();
            pointer_capture();
            g_state = WC_SC_PLAY; need_recenter = 1; wcui_set_screen(WC_SC_PLAY);
            serial_write("wincraft: inventory lost count=");
            serial_write_dec((uint64_t)lost);
            serial_write("\n");
            wincraft_log("respawn");
            log_view("wincraft: respawn view");
            break;
        }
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
        if (!pointer_locked) {
            /* the first click in the 3D view captures the pointer and does
             * nothing else (no attack, no placed block, no food eaten) */
            compute_target();
            pointer_swallow_left = 1;
            pointer_capture();
            return;
        }
        if (button == 2) {
            /* right click: target a mob? no; interact / eat / place */
            key_place_or_use();
        } else if (button == 1) {
            compute_target();
            if (mob_target_valid) {
                int dmg = wcui_attack_damage();
                /* lot 0.1.944: strength potion adds 3 attack damage */
                if (fx_strength > 0) {
                    dmg += 3;
                    serial_write("wincraft: strength bonus +3\n");
                }
                /* lot 0.1.883: jumping critical hit (x1.5) and knockback of
                 * the hit mob away from the player */
                int crit = (!on_ground && pvy < 0);
                if (crit) dmg = dmg * 3 / 2;
                struct mob *km = &mobs[mob_target];
                serial_write(crit ? "wincraft: crit " : "wincraft: hit ");
                serial_write(mob_name(km->type));
                serial_write(" dmg=");
                serial_write_dec((uint64_t)dmg);
                serial_write("\n");
                fix kdx = km->x - px, kdz = km->z - pz;
                fix klen = (fix)isqrt64((uint64_t)((int64_t)kdx * kdx + (int64_t)kdz * kdz));
                /* lot 0.1.893: Knockback adds 3 blocks/s per level */
                int kbs = 7 + 3 * wcui_selected_ench(WC_ENCH_KNOCKBACK);
                if (klen > 0) {
                    km->kvx = fdiv(fmul(kdx, kbs * FQ), klen);
                    km->kvz = fdiv(fmul(kdz, kbs * FQ), klen);
                    km->kb = 8;
                    serial_write("wincraft: mob knockback ");
                    serial_write(mob_name(km->type));
                    serial_write(" vx=");
                    serial_write_dec((uint64_t)(km->kvx >> 16));
                    serial_write(" vz=");
                    serial_write_dec((uint64_t)(km->kvz >> 16));
                    serial_write("\n");
                }
                damage_mob(mob_target, dmg);
                if (!creative) wcui_tool_use();
            }
            /* blocks are broken by holding the button: see update_mining() */
        }
    }
}

/* ---- infinite world: sliding the window -------------------------------- */
/* The window slides by SHIFT blocks when the player comes within 40 blocks
 * of an edge (beyond the largest render distance, 48, the far edge stays
 * hidden by the fog while the 16 new columns are prepared). The strip that
 * will enter is generated one column line per frame into the far columns
 * the slide will drop: those are 57+ blocks behind the player, out of
 * sight. At the slide the prepared strip is copied to the new edge: a
 * memmove plus the face and light rebuild of the new strip. If the player
 * turns round before the preparation is complete, the slide generates the
 * strip at once from the seed instead. */
static uint8_t wstrip[SHIFT * WY * WZ];      /* prepared strip, 128 KiB */
static uint16_t wstrip_biome[SHIFT * WX];
static int prep_dir, prep_cols, prep_ready, window_slides;

static void prep_reset(void) { prep_dir = 0; prep_cols = 0; prep_ready = 0; stream_px = px; stream_pz = pz; }

/* strip index: a = position across the strip (0..SHIFT-1) */
static inline int sidx_x(int a, int y, int z) { return (y * WZ + z) * SHIFT + a; }
static inline int sidx_z(int x, int y, int a) { return (y * SHIFT + a) * WX + x; }

/* Generate one column line of the future strip in the dropped columns. The
 * generator origin is the absolute origin of the strip's future place. */
static void prep_slice(void)
{
    /* one pass per column line of the strip: once the 16 lines are ready the
     * prepared strip waits for the slide. Calling gen_box again would write
     * past the dropped columns and overwrite the live world. */
    if (prep_cols >= SHIFT) { prep_ready = 1; return; }
    int a = prep_cols, b = a + 1;
    if (prep_dir == 1) {            /* moving +x: dropped columns local [0,SHIFT) */
        gen_ox = org_x + WX; gen_oz = org_z;
        gen_box(a, b, 0, WZ, world_seed, 0);
    } else if (prep_dir == -1) {    /* moving -x: dropped columns local [WX-SHIFT,WX) */
        gen_ox = org_x - WX; gen_oz = org_z;
        gen_box(WX - SHIFT + a, WX - SHIFT + b, 0, WZ, world_seed, 0);
    } else if (prep_dir == 2) {     /* moving +z: dropped rows local [0,SHIFT) */
        gen_ox = org_x; gen_oz = org_z + WZ;
        gen_box(0, WX, a, b, world_seed, 0);
    } else {                        /* moving -z: dropped rows local [WZ-SHIFT,WZ) */
        gen_ox = org_x; gen_oz = org_z - WZ;
        gen_box(0, WX, WZ - SHIFT + a, WZ - SHIFT + b, world_seed, 0);
    }
    gen_ox = org_x; gen_oz = org_z;
    prep_cols++;
    if (prep_cols >= SHIFT) prep_ready = 1;
}

/* Copy the prepared strip out of the dropped zone before the memmove. */
static void strip_save(void)
{
    if (prep_dir == 1 || prep_dir == -1) {
        int base = prep_dir == 1 ? 0 : WX - SHIFT;
        for (int a = 0; a < SHIFT; a++)
            for (int z = 0; z < WZ; z++) {
                wstrip_biome[z * SHIFT + a] = biome_map[z * WX + base + a];
                for (int y = 0; y < WY; y++)
                    wstrip[sidx_x(a, y, z)] = world[widx(base + a, y, z)];
            }
    } else {
        int base = prep_dir == 2 ? 0 : WZ - SHIFT;
        for (int a = 0; a < SHIFT; a++)
            for (int x = 0; x < WX; x++) {
                wstrip_biome[a * WX + x] = biome_map[(base + a) * WX + x];
                for (int y = 0; y < WY; y++)
                    wstrip[sidx_z(x, y, a)] = world[widx(x, y, base + a)];
            }
    }
}

/* Move the per-chunk face lists with the blocks: the slide is a whole
 * number of chunks, so every list keeps its local coordinates and only its
 * chunk index changes; the chunks of the new strip are filled again after.
 * The lists of the dropped chunk line are overwritten. */
static void chunk_lists_move(int dx, int dz)
{
    if (dx) {
        int d = (dx > 0 ? dx : -dx) / CH, keep = NCX - d;
        for (int cz = 0; cz < NCZ; cz++) {
            int b = cz * NCX;
            int dst = dx > 0 ? b : b + d, src = dx > 0 ? b + d : b;
            memmove(&chunk_faces[dst][0], &chunk_faces[src][0],
                    (size_t)keep * FACES_PER_CHUNK * sizeof(uint32_t));
            memmove(&chunk_tfaces[dst][0], &chunk_tfaces[src][0],
                    (size_t)keep * TFACES_PER_CHUNK * sizeof(uint32_t));
            memmove(&chunk_torch[dst][0], &chunk_torch[src][0],
                    (size_t)keep * TORCH_PER_CHUNK * sizeof(uint16_t));
            memmove(&chunk_door[dst][0], &chunk_door[src][0],
                    (size_t)keep * DOOR_PER_CHUNK * sizeof(uint16_t));
            memmove(&chunk_nfaces[dst], &chunk_nfaces[src], (size_t)keep * sizeof(uint16_t));
            memmove(&chunk_ntfaces[dst], &chunk_ntfaces[src], (size_t)keep * sizeof(uint16_t));
            memmove(&chunk_ntorch[dst], &chunk_ntorch[src], (size_t)keep);
            memmove(&chunk_ndoor[dst], &chunk_ndoor[src], (size_t)keep);
            memmove(&chunk_ymin[dst], &chunk_ymin[src], (size_t)keep);
            memmove(&chunk_ymax[dst], &chunk_ymax[src], (size_t)keep);
        }
    } else {
        int d = (dz > 0 ? dz : -dz) / CH, keep = NCZ - d;
        int dst = dz > 0 ? 0 : d * NCX, src = dz > 0 ? d * NCX : 0;
        memmove(&chunk_faces[dst][0], &chunk_faces[src][0],
                (size_t)keep * NCX * FACES_PER_CHUNK * sizeof(uint32_t));
        memmove(&chunk_tfaces[dst][0], &chunk_tfaces[src][0],
                (size_t)keep * NCX * TFACES_PER_CHUNK * sizeof(uint32_t));
        memmove(&chunk_torch[dst][0], &chunk_torch[src][0],
                (size_t)keep * NCX * TORCH_PER_CHUNK * sizeof(uint16_t));
        memmove(&chunk_door[dst][0], &chunk_door[src][0],
                (size_t)keep * NCX * DOOR_PER_CHUNK * sizeof(uint16_t));
        memmove(&chunk_nfaces[dst], &chunk_nfaces[src], (size_t)keep * NCX * sizeof(uint16_t));
        memmove(&chunk_ntfaces[dst], &chunk_ntfaces[src], (size_t)keep * NCX * sizeof(uint16_t));
        memmove(&chunk_ntorch[dst], &chunk_ntorch[src], (size_t)keep * NCX);
        memmove(&chunk_ndoor[dst], &chunk_ndoor[src], (size_t)keep * NCX);
        memmove(&chunk_ymin[dst], &chunk_ymin[src], (size_t)keep * NCX);
        memmove(&chunk_ymax[dst], &chunk_ymax[src], (size_t)keep * NCX);
    }
}

/* Liquid flows from one strip to the other at the seam. Right after a
 * slide, every water or lava cell of the new strip and of the 8 kept
 * columns next to it runs a flow step with the rules of flow_tick (fall
 * into air first, else spread on solid ground; 3 cells for water and for
 * lava, never into the player). The sea and the cave lava generated in the new
 * strip are sources like everywhere else, and the liquid kept at the old
 * edge runs on into the new strip. Three passes let a cell cross the seam
 * and still spread one step beyond it. The faces and the light of the band
 * are rebuilt just after, with the chunks of the new strip. */
static void seam_flow(int dx, int dz)
{
    int x0 = 1, x1 = WX - 2, z0 = 1, z1 = WZ - 2;
    if (dx > 0) x0 = WX - SHIFT - 8;
    else if (dx < 0) x1 = SHIFT + 8 - 1;
    if (dz > 0) z0 = WZ - SHIFT - 8;
    else if (dz < 0) z1 = SHIFT + 8 - 1;
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };
    int made = 0, mw = 0, ml = 0;
    for (int pass = 0; pass < 3 && made < 96; pass++) {
        int changes = 0;
        for (int y = 1; y < WY - 1 && changes < 64; y++) {
            for (int z = z0; z <= z1 && changes < 64; z++) {
                for (int x = x0; x <= x1 && changes < 64; x++) {
                    int idx = widx(x, y, z);
                    uint8_t b = world[idx];
                    if (b != WC_B_WATER && b != WC_B_LAVA) continue;
                    int lv = flow_lvl[idx];
                    int maxlv = flow_maxlv(b);
                    if (lv != FLOW_FALL && lv >= maxlv) continue;
                    if (world[widx(x, y - 1, z)] == WC_B_AIR) {
                        if (cell_hits_player(x, y - 1, z)) continue;
                        flow_place(b, x, y - 1, z, FLOW_FALL, 1);
                        changes++; made++;
                        if (b == WC_B_WATER) mw++; else ml++;
                        continue;   /* falls first, spreads sideways only when supported */
                    }
                    for (int d = 0; d < 4 && changes < 64; d++) {
                        int nx = x + dxs[d], nz = z + dzs[d];
                        if (nx < 1 || nx >= WX - 1 || nz < 1 || nz >= WZ - 1) continue;
                        if (nx < x0 - 1 || nx > x1 + 1 || nz < z0 - 1 || nz > z1 + 1) continue;
                        if (world[widx(nx, y, nz)] != WC_B_AIR) continue;
                        uint8_t under = world[widx(nx, y - 1, nz)];
                        /* a drop is allowed here: the liquid runs down the
                         * step of the new strip on the next pass */
                        if (under == WC_B_WATER || under == WC_B_LAVA) continue;
                        if (cell_hits_player(nx, y, nz)) continue;
                        flow_place(b, nx, y, nz, lv == FLOW_FALL ? 1 : lv + 1, 1);
                        changes++; made++;
                        if (b == WC_B_WATER) mw++; else ml++;
                    }
                }
            }
        }
        if (!changes) break;
    }
    serial_write("wincraft: seam flow water=");
    serial_write_dec((uint64_t)mw);
    serial_write(" lava=");
    serial_write_dec((uint64_t)ml);
    serial_write(" org x="); serial_write_int(org_x);
    serial_write(" z="); serial_write_int(org_z);
    serial_write("\n");
}

/* lot 0.1.844: after a slide, catch up the recession of the flowing cells
 * across the whole window: a cell whose source is gone while the band moved
 * ebbs or takes its new level at once instead of staying behind the player
 * (the flow tick only looks 8 blocks around the player). */
static void flow_ebb_catchup(void)
{
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };
    int nw = 0, nl = 0, done = 0;
    for (int pass = 0; pass < 4 && done < 128; pass++) {
        int changes = 0;
        for (int y = 1; y < WY - 1 && done < 128; y++)
            for (int z = 1; z < WZ - 1 && done < 128; z++)
                for (int x = 1; x < WX - 1 && done < 128; x++) {
                    int idx = widx(x, y, z);
                    uint8_t b = world[idx];
                    if (b != WC_B_WATER && b != WC_B_LAVA) continue;
                    if (b == WC_B_WATER && dim) continue;
                    int lv = flow_lvl[idx];
                    if (lv == 0) continue;
                    int maxlv = flow_maxlv(b);
                    int want = -1;
                    if (world[widx(x, y + 1, z)] == b) want = FLOW_FALL;
                    else {
                        int best = 1000;
                        for (int d = 0; d < 4; d++) {
                            int nx = x + dxs[d], nz = z + dzs[d];
                            if (nx < 1 || nx >= WX - 1 || nz < 1 || nz >= WZ - 1) continue;
                            int ni = widx(nx, y, nz);
                            if (world[ni] != b) continue;
                            int nl2 = flow_lvl[ni];
                            if (nl2 < best) best = nl2;
                        }
                        if (best < maxlv) want = best + 1;
                    }
                    if (want < 0) {
                        flow_ebb(b, x, y, z);
                        if (b == WC_B_WATER) nw++; else nl++;
                        changes++; done++;
                    } else if (want != lv) {
                        flow_set_level(b, x, y, z, want);
                        changes++;
                    }
                }
        if (!changes) break;
    }
    if (nw || nl) {
        serial_write("wincraft: ebb catchup water=");
        serial_write_dec((uint64_t)nw);
        serial_write(" lava="); serial_write_dec((uint64_t)nl);
        serial_write("\n");
    }
}

/* Slide the window by dx or dz (+-SHIFT); the new strip is the prepared one
 * when ready, else it is generated at once from the seed. */
static void window_slide(int dx, int dz)
{
    int fast = prep_ready && ((dx > 0 && prep_dir == 1) || (dx < 0 && prep_dir == -1) ||
                              (dz > 0 && prep_dir == 2) || (dz < 0 && prep_dir == -2));
    if (fast) strip_save();
    int s0, s1;
    if (dx) {
        int d = dx > 0 ? dx : -dx, n = WX - d;
        for (int y = 0; y < WY; y++)
            for (int z = 0; z < WZ; z++) {
                int base = widx(0, y, z);
                int dst = dx > 0 ? base : base + d;
                int src = dx > 0 ? base + d : base;
                memmove(&world[dst], &world[src], (size_t)n);
                memmove(&flow_lvl[dst], &flow_lvl[src], (size_t)n);
                memmove(&sky_light[dst], &sky_light[src], (size_t)n);
                memmove(&block_light[dst], &block_light[src], (size_t)n);
            }
        for (int z = 0; z < WZ; z++) {
            int dst = dx > 0 ? z * WX : z * WX + d, src = dx > 0 ? z * WX + d : z * WX;
            memmove(&door_dir[dst], &door_dir[src], (size_t)n);
            memmove(&biome_map[dst], &biome_map[src], (size_t)n);
            memmove(&sky_top[dst], &sky_top[src], (size_t)n * 2);
        }
        org_x += dx;
        s0 = dx > 0 ? WX - d : 0; s1 = dx > 0 ? WX : d;
        for (int z = 0; z < WZ; z++)
            for (int a = 0; a < d; a++) {
                int x = s0 + a;
                biome_map[z * WX + x] = fast ? (uint8_t)wstrip_biome[z * SHIFT + a] : (uint8_t)0;
                door_dir[z * WX + x] = 0;
                for (int y = 0; y < WY; y++) {
                    int i = widx(x, y, z);
                    world[i] = fast ? wstrip[sidx_x(a, y, z)] : WC_B_AIR;
                    flow_lvl[i] = 0; sky_light[i] = 0; block_light[i] = 0;
                }
            }
    } else {
        int d = dz > 0 ? dz : -dz, n = WZ - d;
        for (int y = 0; y < WY; y++) {
            int dst = dz > 0 ? widx(0, y, 0) : widx(0, y, d);
            int src = dz > 0 ? widx(0, y, d) : widx(0, y, 0);
            memmove(&world[dst], &world[src], (size_t)n * WX);
            memmove(&flow_lvl[dst], &flow_lvl[src], (size_t)n * WX);
            memmove(&sky_light[dst], &sky_light[src], (size_t)n * WX);
            memmove(&block_light[dst], &block_light[src], (size_t)n * WX);
        }
        {
            int dst = dz > 0 ? 0 : d * WX, src = dz > 0 ? d * WX : 0;
            memmove(&door_dir[dst], &door_dir[src], (size_t)n * WX);
            memmove(&biome_map[dst], &biome_map[src], (size_t)n * WX);
            memmove(&sky_top[dst], &sky_top[src], (size_t)n * WX * 2);
        }
        org_z += dz;
        s0 = dz > 0 ? WZ - d : 0; s1 = dz > 0 ? WZ : d;
        for (int a = 0; a < d; a++) {
            int z = s0 + a;
            for (int x = 0; x < WX; x++) {
                biome_map[z * WX + x] = fast ? (uint8_t)wstrip_biome[a * WX + x] : (uint8_t)0;
                door_dir[z * WX + x] = 0;
                for (int y = 0; y < WY; y++) {
                    int i = widx(x, y, z);
                    world[i] = fast ? wstrip[sidx_z(x, y, a)] : WC_B_AIR;
                    flow_lvl[i] = 0; sky_light[i] = 0; block_light[i] = 0;
                }
            }
        }
    }
    gen_ox = org_x; gen_oz = org_z;
    if (!fast) {
        if (dx) gen_box(s0, s1, 0, WZ, world_seed, 0);
        else gen_box(0, WX, s0, s1, world_seed, 0);
    }
    apply_edits_box(dx ? s0 : 0, dx ? s1 : WX, dz ? s0 : 0, dz ? s1 : WZ);
    seam_flow(dx, dz);       /* water and lava run on across the seam */
    flow_ebb_catchup();      /* lot 0.1.844: recession caught up across the band */
    /* face lists follow the blocks; then the chunks of the new strip and the
     * chunk line that borders it on the inside are filled again */
    chunk_lists_move(dx, dz);
    if (dx) {
        int c0 = (s0 >> 3) - 1, c1 = ((s1 - 1) >> 3) + 1;
        if (c0 < 0) c0 = 0;
        if (c1 >= NCX) c1 = NCX - 1;
        for (int cz = 0; cz < NCZ; cz++)
            for (int cx = c0; cx <= c1; cx++) fill_chunk(cx, cz);
    } else {
        int c0 = (s0 >> 3) - 1, c1 = ((s1 - 1) >> 3) + 1;
        if (c0 < 0) c0 = 0;
        if (c1 >= NCZ) c1 = NCZ - 1;
        for (int cz = c0; cz <= c1; cz++)
            for (int cx = 0; cx < NCX; cx++) fill_chunk(cx, cz);
    }
    /* light of the new strip, 16 blocks of margin on the inside */
    if (dx) {
        for (int z = 0; z < WZ; z++)
            for (int x = s0; x < s1; x++) light_compute_sky_top(x, z);
        light_region(s0 - 16, s1 + 15, 0, WY - 1, 0, WZ - 1);
    } else {
        for (int z = s0; z < s1; z++)
            for (int x = 0; x < WX; x++) light_compute_sky_top(x, z);
        light_region(0, WX - 1, 0, WY - 1, s0 - 16, s1 + 15);
    }
    /* player, mobs, arrows, drops and the local spawn follow the window */
    px -= (fix)(dx << 16); pz -= (fix)(dz << 16);
    spawn_px -= (fix)(dx << 16); spawn_pz -= (fix)(dz << 16);
    for (int i = 0; i < MAX_DROPS; i++) {
        if (!drops[i].alive) continue;
        drops[i].x -= (fix)(dx << 16); drops[i].z -= (fix)(dz << 16);
        int ddx = drops[i].x >> 16, ddz = drops[i].z >> 16;
        if (ddx < 0 || ddx >= WX || ddz < 0 || ddz >= WZ) drops[i].alive = 0;
    }
    for (int i = 0; i < MAX_MOBS; i++) {
        struct mob *m = &mobs[i];
        if (!m->alive) continue;
        m->x -= (fix)(dx << 16); m->z -= (fix)(dz << 16);
        m->sx -= (fix)(dx << 16); m->sz -= (fix)(dz << 16);
        /* lot 0.1.962: the local home, bed and job cells of a bound
         * villager follow the window exactly like the mob itself */
        if (m->house > 0) {
            m->home_x -= dx; m->home_z -= dz;
            m->bed_x -= dx; m->bed_z -= dz;
            m->job_x -= dx; m->job_z -= dz;
        }
        int mx = m->x >> 16, mz = m->z >> 16;
        if (mx < 0 || mx >= WX || mz < 0 || mz >= WZ) { m->alive = 0; log_mob("mob despawn", m->type); }
    }
    for (int i = 0; i < MAX_ARROWS; i++) {
        if (!arrows[i].alive) continue;
        arrows[i].x -= (fix)(dx << 16); arrows[i].z -= (fix)(dz << 16);
    }
    view_valid = 0;
    window_slides++;
    prep_reset();
    serial_write("wincraft: window org x="); serial_write_int(org_x);
    serial_write(" z="); serial_write_int(org_z);
    serial_write(" slides="); serial_write_dec((uint64_t)window_slides);
    serial_write(fast ? " fast=1\n" : " fast=0\n");
    /* the local spawn coordinates moved with the window: log them again so a
     * client (/tp in the harness) can still find the spawn plateau */
    serial_write("wincraft: spawn x="); serial_write_int(spawn_px >> 16);
    serial_write(" y="); serial_write_int(spawn_py >> 16);
    serial_write(" z="); serial_write_int(spawn_pz >> 16);
    serial_write("\n");
}

/* Called once per played frame, after the player moved. */
static void world_stream_tick(void)
{
    if (g_state != WC_SC_PLAY) return;
    int lx = px >> 16, lz = pz >> 16;
    int dx = 0, dz = 0;
    if (lx >= EDGE_SHIFT_AT) dx = SHIFT;
    else if (lx <= WX - EDGE_SHIFT_AT) dx = -SHIFT;
    if (!dx) {
        if (lz >= EDGE_SHIFT_AT) dz = SHIFT;
        else if (lz <= WZ - EDGE_SHIFT_AT) dz = -SHIFT;
    }
    if (dx || dz) { window_slide(dx, dz); stream_px = px; stream_pz = pz; return; }
    /* zone of each axis around the prep threshold (0 = outside) */
    int zx = 0, zz = 0;
    if (lx >= EDGE_PREP_AT && lx < EDGE_SHIFT_AT) zx = 1;
    else if (lx <= WX - EDGE_PREP_AT && lx > WX - EDGE_SHIFT_AT) zx = -1;
    if (lz >= EDGE_PREP_AT && lz < EDGE_SHIFT_AT) zz = 1;
    else if (lz <= WZ - EDGE_PREP_AT && lz > WZ - EDGE_SHIFT_AT) zz = -1;
    /* The prepared strip is the one of the edge the player reaches FIRST:
     * the slide happens at the shift threshold of an axis (x is checked
     * first), so the time left to that threshold (distance / speed of the
     * axis) picks the strip. A diagonal flight reaches both edges at almost
     * the same moment; the strip already being prepared is kept when it is
     * nearly as close, so frame to frame noise in the motion cannot restart
     * the preparation (fast slide). No motion (or a blocked walk): the zone
     * the player stands in. */
    int mvx = px - stream_px, mvz = pz - stream_pz;
    stream_px = px; stream_pz = pz;
    int ax = mvx < 0 ? -mvx : mvx, az = mvz < 0 ? -mvz : mvz;
    int64_t tx = -1, tz = -1;       /* frames to the x / z slide, scaled */
    if (zx && ax && ((mvx > 0 && zx == 1) || (mvx < 0 && zx == -1))) {
        int d = zx > 0 ? EDGE_SHIFT_AT - lx : lx - (WX - EDGE_SHIFT_AT);
        if (d < 0) d = 0;
        tx = (int64_t)d * az;
    }
    if (zz && az && ((mvz > 0 && zz == 1) || (mvz < 0 && zz == -1))) {
        int d = zz > 0 ? EDGE_SHIFT_AT - lz : lz - (WZ - EDGE_SHIFT_AT);
        if (d < 0) d = 0;
        tz = (int64_t)d * ax;
    }
    int want = 0;
    if (tx >= 0 && tz >= 0) {
        int pick = tx <= tz ? zx : 2 * zz;      /* the slide checks x first */
        if ((prep_dir == zx || prep_dir == 2 * zz) && prep_dir != pick) {
            int64_t tkeep = prep_dir == zx ? tx : tz;
            int64_t tpick = prep_dir == zx ? tz : tx;
            if (tkeep * 4 <= tpick * 5) pick = prep_dir;
        }
        want = pick;
    } else if (tx >= 0) {
        want = zx;
    } else if (tz >= 0) {
        want = 2 * zz;
    }
    if (!want) {
        /* still inside the zone of the strip already prepared: keep it */
        if ((prep_dir == 1 && zx == 1) || (prep_dir == -1 && zx == -1) ||
            (prep_dir == 2 && zz == 1) || (prep_dir == -2 && zz == -1)) want = prep_dir;
        else if (zx) want = zx;
        else if (zz) want = 2 * zz;
    }
    if (want != prep_dir) { prep_dir = want; prep_cols = 0; prep_ready = 0; }
    if (want) prep_slice();
}

int wincraft_frame(int mx, int my, int left, int right, int focused,
                   int wx, int wy, int ww, int wh)
{
    if (!active) return 0;
    g_focused = focused;
    wcui_set_mouse(mx - wx, my - wy);
    if (g_state == WC_SC_TITLE || g_state == WC_SC_OPTIONS) {
        /* the real world turning behind the menu */
        pano_yaw = (int)((timer_ticks() / 6) & 1023);
        render_world(ww, wh);
        return 1;
    }
    if (g_state == WC_SC_INV || g_state == WC_SC_CRAFT || g_state == WC_SC_CHEST ||
        g_state == WC_SC_FURNACE || g_state == WC_SC_ENCHANT || g_state == WC_SC_TRADE) {
        /* dedicated cursor lock: the pointer belongs to the game in the slot
         * screens (desktop cursor hidden, wincraft_captures_mouse() true,
         * WinCraft draws its own arrow, kept inside the client area by
         * wcui_draw_cursor; the pointer itself is not warped, the mouse stays
         * absolute in these screens) */
        if (!cursor_lock) { cursor_lock = 1; wincraft_log("cursor lock on"); }
        if (wc_csi == 1 && (int)timer_ticks() - wc_csi_tick > 3) { container_close(); return 0; }
        if (wc_csi == 2 && (int)timer_ticks() - wc_csi_tick > 3) wc_csi = 0;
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
    if (cursor_lock) { cursor_lock = 0; wincraft_log("cursor lock off"); }
    layout_logged = 0;                  /* log the layout again on the next open */
    if (g_state != WC_SC_PLAY) {
        return 0;
    }
    uint64_t now = timer_ticks();
    if (now == last_frame_tick) return 0;
    int raw_steps = (int)(now - last_frame_tick);
    int steps = raw_steps;
    last_frame_tick = now;
    if (steps > 10) steps = 10;     /* keep real time down to 10 fps (slow VM host) */
    fix dt = (fix)(steps * 655);   /* 0.01 s per tick of the 100 Hz PIT */

    if (focused && g_state == WC_SC_PLAY && pointer_locked && !cheat_open && ww > 10 && wh > 10) {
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
        bow_frame(focused && pointer_locked && !cheat_open ? right : 0,
                  g_state == WC_SC_PLAY && focused && pointer_locked && !cheat_open,
                  steps);
        update_player(dt, steps);
        update_mobs(dt);
        update_drops(dt, steps);
        update_particles(dt, steps);
        wcui_furnace_tick(steps);
        potion_tick(steps);
        farm_tick(steps);
        update_biome_hud();
    }
    /* lot 0.1.807: no level check any more (endless world). */
    if (g_state == WC_SC_PLAY) world_stream_tick();
    if (g_state == WC_SC_PLAY) compute_target();
    if (!left) pointer_swallow_left = 0;
    if (g_state == WC_SC_PLAY) update_mining(focused && pointer_locked && !pointer_swallow_left ? left : 0, steps);
    else mine_prog = 0;
    render_world(ww, wh);
    music_update();
    /* auto anti-aliasing: while 2x SSAA is active, a frame slower than 22
     * ticks (under 4.5 fps) counts as slow; the first slow frame after the
     * world starts, or 8 slow frames in a row later, drops to the edge
     * filter so the game stays playable on a slow machine */
    if (aa_mode == 0 && aa_ssaa) {
        aa_probe++;
        if (raw_steps > 22) aa_slow++; else aa_slow = 0;
        if ((aa_probe <= 3 && aa_slow >= 1) || aa_slow >= 8) {
            aa_ssaa = 0; aa_slow = 0; aa_probe = 100;
            serial_write("wincraft: render aa fxaa aniso on (auto: ssaa 2x too slow, edge filter)\n");
            tex_log(0);
            view_valid = 0;
        }
    } else if (aa_mode == 0 && !aa_half) {
        /* still under 4.5 fps with the edge filter at full resolution: render
         * the 3D view at half resolution, FXAA it there and upscale it 2x
         * with a bilinear filter (soft, not blocky); the HUD stays full
         * resolution and a host that holds 4.5 fps or more never gets here */
        if (raw_steps > 22) aa_slow++; else aa_slow = 0;
        if (aa_slow >= 3) {
            aa_half = 1; aa_slow = 0;
            serial_write("wincraft: render aa half-res bilinear upscale (auto: slow host, fxaa + bilinear 2x)\n");
            view_valid = 0;
        }
    }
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
