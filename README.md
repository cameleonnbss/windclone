<div align="center">

<img src="docs/screenshots/desktop.png" width="760" alt="WindClone desktop with the Bloom wallpaper, Windows icons and taskbar">

# WindClone

**A Windows 11-inspired desktop operating system for x86_64, written from scratch in C and assembly.**

[![Status: Beta](https://img.shields.io/badge/status-beta%20%C2%B7%200.1.422-b91c1c?style=flat-square&labelColor=0d1117)](#project-status)
[![Build](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![Release](https://img.shields.io/github/v/release/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/releases)
[![Last commit](https://img.shields.io/github/last-commit/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=b91c1c)](https://github.com/cameleonnbss/windclone/commits/main)
[![Stars](https://img.shields.io/github/stars/cameleonnbss/windclone?style=flat-square&labelColor=0d1117&color=c9a227)](https://github.com/cameleonnbss/windclone/stargazers)

[![C](https://img.shields.io/badge/C-kernel%20%26%20userland-b91c1c?style=flat-square&labelColor=0d1117)](#repository-layout)
[![Assembly](https://img.shields.io/badge/x86__64-assembly-b91c1c?style=flat-square&labelColor=0d1117)](#repository-layout)
[![Duktape 2.7.0](https://img.shields.io/badge/JavaScript-Duktape%202.7.0-b91c1c?style=flat-square&labelColor=0d1117)](#what-works)
[![Python](https://img.shields.io/badge/tools-Python-c9a227?style=flat-square&labelColor=0d1117)](#tests)
[![License: MIT](https://img.shields.io/badge/license-MIT-0d1117?style=flat-square&labelColor=b91c1c)](LICENSE)

**English** · [Français](README.fr.md)

</div>

---

WindClone is a hobby operating system for x86_64 computers. It is written from
scratch in C and assembly, and it boots from one hybrid BIOS/UEFI ISO into a
Windows 11-inspired desktop. The kernel, the window manager, the file layer,
the networking stack and the applications are ours. No Microsoft source code is
included.

The project is a **beta**. Version **0.1.422** is the current beta release. It
is usable for exploring the desktop, the apps and the real browser, but it is
not yet a daily driver. The project stays **BETA** until the first stable 1.0.

> [!NOTE]
> The ISO boots live and keeps user files in RAM. The default local account is
> `user`. Screenshots in this README were taken from the 0.1.422 ISO in QEMU.

## Highlights in 0.1.422

- **A real browser.** WindClone loads real HTTPS pages with verified
  certificates (root CAs are embedded in the image) and decodes gzip/deflate
  responses. Its JavaScript engine is **Duktape 2.7.0**, with a DOM bridge and
  modern web APIs: `Promise`, `fetch`, `async`/`await`, `Map`, `Set`, `URL` and
  ES modules, and DOM support for `createElementNS` and SVG attributes.
  Cookies and HTML forms work, including persistent sign-in. The browser has
  tabs.
- **Real web pages.** The **YouTube home page** loads for real in the WindClone
  browser, with its video grid (thumbnails, titles, channels and clickable
  links). **github.com** loads over HTTPS too, with a verified certificate.
- **Real YouTube playback.** The browser reads YouTube's DASH streams, picks a
  supported video format and its separate audio format, and hands them to the
  video player. The player decodes the fMP4/H.264 video and the AAC audio
  (audio is limited to the first few seconds by the PCM buffer).
- **Windows desktop.** Real Windows icons, Aero Snap, Alt+Tab, context menus,
  Start search, drag and drop, file copy/cut/paste, Settings, Explorer modes,
  Notepad, Paint, Calculator, Weather, Sound Recorder, video player, Recycle
  Bin and PowerShell.

## Screenshots

| | |
|---|---|
| ![Locked session screen with AZERTY and QWERTY buttons and an optional password field](docs/screenshots/login.png) | ![Desktop with the Bloom wallpaper, Windows icons and taskbar](docs/screenshots/desktop.png) |
| **Sign-in** — AZERTY/QWERTY and an optional password. | **Desktop** — Bloom wallpaper, real Windows icons and taskbar. |
| ![Wallpaper with the default blue bloom background](docs/screenshots/wallpaper.png) | ![File Explorer with sidebar, address bar and file list](docs/screenshots/explorer.png) |
| **Wallpaper** — default background. | **Explorer** — sidebar, address bar, file list and modes. |
| ![Start menu with pinned applications and search](docs/screenshots/start-menu.png) | ![Settings with wallpaper, accent colour and animation controls](docs/screenshots/settings.png) |
| **Start menu** — pinned apps, live search and power controls. | **Settings** — live desktop options. |
| ![Notepad with a text document](docs/screenshots/notepad.png) | ![Paint with a drawing canvas](docs/screenshots/paint.png) |
| **Notepad** — open and save text files. | **Paint** — drawing canvas and tools. |
| ![Browser showing github.com over HTTPS with a verified certificate](docs/screenshots/github.png) | ![Browser showing the YouTube home page with its video grid](docs/screenshots/youtube.png) |
| **Browser** — github.com over HTTPS, certificate verified. | **Browser** — YouTube home page with video grid. |
| ![Video player decoding a real YouTube DASH stream](docs/screenshots/youtube-play.png) | |
| **Video player** — real YouTube DASH stream (H.264 video and separate AAC audio). | |

All captures come from the 0.1.422 ISO running in QEMU, driven with real PS/2
mouse and keyboard input. They are not mock-ups. The local account shown is
`user`.

## What works

| Area | Status in the beta |
|---|---|
| Boot | Hybrid BIOS and UEFI ISO built by Limine. Tested in QEMU with BIOS and OVMF. |
| Desktop | Composed framebuffer, Bloom wallpaper, real Windows icons, taskbar, tray, rounded windows, shadows and acrylic-style panels. |
| Windows | Open, close, minimise, maximise, resize, move, focus, Alt+Tab, context menus, Aero Snap by mouse and by `Win+Arrow`. |
| Start menu | Pinned applications, live search, launch with Enter, full `/bin` list and power menu. |
| Explorer | Navigate folders, create a folder, copy, cut, paste, rename, delete, open files, recursive folder copy, drag and drop to a folder or the Recycle Bin, a real Recycle Bin, Explorer modes, context menu and an editable Windows-style address bar. |
| Settings | Wallpaper, accent colour and animation controls, with live preview. |
| Panels | Quick settings, notification centre, calendar and power menu. |
| Files | Read-only boot archive plus a writable RAM store. Files are shared between processes. |
| Processes | Real ring-3 processes, `spawn`, `wait`, `kill`, scheduling and reaping. |
| Command line | `cmd`-style commands, redirection, pipes and batch files. PowerShell mode covers `Get-ChildItem`, `Get-Process`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Get-Content`, `Write-Output` and text pipelines. |
| Browser | Real HTTP and HTTPS fetches, embedded root CAs with certificate verification, gzip/deflate decoding, Duktape 2.7.0 JavaScript with DOM and modern APIs (`Promise`, `fetch`, `async`, `Map`, `Set`, `URL`, ES modules), `createElementNS` and SVG attributes, cookies, forms with persistent sign-in, tabs, history, editable URL bar and back/forward/reload. |
| YouTube | The home page shows its video grid (thumbnails, titles, channels, clickable links). Real DASH streams are resolved through InnerTube; the video player decodes fMP4/H.264 video and separate AAC audio. |
| Networking | e1000 NIC, ARP, ICMP, DHCP, DNS, TCP and TLS 1.2 for the browser and shell commands. |

### Built-in Windows applications

| Application | What it does |
|---|---|
| **Explorer** | File browsing, copy/cut/paste, rename, delete, drag and drop, Recycle Bin, address bar and modes. |
| **Notepad** | Open and save any extension, Save As dialog, overwrite confirmation and UTF-8 / UTF-16LE / ANSI encodings. |
| **Paint** | Drawing canvas with shapes, fill, colour tools and image open/save. |
| **Calculator** | Standard and keyboard calculator with memory. |
| **Weather** | Weather panel fed by the network stack. |
| **Sound Recorder** | Records audio through the emulated SB16 sound card. |
| **Video player** | Plays MP4/MJPEG/H.264 streams with on-screen controls. |
| **Recycle Bin** | Real recycle store with restore and empty. |
| **PowerShell** | PowerShell mode in the terminal with cmdlets and text pipelines. |
| **Settings** | Wallpaper, accent colour and animations. |

Everything above runs on the kernel's own memory manager, page tables,
interrupt controller, scheduler and system-call boundary. There is no Linux
kernel and no Windows subsystem underneath.

## Limits

WindClone is honest about what it does not do yet:

- **No installer and no persistent disk yet.** The ISO boots live and keeps
  user files in RAM. A reboot starts a clean system, including the account and
  the password. Save important files outside the machine. Persistent storage is
  the next milestone.
- **No GPU acceleration.** The compositor draws into a linear framebuffer with
  the CPU. The result is smooth on QEMU at 1024×768, but it is not a 3D stack.
- **Limited hardware support.** The tested target is QEMU with PS/2 input, an
  e1000 NIC and a linear framebuffer. Real hardware support is still narrow.
- **The browser is not Chromium.** It has a real TLS stack, a real JavaScript
  engine and a DOM, and it renders real sites such as github.com and the
  YouTube home page. Complex web apps, full CSS layout and every modern web API
  are still out of reach.
- **PowerShell is a subset.** Common cmdlets and text pipelines are available;
  the .NET object model, modules and real objects are not. Cmdlet output is
  text, line by line.
- **No application compatibility layer.** Windows `.exe` files do not run.
  WindClone has its own ELF64 userland.
- **No Microsoft code.** The Windows name, icons and wallpaper are used only as
  visual references in a non-commercial hobby project. Their rights remain with
  Microsoft and the original authors. See [Third-party assets](#third-party-assets).

If a feature is not listed above, assume it is not implemented yet.

## Build

### Requirements

- Linux or WSL. The build is tested on Ubuntu 24.04.
- `gcc`, `make`, `nasm`, `xorriso` and `curl`.
- `qemu-system-x86` and OVMF for local testing.
- Python 3 for the optional asset and test tools.

On Ubuntu:

```bash
sudo apt-get update
sudo apt-get install -y build-essential nasm xorriso qemu-system-x86 ovmf curl
```

### Build the ISO

```bash
git clone https://github.com/cameleonnbss/windclone.git
cd windclone
./tools/fetch-limine.sh
make -j"$(nproc)"
```

The result is `windclone.iso`, a hybrid image that boots from CD or USB on
BIOS and UEFI machines.

### Run in QEMU

```bash
make run
```

Or start QEMU directly:

```bash
qemu-system-x86_64 -cdrom windclone.iso -boot d -m 512
```

For UEFI, attach the OVMF firmware files:

```bash
cp /usr/share/OVMF/OVMF_VARS_4M.fd /tmp/windclone-vars.fd
qemu-system-x86_64 -cdrom windclone.iso -m 512 \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=/tmp/windclone-vars.fd
```

### Write the ISO to a USB stick

> This erases the target device. Check the device name twice.

```bash
sudo dd if=windclone.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

## Use

- Click an icon or a taskbar button to open or focus a window.
- Double-click a folder or file in Explorer to open it.
- Right-click the desktop or a file for the context menu.
- At the sign-in screen, choose AZERTY or QWERTY with a click or Tab. The
  password is optional. `Win+L` locks the session again.
- Use the Start button, or the Windows key, to open the Start menu and search.
- `Win+R` opens Run. `Win+D` shows the desktop. `Alt+Tab` switches windows.
- `Alt+F4` closes the focused window. `Win+Left/Right/Up/Down` snaps it, or drag
  a window to a screen edge for Aero Snap.
- In Explorer, drag a file or folder onto a folder to move it, or onto the
  desktop Recycle Bin icon. `Supprimer` also moves to the Recycle Bin.
- In the browser, `Ctrl+L` focuses the URL bar, `Ctrl+T` opens a tab and
  `Ctrl+W` closes it.
- Type `help` in the terminal to list commands.

## Tests

The repository has one smoke suite used locally and by CI:

```bash
./tools/local-test.sh
```

It builds the kernel, boots it on BIOS and UEFI, and drives the window manager,
Explorer, Start menu, files, network, browser and programs with real PS/2
events. The desktop suite includes `login`, `explorer2` (recursive copy, address
bar and drag/drop), `browser`, `browserjs`, `githubshot`, `youtubeshot`, `tls`,
`editing` and the cmd/batch scenarios. The test reads the kernel's own serial
log, so a pass describes behaviour, not pixels alone.

## Project status

**Beta.** Version **0.1.422** is a beta release. The system boots, runs programs
and provides a usable graphical shell with a real browser, but it is not ready
for production or for replacing Windows. The first stable release will be 1.0.
Until then, interfaces, storage and compatibility may change.

Recent beta milestones:

- **0.1.422** — real YouTube DASH streams (separate fMP4 video and AAC audio)
  and the SVG DOM API (`createElementNS`, SVG attributes).
- **0.1.421** — ES modules, larger scripts, UTF-8 safety and a YouTube embedded
  grid fallback.
- **0.1.42x** — additional root certificates, larger script and page budgets,
  performance timing in the browser.
- **0.1.42x** — gzip/deflate decoding, larger pages, cross-origin scripts and
  modern JavaScript APIs.
- **0.1.42x** — JavaScript execution with Duktape and the DOM bridge.
- **0.1.42x** — forms, cookie jar and session persistence.

Planned work, in rough order:

1. Persistent writable storage and an installer.
2. Better hardware coverage: storage, input, display and more network cards.
3. A stronger browser engine with broader HTML/CSS layout support.
4. More complete PowerShell cmdlets and object pipelines.
5. More applications and desktop polish.
6. A stable 1.0 release with documented upgrade and recovery paths.

This roadmap is a direction, not a promise of dates.

## Repository layout

| Path | Contents |
|---|---|
| `src/kernel/` | Kernel, memory, interrupts, scheduler, VFS, graphics, window manager, shell and network. |
| `src/user/` | Ring-3 programs: Explorer helpers, terminal tools, editor, browser, calculator and Duktape port. |
| `vendor/duktape/` | Embedded Duktape 2.7.0 JavaScript engine. |
| `rootfs/` | Files packed into the initrd: docs, samples and configuration. |
| `tools/` | Build, asset, QEMU and test scripts. |
| `docs/` | Screenshots, wallpaper, roadmap and contribution notes. |
| `limine/` | Bootloader binaries fetched by `tools/fetch-limine.sh`. |

## Contributing

Contributions are welcome, especially bug reports with a reproduction path and
small, focused patches. Read [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md)
before you start.

- Keep the kernel freestanding: no libc, no SSE in kernel code.
- Add or update a test for behaviour that can regress.
- Run `./tools/local-test.sh` before opening a pull request.
- Do not add Microsoft binaries or copied proprietary code.
- Keep third-party assets and their notices explicit.

## Third-party assets

The kernel and the original project code are MIT-licensed. Windows icons,
wallpaper artwork and the Windows name remain the property of Microsoft and
their respective authors. They are included as visual references for this
non-commercial hobby project and are not covered by the MIT licence. Source and
attribution details are in `assets/icons/NOTICE.md` and the release notes.

The Limine bootloader is fetched from its upstream project and keeps its own
licence. Duktape is included under its MIT licence in `vendor/duktape/`.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone is not affiliated with, endorsed by or supported by Microsoft.
