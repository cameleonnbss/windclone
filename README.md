<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/banner-light.svg">
  <img src="docs/banner-dark.svg" alt="WindClone — Unix/POSIX-style hobby operating system with a Windows 11-inspired desktop" width="1280">
</picture>

# WindClone

**A Unix/POSIX-style hobby operating system for x86_64 with a Windows 11-inspired desktop and Windows applications on top.**

[![Build](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![Distro](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/distro.yml)
[![Jeux](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/jeux.yml)
[![Release](https://github.com/cameleonnbss/windclone/actions/workflows/release.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/release.yml)
[![Release version](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-0d1117?style=flat-square&labelColor=b91c1c)](LICENSE)

[![C](https://img.shields.io/badge/C-kernel%20%26%20userland-b91c1c?style=flat-square&labelColor=0d1117&logo=c&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![C++](https://img.shields.io/badge/C%2B%2B-explorer%20%26%20kernel%20components-b91c1c?style=flat-square&labelColor=0d1117&logo=cplusplus&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![Rust](https://img.shields.io/badge/Rust-text%20%26%20CSS%20rules-b91c1c?style=flat-square&labelColor=0d1117&logo=rust&logoColor=white)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![Assembly](https://img.shields.io/badge/x86__64-assembly-b91c1c?style=flat-square&labelColor=0d1117)](https://github.com/cameleonnbss/windclone/tree/main/src)
[![HTML/CSS/JS](https://img.shields.io/badge/HTML%2FCSS%2FJS-Gumbo%20%C2%B7%20libcss%20%C2%B7%20Duktape-b91c1c?style=flat-square&labelColor=0d1117&logo=html5&logoColor=white)](docs/browser/BROWSER.md)
[![Java](https://img.shields.io/badge/Java-JVM%20%26%20JARs-c9a227?style=flat-square&labelColor=0d1117&logo=openjdk&logoColor=white)](https://github.com/cameleonnbss/windclone/blob/main/src/user/jvm.cpp)
[![Python / MicroPython](https://img.shields.io/badge/Python%20%2F%20MicroPython-tools%20%26%20runtime-c9a227?style=flat-square&labelColor=0d1117&logo=python&logoColor=white)](#tests)

**English** · [Français](README.fr.md)

</div>

---

WindClone is an operating system written for x86_64 computers. It boots from
one hybrid BIOS/UEFI ISO into a graphical desktop, and it runs both its own
ELF64 programs and real Windows PE32+ `.exe` programs. The project is built
on a freestanding kernel with a Unix/POSIX base (filesystem tree, `/proc`,
POSIX shell, base tools, package manager) and a Windows 11-style user
interface and application set on top of it.

The kernel, memory manager, scheduler, filesystem layer, network stack,
graphics stack, browser engine, games and applications are part of this
repository. No Microsoft source code is included. WindClone is a **beta**:
version **0.1.781** is the current version. It is usable for exploring the
system, running the built-in applications, the browser, the games and the
Unix tools, but it is not a daily-driver replacement for Windows or Linux.

> [!NOTE]
> The ISO boots live and keeps user files in RAM when no data disk is attached.
> The default local account is `user`. Screenshots in this README were taken
> from the current **0.1.781** build in QEMU with real PS/2 mouse and keyboard
> input.

## What it is

WindClone combines two worlds in one system:

- **Unix/POSIX underneath.** A standard root tree (`/bin`, `/etc`, `/proc`,
  `/sys`, `/home`, `/tmp` and others), a POSIX shell `/bin/sh`, base tools
  (`ls`, `cat`, `grep`, `sed`, `awk`, `tar`, `gzip`, `vi`, `less`, `top`,
  `df`, `du`, `chmod`, `chown`, `ln` and more), users and groups, `apt` with
  `.wcpkg` packages, and one freestanding Rust kernel module for shared text,
  JSON and CSS rules.
- **Windows 11-style desktop and apps.** Desktop, Start menu, taskbar,
  window manager with Snap and virtual desktops, Explorer, Settings, Notepad,
  Paint, WordPad, Calculator, Task Manager, Photos, Media Player, Snipping
  Tool, Registry Editor, Terminal (cmd, PowerShell and POSIX `sh`), browser,
  WinCraft, DOOM, Tetris, Solitaire, and a PE32+ loader with a minimal Win32
  layer to run real Windows `.exe` programs.

The base is not a Linux kernel and not a Windows subsystem: WindClone has its
own ring-3 processes, ELF64 loader, PE32+ loader, system-call boundary and
drivers.

## What works today

| Area | State in 0.1.781 |
|---|---|
| Boot | Hybrid BIOS and UEFI ISO built with Limine. Booted in QEMU on BIOS and UEFI, and tested on disk images. |
| Kernel | Freestanding C11 kernel with assembly entry points, C++17 components, a Rust module, paging, heap, interrupts, PIT/RTC, ring-3 scheduler and process reaping. |
| Desktop | Composed framebuffer, Bloom wallpaper, real Windows-style icons, taskbar, notification area, quick settings, calendar, rounded windows, shadows, Aero Snap, Task View, virtual desktops, `Win+Z` layouts, context menus, light and dark themes with persisted settings. |
| Start menu and taskbar | Pinned apps, live search, full `/bin` list, pinning and unpinning, jumplists, running indicators, tray and clock. |
| Explorer | Navigation pane, address bar, copy/cut/paste, rename, delete, new folder, drag and drop, file search, Properties (Général, Détails, Sécurité), view modes, sorting, Recycle Bin restore and empty. |
| Applications | Settings, Notepad, Paint, WordPad, Calculator (standard, scientific, graphs), Task Manager (processes, performance, startup), Photos, Media Player, Camera, Recorder, Weather, Calendar, Clock, To Do, Contacts, Phone, Snipping Tool, Sticky Notes, Registry Editor, Control Panel, Device Manager, PDF viewer, installer. |
| Terminal | `cmd` family (batch, redirections, pipes, `if`, `for`, `xcopy`, `robocopy`, `tasklist`, `taskkill`), PowerShell mode (`Get-ChildItem`, `Get-Process`, `Get-Content`, `Where-Object`, `Sort-Object`, `Select-Object`, `Measure-Object`, `Stop-Process`, pipelines), and POSIX `sh` with `/bin` tools. Tabs and profiles with `wt`. |
| Unix base | `/proc` and `/sys`, `/etc/passwd` and groups, `useradd`, `passwd`, `su`, `sudo`, `cron`/`at`, `apt`, POSIX shell, base utilities and an ELF64 userland. See [docs/system/UNIX.md](docs/system/UNIX.md). |
| Windows `.exe` | PE32+ ring-3 loader with relocations, TLS/TEB/PEB, imports, real `WIN32.DLL` (`kernel32`, `user32`, `gdi32`), `LoadLibraryA`, `GetProcAddress`, threads and `CRITICAL_SECTION`. Runs examples, freeware tools and games. See [docs/system/WIN32.md](docs/system/WIN32.md). |
| Browser | Real HTTP/HTTPS with BearSSL and embedded root CAs, gzip/deflate, Gumbo HTML5 parsing, libcss cascade, Duktape JavaScript, DOM, forms and cookies, tabs, favorites, history, downloads, find in page, zoom, session restore, Edge-style error pages, AVIF/WebP/PNG/JPEG/SVG images. See [docs/browser/BROWSER.md](docs/browser/BROWSER.md). |
| Games | WinCraft (3D voxel survival, crafting, mobs, saves), DOOM (doomgeneric with Freedoom), Tetris, Solitaire, Snake and other `.exe` games. See [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) and [docs/games/DOOM.md](docs/games/DOOM.md). |
| Packages | `.wcpkg` v1 format, `winget` on the Windows side and `apt` on the Unix side, local repositories and install/remove/list/search. See [docs/packages/WCPKG.md](docs/packages/WCPKG.md). |
| Installer and update | Disk installer (ATA/AHCI, persistent data partition), unattended install, USB image, update check and SHA-256 package, `wc-fsck.py` repair/resize, recovery console and safe mode. |
| Accounts and security | Sign-in screen with several local accounts, optional passwords, per-account files, `Ctrl+Alt+Suppr` security screen, session lock and switch user. |

### Built-in applications

| Application | What it does |
|---|---|
| **Explorer** | File browsing, clipboard, drag and drop, new folder, search, Properties, Recycle Bin, address bar and view modes. |
| **Settings** | Personalization (wallpaper, accent colour, icon size, effects, light/dark theme), display, time and language, sound, network, accounts, applications, accessibility, privacy, security, update and About. |
| **Notepad** | Text editing, Save As, encodings, fonts, zoom and undo/redo. |
| **Paint** | Drawing canvas with shapes, fill, colours, image open/save and Save As. |
| **WordPad** | Rich text editing with formatting, lists, tables, images and page setup. |
| **Task Manager** | Processes, performances and startup tabs with live CPU and memory graphs. |
| **Terminal** | cmd, PowerShell and POSIX shell in tabs, with profiles. |
| **Browser** | HTTPS browsing, tabs, favorites, downloads, find, zoom, cookies, images and JavaScript pages. |
| **WinCraft** | 3D voxel survival game with world generation, biomes, caves, ores, crafting, chests, furnaces, mobs and saves. |
| **DOOM** | Freedoom episode 1 in the doomgeneric engine, with music and sound. |

## Screenshots

All captures are real QEMU framebuffer captures of the **0.1.781** build,
driven through PS/2 mouse and keyboard input. The capture script is
[`tools/shots/readme-shots.py`](tools/shots/readme-shots.py), and each file is
described in [docs/screenshots/README.md](docs/screenshots/README.md).

| | |
|---|---|
| ![WindClone desktop with Windows 11-style wallpaper, icons and taskbar](docs/screenshots/desktop-0.1.781.png) | ![Start menu with pinned applications](docs/screenshots/start-menu-0.1.781.png) |
| **Desktop** — 0.1.781, default `user` account. | **Start menu** — pinned apps, search and power controls. |
| ![File Explorer open on the user folders](docs/screenshots/explorer-0.1.781.png) | ![Settings Personalization page](docs/screenshots/settings-0.1.781.png) |
| **Explorer** — navigation pane, address bar and file list. | **Settings** — Personalization page. |
| ![Windows Terminal with the PowerShell profile](docs/screenshots/powershell-0.1.781.png) | ![Browser showing the WindClone GitHub repository](docs/screenshots/browser-github-0.1.781.png) |
| **Terminal** — PowerShell profile running `Write-Output` and `Get-Process`. | **Browser** — `github.com/cameleonnbss/windclone` over HTTPS. |
| ![Browser showing the French Wikipedia Windows 11 article](docs/screenshots/browser-wikipedia-0.1.781.png) | ![WinCraft in a Solo world](docs/screenshots/wincraft-0.1.781.png) |
| **Browser** — `fr.wikipedia.org/wiki/Windows_11` over HTTPS. | **WinCraft** — Solo world with HUD, hotbar and hearts. |
| ![DOOM in E1M1 with the Freedoom IWAD](docs/screenshots/doom-0.1.781.png) | |
| **DOOM** — E1M1 in game, pistol and status bar. | |

## Build and run

### Requirements

- Linux or WSL. CI uses Ubuntu 24.04.
- `gcc`, `g++`, `make`, `nasm`, `rustc` (with the `x86_64-unknown-none` target),
  `xorriso`, `curl`, `mingw-w64` (`x86_64-w64-mingw32-gcc`, `ld`, `dlltool`,
  `windres`).
- `qemu-system-x86` and OVMF for local tests and captures.
- Python 3 and Pillow for the optional scripts.

On Ubuntu:

```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm rustc xorriso qemu-system-x86 ovmf \
  gcc-mingw-w64-x86-64-win32 binutils-mingw-w64-x86-64 python3-pil curl
rustup target add x86_64-unknown-none
```

### Build the ISO

```bash
git clone https://github.com/cameleonnbss/windclone.git
cd windclone
git checkout main
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

The build produces `windclone-0.1.781.iso` and keeps `windclone.iso` as a
symlink for scripts. It is a hybrid image that boots from CD or USB on BIOS
and UEFI machines. `make verify-iso` checks the ISO name, menu and boot on
BIOS and UEFI; `build/iso-manifest.txt` lists every file with its SHA-256.
The installer payload (`boot/install.img`), the `Installer WindClone` entry,
safe mode, unattended install and recovery console are documented in
[docs/system/ISO.md](docs/system/ISO.md).

### Run in QEMU

```bash
make run
```

Or start QEMU directly with the ISO:

```bash
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512
```

The browser captures need more memory for large pages; the README capture
script uses `-m 1536`.

### Try the installer

```bash
qemu-img create -f raw /tmp/windclone-disk.img 64M
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512 \
  -drive file=/tmp/windclone-disk.img,format=raw,if=ide
```

### Write the ISO to a USB stick

> This erases the target device. Check the device name twice.

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

`make usb` builds a bootable USB disk image.

## Tests

The repository keeps host unit tests and QEMU integration scenarios. The
commands below are the ones used by CI and by the README capture workflow.

```bash
# Host tests: C++ core, Rust module, Python interpreter, Win32 DLL examples
make test-cxx test-rust test-python test-pe

# Icon audit: every icon id exists, has pixels at every size, and is used
python3 tools/ci/check-icons.py

# ISO and boot checks (BIOS + UEFI)
make verify-iso
./tools/tests/local-test.sh

# WinCraft end-to-end harness in QEMU (real PS/2 input)
python3 tools/tests/wincraft-test.py windclone.iso

# DOOM end-to-end harness in QEMU (Freedoom IWAD, E1M1, sound)
python3 tools/tests/doom-test.py windclone.iso

# README screenshots for the current version
python3 tools/shots/readme-shots.py all windclone.iso
```

The scripts read the kernel serial log, so the checks describe behaviour and
not only pixels. CI runs these suites in `.github/workflows/build.yml`,
`.github/workflows/distro.yml` and `.github/workflows/jeux.yml`.

## Use

- Click an icon or a taskbar button to open or focus a window.
- Right-click the desktop or a file for the context menu. `Win+D` shows the
  desktop, `Win+R` opens Run, `Alt+Tab` switches windows, `Alt+F4` closes the
  focused window, `Win+Tab` opens Task View and `Win+Arrow` snaps a window.
- At the sign-in screen choose an account and type the optional password.
  `Win+L` locks the session; `Ctrl+Alt+Suppr` opens the security screen.
- In the terminal, `wt -p powershell --new` opens a PowerShell tab;
  `powershell` switches the current prompt; type `sh` or `sh -c "..."` for the
  POSIX shell. `help` lists the cmd commands.
- In the browser, `Ctrl+L` focuses the address bar, `Ctrl+T` opens a tab,
  `Ctrl+W` closes it, `Ctrl+F` finds text and `Ctrl+Plus`/`Ctrl+Minus`/`Ctrl+0`
  zoom the page.
- Games: open WinCraft or DOOM from the desktop icons or the Start menu; DOOM
  and the other `.exe` games run through the Win32 compatibility layer.
- Packages: `winget list`, `winget install <name>` in cmd/PowerShell; `apt list`
  and `apt install <name>` in the Unix shell.

## Project status

**Beta.** Version **0.1.781** is the current version. The system boots, runs
ELF64 and PE32+ programs, provides a graphical desktop with a real browser,
games, a Unix/POSIX base and a disk installer. It is not ready to replace
Windows or Linux as a daily system. Interfaces, storage and compatibility may
change before 1.0.

### Workstreams

| Workstream | State | Details |
|---|---|---|
| Unix/POSIX base | Done, extended | POSIX shell, base tools, `/proc`, `/sys`, users and groups, `cron`/`at`, `apt`, ELF64 userland. |
| Kernel and drivers | Done, active | Freestanding C/C++/Rust/assembly kernel, ring-3 scheduler, VFS/tmpfs, networking, storage, input, sound and framebuffer. |
| Windows 11 desktop | Done, active polish | Compositor, Start menu, taskbar, window manager, Explorer, Settings, themes, accounts and security screen. |
| Built-in applications | Done, active | Notepad, Paint, WordPad, Calculator, Task Manager, Photos, Media Player, Snipping Tool, Registry Editor, Terminal. |
| Browser | Active | HTTPS/TLS, Gumbo/libcss/Duktape, AVIF/WebP images, tabs, favorites, downloads and session restore. Complex web apps remain limited. |
| Win32 PE32+ compatibility | Active, subset | PE loader, `WIN32.DLL`, DLL loading, threads and SEH; the API subset is not a complete Windows API. |
| Games | Done, active | WinCraft, DOOM, Tetris, Solitaire, Snake and freeware `.exe` games. |
| Packages | Done | `.wcpkg` v1 format, `apt` and `winget`. |
| Installer, update and recovery | Done | Disk install, persistent partition, update package, fsck, USB image, unattended install and recovery console. |
| Real hardware | Limited | QEMU is the tested target; real hardware support is narrow. |
| Stable 1.0 | Not started | The project is in beta (0.1.x); no date is promised. |

### Limits

- **Hardware:** the tested target is QEMU with PS/2 input, e1000 networking,
  SB16 audio and a linear framebuffer. Real hardware support is still narrow.
- **Graphics:** the compositor uses the CPU and a linear framebuffer; there is
  no GPU acceleration or 3D driver.
- **Windows compatibility:** the PE32+ loader and `WIN32.DLL` cover the API
  subset used by the examples, tools and games in this repository. It is not a
  complete Windows API and does not run arbitrary Windows software.
- **Browser:** the engine loads real HTTPS sites, runs JavaScript and renders
  CSS layout, but it is not Chromium or Firefox and complex web applications
  can fail.
- **Storage:** the installer writes the system image and creates a persistent
  data partition. There is no arbitrary partition editor. A live boot keeps
  user files in RAM.
- **PowerShell:** a text-based subset of cmdlets and pipelines, not the .NET
  object model.
- **Microsoft assets:** the Windows name, icons and wallpaper are visual
  references in a non-commercial hobby project. Their rights remain with
  Microsoft and their authors. See [Credits and licences](docs/CREDITS.md).

If a feature is not listed above, assume it is not implemented yet.

## Activity

![Commit activity per month](docs/activity-commits.svg)

![Languages in the source tree](docs/activity-languages.svg)

These graphs are generated from the repository itself with
`python3 tools/ci/readme-stats.py`: commit counts come from `git log`, and the
language shares come from the tracked source files (captures, docs, vendor and
binary resources are excluded).

## Repositories

| Repository | Role | Links |
|---|---|---|
| [cameleonnbss/windclone](https://github.com/cameleonnbss/windclone) | Source code, kernel, userland, applications, games, documentation, screenshots and CI workflows. | `main` branch · [Releases](https://github.com/cameleonnbss/windclone/releases) · [Issues](https://github.com/cameleonnbss/windclone/issues) · [Actions](https://github.com/cameleonnbss/windclone/actions) |

Vendored third-party components live inside the same repository under
`vendor/` and `resources/`; they are listed with their licences in
[docs/CREDITS.md](docs/CREDITS.md).

## Documentation

| Document | Contents |
|---|---|
| [docs/CREDITS.md](docs/CREDITS.md) | Authors, third-party code, assets and licences. |
| [docs/games/WINCRAFT.md](docs/games/WINCRAFT.md) | WinCraft architecture, world generation, rendering, crafting and saves. |
| [docs/games/DOOM.md](docs/games/DOOM.md) | DOOM engine, Freedoom IWAD, sound, music and controls. |
| [docs/browser/BROWSER.md](docs/browser/BROWSER.md) | Browser engine, HTML/CSS/JS pipeline, network and limits. |
| [docs/system/UNIX.md](docs/system/UNIX.md) | Unix/POSIX base, shells, root tree, `/proc`, `/sys` and tools. |
| [docs/system/WIN32.md](docs/system/WIN32.md) | PE32+ loader and Win32 compatibility layer. |
| [docs/packages/WCPKG.md](docs/packages/WCPKG.md) | `.wcpkg` format, `apt` and `winget`. |

## Contributing

Contributions are welcome, especially bug reports with a reproduction path and
small focused patches. Read [docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md)
before you start.

- Keep the kernel freestanding: no libc, no SSE in kernel code.
- Add or update a test for behaviour that can regress.
- Run the tests above before opening a pull request.
- Do not add Microsoft binaries or copied proprietary code.
- Keep third-party assets and their notices explicit.

## Credits and licence

The original WindClone code is licensed under [MIT](LICENSE). Third-party
components, assets, fonts, icons, freeware and their licences are listed in
[docs/CREDITS.md](docs/CREDITS.md) and [CONTRIBUTORS.md](CONTRIBUTORS.md).
The Limine bootloader keeps its own licence.

WindClone is not affiliated with, endorsed by or supported by Microsoft.
