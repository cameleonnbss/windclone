# Menus contextuels et glisser-déposer 0.1.959 (issue #520)

Lot 2 du bureau et de la coquille Windows 11. Les menus contextuels du bureau
et des icônes, le menu d'une application de la barre des tâches et le
glisser-déposer sont couverts par le scénario QEMU dédié `ctxdrop958`.

## Menus et confirmation

- **Menu du bureau** : `Affichage` (Petites, Moyennes, Grandes icônes, Aligner
  sur la grille), `Trier par`, `Actualiser`, `Nouveau > Dossier` et
  `Nouveau > Document texte` créent réellement l'élément dans `/Bureau`
  (`wm: desktop refreshed`, `wm: desktop new folder`, `desk: file created`,
  `wm: desktop new text file`, `wm: desktop rename ...`).
- **Menu d'une icône** : `Ouvrir` ouvre la fenêtre ou l'application
  (`wm: icon opened ...`), `Renommer` modifie le libellé
  (`wm: icon rename ...`), `Supprimer` demande confirmation.
- **Menu d'un fichier du bureau** : `Ouvrir`, `Ouvrir avec`, `Renommer`,
  `Copier`, `Couper`, `Coller`, `Supprimer`, `Propriétés`. La suppression
  passe par la Corbeille après confirmation.
- **Suppression avec confirmation** : boîte modale Windows 11 avec bouton
  `Supprimer` (accent) et `Annuler`, touches `o`/`y`/Entrée pour confirmer,
  `n`/Échap pour annuler. Journaux :
  `wm: delete confirm icon <libellé>`,
  `wm: delete confirm file <nom> count=<n>`,
  `wm: delete confirmed icon|file ...`,
  `wm: delete cancel icon|file ...`, puis `wm: icone supprimee <libellé>` ou
  `wm: desktop file deleted <nom>`. La sélection multiple est conservée et
  les N fichiers partent à la Corbeille après confirmation.
- **Menu d'une application dans la barre des tâches** : le jumplist existe
  toujours (`wm: jumplist opened`, `wm: jumplist app ...`) ; `Épingler`
  journalise `wm: taskbar pinned` et `wm: jumplist action pin`, puis l'état
  épinglé est relu (`wm: jumplist pin 1`) ; `Fermer` journalise
  `wm: taskbar close <titre>` et `wm: jumplist action close`.
- **Glisser-déposer** : un fichier d'une fenêtre Explorateur déposé dans
  Bloc-notes journalise `wm: dnd note <chemin>`, `notewin: drop open
  <chemin>` et `wm: notewin opened <chemin>`. Une icône de fichier du bureau
  déposée sur un dossier journalise `wm: explorer drop /Bureau/<fichier> ->
  /Bureau/<dossier>/<fichier>` et `explorer: drop move <fichier>` ; le
  fichier est ensuite relu dans le dossier cible.

## Preuve QEMU

Commande exacte (ISO 0.1.959) :

```sh
python3 tools/qemu/qemu-desktop.py windclone-0.1.959.iso ctxdrop958 /tmp/wc-ctxdrop958-final.png
```

Sortie complète :

```text
ctxdrop958: menu bureau (Nouveau dossier/fichier texte, Affichage, Actualiser), icone (Ouvrir, Renommer, Supprimer annule puis confirme), fichier (Ouvrir, Renommer, Supprimer avec confirmation), appli barre des taches (epingler, fermer), fichier Explorateur glisse dans Bloc-notes, icone glissee dans un dossier et fichier reellement deplace. CTXDROP958 OK
```

Le scénario crée un dossier `Cible958` et un fichier texte `Deplacer958.txt`
par le menu du bureau, renomme l'icône `Ordinateur` en `Poste958`, annule puis
confirme sa suppression, ouvre et renomme le fichier, refuse puis confirme la
suppression de `Jeter958.txt`, épingle et ferme Bloc-notes depuis la barre des
tâches, glisse `docs/CtxDrop958/glisser.txt` d'Explorateur dans Bloc-notes,
puis glisse `Deplacer958b.txt` sur le dossier `Cible958` et vérifie le fichier
dans `Bureau/Cible958`.

Captures réelles (QEMU 1024×768, ISO 0.1.959) :
`captures/w11-959-bureau.png`, `captures/w11-959-confirmation.png`,
`captures/w11-959-jumplist.png`, `captures/w11-959-fichier-note.png`,
`captures/w11-959-dossier-cible.png`.

Régressions : `ctx85` et `trashdesk` passent sur l'ISO 0.1.959 avec la
confirmation de suppression.
