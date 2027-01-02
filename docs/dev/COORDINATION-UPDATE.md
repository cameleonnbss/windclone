# Coordination — Windows Update (version 0.1.905)

Branche : `freebuff/update-905` · base : `main` 0.1.904 (`4260ed9a`).
Issue : #344 « Windows Update : historique, garde de démarrage et retour arrière automatique ».

## Périmètre livré

| Fichier | Rôle |
| --- | --- |
| `src/kernel/ui/desktop/update.c` | historique `update_history.ini` (`entry=<date> - <résultat>`), garde de démarrage (`save_rollback_state`, `restore_rollback_file`, `boot_guard`, `update_boot_confirm`), analyse des champs `tok_val` |
| `src/kernel/include/update.h` | déclaration `update_boot_confirm()` |
| `src/kernel/ui/desktop/startup.c` | confirmation de la mise à jour dans `startup_run_pending()` après l'affichage du bureau |
| `tools/tests/update_rollback_e2e.py`, `tools/tests/update-rollback-e2e.sh` | scénario QEMU : mise à jour confirmée conservée, démarrage raté annulé |
| `docs/system/UPDATE.md` | documentation utilisateur du centre de mise à jour et du retour arrière |
| `docs/dev/COORDINATION-UPDATE.md` | cette note |
| `.github/workflows/distro.yml` | étape « Scenario update rollback » |
| `src/kernel/include/version.h` | 0.1.905 |

Aucun autre lot ne touche ces fichiers. La page « Mise à jour » de
`settings.c` reste inchangée : elle lit `update_history.ini` via
`upd_hist_load()` et écrit `<date> - <résultat>` à chaque fin d'opération.

## Fonctionnement

1. Application du paquet au démarrage : `update: applied version=X`, puis
   sauvegarde des fichiers remplacés dans `/update/rollback.dat` et de la
   version précédente dans `/update/boot.state` (`update: boot guard armed`).
2. Le bureau démarre et `startup_run_pending()` appelle `update_boot_confirm()` :
   état de la garde supprimé, `update: boot confirmed version=X`, historique
   « Mise à jour X installée ».
3. Si la machine ne va pas jusqu'au bureau : au démarrage suivant
   `update: boot guard pending tries=1`, essai unique épuisé, retour arrière
   (`update: rollback reason=boot-failure installed=OLD`), fichiers restaurés,
   fichiers ajoutés retirés, paquet supprimé, historique
   « Mise à jour X annulée : échec au démarrage ».

## Preuve QEMU

`./tools/tests/update-rollback-e2e.sh windclone.iso` — deux disques neufs :

- Disque 1 : installation 0.1.905, téléchargement du paquet 0.1.906 depuis la
  page Mise à jour (SHA-256 vérifié), redémarrage, application, confirmation,
  redémarrage suivant : version 0.1.906 conservée, données de garde retirées,
  historique « installée ».
- Disque 2 : installation 0.1.905, même téléchargement, redémarrage, machine
  arrêtée avant la confirmation du bureau, redémarrage suivant : retour arrière
  vers 0.1.905, fichier `docs/mise-a-jour.txt` retiré, historique « installée »
  et « annulée : échec au démarrage ».

Captures : `captures/mise-a-jour-annulation-installee.png`,
`captures/mise-a-jour-annulation-confirmee.png`,
`captures/mise-a-jour-annulation-retour.png`.
