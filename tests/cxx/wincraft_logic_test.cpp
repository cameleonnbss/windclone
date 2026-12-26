// Host unit test for the WinCraft game classes (inventory, crafting, chest,
// options). Same header as the kernel interface. SPDX-License-Identifier: MIT
extern "C" int printf(const char *fmt, ...);
#include "wincraft_logic.hpp"

using namespace wc;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main()
{
    Crafting c;
    c.init();
    CHECK(c.n == 8);
    CHECK(recipe_index(c, WC_B_PLANKS) == 0);
    CHECK(recipe_index(c, WC_I_WOOD_PICKAXE) == 4);
    CHECK(recipe_index(c, WC_B_FURNACE) == 6);
    CHECK(recipe_index(c, WC_B_CHEST) == 7);

    Inventory inv;
    inv.give_kit();
    CHECK(inv.count(WC_B_OAK_LOG) == 5);
    CHECK(inv.count(WC_B_COBBLESTONE) == 8);
    CHECK(inv.count(WC_B_CRAFTING_TABLE) == 1);
    CHECK(inv.count(WC_B_TORCH) == 1);
    CHECK(inv.count(WC_I_BREAD) == 2);
    CHECK(inv.count(WC_I_COAL) == 2);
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
    CHECK(inv.count(WC_B_OAK_LOG) == 4);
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
    int wood_pick_slot = -1;
    for (int i = 0; i < WC_HOTBAR_N; i++) if (inv.hotbar[i] == WC_I_WOOD_PICKAXE) wood_pick_slot = i;
    CHECK(wood_pick_slot >= 0);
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

    // Options defaults and bounds.
    Options o;
    o.defaults();
    CHECK(o.render_distance == 24 && o.sound == 1 && o.sensitivity == 5 && o.fov == 70);

    // Item ids stay in the documented order for the save blob.
    CHECK((int)WC_I_STICK == (int)WC_BLOCK_COUNT);
    CHECK((int)WC_ITEM_COUNT == 39);
    CHECK((int)WC_BLOCK_COUNT == 34);

    if (fails == 0) printf("wincraft_logic_test: OK\n");
    else printf("wincraft_logic_test: %d failure(s)\n", fails);
    return fails ? 1 : 0;
}
