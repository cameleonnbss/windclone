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
#define WC_RECIPE_N 64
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
    return (id == WC_I_BUCKET || id == WC_I_WATER_BUCKET || id == WC_I_LAVA_BUCKET) ? 1 : WC_STACK_MAX;
}

/* Faithful player inventory: 27 storage slots then 9 hotbar slots, one stack
 * of id/count per slot. `sel` is the selected hotbar slot (0..8). */
class Inventory {
public:
    int sid[WC_INV_SLOTS];
    int sn[WC_INV_SLOTS];
    int sel;

    void clear() {
        for (int i = 0; i < WC_INV_SLOTS; i++) { sid[i] = 0; sn[i] = 0; }
        sel = 0;
    }
    void set_slot(int i, int id, int n) {
        if (i < 0 || i >= WC_INV_SLOTS) return;
        if (id <= 0 || n <= 0) { sid[i] = 0; sn[i] = 0; return; }
        sid[i] = id; sn[i] = n;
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
            if (sn[i] == 0) { sid[i] = 0; }
        }
        return true;
    }
    bool take_slot(int i, int n) {
        if (i < 0 || i >= WC_INV_SLOTS || n <= 0 || sn[i] < n) return false;
        sn[i] -= n;
        if (sn[i] <= 0) { sn[i] = 0; sid[i] = 0; }
        return true;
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
                if (gw != rmaxx - rminx + 1 || gh != rmaxy - rminy + 1) continue;
                bool ok = true;
                for (int y = 0; y < gh && ok; y++)
                    for (int x = 0; x < gw; x++) {
                        int gk = (gminy + y) * 3 + (gminx + x);
                        int rk = (rminy + y) * 3 + (rminx + x);
                        int want = q.pat[rk];
                        if (want) {
                            if (gid[gk] != want || gn[gk] != 1) { ok = false; break; }
                        } else if (gid[gk] > 0 && gn[gk] > 0) { ok = false; break; }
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
    void clear() {
        for (int i = 0; i < WC_CHEST_N; i++) { sid[i] = 0; sn[i] = 0; }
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
    switch (item) {
    case WC_I_WOOD_PICKAXE: return 1;
    case WC_I_STONE_PICKAXE: return 2;
    case WC_I_IRON_PICKAXE: return 3;
    case WC_I_DIAMOND_PICKAXE: return 4;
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
    default:
        return 0;
    }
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
