# Désinstallation réelle et base winget (0.1.915)

Lot applis Windows 11 sur main 0.1.913 (`21ad1232`), issue #310, version
relevée à 0.1.915. La désinstallation depuis Paramètres retirait l'entrée du
menu Démarrer et le fichier `/bin/<nom>`, mais pas l'enregistrement du paquet
dans `/var/lib/winget/installed.db` ni les fichiers qu'il liste.

## Comportement livré

- L'enregistrement de `/uninstalled.ini` par `state_save()` déclenche
  `state_winget_prune()` (`src/kernel/ui/desktop/state.c`) : il lit le dernier
  paquet ajouté (`app=<nom>`) puis `/var/lib/winget/installed.db` (une ligne
  par paquet : `nom version chemin1 chemin2 ...`).
- La ligne du paquet portant ce nom est retirée ; chaque chemin listé est
  supprimé du magasin inscriptible ou masqué dans l'archive
  (`settings: winget file removed <chemin>`). Les autres lignes sont
  conservées telles quelles.
- La base est réécrite sans cette ligne (`settings: winget record removed
  <nom> files=N db=M`, M = taille restante en octets).
- La liste Paramètres est reconstruite sans l'application et l'entrée du menu
  Démarrer disparaît, comme avant.

## Preuve QEMU

```
python3 tools/qemu/w11902.py windclone.iso
```

Le scénario `tools/qemu/w11902.py` (ISO 0.1.915, disque neuf) :

1. Ouvre le Terminal et crée une base winget avec un paquet `audiotest` :
   `cd /var/lib/winget` puis
   `echo audiotest 1.0 /bin/audiotest > installed.db` (ligne de moins de 64
   caractères, limite de la saisie du terminal).
2. Ouvre Paramètres > Applications : `settings: app audiotest size=...
   system=0`.
3. Clique Desinstaller puis confirme : `settings: uninstall confirm
   audiotest`, `settings: app uninstalled audiotest`,
   `settings: winget file removed /bin/audiotest`,
   `settings: winget record removed audiotest files=1 db=0`,
   `settings: uninstalled audiotest`.
4. Redémarre : au second démarrage la page Applications ne contient plus
   `settings: app audiotest`, et la base relue est vide.

Fin attendue : `ok: w11902 -> Parametres > Applications : desinstallation
reelle, fichier et entree winget retires, base reecrite et absente apres
redemarrage` (code 0).

Captures réelles QEMU 1024x768 prises par le scénario : avant
désinstallation, après désinstallation, puis après redémarrage.

## Limites

Le fichier `/var/lib/winget/installed.db` est réécrit en une passe (8 Kio au
plus) ; la correspondance du nom est exacte, comme dans `winget uninstall`.
