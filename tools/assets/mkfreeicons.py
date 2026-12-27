#!/usr/bin/env python3
"""Build the free application and game ICO files from their committed sources.

The original files downloaded from GitHub live beside the output, under
resources/icons/free/<set>/sources/. This script renders each SVG (resvg) or
reads each PNG and writes a multi-frame ICO (16, 24, 32, 48, 64 and 256 px)
at the root of the same set. tools/assets/mkicons.py then turns those ICO
frames into the kernel tables named by ICONS.md.

Sets and rights (full text in resources/icons/NOTICE.md):
  win11-theme  - yeyushengfan258/Win11-icon-theme, GPL-3.0 (COPYING, AUTHORS)
  fluentui     - microsoft/fluentui-system-icons, MIT (LICENSE)
  freedoom     - freedoom/freedoom.github.io favicon, BSD-3-Clause (COPYING.md)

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
    "win11-theme": [
        ("camera", "camera.svg"),
        ("paint", "paint.svg"),
        ("snip", "snip.svg"),
        ("solitaire", "solitaire.svg"),
        ("wincraft", "wincraft.svg"),
    ],
    "fluentui": [
        ("contacts", "contacts.svg"),
        ("phone", "phone.svg"),
        ("tetris", "tetris.svg"),
        ("todo", "todo.svg"),
    ],
    "freedoom": [
        ("doom", "favicon.png"),
    ],
}


def render(path):
    """The artwork as a 256x256 RGBA image, transparent where the source is."""
    if path.endswith(".svg"):
        png = resvg_py.svg_to_bytes(svg_path=path, width=256, height=256)
        im = Image.open(io.BytesIO(png))
    else:
        im = Image.open(path)
    im = im.convert("RGBA")
    if im.size != (256, 256):
        im = im.resize((256, 256), Image.LANCZOS)
    return im


def main():
    for set_name, icons in ICONS.items():
        base = os.path.join(FREE, set_name)
        for name, src in icons:
            path = os.path.join(base, "sources", src)
            if not os.path.exists(path):
                sys.exit("missing icon source: " + path)
            im = render(path)
            out = os.path.join(base, name + ".ico")
            im.save(out, format="ICO", sizes=[(s, s) for s in SIZES])
            print("%s -> %s" % (os.path.relpath(path, ROOT), os.path.relpath(out, ROOT)))


if __name__ == "__main__":
    main()
