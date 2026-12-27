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
#define WC_RECIPE_N 12
#define WC_SAVE_MAGIC 0x31435757u   /* "WWC1" */

struct Recipe {
    const char *name;
    int out_id, out_count;
    int need_n;
    int need_id[3];
    int need_count[3];
    int table_only;
};

class Inventory {
public:
    int counts[WC_ITEM_COUNT] = {};
    int hotbar[WC_HOTBAR_N] = {};
    int sel = 0;

    void clear() {
        for (int i = 0; i < WC_ITEM_COUNT; i++) counts[i] = 0;
        for (int i = 0; i < WC_HOTBAR_N; i++) hotbar[i] = 0;
        sel = 0;
    }
    void give_kit() {
        clear();
        give(WC_B_OAK_LOG, 7);
        give(WC_B_COBBLESTONE, 8);
        give(WC_B_CRAFTING_TABLE, 1);
        give(WC_B_TORCH, 1);
        give(WC_I_BREAD, 2);
        give(WC_I_COAL, 2);
        give(WC_B_IRON_ORE, 2);
        give(WC_B_SAND, 2);
        hotbar[0] = WC_B_CRAFTING_TABLE;
        hotbar[1] = WC_B_OAK_LOG;
        hotbar[2] = WC_B_TORCH;
        hotbar[3] = WC_I_BREAD;
        hotbar[4] = WC_B_COBBLESTONE;
    }
    int count(int id) const { return (id >= 0 && id < WC_ITEM_COUNT) ? counts[id] : 0; }
    void give(int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0) return;
        counts[id] += n;
        for (int i = 0; i < WC_HOTBAR_N; i++)
            if (hotbar[i] == id) return;
        for (int i = 0; i < WC_HOTBAR_N; i++)
            if (hotbar[i] == 0) { hotbar[i] = id; return; }
    }
    bool take(int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0 || counts[id] < n) return false;
        counts[id] -= n;
        if (counts[id] == 0) {
            for (int i = 0; i < WC_HOTBAR_N; i++)
                if (hotbar[i] == id) hotbar[i] = 0;
        }
        return true;
    }
    int selected_item() const { return hotbar[sel]; }
    void select(int slot) { if (slot >= 0 && slot < WC_HOTBAR_N) sel = slot; }
    void wheel(int dir) {
        sel = (sel + dir) % WC_HOTBAR_N;
        if (sel < 0) sel += WC_HOTBAR_N;
    }
    int owned_nth(int n) const {
        for (int i = 1; i < WC_ITEM_COUNT; i++) {
            if (counts[i] > 0) {
                if (n == 0) return i;
                n--;
            }
        }
        return 0;
    }
};

class Crafting {
public:
    Recipe r[WC_RECIPE_N];
    int n;

    void init() {
        n = 0;
        add("Planches", WC_B_PLANKS, 4, 1, WC_B_OAK_LOG, 1, 0, 0, 0, 0, 0, 0);
        add("Bâtons", WC_I_STICK, 4, 1, WC_B_PLANKS, 2, 0, 0, 0, 0, 0, 0);
        add("Table de craft", WC_B_CRAFTING_TABLE, 1, 1, WC_B_PLANKS, 4, 0, 0, 0, 0, 0, 0);
        add("Torche", WC_B_TORCH, 4, 2, WC_I_COAL, 1, WC_I_STICK, 1, 0, 0, 0, 0);
        add("Pioche en bois", WC_I_WOOD_PICKAXE, 1, 2, WC_B_PLANKS, 3, WC_I_STICK, 2, 0, 0, 0, 1);
        add("Épée en bois", WC_I_WOOD_SWORD, 1, 2, WC_B_PLANKS, 2, WC_I_STICK, 1, 0, 0, 0, 1);
        add("Four", WC_B_FURNACE, 1, 1, WC_B_COBBLESTONE, 8, 0, 0, 0, 0, 0, 1);
        add("Coffre", WC_B_CHEST, 1, 1, WC_B_PLANKS, 8, 0, 0, 0, 0, 0, 1);
        add("Planches de bouleau", WC_B_PLANKS, 4, 1, WC_B_BIRCH_LOG, 1, 0, 0, 0, 0, 0, 0);
        add("Planches de sapin", WC_B_PLANKS, 4, 1, WC_B_SPRUCE_LOG, 1, 0, 0, 0, 0, 0, 0);
        add("Planches d'acacia", WC_B_PLANKS, 4, 1, WC_B_ACACIA_LOG, 1, 0, 0, 0, 0, 0, 0);
        add("Porte", WC_B_DOOR, 3, 1, WC_B_PLANKS, 6, 0, 0, 0, 0, 0, 0);
    }
    void add(const char *name, int out, int outn, int nn,
             int i0, int n0, int i1, int n1, int i2, int n2, int i3, int n3) {
        (void)i3; (void)n3;
        if (n >= WC_RECIPE_N) return;
        Recipe &q = r[n++];
        q.name = name; q.out_id = out; q.out_count = outn; q.need_n = nn;
        q.need_id[0] = i0; q.need_count[0] = n0;
        q.need_id[1] = i1; q.need_count[1] = n1;
        q.need_id[2] = i2; q.need_count[2] = n2;
        q.table_only = (nn > 0 && i0 == 0) ? 0 : (out == WC_I_WOOD_PICKAXE || out == WC_I_WOOD_SWORD || out == WC_B_FURNACE || out == WC_B_CHEST ||
            out == WC_B_DOOR);
    }
    bool can(const Inventory &inv, int idx) const {
        if (idx < 0 || idx >= n) return false;
        const Recipe &q = r[idx];
        for (int i = 0; i < q.need_n; i++)
            if (inv.count(q.need_id[i]) < q.need_count[i]) return false;
        return true;
    }
    bool craft(Inventory &inv, int idx, int *out_id, int *out_count) const {
        if (!can(inv, idx)) return false;
        const Recipe &q = r[idx];
        for (int i = 0; i < q.need_n; i++) inv.take(q.need_id[i], q.need_count[i]);
        inv.give(q.out_id, q.out_count);
        if (out_id) *out_id = q.out_id;
        if (out_count) *out_count = q.out_count;
        return true;
    }
    int available(const Inventory &inv, int table) const {
        int c = 0;
        for (int i = 0; i < n; i++)
            if ((table || !r[i].table_only) && can(inv, i)) c++;
        return c;
    }
};

class ChestStore {
public:
    int counts[WC_ITEM_COUNT];
    void clear() { for (int i = 0; i < WC_ITEM_COUNT; i++) counts[i] = 0; }
    int count(int id) const { return (id >= 0 && id < WC_ITEM_COUNT) ? counts[id] : 0; }
    void deposit(Inventory &inv, int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0) return;
        int moved = 0;
        while (moved < n && inv.count(id) > 0) { inv.take(id, 1); counts[id]++; moved++; }
    }
    int withdraw(Inventory &inv, int id, int n) {
        if (id <= 0 || id >= WC_ITEM_COUNT || n <= 0) return 0;
        int moved = 0;
        while (moved < n && counts[id] > 0) { counts[id]--; inv.give(id, 1); moved++; }
        return moved;
    }
};

/* Furnace: one input stack, coal fuel, one item at a time, output goes
 * straight to the inventory of the player who owns the furnace. */
#define WC_COOK_TICKS 150
class Furnace {
public:
    int in_id, in_n;      /* input stack (only smeltable items) */
    int fuel;             /* items left to cook with the fuel loaded */
    int progress;         /* ticks toward the current item */
    int smelted;          /* total items produced */
    void clear() { in_id = 0; in_n = 0; fuel = 0; progress = 0; smelted = 0; }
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
    int deposit(Inventory &inv, int id, int n) {
        if (!result_of(id) || n <= 0 || inv.count(id) <= 0) return 0;
        if (in_n > 0 && in_id != id) return 0;
        int moved = 0;
        while (moved < n && inv.count(id) > 0 && in_n < 16) {
            inv.take(id, 1); in_id = id; in_n++; moved++;
        }
        return moved;
    }
    int add_fuel(Inventory &inv, int n) {
        if (n <= 0) return 0;
        int taken = 0;
        while (taken < n && fuel < 64 && inv.count(WC_I_COAL) > 0) {
            inv.take(WC_I_COAL, 1);
            fuel += 8; taken++;
        }
        return taken;
    }
    int tick(Inventory &inv, int steps) {
        int made = 0;
        while (steps > 0 && in_n > 0 && fuel > 0) {
            int need = WC_COOK_TICKS - progress;
            if (steps < need) { progress += steps; break; }
            steps -= need; progress = 0;
            int out = result_of(in_id);
            in_n--; fuel--; smelted++;
            if (out) inv.give(out, 1);
            if (in_n == 0) in_id = 0;
            made++;
        }
        return made;
    }
};

/* Mining rules: hard = block hardness, tool 0 = hand, 1 = wood pickaxe.
 * A hard block (>= 8) is dug 3x faster with the pickaxe; soft blocks keep
 * the hand speed. Result is in 100 Hz ticks, -1 for unbreakable blocks. */
inline int mine_tool_of(int item) { return item == WC_I_WOOD_PICKAXE ? 1 : 0; }
inline int mine_ticks(int hard, int tool) {
    if (hard < 0) return -1;
    int t = hard * 6;
    if (tool == 1 && hard >= 8) t = t / 3;
    if (t < 4) t = 4;
    return t;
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
