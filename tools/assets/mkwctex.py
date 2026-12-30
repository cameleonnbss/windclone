#!/usr/bin/env python3
"""Bake the WinCraft texture set into C tables.

Writes src/kernel/ui/games/wctex_data.h: 32-bit RGB texels (0 = transparent),
in the tile order of the T_* enum of wincraft.c.  Since 0.1.664 the block
tiles, water and lava are 64x64:

  - natural tiles (grass, dirt, stone, sand, logs, planks, brick, snow, ice,
    wool...) come from resources/games/wincraft/hires/*.png, 64x64 textures
    built from ambientCG CC0 1.0 materials by tools/assets/mkwchires.py;
  - the other tiles are 64x64 versions of the 16x16 Rosources CC0 1.0 tiles
    (resources/games/wincraft/textures/): bicubic 4x upscale plus fine
    luminance detail from the CC0 stone/grass maps, so the 16x16 design is
    kept without 4x4 pixel blocks;
  - the torch sprite and the seven item icons stay 16x16 (HUD sprites).

Usage: python3 tools/assets/mkwctex.py [--check]
"""
import os
import sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "resources", "games", "wincraft", "textures")
HIRES = os.path.join(ROOT, "resources", "games", "wincraft", "hires")
DST = os.path.join(ROOT, "src", "kernel", "ui", "games", "wctex_data.h")
N = 64          # block tile size
N16 = 16

# Same order as the T_* enum in src/kernel/ui/games/wincraft.c.
TILES = [
    ("T_GRASS_TOP", "grass_top"),
    ("T_GRASS_SIDE", "grass_side"),
    ("T_DIRT", "dirt"),
    ("T_STONE", "stone"),
    ("T_COBBLE", "cobblestone"),
    ("T_SAND", "sand"),
    ("T_SANDSTONE_TOP", "sandstone_top"),
    ("T_SANDSTONE_SIDE", "sandstone_normal"),
    ("T_GRAVEL", "gravel"),
    ("T_LOG_TOP", "log_oak_top"),
    ("T_LOG_SIDE", "log_oak"),
    ("T_LEAVES", "leaves_oak"),
    ("T_PLANKS", "planks_oak"),
    ("T_WATER", "water_still"),
    ("T_LAVA", "lava_still"),
    ("T_BEDROCK", "bedrock"),
    ("T_COAL_ORE", "coal_ore"),
    ("T_IRON_ORE", "iron_ore"),
    ("T_GOLD_ORE", "gold_ore"),
    ("T_DIAMOND_ORE", "diamond_ore"),
    ("T_REDSTONE_ORE", "redstone_ore"),
    ("T_CRAFT_TOP", "crafting_table_top"),
    ("T_CRAFT_SIDE", "crafting_table_side"),
    ("T_FURNACE_FRONT", "furnace_front_off"),
    ("T_FURNACE_SIDE", "furnace_side"),
    ("T_FURNACE_TOP", "furnace_top"),
    ("T_CHEST_FRONT", "chest_front"),
    ("T_CHEST_SIDE", "chest_side"),
    ("T_CHEST_TOP", "chest_top"),
    ("T_TORCH", "torch_on"),
    ("T_GLASS", "glass"),
    ("T_BRICK", "brick"),
    ("T_MOSSY", "cobblestone_mossy"),
    ("T_SNOW", "snow"),
    ("T_ICE", "ice"),
    ("T_CACTUS_TOP", "cactus_top"),
    ("T_CACTUS_SIDE", "cactus_side"),
    ("T_TALL_GRASS", "tallgrass"),
    ("T_FLOWER", "flower_rose"),
    ("T_WOOL", "wool_colored_white"),
    ("T_BOOKSHELF", "bookshelf"),
    ("T_TNT_SIDE", "tnt_side"),
    ("T_TNT_TOP", "tnt_top"),
    ("T_PUMPKIN_SIDE", "pumpkin_side"),
    ("T_PUMPKIN_TOP", "pumpkin_top"),
    ("T_BIRCH_LOG_SIDE", "log_birch"),
    ("T_BIRCH_LOG_TOP", "log_birch_top"),
    ("T_BIRCH_LEAVES", "leaves_birch"),
    ("T_SPRUCE_LOG_SIDE", "log_spruce"),
    ("T_SPRUCE_LOG_TOP", "log_spruce_top"),
    ("T_SPRUCE_LEAVES", "leaves_spruce"),
    ("T_ACACIA_LOG_SIDE", "log_acacia"),
    ("T_ACACIA_LOG_TOP", "log_acacia_top"),
    ("T_ACACIA_LEAVES", "leaves_acacia"),
    ("T_DOOR_LOW", "door_wood_lower"),
    ("T_DOOR_UP", "door_wood_upper"),
]
# Same order as WC_I_STICK .. WC_I_DIAMOND in wincraft_items.h.
ITEMS = ["stick", "wood_pickaxe", "wood_sword", "bread", "coal",
         "iron_ingot", "gold_ingot", "stone_pickaxe", "iron_pickaxe",
         "diamond_pickaxe", "diamond"]

# lot 0.1.807: stone, iron and diamond pickaxes are the CC0 wood_pickaxe
# artwork with the metal head re-coloured (the head is the top arc, rows
# 0..4, and the right-hand prong, columns 11..15); the handle stays wood.
# The diamond item icon comes from the cyan specks of the CC0 diamond_ore tile.
PICK_TINT = {"stone_pickaxe": (128, 128, 128), "iron_pickaxe": (216, 216, 216),
             "diamond_pickaxe": (74, 235, 217)}


def pickaxe(name):
    im = load_16("wood_pickaxe").copy()
    tr, tg, tb = PICK_TINT[name]
    for y in range(16):
        for x in range(16):
            r, g, b, a = im.getpixel((x, y))
            if a < 128:
                continue
            if y <= 4 or x >= 11:
                f = 0.45 + 0.75 * ((r + g + b) / (3.0 * 137.0))
                im.putpixel((x, y), (min(255, int(tr * f)), min(255, int(tg * f)),
                                     min(255, int(tb * f)), 255))
    return im


def diamond_icon():
    im = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    cols = {3: (7, 8), 4: (5, 10), 5: (4, 11), 6: (3, 12), 7: (3, 12),
            8: (4, 11), 9: (5, 10), 10: (7, 8)}
    for y, (x0, x1) in cols.items():
        for x in range(x0, x1 + 1):
            c = (93, 236, 245)
            if (x + y) % 5 == 0:
                c = (199, 231, 254)
            if y <= 5 and x <= 6 and (x + y) % 3 == 0:
                c = (255, 255, 255)
            im.putpixel((x, y), (c[0], c[1], c[2], 255))
    return im


def item_img(n):
    if n in PICK_TINT:
        return pickaxe(n)
    if n == "diamond":
        return diamond_icon()
    return load_16(n)


def texel(px):
    r, g, b = px[0], px[1], px[2]
    a = px[3] if len(px) > 3 else 255
    if a < 128:
        return 0
    if r == 0 and g == 0 and b == 0:
        r = 1
    return (r << 16) | (g << 8) | b


def frame_row(im, frame, cells, size):
    """Return the RGB/RGBA pixels of one frame of a layered strip."""
    out = []
    for y in range(size):
        for x in range(size):
            out.append(im.getpixel((x, frame * size + y)))
    return out


def load_16(name):
    im = Image.open(os.path.join(SRC, name + ".png")).convert("RGBA")
    w, h = im.size
    if w != 16 or h % 16 != 0:
        raise SystemExit("%s: expected 16 x 16*n, got %dx%d" % (name, w, h))
    return im


def frame16(im, frame=0):
    out = []
    for y in range(16):
        for x in range(16):
            out.append(texel(im.getpixel((x, frame * 16 + y))))
    return out


# Fine luminance detail map (64x64, mean 1.0) taken from one CC0 ambientCG
# material (rock, then grass); used only to add sub-texel grain to the
# upscaled 16x16 tiles.
_detail_cache = {}


def detail_map(which):
    if which not in _detail_cache:
        path = os.path.join(HIRES, which + ".png")
        im = Image.open(path).convert("RGB").resize((N, N), Image.LANCZOS)
        px = list(im.getdata())
        lum = [0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2] for p in px]
        mean = sum(lum) / len(lum)
        _detail_cache[which] = [l / mean for l in lum]
    return _detail_cache[which]


def hashf(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xffffffff
    h = ((h ^ (h >> 13)) * 1274126177) & 0xffffffff
    h ^= h >> 16
    return (h & 255) / 255.0


def upscale64(im, cut=False, grain=0.22, which="stone"):
    """16x16 (or layered strip frame) -> 64x64 with smooth upscale + grain."""
    if cut:
        big = im.resize((N, N), Image.BICUBIC)
        px = list(big.getdata())
        alpha = [p[3] for p in px]
        rgb = Image.new("RGB", (N, N))
        rgb.putdata([(p[0], p[1], p[2]) for p in px])
    else:
        rgb = im.convert("RGB").resize((N, N), Image.BICUBIC)
        alpha = None
    det = detail_map(which)
    out = []
    for i, p in enumerate(rgb.getdata()):
        n = 1.0 + (det[i] - 1.0) * grain + (hashf(i % N, i // N, 5) - 0.5) * 0.05
        r = int(p[0] * n)
        g = int(p[1] * n)
        b = int(p[2] * n)
        r = 0 if r < 0 else 255 if r > 255 else r
        g = 0 if g < 0 else 255 if g > 255 else g
        b = 0 if b < 0 else 255 if b > 255 else b
        if r == 0 and g == 0 and b == 0:
            r = 1
        if alpha is not None and alpha[i] < 128:
            out.append(0)
        else:
            out.append((r << 16) | (g << 8) | b)
    return out


def tile64(name):
    hp = os.path.join(HIRES, name + ".png")
    if os.path.exists(hp):
        im = Image.open(hp).convert("RGB")
        if im.size != (N, N):
            im = im.resize((N, N), Image.LANCZOS)
        return [texel(p) for p in im.getdata()]
    im16 = load_16(name)
    cut = name in ("tallgrass", "flower_rose", "glass", "leaves_oak",
                   "leaves_birch", "leaves_spruce", "leaves_acacia")
    if cut:
        return upscale64(im16, cut=True, grain=0.10, which="grass_top")
    which = "grass_top" if ("leaves" in name or "cactus" in name or
                            "pumpkin" in name or "crop" in name) else "stone"
    return upscale64(im16, cut=False, grain=0.20, which=which)


def anim64(name, n_frames):
    im = load_16(name)
    count = im.size[1] // 16
    if count < n_frames:
        raise SystemExit("%s: only %d frames" % (name, count))
    frames = []
    for i in range(n_frames):
        f = (i * count) // n_frames
        tile = im.crop((0, f * 16, 16, f * 16 + 16))
        frames.append(upscale64(tile, cut=False, grain=0.10, which="stone"))
    return frames


def emit_table(out, decl, rows, cols=32):
    out.append(decl + " = {")
    for row in rows:
        out.append("    {")
        for i in range(0, len(row), cols):
            out.append("        " + ",".join("0x%06X" % v for v in row[i:i + cols]) + ",")
        out.append("    },")
    out.append("};")


def emit_flat(out, decl, row, cols=32):
    out.append(decl + " = {")
    for i in range(0, len(row), cols):
        out.append("    " + ",".join("0x%06X" % v for v in row[i:i + cols]) + ",")
    out.append("};")


def main():
    lines = []
    lines.append("/* Generated by tools/assets/mkwctex.py. 64x64 block tiles: natural tiles")
    lines.append(" * from ambientCG CC0 1.0 materials (resources/games/wincraft/hires/,")
    lines.append(" * tools/assets/mkwchires.py), other tiles from the 16x16 Rosources CC0 1.0")
    lines.append(" * textures (resources/games/wincraft/textures/); torch and item icons 16x16.")
    lines.append(" * Do not edit: run `python3 tools/assets/mkwctex.py` instead. */")
    lines.append("#ifndef WINCRAFT_WCTEX_DATA_H")
    lines.append("#define WINCRAFT_WCTEX_DATA_H")
    lines.append("")
    lines.append("#define WCTEX_TILE_W %d" % N)
    lines.append("#define WCTEX_TILE_COUNT %d" % len(TILES))
    lines.append("#define WCTEX_ITEM_COUNT %d" % len(ITEMS))
    lines.append("")
    rows = [tile64(name) for _, name in TILES]
    emit_table(lines, "static const uint32_t wctex_tiles[WCTEX_TILE_COUNT][%d]" % (N * N), rows)
    lines.append("")
    emit_table(lines, "static const uint32_t wctex_water[8][%d]" % (N * N), anim64("water_still", 8))
    lines.append("")
    emit_table(lines, "static const uint32_t wctex_lava[8][%d]" % (N * N), anim64("lava_still", 8))
    lines.append("")
    emit_flat(lines, "static const uint32_t wctex_torch[256]", frame16(load_16("torch_on")))
    lines.append("")
    emit_table(lines, "static const uint32_t wctex_items[WCTEX_ITEM_COUNT][256]",
               [frame16(item_img(n)) for n in ITEMS], cols=16)
    lines.append("")
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    if "--check" in sys.argv:
        old = open(DST).read() if os.path.exists(DST) else ""
        if old != text:
            raise SystemExit("wctex_data.h is out of date")
        print("wctex_data.h: up to date (%d tiles, %d items)" % (len(TILES), len(ITEMS)))
        return
    open(DST, "w").write(text)
    print("wctex_data.h: %d tiles of %dx%d, 8 water frames, 8 lava frames, torch, %d items" %
          (len(TILES), N, N, len(ITEMS)))


if __name__ == "__main__":
    main()
