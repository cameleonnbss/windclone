# Icon and wallpaper sources

## Icons: the Windows ICO pack

`resources/icons/windows/` holds 42 ICO files selected from the 521-icon pack at
https://github.com/HaydenReeve/WindowsIcons, which is the catalogue this
project was given. Each file is committed unchanged, with every frame it
shipped with (16, 24, 32, 48 and 256 px where the artist drew them). The
shell's icons for files, folders, drives, the Recycle Bin, This PC, the
programs and the status badges all come from these files.

`tools/assets/mkicons.py` converts them into the kernel's ARGB arrays at 16, 24, 32,
48 and 64 px, using the ICO's own frame whenever it exists at that size, so a
16 px icon is Windows' 16 px art and not a resample of the 256 px one.
`ICONS.md` lists every icon with its file and the places it is drawn.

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
Every icon is credited in `CREDITS.md`, `ICONS.md` and `docs/ICONES.md`.

### Freedoom - DOOM icon (`resources/icons/free/freedoom/`)

`doom.ico` (drawn by `WC_ICON_DOOM_APP`) is the Freedoom marine face, taken
from the official Freedoom website favicon:
https://github.com/freedoom/freedoom.github.io (`favicon.png`, commit
19366ab56fdb2b7aafe16f9886078d1a0a180eff). It is original Freedoom artwork
(copyright 2001-2027 the Freedoom project contributors), released under the
modified 3-clause BSD licence; `COPYING.md` from the Freedoom repository is
copied in the folder. No id Software resource or artwork is used.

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
