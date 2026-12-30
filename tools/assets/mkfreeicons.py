#!/usr/bin/env python3
"""Build the free application and game ICO files from their committed sources.

The original files downloaded from GitHub live beside the output, under
resources/icons/free/<set>/sources/. This script renders each SVG (resvg) or
reads each PNG and writes a multi-frame ICO (16, 24, 32, 48, 64 and 256 px)
at the root of the same set. Every frame is rendered from the source at that
exact size (an SVG is rasterised at 16, 24, 32, 48, 64 and 256 px; a PNG is
reduced with Lanczos and upscaled with nearest neighbour to keep pixel art
sharp), so no frame is a blurry resample of another. tools/assets/mkicons.py
then turns those ICO frames into the kernel tables named by ICONS.md.

Sets and rights (full text in resources/icons/NOTICE.md):
  freedoom     - freedoom/freedoom.github.io favicon, BSD-3-Clause modified (COPYING.adoc)
  fluentui     - microsoft/fluentui-system-icons, MIT (LICENSE)

Run: PYTHONPATH=/path/to/pillow:/path/to/resvg-py python3 tools/assets/mkfreeicons.py
Requires Pillow and resvg-py (resvg_py).
"""
import io
import os
import sys

from PIL import Image
import resvg_py

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FREE = os.path.join(ROOT, "resources/icons/free")
SIZES = (16, 24, 32, 48, 64, 256)

# set -> [(output name, source file in sources/)]
ICONS = {
    "freedoom": [
        ("doom", "favicon.png"),
    ],
    "fluentui": [
        ("tetris", "tetris.svg"),
        ("wincraft", "games.svg"),
    ],
}


def render(path, size):
    """The artwork at exactly size x size RGBA, transparent where the source is."""
    if path.endswith(".svg"):
        png = resvg_py.svg_to_bytes(svg_path=path, width=size, height=size)
        im = Image.open(io.BytesIO(png))
    else:
        im = Image.open(path)
        if im.size != (size, size):
            upscale = size > max(im.size)
            im = im.resize((size, size),
                           Image.NEAREST if upscale else Image.LANCZOS)
    return im.convert("RGBA")


def main():
    for set_name, icons in ICONS.items():
        base = os.path.join(FREE, set_name)
        for name, src in icons:
            path = os.path.join(base, "sources", src)
            if not os.path.exists(path):
                sys.exit("missing icon source: " + path)
            frames = {size: render(path, size) for size in SIZES}
            out = os.path.join(base, name + ".ico")
            frames[256].save(out, format="ICO",
                             sizes=[(s, s) for s in SIZES],
                             append_images=[frames[s] for s in SIZES if s != 256])
            print("%s -> %s" % (os.path.relpath(path, ROOT), os.path.relpath(out, ROOT)))


if __name__ == "__main__":
    main()
