// WinCraft biomes host test (step 13): checks the climate rules, the shore
// rules, the biome table and the promise that a full climate sweep produces
// at least four distinct biomes. Same header as the kernel game.
// SPDX-License-Identifier: MIT
#include "../../src/kernel/include/wincraft_biomes.h"

#include <cstdio>

static int checks, fails;

static bool same_str(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void check(bool cond, const char *what)
{
    checks++;
    if (!cond) {
        fails++;
        std::printf("FAIL: %s\n", what);
    }
}

int main()
{
    const int sea = 22;

    // Water and shore win over the climate.
    check(wc_biome_classify(sea - 4, 80, -100, sea) == WC_BIOME_OCEAN,
          "below sea level is ocean even in hot dry air");
    check(wc_biome_classify(sea - 1, -100, 100, sea) == WC_BIOME_OCEAN,
          "below sea level is ocean even in cold wet air");
    check(wc_biome_classify(sea, 80, -100, sea) == WC_BIOME_BEACH,
          "at sea level is beach");
    check(wc_biome_classify(sea + 1, -100, 100, sea) == WC_BIOME_BEACH,
          "one block above sea level is beach");
    check(wc_biome_classify(sea + 2, 80, -100, sea) == WC_BIOME_DESERT,
          "dry hot land is desert");
    check(wc_biome_classify(sea + WC_BIOME_MOUNTAIN_H - 1, 0, 0, sea) == WC_BIOME_PLAINS,
          "land just below the mountain line keeps its climate biome");
    check(wc_biome_classify(sea + WC_BIOME_MOUNTAIN_H, 80, -100, sea) == WC_BIOME_MOUNTAINS,
          "high hot dry land is a mountain range");
    check(wc_biome_classify(sea + WC_BIOME_MOUNTAIN_H, -100, 100, sea) == WC_BIOME_MOUNTAINS,
          "high cold wet land is a mountain range too");

    // Climate thresholds.
    check(wc_biome_climate(-40, 10) == WC_BIOME_SNOW, "cold air is snow");
    check(wc_biome_climate(-27, 10) == WC_BIOME_SNOW, "snow starts just below the threshold");
    check(wc_biome_climate(-26, 10) == WC_BIOME_PLAINS, "snow threshold is exclusive");
    check(wc_biome_climate(-25, -100) == WC_BIOME_PLAINS,
          "just above the snow threshold is not snow");
    check(wc_biome_climate(40, -10) == WC_BIOME_DESERT, "hot dry air is desert");
    check(wc_biome_climate(30, -100) == WC_BIOME_PLAINS, "desert threshold is exclusive");
    check(wc_biome_climate(40, -3) == WC_BIOME_PLAINS, "hot but not dry is plains");
    check(wc_biome_climate(10, 20) == WC_BIOME_FOREST, "wet air is forest");
    check(wc_biome_climate(10, 12) == WC_BIOME_PLAINS, "forest threshold is exclusive");
    check(wc_biome_climate(0, 0) == WC_BIOME_PLAINS, "average climate is plains");
    check(wc_biome_climate(-27, -50) == WC_BIOME_SNOW, "cold beats dry");

    // The biome table describes valid blocks and sane densities.
    for (int i = 0; i < WC_BIOME_COUNT; i++) {
        const struct wc_biome_info *b = &wc_biomes[i];
        check(b->name && b->name[0], "biome has a name");
        for (int j = 0; j < i; j++)
            check(!same_str(b->name, wc_biomes[j].name), "biome names are unique");
        check(b->surface > WC_B_AIR && b->surface < WC_BLOCK_COUNT, "surface block is valid");
        check(b->filler > WC_B_AIR && b->filler < WC_BLOCK_COUNT, "filler block is valid");
        check(b->filler_depth >= 1 && b->filler_depth <= 8, "filler depth is sane");
        check(b->tree_pct >= 0 && b->tree_pct <= 100, "tree density is a percent");
        check(b->plant_pct >= 0 && b->plant_pct <= 100, "plant density is a percent");
        check(b->flower_pct >= 0 && b->flower_pct <= 100, "flower share is a percent");
        check(b->cactus_pct >= 0 && b->cactus_pct <= 100, "cactus density is a percent");
    }
    check(wc_biomes[WC_BIOME_DESERT].surface == WC_B_SAND, "desert surface is sand");
    check(wc_biomes[WC_BIOME_DESERT].filler == WC_B_SANDSTONE, "desert filler is sandstone");
    check(wc_biomes[WC_BIOME_SNOW].surface == WC_B_SNOW, "snow surface is snow");
    check(wc_biomes[WC_BIOME_FOREST].tree_pct > wc_biomes[WC_BIOME_PLAINS].tree_pct,
          "forest has more trees than plains");
    check(wc_biomes[WC_BIOME_DESERT].cactus_pct > 0, "desert grows cacti");
    check(wc_biomes[WC_BIOME_OCEAN].tree_pct == 0, "ocean has no trees");
    check(wc_biomes[WC_BIOME_DESERT].tree_pct > 0, "desert grows acacia trees");
    // step 15: wood kind per biome.
    check(wc_wood_for_biome(WC_BIOME_SNOW, 0) == WC_WOOD_SPRUCE, "snow grows spruce");
    check(wc_wood_for_biome(WC_BIOME_SNOW, 127) == WC_WOOD_SPRUCE, "snow is always spruce");
    check(wc_wood_for_biome(WC_BIOME_DESERT, 0) == WC_WOOD_ACACIA, "desert grows acacia");
    check(wc_wood_for_biome(WC_BIOME_DESERT, 99) == WC_WOOD_ACACIA, "desert is always acacia");
    check(wc_wood_for_biome(WC_BIOME_FOREST, 0) == WC_WOOD_BIRCH, "forest has birch");
    check(wc_wood_for_biome(WC_BIOME_FOREST, 127) == WC_WOOD_OAK, "forest has oak too");
    check(wc_wood_for_biome(WC_BIOME_PLAINS, 0) == WC_WOOD_BIRCH, "plains has some birch");
    check(wc_wood_for_biome(WC_BIOME_PLAINS, 127) == WC_WOOD_OAK, "plains is mostly oak");
    check(wc_wood_for_biome(WC_BIOME_OCEAN, 5) == WC_WOOD_OAK, "ocean falls back to oak");
    check(WC_WOOD_COUNT == 4, "four wood kinds");

    // Full climate sweep at land height: all six biomes appear.
    int seen[WC_BIOME_COUNT] = {0};
    for (int temp = -120; temp <= 120; temp += 10)
        for (int humid = -120; humid <= 120; humid += 10) {
            int b = wc_biome_classify(sea + 6, temp, humid, sea);
            if (b >= 0 && b < WC_BIOME_COUNT) seen[b] = 1;
            check(b != WC_BIOME_OCEAN && b != WC_BIOME_BEACH,
                  "inland land is never ocean or beach");
        }
    int distinct = 0;
    for (int i = 0; i < WC_BIOME_COUNT; i++) distinct += seen[i];
    check(seen[WC_BIOME_PLAINS] && seen[WC_BIOME_FOREST] && seen[WC_BIOME_DESERT] &&
          seen[WC_BIOME_SNOW], "sweep covers plains, forest, desert and snow");
    check(distinct == WC_BIOME_COUNT - 3, "sweep covers the four climate land biomes");
    check(wc_biomes[WC_BIOME_MOUNTAINS].surface == WC_B_STONE, "mountain surface is stone");
    check(wc_biomes[WC_BIOME_MOUNTAINS].plant_pct == 0, "no grass plants on the mountain stone");
    check(wc_biomes[WC_BIOME_MOUNTAINS].tree_pct < wc_biomes[WC_BIOME_PLAINS].tree_pct,
          "mountains have fewer trees than plains");

    if (fails) {
        std::printf("wincraft_biomes_test: %d failure(s) of %d checks\n", fails, checks);
        return 1;
    }
    std::printf("wincraft_biomes_test: %d checks ok\n", checks);
    return 0;
}
