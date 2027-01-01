# WindClone ISO

`make iso` (or `make`) builds two images with `tools/build/build-iso.sh`:

| File | Purpose |
|---|---|
| `windclone-<version>.iso` | Live ISO: boots the desktop, carries the installer payload and starts the install wizard from the boot menu. Version comes from `src/kernel/include/version.h` (`WC_VERSION`). |
| `windclone.iso` | Symlink to `windclone-<version>.iso` for scripts that use the historical name. |
| `build/windclone-base.iso` | Base system image: written raw to the target disk by the installer. No install payload. |

## Labels and identity

- ISO9660 volume label: `WINDCLONE_<version>` with dots replaced by `_` (for example `WINDCLONE_0_1_447`).
- Application id / system id: `WindClone <version>` / `WINDCLONE`.
- Hybrid boot: El Torito BIOS (`limine-bios-cd.bin`, no-emul, boot-info-table) and El Torito UEFI (`limine-uefi-cd.bin`, EFI boot image + protective MBR), with the Limine `bios-install` hybrid MBR so the same file boots from CD or USB and can be written raw to a disk.

## Contents of the live ISO

```
/boot/kernel.elf            WindClone kernel (C + assembly, freestanding)
/boot/initrd.tar            rootfs/ + /bin programs (ustar archive)
/boot/install.img           bootable base-system image (installer payload)
/boot/limine.conf           boot menu
/boot/limine-bios.sys       Limine BIOS stage 3
/boot/safemode.flag         marker module: kernel boots in safe mode
/boot/installer.flag        marker module: kernel opens the installer wizard at boot
/boot/autoinstall.cfg       answer file: autoinstall (lang, keyboard, disk, partition, user, password, theme, accent)
/boot/recovery.flag         marker module: kernel opens the recovery console at boot
/limine-bios-cd.bin         El Torito BIOS boot image
/limine-uefi-cd.bin         El Torito UEFI boot image
/EFI/BOOT/BOOTX64.EFI       UEFI x86_64 loader
/EFI/BOOT/BOOTIA32.EFI      UEFI x86 loader
```

The base image drops the `/Installer WindClone` boot entry and every
`boot():/boot/install.img` module line, so an installed disk never references
a file that is not on its partition.

## Boot menu (Limine)

1. `/WindClone` — default, 1024x768, live desktop or installed system.
2. `/WindClone 1280x720`
3. `/WindClone 1920x1080`
4. `/WindClone (mode sans echec)` — adds `safemode.flag`: the kernel skips user settings, OOBE, audio and network, and shows a "Mode sans echec" banner.
5. `/Installer WindClone` — live ISO only; adds `installer.flag`: the install wizard starts at boot.
6. `/WindClone (installation automatique)` — adds `cmdline: autoinstall` and `autoinstall.cfg`: installs with no key press, then reboots. Command-line values (`autoinstall.lang=`, `.keyboard=`, `.disk=`, `.partition=`, `.user=`, `.password=`, `.theme=`, `.accent=`) override the file.
7. `/WindClone (console de recuperation)` — adds `recovery.flag`: F runs fsck and repairs the store, B repairs boot from the MBR backup at LBA `start-1`, M restores the 0x99 MBR entry, R reboots, Esc continues to the desktop.

## Manifest and QEMU verification

`tools/build/build-iso.sh` writes `build/iso-manifest.txt` with the ISO name, size,
SHA-256, labels, boot entries and every file with its size and SHA-256.

Verify a built ISO with:

```sh
./tools/ci/verify-iso.sh windclone-<version>.iso
```

The script checks the file name against `WC_VERSION`, the manifest and the
boot entries, the El Torito/hybrid boot records, and boots the ISO in QEMU on
BIOS (and UEFI when OVMF is installed).

## Installer and updates

- Install wizard: language, keyboard, disk, partition, account name (default
  `user`), optional password, summary, write with progress, done/first use,
  reboot. On the summary screen, `P` opens the personalization screen: `C` /
  `S` picks the light or dark theme and `1`..`5` (or Tab) picks one of five
  accent colours; Enter returns to the updated summary. The installer writes
  the base image raw, verifies sector 0 and the last sector, creates an MBR
  partition of type `0x99` for the persistent store and seeds it with
  `etc/accounts` (salted SHA-256), `etc/keyboard` and `settings.ini` (account,
  language, `accent=` and `theme=`, so the installed system starts at the first
  sign-in with the chosen theme and accent).
- Public update channel: by default Settings > Mise à jour reads
  `https://api.github.com/repos/cameleonnbss/windclone/releases?per_page=10`
  (liste des releases, tag `vX.Y.Z` le plus récent y compris pré-release), then downloads
  `https://github.com/cameleonnbss/windclone/releases/download/v<ver>/update.wcup`
  and its `update.wcup.sha256`. The package SHA-256 is checked before staging;
  when no checksum file is available the WCUPD1 header hash is used. A cut or
  missing network shows "Réseau indisponible : vérification impossible" and
  the desktop stays usable. `/update.url` on the store overrides the channel
  with a test server.
- Update package: `tools/build/mkupdate.py --version X.Y.Z` builds `version.txt`,
  `update.wcup` and `update.wcup.sha256`. Settings > Mise à jour checks the
  version, downloads the package, verifies its SHA-256, stages it at
  `/update/staged.pkg`, and the next boot applies it in place (user files,
  settings, cookies and screenshots are kept) and updates the version shown
  in About (`/etc/version`).
- USB boot image: `make usb` writes `windclone-<version>-usb.img` (same hybrid
  BIOS/UEFI layout as the ISO) and `windclone-usb.img`, listed in
  `build/usb-manifest.txt`. It boots as a disk with no CD attached.
- Unattended install: `config/autoinstall.cfg` holds the defaults (French,
  AZERTY, primary disk, one partition, account `user`, password, light theme,
  blue accent). The boot entry and the `autoinstall` kernel command line select
  it; no key press is needed and the machine reboots when done. The keys
  `theme=` (`light`/`dark`) and `accent=` (`blue`/`green`/`purple`/`orange`/
  `red` or `0`..`4`) work from the answer file and from the command line
  (`autoinstall.theme=`, `autoinstall.accent=`), like the other keys.
- Filesystem tool: `tools/tests/wc-fsck.py check|repair|resize <image>` validates,
  repairs and resizes the persistent store partition on a disk image.
- Boot recovery: if the store header, index or entries are corrupted, the
  kernel logs `fsck:` lines, starts with a clean store and shows a recovery
  banner.

## Captures and CI scenarios

The `distro` workflow (`.github/workflows/distro.yml`) builds the ISO, runs
`tools/ci/verify-iso.sh`, then the scenarios below and uploads the ISO, the captures and the
serial logs:

| Scenario | Script | Captures added in `captures/` |
|---|---|---|
| install | `tools/tests/install-e2e.sh` (`tools/tests/_install_flow.py`) | `installation-demarrage-cd.png` (entry `Installer WindClone`), `installation-langue.png`, `installation-clavier.png`, `installation-disque-cible.png`, `installation-partition.png`, `installation-utilisateur.png`, `installation-mot-de-passe.png`, `installation-personnalisation.png`, `installation-resume.png`, `installation-progression.png`, `installation-termine.png`, `bureau-persistant.png`, `bureau-persistant-redemarrage.png` |
| update | `tools/tests/update-e2e.sh` (`tools/tests/update_e2e.py`) | `mise-a-jour-447-avant.png`, `mise-a-jour-447-disponible.png`, `mise-a-jour-447-echec-verification.png`, `mise-a-jour-447-telechargee.png`, `mise-a-jour-447-apres-redemarrage.png`, `mise-a-jour-447-a-propos.png` (older `mise-a-jour-*.png` kept) |
| fsck | `tools/tests/fsck-e2e.sh` (`tools/tests/fsck_e2e.py`) | `fsck-reparation.png`, `fsck-recuperation.png` |
| safemode | `python3 tools/qemu/qemu-desktop.py windclone.iso safemode` | `mode-sans-echec.png` |
| update public | `tools/tests/update-public-e2e.sh` (`tools/tests/update_public_e2e.py`) | `mise-a-jour-canal-public.png`, `mise-a-jour-reseau-coupe.png` |
| upgrade | `tools/tests/upgrade-e2e.sh` (`tools/tests/upgrade_e2e.py`) | `mise-a-niveau-avant.png`, `mise-a-niveau-paquet.png`, `mise-a-niveau-bureau.png`, `mise-a-niveau-a-propos.png` |
| usb | `tools/tests/usb-e2e.sh` (`tools/tests/usb_e2e.py`) | `usb-demarrage.png`, `recovery-console.png`, `recovery-fsck.png`, `recovery-mbr.png`, `recovery-demarrage.png` |
| autoinstall | `tools/tests/autoinstall-e2e.sh` (`tools/tests/autoinstall_e2e.py`) | `installation-automatique-progression.png`, `installation-automatique-termine.png`, `installation-automatique-bureau.png` |

The existing `install` and `securedesktop` scenarios in `tools/qemu/qemu-desktop.py`
still run against the same ISO; the update-package scenario is
`tools/tests/update-e2e.sh` (the older `updatepage` scenario covers the version
check and the network-failure message).

CI order and contracts:

- One job (`iso-install-update-fsck`) runs the scenarios in this order:
  `verify-iso.sh`, install, update, fsck, safemode, update public, upgrade,
  usb, autoinstall. Each scenario uses its own disk image and local HTTP port
  (`update` : 18083-18085, `upgrade` : 8080), and its web server is stopped
  when the scenario ends.
- The `upgrade` scenario sets dark theme and green accent on the installed
  disk, stages the next package, reboots without the CD and requires
  `wm: theme dark` and `wm: accent 2` after the reboot. Defaults must be
  applied before parsing `/settings.ini` so the saved values win (fixed in
  0.1.682); the check stays in place.
- Both workflows stay pinned to `ubuntu-24.04` so the runner QEMU version is
  stable. `make test-pe` and `localplay` run on the same ISO and with the
  same commands locally; `localplay` keeps the hard gate frames >= 500,
  audio_ms >= 20000, drift_ms <= 500.
