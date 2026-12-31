# DOOM icon source

`doom.ico` and `doom.png` are the application icon of DOOM in WindClone. The
icon is the free **Chocolate Doom** icon, taken unchanged from the Chocolate
Doom icon repository:

| Item | Value |
| --- | --- |
| Repository | https://github.com/chocolate-doom/icon |
| Commit | `914d509208f005e1cca926e8b3aecb3a72fedeb9` (2022-06-16, Simon Howard, « Resize to 64x64, add to README. ») |
| File | `doom.svg` |
| URL | https://github.com/chocolate-doom/icon/blob/master/doom.svg |
| Artwork | Helena Peic Tukuljac (@Hella), posted to chocolate-doom/chocolate-doom#1020 (2019) |
| Repository maintainer | Simon Howard (@fragglet), Chocolate Doom project |
| License | GNU General Public License v2.0 (GPL-2.0), see `LICENSE-GPL-2.0.txt` (the repository's `COPYING`) |
| SHA-256 of `doom.svg` | `56f659f56184ab83ebfa2047438d16ed90ea893d37c45337f11d504e4eaa4eeb` |
| SHA-256 of `LICENSE-GPL-2.0.txt` | `8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643` |

The committed `sources/doom.svg` is the original SVG, unchanged: the Chocolate
Doom application icon, a square 64x64 drawing (a door-shaped « D » in Doom
orange, red, purple and blue). It is a real application icon, not a wordmark,
and it contains no id Software artwork.

The icon is distributed under GPL-2.0, the same license as the doomgeneric
engine in `vendor/doom/`. « DOOM » is a trademark of its owner; the artwork is
used only to identify the DOOM game that WindClone hosts, and WindClone is not
affiliated with or endorsed by id Software.

`doom.ico` carries the 16, 24, 32, 48, 64 and 256 px frames, and `doom.png` is
the 256x256 PNG. `tools/assets/mkfreeicons.py` builds both from the SVG: resvg
renders each frame at its exact size, so no frame is a resample of another in
the SVG case, and no pixel is painted by hand.

The game data (`resources/games/freedoom1.wad`) still comes from the Freedoom
project (BSD 3-Clause modified). The previous Wikimedia Commons DOOM wordmark
(`Doom – Game's logo.svg`, public domain `PD-textlogo`, files `doom_logo.svg`,
`doom_logo.png` and `LICENSE-PUBLIC-DOMAIN.txt`) is removed.
