# Récupération et points de restauration

WindClone garde dans le magasin persistant un point de restauration du
système installé et une console de récupération qui permet de réparer ou de
revenir à cet état sans le support d'installation.

## Point de restauration

- **Création depuis la console** : touche `C` de la console de récupération,
  `restore_point_create()` (`src/kernel/ui/desktop/restore.c`) écrit
  `/restore/point.dat` et synchronise le disque (`disk_save()`) : en-tête
  `WCRS1`, version, horodatage (`stamp=`), nombre de fichiers, puis chaque
  fichier du magasin (`file=<nom> len=<octets>` suivi des données). Journal :
  `recovery: restore point created files=<n>` et
  `restore: point created files=<n> version=<v> stamp=<date> bytes=<o>`.
- **Contenu** : tous les fichiers du magasin persistant sauf `/restore/`
  (réglages, comptes, `etc/version`, historique de mise à jour, fichiers des
  applications). Le point couvre donc aussi l'état d'avant une mise à jour.
- **Limites** : 256 fichiers et 1 Mio ; un dépassement journalise
  `restore: point too large` et laisse le point précédent en place.

## Console de récupération

Entrée « WindClone (console de recuperation) » du menu de démarrage
(`recovery.c`) :

| Touche | Action | Journal |
| --- | --- | --- |
| `C` | crée un point de restauration de l'état courant du magasin | `recovery: restore point created files=<n>` |
| `L` | détails du point de restauration (version, fichiers, octets) | `recovery: restore point info version=<v> files=<n> bytes=<o>` |
| `P` | applique le point : fichiers restaurés, fichiers ajoutés depuis retirés, version rétablie, magasin synchronisé | `restore: point restored files=<n> removed=<m> version=<v>` |
| `F` | réparation du système de fichiers (fsck) | `recovery: fsck repaired <n> entries, files=<n>` |
| `M` | restaure l'entrée MBR 0x99 | `recovery: mbr entry restored ...` |
| `B` | répare le secteur de démarrage (sauvegarde MBR) | `recovery: boot repaired ...` |
| `R` | redémarre | `recovery: reboot requested` |
| `Echap` | continue vers le bureau | — |

## Réinitialisation et mode sans échec

- **Réinitialisation** : Paramètres > Système > Réinitialiser remet les
  réglages à leur valeur par défaut (`settings: reset requested/erased/done`).
- **Mode sans échec** : entrée dédiée du menu de démarrage, fond uni, bannière
  « Mode sans échec », animations coupées (scénario
  `python3 tools/qemu/qemu-desktop.py windclone.iso safemode`).

## Scénario QEMU

`tools/tests/recovery-restore-e2e.sh` (`tools/tests/recovery_restore_e2e.py`,
étape `recovery restore` du workflow `distro`) : installation sur disque
vierge, console de récupération (ISO variante) et touche `C` pour créer le
point, démarrage du disque installé et altération de `/settings.ini` puis
redémarrage, retour dans la console avec `L` (détails) puis `P`
(restauration), contrôle du disque côté hôte (fichier remis, fichiers créés
après le point comme `/term.ini` et `/clock.ini` retirés), dernier démarrage
normal du disque.

Captures : `captures/point-restauration-cree.png`,
`captures/recovery-console.png`, `captures/restauration-point.png`,
`captures/bureau-apres-restauration.png`.
