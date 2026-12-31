# WinCraft icon sources

`wincraft.ico` is the application icon of WinCraft, the free voxel survival
game of WindClone. It shows a grass block in isometric view, built only from
the two 64x64 textures the game itself uses (`grass_top.png` and
`grass_side.png`), copied unchanged in `sources/`:

| File | WinCraft texture | Source material | Licence |
| --- | --- | --- | --- |
| `sources/grass_top.png` | `resources/games/wincraft/hires/grass_top.png` | ambientCG **Grass001** | CC0 1.0 Universal |
| `sources/grass_side.png` | `resources/games/wincraft/hires/grass_side.png` (Grass001 + Ground037) | ambientCG **Grass001** + **Ground037** | CC0 1.0 Universal |

The two textures are the committed 64x64 Lanczos resamples that
`tools/assets/mkwchires.py` builds from the ambientCG 1K colour maps
(https://ambientcg.com, CC0 1.0 Universal, licence text in
`LICENCE-ambientCG.txt`, provenance table in
`resources/games/wincraft/hires/SOURCES.txt`). No Mojang or Microsoft file is
used and nothing is painted by hand.

`tools/assets/mkfreeicons.py` projects the two real textures onto the three
visible faces of a cube (top bright, left side 224/256, right side 160/256,
the same shading as the in-game block icons) and writes one 16, 24, 32, 48, 64
and 256 px frame. Colours and pixels come from the CC0 textures; the cube is
an exact geometric projection of them, not a drawing.
