# Screenshots

All PNG files named `*-<version>.png` are real QEMU framebuffer captures of the
WindClone ISO built from the `main` branch at that version. They are driven with
real PS/2 mouse and keyboard input through
[`tools/shots/readme-shots.py`](../../tools/shots/readme-shots.py), the same
monitor/QMP path as `tools/qemu/qemu-desktop.py`. They are not mock-ups.

## README set — version 0.1.781

Built from commit `a45474bd` (source version `0.1.781`) and captured with
`python3 tools/shots/readme-shots.py all`. Screen size is 1024×768, default
account `user`, local date 29/12/2026.

| File | What it shows |
|---|---|
| `desktop-0.1.781.png` | Windows 11-style desktop: Bloom wallpaper, desktop icons (This PC, Documents, Settings, Browser, Recycle Bin, Installer WindClone, apps and games) and the taskbar. |
| `start-menu-0.1.781.png` | Start menu open on the pinned apps grid, with search, user and power controls. |
| `explorer-0.1.781.png` | File Explorer open on the user folders, with the navigation pane, address bar, ribbons and file list. |
| `settings-0.1.781.png` | Settings, Personalization page: wallpaper, accent colour, icon size, effects, light/dark theme, interface size and additional images. |
| `powershell-0.1.781.png` | Windows Terminal with a second tab in the PowerShell profile: `Write-Output "WindClone PowerShell"` and `Get-Process` output. |
| `browser-github-0.1.781.png` | Browser showing `https://github.com/cameleonnbss/windclone` over HTTPS with a verified certificate (TLS 1.2, 15 roots). |
| `browser-wikipedia-0.1.781.png` | Browser showing `https://fr.wikipedia.org/wiki/Windows_11` over HTTPS, scrolled into the table of contents and article header. |
| `wincraft-0.1.781.png` | WinCraft in a Solo world: 3D terrain, crosshair, hotbar, hearts, hunger and XP bar. |
| `doom-0.1.781.png` | DOOM (doomgeneric with the Freedoom IWAD) in E1M1: first-person view, pistol and status bar (health, ammo, armor). |

The capture script needs a built ISO (`make`) and QEMU:

```bash
python3 tools/shots/readme-shots.py all
```

Choose one session with `a` (desktop, Start menu, Explorer, Settings,
PowerShell), `b` (browser), `c` (WinCraft) or `d` (DOOM).

## Older captures

The other PNG files in this folder are historical captures from earlier beta
sets (games, icons, notification area, Unix tools, browser pages, installer and
so on). They are kept for reference and are not used by the current README.
