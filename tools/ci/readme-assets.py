#!/usr/bin/env python3
"""Generate the WindClone README artwork (Windows 11 blue/white style).

Writes:
  docs/banner-light.svg      README banner, light theme (1280x320)
  docs/banner-dark.svg       README banner, dark theme (1280x320)
  docs/social-preview.svg    GitHub social preview source (1280x640)
  docs/social-preview.png    GitHub social preview, when resvg is available

The real Windows 11 logo (docs/windows-logo.svg, four blue squares) is the
icon. Text uses the repository fonts: Crimson Text (SIL OFL 1.1) for titles
and Selawik (SIL OFL 1.1) for labels. Both fonts are embedded in the SVG so
GitHub renders the same drawing everywhere.

Usage:
  python3 tools/ci/readme-assets.py [--date YYYY-MM-DD] [--version X.Y.Z]

Reads the version from src/kernel/include/version.h by default. Set RESVG to
the resvg binary to refresh docs/social-preview.png (resvg is optional; the
SVG is always written).
"""
import argparse
import base64
import datetime
import html
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DOCS = os.path.join(ROOT, "docs")
FONTS = os.path.join(ROOT, "resources", "fonts")

CRIMSON_BOLD = os.path.join(FONTS, "CrimsonText-Bold.ttf")
CRIMSON_ITALIC = os.path.join(FONTS, "CrimsonText-Italic.ttf")
SELAWIK = os.path.join(FONTS, "selawk.ttf")

BLUE = "#0078d4"
BLUE_DARK = "#005a9e"
BLUE_LIGHT = "#4cc2ff"
NAVY = "#0b2545"
MUTED_LIGHT = "#456078"
MUTED_DARK = "#b9d6f7"

# Real Windows 11 logo, four squares. Geometry from Windows_logo_-_2021.svg
# (Wikimedia Commons, public domain simple geometry; trademark Microsoft).
LOGO_PATHS = (
    "M0 0h2311v2310H0zm2564 0h2311v2310H2564z"
    "M0 2564h2311v2311H0zm2564 0h2311v2311H2564"
)


def b64(path):
    with open(path, "rb") as fh:
        return base64.b64encode(fh.read()).decode("ascii")


def font_css():
    return (
        "@font-face{font-family:'Crimson Text';font-style:normal;font-weight:700;"
        "src:url(data:font/ttf;base64,%s) format('truetype');}\n"
        "@font-face{font-family:'Crimson Text';font-style:italic;font-weight:400;"
        "src:url(data:font/ttf;base64,%s) format('truetype');}\n"
        "@font-face{font-family:'Selawik';font-style:normal;font-weight:400;"
        "src:url(data:font/ttf;base64,%s) format('truetype');}\n"
        % (b64(CRIMSON_BOLD), b64(CRIMSON_ITALIC), b64(SELAWIK))
    )


def font_css_selawik():
    return (
        "@font-face{font-family:'Selawik';font-style:normal;font-weight:400;"
        "src:url(data:font/ttf;base64,%s) format('truetype');}\n"
        % b64(SELAWIK)
    )


def logo(x, y, size, fill=BLUE, opacity=1.0):
    s = size / 4875.0
    return (
        '<g transform="translate(%.1f %.1f) scale(%.6f)" opacity="%.2f">'
        '<path fill="%s" d="%s"/></g>'
        % (x, y, s, opacity, fill, LOGO_PATHS)
    )


def banner(dark, version, date_text):
    if dark:
        bg1, bg2, text, sub, muted = "#051a35", "#0b2f5c", "#ffffff", "#d6e9ff", MUTED_DARK
        tile, tile_border, shadow = "#ffffff", "#8cc8ff", "#000000"
        ring, ring_soft = "#4cc2ff", "#2f8fe0"
        chip_bg, chip_fg = "#2b9bf0", "#031a33"
    else:
        bg1, bg2, text, sub, muted = "#ffffff", "#e8f3ff", NAVY, "#254764", MUTED_LIGHT
        tile, tile_border, shadow = "#ffffff", "#bfdcfb", "#0b4f9c"
        ring, ring_soft = "#0078d4", "#7cc0ff"
        chip_bg, chip_fg = BLUE, "#ffffff"

    parts = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="1280" height="320" viewBox="0 0 1280 320" role="img" aria-labelledby="title desc">',
        '<title id="title">WindClone</title>',
        '<desc id="desc">WindClone — Unix/POSIX inside. Windows 11 outside. Beta %s.</desc>' % html.escape(version),
        '<defs>',
        '<style>%s</style>' % font_css(),
        '<linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">'
        '<stop offset="0" stop-color="%s"/><stop offset="1" stop-color="%s"/></linearGradient>' % (bg1, bg2),
        '<radialGradient id="bloom" cx="0.86" cy="0.36" r="0.58">'
        '<stop offset="0" stop-color="%s" stop-opacity="%.2f"/>'
        '<stop offset="0.55" stop-color="%s" stop-opacity="%.2f"/>'
        '<stop offset="1" stop-color="%s" stop-opacity="0"/>'
        '</radialGradient>' % (ring, 0.55 if dark else 0.38, ring_soft, 0.30 if dark else 0.22, bg2),
        '<linearGradient id="ribbon" x1="0" y1="0" x2="1" y2="1">'
        '<stop offset="0" stop-color="#4cc2ff"/><stop offset="0.5" stop-color="#0078d4"/>'
        '<stop offset="1" stop-color="#004f9e"/></linearGradient>',
        '<radialGradient id="tile" cx="0.35" cy="0.25" r="0.9">'
        '<stop offset="0" stop-color="#ffffff"/><stop offset="1" stop-color="#dceeff"/></radialGradient>',
        '<filter id="tileShadow" x="-30%%" y="-30%%" width="170%%" height="180%%">'
        '<feDropShadow dx="0" dy="10" stdDeviation="14" flood-color="%s" flood-opacity="%.2f"/></filter>'
        % (shadow, 0.30 if dark else 0.22),
        '<linearGradient id="shine" x1="0" y1="0" x2="0" y2="1">'
        '<stop offset="0" stop-color="#ffffff" stop-opacity="%.2f"/>'
        '<stop offset="1" stop-color="#ffffff" stop-opacity="0"/></linearGradient>' % (0.16 if dark else 0.55),
        '<clipPath id="card"><rect width="1280" height="320" rx="24"/></clipPath>',
        '</defs>',
        '<g clip-path="url(#card)">',
        '<rect width="1280" height="320" fill="url(#bg)"/>',
        '<rect width="1280" height="320" fill="url(#bloom)"/>',
        # Bloom-like folded blue ribbon on the right, drawn as layered arcs.
        '<g transform="translate(1110 190) rotate(-16)" opacity="%.2f">' % (0.90 if dark else 0.78),
        '<ellipse rx="330" ry="205" fill="none" stroke="url(#ribbon)" stroke-width="46" opacity="0.85"/>',
        '<ellipse rx="250" ry="154" fill="none" stroke="#ffffff" stroke-width="10" opacity="%.2f"/>' % (0.22 if dark else 0.45),
        '<ellipse rx="176" ry="104" fill="none" stroke="#4cc2ff" stroke-width="30" opacity="0.80"/>',
        '<ellipse rx="110" ry="60" fill="none" stroke="#8fd3ff" stroke-width="16" opacity="0.75"/>',
        '</g>',
        '<rect width="1280" height="320" fill="url(#shine)"/>',
        # Icon tile with the real Windows logo
        '<g filter="url(#tileShadow)"><rect x="56" y="68" width="184" height="184" rx="36" fill="url(#tile)" stroke="%s" stroke-width="2"/></g>' % tile_border,
        logo(84, 96, 128, BLUE),
        # Title and baseline
        '<text x="286" y="160" font-family="Crimson Text, DejaVu Serif, serif" font-weight="700" font-size="92" fill="%s" letter-spacing="0.5">WindClone</text>' % text,
        '<rect x="290" y="178" width="104" height="6" rx="3" fill="%s"/>' % BLUE,
        '<rect x="402" y="178" width="30" height="6" rx="3" fill="#4cc2ff" opacity="0.85"/>',
        '<text x="290" y="222" font-family="Selawik, DejaVu Sans, sans-serif" font-size="26" fill="%s">Unix/POSIX inside. Windows 11 outside.</text>' % sub,
        '<text x="290" y="254" font-family="Selawik, DejaVu Sans, sans-serif" font-size="17" fill="%s">x86_64 · BIOS/UEFI ISO · ELF64 &amp; PE32+ · C · C++ · Rust · assembly</text>' % muted,
        # Version chip
        '<g transform="translate(944 44)">',
        '<rect width="288" height="42" rx="21" fill="%s"/>' % chip_bg,
        '<circle cx="26" cy="21" r="5" fill="%s"/>' % ("#031a33" if dark else "#ffffff"),
        '<text x="44" y="27" font-family="Selawik, DejaVu Sans, sans-serif" font-size="15" letter-spacing="0.8" fill="%s">BETA · %s · %s</text>'
        % (chip_fg, html.escape(version), html.escape(date_text)),
        '</g>',
        '<text x="1222" y="288" text-anchor="end" font-family="Selawik, DejaVu Sans, sans-serif" font-size="14" fill="%s">github.com/cameleonnbss/windclone</text>' % muted,
        '</g>',
        '<rect x="1" y="1" width="1278" height="318" rx="23" fill="none" stroke="%s" stroke-opacity="%.2f" stroke-width="2"/>'
        % (BLUE, 0.55 if dark else 0.35),
        '</svg>',
    ]
    return "\n".join(parts) + "\n"


def social_preview(version, date_text):
    title = "WindClone"
    parts = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="1280" height="640" viewBox="0 0 1280 640">',
        '<defs>',
        '<style>%s</style>' % font_css(),
        '<linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">'
        '<stop offset="0" stop-color="#0a5fc4"/><stop offset="0.55" stop-color="#0078d4"/>'
        '<stop offset="1" stop-color="#003f88"/></linearGradient>',
        '<linearGradient id="shade" x1="0" y1="0" x2="1" y2="0">'
        '<stop offset="0" stop-color="#003a80" stop-opacity="0.55"/>'
        '<stop offset="0.55" stop-color="#003a80" stop-opacity="0.12"/>'
        '<stop offset="1" stop-color="#003a80" stop-opacity="0"/></linearGradient>',
        '<radialGradient id="glow" cx="0.82" cy="0.40" r="0.58">'
        '<stop offset="0" stop-color="#7fd0ff" stop-opacity="0.65"/>'
        '<stop offset="0.55" stop-color="#2b9bf0" stop-opacity="0.25"/>'
        '<stop offset="1" stop-color="#003f88" stop-opacity="0"/></radialGradient>',
        '<linearGradient id="ribbon" x1="0" y1="0" x2="1" y2="1">'
        '<stop offset="0" stop-color="#b9e6ff"/><stop offset="0.5" stop-color="#4cc2ff"/>'
        '<stop offset="1" stop-color="#0a5fc4"/></linearGradient>',
        '<radialGradient id="tile" cx="0.35" cy="0.25" r="0.9">'
        '<stop offset="0" stop-color="#ffffff"/><stop offset="1" stop-color="#dceeff"/></radialGradient>',
        '<filter id="shadow" x="-30%" y="-30%" width="170%" height="180%">'
        '<feDropShadow dx="0" dy="14" stdDeviation="18" flood-color="#001a3d" flood-opacity="0.38"/></filter>',
        '<clipPath id="card"><rect width="1280" height="640" rx="0"/></clipPath>',
        '</defs>',
        '<g clip-path="url(#card)">',
        '<rect width="1280" height="640" fill="url(#bg)"/>',
        '<rect width="1280" height="640" fill="url(#glow)"/>',
        '<g transform="translate(1085 340) rotate(-18)">',
        '<ellipse rx="470" ry="300" fill="none" stroke="url(#ribbon)" stroke-width="64" opacity="0.9"/>',
        '<ellipse rx="365" ry="226" fill="none" stroke="#ffffff" stroke-width="14" opacity="0.28"/>',
        '<ellipse rx="262" ry="158" fill="none" stroke="#4cc2ff" stroke-width="42" opacity="0.85"/>',
        '<ellipse rx="166" ry="94" fill="none" stroke="#9bdcff" stroke-width="22" opacity="0.8"/>',
        '</g>',
        '<rect width="1280" height="640" fill="url(#shade)"/>',
        # Icon tile
        '<g filter="url(#shadow)"><rect x="78" y="124" width="176" height="176" rx="38" fill="url(#tile)"/></g>',
        logo(104, 150, 124, BLUE),
        # Title block
        '<text x="300" y="236" font-family="Crimson Text, DejaVu Serif, serif" font-weight="700" font-size="132" fill="#ffffff">WindClone</text>',
        '<rect x="306" y="264" width="136" height="8" rx="4" fill="#ffffff"/>',
        '<rect x="452" y="264" width="42" height="8" rx="4" fill="#9bdcff"/>',
        '<text x="304" y="330" font-family="Selawik, DejaVu Sans, sans-serif" font-size="38" fill="#eaf5ff">Unix/POSIX inside. Windows 11 outside.</text>',
        '<text x="304" y="382" font-family="Selawik, DejaVu Sans, sans-serif" font-size="22" fill="#c6e2ff">Windows 11 desktop · POSIX shell · real browser · WinCraft · DOOM · Windows .exe</text>',
        # Version pill
        '<g transform="translate(78 474)">',
        '<rect width="384" height="54" rx="27" fill="#ffffff"/>',
        '<circle cx="32" cy="27" r="6" fill="%s"/>' % BLUE,
        '<text x="52" y="35" font-family="Selawik, DejaVu Sans, sans-serif" font-size="19" letter-spacing="0.6" fill="%s">BETA · %s · %s</text>'
        % (BLUE_DARK, html.escape(version), html.escape(date_text)),
        '</g>',
        '<text x="78" y="586" font-family="Selawik, DejaVu Sans, sans-serif" font-size="20" fill="#c6e2ff">github.com/cameleonnbss/windclone</text>',
        '<text x="1202" y="586" text-anchor="end" font-family="Crimson Text, DejaVu Serif, serif" font-style="italic" font-size="22" fill="#eaf5ff">from scratch. in the open.</text>',
        '</g>',
        '</svg>',
    ]
    return "\n".join(parts) + "\n"


def read_version():
    path = os.path.join(ROOT, "src", "kernel", "include", "version.h")
    with open(path, "r", encoding="utf-8") as fh:
        m = re.search(r'#define\s+WC_VERSION\s+"([^"]+)"', fh.read())
    if not m:
        raise SystemExit("WC_VERSION missing from %s" % path)
    return m.group(1)


def find_renderer():
    for cand in (os.environ.get("RESVG"), shutil.which("resvg"),
                 shutil.which("rsvg-convert"), "/tmp/tc4/resvg/resvg"):
        if cand and os.path.exists(cand):
            return cand
    return None


def render_png(renderer, svg, png, fonts=None):
    if not renderer:
        print("note: no resvg/rsvg-convert found; kept", os.path.relpath(png, ROOT))
        return
    cmd = [renderer, svg, png]
    if os.path.basename(renderer).startswith("resvg") and fonts:
        cmd[1:1] = ["--use-fonts-dir", fonts, "--skip-system-fonts"]
    subprocess.check_call(cmd)
    print("wrote", os.path.relpath(png, ROOT))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--date", default=datetime.date.today().isoformat(),
                    help="build date, YYYY-MM-DD")
    ap.add_argument("--version", default=None)
    ap.add_argument("--no-png", action="store_true")
    args = ap.parse_args()
    version = args.version or read_version()
    try:
        day = datetime.date.fromisoformat(args.date)
    except ValueError:
        raise SystemExit("bad --date, expected YYYY-MM-DD")
    date_text = "%d %s %d" % (day.day, day.strftime("%b"), day.year)

    os.makedirs(DOCS, exist_ok=True)
    with open(os.path.join(DOCS, "banner-light.svg"), "w", encoding="utf-8") as fh:
        fh.write(banner(False, version, date_text))
    with open(os.path.join(DOCS, "banner-dark.svg"), "w", encoding="utf-8") as fh:
        fh.write(banner(True, version, date_text))
    social_svg = os.path.join(DOCS, "social-preview.svg")
    with open(social_svg, "w", encoding="utf-8") as fh:
        fh.write(social_preview(version, date_text))
    print("wrote docs/banner-light.svg, docs/banner-dark.svg, docs/social-preview.svg")
    if not args.no_png:
        render_png(find_renderer(), social_svg, os.path.join(DOCS, "social-preview.png"), FONTS)


if __name__ == "__main__":
    sys.exit(main())
