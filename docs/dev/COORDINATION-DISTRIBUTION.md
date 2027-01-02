# Coordination — Distribution (version 0.1.908)

Branche : `freebuff/distribution-908` · base : `main` 0.1.904 (`4260ed9a`).

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `tools/ci/release-sums.sh` | construit les actifs de release (ISO, `update.wcup`, `update.wcup.sha256`, `version.txt`), écrit `SHA256SUMS` et le vérifie avec `sha256sum -c` |
| `.github/workflows/release.yml` | étape Package passant par `release-sums.sh` (échec si une empreinte ne correspond pas), publication des cinq fichiers |
| `docs/system/DISTRIBUTION.md`, `docs/dev/COORDINATION-DISTRIBUTION.md` | documentation |
| `src/kernel/include/version.h` | 0.1.908 |

Aucun fichier noyau n'est modifié hors `version.h`. Preuve locale :
`./tools/ci/release-sums.sh v0.1.908 windclone.iso dist-release` avec
l'ISO construite ; la sortie `sha256sum -c` (4 `OK`) est reportée dans la PR.
