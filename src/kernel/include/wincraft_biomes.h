/* WinCraft biomes: climate classification, terrain block choice and plant
 * density. Shared between the kernel world generator (src/kernel/wincraft.c)
 * and the host unit test (tests/cxx/wincraft_biomes_test.cpp).
 *
 * Pure integer rules, no allocation: temperature and humidity are signed
 * noise values in -128..127. SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINCRAFT_BIOMES_H
#define WINDCLONE_WINCRAFT_BIOMES_H

#include "wincraft_items.h"

enum {
    WC_BIOME_OCEAN = 0,
    WC_BIOME_BEACH,
    WC_BIOME_PLAINS,
    WC_BIOME_FOREST,
    WC_BIOME_DESERT,
    WC_BIOME_SNOW,
    WC_BIOME_MOUNTAINS,
    WC_BIOME_COUNT
};

/* Climate thresholds (noise units, -128..127). */
#define WC_BIOME_TEMP_SNOW    (-26)   /* colder than this is snowy highland */
#define WC_BIOME_TEMP_DESERT  30      /* hotter than this, dry, is desert */
#define WC_BIOME_HUMID_FOREST 12      /* wetter than this is forest */
#define WC_BIOME_DESERT_HUMID (-4)    /* desert needs dry air below this */
#define WC_BIOME_MOUNTAIN_H   24      /* land this far above sea is mountainous */
#define WC_BIOME_MOUNTAIN_CAP 28      /* snow cap on the highest peaks */

struct wc_biome_info {
    const char *name;
    int surface;       /* top block above sea level */
    int filler;        /* block under the surface layer */
    int filler_depth;  /* number of filler layers */
    int tree_pct;      /* percent of 3x3 grid columns that get a tree */
    int plant_pct;     /* percent of 3x3 grid grass columns with a plant */
    int flower_pct;    /* share of those plants that are flowers */
    int cactus_pct;    /* percent of 3x3 sand columns with a cactus */
};

static const struct wc_biome_info wc_biomes[WC_BIOME_COUNT] = {
    /* OCEAN  */ { "ocean",  WC_B_SAND,      WC_B_SAND,      3, 0,  0,  0, 0 },
    /* BEACH  */ { "beach",  WC_B_SAND,      WC_B_SAND,      3, 0,  0,  0, 5 },
    /* PLAINS */ { "plains", WC_B_GRASS,     WC_B_DIRT,      4, 4, 30, 25, 0 },
    /* FOREST */ { "forest", WC_B_GRASS,     WC_B_DIRT,      4, 16, 16, 15, 0 },
    /* DESERT */ { "desert", WC_B_SAND,      WC_B_SANDSTONE, 4, 8,  0,  0, 24 },
    /* SNOW   */ { "snow",   WC_B_SNOW,      WC_B_DIRT,      3, 8,  0,  0, 0 },
    /* MOUNT. */ { "mountains", WC_B_STONE, WC_B_STONE,     3, 2,  0,  0, 0 }
};

/* Climate-only biome, used to shape the terrain before the final height is
 * known (mountains, dunes). Never returns OCEAN or BEACH. */
static inline int wc_biome_climate(int temp, int humid)
{
    if (temp < WC_BIOME_TEMP_SNOW) return WC_BIOME_SNOW;
    if (temp > WC_BIOME_TEMP_DESERT && humid < WC_BIOME_DESERT_HUMID)
        return WC_BIOME_DESERT;
    if (humid > WC_BIOME_HUMID_FOREST) return WC_BIOME_FOREST;
    return WC_BIOME_PLAINS;
}

/* Final biome of a column: water and shore win over the climate, then high
 * land is a mountain range whatever the climate (like Minecraft's peaks). */
static inline int wc_biome_classify(int height, int temp, int humid, int sea)
{
    if (height < sea) return WC_BIOME_OCEAN;
    if (height <= sea + 1) return WC_BIOME_BEACH;
    if (height >= sea + WC_BIOME_MOUNTAIN_H) return WC_BIOME_MOUNTAINS;
    return wc_biome_climate(temp, humid);
}

/* Wood kind of a tree in a biome (step 15): spruce in the snow, acacia in
 * the desert, birch or oak in the forest and plains (roll in 0..127). */
enum { WC_WOOD_OAK = 0, WC_WOOD_BIRCH, WC_WOOD_SPRUCE, WC_WOOD_ACACIA, WC_WOOD_COUNT };

static inline int wc_wood_for_biome(int biome, int roll)
{
    roll &= 127;
    if (biome == WC_BIOME_SNOW) return WC_WOOD_SPRUCE;
    if (biome == WC_BIOME_DESERT) return WC_WOOD_ACACIA;
    if (biome == WC_BIOME_FOREST) return roll < 60 ? WC_WOOD_BIRCH : WC_WOOD_OAK;
    if (biome == WC_BIOME_PLAINS) return roll < 28 ? WC_WOOD_BIRCH : WC_WOOD_OAK;
    return WC_WOOD_OAK;
}

#endif
