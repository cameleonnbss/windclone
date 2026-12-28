#!/usr/bin/env python3
"""Build the 64x64 high-resolution WinCraft textures from ambientCG CC0 1.0
materials (https://ambientcg.com, licence CC0 1.0).

Each material's 1K colour map is downloaded (1K-JPG zip), resampled to 64x64
with Lanczos, colour-balanced to the WinCraft palette and written as
resources/games/wincraft/hires/<tile>.png.  The 64x64 PNGs are committed so
the normal build and tools/assets/mkwctex.py never need the network; rerun
this script only to refresh them:

    python3 tools/assets/mkwchires.py [--cache DIR]

--cache DIR reuses already downloaded <AssetId>_1K-JPG.zip / color.jpg files.
"""
import hashlib
import io
import os
import sys
import urllib.request
import zipfile

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DST = os.path.join(ROOT, "resources", "games", "wincraft", "hires")

# tile name -> (ambientCG asset id, target mean R,G,B)
NATURAL = {
    "grass_top": ("Grass001", (94, 152, 70)),
    "dirt": ("Ground037", (134, 96, 67)),
    "stone": ("Rock030", (128, 128, 128)),
    "cobblestone": ("PavingStones138", (122, 122, 122)),
    "sand": ("Ground054", (219, 207, 163)),
    "gravel": ("Gravel041", (133, 127, 126)),
    "log_oak": ("Bark016", (110, 85, 52)),
    "log_birch": ("Bark014", (208, 200, 180)),
    "log_spruce": ("Bark012", (76, 58, 38)),
    "planks_oak": ("Planks040", (180, 142, 92)),
    "brick": ("Bricks105", (152, 88, 74)),
    "snow": ("Snow010A", (240, 244, 248)),
    "ice": ("Ice003", (150, 180, 220)),
    "wool_colored_white": ("Fabric087", (236, 236, 236)),
    "bedrock": ("Rock023", (54, 54, 58)),
    "log_oak_top": ("Wood066", (150, 118, 78)),
    "log_birch_top": ("Wood066", (205, 190, 150)),
    "log_spruce_top": ("Wood066", (96, 74, 48)),
    "log_acacia_top": ("Wood066", (150, 90, 62)),
}

# tiles composed from two materials (same CC0 pack)
COMPOSED = {
    "grass_side": ("Grass001", "Ground037", (94, 152, 70), (134, 96, 67)),
    "sandstone_top": ("Ground054", None, (224, 214, 170), None),
    "sandstone_normal": ("Rock030", None, (214, 202, 160), None),
    "log_acacia": ("Bark012", None, (116, 104, 92), None),
    "cobblestone_mossy": ("PavingStones138", "Grass001", (112, 122, 96), (94, 152, 70)),
}


def fetch_color(asset, cache):
    """Return the colour map of one ambientCG material as a Pillow image."""
    cdir = os.path.join(cache, asset)
    os.makedirs(cdir, exist_ok=True)
    cjpg = os.path.join(cdir, "color.jpg")
    if not os.path.exists(cjpg):
        zip_path = os.path.join(cache, asset + ".zip")
        if not os.path.exists(zip_path):
            url = "https://ambientcg.com/get?file=%s_1K-JPG.zip" % asset
            print("fetch", url)
            req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 (WindClone build)"})
            with urllib.request.urlopen(req, timeout=120) as resp, open(zip_path, "wb") as fh:
                fh.write(resp.read())
        with zipfile.ZipFile(zip_path) as z:
            name = None
            for n in z.namelist():
                if "Color" in n and n.lower().endswith(".jpg"):
                    name = n
                    break
            if name is None:
                raise SystemExit("%s: no colour map" % asset)
            open(cjpg, "wb").write(z.read(name))
    return Image.open(cjpg).convert("RGB")


def balance(im, target):
    """Resample to 64x64 and move each channel mean to the target colour."""
    im = im.resize((64, 64), Image.LANCZOS)
    px = list(im.getdata())
    n = len(px)
    means = [sum(p[c] for p in px) / n for c in range(3)]
    out = []
    for r, g, b in px:
        v = [r, g, b]
        for c in range(3):
            x = int(v[c] * target[c] / max(means[c], 1))
            v[c] = 0 if x < 0 else 255 if x > 255 else x
        out.append(tuple(v))
    im.putdata(out)
    return im


def hashf(x, y, seed):
    h = hashlib.md5(("%d,%d,%d" % (x, y, seed)).encode()).digest()
    return h[0] / 255.0


def grass_side(grass, dirt):
    out = dirt.copy()
    gp, dp = grass.load(), out.load()
    for x in range(64):
        depth = 11 + int(hashf(x, 0, 7) * 6)
        for y in range(depth + 3):
            if y <= depth:
                r, g, b = gp[x, (y + 20) % 64]
                dp[x, y] = (int(r * 0.82), int(g * 0.82), int(b * 0.82))
            else:
                r, g, b = dp[x, y]
                dp[x, y] = (int(r * 0.72), int(g * 0.72), int(b * 0.72))
    return out


def mossy(cobble, grass):
    out = cobble.copy()
    cp, gp, op = cobble.load(), grass.load(), out.load()
    for y in range(64):
        for x in range(64):
            n = hashf(x >> 1, y >> 1, 3) * 0.6 + hashf(x, y, 11) * 0.4
            if n > 0.52:
                r, g, b = gp[x, y]
                c = cp[x, y]
                t = min(1.0, (n - 0.52) * 4.0)
                op[x, y] = (int(c[0] * (1 - t) + r * t * 0.9),
                            int(c[1] * (1 - t) + g * t * 0.9),
                            int(c[2] * (1 - t) + b * t * 0.9))
    return out


def main():
    cache = "/tmp/acg"
    for i, a in enumerate(sys.argv):
        if a == "--cache" and i + 1 < len(sys.argv):
            cache = sys.argv[i + 1]
    os.makedirs(DST, exist_ok=True)
    src = {}
    for name, (asset, target) in NATURAL.items():
        src[name] = fetch_color(asset, cache)
        balance(src[name], target).save(os.path.join(DST, name + ".png"))
        print("%-22s <- %s" % (name, asset))
    for name, (a1, a2, t1, t2) in COMPOSED.items():
        base = balance(fetch_color(a1, cache), t1)
        if name == "grass_side":
            base = grass_side(base, balance(fetch_color(a2, cache), t2))
        elif name == "cobblestone_mossy":
            base = mossy(base, balance(fetch_color(a2, cache), t2))
        base.save(os.path.join(DST, name + ".png"))
        print("%-22s <- %s%s" % (name, a1, (" + " + a2) if a2 else ""))
    # which material backs which tile, for the credits and the NOTICE
    used = sorted(set([v[0] for v in NATURAL.values()] +
                      [v[0] for v in COMPOSED.values()] +
                      [v[1] for v in COMPOSED.values() if v[1]]))
    lines = ["WinCraft 64x64 textures — sources (all CC0 1.0, ambientCG)",
             "",
             "Each PNG in this folder is a 64x64 Lanczos resample of the 1K colour",
             "map of the ambientCG material below, colour-balanced to the WinCraft",
             "palette.  ambientCG assets are released under CC0 1.0 (public",
             "domain): https://ambientcg.com/license",
             ""]
    for name in sorted(set(list(NATURAL.keys()) + list(COMPOSED.keys()))):
        if name in NATURAL:
            aid = NATURAL[name][0]
        else:
            aid = COMPOSED[name][0] + (" + " + COMPOSED[name][1] if COMPOSED[name][1] else "")
        lines.append("%-22s : %s" % (name + ".png", aid))
    lines.append("")
    lines.append("Materials downloaded (1K-JPG): " + ", ".join(used))
    lines.append("https://ambientcg.com/get?file=<AssetId>_1K-JPG.zip")
    open(os.path.join(DST, "SOURCES.txt"), "w").write("\n".join(lines) + "\n")
    print("wrote", len(NATURAL) + len(COMPOSED), "tiles + SOURCES.txt")


if __name__ == "__main__":
    main()
