/* WinCraft caves, ores and block light: pure rules shared by the kernel
 * world generator (src/kernel/wincraft.c) and the host unit test
 * (tests/cxx/wincraft_caves_test.cpp).
 *
 * Caves are carved from 3D integer noise: a large cheese field for deep
 * caverns and two crossing tunnel fields. Ores are placed by depth: each
 * ore has a maximum Y layer (diamond deepest, then gold, redstone, iron and
 * coal near the surface). All rules are integer and deterministic.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINCRAFT_CAVES_H
#define WINDCLONE_WINCRAFT_CAVES_H

#include "wincraft_items.h"

/* Ore kinds, ordered from the deepest to the most common. */
enum {
    WC_ORE_COAL = 0,
    WC_ORE_IRON,
    WC_ORE_GOLD,
    WC_ORE_DIAMOND,
    WC_ORE_REDSTONE,
    WC_ORE_LAPIS,       /* lot 0.1.893: lapis lazuli, same deep band as redstone */
    WC_ORE_KINDS
};

struct wc_ore_rule {
    const char *name;
    int block;
    int min_y;
    int max_y;          /* deepest layer this ore can appear in (0 = bedrock) */
    unsigned int chance; /* out of 4096 per stone block inside the band */
};

/* Minecraft-like depth bands, scaled to the 64 block high WindClone world. */
static const struct wc_ore_rule wc_ores[WC_ORE_KINDS] = {
    /* coal     */ { "coal",     WC_B_COAL_ORE,     1, 36, 160 },
    /* iron     */ { "iron",     WC_B_IRON_ORE,     1, 24,  60 },
    /* gold     */ { "gold",     WC_B_GOLD_ORE,     1, 13,  10 },
    /* diamond  */ { "diamond",  WC_B_DIAMOND_ORE,  1,  8,   4 },
    /* redstone */ { "redstone", WC_B_REDSTONE_ORE, 1, 16,  16 },
    /* lapis    */ { "lapis",    WC_B_LAPIS_ORE,    1, 14,  14 }
};

/* Caves: lava lakes sit at or below this layer, the roof (top layers of a
 * column) is never carved so the surface stays closed. */
#define WC_CAVE_LAVA_Y 7
#define WC_CAVE_ROOF   2

static inline unsigned int wc_cave_hash3(int x, int y, int z, unsigned int s)
{
    unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u +
                     (unsigned int)z * 1274126177u + s * 2246822519u;
    h ^= h >> 15; h *= 2246822519u;
    h ^= h >> 13; h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

static inline int wc_cave_abs(int v) { return v < 0 ? -v : v; }

/* Ore at (x, y, z): returns a block id, or 0 when the cell stays stone.
 * Each ore has its own hash stream so two veins never share a draw. */
static inline int wc_ore_at(int x, int y, int z, unsigned int seed)
{
    for (int i = 0; i < WC_ORE_KINDS; i++) {
        const struct wc_ore_rule *r = &wc_ores[i];
        if (y < r->min_y || y > r->max_y) continue;
        if ((wc_cave_hash3(x, y, z, seed + (unsigned int)i * 7919u) & 4095u) < r->chance)
            return r->block;
    }
    return 0;
}

/* Cave carving result: WC_CAVE_NONE = keep the block, WC_CAVE_AIR = open
 * cave, WC_CAVE_LAVA = lava lake. The generator maps those to WC_B_AIR /
 * WC_B_LAVA. `cheese` is the low frequency cavern noise value, `t1` and `t2`
 * the two crossing tunnel noise values (-128..127). */
enum { WC_CAVE_NONE = 0, WC_CAVE_AIR = 1, WC_CAVE_LAVA = 2 };
static inline int wc_cave_carve(int cheese, int t1, int t2, int y, int h)
{
    if (y < 2 || h < 10) return 0;
    if (y > h - WC_CAVE_ROOF) return 0;      /* roof stays closed */
    int a = wc_cave_abs(cheese), b = wc_cave_abs(t1), c = wc_cave_abs(t2);
    int cavern = (y <= 22 && a < 14 + y / 2); /* wider pockets deeper down */
    int tunnel = (b < 8 && c < 8);            /* winding 1-3 block tunnels */
    if (!cavern && !tunnel) return 0;
    return y <= WC_CAVE_LAVA_Y ? WC_CAVE_LAVA : WC_CAVE_AIR;
}

/* Light sources: emission level 0..15 per block. */
static inline int wc_light_emit(int block)
{
    if (block == WC_B_TORCH || (block >= WC_B_TORCH_PX && block <= WC_B_TORCH_CEIL)) return 14;
    if (block == WC_B_REDSTONE_TORCH) return 7;
    if (block == WC_B_LAVA) return 15;
    return 0;
}

#endif
