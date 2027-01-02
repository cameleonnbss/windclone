// Host unit test for the WinCraft game classes (slot inventory, shaped and
// shapeless crafting grids, chest slots, furnace slots, options).
// SPDX-License-Identifier: MIT
extern "C" int printf(const char *fmt, ...);
#include "../../src/kernel/include/wincraft_logic.hpp"
#include "../../src/kernel/include/wincraft_cheats.h"

using namespace wc;

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void clear_grid(int *id, int *n) { for (int i = 0; i < 9; i++) { id[i] = 0; n[i] = 0; } }

int main()
{
    Crafting c;
    c.init();
    CHECK(c.n == 107);  /* 103 of 0.1.944 + the four gold armor recipes (0.1.963) */
    int gid[9], gn[9], oid = 0, on = 0, ri = -1;

    // ---- inventory: 27 storage slots + 9 hotbar slots, one stack each ----
    Inventory inv;
    inv.clear();
    CHECK(inv.sel == 0 && inv.count(WC_B_OAK_LOG) == 0);
    inv.give(WC_B_OAK_LOG, 5);
    CHECK(inv.count(WC_B_OAK_LOG) == 5 && inv.sid[0] == WC_B_OAK_LOG && inv.sn[0] == 5);
    inv.give(WC_B_OAK_LOG, 60);
    CHECK(inv.count(WC_B_OAK_LOG) == 65);                      // 64 in slot 0, 1 in slot 1
    CHECK(inv.sid[0] == WC_B_OAK_LOG && inv.sn[0] == 64 && inv.sn[1] == 1);
    CHECK(inv.take(WC_B_OAK_LOG, 2) && inv.count(WC_B_OAK_LOG) == 63);
    CHECK(inv.take_slot(0, 60) && inv.sn[0] == 2 && inv.sn[1] == 1);
    CHECK(!inv.take_slot(0, 5) && inv.sn[0] == 2);
    inv.clear();
    inv.give_kit();
    CHECK(inv.hotbar_item(0) == WC_B_CRAFTING_TABLE && inv.hotbar_count(0) == 1);
    CHECK(inv.hotbar_item(1) == WC_B_OAK_LOG && inv.hotbar_count(1) == 7);
    CHECK(inv.hotbar_item(2) == WC_B_TORCH && inv.hotbar_item(3) == WC_I_BREAD);
    CHECK(inv.hotbar_item(4) == WC_B_COBBLESTONE && inv.hotbar_count(4) == 8);
    CHECK(inv.hotbar_item(5) == WC_I_COAL && inv.hotbar_item(6) == WC_B_IRON_ORE);
    CHECK(inv.hotbar_item(7) == WC_B_SAND && inv.hotbar_item(8) == 0);
    CHECK(inv.count(WC_B_OAK_LOG) == 7 && inv.count(WC_I_COAL) == 2);
    CHECK(inv.selected_item() == WC_B_CRAFTING_TABLE);
    inv.wheel(1); CHECK(inv.sel == 1 && inv.selected_item() == WC_B_OAK_LOG);
    inv.wheel(-1); inv.wheel(-1); CHECK(inv.sel == 8);
    inv.select(2); CHECK(inv.selected_item() == WC_B_TORCH);
    // 27 storage slots then hotbar: 36 slots total, 9 per row
    CHECK(sizeof(inv.sid) / sizeof(inv.sid[0]) == 36);
    inv.clear();
    inv.give(WC_B_DIRT, 64 * 36 + 1);
    CHECK(inv.count(WC_B_DIRT) == 64 * 36);                    // 37th stack does not fit
    // lot 0.1.697: the three buckets hold one item per slot, like Minecraft
    CHECK(stack_max(WC_I_BUCKET) == 1 && stack_max(WC_I_WATER_BUCKET) == 1 &&
          stack_max(WC_I_LAVA_BUCKET) == 1 && stack_max(WC_B_STONE) == WC_STACK_MAX);
    inv.clear();
    CHECK(inv.give(WC_I_WATER_BUCKET, 2) == 0 && inv.count(WC_I_WATER_BUCKET) == 2);
    CHECK(inv.sid[0] == WC_I_WATER_BUCKET && inv.sn[0] == 1 &&
          inv.sid[1] == WC_I_WATER_BUCKET && inv.sn[1] == 1);      // two slots of one
    CHECK(inv.room_for(WC_I_WATER_BUCKET) == 34 && inv.room_for(WC_B_STONE) == 64 * 34);
    inv.give(WC_I_WATER_BUCKET, 1);
    CHECK(inv.count(WC_I_WATER_BUCKET) == 3 && inv.sn[2] == 1);  // never stacks to 2
    inv.clear();
    inv.give(WC_I_BUCKET, 2);
    CHECK(inv.sn[0] == 1 && inv.sn[1] == 1 && inv.count(WC_I_BUCKET) == 2);
    // stairs: top half under a face or on the upper half of a side face
    CHECK(wc_stairs_top_half(-1, 0) == 1 && wc_stairs_top_half(-1, 15) == 1);
    CHECK(wc_stairs_top_half(0, 9) == 1 && wc_stairs_top_half(0, 15) == 1);
    CHECK(wc_stairs_top_half(0, 8) == 0 && wc_stairs_top_half(0, 0) == 0);
    CHECK(wc_stairs_top_half(1, 15) == 0);

    // ---- 2x2 grid: shapeless planks from any log --------------------------
    clear_grid(gid, gn); gid[4] = WC_B_OAK_LOG; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_PLANKS && on == 4);
    c.take_grid(gid, gn, 2, ri, 0, 0);
    CHECK(gid[4] == 0 && gn[4] == 0);
    clear_grid(gid, gn); gid[0] = WC_B_BIRCH_LOG; gn[0] = 2;   // birch log stack: birch planks
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_PLANKS_BIRCH);
    clear_grid(gid, gn); gid[0] = WC_B_BIRCH_LOG; gn[0] = 1; gid[4] = WC_B_OAK_LOG; gn[4] = 1;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));          // two kinds of log: no recipe
    clear_grid(gid, gn); gid[0] = WC_B_OAK_LOG; gn[0] = 1; gid[1] = WC_B_OAK_LOG; gn[1] = 1;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));          // two separate cells: no
    // a stack of 3 logs still gives one planks craft per click (1 log per craft)
    clear_grid(gid, gn); gid[0] = WC_B_OAK_LOG; gn[0] = 3;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_PLANKS && on == 4);
    c.take_grid(gid, gn, 2, ri, 0, 0);
    CHECK(gid[0] == WC_B_OAK_LOG && gn[0] == 2);

    // ---- 2x2 grid: shaped recipes -----------------------------------------
    // sticks: two planks stacked vertically; horizontal is wrong
    clear_grid(gid, gn); gid[0] = WC_B_PLANKS; gn[0] = 1; gid[1] = WC_B_PLANKS; gn[1] = 1;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
    clear_grid(gid, gn); gid[1] = WC_B_PLANKS; gn[1] = 1; gid[4] = WC_B_PLANKS; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_I_STICK && on == 4);
    c.take_grid(gid, gn, 2, ri, 0, 0);
    CHECK(gid[1] == 0 && gid[4] == 0 && gn[1] == 0 && gn[4] == 0);
    // a stack of 2 planks in one cell is not the stick shape
    clear_grid(gid, gn); gid[0] = WC_B_PLANKS; gn[0] = 2;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
    // crafting table: 2x2 filled with planks
    clear_grid(gid, gn);
    int sq[4] = { 0, 1, 3, 4 };
    for (int k = 0; k < 4; k++) { gid[sq[k]] = WC_B_PLANKS; gn[sq[k]] = 1; }
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_CRAFTING_TABLE && on == 1);
    // torch: coal above stick in the left column (shaped, 1x2)
    clear_grid(gid, gn); gid[0] = WC_I_COAL; gn[0] = 1; gid[3] = WC_I_STICK; gn[3] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_TORCH && on == 4);
    // displaced: coal at cell 1, stick at cell 3 (same shape, right column)
    clear_grid(gid, gn); gid[1] = WC_I_COAL; gn[1] = 1; gid[4] = WC_I_STICK; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_TORCH);
    // wrong order: stick above coal
    clear_grid(gid, gn); gid[0] = WC_I_STICK; gn[0] = 1; gid[3] = WC_I_COAL; gn[3] = 1;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));

    // ---- 3x3 grid: shapes larger than 2x2 are table only ------------------
    clear_grid(gid, gn);
    gid[0] = gid[1] = gid[2] = WC_B_PLANKS; gn[0] = gn[1] = gn[2] = 1;
    gid[4] = gid[7] = WC_I_STICK; gn[4] = gn[7] = 1;
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));          // not in the 2x2 grid
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_WOOD_PICKAXE);
    c.take_grid(gid, gn, 3, ri, 0, 0);
    for (int k = 0; k < 9; k++) CHECK(gid[k] == 0 && gn[k] == 0);
    // furnace: 8 cobblestone ring around an empty centre
    clear_grid(gid, gn);
    for (int k = 0; k < 9; k++) if (k != 4) { gid[k] = WC_B_COBBLESTONE; gn[k] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_FURNACE);
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));          // ring cannot fit 2x2
    // chest: 8 planks ring; centre filled is wrong
    clear_grid(gid, gn);
    for (int k = 0; k < 9; k++) if (k != 4) { gid[k] = WC_B_PLANKS; gn[k] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_CHEST);
    gid[4] = WC_B_PLANKS; gn[4] = 1;
    CHECK(!c.match_grid(gid, gn, 3, &oid, &on, &ri));
    // door: 2x3 planks (table only)
    clear_grid(gid, gn);
    for (int r = 0; r < 3; r++) for (int col = 0; col < 2; col++) { gid[r * 3 + col] = WC_B_PLANKS; gn[r * 3 + col] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_DOOR && on == 3);
    // sword: planks diagonal, stick at bottom right (table only)
    clear_grid(gid, gn); gid[0] = WC_B_PLANKS; gn[0] = 1; gid[4] = WC_B_PLANKS; gn[4] = 1; gid[8] = WC_I_STICK; gn[8] = 1;
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_WOOD_SWORD);
    // empty grid never matches
    clear_grid(gid, gn);
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
    CHECK(!c.match_grid(gid, gn, 3, &oid, &on, &ri));
    // recipe availability helper still counts what the inventory can make
    inv.clear(); inv.give(WC_B_OAK_LOG, 1);
    CHECK(c.available(inv, 0) >= 1);                           // planks from the log
    inv.clear(); inv.give(WC_B_COBBLESTONE, 8);
    CHECK(c.available(inv, 0) == 0);                           // furnace needs a table
    CHECK(c.available(inv, 1) >= 1);

    // ---- chest: 27 slots, stack counts ------------------------------------
    ChestStore ch;
    ch.clear();
    CHECK(ch.count(WC_B_DIRT) == 0 && ch.total() == 0 && ch.sid[0] == 0);
    ch.sid[0] = WC_B_DIRT; ch.sn[0] = 12;
    ch.sid[1] = WC_B_DIRT; ch.sn[1] = 4;
    ch.sid[2] = WC_B_SAND; ch.sn[2] = 3;
    CHECK(ch.count(WC_B_DIRT) == 16 && ch.count(WC_B_SAND) == 3 && ch.total() == 19);
    CHECK(ch.count(0) == 0);

    // 3x3 shapes at any offset in the grid, L stairs and the mirrored shape
    { clear_grid(gid, gn);
      /* crafting table shifted to the bottom right corner of the 3x3 grid */
      int p[4] = { 4, 5, 7, 8 };
      for (int k = 0; k < 4; k++) { gid[p[k]] = WC_B_PLANKS; gn[p[k]] = 1; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_CRAFTING_TABLE);
      clear_grid(gid, gn); }
    { clear_grid(gid, gn);
      /* axe mirrored left-right: head on the right, sticks on the left */
      gid[0] = WC_B_COBBLESTONE; gn[0] = 1;
      gid[1] = WC_B_COBBLESTONE; gn[1] = 1;
      gid[3] = WC_I_STICK; gn[3] = 1;
      gid[4] = WC_B_COBBLESTONE; gn[4] = 1;
      gid[6] = WC_I_STICK; gn[6] = 1;
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_STONE_AXE);
      clear_grid(gid, gn); }
    { clear_grid(gid, gn);
      /* mirrored sword: stick at the bottom left instead of the bottom right */
      gid[2] = WC_B_PLANKS; gn[2] = 1;
      gid[4] = WC_B_PLANKS; gn[4] = 1;
      gid[6] = WC_I_STICK; gn[6] = 1;
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_WOOD_SWORD);
      clear_grid(gid, gn); }

    // ---- furnace: input slot, fuel slot, output slot ----------------------
    CHECK(Furnace::result_of(WC_B_IRON_ORE) == WC_I_IRON_INGOT);
    CHECK(Furnace::result_of(WC_B_GOLD_ORE) == WC_I_GOLD_INGOT);
    CHECK(Furnace::result_of(WC_B_SAND) == WC_B_GLASS);
    CHECK(Furnace::result_of(WC_B_COBBLESTONE) == WC_B_STONE);
    CHECK(Furnace::result_of(WC_B_DIRT) == 0);
    Furnace f;
    f.clear();
    CHECK(f.deposit_stack(WC_B_DIRT, 1) == 0);                 // not smeltable
    CHECK(f.deposit_stack(WC_B_IRON_ORE, 3) == 3);
    CHECK(f.in_id == WC_B_IRON_ORE && f.in_n == 3);
    CHECK(f.deposit_stack(WC_B_SAND, 1) == 0);                 // input holds another item
    CHECK(f.add_fuel_items(WC_B_IRON_ORE, 1) == 0);            // not fuel
    CHECK(f.add_fuel_items(WC_I_COAL, 1) == 1 && f.fuel == 8);
    CHECK(f.tick_to_out(10) == 0 && f.progress == 10 && f.out_n == 0);
    CHECK(f.tick_to_out(WC_COOK_TICKS - 10) == 1);             // first ingot in the output slot
    CHECK(f.out_id == WC_I_IRON_INGOT && f.out_n == 1 && f.in_n == 2 && f.fuel == 7 && f.progress == 0);
    CHECK(f.tick_to_out(WC_COOK_TICKS * 4) == 2);              // the two left, then fuel runs out
    CHECK(f.out_n == 3 && f.in_n == 0 && f.in_id == 0 && f.smelted == 3);
    CHECK(f.tick_to_out(50) == 0);                             // nothing left to cook
    // output slot full blocks cooking until the player takes the output
    f.clear();
    CHECK(f.deposit_stack(WC_B_SAND, 1) == 1 && f.add_fuel_items(WC_I_COAL, 1) == 1);
    f.out_id = WC_B_GLASS; f.out_n = 64;
    CHECK(f.tick_to_out(WC_COOK_TICKS) == 0 && f.in_n == 1 && f.progress == 0);
    f.out_n = 63;
    CHECK(f.tick_to_out(WC_COOK_TICKS) == 1 && f.out_n == 64 && f.in_n == 0 && f.smelted == 1);

    // Mining: hardness gives the hold time, the wood pickaxe speeds hard blocks.
    CHECK(mine_ticks(-1, 0) == -1);              // bedrock: never breaks
    CHECK(mine_ticks(15, 0) == 90);              // stone by hand: 0.9 s
    CHECK(mine_ticks(15, 1) == 30);              // stone with the wood pickaxe: 0.3 s
    CHECK(mine_ticks(30, 1) == 60);              // diamond ore with the pickaxe
    CHECK(mine_ticks(6, 0) == 36 && mine_ticks(6, 1) == 36);   // grass is soft: no tool bonus
    CHECK(mine_ticks(1, 0) == 6 && mine_ticks(0, 0) == 4);     // floor of 4 ticks (0.04 s)
    CHECK(mine_tool_of(WC_I_WOOD_PICKAXE) == 1);
    CHECK(mine_tool_of(WC_B_STONE) == 0 && mine_tool_of(WC_I_STICK) == 0);
    // lot 0.1.807: stone, iron and diamond pickaxes, Minecraft tool tiers
    CHECK(mine_tool_of(WC_I_STONE_PICKAXE) == 2);
    CHECK(mine_tool_of(WC_I_IRON_PICKAXE) == 3);
    CHECK(mine_tool_of(WC_I_DIAMOND_PICKAXE) == 4);
    CHECK(mine_ticks(15, 2) == 18 && mine_ticks(15, 3) == 11 && mine_ticks(15, 4) == 7);
    CHECK(mine_ticks(6, 4) == 36);               // soft blocks: no tool bonus
    CHECK(mine_require(WC_B_COAL_ORE) == 1 && mine_require(WC_B_STONE) == 1);
    CHECK(mine_require(WC_B_IRON_ORE) == 2 && mine_require(WC_B_GOLD_ORE) == 2);
    CHECK(mine_require(WC_B_DIAMOND_ORE) == 3 && mine_require(WC_B_REDSTONE_ORE) == 3);
    CHECK(mine_require(WC_B_DIRT) == 0 && mine_require(WC_B_OAK_LOG) == 0);
    // lot 0.1.810: every tool (kind + material), damage, durability, speed
    CHECK(tool_kind(WC_I_STONE_SWORD) == 4 && tool_mat(WC_I_STONE_SWORD) == 2);
    CHECK(tool_kind(WC_I_DIAMOND_AXE) == 2 && tool_mat(WC_I_DIAMOND_AXE) == 5);
    CHECK(tool_kind(WC_I_IRON_SHOVEL) == 3 && tool_kind(WC_I_GOLD_HOE) == 5);
    CHECK(tool_kind(WC_I_GOLD_PICKAXE) == 1 && mine_tool_of(WC_I_GOLD_PICKAXE) == 1);
    CHECK(tool_kind(WC_B_STONE) == 0 && !is_tool(WC_I_STICK));
    CHECK(tool_durability(WC_I_WOOD_PICKAXE) == 60 && tool_durability(WC_I_STONE_PICKAXE) == 132);
    CHECK(tool_durability(WC_I_IRON_PICKAXE) == 251 && tool_durability(WC_I_GOLD_PICKAXE) == 33);
    CHECK(tool_durability(WC_I_DIAMOND_PICKAXE) == 1562);
    CHECK(tool_damage(WC_I_WOOD_SWORD) == 6 && tool_damage(WC_I_DIAMOND_SWORD) == 9);
    CHECK(tool_damage(WC_I_STONE_AXE) == 9 && tool_damage(WC_I_DIAMOND_PICKAXE) == 7);
    CHECK(tool_damage(WC_I_STICK) == 4);            // hand
    // speed per material: stone by hand 90, wood pick 30, stone 18, iron 11, diamond 7
    CHECK(mine_ticks_item(WC_B_STONE, 15, WC_I_WOOD_PICKAXE) == 30);
    CHECK(mine_ticks_item(WC_B_STONE, 15, WC_I_STONE_PICKAXE) == 18);
    CHECK(mine_ticks_item(WC_B_STONE, 15, WC_I_IRON_PICKAXE) == 11);
    CHECK(mine_ticks_item(WC_B_STONE, 15, WC_I_DIAMOND_PICKAXE) == 7);
    CHECK(mine_ticks_item(WC_B_STONE, 15, WC_I_GOLD_PICKAXE) == 7);
    CHECK(mine_ticks_item(WC_B_OAK_LOG, 7, WC_I_WOOD_AXE) < mine_ticks_item(WC_B_OAK_LOG, 7, WC_I_STICK));
    CHECK(mine_ticks_item(WC_B_DIRT, 5, WC_I_WOOD_SHOVEL) < mine_ticks_item(WC_B_DIRT, 5, WC_I_STICK));
    // a sword wears faster on leaves than the hand
    CHECK(mine_ticks_item(WC_B_OAK_LEAVES, 3, WC_I_WOOD_SWORD) < mine_ticks_item(WC_B_OAK_LEAVES, 3, WC_I_STICK));
    // durability: a tool wears 1 per use and breaks at 0, the stack is removed
    { Inventory ti; ti.clear(); ti.set_slot(27, WC_I_WOOD_PICKAXE, 1);
      CHECK(ti.sid[27] == WC_I_WOOD_PICKAXE && ti.sdur[27] == 60);
      ti.sel = 0;
      for (int i = 0; i < 59; i++) CHECK(ti.wear_selected(1) == 0);
      CHECK(ti.sdur[27] == 1 && ti.sid[27] == WC_I_WOOD_PICKAXE);
      CHECK(ti.wear_selected(1) == 1 && ti.sid[27] == 0 && ti.sn[27] == 0); }
    // food values and furnace cooking of raw meats
    CHECK(food_value(WC_I_BREAD) == 5 && food_value(WC_I_COOKED_BEEF) == 8);
    CHECK(food_value(WC_I_RAW_CHICKEN) == 2 && food_value(WC_B_STONE) == 0);
    CHECK(Furnace::result_of(WC_I_RAW_BEEF) == WC_I_COOKED_BEEF);
    CHECK(Furnace::result_of(WC_I_RAW_PORK) == WC_I_COOKED_PORK);
    CHECK(Furnace::result_of(WC_I_RAW_CHICKEN) == WC_I_COOKED_CHICKEN);
    CHECK(Furnace::result_of(WC_I_WHEAT) == 0);
    // new tool recipes: stone axe, iron shovel, gold hoe, diamond sword, bread
    { clear_grid(gid, gn);
      int p[9] = { WC_B_COBBLESTONE, WC_B_COBBLESTONE, 0, WC_B_COBBLESTONE, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
      for (int i = 0; i < 9; i++) { gid[i] = p[i]; gn[i] = p[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_STONE_AXE && on == 1); }
    { clear_grid(gid, gn);
      int p[9] = { 0, WC_I_IRON_INGOT, 0, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
      for (int i = 0; i < 9; i++) { gid[i] = p[i]; gn[i] = p[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_IRON_SHOVEL && on == 1); }
    { clear_grid(gid, gn);
      int p[9] = { WC_I_GOLD_INGOT, WC_I_GOLD_INGOT, 0, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
      for (int i = 0; i < 9; i++) { gid[i] = p[i]; gn[i] = p[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_GOLD_HOE && on == 1); }
    { clear_grid(gid, gn);
      int p[9] = { WC_I_DIAMOND, 0, 0, 0, WC_I_DIAMOND, 0, 0, 0, WC_I_STICK };
      for (int i = 0; i < 9; i++) { gid[i] = p[i]; gn[i] = p[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_DIAMOND_SWORD && on == 1); }
    { clear_grid(gid, gn);
      for (int i = 0; i < 3; i++) { gid[i] = WC_I_WHEAT; gn[i] = 1; }
      CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_BREAD && on == 1); }
    /* lot 0.1.877: bow (3 sticks curve + 3 string column, both
     * orientations, table only), arrows (flint, stick, feather -> 4) and
     * white wool from four string. */
    { clear_grid(gid, gn);
      int bp[9] = { 0, WC_I_STICK, WC_I_STRING, WC_I_STICK, 0, WC_I_STRING,
                    0, WC_I_STICK, WC_I_STRING };
      for (int i = 0; i < 9; i++) { gid[i] = bp[i]; gn[i] = bp[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_BOW && on == 1);
      for (int i = 0; i < 9; i++) { gid[i] = bp[(i / 3) * 3 + (2 - i % 3)]; gn[i] = gid[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_BOW && on == 1);
      clear_grid(gid, gn);
      for (int i = 0; i < 9; i++) { gid[i] = bp[i]; gn[i] = bp[i] ? 1 : 0; }
      gid[1] = WC_I_STRING; gid[2] = WC_I_STICK;   /* wrong shape: top row swapped */
      CHECK(!c.match_grid(gid, gn, 3, &oid, &on, &ri));
      clear_grid(gid, gn); }
    { clear_grid(gid, gn);
      int ap[9] = { 0, WC_I_FLINT, 0, 0, WC_I_STICK, 0, 0, WC_I_FEATHER, 0 };
      for (int i = 0; i < 9; i++) { gid[i] = ap[i]; gn[i] = ap[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_ARROW && on == 4);
      CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));   /* three tall: table only */
      clear_grid(gid, gn);
      for (int i = 0; i < 9; i++) { gid[i] = ap[i]; gn[i] = ap[i] ? 1 : 0; }
      gid[1] = WC_I_FEATHER; gid[7] = WC_I_FLINT;   /* feather and flint swapped */
      CHECK(!c.match_grid(gid, gn, 3, &oid, &on, &ri)); }
    { clear_grid(gid, gn);
      gid[0] = WC_I_STRING; gn[0] = 4;
      CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_WHITE_WOOL && on == 1);
      gn[0] = 3;
      CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri)); }
    CHECK(stack_max(WC_I_BOW) == 1 && stack_max(WC_I_ARROW) == 64 &&
          stack_max(WC_I_STRING) == 64 && stack_max(WC_I_FEATHER) == 64);
    CHECK(stack_max(WC_I_SHIELD) == 1 && stack_max(WC_I_IRON_HELMET) == 1 &&
          stack_max(WC_I_SHEARS) == 1 && stack_max(WC_I_LEATHER) == 64);
    CHECK(!is_tool(WC_I_BOW) && food_value(WC_I_FEATHER) == 0);
    { clear_grid(gid, gn);
      int p9[9] = { WC_B_COBBLESTONE, WC_B_COBBLESTONE, WC_B_COBBLESTONE, 0, WC_I_STICK, 0, 0, WC_I_STICK, 0 };
      for (int i = 0; i < 9; i++) { gid[i] = p9[i]; gn[i] = p9[i] ? 1 : 0; }
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_STONE_PICKAXE && on == 1);
      for (int i = 0; i < 9; i++) gid[i] = p9[i] == WC_B_COBBLESTONE ? WC_I_DIAMOND : p9[i];
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_DIAMOND_PICKAXE && on == 1);
      for (int i = 0; i < 9; i++) gid[i] = p9[i] == WC_B_COBBLESTONE ? WC_I_IRON_INGOT : p9[i];
      CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_IRON_PICKAXE && on == 1); }

    // ---- lot 0.1.669: planks per wood, slabs, stairs, doors, bed, bucket --
    clear_grid(gid, gn); gid[0] = WC_B_SPRUCE_LOG; gn[0] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_PLANKS_SPRUCE && on == 4);
    clear_grid(gid, gn); gid[0] = WC_B_ACACIA_LOG; gn[0] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_PLANKS_ACACIA && on == 4);
    // slabs: 3 in a row -> 6 bottom slabs, table only
    clear_grid(gid, gn); for (int i = 0; i < 3; i++) { gid[i] = WC_B_STONE; gn[i] = 1; }
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_SLAB_STONE && on == 6);
    clear_grid(gid, gn); for (int i = 0; i < 3; i++) { gid[i] = WC_B_PLANKS_BIRCH; gn[i] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_SLAB_BIRCH && on == 6);
    clear_grid(gid, gn); for (int i = 0; i < 3; i++) { gid[i] = WC_B_SANDSTONE; gn[i] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_SLAB_SANDSTONE && on == 6);
    // stairs: the L pattern -> 4 (stone, oak, acacia), any corner
    clear_grid(gid, gn);
    { int p[9] = { 1, 0, 0, 1, 1, 0, 1, 1, 1 }; for (int i = 0; i < 9; i++) if (p[i]) { gid[i] = WC_B_STONE; gn[i] = 1; } }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_STAIRS_BASE && on == 4);
    clear_grid(gid, gn);
    { int p[9] = { 0, 0, 1, 0, 1, 1, 1, 1, 1 }; for (int i = 0; i < 9; i++) if (p[i]) { gid[i] = WC_B_PLANKS_ACACIA; gn[i] = 1; } }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_STAIRS_BASE + 6 * 8 && on == 4);
    clear_grid(gid, gn);
    { int p[9] = { 1, 1, 1, 1, 1, 0, 1, 0, 0 }; for (int i = 0; i < 9; i++) if (p[i]) { gid[i] = WC_B_PLANKS_BIRCH; gn[i] = 1; } }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_STAIRS_BASE + 4 * 8 && on == 4);
    // doors of the other woods: 2x3 of their planks -> 3 doors, table only
    for (int w = 0; w < 3; w++) {
        int pl = w == 0 ? WC_B_PLANKS_BIRCH : w == 1 ? WC_B_PLANKS_SPRUCE : WC_B_PLANKS_ACACIA;
        int dv = w == 0 ? WC_B_BIRCH_DOOR : w == 1 ? WC_B_SPRUCE_DOOR : WC_B_ACACIA_DOOR;
        clear_grid(gid, gn);
        for (int i = 0; i < 3; i++) { gid[i * 3] = pl; gn[i * 3] = 1; gid[i * 3 + 1] = pl; gn[i * 3 + 1] = 1; }
        CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
        CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == dv && on == 3);
    }
    // bed: 3 wool over 3 planks -> 1 bed
    clear_grid(gid, gn);
    for (int i = 0; i < 3; i++) { gid[i] = WC_B_WHITE_WOOL; gn[i] = 1; gid[3 + i] = WC_B_PLANKS; gn[3 + i] = 1; }
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_BED_BASE && on == 1);
    // bucket: V of three iron ingots -> 1 empty bucket, table only
    clear_grid(gid, gn);
    for (int i = 0; i < 4; i++) { gid[i / 2 * 3 + i % 2] = WC_I_IRON_INGOT; gn[i / 2 * 3 + i % 2] = 1; }
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));   // no 2x2 iron recipe
    clear_grid(gid, gn); gid[0] = WC_I_IRON_INGOT; gn[0] = 1; gid[2] = WC_I_IRON_INGOT; gn[2] = 1;
    gid[4] = WC_I_IRON_INGOT; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_BUCKET && on == 1);
    // lot 0.1.801 redstone: lever (stick over cobblestone), redstone torch
    // (redstone over stick), iron door (2x3 iron ingots -> 3 doors)
    clear_grid(gid, gn); gid[1] = WC_I_STICK; gn[1] = 1; gid[4] = WC_B_COBBLESTONE; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_LEVER_OFF && on == 1);
    clear_grid(gid, gn); gid[1] = WC_B_REDSTONE_ORE; gn[1] = 1; gid[4] = WC_I_STICK; gn[4] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_B_REDSTONE_TORCH && on == 1);
    clear_grid(gid, gn);
    for (int i = 0; i < 6; i++) { gid[(i / 2) * 3 + (i % 2)] = WC_I_IRON_INGOT; gn[(i / 2) * 3 + (i % 2)] = 1; }
    CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
    CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_IRON_DOOR && on == 3);
    // lot 0.1.831: flint and steel (shapeless iron ingot + flint), mine tier of quartz ore
    clear_grid(gid, gn);
    gid[0] = WC_I_IRON_INGOT; gn[0] = 1; gid[1] = WC_I_FLINT; gn[1] = 1;
    CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_I_FLINT_AND_STEEL && on == 1);
    CHECK(wc::mine_require(WC_B_NETHER_QUARTZ_ORE) == 1);
    CHECK(wc::mine_require(WC_B_OBSIDIAN) == 4);   /* diamond pickaxe only */
    CHECK(wc::mine_tool_of(WC_I_IRON_PICKAXE) < wc::mine_require(WC_B_OBSIDIAN));
    CHECK(wc::mine_tool_of(WC_I_DIAMOND_PICKAXE) >= wc::mine_require(WC_B_OBSIDIAN));
    CHECK(wc::mine_require(WC_B_NETHERRACK) == 0);
    CHECK(wc::mine_require(WC_B_NETHER_BRICKS) == 1);
    CHECK(wc::mine_require(WC_B_NETHER_BRICK_FENCE) == 1);

    // ---- lot 0.1.883: armor, enchant, durability and new recipes ----------
    {
        // armor: slot, defense points, durability, Protection EPF, wear
        CHECK(armor_slot_of(WC_I_IRON_HELMET) == 0 && armor_slot_of(WC_I_IRON_CHESTPLATE) == 1 &&
              armor_slot_of(WC_I_IRON_LEGGINGS) == 2 && armor_slot_of(WC_I_IRON_BOOTS) == 3);
        CHECK(armor_slot_of(WC_I_BOW) == -1 && armor_def(WC_I_IRON_CHESTPLATE) == 6 &&
              armor_def(WC_I_DIAMOND_CHESTPLATE) == 8 && armor_def(WC_I_LEATHER_CHESTPLATE) == 3);
        CHECK(item_max_dur(WC_I_BOW) == 384 && item_max_dur(WC_I_SHEARS) == 238 &&
              item_max_dur(WC_I_SHIELD) == 336 && item_max_dur(WC_I_IRON_CHESTPLATE) == 240 &&
              item_max_dur(WC_I_DIAMOND_BOOTS) == 429 && item_max_dur(WC_B_STONE) == 0);
        CHECK(is_durable(WC_I_BOW) && is_durable(WC_I_SHIELD) && is_durable(WC_I_SHEARS) &&
              is_durable(WC_I_IRON_BOOTS) && !is_durable(WC_I_ARROW));
        Inventory a;
        a.clear();
        a.set_slot(27, WC_I_BOW, 1);
        CHECK(a.sdur[27] == 384 && a.sench[27] == 0);
        CHECK(!a.wear_selected(383) && a.sdur[27] == 1);
        CHECK(a.wear_selected(1) && a.sid[27] == 0 && a.sdur[27] == 0);   /* breaks at 0 */
        a.aid[0] = WC_I_IRON_HELMET; a.adur[0] = 165; a.aench[0] = 0;
        a.aid[1] = WC_I_IRON_CHESTPLATE; a.adur[1] = 240; a.aench[1] = wc_ench_set(0, WC_ENCH_PROTECTION, 1);
        a.aid[2] = WC_I_IRON_LEGGINGS; a.adur[2] = 225; a.aench[2] = wc_ench_set(0, WC_ENCH_PROTECTION, 2);
        a.aid[3] = WC_I_IRON_BOOTS; a.adur[3] = 195; a.aench[3] = 0;
        CHECK(a.armor_points() == 2 + 6 + 5 + 2 && a.armor_epf() == 3);
        CHECK(a.wear_armor(1) == 0 && a.adur[0] == 164);
        a.adur[3] = 1;
        CHECK(a.wear_armor(1) == 1 && a.aid[3] == 0 && a.adur[3] == 0);
        CHECK(a.armor_points() == 13);
        // recipes: shears (2 iron diagonal), shield, armor, enchanting table,
        // blaze powder
        clear_grid(gid, gn); gid[1] = WC_I_IRON_INGOT; gn[1] = 1; gid[3] = WC_I_IRON_INGOT; gn[3] = 1;
        CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_I_SHEARS && on == 1);
        clear_grid(gid, gn);
        int sp[9] = { WC_B_PLANKS, WC_I_IRON_INGOT, WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS, WC_B_PLANKS, 0, WC_B_PLANKS, 0 };
        for (int i = 0; i < 9; i++) { gid[i] = sp[i]; gn[i] = sp[i] ? 1 : 0; }
        CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));
        CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_SHIELD && on == 1);
        clear_grid(gid, gn);
        int hp[9] = { WC_I_IRON_INGOT, WC_I_IRON_INGOT, WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, 0, 0, 0 };
        for (int i = 0; i < 9; i++) { gid[i] = hp[i]; gn[i] = hp[i] ? 1 : 0; }
        CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_IRON_HELMET && on == 1);
        CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));   /* 3 wide: table only */
        clear_grid(gid, gn);
        int bp[9] = { WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, WC_I_IRON_INGOT, 0, WC_I_IRON_INGOT, 0, 0, 0 };
        for (int i = 0; i < 9; i++) { gid[i] = bp[i]; gn[i] = bp[i] ? 1 : 0; }
        CHECK(!c.match_grid(gid, gn, 2, &oid, &on, &ri));   /* 3 wide: table only */
        CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_I_IRON_BOOTS && on == 1);
        clear_grid(gid, gn);
        int ep[9] = { 0, WC_I_BOOK, 0, WC_I_DIAMOND, WC_B_OBSIDIAN, WC_I_DIAMOND, WC_B_OBSIDIAN, WC_B_OBSIDIAN, WC_B_OBSIDIAN };
        for (int i = 0; i < 9; i++) { gid[i] = ep[i]; gn[i] = ep[i] ? 1 : 0; }
        CHECK(c.match_grid(gid, gn, 3, &oid, &on, &ri) && oid == WC_B_ENCHANTING_TABLE && on == 1);
        clear_grid(gid, gn); gid[0] = WC_I_BLAZE_ROD; gn[0] = 1;
        CHECK(c.match_grid(gid, gn, 2, &oid, &on, &ri) && oid == WC_I_BLAZE_POWDER && on == 2);
        CHECK(recipe_index(c, WC_I_DIAMOND_CHESTPLATE) >= 0 && recipe_index(c, WC_I_LEATHER_LEGGINGS) >= 0);
    }

    // ---- lot 0.1.893: enchantments (packed, effects) and nether items -----
    {
        // packed: 3 bits per enchantment, 9 enchantments in one int
        CHECK(WC_ENCH_N == 9 && wc_ench_def_of(WC_ENCH_POWER)->max_level == 5 &&
              wc_ench_def_of(WC_ENCH_PROTECTION)->max_level == 4 &&
              wc_ench_def_of(WC_ENCH_EFFICIENCY)->max_level == 5 &&
              wc_ench_def_of(WC_ENCH_UNBREAKING)->max_level == 3 &&
              wc_ench_def_of(WC_ENCH_KNOCKBACK)->max_level == 2 &&
              wc_ench_def_of(WC_ENCH_SHARPNESS)->max_level == 5 &&
              wc_ench_def_of(WC_ENCH_LOOTING)->max_level == 3 &&
              wc_ench_def_of(WC_ENCH_FORTUNE)->max_level == 3 &&
              wc_ench_def_of(WC_ENCH_SILK_TOUCH)->max_level == 1);
        int p = 0;
        p = wc_ench_set(p, WC_ENCH_POWER, 4);
        p = wc_ench_set(p, WC_ENCH_UNBREAKING, 3);
        CHECK(wc_ench_get(p, WC_ENCH_POWER) == 4 && wc_ench_get(p, WC_ENCH_UNBREAKING) == 3 &&
              wc_ench_get(p, WC_ENCH_SHARPNESS) == 0);
        CHECK(wc_ench_set(p, WC_ENCH_POWER, 9) && wc_ench_get(wc_ench_set(p, WC_ENCH_POWER, 9), WC_ENCH_POWER) == 5);
        // item classes: who accepts which enchantment
        CHECK(wc_ench_accepts(WC_I_BOW, WC_ENCH_POWER) && wc_ench_accepts(WC_I_BOW, WC_ENCH_UNBREAKING) &&
              !wc_ench_accepts(WC_I_BOW, WC_ENCH_SHARPNESS));
        CHECK(wc_ench_accepts(WC_I_IRON_CHESTPLATE, WC_ENCH_PROTECTION) &&
              wc_ench_accepts(WC_I_DIAMOND_BOOTS, WC_ENCH_UNBREAKING) &&
              !wc_ench_accepts(WC_I_IRON_CHESTPLATE, WC_ENCH_POWER));
        CHECK(wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_SHARPNESS) &&
              wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_KNOCKBACK) &&
              wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_LOOTING) &&
              wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_UNBREAKING) &&
              !wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_EFFICIENCY));
        CHECK(wc_ench_accepts(WC_I_IRON_PICKAXE, WC_ENCH_EFFICIENCY) &&
              wc_ench_accepts(WC_I_SHEARS, WC_ENCH_EFFICIENCY) &&
              wc_ench_accepts(WC_I_SHIELD, WC_ENCH_UNBREAKING) &&
              !wc_ench_accepts(WC_I_ARROW, WC_ENCH_UNBREAKING));
        int v = wc_ench_valid_packed(WC_I_BOW, p);   /* Power 4 kept, Unbreaking 3 kept */
        CHECK(wc_ench_get(v, WC_ENCH_POWER) == 4 && wc_ench_get(v, WC_ENCH_UNBREAKING) == 3);
        int w = wc_ench_valid_packed(WC_I_BOW, wc_ench_set(0, WC_ENCH_SHARPNESS, 3));
        CHECK(w == 0);                                /* a sword enchant on a bow is dropped */
        // effects: Sharpness +1 I, +2 IV, +3 V; Efficiency divides by 1+L*L
        CHECK(wc_sharpness_bonus(0) == 0 && wc_sharpness_bonus(1) == 1 && wc_sharpness_bonus(2) == 1 &&
              wc_sharpness_bonus(4) == 2 && wc_sharpness_bonus(5) == 3 && wc_sharpness_bonus(7) == 4);
        CHECK(wc_efficiency_ticks(90, 0) == 90 && wc_efficiency_ticks(90, 1) == 45 &&
              wc_efficiency_ticks(90, 2) == 18 && wc_efficiency_ticks(90, 5) == 3);
        // Unbreaking: only 1 use in (L+1) wears the item
        CHECK(!wc_unbreaking_keeps(0, 0) && wc_unbreaking_keeps(2, 1) && wc_unbreaking_keeps(2, 2) &&
              !wc_unbreaking_keeps(2, 3));
        // wear on an Unbreaking item: the item survives more than its durability uses
        Inventory u;
        u.clear();
        u.set_slot(27, WC_I_BOW, 1);
        u.sench[27] = wc_ench_set(0, WC_ENCH_UNBREAKING, 3);
        int wears = 0;
        for (int k = 0; k < 40; k++) { int d0 = u.sdur[27]; u.wear_selected(1); if (u.sdur[27] != d0) wears++; }
        CHECK(wears == 10);    /* 1 use in 4 wears a level 3 Unbreaking item */
        // a Protection enchanted chest piece lowers damage more: EPF 4 = 16 %
        Inventory q;
        q.clear();
        q.aid[1] = WC_I_DIAMOND_CHESTPLATE; q.adur[1] = 528;
        q.aench[1] = wc_ench_set(0, WC_ENCH_PROTECTION, 4);
        CHECK(q.armor_points() == 8 && q.armor_epf() == 4);
        // give_kept returns an enchanted, worn item with its state
        Inventory g;
        g.clear();
        CHECK(g.give_kept(WC_I_IRON_SWORD, 1, 100, p) == 0);
        CHECK(g.sid[0] == WC_I_IRON_SWORD && g.sdur[0] == 100 && g.sench[0] == p);
        // tier for the armor on the arm: 1 leather, 2 iron, 3 diamond
        CHECK(armor_tier_of(WC_I_LEATHER_HELMET) == 1 && armor_tier_of(WC_I_IRON_BOOTS) == 2 &&
              armor_tier_of(WC_I_DIAMOND_CHESTPLATE) == 3 && armor_tier_of(WC_I_BOW) == 0);
        // nether wart item and lapis ore block appended after the old ids
        CHECK(is_durable(WC_I_NETHER_WART) == 0 && stack_max(WC_I_NETHER_WART) == 64);
        CHECK((int)WC_B_LAPIS_ORE == (int)WC_B_ENCHANTING_TABLE + 1 &&
              (int)WC_B_NETHER_WART == (int)WC_B_LAPIS_ORE + 1);
        CHECK(mine_require(WC_B_LAPIS_ORE) == 2 && mine_require(WC_B_NETHER_WART) == 1);
        // lot 0.1.894: Fortune and Silk Touch on tools and shears only
        CHECK(wc_ench_accepts(WC_I_DIAMOND_PICKAXE, WC_ENCH_FORTUNE) &&
              wc_ench_accepts(WC_I_IRON_PICKAXE, WC_ENCH_SILK_TOUCH) &&
              wc_ench_accepts(WC_I_SHEARS, WC_ENCH_FORTUNE) &&
              !wc_ench_accepts(WC_I_DIAMOND_SWORD, WC_ENCH_FORTUNE) &&
              !wc_ench_accepts(WC_I_BOW, WC_ENCH_SILK_TOUCH) &&
              !wc_ench_accepts(WC_I_IRON_HELMET, WC_ENCH_FORTUNE));
        CHECK(wc_ench_get(wc_ench_set(0, WC_ENCH_SILK_TOUCH, 9), WC_ENCH_SILK_TOUCH) == 1);
        int fp = wc_ench_set(0, WC_ENCH_EFFICIENCY, 5);
        fp = wc_ench_set(fp, WC_ENCH_UNBREAKING, 3);
        fp = wc_ench_set(fp, WC_ENCH_FORTUNE, 3);
        fp = wc_ench_set(fp, WC_ENCH_SILK_TOUCH, 1);
        CHECK(wc_ench_get(fp, WC_ENCH_EFFICIENCY) == 5 && wc_ench_get(fp, WC_ENCH_FORTUNE) == 3 &&
              wc_ench_get(fp, WC_ENCH_SILK_TOUCH) == 1);
        CHECK(wc_ench_valid_packed(WC_I_DIAMOND_PICKAXE, fp) == fp);
        int fsw = wc_ench_valid_packed(WC_I_DIAMOND_SWORD, fp);
        CHECK(wc_ench_get(fsw, WC_ENCH_UNBREAKING) == 3 && wc_ench_get(fsw, WC_ENCH_FORTUNE) == 0 &&
              wc_ench_get(fsw, WC_ENCH_SILK_TOUCH) == 0 && wc_ench_get(fsw, WC_ENCH_EFFICIENCY) == 0);
        // Fortune: multiplier 1..(L+1), deterministic for a hash
        CHECK(wc_fortune_mult(0, 12345u) == 1 && wc_fortune_mult(1, 12345u) >= 1 &&
              wc_fortune_mult(1, 12345u) <= 2 && wc_fortune_mult(3, 12345u) >= 1 &&
              wc_fortune_mult(3, 12345u) <= 4 && wc_fortune_mult(3, 12345u) == wc_fortune_mult(3, 12345u));
        int m1 = 0, m2 = 0, m3 = 0, m4 = 0;
        for (uint32_t h = 0; h < 400; h++) {
            int v = wc_fortune_mult(3, h);
            if (v == 1) m1++; else if (v == 2) m2++; else if (v == 3) m3++; else if (v == 4) m4++;
        }
        CHECK(m1 == 100 && m2 == 100 && m3 == 100 && m4 == 100);
        // Silk Touch: blocks that drop themselves, not crops or plants
        CHECK(wc_silk_touch_block(WC_B_STONE) && wc_silk_touch_block(WC_B_LAPIS_ORE) &&
              wc_silk_touch_block(WC_B_GRASS) && wc_silk_touch_block(WC_B_GLASS) &&
              wc_silk_touch_block(WC_B_BOOKSHELF) && wc_silk_touch_block(WC_B_DIAMOND_ORE));
        CHECK(!wc_silk_touch_block(WC_B_WHEAT_3) && !wc_silk_touch_block(WC_B_TALL_GRASS) &&
              !wc_silk_touch_block(WC_B_NETHER_WART) && !wc_silk_touch_block(WC_B_WATER));
        // Nether wart replanting target
        CHECK(wc_can_plant_wart(WC_B_SOUL_SAND) && !wc_can_plant_wart(WC_B_NETHERRACK) &&
              !wc_can_plant_wart(WC_B_SAND));
        // lot 0.1.944: potions, brewing recipes and effects
        CHECK((int)WC_B_BREWING_STAND == (int)WC_B_NETHER_WART + 1);
        CHECK((int)WC_I_GLASS_BOTTLE == (int)WC_I_NETHER_WART + 1);
        CHECK(wc_brew_result(WC_I_POTION_WATER, WC_I_NETHER_WART) == WC_I_POTION_AWKWARD);
        CHECK(wc_brew_result(WC_I_POTION_AWKWARD, WC_I_GHAST_TEAR) == WC_I_POTION_HEALING);
        CHECK(wc_brew_result(WC_I_POTION_AWKWARD, WC_I_BLAZE_POWDER) == WC_I_POTION_STRENGTH);
        CHECK(wc_brew_result(WC_I_POTION_AWKWARD, WC_I_SUGAR) == WC_I_POTION_SPEED);
        CHECK(wc_brew_result(WC_I_POTION_STRENGTH, WC_I_REDSTONE_DUST) == WC_I_POTION_STRENGTH_LONG);
        CHECK(wc_brew_result(WC_I_POTION_SPEED, WC_I_REDSTONE_DUST) == WC_I_POTION_SPEED_LONG);
        CHECK(wc_brew_result(WC_I_POTION_HEALING, WC_I_REDSTONE_DUST) == 0);
        CHECK(wc_brew_result(WC_I_POTION_WATER, WC_I_SUGAR) == 0);
        CHECK(wc_brew_result(WC_I_POTION_SPEED, WC_I_SUGAR) == 0);
        CHECK(wc_brew_result(WC_I_POTION_AWKWARD, WC_I_REDSTONE_DUST) == 0);
        CHECK(wc_brew_pick(WC_I_POTION_WATER, 1, 0, 0, 0, 0) == WC_I_NETHER_WART);
        CHECK(wc_brew_pick(WC_I_POTION_WATER, 0, 1, 1, 1, 1) == 0);
        CHECK(wc_brew_pick(WC_I_POTION_AWKWARD, 0, 1, 1, 1, 1) == WC_I_GHAST_TEAR);
        CHECK(wc_brew_pick(WC_I_POTION_AWKWARD, 0, 0, 1, 1, 1) == WC_I_SUGAR);
        CHECK(wc_brew_pick(WC_I_POTION_AWKWARD, 0, 0, 0, 1, 1) == WC_I_BLAZE_POWDER);
        CHECK(wc_brew_pick(WC_I_POTION_AWKWARD, 0, 0, 0, 0, 1) == 0);
        CHECK(wc_brew_pick(WC_I_POTION_STRENGTH, 1, 1, 1, 1, 1) == WC_I_REDSTONE_DUST);
        CHECK(wc_brew_pick(WC_I_POTION_SPEED, 1, 1, 1, 1, 0) == 0);
        CHECK(wc_potion_effect(WC_I_POTION_HEALING) == WC_FX_HEAL &&
              wc_potion_effect(WC_I_POTION_STRENGTH) == WC_FX_STRENGTH &&
              wc_potion_effect(WC_I_POTION_STRENGTH_LONG) == WC_FX_STRENGTH &&
              wc_potion_effect(WC_I_POTION_SPEED) == WC_FX_SPEED &&
              wc_potion_effect(WC_I_POTION_SPEED_LONG) == WC_FX_SPEED &&
              wc_potion_effect(WC_I_POTION_WATER) == WC_FX_NONE &&
              wc_potion_effect(WC_I_POTION_AWKWARD) == WC_FX_NONE &&
              wc_potion_effect(WC_I_SUGAR) == WC_FX_NONE);
        CHECK(wc_potion_is_drink(WC_I_POTION_WATER) && wc_potion_is_drink(WC_I_POTION_AWKWARD) &&
              wc_potion_is_drink(WC_I_POTION_HEALING) && wc_potion_is_drink(WC_I_POTION_SPEED_LONG) &&
              !wc_potion_is_drink(WC_I_GLASS_BOTTLE) && !wc_potion_is_drink(WC_I_BLAZE_POWDER));
        CHECK(wc_potion_ticks(WC_I_POTION_STRENGTH) == 3600 && wc_potion_ticks(WC_I_POTION_SPEED) == 3600 &&
              wc_potion_ticks(WC_I_POTION_STRENGTH_LONG) == 9600 &&
              wc_potion_ticks(WC_I_POTION_SPEED_LONG) == 9600 &&
              wc_potion_ticks(WC_I_POTION_HEALING) == 0);
        CHECK(wc_potion_heal_amount() == 4 && wc_potion_strength_bonus(0) == 0 &&
              wc_potion_strength_bonus(1) == 3 && wc_potion_speed_q8(0) == 256 && wc_potion_speed_q8(1) == 307);
        CHECK(wc_redstone_drop(0) == 4 && wc_redstone_drop(1) == 5);
        // lot 0.1.945: the three fixed villager offers
        CHECK(wc_trade_count() == 3);
        {
            const WcTradeOffer *o = wc_trade_offer(0);
            CHECK(o && o->in_id == WC_I_WHEAT && o->in_n == 20 &&
                  o->out_id == WC_I_EMERALD && o->out_n == 1);
            o = wc_trade_offer(1);
            CHECK(o && o->in_id == WC_I_EMERALD && o->in_n == 1 &&
                  o->out_id == WC_I_BREAD && o->out_n == 3);
            o = wc_trade_offer(2);
            CHECK(o && o->in_id == WC_I_EMERALD && o->in_n == 3 &&
                  o->out_id == WC_I_IRON_PICKAXE && o->out_n == 1);
            CHECK(wc_trade_offer(3) == 0 && wc_trade_offer(-1) == 0);
        }
        // lot 0.1.951: village chest loot (weighted, deterministic, worn tools)
        {
            int sid[27], sn[27], sdur[27];
            int n = wc_village_chest_loot(12345, 10, 20, 30, sid, sn, sdur, 27);
            CHECK(n >= 1 && n <= 27);
            int tot = 0, tools = 0;
            for (int i = 0; i < n; i++) {
                CHECK(sid[i] >= WC_I_STICK && sid[i] < WC_ITEM_COUNT);
                CHECK(sn[i] >= 1);
                tot += sn[i];
                if (is_tool(sid[i])) {
                    tools++;
                    CHECK(sdur[i] > 0 && sdur[i] < item_max_dur(sid[i]));
                } else CHECK(sdur[i] == 0);
            }
            CHECK(tot >= 3);
            // same seed and position: same chest; another position: other chest
            int sid2[27], sn2[27], sd2[27];
            int n2 = wc_village_chest_loot(12345, 10, 20, 30, sid2, sn2, sd2, 27);
            CHECK(n2 == n);
            for (int i = 0; i < n; i++) CHECK(sid2[i] == sid[i] && sn2[i] == sn[i] && sd2[i] == sdur[i]);
            int diff = 0;
            for (int k = 0; k < 20; k++) {
                int a[27], b[27], d[27], e[27];
                int na = wc_village_chest_loot(777, k, 40, 50, a, b, d, 27);
                int nb = wc_village_chest_loot(777, k + 1, 40, 50, e, b, d, 27);
                if (na != nb) diff++;
                else for (int i = 0; i < na; i++) if (a[i] != e[i]) { diff++; break; }
            }
            CHECK(diff > 10);
            // across many chests the table yields every loot family
            int seen[WC_ITEM_COUNT];
            for (int i = 0; i < WC_ITEM_COUNT; i++) seen[i] = 0;
            for (int k = 0; k < 400; k++) {
                int a[27], b[27], d[27];
                int na = wc_village_chest_loot(99, k, 60 + k / 20, 70, a, b, d, 27);
                for (int i = 0; i < na; i++) seen[a[i]]++;
            }
            CHECK(seen[WC_I_BREAD] > 0 && seen[WC_I_WHEAT] > 0 && seen[WC_I_APPLE] > 0 &&
                  seen[WC_I_CARROT] > 0 && seen[WC_I_POTATO] > 0 && seen[WC_I_COAL] > 0 &&
                  seen[WC_I_IRON_INGOT] > 0 && seen[WC_I_EMERALD] > 0 && seen[WC_I_BUCKET] > 0 &&
                  (seen[WC_I_IRON_PICKAXE] + seen[WC_I_IRON_SWORD] + seen[WC_I_IRON_AXE] +
                   seen[WC_I_IRON_SHOVEL] + seen[WC_I_IRON_HOE]) > 0);
            // emerald is rarer than bread (weight 2 against 8)
            CHECK(seen[WC_I_EMERALD] < seen[WC_I_BREAD]);
            // food values of the new items
            CHECK(food_value(WC_I_APPLE) == 4 && food_value(WC_I_CARROT) == 3 &&
                  food_value(WC_I_POTATO) == 1 && food_value(WC_I_ROTTEN_FLESH) == 4 &&
                  food_value(WC_I_BONE) == 0 && food_value(WC_I_GUNPOWDER) == 0);
        }
        // lot 0.1.952: Nether fortress chest loot (weighted, deterministic,
        // worn golden sword, other domain than the village chests)
        {
            int sid[27], sn[27], sdur[27];
            int n = wc_fortress_chest_loot(12345, 10, 20, 30, sid, sn, sdur, 27);
            CHECK(n >= 1 && n <= 27);
            int tot = 0, swords = 0;
            for (int i = 0; i < n; i++) {
                CHECK(sid[i] == WC_I_GOLD_INGOT || sid[i] == WC_I_IRON_INGOT ||
                      sid[i] == WC_I_NETHER_WART || sid[i] == WC_I_DIAMOND ||
                      sid[i] == WC_I_FLINT_AND_STEEL || sid[i] == WC_I_GOLD_SWORD ||
                      sid[i] == WC_B_OBSIDIAN);
                CHECK(sn[i] >= 1);
                tot += sn[i];
                if (sid[i] == WC_I_GOLD_SWORD) {
                    swords++;
                    CHECK(sdur[i] > 0 && sdur[i] < item_max_dur(WC_I_GOLD_SWORD));
                } else CHECK(sdur[i] == 0);
            }
            CHECK(tot >= 2);
            int sid2[27], sn2[27], sd2[27];
            int n2 = wc_fortress_chest_loot(12345, 10, 20, 30, sid2, sn2, sd2, 27);
            CHECK(n2 == n);
            for (int i = 0; i < n; i++) CHECK(sid2[i] == sid[i] && sn2[i] == sn[i] && sd2[i] == sdur[i]);
            // the same position gives another chest for a fortress than for a village
            int vs[27], vn[27], vd[27];
            int vn_slots = wc_village_chest_loot(12345, 10, 20, 30, vs, vn, vd, 27);
            int same = (vn_slots == n);
            if (same) for (int i = 0; i < n; i++) if (vs[i] != sid[i] || vn[i] != sn[i]) { same = 0; break; }
            CHECK(!same);
            int seen[WC_ITEM_COUNT];
            for (int i = 0; i < WC_ITEM_COUNT; i++) seen[i] = 0;
            for (int k = 0; k < 400; k++) {
                int a[27], b[27], d[27];
                int na = wc_fortress_chest_loot(99, k, 60 + k / 20, 70, a, b, d, 27);
                for (int i = 0; i < na; i++) seen[a[i]]++;
            }
            CHECK(seen[WC_I_GOLD_INGOT] > 0 && seen[WC_I_IRON_INGOT] > 0 &&
                  seen[WC_I_NETHER_WART] > 0 && seen[WC_I_DIAMOND] > 0 &&
                  seen[WC_I_FLINT_AND_STEEL] > 0 && seen[WC_I_GOLD_SWORD] > 0 &&
                  seen[WC_B_OBSIDIAN] > 0);
            // gold ingots are more common than diamonds (15 against 5)
            CHECK(seen[WC_I_DIAMOND] < seen[WC_I_GOLD_INGOT]);
            CHECK(swords >= 0);
        }
        // lot 0.1.958: buried dungeon chest loot (weighted, deterministic,
        // worn iron tools, other domain than village and fortress chests)
        {
            int sid[27], sn[27], sdur[27];
            int n = wc_dungeon_chest_loot(12345, 10, 20, 30, sid, sn, sdur, 27);
            CHECK(n >= 1 && n <= 27);
            int tot = 0, tools = 0;
            for (int i = 0; i < n; i++) {
                CHECK(sid[i] == WC_I_GUNPOWDER || sid[i] == WC_I_STRING ||
                      sid[i] == WC_I_WHEAT || sid[i] == WC_I_BREAD ||
                      sid[i] == WC_I_BUCKET || sid[i] == WC_I_IRON_INGOT ||
                      sid[i] == WC_I_GOLD_INGOT || sid[i] == WC_I_REDSTONE_DUST ||
                      sid[i] == WC_I_DIAMOND || sid[i] == WC_I_COAL ||
                      sid[i] == WC_I_BONE || sid[i] == WC_I_ROTTEN_FLESH ||
                      sid[i] == WC_I_IRON_PICKAXE || sid[i] == WC_I_IRON_SWORD ||
                      sid[i] == WC_I_IRON_AXE || sid[i] == WC_I_IRON_SHOVEL ||
                      sid[i] == WC_I_IRON_HOE);
                CHECK(sn[i] >= 1);
                tot += sn[i];
                if (sid[i] >= WC_I_IRON_PICKAXE && sid[i] <= WC_I_IRON_HOE && sid[i] != WC_I_DIAMOND) {
                    CHECK(armor_slot_of(sid[i]) < 0 && is_tool(sid[i]));
                    tools++;
                    CHECK(sdur[i] > 0 && sdur[i] < item_max_dur(sid[i]));
                } else if (sid[i] == WC_I_IRON_PICKAXE || sid[i] == WC_I_IRON_SWORD ||
                           sid[i] == WC_I_IRON_AXE || sid[i] == WC_I_IRON_SHOVEL ||
                           sid[i] == WC_I_IRON_HOE) {
                    tools++;
                    CHECK(sdur[i] > 0 && sdur[i] < item_max_dur(sid[i]));
                } else CHECK(sdur[i] == 0);
            }
            CHECK(tot >= 1);
            int sid2[27], sn2[27], sd2[27];
            int n2 = wc_dungeon_chest_loot(12345, 10, 20, 30, sid2, sn2, sd2, 27);
            CHECK(n2 == n);
            for (int i = 0; i < n; i++) CHECK(sid2[i] == sid[i] && sn2[i] == sn[i] && sd2[i] == sdur[i]);
            int vs[27], vn[27], vd[27];
            int vn_slots = wc_village_chest_loot(12345, 10, 20, 30, vs, vn, vd, 27);
            int same = (vn_slots == n);
            if (same) for (int i = 0; i < n; i++) if (vs[i] != sid[i] || vn[i] != sn[i]) { same = 0; break; }
            CHECK(!same);
            int seen[WC_ITEM_COUNT];
            for (int i = 0; i < WC_ITEM_COUNT; i++) seen[i] = 0;
            for (int k = 0; k < 600; k++) {
                int a[27], b[27], d[27];
                int na = wc_dungeon_chest_loot(99, k, 40 + k / 20, 50, a, b, d, 27);
                for (int i = 0; i < na; i++) seen[a[i]]++;
            }
            CHECK(seen[WC_I_GUNPOWDER] > 0 && seen[WC_I_STRING] > 0 &&
                  seen[WC_I_WHEAT] > 0 && seen[WC_I_BREAD] > 0 &&
                  seen[WC_I_BUCKET] > 0 && seen[WC_I_IRON_INGOT] > 0 &&
                  seen[WC_I_GOLD_INGOT] > 0 && seen[WC_I_REDSTONE_DUST] > 0 &&
                  seen[WC_I_DIAMOND] > 0 && seen[WC_I_COAL] > 0 &&
                  seen[WC_I_BONE] > 0 && seen[WC_I_ROTTEN_FLESH] > 0 &&
                  (seen[WC_I_IRON_PICKAXE] + seen[WC_I_IRON_SWORD] +
                   seen[WC_I_IRON_AXE] + seen[WC_I_IRON_SHOVEL] + seen[WC_I_IRON_HOE]) > 0);
            CHECK(seen[WC_I_DIAMOND] < seen[WC_I_COAL]);
            CHECK(tools >= 0);
        }
        {
            Crafting pc;
            pc.init();
            int ri = recipe_index(pc, WC_B_BREWING_STAND);
            CHECK(ri >= 0 && pc.r[ri].out_count == 1 && pc.r[ri].shaped == 1 &&
                  pc.r[ri].pat[1] == WC_I_BLAZE_ROD && pc.r[ri].pat[3] == WC_B_STONE &&
                  pc.r[ri].pat[4] == WC_B_STONE && pc.r[ri].pat[5] == WC_B_STONE);
            int gi = recipe_index(pc, WC_I_GLASS_BOTTLE);
            CHECK(gi >= 0 && pc.r[gi].out_count == 3 && pc.r[gi].shaped == 1 &&
                  pc.r[gi].pat[0] == WC_B_GLASS && pc.r[gi].pat[2] == WC_B_GLASS &&
                  pc.r[gi].pat[4] == WC_B_GLASS);
        }
    }

    // Options defaults and bounds.
    Options o;
    o.defaults();
    CHECK(o.render_distance == 24 && o.sound == 1 && o.sensitivity == 5 && o.fov == 70);

    // Item ids stay in the documented order for the save blob.
    CHECK((int)WC_I_STICK == (int)WC_BLOCK_COUNT);
    CHECK((int)WC_ITEM_COUNT == 265);   /* 260 of 0.1.951 + spawner block shift + 4 gold armor items 0.1.963 */
    CHECK((int)WC_BLOCK_COUNT == 174);   /* 173 of 0.1.944 + monster spawner 0.1.963 */
    CHECK((int)WC_B_ENCHANTING_TABLE == (int)WC_B_NETHER_BRICK_FENCE + 1);
    CHECK((int)WC_I_LAPIS == (int)WC_I_BLAZE_POWDER + 1 &&
          (int)WC_I_BOOK == (int)WC_I_LAPIS + 1 &&
          (int)WC_I_SHIELD == (int)WC_I_BOOK + 1 &&
          (int)WC_I_LEATHER_HELMET == (int)WC_I_SHIELD + 1 &&
          (int)WC_I_DIAMOND_BOOTS == (int)WC_I_LEATHER_HELMET + 11 &&
          (int)WC_I_NETHER_WART == (int)WC_I_DIAMOND_BOOTS + 1 &&
          (int)WC_I_GLASS_BOTTLE == (int)WC_I_NETHER_WART + 1 &&
          (int)WC_I_POTION_WATER == (int)WC_I_GLASS_BOTTLE + 1 &&
          (int)WC_I_POTION_AWKWARD == (int)WC_I_POTION_WATER + 1 &&
          (int)WC_I_POTION_HEALING == (int)WC_I_POTION_AWKWARD + 1 &&
          (int)WC_I_POTION_STRENGTH == (int)WC_I_POTION_HEALING + 1 &&
          (int)WC_I_POTION_STRENGTH_LONG == (int)WC_I_POTION_STRENGTH + 1 &&
          (int)WC_I_POTION_SPEED == (int)WC_I_POTION_STRENGTH_LONG + 1 &&
          (int)WC_I_POTION_SPEED_LONG == (int)WC_I_POTION_SPEED + 1 &&
          (int)WC_I_SUGAR == (int)WC_I_POTION_SPEED_LONG + 1 &&
          (int)WC_I_GHAST_TEAR == (int)WC_I_SUGAR + 1 &&
          (int)WC_I_REDSTONE_DUST == (int)WC_I_GHAST_TEAR + 1 &&
          (int)WC_I_EMERALD == (int)WC_I_REDSTONE_DUST + 1 &&
          (int)WC_I_APPLE == (int)WC_I_EMERALD + 1 &&
          (int)WC_I_CARROT == (int)WC_I_APPLE + 1 &&
          (int)WC_I_POTATO == (int)WC_I_CARROT + 1 &&
          (int)WC_I_ROTTEN_FLESH == (int)WC_I_POTATO + 1 &&
          (int)WC_I_BONE == (int)WC_I_ROTTEN_FLESH + 1 &&
          (int)WC_I_GUNPOWDER == (int)WC_I_BONE + 1 &&
          (int)WC_I_GOLD_HELMET == (int)WC_I_GUNPOWDER + 1 &&
          (int)WC_I_GOLD_BOOTS == (int)WC_I_GOLD_HELMET + 3 &&
          (int)WC_I_GOLD_BOOTS + 1 == (int)WC_ITEM_COUNT);
    CHECK((int)WC_B_NETHER_PORTAL == (int)WC_B_OBSIDIAN + 5);
    CHECK((int)WC_B_NETHER_BRICKS == (int)WC_B_NETHER_PORTAL + 1);
    CHECK((int)WC_B_NETHER_BRICK_FENCE == (int)WC_B_NETHER_BRICKS + 1);
    CHECK((int)WC_I_FLINT == (int)WC_I_LAVA_BUCKET + 1);
    CHECK((int)WC_I_FLINT_AND_STEEL == (int)WC_I_FLINT + 1);
    CHECK((int)WC_I_QUARTZ == (int)WC_I_FLINT_AND_STEEL + 1);
    // lot 0.1.669 ranges: 3 planks woods, 8 slabs x 2 halves, 7 stairs x 8
    // states, 4 beds x 2 parts, 3 more doors x 4 states, 3 buckets
    CHECK((int)WC_B_SLAB_END - (int)WC_B_SLAB_BASE == 16);
    CHECK((int)WC_B_STAIRS_END - (int)WC_B_STAIRS_BASE == 56);
    CHECK((int)WC_B_BED_END - (int)WC_B_BED_BASE == 8);
    CHECK((int)WC_B_BIRCH_DOOR == (int)WC_B_DOOR + 95);
    CHECK((int)WC_B_PLANKS_BIRCH == (int)WC_B_TORCH_CEIL + 1);
    CHECK((int)WC_I_BUCKET == (int)WC_I_STICK + 39);
    // lot 0.1.801: iron door takes the next four door states (wood index 4)
    CHECK((int)WC_B_IRON_DOOR == (int)WC_B_ACACIA_DOOR_UP_OPEN + 1);
    CHECK((int)WC_B_REDSTONE_TORCH == (int)WC_B_IRON_DOOR + 4);
    CHECK((int)WC_B_LEVER_OFF == (int)WC_B_REDSTONE_TORCH + 2);
    CHECK((int)WC_B_LEVER_ON == (int)WC_B_LEVER_OFF + 1);
    // four wall torches (+x, -x, +z, -z neighbour) then the ceiling torch
    CHECK((int)WC_B_TORCH_NZ == (int)WC_B_TORCH_PX + 3);
    CHECK((int)WC_B_TORCH_CEIL == (int)WC_B_TORCH_NZ + 1);


    // Cheat commands: pure parser shared with the C engine (wincraft_cheats.h).
    {
        wc_cheat c;
        CHECK(wc_cheat_parse_line("/give diamond 12", &c) == 0 && c.kind == WC_CHEAT_GIVE &&
              c.item == WC_B_DIAMOND_ORE && c.count == 12);
        CHECK(wc_cheat_parse_line("GIVE bread", &c) == 0 && c.item == WC_I_BREAD && c.count == 1);
        CHECK(wc_cheat_parse_line("/give 4 64", &c) == 0 && c.item == WC_B_COBBLESTONE && c.count == 64);
        CHECK(wc_cheat_parse_line("/give cobblestone 65", &c) == 2);
        CHECK(wc_cheat_parse_line("/give diamond 0", &c) == 2);
        CHECK(wc_cheat_parse_line("/give not_an_item 1", &c) == 3);
        CHECK(wc_cheat_parse_line("/give 999 1", &c) == 3);
        CHECK(wc_cheat_parse_line("/time set day", &c) == 0 && c.kind == WC_CHEAT_TIME && c.a == 1000);
        CHECK(wc_cheat_parse_line("/time noon", &c) == 0 && c.a == 6000);
        CHECK(wc_cheat_parse_line("/time set night", &c) == 0 && c.a == 13000);
        CHECK(wc_cheat_parse_line("/time set midnight", &c) == 0 && c.a == 18000);
        CHECK(wc_cheat_parse_line("/time set 12345", &c) == 0 && c.a == 12345);
        CHECK(wc_cheat_parse_line("/time set 24000", &c) == 2);
        CHECK(wc_cheat_parse_line("/heal", &c) == 0 && c.kind == WC_CHEAT_HEAL);
        CHECK(wc_cheat_parse_line("/tp 10 40 20", &c) == 0 && c.kind == WC_CHEAT_TP &&
              c.a == 10 && c.b == 40 && c.c == 20);
        CHECK(wc_cheat_parse_line("/tp 10 40", &c) == 2);
        CHECK(wc_cheat_parse_line("/tp 200 40 20", &c) == 2);
        CHECK(wc_cheat_parse_line("/seed", &c) == 0 && c.kind == WC_CHEAT_SEED && c.a == -1);
        CHECK(wc_cheat_parse_line("/seed 12345", &c) == 0 && c.kind == WC_CHEAT_SEED && c.a == 12345);
        CHECK(wc_cheat_parse_line("/seed -3", &c) == 2);
        CHECK(wc_cheat_parse_line("/liquid water col 127", &c) == 0 && c.kind == WC_CHEAT_LIQUID && c.b == 0 && c.a == 127 && c.c == 1);
        CHECK(wc_cheat_parse_line("/liquid lava row 0", &c) == 0 && c.kind == WC_CHEAT_LIQUID && c.b == 1 && c.a == 0 && c.c == 0);
        CHECK(wc_cheat_parse_line("/liquid stone col 5", &c) == 2);
        CHECK(wc_cheat_parse_line("/liquid water col 200", &c) == 2);
        CHECK(wc_cheat_parse_line("/liquid water 127", &c) == 2);
        CHECK(wc_cheat_parse_line("/god", &c) == 0 && c.kind == WC_CHEAT_GOD);
        CHECK(wc_cheat_parse_line("/fly", &c) == 0 && c.kind == WC_CHEAT_FLY);
        CHECK(wc_cheat_parse_line("/gamemode creative", &c) == 0 && c.kind == WC_CHEAT_GAMEMODE && c.a == 1);
        CHECK(wc_cheat_parse_line("/gamemode survival", &c) == 0 && c.a == 0);
        CHECK(wc_cheat_parse_line("/gamemode hardcore", &c) == 2);
        CHECK(wc_cheat_parse_line("/aa ssaa", &c) == 0 && c.kind == WC_CHEAT_AA && c.a == 2);
        CHECK(wc_cheat_parse_line("/aa ssaa3", &c) == 0 && c.kind == WC_CHEAT_AA && c.a == 3);
        CHECK(wc_cheat_parse_line("/aa fxaa", &c) == 0 && c.kind == WC_CHEAT_AA && c.a == 1);
        CHECK(wc_cheat_parse_line("/aa auto", &c) == 0 && c.kind == WC_CHEAT_AA && c.a == 0);
        CHECK(wc_cheat_parse_line("/aa off", &c) == 2);
        CHECK(wc_cheat_parse_line("/kill", &c) == 0 && c.kind == WC_CHEAT_KILL);
        CHECK(wc_cheat_parse_line("/weather rain", &c) == 0 && c.kind == WC_CHEAT_WEATHER && c.a == 1);
        CHECK(wc_cheat_parse_line("/weather clear", &c) == 0 && c.kind == WC_CHEAT_WEATHER && c.a == 0);
        CHECK(wc_cheat_parse_line("/weather storm", &c) == 2);
        CHECK(wc_cheat_parse_line("/weather", &c) == 2);
        CHECK(wc_cheat_parse_line("/help", &c) == 0 && c.kind == WC_CHEAT_HELP);
        CHECK(wc_cheat_parse_line("/give slab_stone 6", &c) == 0 && c.item == WC_B_SLAB_STONE);
        CHECK(wc_cheat_parse_line("/give slab_oak_top", &c) == 0 && c.item == WC_B_SLAB_OAK_TOP);
        CHECK(wc_cheat_parse_line("/give stairs_acacia 4", &c) == 0 && c.item == WC_B_STAIRS_BASE + 6 * 8);
        CHECK(wc_cheat_parse_line("/give bed", &c) == 0 && c.item == WC_B_BED_BASE);
        CHECK(wc_cheat_parse_line("/give birch_door 3", &c) == 0 && c.item == WC_B_BIRCH_DOOR);
        CHECK(wc_cheat_parse_line("/give spruce_door 3", &c) == 0 && c.item == WC_B_SPRUCE_DOOR);
        CHECK(wc_cheat_parse_line("/give acacia_door 3", &c) == 0 && c.item == WC_B_ACACIA_DOOR);
        CHECK(wc_cheat_parse_line("/give plans_birch", &c) == 3);
        CHECK(wc_cheat_parse_line("/give planks_birch", &c) == 0 && c.item == WC_B_PLANKS_BIRCH);
        CHECK(wc_cheat_parse_line("/give bucket", &c) == 0 && c.item == WC_I_BUCKET);
        CHECK(wc_cheat_parse_line("/give water_bucket", &c) == 0 && c.item == WC_I_WATER_BUCKET);
        CHECK(wc_cheat_parse_line("/give lava_bucket", &c) == 0 && c.item == WC_I_LAVA_BUCKET);
        CHECK(wc_cheat_parse_line("/give 100 1", &c) == 0 && c.item == 100);
        CHECK(wc_cheat_parse_line("/give 165 1", &c) == 0 && c.item == 165);
        CHECK(wc_cheat_parse_line("/give 169 1", &c) == 0 && c.item == 169);
        CHECK(wc_cheat_parse_line("/give 202 1", &c) == 0 && c.item == 202);
        CHECK(wc_cheat_parse_line("/give 203 1", &c) == 0 && c.item == 203);
        CHECK(wc_cheat_parse_line("/give 213 1", &c) == 0 && c.item == 213);
        CHECK(wc_cheat_parse_line("/give 219 1", &c) == 0 && c.item == WC_I_BOW);
        CHECK(wc_cheat_parse_line("/give 220 1", &c) == 0 && c.item == WC_I_ARROW);
        CHECK(wc_cheat_parse_line("/give 242 1", &c) == 0 && c.item == WC_I_NETHER_WART);
        CHECK(wc_cheat_parse_line("/give 243 1", &c) == 0 && c.item == WC_I_GLASS_BOTTLE);
        CHECK(wc_cheat_parse_line("/give 254 1", &c) == 0 && c.item == WC_I_EMERALD);
        CHECK(wc_cheat_parse_line("/give 255 1", &c) == 0 && c.item == WC_I_APPLE);
        CHECK(wc_cheat_parse_line("/give 265 1", &c) == 3);
        CHECK(wc_cheat_parse_line("/give apple", &c) == 0 && c.item == WC_I_APPLE);
        CHECK(wc_cheat_parse_line("/give pomme", &c) == 0 && c.item == WC_I_APPLE);
        CHECK(wc_cheat_parse_line("/give carrot", &c) == 0 && c.item == WC_I_CARROT);
        CHECK(wc_cheat_parse_line("/give potato", &c) == 0 && c.item == WC_I_POTATO);
        CHECK(wc_cheat_parse_line("/give rotten_flesh", &c) == 0 && c.item == WC_I_ROTTEN_FLESH);
        CHECK(wc_cheat_parse_line("/give chair_pourrie", &c) == 0 && c.item == WC_I_ROTTEN_FLESH);
        CHECK(wc_cheat_parse_line("/give bone", &c) == 0 && c.item == WC_I_BONE);
        CHECK(wc_cheat_parse_line("/give os", &c) == 0 && c.item == WC_I_BONE);
        CHECK(wc_cheat_parse_line("/give gunpowder", &c) == 0 && c.item == WC_I_GUNPOWDER);
        CHECK(wc_cheat_parse_line("/chesttest", &c) == 0 && c.kind == WC_CHEAT_CHESTTEST);
        CHECK(wc_cheat_parse_line("/armortest zombie", &c) == 0 &&
              c.kind == WC_CHEAT_ARMORTEST && c.item == 1 && c.a == 2);
        CHECK(wc_cheat_parse_line("/armortest skeleton diamond", &c) == 0 &&
              c.kind == WC_CHEAT_ARMORTEST && c.item == 2 && c.a == 3);
        CHECK(wc_cheat_parse_line("/armortest zombie leather", &c) == 0 && c.a == 1);
        CHECK(wc_cheat_parse_line("/armortest zombie 9", &c) == 2);
        CHECK(wc_cheat_parse_line("/armortest creeper", &c) == 0 && c.item == 0);
        CHECK(wc_cheat_parse_line("/give emerald 5", &c) == 0 && c.item == WC_I_EMERALD && c.count == 5);
        CHECK(wc_cheat_parse_line("/give emeraude", &c) == 0 && c.item == WC_I_EMERALD);
        /* lot 0.1.945: /summon is the Minecraft alias of /mob */
        CHECK(wc_cheat_parse_line("/mob villager 2", &c) == 0 && c.kind == WC_CHEAT_MOB);
        CHECK(wc_cheat_parse_line("/summon villager 2", &c) == 0 && c.kind == WC_CHEAT_MOB);
        CHECK(wc_cheat_parse_line("/summon villager", &c) == 0 && c.kind == WC_CHEAT_MOB);
        CHECK(wc_cheat_parse_line("/give brewing_stand", &c) == 0 && c.item == WC_B_BREWING_STAND);
        CHECK(wc_cheat_parse_line("/give glass_bottle", &c) == 0 && c.item == WC_I_GLASS_BOTTLE);
        CHECK(wc_cheat_parse_line("/give potion_water", &c) == 0 && c.item == WC_I_POTION_WATER);
        CHECK(wc_cheat_parse_line("/give potion_awkward", &c) == 0 && c.item == WC_I_POTION_AWKWARD);
        CHECK(wc_cheat_parse_line("/give potion_healing", &c) == 0 && c.item == WC_I_POTION_HEALING);
        CHECK(wc_cheat_parse_line("/give potion_strength", &c) == 0 && c.item == WC_I_POTION_STRENGTH);
        CHECK(wc_cheat_parse_line("/give potion_strength_long", &c) == 0 && c.item == WC_I_POTION_STRENGTH_LONG);
        CHECK(wc_cheat_parse_line("/give potion_speed", &c) == 0 && c.item == WC_I_POTION_SPEED);
        CHECK(wc_cheat_parse_line("/give potion_speed_long", &c) == 0 && c.item == WC_I_POTION_SPEED_LONG);
        CHECK(wc_cheat_parse_line("/give sugar", &c) == 0 && c.item == WC_I_SUGAR);
        CHECK(wc_cheat_parse_line("/give ghast_tear", &c) == 0 && c.item == WC_I_GHAST_TEAR);
        CHECK(wc_cheat_parse_line("/give redstone_dust", &c) == 0 && c.item == WC_I_REDSTONE_DUST);
        CHECK(wc_cheat_parse_line("/brewtest", &c) == 0 && c.kind == WC_CHEAT_BREWTEST);
        CHECK(wc_cheat_parse_line("/give lapis_ore", &c) == 0 && c.item == WC_B_LAPIS_ORE);
        CHECK(wc_cheat_parse_line("/give nether_wart", &c) == 0 && c.item == WC_B_NETHER_WART);
        CHECK(wc_cheat_parse_line("/give verrue", &c) == 0 && c.item == WC_I_NETHER_WART);
        CHECK(wc_cheat_parse_line("/give shears", &c) == 0 && c.item == WC_I_SHEARS);
        CHECK(wc_cheat_parse_line("/give cisailles", &c) == 0 && c.item == WC_I_SHEARS);
        CHECK(wc_cheat_parse_line("/give blaze_rod", &c) == 0 && c.item == WC_I_BLAZE_ROD);
        CHECK(wc_cheat_parse_line("/give blaze_powder 4", &c) == 0 && c.item == WC_I_BLAZE_POWDER && c.count == 4);
        CHECK(wc_cheat_parse_line("/give lapis 8", &c) == 0 && c.item == WC_I_LAPIS && c.count == 8);
        CHECK(wc_cheat_parse_line("/give book", &c) == 0 && c.item == WC_I_BOOK);
        CHECK(wc_cheat_parse_line("/give shield", &c) == 0 && c.item == WC_I_SHIELD);
        CHECK(wc_cheat_parse_line("/give bouclier", &c) == 0 && c.item == WC_I_SHIELD);
        CHECK(wc_cheat_parse_line("/give iron_helmet", &c) == 0 && c.item == WC_I_IRON_HELMET);
        CHECK(wc_cheat_parse_line("/give diamond_boots", &c) == 0 && c.item == WC_I_DIAMOND_BOOTS);
        CHECK(wc_cheat_parse_line("/give enchanting_table", &c) == 0 && c.item == WC_B_ENCHANTING_TABLE);
        CHECK(wc_cheat_parse_line("/give leather", &c) == 0 && c.item == WC_I_LEATHER);
        CHECK(wc_cheat_parse_line("/armor iron", &c) == 0 && c.kind == WC_CHEAT_ARMOR && c.a == 2);
        CHECK(wc_cheat_parse_line("/armor off", &c) == 0 && c.a == 0);
        CHECK(wc_cheat_parse_line("/armor diamond", &c) == 0 && c.a == 3);
        CHECK(wc_cheat_parse_line("/armor stone", &c) == 2);
        CHECK(wc_cheat_parse_line("/xp 20", &c) == 0 && c.kind == WC_CHEAT_XP && c.a == 20);
        CHECK(wc_cheat_parse_line("/xp 0", &c) == 2);
        CHECK(wc_cheat_parse_line("/enchanttest", &c) == 0 && c.kind == WC_CHEAT_ENCHANTTEST);
        CHECK(wc_cheat_parse_line("/give bow", &c) == 0 && c.item == WC_I_BOW);
        CHECK(wc_cheat_parse_line("/give arc", &c) == 0 && c.item == WC_I_BOW);
        CHECK(wc_cheat_parse_line("/give arrow 8", &c) == 0 && c.item == WC_I_ARROW && c.count == 8);
        CHECK(wc_cheat_parse_line("/give string 4", &c) == 0 && c.item == WC_I_STRING && c.count == 4);
        CHECK(wc_cheat_parse_line("/give feather", &c) == 0 && c.item == WC_I_FEATHER);
        CHECK(wc_cheat_parse_line("/give plume", &c) == 0 && c.item == WC_I_FEATHER);
        CHECK(wc_cheat_parse_line("/give obsidian", &c) == 0 && c.item == WC_B_OBSIDIAN);
        CHECK(wc_cheat_parse_line("/digest 123456 -987654", &c) == 0 &&
              c.kind == WC_CHEAT_DIGEST && c.a == 123456 && c.b == -987654);
        CHECK(wc_cheat_parse_line("/flowtest water", &c) == 0 &&
              c.kind == WC_CHEAT_FLOWTEST && c.a == 0);
        CHECK(wc_cheat_parse_line("/flowtest contact", &c) == 0 && c.a == 3);
        CHECK(wc_cheat_parse_line("/flowtest ebb", &c) == 0 && c.a == 4);
        CHECK(wc_cheat_parse_line("/flowtest ebbdrain", &c) == 0 && c.a == 5);
        CHECK(wc_cheat_parse_line("/flowtest ebbcheck", &c) == 0 && c.a == 6);
        CHECK(wc_cheat_parse_line("/portaltest", &c) == 0 && c.kind == WC_CHEAT_PORTALTEST);
        CHECK(wc_cheat_parse_line("/give flint_and_steel", &c) == 0 && c.item == WC_I_FLINT_AND_STEEL);
        CHECK(wc_cheat_parse_line("/give netherrack", &c) == 0 && c.item == WC_B_NETHERRACK);
        CHECK(wc_cheat_parse_line("/give soul_sand", &c) == 0 && c.item == WC_B_SOUL_SAND);
        CHECK(wc_cheat_parse_line("/give glowstone", &c) == 0 && c.item == WC_B_GLOWSTONE);
        CHECK(wc_cheat_parse_line("/give quartz_ore", &c) == 0 && c.item == WC_B_NETHER_QUARTZ_ORE);
        CHECK(wc_cheat_parse_line("/give nether_bricks 4", &c) == 0 && c.item == WC_B_NETHER_BRICKS && c.count == 4);
        CHECK(wc_cheat_parse_line("/give nether_brick_fence", &c) == 0 && c.item == WC_B_NETHER_BRICK_FENCE);
        CHECK(wc_cheat_parse_line("/give diamond_sword", &c) == 0 && c.item == WC_I_DIAMOND_SWORD);
        CHECK(wc_cheat_parse_line("/give iron_axe", &c) == 0 && c.item == WC_I_IRON_AXE);
        CHECK(wc_cheat_parse_line("/give gold_shovel", &c) == 0 && c.item == WC_I_GOLD_SHOVEL);
        CHECK(wc_cheat_parse_line("/give hoe", &c) == 0 && c.item == WC_I_WOOD_HOE);
        CHECK(wc_cheat_parse_line("/give wheat_seeds 4", &c) == 0 && c.item == WC_I_WHEAT_SEEDS && c.count == 4);
        CHECK(wc_cheat_parse_line("/give raw_beef 2", &c) == 0 && c.item == WC_I_RAW_BEEF && c.count == 2);
        CHECK(wc_cheat_parse_line("/give farmland", &c) == 0 && c.item == WC_B_FARMLAND);
        CHECK(wc_cheat_parse_line("/hold planks 4", &c) == 0 && c.kind == WC_CHEAT_HOLD &&
              c.item == WC_B_PLANKS && c.count == 4);
        CHECK(wc_cheat_parse_line("HOLD wheat_seeds", &c) == 0 && c.item == WC_I_WHEAT_SEEDS && c.count == 1);
        CHECK(wc_cheat_parse_line("/hold nope", &c) == 3);
        CHECK(wc_cheat_parse_line("/give stone_pickaxe", &c) == 0 && c.item == WC_I_STONE_PICKAXE);
        CHECK(wc_cheat_parse_line("/give iron_pickaxe", &c) == 0 && c.item == WC_I_IRON_PICKAXE);
        CHECK(wc_cheat_parse_line("/give diamond_pickaxe", &c) == 0 && c.item == WC_I_DIAMOND_PICKAXE);
        CHECK(wc_cheat_parse_line("/give diamond_item", &c) == 0 && c.item == WC_I_DIAMOND);
        CHECK(wc_cheat_parse_line("/give lever", &c) == 0 && c.item == WC_B_LEVER_OFF);
        CHECK(wc_cheat_parse_line("/give redstone_torch", &c) == 0 && c.item == WC_B_REDSTONE_TORCH);
        CHECK(wc_cheat_parse_line("/give iron_door", &c) == 0 && c.item == WC_B_IRON_DOOR);
        CHECK(wc_cheat_parse_line("/nope", &c) == 1);
        CHECK(wc_cheat_parse_line("", &c) == 1);
    }

    if (fails == 0) printf("wincraft_logic_test: OK\n");
    else printf("wincraft_logic_test: %d failure(s)\n", fails);
    return fails ? 1 : 0;
}
