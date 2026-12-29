<div align="center">

<img src="docs/screenshots/desktop.png" width="760" alt="WindClone desktop with the Bloom wallpaper, Windows icons and taskbar">

# WindClone

**A Windows 11-inspired desktop operating system for x86_64, written from scratch in C and assembly.**

[![Status: Beta](https://img.shields.io/badge/status-beta%20%C2%B7%200.1.430-b91c1c?style=flat-square&labelColor=0d1117)](#project-status)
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

The project is a **beta**. Version **0.1.430** is the current beta release. It
is usable for exploring the desktop, the apps, the real browser and a disk
installation, but it is not yet a daily driver. The project stays **BETA**
until the first stable 1.0.

> [!NOTE]
> The ISO boots live and keeps user files in RAM when no disk is attached. The
> default local account is `user`. Screenshots in this README were taken from
> beta builds from 0.1.42x up to 0.1.430 in QEMU.

## Highlights in 0.1.430

- **Install to disk.** The "Installer WindClone" desktop icon, or the
  `Installer WindClone` boot-menu entry, opens a multi-step wizard: language,
  keyboard, target disk, partition, user name (default `user`), optional
  password, summary, then a write with progress bar and reboot. It writes the
  system image to an ATA/AHCI disk, verifies it and creates a persistent data
  partition (MBR type `0x99`). The installed disk boots without the CD.
- **Update and repair.** Settings > Mise a jour checks a newer version online,
  downloads a signed-by-hash package (`update.wcup`), verifies its SHA-256 and
  applies it at the next boot; About then shows the new version. `wc-fsck.py`
  checks, repairs and resizes the data partition, and a corrupted store at boot
  shows a recovery banner. See [docs/system/ISO.md](docs/system/ISO.md).
- **Several user accounts.** Settings > Comptes adds accounts with an optional
  password. The sign-in screen lists every account, and Ctrl+Alt+Suppr opens a
  security screen to lock the session, switch user, open Task Manager, restart
  or shut down. Each account has its own files; the account name is saved in
  `/settings.ini`.
- **A real browser.** WindClone loads real HTTPS pages with verified
  certificates (root CAs are embedded in the image) and decodes gzip/deflate
  responses. Its JavaScript engine is **Duktape 2.7.0**, with a DOM bridge and
  modern web APIs: `Promise`, `fetch`, `async`/`await`, `Map`, `Set`, `URL` and
  ES modules, and DOM support for `createElementNS` and SVG attributes.
  Cookies and HTML forms work, including persistent sign-in. The browser has
  tabs, a favorites bar, a downloads list, find in page (`Ctrl+F`) and page
  zoom (`Ctrl+Plus`, `Ctrl+Minus`, `Ctrl+0`). Its layout engine handles
  per-side borders, border-box sizing, flex, CSS grid (named areas including
  grids nested in grids, explicit grid lines, the `grid-template`/`grid`
  shorthands, `grid-auto-flow: row|column [dense]`, `minmax()`/
  `fit-content()` tracks and `repeat(auto-fill|auto-fit, ...)` in columns and
  rows, live `auto-fill` tracks, `align-items`/`justify-items`/`place-items`
  and `align-self`/`justify-self`/`place-self` on grid and flex items,
  `gap`/`row-gap`/`column-gap` in px/em/rem/% and percentage gaps in grid and
  flex, `overflow: auto` boxes with real scrollbars (wheel, thumb drag,
  keyboard), `calc()` with px/%/em/rem and
  viewport/character units (`vw`, `vh`, `vmin`, `vmax`, `ch`, `ex`) plus
  `min()`, `max()` and `clamp()`, text `line-height`, spacing and
  `white-space`/`overflow-wrap` modes, `aspect-ratio` on blocks and images,
  and `border-box` as the default box sizing.
- **Real web pages and video.** The YouTube home page loads with its video
  grid, and github.com loads over HTTPS with a verified certificate. The video
  player reads YouTube DASH streams, decodes fMP4/H.264 video and separate AAC
  audio.
- **Light and dark themes.** Settings > Personnalisation switches between the
  light and dark themes. The theme and the wallpaper persist across reboots.
- **Taskbar pinning.** "Épingler à la barre des tâches" in the Start menu and
  Explorer context menus pins apps to the bar, with an unpin command and a
  persisted list.
- **Task Manager with tabs.** Processus, Performances and Démarrage tabs show
  live processes, CPU/memory graphs and startup entries.
- **Better Explorer and Notepad.** Explorer creates folders, drags items
  between folders, shows folder Properties (Général, Détails, Sécurité) and
  searches files. Notepad has a font menu (Selawik, Grande, Gras), zoom
  (75–200%), undo/redo and Save As dialogs. Paint uses the same Save As dialog.
- **Recycle Bin, network and sound.** The Recycle Bin restores selected items
  or all of them and empties with a counter. Settings > Réseau sets a manual
  DNS server and applies it to the stack and the browser. Settings >
  Applications lists installed programs, and Settings > Son has a volume
  slider and a mute button.

## Screenshots

### Desktop and main applications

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
| ![Browser showing the YouTube watch page with the video picture](docs/screenshots/youtube-play.png) | |
| **Browser** — YouTube watch page: video picture, title and playback bar. | |

### Installer, accounts and security

| | |
|---|---|
| ![Installer screen reporting that no disk is detected](docs/screenshots/installer-sans-disque.png) | ![Installer screen listing the selected target disk](docs/screenshots/installer-disque.png) |
| **Installer** — reports when no ATA/AHCI disk is found. | **Installer** — choose the target disk and start the installation. |
| ![Installer screen reporting that installation is complete](docs/screenshots/installer-termine.png) | ![Ctrl+Alt+Suppr security screen with lock, switch user, task manager and power choices](docs/screenshots/securite-ecran.png) |
| **Installer** — installation complete; the disk boots without the CD. | **Security screen** — `Ctrl+Alt+Suppr` menu. |
| ![Settings Accounts page with the local user and the add-account form](docs/screenshots/comptes-ajouter.png) | ![Sign-in screen with the user, bob and visiteur accounts](docs/screenshots/connexion-multi.png) |
| **Accounts** — add an account with an optional password. | **Sign-in** — account list for several users. |
| ![Locked session for the bob account](docs/screenshots/connexion-verrou.png) | |
| **Locked session** — switch back to the `bob` account. | |

### Dark theme, Task Manager and taskbar

| | |
|---|---|
| ![Settings with the dark theme](docs/screenshots/theme-sombre.png) | ![Start menu shown over the dark theme](docs/screenshots/theme-menu-sombre.png) |
| **Dark theme** — Settings > Personnalisation. | **Dark theme** — Start menu. |
| ![Explorer with the dark theme](docs/screenshots/theme-explorateur-sombre.png) | ![Task Manager on the Processus tab](docs/screenshots/securite-gestionnaire.png) |
| **Dark theme** — Explorer. | **Task Manager** — Processus tab. |
| ![Task Manager on the Performances tab](docs/screenshots/taches-performances.png) | ![Task Manager on the Démarrage tab](docs/screenshots/taches-demarrage.png) |
| **Task Manager** — Performances tab. | **Task Manager** — Démarrage tab. |
| ![Start menu context menu with the pin-to-taskbar command](docs/screenshots/epingler-menu.png) | ![Start menu context menu with the unpin command](docs/screenshots/desepingler-menu.png) |
| **Taskbar pinning** — pin an app from the Start menu. | **Taskbar pinning** — unpin it again. |
| ![Quick settings panel with the volume slider](docs/screenshots/barre-volume.png) | ![Calendar and clock flyout](docs/screenshots/barre-calendrier.png) |
| **Taskbar** — quick settings and volume. | **Taskbar** — calendar and clock. |

### Explorer, dialogs, Recycle Bin, network and Settings

| | |
|---|---|
| ![Explorer with the new folder created in the file list](docs/screenshots/explorateur-nouveau-dossier.png) | ![Dialog asking for the new folder name](docs/screenshots/explorateur-nouveau-dossier-dialogue.png) |
| **Explorer** — new folder. | **Explorer** — new folder name dialog. |
| ![Folder Properties dialog on the Général tab](docs/screenshots/explorateur-proprietes-dossier.png) | ![Notepad Save As dialog](docs/screenshots/dialogue-bloc-notes-enregistrer.png) |
| **Explorer** — folder Properties (Général, Détails, Sécurité). | **Notepad** — Save As dialog. |
| ![Paint Save As dialog](docs/screenshots/dialogue-paint-enregistrer.png) | ![Recycle Bin with a selected item and the Restore command](docs/screenshots/corbeille-restaurer.png) |
| **Paint** — Save As dialog. | **Recycle Bin** — restore a selected item. |
| ![Empty Recycle Bin after emptying it](docs/screenshots/corbeille-vide.png) | ![Settings Network page with the manual DNS field](docs/screenshots/reseau-parametres.png) |
| **Recycle Bin** — empty state. | **Network** — manual DNS in Settings > Réseau. |
| ![Browser page loaded after applying the manual DNS](docs/screenshots/reseau-navigateur.png) | ![Notepad with a larger font and zoom](docs/screenshots/bloc-notes-police-zoom.png) |
| **Browser** — page loaded after the manual DNS change. | **Notepad** — font and zoom. |
| ![Notepad with the Police menu open](docs/screenshots/bloc-notes-zoom-menu-police.png) | ![Settings Applications page listing installed programs](docs/screenshots/parametres-applications.png) |
| **Notepad** — Police menu (Selawik, Grande, Gras). | **Settings** — Applications page. |
| ![Settings Sound page with the volume slider](docs/screenshots/parametres-son.png) | ![Settings Sound page with mute enabled](docs/screenshots/parametres-son-muet.png) |
| **Settings** — Son, volume slider. | **Settings** — Son, mute. |

All captures come from beta builds (0.1.42x up to 0.1.430) running in QEMU,
driven with real PS/2 mouse and keyboard input. They are not mock-ups. The
local accounts shown are `user`, `bob` and `visiteur`.

## What works

| Area | Status in the beta |
|---|---|
| Boot | Hybrid BIOS and UEFI ISO built by Limine. Tested in QEMU with BIOS and OVMF. |
| Installer | Multi-step wizard (language, keyboard, disk, partition, user, optional password, summary, write with progress, reboot) from the desktop icon or the `Installer WindClone` boot entry: detects ATA/AHCI disks, reports when there is no disk, writes `boot/install.img` raw to the target disk, verifies it and creates a persistent 0x99 data partition. The installed disk boots without the CD. |
| Accounts | Several local accounts with an optional password, account list on the sign-in screen, session lock, switch user and per-account files. The account name is stored in `/settings.ini`. |
| Security screen | `Ctrl+Alt+Suppr` opens the secure screen: lock, switch user, Task Manager, cancel and power options. |
| Desktop | Composed framebuffer, Bloom wallpaper, real Windows icons, taskbar, tray, rounded windows, shadows and acrylic-style panels. Light and dark themes persist across reboots. |
| Windows | Open, close, minimise, maximise, resize, move, focus, Alt+Tab, context menus, Aero Snap by mouse and by `Win+Arrow`, Task View, virtual desktops and `Win+Z` layouts. |
| Start menu | Pinned applications, live search, launch with Enter, full `/bin` list, context menu and power menu. |
| Taskbar | Pinned and running apps, app pinning from the Start menu and Explorer with a persisted list, unpin, jumplist, quick settings, notification tray, calendar and clock, volume slider. |
| Task Manager | Tabs for processes (Processus), CPU/memory graphs (Performances) and startup entries (Démarrage). |
| Explorer | Navigate folders, create a folder with a name dialog, copy, cut, paste, rename, delete, open files, recursive folder copy, drag and drop to a folder or the Recycle Bin, file search, folder Properties (Général, Détails, Sécurité), file associations and "Ouvrir avec", Explorer modes, context menu and an editable Windows-style address bar. |
| Recycle Bin | Real recycle store with restore of selected items or all items and empty with a counter. |
| Settings | Wallpaper, accent colour and animation controls, light/dark theme, Network page with manual DNS and connection test, Accounts page with add-account form, Applications page with the installed program list, Sound page with volume and mute, time and language, Update page (online version check, package download, SHA-256 verification, apply at reboot), About showing the runtime version. |
| Panels | Quick settings, notification centre, calendar and power menu. |
| Files | Read-only boot archive plus a writable RAM store. Files are shared between processes. |
| Processes | Real ring-3 processes, `spawn`, `wait`, `kill`, scheduling and reaping. |
| Command line | `cmd`-style commands, redirection, pipes and batch files. PowerShell mode covers `Get-ChildItem`, `Get-Process`, `Get-Service`, `Start-Process`, `Get-Content`, `Out-File`, `Test-Path`, `Set-Location`, `New-Item`, `Remove-Item`, `Copy-Item`, `Write-Output` and text pipelines (`-Path`/`-Name`). cmd mode covers `if exist`, `attrib`, `xcopy`, `robocopy` and `for %%i in (*)` wildcards. |
| Browser | Real HTTP and HTTPS fetches, embedded root CAs with certificate verification, gzip/deflate decoding, Duktape 2.7.0 JavaScript with DOM and modern APIs (`Promise`, `fetch`, `async`, `Map`, `Set`, `URL`, ES modules), `createElementNS` and SVG attributes, cookies, forms with persistent sign-in, tabs, favorites bar, downloads list, find in page (`Ctrl+F`), page zoom, history, editable URL bar and back/forward/reload, Edge-style network error pages (`ERR_NAME_NOT_RESOLVED`, `ERR_CONNECTION_REFUSED`, `ERR_TIMED_OUT`, `ERR_INTERNET_DISCONNECTED`) with a working Retry button, CSS grid `fr`/`auto` rows, flex-wrap, sticky/fixed, `@media` width thresholds, `calc()` with px/%/em/rem, `min()`/`max()`/`clamp()`, `grid-template`/`grid` shorthands, `grid-auto-flow: row dense` and painted CSS `background-image: url(...)` (`background-size: cover`/`contain`).; the libcss cascade also applies `min-height`, `z-index`, `list-style-type`, monospace `font-family`, per-side borders and `overflow-y`, and tiled or positioned CSS backgrounds (`background-repeat`, `background-position` in % or px with anchored offsets), background images on inline fragments and table cells, rounded-corner clipping of background images, per-side borders (width, colour, dashed/dotted style, rounded corners), per-line backgrounds on inline fragments, plus `@import` and simple media queries (`min-width`, `max-width`, `orientation`) in external stylesheets; per-side padding/border box model with `box-sizing: border-box`, mitred square border corners and simple `display:grid` (`repeat(N, 1fr)`, `gap`) from external sheets. |
| YouTube | The home page shows its video grid (thumbnails, titles, channels, clickable links). Real DASH streams are resolved through InnerTube; the video player decodes fMP4/H.264 video and separate AAC audio. |
| Networking | e1000 NIC, ARP, ICMP, DHCP, DNS with a manual DNS server in Settings, TCP and TLS 1.2 for the browser and shell commands. |

### Built-in Windows applications

| Application | What it does |
|---|---|
| **Explorer** | File browsing, new folder, copy/cut/paste, rename, delete, drag and drop between folders, file search, Properties, Recycle Bin, address bar and modes. |
| **Notepad** | Open and save any extension, Save As dialog, overwrite confirmation, UTF-8 / UTF-16LE / ANSI encodings, font choice (Selawik, Grande, Gras), zoom (75–200%) and undo/redo. |
| **Paint** | Drawing canvas with shapes, fill, colour tools, image open/save and a Save As dialog. |
| **Task Manager** | Processus, Performances and Démarrage tabs. |
| **Calculator** | Standard and keyboard calculator with memory. |
| **Weather** | Weather panel fed by the network stack. |
| **Sound Recorder** | Records audio through the emulated SB16 sound card. |
| **Video player** | Plays MP4/MJPEG/H.264 streams with on-screen controls. |
| **Recycle Bin** | Real recycle store with restore of selected items or all items, and empty with a counter. |
| **PowerShell** | PowerShell mode in the terminal with cmdlets and text pipelines. |
| **Settings** | Wallpaper, accent colour, themes, Network (manual DNS), Accounts, Applications, Sound, time and language. |

Everything above runs on the kernel's own memory manager, page tables,
interrupt controller, scheduler and system-call boundary. There is no Linux
kernel and no Windows subsystem underneath.

## Limits

WindClone is honest about what it does not do yet:

- **Storage is still evolving.** The installer writes the system image to an
  ATA/AHCI disk, verifies it and erases the target disk in the process. There
  is no partition editor, no upgrade path and no recovery console. A live boot
  keeps user files in RAM. Small settings files, including the account name,
  are saved to a WindClone persistent store when a data disk is available;
  passwords, files in RAM and the Recycle Bin do not survive a reboot of a live
  session.
- **No GPU acceleration.** The compositor draws into a linear framebuffer with
  the CPU. The result is smooth on QEMU at 1024×768, but it is not a 3D stack.
- **Limited hardware support.** The tested target is QEMU with PS/2 input, an
  e1000 NIC and a linear framebuffer. ATA and AHCI disks are supported by the
  installer. Real hardware support is still narrow.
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
./tools/build/fetch-limine.sh
make -j"$(nproc)"
```

The result is `windclone-<version>.iso` (for 0.1.447:
`windclone-0.1.447.iso`, about 29 MiB), with `windclone.iso` kept as a symlink
for scripts. It is a hybrid image that boots from CD or USB on BIOS and UEFI
machines and carries the installer payload (`boot/install.img`), the boot menu
entry `Installer WindClone` and the safe-mode entry. The contents, labels and
checks are documented in [docs/system/ISO.md](docs/system/ISO.md); `build/iso-manifest.txt`
lists every file with its SHA-256, and `make verify-iso` checks the ISO name,
menu and that it still boots in QEMU (BIOS and UEFI).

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

To try the installer, add an empty disk and boot the ISO:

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

`make usb` builds a bootable USB disk image (`windclone-<version>-usb.img`,
`windclone-usb.img`) that boots in QEMU as a start disk with no CD attached.
The ISO also offers an unattended install (`/WindClone (installation
automatique)`, answer file `config/autoinstall.cfg`, overridable with
`autoinstall.lang=`, `.keyboard=`, `.disk=`, `.partition=`, `.user=`,
`.password=` on the kernel command line) and a recovery console
(`/WindClone (console de recuperation)`: fsck, boot repair, MBR entry
restore). The update check reads the public GitHub releases API and verifies
the package SHA-256. See [docs/system/ISO.md](docs/system/ISO.md).

## Use

- Click an icon or a taskbar button to open or focus a window.
- Double-click a folder or file in Explorer to open it. Right-click the
  desktop or a file for the context menu.
- Double-click "Installer WindClone" (or pick `Installer WindClone` in the
  boot menu) to install the system to a disk. The wizard walks through
  language, keyboard, disk, partition, account, optional password and summary,
  then writes the disk with a progress bar and reboots; the target disk is
  erased.
- At the sign-in screen, choose an account, pick AZERTY or QWERTY with a click
  or Tab, and type the optional password. `Win+L` locks the session again.
  `Ctrl+Alt+Suppr` opens the security screen.
- In Settings > Comptes, add an account with a name and an optional password.
- Use the Start button, or the Windows key, to open the Start menu and search.
- `Win+R` opens Run. `Win+D` shows the desktop. `Alt+Tab` switches windows.
- `Alt+F4` closes the focused window. `Win+Left/Right/Up/Down` snaps it, or drag
  a window to a screen edge for Aero Snap. `Win+Tab` opens Task View.
- Right-click an app in the Start menu or Explorer to pin it to the taskbar or
  unpin it.
- In Explorer, create a folder with "Nouveau dossier", drag a file or folder
  onto another folder to move it, or onto the desktop Recycle Bin icon.
  `Supprimer` moves to the Recycle Bin; right-click an item for Properties or
  Alt+Enter. In the Recycle Bin, restore selected items or all items, or empty
  it.
- In the browser, `Ctrl+L` focuses the URL bar, `Ctrl+T` opens a tab, `Ctrl+W`
  closes it and `Ctrl+Tab` cycles tabs. `Ctrl+F` finds text in the page;
  `Ctrl+Plus`, `Ctrl+Minus` and `Ctrl+0` zoom the page. Middle-click a link to
  open it in a new background tab: the page starts loading at once, with a
  loading bar on its tab, while the current page stays on screen. Middle-click
  a tab to close it without losing the focus of the active tab. Favorites and
  downloads are in the toolbar.
- In Notepad, the Police menu chooses Selawik, Grande or Gras. Zoom changes the
  text size from 75% to 200%. Annuler and Rétablir undo and redo edits.
- In Settings, switch light/dark theme and wallpaper in Personnalisation, set a
  manual DNS server in Réseau, or adjust volume and mute in Son.
- Type `help` in the terminal to list commands.

## Tests

The repository has one smoke suite used locally and by CI:

```bash
./tools/tests/local-test.sh
```

It builds the kernel, boots it on BIOS and UEFI, and drives the window manager,
Explorer, Start menu, files, network, browser and programs with real PS/2
events. The desktop suite includes `login`, `explorer2` (recursive copy, address
bar and drag/drop), `browser`, `browserjs`, `githubshot`, `youtubeshot`, `tls`,
`editing` and the cmd/batch scenarios. The test reads the kernel's own serial
log, so a pass describes behaviour, not pixels alone.

## Project status

**Beta.** Version **0.1.430** is a beta release. The system boots, runs programs
and provides a usable graphical shell with a real browser and a disk installer,
but it is not ready for production or for replacing Windows. The first stable
release will be 1.0. Until then, interfaces, storage and compatibility may
change.

Recent beta milestones:

- **0.1.430** — Explorer (new folder, drag between folders, folder Properties),
  Notepad (font, zoom, undo/redo), Settings Applications and Sound pages.
- **0.1.429** — installer to disk, Ctrl+Alt+Suppr security screen, taskbar
  pinning.
- **0.1.428** — multiple user accounts, Recycle Bin restore and empty, Network
  page with manual DNS.
- **0.1.427** — favorites bar, downloads list, find in page (`Ctrl+F`) and zoom,
  Task Manager tabs, persistent theme and wallpaper, file search.
- **0.1.426** — file associations, Task Manager and repaired test scenarios.
- **0.1.425** — taskbar jumplist, Task View, virtual desktops and `Win+Z`.
- **0.1.424** — notification tray, `Win+R/L/V` shortcuts and `Alt+Enter`
  Properties.
- **0.1.423** — Windows shortcuts and gestures, Explorer test harness and drag
  and drop.
- **0.1.422** — real YouTube DASH streams (separate fMP4 video and AAC audio)
  and the SVG DOM API (`createElementNS`, SVG attributes).
- **0.1.421** — ES modules, larger scripts, UTF-8 safety and a YouTube embedded
  grid fallback.
- **0.1.42x** — additional root certificates, larger script and page budgets,
  performance timing in the browser, gzip/deflate decoding and modern
  JavaScript APIs.

Planned work, in rough order:

1. More storage options: partition choice, upgrades and recovery.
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
| `captures/` | Raw QEMU captures for the latest beta features. |
| `limine/` | Bootloader binaries fetched by `tools/build/fetch-limine.sh`. |

## Contributing

Contributions are welcome, especially bug reports with a reproduction path and
small, focused patches. Read [docs/dev/CONTRIBUTING.md](docs/dev/CONTRIBUTING.md)
before you start.

- Keep the kernel freestanding: no libc, no SSE in kernel code.
- Add or update a test for behaviour that can regress.
- Run `./tools/tests/local-test.sh` before opening a pull request.
- Do not add Microsoft binaries or copied proprietary code.
- Keep third-party assets and their notices explicit.

## Third-party assets

The kernel and the original project code are MIT-licensed. Application and
game icons use real Windows files when the local pack has them and free
recreations or free artwork otherwise (Win11-icon-theme GPL-3.0, Fluent UI
System Icons MIT); the before/after list is in
[docs/ICONES.md](docs/ICONES.md). Windows icons,
wallpaper artwork and the Windows name remain the property of Microsoft and
their respective authors. They are included as visual references for this
non-commercial hobby project and are not covered by the MIT licence. Source and
attribution details are in `resources/icons/NOTICE.md` and the release notes.

The Limine bootloader is fetched from its upstream project and keeps its own
licence. Duktape is included under its MIT licence in `vendor/duktape/`.

## Licence

[MIT](LICENSE) © 2026 cameleonnbss.

WindClone is not affiliated with, endorsed by or supported by Microsoft.
