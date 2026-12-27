#!/usr/bin/env python3
"""Bake the WinCraft mob sprites and player arm texture into C tables.

Reads the skin sheets in resources/games/wincraft/mobs/ (Rosources texture
pack, CC0 1.0, see resources/games/wincraft/NOTICE.md) and writes
src/kernel/ui/games/wcmob_data.h.

Each mob sprite is 24x32 pixels. It is assembled from real faces of the
Minecraft-layout skin of that mob (head front, body front, legs, arms), copied
texel for texel with nearest-neighbour sampling: nothing is redrawn. The
player arm is the front face of the right arm of steve.png (4x12 texels).

Usage: python3 tools/assets/mkwcmobs.py [--check]
"""
import os
import sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "resources", "games", "wincraft", "mobs")
DST = os.path.join(ROOT, "src", "kernel", "ui", "games", "wcmob_data.h")

MW, MH = 24, 32

# Same order as the mobdefs table (MOB_TYPES) in wincraft.c:
# creeper, zombie, skeleton, spider, cow, pig, chicken, sheep, villager.
# Each part is (source rectangle x,y,w,h in the skin sheet, destination
# rectangle x,y,w,h in the 24x32 sprite). Later parts draw over earlier ones.
MOBS = [
    ("creeper", "creeper.png", [
        ((4, 20, 4, 6), (1, 21, 4, 11)),      # hind legs
        ((4, 20, 4, 6), (19, 21, 4, 11)),
        ((20, 20, 8, 12), (6, 13, 12, 11)),   # body
        ((4, 20, 4, 6), (4, 22, 6, 10)),      # front legs
        ((4, 20, 4, 6), (14, 22, 6, 10)),
        ((8, 8, 8, 8), (4, 0, 16, 15)),       # head (face)
    ]),
    ("zombie", "zombie.png", [
        ((44, 20, 4, 12), (2, 12, 5, 12)),    # arms
        ((44, 20, 4, 12), (17, 12, 5, 12)),
        ((4, 20, 4, 12), (7, 24, 4, 8)),      # legs
        ((4, 20, 4, 12), (13, 24, 4, 8)),
        ((20, 20, 8, 12), (7, 12, 10, 12)),   # body
        ((8, 8, 8, 8), (5, 0, 14, 13)),       # head
    ]),
    ("skeleton", "skeleton.png", [
        ((44, 20, 4, 12), (3, 12, 4, 12)),
        ((44, 20, 4, 12), (17, 12, 4, 12)),
        ((4, 20, 4, 12), (8, 24, 4, 8)),
        ((4, 20, 4, 12), (12, 24, 4, 8)),
        ((20, 20, 8, 12), (8, 12, 8, 12)),
        ((8, 8, 8, 8), (5, 0, 14, 13)),
    ]),
    ("spider", "spider.png", [
        ((0, 18, 4, 8), (0, 14, 6, 3)),       # eight legs
        ((0, 18, 4, 8), (0, 18, 6, 3)),
        ((0, 18, 4, 8), (0, 22, 6, 3)),
        ((0, 18, 4, 8), (0, 26, 6, 3)),
        ((0, 18, 4, 8), (18, 14, 6, 3)),
        ((0, 18, 4, 8), (18, 18, 6, 3)),
        ((0, 18, 4, 8), (18, 22, 6, 3)),
        ((0, 18, 4, 8), (18, 26, 6, 3)),
        ((0, 8, 12, 6), (4, 9, 16, 11)),      # body
        ((40, 12, 8, 8), (6, 2, 12, 10)),     # head (red eyes)
    ]),
    ("cow", "cow.png", [
        ((4, 20, 4, 12), (3, 22, 5, 10)),     # legs
        ((4, 20, 4, 12), (16, 22, 5, 10)),
        ((30, 18, 16, 10), (2, 11, 20, 12)),  # body (white and brown patches)
        ((8, 8, 8, 8), (5, 0, 14, 12)),       # head
    ]),
    ("pig", "pig.png", [
        ((4, 20, 4, 10), (3, 22, 5, 10)),
        ((4, 20, 4, 10), (16, 22, 5, 10)),
        ((32, 16, 16, 12), (2, 11, 20, 12)),
        ((8, 8, 8, 8), (5, 0, 14, 12)),
        ((16, 16, 4, 3), (9, 8, 6, 4)),       # snout
    ]),
    ("chicken", "chicken.png", [
        ((32, 0, 4, 8), (8, 24, 3, 8)),       # legs
        ((32, 0, 4, 8), (13, 24, 3, 8)),
        ((8, 10, 10, 8), (5, 11, 14, 11)),    # body (feathers)
        ((0, 0, 8, 8), (6, 0, 12, 11)),       # head (beak and wattle)
    ]),
    ("sheep", "sheep.png", [
        ((0, 16, 4, 12), (3, 22, 5, 10)),
        ((0, 16, 4, 12), (16, 22, 5, 10)),
        ((32, 16, 16, 12), (2, 11, 20, 12)),  # wool body
        ((8, 8, 8, 8), (5, 0, 14, 12)),       # head
    ]),
    ("villager", "villager.png", [
        ((44, 20, 4, 12), (2, 12, 5, 12)),
        ((44, 20, 4, 12), (17, 12, 5, 12)),
        ((4, 20, 4, 12), (7, 24, 4, 8)),
        ((4, 20, 4, 12), (13, 24, 4, 8)),
        ((20, 20, 8, 12), (7, 12, 10, 12)),   # robe
        ((8, 8, 8, 8), (5, 0, 14, 13)),       # head
    ]),
]

# Front face of the right arm of steve.png, 4x12 texels (sleeve on the first
# four rows, skin below): the first-person hand in wincraft_draw_hand().
HAND = ("steve.png", (44, 20, 4, 12))
ARM_W, ARM_H = 4, 12


def texel(px):
    r, g, b, a = px
    if a < 128:
        return 0
    if r == 0 and g == 0 and b == 0:
        r = 1
    return (r << 16) | (g << 8) | b


def build_mob(filename, parts):
    src = Image.open(os.path.join(SRC, filename)).convert("RGBA")
    out = [0] * (MW * MH)
    for (sx, sy, sw, sh), (dx, dy, dw, dh) in parts:
        for y in range(dh):
            for x in range(dw):
                px = src.getpixel((sx + x * sw // dw, sy + y * sh // dh))
                c = texel(px)
                if c == 0:
                    continue
                tx, ty = dx + x, dy + y
                if 0 <= tx < MW and 0 <= ty < MH:
                    out[ty * MW + tx] = c
    return out


def emit_table(out, decl, rows, cols=16):
    out.append(decl + " = {")
    for row in rows:
        out.append("    {")
        for i in range(0, len(row), cols):
            out.append("        " + ",".join("0x%06X" % v for v in row[i:i + cols]) + ",")
        out.append("    },")
    out.append("};")


def build_arm():
    filename, (sx, sy, sw, sh) = HAND
    src = Image.open(os.path.join(SRC, filename)).convert("RGBA")
    out = []
    for y in range(ARM_H):
        for x in range(ARM_W):
            out.append(texel(src.getpixel((sx + x, sy + y))))
    return out


def main():
    lines = []
    lines.append("/* Generated by tools/assets/mkwcmobs.py from the mob skins in")
    lines.append(" * resources/games/wincraft/mobs/ (Rosources texture pack, CC0 1.0).")
    lines.append(" * Do not edit: run `python3 tools/assets/mkwcmobs.py` instead. */")
    lines.append("#ifndef WINCRAFT_WCMOB_DATA_H")
    lines.append("#define WINCRAFT_WCMOB_DATA_H")
    lines.append("")
    lines.append("#define WCMOB_SPRITE_COUNT %d" % len(MOBS))
    lines.append("#define WCMOB_SPRITE_W %d" % MW)
    lines.append("#define WCMOB_SPRITE_H %d" % MH)
    lines.append("#define WCHAND_ARM_W %d" % ARM_W)
    lines.append("#define WCHAND_ARM_H %d" % ARM_H)
    lines.append("")
    emit_table(lines, "static const uint32_t wcmob_sprites[WCMOB_SPRITE_COUNT][WCMOB_SPRITE_W * WCMOB_SPRITE_H]",
               [build_mob(f, p) for _, f, p in MOBS])
    lines.append("")
    arm = build_arm()
    lines.append("static const uint32_t wchand_arm[WCHAND_ARM_H * WCHAND_ARM_W] = {")
    for i in range(0, len(arm), ARM_W):
        lines.append("    " + ",".join("0x%06X" % v for v in arm[i:i + ARM_W]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    if "--check" in sys.argv:
        old = open(DST).read() if os.path.exists(DST) else ""
        if old != text:
            raise SystemExit("wcmob_data.h is out of date")
        print("wcmob_data.h: up to date (%d sprites)" % len(MOBS))
        return
    open(DST, "w").write(text)
    print("wcmob_data.h: %d sprites of %dx%d" % (len(MOBS), MW, MH))


if __name__ == "__main__":
    main()
