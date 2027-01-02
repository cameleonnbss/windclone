/* WindClone — WinCraft cheat commands: pure parser shared by the C engine
 * (wincraft.c) and the host unit test (tests/cxx/wincraft_logic_test.cpp).
 *
 * Commands (case-insensitive, leading '/' optional):
 *   /give <item|id> [count]      /time set day|noon|night|midnight|<ticks>
 *   /heal                        /tp <x> <y> <z>
 *   /seed [n]                    /god
 *   /fly                         /gamemode creative|survival
 *   /mob <name> [dist]           /summon <name> [dist]   /kill   /redstone
 *   /clearmobs                   (lot 0.1.958, test helper)
 *   /hurtmob <dmg>               (lot 0.1.958, damage the nearest mob)
 *   /aa auto|fxaa|ssaa|ssaa3     /liquid water|lava col|row <n>
 *   /weather clear|rain          /help
 *                                (springs along a column or row of the window)
 *
 * No allocation, no libc. SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WINCRAFT_CHEATS_H
#define WINDCLONE_WINCRAFT_CHEATS_H

#include <stddef.h>
#include "wincraft_items.h"

enum {
    WC_CHEAT_NONE = 0,
    WC_CHEAT_GIVE,
    WC_CHEAT_TIME,
    WC_CHEAT_HEAL,
    WC_CHEAT_TP,
    WC_CHEAT_SEED,
    WC_CHEAT_GOD,
    WC_CHEAT_FLY,
    WC_CHEAT_GAMEMODE,
    WC_CHEAT_MOB,
    WC_CHEAT_AA,
    WC_CHEAT_KILL,
    WC_CHEAT_LIQUID,
    WC_CHEAT_WEATHER,
    WC_CHEAT_HELP,
    WC_CHEAT_REDSTONE,  /* lot 0.1.801: redstone test rig in front of the player */
    WC_CHEAT_HOLD,      /* lot 0.1.810: give an item and hold it in the hotbar */
    WC_CHEAT_DIGEST,    /* lot 0.1.818: hash of a far chunk generated from the seed */
    WC_CHEAT_FLOWTEST,  /* lot 0.1.818: flat rig for water/lava flow rules */
    WC_CHEAT_PORTALTEST, /* lot 0.1.831: obsidian Nether portal rig */
    WC_CHEAT_ARMOR,     /* lot 0.1.883: wear a full armor set (leather/iron/diamond/off) */
    WC_CHEAT_XP,        /* lot 0.1.883: add experience levels */
    WC_CHEAT_ENCHANTTEST, /* lot 0.1.883: enchanting table rig in front of the player */
    WC_CHEAT_ARENA,     /* lot 0.1.884: flat stone arena around the player for the tests */
    WC_CHEAT_BREWTEST,  /* lot 0.1.944: brewing stand rig, water block and ingredients */
    WC_CHEAT_CHESTTEST, /* lot 0.1.951: village chest with loot in front of the player */
    WC_CHEAT_WEAPONTEST, /* lot 0.1.952: mob with a forced weapon in front of the player */
    WC_CHEAT_ARMORTEST, /* lot 0.1.958: mob with a forced full armor set in front of the player */
    WC_CHEAT_CLEARMOBS, /* lot 0.1.958: remove every living mob (test isolation) */
    WC_CHEAT_HURTMOB    /* lot 0.1.958: damage the nearest living mob (armor tests) */
};

struct wc_cheat {
    int kind;       /* WC_CHEAT_* */
    int item;       /* GIVE: item id */
    int count;      /* GIVE: count */
    int a, b, c;    /* TIME: ticks; TP: x, y, z; GAMEMODE: 1 creative / 0 survival */
};

struct wc_item_alias {
    const char *name;
    int id;
};

static inline int wc_cheat_alias_id(const char *name, int n)
{
    static const struct wc_item_alias tab[] = {
        { "air", WC_B_AIR }, { "grass", WC_B_GRASS }, { "dirt", WC_B_DIRT },
        { "stone", WC_B_STONE }, { "cobblestone", WC_B_COBBLESTONE }, { "cobble", WC_B_COBBLESTONE },
        { "sand", WC_B_SAND }, { "sandstone", WC_B_SANDSTONE }, { "gravel", WC_B_GRAVEL },
        { "oak_log", WC_B_OAK_LOG }, { "log", WC_B_OAK_LOG }, { "wood", WC_B_OAK_LOG },
        { "oak_leaves", WC_B_OAK_LEAVES }, { "leaves", WC_B_OAK_LEAVES },
        { "planks", WC_B_PLANKS }, { "water", WC_B_WATER }, { "lava", WC_B_LAVA },
        { "bedrock", WC_B_BEDROCK }, { "obsidian", WC_B_OBSIDIAN },
        /* lot 0.1.831: Nether blocks and items */
        { "netherrack", WC_B_NETHERRACK }, { "soul_sand", WC_B_SOUL_SAND },
        { "glowstone", WC_B_GLOWSTONE }, { "quartz_ore", WC_B_NETHER_QUARTZ_ORE },
        { "nether_quartz_ore", WC_B_NETHER_QUARTZ_ORE },
        { "nether_portal", WC_B_NETHER_PORTAL },
        { "nether_bricks", WC_B_NETHER_BRICKS }, { "nether_brick", WC_B_NETHER_BRICKS },
        { "nether_fence", WC_B_NETHER_BRICK_FENCE }, { "nether_brick_fence", WC_B_NETHER_BRICK_FENCE },
        { "flint", WC_I_FLINT }, { "silex", WC_I_FLINT },
        { "flint_and_steel", WC_I_FLINT_AND_STEEL }, { "briquet", WC_I_FLINT_AND_STEEL },
        { "quartz", WC_I_QUARTZ },
        /* lot 0.1.877: bow, arrow, string and feather */
        { "bow", WC_I_BOW }, { "arc", WC_I_BOW },
        { "arrow", WC_I_ARROW }, { "fleche", WC_I_ARROW },
        { "string", WC_I_STRING }, { "ficelle", WC_I_STRING },
        { "feather", WC_I_FEATHER }, { "plume", WC_I_FEATHER },
        /* lot 0.1.883: armor, shield, enchanting and blaze items */
        { "leather", WC_I_LEATHER }, { "cuir", WC_I_LEATHER },
        { "shears", WC_I_SHEARS }, { "cisailles", WC_I_SHEARS },
        { "blaze_rod", WC_I_BLAZE_ROD }, { "baton_de_blaze", WC_I_BLAZE_ROD },
        { "blaze_powder", WC_I_BLAZE_POWDER }, { "poudre_de_blaze", WC_I_BLAZE_POWDER },
        { "lapis", WC_I_LAPIS }, { "lapis_lazuli", WC_I_LAPIS }, { "lazuli", WC_I_LAPIS },
        { "book", WC_I_BOOK }, { "livre", WC_I_BOOK },
        { "shield", WC_I_SHIELD }, { "bouclier", WC_I_SHIELD },
        { "leather_helmet", WC_I_LEATHER_HELMET }, { "leather_chestplate", WC_I_LEATHER_CHESTPLATE },
        { "leather_leggings", WC_I_LEATHER_LEGGINGS }, { "leather_boots", WC_I_LEATHER_BOOTS },
        { "iron_helmet", WC_I_IRON_HELMET }, { "iron_chestplate", WC_I_IRON_CHESTPLATE },
        { "iron_leggings", WC_I_IRON_LEGGINGS }, { "iron_boots", WC_I_IRON_BOOTS },
        { "diamond_helmet", WC_I_DIAMOND_HELMET }, { "diamond_chestplate", WC_I_DIAMOND_CHESTPLATE },
        { "diamond_leggings", WC_I_DIAMOND_LEGGINGS }, { "diamond_boots", WC_I_DIAMOND_BOOTS },
        /* lot 0.1.962: gold armor and the dungeon monster spawner */
        { "gold_helmet", WC_I_GOLD_HELMET }, { "gold_chestplate", WC_I_GOLD_CHESTPLATE },
        { "gold_leggings", WC_I_GOLD_LEGGINGS }, { "gold_boots", WC_I_GOLD_BOOTS },
        { "spawner", WC_B_SPAWNER }, { "monster_spawner", WC_B_SPAWNER },
        { "cage", WC_B_SPAWNER },
        { "enchanting_table", WC_B_ENCHANTING_TABLE }, { "table_enchantement", WC_B_ENCHANTING_TABLE },
        /* lot 0.1.893: lapis ore and nether wart */
        { "lapis_ore", WC_B_LAPIS_ORE }, { "minerai_de_lapis", WC_B_LAPIS_ORE },
        { "nether_wart", WC_B_NETHER_WART }, { "verrue_du_nether", WC_B_NETHER_WART },
        { "nether_wart_item", WC_I_NETHER_WART }, { "verrue", WC_I_NETHER_WART },
        { "coal_ore", WC_B_COAL_ORE }, { "iron_ore", WC_B_IRON_ORE },
        { "gold_ore", WC_B_GOLD_ORE }, { "diamond_ore", WC_B_DIAMOND_ORE }, { "diamond", WC_B_DIAMOND_ORE },
        { "redstone_ore", WC_B_REDSTONE_ORE }, { "redstone", WC_B_REDSTONE_ORE },
        { "crafting_table", WC_B_CRAFTING_TABLE }, { "table", WC_B_CRAFTING_TABLE },
        { "furnace", WC_B_FURNACE }, { "chest", WC_B_CHEST }, { "torch", WC_B_TORCH },
        { "glass", WC_B_GLASS }, { "brick", WC_B_BRICK }, { "mossy_cobblestone", WC_B_MOSSY_COBBLE },
        { "mossy_cobble", WC_B_MOSSY_COBBLE }, { "snow", WC_B_SNOW }, { "ice", WC_B_ICE },
        { "cactus", WC_B_CACTUS }, { "tall_grass", WC_B_TALL_GRASS }, { "flower", WC_B_FLOWER },
        { "white_wool", WC_B_WHITE_WOOL }, { "wool", WC_B_WHITE_WOOL },
        { "bookshelf", WC_B_BOOKSHELF }, { "tnt", WC_B_TNT }, { "pumpkin", WC_B_PUMPKIN },
        { "birch_log", WC_B_BIRCH_LOG }, { "birch_leaves", WC_B_BIRCH_LEAVES },
        { "spruce_log", WC_B_SPRUCE_LOG }, { "spruce_leaves", WC_B_SPRUCE_LEAVES },
        { "acacia_log", WC_B_ACACIA_LOG }, { "acacia_leaves", WC_B_ACACIA_LEAVES },
        { "door", WC_B_DOOR }, { "stick", WC_I_STICK },
        { "wood_pickaxe", WC_I_WOOD_PICKAXE }, { "pickaxe", WC_I_WOOD_PICKAXE },
        { "stone_pickaxe", WC_I_STONE_PICKAXE }, { "iron_pickaxe", WC_I_IRON_PICKAXE },
        { "diamond_pickaxe", WC_I_DIAMOND_PICKAXE }, { "diamond_item", WC_I_DIAMOND },
        { "wood_sword", WC_I_WOOD_SWORD }, { "sword", WC_I_WOOD_SWORD },
        /* lot 0.1.810: all tools, agriculture and food */
        { "gold_pickaxe", WC_I_GOLD_PICKAXE },
        { "stone_sword", WC_I_STONE_SWORD }, { "iron_sword", WC_I_IRON_SWORD },
        { "gold_sword", WC_I_GOLD_SWORD }, { "diamond_sword", WC_I_DIAMOND_SWORD },
        { "wood_axe", WC_I_WOOD_AXE }, { "axe", WC_I_WOOD_AXE },
        { "stone_axe", WC_I_STONE_AXE }, { "iron_axe", WC_I_IRON_AXE },
        { "gold_axe", WC_I_GOLD_AXE }, { "diamond_axe", WC_I_DIAMOND_AXE },
        { "wood_shovel", WC_I_WOOD_SHOVEL }, { "shovel", WC_I_WOOD_SHOVEL },
        { "stone_shovel", WC_I_STONE_SHOVEL }, { "iron_shovel", WC_I_IRON_SHOVEL },
        { "gold_shovel", WC_I_GOLD_SHOVEL }, { "diamond_shovel", WC_I_DIAMOND_SHOVEL },
        { "wood_hoe", WC_I_WOOD_HOE }, { "hoe", WC_I_WOOD_HOE },
        { "stone_hoe", WC_I_STONE_HOE }, { "iron_hoe", WC_I_IRON_HOE },
        { "gold_hoe", WC_I_GOLD_HOE }, { "diamond_hoe", WC_I_DIAMOND_HOE },
        { "wheat", WC_I_WHEAT }, { "seeds", WC_I_WHEAT_SEEDS },
        { "wheat_seeds", WC_I_WHEAT_SEEDS },
        { "raw_beef", WC_I_RAW_BEEF }, { "cooked_beef", WC_I_COOKED_BEEF },
        { "raw_pork", WC_I_RAW_PORK }, { "cooked_pork", WC_I_COOKED_PORK },
        { "raw_chicken", WC_I_RAW_CHICKEN }, { "cooked_chicken", WC_I_COOKED_CHICKEN },
        { "farmland", WC_B_FARMLAND },
        { "wheat_crop", WC_B_WHEAT_0 }, { "wheat_ripe", WC_B_WHEAT_3 },
        { "bread", WC_I_BREAD }, { "coal", WC_I_COAL },
        { "iron_ingot", WC_I_IRON_INGOT }, { "gold_ingot", WC_I_GOLD_INGOT },
        /* lot 0.1.669: planks per wood, slabs, stairs, bed, doors, buckets */
        { "planks_birch", WC_B_PLANKS_BIRCH }, { "planks_spruce", WC_B_PLANKS_SPRUCE },
        { "planks_acacia", WC_B_PLANKS_ACACIA },
        { "slab_stone", WC_B_SLAB_STONE }, { "slab_stone_top", WC_B_SLAB_STONE_TOP },
        { "slab_cobble", WC_B_SLAB_COBBLE }, { "slab_cobble_top", WC_B_SLAB_COBBLE_TOP },
        { "slab_sandstone", WC_B_SLAB_SANDSTONE }, { "slab_sandstone_top", WC_B_SLAB_SANDSTONE_TOP },
        { "slab_brick", WC_B_SLAB_BRICK }, { "slab_brick_top", WC_B_SLAB_BRICK_TOP },
        { "slab_oak", WC_B_SLAB_OAK }, { "slab_oak_top", WC_B_SLAB_OAK_TOP },
        { "slab_birch", WC_B_SLAB_BIRCH }, { "slab_birch_top", WC_B_SLAB_BIRCH_TOP },
        { "slab_spruce", WC_B_SLAB_SPRUCE }, { "slab_spruce_top", WC_B_SLAB_SPRUCE_TOP },
        { "slab_acacia", WC_B_SLAB_ACACIA }, { "slab_acacia_top", WC_B_SLAB_ACACIA_TOP },
        { "stairs_stone", WC_B_STAIRS_BASE + 0 * 8 }, { "stairs_cobble", WC_B_STAIRS_BASE + 1 * 8 },
        { "stairs_brick", WC_B_STAIRS_BASE + 2 * 8 }, { "stairs_oak", WC_B_STAIRS_BASE + 3 * 8 },
        { "stairs_birch", WC_B_STAIRS_BASE + 4 * 8 }, { "stairs_spruce", WC_B_STAIRS_BASE + 5 * 8 },
        { "stairs_acacia", WC_B_STAIRS_BASE + 6 * 8 },
        { "bed", WC_B_BED_BASE },
        { "birch_door", WC_B_BIRCH_DOOR }, { "spruce_door", WC_B_SPRUCE_DOOR },
        { "acacia_door", WC_B_ACACIA_DOOR },
        { "bucket", WC_I_BUCKET }, { "water_bucket", WC_I_WATER_BUCKET },
        { "lava_bucket", WC_I_LAVA_BUCKET },
        /* lot 0.1.801: redstone items */
        { "lever", WC_B_LEVER_OFF }, { "redstone_torch", WC_B_REDSTONE_TORCH },
        { "iron_door", WC_B_IRON_DOOR },
        /* lot 0.1.944: brewing stand, glass bottles, potions and ingredients */
        { "brewing_stand", WC_B_BREWING_STAND }, { "alambic", WC_B_BREWING_STAND },
        { "glass_bottle", WC_I_GLASS_BOTTLE }, { "fiole", WC_I_GLASS_BOTTLE },
        { "fiole_en_verre", WC_I_GLASS_BOTTLE },
        { "potion_water", WC_I_POTION_WATER }, { "potion_eau", WC_I_POTION_WATER },
        { "water_bottle", WC_I_POTION_WATER },
        { "potion_awkward", WC_I_POTION_AWKWARD }, { "potion_etrange", WC_I_POTION_AWKWARD },
        { "potion_healing", WC_I_POTION_HEALING }, { "potion_soin", WC_I_POTION_HEALING },
        { "healing_potion", WC_I_POTION_HEALING },
        { "potion_strength", WC_I_POTION_STRENGTH }, { "potion_force", WC_I_POTION_STRENGTH },
        { "potion_strength_long", WC_I_POTION_STRENGTH_LONG },
        { "potion_speed", WC_I_POTION_SPEED }, { "potion_vitesse", WC_I_POTION_SPEED },
        { "potion_speed_long", WC_I_POTION_SPEED_LONG },
        { "sugar", WC_I_SUGAR }, { "sucre", WC_I_SUGAR },
        { "ghast_tear", WC_I_GHAST_TEAR }, { "larme", WC_I_GHAST_TEAR },
        { "larme_de_ghast", WC_I_GHAST_TEAR },
        { "redstone_dust", WC_I_REDSTONE_DUST }, { "poudre_de_redstone", WC_I_REDSTONE_DUST },
        /* lot 0.1.948: emerald for the villager trades */
        { "emerald", WC_I_EMERALD }, { "emeraude", WC_I_EMERALD },
        /* lot 0.1.951: village chest loot and hostile mob drops */
        { "apple", WC_I_APPLE }, { "pomme", WC_I_APPLE },
        { "carrot", WC_I_CARROT }, { "carotte", WC_I_CARROT },
        { "potato", WC_I_POTATO }, { "pomme_de_terre", WC_I_POTATO },
        { "rotten_flesh", WC_I_ROTTEN_FLESH }, { "chair_pourrie", WC_I_ROTTEN_FLESH },
        { "bone", WC_I_BONE }, { "os", WC_I_BONE },
        { "gunpowder", WC_I_GUNPOWDER }, { "poudre_a_canon", WC_I_GUNPOWDER },
    };
    for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        const char *a = tab[i].name;
        int j = 0;
        while (j < n && a[j] && a[j] == name[j]) j++;
        if (j == n && a[j] == 0) return tab[i].id;
    }
    return -1;
}

/* Mob names for /mob, same order as MOB_TYPES in wincraft.c. */
static inline int wc_cheat_mob_id(const char *name, int n)
{
    static const char *const tab[] = { "creeper", "zombie", "skeleton", "spider", "cow",
                                       "pig", "chicken", "sheep", "villager", "blaze" };
    for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        const char *a = tab[i];
        int j = 0;
        while (j < n && a[j] && a[j] == name[j]) j++;
        if (j == n && a[j] == 0) return (int)i;
    }
    return -1;
}

static inline int wc_cheat_item(const char *tok, int *is_num)
{
    int v = 0, n = 0;
    const char *p = tok;
    if (!*p) { *is_num = 0; return -1; }
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; n++; }
    if (n > 0 && *p == 0) {
        *is_num = 1;
        if (v <= 0 || v >= WC_ITEM_COUNT) return -1;
        return v;
    }
    *is_num = 0;
    int len = 0;
    while (tok[len]) len++;
    return wc_cheat_alias_id(tok, len);
}

static inline int wc_cheat_tok(const char *s, int *pos, char *out, int cap)
{
    int i = *pos;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (!s[i]) { *pos = i; return 0; }
    int n = 0;
    while (s[i] && s[i] != ' ' && s[i] != '\t') {
        char c = s[i++];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (n < cap - 1) out[n++] = c;
    }
    out[n] = 0;
    *pos = i;
    return 1;
}

static inline int wc_cheat_int(const char *s, int *out)
{
    int sign = 1, v = 0, n = 0;
    const char *p = s;
    if (*p == '-') { sign = -1; p++; }
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; n++; }
    if (n == 0 || *p != 0) return 0;
    *out = sign * v;
    return 1;
}

/* Returns 0 on success, 1 unknown or empty command, 2 bad arguments,
 * 3 unknown item. `out` is filled even on error (kind is still set). */
static inline int wc_cheat_parse_line(const char *line, struct wc_cheat *out)
{
    out->kind = WC_CHEAT_NONE; out->item = 0; out->count = 0;
    out->a = out->b = out->c = 0;
    if (!line) return 1;
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '/') line++;
    int pos = 0;
    char cmd[16], t1[24], t2[24], t3[24], t4[24];
    if (!wc_cheat_tok(line, &pos, cmd, sizeof cmd)) return 1;

    /* strcmp-like equality by bounded copy */
    if (cmd[0] == 'g' && cmd[1] == 'i' && cmd[2] == 'v' && cmd[3] == 'e' && cmd[4] == 0) {
        out->kind = WC_CHEAT_GIVE;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        int isnum = 0;
        out->item = wc_cheat_item(t1, &isnum);
        if (out->item < 0) return 3;
        out->count = 1;
        if (wc_cheat_tok(line, &pos, t2, sizeof t2)) {
            if (!wc_cheat_int(t2, &out->count) || out->count < 1 || out->count > 64) return 2;
        }
        return 0;
    }
    if (cmd[0] == 'h' && cmd[1] == 'o' && cmd[2] == 'l' && cmd[3] == 'd' && cmd[4] == 0) {
        out->kind = WC_CHEAT_HOLD;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        int isnum = 0;
        out->item = wc_cheat_item(t1, &isnum);
        if (out->item < 0) return 3;
        out->count = 1;
        if (wc_cheat_tok(line, &pos, t2, sizeof t2)) {
            if (!wc_cheat_int(t2, &out->count) || out->count < 1 || out->count > 64) return 2;
        }
        return 0;
    }
    if (cmd[0] == 't' && cmd[1] == 'i' && cmd[2] == 'm' && cmd[3] == 'e' && cmd[4] == 0) {
        out->kind = WC_CHEAT_TIME;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (t1[0] == 's' && t1[1] == 'e' && t1[2] == 't' && t1[3] == 0) {
            if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        }
        int v = -1;
        if (t1[0] == 'd' && t1[1] == 'a' && t1[2] == 'y' && t1[3] == 0) v = 1000;
        else if (t1[0] == 'n' && t1[1] == 'o' && t1[2] == 'o' && t1[3] == 'n' && t1[4] == 0) v = 6000;
        else if (t1[0] == 'n' && t1[1] == 'i' && t1[2] == 'g' && t1[3] == 'h' && t1[4] == 't' && t1[5] == 0) v = 13000;
        else if (t1[0] == 'm' && t1[1] == 'i' && t1[2] == 'd' && t1[3] == 'n' && t1[4] == 'i' && t1[5] == 'g' && t1[6] == 'h' && t1[7] == 't' && t1[8] == 0) v = 18000;
        else if (wc_cheat_int(t1, &v)) { if (v < 0 || v >= 24000) return 2; }
        else return 2;
        out->a = v;
        return 0;
    }
    if (cmd[0] == 'h' && cmd[1] == 'e' && cmd[2] == 'a' && cmd[3] == 'l' && cmd[4] == 0) {
        out->kind = WC_CHEAT_HEAL;
        return 0;
    }
    if (cmd[0] == 't' && cmd[1] == 'p' && cmd[2] == 0) {
        out->kind = WC_CHEAT_TP;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1) ||
            !wc_cheat_tok(line, &pos, t2, sizeof t2) ||
            !wc_cheat_tok(line, &pos, t3, sizeof t3)) return 2;
        if (!wc_cheat_int(t1, &out->a) || !wc_cheat_int(t2, &out->b) || !wc_cheat_int(t3, &out->c)) return 2;
        if (out->a < 0 || out->a > 127 || out->b < 0 || out->b > 63 || out->c < 0 || out->c > 127) return 2;
        return 0;
    }
    if (cmd[0] == 's' && cmd[1] == 'e' && cmd[2] == 'e' && cmd[3] == 'd' && cmd[4] == 0) {
        out->kind = WC_CHEAT_SEED;
        out->a = -1;            /* no argument: read the seed; n: new world */
        if (wc_cheat_tok(line, &pos, t1, sizeof t1)) {
            if (!wc_cheat_int(t1, &out->a) || out->a < 0) return 2;
        }
        return 0;
    }
    if (cmd[0] == 'd' && cmd[1] == 'i' && cmd[2] == 'g' && cmd[3] == 'e' &&
        cmd[4] == 's' && cmd[5] == 't' && cmd[6] == 0) {
        out->kind = WC_CHEAT_DIGEST;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1) ||
            !wc_cheat_tok(line, &pos, t2, sizeof t2)) return 2;
        if (!wc_cheat_int(t1, &out->a) || !wc_cheat_int(t2, &out->b)) return 2;
        return 0;
    }
    if (cmd[0] == 'f' && cmd[1] == 'l' && cmd[2] == 'o' && cmd[3] == 'w' &&
        cmd[4] == 't' && cmd[5] == 'e' && cmd[6] == 's' && cmd[7] == 't' && cmd[8] == 0) {
        out->kind = WC_CHEAT_FLOWTEST;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (t1[0] == 'w' && t1[1] == 'a' && t1[2] == 't' && t1[3] == 'e' && t1[4] == 'r' && t1[5] == 0) out->a = 0;
        else if (t1[0] == 'l' && t1[1] == 'a' && t1[2] == 'v' && t1[3] == 'a' && t1[4] == 0) out->a = 1;
        else if (t1[0] == 's' && t1[1] == 'o' && t1[2] == 'u' && t1[3] == 'r' && t1[4] == 'c' && t1[5] == 'e' && t1[6] == 0) out->a = 2;
        else if (t1[0] == 'c' && t1[1] == 'o' && t1[2] == 'n' && t1[3] == 't' && t1[4] == 'a' && t1[5] == 'c' && t1[6] == 't' && t1[7] == 0) out->a = 3;
        else if (t1[0] == 'e' && t1[1] == 'b' && t1[2] == 'b' && t1[3] == 0) out->a = 4;
        else if (t1[0] == 'e' && t1[1] == 'b' && t1[2] == 'b' && t1[3] == 'd' && t1[4] == 'r' && t1[5] == 'a' && t1[6] == 'i' && t1[7] == 'n' && t1[8] == 0) out->a = 5;
        else if (t1[0] == 'e' && t1[1] == 'b' && t1[2] == 'b' && t1[3] == 'c' && t1[4] == 'h' && t1[5] == 'e' && t1[6] == 'c' && t1[7] == 'k' && t1[8] == 0) out->a = 6;
        else return 2;
        return 0;
    }
    if (cmd[0] == 'p' && cmd[1] == 'o' && cmd[2] == 'r' && cmd[3] == 't' && cmd[4] == 'a' &&
        cmd[5] == 'l' && cmd[6] == 't' && cmd[7] == 'e' && cmd[8] == 's' && cmd[9] == 't' && cmd[10] == 0) {
        out->kind = WC_CHEAT_PORTALTEST;
        return 0;
    }
    if (cmd[0] == 'a' && cmd[1] == 'r' && cmd[2] == 'm' && cmd[3] == 'o' && cmd[4] == 'r' && cmd[5] == 0) {
        out->kind = WC_CHEAT_ARMOR;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (t1[0] == 'i' && t1[1] == 'r' && t1[2] == 'o' && t1[3] == 'n' && t1[4] == 0) out->a = 2;
        else if (t1[0] == 'l' && t1[1] == 'e' && t1[2] == 'a' && t1[3] == 't' && t1[4] == 'h' && t1[5] == 'e' && t1[6] == 'r' && t1[7] == 0) out->a = 1;
        else if (t1[0] == 'd' && t1[1] == 'i' && t1[2] == 'a' && t1[3] == 'm' && t1[4] == 'o' && t1[5] == 'n' && t1[6] == 'd' && t1[7] == 0) out->a = 3;
        else if (t1[0] == 'g' && t1[1] == 'o' && t1[2] == 'l' && t1[3] == 'd' && t1[4] == 0) out->a = 4;
        else if (t1[0] == 'o' && t1[1] == 'f' && t1[2] == 'f' && t1[3] == 0) out->a = 0;
        else return 2;
        return 0;
    }
    if (cmd[0] == 'x' && cmd[1] == 'p' && cmd[2] == 0) {
        out->kind = WC_CHEAT_XP;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (!wc_cheat_int(t1, &out->a) || out->a < 1 || out->a > 100) return 2;
        return 0;
    }
    if (cmd[0] == 'e' && cmd[1] == 'n' && cmd[2] == 'c' && cmd[3] == 'h' && cmd[4] == 'a' &&
        cmd[5] == 'n' && cmd[6] == 't' && cmd[7] == 't' && cmd[8] == 'e' && cmd[9] == 's' &&
        cmd[10] == 't' && cmd[11] == 0) {
        out->kind = WC_CHEAT_ENCHANTTEST;
        return 0;
    }
    if (cmd[0] == 'a' && cmd[1] == 'r' && cmd[2] == 'e' && cmd[3] == 'n' && cmd[4] == 'a' && cmd[5] == 0) {
        out->kind = WC_CHEAT_ARENA;
        return 0;
    }
    if (cmd[0] == 'b' && cmd[1] == 'r' && cmd[2] == 'e' && cmd[3] == 'w' && cmd[4] == 't' &&
        cmd[5] == 'e' && cmd[6] == 's' && cmd[7] == 't' && cmd[8] == 0) {
        out->kind = WC_CHEAT_BREWTEST;
        return 0;
    }
    if (cmd[0] == 'c' && cmd[1] == 'h' && cmd[2] == 'e' && cmd[3] == 's' && cmd[4] == 't' &&
        cmd[5] == 't' && cmd[6] == 'e' && cmd[7] == 's' && cmd[8] == 't' && cmd[9] == 0) {
        out->kind = WC_CHEAT_CHESTTEST;
        return 0;
    }
    if (cmd[0] == 'w' && cmd[1] == 'e' && cmd[2] == 'a' && cmd[3] == 'p' && cmd[4] == 'o' &&
        cmd[5] == 'n' && cmd[6] == 't' && cmd[7] == 'e' && cmd[8] == 's' && cmd[9] == 't' &&
        cmd[10] == 0) {
        /* /weapontest <mob>: a zombie with an iron sword, a skeleton with a
         * bow or a creeper with no item, two blocks ahead (tests) */
        out->kind = WC_CHEAT_WEAPONTEST;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        int len = 0; while (t1[len]) len++;
        out->item = wc_cheat_mob_id(t1, len);
        if (out->item < 0) return 3;
        return 0;
    }
    if (cmd[0] == 'a' && cmd[1] == 'r' && cmd[2] == 'm' && cmd[3] == 'o' &&
        cmd[4] == 'r' && cmd[5] == 't' && cmd[6] == 'e' && cmd[7] == 's' &&
        cmd[8] == 't' && cmd[9] == 0) {
        /* /armortest <mob> [1|2|3|leather|iron|diamond]: a mob with a full
         * armor set of that tier, two blocks ahead (tests) */
        out->kind = WC_CHEAT_ARMORTEST;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        int len = 0; while (t1[len]) len++;
        out->item = wc_cheat_mob_id(t1, len);
        if (out->item < 0) return 3;
        out->a = 2;
        if (wc_cheat_tok(line, &pos, t2, sizeof t2)) {
            if (t2[0] == 'l' && t2[1] == 'e' && t2[2] == 'a' && t2[3] == 't' &&
                t2[4] == 'h' && t2[5] == 'e' && t2[6] == 'r' && t2[7] == 0) out->a = 1;
            else if (t2[0] == 'i' && t2[1] == 'r' && t2[2] == 'o' && t2[3] == 'n' && t2[4] == 0) out->a = 2;
            else if (t2[0] == 'd' && t2[1] == 'i' && t2[2] == 'a' && t2[3] == 'm' &&
                     t2[4] == 'o' && t2[5] == 'n' && t2[6] == 'd' && t2[7] == 0) out->a = 3;
            else if (t2[0] == 'g' && t2[1] == 'o' && t2[2] == 'l' && t2[3] == 'd' && t2[4] == 0) out->a = 4;
            else if (!wc_cheat_int(t2, &out->a) || out->a < 1 || out->a > 4) return 2;
        }
        return 0;
    }
    if (cmd[0] == 'g' && cmd[1] == 'o' && cmd[2] == 'd' && cmd[3] == 0) {
        out->kind = WC_CHEAT_GOD;
        return 0;
    }
    if (cmd[0] == 'f' && cmd[1] == 'l' && cmd[2] == 'y' && cmd[3] == 0) {
        out->kind = WC_CHEAT_FLY;
        return 0;
    }
    if (cmd[0] == 'g' && cmd[1] == 'a' && cmd[2] == 'm' && cmd[3] == 'e' &&
        cmd[4] == 'm' && cmd[5] == 'o' && cmd[6] == 'd' && cmd[7] == 'e' && cmd[8] == 0) {
        out->kind = WC_CHEAT_GAMEMODE;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if ((t1[0] == 'c' && t1[1] == 0) || (t1[0] == '1' && t1[1] == 0)) out->a = 1;
        else if (t1[0] == 'c' && t1[1] == 'r' && t1[2] == 'e' && t1[3] == 'a' &&
                 t1[4] == 't' && t1[5] == 'i' && t1[6] == 'v' && t1[7] == 'e' && t1[8] == 0) out->a = 1;
        else if ((t1[0] == 's' && t1[1] == 0) || (t1[0] == '0' && t1[1] == 0)) out->a = 0;
        else if (t1[0] == 's' && t1[1] == 'u' && t1[2] == 'r' && t1[3] == 'v' &&
                 t1[4] == 'i' && t1[5] == 'v' && t1[6] == 'a' && t1[7] == 'l' && t1[8] == 0) out->a = 0;
        else return 2;
        return 0;
    }
    if ((cmd[0] == 'm' && cmd[1] == 'o' && cmd[2] == 'b' && cmd[3] == 0) ||
        (cmd[0] == 's' && cmd[1] == 'u' && cmd[2] == 'm' && cmd[3] == 'm' &&
         cmd[4] == 'o' && cmd[5] == 'n' && cmd[6] == 0)) {
        /* /mob <name> [dist] and its Minecraft alias /summon <name> [dist] */
        out->kind = WC_CHEAT_MOB;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        int len = 0; while (t1[len]) len++;
        out->item = wc_cheat_mob_id(t1, len);
        if (out->item < 0) return 3;
        out->count = 4;
        if (wc_cheat_tok(line, &pos, t2, sizeof t2)) {
            if (!wc_cheat_int(t2, &out->count) || out->count < 2 || out->count > 24) return 2;
        }
        return 0;
    }
    if (cmd[0] == 'a' && cmd[1] == 'a' && cmd[2] == 0) {
        out->kind = WC_CHEAT_AA;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (t1[0] == 'a' && t1[1] == 'u' && t1[2] == 't' && t1[3] == 'o' && t1[4] == 0) out->a = 0;
        else if (t1[0] == 'f' && t1[1] == 'x' && t1[2] == 'a' && t1[3] == 'a' && t1[4] == 0) out->a = 1;
        else if (t1[0] == 's' && t1[1] == 's' && t1[2] == 'a' && t1[3] == 'a' && t1[4] == 0) out->a = 2;
        else if (t1[0] == 's' && t1[1] == 's' && t1[2] == 'a' && t1[3] == 'a' &&
                 t1[4] == '3' && t1[5] == 0) out->a = 3;
        else return 2;
        return 0;
    }
    if (cmd[0] == 'k' && cmd[1] == 'i' && cmd[2] == 'l' && cmd[3] == 'l' && cmd[4] == 0) {
        out->kind = WC_CHEAT_KILL;
        return 0;
    }
    if (cmd[0] == 'c' && cmd[1] == 'l' && cmd[2] == 'e' && cmd[3] == 'a' && cmd[4] == 'r' &&
        cmd[5] == 'm' && cmd[6] == 'o' && cmd[7] == 'b' && cmd[8] == 's' && cmd[9] == 0) {
        out->kind = WC_CHEAT_CLEARMOBS;
        return 0;
    }
    if (cmd[0] == 'h' && cmd[1] == 'u' && cmd[2] == 'r' && cmd[3] == 't' && cmd[4] == 'm' &&
        cmd[5] == 'o' && cmd[6] == 'b' && cmd[7] == 0) {
        out->kind = WC_CHEAT_HURTMOB;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (!wc_cheat_int(t1, &out->a) || out->a < 1 || out->a > 100) return 2;
        return 0;
    }
    if (cmd[0] == 'l' && cmd[1] == 'i' && cmd[2] == 'q' && cmd[3] == 'u' && cmd[4] == 'i' &&
        cmd[5] == 'd' && cmd[6] == 0) {
        out->kind = WC_CHEAT_LIQUID;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1) || !wc_cheat_tok(line, &pos, t2, sizeof t2) ||
            !wc_cheat_tok(line, &pos, t3, sizeof t3)) return 2;
        if (t1[0] == 'w' && t1[1] == 'a' && t1[2] == 't' && t1[3] == 'e' && t1[4] == 'r' && t1[5] == 0) out->b = 0;
        else if (t1[0] == 'l' && t1[1] == 'a' && t1[2] == 'v' && t1[3] == 'a' && t1[4] == 0) out->b = 1;
        else return 2;
        if (t2[0] == 'c' && t2[1] == 'o' && t2[2] == 'l' && t2[3] == 0) out->c = 1;       /* column x: out->a */
        else if (t2[0] == 'r' && t2[1] == 'o' && t2[2] == 'w' && t2[3] == 0) out->c = 0;  /* row z: out->a */
        else return 2;
        if (!wc_cheat_int(t3, &out->a) || out->a < 0 || out->a > 127) return 2;
        return 0;
    }
    if (cmd[0] == 'w' && cmd[1] == 'e' && cmd[2] == 'a' && cmd[3] == 't' &&
        cmd[4] == 'h' && cmd[5] == 'e' && cmd[6] == 'r' && cmd[7] == 0) {
        out->kind = WC_CHEAT_WEATHER;
        if (!wc_cheat_tok(line, &pos, t1, sizeof t1)) return 2;
        if (t1[0] == 'r' && t1[1] == 'a' && t1[2] == 'i' && t1[3] == 'n' && t1[4] == 0) out->a = 1;
        else if (t1[0] == 'c' && t1[1] == 'l' && t1[2] == 'e' && t1[3] == 'a' &&
                 t1[4] == 'r' && t1[5] == 0) out->a = 0;
        else return 2;
        return 0;
    }
    if (cmd[0] == 'r' && cmd[1] == 'e' && cmd[2] == 'd' && cmd[3] == 's' && cmd[4] == 't' &&
        cmd[5] == 'o' && cmd[6] == 'n' && cmd[7] == 'e' && cmd[8] == 0) {
        out->kind = WC_CHEAT_REDSTONE;
        return 0;
    }
    if (cmd[0] == 'h' && cmd[1] == 'e' && cmd[2] == 'l' && cmd[3] == 'p' && cmd[4] == 0) {
        out->kind = WC_CHEAT_HELP;
        return 0;
    }
    (void)t4;
    return 1;
}

#endif
