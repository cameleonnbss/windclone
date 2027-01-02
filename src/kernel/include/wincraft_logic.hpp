/* WindClone — WinCraft game classes (C++17, freestanding, header-only).
 *
 * Inventory, crafting recipes, chest storage and options. Kept header-only so
 * the kernel interface (wincraft_ui.cpp) and the host unit test
 * (tests/cxx/wincraft_logic_test.cpp) compile the exact same code. No
 * allocation, no exceptions: every array has a fixed size.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WINCRAFT_LOGIC_HPP
#define WINDCLONE_WINCRAFT_LOGIC_HPP

#include <stdint.h>
#include "wincraft_items.h"

namespace wc {

#define WC_HOTBAR_N 9
#define WC_CHEST_N 27
#define WC_RECIPE_N 116
#define WC_SAVE_MAGIC 0x31435757u   /* "WWC1" */

struct Recipe {
    const char *name;
    int out_id, out_count;
    int shaped;          /* 1 = shaped 3x3 pattern, 0 = shapeless */
    int pat[9];          /* shaped: item id per cell (0 = empty) */
    int need_n;          /* shapeless: number of stacks required */
    int need_id[3];
    int need_count[3];
    int table_only;      /* shape larger than 2x2 (or a 3x3-only recipe) */
};

#define WC_INV_SLOTS 36
#define WC_STACK_MAX 64

/* Stack size of an item: the three buckets hold one item per slot, like
 * Minecraft; every other item stacks up to WC_STACK_MAX. */
inline int stack_max(int id) {
    if (id == WC_I_BUCKET || id == WC_I_WATER_BUCKET || id == WC_I_LAVA_BUCKET) return 1;
    /* lot 0.1.883: bow, shield, shears and armor never stack, like Minecraft */
    if (id == WC_I_BOW || id == WC_I_SHIELD || id == WC_I_SHEARS) return 1;
    if (id >= WC_I_LEATHER_HELMET && id <= WC_I_DIAMOND_BOOTS) return 1;
    if (id >= WC_I_GOLD_HELMET && id <= WC_I_GOLD_BOOTS) return 1;
    return WC_STACK_MAX;
}

/* Tools (lot 0.1.810): kind 1 pickaxe, 2 axe, 3 shovel, 4 sword, 5 hoe;
 * material 1 wood, 2 stone, 3 iron, 4 gold, 5 diamond. Durability is the
 * Minecraft count per material (gold breaks fast, diamond lasts). */
inline int tool_kind(int id) {
    switch (id) {
    case WC_I_WOOD_PICKAXE: case WC_I_STONE_PICKAXE: case WC_I_IRON_PICKAXE:
    case WC_I_GOLD_PICKAXE: case WC_I_DIAMOND_PICKAXE: return 1;
    case WC_I_WOOD_AXE: case WC_I_STONE_AXE: case WC_I_IRON_AXE: case WC_I_GOLD_AXE:
    case WC_I_DIAMOND_AXE: return 2;
    case WC_I_WOOD_SHOVEL: case WC_I_STONE_SHOVEL: case WC_I_IRON_SHOVEL: case WC_I_GOLD_SHOVEL:
    case WC_I_DIAMOND_SHOVEL: return 3;
    case WC_I_WOOD_SWORD: case WC_I_STONE_SWORD: case WC_I_IRON_SWORD: case WC_I_GOLD_SWORD:
    case WC_I_DIAMOND_SWORD: return 4;
    case WC_I_WOOD_HOE: case WC_I_STONE_HOE: case WC_I_IRON_HOE: case WC_I_GOLD_HOE:
    case WC_I_DIAMOND_HOE: return 5;
    default: return 0;
    }
}
inline int tool_mat(int id) {
    switch (id) {
    case WC_I_WOOD_PICKAXE: case WC_I_WOOD_AXE: case WC_I_WOOD_SHOVEL:
    case WC_I_WOOD_SWORD: case WC_I_WOOD_HOE: return 1;
    case WC_I_STONE_PICKAXE: case WC_I_STONE_AXE: case WC_I_STONE_SHOVEL:
    case WC_I_STONE_SWORD: case WC_I_STONE_HOE: return 2;
    case WC_I_IRON_PICKAXE: case WC_I_IRON_AXE: case WC_I_IRON_SHOVEL:
    case WC_I_IRON_SWORD: case WC_I_IRON_HOE: return 3;
    case WC_I_GOLD_PICKAXE: case WC_I_GOLD_AXE: case WC_I_GOLD_SHOVEL:
    case WC_I_GOLD_SWORD: case WC_I_GOLD_HOE: return 4;
    case WC_I_DIAMOND_PICKAXE: case WC_I_DIAMOND_AXE: case WC_I_DIAMOND_SHOVEL:
    case WC_I_DIAMOND_SWORD: case WC_I_DIAMOND_HOE: return 5;
    default: return 0;
    }
}
inline int is_tool(int id) { return tool_kind(id) != 0; }
inline int tool_durability(int id) {
    static const int d[6] = { 0, 60, 132, 251, 33, 1562 };
    return d[tool_mat(id)];
}
/* Attack damage per hit (same scale as the hand = 4 of earlier lots). */
inline int tool_damage(int id) {
    int k = tool_kind(id), m = tool_mat(id);
    if (k == 4) { static const int s[6] = { 4, 6, 7, 8, 6, 9 }; return s[m]; }
    if (k == 2) { static const int a[6] = { 4, 7, 9, 9, 7, 9 }; return a[m]; }
    if (k == 1) { static const int p[6] = { 4, 4, 5, 6, 4, 7 }; return p[m]; }
    if (k == 3) { static const int sp[6] = { 4, 3, 4, 5, 3, 6 }; return sp[m]; }
    if (k == 5) { static const int h[6] = { 4, 3, 4, 5, 3, 6 }; return h[m]; }
    return 4;
}
/* Hunger restored by eating an item (0 = not food). */
inline int food_value(int id) {
    switch (id) {
    case WC_I_BREAD: return 5;
    case WC_I_RAW_BEEF: case WC_I_RAW_PORK: return 3;
    case WC_I_COOKED_BEEF: case WC_I_COOKED_PORK: return 8;
    case WC_I_RAW_CHICKEN: return 2;
    case WC_I_COOKED_CHICKEN: return 6;
    /* lot 0.1.951: Minecraft food values of the chest and mob items */
    case WC_I_APPLE: case WC_I_ROTTEN_FLESH: return 4;
    case WC_I_CARROT: return 3;
    case WC_I_POTATO: return 1;
    default: return 0;
    }
}

/* Lot 0.1.883 (0.1.963 adds gold): armor slots (0 helmet, 1 chestplate,
 * 2 leggings, 3 boots), defense points, durability and the Protection
 * enchant level stored per worn piece. Minecraft numbers: leather 1/3/2/1,
 * iron 2/6/5/2, diamond 3/8/6/3, gold 2/5/3/1; durability 55/80/75/65,
 * 165/240/225/195, 363/528/495/429, 77/112/105/91. */
inline int armor_slot_of(int id) {
    switch (id) {
    case WC_I_LEATHER_HELMET: case WC_I_IRON_HELMET: case WC_I_DIAMOND_HELMET:
    case WC_I_GOLD_HELMET: return 0;
    case WC_I_LEATHER_CHESTPLATE: case WC_I_IRON_CHESTPLATE: case WC_I_DIAMOND_CHESTPLATE:
    case WC_I_GOLD_CHESTPLATE: return 1;
    case WC_I_LEATHER_LEGGINGS: case WC_I_IRON_LEGGINGS: case WC_I_DIAMOND_LEGGINGS:
    case WC_I_GOLD_LEGGINGS: return 2;
    case WC_I_LEATHER_BOOTS: case WC_I_IRON_BOOTS: case WC_I_DIAMOND_BOOTS:
    case WC_I_GOLD_BOOTS: return 3;
    default: return -1;
    }
}
/* Material of an armor piece: 0 leather, 1 iron, 2 diamond, 3 gold. */
inline int armor_mat_of(int id) {
    switch (id) {
    case WC_I_LEATHER_HELMET: case WC_I_LEATHER_CHESTPLATE:
    case WC_I_LEATHER_LEGGINGS: case WC_I_LEATHER_BOOTS: return 0;
    case WC_I_IRON_HELMET: case WC_I_IRON_CHESTPLATE:
    case WC_I_IRON_LEGGINGS: case WC_I_IRON_BOOTS: return 1;
    case WC_I_DIAMOND_HELMET: case WC_I_DIAMOND_CHESTPLATE:
    case WC_I_DIAMOND_LEGGINGS: case WC_I_DIAMOND_BOOTS: return 2;
    case WC_I_GOLD_HELMET: case WC_I_GOLD_CHESTPLATE:
    case WC_I_GOLD_LEGGINGS: case WC_I_GOLD_BOOTS: return 3;
    default: return -1;
    }
}
inline int armor_def(int id) {
    static const int d[4][4] = { { 1, 3, 2, 1 }, { 2, 6, 5, 2 },
                                 { 3, 8, 6, 3 }, { 2, 5, 3, 1 } };
    int s = armor_slot_of(id), m = armor_mat_of(id);
    if (s < 0 || m < 0) return 0;
    return d[m][s];
}
inline int item_max_dur(int id) {
    static const int ad[4][4] = { { 55, 80, 75, 65 }, { 165, 240, 225, 195 },
                                  { 363, 528, 495, 429 }, { 77, 112, 105, 91 } };
    int s = armor_slot_of(id);
    if (s >= 0) {
        int m = armor_mat_of(id);
        return ad[m][s];
    }
    if (id == WC_I_BOW) return 384;          /* Minecraft bow durability */
    if (id == WC_I_SHEARS) return 238;
    if (id == WC_I_SHIELD) return 336;
    return is_tool(id) ? tool_durability(id) : 0;
}
inline int is_durable(int id) {
    return is_tool(id) || id == WC_I_BOW || id == WC_I_SHEARS || id == WC_I_SHIELD ||
           armor_slot_of(id) >= 0;
}

/* Lot 0.1.893: enchantments. A stack stores every enchantment packed in one
 * int: 3 bits per enchantment (0 = absent, 1..7 = level), enchantment e at
 * bits 3*e..3*e+2. Each item class accepts the enchantments of its class:
 * bow (Power, Unbreaking), armor (Protection, Unbreaking), sword (Sharpness,
 * Knockback, Looting, Unbreaking), tools and shears (Efficiency, Unbreaking),
 * shield (Unbreaking). */
struct wc_ench_def { const char *name; int max_level; };
static inline const struct wc_ench_def *wc_ench_def_of(int e)
{
    static const struct wc_ench_def tab[WC_ENCH_N] = {
        { "Puissance", 5 }, { "Protection", 4 }, { "Efficacite", 5 },
        { "Solidite", 3 }, { "Recul", 2 }, { "Tranchant", 5 }, { "Chance", 3 },
        { "Fortune", 3 }, { "Toucher de soie", 1 },
    };
    return (e >= 0 && e < WC_ENCH_N) ? &tab[e] : 0;
}
inline int wc_ench_get(int packed, int e)
{
    if (e < 0 || e >= WC_ENCH_N) return 0;
    int l = (packed >> (3 * e)) & 7;
    const struct wc_ench_def *d = wc_ench_def_of(e);
    return l > d->max_level ? d->max_level : l;
}
inline int wc_ench_set(int packed, int e, int lvl)
{
    if (e < 0 || e >= WC_ENCH_N) return packed;
    const struct wc_ench_def *d = wc_ench_def_of(e);
    if (lvl > d->max_level) lvl = d->max_level;
    if (lvl < 0) lvl = 0;
    packed &= ~(7 << (3 * e));
    packed |= (lvl & 7) << (3 * e);
    return packed;
}
inline int wc_ench_class(int item)
{
    if (item == WC_I_BOW) return 1;
    if (armor_slot_of(item) >= 0) return 2;
    if (tool_kind(item) == 4) return 3;
    if (is_tool(item) || item == WC_I_SHEARS) return 4;
    if (item == WC_I_SHIELD) return 5;
    return 0;
}
inline int wc_ench_accepts(int item, int e)
{
    int c = wc_ench_class(item);
    if (!c) return 0;
    switch (e) {
    case WC_ENCH_POWER: return c == 1;
    case WC_ENCH_PROTECTION: return c == 2;
    case WC_ENCH_EFFICIENCY: return c == 4;
    case WC_ENCH_UNBREAKING: return c != 0;
    case WC_ENCH_KNOCKBACK: case WC_ENCH_SHARPNESS: case WC_ENCH_LOOTING: return c == 3;
    case WC_ENCH_FORTUNE: case WC_ENCH_SILK_TOUCH: return c == 4;
    default: return 0;
    }
}
/* keep only the enchantments the item accepts, at valid levels */
inline int wc_ench_valid_packed(int item, int packed)
{
    int out = 0;
    for (int e = 0; e < WC_ENCH_N; e++) {
        int l = wc_ench_get(packed, e);
        if (l > 0 && wc_ench_accepts(item, e)) out = wc_ench_set(out, e, l);
    }
    return out;
}
/* Unbreaking: in Minecraft a use costs durability with probability
 * 1/(level+1). The engine uses a deterministic sequence (the n-th wear):
 * every (L+1)-th use wears the item, the other uses are free. */
inline unsigned wc_wear_seq(void)
{
    static unsigned seq = 0;
    return seq++;
}
inline int wc_unbreaking_keeps(int lvl, unsigned seq)
{
    if (lvl <= 0) return 0;
    return (seq % (unsigned)(lvl + 1)) != 0;
}
inline int wc_sharpness_bonus(int lvl) { return lvl > 0 ? (lvl + 1) / 2 : 0; }
inline int wc_efficiency_ticks(int ticks, int lvl)
{
    if (lvl <= 0 || ticks <= 0) return ticks;
    int t = ticks / (1 + lvl * lvl);
    return t < 1 ? 1 : t;
}
/* Lot 0.1.894: Fortune multiplies an ore drop by 1..(level+1), drawn from
 * a deterministic hash h (same block, same seed = same drop). Silk Touch
 * makes these blocks drop themselves instead of their item. */
inline int wc_fortune_mult(int lvl, uint32_t h)
{
    if (lvl <= 0) return 1;
    return 1 + (int)(h % (uint32_t)(lvl + 1));
}
inline int wc_silk_touch_block(int block)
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
/* Lot 0.1.894: nether wart is replanted by using the item on soul sand. */
inline int wc_can_plant_wart(int target)
{
    return target == WC_B_SOUL_SAND;
}
inline int armor_tier_of(int id)
{
    int m = armor_mat_of(id);
    if (m < 0) return 0;
    return m == 3 ? 4 : m + 1;     /* 1 leather, 2 iron, 3 diamond, 4 gold */
}

/* Faithful player inventory: 27 storage slots then 9 hotbar slots, one stack
 * of id/count per slot, plus the remaining durability of durable stacks (0
 * for every other item), the enchant level of each stack (0 = none, else
 * Power or Protection level) and the four worn armor pieces. `sel` is the
 * selected hotbar slot (0..8). */
class Inventory {
public:
    int sid[WC_INV_SLOTS];
    int sn[WC_INV_SLOTS];
    int sdur[WC_INV_SLOTS];
    int sench[WC_INV_SLOTS];
    int aid[4];
    int adur[4];
    int aench[4];
    int sel;

    void clear() {
        for (int i = 0; i < WC_INV_SLOTS; i++) { sid[i] = 0; sn[i] = 0; sdur[i] = 0; sench[i] = 0; }
        for (int i = 0; i < 4; i++) { aid[i] = 0; adur[i] = 0; aench[i] = 0; }
        sel = 0;
    }
    void set_slot(int i, int id, int n) {
        if (i < 0 || i >= WC_INV_SLOTS) return;
        if (id <= 0 || n <= 0) { sid[i] = 0; sn[i] = 0; sdur[i] = 0; sench[i] = 0; return; }
        sid[i] = id; sn[i] = n;
        sdur[i] = is_durable(id) ? item_max_dur(id) : 0;
        sench[i] = 0;
    }
    void give_kit() {
        clear();
        /* same starting kit as before, now in real hotbar slots */
        set_slot(27, WC_B_CRAFTING_TABLE, 1);
        set_slot(28, WC_B_OAK_LOG, 7);
        set_slot(29, WC_B_TORCH, 1);
        set_slot(30, WC_I_BREAD, 2);
        set_slot(31, WC_B_COBBLESTONE, 8);
        set_slot(32, WC_I_COAL, 2);
        set_slot(33, WC_B_IRON_ORE, 2);
        set_slot(34, WC_B_SAND, 2);
    }
    int count(int id) const {
        int t = 0;
        for (int i = 0; i < WC_INV_SLOTS; i++) if (sid[i] == id) t += sn[i];
        return t;
    }
    int room_for(int id) const {
        int r = 0, cap = stack_max(id);
        for (int i = 0; i < WC_INV_SLOTS; i++) {
            if (sid[i] == id && sn[i] < cap) r += cap - sn[i];
            else if (sid[i] == 0 || sn[i] == 0) r += cap;
        }
        return r;
    }
    /* add items: merge into matching stacks, then fill empty slots; returns
     * the number that could not fit (0 when everything fit) */
    int give(int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0) return n;
        int cap = stack_max(id);
        for (int i = 0; i < WC_INV_SLOTS && n > 0; i++) {
            if (sid[i] == id && sn[i] > 0 && sn[i] < cap) {
                int put = cap - sn[i];
                if (put > n) put = n;
                sn[i] += put; n -= put;
            }
        }
        for (int i = 0; i < WC_INV_SLOTS && n > 0; i++) {
            if (sid[i] == 0 || sn[i] == 0) {
                int put = n > cap ? cap : n;
                sid[i] = id; sn[i] = put; n -= put;
                sdur[i] = is_durable(id) ? item_max_dur(id) : 0;
                sench[i] = 0;
            }
        }
        return n;
    }
    /* add n items into an empty slot keeping durability and enchantments
     * (lot 0.1.893: the item leaving the enchanting table) */
    int give_kept(int id, int n, int dur, int ench) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0) return n;
        for (int i = 0; i < WC_INV_SLOTS; i++) {
            if (sid[i] == 0 || sn[i] == 0) {
                sid[i] = id; sn[i] = n;
                sdur[i] = is_durable(id) ? (dur > 0 ? dur : item_max_dur(id)) : 0;
                sench[i] = is_durable(id) ? ench : 0;
                return 0;
            }
        }
        return n;
    }
    bool take(int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0 || count(id) < n) return false;
        for (int i = 0; i < WC_INV_SLOTS && n > 0; i++) {
            if (sid[i] != id || sn[i] <= 0) continue;
            int take_n = sn[i] < n ? sn[i] : n;
            sn[i] -= take_n; n -= take_n;
            if (sn[i] == 0) { sid[i] = 0; sdur[i] = 0; sench[i] = 0; }
        }
        return true;
    }
    bool take_slot(int i, int n) {
        if (i < 0 || i >= WC_INV_SLOTS || n <= 0 || sn[i] < n) return false;
        sn[i] -= n;
        if (sn[i] <= 0) { sn[i] = 0; sid[i] = 0; sdur[i] = 0; sench[i] = 0; }
        return true;
    }
    /* wear the selected durable item by n points; returns 1 when it breaks
     * and the stack is removed */
    int wear_selected(int n) {
        int i = 27 + sel;
        if (!is_durable(sid[i])) return 0;
        int ub = wc_ench_get(sench[i], WC_ENCH_UNBREAKING);
        if (ub > 0 && wc_unbreaking_keeps(ub, wc_wear_seq())) return 0;
        if (sdur[i] <= 0) sdur[i] = item_max_dur(sid[i]);
        sdur[i] -= n;
        if (sdur[i] > 0) return 0;
        sn[i]--;
        sdur[i] = sn[i] > 0 ? item_max_dur(sid[i]) : 0;
        if (sn[i] <= 0) { sn[i] = 0; sid[i] = 0; sench[i] = 0; }
        return 1;
    }
    /* armor: total defense points, total Protection EPF (each level = 1 EPF,
     * 4% less damage, max 80% like Minecraft) and one durability point on
     * every worn piece (returns the number of pieces that broke) */
    int armor_points() const {
        int p = 0;
        for (int i = 0; i < 4; i++) if (aid[i] > 0 && adur[i] != 0) p += armor_def(aid[i]);
        return p;
    }
    int armor_epf() const {
        int p = 0;
        for (int i = 0; i < 4; i++)
            if (aid[i] > 0 && adur[i] != 0) p += wc_ench_get(aench[i], WC_ENCH_PROTECTION);
        return p > 20 ? 20 : p;
    }
    int wear_armor(int n) {
        int broke = 0;
        for (int i = 0; i < 4; i++) {
            if (aid[i] <= 0) continue;
            int ub = wc_ench_get(aench[i], WC_ENCH_UNBREAKING);
            if (ub > 0 && wc_unbreaking_keeps(ub, wc_wear_seq())) continue;
            if (adur[i] <= 0) adur[i] = item_max_dur(aid[i]);
            adur[i] -= n;
            if (adur[i] <= 0) {
                aid[i] = 0; adur[i] = 0; aench[i] = 0; broke++;
            }
        }
        return broke;
    }
    int hotbar_item(int i) const { return (i >= 0 && i < 9) ? sid[27 + i] : 0; }
    int hotbar_count(int i) const { return (i >= 0 && i < 9) ? sn[27 + i] : 0; }
    int selected_item() const { return hotbar_item(sel); }
    int selected_count() const { return hotbar_count(sel); }
    void select(int slot) { if (slot >= 0 && slot < 9) sel = slot; }
    void wheel(int dir) {
        sel = (sel + dir) % 9;
        if (sel < 0) sel += 9;
    }
    /* index of the n-th non-empty slot, -1 when there is none (legacy helper) */
    int owned_nth(int n) const {
        for (int i = 0; i < WC_INV_SLOTS; i++)
            if (sid[i] > 0) { if (n == 0) return i; n--; }
        return -1;
    }
};

class Crafting {
public:
    Recipe r[WC_RECIPE_N];
    int n;

    void init() {
        n = 0;
        /* shapeless: any one log gives 4 planks */
        add_shapeless("Planches", WC_B_PLANKS, 4, WC_B_OAK_LOG, 1);
        add_shapeless("Planches de bouleau", WC_B_PLANKS_BIRCH, 4, WC_B_BIRCH_LOG, 1);
        add_shapeless("Planches de sapin", WC_B_PLANKS_SPRUCE, 4, WC_B_SPRUCE_LOG, 1);
        add_shapeless("Planches d'acacia", WC_B_PLANKS_ACACIA, 4, WC_B_ACACIA_LOG, 1);
        /* faithful shapes, row-major 3x3 */
        { int p[9] = { WC_B_PLANKS, 0, 0, WC_B_PLANKS, 0, 0, 0, 0, 0 };
          add_shaped("Bâtons", WC_I_STICK, 4, p); }
        { int p[9] = { WC_B_PLANKS, WC_B_PLANKS, 0, WC_B_PLANKS, WC_B_PLANKS, 0, 0, 0, 0 };
          add_shaped("Table de craft", WC_B_CRAFTING_TABLE, 1, p); }
        { int p[9] = { 0, WC_I_COAL, 0, 0, WC_I_STICK, 0, 0, 0, 0 };
          add_shaped("Torche", WC_B_TORCH, 4, p); }
        { int p[9] = { WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
          add_shaped("Pioche en bois", WC_I_WOOD_PICKAXE, 1, p); }
        /* lot 0.1.807: the three better pickaxes, same shape, Minecraft tiers */
        { int p[9] = { WC_B_COBBLESTONE, WC_B_COBBLESTONE, WC_B_COBBLESTONE, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
          add_shaped("Pioche en pierre", WC_I_STONE_PICKAXE, 1, p); }
        { int p[9] = { WC_I_IRON_INGOT, WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
          add_shaped("Pioche en fer", WC_I_IRON_PICKAXE, 1, p); }
        { int p[9] = { WC_I_DIAMOND, WC_I_DIAMOND, WC_I_DIAMOND, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
          add_shaped("Pioche en diamant", WC_I_DIAMOND_PICKAXE, 1, p); }
        { int p[9] = { WC_B_PLANKS, 0, 0, 0, WC_B_PLANKS, 0, 0, 0, WC_I_STICK };
          add_shaped("Épée en bois", WC_I_WOOD_SWORD, 1, p); }
        /* lot 0.1.810: all Minecraft tools. For every material: sword (two
         * diagonal ingots and a stick), axe (two on top, one left, two
         * sticks), shovel (one on top, two sticks), hoe (two on top, two
         * sticks), gold pickaxe; bread from three wheat. */
        {
            static const int tmat[5] = { WC_B_PLANKS, WC_B_COBBLESTONE, WC_I_IRON_INGOT,
                                         WC_I_GOLD_INGOT, WC_I_DIAMOND };
            static const int sword[5] = { 0, WC_I_STONE_SWORD, WC_I_IRON_SWORD,
                                          WC_I_GOLD_SWORD, WC_I_DIAMOND_SWORD };
            static const int axe[5] = { WC_I_WOOD_AXE, WC_I_STONE_AXE, WC_I_IRON_AXE,
                                        WC_I_GOLD_AXE, WC_I_DIAMOND_AXE };
            static const int shovel[5] = { WC_I_WOOD_SHOVEL, WC_I_STONE_SHOVEL, WC_I_IRON_SHOVEL,
                                           WC_I_GOLD_SHOVEL, WC_I_DIAMOND_SHOVEL };
            static const int hoe[5] = { WC_I_WOOD_HOE, WC_I_STONE_HOE, WC_I_IRON_HOE,
                                        WC_I_GOLD_HOE, WC_I_DIAMOND_HOE };
            static const char *const mn[5] = { "bois", "pierre", "fer", "or", "diamant" };
            static const char *const sn[4] = { "Épée en pierre", "Épée en fer",
                                               "Épée en or", "Épée en diamant" };
            static const char *const an[5] = { "Hache en bois", "Hache en pierre", "Hache en fer",
                                               "Hache en or", "Hache en diamant" };
            static const char *const pn[5] = { "Pelle en bois", "Pelle en pierre", "Pelle en fer",
                                               "Pelle en or", "Pelle en diamant" };
            static const char *const hn[5] = { "Houe en bois", "Houe en pierre", "Houe en fer",
                                               "Houe en or", "Houe en diamant" };
            for (int m = 0; m < 5; m++) {
                int M = tmat[m];
                int p[9] = { M, 0, 0, 0, M, 0, 0, 0, WC_I_STICK };
                if (sword[m]) add_shaped(sn[m - 1], sword[m], 1, p);
                int p2[9] = { M, M, 0, M, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
                add_shaped(an[m], axe[m], 1, p2);
                int p3[9] = { 0, M, 0, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
                add_shaped(pn[m], shovel[m], 1, p3);
                int p4[9] = { M, M, 0, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
                add_shaped(hn[m], hoe[m], 1, p4);
                (void)mn;
            }
            { int p[9] = { WC_I_GOLD_INGOT, WC_I_GOLD_INGOT, WC_I_GOLD_INGOT,
                          0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
              add_shaped("Pioche en or", WC_I_GOLD_PICKAXE, 1, p); }
            { int p[9] = { WC_I_WHEAT, WC_I_WHEAT, WC_I_WHEAT, 0, 0, 0, 0, 0, 0 };
              add_shaped("Pain", WC_I_BREAD, 1, p); }
        }
        { int p[9] = { WC_B_COBBLESTONE, WC_B_COBBLESTONE, WC_B_COBBLESTONE,
                       WC_B_COBBLESTONE, 0, WC_B_COBBLESTONE,
                       WC_B_COBBLESTONE, WC_B_COBBLESTONE, WC_B_COBBLESTONE };
          add_shaped("Four", WC_B_FURNACE, 1, p); }
        { int p[9] = { WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS,
                       WC_B_PLANKS, 0, WC_B_PLANKS,
                       WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS };
          add_shaped("Coffre", WC_B_CHEST, 1, p); }
        { int p[9] = { WC_B_PLANKS, WC_B_PLANKS, 0, WC_B_PLANKS, WC_B_PLANKS, 0, WC_B_PLANKS, WC_B_PLANKS, 0 };
          add_shaped("Porte", WC_B_DOOR, 3, p); }
        /* lot 0.1.669: slabs (3 in a row -> 6, bottom half), stairs (the L
         * pattern -> 4), doors of the other woods, bed, bucket */
        {
            static const int slab_in[8] = { WC_B_STONE, WC_B_COBBLESTONE, WC_B_SANDSTONE, WC_B_BRICK,
                                            WC_B_PLANKS, WC_B_PLANKS_BIRCH, WC_B_PLANKS_SPRUCE, WC_B_PLANKS_ACACIA };
            static const char *const slab_name[8] = { "Dalle en pierre", "Dalle en cobblestone",
                "Dalle en grès", "Dalle en briques", "Dalle en chêne", "Dalle en bouleau",
                "Dalle en sapin", "Dalle en acacia" };
            for (int m = 0; m < 8; m++) {
                int p[9] = { slab_in[m], slab_in[m], slab_in[m], 0, 0, 0, 0, 0, 0 };
                add_shaped(slab_name[m], WC_B_SLAB_BASE + m * 2, 6, p);
            }
        }
        {
            static const int smat[7] = { 0, 1, 3, 4, 5, 6, 7 };   /* slab material indices */
            static const int slab_in[8] = { WC_B_STONE, WC_B_COBBLESTONE, WC_B_SANDSTONE, WC_B_BRICK,
                                            WC_B_PLANKS, WC_B_PLANKS_BIRCH, WC_B_PLANKS_SPRUCE, WC_B_PLANKS_ACACIA };
            static const char *const st_name[7] = { "Escalier en pierre", "Escalier en cobblestone",
                "Escalier en briques", "Escalier en chêne", "Escalier en bouleau",
                "Escalier en sapin", "Escalier en acacia" };
            /* the L pattern, any of its four corners (like Minecraft's
             * mirrored shaped recipes): 4 recipes per material */
            static const int corner[4][9] = {
                { 1, 0, 0, 1, 1, 0, 1, 1, 1 }, { 0, 0, 1, 0, 1, 1, 1, 1, 1 },
                { 1, 1, 1, 1, 1, 0, 1, 0, 0 }, { 1, 1, 1, 0, 1, 1, 0, 0, 1 },
            };
            for (int m = 0; m < 7; m++) {
                int b = slab_in[smat[m]];
                for (int c = 0; c < 4; c++) {
                    int p[9];
                    for (int i = 0; i < 9; i++) p[i] = corner[c][i] ? b : 0;
                    add_shaped(st_name[m], WC_B_STAIRS_BASE + m * 8, 4, p);
                }
            }
        }
        { int p[9] = { WC_B_PLANKS_BIRCH, WC_B_PLANKS_BIRCH, 0, WC_B_PLANKS_BIRCH, WC_B_PLANKS_BIRCH, 0,
                       WC_B_PLANKS_BIRCH, WC_B_PLANKS_BIRCH, 0 };
          add_shaped("Porte en bouleau", WC_B_BIRCH_DOOR, 3, p); }
        { int p[9] = { WC_B_PLANKS_SPRUCE, WC_B_PLANKS_SPRUCE, 0, WC_B_PLANKS_SPRUCE, WC_B_PLANKS_SPRUCE, 0,
                       WC_B_PLANKS_SPRUCE, WC_B_PLANKS_SPRUCE, 0 };
          add_shaped("Porte en sapin", WC_B_SPRUCE_DOOR, 3, p); }
        { int p[9] = { WC_B_PLANKS_ACACIA, WC_B_PLANKS_ACACIA, 0, WC_B_PLANKS_ACACIA, WC_B_PLANKS_ACACIA, 0,
                       WC_B_PLANKS_ACACIA, WC_B_PLANKS_ACACIA, 0 };
          add_shaped("Porte en acacia", WC_B_ACACIA_DOOR, 3, p); }
        { int p[9] = { WC_B_WHITE_WOOL, WC_B_WHITE_WOOL, WC_B_WHITE_WOOL,
                       WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS, 0, 0, 0 };
          add_shaped("Lit", WC_B_BED_BASE, 1, p); }
        { int p[9] = { WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, 0, 0, 0, 0 };
          add_shaped("Seau", WC_I_BUCKET, 1, p); }
        /* lot 0.1.801: redstone. Stick over cobblestone gives a lever,
         * stick under redstone gives a redstone torch, six iron ingots in two
         * columns give three iron doors (like Minecraft). */
        { int p[9] = { 0, WC_I_STICK, 0, 0, WC_B_COBBLESTONE, 0, 0, 0, 0 };
          add_shaped("Levier", WC_B_LEVER_OFF, 1, p); }
        { int p[9] = { 0, WC_B_REDSTONE_ORE, 0, 0, WC_I_STICK, 0, 0, 0, 0 };
          add_shaped("Torche de redstone", WC_B_REDSTONE_TORCH, 1, p); }
        { int p[9] = { WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0,
                       WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0 };
          add_shaped("Porte en fer", WC_B_IRON_DOOR, 3, p); }
        /* lot 0.1.831: flint and steel (shapeless: one iron ingot and one
         * flint, like Minecraft) lights a Nether portal */
        {
            if (n < WC_RECIPE_N) {
                Recipe &q = r[n++];
                q.name = "Briquet"; q.out_id = WC_I_FLINT_AND_STEEL; q.out_count = 1;
                q.shaped = 0;
                for (int i = 0; i < 9; i++) q.pat[i] = 0;
                q.need_n = 2;
                q.need_id[0] = WC_I_IRON_INGOT; q.need_count[0] = 1;
                q.need_id[1] = WC_I_FLINT; q.need_count[1] = 1;
                q.need_id[2] = 0; q.need_count[2] = 0;
                q.table_only = 0;
            }
        }
        /* lot 0.1.877: bow (3 sticks in a curve, 3 string in a column, both
         * orientations like Minecraft), arrows (flint above stick above
         * feather, 4 arrows) and white wool from four string (shapeless). */
        { int p[9] = { 0, WC_I_STICK, WC_I_STRING, WC_I_STICK, 0, WC_I_STRING,
                       0, WC_I_STICK, WC_I_STRING };
          add_shaped("Arc", WC_I_BOW, 1, p); }
        { int p[9] = { WC_I_STRING, WC_I_STICK, 0, WC_I_STRING, 0, WC_I_STICK,
                       WC_I_STRING, WC_I_STICK, 0 };
          add_shaped("Arc", WC_I_BOW, 1, p); }
        { int p[9] = { 0, WC_I_FLINT, 0, 0, WC_I_STICK, 0, 0, WC_I_FEATHER, 0 };
          add_shaped("Flèches", WC_I_ARROW, 4, p); }
        add_shapeless("Laine blanche", WC_B_WHITE_WOOL, 1, WC_I_STRING, 4);
        /* lot 0.1.883: blaze powder from a blaze rod, shears, shield, the
         * leather, iron and diamond armor sets and the enchanting table.
         * Shapes are the Minecraft ones. */
        add_shapeless("Poudre de Blaze", WC_I_BLAZE_POWDER, 2, WC_I_BLAZE_ROD, 1);
        { int p[9] = { 0, WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, 0, 0, 0, 0, 0 };
          add_shaped("Cisailles", WC_I_SHEARS, 1, p); }
        { int p[9] = { WC_B_PLANKS, WC_I_IRON_INGOT, WC_B_PLANKS,
                       WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS,
                       0, WC_B_PLANKS, 0 };
          add_shaped("Bouclier", WC_I_SHIELD, 1, p); }
        { int p[9] = { 0, WC_I_BOOK, 0, WC_I_DIAMOND, WC_B_OBSIDIAN, WC_I_DIAMOND,
                       WC_B_OBSIDIAN, WC_B_OBSIDIAN, WC_B_OBSIDIAN };
          add_shaped("Table d'enchantement", WC_B_ENCHANTING_TABLE, 1, p); }
        static const int amat[4] = { WC_I_LEATHER, WC_I_IRON_INGOT, WC_I_DIAMOND, WC_I_GOLD_INGOT };
        static const int ahelm[4] = { WC_I_LEATHER_HELMET, WC_I_IRON_HELMET, WC_I_DIAMOND_HELMET, WC_I_GOLD_HELMET };
        static const int achest[4] = { WC_I_LEATHER_CHESTPLATE, WC_I_IRON_CHESTPLATE, WC_I_DIAMOND_CHESTPLATE, WC_I_GOLD_CHESTPLATE };
        static const int alegs[4] = { WC_I_LEATHER_LEGGINGS, WC_I_IRON_LEGGINGS, WC_I_DIAMOND_LEGGINGS, WC_I_GOLD_LEGGINGS };
        static const int aboots[4] = { WC_I_LEATHER_BOOTS, WC_I_IRON_BOOTS, WC_I_DIAMOND_BOOTS, WC_I_GOLD_BOOTS };
        static const char *const aname[4][4] = {
            { "Casque en cuir", "Tunique en cuir", "Pantalon en cuir", "Bottes en cuir" },
            { "Casque en fer", "Plastron en fer", "Jambières en fer", "Bottes en fer" },
            { "Casque en diamant", "Plastron en diamant", "Jambières en diamant", "Bottes en diamant" },
            { "Casque en or", "Plastron en or", "Jambières en or", "Bottes en or" },
        };
        for (int m = 0; m < 4; m++) {
            int mm = amat[m];
            { int p[9] = { mm, mm, mm, mm, 0, mm, 0, 0, 0 };
              add_shaped(aname[m][0], ahelm[m], 1, p); }
            { int p[9] = { mm, 0, mm, mm, mm, mm, mm, mm, mm };
              add_shaped(aname[m][1], achest[m], 1, p); }
            { int p[9] = { mm, mm, mm, mm, 0, mm, mm, 0, mm };
              add_shaped(aname[m][2], alegs[m], 1, p); }
            { int p[9] = { mm, 0, mm, mm, 0, mm, 0, 0, 0 };  /* boots: 3 wide, 2 tall */
              add_shaped(aname[m][3], aboots[m], 1, p); }
        }
        /* lot 0.1.944: brewing stand (blaze rod over three stone, like the
         * Minecraft recipe with smooth stone) and glass bottles (3 glass in a
         * V give 3 bottles, like Minecraft). */
        { int p[9] = { 0, WC_I_BLAZE_ROD, 0, WC_B_STONE, WC_B_STONE, WC_B_STONE, 0, 0, 0 };
          add_shaped("Alambic", WC_B_BREWING_STAND, 1, p); }
        { int p[9] = { WC_B_GLASS, 0, WC_B_GLASS, 0, WC_B_GLASS, 0, 0, 0, 0 };
          add_shaped("Fioles en verre", WC_I_GLASS_BOTTLE, 3, p); }
    }
    void add_shapeless(const char *name, int out, int outn, int id, int cnt) {
        if (n >= WC_RECIPE_N) return;
        Recipe &q = r[n++];
        q.name = name; q.out_id = out; q.out_count = outn; q.shaped = 0;
        for (int i = 0; i < 9; i++) q.pat[i] = 0;
        q.need_n = 1; q.need_id[0] = id; q.need_count[0] = cnt;
        q.need_id[1] = q.need_count[1] = q.need_id[2] = q.need_count[2] = 0;
        q.table_only = 0;
    }
    void add_shaped(const char *name, int out, int outn, const int p[9]) {
        if (n >= WC_RECIPE_N) return;
        Recipe &q = r[n++];
        q.name = name; q.out_id = out; q.out_count = outn; q.shaped = 1;
        int minx = 3, maxx = -1, miny = 3, maxy = -1;
        for (int i = 0; i < 9; i++) {
            q.pat[i] = p[i];
            if (p[i]) {
                int x = i % 3, y = i / 3;
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
        q.need_n = 0;
        for (int i = 0; i < 3; i++) { q.need_id[i] = 0; q.need_count[i] = 0; }
        int w = maxx - minx + 1, h = maxy - miny + 1;
        q.table_only = (w > 2 || h > 2) ? 1 : 0;
    }
    /* Match the grid against every recipe. For a shaped recipe the occupied
     * cells are cropped to their bounding box and compared with the recipe
     * pattern cropped the same way, so each stack must count 1. A shapeless
     * recipe needs the exact multiset of items. */
    bool match_grid(const int *gid, const int *gn, int size,
                    int *out_id, int *out_n, int *rec_idx) const {
        int gminx = size, gmaxx = -1, gminy = size, gmaxy = -1, gcells = 0;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                int k = y * 3 + x;
                if (gid[k] > 0 && gn[k] > 0) {
                    gcells++;
                    if (x < gminx) gminx = x;
                    if (x > gmaxx) gmaxx = x;
                    if (y < gminy) gminy = y;
                    if (y > gmaxy) gmaxy = y;
                }
            }
        if (gcells == 0) return false;
        int gw = gmaxx - gminx + 1, gh = gmaxy - gminy + 1;
        for (int ri = 0; ri < n; ri++) {
            const Recipe &q = r[ri];
            if (q.table_only && size < 3) continue;
            if (q.shaped) {
                int rminx = 3, rmaxx = -1, rminy = 3, rmaxy = -1, rcells = 0;
                for (int i = 0; i < 9; i++)
                    if (q.pat[i]) {
                        rcells++;
                        int x = i % 3, y = i / 3;
                        if (x < rminx) rminx = x;
                        if (x > rmaxx) rmaxx = x;
                        if (y < rminy) rminy = y;
                        if (y > rmaxy) rmaxy = y;
                    }
                if (gcells != rcells) continue;
                int rw = rmaxx - rminx + 1, rh = rmaxy - rminy + 1;
                if (gw != rw || gh != rh) continue;
                /* the grid is cropped to its bounding box, so a recipe drawn
                 * anywhere in the 3x3 grid matches; the pattern is also tried
                 * mirrored left-right, like Minecraft's shaped recipes (left
                 * and right handed axes, swords and stairs) */
                bool ok = false;
                for (int mirror = 0; mirror < 2 && !ok; mirror++) {
                    bool m = true;
                    for (int y = 0; y < gh && m; y++)
                        for (int x = 0; x < gw; x++) {
                            int gk = (gminy + y) * 3 + (gminx + x);
                            int rx = mirror ? (rminx + rw - 1 - x) : (rminx + x);
                            int want = q.pat[(rminy + y) * 3 + rx];
                            if (want) {
                                if (gid[gk] != want || gn[gk] != 1) { m = false; break; }
                            } else if (gid[gk] > 0 && gn[gk] > 0) { m = false; break; }
                        }
                    if (m) ok = true;
                }
                if (!ok) continue;
                if (out_id) *out_id = q.out_id;
                if (out_n) *out_n = q.out_count;
                if (rec_idx) *rec_idx = ri;
                return true;
            } else {
                if (gcells != q.need_n) continue;
                bool ok = true;
                for (int s = 0; s < q.need_n && ok; s++) {
                    bool found = false;
                    for (int k = 0; k < 9; k++)
                        if (gid[k] == q.need_id[s] && gn[k] >= q.need_count[s]) { found = true; break; }
                    if (!found) ok = false;
                }
                /* no extra stack of another item may sit in the grid */
                if (ok) {
                    for (int k = 0; k < 9 && ok; k++) {
                        if (gid[k] <= 0 || gn[k] <= 0) continue;
                        bool known = false;
                        for (int s = 0; s < q.need_n; s++)
                            if (gid[k] == q.need_id[s] && gn[k] >= q.need_count[s]) { known = true; break; }
                        if (!known) ok = false;
                    }
                }
                if (!ok) continue;
                if (out_id) *out_id = q.out_id;
                if (out_n) *out_n = q.out_count;
                if (rec_idx) *rec_idx = ri;
                return true;
            }
        }
        return false;
    }
    /* consume the ingredients of recipe ri from the grid */
    void take_grid(int *gid, int *gn, int size, int ri, const int *orig_id, const int *orig_n) const {
        if (ri < 0 || ri >= n) return;
        const Recipe &q = r[ri];
        if (q.shaped) {
            for (int k = 0; k < 9; k++)
                if (gid[k] > 0 && gn[k] > 0) {
                    gn[k]--;
                    if (gn[k] <= 0) { gn[k] = 0; gid[k] = 0; }
                }
        } else {
            for (int s = 0; s < q.need_n; s++)
                for (int k = 0; k < 9; k++)
                    if (gid[k] == q.need_id[s] && gn[k] >= q.need_count[s]) {
                        gn[k] -= q.need_count[s];
                        if (gn[k] <= 0) { gn[k] = 0; gid[k] = 0; }
                        break;
                    }
        }
        (void)size; (void)orig_id; (void)orig_n;
    }
    int available(const Inventory &inv, int table) const {
        int c = 0;
        for (int i = 0; i < n; i++) {
            if (!table && r[i].table_only) continue;
            bool ok = true;
            if (r[i].shaped) {
                int cnt[WC_ITEM_COUNT]; (void)cnt;
                /* count needed items of the shape */
                for (int k = 0; k < 9 && ok; k++) {
                    int id = r[i].pat[k];
                    if (!id) continue;
                    int need = 0;
                    for (int j = 0; j < 9; j++) if (r[i].pat[j] == id) need++;
                    if (inv.count(id) < need) ok = false;
                }
            } else {
                for (int s = 0; s < r[i].need_n; s++)
                    if (inv.count(r[i].need_id[s]) < r[i].need_count[s]) ok = false;
            }
            if (ok) c++;
        }
        return c;
    }
};

/* Chest: 27 real slots, each a stack of id/count. */
class ChestStore {
public:
    int sid[WC_CHEST_N];
    int sn[WC_CHEST_N];
    /* lot 0.1.951: durability of the tools stored in the chest (0 for
     * every other item); chest tools keep their wear while moved in and
     * out of the chest */
    int sdur[WC_CHEST_N];
    void clear() {
        for (int i = 0; i < WC_CHEST_N; i++) { sid[i] = 0; sn[i] = 0; sdur[i] = 0; }
    }
    int count(int id) const {
        int t = 0;
        for (int i = 0; i < WC_CHEST_N; i++) if (sid[i] == id) t += sn[i];
        return t;
    }
    int total() const {
        int t = 0;
        for (int i = 0; i < WC_CHEST_N; i++) t += sn[i];
        return t;
    }
};

/* Furnace: input slot (only smeltable items), fuel slot (coal), progress and
 * an output slot that holds the smelted items until the player takes them. */
#define WC_COOK_TICKS 150
class Furnace {
public:
    int in_id, in_n;
    int fuel;             /* items left to cook with the fuel loaded */
    int progress;         /* ticks toward the current item */
    int smelted;          /* total items produced */
    int out_id, out_n;    /* output slot */
    void clear() { in_id = 0; in_n = 0; fuel = 0; progress = 0; smelted = 0; out_id = 0; out_n = 0; }
    static int result_of(int id) {
        switch (id) {
        case WC_B_IRON_ORE: return WC_I_IRON_INGOT;
        case WC_B_GOLD_ORE: return WC_I_GOLD_INGOT;
        case WC_B_SAND: return WC_B_GLASS;
        case WC_B_COBBLESTONE: return WC_B_STONE;
        case WC_I_RAW_BEEF: return WC_I_COOKED_BEEF;
        case WC_I_RAW_PORK: return WC_I_COOKED_PORK;
        case WC_I_RAW_CHICKEN: return WC_I_COOKED_CHICKEN;
        default: return 0;
        }
    }
    static int fuel_of(int id) { return id == WC_I_COAL ? 8 : 0; }
    /* put `n` items of the cursor stack into the input slot; returns moved */
    int deposit_stack(int id, int n) {
        if (!result_of(id) || n <= 0) return 0;
        if (in_n > 0 && in_id != id) return 0;
        int room = WC_STACK_MAX - in_n;
        int moved = n < room ? n : room;
        if (moved <= 0) return 0;
        in_id = id; in_n += moved;
        return moved;
    }
    /* put `n` fuel items from the cursor stack into the fuel slot */
    int add_fuel_items(int id, int n) {
        if (!fuel_of(id) || n <= 0) return 0;
        if (fuel >= 64) return 0;
        int moved = 0;
        while (moved < n && fuel < 64) { fuel += fuel_of(id); moved++; }
        return moved;
    }
    /* advance cooking; cooked items go to the output slot. Never emits more
     * than the output stack can hold (64). Returns items produced. */
    int tick_to_out(int steps) {
        int made = 0;
        while (steps > 0 && in_n > 0 && fuel > 0) {
            int out = result_of(in_id);
            if (!out) break;
            if (out_id != 0 && out_id != out) break;
            if (out_n >= WC_STACK_MAX) break;
            int need = WC_COOK_TICKS - progress;
            if (steps < need) { progress += steps; break; }
            steps -= need; progress = 0;
            in_n--; fuel--; smelted++;
            out_id = out; out_n++;
            if (in_n == 0) in_id = 0;
            made++;
        }
        return made;
    }
};

/* Mining rules (lot 0.1.807): hard = block hardness, tool 0 = hand,
 * 1 = wood, 2 = stone, 3 = iron, 4 = diamond pickaxe. A hard block (>= 8)
 * is dug faster with a pickaxe (wood x3, stone x5, iron x8, diamond x12,
 * Minecraft ratios); soft blocks keep the hand speed. Result is in 100 Hz
 * ticks, -1 for unbreakable blocks. */
inline int mine_tool_of(int item) {
    if (tool_kind(item) != 1) return 0;
    switch (tool_mat(item)) {
    case 1: case 4: return 1;      /* wood and gold mine at harvest level 1 */
    case 2: return 2;
    case 3: return 3;
    case 5: return 4;
    default: return 0;
    }
}
inline int mine_ticks(int hard, int tool) {
    if (hard < 0) return -1;
    int t = hard * 6;
    if (hard >= 8 && tool > 0) {
        int div = tool == 1 ? 3 : tool == 2 ? 5 : tool == 3 ? 8 : 12;
        t = t / div;
    }
    if (t < 4) t = 4;
    return t;
}
/* Block family for tool speed (lot 0.1.810): 2 wood (axe), 3 ground
 * (shovel: dirt, grass, sand, gravel, snow, farmland), 4 leaves and crops
 * (sword). 0 = no bonus beyond the pickaxe rule. */
inline int block_mine_class(int b) {
    switch (b) {
    case WC_B_OAK_LOG: case WC_B_BIRCH_LOG: case WC_B_SPRUCE_LOG: case WC_B_ACACIA_LOG:
    case WC_B_PLANKS: case WC_B_PLANKS_BIRCH: case WC_B_PLANKS_SPRUCE: case WC_B_PLANKS_ACACIA:
    case WC_B_CRAFTING_TABLE: case WC_B_CHEST: case WC_B_BOOKSHELF:
    case WC_B_DOOR: case WC_B_DOOR_UP: case WC_B_DOOR_OPEN: case WC_B_DOOR_UP_OPEN:
    case WC_B_BIRCH_DOOR: case WC_B_BIRCH_DOOR_UP: case WC_B_BIRCH_DOOR_OPEN: case WC_B_BIRCH_DOOR_UP_OPEN:
    case WC_B_SPRUCE_DOOR: case WC_B_SPRUCE_DOOR_UP: case WC_B_SPRUCE_DOOR_OPEN: case WC_B_SPRUCE_DOOR_UP_OPEN:
    case WC_B_ACACIA_DOOR: case WC_B_ACACIA_DOOR_UP: case WC_B_ACACIA_DOOR_OPEN: case WC_B_ACACIA_DOOR_UP_OPEN:
    case WC_B_BED_BASE: case WC_B_BED_BASE + 1: case WC_B_BED_BASE + 2: case WC_B_BED_BASE + 3:
    case WC_B_BED_BASE + 4: case WC_B_BED_BASE + 5: case WC_B_BED_BASE + 6: case WC_B_BED_BASE + 7:
        return 2;
    case WC_B_GRASS: case WC_B_DIRT: case WC_B_SAND: case WC_B_GRAVEL:
    case WC_B_SNOW: case WC_B_FARMLAND:
        return 3;
    case WC_B_OAK_LEAVES: case WC_B_BIRCH_LEAVES: case WC_B_SPRUCE_LEAVES: case WC_B_ACACIA_LEAVES:
    case WC_B_TALL_GRASS: case WC_B_FLOWER:
    case WC_B_WHEAT_0: case WC_B_WHEAT_1: case WC_B_WHEAT_2: case WC_B_WHEAT_3:
        return 4;
    default:
        return 0;
    }
}
/* Mining time in 100 Hz ticks with the held item: pickaxe on hard blocks,
 * axe on wood, shovel on ground, sword on leaves and crops (Minecraft
 * ratios per material). Gold is fast but weak, diamond fast and strong. */
inline int mine_ticks_item(int block, int hard, int item) {
    if (hard < 0) return -1;
    int t = hard * 6;
    int kind = tool_kind(item), mat = tool_mat(item);
    int cls = block_mine_class(block);
    if (kind == 1 && hard >= 8) {
        static const int div[6] = { 1, 3, 5, 8, 12, 12 };
        t = t / div[mat];
    } else if (kind == 2 && cls == 2) {
        static const int div[6] = { 1, 2, 4, 6, 12, 8 };
        t = t / div[mat];
    } else if (kind == 3 && cls == 3) {
        static const int div[6] = { 1, 2, 3, 4, 8, 6 };
        t = t / div[mat];
    } else if (kind == 4 && cls == 4) {
        t = t / 2;
    }
    if (t < 4) t = 4;
    return t;
}
/* Pickaxe tier a block needs to drop its item (Minecraft rule): 0 none,
 * 1 wood pickaxe, 2 stone pickaxe, 3 iron pickaxe. A weaker tool still
 * breaks the block, slowly, but nothing drops. */
inline int mine_require(int block) {
    switch (block) {
    case WC_B_STONE: case WC_B_COBBLESTONE: case WC_B_COAL_ORE: case WC_B_SANDSTONE:
        return 1;
    case WC_B_IRON_ORE: case WC_B_GOLD_ORE:
        return 2;
    case WC_B_DIAMOND_ORE: case WC_B_REDSTONE_ORE:
        return 3;
    case WC_B_OBSIDIAN:
        return 4;               /* diamond pickaxe only, like Minecraft */
    case WC_B_NETHER_QUARTZ_ORE: case WC_B_NETHER_BRICKS: case WC_B_NETHER_BRICK_FENCE:
    case WC_B_NETHER_WART:
        return 1;
    case WC_B_LAPIS_ORE:
        return 2;               /* stone pickaxe, like Minecraft */
    default:
        return 0;
    }
}

/* Lot 0.1.944: potions and brewing stand.
 * Effect ids: 0 none, 1 instant healing, 2 strength, 3 speed. */
enum { WC_FX_NONE = 0, WC_FX_HEAL, WC_FX_STRENGTH, WC_FX_SPEED };
inline int wc_potion_effect(int id) {
    switch (id) {
    case WC_I_POTION_HEALING: return WC_FX_HEAL;
    case WC_I_POTION_STRENGTH: case WC_I_POTION_STRENGTH_LONG: return WC_FX_STRENGTH;
    case WC_I_POTION_SPEED: case WC_I_POTION_SPEED_LONG: return WC_FX_SPEED;
    default: return WC_FX_NONE;
    }
}
inline int wc_potion_is_drink(int id) {
    return id == WC_I_POTION_WATER || id == WC_I_POTION_AWKWARD || wc_potion_effect(id) != WC_FX_NONE;
}
/* duration in game ticks (20 per second): 3:00 normal, 8:00 extended */
inline int wc_potion_ticks(int id) {
    if (id == WC_I_POTION_STRENGTH || id == WC_I_POTION_SPEED) return 3600;
    if (id == WC_I_POTION_STRENGTH_LONG || id == WC_I_POTION_SPEED_LONG) return 9600;
    return 0;
}
/* Minecraft numbers: healing restores 4 health (2 hearts), strength adds 3
 * attack damage, speed multiplies walking speed by 1.2 (Q8 = 307). */
inline int wc_potion_heal_amount(void) { return 4; }
inline int wc_potion_strength_bonus(int active) { return active ? 3 : 0; }
inline int wc_potion_speed_q8(int active) { return active ? 307 : 256; }
/* Brewing recipes: base + ingredient. 0 = no recipe. */
inline int wc_brew_result(int base, int ing) {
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
/* Ingredient the stand takes from the inventory, in a fixed order when the
 * player carries several (ghast tear, sugar, blaze powder, then redstone). */
inline int wc_brew_pick(int base, int has_wart, int has_tear, int has_sugar, int has_blaze, int has_redstone) {
    if (base == WC_I_POTION_WATER) return has_wart ? WC_I_NETHER_WART : 0;
    if (base == WC_I_POTION_AWKWARD) {
        if (has_tear) return WC_I_GHAST_TEAR;
        if (has_sugar) return WC_I_SUGAR;
        if (has_blaze) return WC_I_BLAZE_POWDER;
        return 0;
    }
    if (base == WC_I_POTION_STRENGTH || base == WC_I_POTION_SPEED)
        return has_redstone ? WC_I_REDSTONE_DUST : 0;
    return 0;
}
/* Redstone ore gives 4 or 5 redstone dust (Minecraft count). */
inline int wc_redstone_drop(int seed_hash) { return 4 + (seed_hash & 1); }

/* Lot 0.1.951: weighted village house chest loot, Minecraft plains house
 * table: bread (1-4), wheat (1-7), apple (1-3), carrot (1-7), potato (1-7),
 * coal (1-4), iron ingot (1-5), a worn iron tool (pickaxe, sword, axe,
 * shovel, hoe; light weights), emerald (1-3, rare) and an empty bucket.
 * Deterministic per world seed and chest position: 3 to 8 stacks, merged
 * into at most `max` slots; sdur receives the remaining durability of the
 * tools. Returns the number of filled slots. */
struct WcChestLoot { int id, w, lo, hi, tool; };
inline uint32_t wc_loot_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *s = x;
    return x;
}
inline int wc_village_chest_loot(int seed, int x, int y, int z,
                                 int *sid, int *sn, int *sdur, int max) {
    static const WcChestLoot tab[] = {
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
    for (int i = 0; i < max; i++) { sid[i] = 0; sn[i] = 0; if (sdur) sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)x * 0x9E3779B1u; st ^= (uint32_t)y * 0x85EBCA77u; st ^= (uint32_t)z * 0xC2B2AE3Du;
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) wc_loot_next(&st);
    int rolls = 3 + (int)(wc_loot_next(&st) % 6);   /* 3..8 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(wc_loot_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        const WcChestLoot &e = tab[ei];
        int cnt = e.lo + (int)(wc_loot_next(&st) % (uint32_t)(e.hi - e.lo + 1));
        int slot = -1;
        if (!e.tool)
            for (int s = 0; s < used; s++) if (sid[s] == e.id) { slot = s; break; }
        if (slot < 0) {
            if (used >= max) continue;
            slot = used++;
            sid[slot] = e.id; sn[slot] = 0;
            if (sdur) sdur[slot] = 0;
        }
        sn[slot] += cnt;
        if (e.tool && sdur) {
            int wear = 20 + (int)(wc_loot_next(&st) % 55);   /* 20..74 % used */
            int left = item_max_dur(e.id) * (100 - wear) / 100;
            if (left < 1) left = 1;
            sdur[slot] = left;
        }
    }
    return used;
}

/* Lot 0.1.952: weighted Nether fortress chest loot, near the Minecraft
 * Java fortress table using the items WinCraft has: gold ingot 15 (1-3),
 * iron ingot 10 (1-5), nether wart 5 (3-7), diamond 5 (1-3), flint and
 * steel 5 (1), worn golden sword 5 (1) and obsidian 2 (2-4). Saddle and
 * golden horse armor do not exist in WinCraft and are left out. 2 to 5
 * stacks, deterministic per seed and chest position; sdur receives the
 * remaining durability of the golden sword. Returns the filled slots. */
inline int wc_fortress_chest_loot(int seed, int x, int y, int z,
                                  int *sid, int *sn, int *sdur, int max) {
    static const WcChestLoot tab[] = {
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
    for (int i = 0; i < max; i++) { sid[i] = 0; sn[i] = 0; if (sdur) sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)x * 0x9E3779B1u; st ^= (uint32_t)y * 0x85EBCA77u; st ^= (uint32_t)z * 0xC2B2AE3Du;
    st ^= 0x464F5254u;   /* "FORT" domain tag: other loot than a village chest */
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) wc_loot_next(&st);
    int rolls = 2 + (int)(wc_loot_next(&st) % 4);   /* 2..5 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(wc_loot_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        const WcChestLoot &e = tab[ei];
        int cnt = e.lo + (int)(wc_loot_next(&st) % (uint32_t)(e.hi - e.lo + 1));
        int slot = -1;
        if (!e.tool)
            for (int s = 0; s < used; s++) if (sid[s] == e.id) { slot = s; break; }
        if (slot < 0) {
            if (used >= max) continue;
            slot = used++;
            sid[slot] = e.id; sn[slot] = 0;
            if (sdur) sdur[slot] = 0;
        }
        sn[slot] += cnt;
        if (e.tool && sdur) {
            int wear = 20 + (int)(wc_loot_next(&st) % 55);
            int left = item_max_dur(e.id) * (100 - wear) / 100;
            if (left < 1) left = 1;
            sdur[slot] = left;
        }
    }
    return used;
}

/* Lot 0.1.958: weighted buried dungeon chest loot, near the Minecraft Java
 * dungeon table using the items WinCraft has: gunpowder 10 (1-4), string
 * 10 (1-4), wheat 15 (1-4), bread 15 (1), bucket 10 (1), iron ingot 10
 * (1-4), gold ingot 5 (1-4), redstone dust 15 (1-4), diamond 5 (1), coal
 * 15 (1-4), bone 10 (1-4), rotten flesh 10 (1-4) and the five worn iron
 * tools (weight 5 each). Saddle, golden apple and horse armor do not exist
 * in WinCraft and are left out. 1 to 3 stacks, deterministic per seed and
 * chest position; sdur receives the remaining durability of the tools.
 * Returns the filled slots. */
inline int wc_dungeon_chest_loot(int seed, int x, int y, int z,
                                 int *sid, int *sn, int *sdur, int max) {
    static const WcChestLoot tab[] = {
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
    for (int i = 0; i < max; i++) { sid[i] = 0; sn[i] = 0; if (sdur) sdur[i] = 0; }
    uint32_t st = (uint32_t)seed * 2654435761u;
    st ^= (uint32_t)x * 0x9E3779B1u; st ^= (uint32_t)y * 0x85EBCA77u; st ^= (uint32_t)z * 0xC2B2AE3Du;
    st ^= 0x44554E47u;   /* "DUNG" domain tag: other loot than village/fortress */
    if (st == 0) st = 0xA341316Cu;
    for (int i = 0; i < 4; i++) wc_loot_next(&st);
    int rolls = 1 + (int)(wc_loot_next(&st) % 3);   /* 1..3 stacks */
    int used = 0;
    for (int r = 0; r < rolls; r++) {
        int pick = (int)(wc_loot_next(&st) % (uint32_t)wsum);
        int ei = 0;
        while (ei < ntab - 1 && pick >= tab[ei].w) { pick -= tab[ei].w; ei++; }
        const WcChestLoot &e = tab[ei];
        int cnt = e.lo + (int)(wc_loot_next(&st) % (uint32_t)(e.hi - e.lo + 1));
        int slot = -1;
        if (!e.tool)
            for (int s = 0; s < used; s++) if (sid[s] == e.id) { slot = s; break; }
        if (slot < 0) {
            if (used >= max) continue;
            slot = used++;
            sid[slot] = e.id; sn[slot] = 0;
            if (sdur) sdur[slot] = 0;
        }
        sn[slot] += cnt;
        if (e.tool && sdur) {
            int wear = 20 + (int)(wc_loot_next(&st) % 55);
            int left = item_max_dur(e.id) * (100 - wear) / 100;
            if (left < 1) left = 1;
            sdur[slot] = left;
        }
    }
    return used;
}

/* Lot 0.1.948: fixed villager trades (input taken from the inventory,
 * output given back). Same table as the trade screen in wincraft_ui.cpp:
 * 20 wheat -> 1 emerald, 1 emerald -> 3 bread, 3 emeralds -> 1 iron
 * pickaxe. */
struct WcTradeOffer { int in_id, in_n, out_id, out_n; };
inline int wc_trade_count(void) { return 3; }
inline const WcTradeOffer *wc_trade_offer(int i) {
    static const WcTradeOffer t[3] = {
        { WC_I_WHEAT, 20, WC_I_EMERALD, 1 },
        { WC_I_EMERALD, 1, WC_I_BREAD, 3 },
        { WC_I_EMERALD, 3, WC_I_IRON_PICKAXE, 1 },
    };
    if (i < 0 || i > 2) return 0;
    return &t[i];
}

struct Options {
    int render_distance;  /* blocks: 16, 24, 32, 48 */
    int sound;            /* 0 or 1 */
    int sensitivity;      /* 1..10 */
    int fov;              /* 60..90 degrees */
    void defaults() { render_distance = 24; sound = 1; sensitivity = 5; fov = 70; }
};

/* One fixed-size blob for /Users/user/WinCraft/world.wcd. */
struct SaveState {
    uint32_t magic;
    uint32_t version;
    int32_t seed;
    int32_t day_time;
    int32_t px, py, pz, yaw, pitch;
    int32_t health, hunger;
    Inventory inv;
    ChestStore chest;
    Options opt;
};

inline int recipe_index(const Crafting &c, int out_id) {
    for (int i = 0; i < c.n; i++) if (c.r[i].out_id == out_id) return i;
    return -1;
}

} /* namespace wc */

#endif
