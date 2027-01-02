# Page Système (façon Windows 11)

La catégorie **SYSTÈME** du Panneau de configuration (boîte Exécuter Win+R,
commande `control`, ou raccourci « Informations système » de Paramètres)
affiche la page Système. Son code vit dans
`src/kernel/ui/desktop/systempage.c` (`systempage.h`) : un fichier dédié, plus
petit que `settings.c` (321 Kio, figé pour l'API) qui appelle
`systempage_draw()`, `systempage_click()`, `systempage_key()` et
`systempage_shown()`.

## Contenu

- **Nom de l'appareil** : carte avec le nom courant (`settings_device_name()`),
  bouton **Renommer**. Un clic ouvre un champ de saisie vide (lettres,
  chiffres, `-`, `_`, 31 caractères) ; Entrée valide
  (`settings_set_device_name()`, `system: renamed device=<nom>`,
  `settings: device name <nom>`, écrit dans `/settings.ini` sous `device=`),
  Échap annule (`system: rename cancel`). Le nom est aussi le nom d'hôte
  (`procfs_sethostname`).
- **Spécifications de l'appareil** : processeur (vendeur `cpuid`), mémoire RAM
  (totale et utilisée via le gestionnaire de pages), affichage
  (`gfx_width()` x `gfx_height()`), version du système (`wc_version()`),
  stockage (magasin persistant sur disque dur).
- **Licence** : édition WindClone `<version>`, licence MIT (logiciel libre),
  canal public des mises à jour.

Journal d'ouverture :

```
system: page shown device=WINDCLONE-PC version=<v> licence=MIT
```

## Scénario QEMU

`tools/tests/system-page-e2e.sh` (`tools/tests/system_page_e2e.py`, étape
`system page` du workflow `distro`) : installation sur disque vierge,
ouverture du panneau par la boîte Exécuter (Win+R, commande `control`),
contrôle du journal et capture, clic sur Renommer, saisie de `PC-BUREAU-11`,
validation, contrôle de `/settings.ini` sur le disque, redémarrage du disque,
seconde ouverture du panneau et contrôle que la page affiche
`device=PC-BUREAU-11`.

Captures : `captures/page-systeme.png`, `captures/page-systeme-renomme.png`.
