# WindClone ISO

`make iso` (or `make`) builds two images with `tools/build-iso.sh`:

| File | Purpose |
|---|---|
| `windclone-<version>.iso` | Live ISO: boots the desktop, carries the installer payload and starts the install wizard from the boot menu. Version comes from `src/kernel/version.h` (`WC_VERSION`). |
| `windclone.iso` | Symlink to `windclone-<version>.iso` for scripts that use the historical name. |
| `build/windclone-base.iso` | Base system image: written raw to the target disk by the installer. No install payload. |

## Labels and identity

- ISO9660 volume label: `WINDCLONE_<version>` with dots replaced by `_` (for example `WINDCLONE_0_1_446`).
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

## Manifest and QEMU verification

`tools/build-iso.sh` writes `build/iso-manifest.txt` with the ISO name, size,
SHA-256, labels, boot entries and every file with its size and SHA-256.

Verify a built ISO with:

```sh
./tools/verify-iso.sh windclone-<version>.iso
```

The script checks the file name against `WC_VERSION`, the manifest and the
boot entries, the El Torito/hybrid boot records, and boots the ISO in QEMU on
BIOS (and UEFI when OVMF is installed).

## Installer and updates

- Install wizard: language, keyboard, disk, partition, account name (default
  `user`), optional password, summary, write with progress, reboot. The
  installer writes the base image raw, verifies sector 0 and the last sector,
  creates an MBR partition of type `0x99` for the persistent store and seeds it
  with `etc/accounts` (salted SHA-256) and `etc/keyboard`.
- Update package: `tools/mkupdate.py` builds `version.txt` and `update.wcup`.
  Settings > Mise à jour checks the version, downloads the package, verifies
  its SHA-256, stages it at `/update/staged.pkg`, and the next boot applies it
  and updates the version shown in About (`/etc/version`).
- Filesystem tool: `tools/wc-fsck.py check|repair|resize <image>` validates,
  repairs and resizes the persistent store partition on a disk image.
- Boot recovery: if the store header, index or entries are corrupted, the
  kernel logs `fsck:` lines, starts with a clean store and shows a recovery
  banner.

## Captures and CI scenarios

The `distro` workflow (`.github/workflows/distro.yml`) builds the ISO, runs
`tools/verify-iso.sh`, then the three scenarios and uploads both the ISO and
the captures:

| Scenario | Script | Captures added in `captures/` |
|---|---|---|
| install | `tests/install-e2e.sh` (`tests/_install_flow.py`) | `installation-demarrage-cd.png` (entry `Installer WindClone`), `installation-langue.png`, `installation-clavier.png`, `installation-disque-cible.png`, `installation-partition.png`, `installation-utilisateur.png`, `installation-mot-de-passe.png`, `installation-resume.png`, `installation-progression.png`, `installation-termine.png`, `bureau-persistant.png`, `bureau-persistant-redemarrage.png` |
| update | `tests/update-e2e.sh` (`tests/update_e2e.py`) | `mise-a-jour-avant.png`, `mise-a-jour-disponible.png`, `mise-a-jour-echec-verification.png`, `mise-a-jour-telechargee.png`, `mise-a-jour-apres-redemarrage.png`, `mise-a-jour-a-propos.png` |
| fsck | `tests/fsck-e2e.sh` (`tests/fsck_e2e.py`) | `fsck-reparation.png`, `fsck-recuperation.png` |

The existing `install` and `securedesktop` scenarios in `tools/qemu-desktop.py`
still run against the same ISO; the update-package scenario is
`tests/update-e2e.sh` (the older `updatepage` scenario covers the version
check and the network-failure message).
