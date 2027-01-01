# WindClone packages: `.wcpkg` v1, `apt` and `winget`

WindClone ships two package managers that share one simple package format:

- `/bin/winget` — Windows side, usable from cmd and PowerShell (`winget search`,
  `winget install`, `winget list`, `winget uninstall`);
- `/bin/apt` — Unix side (`apt update`, `apt install`, `apt remove`,
  `apt list`, `apt search`).

Both use `.wcpkg` files. `/bin/pkg` keeps its old behaviour (window on
`/net/fetched`, legacy depot `/var/lib/pkg/repo` for `pkgtop`), so existing
scripts are not broken.

The format and both tools were written for this repository (MIT). No
third-party code is used.

## 1. `.wcpkg` file format (version 1, text, base64)

A `.wcpkg` file is plain ASCII text. Line endings are `\n`; `\r` is ignored on
parsing. The first line must be exactly:

```
wcpkg-v1
```

Then header lines in any order before the first `file:` block:

```
name: editor
version: 1.0.0
description: Editeur de texte Windle (wed)
license: MIT
maintainer: WindClone
```

Rules: `name` is 1..31 characters from `[A-Za-z0-9._-]`; `version` is 1..23
characters from `[A-Za-z0-9._+-]`; `description` is at most 95 characters, on
one line; `license` and `maintainer` are at most 47 characters.

Each payload file is one block:

```
file: bin/wed 0755 12400 <64 lowercase hex SHA-256>
<base64 of the file bytes, wrapped on any line length, with optional whitespace>
endfile
```

- `file:` has 3 fields after the keyword: relative path, octal mode (up to
  0777), size in decimal bytes, then SHA-256 of those exact bytes.
- The path must be relative, use `/`, must not contain `..`, `.` components,
  an empty component, or a leading `/`. Allowed roots for the v1 installer
  are `bin/` (Program Files in the Windows view) and `usr/bin/`; other paths
  are refused.
- At most 8 files per package, each at most 256 KiB (`262144` bytes), total
  uncompressed size at most 1 MiB.
- Base64 decoding is strict: only `A-Z a-z 0-9 + /` and padding `=`, whitespace
  ignored. Invalid characters or bad padding fail the package.
- The file ends with:

```
endpkg
```

No trailing data is allowed after `endpkg` (except whitespace/newlines).

### Index format (`wcpkg-index-v1`)

A repository is a directory (or URL prefix) containing an index named `index`
and the `.wcpkg` files it names:

```
wcpkg-index-v1
repo: windclone-main
editor 1.0.0 12422 65b0f315...eae3ab wed.wcpkg Editeur de texte Windle (wed)
game 1.0.0 12037 09b07d25...b7c733 wguess.wcpkg Jeu de devinette Windle (wguess)
```

The first line is `wcpkg-index-v1`; an optional `repo: NAME` line is ignored
by clients. Each package line has exactly five fields and an optional
description to end of line:

```
NAME VERSION SIZE SHA256 FILENAME [DESCRIPTION...]
```

`FILENAME` must be a plain file name without `/` or `..`. A client resolves it
against the source URL (or local directory) of the index. The SHA-256 and
size of the package file itself are checked before parsing it.

## 2. Verification and install safety

`src/user/wcpkg_core.h` is a freestanding C core shared by the userland tools
and host tests:

- SHA-256 (FIPS 180-4) and strict base64 decode;
- index and package parsers with bounded lengths;
- on install, every file's SHA-256 and declared size are verified before any
  write, then files are written with their mode;
- if a later file fails, already-written files of that package are removed
  (rollback);
- install refuses archive-backed paths (read-only rootfs), duplicate entries,
  path traversal and oversized payloads;
- uninstall removes only the paths recorded in the installed database.

The installed database is plain text:

- `/var/lib/winget/installed.db` for `winget`;
- `/var/lib/apt/installed.db` for `apt`.

Each line is `name version path1 path2 ...`, with paths relative to `/`
(example: `editor 1.0.0 bin/wed`).

### Persistence across reboot (0.1.650)

`apt` and `winget` call `SYS_DISK_SYNC` after every change (`apt update`,
`apt install`, `apt remove`, `winget install`, `winget uninstall`). The
installed programs, both installed databases and the apt cache are therefore
written into the WindClone persistent store on the data disk (`C:`), not kept
only in RAM. At the next boot the store is loaded back before the desktop
starts, so `apt list --installed`, `apt list`, `winget list`, the installed
binaries and uninstall continue to work after a reboot. The store also keeps
the owner and mode of each file: files of the session account come back as
uid/gid 1000, so the installed databases stay writable after the reboot.

Without a data disk the kernel keeps the RAM store only, as before. The
persistent store has its own file-count and size limits (`TMPFS_MAX_FILES`,
`TMPFS_FILE_MAX`); packages larger than the store cannot be saved.
With the shipped `pkgmgr` scenario the first boot installs `hello` (apt) and
`editor` (winget), closes QEMU, boots the same disk image again and runs
`rootfs/tmp/pkgmgr_persist.sh`: it checks `/usr/bin/whello`, `/bin/wed`,
`/var/lib/apt/installed.db`, `/var/lib/apt/lists/packages`,
`/var/lib/winget/installed.db`, then uninstalls both and checks the files and
records are gone.

## 3. Repositories shipped in the image

The repository is at `packages/repo/` in the source tree and is published at:

```
https://raw.githubusercontent.com/cameleonnbss/windclone/main/packages/repo/index
```

That URL is the default source of `/bin/winget`. It currently offers three
real free programs built from `packages/src/` by
`tools/packages/build-repo.py`:

| Name | Version | Program | Installs |
|---|---|---|---|
| `editor` | 1.0.0 | `wed`, line-oriented text editor | `bin/wed` |
| `game` | 1.0.0 | `wguess`, number guessing game | `bin/wguess` |
| `tool` | 1.0.0 | `wtool`, SHA-256, size, line and word counter | `bin/wtool` |

For Unix, the local repository `rootfs/var/lib/apt/repo/` provides:

| Name | Version | Program | Installs |
|---|---|---|---|
| `hello` | 1.0.0 | `whello` greeting | `usr/bin/whello` |
| `wtool` | 1.0.0 | `wtool` | `usr/bin/wtool` |

`/etc/apt/sources.list` contains:

```
deb file /var/lib/apt/repo main
```

A source line is `deb file DIR main` or `deb https URL main` (or `http`).
For `file`, the index is `DIR/index`; for a URL, the URL is the index itself
or a directory ending in `/` (then `index` is appended). Relative package URLs
from the index resolve against the index URL.

Regenerate both repositories (also compiles the package binaries to
`.wcpkg`):

```
python3 tools/packages/build-repo.py
```

## 4. `winget`

Windows view: installed programs land in `/bin/<name>`. Explorer shows `/bin`
as "Program Files", and the Start menu and Settings apps panel automatically
scan `/bin`, so an installed package appears in both without extra registry
entries. Uninstall removes the real files and the database record; a later
install also clears any old `app=<name>` line from `/uninstalled.ini`.

```
winget search [WORD]
winget install NAME
winget list
winget uninstall NAME
winget --source URL COMMAND ...
```

Source selection order: `--source URL`, then environment variable
`WINGET_SOURCE`, then the default HTTPS URL above. Commands work from cmd
(`winget ...` typed at the prompt, case-insensitive) and PowerShell
(`winget ...`, `winget --source ...`).

Output of a successful install reports the real download size, the verified
SHA-256 and the installed path. A 404, a network/TLS error, a size/SHA-256
mismatch, an invalid package, a dangerous path or a missing package returns a
non-zero exit code and installs nothing.

## 5. `apt`

```
apt update
apt list [--installed]
apt search WORD
apt install NAME
apt remove NAME
```

`apt update` reads `/etc/apt/sources.list` (override with `APT_SOURCES`),
builds the cache `/var/lib/apt/lists/packages`; it supports local `file`
sources and `http`/`https` sources through the kernel fetch syscall. A real
remote HTTPS source line is:

```
deb https https://raw.githubusercontent.com/cameleonnbss/windclone/main/rootfs/var/lib/apt/repo/index main
```

That URL serves the committed Unix repository (`hello`, `wtool`) over TLS.
The `pkgmgr` E2E test removes `hello`, updates from that source, reinstalls
`hello` over HTTPS, runs `/usr/bin/whello` and checks that the cache holds
the HTTPS URL before restoring the local `/etc/apt/sources.list` cache.
`install` checks the cached package size and SHA-256, validates the package,
installs its files to `usr/bin/` (or `bin/` if the package says so), and
records them in `/var/lib/apt/installed.db`. `remove` deletes those files and
the record. Reinstalling an installed package is a no-op; a different version
replaces the old files.

## 5bis. `pkg` (Unix classique) : `add`, `remove`, `upgrade`

`/bin/pkg` utilise `/var/lib/pkg/repo` (fichiers `.wcpkg` v1) et la base
persistante `/var/lib/pkg/installed.db` (une ligne par paquet :
`name version path... [dep:other]`). Commandes :

```
pkg add FILE.wcpkg...        (résout et installe les dep: d'abord)
pkg list [--installed]       (liste le dépôt ou les paquets installés)
pkg installed
pkg remove NAME              (refuse si un autre paquet installé en dépend)
pkg upgrade [NAME...]        (met à jour vers la version la plus haute du dépôt)
```

Depuis 0.1.800, le dépôt local `/var/lib/pkg/repo/index` est un vrai index
`wcpkg-index-v1` (`repo: windclone-local`) qui déclare `libbase` 1.1.0,
`wapp` 2.0.0, `editor` 1.0.0, `game` 1.0.0 et `tool` 1.0.0 avec taille,
SHA-256 et dépendances ; `pkg list`, `pkg search`, `pkg info NOM` et
`pkg install NOM` (hors ligne, vérification taille/SHA-256/dépôts) le lisent.
L'ancien dépôt `hello`/`demo` reste dans `legacy.index`. Le scénario
`unixpkg2` (`ALL OK (81 checks)` + `PERSIST OK (18 checks)`) couvre
`pkg info`, l'installation hors ligne, les dépendances et la persistance.

`pkg upgrade` sans nom parcourt les paquets installés, choisit pour chacun la
version X.Y.Z la plus haute parmi les `.wcpkg` du dépôt, met les dépendances à
jour d'abord puis le paquet, remplace ses anciens fichiers, met à jour
`installed.db` et appelle `SYS_DISK_SYNC` ; un second appel ne fait rien
(`pkg: no packages to upgrade`) et un nom inconnu/non installé renvoie 1.
Paquets de test fournis : `libbase.wcpkg` 1.0.0, `wapp.wcpkg` 1.0.0 (dépend de
libbase), `libbase-1.1.0.wcpkg` et `wapp-2.0.0.wcpkg` (dépend de libbase).
Preuve QEMU : scénario `unixpkupgrade`, scripts `rootfs/tmp/pkgupgrade.sh` et
`pkgupgrade_persist.sh` (upgrade ordonné 1.0.0 -> 1.1.0/2.0.0, fichiers
`/usr/lib/libbase/hello.sh` et `/usr/bin/wapp` mis à jour, base relue après
redémarrage sur le même disque, puis `pkg remove`).

## 6. Tests

Host tests (no QEMU, compiled by `make test-cxx`):

```
make build/wcpkg_host_test && ./build/wcpkg_host_test
```

`tests/cxx/wcpkg_test.c` has 44 checks: SHA-256 known vectors, base64,
whitespace and bad input, package path/name/version validation, index parsing
(valid, malformed, bad size), package build/parse, install to memory and to a
real temporary directory, altered checksum, dangerous paths, truncated
package, size mismatch, rollback when the second file fails, uninstall and
relative URL resolution.

QEMU E2E (`pkgmgr` scenario, needs a built ISO):

```
python3 tools/tests/pkgmgr-e2e.py windclone.iso
```

`rootfs/tmp/pkgmgr.sh` runs in the guest and checks:

- apt local repo: update, list, search, install `hello`, execute
  `/usr/bin/whello`, double install, remove, file gone, errors for unknown
  package and remove of missing package;
- apt simulated HTTP source on the host (10.0.2.2): update from an HTTP source
  with a bad checksum index, install refused with mismatch, real HTTP local
  repo not used for apt (local file source covers apt);
- winget over real HTTP to the local QEMU host server (10.0.2.2): search
  editor/game/tool, install `editor`/`game`/`tool` (download + SHA-256
  verify + execute), list, uninstall and file gone, reinstall `editor`;
- bad-checksum winget HTTP index: install refused, file not created;
- unknown package errors;
- apt real HTTPS source (`raw.githubusercontent.com`, committed Unix repo):
  update, install `hello` over TLS, run it, cache contains the HTTPS URL;
- after the script: the Start menu sees `wed` in `/bin` (installed app);
  cmd `winget list` and PowerShell `powershell -Command "winget list"` start
  the package manager;
- the scenario separately attempts the real HTTPS default source
  `raw.githubusercontent.com` and reports whether QEMU networking reaches it;
- the scenario reboots QEMU on the same data disk and runs
  `rootfs/tmp/pkgmgr_persist.sh` (13 checks): `hello` and `editor` programs
  and records are still present, the apt cache still lists `hello`,
  uninstall removes the files and both databases after the reboot.

Real remote HTTPS from QEMU depends on the host network and TLS path; if it is
blocked the test still passes the local HTTP checks and records the HTTPS
attempt result.

## 4. Format `.wpkg` (ZIP, 0.1.901)

Le gestionnaire `pkg` ajoute un format simple base sur ZIP, distinct du format
texte `.wcpkg` de `apt`/`winget` :

- `control` : `name:`, `version:`, `description:`, `depends:` (liste separee
  par des virgules ou des espaces ; `nom`, `nom>=1.2.10`, `nom >= 1.2.10` ou
  `nom (>= 1.2.10)`, operateurs `>= > <= < = !=`) ;
- `data/CHEMIN` : fichiers copies vers `/CHEMIN` (permissions Unix de l'entree
  ZIP, 0644 par defaut).

Base installee : `/var/lib/pkg/installed/NOM` (une fiche texte par paquet avec
`name`, `version`, `description`, `dep:` et `file:`). Depot local :
`/var/lib/pkg/repo/` avec les `.wpkg` et un index `index` ou `wpkg.index`
(en-tete `wpkg-index-v1`, lignes `nom version fichier description`) ; cache :
`/var/lib/pkg/lists/wpkg.index`. Les commandes sont `pkg install FICHIER.wpkg`,
`pkg install NOM`, `pkg remove NOM`, `pkg list`, `pkg info NOM`,
`pkg files NOM`, `pkg search MOT`, `pkg update`, `pkg upgrade [NOM...]`.
