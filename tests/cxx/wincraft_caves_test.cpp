/* Host test for src/kernel/wincraft_caves.h (WinCraft step 14: caves, ores
 * by depth, torches and block light).
 *
 * Checks every ore depth band, absence of ore beds outside their band, cave
 * rules (roof closed, lava only at or below WC_CAVE_LAVA_Y, air above),
 * emission levels, plus a full scan of a 128 x 64 x 128 volume counting each
 * ore to prove every ore exists in a generated world.
 * SPDX-License-Identifier: MIT */
#include <cstdio>
#include "../../src/kernel/include/wincraft_caves.h"

static int checks, fails;
static void ck(bool ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL %s\n", what); }
}

static int blocks_in_world(int block)
{
    int n = 0;
    for (int z = 0; z < 128; z++)
        for (int x = 0; x < 128; x++) {
            int h = 24 + ((x * 7 + z * 5) & 7);   /* surface height */
            for (int y = 1; y < h - 4 && y < 40; y++) {
                int ore = wc_ore_at(x, y, z, 0x2545F491u);
                if (ore == block) n++;
            }
        }
    return n;
}

int main(void)
{
    /* ---- ore table ---- */
    ck(WC_ORE_KINDS == 6, "six ore kinds");
    ck(wc_ores[WC_ORE_COAL].block == WC_B_COAL_ORE, "coal block id");
    ck(wc_ores[WC_ORE_IRON].block == WC_B_IRON_ORE, "iron block id");
    ck(wc_ores[WC_ORE_GOLD].block == WC_B_GOLD_ORE, "gold block id");
    ck(wc_ores[WC_ORE_DIAMOND].block == WC_B_DIAMOND_ORE, "diamond block id");
    ck(wc_ores[WC_ORE_REDSTONE].block == WC_B_REDSTONE_ORE, "redstone block id");
    ck(wc_ores[WC_ORE_LAPIS].block == WC_B_LAPIS_ORE, "lapis block id");
    ck(wc_ores[WC_ORE_LAPIS].max_y == 14, "lapis band ends at Y 14");
    ck(wc_ores[WC_ORE_LAPIS].max_y > wc_ores[WC_ORE_GOLD].max_y &&
       wc_ores[WC_ORE_REDSTONE].max_y > wc_ores[WC_ORE_LAPIS].max_y, "lapis between redstone and gold");
    ck(wc_ores[WC_ORE_COAL].max_y > wc_ores[WC_ORE_IRON].max_y, "coal above iron");
    ck(wc_ores[WC_ORE_IRON].max_y > wc_ores[WC_ORE_REDSTONE].max_y, "iron above redstone");
    ck(wc_ores[WC_ORE_REDSTONE].max_y > wc_ores[WC_ORE_GOLD].max_y, "redstone above gold");
    ck(wc_ores[WC_ORE_GOLD].max_y > wc_ores[WC_ORE_DIAMOND].max_y, "gold above diamond");
    ck(wc_ores[WC_ORE_DIAMOND].max_y == 8, "diamond band ends at Y 8");
    ck(wc_ores[WC_ORE_COAL].max_y == 36, "coal band ends at Y 36");
    for (int i = 0; i < WC_ORE_KINDS; i++)
        ck(wc_ores[i].min_y == 1, "ore starts above bedrock");

    /* ---- no ore outside its depth band ---- */
    int bad_band = 0, bad_bedrock = 0;
    for (int y = 0; y < 64; y++)
        for (int z = 0; z < 128; z += 3)
            for (int x = 0; x < 128; x += 3) {
                int ore = wc_ore_at(x, y, z, 0x1234u);
                if (!ore) continue;
                if (y < 1) bad_bedrock++;
                int lo = 0, hi = 0;
                for (int i = 0; i < WC_ORE_KINDS; i++)
                    if (wc_ores[i].block == ore) { lo = wc_ores[i].min_y; hi = wc_ores[i].max_y; }
                if (y < lo || y > hi) bad_band++;
                if (y == 0) bad_bedrock++;
            }
    ck(bad_band == 0, "no ore outside its depth band");
    ck(bad_bedrock == 0, "no ore in bedrock");
    ck(wc_ore_at(10, 0, 10, 7) == 0, "Y 0 is not ore");
    /* diamond only at Y 1..8, gold only at Y 1..13, coal only up to Y 36 */
    int hi_bad = 0;
    for (int y = 1; y <= 63; y++)
        for (int z = 0; z < 128; z += 2)
            for (int x = 0; x < 128; x += 2) {
                int ore = wc_ore_at(x, y, z, 0xBEEFu);
                if (ore == WC_B_DIAMOND_ORE && y > 8) hi_bad++;
                if (ore == WC_B_GOLD_ORE && y > 13) hi_bad++;
                if (ore == WC_B_REDSTONE_ORE && y > 16) hi_bad++;
                if (ore == WC_B_LAPIS_ORE && y > 14) hi_bad++;
                if (ore == WC_B_IRON_ORE && y > 24) hi_bad++;
                if (ore == WC_B_COAL_ORE && y > 36) hi_bad++;
            }
    ck(hi_bad == 0, "every ore respects its maximum depth");

    /* ---- each ore exists in a 128x64x128 world ---- */
    for (int i = 0; i < WC_ORE_KINDS; i++) {
        int n = blocks_in_world(wc_ores[i].block);
        printf("%s: %d blocks\n", wc_ores[i].name, n);
        ck(n > 0, "ore found in the scanned world");
    }

    /* ---- cave rules ---- */
    ck(WC_CAVE_LAVA_Y == 7, "lava layer is Y 7");
    ck(WC_CAVE_ROOF == 2, "roof is two layers");
    int roof_bad = 0, lava_bad = 0, air_low = 0, carved = 0, total = 0;
    for (int h = 10; h <= 40; h++) {
        for (int y = 0; y < 64; y++) {
            for (int a = -128; a <= 127; a += 9) {
                for (int b = -128; b <= 127; b += 17) {
                    int c = -b;
                    int r = wc_cave_carve(a, b, c, y, h);
                    total++;
                    if (y > h - WC_CAVE_ROOF && r != WC_CAVE_NONE) roof_bad++;
                    if (r == WC_CAVE_LAVA && y > WC_CAVE_LAVA_Y) lava_bad++;
                    if (r == WC_CAVE_AIR && y <= WC_CAVE_LAVA_Y) air_low++;
                    if (r == WC_CAVE_LAVA && y < 2) lava_bad++;
                    if (r != WC_CAVE_NONE) carved++;
                    if (r != WC_CAVE_NONE && r != WC_CAVE_AIR && r != WC_CAVE_LAVA) roof_bad++;
                }
            }
        }
    }
    ck(roof_bad == 0, "caves never break the roof or return another block");
    ck(lava_bad == 0, "lava only at or below Y 7 and above bedrock");
    ck(air_low == 0, "air caves sit above the lava layer");
    ck(carved > 0, "some cells are carved");
    ck(carved * 20 < total, "caves stay a minority of the volume");
    ck(wc_cave_carve(100, 100, -100, 12, 26) == WC_CAVE_NONE, "far from the noise fields stays solid");
    ck(wc_cave_carve(0, 0, 0, 12, 26) == WC_CAVE_AIR, "noise core carves an air cave");
    ck(wc_cave_carve(0, 0, 0, 5, 26) == WC_CAVE_LAVA, "noise core deep down is lava");
    ck(wc_cave_carve(0, 0, 0, 25, 26) == WC_CAVE_NONE, "top layers stay closed");
    ck(wc_cave_carve(0, 0, 0, 12, 9) == WC_CAVE_NONE, "a shallow column is not carved");
    ck(wc_cave_carve(0, 0, 0, 1, 26) == WC_CAVE_NONE, "bedrock is never carved");
    ck(wc_cave_carve(0, 0, 0, 12, 26) == wc_cave_carve(0, 0, 0, 12, 26), "carving is deterministic");

    /* ---- light emission ---- */
    ck(wc_light_emit(WC_B_TORCH) == 14, "torch emits light 14");
    ck(wc_light_emit(WC_B_TORCH_PX) == 14 && wc_light_emit(WC_B_TORCH_NX) == 14 &&
       wc_light_emit(WC_B_TORCH_PZ) == 14 && wc_light_emit(WC_B_TORCH_NZ) == 14 &&
       wc_light_emit(WC_B_TORCH_CEIL) == 14,
       "wall and ceiling torches emit light 14");
    ck(wc_light_emit(WC_B_LAVA) == 15, "lava emits light 15");
    ck(wc_light_emit(WC_B_REDSTONE_TORCH) == 7, "redstone torch emits light 7");
    ck(wc_light_emit(WC_B_AIR) == 0, "air emits no light");
    ck(wc_light_emit(WC_B_STONE) == 0, "stone emits no light");
    for (int b = 0; b < WC_BLOCK_COUNT; b++)
        if (b != WC_B_TORCH && b != WC_B_REDSTONE_TORCH && b != WC_B_LAVA &&
            !(b >= WC_B_TORCH_PX && b <= WC_B_TORCH_CEIL))
            ck(wc_light_emit(b) == 0, "only torch, redstone torch and lava emit light");

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
