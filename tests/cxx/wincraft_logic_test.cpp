// Host unit test for the WinCraft game classes (inventory, crafting, chest,
// options). Same header as the kernel interface. SPDX-License-Identifier: MIT
extern "C" int printf(const char *fmt, ...);
#include "../../src/kernel/include/wincraft_logic.hpp"

using namespace wc;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main()
{
    Crafting c;
    c.init();
    CHECK(c.n == 12);
    CHECK(recipe_index(c, WC_B_PLANKS) == 0);
    CHECK(recipe_index(c, WC_I_WOOD_PICKAXE) == 4);
    CHECK(recipe_index(c, WC_B_FURNACE) == 6);
    CHECK(recipe_index(c, WC_B_CHEST) == 7);
    CHECK(recipe_index(c, WC_B_DOOR) == 11);
    CHECK(c.r[11].table_only == 1);
    // step 15: planks from the three new log kinds.
    {
        Inventory w;
        w.give(WC_B_BIRCH_LOG, 1);
        int id0 = 0, n0 = 0;
        CHECK(c.craft(w, 8, &id0, &n0) && id0 == WC_B_PLANKS && n0 == 4);
        w.give(WC_B_SPRUCE_LOG, 1);
        CHECK(c.craft(w, 9, &id0, &n0) && id0 == WC_B_PLANKS && n0 == 4);
        w.give(WC_B_ACACIA_LOG, 1);
        CHECK(c.craft(w, 10, &id0, &n0) && id0 == WC_B_PLANKS && n0 == 4);
        CHECK(w.count(WC_I_STICK) == 0);
    }

    Inventory inv;
    inv.give_kit();
    CHECK(inv.count(WC_B_OAK_LOG) == 7);
    CHECK(inv.count(WC_B_COBBLESTONE) == 8);
    CHECK(inv.count(WC_B_CRAFTING_TABLE) == 1);
    CHECK(inv.count(WC_B_TORCH) == 1);
    CHECK(inv.count(WC_I_BREAD) == 2);
    CHECK(inv.count(WC_I_COAL) == 2);
    CHECK(inv.count(WC_B_IRON_ORE) == 2);
    CHECK(inv.count(WC_B_SAND) == 2);
    CHECK(inv.selected_item() == WC_B_CRAFTING_TABLE);

    // 2x2 recipes available from the kit: planks, sticks, crafting table, torch.
    CHECK(c.can(inv, 0));   // planks from logs
    CHECK(!c.can(inv, 1));  // sticks need planks first
    CHECK(!c.can(inv, 2));  // table needs 4 planks
    CHECK(!c.can(inv, 3));  // torch needs a stick
    CHECK(!c.can(inv, 4));  // table-only recipes refused without a table
    CHECK(c.can(inv, 6));   // furnace needs 8 cobblestone, which the kit has
    CHECK(c.r[4].table_only == 1 && c.r[6].table_only == 1 && c.r[7].table_only == 1);
    CHECK(c.r[0].table_only == 0 && c.r[3].table_only == 0);

    int oid = 0, on = 0;
    CHECK(c.craft(inv, 0, &oid, &on));
    CHECK(oid == WC_B_PLANKS && on == 4);
    CHECK(inv.count(WC_B_OAK_LOG) == 6);
    CHECK(inv.count(WC_B_PLANKS) == 4);
    CHECK(c.craft(inv, 0, &oid, &on));
    CHECK(inv.count(WC_B_PLANKS) == 8);

    // Sticks, then torch.
    CHECK(c.craft(inv, 1, &oid, &on));
    CHECK(inv.count(WC_I_STICK) == 4 && inv.count(WC_B_PLANKS) == 6);
    CHECK(c.craft(inv, 3, &oid, &on));
    CHECK(inv.count(WC_B_TORCH) == 5 && inv.count(WC_I_STICK) == 3 && inv.count(WC_I_COAL) == 1);

    // Crafting table only recipe: wood pickaxe (3 planks + 2 sticks).
    CHECK(c.craft(inv, 4, &oid, &on));
    CHECK(oid == WC_I_WOOD_PICKAXE && on == 1);
    CHECK(inv.count(WC_B_PLANKS) == 3 && inv.count(WC_I_STICK) == 1);

    // Wood sword needs 2 planks + 1 stick: works, then nothing left for furnace.
    CHECK(c.craft(inv, 5, &oid, &on));
    CHECK(inv.count(WC_B_PLANKS) == 1 && inv.count(WC_I_STICK) == 0);
    CHECK(!c.craft(inv, 5, &oid, &on));        // refused now
    CHECK(c.craft(inv, 6, &oid, &on));         // furnace from 8 cobblestone
    CHECK(inv.count(WC_B_FURNACE) == 1 && inv.count(WC_B_COBBLESTONE) == 0);
    CHECK(!c.craft(inv, 7, &oid, &on));        // chest needs 8 planks
    inv.give(WC_B_PLANKS, 7);
    CHECK(c.craft(inv, 7, &oid, &on));
    CHECK(inv.count(WC_B_CHEST) == 1);

    // Door: 6 planks for 3 doors, crafting table only (step 4).
    inv.give(WC_B_PLANKS, 6);
    CHECK(c.craft(inv, 11, &oid, &on));
    CHECK(oid == WC_B_DOOR && on == 3);
    CHECK(inv.count(WC_B_DOOR) == 3 && inv.count(WC_B_PLANKS) == 0);

    // available() with and without a table.
    Inventory fresh;
    fresh.give_kit();
    int no_table = c.available(fresh, 0);
    int with_table = c.available(fresh, 1);
    CHECK(no_table == 1);              // planks only (table recipe listed but not craftable yet)
    CHECK(with_table >= no_table);

    // Hotbar: give fills empty slots, select/wheel wrap, take clears the slot.
    CHECK(inv.hotbar[0] == WC_B_CRAFTING_TABLE);
    int slot_before = inv.sel;
    inv.select(0);
    inv.wheel(-1);
    CHECK(inv.sel == WC_HOTBAR_N - 1);
    inv.wheel(1);
    CHECK(inv.sel == 0);
    inv.select(slot_before);
    inv.select(99);                    // out of range ignored
    CHECK(inv.sel == slot_before);
    int wood_pick_slot = -1, free_slots = 0;
    for (int i = 0; i < WC_HOTBAR_N; i++) {
        if (inv.hotbar[i] == WC_I_WOOD_PICKAXE) wood_pick_slot = i;
        if (inv.hotbar[i] == 0) free_slots++;
    }
    CHECK(inv.count(WC_I_WOOD_PICKAXE) == 1);
    CHECK(wood_pick_slot >= 0 || free_slots == 0);   // in the hotbar unless all 9 slots are taken
    CHECK(inv.take(WC_B_TORCH, inv.count(WC_B_TORCH)));
    for (int i = 0; i < WC_HOTBAR_N; i++) CHECK(inv.hotbar[i] != WC_B_TORCH);
    CHECK(!inv.take(WC_B_TORCH, 1));

    // owned_nth lists every owned item once in id order.
    int prev = 0, seen = 0;
    for (int i = 0; i < WC_ITEM_COUNT; i++) {
        int id = inv.owned_nth(i);
        if (!id) break;
        CHECK(id > prev);
        CHECK(inv.count(id) > 0);
        prev = id; seen++;
    }
    int owned = 0;
    for (int i = 1; i < WC_ITEM_COUNT; i++) if (inv.count(i) > 0) owned++;
    CHECK(seen == owned);

    // Chest deposit / withdraw.
    ChestStore ch;
    ch.clear();
    Inventory pinv;
    pinv.clear();
    pinv.give(WC_B_COBBLESTONE, 10);
    ch.deposit(pinv, WC_B_COBBLESTONE, 6);
    CHECK(ch.count(WC_B_COBBLESTONE) == 6 && pinv.count(WC_B_COBBLESTONE) == 4);
    CHECK(ch.withdraw(pinv, WC_B_COBBLESTONE, 4) == 4);
    CHECK(ch.count(WC_B_COBBLESTONE) == 2 && pinv.count(WC_B_COBBLESTONE) == 8);
    CHECK(ch.withdraw(pinv, WC_B_COBBLESTONE, 99) == 2);
    CHECK(ch.count(WC_B_COBBLESTONE) == 0);
    ch.deposit(pinv, 0, 3);            // invalid ids are ignored
    ch.deposit(pinv, WC_ITEM_COUNT, 3);
    CHECK(ch.count(0) == 0);

    // Furnace: only smeltable input, one stack at a time, coal is fuel.
    CHECK(Furnace::result_of(WC_B_IRON_ORE) == WC_I_IRON_INGOT);
    CHECK(Furnace::result_of(WC_B_GOLD_ORE) == WC_I_GOLD_INGOT);
    CHECK(Furnace::result_of(WC_B_SAND) == WC_B_GLASS);
    CHECK(Furnace::result_of(WC_B_COBBLESTONE) == WC_B_STONE);
    CHECK(Furnace::result_of(WC_B_DIRT) == 0);
    Furnace f;
    f.clear();
    Inventory finv;
    finv.clear();
    finv.give(WC_B_IRON_ORE, 3);
    finv.give(WC_I_COAL, 1);
    finv.give(WC_B_SAND, 2);
    CHECK(f.deposit(finv, WC_B_DIRT, 1) == 0);           // not smeltable
    CHECK(f.deposit(finv, WC_B_IRON_ORE, 16) == 3);
    CHECK(f.in_id == WC_B_IRON_ORE && f.in_n == 3 && finv.count(WC_B_IRON_ORE) == 0);
    CHECK(f.deposit(finv, WC_B_SAND, 1) == 0);            // input stack already full of another item
    CHECK(f.add_fuel(finv, 8) == 1 && f.fuel == 8 && finv.count(WC_I_COAL) == 0);
    CHECK(f.tick(finv, 10) == 0 && f.progress == 10);
    CHECK(f.tick(finv, WC_COOK_TICKS - 10) == 1);         // first ingot after one full cook
    CHECK(finv.count(WC_I_IRON_INGOT) == 1 && f.in_n == 2 && f.fuel == 7 && f.progress == 0);
    CHECK(f.tick(finv, WC_COOK_TICKS * 4) == 2);          // the two left, then fuel runs out
    CHECK(finv.count(WC_I_IRON_INGOT) == 3 && f.in_n == 0 && f.in_id == 0 && f.smelted == 3);
    CHECK(f.tick(finv, 50) == 0);                         // nothing left to cook
    CHECK(f.deposit(finv, WC_B_SAND, 2) == 2 && f.in_id == WC_B_SAND && f.in_n == 2);
    CHECK(f.add_fuel(finv, 1) == 0 && f.fuel == 5);       // no coal left: fuel unchanged
    CHECK(f.tick(finv, WC_COOK_TICKS * 2) == 2);          // two glass from the remaining fuel
    CHECK(finv.count(WC_B_GLASS) == 2 && f.fuel == 3 && f.smelted == 5);

    // Mining: hardness gives the hold time, the wood pickaxe speeds hard blocks.
    CHECK(mine_ticks(-1, 0) == -1);              // bedrock: never breaks
    CHECK(mine_ticks(15, 0) == 90);              // stone by hand: 0.9 s
    CHECK(mine_ticks(15, 1) == 30);              // stone with the wood pickaxe: 0.3 s
    CHECK(mine_ticks(30, 1) == 60);              // diamond ore with the pickaxe
    CHECK(mine_ticks(6, 0) == 36 && mine_ticks(6, 1) == 36);   // grass is soft: no tool bonus
    CHECK(mine_ticks(1, 0) == 6 && mine_ticks(0, 0) == 4);     // floor of 4 ticks (0.04 s)
    CHECK(mine_tool_of(WC_I_WOOD_PICKAXE) == 1);
    CHECK(mine_tool_of(WC_B_STONE) == 0 && mine_tool_of(WC_I_STICK) == 0);

    // Options defaults and bounds.
    Options o;
    o.defaults();
    CHECK(o.render_distance == 24 && o.sound == 1 && o.sensitivity == 5 && o.fov == 70);

    // Item ids stay in the documented order for the save blob.
    CHECK((int)WC_I_STICK == (int)WC_BLOCK_COUNT);
    CHECK((int)WC_ITEM_COUNT == 57);
    CHECK((int)WC_BLOCK_COUNT == 50);
    // four wall torches (+x, -x, +z, -z neighbour) then the ceiling torch
    CHECK((int)WC_B_TORCH_NZ == (int)WC_B_TORCH_PX + 3);
    CHECK((int)WC_B_TORCH_CEIL == (int)WC_B_TORCH_NZ + 1);

    if (fails == 0) printf("wincraft_logic_test: OK\n");
    else printf("wincraft_logic_test: %d failure(s)\n", fails);
    return fails ? 1 : 0;
}
