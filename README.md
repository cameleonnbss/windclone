<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/banner-light.svg">
  <img src="docs/banner-light.svg" alt="WindClone — Unix/POSIX inside. Windows 11 outside." width="1280">
</picture>

**Unix/POSIX inside. Windows 11 outside.**

[![Build](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![ISO / Distro](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml)
[![Games](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml)
[![Release](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0b2545&color=0078d4)](https://github.com/cameleonnbss/windclone/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-0078d4?style=flat-square&labelColor=0b2545)](LICENSE)

[![C / C++ / Rust / assembly](https://img.shields.io/badge/C%20%2F%20C%2B%2B%20%2F%20Rust%20%2F%20asm-kernel%20%26%20apps-0078d4?style=flat-square&labelColor=0b2545)](src)
[![HTML/CSS/JS](https://img.shields.io/badge/HTML%20%2F%20CSS%20%2F%20JS-browser%20engine-0078d4?style=flat-square&labelColor=0b2545)](docs/browser/BROWSER.md)
[![Java / Python / MicroPython](https://img.shields.io/badge/Java%20%C2%B7%20Python%20%C2%B7%20MicroPython-runtimes%20%26%20tools-0078d4?style=flat-square&labelColor=0b2545)](src/user)

**English** · [Français](README.fr.md)

</div>

<!-- readme:version:start -->
**Beta 0.1.809** · build 30 December 2026 · [Download the latest ISO](https://github.com/cameleonnbss/windclone/releases/latest)
<!-- readme:version:end -->

WindClone is an x86_64 operating system that boots from one hybrid BIOS/UEFI ISO
into a Windows 11-style desktop. It runs its own ELF64 programs and real Windows
PE32+ `.exe` programs. The desktop, the Unix/POSIX tools underneath, the browser,
the games and the drivers are all written for this repository. No Microsoft
source code is included.

It is an advanced beta: the desktop is usable with a mouse, the browser loads
real HTTPS sites, WinCraft and DOOM run in game, and the latest ISO is published
on the Releases page. It is not yet a daily replacement for Windows or Linux.

## What works

| Area | State in 0.1.809 |
|---|---|
| **Windows 11 desktop** | Mouse-driven desktop, Start menu, taskbar, window snapping, Task View, virtual desktops, Explorer, Settings, context menus, file Properties, Recycle Bin, light and dark themes. |
| **Unix/POSIX base** | `/proc`, `/sys`, POSIX `sh`, base tools (`ls`, `grep`, `sed`, `awk`, `tar`, `vi`, `df`, `du` and more), users and groups, `cron`/`at`, `apt` with `.wcpkg` packages, ELF64 userland. |
| **Browser** | HTTPS with BearSSL, Gumbo HTML5, libcss, Duktape JavaScript, tabs, favorites, downloads, find, zoom, session restore, AVIF/WebP images. GitHub and Wikipedia load over HTTPS. |
| **Windows `.exe`** | Ring-3 PE32+ loader and `WIN32.DLL` (`kernel32`, `user32`, `gdi32`), DLL loading, threads, SEH. Runs free Windows programs such as TinyNotebook, TinyCalc, Shiyin and freeware games. |
| **Games** | WinCraft (seeded infinite voxel world, trees, water, mobs, crafting, saves), DOOM (doomgeneric with Freedoom, mouse menus, quick save F6/F9), Tetris, Solitaire, Snake. |
| **Terminal** | cmd/batch, a PowerShell subset and POSIX `sh`, in tabs with profiles. |
| **Packages** | `.wcpkg` v1 format, `apt` on the Unix side, `winget` on the Windows side. |
| **Installer and update** | Disk installer with a persistent data partition, USB image, update package, `wc-fsck.py` repair, recovery console, safe mode. |

## Screenshots

Real QEMU captures of the **0.1.809** build, 1024×768, with PS/2 mouse and
keyboard input. The script is
[`tools/shots/readme-shots.py`](tools/shots/readme-shots.py); every file is
described in [docs/screenshots/README.md](docs/screenshots/README.md).

<!-- readme:captures:start -->
<table>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/desktop-0.1.809.png" alt="WindClone desktop" width="100%"><br><b>Desktop</b> — Windows 11-style wallpaper, icons and taskbar.</td>
<td width="50%" valign="top"><img src="docs/screenshots/start-menu-0.1.809.png" alt="Start menu" width="100%"><br><b>Start menu</b> — pinned apps, search and power controls.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/explorer-0.1.809.png" alt="File Explorer" width="100%"><br><b>Explorer</b> — navigation pane, ribbon, address bar and files.</td>
<td width="50%" valign="top"><img src="docs/screenshots/browser-github-0.1.809.png" alt="Browser on GitHub" width="100%"><br><b>Browser</b> — <code>github.com/cameleonnbss/windclone</code> over HTTPS.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/browser-wikipedia-0.1.809.png" alt="Browser on Wikipedia" width="100%"><br><b>Browser</b> — the French Wikipedia article on Windows 11.</td>
<td width="50%" valign="top"><img src="docs/screenshots/wincraft-0.1.809.png" alt="WinCraft" width="100%"><br><b>WinCraft</b> — survival world with trees, water, a mob and the hotbar.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/doom-0.1.809.png" alt="DOOM" width="100%"><br><b>DOOM</b> — E1M1 with the Freedoom IWAD, pistol and status bar.</td>
<td width="50%" valign="top"><img src="docs/screenshots/win32-exe-0.1.809.png" alt="TinyNotebook.exe" width="100%"><br><b>Windows <code>.exe</code></b> — TinyNotebook, a real Win32 window, running over the terminal.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/screenshots/unix-terminal-0.1.809.png" alt="Unix shell" width="100%"><br><b>Unix terminal</b> — POSIX <code>sh</code>: <code>uname</code>, <code>/etc/os-release</code>, root tree, <code>id</code> and <code>df -h</code>.</td>
<td width="50%%" valign="top"></td>
</tr>
</table>
<!-- readme:captures:end -->

## Beta status

| Ready now | Still limited |
|---|---|
| Windows 11-style desktop with real mouse input, Start, taskbar, Explorer and Settings. | Real hardware: QEMU with PS/2 input, e1000 network, SB16 audio and a linear framebuffer is the tested target. |
| Unix/POSIX base: shell, core tools, `/proc`, `/sys`, accounts, packages, ELF64 programs. | Graphics use the CPU and a linear framebuffer; there is no GPU acceleration or 3D driver. |
| Browser that loads real HTTPS sites, runs JavaScript and renders CSS. | The browser is not Chromium or Firefox; complex web applications can fail. |
| WinCraft, DOOM and other games in QEMU. | Windows compatibility covers the Win32 API subset used by the programs here; it does not run arbitrary Windows software. |
| Real Windows `.exe` programs through the PE32+ loader and `WIN32.DLL`. | PowerShell is a text subset of cmdlets and pipelines, not the .NET object model. |
| Hybrid BIOS/UEFI ISO, installer, persistent disk, update package and recovery. | No general partition editor; a live boot keeps user files in RAM. |
| Latest public ISO: [v0.1.807](https://github.com/cameleonnbss/windclone/releases/latest). | Version 1.0 is not scheduled. Interfaces and compatibility can still change. |

## Run it

Download the latest ISO from [Releases](https://github.com/cameleonnbss/windclone/releases/latest)
and boot it in QEMU:

```bash
qemu-system-x86_64 -cdrom windclone-0.1.807.iso -boot d -m 1536
```

Use `-m 1536` (or more) for large pages in the browser. The default local
account is `user`; the live ISO keeps files in RAM until a data disk is
attached. `make run` starts the local build with `-m 512`.

Want to install it on a disk? See [docs/system/ISO.md](docs/system/ISO.md) for
the installer, unattended install, USB image and recovery console.

## Build from source

Linux or WSL with `gcc`, `g++`, `make`, `nasm`, `rustc` (with the
`x86_64-unknown-none` target), `xorriso`, `mingw-w64` and `qemu-system-x86`.
On Ubuntu 24.04:

```bash
sudo apt-get install -y build-essential nasm rustc xorriso qemu-system-x86 ovmf \
  gcc-mingw-w64-x86-64-win32 binutils-mingw-w64-x86-64 python3-pil curl
rustup target add x86_64-unknown-none

git clone https://github.com/cameleonnbss/windclone.git
cd windclone
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

The build produces `windclone-0.1.809.iso` and keeps `windclone.iso` as a
symlink. `make verify-iso` checks the ISO and its BIOS and UEFI boot paths.

To write the ISO to a USB stick (**this erases the target device**):

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

## Tests

```bash
# Host tests: C++ core, Rust module, Python runtime, Win32 DLL examples
make test-cxx test-rust test-python test-pe

# Icon audit
python3 tools/ci/check-icons.py

# ISO and BIOS/UEFI boot checks
make verify-iso

# QEMU harnesses driven by real PS/2 input
python3 tools/tests/wincraft-test.py windclone.iso
python3 tools/tests/doom-test.py windclone.iso
python3 tools/tests/gui-test.py windclone.iso
```

CI runs these suites in `.github/workflows/build.yml`,
`.github/workflows/distro.yml` and `.github/workflows/jeux.yml`.

## Update the README

```bash
make readme-captures
```

This target builds `windclone.iso` when needed, takes the nine captures in QEMU
(sessions `a` to `e` in `tools/shots/readme-shots.py`), then runs
`tools/ci/update-readme.py`:

- it reads `WC_VERSION` from `src/kernel/include/version.h`;
- it writes the version and build date into `README.md` and `README.fr.md`;
- it rebuilds the capture tables and `docs/screenshots/README.md`, and removes
  the previous version's README captures;
- it regenerates the banners, the social preview and the activity graphs.

New files are named `<shot>-<version>.png`. To refresh only the artwork or the
graphs, run `python3 tools/ci/readme-assets.py` or
`python3 tools/ci/readme-stats.py`. The procedure is also recorded in
[docs/dev/COORDINATION.md](docs/dev/COORDINATION.md).

## Documentation

| Document | Contents |
|---|---|
| [docs/CREDITS.md](docs/CREDITS.md) | Authors, third-party code, assets, fonts and licences. |
| [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) | WinCraft world generation, rendering, crafting, mobs and saves. |
| [docs/games/DOOM.md](docs/games/DOOM.md) | DOOM engine, Freedoom IWAD, sound and controls. |
| [docs/browser/BROWSER.md](docs/browser/BROWSER.md) | Browser engine, HTML/CSS/JS pipeline, network and limits. |
| [docs/system/UNIX.md](docs/system/UNIX.md) | Unix/POSIX base, shells, root tree, `/proc`, `/sys` and tools. |
| [docs/system/WIN32.md](docs/system/WIN32.md) | PE32+ loader and Win32 compatibility layer. |
| [docs/system/ISO.md](docs/system/ISO.md) | ISO layout, installer, update, recovery and USB image. |
| [docs/packages/WCPKG.md](docs/packages/WCPKG.md) | `.wcpkg` format, `apt` and `winget`. |
| [docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md) | How to contribute and run the tests. |

## Activity

![Commit activity per month](docs/activity-commits.svg)

![Languages in the source tree](docs/activity-languages.svg)

Generated from the repository with `python3 tools/ci/readme-stats.py`.

## Credits and licence

The original WindClone code is licensed under [MIT](LICENSE). Third-party
components, assets, fonts and licences are listed in
[docs/CREDITS.md](docs/CREDITS.md) and [CONTRIBUTORS.md](CONTRIBUTORS.md).
The Windows 11 logo, Windows name, icons and wallpaper are visual references
or trademarked assets of Microsoft; WindClone is not affiliated with, endorsed
by or supported by Microsoft.

The README uses Crimson Text and Selawik (both SIL OFL 1.1), from
`resources/fonts/`.
