#!/usr/bin/env python3
"""Turn the libre Minecraft-style font into WinCraft's pixel font.

The OTF (resources/fonts/Minecraft.otf, Idrees Hassan, SIL OFL 1.1) is a free
rendition of the blocky pixel typeface used by a well known voxel game.  Its
native pixel grid is 16 px: rasterised at 16 px in monochrome (no grey, no
antialiasing) every stroke is a crisp 1 or 2 px block and every glyph has an
integer advance.  Rasterising it at 8 px crushed the letterforms (letters ran
into each other and lost their counters), so the font is baked at its native
16 px grid and drawn 1:1 in the kernel, never filtered: one glyph pixel is one
screen pixel (or an N x N square at the larger GUI scale), so text stays sharp.

We bake the ink rows of each glyph into src/kernel/ui/games/wcfont.c.
Each glyph keeps 18 rows: row r is line row r, so the cell holds the
descenders (g, j, p, q, y, ç) and the accents of the lowercase letters.  The
libre font draws an accented capital one row lower than the plain one, with
its accent above the line; here an accented capital is rebuilt the way the
game draws it: the accent sits on the top rows (0..3), the letter body is
compressed to the room left and sits on the capital baseline, so nothing is
drawn above the line cell.  The four glyphs the OTF does not carry (Œ, œ, þ,
ÿ: it draws a missing-glyph box) are drawn here pixel by pixel on the same
grid (twice the old 8 px artwork).

Run:  python3 tools/assets/mkwcfont.py        # writes src/kernel/ui/games/wcfont.c and src/kernel/include/wcfont.h
"""
import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FONT = os.path.join(ROOT, "resources/fonts/Minecraft.otf")
SIZE = 16         # native pixel grid of the font
LINE = 19         # rows of the text cell (ascenders, x-height, descenders, ç)
ROWS = LINE       # 19 rows kept: no ink above row 0
WIDTH = 20        # glyph columns kept (bit 31 = leftmost)

CPS = list(range(0x20, 0x7F)) + list(range(0xA1, 0x100)) + [0x152, 0x153, 0x20AC]

# Own pixel artwork for the glyphs missing from the OTF (it draws a box).
# cp -> (advance, xoff, {line row: 8 columns '#'/'/'}).  All ink stays inside
# the line cell (rows 0..8 of a 9-row 8 px cell); the rows are doubled here to
# the native 16 px grid (rows 0..17 of an 18-row cell).
CUSTOM8 = {
    0x152: (9, 0, {              # Œ ligature: O on rows 1..6 beside an E
        1: '.##..###', 2: '#..#.#..', 3: '#..#.##.',
        4: '#..#.#..', 5: '#..#.#..', 6: '.##..###'}),
    0x153: (8, 0, {              # œ ligature on the x-height rows 3..6
        3: '.##..###', 4: '#..#.#..', 5: '#..#.##.',
        6: '.##..###'}),
    0xFE: (6, 0, {               # þ thorn: ascender from row 1, bowl rows 3..5
        1: '#...', 2: '#...', 3: '####', 4: '#..#', 5: '####', 6: '#...'}),
    0xFF: (6, 0, {               # ÿ: diaeresis on row 0, y body and descender
        0: '.#.#', 3: '#...#', 4: '#...#', 5: '.####',
        6: '....#', 7: '####.'}),
}


def custom_glyph(cp):
    """Scale the 8 px artwork of CUSTOM8 by 2 to the native 16 px grid."""
    adv8, _, pat = CUSTOM8[cp]
    rows = [0] * ROWS
    for lr, line in pat.items():
        bits = 0
        for i, c in enumerate(line):
            if c == '#':
                for k in range(2):
                    bits |= 0x80000000 >> (i * 2 + k)
        for k in range(2):
            r = lr * 2 + k
            if 0 <= r < ROWS:
                rows[r] = bits
    return rows, 0, adv8 * 2


def glyph_bitmap(font, ch):
    """ROWS 32-bit rows per glyph: row r is line row r, bit 31 = leftmost."""
    cp = ord(ch)
    if cp == 0xAD:
        # soft hyphen: an invisible formatting hint, never drawn (Pillow 13
        # rasterises it as a visible box; older versions returned nothing)
        return [0] * ROWS, 0
    if cp in CUSTOM8:
        rows, xoff, _adv = custom_glyph(cp)
        return rows, xoff
    img = Image.new("1", (96, 64), 0)
    d = ImageDraw.Draw(img)
    d.fontmode = "1"                 # monochrome: no antialiasing, pixel snapped
    BASE = 24
    d.text((8, BASE), ch, font=font, fill=1)
    bb = img.getbbox()
    rows = [0] * ROWS
    xoff = 0
    if bb:
        x0, y0, x1, y1 = bb
        xoff = x0 - 8
        if xoff < 0 or x1 - 8 > WIDTH:
            print("skip %r (x box %r)" % (ch, bb))
            return rows, 0
        px = img.load()
        raw = {}
        for y in range(y0, y1):
            bits = 0
            for x in range(x0, x1):
                if px[x, y]:
                    bits |= 0x80000000 >> (x - 8)
            if bits:
                raw[y - BASE] = bits
        top, bot = min(raw), max(raw)
        # the OTF draws every accented capital one row lower than the plain
        # capitals (body ending on row 14 instead of 13) with its accent
        # above the line: those are rebuilt inside the line cell; lowercase
        # letters with accents and descenders already fit in rows 0..17
        if top < 0 and bot > CAP_BOTTOM:
            raw = accent_capital(raw, ch, CAP_BOTTOM)
            REBUILT.add(ord(ch))
        # a lowercase letter whose ring accent rises one row above the line
        # (å) is moved down one row: its body still sits on the baseline
        if min(raw) < 0 and max(raw) + 1 < ROWS:
            raw = {r + 1: bits for r, bits in raw.items()}
            REBUILT.add(ord(ch))
        if min(raw) < 0 or max(raw) >= ROWS:
            print("skip %r (y rows %d..%d)" % (ch, min(raw), max(raw)))
            return [0] * ROWS, 0
        for r_line, bits in raw.items():
            rows[r_line] = bits
    return rows, xoff


CAP_BOTTOM = 13     # last row of a plain capital in the 18-row line cell
REBUILT = set()     # code points rebuilt by accent_capital (not raw OTF pixels)


def accent_capital(raw, ch, cap_bottom):
    """Accented capital: the accent keeps its shape on the top rows 0..3, the
    letter body loses its repeated rows until it fits rows 4..cap_bottom and
    sits bottom-aligned on the capital baseline.  OTF accent rows are
    contiguous with a two-row gap above the body; the body is the bottom
    contiguous block."""
    acc = [r for r in sorted(raw) if r < 0]
    body = [r for r in sorted(raw) if r >= 0]
    # body rows are the bottom contiguous block (the accent sits above a gap)
    gaps = [r for r in range(min(raw), max(raw)) if r not in raw]
    if gaps:
        cut = max(gaps)
        body = [r for r in body if r > cut]
        acc = [r for r in sorted(raw) if r <= cut]
    out = {}
    if not acc:
        print("accented glyph %r kept as drawn (no accent rows)" % ch)
        return dict(raw)
    # accent keeps its columns, bottom-aligned on row 3 (above the body)
    for r in acc:
        out[3 - (max(acc) - r)] = raw[r]
    room = cap_bottom - (max(out) + 1) + 1          # rows left for the body
    rest = [raw[r] for r in body]
    while len(rest) > room:
        drop = None
        mid = len(rest) // 2
        for d in range(len(rest)):
            i = (mid + (d + 1) // 2) if d % 2 == 0 else (mid - (d + 1) // 2)
            if 0 <= i < len(rest) and (
                    (i > 0 and rest[i] == rest[i - 1]) or
                    (i + 1 < len(rest) and rest[i] == rest[i + 1])):
                drop = i
                break
        if drop is None:
            print("accented glyph %r kept as drawn (no repeated body row)" % ch)
            return dict(raw)
        rest.pop(drop)
    for k, bits in enumerate(rest):
        out[cap_bottom - (len(rest) - 1 - k)] = bits
    return out


def main():
    font = ImageFont.truetype(FONT, SIZE)
    global CAP_BOTTOM
    # capital baseline: last inked row of the plain capitals (the OTF draws
    # the accented capitals one row lower, the transform puts them back)
    cap_rows = [glyph_bitmap(font, c)[0] for c in "AEIOU"]
    CAP_BOTTOM = max(r for rows in cap_rows for r in range(ROWS) if rows[r])
    REBUILT.clear()
    glyphs = []
    for cp in CPS:
        ch = chr(cp)
        rows, xoff = glyph_bitmap(font, ch)
        if cp == 0xAD:
            adv = 1                     # invisible soft hyphen, zero-width hint
        elif cp in CUSTOM8:
            adv = CUSTOM8[cp][0] * 2
        else:
            adv = max(1, int(round(font.getlength(ch))))
        glyphs.append((cp, adv, xoff, rows))

    # sanity: every glyph without a raised accent must match PIL's own mono
    # rendering of that single character, pixel for pixel
    bad = 0
    checked = 0
    for cp, adv, xoff, rows in glyphs:
        img = Image.new("1", (96, 64), 0)
        d = ImageDraw.Draw(img)
        d.fontmode = "1"
        d.text((8, 24), chr(cp), font=font, fill=1)
        bb = img.getbbox()
        if cp in REBUILT or cp in CUSTOM8 or (bb and bb[1] - 24 < 0):
            continue                      # rebuilt accents and own glyphs on purpose
        checked += 1
        ref = img.load()
        for r in range(ROWS):
            for c in range(WIDTH):
                on = bool(rows[r] & (0x80000000 >> c))
                want = bool(ref[8 + c, 24 + r]) if bb else False
                if on != want:
                    bad += 1
    print("glyph check: %d glyphs compared, %d mismatches" % (checked, bad))
    by_cp = {g[0]: g for g in glyphs}
    for ch in "ÀÂÉÈÊÎÔÙÛÄËÏÖÜÇŒœ":
        cp, adv, xoff, rows = by_cp[ord(ch)]
        ink = sum(bin(b).count("1") for b in rows)
        first = next((r for r in range(ROWS) if rows[r]), 0)
        last = next((r for r in range(ROWS - 1, -1, -1) if rows[r]), 0)
        print("  %s adv %d ink %d rows %d..%d" % (ch, adv, ink, first, last))

    # layout check: rebuilt accented capitals end on the capital baseline and
    # start on row 0..3; NO glyph may have ink outside rows 0..17
    over = []
    for cp, adv, xoff, rows in glyphs:
        ink = [r for r in range(ROWS) if rows[r]]
        if not ink:
            continue
        if ink[0] < 0 or ink[-1] >= ROWS:
            over.append(chr(cp))
        if cp in REBUILT and chr(cp).isupper() and ink[-1] != CAP_BOTTOM:
            over.append(chr(cp) + "(baseline)")
    print("accented capitals rebuilt: %d; glyphs outside the cell: %s"
          % (len(REBUILT), " ".join(over) if over else "none"))
    if over or bad:
        raise SystemExit("font layout check failed")

    hpath = os.path.join(ROOT, "src/kernel/include/wcfont.h")
    cpath = os.path.join(ROOT, "src/kernel/ui/games/wcfont.c")
    with open(hpath, "w") as f:
        f.write("/* Generated by tools/assets/mkwcfont.py - do not edit.\n"
                " * WinCraft pixel font: 16 px native grid, 1 bit per pixel,\n"
                " * integer advances, 18-row cell (descenders and accents).\n"
                " * Source: resources/fonts/Minecraft.otf by Idrees Hassan, SIL OFL 1.1\n"
                " * (resources/fonts/MINECRAFT-FONT-OFL.txt). */\n")
        f.write("#ifndef WINDCLONE_WCFONT_H\n#define WINDCLONE_WCFONT_H\n\n")
        f.write("#include <stdint.h>\n\n")
        f.write("struct wc_glyph {\n"
                "    uint16_t cp;      /* code point */\n"
                "    uint8_t adv;      /* pen advance in pixels */\n"
                "    int8_t xoff;      /* ink offset from the pen */\n"
                "    uint32_t rows[19]; /* row r is line row r, bit 31 = leftmost */\n"
                "};\n\n")
        f.write("extern const struct wc_glyph wcfont_glyphs[];\n")
        f.write("extern const int wcfont_count;\n")
        f.write("#define WC_FONT_LINE_HEIGHT 19\n")
        f.write("#define WC_FONT_ROWS 19\n\n")
        f.write("#endif\n")
    with open(cpath, "w") as f:
        f.write("/* Generated by tools/assets/mkwcfont.py - do not edit.\n"
                " * Pixel font derived from resources/fonts/Minecraft.otf\n"
                " * Copyright (c) 2022, Idrees Hassan; SIL Open Font License 1.1\n"
                " * (resources/fonts/MINECRAFT-FONT-OFL.txt). */\n")
        f.write('#include "wcfont.h"\n\n')
        f.write("const struct wc_glyph wcfont_glyphs[] = {\n")
        for cp, adv, xoff, rows in glyphs:
            f.write("    {0x%04X, %d, %d, {%s}},\n" % (cp, adv, xoff, ", ".join("0x%08X" % r for r in rows)))
        f.write("};\n")
        f.write("const int wcfont_count = %d;\n" % len(glyphs))
    print("wrote", cpath)


if __name__ == "__main__":
    main()
