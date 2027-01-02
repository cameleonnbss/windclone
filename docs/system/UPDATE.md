# Mise à jour Windows (Windows Update)

WindClone met à jour le système installé avec un paquet `update.wcup` signé
par son empreinte : vérification de l'en-tête WCUPD1 et du SHA-256 du
chargement par `src/kernel/rust/wc_update.rs`, vérification du fichier
détaché `update.wcup.sha256`, puis application au démarrage suivant.

## Centre de mise à jour (Paramètres > Mise à jour)

- **Rechercher des mises à jour** : interroge le canal public
  (`https://api.github.com/repos/cameleonnbss/windclone/releases`) ou le
  serveur désigné par `/update.url`, journalise
  `settings: update online ok installed=<v> remote=<v> available=1`, et
  affiche « Mise à jour disponible : <version> ».
- **Télécharger la mise à jour** : télécharge `update.wcup` et
  `update.wcup.sha256`, refuse un paquet corrompu ou dont le fichier
  d'empreinte ne correspond pas (`settings: update verify failed sha256
  mismatch`), puis dépose le paquet vérifié dans `/update/staged.pkg`
  (`settings: update staged for reboot`).
- **Redémarrer pour mettre à jour** : `power_reboot()` synchronise le magasin
  puis redémarre. Au démarrage, `update_boot()` vérifie de nouveau le paquet,
  applique l'archive ustar (fichiers, `/etc/version`), journalise
  `update: applied version=<v> reboot=done`, et met à jour l'historique.
- **Historique** : le fichier persistant `/update_history.ini`
  (`entry=<date> - <résultat>`) est alimenté par la page (recherches) et par
  le noyau (installation, annulation). La page Mise à jour affiche les cinq
  dernières entrées.

## Annulation en cas d'échec

Deux niveaux d'annulation réels :

1. **Pendant l'application** : `update.c` sauvegarde chaque fichier remplacé
   avant écriture ; une vérification, une archive tronquée ou une version non
   plus récente déclenche la restauration de tous les fichiers et le journal
   `update: rollback reason=<cause> ...` dans `/var/log/update.log`.
2. **Après application (garde de démarrage)** : l'application écrit
   `/update/boot.state` (`pending`, version précédente, version candidate) et
   `/update/rollback.dat` (fichiers remplacés et version précédente). Le
   démarrage qui a appliqué le paquet est l'essai 1 : quand le bureau de la
   version installée démarre, `startup_run_pending()` appelle
   `update_boot_confirm()`, journalise `update: boot confirmed version=<v>` et
   supprime les données d'annulation. Si la machine s'arrête avant cette
   confirmation, le démarrage suivant voit l'état encore en attente, restaure
   les fichiers et la version précédente, supprime les fichiers ajoutés par le
   paquet, journalise `update: rollback reason=boot-failure installed=<v>`,
   puis `update: rollback complete installed=<v>`, et inscrit l'annulation dans
   l'historique.

Scénario QEMU dédié : `tools/tests/update-rollback-e2e.sh`
(`tools/tests/update_rollback_e2e.py`, étape `update rollback` du workflow
`distro`). Il installe la version courante, prépare le paquet de la version
suivante depuis la page Mise à jour, laisse le premier démarrage appliquer le
paquet puis coupe la machine avant la confirmation, vérifie le retour à la
version précédente et l'historique, puis réinstalle et laisse la confirmation
garder la nouvelle version.

Captures : `captures/mise-a-jour-annulation-installee.png`,
`captures/mise-a-jour-annulation-retour.png`,
`captures/mise-a-jour-annulation-confirmee.png`.
