# Distribution : Release stable, ISO, RELEASE.txt et SHA256SUMS

Chaque version publiée part du workflow `.github/workflows/release.yml`
(déclenché par un tag `v*` ou `workflow_dispatch` avec `tag`).

## Étapes

1. Construction du noyau et de l'ISO (`make`, `make build/mbr.img`), tests
   d'hôte, vérification de démarrage BIOS (3 essais) et UEFI.
2. **Paquets, notes et empreintes** : `tools/ci/release-sums.sh <tag>
   windclone.iso dist-release` copie l'ISO en `windclone-<tag>.iso`, construit
   le canal de mise à jour (`update.wcup`, `update.wcup.sha256`, `version.txt`
   via `tools/build/mkupdate.py`), écrit `RELEASE.txt` (version, date UTC,
   ce qui change, empreintes) et `SHA256SUMS` pour les cinq fichiers, puis
   vérifie chaque ligne avec `sha256sum -c SHA256SUMS`. La publication est
   bloquée si une seule empreinte ne correspond pas.
3. **Release stable** : `gh release create` (ou `upload --clobber` si la
   release existe) attache `windclone-<tag>.iso`, `SHA256SUMS`, `RELEASE.txt`,
   `update.wcup`, `update.wcup.sha256` et `version.txt`, puis la release est
   marquée `prerelease=false` et `make_latest=true` : `/releases/latest` suit
   le tag.

## Vérification locale

```
./tools/ci/release-sums.sh v0.1.918 windclone.iso /tmp/windclone-release
```

La sortie contient les cinq lignes `... windclone-v0.1.918.iso`,
`... update.wcup`, `... update.wcup.sha256`, `... version.txt`,
`... RELEASE.txt`, les cinq `OK` de `sha256sum -c` et la ligne
`release-sums: .../SHA256SUMS verified (5 files)`. `RELEASE.txt` contient la
version, la date UTC, ce qui change et les empreintes SHA-256.

## Côté utilisateur

- Télécharger `windclone-<tag>.iso`, `SHA256SUMS` et `RELEASE.txt` depuis la
  release.
- Vérifier : `sha256sum -c SHA256SUMS --ignore-missing`.
- Le centre de mise à jour de WindClone lit `version.txt`, `update.wcup` et
  `update.wcup.sha256` de la même release.
