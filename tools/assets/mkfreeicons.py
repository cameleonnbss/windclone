#!/usr/bin/env python3
"""Build the free application and game ICO files from their committed sources.

The original files downloaded from GitHub live beside the output, under
resources/icons/free/<set>/sources/. This script renders each SVG (resvg) or
reads each PNG and writes a multi-frame ICO (16, 24, 32, 48, 64 and 256 px)
at the root of the same set. Every frame is rendered from the source at that
exact size (an SVG is rasterised at 16, 24, 32, 48, 64 and 256 px; a PNG is
reduced with Lanczos and upscaled with nearest neighbour to keep pixel art
sharp), so no frame is a blurry resample of another. The WinCraft icon is the
exception in shape only: it is the grass block of the game projected from the
two real CC0 textures (grass_top.png and grass_side.png), one frame per size.
tools/assets/mkicons.py then turns those ICO frames into the kernel tables
named by ICONS.md.

Sets and rights (full text in resources/icons/NOTICE.md):
  doom         - Chocolate Doom icon, chocolate-doom/icon, GPL-2.0
                 (artwork by Helena Peic Tukuljac, @Hella ; LICENSE-GPL-2.0.txt) ;
                 the square SVG is rendered at every size and the 256 px PNG is
                 written beside the ICO
  fluentui     - microsoft/fluentui-system-icons, MIT (LICENSE)
  start        - logo Windows 11 (`docs/windows-logo.svg`, domaine public)
  wincraft     - ambientCG Grass001 + Ground037 textures, CC0 1.0 (LICENCE-ambientCG.txt)

Run: PYTHONPATH=/path/to/pillow:/path/to/resvg-py python3 tools/assets/mkfreeicons.py
Requires Pillow and resvg-py (resvg_py).
"""
import io
import os
import sys

from PIL import Image, ImageDraw
import resvg_py

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FREE = os.path.join(ROOT, "resources/icons/free")
SIZES = (16, 24, 32, 48, 64, 256)

# set -> [(output name, source file in sources/)]
# A None source marks an icon built from several files by a renderer below.
ICONS = {
    "doom": [
        ("doom", "doom.svg"),
    ],
    "fluentui": [
        ("tetris", "tetris.svg"),
        ("pdf", "document_pdf.svg"),
    ],
    "start": [
        ("start", None),
    ],
    "wincraft": [
        ("wincraft", None),
    ],
}

# Sets that also keep a square PNG copy of their 256 px frame beside the ICO.
PNGS = {
    "doom": "doom.png",
}


def render(path, size):
    """The artwork at exactly size x size RGBA, transparent where the source is.

    An SVG is rendered into a size x size box; if the result is not square
    (the DOOM icon SVG is square, 64x64) it is centred on a transparent square
    so every ICO frame is square."""
    if path.endswith(".svg"):
        png = resvg_py.svg_to_bytes(svg_path=path, width=size, height=size)
        im = Image.open(io.BytesIO(png)).convert("RGBA")
        if im.size != (size, size):
            sq = Image.new("RGBA", (size, size), (0, 0, 0, 0))
            sq.alpha_composite(im, ((size - im.width) // 2,
                                    (size - im.height) // 2))
            im = sq
        return im
    im = Image.open(path)
    if im.size != (size, size):
        upscale = size > max(im.size)
        im = im.resize((size, size),
                       Image.NEAREST if upscale else Image.LANCZOS)
    return im.convert("RGBA")


def _cube_pixel(px, tex_top, tex_side, u, v):
    """One pixel of the isometric grass block at normalised (u, v) in [0,1].

    Same cube as the in-game block icons (wincraft.c build_block_cube_icon):
    top vertex (0.5, 0.02), right (0.98, 0.26), front (0.5, 0.50), left
    (0.02, 0.26), bottom (0.5, 0.98), lower-left (0.02, 0.74), lower-right
    (0.98, 0.74). Top face samples grass_top, the two side faces sample
    grass_side with the game's shading (top 256, left 224, right 160)."""
    a = ((v - 0.02) / 0.24 + (u - 0.5) / 0.48) / 2
    b = ((v - 0.02) / 0.24 - (u - 0.5) / 0.48) / 2
    tw, th = tex_top.size
    sw, sh = tex_side.size
    if 0 <= a < 1 and 0 <= b < 1:
        r, g, bl, al = tex_top.getpixel(
            (min(tw - 1, int(b * tw)), min(th - 1, int(a * th))))
        return (r, g, bl, al)
    a = (u - 0.02) / 0.48
    if 0 <= a < 1:
        b = (v - 0.26 - 0.24 * a) / 0.48
        if 0 <= b < 1:
            r, g, bl, al = tex_side.getpixel(
                (min(sw - 1, int(a * sw)), min(sh - 1, int(b * sh))))
            return (r * 224 // 256, g * 224 // 256, bl * 224 // 256, al)
    a = (u - 0.5) / 0.48
    if 0 <= a < 1:
        b = (v - 0.50 + 0.24 * a) / 0.48
        if 0 <= b < 1:
            r, g, bl, al = tex_side.getpixel(
                (min(sw - 1, int(a * sw)), min(sh - 1, int(b * sh))))
            return (r * 160 // 256, g * 160 // 256, bl * 160 // 256, al)
    return (0, 0, 0, 0)


def render_start(size):
    """The Windows 11 Start logo at exactly size x size, transparent gaps.

    Same four-square geometry as docs/windows-logo.svg (2311 / 4875 pane);
    integer pixels keep the 2 px gaps crisp at 16-32 px instead of fading
    into an anti-aliased flat square."""
    pane = size * 2311 // 4875
    gap = size - 2 * pane
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for x, y in ((0, 0), (pane + gap, 0), (0, pane + gap),
                 (pane + gap, pane + gap)):
        d.rectangle([x, y, x + pane - 1, y + pane - 1],
                    fill=(0x00, 0x78, 0xD4, 255))
    return im


def render_wincraft(size):
    """The WinCraft grass block at exactly size x size, from the CC0 textures."""
    base = os.path.join(FREE, "wincraft", "sources")
    top = Image.open(os.path.join(base, "grass_top.png")).convert("RGBA")
    side = Image.open(os.path.join(base, "grass_side.png")).convert("RGBA")
    ss = 4 if size <= 64 else 2
    big = size * ss
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    px = im.load()
    for y in range(big):
        v = (y + 0.5) / big
        for x in range(big):
            px[x, y] = _cube_pixel(px, top, side, (x + 0.5) / big, v)
    if ss > 1:
        im = im.resize((size, size), Image.LANCZOS)
    return im


def main():
    for set_name, icons in ICONS.items():
        base = os.path.join(FREE, set_name)
        for name, src in icons:
            if src is None:
                if set_name == "start":
                    frames = {size: render_start(size) for size in SIZES}
                    label = "resources/icons/free/start/sources/start.svg"
                elif set_name == "wincraft":
                    frames = {size: render_wincraft(size) for size in SIZES}
                    label = "resources/icons/free/wincraft/sources/grass_{top,side}.png"
                else:
                    sys.exit("no renderer for %s/%s" % (set_name, name))
            else:
                path = os.path.join(base, "sources", src)
                if not os.path.exists(path):
                    sys.exit("missing icon source: " + path)
                frames = {size: render(path, size) for size in SIZES}
                label = os.path.relpath(path, ROOT)
            out = os.path.join(base, name + ".ico")
            frames[256].save(out, format="ICO",
                             sizes=[(s, s) for s in SIZES],
                             append_images=[frames[s] for s in SIZES if s != 256])
            print("%s -> %s" % (label, os.path.relpath(out, ROOT)))
            if set_name in PNGS:
                png_out = os.path.join(base, PNGS[set_name])
                frames[256].save(png_out, format="PNG")
                print("%s -> %s" % (label, os.path.relpath(png_out, ROOT)))


if __name__ == "__main__":
    main()
