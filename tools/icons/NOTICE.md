# Icon and wallpaper sources

## Icons

The ICO files under this directory are selected from
https://github.com/HaydenReeve/WindowsIcons (521 Windows icons).

The catalogue and the selection are ours. The artwork is Microsoft's and keeps
its original rights; it is included because the person building this hobby
system asked for the real shell icons, not because this repository claims them.
`tools/mkicons.py` converts the selected files to the kernel's ARGB arrays.
The generated `src/kernel/icons_data.c` is a derived copy of the same pixels.

Files: 36, for This PC, Explorer, Settings, Recycle Bin (empty and full),
Terminal, Calculator, Notepad, Edge, Photos, Task Manager, Store, folders
(Documents, Downloads, Pictures, Music, Videos, Desktop, Network, Zip),
files (text, document, image, audio, video, executable, generic), search, user,
volume, battery and the Explorer toolbar.

## Wallpaper

`docs/wallpaper.png` is the Windows 11 "Bloom" artwork, resized to 2736×1536
and saved as the default background. Source file:
https://github.com/viridivn/windows11wallpapers (`Windows/img0.jpg`, 3840×2400).
The artwork is Microsoft's. It is used as a visual reference in a non-commercial
hobby project and is not covered by the MIT licence.

`tools/mkwallpaper.py` produces the 1024×768 cover-cropped copy in
`src/kernel/wallpaper_data.c`. The 16:9 repository image is never stretched;
the 4:3 kernel copy is centre-cropped, and the desktop scales it with its own
cover logic.
