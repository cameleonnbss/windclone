#!/usr/bin/env python3
"""Bake the WinCraft mob textures and player arm texture into C tables.

Reads the skin sheets in resources/games/wincraft/mobs/ (Rosources texture
pack, CC0 1.0, see resources/games/wincraft/NOTICE.md) and writes
src/kernel/ui/games/wcmob_data.h.

Each mob has four 16x16 face textures (head, body, leg, arm) sampled texel
for texel from the real front face of that part in the mob's skin sheet,
nearest neighbour: nothing is redrawn. wincraft_draw.inc assembles them into
3D boxes (mob_models[] in wincraft_draw.inc). The last entry, WCMOB_PLAYER,
is the player's own skin (steve.png) for the third-person model. The player
arm tile (16x16) is the 4x12 front face of the right arm of steve.png,
sleeve rows first.

Usage: python3 tools/assets/mkwcmobs.py [--check]
"""
import os
import sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "resources", "games", "wincraft", "mobs")
DST = os.path.join(ROOT, "src", "kernel", "ui", "games", "wcmob_data.h")

TW, TH = 16, 16
PART_HEAD, PART_BODY, PART_LEG, PART_ARM = 0, 1, 2, 3
NPART = 4

# Same order as the mobdefs table (MOB_TYPES) in wincraft.c:
# creeper, zombie, skeleton, spider, cow, pig, chicken, sheep, villager.
# Each entry: file + (x, y, w, h) front-face rectangle in the skin sheet for
# head, body, leg, arm (arm None = same part as the leg).
MOBS = [
    ("creeper", "creeper.png", (8, 8, 8, 8), (20, 20, 8, 12), (4, 20, 4, 6), None),
    ("zombie", "zombie.png", (8, 8, 8, 8), (20, 20, 8, 12), (4, 20, 4, 12), (44, 20, 4, 12)),
    ("skeleton", "skeleton.png", (8, 8, 8, 8), (20, 20, 8, 12), (4, 20, 4, 12), (44, 20, 4, 12)),
    ("spider", "spider.png", (40, 12, 8, 8), (0, 8, 12, 6), (0, 18, 4, 8), None),
    ("cow", "cow.png", (8, 8, 8, 8), (30, 18, 16, 10), (4, 20, 4, 12), None),
    ("pig", "pig.png", (8, 8, 8, 8), (32, 16, 16, 12), (4, 20, 4, 10), None),
    ("chicken", "chicken.png", (0, 0, 8, 8), (8, 10, 10, 8), (32, 0, 4, 8), None),
    ("sheep", "sheep.png", (8, 8, 8, 8), (32, 16, 16, 12), (0, 16, 4, 12), None),
    ("villager", "villager.png", (8, 8, 8, 8), (20, 20, 8, 12), (4, 20, 4, 12), (44, 20, 4, 12)),
    # blaze (lot 0.1.852): no skin sheet; its textures are generated below
    # from our own palette (yellow rods, glowing head with eyes), CC0 1.0.
    ("blaze", None, None, None, None, None),
]

# Front face of the right arm of steve.png, 4x12 texels (sleeve on the first
# four rows, skin below): the first-person arm in draw_arm_view().
HAND = ("steve.png", (44, 20, 4, 12))

# Player skin for the third-person model (lot 0.1.814): same 64x64 sheet as
# the other skins, head/body/leg/arm front faces.
PLAYER = ("player", "steve.png", (8, 8, 8, 8), (20, 20, 8, 12), (4, 20, 4, 12), (44, 20, 4, 12))
# Back faces of the same skin (hair at the back of the head, shirt back, jeans
# back, arm back), sampled from the standard 64x64 sheet layout.
PLAYER_BACK = ((24, 8, 8, 8), (32, 20, 8, 12), (12, 20, 4, 12), (52, 20, 4, 12))


def texel(px):
    r, g, b, a = px
    if a < 128:
        return 0
    if r == 0 and g == 0 and b == 0:
        r = 1
    return (r << 16) | (g << 8) | b


def part_tile(src, rect):
    sx, sy, sw, sh = rect
    out = [0] * (TW * TH)
    for y in range(TH):
        for x in range(TW):
            c = texel(src.getpixel((sx + x * sw // TW, sy + y * sh // TH)))
            if c == 0:
                c = 0x404040        # opaque dark fallback, never cut out
            out[y * TW + x] = c
    return out


def blaze_tile(part):
    """Blaze face textures, drawn here (no external asset): a bright yellow
    head with two orange eyes and a darker mouth, and striped yellow-orange
    rods for the body and the arms/legs."""
    out = [0] * (TW * TH)
    for y in range(TW):
        for x in range(TW):
            if part == PART_HEAD:
                edge = x == 0 or y == 0 or x == TW - 1 or y == TW - 1
                eye = (y in (6, 7)) and (x in (3, 4, 11, 12))
                mouth = (y in (11, 12)) and (4 <= x <= 11)
                if eye: c = 0xC86400
                elif mouth: c = 0x7A3C00
                elif edge: c = 0xE08A10
                else:
                    c = 0xF6C21E if ((x + y) & 1) == 0 else 0xFFD84A
            else:
                band = (y // 4) & 1
                edge = x == 0 or x == TW - 1
                if edge: c = 0xB85A00
                elif band: c = 0xFFC21A
                else: c = 0xF29A0A
                if (x + y) % 5 == 0: c = 0xFFE27A
            out[y * TW + x] = c
    return out


def build_mob(filename, head, body, leg, arm):
    if filename is None:
        return [blaze_tile(p) for p in (PART_HEAD, PART_BODY, PART_LEG, PART_ARM)]
    src = Image.open(os.path.join(SRC, filename)).convert("RGBA")
    tiles = [part_tile(src, head), part_tile(src, body), part_tile(src, leg),
             part_tile(src, arm if arm else leg)]
    return tiles


def build_arm():
    filename, (sx, sy, sw, sh) = HAND
    src = Image.open(os.path.join(SRC, filename)).convert("RGBA")
    out = [0] * (TW * TH)
    for y in range(TH):
        for x in range(TW):
            c = texel(src.getpixel((sx + x * sw // TW, sy + y * sh // TH)))
            out[y * TW + x] = c if c else 0x303030
    return out


def emit_tile(out, values, indent="        "):
    for i in range(0, len(values), 16):
        out.append(indent + ",".join("0x%06X" % v for v in values[i:i + 16]) + ",")


def main():
    lines = []
    lines.append("/* Generated by tools/assets/mkwcmobs.py from the mob skins in")
    lines.append(" * resources/games/wincraft/mobs/ (Rosources texture pack, CC0 1.0);")
    lines.append(" * the blaze tiles are drawn by the script itself (CC0 1.0).")
    lines.append(" * Do not edit: run `python3 tools/assets/mkwcmobs.py` instead. */")
    lines.append("#ifndef WINCRAFT_WCMOB_DATA_H")
    lines.append("#define WINCRAFT_WCMOB_DATA_H")
    lines.append("")
    lines.append("#define WCMOB_TEX_COUNT %d" % (len(MOBS) + 1))
    lines.append("#define WCMOB_PLAYER %d" % len(MOBS))
    lines.append("#define WCMOB_PART_COUNT %d" % NPART)
    lines.append("#define WCMOB_TEX_W %d" % TW)
    lines.append("#define WCMOB_TEX_H %d" % TH)
    lines.append("")
    lines.append("/* [mob][part: head, body, leg, arm][16x16] */")
    lines.append("static const uint32_t wcmob_tex[WCMOB_TEX_COUNT][WCMOB_PART_COUNT][WCMOB_TEX_W * WCMOB_TEX_H] = {")
    for name, f, head, body, leg, arm in MOBS + [PLAYER]:
        lines.append("    {  /* %s: %s */" % (name, f or "generated"))
        for tile in build_mob(f, head, body, leg, arm):
            lines.append("    {")
            emit_tile(lines, tile)
            lines.append("    },")
        lines.append("    },")
    lines.append("};")
    lines.append("")
    src = Image.open(os.path.join(SRC, PLAYER[1])).convert("RGBA")
    lines.append("/* Player back faces (head, body, leg, arm) for the third-person model */")
    lines.append("static const uint32_t wcmob_player_back[WCMOB_PART_COUNT][WCMOB_TEX_W * WCMOB_TEX_H] = {")
    for rect in PLAYER_BACK:
        lines.append("{")
        emit_tile(lines, part_tile(src, rect))
        lines.append("},")
    lines.append("};")
    lines.append("")
    arm = build_arm()
    lines.append("static const uint32_t wchand_arm[WCMOB_TEX_H * WCMOB_TEX_W] = {")
    emit_tile(lines, arm, "    ")
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    if "--check" in sys.argv:
        old = open(DST).read() if os.path.exists(DST) else ""
        if old != text:
            raise SystemExit("wcmob_data.h is out of date")
        print("wcmob_data.h: up to date (%d mobs)" % len(MOBS))
        return
    open(DST, "w").write(text)
    print("wcmob_data.h: %d mobs, %d parts of %dx%d" % (len(MOBS), NPART, TW, TH))


if __name__ == "__main__":
    main()
