/* WindClone — WinCraft shared block/item/screen identifiers.
 *
 * One table read by the C world engine (wincraft.c) and the C++ game classes
 * and interface (wincraft_logic.hpp / wincraft_ui.cpp), so an item id cannot
 * drift between the renderer and the inventory.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_WINCRAFT_ITEMS_H
#define WINDCLONE_WINCRAFT_ITEMS_H

/* Block ids (the first NB_WC blocks are also placeable items). */
enum {
    WC_B_AIR = 0,
    WC_B_GRASS,
    WC_B_DIRT,
    WC_B_STONE,
    WC_B_COBBLESTONE,
    WC_B_SAND,
    WC_B_SANDSTONE,
    WC_B_GRAVEL,
    WC_B_OAK_LOG,
    WC_B_OAK_LEAVES,
    WC_B_PLANKS,
    WC_B_WATER,
    WC_B_LAVA,
    WC_B_BEDROCK,
    WC_B_COAL_ORE,
    WC_B_IRON_ORE,
    WC_B_GOLD_ORE,
    WC_B_DIAMOND_ORE,
    WC_B_REDSTONE_ORE,
    WC_B_CRAFTING_TABLE,
    WC_B_FURNACE,
    WC_B_CHEST,
    WC_B_TORCH,
    WC_B_GLASS,
    WC_B_BRICK,
    WC_B_MOSSY_COBBLE,
    WC_B_SNOW,
    WC_B_ICE,
    WC_B_CACTUS,
    WC_B_TALL_GRASS,
    WC_B_FLOWER,
    WC_B_WHITE_WOOL,
    WC_B_BOOKSHELF,
    WC_B_TNT,
    WC_B_PUMPKIN,
    /* step 15: wood variants (logs and leaves) */
    WC_B_BIRCH_LOG,
    WC_B_BIRCH_LEAVES,
    WC_B_SPRUCE_LOG,
    WC_B_SPRUCE_LEAVES,
    WC_B_ACACIA_LOG,
    WC_B_ACACIA_LEAVES,
    /* doors: closed / open, lower and upper half (own artwork) */
    WC_B_DOOR,
    WC_B_DOOR_UP,
    WC_B_DOOR_OPEN,
    WC_B_DOOR_UP_OPEN,
    /* wall torches: attached to the solid neighbour in the named direction
     * (PX = +x, NX = -x, PZ = +z, NZ = -z); placed from the torch item */
    WC_B_TORCH_PX,
    WC_B_TORCH_NX,
    WC_B_TORCH_PZ,
    WC_B_TORCH_NZ,
    /* ceiling torch: hangs from the solid block above, flame down */
    WC_B_TORCH_CEIL,
    /* lot 0.1.669: planks per wood, slabs, stairs, bed, doors in four woods.
     * The shape states live in the block id, so the 8-bit block of an edit
     * record and the save keep them without any extra data. */
    WC_B_PLANKS_BIRCH, WC_B_PLANKS_SPRUCE, WC_B_PLANKS_ACACIA,
    /* slabs: material m = (id - WC_B_SLAB_BASE) / 2, half = id & 1
     * (0 bottom, 1 top). Two halves of one material meet as the full block. */
    WC_B_SLAB_BASE,
    WC_B_SLAB_STONE = WC_B_SLAB_BASE, WC_B_SLAB_STONE_TOP,
    WC_B_SLAB_COBBLE, WC_B_SLAB_COBBLE_TOP,
    WC_B_SLAB_SANDSTONE, WC_B_SLAB_SANDSTONE_TOP,
    WC_B_SLAB_BRICK, WC_B_SLAB_BRICK_TOP,
    WC_B_SLAB_OAK, WC_B_SLAB_OAK_TOP,
    WC_B_SLAB_BIRCH, WC_B_SLAB_BIRCH_TOP,
    WC_B_SLAB_SPRUCE, WC_B_SLAB_SPRUCE_TOP,
    WC_B_SLAB_ACACIA, WC_B_SLAB_ACACIA_TOP,
    WC_B_SLAB_END,
    /* stairs: material m = (id - WC_B_STAIRS_BASE) / 8, half = (k >> 2) & 1
     * (0 bottom, 1 top), facing = k & 3 (0 +x, 1 -x, 2 +z, 3 -z): the high
     * quarter is on the facing side. Materials: stone, cobble, brick, oak,
     * birch, spruce, acacia. */
    WC_B_STAIRS_BASE,
    WC_B_STAIRS_END = WC_B_STAIRS_BASE + 7 * 8,
    /* bed: facing f = (id - WC_B_BED_BASE) >> 1, part = id & 1 (0 foot, 1 head) */
    WC_B_BED_BASE,
    WC_B_BED_END = WC_B_BED_BASE + 8,
    /* doors: the oak door is WC_B_DOOR..WC_B_DOOR_UP_OPEN; other woods follow
     * the same four states (closed low, closed up, open low, open up) */
    WC_B_BIRCH_DOOR, WC_B_BIRCH_DOOR_UP, WC_B_BIRCH_DOOR_OPEN, WC_B_BIRCH_DOOR_UP_OPEN,
    WC_B_SPRUCE_DOOR, WC_B_SPRUCE_DOOR_UP, WC_B_SPRUCE_DOOR_OPEN, WC_B_SPRUCE_DOOR_UP_OPEN,
    WC_B_ACACIA_DOOR, WC_B_ACACIA_DOOR_UP, WC_B_ACACIA_DOOR_OPEN, WC_B_ACACIA_DOOR_UP_OPEN,
    /* lot 0.1.801: redstone. Iron door: same four states as the wood doors,
     * wood index 4 in door_wood(); the door never opens by hand. Lever:
     * off/on, right click toggles it and it powers its six neighbours. Redstone
     * torch: lit by default, turns off when a lit lever touches it; a lit
     * lever or lit redstone torch opens an adjacent iron door. */
    WC_B_IRON_DOOR, WC_B_IRON_DOOR_UP, WC_B_IRON_DOOR_OPEN, WC_B_IRON_DOOR_UP_OPEN,
    WC_B_REDSTONE_TORCH, WC_B_REDSTONE_TORCH_OFF,
    WC_B_LEVER_OFF, WC_B_LEVER_ON,
    /* lot 0.1.810: agriculture. Farmland is the tilled soil (a hoe on dirt or
     * grass), wheat grows through four stages (0 planted .. 3 ripe). */
    WC_B_FARMLAND,
    WC_B_WHEAT_0, WC_B_WHEAT_1, WC_B_WHEAT_2, WC_B_WHEAT_3,
    /* lot 0.1.818: obsidian (a lava source that touches water) */
    WC_B_OBSIDIAN,
    /* lot 0.1.831: Nether blocks (portal frame, netherrack, soul sand,
     * glowstone, nether quartz ore and the portal itself) */
    WC_B_NETHERRACK,
    WC_B_SOUL_SAND,
    WC_B_GLOWSTONE,
    WC_B_NETHER_QUARTZ_ORE,
    WC_B_NETHER_PORTAL,
    /* lot 0.1.844: Nether fortress blocks */
    WC_B_NETHER_BRICKS,
    WC_B_NETHER_BRICK_FENCE,
    /* lot 0.1.883: enchanting table (obsidian, diamonds and a book) */
    WC_B_ENCHANTING_TABLE,
    /* lot 0.1.893: lapis ore in the stone, nether wart crop on soul sand
     * (appended after the table so every earlier id keeps its value) */
    WC_B_LAPIS_ORE,
    WC_B_NETHER_WART,
    /* lot 0.1.944: brewing stand (alambic) */
    WC_B_BREWING_STAND,
    /* lot 0.1.962: monster spawner of the buried dungeons (cage block that
     * spawns zombies and skeletons around it) */
    WC_B_SPAWNER,
    WC_BLOCK_COUNT
};

/* Non-block items, after the block ids. */
enum {
    WC_I_STICK = WC_BLOCK_COUNT,
    WC_I_WOOD_PICKAXE,
    WC_I_WOOD_SWORD,
    WC_I_BREAD,
    WC_I_COAL,
    WC_I_IRON_INGOT,
    WC_I_GOLD_INGOT,
    /* lot 0.1.807: stone, iron and diamond pickaxes and the diamond item */
    WC_I_STONE_PICKAXE,
    WC_I_IRON_PICKAXE,
    WC_I_DIAMOND_PICKAXE,
    WC_I_DIAMOND,
    /* lot 0.1.810: all Minecraft tools. Pickaxes are above; here the gold
     * pickaxe, then swords, axes, shovels and hoes in wood, stone, iron, gold
     * and diamond order. */
    WC_I_GOLD_PICKAXE,
    WC_I_STONE_SWORD, WC_I_IRON_SWORD, WC_I_GOLD_SWORD, WC_I_DIAMOND_SWORD,
    WC_I_WOOD_AXE, WC_I_STONE_AXE, WC_I_IRON_AXE, WC_I_GOLD_AXE, WC_I_DIAMOND_AXE,
    WC_I_WOOD_SHOVEL, WC_I_STONE_SHOVEL, WC_I_IRON_SHOVEL, WC_I_GOLD_SHOVEL, WC_I_DIAMOND_SHOVEL,
    WC_I_WOOD_HOE, WC_I_STONE_HOE, WC_I_IRON_HOE, WC_I_GOLD_HOE, WC_I_DIAMOND_HOE,
    /* agriculture and food: wheat and seeds, raw and cooked meats */
    WC_I_WHEAT, WC_I_WHEAT_SEEDS,
    WC_I_RAW_BEEF, WC_I_COOKED_BEEF, WC_I_RAW_PORK, WC_I_COOKED_PORK,
    WC_I_RAW_CHICKEN, WC_I_COOKED_CHICKEN,
    /* lot 0.1.669: buckets (empty, water, lava) */
    WC_I_BUCKET,
    WC_I_WATER_BUCKET,
    WC_I_LAVA_BUCKET,
    /* lot 0.1.831: flint, flint and steel (lights a Nether portal) and the
     * nether quartz drop of the quartz ore */
    WC_I_FLINT,
    WC_I_FLINT_AND_STEEL,
    WC_I_QUARTZ,
    /* lot 0.1.877: bow, arrow, string and feather (CC0 Rosources 16x16 art,
     * crafted at the table: bow from sticks and string, arrows from flint,
     * stick and feather; spiders drop string, chickens feathers, skeletons
     * arrows) */
    WC_I_BOW,
    WC_I_ARROW,
    WC_I_STRING,
    WC_I_FEATHER,
    /* lot 0.1.883: melee, armor, shield, enchanting and the Nether blaze
     * chain: leather (cow drop, shears on a sheep), shears, blaze rod, blaze
     * powder, lapis lazuli, book, shield and the leather, iron and diamond
     * armor sets (helmet, chestplate, leggings, boots) */
    WC_I_LEATHER,
    WC_I_SHEARS,
    WC_I_BLAZE_ROD,
    WC_I_BLAZE_POWDER,
    WC_I_LAPIS,
    WC_I_BOOK,
    WC_I_SHIELD,
    WC_I_LEATHER_HELMET, WC_I_LEATHER_CHESTPLATE, WC_I_LEATHER_LEGGINGS, WC_I_LEATHER_BOOTS,
    WC_I_IRON_HELMET, WC_I_IRON_CHESTPLATE, WC_I_IRON_LEGGINGS, WC_I_IRON_BOOTS,
    WC_I_DIAMOND_HELMET, WC_I_DIAMOND_CHESTPLATE, WC_I_DIAMOND_LEGGINGS, WC_I_DIAMOND_BOOTS,
    /* lot 0.1.893: nether wart harvested on soul sand in the Nether */
    WC_I_NETHER_WART,
    /* lot 0.1.944: glass bottles, water and awkward bases, healing, strength
     * and speed potions (normal and redstone-extended), sugar, ghast tear
     * and redstone dust (duration ingredient) */
    WC_I_GLASS_BOTTLE,
    WC_I_POTION_WATER, WC_I_POTION_AWKWARD,
    WC_I_POTION_HEALING,
    WC_I_POTION_STRENGTH, WC_I_POTION_STRENGTH_LONG,
    WC_I_POTION_SPEED, WC_I_POTION_SPEED_LONG,
    WC_I_SUGAR, WC_I_GHAST_TEAR, WC_I_REDSTONE_DUST,
    /* lot 0.1.948: emerald (villager trades) */
    WC_I_EMERALD,
    /* lot 0.1.951: village chest loot (apple, carrot, potato) and hostile
     * mob drops (rotten flesh, bone, gunpowder) */
    WC_I_APPLE, WC_I_CARROT, WC_I_POTATO,
    WC_I_ROTTEN_FLESH, WC_I_BONE, WC_I_GUNPOWDER,
    /* lot 0.1.962: gold armor, appended after the other items so the
     * existing item ids do not move (helmet, chestplate, leggings, boots) */
    WC_I_GOLD_HELMET, WC_I_GOLD_CHESTPLATE, WC_I_GOLD_LEGGINGS, WC_I_GOLD_BOOTS,
    WC_ITEM_COUNT
};

/* Lot 0.1.893: enchantments (shared enum for the C engine log and the C++
 * logic): level 0 = absent, 1..7 = level, three bits per enchantment in the
 * packed integer stored per stack and per worn armor piece. */
enum {
    WC_ENCH_POWER = 0,       /* bow: shot damage + (L+1)/2 */
    WC_ENCH_PROTECTION,      /* armor: +4 % less damage per level (EPF) */
    WC_ENCH_EFFICIENCY,      /* tools, shears: mining speed x(1 + L*L) */
    WC_ENCH_UNBREAKING,      /* durable items: only 1 use in (L+1) wears it */
    WC_ENCH_KNOCKBACK,       /* sword: knockback + 3 blocks/s per level */
    WC_ENCH_SHARPNESS,       /* sword: melee damage + (L+1)/2 */
    WC_ENCH_LOOTING,         /* sword: extra loot on a kill */
    WC_ENCH_FORTUNE,         /* tools: extra ore drops, 1..(L+1) multiplier */
    WC_ENCH_SILK_TOUCH,      /* tools: a block drops itself */
    WC_ENCH_N
};

/* Which half a stair takes from the clicked face, like Minecraft: the
 * underside of a block (normal_y < 0) or the upper half of a side face
 * (normal_y == 0 and the hit point above half a block; frac16 is the hit
 * fraction of the block along y in 0..15). Otherwise the stair is bottom. */
static inline int wc_stairs_top_half(int normal_y, int frac16)
{
    return (normal_y < 0 || (normal_y == 0 && frac16 > 8)) ? 1 : 0;
}

/* UI screens run by the C++ state machine. */
enum {
    WC_SC_TITLE = 0,
    WC_SC_OPTIONS,
    WC_SC_PLAY,
    WC_SC_INV,
    WC_SC_CRAFT,
    WC_SC_CHEST,
    WC_SC_FURNACE,
    WC_SC_PAUSE,
    WC_SC_DEAD,
    WC_SC_WORLDS,
    WC_SC_ENCHANT,  /* lot 0.1.893: enchanting table, 3 offers */
    WC_SC_TRADE     /* lot 0.1.948: villager trade screen */
};

/* Menu actions returned by wcui_click() to the C engine. */
enum {
    WC_ACT_NONE = 0,
    WC_ACT_TITLE_SOLO,
    WC_ACT_TITLE_OPTIONS,
    WC_ACT_TITLE_QUIT,
    WC_ACT_OPT_BACK,
    WC_ACT_OPT_DIST_DEC,
    WC_ACT_OPT_DIST_INC,
    WC_ACT_OPT_SENS_DEC,
    WC_ACT_OPT_SENS_INC,
    WC_ACT_OPT_SOUND,
    WC_ACT_OPT_FOV_DEC,
    WC_ACT_OPT_FOV_INC,
    WC_ACT_PAUSE_RESUME,
    WC_ACT_PAUSE_SAVE,
    WC_ACT_PAUSE_OPTIONS,
    WC_ACT_PAUSE_TITLE,
    WC_ACT_DEAD_RESPAWN,
    WC_ACT_DEAD_TITLE,
    WC_ACT_HOTBAR,
    WC_ACT_INV_ITEM,
    WC_ACT_CRAFT_RECIPE,
    WC_ACT_CLOSE,
    /* lot 0.1.807: no levels any more, the game is one endless world by seed.
     * "Multijoueur" is the title's 2nd button: it opens the saved world list. */
    WC_ACT_TITLE_WORLDS,
    WC_ACT_WORLDS_CREATE,
    WC_ACT_WORLDS_LOAD,
    WC_ACT_WORLDS_DELETE,
    WC_ACT_WORLDS_BACK,
    WC_ACT_ENCHANT   /* lot 0.1.893: one enchantment bought at the table */
};

#endif
