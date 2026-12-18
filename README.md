# WindClone

[![Beta](https://img.shields.io/badge/status-beta-orange)](#project-status)
[![Build](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg)](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Français :** [README.fr.md](README.fr.md)

WindClone is a hobby operating system for x86_64 computers. It is written from
scratch in C and assembly, and it boots from one hybrid BIOS/UEFI ISO into a
Windows 11-inspired desktop. The kernel, the window manager, the file layer and
the applications are ours. No Microsoft source code is included.

The project is a **beta**. It is usable for exploring the shell, the file
manager, the settings and the built-in programs, but it is not yet a daily
driver. Version 0.1.182 is the current release; the project stays **BETA**
until the first stable 1.0.

## Screenshots

| | |
|---|---|
| ![Sign-in screen with AZERTY and QWERTY buttons and an optional password field](docs/screenshots/login.png) | ![Desktop with the Bloom wallpaper, desktop icons and taskbar](docs/screenshots/desktop.png) |
| **Sign-in** — AZERTY/QWERTY and an optional password. | **Desktop** — Bloom wallpaper, icons, taskbar and open windows. |
| ![Desktop with the blue wallpaper, desktop icons and taskbar](docs/screenshots/desktop.png) | ![Wallpaper with the default blue bloom background](docs/screenshots/wallpaper.png) |
| **Desktop** — wallpaper, icons, taskbar and open windows. | **Wallpaper** — the default background, scaled without distortion. |
| ![File Explorer with sidebar, address bar and file list](docs/screenshots/explorer.png) | ![File operations: new folder, copy, paste and rename](docs/screenshots/fileops.png) |
| **Explorer** — sidebar, address bar and real file list. | **File operations** — folder creation, copy, paste and rename. |
| ![Built-in browser showing a local HTML page](docs/screenshots/browser.png) | ![Built-in browser showing YouTube](docs/screenshots/wc-youtube.png) |
| **Browser** — HTTP/HTTPS, URL bar, back/forward/reload, HTML/CSS subset, YouTube video detection. | **Browser** — YouTube page loaded over HTTPS with video player. |
| ![Built-in browser showing GitHub](docs/screenshots/wc-github.png) | ![vidplay playing a cycling BMP stream](docs/screenshots/wc-vidplay.png) |
| **Browser** — GitHub page loaded over HTTPS. | **vidplay** — cycling BMP frames fetched over HTTP and displayed. |
| ![Start menu with pinned applications and search](docs/screenshots/start-menu.png) | ![Settings with wallpaper, accent colour and animation controls](docs/screenshots/settings.png) |
| **Start menu** — pinned apps, live search and power controls. | **Settings** — six pages with live desktop options. |
| ![Notification centre and calendar flyout](docs/screenshots/notifications.png) | ![Quick settings with toggles, brightness and volume](docs/screenshots/quick-settings.png) |
| **Notifications** — notification centre and calendar. | **Quick settings** — toggles, brightness and volume. |
| ![Power menu with shutdown and restart](docs/screenshots/power-menu.png) | |
| **Power menu** — shutdown and restart. | |

The screenshots are captured by the test harness with real PS/2 input; they
are not mock-ups.

## Screenshots (Redmi phone, portrait 9:16)

| | |
|---|---|
| ![Desktop in phone portrait](docs/screenshots/redmi-desktop.png) | ![Start menu in phone portrait](docs/screenshots/redmi-start.png) |
| **Desktop** — Bloom wallpaper, icons, taskbar. | **Start menu** — pinned apps and search. |
| ![File Explorer in phone portrait](docs/screenshots/redmi-explorer.png) | ![Settings in phone portrait](docs/screenshots/redmi-settings.png) |
| **Explorer** — sidebar, address bar and file list. | **Settings** — wallpaper, accent and animations. |
| ![Terminal / PowerShell in phone portrait](docs/screenshots/redmi-terminal.png) | ![Browser showing YouTube in phone portrait](docs/screenshots/redmi-browser.png) |
| **Terminal** — PowerShell mode and cmdlets. | **Browser** — YouTube page with video player and title. |
| ![GitHub in phone portrait](docs/screenshots/redmi/github.png) | ![vidplay playing real video in phone portrait](docs/screenshots/redmi/vidplay.png) |
| **Browser** — GitHub page over HTTPS. | **vidplay** — real MP4 video decoded and displayed. |
| ![File operations in phone portrait](docs/screenshots/redmi/fileops.png) | ![Settings in phone portrait](docs/screenshots/redmi/settings.png) |
| **File ops** — copy, paste, rename. | **Settings** — wallpaper, accent, animations. |

## What works

| Area | Status in the beta |
|---|---|
| Boot | Hybrid BIOS and UEFI ISO built by Limine. Tested in QEMU with BIOS and OVMF. |
| Desktop | Composed framebuffer, wallpaper, desktop icons, taskbar, tray, rounded windows, shadows and acrylic-style panels. |
| Windows | Open, close, minimise, maximise, resize, move, focus, Alt+Tab, Aero Snap by mouse and by `Win+Arrow`. |
| Explorer | Navigate folders, create a folder, copy, cut, paste, rename, delete, open files. Recursive folder copy, drag and drop to a folder or the Recycle Bin, a real Recycle Bin, and an editable Windows-style address bar. |
| Start menu | Pinned applications, live search, launch with Enter, full `/bin` list and power menu. |
| Settings | Six pages with wallpaper, accent colour and animation controls. |
| Panels | Quick settings, notification centre, calendar and power menu. |
| Files | Read-only boot archive plus a writable RAM store. Files are shared between processes. |
| Processes | Real ring-3 processes, `spawn`, `wait`, `kill`, scheduling and reaping. |
| Command line | `cmd`-style commands, redirection, pipes and batch files. A PowerShell mode covers `Get-ChildItem`, `Get-Process`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Get-Content`, `Write-Output` and text pipelines. |
| Browser | Fetches HTTP and HTTPS pages, renders HTML/CSS, has an editable URL bar and back/forward/reload. It is not a full browser engine. |
| Notepad | Open and save any extension, Save As with a file dialog, overwrite confirmation and UTF-8 / UTF-16LE / ANSI encodings. |
| Power | ACPI S5 shutdown and 8042 reset restart. |
| Networking | e1000 NIC, ARP, ICMP, DHCP, TCP and TLS 1.2 for the built-in browser and shell commands. |

Everything above runs on the kernel's own memory manager, page tables,
interrupt controller, scheduler and system-call boundary. There is no Linux
kernel and no Windows subsystem underneath.

## Limits

WindClone is honest about what it does not do yet:

- **No installer and no persistent disk yet.** The ISO boots live and keeps
  user files in RAM. A reboot starts a clean system, including the account and
  the password. Save important files outside the machine. The sign-in screen
  says this in plain words; persistent storage is the next milestone.
- **No GPU acceleration.** The compositor draws into a linear framebuffer with
  the CPU. The result is smooth on QEMU at 1024×768, but it is not a 3D stack.
- **Limited hardware support.** The tested target is QEMU with PS/2 input, an
  e1000 NIC and a linear framebuffer. Real hardware support is still narrow.
- **Limited browser.** HTML and CSS support covers readable pages, headings,
  links and basic styling. Complex layouts, JavaScript and modern web APIs are
  not implemented.
- **PowerShell is a subset.** Common cmdlets and text pipelines are available;
  the .NET object model, modules and real objects are not. Cmdlet output is
text, line by line.
- **No application compatibility layer.** Windows `.exe` files do not run.
  WindClone has its own ELF64 userland.
- **No Microsoft code.** The Windows name, icons and wallpaper are used only
  as visual references in a non-commercial hobby project. Their rights remain
  with Microsoft and the original authors. See [Third-party assets](#third-party-assets).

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
- Right-click the desktop to refresh it.
- At the sign-in screen, choose AZERTY or QWERTY with a click or Tab. The
  password is optional. `Win+L` locks the session again.
- Use the Start button, or the Windows key, to open the Start menu.
- `Win+R` opens Run. `Win+D` shows the desktop. `Alt+Tab` switches windows.
- `Alt+F4` closes the focused window. `Win+Left/Right/Up/Down` snaps it.
- In Explorer, drag a file or folder onto a folder to move it, or onto the
  desktop Recycle Bin icon. `Supprimer` also moves to the Recycle Bin.
- Type `help` in the terminal to list commands.

## Tests

The repository has one smoke suite used locally and by CI:

```bash
./tools/local-test.sh
```

It builds the kernel, boots it on BIOS and UEFI, and drives the window manager,
Explorer, Start menu, files, network and programs with real PS/2 events. The
desktop suite includes `login`, `explorer2` (recursive copy, address bar and
drag/drop), `browser`, `tls`, `editing` and the cmd/batch scenarios. The test
reads the kernel's own serial log, so a pass describes behaviour, not pixels
alone.

## Project status

**Beta.** The system boots, runs programs and provides a usable graphical
shell, but it is not ready for production or for replacing Windows. The first
stable release will be 1.0. Until then, interfaces, storage and compatibility
may change.

Version 0.1.147 adds the installer end-to-end flow, the task manager kill fix and the published ISO. with AZERTY/QWERTY, recursive folder
copy, drag and drop, favorites, the Recycle Bin, the Windows-style address bar, real file
type icons, the Bloom wallpaper, the browser rewrite, the PowerShell mode,
batch execution and the Notepad Save As dialog.

Planned work, in rough order:

1. Persistent writable storage and an installer.
2. Better hardware coverage: storage, input, display and more network cards.
3. A stronger browser engine with broader HTML/CSS support.
4. More complete PowerShell cmdlets and object pipelines.
5. More applications: file manager polish, text editor, image viewer.
6. A stable 1.0 release with documented upgrade and recovery paths.

This roadmap is a direction, not a promise of dates.

## Repository layout

| Path | Contents |
|---|---|
| `src/kernel/` | Kernel, memory, interrupts, scheduler, VFS, graphics, window manager, shell and network. |
| `src/user/` | Ring-3 programs: Explorer helpers, terminal tools, editor, browser, calculator. |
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
licence.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone is not affiliated with, endorsed by or supported by Microsoft.
