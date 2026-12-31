# Icon and wallpaper sources

## Icons: the Windows ICO pack

`resources/icons/windows/` holds the complete 521-icon pack from
https://github.com/HaydenReeve/WindowsIcons (all six folders: applications,
devices, emblems, files, folders, objects; 521 ICO files, about 81 MB, plus
the pack's own `README-WindowsIcons.md`). Each file is committed unchanged,
with every frame it shipped with (16, 24, 32, 48 and 256 px where the artist
drew them). 63 of them are drawn by WindClone today; the rest are kept so the
catalogue stays complete. The shell's icons for files, folders, drives, the
Recycle Bin, This PC, the programs and the status badges all come from these
files.

`tools/assets/mkicons.py` converts them into the kernel's ARGB arrays at 16, 24, 32,
48 and 64 px, using the ICO's own frame whenever it exists at that size, so a
16 px icon is Windows' 16 px art and not a resample of the 256 px one.
`docs/ICONS.md` lists every icon with its file and the places it is drawn.

## Icons: the Windows 11 symbol font

The ICO pack has no Wi-Fi, Ethernet, volume, battery, caption-button, chevron
or arrow icon, because Windows draws those from a font rather than from a
bitmap. `resources/fonts/Segoe Fluent Icons.ttf` is Microsoft's Windows 11 symbol
font, downloaded from Microsoft's own page (https://aka.ms/SegoeFluentIcons,
the designer package), and its EULA is copied beside it as
`Segoe-Fluent-Icons-EULA.txt`. `tools/assets/mkicons.py` renders the exact glyphs
Windows 11 uses in those places:

| Glyph | Code point | Where |
|---|---|---|
| Wifi | U+E701 | Quick settings Wi-Fi tile |
| Ethernet | U+E839 | Notification area (this machine is wired) |
| Volume | U+E767 | Notification area |
| Battery | U+E850 | Notification area, quick settings footer |
| Globe (network) | U+E774 | Settings > Réseau |
| Chevron left/right | U+E76B / U+E76C | Explorer back, pager, start menu |
| Back arrow | U+E72B | Explorer address bar |
| Wifi, Bluetooth, Airplane, Project | U+E701/E702/E709/E8DD | Quick settings tiles |
| Power | U+E7E8 | Start menu footer, power menu |
| Rename, Add | U+E8AC / U+E710 | Explorer command bar |
| Minimise / Maximise / Restore / Close | U+E921/E922/E923/E8BB | Window caption buttons |

These are masks: the shell tints them, so the same file is black on a light
title bar and white on the red close button.

## Free application and game icons

The application and game icons the Windows pack does not contain are free
artwork. Their original files from GitHub are committed in
`resources/icons/free/<set>/sources/`; `tools/assets/mkfreeicons.py` turns each
one into a multi-frame ICO (16, 24, 32, 48, 64 and 256 px) in the same folder,
and `tools/assets/mkicons.py` builds the kernel tables from those ICO files.
Every icon is credited in `docs/CREDITS.md`, `docs/ICONS.md` and `docs/ICONES.md`. No
application or game icon is left as a Segoe Fluent replacement glyph: the
glyphs that remain are shell symbols (notification area, window caption
buttons, chevrons, arrows, Start menu).

### DOOM icon - Chocolate Doom (`resources/icons/free/doom/`)

The DOOM application icon is the free Chocolate Doom icon, from the Chocolate
Doom icon repository: https://github.com/chocolate-doom/icon (commit
`914d509208f005e1cca926e8b3aecb3a72fedeb9`, 2022-06-16). The artwork is by
Helena Peic Tukuljac (@Hella), who posted it to
chocolate-doom/chocolate-doom#1020 in 2019; the repository is maintained by
Simon Howard (@fragglet). It is licensed under the GNU General Public License
v2.0 (GPL-2.0, the same license as the doomgeneric engine in `vendor/doom/`);
the repository's `COPYING` is copied as `LICENSE-GPL-2.0.txt` and the
provenance is in `SOURCES.md`. `doom.svg` is a square 64x64 drawing (a
door-shaped "D" in Doom orange, red, purple and blue) and is committed
unchanged in `sources/`:

| File | Original | Icon drawn |
|---|---|---|
| `doom.ico`, `doom.png` | `sources/doom.svg` (chocolate-doom/icon `doom.svg`) | Chocolate Doom icon for the DOOM application (`WC_ICON_DOOM_APP`): desktop, Start menu, Store, taskbar and window |

`tools/assets/mkfreeicons.py` renders each frame from the SVG at its exact
size (16, 24, 32, 48, 64 and 256 px); `doom.png` is the 256x256 PNG. « DOOM »
is a trademark of its owner; the icon is used only to identify the DOOM game
that WindClone hosts, and WindClone is not affiliated with or endorsed by id
Software. No Freedoom favicon and no id Software game artwork is used; the
game data in `resources/games/freedoom1.wad` still comes from the Freedoom
project.

### Fluent UI System Icons - Tetris and PDF viewer (`resources/icons/free/fluentui/`)

Two icons from Microsoft's open-source Fluent UI System Icons:
https://github.com/microsoft/fluentui-system-icons (commit
acc9fdaa5aa29883ff9acf9b5c944c18d2eb7331), MIT licence (copyright 2020
Microsoft Corporation; `LICENSE` copied in the folder). The original SVGs are
committed in `sources/`:

| ICO | Original SVG (path in the Fluent repository) | Icon drawn |
|---|---|---|
| `tetris.ico` | `assets/Tetris App/SVG/ic_fluent_tetris_app_48_filled.svg` | Falling tetrominoes for Tetris (`WC_ICON_TETRIS_APP`) |
| `pdf.ico` | `assets/Document PDF/SVG/ic_fluent_document_pdf_32_filled.svg` | PDF page with "PDF" for the PDF viewer (`WC_ICON_PDF_APP`) |

Only the fill colour of each SVG is changed, from the original `#212121` to
the Windows accent blue `#0078D4`, so the icons stay readable on the dark
taskbar. The drawing itself is unchanged. `tools/assets/mkfreeicons.py`
renders every ICO frame from the SVG at that exact size (16, 24, 32, 48, 64
and 256 px), so no size is a resample of another. Microsoft Fluent UI has no
application icon for the PDF viewer because Windows 11 opens PDF files in
Edge, so the open-source Document PDF glyph is the Microsoft-drawn PDF page.

### Start button logo - Windows 11 (`resources/icons/free/start/`)

The Start button used to draw four rectangles in code. It now uses a real
icon, `WC_ICON_START`, built from the same vector as `docs/windows-logo.svg`
(Windows_logo_-_2021.svg on Wikimedia Commons, simple public-domain geometry:
four `#0078d4` squares). The SVG is committed as `sources/start.svg` and
`tools/assets/mkfreeicons.py` draws every ICO frame (16, 24, 32, 48, 64 and
256 px) with the same four-square geometry, snapped to whole pixels so the
gaps stay transparent at small sizes. The Windows logo and name are Microsoft trademarks, used here
only as a visual reference in an unaffiliated hobby project.

### WinCraft - grass block from the CC0 textures (`resources/icons/free/wincraft/`)

WinCraft is an original game with no official icon, and no Mojang or
Microsoft Minecraft file is used. Its icon is the game's own grass block in
isometric view, projected at every size from the two real 64x64 textures the
game uses (`sources/grass_top.png`, `sources/grass_side.png`, copied from
`resources/games/wincraft/hires/`). Those textures are ambientCG **Grass001**
and **Ground037** (https://ambientcg.com, CC0 1.0 Universal; licence text in
`LICENCE-ambientCG.txt`, provenance in `sources/SOURCES.md`). The top face
samples `grass_top`, the two side faces sample `grass_side` with the game's
block shading (256 / 224 / 160); the cube coordinates are the same as the
in-game block icons in `wincraft.c`. No pixel is painted by hand.

## Rights

The artwork is Microsoft's and keeps its original rights. It is included
because the person building this hobby system asked for the real shell icons,
not because this repository claims them. The catalogue, the selection, the
generator and the layout are part of this repository.

## Wallpaper

`docs/wallpaper.png` is the 2736x1536 blue "Bloom" picture used as the default
background. It is painted with a cover fit: both axes use the same scale, so
the picture is never stretched. Source file:
https://github.com/viridivn/windows11wallpapers (`Windows/img0.jpg`, 3840x2400).

`tools/assets/mkwallpaper.py` produces the kernel's copy - a 16:9 1280x720 RGB buffer,
because ring 0 has no PNG decoder. The 16:9 ratio is kept from the source, so
the desktop scales the picture once (by the screen) instead of cropping a 4:3
copy and then scaling it again.
