# Bloc-notes 0.1.854

Lot Bloc-notes : trois comportements vérifiés sur le vrai système.

## Retour à la ligne automatique

- Le retour à la ligne est actif par défaut à l'ouverture (`wrap = 1`) et
  journalisé par `notewin: wrap on`.
- Une ligne plus large que la fenêtre est découpée en plusieurs lignes
  visuelles par `rebuild_vlines()` ; le menu Format permet toujours de le
  désactiver ou de le réactiver (`notewin: format wrap off|on`).

## Ouverture d'un `.txt` par double-clic

- Dans l'explorateur, un double-clic sur un `.txt` appelle le défaut `.txt`
  (`settings_default_app(0)`), soit le Bloc-notes par défaut, et journalise
  `wm: explorer default app txt note` puis `wm: notewin opened <chemin>`.

## Demande d'enregistrement à la fermeture

- La saisie passe `dirty = 1`. Fermer la fenêtre (bouton X ou Alt+F4) appelle
  `notewin_request_close()` : la fenêtre reste ouverte et la boîte
  « Enregistrer les modifications ? » s'affiche (`notewin: close confirm`).
- `Y` enregistre puis ferme (`notewin: close save`, `wm: notewin saved`),
  `N` ferme sans enregistrer (`notewin: close discard`), `Echap` annule
  (`notewin: close cancel`).

## Preuves

- Test QEMU `w11854` vert sur l'ISO 0.1.854 : fichier `/docs/n/a.txt` copié depuis `/tmp/n854.txt` (ligne de 158 caractères), ouvert par
  double-clic depuis l'explorateur, ligne longue affichée avec retour à la
  ligne automatique, texte modifié puis fermeture avec demande
  d'enregistrement et sauvegarde.
- Captures réelles QEMU 1024x768 :
  `captures/w11-854-bloc-notes.jpg` (ligne longue enroulée) et
  `captures/w11-854-enregistrement.jpg` (demande d'enregistrement).
- Build vérifié : `make -j4 windclone.iso` (0.1.854).
