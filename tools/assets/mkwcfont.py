#!/usr/bin/env python3
"""Turn the libre Minecraft-style font into WinCraft's pixel font.

The OTF (resources/fonts/Minecraft.otf, Idrees Hassan, SIL OFL 1.1) is a free
rendition of the blocky pixel typeface used by a well known voxel game.  It is
designed on an 8 pixel grid: rasterised at 8 px in monochrome (no grey, no
antialiasing) every glyph is a crisp 5x7 bitmap with an integer advance.

We bake the ink rows of each glyph into src/kernel/ui/games/wcfont.c so the kernel can
draw text with whole-pixel scaling only: one glyph pixel becomes an N x N
square, never a filtered pixel.  That is what keeps the WinCraft menus and HUD
sharp at any GUI scale.

Each glyph keeps 12 rows: row r is line row (r - TOP), so the 3 rows above the
line hold what the font draws above the capitals (the accents of À É È Ê Î Ô
Ù Û ...).  The libre font draws an accented capital one row lower than the
plain one, with a two-row accent above it; here an accented capital is rebuilt
the way the game draws it: the accent sits on line rows 0..1 (its lowest row
just above the capital top), the letter body loses one of its repeated middle
rows and sits on rows 2..6, so the bottom of the letter stays on the capital
baseline (row 6) and nothing is drawn above the line cell.  The four glyphs
the OTF does not carry (Œ, œ, þ, ÿ: it draws a missing-glyph box) are drawn
here pixel by pixel on the same grid, Œ and þ from row 1 (capital height),
œ on the x-height rows and ÿ with its diaeresis on row 0 and the y descender.

Run:  python3 tools/assets/mkwcfont.py        # writes src/kernel/ui/games/wcfont.c and src/kernel/include/wcfont.h
"""
import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FONT = os.path.join(ROOT, "resources/fonts/Minecraft.otf")
SIZE = 8          # native pixel grid of the font
LINE = 9          # rows of the text cell (8 px ascent + descenders)
TOP = 3           # rows kept above the cell: accents of the capitals, OE
ROWS = LINE + TOP

CPS = list(range(0x20, 0x7F)) + list(range(0xA1, 0x100)) + [0x152, 0x153, 0x20AC]

# Own pixel artwork for the glyphs missing from the OTF (it draws a box).
# cp -> (advance, xoff, {line row: 8 columns '#'/'/'}).  All ink stays inside
# the line cell (rows 0..8); capital-height letters start on row 1.
CUSTOM = {
    0x152: (9, 0, {              # Œ ligature: O on rows 1..6 beside an E
        1: '.##..###', 2: '#..#.#..', 3: '#..#.##.',
        4: '#..#.#..', 5: '#..#.#..', 6: '.##..###'}),
    0x153: (8, 0, {              # œ ligature on the x-height rows 3..6
        3: '.##..###', 4: '#..#.#..', 5: '#..#.##.', 6: '.##..###'}),
    0xFE: (6, 0, {               # þ thorn: ascender from row 1, bowl rows 3..5
        1: '#...', 2: '#...', 3: '####', 4: '#..#', 5: '####', 6: '#...'}),
    0xFF: (6, 0, {               # ÿ: diaeresis on row 0, y body and descender
        0: '.#.#', 3: '#...#', 4: '#...#', 5: '.####',
        6: '....#', 7: '####.'}),
}


def glyph_bitmap(font, ch):
    """ROWS bytes per glyph: byte r is the row (r - TOP) of the 9-row cell, so
    byte 0..2 are the rows above the line (accents) and byte 3..11 the cell,
    8 bits per row, bit 7 = leftmost pixel."""
    cp = ord(ch)
    if cp in CUSTOM:
        rows = [0] * ROWS
        for lr, pat in CUSTOM[cp][2].items():
            bits = 0
            for i, c in enumerate(pat):
                if c == '#':
                    bits |= 0x80 >> i
            rows[lr + TOP] = bits
        return rows, CUSTOM[cp][1]
    img = Image.new("1", (64, 40), 0)
    d = ImageDraw.Draw(img)
    d.fontmode = "1"                 # monochrome: no antialiasing, pixel snapped
    BASE = 16
    d.text((8, BASE), ch, font=font, fill=1)
    bb = img.getbbox()
    rows = [0] * ROWS
    xoff = 0
    if bb:
        x0, y0, x1, y1 = bb
        xoff = x0 - 8
        px = img.load()
        raw = {}
        for y in range(y0, y1):
            bits = 0
            for x in range(x0, x1):
                if px[x, y]:
                    bits |= 0x80 >> (x - 8)
            if bits:
                raw[y - BASE] = bits
        top, bot = min(raw), max(raw)
        if xoff < 0 or x1 - 8 > 8 or top < -TOP or bot > LINE:
            print("skip %r (box %r)" % (ch, bb))
            return rows, 0
        # the OTF draws every accented capital one row lower than the plain
        # capitals (body on rows 2..7) with its accent above; only those are
        # rebuilt, so lowercase letters with descenders are left alone
        if [r for r in sorted(raw) if r >= 2] == list(range(2, 8)) and min(raw) < 2:
            raw = accent_capital(raw, ch, CAP_BOTTOM)
            REBUILT.add(ord(ch))
        for r_line, bits in raw.items():
            if -TOP <= r_line < LINE:
                rows[r_line + TOP] = bits
    return rows, xoff


CAP_BOTTOM = 6      # last row of a plain capital in the 9-row line cell
REBUILT = set()     # code points rebuilt by accent_capital (not raw OTF pixels)


def accent_capital(raw, ch, cap_bottom):
    """Accented capital: the letter body loses one of two identical adjacent
    rows (the straight stems of E, A, I, O, U ...) and sits on rows
    cap_bottom-4..cap_bottom (2..6), the accent on rows 0..1 above it.  The
    ring of A-ring has three rows: its top row goes to row 0, the other two
    are merged on row 1.  Returns the glyph unchanged when that cannot fit in
    the line cell (never drawn above row 0)."""
    acc = [r for r in sorted(raw) if r < 2]
    body = [r for r in sorted(raw) if r >= 2]
    drop = None
    mid = len(body) // 2
    for d in range(len(body)):
        i = (mid + (d + 1) // 2) if d % 2 == 0 else (mid - (d + 1) // 2)
        if 0 <= i < len(body) and (
                (i > 0 and raw[body[i]] == raw[body[i - 1]]) or
                (i + 1 < len(body) and raw[body[i]] == raw[body[i + 1]])):
            drop = i
            break
    out = {}
    if len(acc) == 1:
        out[1] = raw[acc[0]]
    elif len(acc) == 2:
        out[0] = raw[acc[0]]
        out[1] = raw[acc[1]]
    elif len(acc) == 3:
        out[0] = raw[acc[0]]
        out[1] = raw[acc[1]] | raw[acc[2]]
    else:
        print("accented glyph %r kept as drawn (%d accent rows)" % (ch, len(acc)))
        return dict(raw)
    if drop is None:
        print("accented glyph %r kept as drawn (no repeated body row)" % ch)
        return dict(raw)
    rest = [raw[r] for i, r in enumerate(body) if i != drop]
    for k, bits in enumerate(rest):
        out[cap_bottom - (len(rest) - 1 - k)] = bits
    return out


def main():
    font = ImageFont.truetype(FONT, SIZE)
    REBUILT.clear()
    # capital baseline: last inked row of the plain capitals (the OTF draws
    # the accented capitals one row lower, the transform puts them back)
    cap_rows = [glyph_bitmap(font, c)[0] for c in "AEIOU"]
    global CAP_BOTTOM
    CAP_BOTTOM = max(r - TOP for rows in cap_rows for r in range(ROWS) if rows[r])
    REBUILT.clear()
    glyphs = []
    for cp in CPS:
        ch = chr(cp)
        rows, xoff = glyph_bitmap(font, ch)
        adv = CUSTOM[cp][0] if cp in CUSTOM else max(1, int(round(font.getlength(ch))))
        glyphs.append((cp, adv, xoff, rows))

    # sanity: every glyph without a raised accent must match PIL's own mono
    # rendering of that single character, pixel for pixel
    bad = 0
    checked = 0
    for cp, adv, xoff, rows in glyphs:
        img = Image.new("1", (64, 40), 0)
        d = ImageDraw.Draw(img)
        d.fontmode = "1"
        d.text((8, 16), chr(cp), font=font, fill=1)
        bb = img.getbbox()
        if cp in REBUILT or cp in CUSTOM or (bb and bb[1] - 16 < 0):
            continue                      # rebuilt accents and own glyphs on purpose
        checked += 1
        ref = img.load()
        for r in range(ROWS):
            for c in range(8):
                on = bool(rows[r] & (0x80 >> c))
                want = bool(ref[8 + c, 16 + r - TOP]) if bb else False
                if on != want:
                    bad += 1
    print("glyph check: %d glyphs compared, %d mismatches" % (checked, bad))
    by_cp = {g[0]: g for g in glyphs}
    for ch in "ÀÂÉÈÊÎÔÙÛÄËÏÖÜÇŒœ":
        cp, adv, xoff, rows = by_cp[ord(ch)]
        ink = sum(bin(b).count("1") for b in rows)
        first = next((r - TOP for r in range(ROWS) if rows[r]), 0)
        last = next((r - TOP for r in range(ROWS - 1, -1, -1) if rows[r]), 0)
        print("  %s adv %d ink %d rows %d..%d" % (ch, adv, ink, first, last))

    # layout check: rebuilt accented capitals end on the capital baseline (row
    # 6) and start on row 0 or 1: the accent never rises above the line cell;
    # NO glyph may have ink above row 0 (Œ, œ, þ, ÿ included: they are drawn
    # inside the line cell on purpose, not exempted)
    over = []
    for cp, adv, xoff, rows in glyphs:
        ink = [r - TOP for r in range(ROWS) if rows[r]]
        if not ink:
            continue
        if ink[0] < 0:
            over.append(chr(cp))
        if cp in REBUILT and (ink[-1] != CAP_BOTTOM or ink[-1] != 6):
            over.append(chr(cp) + "(baseline)")
    print("accented capitals rebuilt: %d; glyphs above row 0: %s"
          % (len(REBUILT), " ".join(over) if over else "none"))
    if over or bad:
        raise SystemExit("font layout check failed")

    hpath = os.path.join(ROOT, "src/kernel/include/wcfont.h")
    cpath = os.path.join(ROOT, "src/kernel/ui/games/wcfont.c")
    with open(hpath, "w") as f:
        f.write("/* Generated by tools/assets/mkwcfont.py - do not edit.\n"
                " * WinCraft pixel font: 8 px glyphs, 1 bit per pixel, integer advances.\n"
                " * Source: resources/fonts/Minecraft.otf by Idrees Hassan, SIL OFL 1.1\n"
                " * (resources/fonts/MINECRAFT-FONT-OFL.txt). */\n")
        f.write("#ifndef WINDCLONE_WCFONT_H\n#define WINDCLONE_WCFONT_H\n\n")
        f.write("#include <stdint.h>\n\n")
        f.write("struct wc_glyph {\n"
                "    uint16_t cp;      /* code point */\n"
                "    uint8_t adv;      /* pen advance in pixels */\n"
                "    int8_t xoff;      /* ink offset from the pen */\n"
                "    uint8_t rows[12]; /* row r is line row r - 3 (the first 3 rows are\n"
                "                         above the line: accents of the capitals), bit 7 = left */\n"
                "};\n\n")
        f.write("extern const struct wc_glyph wcfont_glyphs[];\n")
        f.write("extern const int wcfont_count;\n")
        f.write("#define WC_FONT_LINE_HEIGHT 9\n")
        f.write("#define WC_FONT_TOP 3       /* rows in rows[] above the top of the line */\n")
        f.write("#define WC_FONT_ROWS 12\n\n")
        f.write("#endif\n")
    with open(cpath, "w") as f:
        f.write("/* Generated by tools/assets/mkwcfont.py - do not edit.\n"
                " * Pixel font derived from resources/fonts/Minecraft.otf\n"
                " * Copyright (c) 2022, Idrees Hassan; SIL Open Font License 1.1\n"
                " * (resources/fonts/MINECRAFT-FONT-OFL.txt). */\n")
        f.write('#include "wcfont.h"\n\n')
        f.write("const struct wc_glyph wcfont_glyphs[] = {\n")
        for cp, adv, xoff, rows in glyphs:
            f.write("    {0x%04X, %d, %d, {%s}},\n" % (cp, adv, xoff, ", ".join("0x%02X" % r for r in rows)))
        f.write("};\n")
        f.write("const int wcfont_count = %d;\n" % len(glyphs))
    print("wrote", cpath)


if __name__ == "__main__":
    main()
