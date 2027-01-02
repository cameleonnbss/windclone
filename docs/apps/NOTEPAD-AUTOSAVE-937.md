# Bloc-notes — enregistrement automatique et récupération (0.1.937, issue #427)

Base : main 0.1.933 (`fbe0b34a`). Version montée à **0.1.937**.

## État avant

Le Bloc-notes (`src/kernel/ui/apps/notewin.c`) sauvegardait déjà sa session
complète dans `/notewin.session` à l'ouverture, à la fermeture, au changement
d'onglet et après un enregistrement explicite (donc aussi via
`notewin_session_save()` appelé par `power.c`). **Manquait précisément** :
un enregistrement automatique périodique pendant la saisie. Un arrêt brutal
entre deux actions perdait le texte tapé depuis la dernière sauvegarde.

## Ce qui a changé

- `note_autosave_tick()`, appelée au début de `notewin_draw()` (donc à chaque
  trame où une fenêtre Bloc-notes est ouverte) : toutes les 2 secondes
  (200 ticks de 100 Hz), si au moins un onglet est modifié, `note_state_save()`
  réécrit `/notewin.session` via `state_save()` (fichier `.tmp`, renommage,
  `disk_save()`), puis journalise
  `notewin: autosave saved bytes=N tabs=M`.
- Au lancement sans fichier, `note_state_load()` restaure les onglets et
  journalise en plus `notewin: autosave recovered dirty=D bytes=B`.
- Compteur `note_auto_last` remis à zéro à l'ouverture de l'application.

## Preuve QEMU

```
python3 tools/qemu/w11905.py windclone-0.1.937.iso
```

ISO 0.1.937 construite localement (`make -j4`, 184 565 760 octets), disque
neuf, un démarrage puis un redémarrage après arrêt brutal :

1. Notepad > saisie de `bonjour autosave` (16 caractères) :
   `notewin: autosave saved bytes=16 tabs=1` (sauvegardes intermédiaires à
   6 puis 14 octets pendant la frappe).
2. QEMU est tué sans fermeture ni redémarrage propre (`proc.kill()`).
3. Redémarrage sur le même disque, ouverture du Bloc-notes :
   `notewin: session restored 1 tabs 16 bytes`,
   `notewin: session restored active tab 1`,
   `notewin: autosave recovered dirty=1 bytes=16`.

Sortie : `ok: w11905 -> Bloc-notes : autosave saved bytes=16 apres arret
brutal (QEMU tue), redemarrage : autosave recovered dirty=1 bytes=16`,
code 0.

## Limite

La période est de 2 secondes : au plus les 2 dernières secondes de frappe
peuvent manquer lors d'un arrêt brutal. Le document récupéré reste marqué
modifié pour inviter à l'enregistrer sous son vrai nom.
