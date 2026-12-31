# DOOM icon source

`doom.ico` is the application icon of DOOM in WindClone. It is the DOOM
wordmark, downloaded from Wikimedia Commons:

| Item | Value |
| --- | --- |
| File | `File:Doom – Game's logo.svg` |
| URL | https://commons.wikimedia.org/wiki/File:Doom_%E2%80%93_Game%E2%80%99s_logo.svg |
| Original file | https://upload.wikimedia.org/wikipedia/commons/8/8c/Doom_%E2%80%93_Game%E2%80%99s_logo.svg |
| Authors | id Software ; Bethesda Softworks, LLC |
| Copyright status | Public domain (`PD-textlogo`): the logo consists only of simple geometric shapes and text and does not meet the threshold of originality |
| Trademark | The DOOM wordmark is a trademark of its owner; the public-domain copyright status does not grant trademark rights |
| Source date | 7 May 2016 (Wikimedia Commons upload) |

The committed `sources/doom_logo.svg` is the Commons SVG with one change: the
fill colour goes from the original black `#000000` to Doom red `#E03A3E` so the
wordmark stays readable on the dark taskbar and the light Start menu. The
drawing itself (the single path of the wordmark) is unchanged.

`doom_logo.png` is the 256x256 square PNG render of that SVG (the 1680x869
wordmark centred on a transparent square), and `doom.ico` carries the 16, 24,
32, 48, 64 and 256 px frames. `tools/assets/mkfreeicons.py` builds both from
the SVG: resvg renders each frame at its exact size, and the wide wordmark is
centred on the transparent square. No frame is a resample of another in the
SVG case, and no pixel is painted by hand.

The game data (`resources/games/freedoom1.wad`) still comes from the Freedoom
project (BSD 3-Clause modified); the previous Freedoom favicon is removed.
